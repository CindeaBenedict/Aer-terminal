/* Grid, scrolling, erase, scrollback and resize. No parsing here. */
#include <stdlib.h>
#include <string.h>

#include "internal.h"

static inline aer_cell blank_cell(const aer_term *t)
{
    aer_cell c = aer_cell_make(0, 0, 0, 0, t->pen_bg);
    return c;
}

static inline aer_cell **cur_rows(const aer_term *t) { return t->grid[t->cur].rows; }
static inline uint32_t *row_meta(const aer_term *t, uint16_t y) { return aer_row_meta(&t->grid[t->cur], y); }
/* The last cell of row y is being overwritten: it no longer wraps and is no longer padding. */
static inline void last_cell_written(aer_term *t, uint16_t y) { *row_meta(t, y) &= ~(uint32_t)AER_ROW_LAST_CELL; }

static void fill_cells(aer_cell *p, size_t n, aer_cell v)
{
    if (aer_cell_bg(&v) == 0) {
        memset(p, 0, n * sizeof *p);
        return;
    }
    for (size_t i = 0; i < n; i++) p[i] = v;
}

/* ---- allocation ---- */

/* Test hook (internal.h): when non-zero, the Nth allocation made by grid/scrollback setup and
 * resize fails (one-shot), to exercise the all-or-nothing resize path. */
unsigned aer_test_fail_alloc;

static void *rf_alloc(size_t n, bool zero)
{
    if (aer_test_fail_alloc && --aer_test_fail_alloc == 0) return NULL;
    return zero ? calloc(n, 1) : malloc(n);
}

int aer_grid_alloc(aer_grid *g, uint16_t cols, uint16_t rows)
{
    size_t n;
    g->cells = NULL;
    g->rows = NULL;
    g->meta = NULL;
    if (cols == 0 || rows == 0 || cols > AER_TERM_MAX_DIM || rows > AER_TERM_MAX_DIM) return -1;
    if (__builtin_mul_overflow((size_t)cols, (size_t)rows, &n)) return -1;
    g->cells = rf_alloc(n * sizeof(aer_cell), true); /* n <= 4096^2: cannot overflow size_t */
    /* One block: the row pointers, then the row metadata words (rows*8 + rows*4 bytes). */
    g->rows = rf_alloc((size_t)rows * (sizeof(aer_cell *) + sizeof(uint32_t)), false);
    if (!g->cells || !g->rows) {
        aer_grid_free(g);
        return -1;
    }
    g->meta = (uint32_t *)(void *)(g->rows + rows);
    g->rmul = aer_row_rmul(cols);
    memset(g->meta, 0, (size_t)rows * sizeof *g->meta);
    for (size_t y = 0; y < rows; y++) g->rows[y] = g->cells + y * cols;
    return 0;
}

void aer_grid_free(aer_grid *g)
{
    free(g->cells);
    free(g->rows); /* also holds meta */
    g->cells = NULL;
    g->rows = NULL;
    g->meta = NULL;
}

void aer_tabs_reset(aer_term *t)
{
    for (size_t i = 0; i < t->cols; i++) t->tabs[i] = (i % 8 == 0);
}

void aer_grid_mark_all_dirty(aer_term *t) { memset(t->dirty, 1, t->rows); }

/* ---- scrollback ---- */

static bool cell_blank(const aer_cell *c)
{
    return (aer_cell_cp(c) == 0 || aer_cell_cp(c) == ' ') && aer_cell_fg(c) == 0 && aer_cell_bg(c) == 0 && aer_cell_attrs(c) == 0 &&
           !(aer_cell_flags(c) & AER_CELL_EXT) && aer_cell_mark_id(c) == 0;
}

/* Length of row[0..n) without trailing blank cells. An all-zero cell is blank (aer_cell has no
 * padding: 3 x uint32), so runs of cleared cells are skipped four at a time (48 bytes, loaded with
 * memcpy: cells are only 4-byte aligned) with word ORs before the exact per-cell test. Equivalent
 * to the per-cell loop (differential test in test_core). */
