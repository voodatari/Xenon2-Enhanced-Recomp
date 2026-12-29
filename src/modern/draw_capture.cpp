// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 the xenon2-recomp authors
#include "modern/draw_capture.h"

#include "custom_regs.h"
#include "machine.h"

#include "cpu/m68k.h"

#include <algorithm>
#include <bit>
#include <iterator>

namespace x2::modern {

uint32_t DrawCapture::long_at(const Machine& m, uint32_t a) {
    auto b = [&](uint32_t o) { return uint32_t(m.chip[(a + o) & m.chip_mask]); };
    return (b(0) << 24) | (b(1) << 16) | (b(2) << 8) | b(3);
}

int DrawCapture::locate(uint32_t addr, uint32_t draw, uint32_t other, int& plane, int& y, int& xbyte,
                        uint32_t chip_mask) {
    addr &= chip_mask;
    int buf = -1;
    uint32_t off = 0;
    if (addr >= draw && addr < draw + kBufferBytes) {
        buf = 0;
        off = addr - draw;
    } else if (addr >= other && addr < other + kBufferBytes) {
        buf = 1;
        off = addr - other;
    }
    if (buf < 0) {
        plane = y = xbyte = 0;
        return -1;
    }
    y = int(off / kLineBytes);
    plane = int(off % kLineBytes / kRowBytes);
    xbyte = int(off % kRowBytes);
    return buf;
}

void DrawCapture::attach(Machine& m) {
    m.on_blit = [this](Machine& mm) { blit(mm); };
    m.on_cpu_write = [this, &m](uint32_t addr, uint32_t value, int size) { cpu_write(m, addr, value, size); };
    attached_ = true;
    if (!trap_lifetime_) {
        // The machine keeps the trap when the interpolation settings replace
        // this capture. An expired token makes the old callback inert.
        trap_lifetime_ = std::make_shared<int>(0);
        std::weak_ptr<int> alive = trap_lifetime_;
        m.add_trap(0x2034, [this, alive](Machine& mm) {
            if (!alive.expired())
                wait_entry(mm);
        });
        // The flash's loop is $4938-$4974 in the disk builds (moveq #30,d7 before it, the palette restore after it).
        for (const uint32_t at : {0x493Au, 0x4978u})
            m.add_trap(at, [this, alive, at](Machine& mm) {
                if (!alive.expired() && attached_ && long_at(mm, 0x4938) == 0x7E1E6100 &&
                    (long_at(mm, 0x4978) & 0xFFFF0000u) == 0x4CDF0000u)
                    flashing_ = at == 0x493A;
            });
    }
    if (m.frame > 0)
        reset();
}

void DrawCapture::wait_entry(Machine& m) {
    if (!attached_ || !early_close || early_done_ || !started_)
        return;
    auto w = [&](uint32_t a) {
        a &= m.chip_mask;
        return uint16_t((m.chip[a] << 8) | m.chip[(a + 1) & m.chip_mask]);
    };
    // move.w $41C.w,d0 / sub.w $404.w,d0 / cmp.w $410.w,d0 / bcs $2034: the disk builds' wait (another build has other
    // code here)
    if (w(0x2034) != 0x3038 || w(0x2036) != 0x041C || w(0x2038) != 0x9078 || w(0x203A) != 0x0404 ||
        w(0x203C) != 0xB078 || w(0x203E) != 0x0410 || w(0x2040) != 0x65F2)
        return;
    const int diff = int16_t(uint16_t(w(0x41C) - w(0x404))), need = int16_t(w(0x410));
    // The VBL adds 2 to $41C at line 0 of each frame; then the wait reads VPOSR bit 8 and the line until line 258.
    const int vbls = diff >= need ? 0 : (need - diff + 1) / 2;
    early_frame_ = m.frame + uint32_t(vbls);
    early_line_ = uint16_t(vbls == 0 && m.line >= 256 ? std::max(m.line, 258) : 258);
    cur_.draw_buf = long_at(m, layout->draw_ptr);
    cur_.other_buf = long_at(m, layout->show_ptr);
    early_done_ = true;
    ++early_closes;
    finish_step(m, early_frame_, early_line_);
}

void DrawCapture::note_frame(const Machine& m) {
    if (!flashing_ || m.frame == 0)
        return;
    if (flash_.size() >= 64)
        flash_.erase(flash_.begin());
    flash_.push_back({m.frame - 1, {}}); // the frame that has just ended
    for (int i = 0; i < 16; ++i)
        flash_.back().second[size_t(i)] = m.regs[(reg::COLOR00 >> 1) + i];
}

const uint16_t* DrawCapture::flash_at(double tau) const {
    if (flash_.empty() || tau < 0)
        return nullptr;
    const uint32_t frame = uint32_t(tau);
    for (auto it = flash_.rbegin(); it != flash_.rend(); ++it)
        if (it->first <= frame) {
            // Past the newest one: only while the flash goes on (the picture can be shown ahead of the emulation).
            const bool past = it == flash_.rbegin() && it->first < frame;
            return past && (!flashing_ || frame > it->first + 3) ? nullptr : it->second.data();
        }
    return nullptr;
}

void DrawCapture::reset() {
    flashing_ = false;
    flash_.clear();
    early_done_ = false;
    steps_.clear();
    flies_.clear();
    born_.clear();
    leaving_.clear();
    turning_.clear();
    arts_.clear();
    turn_palette_known_ = false;
    cur_ = Step{};
    cur_.partial = true;
    seq_ = 0;
    started_ = false;
}

void DrawCapture::detach(Machine& m) {
    m.on_blit = nullptr;
    m.on_cpu_write = nullptr;
    attached_ = false;
}

// The object whose draw handler is running: run_object_list_draw pushed the next record's address and then
// called the handler, so the stack holds {..., $3678, next}. The record drawn is the one linking to `next`.
uint32_t DrawCapture::find_object(const Machine& m, int list) const {
    uint32_t sp = m.areg(7) & m.chip_mask;
    for (int i = 0; i < 16; ++i) {
        if ((long_at(m, sp + 4 * uint32_t(i)) & 0xFFFFFF) != layout->object_draw_return)
            continue;
        uint32_t next = long_at(m, sp + 4 * uint32_t(i) + 4) & m.chip_mask;
        for (size_t j = 0; j < layout->list_heads.size(); ++j) {
            if (list >= 0 && j != size_t(list))
                continue;
            const uint32_t head = layout->list_heads[j];
            uint32_t o = long_at(m, head) & m.chip_mask;
            for (int guard = 0; guard < 256 && ((m.chip[o] << 8) | m.chip[o + 1]); ++guard) {
                uint32_t n = long_at(m, o + 0x12) & m.chip_mask;
                if (n == next)
                    return o;
                o = n;
            }
        }
        return 0;
    }
    return 0;
}

// The A/B/C words the blitter will consume, in the order Machine::do_blit processes them (same masks, shifter
// and pointer arithmetic), read before the blit runs.
void DrawCapture::capture_words(const Machine& m, BlitCmd& b) {
    if (b.line_mode())
        return;
    bool use_a = b.con0 & 0x800, use_b = b.con0 & 0x400, use_c = b.con0 & 0x200;
    bool desc = b.con1 & 2;
    int ash = b.con0 >> 12, bsh = b.con1 >> 12;
    int inc = desc ? -2 : 2;
    int amod = b.amod & ~1, bmod = b.bmod & ~1, cmod = b.cmod & ~1;
    if (desc) {
        amod = -amod;
        bmod = -bmod;
        cmod = -cmod;
    }
    uint32_t apt = b.apt, bpt = b.bpt, cpt = b.cpt;
    uint16_t adat = b.adat, bdat = b.bdat, cdat = b.cdat, a_old = 0, b_old = 0;
    auto rd = [&](uint32_t a) {
        a &= m.chip_mask;
        return uint16_t((m.chip[a] << 8) | m.chip[(a + 1) & m.chip_mask]);
    };
    auto shift = [&](uint16_t cur, uint16_t old, int sh) -> uint16_t {
        if (!sh)
            return cur;
        if (!desc)
            return uint16_t(((uint32_t(old) << 16) | cur) >> sh);
        return uint16_t(((uint32_t(cur) << 16 | old) << sh) >> 16);
    };
    b.data = uint32_t(cur_.words.size());
    for (int y = 0; y < b.h + b.below; ++y) {
        for (int x = 0; x < b.w; ++x) {
            if (use_a) {
                adat = rd(apt);
                apt += inc;
            }
            if (use_b) {
                bdat = rd(bpt);
                bpt += inc;
            }
            if (use_c) {
                cdat = rd(cpt);
                cpt += inc;
            }
            uint16_t am = adat;
            if (x == 0)
                am &= b.fwm;
            if (x == b.w - 1)
                am &= b.lwm;
            cur_.words.push_back(shift(am, a_old, ash));
            cur_.words.push_back(shift(bdat, b_old, bsh));
            cur_.words.push_back(cdat);
            a_old = am;
            b_old = bdat;
        }
        if (use_a)
            apt += amod;
        if (use_b)
            bpt += bmod;
        if (use_c)
            cpt += cmod;
    }
}

void DrawCapture::blit(Machine& m) {
    auto r = [&](uint16_t off) { return m.regs[off >> 1]; };
    auto p = [&](uint16_t off) { return ((uint32_t(r(off)) << 16) | r(off + 2)) & m.chip_mask & ~1u; };
    if (!started_) {
        started_ = true;
        cur_.first_frame = m.frame;
    }
    BlitCmd b;
    b.seq = seq_++;
    b.pc = cpu::cpu.ppc & 0xFFFFFF;
    b.caller = long_at(m, m.areg(7)) & 0xFFFFFF;
    b.con0 = r(reg::BLTCON0);
    b.con1 = r(reg::BLTCON1);
    b.fwm = r(reg::BLTAFWM);
    b.lwm = r(reg::BLTALWM);
    uint16_t size = r(reg::BLTSIZE);
    b.h = uint16_t(size >> 6 ? size >> 6 : 1024);
    b.w = uint16_t(size & 63 ? size & 63 : 64);
    b.apt = p(reg::BLTAPTH);
    b.bpt = p(reg::BLTBPTH);
    b.cpt = p(reg::BLTCPTH);
    b.dpt = p(reg::BLTDPTH);
    b.amod = int16_t(r(reg::BLTAMOD));
    b.bmod = int16_t(r(reg::BLTBMOD));
    b.cmod = int16_t(r(reg::BLTCMOD));
    b.dmod = int16_t(r(reg::BLTDMOD));
    b.adat = r(reg::BLTADAT);
    b.bdat = r(reg::BLTBDAT);
    b.cdat = r(reg::BLTCDAT);
    for (int i = 0; i < 8; ++i) {
        b.regs[i] = m.dreg(i);
        b.regs[8 + i] = m.areg(i);
    }
    b.frame = m.frame;
    b.line = uint16_t(m.line);
    b.obj = find_object(m);
    b.p2 = b.obj && is_second_ship && is_second_ship(b.obj);
    int xbyte = 0;
    b.buffer =
        locate(b.dpt, long_at(m, layout->draw_ptr), long_at(m, layout->show_ptr), b.plane, b.y, xbyte, m.chip_mask);
    b.x = (xbyte & ~1) * 8 + (b.line_mode() ? 0 : b.ash());
    constexpr int kTileLines = 16;
    if (below && b.obj && b.buffer == 0 && !b.line_mode() && layout->tile_pc(b.pc) && b.h < kTileLines &&
        b.y + b.h == kPlayfieldLines)
        b.below = uint16_t(kTileLines - b.h);
    if (capture_data && !b.fill_mode())
        capture_words(m, b);
    else
        b.below = 0;
    cur_.blits.push_back(b);
}

void DrawCapture::cpu_write(Machine& m, uint32_t addr, uint32_t value, int size) {
    if (addr == layout->show_ptr + 2 && size == 2) {
        // Low word of the display pointer: the swap's `move.l d0,$40A` completes now.
        uint32_t shown = (long_at(m, layout->show_ptr) & 0xFFFF0000u) | value;
        if (shown != long_at(m, layout->show_ptr)) {
            if (early_done_) {
                // The step was closed when the game entered the wait: check the predicted swap time, keep the swap's
                // palette.
                early_done_ = false;
                if (!steps_.empty()) {
                    Step& s = steps_.back();
                    if (s.swap_frame != m.frame || s.swap_line != uint16_t(m.line)) {
                        ++early_mispredicts;
                        s.swap_frame = m.frame;
                        s.swap_line = uint16_t(m.line);
                    }
                    for (int i = 0; i < 32; ++i)
                        s.palette[i] = m.regs[(reg::COLOR00 >> 1) + i];
                }
                return;
            }
            cur_.draw_buf = shown;
            cur_.other_buf = long_at(m, layout->draw_ptr);
            finish_step(m, m.frame, uint16_t(m.line));
        }
        return;
    }
    int plane = 0, y = 0, xbyte = 0;
    int buf = locate(addr, long_at(m, layout->draw_ptr), long_at(m, layout->show_ptr), plane, y, xbyte, m.chip_mask);
    if (buf < 0 && !all_writes)
        return;
    if (!started_) {
        started_ = true;
        cur_.first_frame = m.frame;
    }
    uint32_t old = size == 1 ? m.chip[addr] : (uint32_t(m.chip[addr]) << 8) | m.chip[(addr + 1) & m.chip_mask];
    CpuWrite w{seq_++, cpu::cpu.ppc & 0xFFFFFF, addr, value, old, uint8_t(size), buf};
    if (layout->beam_pc(w.pc)) {
        w.obj = find_object(m);
        w.p2 = w.obj && is_second_ship && is_second_ship(w.obj);
    }
    cur_.writes.push_back(w);
}

void DrawCapture::finish_step(Machine& m, uint32_t swap_frame, uint16_t swap_line) {
    cur_.index = next_index_;
    cur_.swap_frame = swap_frame;
    cur_.swap_line = swap_line;
    cur_.chip_mask = m.chip_mask;
    cur_.layout = layout;
    auto w16 = [&](uint32_t a) {
        a &= m.chip_mask;
        return uint16_t((m.chip[a] << 8) | m.chip[(a + 1) & m.chip_mask]);
    };
    for (uint8_t l = 0; l < 5; ++l) {
        // The head holds a pointer to the first record; a record whose +0 word is 0 ends the list.
        uint32_t o = long_at(m, layout->list_heads[l]) & m.chip_mask;
        for (int guard = 0; w16(o) && guard < 256; ++guard) {
            ObjectSnap s;
            s.addr = o;
            s.list = l;
            s.kind = w16(o);
            s.update = long_at(m, o + 2) & 0xFFFFFF;
            s.draw = long_at(m, o + 6) & 0xFFFFFF;
            s.sprite = s.draw == 0x128E || (w16(s.draw) == 0x4EF9 && long_at(m, s.draw + 2) == 0x128E);
            s.hit = long_at(m, o + 0xA) & 0xFFFFFF;
            s.gfx = long_at(m, o + 0x16) & 0xFFFFFF;
            s.x = int16_t(w16(o + 0x20));
            s.y = int16_t(w16(o + 0x24));
            if (layout->beam_draw && s.draw == layout->beam_draw) {
                s.length = int16_t(w16(o + 0x28));
                s.width = w16(o + 0x42);
                if (s.width < 3) {
                    s.beam = 1;
                    s.top = int16_t(s.y - s.length + 1);
                    s.bottom = int16_t(s.y + 1);
                    s.left = int16_t(s.x + 4 - 2 * int(s.width));
                    for (size_t k = 0; k < s.body.size(); ++k)
                        s.body[k] = long_at(m, layout->beam_masks + uint32_t(20 * s.width + 4 * k));
                }
            } else if (layout->enemy_beam_draw && s.draw == layout->enemy_beam_draw &&
                       long_at(m, s.draw) == 0x4A68002A && long_at(m, s.draw + 0x6A) == 0x203CFFF0) {
                // The masks are constants of the routine. It is level code: the two longs above identify it.
                s.beam = 2;
                s.length = int16_t(w16(o + 0x28));
                s.top = s.y;
                s.bottom = int16_t(s.y + s.length);
                s.left = s.x;
                s.body = {0x000FFFFF, 0xBFD00000, 0xFFF00000, 0xFFF00000, 0xC0300000};
            }
            cur_.objects.push_back(s);
            o = long_at(m, o + 0x12) & m.chip_mask;
        }
    }
    if (layout == &kDiskLayout) {
        capture_nests(m);
        capture_holes(m);
        capture_bursts(m);
    }
    if (rotate && layout == &kDiskLayout) {
        if (!flashing_) {
            for (size_t i = 0; i < turn_palette_.size(); ++i)
                turn_palette_[i] = m.regs[(reg::COLOR00 >> 1) + i] & 0xFFF;
            turn_palette_known_ = true;
            for (auto& [key, art] : arts_)
                if (art)
                    art->palette(turn_palette_);
        }
        capture_eyes(m);
        capture_turrets(m);
    }
    for (int i = 0; i < kVarCount; ++i)
        cur_.vars[i] = w16(layout->var_addr[size_t(i)]);
    if (edge_width && layout == &kDiskLayout) {
        for (const auto& enemy : cur_.objects) {
            if (enemy.list > 3 || !enemy.sprite || (enemy.x >= 0 && enemy.x < kWidth))
                continue;
            if (std::none_of(cur_.edge_bobs.begin(), cur_.edge_bobs.end(),
                             [&](const EdgeBob& bob) { return bob.object == enemy.addr; }))
                capture_edge_bob(m, enemy.gfx, enemy.x, enemy.y, enemy.addr);
        }
    }
    for (EdgeBob& bob : cur_.edge_bobs) {
        // An object with tiles of its own hides the part of it that is behind them: that stays as the game drew it.
        const bool masked = std::any_of(cur_.blits.begin(), cur_.blits.end(),
                                        [&](const BlitCmd& b) { return b.obj == bob.object && layout->tile_pc(b.pc); });
        bob.masked = masked;
        for (const BlitCmd& b : cur_.blits) {
            const uint8_t side = b.x < 16 ? 1 : b.x + 16 * b.w >= kWidth ? 2 : 0;
            if (!side || !b.obj || b.obj == bob.object || b.seq < bob.seq || !layout->tile_pc(b.pc))
                continue;
            const int top = int(std::floor(bob.y));
            for (int row = std::max(0, b.y - top); row < std::min(bob.height, b.y + b.h - top); ++row) {
                bob.walled.resize(size_t(bob.height));
                bob.walled[size_t(row)] |= side;
            }
        }
        // In a wall it stays as the game drew it, with its part beyond that side hidden on those rows.
        bob.cut = !masked && bob.walled.empty() && !bob.drawn_inside && (bob.x < 0 || bob.x + bob.width > kWidth);
    }
    if ((edge_width || below) && !steps_.empty() && !cur_.partial && swap_frame > steps_.back().swap_frame &&
        swap_frame - steps_.back().swap_frame <= 8)
        continue_edge_bobs(m, steps_.back());
    for (int i = 0; i < kStars * 3; ++i)
        cur_.stars[size_t(i)] = w16(layout->star_table + 2 * uint32_t(i));
    if (layout->spark_table)
        for (int i = 0; i < kSparks * 4; ++i)
            cur_.sparks[size_t(i)] = int16_t(w16(layout->spark_table + 2 * uint32_t(i)));
    for (int i = 0; i < 32; ++i)
        cur_.palette[i] = m.regs[(reg::COLOR00 >> 1) + i];
    if (capture_data) {
        uint32_t base = cur_.draw_buf - kGutterLines * kLineBytes;
        cur_.image.resize(size_t(kGutterLines + kLines) * kLineBytes);
        for (size_t i = 0; i < cur_.image.size(); ++i)
            cur_.image[i] = m.chip[(base + i) & m.chip_mask];
    }
    if (on_step)
        on_step(cur_);
    if (keep) {
        if (steps_.size() >= max_kept)
            steps_.erase(steps_.begin());
        steps_.push_back(std::move(cur_));
    }
    ++next_index_;
    cur_ = Step{};
    cur_.first_frame = m.frame;
    seq_ = 0;
}

void DrawCapture::continue_edge_bobs(const Machine& m, const Step& previous) {
    auto object = [](const Step& step, uint32_t addr) -> const ObjectSnap* {
        for (const auto& obj : step.objects)
            if (obj.addr == addr && (obj.list == 2 || obj.list == 3))
                return &obj;
        return nullptr;
    };
    for (auto& bob : cur_.edge_bobs) {
        if (bob.retired_at_side)
            continue;
        const auto* old = object(previous, bob.object);
        const auto* next = object(cur_, bob.object);
        if (old && next && old->update == next->update) {
            const int dx = next->x - old->x, dy = next->y - old->y;
            if (std::abs(dx) <= 24 && std::abs(dy) <= 24) {
                bob.dx = dx;
                bob.dy = dy;
            }
            continue;
        }
        // Its routine changed in this step: it is the same sprite if it is where its movement took it.
        for (const auto& before : previous.edge_bobs)
            if (before.object == bob.object && (before.dx || before.dy) &&
                std::abs(bob.ax - before.ax - before.dx) <= 8 && std::abs(bob.ay - before.ay - before.dy) <= 8) {
                bob.dx = bob.ax - before.ax;
                bob.dy = bob.ay - before.ay;
                break;
            }
    }
    const size_t native_count = cur_.edge_bobs.size();
    for (const auto& bob : previous.edge_bobs) {
        if (!edge_width)
            break;
        if (bob.leaving_bottom)
            continue;
        const bool right = bob.dx > 0 && (bob.retired_at_side || bob.x + bob.width >= kWidth - 8);
        const bool left = bob.dx < 0 && (bob.retired_at_side || bob.x <= 8);
        if (!left && !right)
            continue;
        // Still drawn by the game? The slot alone does not say: the game gives it to something else at once.
        const auto near = [&](const EdgeBob& live, double reach) {
            return std::abs(live.ax - bob.ax - bob.dx) <= reach && std::abs(live.ay - bob.ay - bob.dy) <= reach;
        };
        const auto native_end = cur_.edge_bobs.begin() + std::ptrdiff_t(native_count);
        if (std::any_of(cur_.edge_bobs.begin(), native_end,
                        [&](const EdgeBob& live) { return live.object == bob.object && near(live, 24); }))
            continue;
        // Shot down before it crossed the edge: something new (its explosion) is drawn where it was.
        const bool crossed = right ? bob.x + bob.width >= kWidth : bob.x <= 0;
        if (!bob.retired_at_side && !bob.continuation && !crossed &&
            std::any_of(cur_.edge_bobs.begin(), native_end, [&](const EdgeBob& live) { return near(live, 16); }))
            continue;

        // It goes on to the end of the border: with the object's own movement while there is one, and with its last
        // one from then on.
        auto continued = bob;
        const auto* next = object(cur_, bob.object);
        const auto* old = object(previous, bob.object);
        if (!bob.retired_at_side && !bob.continuation && next && old && next->update != 0x0FEE &&
            bob.update == next->update && old->update == next->update) {
            const int dx = next->x - old->x, dy = next->y - old->y;
            if ((right ? dx > 0 : dx < 0) && std::abs(dx) <= 24 && std::abs(dy) <= 24) {
                continued.dx = dx;
                continued.dy = dy;
            }
        }
        continued.x += continued.dx;
        continued.y += continued.dy;
        continued.ax += continued.dx;
        continued.ay += continued.dy;
        continued.cut = !continued.masked;
        animate(m, continued);
        // Kept until a whole step beyond the border: the picture is still on its way out of it before that.
        if (continued.x + continued.width <= -edge_width - std::abs(continued.dx) ||
            continued.x >= kWidth + edge_width + std::abs(continued.dx) || continued.y >= kPlayfieldLines ||
            continued.y + continued.height <= 0)
            continue;
        ++continued.continuation;
        cur_.edge_bobs.push_back(std::move(continued));
    }

    // At the panel the game removes its shots and stops drawing some enemies while part of them still shows behind it:
    // those go on down with their last movement until they are out of the picture.
    if (!below)
        return;
    const size_t side_count = cur_.edge_bobs.size();
    for (const auto& bob : previous.edge_bobs) {
        const auto native_begin = cur_.edge_bobs.begin();
        const auto native_stop = native_begin + std::ptrdiff_t(native_count);
        if (bob.retired_at_side || (bob.continuation && !bob.leaving_bottom) || bob.dy <= 0 ||
            bob.y + bob.height + bob.dy <= kPlayfieldLines || bob.y >= kLines)
            continue;
        const auto near = [&](const EdgeBob& live, double reach) {
            return std::abs(live.ax - bob.ax - bob.dx) <= reach && std::abs(live.ay - bob.ay - bob.dy) <= reach;
        };
        const auto is_new = [&](const EdgeBob& live) {
            return std::none_of(previous.edge_bobs.begin(), previous.edge_bobs.end(),
                                [&](const EdgeBob& old) { return old.object == live.object; });
        };
        // Still drawn by the game, or shot down: something new of another kind (its explosion) is drawn where it was. A
        // new one of the same kind is the next of a stream of shots.
        if (std::any_of(native_begin, native_stop, [&](const EdgeBob& live) {
                return (live.object == bob.object && near(live, 24)) ||
                       (live.update != bob.update && is_new(live) && near(live, 16));
            }))
            continue;
        if (std::any_of(native_stop, native_begin + std::ptrdiff_t(side_count),
                        [&](const EdgeBob& side) { return side.object == bob.object; }))
            continue; // carried on at the side
        if (!bob.leaving_bottom) {
            const auto* next = object(cur_, bob.object);
            // Alive and drawn some other way. Not a new object given the same record somewhere else.
            if (next && next->update == bob.update && next->sprite && std::abs(next->x - bob.ax - bob.dx) <= 32 &&
                std::abs(next->y - bob.ay - bob.dy) <= 32)
                continue;
        }
        auto continued = bob;
        continued.x += continued.dx;
        continued.y += continued.dy;
        continued.ax += continued.dx;
        continued.ay += continued.dy;
        continued.cut = false;
        continued.leaving_bottom = true;
        animate(m, continued);
        if (continued.y >= kLines)
            continue;
        ++continued.continuation;
        cur_.edge_bobs.push_back(std::move(continued));
    }
}

void DrawCapture::capture_edge_bob(Machine& m, bool flash) {
    // At $129A the cookie-cut blitter has the complete sprite and anchor.
    // Capture before $107E has a chance to clip the sprite or reject it.
    const bool balls = layout == &kDiskLayout && turn_level(long_at(m, kTurnHeader)) == 4;
    if (!edge_width && !below && !rotate && !balls)
        return;
    // The first four lists: the player's ship and what is mounted on it, then enemies and shots. While it draws, the
    // game can chain several lists into the fifth one (the ship's, its mountings' and others' records, the first
    // lists left empty): the record is looked for there last.
    uint32_t object = 0;
    int found = -1;
    for (const int list : {2, 3, 1, 0, 4})
        if (!object && (object = find_object(m, list)) != 0)
            found = list;
    if (!object)
        return;
    if (balls)
        if (EdgeBob bob = arriving_ball(m, m.areg(0) & m.chip_mask, int16_t(m.dreg(0)), int16_t(m.dreg(1)), object);
            bob.turns) {
            bob.flash = flash;
            cur_.turned.push_back(std::move(bob));
            return;
        }
    if (rotate)
        if (EdgeBob bob = turned_bob(m, m.areg(0) & m.chip_mask, int16_t(m.dreg(0)), int16_t(m.dreg(1)), object);
            bob.turns) {
            bob.flash = flash;
            cur_.turned.push_back(std::move(bob));
        }
    if (!edge_width && !below)
        return;
    if (auto* bob = capture_edge_bob(m, m.areg(0) & m.chip_mask, int16_t(m.dreg(0)),
                                     int16_t(m.dreg(1)) + burst_drift(m, object), object)) {
        bob->drawn_inside = found == 4;
        bob->flash = flash;
        if (flash)
            for (auto& ink : bob->pixels)
                if (ink != 0xFF)
                    ink = 7; // OR the mask into planes 0–2 and clear it in plane 3.
    }
}

void DrawCapture::capture_under_walls(Machine& m) {
    const uint32_t object = find_object(m);
    if (!object)
        return;
    EdgeBob bob = hole_bob(m, m.areg(0) & m.chip_mask, int16_t(m.dreg(0)), int16_t(m.dreg(1)), object);
    if (bob.turns)
        cur_.turned.push_back(std::move(bob));
}

void DrawCapture::retire_edge_shot(Machine& m, bool player) {
    if (!edge_width)
        return;
    const uint32_t object = m.areg(0) & m.chip_mask;
    const double x = player ? double(int32_t(m.read32(object + 0x20))) / 65536.0 : int16_t(m.read16(object + 0x20));
    const double dx =
        player ? double(int32_t(m.read32(object + 0x2A)) >> 6) / 65536.0 : int16_t(m.read16(object + 0x2A));
    if (!((x < 0 && dx < 0) || (x >= (player ? kWidth : 312) && dx > 0)))
        return;
    const int dy = player ? -12 : int16_t(m.read16(object + 0x2E));
    // At a horizontal cull the 68000 has advanced X but skipped Y.
    const int y = int16_t(m.read16(object + 0x24)) + dy;
    if (auto* bob = capture_edge_bob(m, m.read32(object + 0x16) & m.chip_mask, x, y, object)) {
        bob->dx = dx;
        bob->dy = dy;
        bob->continuation = 1;
        bob->retired_at_side = true;
    }
}

// As $2C5A: entries of a picture and its time, and after the last one the routine that starts it again and its table.
void DrawCapture::animate(const Machine& m, EdgeBob& bob) {
    constexpr uint32_t kAgain = 0xE2A;
    if (!bob.next_frame || --bob.frame_left > 0)
        return;
    uint32_t at = bob.next_frame, gfx = long_at(m, at) & 0xFFFFFF;
    if (!gfx && (long_at(m, at + 4) & 0xFFFFFF) == kAgain) {
        at = long_at(m, at + 8) & m.chip_mask;
        gfx = long_at(m, at) & 0xFFFFFF;
    }
    bob.next_frame = 0; // it stays as it is unless there is another picture
    if (!gfx || (gfx & 1) || gfx + 8 > m.chip.size())
        return;
    const int left = m.chip[(at + 4) & m.chip_mask] << 8 | m.chip[(at + 5) & m.chip_mask];
    if (left <= 0 || left > 64)
        return;
    if (bob.turns) {
        const TurnSprite sprite = turn_sprite(turn_level(long_at(m, kTurnHeader)), gfx);
        if (!sprite.set || sprite.set != bob.turn_set || sprite.set->source != TurnSource::Frames)
            return;
        const float half = 360.0f / float(8 / sprite.set->orientations), was = bob.angle + bob.base_angle;
        bob.angle += std::remainder(45.0f * float(sprite.orientation) - was, half);
    } else {
        if (!read_sprite(m, gfx, bob))
            return;
    }
    bob.next_frame = at + 6;
    bob.frame_left = left;
}

EdgeBob* DrawCapture::capture_edge_bob(const Machine& m, uint32_t gfx, double anchor_x, double anchor_y,
                                       uint32_t object) {
    if (!gfx || (gfx & 1) || gfx + 8 > m.chip.size())
        return nullptr;
    auto word = [&](uint32_t p) { return uint16_t(m.chip[p] << 8 | m.chip[p + 1]); };
    const int width = word(gfx + 4), height = word(gfx + 6) + 1;
    if (width <= 0 || width > 32 || height > 192)
        return nullptr;
    EdgeBob turned;
    if (rotate)
        turned = turned_bob(m, gfx, anchor_x, anchor_y, object);
    const double x = turned.turns ? turned.x : anchor_x - int16_t(word(gfx));
    const double y = turned.turns ? turned.y : anchor_y - int16_t(word(gfx + 2));
    constexpr int motion_margin = 24;
    const int across = turned.turns ? turned.width : width, down = turned.turns ? turned.height : height;
    const bool at_bottom = below && y + down > kPlayfieldLines - motion_margin && y < kLines + motion_margin;
    if (((x >= motion_margin && x + across <= kWidth - motion_margin) && !at_bottom) ||
        x >= kWidth + edge_width + motion_margin || x + across <= -edge_width - motion_margin ||
        (y >= kPlayfieldLines && !at_bottom) || y + down <= 0)
        return nullptr;
    if (turned.turns) {
        cur_.edge_bobs.push_back(std::move(turned));
        return &cur_.edge_bobs.back();
    }
    EdgeBob bob;
    bob.object = object;
    bob.seq = seq_;
    bob.p2 = is_second_ship && is_second_ship(object);
    bob.update = long_at(m, object + 2) & 0xFFFFFF;
    bob.projectile = bob.update == 0x5850 || bob.update == 0x57BC;
    bob.ax = anchor_x;
    bob.ay = anchor_y;
    if (!read_sprite(m, gfx, bob))
        return nullptr;
    note_next(m, gfx, bob);
    cur_.edge_bobs.push_back(std::move(bob));
    return &cur_.edge_bobs.back();
}

void DrawCapture::note_next(const Machine& m, uint32_t gfx, EdgeBob& bob) {
    const uint32_t next = long_at(m, bob.object + 0x1C) & m.chip_mask, left = bob.object + 0x1A;
    if (next >= 6 && !(next & 1) && (long_at(m, next - 6) & m.chip_mask) == gfx) { // it has one
        bob.next_frame = next;
        bob.frame_left = int16_t(m.chip[left & m.chip_mask] << 8 | m.chip[(left + 1) & m.chip_mask]);
    }
}

// The sprite for the object's position (ax, ay).
bool DrawCapture::read_sprite(const Machine& m, uint32_t gfx, EdgeBob& bob) {
    const auto word = [&](uint32_t p) { return uint16_t(m.chip[p] << 8 | m.chip[p + 1]); };
    // The header stores visible width. All five planes are padded to whole
    // Amiga words, including the 5-pixel shots and narrow enemy sprites.
    const int width = word(gfx + 4), height = word(gfx + 6) + 1;
    const int plane_bytes = ((width + 15) / 16) * 2, row_bytes = plane_bytes * 5;
    if (width <= 0 || width > 32 || height > 192 || gfx + 8 + row_bytes * height > m.chip.size())
        return false;
    bob.x = bob.ax - int16_t(word(gfx));
    bob.y = bob.ay - int16_t(word(gfx + 2));
    bob.width = width;
    bob.height = height;
    bob.pixels.assign(size_t(width) * height, 0xFF);
    for (int sy = 0; sy < height; ++sy) {
        const uint8_t* src = m.chip.data() + gfx + 8 + sy * row_bytes;
        for (int sx = 0; sx < width; ++sx) {
            const int bit = 0x80 >> (sx & 7), column = sx / 8;
            if (!(src[4 * plane_bytes + column] & bit))
                continue;
            uint8_t ink = 0;
            for (int plane = 0; plane < 4; ++plane)
                if (src[plane * plane_bytes + column] & bit)
                    ink |= uint8_t(1 << plane);
            bob.pixels[size_t(sy) * width + sx] = ink;
        }
    }
    return true;
}

// Steps until the enemy shoots where it looks, 0 in the step it does; large if it does not.
int DrawCapture::steps_to_shot(const Machine& m, uint32_t object, uint32_t update, int& byte) const {
    constexpr int kNever = 1000;
    const TurnShot* shot = turn_shot(turn_level(long_at(m, kTurnHeader)), update);
    if (!shot)
        return kNever;
    auto word = [&](uint32_t p) { return int(m.chip[p & m.chip_mask] << 8 | m.chip[(p + 1) & m.chip_mask]); };
    // The ball shoots when it has come out, the turrets when they have turned once.
    if ((update == 0x56278 && (word(object) != 0x100 || word(object + 0x54) < 11)) ||
        (update == kTurretUpdate && word(object + 0x28) != 8))
        return kNever;
    if (shot->next)
        object = long_at(m, object + 0x12) & m.chip_mask;
    const int rate = m.chip[shot->rate & m.chip_mask], before = byte;
    byte = m.chip[(object + 0x5E) & m.chip_mask];
    return before > byte ? 0 : rate ? (256 - byte + rate - 1) / rate : kNever;
}

void DrawCapture::turn(const Machine& m, EdgeBob& bob, int kind, float shown, float target, float jump, float rate) {
    Turning& t = turning_[bob.object];
    const uint32_t step = next_index_;
    if (t.kind != kind || t.step + 2 < step || t.step > step)
        t = {};
    if (!t.turner.steps || t.step != step) { // not when it is drawn twice in a step
        const int left = steps_to_shot(m, bob.object, bob.update, t.shot);
        t.held = left == 0 ? kHoldSteps : std::max(0, t.held - 1);
        t.starts = false;
        if (t.turner.steps > 1 && (left <= kAimSteps || t.held))
            t.turner.arrive(shown, left <= kAimSteps ? left : 3); // there one step before the shot
        else
            t.starts = t.turner.follow(target, jump, rate);
    }
    t.kind = kind;
    t.step = step;
    bob.angle = t.turner.angle();
    bob.first_angle = t.starts;
}

// Whether a piece of a long enemy of level 2 is still in its hole: the count of what is left until it starts is below 0,
// or it has just ended and its path is at the first entry.
bool DrawCapture::hole_waits(const Machine& m, uint32_t object) {
    const int left = int16_t(m.chip[(object + 0x28) & m.chip_mask] << 8 | m.chip[(object + 0x29) & m.chip_mask]);
    return left < 0 || (left == 0 && long_at(m, object + 0x4A) == long_at(m, object + 0x46));
}

// Their paths start and end below the middle of the holes: the pieces, which are nearly as wide, showed under the lower
// edge. How much higher they are drawn: all of it at the hole, less and less the further they are along the path.
double DrawCapture::hole_rise(const Machine& m, uint32_t object) {
    constexpr double kRise = 3.5, kReach = 32;
    const auto word = [&](uint32_t p) { return int16_t(m.chip[p & m.chip_mask] << 8 | m.chip[(p + 1) & m.chip_mask]); };
    const uint32_t path = long_at(m, object + 0x46) & m.chip_mask, next = long_at(m, object + 0x4A) & m.chip_mask;
    const int left = word(object + 0x28); // of the entry of the path before `next`
    double away = kReach;
    if (hole_waits(m, object))
        away = 0;
    else if (word(next) == 0)
        away = left;
    else if (next == path + 10)
        away = word(path + 8) - left;
    const double t = std::clamp(away / kReach, 0.0, 1.0);
    return kRise * (1 - t * t * (3 - 2 * t));
}

EdgeBob DrawCapture::turned_bob(const Machine& m, uint32_t gfx, double anchor_x, double anchor_y, uint32_t object) {
    EdgeBob bob;
    if (layout != &kDiskLayout)
        return bob;
    const TurnSprite sprite = turn_sprite(turn_level(long_at(m, kTurnHeader)), gfx);
    if (!sprite.set)
        return bob;
    const TurnSet& set = *sprite.set;
    auto word = [&](uint32_t p) { return uint16_t(m.chip[p & m.chip_mask] << 8 | m.chip[(p + 1) & m.chip_mask]); };
    const uint32_t base = sprite.base;
    const int width = word(base + 4), height = word(base + 6) + 1;
    if (width <= 0 || width > 32 || height > 64)
        return bob;

    const float shown = 45.0f * float(sprite.orientation);
    float target = shown, jump = 8.0f, rate = 0.8f; // degrees
    const int ship_x = int16_t(word(0x3F03C)), ship_y = int16_t(word(0x3F040));
    switch (set.source) {
        case TurnSource::Chain: {
            const bool first = set.leads && (long_at(m, object + 2) & 0xFFFFFF) == set.leads;
            const uint32_t link = first ? long_at(m, object + 0x12) & m.chip_mask : object;
            target = float(word(link + 0x2C) & 255) * 360.0f / 256.0f;
            jump = 40.0f;
            rate = 1.4f;
            break;
        }
        case TurnSource::Heading:
        case TurnSource::HeadingFloor: {
            // Before its first step the record still has the heading of the enemy that was in it.
            const bool waits = (long_at(m, object + 2) & 0xFFFFFF) == kHoleEnemy && hole_waits(m, object);
            const uint32_t from = waits ? (long_at(m, object + 0x4A) & m.chip_mask) + 2 : object + 0x2C;
            const float heading = float(word(from) & 255) * 360.0f / 256.0f;
            float off = turn_between(shown + (set.source == TurnSource::HeadingFloor ? 22.5f : 0.0f), heading);
            if (set.orientations == 4)
                off = std::remainder(off, 180.0f);
            if (set.any_picture || std::fabs(off) < 50.0f) {
                target = heading;
                jump = 40.0f;
                rate = 1.4f;
            }
            break;
        }
        case TurnSource::Aim:
            if (ship_x != int(anchor_x) || ship_y != int(anchor_y)) {
                const float to = float(std::atan2(ship_x - anchor_x, anchor_y - ship_y)) * 57.29578f;
                target = shown + std::clamp(turn_between(shown, to), -22.5f, 22.5f);
                jump = 12.0f;
            }
            break;
        case TurnSource::Spin: {
            // +$1A counts the refreshes left of this picture; its entry, before the next one's (+$1C), has them all.
            const int all = int16_t(word((long_at(m, object + 0x1C) & 0xFFFFFF) - 2)), left = int16_t(word(object + 0x1A));
            if (all > 0 && all < 32)
                target = shown + 45.0f * std::clamp(float(all - left) / float(all), 0.0f, 1.0f);
            jump = 91.0f;
            break;
        }
        case TurnSource::Frames: { // where the pictures repeat after half a turn, the one that is nearer
            const float half = 360.0f / float(8 / set.orientations);
            if (const auto t = turning_.find(object); t != turning_.end() && t->second.kind == int(set.sprites[0][set.base]))
                target = t->second.turner.target + std::remainder(shown - t->second.turner.target, half);
            jump = 91.0f;
            break;
        }
        case TurnSource::Step:
            break;
    }

    bob.turns = true;
    bob.object = object;
    bob.seq = seq_;
    bob.p2 = is_second_ship && is_second_ship(object);
    bob.update = long_at(m, object + 2) & 0xFFFFFF;
    bob.turn_set = &set;
    bob.sprite = gfx;
    bob.sprite_bytes = uint32_t(8 + ((word(gfx + 4) + 15) / 16) * 10 * (word(gfx + 6) + 1));
    turn(m, bob, int(set.sprites[0][set.base]), shown, target, jump, set.rate > 0 ? set.rate : rate);
    note_next(m, gfx, bob);
    bob.base_angle = 45.0f * float(set.base);
    bob.angle -= bob.base_angle;
    bob.mirrored = set.mirrored >> sprite.orientation & 1;
    std::shared_ptr<TurnArt>& art = art_at(m, base);
    if (!art) {
        const auto all = [&](const TurnSet& of, int phase) {
            std::array<TurnPicture, 8> pictures;
            for (int k = 0; k < 8; ++k)
                if (const uint32_t at = of.sprites[phase][k % of.orientations])
                    pictures[size_t(k)] = picture(m, at, of.px, of.py, 45.0f * float(k));
            return pictures;
        };
        std::array<TurnPicture, 8> pictures = all(set, sprite.phase);
        TurnJoin join;
        if (set.pieces[0]) {
            const TurnSet &under = *turn_sprite(set.level, set.pieces[0]).set, &over = *turn_sprite(set.level, set.pieces[1]).set;
            const std::array<TurnPicture, 8> rest = all(under, 0), last = all(over, 0);
            for (size_t k = 0; k < 8; ++k)
                join.whole[k] = joined(rest[k], last[k]);
            if (&set == &over)
                join.rest = rest;
        }
        art = std::make_shared<TurnArt>(std::move(pictures), set.base, set.px - std::floor(set.px),
                                        set.py - std::floor(set.py), set.drawing, uint8_t(set.mirrored | set.over), set.soft,
                                        std::move(join));
        art->palette(turn_palette_);
    }
    bob.art = art;
    const int half = art->size() / 2;
    bob.width = bob.height = 2 * half;
    bob.ax = anchor_x;
    bob.ay = anchor_y;
    bob.x = anchor_x + set.px - half;
    bob.y = anchor_y + set.py - half;
    return bob;
}

std::shared_ptr<TurnArt>& DrawCapture::art_at(const Machine& m, uint32_t key) {
    const int level = turn_level(long_at(m, kTurnHeader));
    if (level != arts_level_) {
        arts_.clear();
        arts_level_ = level;
    }
    if (!turn_palette_known_)
        for (size_t i = 0; i < turn_palette_.size(); ++i)
            turn_palette_[i] = m.regs[(reg::COLOR00 >> 1) + i] & 0xFFF;
    return arts_[key];
}

// A sprite: hotspot, width, rows - 1; per row four planes and a mask. px, py: the centre of the turn from the hotspot.
TurnPicture DrawCapture::picture(const Machine& m, uint32_t gfx, float px, float py, float angle) const {
    auto word = [&](uint32_t p) { return uint16_t(m.chip[p & m.chip_mask] << 8 | m.chip[(p + 1) & m.chip_mask]); };
    TurnPicture p;
    const int width = word(gfx + 4), height = word(gfx + 6) + 1;
    if (width <= 0 || width > 32 || height > 64)
        return p;
    p.width = width;
    p.height = height;
    p.px = float(int16_t(word(gfx))) + px;
    p.py = float(int16_t(word(gfx + 2))) + py;
    p.angle = angle;
    p.ink.resize(size_t(width) * size_t(height), kNoInk);
    const int plane_bytes = ((width + 15) / 16) * 2;
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x) {
            const uint32_t at = gfx + 8 + uint32_t(y * plane_bytes * 5 + x / 8);
            const auto plane = [&](int k) {
                return m.chip[(at + uint32_t(k * plane_bytes)) & m.chip_mask] & (0x80 >> (x & 7));
            };
            if (plane(4)) {
                uint8_t ink = 0;
                for (int k = 0; k < 4; ++k)
                    if (plane(k))
                        ink |= uint8_t(1 << k);
                p.ink[size_t(y) * size_t(width) + size_t(x)] = ink;
            }
        }
    return p;
}

