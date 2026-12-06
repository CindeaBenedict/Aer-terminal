/* Grid, scrolling, erase, scrollback and resize. No parsing here. */
#include <stdlib.h>
#include <string.h>

#include "internal.h"

static inline aer_cell blank_cell(const aer_term *t)
{
    aer_cell c = {0, 0, t->pen_bg, 0, 0};
    return c;
}

static inline aer_cell **cur_rows(const aer_term *t) { return t->grid[t->cur].rows; }

static void fill_cells(aer_cell *p, size_t n, aer_cell v)
{
    if (v.bg == 0) {
        memset(p, 0, n * sizeof *p);
        return;
    }
    for (size_t i = 0; i < n; i++) p[i] = v;
}

/* ---- allocation ---- */

int aer_grid_alloc(aer_grid *g, uint16_t cols, uint16_t rows)
{
    size_t n;
    g->cells = NULL;
    g->rows = NULL;
    if (cols == 0 || rows == 0 || cols > AER_TERM_MAX_DIM || rows > AER_TERM_MAX_DIM) return -1;
    if (__builtin_mul_overflow((size_t)cols, (size_t)rows, &n)) return -1;
    g->cells = calloc(n, sizeof(aer_cell));
    g->rows = malloc((size_t)rows * sizeof(aer_cell *));
    if (!g->cells || !g->rows) {
        aer_grid_free(g);
        return -1;
    }
    for (size_t y = 0; y < rows; y++) g->rows[y] = g->cells + y * cols;
    return 0;
}

void aer_grid_free(aer_grid *g)
{
    free(g->cells);
    free(g->rows);
    g->cells = NULL;
    g->rows = NULL;
}

void aer_tabs_reset(aer_term *t)
{
    for (size_t i = 0; i < t->cols; i++) t->tabs[i] = (i % 8 == 0);
}

void aer_grid_mark_all_dirty(aer_term *t) { memset(t->dirty, 1, t->rows); }

/* ---- scrollback ---- */

static bool cell_blank(const aer_cell *c)
{
    return (c->cp == 0 || c->cp == ' ') && c->fg == 0 && c->bg == 0 && c->attrs == 0 &&
           !(c->flags & AER_CELL_WRAPPED) && AER_CELL_MARK_ID(c) == 0;
}

/* Length of row[0..n) without trailing blank cells. An all-zero cell is blank (aer_cell has no
 * padding: 4+4+4+2+2 bytes), so runs of cleared cells are skipped four at a time with word ORs
 * before the exact per-cell test. Equivalent to the per-cell loop (differential test in test_core). */
size_t aer_row_trim(const aer_cell *row, size_t n)
{
    _Static_assert(sizeof(aer_cell) == 16, "aer_cell layout");
    while (n >= 4) {
        uint64_t w[8];
        memcpy(w, row + n - 4, sizeof w);
        if ((w[0] | w[1] | w[2] | w[3] | w[4] | w[5] | w[6] | w[7]) != 0) break;
        n -= 4;
    }
    while (n > 0 && cell_blank(&row[n - 1])) n--;
    return n;
}

/* Index share: one entry per 256 budget bytes (the arena then fills before the index when lines
 * average >= 15 cells). At least one entry. */
static bool sb_setup(aer_scrollback *sb)
{
    if (sb->lines) return true;
    size_t nmax = sb->budget / 256u;
    if (nmax == 0) nmax = 1;
    if (sb->budget < nmax * sizeof(aer_sbline)) return false; /* budget < 16 bytes */
    size_t ccap = (sb->budget - nmax * sizeof(aer_sbline)) / sizeof(aer_cell);
    aer_sbline *lines = malloc(nmax * sizeof *lines);
    aer_cell *cells = ccap ? malloc(ccap * sizeof *cells) : NULL;
    if (!lines || (ccap && !cells)) {
        free(lines);
        free(cells);
        return false;
    }
    sb->lines = lines;
    sb->cells = cells;
    sb->nmax = nmax;
    sb->ccap = ccap;
    sb->head = sb->count = 0;
    sb->tail = 0;
    sb->used = ccap * sizeof(aer_cell) + nmax * sizeof(aer_sbline);
    return true;
}

static void sb_evict_oldest(aer_scrollback *sb)
{
    sb->head = sb->head + 1 == sb->nmax ? 0 : sb->head + 1;
    sb->count--;
}

/* ED 3: forget all history but keep the arena (no free/malloc churn on repeated clears). */
void aer_sb_reset(aer_scrollback *sb)
{
    sb->head = sb->count = 0;
    sb->tail = 0;
}

