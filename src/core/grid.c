/* Grid, scrolling, erase, scrollback and resize. No parsing here. */
#include <stdlib.h>
#include <string.h>

#include "internal.h"

static inline air_cell blank_cell(const air_term *t)
{
    air_cell c = air_cell_make(0, 0, 0, 0, t->pen_bg);
    return c;
}

static inline air_cell **cur_rows(const air_term *t) { return t->grid[t->cur].rows; }

static void fill_cells(air_cell *p, size_t n, air_cell v)
{
    if (air_cell_bg(&v) == 0) {
        memset(p, 0, n * sizeof *p);
        return;
    }
    for (size_t i = 0; i < n; i++) p[i] = v;
}

/* ---- allocation ---- */

/* Test hook (internal.h): when non-zero, the Nth allocation made by grid/scrollback setup and
 * resize fails (one-shot), to exercise the all-or-nothing resize path. */
unsigned air_test_fail_alloc;

static void *rf_alloc(size_t n, bool zero)
{
    if (air_test_fail_alloc && --air_test_fail_alloc == 0) return NULL;
    return zero ? calloc(n, 1) : malloc(n);
}

int air_grid_alloc(air_grid *g, uint16_t cols, uint16_t rows)
{
    size_t n;
    g->cells = NULL;
    g->rows = NULL;
    if (cols == 0 || rows == 0 || cols > AIR_TERM_MAX_DIM || rows > AIR_TERM_MAX_DIM) return -1;
    if (__builtin_mul_overflow((size_t)cols, (size_t)rows, &n)) return -1;
    g->cells = rf_alloc(n * sizeof(air_cell), true); /* n <= 4096^2: cannot overflow size_t */
    g->rows = rf_alloc((size_t)rows * sizeof(air_cell *), false);
    if (!g->cells || !g->rows) {
        air_grid_free(g);
        return -1;
    }
    for (size_t y = 0; y < rows; y++) g->rows[y] = g->cells + y * cols;
    return 0;
}

void air_grid_free(air_grid *g)
{
    free(g->cells);
    free(g->rows);
    g->cells = NULL;
    g->rows = NULL;
}

void air_tabs_reset(air_term *t)
{
    for (size_t i = 0; i < t->cols; i++) t->tabs[i] = (i % 8 == 0);
}

void air_grid_mark_all_dirty(air_term *t) { memset(t->dirty, 1, t->rows); }

/* ---- scrollback ---- */

static bool cell_blank(const air_cell *c)
{
    return (air_cell_cp(c) == 0 || air_cell_cp(c) == ' ') && air_cell_fg(c) == 0 && air_cell_bg(c) == 0 && air_cell_attrs(c) == 0 &&
           !(air_cell_flags(c) & AIR_CELL_WRAPPED) && air_cell_mark_id(c) == 0;
}

/* Length of row[0..n) without trailing blank cells. An all-zero cell is blank (air_cell has no
 * padding: 3 x uint32), so runs of cleared cells are skipped four at a time (48 bytes, loaded with
 * memcpy: cells are only 4-byte aligned) with word ORs before the exact per-cell test. Equivalent
 * to the per-cell loop (differential test in test_core). */
size_t air_row_trim(const air_cell *row, size_t n)
{
    _Static_assert(sizeof(air_cell) == 12, "air_cell layout");
    while (n >= 4) {
        uint64_t w[6];
        memcpy(w, row + n - 4, sizeof w);
        if ((w[0] | w[1] | w[2] | w[3] | w[4] | w[5]) != 0) break;
        n -= 4;
    }
    while (n > 0 && cell_blank(&row[n - 1])) n--;
    return n;
}

/* Index share: one entry per 256 budget bytes (the arena then fills before the index when lines
 * average >= 15 cells). At least one entry. */
enum { SB_OK, SB_NONE, SB_OOM }; /* SB_NONE: budget cannot hold any storage */
static int sb_setup(air_scrollback *sb)
{
    if (sb->lines) return SB_OK;
    if (sb->budget == 0) return SB_NONE;
    size_t nmax = sb->budget / 256u;
    if (nmax == 0) nmax = 1;
    if (sb->budget < nmax * sizeof(air_sbline)) return SB_NONE; /* budget < 16 bytes */
    size_t ccap = (sb->budget - nmax * sizeof(air_sbline)) / sizeof(air_cell);
    air_sbline *lines = rf_alloc(nmax * sizeof *lines, false);
    air_cell *cells = ccap ? rf_alloc(ccap * sizeof *cells, false) : NULL;
    if (!lines || (ccap && !cells)) {
        free(lines);
        free(cells);
        return SB_OOM;
    }
    sb->lines = lines;
    sb->cells = cells;
    sb->nmax = nmax;
    sb->ccap = ccap;
    sb->head = sb->count = 0;
    sb->tail = 0;
    sb->used = ccap * sizeof(air_cell) + nmax * sizeof(air_sbline);
    return SB_OK;
}

static void sb_evict_oldest(air_scrollback *sb)
{
    sb->head = sb->head + 1 == sb->nmax ? 0 : sb->head + 1;
    sb->count--;
}

/* ED 3: forget all history but keep the arena (no free/malloc churn on repeated clears). */
void air_sb_reset(air_scrollback *sb)
{
    sb->head = sb->count = 0;
    sb->tail = 0;
}

void air_sb_clear(air_scrollback *sb)
{
    free(sb->lines);
    free(sb->cells);
    sb->lines = NULL;
    sb->cells = NULL;
    sb->ccap = sb->nmax = sb->head = sb->count = 0;
    sb->tail = 0;
    sb->used = 0;
}

