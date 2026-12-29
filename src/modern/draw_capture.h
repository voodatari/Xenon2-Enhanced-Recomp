// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 the xenon2-recomp authors
// Draw-command capture (modernisation layer, docs/re-notes/modernisation-design.md).
//
// Xenon 2 draws every picture with the blitter (plus a few CPU writes) into the back buffer `$406`, and
// `wait_frame_swap_copper` ($202E) swaps `$406`/`$40A` once per logic step. DrawCapture observes the machine
// through Machine::on_blit / on_cpu_write and groups everything drawn into one logic step: each blit with its
// full register set (decoded into buffer-relative position) and, optionally, the A/B/C words it consumed; each
// CPU write into a screen buffer; and, when the step's picture is swapped in, the object lists, the scroll and
// starfield state, the palette and the finished picture. It never changes machine state, so a run with the
// capture attached produces the same frames as one without.
#pragma once
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <memory>
#include <unordered_map>
#include <vector>

#include "machine.h"
#include "modern/layout.h"
#include "modern/rotation.h"
#include "modern/turn_art.h"

namespace x2 {
class Machine;
}

namespace x2::modern {

// Screen geometry: 4 interleaved lores planes, 40 bytes per plane row, 160 bytes per line, 200 visible lines,
// of which 0-191 are the playfield (redrawn every step) and 192-199 the status panel (updated in place).
constexpr uint32_t kRowBytes = 40;
constexpr uint32_t kLineBytes = 160;
constexpr int kPlanes = 4;
constexpr int kWidth = 320;
constexpr int kLines = 200;
constexpr int kPlayfieldLines = 192;
// The game draws partly visible tile rows into the 16 lines above each buffer; Step::image keeps them.
constexpr int kGutterLines = 16;

// One blit, with the registers as the CPU set them before BLTSIZE.
struct BlitCmd {
    uint32_t seq = 0;    // order among the step's blits and CPU writes
    uint32_t pc = 0;     // the instruction that wrote BLTSIZE (REG_PPC)
    uint32_t caller = 0; // long on top of the stack at that point: the drawing routine's return address
    uint32_t obj = 0;    // object record being drawn (run_object_list_draw, $366A), 0 = none
    bool p2 = false;     // ... and it is the second player's ship or a companion of it (DrawCapture::is_second_ship)
    uint16_t con0 = 0, con1 = 0, fwm = 0, lwm = 0;
    uint16_t w = 0, h = 0; // words, rows
    uint32_t apt = 0, bpt = 0, cpt = 0, dpt = 0;
    int16_t amod = 0, bmod = 0, cmod = 0, dmod = 0;
    uint16_t adat = 0, bdat = 0, cdat = 0;
    uint32_t regs[16] = {}; // D0-D7, A0-A7
    uint32_t frame = 0;
    uint16_t line = 0;
    // Decoded destination: which screen buffer (0 = the step's draw buffer, 1 = the other one, -1 = elsewhere),
    // plane, line and pixel x (word x * 16 + A shift).
    int buffer = -1;
    int plane = 0, y = 0, x = 0;
    // With DrawCapture::capture_data: index into Step::words of w*h triples {A, B, C}: A after the first/last
    // word masks and the shifter, B after the shifter, C as read. ~0u = not captured (line or fill mode).
    uint32_t data = ~0u;
    // An object's tile cut at the end of the playfield (the wall in front of an enemy coming out of a hole): the rows
    // of it the game did not draw, captured after the h rows the same way (their C is not the picture).
    uint16_t below = 0;
    bool line_mode() const { return con1 & 1; }
    bool fill_mode() const { return con1 & 0x18; }
    int ash() const { return con0 >> 12; }
};

struct CpuWrite {
    uint32_t seq = 0;
    uint32_t pc = 0, addr = 0, value = 0, old = 0; // old = chip contents before the write
    uint8_t size = 0;
    int buffer = -1;  // as BlitCmd::buffer
    uint32_t obj = 0; // the object being drawn, for the writes of a beam's body (CaptureLayout::beam_pc); else 0
    bool p2 = false;  // as BlitCmd::p2
};

// One live object record at the end of a step (list head pointers at $A88/$AEA/$B4C/$BAE/$C10, next link at
// +$12, a record with a zero +0 word ends a list).
struct ObjectSnap {
    uint32_t addr = 0;
    uint8_t list = 0;
    uint16_t kind = 0; // +0
    uint32_t update = 0, draw = 0, hit = 0, gfx = 0; // +2, +6, +$A, +$16
    bool sprite = false;  // drawn by the plain sprite routine: $128E, or a jump to it (the API slot $E12)
    int16_t x = 0, y = 0; // +$20, +$24
    // The explosion of a ball on a wall of level 4, which goes on with the wall: how far that is from where the game
    // draws it, and whether it was still the ball in the step before.
    int drift = 0;
    bool burst = false;
    // A wide beam, the player's (beam 1) or a tank's (beam 2): its length in lines (+$28), the lines its body covers
    // [top, bottom), the left of the body's 32-pixel window and the masks of one line of it.
    uint8_t beam = 0;
    int16_t length = 0, top = 0, bottom = 0, left = 0;
    uint16_t width = 0;
    std::array<uint32_t, 5> body{};
};

struct EdgeBob {
    uint32_t object = 0;
    uint32_t update = 0;
    double x = 0, y = 0;
    double ax = 0, ay = 0; // the object's position: x, y without the hotspot of this animation frame
    int width = 0, height = 0;
    bool masked = false;   // the object draws tiles of its own, which hide part of it
    double dx = 0, dy = 0; // displacement per native draw step
    unsigned continuation = 0;
    bool projectile = false, retired_at_side = false;
    bool p2 = false;             // the second player's (drawn tinted)
    uint32_t next_frame = 0;     // its animation: the entry of the picture after this one, and the time left of this
    int frame_left = 0;
    bool cut = false;            // the game drew it clipped at a side, or not at all: its part inside is drawn here too
    bool drawn_inside = false;   // the game draws its part inside itself, clipped at the side (the chained fifth list)
    bool leaving_bottom = false; // gone from the game at the panel: it goes on down until it is out of the picture
    uint32_t seq = 0;            // when it was captured, in the order of the step's blits
    // Per row, the side (1 left, 2 right) where another object's tile, drawn after it over the first or last 16 pixels,
    // covers it: it is in a wall there (the level 3 snake goes in and out of holes at the sides). Empty: nowhere.
    std::vector<uint8_t> walled;
    std::vector<uint8_t> pixels; // 0..15 palette indices, 0xFF transparent
    // An enemy that turns smoothly (modern/rotation.h): x, y, width and height are the square that holds it at any angle
    // and art its picture.
    bool turns = false, mirrored = false;
    float angle = 0;             // degrees, clockwise, from that picture
    bool first_angle = false;    // its first real angle: the step before had none yet
    const TurnSet* turn_set = nullptr;       // null: an eye of the level 4 guardian, made of tiles
    uint32_t sprite = 0, sprite_bytes = 0;   // the sprite the game draws: its blits read these bytes
    std::shared_ptr<TurnArt> art;            // its picture at any angle, or null:
    std::shared_ptr<const TurnFrame> plain;  // it does not turn, it is only drawn behind the walls
    float base_angle = 0;                    // the angle of the picture that is turned: angle counts from it
    bool flash = false;                      // hit: its shape in one colour
    bool under = false;                      // the game draws it behind the tiles of the walls
    bool born = false;                       // it comes out of a hole in this step: dx, dy is its way from inside
    bool scenery = false;                    // a turret, made of tiles: it moves with them
};

// A fly of level 4 coming out of its ball on the wall. The game draws it whole, behind the ball, and its wings stuck out
// on the side of the wall: it is only seen inside the closed ball, which the open one shows, and past its mouth.
struct Nest {
    uint32_t fly = 0, ball = 0;
    int x = 0, y = 0;    // the picture of the closed ball
    bool right = false;  // on the right wall: its mouth looks to the left
    int mouth = 0;       // the column past it
    std::vector<uint32_t> rows; // its shape, the first pixel in the highest bit
};

// Game variables sampled at the swap (memory-map.md, timing.md): the Var enum and the addresses are in modern/layout.h,
// one layout per game build.

struct Step {
    uint32_t index = 0;
    uint32_t first_frame = 0, swap_frame = 0;
    uint16_t swap_line = 0;
    uint32_t draw_buf = 0;  // the buffer this step drew into (shown after the swap)
    uint32_t other_buf = 0; // the buffer on display while it drew
    std::vector<BlitCmd> blits;
    std::vector<CpuWrite> writes;
    std::vector<ObjectSnap> objects;
    std::vector<EdgeBob> edge_bobs;
    // The enemies drawn turned (DrawCapture::rotate) and those going through a hole, in the order the game drew them.
    std::vector<EdgeBob> turned;
    std::vector<Nest> nests;
    std::vector<uint16_t> words; // blit A/B/C data (BlitCmd::data)
    uint16_t vars[kVarCount] = {};
    std::array<uint16_t, kStars * 3> stars{};
    std::array<int16_t, kSparks * 4> sparks{}; // CaptureLayout::spark_table: x, y, dx, dy
    uint16_t palette[32] = {}; // COLOR00-31 as last written at the swap
    // The finished picture: lines -kGutterLines..kLines-1 of draw_buf (capture_data only).
    std::vector<uint8_t> image;
    bool partial = false; // the capture started (or was reset) while this step was being drawn
    uint32_t chip_mask =
        kChipMask; // the capturing machine's chip RAM mask (addresses in blits/writes are masked with it)
    const CaptureLayout* layout = &kDiskLayout; // the build the step was captured from (drawing routine PCs, variables)
};

class DrawCapture {
public:
    DrawCapture() = default;
    DrawCapture(const DrawCapture&) = delete;
    DrawCapture& operator=(const DrawCapture&) = delete;
    static constexpr uint32_t kBufferBytes = kLines * kLineBytes;

