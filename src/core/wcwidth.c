/* air_wcwidth: O(1) two-stage lookup (wcwidth_lut.h, derived from the range tables in
 * wcwidth_tables.h by gen_wcwidth_lut.py; equivalence is tested exhaustively in test_core).
 * Cost: one bounds check, two dependent loads from 11 KiB of rodata, shift/mask. */
#include "air/term.h"

#include "wcwidth_lut.h"

int air_wcwidth(uint32_t cp)
{
    static const int8_t width[4] = {1, 0, 2, -1};
    if (cp >= 0x20 && cp < 0x7f) return 1;
    if (cp > 0x10ffff) return -1;
    unsigned v = air_ww_stage2[air_ww_stage1[cp >> 8]][(cp & 0xffu) >> 2];
    return width[(v >> ((cp & 3u) * 2u)) & 3u];
}
