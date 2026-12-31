// SPDX-License-Identifier: GPL-3.0-or-later
#include "startup.h"
#include "version.h"
#include "vulkan_effects.h"
#include "ui2d.h"
#include "import/importer.h"
#include "import/variants.h"
#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <timeapi.h>
#endif
#include <algorithm>
#include <filesystem>
#include <functional>
#include <memory>
#include <fstream>
#include <mutex>
#include <sstream>
#include <vector>

namespace x2::startup {
namespace fs = std::filesystem;
bool spanish = false;
void game_priority() {
#ifdef _WIN32
    timeBeginPeriod(1);
    SetPriorityClass(GetCurrentProcess(), ABOVE_NORMAL_PRIORITY_CLASS);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    // Windows' power saving (EcoQoS) delays a windowed game's thread by tens of milliseconds.
    struct {
        ULONG Version, ControlMask, StateMask;
    } throttle = {1, 1, 0};
    using SetInformation = BOOL(WINAPI*)(HANDLE, int, LPVOID, DWORD);
    if (auto set = reinterpret_cast<SetInformation>(
            reinterpret_cast<void*>(GetProcAddress(GetModuleHandleA("kernel32.dll"), "SetProcessInformation"))))
        set(GetCurrentProcess(), 4 /* ProcessPowerThrottling */, &throttle, sizeof throttle);
    using SetTask = HANDLE(WINAPI*)(const char*, DWORD*);
    if (auto avrt = LoadLibraryA("avrt.dll"))
        if (auto task = reinterpret_cast<SetTask>(
                reinterpret_cast<void*>(GetProcAddress(avrt, "AvSetMmThreadCharacteristicsA")))) {
            DWORD index = 0;
            task("Games", &index);
        }
#endif
}
namespace {
constexpr int kLeftButton = 180, kRightButton = 480, kButtonWidth = 260; // the two buttons of a choice
struct Screen {
    SDL_Window* window{};
    SDL_Renderer* render{};
    SDL_Texture* image{};
    bool open() {
        if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD) || !SDL_HideCursor())
            return false;
        window = SDL_CreateWindow("Xenon 2 Megablast: Enhanced Recomp", 920, 460,
                                  X2_GPU_WINDOW | (SDL_getenv("X2_HIDDEN") ? SDL_WINDOW_HIDDEN : 0));
        if (window)
            render = vulkan_renderer(window);
        if (render)
            image = SDL_CreateTexture(render, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, 920, 460);
        if (!image)
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Vulkan", SDL_GetError(), window);
        return image;
    }
    // `footer` replaces the keys of the disk screen; `preparing` shows where the compiled game goes instead.
    // With `second`, two buttons side by side (kLeftButton and kRightButton), the one `focus` names filled.
    void show(std::string title, std::string note, std::string action, bool preparing = false,
              const char* footer = nullptr, std::string second = "", int focus = 0) {
        Ui2d* u = ui2d_new(920, 460);
        ui2d_rect_fill(u, 0, 0, 920, 460, 0x081323, 255);
        ui2d_rect_fill(u, 50, 45, 5, 39, 0x65efde, 255);
        auto label = [&](std::string txt, int x, int y, int size, long color, int centre = 0) {
            auto f = ui2d_font_px(size, 1);
            while (size > 14 && ui2d_text_w(f, txt.c_str()) > 820)
                f = ui2d_font_px(--size, 1);
            if (centre == 2) { // aligned on the right at x
                x -= int(ui2d_text_w(f, txt.c_str()));
                centre = 0;
            }
            ui2d_text(u, f, txt.c_str(), x, y, color, centre);
        };
        label("XENON 2    /    MEGABLAST", 74, 63, 29, 0xf1f6ff);
        label("ENHANCED RECOMP", 870, 66, 19, 0x65efde, 2);
        ui2d_rrect(u, 48, 119, 824, 275, 16, 0x112339, 0x2d4d69, 2);
        // The note can have several lines, around the height of a single one; the title makes room for them.
        const int more = int(std::count(note.begin(), note.end(), '\n'));
        label(title, 460, 178 - 10 * more, 32, 0xf1f6ff, 1);
        int y = 235 - 14 * more;
        for (size_t from = 0; from <= note.size(); y += 28) {
            const size_t to = std::min(note.find('\n', from), note.size());
            label(note.substr(from, to - from), 460, y, 20, 0xb3c4dc, 1);
            from = to + 1;
        }
        if (!second.empty()) {
            for (int i = 0; i < 2; ++i) {
                const int x = i ? kRightButton : kLeftButton;
                if (i == focus)
                    ui2d_rrect(u, x, 295, kButtonWidth, 60, 10, 0x65efde, UI2D_NONE, 0);
                else
                    ui2d_rrect(u, x, 295, kButtonWidth, 60, 10, 0x112339, 0x65efde, 2);
                label(i ? second : action, x + kButtonWidth / 2, 324, 22, i == focus ? 0x081323 : 0x65efde, 1);
            }
        } else if (!action.empty()) {
            ui2d_rrect(u, 260, 295, 400, 60, 10, 0x65efde, UI2D_NONE, 0);
            label(action, 460, 324, 22, 0x081323, 1);
        }
        label(footer      ? footer
              : preparing ? (spanish ? "El resultado se guardará en este equipo."
                                     : "The compiled game will be cached on this PC.")
                          : (spanish ? "Intro   Elegir archivos       •       Esc   Salir       •       F2   English"
                                     : "Enter   Choose files       •       Esc   Exit       •       F2   Español"),
              50, 429, 18, 0xb3c4dc);
        SDL_UpdateTexture(image, nullptr, ui2d_px(u, nullptr, nullptr), 920 * 4);
        ui2d_free(u);
        SDL_RenderTexture(render, image, nullptr, nullptr);
        SDL_RenderPresent(render);
    }
    ~Screen() {
        if (image)
            SDL_DestroyTexture(image);
        if (render)
            SDL_DestroyRenderer(render);
        if (window)
            SDL_DestroyWindow(window);
    }
};
bool import_disks(SDL_Window* window, const std::vector<std::string>& paths, const std::string& assets) {
    auto result = import::import_paths(paths);
    for (const auto& item : result.messages)
        std::printf("%s\n", import::format_message(item).c_str());
    if (result.status == import::Status::Ok) {
        std::string why;
        if (import::write_assets(assets, result, why))
            return true;
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Xenon 2 Megablast: Enhanced Recomp", why.c_str(), window);
    }
    return false;
}
struct Pick {
    std::mutex lock;
    std::vector<std::string> files;
    bool done = false;
};
void SDLCALL chosen(void* param, const char* const* paths, int) {
    std::unique_ptr<std::shared_ptr<Pick>> ref(static_cast<std::shared_ptr<Pick>*>(param));
    auto& p = **ref;
    std::lock_guard guard(p.lock);
    if (paths)
        for (; *paths; ++paths)
            p.files.emplace_back(*paths);
    p.done = true;
}
// A click on one of the two buttons: 0 the left one, 1 the right one, else -1.
int clicked_button(const SDL_Event& e) {
    if (e.type != SDL_EVENT_MOUSE_BUTTON_DOWN || e.button.y < 292 || e.button.y >= 358)
        return -1;
    for (int i = 0; i < 2; ++i) {
        const int x = i ? kRightButton : kLeftButton;
        if (e.button.x >= x && e.button.x < x + kButtonWidth)
            return i;
    }
    return -1;
}
// Enter, the south button of a pad or a click on the button of the screen.
bool asks_for_dialog(const SDL_Event& e) {
    return (e.type == SDL_EVENT_KEY_DOWN && e.key.scancode == SDL_SCANCODE_RETURN) ||
           (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && e.gbutton.button == SDL_GAMEPAD_BUTTON_SOUTH) ||
           (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN && e.button.y >= 292 && e.button.y < 358 && e.button.x > 255 &&
            e.button.x < 665);
}
} // namespace

