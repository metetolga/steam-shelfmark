#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Build Shelfmark.app (universal: Apple Silicon + Intel), a zip of it, and a
# disk image (.dmg) with the app and an Applications shortcut to drag it onto.
#
#   macos/make_app.sh [out-dir]      # default: dist/
#
# The app is signed ad hoc ("-"), not with an Apple Developer ID, and isn't
# notarized: macOS blocks it on first launch until the user allows it in
# System Settings > Privacy & Security > Open Anyway (see README).
# Needs Xcode (not just the Command Line Tools) and nlohmann-json.
set -eu

cd "$(dirname "$0")/.."
version=$(cat VERSION)
out=${1:-dist}
app="$out/Shelfmark.app"
zip="$out/Shelfmark-$version.zip"
dmg="$out/Shelfmark-$version.dmg"

swift build -c release --arch arm64 --arch x86_64 --product Shelfmark
bin="$(swift build -c release --arch arm64 --arch x86_64 --show-bin-path)/Shelfmark"

rm -rf "$app" "$zip" "$dmg"
mkdir -p "$app/Contents/MacOS" "$app/Contents/Resources"
cp "$bin" "$app/Contents/MacOS/Shelfmark"
sed "s/@VERSION@/$version/g" macos/Info.plist.in > "$app/Contents/Info.plist"
plutil -lint -s "$app/Contents/Info.plist"
cp LICENSE "$app/Contents/Resources/LICENSE"
# Shown in Shelfmark > About Shelfmark; carries the MIT notice of nlohmann/json,
# which is compiled into the binary (header-only), so it must ship with the app.
cp macos/Credits.rtf "$app/Contents/Resources/Credits.rtf"

# The icon: drawn at 1024 px by macos/icon/draw_icon.swift, scaled to every
# size macOS uses, packed into AppIcon.icns (Info.plist: CFBundleIconFile).
stage=$(mktemp -d)
trap 'rm -rf "$stage"' EXIT
swift macos/icon/draw_icon.swift "$stage/icon-1024.png"
iconset="$stage/AppIcon.iconset"
mkdir "$iconset"
for size in 16 32 128 256 512; do
  sips -z $size $size "$stage/icon-1024.png" --out "$iconset/icon_${size}x${size}.png" >/dev/null
  double=$((size * 2))
  sips -z $double $double "$stage/icon-1024.png" --out "$iconset/icon_${size}x${size}@2x.png" >/dev/null
done
iconutil -c icns "$iconset" -o "$app/Contents/Resources/AppIcon.icns"

# Ad-hoc signature: required for arm64 code and keeps the bundle's files
# sealed (codesign --verify fails if anything inside changes).
codesign --force --sign - "$app"
codesign --verify --strict "$app"

# ditto keeps the bundle's metadata and signature intact (plain zip may not).
ditto -c -k --keepParent "$app" "$zip"
# The disk image: Shelfmark.app next to a link to /Applications.
dmgdir="$stage/dmg"
mkdir "$dmgdir"
ditto "$app" "$dmgdir/Shelfmark.app"
ln -s /Applications "$dmgdir/Applications"
hdiutil create -quiet -volname "Shelfmark $version" -srcfolder "$dmgdir" -fs HFS+ -format UDZO -ov "$dmg"
hdiutil verify -quiet "$dmg"

echo "built $app ($(lipo -archs "$app/Contents/MacOS/Shelfmark"), version $version)"
echo "zip   $zip"
echo "dmg   $dmg"