// A tile's number is its place in units of 16 bytes: 16 rows of four planes, with a mask before them if bit 15 is set.
std::vector<uint8_t> DrawCapture::tiles_ink(const Machine& m, uint32_t tiles) {
    auto word = [&](uint32_t p) { return uint16_t(m.chip[p & m.chip_mask] << 8 | m.chip[(p + 1) & m.chip_mask]); };
    const uint32_t graphics = long_at(m, 0x54E08) & 0xFFFFFF;
    std::vector<uint8_t> out(32 * 32, kNoInk);
    for (int y = 0; y < 32; ++y)
        for (int x = 0; x < 32; ++x) {
            const uint16_t id = word(tiles + uint32_t(2 * (y / 16 * 2 + x / 16)));
            const uint32_t masked = id >> 15;
            const uint32_t row = graphics + uint32_t(id & 0x7FFF) * 16 + uint32_t(y % 16) * (8 + 2 * masked);
            const int bit = 0x8000 >> (x % 16);
            if (masked && !(word(row) & bit))
                continue;
            uint8_t ink = 0;
            for (uint32_t p = 0; p < 4; ++p)
                if (word(row + 2 * (p + masked)) & bit)
                    ink |= uint8_t(1 << p);
            out[size_t(y) * 32 + size_t(x)] = ink;
        }
    return out;
}