size_t aer_row_trim(const aer_cell *row, size_t n)
{
    _Static_assert(sizeof(aer_cell) == 12, "aer_cell layout");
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
static int sb_setup(aer_scrollback *sb)
{
    if (sb->lines) return SB_OK;
    if (sb->budget == 0) return SB_NONE;
    size_t nmax = sb->budget / 256u;
    if (nmax == 0) nmax = 1;
    if (sb->budget < nmax * sizeof(aer_sbline)) return SB_NONE; /* budget < 16 bytes */
    size_t ccap = (sb->budget - nmax * sizeof(aer_sbline)) / sizeof(aer_cell);
    aer_sbline *lines = rf_alloc(nmax * sizeof *lines, false);
    aer_cell *cells = ccap ? rf_alloc(ccap * sizeof *cells, false) : NULL;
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
    sb->used = ccap * sizeof(aer_cell) + nmax * sizeof(aer_sbline);
    return SB_OK;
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

uint32_t aer_sb_meta(const aer_scrollback *sb, size_t idx) { return sb->lines[(sb->head + idx) % sb->nmax].meta; }

/* Append row[0..len) (already trimmed; arena must exist). O(len) copy + amortised O(1) eviction. */
static void sb_push_cells(aer_scrollback *sb, const aer_cell *row, size_t len, uint32_t meta)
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
    if (len) memcpy(sb->cells + start % sb->ccap, row, len * sizeof(aer_cell));
    size_t slot = sb->head + sb->count;
    if (slot >= sb->nmax) slot -= sb->nmax;
    sb->lines[slot] = (aer_sbline){ .start = start, .len = (uint16_t)len, .nspan = 0, .meta = meta };
    sb->count++;
    sb->tail = end;
}

/* No allocation after the first call. A soft-wrapped row is stored whole (its last cell is the
 * wrap point, whatever it holds); any other row loses its trailing blanks. */
void aer_sb_push(aer_term *t, const aer_cell *row, uint32_t meta)
{
    aer_scrollback *sb = &t->sb;
    if (sb_setup(sb) != SB_OK) return;
    sb_push_cells(sb, row, (meta & AER_ROW_WRAPPED) ? t->cols : aer_row_trim(row, t->cols), meta);
}

/* ---- erase / blank helpers ---- */

void aer_grid_erase(aer_term *t, uint16_t y, uint16_t x0, uint16_t x1)
{
    if (x1 > t->cols) x1 = t->cols;
    if (y >= t->rows || x0 >= x1) return;
    aer_cell *row = cur_rows(t)[y];
    if (x0 > 0 && (aer_cell_flags(&row[x0]) & AER_CELL_WIDE_SPACER)) x0--;
    if (x1 < t->cols && (aer_cell_flags(&row[x1 - 1]) & AER_CELL_WIDE)) x1++;
    fill_cells(row + x0, (size_t)(x1 - x0), blank_cell(t));
    if (x1 == t->cols) *row_meta(t, y) &= ~(uint32_t)AER_ROW_LAST_CELL;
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
        memset(t->grid[t->cur].meta, 0, (size_t)t->rows * sizeof(uint32_t)); /* ED 2 also forgets the OSC 133 marks */
    }
}

void aer_grid_insert_cells(aer_term *t, uint16_t n)
{
    aer_cell *row = cur_rows(t)[t->cy];
    uint16_t x = t->cx;
    if (n > t->cols - x) n = (uint16_t)(t->cols - x);
    if (n == 0) return;
    aer_cell b = blank_cell(t);
    if (x > 0 && (aer_cell_flags(&row[x]) & AER_CELL_WIDE_SPACER)) row[x - 1] = row[x] = b;
    memmove(row + x + n, row + x, (size_t)(t->cols - x - n) * sizeof *row);
    fill_cells(row + x, n, b);
    if (aer_cell_flags(&row[t->cols - 1]) & AER_CELL_WIDE) row[t->cols - 1] = b;
    last_cell_written(t, t->cy);
    t->dirty[t->cy] = 1;
}

