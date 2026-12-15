// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 the xenon2-recomp authors
// The sound effects of the disk release, with what our Gods port adds to them. None of it changes the machine: the
// traps only read, and everything happens in Paula's output mix.
//
//  - 16 voices: the game plays its effects on AUD1 and AUD2 and a new one always cuts the one there. The cut effect
//  carries on in
//    an extra voice (audio/paula.h), driven like the game drives it: this file repeats the driver's per-tick work
//    (duration, pitch slides, volume envelope) on a copy of the effect's record.
//  - Positional sound: each effect is panned and attenuated by the screen position of whatever asked for it.
//  - Reverb: a large stone room on the effects (audio/reverb.h), the ship's own shots included.
//
// The driver (docs/re-notes/audio-notes.md): commands $414/$418 -> sound_command $1B26A (high byte = channel), one
// record of $24 bytes per channel at $1B6D0, tick $1B540. The 1762 compilation has the same code $5DE lower
// (modern/layout.cpp).
#pragma once
#include "audio/paula.h"

#include <array>
#include <cstdint>
#include <cstdio>

namespace x2 {

class Machine;

namespace audio {

enum class Reverb { Off, On };

class EffectVoices {
public:
    struct Options {
        bool voices16 = false;
        bool positional = false;
        Reverb reverb = Reverb::Off;
        int pan_percent = 100;
        RoomSettings room;
        bool any() const { return voices16 || positional || reverb != Reverb::Off; }
    };

    // `effect_lo`: the driver's sound_command entry (AudioLayout::effect_lo), kNoDriver if the build's is not mapped:
    // only the reverb works then, on everything Paula plays if `effects_only` (the CDTV release).
    static constexpr uint32_t kNoDriver = 0xFFFFFFFFu;
    void install(Machine& m, uint32_t effect_lo, bool effects_only);
    void set_options(const Options& o); // at any time
    const Options& options() const { return opt_; }
    void after_frame(); // once per emulated frame
    void reset();       // after a state load or restart

    void set_log(std::FILE* f) { log_ = f; } // one line per effect command (X2_SFX_LOG)
    uint32_t cut_effects_kept() const { return kept_; }

private:
    struct Spill {
        bool on = false;
        int age = 0;
        std::array<uint8_t, 0x24> rec{};
    };
    void command(Machine& m);
    void tick(Machine& m);
    bool tick_record(Machine& m, int v); // false: the effect is over
    bool ends(Machine& m, const std::array<uint8_t, 0x24>& rec) const;
    void place(Machine& m, int queue, int source);
    void stop_all();

    Machine* m_ = nullptr;
    Options opt_;
    uint32_t delta_ = 0; // added to the canonical addresses
    bool driver_ = false, effects_only_ = false;
    std::array<Spill, Paula::kExtraVoices> spill_{};
    struct Place {
        int left = 181, right = 181; // centre
    };
    std::array<Place, 2> pending_{}; // what the two command queues ($414, $418) were last asked from
    uint32_t frame_ = 0, ticked_ = 0;
    uint32_t kept_ = 0;
    std::FILE* log_ = nullptr;
};

} // namespace audio
} // namespace x2
