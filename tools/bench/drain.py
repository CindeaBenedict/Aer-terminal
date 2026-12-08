#!/usr/bin/env python3
"""In-window output throughput: time for `cat W` to drain inside each terminal, measured by the
child shell (wall clock around cat; the terminal must consume the PTY for cat to finish).
Usage: python3 -I tools/bench/drain.py OUT.json AER_BIN WORKLOAD... [--runs N] [--terms aer,kitty,foot,alacritty,st,xterm,ghostty,zt]

Matched settings: 100x30 cells, font family "monospace" at 11 pt, scrollback ~ 8 MiB
(kitty: scrollback_lines 10000; aer: 8 MiB byte budget), no user config for kitty (--config NONE).
Rounds interleave terminals in random order. A cat drain time is a lower bound on processing;
terminals that coalesce rendering (all tested ones do) may render fewer intermediate frames."""
import json
import os
import random
import statistics as st
import subprocess
import sys
import tempfile
import time

args = sys.argv[1:]
runs, terms = 10, ["aer", "kitty"]
if "--runs" in args:
    i = args.index("--runs"); runs = int(args[i + 1]); del args[i:i + 2]
if "--terms" in args:
    i = args.index("--terms"); terms = args[i + 1].split(","); del args[i:i + 2]
out, aer, workloads = args[0], args[1], args[2:]
rng = random.Random(11)
# The child times cat. BSD date (macOS) has no %N: zsh's EPOCHREALTIME is a builtin, no fork.
if sys.platform == "darwin":
    SHELL = "zsh"
    TIMED = ('zmodload zsh/datetime; t0=$EPOCHREALTIME; cat "{w}"; t1=$EPOCHREALTIME; '
             'printf "%d\\n" $(( (t1 - t0) * 1e9 )) > "{res}"')
else:
    SHELL = "sh"
    TIMED = 't0=$(date +%s%N); cat "{w}"; t1=$(date +%s%N); echo $((t1-t0)) > "{res}"'


def argv(term, script):
    cmd = [SHELL, "-c", script]
    if term == "aer":
        return [aer, "-e", *cmd]
    if term == "kitty":
        return ["kitty", "--config", "NONE", "-o", "font_family=monospace", "-o", "font_size=11",
                "-o", "initial_window_width=100c", "-o", "initial_window_height=30c",
                "-o", "remember_window_size=no", "-o", "scrollback_lines=10000",
                "-o", "confirm_os_window_close=0", *cmd]
    if term == "zt":  # compile-time config: 80x24, built-in 8x16 bitmap font, 10000 lines, 120 fps cap
        return [os.environ["ZT_BIN"], "-e", *cmd]
    # Matched settings for the rest: monospace 11 pt, 100x30 cells, 10000 lines of scrollback where
    # the terminal has scrollback (st has none by design), no user config.
    if term == "foot":
        return ["foot", "--config=/dev/null", "-o", "font=monospace:size=11", "-o", "scrollback.lines=10000",
                "--window-size-chars=100x30", *cmd]
    if term == "alacritty":
        return ["alacritty", "--config-file", "/dev/null", "-o", 'font.normal.family="monospace"', "-o", "font.size=11",
                "-o", "scrolling.history=10000", "-o", "window.dimensions.columns=100",
                "-o", "window.dimensions.lines=30", "-e", *cmd]
    if term == "st":  # X11 (XWayland)
        return ["st", "-f", "monospace:size=11", "-g", "100x30", "-e", *cmd]
    if term == "xterm":  # X11 (XWayland)
        return ["xterm", "-fa", "monospace", "-fs", "11", "-geometry", "100x30", "-sl", "10000", "-e", *cmd]
    if term == "ghostty":  # bytes-based scrollback: 10000 lines x 100 cols x ~16 B/cell
        return ["ghostty", "--config-default-files=false", "--gtk-single-instance=false", "--font-family=monospace",
                "--font-size=11", "--window-width=100", "--window-height=30", "--scrollback-limit=16000000",
                "--confirm-close-surface=false", "--quit-after-last-window-closed=true", "-e", *cmd]
    raise SystemExit(f"unknown terminal {term}")


def once(term, w):
    with tempfile.NamedTemporaryFile(delete=False) as tf:
        res = tf.name
    script = TIMED.format(w=w, res=res)
    p = subprocess.Popen(argv(term, script), stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    p.wait(timeout=300)
    try:
        ns = int(open(res).read().strip())
    finally:
        os.unlink(res)
    return ns / 1e6


rep = {"runs": runs, "terms": terms, "results": {}}
for w in workloads:
    size = os.path.getsize(w)
    name = os.path.basename(w)
    data = {t: [] for t in terms}
    for t in terms:
        once(t, w)  # warm-up
    for _ in range(runs):
        order = terms[:]
        rng.shuffle(order)
        for t in order:
            data[t].append(once(t, w))
            time.sleep(0.3)
    rep["results"][name] = {"bytes": size, "ms": data}
    for t in terms:
        ms = data[t]
        print(f"{name:8} {t:6} median {st.median(ms):8.1f} ms  ({size / 1048576 / (st.median(ms) / 1000):6.1f} MiB/s)"
              f"  min {min(ms):8.1f}  max {max(ms):8.1f}  sd {st.stdev(ms):6.1f}")
json.dump(rep, open(out, "w"), indent=1)
