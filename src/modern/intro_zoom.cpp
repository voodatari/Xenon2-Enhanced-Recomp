// SPDX-License-Identifier: GPL-3.0-or-later
#include "modern/intro_zoom.h"

#include "modern/area_zoom.h"
#include "modern/pixel_zoom.h"
#include "modern/present.h"

#include "machine.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace x2::modern {

namespace {
constexpr uint32_t kDraw = 0xD1A;    // draw A0 at (D0, D1), D2+1 wide, D3+1 rows, at the size in $C3C
constexpr uint32_t kSwapped = 0xCD2; // the rts after the copper list of the drawn buffer is strobed
constexpr uint32_t kSize = 0xC3C, kSizeStep = 0xEB8;
constexpr uint32_t kBigImages = 0x1C28, kFullColour = 0x39E0;
} // namespace

void IntroZoom::start(Machine& m) {
    steps_.clear();
    images_.clear();
    pending_ = {};
    active_ = true;
    if (hooked_)
        return;
    hooked_ = true;
    // By their bytes: the game's code is loaded over these addresses later.
    m.add_trap(kDraw, [this](Machine& mm) {
        if (active_ && mm.read16(kDraw) == 0xB1FC && mm.read32(kDraw + 2) == kBigImages)
            draw_call(mm);
    });
    m.add_trap(kSwapped, [this](Machine& mm) {
        if (active_ && mm.read16(kSwapped) == 0x4E75 && mm.read16(kSwapped - 6) == 0x33C0)
            swap(mm);
    });
}

void IntroZoom::draw_call(Machine& m) {
    const uint32_t source = m.areg(0);
    const int words = (int(m.dreg(2) & 0xFFFF) >> 4) + 1, rows = int(m.dreg(3) & 0xFFFF) + 1;
    if (words > 20 || rows > 256)
        return; // not what this routine draws: leave it to the 68000
    // A logo also exists in sixteen colours, which the routine uses at full size only; letters have two planes.
    const bool big = source >= kBigImages;
    const uint32_t data = big ? (source - kBigImages) * 2 + kFullColour : source;
    const int planes = big ? 4 : 2;
    if (data + uint32_t(words) * rows * planes * 2 > m.chip.size())
        return;
    auto& image = images_[source];
    if (!image) {
        auto decoded = std::make_shared<Image>();
        decoded->width = words * 16;
        decoded->height = rows;
        decoded->pixels.resize(size_t(decoded->width) * rows);
        uint32_t at = data;
        for (int y = 0; y < rows; ++y)
            for (int w = 0; w < words; ++w)
                for (int p = 0; p < planes; ++p, at += 2) {
                    const uint16_t bits = m.read16(at);
                    for (int x = 0; x < 16; ++x)
                        decoded->pixels[size_t(y) * decoded->width + w * 16 + x] |=
                            uint8_t(((bits >> (15 - x)) & 1) << p);
                }
        image = std::move(decoded);
    }
    pending_ = {image, source, int16_t(m.dreg(0)), int16_t(m.dreg(1)), int(m.read16(kSize)), int(m.read16(kSizeStep))};
    m.do_rts(); // the picture gets this image from render()
}

void IntroZoom::swap(Machine& m) {
    steps_.push_back({m.frame + 1, pending_});
    pending_ = {};
    while (steps_.size() > 8)
        steps_.pop_front();
}

