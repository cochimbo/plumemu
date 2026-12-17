#!/usr/bin/env bash
# Packs a Release build of plumemu into plumemu-<version>-macos-arm64.dmg: plumemu.app
# (Apple Silicon only) in a disk image with a shortcut to /Applications.
#
#   tools/macos/make-dmg.sh <build dir> <version> [output dir]
#
# SDL_GetBasePath() is the bundle's Contents/Resources, so that is where plumemu finds
# what it looks for beside itself on the other systems: models/, soundfonts/ and
# libpdfium.dylib. SDL2 is linked in statically. The app is signed ad hoc (no Apple
# Developer account): macOS asks to confirm the first time it is opened, see
# docs/macos.md.
set -euo pipefail

build=${1:?usage: make-dmg.sh <build dir> <version> [output dir]}
version=${2:?usage: make-dmg.sh <build dir> <version> [output dir]}
out=${3:-.}
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)   # app/
repo=$(cd "$root/.." && pwd)
build=$(cd "$build" && pwd)
mkdir -p "$out"
out=$(cd "$out" && pwd)

PDFIUM_BUILD=${PDFIUM_BUILD:-8138}
GENERALUSER_COMMIT=${GENERALUSER_COMMIT:-main}
# Bundle versions must be dotted numbers: 0.0.1-alpha becomes 0.0.1.
short=$(echo "$version" | sed -E 's/^([0-9]+(\.[0-9]+){0,2}).*/\1/')

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
app=$work/dmg/plumemu.app
mkdir -p "$app/Contents/MacOS" "$app/Contents/Resources"
res=$app/Contents/Resources

install -m 755 "$build/plumemu" "$app/Contents/MacOS/plumemu"
cp -r "$build/models" "$res/models"
cp "$repo/LICENSE" "$res/LICENSE.txt"
shine=$build/_deps/shine-src/COPYING
[[ -f "$shine" ]] || shine=$build/../_deps/shine-src/COPYING
cp "$shine" "$res/shine-LICENSE.txt"
cp "$repo/msx/bios/LICENSE-C-BIOS.txt" "$res/C-BIOS-LICENSE.txt"

# The synthesizer's SoundFont (GeneralUser GS, with its license).
mkdir -p "$res/soundfonts"
gu="https://raw.githubusercontent.com/mrbumpy409/GeneralUser-GS/$GENERALUSER_COMMIT"
curl -sSfL -o "$res/soundfonts/GeneralUser-GS.sf2" "$gu/GeneralUser-GS.sf2"
curl -sSfL -o "$res/soundfonts/GeneralUser-GS-LICENSE.txt" "$gu/documentation/LICENSE.txt"

# PDFium, for the games' manuals in the 3D view.
curl -sSfL -o "$work/pdfium.tgz" \
  "https://github.com/bblanchon/pdfium-binaries/releases/download/chromium/$PDFIUM_BUILD/pdfium-mac-arm64.tgz"
if [[ -n "${PDFIUM_MAC_SHA256:-}" ]]; then
  echo "$PDFIUM_MAC_SHA256  $work/pdfium.tgz" | shasum -a 256 -c -
fi
mkdir -p "$work/pdfium"
tar -xzf "$work/pdfium.tgz" -C "$work/pdfium"
install -m 755 "$work/pdfium/lib/libpdfium.dylib" "$res/libpdfium.dylib"
mkdir -p "$res/pdfium-licenses"
cp "$work/pdfium/LICENSE" "$res/pdfium-licenses/pdfium-LICENSE.txt"
cp "$work/pdfium/licenses/"* "$res/pdfium-licenses/"

# The icon: the plum, at every size an .icns holds.
iconset=$work/plumemu.iconset
mkdir -p "$iconset"
src=$root/src/frontend/assets/icon.png
for s in 16 32 128 256 512; do
  sips -z $s $s "$src" --out "$iconset/icon_${s}x${s}.png" >/dev/null
  sips -z $((s * 2)) $((s * 2)) "$src" --out "$iconset/icon_${s}x${s}@2x.png" >/dev/null
done
iconutil -c icns "$iconset" -o "$res/plumemu.icns"

cat > "$app/Contents/Info.plist" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
  <key>CFBundleName</key><string>plumemu</string>
  <key>CFBundleDisplayName</key><string>plumemu</string>
  <key>CFBundleIdentifier</key><string>io.github.cochimbo.plumemu</string>
  <key>CFBundleExecutable</key><string>plumemu</string>
  <key>CFBundleIconFile</key><string>plumemu</string>
  <key>CFBundlePackageType</key><string>APPL</string>
  <key>CFBundleVersion</key><string>$short</string>
  <key>CFBundleShortVersionString</key><string>$short</string>
  <key>LSMinimumSystemVersion</key><string>11.0</string>
  <key>LSApplicationCategoryType</key><string>public.app-category.games</string>
  <key>NSHighResolutionCapable</key><true/>
  <key>NSSupportsAutomaticGraphicsSwitching</key><true/>
</dict>
</plist>
PLIST

# Ad-hoc signature (Apple Silicon refuses unsigned code), the library first.
codesign --force --sign - "$res/libpdfium.dylib"
codesign --force --sign - "$app"
codesign --verify --verbose=2 "$app"

ln -s /Applications "$work/dmg/Applications"
dmg=$out/plumemu-$version-macos-arm64.dmg
rm -f "$dmg"
hdiutil create -volname "plumemu" -srcfolder "$work/dmg" -ov -format UDZO "$dmg"
echo "$dmg"
