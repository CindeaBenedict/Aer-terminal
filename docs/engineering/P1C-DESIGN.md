# P1c design: row metadata, styled/coloured underlines, OSC 8, OSC 133
nt-architect, 2026-12-07, base ca6fd2c (read-only analysis; file:line refs are to that commit).
Status: **lead-accepted for steps 1–2**; steps 3–5 and the owner decisions in §8 are open.

## Verdict
The cell stays 12 B and `aer_sbline` stays 16 B.
- Each row gets a 32-bit metadata word. WRAPPED moves out of cell bit 23 into it, and the OSC 133
  marks are stored there.
- Bit 23 is reused as `AER_CELL_EXT`: the cell has decorations stored outside it.
- On screen, decorations live in a lazily allocated per-grid slab (8 B per cell). In history
  they are span records stored right after the line's cells in the arena.
- Plain print paths gain at most one test per span or call.

## 1. Layout
**Cell** (term.h:33-47), w0:
| bits | content |
|---|---|
| 0–20 | code point |
| 21 | WIDE |
| 22 | WIDE_SPACER |
| 23 | **EXT** (was WRAPPED) |
| 24–31 | attrs |

- `AER_ATTR_UNDERLINE` means underlined in any style.
- w1 and w2 are unchanged. An all-zero cell is still blank.
- `cell_blank` (grid.c:70-74) tests the same bit, so trimming is bit-identical.

**Decoration value** `aer_ext` (8 B): `uint32 ul; uint32 link`.
- `ul` bits 0–25 hold the underline colour (`AER_COLOR_*`; DEFAULT means fg).
- `ul` bits 26–28 hold the style: 0 single, 2 double, 3 curly, 4 dotted, 5 dashed.
- `link`: 0 means none.
- A plain `SGR 4` normalises to `ul == 0`, so the cell gets no EXT bit.

**Row metadata word**, the same on screen and in history:
| bit(s) | name | meaning |
|---|---|---|
| 0 | `AER_LINE_WRAPPED` | the row soft-wrapped into the next |
| 1 | `AER_LINE_PADDED` (internal) | the last cell is wide-char padding; replaces `{cp 0, flags==WRAPPED}` at grid.c:558-560,604 |
| 2 | `AER_LINE_EXT` (internal) | screen: a hint; history: `nspan > 0` |
| 3 | reserved | compact-history PLAIN (E19b) |
| 4 | `PROMPT` | OSC 133;A |
| 5 | `INPUT` | OSC 133;B |
| 6 | `OUTPUT` | OSC 133;C |
| 7 | `DONE` | OSC 133;D |
| 8 | `STATUS` | D carried a numeric status |
| 16–23 | exit status | values over 255 stored as 255 |

All other bits are reserved and zero.

**Where each structure lives**
- `aer_grid` gains `uint32_t *meta` (a ring permuted in lockstep with `rows`) and `aer_ext *ext`.
  - `ext` is NULL until the pen first becomes non-default, then holds `rows*cols` entries for
    both grids, indexed by `cell_ptr - g->cells`.
  - It is allocated in `sgr()` / OSC 8, so print paths never allocate. If allocation fails, the
    pen stays plain.
- `aer_sbline` becomes `{u64 start; u16 len; u16 nspan; u32 meta}`, still 16 B
  (`_Static_assert`). A history line occupies `len + nspan` arena slots.
- History span record: one cell-sized slot, `w0 = x0 | x1<<16`, `w1 = ul`, `w2 = link`. Records
  are sorted, disjoint and maximal.
- `aer_term` gains `pen_ul`, `pen_link`, `pen_ext`, `pen_ext_on` and `aer_links links`.
  `aer_saved` gains `ul`.
- Link table:
  - entries `{u32 off; u16 uri_len; u8 id_len; u8 live; u32 hash}` plus a byte pool (id, then
    URI);
  - open-addressing `uint16_t` hash, 32768 slots, probe cap 32;
  - caps: 16383 ids, 1 MiB pool, about 1.27 MiB worst case, nothing allocated before the first
    link;
  - the intern key is (id, URI).

## 2. Maintenance by operation
**WRAPPED**
- `wrap_now` (grid.c:311-317) sets `meta[cy] |= WRAPPED`.
- WRAPPED is cleared whenever the row's **last cell** is overwritten:
  - the last-column branches of `print_ascii` (530), `print_text` (489) and `aer_grid_print`
    (436);
  - `fix_halves` when the partner is at `cols-1` (308);
  - erase when `x1 == cols` (182-191);
  - ICH/DCH (206-232).

**Print**
- A plain pen needs no change: cell stores clear EXT themselves.
- With a decorated pen:
  - `print_ascii` adds EXT to the template, fills `ext[x..x+span)` and sets the row's EXT once
    per span;
  - `print_text` bails out to the slow path when `t->pen_ext_on`;
  - `aer_grid_print` handles it per character, including the wide spacer.
- Combining marks keep the flags.

**Other operations**
- Erase, `fix_halves` and blanks clear EXT through the cell store.
- ICH/DCH memmove the slab range alongside the cells when the row has EXT.
- Scroll up/down: one helper rotates `rows` and `meta` together. Recycled rows get `meta = 0`.
- `aer_sb_push(meta)`:
  - `len = (meta & WRAPPED) ? cols : trim`;
  - if the row has EXT, build spans and set `nspan`.

**Reflow** (grid.c:592-806)
- `rf_row` returns meta and ext. `rf_wrapped` / `rf_eff` test WRAPPED and PADDED, and the
  `rf_trim` WRAPPED loop goes away.
- Ext is copied into a parallel `xbuf`.
- Bits 4–8 and the status of a source row go to the new row that receives that row's first
  placed cell (OR; the last D wins).