void soundtrack_screen(const std::function<bool(const std::string&, std::string&)>& import) {
    Screen screen;
    if (!screen.open())
        return;
    std::string refused; // why the last file was not taken
    bool dialog = false;
    int focus = 0; // 0 choose the MP3, 1 skip
    auto pick = std::make_shared<Pick>();
    std::vector<std::string> paths;
    auto paint = [&]() {
        const std::string note = refused.empty()
                                     ? (spanish ? "El MP3 de Megablast de Bomb the Bass: el juego lo reconoce y lo "
                                                  "sincroniza. Sin él, música de Amiga."
                                                : "The MP3 of Megablast by Bomb the Bass: the game recognises it and "
                                                  "lines it up. Without it, the Amiga music.")
                                     : refused;
        screen.show(refused.empty() ? (spanish ? "Añade la música Megablast" : "Add the Megablast music")
                                    : (spanish ? "No es la grabación de Megablast" : "Not the Megablast recording"),
                    note, spanish ? "Elegir MP3" : "Choose MP3", false,
                    spanish ? "Intro   Aceptar       •       Tab   Cambiar       •       Esc   Pasar       •       "
                              "También puedes arrastrar el MP3"
                            : "Enter   Accept       •       Tab   Change       •       Esc   Skip       •       You "
                              "can also drop the MP3 here",
                    spanish ? "Pasar" : "Skip", focus);
    };
    paint();
    for (;;) {
        SDL_Event e;
        bool submit = false;
        if (SDL_WaitEventTimeout(&e, 60)) {
            const bool key = e.type == SDL_EVENT_KEY_DOWN, pad = e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN;
            if (e.type == SDL_EVENT_QUIT || (key && e.key.scancode == SDL_SCANCODE_ESCAPE) ||
                (pad && e.gbutton.button == SDL_GAMEPAD_BUTTON_EAST))
                return;
            if ((key && (e.key.scancode == SDL_SCANCODE_LEFT || e.key.scancode == SDL_SCANCODE_RIGHT ||
                         e.key.scancode == SDL_SCANCODE_TAB)) ||
                (pad && (e.gbutton.button == SDL_GAMEPAD_BUTTON_DPAD_LEFT ||
                         e.gbutton.button == SDL_GAMEPAD_BUTTON_DPAD_RIGHT))) {
                focus ^= 1;
                paint();
            }
            if (e.type == SDL_EVENT_WINDOW_EXPOSED)
                paint();
            if (e.type == SDL_EVENT_DROP_FILE && e.drop.data)
                paths.emplace_back(e.drop.data);
            if (e.type == SDL_EVENT_DROP_COMPLETE)
                submit = true;
            const int button = clicked_button(e);
            const bool accept =
                (key && e.key.scancode == SDL_SCANCODE_RETURN) || (pad && e.gbutton.button == SDL_GAMEPAD_BUTTON_SOUTH);
            if (button == 1 || (accept && focus == 1))
                return;
            if (!dialog && (button == 0 || (accept && focus == 0))) {
                static const SDL_DialogFileFilter kMp3[] = {{"MP3", "mp3"}};
                dialog = true;
                SDL_ShowOpenFileDialog(chosen, new std::shared_ptr<Pick>(pick), screen.window, kMp3, 1, nullptr, false);
            }
        }
        if (dialog) {
            std::lock_guard guard(pick->lock);
            if (pick->done) {
                paths.swap(pick->files);
                pick->done = false;
                dialog = false;
                submit = true;
            }
        }
        if (submit && !paths.empty()) {
            screen.show(spanish ? "Reconociendo la canción" : "Recognising the song",
                        spanish ? "Un momento." : "One moment.", "", false, "");
            std::string msg;
            const bool ok = import(paths.front(), msg);
            std::printf("soundtrack: %s\n", msg.c_str());
            if (ok)
                return;
            refused = msg;
            paths.clear();
            paint();
        }
    }
}

