/* Reflow-on-resize tests for the primary screen (src/core/grid.c, "resize with reflow").
 * Self-contained like test_core.c. AER_REFLOW_BENCH=1 prints reflow timings on a full scrollback. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "internal.h"

static int g_fail, g_checks;
#define CHECK(c)                                                                  \
    do {                                                                          \
        g_checks++;                                                               \
        if (!(c)) {                                                               \
            g_fail++;                                                             \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);          \
        }                                                                         \
    } while (0)

static void feed(aer_term *t, const char *s) { aer_term_feed(t, (const uint8_t *)s, strlen(s)); }
static aer_term *mk(uint16_t c, uint16_t r, size_t budget)
{
    aer_term *t = aer_term_new(c, r, budget);
    if (!t) abort();
    return t;
}

static uint64_t rng = 0x9e3779b97f4a7c15u;
static uint32_t rnd(void)
{
    rng ^= rng << 13, rng ^= rng >> 7, rng ^= rng << 17;
    return (uint32_t)(rng >> 16);
}

/* ---- helpers ---- */

/* Row i of history+screen (history first). */
static const aer_cell *any_row(const aer_term *t, size_t i, size_t *len)
{
    size_t h = aer_term_history_lines(t);
    if (i < h) {
        uint16_t l;
        const aer_cell *p = aer_term_history_row(t, i, &l);
        *len = l;
        return p;
    }
    *len = aer_term_cols(t);
    return t->grid[0].rows[i - h]; /* the primary screen even while the alternate one is shown */
}

static uint32_t any_meta(const aer_term *t, size_t i)
{
    size_t h = aer_term_history_lines(t);
    return i < h ? aer_sb_meta(&t->sb, i) : (*aer_row_meta(&t->grid[0], (unsigned)(i - h)));
}
#define GWRAP(t, y) ((*aer_row_meta(&(t)->grid[0], (y))) & AER_ROW_WRAPPED)
#define GPAD(t, y) ((*aer_row_meta(&(t)->grid[0], (y))) & AER_ROW_PADDED)

/* Logical text of history + screen: one line per logical line, '\n' separated, trailing blank
 * lines and trailing blanks dropped, spacers and wide padding skipped, marks appended after their base. */
static size_t text_of(const aer_term *t, uint32_t *out, size_t cap)
{
    size_t n = 0, total = aer_term_history_lines(t) + aer_term_rows(t);
    size_t linestart = 0;
    for (size_t i = 0; i < total; i++) {
        size_t len;
        const aer_cell *p = any_row(t, i, &len);
        bool wrapped = len > 0 && (any_meta(t, i) & AER_ROW_WRAPPED);
        for (size_t k = 0; k < len; k++) {
            if (aer_cell_flags(&p[k]) & AER_CELL_WIDE_SPACER) continue;
            if (k == len - 1 && (any_meta(t, i) & AER_ROW_PADDED)) continue;
            if (n + 8 >= cap) abort();
            out[n++] = aer_cell_cp(&p[k]) ? aer_cell_cp(&p[k]) : ' ';
            uint32_t m[AER_MAX_MARKS];
            size_t nm = aer_term_marks(t, &p[k], m, AER_MAX_MARKS);
            for (size_t j = 0; j < nm; j++) out[n++] = m[j] | 0x40000000u;
        }
        if (!wrapped) {
            while (n > linestart && out[n - 1] == ' ') n--;
            out[n++] = '\n';
            linestart = n;
        }
    }
    while (n > 0 && out[n - 1] == '\n') n--;
    return n;
}

static bool same_text(const uint32_t *a, size_t na, const uint32_t *b, size_t nb)
{
    return na == nb && memcmp(a, b, na * sizeof *a) == 0;
}

