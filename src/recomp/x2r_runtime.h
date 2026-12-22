// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 the xenon2-recomp authors
// Included by every generated file (tools/recomp/recomp.py): the CPU, the two checks before each instruction and the
// register names the generated lines use.
#pragma once
#include "recomp/module.h"

extern const ModuleBus* x2r_bus;

#define X2R_NOINLINE __attribute__((noinline))

// The two checks before every translated instruction are functions, not macros: repeated in line thousands of times
// they more than double the time the player's machine takes to compile the module.

// The slice's cycle count, then the per-instruction hook. A hook that moves the PC (a trap standing in for a routine)
// ends the translated run; the dispatcher continues at the new PC without calling the hook again. True: return.
static X2R_NOINLINE bool x2r_boundary(uint32_t want) {
    if (x2::cpu::g_cpu->cycles <= 0)
        return true;
    x2r_bus->hook(x2::cpu::g_cpu->pc);
    // a trap moved the PC, or holds the CPU until the next interrupt: the instruction does not run now
    if (x2::cpu::g_cpu->pc != want || x2::cpu::g_cpu->stopped) {
        *x2r_bus->hooked = 1;
        return true;
    }
    return false;
}
// The bytes in memory must be the ones this code was translated from (w[0] is the opcode): otherwise the dispatcher
// tries another translation of this address (another level module). The hook for this boundary has already run.
static X2R_NOINLINE bool x2r_fetch(uint32_t at, uint32_t want, const uint16_t* w, int n) {
    const uint8_t* ram = *x2r_bus->ram;
    for (int i = 0; i < n; ++i)
        if (uint16_t(ram[at + 2 * i] << 8 | ram[at + 2 * i + 1]) != w[i]) {
            *x2r_bus->hooked = 1;
            return true;
        }
    x2::cpu::g_cpu->ppc = want;
    x2::cpu::g_cpu->pc = want + 2 * n;
    return false;
}

using namespace x2::cpu;
#define M (*x2::cpu::g_cpu)
#define d0 M.r[0]
#define d1 M.r[1]
#define d2 M.r[2]
#define d3 M.r[3]
#define d4 M.r[4]
#define d5 M.r[5]
#define d6 M.r[6]
#define d7 M.r[7]
#define a0 M.r[8]
#define a1 M.r[9]
#define a2 M.r[10]
#define a3 M.r[11]
#define a4 M.r[12]
#define a5 M.r[13]
#define a6 M.r[14]
#define a7 M.r[15]