void aer_grid_delete_cells(aer_term *t, uint16_t n)
{
    aer_cell *row = cur_rows(t)[t->cy];
    uint16_t x = t->cx;
    if (n > t->cols - x) n = (uint16_t)(t->cols - x);
    if (n == 0) return;
    aer_cell b = blank_cell(t);
    if (x > 0 && (aer_cell_flags(&row[x]) & AER_CELL_WIDE_SPACER)) row[x - 1] = row[x] = b;
    memmove(row + x, row + x + n, (size_t)(t->cols - x - n) * sizeof *row);
    fill_cells(row + t->cols - n, n, b);
    if (x + n < t->cols && (aer_cell_flags(&row[x]) & AER_CELL_WIDE_SPACER)) row[x] = b;
    last_cell_written(t, t->cy);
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
    aer_grid *g = &t->grid[t->cur];
    aer_cell **r = g->rows;
    size_t height = (size_t)bot - top + 1;
    if (n > height) n = (uint16_t)height;
    if (n == 0) return;
    /* The n rows leaving the top are the ones recycled at the bottom: one metadata lookup each. */
    bool hist = to_history && t->cur == 0 && top == 0;
    for (uint16_t i = 0; i < n; i++) {
        uint32_t *m = row_meta(t, (uint16_t)(top + i));
        if (hist) aer_sb_push(t, r[i], *m);
        *m = 0; /* a recycled row forgets its marks */
    }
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
    for (size_t i = height - n; i < height; i++) *row_meta(t, (uint16_t)(top + i)) = 0; /* recycled at the top */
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
    if (x > 0 && (aer_cell_flags(&row[x]) & AER_CELL_WIDE_SPACER)) row[x - 1] = b;
    if (x + w < t->cols && (aer_cell_flags(&row[x + w - 1]) & AER_CELL_WIDE)) {
        row[x + w] = b;
        if (x + w == t->cols - 1) last_cell_written(t, t->cy);
    }
}

static void wrap_now(aer_term *t)
{
    const aer_cell *lc = &cur_rows(t)[t->cy][t->cols - 1];
    uint32_t m = AER_ROW_WRAPPED;
    /* An empty last cell that is not half of a wide character is wrap padding (a wide character
     * did not fit), not content: reflow skips it. */
    if (aer_cell_cp(lc) == 0 && !(aer_cell_flags(lc) & (AER_CELL_WIDE | AER_CELL_WIDE_SPACER))) m |= AER_ROW_PADDED;
    *row_meta(t, t->cy) |= m;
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
    if ((aer_cell_flags(&row[x]) & AER_CELL_WIDE_SPACER) && x > 0) x--;
    aer_cell *c = &row[x];
    if (aer_cell_cp(c) == 0) return;
    uint32_t seq[AER_MAX_MARKS];
    uint32_t n = 0;
    unsigned id = aer_cell_mark_id(c);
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
    aer_cell_set_mark_id(c, nid);
    t->dirty[t->cy] = 1;
}

size_t aer_term_marks(const aer_term *t, const aer_cell *c, uint32_t *out, size_t cap)
{
    unsigned id = aer_cell_mark_id(c);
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
        last_cell_written(t, t->cy);
        wrap_now(t);
    }
    if (t->modes & AER_MODE_INSERT) aer_grid_insert_cells(t, (uint16_t)w);
    aer_cell *row = cur_rows(t)[t->cy];
    fix_halves(t, row, t->cx, (uint16_t)w);
    row[t->cx] = aer_cell_make(cp, w == 2 ? AER_CELL_WIDE : 0, t->pen_attrs, t->pen_fg, t->pen_bg);
    if (w == 2) row[t->cx + 1] = aer_cell_make(0, AER_CELL_WIDE_SPACER, t->pen_attrs, t->pen_fg, t->pen_bg);
    t->dirty[t->cy] = 1;
    if (t->cx + w >= t->cols) last_cell_written(t, t->cy);
    t->cx = (uint16_t)(t->cx + w);
    if (t->cx >= t->cols) {
        t->cx = (uint16_t)(t->cols - 1);
        t->pending_wrap = true;
    }
}

