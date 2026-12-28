// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 the xenon2-recomp authors
#include "modern/present.h"

#include "gfx/video.h"
#include "modern/area_zoom.h"
#include "modern/font_gradient.h"
#include "modern/pixel_zoom.h"

#include "machine.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace x2::modern {

namespace {

std::array<uint8_t, 16> menu_planar_word(Machine& m, uint32_t address, int plane_stride) {
    std::array<uint8_t, 16> colours{};
    for (int plane = 0; plane < 4; ++plane) {
        const uint16_t bits = m.read16(address + plane * plane_stride);
        for (int x = 0; x < 16; ++x)
            colours[x] |= uint8_t(((bits >> (15 - x)) & 1) << plane);
    }
    return colours;
}

uint32_t menu_pixel(const std::vector<uint32_t>& palette, int line, int ink) {
    if (ink >= kFontMidInk) { // a half colour of the font's gradient
        int a, b;
        font_mid_ends(ink, a, b);
        return font_mix(menu_pixel(palette, line, a), menu_pixel(palette, line, b));
    }
    const uint32_t rgb = palette[size_t(line) * Video::kIndexColours + ink];
    return 0xFF000000u | ((rgb >> 16) & 255) | (rgb & 0xFF00) | ((rgb & 255) << 16);
}

} // namespace

void Presenter::capture_menu_zoom(Machine& m, bool logo) {
    if (const uint32_t text = m.areg(1); !logo && text + kFrameWidth / 16 <= m.chip.size()) {
        const auto* first = m.chip.data() + text;
        constexpr char title[] = "CONTINUE GAME";
        continue_screen_ =
            std::search(first, first + kFrameWidth / 16, title, title + sizeof title - 1) != first + kFrameWidth / 16;
    }
    if (eff_.zoom == ZoomMode::Original)
        return;
    const int native_step = m.read16(0x7DDA);
    const uint32_t source = m.areg(logo ? 0 : 1);
    if (native_step < 1 || native_step > (logo ? 16 : 17) || source >= m.chip.size())
        return;
    const int logo_width = int16_t(m.dreg(2)) + 1;
    const int logo_height = int16_t(m.dreg(3)) + 1;
    constexpr int glyph_height = 22;
    if (logo &&
        (logo_width <= 0 || logo_width > kFrameWidth || logo_width % 16 || logo_height <= 0 || logo_height > kLines))
        return;
    if (!zoom_image_ || zoom_image_->source != source || zoom_image_->smooth != eff_.font_smooth) {
        auto image = std::make_shared<MenuZoomImage>();
        image->source = source;
        image->smooth = eff_.font_smooth;
        image->width = logo ? logo_width : kFrameWidth;
        image->height = logo ? logo_height : glyph_height;
        image->pixels.resize(size_t(image->width) * image->height);
        for (int group = 0; group < image->width / 16; ++group) {
            int glyph = 0;
            if (!logo) {
                const int letter = m.read8(source + group);
                while (glyph < 40 && m.read8(0x86D2 + glyph) != letter)
                    ++glyph;
                if (!letter || glyph == 40)
                    continue;
            }
            for (int y = 0; y < image->height; ++y) {
                const uint32_t address =
                    logo ? source + (y * (logo_width / 16) + group) * 8 : 0x9A36 + (glyph * glyph_height + y) * 8;
                const auto colours = menu_planar_word(m, address, 2);
                std::copy(colours.begin(), colours.end(),
                          image->pixels.begin() + size_t(y) * image->width + group * 16);
            }
        }
        if (!logo && image->smooth)
            smooth_font_gradient(image->pixels, image->width, image->height);
        zoom_image_ = std::move(image);
    }
    pending_zoom_ = {};
    pending_zoom_.image = zoom_image_;
    pending_zoom_.step = std::min(native_step, 16); // the text routine uses 17 as another full-size step
    const double scale = pending_zoom_.step / 16.0;
    const int x = logo ? int16_t(m.dreg(0)) : -kFrameWidth / 2;
    const int native_baseline = m.read16(0x7DDC);
    const int y = logo ? int16_t(m.dreg(1)) : -8;
    const bool moving_baseline = !logo && m.read32(m.areg(7)) == 0x8518;
    const double baseline = logo              ? kLines / 2
                            : moving_baseline ? 100 + (int16_t(m.read16(0x8422)) - 100) * scale
                                              : native_baseline;
    pending_zoom_.native_x = kFrameWidth / 2 + ((x * pending_zoom_.step) >> 4);
    pending_zoom_.native_y = logo ? kLines / 2 + ((y * pending_zoom_.step) >> 4)
                                  : native_baseline - (pending_zoom_.step == 16 ? 8 : (pending_zoom_.step + 1) / 2);
    pending_zoom_.pose = {kFrameWidth / 2 + x * scale, kFrameTop + baseline + y * scale, scale};
    auto& z = pending_zoom_;
    const int left = std::min(z.native_x, int(std::lround(z.pose.x))) - 1;
    const int top = std::min(z.native_y, int(std::lround(z.pose.y)) - kFrameTop) - 1;
    const int right = std::max(z.native_x, int(std::lround(z.pose.x))) + int(std::ceil(z.image->width * scale)) + 2;
    const int bottom =
        std::max(z.native_y, int(std::lround(z.pose.y)) - kFrameTop) + int(std::ceil(z.image->height * scale)) + 2;
    z.x = std::clamp(left & ~15, 0, kFrameWidth);
    z.y = std::clamp(top, 0, kLines);
    z.width = std::max(0, std::min(kFrameWidth, (right + 15) & ~15) - z.x);
    z.height = std::max(0, std::min(kLines, bottom) - z.y);
    z.buffer = m.read32(0x406);
    if (z.buffer < 0x1000 || z.buffer + kLines * 160 > m.chip.size())
        return;
    z.background.resize(size_t(z.width / 2) * z.height);
    for (int row = 0; row < z.height; ++row)
        for (int plane = 0; plane < 4; ++plane)
            std::copy_n(m.chip.data() + z.buffer + (z.y + row) * 160 + plane * 40 + z.x / 8, z.width / 8,
                        z.background.data() + (row * 4 + plane) * (z.width / 8));
}

void Presenter::finish_menu_zoom(Machine& m, bool logo) {
    auto& z = pending_zoom_;
    if (!z.image || z.background.empty() || (z.image->width != kFrameWidth) != logo || z.buffer != m.read32(0x406))
        return;
    // Keep the 68000's timing and other side effects. Its published bitmap,
    // including the first frame and any frame without interpolation history,
    // uses the same scaler as the intro.
    for (int row = 0; row < z.height; ++row)
        for (int plane = 0; plane < 4; ++plane)
            std::copy_n(z.background.data() + (row * 4 + plane) * (z.width / 8), z.width / 8,
                        m.chip.data() + z.buffer + (z.y + row) * 160 + plane * 40 + z.x / 8);
    raster_zoom(z.image->pixels.data(), z.image->width, z.image->height, z.pose, kFrameWidth, kFrameTop,
                kFrameTop + kLines, [&](int x, int y, uint8_t ink) {
                    if (!ink)
                        return;
                    if (ink >= kFontMidInk) { // a half colour is not in the game's palette: keep its row's own colour
                        int own = 0, next = 0;
                        font_mid_ends(ink, own, next);
                        ink = uint8_t(own);
                    }
                    auto* pixel = m.chip.data() + z.buffer + (y - kFrameTop) * 160 + x / 8;
                    const uint8_t bit = 0x80 >> (x & 7);
                    for (int plane = 0; plane < 4; ++plane) {
                        if (ink & (1 << plane))
                            pixel[plane * 40] |= bit;
                        else
                            pixel[plane * 40] &= uint8_t(~bit);
                    }
                });
    ++native_zoom_frames_;
}

void Presenter::capture_zoom_pixels(Machine& m) {
    auto& zoom = drawing_menu_.zoom;
    if (!zoom.image)
        return;
    zoom.original.resize(size_t(zoom.width) * zoom.height);
    const uint32_t back = m.read32(0x406);
    for (int y = 0; y < zoom.height; ++y) {
        for (int x = zoom.x & ~15; x < zoom.x + zoom.width; x += 16) {
            const auto colours = menu_planar_word(m, back + (zoom.y + y) * 160 + x / 8, 40);
            const int begin = std::max(zoom.x, x), end = std::min(zoom.x + zoom.width, x + 16);
            std::copy(colours.begin() + (begin - x), colours.begin() + (end - x),
                      zoom.original.begin() + size_t(y) * zoom.width + (begin - zoom.x));
        }
    }
    const int plane_bytes = zoom.width / 8;
    if (zoom.background.empty())
        return;
    for (int y = 0; y < zoom.height; ++y) {
        for (int x = 0; x < zoom.width; ++x) {
            const uint8_t bit = 0x80 >> (x & 7);
            uint8_t background = 0;
            for (int plane = 0; plane < 4; ++plane)
                if (zoom.background[(y * 4 + plane) * plane_bytes + x / 8] & bit)
                    background |= uint8_t(1 << plane);
            auto& ink = zoom.original[size_t(y) * zoom.width + x];
            if (ink == background)
                ink = 0;
        }
    }
}

bool Presenter::zoom_on_screen(const MenuZoom& zoom, const std::vector<uint8_t>& index) {
    int matches = 0, pixels = 0;
    for (int y = 0; y < zoom.height; ++y)
        for (int x = 0; x < zoom.width; ++x) {
            const int ink = zoom.original[size_t(y) * zoom.width + x];
            if (!ink)
                continue;
            ++pixels;
            matches += index[size_t(zoom.y + y + kFrameTop) * kFrameWidth + zoom.x + x] == ink;
        }
    return pixels && matches * 20 >= pixels * 19;
}

