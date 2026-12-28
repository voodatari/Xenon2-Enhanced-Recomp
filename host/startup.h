#pragma once
#include <functional>
#include <string>
namespace x2::startup {
extern bool spanish; // the language of the first-run screens and the menu
bool import_screen(const std::string& assets);
// Asks for the Megablast MP3 after a first import without RecompLauncher. `import` takes a file and says why not;
// Escape or closing the window goes on without it.
void soundtrack_screen(const std::function<bool(const std::string&, std::string&)>& import);
// Before the first game: what "Keep the GPU clock up" does, and that it has to go off if the game drops frames.
void gpu_busy_screen();
// The timing measures of our Gods port: a game task for the Windows scheduler, without power throttling.
void game_priority();
bool first_run(const std::string& assets, const std::string& data, bool headless);
} // namespace x2::startup