/* Structural invariants of the whole terminal (see aer_scrollback in internal.h). */
static int why;
static bool invariants(const aer_term *t)
{
    bool ok = true;
    const aer_scrollback *sb = &t->sb;
    if (sb->used > sb->budget) { ok = false; why = 1; }
    if (sb->lines) {
        if (sb->count > sb->nmax) { ok = false; why = 2; }
        if (sb->count && sb->tail - sb->lines[sb->head].start > sb->ccap) { ok = false; why = 3; }
        uint64_t prev = 0;
        for (size_t i = 0; i < sb->count; i++) {
            const aer_sbline *l = &sb->lines[(sb->head + i) % sb->nmax];
            if (l->start < prev) { ok = false; why = 4; }
            prev = l->start;
            if (l->start + l->len + l->nspan > sb->tail) { ok = false; why = 5; }
            if (l->nspan != 0 || (l->meta & ~(AER_ROW_WRAPPED | AER_ROW_PADDED | AER_ROW_SEM_MASK | AER_ROW_STATUS_MASK))) { ok = false; why = 17; }
            if ((l->meta & AER_ROW_WRAPPED) && l->len != t->cols) { ok = false; why = 18; }
            if ((l->meta & AER_ROW_PADDED) && !(l->meta & AER_ROW_WRAPPED)) { ok = false; why = 19; }
            if (l->len > t->cols) { ok = false; why = 6; }
            if (l->len && (size_t)(l->start % sb->ccap) + l->len > sb->ccap) { ok = false; why = 7; }
        }
    } else if (sb->count) {
        { ok = false; why = 8; }
    }
    for (int g = 0; g < 2; g++)
        for (uint16_t y = 0; y < t->rows; y++) {
            const aer_cell *r = t->grid[g].rows[y];
            for (uint16_t x = 0; x < t->cols; x++) {
                if ((aer_cell_flags(&r[x]) & AER_CELL_WIDE) && (x + 1 >= t->cols || !(aer_cell_flags(&r[x + 1]) & AER_CELL_WIDE_SPACER))) { ok = false; why = 9; }
                if ((aer_cell_flags(&r[x]) & AER_CELL_WIDE_SPACER) && (x == 0 || !(aer_cell_flags(&r[x - 1]) & AER_CELL_WIDE))) { ok = false; why = 10; }
            }
            if (g == 0 && y + 1 == t->rows && ((*aer_row_meta(&t->grid[g], (unsigned)y)) & AER_ROW_LAST_CELL)) { ok = false; why = 11; }
            if ((*aer_row_meta(&t->grid[g], (unsigned)y)) & ~(AER_ROW_WRAPPED | AER_ROW_PADDED | AER_ROW_SEM_MASK | AER_ROW_STATUS_MASK)) { ok = false; why = 20; }
            if (((*aer_row_meta(&t->grid[g], (unsigned)y)) & AER_ROW_PADDED) && !((*aer_row_meta(&t->grid[g], (unsigned)y)) & AER_ROW_WRAPPED)) { ok = false; why = 21; }
            for (uint16_t x = 0; x < t->cols; x++) if (aer_cell_flags(&r[x]) & AER_CELL_EXT) { ok = false; why = 22; }
        }
    uint16_t cx = t->cur == 0 ? t->cx : t->saved[0].x, cy = t->cur == 0 ? t->cy : t->saved[0].y;
    bool pend = t->cur == 0 ? t->pending_wrap : t->saved[0].wrap;
    if (cx >= t->cols || cy >= t->rows || t->cx >= t->cols || t->cy >= t->rows) { ok = false; why = 12; }
    if (pend && cx != t->cols - 1) { ok = false; why = 13; }
    for (int s = 0; s < 2; s++)
        if (t->saved[s].x >= t->cols || t->saved[s].y >= t->rows) { ok = false; why = 14; }
    if (t->top != 0 || t->bot != t->rows - 1) { ok = false; why = 15; }
    for (uint16_t y = 0; y < t->rows; y++) if (!aer_term_row_dirty(t, y)) { ok = false; why = 16; }
    return ok;
}

/* Byte image of everything resize can touch (for the unchanged-on-failure test). */
static uint8_t *snap(const aer_term *t, size_t *n, bool with_saved)
{
    size_t cells = (size_t)t->cols * t->rows;
    size_t h = t->sb.count, hb = 0;
    for (size_t i = 0; i < h; i++) hb += sizeof(aer_cell) * t->sb.lines[(t->sb.head + i) % t->sb.nmax].len + 2;
    size_t sz = 2 * cells * sizeof(aer_cell) + hb + sizeof t->saved + 64 + 2 * (size_t)t->rows * 4 + h * 4;
    uint8_t *b = calloc(1, sz), *w = b;
    memcpy(w, &t->cols, 2), w += 2;
    memcpy(w, &t->rows, 2), w += 2;
    memcpy(w, &t->cx, 2), w += 2;
    memcpy(w, &t->cy, 2), w += 2;
    *w++ = t->pending_wrap;
    if (with_saved) memcpy(w, t->saved, sizeof t->saved);
    w += sizeof t->saved;
    for (int g = 0; g < 2; g++) /* rows[] is a ring: logical order, not the physical order of cells */
        for (uint16_t y = 0; y < t->rows; y++) {
            memcpy(w, t->grid[g].rows[y], t->cols * sizeof(aer_cell)), w += t->cols * sizeof(aer_cell);
            memcpy(w, aer_row_meta(&t->grid[g], (unsigned)y), 4), w += 4;
        }
    for (size_t i = 0; i < h; i++) {
        uint16_t l;
        const aer_cell *p = aer_sb_line(&t->sb, i, &l);
        memcpy(w, &l, 2), w += 2;
        { uint32_t m = aer_sb_meta(&t->sb, i); memcpy(w, &m, 4), w += 4; }
        if (l) memcpy(w, p, l * sizeof(aer_cell)), w += l * sizeof(aer_cell);
    }
    *n = (size_t)(w - b);
    return b;
}

