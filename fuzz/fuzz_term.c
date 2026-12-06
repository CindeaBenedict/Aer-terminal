/* libFuzzer target. First 4 bytes pick geometry and scrollback budget; the rest is fed in
 * input-derived chunks, and after each chunk an input-derived action runs (resize, drain
 * responses/history/damage, invalid resize). */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "nt/term.h"

static void touch(nt_term *t)
{
    uint16_t cols = nt_term_cols(t), rows = nt_term_rows(t);
    volatile uint32_t sink = 0;
    for (uint16_t y = 0; y < rows; y++) {
        const nt_cell *r = nt_term_row(t, y);
        for (uint16_t x = 0; x < cols; x++) {
            sink += r[x].cp;
            /* wide-cell pairing invariant: lead is followed by its spacer, spacer follows a lead */
            if ((r[x].flags & NT_CELL_WIDE) && (x + 1 >= cols || !(r[x + 1].flags & NT_CELL_WIDE_SPACER))) abort();
            if ((r[x].flags & NT_CELL_WIDE_SPACER) && (x == 0 || !(r[x - 1].flags & NT_CELL_WIDE) || r[x].cp)) abort();
            if (r[x].cp >= 0x110000 || (r[x].cp >= 0xd800 && r[x].cp <= 0xdfff)) abort();
        }
        (void)nt_term_row_dirty(t, y);
    }
    nt_cursor c = nt_term_get_cursor(t);
    if (c.x >= cols || c.y >= rows) abort();
    size_t h = nt_term_history_lines(t);
    for (size_t i = 0; i < h; i += 1 + h / 16) {
        uint16_t len;
        const nt_cell *r = nt_term_history_row(t, i, &len);
        if (!r) abort();
        for (uint16_t x = 0; x < len; x++) sink += r[x].cp;
    }
    uint8_t buf[64];
    while (nt_term_take_response(t, buf, sizeof buf)) {}
    bool ch;
    if (strlen(nt_term_title(t, &ch)) > 256) abort();
    (void)nt_term_take_bell(t);
    nt_term_clear_damage(t);
    (void)sink;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    if (size < 4) return 0;
    uint16_t cols = (uint16_t)(1 + (data[0] | (data[1] & 1) << 8) % 200);
    uint16_t rows = (uint16_t)(1 + data[2] % 60);
    size_t budget = (size_t)data[3] * 256;
    nt_term *t = nt_term_new(cols, rows, budget);
    if (!t) return 0;
    data += 4;
    size -= 4;
    while (size) {
        /* chunk length and action derived from first two bytes of the remainder */
        size_t n = 1 + (size > 1 ? data[0] % 64 : 0);
        uint8_t act = size > 1 ? data[1] : 0;
        if (n > size) n = size;
        nt_term_feed(t, data, n);
        data += n;
        size -= n;
        switch (act % 8) {
        case 0: {
            uint16_t nc = (uint16_t)(1 + (act * 7u) % 200), nr = (uint16_t)(1 + (act * 13u) % 60);
            if (nt_term_resize(t, nc, nr) != 0) abort();
            break;
        }
        case 1: touch(t); break;
        case 2: (void)nt_term_resize(t, 0, 5); break; /* must fail cleanly */
        default: break;
        }
    }
    touch(t);
    nt_term_free(t);
    return 0;
}
