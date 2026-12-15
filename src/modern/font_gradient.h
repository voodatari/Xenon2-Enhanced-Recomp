// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 the xenon2-recomp authors
// The menu font's gradient in steps of one pixel.
//
// The game draws its big menu letters (GET READY, CONTINUE, the menus) with two gradients of five colours, silver to
// blue-white and dark red to orange, and each colour lasts two pixel rows. Here the second row of each pair is the
// colour half-way to the next one: colour 1, colour 1.5, colour 2, colour 2.5 ... (the last colour of a gradient keeps
// both rows). The half colours are not in the 16-colour palette, so they are inks of their own, 32 and up, that only
// the presenter knows.
#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

namespace x2::modern {

// The palette indices of the gradients, from the top of a letter down.
inline constexpr uint8_t kFontChains[2][5] = {{4, 5, 6, 8, 7}, {12, 13, 15, 3, 2}};
inline constexpr int kFontMidInk = 32; // ink of the half colour between step k and k + 1 of chain c: 32 + 4 * c + k

// The ink for the pixel (x, y) of an image of indices: a half colour where the pixel is the second row of a pair and
// the next colour of its gradient starts right below, else the ink itself.
inline uint8_t font_gradient_ink(const uint8_t* px, int w, int h, int x, int y) {
    const uint8_t ink = px[size_t(y) * size_t(w) + size_t(x)];
    if (y <= 0 || y + 1 >= h || px[size_t(y - 1) * size_t(w) + size_t(x)] != ink)
        return ink;
    const uint8_t below = px[size_t(y + 1) * size_t(w) + size_t(x)];
    for (int c = 0; c < 2; ++c)
        for (int k = 0; k < 4; ++k)
            if (kFontChains[c][k] == ink && kFontChains[c][k + 1] == below)
                return uint8_t(kFontMidInk + 4 * c + k);
    return ink;
}

inline void smooth_font_gradient(std::vector<uint8_t>& px, int w, int h) {
    const std::vector<uint8_t> src = px;
    for (int y = 1; y + 1 < h; ++y)
        for (int x = 0; x < w; ++x)
            px[size_t(y) * size_t(w) + size_t(x)] = font_gradient_ink(src.data(), w, h, x, y);
}

// The two palette indices a half colour lies between.
inline void font_mid_ends(int ink, int& a, int& b) {
    const int code = ink - kFontMidInk;
    a = kFontChains[code / 4][code % 4];
    b = kFontChains[code / 4][code % 4 + 1];
}

// The middle of two 0xAARRGGBB-in-any-order colours, channel by channel (the alpha stays full).
inline uint32_t font_mix(uint32_t p, uint32_t q) {
    uint32_t out = 0xFF000000u;
    for (int s = 0; s < 24; s += 8)
        out |= (((p >> s & 255) + (q >> s & 255) + 1) / 2) << s;
    return out;
}

} // namespace x2::modern