const Presenter::MenuZoom* Presenter::visible_menu_zoom(const std::vector<uint8_t>& index, int preferred) const {
    const MenuZoom* visible = nullptr;
    int most_matches = 0;
    for (size_t i = 0; i < menu_frames_.size(); ++i) {
        const auto& zoom = menu_frames_[i].zoom;
        if (!zoom.image || !zoom.step)
            continue;
        int matches = 0, pixels = 0;
        for (int y = 0; y < zoom.height; ++y) {
            for (int x = 0; x < zoom.width; ++x) {
                const int ink = zoom.original[size_t(y) * zoom.width + x];
                if (!ink)
                    continue;
                ++pixels;
                const size_t p = size_t(zoom.y + y + kFrameTop) * kFrameWidth + zoom.x + x;
                matches += index[p] == ink;
            }
        }
        if (!pixels || matches * 20 < pixels * 19)
            continue;
        if (int(i) == preferred)
            return &zoom;
        if (matches > most_matches) {
            most_matches = matches;
            visible = &zoom;
        }
    }
    return visible;
}

void Presenter::record_zoom_key(const MenuStarFrame& frame) {
    const MenuZoom& zoom = frame.zoom;
    if (!zoom.image || !zoom.step)
        return;
    auto& run = zoom_runs_[0];
    const double at = double(frame.frame);
    if (!run.keys.empty() && at < run.keys.back().frame)
        zoom_runs_ = {}; // a save was loaded
    if (run.image != zoom.image || (!run.keys.empty() && at - run.keys.back().frame > 40)) {
        std::rotate(zoom_runs_.begin(), zoom_runs_.end() - 1, zoom_runs_.end());
        run = {};
        run.image = zoom.image;
    }
    auto& keys = run.keys;
    // A picture that holds its size only needs the two ends of the hold.
    if (keys.size() >= 2 && keys.back().step == zoom.step && keys[keys.size() - 2].step == zoom.step) {
        keys.back().frame = at;
        return;
    }
    if (keys.size() >= 48)
        keys.erase(keys.begin());
    keys.push_back({at, zoom.step, zoom.pose});
}

std::vector<Presenter::ZoomKey> Presenter::zoom_track(const ZoomRun& run) {
    std::vector<ZoomKey> track = run.keys;
    if (track.empty())
        return track;
    const bool logo = run.image->width != kFrameWidth;
    // The pose the same movement has at another step (position is linear in the size).
    auto at_step = [&](const ZoomKey& a, const ZoomKey& b, int step) {
        const double t = double(step - a.step) / (b.step - a.step);
        return ZoomPose{std::lerp(a.pose.x, b.pose.x, t), std::lerp(a.pose.y, b.pose.y, t), step / 16.0};
    };
    const ZoomKey first = track.front();
    if (first.step == 15 && track.size() == 1 && !logo) {
        // Only the first step of leaving has been drawn so far: the line is still at full size.
        track.front() = {first.frame, 16, {first.pose.x - kFrameWidth / 32, first.pose.y - 0.5, 1}};
        return track;
    }
    if (first.step <= 2) {
        ZoomKey nothing{first.frame - 3 * first.step, 0, {}};
        if (track.size() > 1 && track[1].step != first.step)
            nothing.pose = at_step(first, track[1], 0);
        else
            nothing.pose = {first.pose.x + run.image->width * first.pose.scale / 2,
                            first.pose.y + run.image->height * first.pose.scale / 2, 0};
        track.insert(track.begin(), nothing);
    } else if (first.step == 15 && track.size() > 1 && track[1].step == 14) {
        // Leaving from full size. The first step only reaches the screen a few frames later, so the movement starts
        // at full size where that step was drawn.
        track.front() = {first.frame, 16, at_step(first, track[1], 16)};
    }
    const size_t n = track.size();
    if (n > 1) {
        const ZoomKey last = track[n - 1], previous = track[n - 2];
        if (logo && last.step == 15 && previous.step == 14) // and it arrives at full size the same way
            track.push_back({last.frame + std::min(last.frame - previous.frame, 8.0), 16, at_step(previous, last, 16)});
        else if (last.step == 1 && previous.step == 2)
            track.push_back({last.frame + 3, 0, at_step(previous, last, 0)});
    }
    return track;
}

namespace {
template <class Keys>
ZoomPose zoom_pose_at(const Keys& track, double time) {
    // The game's steps take between two and seven frames each; a short moving average evens out the speed.
    ZoomPose sum{0, 0, 0};
    constexpr int kSamples = 7;
    for (int i = 0; i < kSamples; ++i) {
        const double t = time + i - kSamples / 2;
        ZoomPose p = track.front().pose;
        if (t >= track.back().frame) {
            p = track.back().pose;
        } else if (t > track.front().frame) {
            size_t k = 1;
            while (track[k].frame < t)
                ++k;
            p = zoom_between(track[k - 1].pose, track[k].pose,
                             (t - track[k - 1].frame) / (track[k].frame - track[k - 1].frame));
        }
        sum.x += p.x / kSamples;
        sum.y += p.y / kSamples;
        sum.scale += p.scale / kSamples;
    }
    return sum;
}
} // namespace

void Presenter::paint_menu_zoom(const MenuZoomImage& image, ZoomPose pose, uint32_t* picture, int width, int border,
                                const std::vector<uint32_t>& palette) {
    if (pose.scale <= 0.002)
        return;
    const int scale = scale_;
    if (eff_.zoom == ZoomMode::Native) {
        // The exact size and place for this instant, on the original grid: whole native pixels, repeated at the scale.
        raster_zoom(image.pixels.data(), image.width, image.height, pose, kFrameWidth, kFrameTop, kFrameTop + kLines,
                    [&](int x, int y, uint8_t ink) {
                        if (!ink)
                            return;
                        const uint32_t c = menu_pixel(palette, y, ink);
                        for (int sy = 0; sy < scale; ++sy)
                            std::fill_n(picture + size_t(y * scale + sy) * width + border + x * scale, scale, c);
                    });
    } else {
        // At the canvas resolution, at the exact size and place for this instant.
        area_zoom(image.pixels.data(), image.width, image.height, pose.x, pose.y, pose.scale, scale, picture + border,
                  kFrameWidth * scale, width, kFrameTop * scale, (kFrameTop + kLines) * scale, true,
                  [&](int line, int ink) { return menu_pixel(palette, line, ink); });
    }
}

bool Presenter::draw_menu_zoom(const MenuZoom* visible, double time, uint32_t* picture, int width, int border,
                               const std::vector<uint8_t>& index, const std::vector<uint32_t>& palette) {
    if (!visible)
        return false;
    // Sample one animation on a continuous clock. The visible buffer only
    // supplies the pixels to replace, so a Copper swap cannot reset the pose.
    ZoomPose pose = visible->pose;
    bool leaving = false;
    for (const auto& run : zoom_runs_) {
        if (run.image == visible->image && !run.keys.empty()) {
            pose = zoom_pose_at(zoom_track(run), time);
            const auto step15 =
                std::find_if(run.keys.rbegin(), run.keys.rend(), [](const ZoomKey& key) { return key.step == 15; });
            leaving = visible->step == 15 && step15 != run.keys.rend() &&
                      (step15 + 1 == run.keys.rend() || (step15 + 1)->step == 16);
            break;
        }
    }
    const int scale = scale_;
    if (leaving && visible->image->width == kFrameWidth) {
        // The game draws the first smaller step of a line over the full-size one, which is still in that buffer.
        const int top = int(std::lround(visible->pose.y - visible->image->height / 2 * (1 - visible->pose.scale)));
        for (int row = std::max(0, top - 1); row < std::min(kFrameHeight, top + visible->image->height + 2); ++row)
            for (int sy = 0; sy < scale; ++sy)
                std::fill_n(picture + size_t(row * scale + sy) * width + border, kFrameWidth * scale,
                            menu_pixel(palette, row, 0));
    }
    for (int y = 0; y < visible->height; ++y) {
        const int row = visible->y + y + kFrameTop;
        for (int x = 0; x < visible->width; ++x) {
            const int ink = visible->original[size_t(y) * visible->width + x], column = visible->x + x;
            if (!ink || index[size_t(row) * kFrameWidth + column] != ink)
                continue;
            for (int sy = 0; sy < scale; ++sy)
                std::fill_n(picture + size_t(row * scale + sy) * width + border + column * scale, scale,
                            menu_pixel(palette, row, 0));
        }
    }
    paint_menu_zoom(*visible->image, pose, picture, width, border, palette);
    ++menu_zoom_frames_;
    if (visible->image->source == 0x8836)
        ++ready_zoom_frames_;
    return true;
}

