#!/usr/bin/env bash
# Idle cost: CPU time and wakeups (context switches) of the terminal process while its child
# sleeps. Usage: tools/bench/idle.sh OUT.txt AIR_BIN [SECONDS]
# One terminal at a time; SETTLE s settle (default 16: past air 10 s and kitty 15 s cursor-blink
# stop timeouts), then SECONDS sampled.
# CPU = utime+stime ticks (USER_HZ), wakeups = voluntary+involuntary switches, both summed over
# all threads (/proc/PID/task/*). Threads that exited during the window are not counted.
set -u
out=${1:?out}; air=${2:?air binary}; secs=${3:-30}
hz=$(getconf CLK_TCK)
: > "$out"
sample() { # pid -> "ticks switches"
  local t s
  t=$(cat /proc/$1/task/*/stat 2>/dev/null | awk '{s+=$14+$15} END{print s}')
  s=$(cat /proc/$1/task/*/status 2>/dev/null | awk '/ctxt_switches/{s+=$2} END{print s}')
  echo "$t $s"
}
run() { # name, then argv
  local name=$1; shift
  "$@" >/dev/null 2>&1 &
  local launcher=$!
  sleep "${SETTLE:-16}"
  local pid
  case $name in
    air) pid=$launcher ;;
    kitty) pid=$(pgrep -n -x kitty) ;;
  esac
  read -r t0 s0 < <(sample "$pid")
  sleep "$secs"
  read -r t1 s1 < <(sample "$pid")
  echo "$name pid=$pid seconds=$secs cpu_ticks=$((t1 - t0)) (HZ=$hz) cpu_pct=$(echo "scale=3; 100*($t1-$t0)/$hz/$secs" | bc) wakeups=$((s1 - s0)) wakeups_per_s=$(echo "scale=2; ($s1-$s0)/$secs" | bc)" | tee -a "$out"
  kill "$pid" 2>/dev/null; wait "$launcher" 2>/dev/null
  sleep 1
}
run air "$air" -e sh -c "sleep $((secs + 30))"
command -v kitty >/dev/null && run kitty kitty --config NONE -o confirm_os_window_close=0 sh -c "sleep $((secs + 30))"
