#!/usr/bin/env bash
# Startup + idle-memory comparison. Usage: tools/bench/startup.sh OUTDIR [RUNS]
# shell-ready: launch -> `date` executed inside the terminal (child-side timestamp, realtime ns).
# aer first-frame: internal AER_TRACE_STARTUP timestamp of the first committed frame.
# TERMS="aer kitty" limits the set. PSS: smaps_rollup of the terminal's own process(es) after 3 s idle, shell excluded.
set -u
out=${1:?outdir}; runs=${2:-10}
mkdir -p "$out"
AER=${AER:-build/aer-release-clang/src/app/aer}
stamp=$(mktemp -u /tmp/aer-bench-XXXXXX)
now() { date +%s%N; }
launch() { # $1 name, rest: argv prefix that takes a command
  local name=$1; shift
  case $name in
    aer) AER_TRACE_STARTUP=1 "$AER" -e "$@" 2>"$stamp.err" & ;;
    kitty) kitty --detach=no -o confirm_os_window_close=0 "$@" >/dev/null 2>&1 & ;;
    gnome-terminal) gnome-terminal --wait -- "$@" >/dev/null 2>&1 & ;;
    ptyxis) ptyxis --new-window -x "$(printf '%q ' "$@")" >/dev/null 2>&1 & ;;
  esac
}
pss_of() { awk '/^Pss:/{s+=$2} END{print s+0}' /proc/$1/smaps_rollup 2>/dev/null; }
for term in ${TERMS:-aer kitty gnome-terminal ptyxis}; do
  command -v "${term/aer/$AER}" >/dev/null 2>&1 || [ "$term" = aer ] || { echo "$term missing" >&2; continue; }
  : > "$out/$term-ready-ms.txt"
  for i in $(seq "$runs"); do
    rm -f "$stamp"
    t0=$(now)
    launch "$term" sh -c "date +%s%N > $stamp; sleep 0.3"
    for _ in $(seq 400); do [ -s "$stamp" ] && break; sleep 0.01; done
    t1=$(cat "$stamp" 2>/dev/null || echo 0)
    [ "$t1" != 0 ] && echo "scale=2; ($t1-$t0)/1000000" | bc >> "$out/$term-ready-ms.txt"
    if [ $term = aer ]; then
      wait
      ff=$(awk '/first-frame-realtime-ns/{print $3}' "$stamp.err")
      [ -n "$ff" ] && echo "scale=2; ($ff-$t0)/1000000" | bc >> "$out/aer-first-frame-ms.txt"
    fi
    sleep 1
  done
  # Idle memory: one instance running `sleep 20`.
  launch "$term" sh -c "sleep 20"
  sleep 4
  case $term in
    aer) pids=$(pgrep -n -f "$AER -e sh -c sleep 20") ;;
    kitty) pids=$(pgrep -n -x kitty) ;;
    gnome-terminal) pids=$(pgrep -f /gnome-terminal-server) ;;
    ptyxis) pids=$(pgrep -x ptyxis-agent; pgrep -x ptyxis) ;;
  esac
  total=0
  for p in $pids; do kb=$(pss_of "$p"); total=$((total + kb)); echo "$term pid $p $(cat /proc/$p/comm) pss_kb=$kb" >> "$out/pss.txt"; done
  echo "$term total_pss_kb=$total" >> "$out/pss.txt"
  sleep 17
done
rm -f "$stamp" "$stamp.err"
