// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 the xenon2-recomp authors
#include "input/input.h"

#include "machine.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <sstream>

namespace x2::input {

namespace {
const char* const kActionNames[kActionCount] = {
    "p2_up",    "p2_down", "p2_left",      "p2_right", "p2_fire",  "p1_up",      "p1_down",     "p1_left",
    "p1_right", "p1_fire", "pause",        "reset",    "quit",     "fullscreen", "volume_down", "volume_up",
    "interp",   "wide",    "music_source", "autofire", "god_mode", "add_credit", "button2",     "menu",
};
static_assert(sizeof kActionNames / sizeof kActionNames[0] == kActionCount, "an action without a name");

std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r"), b = s.find_last_not_of(" \t\r");
    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

constexpr float kStickOn = 16000.0f / 32767.0f, kStickOff = 12800.0f / 32767.0f; // how far the stick is pushed
constexpr float kSectorMargin = 10.0f; // degrees past its sector before a direction changes

unsigned ticks_ms() {
    return unsigned(SDL_GetTicks() & 0xFFFFFFFFu);
} // --input-debug timestamps

// Key names for input.cfg must not depend on whether SDL's video driver has been initialised. SDL keeps one
// mutable name table and each backend renames a few entries in it at init (SDL_cocoakeyboard.m calls
// SDL_SetScancodeName(SDL_SCANCODE_LALT, "Left Option"), Windows uses "Left Windows" for LGUI, X11 and
// Wayland use "Menu" for Application), and SDL_GetScancodeFromName searches that same table. So a file the
// game writes with the window open says "Left Option", which --list-keys -- which never calls SDL_Init --
// cannot read back, and a file written on one platform cannot be read on another. We therefore write SDL's
// own platform-independent spelling and accept every platform's spelling when reading.
struct KeyAlias {
    const char* name;
    SDL_Scancode sc;
};
constexpr KeyAlias kCanonicalNames[] = {
    {"Left Alt", SDL_SCANCODE_LALT},  {"Right Alt", SDL_SCANCODE_RALT},          {"Left GUI", SDL_SCANCODE_LGUI},
    {"Right GUI", SDL_SCANCODE_RGUI}, {"Application", SDL_SCANCODE_APPLICATION},
};
constexpr KeyAlias kNameAliases[] = {
    {"Left Option", SDL_SCANCODE_LALT},   {"Right Option", SDL_SCANCODE_RALT}, {"Left Command", SDL_SCANCODE_LGUI},
    {"Right Command", SDL_SCANCODE_RGUI}, {"Left Windows", SDL_SCANCODE_LGUI}, {"Right Windows", SDL_SCANCODE_RGUI},
    {"Left Meta", SDL_SCANCODE_LGUI},     {"Right Meta", SDL_SCANCODE_RGUI},   {"Menu", SDL_SCANCODE_APPLICATION},
};

// The name written to input.cfg: the same on every platform, whatever SDL is currently calling the key.
const char* stable_key_name(SDL_Scancode sc) {
    for (const KeyAlias& a : kCanonicalNames)
        if (a.sc == sc)
            return a.name;
    return SDL_GetScancodeName(sc);
}

// Any platform's spelling of a key, plus whatever SDL currently accepts.
SDL_Scancode key_from_name(const std::string& name) {
    for (const KeyAlias& a : kCanonicalNames)
        if (SDL_strcasecmp(name.c_str(), a.name) == 0)
            return a.sc;
    for (const KeyAlias& a : kNameAliases)
        if (SDL_strcasecmp(name.c_str(), a.name) == 0)
            return a.sc;
    return SDL_GetScancodeFromName(name.c_str());
}

// Offset from P2Up / P1Up for a gamepad button, or -1: the d-pad steers, the bound buttons fire.
int gamepad_button_action(const PadBindings& pad, SDL_GamepadButton b) {
    switch (b) {
        case SDL_GAMEPAD_BUTTON_DPAD_UP:
            return 0;
        case SDL_GAMEPAD_BUTTON_DPAD_DOWN:
            return 1;
        case SDL_GAMEPAD_BUTTON_DPAD_LEFT:
            return 2;
        case SDL_GAMEPAD_BUTTON_DPAD_RIGHT:
            return 3;
        default:
            return std::find(pad.fire.begin(), pad.fire.end(), b) != pad.fire.end() &&
                           std::find(pad.turbo.begin(), pad.turbo.end(), b) == pad.turbo.end() &&
                           std::find(pad.dive.begin(), pad.dive.end(), b) == pad.dive.end()
                       ? 4
                       : -1;
    }
}

bool pad_any_held(SDL_Gamepad* p, const std::vector<SDL_GamepadButton>& buttons,
                  const std::vector<SDL_GamepadButton>& except = {}) {
    for (SDL_GamepadButton b : buttons)
        if (SDL_GetGamepadButton(p, b) && std::find(except.begin(), except.end(), b) == except.end())
            return true;
    return false;
}

struct PadName {
    const char* name;
    SDL_GamepadButton button;
};
constexpr PadName kPadNames[] = {
    {"south", SDL_GAMEPAD_BUTTON_SOUTH},
    {"east", SDL_GAMEPAD_BUTTON_EAST},
    {"west", SDL_GAMEPAD_BUTTON_WEST},
    {"north", SDL_GAMEPAD_BUTTON_NORTH},
    {"left_shoulder", SDL_GAMEPAD_BUTTON_LEFT_SHOULDER},
    {"right_shoulder", SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER},
    {"start", SDL_GAMEPAD_BUTTON_START},
    {"back", SDL_GAMEPAD_BUTTON_BACK},
    {"left_stick", SDL_GAMEPAD_BUTTON_LEFT_STICK},
    {"right_stick", SDL_GAMEPAD_BUTTON_RIGHT_STICK},
};

// What a key types into the high-score name (the game's letters are A-Z, the full stop and the digits), or 0.
char typed_char(SDL_Scancode sc) {
    if (sc >= SDL_SCANCODE_A && sc <= SDL_SCANCODE_Z)
        return char('A' + (sc - SDL_SCANCODE_A));
    if (sc >= SDL_SCANCODE_1 && sc <= SDL_SCANCODE_9)
        return char('1' + (sc - SDL_SCANCODE_1));
    if (sc >= SDL_SCANCODE_KP_1 && sc <= SDL_SCANCODE_KP_9)
        return char('1' + (sc - SDL_SCANCODE_KP_1));
    switch (sc) {
        case SDL_SCANCODE_0:
        case SDL_SCANCODE_KP_0:
            return '0';
        case SDL_SCANCODE_PERIOD:
        case SDL_SCANCODE_KP_PERIOD:
            return '.';
        case SDL_SCANCODE_BACKSPACE:
            return '\b';
        case SDL_SCANCODE_RETURN:
        case SDL_SCANCODE_KP_ENTER:
            return '\n';
        default:
            return 0;
    }
}
} // namespace

const char* pad_button_name(SDL_GamepadButton b) {
    for (const PadName& n : kPadNames)
        if (n.button == b)
            return n.name;
    return "?";
}

bool pad_button_from_name(const std::string& name, SDL_GamepadButton& out) {
    for (const PadName& n : kPadNames)
        if (SDL_strcasecmp(name.c_str(), n.name) == 0) {
            out = n.button;
            return true;
        }
    return false;
}

const std::vector<SDL_GamepadButton>& bindable_pad_buttons() {
    static const std::vector<SDL_GamepadButton> v = [] {
        std::vector<SDL_GamepadButton> out;
        for (const PadName& n : kPadNames)
            out.push_back(n.button);
        return out;
    }();
    return v;
}

std::string key_label(SDL_Scancode sc) {
    const char* n = SDL_GetScancodeName(sc);
    return n && *n ? std::string(n) : std::string(stable_key_name(sc));
}

const char* action_name(int action) {
    return action >= 0 && action < kActionCount ? kActionNames[action] : "?";
}

namespace {
// The host actions, identical on every platform: the Amiga keyboard has no F11/F12 and none of these reach
// the game ($7954 handles P, ESC and Space only).
void host_defaults(Bindings& b) {
    b.keys[HostPause] = {SDL_SCANCODE_PAUSE, SDL_SCANCODE_F9};
    b.keys[HostReset] = {SDL_SCANCODE_F12};
    b.keys[HostQuit] = {SDL_SCANCODE_F10};
    b.keys[HostFullscreen] = {SDL_SCANCODE_F11};
    b.keys[HostVolumeDown] = {SDL_SCANCODE_F7};
    b.keys[HostVolumeUp] = {SDL_SCANCODE_F8};
    b.keys[HostMenu] = {SDL_SCANCODE_F1};
    b.keys[HostInterp] = {SDL_SCANCODE_F3};
    // Keys the Amiga keyboard does not have (fn + Left / Right / Down / Up on a Mac laptop).
    b.keys[HostWide] = {SDL_SCANCODE_END};
    b.keys[HostMusic] = {SDL_SCANCODE_PAGEUP};
    // Assists and cheats. Keys away from both play clusters (arrows/Z/X and WASD/Shift), present on every
    // keyboard, unbound by the game, and with no system meaning unmodified. Insert is fn+Return on a Mac
    // laptop, so macOS gets Cmd combinations too (host_command_for_gui).
    // Turbo fire, held: X, beside Z (fire), as B beside A on a gamepad.
    b.keys[HostAutofire] = {SDL_SCANCODE_X};
    b.keys[HostGodMode] = {SDL_SCANCODE_BACKSPACE};
    b.keys[HostAddCredit] = {SDL_SCANCODE_INSERT};
    // The CDTV joypad's second button (B). Nothing in the disk builds reads it; the CDTV release polls it in its menus.
    // C sits beside Z and X, which are fire, and is unbound by the game; a gamepad's shoulder buttons do the same.
    b.keys[HostButton2] = {SDL_SCANCODE_C};
}
} // namespace

Bindings default_bindings() {
    Bindings b;
    b.keys[P2Up] = {SDL_SCANCODE_UP};
    b.keys[P2Down] = {SDL_SCANCODE_DOWN};
    b.keys[P2Left] = {SDL_SCANCODE_LEFT};
    b.keys[P2Right] = {SDL_SCANCODE_RIGHT};
#ifdef __APPLE__
    // No Ctrl: Ctrl + the arrow keys are system-wide shortcuts on macOS (Ctrl+Left/Right switch Spaces,
    // Ctrl+Up opens Mission Control, Ctrl+Down App Expose), so holding fire and steering moved the window
    // and changed the focus instead of shooting. Option is free, and Z/X are the usual two-key arcade pair.
    b.keys[P2Fire] = {SDL_SCANCODE_Z, SDL_SCANCODE_LALT, SDL_SCANCODE_RALT};
#else
    // Z and X first: Windows' "show location of pointer when I press the CTRL key" accessibility setting draws
    // a ring around the pointer on every Ctrl press, which is constant while firing, and Ctrl is the kind of
    // key a desktop is apt to claim. Ctrl stays bound, because that is what the Amiga used.
    b.keys[P2Fire] = {SDL_SCANCODE_Z, SDL_SCANCODE_LCTRL, SDL_SCANCODE_RCTRL};
#endif
    b.keys[P1Up] = {SDL_SCANCODE_W};
    b.keys[P1Down] = {SDL_SCANCODE_S};
    b.keys[P1Left] = {SDL_SCANCODE_A};
    b.keys[P1Right] = {SDL_SCANCODE_D};
    b.keys[P1Fire] = {SDL_SCANCODE_LSHIFT};
    host_defaults(b);
    return b;
}

std::vector<Bindings> historical_default_sets() {
    std::vector<Bindings> sets;
    sets.push_back(default_bindings()); // version 7: the current table

    Bindings v6 = sets.front(); // version 6: X was fire too, and Tab switched autofire on and off
    v6.keys[HostAutofire] = {SDL_SCANCODE_TAB};
#ifdef __APPLE__
    v6.keys[P2Fire] = {SDL_SCANCODE_Z, SDL_SCANCODE_X, SDL_SCANCODE_LALT, SDL_SCANCODE_RALT};
#else
    v6.keys[P2Fire] = {SDL_SCANCODE_Z, SDL_SCANCODE_X, SDL_SCANCODE_LCTRL, SDL_SCANCODE_RCTRL};
#endif
    sets.push_back(v6);

    Bindings v5 = v6; // version 5: there was no menu action
    v5.keys[HostMenu].clear();
    sets.push_back(v5);

    Bindings v4 = v5; // version 4: before the second button
    v4.keys[HostButton2].clear();
    sets.push_back(v4);

    Bindings v2 = v4; // version 2: the macOS-safe bindings, before the assists existed
    v2.keys[HostAutofire].clear();
    v2.keys[HostGodMode].clear();
    v2.keys[HostAddCredit].clear();
    sets.push_back(v2);
#ifndef __APPLE__
    // Windows and Linux led the fire keys with Ctrl for part of version 2's life; Z and X took the lead
    // later, without a format bump. Both orders came from us, so both must be recognised.
    Bindings v2_ctrl_first = v2;
    v2_ctrl_first.keys[P2Fire] = {SDL_SCANCODE_LCTRL, SDL_SCANCODE_RCTRL, SDL_SCANCODE_Z};
    sets.push_back(v2_ctrl_first);
#endif

    Bindings v1 = v2; // version 1, up to and including 0.1.0: no keyboard grab, and Ctrl fire everywhere
    v1.keys[P2Fire] = {SDL_SCANCODE_LCTRL, SDL_SCANCODE_RCTRL, SDL_SCANCODE_Z};
    sets.push_back(v1);
    return sets;
}

HostCommand host_command_for_gui(SDL_Scancode sc) {
    switch (sc) {
        case SDL_SCANCODE_1:
            return HostCommand::Menu; // as F1
        case SDL_SCANCODE_3:
            return HostCommand::Interp; // F3
        case SDL_SCANCODE_7:
            return HostCommand::VolumeDown; // F7
        case SDL_SCANCODE_8:
            return HostCommand::VolumeUp; // F8
        case SDL_SCANCODE_9:
            return HostCommand::Pause; // F9
        case SDL_SCANCODE_F:
            return HostCommand::Fullscreen; // F11 (the menu's own toggle is Ctrl+Cmd+F)
        case SDL_SCANCODE_R:
            return HostCommand::Reset; // F12
        case SDL_SCANCODE_E:
            return HostCommand::Wide; // End
        case SDL_SCANCODE_K:
            return HostCommand::Music; // Page Up
        case SDL_SCANCODE_I:
            return HostCommand::GodMode; // Backspace
        case SDL_SCANCODE_0:
            return HostCommand::AddCredit; // Insert ("insert coin")
        default:
            return HostCommand::None;
    }
}

bool parse_bindings(const std::string& text, Bindings& b, std::string& error) {
    std::istringstream in(text);
    std::string line;
    bool ok = true, dive_mentioned = false;
    int n = 0;
    while (std::getline(in, line)) {
        ++n;
        line = trim(line.substr(0, line.find('#')));
        if (line.empty())
            continue;
        size_t eq = line.find('=');
        std::string name = trim(line.substr(0, eq));
        int action = -1;
        for (int a = 0; a < kActionCount; ++a)
            if (name == kActionNames[a])
                action = a;
        std::vector<SDL_GamepadButton>* pad_list = name == "pad_fire"      ? &b.pad.fire
                                                   : name == "pad_turbo"   ? &b.pad.turbo
                                                   : name == "pad_dive"    ? &b.pad.dive
                                                   : name == "pad_button2" ? &b.pad.button2
                                                   : name == "pad_menu"    ? &b.pad.menu
                                                                           : nullptr;
        if (pad_list && eq != std::string::npos) {
            std::vector<SDL_GamepadButton> buttons;
            std::istringstream list(line.substr(eq + 1));
            std::string item;
            while (std::getline(list, item, ',')) {
                item = trim(item);
                if (item.empty())
                    continue;
                SDL_GamepadButton gb;
                if (!pad_button_from_name(item, gb)) {
                    error += "line " + std::to_string(n) + ": unknown gamepad button '" + item + "'\n";
                    ok = false;
                    continue;
                }
                buttons.push_back(gb);
            }
            *pad_list = buttons;
            dive_mentioned |= pad_list == &b.pad.dive;
            continue;
        }
        if (eq == std::string::npos || action < 0) {
            if (name == "scale_down" || name == "scale_up" || name == "filter" || name == "aspect" ||
                name == "hd_panel" || name == "grab" || name == "faithful" || name == "protect_music")
                continue;
            error += "line " + std::to_string(n) + ": unknown action '" + name + "'\n";
            ok = false;
            continue;
        }
        std::vector<SDL_Scancode> keys;
        std::istringstream list(line.substr(eq + 1));
        std::string key;
        while (std::getline(list, key, ',')) {
            key = trim(key);
            if (key.empty())
                continue;
            SDL_Scancode sc = key_from_name(key);
            if (sc == SDL_SCANCODE_UNKNOWN) {
                error += "line " + std::to_string(n) + ": unknown key '" + key + "'\n";
                ok = false;
                continue;
            }
            keys.push_back(sc);
        }
        b.keys[size_t(action)] = keys;
    }
    // A file without a pad_dive line is from before the button: X was fire then. The old fire list gives it up; a
    // button the file uses for something else stays where the player put it.
    if (!dive_mentioned) {
        if (b.pad.fire == std::vector<SDL_GamepadButton>{SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_WEST,
                                                         SDL_GAMEPAD_BUTTON_NORTH})
            b.pad.fire = PadBindings{}.fire;
        for (const auto* used : {&b.pad.fire, &b.pad.turbo, &b.pad.button2, &b.pad.menu})
            for (SDL_GamepadButton gb : *used)
                b.pad.dive.erase(std::remove(b.pad.dive.begin(), b.pad.dive.end(), gb), b.pad.dive.end());
    }
    return ok;
}

std::string format_bindings(const Bindings& b) {
    std::string s = "# x2recomp input bindings: action = key, key (SDL scancode names). Delete this file to\n"
                    "# restore the defaults. Unbound keys go to the game as Amiga keys (P pause, ESC menu).\n"
                    "# version: " +
                    std::to_string(kBindingsVersion) +
                    " -- a file you have edited is never changed by the game; new defaults in a later\n"
                    "# version are only taken up by a file that still holds the old ones (kept as input.cfg.bak).\n";
    for (int a = 0; a < kActionCount; ++a) {
        s += kActionNames[a];
        s += " =";
        for (size_t i = 0; i < b.keys[size_t(a)].size(); ++i) {
            s += i ? ", " : " ";
            s += stable_key_name(b.keys[size_t(a)][i]);
        }
        s += "\n";
    }
    s += "# Gamepad buttons (the d-pad and the left stick always steer): south, east, west, north, left_shoulder, "
         "right_shoulder,\n"
         "# start, back, left_stick, right_stick. south is A on an Xbox pad and Cross on a PlayStation one.\n";
    auto pad_line = [&](const char* name, const std::vector<SDL_GamepadButton>& v) {
        s += name;
        s += " =";
        for (size_t i = 0; i < v.size(); ++i) {
            s += i ? ", " : " ";
            s += pad_button_name(v[i]);
        }
        s += "\n";
    };
    pad_line("pad_fire", b.pad.fire);
    pad_line("pad_turbo", b.pad.turbo);
    pad_line("pad_dive", b.pad.dive);
    pad_line("pad_button2", b.pad.button2);
    pad_line("pad_menu", b.pad.menu);
    return s;
}

int bindings_version(const std::string& text) {
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        std::string s = trim(line);
        if (s.empty() || s[0] != '#')
            continue;
        size_t at = s.find("version:");
        if (at == std::string::npos)
            continue;
        int v = std::atoi(trim(s.substr(at + 8)).c_str());
        if (v > 0)
            return v;
    }
    return 1;
}