const air_cell *air_sb_line(const air_scrollback *sb, size_t idx, uint16_t *len)
{
    const air_sbline *l = &sb->lines[(sb->head + idx) % sb->nmax];
    *len = l->len;
    return l->len ? sb->cells + l->start % sb->ccap : NULL;
}

/* Append row[0..len) (already trimmed; arena must exist). O(len) copy + amortised O(1) eviction. */
static void sb_push_cells(air_scrollback *sb, const air_cell *row, size_t len)
{
    if (!sb->lines || len > sb->ccap) return; /* no storage, or longer than the whole arena (tiny budgets only) */
    if (sb->count == sb->nmax) sb_evict_oldest(sb);
    uint64_t start = sb->tail;
    if (len) {
        size_t phys = (size_t)(start % sb->ccap);
        if (phys + len > sb->ccap) start += sb->ccap - phys; /* skip the tail of this lap */
    }
    uint64_t end = start + len;
    while (sb->count > 0 && end - sb->lines[sb->head].start > sb->ccap) sb_evict_oldest(sb);
    if (len) memcpy(sb->cells + start % sb->ccap, row, len * sizeof(air_cell));
    size_t slot = sb->head + sb->count;
    if (slot >= sb->nmax) slot -= sb->nmax;
    sb->lines[slot] = (air_sbline){ start, (uint16_t)len };
    sb->count++;
    sb->tail = end;
}

/* No allocation after the first call. */
void air_sb_push(air_term *t, const air_cell *row)
{
    air_scrollback *sb = &t->sb;
    if (sb_setup(sb) != SB_OK) return;
    sb_push_cells(sb, row, air_row_trim(row, t->cols));
}

/* ---- erase / blank helpers ---- */

void air_grid_erase(air_term *t, uint16_t y, uint16_t x0, uint16_t x1)
{
    if (x1 > t->cols) x1 = t->cols;
    if (y >= t->rows || x0 >= x1) return;
    air_cell *row = cur_rows(t)[y];
    if (x0 > 0 && (air_cell_flags(&row[x0]) & AIR_CELL_WIDE_SPACER)) x0--;
    if (x1 < t->cols && (air_cell_flags(&row[x1 - 1]) & AIR_CELL_WIDE)) x1++;
    fill_cells(row + x0, (size_t)(x1 - x0), blank_cell(t));
    t->dirty[y] = 1;
}

void air_grid_clear_screen(air_term *t, int which)
{
    if (which == 0) {
        air_grid_erase(t, t->cy, t->cx, t->cols);
        for (uint16_t y = (uint16_t)(t->cy + 1); y < t->rows; y++) air_grid_erase(t, y, 0, t->cols);
    } else if (which == 1) {
        for (uint16_t y = 0; y < t->cy; y++) air_grid_erase(t, y, 0, t->cols);
        air_grid_erase(t, t->cy, 0, (uint16_t)(t->cx + 1));
    } else {
        for (uint16_t y = 0; y < t->rows; y++) air_grid_erase(t, y, 0, t->cols);
    }
}

void air_grid_insert_cells(air_term *t, uint16_t n)
{
    air_cell *row = cur_rows(t)[t->cy];
    uint16_t x = t->cx;
    if (n > t->cols - x) n = (uint16_t)(t->cols - x);
    if (n == 0) return;
    air_cell b = blank_cell(t);
    if (x > 0 && (air_cell_flags(&row[x]) & AIR_CELL_WIDE_SPACER)) row[x - 1] = row[x] = b;
    memmove(row + x + n, row + x, (size_t)(t->cols - x - n) * sizeof *row);
    fill_cells(row + x, n, b);
    if (air_cell_flags(&row[t->cols - 1]) & AIR_CELL_WIDE) row[t->cols - 1] = b;
    t->dirty[t->cy] = 1;
}

void air_grid_delete_cells(air_term *t, uint16_t n)
{
    air_cell *row = cur_rows(t)[t->cy];
    uint16_t x = t->cx;
    if (n > t->cols - x) n = (uint16_t)(t->cols - x);
    if (n == 0) return;
    air_cell b = blank_cell(t);
    if (x > 0 && (air_cell_flags(&row[x]) & AIR_CELL_WIDE_SPACER)) row[x - 1] = row[x] = b;
    memmove(row + x, row + x + n, (size_t)(t->cols - x - n) * sizeof *row);
    fill_cells(row + t->cols - n, n, b);
    if (x + n < t->cols && (air_cell_flags(&row[x]) & AIR_CELL_WIDE_SPACER)) row[x] = b;
    t->dirty[t->cy] = 1;
}

/* ---- scrolling ---- */

static void reverse_ptrs(air_cell **a, size_t n)
{
    for (size_t i = 0, j = n; i + 1 < j; i++, j--) {
        air_cell *tmp = a[i];
        a[i] = a[j - 1];
        a[j - 1] = tmp;
    }
}

void air_grid_scroll_up(air_term *t, uint16_t top, uint16_t bot, uint16_t n, bool to_history)
{
    air_cell **r = cur_rows(t);
    size_t height = (size_t)bot - top + 1;
    if (n > height) n = (uint16_t)height;
    if (n == 0) return;
    if (to_history && t->cur == 0 && top == 0)
        for (uint16_t i = 0; i < n; i++) air_sb_push(t, r[i]);
    if (n == 1) {
        air_cell *first = r[top];
        memmove(r + top, r + top + 1, (height - 1) * sizeof *r);
        r[bot] = first;
    } else {
        reverse_ptrs(r + top, n);
        reverse_ptrs(r + top + n, height - n);
        reverse_ptrs(r + top, height);
    }
    air_cell b = blank_cell(t);
    for (size_t i = height - n; i < height; i++) fill_cells(r[top + i], t->cols, b);
    memset(t->dirty + top, 1, height);
}

