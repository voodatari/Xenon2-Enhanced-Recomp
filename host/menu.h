// SPDX-License-Identifier: GPL-3.0-or-later
// The in-game menu of the options. It is drawn over the game, and it opens again on the tab and the row it was
// closed on.
#pragma once
#include "input/input.h"
#include "settings.h"

#include <SDL3/SDL.h>

#include <array>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace x2::startup {

struct MenuHooks {
    std::function<Settings()> current;          // the options in force
    std::function<void(const Settings&)> apply; // puts them in force and saves them
    std::function<bool(const input::Bindings&, std::string&)> save_bindings;
    std::function<bool(int slot, bool save, std::string&)> state; // save states
    std::function<bool(const std::string& path, std::string&)> import_soundtrack;
    std::function<std::vector<std::string>()> resolutions; // the 16:9 full screen modes at 60 Hz
    std::function<void()> reset_game, quit;
    std::function<void(bool open)> set_open;
};

class Menu {
public:
    Menu(MenuHooks hooks, std::string data_dir);
    ~Menu();
    void open(int w, int h, const input::Bindings& bindings);
    bool active() const { return opened; }
    void handle(const SDL_Event& e);
    void draw(SDL_Renderer* r, int w, int h);

private:
    static constexpr int kTabs = 7;
    struct Row {
        std::string id, title, value;
        std::function<void(int)> modify; // empty: the title of a section
    };
    std::vector<Row> rows;
    MenuHooks hooks;
    std::string dir, message;
    Settings s;
    input::Bindings keys;
    bool opened = false, dirty = true;
    int tab = 0, row = 0, first = 0, slot = 1, bind = -1, confirm = -1;
    std::array<int, kTabs> tab_row{}, tab_first{};
    input::PadBindings mapped;
    std::string mapped_language, strings_language;
    SDL_Texture* controller = nullptr;
    SDL_Texture* image = nullptr;
    int image_w = 0, image_h = 0;
    SDL_FRect bounds{};
    SDL_Texture* frost = nullptr; // what is behind the panel, blurred
    int frost_w = 0, frost_h = 0;
    bool frost_stale = true; // what is behind the panel may have changed
    void draw_frost(SDL_Renderer* r, const SDL_FRect& panel, float radius);
    // The empty panel (its fill and border) takes most of the time a page takes to draw and is the same on every
    // page: it is kept, and made before the menu is first opened.
    std::vector<Uint8> panel_px;
    int panel_w = 0, panel_h = 0, panel_alpha = -1;
    int wanted_w = 0, wanted_h = 0, wanted_for = 0; // the size seen while closed, and for how many pictures
    void make_panel(int pw, int ph, int alpha);
    std::map<std::string, std::string> strings;

    void draw_pad(SDL_Renderer* r, const SDL_FRect* area); // no area: only get its picture ready
    void refresh();
    void language();
    void close();
    void dispatch(int direction);
    void page(int n);
    void reveal_row();
    void move_row(int direction);
    void use_profile(Profile p);
    std::string tr(const std::string& id) const;
};

} // namespace x2::startup