int find_binding_conflict(const Bindings& b, int action, SDL_Scancode sc) {
    for (int a = 0; a < kActionCount; ++a) {
        if (a == action)
            continue;
        const auto& keys = b.keys[size_t(a)];
        if (std::find(keys.begin(), keys.end(), sc) != keys.end())
            return a;
    }
    return -1;
}

bool is_game_key(SDL_Scancode sc) {
    return sc == SDL_SCANCODE_P || sc == SDL_SCANCODE_ESCAPE || sc == SDL_SCANCODE_SPACE;
}

CfgAction classify_bindings_file(const std::string& text) {
    if (bindings_version(text) >= kBindingsVersion)
        return CfgAction::Keep;
    // Mark every action as not-mentioned, then see which lines the file actually carries.
    Bindings seen;
    seen.keys.fill({SDL_SCANCODE_UNKNOWN});
    std::string err;
    if (!parse_bindings(text, seen, err))
        return CfgAction::Keep; // not fully understood: leave it alone
    // A file we wrote ourselves at any earlier version must be recognised, or the user would never see new
    // defaults again. The version marker says which set to expect, but not reliably enough to rely on alone
    // (see historical_default_sets), so the file counts as ours if every binding it mentions matches any set
    // we have ever written. Such a file holds no choice of the user's to lose. Anything else is theirs.
    for (const Bindings& old : historical_default_sets()) {
        bool ours = true;
        for (int a = 0; a < kActionCount && ours; ++a) {
            const auto& k = seen.keys[size_t(a)];
            if (k.size() == 1 && k[0] == SDL_SCANCODE_UNKNOWN)
                continue; // the file does not mention it
            ours = k == old.keys[size_t(a)];
        }
        if (ours)
            return CfgAction::Upgrade;
    }
    return CfgAction::Keep;
}