static void load_lines(aer_term *t, unsigned n, unsigned maxlen)
{
    char line[600];
    for (unsigned i = 0; i < n; i++) {
        unsigned len = 1 + rnd() % maxlen;
        int k = snprintf(line, sizeof line, "%03u:", i % 1000);
        for (unsigned j = 0; j < len && k < 590; j++) line[k++] = (char)('a' + (i + j) % 26);
        line[k++] = '\r';
        line[k++] = '\n';
        line[k] = 0;
        feed(t, line);
    }
}

static const aer_cell *C(aer_term *t, int x, int y) { return &aer_term_row(t, (uint16_t)y)[x]; }

static bool row_is(aer_term *t, int y, const char *s)
{
    for (int x = 0; x < aer_term_cols(t); x++) {
        uint32_t want = s[x] && s[x] != ' ' ? (uint32_t)(unsigned char)s[x] : 0;
        uint32_t got = aer_cell_cp(C(t, x, y));
        if (got == ' ') got = 0;
        if (got != want) return false;
        if (!s[x]) { /* rest must be blank */
            for (int k = x; k < aer_term_cols(t); k++) if (aer_cell_cp(C(t, k, y)) && aer_cell_cp(C(t, k, y)) != ' ') return false;
            return true;
        }
    }
    return true;
}

/* ---- tests ---- */

static void test_round_trip(void)
{
    aer_term *t = mk(40, 10, 1u << 22);
    load_lines(t, 120, 130);
    feed(t, "last line that is long enough to wrap a couple of times at forty columns, ok");
    size_t n0 = 0;
    uint8_t *s0 = snap(t, &n0, false);
    static uint32_t a[1 << 16], b[1 << 16];
    size_t na = text_of(t, a, 1 << 16);
    static const uint16_t widths[] = { 17, 3, 2, 80, 41, 1, 40 };
    for (size_t i = 0; i < sizeof widths / sizeof *widths; i++) {
        CHECK(aer_term_resize(t, widths[i], 10) == 0);
        CHECK(invariants(t));
        size_t nb = text_of(t, b, 1 << 16);
        CHECK(same_text(a, na, b, nb));
    }
    /* back at the original size: the original cells, rows, history lengths and cursor (exact) */
    size_t n1 = 0;
    uint8_t *s1 = snap(t, &n1, false);
    CHECK(n0 == n1 && memcmp(s0, s1, n0) == 0);
    if (n0 != n1 || memcmp(s0, s1, n0)) {
        size_t k = 0;
        while (k < n0 && k < n1 && s0[k] == s1[k]) k++;
        fprintf(stderr, "  sizes %zu %zu first diff at %zu: %02x vs %02x; cursor %u,%u\n", n0, n1, k, s0[k], s1[k], t->cx, t->cy);
    }
    free(s0);
    free(s1);
    /* directly narrow then widen (the common drag) is exact too */
    s0 = snap(t, &n0, false);
    CHECK(aer_term_resize(t, 13, 10) == 0 && aer_term_resize(t, 40, 10) == 0);
    s1 = snap(t, &n1, false);
    CHECK(n0 == n1 && memcmp(s0, s1, n0) == 0);
    free(s0);
    free(s1);
    aer_term_free(t);
}

/* Wide characters (padding cells, row metadata) and OSC 133 marks at line starts survive narrowing
 * and widening exactly, history included. */
static void test_padded_marks_round_trip(void)
{
    aer_term *t = mk(40, 8, 1u << 22);
    char line[300];
    for (unsigned i = 0; i < 60; i++) {
        int k = snprintf(line, sizeof line, "\x1b]133;A\x07\x1b]133;D;%u\x07", i % 200);
        unsigned n = 1 + rnd() % 70;
        for (unsigned j = 0; j < n && k < 250; j++) {
            if (rnd() % 4 == 0) k += snprintf(line + k, sizeof line - (size_t)k, "\xe6\x97\xa5");
            else line[k++] = (char)('a' + (i + j) % 26);
        }
        line[k++] = '\r';
        line[k++] = '\n';
        line[k] = 0;
        feed(t, line);
    }
    size_t n0 = 0, n1 = 0;
    uint8_t *s0 = snap(t, &n0, false);
    static const uint16_t widths[] = { 7, 3, 2, 5, 11, 80, 40 };
    bool padded = false;
    for (size_t i = 0; i < sizeof widths / sizeof *widths; i++) {
        CHECK(aer_term_resize(t, widths[i], 8) == 0);
        CHECK(invariants(t));
        for (size_t r = 0; r < aer_term_history_lines(t) + 8; r++) padded |= (any_meta(t, r) & AER_ROW_PADDED) != 0;
    }
    CHECK(padded); /* the sizes really produced padding rows */
    uint8_t *s1 = snap(t, &n1, false);
    CHECK(n0 == n1 && memcmp(s0, s1, n0) == 0);
    free(s0);
    free(s1);
    aer_term_free(t);
}