void Presenter::finish_menu_zooms(const MenuZoom* visible, double time, uint32_t* picture, int width, int border,
                                  const std::vector<uint8_t>& index, const std::vector<uint32_t>& palette,
                                  bool& zoomed) {
    // The picture is shown a few frames late. A zoom the game has already finished - the logo now at full size, or a
    // line that is already gone - still has that much of its movement left.
    for (const auto& run : zoom_runs_) {
        if (!run.image || run.keys.empty() || (visible && run.image == visible->image))
            continue;
        const auto track = zoom_track(run);
        if (track.back().frame <= run.keys.back().frame || time >= track.back().frame + 3 ||
            time < track.front().frame - 8)
            continue;
        const int last = track.back().step;
        if (last == 16) {
            const auto& image = *run.image;
            const int left = int(std::lround(track.back().pose.x)), top = int(std::lround(track.back().pose.y));
            int inked = 0, matches = 0;
            for (int pass = 0; pass < 2; ++pass) {
                for (int y = 0; y < image.height; ++y) {
                    for (int x = 0; x < image.width; ++x) {
                        const int ink = image.pixels[size_t(y) * image.width + x], px = left + x, py = top + y;
                        if (!ink || px < 0 || px >= kFrameWidth || py < 0 || py >= kFrameHeight)
                            continue;
                        const bool same = index[size_t(py) * kFrameWidth + px] == ink;
                        if (!pass) {
                            ++inked;
                            matches += same;
                        } else if (same) {
                            for (int sy = 0; sy < scale_; ++sy)
                                std::fill_n(picture + size_t(py * scale_ + sy) * width + border + px * scale_, scale_,
                                            menu_pixel(palette, py, 0));
                        }
                    }
                }
                if (!pass && (!inked || matches * 10 < inked * 9))
                    break; // not on the screen
            }
            if (!inked || matches * 10 < inked * 9)
                continue;
        } else if (last != 0) {
            continue;
        }
        paint_menu_zoom(*run.image, zoom_pose_at(track, time), picture, width, border, palette);
        zoomed = true;
    }
}

void Presenter::attach_menu_stars(Machine& m) {
    // This build's perspective star routine starts at $854C, plots only into colour zero
    // and reaches $85E0 after computing the bitplane address and the star's ink.
    constexpr uint32_t start = 0x854C, clip_x = 0x8594, projected = 0x85A4, plot = 0x85E0, finish = 0x8612;
    constexpr uint32_t stars = 0x42FDC;
    if (menu_star_hooks_ || layout_ != &kDiskLayout || m.read16(start) != 0x41F9 || m.read32(start + 2) != stars ||
        m.read32(clip_x) != 0x0C400140 || m.read32(projected) != 0x22780406 || m.read16(plot) != 0x0802 ||
        m.read16(finish) != 0x4E75)
        return;
    menu_star_hooks_ = true;
    for (size_t i = 0; i < menu_star_colours_.size(); ++i)
        menu_star_colours_[i] = m.read8(finish + 2 + uint32_t(i)) & 15;
    if (m.read32(0x8092) == 0xC1F87DDA && m.read32(0x7F64) == 0x0C780010) {
        m.add_trap(0x8092, [this](Machine& mm) { capture_menu_zoom(mm, true); });
        m.add_trap(0x7F64, [this](Machine& mm) { capture_menu_zoom(mm, false); });
        m.add_trap(0x818E, [this](Machine& mm) { finish_menu_zoom(mm, true); });
        m.add_trap(0x8090, [this](Machine& mm) { finish_menu_zoom(mm, false); });
        m.add_trap(0x7F62, [this](Machine& mm) { finish_menu_zoom(mm, false); });
    }
    m.add_trap(start, [this](Machine& mm) {
        drawing_menu_ = {};
        drawing_menu_.frame = mm.frame;
        drawing_menu_.valid = menu_stars_active();
        if (drawing_menu_.valid && pending_zoom_.image) {
            drawing_menu_.zoom = std::move(pending_zoom_);
            capture_zoom_pixels(mm);
        }
    });
    m.add_trap(projected, [this](Machine& mm) {
        if (!drawing_menu_.valid)
            return;
        const uint32_t next = mm.areg(0);
        const uint32_t offset = next - (stars + 6);
        if (offset >= drawing_menu_.stars.size() * 6 || offset % 6)
            return;
        auto& star = drawing_menu_.stars[offset / 6];
        star.world_x = int16_t(mm.read16(next - 6));
        star.world_y = int16_t(mm.read16(next - 4));
        star.depth = mm.read16(next - 2) & 0x7FFF;
    });
    m.add_trap(plot, [this](Machine& mm) {
        if (!drawing_menu_.valid)
            return;
        const uint32_t next = mm.areg(0);
        const uint32_t offset = next - (stars + 6);
        if (offset >= drawing_menu_.stars.size() * 6 || offset % 6)
            return;
        constexpr int row_bytes = 160, plane_bytes = 40;
        const uint32_t pixel = mm.areg(1) - mm.read32(0x406);
        const int row = int(pixel / row_bytes), column = int(pixel % row_bytes);
        if (row >= 200 || column >= plane_bytes || column % 2)
            return;
        auto& star = drawing_menu_.stars[offset / 6];
        star.x = column * 8 + int(mm.dreg(0) & 15);
        star.y = row + kFrameTop;
        star.colour = uint8_t(mm.dreg(2) & 15);
    });
    m.add_trap(finish, [this](Machine&) {
        if (!drawing_menu_.valid)
            return;
        record_zoom_key(drawing_menu_);
        for (size_t i = menu_frames_.size() - 1; i > 0; --i)
            menu_frames_[i] = std::move(menu_frames_[i - 1]);
        menu_frames_[0] = std::move(drawing_menu_);
        drawing_menu_.valid = false;
    });
}

// The 68000 takes $200 from each star's depth on every redraw, and the menus redraw every third frame.
constexpr double kStarSpeed = 512.0 / 3, kStarNear = 512, kStarFar = 0x1FFF;

double Presenter::field_exit(const FieldStar& star) const {
    // It leaves when it is too near, or when its projection (16 * x / depth from the centre) passes an edge.
    const double side = kFrameWidth / 2 + (menu_extensions() ? wide_px_ : 0);
    const double near = std::max({kStarNear, 16.0 * std::abs(star.x) / side, 16.0 * std::abs(star.y) / (kLines / 2)});
    return star.spawn + std::max(0.0, star.depth - near) / kStarSpeed;
}

void Presenter::seed_field(const MenuStarFrame& from) {
    for (size_t i = 0; i < field_.size(); ++i) {
        const MenuStar& s = from.stars[i];
        field_[i] = {double(from.frame), double(s.depth ? s.depth : 0x200 + int(i) * 160), s.world_x, s.world_y, 0};
    }
}

// The game puts most texts of its menus on the screen, and takes them off, between two frames. Here what appears rises
// from the background and what disappears sinks into it over a few frames. The rows a zoom is on do not fade: its
// pictures come and go by themselves.
void Presenter::fade_menu_text(double tau, uint32_t* out, int width, int border, const std::vector<uint8_t>& index,
                               const std::vector<uint32_t>& palette, const ErasedStars& erased, size_t erased_count) {
    constexpr double kFadeFrames = 16, kZoomHold = 14;
    constexpr size_t kPixels = size_t(kFrameWidth) * kFrameHeight;
    const bool fresh = fade_level_.size() != kPixels || fade_time_ < 0 || tau < fade_time_ || tau > fade_time_ + 8;
    fade_level_.resize(kPixels);
    fade_colour_.resize(kPixels);
    if (fresh)
        fade_hold_.fill(-1);
    for (const auto& f : menu_frames_) {
        if (!f.valid || !f.zoom.image || !f.zoom.step || std::abs(tau - f.frame) > kZoomHold)
            continue;
        const int top = std::max(0, f.zoom.y + kFrameTop - 2);
        const int bottom = std::min(kFrameHeight, f.zoom.y + kFrameTop + f.zoom.height + 2);
        for (int y = top; y < bottom; ++y)
            fade_hold_[size_t(y)] = std::max(fade_hold_[size_t(y)], f.frame + kZoomHold);
    }
    const float step = fresh ? 0.0f : float((tau - fade_time_) / kFadeFrames);
    fade_time_ = tau;
    std::array<uint8_t, kPixels> star{};
    for (size_t i = 0; i < erased_count; ++i)
        star[erased[i]] = 1;
    const int scale = scale_;
    auto lit = [&](size_t p) { return index[p] && !star[p]; };
    for (int y = 0; y < kFrameHeight; ++y) {
        const uint32_t background = menu_pixel(palette, y, 0);
        const bool snap = fresh || continue_screen_ || tau < fade_hold_[size_t(y)] ||
                          (tau >= entry_from_ && tau <= entry_to_ + 2);
        for (int x = 0; x < kFrameWidth; ++x) {
            const size_t p = size_t(y) * kFrameWidth + size_t(x);
            // A lone dot is a star, not text.
            const bool on =
                lit(p) && ((x > 0 && lit(p - 1)) || (x + 1 < kFrameWidth && lit(p + 1)) ||
                           (y > 0 && lit(p - kFrameWidth)) || (y + 1 < kFrameHeight && lit(p + kFrameWidth)));
            float& level = fade_level_[p];
            uint32_t* at = out + size_t(y * scale) * size_t(width) + size_t(border + x * scale);
            uint32_t colour;
            if (on) {
                fade_colour_[p] = *at;
                level = snap ? 1.0f : std::min(1.0f, level + step);
                if (level >= 1.0f)
                    continue;
                colour = blend_linear(background, *at, level);
            } else {
                if (level <= 0.0f)
                    continue;
                level = snap ? 0.0f : std::max(0.0f, level - step);
                if (level <= 0.0f || lit(p))
                    continue;
                colour = blend_linear(background, fade_colour_[p], level);
            }
            for (int sy = 0; sy < scale; ++sy)
                std::fill_n(at + size_t(sy) * size_t(width), scale, colour);
        }
    }
}

