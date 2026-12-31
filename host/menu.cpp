// SPDX-License-Identifier: GPL-3.0-or-later
#include "menu.h"

#include "padmap.h"
#include "ui2d.h"
#include "version.h"
#include "vulkan_effects.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace x2::startup {
namespace {

constexpr int W = 1200, H = 740, kTop = 166, kStep = 47, kVisible = 10;
constexpr int kProfilesTab = 1, kControlsTab = 5;
// The profiles, as large centred cards.
constexpr int kCardX = 300, kCardW = 600, kCardTop = 196, kCardH = 104, kCardStep = 126;
constexpr double kTabW = 1128.0 / 7;
const char* const kTabNames[] = {"session", "profiles", "video", "sound", "game", "controls", "system"};

int wrap(int x, int n) {
    return (x % n + n) % n;
}

} // namespace

Menu::Menu(MenuHooks h, std::string data_dir) : hooks(std::move(h)), dir(std::move(data_dir)) {}

Menu::~Menu() {
    if (controller)
        SDL_DestroyTexture(controller);
    if (frost)
        SDL_DestroyTexture(frost);
    if (image)
        SDL_DestroyTexture(image);
}

void Menu::language() {
    if (strings_language == s.language)
        return;
    strings_language = s.language;
    strings.clear();
    std::ifstream in(std::string(SDL_GetBasePath()) + "data/" + (s.language == "es" ? "es" : "en") + ".xml");
    std::string line;
    while (std::getline(in, line)) {
        const auto a = line.find("id=\""), b = line.find("\">"), c = line.rfind("</s>");
        if (a < b && b < c && c != line.npos)
            strings[line.substr(a + 4, b - a - 4)] = line.substr(b + 2, c - b - 2);
    }
}

std::string Menu::tr(const std::string& id) const {
    const auto t = strings.find(id);
    return t == strings.end() ? id : t->second;
}

void Menu::open(int, int, const input::Bindings& b) {
    opened = true;
    frost_stale = true;
    keys = b;
    s = hooks.current();
    message.clear();
    bind = confirm = -1;
    hooks.set_open(true);
    refresh();
}

void Menu::close() {
    opened = false;
    hooks.set_open(false);
}

void Menu::page(int n) {
    tab_row[size_t(tab)] = row;
    tab_first[size_t(tab)] = first;
    tab = wrap(n, kTabs);
    row = tab_row[size_t(tab)];
    first = tab_first[size_t(tab)];
    if (tab == kProfilesTab)
        row = int(profile_of(s)); // on the one in use
    message.clear();
    bind = confirm = -1;
    rows.clear();
    refresh();
}

void Menu::reveal_row() {
    first = std::clamp(first, std::max(0, row - kVisible + 1),
                       std::max(0, std::min(row, std::max(0, int(rows.size()) - kVisible))));
}

void Menu::move_row(int direction) {
    do {
        row = wrap(row + direction, int(rows.size()));
    } while (!rows[size_t(row)].modify);
    reveal_row();
    dirty = true;
    confirm = -1;
    message.clear();
}

void Menu::use_profile(Profile p) {
    const std::string custom = dir + "custom.json";
    std::string error;
    // Keep what is in force before it is replaced, if it is nobody else's.
    if (profile_of(s) == Profile::Custom && !write_settings(custom, s, true, error))
        message = error;
    if (p != Profile::Custom) {
        apply_preset(s, p);
    } else if (profile_of(s) != Profile::Custom) {
        Settings saved = s;
        if (std::filesystem::exists(custom) && read_settings(custom, saved, error))
            copy_profile(saved, s);
        else
            message = tr("no_custom");
    }
}

