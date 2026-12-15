// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace x2::modern {

// sRGB <-> linear light (0..1), for blending by coverage without making moving edges and dots pulse.
inline const std::array<float, 256>& to_linear() {
    static const auto table = [] {
        std::array<float, 256> t{};
        for (int i = 0; i < 256; ++i) {
            const double c = i / 255.0;
            t[size_t(i)] = float(c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4));
        }
        return t;
    }();
    return table;
}
inline uint32_t to_srgb(float linear) {
    static const auto table = [] {
        std::array<uint8_t, 4096> t{};
        for (int i = 0; i < 4096; ++i) {
            const double c = i / 4095.0;
            const double v = c <= 0.0031308 ? c * 12.92 : 1.055 * std::pow(c, 1 / 2.4) - 0.055;
            t[size_t(i)] = uint8_t(std::lround(v * 255));
        }
        return t;
    }();
    return table[size_t(std::clamp(linear, 0.0f, 1.0f) * 4095.0f + 0.5f)];
}
// `colour` over `under` (RGBA8) covering that fraction of the pixel.
inline uint32_t blend_linear(uint32_t under, uint32_t colour, float coverage) {
    const auto& lin = to_linear();
    uint32_t out = 0xFF000000u;
    for (int shift = 0; shift < 24; shift += 8) {
        const float a = lin[(under >> shift) & 255], b = lin[(colour >> shift) & 255];
        out |= to_srgb(a + (b - a) * coverage) << shift;
    }
    return out;
}

// Draws an indexed image at any position and size on a canvas of `scale` pixels per Amiga pixel. Each canvas pixel
// is the exact area average (in linear light) of the image pixels it covers, so an image that grows, shrinks or
// moves by a fraction of a pixel changes smoothly: no dropped rows, no edges that jump.
//
// (left, top): the image's top-left corner, Amiga pixels. k: Amiga pixels per image pixel. colour(line, ink) gives
// the RGBA8 colour of `ink` on Amiga line `line`. With transparent0, ink 0 lets the canvas show through.
template <class Colour>
void area_zoom(const uint8_t* image, int width, int height, double left, double top, double k, int scale,
               uint32_t* canvas, int canvas_width, int stride, int clip_top, int clip_bottom, bool transparent0,
               Colour colour) {
    if (k <= 0.0 || width <= 0 || height <= 0)
        return;
    const auto& lin = to_linear();
    const double step = 1.0 / (scale * k); // image pixels per canvas pixel
    const int x0 = std::max(0, int(std::floor(left * scale))),
              x1 = std::min(canvas_width, int(std::ceil((left + width * k) * scale)));
    const int y0 = std::max(clip_top, int(std::floor(top * scale))),
              y1 = std::min(clip_bottom, int(std::ceil((top + height * k) * scale)));
    if (x0 >= x1 || y0 >= y1)
        return;

    // The image columns each canvas column covers, as fractions of the canvas pixel.
    struct Span {
        int first, count;
        size_t at;
    };
    std::vector<Span> spans;
    std::vector<float> weights;
    spans.reserve(size_t(x1 - x0));
    for (int x = x0; x < x1; ++x) {
        const double u0 = std::max(0.0, (double(x) / scale - left) / k);
        const double u1 = std::min(double(width), (double(x + 1) / scale - left) / k);
        Span s{int(u0), 0, weights.size()};
        for (int u = s.first; u < width && u < u1; ++u, ++s.count)
            weights.push_back(float((std::min(u1, u + 1.0) - std::max(u0, double(u))) / step));
        spans.push_back(s);
    }

    for (int y = y0; y < y1; ++y) {
        const double v0 = std::max(0.0, (double(y) / scale - top) / k);
        const double v1 = std::min(double(height), (double(y + 1) / scale - top) / k);
        const int line = y / scale;
        uint32_t* row = canvas + size_t(y) * size_t(stride);
        for (int x = x0; x < x1; ++x) {
            const Span& s = spans[size_t(x - x0)];
            float r = 0, g = 0, b = 0, cover = 0;
            uint32_t last = 0;
            int inked = -1;
            float lr = 0, lg = 0, lb = 0;
            for (int v = int(v0); v < height && v < v1; ++v) {
                const float wy = float((std::min(v1, v + 1.0) - std::max(v0, double(v))) / step);
                const uint8_t* src = image + size_t(v) * size_t(width);
                for (int i = 0; i < s.count; ++i) {
                    const uint8_t ink = src[s.first + i];
                    if (transparent0 && !ink)
                        continue;
                    if (int(ink) != inked) {
                        inked = ink;
                        last = colour(line, ink);
                        lr = lin[last & 255];
                        lg = lin[(last >> 8) & 255];
                        lb = lin[(last >> 16) & 255];
                    }
                    const float w = wy * weights[s.at + size_t(i)];
                    r += lr * w;
                    g += lg * w;
                    b += lb * w;
                    cover += w;
                }
            }
            if (cover <= 0.0005f)
                continue;
            if (cover < 0.9995f) {
                const uint32_t under = row[x];
                const float rest = 1.0f - cover;
                r += lin[under & 255] * rest;
                g += lin[(under >> 8) & 255] * rest;
                b += lin[(under >> 16) & 255] * rest;
            }
            row[x] = 0xFF000000u | to_srgb(r) | (to_srgb(g) << 8) | (to_srgb(b) << 16);
        }
    }
}

} // namespace x2::modern
