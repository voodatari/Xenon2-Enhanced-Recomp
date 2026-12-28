// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 the xenon2-recomp authors
// Interpolated re-rendering between logic steps (docs/re-notes/modernisation-design.md).
//
// The game rebuilds its 192-line playfield from scratch every logic step (far-layer ring copy, foreground tile
// map, starfield, object bobs) and keeps the status panel (lines 192-199) in place. The Interpolator replays
// one captured step's draw list (DrawCapture with capture_data) into a canvas `scale` times the Amiga
// resolution, moving each command by a fraction of its layer's or object's motion between two consecutive
// steps a and b:
//   far layer   the ring row $436, smoothed to constant speed
//   tiles       the foreground scroll, measured by matching tile blits between a and b
//   stars       each star's continuous line position (line + sub-line accumulator / $180)
//   objects     the object record's +$20/+$24 position (records matched by address and update handler)
//   the rest    (status panel, unidentified blits) not moved.
// For t < 0.5 a's list is replayed moved forward by t, otherwise b's list moved back by 1 - t, so t = 0 and
// t = 1 give a's and b's pictures exactly, objects present in both move linearly, and objects that appear or
// vanish do so at the midpoint. The palette is blended per channel from a's to b's (palette fades).
//
// The canvas is split into horizontal bands that replay the whole list clipped to their rows, so `threads`
// workers give the same pixels as one.
//
// Widescreen surround (Phase 9e): with opt.wide, the side areas are filled with scenery only: the outermost
// 16 pixels of each side, as drawn by the far layer and the tiles before any star or object, mirrored outwards
// (ping-pong, so the seam is continuous) and darkened with the distance; stars continue the starfield there
// (positions derived deterministically from the star table, moving at their stars' speeds). With the scenery
// extended, objects and bullets that cross the original 320-pixel edge go on into the side areas (draw_edge_bobs);
// without it they are clipped there as the game does. Panel lines get black sides.
#pragma once
#include "modern/draw_capture.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

namespace x2::modern {

enum class SceneryExtension { Off, Repeat, Mirror };

struct InterpOptions {
    int scale = 1;            // canvas pixels per Amiga pixel on each axis
    int max_object_jump = 48; // a larger per-step move of an object is a cut for that object
    int threads = 1;          // render bands in parallel (0 = one per core, at most 8)
    bool grid = false;        // motion in whole Amiga pixels
    int wide = 0;             // surround: Amiga pixels of scenery added on each side (see render())
    SceneryExtension extension = SceneryExtension::Off;
    bool bottom = false; // the scenery and the sprites go on behind the free parts of the status panel
    bool shade = true;   // and that scenery is darkened
    bool rotate = false; // the enemies in Step::turned are drawn turned to their angle
    bool turn_grid = false; // ... in the original's own pixels (TurnArt)
    TurnWay turn_way = TurnWay::Enemy; // ... from one of the game's pictures or from all of them
};

// Which part of the picture a draw command belongs to (how it is moved).
// Object2: the second player's ship, tinted. Cover: an object's tiles that belong to the scenery (the wall in front of
// an enemy coming out of a hole): they move with it, and hide what is behind them.
enum class Layer : uint8_t { Other, Far, Tiles, Stars, Cover, Object, Object2 };
Layer layer_of(const BlitCmd& b, const CaptureLayout& L);

// Motion between two consecutive steps, a -> b, in Amiga pixels.
struct PairMotion {
    bool ok = false;                // both are gameplay steps with a plausible scroll: interpolation is possible
    const char* why = "";           // reason when !ok
    float far_from = 0, far_to = 0; // far layer position at t = 0 / 1, relative to a's ring row
    int far_step = 0;               // ring rows moved a -> b (screen down)
    int fg_dy = 0;                  // foreground tile layer, screen y
    std::unordered_map<uint32_t, std::array<float, 2>> objects; // record -> (dx, dy)
    // The pieces of an object do not always move with its record: the game draws some of them at fixed places while
    // the record moves (the tiles that hide a shot leaving the wall), others at the record's world position, which
    // scrolls (one pixel per step) without the record changing, others slide on their own (a cannon's burst). Per blit
    // of a and of b (indexes into Step::blits), the movement a -> b measured on the piece itself.
    struct PartMove {
        bool set = false;
        float dx = 0, dy = 0;
        bool alone = false; // no partner in the other step
    };
    std::vector<PartMove> part_a, part_b;
    // The player's wide beams, by record: movement a -> b of x and of each end (they differ while the beam grows out
    // of the ship). A beam that only exists in one of the steps is here too, with the movement it has or will have.
    struct BeamMove {
        float dx = 0, top = 0, bottom = 0;
    };
    std::unordered_map<uint32_t, BeamMove> beams_a, beams_b;
    std::array<float, kStars> star_dy{};
    std::array<bool, kStars> star_ok{};
};

// How far ahead of its step the player ship is drawn (from the live stick, sampled just before presentation), in
// Amiga pixels: -1 to 1 on each axis.
struct ShipInput {
    uint32_t object = 0;
    float x = 0, y = 0;
};

class Interpolator {
public:
    Interpolator();
    ~Interpolator();
    Interpolator(const Interpolator&) = delete;
    Interpolator& operator=(const Interpolator&) = delete;

