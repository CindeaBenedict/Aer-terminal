#!/usr/bin/env bash
# Read-only environment inventory for benchmark/test reports. Installs nothing, reads no secrets.
set -u
v() { command -v "$1" >/dev/null 2>&1 && "$@" 2>&1 | head -1 || echo MISSING; }
echo "date: $(date -u +%FT%TZ)"
echo "kernel: $(uname -srm)"
echo "os: $(. /etc/os-release; echo "$PRETTY_NAME")"
echo "cpu: $(lscpu | sed -n 's/^Model name: *//p') ($(nproc) cpus)"
echo "governor: $(cat /sys/devices/system/cpu/cpu0/cpufreq/scaling_governor 2>/dev/null || echo unknown)"
echo "mem: $(free -h | awk '/^Mem:/{print $2}')"
echo "perf_event_paranoid: $(cat /proc/sys/kernel/perf_event_paranoid 2>/dev/null)"
lspci 2>/dev/null | grep -Ei 'vga|3d|display' | sed 's/^/gpu: /'
echo "session: ${XDG_SESSION_TYPE:-?} wayland=${WAYLAND_DISPLAY:-none} x11=${DISPLAY:-none} desktop=${XDG_CURRENT_DESKTOP:-?}"
for t in gcc clang cmake ninja gdb valgrind perf heaptrack hyperfine clang-tidy cppcheck wayland-scanner afl-fuzz; do
  printf 'tool %-16s %s\n' "$t" "$(v "$t" --version)"; done
for p in wayland-client wayland-cursor wayland-protocols xkbcommon freetype2 fontconfig harfbuzz pixman-1 utf8proc xcb; do
  printf 'pkg  %-16s %s\n' "$p" "$(pkg-config --modversion "$p" 2>/dev/null || echo 'MISSING (dev files)')"; done
for t in foot st alacritty kitty ghostty wezterm gnome-terminal ptyxis xterm vttest tmux; do
  printf 'term %-16s %s\n' "$t" "$(command -v "$t" >/dev/null && echo present || echo MISSING)"; done
echo "font monospace: $(fc-match monospace 2>/dev/null)"
