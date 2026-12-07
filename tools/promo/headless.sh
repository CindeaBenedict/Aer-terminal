#!/bin/sh
# Run a command against a private headless GNOME Shell: its own D-Bus session, its own Wayland display,
# a virtual monitor (AER_VMON, default 1920x1080), and its own XDG config/data/cache directories, so
# the user's extensions are not loaded and the user's dconf settings are neither read nor written.
# Recordings then get steady frame callbacks, and the desktop is untouched.
# usage: tools/promo/headless.sh CMD [ARGS...]     (the command sees the caller's XDG directories)
if [ -z "$AER_HEADLESS_INNER" ]; then
  iso=${AER_HEADLESS_DIR:-${TMPDIR:-/tmp}/aer-headless-$(id -u)}
  mkdir -p "$iso/config" "$iso/data" "$iso/cache"
  exec env AER_HEADLESS_INNER=1 \
    AER_ORIG_CONFIG="${XDG_CONFIG_HOME:-$HOME/.config}" AER_ORIG_DATA="${XDG_DATA_HOME:-$HOME/.local/share}" \
    AER_ORIG_CACHE="${XDG_CACHE_HOME:-$HOME/.cache}" \
    XDG_CONFIG_HOME="$iso/config" XDG_DATA_HOME="$iso/data" XDG_CACHE_HOME="$iso/cache" \
    dbus-run-session -- "$0" "$@"
fi
d=aer-rec-$$
XDG_SESSION_TYPE=wayland gnome-shell --headless --wayland --no-x11 --virtual-monitor "${AER_VMON:-1920x1080}@60" \
  --wayland-display "$d" >"${AER_SHELL_LOG:-/dev/null}" 2>&1 &
sh_pid=$!
i=0; while [ ! -S "$XDG_RUNTIME_DIR/$d" ] && [ $i -lt 80 ]; do sleep 0.25; i=$((i+1)); done
sleep 3
gdbus call --session --dest org.gnome.Shell --object-path /org/gnome/Shell \
  --method org.freedesktop.DBus.Properties.Set org.gnome.Shell OverviewActive "<false>" >/dev/null
sleep 1
WAYLAND_DISPLAY="$d" XDG_CONFIG_HOME="$AER_ORIG_CONFIG" XDG_DATA_HOME="$AER_ORIG_DATA" XDG_CACHE_HOME="$AER_ORIG_CACHE" "$@"
rc=$?
kill $sh_pid; wait $sh_pid 2>/dev/null
exit $rc
