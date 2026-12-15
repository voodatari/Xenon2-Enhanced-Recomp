// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 the xenon2-recomp authors
#include "audio/effect_voices.h"

#include "machine.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace x2::audio {
namespace {

// Canonical addresses of the resident driver.
constexpr uint32_t kCommand = 0x1B26A, kTick = 0x1B540, kEffectsOff = 0x1A0F4, kRecords = 0x1B6D0,
                   kInstruments = 0x1B352, kSampleBase = 0x1B9BA;
constexpr uint32_t kRecord = 0x24;
constexpr int kMaxTicks = 150; // an extra voice never lasts longer than this (3 s)

// Where the game asks for an effect (the instruction that writes $414 or $418), and whose position it is: the object in
// A0, the ship (its x is at $46C) or none (menus and screens). Canonical build only.
enum Source { Object, Ship, Centre };
struct Site {
    uint32_t pc;
    uint8_t queue; // 0 = $414 (AUD2), 1 = $418 (AUD1)
    Source source;
};
constexpr Site kSites[] = {
    {0x3BD0, 0, Object}, {0x3E72, 0, Object}, {0x3F82, 0, Object},
    {0x40E0, 0, Object}, {0x428C, 0, Object}, {0x4292, 1, Object},
    {0x42D2, 0, Object}, {0x5714, 0, Object}, {0x3202, 1, Object}, // enemies and hits
    {0x4730, 0, Ship},   {0x47CA, 0, Ship},   {0x489A, 0, Ship},
    {0x4932, 0, Ship},   {0x6160, 0, Ship}, // pickups and shots
    {0x5D12, 0, Ship},   {0x5D18, 1, Ship}, // the ship blows up
    {0x63F6, 0, Centre}, {0x7996, 0, Centre}, {0x8D60, 0, Centre},
    {0x8D80, 0, Centre}, {0x8DA2, 0, Centre},
};
constexpr uint32_t kShipX = 0x46C;

// Pan at constant stereo power, including for sources beyond the screen.
void pan_of(int x, int percent, int& left, int& right) {
    const float a = (float(x) - 160.0f) / 160.0f, m = std::fabs(a);
    float p = m <= 1.0f ? 0.90f * m : 0.90f + 0.10f * std::min(1.0f, (m - 1.0f) / 0.2f);
    if (a < 0)
        p = -p;
    p *= std::clamp(percent, 0, 100) / 100.0f;
    const double th = (double(std::clamp(p, -1.0f, 1.0f)) + 1.0) * 3.14159265358979323846 / 4.0;
    left = int(std::lround(256.0 * std::cos(th)));
    right = int(std::lround(256.0 * std::sin(th)));
}

uint16_t be16(const uint8_t* p) {
    return uint16_t((p[0] << 8) | p[1]);
}
uint32_t be32(const uint8_t* p) {
    return (uint32_t(be16(p)) << 16) | be16(p + 2);
}
void put16(uint8_t* p, uint16_t v) {
    p[0] = uint8_t(v >> 8), p[1] = uint8_t(v);
}
void put32(uint8_t* p, uint32_t v) {
    put16(p, uint16_t(v >> 16)), put16(p + 2, uint16_t(v));
}
uint8_t ror1(uint8_t v, bool& carry) {
    carry = v & 1;
    return uint8_t((v >> 1) | (v << 7));
}

} // namespace

void EffectVoices::install(Machine& m, uint32_t effect_lo, bool effects_only) {
    m_ = &m;
    effects_only_ = effects_only;
    driver_ = effect_lo != kNoDriver;
    if (driver_) {
        delta_ = effect_lo - kCommand; // wraps for a lower build; the additions below wrap back
        m.add_trap(kCommand + delta_, [this](Machine& mm) { command(mm); });
        m.add_trap(kTick + delta_, [this](Machine& mm) { tick(mm); });
        m.add_trap(kEffectsOff + delta_, [this](Machine&) { stop_all(); });
        if (delta_ == 0)
            for (const Site& s : kSites)
                m.add_trap(s.pc, [this, s](Machine& mm) {
                    const uint16_t op =
                        mm.read16(s.pc); // move.w #n,abs.w or move.w d0,abs.w, else another program is loaded here
                    if (op == 0x31FC || op == 0x31C0)
                        place(mm, s.queue, s.source);
                });
    }
    set_options(opt_);
}

void EffectVoices::set_options(const Options& o) {
    const bool new_pan = opt_.pan_percent != o.pan_percent;
    opt_ = o;
    if (!m_)
        return;
    Paula& p = m_->paula;
    if (!opt_.voices16)
        stop_all();
    if (!opt_.positional || new_pan) {
        p.clear_effect_pan();
        pending_ = {};
    }
    p.set_reverb(opt_.reverb != Reverb::Off, effects_only_, opt_.room);
    for (int ch = 0; ch < 4; ++ch)
        p.set_reverb_send(ch, true);
}

void EffectVoices::place(Machine& m, int queue, int source) {
    if (!opt_.positional)
        return;
    int x = 160;
    if (source == Object)
        x = int16_t(m.read16((m.areg(0) + 0x20) & m.chip_mask));
    else if (source == Ship)
        x = int16_t(m.read16(kShipX));
    Place& pl = pending_[size_t(queue)];
    if (source == Centre)
        pl = {};
    else
        pan_of(x, opt_.pan_percent, pl.left, pl.right);
    if (log_)
        std::fprintf(log_, "%u site %06X x %d pan %d %d\n", m.frame, m.pc(), x, pl.left, pl.right);
}

