# Optimisation experiment log

Each entry: hypothesis, change, verification, measurement (raw file), decision. Ratios are
CAND/BASE medians of MiB/s with 95 % bootstrap CI (suite v1, clang 21.1 Release, 15 rounds,
governor powersave). Profiles: callgrind instruction counts on the first 8 MB of a workload.

## E1 — O(1) two-stage wcwidth table — ACCEPTED
- Bottleneck: `nt_wcwidth` 21 % of instructions on `mixed` (binary search over ~500 zero-width
  and ~120 wide ranges per non-ASCII code point: about 2·⌈log2 n⌉ ≈ 18 dependent compares).
- Change: `stage1[cp>>8]` → block, `stage2[block][(cp&255)>>2]` → 2-bit class. 108 distinct
  blocks; tables 4 352 + 6 912 = 11 264 B rodata. Generated from the reviewed range tables
  (`gen_wcwidth_lut.py`) so the source of truth is unchanged.
- Verification: **exhaustive** equivalence with the previous implementation for every value
  0..0x110000 plus out-of-range edges (`test_wcwidth_exhaustive`). It found a real bug in the
  first table generation (7 code points in both tables; the old code gave zero-width precedence).
- Result (`docs/benchmarks/m3/ab-01-wcwidth-lut.json`): unicode 1.219 [1.200, 1.237],
  mixed 1.126 [1.098, 1.144]; ascii/sgr/scroll/holdout no significant change.

## E2 — word-wise trailing-blank trim for scrollback push — ACCEPTED
- Bottleneck: trimming trailing blank cells before a line enters scrollback cost 40 % of all
  instructions on `ascii` (~1 000 instructions per scrolled line, field-by-field per cell).
- Change: an all-zero 16-byte cell is always blank, so zero runs are skipped 4 cells (64 B) per
  iteration with eight 64-bit ORs, then the exact per-cell predicate runs on the remainder.
- Verification: differential test against the per-cell loop on 200 000 random rows of length
  0..67 (`test_row_trim`); ASan/UBSan; 60 s fuzz.
- Result (`ab-02-row-trim.json`): ascii 1.118 [1.095, 1.163]; others +1.4…5 %, below the 5 %
  threshold. Instructions on ascii 445 M → 328 M.

## E3 — SSE2 printable-run scan in the parser — REJECTED
- Hypothesis: the byte-at-a-time scan for the end of a printable run (16.6 % of instructions on
  ascii) can be done 16 bytes per iteration with SSE2 (x86-64 baseline, no dispatch).
- Verification passed (every byte value at every offset and length in a 40-byte window).
- Result (`ab-03-sse2-scan-REJECTED.json`): ascii 1.037 [1.018, 1.056], p = 0.12; no other
  change. Below the acceptance criterion, so reverted. Interpretation: the scalar loop was cheap,
  well-predicted, high-IPC work; removing its instructions did not shorten the critical path.
  Without hardware counters (perf blocked) this cannot be confirmed. Retry after `perf` access
  with cycle and IPC data, or with longer printable runs if profiling shows it on the critical path.

## Open bottlenecks (ascii, after E2; 328 M instructions per 8 MB)
1. `print_ascii` cell stores: about 56 M instructions and half of all data writes. 16-byte cells
   mean 16 bytes written per input byte. Candidate: compact cells (8 B + style table), which is
   an ADR-level change that also halves grid and scrollback memory.
2. Scrollback per-line `malloc`/`free`/`memcpy` into cold memory: about 45 M instructions plus
   most D1 write misses. Candidate: page-based arena with page recycling, so steady state does
   no allocation and memory is bounded by page count.
3. End-to-end: in-process parse (≈ 270 MiB/s) already exceeds the measured PTY relay ceiling
   (≈ 166 MiB/s, M0). So `cat`-in-window throughput is bounded by read/parse serialisation and
   rendering, not by the parser. Measure in-window before further core micro-optimisation.

## E4 — startup: overlap font discovery with the compositor's configure; no double font open — ACCEPTED
- Measurement (internal NT_TRACE_STARTUP phases, Release clang): fontconfig init + 4 matches
  16–21 ms, then Wayland connect/registry 0.1–13 ms, Compose table compile 3.5–5 ms, **blocking
  wait for the initial configure 14–24 ms**, font re-opened at the fractional scale 3–6 ms,
  first render 3 ms. All serial.
- Change: `nt_win_open` sends the toplevel requests and flushes without a roundtrip; font
  discovery runs while the compositor prepares the configure, which the event loop then delivers;
  the Compose table compiles after the first commit (or at the first key, if earlier); a
  scale change resizes the already-matched faces (`nt_font_set_size`, 0.04 ms) instead of
  re-running fontconfig.
- Verification: gcc/clang debug + ASan/UBSan suites; GUI under ASan/UBSan with emoji, CJK,
  bold/italic output (clean, fontconfig-internal leak suppression only); frame dump inspected at
  scale 1.25.
- Result (`docs/benchmarks/m3/startup-ab-01-overlap.json`, 30 interleaved rounds, launch → first
  committed frame, warm): median 45.2 → 29.7 ms, ratio 0.656 [0.570, 0.712]; p99 60.1 → 37.4 ms.
- Next bottleneck: font discovery itself (fontconfig, 17–25 ms) is now the whole critical path.

## E5 — font match cache with background re-validation — ACCEPTED
- Bottleneck after E4: fontconfig init + 4 matches (17–25 ms) was the whole critical path.
- Change: the resolved faces (file, index, synthesis flags per style) are cached in
  `$XDG_CACHE_HOME/nt/font-match-v1`, keyed by the family and an FNV-1a stat signature (mtime ns,
  size, inode) of the fontconfig config file/dirs, fontconfig cache dirs, user and system font
  dirs, and the chosen files. On a hit, FreeType opens the files directly (≈ 2 ms) and a background
  thread re-runs the full fontconfig match. If the answer differs (a change the signature cannot
  see), `nt_font_check` rewrites the cache and the GUI re-opens the font live. Ownership hands over
  only through `pthread_join`; the owner makes no fontconfig call while the thread runs (`fc_sync`
  is called before fallback and emoji lookup and in close).
- Verification: TSan GUI runs (clean); ASan/UBSan GUI runs; all suites under gcc/clang debug and
  sanitizers. **Self-heal test**: a standalone `FONTCONFIG_FILE` was edited in place to prefer a
  different family with identical size, inode and nanosecond mtime (signature unchanged). The next
  start hit the stale entry, validation detected Liberation Mono instead of DejaVu Sans Mono,
  rewrote the cache and re-rendered with the new face.
