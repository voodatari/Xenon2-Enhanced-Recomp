# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 the xenon2-recomp authors
"""C++ for one 68000 instruction, adapted from the emitter of our Gods port.

emit(ins, at, pc_next, base_cycles) -> list of lines. The lines run with the registers d0..d7 / a0..a7 (module.cpp
defines them over the CPU state), `ph` (the top byte of the 32-bit PC), the program counter already past the
instruction and `M` the CPU; they use the operations of src/cpu/m68k_ops.h and charge only the variable part of the
instruction's time (the caller charges base_cycles afterwards). Every flag is computed: an interrupt can be taken
between any two instructions.
"""
from m68kdec import EA

MASK = {1: 0xFF, 2: 0xFFFF, 4: 0xFFFFFFFF}
SIGN = {1: 0x80, 2: 0x8000, 4: 0x80000000}
RD = {1: 'rd8', 2: 'rd16', 4: 'rd32'}
WR = {1: 'wr8', 2: 'wr16', 4: 'wr32'}


def hx(v):
    return '0x%Xu' % (v & 0xFFFFFFFF)


class Em:
    def __init__(self):
        self.out = []
        self.n = 0

    def tmp(self):
        self.n += 1
        return 't%d' % self.n

    def line(self, text):
        self.out.append(text)

    def let(self, expr):
        t = self.tmp()
        self.line('const uint32_t %s = %s;' % (t, expr))
        return t

    # ------------------------------------------------------------ operands
    def step(self, ea, size):
        return 2 if (ea.reg == 7 and size == 1) else size

    def index(self, ea):
        r = ('a%d' if ea.xk == 'a' else 'd%d') % ea.xn
        return 'uint32_t(int32_t(int16_t(%s)))' % r if ea.xs == 2 else r

    def addr(self, ea, size):
        """The effective address as an expression (side effects are emitted first)."""
        k = ea.kind
        if k == 'ind':
            return 'a%d' % ea.reg
        if k == 'post':
            t = self.let('a%d' % ea.reg)
            self.line('a%d += %d;' % (ea.reg, self.step(ea, size)))
            return t
        if k == 'pre':
            self.line('a%d -= %d;' % (ea.reg, self.step(ea, size)))
            return 'a%d' % ea.reg
        if k == 'd16':
            return '(a%d + %s)' % (ea.reg, hx(ea.disp))
        if k == 'idx':
            return '(a%d + %s + %s)' % (ea.reg, hx(ea.disp), self.index(ea))
        if k in ('absw', 'absl'):
            return hx(ea.val)
        if k == 'pcd':
            return '(ph + %s)' % hx(ea.val)
        if k == 'pcx':
            return '(ph + %s + %s)' % (hx(ea.val), self.index(ea))
        raise ValueError(k)

    def value(self, ea, size):
        """The operand's value as an expression of the operand's width (not yet in a temporary)."""
        k = ea.kind
        if k == 'imm':
            return hx(ea.val & MASK[size])
        if k in ('dn', 'an'):
            r = ('d%d' if k == 'dn' else 'a%d') % ea.reg
            return r if size == 4 else '(%s & 0x%Xu)' % (r, MASK[size])
        return '%s(%s)' % (RD[size], self.addr(ea, size))

    def read(self, ea, size):
        return self.let(self.value(ea, size))

    def target(self, ea, size):
        """A read-modify-write destination: (address or None for a register, value)."""
        if ea.kind == 'dn':
            return None, self.read(ea, size)
        a = self.let(self.addr(ea, size))
        return a, self.let('%s(%s)' % (RD[size], a))

    def store(self, ea, size, val, addr=None):
        k = ea.kind
        if k == 'dn':
            if size == 4:
                self.line('d%d = %s;' % (ea.reg, val))
            else:
                self.line('d%d = (d%d & 0x%Xu) | (%s & 0x%Xu);' % (ea.reg, ea.reg, ~MASK[size] & 0xFFFFFFFF, val, MASK[size]))
        elif k == 'an':
            self.line('a%d = %s;' % (ea.reg, val))
        else:
            self.line('%s(%s, %s);' % (WR[size], addr if addr is not None else self.addr(ea, size), val))

    def sx(self, val, size):
        if size == 4:
            return val
        return 'uint32_t(int32_t(int%d_t(%s)))' % (8 * size, val)


