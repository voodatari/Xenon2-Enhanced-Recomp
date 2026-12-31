// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 the xenon2-recomp authors
#include "modern/interp.h"

#include "machine.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <mutex>
#include <thread>

namespace x2::modern {

namespace {

int wrap192(int d) {
    d %= 192;
    if (d >= 96)
        d -= 192;
    if (d < -96)
        d += 192;
    return d;
}

// How far a star is below the line it is drawn on: its position has a sub-line part, its picture does not.
float star_frac(const Step& s, int j) {
    return float(s.stars[size_t(3 * j + 2)]) / 384.0f;
}

float star_line(const Step& s, int j) {
    return float(s.stars[size_t(3 * j)] / kLineBytes) + star_frac(s, j);
}

int signed_line(const Step& s, uint32_t addr) {
    int64_t off = int64_t(addr) - int64_t(s.draw_buf);
    return int(std::floor(double(off) / kLineBytes));
}

// The blitter's logic function on 16 pixels at once (minterm bit index = A << 2 | B << 1 | C).
uint16_t minterm(uint8_t mt, uint16_t a, uint16_t b, uint16_t c) {
    uint16_t r = 0;
    for (int k = 0; k < 8; ++k)
        if ((mt >> k) & 1)
            r |= uint16_t((k & 4 ? a : ~a) & (k & 2 ? b : ~b) & (k & 1 ? c : ~c));
    return r;
}

// The same with the eight terms of the function already as masks (0 or 0xFFFF).
inline uint16_t minterm_masks(const uint16_t* mk, uint16_t a, uint16_t b, uint16_t c) {
    const uint16_t na = uint16_t(~a), nb = uint16_t(~b), nc = uint16_t(~c);
    return uint16_t((na & nb & nc & mk[0]) | (na & nb & c & mk[1]) | (na & b & nc & mk[2]) | (na & b & c & mk[3]) |
                    (a & nb & nc & mk[4]) | (a & nb & c & mk[5]) | (a & b & nc & mk[6]) | (a & b & c & mk[7]));
}

// The far layer's ring row the step was drawn with: its first copy runs from that row to the end of the ring. The
// variable is not always it, because in some places (the top of the last boss) the game moves it after drawing.
int drawn_ring(const Step& s) {
    for (const BlitCmd& b : s.blits)
        if (!b.obj && b.pc == s.layout->far_copy_a && b.h > 0 && b.h <= 192)
            return (192 - b.h) % 192;
    return int(s.vars[kRing]);
}

// The line the foreground tiles of the step start on, modulo 16 (-1: none drawn).
int foreground_phase(const Step& s) {
    for (const BlitCmd& t : s.blits)
        if (!t.obj && t.buffer == 0 && t.h == 16 && s.layout->tile_pc(t.pc))
            return (t.y % 16 + 16) % 16;
    return -1;
}

// Where a piece of an object is drawn. The top row of a big object, or of the wall of a hole, starts above the screen
// buffer, so its blits are placed from their address: left out, that row would move differently from the rest and a gap
// would open under it. A sprite behind the walls ($1438) has its mask shifted beforehand: its blits go to whole words,
// and only the shift of the picture says where in the word it is.
struct Place {
    int x, y, plane;
};
bool place_of(const Step& s, const BlitCmd& c, Place& at) {
    const int shift = c.ash() ? c.ash() : c.con1 >> 12;
    if (c.buffer == 0) {
        at = {c.x - c.ash() + shift, c.y, c.plane};
        return true;
    }
    const int64_t off = int64_t(c.dpt) - int64_t(s.draw_buf);
    constexpr int64_t kAbove = int64_t(kGutterLines + 64) * kLineBytes;
    if (off >= 0 || off < -kAbove)
        return false;
    const int in_line = int((off + kAbove) % kLineBytes);
    at = {(in_line % int(kRowBytes) & ~1) * 8 + shift, signed_line(s, c.dpt), in_line / int(kRowBytes)};
    return true;
}

// An enemy coming out of a hole draws the wall in front of it with tiles of its own, in their place on the map. One
// that only one of the steps has (the enemy has just come out, or has left the hole) stays where the wall is.
bool on_foreground_grid(const Step& s, int phase, const BlitCmd& t) {
    Place at;
    return phase >= 0 && t.obj && t.h <= 16 && s.layout->tile_pc(t.pc) && place_of(s, t, at) && at.x % 16 == 0 &&
           (at.y % 16 + 16) % 16 == phase;
}

// Playfield (lines 0-191) entirely colour 0: the game cleared the screen.
bool blank(const Step& s) {
    if (s.image.empty())
        return true;
    const uint8_t* p = &s.image[size_t(kGutterLines) * kLineBytes];
    return std::all_of(p, p + size_t(kPlayfieldLines) * kLineBytes, [](uint8_t v) { return v == 0; });
}

uint32_t lerp_pixel(uint32_t a, uint32_t b, int w) { // w of 128
    const uint32_t v = 128 - uint32_t(w), u = uint32_t(w);
    return (((a & 255) * v + (b & 255) * u) >> 7) | ((((a >> 8) & 255) * v + ((b >> 8) & 255) * u) >> 7) << 8 |
           ((((a >> 16) & 255) * v + ((b >> 16) & 255) * u) >> 7) << 16 | 0xFF000000u;
}

uint32_t rgba_of(uint16_t c) {
    return uint32_t(((c >> 8) & 15) * 17) | (uint32_t(((c >> 4) & 15) * 17) << 8) | (uint32_t((c & 15) * 17) << 16) |
           0xFF000000u;
}

// Surround brightness at canvas distance i from the playfield edge (of ws): 256 = unchanged.
uint32_t darken(uint32_t c, int i, int ws) {
    const uint32_t g = uint32_t(176 - 96 * i / std::max(1, ws));
    return (((c & 255) * g) >> 8) | ((((c >> 8) & 255) * g) >> 8) << 8 | ((((c >> 16) & 255) * g) >> 8) << 16 |
           0xFF000000u;
}

// The second ship's colours: the same picture with the body darkened and the warm accents (the orange and red of the
// first ship's trim and engines) turned to cyan. Every colour goes through the same rule, so the ship, its companions,
// its accessories and its shots agree.
uint32_t second_ship_tint(uint32_t c) {
    const float r = float(c & 255) / 255.0f, g = float((c >> 8) & 255) / 255.0f, b = float((c >> 16) & 255) / 255.0f;
    const float hi = std::max({r, g, b}), lo = std::min({r, g, b}), d = hi - lo;
    const float sat = hi > 0.0f ? d / hi : 0.0f;
    float hue = 0.0f; // degrees
    if (d > 1e-6f) {
        if (hi == r)
            hue = 60.0f * std::fmod((g - b) / d, 6.0f);
        else if (hi == g)
            hue = 60.0f * ((b - r) / d + 2.0f);
        else
            hue = 60.0f * ((r - g) / d + 4.0f);
        if (hue < 0.0f)
            hue += 360.0f;
    }
    const bool accent = sat > 0.28f && (hue < 70.0f || hue > 330.0f);
    float h = hue, v = hi;
    if (accent)
        h = 185.0f;
    else
        v = hi * 0.68f;
    // HSV back to RGB.
    const float k = h / 60.0f, f = k - std::floor(k), p = v * (1.0f - sat), q = v * (1.0f - sat * f),
                t = v * (1.0f - sat * (1.0f - f));
    float o[3];
    switch (int(std::floor(k)) % 6) {
        case 0:
            o[0] = v;
            o[1] = t;
            o[2] = p;
            break;
        case 1:
            o[0] = q;
            o[1] = v;
            o[2] = p;
            break;
        case 2:
            o[0] = p;
            o[1] = v;
            o[2] = t;
            break;
        case 3:
            o[0] = p;
            o[1] = q;
            o[2] = v;
            break;
        case 4:
            o[0] = t;
            o[1] = p;
            o[2] = v;
            break;
        default:
            o[0] = v;
            o[1] = p;
            o[2] = q;
            break;
    }
    const auto ch = [](float x) { return uint32_t(std::lround(std::clamp(x, 0.0f, 1.0f) * 255.0f)); };
    return ch(o[0]) | ch(o[1]) << 8 | ch(o[2]) << 16 | 0xFF000000u;
}

} // namespace

Layer layer_of(const BlitCmd& b, const CaptureLayout& L) {
    // Large objects are drawn with the tile routine from their draw handler: the object comes first.
    if (b.obj)
        return b.p2 ? Layer::Object2 : Layer::Object;
    if (L.far_pc(b.pc))
        return Layer::Far;
    if (L.tile_pc(b.pc))
        return Layer::Tiles;
    return Layer::Other;
}

// Persistent workers for the bands of one render; the calling thread takes bands too.
struct Interpolator::Pool {
    explicit Pool(int workers) {
        for (int i = 0; i < workers; ++i)
            threads.emplace_back([this] { loop(); });
    }
    ~Pool() {
        {
            std::lock_guard<std::mutex> l(mu);
            stop = true;
        }
        wake.notify_all();
        for (std::thread& t : threads)
            t.join();
    }
    void run(int n, const std::function<void(int)>& f) {
        {
            std::unique_lock<std::mutex> l(mu);
            idle.wait(l, [&] { return active == 0; });
            fn = &f;
            jobs = n;
            next = 0;
            done = 0;
            ++gen;
        }
        wake.notify_all();
        work();
        std::unique_lock<std::mutex> l(mu);
        idle.wait(l, [&] { return done == jobs && active == 0; });
    }
    void work() {
        for (int j; (j = next.fetch_add(1)) < jobs;) {
            (*fn)(j);
            if (done.fetch_add(1) + 1 == jobs) {
                std::lock_guard<std::mutex> l(mu);
                idle.notify_all();
            }
        }
    }
    void loop() {
        uint64_t seen = 0;
        for (;;) {
            {
                std::unique_lock<std::mutex> l(mu);
                wake.wait(l, [&] { return stop || gen != seen; });
                if (stop)
                    return;
                seen = gen;
                ++active;
            }
            work();
            std::lock_guard<std::mutex> l(mu);
            --active;
            idle.notify_all();
        }
    }
    std::vector<std::thread> threads;
    std::mutex mu;
    std::condition_variable wake, idle;
    const std::function<void(int)>* fn = nullptr;
    int jobs = 0, active = 0;
    std::atomic<int> next{0}, done{0};
    uint64_t gen = 0;
    bool stop = false;
};

Interpolator::Interpolator() = default;
Interpolator::~Interpolator() = default;

bool Interpolator::gameplay(const Step& s) {
    if (s.image.empty() || s.partial)
        return false;
    for (const BlitCmd& b : s.blits)
        if (b.pc == s.layout->far_copy_a)
            return true;
    return false;
}

// The movement a -> b of each piece (blit) of the objects that move. The game does not move all the pieces of an
// object with its record: some are drawn at fixed places while the record moves (the tiles that hide a shot leaving
// the wall), some at the record's world position, which scrolls without the record changing, some slide on their own
// (a burst leaving a cannon). A piece that draws the same graphic (same routine, plane, source and size) in both steps
// is matched with its partner, the one whose movement is closest to the record's, and moves as it measured. The pieces
// without a partner (another animation frame, a piece that appears or vanishes) follow the record plus the offset
// every matched piece shows beyond it on an axis where they all agree (the scroll). A partner more than kMaxSlide
// from where the record says is no partner.
void Interpolator::measure_parts(const Step& a, const Step& b, PairMotion& mo) const {
    constexpr float kMaxSlide = 8.0f;
    const auto pieces = [&](const Step& s) {
        std::unordered_map<uint32_t, std::vector<uint32_t>> m;
        Place at;
        for (uint32_t i = 0; i < s.blits.size(); ++i)
            if (s.blits[i].obj && place_of(s, s.blits[i], at))
                m[s.blits[i].obj].push_back(i);
        return m;
    };
    const auto in_a = pieces(a), in_b = pieces(b);
    mo.part_a.assign(a.blits.size(), {});
    mo.part_b.assign(b.blits.size(), {});
    const auto same_graphic = [](const BlitCmd& p, const BlitCmd& q) {
        return p.pc == q.pc && p.apt == q.apt && p.bpt == q.bpt && p.w == q.w && p.h == q.h;
    };
    for (auto& [record, move] : mo.objects) {
        const auto pa = in_a.find(record), pb = in_b.find(record);
        if (pa == in_a.end() || pb == in_b.end())
            continue;
        const std::vector<uint32_t>&A = pa->second, &B = pb->second;
        std::vector<int> partner(A.size(), -1);
        std::vector<char> taken(B.size(), 0);
        bool common[2] = {true, true}, any = false, told[2] = {false, false};
        float offset[2] = {0, 0};
        for (size_t i = 0; i < A.size(); ++i) {
            const BlitCmd& p = a.blits[A[i]];
            Place pp, qp;
            place_of(a, p, pp);
            float best = 1e9f;
            for (size_t j = 0; j < B.size(); ++j) {
                const BlitCmd& q = b.blits[B[j]];
                if (taken[j] || !same_graphic(p, q))
                    continue;
                place_of(b, q, qp);
                if (qp.plane != pp.plane)
                    continue;
                const float ex = float(qp.x - pp.x) - move[0], ey = float(qp.y - pp.y) - move[1];
                if (std::fabs(ex) > kMaxSlide || std::fabs(ey) > kMaxSlide)
                    continue;
                const float cost = std::fabs(ex) + std::fabs(ey);
                if (cost < best) {
                    best = cost;
                    partner[i] = int(j);
                }
            }
            if (partner[i] < 0)
                continue;
            taken[size_t(partner[i])] = 1;
            place_of(b, b.blits[B[size_t(partner[i])]], qp);
            const float extra[2] = {float(qp.x - pp.x) - move[0], float(qp.y - pp.y) - move[1]};
            const int own[2] = {qp.x - pp.x, qp.y - pp.y};
            for (int axis = 0; axis < 2; ++axis) {
                // A piece that stays where it is while the record moves (the wall in front of an enemy coming out of
                // it) says nothing about the others, unless the scenery moves: then it is no wall, but an object that
                // goes down as much as the scroll goes back.
                if (!own[axis] && move[axis] != 0 && (axis == 0 || mo.fg_dy == 0))
                    continue;
                if (!told[axis])
                    offset[axis] = extra[axis];
                else if (offset[axis] != extra[axis])
                    common[axis] = false;
                told[axis] = true;
            }
            any = true;
        }
        if (!any) {
            // An object that turns round takes a graphic anchored at its other end: its record jumps by the width of
            // the graphic while the picture stays where it is. It moves as its picture does.
            constexpr float kTurn = 16.0f;
            const auto corner = [&](const Step& s, const std::vector<uint32_t>& blits) {
                std::array<int, 2> at{1 << 20, 1 << 20};
                Place p;
                for (uint32_t i : blits) {
                    place_of(s, s.blits[i], p);
                    at = {std::min(at[0], p.x), std::min(at[1], p.y)};
                }
                return at;
            };
            const auto ca = corner(a, A), cb = corner(b, B);
            const float drawn[2] = {float(cb[0] - ca[0]), float(cb[1] - ca[1])};
            if (std::fabs(move[0]) >= kTurn && std::fabs(drawn[0]) <= kMaxSlide &&
                std::fabs(drawn[1] - move[1]) <= kMaxSlide)
                move[0] = drawn[0];
            continue;
        }
        const float rest[2] = {move[0] + (common[0] ? offset[0] : 0.0f), move[1] + (common[1] ? offset[1] : 0.0f)};
        std::vector<char> used_b(B.size(), 0);
        for (size_t i = 0; i < A.size(); ++i) {
            if (partner[i] < 0) {
                mo.part_a[A[i]] = {true, rest[0], rest[1], true};
                continue;
            }
            Place p, q;
            place_of(a, a.blits[A[i]], p);
            place_of(b, b.blits[B[size_t(partner[i])]], q);
            const PairMotion::PartMove m{true, float(q.x - p.x), float(q.y - p.y)};
            mo.part_a[A[i]] = m;
            mo.part_b[B[size_t(partner[i])]] = m;
            used_b[size_t(partner[i])] = 1;
        }
        for (size_t j = 0; j < B.size(); ++j)
            if (!used_b[j])
                mo.part_b[B[j]] = {true, rest[0], rest[1], true};
    }
}

// The wall in front of an enemy coming out of a hole: tiles of the enemy's own on the scenery's grid that move with the
// scenery. One the pairing of the pieces left without a partner (the enemy has just come out or has left the hole, or
// the end of the playfield cuts it a line more each step) is the same tile of the same enemy one scroll step on in the
// other step, or, for a piece of a whose enemy draws nothing there, came from z with the scenery while the enemy moved
// some other way. It moves with the scenery instead of with the enemy.
void Interpolator::measure_walls(const Step* z, const Step& a, const Step& b, PairMotion& mo) const {
    const int fg = mo.fg_dy;
    // The scroll from z to a. It is not always the one from a to b: when the ship starts to pull the scroll back, or
    // lets it go on, the wall of the enemy that leaves its hole in that very step came from z the other way.
    int came = fg;
    if (z)
        if (const int pz = foreground_phase(*z), pa = foreground_phase(a); pz >= 0 && pa >= 0)
            came = (pa - pz + 24) % 16 - 8;
    // p, then q one step later: the same tile one scroll step further on (one the end of the playfield cuts has lost
    // the lines it moved on)
    const auto moved_on = [](const Step& sp, const BlitCmd& p, const Step& sq, const BlitCmd& q, int dy) {
        Place pp, qp;
        return p.obj == q.obj && p.apt == q.apt && sp.layout->tile_pc(p.pc) && sq.layout->tile_pc(q.pc) &&
               place_of(sp, p, pp) && place_of(sq, q, qp) && pp.plane == qp.plane && pp.x == qp.x &&
               qp.y - pp.y == dy && (p.h == q.h || (qp.y + q.h == kPlayfieldLines && p.h - q.h == dy));
    };
    std::unordered_map<uint32_t, const ObjectSnap*> before;
    if (z)
        for (const ObjectSnap& o : z->objects)
            before[o.addr] = &o;
    const auto came_from_z = [&](const BlitCmd& t) {
        const auto record =
            std::find_if(a.objects.begin(), a.objects.end(), [&](const ObjectSnap& o) { return o.addr == t.obj; });
        const auto old = before.find(t.obj);
        if (record == a.objects.end() || old == before.end() || old->second->update != record->update)
            return false;
        if (record->x == old->second->x && record->y - old->second->y == came)
            return false; // the record moved with the scenery too: nothing tells the piece from the rest of it
        return std::any_of(z->blits.begin(), z->blits.end(),
                           [&](const BlitCmd& p) { return moved_on(*z, p, a, t, came); });
    };
    const auto mark = [&](const Step& s, std::vector<PairMotion::PartMove>& parts, const Step& other, bool first) {
        const int phase = foreground_phase(s);
        for (uint32_t i = 0; i < s.blits.size() && i < parts.size(); ++i) {
            PairMotion::PartMove& m = parts[i];
            const BlitCmd& t = s.blits[i];
            if ((m.set && !m.alone) || !on_foreground_grid(s, phase, t))
                continue;
            const bool wall = std::any_of(other.blits.begin(), other.blits.end(),
                                          [&](const BlitCmd& q) {
                                              return first ? moved_on(s, t, other, q, fg)
                                                           : moved_on(other, q, s, t, fg);
                                          }) ||
                              (first && z && came_from_z(t));
            if (wall)
                m = {true, 0.0f, float(fg), false};
        }
        // The game does not draw a tile that is wholly above the screen, so the top one of the wall has no partner in
        // the step before it comes in, or after it goes out: it moves as the one right under it, or, when the object
        // draws no other tile to tell, as the scenery whose grid it is on.
        for (uint32_t i = 0; i < s.blits.size() && i < parts.size(); ++i) {
            const BlitCmd& t = s.blits[i];
            Place at, under;
            if ((parts[i].set && !parts[i].alone) || !on_foreground_grid(s, phase, t) || !place_of(s, t, at) ||
                (first ? std::min(at.y + fg, at.y - came) : at.y - fg) > -kGutterLines)
                continue;
            bool told = false;
            for (uint32_t j = 0; j < s.blits.size() && j < parts.size(); ++j) {
                const PairMotion::PartMove& m = parts[j];
                if (s.blits[j].obj != t.obj || !m.set || m.alone || !s.layout->tile_pc(s.blits[j].pc) ||
                    !place_of(s, s.blits[j], under) || under.plane != at.plane)
                    continue;
                told = true;
                if (m.dx == 0 && m.dy == float(fg) && under.x == at.x && under.y == at.y + 16) {
                    told = false;
                    break;
                }
            }
            if (!told) // still alone: the other step takes it from here (edge_rows)
                parts[i] = {true, 0.0f, float(fg), true};
        }
    };
    mark(a, mo.part_a, b, true);
    mark(b, mo.part_b, a, false);
}

// The movement of the player's wide beams. A beam first grows upwards out of the ship (its record stays, its length
// grows) and then flies off (both ends move), 32 lines per step either way.
void Interpolator::measure_beams(const Step& a, const Step& b, PairMotion& mo) const {
    constexpr float kSpeed = 32.0f;
    constexpr int kFull = 65; // from this length the game draws the lower end too, and the beam flies
    const uint32_t draw = a.layout->beam_draw;
    if (!draw)
        return;
    std::unordered_map<uint32_t, const ObjectSnap*> in_a, tanks;
    for (const ObjectSnap& o : a.objects)
        if (o.beam == 1)
            in_a[o.addr] = &o;
        else if (o.beam == 2)
            tanks[o.addr] = &o;
    // A tank's beam grows and then flies on; one that is only in one of the steps appears or goes where it is.
    for (const ObjectSnap& o : b.objects) {
        if (o.beam != 2)
            continue;
        const auto it = tanks.find(o.addr);
        if (it == tanks.end() || it->second->update != o.update)
            continue;
        const ObjectSnap& p = *it->second;
        const PairMotion::BeamMove m{float(o.left - p.left), float(o.top - p.top), float(o.bottom - p.bottom)};
        if (std::fabs(m.top) <= 48 && std::fabs(m.bottom) <= 48 && std::fabs(m.dx) <= 48)
            mo.beams_a[o.addr] = mo.beams_b[o.addr] = m;
    }
    for (const ObjectSnap& o : b.objects) {
        if (o.beam != 1)
            continue;
        const auto it = in_a.find(o.addr);
        if (it != in_a.end()) {
            const ObjectSnap& p = *it->second;
            const PairMotion::BeamMove m{float(o.x - p.x), float((o.y - o.length) - (p.y - p.length)),
                                         float(o.y - p.y)};
            // the same beam flies on; anything else is a new beam in a reused record
            if (p.update == o.update && m.top <= 0 && m.bottom <= 0 && m.top >= -48 && m.bottom >= -48) {
                mo.beams_a[o.addr] = mo.beams_b[o.addr] = m;
                in_a.erase(it);
                continue;
            }
        }
        mo.beams_b[o.addr] = {0, -float(std::min(int(o.length), int(kSpeed))), o.length >= kFull ? -kSpeed : 0.0f};
    }
    for (const auto& [addr, p] : in_a)
        mo.beams_a[addr] = {0, -kSpeed, p->length >= kFull ? -kSpeed : 0.0f};
}

PairMotion Interpolator::analyse(const Step* z, const Step& a, const Step& b) const {
    PairMotion mo;
    if (!gameplay(a) || !gameplay(b)) {
        mo.why = "not a gameplay step";
        return mo;
    }
    if (b.index != a.index + 1) {
        mo.why = "steps not consecutive";
        return mo;
    }
    uint32_t frames = b.swap_frame - a.swap_frame;
    if (frames < 2 || frames > 8) {
        mo.why = "step interval out of range";
        return mo;
    }
    if (blank(a) || blank(b)) {
        mo.why = "screen clear";
        return mo;
    }

    // Far layer: content moves down by the decrease of the ring row.
    mo.far_step = wrap192(drawn_ring(a) - drawn_ring(b));
    if (std::abs(mo.far_step) > 4) {
        mo.why = "far layer jump";
        return mo;
    }
    mo.far_from = 0;
    mo.far_to = float(mo.far_step);
    // Constant speed: the layer moves every other step in the original, so show the two-step average.
    if (z && gameplay(*z) && z->index + 1 == a.index) {
        int prev = wrap192(drawn_ring(*z) - drawn_ring(a));
        if (std::abs(prev) <= 4) {
            // Positions relative to a: z at -prev, a at 0, b at far_step; show the two-step moving average.
            mo.far_from = -0.5f * float(prev);
            mo.far_to = 0.5f * float(mo.far_step);
        }
    }

    // Foreground tiles: the most common dy between tile blits with the same source, column and plane.
    std::map<std::array<uint32_t, 4>, std::vector<int>> prev;
    for (const BlitCmd& t : a.blits)
        if (a.layout->tile_pc(t.pc) && !t.obj)
            prev[{t.apt, t.bpt, uint32_t(t.x), uint32_t(t.plane)}].push_back(signed_line(a, t.dpt));
    std::map<int, int> votes;
    for (const BlitCmd& t : b.blits) {
        if (!b.layout->tile_pc(t.pc) || t.obj)
            continue;
        auto it = prev.find({t.apt, t.bpt, uint32_t(t.x), uint32_t(t.plane)});
        if (it == prev.end())
            continue;
        int y = signed_line(b, t.dpt), best = 1 << 20;
        for (int py : it->second)
            if (std::abs(y - py) < std::abs(best))
                best = y - py;
        ++votes[best];
    }
    if (!votes.empty())
        mo.fg_dy =
            std::max_element(votes.begin(), votes.end(), [](auto& p, auto& q) { return p.second < q.second; })->first;
    else {
        mo.fg_dy = int16_t(a.vars[kScrollCD0] - b.vars[kScrollCD0]);
        // With no tiles on screen a jump of the counter is the game rebasing it (the last boss arrives): nothing moved.
        const auto tiles = [](const Step& s) {
            return std::any_of(s.blits.begin(), s.blits.end(),
                               [&](const BlitCmd& t) { return !t.obj && s.layout->tile_pc(t.pc); });
        };
        if (std::abs(mo.fg_dy) > 8 && !tiles(a) && !tiles(b))
            mo.fg_dy = 0;
    }
    if (std::abs(mo.fg_dy) > 8) {
        mo.why = "foreground scroll jump";
        return mo;
    }

    // Objects: same record and update handler in both steps, with a plausible move. A record that jumps is a
    // cut for that object only (it is reused for a new object, or warped); when most objects jump at once the
    // whole scene was cut.
    std::unordered_map<uint32_t, const ObjectSnap*> pa;
    for (const ObjectSnap& o : a.objects)
        pa[o.addr] = &o;
    // Only what is drawn says whether the scene was cut: the game also moves records about before showing them.
    std::unordered_map<uint32_t, bool> drawn;
    for (const Step* s : {&a, &b})
        for (const BlitCmd& c : s->blits)
            if (c.obj)
                drawn[c.obj] = true;
    int matched = 0, jumped = 0;
    for (const ObjectSnap& o : b.objects) {
        auto it = pa.find(o.addr);
        if (it != pa.end() && o.burst)
            mo.objects[o.addr] = {0.0f, float(mo.fg_dy)}; // a ball and its explosion, on the wall
        if (it == pa.end() || it->second->update != o.update)
            continue;
        const bool seen = drawn.count(o.addr) != 0;
        matched += seen;
        int dx = o.x - it->second->x, dy = o.y + o.drift - it->second->y - it->second->drift;
        if (std::abs(dx) > opt.max_object_jump || std::abs(dy) > opt.max_object_jump) {
            jumped += seen;
            continue;
        }
        mo.objects[o.addr] = {float(dx), float(dy)};
    }
    if (matched >= 4 && 2 * jumped > matched) {
        mo.why = "objects jump";
        mo.objects.clear();
        return mo;
    }
    measure_parts(a, b, mo);
    measure_walls(z && gameplay(*z) && z->index + 1 == a.index ? z : nullptr, a, b, mo);
    measure_beams(a, b, mo);

    // Stars: continuous line position, wrapping at line 192.
    for (int j = 0; j < kStars; ++j) {
        float d = star_line(b, j) - star_line(a, j);
        if (d > 96)
            d -= 192;
        if (d < -96)
            d += 192;
        mo.star_dy[size_t(j)] = d;
        mo.star_ok[size_t(j)] = std::fabs(d) < 8 && b.stars[size_t(3 * j + 1)] && a.stars[size_t(3 * j + 1)];
    }
    mo.ok = true;
    return mo;
}

void Interpolator::replay_blit(const Step& s, const BlitCmd& b, int ox, int oy, bool clip, uint8_t layer, int y0,
                               int y1, uint8_t* cv, uint8_t* wp, uint8_t wt, uint32_t behind, int pass) {
    if (b.data == ~0u || !(b.con0 & 0x100))
        return; // line / fill mode (not used in gameplay), or no D
    const int S = opt.scale;
    const bool desc = b.con1 & 2;
    const int inc = desc ? -2 : 2;
    int dmod = b.dmod & ~1;
    if (desc)
        dmod = -dmod;
    // A cookie-cut reads C from the destination it writes, so it is evaluated against the canvas.
    const bool cookie = (b.con0 & 0x200) && b.cpt == b.dpt && b.cmod == b.dmod;
    const uint8_t mt = uint8_t(b.con0);
    uint16_t mk[8];
    for (int k = 0; k < 8; ++k)
        mk[k] = (mt >> k) & 1 ? 0xFFFF : 0;
    const bool with_weights = layer >= uint8_t(int(Layer::Stars) << 4);
    const uint8_t* ex = expand_.data();
    const int n16 = 16 * S, n8 = 8 * S;
    const int64_t base = int64_t(s.draw_buf) - int64_t(kGutterLines) * kLineBytes;
    const int64_t bytes = int64_t(kGutterLines + kLines) * kLineBytes;
    const int ylimit = std::min(y1, clip ? (kGutterLines + kPlayfieldLines) * S : h_);
    const uint16_t* wd = &s.words[b.data];
    uint32_t dpt = b.dpt;
    // A word that reaches into the wall of the enemy's hole is drawn pixel by pixel, without the pixels inside it.
    const auto near_wall = [&](int xa, int xb, int ya, int yb) {
        for (const Wall& wl : walls_)
            if (behind && wl.obj == behind && xa <= wl.x1 && xb >= wl.x0 && ya <= wl.y1 && yb >= wl.y0)
                return true;
        return std::any_of(nests_.begin(), nests_.end(), [&](const NestNow& n) { return n.nest->fly == behind; });
    };
    for (int y = 0; y < b.h; ++y, dpt += uint32_t(dmod)) {
        for (int x = 0; x < b.w; ++x, wd += 3, dpt += uint32_t(inc)) {
            const int64_t off = int64_t(dpt & s.chip_mask) - base;
            if (off < 0 || off >= bytes)
                continue;
            const int Y0 = int(off / kLineBytes) * S + oy;
            const int ya = std::max(Y0, y0), yb = std::min(Y0 + S, ylimit);
            if (ya >= yb)
                continue;
            // Per pixel: D = r0 where the destination bit is 0, r1 where it is 1.
            const uint16_t r0 = minterm_masks(mk, wd[0], wd[1], cookie ? 0 : wd[2]);
            const uint16_t r1 = cookie ? minterm_masks(mk, wd[0], wd[1], 0xFFFF) : r0;
            const uint16_t set = r0 & r1, clr = uint16_t(~r0 & ~r1), tog = uint16_t(r0 & ~r1);
            if (!(set | clr | tog))
                continue;
            const uint8_t pbit = uint8_t(1 << (off % kLineBytes / kRowBytes));
            const int px0 = int(off % kRowBytes) * 8;
            const int X0w = px0 * S + ox;
            if (X0w >= 0 && X0w + n16 <= w_ && !near_wall(X0w, X0w + n16, ya, yb)) {
                // The whole word is on the canvas: its sixteen pixels as byte masks, applied to each row at once.
                alignas(16) uint8_t Ms[64], Mc[64], Mt[64];
                std::memcpy(Ms, ex + size_t(set >> 8) * size_t(n8), size_t(n8));
                std::memcpy(Ms + n8, ex + size_t(set & 255) * size_t(n8), size_t(n8));
                std::memcpy(Mc, ex + size_t(clr >> 8) * size_t(n8), size_t(n8));
                std::memcpy(Mc + n8, ex + size_t(clr & 255) * size_t(n8), size_t(n8));
                std::memcpy(Mt, ex + size_t(tog >> 8) * size_t(n8), size_t(n8));
                std::memcpy(Mt + n8, ex + size_t(tog & 255) * size_t(n8), size_t(n8));
                for (int Y = ya; Y < yb; ++Y) {
                    uint8_t* __restrict row = &cv[size_t(Y) * size_t(w_) + size_t(X0w)];
                    for (int j = 0; j < n16; ++j) {
                        const uint8_t old = row[j], sb = uint8_t(pbit & Ms[j]), cb = uint8_t(pbit & Mc[j]),
                                      tb = uint8_t(pbit & Mt[j]);
                        const uint8_t aff = uint8_t(Ms[j] | Mc[j] | Mt[j]);
                        const uint8_t nv = uint8_t((((old | sb) & ~cb) ^ tb) & 15) | layer;
                        row[j] = uint8_t((nv & aff) | (old & ~aff));
                    }
                    if (with_weights) {
                        uint8_t* __restrict wrow = &wp[size_t(Y) * size_t(w_) + size_t(X0w)];
                        for (int j = 0; j < n16; ++j) {
                            const uint8_t aff = uint8_t(Ms[j] | Mc[j] | Mt[j]);
                            wrow[j] = uint8_t((wt & aff) | (wrow[j] & ~aff));
                        }
                    }
                }
                continue;
            }
            for (int i = 0; i < 16; ++i) {
                const uint16_t m = uint16_t(0x8000 >> i);
                if (!((set | clr | tog) & m))
                    continue;
                const int X0 = (px0 + i) * S + ox, xa = std::max(X0, 0), xb = std::min(X0 + S, w_);
                if (xa >= xb)
                    continue;
                for (int Y = ya; Y < yb; ++Y) {
                    uint8_t* row = &cv[size_t(Y) * size_t(w_)];
                    if (behind) {
                        for (int X = xa; X < xb; ++X) {
                            if (behind_wall(behind, X, Y, pass))
                                continue;
                            if (with_weights)
                                wp[size_t(Y) * size_t(w_) + size_t(X)] = wt;
                            row[X] = set & m   ? uint8_t(((row[X] | pbit) & 15) | layer)
                                     : clr & m ? uint8_t((row[X] & 15 & ~pbit) | layer)
                                               : uint8_t(((row[X] ^ pbit) & 15) | layer);
                        }
                        continue;
                    }
                    if (layer >= uint8_t(int(Layer::Stars) << 4))
                        std::memset(&wp[size_t(Y) * size_t(w_) + size_t(xa)], wt, size_t(xb - xa));
                    if (set & m)
                        for (int X = xa; X < xb; ++X)
                            row[X] = uint8_t(((row[X] | pbit) & 15) | layer);
                    else if (clr & m)
                        for (int X = xa; X < xb; ++X)
                            row[X] = uint8_t((row[X] & 15 & ~pbit) | layer);
                    else
                        for (int X = xa; X < xb; ++X)
                            row[X] = uint8_t(((row[X] ^ pbit) & 15) | layer);
                }
            }
        }
    }
}

void Interpolator::replay_write(const Step& s, const CpuWrite& w, int ox, int oy, bool clip, bool star, uint8_t layer,
                                int y0, int y1, uint8_t* cv, uint8_t* wp, uint8_t wt) {
    const int S = opt.scale;
    const int64_t off = int64_t(w.addr) - (int64_t(s.draw_buf) - int64_t(kGutterLines) * kLineBytes);
    if (off < 0 || off >= int64_t(kGutterLines + kLines) * kLineBytes)
        return;
    const int bits = w.size == 1 ? 8 : 16;
    const uint32_t set = w.value & ~w.old, clr = w.old & ~w.value;
    if (!set && !clr)
        return;
    const int Y0 = int(off / kLineBytes) * S + oy;
    const int ya = std::max(Y0, y0), yb = std::min({Y0 + S, y1, clip ? (kGutterLines + kPlayfieldLines) * S : h_});
    if (ya >= yb)
        return;
    const int px0 = int(off % kRowBytes) * 8;
    const uint8_t pbit = uint8_t(1 << (off % kLineBytes / kRowBytes)),
                  allowed = star ? s.layout->star_planes(w.pc) : 0xF;
    for (int i = 0; i < bits; ++i) {
        const uint32_t m = 1u << (bits - 1 - i);
        if (!((set | clr) & m))
            continue;
        const int X0 = (px0 + i) * S + ox, xa = std::max(X0, 0), xb = std::min(X0 + S, w_);
        for (int Y = ya; Y < yb; ++Y) {
            uint8_t* row = &cv[size_t(Y) * size_t(w_)];
            for (int X = xa; X < xb; ++X) {
                uint8_t& p = row[X];
                if (set & m) {
                    // A star is only drawn on empty background ($233A tests all four planes first). Where the layout
                    // says the captured writes are exact (CaptureLayout::star_writes_exact), the game already did that
                    // test for a write at its own position, so the rule only matters once interpolation has moved the
                    // star.
                    if (star && (p & 15 & ~allowed) && !(s.layout->star_writes_exact && !(ox | oy)))
                        continue;
                    p = uint8_t(((p | pbit) & 15) | layer);
                    wp[size_t(Y) * size_t(w_) + size_t(X)] = wt;
                } else {
                    p = uint8_t((p & 15 & ~pbit) | layer);
                    wp[size_t(Y) * size_t(w_) + size_t(X)] = wt;
                }
            }
        }
    }
}

void Interpolator::draw_body(const Cmd& c, int pass, int y0, int y1, uint8_t* cv, uint8_t* wp) const {
    const int S = opt.scale;
    const Body& b = bodies_[size_t(c.body)];
    const int ya = std::max({b.top[pass], y0, kGutterLines * S}),
              yb = std::min({b.bottom[pass], y1, (kGutterLines + kPlayfieldLines) * S});
    const int word = b.left & ~15, shift = b.left & 15;
    uint32_t m[5];
    for (int k = 0; k < 5; ++k)
        m[k] = shift ? b.masks[size_t(k)] >> shift | b.masks[size_t(k)] << (32 - shift) : b.masks[size_t(k)];
    for (int i = 0; i < 32; ++i) {
        const uint32_t bit = 0x80000000u >> i;
        uint8_t ink = 0;
        for (int p = 0; p < kPlanes; ++p)
            if (m[p + 1] & bit)
                ink |= uint8_t(1 << p);
        const uint8_t keep = m[0] & bit ? 15 : 0;
        if ((keep == 15 && !ink) || word + i < 0 || word + i >= kWidth)
            continue;
        const int X0 = (word + i) * S + b.x[pass], xa = std::max(X0, 0), xb = std::min(X0 + S, w_);
        for (int Y = ya; Y < yb; ++Y)
            for (int X = xa; X < xb; ++X) {
                const size_t at = size_t(Y) * size_t(w_) + size_t(X);
                cv[at] = uint8_t((cv[at] & keep) | ink | c.layer);
                wp[at] = c.w;
            }
    }
}

// One of the sparks of Super Nashwan Power, as $6236 draws it: three lines of three pixels, colour 7 with the corners
// in 5 over what planes 1 and 3 have there. In the routine's variant for a spark across two words the part in the
// second word has its last line one line too low, and full rows above it.
void Interpolator::draw_spark(const Step& s, const Cmd& c, int pass, int y0, int y1, uint8_t* cv, uint8_t* wp) const {
    const int S = opt.scale;
    const int x = s.sparks[size_t(c.spark) * 4], y = s.sparks[size_t(c.spark) * 4 + 1];
    const int ox = c.ox + (pass && c.fx ? 1 : 0), oy = c.oy + (pass && c.fy ? 1 : 0);
    const bool split = (x & 15) > 12;
    for (int i = 0; i < 3; ++i) {
        const bool second = split && (x & 15) + i >= 16;
        const int X0 = (x + i) * S + ox, xa = std::max(X0, 0), xb = std::min(X0 + S, w_);
        for (int line = 0; line < (second ? 4 : 3); ++line) {
            const bool end = line == 0 || line == (second ? 3 : 2);
            const uint8_t set = end && i != 1 ? 5 : 7, clear = end && i != 1 ? 0 : 8;
            const int Y0 = (kGutterLines + y + line) * S + oy;
            const int ya = std::max({Y0, y0, kGutterLines * S}),
                      yb = std::min({Y0 + S, y1, (kGutterLines + kPlayfieldLines) * S});
            for (int Y = ya; Y < yb; ++Y)
                for (int X = xa; X < xb; ++X) {
                    const size_t at = size_t(Y) * size_t(w_) + size_t(X);
                    cv[at] = uint8_t((((cv[at] & 15) | set) & ~clear) | c.layer);
                    wp[at] = c.w;
                }
        }
    }
}

Interpolator::Turned Interpolator::turn_now(const EdgeBob& bob, const Step& adjacent, const PairMotion& motion,
                                            float fraction, bool from_a, int top) const {
    const auto [x, y] =
        bob.scenery ? std::array<double, 2>{bob.x, bob.y} : bob_place(bob, adjacent, motion, fraction, from_a);
    float angle = bob.angle;
    if (motion.ok)
        if (const EdgeBob* other = same_bob(bob, adjacent); other && other->turns) {
            if (from_a ? other->first_angle : bob.first_angle)
                angle = from_a ? other->angle : bob.angle;
            else
                angle += (from_a ? fraction : -fraction) * turn_between(bob.angle, other->angle);
        }
    const float S = float(opt.scale);
    if (bob.plain)
        return {&bob, float(x + bob.width / 2.0) * S, float(y + bob.height / 2.0) * S + float(top), {}, bob.plain,
                int(std::lround(x * opt.scale)), int(std::lround(y * opt.scale)) + top,
                x * opt.scale, y * opt.scale + top};
    Turned t{&bob, float(x) * S + bob.art->centre_x() * S, float(y) * S + bob.art->centre_y() * S + float(top), {}, nullptr};
    if (!opt.turn_grid)
        t.pose = bob.art->pose(bob.base_angle + angle, opt.turn_way, bob.mirrored);
    if (!t.pose.picture) {
        t.frame = bob.art->frame(bob.base_angle + angle, opt.turn_way, bob.mirrored);
        // Whole pixels of the original in the picture; it moves by canvas pixels, as any other sprite.
        t.at_x = (x + (bob.width - bob.art->size()) / 2) * opt.scale;
        t.at_y = (y + (bob.height - bob.art->size()) / 2) * opt.scale + top;
        t.left = int(std::lround(t.at_x));
        t.top = int(std::lround(t.at_y));
    }
    return t;
}

uint8_t Interpolator::Turned::draw(int px, int py, int scale, bool grid, const uint32_t* colours, uint32_t& to) const {
    const auto over = [&](uint32_t colour, uint8_t ink, int cover) { // cover of 255
        if (cover < 8)
            return kNoInk;
        if (bob->flash)
            colour = colours[ink = 7];
        to = cover >= 252 ? colour : lerp_pixel(to, colour, (cover * 128 + 127) / 255);
        return ink;
    };
    if (frame) {
        const int fx = px - left, fy = py - top, size = frame->size * scale;
        if (fx < 0 || fy < 0 || fx >= size || fy >= size)
            return kNoInk;
        const size_t at = size_t(fy / scale) * size_t(frame->size) + size_t(fx / scale);
        if (frame->tone.empty())
            return frame->ink[at] == kNoInk ? kNoInk : over(colours[frame->ink[at]], frame->ink[at], 255);
        const TurnTone& t = frame->tone[at];
        return over(lerp_pixel(colours[t.a], colours[t.b], (t.mix * 128 + 127) / 255), t.mix < 128 ? t.a : t.b, t.cover);
    }
    const float s = float(scale);
    const float u = grid ? (std::floor(float(px) / s) + 0.5f) * s : float(px) + 0.5f;
    const float v = grid ? (std::floor(float(py) / s) + 0.5f) * s : float(py) + 0.5f;
    if (!pose.soft) {
        const uint8_t ink = pose.at((u - x) / s, (v - y) / s);
        return ink == kNoInk ? kNoInk : over(colours[ink], ink, 255);
    }
    // Sixteen places of the canvas pixel.
    uint32_t red = 0, green = 0, blue = 0, all = 0;
    uint8_t ink = kNoInk;
    for (int i = 0; i < 16; ++i) {
        const uint8_t own = pose.at((u + (float(i % 4) - 1.5f) / 4 - x) / s, (v + (float(i / 4) - 1.5f) / 4 - y) / s);
        if (own == kNoInk)
            continue;
        const uint32_t c = colours[ink = own & 15];
        red += c & 255;
        green += c >> 8 & 255;
        blue += c >> 16 & 255;
        ++all;
    }
    if (!all)
        return kNoInk;
    const auto byte = [&](uint32_t sum) { return (sum + all / 2) / all; };
    return over(byte(red) | byte(green) << 8 | byte(blue) << 16 | 0xFF000000u, ink, int(all * 255 / 16));
}

void Interpolator::draw_turned(const Cmd& c, int pass, int y0, int y1, uint8_t* cv, uint8_t* wp) {
    const int S = opt.scale;
    const Turned& t = turned_[size_t(c.turned)];
    std::vector<uint32_t>& tones = pass ? tones2_ : tones_;
    const uint32_t* colours = &palette_[c.layer];
    const int ox = c.ox + (pass && c.fx ? 1 : 0), oy = c.oy + (pass && c.fy ? 1 : 0); // a turret: with its tiles
    const int half = t.bob->width * S / 2 + 1 + S;
    const int xa = std::max(int(t.x) + ox - half, 0), xb = std::min(int(t.x) + ox + half + 1, w_);
    const int ya = std::max({int(t.y) + oy - half, y0, kGutterLines * S}),
              yb = std::min({int(t.y) + oy + half + 1, y1, (kGutterLines + kPlayfieldLines) * S});
    for (int y = ya; y < yb; ++y)
        for (int x = xa; x < xb; ++x) {
            const size_t at = size_t(y) * size_t(w_) + size_t(x);
            const int under = (cv[at] & ~kToned) >> 4;
            if (t.bob->under && (under == int(Layer::Tiles) || under == int(Layer::Cover)))
                continue;
            uint32_t colour = cv[at] & kToned ? tones[at] : palette_[cv[at]];
            const uint8_t ink = t.draw(x - ox, y - oy, S, opt.grid, colours, colour);
            if (ink == kNoInk || (c.behind && behind_wall(c.behind, x, y, pass)))
                continue;
            cv[at] = uint8_t(ink | c.layer);
            if (colour != colours[ink]) {
                cv[at] |= kToned;
                tones[at] = colour;
            }
            wp[at] = c.w;
        }
}

void Interpolator::build(const Step& s, const PairMotion& mo, float f, bool from_a, ShipInput ship) {
    const int S = opt.scale;
    // Motion of the far layer at this t, relative to this step's own position.
    const float t = from_a ? f : 1.0f + f;
    const float far = mo.far_from + (mo.far_to - mo.far_from) * t - (from_a ? 0.0f : float(mo.far_step));
    auto px = [&](float d) { return int(std::lround(d * float(S))); };
    // On the pixel grid a displacement is whole Amiga pixels; halves round the same way from either step.
    auto snap = [&](float d) { return opt.grid ? std::floor(d + 0.5f) : d; };
    // The place of a command: whole canvas pixels, and what is left over goes to the second pass as a weight.
    auto place = [&](Cmd& c, float dx, float dy) {
        const float rx = snap(dx) * float(S), ry = snap(dy) * float(S);
        const float fxw = std::floor(rx), fyw = std::floor(ry);
        int wx = int(std::lround((rx - fxw) * 128.0f)), wy = int(std::lround((ry - fyw) * 128.0f));
        c.ox = int(fxw) + (wx >= 128 ? 1 : 0);
        c.oy = int(fyw) + (wy >= 128 ? 1 : 0);
        if (wx >= 128)
            wx = 0;
        if (wy >= 128)
            wy = 0;
        c.fx = wx > 0;
        c.fy = wy > 0;
        c.w = uint8_t(c.fx && c.fy ? (wx + wy + 1) / 2 : c.fx ? wx : wy);
    };

    // An enemy drawn turned is placed like the rest of the picture: whole canvas pixels, and what is left over as the
    // weight of the second pass. Rounded to a whole pixel it shook against what it rides on.
    auto place_turned = [&](Cmd& c, Turned t) {
        if (t.frame && !t.bob->scenery) {
            const double x = std::floor(t.at_x), y = std::floor(t.at_y);
            const int wx = int(std::lround((t.at_x - x) * 128.0)), wy = int(std::lround((t.at_y - y) * 128.0));
            t.left = int(x) + wx / 128;
            t.top = int(y) + wy / 128;
            c.fx = (wx & 127) != 0;
            c.fy = (wy & 127) != 0;
            c.w = uint8_t(c.fx && c.fy ? ((wx & 127) + (wy & 127) + 1) / 2 : c.fx ? wx & 127 : wy & 127);
        }
        c.turned = int(turned_.size());
        turned_.push_back(t);
        cmds_.push_back(c);
    };

    float ship_dx = 0.0f, ship_dy = 0.0f;
    led_.clear();
    led_dx_ = led_dy_ = 0.0f;
    if (ship.object && (ship.x || ship.y)) {
        const auto motion = mo.objects.find(ship.object);
        const auto obj = std::find_if(s.objects.begin(), s.objects.end(),
                                      [&](const ObjectSnap& o) { return o.addr == ship.object; });
        if (motion != mo.objects.end() && obj != s.objects.end()) {
            // Lead by one native pixel (roughly one refresh at the stock ship speed).
            // Use the movement routine's bounds. The next logic step confirms the ship's position.
            const float x = obj->x + f * motion->second[0], y = obj->y + f * motion->second[1];
            ship_dx = std::clamp(float(ship.x), std::min(0.0f, 14.0f - x), std::max(0.0f, 304.0f - x));
            ship_dy = std::clamp(float(ship.y), std::min(0.0f, 16.0f - y), std::max(0.0f, 176.0f - y));
            // What is mounted on the ship is in the ship's two lists and moves exactly as it does: it goes with it.
            for (const ObjectSnap& o : s.objects) {
                if (o.list > 1 || std::abs(o.x - obj->x) > 96 || std::abs(o.y - obj->y) > 96)
                    continue;
                const auto own = mo.objects.find(o.addr);
                if (o.addr == ship.object || (own != mo.objects.end() && own->second == motion->second))
                    led_.push_back(o.addr);
            }
            led_dx_ = ship_dx;
            led_dy_ = ship_dy;
        }
    }
    bool shifted_ship = false;

    // Star index by the plane-0 word offset it draws at.
    std::unordered_map<uint32_t, int> star_at;
    for (int j = 0; j < kStars; ++j)
        if (s.stars[size_t(3 * j + 1)])
            star_at[uint32_t(s.stars[size_t(3 * j)])] = j;

    const std::vector<PairMotion::PartMove>& parts = from_a ? mo.part_a : mo.part_b;
    const std::vector<PairMotion::PartMove>& other_parts = from_a ? mo.part_b : mo.part_a;
    const int tile_phase = foreground_phase(s);
    const auto in_wall = [&](const BlitCmd& t) { return on_foreground_grid(s, tile_phase, t); };
    // The game draws its fifth list after everything else. Only two things in it draw anything: the wall over the holes
    // of the arena at the end of level 3 ($56F60), all tiles, which has to stay last because the snakes it hides are
    // other objects; and the flames of level 4 ($56B8E), whose tip is a sprite, which go under the enemies and the
    // items instead, so that these can be seen.
    std::vector<uint32_t> last_list, flames;
    for (const ObjectSnap& o : s.objects)
        if (o.list == s.layout->list_heads.size() - 1)
            last_list.push_back(o.addr);
    const auto among = [](const std::vector<uint32_t>& objects, uint32_t obj) {
        return obj && std::find(objects.begin(), objects.end(), obj) != objects.end();
    };
    for (const BlitCmd& b : s.blits)
        if (among(last_list, b.obj) && !s.layout->tile_pc(b.pc) && !among(flames, b.obj))
            flames.push_back(b.obj);
    const int other_phase = other_ ? foreground_phase(*other_) : -1;
    // A big object made of tiles gains and loses rows at the top of the screen as it moves, and the game only draws
    // the rows that are on screen in each step. Moving this step's rows would leave the background showing where only
    // the other step has a row, so that row is taken from there.
    const auto edge_rows = [&](uint32_t obj) {
        if (!other_)
            return;
        for (uint32_t i = 0; i < other_->blits.size() && i < other_parts.size(); ++i) {
            const BlitCmd& t = other_->blits[i];
            const PairMotion::PartMove& m = other_parts[i];
            if (t.obj != obj || !m.alone || m.dy == 0 || !s.layout->tile_pc(t.pc))
                continue;
            // A row this step would have on screen is not missing: the object has another picture there (the legs of
            // the first boss).
            if (float(signed_line(*other_, t.dpt)) + (from_a ? -m.dy : m.dy) > float(-kGutterLines))
                continue;
            const bool wall = !t.p2 && m.dx == 0 && m.dy == float(mo.fg_dy) && !among(flames, obj) &&
                              on_foreground_grid(*other_, other_phase, t);
            Cmd c{true, false, uint8_t(int(wall ? Layer::Cover : layer_of(t, *s.layout)) << 4), 0, 0, false, false, 0,
                  i, -1, other_};
            const float g = from_a ? f - 1.0f : f + 1.0f;
            place(c, g * m.dx, g * m.dy);
            cmds_.push_back(c);
        }
    };
    const auto& beams = from_a ? mo.beams_a : mo.beams_b;
    const auto beam_of = [&](uint32_t obj) -> const ObjectSnap* {
        if (!obj || beams.find(obj) == beams.end())
            return nullptr;
        for (const ObjectSnap& o : s.objects)
            if (o.addr == obj && o.beam)
                return &o;
        return nullptr;
    };
    bodies_.clear();
    cover_below_.clear();
    std::vector<uint32_t> filled; // beams whose body has its command already
    // The body is one fill between the two ends, wherever they are now; its single writes are not replayed.
    const auto fill_body = [&](uint32_t obj, const ObjectSnap* beam, bool p2) {
        if (std::find(filled.begin(), filled.end(), obj) != filled.end())
            return;
        filled.push_back(obj);
        const PairMotion::BeamMove& m = beams.at(obj);
        const float x = snap(f * m.dx) * float(S);
        const float top = (float(kGutterLines + beam->top) + snap(f * m.top)) * float(S);
        const float bottom = (float(kGutterLines + beam->bottom) + snap(f * m.bottom)) * float(S);
        if (top >= bottom)
            return;
        const auto part = [](float v) { return int(std::lround((v - std::floor(v)) * 128.0f)); };
        int wx = part(x), wt = part(top), wb = part(bottom);
        const int fx = int(std::floor(x)) + wx / 128, ft = int(std::floor(top)) + wt / 128,
                  fb = int(std::floor(bottom)) + wb / 128;
        wx &= 127, wt &= 127, wb &= 127;
        Body body{{fx, fx + (wx > 0)}, {ft, ft + (wt > 0)}, {fb, fb + (wb > 0)}, beam->left, beam->body};
        const int wy = wt ? wt : wb;
        Cmd c{false,
              false,
              uint8_t(int(p2 ? Layer::Object2 : Layer::Object) << 4),
              0,
              0,
              wx > 0,
              wt > 0 || wb > 0,
              uint8_t(wx && wy ? (wx + wy + 1) / 2
                      : wx     ? wx
                               : wy),
              0,
              int(bodies_.size())};
        bodies_.push_back(body);
        cmds_.push_back(c);
        // A beam that leaves the ship during this step has no lower end yet: it is the one the next step draws,
        // taken back to where it is now on both axes.
        if (from_a && other_ && beam->beam == 1 && beam->length < 65 && m.bottom < 0)
            for (uint32_t i = 0; i < other_->blits.size(); ++i) {
                const BlitCmd& end = other_->blits[i];
                if (end.obj != obj || end.buffer != 0)
                    continue;
                const auto rec = std::find_if(other_->objects.begin(), other_->objects.end(),
                                              [&](const ObjectSnap& o) { return o.addr == obj; });
                if (rec == other_->objects.end() || rec->length < 65 || end.y <= rec->y - rec->length / 2)
                    continue;
                Cmd cap{true, false, c.layer, 0, 0, false, false, 0, i, -1, other_};
                place(cap, (f - 1.0f) * m.dx, (f - 1.0f) * m.bottom);
                cmds_.push_back(cap);
            }
    };
    // A player's beam whose body the game wrote in this step; the others (a beam just fired is only its upper end)
    // get their body after their ends, so that it grows out of the ship with the end.
    std::vector<uint32_t> written;
    for (const CpuWrite& w : s.writes)
        if (w.obj && w.buffer == 0 && std::find(written.begin(), written.end(), w.obj) == written.end())
            written.push_back(w.obj);
    // The sparks are drawn in the order of their table: the next record of it that is where the write is.
    int next_spark = 0;
    const auto spark_of = [&](const CpuWrite& w) {
        const uint32_t off = w.addr - s.draw_buf;
        for (int i = next_spark; i < kSparks; ++i) {
            const int x = s.sparks[size_t(i) * 4], y = s.sparks[size_t(i) * 4 + 1];
            if (x >= 0 && y >= 0 && off == uint32_t(y) * kLineBytes + uint32_t(x / 16 * 2) &&
                ((x & 15) > 12) == (w.pc >= s.layout->spark_split) &&
                ((0xE000u >> (x & 15)) & ~w.value) == 0) {
                next_spark = i + 1;
                return i;
            }
        }
        return -1;
    };
    // The enemies drawn turned take the place of the game's own picture of them: their sprite, or an eye's tiles.
    turned_.clear();
    const std::vector<EdgeBob>& turning = s.turned;
    const auto replaced = [&](const BlitCmd& b) {
        return b.obj && std::any_of(turning.begin(), turning.end(), [&](const EdgeBob& t) {
            return t.object == b.obj && !t.scenery &&
                   ((!t.turn_set && !t.plain) || (b.bpt >= t.sprite && b.bpt < t.sprite + t.sprite_bytes) ||
                    (b.apt >= t.sprite && b.apt < t.sprite + t.sprite_bytes));
        });
    };
    size_t bi = 0, wi = 0, ti = 0;
    const auto drift_of = [&](uint32_t object) {
        for (const ObjectSnap& o : s.objects)
            if (o.drift && o.addr == object)
                return o.drift;
        return 0;
    };
    uint32_t tiled = 0; // the object being replayed, once it has drawn a tile
    while (bi < s.blits.size() || wi < s.writes.size() || ti < turning.size()) {
        const uint32_t next = std::min(bi < s.blits.size() ? s.blits[bi].seq : ~0u,
                                       wi < s.writes.size() ? s.writes[wi].seq : ~0u);
        if (ti < turning.size() && turning[ti].seq <= next) {
            const EdgeBob& t = turning[ti++];
            if (std::find(owned_.begin(), owned_.end(), t.object) != owned_.end())
                continue;
            const Layer layer = t.scenery ? Layer::Tiles : t.p2 ? Layer::Object2 : Layer::Object;
            Cmd c{false, false, uint8_t(int(layer) << 4), 0, 0, false, false, 0, 0};
            if (t.scenery)
                place(c, 0.0f, f * float(mo.fg_dy));
            place_turned(c, turn_now(t, other_ ? *other_ : s, mo, f, from_a, kGutterLines * S));
            continue;
        }
        bool blit = wi >= s.writes.size() || (bi < s.blits.size() && s.blits[bi].seq < s.writes[wi].seq);
        if (blit && replaced(s.blits[bi])) {
            ++bi;
            continue;
        }
        float dx = 0, dy = 0;
        if (blit) {
            const BlitCmd& b = s.blits[bi];
            Layer layer = layer_of(b, *s.layout);
            switch (layer) {
                case Layer::Object:
                case Layer::Object2:
                    if (b.obj && std::find(owned_.begin(), owned_.end(), b.obj) != owned_.end()) {
                        ++bi;
                        continue;
                    }
                    if (auto it = mo.objects.find(b.obj); it != mo.objects.end()) {
                        dx = f * it->second[0];
                        dy = f * it->second[1];
                    } else if (in_wall(b)) { // an enemy that has just come out of a hole: the wall in front of it
                        dy = f * float(mo.fg_dy);
                    }
                    dy += float(drift_of(b.obj));
                    if (bi < parts.size() && parts[bi].set) { // the piece's own movement
                        dx = f * parts[bi].dx;
                        dy = f * parts[bi].dy;
                    }
                    if (const ObjectSnap* beam = beam_of(b.obj)) { // each end of a beam moves as that end
                        const PairMotion::BeamMove& m = beams.at(b.obj);
                        const bool lower = beam->beam == 2 ? b.y > (beam->top + beam->bottom) / 2 - 6
                                                           : beam->length >= 65 && b.y > beam->y - beam->length / 2;
                        dx = f * m.dx;
                        dy = f * (lower ? m.bottom : m.top);
                    }
                    if (!b.p2 && std::find(led_.begin(), led_.end(), b.obj) != led_.end()) {
                        shifted_ship |= px(dx + ship_dx) != px(dx) || px(dy + ship_dy) != px(dy);
                        dx += ship_dx;
                        dy += ship_dy;
                    }
                    if (!b.p2 && mo.fg_dy && dx == 0 && dy == f * float(mo.fg_dy) && in_wall(b) &&
                        !among(flames, b.obj)) // the body of a flame is made of tiles too, but it is no wall
                        layer = Layer::Cover;
                    break;
                case Layer::Far:
                    dy = far;
                    break;
                case Layer::Tiles:
                    dy = f * float(mo.fg_dy);
                    break;
                default:
                    break;
            }
            Cmd c{true, false, uint8_t(int(layer) << 4), 0, 0, false, false, 0, uint32_t(bi++)};
            place(c, dx, dy);
            if (layer == Layer::Far || layer == Layer::Tiles)
                weight_[int(layer)] = c.w;
            if (layer == Layer::Cover && b.below && b.data != ~0u)
                cover_below_.push_back({c.index, c.ox, c.oy});
            cmds_.push_back(c);
            if (const ObjectSnap* beam = b.buffer == 0 ? beam_of(b.obj) : nullptr;
                beam && beam->beam == 1 && std::find(written.begin(), written.end(), b.obj) == written.end() &&
                (bi == s.blits.size() || s.blits[bi].obj != b.obj))
                fill_body(b.obj, beam, b.p2);
            if (b.obj) {
                if (s.layout->tile_pc(b.pc))
                    tiled = b.obj;
                if (tiled == b.obj && (bi == s.blits.size() || s.blits[bi].obj != b.obj)) { // the object is complete
                    edge_rows(b.obj);
                    tiled = 0;
                }
            }
        } else {
            const CpuWrite& w = s.writes[wi];
            if (const ObjectSnap* beam = w.buffer == 0 ? beam_of(w.obj) : nullptr) {
                ++wi;
                fill_body(w.obj, beam, w.p2);
                continue;
            }
            if ((w.pc == s.layout->spark_lo || w.pc == s.layout->spark_split) && w.pc && w.buffer == 0) {
                if (const int spark = spark_of(w); spark >= 0) { // a whole spark, with its own movement
                    Cmd c{false, false, uint8_t(int(Layer::Object) << 4), 0, 0, false, false, 0, uint32_t(wi)};
                    c.spark = spark;
                    place(c, f * float(s.sparks[size_t(spark) * 4 + 2]), f * float(s.sparks[size_t(spark) * 4 + 3]));
                    cmds_.push_back(c);
                    do
                        ++wi;
                    while (wi < s.writes.size() && s.layout->spark_pc(s.writes[wi].pc) &&
                           s.writes[wi].pc != s.layout->spark_lo && s.writes[wi].pc != s.layout->spark_split);
                    continue;
                }
            }
            bool star = s.layout->star_pc(w.pc);
            if (star && w.buffer == 0) {
                uint32_t off = w.addr - s.draw_buf;
                // The table can already hold the next position: during a boss the game moves its stars after drawing
                // them, one or two lines on. Search a few lines below, the drawn line first.
                bool found = false;
                for (uint32_t ahead = 0; ahead <= 3 && !found; ++ahead)
                    for (uint32_t back : {0u, 0x28u, 0x50u}) {
                        auto it = star_at.find((off - back + ahead * kLineBytes) % (192 * kLineBytes));
                        if (it != star_at.end() && (s.stars[size_t(3 * it->second + 1)] & (w.value & ~w.old))) {
                            // From the line it was drawn on to where the star really is at this time. Without the
                            // sub-line part the star would fall back to its drawn line at every step.
                            if (mo.star_ok[size_t(it->second)])
                                dy = float(ahead) + star_frac(s, it->second) + f * mo.star_dy[size_t(it->second)];
                            found = true;
                            break;
                        }
                    }
            }
            Cmd c{false, star,          uint8_t(int(star ? Layer::Stars : Layer::Other) << 4), 0, 0, false, false,
                  0,     uint32_t(wi++)};
            place(c, 0.0f, dy);
            cmds_.push_back(c);
        }
    }
    stats.responsive_ship += shifted_ship;
    // What comes out of a hole in the other step is already on its way.
    if (from_a && other_ && mo.ok)
        for (const EdgeBob& t : other_->turned)
            if (t.born && !same_bob(t, s)) {
                Cmd c{false, false, uint8_t(int(Layer::Object) << 4), 0, 0, false, false, 0, 0};
                place_turned(c, turn_now(t, s, mo, f - 1.0f, false, kGutterLines * S));
            }

    // An enemy coming out of a hole in a wall, or going into one, draws after itself the tiles of the wall in front of
    // it (Layer::Cover). While in the hole its back reaches past them over the rock of the wall, where the game showed
    // it: its own sprite is kept out of the wall beyond that column (Wall).
    walls_.clear();
    for (const Cmd& c : cmds_) {
        if (!c.blit || c.layer >> 4 != int(Layer::Cover))
            continue;
        const Step& of = c.from ? *c.from : s;
        const BlitCmd& t = of.blits[c.index];
        const int64_t off =
            int64_t(t.dpt & of.chip_mask) - (int64_t(of.draw_buf) - int64_t(kGutterLines) * kLineBytes);
        if (!t.obj || off < 0 || among(last_list, t.obj))
            continue;
        const int line = int(off / kLineBytes), x = int(off % kRowBytes) * 8;
        constexpr int kFar = 1 << 24;
        const bool right = 2 * x + 16 * t.w > kWidth; // the wall on the right side of the screen
        walls_.push_back({t.obj, right ? (x + 16 * t.w) * S + c.ox : -kFar, right ? kFar : x * S + c.ox,
                          line * S + c.oy, (line + t.h + t.below) * S + c.oy, c.fx, c.fy});
    }
    if (!walls_.empty())
        for (Cmd& c : cmds_) {
            if (!c.blit || c.from || c.layer >> 4 != int(Layer::Object))
                continue;
            const BlitCmd& t = s.blits[c.index];
            if (t.obj && !s.layout->tile_pc(t.pc) &&
                std::any_of(walls_.begin(), walls_.end(), [&](const Wall& w) { return w.obj == t.obj; }))
                c.behind = t.obj;
        }
    for (Cmd& c : cmds_)
        if (c.turned >= 0 && std::any_of(walls_.begin(), walls_.end(), [&](const Wall& w) {
                return w.obj == turned_[size_t(c.turned)].bob->object;
            }))
            c.behind = turned_[size_t(c.turned)].bob->object;

    nests_.clear();
    for (const Nest& nest : s.nests) {
        const auto ball = mo.objects.find(nest.ball);
        Cmd at{};
        if (ball != mo.objects.end())
            place(at, f * ball->second[0], f * ball->second[1]);
        nests_.push_back({&nest, nest.x * S + at.ox, (kGutterLines + nest.y) * S + at.oy, at.fx, at.fy});
        for (Cmd& c : cmds_)
            if (c.turned >= 0 ? turned_[size_t(c.turned)].bob->object == nest.fly
                              : c.blit && !c.from && s.blits[c.index].obj == nest.fly)
                c.behind = nest.fly;
    }

    // Those tiles of wall hide only their own enemy. The game draws them after every object drawn before, so the wing
    // of a ship flying past the hole went under the wall; here the enemy and its wall are drawn before the rest, and
    // so are the flames.
    if (!walls_.empty() || !flames.empty()) {
        const auto owned = [&](const Cmd& c) {
            if (c.turned >= 0)
                return (c.behind != 0 && std::none_of(nests_.begin(), nests_.end(),
                                                      [&](const NestNow& n) { return n.nest->fly == c.behind; })) ||
                       among(flames, turned_[size_t(c.turned)].bob->object);
            if (!c.blit || (c.layer >> 4 != int(Layer::Object) && c.layer >> 4 != int(Layer::Cover)))
                return false;
            const BlitCmd& t = (c.from ? *c.from : s).blits[c.index];
            return t.obj && (among(flames, t.obj) || std::any_of(walls_.begin(), walls_.end(),
                                                                 [&](const Wall& w) { return w.obj == t.obj; }));
        };
        const auto first = std::find_if(cmds_.begin(), cmds_.end(),
                                        [](const Cmd& c) {
                                            return (c.blit || c.turned >= 0) && c.layer >> 4 >= int(Layer::Cover);
                                        });
        std::stable_partition(first, cmds_.end(), owned);
    }
}

bool Interpolator::behind_wall(uint32_t obj, int x, int y, int pass) const {
    for (const Wall& w : walls_)
        if (w.obj == obj) {
            const int dx = pass && w.fx, dy = pass && w.fy;
            if (x >= w.x0 + dx && x < w.x1 + dx && y >= w.y0 + dy && y < w.y1 + dy)
                return true;
        }
    for (const NestNow& n : nests_)
        if (n.nest->fly == obj) {
            const int S = opt.scale, px = x - n.x - (pass && n.fx), py = y - n.y - (pass && n.fy);
            const int column = px >= 0 ? px / S : -1, row = py >= 0 ? py / S : -1;
            if (n.nest->right ? column >= n.nest->mouth : column < n.nest->mouth)
                return column < 0 || column > 31 || row < 0 || row >= int(n.nest->rows.size()) ||
                       !(n.nest->rows[size_t(row)] & 0x80000000u >> column);
        }
    return false;
}

void Interpolator::base(const Step& s) {
    const int S = opt.scale;
    const uint64_t key =
        (uint64_t(s.index) << 32) ^ (uint64_t(s.swap_frame) << 8) ^ uint64_t(S) ^ (uint64_t(s.draw_buf) << 40);
    if (key == base_key_ && base_.size() == size_t(w_) * size_t(h_))
        return;
    base_key_ = key;
    base_.resize(size_t(w_) * size_t(h_));
    std::vector<uint8_t> line(kWidth);
    for (int ay = 0; ay < kGutterLines + kLines; ++ay) {
        const uint8_t* src = &s.image[size_t(ay) * kLineBytes];
        for (int ax = 0; ax < kWidth; ++ax) {
            uint8_t v = 0;
            for (int p = 0; p < kPlanes; ++p)
                v |= uint8_t(((src[p * kRowBytes + ax / 8] >> (7 - ax % 8)) & 1) << p);
            line[size_t(ax)] = v;
        }
        uint8_t* dst = &base_[size_t(ay * S) * size_t(w_)];
        for (int ax = 0; ax < kWidth; ++ax)
            std::memset(dst + ax * S, line[size_t(ax)], size_t(S));
        for (int sy = 1; sy < S; ++sy)
            std::memcpy(dst + size_t(sy) * size_t(w_), dst, size_t(w_));
    }
}

void Interpolator::band_replay(const Step& s, int y0, int y1, uint8_t* cv, uint8_t* wp, uint8_t* snap, int pass) {
    const size_t first = size_t(y0) * size_t(w_), count = size_t(y1 - y0) * size_t(w_);
    auto scenery = [](const Cmd& c) {
        return (c.blit || c.turned >= 0) && (c.layer >> 4 == int(Layer::Far) || c.layer >> 4 == int(Layer::Tiles));
    };
    auto draw_blit = [&](const Cmd& c) {
        const int ox = c.ox + (pass && c.fx ? 1 : 0), oy = c.oy + (pass && c.fy ? 1 : 0);
        const Step& from = c.from ? *c.from : s;
        replay_blit(from, from.blits[c.index], ox, oy, ox || oy, c.layer, y0, y1, cv, wp, c.w, c.behind, pass);
    };
    const bool extend = opt.wide > 0 && opt.extension != SceneryExtension::Off;
    if (extend) {
        // An interpolated blit can uncover pixels at the original bounds.
        // Start from an empty background so those pixels cannot expose a sprite from the finished frame.
        std::fill_n(cv + first, count, uint8_t(0));
        for (const Cmd& c : cmds_)
            if (!scenery(c))
                continue;
            else if (c.turned >= 0)
                draw_turned(c, pass, y0, y1, cv, wp);
            else
                draw_blit(c);
        snapshot(y0, y1, cv, snap);
    }

    // The centre starts from the finished picture, including lines the moved playfield does not cover.
    std::memcpy(cv + first, base_.data() + first, count);
    bool snapped = (opt.wide <= 0 && !opt.bottom) || extend;
    for (const Cmd& c : cmds_) {
        if (!snapped && !scenery(c)) {
            snapshot(y0, y1, cv, snap); // the background before the first star or object
            snapped = true;
        }
        if (c.body >= 0)
            draw_body(c, pass, y0, y1, cv, wp);
        else if (c.spark >= 0)
            draw_spark(s, c, pass, y0, y1, cv, wp);
        else if (c.turned >= 0)
            draw_turned(c, pass, y0, y1, cv, wp);
        else if (c.blit)
            draw_blit(c);
        else {
            const int ox = c.ox + (pass && c.fx ? 1 : 0), oy = c.oy + (pass && c.fy ? 1 : 0);
            replay_write(s, s.writes[c.index], ox, oy, ox || oy, c.star, c.layer, y0, y1, cv, wp, c.w);
        }
    }
    if (!snapped)
        snapshot(y0, y1, cv, snap);
}

int Interpolator::blend_weight(int tag_a, int tag_b) const {
    if (tag_a == int(Layer::Tiles) || tag_b == int(Layer::Tiles))
        return weight_[int(Layer::Tiles)];
    if (tag_a == int(Layer::Far) || tag_b == int(Layer::Far))
        return weight_[int(Layer::Far)];
    return 0; // the sides of the surround only show the scenery
}

void Interpolator::band_finish(int y0, int y1, const uint32_t* pal, uint32_t* out, size_t stride) {
    const int top = kGutterLines * opt.scale;
    for (int Y = y0; Y < y1; ++Y) {
        const uint8_t* src = &canvas_[size_t(Y) * size_t(w_)];
        uint32_t* dst = out + size_t(Y - top) * stride;
        if (!two_passes_) {
            for (int X = 0; X < w_; ++X)
                dst[X] = src[X] & kToned ? tones_[size_t(Y) * size_t(w_) + size_t(X)] : pal[src[X]];
            continue;
        }
        const uint8_t* src2 = &canvas2_[size_t(Y) * size_t(w_)];
        const uint8_t* wa = &weights_[size_t(Y) * size_t(w_)];
        const uint8_t* wb = &weights2_[size_t(Y) * size_t(w_)];
        for (int X = 0; X < w_; ++X) {
            int a = src[X], b = src2[X];
            if (a == b && !(a & kToned)) {
                dst[X] = pal[a];
                continue;
            }
            const uint32_t from = a & kToned ? tones_[size_t(Y) * size_t(w_) + size_t(X)] : pal[a];
            const uint32_t to = b & kToned ? tones2_[size_t(Y) * size_t(w_) + size_t(X)] : pal[b];
            a &= ~kToned;
            b &= ~kToned;
            // The owner of the higher layer says how far the motion is; the scenery layers all move together.
            const int ta = a >> 4, tb = b >> 4;
            const int w = std::max(ta, tb) < int(Layer::Stars) ? blend_weight(ta, tb) : tb > ta ? wb[X] : wa[X];
            dst[X] = w ? lerp_pixel(from, to, w) : from;
        }
    }
    if (opt.wide > 0)
        sides(pal, out, stride, y0, y1);
}

int Interpolator::side_source_width() const {
    switch (opt.extension) {
        case SceneryExtension::Repeat:
            return 1;
        case SceneryExtension::Mirror:
            return std::min(opt.wide, kWidth) * opt.scale;
        default:
            return 16 * opt.scale;
    }
}
void Interpolator::snapshot(int y0, int y1, const uint8_t* cv, uint8_t* snap) {
    const auto copy = [](const uint8_t* from, size_t count, uint8_t* to) { // in its 16 colours
        for (size_t i = 0; i < count; ++i)
            to[i] = uint8_t(from[i] & ~kToned);
    };
    if (opt.bottom && cv == canvas_.data())
        copy(cv + size_t(y0) * size_t(w_), size_t(y1 - y0) * size_t(w_), scenery_.data() + size_t(y0) * size_t(w_));
    if (opt.wide <= 0)
        return;
    const size_t SW = size_t(side_source_width());
    for (int Y = y0; Y < y1; ++Y) {
        const size_t row = size_t(Y) * size_t(w_);
        for (int side = 0; side < 2; ++side) {
            const size_t from = row + (side ? size_t(w_) - SW : 0), to = (size_t(Y) * 2 + size_t(side)) * SW;
            copy(&cv[from], SW, &snap[to]);
        }
    }
}

void Interpolator::place_side_stars(const Step& s, const PairMotion& mo, float f) {
    const int S = opt.scale;
    // Each star's colour, from the writes that plotted it this step (star_planes of the plotting routine).
    std::unordered_map<uint32_t, uint8_t> colour_at;
    for (const CpuWrite& w : s.writes) {
        if (!s.layout->star_pc(w.pc) || w.buffer != 0)
            continue;
        const uint32_t off = w.addr - s.draw_buf;
        colour_at[off - off % kLineBytes / kRowBytes * kRowBytes] = s.layout->star_planes(w.pc);
    }
    // As many stars per side as the playfield has per 320 pixels, each a copy of one playfield star: same line
    // and speed, x spread over the side by a fixed permutation.
    const int n = std::clamp((kStars * opt.wide + kWidth / 2) / kWidth, 1, kStars);
    for (int side = 0; side < 2; ++side) {
        side_stars_[side].clear();
        for (int k = 0; k < n; ++k) {
            const int j = (k * 29 + side * 17) % kStars;
            const uint16_t mask = s.stars[size_t(3 * j + 1)], off = s.stars[size_t(3 * j)];
            if (!mask)
                continue;
            int bit = 15;
            while (bit > 0 && !(mask & (1u << bit)))
                --bit;
            const int x = int(off % kRowBytes) * 8 + (15 - bit), line = int(off / kLineBytes);
            float dy = mo.ok && mo.star_ok[size_t(j)] ? star_frac(s, j) + f * mo.star_dy[size_t(j)] : 0.0f;
            if (opt.grid)
                dy = std::floor(dy + 0.5f);
            const auto c = colour_at.find(off);
            const int xs = (x * 7 + k * 53 + side * 31) % opt.wide;
            side_stars_[side].push_back({xs * S, (line + kGutterLines) * S + int(std::lround(dy * float(S))),
                                         uint8_t(c != colour_at.end() ? c->second : 4 + j * 4 / kStars)});
        }
    }
}
void Interpolator::sides(const uint32_t* pal, uint32_t* out, size_t stride, int y0, int y1) {
    const int S = opt.scale, SW = side_source_width(), WS = opt.wide * S;
    const int top = kGutterLines * S, bottom = (kGutterLines + kPlayfieldLines) * S;
    for (int Y = y0; Y < y1; ++Y) {
        uint32_t* dst = out + size_t(Y - top) * stride;
        if (Y >= bottom) { // the panel: black sides, the panel stays centred
            std::fill(dst - WS, dst, 0xFF000000u);
            std::fill(dst + w_, dst + w_ + WS, 0xFF000000u);
            continue;
        }
        for (int side = 0; side < 2; ++side) {
            const size_t at_snap = (size_t(Y) * 2 + size_t(side)) * size_t(SW);
            const uint8_t* si = &snap_idx_[at_snap];
            const uint8_t* si2 = two_passes_ ? &snap_idx2_[at_snap] : nullptr;
            auto at = [&](int i) -> uint32_t& { return side ? dst[w_ + i] : dst[-1 - i]; };
            auto colour = [&](int c) {
                if (!si2 || si[c] == si2[c])
                    return pal[si[c]];
                const int w = blend_weight(si[c] >> 4, si2[c] >> 4);
                return w ? lerp_pixel(pal[si[c]], pal[si2[c]], w) : pal[si[c]];
            };
            if (opt.extension != SceneryExtension::Off) {
                for (int i = 0; i < WS; ++i) {
                    const int distance = std::min(i, SW - 1);
                    const int c = opt.extension == SceneryExtension::Repeat ? 0 : (side ? SW - 1 - distance : distance);
                    at(i) = colour(c);
                }
                continue;
            }
            // Column of the edge strip for distance i from the edge: mirrored back and forth.
            auto col = [&](int i) {
                const int p = i % (2 * SW), c = p < SW ? p : 2 * SW - 1 - p;
                return side ? SW - 1 - c : c;
            };
            for (int i = 0; i < WS; ++i)
                at(i) = darken(colour(col(i)), i, WS);
            for (const SideStar& st : side_stars_[side]) {
                if (Y < st.y || Y >= st.y + S)
                    continue;
                for (int i = st.x; i < st.x + S && i < WS; ++i)
                    if (!(si[col(i)] & 15))
                        at(i) = darken(pal[int(Layer::Stars) << 4 | st.colour], i, WS);
            }
        }
    }
}

const Interpolator::BelowAt* Interpolator::below_find(int64_t index) const {
    for (const BelowAt& known : below_at_)
        if (known.index == index)
            return &known;
    return nullptr;
}

void Interpolator::below_note(int64_t index, double tiles, double far) {
    if (below_find(index))
        return;
    below_at_[below_next_] = {index, tiles, far};
    below_next_ = (below_next_ + 1) % below_at_.size();
}

void Interpolator::below_link(uint64_t from, uint64_t to, const PairMotion& mo) {
    if (const BelowAt* known = below_find(int64_t(from)); known && mo.ok)
        below_note(int64_t(to), known->tiles + mo.fg_dy, known->far + mo.far_step);
}

// The lines of the status panel: the scenery that has scrolled off the playfield, darkened if asked so the panel stays
// readable, and the sprites that reach there, over the parts of the panel that are empty (and over its sides). It also
// completes the last lines of the playfield, which scenery moved up between two steps does not reach.
void Interpolator::draw_below(const Step& a, const Step& b, const PairMotion& mo, float t, const Step& s, float f,
                              bool from_a, const uint32_t* palette, uint32_t* out, size_t stride) {
    constexpr int kKept = 40; // lines above the playfield's end that are remembered
    constexpr int kPanel = kLines - kPlayfieldLines;
    // Scenery that has gone down past the panel stays remembered this far: pulled back, the scroll brings it up again.
    constexpr int kBack = 512;
    const int S = opt.scale, G = kGutterLines * S, slots = (kKept + kPanel + kBack) * S;
    auto reset = [&](History& h) {
        h.pixels.assign(size_t(slots) * size_t(w_), 0xFF);
        h.rows.assign(size_t(slots), INT64_MIN);
    };
    if (tiles_below_.pixels.size() != size_t(slots) * size_t(w_)) {
        reset(tiles_below_);
        reset(far_below_);
        below_a_ = below_b_ = -1;
        below_at_ = {};
    }
    // The same first step with its second one only now known counts as a new pair.
    if (int64_t(a.index) != below_a_ || (mo.ok && int64_t(b.index) != below_b_)) {
        if (const BelowAt* known = below_find(int64_t(a.index))) {
            tiles_at_ = known->tiles;
            far_at_ = known->far;
        } else { // another scene
            reset(tiles_below_);
            reset(far_below_);
            below_at_ = {};
            tiles_at_ = far_at_ = 0;
        }
        below_a_ = int64_t(a.index);
        below_b_ = int64_t(b.index);
        tiles_step_ = mo.ok ? mo.fg_dy : 0;
        far_rows_ = mo.ok ? mo.far_step : 0;
        below_note(below_a_, tiles_at_, far_at_);
        if (mo.ok)
            below_note(below_b_, tiles_at_ + tiles_step_, far_at_ + far_rows_);
    }
    // Where each layer is, exactly as build() places it on the playfield: whole canvas pixels from the step that is
    // drawn, and the weight of the second pass, one pixel further down.
    struct Shift {
        int64_t at;
        int w;
    };
    const auto shift_of = [&](double own, float moved) {
        const float r = (opt.grid ? std::floor(moved + 0.5f) : moved) * float(S), whole = std::floor(r);
        Shift sh{std::llround(own * S) + int64_t(whole), int(std::lround((r - whole) * 128.0f))};
        if (sh.w >= 128) {
            ++sh.at;
            sh.w = 0;
        }
        return sh;
    };
    const Shift tiles = shift_of(tiles_at_ + (from_a ? 0.0 : tiles_step_), mo.ok ? f * float(mo.fg_dy) : 0.0f);
    const Shift far =
        shift_of(far_at_ + (from_a ? 0 : far_rows_),
                 mo.ok ? mo.far_from + (mo.far_to - mo.far_from) * t - (from_a ? 0.0f : float(mo.far_step)) : 0.0f);
    auto slot = [&](int64_t row) { return size_t((row % slots + slots) % slots); };
    // Not the last two lines: scenery drawn between two steps can leave them uncovered.
    for (int y = (kPlayfieldLines - kKept) * S; y < (kPlayfieldLines - 2) * S; ++y) {
        const uint8_t* src = &scenery_[size_t(G + y) * size_t(w_)];
        const int64_t tr = y - tiles.at, fr = y - far.at;
        const size_t ts = slot(tr), fs = slot(fr);
        uint8_t* td = &tiles_below_.pixels[ts * size_t(w_)];
        uint8_t* fd = &far_below_.pixels[fs * size_t(w_)];
        if (tiles_below_.rows[ts] != tr) {
            tiles_below_.rows[ts] = tr;
            std::memset(td, 0xFF, size_t(w_));
        }
        if (far_below_.rows[fs] != fr) {
            far_below_.rows[fs] = fr;
            std::memset(fd, 0xFF, size_t(w_));
        }
        const uint8_t* drawn = &canvas_[size_t(G + y) * size_t(w_)];
        for (int x = 0; x < w_; ++x) {
            const int layer = src[x] >> 4;
            if ((drawn[x] >> 4) == int(Layer::Cover)) // the wall in front of an enemy is scenery too
                td[x] = drawn[x];
            else if (layer == int(Layer::Tiles))
                td[x] = src[x];
            else if (layer == int(Layer::Far)) { // what the tiles cover keeps what was seen there before
                td[x] = 0xFF;
                fd[x] = src[x];
            }
        }
    }
    // The rest of a tile of the wall in front of an enemy, which the game cut at the end of the playfield: behind the
    // panel it hides the enemy as the wall above does.
    for (const CoverBelow& cb : cover_below_) {
        const BlitCmd& t = s.blits[cb.blit];
        const int x0 = t.x - t.ash();
        const uint8_t plane = uint8_t(1 << t.plane);
        for (int r = 0; r < t.below; ++r)
            for (int i = 0; i < t.w; ++i) {
                const size_t k = size_t(t.data) + 3 * (size_t(t.h + r) * t.w + size_t(i));
                const uint16_t mask = s.words[k], ink = s.words[k + 1];
                for (int bit = 0; bit < 16; ++bit) {
                    if (!(mask & (0x8000 >> bit)))
                        continue;
                    const int X0 = (x0 + 16 * i + bit) * S + cb.ox, Y0 = (t.y + t.h + r) * S + cb.oy;
                    for (int Y = Y0; Y < Y0 + S; ++Y) {
                        const int64_t tr = Y - tiles.at;
                        const size_t ts = slot(tr);
                        uint8_t* row = &tiles_below_.pixels[ts * size_t(w_)];
                        if (tiles_below_.rows[ts] != tr) {
                            tiles_below_.rows[ts] = tr;
                            std::memset(row, 0xFF, size_t(w_));
                        }
                        for (int X = std::max(X0, 0); X < std::min(X0 + S, w_); ++X) {
                            uint8_t v = row[X];
                            if ((v >> 4) != int(Layer::Cover))
                                v = uint8_t(int(Layer::Cover) << 4);
                            row[X] = ink & (0x8000 >> bit) ? uint8_t(v | plane) : uint8_t(v & ~plane);
                        }
                    }
                }
            }
    }

    // The remembered scenery at a canvas row, blended between the two passes like the playfield's own.
    const auto seen = [&](int y, int c, int pass) -> uint8_t {
        const int64_t tr = y - tiles.at - (pass && tiles.w ? 1 : 0), fr = y - far.at - (pass && far.w ? 1 : 0);
        const size_t ts = slot(tr), fs = slot(fr);
        uint8_t v = tiles_below_.rows[ts] == tr ? tiles_below_.pixels[ts * size_t(w_) + size_t(c)] : 0xFF;
        if (v == 0xFF && far_below_.rows[fs] == fr)
            v = far_below_.pixels[fs * size_t(w_) + size_t(c)];
        return v;
    };
    const auto scenery_at = [&](int y, int c, uint32_t& colour) {
        uint8_t v0 = seen(y, c, 0), v1 = seen(y, c, 1);
        if (v0 == 0xFF)
            v0 = v1;
        if (v1 == 0xFF)
            v1 = v0;
        if (v0 == 0xFF)
            return false;
        const auto near_layer = [](uint8_t v) {
            return (v >> 4) == int(Layer::Tiles) || (v >> 4) == int(Layer::Cover);
        };
        const bool near = near_layer(v0) || near_layer(v1);
        const int w = near ? tiles.w : far.w;
        colour = v0 == v1 || !w ? palette[v0] : lerp_pixel(palette[v0], palette[v1], w);
        return true;
    };

    const bool extend = opt.wide > 0 && opt.extension != SceneryExtension::Off;
    const int border = extend ? opt.wide * S : 0;
    auto column = [&](int x) { // the playfield column a column of the sides shows
        if (x >= 0 && x < w_)
            return x;
        const int distance = std::min(x < 0 ? -1 - x : x - w_, w_ - 1);
        return opt.extension == SceneryExtension::Repeat ? (x < 0 ? 0 : w_ - 1) : x < 0 ? distance : w_ - 1 - distance;
    };
    for (int y = (kPlayfieldLines - 8) * S; mo.ok && y < kPlayfieldLines * S; ++y) {
        uint32_t* dst = out + size_t(y) * stride;
        for (int x = -border; x < w_ + border; ++x) {
            const int c = column(x);
            const size_t at = size_t(G + y) * size_t(w_) + size_t(c);
            const int drawn = scenery_[at] >> 4;
            if (drawn == int(Layer::Far) || drawn == int(Layer::Tiles))
                continue;
            if (c == x && (canvas_[at] != base_[at] || (two_passes_ && ((canvas2_[at] & ~kToned) >> 4) >= int(Layer::Stars))))
                continue; // a star or an object is there
            uint32_t colour;
            if (scenery_at(y, c, colour))
                dst[x] = colour;
        }
    }

    // The empty parts of the panel: its colour 0, as far as it is joined to the top or the sides.
    std::array<uint8_t, size_t(kWidth) * kPanel> open{};
    std::array<int, size_t(kWidth) * kPanel> queue;
    int head = 0, tail = 0;
    auto empty = [&](int x, int y) { // colour 0, or one of the blacks of the panel's own palette (its striped ends)
        if ((out[size_t((kPlayfieldLines + y) * S) * stride + size_t(x * S)] & 0xFFFFFF) == 0)
            return true;
        const uint8_t* row = &s.image[size_t(kGutterLines + kPlayfieldLines + y) * kLineBytes];
        for (int p = 0; p < kPlanes; ++p)
            if (row[p * kRowBytes + x / 8] & (0x80 >> (x & 7)))
                return false;
        return true;
    };
    auto visit = [&](int x, int y) {
        if (x < 0 || x >= kWidth || y < 0 || y >= kPanel || open[size_t(y * kWidth + x)] || !empty(x, y))
            return;
        open[size_t(y * kWidth + x)] = 1;
        queue[size_t(tail++)] = y * kWidth + x;
    };
    for (int x = 0; x < kWidth; ++x)
        visit(x, 0);
    for (int y = 0; y < kPanel; ++y) {
        visit(0, y);
        visit(kWidth - 1, y);
    }
    while (head < tail) {
        const int p = queue[size_t(head++)], x = p % kWidth, y = p / kWidth;
        visit(x - 1, y);
        visit(x + 1, y);
        visit(x, y - 1);
        visit(x, y + 1);
    }

    auto shade = [&](uint32_t c) {
        if (!opt.shade)
            return c;
        return 0xFF000000u | ((c & 255) * 5 / 8) | (((c >> 8) & 255) * 5 / 8) << 8 | (((c >> 16) & 255) * 5 / 8) << 16;
    };
    for (int y = kPlayfieldLines * S; y < kLines * S; ++y) {
        uint32_t* dst = out + size_t(y) * stride;
        for (int x = -border; x < w_ + border; ++x) {
            if (x >= 0 && x < w_ && !open[size_t((y / S - kPlayfieldLines) * kWidth + x / S)])
                continue;
            uint32_t colour = 0xFF000000u;
            dst[x] = scenery_at(y, column(x), colour) ? shade(colour) : colour;
        }
    }

    const auto plot = [&](const EdgeBob& bob, int x, int y, uint32_t colour) {
        if (behind_wall(bob.object, x, G + y, 0)) // inside the wall of its hole
            return;
        if (y < kPlayfieldLines * S) {
            if (x >= 0 && x < w_ && (canvas_[size_t(G + y) * size_t(w_) + size_t(x)] & ~kToned) >> 4 < int(Layer::Stars))
                out[size_t(y) * stride + x] = colour;
        } else if ((x < 0 || x >= w_ || open[size_t((y / S - kPlayfieldLines) * kWidth + x / S)]) &&
                   (seen(y, column(x), 0) >> 4) != int(Layer::Cover)) // behind the wall of its hole
            out[size_t(y) * stride + x] = colour;
    };
    for (const auto& bob : s.edge_bobs) {
        if (bob.retired_at_side)
            continue;
        const auto [x_pos, y_pos] = bob_place(bob, from_a ? b : a, mo, f, from_a);
        const int left = int(std::lround(x_pos * S)), top = int(std::lround(y_pos * S));
        // The game cut the sprite at the end of the playfield. Drawn higher than in its step, its picture there stops
        // short of that line: the rows between come from the sprite itself, where nothing else is drawn. One the game
        // no longer draws is drawn whole.
        const int gap = bob.leaving_bottom ? kPlayfieldLines * S : std::max(0, int(std::lround((bob.y - y_pos) * S)));
        if (bob.turns) {
            const Turned now = turn_now(bob, from_a ? b : a, mo, f, from_a, 0);
            for (int y = std::max(top, kPlayfieldLines * S - gap); y < std::min(top + bob.height * S, kLines * S); ++y)
                for (int x = std::max(left, -border); x < std::min(left + bob.width * S, w_ + border); ++x)
                    if (uint32_t colour = out[ptrdiff_t(size_t(y) * stride) + x];
                        now.draw(x, y, S, opt.grid, palette + 16 * int(bob.p2 ? Layer::Object2 : Layer::Object), colour) != kNoInk)
                        plot(bob, x, y, colour);
            continue;
        }
        for (int sy = 0; sy < bob.height; ++sy) {
            const int y0 = std::max(top + sy * S, kPlayfieldLines * S - gap),
                      y1 = std::min(top + (sy + 1) * S, kLines * S);
            for (int y = y0; y < y1; ++y)
                for (int sx = 0; sx < bob.width; ++sx) {
                    const int ink = bob.pixels[size_t(sy) * bob.width + sx];
                    if (ink >= 16)
                        continue;
                    const uint32_t colour = palette[16 * int(bob.p2 ? Layer::Object2 : Layer::Object) + ink];
                    for (int x = std::max(left + sx * S, -border); x < std::min(left + (sx + 1) * S, w_ + border); ++x)
                        plot(bob, x, y, colour);
                }
        }
    }
}

// The same sprite in the other step, by the object's position: its frames do not share a hotspot.
const EdgeBob* Interpolator::same_bob(const EdgeBob& bob, const Step& adjacent) {
    const EdgeBob* other = nullptr;
    double best = 1e9;
    const auto search = [&](const std::vector<EdgeBob>& bobs) {
        for (const EdgeBob& candidate : bobs) {
            const double dx = std::abs(candidate.ax - bob.ax), dy = std::abs(candidate.ay - bob.ay);
            if (candidate.object == bob.object && candidate.update == bob.update && dx <= 24 && dy <= 24 &&
                dx + dy < best) {
                best = dx + dy;
                other = &candidate;
            }
        }
    };
    if (bob.turns)
        search(adjacent.turned); // all of them, wherever they are
    if (!other)
        search(adjacent.edge_bobs);
    return other;
}

std::array<double, 2> Interpolator::bob_place(const EdgeBob& bob, const Step& adjacent, const PairMotion& motion,
                                              float fraction, bool from_a) const {
    double x = bob.x, y = bob.y;
    if (!bob.p2 && std::find(led_.begin(), led_.end(), bob.object) != led_.end()) {
        x += led_dx_;
        y += led_dy_;
    }
    if (motion.ok) {
        if (const EdgeBob* other = same_bob(bob, adjacent)) {
            const float f = from_a ? fraction : -fraction;
            x += f * (other->ax - bob.ax);
            y += f * (other->ay - bob.ay);
        } else if (bob.continuation || bob.dx || bob.dy) {
            x += fraction * bob.dx;
            y += fraction * bob.dy;
        } else if (const auto it = motion.objects.find(bob.object); it != motion.objects.end()) {
            x += fraction * it->second[0];
            y += fraction * it->second[1];
        }
    }
    if (opt.grid) {
        x = std::floor(x + 0.5);
        y = std::floor(y + 0.5);
    }
    return {x, y};
}

void Interpolator::find_owned(const Step& step, const Step& adjacent, const PairMotion& motion, float fraction,
                              bool from_a) {
    owned_.clear();
    if (opt.wide <= 0 || opt.extension == SceneryExtension::Off || step.layout != &kDiskLayout)
        return;
    for (const auto& bob : step.edge_bobs) {
        if (bob.retired_at_side || bob.continuation || bob.masked || !bob.walled.empty())
            continue;
        const int left = int(std::lround(bob_place(bob, adjacent, motion, fraction, from_a)[0] * opt.scale));
        // The game frees a shot near the edge while it is still inside, and the next step goes on with it: its last
        // picture has no partner there and would stand still, so it is drawn as it moves towards that copy.
        const bool leaving = from_a && motion.ok &&
                             std::any_of(adjacent.edge_bobs.begin(), adjacent.edge_bobs.end(), [&](const EdgeBob& b) {
                                 return b.object == bob.object && b.update == bob.update && b.continuation &&
                                        std::abs(b.ax - bob.ax) <= 24 && std::abs(b.ay - bob.ay) <= 24;
                             });
        if (!leaving && !bob.cut && left >= 0 && left + bob.width * opt.scale <= w_)
            continue;
        const bool plain = std::any_of(step.objects.begin(), step.objects.end(), [&](const ObjectSnap& o) {
            return o.addr == bob.object && (o.list == 2 || o.list == 3) && o.sprite;
        });
        // One sprite (the game sometimes draws the same one twice), not an object made of several.
        const bool alone = std::all_of(step.edge_bobs.begin(), step.edge_bobs.end(), [&](const EdgeBob& b) {
            return b.object != bob.object || b.continuation ||
                   (b.x == bob.x && b.y == bob.y && b.width == bob.width && b.height == bob.height);
        });
        if (plain && alone)
            owned_.push_back(bob.object);
    }
}

void Interpolator::draw_edge_bobs(const Step& step, const Step& adjacent, const PairMotion& motion, float fraction,
                                  bool from_a, const uint32_t* palette, uint32_t* out, size_t stride) {
    if (opt.wide <= 0 || opt.extension == SceneryExtension::Off)
        return;
    const int scale = opt.scale, border = opt.wide * scale;
    for (const auto& bob : step.edge_bobs) {
        const auto [x_pos, y_pos] = bob_place(bob, adjacent, motion, fraction, from_a);
        const bool whole =
            !bob.retired_at_side &&
            (bob.cut || (!bob.continuation && std::find(owned_.begin(), owned_.end(), bob.object) != owned_.end()));
        const int left = int(std::lround(x_pos * scale)), top = int(std::lround(y_pos * scale));
        if (!bob.retired_at_side && !whole && left >= 0 && left + bob.width * scale <= w_)
            continue;
        bool drawn = false;
        if (bob.turns) {
            const Turned now = turn_now(bob, adjacent, motion, fraction, from_a, 0);
            for (int y = std::max(0, top); y < std::min(top + bob.height * scale, kPlayfieldLines * scale); ++y) {
                const uint8_t wall = bob.walled.empty() ? 0 : bob.walled[size_t((y - top) / scale)];
                const int inner_left = wall & 1 ? 16 * scale : -border,
                          inner_right = wall & 2 ? w_ - 16 * scale : w_ + border;
                for (int x = std::max(left, inner_left); x < std::min(left + bob.width * scale, inner_right); ++x) {
                    if (!whole && x >= 0 && x < w_)
                        continue;
                    drawn |= now.draw(x, y, scale, opt.grid, palette + 16 * int(bob.p2 ? Layer::Object2 : Layer::Object),
                                      out[ptrdiff_t(size_t(y) * stride) + x]) != kNoInk;
                }
            }
        }
        for (int sy = 0; !bob.turns && sy < bob.height; ++sy) {
            const int y = top + sy * scale;
            // Where it is in a wall nothing of it is drawn from the inner edge of the wall's tiles outwards.
            const uint8_t wall = bob.walled.empty() ? 0 : bob.walled[size_t(sy)];
            const int inner_left = wall & 1 ? 16 * scale : -border,
                      inner_right = wall & 2 ? w_ - 16 * scale : w_ + border;
            for (int sx = 0; sx < bob.width; ++sx) {
                const int x = left + sx * scale, ink = bob.pixels[size_t(sy) * bob.width + sx];
                if (ink >= 16)
                    continue;
                const uint32_t colour = palette[16 * int(bob.p2 ? Layer::Object2 : Layer::Object) + ink];
                if (whole) {
                    const int x0 = std::max(x, inner_left), x1 = std::min(x + scale, inner_right);
                    for (int row = std::max(0, y); x0 < x1 && row < std::min(y + scale, kPlayfieldLines * scale);
                         ++row) {
                        std::fill_n(out + size_t(row) * stride + x0, x1 - x0, colour);
                        drawn = true;
                    }
                    continue;
                }
                for (int side : {0, 1}) {
                    const int x0 = std::max(x, side ? w_ : inner_left);
                    // This shot was already removed by the game. Fill the
                    // few missing pixels between its retirement and the seam.
                    const int x1 = std::min(x + scale, side ? inner_right : bob.retired_at_side ? w_ : 0);
                    if (x1 <= x0)
                        continue;
                    for (int row = std::max(0, y); row < std::min(y + scale, kPlayfieldLines * scale); ++row) {
                        std::fill_n(out + size_t(row) * stride + x0, x1 - x0, colour);
                        drawn = true;
                    }
                }
            }
        }
        stats.edge_bobs += drawn;
        const bool wholly_outside = left + bob.width * scale <= 0 || left >= w_;
        stats.outside_bobs += drawn && wholly_outside;
        stats.continued_bobs += drawn && bob.continuation != 0;
        stats.outside_shots += drawn && bob.projectile && wholly_outside;
        stats.continued_shots += drawn && bob.projectile && bob.retired_at_side;
    }
}
void Interpolator::render(const Step& a, const Step& b, const PairMotion& mo, float t, uint32_t* out, size_t stride,
                          ShipInput ship) {
    const int S = opt.scale;
    const bool from_a = t < 0.5f || !mo.ok;
    const Step& s = from_a ? a : b;
    w_ = kWidth * S;
    h_ = (kGutterLines + kLines) * S;
    canvas_.resize(size_t(w_) * size_t(h_));
    if (opt.bottom)
        scenery_.resize(canvas_.size());
    if (expand_scale_ != S) { // an 8-bit mask as bytes of 0xFF, each of its bits S wide
        expand_.assign(256 * size_t(8 * S), 0);
        for (int v = 0; v < 256; ++v)
            for (int k = 0; k < 8; ++k)
                if (v & (0x80 >> k))
                    std::memset(&expand_[size_t(v) * size_t(8 * S) + size_t(k * S)], 0xFF, size_t(S));
        expand_scale_ = S;
    }
    base(s);
    cmds_.clear();
    cover_below_.clear();
    walls_.clear();
    led_.clear();
    std::fill(std::begin(weight_), std::end(weight_), 0);
    const float f = from_a ? t : t - 1.0f;
    // Without motion the commands are replayed in place when the surround needs them.
    other_ = from_a ? &b : &a;
    find_owned(s, *other_, mo, f, from_a);
    if (mo.ok)
        build(s, mo, f, from_a, ship);
    else if (opt.wide > 0 || opt.bottom || !s.turned.empty())
        build(s, PairMotion{}, 0.0f, true);
    two_passes_ = std::any_of(cmds_.begin(), cmds_.end(), [](const Cmd& c) { return c.fx || c.fy; });
    weights_.resize(canvas_.size());
    if (two_passes_) {
        canvas2_.resize(canvas_.size());
        weights2_.resize(canvas_.size());
    }
    if (!turned_.empty()) {
        tones_.resize(canvas_.size());
        if (two_passes_)
            tones2_.resize(canvas_.size());
    }
    if (opt.wide > 0) {
        snap_idx_.resize(size_t(h_) * 2 * size_t(side_source_width()));
        if (two_passes_)
            snap_idx2_.resize(snap_idx_.size());
        if (opt.extension == SceneryExtension::Off)
            place_side_stars(s, mo, mo.ok ? f : 0.0f);
    }

    // Palette blended per channel from a's to b's: exact at t = 0 and 1 (index = the canvas byte, Layer << 4 | colour).
    std::array<uint32_t, 16 * 7>& pal = palette_;
    for (int i = 0; i < 16; ++i) {
        uint32_t p = rgba_of(palette_override ? palette_override[i] : s.palette[i]);
        if (mo.ok && !palette_override) {
            const uint32_t ca = rgba_of(a.palette[i]), cb = rgba_of(b.palette[i]);
            p = 0xFF000000u;
            for (int k = 0; k < 24; k += 8) {
                const float va = float((ca >> k) & 255), vb = float((cb >> k) & 255);
                p |= uint32_t(std::lround(va + (vb - va) * t)) << k;
            }
        }
        for (int l = 0; l < int(Layer::Object2); ++l)
            pal[l * 16 + i] = p;
        pal[int(Layer::Object2) * 16 + i] = second_ship_tint(p);
    }

    const int top = kGutterLines * S, rows = h_ - top;
    int threads = opt.threads > 0 ? opt.threads : int(std::clamp(std::thread::hardware_concurrency(), 1u, 8u));
    if (threads > 1 && (!pool_ || int(pool_->threads.size()) != threads - 1))
        pool_ = std::make_unique<Pool>(threads - 1);
    const int bands = threads > 1 ? std::min(rows, 2 * threads) : 1;
    auto edge = [&](int k) { return top + rows * k / bands; };
    auto job = [&](int k) {
        band_replay(s, edge(k), edge(k + 1), canvas_.data(), weights_.data(), snap_idx_.data(), 0);
        if (two_passes_)
            band_replay(s, edge(k), edge(k + 1), canvas2_.data(), weights2_.data(), snap_idx2_.data(), 1);
        band_finish(edge(k), edge(k + 1), pal.data(), out, stride);
    };
    if (bands == 1)
        job(0);
    else
        pool_->run(bands, job);
    if (opt.bottom)
        draw_below(a, b, mo, t, s, f, from_a, pal.data(), out, stride);
    draw_edge_bobs(s, from_a ? b : a, mo, f, from_a, pal.data(), out, stride);
}

void Interpolator::render(const Step& a, const Step& b, const PairMotion& mo, float t, std::vector<uint8_t>& rgba) {
    const size_t w = size_t((kWidth + 2 * std::max(0, opt.wide)) * opt.scale);
    rgba.resize(w * size_t(kLines * opt.scale) * 4);
    render(a, b, mo, t, reinterpret_cast<uint32_t*>(rgba.data()) + std::max(0, opt.wide) * opt.scale, w);
}

void Interpolator::picture(const Step& s, int scale, std::vector<uint8_t>& rgba) {
    Interpolator ip;
    ip.opt.scale = scale;
    PairMotion none;
    ip.render(s, s, none, 0.0f, rgba);
}

void InterpPresenter::attach(Machine& m, int lines_per_frame) {
    lines_ = lines_per_frame;
    capture.capture_data = true;
    capture.keep = true;
    capture.max_kept = 12; // the scroll behind the panel follows the steps a late picture skips
    capture.attach(m);
}

bool InterpPresenter::frame_held(uint32_t* out, size_t stride) {
    if (!held_)
        return false;
    interp.palette_override = nullptr;
    interp.render(*held_, *held_, PairMotion{}, 0.0f, out, stride);
    return true;
}

bool InterpPresenter::frame(double tau, uint32_t* out, size_t stride, ShipInput ship) {
    ++presented;
    held_ = nullptr;
    // Without interpolation: the picture on display in the frame that ends at tau, as the faithful frame shows
    // it (a step swapped in at line 258 of frame F is displayed from frame F + 1).
    if (!interpolate)
        tau -= 1.0;
    const auto& st = capture.steps();
    size_t n = st.size();
    while (n > 0 && step_time(st[n - 1]) > tau)
        --n; // newest step already swapped in at tau
    if (n < 1)
        return false;
    const Step& b = st[n - 1];
    const double previous_span = n >= 2 ? step_time(b) - step_time(st[n - 2]) : 0.0;
    // At 50 Hz a render step can span different numbers of VBLs. When the next
    // swap is already captured, finish this interpolation at that actual swap.
    const bool next_known = n < st.size() && st[n].index == b.index + 1;
    const double next_span = next_known ? step_time(st[n]) - step_time(b) : 0.0;
    const double span = next_span >= 2.0 && next_span <= 8.0 ? next_span : previous_span;
    interp.palette_override = capture.flash_at(tau);
    if (!interp.palette_override && tau - step_time(b) > std::max(hold_frames, span)) { // no new picture for a while
        if (Interpolator::gameplay(b))
            held_ = &b;
        return false;
    }
    const bool consecutive = n >= 2 && st[n - 2].index + 1 == b.index;
    if (consecutive && interpolate && motion_for_ != b.index) {
        motion_ = interp.analyse(n >= 3 ? &st[n - 3] : nullptr, st[n - 2], b);
        motion_for_ = b.index;
        previous_tau_ = -1.0;
    }
    // Steps that were passed over without being shown (a late picture can skip several): the scroll behind the panel
    // still has to follow them, from the newest step it knows.
    if (interp.opt.bottom && interpolate && consecutive && n >= 3 && !interp.below_knows(st[n - 2].index)) {
        size_t known = n - 2;
        while (known > 0 && st[known - 1].index + 1 == st[known].index && !interp.below_knows(st[known].index))
            --known;
        for (size_t i = known; i + 2 < n && interp.below_knows(st[i].index); ++i)
            interp.below_link(st[i].index, st[i + 1].index,
                              interp.analyse(i > 0 ? &st[i - 1] : nullptr, st[i], st[i + 1]));
    }
    auto t0 = std::chrono::steady_clock::now();
    if (consecutive && motion_.ok && interpolate && span > 0) {
        double t = std::clamp((tau - step_time(b)) / span, 0.0, 1.0);
        // Discovering a later swap can reduce the estimated fraction. A sprite
        // already shown farther along its path must never jump backwards.
        if (previous_tau_ >= 0.0 && tau >= previous_tau_)
            t = std::max(t, previous_fraction_);
        previous_tau_ = tau;
        previous_fraction_ = t;
        interp.render(st[n - 2], b, motion_, float(t), out, stride, ship);
        ++interpolated;
    } else {
        // A cut or the first step after one: the newest step's own picture, if it is a gameplay picture.
        if (!Interpolator::gameplay(b))
            return false;
        interp.render(b, b, PairMotion{}, 0.0f, out, stride);
    }
    render_ns +=
        uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - t0).count());
    return true;
}

bool InterpPresenter::frame(double tau, std::vector<uint8_t>& rgba) {
    const int ws = std::max(0, interp.opt.wide) * interp.opt.scale;
    const size_t w = size_t(kWidth * interp.opt.scale + 2 * ws);
    rgba.resize(w * size_t(kLines * interp.opt.scale) * 4);
    return frame(tau, reinterpret_cast<uint32_t*>(rgba.data()) + ws, w);
}

} // namespace x2::modern