- Result (`docs/benchmarks/m3/startup-ab-02-font-cache.json`, 30 interleaved rounds vs E4):
  launch → first frame median 30.2 → 18.7 ms, ratio 0.619 [0.573, 0.703]; p99 40.5 → 30.0 ms.
- Cumulative vs the M1 baseline: 45.2 → 18.7 ms median (−59 %).
- Known limits: the first run after a config or font change pays the full fontconfig cost; a stale
  hit shows the old face for one validation interval (≈ 20 ms) before switching. Memory is the same
  as before (fontconfig still initialises, now off the critical path).
- Next bottleneck: the compositor's configure latency for a new toplevel (GNOME Shell/Mutter);
  nt now waits on it in most runs. Remaining client-side work: Wayland registry roundtrip (0.1–13 ms,
  compositor-dependent) and the first render (≈ 3–6 ms at 1265×1538 device px).

## E6 — circular scrollback arena with virtual positions — ACCEPTED
- Bottleneck: per-line `malloc`/`free`/`memcpy` into cold memory on every scrolled line (≈ 14 %
  of instructions on ascii, plus most D1 write misses); the budget did not count allocator overhead.
- Change: one cell arena (ccap cells) and one index ring (nmax = max(1, B/256) entries), both
  allocated at the first push; lines are addressed by monotonic virtual positions; a line that
  would straddle the physical end starts at the next lap. Invariants and proof sketch:
  `docs/verification/RESOURCE_MODEL.md`.
- Verification: model-based invariant test `test_sb_model` (≈ 90 000 checked pushes, exact
  content plus pairwise physical disjointness), mutation-tested (two seeded bugs both detected);
  gcc/clang debug + ASan/UBSan; 60 s fuzz (969 k runs) clean.
- Result (`ab-04-scrollback-arena.json`, 15 rounds): ascii 1.221 [1.180, 1.245], holdout 1.205
  [1.176, 1.217], sgr 1.076 [1.060, 1.107], unicode 1.070 [1.063, 1.083]; scroll and mixed
  +5.5 % / +4.1 % (significant, below the 5 % CI threshold). Absolute MiB/s in this run are about
  half of earlier runs because of background desktop load (gnome-shell 49 % CPU, Firefox 33 %).
  Interleaving keeps the ratios valid; absolute numbers from this run are not comparable to E1–E3.
- Memory: 8 MiB budget, 32 MiB ascii flood: peak RSS (minus the 32 MiB input buffer) about
  10.9 → 10.2 MiB. Adversarial 200 000 one-cell lines: 12.1 → 6.4 MiB (the old design exceeded its
  budget in real memory by malloc overhead; the new one is bounded exactly).
- Trade-off: at most B/256 lines are retained (32 768 for 8 MiB). Floods of very short lines keep
  fewer lines than before; for lines averaging ≥ 15 cells, retention is limited by cells as before.

## F1 — combining marks (correctness feature, not an optimisation)
- Gap: zero-width code points were dropped (M1), which also made the `unicode` comparison with
  kitty unmatched.
- Change: a 12-bit mark-sequence id in `nt_cell.flags` bits 4..15 into a per-terminal interned
  table (≤ 3 marks per cell, ≤ 4095 distinct sequences, ≤ 64 KiB + 16 KiB hash); `cp` stays the
  base, so readers that ignore marks degrade to the base. Rendered without shaping (pen heuristic),
  copied/dumped as base + marks.
- Verification: `test_marks` (attachment, wide lead, pending wrap, overwrite, column 0, interning,
  history, bounded table); headless dump round-trips decomposed input byte-exactly; screenshot;
  gcc/clang debug + ASan/UBSan; 90 s fuzz (689 k runs) clean.
- Cost (`ab-05-combining-marks.json`): no significant change on any workload; CIs are wide
  (desktop load), so this means no detected regression, not a measured zero.
- Known limits: no shaping, so stacked marks overlap and spacing marks (Mc, such as Devanagari
  vowel sign I) are not reordered; ZWJ emoji sequences render as separate emoji.

## Measurement — renderer cost (`bench_render`, `docs/benchmarks/m3/render-baseline.txt`)
100×30 cells, monospace 11 pt at scale 1.25 (1100×750 px canvas), full redraw of every row:
warm 0.27–0.30 ms per frame (ascii/sgr/unicode); output is deterministic (identical checksums),
so the tool doubles as a pixel-exact regression check. Cold first frame (empty glyph cache):
3.5–4.2 ms ascii, 5.3–6.0 ms sgr, unicode 10.7 ms once the background font validation has
finished (the default; it has, in the GUI, long before most output appears) and 22.8 ms if the
first fallback lookup must join that thread (`NT_BENCH_NOWAIT=1`).
**Correction:** the first version of this entry attributed 23 ms to fontconfig fallback sorting.
Measured directly, `FcFontSort` costs ≈ 0.9 ms and opening the CJK face ≈ 0.5 ms; the 23 ms was
mostly the benchmark joining the validation thread. The remaining cold unicode cost is glyph
rasterisation (CJK outlines, colour-emoji bitmap downscaling). Pre-sorting fallbacks (proposed
E7) would save ≈ 1 ms, so it is not pursued. Blend SIMD is not a priority either: a whole warm
frame is ≈ 0.3 ms. Warm figures right after a 300 ms sleep read higher (0.41–0.54 ms) because
the powersave governor clocks down; that is not a renderer effect.

## Measurement — hybrid core placement (`docs/benchmarks/m3/render-core-types.txt`)
Warm full-frame render pinned: P-core 0.32 ms, E-core 0.45–0.47 ms, LP-E core 1.53 ms (≈ 5×).
This explains the post-sleep "warm" slow-down in bench_render (the scheduler moved the process to
an E-core) and part of the variance in the GUI latency tail. Candidate experiment E8: a
utilisation-clamp hint (`sched_setattr` with `SCHED_FLAG_UTIL_CLAMP_MIN`) during output or input
bursts, if permitted unprivileged, measured by output→commit p50/p99 and energy. Not started.

