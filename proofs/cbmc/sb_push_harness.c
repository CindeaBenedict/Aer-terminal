/* CBMC: scrollback push (src/core/grid.c sb_push_cells, sb_setup, aer_sb_line).
 * Inductive step: from ANY state satisfying invariants 1-4 of docs/verification/RESOURCE_MODEL.md
 * (sizes bounded: nmax <= SB_NMAX, ccap <= SB_CMAX), one push of any length keeps 1-4, the new
 * line is stored exactly (7), and no cell of a surviving line changes (5). Because the step starts
 * from an arbitrary invariant state, the result holds for any number of pushes, within the bounds.
 * Positions are normalised by a translation argument (below) so the SAT problem stays small. */
#include "../../src/core/grid.c"

#if !defined(SB_NMAX) || !defined(SB_CMAX)
#error "define SB_NMAX and SB_CMAX (one case of the split; see run.sh)"
#endif

size_t nondet_size(void);
uint64_t nondet_u64(void);
uint16_t nondet_u16(void);
uint32_t nondet_u32(void);

/* Ring index; head < nmax and k < nmax, so one conditional subtraction equals % nmax (cheaper for SAT). */
static aer_sbline *nth(const aer_scrollback *sb, size_t k)
{
    size_t i = sb->head + k;
    return &sb->lines[i >= sb->nmax ? i - sb->nmax : i];
}

/* Typed cell equality (aer_cell is three uint32 words; see term.h). Used instead of memcmp: CBMC
 * 6.6.0 reported a spurious byte mismatch for memcpy+memcmp on this struct array (see CBMC.md). */
static bool cell_eq(const aer_cell *a, const aer_cell *b)
{
    return a->w_[0] == b->w_[0] && a->w_[1] == b->w_[1] && a->w_[2] == b->w_[2];
}

static bool inv(const aer_scrollback *sb)
{
    if (!(sb->nmax >= 1 && sb->ccap >= 1 && sb->head < sb->nmax && sb->count <= sb->nmax)) return false;
    /* Written so that evaluating it on an arbitrary (not yet assumed) state cannot overflow. */
    for (size_t k = 0; k < sb->count; k++) {
        const aer_sbline *l = nth(sb, k);
        if (l->nspan != 0) return false; /* spans are not produced yet (nspan stays 0) */
        if ((size_t)l->len + l->nspan > sb->ccap) return false;
        if (l->start > sb->tail || (size_t)l->len + l->nspan > sb->tail - l->start) return false;   /* 2 */
        if (k > 0 && nth(sb, k - 1)->start > l->start) return false;        /* 2: age order */
        if (sb->tail - nth(sb, 0)->start > sb->ccap) return false;          /* 3 (start0 <= tail by k=0) */
        if (l->len && l->start % sb->ccap + l->len + l->nspan > sb->ccap) return false; /* 4 */
    }
    return true;
}