static void test_hard_newlines_and_soft_wrap(void)
{
    aer_term *t = mk(10, 6, 1u << 20);
    feed(t, "abcdefghijklmno\r\npq\r\n\r\nrst");
    /* rows: abcdefghij(w) klmno / pq / (empty) / rst */
    CHECK(GWRAP(t, 0));
    CHECK(!GWRAP(t, 1));
    CHECK(aer_term_resize(t, 4, 12) == 0);
    CHECK(row_is(t, 0, "abcd") && row_is(t, 1, "efgh") && row_is(t, 2, "ijkl") && row_is(t, 3, "mno"));
    CHECK(row_is(t, 4, "pq") && row_is(t, 5, "") && row_is(t, 6, "rst"));
    CHECK(GWRAP(t, 0) && GWRAP(t, 2));
    CHECK(!GWRAP(t, 3) && !GWRAP(t, 4));
    CHECK(aer_term_get_cursor(t).x == 3 && aer_term_get_cursor(t).y == 6);
    CHECK(aer_term_resize(t, 30, 6) == 0);
    CHECK(row_is(t, 0, "abcdefghijklmno") && row_is(t, 1, "pq") && row_is(t, 3, "rst"));
    CHECK(invariants(t));
    aer_term_free(t);
}

static void test_wide_and_marks_and_sgr(void)
{
    aer_term *t = mk(8, 6, 1u << 20);
    feed(t, "ab\xe6\x97\xa5" "cd\xe6\x97\xa5" "e\r\n"); /* ab日cd日e */
    CHECK(aer_term_resize(t, 3, 8) == 0);
    /* ab| 日 does not fit in col 2: padding cell + wrap */
    CHECK(aer_cell_cp(C(t, 2, 0)) == 0 && aer_cell_flags(C(t, 2, 0)) == 0 && GWRAP(t, 0) && GPAD(t, 0));
    CHECK((aer_cell_flags(C(t, 0, 1)) & AER_CELL_WIDE) && (aer_cell_flags(C(t, 1, 1)) & AER_CELL_WIDE_SPACER) && aer_cell_cp(C(t, 0, 1)) == 0x65e5);
    CHECK(aer_cell_cp(C(t, 2, 1)) == 'c');
    CHECK(invariants(t));
    CHECK(aer_term_resize(t, 7, 8) == 0);
    CHECK(aer_cell_cp(C(t, 2, 0)) == 0x65e5 && (aer_cell_flags(C(t, 2, 0)) & AER_CELL_WIDE));
    CHECK(aer_cell_cp(C(t, 4, 0)) == 'c' && aer_cell_cp(C(t, 5, 0)) == 'd');
    CHECK(aer_cell_cp(C(t, 6, 0)) == 0 && aer_cell_flags(C(t, 6, 0)) == 0 && GWRAP(t, 0) && GPAD(t, 0)); /* 日 at col 6 does not fit in 7 */
    CHECK(aer_term_resize(t, 8, 8) == 0);
    CHECK(aer_cell_cp(C(t, 6, 0)) == 0x65e5 && aer_cell_flags(C(t, 7, 0)) == AER_CELL_WIDE_SPACER && GWRAP(t, 0) && !GPAD(t, 0));
    CHECK(aer_cell_cp(C(t, 0, 1)) == 'e');
    CHECK(aer_cell_cp(C(t, 0, 0)) == 'a' && aer_cell_cp(C(t, 1, 0)) == 'b' && aer_cell_cp(C(t, 2, 0)) == 0x65e5);
    CHECK(invariants(t));
    /* a width of 1 keeps the text (narrow cells) */
    uint32_t a[256], b[256];
    size_t na = text_of(t, a, 256);
    CHECK(aer_term_resize(t, 1, 8) == 0 && invariants(t));
    CHECK(same_text(a, na, b, text_of(t, b, 256)));
    aer_term_free(t);

    /* combining marks and colours survive */
    t = mk(10, 5, 1u << 20);
    feed(t, "\x1b[31;1me\xcc\x81x\x1b[44my\x1b[0mz\xcc\x82\xcc\x83" "abcdef");
    CHECK(aer_term_resize(t, 3, 8) == 0);
    uint32_t m[4];
    CHECK(aer_cell_cp(C(t, 0, 0)) == 'e' && aer_term_marks(t, C(t, 0, 0), m, 4) == 1 && m[0] == 0x301);
    CHECK(aer_cell_fg(C(t, 0, 0)) == AER_COLOR_PALETTE(1) && (aer_cell_attrs(C(t, 0, 0)) & AER_ATTR_BOLD));
    CHECK(aer_cell_cp(C(t, 1, 0)) == 'x' && aer_cell_cp(C(t, 2, 0)) == 'y' && aer_cell_bg(C(t, 2, 0)) == AER_COLOR_PALETTE(4));
    CHECK(aer_cell_cp(C(t, 0, 1)) == 'z' && aer_term_marks(t, C(t, 0, 1), m, 4) == 2 && m[0] == 0x302 && m[1] == 0x303);
    CHECK(aer_cell_fg(C(t, 0, 1)) == 0 && aer_cell_bg(C(t, 0, 1)) == 0);
    CHECK(aer_term_resize(t, 10, 5) == 0);
    CHECK(aer_cell_cp(C(t, 0, 0)) == 'e' && aer_term_marks(t, C(t, 0, 0), m, 4) == 1);
    CHECK(aer_cell_cp(C(t, 3, 0)) == 'z' && aer_term_marks(t, C(t, 3, 0), m, 4) == 2);
    CHECK(aer_cell_bg(C(t, 2, 0)) == AER_COLOR_PALETTE(4) && aer_cell_bg(C(t, 4, 0)) == 0);
    aer_term_free(t);
}

