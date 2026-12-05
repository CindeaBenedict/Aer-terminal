/* Public nt_term API (include/nt/term.h). */
#include <stdlib.h>
#include <string.h>

#include "internal.h"

nt_term *nt_term_new(uint16_t cols, uint16_t rows, size_t scrollback_bytes)
{
    if (cols == 0 || rows == 0 || cols > NT_TERM_MAX_DIM || rows > NT_TERM_MAX_DIM) return NULL;
    nt_term *t = calloc(1, sizeof *t);
    if (!t) return NULL;
    t->cols = cols;
    t->rows = rows;
    t->dirty = malloc(rows);
    t->tabs = malloc(cols);
    if (!t->dirty || !t->tabs || nt_grid_alloc(&t->grid[0], cols, rows) || nt_grid_alloc(&t->grid[1], cols, rows)) {
        nt_term_free(t);
        return NULL;
    }
    t->sb.budget = scrollback_bytes;
    nt_reset_state(t);
    return t;
}

void nt_term_free(nt_term *t)
{
    if (!t) return;
    nt_grid_free(&t->grid[0]);
    nt_grid_free(&t->grid[1]);
    nt_sb_clear(&t->sb);
    nt_marks_free(&t->marks);
    free(t->dirty);
    free(t->tabs);
    free(t);
}

void nt_term_feed(nt_term *t, const uint8_t *buf, size_t len)
{
    if (t && buf && len) nt_parser_feed(t, buf, len);
}

int nt_term_resize(nt_term *t, uint16_t cols, uint16_t rows) { return nt_grid_resize(t, cols, rows); }

uint16_t nt_term_cols(const nt_term *t) { return t->cols; }
uint16_t nt_term_rows(const nt_term *t) { return t->rows; }

const nt_cell *nt_term_row(const nt_term *t, uint16_t y)
{
    if (y >= t->rows) return NULL;
    return t->grid[t->cur].rows[y];
}

nt_cursor nt_term_get_cursor(const nt_term *t)
{
    nt_cursor c = {t->cx, t->cy, t->cursor_style, (t->modes & NT_MODE_CURSOR_VISIBLE) != 0, t->cursor_blink};
    return c;
}

uint32_t nt_term_modes(const nt_term *t) { return t->modes; }

bool nt_term_row_dirty(const nt_term *t, uint16_t y) { return y < t->rows && t->dirty[y]; }
void nt_term_clear_damage(nt_term *t) { memset(t->dirty, 0, t->rows); }

size_t nt_term_take_response(nt_term *t, uint8_t *out, size_t cap)
{
    size_t n = t->resp_len < cap ? t->resp_len : cap;
    for (size_t i = 0; i < n; i++) out[i] = t->resp[(t->resp_head + i) % NT_RESP_MAX];
    t->resp_head = (t->resp_head + n) % NT_RESP_MAX;
    t->resp_len -= n;
    return n;
}

const char *nt_term_title(nt_term *t, bool *changed)
{
    if (changed) *changed = t->title_changed;
    t->title_changed = false;
    return t->title;
}

unsigned nt_term_take_bell(nt_term *t)
{
    unsigned b = t->bell;
    t->bell = 0;
    return b;
}

size_t nt_term_history_lines(const nt_term *t) { return t->sb.count; }

const nt_cell *nt_term_history_row(const nt_term *t, size_t idx, uint16_t *len)
{
    static const nt_cell none[1] = {{0, 0, 0, 0, 0}};
    if (idx >= t->sb.count) {
        if (len) *len = 0;
        return NULL;
    }
    uint16_t l;
    const nt_cell *c = nt_sb_line(&t->sb, idx, &l);
    if (len) *len = l;
    return c ? c : none;
}

const nt_unsupported *nt_term_unsupported(const nt_term *t) { return &t->unsup; }