void gpu_busy_screen() {
    Screen screen;
    if (!screen.open())
        return;
    auto paint = [&]() {
        screen.show(spanish ? "Si el juego pierde fotogramas" : "If the game drops frames",
                    spanish ? "El juego da trabajo extra a la gráfica para que su ahorro de energía no la frene.\n"
                              "Si en la intro tu equipo no puede con él, lo desactiva él solo.\n"
                              "Para cambiarlo: Esc, pestaña Sistema, «Mantener la gráfica a ritmo»."
                            : "The game gives the GPU extra work so that its power saving does not slow it down.\n"
                              "If your computer cannot keep up with it in the intro, the game turns it off.\n"
                              "To change it: Esc, System tab, \"Keep the GPU clock up\".",
                    spanish ? "Jugar" : "Play", false,
                    spanish ? "Intro   Jugar       •       Este aviso solo sale la primera vez"
                            : "Enter   Play       •       This is only shown the first time");
    };
    paint();
    std::vector<SDL_Gamepad*> pads; // their buttons only arrive from an open one
    for (bool wait = true; wait;) {
        SDL_Event e;
        if (!SDL_WaitEventTimeout(&e, 60))
            continue;
        if (e.type == SDL_EVENT_GAMEPAD_ADDED)
            pads.push_back(SDL_OpenGamepad(e.gdevice.which));
        if (e.type == SDL_EVENT_WINDOW_EXPOSED)
            paint();
        wait = !(e.type == SDL_EVENT_QUIT || asks_for_dialog(e) ||
                 (e.type == SDL_EVENT_KEY_DOWN && e.key.scancode == SDL_SCANCODE_ESCAPE));
    }
    for (SDL_Gamepad* pad : pads)
        SDL_CloseGamepad(pad);
}

