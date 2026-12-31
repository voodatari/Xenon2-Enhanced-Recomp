// SPDX-License-Identifier: GPL-3.0-or-later
#include "settings.h"

#include "json.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <type_traits>
#include <vector>

namespace x2 {
namespace {

constexpr const char* kShaderNames[int(ShaderEffect::kCount)] = {"off",           "scanlines",  "soft-crt",
                                                                 "full-crt",      "crt-pi",     "crt-nes-mini",
                                                                 "fake-crt-geom", "fakelottes", "fakelottes-geom"};
constexpr const char* kFilterNames[3] = {"a500", "a1200", "none"};

// Every option once: `f(key, value, lo, hi)` for numbers and `f(key, value)` for the rest. `profile` says whether a
// profile holds it.
template <class S, class F>
void for_each_option(S& s, F&& f) {
    f.profile = false;
    f("fullscreen", s.fullscreen);
    f("resolution", s.resolution);
    f.choice("language", s.language, {"en", "es"});
    f("menu_opacity", s.menu_opacity, 0, 100);
    f("menu_frosted", s.menu_frosted);
    f("audio_latency", s.audio_latency, 10, 200);
    f("gpu_busy", s.gpu_busy);
    f("gpu_checked", s.gpu_checked);
    f.profile = true;
    f("two_players", s.two_players);
    f("ships_collide", s.ships_collide);
    f.choice("extend", s.extend, {"off", "mirror"}); // "edge" (up to 1.0.2) reads as the default, mirror
    f.shader("shader", s.shader);
    f("shader_custom", s.shader_custom);
    f("shader_settings", s.shader_settings);
    f("interp", s.interp);
    f("interp_scale", s.interp_scale, 1, 4);
    f.choice("zoom", s.zoom, {"original", "smooth", "native"});
    f("font_smooth", s.font_smooth);
    f("ships_on_top", s.ships_on_top);
    f("smooth_turns", s.smooth_turns);
    f("text_fade", s.text_fade);
    f("level_fade", s.level_fade);
    f("extend_bottom", s.extend_bottom);
    f("bottom_shade", s.bottom_shade);
    f.choice("starfield", s.starfield, {"off", "on", "lowres"});
    f("volume", s.volume, 0, 100);
    f("music_volume", s.music_volume, 0, 100);
    f("sfx_volume", s.sfx_volume, 0, 100);
    f.choice("music", s.music, {"auto", "amiga", "mp3"}); // "mp3" (earlier builds) reads as auto
    f.choice("level_music", s.level_music, {"levels", "megablast"});
    f("menu_music", s.menu_music);
    f("protect_music", s.protect_music);
    f("sound_voices16", s.voices16);
    f("positional_sound", s.positional);
    f("pan_percent", s.pan_percent, 0, 100);
    f.choice("reverb", s.reverb, {"off", "on"}); // "shots" (earlier builds) reads as the default, on
    f("reverb_level", s.room.level, 0, 200);
    f("reverb_size", s.room.size, 0, 100);
    f("reverb_damping", s.room.damping, 0, 100);
    f("reverb_predelay", s.room.predelay, 0, 150);
    f("reverb_early", s.room.early, 0, 200);
    f("reverb_lowcut", s.room.lowcut, 20, 1000);
    f("reverb_highcut", s.room.highcut, 1000, 18000);
    f("reverb_music", s.room.music, 0, 100);
    f.filter("audio_filter", s.filter);
    f("stereo_separation", s.stereo_separation, 0.0f, 1.0f);
    f("fast_cpu", s.fast_cpu);
    f("autofire_rate", s.autofire_rate, 1, 25);
    f("ship_inertia", s.ship_inertia);
    f("god_mode", s.god_mode);
    f("infinite_money", s.infinite_money);
    f("start_level", s.start_level, 1, 5);
}

std::string quote(const std::string& s) {
    std::string out = "\"";
    for (const char c : s) {
        if (c == '"' || c == '\\') {
            out += '\\';
            out += c;
        } else if (static_cast<unsigned char>(c) < 0x20) {
            char buf[8];
            std::snprintf(buf, sizeof buf, "\\u%04x", static_cast<unsigned>(c));
            out += buf;
        } else
            out += c;
    }
    return out + '"';
}

struct Writer {
    bool profile_only;
    bool profile = false;
    std::string out;
    void add(const char* key, const std::string& value) {
        if (profile_only && !profile)
            return;
        out += (out.empty() ? "{\n  " : ",\n  ") + quote(key) + ": " + value;
    }
    void operator()(const char* k, const bool& v) { add(k, v ? "\"on\"" : "\"off\""); } // as RecompLauncher sets them
    void operator()(const char* k, const int& v, int, int) { add(k, std::to_string(v)); }
    void operator()(const char* k, const float& v, float, float) {
        char buf[32];
        std::snprintf(buf, sizeof buf, "%g", double(v));
        add(k, buf);
    }
    void operator()(const char* k, const std::string& v) { add(k, quote(v)); }
    void choice(const char* k, const std::string& v, std::initializer_list<const char*>) { add(k, quote(v)); }
    void shader(const char* k, const ShaderEffect& v) { add(k, quote(shader_name(v))); }
    void filter(const char* k, const FilterSetting& v) { add(k, quote(kFilterNames[int(v)])); }
};

struct Reader {
    const json::Json& root;
    bool profile = false;
    bool number(const char* k, double& out) const {
        const json::Json* v = root.get(k);
        if (v && v->is_num()) {
            out = v->n;
            return true;
        }
        if (!v || !v->is_str() || v->s.empty())
            return false; // RecompLauncher writes numbers as text
        char* end = nullptr;
        out = std::strtod(v->s.c_str(), &end);
        return !*end;
    }
    void operator()(const char* k, bool& out) const {
        const json::Json* v = root.get(k);
        if (!v)
            return;
        if (v->t == json::Json::Bool)
            out = v->b;
        else if (v->is_str() && (v->s == "on" || v->s == "off"))
            out = v->s == "on"; // files of earlier builds
    }
    void operator()(const char* k, int& out, int lo, int hi) const {
        double d = 0;
        if (number(k, d) && d >= lo && d <= hi && d == std::floor(d))
            out = int(d);
    }
    void operator()(const char* k, float& out, float lo, float hi) const {
        double d = 0;
        if (number(k, d) && d >= lo && d <= hi)
            out = float(d);
    }
    void operator()(const char* k, std::string& out) const {
        const json::Json* v = root.get(k);
        if (v && v->is_str())
            out = v->s;
    }
    void choice(const char* k, std::string& out, std::initializer_list<const char*> allowed) const {
        const json::Json* v = root.get(k);
        if (!v || !v->is_str())
            return;
        for (const char* a : allowed)
            if (v->s == a)
                out = v->s;
    }
    void shader(const char* k, ShaderEffect& out) const {
        const json::Json* v = root.get(k);
        if (v && v->is_str())
            parse_shader(v->s, out);
    }
    void filter(const char* k, FilterSetting& out) const {
        const json::Json* v = root.get(k);
        if (!v || !v->is_str())
            return;
        for (int i = 0; i < 3; ++i)
            if (v->s == kFilterNames[i])
                out = FilterSetting(i);
    }
};

std::string to_json(const Settings& s, bool profile_only) {
    Writer w{profile_only};
    for_each_option(s, w);
    return w.out + "\n}\n";
}

} // namespace

std::string settings_changes(const Settings& before, const Settings& after) {
    auto lines = [](const std::string& json) {
        std::vector<std::string> out;
        size_t at = 0;
        for (size_t end; (end = json.find('\n', at)) != std::string::npos; at = end + 1)
            if (const size_t key = json.find('"', at); key < end)
                out.push_back(json.substr(key, end - key));
        return out;
    };
    const auto was = lines(to_json(before, false)), now = lines(to_json(after, false));
    std::string changed;
    for (const std::string& line : now)
        if (std::find(was.begin(), was.end(), line) == was.end()) {
            std::string item = line;
            while (!item.empty() && (item.back() == ',' || item.back() == ' ' || item.back() == '\r'))
                item.pop_back();
            changed += (changed.empty() ? "" : ", ") + item;
        }
    return changed;
}

const char* shader_name(ShaderEffect e) {
    return e < ShaderEffect::kCount ? kShaderNames[int(e)] : "?";
}

bool parse_shader(const std::string& name, ShaderEffect& out) {
    for (int i = 0; i < int(ShaderEffect::kCount); ++i)
        if (name == kShaderNames[i]) {
            out = ShaderEffect(i);
            return true;
        }
    return false;
}

void apply_preset(Settings& s, Profile p) {
    if (p == Profile::Custom)
        return;
    Settings preset; // the defaults are Amiga Enhanced
    if (p == Profile::Original) {
        preset.extend = "off";
        preset.interp = false;
        preset.zoom = "original";
        preset.font_smooth = false;
        preset.ships_on_top = false;
        preset.smooth_turns = false;
        preset.text_fade = false;
        preset.level_fade = false;
        preset.extend_bottom = false;
        preset.starfield = "off";
        preset.filter = FilterSetting::A500;
        preset.music = "amiga";
        preset.protect_music = preset.voices16 = preset.positional = false;
        preset.reverb = "off";
        preset.pan_percent = 100;
        preset.fast_cpu = false;
        preset.two_players = false; // the original's turns
        preset.ship_inertia = true;
    }
    copy_profile(preset, s);
}

void copy_profile(const Settings& from, Settings& to) {
    const Settings keep = to;
    to = from;
    to.fullscreen = keep.fullscreen;
    to.resolution = keep.resolution;
    to.language = keep.language;
    to.menu_opacity = keep.menu_opacity;
    to.menu_frosted = keep.menu_frosted;
    to.audio_latency = keep.audio_latency;
    to.gpu_busy = keep.gpu_busy;
    to.gpu_checked = keep.gpu_checked;
}

Profile profile_of(const Settings& s) {
    for (const Profile p : {Profile::Enhanced, Profile::Original}) {
        Settings preset = s;
        apply_preset(preset, p);
        if (to_json(preset, true) == to_json(s, true))
            return p;
    }
    return Profile::Custom;
}

bool read_settings(const std::string& path, Settings& s, std::string& error) {
    std::ifstream in(std::filesystem::path(path), std::ios::binary);
    if (!in) {
        error = "cannot read " + path;
        return false;
    }
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    json::Json root;
    if (!json::parse_json(text, root, error, 500, 3) || !root.is_obj()) {
        if (error.empty())
            error = path + ": not a JSON object";
        return false;
    }
    Reader r{root};
    for_each_option(s, r);
    if (s.music == "mp3")
        s.music = "auto"; // the earlier name of the automatic choice
    if (!root.get("smooth_turns") && s.shader == ShaderEffect::Off) {
        // up to 1.0.4 Amiga Original turned the shader off, and there was no smooth turning
        Settings original = s;
        apply_preset(original, Profile::Original);
        original.shader = ShaderEffect::Off;
        original.smooth_turns = s.smooth_turns;
        if (to_json(original, true) == to_json(s, true))
            apply_preset(s, Profile::Original);
    }
    return true;
}

bool write_settings(const std::string& path, const Settings& s, bool profile_only, std::string& error) {
    return atomic_file(path, to_json(s, profile_only), error);
}

bool atomic_file(const std::string& path, const std::string& bytes, std::string& error) {
    namespace fs = std::filesystem;
    const std::string tmp = path + ".tmp";
    std::error_code ec;
    fs::create_directories(fs::path(path).parent_path(), ec);
    std::ofstream out(fs::path(tmp), std::ios::binary | std::ios::trunc);
    out.write(bytes.data(), std::streamsize(bytes.size()));
    out.close();
    if (!out) {
        error = "cannot write " + tmp;
        return false;
    }
    fs::rename(fs::path(tmp), fs::path(path), ec);
    if (ec) {
        error = ec.message();
        return false;
    }
    return true;
}

} // namespace x2
