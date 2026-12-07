/* Sequence semantics: executes parsed C0/ESC/CSI/OSC actions against the terminal state.
 *
 * Answers sent back to the child (permission surface, ADR-0002): DA1, DA2, DSR 5, DSR 6 (CPR),
 * DECRQM, XTVERSION, the kitty keyboard flags (CSI ? u), XTQMODKEYS (CSI ? 4 m), colour queries
 * (OSC 4/10/11/12 "?": the colour in force, as rgb:) and the colour-scheme report (CSI ? 996 n,
 * mode 2031). DECRQM replies Pm=0 ("not recognised") for modes we do not implement; this echoes
 * only the numeric mode id. No title, clipboard or font query is ever answered.
 *
 * Recognised but unimplemented sequences are counted/recorded via aer_note_unsupported(); they
 * never change terminal state. Known unsupported in M1: charsets other than ASCII and DEC
 * special graphics, DECALN, DECSTR, mouse modes, 2026, OSC other than 0/1/2, DCS,
 * SGR 53/58 etc., ANSI modes other than 4/20, DECSLRM/left-right margins, DECXCPR. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "internal.h"

void aer_note_unsupported(aer_term *t, char kind, uint8_t priv, uint8_t inter, uint8_t final, uint16_t p0)
{
    aer_unsupported *u = &t->unsup;
    if (u->count != UINT64_MAX) u->count++;
    u->kind = kind;
    u->priv = priv;
    u->inter = inter;
    u->final = final;
    u->first_param = p0;
}

/* ---- responses ---- */

void aer_resp_push(aer_term *t, const char *s, size_t n)
{
    if (n > AER_RESP_MAX - t->resp_len) return; /* all-or-nothing; bounded */
    for (size_t i = 0; i < n; i++) t->resp[(t->resp_head + t->resp_len + i) % AER_RESP_MAX] = (uint8_t)s[i];
    t->resp_len += n;
}

#define RESP_FMT(t, fmt, a, b)                                          \
    do {                                                                \
        char buf_[48];                                                  \
        int n_ = snprintf(buf_, sizeof buf_, fmt, (a), (b));            \
        if (n_ > 0 && (size_t)n_ < sizeof buf_) aer_resp_push((t), buf_, (size_t)n_); \
    } while (0)

/* ---- cursor helpers ---- */

static void cursor_to(aer_term *t, uint32_t x, uint32_t y)
{
    if (x >= t->cols) x = (uint32_t)t->cols - 1;
    if (y >= t->rows) y = (uint32_t)t->rows - 1;
    t->cx = (uint16_t)x;
    t->cy = (uint16_t)y;
    t->pending_wrap = false;
}

static void cursor_home(aer_term *t) { cursor_to(t, 0, (t->modes & AER_MODE_ORIGIN) ? t->top : 0u); }

static void cursor_save(aer_term *t, int slot)
{
    aer_saved *s = &t->saved[slot];
    s->x = t->cx;
    s->y = t->cy;
    s->fg = t->pen_fg;
    s->bg = t->pen_bg;
    s->attrs = t->pen_attrs;
    s->wrap = t->pending_wrap;
    s->origin = (t->modes & AER_MODE_ORIGIN) != 0;
    s->g[0] = t->g[0];
    s->g[1] = t->g[1];
    s->gl = t->gl;
}

static void cursor_restore(aer_term *t, int slot)
{
    const aer_saved *s = &t->saved[slot];
    t->cx = s->x < t->cols ? s->x : (uint16_t)(t->cols - 1);
    t->cy = s->y < t->rows ? s->y : (uint16_t)(t->rows - 1);
    t->pen_fg = s->fg;
    t->pen_bg = s->bg;
    t->pen_attrs = s->attrs;
    /* A pending wrap is only meaningful at the right margin (the width may have changed). */
    t->pending_wrap = s->wrap && t->cx == t->cols - 1;
    if (s->origin) t->modes |= AER_MODE_ORIGIN;
    else t->modes &= ~(uint32_t)AER_MODE_ORIGIN;
    t->g[0] = s->g[0];
    t->g[1] = s->g[1];
    t->gl = s->gl;
}

static void tab_forward(aer_term *t, unsigned n)
{
    uint16_t x = t->cx;
    while (n--) {
        do x++;
        while (x < t->cols && !t->tabs[x]);
        if (x >= t->cols) {
            x = (uint16_t)(t->cols - 1);
            break;
        }
    }
    t->cx = x;
    t->pending_wrap = false;
}

static void tab_back(aer_term *t, unsigned n)
{
    uint16_t x = t->cx;
    while (n-- && x > 0) {
        do x--;
        while (x > 0 && !t->tabs[x]);
    }
    t->cx = x;
    t->pending_wrap = false;
}

/* ---- reset ---- */

static void col_put(aer_term *t, unsigned slot, bool set, uint32_t rgb);

void aer_reset_state(aer_term *t)
{
    t->cur = 0;
    t->pen_fg = t->pen_bg = 0;
    t->pen_attrs = 0;
    t->modes = AER_MODE_AUTOWRAP | AER_MODE_CURSOR_VISIBLE | AER_MODE_ALT_SCROLL;
    t->cursor_style = AER_CURSOR_BLOCK;
    t->cursor_blink = false;
    t->g[0] = t->g[1] = t->gl = 0;
    t->top = 0;
    t->bot = (uint16_t)(t->rows - 1);
    memset(t->saved, 0, sizeof t->saved);
    memset(t->kkp_flags, 0, sizeof t->kkp_flags);
    memset(t->kkp_n, 0, sizeof t->kkp_n);
    t->modify_other_keys = 0;
    if (t->prog_state) t->prog_changed = true;
    t->prog_state = t->prog_value = 0;
    for (unsigned k = 0; k < AER_COLOR_SLOTS; k++) col_put(t, k, false, 0);
    for (int s = 0; s < 2; s++) {
        memset(t->grid[s].cells, 0, (size_t)t->cols * t->rows * sizeof(aer_cell));
        memset(t->grid[s].meta, 0, (size_t)t->rows * sizeof *t->grid[s].meta); /* wrap bits and OSC 133 marks */
    }
    aer_tabs_reset(t);
    t->cx = t->cy = 0;
    t->pending_wrap = false;
    aer_grid_mark_all_dirty(t);
}

/* DECSTR soft reset: modes, pen, margins, charsets and saved cursor; screen, scrollback, title
 * and mouse/paste modes are kept. Autowrap stays on (xterm in practice; terminfo `am`). */
static void soft_reset(aer_term *t)
{
    t->modes &= ~(uint32_t)(AER_MODE_INSERT | AER_MODE_ORIGIN | AER_MODE_CURSOR_KEYS_APP | AER_MODE_KEYPAD_APP);
    t->modes |= AER_MODE_CURSOR_VISIBLE | AER_MODE_AUTOWRAP;
    t->pen_fg = t->pen_bg = 0;
    t->pen_attrs = 0;
    t->g[0] = t->g[1] = t->gl = 0;
    t->top = 0;
    t->bot = (uint16_t)(t->rows - 1);
    memset(&t->saved[t->cur], 0, sizeof t->saved[t->cur]);
    t->pending_wrap = false;
}

/* ---- C0 ---- */