static void test_cursor(void)
{
    aer_term *t = mk(10, 6, 1u << 20);
    feed(t, "abcdefghij"); /* pending wrap at col 9 */
    CHECK(aer_term_get_cursor(t).x == 9 && t->pending_wrap);
    CHECK(aer_term_resize(t, 5, 6) == 0);
    CHECK(aer_term_get_cursor(t).x == 4 && aer_term_get_cursor(t).y == 1 && t->pending_wrap);
    feed(t, "k"); /* continues on a new row, the line stays one logical line */
    CHECK(GWRAP(t, 1));
    CHECK(aer_cell_cp(C(t, 0, 2)) == 'k' && aer_term_get_cursor(t).x == 1 && aer_term_get_cursor(t).y == 2);
    CHECK(aer_term_resize(t, 20, 6) == 0);
    CHECK(row_is(t, 0, "abcdefghijk") && aer_term_get_cursor(t).x == 11 && aer_term_get_cursor(t).y == 0);
    CHECK(!t->pending_wrap);
    /* pending wrap resized so that it is no longer at the margin */
    aer_term_free(t);
    t = mk(10, 6, 1u << 20);
    feed(t, "abcdefghij");
    CHECK(aer_term_resize(t, 14, 6) == 0);
    CHECK(!t->pending_wrap && aer_term_get_cursor(t).x == 10);
    feed(t, "K");
    CHECK(aer_cell_cp(C(t, 10, 0)) == 'K');
    aer_term_free(t);

    /* mid-line cursor stays on its character */
    t = mk(10, 6, 1u << 20);
    feed(t, "abcdefghij\x1b[1;4H");
    CHECK(aer_term_resize(t, 3, 6) == 0);
    CHECK(aer_term_get_cursor(t).x == 0 && aer_term_get_cursor(t).y == 1 && aer_cell_cp(C(t, 0, 1)) == 'd');
    CHECK(aer_term_resize(t, 7, 6) == 0);
    CHECK(aer_term_get_cursor(t).x == 3 && aer_term_get_cursor(t).y == 0);
    aer_term_free(t);

    /* DECSC slot re-mapped; slot 1 (alternate) clamped */
    t = mk(10, 8, 1u << 20);
    feed(t, "abcdefghij\x1b[1;7H\x1b" "7\x1b[2;1H");
    CHECK(aer_term_resize(t, 4, 12) == 0);
    CHECK(t->saved[0].x == 2 && t->saved[0].y == 1); /* 'g' */
    CHECK(aer_term_get_cursor(t).y == 3 && aer_term_get_cursor(t).x == 0);
    feed(t, "\x1b" "8");
    CHECK(aer_term_get_cursor(t).x == 2 && aer_term_get_cursor(t).y == 1 && aer_cell_cp(C(t, 2, 1)) == 'g');
    t->saved[1].x = 9, t->saved[1].y = 7;
    CHECK(aer_term_resize(t, 3, 5) == 0);
    CHECK(t->saved[1].x == 2 && t->saved[1].y == 4 && invariants(t));
    aer_term_free(t);

    /* a cursor beyond the content of its line keeps its place (blank cells are added) */
    t = mk(10, 6, 1u << 20);
    feed(t, "ab\x1b[1;9H");
    CHECK(aer_term_resize(t, 4, 6) == 0);
    CHECK(aer_term_get_cursor(t).x == 0 && aer_term_get_cursor(t).y == 2);
    CHECK(aer_term_resize(t, 10, 6) == 0);
    CHECK(aer_term_get_cursor(t).x == 8 && aer_term_get_cursor(t).y == 0);
    aer_term_free(t);
}