## Method — input latency (instrumentation, no data yet)
`NT_TRACE_STARTUP=1 nt` now also prints `key->commit` percentiles at exit: from the moment the
key event is handled to the commit of the first frame that contains PTY output arriving after
the key. This includes the shell's echo round trip, which nt does not control. It is internal
latency only; compositor and display scan-out are not included. Collecting it needs real typing
(no virtual-keyboard protocol on GNOME, no ydotool), so it is an owner step: run
`NT_TRACE_STARTUP=1 build/rel-clang/src/app/nt`, type about 300 characters at the prompt, exit,
and store stderr in `docs/benchmarks/m3/key-latency.txt`. The bound we can derive meanwhile
from what is measured is key handling (µs, synchronous PTY write) + echo + output→commit
(p50 ≈ 1.0 ms, p95 ≈ 1.5 ms, p99 frame-callback bound).

## E7 — CSI parameter fast path — ACCEPTED
Callgrind (sgr, 4 MiB): parser 64 % of instructions, per-byte state dispatch on parameter digits.
Change: a tight loop over digits and ';' in CSI_ENTRY/PARAM with the accumulator in a register;
same semantics (clamp at 65535, param_push on ';'). Verification: split-at-every-byte equivalence
test and all core tests pass under gcc/clang ASan/UBSan. A/B (`ab-07-csi-fastpath.json`, 11 rounds;
the base is the F1 build, without the review fixes, which do not touch the parser): sgr **+12.1 %
[1.104, 1.143]**, p = 0.001; ascii and holdout show no change. Fuzzing (2026-12-06): `fuzz_term`
(clang, libFuzzer + ASan/UBSan) 91 s, 756 646 runs, 16 CSI-heavy seeds (overflowing, empty,
40+ params, colon sub-params, interrupted sequences), 10 674 new units, no findings.

## Measurement method change (2026-12-06) — pin to a P-core
`bench_core` on this Core Ultra 9 285H: P-core (cpu 2) ascii 350–430 MiB/s, E-core (cpu 8)
≈ 120, LP-E core (cpu 15) ≈ 64. Unpinned A/Bs therefore mixed core types; the "bimodal ascii"
seen in A3/A4 was scheduler placement, not code. Even pinned, absolute numbers drift with the
platform power state (same base binary: 430 then 195 MiB/s on cpu 2, 30 min apart, on AC,
profile "balanced", which needs root to change). Rule from now on: `tools/bench/ab.py --cpu 2`,
interleaved random order, decide on paired ratios with CIs only; never compare absolute
numbers across sessions. Pinned baseline (c1dec00): `docs/benchmarks/v2/core-baseline-pinned.txt`.

## E10 — ground-state UTF-8 text run — ACCEPTED
Callgrind (unicode, 4 MB, gcc -O3 -g): 83 instructions/byte; parser 29.6 %, `aer_grid_print`
23.3 %, `aer_grid_print_ascii` 17.3 %, `aer_row_trim` 11.3 %, `aer_wcwidth` 6.3 %. Every
multibyte character went through the per-byte state machine and then the general print path.
Hypothesis: decoding runs of valid UTF-8 + printable ASCII in one loop and writing cells
directly when the character fits (no pending wrap, no insert mode, no DEC graphics) removes the
per-byte dispatch and most per-character checks.
Change: `aer_grid_print_text` (grid.c), entered from GROUND on a byte >= 0x80; same validity rules
as the decoder (overlongs, surrogates, > U+10FFFF rejected); stops at C0/DEL, invalid or
truncated sequences, which the state machine then handles exactly as before; characters that do
not fit, width 0 (marks) and pending wrap go through `aer_grid_print`. First version wrote ASCII
one cell at a time after a multibyte character: holdout −6.6 % (rejected); ASCII runs of >= 8
bytes now go to the bulk writer.
Verification: differential test (300 random documents of 42 hostile pieces incl. insert mode,
DEC graphics, autowrap off, invalid/truncated UTF-8, random chunking; fast path vs disabled must
match in cells, cursor, pending wrap and history) — mutation check: dropping the WIDE flag fails
300/300. New libFuzzer differential target `fuzz_text_diff` 120 s, 1.13 M runs, no divergence;
`fuzz_term` 60 s, 195 k runs, clean. Gate: gcc/clang debug/ASan+UBSan/release, 12/12.
A/B (`docs/benchmarks/v2/ab-h1-utf8-text-run.json`, 11 rounds, pinned cpu 2): unicode **+14.5 %
[1.141, 1.152]**, mixed **+9.7 % [1.091, 1.101]**, holdout +3.6 % [1.027, 1.040], sgr +2.3 %,
scroll +1.0 %, ascii +0.5 % — no workload regressed.
Remaining gap to the goal's stretch targets (absolute numbers drift; see method note): unicode
≈ 103 vs 250 MiB/s, sgr ≈ 189 vs 350, ascii 195–430 vs 500.

## E11 — text-run cursor state in locals + combined wide-cell check — REJECTED, reverted
Hypothesis (callgrind, unicode after E10): `t->cx`, `t->pending_wrap` and the row pointer are
reloaded per character because cell stores may alias `aer_term` fields (~6 % of instructions);
fix_halves' two branches ~9 %. Change: locals synced around slow-path calls; one combined flag
test. A/B (`docs/benchmarks/v2/ab-e11-text-locals.json`, 11 rounds, cpu 2): unicode +1.3 %
[1.008, 1.017] (below the 5 % minimum effect), sgr/scroll/mixed/holdout −0.9…−1.3 % (CIs below 1).
Lesson: the removed loads hit store-to-load forwarding and cost little in time; instruction
counts overstate them. Do not retry without a cycle-level profile (perf is blocked, blocker 2).

## Measurement fix (2026-12-06) — first-frame timestamp included Compose loading
`aer_win_commit` flushed the first frame to the compositor and then loaded the xkb Compose
table synchronously (2.5–6 ms) before returning; `first frame committed` /
`first-frame-realtime-ns` are taken after it returns. All earlier first-frame figures (incl. the
23.1 ms baseline and C2) therefore overstate the time the first frame was sent by that amount.
Compose now loads in `aer_win_prepare` after the first commit (before the loop next blocks; a
key event earlier still loads it on demand). This is a measurement correction, not a speed-up
of what the user sees. Also: startup must not be pinned to one CPU — `taskset -c 2` is inherited
by the shell child and both then compete for one core; use the P-core set (`taskset -c 0-5`).

