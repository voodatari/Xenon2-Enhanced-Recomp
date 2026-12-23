"""Builds the Windows release with Zig: the program and, beside it, the tools that build the game module on the
player's PC (Python, Zig, the recompiler). No CMake, no Visual C++.

usage: python tools/build.py [--out DIR] [--program-only]

DIR defaults to ./build. The dependencies are in ../deps (zig, python, sdl3), or in the folder named by X2_DEPS.

Run on Linux or macOS, it builds that system's version instead, into the same layout (the program is Xenon2):
Linux with Zig for glibc 2.35, SDL3 in deps/sdl3 (include, lib/libSDL3.so*); macOS with the system's clang for Apple
silicon, SDL3 as deps/sdl3/SDL3.framework. Python there is python-build-standalone (python/bin/python3). The packages
are made by tools/package-linux.sh and tools/package-mac.sh."""
import argparse
import concurrent.futures
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DEPS = Path(os.environ.get('X2_DEPS', ROOT.parent / 'deps'))
ZIG = DEPS / 'zig' / 'zig.exe'
SDL = DEPS / 'sdl3'
OBJ = ROOT / 'obj'
TARGET = ['-target', 'x86_64-windows-gnu']
# The system this is run on picks the version built. Windows keeps everything above.
HOST = 'windows' if os.name == 'nt' else 'macos' if sys.platform == 'darwin' else 'linux'
if HOST != 'windows':
    ZIG = DEPS / 'zig' / 'zig'
    OBJ = ROOT / ('obj-' + HOST)
    TARGET = ['-target', 'x86_64-linux-gnu.2.35'] if HOST == 'linux' else ['-arch', 'arm64', '-mmacosx-version-min=13.0']

SOURCES = [
    'src/main.cpp', 'src/boot.cpp', 'src/cia.cpp', 'src/cli.cpp', 'src/custom_regs.cpp', 'src/disk_shim.cpp',
    'src/json.cpp', 'src/machine.cpp', 'src/machine_timing.cpp', 'src/persist.cpp', 'src/retail_protection.cpp',
    'src/settings.cpp', 'src/soundtrack.cpp', 'src/twoplayer.cpp', 'src/cpu/m68k.cpp', 'src/recomp/executor.cpp',
    'src/audio/effect_voices.cpp', 'src/audio/paula.cpp', 'src/audio/sdl_audio.cpp', 'src/audio/stream_source.cpp',
    'src/audio/wav_writer.cpp', 'src/cdtv/*.cpp', 'src/gfx/*.cpp', 'src/import/*.cpp', 'src/input/input.cpp',
    'src/modern/*.cpp',
    'host/*.cpp', 'host/padmap.c', 'host/padmap_ui2d.c', 'port/ui2d.c', 'port/ui2d_fonts.c',
    'third_party/puff/puff.c', 'third_party/audio/minimp3_impl.c',
]
INCLUDES = ['src', 'host', 'port', 'third_party', 'third_party/puff', 'third_party/audio']


def version():
    return re.search(r'X2_RELEASE "([^"]+)"', (ROOT / 'src/version.h').read_text())[1]


def sources():
    found = []
    for pattern in SOURCES:
        files = sorted(ROOT.glob(pattern))
        if not files:
            raise SystemExit('missing source: ' + pattern)
        found += files
    return found


def up_to_date(obj, dep):
    """True if `obj` is newer than every file its dependency list names."""
    if not obj.is_file() or not dep.is_file():
        return False
    built = obj.stat().st_mtime
    text = dep.read_text(encoding='utf-8', errors='replace').replace('\\\n', ' ')
    names = re.split(r'(?<!\\)\s+', text.split(': ', 1)[-1].strip())
    for name in names:
        path = Path(name.replace('\\ ', ' '))
        if not path.is_file() or path.stat().st_mtime > built:
            return False
    return True


