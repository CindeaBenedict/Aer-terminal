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
    /* Until the front end sets its theme: the xterm 256-colour palette on black. */
    static const uint32_t vga[16] = { 0x000000, 0xcd0000, 0x00cd00, 0xcdcd00, 0x0000ee, 0xcd00cd, 0x00cdcd, 0xe5e5e5,
                                      0x7f7f7f, 0xff0000, 0x00ff00, 0xffff00, 0x5c5cff, 0xff00ff, 0x00ffff, 0xffffff };
    for (unsigned i = 0; i < 256; i++) {
        uint32_t c;
        if (i < 16) c = vga[i];
        else if (i < 232) {
            unsigned v = i - 16, r = v / 36, g = v / 6 % 6, b = v % 6;
            c = (r ? 55 + r * 40 : 0) << 16 | (g ? 55 + g * 40 : 0) << 8 | (b ? 55 + b * 40 : 0);
        } else {
            unsigned l = 8 + (i - 232) * 10;
            c = l << 16 | l << 8 | l;
        }
        t->col_base[i] = c;
    }
    t->col_base[AER_COLOR_SLOT_FG] = t->col_base[AER_COLOR_SLOT_CURSOR] = 0xffffff;
    t->col_dark = true;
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
    free(t->note);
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
unsigned aer_term_kitty_flags(const aer_term *t) { return t->kkp_flags[t->cur]; }
unsigned aer_term_modify_other_keys(const aer_term *t) { return t->modify_other_keys; }

void aer_term_set_base_colors(aer_term *t, const uint32_t base[AER_COLOR_SLOTS], bool dark)
{
    for (unsigned i = 0; i < AER_COLOR_SLOTS; i++) t->col_base[i] = base[i] & 0xffffffu;
    if (dark != t->col_dark && (t->modes & AER_MODE_THEME_REPORT))
        aer_resp_push(t, dark ? "\x1b[?997;1n" : "\x1b[?997;2n", 9);
    t->col_dark = dark;
}
uint32_t aer_term_color_gen(const aer_term *t) { return t->col_gen; }

static void copy_cap(char *dst, size_t cap, const char *src, size_t len)
{
    if (!cap) return;
    if (len >= cap) { /* truncate at a UTF-8 boundary */
        len = cap - 1;
        while (len > 0 && ((unsigned char)src[len] & 0xc0) == 0x80) len--;
    }
    memcpy(dst, src, len);
    dst[len] = 0;
}

bool aer_term_take_notification(aer_term *t, char *title, size_t tcap, char *body, size_t bcap)
{
    if (!t->note || !t->note->ready) return false;
    copy_cap(title, tcap, t->note->title, t->note->tlen);
    copy_cap(body, bcap, t->note->body, t->note->blen);
    t->note->ready = false;
    return true;
}

unsigned aer_term_progress(aer_term *t, unsigned *percent, bool *changed)
{
    *percent = t->prog_value;
    if (changed) { *changed = t->prog_changed; t->prog_changed = false; }
    return t->prog_state;
}
bool aer_term_color_override(const aer_term *t, unsigned slot, uint32_t *rgb)
{
    if (slot >= AER_COLOR_SLOTS || !(t->col_set[slot / 32] & (1u << (slot % 32)))) return false;
    *rgb = t->col_ovr[slot];
    return true;
}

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
    static const aer_cell none[1] = {{{0}}};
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

/* Public row flags: the wrap bit and the OSC 133 marks; *status is the D exit status (0 if none). */
static uint32_t public_flags(uint32_t meta, uint8_t *status)
{
    uint32_t f = meta & AER_ROW_PUBLIC;
    if (status) *status = (f & AER_LINE_STATUS) ? (uint8_t)((meta & AER_ROW_STATUS_MASK) >> AER_ROW_STATUS_SHIFT) : 0;
    return f;
}

uint32_t aer_term_row_flags(const aer_term *t, uint16_t y, uint8_t *status)
{
    if (y >= t->rows) return public_flags(0, status);
    return public_flags(*aer_row_meta(&t->grid[t->cur], y), status);
}

uint32_t aer_term_history_flags(const aer_term *t, size_t idx, uint8_t *status)
{
    if (idx >= t->sb.count) return public_flags(0, status);
    return public_flags(aer_sb_meta(&t->sb, idx), status);
}
