"""68000 operand decoder, taken from our Gods port's recompiler. decode(mem, addr) -> Ins, where mem[addr] is the byte at
`addr` (big-endian memory). Validity and cycle counts come from m68k.py, which is checked opcode by opcode."""
import struct


class EA:
    """Operando efectivo. kind: dn an ind post pre d16 idx absw absl pcd pcx imm"""
    __slots__ = ('kind', 'reg', 'disp', 'xk', 'xn', 'xs', 'val')

    def __init__(self, kind, reg=0, disp=0, xk='d', xn=0, xs=2, val=0):
        self.kind, self.reg, self.disp, self.xk, self.xn, self.xs, self.val = kind, reg, disp, xk, xn, xs, val

    def __repr__(self):
        return 'EA(%s r=%d d=%d v=%x)' % (self.kind, self.reg, self.disp, self.val)


class Ins:
    __slots__ = ('addr', 'len', 'op', 'size', 'src', 'dst', 'cc', 'cnt', 'target', 'mask', 'raw', 'extra')

    def __init__(self, addr):
        self.addr = addr
        self.len = 2
        self.op = '?'
        self.size = None       # 1,2,4
        self.src = self.dst = None
        self.cc = None
        self.cnt = None
        self.target = None     # destino de salto/bsr/dbcc
        self.mask = None       # movem
        self.raw = 0
        self.extra = None

    def __repr__(self):
        return '%06x %s%s src=%s dst=%s%s' % (self.addr, self.op, '.%s' % {1: 'b', 2: 'w', 4: 'l'}.get(self.size, '') if self.size else '', self.src, self.dst,
                                               (' cc=%d' % self.cc) if self.cc is not None else '')


SZ = {0: 1, 1: 2, 2: 4}
CC = ['t', 'f', 'hi', 'ls', 'cc', 'cs', 'ne', 'eq', 'vc', 'vs', 'pl', 'mi', 'ge', 'lt', 'gt', 'le']


class Bad(Exception):
    pass


class _Rd:
    def __init__(self, mem, addr):
        self.mem, self.pc, self.start = mem, addr, addr

    def w(self):
        v = struct.unpack_from('>H', self.mem, self.pc)[0]
        self.pc += 2
        return v

    def sw(self):
        v = struct.unpack_from('>h', self.mem, self.pc)[0]
        self.pc += 2
        return v

    def l(self):
        v = struct.unpack_from('>I', self.mem, self.pc)[0]
        self.pc += 4
        return v


def _ea(rd, mode, reg, size):
    """Decodifica un campo de modo/registro; lee las palabras de extension."""
    if mode == 0: return EA('dn', reg)
    if mode == 1: return EA('an', reg)
    if mode == 2: return EA('ind', reg)
    if mode == 3: return EA('post', reg)
    if mode == 4: return EA('pre', reg)
    if mode == 5: return EA('d16', reg, disp=rd.sw())
    if mode == 6:
        ext = rd.w()
        if ext & 0x100: raise Bad('indice 020')
        d8 = ext & 0xFF
        if d8 & 0x80: d8 -= 256
        return EA('idx', reg, disp=d8, xk='a' if ext & 0x8000 else 'd', xn=(ext >> 12) & 7, xs=4 if ext & 0x800 else 2)
    if mode == 7:
        if reg == 0: return EA('absw', val=rd.sw() & 0xFFFFFFFF)
        if reg == 1: return EA('absl', val=rd.l())
        if reg == 2:
            base = rd.pc
            return EA('pcd', val=(base + rd.sw()) & 0xFFFFFF)
        if reg == 3:
            base = rd.pc
            ext = rd.w()
            if ext & 0x100: raise Bad('indice 020')
            d8 = ext & 0xFF
            if d8 & 0x80: d8 -= 256
            return EA('pcx', val=(base + d8) & 0xFFFFFF, xk='a' if ext & 0x8000 else 'd', xn=(ext >> 12) & 7, xs=4 if ext & 0x800 else 2)
        if reg == 4:
            if size == 4: return EA('imm', val=rd.l())
            v = rd.w()
            return EA('imm', val=(v & 0xFF) if size == 1 else v)
    raise Bad('modo %d/%d' % (mode, reg))