    // The game build being captured (default: the disk builds); set before attach().
    const CaptureLayout* layout = &kDiskLayout;

    // Install the observers (replacing any on_blit / on_cpu_write already set). Attached after power-on, the
    // step in progress is marked partial.
    void attach(Machine& m);
    void detach(Machine& m);
    // Forget the kept steps (machine reset); the step in progress is marked partial.
    void reset();

    // Called with each completed step (its picture has just been swapped in).
    std::function<void(const Step&)> on_step;
    // Keep completed steps in steps() (default on; off when on_step consumes them). At most max_kept are kept.
    bool keep = true;
    // Tells whether an object record is the second player's ship or one of its companions (the two-ships game); they
    // are drawn tinted.
    std::function<bool(uint32_t)> is_second_ship;
    size_t max_kept = SIZE_MAX;
    // Record blit data and the finished picture (needed to re-render a step; costs ~60 KB per step).
    bool capture_data = false;
    int edge_width = 0; // original pixels of scenery extension on each side
    bool below = false; // sprites that reach under the playfield are captured too
    bool rotate = false; // the enemies with a picture for every 45 degrees turn smoothly (modern/rotation.h)
    void capture_edge_bob(Machine& m, bool flash = false);
    void capture_under_walls(Machine& m); // a sprite drawn by $1438, behind the walls
    void retire_edge_shot(Machine& m, bool player);
    // Also record CPU writes outside both screen buffers (default off: they are mostly game state).
    bool all_writes = false;
    // Low latency: close each step as soon as the game has drawn it, when it enters the frame-swap wait ($2034 in
    // wait_frame_swap_copper, checked by its code), with the swap time the wait will end at (from the VBL counter $41C,
    // the step's start $404 and the pacing threshold $410: the next VBLs, then line 258). The real swap then only
    // confirms it. A step drawn by any other path is closed at its swap as before. The steps are the same; only when
    // they are known changes.
    bool early_close = false;
    // The "Z" pick-up's flash writes the colour registers frame by frame without drawing anything, so no step holds
    // it: the colours of each of its frames are kept here. Null when the picture at tau is not flashing.
    void note_frame(const Machine& m);
    const uint16_t* flash_at(double tau) const;
    uint64_t early_closes = 0, early_mispredicts = 0;