ARITH = {'add': '+', 'addi': '+', 'addq': '+', 'sub': '-', 'subi': '-', 'subq': '-', 'cmp': '-', 'cmpi': '-',
         'and': '&', 'andi': '&', 'or': '|', 'ori': '|', 'eor': '^', 'eori': '^'}
SHIFTS = {'asr': 'kAsr', 'asl': 'kAsl', 'lsr': 'kLsr', 'lsl': 'kLsl', 'roxr': 'kRoxr', 'roxl': 'kRoxl', 'ror': 'kRor',
          'rol': 'kRol'}
PRIVILEGED = ('move_to_sr', 'andi_sr', 'ori_sr', 'eori_sr', 'move_to_usp', 'move_from_usp', 'rte', 'stop', 'reset')


def emit(i, at, nxt, base):
    """Lines for the decoded instruction `i` at `at`; `nxt` is the address after it, `base` its fixed time."""
    e = Em()
    op, sz = i.op, i.size
    out = e.line

    if op == 'move':
        v = e.read(i.src, sz)
        if i.dst.kind == 'pre' and sz == 4:
            out('wr32_down(%s, %s);' % (e.addr(i.dst, 4), v))
        else:
            e.store(i.dst, sz, v)
        out('flags_logic(%s, %s, %s);' % (v, hx(MASK[sz]), hx(SIGN[sz])))
    elif op == 'movea':
        v = e.read(i.src, sz)
        out('a%d = %s;' % (i.dst.reg, e.sx(v, sz)))
    elif op == 'moveq':
        out('d%d = %s;' % (i.dst.reg, hx(i.src.val)))
        out('flags_logic(d%d, 0xFFFFFFFFu, 0x80000000u);' % i.dst.reg)
    elif op == 'lea':
        out('a%d = %s;' % (i.dst.reg, e.addr(i.src, 4)))
    elif op == 'pea':
        v = e.let(e.addr(i.src, 4))
        out('push32(%s);' % v)
    elif op == 'clr':
        e.store(i.dst, sz, '0u')
        out('M.n = 0; M.z = 1; M.v = 0; M.c = 0;')
    elif op == 'tst':
        v = e.read(i.dst, sz)
        out('flags_logic(%s, %s, %s);' % (v, hx(MASK[sz]), hx(SIGN[sz])))
    elif op in ('addq', 'subq') and i.dst.kind == 'an':  # the whole register, no flags
        out('a%d %s= %s;' % (i.dst.reg, ARITH[op], hx(i.src.val)))
    elif op in ARITH:
        s = e.read(i.src, sz)
        if op in ('cmp', 'cmpi'):
            d = e.read(i.dst, sz)
            a = None
        else:
            a, d = e.target(i.dst, sz)
        r = e.let('(%s %s %s) & %s' % (d, ARITH[op], s, hx(MASK[sz])))
        if op not in ('cmp', 'cmpi'):
            e.store(i.dst, sz, r, a)
        if ARITH[op] == '+':
            out('flags_add(%s, %s, %s, %s);' % (s, d, r, hx(SIGN[sz])))
            out('M.z = %s == 0;' % r)
        elif ARITH[op] == '-':
            out('flags_sub(%s, %s, %s, %s, %s);' % (s, d, r, hx(SIGN[sz]), 'false' if op.startswith('cmp') else 'true'))
            out('M.z = %s == 0;' % r)
        else:
            out('flags_logic(%s, %s, %s);' % (r, hx(MASK[sz]), hx(SIGN[sz])))
    elif op in ('adda', 'suba'):
        s = e.read(i.src, sz)
        out('a%d %s= %s;' % (i.dst.reg, '+' if op == 'adda' else '-', e.sx(s, sz)))
    elif op == 'cmpa':
        s = e.let(e.sx(e.read(i.src, sz), sz))
        d = e.let('a%d' % i.dst.reg)
        r = e.let('%s - %s' % (d, s))
        out('flags_sub(%s, %s, %s, 0x80000000u, false);' % (s, d, r))
        out('M.z = %s == 0;' % r)
    elif op == 'cmpm':
        s = e.read(i.src, sz)
        d = e.read(i.dst, sz)
        r = e.let('(%s - %s) & %s' % (d, s, hx(MASK[sz])))
        out('flags_sub(%s, %s, %s, %s, false);' % (s, d, r, hx(SIGN[sz])))
        out('M.z = %s == 0;' % r)
    elif op in ('neg', 'negx', 'not'):
        a, s = e.target(i.dst, sz)
        if op == 'not':
            r = e.let('~%s & %s' % (s, hx(MASK[sz])))
            e.store(i.dst, sz, r, a)
            out('flags_logic(%s, %s, %s);' % (r, hx(MASK[sz]), hx(SIGN[sz])))
        else:
            r = e.let('(0u - %s%s) & %s' % (s, ' - M.x' if op == 'negx' else '', hx(MASK[sz])))
            e.store(i.dst, sz, r, a)
            out('flags_sub(%s, 0u, %s, %s, true);' % (s, r, hx(SIGN[sz])))
            out('M.z = %s == 0;' % r if op == 'neg' else 'if (%s) M.z = 0;' % r)
    elif op in ('addx', 'subx'):
        s = e.read(i.src, sz)
        a, d = e.target(i.dst, sz)
        sym = '+' if op == 'addx' else '-'
        r = e.let('(%s %s %s %s M.x) & %s' % (d, sym, s, sym, hx(MASK[sz])))
        e.store(i.dst, sz, r, a)
        if op == 'addx':
            out('flags_add(%s, %s, %s, %s);' % (s, d, r, hx(SIGN[sz])))
        else:
            out('flags_sub(%s, %s, %s, %s, true);' % (s, d, r, hx(SIGN[sz])))
        out('if (%s) M.z = 0;' % r)
    elif op in ('abcd', 'sbcd'):
        s = e.read(i.src, 1)
        a, d = e.target(i.dst, 1)
        r = e.let('%s(%s, %s)' % (op, s, d))
        e.store(i.dst, 1, r, a)
    elif op == 'nbcd':
        a, d = e.target(i.dst, 1)
        out('bool write;')
        r = e.let('nbcd(%s, write)' % d)
        out('if (write) {')
        e.store(i.dst, 1, r, a)
        out('}')
    elif op == 'tas':
        a, d = e.target(i.dst, 1)
        out('M.n = (%s & 0x80u) != 0; M.z = %s == 0; M.v = 0; M.c = 0;' % (d, d))
        e.store(i.dst, 1, '(%s | 0x80u)' % d, a)
    elif op in ('btst', 'bchg', 'bclr', 'bset'):
        bits = 32 if i.dst.kind == 'dn' else 8
        bit = e.let('(%s) & %du' % (e.value(i.src, 1 if i.src.kind == 'imm' else 4), bits - 1))
        size = 4 if i.dst.kind == 'dn' else 1
        if op == 'btst':
            d = e.read(i.dst, size)
            out('M.z = !((%s >> %s) & 1u);' % (d, bit))
        else:
            a, d = e.target(i.dst, size)
            out('M.z = !((%s >> %s) & 1u);' % (d, bit))
            new = {'bchg': '%s ^ (1u << %s)', 'bclr': '%s & ~(1u << %s)', 'bset': '%s | (1u << %s)'}[op] % (d, bit)
            e.store(i.dst, size, new, a)
    elif op == 'swap':
        out('d%d = (d%d << 16) | (d%d >> 16);' % (i.dst.reg, i.dst.reg, i.dst.reg))
        out('flags_logic(d%d, 0xFFFFFFFFu, 0x80000000u);' % i.dst.reg)
    elif op == 'ext':
        r = i.dst.reg
        if sz == 2:
            out('d%d = (d%d & 0xFFFF0000u) | (uint32_t(int32_t(int8_t(d%d))) & 0xFFFFu);' % (r, r, r))
            out('flags_logic(d%d, 0xFFFFu, 0x8000u);' % r)
        else:
            out('d%d = uint32_t(int32_t(int16_t(d%d)));' % (r, r))
            out('flags_logic(d%d, 0xFFFFFFFFu, 0x80000000u);' % r)
    elif op == 'exg':
        sn = ('d%d' if i.src.kind == 'dn' else 'a%d') % i.src.reg
        dn = ('d%d' if i.dst.kind == 'dn' else 'a%d') % i.dst.reg
        t = e.let(sn)
        out('%s = %s; %s = %s;' % (sn, dn, dn, t))
    elif op in ('mulu', 'muls'):
        s = e.read(i.src, 2)
        out('%s(d%d, %s);' % (op, i.dst.reg, s))
    elif op in ('divu', 'divs'):
        s = e.read(i.src, 2)
        out('%s(d%d, %s, ph + %s, %d);' % (op, i.dst.reg, s, hx(nxt), base))
    elif op == 'chk':
        s = e.read(i.src, 2)
        out('chk(d%d, %s, ph + %s, %d);' % (i.dst.reg, s, hx(nxt), base))
    elif op[:-1] in ('as', 'ls', 'rox', 'ro'):
        kind = SHIFTS[op]
        if i.dst.kind == 'dn':
            if i.src is not None:
                n = e.let('d%d & 63u' % i.src.reg)
            else:
                n = '%du' % i.cnt
            out('M.cycles -= int(2u * %s);' % n)
            d = e.read(i.dst, sz)
            r = e.let('shift(%s, %s, %s, %d)' % (kind, d, n, 8 * sz))
            e.store(i.dst, sz, r)
        else:  # memory: one place, a word
            a, d = e.target(i.dst, 2)
            r = e.let('shift(%s, %s, 1u, 16)' % (kind, d))
            e.store(i.dst, 2, r, a)
    elif op == 'scc':
        if i.dst.kind == 'dn':
            if i.cc > 1:
                out('if (cond(%d)) M.cycles -= 2;' % i.cc)
            e.store(i.dst, 1, 'cond(%d) ? 0xFFu : 0u' % i.cc)
        else:
            a = e.let(e.addr(i.dst, 1))
            out('wr8(%s, cond(%d) ? 0xFFu : 0u);' % (a, i.cc))
    elif op in ('movem_to_mem', 'movem_to_reg'):
        emit_movem(i, e)
    elif op == 'link':
        out('push32(a%d); a%d = a7; a7 += %s;' % (i.dst.reg, i.dst.reg, hx(i.cnt)) if i.dst.reg != 7 else
            'a7 -= 4; wr32(a7, a7); a7 += %s;' % hx(i.cnt))
    elif op == 'unlk':
        out('a7 = a%d;' % i.dst.reg)
        v = e.let('pop32()')
        out('a%d = %s;' % (i.dst.reg, v))
    elif op == 'nop':
        pass
    elif op == 'movep':
        emit_movep(i, e)
    elif op == 'move_from_sr':
        e.store(i.dst, 2, 'get_sr()')
    elif op == 'move_to_ccr':
        v = e.read(i.src, 2)
        out('set_ccr(%s);' % v)
    elif op in ('andi_ccr', 'ori_ccr', 'eori_ccr'):
        out('set_ccr(get_ccr() %s %s);' % ({'andi_ccr': '&', 'ori_ccr': '|', 'eori_ccr': '^'}[op], hx(i.src.val)))
    elif op in ('bra', 'bcc'):
        target = 'ph + %s' % hx(i.target)
        if op == 'bra':
            out('M.pc = %s;' % target)
            if i.target == at:
                out('M.cycles %%= %d;' % base)  # "bra *": the rest of the slice goes by
        else:
            out('if (cond(%d)) M.pc = %s; else M.cycles -= %d;' % (i.cc, target, -2 if i.len == 2 else 2))
    elif op == 'bsr':
        out('push32(ph + %s);' % hx(nxt))
        out('M.pc = ph + %s;' % hx(i.target))
    elif op == 'dbcc':
        r = i.dst.reg
        if i.cc != 1:  # a true condition ends the loop (1 is "false": DBF never tests)
            out('if (!cond(%d)) {' % i.cc)
        out('const uint32_t n = (d%d - 1u) & 0xFFFFu;' % r)
        out('d%d = (d%d & 0xFFFF0000u) | n;' % (r, r))
        out('if (n != 0xFFFFu) { M.pc = ph + %s; M.cycles += 2; } else M.cycles -= 2;' % hx(i.target))
        if i.cc != 1:
            out('}')
    elif op in ('jmp', 'jsr'):
        ea = i.src
        if ea.kind in ('absl', 'absw'):
            t = e.let(hx(ea.val))
        else:
            t = e.let(e.addr(ea, 4))
        if op == 'jsr':
            out('push32(ph + %s);' % hx(nxt))
        out('M.pc = %s;' % t)
        if op == 'jmp':
            out('if (M.pc == ph + %s) M.cycles %%= %d;' % (hx(at), base))
    elif op == 'rts':
        out('M.pc = pop32();')
    elif op == 'rtr':
        v = e.let('pop16()')
        out('set_ccr(%s);' % v)
        out('M.pc = pop32();')
    elif op == 'trap':
        out('trap(kVecTrap + %d, ph + %s, %d);' % (i.cnt, hx(nxt), base))
    elif op == 'trapv':
        out('if (M.v) trap(kVecTrapV, ph + %s, %d);' % (hx(nxt), base))
    elif op in PRIVILEGED:
        out('if (!M.s) trap(kVecPrivilege, M.ppc, %d);' % base)
        out('else {')
        if op == 'move_to_sr':
            v = e.read(i.src, 2)
            out('set_sr(%s);' % v)
        elif op in ('andi_sr', 'ori_sr', 'eori_sr'):
            out('set_sr(get_sr() %s %s);' % ({'andi_sr': '&', 'ori_sr': '|', 'eori_sr': '^'}[op], hx(i.src.val)))
        elif op == 'move_to_usp':
            out('M.other_sp = a%d;' % i.src.reg)
        elif op == 'move_from_usp':
            out('a%d = M.other_sp;' % i.dst.reg)
        elif op == 'rte':
            v = e.let('pop16()')
            out('M.pc = pop32();')
            out('set_sr(%s);' % v)
        elif op == 'stop':
            out('M.stopped = 1;')
            out('set_sr(%s);' % hx(i.cnt))
            out('M.cycles = M.cycles >= %d ? %d : M.cycles %% %d;' % (base, base, base))
        out('}')
    else:
        raise NotImplementedError(op)
    return e.out


