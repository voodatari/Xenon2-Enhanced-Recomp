"""Checks, without any game data, that a built package can make and load a game module on this system: the packaged
Python runs first_run.py's compile step with the packaged Zig on a stand-in for the translated code, and the module it
makes must load and export x2r_init. Used by the Linux and macOS workflows.

usage: COMPILER/python/bin/python3 -I -B tests/check_module_toolchain.py COMPILER WORK"""
import ctypes
import sys
from pathlib import Path

compiler, work = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()
sys.path.insert(0, str(compiler / 'tools'))
import first_run  # noqa: E402  the packaged copy

generated = work / 'generated'
generated.mkdir(parents=True, exist_ok=True)
# What recomp.py writes, reduced to one translated function and its table.
(generated / 'x2r_stub.cpp').write_text('''#include "recomp/module.h"
static int stub(uint32_t pc) { return int(pc & 1) + 1; }
static const x2r_entry entries[] = {{0x400, stub}};
const x2r_module x2r_modules[] = {{"stub", 0x400, 0x402, 0, 0, entries, 1}, {nullptr, 0, 0, 0, 0, nullptr, 0}};
''', encoding='utf-8')
output = work / first_run.MODULE
first_run.compile_module(first_run.find_zig(), generated, output)
module = ctypes.CDLL(str(output))
assert module.x2r_init, 'x2r_init is not exported'
print('module toolchain ok:', output.name, output.stat().st_size, 'bytes')
