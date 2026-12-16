// SPDX-License-Identifier: GPL-3.0-or-later
// The options of the in-game menu, kept in <data dir>/options.json, and the three profiles:
// Amiga Enhanced and Amiga Original (fixed) and Custom (the last set of options that was neither).
#pragma once
#include "audio/reverb.h"

#include <string>

namespace x2 {

enum class FilterSetting { A500, A1200, None };
// Output shader of the Vulkan renderer (host/vulkan_effects.h); Off draws the picture as it is.
enum class ShaderEffect {
    Off,
    Scanlines,
    SoftCrt,
    FullCrt,
    CrtPi,
    CrtNesMini,
    FakeCrtGeom,
    Fakelottes,
    FakelottesGeom,
    kCount
};
const char* shader_name(ShaderEffect e);
bool parse_shader(const std::string& name, ShaderEffect& out);

struct Settings {
    // Not part of a profile: the window, the language and everything about latency. The defaults are the ones that give
    // the least latency.
    bool fullscreen = true;
    std::string resolution = "auto"; // the full screen mode: "auto" (the desktop's) or "1920x1080" (16:9 at 60 Hz)
    std::string language = "en";     // en or es
    int menu_opacity = 70;           // percent: the menu's background over the game
    int audio_latency = 20;          // ms
    bool late_input = true;          // hold each game step until its last frame before the stick is read
    bool low_latency = true;
    bool gpu_wait = true;
    int frame_delay = 1; // 0 off, 1 adaptive (the least latency), 2..6 = 2..10 ms
    // The profiles (the defaults are Amiga Enhanced)
    bool two_players = true; // two ships at once
    // Picture
    std::string extend = "mirror"; // off, edge or mirror: scenery in a 16:9 canvas
    ShaderEffect shader = ShaderEffect::Fakelottes;
    bool shader_custom = false;
    std::string shader_settings;
    bool interp = true;          // interpolated frames at the display rate
    int interp_scale = 4;        // interpolation canvas, 1..4 x the Amiga resolution
    std::string zoom = "native"; // the zooming logos of the intro and the menus: original, smooth or native (whole
                                 // pixels, exact on every refresh)
    bool font_smooth = true;     // the menu font's gradient in steps of one pixel
    bool starfield = true;       // the host's own starfield (denser, with streaks) in the menu scenes
    bool pixel_grid = false;     // experimental: interpolated gameplay moves in whole Amiga pixels, as the native zoom
    // Sound
    int volume = 100, music_volume = 100, sfx_volume = 100;
    std::string music =
        "auto"; // auto (the MP3 soundtrack once it is added, else the Amiga music) or amiga (chosen by hand)
    bool protect_music = true; // the tune keeps its voices through the sound effects
    bool voices16 = true;      // a new effect no longer cuts the one playing
    bool positional = true;    // effects panned by where they happen
    int pan_percent = 70;
    std::string reverb = "on"; // off or on (the ship's shots too)
    audio::RoomSettings room;
    FilterSetting filter = FilterSetting::None;
    float stereo_separation = 1.0f;
    // Game
    bool fast_cpu = true;
    bool autofire = false;
    int autofire_rate = 17;
    bool ship_inertia = false;
    int credits = 3;
    bool god_mode = false;       // cheat
    bool infinite_money = false; // cheat: both players' money is always full
    int start_level = 1;         // cheat: the level a new game starts in, 1..5
};

enum class Profile { Enhanced, Original, Custom };
// Sets the options a profile holds (Enhanced or Original).
void apply_preset(Settings& s, Profile p);
// The preset these options are exactly, else Custom.
Profile profile_of(const Settings& s);
// Copies the options a profile holds.
void copy_profile(const Settings& from, Settings& to);

// Reads the keys present in the file over `s`; unknown keys are ignored and bad values keep what `s` has.
bool read_settings(const std::string& path, Settings& s, std::string& error);
// `profile_only` writes only the options a profile holds (custom.json).
bool write_settings(const std::string& path, const Settings& s, bool profile_only, std::string& error);
// Writes a temporary file and renames it over `path`.
bool atomic_file(const std::string& path, const std::string& bytes, std::string& error);

} // namespace x2
