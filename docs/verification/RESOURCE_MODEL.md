# nt_core resource model

Status: derived by hand from the code at the commit that introduced it, and **checked by
tests**, not by a machine-checked proof. Frama-C/CBMC are not installed (STATUS blocker 5); when
they are, the invariants below are the intended ACSL contracts for `nt_sb_push` and friends.

Notation: C = columns, R = rows (1 ≤ C, R ≤ 4096), B = scrollback budget in bytes,
s = sizeof(nt_cell) = 16, e = sizeof(nt_sbline) = 16 (8-byte start, 2-byte len, padding).

## Heap owned by one nt_term
| Object | Bytes | Allocations |
|---|---|---|
| struct nt_term (incl. parser, 4 KiB OSC buffer) | sizeof(nt_term) = 4 960 (x86-64, gcc/clang) | 1 |
| primary + alternate grid cells | 2·R·C·s | 2 |
| row-pointer rings | 2·R·8 | 2 |
| dirty bytes, tab stops | R + C | 2 |
| scrollback arena | ccap·s | 1 (first push) |
| scrollback index | nmax·e | 1 (first push) |

with nmax = max(1, ⌊B/256⌋) and ccap = ⌊(B − nmax·e)/s⌋ (no scrollback if B < e).

**Bound.** M(R, C, B) = sizeof(nt_term) + 32·R·C + 17·R + C + U, where
U = ccap·s + nmax·e ≤ B (exact accounting: `sb.used`, constant after setup). There are exactly
9 heap allocations per terminal during its lifetime, except `nt_term_resize`, which allocates the
new grids before freeing the old ones (transient peak 2× the grid term). Allocator per-chunk
overhead (≤ 16 B per allocation for glibc) adds ≤ 144 B. Example, 120×40 with B = 8 MiB:
153 600 + 680 + 160 + 8 388 608 + 4 960 bytes ≈ 8.15 MiB worst case. Pages of the arena are touched
only as history fills, so RSS grows with use, up to that bound.

Previous design (per-line `malloc`): the accounted `used` stayed ≤ B, but each line also cost
malloc rounding and header bytes that were not counted (for 1-cell lines, 48 B real vs 32 B
counted). Measured: 200 000 one-cell lines with B = 8 MiB reached 12.1 MiB peak RSS, against
6.4 MiB with the arena (`docs/performance/EXPERIMENTS.md`, E6).

## Scrollback invariants (`src/core/internal.h`, `nt_sb_push`)
Positions are virtual (monotonic uint64 cell counters); physical index = pos mod ccap.
1. 0 ≤ count ≤ nmax; the live lines are lines[head … head+count) (mod nmax), oldest first.
2. Starts are non-decreasing in age order; start(L) + len(L) ≤ tail for every live line L.
3. tail − start(oldest) ≤ ccap.
4. No line straddles the physical end: start(L) mod ccap + len(L) ≤ ccap.
5. From 2–4: any two live lines occupy disjoint physical cell ranges, so a push never
   overwrites a live line.
6. used = ccap·s + nmax·e ≤ B.
7. A line with len ≤ ccap is always stored and is the newest live line after its push.

Proof sketch for 3 after a push of length ℓ: start′ = tail, or the next multiple of ccap if
(tail mod ccap) + ℓ > ccap, so start′ − tail < ccap. The loop evicts the oldest line while
end′ − start(oldest) > ccap, where end′ = start′ + ℓ, and stops at count = 0 or when the bound
holds. After the store the new line is the oldest or later, and tail′ = end′, so (3) holds;
with count = 0 it holds because ℓ ≤ ccap. (5) follows because the live lines lie in
[start(oldest), tail′), a window of length ≤ ccap that maps injectively onto physical indices,
and (4) keeps each line contiguous.

Termination and cost: the eviction loop runs at most count iterations; each evicted line was
pushed once, so eviction is amortised O(1) per push, and a push is O(ℓ) for the copy plus O(C)
worst case for the trim scan. No allocation after the first push.

Overflow: tail grows by at most ℓ + ccap − 1 < 2·ccap per push; with ccap < 2^60, 2^64 is not
reachable in any realistic session (≥ 2^63 cells written). Not formally excluded.

Checked by: `test_sb_model` (model-based: exact content of every retained line, 1–7 above,
pairwise physical disjointness, 10 budgets from 16 B to 64 KiB × 4 widths × 3000 pushes);
mutation-tested (weakening the eviction bound by one cell, or removing the lap skip, both
fail); 60 s libFuzzer under ASan/UBSan; `test_scrollback`.

## Width table
`nt_wcwidth`: 11 264 B of rodata, O(1): one range check, two dependent loads, shift/mask.
Exhaustively checked against the reference range tables for all 0x110001 inputs plus edges.