def decode(mem, addr):
    rd = _Rd(mem, addr)
    op = rd.w()
    i = Ins(addr)
    i.raw = op
    g = op >> 12
    r9 = (op >> 9) & 7           # campo de registro (bits 11-9)
    mode, reg = (op >> 3) & 7, op & 7
    size = SZ.get((op >> 6) & 3)

    if g == 0:
        if op & 0x138 == 0x108:                                   # MOVEP
            i.op = 'movep'
            opm = (op >> 6) & 7
            i.size = 4 if opm & 1 else 2
            d = rd.sw()
            if opm < 6:                                           # memoria -> registro
                i.src, i.dst = EA('d16', reg, disp=d), EA('dn', r9)
            else:
                i.src, i.dst = EA('dn', r9), EA('d16', reg, disp=d)
        elif op & 0x100:                                          # BTST/BCHG/BCLR/BSET con registro
            i.op = ['btst', 'bchg', 'bclr', 'bset'][(op >> 6) & 3]
            i.src = EA('dn', r9)
            i.dst = _ea(rd, mode, reg, 1)
            i.size = 4 if i.dst.kind == 'dn' else 1
        elif op & 0xF00 == 0x800:                                 # con inmediato
            i.op = ['btst', 'bchg', 'bclr', 'bset'][(op >> 6) & 3]
            bit = rd.w() & 0xFF
            i.src = EA('imm', val=bit)
            i.dst = _ea(rd, mode, reg, 1)
            i.size = 4 if i.dst.kind == 'dn' else 1
        else:
            base = {0x000: 'ori', 0x200: 'andi', 0x400: 'subi', 0x600: 'addi', 0xA00: 'eori', 0xC00: 'cmpi'}.get(op & 0xF00)
            if base is None: raise Bad('grupo 0')
            if op & 0xFF == 0x3C and base in ('ori', 'andi', 'eori'):
                i.op, i.size = base + '_ccr', 1
                i.src = EA('imm', val=rd.w() & 0xFF)
            elif op & 0xFF == 0x7C and base in ('ori', 'andi', 'eori'):
                i.op, i.size = base + '_sr', 2
                i.src = EA('imm', val=rd.w())
            else:
                if size is None: raise Bad('tam')
                i.op, i.size = base, size
                i.src = _ea(rd, 7, 4, size)
                i.dst = _ea(rd, mode, reg, size)
    elif g in (1, 2, 3):
        sz = {1: 1, 3: 2, 2: 4}[g]
        dmode, dreg = (op >> 6) & 7, r9
        i.size = sz
        i.src = _ea(rd, mode, reg, sz)
        i.dst = _ea(rd, dmode, dreg, sz)
        if dmode == 1:
            if sz == 1: raise Bad('movea.b')
            i.op = 'movea'
        else:
            i.op = 'move'
    elif g == 4:
        if op & 0x1C0 == 0x1C0 and op & 0x1000 == 0 and (op & 0x0E00) != 0x0E00 or op & 0xF1C0 == 0x41C0:
            if op & 0xF1C0 == 0x41C0:                              # LEA
                i.op, i.size = 'lea', 4
                i.src = _ea(rd, mode, reg, 4)
                i.dst = EA('an', r9)
        if i.op == '?':
            if op & 0xF1C0 == 0x4180:                             # CHK
                i.op, i.size = 'chk', 2
                i.src = _ea(rd, mode, reg, 2)
                i.dst = EA('dn', r9)
            elif op & 0xFFC0 == 0x40C0:
                i.op, i.size = 'move_from_sr', 2; i.dst = _ea(rd, mode, reg, 2)
            elif op & 0xFFC0 == 0x44C0:
                i.op, i.size = 'move_to_ccr', 2; i.src = _ea(rd, mode, reg, 2)
            elif op & 0xFFC0 == 0x46C0:
                i.op, i.size = 'move_to_sr', 2; i.src = _ea(rd, mode, reg, 2)
            elif op & 0xFF00 == 0x4000 and size is not None:
                i.op, i.size = 'negx', size; i.dst = _ea(rd, mode, reg, size)
            elif op & 0xFF00 == 0x4200 and size is not None:
                i.op, i.size = 'clr', size; i.dst = _ea(rd, mode, reg, size)
            elif op & 0xFF00 == 0x4400 and size is not None:
                i.op, i.size = 'neg', size; i.dst = _ea(rd, mode, reg, size)
            elif op & 0xFF00 == 0x4600 and size is not None:
                i.op, i.size = 'not', size; i.dst = _ea(rd, mode, reg, size)
            elif op & 0xFFC0 == 0x4800:
                i.op, i.size = 'nbcd', 1; i.dst = _ea(rd, mode, reg, 1)
            elif op & 0xFFF8 == 0x4840:
                i.op, i.size = 'swap', 2; i.dst = EA('dn', reg)
            elif op & 0xFFC0 == 0x4840:
                i.op, i.size = 'pea', 4; i.src = _ea(rd, mode, reg, 4)
            elif op & 0xFFF8 == 0x4880:
                i.op, i.size = 'ext', 2; i.dst = EA('dn', reg)
            elif op & 0xFFF8 == 0x48C0:
                i.op, i.size = 'ext', 4; i.dst = EA('dn', reg)
            elif op & 0xFB80 == 0x4880:                           # MOVEM
                i.op = 'movem_to_mem' if not op & 0x400 else 'movem_to_reg'
                i.size = 4 if op & 0x40 else 2
                i.mask = rd.w()
                ea = _ea(rd, mode, reg, i.size)
                if i.op == 'movem_to_mem': i.dst = ea
                else: i.src = ea
            elif op & 0xFFC0 == 0x4AC0:
                i.op, i.size = 'tas', 1; i.dst = _ea(rd, mode, reg, 1)
            elif op == 0x4AFC:
                i.op = 'illegal'
            elif op & 0xFF00 == 0x4A00 and size is not None:
                i.op, i.size = 'tst', size; i.dst = _ea(rd, mode, reg, size)
            elif op & 0xFFF0 == 0x4E40:
                i.op, i.cnt = 'trap', op & 15
            elif op & 0xFFF8 == 0x4E50:
                i.op, i.size = 'link', 2; i.dst = EA('an', reg); i.cnt = rd.sw()
            elif op & 0xFFF8 == 0x4E58:
                i.op = 'unlk'; i.dst = EA('an', reg)
            elif op & 0xFFF8 == 0x4E60:
                i.op = 'move_to_usp'; i.src = EA('an', reg)
            elif op & 0xFFF8 == 0x4E68:
                i.op = 'move_from_usp'; i.dst = EA('an', reg)
            elif op == 0x4E70: i.op = 'reset'
            elif op == 0x4E71: i.op = 'nop'
            elif op == 0x4E72: i.op = 'stop'; i.cnt = rd.w()
            elif op == 0x4E73: i.op = 'rte'
            elif op == 0x4E75: i.op = 'rts'
            elif op == 0x4E76: i.op = 'trapv'
            elif op == 0x4E77: i.op = 'rtr'
            elif op & 0xFFC0 == 0x4E80:
                i.op = 'jsr'; i.src = _ea(rd, mode, reg, 4)
            elif op & 0xFFC0 == 0x4EC0:
                i.op = 'jmp'; i.src = _ea(rd, mode, reg, 4)
            else:
                raise Bad('grupo 4')
    elif g == 5:
        if (op >> 6) & 3 == 3:
            cc = (op >> 8) & 15
            if mode == 1:
                i.op, i.cc, i.size = 'dbcc', cc, 2
                i.dst = EA('dn', reg)
                base = rd.pc
                i.target = (base + rd.sw()) & 0xFFFFFF
            else:
                i.op, i.cc, i.size = 'scc', cc, 1
                i.dst = _ea(rd, mode, reg, 1)
        else:
            if size is None: raise Bad('tam')
            q = r9 or 8
            i.op = 'subq' if op & 0x100 else 'addq'
            i.size = size
            i.src = EA('imm', val=q)
            i.dst = _ea(rd, mode, reg, size)
    elif g == 6:
        cc = (op >> 8) & 15
        d = op & 0xFF
        base = rd.pc
        if d == 0: d = rd.sw()
        elif d == 0xFF: raise Bad('bcc.l 020')
        elif d >= 0x80: d -= 256
        i.target = (base + d) & 0xFFFFFF
        i.op = 'bra' if cc == 0 else 'bsr' if cc == 1 else 'bcc'
        i.cc = cc
    elif g == 7:
        if op & 0x100: raise Bad('moveq')
        i.op, i.size = 'moveq', 4
        v = op & 0xFF
        i.src = EA('imm', val=(v - 256 if v >= 128 else v) & 0xFFFFFFFF)
        i.dst = EA('dn', r9)
    elif g in (8, 0xC):
        base_or = g == 8
        if (op >> 6) & 7 == 3:
            i.op, i.size = ('divu' if base_or else 'mulu'), 2
            i.src = _ea(rd, mode, reg, 2); i.dst = EA('dn', r9)
        elif (op >> 6) & 7 == 7:
            i.op, i.size = ('divs' if base_or else 'muls'), 2
            i.src = _ea(rd, mode, reg, 2); i.dst = EA('dn', r9)
        elif op & 0x1F0 == 0x100:                                  # SBCD / ABCD
            i.op, i.size = ('sbcd' if base_or else 'abcd'), 1
            if op & 8: i.src, i.dst = EA('pre', reg), EA('pre', r9)
            else: i.src, i.dst = EA('dn', reg), EA('dn', r9)
        elif not base_or and op & 0x1F8 in (0x140, 0x148, 0x188):  # EXG
            i.op, i.size = 'exg', 4
            if op & 0x1F8 == 0x140: i.src, i.dst = EA('dn', r9), EA('dn', reg)
            elif op & 0x1F8 == 0x148: i.src, i.dst = EA('an', r9), EA('an', reg)
            else: i.src, i.dst = EA('dn', r9), EA('an', reg)
        else:
            if size is None: raise Bad('tam')
            i.op = 'or' if base_or else 'and'
            i.size = size
            if op & 0x100:
                i.src = EA('dn', r9); i.dst = _ea(rd, mode, reg, size)
            else:
                i.src = _ea(rd, mode, reg, size); i.dst = EA('dn', r9)
    elif g in (9, 0xD):
        nm = 'sub' if g == 9 else 'add'
        if (op >> 6) & 3 == 3:
            i.op = nm + 'a'
            i.size = 4 if op & 0x100 else 2
            i.src = _ea(rd, mode, reg, i.size); i.dst = EA('an', r9)
        elif op & 0x130 == 0x100:                                  # ADDX/SUBX
            i.op, i.size = nm + 'x', size
            if op & 8: i.src, i.dst = EA('pre', reg), EA('pre', r9)
            else: i.src, i.dst = EA('dn', reg), EA('dn', r9)
        else:
            if size is None: raise Bad('tam')
            i.op, i.size = nm, size
            if op & 0x100:
                i.src = EA('dn', r9); i.dst = _ea(rd, mode, reg, size)
            else:
                i.src = _ea(rd, mode, reg, size); i.dst = EA('dn', r9)
    elif g == 0xB:
        if (op >> 6) & 3 == 3:
            i.op = 'cmpa'
            i.size = 4 if op & 0x100 else 2
            i.src = _ea(rd, mode, reg, i.size); i.dst = EA('an', r9)
        elif op & 0x100:
            if op & 0x38 == 8:
                i.op, i.size = 'cmpm', size
                i.src, i.dst = EA('post', reg), EA('post', r9)
            else:
                i.op, i.size = 'eor', size
                i.src = EA('dn', r9); i.dst = _ea(rd, mode, reg, size)
        else:
            i.op, i.size = 'cmp', size
            i.src = _ea(rd, mode, reg, size); i.dst = EA('dn', r9)
    elif g == 0xE:
        kinds = ['as', 'ls', 'rox', 'ro']
        if (op >> 6) & 3 == 3:                                     # desplazamiento de memoria (palabra, 1 bit)
            if op & 0x800: raise Bad('020')
            i.op = kinds[(op >> 9) & 3] + ('l' if op & 0x100 else 'r')
            i.size = 2
            i.dst = _ea(rd, mode, reg, 2)
            i.cnt = 1
        else:
            i.op = kinds[(op >> 3) & 3] + ('l' if op & 0x100 else 'r')
            i.size = size
            i.dst = EA('dn', reg)
            if op & 0x20: i.src = EA('dn', r9)                     # cuenta en registro
            else: i.cnt = r9 or 8
    else:
        i.op = 'linef' if g == 0xF else 'linea'

    if i.op == '?':
        raise Bad('op %04x' % op)
    i.len = rd.pc - rd.start
    return i
