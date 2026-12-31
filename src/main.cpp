// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 the xenon2-recomp authors
// Xenon 2 Megablast (Amiga): the machine model and the game's code translated to native on this PC, in an SDL3
// window, or headless for checks against recorded replays.
#include "audio/effect_voices.h"
#include "audio/sdl_audio.h"
#include "audio/wav_writer.h"
#include "boot.h"
#include "crash_log.h"
#include "cdtv/cdtv_music.h"
#include "import/cdtv_game.h"
#include "cli.h"
#include "disk_shim.h"
#include "frame_delay.h"
#include "gfx/image_io.h"
#include "gfx/pacer.h"
#include "gfx/sdl_display.h"
#include "gfx/video.h"
#include "import/importer.h"
#include "import/sha1.h"
#include "import/variants.h"
#include "input/input.h"
#include "machine.h"
#include "menu.h"
#include "modern/layout.h"
#include "modern/present.h"
#include "persist.h"
#include "recomp/recomp.h"
#include "retail_protection.h"
#include "settings.h"
#include "soundtrack.h"
#include "twoplayer.h"
#include "startup.h"
#include "states.h"
#include "version.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#ifndef _WIN32
#include <unistd.h> // access(): is the folder beside the program writable
#endif

#ifndef X2_VERSION
#define X2_VERSION "unknown"
#endif

