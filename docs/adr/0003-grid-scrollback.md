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
