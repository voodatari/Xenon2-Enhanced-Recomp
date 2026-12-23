// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 the xenon2-recomp authors
#include "cdtv/cdtv_music.h"

#include "machine.h"

#include "cpu/m68k.h"

#include <algorithm>

namespace x2::cdtv {

bool parse_music_source(const std::string& s, MusicSource& out) {
    if (s == "amiga")
        out = MusicSource::Amiga;
    else if (s == "cdtv")
        out = MusicSource::Cdtv;
    else if (s == "mix")
        out = MusicSource::Mix;
    else if (s == "mp3")
        out = MusicSource::Mp3;
    else
        return false;
    return true;
}

const char* music_source_name(MusicSource s) {
    switch (s) {
        case MusicSource::Amiga:
            return "amiga";
        case MusicSource::Cdtv:
            return "cdtv";
        case MusicSource::Mix:
            return "mix";
        case MusicSource::Mp3:
            return "mp3";
    }
    return "?";
}

bool parse_pause_mode(const std::string& s, PauseMode& out) {
    if (s == "keep")
        out = PauseMode::Keep;
    else if (s == "duck")
        out = PauseMode::Duck;
    else if (s == "stop")
        out = PauseMode::Stop;
    else
        return false;
    return true;
}

const char* pause_mode_name(PauseMode m) {
    switch (m) {
        case PauseMode::Keep:
            return "keep";
        case PauseMode::Duck:
            return "duck";
        case PauseMode::Stop:
            return "stop";
    }
    return "?";
}

const char* track_title(int track) {
    static const char* const titles[12] = {
        "Megablast (Xenon II Mix)",
        "Megablast (Instrumental)",
        "Megablast",
        "Megablast (Hip Hop on Precinct 13)",
        "Megablast (Original Rap feat. Merlin)",
        "Megablast (Rap feat. Merlin)",
        "Desire Throughout the Entire World",
        "Doin the Do",
        "Theme from S-Express",
        "Nothing to Lose",
        "Boos Booming",
        "Oochy Koochy",
    };
    return track >= 2 && track <= 13 ? titles[track - 2] : "";
}

audio::CdtvRole cdtv_caller_role(uint32_t caller) {
    caller &= 0xFFFFFF;
    if (std::find(kCdtvTitleCallers.begin(), kCdtvTitleCallers.end(), caller) != kCdtvTitleCallers.end())
        return audio::CdtvRole::Title;
    if (std::find(kCdtvLevelCallers.begin(), kCdtvLevelCallers.end(), caller) != kCdtvLevelCallers.end())
        return audio::CdtvRole::Level;
    return audio::CdtvRole::Other;
}

void CdtvMusic::set_soundtrack(std::shared_ptr<const audio::Soundtrack> lib) {
    soundtrack_ = std::move(lib);
    ost_seen_ = !ost_active(); // after_frame decides the current cue again
}

audio::MusicChoice CdtvMusic::shop_choice() {
    return ost_active() ? soundtrack_->choose({"shop"}) : audio::MusicChoice{};
}

audio::MusicChoice CdtvMusic::choose(const Moment& mo) {
    ost_seen_ = ost_active();
    one_level_tune_seen_ = one_level_tune_;
    if (!ost_seen_)
        return {};
    std::vector<std::string> names =
        game_mode_ ? audio::cdtv_slot_names(mo.role, mo.level, mo.track) : audio::disk_slot_names(mo.slot);
    if (mo.boss)
        names.insert(names.begin(), "boss" + std::to_string(mo.slot));
    if (one_level_tune_ && std::find(names.begin(), names.end(), "level") != names.end())
        names = {"level"};
    return soundtrack_->choose(names);
}

void CdtvMusic::start_intro(Machine& m) {
    m_ = &m;
    intro_on_screen_ = true;
    intro_active_ = false;
    m.paula.set_writer_query([] { return AudioSource::Music; }); // install() replaces this when the game starts
    if (ost_active() && soundtrack_->has("intro")) {
        pending_.push_back({m.paula.frames_out(), Cue::Play, 0, soundtrack_->choose({"intro"}), false});
        intro_active_ = true;
    }
    apply_gains();
}

void CdtvMusic::end_intro() {
    reset();
}

void CdtvMusic::start_disk_title(Machine& m) {
    if (game_mode_ || !ost_active())
        return;
    Moment title;
    title.track = map_.track[0];
    const auto choice = choose(title);
    if (choice.kind != audio::MusicChoice::Original)
        queue_play(m, title, false, "intro-end", 0, &choice);
}

void CdtvMusic::queue_play(Machine& m, const Moment& mo, bool again, const char* what, uint32_t caller,
                           const audio::MusicChoice* decided) {
    if (intro_on_screen_ && mo.slot != -2)
        return;
    last_ = mo;
    last_.valid = true;
    Cue c{m.paula.frames_out(), Cue::Play, mo.track, {}, again};
    if (!again)
        c.choice = decided ? *decided : choose(mo);
    if (from_loop_ && c.choice.kind == audio::MusicChoice::Track && c.choice.spec &&
        c.choice.spec->loop_start < c.choice.spec->loop_end) {
        auto spec = std::make_shared<audio::StreamSpec>(*c.choice.spec);
        spec->start = spec->loop_start;
        c.choice.spec = std::move(spec);
    }
    if (!again) {
        // The tracker is muted from the cue itself (this runs inside the emulation, at the driver's entry), so none of
        // the original tune reaches the mix.
        const bool owns = c.choice.kind != audio::MusicChoice::Original;
        if (owns != pack_owns_) {
            pack_owns_ = owns;
            apply_gains();
        }
    }
    pending_.push_back(std::move(c));
    ++cues_;
    if (log_) {
        const char* kind = pending_.back().choice.kind == audio::MusicChoice::Track    ? " ost:"
                           : pending_.back().choice.kind == audio::MusicChoice::Silent ? " mute:"
                                                                                       : "";
        std::fprintf(log_, "%u %d %s %d %06X%s%s\n", m.frame, m.line, what, mo.track, caller, kind,
                     pending_.back().choice.kind == audio::MusicChoice::Original ? ""
                                                                                 : pending_.back().choice.slot.c_str());
    }
}

void CdtvMusic::install(Machine& m) {
    m_ = &m;
    auto cue = [this](Machine& mm, Cue::Kind kind, int track, const char* what, uint32_t caller) {
        pending_.push_back({mm.paula.frames_out(), kind, track, {}, false});
        ++cues_;
        if (log_)
            std::fprintf(log_, "%u %d %s %d %06X\n", mm.frame, mm.line, what, track, caller);
    };
    m.add_trap(kMusicInit, [this](Machine& mm) {
        if (intro_on_screen_)
            return;
        const uint32_t caller = mm.read32(mm.areg(7)) & 0xFFFFFF;
        int slot = 0;
        if (caller != kTitleReturn) {
            const int level = mm.read16(kLevelWord);
            slot = level >= 1 && level <= 5 ? level : 1;
        }
        if (slot == 0 && continuous_disk_title_ && ost_active() && last_.valid && last_.slot == 0 && pack_owns_)
            return;
        Moment mo;
        mo.track = map_.track[size_t(slot)];
        mo.slot = slot;
        queue_play(mm, mo, false, slot ? "level" : "title", caller);
    });
    m.add_trap(kMusicStop, [this, cue](Machine& mm) {
        const uint32_t caller = mm.read32(mm.areg(7)) & 0xFFFFFF;
        if (caller == kInitInternalStop || intro_on_screen_)
            return;
        // The native tracker stops on leaving the title and while loading the
        // level. The replacement title spans both until GET READY starts.
        if (continuous_disk_title_ && ost_active() && last_.valid && last_.slot <= 0 && pack_slot_ == "title")
            return;
        if (ost_active() && caller == 0x8678) { // the title is leaving for the SELECT menu
            Moment menu;
            menu.slot = -1;
            const auto choice = choose(menu);
            if (choice.kind != audio::MusicChoice::Original) {
                if (continuous_disk_title_ && last_.valid && last_.slot == 0 && pack_slot_ == choice.slot)
                    return;
                queue_play(mm, menu, false, "menu", caller, &choice);
                return;
            }
        }
        cue(mm, Cue::Stop, 0, "stop", caller);
        last_.valid = false; // no tune to decide again when the music is switched (the shop, the select menu)
    });
    if (m.read32(0x8514) == 0x6100FA4E) {
        m.add_trap(0x8514, [this](Machine& mm) {
            if (!continuous_disk_title_ || !ost_active() || !last_.valid || pack_slot_ != "title" ||
                mm.areg(1) != 0x8836)
                return;
            constexpr int fade_ms = 1000;
            pending_.push_back({mm.paula.frames_out(), Cue::Stop, 0, {}, false, fade_ms});
            last_.valid = false;
            ++cues_;
            if (log_)
                std::fprintf(log_, "%u %d get-ready-fade 0 008514\n", mm.frame, mm.line);
        });
    }
    m.add_trap(kPauseEnter, [this, cue](Machine& mm) {
        if (!intro_on_screen_)
            cue(mm, Cue::Pause, 0, "pause", 0);
    });
    m.add_trap(kPauseLeave, [this, cue](Machine& mm) {
        if (!intro_on_screen_)
            cue(mm, Cue::Resume, 0, "resume", 0);
    });
    // Writer of each AUDxLC write, by the address of the writing instruction (M68K_REG_PPC, which the
    // translated code keeps as the interpreter does): the effect code of the resident driver, its music code, or
    // whatever driver ($2090) currently points at (the shop/ending module's own driver counts as effects).
    m.paula.set_writer_query([this]() {
        const uint32_t pc = cpu::cpu.ppc & 0xFFFFFF;
        if (pc >= tags_.effect_lo && pc < tags_.effect_hi && pc != tags_.music_restore)
            return AudioSource::Effect;
        if (pc >= tags_.music_lo && pc < tags_.effect_hi)
            return AudioSource::Music;
        const uint32_t driver = m_->read32(tags_.music_ptr);
        if (shop_on_ && driver == 0x6477C && m_->read32(0x649C6) == 0x08F90001) {
            // This module has its own effect driver. $64C4E gives the
            // channel back to the tune when an effect ends.
            if (pc >= 0x649C6 && pc < 0x64D4C && pc != 0x64C4E)
                return AudioSource::Effect;
        }
        if (driver == tags_.music_tick || shop_on_)
            return AudioSource::Music;
        return AudioSource::Effect;
    });
    apply_gains();
}

void CdtvMusic::attach_game(Machine& m) {
    m_ = &m;
    game_mode_ = true;
    player_.set_self_loop(false); // the game's own poll (cdtv_game.cpp) decides when a finished track starts again
    apply_gains();
}

void CdtvMusic::cue_play(Machine& m, int track, uint32_t caller) {
    Moment mo;
    mo.track = track;
    mo.role = cdtv_caller_role(caller);
    mo.level = m.read16(kCdtvLevelWord);
    queue_play(m, mo, false, "play", caller);
}

void CdtvMusic::cue_stop(Machine& m, uint32_t caller) {
    pending_.push_back({m.paula.frames_out(), Cue::Stop, 0, {}, false});
    ++cues_;
    if (log_)
        std::fprintf(log_, "%u %d stop 0 %06X\n", m.frame, m.line, caller);
}

bool CdtvMusic::cue_poll(Machine& m, int track, uint32_t caller) {
    if (!pending_.empty() || (effective_source() == MusicSource::Amiga && !pack_voice_) || wanted_ != track ||
        !player_.finished())
        return false;
    pending_.push_back({m.paula.frames_out(), Cue::Play, track, {}, true});
    ++cues_;
    ++restarts_;
    if (log_)
        std::fprintf(log_, "%u %d again %d %06X\n", m.frame, m.line, track, caller);
    return true;
}

void CdtvMusic::set_game_volume(int percent) {
    game_volume_ = std::clamp(percent, 0, 100);
    apply_gains();
}

void CdtvMusic::warn_no_disc() {
    if (warned_ || source_ == MusicSource::Amiga || source_ == MusicSource::Mp3 || disc_)
        return;
    warned_ = true;
    if (game_mode_) {
        std::fprintf(stderr,
                     "x2recomp: no CDTV disc audio: the music will be silent (import the disc with --import PATH, or "
                     "--import-cdtv PATH for the audio only, or give --cdtv PATH)\n");
        return;
    }
    std::fprintf(stderr,
                 "x2recomp: --music %s: no CDTV disc audio (import it with --import-cdtv PATH or give --cdtv PATH); "
                 "using the Amiga music\n",
                 music_source_name(source_));
}

void CdtvMusic::apply_gains() {
    if (!m_)
        return;
    if (game_mode_) {
        // The CDTV release: the CD is the music and Paula carries only effects and speech, so Paula's gains and the
        // protect-music voices (a tracker-music feature) stay as they are.
        player_.set_volume(music_volume_ * game_volume_ / 100);
        return;
    }
    const MusicSource s = effective_source();
    // A pack slot that owns the music silences the tracker as the CD does, and has no tracker voice to protect either.
    // The MP3 soundtrack replaces the tracker everywhere, including the shop/ending module (which the soundtrack's
    // `shop` slot either covers or leaves silent; its effects keep playing).
    const bool tracker_off = s == MusicSource::Cdtv || (intro_on_screen_ ? intro_active_ : pack_owns_ && ost_active());
    m_->paula.set_source_gains(tracker_off ? 0 : music_volume_ * 256 / 100, sfx_volume_ * 256 / 100);
    player_.set_volume(music_volume_);
    // With the CD as the only music there is no tracker voice to protect, so protect is a complete no-op
    // there: its output headroom must not quieten the CD either.
    const bool protect = protect_ && !tracker_off;
    m_->paula.set_protect_music(protect, MusicShadow{kMusicShadow, kMusicShadowStride});
}

void CdtvMusic::set_source(MusicSource s) {
    const bool was_cd = effective_source() != MusicSource::Amiga;
    source_ = s;
    ost_on_ = s == MusicSource::Mp3; // after_frame decides the current cue again when this changes
    warn_no_disc();
    const bool is_cd = effective_source() != MusicSource::Amiga;
    if (is_cd && !was_cd && wanted_ && !pack_owns_)
        player_.play(disc_->track(wanted_), wanted_); // switched on mid-tune
    if (!is_cd && was_cd && !pack_voice_)
        player_.stop();
    apply_gains();
}

void CdtvMusic::set_volumes(int music_percent, int sfx_percent) {
    music_volume_ = std::clamp(music_percent, 0, 100);
    sfx_volume_ = std::clamp(sfx_percent, 0, 100);
    apply_gains();
}

void CdtvMusic::set_protect_music(bool on) {
    protect_ = on;
    apply_gains();
}

void CdtvMusic::apply(const Cue& c) {
    const bool cd = effective_source() != MusicSource::Amiga;
    using audio::MusicChoice;
    switch (c.kind) {
        case Cue::Play:
            wanted_ = c.track;
            if (c.again && pack_voice_) { // a finished pack track the game starts again (the Game loop rule)
                player_.restart();
            } else if (c.choice.kind == MusicChoice::Track) {
                player_.play(c.choice.spec, c.track > 0 ? c.track : 1);
                pack_voice_ = true;
                pack_slot_ = c.choice.slot;
            } else if (c.choice.kind == MusicChoice::Silent) {
                if (cd || pack_voice_)
                    player_.stop();
                pack_voice_ = false;
                pack_slot_ = c.choice.slot;
            } else {
                const bool was_pack = pack_voice_;
                pack_voice_ = false;
                pack_slot_.clear();
                if (cd)
                    player_.play(disc_->track(c.track), c.track); // the CDTV game always restarts the track
                else if (was_pack)
                    player_.stop();
            }
            break;
        case Cue::Stop:
            wanted_ = 0;
            if (cd || pack_voice_)
                player_.stop(c.fade_ms);
            pack_voice_ = false;
            pack_slot_.clear();
            break;
        case Cue::Pause:
        case Cue::Resume:
            paused_ = c.kind == Cue::Pause;
            player_.set_game_paused(paused_);
            break;
    }
}

void CdtvMusic::after_frame(Machine& m) {
    std::vector<int16_t>& out = m.paula.output();
    const uint64_t end = m.paula.frames_out();
    const uint64_t begin = std::max<uint64_t>(mixed_, end - std::min<uint64_t>(end, out.size() / 2));
    const uint64_t buf_first = end - out.size() / 2;
    const bool cd = effective_source() != MusicSource::Amiga;
    check_boss(m);
    // The shop's own track: while the shop/ending module's driver is installed, after the game's first cue.
    if (!game_mode_ && !intro_on_screen_) {
        const uint32_t ptr = m.read32(tags_.music_ptr);
        audio::MusicChoice shop;
        if (cues_ > 0 && ptr != tags_.music_tick && ptr != 0)
            shop = shop_choice();
        const bool want = shop.kind != audio::MusicChoice::Original;
        if (want != shop_on_) {
            shop_on_ = want;
            const bool play_pending =
                std::any_of(pending_.begin(), pending_.end(), [](const Cue& p) { return p.kind == Cue::Play; });
            Cue c{m.paula.frames_out(), Cue::Stop, 0, {}, false};
            if (want) {
                c.kind = Cue::Play;
                shop_slot_ = shop.slot;
                c.choice = std::move(shop);
                pending_.push_back(std::move(c));
                owned_before_shop_ = pack_owns_;
                if (!pack_owns_) {
                    pack_owns_ = true;
                    apply_gains();
                }
            } else if (!play_pending) { // a level cue in this frame replaces the track by itself
                if (pack_slot_ == shop_slot_)
                    pending_.push_back(std::move(c));
                if (pack_owns_ != owned_before_shop_) {
                    pack_owns_ = owned_before_shop_;
                    apply_gains();
                }
            }
            if (log_)
                std::fprintf(log_, "%u %d %s 0 000000\n", m.frame, m.line, want ? "shop-music" : "shop-music-end");
        }
    }
    if (last_.valid && (ost_active() != ost_seen_ || (ost_active() && one_level_tune_ != one_level_tune_seen_))) {
        const Moment mo = last_;
        const bool owned = pack_owns_;
        const audio::MusicChoice ch = choose(mo); // also records the new state
        // The level tune switched while that slot plays already (a level without a file of its own) goes on.
        const bool same = owned && ch.kind == audio::MusicChoice::Track && ch.slot == pack_slot_;
        if (!same && (owned || ch.kind != audio::MusicChoice::Original))
            queue_play(m, mo, false, "refresh", 0, &ch);
    }
    uint64_t at = begin;
    auto render_to = [&](uint64_t to) {
        // The CD, or a pack track (and whatever of either is still fading out); idle otherwise, as it always was.
        if ((cd || !player_.idle()) && to > at)
            player_.render(&out[size_t(at - buf_first) * 2], size_t(to - at));
        at = std::max(at, to);
    };
    for (size_t i = 0; i < pending_.size(); ++i) {
        const Cue& c = pending_[i];
        render_to(std::clamp(c.at, begin, end));
        apply(c);
    }
    pending_.clear();
    from_loop_ = false;
    render_to(end);
    mixed_ = end;
    player_.tick();
}

void CdtvMusic::render_alone(int16_t* out, size_t n) {
    std::fill(out, out + n * 2, int16_t(0));
    if (effective_source() != MusicSource::Amiga || !player_.idle())
        player_.render(out, n);
    player_.tick();
}

void CdtvMusic::check_boss(Machine& m) {
    if (game_mode_ || !ost_active() || one_level_tune_ || !last_.valid || last_.boss || last_.slot < 1 ||
        last_.slot > 5 || !m.read16(0xCCA) || m.read16(kLevelWord) != last_.slot ||
        m.read32(tags_.music_ptr) != tags_.music_tick || m.read8(0xA07) || m.read16(0xCD0) > 0x140)
        return;
    const auto name = "boss" + std::to_string(last_.slot);
    if (!soundtrack_->has(name))
        return;

    bool entered = false;
    if (last_.slot == 3) {
        // The level module itself switches to its twin-boss routine at this scroll position.
        entered = m.read32(0x55218) == 0x0C7800D0 && m.read16(0x5521C) == 0x0CD0 && int16_t(m.read16(0xCD0)) <= 0xD0;
    } else if (last_.slot == 4) {
        // The level-four arena keeps its head above the playable area at entry.
        // The level module's eye-counter initialiser identifies this layout.
        entered = m.read32(0x56012) == 0x31FC0002 && m.read16(0x56016) == 0x0D6E && m.read16(0xCD0) <= 0xB0;
    } else {
        // Hit callbacks of the boss objects in the disk level modules. Their
        // records may exist well before the arena.
        constexpr uint32_t handlers[][2] = {{0x561DA, 0}, {0x5685A, 0}, {0, 0}, {0, 0}, {0x561D2, 0x562A6}};
        const auto& wanted = handlers[last_.slot - 1];
        uint32_t object = m.read32(0xB4C) & m.chip_mask;
        for (int i = 0; i < 256 && object && object <= m.chip_mask - 0x26 && m.read16(object) != 0; ++i) {
            const uint32_t hit = m.read32(object + 0xA);
            const int y = int16_t(m.read16(object + 0x24));
            if (hit && (hit == wanted[0] || hit == wanted[1]) && y >= 0 && y < 192) {
                entered = true;
                break;
            }
            object = m.read32(object + 0x12) & m.chip_mask;
        }
    }
    if (!entered)
        return;
    Moment boss = last_;
    boss.boss = true;
    auto choice = choose(boss);
    if (choice.slot == name)
        queue_play(m, boss, false, "boss", 0, &choice);
}

void CdtvMusic::state_loaded(Machine& m, bool in_level) {
    reset();
    if (game_mode_)
        return;
    cues_ = std::max<uint32_t>(cues_, 1); // the game has had its music: the shop's track may start
    // The resident driver is installed and its "playing" flag is set.
    constexpr uint32_t playing = kMusicInit + 0x5F0;
    if (m.read32(tags_.music_ptr) != tags_.music_tick || !m.read8(playing))
        return;
    const int level = m.read16(kLevelWord);
    Moment mo;
    mo.slot = in_level ? (level >= 1 && level <= 5 ? level : 1) : 0;
    mo.track = map_.track[size_t(mo.slot)];
    from_loop_ = true;
    queue_play(m, mo, false, "state", 0);
}

void CdtvMusic::reset() {
    pending_.clear();
    from_loop_ = false;
    shop_on_ = false;
    wanted_ = 0;
    last_ = Moment();
    const bool restore_gains = pack_owns_ || intro_on_screen_;
    intro_active_ = intro_on_screen_ = false;
    pack_voice_ = false;
    pack_slot_.clear();
    pack_owns_ = false;
    if (restore_gains)
        apply_gains();
    paused_ = false;
    player_.set_game_paused(false);
    player_.stop();
}

} // namespace x2::cdtv