namespace {
bool read_file(const std::string& path, std::string& text) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f)
        return false;
    char buf[4096];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0)
        text.append(buf, n);
    std::fclose(f);
    return true;
}

bool write_file(const std::string& path, const std::string& text) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f)
        return false;
    bool ok = std::fwrite(text.data(), 1, text.size(), f) == text.size();
    std::fclose(f);
    return ok;
}
} // namespace

namespace {
// Appended to the note of any file that still fires on Ctrl, since that is the one binding that actively
// fights the host on macOS.
void warn_about_ctrl(LoadedBindings& r) {
#ifdef __APPLE__
    for (int a = 0; a < kJoystickActionCount; ++a)
        for (SDL_Scancode sc : r.bindings.keys[size_t(a)])
            if (sc == SDL_SCANCODE_LCTRL || sc == SDL_SCANCODE_RCTRL) {
                r.note += "\n  warning: this file binds Ctrl to " + std::string(action_name(a)) +
                          ", and Ctrl + an arrow key is a macOS system shortcut (Spaces, Mission Control):\n"
                          "  playing with it held will move windows and change the focus. Z, X and Option are free.";
                return;
            }
#else
    (void)r;
#endif
}
} // namespace

LoadedBindings preview_bindings(const std::string& dir) {
    LoadedBindings r;
    r.bindings = default_bindings();
    if (dir.empty()) {
        r.error = "no per-user data directory\n";
        return r;
    }
    r.path = dir + "input.cfg";
    std::string text;
    if (!read_file(r.path, text)) {
        r.state = CfgState::NoFile;
        r.note = "no file yet; the defaults below will be written on the next start";
        return r;
    }
    if (classify_bindings_file(text) == CfgAction::Upgrade) {
        // Keep the new defaults in `bindings`: they are what will apply, and what the caller should show.
        r.state = CfgState::WouldUpgrade;
        r.note = "this file holds the old defaults, so the game will upgrade it to version " +
                 std::to_string(kBindingsVersion) +
                 " on its next start\n  (the old file is kept as input.cfg.bak). The bindings below are the new ones.";
        return r;
    }
    parse_bindings(text, r.bindings, r.error);
    if (bindings_version(text) < kBindingsVersion) {
        r.state = CfgState::Customised;
        r.note = "your own bindings, kept as they are (delete the file for this platform's defaults)";
        // A file older than version 6 has no `menu` line, so it takes the default F1 -- unless the file itself binds
        // F1. The file's choice wins: the menu then has no key, and the gamepad's menu button and the Cmd combination
        // still open it.
        bool mentions_menu = false;
        std::istringstream in(text);
        for (std::string line; std::getline(in, line);) {
            line = trim(line.substr(0, line.find('#')));
            if (line.compare(0, 4, "menu") == 0 && trim(line.substr(4)).compare(0, 1, "=") == 0)
                mentions_menu = true;
        }
        if (!mentions_menu) {
            auto& menu_keys = r.bindings.keys[HostMenu];
            for (size_t i = menu_keys.size(); i-- > 0;) {
                const int other = find_binding_conflict(r.bindings, HostMenu, menu_keys[i]);
                if (other < 0)
                    continue;
                r.note += "\n  F1 now opens the in-game menu, but this file binds " + key_label(menu_keys[i]) + " to " +
                          action_name(other) +
                          ", so the menu has no key here: open it with Start on a gamepad, or bind `menu` in the "
                          "Controls page or input.cfg.";
                menu_keys.erase(menu_keys.begin() + long(i));
            }
        }
    } else {
        r.state = CfgState::Current;
    }
    warn_about_ctrl(r);
    return r;
}