void aer_do_execute(aer_term *t, uint8_t c)
{
    switch (c) {
    case 0x07:
        if (t->bell < UINT32_MAX) t->bell++;
        break;
    case 0x08:
        if (t->cx > 0) t->cx--;
        t->pending_wrap = false;
        break;
    case 0x09: tab_forward(t, 1); break;
    case 0x0a:
    case 0x0b:
    case 0x0c:
        if (t->modes & AER_MODE_LNM) t->cx = 0;
        aer_grid_linefeed(t);
        break;
    case 0x0d:
        t->cx = 0;
        t->pending_wrap = false;
        break;
    case 0x0e: t->gl = 1; break; /* SO: invoke G1 */
    case 0x0f: t->gl = 0; break; /* SI: invoke G0 */
    default: break; /* NUL, ENQ, etc. ignored */
    }
}

/* ---- ESC ---- */

void aer_do_esc(aer_term *t, uint8_t inter0, uint8_t ninter, uint8_t final)
{
    if (ninter == 0) {
        switch (final) {
        case '7': cursor_save(t, t->cur); return;
        case '8': cursor_restore(t, t->cur); return;
        case 'D': aer_grid_linefeed(t); return;
        case 'E':
            t->cx = 0;
            aer_grid_linefeed(t);
            return;
        case 'M': aer_grid_reverse_index(t); return;
        case 'c': aer_reset_state(t); return;
        case 'H': t->tabs[t->cx] = 1; return;
        case '=': t->modes |= AER_MODE_KEYPAD_APP; return;
        case '>': t->modes &= ~(uint32_t)AER_MODE_KEYPAD_APP; return;
        case '\\': return; /* ST without open string */
        default: break;
        }
    } else if (ninter == 1 && (inter0 == '(' || inter0 == ')') && (final == 'B' || final == '0')) {
        t->g[inter0 == ')'] = final == '0'; /* designate ASCII or DEC special graphics */
        return;
    }
    aer_note_unsupported(t, 'E', 0, inter0, final, 0);
}

/* ---- modes ---- */

/* DEC private mode id -> mode bit (0 = not a plain flag). */
static uint32_t priv_bit(unsigned id)
{
    switch (id) {
    case 1: return AER_MODE_CURSOR_KEYS_APP;
    case 6: return AER_MODE_ORIGIN;
    case 7: return AER_MODE_AUTOWRAP;
    case 9: return AER_MODE_MOUSE_X10;
    case 25: return AER_MODE_CURSOR_VISIBLE;
    case 1000: return AER_MODE_MOUSE_PRESS;
    case 1002: return AER_MODE_MOUSE_DRAG;
    case 1003: return AER_MODE_MOUSE_MOTION;
    case 1004: return AER_MODE_FOCUS_EVENTS;
    case 1006: return AER_MODE_MOUSE_SGR;
    case 1007: return AER_MODE_ALT_SCROLL;
    case 1016: return AER_MODE_MOUSE_SGR_PIXELS;
    case 2004: return AER_MODE_BRACKETED_PASTE;
    case 2026: return AER_MODE_SYNC_OUTPUT;
    case 2031: return AER_MODE_THEME_REPORT;
    default: return 0;
    }
}

static int mode_state(const aer_term *t, bool priv, unsigned id)
{
    uint32_t bit = 0;
    if (!priv) {
        if (id == 4) bit = AER_MODE_INSERT;
        else if (id == 20) bit = AER_MODE_LNM;
    } else if (id == 47 || id == 1047 || id == 1049) {
        bit = AER_MODE_ALT_SCREEN;
    } else if (id == 12) {
        return t->cursor_blink ? 1 : 2;
    } else if (id == 3 || id == 4) {
        return 4; /* DECCOLM, DECSCLM: permanently reset */
    } else {
        bit = priv_bit(id);
    }
    if (!bit) return 0;
    return (t->modes & bit) ? 1 : 2;
}

static void switch_screen(aer_term *t, int to, bool clear_alt)
{
    if (t->cur != to) {
        t->cur = to;
        if (to) t->modes |= AER_MODE_ALT_SCREEN;
        else t->modes &= ~(uint32_t)AER_MODE_ALT_SCREEN;
        t->top = 0;
        t->bot = (uint16_t)(t->rows - 1);
        t->pending_wrap = false;
        aer_grid_mark_all_dirty(t);
    }
    if (to && clear_alt) aer_grid_clear_screen(t, 2);
}

static void mode_set(aer_term *t, bool priv, unsigned id, bool on)
{
    uint32_t bit = 0;
    if (!priv) {
        if (id == 4) bit = AER_MODE_INSERT;
        else if (id == 20) bit = AER_MODE_LNM;
    } else {
        bit = priv_bit(id);
        /* Tracking modes and encodings are each one setting with several names. */
        if (on && (bit & AER_MODE_MOUSE_TRACKING)) t->modes &= ~(uint32_t)AER_MODE_MOUSE_TRACKING;
        if (on && (bit & (AER_MODE_MOUSE_SGR | AER_MODE_MOUSE_SGR_PIXELS)))
            t->modes &= ~(uint32_t)(AER_MODE_MOUSE_SGR | AER_MODE_MOUSE_SGR_PIXELS);
        switch (id) {
        case 12: t->cursor_blink = on; return; /* att610 blink (cnorm/cvvis) */
        case 3:
        case 4: /* 132 columns / smooth scroll: not offered; resetting them is a no-op */
            if (on) aer_note_unsupported(t, 'M', '?', 0, 'h', (uint16_t)id);
            return;
        case 47:
            switch_screen(t, on ? 1 : 0, false);
            return;
        case 1047:
            if (!on && t->cur == 1) aer_grid_clear_screen(t, 2);
            switch_screen(t, on ? 1 : 0, true);
            return;
        case 1049:
            if (on && t->cur == 0) {
                cursor_save(t, 0);
                switch_screen(t, 1, true);
            } else if (!on && t->cur == 1) {
                switch_screen(t, 0, false);
                cursor_restore(t, 0);
            }
            return;
        default: break;
        }
    }
    if (!bit) {
        aer_note_unsupported(t, 'M', priv ? '?' : 0, 0, on ? 'h' : 'l', (uint16_t)id);
        return;
    }
    if (on) t->modes |= bit;
    else t->modes &= ~bit;
    if (bit == AER_MODE_ORIGIN) cursor_home(t);
}

/* ---- SGR ---- */