void aer_sb_clear(aer_scrollback *sb)
{
    free(sb->lines);
    free(sb->cells);
    sb->lines = NULL;
    sb->cells = NULL;
    sb->ccap = sb->nmax = sb->head = sb->count = 0;
    sb->tail = 0;
    sb->used = 0;
}

const aer_cell *aer_sb_line(const aer_scrollback *sb, size_t idx, uint16_t *len)
{
    const aer_sbline *l = &sb->lines[(sb->head + idx) % sb->nmax];
    *len = l->len;
    return l->len ? sb->cells + l->start % sb->ccap : NULL;
}

/* O(len) copy + amortised O(1) eviction; no allocation after the first call. */
void aer_sb_push(aer_term *t, const aer_cell *row)
{
    aer_scrollback *sb = &t->sb;
    if (sb->budget == 0 || !sb_setup(sb)) return;
    size_t len = aer_row_trim(row, t->cols);
    if (len > sb->ccap) return; /* longer than the whole arena (tiny budgets only): not kept */
    if (sb->count == sb->nmax) sb_evict_oldest(sb);
    uint64_t start = sb->tail;
    if (len) {
        size_t phys = (size_t)(start % sb->ccap);
        if (phys + len > sb->ccap) start += sb->ccap - phys; /* skip the tail of this lap */
    }
    uint64_t end = start + len;
    while (sb->count > 0 && end - sb->lines[sb->head].start > sb->ccap) sb_evict_oldest(sb);
    if (len) memcpy(sb->cells + start % sb->ccap, row, len * sizeof(aer_cell));
    size_t slot = sb->head + sb->count;
    if (slot >= sb->nmax) slot -= sb->nmax;
    sb->lines[slot] = (aer_sbline){ start, (uint16_t)len };
    sb->count++;
    sb->tail = end;
}

/* ---- erase / blank helpers ---- */

void aer_grid_erase(aer_term *t, uint16_t y, uint16_t x0, uint16_t x1)
{
    if (x1 > t->cols) x1 = t->cols;
    if (y >= t->rows || x0 >= x1) return;
    aer_cell *row = cur_rows(t)[y];
    if (x0 > 0 && (row[x0].flags & AER_CELL_WIDE_SPACER)) x0--;
    if (x1 < t->cols && (row[x1 - 1].flags & AER_CELL_WIDE)) x1++;
    fill_cells(row + x0, (size_t)(x1 - x0), blank_cell(t));
    t->dirty[y] = 1;
}

void aer_grid_clear_screen(aer_term *t, int which)
{
    if (which == 0) {
        aer_grid_erase(t, t->cy, t->cx, t->cols);
        for (uint16_t y = (uint16_t)(t->cy + 1); y < t->rows; y++) aer_grid_erase(t, y, 0, t->cols);
    } else if (which == 1) {
        for (uint16_t y = 0; y < t->cy; y++) aer_grid_erase(t, y, 0, t->cols);
        aer_grid_erase(t, t->cy, 0, (uint16_t)(t->cx + 1));
    } else {
        for (uint16_t y = 0; y < t->rows; y++) aer_grid_erase(t, y, 0, t->cols);
    }
}

void aer_grid_insert_cells(aer_term *t, uint16_t n)
{
    aer_cell *row = cur_rows(t)[t->cy];
    uint16_t x = t->cx;
    if (n > t->cols - x) n = (uint16_t)(t->cols - x);
    if (n == 0) return;
    aer_cell b = blank_cell(t);
    if (x > 0 && (row[x].flags & AER_CELL_WIDE_SPACER)) row[x - 1] = row[x] = b;
    memmove(row + x + n, row + x, (size_t)(t->cols - x - n) * sizeof *row);
    fill_cells(row + x, n, b);
    if (row[t->cols - 1].flags & AER_CELL_WIDE) row[t->cols - 1] = b;
    t->dirty[t->cy] = 1;
}

void aer_grid_delete_cells(aer_term *t, uint16_t n)
{
    aer_cell *row = cur_rows(t)[t->cy];
    uint16_t x = t->cx;
    if (n > t->cols - x) n = (uint16_t)(t->cols - x);
    if (n == 0) return;
    aer_cell b = blank_cell(t);
    if (x > 0 && (row[x].flags & AER_CELL_WIDE_SPACER)) row[x - 1] = row[x] = b;
    memmove(row + x, row + x + n, (size_t)(t->cols - x - n) * sizeof *row);
    fill_cells(row + t->cols - n, n, b);
    if (x + n < t->cols && (row[x].flags & AER_CELL_WIDE_SPACER)) row[x] = b;
    t->dirty[t->cy] = 1;
}