// The turrets of level 5. Their four tiles were drawn with the rest of the map: theirs goes right after the last one.
void DrawCapture::capture_turrets(const Machine& m) {
    if (turn_level(long_at(m, kTurnHeader)) != 5 || long_at(m, kTurretUpdate) != kTurretUpdateLong)
        return;
    auto word = [&](uint32_t p) { return uint16_t(m.chip[p & m.chip_mask] << 8 | m.chip[(p + 1) & m.chip_mask]); };
    const uint32_t graphics = long_at(m, 0x54E08) & 0xFFFFFF;
    uint32_t after = 0;
    for (const BlitCmd& b : cur_.blits)
        if (!b.obj && layout->tile_pc(b.pc))
            after = b.seq + 1;
    if (!after)
        return;
    const int ship_x = int16_t(word(0x3F03C)), ship_y = int16_t(word(0x3F040));
    std::vector<EdgeBob> found;
    for (const ObjectSnap& o : cur_.objects) {
        const int direction = int16_t(word(o.addr + 0x2A));
        if (o.update != kTurretUpdate || direction < 0 || direction > 7)
            continue;
        const uint32_t map = long_at(m, o.addr + 0x46) & 0xFFFFFF, tiles = kTurretTable + 8 * uint32_t(direction);
        if (long_at(m, map) != long_at(m, tiles) || long_at(m, map + 0x28) != long_at(m, tiles + 4))
            continue; // destroyed
        // Where any of its tiles was drawn, or one of a turret above or below it: the place nearest to the expected one.
        const int expected = int(o.y) - int(word(0xCD0));
        int y = expected - 1;
        int best = 9;
        for (const BlitCmd& b : cur_.blits) {
            if (b.obj || !layout->tile_pc(b.pc))
                continue;
            const int64_t at = int64_t(b.dpt) - int64_t(cur_.draw_buf) + int64_t(kGutterLines) * kLineBytes;
            const int x = int(at % kRowBytes) * 8;
            if (at < 0 || at % kLineBytes >= kRowBytes || (x != o.x && x != o.x + 16))
                continue;
            for (uint32_t d = 0; d < 8; ++d)
                for (uint32_t row = 0; row < 2; ++row) {
                    const uint16_t id = word(kTurretTable + 8 * d + 4 * row + (x == o.x ? 0 : 2));
                    const uint32_t from = graphics + uint32_t(id & 0x7FFF) * 16, bytes = id & 0x8000 ? 160 : 128;
                    for (const uint32_t source : {b.apt, b.bpt})
                        if (source >= from && source < from + bytes) {
                            const int found = int(at / kLineBytes) - kGutterLines - int(16 * row) -
                                              int((source - from) / (bytes / 16));
                            if (std::abs(found - expected) < best) {
                                best = std::abs(found - expected);
                                y = found;
                            }
                        }
                }
        }
        if (y >= kLines || y <= -32)
            continue;
        const float shown = 45.0f * float(direction);
        const float to = float(std::atan2(ship_x - o.x - 16, y + 16 - ship_y)) * 57.29578f;
        EdgeBob bob;
        bob.object = o.addr;
        bob.update = o.update;
        turn(m, bob, 3, shown, shown + std::clamp(turn_between(shown, to), -22.5f, 22.5f), 12.0f, 0.8f);
        int first = 4; // turned from the picture the level has it with: down, up or to a side
        for (uint32_t k = 0; k < 8; k += 2)
            if (const uint32_t own = map - kLevelMap, of = kTurretTable + 8 * k;
                long_at(m, own) == long_at(m, of) && long_at(m, own + 0x28) == long_at(m, of + 4))
                first = int(k);
        std::shared_ptr<TurnArt>& art = art_at(m, 3 + uint32_t(first));
        if (!art) {
            std::array<std::vector<uint8_t>, 8> pictures;
            for (uint32_t k = 0; k < 8; ++k)
                pictures[k] = tiles_ink(m, kTurretTable + 8 * k);
            art = TurnArt::turret(pictures, first);
            art->palette(turn_palette_);
        }
        bob.turns = bob.scenery = true;
        bob.seq = after;
        bob.art = art;
        bob.width = bob.height = 32;
        bob.x = bob.ax = o.x;
        bob.y = bob.ay = y;
        found.push_back(std::move(bob));
    }
    const auto at = std::find_if(cur_.turned.begin(), cur_.turned.end(), [&](const EdgeBob& t) { return t.seq >= after; });
    cur_.turned.insert(at, std::make_move_iterator(found.begin()), std::make_move_iterator(found.end()));
}

