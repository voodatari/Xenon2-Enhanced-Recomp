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
    // Not part of a profile: the window, the language and everything about latency. The rest of the latency choices
    // are fixed at what measured best: low latency, one frame queued on the GPU, the automatic frame delay, and the
    // late joystick reading where low latency cannot be used.
    bool fullscreen = true;
    std::string resolution = "auto"; // the full screen mode: "auto" (the desktop's) or "1920x1080" (16:9 at 60 Hz)
    std::string language = "en";     // en or es
    bool menu_frosted = true;        // the menu's background blurs the game behind it, like frosted glass
    int menu_opacity = 65;           // percent: the menu's background over the game
    int audio_latency = 45;          // ms
    // Extra GPU work after each picture, so its power saving does not lower the clock
    bool gpu_busy = true;
    // The profiles (the defaults are Amiga Enhanced)
    bool two_players = true;   // two ships at once
    bool ships_collide = true; // and they are solid to each other
    // Picture
    std::string extend = "mirror"; // off or mirror: scenery in a 16:9 canvas
    ShaderEffect shader = ShaderEffect::Fakelottes;
    bool shader_custom = false;
    std::string shader_settings;
    bool interp = true;           // interpolated frames at the display rate
    int interp_scale = 3;         // interpolation canvas, 1..4 x the Amiga resolution
    std::string zoom = "smooth";  // the zooming logos of the intro and the menus: original, smooth or native (whole
                                  // pixels, exact on every refresh)
    bool ships_on_top = true;     // the ship and its accessories are drawn above the enemies
    bool extend_bottom = true;    // the scroll goes on behind the status panel
    bool bottom_shade = false;    // semi-transparent there: the scroll is darkened
    bool smooth_turns = true;     // the enemies that turn do it smoothly instead of 45 degrees at a time
    bool turns_grid = true;       // ... in the original's own pixels
    std::string turns_type = "enemy"; // ... "single": one of the game's pictures, turned; "between": all of them, and
                                      // others made between each two; "enemy": what suits each one
    bool text_fade = true;        // the menu scenes' texts fade in and out
    bool level_fade = true;       // a level fades in when it starts and out when it is left
    bool font_smooth = true;      // the menu font's gradient in steps of one pixel
    std::string starfield = "on"; // the enhanced starfield of the menu scenes: off, on or lowres (on the 320 grid)
    // Sound
    int volume = 100, music_volume = 100, sfx_volume = 100;
    std::string music =
        "auto"; // auto (the MP3 soundtrack once it is added, else the Amiga music) or amiga (chosen by hand)
    // With the MP3 soundtrack: levels (each level its own file where there is one, 04-Level2.mp3 and on) or megablast
    // (Megablast in every level)
    std::string level_music = "levels";
    bool menu_music = true; // the MP3 music goes on while the menu is open (the game itself is held)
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
    int autofire_rate = 15;
    bool ship_inertia = false;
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
// The options that differ, as they are written in options.json ("key": value, ...), "" if none (for the session log).
std::string settings_changes(const Settings& before, const Settings& after);
// Writes a temporary file and renames it over `path`.
bool atomic_file(const std::string& path, const std::string& bytes, std::string& error);

} // namespace x2
