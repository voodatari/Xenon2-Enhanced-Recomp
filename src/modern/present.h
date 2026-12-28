// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 the xenon2-recomp authors
// Presentation stage of the modernisation layer (docs/re-notes/modernisation-design.md, Phases 9b/9c).
// Platform independent: it decides which picture the window shows and when; the SDL window applies the output
// shader.
//
//   PresentOptions  the user's choices (settings.cfg, command line, hotkeys) and the single Faithful switch.
//   Presenter       the picture to show: the faithful frame itself (no copy, so it hashes like Video::front()),
//                   or the interpolated playfield composed over the faithful frame at the canvas scale.
//   PresentClock    maps host display times to emulated time: smooth, monotonic, a fixed lag behind the
//                   newest emulated frame (frames are run when the audio device asks for them, so they arrive
//                   in bursts; the presentation must not).
//   VsyncTimeline   the display time of each present on a fixed refresh grid, so successive presents are
//                   exactly one refresh period apart in emulated time too.
#pragma once
#include "modern/interp.h"
#include "modern/intro_zoom.h"
#include "modern/pixel_zoom.h"
#include "settings.h"

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace x2 {
class Machine;
class Video;
} // namespace x2

namespace x2::modern {

// The faithful frame (Video::front()): kFrameWidth x kFrameHeight, the display window (kLines lines) starting
// at line kFrameTop (DIWSTRT $3A - Video::kFbTop $2C).
constexpr int kFrameWidth = 320, kFrameHeight = 256, kFrameTop = 0x3A - 0x2C;

struct PresentOptions {
    bool interp = false; // interpolated frames between logic steps at the display rate
    ZoomMode zoom = ZoomMode::Original;
    int scale = 3; // interpolation canvas, Amiga pixels x scale
    SceneryExtension extension = SceneryExtension::Off;
    bool font_smooth = true; // the menu font's gradient in steps of one pixel (modernised menu scenes only)
    bool starfield =
        true; // the host's own, denser starfield with streaks in the menu scenes (the game's stars when off)
    bool starfield_lowres = false; // ... drawn in whole Amiga pixels
    bool grid = false;             // experimental: interpolated motion in whole Amiga pixels
    bool bottom = false;           // the scroll goes on behind the status panel (needs interp)
    bool bottom_shade = true;      // darkened there
    bool rotate = false;           // the enemies that turn do it smoothly (modern/rotation.h; needs interp)
    bool turn_grid = false;        // ... in the original's own pixels
    TurnWay turn_way = TurnWay::Enemy; // ... from one of the game's pictures or from all of them
    bool text_fade = false;        // texts of the menu scenes fade in and out instead of popping
    bool level_fade = false;       // a level fades in when it comes on and out when it is left
    bool ships_on_top = false;     // the ships and their accessories are drawn above the enemies (TwoPlayer)
    int render_threads = 0; // bands of one picture drawn in parallel (0: one per core, at most 8); the picture is the
                            // same for any number
};

// A picture to present: RGBA8, w x h, `scale` canvas pixels per Amiga pixel on each axis.
struct Canvas {
    const uint8_t* rgba = nullptr;
    int w = 0, h = 0, scale = 1;
};

// Where the game's own stars are in a picture: those of every recorded redraw, at most.
using ErasedStars = std::array<size_t, 240>;

class Presenter {
public:
    // The game build whose drawing routines and variables the capture watches (modern/layout.h); set before
    // configure().
    void set_layout(const CaptureLayout* layout) { layout_ = layout ? layout : &kDiskLayout; }
    // Which object records are the second player's ship (drawn tinted); see DrawCapture::is_second_ship.
    std::function<bool(uint32_t)> second_ship;
    // Amiga pixels added on each side of the picture by the surround (0 = off).
    int wide() const { return wide_px_; }
    // Applies the options (their effective form) and attaches or detaches the draw capture. keep_capture
    // captures even without interpolation.
    void configure(Machine& m, const PresentOptions& o, int lines_per_frame, bool keep_capture = false);
    const PresentOptions& options() const { return eff_; }
    // Pictures are drawn at the display rate, so the display paces the emulation.
    bool interpolating() const { return eff_.interp || eff_.zoom != ZoomMode::Original || intro_.active(); }
    // The disk intro, from its load until the game starts: its zooms are drawn by the host, on a canvas of `scale`.
    void begin_intro(Machine& m, int scale, ZoomMode zoom) {
        intro_scale_ = scale < 1 ? 1 : scale > 4 ? 4 : scale;
        intro_.set_mode(zoom);
        if (zoom != ZoomMode::Original)
            intro_.start(m);
    }
    void set_intro_zoom(ZoomMode zoom) {
        if (zoom != ZoomMode::Original)
            intro_.set_mode(zoom);
    }
    void end_intro() { intro_.stop(); }
    bool menu_stars_active() const { return menu_star_hooks_ && (interpolating() || menu_extensions()); }
    // The shop is on display. It waits for its swaps as gameplay does, but its pictures are only known once drawn, so
    // nothing of it can be shown ahead of the emulation.
    bool shop_showing() const { return !shop_.empty(); }
    bool menu_scene_recent(uint32_t frame) const {
        return menu_frames_[0].valid && frame >= menu_frames_[0].frame && frame - menu_frames_[0].frame <= 8;
    }
    uint64_t menu_star_frames() const { return menu_star_frames_; }
    uint64_t menu_extended_frames() const { return menu_extended_frames_; }
    uint64_t menu_zoom_frames() const { return menu_zoom_frames_; }
    uint64_t native_zoom_frames() const { return native_zoom_frames_; }
    uint64_t ready_zoom_frames() const { return ready_zoom_frames_; }
    // The faithful picture: `front` itself.
    Canvas faithful(const std::vector<uint8_t>& front);
    // The picture for emulated time tau: the interpolated playfield over the faithful frame when there is a
    // step picture for tau, else faithful(front). With the surround it is (kFrameWidth + 2 wide()) * scale
    // wide; without interpolation its centre is the faithful frame exactly.
    Canvas at(double tau, const std::vector<uint8_t>& front, ShipInput ship = {});
    // After each emulated frame of the game, with the frame it produced: the shop's pictures, which at() blends in
    // time.
    void observe(const Machine& m, const std::vector<uint8_t>& front);
    // The video model whose front frame `at()` is given (its indexed frame feeds the menu starfield and zoom); null:
    // none. The caller turns on Video::set_index_capture. `in_game` (the game has ships) allows the status panel.
    void set_index_source(const Video* v) { video_ = v; }
    void set_in_game(bool in_game) { in_game_ = in_game; }
    // The high-score name entry is waiting for a letter at emulated frame `frame`: while it does, its letters change
    // at once (the text fade is for the menus' pages, not for each letter chosen).
    void note_name_entry(uint32_t frame) {
        if (double(frame) > entry_to_ + 4)
            entry_from_ = frame;
        entry_to_ = frame;
    }
    // Machine reset: forget the captured steps.
    void reset();
    InterpPresenter* interp() { return ip_.get(); }

private:
    struct MenuZoomImage {
        uint32_t source = 0;
        bool smooth = false;
        int width = 0, height = 0;
        std::vector<uint8_t> pixels;
    };
    struct MenuZoom {
        std::shared_ptr<const MenuZoomImage> image;
        int step = 0, native_x = 0, native_y = 0;
        ZoomPose pose{};
        int x = 0, y = 0, width = 0, height = 0;
        uint32_t buffer = 0;
        std::vector<uint8_t> background;
        std::vector<uint8_t> original;
    };
    struct MenuStar {
        int x = 0, y = 0;
        uint8_t colour = 0;
        int world_x = 0, world_y = 0, depth = 0;
    };
    struct MenuStarFrame {
        std::array<MenuStar, 48> stars;
        MenuZoom zoom;
        uint32_t frame = 0;
        bool valid = false;
    };
    // The menus' starfield, run by the host on its own clock: the 68000 moves its stars 17 times a second in whole
    // pixels. It starts from the game's stars and keeps their speed, projection and colours.
    struct FieldStar {
        double spawn = 0, depth = 0; // when it appeared, and how far away it was then
        int x = 0, y = 0;
        uint32_t life = 0;
    };
    void seed_field(const MenuStarFrame& from);
    // The enhanced starfield: many more stars, each with its own speed and tint, streaks when it is near.
    static constexpr int kHdStars = 240;
    struct HdStar {
        double spawn = 0, depth = 0,
               speed = 1; // the time it appeared, how far away it was then, its speed in times the game's
        int x = 0, y = 0;
        uint32_t life = 0;
        uint8_t tint = 0;
        float twinkle = 0;
    };
    void respawn_hd(HdStar& star, size_t i, double at);
    double hd_exit(const HdStar& star) const;
    void draw_hd_stars(double tau, uint32_t* out, int width, int border, int centre_width, bool zoomed,
                       const std::vector<uint8_t>& index, const std::vector<uint32_t>& palette,
                       const ErasedStars& erased, size_t erased_count);
    std::array<HdStar, kHdStars> hd_field_{};
    double hd_time_ = -1;
    std::vector<uint8_t> hd_mask_;
    double field_exit(const FieldStar& star) const; // the time it leaves the picture
    std::array<FieldStar, 48> field_{};
    double field_time_ = -1;
    void attach_menu_stars(Machine& m);
    void capture_menu_zoom(Machine& m, bool logo);
    void finish_menu_zoom(Machine& m, bool logo);
    void capture_zoom_pixels(Machine& m);
    const MenuZoom* visible_menu_zoom(const std::vector<uint8_t>& index, int preferred) const;
    // One zoom as the game played it: the pose of every redraw, so it can be shown on its own continuous clock.
    struct ZoomKey {
        double frame;
        int step;
        ZoomPose pose;
    };
    struct ZoomRun {
        std::shared_ptr<const MenuZoomImage> image;
        std::vector<ZoomKey> keys;
    };
    std::array<ZoomRun, 3> zoom_runs_{}; // newest first
    void record_zoom_key(const MenuStarFrame& frame);
    static std::vector<ZoomKey> zoom_track(const ZoomRun& run);
    void finish_menu_zooms(const MenuZoom* visible, double time, uint32_t* picture, int width, int border,
                           const std::vector<uint8_t>& index, const std::vector<uint32_t>& palette, bool& zoomed);
    void paint_menu_zoom(const MenuZoomImage& image, ZoomPose pose, uint32_t* picture, int width, int border,
                         const std::vector<uint32_t>& palette);
    bool draw_menu_zoom(const MenuZoom* visible, double time, uint32_t* picture, int width, int border,
                        const std::vector<uint8_t>& index, const std::vector<uint32_t>& palette);
    bool menu_extensions() const { return wide_px_ > 0 && eff_.extension != SceneryExtension::Off; }
    Canvas menu_stars(double tau, const std::vector<uint8_t>& front);
    void fade_menu_text(double tau, uint32_t* out, int width, int border, const std::vector<uint8_t>& index,
                        const std::vector<uint32_t>& palette, const ErasedStars& erased, size_t erased_count);
    std::vector<float> fade_level_;     // per pixel of the frame: how much of its text is shown
    std::vector<uint32_t> fade_colour_; // and the colour it had while the game showed it
    double fade_time_ = -1;
    std::array<double, kFrameHeight> fade_hold_{}; // per row: no fading until then, a zoom is on it
    std::array<MenuStarFrame, 5> menu_frames_{};
    static bool zoom_on_screen(const MenuZoom& zoom, const std::vector<uint8_t>& index);
    // The starfield goes on through the few black frames the game shows while it changes module.
    double stars_seen_ = -1;
    std::vector<uint32_t> stars_palette_;
    Canvas dark_stars(double tau, const std::vector<uint32_t>& palette);
    bool continue_screen_ = false; // the last line that zoomed was CONTINUE GAME: its countdown does not fade
    double entry_from_ = -1, entry_to_ = -1; // the name entry's frames (note_name_entry())
    // Between the game and its starfield screens, either way.
    double stars_shown_ = -1;
    Canvas between_scenes(double tau);
    MenuStarFrame drawing_menu_{};
    MenuZoom pending_zoom_;
    std::shared_ptr<const MenuZoomImage> zoom_image_;
    bool menu_star_hooks_ = false;
    bool edge_bob_hook_ = false;
    std::array<uint8_t, 8> menu_star_colours_{};
    uint64_t menu_star_frames_ = 0;
    uint64_t menu_extended_frames_ = 0;
    uint64_t menu_zoom_frames_ = 0;
    uint64_t native_zoom_frames_ = 0;
    uint64_t ready_zoom_frames_ = 0;
    // The shop draws a new picture every three or four frames. What slides in it (the shopkeeper's doors and the
    // shutters of the item cells) is drawn at its position in between; the rest changes when the game changes it.
    struct ShopMotion {
        int door = 0;                  // $4EC: how closed the two doors over the shopkeeper are, 0..48
        int cover = 0;                 // $4EE: how closed the door over the text is, 0..68
        std::array<int8_t, 20> cell{}; // $56AC2: per cell, -9..-1 = its shutter is 27..3 lines high
    };
    struct ShopPicture {
        double time; // the frame it was first on display
        std::vector<uint8_t> rgba;
        uint32_t buffer; // the screen buffer it was drawn in
        ShopMotion motion;
    };
    std::vector<ShopPicture> shop_;
    std::vector<uint8_t> shop_mix_;
    std::array<std::pair<uint32_t, ShopMotion>, 2> shop_drawing_{}; // what each screen buffer is being drawn with
    // The masks of the six pieces that make the doors' outlines (three of the upper door, three of the lower one).
    struct ShopMask {
        int height = 0;
        std::array<uint32_t, 16> rows{};
    };
    std::array<ShopMask, 6> shop_masks_{};
    Canvas shop_at(double tau);
    std::vector<uint8_t> dot_;
    Canvas centred_dot(const std::vector<uint8_t>& front);
    PresentOptions eff_;
    IntroZoom intro_;
    int intro_scale_ = 1;
    const CaptureLayout* layout_ = &kDiskLayout;
    int wide_px_ = 0, scale_ = 1;
    // A held step (game pause): whether the faithful frame still is its picture, remembered per step and frame content.
    bool held_matches(const Step& s, const std::vector<uint8_t>& front);
    uint32_t held_index_ = ~0u;
    uint64_t held_hash_ = 0;
    bool held_ok_ = false;
    bool in_game_ = false;
    const Video* video_ = nullptr;
    bool keep_capture_ = false;
    std::unique_ptr<InterpPresenter> ip_;
    std::vector<uint8_t> full_;
    // The picture at() shows before the level's fades: the level's own picture is drawn in level_, which keeps the
    // last one while it fades out.
    Canvas scene_at(double tau, const std::vector<uint8_t>& front, ShipInput ship);
    Canvas level_faded(double tau, const Canvas& scene);
    std::vector<uint8_t> level_, dimmed_;
    Canvas level_canvas_;
    bool level_shown_ = false; // scene_at() returned the level's picture
    bool level_left_ = false;  // the level was on display and has not faded out yet
    double level_light_ = 0, light_time_ = -1;
};

class PresentClock {
public:
    explicit PresentClock(double frame_ns) : frame_ns_(frame_ns) {}
    // Frames the presentation stays behind the newest emulated frame. tau is asked for the display time of the
    // next refresh, up to one refresh period ahead, and frames arrive up to an audio chunk late, so the window
    // sets lag = kMargin + refresh period / frame period. When tau still catches up with the newest frame the
    // clock adds up to kMaxExtra frames to the lag (and gives it back slowly): it adapts to the audio device's
    // chunk size.
    static constexpr double kMargin = 0.75, kMaxExtra = 1.0;
    double lag = kMargin;

