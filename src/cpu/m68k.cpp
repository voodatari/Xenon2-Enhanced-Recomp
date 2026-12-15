// SPDX-License-Identifier: GPL-3.0-or-later
#include "cpu/m68k.h"

namespace x2::cpu {

Cpu cpu{};
Bus bus_table{};

void attach_bus(const Bus* bus) {
    bus_table = *bus;
    g_cpu = &cpu;
    g_bus = &bus_table;
}

void load_sr(uint16_t sr) {
    cpu.t1 = (sr >> 15) & 1;
    cpu.s = (sr >> 13) & 1;
    cpu.int_mask = (sr >> 8) & 7;
    set_ccr(sr);
}

void reset(uint32_t pc, uint32_t ssp, uint16_t sr) {
    cpu = Cpu{};
    cpu.reset_cycles = 40; // the reset sequence, taken out of the first slice
    load_sr(sr);
    cpu.r[15] = ssp;
    if (!cpu.s)
        cpu.other_sp = ssp;
    cpu.pc = cpu.ppc = pc;
}

namespace {
// Extension words of an effective address, or -1 if `mode`/`reg` is not one of the 68000's.
int ea_words(int mode, int reg, int size) {
    if (mode < 5)
        return 0;
    if (mode < 7)
        return 1;
    switch (reg) {
        case 0:
        case 2:
        case 3:
            return 1;
        case 1:
            return 2;
        case 4:
            return size == 4 ? 2 : 1;
        default:
            return -1;
    }
}
} // namespace

int instruction_words(uint16_t op) {
    const int group = op >> 12, mode = (op >> 3) & 7, reg = op & 7, ss = (op >> 6) & 3, opmode = (op >> 6) & 7;
    auto with = [&](int size, int extra) {
        const int e = ea_words(mode, reg, size);
        return e < 0 ? 1 : 1 + extra + e;
    };
    const int size = ss == 2 ? 4 : ss == 1 ? 2 : 1;
    switch (group) {
        case 0x0:
            if (op & 0x0100)
                return mode == 1 ? 2 : with(1, 0); // MOVEP, BTST Dn
            if ((op & 0x0F00) == 0x0800)
                return with(1, 1); // BTST #n
            if (ss == 3 || (op & 0x0E00) == 0x0E00 || (op & 0x0E00) == 0x0800)
                return 1;
            if ((op & 0x3F) == 0x3C)
                return 2; // ORI/ANDI/EORI to CCR/SR
            return with(size, size == 4 ? 2 : 1);
        case 0x1:
        case 0x2:
        case 0x3: {
            const int sz = group == 1 ? 1 : group == 2 ? 4 : 2;
            const int s = ea_words(mode, reg, sz), d = ea_words(opmode, (op >> 9) & 7, sz);
            return s < 0 || d < 0 ? 1 : 1 + s + d;
        }
        case 0x4:
            if (op == 0x4E72)
                return 2;
            if ((op & 0xFFF8) == 0x4E50)
                return 2; // LINK
            if ((op & 0xFF80) == 0x4E80)
                return with(4, 0); // JSR, JMP
            if ((op & 0xFF00) == 0x4E00)
                return 1;
            if ((op & 0xF1C0) == 0x41C0)
                return with(4, 0); // LEA
            if ((op & 0xF1C0) == 0x4180)
                return with(2, 0); // CHK
            if ((op & 0xFFF8) == 0x4840)
                return 1; // SWAP
            if ((op & 0xFFF8) == 0x4880 || (op & 0xFFF8) == 0x48C0)
                return 1; // EXT
            if ((op & 0xFB80) == 0x4880)
                return with(4, 1); // MOVEM
            if (ss == 3)
                return with(2, 0); // MOVE SR/CCR, TAS, PEA
            return with(size, 0);
        case 0x5:
            if (ss == 3)
                return mode == 1 ? 2 : with(1, 0); // DBcc, Scc
            return with(size, 0);
        case 0x6:
            return (op & 0xFF) == 0 ? 2 : 1;
        case 0x8:
        case 0x9:
        case 0xB:
        case 0xC:
        case 0xD:
            if (opmode == 3 || opmode == 7)
                return with(opmode == 7 && group != 8 && group != 0xC ? 4 : 2, 0);
            if (opmode >= 4 && mode < 2)
                return 1; // ABCD, SBCD, ADDX, SUBX, CMPM, EXG
            return with(size, 0);
        case 0xE:
            return ss == 3 ? with(2, 0) : 1;
        default:
            return 1;
    }
}

void set_irq(unsigned level) {
    const uint8_t old = cpu.int_level;
    cpu.int_level = uint8_t(level);
    if (old != 7 && level == 7)
        cpu.nmi_pending = 1; // level 7 cannot be masked, on its rising edge
}

} // namespace x2::cpu