void air_grid_scroll_down(air_term *t, uint16_t top, uint16_t bot, uint16_t n)
{
    air_cell **r = cur_rows(t);
    size_t height = (size_t)bot - top + 1;
    if (n > height) n = (uint16_t)height;
    if (n == 0) return;
    if (n == 1) {
        air_cell *last = r[bot];
        memmove(r + top + 1, r + top, (height - 1) * sizeof *r);
        r[top] = last;
    } else {
        reverse_ptrs(r + top, height - n);
        reverse_ptrs(r + top + (height - n), n);
        reverse_ptrs(r + top, height);
    }
    air_cell b = blank_cell(t);
    for (size_t i = 0; i < n; i++) fill_cells(r[top + i], t->cols, b);
    memset(t->dirty + top, 1, height);
}

void air_grid_linefeed(air_term *t)
{
    t->pending_wrap = false;
    if (t->cy == t->bot) air_grid_scroll_up(t, t->top, t->bot, 1, true);
    else if (t->cy + 1 < t->rows) t->cy++;
}

void air_grid_reverse_index(air_term *t)
{
    t->pending_wrap = false;
    if (t->cy == t->top) air_grid_scroll_down(t, t->top, t->bot, 1);
    else if (t->cy > 0) t->cy--;
}

/* ---- printing ---- */

/* Blank any wide-character partner that overwriting [x, x+w) would orphan. */
static void fix_halves(air_term *t, air_cell *row, uint16_t x, uint16_t w)
{
    air_cell b = blank_cell(t);
    if (x > 0 && (air_cell_flags(&row[x]) & AIR_CELL_WIDE_SPACER)) row[x - 1] = b;
    if (x + w < t->cols && (air_cell_flags(&row[x + w - 1]) & AIR_CELL_WIDE)) row[x + w] = b;
}

static void wrap_now(air_term *t)
{
    air_cell *lc = &cur_rows(t)[t->cy][t->cols - 1];
    air_cell_set_flags(lc, air_cell_flags(lc) | AIR_CELL_WRAPPED);
    t->cx = 0;
    air_grid_linefeed(t);
}

/* ---- combining marks ---- */

static uint32_t mark_hash(const uint32_t *cp, uint32_t n)
{
    uint32_t h = 2166136261u ^ n;
    for (uint32_t i = 0; i < n; i++) { h ^= cp[i]; h *= 16777619u; }
    return h;
}

/* Id of the sequence cp[0..n), interning it if new. 0 if the table is full or memory is short. */
static unsigned mark_intern(air_marks *m, const uint32_t *cp, uint32_t n)
{
    if (!m->hash) {
        m->hash = calloc(AIR_MARK_HASH, sizeof *m->hash);
        if (!m->hash) return 0;
    }
    /* Probe length is capped: untrusted output could otherwise build one long collision run
     * (the hash is unkeyed) and make every later lookup walk it. Past the cap the mark is dropped. */
    uint32_t i = mark_hash(cp, n) & (AIR_MARK_HASH - 1u);
    for (unsigned probe = 0;; probe++) {
        if (probe == AIR_MARK_PROBES) return 0;
        unsigned id = m->hash[i];
        if (id == 0) break;
        const air_markseq *e = &m->seq[id - 1];
        if (e->n == n && memcmp(e->cp, cp, n * sizeof *cp) == 0) return id;
        i = (i + 1) & (AIR_MARK_HASH - 1u);
    }
    if (m->n == AIR_MARK_IDS) return 0;
    if (m->n == m->cap) {
        unsigned nc = m->cap ? m->cap * 2 : 16;
        if (nc > AIR_MARK_IDS) nc = AIR_MARK_IDS;
        air_markseq *ns = realloc(m->seq, nc * sizeof *ns);
        if (!ns) return 0;
        m->seq = ns;
        m->cap = nc;
    }
    air_markseq *e = &m->seq[m->n];
    memset(e, 0, sizeof *e);
    memcpy(e->cp, cp, n * sizeof *cp);
    e->n = n;
    m->hash[i] = (uint16_t)++m->n;
    return m->n;
}

void air_marks_free(air_marks *m)
{
    free(m->seq);
    free(m->hash);
    memset(m, 0, sizeof *m);
}

/* Attach a zero-width code point to the character left of the cursor (the cell just printed,
 * or the lead half of a wide character). Dropped at column 0 with nothing printed, on an empty
 * cell, beyond AIR_MAX_MARKS marks, or when the id table is full. */
static void attach_mark(air_term *t, uint32_t cp)
{
    uint16_t x;
    if (t->pending_wrap) x = t->cx;
    else if (t->cx > 0) x = (uint16_t)(t->cx - 1);
    else return;
    air_cell *row = cur_rows(t)[t->cy];
    if ((air_cell_flags(&row[x]) & AIR_CELL_WIDE_SPACER) && x > 0) x--;
    air_cell *c = &row[x];
    if (air_cell_cp(c) == 0) return;
    uint32_t seq[AIR_MAX_MARKS];
    uint32_t n = 0;
    unsigned id = air_cell_mark_id(c);
    if (id > t->marks.n) return; /* not reachable: ids only come from mark_intern */
    if (id) {
        const air_markseq *e = &t->marks.seq[id - 1];
        n = e->n;
        memcpy(seq, e->cp, n * sizeof *seq);
    }
    if (n == AIR_MAX_MARKS) return;
    seq[n++] = cp;
    unsigned nid = mark_intern(&t->marks, seq, n);
    if (!nid) return;
    air_cell_set_mark_id(c, nid);
    t->dirty[t->cy] = 1;
}

