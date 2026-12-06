---
name: nt-optimize
description: Continuous optimisation loop for a C hot path - profile, hypothesise, change one thing, verify, A/B, accept or revert, log.
---
Loop (one change per iteration; log each in `docs/performance/EXPERIMENTS.md` as E<n>, ACCEPTED or REJECTED):
1. Baseline: the last accepted commit. Build Release with `-g` in a separate dir (`build/rel-clang-g`).
2. Find the largest measured cost. Without perf access (`perf_event_paranoid` > 2), use
   `valgrind --tool=callgrind [--cache-sim=yes] --callgrind-out-file=$SCRATCH/cg.out BIN ARGS` then
   `callgrind_annotate --auto=yes $SCRATCH/cg.out | grep -E "^ *[0-9][0-9,]{7,} " | sort -rn | head -30` (line level).
   For the GUI, use `AIR_TRACE_STARTUP=1` phase/stat output before profiling.
   With perf: `perf stat -e cycles,instructions,branch-misses,cache-misses` and `perf record -g`.
3. State the cost model: instructions per byte/line, allocations, memory traffic, and the hypothesis with its expected gain.
4. Implement the smallest change. Prefer removing work, then allocation and layout changes, before SIMD (SSE2 needs no dispatch on x86-64; anything newer needs runtime dispatch plus a scalar fallback). Never `-march=native` in a shipped build.
5. Verify equivalence: exhaustive over the input domain where it is small (see the wcwidth test), otherwise a differential test against the old code or a model-based invariant test. Mutation-test new invariant tests (seed one bug and confirm it fails).
6. Gates: `for cc in gcc clang; do for m in debug sanitize; do CC=$cc tools/air-check.sh $m; done; done`; core/parser changes also get `build/fuzz/src/core/fuzz_term -max_total_time=60 $SCRATCH/corpus` (configure with `-DAIR_FUZZ=ON`, clang). Threaded code: a TSan build (`-fsanitize=thread`) exercising the path.
7. A/B with the nt-benchmark skill. Accept only under the SUITE.md rule; otherwise revert with `git checkout -- <files>` (only files this experiment changed) and log REJECTED with the data and your interpretation.
8. Commit only the experiment's files plus raw data in `docs/benchmarks/m3/` and the log entry; update STATUS.
9. Re-profile and pick the next bottleneck. If two consecutive experiments on the same bottleneck are rejected, stop micro-tuning it and write down an alternative design (layout, algorithm, architecture) before trying again.

Stop conditions: the target metric is no longer the largest cost; the gain is bounded by an external limit (kernel PTY relay ceiling, compositor configure latency), so record the bound with its evidence; or the change would weaken correctness or security (never accept).