int main(void)
{
    aer_scrollback sb;
    memset(&sb, 0, sizeof sb);
    /* Case split: run.sh proves every pair 1 <= nmax <= 4, 1 <= ccap <= 8 as its own run with
     * constant sizes (-DSB_NMAX=n -DSB_CMAX=c). Constant divisors keep the SAT problem small, and
     * constant-size objects avoid a CBMC 6.6.0 defect with symbolic-size memcpy (cbmc_memcpy_repro.c). */
    sb.nmax = SB_NMAX;
    sb.ccap = SB_CMAX;
    /* Exactly-sized objects (as sb_setup allocates them), so bounds checks are against nmax/ccap. */
    sb.lines = malloc(SB_NMAX * sizeof *sb.lines);
    sb.cells = malloc(SB_CMAX * sizeof *sb.cells);
    __CPROVER_assume(sb.lines && sb.cells);
    sb.head = nondet_size();
    sb.count = nondet_size();
    sb.tail = nondet_u64();
    __CPROVER_assume(sb.tail < ((uint64_t)1 << 62)); /* overflow excluded by assumption (see doc) */
    for (size_t i = 0; i < sb.nmax; i++) { sb.lines[i].start = nondet_u64(); sb.lines[i].len = nondet_u16(); sb.lines[i].nspan = 0; sb.lines[i].meta = nondet_u32(); }
    __CPROVER_assume(inv(&sb));
    /* WLOG translation (see docs/verification/CBMC.md): sb_push_cells, sb_evict_oldest and aer_sb_line
     * use positions only through `pos % ccap`, differences and `pos + len`, all unchanged when every
     * live position and tail move by the same multiple of ccap; moving down cannot overflow. So any
     * state with tail < 2^62 behaves like one whose oldest live start (or tail, when empty) is < ccap. */
    __CPROVER_assume((sb.count ? nth(&sb, 0)->start : sb.tail) < sb.ccap);

    /* A witness cell inside some live line, to check it survives unchanged. */
    size_t wk = nondet_size(), wo = nondet_size();
    bool have_w = sb.count > 0 && wk < sb.count && wo < nth(&sb, wk)->len;
    uint64_t wstart = 0;
    aer_cell wval = {0};
    size_t wphys = 0;
    if (have_w) {
        wstart = nth(&sb, wk)->start;
        wphys = (size_t)(wstart % sb.ccap) + wo;
        wval = sb.cells[wphys];
    }

    size_t len = nondet_size();
    /* Every len > ccap takes the same early return (one comparison), so ccap_max + 1 covers it. */
    __CPROVER_assume(len <= SB_CMAX + 1);
    aer_cell row[SB_CMAX + 1]; /* uninitialised: arbitrary content; the push reads row[0..len) */
    size_t old_count = sb.count, old_nmax = sb.nmax, old_ccap = sb.ccap;
    aer_sbline *old_lines = sb.lines;
    aer_cell *old_cells = sb.cells;

    uint32_t meta = nondet_u32();
    sb_push_cells(&sb, row, len, meta);

    __CPROVER_assert(inv(&sb), "invariants 1-4 preserved");
    __CPROVER_assert(sb.lines == old_lines && sb.cells == old_cells && sb.nmax == old_nmax && sb.ccap == old_ccap,
                     "no reallocation, sizes constant");
    if (len <= old_ccap) {
        __CPROVER_assert(sb.count >= 1, "7: line stored");
        const aer_sbline *nl = nth(&sb, sb.count - 1);
        __CPROVER_assert(nl->len == len && nl->start + len == sb.tail, "7: newest line is the pushed one");
        __CPROVER_assert(nl->nspan == 0 && nl->meta == meta, "7: row metadata stored with the line");
        size_t q = nondet_size();
        if (q < len) __CPROVER_assert(cell_eq(&sb.cells[nl->start % sb.ccap + q], &row[q]), "7: content copied");
    } else {
        __CPROVER_assert(sb.count == old_count, "overlong line dropped, state unchanged");
    }
    /* 5: a line that is still live (its start is at or after the new oldest start, and it is not
     * the new line) keeps its cells. */
    if (have_w && sb.count > 0) {
        bool survived = false;
        size_t nold = len <= old_ccap ? sb.count - 1 : sb.count; /* lines older than the new one */
        for (size_t k = 0; k < nold; k++)
            if (nth(&sb, k)->start == wstart && nth(&sb, k)->len > wo) survived = true;
        if (survived) __CPROVER_assert(cell_eq(&sb.cells[wphys], &wval), "5: live line not overwritten");
    }
    /* aer_sb_line returns a pointer whose whole line lies inside the arena. */
    size_t idx = nondet_size();
    if (idx < sb.count) {
        uint16_t l;
        const aer_cell *p = aer_sb_line(&sb, idx, &l);
        if (l) { volatile aer_cell a = p[0], b = p[l - 1]; (void)a; (void)b; }
    }
    return 0;
}
