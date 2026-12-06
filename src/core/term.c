/* Public air_term API (include/air/term.h). */
#include <stdlib.h>
#include <string.h>

#include "internal.h"

air_term *air_term_new(uint16_t cols, uint16_t rows, size_t scrollback_bytes)
{
    if (cols == 0 || rows == 0 || cols > AIR_TERM_MAX_DIM || rows > AIR_TERM_MAX_DIM) return NULL;
    air_term *t = calloc(1, sizeof *t);
    if (!t) return NULL;
    t->cols = cols;
    t->rows = rows;
    t->dirty = malloc(rows);
    t->tabs = malloc(cols);
    if (!t->dirty || !t->tabs || air_grid_alloc(&t->grid[0], cols, rows) || air_grid_alloc(&t->grid[1], cols, rows)) {
        air_term_free(t);
        return NULL;
    }
    t->sb.budget = scrollback_bytes;
    air_reset_state(t);
    return t;
}

void air_term_free(air_term *t)
{
    if (!t) return;
    air_grid_free(&t->grid[0]);
    air_grid_free(&t->grid[1]);
    air_sb_clear(&t->sb);
    air_marks_free(&t->marks);
    air_osc_end(&t->p);
    free(t->clip);
    free(t->dirty);
    free(t->tabs);
    free(t);
}

void air_term_feed(air_term *t, const uint8_t *buf, size_t len)
{
    if (t && buf && len) air_parser_feed(t, buf, len);
}

int air_term_resize(air_term *t, uint16_t cols, uint16_t rows) { return air_grid_resize(t, cols, rows); }

uint16_t air_term_cols(const air_term *t) { return t->cols; }
uint16_t air_term_rows(const air_term *t) { return t->rows; }

const air_cell *air_term_row(const air_term *t, uint16_t y)
{
    if (y >= t->rows) return NULL;
    return t->grid[t->cur].rows[y];
}

air_cursor air_term_get_cursor(const air_term *t)
{
    air_cursor c = {t->cx, t->cy, t->cursor_style, (t->modes & AIR_MODE_CURSOR_VISIBLE) != 0, t->cursor_blink};
    return c;
}

uint32_t air_term_modes(const air_term *t) { return t->modes; }

bool air_term_row_dirty(const air_term *t, uint16_t y) { return y < t->rows && t->dirty[y]; }
void air_term_clear_damage(air_term *t) { memset(t->dirty, 0, t->rows); }

size_t air_term_take_response(air_term *t, uint8_t *out, size_t cap)
{
    size_t n = t->resp_len < cap ? t->resp_len : cap;
    for (size_t i = 0; i < n; i++) out[i] = t->resp[(t->resp_head + i) % AIR_RESP_MAX];
    t->resp_head = (t->resp_head + n) % AIR_RESP_MAX;
    t->resp_len -= n;
    return n;
}

const char *air_term_title(air_term *t, bool *changed)
{
    if (changed) *changed = t->title_changed;
    t->title_changed = false;
    return t->title;
}

const char *air_term_cwd(const air_term *t, const char **host)
{
    if (host) *host = t->cwd_host;
    return t->cwd;
}

uint8_t *air_term_take_clipboard(air_term *t, size_t *len)
{
    uint8_t *c = t->clip;
    *len = c ? t->clip_len : 0;
    t->clip = NULL;
    t->clip_len = 0;
    return c;
}

unsigned air_term_take_bell(air_term *t)
{
    unsigned b = t->bell;
    t->bell = 0;
    return b;
}

size_t air_term_history_lines(const air_term *t) { return t->sb.count; }

const air_cell *air_term_history_row(const air_term *t, size_t idx, uint16_t *len)
{
    static const air_cell none[1] = {{{0}}};
    if (idx >= t->sb.count) {
        if (len) *len = 0;
        return NULL;
    }
    uint16_t l;
    const air_cell *c = air_sb_line(&t->sb, idx, &l);
    if (len) *len = l;
    return c ? c : none;
}

const air_unsupported *air_term_unsupported(const air_term *t) { return &t->unsup; }
