/* Public aer_term API (include/aer/term.h). */
#include <stdlib.h>
#include <string.h>

#include "internal.h"

aer_term *aer_term_new(uint16_t cols, uint16_t rows, size_t scrollback_bytes)
{
    if (cols == 0 || rows == 0 || cols > AER_TERM_MAX_DIM || rows > AER_TERM_MAX_DIM) return NULL;
    aer_term *t = calloc(1, sizeof *t);
    if (!t) return NULL;
    t->cols = cols;
    t->rows = rows;
    t->dirty = malloc(rows);
    t->tabs = malloc(cols);
    if (!t->dirty || !t->tabs || aer_grid_alloc(&t->grid[0], cols, rows) || aer_grid_alloc(&t->grid[1], cols, rows)) {
        aer_term_free(t);
        return NULL;
    }
    t->sb.budget = scrollback_bytes;
    aer_reset_state(t);
    return t;
}

void aer_term_free(aer_term *t)
{
    if (!t) return;
    aer_grid_free(&t->grid[0]);
    aer_grid_free(&t->grid[1]);
    aer_sb_clear(&t->sb);
    aer_marks_free(&t->marks);
    aer_osc_end(&t->p);
    free(t->clip);
    free(t->dirty);
    free(t->tabs);
    free(t);
}

void aer_term_feed(aer_term *t, const uint8_t *buf, size_t len)
{
    if (t && buf && len) aer_parser_feed(t, buf, len);
}

int aer_term_resize(aer_term *t, uint16_t cols, uint16_t rows) { return aer_grid_resize(t, cols, rows); }

uint16_t aer_term_cols(const aer_term *t) { return t->cols; }
uint16_t aer_term_rows(const aer_term *t) { return t->rows; }

const aer_cell *aer_term_row(const aer_term *t, uint16_t y)
{
    if (y >= t->rows) return NULL;
    return t->grid[t->cur].rows[y];
}

aer_cursor aer_term_get_cursor(const aer_term *t)
{
    aer_cursor c = {t->cx, t->cy, t->cursor_style, (t->modes & AER_MODE_CURSOR_VISIBLE) != 0, t->cursor_blink};
    return c;
}

uint32_t aer_term_modes(const aer_term *t) { return t->modes; }

bool aer_term_row_dirty(const aer_term *t, uint16_t y) { return y < t->rows && t->dirty[y]; }
void aer_term_clear_damage(aer_term *t) { memset(t->dirty, 0, t->rows); }

size_t aer_term_take_response(aer_term *t, uint8_t *out, size_t cap)
{
    size_t n = t->resp_len < cap ? t->resp_len : cap;
    for (size_t i = 0; i < n; i++) out[i] = t->resp[(t->resp_head + i) % AER_RESP_MAX];
    t->resp_head = (t->resp_head + n) % AER_RESP_MAX;
    t->resp_len -= n;
    return n;
}

const char *aer_term_title(aer_term *t, bool *changed)
{
    if (changed) *changed = t->title_changed;
    t->title_changed = false;
    return t->title;
}

const char *aer_term_cwd(const aer_term *t, const char **host)
{
    if (host) *host = t->cwd_host;
    return t->cwd;
}

uint8_t *aer_term_take_clipboard(aer_term *t, size_t *len)
{
    uint8_t *c = t->clip;
    *len = c ? t->clip_len : 0;
    t->clip = NULL;
    t->clip_len = 0;
    return c;
}

unsigned aer_term_take_bell(aer_term *t)
{
    unsigned b = t->bell;
    t->bell = 0;
    return b;
}

size_t aer_term_history_lines(const aer_term *t) { return t->sb.count; }

const aer_cell *aer_term_history_row(const aer_term *t, size_t idx, uint16_t *len)
{
    static const aer_cell none[1] = {{0, 0, 0, 0, 0}};
    if (idx >= t->sb.count) {
        if (len) *len = 0;
        return NULL;
    }
    uint16_t l;
    const aer_cell *c = aer_sb_line(&t->sb, idx, &l);
    if (len) *len = l;
    return c ? c : none;
}

const aer_unsupported *aer_term_unsupported(const aer_term *t) { return &t->unsup; }