static void sgr(aer_term *t)
{
    aer_parser *p = &t->p;
    if (p->nparams == 0) {
        t->pen_fg = t->pen_bg = 0;
        t->pen_attrs = 0;
        return;
    }
    for (unsigned i = 0; i < p->nparams; i++) {
        unsigned v = p->params[i];
        if (p->sub_mask & (1u << i)) continue; /* orphan sub-parameter */
        /* count colon sub-parameters attached to this parameter */
        unsigned nsub = 0;
        while (i + 1 + nsub < p->nparams && (p->sub_mask & (1u << (i + 1 + nsub)))) nsub++;
        if (v == 38 || v == 48) {
            uint32_t col = 0;
            bool ok = false;
            unsigned used = nsub;
            if (nsub > 0) { /* colon form: 38:5:n / 38:2:[cs:]r:g:b */
                const uint16_t *q = p->params + i + 1;
                if (q[0] == 5 && nsub >= 2 && q[1] <= 255) {
                    col = AER_COLOR_PALETTE(q[1]);
                    ok = true;
                } else if (q[0] == 2 && nsub >= 4) {
                    unsigned o = nsub >= 5 ? 2 : 1;
                    if (q[o] <= 255 && q[o + 1] <= 255 && q[o + 2] <= 255) {
                        col = AER_COLOR_RGB(q[o], q[o + 1], q[o + 2]);
                        ok = true;
                    }
                }
            } else if (i + 2 < p->nparams && p->params[i + 1] == 5) { /* 38;5;n */
                used = 2;
                if (p->params[i + 2] <= 255) {
                    col = AER_COLOR_PALETTE(p->params[i + 2]);
                    ok = true;
                }
            } else if (i + 4 < p->nparams && p->params[i + 1] == 2) { /* 38;2;r;g;b */
                used = 4;
                if (p->params[i + 2] <= 255 && p->params[i + 3] <= 255 && p->params[i + 4] <= 255) {
                    col = AER_COLOR_RGB(p->params[i + 2], p->params[i + 3], p->params[i + 4]);
                    ok = true;
                }
            } else {
                used = p->nparams - i - 1; /* malformed: swallow the rest */
            }
            if (ok) {
                if (v == 38) t->pen_fg = col;
                else t->pen_bg = col;
            } else {
                aer_note_unsupported(t, 'S', 0, 0, 'm', (uint16_t)v);
            }
            i += used;
            continue;
        }
        if (v == 4 && nsub > 0) { /* 4:0 none, 4:n styled underline -> plain underline */
            if (p->params[i + 1] == 0) t->pen_attrs &= (uint16_t)~AER_ATTR_UNDERLINE;
            else t->pen_attrs |= AER_ATTR_UNDERLINE;
            i += nsub;
            continue;
        }
        i += nsub;
        switch (v) {
        case 0:
            t->pen_fg = t->pen_bg = 0;
            t->pen_attrs = 0;
            break;
        case 1: t->pen_attrs |= AER_ATTR_BOLD; break;
        case 2: t->pen_attrs |= AER_ATTR_DIM; break;
        case 3: t->pen_attrs |= AER_ATTR_ITALIC; break;
        case 4:
        case 21: t->pen_attrs |= AER_ATTR_UNDERLINE; break;
        case 5:
        case 6: t->pen_attrs |= AER_ATTR_BLINK; break;
        case 7: t->pen_attrs |= AER_ATTR_INVERSE; break;
        case 8: t->pen_attrs |= AER_ATTR_HIDDEN; break;
        case 9: t->pen_attrs |= AER_ATTR_STRIKE; break;
        case 22: t->pen_attrs &= (uint16_t)~(AER_ATTR_BOLD | AER_ATTR_DIM); break;
        case 23: t->pen_attrs &= (uint16_t)~AER_ATTR_ITALIC; break;
        case 24: t->pen_attrs &= (uint16_t)~AER_ATTR_UNDERLINE; break;
        case 25: t->pen_attrs &= (uint16_t)~AER_ATTR_BLINK; break;
        case 27: t->pen_attrs &= (uint16_t)~AER_ATTR_INVERSE; break;
        case 28: t->pen_attrs &= (uint16_t)~AER_ATTR_HIDDEN; break;
        case 29: t->pen_attrs &= (uint16_t)~AER_ATTR_STRIKE; break;
        case 39: t->pen_fg = AER_COLOR_DEFAULT; break;
        case 49: t->pen_bg = AER_COLOR_DEFAULT; break;
        default:
            if (v >= 30 && v <= 37) t->pen_fg = AER_COLOR_PALETTE(v - 30);
            else if (v >= 40 && v <= 47) t->pen_bg = AER_COLOR_PALETTE(v - 40);
            else if (v >= 90 && v <= 97) t->pen_fg = AER_COLOR_PALETTE(v - 90 + 8);
            else if (v >= 100 && v <= 107) t->pen_bg = AER_COLOR_PALETTE(v - 100 + 8);
            else aer_note_unsupported(t, 'S', 0, 0, 'm', (uint16_t)v);
            break;
        }
    }
}

/* ---- CSI ---- */

static unsigned arg(const aer_parser *p, unsigned i, unsigned def)
{
    return (i < p->nparams && p->params[i] != 0) ? p->params[i] : def;
}

static void decrqm(aer_term *t, bool priv, unsigned id)
{
    unsigned pm = (unsigned)mode_state(t, priv, id);
    if (priv) {
        char buf[32];
        int n = snprintf(buf, sizeof buf, "\x1b[?%u;%u$y", id, pm);
        if (n > 0) aer_resp_push(t, buf, (size_t)n);
    } else {
        RESP_FMT(t, "\x1b[%u;%u$y", id, pm);
    }
}