bool aer_test_no_text_fastpath;

size_t aer_grid_print_text(aer_term *t, const uint8_t *s, size_t n)
{
    if (aer_test_no_text_fastpath || t->g[t->gl] || (t->modes & AER_MODE_INSERT)) return 0;
    const uint32_t fg = t->pen_fg, bg = t->pen_bg;
    const uint16_t attrs = t->pen_attrs, cols = t->cols;
    size_t i = 0;
    while (i < n) {
        uint32_t c = s[i], cp;
        size_t len;
        if (c - 0x20u < 0x5fu) {
            size_t j = i + 1;
            while (j < n && s[j] - 0x20u < 0x5fu) j++;
            if (j - i >= 8) { aer_grid_print_ascii(t, s + i, j - i); i = j; continue; } /* bulk row writes */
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
        int w = len == 1 ? 1 : aer_wcwidth(cp);
        if (w <= 0 || t->pending_wrap || t->cx + w > cols) { aer_grid_print(t, cp); continue; }
        /* Same effect as aer_grid_print for a character that fits without wrapping. */
        aer_cell *row = cur_rows(t)[t->cy];
        uint16_t x = t->cx;
        fix_halves(t, row, x, (uint16_t)w);
        row[x] = aer_cell_make(cp, w == 2 ? AER_CELL_WIDE : 0, attrs, fg, bg);
        if (w == 2) row[x + 1] = aer_cell_make(0, AER_CELL_WIDE_SPACER, attrs, fg, bg);
        t->dirty[t->cy] = 1;
        x = (uint16_t)(x + w);
        if (x >= cols) { x = (uint16_t)(cols - 1); t->pending_wrap = true; last_cell_written(t, t->cy); }
        t->cx = x;
    }
    return i;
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
        aer_cell c = aer_cell_make(0, 0, t->pen_attrs, t->pen_fg, t->pen_bg);
        for (size_t k = 0; k < span; k++) {
            aer_cell_set_cp(&c, s[k]);
            row[x + k] = c;
        }
        t->dirty[t->cy] = 1;
        s += span;
        n -= span;
        if (x + span >= t->cols) {
            t->cx = (uint16_t)(t->cols - 1);
            t->pending_wrap = true;
            last_cell_written(t, t->cy);
        } else {
            t->cx = (uint16_t)(x + span);
        }
    }
}

/* ---- resize with reflow ----
 *
 * Primary screen. The old history (scrollback lines, then the screen rows) is one sequence of
 * "old rows" numbered 0..hist+orows-1. Consecutive rows where all but the last end in a cell with
 * AER_ROW_WRAPPED in their row metadata form a logical line. Each logical line is re-laid-out at the new width and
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
 * an empty cell (bg of the character) with AER_ROW_PADDED set in the row metadata and wraps; such
 * a cell is not content on the next reflow. Wide characters on a 1-column screen degrade to one narrow cell (never dropped).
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
    const aer_term *t;
    uint64_t hist, total;
    uint16_t ocols, ncols, nrows;
    bool emit, done;
    uint64_t s;           /* first screen row */
    aer_cell *buf;        /* scratch for the row being built */
    uint16_t col;
    uint64_t gr;
    uint32_t rmeta;       /* OSC 133 marks collected for the row being built */
    uint32_t pend;        /* marks of source rows whose first cell is not placed yet */
    uint64_t idx;         /* source cells consumed in this logical line */
    uint64_t cl_g, cl_gr; /* first old row / first new row of the cursor's logical line */
    aer_grid *ng;         /* new primary grid (emit pass) */
    aer_scrollback *ns;   /* new scrollback, may have no storage */
    rf_track tr[2];
} rf;