void Menu::refresh() {
    language();
    const std::string selected = row >= 0 && row < int(rows.size()) ? rows[size_t(row)].id : "";
    rows.clear();
    dirty = true;
    auto add = [&](const std::string& id, std::string value, std::function<void(int)> f) {
        rows.push_back({id, tr(id), std::move(value), std::move(f)});
    };
    auto section = [&](const char* title) { add(title, {}, {}); };
    auto toggle = [&](const char* name, bool& v) { add(name, tr(v ? "on" : "off"), [&v](int) { v = !v; }); };
    auto number = [&](const char* name, int& v, int a, int b, int delta = 1, const std::string& unit = "") {
        add(name, std::to_string(v) + unit, [&v, a, b, delta](int d) { v = std::clamp(v + d * delta, a, b); });
    };
    auto select = [&](const char* name, std::string& v, std::vector<std::string> list) {
        add(name, tr(v), [&v, list](int d) {
            const int i = int(std::find(list.begin(), list.end(), v) - list.begin());
            v = list[size_t(wrap(i + d, int(list.size())))];
        });
    };
    auto sure = [this]() {
        if (confirm == row) {
            confirm = -1;
            return true;
        }
        confirm = row;
        message = tr("sure");
        return false;
    };

    switch (tab) {
        case 0:
            add("resume", "Enter", [this](int) { close(); });
            section("section_saves");
            number("slot", slot, 1, 5);
            for (const bool saving : {true, false}) {
                const std::string path = dir + "saves/slot" + std::to_string(slot) + ".sav";
                const bool exists = std::filesystem::exists(path);
                add(saving ? "save" : "load", tr(exists ? "used" : "empty"), [this, saving, exists, sure](int) {
                    if (saving && exists && !sure())
                        return;
                    if (!saving && !exists) {
                        message = tr("empty");
                        return;
                    }
                    if (hooks.state(slot, saving, message)) {
                        if (saving)
                            message = tr("saved");
                        else
                            close();
                    }
                });
            }
            section("section_game_session");
            add("restart", "", [this, sure](int) {
                if (!sure())
                    return;
                hooks.reset_game();
                close();
            });
            add("exit", "F10", [this, sure](int) {
                if (sure())
                    hooks.quit();
            });
            break;
        case kProfilesTab:
            add("profile_enhanced", "", [this](int) { use_profile(Profile::Enhanced); });
            add("profile_original", "", [this](int) { use_profile(Profile::Original); });
            add("profile_custom", "", [this](int) { use_profile(Profile::Custom); });
            break;
        case 2:
            section("section_display");
            toggle("fullscreen", s.fullscreen);
            {
                std::vector<std::string> list = {"auto"};
                if (hooks.resolutions)
                    for (const std::string& r : hooks.resolutions())
                        list.push_back(r);
                if (std::find(list.begin(), list.end(), s.resolution) == list.end())
                    s.resolution = "auto";
                add("resolution", s.resolution == "auto" ? tr("automatic") : s.resolution, [this, list](int d) {
                    const int i = int(std::find(list.begin(), list.end(), s.resolution) - list.begin());
                    s.resolution = list[size_t(wrap(i + d, int(list.size())))];
                });
            }
            add("extend", tr(s.extend == "off" ? "off" : "on"),
                [this](int) { s.extend = s.extend == "off" ? "mirror" : "off"; });
            add("shader", tr(shader_name(s.shader)),
                [this](int d) { s.shader = ShaderEffect(wrap(int(s.shader) + d, int(ShaderEffect::kCount))); });
            if (s.shader != ShaderEffect::Off && !shader_parameters(s.shader).empty()) {
                toggle("shader_custom", s.shader_custom);
                if (s.shader_custom)
                    for (const auto& p : shader_parameters(s.shader)) {
                        const float value = p.get(s.shader_settings);
                        std::string label = std::to_string(value);
                        label.erase(label.find_last_not_of('0') + 1);
                        if (label.ends_with('.'))
                            label.pop_back();
                        rows.push_back({"shader:" + p.key, p.label, std::move(label), [this, p, value](int d) {
                                            p.set(s.shader_settings,
                                                  std::clamp(value + float(d) * p.step, p.min, p.max));
                                        }});
                    }
            }
            section("section_motion");
            toggle("interp", s.interp);
            if (s.interp) {
                number("quality", s.interp_scale, 1, 4, 1, "x");
                toggle("smooth_turns", s.smooth_turns);
            }
            select("zoom", s.zoom, {"original", "smooth", "native"});
            toggle("font_smooth", s.font_smooth);
            toggle("ships_on_top", s.ships_on_top);
            toggle("text_fade", s.text_fade);
            toggle("level_fade", s.level_fade);
            toggle("extend_bottom", s.extend_bottom);
            if (s.extend_bottom)
                toggle("bottom_shade", s.bottom_shade);
            select("starfield", s.starfield, {"off", "on", "lowres"});
            break;
        case 3:
            section("section_mix");
            number("volume", s.volume, 0, 100, 5, "%");
            select("music", s.music, {"auto", "amiga"});
            if (s.music == "auto") {
                select("level_music", s.level_music, {"levels", "megablast"});
                toggle("menu_music", s.menu_music);
            }
            number("musicvol", s.music_volume, 0, 100, 5, "%");
            number("sfx", s.sfx_volume, 0, 100, 5, "%");
            section("section_effects");
            toggle("voices", s.voices16);
            toggle("pan", s.positional);
            if (s.positional)
                number("pan_percent", s.pan_percent, 0, 100, 5, "%");
            select("reverb", s.reverb, {"off", "on"});
            if (s.reverb != "off") {
                number("reverb_level", s.room.level, 0, 200, 5, "%");
                number("reverb_size", s.room.size, 0, 100, 5, "%");
                number("reverb_damping", s.room.damping, 0, 100, 5, "%");
                number("reverb_predelay", s.room.predelay, 0, 150, 2, " ms");
                number("reverb_early", s.room.early, 0, 200, 10, "%");
                number("reverb_lowcut", s.room.lowcut, 20, 1000, 20, " Hz");
                number("reverb_highcut", s.room.highcut, 1000, 18000, 500, " Hz");
                if (s.music == "amiga")
                    number("reverb_music", s.room.music, 0, 100, 5, "%");
            }
            section("section_device");
            toggle("protect", s.protect_music);
            number("buffer", s.audio_latency, 10, 200, 5, " ms");
            add("audiofilter",
                s.filter == FilterSetting::A500    ? "A500"
                : s.filter == FilterSetting::A1200 ? "A1200"
                                                   : tr("off"),
                [this](int d) { s.filter = FilterSetting(wrap(int(s.filter) + d, 3)); });
            break;
        case 4:
            section("section_gameplay");
            toggle("cpu", s.fast_cpu);
            number("rate", s.autofire_rate, 1, 25);
            toggle("two_ships", s.two_players);
            toggle("ships_collide", s.ships_collide);
            section("section_assists");
            toggle("ship_inertia", s.ship_inertia);
            toggle("god", s.god_mode);
            toggle("infinite_money", s.infinite_money);
            number("start_level", s.start_level, 1, 5);
            break;
        case kControlsTab:
            // The two players' keys: the actions of Amiga port 2 (the first player) and of port 1 (the second one).
            for (int player = 0; player < 2; ++player) {
                section(player ? "section_player2" : "section_player1");
                for (int i = 0; i < 5; ++i) {
                    const int action = player ? input::P1Up + i : input::P2Up + i;
                    const auto& k = keys.keys[size_t(action)];
                    add("key" + std::to_string(action), k.empty() ? "-" : SDL_GetScancodeName(k[0]),
                        [this, action](int) {
                            bind = action;
                            message = tr("press");
                        });
                }
                if (!player) { // turbo fire, held (the key of `autofire` in input.cfg)
                    const auto& k = keys.keys[size_t(input::HostAutofire)];
                    add("keyturbo", k.empty() ? "-" : SDL_GetScancodeName(k[0]), [this](int) {
                        bind = input::HostAutofire;
                        message = tr("press");
                    });
                }
            }
            section("section_pad");
            add("padfire",
                keys.pad.fire.empty()      ? "-"
                : keys.pad.fire.size() > 1 ? tr("pad.many")
                                           : input::pad_button_name(keys.pad.fire.front()),
                [this](int) {
                    bind = 20;
                    message = tr("presspad");
                });
            add("padturbo",
                keys.pad.turbo.empty()      ? "-"
                : keys.pad.turbo.size() > 1 ? tr("pad.many")
                                            : input::pad_button_name(keys.pad.turbo.front()),
                [this](int) {
                    bind = 21;
                    message = tr("presspad");
                });
            add("paddive",
                keys.pad.dive.empty()      ? "-"
                : keys.pad.dive.size() > 1 ? tr("pad.many")
                                           : input::pad_button_name(keys.pad.dive.front()),
                [this](int) {
                    bind = 22;
                    message = tr("presspad");
                });
            add("defaults", "", [this](int) {
                keys = input::default_bindings();
                hooks.save_bindings(keys, message);
            });
            break;
        default:
            section("section_interface");
            add("language", s.language == "es" ? "Español" : "English",
                [this](int) { s.language = s.language == "es" ? "en" : "es"; });
            number("menu_opacity", s.menu_opacity, 20, 100, 5, "%");
            toggle("menu_frosted", s.menu_frosted);
            section("section_timing");
            toggle("gpu_busy", s.gpu_busy);
            break;
    }

    if (const auto i = std::find_if(rows.begin(), rows.end(), [&](const Row& x) { return x.id == selected; });
        i != rows.end())
        row = int(i - rows.begin());
    row = std::clamp(row, 0, int(rows.size()) - 1);
    while (!rows[size_t(row)].modify)
        row = wrap(row + 1, int(rows.size()));
    reveal_row();
}

