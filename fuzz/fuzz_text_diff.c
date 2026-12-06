/* libFuzzer differential target: the ground-state text fast path (aer_grid_print_text) must leave
 * exactly the terminal state the byte-at-a-time decoder leaves, for any input and chunking.
 * First 3 bytes pick geometry; the rest is fed in input-derived chunks to two terminals, one with
 * the fast path disabled; any difference in cells, cursor or history aborts. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "internal.h"

static void same(const aer_term *a, const aer_term *b)
{
    aer_cursor ca = aer_term_get_cursor(a), cb = aer_term_get_cursor(b);
    if (memcmp(&ca, &cb, sizeof ca) || a->pending_wrap != b->pending_wrap) abort();
    for (uint16_t y = 0; y < a->rows; y++)
        if (memcmp(aer_term_row((aer_term *)a, y), aer_term_row((aer_term *)b, y), a->cols * sizeof(aer_cell))) abort();
    size_t h = aer_term_history_lines(a);
    if (h != aer_term_history_lines(b)) abort();
    for (size_t i = 0; i < h; i++) {
        uint16_t la, lb;
        const aer_cell *ra = aer_term_history_row(a, i, &la), *rb = aer_term_history_row(b, i, &lb);
        if (la != lb || (la && memcmp(ra, rb, la * sizeof *ra))) abort();
    }
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    if (size < 3) return 0;
    uint16_t cols = (uint16_t)(1 + data[0] % 120), rows = (uint16_t)(1 + data[1] % 30);
    size_t budget = (size_t)data[2] * 128;
    aer_term *a = aer_term_new(cols, rows, budget), *b = aer_term_new(cols, rows, budget);
    if (!a || !b) { aer_term_free(a); aer_term_free(b); return 0; }
    data += 3;
    size -= 3;
    while (size) {
        size_t n = 1 + data[0] % 61;
        if (n > size) n = size;
        aer_test_no_text_fastpath = false;
        aer_term_feed(a, data, n);
        aer_test_no_text_fastpath = true;
        aer_term_feed(b, data, n);
        aer_test_no_text_fastpath = false;
        data += n;
        size -= n;
    }
    same(a, b);
    aer_term_free(a);
    aer_term_free(b);
    return 0;
}
