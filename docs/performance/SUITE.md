# Primary benchmark suite (v1, frozen 2026-12-05)

Defined before the M3 optimisation loop. Changes require a new suite version; results across
versions are not compared.

## Core throughput (in-process, `bench_core`)
Workloads from `tools/bench/gen_suite.py OUT 32` (32 MiB each, deterministic, CRLF line ends as
a PTY with ONLCR delivers them). SHA-256: `docs/benchmarks/m3/suite-v1.sha256`.

| Workload | Models | Tuning use |
|---|---|---|
| ascii | `cat` of source/logs | primary |
| sgr | colourful compiler/ls/git output (256-colour + truecolour) | primary |
| unicode | non-Latin scripts, CJK wide, emoji, combining marks | primary |
| scroll | TUI redraw: scroll regions, cursor addressing, erase | primary |
| mixed | M0 mix (kept for continuity with M0/M1 numbers) | primary |
| holdout | log lines with tabs and colours | **validation only, never used to choose a change** |

Configuration: 120×40, 8 MiB scrollback budget, Release, 64 KiB feed chunks.

## Statistics and acceptance (`tools/bench/ab.py`)
- Interleaved, order-randomised rounds (default 15–21) of BASE and CAND; one warm-up each.
- Reported per workload: median, mean, stdev, p95, median ratio with a 95 % bootstrap CI
  (10 000 resamples) and a paired two-sided sign test with Holm correction across workloads.
- **Accept** a change only if, for at least one primary workload, it is Holm-significant and the
  CI lower bound exceeds 1.05 (minimum meaningful effect 5 %), and no workload is a significant
  regression (CI upper bound < 1). Otherwise revert and log it in EXPERIMENTS.md.
- Machine state is recorded with every run (`tools/aer-env.sh`). The governor is `powersave` and
  cannot be changed without sudo; absolute numbers are therefore conservative and noisy, and
  only interleaved A/B ratios are used for decisions.

## Hybrid CPU placement (measured, `docs/benchmarks/m3/render-core-types.txt`)
The Core Ultra 9 285H has 6 P-cores (CPUs 0–5), 8 E-cores (6–13) and 2 low-power E-cores
(14–15). The same warm render takes 0.32 ms (P), 0.45 ms (E) and 1.53 ms (LP-E). Unpinned
processes that slept are often placed on E-cores. Rules: decisions use interleaved A/B ratios
(placement noise is random across arms); absolute numbers state whether they were pinned; for
low-variance diagnostics pin with `taskset -c 0-5`; competitor comparisons run unpinned (the user's
real condition) unless both sides are pinned identically.

## End-to-end and competitor metrics
Startup to first frame, idle PSS, `cat`-in-window drain time, and input latency against kitty
(installed), with foot/Alacritty/Ghostty/st/WezTerm/zt pending installation (STATUS blockers).
Method: `docs/benchmarks/METHODOLOGY.md`.