void Menu::dispatch(int d) {
    if (row < 0 || row >= int(rows.size()) || !rows[size_t(row)].modify)
        return;
    message.clear();
    const auto modify = rows[size_t(row)].modify; // the rows are rebuilt below
    modify(d);
    if (!opened)
        return;
    hooks.apply(s);
    if (tab == 2 || tab == kProfilesTab)
        frost_stale = true; // the shader or the picture behind the menu may be another now
    refresh();
}

void Menu::handle(const SDL_Event& e) {
    if (e.type == SDL_EVENT_DROP_FILE && e.drop.data) {
        if (hooks.import_soundtrack(e.drop.data, message)) {
            s.music = "auto";
            hooks.apply(s);
        }
        refresh();
        return;
    }
    int k = 0;
    if (e.type == SDL_EVENT_KEY_DOWN)
        k = e.key.scancode;
    if (bind != -1) {
        if (k == SDL_SCANCODE_ESCAPE) {
            bind = -1;
            message.clear();
            dirty = true;
            return;
        }
        input::Bindings next = keys;
        if (bind >= 20 && e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
            const auto b = SDL_GamepadButton(e.gbutton.button);
            const auto& list = input::bindable_pad_buttons();
            if (std::find(list.begin(), list.end(), b) == list.end() ||
                std::find(keys.pad.menu.begin(), keys.pad.menu.end(), b) != keys.pad.menu.end()) {
                message = tr("conflict");
                dirty = true;
                return;
            }
            // A button is fire, turbo or dive: only one of them.
            for (auto* list : {&next.pad.fire, &next.pad.turbo, &next.pad.dive})
                list->erase(std::remove(list->begin(), list->end(), b), list->end());
            auto& to = bind == 20 ? next.pad.fire : bind == 21 ? next.pad.turbo : next.pad.dive;
            to = {b};
        } else if (bind < 20 && k && !e.key.repeat) {
            if (input::find_binding_conflict(keys, bind, SDL_Scancode(k)) >= 0) {
                message = tr("conflict");
                dirty = true;
                return;
            }
            next.keys[bind] = {SDL_Scancode(k)};
        } else {
            return;
        }
        message.clear();
        if (hooks.save_bindings(next, message))
            keys = next;
        bind = -1;
        refresh();
        return;
    }
    if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
        switch (e.gbutton.button) {
            case SDL_GAMEPAD_BUTTON_START:
            case SDL_GAMEPAD_BUTTON_EAST:
                k = SDL_SCANCODE_ESCAPE;
                break;
            case SDL_GAMEPAD_BUTTON_SOUTH:
                k = SDL_SCANCODE_RETURN;
                break;
            case SDL_GAMEPAD_BUTTON_DPAD_UP:
                k = SDL_SCANCODE_UP;
                break;
            case SDL_GAMEPAD_BUTTON_DPAD_DOWN:
                k = SDL_SCANCODE_DOWN;
                break;
            case SDL_GAMEPAD_BUTTON_DPAD_LEFT:
                k = SDL_SCANCODE_LEFT;
                break;
            case SDL_GAMEPAD_BUTTON_DPAD_RIGHT:
                k = SDL_SCANCODE_RIGHT;
                break;
            case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER:
                page(tab - 1);
                return;
            case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER:
                page(tab + 1);
                return;
        }
    }
    if (e.type == SDL_EVENT_MOUSE_WHEEL)
        k = e.wheel.y > 0 ? SDL_SCANCODE_UP : SDL_SCANCODE_DOWN;
    if ((e.type == SDL_EVENT_MOUSE_BUTTON_DOWN || e.type == SDL_EVENT_MOUSE_MOTION) && bounds.w > 0) {
        const bool click = e.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
        const float x = ((click ? e.button.x : e.motion.x) - bounds.x) * W / bounds.w;
        const float y = ((click ? e.button.y : e.motion.y) - bounds.y) * H / bounds.h;
        if (x < 36 || x >= W - 36)
            return;
        if (y >= 94 && y < 147) {
            if (click)
                page(int((x - 36) / kTabW));
            return;
        }
        int n = -1;
        if (tab == kProfilesTab) {
            if (x < kCardX || x >= kCardX + kCardW || y < kCardTop)
                return;
            if (int(y - kCardTop) % kCardStep >= kCardH)
                return;
            n = int(y - kCardTop) / kCardStep;
        } else {
            if (tab == kControlsTab && x > 420 && y >= kTop)
                return;
            if (y < kTop || y >= kTop + kStep * kVisible)
                return;
            n = int(y - kTop) / kStep + first;
        }
        if (n >= int(rows.size()) || !rows[size_t(n)].modify)
            return;
        if (n != row) {
            row = n;
            confirm = -1;
            message.clear();
            dirty = true;
        }
        if (click)
            dispatch(tab != kProfilesTab && x > 800 && x < 930 ? -1 : 1);
        return;
    }
    if (!k)
        return;
    if (e.type == SDL_EVENT_KEY_DOWN && e.key.repeat && k != SDL_SCANCODE_DOWN && k != SDL_SCANCODE_UP)
        return;
    switch (k) {
        case SDL_SCANCODE_ESCAPE:
        case SDL_SCANCODE_F1:
            close();
            return;
        case SDL_SCANCODE_F10:
            hooks.quit();
            return;
        case SDL_SCANCODE_TAB:
            page(tab + ((e.key.mod & SDL_KMOD_SHIFT) ? -1 : 1));
            return;
        case SDL_SCANCODE_Q:
        case SDL_SCANCODE_PAGEUP:
            page(tab - 1);
            return;
        case SDL_SCANCODE_E:
        case SDL_SCANCODE_PAGEDOWN:
            page(tab + 1);
            return;
        case SDL_SCANCODE_UP:
            move_row(-1);
            return;
        case SDL_SCANCODE_DOWN:
            move_row(1);
            return;
        case SDL_SCANCODE_LEFT:
        case SDL_SCANCODE_RIGHT: {
            // Rows without a value to change: left and right go to the next tab.
            const bool tabs =
                tab == kProfilesTab || tab == kControlsTab || (tab == 0 && rows[size_t(row)].id != "slot");
            if (tabs)
                page(tab + (k == SDL_SCANCODE_LEFT ? -1 : 1));
            else
                dispatch(k == SDL_SCANCODE_LEFT ? -1 : 1);
            return;
        }
        case SDL_SCANCODE_SPACE:
        case SDL_SCANCODE_RETURN:
            dispatch(1);
            return;
        default:
            return;
    }
}