    // Start again from the next frame_done (pause, reset, stalls).
    void reset() { valid_ = false; }
    // `frames` emulated frames are complete at host time now_ns (Machine::frame after run_frame).
    void frame_done(uint64_t now_ns, double frames);
    // Emulated time to show at host time display_ns: increasing between resets, never past the newest frame.
    double tau(uint64_t display_ns);
    uint32_t snaps() const { return snaps_; }
    double rate() const { return rate_; }
    double extra_lag() const { return extra_; }

private:
    double frame_ns_;
    bool valid_ = false;
    uint64_t t0_ = 0;
    double tau0_ = 0, rate_ = 1, integ_ = 0, filtered_ = 0, newest_ = 0, last_ = 0, extra_ = 0;
    uint32_t snaps_ = 0;
};

class VsyncTimeline {
public:
    explicit VsyncTimeline(double period_ns = 1e9 / 60) : period_(period_ns), mode_(period_ns) {}
    // The refresh period the display mode reports; used until the vsync waits have been measured.
    void set_mode_period(double period_ns);
    double period() const { return period_; }
    // Display time of the next present: the first refresh after now that no earlier present was given.
    uint64_t next(uint64_t now_ns);
    // The present for the last next() returned at now_ns: keeps the grid locked to it. vblank: now_ns is a real
    // vertical blank of the display, so the intervals measure the refresh period (the median interval). Otherwise
    // now_ns is the end of the program's own wait, which says nothing about the display: a period measured from it
    // confirmed itself, and a wrong one (16.9 ms after a few slow refreshes, against 16.67) lost a refresh a second.
    void presented(uint64_t now_ns, bool vblank);
    uint32_t resyncs() const { return resyncs_; }

private:
    double period_, mode_;
    bool init_ = false;
    double origin_ = 0;
    int64_t slot_ = 0;
    uint32_t resyncs_ = 0;
    uint64_t last_ = 0;
    std::vector<double> intervals_;
    bool measured_ = false;
};

} // namespace x2::modern