LoadedBindings load_bindings(const std::string& dir) {
    LoadedBindings r = preview_bindings(dir);
    if (r.path.empty())
        return r;
    if (r.state == CfgState::NoFile) {
        r.note = write_file(r.path, format_bindings(r.bindings)) ? "written with this platform's defaults"
                                                                 : "cannot be written; using the defaults";
        return r;
    }
    if (r.state == CfgState::WouldUpgrade) {
        std::string text;
        read_file(r.path, text);
        if (write_file(r.path + ".bak", text) && write_file(r.path, format_bindings(r.bindings))) {
            r.note = "upgraded to the version " + std::to_string(kBindingsVersion) +
                     " defaults (the old file is now input.cfg.bak)";
        } else { // could not replace it: go on with what it says, and say so
            r.bindings = default_bindings();
            parse_bindings(text, r.bindings, r.error);
            r.state = CfgState::Customised;
            r.note = "holds the old defaults but could not be rewritten; using what it says";
            warn_about_ctrl(r);
        }
    }
    return r;
}

bool save_bindings_file(const std::string& dir, const Bindings& b, std::string& why) {
    if (dir.empty()) {
        why = "no per-user data directory";
        return false;
    }
    const std::string path = dir + "input.cfg", tmp = path + ".tmp";
    if (!write_file(tmp, format_bindings(b))) {
        why = "cannot write " + tmp;
        return false;
    }
    std::error_code ec;
    std::filesystem::rename(tmp, path, ec);
    if (ec) {
        why = "cannot replace " + path + ": " + ec.message();
        std::filesystem::remove(tmp, ec);
        return false;
    }
    return true;
}