## E12 — populate the shm buffer at mmap (MAP_POPULATE) — ACCEPTED
Phase trace: configure → first frame sent ≈ 5 ms, of which 3–7 ms (pinned) in the first fill of
the freshly mapped 3.9 MB memfd buffer (per-page shmem faults). Microbenchmark
(`/tmp/.../mb/shm.c`, cold process): touch-on-demand 9.5 ms vs MAP_POPULATE 1.8 ms;
fallocate+populate 1.75 ms (no better, not used); a 5–20 ms idle sleep first adds ~0.3–0.8 ms
(frequency ramp is not the main cost). Every buffer is fully painted on its first frame, so
populating commits no extra memory.
A/B (`docs/benchmarks/v2/startup-e12-internal.txt`, 20 interleaved rounds, P-cores 0-5, both
with the timestamp fix): configure → sent median 5.00 → 4.23 ms, paired ratio **0.850
[0.829, 0.885]**; main → sent median 24.0 → 21.3 ms, best 9.2 → 8.8 ms (dominated by when the
compositor answers: configure arrives 4.7–17 ms after main). Wall-clock launch → first frame
(`startup-ab-e12-populate.json`, 30 rounds, mis-pinned to one core): 26.4 → 24.8 ms, CI
[0.856, 1.046] n.s. — superseded by the internal measurement above.
Next startup candidates: (a) reserve the buffer's pages during the compositor wait from a
cached last device size (saves the remaining ~2.5 ms populate); (b) launch → main (dynamic
loading) not yet measured separately.

## Measurement fix (2026-12-06) — command startup harness overhead
`tools/bench/startup.sh` timestamps with `date +%s%N` before launch and runs `date` inside the
terminal; spawning `/bin/true` between two zsh `date` calls alone measures 5.9 ms. New tools:
`tools/bench/src/launch_ns.c` (CLOCK_REALTIME immediately before execve) and `stamp_ns.c`
(static; the command run inside the terminal). Floor without a terminal: 0.36–0.50 ms.
aer (cb2c925, clang Release, P-cores): launch → command start **median 2.97 ms (2.82–3.25,
n = 15)**; launch → first frame sent median 19.8 ms, best 10.6 ms (compositor-bound).
kitty 0.45.0, same harness: **median 738 ms** (688–975, n = 10). Raw:
`docs/benchmarks/v2/command-startup-{aer,kitty}.txt`. The 11.6 ms "command startup" baseline
was mostly harness overhead.

## E13 — open bold/italic faces lazily — ACCEPTED
Per-mapping idle PSS audit (`docs/benchmarks/v2/pss-audit-cb2c925.txt`, total 5.2 MiB): shm
window buffer 1.9 MiB (shared with the compositor), heap + anon 1.6 MiB, font files 0.76 MiB of
which bold/bold-italic/italic 0.65 MiB although only regular text was shown. Change: regular
face opens at startup; the resolved bold/italic/bold-italic descriptors open on the first glyph
miss in that style (`open_style`), falling back to synthesis from regular as before; no
fontconfig work moves to first use. Verified: bold, italic, bold-italic render (ASan run,
screenshot), 12/12 suites. Idle PSS, 6 interleaved rounds
(`docs/benchmarks/v2/pss-e13-lazy-styles.txt`): **5 212 → 4 545 kB median (−667 kB, −12.8 %)**.
Cost: the first bold glyph pays one FT_New_Face (sub-millisecond, once).

## E14 — malloc_trim once after startup — ACCEPTED (small)
heaptrack (idle, SIGKILL snapshot): peak heap 1.73 MB during startup (fontconfig resolution,
xkb keymap/Compose), 1.44 MB live at idle by allocation size: glyph arena chunk 256 kB and PTY
write queue 256 kB (large mallocs, mostly non-resident), fontconfig state 248 kB, font object +
glyph table ~200 kB (mostly untouched calloc), Compose 138 kB, xkb keymap 132 kB, grids 96 kB.
Change: `malloc_trim(0)` once in `aer_win_prepare` after the first frame and Compose load.
Idle PSS (6 interleaved rounds, `docs/benchmarks/v2/pss-e14-malloc-trim.txt`): 4 555 → 4 487 kB
median (−68 kB, −1.5 %, all rounds); [heap] RSS unchanged at 980 kB (the released memory was in
the secondary malloc arena of the font validation thread). No runtime cost after startup.
PSS composition now: shm window buffer ≈ 1.9 MiB (half of 3.8 MiB, shared with the compositor;
inherent to CPU rendering at this window size: 1265×764 device px), heap ≈ 1 MiB live, libraries
≈ 0.6 MiB, regular font ≈ 0.1 MiB. The < 2 MiB stretch target is not reachable with a CPU-rendered
buffer of this size counted in PSS; core excluding the window buffer ≈ 2.6 MiB.

## E15 — clear recycled rows only up to their zero extent — REJECTED, reverted
Context: nt-architect review (2026-12-06, read-only) of cell size. It recommends (1) cell
accessors, (2) a per-row zero extent `ext`, (3) a 12-byte cell (cp+flags+attrs | fg+mark bits |
bg+mark bits, all-default blank still all-zero bytes), rejecting an 8-byte interned-style cell
and RLE scrollback for now; its estimate was that the full-row clear on every scroll
(cols × 16 B ≈ 1.9 KB at 120 cols) dominates scroll traffic. Cheapest test of that estimate
without a new invariant: on a 1-line scroll with default bg, scan the departing row once for its
all-zero-byte extent z, trim history from z, and memset only [0, z) of the recycled row.
A/B (`docs/benchmarks/v2/ab-e15-zero-extent-scroll.json`, 11 rounds, cpu 2): every workload
**regressed**: ascii 0.915 [0.898, 0.919], unicode 0.959, holdout 0.959, sgr/scroll/mixed
0.975–0.982 (all CIs < 1). Interpretation: clearing an L1/L2-resident 1.9 KB row with glibc's
vectorised memset costs a few dozen cycles; the extra variable-length scan costs more than it
saves. The row clear is not the scroll bottleneck; the expected gain of step (2) is refuted for
the clear and the case for the 12-byte cell (step 3) is weaker than estimated (bandwidth is not
binding for L1/L2-resident grid rows). Remaining scroll cost candidates: history arena copy
(streaming writes into a multi-MiB arena) and the trim scan; measure with a cycle profiler before
redesigning cells (perf is blocked: blocker 2). Do not retry without new evidence.