/* ---- scrolling ---- */

static void reverse_ptrs(aer_cell **a, size_t n)
{
    for (size_t i = 0, j = n; i + 1 < j; i++, j--) {
        aer_cell *tmp = a[i];
        a[i] = a[j - 1];
        a[j - 1] = tmp;
    }
}

void aer_grid_scroll_up(aer_term *t, uint16_t top, uint16_t bot, uint16_t n, bool to_history)
{
    aer_cell **r = cur_rows(t);
    size_t height = (size_t)bot - top + 1;
    if (n > height) n = (uint16_t)height;
    if (n == 0) return;
    if (to_history && t->cur == 0 && top == 0)
        for (uint16_t i = 0; i < n; i++) aer_sb_push(t, r[i]);
    if (n == 1) {
        aer_cell *first = r[top];
        memmove(r + top, r + top + 1, (height - 1) * sizeof *r);
        r[bot] = first;
    } else {
        reverse_ptrs(r + top, n);
        reverse_ptrs(r + top + n, height - n);
        reverse_ptrs(r + top, height);
    }
    aer_cell b = blank_cell(t);
    for (size_t i = height - n; i < height; i++) fill_cells(r[top + i], t->cols, b);
    memset(t->dirty + top, 1, height);
}

void aer_grid_scroll_down(aer_term *t, uint16_t top, uint16_t bot, uint16_t n)
{
    aer_cell **r = cur_rows(t);
    size_t height = (size_t)bot - top + 1;
    if (n > height) n = (uint16_t)height;
    if (n == 0) return;
    if (n == 1) {
        aer_cell *last = r[bot];
        memmove(r + top + 1, r + top, (height - 1) * sizeof *r);
        r[top] = last;
    } else {
        reverse_ptrs(r + top, height - n);
        reverse_ptrs(r + top + (height - n), n);
        reverse_ptrs(r + top, height);
    }
    aer_cell b = blank_cell(t);
    for (size_t i = 0; i < n; i++) fill_cells(r[top + i], t->cols, b);
    memset(t->dirty + top, 1, height);
}

void aer_grid_linefeed(aer_term *t)
{
    t->pending_wrap = false;
    if (t->cy == t->bot) aer_grid_scroll_up(t, t->top, t->bot, 1, true);
    else if (t->cy + 1 < t->rows) t->cy++;
}

void aer_grid_reverse_index(aer_term *t)
{
    t->pending_wrap = false;
    if (t->cy == t->top) aer_grid_scroll_down(t, t->top, t->bot, 1);
    else if (t->cy > 0) t->cy--;
}

/* ---- printing ---- */

/* Blank any wide-character partner that overwriting [x, x+w) would orphan. */
static void fix_halves(aer_term *t, aer_cell *row, uint16_t x, uint16_t w)
{
    aer_cell b = blank_cell(t);
    if (x > 0 && (row[x].flags & AER_CELL_WIDE_SPACER)) row[x - 1] = b;
    if (x + w < t->cols && (row[x + w - 1].flags & AER_CELL_WIDE)) row[x + w] = b;
}

static void wrap_now(aer_term *t)
{
    cur_rows(t)[t->cy][t->cols - 1].flags |= AER_CELL_WRAPPED;
    t->cx = 0;
    aer_grid_linefeed(t);
}

/* ---- combining marks ---- */

static uint32_t mark_hash(const uint32_t *cp, uint32_t n)
{
    uint32_t h = 2166136261u ^ n;
    for (uint32_t i = 0; i < n; i++) { h ^= cp[i]; h *= 16777619u; }
    return h;
}

/* Id of the sequence cp[0..n), interning it if new. 0 if the table is full or memory is short. */
static unsigned mark_intern(aer_marks *m, const uint32_t *cp, uint32_t n)
{
    if (!m->hash) {
        m->hash = calloc(AER_MARK_HASH, sizeof *m->hash);
        if (!m->hash) return 0;
    }
    /* Probe length is capped: untrusted output could otherwise build one long collision run
     * (the hash is unkeyed) and make every later lookup walk it. Past the cap the mark is dropped. */
    uint32_t i = mark_hash(cp, n) & (AER_MARK_HASH - 1u);
    for (unsigned probe = 0;; probe++) {
        if (probe == AER_MARK_PROBES) return 0;
        unsigned id = m->hash[i];
        if (id == 0) break;
        const aer_markseq *e = &m->seq[id - 1];
        if (e->n == n && memcmp(e->cp, cp, n * sizeof *cp) == 0) return id;
        i = (i + 1) & (AER_MARK_HASH - 1u);
    }
    if (m->n == AER_MARK_IDS) return 0;
    if (m->n == m->cap) {
        unsigned nc = m->cap ? m->cap * 2 : 16;
        if (nc > AER_MARK_IDS) nc = AER_MARK_IDS;
        aer_markseq *ns = realloc(m->seq, nc * sizeof *ns);
        if (!ns) return 0;
        m->seq = ns;
        m->cap = nc;
    }
    aer_markseq *e = &m->seq[m->n];
    memset(e, 0, sizeof *e);
    memcpy(e->cp, cp, n * sizeof *cp);
    e->n = n;
    m->hash[i] = (uint16_t)++m->n;
    return m->n;
}

