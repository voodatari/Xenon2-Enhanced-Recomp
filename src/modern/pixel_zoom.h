// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace x2::modern {

struct ZoomPose {
    double x, y, scale;
};

inline ZoomPose zoom_between(ZoomPose a, ZoomPose b, double phase) {
    phase = std::clamp(phase, 0.0, 1.0);
    return {std::lerp(a.x, b.x, phase), std::lerp(a.y, b.y, phase), std::lerp(a.scale, b.scale, phase)};
}

// Quantize once on the native grid. Each destination pixel selects a source
// colour by exact integer area coverage. This keeps fine edges from flickering
// as a nearest-neighbour sample moves across them, without blending colours.
template <class Plot>
void raster_zoom(const uint8_t* pixels, int width, int height, ZoomPose pose, int clip_width, int clip_top,
                 int clip_bottom, Plot plot) {
    const int left = int(std::lround(pose.x)), top = int(std::lround(pose.y));
    const int columns = int(std::lround(width * pose.scale));
    const int rows = int(std::lround(height * pose.scale));
    if (columns <= 0 || rows <= 0)
        return;
    std::array<int, 256> area{};
    std::array<uint8_t, 255> touched;
    for (int y = std::max(top, clip_top); y < std::min(top + rows, clip_bottom); ++y) {
        const int y0 = (y - top) * height, y1 = y0 + height;
        const int centre_y = (y0 + y1) / (2 * rows);
        for (int x = std::max(left, 0); x < std::min(left + columns, clip_width); ++x) {
            const int x0 = (x - left) * width, x1 = x0 + width;
            const int centre_x = (x0 + x1) / (2 * columns);
            const uint8_t centre = pixels[size_t(centre_y) * width + centre_x];
            if (columns == width && rows == height) {
                plot(x, y, centre);
                continue;
            }
            size_t count = 0;
            int coverage = 0;
            for (int sy = y0 / rows; sy <= (y1 - 1) / rows; ++sy) {
                const int dy = std::min(y1, (sy + 1) * rows) - std::max(y0, sy * rows);
                for (int sx = x0 / columns; sx <= (x1 - 1) / columns; ++sx) {
                    const uint8_t ink = pixels[size_t(sy) * width + sx];
                    if (!ink)
                        continue;
                    const int weight = dy * (std::min(x1, (sx + 1) * columns) - std::max(x0, sx * columns));
                    if (!area[ink])
                        touched[count++] = ink;
                    area[ink] += weight;
                    coverage += weight;
                }
            }
            uint8_t best = 0;
            if (2 * coverage > width * height || (2 * coverage == width * height && centre)) {
                for (size_t i = 0; i < count; ++i) {
                    const uint8_t ink = touched[i];
                    if (area[ink] > area[best] || (area[ink] == area[best] && ink == centre))
                        best = ink;
                }
            }
            for (size_t i = 0; i < count; ++i)
                area[touched[i]] = 0;
            plot(x, y, best);
        }
    }
}

} // namespace x2::modern
