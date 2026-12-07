/* CBMC 6.6.0 tool defect repro (not an aer harness; not run by run.sh). This program is correct, yet
 * `cbmc cbmc_memcpy_repro.c` reports "copied: FAILURE" when the source and destination are heap
 * objects of symbolic size. Hence sb_push_harness.c uses constant-size allocations per case. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
typedef struct { uint32_t w_[3]; } cell;
size_t nondet_size(void);
int main(void)
{
    size_t c = nondet_size(); __CPROVER_assume(c >= 1 && c <= 8);
    cell *cells = malloc(c * sizeof *cells);
    __CPROVER_assume(cells != 0);
    size_t n = nondet_size(); __CPROVER_assume(n >= 1 && n <= c);
    cell *row = malloc(n * sizeof *row + 1);
    __CPROVER_assume(row != 0);
    size_t i = nondet_size(); __CPROVER_assume(i < c && i + n <= c);
    memcpy(cells + i, row, n * sizeof *row + 1);
    size_t q = nondet_size();
    if (q < n) __CPROVER_assert(cells[i + q].w_[0] == row[q].w_[0] && cells[i + q].w_[1] == row[q].w_[1] && cells[i + q].w_[2] == row[q].w_[2], "copied");
    return 0;
}