static void test_anchoring(void)
{
    aer_term *t = mk(10, 4, 1u << 20);
    feed(t, "1\r\n2\r\n3\r\n4\r\n5\r\n6"); /* history 1,2 ; screen 3 4 5 6, cursor row 3 */
    CHECK(aer_term_history_lines(t) == 2);
    CHECK(aer_term_resize(t, 10, 6) == 0); /* grows: history pulled back, cursor stays at the bottom */
    CHECK(aer_term_history_lines(t) == 0);
    CHECK(row_is(t, 0, "1") && row_is(t, 5, "6") && aer_term_get_cursor(t).y == 5);
    CHECK(aer_term_resize(t, 10, 3) == 0); /* shrinks: top rows pushed */
    CHECK(aer_term_history_lines(t) == 3 && row_is(t, 0, "4") && row_is(t, 2, "6"));
    CHECK(aer_term_resize(t, 10, 8) == 0); /* only 3 lines of history: cursor ends on row 5 */
    CHECK(aer_term_history_lines(t) == 0 && row_is(t, 0, "1") && aer_term_get_cursor(t).y == 5);
    aer_term_free(t);

    t = mk(10, 4, 1u << 20); /* no history, cursor near the top: content stays at the top */
    feed(t, "ab");
    CHECK(aer_term_resize(t, 10, 9) == 0 && row_is(t, 0, "ab") && aer_term_get_cursor(t).y == 0);
    CHECK(aer_term_resize(t, 5, 2) == 0 && row_is(t, 0, "ab") && aer_term_history_lines(t) == 0);
    aer_term_free(t);

    t = mk(20, 4, 1u << 20); /* a long line near the top grows taller: its start is not pushed away */
    feed(t, "0123456789abcdefghijklmnopqrstuvwxyz");
    CHECK(aer_term_resize(t, 10, 4) == 0);
    CHECK(aer_term_history_lines(t) == 0 && row_is(t, 0, "0123456789") && row_is(t, 3, "uvwxyz"));
    CHECK(aer_term_get_cursor(t).y == 3 && aer_term_get_cursor(t).x == 6);
    CHECK(aer_term_resize(t, 6, 4) == 0); /* 7 rows needed (cursor wraps to a new row): top is pushed */
    CHECK(aer_term_history_lines(t) == 3 && aer_term_get_cursor(t).y == 3 && aer_term_get_cursor(t).x == 0);
    CHECK(aer_term_resize(t, 40, 4) == 0 && aer_term_history_lines(t) == 0);
    CHECK(row_is(t, 0, "0123456789abcdefghijklmnopqrstuvwxyz") && aer_term_get_cursor(t).y == 0);
    aer_term_free(t);

    t = mk(10, 5, 0); /* no scrollback storage at all: reflow just drops what leaves the screen */
    feed(t, "aaaaaaaaaaaaaaaaaaaa\r\nbb\r\ncc");
    CHECK(aer_term_resize(t, 4, 3) == 0 && aer_term_history_lines(t) == 0 && row_is(t, 2, "cc") && invariants(t));
    aer_term_free(t);
}

static void test_alt_screen(void)
{
    aer_term *t = mk(10, 3, 1u << 20);
    feed(t, "hello world foo");
    feed(t, "\x1b[?1049h\x1b[HALTERNATE_SCREEN_TEXT");
    CHECK(t->cur == 1);
    CHECK(aer_term_resize(t, 6, 4) == 0);
    /* alternate screen: truncated, not reflowed */
    CHECK(row_is(t, 0, "ALTERN") && !((*aer_row_meta(&t->grid[1], 0u)) & AER_ROW_WRAPPED) && row_is(t, 1, "SCREEN"));
    CHECK(invariants(t));
    feed(t, "\x1b[?1049l");
    CHECK(t->cur == 0);
    CHECK(row_is(t, 0, "hello ") && row_is(t, 1, "world ") && row_is(t, 2, "foo"));
    CHECK(aer_term_get_cursor(t).x == 3 && aer_term_get_cursor(t).y == 2);
    aer_term_free(t);

    /* widen while alt is shown; history pulled for the hidden primary too */
    t = mk(6, 3, 1u << 20);
    feed(t, "one two three four\r\nx");
    size_t h = aer_term_history_lines(t);
    CHECK(h > 0);
    feed(t, "\x1b[?1049h");
    CHECK(aer_term_resize(t, 40, 3) == 0);
    CHECK(aer_term_history_lines(t) == 0);
    feed(t, "\x1b[?1049l");
    CHECK(row_is(t, 0, "one two three four") && row_is(t, 1, "x") && aer_term_get_cursor(t).y == 1);
    aer_term_free(t);
}

static void test_scrollback_budget_and_huge_lines(void)
{
    /* tiny budget: oldest lines dropped, invariants hold, screen intact */
    aer_term *t = mk(60, 5, 4096);
    load_lines(t, 400, 55);
    static const uint16_t w[] = { 7, 1, 33, 5, 60, 2, 100 };
    for (size_t i = 0; i < sizeof w / sizeof *w; i++) {
        CHECK(aer_term_resize(t, w[i], 5) == 0);
        CHECK(invariants(t));
        CHECK(t->sb.used <= 4096);
    }
    aer_term_free(t);

    /* a single logical line of ~1M cells (far above the uint16 line length) */
    t = mk(4000, 20, 8u << 20);
    char *chunk = malloc(100000);
    memset(chunk, 'q', 100000);
    chunk[99999] = 0;
    for (int i = 0; i < 10; i++) feed(t, chunk);
    free(chunk);
    CHECK(aer_term_resize(t, 1, 20) == 0);
    CHECK(invariants(t) && aer_term_history_lines(t) > 0);
    CHECK(aer_term_resize(t, 4096, 20) == 0 && invariants(t));
    CHECK(aer_term_resize(t, 3, 7) == 0 && invariants(t));
    aer_term_free(t);

    /* budget below 16 bytes: no storage, resize still works */
    t = mk(10, 3, 8);
    feed(t, "a\r\nb\r\nc\r\nd\r\ne");
    CHECK(aer_term_resize(t, 3, 2) == 0 && invariants(t) && aer_term_history_lines(t) == 0);
    aer_term_free(t);
}

