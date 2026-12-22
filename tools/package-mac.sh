#!/usr/bin/env bash
# Makes Xenon2.app from the macOS build (tools/build.py run on a Mac) and zips it for a release:
#   bash tools/package-mac.sh 1.0.1 [BUILD]
#   dist/Xenon2-Enhanced-Recomp-<version>-macos-arm64.zip: Xenon2.app, recomplauncher.json and README-macOS.txt at its top.
# SDL3.framework goes in Contents/Frameworks, everything else in Contents/Resources (where SDL_GetBasePath points), with
# the output shaders translated to Metal by SPIRV-Cross. Signed ad hoc: without an Apple developer account macOS asks
# before opening it the first time (README-macOS.txt). No game data goes in.
set -euo pipefail
ver="${1:?usage: bash tools/package-mac.sh 1.0.1 [BUILD]}"
root="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
build="${2:-$root/build-mac}"
out="${OUT:-$root/dist}"
framework="${SDL3_FRAMEWORK:-$root/../deps/sdl3/SDL3.framework}"
name="Xenon2-Enhanced-Recomp-$ver-macos-arm64"

grep -q "X2_RELEASE \"$ver\"" "$root/src/version.h" || { echo "src/version.h does not say $ver" >&2; exit 1; }
for path in Xenon2 data shaders music compiler/python/bin/python3 compiler/zig/zig recomplauncher.json README.md; do
    [[ -e "$build/$path" ]] || { echo "missing from the build: $path" >&2; exit 1; }
done
[[ -d "$framework" ]] || { echo "missing: $framework" >&2; exit 1; }
command -v spirv-cross >/dev/null || { echo "spirv-cross is needed (brew install spirv-cross)" >&2; exit 1; }

stage="$(mktemp -d)"
trap 'rm -rf "$stage"' EXIT
top="$stage/$name"
app="$top/Xenon2.app"
resources="$app/Contents/Resources"
mkdir -p "$app/Contents/MacOS" "$app/Contents/Frameworks" "$resources" "$out"
install -m 755 "$build/Xenon2" "$app/Contents/MacOS/Xenon2"
ditto "$framework" "$app/Contents/Frameworks/SDL3.framework"
for item in data shaders music compiler licenses README.md README.es.md LICENSE THIRD-PARTY-NOTICES.md recomplauncher.json; do
    [[ -e "$build/$item" ]] && ditto "$build/$item" "$resources/$item"
done

# The fragment shaders in Metal's language: SPIR-V bindings become Metal's buffer, texture and sampler slots, as SDL's
# GPU renderer expects them.
for spv in "$resources"/shaders/*.spv; do
    spirv-cross --msl --msl-version 20100 --msl-decoration-binding "$spv" --output "${spv%.spv}.msl"
    rm "$spv"
done

iconset="$stage/xenon2.iconset"
mkdir -p "$iconset"
for s in 16 32 128 256; do
    sips -z $s $s "$root/packaging/icon.png" --out "$iconset/icon_${s}x${s}.png" >/dev/null
    d=$((s * 2))
    if [[ $d -le 256 ]]; then sips -z $d $d "$root/packaging/icon.png" --out "$iconset/icon_${s}x${s}@2x.png" >/dev/null; fi
done
iconutil -c icns "$iconset" -o "$resources/xenon2.icns"

cat > "$app/Contents/Info.plist" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
    <key>CFBundleName</key><string>Xenon 2</string>
    <key>CFBundleDisplayName</key><string>Xenon 2 Megablast: Enhanced Recomp</string>
    <key>CFBundleIdentifier</key><string>io.github.voodatari.xenon2-enhanced-recomp</string>
    <key>CFBundleExecutable</key><string>Xenon2</string>
    <key>CFBundleIconFile</key><string>xenon2</string>
    <key>CFBundlePackageType</key><string>APPL</string>
    <key>CFBundleShortVersionString</key><string>$ver</string>
    <key>CFBundleVersion</key><string>$ver</string>
    <key>CFBundleInfoDictionaryVersion</key><string>6.0</string>
    <key>LSMinimumSystemVersion</key><string>13.0</string>
    <key>LSApplicationCategoryType</key><string>public.app-category.arcade-games</string>
    <key>NSHighResolutionCapable</key><true/>
</dict>
</plist>
EOF

if [[ -n "$(find "$top" \( -iname '*.adf' -o -iname '*.adz' -o -iname '*.dms' -o -iname '*.ipf' -o -iname '*.lha' \
        -o -iname '*.sav' -o -iname 'options.json' -o -iname '01-Megablast.*' -o -iname 'ost.mp3' -o -iname 'game_*.bin' \) \
        -print)" ]]; then
    echo "The package contains game data." >&2
    exit 1
fi

codesign --force --deep --sign - "$app"
codesign --verify --deep --strict "$app"
cp "$root/packaging/mac/README-macOS.txt" "$build/recomplauncher.json" "$top/"
rm -f "$out/$name.zip"
ditto -c -k --sequesterRsrc "$top" "$out/$name.zip" # no folder on top: Xenon2.app beside recomplauncher.json
echo "Created $out/$name.zip"
