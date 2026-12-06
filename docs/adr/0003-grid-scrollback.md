# ADR-0003: Grid, cells and scrollback
Status: Proposed (M0) — awaiting owner approval

## Decision
- **Cell (16 bytes, M1)**: `uint32_t cp` (code point, or grapheme-table index flag in M2), `uint32_t fg`, `uint32_t bg` (each: 24-bit RGB or palette index + tag bits), `uint16_t attrs`, `uint16_t flags` (wide-lead, wide-spacer, wrapped, dirty-reserved). Simple, aligned, measurable; compaction is an M3 decision driven by profiling.
- **Visible screen**: rows stored as a ring of row pointers into one allocation → scrolling a full-screen region is O(rows) pointer rotation, no cell copying. Per-row dirty bits drive renderer damage.
- **Alternate screen**: separate grid, no scrollback.
- **Scrollback**: a **byte-budgeted** ring of trimmed rows (trailing default-blank cells removed), not a fixed line count × width. Default budget proposed: 8 MiB, configurable; reported separately from core PSS. Lines evicted oldest-first.
- **Wide characters**: lead cell + spacer cell; overwriting either half clears both. Width from generated Unicode tables (East Asian Width + emoji presentation), one function, versioned with the Unicode version.
- **Graphemes**: M1 attaches combining marks to the previous cell only for rendering width 0 handling (stored up to a small fixed limit in a side table is M2). M1 documents this gap.
- **Resize**: M1 truncates/pads without reflow (documented gap); reflow of wrapped lines in M2 using the `wrapped` flag already stored in M1.

## Rationale
16-byte cells keep 200×60 screens at ~190 KiB. A naive 10 000-line × 200-column scrollback would be ~30 MiB, incompatible with the PSS goal; trimming plus a byte budget bounds memory by content, not geometry.

## Verification
Unit tests for scroll regions, wide-char overwrite, wrap/autowrap edge (pending-wrap state), alt-screen swap, resize, scrollback eviction under budget; ASan/UBSan; memory measured with `smaps_rollup` during a fixed flood workload.

## Amendment (M3, 2026-12-05): scrollback storage
Per-line heap allocations were replaced by one circular cell arena plus one index ring, both
sized from the byte budget at the first push (E6 in docs/performance/EXPERIMENTS.md). Same
byte-budget semantics, now exact including allocator overhead; retention is capped at B/256
lines. Invariants: docs/verification/RESOURCE_MODEL.md.

## Amendment (owner-approved 2026-12-06): 12-byte cell, private layout
**Decision.** `aer_cell` becomes three `uint32_t` words (`_Static_assert(sizeof(aer_cell) == 12)`),
built and read only through static inline accessors (`aer_cell_cp/flags/attrs/fg/bg/mark_id`
in `include/aer/term.h`; constructors in `src/core/internal.h`). The field layout is private:
plugins, the session daemon and remote clients must use the accessors, and any serialisation
defines its own wire format (cells are never dumped raw). Layout, shifts and masks only (no C
bitfields: implementation-defined layout):
- w0: bits 0–20 code point (0 = empty) · 21 WIDE · 22 WIDE_SPACER · 23 WRAPPED · 24–31 attrs.
- w1: bits 0–25 fg colour (unchanged `AER_COLOR_*` encoding, kind ≤ 2) · 26–31 mark id bits 0–5.
- w2: bits 0–25 bg colour · 26–31 mark id bits 6–11.
An all-default blank cell stays all-zero bytes (memset fast paths and word-OR trim stay valid).

**Rationale.** 25 % fewer bytes per cell for grid writes, row clears, scrollback copies, reflow
and render reads; 1.33× history lines per MiB of scrollback budget. Precedent for this shape:
foot's 12-byte cell with 24-bit inline colours and per-row side data (design studied only, no
code used). Expected throughput gain is uncertain: E15 showed L1/L2-resident row clears are not
bandwidth-bound; acceptance per change is the ≥ 5 % paired-CI rule or "no regression" plus the
retention gain.

**Rejected for now** (re-open if profiles stay dominated by cell bytes after this change, or if
history retention per MiB becomes a user problem):
- 8-byte cell with an interned style id. Ids stored in byte-budgeted history must stay valid until
  eviction; truecolor half-block output exhausts a 16-bit table within hundreds of lines; per-page
  refcounted tables (Ghostty's approach) need id remapping on every scrollback push.
- Run-length-encoded scrollback: reflow and search read history rows repeatedly.

**Consequences.** Only bit 23 of w0 may be freed later (when WRAPPED moves to row metadata); new
per-cell features need row side data or a format change. Underline styles/colours (SGR 4:x, 58)
and OSC 8 hyperlinks will live in per-row ranges; OSC 133 prompt state in row flags (row
metadata to be added with OSC 133). Verification: accessor-only step first (byte-identical
behaviour), then the layout change with colour/mark bit-bleed tests, existing differential tests,
fuzzing and pixel-identical render checksums.

## Amendment (owner-approved 2026-12-06): compact plain-text history lines
**Decision.** History lines get two storage kinds in the same byte-budgeted arena (the arena becomes a
byte arena):
- **Compact:** the trimmed row has one style (identical fg, bg and attrs in every cell), no mark
  ids, no WIDE or WIDE_SPACER flags, and only code points 0x20–0x7e (or 0 in the blank interior). It
  is stored as 1 byte per cell plus the style once (in the index entry or a 12-byte header).
- **Full:** anything else, stored as 12-byte cells as before.
The WRAPPED flag on the last cell is a per-line bit, so it never forces the full kind. Readers
never get a pointer into the arena: `aer_term_history_row` (public) and `aer_sb_line` (internal)
become copy-out decoders into a caller buffer. Reflow, search, selection and the scrollback view
decode each line they read. Decoding must reproduce byte-identical cells to what a full-cell push
would have stored.

**Rationale (measured, EXPERIMENTS probes P1–P6).** About 45 % of ascii processing time is the
history push. Throughput is bound by history write traffic: a 1 MiB budget gives +9 %, a 64 MiB
budget −40 %. A 44-character plain line writes ~44 B instead of 528 B. Retention per MiB for plain
text rises up to ~12×. The amendment of 2026-12-06 above set this re-open criterion ("profiles stay
dominated by cell bytes"); it is met. This is not run-length encoding: decoding is linear and
branch-light, so repeated reads by reflow and search stay cheap.

**Acceptance.**
- A differential test: the same input pushed through the compact path and through a forced
  full-cell path decodes to identical cells, cursor, wrap state and history line count.
- Fuzzing; reflow, search and model tests unchanged in intent.
- A pinned A/B: ≥ 5 % on the target workload and no regression elsewhere; a retention test.
