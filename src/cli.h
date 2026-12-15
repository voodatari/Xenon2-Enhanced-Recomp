// SPDX-License-Identifier: GPL-3.0-or-later
// The command line: what RecompLauncher passes (import and prepare), a few window switches, and the headless runs
// used to check the game against recorded replays.
#pragma once
#include "modern/present.h"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace x2 {
class Machine;
}

namespace x2::cli {

struct InputEvent {
    uint32_t frame;
    enum Kind { Key, Fire, Joy, Joy2 } kind;
    uint8_t code;
    uint32_t hold;
    uint8_t dirs = 0; // Joy, Joy2 (the second player's stick, port 1): 1 up, 2 down, 4 left, 8 right, 16 fire
};

// TEST ONLY: a state poke of a replay script. handler != 0 ("pokeobj"): addr is an offset, written in every object of
// the game's hittable list whose hit handler (+$A) is handler.
struct Poke {
    uint32_t from, to, addr, value;
    int size;
    uint32_t handler = 0;
};
void apply_poke(Machine& m, const Poke& p, uint32_t objlist_head);

struct Options {
    bool help = false, version = false, print_data_dir = false;
    std::string assets, data_dir;
    // Disks and soundtrack: --import PATH [PATH2], or --prepare --disc1= --disc2= --soundtrack= (RecompLauncher).
    std::vector<std::string> import_paths;
    std::string prepare_ost;
    bool prepare = false;
    int fullscreen = -1; // --fullscreen 1, --windowed 0: over the saved option
    // Headless checks.
    bool headless = false;
    bool intro = false;       // --intro: run the disk's intro first, as a window does
    bool two_players = false; // --two-players: "2 PLAYER GAME" starts the two-ships game (the window has the option)
    uint32_t frames = 500;
    bool frames_set = false;
    std::vector<InputEvent> input;
    std::vector<Poke> pokes;
    std::vector<std::pair<uint32_t, std::string>> screenshots; // --screenshot-at F:FILE
    uint32_t hash_every = 0;
    bool audio_hash = false;
    std::string audio_out;              // --audio-out FILE.wav
    x2::modern::PresentOptions present; // --modern interp,zoom,scale=N,extend=edge|mirror
    std::string modern_out;             // --modern-out F-G:- prints a hash of every presented picture
    uint32_t modern_out_from = 0, modern_out_to = 0;
    int modern_rate = 60;
};

void usage();
// False after a message on stderr.
bool parse_args(int argc, char** argv, Options& o);

} // namespace x2::cli