int amiga_rawkey(SDL_Scancode sc) {
    // Letters by keyboard row: QWERTYUIOP = $10-$19, ASDFGHJKL = $20-$28, ZXCVBNM = $31-$37.
    static const char* const rows[3] = {"QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM"};
    static const int row_base[3] = {0x10, 0x20, 0x31};
    if (sc >= SDL_SCANCODE_A && sc <= SDL_SCANCODE_Z) {
        char c = char('A' + (sc - SDL_SCANCODE_A));
        for (int r = 0; r < 3; ++r)
            for (int i = 0; rows[r][i]; ++i)
                if (rows[r][i] == c)
                    return row_base[r] + i;
    }
    if (sc >= SDL_SCANCODE_1 && sc <= SDL_SCANCODE_9)
        return 0x01 + (sc - SDL_SCANCODE_1);
    if (sc >= SDL_SCANCODE_F1 && sc <= SDL_SCANCODE_F10)
        return 0x50 + (sc - SDL_SCANCODE_F1);
    switch (sc) {
        case SDL_SCANCODE_0:
            return 0x0A;
        case SDL_SCANCODE_GRAVE:
            return 0x00;
        case SDL_SCANCODE_MINUS:
            return 0x0B;
        case SDL_SCANCODE_EQUALS:
            return 0x0C;
        case SDL_SCANCODE_BACKSLASH:
            return 0x0D;
        case SDL_SCANCODE_LEFTBRACKET:
            return 0x1A;
        case SDL_SCANCODE_RIGHTBRACKET:
            return 0x1B;
        case SDL_SCANCODE_SEMICOLON:
            return 0x29;
        case SDL_SCANCODE_APOSTROPHE:
            return 0x2A;
        case SDL_SCANCODE_NONUSHASH:
            return 0x2B;
        case SDL_SCANCODE_NONUSBACKSLASH:
            return 0x30;
        case SDL_SCANCODE_COMMA:
            return 0x38;
        case SDL_SCANCODE_PERIOD:
            return 0x39;
        case SDL_SCANCODE_SLASH:
            return 0x3A;
        case SDL_SCANCODE_SPACE:
            return 0x40;
        case SDL_SCANCODE_BACKSPACE:
            return 0x41;
        case SDL_SCANCODE_TAB:
            return 0x42;
        case SDL_SCANCODE_KP_ENTER:
            return 0x43;
        case SDL_SCANCODE_RETURN:
            return 0x44;
        case SDL_SCANCODE_ESCAPE:
            return 0x45;
        case SDL_SCANCODE_DELETE:
            return 0x46;
        case SDL_SCANCODE_KP_MINUS:
            return 0x4A;
        case SDL_SCANCODE_UP:
            return 0x4C;
        case SDL_SCANCODE_DOWN:
            return 0x4D;
        case SDL_SCANCODE_RIGHT:
            return 0x4E;
        case SDL_SCANCODE_LEFT:
            return 0x4F;
        case SDL_SCANCODE_KP_0:
            return 0x0F;
        case SDL_SCANCODE_KP_1:
            return 0x1D;
        case SDL_SCANCODE_KP_2:
            return 0x1E;
        case SDL_SCANCODE_KP_3:
            return 0x1F;
        case SDL_SCANCODE_KP_4:
            return 0x2D;
        case SDL_SCANCODE_KP_5:
            return 0x2E;
        case SDL_SCANCODE_KP_6:
            return 0x2F;
        case SDL_SCANCODE_KP_PERIOD:
            return 0x3C;
        case SDL_SCANCODE_KP_7:
            return 0x3D;
        case SDL_SCANCODE_KP_8:
            return 0x3E;
        case SDL_SCANCODE_KP_9:
            return 0x3F;
        case SDL_SCANCODE_KP_LEFTPAREN:
            return 0x5A;
        case SDL_SCANCODE_KP_RIGHTPAREN:
            return 0x5B;
        case SDL_SCANCODE_KP_DIVIDE:
            return 0x5C;
        case SDL_SCANCODE_KP_MULTIPLY:
            return 0x5D;
        case SDL_SCANCODE_KP_PLUS:
            return 0x5E;
        case SDL_SCANCODE_HELP:
        case SDL_SCANCODE_INSERT:
            return 0x5F;
        case SDL_SCANCODE_LSHIFT:
            return 0x60;
        case SDL_SCANCODE_RSHIFT:
            return 0x61;
        case SDL_SCANCODE_CAPSLOCK:
            return 0x62;
        case SDL_SCANCODE_LCTRL:
        case SDL_SCANCODE_RCTRL:
            return 0x63;
        case SDL_SCANCODE_LALT:
            return 0x64;
        case SDL_SCANCODE_RALT:
            return 0x65;
        case SDL_SCANCODE_LGUI:
            return 0x66;
        case SDL_SCANCODE_RGUI:
            return 0x67;
        default:
            return -1;
    }
}