## E16 — 12-byte cell behind accessors (ADR-0003 amendment) — ACCEPTED
Hypothesis: 25 % fewer cell bytes cut memory traffic in bulk writes, row clears, scrollback copies
and render reads, and raise history retention per MiB by 4/3. Change (nt-terminal worktree, lead
reviewed and integrated): `aer_cell` = 3 × uint32 (layout in `include/aer/term.h`), read via
`aer_cell_*` accessors, built via `aer_cell_make`/setters in `src/core/internal.h`; `aer_row_trim`
ORs 48-byte groups via memcpy; blank default cell is still all-zero bytes.
Verification: gcc/clang × debug/ASan+UBSan/release 12/12, 0 warnings (accessor-only step and
layout step separately, then on the integrated tree); new `test_cell_layout` (fg×bg colour set ×
mark ids {0,1,63,64,4095} × 8 flag combos × 256 attrs, setter isolation, all 4096 mark ids) and
`test_sb_retention` (1 MiB budget, 2000-col lines: 40 kept vs ≤ 30 at 16 B); existing
differential tests unchanged; `fuzz_term` 120 s 932 k runs, `fuzz_text_diff` 120 s 2.02 M runs,
clean; `bench_render` checksum identical (29c031666dc8a1b5); GUI screenshot md5 identical
base vs candidate; stripped binary 240 440 B both.
A/B (`docs/benchmarks/v2/ab-c12-12byte-cell.json`, 11 rounds, pinned cpu 2, gcc release, base
56c1f91): ascii **+7.4 % [1.067, 1.083]**, holdout **+7.2 % [1.064, 1.080]**, unicode +3.3 %,
scroll +3.0 %, sgr +1.8 %, mixed +1.2 % (all CIs above 1, below the 5 % bar) — no regression.

## E17 — SSE2 printable-ASCII scan — REJECTED (reverted)
Profile (callgrind, ascii 4 MB, gcc -O2 -g, after E16): 40 Ir/byte; printable scan loop 16.6 % of
Ir, `air_grid_print_ascii` cell stores ~24 %, `air_row_trim` + its loads ~23 %. Context: in-window
ascii drain vs zt (zt 211 ms, air 245 ms; same read-syscall counts, ~25 k each).
Hypothesis: a 16-byte SSE2 scan (baseline x86-64, no -march) removes most of the scan cost.
Verification: exhaustive `test_ascii_run` (every byte value × position × length 0..47; mutant
bound 0x5f -> 901 failures), gate 12/12 gcc/clang × 3 modes, fuzz_term 60 s 391 k runs,
fuzz_text_diff 60 s 532 k runs, clean.
A/B (`docs/benchmarks/v2/ab-e17-simd-ascii-scan.json`, 11 rounds, cpu 2, base e2bc37e): ascii
+2.9 % [1.024, 1.037], holdout +2.1 %, **sgr −2.8 % [0.960, 0.978], scroll −2.9 %
[0.965, 0.977]** (short runs between escapes pay the vector setup). Rejected. Lesson: Ir share is
not cycle share for well-predicted byte loops; without perf, test hypotheses on cycles (A/B) or
cachegrind/branch-sim before implementing.

## What-if probes (2026-12-06) — where ascii time goes, without perf
Temporary, deliberately incorrect builds of `bench_core` (scratch copies of e2bc37e; never
committed), each paired against the unmodified build, cpu 2, 7 rounds, ratio = speed-up upper
bound for removing that cost entirely (raw: scratchpad probes/ab-p*.json):
| probe | change | ascii | holdout |
|---|---|---|---|
| P1 | no trim; push full rows | 1.14 | 1.06 |
| P2 | no history push at all | **1.84** | **1.48** |
| P3 | no clear of the recycled row | 1.13 | 1.14 |
| P4 | no cell stores in the ASCII writer (confounded: blank rows also make trim and copy free) | 1.55 | 1.08 |
Reading: pushing lines into history is ~45 % of ascii time. Per line the copy writes ~44 cells ×
12 B into the 8 MiB arena (≈ 206 MB of history writes for 17 MB of input).

## E18 — SSE2 8-cell trim skip — REJECTED (reverted)
Hypothesis: testing 96 bytes per step (6 × 16-byte loads, OR, compare) speeds the trim scan.
Verification: new `test_row_trim_single_bit` (one set bit at every bit/byte/cell, lengths 0..67;
mutant "stop only if all bytes non-zero" -> 4 failures), gate 12/12 × 6.
A/B (`ab-e18-simd-trim.json`, 11 rounds, cpu 2, base e2bc37e): **ascii −4.6 % [0.946, 0.966]**,
holdout −2.5 %, sgr −2.0 %, unicode −1.1 %, mixed −0.8 %, scroll ±0. Rejected: the scalar u64
ORs were already efficient; the trim cost is more likely the unpredictable loop exits (variable
line lengths) than load/OR work.

## Probes P5/P6 — history budget vs throughput (mechanism check)
Same code, only the history budget in `bench_core` changed (8 MiB default; cpu 2, 7 rounds, paired
against the default): **1 MiB (fits the 3 MiB P-core L2): ascii +7 %, holdout +8.9 %
[1.074, 1.094]; 64 MiB (spills past the 24 MiB L3): ascii −40 % [0.577, 0.613], holdout −43 %.**
Conclusion: bulk-output throughput is bound by history write traffic (12-byte cells per scrolled
character). Larger user budgets make it much worse. This meets the ADR-0003 re-open criterion for
compact history storage ("profiles stay dominated by cell bytes").
Proposal (needs owner approval: ADR-0003 change): a compact history line kind, used when a trimmed
row has one style (fg/bg/attrs), no marks, no wide cells and only code points < 0x80. It is stored
as 1 byte per character plus the style once. Other lines keep 12-byte cells. Detection is fused
with the trim pass. Readers move from a pointer API (`air_sb_line`) to copy-out decoding (render
scrollback view, search, reflow, selection, headless dump).
Expected: plain-text history writes −90 % (≈ 44 B instead of 528 B per 44-char line), up to ~12×
plain-text lines per MiB. Ceiling ≈ P2 (ascii 1.84×) minus detection/decode cost. Acceptance as
usual: differential tests vs the cell format, fuzz, A/B ≥ 5 %, no workload regression, reflow and
search unchanged.

## E19 — compact plain-text history, push-time detection — REJECTED (iterating as E19b)
Owner-approved format change (ADR-0003 amendment 424af20). nt-terminal worktree:
- 8-byte index entries; compact lines are fg + bg words + 1 byte per cell;
- detection is fused with encoding at push (~12 Ir per cell);
- copy-out readers.
Gate 12/12 × 6; fuzz_term 120 s 927 k runs and fuzz_text_diff 120 s 467 k runs (incl. a
compact-vs-forced-full pair), clean; differential and kind-boundary tests, 7 mutants all caught;
retention for 44-column lines 9.4× (16 384 vs 1 737 lines at 1 MiB).
A/B (`ab-e19-compact-history.json`, 11 rounds, cpu 2, base 424af20): **ascii −8.9 %
[0.907, 0.919], holdout −9.3 % [0.901, 0.908], unicode −2.5 %**, sgr −0.7 %, scroll and mixed ±0.
At the default 8 MiB budget the arena is L3-resident; per-cell detection costs more than the
writes it saves. Not integrated.
Next (E19b): decide plainness at write time with per-row metadata maintained only by the bulk ASCII
writer (every other row mutation clears it). This removes detection and the trim pass for plain
rows; non-plain rows take the base path unchanged. A debug/test verifier checks each fast
decision against the full detector.