    InterpOptions opt;
    // 16 colour registers to draw with in place of the steps' own (a flash of the screen), or null.
    const uint16_t* palette_override = nullptr;
    // Counted per render, for the summary line.
    struct Stats {
        uint64_t responsive_ship = 0;
        uint64_t edge_bobs = 0;
        uint64_t outside_bobs = 0;
        uint64_t continued_bobs = 0;
        uint64_t outside_shots = 0;
        uint64_t continued_shots = 0;
    } stats;

    // b must be the step after a; z, the step before a, is used to smooth the far layer (may be null).
    // Not interpolable (a cut): a non-gameplay step, steps not consecutive or too far apart, a scroll jump, an
    // empty (cleared) playfield, or most objects jumping further than max_object_jump.
    PairMotion analyse(const Step* z, const Step& a, const Step& b) const;
    // Picture at t in [0, 1] as RGBA8, (kWidth * scale) x (kLines * scale).
    void render(const Step& a, const Step& b, const PairMotion& mo, float t, std::vector<uint8_t>& rgba);
    // The same into rows of 32-bit RGBA pixels (R in the low byte) `stride` pixels apart. With opt.wide, out is
    // the playfield's left edge in a wider picture: opt.wide * scale pixels left of it and right of the 320 * scale
    // playfield pixels are written too (the vector form makes the picture that wide).
    void render(const Step& a, const Step& b, const PairMotion& mo, float t, uint32_t* out, size_t stride,
                ShipInput ship = {});
    // A step's own picture (its captured image) as RGBA8 at `scale`, for comparisons.
    static void picture(const Step& s, int scale, std::vector<uint8_t>& rgba);
    // Gameplay step: drew the far layer copy and the foreground tiles, and has its blit data.
    static bool gameplay(const Step& s);

private:
    // One draw command of the step being replayed, with its displacement in canvas pixels.
    struct Cmd {
        bool blit;
        bool star;
        uint8_t layer; // Layer << 4, stored with the colour index of the pixels it draws
        int ox, oy;  // whole canvas pixels of its motion; a fraction of a pixel (w, of 128) is left to the second pass
        bool fx, fy; // the second pass draws it one pixel further on this axis
        uint8_t w;
        uint32_t index;             // into Step::blits or Step::writes
        int body = -1;              // or a beam's body: index into bodies_
        const Step* from = nullptr; // a blit taken from the other step of the pair
        uint32_t behind = 0;        // an enemy's sprite that is not drawn inside the wall of its hole (walls_)
        int spark = -1;             // or a spark: index into Step::sparks / 4
        int turned = -1;            // or an enemy drawn turned: index into turned_
    };
    const Step* other_ = nullptr; // the other step of the pair while building
    // The body of a wide beam, to fill between its interpolated ends. Canvas coordinates, one value per pass.
    struct Body {
        int x[2], top[2], bottom[2];
        int left; // the body's 32-pixel window in the step's own coordinates
        std::array<uint32_t, 5> masks;
    };
    std::vector<Body> bodies_;
    // An enemy drawn turned at this moment: the centre of its square in canvas pixels, and its angle.
    struct Turned {
        const EdgeBob* bob;
        float x, y;
        TurnPose pose;                          // what is where at its angle, or
        std::shared_ptr<const TurnFrame> frame; // the picture for its angle in the original's pixels
        int left = 0, top = 0;                  // and the canvas pixel of its corner
        // The colour index at a canvas pixel, 0xFF outside. grid: 0, or the canvas pixels of an Amiga pixel to draw it in
        // whole ones.
        uint8_t ink(int px, int py, int scale, bool grid) const {
            if (frame) {
                const int fx = px - left, fy = py - top, size = frame->size * scale;
                if (fx < 0 || fy < 0 || fx >= size || fy >= size)
                    return kNoInk;
                const uint8_t i = frame->ink[size_t(fy / scale) * size_t(frame->size) + size_t(fx / scale)];
                return i != kNoInk && bob->flash ? uint8_t(7) : i;
            }
            const float u = grid ? (float(std::floor(float(px) / float(scale))) + 0.5f) * float(scale) : float(px) + 0.5f;
            const float v = grid ? (float(std::floor(float(py) / float(scale))) + 0.5f) * float(scale) : float(py) + 0.5f;
            const uint8_t i = pose.at((u - x) / float(scale), (v - y) / float(scale));
            return i != kNoInk && bob->flash ? uint8_t(7) : i;
        }
    };
    std::vector<Turned> turned_;
    // bob's place now with respect to a picture whose first line is `top` canvas pixels down.
    Turned turn_now(const EdgeBob& bob, const Step& adjacent, const PairMotion& motion, float fraction, bool from_a,
                    int top) const;
    void draw_turned(const Cmd& c, int pass, int y0, int y1, uint8_t* cv, uint8_t* wp) const;
    // The tiles of the wall in front of an enemy that the game cut at the end of the playfield (BlitCmd::below), as
    // placed in the canvas: their rest hides the enemy behind the panel.
    struct CoverBelow {
        uint32_t blit;
        int ox, oy;
    };
    std::vector<CoverBelow> cover_below_;
    // The wall beside the hole an enemy comes out of or goes into: from the column of tiles the enemy draws in front of
    // itself to the side of the screen that wall is on, over the rows of that column. Canvas pixels of the first pass
    // (fx, fy: one further in the second). The game draws no tiles there, and the back of the enemy showed over the
    // rock: the enemy's own sprite is not drawn inside it.
    struct Wall {
        uint32_t obj;
        int x0, x1, y0, y1;
        bool fx, fy;
    };
    std::vector<Wall> walls_;
    bool behind_wall(uint32_t obj, int x, int y, int pass) const;
    // The ship that is drawn ahead of its step by the live stick, with what is mounted on it: records and offset.
    std::vector<uint32_t> led_;
    float led_dx_ = 0, led_dy_ = 0;
    void draw_body(const Cmd& c, int pass, int y0, int y1, uint8_t* cv, uint8_t* wp) const;
    void draw_spark(const Step& s, const Cmd& c, int pass, int y0, int y1, uint8_t* cv, uint8_t* wp) const;
    void measure_beams(const Step& a, const Step& b, PairMotion& mo) const;
    struct SideStar {
        int x, y; // x: canvas pixels from the playfield edge outwards; y: canvas row
        uint8_t colour;
    };
    void measure_parts(const Step& a, const Step& b, PairMotion& mo) const;
    void measure_walls(const Step* z, const Step& a, const Step& b, PairMotion& mo) const;
    void build(const Step& s, const PairMotion& mo, float f, bool from_a, ShipInput ship = {});
    void base(const Step& s);
    // One band of a render: the replay of the commands into the canvas, then the picture of the band (palette,
    // surround). pass 1 draws the commands that move by a fraction one canvas row lower: the picture is the blend of
    // both passes.
    void band_replay(const Step& s, int y0, int y1, uint8_t* cv, uint8_t* wp, uint8_t* snap, int pass);
    void band_finish(int y0, int y1, const uint32_t* pal, uint32_t* out, size_t stride);
    int blend_weight(int tag_a, int tag_b) const; // 0..128, the share of the second pass of the scenery layers
    // Objects whose sprite is at or over an original side: draw_edge_bobs draws the whole of it and the game's clipped
    // copy is not replayed, so there is one picture of it.
    std::vector<uint32_t> owned_;
    static const EdgeBob* same_bob(const EdgeBob& bob, const Step& adjacent);
    std::array<double, 2> bob_place(const EdgeBob& bob, const Step& adjacent, const PairMotion& motion, float fraction,
                                    bool from_a) const;
    void find_owned(const Step& step, const Step& adjacent, const PairMotion& motion, float fraction, bool from_a);
    void draw_edge_bobs(const Step& step, const Step& adjacent, const PairMotion& motion, float fraction, bool from_a,
                        const uint32_t* palette, uint32_t* out, size_t stride);
    void replay_blit(const Step& s, const BlitCmd& b, int ox, int oy, bool clip, uint8_t layer, int y0, int y1,
                     uint8_t* cv, uint8_t* wp, uint8_t w, uint32_t behind = 0, int pass = 0);
    void replay_write(const Step& s, const CpuWrite& w, int ox, int oy, bool clip, bool star, uint8_t layer, int y0,
                      int y1, uint8_t* cv, uint8_t* wp, uint8_t wt);
    void place_side_stars(const Step& s, const PairMotion& mo, float f);
    void snapshot(int y0, int y1, const uint8_t* cv, uint8_t* snap);
    int side_source_width() const;
    void sides(const uint32_t* pal, uint32_t* out, size_t stride, int y0, int y1);