std::string window_mode_suffix(const WindowModes& m) {
    std::string s;
    if (m.keyboard_grabbed)
        s += " [keyboard grabbed]";
    if (m.protect_music)
        s += " [protect music]";
    if (m.god_mode)
        s += " [CHEAT: god mode]";
    else if (m.cheat_used)
        s += " [CHEAT used]";
    return s;
}

void AutofirePolicy::set_rate(int pulses_per_second) {
    rate_ = pulses_per_second < 1 ? 1 : pulses_per_second > 25 ? 25 : pulses_per_second;
}

int AutofirePolicy::period_frames() const {
    // 50 emulated frames a second. Never below 2: a pulse needs a frame off to be an edge at all.
    const int p = (50 + rate_ / 2) / rate_;
    return p < 2 ? 2 : p;
}

bool AutofirePolicy::fire(bool held, bool turbo) {
    if (!turbo) {
        turbo_frames_ = 0;
        engaged_ = false;
        return held;
    }
    // Outside a running game the turbo button is plain fire, so the menus and the shop -- which read the same
    // press as a selection -- behave as they always did.
    const int n = turbo_frames_++;
    engaged_ = in_game_;
    return held || !in_game_ || n % period_frames() == 0;
}

InputManager::~InputManager() {
    for (SDL_Gamepad* p : pads_)
        SDL_CloseGamepad(p);
}

void InputManager::open_connected() {
    int count = 0;
    SDL_JoystickID* ids = SDL_GetGamepads(&count);
    for (int i = 0; ids && i < count; ++i)
        open_pad(ids[i]);
    SDL_free(ids);
}

void InputManager::open_pad(SDL_JoystickID id) {
    for (SDL_Gamepad* p : pads_)
        if (SDL_GetGamepadID(p) == id)
            return;
    if (SDL_Gamepad* p = SDL_OpenGamepad(id)) {
        pads_.push_back(p);
        std::printf("gamepad connected: %s (drives port %d)\n", SDL_GetGamepadName(p), pads_.size() == 1 ? 2 : 1);
    }
}

void InputManager::set_bindings(Bindings b) {
    forget_held("bindings changed", true);
    bindings_ = std::move(b);
}

void InputManager::release_all(const char* why) {
    forget_held(why, true);
}

void InputManager::set_text_entry(bool on) {
    if (on == text_entry_)
        return;
    text_entry_ = on;
    typed_.clear();
    if (debug_)
        std::printf("[input] name entry %s\n", on ? "on" : "off");
}

char InputManager::take_typed() {
    if (typed_.empty())
        return 0;
    const char c = typed_.front();
    typed_.pop_front();
    return c;
}

bool InputManager::button2() const {
    if (action_held(HostButton2))
        return true;
    if (!pads_.empty())
        return pad_any_held(pads_[0], bindings_.pad.button2);
    return false;
}

bool InputManager::action_held(int action) const {
    for (SDL_Scancode sc : bindings_.keys[size_t(action)])
        if (std::find(held_.begin(), held_.end(), sc) != held_.end())
            return true;
    return false;
}

int InputManager::bound_action(SDL_Scancode sc) const {
    for (int a = 0; a < kActionCount; ++a) {
        const auto& keys = bindings_.keys[size_t(a)];
        if (std::find(keys.begin(), keys.end(), sc) != keys.end())
            return a;
    }
    return -1;
}

void InputManager::forget_held(const char* why, bool drop_taps) {
    // The key-ups went to whoever has the focus now, so nothing is held any more. Release the keys the game
    // was told about, or it keeps seeing them down.
    int released = 0;
    for (SDL_Scancode sc : held_) {
        if (bound_action(sc) >= 0)
            continue; // never sent as an Amiga key
        int code = amiga_rawkey(sc);
        if (code >= 0) {
            keys_.push_back({uint8_t(code), true});
            ++released;
        }
    }
    if (debug_ && (!held_.empty() || released))
        std::printf("[input] %u %s: dropped %zu held, released %d amiga\n", ticks_ms(), why, held_.size(), released);
    held_.clear();
    if (drop_taps) {
        latched_.fill(false);
        turbo_latched_.fill(false);
    }
}

void InputManager::log_grab(bool on, const char* why) {
    if (debug_)
        std::printf("[input] %u grab %s (%s)\n", ticks_ms(), on ? "on" : "off", why);
}