Canvas Presenter::dark_stars(double tau, const std::vector<uint32_t>& palette) {
    const int scale = scale_, centre_width = kFrameWidth * scale, height = kFrameHeight * scale;
    const int border = menu_extensions() ? wide_px_ * scale : 0, width = centre_width + 2 * border;
    full_.resize(size_t(width) * height * 4);
    auto* out = reinterpret_cast<uint32_t*>(full_.data());
    for (int y = 0; y < kFrameHeight; ++y)
        std::fill_n(out + size_t(y * scale) * width, size_t(width) * scale, menu_pixel(palette, y, 0));
    static const std::vector<uint8_t> blank(size_t(kFrameWidth) * kFrameHeight, 0);
    draw_hd_stars(tau, out, width, border, centre_width, false, blank, palette, ErasedStars{}, 0);
    ++menu_star_frames_;
    return {full_.data(), width, height, scale};
}

Canvas Presenter::between_scenes(double tau) {
    if (eff_.starfield && !stars_palette_.empty())
        return dark_stars(tau, stars_palette_);
    const int S = scale_, W = (kFrameWidth + 2 * wide_px_) * S, H = kFrameHeight * S;
    full_.resize(size_t(W) * size_t(H) * 4);
    std::fill_n(reinterpret_cast<uint32_t*>(full_.data()), size_t(W) * size_t(H), 0xFF000000u);
    return {full_.data(), W, H, S};
}

Canvas Presenter::menu_stars(double tau, const std::vector<uint8_t>& front) {
    if (!menu_stars_active() || !video_ || (wide_px_ && eff_.extension == SceneryExtension::Off)) {
        return {};
    }
    // Between two modules, and while it builds a level, the game has the screen black or nearly so for a few frames.
    if (eff_.starfield && !stars_palette_.empty() && tau >= stars_seen_ - 8 && tau <= stars_seen_ + 40 &&
        std::all_of(front.begin(), front.end(),
                    [i = size_t(0)](uint8_t v) mutable { return i++ % 4 == 3 || v < 0x50; }))
        return dark_stars(tau, stars_palette_);
    if (!video_->index_capture())
        return {};
    const auto& index = video_->front_index();
    const auto& palette = video_->front_palettes();
    if (index.size() != kFrameWidth * kFrameHeight || palette.size() != kFrameHeight * Video::kIndexColours) {
        return {};
    }
    int pair = -1, best = -1, best_dots = 0;
    for (int i = 0; i < 2; ++i) {
        const auto& next = menu_frames_[i];
        const auto& previous = menu_frames_[i + 1];
        if (!next.valid || !previous.valid || std::abs(tau - next.frame) > 24 || next.frame <= previous.frame ||
            next.frame - previous.frame > 32)
            continue; // a zoom slows the redraws
        int matches = 0, dots = 0;
        for (const auto& star : next.stars) {
            if (!star.colour)
                continue;
            ++dots;
            if (index[size_t(star.y) * kFrameWidth + star.x] == star.colour)
                ++matches;
        }
        if (matches > best) {
            pair = i;
            best = matches;
            best_dots = dots;
        }
    }
    // GET READY, CONTINUE and the interludes run the same drawing routine
    // with ships in reserve. Confirm the visible buffer is still that scene
    // before overriding the gameplay renderer.
    if (pair < 0) {
        return {};
    }
    const MenuZoom* visible = eff_.zoom != ZoomMode::Original ? visible_menu_zoom(index, pair) : nullptr;
    if (in_game_ && !visible && (best < 2 || best * 3 < best_dots * 2 || !eff_.interp)) {
        return {};
    }
    const auto& b = menu_frames_[pair];
    const int scale = scale_, centre_width = kFrameWidth * scale, height = kFrameHeight * scale;
    const int border = menu_extensions() ? wide_px_ * scale : 0, width = centre_width + 2 * border;
    full_.resize(size_t(width) * height * 4);
    const auto* src = reinterpret_cast<const uint32_t*>(front.data());
    auto* out = reinterpret_cast<uint32_t*>(full_.data());
    auto palette_pixel = [&](int line, int ink) { return menu_pixel(palette, line, ink); };
    for (int y = 0; y < kFrameHeight; ++y) {
        auto* row = out + size_t(y * scale) * width;
        const uint32_t bg = palette_pixel(y, 0);
        std::fill_n(row, border, bg);
        std::fill_n(row + border + centre_width, border, bg);
        for (int x = 0; x < kFrameWidth; ++x) {
            // The font's gradient in steps of one pixel instead of two.
            const int ink = eff_.font_smooth ? font_gradient_ink(index.data(), kFrameWidth, kFrameHeight, x, y) : 0;
            std::fill_n(row + border + x * scale, scale,
                        ink >= kFontMidInk ? palette_pixel(y, ink) : src[size_t(y) * kFrameWidth + x]);
        }
        for (int j = 1; j < scale; ++j)
            std::copy_n(row, width, row + j * width);
    }

    // Only the original plotted stars are removed from the centred picture. They are those of the redraw that is on
    // the screen, which after a slow one is older than the pair; a dot left over from any other goes too, if it is
    // alone (a letter's pixel has neighbours).
    ErasedStars erased{};
    size_t erased_count = 0;
    auto erase = [&](const MenuStar& star, size_t p) {
        erased[erased_count++] = p;
        for (int dy = 0; dy < scale; ++dy)
            std::fill_n(out + size_t(star.y * scale + dy) * width + border + star.x * scale, scale,
                        palette_pixel(star.y, 0));
    };
    auto there = [&](const MenuStar& star) {
        return star.colour && index[size_t(star.y) * kFrameWidth + star.x] == star.colour;
    };
    const MenuStarFrame* shown = &b;
    auto shown_hits = std::count_if(b.stars.begin(), b.stars.end(), there);
    for (const auto& f : menu_frames_)
        if (f.valid)
            if (const auto hits = std::count_if(f.stars.begin(), f.stars.end(), there); hits > shown_hits) {
                shown = &f;
                shown_hits = hits;
            }
    for (const auto& star : shown->stars)
        if (there(star))
            erase(star, size_t(star.y) * kFrameWidth + star.x);
    for (const auto& f : menu_frames_) {
        if (!f.valid || &f == shown)
            continue;
        for (const auto& star : f.stars) {
            if (!there(star) || star.x < 1 || star.x > kFrameWidth - 2 || star.y < 1 || star.y > kFrameHeight - 2)
                continue;
            const size_t p = size_t(star.y) * kFrameWidth + star.x;
            if (erased_count == erased.size() ||
                std::find(erased.begin(), erased.begin() + std::ptrdiff_t(erased_count), p) !=
                    erased.begin() + std::ptrdiff_t(erased_count))
                continue;
            bool alone = true;
            for (int dy = -1; dy <= 1 && alone; ++dy)
                for (int dx = -1; dx <= 1 && alone; ++dx)
                    alone = (!dx && !dy) || !index[size_t(int(p) + dy * kFrameWidth + dx)];
            if (alone)
                erase(star, p);
        }
    }
    const auto erased_end = erased.begin() + erased_count;
    // None of its stars is up and no line is zooming: what is on the screen is the next level being drawn.
    if (eff_.starfield && in_game_ && !visible && !erased_count && !stars_palette_.empty() && tau <= stars_seen_ + 40)
        return dark_stars(tau, stars_palette_);
    // With most of the game's stars on the screen the palette is the scene's own; while the screen is being cleared
    // it is already going, and the starfield keeps the last one.
    const bool whole = erased_count >= 24 || stars_palette_.empty() || tau > stars_seen_ + 40;
    if (eff_.starfield && erased_count >= 24) {
        stars_seen_ = tau;
        stars_palette_ = palette;
    }
    if (eff_.text_fade)
        fade_menu_text(tau, out, width, border, index, palette, erased, erased_count);
    bool zoomed = draw_menu_zoom(visible, tau - 5.0, out, width, border, index, palette);
    if (eff_.zoom != ZoomMode::Original) {
        // A picture can still be on the screen, half way, when the game has moved on to zooming another: fire during
        // a line's zoom sends the logo away at once.
        const MenuZoomImage* also = nullptr;
        for (const auto& f : menu_frames_) {
            const MenuZoom& other = f.zoom;
            if (!f.valid || !other.image || !other.step || other.step >= 16 || other.image.get() == also ||
                (visible && other.image == visible->image) || !zoom_on_screen(other, index))
                continue;
            also = other.image.get();
            zoomed |= draw_menu_zoom(&other, tau - 5.0, out, width, border, index, palette);
        }
        finish_menu_zooms(visible, tau - 5.0, out, width, border, index, palette, zoomed);
    }

    if (eff_.starfield) {
        draw_hd_stars(tau, out, width, border, centre_width, zoomed, index, whole ? palette : stars_palette_, erased,
                      erased_count);
        ++menu_star_frames_;
        return {full_.data(), width, height, scale};
    }
    // Start the field from the game's stars when a scene begins (or the clock jumps).
    if (field_time_ < 0 || tau < field_time_ - 8 || tau > field_time_ + 50)
        seed_field(b);
    field_time_ = tau;
    bool extended = false;
    for (size_t i = 0; i < field_.size(); ++i) {
        FieldStar& star = field_[i];
        for (double out_at = field_exit(star); tau >= out_at; out_at = field_exit(star)) {
            // A new star, as far as the game puts one and anywhere its random words reach.
            uint64_t r = (uint64_t(++star.life) << 8 | i) * 0x9E3779B97F4A7C15ull;
            r = (r ^ (r >> 30)) * 0xBF58476D1CE4E5B9ull;
            r = (r ^ (r >> 27)) * 0x94D049BB133111EBull;
            r ^= r >> 31;
            star.spawn = out_at;
            star.depth = kStarFar;
            star.x = int16_t(r);
            star.y = int16_t(r >> 16);
        }
        const double depth = star.depth - kStarSpeed * std::max(0.0, tau - star.spawn);
        if (depth <= 0)
            continue;
        double px = kFrameWidth / 2 + 16 * star.x / depth, py = kLines / 2 + 16 * star.y / depth;
        if (!eff_.interp)
            px = std::floor(px), py = std::floor(py);
        // One Amiga pixel, placed exactly: each canvas pixel takes the fraction of the star that lies on it.
        const double left = border + px * scale, top = (kFrameTop + py) * scale, right = left + scale,
                     bottom = top + scale;
        const int x0 = std::max(0, int(std::floor(left))), x1 = std::min(width, int(std::ceil(right)));
        const int y0 = std::max(kFrameTop * scale, int(std::floor(top)));
        const int y1 = std::min((kFrameTop + kLines) * scale, int(std::ceil(bottom)));
        // The game's eight brightness steps by depth, passed through gradually.
        const double level = std::min(depth / 1024.0, 7.0);
        const int low = int(level), high = std::min(low + 1, 7);
        for (int sy = y0; sy < y1; ++sy) {
            const double coverage_y = std::min(sy + 1.0, bottom) - std::max(double(sy), top);
            const int line = sy / scale;
            const uint32_t colour =
                blend_linear(palette_pixel(line, menu_star_colours_[size_t(low)]),
                             palette_pixel(line, menu_star_colours_[size_t(high)]), float(level - low));
            for (int sx = x0; sx < x1; ++sx) {
                auto& pixel = out[size_t(sy) * width + sx];
                if (sx >= border && sx < border + centre_width) {
                    // Stars go behind everything: only over colour zero.
                    const size_t p = size_t(line) * kFrameWidth + (sx - border) / scale;
                    if (zoomed) {
                        if (pixel != palette_pixel(line, 0))
                            continue;
                    } else if (index[p] && std::find(erased.begin(), erased_end, p) == erased_end)
                        continue;
                } else {
                    extended = true;
                }
                const double coverage = coverage_y * (std::min(sx + 1.0, right) - std::max(double(sx), left));
                pixel = blend_linear(pixel, colour, float(std::min(coverage, 1.0)));
            }
        }
    }
    ++menu_star_frames_;
    if (extended)
        ++menu_extended_frames_;
    return {full_.data(), width, height, scale};
}

