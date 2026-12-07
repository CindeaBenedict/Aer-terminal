/* CBMC: aer_wcwidth (src/core/wcwidth.c) for EVERY uint32_t input: the stage-1 and stage-2 table
 * indexes are in bounds (stage1 < 0x1100, block < AER_WW_NBLOCKS), the result is in {-1,0,1,2},
 * printable ASCII is 1 and anything above U+10FFFF is -1. (Equality with the reference range
 * tables is checked exhaustively by test_wcwidth_exhaustive; this proves memory safety.) */
#include "../../src/core/wcwidth.c"

uint32_t nondet_u32(void);

int main(void)
{
    uint32_t cp = nondet_u32();
    int w = aer_wcwidth(cp);
    __CPROVER_assert(w >= -1 && w <= 2, "width in {-1,0,1,2}");
    if (cp >= 0x20 && cp < 0x7f) __CPROVER_assert(w == 1, "printable ASCII is 1");
    if (cp > 0x10ffff) __CPROVER_assert(w == -1, "beyond Unicode is -1");
    if (cp <= 0x10ffff) __CPROVER_assert(aer_ww_stage1[cp >> 8] < AER_WW_NBLOCKS, "stage-1 entry names a block");
    return 0;
}