// An enemy that is drawn behind the walls. One of those that go through the holes of level 2 is captured too when it is
// not drawn turned.
EdgeBob DrawCapture::hole_bob(const Machine& m, uint32_t gfx, double anchor_x, double anchor_y, uint32_t object) {
    EdgeBob bob;
    if (rotate)
        bob = turned_bob(m, gfx, anchor_x, anchor_y, object);
    if (!bob.turns && (long_at(m, object + 2) & 0xFFFFFF) == kHoleEnemy && turn_level(long_at(m, kTurnHeader)) == 2) {
        const TurnPicture p = picture(m, gfx, 0, 0, 0);
        TurnFrame plain;
        plain.size = std::max(p.width, p.height);
        plain.ink.assign(size_t(plain.size) * size_t(plain.size), kNoInk);
        for (int y = 0; y < p.height; ++y)
            std::copy_n(p.ink.begin() + y * p.width, p.width, plain.ink.begin() + y * plain.size);
        bob.turns = plain.size != 0;
        bob.object = object;
        bob.seq = seq_;
        bob.update = kHoleEnemy;
        bob.sprite = gfx;
        bob.sprite_bytes = uint32_t(8 + ((p.width + 15) / 16) * 10 * p.height);
        bob.ax = anchor_x;
        bob.ay = anchor_y;
        bob.x = anchor_x - p.px;
        bob.y = anchor_y - p.py;
        bob.width = bob.height = plain.size;
        bob.plain = std::make_shared<const TurnFrame>(std::move(plain));
    }
    if (bob.turns && bob.update == kHoleEnemy && turn_level(long_at(m, kTurnHeader)) == 2) {
        const double rise = hole_rise(m, object);
        bob.y -= rise;
        bob.ay -= rise;
    }
    bob.under = true;
    return bob;
}