namespace {
uint64_t mix64(uint64_t r) {
    r = (r ^ (r >> 30)) * 0xBF58476D1CE4E5B9ull;
    r = (r ^ (r >> 27)) * 0x94D049BB133111EBull;
    return r ^ (r >> 31);
}
double unit(uint64_t r) {
    return double(r >> 11) / double(1ull << 53);
}
} // namespace

// A new star: as far as the game puts one, anywhere its random words reach, with its own speed (a little slower or
// faster than the game's) and tint.
void Presenter::respawn_hd(HdStar& star, size_t i, double at) {
    const uint64_t r = mix64(mix64((uint64_t(++star.life) << 10 | i) * 0x9E3779B97F4A7C15ull));
    star.spawn = at;
    star.depth = kStarFar;
    star.x = int16_t(r);
    star.y = int16_t(r >> 16);
    star.speed = 0.7 + 0.9 * unit(mix64(r ^ 0x5555));
    star.tint = uint8_t((r >> 40) % 8);
    star.twinkle = float(unit(mix64(r ^ 0xAAAA)) * 6.2831853);
}

double Presenter::hd_exit(const HdStar& star) const {
    const double side = kFrameWidth / 2 + (menu_extensions() ? wide_px_ : 0);
    const double near = std::max({kStarNear, 16.0 * std::abs(star.x) / side, 16.0 * std::abs(star.y) / (kLines / 2)});
    return star.spawn + std::max(0.0, star.depth - near) / (kStarSpeed * star.speed);
}

void Presenter::draw_hd_stars(double tau, uint32_t* out, int width, int border, int centre_width, bool zoomed,
                              const std::vector<uint8_t>& index, const std::vector<uint32_t>& palette,
                              const ErasedStars& erased, size_t erased_count) {
    const int scale = scale_, height = kFrameHeight * scale;
    if (hd_time_ < 0 || tau < hd_time_ - 8 ||
        tau > hd_time_ + 50) { // a scene begins (or the clock jumps): the field fills at once
        for (size_t i = 0; i < hd_field_.size(); ++i) {
            respawn_hd(hd_field_[i], i, tau);
            const double life = (kStarFar - kStarNear) / (kStarSpeed * hd_field_[i].speed);
            hd_field_[i].spawn = tau - life * unit(mix64(uint64_t(i) * 7919 + 13));
            hd_field_[i].life = 0;
        }
    }
    hd_time_ = tau;
    hd_mask_.assign(size_t(width) * size_t(height), 0);
    // With the zoom on the original grid the stars are drawn on that grid too: whole 320-wide pixels, nothing below
    // them. `unit_px` is the geometry unit in canvas pixels, `cell` the canvas pixels drawn together as one.
    const bool grid = eff_.starfield_lowres;
    const double unit_px = grid ? 1.0 : double(scale);
    const int cell = grid ? scale : 1;
    static const float kTint[8][3] = {
        {1, 1, 1}, {0.78f, 0.88f, 1.1f}, {1.1f, 0.96f, 0.74f}, {0.92f, 0.82f, 1.1f}, {0.74f, 1, 1.08f},
        {1, 1, 1}, {0.8f, 0.9f, 1.1f},   {1, 0.92f, 0.82f}};
    for (size_t i = 0; i < hd_field_.size(); ++i) {
        HdStar& star = hd_field_[i];
        for (double out_at = hd_exit(star); tau >= out_at; out_at = hd_exit(star))
            respawn_hd(star, i, out_at);
        const double rate = kStarSpeed * star.speed;
        const double depth = star.depth - rate * std::max(0.0, tau - star.spawn);
        if (depth <= kStarNear * 0.5)
            continue;
        auto project = [&](double d, double& px, double& py) {
            px = kFrameWidth / 2 + 16 * star.x / d;
            py = kLines / 2 + 16 * star.y / d;
        };
        double hx, hy, tx, ty;
        project(depth, hx, hy);
        project(depth + rate * 1.5, tx, ty); // where it was a moment ago: the streak's tail
        double length = std::hypot(hx - tx, hy - ty);
        if (length > 30) { // a very near star: the tail is cut
            tx = hx + (tx - hx) * 30 / length;
            ty = hy + (ty - hy) * 30 / length;
            length = 30;
        }
        const double near = std::clamp(1.0 - (depth - kStarNear) / 4096.0, 0.0, 1.0);
        const double level = std::min(depth / 1024.0, 7.0);
        const int low = int(level), high = std::min(low + 1, 7);
        const double radius = (0.5 + 0.7 * near) * unit_px;
        const double glow = 0.78 + 0.22 * std::sin(tau * 0.31 + double(star.twinkle)); // a little twinkle
        // Geometry in units from the picture's left edge (a pixel's centre is at +0.5): canvas pixels, or grid pixels.
        const double ax = tx * unit_px, ay = (kFrameTop + ty) * unit_px, bx = hx * unit_px,
                     by = (kFrameTop + hy) * unit_px;
        const double dx = bx - ax, dy = by - ay, len2 = dx * dx + dy * dy;
        const int x0 = std::max(0, border + int(std::floor(std::min(ax, bx) - radius - 1)) * cell);
        const int x1 = std::min(width, border + int(std::ceil(std::max(ax, bx) + radius + 1)) * cell);
        const int y0 = std::max(kFrameTop * scale, int(std::floor(std::min(ay, by) - radius - 1)) * cell);
        const int y1 = std::min((kFrameTop + kLines) * scale, int(std::ceil(std::max(ay, by) + radius + 1)) * cell);
        const float* tint = kTint[star.tint];
        for (int sy = y0; sy < y1; ++sy) {
            const int line = sy / scale;
            const uint32_t game =
                blend_linear(menu_pixel(palette, line, menu_star_colours_[size_t(low)]),
                             menu_pixel(palette, line, menu_star_colours_[size_t(high)]), float(level - low));
            // The game's colour far away, a tinted white near.
            const float mixed = float(0.25 + 0.75 * near);
            const float shine = float((0.6 + 0.4 * near) * glow);
            const auto channel = [&](int shift, float t) {
                const float g = float((game >> shift) & 255);
                return uint32_t(std::clamp(g + (std::min(255.0f, 255.0f * t * shine) - g) * mixed, 0.0f, 255.0f));
            };
            const uint32_t colour =
                0xFF000000u | channel(0, tint[0]) | channel(8, tint[1]) << 8 | channel(16, tint[2]) << 16;
            const uint32_t background = menu_pixel(palette, line, 0);
            for (int sx = x0; sx < x1; ++sx) {
                // The sample point: the pixel's centre, or the centre of the grid pixel it belongs to.
                const double px = std::floor(double(sx - border) / cell) + 0.5,
                             py = std::floor(double(sy) / cell) + 0.5;
                double t = len2 > 1e-9 ? ((px - ax) * dx + (py - ay) * dy) / len2 : 1.0;
                t = std::clamp(t, 0.0, 1.0);
                const double ex = ax + dx * t - px, ey = ay + dy * t - py;
                const double alpha = std::clamp(radius + 0.5 - std::hypot(ex, ey), 0.0, 1.0) * (0.08 + 0.92 * t * t);
                if (alpha <= (grid ? 0.3 : 0.004))
                    continue;
                const size_t at = size_t(sy) * size_t(width) + size_t(sx);
                uint32_t& pixel = out[at];
                if (sx >= border && sx < border + centre_width && !hd_mask_[at]) {
                    // Stars go behind everything: only over colour zero (and over the game's own stars, which were
                    // removed).
                    const size_t p = size_t(line) * kFrameWidth + size_t(sx - border) / size_t(scale);
                    if (zoomed) {
                        if (pixel != background)
                            continue;
                    } else if (index[p] && std::find(erased.begin(), erased.begin() + std::ptrdiff_t(erased_count),
                                                     p) == erased.begin() + std::ptrdiff_t(erased_count)) {
                        continue;
                    }
                }
                hd_mask_[at] = 1;
                pixel = blend_linear(pixel, colour, float(alpha));
            }
        }
    }
}

