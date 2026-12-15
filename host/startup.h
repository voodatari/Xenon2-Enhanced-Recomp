#pragma once
#include <string>
namespace x2::astra {
extern bool spanish; // the language of the first-run screens and the menu
bool import_screen(const std::string& assets);
// The timing measures of our Gods port: a game task for the Windows scheduler, without power throttling.
void game_priority();
bool first_run(const std::string& assets, const std::string& data, bool headless);
} // namespace x2::astra