namespace {

namespace fs = std::filesystem;
using x2::cli::InputEvent;
using x2::cli::Options;

constexpr int kW = x2::Video::kFbWidth, kH = x2::Video::kFbHeight;
constexpr int kFastCpuMult = 8; // 8 x 7.09 MHz: the game's own waits are skipped, so only real work costs host time
constexpr uint16_t kEnergyFull = 0x27;
constexpr int kMaxCredits = 9;
// The disk's intro program (import/retail.h), loaded at $400 before the game: its stack, and the address it leaves by
// (the game loader it would run next).
constexpr uint32_t kIntroSp = 0x64E52, kIntroExit = 0x64194, kIntroWait = 0x1418;

x2::modern::ZoomMode zoom_mode(const std::string& name) {
    return name == "original" ? x2::modern::ZoomMode::Original
           : name == "native" ? x2::modern::ZoomMode::Native
                              : x2::modern::ZoomMode::Smooth;
}

// Where everything the program writes goes, ending in a separator: the program is portable, so without --data-dir or
// RecompLauncher it is recompdata next to it (the folder the launcher uses too). Nothing is kept per user.
std::string user_data_dir(const Options& o) {
    if (!o.data_dir.empty())
        return o.data_dir + "/";
    if (const char* root = SDL_getenv("RECOMPLAUNCHER_DATA"); root && *root)
        return std::string(root) + "/";
#ifdef _WIN32
    const char* base = SDL_GetBasePath();
    return std::string(base ? base : "") + "recompdata/";
#else
    // A Mac app is not written into (that would break its signature), and an AppImage started on its own is mounted
    // read-only: there the system's own folder for the player's data is used.
    const std::string base = SDL_GetBasePath() ? SDL_GetBasePath() : "";
    bool own_folder = base.find(".app/Contents/") == std::string::npos;
    if (own_folder) {
        std::error_code ec;
        fs::create_directories(fs::path(base + "recompdata"), ec);
        own_folder = !ec && access((base + "recompdata").c_str(), W_OK) == 0;
    }
    if (own_folder)
        return base + "recompdata/";
    char* pref = SDL_GetPrefPath(nullptr, "Xenon2-Enhanced-Recomp");
    const std::string dir = pref ? pref : base + "recompdata/";
    SDL_free(pref);
    return dir;
#endif
}

// The music folders, the later ones over the earlier: next to the program, then the player's.
std::vector<std::string> music_dirs(const Options& o) {
    std::vector<std::string> dirs;
    if (const char* base = SDL_GetBasePath())
        dirs.push_back(std::string(base) + "music");
    if (const std::string data = user_data_dir(o); !data.empty())
        dirs.push_back(data + "music");
    return dirs;
}

// music/introspeed.txt: how much faster the first part of the intro (before the Xenon 2 logo and the two side logos)
// runs with the MP3 soundtrack, so that the logos meet the music. A later folder's file replaces an earlier one's.
// 1 keeps the original speed. The number may have a comment after #.
double read_intro_speed(const std::vector<std::string>& dirs) {
    double speed = 1.0;
    for (const std::string& dir : dirs) {
        std::ifstream in(fs::path(dir + "/introspeed.txt"));
        std::string line;
        while (std::getline(in, line)) {
            if (line.starts_with("\xEF\xBB\xBF"))
                line.erase(0, 3);
            line = line.substr(0, line.find('#'));
            line.erase(0, line.find_first_not_of(" \t\r"));
            if (line.empty())
                continue;
            char* end = nullptr;
            const double v = std::strtod(line.c_str(), &end); // the C locale: a decimal point
            while (end && (*end == ' ' || *end == '\t' || *end == '\r'))
                ++end;
            if (end != line.c_str() && end && !*end && std::isfinite(v) && v > 0.0)
                speed = std::clamp(v, 0.25, 4.0);
            break;
        }
    }
    return speed;
}
constexpr uint32_t kIntroFirstPart = 1280; // emulated frames of the intro before the Xenon 2 logo appears

// The player's disks left in the folder "originals" (beside the program, or in the data folder) are imported without
// asking. False when there is none or they are not a game this program knows.
bool import_originals(const std::string& data, const std::string& assets) {
    std::vector<std::string> dirs;
    if (const char* base = SDL_GetBasePath())
        dirs.push_back(std::string(base) + "originals");
    dirs.push_back(data + "originals");
    for (const std::string& dir : dirs) {
        std::vector<std::string> files;
        std::error_code ec;
        for (auto it = fs::recursive_directory_iterator(fs::path(dir), ec);
             !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
            std::string ext = it->path().extension().string();
            for (char& ch : ext)
                ch = char(std::tolower(static_cast<unsigned char>(ch)));
            if (it->is_regular_file(ec) && ext != ".txt" && ext != ".md")
                files.push_back(it->path().string());
        }
        if (files.empty())
            continue;
        std::sort(files.begin(), files.end());
        const auto result = x2::import::import_paths(files);
        for (const auto& item : result.messages)
            std::printf("%s\n", x2::import::format_message(item).c_str());
        std::string why;
        if (result.status == x2::import::Status::Ok && x2::import::write_assets(assets, result, why)) {
            std::printf("imported the disks from %s\n", dir.c_str());
            return true;
        }
    }
    return false;
}

bool import_mp3(const Options& o, const std::string& path, std::string& msg) {
    std::string ref;
    for (const std::string& d : music_dirs(o))
        if (fs::exists(d + "/ost.ref")) {
            ref = d + "/ost.ref";
            break;
        }
    return x2::audio::import_soundtrack(path, ref, user_data_dir(o) + "music", msg);
}

// The player's Megablast is in one of the music folders, under either of its names or as the cut copy.
bool has_megablast(const Options& o) {
    for (const std::string& d : music_dirs(o))
        for (const char* name : {"01-Megablast.mp3", "01-Megablast.wav", "ost.mp3"})
            if (fs::exists(fs::path(d) / name))
                return true;
    return false;
}

std::vector<uint8_t> read_bytes(const std::string& path) {
    std::ifstream in(fs::path(path), std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// Hard reset: stop DMA and interrupts, reload the image and restart the CPU at $400, as at power-on.
void reset_machine(x2::Machine& m, const x2::GameAssets& assets) {
    m.custom_write(x2::reg::DMACON, 0x7FFF);
    m.custom_write(x2::reg::INTENA, 0x7FFF);
    m.custom_write(x2::reg::INTREQ, 0x7FFF);
    x2::boot_game(m, assets);
}

void error_box(const std::string& text) {
    std::fprintf(stderr, "%s\n", text.c_str());
    if (!SDL_getenv("X2_HIDDEN"))
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Xenon 2 Megablast: Enhanced Recomp", text.c_str(), nullptr);
}

struct Session {
    const Options& opt;
    x2::GameAssets& assets;
    const std::string data; // "" headless: nothing is read or written there
    x2::Settings set;       // headless: unused
    x2::Machine m;
    x2::Video video;
    x2::DiskShim disk;
    std::unique_ptr<x2::cdtv::CdtvMusic> music;
    x2::audio::EffectVoices effects;
    x2::modern::Presenter presenter;
    x2::SdlAudioOut audio_out;
    std::unique_ptr<x2::input::InputManager> input;
    x2::TwoPlayer two; // the second ship
    std::unique_ptr<x2::SdlDisplay> display;
    x2::PaulaConfig paula;
    bool in_intro = false, hooked = false;
    uint16_t last_ships = 0;
    uint32_t player_handler = 0; // the ship's handler, for the early picture of its movement
    std::string hs_path;
    uint64_t image_hash = 0;
    x2::HiscoreTable hs_saved{};
    std::thread hs_writer; // writes the table away from the frame loop
    uint32_t entry_first = 0, entry_seen = 0; // the name entry: its first letter in the table, the last frame it waited
    int audio_latency_open = 0;

    Session(const Options& o, x2::GameAssets& a, std::string data_dir)
        : opt(o), assets(a), data(std::move(data_dir)), m(a.build->chip_kb * 1024u),
          disk(a.disc2, a.build->load_sectors_pc, a.build->disc_sector_bias, a.build->disc_sectors_per_track) {
        image_hash = x2::fnv1a64(assets.game_image.data(), assets.game_image.size());
    }

    ~Session() {
        if (hs_writer.joinable())
            hs_writer.join();
    }

    bool window() const { return display != nullptr; }

    void restore_hiscores() {
        if (hs_path.empty())
            return;
        x2::HiscoreTable t;
        std::string why;
        if (x2::load_hiscore_file(hs_path, image_hash, t, why))
            x2::write_hiscores(m, t, assets.build->hiscore_addr);
        else
            std::printf("high scores: %s: %s; using the game's own table\n", hs_path.c_str(), why.c_str());
        hs_saved = x2::read_hiscores(m, assets.build->hiscore_addr);
    }

    // The disk's own intro, as the machine runs it before the game loader: the Bitmap Brothers' logos and music.
    bool start_intro(const std::vector<uint8_t>& image) {
        if (image.empty() || x2::kGameBase + image.size() > m.chip_size)
            return false;
        std::fill(m.chip.begin(), m.chip.end(), 0);
        m.load(x2::kGameBase, image.data(), image.size());
        m.restart_pc = 0;
        m.start_cpu(x2::kGameBase, kIntroSp, 0x2700);
        in_intro = true;
        intro_waiting = false;
        // With the three logos up the intro waits for fire ($1418), and answers it itself: the side logos zoom out and
        // LOADING comes up. Only before that does fire skip the intro.
        m.add_trap(kIntroWait, [this](x2::Machine& mm) {
            if (in_intro && mm.read32(kIntroWait) == 0x08390007 && mm.read32(kIntroWait + 4) == 0x00BFE001)
                intro_waiting = true;
        });
        if (window() || !opt.modern_out.empty())
            presenter.begin_intro(m, window() ? set.interp_scale : opt.present.scale,
                                  window() ? zoom_mode(set.zoom) : opt.present.zoom);
        m.add_trap(kIntroExit, [this](x2::Machine& mm) {
            if (!in_intro)
                return;
            intro_left = true;
            mm.halt_cpu(); // the game is started after this frame
        });
        if (music)
            music->start_intro(m);
        return true;
    }
    bool intro_left = false, intro_waiting = false;
    bool first_start = false; // there were no saved options: the full screen mode is chosen

    // Boots the game and, the first time, installs everything that watches it (these sit at game addresses, so never
    // while the intro runs there).
    bool start_game(std::string& error) {
        const bool from_intro = in_intro;
        in_intro = false;
        presenter.end_intro();
        reset_machine(m, assets);
        if (from_intro) {
            m.cia_a.reset();
            m.cia_b.reset();
            if (music)
                music->end_intro();
            if (audio_out.is_open())
                audio_out.flush();
        }
        if (!hooked) {
            hooked = true;
            if (!install(error))
                return false;
        }
        restore_hiscores();
        presenter.reset();
        effects.reset();
        if (from_intro && music)
            music->start_disk_title(m);
        return true;
    }

    bool install(std::string& error) {
        const x2::BuildInfo& build = *assets.build;
        if (build.load_sectors_pc)
            disk.install(m);
        if (x2::is_retail_copylock_image(assets.game_image.data(), assets.game_image.size())) {
            x2::CopylockDatum copylock;
            std::string why;
            if (!x2::load_copylock_datum(opt.assets, copylock, why)) {
                error = why;
                return false;
            }
            const std::string sha = x2::import::sha1_hex(assets.game_image.data(), assets.game_image.size());
            const auto result = x2::install_retail_protection(m, assets, copylock, sha);
            if (result != x2::RetailProtection::NotRetail && result != x2::RetailProtection::Installed) {
                error = "The imported game image has no valid disk receipt. Import the original discs again.";
                return false;
            }
        }
        if (window()) {
            install_ship_inertia();
            if (!data.empty()) {
                hs_path = data + "highscores.bin";
                m.add_trap(build.hiscore_saved_pc, [this](x2::Machine& mm) {
                    const x2::HiscoreTable t = x2::read_hiscores(mm, assets.build->hiscore_addr);
                    if (t == hs_saved)
                        return;
                    hs_saved = t;
                    if (hs_writer.joinable())
                        hs_writer.join();
                    hs_writer = std::thread([path = hs_path, hash = image_hash, t]() {
                        std::string why;
                        if (!x2::save_hiscore_file(path, hash, t, why))
                            std::fprintf(stderr, "high scores not saved: %s\n", why.c_str());
                    });
                });
            }
            install_name_entry();
            // God mode, the part energy cannot cover: return at once from the death routine ($5D00, also reached by
            // the push-back that costs no energy).
            m.add_trap(build.death_pc, [this](x2::Machine& mm) {
                if (!set.god_mode && !spot_god)
                    return;
                mm.write16(assets.build->var_energy, kEnergyFull);
                mm.write16(assets.build->var_pushback, 0);
                mm.do_rts();
            });
        }
        if (window())
            install_late_input();
        // A bug of the game: a weapon that is sold or replaced is left with the "draw nothing" routine ($3130) where
        // its link to another record was, and both removal routines clear the word behind that link ($5C74, $5CD6).
        // When the objects are cleared before the record has gone (leaving the shop for the next level), that word is
        // the routine's RTS: the 68000 then runs on into other code, and here there is no translation of what it has
        // become.
        if (build.canonical_layout)
            for (const uint32_t at : {0x5C74u, 0x5CD6u})
                m.add_trap(at, [at](x2::Machine& mm) {
                    if (mm.areg(2) == 0x3130 && mm.read16(at) == 0x4252)
                        mm.set_pc(at + 2);
                });
        // The starting level: a new game has set level 1 ($7844) and is about to load the level in $E04 ($7852); the
        // digit at $8C41 is the level number it shows.
        if (window() && build.canonical_layout)
            m.add_trap(0x7852, [this](x2::Machine& mm) {
                if (set.start_level <= 1 || mm.read16(0xE04) != 1)
                    return;
                mm.write16(0xE04, uint16_t(set.start_level));
                mm.write8(0x8C41, uint8_t('0' + set.start_level));
            });
        if (build.canonical_layout) {
            std::string why;
            if (!two.install(m, why))
                std::fprintf(stderr, "two ships: %s\n", why.c_str());
            two.set_enabled(window() ? set.two_players : opt.two_players);
        }
        const x2::modern::AudioLayout& al = x2::modern::audio_layout_for(build.id ? build.id : "");
        if (music) {
            x2::cdtv::EffectTags tags;
            tags.effect_lo = al.effect_lo;
            tags.effect_hi = al.effect_hi;
            tags.music_restore = al.music_restore;
            tags.music_lo = al.music_init;
            tags.music_tick = al.music_tick;
            tags.music_ptr = al.music_ptr;
            music->set_effect_tags(tags);
            music->install(m);
            music->continue_disk_title();
        }
        if (window()) {
            effects.install(m, al.effect_lo, false);
            apply_effects();
            configure_picture();
        }
        return true;
    }

    // Each step of the game reads the stick, moves and draws right after a buffer swap, then waits two frames to show
    // the result. Holding the CPU at the top of the step until the last frame before the swap gives the same steps with
    // input two frames fresher. Not while low latency shows steps ahead of their swap: that needs them drawn early.
    void install_late_input() {
        constexpr uint32_t step_top = 0x78CE, swap_wait = 0x2034;
        if (m.read16(step_top) != 0x5278 || m.read16(step_top + 2) != 0x0CDC || m.read16(swap_wait) != 0x3038)
            return;
        m.add_trap(step_top, [this](x2::Machine& mm) {
            if (!late_input_now || mm.read16(step_top) != 0x5278 || mm.read16(step_top + 2) != 0x0CDC)
                return;
            // $41C gains 2 per frame, $404 is its value at the last swap, $410 the least a step lasts. Unsigned, as the
            // game's own wait compares them: a level start clears $41C, and that must not hold the game.
            const int waited = uint16_t(mm.read16(0x41C) - mm.read16(0x404));
            if (waited < int(mm.read16(0x410)) - (heavy_steps > 0 ? 2 : 0)) {
                if (held_from == 0)
                    held_from = mm.frame;
                if (mm.frame - held_from < 8) {
                    mm.wait_for_interrupt();
                    return;
                } // never hold a step for long
            }
            held_from = 0;
            step_start = double(mm.frame) + double(mm.line) / mm.lines_per_frame();
        });
        // A step that needs much of its last frame starts one frame earlier for a while.
        m.add_trap(swap_wait, [this](x2::Machine& mm) {
            if (step_start < 0)
                return;
            const double work = double(mm.frame) + double(mm.line) / mm.lines_per_frame() - step_start;
            step_start = -1;
            if (work > 0.65)
                heavy_steps = 64;
            else if (heavy_steps > 0)
                --heavy_steps;
        });
    }
    bool late_input_now = false; // read the stick late: where low latency cannot be used (set by the frame loop)
    int heavy_steps = 0;
    double step_start = -1;
    uint32_t held_from = 0; // the frame at which the current hold began (0: none)

    // The high-score name entry ($8A16) from the keyboard. Its loop waits for the player at two places, each just after
    // the screen is drawn (tst.b $A01.w, the fire flag): there a typed letter goes into the name and is accepted as
    // fire would, Enter accepts the letter shown and Backspace goes back one. While it waits the letters change without
    // the text fade. Found by its bytes from the save point; another build keeps the joystick only.
    void install_name_entry() {
        const uint32_t end = assets.build->hiscore_saved_pc;
        const uint32_t start = end - 0x88, wait1 = end - 0x70, wait2 = end - 0x32;
        if (m.read16(start) != 0x47F9 || m.read32(wait1) != 0x4A380A01 || m.read8(wait1 + 4) != 0x66 ||
            m.read32(wait2) != 0x4A380A01 || m.read8(wait2 + 4) != 0x66 || m.read16(end) != 0x6100)
            return;
        const uint32_t charset = m.read32(start + 2); // lea charset,a3: the 38 letters the entry offers
        m.add_trap(start, [this](x2::Machine& mm) { entry_first = mm.areg(2); });
        auto wait = [this, charset](x2::Machine& mm) {
            entry_seen = mm.frame;
            presenter.note_name_entry(mm.frame);
            input->set_text_entry(true);
            const char c = input->take_typed();
            const uint32_t at = mm.areg(2);
            auto choose = [&](uint8_t letter) {
                for (uint32_t i = 0; i < 0x26; ++i)
                    if (mm.read8(charset + i) == letter) {
                        mm.set_dreg(0, (mm.dreg(0) & 0xFFFF0000u) | i);
                        return true;
                    }
                return false;
            };
            if (c == '\b') {
                if (at > entry_first) {
                    mm.write8(at, ':');
                    mm.set_areg(2, at - 1);
                    choose(mm.read8(at - 1));
                }
            } else if (c == '\n' || (c && choose(uint8_t(c)))) {
                if (c != '\n')
                    mm.write8(at, uint8_t(c));
                mm.write8(0xA01, 0xFF); // accepted
            }
        };
        m.add_trap(wait1, wait);
        m.add_trap(wait2, wait);
        // The entry is over: the keyboard goes back to the game, without a key pressed during the entry (the game
        // would take a P as its pause once its loop runs again).
        m.add_trap(end, [this](x2::Machine& mm) {
            input->set_text_entry(false);
            mm.write8(0x9FF, 0);
        });
    }

    // At $5EC4 on the retail build, D0 is the horizontal delta before speed upgrades, screen limits and collisions:
    // without inertia it is what the joystick says. The routine is found by its bytes.
    void install_ship_inertia() {
        constexpr uint8_t motion[] = {0x08, 0x38, 0x00, 0x02, 0x0A, 0x00, 0x67, 0x02, 0x70, 0xFA, 0x4A, 0x78,
                                      0x0C, 0x9E, 0x66, 0x02, 0xE2, 0x40, 0x0C, 0x78, 0x00, 0x02, 0x0C, 0x9E};
        const auto& image = assets.game_image;
        const auto site = std::search(image.begin(), image.end(), std::begin(motion), std::end(motion));
        if (site == image.end()) {
            std::fprintf(stderr, "Ship inertia: the movement routine was not recognised in this disk build.\n");
            return;
        }
        constexpr uint32_t joystick = 0xA00, drift = 0xCDE;
        const uint32_t pc = x2::kGameBase + uint32_t(site - image.begin()) + 10;
        // The ship handler follows the movement routine and installs the drawing callback before the death test.
        if (m.read32(pc + 0x3A) == 0x217C0000 && m.read32(pc + 0x3E) == 0x128E0006 && m.read32(pc + 0x42) == 0x4A380D84)
            player_handler = pc + 0x3A;
        m.add_trap(pc, [this, pc](x2::Machine& mm) {
            if (set.ship_inertia || mm.read16(pc) != 0x4A78 || mm.read16(pc + 2) != 0x0C9E)
                return;
            const unsigned directions = mm.read8(joystick);
            const int dx = 6 * (int((directions >> 3) & 1) - int((directions >> 2) & 1));
            mm.set_dreg(0, (mm.dreg(0) & 0xFFFF0000u) | uint16_t(dx));
            mm.write16(drift, uint16_t(dx));
        });
    }

    bool spot_god = false; // loaded by load_spot: the ship does not die

    void configure_picture() {
        x2::modern::PresentOptions p;
        if (window()) {
            p.interp = set.interp;
            p.zoom = zoom_mode(set.zoom);
            p.scale = set.interp_scale;
            p.font_smooth = set.font_smooth;
            p.ships_on_top = set.ships_on_top;
            p.rotate = set.smooth_turns;
            p.turn_grid = true; // in the original's own pixels
            p.text_fade = set.text_fade;
            p.level_fade = set.level_fade;
            p.bottom = set.extend_bottom;
            p.bottom_shade = set.bottom_shade;
            p.starfield = set.starfield != "off";
            p.starfield_lowres = set.starfield == "lowres";
            p.extension =
                set.extend == "mirror" ? x2::modern::SceneryExtension::Mirror : x2::modern::SceneryExtension::Off;
        } else
            p = opt.present;
        presenter.configure(m, p, m.lines_per_frame(), false);
        two.set_ships_on_top(p.ships_on_top);
        video.set_index_capture(false);
        if (window()) {
            display->set_picture_width(kW + 2 * presenter.wide());
            display->resize_for_picture();
        }
    }

    void apply_effects() {
        x2::audio::EffectVoices::Options o;
        o.voices16 = set.voices16;
        o.positional = set.positional;
        o.pan_percent = set.pan_percent;
        o.room = set.room;
        o.reverb = set.reverb == "off" ? x2::audio::Reverb::Off : x2::audio::Reverb::On;
        effects.set_options(o);
    }

    void open_audio() {
        std::string error;
        audio_latency_open = set.audio_latency;
        if (audio_out.open(paula.output_rate, set.audio_latency, error))
            m.paula.set_output_enabled(true);
        else
            std::fprintf(stderr, "no audio output: %s\n", error.c_str());
    }

    // Puts the options in force; `before` is what was in force until now.
    void apply(const x2::Settings& before) {
        if (const std::string changed = x2::settings_changes(before, set); !changed.empty())
            std::printf("options: %s\n", changed.c_str());
        display->set_resolution(set.resolution);
        if (display->fullscreen() != set.fullscreen)
            display->toggle_fullscreen();
        if (before.gpu_busy != set.gpu_busy)
            set.gpu_checked = true; // the player's choice
        display->set_gpu_busy(set.gpu_busy);
        if (set.audio_latency != audio_latency_open)
            open_audio();
        audio_out.set_volume(float(set.volume) / 100.0f);
        const auto filter = set.filter == x2::FilterSetting::None    ? x2::AudioFilterModel::None
                            : set.filter == x2::FilterSetting::A1200 ? x2::AudioFilterModel::A1200
                                                                     : x2::AudioFilterModel::A500;
        if (filter != paula.filter || set.stereo_separation != paula.stereo_separation) {
            paula.filter = filter;
            paula.stereo_separation = set.stereo_separation;
            m.paula.configure(paula);
        }
        m.set_timing(set.fast_cpu ? x2::Timing::Fast : x2::Timing::Accurate);
        m.set_cpu_mult(set.fast_cpu ? kFastCpuMult : 1);
        if (music) {
            music->set_volumes(set.music_volume, set.sfx_volume);
            music->set_protect_music(set.protect_music || set.voices16); // 16 voices keeps the tune's own too
            music->set_source(set.music == "amiga" ? x2::cdtv::MusicSource::Amiga : x2::cdtv::MusicSource::Mp3);
            music->set_one_level_tune(set.level_music == "megablast");
        }
        two.set_enabled(set.two_players);
        two.set_collide(set.ships_collide);
        for (const int port : {1, 2}) {
            input->autofire(port).set_rate(set.autofire_rate);
        }
        if (in_intro)
            presenter.set_intro_zoom(zoom_mode(set.zoom));
        if (hooked) {
            apply_effects();
            if (before.extend != set.extend || before.interp != set.interp || before.interp_scale != set.interp_scale ||
                before.zoom != set.zoom || before.font_smooth != set.font_smooth ||
                before.ships_on_top != set.ships_on_top || before.smooth_turns != set.smooth_turns ||
                before.text_fade != set.text_fade ||
                before.level_fade != set.level_fade || before.extend_bottom != set.extend_bottom ||
                before.bottom_shade != set.bottom_shade || before.starfield != set.starfield)
                configure_picture();
        }
    }

    void save_settings() {
        if (data.empty())
            return;
        std::string why;
        if (!x2::write_settings(data + "options.json", set, false, why))
            std::fprintf(stderr, "%s\n", why.c_str());
        if (x2::profile_of(set) == x2::Profile::Custom && !x2::write_settings(data + "custom.json", set, true, why))
            std::fprintf(stderr, "%s\n", why.c_str());
    }

    void load_soundtrack() {
        std::vector<std::string> lines;
        music->set_soundtrack(x2::audio::load_soundtrack(music_dirs(opt), lines));
        for (const std::string& line : lines)
            std::printf("%s\n", line.c_str());
    }

    // Before each emulated frame of the game: the assists.
    void assists() {
        const x2::BuildInfo& build = *assets.build;
        const uint16_t ships = m.read16(build.var_ships);
        const bool playing = ships != 0;
        last_ships = ships;
        if (window() && (set.god_mode || spot_god) && playing && m.read16(build.var_energy) < kEnergyFull)
            m.write16(build.var_energy, kEnergyFull);
        if (window() && set.infinite_money && playing && build.canonical_layout) { // cheat: the shop never runs short
            constexpr uint32_t kMoneyFull = 99999, kMoney = 0xC9A; // the money, a long, in the canonical disk build
            if (two.active())
                two.set_money(kMoneyFull);
            else
                m.write32(kMoney, kMoneyFull);
        }
        if (input) {
            input->autofire(2).set_in_game(playing);
            input->autofire(1).set_in_game(playing);
        }
    }

    // A translation that was missing is noted so that the module is built with it on the next start.
    uint32_t note_missing() {
        const uint32_t pc = x2::recomp::take_missing();
        if (pc && !data.empty()) {
            std::ofstream out(fs::path(data + "recomp_missing.txt"), std::ios::app);
            char line[16];
            std::snprintf(line, sizeof line, "* %06x\n", pc);
            out << line;
        }
        return pc;
    }
};

// One headless line per presented picture, for the checks against recorded runs.
void present_hashes(Session& s, uint32_t f, uint64_t& host_frame) {
    const Options& opt = s.opt;
    if (opt.modern_out.empty() || f < opt.modern_out_from || f > opt.modern_out_to)
        return;
    for (;;) {
        const double tau = double(opt.modern_out_from) + double(host_frame) * 50.0 / opt.modern_rate;
        if (tau > double(f + 1))
            break;
        const x2::modern::Canvas c = s.presenter.at(tau, s.video.front());
        const size_t bytes = size_t(c.w) * size_t(c.h) * 4;
        std::printf("presenthash %llu %u %016llx\n", (unsigned long long)host_frame, f,
                    (unsigned long long)x2::fnv1a64(c.rgba, bytes));
        if (const int cw = x2::modern::kFrameWidth * c.scale; c.w > cw) { // 16:9: the centre on its own
            std::vector<uint8_t> centre;
            for (int y = 0; y < c.h; ++y) {
                const uint8_t* row = c.rgba + (size_t(y) * size_t(c.w) + size_t(c.w - cw) / 2) * 4;
                centre.insert(centre.end(), row, row + size_t(cw) * 4);
            }
            std::printf("centerhash %llu %u %016llx\n", (unsigned long long)host_frame, f,
                        (unsigned long long)x2::fnv1a64(centre.data(), centre.size()));
        }
        ++host_frame;
    }
}

int run(Session& s) {
    const Options& opt = s.opt;
    x2::Machine& m = s.m;
    const x2::BuildInfo& build = *s.assets.build;
    const bool window = !opt.headless;

    // ---- the window, input and audio ----
    x2::FramePacer pacer(uint64_t(m.lines_per_frame()) * x2::kColorClocksPerLine * 1'000'000'000ull /
                         x2::Paula::kPalColorClock);
    if (window) {
        if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
            std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
            return 4;
        }
        x2::startup::game_priority();
        s.display = std::make_unique<x2::SdlDisplay>();
        std::string error;
        if (!s.display->open("Xenon 2 Megablast: Enhanced Recomp", kW, x2::modern::kLines, s.set.fullscreen, error,
                             s.set.resolution)) {
            error_box("Cannot open the Vulkan window: " + error);
            return 4;
        }
        s.display->set_gpu_wait(true);
        s.display->set_gpu_busy(s.set.gpu_busy);
        {
            std::string list;
            if (s.first_start) {
                if (const auto modes = s.display->resolutions(); !modes.empty()) {
                    s.set.resolution = modes.back();
                    s.display->set_resolution(s.set.resolution);
                    s.save_settings();
                }
            }
            for (const std::string& r : s.display->resolutions())
                list += (list.empty() ? "" : " ") + r;
            std::printf("video: fullscreen 16:9 modes at 60 Hz: %s; using %s\n", list.empty() ? "none" : list.c_str(),
                        s.set.resolution.c_str());
        }
        if (!s.display->shader_error().empty())
            std::printf("video: %s\n", s.display->shader_error().c_str());
        const x2::input::LoadedBindings cfg = x2::input::load_bindings(s.data);
        if (!cfg.error.empty())
            std::fprintf(stderr, "%s: %s", cfg.path.c_str(), cfg.error.c_str());
        s.input = std::make_unique<x2::input::InputManager>(cfg.bindings);
        s.input->open_connected();
        s.open_audio();
        s.music = std::make_unique<x2::cdtv::CdtvMusic>();
        s.music->player().configure(s.paula.output_rate, 0);
    }
    m.paula.configure(s.paula);
    s.video.attach(m);
    s.presenter.set_layout(&x2::modern::kDiskLayout);
    s.presenter.second_ship = [&s](uint32_t r) {
        s.two.tint_shots = false; // the second ship's shots keep the game's colours
        return s.two.is_second_ship(r);
    };
    s.presenter.set_index_source(&s.video);
    std::string error;
    if (!x2::recomp::enable(m, error)) {
        error_box(error);
        return 5;
    }
    std::printf("recomp: %zu translated instructions\n", x2::recomp::translated_instructions());
    if (window) {
        s.load_soundtrack();
        s.apply(s.set);
    } else {
        m.set_timing(x2::Timing::Accurate);
    }

    bool intro_started = false;
    if (window || opt.intro)
        intro_started = s.start_intro(read_bytes(opt.assets + "/intro.bin"));
    if (!intro_started) {
        if (!s.start_game(error)) {
            error_box(error);
            return 3;
        }
        if (!window)
            s.configure_picture();
    }
    x2::WavWriter wav;
    if (!opt.audio_out.empty()) {
        if (!wav.open(opt.audio_out, s.paula.output_rate, 2)) {
            std::fprintf(stderr, "cannot write %s\n", opt.audio_out.c_str());
            return 3;
        }
        m.paula.set_output_enabled(true);
    }
    if (opt.audio_hash)
        m.paula.set_output_enabled(true);
    uint64_t audio_hash = 0xcbf29ce484222325ull;

    // ---- the menu ----
    bool paused = false, menu_open = false, quit = false;
    uint32_t frames_due = 0;
    uint64_t last_frame_ns = 0;
    x2::startup::FrameDelay delay;
    x2::modern::VsyncTimeline present_grid;
    // The emulated frame lasts what its sound lasts: 312 lines with the fast CPU, 313 at the Amiga's own speed. A pacer
    // set for the other one makes a little less sound than the device plays, and the audio queue runs dry.
    const auto frame_length = [&]() {
        return double(m.lines_per_frame()) * x2::kColorClocksPerLine * 1e9 / x2::Paula::kPalColorClock;
    };
    double frame_ns = frame_length();
    double intro_rate = 1.0, intro_audio_credit = 1.0; // the first part of the intro runs faster; its sound does not
    x2::modern::PresentClock present_clock(frame_ns);
    bool slot_pending = false;
    uint64_t slot_at = 0;
    // How far ahead of the emulation steps already drawn may be shown. When the game has a lot to draw it finishes a
    // step later, and a picture that far ahead would freeze until it has: the limit comes down to what a late step
    // allows and goes back up slowly. kSafeLead holds for a step finished in its last frame.
    constexpr double kMaxLead = 2.5, kSafeLead = 0.75;
    double show_lead = 0.0, last_tau_show = 0.0, lead_limit = kSafeLead;
    float lead_x = 0.0f, lead_y = 0.0f; // the ship's lead towards the stick, in Amiga pixels
    uint32_t lead_record = 0;
    // The clock of the Gods port: one virtual clock locked to the monitor's refresh (it advances in exact multiples of
    // the measured refresh period and follows the wall clock slowly) moves both the emulation and the time shown.
    // acc_ns is the time the emulation owes; the time shown is a straight line in it, so the scroll and the sprites
    // move by the same amount at every refresh, whatever the sound device does.
    double acc_ns = 0, vclock_ns = 0, vclock_prev = 0, last_tau_g = 0;
    bool vclock_init = false;

    // Each refresh of the display that is missed goes to the session log with what took the time: the game's frames run
    // for it, its picture, and handing the picture to the GPU.
    struct RefreshWatch {
        uint64_t game_ns = 0, last_vblank = 0, refreshes = 0, missed = 0;
        unsigned lines = 0;
    } watch;
    // Once, the first pictures the game shows (the intro) are watched with the extra GPU work on. A GPU that cannot
    // keep up with it loses the option; the others keep it.
    struct GpuCheck {
        const uint32_t kSkip = 120, kPictures = 600; // two seconds to settle, then ten
        uint32_t seen = 0, late = 0, missed = 0;
    } gpu_check;
    // The sound stops with the game, except the MP3 music while the menu is open with "Music in the menu" on: then the
    // queued sound plays out and the music goes on after it (the menu branch below), with no gap on either side.
    bool audio_held = false;
    auto freeze = [&]() {
        const bool hold = paused || (menu_open && !(s.set.menu_music && s.music));
        if (hold != audio_held) {
            audio_held = hold;
            s.audio_out.set_paused(hold);
        }
    };
    auto restart_clocks = [&]() {
        watch.last_vblank = 0;
        frame_ns = frame_length() / intro_rate;
        present_clock = x2::modern::PresentClock(frame_ns);
        if (window && pacer.frame_ns() != uint64_t(frame_ns)) {
            pacer.set_frame_ns(uint64_t(frame_ns));
            pacer.reset(SDL_GetTicksNS());
        }
        slot_pending = false;
        show_lead = last_tau_show = 0.0;
        acc_ns = last_tau_g = 0.0;
        vclock_init = false;
    };
    auto end_intro = [&]() {
        std::string why;
        if (!s.start_game(why)) {
            error_box(why);
            quit = true;
        }
        restart_clocks();
    };
    auto do_reset = [&]() {
        if (s.in_intro) {
            end_intro();
            return;
        }
        reset_machine(m, s.assets);
        if (s.music)
            s.music->reset();
        s.effects.reset();
        s.presenter.reset();
        restart_clocks();
        s.restore_hiscores();
        m.paula.output().clear();
        s.audio_out.flush();
    };

    const double intro_speed = window ? read_intro_speed(music_dirs(opt)) : 1.0;
    const uint32_t intro_frame0 = m.frame;
    const uint64_t intro_wall0 = SDL_GetTicks();
    auto update_intro_rate = [&]() {
        const double want =
            window && s.in_intro && s.music && s.music->intro_active() && m.frame - intro_frame0 < kIntroFirstPart
                ? intro_speed
                : 1.0;
        if (want == intro_rate)
            return;
        if (want != 1.0)
            std::printf("intro: first part at %.3fx with the MP3 soundtrack\n", want);
        else
            std::printf("intro: normal speed from frame %u, %.2f s after the start\n", m.frame - intro_frame0,
                        double(SDL_GetTicks() - intro_wall0) / 1000.0);
        intro_rate = want;
        intro_audio_credit = 1.0;
        restart_clocks();
    };
    if (window) {
        pacer.set_frame_ns(uint64_t(frame_ns));
        pacer.reset(SDL_GetTicksNS());
    }

    std::unique_ptr<x2::startup::Menu> menu;
    if (window) {
        x2::startup::MenuHooks hooks;
        hooks.current = [&]() {
            s.set.fullscreen = s.display->fullscreen();
            return s.set;
        };
        hooks.apply = [&](const x2::Settings& next) {
            const x2::Settings before = s.set;
            s.set = next;
            x2::startup::spanish = s.set.language == "es";
            s.apply(before);
            restart_clocks();
            s.save_settings();
        };
        hooks.save_bindings = [&](const x2::input::Bindings& b, std::string& why) {
            s.input->set_bindings(b);
            return x2::input::save_bindings_file(s.data, b, why);
        };
        hooks.state = [&](int slot, bool save, std::string& msg) {
            if (s.in_intro) {
                msg = x2::startup::spanish ? "No disponible durante la intro" : "Not available during the intro";
                return false;
            }
            if (s.two.active()) {
                msg = x2::startup::spanish ? "No disponible con dos naves" : "Not available with two ships";
                return false;
            }
            const std::string path = s.data + "saves/slot" + std::to_string(slot) + ".sav";
            if (!x2::Snapshot::transfer(m, s.video, s.image_hash, path, save, msg))
                return false;
            if (!save) {
                s.last_ships = m.read16(build.var_ships);
                s.presenter.reset();
                s.effects.reset();
                s.audio_out.flush();
                if (s.music)
                    s.music->state_loaded(m, m.read16(build.var_ships) != 0);
                frames_due = 0;
                restart_clocks();
            }
            return true;
        };
        hooks.import_soundtrack = [&](const std::string& path, std::string& msg) {
            if (!import_mp3(opt, path, msg))
                return false;
            s.load_soundtrack();
            return true;
        };
        hooks.resolutions = [&]() { return s.display->resolutions(); };
        hooks.reset_game = do_reset;
        hooks.quit = [&]() { quit = true; };
        hooks.set_open = [&](bool open) {
            menu_open = open;
            s.display->set_readable(open); // the frosted glass reads back the picture behind the menu
            s.input->release_all(open ? "menu opened" : "menu closed"); // the key-ups went to the menu
            freeze();
        };
        menu = std::make_unique<x2::startup::Menu>(std::move(hooks), s.data);
        s.display->set_overlay([&menu](SDL_Renderer* r, int w, int h) { menu->draw(r, w, h); });
    }
    // For debugging, only with X2_SPOT_KEYS set: keys 1-9 (with Shift, more) load the states of <data dir>/spots.
    const bool spot_keys = SDL_getenv("X2_SPOT_KEYS") != nullptr;
    std::string spot;
    auto load_spot = [&]() {
        std::string msg;
        if (!x2::Snapshot::transfer(m, s.video, s.image_hash, spot, false, msg)) {
            std::fprintf(stderr, "%s: %s\n", spot.c_str(), msg.c_str());
        } else {
            s.spot_god = true;
            s.last_ships = m.read16(build.var_ships);
            s.presenter.reset();
            s.effects.reset();
            s.audio_out.flush();
            if (s.music)
                s.music->state_loaded(m, m.read16(build.var_ships) != 0);
            frames_due = 0;
            restart_clocks();
        }
        spot.clear();
    };
    auto open_menu = [&]() {
        int w = 0, h = 0;
        SDL_GetRenderOutputSize(s.display->renderer(), &w, &h);
        menu->open(w, h, s.input->bindings());
    };

    auto view = [&]() {
        x2::View v;
        v.shader = s.set.shader;
        if (s.set.shader_custom)
            v.shader_settings = &s.set.shader_settings;
        return v;
    };
    // The intro draws outside the game's 192 lines, so it is shown as the whole frame.
    auto show = [&](const x2::modern::Canvas& c) { s.display->present(c.rgba, c.w, c.h, c.scale, view(), s.in_intro); };
    // A Vulkan present can return at once even with FIFO (an occluded window): do not run ahead of the refresh.
    auto finish_refresh = [](uint64_t refresh) {
        uint64_t now = SDL_GetTicksNS();
        if (refresh > now + 100000) {
            SDL_DelayPrecise(refresh - now);
            now = SDL_GetTicksNS();
        }
        return now;
    };

    // After a present without low latency: the real vertical blank paces the presents, as with low latency, and the
    // program's own clock only where the display cannot be waited for.
    auto after_present = [&](uint64_t refresh) {
        const bool vblank = s.display->vsync() && s.display->wait_vblank();
        const uint64_t now = vblank ? SDL_GetTicksNS() : finish_refresh(refresh);
        present_grid.presented(now, vblank);
        return now;
    };

    uint64_t modern_host_frame = 0;
    bool intro_fire_held = true; // until the first frame says otherwise
    // The press that skipped the intro is not the game's: still down when the game starts, it would skip the credits.
    bool skip_press = false;
    const auto hide_skip_press = [&]() {
        if (!skip_press)
            return;
        if (!m.fire_held()) {
            skip_press = false;
            return;
        }
        m.set_joystick(false, false, false, false, false);
        m.set_joystick_port1(false, false, false, false, false);
    };
    // One emulated frame: input, machine, capture of the picture, sound. by_main: run by the loop below, not by the
    // rescue thread.
    auto run_one = [&](uint32_t f, bool by_main) -> int {
        uint8_t dirs = 0;
        for (const InputEvent& e : opt.input)
            if (e.kind != InputEvent::Key && e.kind != InputEvent::Joy2 && f >= e.frame && f - e.frame < e.hold)
                dirs |= e.kind == InputEvent::Fire ? 16 : e.dirs;
        uint8_t dirs2 = 0;
        for (const InputEvent& e : opt.input)
            if (e.kind == InputEvent::Joy2 && f >= e.frame && f - e.frame < e.hold)
                dirs2 |= e.dirs;

        if (window) { // the intro reads the fire button itself: it shrinks its logos and then goes on to the game
            if (s.input->text_entry() && m.frame > s.entry_seen + 3)
                s.input->set_text_entry(false); // left without its end (a reset, a saved state)
            s.input->apply(m);
        }
        // Scripted input of a replay.
        for (const InputEvent& e : opt.input)
            if (e.kind == InputEvent::Key) {
                if (e.frame == f)
                    m.key_event(e.code, false);
                if (e.frame + 2 == f)
                    m.key_event(e.code, true);
            }
        if (const char* at = std::getenv("X2_CRASH_AT"); at && f == unsigned(std::atoi(at))) {
            std::printf("test: a crash at frame %u\n", f); // test only: crash.log
            *static_cast<volatile int*>(nullptr) = 0;
        }
        if (const char* ty = std::getenv("X2_TYPE"); ty && window) {
            // Test only: "frame:keys" pressed and released on the host's keyboard at that frame. Letters, digits and
            // '.' are themselves, '<' is Backspace, '>' is Enter, 'p' is P.
            unsigned at = 0;
            char keys[64] = {};
            if (std::sscanf(ty, "%u:%63s", &at, keys) == 2 && f == at)
                for (const char* k = keys; *k; ++k) {
                    SDL_Scancode sc = SDL_SCANCODE_UNKNOWN;
                    if (*k >= 'A' && *k <= 'Z')
                        sc = SDL_Scancode(SDL_SCANCODE_A + (*k - 'A'));
                    else if (*k >= '1' && *k <= '9')
                        sc = SDL_Scancode(SDL_SCANCODE_1 + (*k - '1'));
                    else
                        sc = *k == '0'   ? SDL_SCANCODE_0
                             : *k == '.' ? SDL_SCANCODE_PERIOD
                             : *k == '<' ? SDL_SCANCODE_BACKSPACE
                             : *k == '>' ? SDL_SCANCODE_RETURN
                             : *k == 'p' ? SDL_SCANCODE_P
                                         : SDL_SCANCODE_UNKNOWN;
                    for (const Uint32 type : {SDL_EVENT_KEY_DOWN, SDL_EVENT_KEY_UP}) {
                        SDL_Event ev{};
                        ev.type = type;
                        ev.key.scancode = sc;
                        ev.key.down = type == SDL_EVENT_KEY_DOWN;
                        SDL_PushEvent(&ev);
                    }
                }
        }
        const bool fire = (dirs & 16) != 0;
        if (!window || fire || (dirs & 31))
            m.set_joystick(dirs & 1, dirs & 2, dirs & 4, dirs & 8, fire);
        if (!window || dirs2)
            m.set_joystick_port1(dirs2 & 1, dirs2 & 2, dirs2 & 4, dirs2 & 8, (dirs2 & 16) != 0);
        if (s.two.shop_p2()) { // the second player's shop reads the stick of port 2: theirs
            const auto st = m.port1_stick();
            m.set_joystick(st.up, st.down, st.left, st.right, st.fire);
            m.set_joystick_port1(false, false, false, false, false);
        }
        if (window) {
            // A fire press skips the intro (a button already held when it started does not).
            const bool held = m.fire_held();
            if (s.in_intro && !s.intro_waiting && ((held && !intro_fire_held) || !spot.empty())) {
                std::printf("intro: skipped at frame %u\n", m.frame - intro_frame0);
                end_intro();
                s.input->release_all("intro skipped");
                skip_press = held;
            }
            intro_fire_held = held;
        }
        hide_skip_press();
        s.two.frame_start(m.port1_stick());
        if (!s.in_intro) {
            for (const x2::cli::Poke& p : opt.pokes)
                if (f >= p.from && f <= p.to)
                    x2::cli::apply_poke(m, p, build.var_objlist);
            s.assists();
        }

        m.frame_writes.clear();
        m.pc_samples.clear();
        m.custom_reads.fill(0);
        m.cia_reads.fill(0);
        m.blit_busy_lines = 0;
        if (s.in_intro)
            s.video.set_index_capture(true); // the line palettes, for the intro's zooms
        else if (s.presenter.menu_stars_active())
            s.video.set_index_capture((m.read16(build.var_ships) == 0 && !s.two.p1_out()) ||
                                      s.presenter.menu_scene_recent(m.frame));
        s.late_input_now =
            window && s.set.fast_cpu && !(s.presenter.interpolating() && s.display->vsync() && s.presenter.interp());
        const uint64_t game_at = window ? SDL_GetTicksNS() : 0;
        m.run_frame();
        if (window)
            present_clock.frame_done(SDL_GetTicksNS(), double(m.frame)); // paces pictures without low latency
        if (!s.in_intro) {
            s.effects.after_frame();
            s.presenter.observe(m, s.video.front());
        }
        // The part of the intro that runs faster plays its music at the normal speed: some frames make no sound.
        bool sound = true;
        if (intro_rate != 1.0) {
            intro_audio_credit += 1.0 / intro_rate;
            if (intro_audio_credit >= 1.0)
                intro_audio_credit -= 1.0;
            else
                sound = false;
        }
        if (s.music && sound)
            s.music->after_frame(m); // into this frame's Paula output, before any consumer

        if (const uint32_t pc = s.note_missing()) {
            if (s.in_intro)
                end_intro();
            else {
                if (window)
                    error_box(x2::startup::spanish
                                  ? "Falta traducir una parte del juego. Se añadirá al volver a abrirlo."
                                  : "A part of the game still needs translating. It is added the next "
                                    "time you start the game.");
                return 7;
            }
        }
        if (s.intro_left) {
            s.intro_left = false;
            if (s.in_intro) {
                end_intro();
                skip_press = window && m.fire_held(); // a button still down from the intro is not for the credits
                if (!window)
                    s.configure_picture();
            }
        }

        for (const auto& [sf, path] : opt.screenshots)
            if (sf == f) {
                if (std::getenv("X2_SHOT_MODERN") &&
                    s.presenter.interp()) { // test only: the presented picture, not the faithful frame
                    const x2::modern::Canvas c = s.presenter.at(double(f), s.video.front());
                    const std::vector<uint8_t> rgba(c.rgba, c.rgba + size_t(c.w) * size_t(c.h) * 4);
                    if (x2::write_image(path, rgba, c.w, c.h))
                        std::printf("screenshot of frame %u -> %s (presented)\n", f, path.c_str());
                    continue;
                }
                if (x2::write_image(path, s.video.front(), kW, kH))
                    std::printf("screenshot of frame %u -> %s\n", f, path.c_str());
                else
                    std::fprintf(stderr, "cannot write %s\n", path.c_str());
            }
        if (const char* seq = std::getenv("X2_SHOT_SEQ");
            seq && s.presenter.interp()) { // test only: "first:last:steps:prefix" presented pictures, `steps` per frame
            unsigned first = 0, last = 0, steps = 1;
            char prefix[512] = {};
            if (std::sscanf(seq, "%u:%u:%u:%511s", &first, &last, &steps, prefix) == 4 && f >= first && f <= last)
                for (unsigned k = 0; k < std::max(1u, steps); ++k) {
                    const x2::modern::Canvas c =
                        s.presenter.at(double(f) - 2.0 + double(k) / std::max(1u, steps), s.video.front());
                    const std::vector<uint8_t> rgba(c.rgba, c.rgba + size_t(c.w) * size_t(c.h) * 4);
                    char name[600];
                    std::snprintf(name, sizeof name, "%s_%05u_%u.png", prefix, f, k);
                    x2::write_image(name, rgba, c.w, c.h);
                }
        }
        if (const char* lg = std::getenv("X2_STEP_LOG");
            lg && s.presenter.interp()) { // test only: "first:last:file" draw lists of the steps swapped in then
            static uint32_t logged = 0;
            unsigned first = 0, last = 0;
            char path[512] = {};
            if (std::sscanf(lg, "%u:%u:%511s", &first, &last, path) == 3 && f >= first && f <= last) {
                static std::FILE* out = std::fopen(path, "w");
                for (const x2::modern::Step& st : s.presenter.interp()->capture.steps())
                    if (out && st.index >= logged && st.swap_frame >= first && st.swap_frame <= last) {
                        x2::modern::write_step_log(out, st);
                        logged = st.index + 1;
                    }
            }
        }
        present_hashes(s, f, modern_host_frame);
        if (!s.in_intro)
            s.presenter.set_in_game(m.read16(build.var_ships) != 0 || s.two.p1_out());
        if (opt.audio_hash)
            for (const int16_t sample : m.paula.output())
                for (int i = 0; i < 2; ++i) {
                    audio_hash ^= uint8_t(uint16_t(sample) >> (8 * i));
                    audio_hash *= 0x100000001b3ull;
                }
        if (opt.hash_every && f % opt.hash_every == 0) {
            std::printf("framehash %u %016llx\n", f, (unsigned long long)s.video.front_hash());
            if (opt.audio_hash)
                std::printf("audiohash %u %016llx\n", f, (unsigned long long)audio_hash);
        }
        if (window && by_main && --frames_due == 0 && !s.presenter.interpolating())
            show(s.presenter.at(double(m.frame), s.video.front()));
        if (s.audio_out.is_open() && sound)
            s.audio_out.push(m.paula.output().data(), m.paula.output().size() / 2);
        if (wav.is_open() && sound)
            wav.write(m.paula.output().data(), m.paula.output().size());
        m.paula.output().clear();
        if (window)
            watch.game_ns += SDL_GetTicksNS() - game_at;
        return -1;
    };

    // The rescue thread. Handing a picture to the GPU, or waiting for the vertical blank, now and then takes much
    // longer than a refresh (the driver, the system). This thread runs the frames that fall due meanwhile, so the sound
    // never runs dry and the game keeps its time; the picture then goes on from where the game is. Everything the
    // frames touch is guarded by `world`, which the loop holds except while it is away at the display.
    uint32_t f = 0; // frames run, by the loop or by the rescue thread
    std::mutex world;
    std::unique_lock<std::mutex> hold(world, std::defer_lock);
    std::atomic<bool> away{false}, rescue_stop{false};
    std::atomic<uint64_t> away_since{0}, away_limit{0};
    int rescue_code = -1;
    uint64_t rescued = 0;
    std::thread rescue;
    if (window) {
        hold.lock();
        rescue = std::thread([&] {
            SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_HIGH);
            while (!rescue_stop.load()) {
                SDL_DelayNS(1'000'000);
                if (!away.load() || SDL_GetTicksNS() - away_since.load() < away_limit.load())
                    continue;
                std::lock_guard<std::mutex> lock(world);
                if (!away.load() || quit || s.in_intro) // the end of the intro sets up the display: the loop's work
                    continue;
                for (uint32_t n = pacer.frames_due(SDL_GetTicksNS() + uint64_t(frame_ns) - 1);
                     n && !quit && (opt.frames == 0 || f < opt.frames); --n) {
                    update_intro_rate();
                    ++rescued;
                    if (const int code = run_one(f++, false); code >= 0) {
                        rescue_code = code;
                        quit = true;
                    }
                }
            }
        });
    }
    const auto stop_rescue = [&]() {
        if (!rescue.joinable())
            return;
        rescue_stop = true;
        if (hold.owns_lock())
            hold.unlock();
        rescue.join();
    };

    while (opt.frames == 0 || f < opt.frames) {
        update_intro_rate();
        if (window) {
            // Wait until the next emulated frame is due, handling host events and presenting meanwhile.
            while (!quit && frames_due == 0) {
                if (!spot.empty() && s.hooked && !s.in_intro)
                    load_spot();
                const bool low_latency = s.presenter.interpolating() && s.display->vsync();
                if (!slot_pending && !paused && !menu_open && low_latency) {
                    if (const uint64_t ns = delay.wait(1, present_grid.period(), SDL_GetTicksNS()))
                        SDL_DelayPrecise(ns);
                    delay.sampled(SDL_GetTicksNS());
                }
                SDL_Event e;
                while (SDL_PollEvent(&e)) {
                    x2::input::HostCommand cmd = x2::input::HostCommand::None;
                    if (menu->active()) {
                        // The menu handles input. The input layer still receives window and controller events.
                        switch (e.type) {
                            case SDL_EVENT_QUIT:
                            case SDL_EVENT_WINDOW_FOCUS_GAINED:
                            case SDL_EVENT_WINDOW_FOCUS_LOST:
                            case SDL_EVENT_GAMEPAD_ADDED:
                            case SDL_EVENT_GAMEPAD_REMOVED:
                                cmd = s.input->handle_event(e);
                                break;
                            default:
                                break;
                        }
                        menu->handle(e);
                    } else if (spot_keys && e.type == SDL_EVENT_KEY_DOWN && e.key.scancode >= SDL_SCANCODE_1 &&
                               e.key.scancode <= SDL_SCANCODE_9 && !s.two.active()) {
                        const std::string path = s.data + "spots/" + (e.key.mod & SDL_KMOD_SHIFT ? "shift" : "") +
                                                 std::to_string(e.key.scancode - SDL_SCANCODE_1 + 1) + ".sav";
                        if (!e.key.repeat && std::filesystem::exists(path))
                            spot = path;
                    } else if (e.type == SDL_EVENT_KEY_DOWN && e.key.scancode == SDL_SCANCODE_ESCAPE) {
                        cmd = x2::input::HostCommand::Menu;
                    } else {
                        cmd = s.input->handle_event(e);
                    }
                    const x2::Settings before = s.set;
                    bool changed = false;
                    switch (cmd) {
                        case x2::input::HostCommand::Quit:
                            quit = true;
                            break;
                        case x2::input::HostCommand::Menu:
                            open_menu();
                            break;
                        case x2::input::HostCommand::Pause:
                            paused = !paused;
                            freeze();
                            break;
                        case x2::input::HostCommand::Reset:
                            do_reset();
                            break;
                        case x2::input::HostCommand::Fullscreen:
                            s.set.fullscreen = !s.display->fullscreen();
                            changed = true;
                            break;
                        case x2::input::HostCommand::VolumeDown:
                        case x2::input::HostCommand::VolumeUp:
                            s.set.volume =
                                std::clamp(s.set.volume + (cmd == x2::input::HostCommand::VolumeUp ? 10 : -10), 0, 100);
                            changed = true;
                            break;
                        case x2::input::HostCommand::Interp:
                            s.set.interp = !s.set.interp;
                            changed = true;
                            break;
                        case x2::input::HostCommand::Wide:
                            s.set.extend = s.set.extend == "off" ? "mirror" : "off";
                            changed = true;
                            break;
                        case x2::input::HostCommand::Music:
                            s.set.music = s.set.music == "amiga" ? "auto" : "amiga";
                            changed = true;
                            break;
                        case x2::input::HostCommand::GodMode:
                            s.set.god_mode = !s.set.god_mode;
                            changed = true;
                            break;
                        case x2::input::HostCommand::AddCredit:
                            if (!s.in_intro && m.read16(build.var_ships) != 0 &&
                                m.read16(build.var_credits) < kMaxCredits) {
                                m.write16(build.var_credits, uint16_t(m.read16(build.var_credits) + 1));
                            }
                            break;
                        default:
                            break;
                    }
                    if (changed) {
                        s.apply(before);
                        restart_clocks();
                        s.save_settings();
                    }
                }
                if (quit)
                    break;
                uint64_t now = SDL_GetTicksNS();
                if (paused || menu_open) {
                    freeze(); // "Music in the menu" may have been switched
                    if (!audio_held && s.audio_out.is_open()) {
                        // Keep the queue a little above its target until the next pass (the 10 ms wait and a
                        // refresh).
                        static std::vector<int16_t> alone;
                        const size_t want = s.audio_out.target_frames() + size_t(s.paula.output_rate) / 30;
                        if (const size_t q = s.audio_out.queued_frames(); q < want) {
                            alone.resize((want - q) * 2);
                            s.music->render_alone(alone.data(), want - q);
                            s.audio_out.push(alone.data(), want - q);
                        }
                    }
                    delay = {};
                    pacer.reset(now);
                    restart_clocks();
                    s.display->redraw(view()); // hold the picture
                    SDL_Delay(10);
                    continue;
                }
                x2::modern::InterpPresenter* ip = s.presenter.interp();
                if (s.presenter.interpolating() && s.display->vsync()) {
                    // The display clocks the emulation: for each refresh, run the frames due by the time its picture
                    // will be shown (the input is read just before each), then show exactly that emulated time.
                    if (const float hz = s.display->refresh_hz(); hz > 20)
                        present_grid.set_mode_period(1e9 / hz);
                    if (!slot_pending) {
                        slot_at = present_grid.next(now);
                        slot_pending = true;
                    }
                    if ((frames_due = pacer.frames_due(slot_at + uint64_t(frame_ns) - 1)) != 0)
                        continue;
                    const double tau =
                        std::min(double(m.frame),
                                 double(m.frame) - (double(pacer.frames_since_origin()) - pacer.frames_at(slot_at)));
                    // Show ahead: each step is closed when the game has drawn it, before its swap, so the pictures up
                    // to known_until() are decided. The lead grows slowly and shrinks at once; time shown never goes
                    // back.
                    double tau_show = tau;
                    const bool playing = (m.read16(build.var_ships) != 0 || s.two.p1_out()) &&
                                         !s.presenter.menu_scene_recent(m.frame) && !s.presenter.shop_showing();
                    if (ip)
                        ip->capture.early_close = playing;
                    if (ip && playing) {
                        const double room = ip->known_until() - 0.05 - tau;
                        lead_limit = std::clamp(std::min(lead_limit + 0.001, room), kSafeLead, kMaxLead);
                        const double allowed = std::clamp(room, 0.0, lead_limit);
                        show_lead = std::min(allowed, show_lead + 0.05);
                        tau_show = std::max(tau + show_lead, last_tau_show);
                        last_tau_show = tau_show;
                    } else {
                        show_lead = last_tau_show = 0.0;
                        lead_limit = kSafeLead;
                    }
                    // The ship is drawn up to one pixel ahead, towards where the stick points. The lead changes by a
                    // fraction of a pixel per refresh: at 4K a whole pixel switched on or off for one picture is a
                    // visible jerk, and the game's state switches it often (the flash of a hit, the recoil of the
                    // guns, a direction held for a frame).
                    x2::modern::ShipInput ship;
                    uint32_t ship_record = 0;
                    if (playing && s.player_handler && lead_record && m.read32(lead_record + 2) == s.player_handler) {
                        ship_record = lead_record; // a frame can end with the game's lists half rebuilt
                    } else if (playing && s.player_handler) {
                        // Its record is in the first list, not always first in it: a new shot goes before it.
                        uint32_t record = m.read32(x2::modern::kDiskLayout.list_heads[0]) & m.chip_mask;
                        for (int guard = 0; guard < 256 && m.read16(record); ++guard) {
                            if (m.read32(record + 2) == s.player_handler) {
                                ship_record = record;
                                break;
                            }
                            record = m.read32(record + 0x12) & m.chip_mask;
                        }
                    }
                    if (ship_record != lead_record)
                        lead_x = lead_y = 0.0f;
                    lead_record = ship_record;
                    if (ship_record) {
                        const uint32_t draw = m.read32(ship_record + 6);
                        float want_x = 0.0f, want_y = 0.0f;
                        // (The push counter is negative while the ship is pushed; the recoil of its guns sets it to 1.)
                        if (int16_t(m.read16(build.var_pushback)) >= 0 && !m.read8(0xD84)) {
                            const auto joy = s.input->port(2, true);
                            want_x = float(int(joy.right) - int(joy.left));
                            want_y = float(int(joy.down) - int(joy.up));
                        }
                        if (draw != 0x128E && draw != 0x1368) // another picture of the ship: hold the lead as it is
                            want_x = lead_x, want_y = lead_y;
                        constexpr float kLeadStep = 1.0f / 3.0f; // of an Amiga pixel, per refresh
                        lead_x += std::clamp(want_x - lead_x, -kLeadStep, kLeadStep);
                        lead_y += std::clamp(want_y - lead_y, -kLeadStep, kLeadStep);
                        ship = {ship_record, lead_x, lead_y};
                    }
                    const uint64_t picture_at = SDL_GetTicksNS();
                    const x2::modern::Canvas c = s.presenter.at(tau_show, s.video.front(), ship);
                    const uint64_t shown_at = SDL_GetTicksNS();
                    delay.ready(shown_at);
                    const bool uploaded = s.display->upload(c.rgba, c.w, c.h, c.scale, s.in_intro);
                    away_since = SDL_GetTicksNS();
                    // The rescue thread steps in 3 ms after the refresh this picture is for.
                    away_limit = slot_at + 3'000'000 > away_since.load() ? slot_at + 3'000'000 - away_since.load() : 0;
                    away = true;
                    hold.unlock();
                    if (uploaded)
                        s.display->redraw(view());
                    const uint64_t handed_at = SDL_GetTicksNS();
                    // A present with vsync does not wait for the refresh by itself, and a clock drifts against it,
                    // which shows as a picture repeated now and then: the real vertical blank paces the pictures.
                    const bool vblank = s.display->wait_vblank();
                    now = vblank ? SDL_GetTicksNS() : finish_refresh(slot_at);
                    hold.lock();
                    away = false;
                    if (watch.last_vblank) {
                        ++watch.refreshes;
                        const double gap = double(now - watch.last_vblank) / present_grid.period();
                        if (vblank && s.set.gpu_busy && !s.set.gpu_checked && ++gpu_check.seen > gpu_check.kSkip) {
                            gpu_check.late += s.display->gpu_late();
                            // A refresh missed while the program itself was not the slow one
                            const double own = double(watch.game_ns + (shown_at - picture_at));
                            if (gap > 1.5 && own < 0.6 * present_grid.period())
                                ++gpu_check.missed;
                            if (gpu_check.seen == gpu_check.kSkip + gpu_check.kPictures) {
                                const bool slow = gpu_check.late > gpu_check.kPictures / 10 ||
                                                  gpu_check.missed > gpu_check.kPictures / 33;
                                std::printf("gpu: %u of %u pictures late, %u refreshes missed: the extra work %s\n",
                                            gpu_check.late, gpu_check.kPictures, gpu_check.missed,
                                            slow ? "is turned off" : "stays on");
                                s.set.gpu_checked = true;
                                if (slow) {
                                    s.set.gpu_busy = false;
                                    s.display->set_gpu_busy(false);
                                }
                                s.save_settings();
                            }
                        }
                        if (gap > 1.5) {
                            watch.missed += uint64_t(gap - 0.5);
                            if (watch.lines++ < 200)
                                std::printf("display: %d refresh(es) missed at %.1f s (game %.1f ms, picture %.1f ms, "
                                            "handing it to the GPU %.1f ms)\n",
                                            int(gap - 0.5), double(now) / 1e9, double(watch.game_ns) / 1e6,
                                            double(shown_at - picture_at) / 1e6, double(handed_at - shown_at) / 1e6);
                        }
                    }
                    watch.last_vblank = now;
                    watch.game_ns = 0;
                    delay.presented(now, present_grid.period());
                    present_grid.presented(now, vblank);
                    slot_pending = false;
                    continue;
                }
                slot_pending = false;
                show_lead = last_tau_show = 0.0;
                if (ip)
                    ip->capture.early_close = false;
                if (s.presenter.interpolating() && s.audio_out.is_open()) {
                    // Run the frames the clock owes, then one present per refresh (see acc_ns).
                    if (acc_ns >= frame_ns) {
                        acc_ns -= frame_ns;
                        frames_due = 1;
                        continue;
                    }
                    if (const float hz = s.display->refresh_hz(); hz > 20)
                        present_grid.set_mode_period(1e9 / hz);
                    const double period = present_grid.period();
                    const uint64_t at = present_grid.next(now);
                    if (!s.display->vsync() && at > now + 1'000'000)
                        SDL_DelayNS(at - now - 1'000'000);
                    // Behind the newest frame by what the interpolation needs: a step must be complete to be shown.
                    const double lag = x2::modern::PresentClock::kMargin + period / frame_ns;
                    const double tau = std::max(last_tau_g, double(m.frame) + acc_ns / frame_ns - lag);
                    last_tau_g = tau;
                    show(s.presenter.at(tau, s.video.front()));
                    now = after_present(at);
                    if (!vclock_init) {
                        vclock_init = true;
                        vclock_ns = vclock_prev = double(now);
                    } else {
                        double dt = period;
                        const int n = std::max(1, int(std::floor((double(now) - vclock_ns) / period + 0.5)));
                        if (n > 6)
                            vclock_ns = double(now); // a long stall: start again here, do not catch up
                        else {
                            vclock_ns += n * period;
                            vclock_ns += (double(now) - vclock_ns) * 0.05;
                            dt = std::max(0.2 * period, vclock_ns - vclock_prev);
                        }
                        vclock_prev = vclock_ns;
                        // The sound device keeps its own time: a tenth of a percent of speed keeps its queue at the
                        // target (a quarter more while it is nearly empty, after a start or a stall).
                        const double target = std::max(1.0, double(s.audio_out.target_frames()));
                        const double queued = double(s.audio_out.queued_frames());
                        double trim = std::clamp(-0.01 * (queued - target) / target, -0.002, 0.002);
                        if (queued < 0.4 * target)
                            trim += 0.25;
                        if (queued < 0.2 * target)
                            acc_ns += frame_ns; // nearly empty: one frame more now, not an underrun
                        acc_ns += dt * (1.0 + trim);
                        if (acc_ns > 6 * frame_ns)
                            acc_ns = frame_ns;
                    }
                    continue;
                }
                if (s.presenter.interpolating()) {
                    // One present per refresh, each showing the emulated time of the refresh it is displayed at.
                    if (const float hz = s.display->refresh_hz(); hz > 20)
                        present_grid.set_mode_period(1e9 / hz);
                    present_clock.lag = x2::modern::PresentClock::kMargin + present_grid.period() / frame_ns;
                    const uint64_t at = present_grid.next(now);
                    if (!s.display->vsync() && at > now + 1'000'000)
                        SDL_DelayNS(at - now - 1'000'000);
                    const double tau = present_clock.tau(at);
                    show(s.presenter.at(tau, s.video.front()));
                    now = after_present(at);
                }
                if (s.audio_out.is_open()) {
                    // The audio device is the master clock: run a frame whenever its queue falls below the target. If
                    // the device stops consuming, fall back to wall-clock pacing after 100 ms.
                    if (s.audio_out.queued_frames() < s.audio_out.target_frames() ||
                        now - last_frame_ns > 100'000'000) {
                        frames_due = 1;
                        last_frame_ns = now;
                        pacer.reset(now);
                    } else {
                        SDL_DelayNS(500'000);
                    }
                    continue;
                }
                frames_due = pacer.frames_due(now);
                if (!frames_due && !s.presenter.interpolating()) {
                    const uint64_t next = pacer.next_due_ns();
                    SDL_DelayNS(next > now + 1'000'000 ? next - now - 1'000'000 : 100'000);
                }
            }
            if (quit)
                break;
            if (opt.frames && f >= opt.frames)
                break;
        }
        if (const int code = run_one(f++, true); code >= 0) {
            stop_rescue();
            return code;
        }
    }
    stop_rescue();
    if (rescue_code >= 0)
        return rescue_code;

    if (window) {
        std::printf("audio: underruns %llu\n", (unsigned long long)s.audio_out.underruns());
        if (watch.refreshes)
            std::printf("display: %llu refreshes with low latency, %llu missed; %llu frames run while the display "
                        "held the program up\n",
                        (unsigned long long)watch.refreshes, (unsigned long long)watch.missed,
                        (unsigned long long)rescued);
        std::printf("input: a direction of port 2 went off for 3 frames or less %llu times\n",
                    (unsigned long long)s.input->short_gaps());
        s.audio_out.close();
        s.save_settings();
        menu.reset();
        s.input.reset();
        s.display.reset();
        SDL_Quit();
    }
    if (s.presenter.interp())
        s.presenter.interp()->detach(m);
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    Options opt;
    if (!x2::cli::parse_args(argc, argv, opt)) {
        x2::cli::usage();
        return 2;
    }
    if (opt.help) {
        x2::cli::usage();
        return 0;
    }
    if (opt.version) {
        std::printf("Xenon2 %s\n", X2_VERSION);
        return 0;
    }
    const std::string data = user_data_dir(opt);
    if (opt.print_data_dir) {
        std::printf("%s\n", data.c_str());
        return data.empty() ? 1 : 0;
    }

    if (opt.prepare) {
        std::error_code ec;
        fs::remove(data + "cache/ready", ec);
        if (ec)
            return 5;
    }
    if (opt.import_paths.size() == 1 && x2::import::looks_like_cdtv_game_image(opt.import_paths.front()))
        return 3;
    if (!opt.import_paths.empty()) {
        const std::string target = opt.assets.empty() ? data + "assets" : opt.assets;
        const int result = x2::import::import_cli(opt.import_paths, target, x2::import::ImportOptions{});
        if (!opt.prepare || result != 0)
            return result;
        std::puts("progress 0.1 Imported Amiga disks");
        std::fflush(stdout);
    }

    // ---- the saved options ----
    x2::Settings set;
    const bool window = !opt.headless;
    x2::modern::TurnArt::wait = opt.headless; // the same frames in every run
    const bool first_start = window && !data.empty() && !fs::exists(data + "options.json");
    if (window && !data.empty()) {
        std::error_code ec;
        fs::create_directories(data, ec);
        // The logs in the data folder (crash_log.h), also when a launcher or a terminal reads the output.
        if (!opt.prepare)
            x2::crashlog::start(data + "logs/", X2_RELEASE);
        std::string why;
        if (fs::exists(data + "options.json") && !x2::read_settings(data + "options.json", set, why))
            std::fprintf(stderr, "options.json: %s; using the defaults\n", why.c_str());
    }
    if (opt.fullscreen >= 0)
        set.fullscreen = opt.fullscreen == 1;
    if (const char* mode = SDL_getenv("RECOMPLAUNCHER_MODE"); mode && std::string(mode) == "bigpicture")
        set.fullscreen = true;
    x2::startup::spanish = set.language == "es";

    // ---- the imported disks ----
    bool imported_now = false; // the disks were imported in this run: a first start
    if (opt.assets.empty()) {
        if (data.empty())
            return 3;
        opt.assets = data + "assets";
        std::string why;
        imported_now = !x2::import::verify_assets(opt.assets, why);
        if (imported_now && !import_originals(data, opt.assets)) {
            if (window && !SDL_getenv("RECOMPLAUNCHER_DATA")) {
                if (!x2::startup::import_screen(opt.assets))
                    return 3;
                set.language = x2::startup::spanish ? "es" : "en";
            } else {
                std::fprintf(stderr, "Amiga disks required: %s\n", why.c_str());
                return 3;
            }
        }
    }
    x2::GameAssets assets;
    std::string error;
    if (!x2::load_game_assets(opt.assets, assets, error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 3;
    }
    if (assets.build->cdtv)
        return 3; // imported and kept for later; this program plays the Amiga disk release
    // An import may still hold the original retail bytes: apply the catalogue patch to the loaded copy.
    if (x2::is_retail_copylock_image(assets.game_image.data(), assets.game_image.size())) {
        const auto& catalogue = x2::import::builtin_catalogue();
        const auto sha = x2::import::sha1_hex(assets.game_image.data(), assets.game_image.size());
        if (catalogue.find_retail(sha) && !x2::import::apply_patch_ranges(assets.game_image, catalogue.patch, error)) {
            std::fprintf(stderr, "%s\n", error.c_str());
            return 3;
        }
    }
    if (opt.prepare && !opt.prepare_ost.empty()) {
        std::string msg;
        if (!import_mp3(opt, opt.prepare_ost, msg)) {
            // Not fatal: without the MP3 the game plays the Amiga music and keeps the intro at its own speed.
            std::fprintf(stderr, "Soundtrack not added: %s (the Amiga music will play)\n", msg.c_str());
        } else {
            std::puts(msg.c_str());
        }
    }
    if (!x2::startup::first_run(opt.assets, data, opt.headless))
        return 5;
    // Without RecompLauncher, a first start asks for the Megablast MP3 too, once the game is compiled.
    if (imported_now && window && !opt.prepare && !SDL_getenv("RECOMPLAUNCHER_DATA") && !has_megablast(opt))
        x2::startup::soundtrack_screen(
            [&](const std::string& path, std::string& msg) { return import_mp3(opt, path, msg); });
    if (opt.prepare) {
        if (!x2::atomic_file(data + "cache/ready", X2_CACHE_VERSION, error))
            return 5;
        std::puts("progress 1 Ready");
        return 0;
    }

    if (first_start && !opt.frames_set) {
        x2::startup::gpu_busy_screen();
        if (!x2::write_settings(data + "options.json", set, false, error)) // the next start is not the first
            std::fprintf(stderr, "options.json: %s\n", error.c_str());
    }

    Session session(opt, assets, window ? data : std::string());
    session.set = set;
    session.first_start = first_start;
    if (window && !opt.frames_set)
        opt.frames = 0; // until quit
    return run(session);
}