// The pieces of the long enemies of level 2 wait in a hole, each a step after the one before, and the game draws them
// from the place where they start, which is already out of it; it removes them before they are in the other one. Here
// they are also drawn, behind the walls, a few steps before and after that, on the line they follow there.
void DrawCapture::capture_holes(const Machine& m) {
    constexpr int kSteps = 2;        // before they start
    constexpr double kInside = 12;   // pixels past the end of their path: further in, nothing of them is seen
    constexpr double kBend = 0.8;    // the holes bend: inside they go up less
    if (turn_level(long_at(m, kTurnHeader)) != 2 || long_at(m, kHoleEnemy) != kHoleEnemyLong) {
        leaving_.clear();
        return;
    }
    auto word = [&](uint32_t p) { return uint16_t(m.chip[p & m.chip_mask] << 8 | m.chip[(p + 1) & m.chip_mask]); };
    const auto along = [&](uint32_t object, int heading) { // a step at its speed
        const double speed = int16_t(word(object + 0x54)), a = double(heading & 255) * 3.14159265 / 128;
        return std::array<double, 2>{speed * std::cos(a), speed * std::sin(a)};
    };
    // Drawn before those that come after it in the game's lists.
    const auto turn_of = [&](size_t at) {
        uint32_t seq = seq_;
        for (size_t i = at + 1; i < cur_.objects.size() && cur_.objects[i].list == cur_.objects[at].list; ++i)
            for (const EdgeBob& t : cur_.turned)
                if (t.object == cur_.objects[i].addr)
                    seq = std::min(seq, t.seq);
        return seq;
    };
    // The head does not wait: it is a step out of the hole when it appears. It comes from inside in that step.
    for (EdgeBob& t : cur_.turned) {
        const uint32_t path = long_at(m, t.object + 0x46) & m.chip_mask;
        if (t.update == kHoleEnemy && word(path) == 2 && (long_at(m, t.object + 0x4A) & m.chip_mask) == path + 10 &&
            int16_t(word(t.object + 0x28)) + int16_t(word(t.object + 0x54)) >= int16_t(word(path + 8))) {
            const auto [dx, dy] = along(t.object, word(path + 2));
            t.born = true;
            t.dx = 3 * dx;
            t.dy = 3 * dy;
        }
    }
    std::vector<EdgeBob> hidden;
    for (size_t i = 0; i < cur_.objects.size(); ++i) {
        const ObjectSnap& o = cur_.objects[i];
        const int left = -int16_t(word(o.addr + 0x28)), speed = int16_t(word(o.addr + 0x54)); // until it starts
        const uint32_t path = long_at(m, o.addr + 0x4A) & m.chip_mask;
        if (o.update != kHoleEnemy || left <= 0 || speed <= 0 || left > kSteps * speed || word(path) != 2)
            continue;
        const int heading = word(path + 2) & 255, steps = (left + speed - 1) / speed;
        const auto [dx, dy] = along(o.addr, heading);
        const uint32_t table = o.kind == 0x118 ? 0x5681A : o.kind == 0x11C ? 0x5683A : 0x567FA; // as at $567CA
        EdgeBob bob = hole_bob(m, long_at(m, table + uint32_t((heading + 16) >> 1 & 0x1C)) & m.chip_mask,
                               o.x - steps * dx, o.y - steps * kBend * dy, o.addr);
        if (!bob.turns)
            continue;
        bob.seq = turn_of(i);
        hidden.push_back(std::move(bob));
    }
    // The ones that have gone in: their record is given back. They are ahead of the others, which are drawn before them.
    uint32_t last = 0;
    for (const EdgeBob& t : cur_.turned)
        if (t.update == kHoleEnemy)
            last = std::max(last, t.seq + 1);
    for (Leaving& l : leaving_) {
        const bool drawn = std::any_of(cur_.turned.begin(), cur_.turned.end(),
                                       [&](const EdgeBob& t) { return t.object == l.bob.object && t.under; });
        if (drawn || l.index + 1 != next_index_ || l.past >= kInside ||
            (!l.steps && (long_at(m, l.bob.object + 2) & 0xFFFFFF) != 0xFEE))
            continue;
        const double dy = kBend * l.dy + int16_t(word(0xCD8)); // the scroll
        l.bob.x += l.dx, l.bob.ax += l.dx;
        l.bob.y += dy, l.bob.ay += dy;
        l.bob.seq = last ? last : seq_;
        l.index = next_index_;
        ++l.steps;
        l.past += std::hypot(l.dx, l.dy);
        hidden.push_back(l.bob);
    }
    std::erase_if(leaving_, [&](const Leaving& l) { return l.index != next_index_; });
    for (const EdgeBob& t : cur_.turned)
        if (t.under && t.update == kHoleEnemy) {
            const auto [dx, dy] = along(t.object, word(t.object + 0x2C));
            leaving_.push_back({t, dx, dy, 0, next_index_, -double(int16_t(word(t.object + 0x28)))});
        }
    for (EdgeBob& bob : hidden)
        cur_.turned.insert(std::find_if(cur_.turned.begin(), cur_.turned.end(),
                                        [&](const EdgeBob& t) { return t.seq >= bob.seq; }),
                           std::move(bob));
}

