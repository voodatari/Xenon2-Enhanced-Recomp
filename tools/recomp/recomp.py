#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 the xenon2-recomp authors
"""Xenon 2 static recompiler: translates the player's game image (and its level modules) to C++. No 68000 interpreter
exists in the port, so everything that can run has to be translated here. As in our Gods port, code is found by:

  - entry addresses recorded from the replays (tools/recomp/seeds) and the fixed ones (start, interrupt vectors);
  - following every branch and call from them;
  - a sweep: each position that follows the end of a routine and reads as a routine;
  - pointers to routines anywhere in the images (handler tables, object definitions).

Each instruction address is translated once per module. Output (in --out): x2r_<module>_<n>.cpp, x2r_tables.cpp,
sources.cmake and manifest.json.

usage: python3 -I tools/recomp/recomp.py --assets DIR --out DIR [--build disk|cdtv] [--seeds FILE] [--export-seeds FILE]

--build cdtv translates the CDTV release instead (docs/re-notes/cdtv-recomp.md): the pre-linked X2 in game_0400.bin
with its seven overlays (relocated the way X2's own relocator does) as modules; names get the x2rc_ prefix.

A seeds file has one "module hexpc" line per entry; module "*" means every module that holds the address.
"""
import argparse
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import emit          # noqa: E402
import m68k          # noqa: E402
import m68kdec       # noqa: E402

GAME_BASE = 0x400
MODULE_BASE = 0x54E00
CHIP_END = 0x80000  # end of the disk builds' level-module slot (the 512 KB chip RAM top)
MODULES = ["game", "level1", "level2", "level3", "level4", "level5", "level6", "intro"]
# The retail intro (intro.bin, written by the importer from disk 1): a program of its own that runs before the game, at the
# same addresses (the module checks the bytes in memory, so both live side by side). Its start, its interrupt handlers, the
# music player's entry table and the continuation behind the removed protection check.
INTRO_ENTRY_POINTS = [0x400, 0xB98, 0xC4C, 0xB010, 0xB01E, 0xB02C, 0xB03A, 0x1254]
# The CDTV release (docs/re-notes/cdtv-c0.md, cdtv-importer.md): X2 is linked at $400 by the importer (game_0400.bin); its
# overlays are read into one 180,000-byte area at hunk+$4A26 (= $4E26) and relocated by X2 itself (add hunk base + 6, i.e. $406,
# to every longword listed in the file's GEMDOS-style relocation table); the engine API table (56 longs) is at hunk $A12.
CDTV_BASE = 0x400
CDTV_OVERLAY_BASE = 0x4E26
CDTV_OVERLAY_SIZE = 180000
CDTV_RELOC_ADD = 0x406
CDTV_OVERLAYS = ["LEVEL1", "LEVEL2", "LEVEL3", "LEVEL4", "LEVEL5", "INTRO", "PICCODE"]
CDTV_MODULES = ["game"] + [n.lower() for n in CDTV_OVERLAYS]
CDTV_ENTRY = CDTV_BASE                      # the program starts at its first instruction
CDTV_LEVEL3_HANDLER = 0x34BB2 + CDTV_BASE   # the program's own level-3 (vertical blank) handler
CDTV_STAND_IN = 0x34CC4 + CDTV_BASE         # the 8-byte INTREQ-clearing routine the runtime points the vector at
CDTV_API_TABLE = 0xA12 + CDTV_BASE          # 56 slots
CDTV_API_SLOTS = 56
# Disc-2 level modules (start sector, count; the game's table at $91EA) and the game's interrupt vectors
# (docs/re-notes/disk-layout.md, code-map.md).
LEVEL_SECTORS = [[11, 229], [250, 254], [514, 275], [799, 345], [1154, 312], [1476, 248]]
ENTRY_POINTS = [0x400, 0x95E4, 0x0FAC, 0x20C2, 0x2098, 0x7032]

FUNCTION_INSNS = 128   # instructions per C++ function
FILE_FUNCTIONS = 4     # functions per .cpp file: many small files compile in parallel
ILLEGAL_VECTOR = {0xA: "kVecLineA", 0xF: "kVecLineF"}
# Sequential instructions after which the next one may still be somewhere else (exceptions, SR writes, interrupts).
MAY_REDIRECT = {"divu", "divs", "chk", "trapv", "trap", "stop", "reset", "rte", "move_to_sr", "andi_sr", "ori_sr",
                "eori_sr", "move_to_usp", "move_from_usp"}