void Presenter::configure(Machine& m, const PresentOptions& o, int lines_per_frame, bool keep_capture) {
    eff_ = o;
    keep_capture_ = keep_capture;
    const bool extend = eff_.extension != SceneryExtension::Off;
    wide_px_ = extend ? int(std::lround((kLines * 16.0 / 9 - kFrameWidth) / 2)) : 0;
    if (interpolating() || menu_extensions())
        attach_menu_stars(m);
    if ((extend || ((eff_.bottom || eff_.rotate) && eff_.interp)) && !edge_bob_hook_ && layout_ == &kDiskLayout &&
        m.read32(0x129A) == 0x6100FDE2) {
        edge_bob_hook_ = true;
        m.add_trap(0x129A, [this](Machine& mm) {
            if (ip_)
                ip_->capture.capture_edge_bob(mm);
        });
        if (m.read32(0x137C) == 0x6100FD00)
            m.add_trap(0x137C, [this](Machine& mm) {
                if (ip_)
                    ip_->capture.capture_edge_bob(mm, true);
            });
        if (m.read32(0x1444) == 0x6100FC16)
            m.add_trap(0x1444, [this](Machine& mm) {
                if (ip_)
                    ip_->capture.capture_under_walls(mm);
            });
        if (m.read32(0x5864) == 0x0C680138 && m.read32(0x587C) == 0x30BC0004)
            m.add_trap(0x587C, [this](Machine& mm) {
                if (ip_)
                    ip_->capture.retire_edge_shot(mm, false);
            });
        if (m.read32(0x57D8) == 0x0C680140 && m.read32(0x57E8) == 0x30BC0004)
            m.add_trap(0x57E8, [this](Machine& mm) {
                if (ip_)
                    ip_->capture.retire_edge_shot(mm, true);
            });
    }
    scale_ = eff_.interp || eff_.zoom != ZoomMode::Original ? std::clamp(eff_.scale, 1, 4) : 1;
    const bool need = eff_.interp || keep_capture || extend;
    if (need && !ip_) {
        ip_ = std::make_unique<InterpPresenter>();
        ip_->capture.layout = layout_;
        ip_->capture.is_second_ship = second_ship;
        ip_->attach(m, lines_per_frame);
    } else if (!need && ip_) {
        ip_->detach(m);
        ip_.reset();
    }
    if (ip_) {
        ip_->interp.opt.scale = scale_;
        ip_->interp.opt.threads = eff_.render_threads;
        ip_->interp.opt.grid = eff_.grid;
        ip_->interp.opt.wide = wide_px_;
        ip_->interp.opt.extension = extend ? eff_.extension : SceneryExtension::Off;
        ip_->capture.edge_width = extend ? wide_px_ : 0;
        ip_->interp.opt.bottom = eff_.bottom && eff_.interp && layout_ == &kDiskLayout;
        ip_->interp.opt.shade = eff_.bottom_shade;
        ip_->capture.below = ip_->interp.opt.bottom;
        ip_->interp.opt.rotate = eff_.rotate && eff_.interp && layout_ == &kDiskLayout;
        ip_->interp.opt.turn_grid = eff_.turn_grid;
        ip_->interp.opt.turn_between = eff_.turn_between;
        ip_->capture.rotate = ip_->interp.opt.rotate;
        ip_->interpolate = eff_.interp;
    }
}

void Presenter::reset() {
    if (ip_)
        ip_->capture.reset();
    menu_frames_ = {};
    drawing_menu_ = {};
    shop_.clear();
    field_time_ = -1;
    pending_zoom_ = {};
    zoom_image_.reset();
    zoom_runs_ = {};
    continue_screen_ = false;
    entry_from_ = entry_to_ = -1;
    stars_seen_ = stars_shown_ = -1;
    stars_palette_.clear();
}

void Presenter::observe(const Machine& m, const std::vector<uint8_t>& front) {
    if (ip_)
        ip_->capture.note_frame(m);
    auto long_at = [&m](uint32_t a) {
        return uint32_t(m.chip[a]) << 24 | uint32_t(m.chip[a + 1]) << 16 | uint32_t(m.chip[a + 2]) << 8 | m.chip[a + 3];
    };
    auto word_at = [&m](uint32_t a) { return int(int16_t(m.chip[a] << 8 | m.chip[a + 1])); };
    // The shop module is running: its music driver is installed. The ending after the last guardian is the same module.
    const bool shop = eff_.interp && layout_ == &kDiskLayout && m.chip.size() > 0x56C02 && long_at(0x2090) == 0x6477C &&
                      long_at(0x649C6) == 0x08F90001;
    if (!shop) {
        shop_.clear();
        shop_drawing_ = {};
        return;
    }
    constexpr uint32_t kOutlines[] = {0x5721C, 0x5731C, 0x573CC, 0x574CC, 0x575CC, 0x5767C};
    for (size_t i = 0; i < shop_masks_.size(); ++i) { // a sprite: hotspot, width, rows - 1; per row 4 planes and a mask
        ShopMask& mask = shop_masks_[i];
        mask.height = std::clamp(word_at(kOutlines[i] + 6) + 1, 0, int(mask.rows.size()));
        for (int r = 0; r < mask.height; ++r)
            mask.rows[size_t(r)] = long_at(kOutlines[i] + 24 + 20 * uint32_t(r));
    }
    // The game sets the positions, draws the back buffer with them and swaps: a picture belongs to the positions there
    // were while its buffer was the back one.
    ShopMotion now;
    now.door = std::clamp(word_at(0x4EC), 0, 48);
    now.cover = std::clamp(word_at(0x4EE), 0, 68);
    for (size_t i = 0; i < now.cell.size(); ++i)
        now.cell[i] = int8_t(std::clamp(word_at(0x56AC2 + uint32_t(i) * 16), -9, 0));
    const uint32_t back = long_at(0x406), shown = long_at(0x40A);
    if (back != shown) {
        auto& slot = shop_drawing_[shop_drawing_[0].first == back || !shop_drawing_[0].first ? 0 : 1];
        slot = {back, now};
    }
    if (!shop_.empty() && shop_.back().buffer == shown) {
        if (shop_.back().rgba != front) // drawn straight into the picture on display (text, the end of a swap)
            shop_.back().rgba = front;
        return;
    }
    ShopMotion motion = now;
    for (const auto& [buffer, drawn] : shop_drawing_)
        if (buffer == shown)
            motion = drawn;
    if (shop_.size() == 6)
        shop_.erase(shop_.begin());
    shop_.push_back({double(m.frame), front, shown, motion});
}

