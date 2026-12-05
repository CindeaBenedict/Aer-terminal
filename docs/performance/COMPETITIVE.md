# Competitive results database

Every row cites raw data. Machine: Core Ultra 9 285H (6P+8E+2LPE), governor powersave, GNOME
Shell 50.1 Wayland, scale 1.25, 30 GiB RAM, Ubuntu 26.04 (`docs/benchmarks/m3/env.txt`).
A metric is "won" only with non-overlapping 95 % CIs or Holm-significant tests; anything else is
reported as a tie or loss. No row is a general "fastest" claim.

## Competitors
| Terminal | Version | Status | Config used |
|---|---|---|---|
| kitty | 0.45.0 (distro package) | measured | `--config NONE` + overrides listed per test (no user config) |
| GNOME Terminal | 3.58 | startup/PSS only (M1) | defaults |
| Ptyxis | 50.1 | startup/PSS only (M1) | defaults |
| foot, Alacritty, Ghostty, st, WezTerm, zt, xterm | — | **not measured**: not installed; building them needs meson / cargo / zig / pixman / X11 / EGL dev packages, which require owner approval (STATUS blockers) | — |

## In-window output throughput (`tools/bench/drain.py`, 2026-12-05)
Child-side wall time of `cat W` (32 MiB, suite v1) inside the terminal; 7 interleaved rounds +
1 warm-up. Both 100×30 cells, family `monospace` 11 pt, scrollback ≈ 8 MiB (nt: 8 MiB budget;
kitty: `scrollback_lines=10000`). nt build at commit after E5, Release clang.
Raw: `docs/benchmarks/m3/drain-nt-vs-kitty-32mib.json`.

| Workload | nt median | kitty median | time ratio nt/kitty [95 % CI] | Result |
|---|---|---|---|---|
| ascii | 333.7 ms (95.9 MiB/s) | 575.6 ms (55.6 MiB/s) | 0.580 [0.513, 0.621] | nt faster |
| sgr | 280.0 ms (114.3 MiB/s) | 483.3 ms (66.2 MiB/s) | 0.579 [0.535, 0.626] | nt faster |
| unicode | 364.6 ms (87.8 MiB/s) | 641.1 ms (49.9 MiB/s) | 0.569 [0.525, 0.619] | nt faster |
| scroll | 253.8 ms (126.1 MiB/s) | 465.3 ms (68.8 MiB/s) | 0.545 [0.504, 0.564] | nt faster |

All 7 nt runs beat all 7 kitty runs in every workload (exact Mann-Whitney p ≈ 0.0006 each,
Holm-significant across 4). Caveats: kitty renders on the GPU with default repaint/input delays;
nt renders on the CPU. A drain time measures how fast the terminal consumes output, not how many
intermediate frames it shows (both coalesce). Not equal features: kitty has ligatures/shaping;
nt has no shaping yet (M2); the first `unicode` row above predates nt's combining-mark support
(nt dropped marks then) and is superseded by the matched re-run below.

### Re-run with combining marks rendered by both (after E6 + marks, `drain-nt-vs-kitty-marks.json`)
| Workload | nt median | kitty median | time ratio [95 % CI] | Result |
|---|---|---|---|---|
| unicode | 309.2 ms | 611.4 ms | 0.506 [0.473, 0.538] | nt faster |
| ascii | 295.9 ms | 536.9 ms | 0.551 [0.500, 0.587] | nt faster |

## Startup and idle memory
- M1 (`docs/benchmarks/m1/RESULTS.md`): launch → command executed: nt 31.5 ms, Ptyxis 147 ms,
  GNOME Terminal 606 ms, kitty 612 ms (p50). Idle PSS: nt 6.6 MiB (≈ 2.9 MiB excluding the
  window's shared-memory buffer, which is shared with the compositor), GNOME Terminal 32 MiB,
  kitty 73 MiB (GPU memory not included), Ptyxis 84 MiB.
- M3 (E4+E5): nt launch → first committed frame 45.2 → 18.7 ms median
  (`docs/benchmarks/m3/startup-ab-0{1,2}-*.json`). Competitor first-frame times are not
  observable without compositor tracing; a re-run of the M1 comparison is pending.

### Re-run after M3 (E1–E6 + marks), `tools/bench/startup.sh`, raw `docs/benchmarks/m3/startup-compare/`
10 sequential runs each (p50, min–max), idle PSS ~4 s after launch (shell excluded):
| Terminal | launch → command executed | launch → first frame | idle PSS |
|---|---|---|---|
| nt | 11.6 (11.0–13.3) ms* | 23.1 (18.4–51.3) ms | 4 790 kB (incl. its window buffer share) |
| Ptyxis 50.1 | 144.2 (131.9–177.5) ms | n/a | 77 914 kB (ptyxis + agent) |
| kitty 0.45 | 540.8 (530.2–662.0) ms | n/a | 71 577 kB (+ GPU memory, not measured) |
| GNOME Terminal 3.58 | 588.9 (548.3–648.0) ms | n/a | 26 538 kB (server) |
\* nt starts the shell before its window exists, so its "command executed" precedes its first
frame. The conservative comparison is nt first frame (23.1 ms) against the others' command
executed (≥ 144 ms). Single-run medians, no CI; the gaps are 6× or more, far beyond the run-to-run
spread. The idle PSS stretch target (< 5 MiB) is now met including the window buffer (M1: 6.6 MiB).

## Idle cost (`tools/bench/idle.sh`, raw `docs/benchmarks/m3/idle.txt`)
Steady idle (child `sleep`, 16 s settle past both cursor-blink stop timeouts, 30 s window,
counters summed over all threads): **nt 0 CPU ticks, 0 wakeups; kitty 0 ticks, 0 wakeups: tie.**
While the cursor blinks (first 10 s after activity in nt, 15 s in kitty) both wake per blink
toggle; focus at launch is not controllable on GNOME (focus-stealing prevention), so the blink phase
is not compared.

## Output-to-display latency (nt only; internal, `docs/benchmarks/m3/output-to-commit-latency.txt`)
Time from reading PTY output to committing the frame that shows it (Wayland `wl_surface.commit`;
the compositor's scan-out adds its own latency, not measured). One line every 20 ms, screen full
(every line scrolls). Visible-window runs (3 × 300): p50 1.00–1.05 ms, p95 1.36–1.50 ms,
p99 16–23 ms. The p99 tail is frame-callback pacing (output arriving while the previous frame is
still in flight waits up to one refresh). No competitor equivalent measured: needs an external
method (camera/typometer or compositor presentation feedback), not available here.

## Open competitive gaps
- No data against the most relevant fast terminals (foot, Alacritty, Ghostty, st). Superiority
  over them is **unknown**, not established.
- Input latency (internal and end-to-end) not yet measured for any terminal.