// A fly is born 10 pixels in front of its ball, on the same line.
// The game leaves the explosion of a ball where the ball was, while the wall it was on goes on down.
namespace {
constexpr uint32_t kWallBall = 0x5541E, kExplosion = 0xF44;
}

const DrawCapture::Burst* DrawCapture::burst(const Machine& m, uint32_t object) const {
    const auto it = bursts_.find(object);
    return it != bursts_.end() && it->second.index + 1 == next_index_ && (long_at(m, object + 2) & 0xFFFFFF) == kExplosion
               ? &it->second
               : nullptr;
}

int DrawCapture::burst_drift(const Machine& m, uint32_t object) const {
    const Burst* b = burst(m, object);
    return !b || b->ball ? 0 : b->drift + int16_t(m.chip[0xCD8] << 8 | m.chip[0xCD9]); // the scroll
}

void DrawCapture::capture_bursts(const Machine& m) {
    std::unordered_map<uint32_t, Burst> now;
    if (turn_level(long_at(m, kTurnHeader)) == 4)
        for (ObjectSnap& o : cur_.objects) {
            const Burst* b = burst(m, o.addr);
            if (b) {
                o.drift = burst_drift(m, o.addr);
                o.burst = b->ball;
            }
            if (b || o.update == kWallBall)
                now[o.addr] = {next_index_, !b, o.drift};
        }
    bursts_ = std::move(now);
}