size_t air_term_marks(const air_term *t, const air_cell *c, uint32_t *out, size_t cap)
{
    unsigned id = air_cell_mark_id(c);
    if (id == 0 || id > t->marks.n) return 0;
    const air_markseq *e = &t->marks.seq[id - 1];
    for (size_t i = 0; i < e->n && i < cap; i++) out[i] = e->cp[i];
    return e->n;
}

void air_grid_print(air_term *t, uint32_t cp)
{
    int w = air_wcwidth(cp);
    if (w == 0) {
        attach_mark(t, cp);
        return;
    }
    if (w < 0) return;
    if (w == 2 && t->cols < 2) return;
    if (t->pending_wrap) {
        if (t->modes & AIR_MODE_AUTOWRAP) wrap_now(t);
        t->pending_wrap = false;
    }
    if (t->cx + w > t->cols) { /* wide char with one column left */
        if (!(t->modes & AIR_MODE_AUTOWRAP)) return;
        air_cell *last = cur_rows(t)[t->cy] + t->cx;
        fix_halves(t, cur_rows(t)[t->cy], t->cx, 1);
        *last = blank_cell(t);
        wrap_now(t);
    }
    if (t->modes & AIR_MODE_INSERT) air_grid_insert_cells(t, (uint16_t)w);
    air_cell *row = cur_rows(t)[t->cy];
    fix_halves(t, row, t->cx, (uint16_t)w);
    row[t->cx] = air_cell_make(cp, w == 2 ? AIR_CELL_WIDE : 0, t->pen_attrs, t->pen_fg, t->pen_bg);
    if (w == 2) row[t->cx + 1] = air_cell_make(0, AIR_CELL_WIDE_SPACER, t->pen_attrs, t->pen_fg, t->pen_bg);
    t->dirty[t->cy] = 1;
    t->cx = (uint16_t)(t->cx + w);
    if (t->cx >= t->cols) {
        t->cx = (uint16_t)(t->cols - 1);
        t->pending_wrap = true;
    }
}

bool air_test_no_text_fastpath;

size_t air_grid_print_text(air_term *t, const uint8_t *s, size_t n)
{
    if (air_test_no_text_fastpath || t->g[t->gl] || (t->modes & AIR_MODE_INSERT)) return 0;
    const uint32_t fg = t->pen_fg, bg = t->pen_bg;
    const uint16_t attrs = t->pen_attrs, cols = t->cols;
    size_t i = 0;
    while (i < n) {
        uint32_t c = s[i], cp;
        size_t len;
        if (c - 0x20u < 0x5fu) {
            size_t j = i + 1;
            while (j < n && s[j] - 0x20u < 0x5fu) j++;
            if (j - i >= 8) { air_grid_print_ascii(t, s + i, j - i); i = j; continue; } /* bulk row writes */
            cp = c;
            len = 1;
        } else if (c - 0xc2u <= 0x1du) {
            if (n - i < 2 || (s[i + 1] & 0xc0) != 0x80) break;
            cp = (c & 0x1fu) << 6 | (s[i + 1] & 0x3fu);
            len = 2;
        } else if (c - 0xe0u <= 0x0fu) {
            if (n - i < 3) break;
            uint8_t lo = c == 0xe0 ? 0xa0 : 0x80, hi = c == 0xed ? 0x9f : 0xbf;
            if (s[i + 1] < lo || s[i + 1] > hi || (s[i + 2] & 0xc0) != 0x80) break;
            cp = (c & 0x0fu) << 12 | (s[i + 1] & 0x3fu) << 6 | (s[i + 2] & 0x3fu);
            len = 3;
        } else if (c - 0xf0u <= 0x04u) {
            if (n - i < 4) break;
            uint8_t lo = c == 0xf0 ? 0x90 : 0x80, hi = c == 0xf4 ? 0x8f : 0xbf;
            if (s[i + 1] < lo || s[i + 1] > hi || (s[i + 2] & 0xc0) != 0x80 || (s[i + 3] & 0xc0) != 0x80) break;
            cp = (c & 0x07u) << 18 | (s[i + 1] & 0x3fu) << 12 | (s[i + 2] & 0x3fu) << 6 | (s[i + 3] & 0x3fu);
            len = 4;
        } else {
            break; /* C0, DEL, invalid lead byte: the state machine handles it */
        }
        i += len;
        int w = len == 1 ? 1 : air_wcwidth(cp);
        if (w <= 0 || t->pending_wrap || t->cx + w > cols) { air_grid_print(t, cp); continue; }
        /* Same effect as air_grid_print for a character that fits without wrapping. */
        air_cell *row = cur_rows(t)[t->cy];
        uint16_t x = t->cx;
        fix_halves(t, row, x, (uint16_t)w);
        row[x] = air_cell_make(cp, w == 2 ? AIR_CELL_WIDE : 0, attrs, fg, bg);
        if (w == 2) row[x + 1] = air_cell_make(0, AIR_CELL_WIDE_SPACER, attrs, fg, bg);
        t->dirty[t->cy] = 1;
        x = (uint16_t)(x + w);
        if (x >= cols) { x = (uint16_t)(cols - 1); t->pending_wrap = true; }
        t->cx = x;
    }
    return i;
}

uint32_t air_dec_graphics(uint8_t c)
{
    static const uint16_t map[32] = {
        0x00a0, 0x25c6, 0x2592, 0x2409, 0x240c, 0x240d, 0x240a, 0x00b0, 0x00b1, 0x2424, 0x240b,
        0x2518, 0x2510, 0x250c, 0x2514, 0x253c, 0x23ba, 0x23bb, 0x2500, 0x23bc, 0x23bd, 0x251c,
        0x2524, 0x2534, 0x252c, 0x2502, 0x2264, 0x2265, 0x03c0, 0x2260, 0x00a3, 0x00b7,
    };
    return c >= 0x5f && c <= 0x7e ? map[c - 0x5f] : c;
}