# ------------------------------------------------------------------------------------------------------------
# Images

class Image:
    """A loaded image. `holes` are address ranges (lo, hi) inside it that hold something else at run time (the CDTV
    release's overlay area inside the resident image): never decoded, never seeded."""

    def __init__(self, name, base, data, holes=()):
        self.name, self.base, self.data, self.holes = name, base, data, tuple(holes)
        self.end = base + len(data)

    def in_hole(self, a):
        return any(lo <= a < hi for lo, hi in self.holes)

    def w16(self, a):
        o = a - self.base
        if o < 0 or o + 2 > len(self.data) or (self.holes and (self.in_hole(a) or self.in_hole(a + 1))):
            return None
        return (self.data[o] << 8) | self.data[o + 1]

    def contains(self, a):
        return self.base <= a < self.end and not (self.holes and self.in_hole(a))


def load_images(assets):
    game = open(os.path.join(assets, "game_0400.bin"), "rb").read()
    disc2 = open(os.path.join(assets, "disc2.bin"), "rb").read()
    imgs = {"game": Image("game", GAME_BASE, game)}
    for i, (s, n) in enumerate(LEVEL_SECTORS):
        data = disc2[s * 512:(s + n) * 512][: CHIP_END - MODULE_BASE]
        imgs["level%d" % (i + 1)] = Image("level%d" % (i + 1), MODULE_BASE, data)
    intro = os.path.join(assets, "intro.bin")
    if os.path.exists(intro):
        imgs["intro"] = Image("intro", GAME_BASE, open(intro, "rb").read())
    return imgs


def be32(b, o):
    return int.from_bytes(b[o:o + 4], "big")


def relocate_overlay(raw):
    """The bytes of a CDTV overlay file (a 28-byte GEMDOS 0x601A header, the text, then the relocation table) as they lie
    in memory after X2 has read it into the overlay area and run its relocator ($3CEEE): every listed longword of the text
    gets CDTV_RELOC_ADD added. Returns (image bytes, relocation count). The table: a long with the offset of the first
    fix-up (from the start of the text), then one byte per next fix-up (the distance; 1 = advance 254 without a fix-up;
    0 = end). docs/re-notes/cdtv-c0.md section 1 (counts 682/900/976/1,043/1,110, INTRO 365, PICCODE 14)."""
    if len(raw) < 0x1C or raw[0] != 0x60 or raw[1] != 0x1A:
        raise ValueError("not a GEMDOS 0x601A overlay")
    tlen = be32(raw, 2)
    text0 = 0x1C
    rt = text0 + tlen
    if tlen > len(raw) - 0x1C or rt + 4 > len(raw):
        raise ValueError("overlay text or relocation table outside the file")
    out = bytearray(raw)
    # X2's relocator takes the first long as the offset of the first fix-up even when it is 0 (the overlays' first fix-up is at
    # offset 0; this is not the Atari "0 = no relocations" convention) and ends at the first zero byte.
    pos = be32(raw, rt)
    p = rt + 4
    n = 0
    while True:
        if pos + 4 > tlen:
            raise ValueError("relocation outside the text")
        a = text0 + pos
        v = (be32(out, a) + CDTV_RELOC_ADD) & 0xFFFFFFFF
        out[a:a + 4] = v.to_bytes(4, "big")
        n += 1
        while True:
            if p >= len(raw):
                raise ValueError("relocation table is not terminated")
            b = raw[p]
            p += 1
            if b == 1:
                pos += 254
                continue
            break
        if b == 0:
            break
        pos += b
    return bytes(out), n


def load_images_cdtv(assets):
    game = open(os.path.join(assets, "game_0400.bin"), "rb").read()
    hole = (CDTV_OVERLAY_BASE, CDTV_OVERLAY_BASE + CDTV_OVERLAY_SIZE)
    imgs = {"game": Image("game", CDTV_BASE, game, holes=[hole])}
    for name in CDTV_OVERLAYS:
        path = os.path.join(assets, "cd0", name)
        if not os.path.exists(path):
            continue
        data, _ = relocate_overlay(open(path, "rb").read())
        imgs[name.lower()] = Image(name.lower(), CDTV_OVERLAY_BASE, data[:CDTV_OVERLAY_SIZE])
    return imgs


