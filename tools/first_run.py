"""Builds the player's own game module on this PC: translates the 68000 code of their disks to C++ and compiles it.
No compiled game code is shipped.

usage: python -I -B first_run.py ASSETS CACHE [MISSING]

MISSING is the file where the game notes addresses it could not run (recomp_missing.txt); they are translated too."""
from pathlib import Path
import concurrent.futures
import hashlib
import os
import subprocess
import sys
import tempfile
import time
import traceback

ROOT = Path(__file__).resolve().parents[1]
HEADERS = ['cpu/m68k_ops.h', 'recomp/module.h', 'recomp/x2r_api.h', 'recomp/x2r_runtime.h']
NO_WINDOW = getattr(subprocess, 'CREATE_NO_WINDOW', 0)
# The module's file name, as the program loads it (host/startup.cpp).
MODULE = 'amiga.dll' if os.name == 'nt' else 'amiga.dylib' if sys.platform == 'darwin' else 'amiga.so'
# Linux and macOS: the module is built for this system as a cross target, so Zig reads no installed SDK (a Mac without
# Xcode would offer to install it) and links no C library: the module calls nothing outside itself.
TARGET = [] if os.name == 'nt' else ['-target', 'aarch64-macos.13.0' if sys.platform == 'darwin' else 'x86_64-linux-gnu']


def find_zig():
    """Zig: beside the packaged tools, or in the development tree's deps folder."""
    exe = 'zig.exe' if os.name == 'nt' else 'zig'
    for folder in (ROOT / 'zig', ROOT.parent / 'deps' / 'zig'):
        if (folder / exe).is_file():
            return str(folder / exe)
    return os.environ.get('X2_ZIG', exe)


def run(*args):
    subprocess.run([str(x) for x in args], check=True, stdout=sys.stdout, stderr=sys.stderr, creationflags=NO_WINDOW)


def compile_module(zig, folder, output):
    include = folder / 'include'
    for name in HEADERS:
        (include / name).parent.mkdir(parents=True, exist_ok=True)
        # <stdint.h> only: the module needs no C++ library, and its headers are much faster to read without one
        (include / name).write_text((ROOT / 'src' / name).read_text(encoding='utf-8')
                                    .replace('<cstdint>', '<stdint.h>'), encoding='utf-8')
    flags = ['-O1', '-g0', '-std=c++17', '-DNDEBUG', '-fno-exceptions', '-fno-rtti', '-w', '-I' + str(include)]
    if os.name != 'nt':
        flags = TARGET + flags + ['-fPIC', '-fvisibility=hidden']

    def build(source):
        obj = folder / (source.stem + '.o')
        run(zig, 'c++', *flags, '-c', source, '-o', obj)
        return obj

    sources = sorted(folder.glob('x2r_*.cpp')) + [ROOT / 'tools/recomp/module.cpp']
    sources.sort(key=lambda p: -p.stat().st_size)  # longest first: the cores finish together
    with concurrent.futures.ThreadPoolExecutor(os.cpu_count() or 1) as pool:
        objects = list(pool.map(build, sources))
    if os.name == 'nt':
        # The module needs no DLL entry point and no C runtime: linking it directly is much faster.
        try:
            run(zig, 'lld-link', '/dll', '/noentry', '/nodefaultlib', '/noimplib', f'/out:{output}', *objects)
            return
        except subprocess.CalledProcessError:
            print('Freestanding link unavailable; retrying with the compiler driver.')
    else:
        undefined = ['-Wl,-undefined,dynamic_lookup'] if sys.platform == 'darwin' else []
        run(zig, 'cc', *TARGET, '-shared', '-nostdlib', '-s', *undefined, *objects, '-o', output)
        return
    run(zig, 'c++', '-shared', '-s', *objects, '-o', output)


def main(assets, cache, missing=None):
    cache.mkdir(parents=True, exist_ok=True)
    os.environ['ZIG_GLOBAL_CACHE_DIR'] = str(cache.parents[1] / 'zig')
    os.environ['ZIG_LOCAL_CACHE_DIR'] = str(cache / 'zig-work')
    zig = find_zig()
    with (cache / 'build.log').open('w', encoding='utf-8', buffering=1) as log:
        os.dup2(log.fileno(), 1)
        os.dup2(log.fileno(), 2)
        sys.stdout = sys.stderr = log
        started = time.monotonic()

        def step(number):
            print(f'Phase {number} at {time.monotonic() - started:.2f} s')
            (cache / 'progress').write_text(str(number))

        try:
            with tempfile.TemporaryDirectory(prefix='module-', dir=cache) as temp:
                work = Path(temp)
                # Recorded entry addresses help the translator. A disk image without a file of its own borrows one:
                # every address is decoded from the player's bytes, and the module checks them before running.
                image = hashlib.sha1((assets / 'game_0400.bin').read_bytes()).hexdigest()
                seeds = ROOT / 'tools/recomp/seeds' / (image + '.txt')
                if not seeds.is_file():
                    seeds = next(iter(sorted((ROOT / 'tools/recomp/seeds').glob('*.txt'))), None)
                extra = [a for s in (seeds, missing) if s and s.is_file() for a in ('--seeds', s)]
                step(1)
                run(sys.executable, '-I', '-B', ROOT / 'tools/recomp/recomp.py', '--assets', assets,
                    '--out', work / 'generated', *extra)
                step(2)
                compile_module(zig, work / 'generated', work / MODULE)
                try:
                    (work / MODULE).replace(cache / MODULE)
                except PermissionError:
                    if not (cache / MODULE).is_file():
                        raise
            print(f'Preparation finished in {time.monotonic() - started:.2f} s')
        except Exception:
            traceback.print_exc(file=log)
            return 1
        finally:
            sys.stdout = sys.__stdout__
            sys.stderr = sys.__stderr__
    return 0


if __name__ == '__main__':
    sys.exit(main(*(Path(x).resolve() for x in sys.argv[1:])))
