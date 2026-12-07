#!/bin/sh
# Installs aer from this release folder. Default: per user (~/.local, no root needed).
#   ./install.sh                 per-user install into ~/.local
#   sudo ./install.sh /usr/local system-wide install
# Every installed file is listed in PREFIX/share/aer/MANIFEST; ./uninstall.sh removes exactly those.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
prefix=${1:-"$HOME/.local"}
case $prefix in /*) ;; *) echo "install.sh: PREFIX must be an absolute path" >&2; exit 2;; esac
if [ "$(id -u)" -eq 0 ]; then tdir="$prefix/share/terminfo"; else tdir="$HOME/.terminfo"; fi
manifest="$prefix/share/aer/MANIFEST"
mkdir -p "$prefix/share/aer"
: > "$manifest.new"
put() { # put SRC DEST MODE
    mkdir -p "$(dirname "$2")"
    cp "$1" "$2.aer-new" && chmod "$3" "$2.aer-new" && mv -f "$2.aer-new" "$2"
    echo "$2" >> "$manifest.new"
}
put "$here/bin/aer" "$prefix/bin/aer" 755
sed "s#^Exec=aer\$#Exec=$prefix/bin/aer#" "$here/share/applications/dev.aer.terminal.desktop" > "$here/.desktop.tmp"
put "$here/.desktop.tmp" "$prefix/share/applications/dev.aer.terminal.desktop" 644
rm -f "$here/.desktop.tmp"
for f in "$here"/share/icons/hicolor/*/apps/dev.aer.terminal.png; do
    put "$f" "$prefix/share/icons/hicolor/${f#"$here/share/icons/hicolor/"}" 644
done
put "$here/share/terminfo/a/aer" "$tdir/a/aer" 644
for f in "$here"/share/aer/shell-integration/aer.*; do
    put "$f" "$prefix/share/aer/shell-integration/${f##*/}" 644
done
for d in LICENSE THIRD_PARTY_NOTICES.md README.md RELEASE_NOTES.md; do
    [ -f "$here/$d" ] && put "$here/$d" "$prefix/share/doc/aer/$d" 644
done
echo "$manifest" >> "$manifest.new"
mv -f "$manifest.new" "$manifest"
command -v update-desktop-database >/dev/null 2>&1 && update-desktop-database -q "$prefix/share/applications" 2>/dev/null || true
command -v gtk-update-icon-cache >/dev/null 2>&1 && gtk-update-icon-cache -q -t "$prefix/share/icons/hicolor" 2>/dev/null || true
echo "aer installed to $prefix/bin/aer"
case ":$PATH:" in *":$prefix/bin:"*) ;; *) echo "note: $prefix/bin is not on your PATH";; esac
