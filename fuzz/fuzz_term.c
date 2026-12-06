/* libFuzzer target. First 4 bytes pick geometry and scrollback budget; the rest is fed in
 * input-derived chunks, and after each chunk an input-derived action runs (resize, drain
 * responses/history/damage, invalid resize). */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "air/term.h"

static void touch(air_term *t)
{
    uint16_t cols = air_term_cols(t), rows = air_term_rows(t);
    volatile uint32_t sink = 0;
    for (uint16_t y = 0; y < rows; y++) {
        const air_cell *r = air_term_row(t, y);
        for (uint16_t x = 0; x < cols; x++) {
            sink += air_cell_cp(&r[x]);
            /* wide-cell pairing invariant: lead is followed by its spacer, spacer follows a lead */
            if ((air_cell_flags(&r[x]) & AIR_CELL_WIDE) && (x + 1 >= cols || !(air_cell_flags(&r[x + 1]) & AIR_CELL_WIDE_SPACER))) abort();
            if ((air_cell_flags(&r[x]) & AIR_CELL_WIDE_SPACER) && (x == 0 || !(air_cell_flags(&r[x - 1]) & AIR_CELL_WIDE) || air_cell_cp(&r[x]))) abort();
            if (air_cell_cp(&r[x]) >= 0x110000 || (air_cell_cp(&r[x]) >= 0xd800 && air_cell_cp(&r[x]) <= 0xdfff)) abort();
        }
        (void)air_term_row_dirty(t, y);
    }
    air_cursor c = air_term_get_cursor(t);
    if (c.x >= cols || c.y >= rows) abort();
    size_t h = air_term_history_lines(t);
    for (size_t i = 0; i < h; i += 1 + h / 16) {
        uint16_t len;
        const air_cell *r = air_term_history_row(t, i, &len);
        if (!r) abort();
        for (uint16_t x = 0; x < len; x++) sink += air_cell_cp(&r[x]);
    }
    uint8_t buf[64];
    while (air_term_take_response(t, buf, sizeof buf)) {}
    bool ch;
    if (strlen(air_term_title(t, &ch)) > 256) abort();
    (void)air_term_take_bell(t);
    air_term_clear_damage(t);
    (void)sink;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    if (size < 4) return 0;
    uint16_t cols = (uint16_t)(1 + (data[0] | (data[1] & 1) << 8) % 200);
    uint16_t rows = (uint16_t)(1 + data[2] % 60);
    size_t budget = (size_t)data[3] * 256;
    air_term *t = air_term_new(cols, rows, budget);
    if (!t) return 0;
    data += 4;
    size -= 4;
    while (size) {
        /* chunk length and action derived from first two bytes of the remainder */
        size_t n = 1 + (size > 1 ? data[0] % 64 : 0);
        uint8_t act = size > 1 ? data[1] : 0;
        if (n > size) n = size;
        air_term_feed(t, data, n);
        data += n;
        size -= n;
        switch (act % 8) {
        case 0: {
            uint16_t nc = (uint16_t)(1 + (act * 7u) % 200), nr = (uint16_t)(1 + (act * 13u) % 60);
            if (air_term_resize(t, nc, nr) != 0) abort();
            break;
        }
        case 1: touch(t); break;
        case 2: (void)air_term_resize(t, 0, 5); break; /* must fail cleanly */
        default: break;
        }
    }
    touch(t);
    air_term_free(t);
    return 0;
}