void Menu::draw_pad(SDL_Renderer* renderer, const SDL_FRect* area) {
    if (!controller || !(mapped == keys.pad) || mapped_language != s.language) {
        PadLabel labels[PAD_COUNT]{};
        auto word = [&](const char* id) {
            const auto it = strings.find(id);
            return it == strings.end() ? id : it->second.c_str();
        };
        for (auto& l : labels)
            l = {word("pad.free"), "", 1};
        labels[XB_LB] = {word("pad.prev"), word("pad.in"), 0};
        labels[XB_RB] = {word("pad.next"), word("pad.in"), 0};
        labels[XB_DPAD] = {word("pad.cross"), word("pad.move"), 0};
        labels[XB_L3] = {word("pad.left"), word("pad.move"), 0};
        labels[XB_R3] = {word("pad.right"), word("pad.free"), 1};
        labels[XB_BACK] = {"Back", word("pad.free"), 1};
        labels[XB_START] = {"Start", word("pad.free"), 1};
        const SDL_GamepadButton buttons[] = {
            SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, SDL_GAMEPAD_BUTTON_INVALID,
            SDL_GAMEPAD_BUTTON_INVALID,       SDL_GAMEPAD_BUTTON_BACK,           SDL_GAMEPAD_BUTTON_START,
            SDL_GAMEPAD_BUTTON_NORTH,         SDL_GAMEPAD_BUTTON_EAST,           SDL_GAMEPAD_BUTTON_SOUTH,
            SDL_GAMEPAD_BUTTON_WEST,          SDL_GAMEPAD_BUTTON_LEFT_STICK,     SDL_GAMEPAD_BUTTON_RIGHT_STICK};
        for (int i = 0; i < XB_DPAD; ++i) {
            auto assigned = [&](const auto& b) { return std::find(b.begin(), b.end(), buttons[i]) != b.end(); };
            const char* action = assigned(keys.pad.menu)    ? word("menu")
                                 : assigned(keys.pad.dive)  ? word("pad.dive")
                                 : assigned(keys.pad.turbo) ? word("keyturbo")
                                 : assigned(keys.pad.fire)  ? word("key4")
                                                            : nullptr;
            if (!action)
                continue;
            if (i == XB_START || i == XB_BACK)
                labels[i] = {labels[i].title, action, 0};
            else if (i == XB_L3 || i == XB_R3)
                labels[i] = {i == XB_L3 ? word("pad.move") : word("pad.click"), action, 0};
            else
                labels[i] = {action, "", 0};
        }
        int width = 0, height = 0;
        auto* pixels = padmap_render(&width, &height, labels);
        if (!pixels)
            return;
        if (!controller)
            controller = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, width, height);
        if (controller) {
            SDL_SetTextureBlendMode(controller, SDL_BLENDMODE_BLEND);
            SDL_SetTextureScaleMode(controller, SDL_SCALEMODE_LINEAR);
            SDL_UpdateTexture(controller, nullptr, pixels, width * 4);
            mapped = keys.pad;
            mapped_language = s.language;
        }
        std::free(pixels);
    }
    if (controller && area)
        SDL_RenderTexture(renderer, controller, nullptr, area);
}