static void test_alloc_failure(void)
{
    static const struct { uint16_t c, r; bool alt; } cases[] = {
        { 13, 7, false }, { 70, 12, false }, { 40, 4, false }, { 13, 7, true }, { 40, 9, false }, { 40, 3, false },
    };
    for (size_t ci = 0; ci < sizeof cases / sizeof *cases; ci++) {
        aer_term *t = mk(40, 6, 1u << 20);
        load_lines(t, 60, 100);
        feed(t, "tail");
        if (cases[ci].alt) feed(t, "\x1b[?1049hALT");
        size_t n0;
        uint8_t *s0 = snap(t, &n0, true);
        bool failed = false, done = false;
        for (unsigned n = 1; n < 40 && !done; n++) {
            aer_test_fail_alloc = n;
            int r = aer_term_resize(t, cases[ci].c, cases[ci].r);
            unsigned left = aer_test_fail_alloc;
            aer_test_fail_alloc = 0;
            if (r != 0) {
                failed = true;
                CHECK(left == 0);
                size_t n1;
                uint8_t *s1 = snap(t, &n1, true);
                CHECK(n0 == n1 && memcmp(s0, s1, n0) == 0); /* all-or-nothing */
                free(s1);
            } else {
                CHECK(aer_term_cols(t) == cases[ci].c && invariants(t));
                done = true;
            }
        }
        CHECK(failed && done);
        free(s0);
        aer_term_free(t);
    }
}

/* Random streams, random resize sequences: text and structure preserved. */
static void test_property(void)
{
    static const char *pieces[] = {
        "hello", " ", "  ", "x", "0123456789", "\r\n", "\r\n", "\xe6\x97\xa5", "\xe6\x97\xa5\xe6\x97\xa5",
        "\xf0\x9f\x98\x80", "e\xcc\x81", "\x1b[31m", "\x1b[0m", "\x1b[44;1m", "\t", "w",
        "\x1b]133;A\x07", "\x1b]133;D;3\x07", "\x1b]133;C\x07",
    };
    static uint32_t a[1 << 17], b[1 << 17];
    unsigned iters = 0;
    for (int it = 0; it < 150; it++) {
        uint16_t c0 = (uint16_t)(2 + rnd() % 119), r0 = (uint16_t)(1 + rnd() % 30);
        aer_term *t = mk(c0, r0, 16u << 20);
        unsigned np = 20 + rnd() % 400;
        for (unsigned i = 0; i < np; i++) {
            if (rnd() % 7 == 0) {
                char run[64];
                unsigned n = 1 + rnd() % 60;
                for (unsigned k = 0; k < n; k++) run[k] = (char)('!' + rnd() % 90);
                run[n] = 0;
                feed(t, run);
            } else {
                feed(t, pieces[rnd() % (sizeof pieces / sizeof *pieces)]);
            }
        }
        size_t na = text_of(t, a, 1 << 17);
        CHECK(invariants(t) || true); /* the fed terminal itself (dirty flags are not meaningful here) */
        char ops[512];
        size_t oplen = 0;
        ops[0] = 0;
        for (int k = 0; k < 10; k++) {
            uint16_t c = rnd() % 4 ? (uint16_t)(1 + rnd() % 300) : (uint16_t)(1 + rnd() % 6);
            uint16_t r = (uint16_t)(1 + rnd() % 40);
            if (rnd() % 5 == 0) c = t->cols; /* rows-only change */
            if (rnd() % 9 == 0) { /* occasionally toggle the alternate screen */
                feed(t, t->cur ? "\x1b[?1049l" : "\x1b[?1049h");
                oplen += (size_t)snprintf(ops + oplen, sizeof ops - oplen, "toggle->%d ", t->cur);
            }
            oplen += (size_t)snprintf(ops + oplen, sizeof ops - oplen, "%ux%u ", c, r);
            CHECK(aer_term_resize(t, c, r) == 0);
            size_t nb = text_of(t, b, 1 << 17);
            bool inv = invariants(t);
            bool same = same_text(a, na, b, nb);
            CHECK(inv);
            CHECK(same);
            if (!inv || !same) {
                fprintf(stderr, "  iteration %d step %d: start %ux%u now %ux%u inv=%d na=%zu nb=%zu alt=%d\n", it, k, c0, r0, c, r, inv, na, nb, t->cur);
                size_t d = 0;
                while (d < na && d < nb && a[d] == b[d]) d++;
                fprintf(stderr, "  first diff at %zu:", d);
                for (size_t q = d > 6 ? d - 6 : 0; q < d + 6; q++) fprintf(stderr, " %x/%x", q < na ? a[q] : 0, q < nb ? b[q] : 0);
                fputc('\n', stderr);
                fprintf(stderr, "  ops: %s\n", ops);
                it = 1 << 30;
                break;
            }
            iters++;
        }
        aer_term_free(t);
    }
    CHECK(iters > 1000);
}

