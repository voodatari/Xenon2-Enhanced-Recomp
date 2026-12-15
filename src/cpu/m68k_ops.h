// SPDX-License-Identifier: GPL-3.0-or-later
// The 68000 as the recompiled code uses it: registers, flags, bus, exceptions and the operations with their exact flag
// results (the undefined ones too). Shared by the runtime (cpu/m68k.cpp) and by the module built from the player's
// disks; each binary has its own cpu/bus pointers.
#pragma once
#include <cstdint>

namespace x2::cpu {

struct Cpu {
    uint32_t r[16];    // d0-d7, a0-a7 (a7 is the active stack pointer)
    uint32_t pc, ppc;  // next instruction and the one running (32 bits, as the 68000 keeps them)
    uint32_t other_sp; // the inactive stack pointer: USP in supervisor mode, SSP in user mode
    uint8_t x, n, z, v, c;
    uint8_t s, t1, int_mask;
    uint8_t int_level, nmi_pending, stopped;
    int32_t cycles; // left in the running slice
    int32_t initial_cycles, reset_cycles;
};

struct Bus {
    uint32_t (*read8)(uint32_t);
    uint32_t (*read16)(uint32_t);
    uint32_t (*read32)(uint32_t);
    void (*write8)(uint32_t, uint32_t);
    void (*write16)(uint32_t, uint32_t);
    void (*write32)(uint32_t, uint32_t);
};

inline Cpu* g_cpu = nullptr;
inline const Bus* g_bus = nullptr;

enum Vector : uint32_t {
    kVecIllegal = 4,
    kVecZeroDivide = 5,
    kVecChk = 6,
    kVecTrapV = 7,
    kVecPrivilege = 8,
    kVecLineA = 10,
    kVecLineF = 11,
    kVecUninitialized = 15,
    kVecAutovector = 24,
    kVecTrap = 32
};
// Clock cycles of each exception (the whole instruction, for those an instruction raises).
inline int exception_cycles(uint32_t vector) {
    switch (vector) {
        case kVecZeroDivide:
            return 38;
        case kVecChk:
            return 40;
        default:
            return vector >= kVecAutovector && vector < kVecTrap ? 44 : 34;
    }
}

inline uint32_t rd8(uint32_t a) {
    return g_bus->read8(a & 0xFFFFFFu);
}
inline uint32_t rd16(uint32_t a) {
    return g_bus->read16(a & 0xFFFFFFu);
}
inline uint32_t rd32(uint32_t a) {
    return g_bus->read32(a & 0xFFFFFFu);
}
inline void wr8(uint32_t a, uint32_t v) {
    g_bus->write8(a & 0xFFFFFFu, v & 0xFFu);
}
inline void wr16(uint32_t a, uint32_t v) {
    g_bus->write16(a & 0xFFFFFFu, v & 0xFFFFu);
}
inline void wr32(uint32_t a, uint32_t v) {
    g_bus->write32(a & 0xFFFFFFu, v);
}
// MOVE.L and MOVEM.L to a predecremented address write the two words separately, the low one first.
inline void wr32_down(uint32_t a, uint32_t v) {
    wr16(a + 2, v);
    wr16(a, v >> 16);
}

inline void push16(uint32_t v) {
    g_cpu->r[15] -= 2;
    wr16(g_cpu->r[15], v);
}
inline void push32(uint32_t v) {
    g_cpu->r[15] -= 4;
    wr32(g_cpu->r[15], v);
}
inline uint32_t pop16() {
    uint32_t a = g_cpu->r[15];
    g_cpu->r[15] = a + 2;
    return rd16(a);
}
inline uint32_t pop32() {
    uint32_t a = g_cpu->r[15];
    g_cpu->r[15] = a + 4;
    return rd32(a);
}

inline uint32_t get_ccr() {
    const Cpu& m = *g_cpu;
    return uint32_t(m.x) << 4 | uint32_t(m.n) << 3 | uint32_t(m.z) << 2 | uint32_t(m.v) << 1 | m.c;
}
inline void set_ccr(uint32_t v) {
    Cpu& m = *g_cpu;
    m.x = (v >> 4) & 1;
    m.n = (v >> 3) & 1;
    m.z = (v >> 2) & 1;
    m.v = (v >> 1) & 1;
    m.c = v & 1;
}
inline uint32_t get_sr() {
    return uint32_t(g_cpu->t1) << 15 | uint32_t(g_cpu->s) << 13 | uint32_t(g_cpu->int_mask) << 8 | get_ccr();
}
inline void set_supervisor(bool s) {
    Cpu& m = *g_cpu;
    if (s != bool(m.s)) {
        uint32_t t = m.r[15];
        m.r[15] = m.other_sp;
        m.other_sp = t;
    }
    m.s = s;
}
inline void set_sr_no_interrupt(uint32_t v) {
    g_cpu->t1 = (v >> 15) & 1;
    g_cpu->int_mask = (v >> 8) & 7;
    set_ccr(v);
    set_supervisor((v >> 13) & 1);
}

// Saves SR, enters supervisor mode and clears trace; returns the SR to stack.
inline uint32_t begin_exception() {
    const uint32_t sr = get_sr();
    g_cpu->t1 = 0;
    set_supervisor(true);
    return sr;
}
inline void interrupt(uint32_t level) {
    Cpu& m = *g_cpu;
    m.stopped = 0;
    const uint32_t sr = begin_exception();
    m.int_mask = uint8_t(level);
    uint32_t to = rd32((kVecAutovector + level) * 4);
    if (!to)
        to = rd32(kVecUninitialized * 4);
    push32(m.pc);
    push16(sr);
    m.pc = to;
    m.cycles -= exception_cycles(kVecAutovector + level);
}
inline void check_interrupts() {
    Cpu& m = *g_cpu;
    if (m.nmi_pending) {
        m.nmi_pending = 0;
        interrupt(7);
    } else if (m.int_level > m.int_mask)
        interrupt(m.int_level);
}
inline void set_sr(uint32_t v) {
    set_sr_no_interrupt(v);
    check_interrupts();
}
// An exception raised by the running instruction, whose own time `base` the caller still charges.
inline void trap(uint32_t vector, uint32_t stacked_pc, int base) {
    const uint32_t sr = begin_exception();
    push32(stacked_pc);
    push16(sr);
    g_cpu->pc = rd32(vector * 4);
    g_cpu->cycles -= exception_cycles(vector) - base;
}

inline bool cond(int cc) {
    const Cpu& m = *g_cpu;
    switch (cc) {
        case 0:
            return true;
        case 1:
            return false;
        case 2:
            return !m.c && !m.z;
        case 3:
            return m.c || m.z;
        case 4:
            return !m.c;
        case 5:
            return m.c;
        case 6:
            return !m.z;
        case 7:
            return m.z;
        case 8:
            return !m.v;
        case 9:
            return m.v;
        case 10:
            return !m.n;
        case 11:
            return m.n;
        case 12:
            return m.n == m.v;
        case 13:
            return m.n != m.v;
        case 14:
            return !m.z && m.n == m.v;
        default:
            return m.z || m.n != m.v;
    }
}

// --- flags --------------------------------------------------------------------------------------------------
inline void flags_logic(uint32_t r, uint32_t mask, uint32_t sign) {
    Cpu& m = *g_cpu;
    m.n = (r & sign) != 0;
    m.z = (r & mask) == 0;
    m.v = 0;
    m.c = 0;
}
// ADD/SUB/CMP: `s` source, `d` destination, `r` result, all of the operand's width.
inline void flags_add(uint32_t s, uint32_t d, uint32_t r, uint32_t sign) {
    Cpu& m = *g_cpu;
    m.n = (r & sign) != 0;
    m.v = ((s ^ r) & (d ^ r) & sign) != 0;
    m.x = m.c = (((s & d) | (~r & (s | d))) & sign) != 0;
}
inline void flags_sub(uint32_t s, uint32_t d, uint32_t r, uint32_t sign, bool set_x) {
    Cpu& m = *g_cpu;
    m.n = (r & sign) != 0;
    m.v = ((s ^ d) & (r ^ d) & sign) != 0;
    m.c = (((s & r) | (~d & (s | r))) & sign) != 0;
    if (set_x)
        m.x = m.c;
}

// --- shifts and rotates -------------------------------------------------------------------------------------
enum Shift { kAsr, kAsl, kLsr, kLsl, kRoxr, kRoxl, kRor, kRol };
// `v` shifted `count` times at width `bits`; sets the flags. `count` is 0..63 (register form).
inline uint32_t shift(Shift op, uint32_t v, uint32_t count, unsigned bits) {
    Cpu& m = *g_cpu;
    const uint64_t mask = bits == 32 ? 0xFFFFFFFFull : ((1ull << bits) - 1), msb = 1ull << (bits - 1), x = v & mask;
    uint64_t r = x;
    uint8_t carry = 0, over = 0;
    if (op == kRoxr || op == kRoxl) {
        uint64_t w = x | (uint64_t(m.x) << bits);
        const uint32_t width = bits + 1, k = count % width;
        const uint64_t all = (1ull << width) - 1;
        if (k)
            w = op == kRoxl ? (((w << k) | (w >> (width - k))) & all) : (((w >> k) | (w << (width - k))) & all);
        r = w & mask;
        carry = uint8_t((w >> bits) & 1);
        m.x = carry;
    } else if (count) {
        switch (op) {
            case kAsl:
                if (count >= bits) {
                    r = 0;
                    carry = count == bits ? uint8_t(x & 1) : 0;
                    over = x != 0;
                } else {
                    r = (x << count) & mask;
                    carry = uint8_t((x >> (bits - count)) & 1);
                    const uint64_t top = x >> (bits - 1 - count), ones = (1ull << (count + 1)) - 1;
                    over = !(top == 0 || top == ones);
                }
                m.x = carry;
                break;
            case kAsr:
                if (count >= bits) {
                    r = (x & msb) ? mask : 0;
                    carry = (x & msb) != 0;
                } else {
                    const int64_t sx = (x & msb) ? int64_t(x | ~mask) : int64_t(x);
                    r = uint64_t(sx >> count) & mask;
                    carry = uint8_t((x >> (count - 1)) & 1);
                }
                m.x = carry;
                break;
            case kLsl:
                if (count > bits)
                    r = 0;
                else {
                    r = count == bits ? 0 : ((x << count) & mask);
                    carry = uint8_t((x >> (bits - count)) & 1);
                }
                m.x = carry;
                break;
            case kLsr:
                if (count > bits)
                    r = 0;
                else {
                    r = count == bits ? 0 : (x >> count);
                    carry = uint8_t((x >> (count - 1)) & 1);
                }
                m.x = carry;
                break;
            case kRol: {
                const uint32_t k = count % bits;
                if (k)
                    r = ((x << k) | (x >> (bits - k))) & mask;
                carry = uint8_t(r & 1);
                break;
            }
            default: {
                const uint32_t k = count % bits;
                if (k)
                    r = ((x >> k) | (x << (bits - k))) & mask;
                carry = (r & msb) != 0;
                break;
            }
        }
    }
    m.n = (r & msb) != 0;
    m.z = r == 0;
    m.v = over;
    m.c = carry;
    return uint32_t(r);
}

// --- decimal ------------------------------------------------------------------------------------------------
inline uint32_t abcd(uint32_t s, uint32_t d) {
    Cpu& m = *g_cpu;
    uint32_t res = (s & 0x0F) + (d & 0x0F) + m.x;
    uint32_t v = ~res;
    if (res > 9)
        res += 6;
    res += (s & 0xF0) + (d & 0xF0);
    const bool carry = res > 0x99;
    m.x = m.c = carry;
    if (carry)
        res -= 0xA0;
    v &= res;
    m.v = (v & 0x80) != 0;
    m.n = (res & 0x80) != 0;
    res &= 0xFF;
    if (res)
        m.z = 0;
    return res;
}
inline uint32_t sbcd(uint32_t s, uint32_t d) {
    Cpu& m = *g_cpu;
    uint32_t res = (d & 0x0F) - (s & 0x0F) - m.x;
    uint32_t v = ~res;
    if (res > 9)
        res -= 6;
    res += (d & 0xF0) - (s & 0xF0);
    const bool carry = res > 0x99;
    m.x = m.c = carry;
    if (carry)
        res += 0xA0;
    res &= 0xFF;
    v &= res;
    m.v = (v & 0x80) != 0;
    m.n = (res & 0x80) != 0;
    if (res)
        m.z = 0;
    return res;
}
// Sets `write` when the destination changes (NBCD of 0 without extend leaves it alone).
inline uint32_t nbcd(uint32_t d, bool& write) {
    Cpu& m = *g_cpu;
    uint32_t res = (0x9A - d - m.x) & 0xFF;
    write = res != 0x9A;
    if (write) {
        uint32_t v = ~res;
        if ((res & 0x0F) == 0x0A)
            res = (res & 0xF0) + 0x10;
        res &= 0xFF;
        v &= res;
        m.v = (v & 0x80) != 0;
        if (res)
            m.z = 0;
        m.c = m.x = 1;
    } else {
        m.v = m.c = m.x = 0;
    }
    m.n = (res & 0x80) != 0;
    return res;
}

// --- multiply and divide ------------------------------------------------------------------------------------
inline void mulu(uint32_t& d, uint32_t s) {
    Cpu& m = *g_cpu;
    s &= 0xFFFF;
    for (uint32_t y = s; y; y >>= 1)
        if (y & 1)
            m.cycles -= 2;
    d = s * (d & 0xFFFF);
    m.n = d >> 31;
    m.z = d == 0;
    m.v = 0;
    m.c = 0;
}
inline void muls(uint32_t& d, uint32_t s) {
    Cpu& m = *g_cpu;
    s = uint32_t(int32_t(int16_t(s)));
    uint32_t prev = 0;
    for (uint32_t y = s; y; y >>= 1)
        if ((y & 1) != prev) {
            m.cycles -= 2;
            prev = 1 - prev;
        }
    d = s * uint32_t(int32_t(int16_t(d)));
    m.n = d >> 31;
    m.z = d == 0;
    m.v = 0;
    m.c = 0;
}
inline void divu(uint32_t& d, uint32_t s, uint32_t pc_next, int base) {
    Cpu& m = *g_cpu;
    s &= 0xFFFF;
    if (!s) {
        trap(kVecZeroDivide, pc_next, base);
        return;
    }
    const uint32_t q = d / s, rem = d % s;
    if (q >= 0x10000) {
        m.v = 1;
        return;
    }
    m.n = (q >> 15) & 1;
    m.z = q == 0;
    m.v = 0;
    m.c = 0;
    d = (q & 0xFFFF) | (rem << 16);
}
inline void divs(uint32_t& d, uint32_t s, uint32_t pc_next, int base) {
    Cpu& m = *g_cpu;
    const int32_t src = int16_t(s);
    if (!src) {
        trap(kVecZeroDivide, pc_next, base);
        return;
    }
    if (d == 0x80000000u && src == -1) {
        m.n = 0;
        m.z = 1;
        m.v = 0;
        m.c = 0;
        d = 0;
        return;
    }
    const int32_t q = int32_t(d) / src, rem = int32_t(d) % src;
    if (q != int16_t(q)) {
        m.v = 1;
        return;
    }
    m.n = (uint32_t(q) >> 15) & 1;
    m.z = q == 0;
    m.v = 0;
    m.c = 0;
    d = (uint32_t(q) & 0xFFFF) | (uint32_t(rem) << 16);
}
inline void chk(uint32_t reg, uint32_t bound, uint32_t pc_next, int base) {
    Cpu& m = *g_cpu;
    const int32_t v = int16_t(reg), b = int16_t(bound);
    m.z = v == 0;
    m.v = 0;
    m.c = 0;
    if (v >= 0 && v <= b)
        return;
    m.n = v < 0;
    trap(kVecChk, pc_next, base);
}

} // namespace x2::cpu
