// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 the xenon2-recomp authors
// Runs the 68000 code of the module translated on the player's PC (tools/recomp/recomp.py). There is no interpreter:
// every instruction that runs must be in the module.
#pragma once
#include "recomp/module.h"

#include <cstddef>
#include <string>

namespace x2 {
class Machine;
}

namespace x2::recomp {

// Takes the dispatch tables of a loaded module (its astra_init). False if it was built for another program.
bool attach(AstraInit init);
// Makes `m` run the attached module.
bool enable(Machine& m, std::string& err);
// Instructions in the attached module.
size_t translated_instructions();
// Instructions executed since the start.
uint64_t executed_instructions();
// The first address the game ran that has no translation (0: none). The CPU stops there.
uint32_t missing();
// The same, and forgets it (the CPU stays stopped until it is started again).
uint32_t take_missing();
// One slice: run up to `cycles`, as m68k_execute() would. Returns the cycles used.
int execute(int cycles);

} // namespace x2::recomp