# ------------------------------------------------------------------------------------------------------------
# Code discovery

DECODE = [m68k.decode(op) for op in range(0x10000)]
TERMINATORS = ("rts", "rte", "rtr", "jmp", "bra")


def instruction(img, a):
    """(decoded, extension words) at `a`, or None if it is not an instruction of this image."""
    if a & 1:
        return None
    op = img.w16(a)
    if op is None:
        return None
    d = DECODE[op]
    if d is None:
        return None
    ext = [img.w16(a + 2 + 2 * i) for i in range(d.ext_words)]
    if None in ext:
        return None
    if d.ext_words:
        try:  # an extension word of an indexed operand that only a 68020 would accept is not code
            decode_operands(img, a, d.length)
        except m68kdec.Bad:
            return None
    return d, ext


_SCRATCH = bytearray(0x200000)


def decode_operands(img, a, length):
    """m68kdec's view of the instruction at `a` (operands and targets as addresses)."""
    o = a - img.base
    _SCRATCH[a:a + length] = img.data[o:o + length]
    return m68kdec.decode(_SCRATCH, a)


def successors(img, a, d, ext):
    """(addresses control can continue at, addresses called)."""
    f = m68k.flow(d, a, ext)
    out, calls = [], []
    if f.kind in ("seq", "branch", "call"):
        out.append(a + d.length)
    if f.target is not None:
        t = f.target & 0xFFFFFF
        if f.kind in ("branch", "jump"):
            out.append(t)
        elif f.kind == "call":
            calls.append(t)
    return out, calls


class Module:
    def __init__(self, img, resident=()):
        self.img = img
        self.code = {}  # address -> (decoded, extension words)
        self.resident = resident  # for a level module: the game's code, which its routines may jump into

    def reach(self, seeds):
        work = list(seeds)
        while work:
            a = work.pop()
            if a in self.code or not self.img.contains(a):
                continue
            ins = instruction(self.img, a)
            if ins is None:
                continue
            self.code[a] = ins
            out, calls = successors(self.img, a, *ins)
            work.extend(out)
            work.extend(calls)

    def plausible(self, a, limit=400):
        """Reads as the start of a routine: every path is valid instructions and one of them ends."""
        seen, work, ends = set(), [a], False
        while work:
            x = work.pop()
            if x in seen:
                continue
            if not self.img.contains(x):
                if x in self.resident:  # a routine that ends in a jump to the resident game (jmp $e96.w)
                    ends = True
                    continue
                return False
            seen.add(x)
            if len(seen) > limit:
                return ends
            ins = instruction(self.img, x)
            if ins is None or ins[0].name in ("reset", "stop"):
                return False
            if self.img.w16(x) == 0 and self.img.w16(x + 2) == 0:  # a run of zeros is data
                return False
            if ins[0].name in TERMINATORS:
                ends = True
            work.extend(successors(self.img, x, *ins)[0])
        return ends

    def follows_routine(self, a):
        for back in (2, 4, 6):
            if a - back < self.img.base:
                break
            op = self.img.w16(a - back)
            d = DECODE[op] if op is not None else None
            if d is not None and d.length == back and d.name in TERMINATORS:
                return True
        return False

    def sweep(self):
        self.reach([a for a in range(self.img.base, self.img.end - 1, 2)
                    if a not in self.code and self.follows_routine(a) and self.plausible(a)])

    def pointers(self, images):
        """Pointers to routines of this module found in any image."""
        found = set()
        lo, hi = self.img.base, self.img.end
        for other in images:
            data = other.data
            for o in range(0, len(data) - 3, 2):
                v = int.from_bytes(data[o:o + 4], "big")
                if lo <= v < hi and not v & 1 and v not in self.code and v not in found and self.plausible(v):
                    found.add(v)
        self.reach(found)


def cdtv_static_seeds(imgs, add):
    """Entry points known without a trace: the program's entry, its level-3 handler and the stand-in routine, every slot of the
    engine API table that points into the resident code, and the overlays' entry stubs (the `bra.w` words of the 60-byte
    header at the start of each overlay's text: main calls them at fixed addresses)."""
    game = imgs["game"]
    for pc in (CDTV_ENTRY, CDTV_LEVEL3_HANDLER, CDTV_STAND_IN):
        add("game", pc)
    for i in range(CDTV_API_SLOTS):
        o = CDTV_API_TABLE + 4 * i - game.base
        if o < 0 or o + 4 > len(game.data):
            break
        t = be32(game.data, o) & 0xFFFFFF
        add("*", t)
    for mod in CDTV_MODULES[1:]:
        img = imgs.get(mod)
        if img is None:
            continue
        text = img.base + 0x1C
        for a in range(text, text + 60, 2):
            if img.w16(a) == 0x6000:  # BRA.W
                add(mod, a)


