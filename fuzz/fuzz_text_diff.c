/* libFuzzer differential target: the ground-state text fast path (air_grid_print_text) must leave
 * exactly the terminal state the byte-at-a-time decoder leaves, for any input and chunking.
 * First 3 bytes pick geometry; the rest is fed in input-derived chunks to two terminals, one with
 * the fast path disabled; any difference in cells, cursor or history aborts. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "internal.h"

static void same(const air_term *a, const air_term *b)
{
    air_cursor ca = air_term_get_cursor(a), cb = air_term_get_cursor(b);
    if (memcmp(&ca, &cb, sizeof ca) || a->pending_wrap != b->pending_wrap) abort();
    for (uint16_t y = 0; y < a->rows; y++)
        if (memcmp(air_term_row((air_term *)a, y), air_term_row((air_term *)b, y), a->cols * sizeof(air_cell))) abort();
    size_t h = air_term_history_lines(a);
    if (h != air_term_history_lines(b)) abort();
    for (size_t i = 0; i < h; i++) {
        uint16_t la, lb;
        const air_cell *ra = air_term_history_row(a, i, &la), *rb = air_term_history_row(b, i, &lb);
        if (la != lb || (la && memcmp(ra, rb, la * sizeof *ra))) abort();
    }
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    if (size < 3) return 0;
    uint16_t cols = (uint16_t)(1 + data[0] % 120), rows = (uint16_t)(1 + data[1] % 30);
    size_t budget = (size_t)data[2] * 128;
    air_term *a = air_term_new(cols, rows, budget), *b = air_term_new(cols, rows, budget);
    if (!a || !b) { air_term_free(a); air_term_free(b); return 0; }
    data += 3;
    size -= 3;
    while (size) {
        size_t n = 1 + data[0] % 61;
        if (n > size) n = size;
        air_test_no_text_fastpath = false;
        air_term_feed(a, data, n);
        air_test_no_text_fastpath = true;
        air_term_feed(b, data, n);
        air_test_no_text_fastpath = false;
        data += n;
        size -= n;
    }
    same(a, b);
    air_term_free(a);
    air_term_free(b);
    return 0;
}