// The newest picture that had appeared by tau is reached from the one before it over the time that one had lasted: one
// picture of latency, as gameplay has one step. A frame is left for the new picture to be complete.
Canvas Presenter::shop_at(double tau) {
    if (shop_.empty())
        return {};
    // A picture with nothing sliding in it, at the same scale as the ones with something: the filters and the shader
    // treat a picture of another size differently, and the shop would turn softer whenever its doors stop.
    auto still = [this](const ShopPicture& p) {
        const int S = scale_, W = kFrameWidth * S, H = kFrameHeight * S;
        shop_mix_.resize(size_t(W) * size_t(H) * 4);
        const uint32_t* src = reinterpret_cast<const uint32_t*>(p.rgba.data());
        uint32_t* out = reinterpret_cast<uint32_t*>(shop_mix_.data());
        for (int Y = 0; Y < H; ++Y) {
            uint32_t* row = out + size_t(Y) * size_t(W);
            if (Y % S)
                std::memcpy(row, row - W, size_t(W) * 4);
            else
                for (int X = 0; X < W; ++X)
                    row[X] = src[size_t(Y / S) * kFrameWidth + size_t(X / S)];
        }
        return Canvas{shop_mix_.data(), W, H, S};
    };
    size_t k = shop_.size();
    while (k > 1 && shop_[k - 1].time + 1 > tau)
        --k;
    const ShopPicture& b = shop_[k - 1];
    if (k == 1)
        return still(b);
    const ShopPicture& a = shop_[k - 2];
    double span = b.time - a.time;
    if (span > 6) // after a still stretch: the usual pace
        span = 3;
    const double f = std::max((tau - b.time - 1) / std::max(span, 1.0), 0.0);
    if (f >= 1)
        return still(b);

    const ShopMotion &ma = a.motion, &mb = b.motion;
    auto slides = [](int from, int to, int most) { return from != to && std::abs(to - from) <= most; };
    auto lines = [](int8_t cell) { return -3 * cell; };
    bool moving = slides(ma.door, mb.door, 8) || slides(ma.cover, mb.cover, 8);
    for (size_t i = 0; i < ma.cell.size(); ++i)
        moving |= slides(lines(ma.cell[i]), lines(mb.cell[i]), 6);
    if (!moving)
        return still(a);

    const int S = scale_, W = kFrameWidth * S;
    shop_mix_.resize(size_t(W) * size_t(kFrameHeight * S) * 4);
    uint32_t* out = reinterpret_cast<uint32_t*>(shop_mix_.data());
    auto pixels = [](const ShopPicture& p) { return reinterpret_cast<const uint32_t*>(p.rgba.data()); };
    auto at = [](const uint32_t* p, int x, int line) { return p[size_t(line + kFrameTop) * kFrameWidth + size_t(x)]; };
    const uint32_t* pa = pixels(a);
    for (int Y = 0; Y < kFrameHeight * S; ++Y)
        for (int X = 0; X < W; ++X)
            out[size_t(Y) * size_t(W) + size_t(X)] = pa[size_t(Y / S) * kFrameWidth + size_t(X / S)];
    auto put = [&](int X, int Y, uint32_t v) { out[size_t(Y + kFrameTop * S) * size_t(W) + size_t(X)] = v; };

    // A door at position o covers its `body` lines whole and, along its outline, what the masks of its three pieces
    // cover from line `top` on; dir is +1 for a door that comes down as it closes and -1 for one that goes up.
    struct Lines {
        int from, to;
        bool has(int q) const { return q >= from && q <= to; }
    };
    struct Door {
        int dir;
        Lines (*body)(int o);
        const ShopMask* pieces;
        int (*top)(int o, int height);
    };
    static constexpr Lines none{1, 0};
    const Door upper{+1, [](int o) { return o > 8 ? Lines{9, o} : none; }, shop_masks_.data(),
                     [](int o, int) { return o + 1; }};
    const Door lower{-1, [](int o) { return o > 8 ? Lines{113 - o, 104} : none; }, shop_masks_.data() + 3,
                     [](int o, int height) { return 113 - o - height; }};
    const Door text{-1, [](int o) { return o > 0 ? Lines{183 - o, 182} : none; }, nullptr, nullptr};
    auto covers = [](const Door& door, int o, int x, int q) {
        if (door.body(o).has(q))
            return true;
        if (!door.pieces || o <= 0)
            return false;
        const ShopMask& piece = door.pieces[(x - 215) / 32];
        const int row = q - door.top(o, piece.height);
        return row >= 0 && row < piece.height && (piece.rows[size_t(row)] >> (31 - (x - 215) % 32) & 1) != 0;
    };
    auto draw_doors = [&](std::initializer_list<const Door*> doors, int oa, int ob, Lines window) {
        if (!slides(oa, ob, 8))
            return;
        const bool closing = ob > oa;
        const uint32_t* L = pixels(closing ? b : a); // the more closed picture: the doors come from it
        const uint32_t* O = pixels(closing ? a : b); // the more open one: what is behind them does
        const int ol = std::max(oa, ob), os = std::min(oa, ob);
        const int o_sub = int(std::lround((oa + (ob - oa) * f) * S));
        for (int Y = window.from * S; Y < (window.to + 1) * S; ++Y)
            for (int X = 215 * S; X < 311 * S; ++X) {
                const int x = X / S, y = Y / S;
                bool done = false;
                for (const Door* door : doors) {
                    const int src = Y + door->dir * (ol * S - o_sub);
                    const int q = src >= 0 ? src / S : -1;
                    if (window.has(q) && covers(*door, ol, x, q)) {
                        put(X, Y, at(L, x, q));
                        done = true;
                        break;
                    }
                }
                if (done)
                    continue;
                bool behind_door = false;
                for (const Door* door : doors)
                    behind_door |= covers(*door, os, x, y);
                put(X, Y, behind_door ? at(L, x, y) : at(O, x, y));
            }
    };
    draw_doors({&lower, &upper}, ma.door, mb.door, {9, 104});
    draw_doors({&text}, ma.cover, mb.cover, {114, 182});

    // A cell's shutter rolls up: the picture of it with h lines is the lowest h lines of the closed one.
    for (size_t i = 0; i < ma.cell.size(); ++i) {
        const int ha = lines(ma.cell[i]), hb = lines(mb.cell[i]);
        if (!slides(ha, hb, 6))
            continue;
        const uint32_t* L = pixels(hb > ha ? b : a);
        const uint32_t* O = pixels(hb > ha ? a : b);
        const int hl = std::max(ha, hb), h_sub = int(std::lround((ha + (hb - ha) * f) * S));
        const int x0 = 4 + 41 * int(i % 5), y0 = 4 + 41 * int(i / 5);
        for (int rel = 0; rel < 27 * S; ++rel)
            for (int X = x0 * S; X < (x0 + 32) * S; ++X) {
                const int Y = y0 * S + rel;
                put(X, Y, rel < h_sub ? at(L, X / S, (Y + hl * S - h_sub) / S) : at(O, X / S, Y / S));
            }
    }
    return {shop_mix_.data(), W, kFrameHeight * S, S};
}

// The dot a switched-off tube leaves, which the game shows after the shop: it draws it 14 pixels right of the middle
// of its own picture. Nothing else is on the screen then.
Canvas Presenter::centred_dot(const std::vector<uint8_t>& front) {
    if (!eff_.interp || layout_ != &kDiskLayout)
        return {};
    constexpr int left = 172, top = kFrameTop + 100, width = 4, height = 3;
    const uint32_t* f = reinterpret_cast<const uint32_t*>(front.data());
    auto lit = [f](int x, int y) { return (f[size_t(y) * kFrameWidth + size_t(x)] & 0x00FFFFFFu) != 0; };
    if (!lit(left + 1, top + 1))
        return {};
    for (int y = 0; y < kFrameHeight; ++y)
        for (int x = 0; x < kFrameWidth; ++x)
            if (lit(x, y) && (x < left || x >= left + width || y < top || y >= top + height))
                return {};
    const int S = scale_, W = kFrameWidth * S, H = kFrameHeight * S;
    dot_.resize(size_t(W) * size_t(H) * 4);
    uint32_t* out = reinterpret_cast<uint32_t*>(dot_.data());
    std::fill(out, out + size_t(W) * size_t(H), f[0]);
    constexpr int shift = (kFrameWidth - width) / 2 - left;
    for (int Y = top * S; Y < (top + height) * S; ++Y)
        for (int X = left * S; X < (left + width) * S; ++X)
            out[size_t(Y) * size_t(W) + size_t(X + shift * S)] = f[size_t(Y / S) * kFrameWidth + size_t(X / S)];
    return {dot_.data(), W, H, S};
}

Canvas Presenter::faithful(const std::vector<uint8_t>& front) {
    return {front.data(), kFrameWidth, kFrameHeight, 1};
}

bool Presenter::held_matches(const Step& s, const std::vector<uint8_t>& front) {
    const uint32_t* f = reinterpret_cast<const uint32_t*>(front.data());
    uint64_t h = 0xcbf29ce484222325ull;
    for (size_t i = size_t(kFrameTop) * kFrameWidth, n = i + size_t(kPlayfieldLines) * kFrameWidth; i < n; ++i)
        h = (h ^ f[i]) * 0x100000001b3ull;
    if (held_index_ == s.index && held_hash_ == h)
        return held_ok_;
    held_index_ = s.index;
    held_hash_ = h;
    std::vector<uint8_t> pic;
    Interpolator::picture(s, 1, pic);
    const uint32_t* p = reinterpret_cast<const uint32_t*>(pic.data());
    held_ok_ = true;
    for (size_t i = 0, n = size_t(kPlayfieldLines) * kFrameWidth; i < n && held_ok_; ++i)
        held_ok_ = (p[i] | 0xFF000000u) == (f[size_t(kFrameTop) * kFrameWidth + i] | 0xFF000000u);
    return held_ok_;
}

Canvas Presenter::at(double tau, const std::vector<uint8_t>& front, ShipInput ship) {
    level_shown_ = false;
    return level_faded(tau, scene_at(tau, front, ship));
}

// A level comes on from black, and when it is left (for the shop, a loading screen, GET READY after a lost ship) its
// last picture goes dark before what follows is shown: the game itself cuts. Measured in emulated frames.
Canvas Presenter::level_faded(double tau, const Canvas& scene) {
    constexpr double kFadeIn = 30, kFadeOut = 20;
    const double elapsed = light_time_ < 0 ? 0.0 : std::clamp(tau - light_time_, 0.0, 8.0);
    light_time_ = tau;
    if (!eff_.level_fade) {
        level_light_ = 1;
        level_left_ = false;
        return scene;
    }
    Canvas picture = scene;
    if (level_shown_) {
        level_light_ = std::min(1.0, level_light_ + elapsed / kFadeIn);
        level_left_ = true;
    } else if (level_left_ && level_light_ > 0 && level_canvas_.rgba == level_.data() &&
               level_.size() == size_t(level_canvas_.w) * size_t(level_canvas_.h) * 4) {
        level_light_ = std::max(0.0, level_light_ - elapsed / kFadeOut);
        picture = level_canvas_;
    } else {
        level_left_ = false;
        level_light_ = 0;
        return scene;
    }
    // Still at full light on the first frame after the level was left (the clock had not moved): its picture, not
    // what follows it.
    if (level_light_ >= 1)
        return picture;
    if (level_light_ <= 0 && !level_shown_) {
        level_left_ = false;
        return scene;
    }
    const size_t n = size_t(picture.w) * size_t(picture.h);
    dimmed_.resize(n * 4);
    const uint32_t k = uint32_t(std::lround(level_light_ * 256.0));
    const auto* from = reinterpret_cast<const uint32_t*>(picture.rgba);
    auto* to = reinterpret_cast<uint32_t*>(dimmed_.data());
    for (size_t i = 0; i < n; ++i) {
        const uint32_t c = from[i];
        to[i] = (c & 0xFF000000u) | (((c & 0x00FF00FFu) * k >> 8) & 0x00FF00FFu) |
                (((c & 0x0000FF00u) * k >> 8) & 0x0000FF00u);
    }
    return {dimmed_.data(), picture.w, picture.h, picture.scale};
}

