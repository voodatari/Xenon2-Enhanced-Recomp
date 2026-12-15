# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 the xenon2-recomp authors
"""MC68000 decoder for the recompiler: every instruction of the plain 68000, its operands, length, cycle count and
control flow. emit.py turns what this returns into C++.

An effective address is (kind, reg): 'dn', 'an', 'ai' (An), 'pi' (An)+, 'pd' -(An), 'di' d16(An), 'ix' d8(An,Xn),
'aw', 'al', 'pcdi', 'pcix', 'imm'. Cycle counts are the Motorola table values the port has always used; the few places
where the real chip differs are corrected at run time by the timing model (src/machine_timing.cpp).
"""

SIZES = {0: 1, 1: 2, 2: 4}


class Decoded:
    __slots__ = ("op", "name", "size", "src", "dst", "cycles", "data", "ext_words", "length")

    def __init__(self, op, name, size=0, src=None, dst=None, cycles=4, data=None, extra=0):
        self.op, self.name, self.size, self.src, self.dst = op, name, size, src, dst
        self.cycles, self.data = cycles, data
        n = extra  # extension words of the instruction itself (immediate data, register list, displacement)
        for ea in (src, dst):
            if ea is None:
                continue
            k = ea[0]
            if k in ("di", "ix", "aw", "pcdi", "pcix"):
                n += 1
            elif k == "al":
                n += 2
            elif k == "imm":
                n += 2 if size == 4 else 1
        self.ext_words = n
        self.length = 2 + 2 * n


def ea_of(mode, reg):
    if mode == 0:
        return ("dn", reg)
    if mode == 1:
        return ("an", reg)
    if mode == 2:
        return ("ai", reg)
    if mode == 3:
        return ("pi", reg)
    if mode == 4:
        return ("pd", reg)
    if mode == 5:
        return ("di", reg)
    if mode == 6:
        return ("ix", reg)
    return {0: ("aw", 0), 1: ("al", 0), 2: ("pcdi", 0), 3: ("pcix", 0), 4: ("imm", 0)}.get(reg)


ALL = ("dn", "an", "ai", "pi", "pd", "di", "ix", "aw", "al", "pcdi", "pcix", "imm")
DATA = tuple(k for k in ALL if k != "an")
ALT = ("dn", "an", "ai", "pi", "pd", "di", "ix", "aw", "al")
DALT = tuple(k for k in ALT if k != "an")
MALT = ("ai", "pi", "pd", "di", "ix", "aw", "al")
CONTROL = ("ai", "di", "ix", "aw", "al", "pcdi", "pcix")

# Effective address calculation time (byte/word, long).
_EA_T = {"dn": (0, 0), "an": (0, 0), "ai": (4, 8), "pi": (4, 8), "pd": (6, 10), "di": (8, 12), "ix": (10, 14),
         "aw": (8, 12), "al": (12, 16), "pcdi": (8, 12), "pcix": (10, 14), "imm": (4, 8)}
_MOVE_DST = {"dn": (0, 0), "an": (0, 0), "ai": (4, 8), "pi": (4, 8), "pd": (4, 8), "di": (8, 12), "ix": (10, 14),
             "aw": (8, 12), "al": (12, 16)}
_LEA_T = {"ai": 4, "di": 8, "ix": 12, "aw": 8, "al": 12, "pcdi": 8, "pcix": 12}
_PEA_T = {"ai": 12, "di": 16, "ix": 20, "aw": 16, "al": 20, "pcdi": 16, "pcix": 20}
_JMP_T = {"ai": 8, "di": 10, "ix": 14, "aw": 10, "al": 12, "pcdi": 10, "pcix": 14}
_JSR_T = {"ai": 16, "di": 18, "ix": 22, "aw": 18, "al": 20, "pcdi": 18, "pcix": 22}
_MOVEM_RE = {"ai": 8, "pd": 8, "di": 12, "ix": 14, "aw": 12, "al": 16}
_MOVEM_ER = {"ai": 12, "pi": 12, "di": 16, "ix": 18, "aw": 16, "al": 20, "pcdi": 16, "pcix": 18}


def eat(ea, size):
    return _EA_T[ea[0]][1 if size == 4 else 0]