HostCommand InputManager::handle_event(const SDL_Event& e) {
    switch (e.type) {
        case SDL_EVENT_QUIT:
            return HostCommand::Quit;
        case SDL_EVENT_WINDOW_FOCUS_GAINED:
            // Drop whatever looked held, but keep a tap that has not reached a frame yet: the events of a press
            // that arrives with the focus are still owed a frame.
            focused_ = true;
            forget_held("focus gained", false);
            return HostCommand::None;
        case SDL_EVENT_WINDOW_FOCUS_LOST:
            focused_ = false;
            forget_held("focus lost", true);
            return HostCommand::None;
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN: {
            // Buttons are sampled once per emulated frame; latch the press so a tap between two frames counts.
            int base = -1;
            for (size_t i = 0; i < pads_.size() && base < 0; ++i)
                if (SDL_GetGamepadID(pads_[i]) == e.gbutton.which)
                    base = i == 0 ? P2Up : P1Up;
            const SDL_GamepadButton pressed = SDL_GamepadButton(e.gbutton.button);
            if (std::find(bindings_.pad.menu.begin(), bindings_.pad.menu.end(), pressed) != bindings_.pad.menu.end()) {
                if (debug_)
                    std::printf("[input] %u pad button %s -> menu\n", ticks_ms(), pad_button_name(pressed));
                return HostCommand::Menu;
            }
            if (base >= 0 &&
                std::find(bindings_.pad.turbo.begin(), bindings_.pad.turbo.end(), pressed) != bindings_.pad.turbo.end())
                turbo_latched_[base == P2Up ? 0 : 1] = true;
            // Dive is the game's Space key: a press and its release, either pad.
            if (base >= 0 &&
                std::find(bindings_.pad.dive.begin(), bindings_.pad.dive.end(), pressed) != bindings_.pad.dive.end()) {
                const uint8_t space = uint8_t(amiga_rawkey(SDL_SCANCODE_SPACE));
                keys_.push_back({space, false});
                keys_.push_back({space, true});
                if (debug_)
                    std::printf("[input] %u pad button %s -> dive\n", ticks_ms(), pad_button_name(pressed));
            }
            int off = gamepad_button_action(bindings_.pad, pressed);
            if (base >= 0 && off >= 0) {
                latched_[size_t(base + off)] = true;
                if (debug_)
                    std::printf("[input] %u pad %d button %s -> %s\n", ticks_ms(), base == P2Up ? 2 : 1,
                                SDL_GetGamepadStringForButton(SDL_GamepadButton(e.gbutton.button)),
                                action_name(base + off));
            }
            return HostCommand::None;
        }
        case SDL_EVENT_GAMEPAD_ADDED:
            open_pad(e.gdevice.which);
            return HostCommand::None;
        case SDL_EVENT_GAMEPAD_REMOVED:
            for (size_t i = 0; i < pads_.size(); ++i) {
                if (SDL_GetGamepadID(pads_[i]) == e.gdevice.which) {
                    SDL_CloseGamepad(pads_[i]);
                    pads_.erase(pads_.begin() + long(i));
                    std::printf("gamepad disconnected\n");
                    break;
                }
            }
            return HostCommand::None;
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP: {
            const bool down = e.type == SDL_EVENT_KEY_DOWN;
            const SDL_Scancode sc = e.key.scancode;
            auto log = [&](const char* what) {
                if (debug_)
                    std::printf("[input] %u %-4s %s sc=%d key=%08X mod=%04X rep=%d %s\n", ticks_ms(),
                                down ? "down" : "up", SDL_GetScancodeName(sc), int(sc), unsigned(e.key.key),
                                unsigned(e.key.mod), e.key.repeat ? 1 : 0, what);
            };
            if (down && e.key.repeat) {
                log("repeat, ignored");
                return HostCommand::None;
            }
            if (down && sc == SDL_SCANCODE_Q && (e.key.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI))) {
                log("-> quit");
                return HostCommand::Quit;
            }
            if (down && sc == SDL_SCANCODE_RETURN && (e.key.mod & SDL_KMOD_ALT)) {
                log("-> fullscreen");
                return HostCommand::Fullscreen;
            }
            if (text_entry_ && !(e.key.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI))) {
                if (const char c = typed_char(sc)) {
                    if (down) {
                        typed_.push_back(c);
                        log("-> name entry");
                    } else if (auto it = std::find(held_.begin(), held_.end(), sc); it != held_.end()) {
                        held_.erase(it); // held before the entry (Z fires): its release still counts
                    }
                    return HostCommand::None;
                }
            }
#ifdef __APPLE__
            // Cmd combinations for the host actions whose F-key the OS claims first. Only on macOS: elsewhere the
            // same key is Super, which the desktop environment uses for its own shortcuts.
            if (down && (e.key.mod & SDL_KMOD_GUI) && !(e.key.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT))) {
                if (HostCommand c = host_command_for_gui(sc); c != HostCommand::None) {
                    log("-> cmd hotkey");
                    return c;
                }
            }
#endif
            auto it = std::find(held_.begin(), held_.end(), sc);
            if (down && it == held_.end())
                held_.push_back(sc);
            if (!down && it != held_.end())
                held_.erase(it);
            const int a = bound_action(sc);
            if (a >= 0) {
                if (a < kJoystickActionCount) {
                    if (down)
                        latched_[size_t(a)] = true; // seen for at least one frame, even if released first
                    log(action_name(a));
                    return HostCommand::None;
                }
                if (a == HostAutofire || !down) { // the turbo key is held, like fire
                    if (a == HostAutofire && down)
                        turbo_latched_[0] = true;
                    log(action_name(a));
                    return HostCommand::None;
                }
                log(action_name(a));
                switch (a) {
                    case HostPause:
                        return HostCommand::Pause;
                    case HostReset:
                        return HostCommand::Reset;
                    case HostQuit:
                        return HostCommand::Quit;
                    case HostFullscreen:
                        return HostCommand::Fullscreen;
                    case HostVolumeDown:
                        return HostCommand::VolumeDown;
                    case HostVolumeUp:
                        return HostCommand::VolumeUp;
                    case HostMenu:
                        return HostCommand::Menu;
                    case HostInterp:
                        return HostCommand::Interp;
                    case HostWide:
                        return HostCommand::Wide;
                    case HostMusic:
                        return HostCommand::Music;
                    case HostGodMode:
                        return HostCommand::GodMode;
                    case HostAddCredit:
                        return HostCommand::AddCredit;
                    default:
                        return HostCommand::None;
                }
            }
            int code = amiga_rawkey(sc);
            if (code >= 0) {
                keys_.push_back({uint8_t(code), !down});
                if (debug_) {
                    char buf[16];
                    std::snprintf(buf, sizeof buf, "amiga $%02X", code);
                    log(buf);
                }
            } else
                log("no mapping");
            return HostCommand::None;
        }
        default:
            return HostCommand::None;
    }
}