- The last screen row clears WRAPPED and PADDED.
- `xbuf` and the slabs are allocated next to `buf` (851), before the commit point (904).

**Resize without reflow and `copy_alt`**: copy meta and slab prefixes, expanding history spans
when lines are pulled back. Drop WRAPPED and PADDED when the width changes.

**RIS**: clear meta, `pen_ul` and `pen_link`; keep the link table. **ED 3**: drops spans together
with their lines.

**OSC 133**: sets the flag on `meta[cy]` of the current grid. Semantic bits are cleared only by
scroll recycle, ED 2/3 and RIS (not by EL or ED 0/1).

**Memory bounds**
- meta: 4 B per row per grid.
- slab: at most 8 B per cell per grid, only after decorations are first used.
- spans: inside the existing scrollback byte budget.
- link table: at most about 1.27 MiB.

## 3. OSC 8
**Parsing**
- Format `8;params;URI`. Params are `:`-separated `key=value`; only `id=` is kept.
- An empty URI closes the link.
- Invalid input closes the current link instead of keeping an older one:
  - bytes outside 0x20–0x7e, a URI over 2083 B, or an id over 250 B;
  - intern failure, or an overflowed OSC 8 (needs a hook at parser.c:278).
- The link is independent of SGR: SGR 0 and DECSTR keep it.

**Lifetime**: drop new links when the table is full (v1). **Step 5**: mark-and-sweep GC with
stable ids, run only on an intern miss when full and amortised against the bytes fed since the
last GC.

**GUI**
- `aer_term_row_decos` / `aer_term_history_decos` return sorted `[x0,x1)` ranges.
- `aer_term_link(t, id, buf, cap, &has_id)` returns a copy of the URI.
- Ids are valid only until the next feed or resize, so the GUI keeps URI copies, not ids.

**Threats**
- Spoofing: show the URI on hover; opening needs a modifier and a click; never auto-open.
- Schemes: proposed allowlist is http, https, mailto, and `file://` only with an empty host,
  `localhost` or this host.
- Opening: through execve argv or the OpenURI portal, never a shell.
- `file://` targets such as `.desktop` files or executables need nt-security's decision.
- Id collisions are harmless because the key includes the URI.
- Never log URIs.
- OSC 133 marks and exit statuses are forgeable: automation must never trust them.

## 4. Cost and measurement
- Expected cost:
  - `print_ascii`: one well-predicted test per span;
  - `print_text`: one OR per call;
  - `scroll`: an extra `rows*4` B memmove per LF;
  - `sgr()`: recomputes the pen only when 0/4/21/24/58/59 was seen.
- Measure each step with
  `python3 -I tools/bench/ab.py BASE/bench_core CAND/bench_core docs/benchmarks/v2/ab-p1c-<step>.json $SCRATCH/suite/{ascii,sgr,unicode,scroll,mixed,holdout} --runs 15 --cpu 2`.
  No workload may have a CI upper bound below 1.
- Also check:
  - the `bench_render` checksum is identical;
  - `test_sb_retention` is identical;
  - idle PSS and startup are unchanged;
  - the stripped size.

## 5. Rejected alternatives
| alternative | reason |
|---|---|
| 16 B cell | E16: ascii +7.4%, retention −33% |
| 8 B cell with an interned style | ADR-0003 already rejects it |
| decoration id in the mark field | exhausts 4095 never-freed ids |
| taking a mark-id bit | loss of public capability |
| per-row ranges without a cell bit | clipping at every write site |
| separate history ext ring | second eviction coupling |
| header cell per row | breaks the slab memset |
| `{cells*, meta}` ring | doubles rotation and touches every `rows[y]` site |
| per-open anonymous link ids | unbounded growth |
| keyed hash | needs getrandom; the probe cap already bounds the work |
| column-0 flag for OSC 133 | the prompt overwrites it |
| C/D column positions | no room in `sbline` |

## 6. ADR-0003 amendment (proposed)
Row metadata word: on screen a ring permuted with the row pointers; in history in `aer_sbline`
`{u64 start; u16 len; u16 nspan; u32 meta}` (16 B).

Bits: 0 WRAPPED, 1 PADDED, 2 EXT, 3 reserved, 4–8 OSC 133, 16–23 status.

- WRAPPED leaves the cell and is cleared whenever the row's last cell is overwritten.
- Cell w0:23 becomes EXT. Its decorations live in a lazy 8 B-per-cell slab on screen and in
  span records after the line's cells in history.
- `sizeof(aer_cell)` stays 12.
- Links are interned by (id, URI) under fixed bounds.
- Acceptance: the refactor first, with byte-identical history and render checksums; then each
  feature with negative and bound tests, fuzzing and an A/B showing no regression.

## 7. Plan
1. Row metadata, moving WRAPPED out of the cell (pure refactor).
2. OSC 133 A/B/C/D and the accessors; then GUI prompt navigation and copy-last-output.
3. Underlines: SGR 4:0–5, 21, 24, 58 in all forms, and 59; DECSC/DECRQSS; slab and spans;
   render styles.
4. OSC 8: threat review first, then the core table and API, then GUI hover, modifier-click and
   the allowlisted opener.
5. Link GC.

The test lists are in the architect report summarised in STATUS (P1c).

## 8. Owner decisions (open)
1. The ADR amendment.
2. The public API changes.
3. The link-open policy.
4. The link bounds, and GC or drop-when-full for v1.
5. OSC 133 erase semantics.
6. Ordering against E19b.
7. What DECSC saves.

Lead interim choices for steps 1–2 follow the proposals above and are reversible before release.