def compile_one(source):
    rel = source.relative_to(ROOT)
    obj = OBJ / (str(rel).replace(os.sep, '_') + '.o')
    dep = obj.with_suffix('.d')
    if up_to_date(obj, dep):
        return obj, None
    cpp = source.suffix == '.cpp'
    flags = TARGET + ['-O2', '-g0', '-w', '-DNDEBUG', '-DUNICODE', '-D_USE_MATH_DEFINES', '-ffp-contract=off',
                      '-DX2_HAVE_SDL=1', '-DX2_HAVE_RECOMP=1', '-DX2_RUNTIME=1', f'-DX2_VERSION="{version()}"',
                      '-I', str(SDL / 'include')] + [a for i in INCLUDES for a in ('-I', str(ROOT / i))]
    flags += ['-std=c++20'] if cpp else ['-std=c99']
    if not cpp:
        flags.remove('-DUNICODE')
    if HOST == 'macos':  # SDL3 comes as a framework: its headers are found through it
        at = flags.index(str(SDL / 'include'))
        flags[at - 1:at + 1] = ['-F', str(SDL)]
    if HOST != 'windows' and not cpp:
        flags.append('-D_DEFAULT_SOURCE')  # M_PI and the like, which strict C99 hides on glibc
    compiler = [str(ZIG), 'c++' if cpp else 'cc'] if HOST != 'macos' else ['clang++' if cpp else 'clang']
    if HOST != 'windows':
        done = subprocess.run([*compiler, *flags, '-MMD', '-MF', str(dep), '-c', str(source), '-o', str(obj)],
                              capture_output=True, text=True, errors='replace')
        if done.returncode:
            obj.unlink(missing_ok=True)
            return None, f'--- {rel}\n{done.stderr}'
        return obj, None
    done = subprocess.run([str(ZIG), 'c++' if cpp else 'cc', *flags, '-MMD', '-MF', str(dep), '-c', str(source),
                           '-o', str(obj)], capture_output=True, text=True, errors='replace')
    if done.returncode:
        obj.unlink(missing_ok=True)
        return None, f'--- {rel}\n{done.stderr}'
    return obj, None


def link_unix(objects, out):
    """Linux: SDL3 beside the program in usr/lib, found through its run path. macOS: SDL3.framework in the app's
    Frameworks folder (tools/package-mac.sh makes the app)."""
    if HOST == 'linux':
        command = [str(ZIG), 'c++', *TARGET, '-s', *map(str, objects), '-L' + str(SDL / 'lib'), '-lSDL3',
                   '-Wl,-rpath,$ORIGIN/usr/lib', '-lpthread', '-ldl', '-o', str(out / 'Xenon2')]
    else:
        command = ['clang++', *TARGET, *map(str, objects), '-F', str(SDL), '-framework', 'SDL3', '-framework',
                   'CoreVideo', '-framework', 'ApplicationServices', '-Wl,-rpath,@executable_path/../Frameworks',
                   '-o', str(out / 'Xenon2')]
    subprocess.run(command, check=True)
    if HOST == 'linux':
        lib = out / 'usr' / 'lib'
        lib.mkdir(parents=True, exist_ok=True)
        for so in sorted((SDL / 'lib').glob('libSDL3.so*')):
            if not so.is_symlink():
                shutil.copyfile(so, lib / 'libSDL3.so.0')


def link(objects, out):
    if HOST != 'windows':
        return link_unix(objects, out)
    res = OBJ / 'win-utf8.res'
    # The version for the resource script's version information, rewritten only when it changes.
    numbers = (re.findall(r'\d+', version()) + ['0'] * 4)[:4]
    header = OBJ / 'version_rc.h'
    text = f'#define X2_VERSION_NUM {",".join(numbers)}\n#define X2_VERSION_STR "{version()}"\n'
    if not header.is_file() or header.read_text(encoding='utf-8') != text:
        header.write_text(text, encoding='utf-8')
    resource_files = [ROOT / 'packaging' / n for n in ('win-utf8.rc', 'win-utf8.manifest', 'xenon2.ico')] + [header]
    if not res.is_file() or any(f.stat().st_mtime > res.stat().st_mtime for f in resource_files):
        subprocess.run([str(ZIG), 'rc', '/i', str(OBJ), '/fo', str(res), 'win-utf8.rc'], cwd=ROOT / 'packaging',
                       check=True)
    # Not stripped: the linker's debug record (the PDB's file name only) stays, as in most programs. A stripped exe was
    # taken for malware by Windows Defender's machine-learning detections.
    command = [str(ZIG), 'c++', *TARGET, '-static', '-Wl,--subsystem,windows', *map(str, objects), str(res),
               str(SDL / 'lib' / 'libSDL3.dll.a'), '-lwinmm', '-o', str(out / 'Xenon2.exe')]
    response = OBJ / 'link.rsp'
    response.write_text('\n'.join('"%s"' % a.replace('\\', '/') for a in command[2:]), encoding='utf-8')
    subprocess.run([str(ZIG), 'c++', '@' + str(response)], check=True)
    (out / 'Xenon2.pdb').unlink(missing_ok=True)
    shutil.copyfile(SDL / 'bin' / 'SDL3.dll', out / 'SDL3.dll')