static const aer_cell *rf_row(const rf *c, uint64_t g, size_t *len)
{
    if (g < c->hist) {
        uint16_t l;
        const aer_cell *p = aer_sb_line(&c->t->sb, (size_t)g, &l);
        *len = l;
        return p;
    }
    *len = c->ocols;
    return c->t->grid[0].rows[g - c->hist];
}

static uint32_t rf_meta(const rf *c, uint64_t g)
{
    return g < c->hist ? aer_sb_meta(&c->t->sb, (size_t)g) : *aer_row_meta(&c->t->grid[0], (unsigned)(g - c->hist));
}

static bool rf_wrapped(const rf *c, uint64_t g)
{
    size_t n;
    (void)rf_row(c, g, &n);
    return n > 0 && (rf_meta(c, g) & AER_ROW_WRAPPED);
}

/* Merge the OSC 133 marks b (a later row) into a: flags OR; the exit status of the last D wins. */
static uint32_t sem_merge(uint32_t a, uint32_t b)
{
    a &= AER_ROW_SEM_MASK | AER_ROW_STATUS_MASK;
    b &= AER_ROW_SEM_MASK | AER_ROW_STATUS_MASK;
    const uint32_t st = AER_LINE_STATUS | AER_ROW_STATUS_MASK;
    uint32_t src = (b & AER_LINE_DONE) ? b : a;
    return ((a | b) & AER_ROW_SEM_MASK & ~(uint32_t)AER_LINE_STATUS) | (src & st);
}

/* Cells of row g that are content: without the wide-padding cell of a wrapped row. */
static const aer_cell *rf_eff(const rf *c, uint64_t g, size_t *n)
{
    const aer_cell *p = rf_row(c, g, n);
    if (*n > 0 && (rf_meta(c, g) & AER_ROW_PADDED)) (*n)--;
    return p;
}

/* Trailing blanks of the last row of a logical line. A wide lead keeps its spacer when the row has one. */
static size_t rf_trim(const aer_cell *p, size_t n)
{
    size_t full = n;
    n = aer_row_trim(p, n);
    if (n > 0 && n < full && (aer_cell_flags(&p[n - 1]) & AER_CELL_WIDE)) n++;
    return n;
}

static void rf_finish_row(rf *c, bool wrapped, bool pad)
{
    if (c->emit) {
        uint32_t m = c->rmeta;
        c->rmeta = 0;
        if (wrapped) {
            aer_cell *last = &c->buf[c->ncols - 1];
            /* keep a wrapped row's last cell non-zero unless it is padding */
            if (!pad && aer_cell_cp(last) == 0 && aer_cell_flags(last) == 0) aer_cell_set_cp(last, ' ');
            m |= AER_ROW_WRAPPED | (pad ? AER_ROW_PADDED : 0u);
        }
        if (c->gr < c->s) {
            size_t len = wrapped ? c->ncols : aer_row_trim(c->buf, c->ncols);
            sb_push_cells(c->ns, c->buf, len, m);
        } else if (c->gr - c->s < c->nrows) {
            aer_cell *dst = c->ng->rows[c->gr - c->s];
            memcpy(dst, c->buf, (size_t)c->ncols * sizeof *dst);
            if (c->gr - c->s + 1 == c->nrows) { /* last screen row: nothing follows it */
                m &= ~(uint32_t)AER_ROW_LAST_CELL;
                c->done = true;
            }
            *aer_row_meta(c->ng, (unsigned)(c->gr - c->s)) = m;
        }
        memset(c->buf, 0, (size_t)c->ncols * sizeof *c->buf);
    }
    c->gr++;
    c->col = 0;
}