// Frosted glass: a small copy of what is behind the panel, blurred and lightened, stretched back over the panel's
// rounded shape. The game stands still under the menu, so it is made when the menu opens and when an option changes
// the picture: reading the screen back from the GPU is far too dear to do while nothing moves.
void Menu::draw_frost(SDL_Renderer* r, const SDL_FRect& panel, float radius) {
    constexpr int kWidth = 240, kPasses = 3, kRadius = 2;
    const int fw = kWidth, fh = std::max(1, int(std::lround(kWidth * panel.h / panel.w)));
    if (!frost || fw != frost_w || fh != frost_h || frost_stale) {
        // Only from the display's readable texture (SdlDisplay::set_readable), and only inside it.
        int tw = 0, th = 0;
        if (!SDL_GetRenderTarget(r) || !SDL_GetCurrentRenderOutputSize(r, &tw, &th))
            return;
        SDL_Rect area{int(panel.x), int(panel.y), int(panel.w), int(panel.h)};
        const SDL_Rect inside{0, 0, tw, th};
        if (!SDL_GetRectIntersection(&area, &inside, &area))
            return;
        SDL_Surface* read = SDL_RenderReadPixels(r, &area);
        if (!read)
            return;
        SDL_Surface* src = SDL_ConvertSurface(read, SDL_PIXELFORMAT_RGBA32);
        SDL_DestroySurface(read);
        if (!src)
            return;
        std::vector<float> a(size_t(fw) * size_t(fh) * 3), b(a.size());
        for (int y = 0; y < fh; ++y) {
            const int y0 = y * src->h / fh, y1 = std::max(y0 + 1, (y + 1) * src->h / fh);
            for (int x = 0; x < fw; ++x) {
                const int x0 = x * src->w / fw, x1 = std::max(x0 + 1, (x + 1) * src->w / fw);
                int sum[3] = {}, n = 0;
                for (int sy = y0; sy < y1; sy += 2) {
                    const auto* p = static_cast<const Uint8*>(src->pixels) + sy * src->pitch;
                    for (int sx = x0; sx < x1; sx += 2, ++n)
                        for (int ch = 0; ch < 3; ++ch)
                            sum[ch] += p[sx * 4 + ch];
                }
                for (int ch = 0; ch < 3; ++ch)
                    a[(size_t(y) * fw + x) * 3 + ch] = float(sum[ch]) / float(std::max(n, 1));
            }
        }
        SDL_DestroySurface(src);
        auto blur = [&](const std::vector<float>& from, std::vector<float>& to, bool across) {
            const int lines = across ? fh : fw, length = across ? fw : fh;
            const int step = across ? 3 : fw * 3, line = across ? fw * 3 : 3;
            for (int l = 0; l < lines; ++l)
                for (int ch = 0; ch < 3; ++ch) {
                    const float* in = from.data() + size_t(l) * line + ch;
                    float* out = to.data() + size_t(l) * line + ch;
                    auto at = [&](int i) { return in[size_t(std::clamp(i, 0, length - 1)) * step]; };
                    float sum = 0;
                    for (int i = -kRadius; i <= kRadius; ++i)
                        sum += at(i);
                    for (int i = 0; i < length; ++i) {
                        out[size_t(i) * step] = sum / (2 * kRadius + 1);
                        sum += at(i + kRadius + 1) - at(i - kRadius);
                    }
                }
        };
        for (int pass = 0; pass < kPasses; ++pass) {
            blur(a, b, true);
            blur(b, a, false);
        }
        std::vector<Uint8> px(size_t(fw) * size_t(fh) * 4);
        for (size_t i = 0; i < size_t(fw) * size_t(fh); ++i) {
            uint32_t grain = uint32_t(i) * 2654435761u;
            grain = (grain ^ (grain >> 15)) * 2246822519u;
            const float speck = float((grain >> 24) % 7) - 3.0f;
            for (int ch = 0; ch < 3; ++ch)
                px[i * 4 + ch] = Uint8(std::clamp(a[i * 3 + ch] * 0.92f + 22.0f + speck, 0.0f, 255.0f));
            px[i * 4 + 3] = 255;
        }
        if (frost && (fw != frost_w || fh != frost_h)) {
            SDL_DestroyTexture(frost);
            frost = nullptr;
        }
        if (!frost) {
            frost = SDL_CreateTexture(r, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, fw, fh);
            if (!frost)
                return;
            SDL_SetTextureScaleMode(frost, SDL_SCALEMODE_LINEAR);
            SDL_SetTextureBlendMode(frost, SDL_BLENDMODE_NONE);
            frost_w = fw, frost_h = fh;
        }
        SDL_UpdateTexture(frost, nullptr, px.data(), fw * 4);
        frost_stale = false;
    }
    // A fan of triangles over the rounded rectangle.
    constexpr int kArc = 8;
    std::vector<SDL_Vertex> points;
    std::vector<int> indices;
    auto add = [&](float x, float y) {
        points.push_back({{x, y}, {1, 1, 1, 1}, {(x - panel.x) / panel.w, (y - panel.y) / panel.h}});
    };
    add(panel.x + panel.w / 2, panel.y + panel.h / 2);
    const float cx[] = {panel.x + panel.w - radius, panel.x + radius, panel.x + radius, panel.x + panel.w - radius};
    const float cy[] = {panel.y + panel.h - radius, panel.y + panel.h - radius, panel.y + radius, panel.y + radius};
    for (int corner = 0; corner < 4; ++corner)
        for (int i = 0; i <= kArc; ++i) {
            const float t = (float(corner) + float(i) / kArc) * 1.5707963f;
            add(cx[corner] + radius * std::cos(t), cy[corner] + radius * std::sin(t));
        }
    const int rim = int(points.size()) - 1;
    for (int i = 0; i < rim; ++i) {
        indices.push_back(0);
        indices.push_back(1 + i);
        indices.push_back(1 + (i + 1) % rim);
    }
    SDL_RenderGeometry(r, frost, points.data(), int(points.size()), indices.data(), int(indices.size()));
}