def decode(op):
    """The instruction an opcode word encodes, or None if the 68000 takes it as illegal (or line A / line F)."""
    g = op >> 12
    mode, reg = (op >> 3) & 7, op & 7
    ry = (op >> 9) & 7
    ss = (op >> 6) & 3
    opmode = (op >> 6) & 7
    ea = ea_of(mode, reg)

    def ok(allowed, e=None):
        e = ea if e is None else e
        return e is not None and e[0] in allowed

    D = Decoded

    if g == 0:
        if op & 0x0100 and mode == 1:  # MOVEP
            oo = (op >> 6) & 3
            size = 4 if oo & 1 else 2
            to_mem = bool(oo & 2)
            return D(op, "movep", size, data=(to_mem, ry, reg), cycles=24 if size == 4 else 16, extra=1)
        dynamic = bool(op & 0x0100)
        if dynamic or (op & 0x0F00) == 0x0800:
            name = ("btst", "bchg", "bclr", "bset")[ss]
            if not ok(DATA if dynamic and name == "btst" else
                      (tuple(k for k in DATA if k != "imm") if name == "btst" else DALT)):
                return None
            size = 4 if ea[0] == "dn" else 1
            if dynamic:
                if ea[0] == "dn":
                    cyc = {"btst": 6, "bchg": 8, "bclr": 10, "bset": 8}[name]
                else:
                    cyc = (4 if name == "btst" else 8) + eat(ea, 1)
                return D(op, name, size, src=("dn", ry), dst=ea, cycles=cyc)
            if ea[0] == "dn":
                cyc = {"btst": 10, "bchg": 12, "bclr": 14, "bset": 12}[name]
            else:
                cyc = (8 if name == "btst" else 12) + eat(ea, 1)
            return D(op, name, size, data="static", dst=ea, cycles=cyc, extra=1)
        kind = (op >> 9) & 7
        name = {0: "ori", 1: "andi", 2: "subi", 3: "addi", 5: "eori", 6: "cmpi"}.get(kind)
        if name is None or ss == 3:
            return None
        size = SIZES[ss]
        if name in ("ori", "andi", "eori") and mode == 7 and reg == 4:
            if ss == 0:
                return D(op, name + "_ccr", 1, cycles=20, extra=1)
            if ss == 1:
                return D(op, name + "_sr", 2, cycles=20, extra=1)
            return None
        if not ok(DALT):
            return None
        if ea[0] == "dn":
            if size == 4:
                cyc = 14 if name in ("cmpi", "andi") else 16
            else:
                cyc = 8
        elif name == "cmpi":
            cyc = (12 if size == 4 else 8) + eat(ea, size)
        else:
            cyc = (20 if size == 4 else 12) + eat(ea, size)
        return D(op, name, size, src=("imm", 0), dst=ea, cycles=cyc)

    if g in (1, 2, 3):
        size = {1: 1, 3: 2, 2: 4}[g]
        dst = ea_of(opmode, ry)
        if not ok(ALL) or (size == 1 and mode == 1) or dst is None:
            return None
        if dst[0] == "an":
            if size == 1:
                return None
            return D(op, "movea", size, src=ea, dst=dst, cycles=4 + eat(ea, size))
        if dst[0] not in DALT:
            return None
        return D(op, "move", size, src=ea, dst=dst, cycles=4 + eat(ea, size) + _MOVE_DST[dst[0]][1 if size == 4 else 0])

    if g == 4:
        simple = {0x4E70: ("reset", 132), 0x4E71: ("nop", 4), 0x4E73: ("rte", 20), 0x4E75: ("rts", 16),
                  0x4E76: ("trapv", 4), 0x4E77: ("rtr", 20), 0x4AFC: ("illegal", 4)}
        if op in simple:
            name, cyc = simple[op]
            if name == "illegal":
                return None
            return D(op, name, cycles=cyc)
        if op == 0x4E72:
            return D(op, "stop", cycles=4, extra=1)
        if (op & 0xFFF0) == 0x4E40:
            return D(op, "trap", data=op & 15, cycles=4)
        if (op & 0xFFF8) == 0x4E50:
            return D(op, "link", data=reg, cycles=16, extra=1)
        if (op & 0xFFF8) == 0x4E58:
            return D(op, "unlk", data=reg, cycles=12)
        if (op & 0xFFF0) == 0x4E60:
            return D(op, "move_usp", data=(bool(op & 8), reg), cycles=4)
        if (op & 0xFFC0) == 0x4E80:
            return D(op, "jsr", dst=ea, cycles=_JSR_T[ea[0]]) if ok(CONTROL) else None
        if (op & 0xFFC0) == 0x4EC0:
            return D(op, "jmp", dst=ea, cycles=_JMP_T[ea[0]]) if ok(CONTROL) else None
        if (op & 0xF1C0) == 0x41C0:
            return D(op, "lea", 4, src=ea, dst=("an", ry), cycles=_LEA_T[ea[0]]) if ok(CONTROL) else None
        if (op & 0xF1C0) == 0x4180:
            return D(op, "chk", 2, src=ea, dst=("dn", ry), cycles=10 + eat(ea, 2)) if ok(DATA) else None
        if (op & 0xFFF8) == 0x4840:
            return D(op, "swap", 4, dst=("dn", reg), cycles=4)
        if (op & 0xFFC0) == 0x4840:
            return D(op, "pea", 4, src=ea, cycles=_PEA_T[ea[0]]) if ok(CONTROL) else None
        if (op & 0xFFF8) in (0x4880, 0x48C0):
            return D(op, "ext", 4 if op & 0x40 else 2, dst=("dn", reg), cycles=4)
        if (op & 0xFB80) == 0x4880:  # MOVEM
            size = 4 if op & 0x40 else 2
            to_regs = bool(op & 0x0400)
            table = _MOVEM_ER if to_regs else _MOVEM_RE
            if ea is None or ea[0] not in table:
                return None
            d = D(op, "movem", size, dst=ea, cycles=table[ea[0]], extra=1)
            d.data = to_regs
            return d
        if (op & 0xFFC0) == 0x4800:
            return D(op, "nbcd", 1, dst=ea, cycles=6 if ea[0] == "dn" else 8 + eat(ea, 1)) if ok(DALT) else None
        if (op & 0xFFC0) == 0x40C0:
            return D(op, "move_from_sr", 2, dst=ea, cycles=6 if ea[0] == "dn" else 8 + eat(ea, 2)) if ok(DALT) else None
        if (op & 0xFFC0) == 0x44C0:
            return D(op, "move_to_ccr", 2, src=ea, cycles=12 + eat(ea, 2)) if ok(DATA) else None
        if (op & 0xFFC0) == 0x46C0:
            return D(op, "move_to_sr", 2, src=ea, cycles=12 + eat(ea, 2)) if ok(DATA) else None
        if (op & 0xFFC0) == 0x4AC0:
            return D(op, "tas", 1, dst=ea, cycles=4 if ea[0] == "dn" else 14 + eat(ea, 1)) if ok(DALT) else None
        name = {0x4000: "negx", 0x4200: "clr", 0x4400: "neg", 0x4600: "not", 0x4A00: "tst"}.get(op & 0xFF00)
        if name is None or ss == 3 or not ok(DALT):
            return None
        size = SIZES[ss]
        if name == "tst":
            cyc = 4 + eat(ea, size)
        elif ea[0] == "dn":
            cyc = 6 if size == 4 else 4
        else:
            cyc = (12 if size == 4 else 8) + eat(ea, size)
        return D(op, name, size, dst=ea, cycles=cyc)

    if g == 5:
        if ss == 3:
            cc = (op >> 8) & 15
            if mode == 1:
                return D(op, "dbcc", 2, data=(cc, reg), cycles=12, extra=1)
            if not ok(DALT):
                return None
            cyc = (6 if cc == 0 else 4) if ea[0] == "dn" else 8 + eat(ea, 1)
            return D(op, "scc", 1, dst=ea, data=cc, cycles=cyc)
        name = "subq" if op & 0x100 else "addq"
        size = SIZES[ss]
        if not ok(ALT) or (size == 1 and mode == 1):
            return None
        if ea[0] == "dn":
            cyc = 8 if size == 4 else 4
        elif ea[0] == "an":
            cyc = 8 if size == 4 or name == "subq" else 4
        else:
            cyc = (12 if size == 4 else 8) + eat(ea, size)
        return D(op, name, size, dst=ea, data=ry or 8, cycles=cyc)

    if g == 6:
        cc = (op >> 8) & 15
        d8 = op & 0xFF
        if d8 == 0xFF:  # a branch by -1 on the 68000 (an odd address): never real code
            return None
        name = "bra" if cc == 0 else "bsr" if cc == 1 else "bcc"
        cyc = 18 if name == "bsr" else 10
        return D(op, name, 2 if d8 == 0 else 1, data=cc, cycles=cyc, extra=1 if d8 == 0 else 0)

    if g == 7:
        if op & 0x100:
            return None
        return D(op, "moveq", 4, dst=("dn", ry), data=op & 0xFF, cycles=4)

    if g in (8, 9, 0xB, 0xC, 0xD):
        dn = ("dn", ry)
        if opmode in (3, 7):
            if g in (8, 0xC):
                name = {(8, 3): "divu", (8, 7): "divs", (0xC, 3): "mulu", (0xC, 7): "muls"}[(g, opmode)]
                if not ok(DATA):
                    return None
                base = {"divu": 140, "divs": 158, "mulu": 38, "muls": 38}[name]
                return D(op, name, 2, src=ea, dst=dn, cycles=base + eat(ea, 2))
            size = 4 if opmode == 7 else 2
            if not ok(ALL):
                return None
            name = {9: "suba", 0xB: "cmpa", 0xD: "adda"}[g]
            if name == "cmpa":
                cyc = 6 + eat(ea, size)
            else:
                cyc = (6 if size == 4 else 8) + eat(ea, size) + (2 if ea[0] == "imm" else 0)
            return D(op, name, size, src=ea, dst=("an", ry), cycles=cyc)
        size = SIZES[ss]
        to_ea = opmode >= 4
        if to_ea and mode in (0, 1):
            memory = mode == 1
            if g in (8, 0xC):
                if opmode == 4:
                    name = "sbcd" if g == 8 else "abcd"
                    kind = "pd" if memory else "dn"
                    return D(op, name, 1, src=(kind, reg), dst=(kind, ry), cycles=18 if memory else 6)
                if g == 0xC:  # EXG
                    if opmode == 5:
                        return D(op, "exg", 4, src=("an" if memory else "dn", ry), dst=("an" if memory else "dn", reg),
                                 cycles=6)
                    if opmode == 6 and memory:
                        return D(op, "exg", 4, src=("dn", ry), dst=("an", reg), cycles=6)
                return None
            if g in (9, 0xD):
                name = "subx" if g == 9 else "addx"
                kind = "pd" if memory else "dn"
                if memory:
                    cyc = 30 if size == 4 else 18
                else:
                    cyc = 8 if size == 4 else 4
                return D(op, name, size, src=(kind, reg), dst=(kind, ry), cycles=cyc)
            if memory:  # CMPM
                return D(op, "cmpm", size, src=("pi", reg), dst=("pi", ry), cycles=20 if size == 4 else 12)
            return D(op, "eor", size, src=dn, dst=ea, cycles=8 if size == 4 else 4)
        if g == 0xB:
            if to_ea:
                if not ok(DALT):
                    return None
                return D(op, "eor", size, src=dn, dst=ea, cycles=(12 if size == 4 else 8) + eat(ea, size))
            if not ok(ALL) or (size == 1 and mode == 1):
                return None
            return D(op, "cmp", size, src=ea, dst=dn, cycles=(6 if size == 4 else 4) + eat(ea, size))
        name = {8: "or", 9: "sub", 0xC: "and", 0xD: "add"}[g]
        if to_ea:
            if not ok(MALT):
                return None
            return D(op, name, size, src=dn, dst=ea, cycles=(12 if size == 4 else 8) + eat(ea, size))
        if not ok(DATA if name in ("or", "and") else ALL) or (size == 1 and mode == 1):
            return None
        cyc = (6 if size == 4 else 4) + eat(ea, size) + (2 if ea[0] == "imm" else 0)
        return D(op, name, size, src=ea, dst=dn, cycles=cyc)

    if g == 0xE:
        if ss == 3:
            if op & 0x0800 or not ok(MALT):
                return None
            name = ("as", "ls", "rox", "ro")[(op >> 9) & 3] + ("l" if op & 0x100 else "r")
            return D(op, name, 2, dst=ea, data="memory", cycles=8 + eat(ea, 2))
        size = SIZES[ss]
        name = ("as", "ls", "rox", "ro")[(op >> 3) & 3] + ("l" if op & 0x100 else "r")
        by_reg = bool(op & 0x20)
        count = ry if by_reg else (ry or 8)
        return D(op, name, size, dst=("dn", reg), data=("reg", count) if by_reg else ("imm", count),
                 cycles=8 if size == 4 else 6)

    return None