// A ball appears at once, closed, and stays so for a while. Here its explosion is played backwards first, and the ball
// is seen under it when that has become smaller. The picture for this step, or nothing.
EdgeBob DrawCapture::arriving_ball(const Machine& m, uint32_t gfx, int x, int y, uint32_t object) const {
    constexpr uint32_t kFirst[2] = {0x55394, 0x553DC}, kExplosionTable = 0xF70; // after the first entry of their animation
    constexpr int kUnder = 2, kAround = 4;
    EdgeBob bob;
    const auto word = [&](uint32_t p) { return int16_t(m.chip[p & m.chip_mask] << 8 | m.chip[(p + 1) & m.chip_mask]); };
    const uint32_t next = long_at(m, object + 0x1C) & 0xFFFFFF;
    if ((long_at(m, object + 2) & 0xFFFFFF) != kWallBall || (next != kFirst[0] && next != kFirst[1]))
        return bob;
    const int age = word(next - 2) - word(object + 0x1A) - 1; // steps since it was first drawn
    std::vector<uint32_t> pictures;                       // one for each step
    for (uint32_t at = long_at(m, kExplosionTable) & m.chip_mask; pictures.size() < 32; at += 6) {
        const uint32_t p = long_at(m, at) & 0xFFFFFF;
        if (!p || (p & 1) || p + 8 > m.chip.size())
            break;
        pictures.insert(pictures.end(), size_t(std::clamp(int(word(at + 4)), 1, 8)), p);
    }
    const int left = int(pictures.size()) - 1 - age;
    if (age < 0 || left < 0)
        return bob;
    const TurnPicture ball = picture(m, gfx, 0, 0, 0), burst = picture(m, pictures[size_t(left)], 0, 0, 0);
    TurnFrame plain;
    plain.size = std::max(ball.width, ball.height) + 2 * kAround;
    plain.ink.assign(size_t(plain.size) * size_t(plain.size), kNoInk);
    const auto put = [&](const TurnPicture& p, int left_x, int top_y) {
        for (int j = 0; j < p.height; ++j)
            for (int i = 0; i < p.width; ++i)
                if (const int px = left_x + i, py = top_y + j; p.ink[size_t(j * p.width + i)] != kNoInk && px >= 0 &&
                                                               py >= 0 && px < plain.size && py < plain.size)
                    plain.ink[size_t(py * plain.size + px)] = p.ink[size_t(j * p.width + i)];
    };
    if (left < kUnder)
        put(ball, kAround, kAround);
    // Where the game puts the explosion of a ball: in the middle of it.
    put(burst, kAround + ball.width / 2 - int(burst.px), kAround + (ball.height - 1) / 2 - int(burst.py));
    bob.turns = true;
    bob.object = object;
    bob.seq = seq_;
    bob.update = kWallBall;
    bob.sprite = gfx;
    bob.sprite_bytes = uint32_t(8 + ((ball.width + 15) / 16) * 10 * ball.height);
    bob.ax = x;
    bob.ay = y;
    bob.x = x - ball.px - kAround;
    bob.y = y - ball.py - kAround;
    bob.width = bob.height = plain.size;
    bob.plain = std::make_shared<const TurnFrame>(std::move(plain));
    return bob;
}