void aer_marks_free(aer_marks *m)
{
    free(m->seq);
    free(m->hash);
    memset(m, 0, sizeof *m);
}

/* Attach a zero-width code point to the character left of the cursor (the cell just printed,
 * or the lead half of a wide character). Dropped at column 0 with nothing printed, on an empty
 * cell, beyond AER_MAX_MARKS marks, or when the id table is full. */
static void attach_mark(aer_term *t, uint32_t cp)
{
    uint16_t x;
    if (t->pending_wrap) x = t->cx;
    else if (t->cx > 0) x = (uint16_t)(t->cx - 1);
    else return;
    aer_cell *row = cur_rows(t)[t->cy];
    if ((row[x].flags & AER_CELL_WIDE_SPACER) && x > 0) x--;
    aer_cell *c = &row[x];
    if (c->cp == 0) return;
    uint32_t seq[AER_MAX_MARKS];
    uint32_t n = 0;
    unsigned id = AER_CELL_MARK_ID(c);
    if (id > t->marks.n) return; /* not reachable: ids only come from mark_intern */
    if (id) {
        const aer_markseq *e = &t->marks.seq[id - 1];
        n = e->n;
        memcpy(seq, e->cp, n * sizeof *seq);
    }
    if (n == AER_MAX_MARKS) return;
    seq[n++] = cp;
    unsigned nid = mark_intern(&t->marks, seq, n);
    if (!nid) return;
    c->flags = (uint16_t)((c->flags & ((1u << AER_CELL_MARK_SHIFT) - 1u)) | (nid << AER_CELL_MARK_SHIFT));
    t->dirty[t->cy] = 1;
}

size_t aer_term_marks(const aer_term *t, const aer_cell *c, uint32_t *out, size_t cap)
{
    unsigned id = AER_CELL_MARK_ID(c);
    if (id == 0 || id > t->marks.n) return 0;
    const aer_markseq *e = &t->marks.seq[id - 1];
    for (size_t i = 0; i < e->n && i < cap; i++) out[i] = e->cp[i];
    return e->n;
}

void aer_grid_print(aer_term *t, uint32_t cp)
{
    int w = aer_wcwidth(cp);
    if (w == 0) {
        attach_mark(t, cp);
        return;
    }
    if (w < 0) return;
    if (w == 2 && t->cols < 2) return;
    if (t->pending_wrap) {
        if (t->modes & AER_MODE_AUTOWRAP) wrap_now(t);
        t->pending_wrap = false;
    }
    if (t->cx + w > t->cols) { /* wide char with one column left */
        if (!(t->modes & AER_MODE_AUTOWRAP)) return;
        aer_cell *last = cur_rows(t)[t->cy] + t->cx;
        fix_halves(t, cur_rows(t)[t->cy], t->cx, 1);
        *last = blank_cell(t);
        wrap_now(t);
    }
    if (t->modes & AER_MODE_INSERT) aer_grid_insert_cells(t, (uint16_t)w);
    aer_cell *row = cur_rows(t)[t->cy];
    fix_halves(t, row, t->cx, (uint16_t)w);
    aer_cell c = {cp, t->pen_fg, t->pen_bg, t->pen_attrs, (uint16_t)(w == 2 ? AER_CELL_WIDE : 0)};
    row[t->cx] = c;
    if (w == 2) {
        c.cp = 0;
        c.flags = AER_CELL_WIDE_SPACER;
        row[t->cx + 1] = c;
    }
    t->dirty[t->cy] = 1;
    t->cx = (uint16_t)(t->cx + w);
    if (t->cx >= t->cols) {
        t->cx = (uint16_t)(t->cols - 1);
        t->pending_wrap = true;
    }
}