static void csi_plain(aer_term *t, uint8_t f)
{
    aer_parser *p = &t->p;
    unsigned n = arg(p, 0, 1);
    uint32_t x = t->cx, y = t->cy;
    switch (f) {
    case '@': t->pending_wrap = false; aer_grid_insert_cells(t, (uint16_t)n); return;
    case 'P': t->pending_wrap = false; aer_grid_delete_cells(t, (uint16_t)n); return;
    case 'A': {
        uint32_t lim = t->cy >= t->top ? t->top : 0u;
        cursor_to(t, x, y > lim + n ? y - n : lim);
        return;
    }
    case 'B': {
        uint32_t lim = t->cy <= t->bot ? t->bot : (uint32_t)t->rows - 1;
        cursor_to(t, x, y + n > lim ? lim : y + n);
        return;
    }
    case 'C': cursor_to(t, x + n, y); return;
    case 'D': cursor_to(t, x > n ? x - n : 0u, y); return;
    case 'E':
    case 'F': {
        csi_plain(t, f == 'E' ? 'B' : 'A');
        t->cx = 0;
        return;
    }
    case 'G':
    case '`': cursor_to(t, arg(p, 0, 1) - 1u, y); return;
    case 'H':
    case 'f': {
        uint32_t row = arg(p, 0, 1) - 1u, col = arg(p, 1, 1) - 1u;
        if (t->modes & AER_MODE_ORIGIN) {
            row += t->top;
            if (row > t->bot) row = t->bot;
        }
        cursor_to(t, col, row);
        return;
    }
    case 'I': tab_forward(t, n); return;
    case 'Z': tab_back(t, n); return;
    case 'd': {
        uint32_t row = arg(p, 0, 1) - 1u;
        if (t->modes & AER_MODE_ORIGIN) {
            row += t->top;
            if (row > t->bot) row = t->bot;
        }
        cursor_to(t, x, row);
        return;
    }
    case 'J': {
        unsigned m = p->nparams ? p->params[0] : 0;
        t->pending_wrap = false;
        if (m <= 2) aer_grid_clear_screen(t, (int)m);
        else if (m == 3) aer_sb_reset(&t->sb);
        else aer_note_unsupported(t, 'C', 0, 0, f, (uint16_t)m);
        return;
    }
    case 'K': {
        unsigned m = p->nparams ? p->params[0] : 0;
        t->pending_wrap = false;
        if (m == 0) aer_grid_erase(t, t->cy, t->cx, t->cols);
        else if (m == 1) aer_grid_erase(t, t->cy, 0, (uint16_t)(t->cx + 1));
        else if (m == 2) aer_grid_erase(t, t->cy, 0, t->cols);
        else aer_note_unsupported(t, 'C', 0, 0, f, (uint16_t)m);
        return;
    }
    case 'L':
        if (t->cy >= t->top && t->cy <= t->bot) {
            aer_grid_scroll_down(t, t->cy, t->bot, (uint16_t)n);
            t->cx = 0;
        }
        t->pending_wrap = false;
        return;
    case 'M':
        if (t->cy >= t->top && t->cy <= t->bot) {
            aer_grid_scroll_up(t, t->cy, t->bot, (uint16_t)n, false);
            t->cx = 0;
        }
        t->pending_wrap = false;
        return;
    case 'S': aer_grid_scroll_up(t, t->top, t->bot, (uint16_t)n, true); return;
    case 'T': aer_grid_scroll_down(t, t->top, t->bot, (uint16_t)n); return;
    case 'X': {
        uint32_t e = x + n > t->cols ? t->cols : x + n;
        t->pending_wrap = false;
        aer_grid_erase(t, t->cy, t->cx, (uint16_t)e);
        return;
    }
    case 'g': {
        unsigned m = p->nparams ? p->params[0] : 0;
        if (m == 0) t->tabs[t->cx] = 0;
        else if (m == 3) memset(t->tabs, 0, t->cols);
        else aer_note_unsupported(t, 'C', 0, 0, f, (uint16_t)m);
        return;
    }
    case 'h':
    case 'l':
        for (unsigned i = 0; i < p->nparams; i++) mode_set(t, false, p->params[i], f == 'h');
        return;
    case 'm': sgr(t); return;
    case 'n': {
        unsigned m = p->nparams ? p->params[0] : 0;
        if (m == 5) {
            aer_resp_push(t, "\x1b[0n", 4);
        } else if (m == 6) {
            unsigned row = t->cy + 1u;
            if (t->modes & AER_MODE_ORIGIN) row = t->cy >= t->top ? t->cy - t->top + 1u : 1u;
            RESP_FMT(t, "\x1b[%u;%uR", row, t->cx + 1u);
        } else {
            aer_note_unsupported(t, 'C', 0, 0, f, (uint16_t)m);
        }
        return;
    }
    case 'c':
        if (p->nparams == 0 || p->params[0] == 0) aer_resp_push(t, "\x1b[?62;22c", 9);
        else aer_note_unsupported(t, 'C', 0, 0, f, p->params[0]);
        return;
    case 'r': {
        uint32_t top = arg(p, 0, 1), bot = p->nparams > 1 && p->params[1] ? p->params[1] : t->rows;
        if (bot > t->rows) bot = t->rows;
        if (top >= bot) return; /* invalid: ignored, like xterm */
        t->top = (uint16_t)(top - 1);
        t->bot = (uint16_t)(bot - 1);
        cursor_home(t);
        return;
    }
    case 's':
        if (p->nparams == 0) cursor_save(t, t->cur);
        else aer_note_unsupported(t, 'C', 0, 0, f, p->params[0]); /* DECSLRM */
        return;
    case 'u':
        if (p->nparams == 0) cursor_restore(t, t->cur);
        else aer_note_unsupported(t, 'C', 0, 0, f, p->params[0]);
        return;
    default: aer_note_unsupported(t, 'C', 0, 0, f, p->nparams ? p->params[0] : 0); return;
    }
}

/* Kitty keyboard protocol (CSI > f u push, CSI < n u pop, CSI = f ; m u set, CSI ? u query).
 * Unknown flag bits are dropped; the stack is per screen and bounded (oldest evicted). */
static void kitty_keys(aer_term *t, uint8_t priv)
{
    aer_parser *p = &t->p;
    int s = t->cur;
    unsigned a = p->nparams ? p->params[0] : 0;
    switch (priv) {
    case '>':
        if (t->kkp_n[s] == AER_KKP_DEPTH) {
            memmove(t->kkp_stack[s], t->kkp_stack[s] + 1, AER_KKP_DEPTH - 1);
            t->kkp_n[s]--;
        }
        t->kkp_stack[s][t->kkp_n[s]++] = t->kkp_flags[s];
        t->kkp_flags[s] = (uint8_t)(a & AER_KKP_ALL);
        return;
    case '<':
        for (unsigned i = a ? a : 1u; i > 0; i--) {
            if (t->kkp_n[s] == 0) { t->kkp_flags[s] = 0; return; }
            t->kkp_flags[s] = t->kkp_stack[s][--t->kkp_n[s]];
        }
        return;
    case '=': {
        unsigned m = p->nparams > 1 ? p->params[1] : 1;
        uint8_t f = (uint8_t)(a & AER_KKP_ALL);
        if (m == 1) t->kkp_flags[s] = f;
        else if (m == 2) t->kkp_flags[s] |= f;
        else if (m == 3) t->kkp_flags[s] &= (uint8_t)~f;
        else aer_note_unsupported(t, 'C', '=', 0, 'u', (uint16_t)m);
        return;
    }
    case '?': RESP_FMT(t, "\x1b[?%u%su", (unsigned)t->kkp_flags[s], ""); return;
    default: return;
    }
}

void aer_do_csi(aer_term *t, uint8_t f)
{
    aer_parser *p = &t->p;
    uint16_t p0 = p->nparams ? p->params[0] : 0;
    if (p->priv == 0 && p->ninter == 0) {
        csi_plain(t, f);
    } else if (p->priv == '?' && p->ninter == 0 && (f == 'h' || f == 'l')) {
        for (unsigned i = 0; i < p->nparams; i++) mode_set(t, true, p->params[i], f == 'h');
    } else if (p->priv == '>' && p->ninter == 0 && f == 'c' && p0 == 0) {
        aer_resp_push(t, "\x1b[>0;0;0c", 9);
    } else if (p->priv == '>' && p->ninter == 0 && f == 'q' && p0 == 0) {
        static const char v[] = "\x1bP>|aer " AER_VERSION "\x1b\\"; /* XTVERSION */
        aer_resp_push(t, v, sizeof v - 1);
    } else if (p->ninter == 0 && f == 'u' && (p->priv == '>' || p->priv == '<' || p->priv == '=' || p->priv == '?')) {
        kitty_keys(t, p->priv);
    } else if (p->priv == '>' && p->ninter == 0 && f == 'm' && (p->nparams == 0 || p0 == 4)) {
        /* XTMODKEYS: only modifyOtherKeys (resource 4); other resources are not offered. */
        unsigned v = p->nparams > 1 ? p->params[1] : 0;
        t->modify_other_keys = (uint8_t)(v <= 2 ? v : 2);
    } else if (p->priv == '?' && p->ninter == 0 && f == 'n' && p0 == 996) {
        aer_resp_push(t, t->col_dark ? "\x1b[?997;1n" : "\x1b[?997;2n", 9); /* colour-scheme report */
    } else if (p->priv == '?' && p->ninter == 0 && f == 'm' && p0 == 4) {
        RESP_FMT(t, "\x1b[>4;%u%sm", (unsigned)t->modify_other_keys, ""); /* XTQMODKEYS */
    } else if (p->priv == 0 && p->ninter == 1 && p->inter[0] == '!' && f == 'p') {
        soft_reset(t);
    } else if (p->ninter == 1 && p->inter[0] == ' ' && p->priv == 0 && f == 'q') {
        if (p0 <= 6) {
            t->cursor_blink = (p0 <= 1) || (p0 % 2 == 1);
            t->cursor_style = (uint8_t)(p0 == 0 ? AER_CURSOR_BLOCK : (p0 - 1) / 2);
        } else {
            aer_note_unsupported(t, 'C', 0, ' ', f, p0);
        }
    } else if (p->ninter == 1 && p->inter[0] == '$' && f == 'p' && (p->priv == 0 || p->priv == '?')) {
        decrqm(t, p->priv == '?', p0);
    } else {
        aer_note_unsupported(t, 'C', p->priv, p->inter[0], f, p0);
    }
}