void DrawCapture::capture_nests(const Machine& m) {
    constexpr uint32_t kFly = 0x55724, kBall = 0x5541E, kClosed[2] = {0x5F13A, 0x5EA5A}; // on the left and right wall
    constexpr int kBorn = 10, kOut = 36;
    std::vector<uint32_t> flies;
    if (turn_level(long_at(m, kTurnHeader)) == 4)
        for (const ObjectSnap& o : cur_.objects) {
            if (o.update != kFly)
                continue;
            flies.push_back(o.addr);
            auto born = std::find_if(born_.begin(), born_.end(), [&](const auto& b) { return b.first == o.addr; });
            const bool is_new = std::find(flies_.begin(), flies_.end(), o.addr) == flies_.end();
            if (is_new && born != born_.end())
                born = born_.erase(born), born = born_.end();
            const auto ball = std::find_if(cur_.objects.begin(), cur_.objects.end(), [&](const ObjectSnap& b) {
                return b.update == kBall && (is_new ? b.y == o.y && std::abs(b.x - o.x) == kBorn
                                                    : born != born_.end() && b.addr == born->second);
            });
            if (ball == cur_.objects.end() || std::abs(ball->x - o.x) > kOut || std::abs(ball->y - o.y) > kOut) {
                if (born != born_.end())
                    born_.erase(born);
                continue;
            }
            if (is_new)
                born_.push_back({o.addr, ball->addr});
            Nest nest;
            nest.fly = o.addr;
            nest.ball = ball->addr;
            nest.right = ball->x > kWidth / 2;
            const uint32_t picture = kClosed[nest.right];
            auto word = [&](uint32_t p) { return uint16_t(m.chip[p] << 8 | m.chip[p + 1]); };
            const int width = word(picture + 4), height = word(picture + 6) + 1;
            if (width <= 0 || width > 32 || height > 64)
                continue;
            nest.x = ball->x - int16_t(word(picture));
            nest.y = ball->y - int16_t(word(picture + 2));
            const uint32_t bytes = uint32_t((width + 15) / 16) * 2; // of a line of each plane; the fifth is the shape
            uint32_t all = 0;
            for (int row = 0; row < height; ++row) {
                const uint32_t at = picture + 8 + bytes * (5 * uint32_t(row) + 4);
                nest.rows.push_back(uint32_t(word(at)) << 16 | (bytes > 2 ? word(at + 2) : 0));
                all |= nest.rows.back();
            }
            if (!all)
                continue;
            nest.mouth = nest.right ? std::countl_zero(all) : 32 - std::countr_zero(all);
            cur_.nests.push_back(std::move(nest));
        }
    std::erase_if(born_, [&](const auto& b) { return std::find(flies.begin(), flies.end(), b.first) == flies.end(); });
    flies_ = std::move(flies);
}

// The eyes of the level 4 guardian are not sprites: each is four tiles, which its draw routine takes from a table by the
// direction it looks to. They are captured when the step is complete, at the place of its first blit.
void DrawCapture::capture_eyes(const Machine& m) {
    if (turn_level(long_at(m, kTurnHeader)) != 4 || long_at(m, kEyeDraw) != kEyeDrawLong)
        return;
    auto word = [&](uint32_t p) { return uint16_t(m.chip[p & m.chip_mask] << 8 | m.chip[(p + 1) & m.chip_mask]); };
    const int ship_x = int16_t(word(0x3F03C)), ship_y = int16_t(word(0x3F040));
    for (const ObjectSnap& o : cur_.objects) {
        const int direction = int16_t(word(o.addr + 0x2A));
        if (o.draw != kEyeDraw || direction < 0 || direction > 7) // closed, or destroyed: as the game draws it
            continue;
        const auto first = std::find_if(cur_.blits.begin(), cur_.blits.end(), [&](const BlitCmd& b) {
            return b.obj == o.addr && b.buffer != 1 && !b.line_mode(); // -1: it starts above the picture
        });
        if (first == cur_.blits.end())
            continue;
        const size_t side = o.x < 0xA0 ? 0 : 1;
        EdgeBob bob;
        bob.flash = !layout->tile_pc(first->pc); // hit: its shape in one colour
        std::shared_ptr<TurnArt>& art = art_at(m, uint32_t(1 + side));
        if (!art) {
            std::array<TurnPicture, 8> pictures;
            for (uint32_t k = 0; k < 8; ++k)
                if (TurnPicture& p = pictures[kEyeLooks[side][k]]; p.ink.empty())
                    p = {32, 32, 16, 16, 45.0f * float(kEyeLooks[side][k]),
                         tiles_ink(m, long_at(m, kEyeTables[side] + 4 * k) & 0xFFFFFF)};
            art = std::make_shared<TurnArt>(std::move(pictures), kEyeBase, 0.0f, 0.0f, TurnDrawing::Turned, uint8_t(0),
                                            true);
            art->palette(turn_palette_);
        }
        bob.art = art;
        bob.base_angle = 45.0f * kEyeBase;
        const float shown = 45.0f * float(kEyeLooks[side][size_t(direction)]);
        const float to = float(std::atan2(ship_x - o.x - 16, o.y + 16 - ship_y)) * 57.29578f;
        const float target = shown + std::clamp(turn_between(shown, to), -22.5f, 22.5f);
        bob.turns = true;
        bob.object = o.addr;
        bob.seq = first->seq;
        bob.update = o.update;
        turn(m, bob, 1, shown, target, 12.0f, 0.8f);
        bob.angle -= bob.base_angle;
        const int half = art->size() / 2;
        bob.width = bob.height = 2 * half;
        bob.ax = o.x;
        bob.ay = o.y;
        bob.x = o.x + 16 - half;
        bob.y = o.y + 16 - half;
        const auto after = std::find_if(cur_.turned.begin(), cur_.turned.end(),
                                        [&](const EdgeBob& t) { return t.seq > bob.seq; });
        cur_.turned.insert(after, std::move(bob));
    }
}

void write_step_log(FILE* f, const Step& s) {
    std::fprintf(f, "S %u %u %u %u %06X %06X", s.index, s.first_frame, s.swap_frame, s.swap_line, s.draw_buf,
                 s.other_buf);
    for (uint16_t v : s.vars)
        std::fprintf(f, " %04X", v);
    std::fprintf(f, "\n");
    for (const BlitCmd& b : s.blits) {
        std::fprintf(
            f, "B %06X %06X %06X %u %u %04X %04X %04X %04X %u %u %06X %06X %06X %06X %d %d %d %d %04X %04X %d %d %d %d",
            b.pc, b.caller, b.obj, b.frame, b.line, b.con0, b.con1, b.fwm, b.lwm, b.w, b.h, b.apt, b.bpt, b.cpt, b.dpt,
            b.amod, b.bmod, b.cmod, b.dmod, b.adat, b.bdat, b.buffer, b.plane, b.y, b.x);
        for (uint32_t r : b.regs)
            std::fprintf(f, " %08X", r);
        std::fprintf(f, "\n");
    }
    for (const CpuWrite& w : s.writes)
        std::fprintf(f, "W %06X %06X %u %X %X %d\n", w.pc, w.addr, w.size, w.value, w.old, w.buffer);
    for (const ObjectSnap& o : s.objects)
        std::fprintf(f, "O %06X %u %06X %06X %06X %06X %d %d\n", o.addr, o.list, o.update, o.draw, o.hit, o.gfx, o.x,
                     o.y);
}

} // namespace x2::modern