def collect_seeds(imgs, build, seed_file):
    seeds = {m: set() for m in imgs}

    def add(mod, pc):
        pc &= 0xFFFFFF
        for m in (imgs if mod == "*" else [mod]):
            if m in imgs and imgs[m].contains(pc):
                seeds[m].add(pc)

    if build == "cdtv":
        cdtv_static_seeds(imgs, add)
    else:
        for pc in ENTRY_POINTS:
            add("game", pc)
        for pc in INTRO_ENTRY_POINTS:
            add("intro", pc)
    if seed_file and os.path.exists(seed_file):
        for line in open(seed_file):
            parts = line.split()
            if len(parts) >= 2 and not parts[0].startswith("#"):
                add(parts[0], int(parts[1], 16))
    return seeds


# ------------------------------------------------------------------------------------------------------------
# C++ emission

def body(img, pc, d):
    """C++ lines of the instruction at `pc` (without its fixed time)."""
    ins = decode_operands(img, pc, d.length)
    return emit.emit(ins, pc, pc + d.length, d.cycles), ins


def emit_function(name, mod, pcs, out):
    img, code = mod.img, mod.code
    inside = set(pcs)
    out.append("int %s(uint32_t pc24) {" % name)
    out.append("    int k = 0;")
    out.append("    const uint32_t ph = M.pc & 0xFF000000u;")
    out.append("    switch (pc24) {")
    out.extend("    case 0x%x: goto E_%x;" % (pc, pc) for pc in pcs)
    out.append("    default: return 0;")
    out.append("    }")
    out.append("R:")
    out.append("    if ((M.pc & 0xFF000000u) != ph) return k;")
    out.append("    switch (M.pc & 0xFFFFFFu) {")
    out.extend("    case 0x%x: goto L_%x;" % (pc, pc) for pc in pcs)
    out.append("    default: return k;")
    out.append("    }")
    for index, pc in enumerate(pcs):
        d, ext = code[pc]
        words = [img.w16(pc)] + ext
        out.append("L_%x: if (x2r_boundary(ph | 0x%xu)) return k;" % (pc, pc))
        out.append("E_%x: { static const uint16_t w[] = {%s};" % (pc, ", ".join("0x%04x" % x for x in words)))
        out.append("    if (x2r_fetch(0x%x, ph | 0x%xu, w, %d)) return k; }" % (pc, pc, len(words)))
        lines, ins = body(img, pc, d)
        out.append("    {")
        out.extend("        " + line for line in lines)
        out.append("    }")
        out.append("    M.cycles -= %d; ++k;" % d.cycles)
        f = m68k.flow(d, pc, ext)
        nxt = pc + d.length
        follows = index + 1 < len(pcs) and pcs[index + 1] == nxt
        if f.kind == "seq" and d.name not in MAY_REDIRECT:
            if not follows:
                out.append("    goto L_%x;" % nxt if nxt in inside else "    return k;")
            continue
        targets = []
        if f.target is not None and (f.target & 0xFFFFFF) in inside:
            t = f.target & 0xFFFFFF
            absolute = d.name in ("jmp", "jsr") and ins.src.kind in ("absw", "absl")  # the PC takes the operand as is
            targets.append(("0x%xu" % (f.target & 0xFFFFFFFF) if absolute else "ph | 0x%xu" % t, t))
        if f.kind in ("seq", "branch") and nxt in inside:
            targets.append(("ph | 0x%xu" % nxt, nxt))
        out.extend("    if (M.pc == (%s)) goto L_%x;" % (expr, t) for expr, t in targets)
        out.append("    goto R;")
    out.append("}")
    out.append("")