def emit_movem(i, e):
    out, sz, mask = e.line, i.size, i.mask
    regs = [b for b in range(16) if mask & (1 << b)]
    name = lambda b: ('d%d' % b) if b < 8 else ('a%d' % (b - 8))
    step = 8 if sz == 4 else 4
    if i.op == 'movem_to_mem':
        ea = i.dst
        if ea.kind == 'pre':  # bit 0 is a7; the register's old value is stored even if it is the pointer
            out('uint32_t ad = a%d;' % ea.reg)
            for b in regs:
                out('ad -= %d;' % sz)
                out('%s(ad, %s);' % ('wr32_down' if sz == 4 else 'wr16', name(15 - b)))
            out('a%d = ad;' % ea.reg)
        else:
            out('uint32_t ad = %s;' % e.addr(ea, sz))
            for b in regs:
                out('%s(ad, %s); ad += %d;' % (WR[sz], name(b), sz))
    else:
        ea = i.src
        out('uint32_t ad = %s;' % ('a%d' % ea.reg if ea.kind == 'post' else e.addr(ea, sz)))
        for b in regs:
            v = 'rd32(ad)' if sz == 4 else 'uint32_t(int32_t(int16_t(rd16(ad))))'
            out('%s = %s; ad += %d;' % (name(b), v, sz))
        if ea.kind == 'post':
            out('a%d = ad;' % ea.reg)
    out('M.cycles -= %d;' % (step * len(regs)))


def emit_movep(i, e):
    out, sz = e.line, i.size
    count = 4 if sz == 4 else 2
    if i.src.kind == 'd16':  # memory to register
        out('const uint32_t ad = a%d + %s;' % (i.src.reg, hx(i.src.disp)))
        out('uint32_t v = 0;')
        for k in range(count):
            out('v = (v << 8) | rd8(ad + %d);' % (2 * k))
        e.store(EA('dn', i.dst.reg), sz, 'v')
    else:
        out('const uint32_t ad = a%d + %s;' % (i.dst.reg, hx(i.dst.disp)))
        for k in range(count):
            out('wr8(ad + %d, d%d >> %d);' % (2 * k, i.src.reg, 8 * (count - 1 - k)))