// An effect with an end of its own: a duration, or an envelope that reaches its 0 (a negative byte holds it for ever).
bool EffectVoices::ends(Machine& m, const std::array<uint8_t, 0x24>& r) const {
    if (r[0x12])
        return true;
    if (r[0x15])
        return false; // a looping instrument: it stops when something replaces it, so it is not doubled
    uint32_t env = be32(&r[0x1C]);
    for (int i = 0; i < 256; ++i) {
        const uint8_t v = m.read8((env + uint32_t(i)) & m.chip_mask);
        if (v == 0)
            return true;
        if (v & 0x80)
            return false;
    }
    return false;
}

void EffectVoices::command(Machine& m) {
    if (m.read16(kCommand + delta_) != 0x08F9)
        return; // the shop and ending modules have their own driver elsewhere
    const uint16_t d0 = uint16_t(m.dreg(0) & 0x3FF);
    const int ch = d0 >> 8;
    Paula& p = m.paula;
    if (opt_.voices16) {
        std::array<uint8_t, 0x24> rec{};
        const uint32_t at = kRecords + delta_ + uint32_t(ch) * kRecord;
        for (uint32_t i = 0; i < kRecord; ++i)
            rec[i] = m.read8((at + i) & m.chip_mask);
        if (rec[0x1A] && p.channel_source(ch) == AudioSource::Effect && ends(m, rec)) {
            const int v = p.extra_from_channel(ch);
            if (v >= 0) {
                spill_[size_t(v)] = {true, 0, rec};
                ticked_ = m.frame;
                ++kept_;
            }
        }
    }
    const int queue = ch == 2 ? 0 : 1;
    if (opt_.positional) {
        p.set_effect_pan(ch, pending_[size_t(queue)].left, pending_[size_t(queue)].right);
        pending_[size_t(queue)] = {};
    }
    if (log_)
        std::fprintf(log_, "%u command %03X kept %u\n", m.frame, d0, kept_);
}

// One tick of the driver ($1B5A2) on the record of a cut effect.
bool EffectVoices::tick_record(Machine& m, int v) {
    Spill& s = spill_[size_t(v)];
    uint8_t* r = s.rec.data();
    Paula& p = m.paula;
    const auto rd16 = [&m](uint32_t a) { return m.read16(a & m.chip_mask); };
    const auto rd32 = [&](uint32_t a) { return (uint32_t(rd16(a)) << 16) | rd16(a + 2); };
    if (r[0x12] && --r[0x12] == 0)
        return false;
    if (r[0x15]) { // a module instrument: its period slides
        const uint32_t ins = kInstruments + delta_ + uint32_t(r[0x15] & 0x7F) * 16;
        uint16_t per = be16(r + 0x22);
        const uint16_t slide = rd16(ins + 0xE);
        if (slide) {
            per = uint16_t(per + slide);
            if (int16_t(per) < 0x7C)
                return false;
            put16(r + 0x22, per);
        }
        p.extra_set_period(v, per);
        return true;
    }
    if (r[0x0F] && --r[0x19] == 0) {
        r[0x19] = r[0x0F];
        uint32_t both = be32(r + 4);
        bool carry;
        r[0x10] = ror1(r[0x10], carry);
        if (!carry)
            both = (both << 16) | (both >> 16);
        put16(r + 8, uint16_t(be16(r + 8) + uint16_t(both)));
    }
    put16(r + 8, uint16_t(be16(r + 8) + be16(r)));
    if (r[0x0E] && --r[0x18] == 0) {
        r[0x18] = r[0x0E];
        put16(r + 8, be16(r + 2));
    }
    if (--r[0x1B] == 0) {
        r[0x1B] = r[0x13];
        const uint32_t env = be32(r + 0x1C);
        const uint8_t vol = m.read8(env & m.chip_mask);
        if (vol == 0)
            return false;
        if (!(vol & 0x80)) {
            put32(r + 0x1C, env + 1);
            p.extra_set_volume(v, vol);
        }
    }
    p.extra_set_period(v, uint16_t(std::max<int>(int16_t(be16(r + 8)), 0x7C)));
    uint32_t offs = be32(r + 0xA);
    bool carry;
    r[0x11] = ror1(r[0x11], carry);
    if (!carry)
        offs = (offs << 16) | (offs >> 16);
    p.extra_set_buffer(v, rd32(kSampleBase + delta_) + uint32_t(int32_t(int16_t(uint16_t(offs)))));
    return true;
}

void EffectVoices::tick(Machine& m) {
    if (m.read16(kTick + delta_) != 0x43FA)
        return;
    ticked_ = m.frame;
    for (int v = 0; v < Paula::kExtraVoices; ++v) {
        Spill& s = spill_[size_t(v)];
        if (!s.on)
            continue;
        if (!m.paula.extra_active(v) || ++s.age > kMaxTicks || !tick_record(m, v)) {
            s.on = false;
            m.paula.extra_stop(v);
        }
    }
}

void EffectVoices::after_frame() {
    // Another driver took over (shop, ending) or the effects stopped being ticked: no extra voice is left droning.
    if (m_ && m_->frame > ticked_ + 5)
        stop_all();
}

void EffectVoices::stop_all() {
    if (!m_)
        return;
    for (Spill& s : spill_)
        s.on = false;
    m_->paula.extra_stop_all();
}

void EffectVoices::reset() {
    stop_all();
    pending_ = {};
    ticked_ = m_ ? m_->frame : 0;
    if (m_) {
        m_->paula.clear_effect_pan();
        m_->paula.set_reverb(opt_.reverb != Reverb::Off, effects_only_);
    }
}

} // namespace x2::audio