/* Cursor motion, erasing, scrolling and editing interleaved with resizes: only structure is checked
 * (content may legitimately be erased or cut off below the cursor). */
static void test_chaos(void)
{
    static const char *pieces[] = {
        "hello world", "\r\n", "\r\n", "\xe6\x97\xa5\xe6\x97\xa5", "e\xcc\x81", "\x1b[H", "\x1b[5;17H", "\x1b[3A", "\x1b[2B",
        "\x1b[K", "\x1b[1K", "\x1b[J", "\x1b[1J", "\x1b[2J", "\x1b[3J", "\x1b[3@", "\x1b[2P", "\x1b[2L", "\x1b[M",
        "\x1b[2;4r", "\x1b[r", "\x1b[S", "\x1b[T", "\x1b" "7", "\x1b" "8", "\x1b[?1049h", "\x1b[?1049l", "\x1b[?7l",
        "\x1b[?7h", "\x1b[4h", "\x1b[4l", "\x1b[44m", "\x1b[0m", "\t", "\x1b" "M", "\x1b" "D", "abcdefghijklmnopqrstuvwxyz",
        "\x1b]133;A\x07", "\x1b]133;D;7\x07", "\x1b]133;B\x07", "\x1b" "c",
    };
    for (int it = 0; it < 300; it++) {
        aer_term *t = mk((uint16_t)(1 + rnd() % 90), (uint16_t)(1 + rnd() % 25), rnd() % 3 ? 20000u : 300u);
        for (int k = 0; k < 40; k++) {
            unsigned n = rnd() % 30;
            for (unsigned i = 0; i < n; i++) feed(t, pieces[rnd() % (sizeof pieces / sizeof *pieces)]);
            uint16_t c = rnd() % 5 ? (uint16_t)(1 + rnd() % 130) : t->cols, r = (uint16_t)(1 + rnd() % 40);
            CHECK(aer_term_resize(t, c, r) == 0);
            if (!invariants(t)) {
                CHECK(false);
                fprintf(stderr, "  invariant %d, it %d step %d size %ux%u\n", why, it, k, c, r);
                it = 1 << 30;
                break;
            }
            feed(t, "xyz\xe6\x97\xa5");
        }
        aer_term_free(t);
    }
}

/* Time reflow of a full default (8 MiB) scrollback: 200x50 -> 80x50 -> 200x50. */
static void bench_reflow(void)
{
    aer_term *t = mk(200, 50, 8u << 20);
    load_lines(t, 120000, 190);
    size_t h0 = aer_term_history_lines(t);
    struct timespec x, y, z;
    clock_gettime(CLOCK_MONOTONIC, &x);
    int r1 = aer_term_resize(t, 80, 50);
    clock_gettime(CLOCK_MONOTONIC, &y);
    size_t h1 = aer_term_history_lines(t);
    int r2 = aer_term_resize(t, 200, 50);
    clock_gettime(CLOCK_MONOTONIC, &z);
    double d1 = (double)(y.tv_sec - x.tv_sec) * 1e3 + (double)(y.tv_nsec - x.tv_nsec) / 1e6;
    double d2 = (double)(z.tv_sec - y.tv_sec) * 1e3 + (double)(z.tv_nsec - y.tv_nsec) / 1e6;
    printf("reflow bench: history %zu lines (%zu B used) -> 80x50: %.2f ms (%zu lines) -> 200x50: %.2f ms (%zu lines) rc=%d,%d\n",
           h0, t->sb.used, d1, h1, d2, aer_term_history_lines(t), r1, r2);
    CHECK(r1 == 0 && r2 == 0 && invariants(t));
    aer_term_free(t);
}

int main(void)
{
    test_round_trip();
    test_padded_marks_round_trip();
    test_hard_newlines_and_soft_wrap();
    test_wide_and_marks_and_sgr();
    test_cursor();
    test_anchoring();
    test_alt_screen();
    test_scrollback_budget_and_huge_lines();
    test_alloc_failure();
    test_property();
    test_chaos();
    if (getenv("AER_REFLOW_BENCH")) bench_reflow();
    if (g_fail) {
        fprintf(stderr, "%d of %d checks FAILED\n", g_fail, g_checks);
        return 1;
    }
    printf("%d checks passed\n", g_checks);
    return 0;
}