    const std::vector<Step>& steps() const { return steps_; }
    const Step& current() const { return cur_; }

    // Decode a chip address against the two buffers: buffer index (0 = `draw`, 1 = `other`, -1 = neither), and
    // plane / line / byte column within it.
    static int locate(uint32_t addr, uint32_t draw, uint32_t other, int& plane, int& y, int& xbyte,
                      uint32_t chip_mask = kChipMask);

private:
    void blit(Machine& m);
    void cpu_write(Machine& m, uint32_t addr, uint32_t value, int size);
    void finish_step(Machine& m, uint32_t swap_frame, uint16_t swap_line);
    void continue_edge_bobs(const Machine& m, const Step& previous);
    void animate(const Machine& m, EdgeBob& bob); // a step more of the animation of one that the game does not have now
    static void note_next(const Machine& m, uint32_t gfx, EdgeBob& bob);
    static bool read_sprite(const Machine& m, uint32_t gfx, EdgeBob& bob);
    EdgeBob* capture_edge_bob(const Machine& m, uint32_t gfx, double anchor_x, double anchor_y, uint32_t object);
    // The object as it is drawn turned, or turns = false when its sprite is not one of those.
    EdgeBob turned_bob(const Machine& m, uint32_t gfx, double anchor_x, double anchor_y, uint32_t object);
    void capture_eyes(const Machine& m);
    void capture_turrets(const Machine& m);
    // The 32 x 32 picture of the four tiles whose numbers are at `tiles`.
    static std::vector<uint8_t> tiles_ink(const Machine& m, uint32_t tiles);
    TurnPicture picture(const Machine& m, uint32_t gfx, float px, float py, float angle) const;
    std::unordered_map<uint32_t, std::shared_ptr<TurnArt>> arts_; // by the sprite that is turned, or 1 and 2: the eyes
    int arts_level_ = 0;
    TurnPalette turn_palette_{};
    bool turn_palette_known_ = false;
    std::shared_ptr<TurnArt>& art_at(const Machine& m, uint32_t key);
    void turn(const Machine& m, EdgeBob& bob, int kind, float shown, float target, float jump, float rate);
    int steps_to_shot(const Machine& m, uint32_t object, uint32_t update, int& byte) const;
    struct Turning {
        int kind = 0;        // what it is: a new object in the same record starts again
        uint32_t step = 0;   // the last step it was drawn in
        Turner turner;
        bool starts = false;
        int shot = -1, held = 0; // the byte that says when it shoots, and the steps left looking there after a shot
    };
    std::unordered_map<uint32_t, Turning> turning_; // by record
    void wait_entry(Machine& m);
    bool flashing_ = false;
    std::vector<std::pair<uint32_t, std::array<uint16_t, 16>>> flash_; // frame, COLOR00-15
    bool attached_ = false, early_done_ = false;
    std::shared_ptr<int> trap_lifetime_;
    uint32_t early_frame_ = 0;
    uint16_t early_line_ = 0;
    uint32_t find_object(const Machine& m, int list = -1) const;
    void capture_words(const Machine& m, BlitCmd& b);
    static uint32_t long_at(const Machine& m, uint32_t a);

