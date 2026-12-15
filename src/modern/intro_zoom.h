// SPDX-License-Identifier: GPL-3.0-or-later
// The disk intro's zooms, drawn by the host. The 68000 routine at $D1A scales a logo or a letter in 32 sizes by
// dropping rows and columns, one size every few frames (ten a second for the logos). Here it is not run: each call is
// recorded, and the image is drawn at the display rate, at the exact size for the instant shown.
#pragma once

#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <vector>

namespace x2 {
class Machine;
}

namespace x2::modern {

// How the zooming logos and text of the intro and the menus are drawn:
//   Original  the game's own routine (32 sizes, one every few frames, rows and columns dropped)
//   Smooth    the exact size and place at every refresh, each canvas pixel the area average of what it covers
//   Native    the same exact size and place at every refresh, but computed on the original 320 x 200 grid: every
//             pixel stays whole, the colour of what covers most of it, repeated at the canvas scale
enum class ZoomMode { Original, Smooth, Native };

class IntroZoom {
public:
    // Watches the intro now in memory, until stop(). The traps stay, and do nothing afterwards.
    void start(Machine& m);
    void stop() { active_ = false; }
    bool active() const { return active_; }
    void set_mode(ZoomMode mode) { mode_ = mode; }
    // The frame (`front`, 320 x 256, with its per-line palettes) at `scale`, with the zoom of emulated time tau.
    // Returns canvas pixels, 320 * scale by 256 * scale.
    const uint8_t* render(double tau, const std::vector<uint8_t>& front, const std::vector<uint32_t>& palettes,
                          int scale);

private:
    struct Image {
        int width = 0, height = 0;
        std::vector<uint8_t> pixels;
    };
    struct Item {
        std::shared_ptr<const Image> image;
        uint32_t source = 0;
        int x = 0, y = 0;  // top-left at full size, from the screen centre
        int size = 0;      // 32nds
        int size_step = 0; // what the loop adds or takes each time
    };
    struct Step {
        uint32_t frame = 0; // the first frame that shows it
        Item item;          // image == nullptr: nothing zoomed
    };
    void draw_call(Machine& m);
    void swap(Machine& m);
    bool active_ = false, hooked_ = false;
    ZoomMode mode_{};
    Item pending_;
    std::deque<Step> steps_;
    std::map<uint32_t, std::shared_ptr<const Image>> images_;
    std::vector<uint8_t> canvas_;
};

} // namespace x2::modern
