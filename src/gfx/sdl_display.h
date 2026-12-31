// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 the xenon2-recomp authors
// SDL3 window with square pixels and optional Vulkan shaders.
#pragma once
#include "vulkan_effects.h"

#include <SDL3/SDL.h>

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace x2 {

class SdlDisplay {
public:
    ~SdlDisplay();
    bool open(const std::string& title, int width, int height, bool fullscreen, std::string& error,
              const std::string& resolution = "auto");
    // A picture of w x h canvas pixels, `scale` per Amiga pixel, with square pixels.
    // A 256-line frame is cut to the game's 192 lines unless `whole`.
    void present(const uint8_t* rgba, int w, int h, int scale, const View& v, bool whole = false);
    // present() in two parts: the picture into the texture (false if it could not be), then redraw().
    bool upload(const uint8_t* rgba, int w, int h, int scale, bool whole = false);
    // The last picture again, with the view (pause, option changes).
    void redraw(const View& v);
    // Something drawn over every picture, after the picture and before the frame is shown (the in-game menu). It gets
    // the renderer and the size of its output in pixels. Empty (the default) draws nothing, and `present()` and
    // `redraw()` are as they were.
    using OverlayFn = std::function<void(SDL_Renderer*, int out_w, int out_h)>;
    void set_overlay(OverlayFn fn) { overlay_ = std::move(fn); }
    // While on, each picture is drawn into a texture the size of the output and then shown, so the overlay can read
    // back what is behind it (the menu's frosted glass). The renderer's own buffer cannot be read safely: it takes the
    // window's new size only at a later present, and a read outside it crashed SDL (a change to a larger resolution).
    void set_readable(bool on);
    // The renderer, for the overlay's own use (event coordinates).
    SDL_Renderer* renderer() const { return renderer_; }
    void toggle_fullscreen();
    // The full screen modes of the window's display that are 16:9 at 60 Hz, as "1920x1080", smallest first.
    std::vector<std::string> resolutions() const;
    // The mode full screen uses: "auto" (the desktop's) or one of resolutions(); anything else is "auto".
    void set_resolution(const std::string& resolution);
    // Resizes the window to `scale` times the picture (ignored while fullscreen).
    void resize_for_picture();
    // Width of the picture in Amiga pixels (the widescreen surround makes it wider); set_scale() applies it.
    void set_picture_width(int width) { w_ = width; }
    void set_title(const std::string& title);
    bool fullscreen() const { return fullscreen_; }
    bool vsync() const { return vsync_; }
    // Vulkan frame queue depth.
    // Returns whether it is in force (false on other renderers).
    bool set_gpu_wait(bool on);
    // Extra work for the GPU after every picture, so its power saving keeps the clock up: a driver that lowers the
    // clock until the GPU is about half busy otherwise leaves too little time for a picture whenever it grows, and
    // the picture misses its refresh. The amount backs off by itself when the GPU is still on the work of two
    // pictures ago, so it never piles up in front of the pictures.
    void set_gpu_busy(bool on);
    // The GPU was still on the extra work of two pictures ago when the last picture was drawn
    bool gpu_late() const { return busy_late_; }
    const char* renderer_name() const;
    // Refresh rate of the window's display, 0 if unknown.
    float refresh_hz() const;
    // Waits for the next vertical blank of the display the window is on. False, at once, where the system has no way
    // to wait for it: a present with vsync does not block until the refresh by itself, so without this the pictures
    // are paced by a clock.
    bool wait_vblank();
    // "" when the output shaders can be used (Vulkan), else why not.
    const std::string& shader_error() const { return shader_error_; }
    // Text screen (first-run import) in SDL's built-in 8x8 debug font: lines of 0xRRGGBB text, word-wrapped to
    // the window width at about 80 columns.
    struct TextLine {
        std::string text;
        uint32_t rgb;
    };
    void present_text(const std::vector<TextLine>& lines);

private:
    SDL_Window* window_ = nullptr;
    SDL_Renderer* renderer_ = nullptr;
    SDL_Texture* picture_ = nullptr;
    int picture_w_ = 0, picture_h_ = 0; // its size in canvas pixels
    VulkanEffects shader_;
    std::string shader_error_;
    int pic_w_ = 0, pic_h_ = 0; // the picture last uploaded, in Amiga pixels
    OverlayFn overlay_;
    bool readable_ = false;
    SDL_Texture* readable_tex_ = nullptr;
    int readable_w_ = 0, readable_h_ = 0;
    int w_ = 0, h_ = 0;
    bool fullscreen_ = false, vsync_ = false;
    unsigned vblank_adapter_ = 0, vblank_source_ = 0;
    uint64_t vblank_checked_ = 0; // when the display under the window was last looked up
    uint64_t vblank_after_ = 0;   // no wait for a vertical blank before this time: the display has just changed mode
    // Before and after the display changes mode: the GPU is let finish its work first, and the vertical blank is looked
    // up again once the new mode has settled.
    void before_mode_change();
    void after_mode_change();
#ifndef _WIN32
    void* vblank_ = nullptr; // the system's own vertical blank source (host/display.cpp)
    void vblank_release();
#endif
    std::string resolution_ = "auto";
    // set_gpu_busy(): two textures copied into each other, how many copies, and the fences of the batches after the
    // last two pictures, oldest first.
    void busy_work();
    void busy_check();
    void busy_release();
    bool busy_ = false;
    int busy_copies_ = 1;
    bool busy_late_ = false;
    SDL_GPUTexture* busy_tex_[2] = {};
    SDL_GPUFence* busy_fence_[2] = {};
};

} // namespace x2
