# Benchmark methodology (M0 draft)

## Rules
One measurement at a time; no concurrent builds. Record `tools/nt-env.sh` output with every run. Note governor (currently `powersave`; results are noisy and not comparable to `performance` runs). Same font (JetBrainsMono Nerd Font via `fc-match monospace`), size, window geometry (target 120×40 cells), scrollback budget, shell (`/bin/sh -c` workloads, not interactive rc files), compositor (GNOME Shell 50.1 Wayland). Compare correctness before speed. Store raw JSON/CSV under `docs/benchmarks/<milestone>/` with the exact command.

## Metrics and how
| Metric | Method | Available now? |
|---|---|---|
| Parser/grid throughput | in-process harness feeding `gen_workload.py` output into `nt_core`, MiB/s, 15+ runs | after M1.1 |
| PTY ceiling | `hyperfine -N` of `script -q -c 'cat W' /dev/null` | **yes — measured** |
| Full output throughput (pty+parse+render) | time to drain `cat W` inside each terminal, measured by the child (`date +%s%N` before/after) | needs our window; competitors possible |
| Cold/warm startup to first frame | `WAYLAND_DEBUG`-free timestamp: launch → first `wl_surface.commit` with content (our build instruments this; competitors measured to shell-ready via child-side timestamp) | after M1.3 |
| PSS/RSS | `/proc/<pid>/smaps_rollup` after idle 2 s, core process only; child shell reported separately | after M1.3 |
| Input latency p50/p95/p99 | internal: key event receipt → frame commit timestamps; external (camera/typometer) not available | after M1.3 |
| CPU while idle | `pidstat`/`/proc/<pid>/stat` over 60 s; expect ~0 wakeups | after M1.3 |
| Footprint | stripped binary size, `ldd` deps | after M1.1 |

`perf` is installed but `kernel.perf_event_paranoid=4` blocks profiling without an owner-approved sysctl change; use valgrind/callgrind and heaptrack meanwhile.

## M0 baseline (actual)
Workload: `gen_workload.py OUT 64` (seed 20261205; 64 MiB; sha256 in `m0/workload.sha256`). Raw: `m0/pty-ceiling.json`, env: `m0/environment.txt`.
```
hyperfine -N --warmup 2 --runs 15 --export-json docs/benchmarks/m0/pty-ceiling.json "cat W" "script -q -E never -c 'cat W' /dev/null"
```
| Case | mean ± σ | min…max |
|---|---|---|
| `cat` to /dev/null | 8.1 ± 0.9 ms | 5.8…9.6 ms |
| through PTY via `script` | 386.3 ± 26.5 ms (~166 MiB/s) | 347…428 ms |

Interpretation: ~166 MiB/s is an approximate kernel PTY + relay ceiling on this machine under `powersave`; a terminal cannot exceed what its PTY read path delivers. It is not a terminal benchmark. No competitor numbers were measured in M0 (GUI startup measurement needs the instrumented method above).