void air_grid_print_ascii(air_term *t, const uint8_t *s, size_t n)
{
    if (t->g[t->gl]) { /* DEC special graphics active: translate (rare, slow path is fine) */
        for (size_t i = 0; i < n; i++) air_grid_print(t, air_dec_graphics(s[i]));
        return;
    }
    while (n) {
        if (t->pending_wrap || (t->modes & AIR_MODE_INSERT)) {
            air_grid_print(t, *s++);
            n--;
            continue;
        }
        air_cell *row = cur_rows(t)[t->cy];
        size_t span = t->cols - t->cx;
        if (span > n) span = n;
        uint16_t x = t->cx;
        fix_halves(t, row, x, (uint16_t)span);
        air_cell c = air_cell_make(0, 0, t->pen_attrs, t->pen_fg, t->pen_bg);
        for (size_t k = 0; k < span; k++) {
            air_cell_set_cp(&c, s[k]);
            row[x + k] = c;
        }
        t->dirty[t->cy] = 1;
        s += span;
        n -= span;
        if (x + span >= t->cols) {
            t->cx = (uint16_t)(t->cols - 1);
            t->pending_wrap = true;
        } else {
            t->cx = (uint16_t)(x + span);
        }
    }
}

/* ---- resize with reflow ----
 *
 * Primary screen. The old history (scrollback lines, then the screen rows) is one sequence of
 * "old rows" numbered 0..hist+orows-1. Consecutive rows where all but the last end in a cell with
 * AIR_CELL_WRAPPED form a logical line. Each logical line is re-laid-out at the new width and
 * the resulting "new rows" are numbered globally. Window anchoring (rule F):
 *   ci   = new row holding the cursor (the cursor tracks the same logical character),
 *   want = screen row the cursor should occupy: growing in rows: cy_old + (rows - orows)
 *          (history is pulled back as far as it exists); shrinking: min(cy_old, rows - 1);
 *          when reflow makes the cursor's own logical line taller, also at least the row that keeps
 *          that line's first row where it was (so a long prompt does not push its start away);
 *   s    = max(0, ci - want): new rows [0,s) go to scrollback, [s, s+rows) are the screen,
 *          rows after the window are dropped (content below the cursor can be truncated).
 * So content stays bottom-anchored when the cursor is at the bottom (shell), keeps its screen row
 * otherwise, and sits at the top when there is no history to pull.
 * Pass A counts rows up to the cursor's line (finds ci); pass B emits. Neither materialises a
 * logical line: cells stream from the old rows into a one-row scratch buffer, so memory is
 * O(cols) beyond the new structures, and work is O(old cells + new rows). New rows are at most
 * cols (<= 4096) cells, so the uint16 scrollback length is never exceeded.
 * Padding: a wide character that does not fit in the last column leaves that cell as
 * {cp 0, flags == WRAPPED} (bg of the character) and wraps; such a cell is not content on the
 * next reflow. Wide characters on a 1-column screen degrade to one narrow cell (never dropped).
 * Atomic: every allocation happens before the commit point; nothing at or after it can fail.
 * The new scrollback is a second arena of the same geometry (transient 2x virtual size; only
 * written pages become resident). */

typedef struct rf_track {
    bool enabled, extend; /* extend: pad the line with blank cells so the position exists */
    bool after;           /* insertion point after cell off-1 (pending wrap) instead of at cell off */
    uint64_t g;           /* old row */
    uint16_t x;
    uint64_t off;         /* offset inside the logical line (set per line) */
    bool active, fired, pend;
    uint64_t gr;          /* destination new row */
    uint16_t col;
} rf_track;

typedef struct rf {
    const air_term *t;
    uint64_t hist, total;
    uint16_t ocols, ncols, nrows;
    bool emit, done;
    uint64_t s;           /* first screen row */
    air_cell *buf;        /* scratch for the row being built */
    uint16_t col;
    uint64_t gr;
    uint64_t idx;         /* source cells consumed in this logical line */
    uint64_t cl_g, cl_gr; /* first old row / first new row of the cursor's logical line */
    air_grid *ng;         /* new primary grid (emit pass) */
    air_scrollback *ns;   /* new scrollback, may have no storage */
    rf_track tr[2];
} rf;

static const air_cell *rf_row(const rf *c, uint64_t g, size_t *len)
{
    if (g < c->hist) {
        uint16_t l;
        const air_cell *p = air_sb_line(&c->t->sb, (size_t)g, &l);
        *len = l;
        return p;
    }
    *len = c->ocols;
    return c->t->grid[0].rows[g - c->hist];
}

static bool rf_padding(const air_cell *x) { return air_cell_cp(x) == 0 && air_cell_flags(x) == AIR_CELL_WRAPPED; }

static bool rf_wrapped(const rf *c, uint64_t g)
{
    size_t n;
    const air_cell *p = rf_row(c, g, &n);
    return n > 0 && (air_cell_flags(&p[n - 1]) & AIR_CELL_WRAPPED);
}

/* Cells of row g that are content: without the wide-padding cell of a wrapped row. */
static const air_cell *rf_eff(const rf *c, uint64_t g, size_t *n)
{
    const air_cell *p = rf_row(c, g, n);
    if (*n > 0 && rf_padding(&p[*n - 1])) (*n)--;
    return p;
}

/* Trailing blanks of the last row of a logical line (a WRAPPED flag does not make a cell content).
 * A wide lead keeps its spacer when the row has one. */