const uint8_t* IntroZoom::render(double tau, const std::vector<uint8_t>& front, const std::vector<uint32_t>& palettes,
                                 int scale) {
    const int width = kFrameWidth * scale, height = kFrameHeight * scale;
    canvas_.resize(size_t(width) * height * 4);
    auto* out = reinterpret_cast<uint32_t*>(canvas_.data());
    const auto* src = reinterpret_cast<const uint32_t*>(front.data());
    for (int y = 0; y < kFrameHeight; ++y) {
        uint32_t* row = out + size_t(y * scale) * width;
        for (int x = 0; x < kFrameWidth; ++x)
            std::fill_n(row + x * scale, scale, src[size_t(y) * kFrameWidth + x]);
        for (int i = 1; i < scale; ++i)
            std::memcpy(row + size_t(i) * width, row, size_t(width) * 4);
    }

    if (palettes.empty())
        return canvas_.data();
    const size_t colours = palettes.size() / kFrameHeight;
    auto colour = [&](int line, int ink) {
        const uint32_t c = palettes[size_t(line) * colours + size_t(ink)]; // 0xRRGGBB
        return 0xFF000000u | ((c >> 16) & 255) | (c & 0xFF00) | ((c & 255) << 16);
    };
    auto paint = [&](const Item& what, double size) {
        if (mode_ == ZoomMode::Native) {
            // The exact size and place, on the original grid: whole native pixels, repeated at the scale.
            raster_zoom(what.image->pixels.data(), what.image->width, what.image->height,
                        {kFrameWidth / 2 + what.x * size, kFrameTop + kLines / 2 + what.y * size, size}, kFrameWidth, 0,
                        kFrameHeight, [&](int x, int y, uint8_t ink) {
                            const uint32_t c = colour(y, ink);
                            for (int sy = 0; sy < scale; ++sy)
                                std::fill_n(out + size_t(y * scale + sy) * width + x * scale, scale, c);
                        });
        } else {
            area_zoom(what.image->pixels.data(), what.image->width, what.image->height, kFrameWidth / 2 + what.x * size,
                      kFrameTop + kLines / 2 + what.y * size, size, scale, out, width, width, 0, height, false, colour);
        }
    };

    size_t k = steps_.size();
    while (k > 0 && double(steps_[k - 1].frame) > tau)
        --k;
    // The frame underneath is the newest one. A picture that starts to leave has already been taken off it while its
    // first step is still ahead of the time shown: it is drawn where it was.
    if (k < steps_.size()) {
        const Item& next = steps_[k].item;
        if (next.image && next.size >= 32 && (!k || steps_[k - 1].item.source != next.source))
            paint(next, 1.0);
    }
    if (!k)
        return canvas_.data();
    const Step& now = steps_[k - 1];
    const Item& item = now.item;
    if (!item.image)
        return canvas_.data();

    // The loop changes the size by the same amount each time, so the size between two steps is known ahead: no delay.
    int change = item.size < 32 ? item.size_step : 0;
    double frames = 1, from = item.size;
    // Whether the picture of a step had been on the screen a moment before it.
    auto was_up = [&](size_t step) {
        for (size_t i = 0; i < step; ++i)
            if (steps_[i].item.source == steps_[step].item.source && steps_[i].item.x == steps_[step].item.x &&
                steps_[i].item.y == steps_[step].item.y && steps_[step].frame - steps_[i].frame <= 12)
                return true;
        return false;
    };
    if (k >= 2) {
        const Step& before = steps_[k - 2];
        frames = std::max(1.0, double(now.frame - before.frame));
        if (before.item.source == item.source && before.item.x == item.x && before.item.y == item.y &&
            std::abs(item.size - before.item.size) <= 8)
            change = item.size - before.item.size;
        if (before.item.source == item.source && before.item.size >= 32 && change == -item.size_step && was_up(k - 2)) {
            // The first smaller step after a picture has stood at full size: from there, making up the step.
            from = 32;
            change = -2 * item.size_step;
        }
    }
    if (item.size >= 32) {
        // At full size a zoom has either just arrived, and stays, or is about to leave: its first step is still drawn
        // at full size. One that was not on the screen a moment ago is leaving, at the pace of its kind.
        if (!was_up(k - 1)) {
            change = -item.size_step;
            frames = item.source >= kBigImages ? 5 : 1;
        }
    }
    const double fraction = std::clamp((tau - double(now.frame)) / frames, 0.0, 1.0);
    paint(item, std::clamp(from + change * fraction, 0.0, 32.0) / 32.0);
    return canvas_.data();
}

} // namespace x2::modern
