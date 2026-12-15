// SPDX-License-Identifier: GPL-3.0-or-later
// The machine's 68000 state. The instructions themselves are the recompiled module's (recomp/recomp.h runs it); here
// are the parts the hardware drives: reset, interrupt requests and the slice's cycle counter.
#pragma once
#include "cpu/m68k_ops.h"

namespace x2::cpu {

extern Cpu cpu;

// The bus the CPU is wired to. It has a fixed address, so a module can be loaded before the machine exists.
extern Bus bus_table;
// Points g_cpu at `cpu` and copies the machine's callbacks into bus_table (g_bus).
void attach_bus(const Bus* bus);
// The state after a reset that found `ssp` and `pc` in the vectors, then loaded `sr`.
void reset(uint32_t pc, uint32_t ssp, uint16_t sr);
// The interrupt level on the IPL lines (0 = none); taken at the start of the next slice.
void set_irq(unsigned level);
inline int cycles_run() {
    return cpu.initial_cycles - cpu.cycles;
}
inline void end_timeslice() {
    cpu.initial_cycles -= cpu.cycles;
    cpu.cycles = 0;
}
// Writes SR without changing stacks or taking interrupts (for the host setting up state).
void load_sr(uint16_t sr);
// Length in words of the instruction an opcode word starts (1 for illegal opcodes). The timing model places the
// prefetch bus cycles with it.
int instruction_words(uint16_t op);

} // namespace x2::cpu