/* ---- OSC ---- */

static uint32_t utf8_next(const uint8_t *s, size_t n, size_t *pos)
{
    uint8_t c = s[(*pos)++];
    uint32_t cp;
    unsigned need;
    uint8_t lo = 0x80, hi = 0xbf;
    if (c < 0x80) return c;
    if (c >= 0xc2 && c <= 0xdf) {
        need = 1;
        cp = c & 0x1fu;
    } else if (c >= 0xe0 && c <= 0xef) {
        need = 2;
        cp = c & 0x0fu;
        if (c == 0xe0) lo = 0xa0;
        if (c == 0xed) hi = 0x9f;
    } else if (c >= 0xf0 && c <= 0xf4) {
        need = 3;
        cp = c & 0x07u;
        if (c == 0xf0) lo = 0x90;
        if (c == 0xf4) hi = 0x8f;
    } else {
        return 0xfffd;
    }
    while (need--) {
        if (*pos < n && s[*pos] >= lo && s[*pos] <= hi) {
            cp = (cp << 6) | (s[*pos] & 0x3fu);
            (*pos)++;
            lo = 0x80;
            hi = 0xbf;
        } else {
            return 0xfffd;
        }
    }
    return cp;
}

static bool title_forbidden(uint32_t cp)
{
    return cp < 0x20 || (cp >= 0x7f && cp <= 0x9f) || (cp >= 0x200b && cp <= 0x200f) ||
           (cp >= 0x2028 && cp <= 0x202e) || (cp >= 0x2066 && cp <= 0x2069) || cp == 0xfeff ||
           cp == 0x061c || cp == 0x180e || (cp >= 0x2060 && cp <= 0x2064) || /* ALM, MVS, WJ.. */
           (cp >= 0xfff9 && cp <= 0xfffb) || cp == 0xe0001; /* interlinear annotations, LANGUAGE TAG */
}

static size_t utf8_put(char *o, uint32_t cp)
{
    if (cp < 0x80) { o[0] = (char)cp; return 1; }
    if (cp < 0x800) { o[0] = (char)(0xc0 | (cp >> 6)); o[1] = (char)(0x80 | (cp & 0x3f)); return 2; }
    if (cp < 0x10000) {
        o[0] = (char)(0xe0 | (cp >> 12));
        o[1] = (char)(0x80 | ((cp >> 6) & 0x3f));
        o[2] = (char)(0x80 | (cp & 0x3f));
        return 3;
    }
    o[0] = (char)(0xf0 | (cp >> 18));
    o[1] = (char)(0x80 | ((cp >> 12) & 0x3f));
    o[2] = (char)(0x80 | ((cp >> 6) & 0x3f));
    o[3] = (char)(0x80 | (cp & 0x3f));
    return 4;
}