static size_t rf_trim(const air_cell *p, size_t n)
{
    size_t full = n;
    for (;;) {
        n = air_row_trim(p, n);
        if (n == 0 || !(air_cell_flags(&p[n - 1]) & AIR_CELL_WRAPPED)) break;
        air_cell x = p[n - 1];
        air_cell_set_flags(&x, air_cell_flags(&x) & ~(unsigned)AIR_CELL_WRAPPED);
        if (!cell_blank(&x)) break;
        n--;
    }
    if (n > 0 && n < full && (air_cell_flags(&p[n - 1]) & AIR_CELL_WIDE)) n++;
    return n;
}

static void rf_finish_row(rf *c, bool wrapped, bool pad)
{
    if (c->emit) {
        if (wrapped) {
            air_cell *last = &c->buf[c->ncols - 1];
            /* {cp 0, flags == WRAPPED} means "padding"; real empty content there becomes a space */
            if (!pad && air_cell_cp(last) == 0 && air_cell_flags(last) == 0) air_cell_set_cp(last, ' ');
            air_cell_set_flags(last, air_cell_flags(last) | AIR_CELL_WRAPPED);
        }
        if (c->gr < c->s) {
            size_t len = wrapped ? c->ncols : air_row_trim(c->buf, c->ncols);
            sb_push_cells(c->ns, c->buf, len);
        } else if (c->gr - c->s < c->nrows) {
            air_cell *dst = c->ng->rows[c->gr - c->s];
            memcpy(dst, c->buf, (size_t)c->ncols * sizeof *dst);
            if (c->gr - c->s + 1 == c->nrows) { /* last screen row: nothing follows it */
                air_cell_set_flags(&dst[c->ncols - 1], air_cell_flags(&dst[c->ncols - 1]) & ~(unsigned)AIR_CELL_WRAPPED);
                c->done = true;
            }
        }
        memset(c->buf, 0, (size_t)c->ncols * sizeof *c->buf);
    }
    c->gr++;
    c->col = 0;
}

/* Place one character (lead + optional spacer) consuming sc source cells. */
static void rf_place(rf *c, air_cell lead, const air_cell *sp, unsigned sc)
{
    unsigned w = sp ? 2u : 1u;
    if (w == 2 && c->ncols < 2) {
        air_cell_set_flags(&lead, air_cell_flags(&lead) & ~(unsigned)AIR_CELL_WIDE);
        sp = NULL;
        w = 1;
    }
    if (c->col == c->ncols) rf_finish_row(c, true, false);
    else if (c->col + w > c->ncols) { /* wide character, one column left: pad and wrap */
        if (c->emit) c->buf[c->col] = air_cell_make(0, 0, 0, 0, air_cell_bg(&lead));
        c->col = c->ncols;
        rf_finish_row(c, true, true);
    }
    if (c->done) return;
    for (int k = 0; k < 2; k++) {
        rf_track *r = &c->tr[k];
        if (!r->active || r->fired) continue;
        if (!r->after) {
            if (r->off >= c->idx && r->off < c->idx + sc) {
                r->fired = true;
                r->gr = c->gr;
                r->col = (uint16_t)(c->col + (r->off - c->idx < w ? r->off - c->idx : w - 1));
            }
        } else if (c->idx + sc >= r->off) {
            r->fired = true;
            r->gr = c->gr;
            if (c->col + w >= c->ncols) {
                r->col = (uint16_t)(c->ncols - 1);
                r->pend = true;
            } else {
                r->col = (uint16_t)(c->col + w);
            }
        }
    }
    if (c->emit) {
        c->buf[c->col] = lead;
        if (sp) c->buf[c->col + 1] = *sp;
    }
    c->col = (uint16_t)(c->col + w);
    c->idx += sc;
}

/* Lay out the logical line starting at old row g; returns its last old row. */
static uint64_t rf_line(rf *c, uint64_t g)
{
    uint64_t g1 = g;
    while (g1 + 1 < c->total && rf_wrapped(c, g1)) g1++;
    if (c->tr[0].enabled && c->tr[0].g >= g && c->tr[0].g <= g1) {
        c->cl_g = g;
        c->cl_gr = c->gr;
    }
    uint64_t lr = g1;
    size_t nl;
    for (;;) {
        size_t n;
        const air_cell *p = rf_eff(c, lr, &n);
        nl = rf_trim(p, n);
        if (nl > 0 || lr == g) break;
        lr--;
    }
    uint64_t len = nl; /* content cells of the trimmed line */
    for (uint64_t r = g; r < lr; r++) {
        size_t n;
        (void)rf_eff(c, r, &n);
        len += n;
    }
    uint64_t ext = 0;
    for (int k = 0; k < 2; k++) {
        rf_track *r = &c->tr[k];
        r->active = r->enabled && r->g >= g && r->g <= g1;
        if (!r->active) continue;
        uint64_t off = 0;
        for (uint64_t q = g; q < r->g; q++) {
            size_t n;
            (void)rf_eff(c, q, &n);
            off += n;
        }
        if (r->after) {
            size_t n;
            (void)rf_eff(c, r->g, &n);
            off += (size_t)r->x + 1 < n ? (size_t)r->x + 1 : n;
            if (off == 0) r->after = false; /* nothing before the cursor: plain position 0 */
        } else {
            off += r->x;
        }
        r->off = off;
        uint64_t need = r->after ? off : off + 1;
        if (r->extend && need > len && need - len > ext) ext = need - len;
    }
    c->idx = 0;
    for (uint64_t r = g; r <= lr && !c->done; r++) {
        size_t n;
        const air_cell *p = rf_eff(c, r, &n);
        if (r == lr) n = nl;
        for (size_t i = 0; i < n && !c->done; i++) {
            air_cell a = p[i];
            air_cell_set_flags(&a, air_cell_flags(&a) & ~(unsigned)AIR_CELL_WRAPPED);
            if (air_cell_flags(&a) & AIR_CELL_WIDE) {
                if (i + 1 < n && (air_cell_flags(&p[i + 1]) & AIR_CELL_WIDE_SPACER)) {
                    air_cell sp = p[i + 1];
                    air_cell_set_flags(&sp, air_cell_flags(&sp) & ~(unsigned)AIR_CELL_WRAPPED);
                    rf_place(c, a, &sp, 2);
                    i++;
                } else if (i + 1 == n) { /* spacer was trimmed from stored history: restore it */
                    air_cell sp = air_cell_make(0, AIR_CELL_WIDE_SPACER, air_cell_attrs(&a), air_cell_fg(&a), air_cell_bg(&a));
                    rf_place(c, a, &sp, 1);
                } else {
                    air_cell_set_flags(&a, air_cell_flags(&a) & ~(unsigned)AIR_CELL_WIDE);
                    rf_place(c, a, NULL, 1);
                }
            } else {
                if (air_cell_flags(&a) & AIR_CELL_WIDE_SPACER) { /* orphan half: keep colours, drop the flag */
                    air_cell_set_cp(&a, 0);
                    air_cell_set_flags(&a, 0);
                }
                rf_place(c, a, NULL, 1);
            }
        }
    }
    for (uint64_t k = 0; k < ext && !c->done; k++) rf_place(c, air_cell_make(0, 0, 0, 0, 0), NULL, 1);
    if (c->done) return g1;
    for (int k = 0; k < 2; k++) { /* positions beyond the content of a non-extending tracker */
        rf_track *r = &c->tr[k];
        if (!r->active || r->fired) continue;
        uint64_t rest = r->off > len ? r->off - len : 0;
        r->fired = true;
        r->gr = c->gr;
        r->pend = false;
        r->col = (uint16_t)(c->col + rest < c->ncols ? c->col + rest : (uint64_t)c->ncols - 1);
    }
    rf_finish_row(c, false, false);
    return g1;
}