PRELUDE = """// Generated by tools/recomp/recomp.py - do not edit.
#include "recomp/x2r_runtime.h"
"""


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--build", choices=["disk", "cdtv"], default="disk")
    ap.add_argument("--assets", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--seeds", metavar="FILE", action="append", default=[])
    ap.add_argument("--export-seeds", metavar="FILE", help="write the entry addresses of everything translated")
    args = ap.parse_args()

    cdtv = args.build == "cdtv"
    prefix = "x2rc" if cdtv else "x2r"
    symbol = "x2r_modules_cdtv" if cdtv else "x2r_modules"
    imgs = load_images_cdtv(args.assets) if cdtv else load_images(args.assets)
    names = [m for m in (CDTV_MODULES if cdtv else MODULES) if m in imgs]

    seeds = {m: set() for m in names}
    for seed_file in args.seeds or [None]:
        for m, pcs in collect_seeds(imgs, args.build, seed_file).items():
            seeds[m] |= pcs
    modules = {}
    for name in names:
        # the game comes first: its code is complete before a level routine is judged by where it jumps
        resident = modules["game"].code if name.startswith("level") and not cdtv else ()
        mod = modules[name] = Module(imgs[name], resident)
        mod.reach(seeds[name])
    for name in names:
        modules[name].sweep()
    for name in names:
        # game code and its own level call each other through pointers
        others = [imgs[name]] if name in ("game", "intro") else [imgs[name], imgs["game"]]
        modules[name].pointers(others)

    os.makedirs(args.out, exist_ok=True)
    for f in os.listdir(args.out):
        if f.startswith(prefix + "_") and f.endswith(".cpp"):
            os.remove(os.path.join(args.out, f))

    sources, tables, decls = [], {}, []
    for name in names:
        mod = modules[name]
        pcs = sorted(mod.code)
        chunks = [pcs[i:i + FUNCTION_INSNS] for i in range(0, len(pcs), FUNCTION_INSNS)]
        rows = tables[name] = []
        for part in range(0, len(chunks), FILE_FUNCTIONS):
            out = []
            for chunk in chunks[part:part + FILE_FUNCTIONS]:
                fn = "%s_%s_%06x" % (prefix, name, chunk[0])
                decls.append(fn)
                emit_function(fn, mod, chunk, out)
                rows.extend("    {0x%x, %s}," % (pc, fn) for pc in chunk)
            filename = "%s_%s_%d.cpp" % (prefix, name, part // FILE_FUNCTIONS)
            with open(os.path.join(args.out, filename), "w") as f:
                f.write(PRELUDE + "\n" + "\n".join(out))
            sources.append(filename)

    t = [PRELUDE]
    t.extend("int %s(uint32_t);" % fn for fn in decls)
    t.append("")
    for name in names:
        t.append("static const x2r_entry entries_%s[] = {" % name)
        t.extend(tables[name])
        t.append("    {0, nullptr}};")
    t.append("")
    t.append("extern const x2r_module %s[] = {" % symbol)
    for name in names:
        img = imgs[name]
        sector = (0, 0) if (name in ("game", "intro") or cdtv) else tuple(LEVEL_SECTORS[MODULES.index(name) - 1])
        t.append('    {"%s", 0x%x, 0x%x, %d, %d, entries_%s, %d},' % (
            name, img.base, img.end, sector[0], sector[1], name, len(tables[name])))
    t.append("    {nullptr, 0, 0, 0, 0, nullptr, 0}};")
    with open(os.path.join(args.out, prefix + "_tables.cpp"), "w") as f:
        f.write("\n".join(t) + "\n")
    sources.append(prefix + "_tables.cpp")
    with open(os.path.join(args.out, "sources.cmake"), "w") as f:
        f.write("# Generated by tools/recomp/recomp.py\nset(X2_RECOMP_SOURCES\n")
        f.writelines("  ${X2_RECOMP_DIR}/%s\n" % s for s in sources)
        f.write(")\n")
    counts = {name: len(tables[name]) for name in names}
    with open(os.path.join(args.out, "manifest.json"), "w") as f:
        json.dump({"instructions": counts}, f, indent=1)
    if args.export_seeds:
        with open(args.export_seeds, "w", newline="\n") as f:
            f.write("# Entry addresses of the 68000 code, recorded by running the game (no game data).\n")
            for name in names:
                f.writelines("%s %06x\n" % (name, pc) for pc in sorted(seeds[name]))
    print("recomp: %d translated instructions (%s), %d files" % (
        sum(counts.values()), ", ".join("%s %d" % kv for kv in counts.items()), len(sources)))


if __name__ == "__main__":
    main()