static int b64_val(uint8_t c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

/* OSC 52 ; Pc ; Pd. Pd "?" (read) is refused without a reply; malformed base64 is ignored, as is
 * an empty payload (it would clear the user's clipboard). Pc naming only the primary selection
 * is ignored: aer offers no primary-selection source. */
static void osc52(aer_term *t, const uint8_t *d, size_t n)
{
    size_t i = 0;
    bool clip = n == 0 || d[0] == ';';
    while (i < n && d[i] != ';') {
        if (d[i] == 'c' || d[i] == 's' || (d[i] >= '0' && d[i] <= '7')) clip = true;
        i++;
    }
    if (i >= n || !clip) { aer_note_unsupported(t, 'O', 0, 0, 0, 52); return; }
    d += i + 1;
    n -= i + 1;
    if (n == 0 || (n == 1 && d[0] == '?')) { aer_note_unsupported(t, 'O', 0, 0, 0, 52); return; }
    uint8_t *out = malloc(n / 4 * 3 + 3);
    if (!out) return;
    size_t o = 0;
    uint32_t acc = 0;
    unsigned bits = 0, pad = 0;
    for (size_t k = 0; k < n; k++) {
        if (d[k] == '=') { pad++; continue; }
        int v = b64_val(d[k]);
        if (v < 0 || pad) { free(out); aer_note_unsupported(t, 'O', 0, 0, 0, 52); return; }
        acc = (acc << 6) | (uint32_t)v;
        bits += 6;
        if (bits >= 8) { bits -= 8; out[o++] = (uint8_t)(acc >> bits); }
    }
    if (o == 0 || pad > 2) { free(out); return; }
    free(t->clip);
    t->clip = out;
    t->clip_len = o;
}

static int hex_val(uint8_t c)
{
    if (c >= '0' && c <= '9') return c - '0';
    c |= 0x20;
    return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

/* OSC 7 ; file://host/path: the shell reports its working directory. Anything malformed (other
 * scheme, relative path, bad escape, control characters, too long) leaves the old value. */
static void osc7(aer_term *t, const uint8_t *s, size_t n)
{
    static const char scheme[] = "file://";
    if (n < sizeof scheme - 1 || memcmp(s, scheme, sizeof scheme - 1)) return;
    size_t i = sizeof scheme - 1, h0 = i;
    while (i < n && s[i] != '/') i++;
    size_t hl = i - h0;
    if (i >= n || hl > AER_HOST_MAX) return;
    char path[AER_CWD_MAX + 1];
    size_t len = 0;
    for (; i < n; i++) {
        uint8_t c = s[i];
        if (c == '%') {
            int a = i + 2 < n ? hex_val(s[i + 1]) : -1, b = a >= 0 ? hex_val(s[i + 2]) : -1;
            if (b < 0) return;
            c = (uint8_t)(a << 4 | b);
            i += 2;
        }
        if (c < 0x20 || c == 0x7f || len >= AER_CWD_MAX) return; /* C1 bytes are UTF-8 continuation bytes here */
        path[len++] = (char)c;
    }
    for (size_t k = h0; k < h0 + hl; k++) if (s[k] < 0x21 || s[k] == 0x7f) return;
    path[len] = 0;
    memcpy(t->cwd, path, len + 1);
    memcpy(t->cwd_host, s + h0, hl);
    t->cwd_host[hl] = 0;
}

/* ---- colours: OSC 4 / 10 / 11 / 12 (set or "?" query), OSC 104 / 110 / 111 / 112 (reset) ---- */

static void col_put(aer_term *t, unsigned slot, bool set, uint32_t rgb)
{
    uint32_t bit = 1u << (slot % 32);
    if (set) { t->col_set[slot / 32] |= bit; t->col_ovr[slot] = rgb; }
    else if (!(t->col_set[slot / 32] & bit)) return;
    else t->col_set[slot / 32] &= ~bit;
    t->col_gen++;
    if (t->col_gen == 0) t->col_gen = 1;
    aer_grid_mark_all_dirty(t);
}

static uint32_t col_get(const aer_term *t, unsigned slot)
{
    uint32_t rgb;
    return aer_term_color_override(t, slot, &rgb) ? rgb : t->col_base[slot];
}

/* X11 colour spec: rgb:R/G/B (1-4 hex digits each, scaled) or #RGB, #RRGGBB, #RRRGGGBBB,
 * #RRRRGGGGBBBB (high bits kept, as XParseColor). Names are not supported. */
static bool parse_color(const uint8_t *s, size_t n, uint32_t *rgb)
{
    uint32_t c[3];
    if (n > 4 && !memcmp(s, "rgb:", 4)) {
        size_t i = 4;
        for (int k = 0; k < 3; k++) {
            uint32_t v = 0, d = 0;
            while (i < n && s[i] != '/') {
                int h = hex_val(s[i++]);
                if (h < 0 || ++d > 4) return false;
                v = v << 4 | (uint32_t)h;
            }
            if (d == 0 || (k < 2 && (i >= n || s[i] != '/')) || (k == 2 && i != n)) return false;
            i++;
            c[k] = (v * 255u + ((1u << (4 * d)) - 1u) / 2u) / ((1u << (4 * d)) - 1u);
        }
    } else if (n >= 4 && s[0] == '#' && (n - 1) % 3 == 0 && n - 1 <= 12) {
        size_t d = (n - 1) / 3;
        for (int k = 0; k < 3; k++) {
            uint32_t v = 0;
            for (size_t j = 0; j < d; j++) {
                int h = hex_val(s[1 + (size_t)k * d + j]);
                if (h < 0) return false;
                v = v << 4 | (uint32_t)h;
            }
            c[k] = d == 1 ? v << 4 : v >> (4 * (d - 2));
        }
    } else {
        return false;
    }
    *rgb = c[0] << 16 | c[1] << 8 | c[2];
    return true;
}

static void col_reply(aer_term *t, unsigned ps, int idx, uint32_t rgb)
{
    char b[64];
    unsigned r = (rgb >> 16 & 0xffu) * 257u, g = (rgb >> 8 & 0xffu) * 257u, bl = (rgb & 0xffu) * 257u;
    const char *st = t->p.osc_bel ? "\a" : "\x1b\\";
    int k = idx >= 0 ? snprintf(b, sizeof b, "\x1b]%u;%d;rgb:%04x/%04x/%04x%s", ps, idx, r, g, bl, st)
                     : snprintf(b, sizeof b, "\x1b]%u;rgb:%04x/%04x/%04x%s", ps, r, g, bl, st);
    if (k > 0 && (size_t)k < sizeof b) aer_resp_push(t, b, (size_t)k);
}

/* Next ';'-separated field of s[*i..n): returns its start, sets *len; *i moves past it. */
static const uint8_t *field(const uint8_t *s, size_t n, size_t *i, size_t *len)
{
    size_t a = *i;
    while (*i < n && s[*i] != ';') (*i)++;
    *len = *i - a;
    if (*i < n) (*i)++;
    return s + a;
}

static void osc_color(aer_term *t, unsigned ps, const uint8_t *s, size_t n)
{
    size_t i = 0, len;
    if (ps == 4) { /* pairs: index ; spec */
        while (i < n) {
            const uint8_t *f = field(s, n, &i, &len);
            unsigned idx = 0;
            bool ok = len > 0 && len <= 3;
            for (size_t j = 0; ok && j < len; j++) ok = f[j] >= '0' && f[j] <= '9', idx = idx * 10 + (unsigned)(f[j] - '0');
            const uint8_t *v = field(s, n, &i, &len);
            if (!ok || idx > 255) continue;
            uint32_t rgb;
            if (len == 1 && v[0] == '?') col_reply(t, 4, (int)idx, col_get(t, idx));
            else if (parse_color(v, len, &rgb)) col_put(t, idx, true, rgb);
        }
        return;
    }
    /* 10 ; fg [; bg [; cursor]]: each further field applies to the next dynamic colour. */
    for (unsigned k = ps; i < n && k <= 12; k++) {
        const uint8_t *v = field(s, n, &i, &len);
        unsigned slot = AER_COLOR_SLOT_FG + (k - 10);
        uint32_t rgb;
        if (len == 1 && v[0] == '?') col_reply(t, k, -1, col_get(t, slot));
        else if (parse_color(v, len, &rgb)) col_put(t, slot, true, rgb);
    }
}

static void osc_color_reset(aer_term *t, unsigned ps, const uint8_t *s, size_t n)
{
    if (ps != 104) { col_put(t, AER_COLOR_SLOT_FG + (ps - 110), false, 0); return; }
    size_t i = n && s[0] == ';' ? 1 : 0, len;
    if (i >= n) { /* bare OSC 104: the whole palette */
        for (unsigned k = 0; k < 256; k++) col_put(t, k, false, 0);
        return;
    }
    while (i < n) {
        const uint8_t *f = field(s, n, &i, &len);
        unsigned idx = 0;
        bool ok = len > 0 && len <= 3;
        for (size_t j = 0; ok && j < len; j++) ok = f[j] >= '0' && f[j] <= '9', idx = idx * 10 + (unsigned)(f[j] - '0');
        if (ok && idx <= 255) col_put(t, idx, false, 0);
    }
}

static void osc9(aer_term *t, const uint8_t *s, size_t n);
static void osc777(aer_term *t, const uint8_t *s, size_t n);
static void osc99(aer_term *t, const uint8_t *s, size_t n);

/* OSC 133 (semantic prompts, FinalTerm/iTerm2/kitty): A prompt start, B input start, C output
 * start, D;status command done. The mark goes on the cursor's row of the current grid. Anything
 * after the letter other than D's first numeric parameter (aid=, cl=, ...) is ignored; unknown
 * letters are ignored silently. Never answers: the marks only annotate rows, and whatever writes to
 * the terminal can forge them, so nothing may act on them without the user. */
static void osc133(aer_term *t, const uint8_t *s, size_t n)
{
    if (n == 0 || (n > 1 && s[1] != ';')) return;
    uint32_t *m = aer_row_meta(&t->grid[t->cur], t->cy);
    switch (s[0]) {
    case 'A': *m |= AER_LINE_PROMPT; break;
    case 'B': *m |= AER_LINE_INPUT; break;
    case 'C': *m |= AER_LINE_OUTPUT; break;
    case 'D': {
        uint32_t v = 0;
        bool num = false, ok = n > 2;
        size_t i = 2;
        for (; i < n && s[i] != ';'; i++) {
            if (s[i] < '0' || s[i] > '9') { ok = false; break; }
            num = true;
            if (v < 100000u) v = v * 10 + (uint32_t)(s[i] - '0'); /* saturates: only 0..255 is kept */
        }
        *m &= ~(uint32_t)(AER_LINE_STATUS | AER_ROW_STATUS_MASK); /* the last D wins, with or without a status */
        *m |= AER_LINE_DONE;
        if (ok && num) *m |= AER_LINE_STATUS | ((v > 255u ? 255u : v) << AER_ROW_STATUS_SHIFT);
        break;
    }
    default: break;
    }
}

void aer_do_osc(aer_term *t)
{
    aer_parser *p = &t->p;
    const uint8_t *osc = p->osc_ext ? p->osc_ext : p->osc;
    size_t i = 0, n = p->osc_ext ? p->osc_ext_len : p->osc_len;
    unsigned ps = 0;
    while (i < n && osc[i] >= '0' && osc[i] <= '9' && ps < 100000) ps = ps * 10 + (unsigned)(osc[i++] - '0');
    if (i > 0 && (ps == 104 || (ps >= 110 && ps <= 112)) && (i == n || osc[i] == ';')) {
        osc_color_reset(t, ps, osc + i, n - i);
        return;
    }
    if (i >= n || osc[i] != ';' || i == 0) {
        aer_note_unsupported(t, 'O', 0, 0, 0, (uint16_t)(ps > 65535 ? 65535 : ps));
        return;
    }
    i++;
    if (ps == 1) return; /* icon name: ignored by design */
    if (ps == 52) { osc52(t, osc + i, n - i); return; }
    if (ps == 7) { osc7(t, osc + i, n - i); return; }
    if (ps == 4 || (ps >= 10 && ps <= 12)) { osc_color(t, ps, osc + i, n - i); return; }
    if (ps == 9) { osc9(t, osc + i, n - i); return; }
    if (ps == 777) { osc777(t, osc + i, n - i); return; }
    if (ps == 99) { osc99(t, osc + i, n - i); return; }
    if (ps == 133) { osc133(t, osc + i, n - i); return; }
    if (ps != 0 && ps != 2) {
        aer_note_unsupported(t, 'O', 0, 0, 0, (uint16_t)(ps > 65535 ? 65535 : ps));
        return;
    }
    char clean[AER_TITLE_MAX + 1];
    size_t len = 0;
    while (i < n) {
        uint32_t cp = utf8_next(osc, n, &i);
        if (title_forbidden(cp)) continue;
        char enc[4];
        size_t el = utf8_put(enc, cp);
        if (len + el > AER_TITLE_MAX) break;
        memcpy(clean + len, enc, el);
        len += el;
    }
    clean[len] = 0;
    if (strcmp(clean, t->title) != 0) {
        memcpy(t->title, clean, len + 1);
        t->title_changed = true;
    }
}

/* ---- notifications (OSC 9 / 777 / 99) and progress (OSC 9;4) ---- */

static aer_note *note_get(aer_term *t)
{
    if (!t->note) t->note = calloc(1, sizeof *t->note); /* NULL on failure: the request is dropped */
    return t->note;
}

/* Appends s[0..n) to dst (sanitized like titles), keeping *len <= cap. */
static void note_add(char *dst, size_t *len, size_t cap, const uint8_t *s, size_t n)
{
    size_t i = 0;
    while (i < n) {
        uint32_t cp = utf8_next(s, n, &i);
        if (title_forbidden(cp)) continue;
        char enc[4];
        size_t el = utf8_put(enc, cp);
        if (*len + el > cap) break;
        memcpy(dst + *len, enc, el);
        *len += el;
    }
    dst[*len] = 0;
}

static void note_post(aer_term *t, const uint8_t *title, size_t tn, const uint8_t *body, size_t bn)
{
    aer_note *nt = note_get(t);
    if (!nt) return;
    nt->tlen = nt->blen = 0;
    nt->open = false;
    note_add(nt->title, &nt->tlen, AER_NOTE_TITLE_MAX, title, tn);
    note_add(nt->body, &nt->blen, AER_NOTE_BODY_MAX, body, bn);
    nt->ready = nt->tlen || nt->blen;
}

/* OSC 9 ; 4 ; state [; percent] */
static void progress(aer_term *t, const uint8_t *s, size_t n)
{
    unsigned v[2] = { 0, 0 }, k = 0;
    bool have[2] = { false, false };
    for (size_t i = 0; i < n; i++) {
        if (s[i] == ';') { if (++k > 1) return; continue; }
        if (s[i] < '0' || s[i] > '9' || v[k] > 1000) return;
        v[k] = v[k] * 10 + (unsigned)(s[i] - '0');
        have[k] = true;
    }
    if (!have[0] || v[0] > 4) return;
    unsigned pct = have[1] ? (v[1] > 100 ? 100 : v[1]) : (v[0] == AER_PROGRESS_NORMAL ? 0 : t->prog_value);
    if (v[0] == AER_PROGRESS_NONE) pct = 0;
    if (t->prog_state != v[0] || t->prog_value != pct) t->prog_changed = true;
    t->prog_state = (uint8_t)v[0];
    t->prog_value = (uint8_t)pct;
}

static void osc9(aer_term *t, const uint8_t *s, size_t n)
{
    if (n >= 2 && s[0] == '4' && s[1] == ';') { progress(t, s + 2, n - 2); return; }
    /* Other ConEmu codes ("N;..." with N in 1..12) are not notifications. */
    size_t d = 0;
    while (d < n && d < 2 && s[d] >= '0' && s[d] <= '9') d++;
    if (d > 0 && (d == n || s[d] == ';')) {
        unsigned code = (unsigned)(s[0] - '0');
        if (d == 2) code = code * 10 + (unsigned)(s[1] - '0');
        if (code >= 1 && code <= 12) return;
    }
    note_post(t, NULL, 0, s, n);
}

/* OSC 777 ; notify ; title ; body */
static void osc777(aer_term *t, const uint8_t *s, size_t n)
{
    static const char kw[] = "notify;";
    if (n < sizeof kw - 1 || memcmp(s, kw, sizeof kw - 1)) return;
    s += sizeof kw - 1;
    n -= sizeof kw - 1;
    size_t a = 0;
    while (a < n && s[a] != ';') a++;
    note_post(t, s, a, a < n ? s + a + 1 : s, a < n ? n - a - 1 : 0);
}

/* OSC 99 ; metadata ; payload. Keys used: i (id), d (0 = more chunks follow), p (title|body),
 * e (1 = base64 payload). Other keys are ignored; other p= values (queries, icons, buttons) are
 * not answered. A chunk with a different id discards an unfinished notification. */
static void osc99(aer_term *t, const uint8_t *s, size_t n)
{
    size_t m = 0;
    while (m < n && s[m] != ';') m++;
    if (m == n) return;
    char id[33] = "";
    bool done = true, body = false, b64 = false;
    for (size_t i = 0; i < m;) {
        size_t a = i;
        while (i < m && s[i] != ':') i++;
        const uint8_t *kv = s + a;
        size_t kl = i - a;
        if (i < m) i++;
        if (kl < 2 || kv[1] != '=') continue;
        const uint8_t *v = kv + 2;
        size_t vl = kl - 2;
        switch (kv[0]) {
        case 'i': {
            bool ok = vl > 0 && vl < sizeof id;
            for (size_t j = 0; ok && j < vl; j++)
                ok = (v[j] >= '0' && v[j] <= '9') || ((v[j] | 0x20) >= 'a' && (v[j] | 0x20) <= 'z') ||
                     v[j] == '_' || v[j] == '-' || v[j] == '+' || v[j] == '.';
            if (ok) { memcpy(id, v, vl); id[vl] = 0; }
            break;
        }
        case 'd': done = !(vl == 1 && v[0] == '0'); break;
        case 'e': b64 = vl == 1 && v[0] == '1'; break;
        case 'p':
            if (vl == 5 && !memcmp(v, "title", 5)) body = false;
            else if (vl == 4 && !memcmp(v, "body", 4)) body = true;
            else return;
            break;
        default: break;
        }
    }
    const uint8_t *pl = s + m + 1;
    size_t pn = n - m - 1;
    uint8_t dec[AER_OSC_MAX];
    if (b64) {
        size_t o = 0;
        uint32_t acc = 0;
        unsigned bits = 0;
        for (size_t i = 0; i < pn && pl[i] != '='; i++) {
            int v = b64_val(pl[i]);
            if (v < 0) return;
            acc = acc << 6 | (uint32_t)v;
            bits += 6;
            if (bits >= 8) { bits -= 8; dec[o++] = (uint8_t)(acc >> bits); }
        }
        pl = dec;
        pn = o;
    }
    aer_note *nt = note_get(t);
    if (!nt) return;
    if (nt->open && strcmp(nt->id, id) != 0) nt->open = false;
    if (!nt->open) {
        nt->tlen = nt->blen = 0;
        nt->title[0] = nt->body[0] = 0;
        memcpy(nt->id, id, sizeof id);
        nt->open = true;
        nt->ready = false;
    }
    if (body) note_add(nt->body, &nt->blen, AER_NOTE_BODY_MAX, pl, pn);
    else note_add(nt->title, &nt->tlen, AER_NOTE_TITLE_MAX, pl, pn);
    if (done) {
        nt->open = false;
        nt->ready = nt->tlen || nt->blen;
    }
}

/* ---- DCS: DECRQSS ($q) and XTGETTCAP (+q) ---- */

/* SGR state of the pen as a parameter string ("0;1;38:2::r:g:bm" style, always starting 0). */
static size_t pen_sgr(const aer_term *t, char *b, size_t cap)
{
    static const struct { uint16_t bit; uint8_t code; } at[] = {
        { AER_ATTR_BOLD, 1 }, { AER_ATTR_DIM, 2 }, { AER_ATTR_ITALIC, 3 }, { AER_ATTR_UNDERLINE, 4 },
        { AER_ATTR_BLINK, 5 }, { AER_ATTR_INVERSE, 7 }, { AER_ATTR_HIDDEN, 8 }, { AER_ATTR_STRIKE, 9 },
    };
    size_t n = 0;
    int k = snprintf(b, cap, "0");
    if (k < 0 || (size_t)k >= cap) return 0;
    n = (size_t)k;
    for (size_t i = 0; i < sizeof at / sizeof *at; i++) {
        if (!(t->pen_attrs & at[i].bit)) continue;
        k = snprintf(b + n, cap - n, ";%u", at[i].code);
        if (k < 0 || (size_t)k >= cap - n) return 0;
        n += (size_t)k;
    }
    for (int bg = 0; bg < 2; bg++) {
        uint32_t c = bg ? t->pen_bg : t->pen_fg, v = c & 0xffffffu;
        unsigned base = bg ? 40u : 30u;
        if (AER_COLOR_KIND(c) == AER_COLOR_KIND_PALETTE && v < 8) k = snprintf(b + n, cap - n, ";%u", base + v);
        else if (AER_COLOR_KIND(c) == AER_COLOR_KIND_PALETTE && v < 16) k = snprintf(b + n, cap - n, ";%u", base + 60u + v - 8u);
        else if (AER_COLOR_KIND(c) == AER_COLOR_KIND_PALETTE) k = snprintf(b + n, cap - n, ";%u:5:%u", base + 8u, v);
        else if (AER_COLOR_KIND(c) == AER_COLOR_KIND_RGB)
            k = snprintf(b + n, cap - n, ";%u:2::%u:%u:%u", base + 8u, v >> 16, v >> 8 & 0xffu, v & 0xffu);
        else continue;
        if (k < 0 || (size_t)k >= cap - n) return 0;
        n += (size_t)k;
    }
    return n;
}

static void decrqss(aer_term *t, const uint8_t *s, size_t n)
{
    char v[160], out[200];
    int k = -1;
    if (n == 1 && s[0] == 'm') {
        size_t l = pen_sgr(t, v, sizeof v);
        if (l) k = snprintf(out, sizeof out, "\x1bP1$r%sm\x1b\\", v);
    } else if (n == 1 && s[0] == 'r') {
        k = snprintf(out, sizeof out, "\x1bP1$r%u;%ur\x1b\\", t->top + 1u, t->bot + 1u);
    } else if (n == 2 && s[0] == ' ' && s[1] == 'q') {
        unsigned st = t->cursor_style * 2u + 1u + (t->cursor_blink ? 0u : 1u); /* block 1/2, underline 3/4, bar 5/6 */
        k = snprintf(out, sizeof out, "\x1bP1$r%u q\x1b\\", st);
    } else if (n == 2 && s[0] == '"' && s[1] == 'p') {
        k = snprintf(out, sizeof out, "\x1bP1$r62;1\"p\x1b\\"); /* VT220 level, 7-bit controls */
    }
    if (k > 0 && (size_t)k < sizeof out) aer_resp_push(t, out, (size_t)k);
    else aer_resp_push(t, "\x1bP0$r\x1b\\", 7); /* not recognised (the request is not echoed) */
}

/* XTGETTCAP: capability names arrive hex-encoded, ';'-separated. Known names are answered with
 * constant values; an unknown name gets "DCS 0 + r ST" without echoing it (no stream bytes are
 * ever reflected into the child's input). */
static void xtgettcap(aer_term *t, const uint8_t *s, size_t n)
{
    static const struct { const char *name, *val; } caps[] = { /* val NULL: boolean */
        { "Co", "256" }, { "colors", "256" }, { "RGB", "8/8/8" },
        { "Tc", NULL }, { "Ms", "\x1b]52;%p1%s;%p2%s\a" }, { "Se", "\x1b[2 q" }, { "Ss", "\x1b[%p1%d q" },
        { "Sync", "\x1b[?2026%?%p1%{1}%-%tl%eh%;" }, { "BE", "\x1b[?2004h" }, { "BD", "\x1b[?2004l" },
    };
    size_t i = 0;
    while (i < n) {
        size_t a = i;
        while (i < n && s[i] != ';') i++;
        size_t hl = i - a;
        if (i < n) i++;
        char name[33];
        size_t nl = 0;
        bool ok = hl > 0 && hl % 2 == 0 && hl / 2 < sizeof name;
        for (size_t j = 0; ok && j < hl; j += 2) {
            int h = hex_val(s[a + j]), l = hex_val(s[a + j + 1]);
            ok = h >= 0 && l >= 0;
            if (ok) name[nl++] = (char)(h << 4 | l);
        }
        name[nl] = 0;
        size_t c = sizeof caps / sizeof *caps;
        if (ok)
            for (c = 0; c < sizeof caps / sizeof *caps; c++)
                if (strcmp(caps[c].name, name) == 0) break;
        if (c == sizeof caps / sizeof *caps) { aer_resp_push(t, "\x1bP0+r\x1b\\", 7); continue; }
        char out[160];
        size_t o = 0;
        int k = snprintf(out, sizeof out, "\x1bP1+r");
        o = (size_t)k;
        for (const char *q = caps[c].name; *q && o + 2 < sizeof out; q++) o += (size_t)snprintf(out + o, sizeof out - o, "%02X", (unsigned char)*q);
        if (caps[c].val) {
            out[o++] = '=';
            for (const char *q = caps[c].val; *q && o + 2 < sizeof out; q++)
                o += (size_t)snprintf(out + o, sizeof out - o, "%02X", (unsigned char)*q);
        }
        if (o + 2 < sizeof out) { out[o++] = 0x1b; out[o++] = '\\'; aer_resp_push(t, out, o); }
    }
}

void aer_do_dcs(aer_term *t)
{
    const uint8_t *s = t->p.osc;
    size_t n = t->p.osc_len;
    if (n >= 2 && s[0] == '$' && s[1] == 'q') decrqss(t, s + 2, n - 2);
    else if (n >= 2 && s[0] == '+' && s[1] == 'q') xtgettcap(t, s + 2, n - 2);
    /* Other DCS strings (Sixel, tmux passthrough, reply-shaped strings) are consumed silently, as
     * before DCS dispatch existed. */
}