bool import_screen(const std::string& assets) {
    Screen screen;
    if (!screen.open())
        return false;
    bool bad = false, dialog = false;
    auto pick = std::make_shared<Pick>();
    std::vector<std::string> paths;
    auto paint = [&]() {
        screen.show(bad ? (spanish ? "No se han reconocido los discos" : "No supported disks found")
                        : (spanish ? "Arrastra tus discos de Amiga aquí" : "Drop your Amiga disks here"),
                    spanish ? "Selecciona el juego completo en ADF, IPF, DMS, LHA o ZIP."
                            : "Select the complete set of ADF, IPF, DMS, LHA or ZIP files.",
                    spanish ? "Elegir archivos" : "Choose files");
    };
    paint();
    for (;;) {
        SDL_Event e;
        bool submit = false;
        if (SDL_WaitEventTimeout(&e, 60)) {
            if (e.type == SDL_EVENT_QUIT || (e.type == SDL_EVENT_KEY_DOWN && e.key.scancode == SDL_SCANCODE_ESCAPE))
                return false;
            if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && e.key.scancode == SDL_SCANCODE_F2) {
                spanish = !spanish;
                paint();
            }
            if (e.type == SDL_EVENT_WINDOW_EXPOSED)
                paint();
            if (e.type == SDL_EVENT_DROP_FILE && e.drop.data)
                paths.emplace_back(e.drop.data);
            if (e.type == SDL_EVENT_DROP_COMPLETE)
                submit = true;
            if (!dialog && asks_for_dialog(e)) {
                dialog = true;
                SDL_ShowOpenFileDialog(chosen, new std::shared_ptr<Pick>(pick), screen.window, nullptr, 0, nullptr,
                                       true);
            }
        }
        if (dialog) {
            std::lock_guard guard(pick->lock);
            if (pick->done) {
                paths.swap(pick->files);
                pick->done = false;
                dialog = false;
                submit = true;
            }
        }
        if (submit && !paths.empty()) {
            if (import_disks(screen.window, paths, assets))
                return true;
            paths.clear();
            bad = true;
            paint();
        }
    }
}
} // namespace x2::startup