    // The scenery under the playfield: what scrolls off its bottom was on screen a moment before, so the last rows of
    // each layer are kept by their position in the level and drawn again below, behind the status panel.
    struct History {
        std::vector<uint8_t> pixels; // rows of canvas pixels, 0xFF where the layer has not been seen
        std::vector<int64_t> rows;   // which row of the level each of them holds
    };
    History tiles_below_, far_below_;
    std::vector<uint8_t> scenery_; // the canvas before the first star or object
    int64_t below_a_ = -1, below_b_ = -1;
    double tiles_at_ = 0, far_at_ = 0, tiles_step_ = 0;
    int far_rows_ = 0;
    // Where the layers were at the last steps. The time shown can move a step back or forward (the clocks start again
    // after the menu), and what is remembered stays good across that.
    struct BelowAt {
        int64_t index = -1;
        double tiles = 0, far = 0;
    };
    std::array<BelowAt, 8> below_at_{};
    size_t below_next_ = 0;
    const BelowAt* below_find(int64_t index) const;
    void below_note(int64_t index, double tiles, double far);

public:
    // A pair of steps that was never rendered: notes where its second step's layers are.
    bool below_knows(uint64_t index) const { return below_find(int64_t(index)) != nullptr; }
    void below_link(uint64_t from, uint64_t to, const PairMotion& mo);

private:
    void draw_below(const Step& a, const Step& b, const PairMotion& mo, float t, const Step& s, float f, bool from_a,
                    const uint32_t* palette, uint32_t* out, size_t stride);
    int w_ = 0, h_ = 0;           // canvas size (gutter included)
    std::vector<uint8_t> canvas_; // per canvas pixel: Layer << 4 | 4-bit colour index
    std::vector<uint8_t> expand_; // a byte's bits as masks of S bytes each, per scale
    int expand_scale_ = 0;
    std::vector<uint8_t> canvas2_; // the same with the fractional motion rounded up (second pass)
    std::vector<uint8_t> weights_,
        weights2_; // per canvas pixel: the fraction (of 128) its owner's motion is past the pixel
    std::vector<uint8_t> snap_idx2_;
    int weight_[7] = {}; // per Layer: the fraction (of 128) of the scenery's motion past the whole pixel
    bool two_passes_ = false;
    std::vector<uint8_t> base_; // the replayed step's own picture at the canvas scale
    uint64_t base_key_ = ~0ull; // step and scale base_ holds
    std::vector<Cmd> cmds_;
    std::vector<uint8_t> snap_idx_; // scenery at each edge, before stars and objects
    std::vector<SideStar> side_stars_[2];
    struct Pool;
    std::unique_ptr<Pool> pool_;
};

// Host-rate presentation: owns the capture and maps emulated time to a step pair. A step's picture is swapped
// in at T = swap frame + swap line / lines per frame; at emulated time tau the newest step k with T_k <= tau
// is known, and the pair (k-1, k) advances from T_k to T_{k+1}. Until the next swap is known, its span is
// estimated from the previous interval. This adds one logic step of latency (normally 3 frames, 60 ms).
//   - A pair that is not interpolable but whose newest step is a gameplay step (a cut inside gameplay, or the
//     first step of a level) shows that step's own picture, at the same latency, so the picture never steps
//     back in time.
//   - Anything else (menus, shop, title, no steps), and a step held for more than hold_frames (game pause,
//     disk loads), presents the faithful frame instead, unless the caller finds that the frame on display still is the
//     held step's picture (held(): the presenter then keeps showing the composed picture, surround included).
class InterpPresenter {
public:
    Interpolator interp;
    DrawCapture capture;
    double hold_frames = 8;

