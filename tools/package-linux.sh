#!/usr/bin/env bash
# Packs the Linux build (tools/build.py run on Linux) for a release:  bash tools/package-linux.sh 1.0.1 [BUILD]
#   dist/Xenon2-Enhanced-Recomp-<version>-linux-x86_64.AppImage and .tar.xz: the same folder, started from AppRun, with
#   recomplauncher.json at its top. appimagetool 1.9.1 and its runtime are checked by SHA-256. No game data goes in.
set -euo pipefail
ver="${1:?usage: bash tools/package-linux.sh 1.0.1 [BUILD]}"
root="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
build="${2:-$root/build-linux}"
out="${OUT:-$root/dist}"
name="Xenon2-Enhanced-Recomp-$ver-linux-x86_64"
tool_url="https://github.com/AppImage/appimagetool/releases/download/1.9.1/appimagetool-x86_64.AppImage"
tool_sha256="ed4ce84f0d9caff66f50bcca6ff6f35aae54ce8135408b3fa33abfc3cb384eb0"
runtime_url="https://github.com/AppImage/type2-runtime/releases/download/continuous/runtime-x86_64"
runtime_sha256="617aa77314d57c8b8e4fae9c3f0b35af7b30d5529cb69e98f64f92510ed98a46"

grep -q "X2_RELEASE \"$ver\"" "$root/src/version.h" || { echo "src/version.h does not say $ver" >&2; exit 1; }
for path in Xenon2 usr/lib/libSDL3.so.0 data shaders music compiler/python/bin/python3 compiler/zig/zig \
    recomplauncher.json README.md LICENSE THIRD-PARTY-NOTICES.md; do
    [[ -e "$build/$path" ]] || { echo "missing from the build: $path" >&2; exit 1; }
done

cache="${XDG_CACHE_HOME:-$HOME/.cache}/xenon2-appimage"
mkdir -p "$cache" "$out"
fetch() { # url sha256 file mode
    if [[ ! -f "$3" ]] || [[ "$(sha256sum "$3" | cut -d ' ' -f 1)" != "$2" ]]; then
        curl -fL --retry 3 "$1" -o "$3.part"
        printf '%s  %s\n' "$2" "$3.part" | sha256sum -c -
        chmod "$4" "$3.part"
        mv -f "$3.part" "$3"
    fi
}
fetch "$tool_url" "$tool_sha256" "$cache/appimagetool-x86_64.AppImage" 755
fetch "$runtime_url" "$runtime_sha256" "$cache/runtime-x86_64" 644

stage="$(mktemp -d)"
trap 'rm -rf "$stage"' EXIT
appdir="$stage/$name"
cp -a "$build" "$appdir"
rm -rf "$appdir/recompdata"
install -m 755 "$root/packaging/appimage/AppRun" "$appdir/AppRun"
install -m 644 "$root/packaging/appimage/xenon2.desktop" "$appdir/xenon2.desktop"
install -m 644 "$root/packaging/icon.png" "$appdir/xenon2.png"
ln -s xenon2.png "$appdir/.DirIcon"

# Never game data: no disk images, archives, saves or options.
if [[ -n "$(find "$appdir" \( -iname '*.adf' -o -iname '*.adz' -o -iname '*.dms' -o -iname '*.ipf' -o -iname '*.lha' \
        -o -iname '*.sav' -o -iname 'options.json' -o -iname '01-Megablast.*' -o -iname 'ost.mp3' -o -iname 'game_*.bin' \) \
        -print)" ]]; then
    echo "The package contains game data." >&2
    exit 1
fi

env APPIMAGE_EXTRACT_AND_RUN=1 "$cache/appimagetool-x86_64.AppImage" --no-appstream --comp zstd \
    --runtime-file "$cache/runtime-x86_64" "$appdir" "$out/$name.AppImage"
tar -C "$stage" -cJf "$out/$name.tar.xz" "$name"
echo "Created $out/$name.AppImage and $out/$name.tar.xz"
