#!/usr/bin/env bash
# Builds the Linux release and writes, under build/dist/linux/:
#   aer-VERSION-x86_64-linux.tar.gz  portable folder with install.sh / uninstall.sh
#   aer_VERSION_amd64.deb            Debian/Ubuntu package (installs to /usr)
#   SHA256SUMS
# Generic x86-64 code only (no -march=native). Needs gcc, cmake, ninja, tic, dpkg-deb.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/../.."
ver=$(sed -n 's/^project(aer VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)
out=build/dist/linux; b=$out/build; name="aer-$ver-x86_64-linux"
rm -rf "$out"; mkdir -p "$out"
CC="${CC:-gcc}" cmake -S . -B "$b" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr \
  -DAER_WERROR=ON >/dev/null
cmake --build "$b" >/dev/null
ctest --test-dir "$b" --no-tests=error >/dev/null
DESTDIR="$PWD/$out/stage" cmake --install "$b" --strip >/dev/null
s=$out/stage/usr
python3 -I packaging/common/notices.py /usr/share/wayland-protocols "$out/THIRD_PARTY_NOTICES.md"

# Portable folder.
p=$out/$name; mkdir -p "$p"
cp -r "$s/bin" "$s/share" "$p/"
cp packaging/linux/install.sh packaging/linux/uninstall.sh LICENSE "$out/THIRD_PARTY_NOTICES.md" "$p/"
for f in README.md RELEASE_NOTES.md; do [ -f "docs/release/$f" ] && cp "docs/release/$f" "$p/"; done
tar -C "$out" --owner=0 --group=0 --numeric-owner --sort=name --mtime='2026-01-01 00:00Z' -czf "$out/$name.tar.gz" "$name"

# Debian package.
d=$out/deb; mkdir -p "$d/DEBIAN" "$d/usr/share/doc/aer"
cp -r "$s/bin" "$s/share" "$d/usr/"
cp LICENSE "$out/THIRD_PARTY_NOTICES.md" "$d/usr/share/doc/aer/"
size=$(du -sk "$d/usr" | cut -f1)
glibc=$(objdump -T "$s/bin/aer" | grep -oE 'GLIBC_[0-9.]+' | sed 's/GLIBC_//' | sort -Vu | tail -1)
cat > "$d/DEBIAN/control" <<CTL
Package: aer
Version: $ver
Architecture: amd64
Maintainer: aer <noreply@aer.invalid>
Installed-Size: $size
Depends: libc6 (>= $glibc), libfontconfig1, libfreetype6, libwayland-client0, libxkbcommon0
Section: x11
Priority: optional
Description: fast, minimal native Wayland terminal
 aer is a small native terminal for Linux written in C17: Wayland, CPU rendering,
 tabs, splits and tiling layouts, settings tab, no runtime services.
CTL
dpkg-deb --root-owner-group -Zxz --build "$d" "$out/aer_${ver}_amd64.deb" >/dev/null
(cd "$out" && sha256sum "$name.tar.gz" "aer_${ver}_amd64.deb" > SHA256SUMS)
echo "version $ver, needs glibc >= $glibc"; ls -l "$out"/*.tar.gz "$out"/*.deb; cat "$out/SHA256SUMS"