void Menu::make_panel(int pw, int ph, int alpha) {
    if (pw == panel_w && ph == panel_h && alpha == panel_alpha)
        return;
    Ui2d* u = ui2d_new(pw, ph);
    if (!u)
        return;
    const double k = pw / double(W);
    ui2d_rrect_fill_alpha(u, 2 * k, 2 * k, (W - 4) * k, (H - 4) * k, 23 * k, 0x081323, alpha);
    ui2d_rrect(u, 2 * k, 2 * k, (W - 4) * k, (H - 4) * k, 23 * k, UI2D_NONE, 0x365574, 2 * k);
    const Uint8* px = ui2d_px(u, nullptr, nullptr);
    panel_px.assign(px, px + size_t(pw) * size_t(ph) * 4);
    panel_w = pw, panel_h = ph, panel_alpha = alpha;
    ui2d_free(u);
}

void Menu::draw(SDL_Renderer* r, int w, int h) {
    if (w <= 0 || h <= 0)
        return;
    const float z = std::min(w / float(W), h / float(H)) * .965f;
    const SDL_FRect dst{(w - W * z) * .5f, (h - H * z) * .5f, W * z, H * z};
    const int pw = std::max(1, int(std::lround(dst.w))), ph = std::max(1, int(std::lround(dst.h)));
    if (!opened) {
        // Made ready while the game loads, and again once a new window size has settled.
        wanted_for = pw == wanted_w && ph == wanted_h ? wanted_for + 1 : 0;
        wanted_w = pw, wanted_h = ph;
        if ((panel_alpha < 0 || wanted_for == 30) && (pw != panel_w || ph != panel_h)) {
            s = hooks.current();
            make_panel(pw, ph, s.menu_opacity * (s.menu_frosted ? 190 : 255) / 100);
            if (!controller) { // the picture of the pad, as it is with the usual buttons
                language();
                keys = input::default_bindings();
                draw_pad(r, nullptr);
            }
        }
        return;
    }
    int logicalW = w, logicalH = h;
    SDL_GetWindowSize(SDL_GetRenderWindow(r), &logicalW, &logicalH);
    bounds = {dst.x * logicalW / w, dst.y * logicalH / h, dst.w * logicalW / w, dst.h * logicalH / h};
    if (s.menu_frosted) // before anything of the menu is drawn: it blurs what is there
        draw_frost(r, {std::round(dst.x) + 2 * z, std::round(dst.y) + 2 * z, dst.w - 4 * z, dst.h - 4 * z}, 23 * z);
    // Drawn at the size it is shown, so the text is as sharp as the screen.
    if (image && (pw != image_w || ph != image_h)) {
        SDL_DestroyTexture(image);
        image = nullptr;
    }
    if (!image) {
        image = SDL_CreateTexture(r, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, pw, ph);
        if (!image)
            return;
        image_w = pw, image_h = ph;
        dirty = true;
        SDL_SetTextureBlendMode(image, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(image, SDL_SCALEMODE_LINEAR);
    }
    if (dirty) {
        // The panel lets the game through as much as the option says.
        make_panel(pw, ph, s.menu_opacity * (s.menu_frosted ? 190 : 255) / 100);
        Ui2d* u = ui2d_new(pw, ph);
        if (!u)
            return;
        if (panel_w == pw && panel_h == ph)
            std::memcpy(ui2d_px(u, nullptr, nullptr), panel_px.data(), panel_px.size());
        const double k = pw / double(W); // everything below is laid out on W x H
        constexpr long cyan = 0x65efde, white = 0xf1f6ff, muted = 0xb3c4dc, gold = 0xffbc62;
        auto rect = [&](double x, double y, double a, double b, long c) {
            ui2d_rect_fill(u, x * k, y * k, std::max(1.0, a * k), std::max(1.0, b * k), c, 255);
        };
        auto rrect = [&](double x, double y, double a, double b, double rad, long fill, long stroke, double sw) {
            ui2d_rrect(u, x * k, y * k, a * k, b * k, rad * k, fill, stroke, sw * k);
        };
        auto circle = [&](double x, double y, double rad, long fill, long stroke, double sw) {
            ui2d_circle(u, x * k, y * k, rad * k, fill, stroke, sw * k);
        };
        auto label = [&](const std::string& txt, double x, double y, int px, long color, int bold = 0, int centre = 0,
                         int max = 660) {
            auto f = ui2d_font_px(px * k, bold);
            while (px > 14 && ui2d_text_w(f, txt.c_str()) > max * k)
                f = ui2d_font_px(--px * k, bold);
            ui2d_text(u, f, txt.c_str(), x * k, y * k, color, centre);
        };
        // Twin chevrons echo the ship's silhouette without depending on imported graphics.
        for (int i = 0; i < 2; ++i) {
            const double b = 41 + i * 18;
            const double tri[] = {b * k, 66 * k, (b + 24) * k, 25 * k, (b + 38) * k, 25 * k, (b + 14) * k, 66 * k};
            ui2d_polygon(u, tri, 4, i ? cyan : 0x398ba9, UI2D_NONE, 0);
        }
        label("XENON 2", 116, 45, 38, white, 2);
        label("MEGABLAST", 307, 48, 22, cyan, 1);
        label("AMIGA     /     VULKAN", 891, 46, 19, muted, 1);
        circle(1131, 46, 16, 0x162e40, cyan, 1.5);
        rect(1125, 39, 4, 14, cyan);
        rect(1133, 39, 4, 14, cyan);
        rect(36, 144, 1128, 2, 0x244057);
        for (int i = 0; i < kTabs; ++i) {
            const double x = 36 + i * kTabW;
            if (tab == i) {
                rect(x, 92, kTabW, 52, 0x15344a);
                rect(x, 142, kTabW, 4, cyan);
            }
            label(tr(kTabNames[i]), x + kTabW / 2, 117, 23, tab == i ? cyan : muted, 1, 1, int(kTabW) - 10);
        }
        if (tab == kProfilesTab) {
            const int active = int(profile_of(s));
            for (int i = 0; i < int(rows.size()); ++i) {
                const int y = kCardTop + i * kCardStep;
                const bool sel = i == row;
                rrect(kCardX, y, kCardW, kCardH, 14, sel ? 0x1c4458 : 0x10233a, sel ? cyan : 0x2c4964, sel ? 3 : 1.5);
                label(rows[size_t(i)].title, W / 2, y + 40, 32, sel ? white : 0xd9e4f6, 1, 1, kCardW - 40);
                label(tr("desc_" + rows[size_t(i)].id), W / 2, y + 76, 19, muted, 0, 1, kCardW - 40);
                if (i == active) {
                    circle(kCardX + 32, y + kCardH / 2.0, 9, gold, UI2D_NONE, 0);
                    label(tr("active"), kCardX + kCardW + 22, y + kCardH / 2.0, 20, gold, 1, 0, 200);
                }
            }
        } else {
            const bool controls = tab == kControlsTab;
            for (int i = first; i < std::min(first + kVisible, int(rows.size())); ++i) {
                const Row& item = rows[size_t(i)];
                const int y = kTop + (i - first) * kStep;
                if (!item.modify) {
                    label(item.title, 55, y + 23, 18, cyan, 1);
                    rect(55, y + kStep - 2, 1085, 1, 0x365574);
                    continue;
                }
                const bool sel = i == row;
                if (sel) {
                    rrect(36, y, controls ? 374 : 1128, kStep - 2, 7, 0x1c4458, UI2D_NONE, 0);
                    rect(36, y + 6, 5, kStep - 14, cyan);
                } else {
                    rect(55, y + kStep - 2, controls ? 345 : 1085, 1, 0x172b42);
                }
                label(item.title, 58, y + 21, 24, sel ? white : 0xd9e4f6, sel ? 1 : 0, 0, controls ? 194 : 660);
                if (controls && !item.id.starts_with("key")) {
                    label(item.value, 334, y + 21, 21, cyan, 1, 1, 132);
                    continue;
                }
                const int cx = controls ? 334 : 988;
                if (sel && !item.value.empty() && !controls && (tab != 0 || item.id == "slot")) {
                    label("<", cx - 142, y + 20, 24, cyan, 1, 1);
                    label(">", cx + 142, y + 20, 24, cyan, 1, 1);
                }
                label(item.value, cx, y + 21, 23, sel ? cyan : muted, 1, 1, controls ? 130 : 244);
            }
            if (int(rows.size()) > kVisible) {
                const double sh = kVisible * kStep / double(rows.size());
                rect(1176, kTop, 3, kVisible * kStep, 0x1b3550);
                rect(1176, kTop + first * sh, 3, kVisible * sh, cyan);
            }
        }
        rect(36, 646, 1128, 1, 0x365574);
        const std::string& id = rows[size_t(row)].id;
        label(tr(id.starts_with("shader:") ? "help_shader_parameter" : "help_" + id), 48, 664, 19, muted, 0, 0, 1100);
        if (!message.empty())
            label(message, 48, 688, 18, gold, 0, 0, 1100);
        label(tr("footer"), 48, 710, 19, cyan, 1, 0, 1000);
        { // the version, in the bottom right corner
            const std::string v = "v" X2_RELEASE;
            auto f = ui2d_font_px(17 * k, 1);
            ui2d_text(u, f, v.c_str(), 1152 * k - ui2d_text_w(f, v.c_str()), 710 * k, muted, 0);
        }
        SDL_UpdateTexture(image, nullptr, ui2d_px(u, nullptr, nullptr), pw * 4);
        ui2d_free(u);
        dirty = false;
    }
    SDL_SetRenderDrawBlendMode(r, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(r, 2, 6, 16, Uint8(s.menu_opacity));
    SDL_RenderFillRect(r, nullptr);
    const SDL_FRect whole{std::round(dst.x), std::round(dst.y), float(pw), float(ph)}; // pixel for pixel
    SDL_RenderTexture(r, image, nullptr, &whole);
    if (tab == kControlsTab) {
        const SDL_FRect area{dst.x + 424 * z, dst.y + 166 * z, 740 * z, 450 * z};
        draw_pad(r, &area);
    }
}

} // namespace x2::startup