// The stick works as a joystick with eight directions, chosen by its angle. Each axis on its own against a threshold
// made a held diagonal flicker: near 30 degrees the weaker axis sits on the threshold and goes on and off, and the
// ship stops for a frame on that axis. A direction now changes only when the angle is 10 degrees past its sector, and
// the stick centres a little inside the distance that moves it.
int InputManager::stick_sector(size_t pad, int16_t ax, int16_t ay) const {
    int& cur = stick_sector_[std::min<size_t>(pad, 1)];
    const float x = float(ax) / 32767.0f, y = float(ay) / 32767.0f;
    if (std::sqrt(x * x + y * y) < (cur < 0 ? kStickOn : kStickOff))
        return cur = -1;
    const float angle = std::atan2(y, x) * 57.29578f; // 0 = right, 90 = down
    if (cur >= 0) {
        float d = std::fabs(std::remainder(angle - 45.0f * float(cur), 360.0f));
        if (d <= 22.5f + kSectorMargin)
            return cur;
    }
    return cur = (int(std::lround(angle / 45.0f)) % 8 + 8) % 8;
}

JoyState InputManager::port(int amiga_port, bool include_taps) const {
    int base = amiga_port == 2 ? P2Up : P1Up;
    JoyState j{action_held(base), action_held(base + 1), action_held(base + 2), action_held(base + 3),
               action_held(base + 4)};
    size_t pad = amiga_port == 2 ? 0 : 1;
    if (pad < pads_.size()) {
        SDL_Gamepad* p = pads_[pad];
        const int s = stick_sector(pad, SDL_GetGamepadAxis(p, SDL_GAMEPAD_AXIS_LEFTX),
                                   SDL_GetGamepadAxis(p, SDL_GAMEPAD_AXIS_LEFTY));
        j.up |= SDL_GetGamepadButton(p, SDL_GAMEPAD_BUTTON_DPAD_UP) || s == 5 || s == 6 || s == 7;
        j.down |= SDL_GetGamepadButton(p, SDL_GAMEPAD_BUTTON_DPAD_DOWN) || s == 1 || s == 2 || s == 3;
        j.left |= SDL_GetGamepadButton(p, SDL_GAMEPAD_BUTTON_DPAD_LEFT) || s == 3 || s == 4 || s == 5;
        j.right |= SDL_GetGamepadButton(p, SDL_GAMEPAD_BUTTON_DPAD_RIGHT) || s == 7 || s == 0 || s == 1;
        std::vector<SDL_GamepadButton> not_fire = bindings_.pad.turbo;
        not_fire.insert(not_fire.end(), bindings_.pad.dive.begin(), bindings_.pad.dive.end());
        j.fire |= pad_any_held(p, bindings_.pad.fire, not_fire);
    }
    if (include_taps) {
        bool* f[5] = {&j.up, &j.down, &j.left, &j.right, &j.fire};
        for (int i = 0; i < 5; ++i)
            *f[i] |= latched_[size_t(base + i)];
    }
    return j;
}

FrameInput InputManager::collect(uint32_t frame) {
    // A tap that began and ended between two frames is only in the latch; hold it for this one frame.
    JoyState p2 = port(2, true), p1 = port(1, true);
    // The turbo key or button, held or tapped since the last frame.
    const bool turbo2 = action_held(HostAutofire) || turbo_latched_[0] ||
                        (!pads_.empty() && pad_any_held(pads_[0], bindings_.pad.turbo));
    const bool turbo1 = turbo_latched_[1] || (pads_.size() > 1 && pad_any_held(pads_[1], bindings_.pad.turbo));
    turbo_latched_.fill(false);
    p2.fire = autofire_[0].fire(p2.fire, turbo2);
    p1.fire = autofire_[1].fire(p1.fire, turbo1);
    auto bits = [](const JoyState& j) {
        return uint8_t(unsigned(j.up) | unsigned(j.down) << 1 | unsigned(j.left) << 2 | unsigned(j.right) << 3 |
                       unsigned(j.fire) << 4);
    };
    const uint16_t now = uint16_t(unsigned(bits(p2)) | unsigned(bits(p1)) << 8);
    if (debug_ && (now != last_joy_ || !keys_.empty())) {
        auto text = [](uint8_t b) {
            std::string s = "-----";
            const char* on = "UDLRF";
            for (int i = 0; i < 5; ++i)
                if (b & (1 << i))
                    s[size_t(i)] = on[i];
            return s;
        };
        std::string tapped;
        for (int a = 0; a < kJoystickActionCount; ++a)
            if (latched_[size_t(a)] && !action_held(a))
                tapped += std::string(tapped.empty() ? "" : ",") + action_name(a);
        std::printf("[input] %u frame %u p2=%s p1=%s keys=%zu%s%s%s\n", ticks_ms(), frame, text(bits(p2)).c_str(),
                    text(bits(p1)).c_str(), keys_.size(), tapped.empty() ? "" : " tap=", tapped.c_str(),
                    autofire_[0].engaged() || autofire_[1].engaged() ? " turbo" : "");
    }
    for (int b = 0; b < 4; ++b) {
        if ((last_joy_ >> b & 1) && !(now >> b & 1))
            off_at_[size_t(b)] = frame;
        else if (!(last_joy_ >> b & 1) && (now >> b & 1) && off_at_[size_t(b)] && frame - off_at_[size_t(b)] <= 3)
            ++short_gaps_;
    }
    last_joy_ = now;
    latched_.fill(false);
    FrameInput out;
    out.p2 = p2;
    out.p1 = p1;
    out.button2 = button2();
    while (!keys_.empty()) {
        out.keys.push_back(keys_.front());
        keys_.pop_front();
    }
    return out;
}

void InputManager::apply(Machine& m) {
    const FrameInput in = collect(m.frame);
    m.set_joystick(in.p2.up, in.p2.down, in.p2.left, in.p2.right, in.p2.fire);
    m.set_joystick_port1(in.p1.up, in.p1.down, in.p1.left, in.p1.right, in.p1.fire);
    m.set_button2(in.button2);
    for (const auto& k : in.keys)
        m.key_event(k.first, k.second);
}

} // namespace x2::input
