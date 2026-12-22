#!/usr/bin/env bash
# Linux and macOS: fetches what tools/build.py needs into DIR (default ../deps), each file checked by its SHA-256:
#   zig     Zig 0.16.0, the same as the Windows build, for the program (Linux) and the game module on the player's PC
#   python  python-build-standalone CPython 3.14, which runs the recompiler on the player's PC
#   sdl3    SDL 3.4.18: built from source on Linux (needs cmake and the X11, Wayland and audio headers), the release's
#           SDL3.framework on macOS
# usage: bash tools/fetch-deps.sh [DIR]
set -euo pipefail
root="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
deps="${1:-$root/../deps}"
mkdir -p "$deps"
deps="$(cd "$deps" && pwd)"
cache="$deps/.download"
mkdir -p "$cache"

check() { if command -v sha256sum >/dev/null; then sha256sum -c -; else shasum -a 256 -c -; fi; }
fetch() { # url sha256 file
    if [[ ! -f "$cache/$3" ]] || ! printf '%s  %s\n' "$2" "$cache/$3" | check >/dev/null 2>&1; then
        curl -fL --retry 3 -o "$cache/$3.part" "$1"
        printf '%s  %s\n' "$2" "$cache/$3.part" | check
        mv -f "$cache/$3.part" "$cache/$3"
    fi
}

case "$(uname -s)" in
Linux)
    zig=zig-x86_64-linux-0.16.0
    fetch "https://ziglang.org/download/0.16.0/$zig.tar.xz" 70e49664a74374b48b51e6f3fdfbf437f6395d42509050588bd49abe52ba3d00 "$zig.tar.xz"
    py=cpython-3.14.11+20261215-x86_64-unknown-linux-gnu-install_only_stripped.tar.gz
    fetch "https://github.com/astral-sh/python-build-standalone/releases/download/20261215/${py/+/%2B}" \
        af8720bd1e0d71d84f3da6cbf0d8ac93fc1bc381e868f173c880a3f134bd0b19 "$py"
    fetch https://github.com/libsdl-org/SDL/releases/download/release-3.4.18/SDL3-3.4.18.tar.gz \
        9c75cf16330322c217dedd2e0609f1124f1b54b8633e763467b4684d0f4334a3 SDL3-3.4.18.tar.gz
    ;;
Darwin)
    zig=zig-aarch64-macos-0.16.0
    fetch "https://ziglang.org/download/0.16.0/$zig.tar.xz" b23d70deaa879b5c2d486ed3316f7eaa53e84acf6fc9cc747de152450d401489 "$zig.tar.xz"
    py=cpython-3.14.11+20261215-aarch64-apple-darwin-install_only_stripped.tar.gz
    fetch "https://github.com/astral-sh/python-build-standalone/releases/download/20261215/${py/+/%2B}" \
        31560ea435133f1f81691492e56a84471e618ce242a835eb87e24c79c57c993c "$py"
    fetch https://github.com/libsdl-org/SDL/releases/download/release-3.4.18/SDL3-3.4.18.dmg \
        c1adf3da91108dbc3e4205da5dacebc203085d283fa89e86eb2c889abd03a853 SDL3-3.4.18.dmg
    ;;
*)
    echo "Windows uses the deps folder described in tools/build.py." >&2
    exit 1
    ;;
esac

rm -rf "$deps/zig" "$deps/python"
mkdir -p "$deps/zig"
tar -xJf "$cache/$zig.tar.xz" -C "$deps/zig" --strip-components 1
tar -xzf "$cache/$py" -C "$deps" # its top folder is python/
test -x "$deps/zig/zig" && test -x "$deps/python/bin/python3"

if [[ ! -e "$deps/sdl3/.done" ]]; then
    rm -rf "$deps/sdl3"
    if [[ "$(uname -s)" == Linux ]]; then
        src="$(mktemp -d)"
        tar -xzf "$cache/SDL3-3.4.18.tar.gz" -C "$src" --strip-components 1
        cmake -S "$src" -B "$src/build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$deps/sdl3" \
            -DCMAKE_INSTALL_LIBDIR=lib -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF
        cmake --build "$src/build"
        cmake --install "$src/build"
        rm -rf "$src"
    else
        volume="$(mktemp -d)"
        hdiutil attach -nobrowse -readonly -mountpoint "$volume" "$cache/SDL3-3.4.18.dmg" >/dev/null
        framework="$(find "$volume" -maxdepth 5 -path '*macos*' -name SDL3.framework -type d | head -1)"
        mkdir -p "$deps/sdl3"
        ditto "$framework" "$deps/sdl3/SDL3.framework"
        hdiutil detach "$volume" >/dev/null
    fi
    touch "$deps/sdl3/.done"
fi
echo "deps ready in $deps"