static void rf_run(rf *c)
{
    for (uint64_t g = 0; g < c->total && !c->done;) {
        g = rf_line(c, g) + 1;
        if (!c->emit && c->tr[0].fired) break; /* pass A: the cursor row is known */
    }
}

/* Alt screen: no reflow, top-left aligned truncate/pad. */
static void copy_alt(air_grid *dst, const air_grid *src, uint16_t ocols, uint16_t orows, uint16_t cols, uint16_t rows)
{
    uint16_t mc = ocols < cols ? ocols : cols;
    for (uint16_t y = 0; y < orows && y < rows; y++) {
        air_cell *d = dst->rows[y];
        memcpy(d, src->rows[y], (size_t)mc * sizeof *d);
        if (cols != ocols) {
            for (uint16_t x = 0; x < mc; x++) air_cell_set_flags(&d[x], air_cell_flags(&d[x]) & ~(unsigned)AIR_CELL_WRAPPED);
            if (cols < ocols && (air_cell_flags(&d[mc - 1]) & AIR_CELL_WIDE)) d[mc - 1] = air_cell_make(0, 0, 0, 0, 0);
        }
    }
}

int air_grid_resize(air_term *t, uint16_t cols, uint16_t rows)
{
    if (cols == 0 || rows == 0 || cols > AIR_TERM_MAX_DIM || rows > AIR_TERM_MAX_DIM) return -1;
    const uint16_t ocols = t->cols, orows = t->rows;
    const uint64_t hist = t->sb.count;
    const bool alt = t->cur == 1;
    /* Primary cursor: the live one, or the DECSC slot 0 saved by 1049 while the alternate screen shows. */
    uint16_t mx = alt ? t->saved[0].x : t->cx, my = alt ? t->saved[0].y : t->cy;
    const bool mpend = alt ? t->saved[0].wrap : t->pending_wrap;
    if (mx >= ocols) mx = (uint16_t)(ocols - 1);
    if (my >= orows) my = (uint16_t)(orows - 1);

    air_grid ng[2] = {{NULL, NULL}, {NULL, NULL}};
    air_scrollback ns = { .budget = t->sb.budget };
    air_cell *buf = NULL;
    uint8_t *dirty = rf_alloc(rows, false);
    uint8_t *tabs = rf_alloc(cols, false);
    uint64_t s = 0;
    uint16_t ncx = 0, ncy = 0;
    bool npend = false;
    rf_track sv0 = {0};
    const uint64_t want_up = rows >= orows ? (uint64_t)my + (rows - orows) : (rows - 1u < my ? rows - 1u : my);
    const uint64_t want = want_up < (uint64_t)rows - 1 ? want_up : (uint64_t)rows - 1;
    const bool reflow = cols != ocols;
    if (!dirty || !tabs || air_grid_alloc(&ng[0], cols, rows) || air_grid_alloc(&ng[1], cols, rows)) goto fail;

    if (reflow) {
        rf c = { .t = t, .hist = hist, .total = hist + orows, .ocols = ocols, .ncols = cols, .nrows = rows,
                 .ng = &ng[0], .ns = &ns };
        buf = rf_alloc((size_t)cols * sizeof *buf, true);
        if (!buf) goto fail;
        c.buf = buf;
        c.tr[0] = (rf_track){ .enabled = true, .extend = true, .after = mpend, .g = hist + my, .x = mx };
        rf_run(&c); /* pass A: where does the cursor land? */
        const uint64_t ci = c.tr[0].gr;
        /* Also keep the cursor line's first row where it was (a long line growing taller must not
         * push its own beginning into history while the screen has room below). */
        int64_t keep = (int64_t)c.cl_g - (int64_t)hist + (int64_t)ci - (int64_t)c.cl_gr;
        uint64_t want2 = keep > (int64_t)want ? (uint64_t)keep : want;
        if (want2 > (uint64_t)rows - 1) want2 = (uint64_t)rows - 1;
        s = ci > want2 ? ci - want2 : 0;
        if (s > 0 && sb_setup(&ns) == SB_OOM) goto fail;
        if (!alt) {
            uint16_t sx = t->saved[0].x < ocols ? t->saved[0].x : (uint16_t)(ocols - 1);
            uint16_t sy = t->saved[0].y < orows ? t->saved[0].y : (uint16_t)(orows - 1);
            c.tr[1] = (rf_track){ .enabled = true, .after = t->saved[0].wrap, .g = hist + sy, .x = sx };
        }
        c.tr[0].fired = c.tr[0].pend = false;
        c.emit = true; /* pass B */
        c.done = false;
        c.s = s;
        c.gr = 0;
        c.col = 0;
        rf_run(&c);
        ncx = c.tr[0].col;
        ncy = (uint16_t)(c.tr[0].gr - s);
        npend = c.tr[0].pend;
        sv0 = c.tr[1];
    } else {
        s = hist + my > want ? hist + my - want : 0;
        if (s > hist && sb_setup(&t->sb) == SB_OOM) goto fail;
        for (uint64_t i = 0; i < rows; i++) { /* new screen row i is old row s+i */
            uint64_t q = s + i;
            air_cell *d = ng[0].rows[i];
            if (q < hist) {
                uint16_t l;
                const air_cell *p = air_sb_line(&t->sb, (size_t)q, &l);
                if (l > cols) l = cols; /* invariant: history rows are <= cols; clamp defensively */
                if (l) memcpy(d, p, (size_t)l * sizeof *d);
                if (l && l < cols && (air_cell_flags(&d[l - 1]) & AIR_CELL_WIDE)) /* trimmed spacer */
                    d[l] = air_cell_make(0, AIR_CELL_WIDE_SPACER, air_cell_attrs(&d[l - 1]), air_cell_fg(&d[l - 1]), air_cell_bg(&d[l - 1]));
            } else if (q - hist < orows) {
                memcpy(d, t->grid[0].rows[q - hist], (size_t)cols * sizeof *d);
            }
        }
        { air_cell *lc = &ng[0].rows[rows - 1][cols - 1]; air_cell_set_flags(lc, air_cell_flags(lc) & ~(unsigned)AIR_CELL_WRAPPED); } /* nothing follows the last row */
        ncx = mx;
        ncy = (uint16_t)(hist + my - s);
        npend = mpend;
    }
    copy_alt(&ng[1], &t->grid[1], ocols, orows, cols, rows);

    /* ---- commit point: nothing below can fail ---- */
    if (reflow) {
        if (ns.lines) {
            air_sb_clear(&t->sb);
            t->sb = ns;
        } else {
            air_sb_reset(&t->sb);
        }
    } else if (s > hist) {
        for (uint64_t y = 0; y < s - hist; y++) air_sb_push(t, t->grid[0].rows[y]);
    } else if (s < hist) { /* pulled back into the screen: drop them from the end of history */
        air_scrollback *sb = &t->sb;
        sb->count = (size_t)s;
        if (sb->count) {
            const air_sbline *l = &sb->lines[(sb->head + sb->count - 1) % sb->nmax];
            sb->tail = l->start + l->len;
        } else {
            sb->head = 0;
            sb->tail = 0;
        }
    }
    for (int k = 0; k < 2; k++) {
        air_grid_free(&t->grid[k]);
        t->grid[k] = ng[k];
    }
    free(buf);
    for (size_t i = 0; i < cols; i++) tabs[i] = i < ocols ? t->tabs[i] : (i % 8 == 0);
    free(t->tabs);
    t->tabs = tabs;
    free(t->dirty);
    t->dirty = dirty;
    t->cols = cols;
    t->rows = rows;
    t->top = 0;
    t->bot = (uint16_t)(rows - 1);

    /* saved[0] belongs to the primary screen (and doubles as its cursor while 1049 is active) */
    if (alt) {
        t->saved[0].x = ncx;
        t->saved[0].y = ncy;
        t->saved[0].wrap = npend;
        if (t->cx >= cols) t->cx = (uint16_t)(cols - 1);
        if (t->cy >= rows) t->cy = (uint16_t)(rows - 1);
        t->pending_wrap = t->pending_wrap && !reflow;
    } else {
        t->cx = ncx;
        t->cy = ncy;
        t->pending_wrap = npend;
        if (reflow) {
            if (sv0.fired && sv0.gr >= s && sv0.gr - s < rows) {
                t->saved[0].x = sv0.col;
                t->saved[0].y = (uint16_t)(sv0.gr - s);
                t->saved[0].wrap = sv0.pend;
            } else {
                t->saved[0].x = sv0.fired ? sv0.col : (uint16_t)(t->saved[0].x < cols ? t->saved[0].x : cols - 1);
                t->saved[0].y = sv0.fired && sv0.gr < s ? 0 : (uint16_t)(rows - 1);
                t->saved[0].wrap = false;
            }
        } else {
            uint64_t sy = hist + t->saved[0].y;
            t->saved[0].y = (uint16_t)(sy >= s ? (sy - s < rows ? sy - s : rows - 1u) : 0);
        }
    }
    for (int k = 0; k < 2; k++) {
        if (t->saved[k].x >= cols) t->saved[k].x = (uint16_t)(cols - 1);
        if (t->saved[k].y >= rows) t->saved[k].y = (uint16_t)(rows - 1);
    }
    air_grid_mark_all_dirty(t);
    return 0;

fail:
    free(dirty);
    free(tabs);
    free(buf);
    air_grid_free(&ng[0]);
    air_grid_free(&ng[1]);
    air_sb_clear(&ns);
    return -1;
}