## E20 — branch-free glyph blend (vectorises) — ACCEPTED (macOS arm64 measured; Linux x86-64 owed)
Profile (Time Profiler, `bench_render` warm frames at scale 2.0, Apple M2 Pro): `aer_render_row`
46 % self, `aer_blend_mask` 28 %. Clang reported the glyph loop as not vectorised ("not
beneficial"): its per-pixel branch (coverage 255 → store, 0 → skip, else blend) blocks it.
Cost model: per glyph pixel one byte load, a branch and, for partial coverage, 3 div255 and the
alpha term; with no branch the loop runs 16 pixels per NEON iteration.
Lemma: `div255(255·x) = x` for x in 0..255. For 1 ≤ x ≤ 255, 255x = 256x − x ∈ [256(x−1), 256x), so
(255x) >> 8 = x − 1 and (255x + 1 + x − 1) >> 8 = x; for x = 0, (0 + 1 + 0) >> 8 = 0. ∎
Hence `blend(d, rgb, 0)` = d on every channel including alpha (0 + div255(255·d_a) = d_a), and
`blend(d, rgb, 255)` = 0xff000000 | rgb for 24-bit rgb (255 + div255(0) = 255). Change: the loop is
`dst[i] = blend(dst[i], rgb, src[i])`, with `rgb &= 0xffffff` at entry so the identity holds for
any argument. Vectorised: arm64 width 16; x86-64 `-march=x86-64` (SSE2) width 4, where the old
loop was not vectorised either (cross-compile remark, not measured).
Verification: `test_blend_exact_ends` checks both identities over all 65 536 (pixel byte, colour
byte) pairs with junk above bit 23 of the colour; mutant `div255(x) = (x + (x >> 8)) >> 8` is
caught (with 4 older render checks). `bench_render` checksums identical for ascii, mixed, unicode.
Gates: AppleClang 21 debug, ASan+UBSan, release 15/15, 0 warnings (no GCC on macOS: `gcc` is
Apple clang; GCC and Linux runs owed).
A/B (`docs/benchmarks/mac/render-2026-12-08/ab-e20-branchfree-blend.json`, 15 rounds, warm
frames per second at scale 2.0, canvas 1300×810): **mixed +16.7 % [1.141, 1.210], unicode
+13.9 % [1.061, 1.206], sgr +12.2 % [1.095, 1.179]**, ascii +8.1 % [1.048, 1.137]; no regression.

## E21 — Core Text glyphs cropped to their ink — ACCEPTED (macOS only; FreeType bitmaps are already tight)
Profile after E20 (`bench_render` mixed, scale 2.0): `aer_blend_mask` 78 % self. Glyph rows are
12–20 px wide at 2×, so the 16-wide vector loop mostly runs its scalar tail; forcing width 4 was
~5 % faster and width 8 slower (screening, not pursued: a compiler pragma for a borderline gain).
Instead, remove work: `font_ct.c` rasterised into the outline box plus a 1 px apron, and over
printable ASCII at 2× (Menlo 11 pt, cell 13×27) 59.4 % of those pixels have zero coverage; the
tight ink box is 74.3 % of the padded box. Change: after drawing, crop the grey bitmap to its
non-zero rows and columns (once per glyph, at cache-miss time); an inkless glyph becomes blank.
Equivalence: the dropped pixels all have coverage 0 and blending coverage 0 is the identity
(E20 lemma), so every frame is pixel-identical; `bench_render` checksums identical for ascii,
mixed, unicode and sgr.
Test: `tests/font/test_font_ct.c` (macOS): every grey glyph of printable ASCII plus 6 non-Latin
code points at scales 1 and 2 has ink on all four edges; space is blank. The pre-E21 backend
fails it (200 failures). Gates: AppleClang debug, ASan+UBSan, release 16/16, 0 warnings.
A/B against E20 (`docs/benchmarks/mac/render-2026-12-08/ab-e21-tight-glyphs.json`, 15 rounds):
**unicode +10.5 % [1.082, 1.119], sgr +11.8 % [1.071, 1.148]**, mixed +6.5 % [1.038, 1.110],
ascii +1.0 % [0.969, 1.081]; no regression.

## E22 — PTY reader thread (design D1) — REJECTED (removed; Prop. 13 falsified)
Hypothesis (MACOS-PORT.md Prop. 13): relay and parse are serial on one thread, so a reader thread
overlapping them reaches `max(N/B_pty, N/B_parse)`, up to +40 % on floods. Built in full: bounded
SPSC ring (release/acquire, TSan-clean two-thread test, bound mutant caught), reader thread with a
quit pipe, Dekker-paired wake pipe, session-level loop registration shared by GUI and headless;
16/16 + ring test in release, debug, ASan/UBSan; TSan: no race reports (the `pty` and `session`
tests fail under TSan before and after the change alike: a pre-existing TSan-environment issue).
Drain A/B (`ab3.py`, 32 MiB `cat`, interleaved, release, AC power; medians, base vs candidate):
- v1, poll before every read, wake per read: ascii 60.9 → 40.7 MiB/s, scroll 59.7 → 38.6.
- v2, read first, wake once per batch (PTY empty, full ring or 64 KiB): ascii 73.9 → 43.2,
  scroll 53.6 → 34.7. GUI stats: main thread busy ~165 ms of ~740 ms, so the reader is the limit.
- v3, v2 + reader at QOS_CLASS_USER_INTERACTIVE: ascii 59.1 → 39.6, scroll 57.0 → 37.2.
- v4 (diagnostic), v2 + 200 µs pause after each drained batch: ascii 58.1 → 3.7 MiB/s
  (`docs/benchmarks/mac/throughput-2026-12-08/ab-e22-d4-coalesce-ascii.json`).
Interpretation: v4 costs one pause per KiB (8.7 s ≈ 32 768 × 265 µs), so the macOS PTY holds
only ~1 KiB and the writer blocks until it is drained. Throughput is a per-KiB round trip, not
two independent rates; see Prop. 14. Two variants rejected on this bottleneck → stop, per the
loop rule. The ring and thread are removed (no dead code); the design stays in MACOS-PORT.md.

## E23 — 16-bit blend lanes — REJECTED (reverted)
Profile after E21 (`bench_render`, scale 2.0): `aer_blend_mask` 88–91 % self on ascii, mixed, sgr.
Bound: per channel c·a + e·(255 − a) ≤ 255² = 65 025 and div255 adds ≤ 255, so every intermediate of
`blend` fits in 16 bits; truncating to `uint16_t` is exact (checksums identical on all four
workloads) and the loop still vectorises at width 16, in 16-bit lanes instead of 32-bit.
A/B (`docs/benchmarks/mac/render-2026-12-08/ab-e23-blend16.json`, 15 rounds, base cadd333):
sgr **−11.9 % [0.868, 0.986], significant regression**; mixed −9.1 %, unicode −7.2 %, ascii
+2.9 % (all n.s.). Interpretation: the pixels are 32-bit words, so 16-bit lanes cost extra
deinterleave/narrow shuffles that outweigh the narrower multiplies. Arithmetic is not the limit.

## Linux gates and E20 on Linux (2026-12-09, Colima VM, Debian stable arm64, GCC 14 / Clang 19)
Gates on HEAD ca9e17b: gcc debug, gcc ASan+UBSan, clang debug, clang ASan+UBSan: 18/18 each
(clang's sanitizer runtime needed Debian's `libclang-rt-dev` in the image; not an aer issue).
Image recipe and scripts: `docs/benchmarks/linux-arm64-vm-2026-12-09/`.
E20 A/B on Linux (base 4b4b45a vs HEAD; render.c differs only by E20; checksums identical):
ascii 0.78 [0.37, 0.99], mixed **0.52 [0.36, 0.83]**, unicode 0.70 [0.59, 0.88], sgr 0.57
[0.49, 1.02]. GCC at -O3 vectorises the branch-free loop only 4 pixels wide (clang: 16). **Not
decision-grade:** the VM's noise is extreme (the same base binary measured 1373 and 391 MiB/s on
mixed in two sessions; CIs span 2–4×). E20 stays accepted on its macOS evidence; its Linux effect
is **open** until measured on native Linux (x86-64 and arm64).

