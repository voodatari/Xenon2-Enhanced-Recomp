// SPDX-License-Identifier: GPL-3.0-or-later
// The contract between the program and the module translated on the player's PC: the program's CPU state and bus, which
// the translated code runs on. Both are built by the same compiler (zig), so the CPU struct has one layout.
#pragma once
#include "cpu/m68k_ops.h"
#include "recomp/x2r_api.h"

struct ModuleBus {
    x2::cpu::Cpu* cpu;
    const x2::cpu::Bus* bus;
    uint8_t** ram;          // chip RAM, for the code-identity checks
    int* hooked;            // set when a translated function returns after calling the hook for the current PC
    void (*hook)(uint32_t); // before every instruction
};
using ModuleInit = const x2r_module* (*)(const ModuleBus*, unsigned bytes, unsigned cpu_bytes);
