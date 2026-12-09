#!/usr/bin/env bash
# Builds the macOS (Apple Silicon) release and writes, under build/dist/macos/:
#   aer-VERSION-macos-arm64.dmg   disk image: drag aer.app to Applications
#   aer-VERSION-macos-arm64.zip   the same app, zipped
#   SHA256SUMS
# Signing: ad-hoc by default (testers must allow it once in System Settings > Privacy & Security).
# With a Developer ID, set AER_SIGN_ID="Developer ID Application: NAME (TEAMID)" and, to notarize,
# AER_NOTARY_PROFILE=<profile stored with `xcrun notarytool store-credentials`>.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/../.."
ver=$(sed -n 's/^project(aer VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)
out=build/dist/macos; b=$out/build; name="aer-$ver-macos-arm64"
rm -rf "$out"; mkdir -p "$out"
CC="${CC:-clang}" cmake -S . -B "$b" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_ARCHITECTURES=arm64 \
  -DAER_WERROR=ON >/dev/null
cmake --build "$b" >/dev/null
ctest --test-dir "$b" --no-tests=error >/dev/null
app=$out/stage/aer.app; mkdir -p "$out/stage"
cp -R "$b/src/app/aer.app" "$app"
strip -x "$app/Contents/MacOS/aer" 2>/dev/null # re-signed below
mkdir -p "$app/Contents/Resources"; cp LICENSE THIRD_PARTY_NOTICES.md "$app/Contents/Resources/"
if [ -n "${AER_SIGN_ID:-}" ]; then
  codesign --force --options runtime --timestamp -s "$AER_SIGN_ID" "$app"
else
  codesign --force -s - "$app" # ad-hoc: the bundle id is sealed, so notifications work
fi
codesign --verify --strict "$app"

# Disk image with an Applications shortcut, and a zip of the same app.
ln -s /Applications "$out/stage/Applications"
cp packaging/macos/README.md "$out/stage/README.md"
hdiutil create -quiet -volname "aer $ver" -srcfolder "$out/stage" -fs HFS+ -format UDZO "$out/$name.dmg"
ditto -c -k --keepParent "$app" "$out/$name.zip"
if [ -n "${AER_SIGN_ID:-}" ]; then
  codesign --force --timestamp -s "$AER_SIGN_ID" "$out/$name.dmg"
  if [ -n "${AER_NOTARY_PROFILE:-}" ]; then
    xcrun notarytool submit "$out/$name.dmg" --keychain-profile "$AER_NOTARY_PROFILE" --wait
    xcrun stapler staple "$out/$name.dmg"
  fi
fi
(cd "$out" && shasum -a 256 "$name.dmg" "$name.zip" > SHA256SUMS)
rm -rf "$out/stage"
echo "version $ver"; ls -l "$out"/*.dmg "$out"/*.zip; cat "$out/SHA256SUMS"