## E24 — 8-pixel chunked glyph blend (skip all-0, store all-255) — REJECTED (reverted)
Motivation: the Linux E20 signal above (GCC blends every pixel, 4 wide). Change: per glyph row,
8-pixel chunks read as one 64-bit coverage word; 0 → skip, all-255 → store, else the branch-free
blend; identical output by the E20 lemma (checksums identical on macOS and Linux; render tests pass).
A/B macOS (`docs/benchmarks/mac/render-2026-12-08/ab-e24-chunked-blend.json`, 15 rounds, vs HEAD):
**ascii −36 %, mixed −47 %, unicode −44 %, sgr −44 %, all significant regressions**: the
branches break clang's 16-wide loop. Linux VM (15 rounds): ascii 0.71, mixed 1.35, unicode 1.16,
sgr 1.21, none significant (noise as above). Rejected. Second experiment on this bottleneck after
E23 → stop micro-tuning per the loop rule. Alternative design, if native Linux confirms an E20
regression: select per compiler at build time (the loop shape each one vectorises well), backed
by the existing exhaustive identity test, rather than one loop shape for both.

### E20 on Linux: instruction counts (callgrind, deterministic; 2026-12-09)
Ir per warm frame = (Ir at 120 frames − Ir at 20 frames) / 100, scale 2.0, base 4b4b45a vs HEAD
(`docs/benchmarks/linux-arm64-vm-2026-12-09/ir_per_frame.sh`):

| Workload | GCC 14 base → E20 | ratio | Clang 19 base → E20 | ratio |
|---|---|---|---|---|
| ascii | 5.51 M → 9.04 M | 1.64 | 4.72 M → 6.25 M | 1.33 |
| mixed | 6.53 M → 10.16 M | 1.56 | 5.73 M → 7.14 M | 1.25 |
| unicode | 4.97 M → 7.53 M | 1.52 | 4.23 M → 5.23 M | 1.24 |
| sgr | 7.05 M → 11.23 M | 1.59 | 6.22 M → 7.94 M | 1.28 |

Reading: E20 always executes more instructions (it blends zero-coverage pixels instead of
branching past them). With clang that trade wins in wall time on macOS (+12–17 %, E20), so Ir is
not the cost model here: the branchy loop's mispredictions are invisible to Ir. GCC's increase is
twice clang's (4-lane vectors vs 16), so a Linux/GCC wall-time regression is plausible but **not
established**. Decision stays open for native Linux timing; the per-compiler loop selection in
E24's note is the prepared fallback.
Follow-up (conservative, not an optimisation claim): the branch-free loop is now compiled only by
clang (`#if defined(__clang__)`); GCC builds use the pre-E20 branches again, restoring Linux/GCC to
its previously measured behaviour until native Linux timing decides. Same pixels by the E20 lemma;
`test_blend_exact_ends` covers both paths (gcc and clang debug gates 18/18 in the Linux VM; macOS
checksums unchanged).

## E25 — drop the menu separator (start-up) — REJECTED (reverted)
Start-up phases (`AER_TRACE_STARTUP`, 3 runs): "window requested" (AppKit set-up in
`aer_win_open`) is 125–166 ms; everything aer does after it (font, configure, first frame) is
~6 ms. `malloc_history` showed `+[NSMenuItem separatorItem]` loading the SF Symbols catalog, so
the cosmetic separator was removed. A/B (15 interleaved rounds, first frame): median 164.6 vs
171.0 ms, minimum 128.6 vs 124.6: within noise, not kept. A Time Profiler trace of a whole
start-up (185 samples) is spread across the Objective-C runtime (method lookup, `objc_msgSend`),
dyld and Mach messaging; no aer symbol appears. Start-up is at the AppKit floor.

## E26 — bounded non-blocking read retry (20 µs) mid-flood — REJECTED (reverted)
Idea from Prop. 14: per 1 KiB round trip, a sleep/wake through the run loop may cost more than
the writer's refill, so retry the read for up to 20 µs after bytes arrived (never when idle).
A/B (`ab3.py`, 12 rounds; Chrome helpers used ~230 % CPU throughout, absolute numbers depressed,
interleaving keeps the ratio fair): ascii 42.4 vs 42.5 MiB/s, scroll 39.7 vs 43.7 MiB/s
(`docs/benchmarks/mac/throughput-2026-12-08/ab-e26-spin-*.json`). No gain. With E22, two
experiments on the flood-throughput bottleneck are rejected: stop per the loop rule; the bound
stays Prop. 14.