    void attach(Machine& m, int lines_per_frame);
    void detach(Machine& m) { capture.detach(m); }
    // False: show the step on display in the frame ending at tau, its own picture (no interpolation, no added
    // latency: the faithful frame's picture), for the surround without interpolation.
    bool interpolate = true;
    // The window picture (kWidth x kLines, times the scale) for emulated time tau, in frames since power-on,
    // into rows of `out` `stride` pixels apart. False when there is no step picture: show the faithful frame.
    bool frame(double tau, uint32_t* out, size_t stride, ShipInput ship = {});
    bool frame(double tau, std::vector<uint8_t>& rgba); // (kWidth + 2 wide) * scale x kLines * scale RGBA8
    // When the last frame() returned false only because the newest step, a gameplay step, has been on display longer
    // than hold_frames (a game pause, or a load): that step; else null. frame_held() renders its own picture.
    const Step* held() const { return held_; }
    bool frame_held(uint32_t* out, size_t stride);

    uint64_t presented = 0, interpolated = 0, render_ns = 0;

    // The latest emulated time whose picture the known steps fully determine: the newest step's swap time plus its span
    // (frame() shows the pair (k-1, k) from T_k to T_k + span), or -1 without steps. With capture.early_close a step is
    // known before its swap, so this runs up to a few frames ahead of the emulation: low latency shows that far ahead.
    double known_until() const {
        const auto& st = capture.steps();
        if (st.empty())
            return -1.0;
        double span = 3.0; // the game's usual logic step
        if (st.size() >= 2 && st[st.size() - 2].index + 1 == st.back().index) {
            const double s = step_time(st.back()) - step_time(st[st.size() - 2]);
            if (s > 0.5 && s < 12.0)
                span = s;
        }
        return step_time(st.back()) + span;
    }

private:
    double step_time(const Step& s) const { return double(s.swap_frame) + double(s.swap_line) / double(lines_); }
    int lines_ = 313;
    uint32_t motion_for_ = ~0u; // index of the step b the cached motion belongs to
    PairMotion motion_;
    double previous_tau_ = -1.0, previous_fraction_ = 0.0;
    const Step* held_ = nullptr;
};

} // namespace x2::modern