def copy(source, target):
    target.parent.mkdir(parents=True, exist_ok=True)
    if target.is_file() and target.stat().st_size == source.stat().st_size and target.stat().st_mtime >= source.stat().st_mtime:
        return
    shutil.copy2(source, target)


# What Zig ships that building the game module never touches: the module needs no C or C++ library.
ZIG_UNUSED = ['lib/libc', 'lib/libcxx', 'lib/libcxxabi', 'lib/libunwind', 'lib/libtsan', 'lib/docs', 'lib/build-web',
              'lib/init', 'lib/fuzzer.zig']


def tree(source, target, skip=()):
    for path in source.rglob('*'):
        relative = path.relative_to(source)
        if path.is_file() and '__pycache__' not in path.parts and not any(relative.is_relative_to(s) for s in skip):
            copy(path, target / relative)


def assemble(out):
    for name in ['README.md', 'README.es.md', 'LICENSE', 'THIRD-PARTY-NOTICES.md', 'recomplauncher.json']:
        copy(ROOT / name, out / name)
    tree(ROOT / 'data', out / 'data')
    tree(ROOT / 'shaders', out / 'shaders')
    tree(ROOT / 'packaging/licenses', out / 'licenses')
    # Every track of the project; the player's Megablast (01-Megablast.mp3) is never in the repository.
    names = ['ost.txt', 'ost.ref', 'introspeed.txt'] + [p.name for p in sorted((ROOT / 'music').glob('0[2-9]-*.mp3'))]
    for name in names:
        copy(ROOT / 'music' / name, out / 'music' / name)
    originals = out / 'originals'
    originals.mkdir(exist_ok=True)
    if HOST != 'windows':
        (originals / 'README.txt').write_text(
            'Put your Amiga disks of Xenon 2 here (the two disk images, or the LHA or ZIP that holds them)\n'
            'and start the game: they are imported by themselves. You can also drop them on its window.\n\n'
            'Deja aqui tus discos de Amiga de Xenon 2 (las dos imagenes de disco, o el LHA o ZIP que las contiene)\n'
            'y arranca el juego: se importan solos. Tambien puedes arrastrarlos a su ventana.\n', encoding='utf-8')
    else:
        (originals / 'README.txt').write_text(
            'Put your Amiga disks of Xenon 2 here (the two disk images, or the LHA or ZIP that holds them)\n'
            'and start Xenon2.exe: they are imported by themselves.\n\n'
            'Deja aqui tus discos de Amiga de Xenon 2 (las dos imagenes de disco, o el LHA o ZIP que las contiene)\n'
            'y arranca Xenon2.exe: se importan solos.\n', encoding='utf-8')
    compiler = out / 'compiler'
    for name in ['tools/first_run.py', 'tools/recomp/recomp.py', 'tools/recomp/m68k.py', 'tools/recomp/m68kdec.py',
                 'tools/recomp/emit.py', 'tools/recomp/module.cpp', 'src/cpu/m68k_ops.h', 'src/recomp/module.h',
                 'src/recomp/x2r_api.h', 'src/recomp/x2r_runtime.h']:
        copy(ROOT / name, compiler / name)
    tree(ROOT / 'tools/recomp/seeds', compiler / 'tools/recomp/seeds')
    tree(DEPS / 'python', compiler / 'python')
    tree(DEPS / 'zig', compiler / 'zig', ZIG_UNUSED)
    if HOST == 'macos':
        # Zig's Mac linker reads the SDK version from here even for the module, which uses no libc.
        tree(DEPS / 'zig/lib/libc/darwin', compiler / 'zig/lib/libc/darwin')


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--out', type=Path, default=ROOT / 'build')
    ap.add_argument('--program-only', action='store_true', help='leave the compiler folder alone')
    args = ap.parse_args()
    out = args.out.resolve()
    out.mkdir(parents=True, exist_ok=True)
    OBJ.mkdir(exist_ok=True)
    os.environ.setdefault('ZIG_GLOBAL_CACHE_DIR', str(OBJ / 'zig-cache'))
    os.environ.setdefault('ZIG_LOCAL_CACHE_DIR', str(OBJ / 'zig-local'))
    with concurrent.futures.ThreadPoolExecutor(os.cpu_count() or 1) as pool:
        results = list(pool.map(compile_one, sources()))
    errors = [e for _, e in results if e]
    if errors:
        print('\n'.join(errors[:8]))
        print(f'{len(errors)} files failed')
        return 1
    link([o for o, _ in results], out)
    if not args.program_only:
        assemble(out)
    print('built', out)
    return 0


if __name__ == '__main__':
    sys.exit(main())