class Flow:
    """Control flow of one instruction: kind in {'seq','branch','jump','call','ret','stop'} plus a static target."""

    __slots__ = ("kind", "target")

    def __init__(self, kind, target=None):
        self.kind, self.target = kind, target


def s8(v):
    return v - 0x100 if v & 0x80 else v


def s16(v):
    return v - 0x10000 if v & 0x8000 else v


def static_target(ea, pc, ext):
    """The address an absolute or PC-relative operand at `pc` names (its extension words are `ext`), or None."""
    if ea[0] == "aw":
        return s16(ext[0]) & 0xFFFFFFFF
    if ea[0] == "al":
        return (ext[0] << 16) | ext[1]
    if ea[0] == "pcdi":
        return (pc + 2 + s16(ext[0])) & 0xFFFFFFFF
    return None


def flow(d, pc, ext):
    """Flow of the decoded instruction `d` at `pc` with extension words `ext` (d is None for an illegal opcode)."""
    if d is None:
        return Flow("stop")
    n = d.name
    if n in ("bra", "bsr", "bcc"):
        disp = s16(ext[0]) if d.size == 2 else s8(d.op & 0xFF)
        target = (pc + 2 + disp) & 0xFFFFFFFF
        return Flow({"bra": "jump", "bsr": "call", "bcc": "branch"}[n], target)
    if n == "dbcc":
        return Flow("branch", (pc + 2 + s16(ext[0])) & 0xFFFFFFFF)
    if n in ("jsr", "jmp"):
        target = static_target(d.dst, pc, ext)
        if n == "jmp" and target is None:
            return Flow("ret")  # computed jump: the successor is only known at run time
        return Flow("call" if n == "jsr" else "jump", target)
    if n in ("rts", "rte", "rtr"):
        return Flow("ret")
    return Flow("seq")