#ifdef X2_RUNTIME
#include "recomp/recomp.h"
#include "import/sha1.h"
namespace x2::startup {
bool first_run(const std::string& assets, const std::string& data, bool headless) {
    auto fail = [&](const std::string& text) {
        std::fprintf(stderr, "%s\n", text.c_str());
        if (!headless && !SDL_getenv("X2_HIDDEN"))
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Xenon 2 Megablast: Enhanced Recomp", text.c_str(), nullptr);
        return false;
    };
    auto hash = [](fs::path p) {
        std::ifstream file(p, std::ios::binary);
        std::ostringstream stream;
        stream << file.rdbuf();
        auto bytes = stream.str();
        return import::sha1_hex(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size());
    };
    // Addresses the game ran without a translation (main.cpp notes them) rebuild the module with them included.
    const auto missing = fs::absolute(fs::path(data) / "recomp_missing.txt");
    std::string inputs = hash(fs::path(assets) / "game_0400.bin") + hash(fs::path(assets) / "disc2.bin");
    if (fs::exists(fs::path(assets) / "intro.bin"))
        inputs += hash(fs::path(assets) / "intro.bin");
    if (fs::exists(missing))
        inputs += hash(missing);
    const auto key = import::sha1_hex(reinterpret_cast<const uint8_t*>(inputs.data()), inputs.size());
    const auto base = fs::path(SDL_GetBasePath());
    auto tools = base / "compiler";
    if (!fs::exists(tools / "tools/first_run.py"))
        tools = (base / "..").lexically_normal(); // dev build/
    const auto directory = fs::absolute(fs::path(data) / "cache" / X2_CACHE_VERSION / key);
#ifdef _WIN32
    const auto dll = directory / "amiga.dll";
#elif defined(__APPLE__)
    const auto dll = directory / "amiga.dylib";
#else
    const auto dll = directory / "amiga.so";
#endif
    auto attach = [&]() {
        auto* so = SDL_LoadObject(dll.string().c_str());
        if (!so)
            return false;
        auto init = reinterpret_cast<ModuleInit>(SDL_LoadFunction(so, "x2r_init"));
        if (recomp::attach(init))
            return true; // module must stay resident until process exit
        SDL_UnloadObject(so);
        return false;
    };
    std::error_code ec;
    fs::create_directories(directory, ec);
    if (ec)
        return fail(ec.message());
    if (fs::is_regular_file(dll) && attach()) {
        std::printf("recomp: cached disk module\n");
        return true;
    }
#ifdef _WIN32
    const auto python = tools / "python/python.exe";
    std::string app = fs::exists(python) ? python.string() : "python.exe";
#else
    const auto python = tools / "python/bin/python3";
    std::string app = fs::exists(python) ? python.string() : "python3";
#endif
    auto script = (tools / "tools/first_run.py").string();
    auto work = directory.string();
    auto source = fs::absolute(assets).string();
    auto extra = missing.string();
    const char* args[] = {app.c_str(),    "-I",         "-B",          script.c_str(),
                          source.c_str(), work.c_str(), extra.c_str(), nullptr};
    Screen screen;
    if (!headless && !screen.open())
        return false;
    auto props = SDL_CreateProperties();
    SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, args);
#ifdef _WIN32
    // CREATE_NO_WINDOW for the worker and its compiler children. A background
    // process reports status zero in SDL: loading and checking the module is mandatory.
    SDL_SetBooleanProperty(props, SDL_PROP_PROCESS_CREATE_BACKGROUND_BOOLEAN, true);
#endif
    auto* job = SDL_CreateProcessWithProperties(props);
    SDL_DestroyProperties(props);
    if (!job)
        return fail(std::string("First run: ") + SDL_GetError());
    const char* es[] = {"Preparando tus discos", "Traduciendo el código 68000", "Compilando el juego"};
    const char* en[] = {"Preparing disks", "Translating 68000 code", "Compiling the game"};
    int status = 1;
    bool cancelled = false;
    int previous = -1;
    while (!SDL_WaitProcess(job, false, &status)) {
        int phase = 0;
        std::ifstream(directory / "progress") >> phase;
        if (phase < 0 || phase > 2)
            phase = 0;
        if (previous != phase) {
            std::printf("progress %.2f %s\n", 0.15 + 0.35 * phase, en[phase]);
            std::fflush(stdout);
            previous = phase;
        }
        if (!headless) {
            SDL_Event e;
            while (SDL_PollEvent(&e))
                if (e.type == SDL_EVENT_QUIT ||
                    (e.type == SDL_EVENT_KEY_DOWN && e.key.scancode == SDL_SCANCODE_ESCAPE)) {
                    cancelled = true;
                    SDL_HideWindow(screen.window);
                }

            if (!cancelled)
                screen.show((spanish ? es : en)[phase],
                            spanish ? "Solo la primera vez. Tarda menos de un minuto."
                                    : "Only on first use. It takes less than a minute.",
                            std::to_string(phase) + " / 2", true);
        }
        SDL_Delay(150);
    }
    SDL_DestroyProcess(job);
    if (cancelled)
        return false;
    if (status != 0 || !attach())
        return fail(std::string(spanish ? "Error de compilación. Consulta " : "Compilation failed. See ") +
                    (directory / "build.log").string() + "\n" + SDL_GetError());
    std::printf("recomp: first run complete\n");
    return true;
}
} // namespace x2::startup
#endif