Canvas Presenter::scene_at(double tau, const std::vector<uint8_t>& front, ShipInput ship) {
    if (intro_.active() && video_)
        return {intro_.render(tau, front, video_->front_palettes(), intro_scale_), kFrameWidth * intro_scale_,
                kFrameHeight * intro_scale_, intro_scale_};
    if (auto dot = centred_dot(front); dot.rgba)
        return dot;
    if (auto shop = shop_at(tau); shop.rgba)
        return shop;
    if (auto menu = menu_stars(tau, front); menu.rgba) {
        stars_shown_ = tau;
        return menu;
    }
    const bool replay = ip_ && (eff_.interp || wide_px_ > 0);
    if (!replay)
        return faithful(front);
    if (eff_.interp && in_game_ && menu_stars_active()) {
        // The game cuts to black when a ship is lost, and draws its stars for a few frames before the starfield has two
        // redraws to go by. The last step of the game is not held over either.
        size_t lit = 0;
        for (size_t i = 0; i < front.size() && lit < 600; i += 4)
            lit += (front[i] | front[i + 1] | front[i + 2]) != 0;
        const auto& first = menu_frames_[0];
        const bool stars_coming = first.valid && double(first.frame) >= tau - 8;
        if (!lit || (stars_coming && lit < 600)) {
            if (stars_coming)
                return between_scenes(tau);
            const int S = scale_, W = (kFrameWidth + 2 * wide_px_) * S, H = kFrameHeight * S;
            full_.resize(size_t(W) * size_t(H) * 4);
            std::fill_n(reinterpret_cast<uint32_t*>(full_.data()), size_t(W) * size_t(H), 0xFF000000u);
            return {full_.data(), W, H, S};
        }
    }
    const int S = scale_, WS = wide_px_ * S, Wc = kFrameWidth * S, W = Wc + 2 * WS, H = kFrameHeight * S;
    level_.resize(size_t(W) * size_t(H) * 4);
    uint32_t* out = reinterpret_cast<uint32_t*>(level_.data());
    uint32_t* centre = out + WS;
    bool have = replay && ip_->frame(tau, centre + size_t(kFrameTop * S) * size_t(W), size_t(W), ship);
    // A game pause stops the steps, and the frame on display stays the held step's picture: keep showing that picture
    // composed (surround) instead of the original frame. A load or a menu changes the frame, and then it is shown as
    // is.
    if (!have && replay && wide_px_ > 0 && ip_->held() && held_matches(*ip_->held(), front))
        have = ip_->frame_held(centre + size_t(kFrameTop * S) * size_t(W), size_t(W));
    if (!have) {
        // After GET READY the level is in the picture, at full brightness, a couple of frames before its fade starts.
        if (eff_.interp && in_game_ && stars_shown_ >= 0 && tau >= stars_shown_ && tau <= stars_shown_ + 8)
            return between_scenes(tau);
        return faithful(front);
    }
    // The faithful frame outside the display window, where there is no step picture, and in the whole centre
    // unless interpolation changes it (the surround alone keeps the frame exact).
    // Without interpolation the status panel is the frame's too: the CPU updates it in place after the swap.
    const bool exact = !eff_.interp;
    const uint32_t* f = reinterpret_cast<const uint32_t*>(front.data());
    // Each frame line is replicated S times: the first canvas row of a line is expanded, the others copy it.
    bool copy_up = false;
    for (int y = 0; y < H; ++y) {
        const bool window = y >= kFrameTop * S && y < (kFrameTop + kLines) * S;
        const bool panel = y >= (kFrameTop + kPlayfieldLines) * S && window;
        if (window && have && !exact && !(panel && !eff_.interp)) {
            copy_up = false;
            continue;
        }
        uint32_t* dst = centre + size_t(y) * size_t(W);
        if (copy_up && y % S) {
            std::memcpy(dst, dst - W, size_t(Wc) * 4);
        } else {
            const uint32_t* src = f + size_t(y / S) * kFrameWidth;
            switch (S) {
                case 2:
                    for (int x = 0; x < kFrameWidth; ++x)
                        dst[2 * x] = dst[2 * x + 1] = src[x];
                    break;
                case 3:
                    for (int x = 0; x < kFrameWidth; ++x)
                        dst[3 * x] = dst[3 * x + 1] = dst[3 * x + 2] = src[x];
                    break;
                case 4:
                    for (int x = 0; x < kFrameWidth; ++x)
                        dst[4 * x] = dst[4 * x + 1] = dst[4 * x + 2] = dst[4 * x + 3] = src[x];
                    break;
                default:
                    for (int x = 0; x < Wc; ++x)
                        dst[x] = src[x / S];
            }
        }
        copy_up = true;
        if (WS && !(window && have)) {
            std::fill(dst - WS, dst, 0xFF000000u);
            std::fill(dst + Wc, dst + Wc + WS, 0xFF000000u);
        }
    }
    level_shown_ = true;
    level_canvas_ = {level_.data(), W, H, S};
    return level_canvas_;
}

void PresentClock::frame_done(uint64_t now_ns, double frames) {
    newest_ = frames;
    extra_ = std::max(0.0, extra_ - 0.0001);
    const double target = frames - lag - extra_;
    if (!valid_) {
        valid_ = true;
        t0_ = now_ns;
        tau0_ = last_ = target;
        rate_ = 1;
        integ_ = filtered_ = 0;
        ++snaps_;
        return;
    }
    const double pred = tau0_ + (double(now_ns) - double(t0_)) / frame_ns_ * rate_;
    const double e = target - pred;
    if (std::fabs(e) > 4) { // far off (stall, catch-up burst): start again here
        t0_ = now_ns;
        tau0_ = last_ = target;
        rate_ = 1;
        integ_ = filtered_ = 0;
        ++snaps_;
        return;
    }
    // Continue from the predicted position and steer the speed towards the target, gently: the frames arrive in
    // bursts paced by the audio device, so the error is filtered first and the speed never leaves 1 by more than
    // 1 % (a faster correction shows as scrolling that speeds up and slows down). The lag covers the bursts.
    t0_ = now_ns;
    tau0_ = pred;
    filtered_ += (e - filtered_) * 0.04;
    integ_ = std::clamp(integ_ + 0.0004 * filtered_, -0.006, 0.006);
    rate_ = std::clamp(1.0 + 0.008 * filtered_ + integ_, 0.99, 1.01);
}

double PresentClock::tau(uint64_t display_ns) {
    if (!valid_)
        return newest_;
    double v = tau0_ + (double(display_ns) - double(t0_)) / frame_ns_ * rate_;
    if (v > newest_)
        extra_ = std::min(kMaxExtra, extra_ + 0.1); // caught up: stay further behind
    v = std::clamp(v, last_, std::max(last_, newest_));
    last_ = v;
    return v;
}

uint64_t VsyncTimeline::next(uint64_t now_ns) {
    const double now = double(now_ns);
    if (!init_ || origin_ + double(slot_) * period_ > now + 3 * period_) { // first present, or ran ahead
        if (init_)
            ++resyncs_;
        init_ = true;
        origin_ = now;
        slot_ = 0;
        return now_ns;
    }
    int64_t s = int64_t(std::floor((now - origin_) / period_)) + 1;
    slot_ = std::max(s, slot_ + 1);
    return uint64_t(origin_ + double(slot_) * period_);
}

void VsyncTimeline::set_mode_period(double period_ns) {
    if (period_ns != mode_) {
        mode_ = period_ns;
        measured_ = false;
        intervals_.clear();
    }
    if (!measured_)
        period_ = mode_;
}

void VsyncTimeline::presented(uint64_t now_ns, bool vblank) {
    if (!init_)
        return;
    if (!vblank)
        intervals_.clear();
    else if (last_) {
        intervals_.push_back(double(now_ns - last_));
        if (intervals_.size() == 32) {
            // Missed refreshes give multiples of the period, so the median is the period while most presents
            // make their refresh.
            std::nth_element(intervals_.begin(), intervals_.begin() + 16, intervals_.end());
            double med = intervals_[16], sum = 0;
            int n = 0;
            for (double d : intervals_)
                if (std::fabs(d - med) < 0.25 * med) {
                    sum += d;
                    ++n;
                }
            med = sum / n; // the mean of the intervals near the median
            if (med > 0.4 * mode_ && med < 4 * mode_ && std::fabs(med - period_) > 0.005 * period_) {
                period_ = med;
                measured_ = true;
            }
            intervals_.clear();
        }
    }
    last_ = now_ns;
    const double err = double(now_ns) - (origin_ + double(slot_) * period_);
    if (std::fabs(err) > 1.5 * period_) { // missed refreshes or a stall: re-anchor on this present
        origin_ = double(now_ns) - double(slot_) * period_;
        ++resyncs_;
    } else {
        origin_ += 0.05 * err;
    }
}

} // namespace x2::modern