uint32_t aer_dec_graphics(uint8_t c)
{
    static const uint16_t map[32] = {
        0x00a0, 0x25c6, 0x2592, 0x2409, 0x240c, 0x240d, 0x240a, 0x00b0, 0x00b1, 0x2424, 0x240b,
        0x2518, 0x2510, 0x250c, 0x2514, 0x253c, 0x23ba, 0x23bb, 0x2500, 0x23bc, 0x23bd, 0x251c,
        0x2524, 0x2534, 0x252c, 0x2502, 0x2264, 0x2265, 0x03c0, 0x2260, 0x00a3, 0x00b7,
    };
    return c >= 0x5f && c <= 0x7e ? map[c - 0x5f] : c;
}

void aer_grid_print_ascii(aer_term *t, const uint8_t *s, size_t n)
{
    if (t->g[t->gl]) { /* DEC special graphics active: translate (rare, slow path is fine) */
        for (size_t i = 0; i < n; i++) aer_grid_print(t, aer_dec_graphics(s[i]));
        return;
    }
    while (n) {
        if (t->pending_wrap || (t->modes & AER_MODE_INSERT)) {
            aer_grid_print(t, *s++);
            n--;
            continue;
        }
        aer_cell *row = cur_rows(t)[t->cy];
        size_t span = t->cols - t->cx;
        if (span > n) span = n;
        uint16_t x = t->cx;
        fix_halves(t, row, x, (uint16_t)span);
        aer_cell c = {0, t->pen_fg, t->pen_bg, t->pen_attrs, 0};
        for (size_t k = 0; k < span; k++) {
            c.cp = s[k];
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

/* ---- resize (no reflow in M1) ---- */

int aer_grid_resize(aer_term *t, uint16_t cols, uint16_t rows)
{
    if (cols == 0 || rows == 0 || cols > AER_TERM_MAX_DIM || rows > AER_TERM_MAX_DIM) return -1;
    aer_grid ng[2] = {{NULL, NULL}, {NULL, NULL}};
    uint8_t *dirty = malloc(rows);
    uint8_t *tabs = malloc(cols);
    if (!dirty || !tabs || aer_grid_alloc(&ng[0], cols, rows) || aer_grid_alloc(&ng[1], cols, rows)) {
        free(dirty);
        free(tabs);
        aer_grid_free(&ng[0]);
        aer_grid_free(&ng[1]);
        return -1;
    }
    /* Commit point: nothing below can fail. */
    uint16_t ocols = t->cols, orows = t->rows;
    uint16_t refy = t->cur == 0 ? t->cy : t->saved[0].y;
    uint16_t shift = refy >= rows ? (uint16_t)(refy - rows + 1) : 0;
    if (shift > orows) shift = orows;
    for (uint16_t y = 0; y < shift; y++) aer_sb_push(t, t->grid[0].rows[y]);
    uint16_t mc = ocols < cols ? ocols : cols;
    for (int s = 0; s < 2; s++) {
        uint16_t sh = s == 0 ? shift : 0;
        for (uint16_t y = 0; y + sh < orows && y < rows; y++) {
            aer_cell *dst = ng[s].rows[y];
            memcpy(dst, t->grid[s].rows[y + sh], (size_t)mc * sizeof *dst);
            if (cols != ocols) {
                for (uint16_t x = 0; x < mc; x++) dst[x].flags &= (uint16_t)~AER_CELL_WRAPPED;
                if (cols < ocols && (dst[mc - 1].flags & AER_CELL_WIDE)) dst[mc - 1] = (aer_cell){0, 0, 0, 0, 0};
            }
        }
        aer_grid_free(&t->grid[s]);
        t->grid[s] = ng[s];
    }
    for (size_t i = 0; i < cols; i++) tabs[i] = i < ocols ? t->tabs[i] : (i % 8 == 0);
    free(t->tabs);
    t->tabs = tabs;
    free(t->dirty);
    t->dirty = dirty;
    t->cols = cols;
    t->rows = rows;
    t->top = 0;
    t->bot = (uint16_t)(rows - 1);
    if (t->cur == 0) t->cy = t->cy >= shift ? (uint16_t)(t->cy - shift) : 0;
    else t->saved[0].y = t->saved[0].y >= shift ? (uint16_t)(t->saved[0].y - shift) : 0;
    if (t->cx >= cols) t->cx = (uint16_t)(cols - 1);
    if (t->cy >= rows) t->cy = (uint16_t)(rows - 1);
    for (int s = 0; s < 2; s++) {
        if (t->saved[s].x >= cols) t->saved[s].x = (uint16_t)(cols - 1);
        if (t->saved[s].y >= rows) t->saved[s].y = (uint16_t)(rows - 1);
    }
    t->pending_wrap = false;
    aer_grid_mark_all_dirty(t);
    return 0;
}