/* Place one character (lead + optional spacer) consuming sc source cells. */
static void rf_place(rf *c, aer_cell lead, const aer_cell *sp, unsigned sc)
{
    unsigned w = sp ? 2u : 1u;
    if (w == 2 && c->ncols < 2) {
        aer_cell_set_flags(&lead, aer_cell_flags(&lead) & ~(unsigned)AER_CELL_WIDE);
        sp = NULL;
        w = 1;
    }
    if (c->col == c->ncols) rf_finish_row(c, true, false);
    else if (c->col + w > c->ncols) { /* wide character, one column left: pad and wrap */
        if (c->emit) c->buf[c->col] = aer_cell_make(0, 0, 0, 0, aer_cell_bg(&lead));
        c->col = c->ncols;
        rf_finish_row(c, true, true);
    }
    if (c->done) return;
    if (c->pend) { /* marks ride on the row that receives the first cell of their source row */
        c->rmeta = sem_merge(c->rmeta, c->pend);
        c->pend = 0;
    }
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
        const aer_cell *p = rf_eff(c, lr, &n);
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
    c->pend = 0;
    for (uint64_t r = g; r <= lr && !c->done; r++) {
        size_t n;
        const aer_cell *p = rf_eff(c, r, &n);
        if (r == lr) n = nl;
        if (c->emit) c->pend = sem_merge(c->pend, rf_meta(c, r));
        for (size_t i = 0; i < n && !c->done; i++) {
            aer_cell a = p[i];
            if (aer_cell_flags(&a) & AER_CELL_WIDE) {
                if (i + 1 < n && (aer_cell_flags(&p[i + 1]) & AER_CELL_WIDE_SPACER)) {
                    aer_cell sp = p[i + 1];
                    rf_place(c, a, &sp, 2);
                    i++;
                } else if (i + 1 == n) { /* spacer was trimmed from stored history: restore it */
                    aer_cell sp = aer_cell_make(0, AER_CELL_WIDE_SPACER, aer_cell_attrs(&a), aer_cell_fg(&a), aer_cell_bg(&a));
                    rf_place(c, a, &sp, 1);
                } else {
                    aer_cell_set_flags(&a, aer_cell_flags(&a) & ~(unsigned)AER_CELL_WIDE);
                    rf_place(c, a, NULL, 1);
                }
            } else {
                if (aer_cell_flags(&a) & AER_CELL_WIDE_SPACER) { /* orphan half: keep colours, drop the flag */
                    aer_cell_set_cp(&a, 0);
                    aer_cell_set_flags(&a, 0);
                }
                rf_place(c, a, NULL, 1);
            }
        }
    }
    for (uint64_t k = 0; k < ext && !c->done; k++) rf_place(c, aer_cell_make(0, 0, 0, 0, 0), NULL, 1);
    if (c->done) return g1;
    if (c->emit) { /* rows after lr were all blank: their marks stay on the line's last row */
        for (uint64_t r = lr + 1; r <= g1; r++) c->pend = sem_merge(c->pend, rf_meta(c, r));
        c->rmeta = sem_merge(c->rmeta, c->pend);
        c->pend = 0;
    }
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
static void copy_alt(aer_grid *dst, const aer_grid *src, uint16_t ocols, uint16_t orows, uint16_t cols, uint16_t rows)
{
    uint16_t mc = ocols < cols ? ocols : cols;
    for (uint16_t y = 0; y < orows && y < rows; y++) {
        aer_cell *d = dst->rows[y];
        memcpy(d, src->rows[y], (size_t)mc * sizeof *d);
        uint32_t *dm = aer_row_meta(dst, y);
        *dm = *aer_row_meta(src, y);
        if (cols != ocols) {
            *dm &= ~(uint32_t)AER_ROW_LAST_CELL;
            if (cols < ocols && (aer_cell_flags(&d[mc - 1]) & AER_CELL_WIDE)) d[mc - 1] = aer_cell_make(0, 0, 0, 0, 0);
        }
    }
}

int aer_grid_resize(aer_term *t, uint16_t cols, uint16_t rows)
{
    if (cols == 0 || rows == 0 || cols > AER_TERM_MAX_DIM || rows > AER_TERM_MAX_DIM) return -1;
    const uint16_t ocols = t->cols, orows = t->rows;
    const uint64_t hist = t->sb.count;
    const bool alt = t->cur == 1;
    /* Primary cursor: the live one, or the DECSC slot 0 saved by 1049 while the alternate screen shows. */
    uint16_t mx = alt ? t->saved[0].x : t->cx, my = alt ? t->saved[0].y : t->cy;
    const bool mpend = alt ? t->saved[0].wrap : t->pending_wrap;
    if (mx >= ocols) mx = (uint16_t)(ocols - 1);
    if (my >= orows) my = (uint16_t)(orows - 1);

    aer_grid ng[2] = { { 0 }, { 0 } };
    aer_scrollback ns = { .budget = t->sb.budget };
    aer_cell *buf = NULL;
    uint8_t *dirty = rf_alloc(rows, false);
    uint8_t *tabs = rf_alloc(cols, false);
    uint64_t s = 0;
    uint16_t ncx = 0, ncy = 0;
    bool npend = false;
    rf_track sv0 = {0};
    const uint64_t want_up = rows >= orows ? (uint64_t)my + (rows - orows) : (rows - 1u < my ? rows - 1u : my);
    const uint64_t want = want_up < (uint64_t)rows - 1 ? want_up : (uint64_t)rows - 1;
    const bool reflow = cols != ocols;
    if (!dirty || !tabs || aer_grid_alloc(&ng[0], cols, rows) || aer_grid_alloc(&ng[1], cols, rows)) goto fail;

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
            aer_cell *d = ng[0].rows[i];
            if (q < hist) {
                uint16_t l;
                const aer_cell *p = aer_sb_line(&t->sb, (size_t)q, &l);
                if (l > cols) l = cols; /* invariant: history rows are <= cols; clamp defensively */
                if (l) memcpy(d, p, (size_t)l * sizeof *d);
                if (l && l < cols && (aer_cell_flags(&d[l - 1]) & AER_CELL_WIDE)) /* trimmed spacer */
                    d[l] = aer_cell_make(0, AER_CELL_WIDE_SPACER, aer_cell_attrs(&d[l - 1]), aer_cell_fg(&d[l - 1]), aer_cell_bg(&d[l - 1]));
                *aer_row_meta(&ng[0], (unsigned)i) = aer_sb_meta(&t->sb, (size_t)q);
            } else if (q - hist < orows) {
                memcpy(d, t->grid[0].rows[q - hist], (size_t)cols * sizeof *d);
                *aer_row_meta(&ng[0], (unsigned)i) = *aer_row_meta(&t->grid[0], (unsigned)(q - hist));
            }
        }
        *aer_row_meta(&ng[0], rows - 1u) &= ~(uint32_t)AER_ROW_LAST_CELL; /* nothing follows the last row */
        ncx = mx;
        ncy = (uint16_t)(hist + my - s);
        npend = mpend;
    }
    copy_alt(&ng[1], &t->grid[1], ocols, orows, cols, rows);

    /* ---- commit point: nothing below can fail ---- */
    if (reflow) {
        if (ns.lines) {
            aer_sb_clear(&t->sb);
            t->sb = ns;
        } else {
            aer_sb_reset(&t->sb);
        }
    } else if (s > hist) {
        for (uint64_t y = 0; y < s - hist; y++) aer_sb_push(t, t->grid[0].rows[y], *aer_row_meta(&t->grid[0], (unsigned)y));
    } else if (s < hist) { /* pulled back into the screen: drop them from the end of history */
        aer_scrollback *sb = &t->sb;
        sb->count = (size_t)s;
        if (sb->count) {
            const aer_sbline *l = &sb->lines[(sb->head + sb->count - 1) % sb->nmax];
            sb->tail = l->start + l->len + l->nspan;
        } else {
            sb->head = 0;
            sb->tail = 0;
        }
    }
    for (int k = 0; k < 2; k++) {
        aer_grid_free(&t->grid[k]);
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
    aer_grid_mark_all_dirty(t);
    return 0;

fail:
    free(dirty);
    free(tabs);
    free(buf);
    aer_grid_free(&ng[0]);
    aer_grid_free(&ng[1]);
    aer_sb_clear(&ns);
    return -1;
}
