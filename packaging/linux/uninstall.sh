#!/bin/sh
# Removes the files listed in PREFIX/share/aer/MANIFEST (written by install.sh) and nothing else.
# Your configuration (~/.config/aer) is kept.
set -eu
prefix=${1:-"$HOME/.local"}
manifest="$prefix/share/aer/MANIFEST"
[ -f "$manifest" ] || { echo "uninstall.sh: no aer install found in $prefix" >&2; exit 1; }
while IFS= read -r f; do
    case $f in "$prefix"/*|"$HOME"/.terminfo/*) [ "$f" = "$manifest" ] || rm -f "$f";; *) echo "skipped: $f" >&2;; esac
done < "$manifest"
rm -f "$manifest"
for d in "$prefix/share/aer" "$prefix/share/doc/aer" "$HOME/.terminfo/a" "$HOME/.terminfo"; do rmdir "$d" 2>/dev/null || true; done
command -v update-desktop-database >/dev/null 2>&1 && update-desktop-database -q "$prefix/share/applications" 2>/dev/null || true
echo "aer removed from $prefix (configuration in ~/.config/aer kept)"
