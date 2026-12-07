/* CBMC: sb_setup (src/core/grid.c) for ANY size_t budget: no arithmetic overflow, nmax >= 1,
 * and invariant 6, used = ccap*sizeof(cell) + nmax*sizeof(line) <= budget. Allocation may fail. */
#include "../../src/core/grid.c"

size_t nondet_size(void);

int main(void)
{
    aer_scrollback sb;
    memset(&sb, 0, sizeof sb);
    sb.budget = nondet_size();
    int r = sb_setup(&sb);
    if (r == SB_OK) {
        __CPROVER_assert(sb.nmax >= 1 && sb.lines != NULL, "index exists");
        __CPROVER_assert(sb.used <= sb.budget, "6: used <= budget");
        __CPROVER_assert(sb.used == sb.ccap * sizeof(aer_cell) + sb.nmax * sizeof(aer_sbline), "6: exact accounting");
        __CPROVER_assert(sb.ccap == 0 || sb.cells != NULL, "arena exists when ccap > 0");
        __CPROVER_assert(sb.count == 0 && sb.head == 0 && sb.tail == 0, "empty");
    } else {
        __CPROVER_assert(sb.lines == NULL && sb.cells == NULL && sb.used == 0, "failure leaves no storage");
    }
    return 0;
}
