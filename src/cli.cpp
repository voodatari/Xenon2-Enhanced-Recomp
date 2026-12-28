// SPDX-License-Identifier: GPL-3.0-or-later
#include "cli.h"

#include "machine.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>

namespace x2::cli {
namespace {

constexpr size_t kMaxScriptEvents = size_t(1) << 20;
constexpr int kObjWalkLimit = 1024;

uint8_t parse_dirs(const std::string& s) {
    uint8_t d = 0;
    for (const char c : s) {
        switch (c) {
            case 'U':
            case 'u':
                d |= 1;
                break;
            case 'D':
            case 'd':
                d |= 2;
                break;
            case 'L':
            case 'l':
                d |= 4;
                break;
            case 'R':
            case 'r':
                d |= 8;
                break;
            case 'F':
            case 'f':
                d |= 16;
                break;
            case '-':
                break;
            default:
                return 0xFF;
        }
    }
    return d;
}

bool number(std::string t, uint32_t& out) {
    if (!t.empty() && t[0] == '$')
        t = "0x" + t.substr(1);
    char* end = nullptr;
    out = uint32_t(std::strtoul(t.c_str(), &end, 0));
    return !t.empty() && !*end;
}

bool parse_poke_value(const std::string& addr, std::string value, Poke& p) {
    p.size = 2;
    if (value.size() > 2 && value[value.size() - 2] == '.') {
        const char s = value.back();
        p.size = s == 'b' ? 1 : s == 'w' ? 2 : s == 'l' ? 4 : 0;
        value.resize(value.size() - 2);
    }
    return p.size && number(addr, p.addr) && number(value, p.value) && p.addr < 0x200000;
}

// Input script: one event per line, "#" comments. FRAME is absolute, or "+N" after the previous line.
//   FRAME fire [N] | FRAME key HEX | FRAME joy DIRS [N] | FRAME joy2 DIRS [N] (the second player; letters U D L R F)
//   FRAME poke ADDR VALUE[.b|.w|.l] [N] | FRAME pokeobj HANDLER OFFSET VALUE [N]
//   frames N
// fire, key and joy lines may end with "every P until G".
bool load_input_script(const std::string& path, Options& o) {
    std::ifstream in(path);
    if (!in) {
        std::fprintf(stderr, "cannot read %s\n", path.c_str());
        return false;
    }
    std::string line;
    uint32_t last = 0;
    for (int lineno = 1; std::getline(in, line); ++lineno) {
        if (const auto h = line.find('#'); h != std::string::npos)
            line.resize(h);
        std::istringstream ss(line);
        std::string t0, cmd;
        if (!(ss >> t0))
            continue;
        auto fail = [&]() {
            std::fprintf(stderr, "%s:%d: bad line\n", path.c_str(), lineno);
            return false;
        };
        if (t0 == "frames") {
            if (!(ss >> o.frames))
                return fail();
            o.frames_set = true;
            continue;
        }
        uint32_t f = 0;
        if (!number(t0[0] == '+' ? t0.substr(1) : t0, f))
            return fail();
        if (t0[0] == '+')
            f += last;
        last = f;
        if (!(ss >> cmd))
            return fail();
        std::vector<std::string> tok;
        for (std::string t; ss >> t;)
            tok.push_back(t);
        uint32_t every = 0, until = f;
        for (size_t i = 0; i < tok.size(); ++i) {
            if (tok[i] != "every")
                continue;
            if (i + 4 != tok.size() || tok[i + 2] != "until" || !number(tok[i + 1], every) ||
                !number(tok[i + 3], until) || !every || until < f)
                return fail();
            tok.resize(i);
            break;
        }
        tok.resize(std::max<size_t>(tok.size(), 4));
        const std::string &a = tok[0], &b = tok[1], &c = tok[2], &d = tok[3];
        auto count = [](const std::string& s, uint32_t def) {
            uint32_t n = def;
            if (!s.empty())
                number(s, n);
            return n;
        };
        const size_t before = o.input.size();
        if (cmd == "fire")
            o.input.push_back({f, InputEvent::Fire, 0, count(a, 3)});
        else if (cmd == "key") {
            if (a.empty())
                return fail();
            o.input.push_back({f, InputEvent::Key, uint8_t(std::strtoul(a.c_str(), nullptr, 16)), 2});
        } else if (cmd == "joy") {
            InputEvent e{f, InputEvent::Joy, 0, count(b, 1)};
            e.dirs = parse_dirs(a);
            if (a.empty() || e.dirs == 0xFF)
                return fail();
            o.input.push_back(e);
        } else if (cmd == "joy2") {
            InputEvent e{f, InputEvent::Joy2, 0, count(b, 1)};
            e.dirs = parse_dirs(a);
            if (a.empty() || e.dirs == 0xFF)
                return fail();
            o.input.push_back(e);
        } else if (cmd == "poke") {
            Poke p{f, f + std::max(1u, count(c, 1)) - 1, 0, 0, 2};
            if (!parse_poke_value(a, b, p))
                return fail();
            o.pokes.push_back(p);
        } else if (cmd == "pokeobj") {
            Poke p{f, f + std::max(1u, count(d, 1)) - 1, 0, 0, 2};
            uint32_t handler = 0;
            if (!parse_poke_value(b, c, p) || !number(a, handler) || !handler)
                return fail();
            p.handler = handler;
            o.pokes.push_back(p);
        } else
            return fail();
        if (every && o.input.size() == before + 1) {
            InputEvent e = o.input.back();
            for (uint64_t g = uint64_t(f) + every; g <= until; g += every) {
                if (o.input.size() >= kMaxScriptEvents)
                    return fail();
                e.frame = uint32_t(g);
                o.input.push_back(e);
            }
        }
    }
    return true;
}

bool parse_modern(const std::string& spec, Options& o) {
    std::stringstream in(spec);
    for (std::string item; std::getline(in, item, ',');) {
        if (item == "interp" || item == "nointerp")
            o.present.interp = item == "interp";
        else if (item == "zoom" || item == "nozoom")
            o.present.zoom = item == "zoom" ? x2::modern::ZoomMode::Smooth : x2::modern::ZoomMode::Original;
        else if (item == "zoom=original")
            o.present.zoom = x2::modern::ZoomMode::Original;
        else if (item == "zoom=smooth")
            o.present.zoom = x2::modern::ZoomMode::Smooth;
        else if (item == "zoom=native")
            o.present.zoom = x2::modern::ZoomMode::Native;
        else if (item == "ontop")
            o.present.ships_on_top = true;
        else if (item == "fade")
            o.present.text_fade = true;
        else if (item == "levelfade")
            o.present.level_fade = true;
        else if (item == "bottom")
            o.present.bottom = true;
        else if (item == "noshade")
            o.present.bottom_shade = false;
        else if (item == "rotate")
            o.present.rotate = true;
        else if (item == "turngrid")
            o.present.turn_grid = true;
        else if (item == "turnsingle")
            o.present.turn_way = x2::modern::TurnWay::Single;
        else if (item == "turnbetween")
            o.present.turn_way = x2::modern::TurnWay::Between;
        else if (item == "grid")
            o.present.grid = true;
        else if (item == "extend=edge")
            o.present.extension = x2::modern::SceneryExtension::Repeat;
        else if (item == "extend=mirror")
            o.present.extension = x2::modern::SceneryExtension::Mirror;
        else if (item.rfind("scale=", 0) == 0)
            o.present.scale = std::clamp(std::atoi(item.c_str() + 6), 1, 4);
        else {
            std::fprintf(stderr, "--modern: unknown item '%s'\n", item.c_str());
            return false;
        }
    }
    return true;
}

} // namespace

void apply_poke(Machine& m, const Poke& p, uint32_t objlist_head) {
    auto put = [&](uint32_t a) {
        for (int i = 0; i < p.size; ++i)
            m.chip[(a + uint32_t(i)) & m.chip_mask] = uint8_t(p.value >> (8 * (p.size - 1 - i)));
    };
    if (!p.handler) {
        put(p.addr);
        return;
    }
    // Plain chip reads: no bus side effects.
    auto rd16 = [&](uint32_t a) { return uint16_t(m.chip[a & m.chip_mask] << 8 | m.chip[(a + 1) & m.chip_mask]); };
    auto rd32 = [&](uint32_t a) { return uint32_t(rd16(a)) << 16 | rd16(a + 2); };
    uint32_t a = rd32(objlist_head) & m.chip_mask;
    for (int n = 0; n < kObjWalkLimit && a && rd16(a) != 0; ++n) {
        if (rd32(a + 0xA) == p.handler)
            put(a + p.addr);
        a = rd32(a + 0x12) & m.chip_mask;
    }
}

void usage() {
    std::fputs("Xenon2 [--fullscreen | --windowed] [--data-dir DIR]\n"
               "  --import PATH [PATH2]   import your Amiga disks, then exit\n"
               "  --headless --frames N [--assets DIR] [--input-script FILE] [--screenshot-at F:FILE]\n"
               "  [--hash-every N] [--audio-hash] [--audio-out FILE] [--modern SPEC --modern-out F-G:-]\n",
               stderr);
}

bool parse_args(int argc, char** argv, Options& o) {
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&]() -> const char* {
            if (i + 1 < argc)
                return argv[++i];
            std::fprintf(stderr, "%s needs a value\n", a.c_str());
            return nullptr;
        };
        if (a == "--help" || a == "-h")
            o.help = true;
        else if (a == "--version")
            o.version = true;
        else if (a == "--print-data-dir")
            o.print_data_dir = true;
        else if (a == "--assets") {
            const char* v = next();
            if (!v)
                return false;
            o.assets = v;
        } else if (a == "--data-dir") {
            const char* v = next();
            if (!v)
                return false;
            o.data_dir = v;
        } else if (a == "--import" || a == "--prepare") {
            if (a == "--prepare")
                o.prepare = o.headless = true;
            o.import_paths.clear();
            while (i + 1 < argc && std::strncmp(argv[i + 1], "--", 2) != 0)
                if (*argv[++i])
                    o.import_paths.push_back(argv[i]);
            if (!o.prepare && o.import_paths.empty())
                return false;
        } else if (o.prepare && (a.starts_with("--disc1=") || a.starts_with("--disc2="))) {
            if (a.size() > 8)
                o.import_paths.push_back(a.substr(8));
        } else if (o.prepare && a.starts_with("--soundtrack="))
            o.prepare_ost = a.substr(13);
        else if (a == "--fullscreen")
            o.fullscreen = 1;
        else if (a == "--windowed" || a == "--no-fullscreen")
            o.fullscreen = 0;
        else if (a == "--no-gui") {
        } // what RecompLauncher passed to earlier builds
        else if (a == "--headless")
            o.headless = true;
        else if (a == "--intro")
            o.intro = true;
        else if (a == "--two-players")
            o.two_players = true;
        else if (a == "--frames") {
            const char* v = next();
            if (!v)
                return false;
            o.frames = uint32_t(std::strtoul(v, nullptr, 0));
            o.frames_set = true;
        } else if (a == "--input-script") {
            const char* v = next();
            if (!v || !load_input_script(v, o))
                return false;
        } else if (a == "--screenshot-at") {
            const char* v = next();
            if (!v)
                return false;
            char* end = nullptr;
            const uint32_t f = uint32_t(std::strtoul(v, &end, 0));
            if (*end != ':' || !end[1])
                return false;
            o.screenshots.push_back({f, end + 1});
        } else if (a == "--hash-every") {
            const char* v = next();
            if (!v)
                return false;
            o.hash_every = uint32_t(std::strtoul(v, nullptr, 0));
        } else if (a == "--audio-hash")
            o.audio_hash = true;
        else if (a == "--audio-out") {
            const char* v = next();
            if (!v)
                return false;
            o.audio_out = v;
        } else if (a == "--modern") {
            const char* v = next();
            if (!v || !parse_modern(v, o))
                return false;
        } else if (a == "--modern-out") {
            const char* v = next();
            if (!v)
                return false;
            char* end = nullptr;
            o.modern_out_from = o.modern_out_to = uint32_t(std::strtoul(v, &end, 0));
            if (*end == '-')
                o.modern_out_to = uint32_t(std::strtoul(end + 1, &end, 0));
            if (*end != ':')
                return false;
            o.modern_out = end + 1;
        } else {
            std::fprintf(stderr, "unknown option %s\n", a.c_str());
            return false;
        }
    }
    return true;
}

} // namespace x2::cli