## E27 — unpaced first commit after a key (macOS) — ACCEPTED
Bottleneck: key → commit p95/p99 ≈ one refresh, caused by pacing anchored at the last commit
(MACOS-PORT Prop. 15 proves the visible cost equals the wait). Change (`src/platform/macos/win_mac.m`):
`keyDown` sets `key_urgent`; `aer_win_frame_pending` returns false while it is set; a commit
clears it. Shared code and Linux untouched. Workload: `docs/benchmarks/mac/latency-2026-12-09/`
(`keys.c` posts 300 key events 3–28 ms apart to `cat` in raw mode; `klab.sh`, 6 interleaved
rounds, AC power).
| | p50 | p95 | p99 |
|---|---|---|---|
| before | 0.37–0.44 ms | 7.27–8.63 ms | 9.50–10.72 ms |
| E27 | 0.36–0.38 ms | 1.30–2.97 ms | 4.94–8.83 ms |
p95 median 8.09 → 2.06 ms (3.9×), better in 6/6 rounds (p = 0.031), p99 better in 6/6. Gates:
macOS debug, sanitize, release 16/16.

## Quiet-machine re-baseline (2026-12-09, browser closed, AC power)
`ab3.py`, 8 rounds, HEAD build: ascii 94.6 MiB/s (sd 37 ms of 338), unicode 64.8 (sd 6.8 of 494),
sgr 95.0, scroll 90.6. Bare PTY floor (`throughput-2026-12-09/ptydrain.c`, cat → bare reader,
no parsing): 162–164 MiB/s ascii, 168–171 unicode. So on a quiet machine aer is *not* at the
kernel floor for floods: per MiB, unicode 15.4 ms = ~6 ms floor + 8.1 ms read+parse (`pump_ms`)
+ 0.5 ms render + loop; ascii 10.6 ms = 6 + 4.3 + 0.3 + loop. The earlier "no unicode penalty"
note (MACOS-PORT, Unicode floods) was noise from a loaded machine; corrected there. Core alone
(`bench_ch.c`, 1015-byte feeds as the PTY delivers, 80×24): unicode 193 MiB/s (5.2 ms/MiB,
~8 ns per cell), ascii 379 MiB/s (2.6 ms/MiB). Profile of the core on unicode: print_text 23 %,
print_ascii 11 %, memmove 11 %, wcwidth 11 %, scrollback push 16 %, parser_feed 8 %.

## E28 — ThinLTO release build — REJECTED (screening)
`-DCMAKE_INTERPROCEDURAL_OPTIMIZATION=ON`: core unicode 183.4–184.2 → 189.7–191.7 MiB/s (+3.5 %,
5 rounds, one outlier 162), ascii unchanged. Core is ~35 % of unicode wall time, so ≈ +1 % end to
end: below the acceptance rule. Not taken.

## E29 — one dirty mark per run in aer_grid_print_text — REJECTED
Hypothesis: the per-character `t->dirty[cy] = 1` byte store may alias every field of `t`, forcing
reloads of cx/cy/pending_wrap/rows each character. Deferred the mark to once per run (flushed
before any call that can move rows). Core, 6 interleaved rounds, 1015-byte feeds: unicode
+0.6–2.2 % (median +1.0 %), ascii ±0.6 %. Not significant at the end-to-end scale. Reverted.

Two rejections on the unicode-parse bottleneck: stop micro-tuning. Alternative design (not
started, needs owner priority since it changes the shared core and needs the fuzz gate):
**run-based text printing.** Decode a whole printable run (mixed ASCII and UTF-8) into a small
code point + width buffer first (NEON/SSE2 classification of ASCII bytes, scalar for multibyte,
widths via the O(1) table), then write the run's cells with one row lookup, one `fix_halves`
for the span (interior checks are superseded: proof sketch: each per-character right-edge blank
lands on the next character's first cell, which is then overwritten), one dirty mark and one
cursor update. Cost model: per cell from ~8 ns toward the ascii bulk path's ~2.6 ns; bound on the
end-to-end gain from Prop. 14 with the measured split: unicode 15.4 → ≥ 11.8 ms/MiB, at most
+30 % unicode throughput, ascii unchanged.

## E30 — branch-free UTF-8 decode in the text fast path — REJECTED
Hypothesis: in mixed text the sequence length changes per character, so the decoder's length
branches mispredict (~4 ns each on M2), a large part of the ~8 ns per unicode cell. Change: a
table-driven decoder (length from `lead >> 3`, masks/shifts/range bounds per length, one validity
test) for the first n−4 bytes; the old chain for the last three. Core, 5 interleaved rounds,
1015-byte feeds, 80×24: unicode 191.7–194.7 → 138.5–163.4 MiB/s (−16 %), ascii unchanged.
Reverted. Lesson: the table loads and the work done for all lengths cost more than the branches
saved, so misprediction is not the dominant unicode cost either.

Status of the unicode-parse bottleneck: three hypotheses measured and rejected (call overhead
E28 +3.5 % core, aliasing reloads E29 +1 %, mispredicted length branches E30 −16 %). The
run-based design above attacks per-cell bookkeeping, which E29 already suggests is small. Next
step before any further change: attribute the ~8 ns per cell with hardware counters
(instructions, branch misses, L1D misses per cell; Instruments "CPU Counters"), then pick the
term that dominates. Until then no further micro-changes on this path.

### Hardware-counter attribution of the unicode core (2026-12-09)
Instruments "CPU Counters", mode CPU Bottlenecks, on `bench_ch` (1015-byte feeds, 80×24, 4× the
suite file). Mean share of cycles per slot (the export does not name the slots; labels inferred
from how each slot moves between the two workloads):
| slot | unicode | ascii | inferred meaning |
|---|---|---|---|
| 0 | 47.8 % | 55.9 % | useful (retiring) |
| 1 | 3.2 % | 9.7 % | delivery (front end) |
| 2 | 17.9 % | 9.3 % | discarded (bad speculation) |
| 3 | 31.1 % | 25.1 % | processing (back end, memory) |
No term dominates. Bad speculation, the only term that grows sharply with unicode, bounds any
branch-removal win at ~18 % of core time ≈ 6 % end to end (core is ~35 % of unicode flood wall
time), and E30 shows removing it by table work costs more. Stop condition met for this
bottleneck: the remaining gains are below the acceptance rule. The run-based design stays
recorded but is not expected to pass.
