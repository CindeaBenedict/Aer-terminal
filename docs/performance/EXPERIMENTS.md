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
