---
name: nt-benchmark
description: Measure terminal performance reproducibly (core A/B, startup A/B, in-window drain, idle, PSS) and compare against competitors with statistics.
---
Rules: one measurement at a time (no concurrent builds/benchmarks); record `tools/air-env.sh` output; compare correctness before speed; store raw output under `docs/benchmarks/<milestone>/`; summarise in `docs/performance/` with the exact command; never report a run you discarded without saying so.

Workloads (suite v1, frozen): `python3 -I tools/bench/gen_suite.py $SCRATCH/suite 32` then
`(cd $SCRATCH/suite && sha256sum *) | diff - docs/benchmarks/m3/suite-v1.sha256` must be empty. `holdout` is validation only.

Commands (Release clang build: `CC=clang cmake -S . -B build/rel-clang -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build/rel-clang`):
- Core throughput A/B: build BASE from the base commit with `git archive <commit> | tar -x -C $SCRATCH/base` (never stash user work), then
  `python3 -I tools/bench/ab.py BASE/bench_core CAND/bench_core OUT.json $SCRATCH/suite/{ascii,sgr,unicode,scroll,mixed,holdout} --runs 15`
- Startup A/B (launch → first committed frame): `python3 -I tools/bench/startup_ab.py BASE/nt CAND/nt OUT.json --runs 30`
- Phase breakdown: `AIR_TRACE_STARTUP=1 build/rel-clang/src/app/air -e sh -c 'sleep 1'` (also prints frames/render/pump totals and output→commit latency percentiles at exit)
- In-window drain vs competitors: `python3 -I tools/bench/drain.py OUT.json build/rel-clang/src/app/air $SCRATCH/suite/ascii ... --runs 7 [--terms nt,kitty]`
- Startup + idle PSS vs installed terminals: `NT=build/rel-clang/src/app/air tools/bench/startup.sh OUTDIR 10`
- Idle CPU/wakeups: `tools/bench/idle.sh OUT.txt build/rel-clang/src/app/air 30`

Acceptance (see `docs/performance/SUITE.md`): an optimisation is accepted only if at least one primary workload is Holm-significant with 95 % CI lower bound > 1.05 and no workload regresses (CI upper bound < 1). A competitor comparison is "won" only with non-overlapping CIs or a Holm-significant test; otherwise report a tie or loss. Add every comparison to `docs/performance/COMPETITIVE.md` with versions, configuration and caveats (unequal features, GPU memory not counted, focus/occlusion).

Failure handling: when background load is visible (`uptime`, `ps -eo pcpu,comm --sort=-pcpu | head`), keep only interleaved ratios and say that absolute numbers are not comparable. Discard runs with an occluded window (frame count < expected) and keep them in the raw file, marked. If a competitor is not installed, record it as not measured (never estimate it from published claims) and add it to the STATUS blockers.