    void capture_nests(const Machine& m);
    void capture_holes(const Machine& m);
    static bool hole_waits(const Machine& m, uint32_t object);
    static double hole_rise(const Machine& m, uint32_t object);
    EdgeBob hole_bob(const Machine& m, uint32_t gfx, double anchor_x, double anchor_y, uint32_t object);
    struct Leaving {
        EdgeBob bob;        // as it was last drawn
        double dx = 0, dy = 0;
        int steps = 0;      // since then
        uint32_t index = 0; // the last step it was seen in
        double past = 0;    // pixels past the end of its path
    };
    std::vector<Leaving> leaving_; // the pieces near a hole of level 2, and those that have gone into it
    // The balls on the walls of level 4 and their explosions in the last step, by record.
    struct Burst {
        uint32_t index = 0; // that step
        bool ball = false;
        int drift = 0;
    };
    std::unordered_map<uint32_t, Burst> bursts_;
    const Burst* burst(const Machine& m, uint32_t object) const; // what an explosion was in the step before, or null
    int burst_drift(const Machine& m, uint32_t object) const;
    void capture_bursts(const Machine& m);
    EdgeBob arriving_ball(const Machine& m, uint32_t gfx, int x, int y, uint32_t object) const;

    Step cur_;
    std::vector<uint32_t> flies_;                     // the ones of the last step
    std::vector<std::pair<uint32_t, uint32_t>> born_; // those still coming out, with their ball
    std::vector<Step> steps_;
    uint32_t next_index_ = 0;
    uint32_t seq_ = 0;
    bool started_ = false;
};

// Text dump of one step (the --draw-log format, read by tools/modern/analyze_draw_log.py):
//   S index first_frame swap_frame swap_line draw_buf other_buf vars0..7
//   B pc caller obj frame line con0 con1 fwm lwm w h apt bpt cpt dpt amod bmod cmod dmod adat bdat buffer plane y x
//     d0..d7 a0..a7
//   W pc addr size value old buffer
//   O addr list update draw hit gfx x y
void write_step_log(FILE* f, const Step& s);

} // namespace x2::modern
