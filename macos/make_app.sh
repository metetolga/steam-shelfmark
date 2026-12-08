#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Build Shelfmark.app (universal: Apple Silicon + Intel) and a zip of it.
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

swift build -c release --arch arm64 --arch x86_64 --product Shelfmark
bin="$(swift build -c release --arch arm64 --arch x86_64 --show-bin-path)/Shelfmark"

rm -rf "$app" "$zip"
mkdir -p "$app/Contents/MacOS" "$app/Contents/Resources"
cp "$bin" "$app/Contents/MacOS/Shelfmark"
sed "s/@VERSION@/$version/g" macos/Info.plist.in > "$app/Contents/Info.plist"
plutil -lint -s "$app/Contents/Info.plist"
cp LICENSE "$app/Contents/Resources/LICENSE"

# Ad-hoc signature: required for arm64 code and keeps the bundle's files
# sealed (codesign --verify fails if anything inside changes).
codesign --force --sign - "$app"
codesign --verify --strict "$app"

# ditto keeps the bundle's metadata and signature intact (plain zip may not).
ditto -c -k --keepParent "$app" "$zip"
echo "built $app ($(lipo -archs "$app/Contents/MacOS/Shelfmark"), version $version)"
echo "zip   $zip"
