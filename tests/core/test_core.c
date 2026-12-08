/* Self-contained tests for aer_core. No framework: CHECK() counts failures, main returns non-zero. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "internal.h"
#include "wcwidth_tables.h"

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
static aer_term *mk(uint16_t c, uint16_t r) { aer_term *t = aer_term_new(c, r, 1u << 20); if (!t) abort(); return t; }
static const aer_cell *at(aer_term *t, int x, int y) { return &aer_term_row(t, (uint16_t)y)[x]; }
static uint32_t cp(aer_term *t, int x, int y) { return aer_cell_cp(at(t, x, y)); }

/* Row as ASCII string (blank -> ' ', non-ASCII -> '?', spacer -> '_'). */
static const char *rowstr(aer_term *t, int y)
{
    static char buf[8][4200];
    static int k;
    char *b = buf[k++ & 7];
    uint16_t cols = aer_term_cols(t);
    for (int x = 0; x < cols; x++) {
        const aer_cell *c = at(t, x, y);
        b[x] = (aer_cell_flags(c) & AER_CELL_WIDE_SPACER) ? '_' : aer_cell_cp(c) == 0 ? ' ' : aer_cell_cp(c) < 0x7f ? (char)aer_cell_cp(c) : '?';
    }
    b[cols] = 0;
    return b;
}
#define ROW_IS(t, y, s) (strcmp(rowstr((t), (y)), (s)) == 0)

static void expect_row(aer_term *t, int y, const char *s, int line)
{
    g_checks++;
    if (strcmp(rowstr(t, y), s) != 0) {
        g_fail++;
        fprintf(stderr, "FAIL line %d: row %d = \"%s\" want \"%s\"\n", line, y, rowstr(t, y), s);
    }
}
#define ROW(t, y, s) expect_row((t), (y), (s), __LINE__)

static size_t resp(aer_term *t, char *out, size_t cap)
{
    size_t n = aer_term_take_response(t, (uint8_t *)out, cap - 1);
    out[n] = 0;
    return n;
}

/* ---- tests ---- */

static void test_wcwidth(void)
{
    CHECK(aer_wcwidth('a') == 1);
    CHECK(aer_wcwidth(0x01) == -1);
    CHECK(aer_wcwidth(0x7f) == -1);
    CHECK(aer_wcwidth(0x85) == -1);
    CHECK(aer_wcwidth(0x301) == 0);
    CHECK(aer_wcwidth(0xe9) == 1);
    CHECK(aer_wcwidth(0x4e00) == 2);
    CHECK(aer_wcwidth(0xff21) == 2);
    CHECK(aer_wcwidth(0xac00) == 2);
    CHECK(aer_wcwidth(0x1f600) == 2);
    CHECK(aer_wcwidth(0x20000) == 2);
    CHECK(aer_wcwidth(0x200b) == 0);
    CHECK(aer_wcwidth(0x3b1) == 1);
    CHECK(aer_wcwidth(0xd800) == -1);
    CHECK(aer_wcwidth(0x110000) == -1);
}

/* Reference: the previous binary-search implementation over the reviewed range tables. */
static int ref_in(const aer_wrange *r, size_t n, uint32_t cp)
{
    size_t lo = 0, hi = n;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (cp < r[mid].lo) hi = mid;
        else if (cp > r[mid].hi) lo = mid + 1;
        else return 1;
    }
    return 0;
}

static int ref_wcwidth(uint32_t cp)
{
    if (cp >= 0x20 && cp < 0x7f) return 1;
    if (cp < 0x20 || (cp >= 0x7f && cp < 0xa0)) return -1;
    if (cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff)) return -1;
    if (cp < 0x300) return 1;
    if (ref_in(aer_zero_ranges, sizeof aer_zero_ranges / sizeof aer_zero_ranges[0], cp)) return 0;
    if (ref_in(aer_wide_ranges, sizeof aer_wide_ranges / sizeof aer_wide_ranges[0], cp)) return 2;
    return 1;
}

/* Exhaustive equivalence over the whole 32-bit domain's interesting part: every scalar value,
 * every surrogate, and boundary/out-of-range values. This is a complete check for cp <= 0x10FFFF. */
static void test_wcwidth_exhaustive(void)
{
    unsigned bad = 0;
    for (uint32_t cp = 0; cp <= 0x110000u; cp++)
        if (aer_wcwidth(cp) != ref_wcwidth(cp)) bad++;
    static const uint32_t edge[] = {0x110001u, 0x1fffffu, 0x7fffffffu, 0xfffffffeu, 0xffffffffu};
    for (size_t i = 0; i < sizeof edge / sizeof edge[0]; i++)
        if (aer_wcwidth(edge[i]) != -1) bad++;
    CHECK(bad == 0);
}

/* Differential test: aer_row_trim against the plain per-cell loop on random rows whose tails mix
 * zero cells, blank spaces, EXT-flagged cells and coloured blanks. */
static bool ref_blank(const aer_cell *c)
{
    return (aer_cell_cp(c) == 0 || aer_cell_cp(c) == ' ') && aer_cell_fg(c) == 0 && aer_cell_bg(c) == 0 && aer_cell_attrs(c) == 0 &&
           !(aer_cell_flags(c) & AER_CELL_EXT);
}

static void test_row_trim(void)
{
    uint64_t x = 0x9e3779b97f4a7c15u;
    aer_cell row[67];
    unsigned bad = 0;
    for (int iter = 0; iter < 200000; iter++) {
        size_t n = (size_t)(iter % 68);
        for (size_t i = 0; i < n; i++) {
            x ^= x << 13, x ^= x >> 7, x ^= x << 17;
            memset(&row[i], 0, sizeof row[i]);
            unsigned r = (unsigned)(x % 16);
            if (r == 0) row[i] = aer_cell_make('a', 0, 0, 0, 0);
            else if (r == 1) row[i] = aer_cell_make(' ', 0, 0, 0, 0);
            else if (r == 2) row[i] = aer_cell_make(0, 0, 0, 0, 3);
            else if (r == 3) row[i] = aer_cell_make(0, AER_CELL_EXT, 0, 0, 0);
            else if (r == 4) row[i] = aer_cell_make(0, 0, 1, 0, 0);
            else if (r == 5) row[i] = aer_cell_make(0, 0, 0, 1, 0);
            else if (r == 6) row[i] = aer_cell_make(0, AER_CELL_WIDE_SPACER, 0, 0, 0);
        }
        size_t want = n;
        while (want > 0 && ref_blank(&row[want - 1])) want--;
        if (aer_row_trim(row, n) != want) bad++;
    }
    CHECK(bad == 0);
}

/* Model-based test of the scrollback arena invariants (see aer_scrollback in internal.h). */
static void test_sb_model(void)
{
    enum { MAXC = 70, HIST = 4096 };
    static uint32_t pushed_id[HIST];
    static uint16_t pushed_len[HIST];
    static uint32_t pushed_meta[HIST];
    uint64_t x = 0x243f6a8885a308d3u;
    unsigned bad = 0, iters = 0;
    static const size_t budgets[] = { 16, 40, 100, 256, 512, 1000, 1024, 4096, 6000, 65536 };
    for (size_t bi = 0; bi < sizeof budgets / sizeof budgets[0]; bi++)
        for (uint16_t cols = 1; cols <= MAXC; cols += 23) {
            aer_term *t = aer_term_new(cols, 2, budgets[bi]);
            if (!t) { bad++; continue; }
            size_t npushed = 0; /* storable pushes recorded in the model */
            aer_cell row[MAXC];
            for (uint32_t id = 1; id <= 3000; id++) {
                x ^= x << 13, x ^= x >> 7, x ^= x << 17;
                uint16_t len = (uint16_t)(x % (cols + 1u));
                if (x % 5 == 0) len = 0;
                /* a wrapped row is stored whole; other bits are carried verbatim */
                uint32_t meta = (uint32_t)(x >> 20) & (AER_ROW_WRAPPED | AER_ROW_PADDED | AER_ROW_SEM_MASK | AER_ROW_STATUS_MASK);
                if (meta & AER_ROW_WRAPPED) len = cols;
                memset(row, 0, sizeof row);
                for (uint16_t k = 0; k < len; k++) row[k] = aer_cell_make('a' + k % 26, 0, 0, id, 0);
                aer_sb_push(t, row, meta);
                const aer_scrollback *sb = &t->sb;
                bool storable = sb->lines && len <= sb->ccap;
                if (storable) {
                    pushed_id[npushed % HIST] = id;
                    pushed_len[npushed % HIST] = len;
                    pushed_meta[npushed % HIST] = meta;
                    npushed++;
                }
                iters++;
                if (sb->used > sb->budget || sb->count > sb->nmax) bad++;
                if (storable && sb->count == 0) bad++; /* newest storable line always kept */
                if (sb->count > npushed || sb->count > HIST) { bad++; continue; }
                if (sb->count && sb->tail - sb->lines[sb->head].start > sb->ccap) bad++;
                for (size_t i = 0; i < sb->count; i++) { /* exact content of the newest count lines */
                    size_t m = (npushed - sb->count + i) % HIST;
                    uint16_t l;
                    const aer_cell *c = aer_sb_line(sb, i, &l);
                    if (l != pushed_len[m] || aer_sb_meta(sb, i) != pushed_meta[m]) { bad++; continue; }
                    for (uint16_t k = 0; k < l; k++)
                        if (aer_cell_fg(&c[k]) != pushed_id[m] || aer_cell_cp(&c[k]) != (uint32_t)('a' + k % 26)) { bad++; break; }
                }
                if (id % 97 == 0) /* pairwise physical non-overlap of live lines */
                    for (size_t i = 0; i < sb->count; i++)
                        for (size_t j = i + 1; j < sb->count; j++) {
                            const aer_sbline *a = &sb->lines[(sb->head + i) % sb->nmax];
                            const aer_sbline *b = &sb->lines[(sb->head + j) % sb->nmax];
                            if (!a->len || !b->len) continue;
                            size_t pa = (size_t)(a->start % sb->ccap), pb = (size_t)(b->start % sb->ccap);
                            if (pa + a->len > sb->ccap || pb + b->len > sb->ccap) bad++;
                            if (pa < pb + b->len && pb < pa + a->len) bad++;
                        }
            }
            aer_term_free(t);
        }
    CHECK(iters > 0 && bad == 0);
}

static void test_marks(void)
{
    uint32_t mk_[4];
    aer_term *t = mk(6, 3);
    feed(t, "e\xcc\x81x"); /* e + U+0301, then x */
    const aer_cell *r = aer_term_row(t, 0);
    CHECK(aer_cell_cp(&r[0]) == 'e' && aer_term_marks(t, &r[0], mk_, 4) == 1 && mk_[0] == 0x301);
    CHECK(aer_cell_cp(&r[1]) == 'x' && aer_cell_mark_id(&r[1]) == 0);
    CHECK(aer_term_get_cursor(t).x == 2);
    /* identical sequences share one id */
    feed(t, "a\xcc\x81");
    r = aer_term_row(t, 0);
    CHECK(aer_cell_mark_id(&r[2]) == aer_cell_mark_id(&r[0]) && t->marks.n == 1);
    /* at most AER_MAX_MARKS marks per cell, in order */
    feed(t, "\r\no\xcc\x80\xcc\x81\xcc\x82\xcc\x83");
    r = aer_term_row(t, 1);
    CHECK(aer_term_marks(t, &r[0], mk_, 4) == 3 && mk_[0] == 0x300 && mk_[1] == 0x301 && mk_[2] == 0x302);
    /* overwriting a cell drops its marks */
    feed(t, "\rZ");
    r = aer_term_row(t, 1);
    CHECK(aer_cell_cp(&r[0]) == 'Z' && aer_cell_mark_id(&r[0]) == 0);
    /* mark at column 0 with nothing before it: dropped, cursor unchanged */
    feed(t, "\r\n\xcc\x81");
    r = aer_term_row(t, 2);
    CHECK(aer_cell_mark_id(&r[0]) == 0 && aer_term_get_cursor(t).x == 0);
    aer_term_free(t);

    /* wide char: mark goes to the lead cell; pending-wrap: mark goes to the last column */
    t = mk(4, 2);
    feed(t, "\xe6\x97\xa5\xcc\x81"); /* U+65E5 + U+0301 */
    r = aer_term_row(t, 0);
    CHECK((aer_cell_flags(&r[0]) & AER_CELL_WIDE) && aer_term_marks(t, &r[0], mk_, 4) == 1 && aer_cell_mark_id(&r[1]) == 0);
    feed(t, "\rabcd\xcc\x88");
    r = aer_term_row(t, 0);
    CHECK(aer_cell_cp(&r[3]) == 'd' && aer_term_marks(t, &r[3], mk_, 4) == 1 && mk_[0] == 0x308);
    aer_term_free(t);

    /* marks survive scrolling into history; a marked blank is not trimmed */
    t = aer_term_new(4, 1, 1u << 16);
    feed(t, "ab \xcc\x81\r\nz");
    CHECK(aer_term_history_lines(t) == 1);
    uint16_t len;
    const aer_cell *h = aer_term_history_row(t, 0, &len);
    CHECK(h && len == 3 && aer_cell_cp(&h[2]) == ' ' && aer_term_marks(t, &h[2], mk_, 4) == 1 && mk_[0] == 0x301);
    aer_term_free(t);

    /* id table bounded: 4095 distinct sequences, then new ones are dropped, existing still work */
    t = mk(4, 2);
    unsigned made = 0;
    for (uint32_t m1 = 0x300; m1 < 0x370 && made < AER_MARK_IDS + 50; m1++)
        for (uint32_t m2 = 0x300; m2 < 0x370 && made < AER_MARK_IDS + 50; m2++, made++) {
            char b[16];
            int n = snprintf(b, sizeof b, "\ra%c%c%c%c", 0xc0 | (int)(m1 >> 6), 0x80 | (int)(m1 & 0x3f),
                             0xc0 | (int)(m2 >> 6), 0x80 | (int)(m2 & 0x3f));
            aer_term_feed(t, (const uint8_t *)b, (size_t)n);
        }
    CHECK(t->marks.n == AER_MARK_IDS);
    r = aer_term_row(t, 0);
    CHECK(aer_term_marks(t, &r[0], mk_, 4) <= 1); /* last pair dropped: at most the first mark */
    feed(t, "\re\xcc\x81");
    r = aer_term_row(t, 0);
    CHECK(aer_term_marks(t, &r[0], mk_, 4) == 1 && mk_[0] == 0x301); /* interned early: still found */
    aer_term_free(t);
}

static void test_basic_wrap(void)
{
    aer_term *t = mk(5, 3);
    feed(t, "abcde");
    CHECK(aer_term_get_cursor(t).x == 4 && aer_term_get_cursor(t).y == 0); /* pending wrap */
    ROW(t, 0, "abcde");
    feed(t, "f");
    ROW(t, 1, "f    ");
    CHECK(aer_term_get_cursor(t).x == 1 && aer_term_get_cursor(t).y == 1);
    CHECK(aer_term_row_flags(t, 0, NULL) & AER_LINE_WRAPPED);
    /* CR after pending wrap does not wrap */
    feed(t, "\r\nabcde\rX");
    ROW(t, 2, "Xbcde");
    /* explicit LF at the pending state moves down once only */
    aer_term_free(t);
    t = mk(5, 3);
    feed(t, "abcde\nZ");
    ROW(t, 1, "    Z"); /* LF keeps column; cursor was at col 4 */
    aer_term_free(t);
}

static void test_autowrap_off(void)
{
    aer_term *t = mk(4, 2);
    feed(t, "\x1b[?7l");
    CHECK(!(aer_term_modes(t) & AER_MODE_AUTOWRAP));
    feed(t, "abcdef");
    ROW(t, 0, "abcf");
    CHECK(aer_term_get_cursor(t).y == 0);
    feed(t, "\x1b[?7h");
    CHECK(aer_term_modes(t) & AER_MODE_AUTOWRAP);
    aer_term_free(t);
}

static void test_cursor_moves(void)
{
    aer_term *t = mk(10, 5);
    feed(t, "\x1b[3;4H");
    CHECK(aer_term_get_cursor(t).x == 3 && aer_term_get_cursor(t).y == 2);
    feed(t, "\x1b[2A");
    CHECK(aer_term_get_cursor(t).y == 0);
    feed(t, "\x1b[99B");
    CHECK(aer_term_get_cursor(t).y == 4);
    feed(t, "\x1b[99C");
    CHECK(aer_term_get_cursor(t).x == 9);
    feed(t, "\x1b[2D");
    CHECK(aer_term_get_cursor(t).x == 7);
    feed(t, "\x1b[2E");
    CHECK(aer_term_get_cursor(t).x == 0 && aer_term_get_cursor(t).y == 4);
    feed(t, "\x1b[2F");
    CHECK(aer_term_get_cursor(t).y == 2);
    feed(t, "\x1b[5G");
    CHECK(aer_term_get_cursor(t).x == 4);
    feed(t, "\x1b[5d");
    CHECK(aer_term_get_cursor(t).y == 4);
    feed(t, "\x1b[2;3f");
    CHECK(aer_term_get_cursor(t).x == 2 && aer_term_get_cursor(t).y == 1);
    feed(t, "\x1b[H");
    CHECK(aer_term_get_cursor(t).x == 0 && aer_term_get_cursor(t).y == 0);
    feed(t, "\x1b[;5H"); /* empty row param */
    CHECK(aer_term_get_cursor(t).x == 4 && aer_term_get_cursor(t).y == 0);
    feed(t, "\x1b[0;0H"); /* 0 means 1 */
    CHECK(aer_term_get_cursor(t).x == 0 && aer_term_get_cursor(t).y == 0);
    /* save/restore */
    feed(t, "\x1b[3;3H\x1b[31m\x1b" "7\x1b[H\x1b[0m\x1b" "8");
    CHECK(aer_term_get_cursor(t).x == 2 && aer_term_get_cursor(t).y == 2);
    feed(t, "x");
    CHECK(aer_cell_fg(at(t, 2, 2)) == AER_COLOR_PALETTE(1));
    /* BS / HT */
    feed(t, "\x1b[H\t");
    CHECK(aer_term_get_cursor(t).x == 8);
    feed(t, "\t");
    CHECK(aer_term_get_cursor(t).x == 9);
    feed(t, "\x1b[2Z");
    CHECK(aer_term_get_cursor(t).x == 0);
    feed(t, "ab\b");
    CHECK(aer_term_get_cursor(t).x == 1);
    aer_term_free(t);
}

static void test_erase(void)
{
    aer_term *t = mk(6, 3);
    feed(t, "aaaaaa\r\nbbbbbb\r\ncccccc");
    feed(t, "\x1b[2;3H\x1b[K");
    ROW(t, 1, "bb    ");
    feed(t, "\x1b[2;3H\x1b[1K");
    ROW(t, 1, "      ");
    feed(t, "\x1b[1;2H\x1b[2X");
    ROW(t, 0, "a  aaa");
    feed(t, "\x1b[2;2H\x1b[J"); /* erase below */
    ROW(t, 2, "      ");
    feed(t, "\x1b[1J"); /* erase above incl cursor row up to cursor */
    ROW(t, 0, "      ");
    feed(t, "\x1b[2J");
    CHECK(ROW_IS(t, 1, "      "));
    /* BCE: erase uses current background */
    feed(t, "\x1b[44m\x1b[2J");
    CHECK(aer_cell_bg(at(t, 0, 0)) == AER_COLOR_PALETTE(4) && aer_cell_bg(at(t, 5, 2)) == AER_COLOR_PALETTE(4));
    aer_term_free(t);
}

static void test_insert_delete(void)
{
    aer_term *t = mk(8, 4);
    feed(t, "abcdefgh\x1b[1;3H\x1b[2@");
    ROW(t, 0, "ab  cdef");
    feed(t, "\x1b[1;3H\x1b[3P");
    ROW(t, 0, "abdef   ");
    feed(t, "\x1b[2;1Hone\r\ntwo\r\nthree");
    feed(t, "\x1b[2;1H\x1b[L");
    ROW(t, 1, "        ");
    ROW(t, 2, "one     ");
    ROW(t, 3, "two     ");
    feed(t, "\x1b[M");
    ROW(t, 1, "one     ");
    ROW(t, 3, "        ");
    /* IRM */
    feed(t, "\x1b[1;1H\x1b[4hXY");
    ROW(t, 0, "XYabdef ");
    CHECK(aer_term_modes(t) & AER_MODE_INSERT);
    feed(t, "\x1b[4l");
    aer_term_free(t);
}

static void test_scroll_region(void)
{
    aer_term *t = mk(4, 5);
    feed(t, "1\r\n2\r\n3\r\n4\r\n5");
    feed(t, "\x1b[2;4r"); /* region rows 2..4, cursor homes */
    CHECK(aer_term_get_cursor(t).x == 0 && aer_term_get_cursor(t).y == 0);
    feed(t, "\x1b[4;1H\n");
    ROW(t, 0, "1   ");
    ROW(t, 1, "3   ");
    ROW(t, 2, "4   ");
    ROW(t, 3, "    ");
    ROW(t, 4, "5   ");
    CHECK(aer_term_history_lines(t) == 0); /* region not at top: no history */
    feed(t, "\x1b[2;1H\x1bM"); /* RI at top margin scrolls down */
    ROW(t, 1, "    ");
    ROW(t, 2, "3   ");
    ROW(t, 3, "4   ");
    feed(t, "\x1b[1S");
    ROW(t, 1, "3   ");
    feed(t, "\x1b[1T");
    ROW(t, 1, "    ");
    ROW(t, 0, "1   ");
    ROW(t, 4, "5   ");
    /* invalid region ignored */
    feed(t, "\x1b[4;2r");
    feed(t, "\x1b[5;1H\n"); /* below region bottom row: last row, no scroll */
    ROW(t, 4, "5   ");
    /* origin mode */
    feed(t, "\x1b[?6h\x1b[1;1H");
    CHECK(aer_term_get_cursor(t).y == 1);
    feed(t, "\x1b[99;1H");
    CHECK(aer_term_get_cursor(t).y == 3);
    feed(t, "\x1b[6n");
    char b[64];
    resp(t, b, sizeof b);
    CHECK(strcmp(b, "\x1b[3;1R") == 0);
    feed(t, "\x1b[?6l");
    feed(t, "\x1b[r");
    CHECK(t->top == 0 && t->bot == 4);
    aer_term_free(t);
}

static void test_alt_screen(void)
{
    aer_term *t = mk(6, 3);
    feed(t, "main\r\nline2\x1b[2;3H");
    feed(t, "\x1b[?1049h");
    CHECK(aer_term_modes(t) & AER_MODE_ALT_SCREEN);
    ROW(t, 0, "      ");
    feed(t, "alt\r\n\r\n\r\n\r\nx"); /* scroll in alt: no history */
    CHECK(aer_term_history_lines(t) == 0);
    feed(t, "\x1b[?1049l");
    CHECK(!(aer_term_modes(t) & AER_MODE_ALT_SCREEN));
    ROW(t, 0, "main  ");
    ROW(t, 1, "line2 ");
    CHECK(aer_term_get_cursor(t).x == 2 && aer_term_get_cursor(t).y == 1);
    feed(t, "\x1b[?47h");
    CHECK(aer_term_modes(t) & AER_MODE_ALT_SCREEN);
    feed(t, "\x1b[?47l");
    ROW(t, 0, "main  ");
    feed(t, "\x1b[?1047h\x1b[?1047l");
    ROW(t, 0, "main  ");
    aer_term_free(t);
}

static void test_sgr(void)
{
    aer_term *t = mk(40, 3);
    feed(t, "\x1b[1;3;4;5;7;8;9;2mA");
    CHECK(aer_cell_attrs(at(t, 0, 0)) == (AER_ATTR_BOLD | AER_ATTR_ITALIC | AER_ATTR_UNDERLINE | AER_ATTR_BLINK |
                                 AER_ATTR_INVERSE | AER_ATTR_HIDDEN | AER_ATTR_STRIKE | AER_ATTR_DIM));
    feed(t, "\x1b[22;23;24;25;27;28;29mB");
    CHECK(aer_cell_attrs(at(t, 1, 0)) == 0);
    feed(t, "\x1b[31;42mC");
    CHECK(aer_cell_fg(at(t, 2, 0)) == AER_COLOR_PALETTE(1) && aer_cell_bg(at(t, 2, 0)) == AER_COLOR_PALETTE(2));
    feed(t, "\x1b[91;102mD");
    CHECK(aer_cell_fg(at(t, 3, 0)) == AER_COLOR_PALETTE(9) && aer_cell_bg(at(t, 3, 0)) == AER_COLOR_PALETTE(10));
    feed(t, "\x1b[39;49mE");
    CHECK(aer_cell_fg(at(t, 4, 0)) == 0 && aer_cell_bg(at(t, 4, 0)) == 0);
    feed(t, "\x1b[38;5;200;48;5;17mF");
    CHECK(aer_cell_fg(at(t, 5, 0)) == AER_COLOR_PALETTE(200) && aer_cell_bg(at(t, 5, 0)) == AER_COLOR_PALETTE(17));
    feed(t, "\x1b[38;2;1;2;3;48;2;250;251;252mG");
    CHECK(aer_cell_fg(at(t, 6, 0)) == AER_COLOR_RGB(1, 2, 3) && aer_cell_bg(at(t, 6, 0)) == AER_COLOR_RGB(250, 251, 252));
    feed(t, "\x1b[38:5:99mH\x1b[48:5:100mI");
    CHECK(aer_cell_fg(at(t, 7, 0)) == AER_COLOR_PALETTE(99) && aer_cell_bg(at(t, 8, 0)) == AER_COLOR_PALETTE(100));
    feed(t, "\x1b[38:2:10:20:30mJ");
    CHECK(aer_cell_fg(at(t, 9, 0)) == AER_COLOR_RGB(10, 20, 30));
    feed(t, "\x1b[38:2::40:50:60mK"); /* with empty colour-space id */
    CHECK(aer_cell_fg(at(t, 10, 0)) == AER_COLOR_RGB(40, 50, 60));
    feed(t, "\x1b[48:2:0:7:8:9;1mL");
    CHECK(aer_cell_bg(at(t, 11, 0)) == AER_COLOR_RGB(7, 8, 9) && (aer_cell_attrs(at(t, 11, 0)) & AER_ATTR_BOLD));
    feed(t, "\x1b[mM");
    CHECK(aer_cell_fg(at(t, 12, 0)) == 0 && aer_cell_bg(at(t, 12, 0)) == 0 && aer_cell_attrs(at(t, 12, 0)) == 0);
    /* out-of-range colours ignored; sequence still consumed */
    feed(t, "\x1b[38;5;300mN\x1b[38;2;1;2;999mO");
    CHECK(aer_cell_fg(at(t, 13, 0)) == 0 && aer_cell_fg(at(t, 14, 0)) == 0);
    /* underline sub-parameter */
    feed(t, "\x1b[4:3mP\x1b[4:0mQ");
    CHECK((aer_cell_attrs(at(t, 15, 0)) & AER_ATTR_UNDERLINE) && !(aer_cell_attrs(at(t, 16, 0)) & AER_ATTR_UNDERLINE));
    /* truncated extended colour does not crash and swallows the rest */
    feed(t, "\x1b[0;38;2;1mR");
    CHECK(cp(t, 17, 0) == 'R');
    aer_term_free(t);
}

static void test_utf8(void)
{
    aer_term *t = mk(30, 3);
    feed(t, "\xc3\xa9\xe2\x82\xac\xf0\x9f\x98\x80");
    CHECK(cp(t, 0, 0) == 0xe9 && cp(t, 1, 0) == 0x20ac && cp(t, 2, 0) == 0x1f600);
    CHECK(aer_cell_flags(at(t, 2, 0)) & AER_CELL_WIDE);
    CHECK(aer_cell_flags(at(t, 3, 0)) & AER_CELL_WIDE_SPACER);
    aer_term_free(t);

    struct { const char *in; size_t len; unsigned nfffd; } bad[] = {
        {"\x80", 1, 1}, {"\xbf", 1, 1}, {"\xc0\x80", 2, 2}, {"\xc1\xbf", 2, 2},
        {"\xe0\x80\x80", 3, 3}, {"\xe0\x9f\xbf", 3, 3}, {"\xed\xa0\x80", 3, 3},
        {"\xf0\x80\x80\x80", 4, 4}, {"\xf4\x90\x80\x80", 4, 4}, {"\xf5", 1, 1}, {"\xff", 1, 1},
        {"\xe2\x82", 2, 1}, {"\xe2\x82" "A", 3, 1}, {"\xf0\x9f\x98" "A", 4, 1},
        {"\xe2" "A", 2, 1}, {"\xc3\xc3\xa9", 3, 1},
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        t = mk(30, 3);
        aer_term_feed(t, (const uint8_t *)bad[i].in, bad[i].len);
        feed(t, "\x1b[c"); /* flush: truncated sequence at EOF is resolved by following ESC */
        unsigned n = 0;
        for (int x = 0; x < 30; x++) n += cp(t, x, 0) == 0xfffd;
        CHECK(n == bad[i].nfffd);
        aer_term_free(t);
    }
    /* ESC mid-sequence aborts decoder, then parses normally */
    t = mk(10, 2);
    feed(t, "\xe2\x82\x1b[2CZ");
    CHECK(cp(t, 0, 0) == 0xfffd && cp(t, 3, 0) == 'Z');
    aer_term_free(t);
    /* C1 bytes are text errors, not controls */
    t = mk(10, 2);
    feed(t, "\x9b" "1;2H" "\x9d" "0;x\x07");
    CHECK(cp(t, 0, 0) == 0xfffd && aer_term_get_cursor(t).y == 0);
    aer_term_free(t);
    /* U+0085 encoded is a C1 scalar: not printed */
    t = mk(10, 2);
    feed(t, "\xc2\x85" "a");
    CHECK(cp(t, 0, 0) == 'a');
    aer_term_free(t);
}

static void test_wide(void)
{
    aer_term *t = mk(6, 3);
    feed(t, "\xe6\x97\xa5\xe6\x9c\xac" "ab"); /* 日本ab */
    ROW(t, 0, "?_?_ab");
    feed(t, "\x1b[1;1Hx"); /* overwrite lead */
    ROW(t, 0, "x ?_ab");
    feed(t, "\x1b[1;4Hy"); /* overwrite spacer */
    ROW(t, 0, "x  yab");
    feed(t, "\x1b[2J\x1b[1;1H\xe6\x97\xa5\xe6\x97\xa5\xe6\x97\xa5");
    ROW(t, 0, "?_?_?_");
    feed(t, "\x1b[1;2H\xe6\x97\xa5"); /* straddle: kills halves of neighbours */
    ROW(t, 0, " ?_ ?_");
    /* wide at last column wraps */
    feed(t, "\x1b[2J\x1b[1;6H\xe6\x97\xa5");
    ROW(t, 1, "?_    ");
    CHECK(aer_term_row_flags(t, 0, NULL) & AER_LINE_WRAPPED);
    /* erase part of wide */
    feed(t, "\x1b[2J\x1b[1;1H\xe6\x97\xa5\x1b[1;2H\x1b[K");
    ROW(t, 0, "      ");
    /* ECH on lead */
    feed(t, "\x1b[1;1H\xe6\x97\xa5\x1b[1;1H\x1b[X");
    ROW(t, 0, "      ");
    /* DCH between halves */
    feed(t, "\x1b[1;1Hab\xe6\x97\xa5\x1b[1;4H\x1b[P");
    CHECK(!(aer_cell_flags(at(t, 3, 0)) & AER_CELL_WIDE_SPACER));
    /* ICH pushing lead to the edge */
    feed(t, "\x1b[2J\x1b[1;5H\xe6\x97\xa5\x1b[1;1H\x1b[@");
    CHECK(!(aer_cell_flags(at(t, 5, 0)) & AER_CELL_WIDE));
    /* cols == 1 cannot hold wide */
    aer_term_free(t);
    t = mk(1, 2);
    feed(t, "\xe6\x97\xa5" "a");
    CHECK(cp(t, 0, 0) == 'a');
    aer_term_free(t);
    /* combining mark dropped (documented M1 gap); width-0 does not move cursor */
    t = mk(5, 2);
    feed(t, "e\xcc\x81x");
    ROW(t, 0, "ex   ");
    aer_term_free(t);
}

static void test_scrollback(void)
{
    aer_term *t = aer_term_new(5, 2, 1u << 20);
    feed(t, "a\r\nb\r\nc\r\nd");
    CHECK(aer_term_history_lines(t) == 2);
    uint16_t len = 99;
    const aer_cell *h = aer_term_history_row(t, 0, &len);
    CHECK(h && len == 1 && aer_cell_cp(&h[0]) == 'a');
    h = aer_term_history_row(t, 1, &len);
    CHECK(h && len == 1 && aer_cell_cp(&h[0]) == 'b');
    CHECK(aer_term_history_row(t, 2, &len) == NULL && len == 0);
    feed(t, "\r\n\r\n\r\n"); /* blank lines: len 0 */
    h = aer_term_history_row(t, aer_term_history_lines(t) - 1, &len);
    CHECK(h && len == 0);
    feed(t, "\x1b[3J");
    CHECK(aer_term_history_lines(t) == 0);
    aer_term_free(t);

    /* budget eviction: each full 4-col line costs 64 bytes; ring slots cost 16 each */
    t = aer_term_new(4, 2, 1024);
    for (int i = 0; i < 200; i++) {
        char b[16];
        snprintf(b, sizeof b, "%03d\r\n", i);
        feed(t, b);
    }
    size_t n = aer_term_history_lines(t);
    CHECK(n > 0 && n < 100);
    CHECK(t->sb.used <= t->sb.budget);
    uint16_t l;
    const aer_cell *last = aer_term_history_row(t, n - 1, &l);
    CHECK(last && aer_cell_cp(&last[0]) == '1' && aer_cell_cp(&last[1]) == '9' && aer_cell_cp(&last[2]) == '8'); /* newest retained */
    const aer_cell *first = aer_term_history_row(t, 0, &l);
    CHECK(first && (aer_cell_cp(&first[0]) != '0' || aer_cell_cp(&first[1]) != '0' || aer_cell_cp(&first[2]) != '0')); /* oldest evicted */
    aer_term_free(t);

    /* no scrollback */
    t = aer_term_new(4, 2, 0);
    feed(t, "1\r\n2\r\n3\r\n4");
    CHECK(aer_term_history_lines(t) == 0);
    aer_term_free(t);
    /* tiny budget never exceeded */
    t = aer_term_new(4, 2, 40);
    feed(t, "1\r\n2\r\n3\r\n4\r\nabcd\r\nabcd\r\n");
    CHECK(t->sb.used <= 40);
    aer_term_free(t);
    /* long line larger than budget dropped, no crash */
    t = aer_term_new(200, 2, 512);
    for (int i = 0; i < 20; i++) feed(t, "xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx\r\n");
    CHECK(t->sb.used <= 512);
    aer_term_free(t);
}

/* aer_cell is 12 bytes; every field round-trips without bleeding into its neighbours. */
static void test_cell_layout(void)
{
    CHECK(sizeof(aer_cell) == 12);
    CHECK(sizeof(aer_sbline) == 16);
    /* bit 23 is EXT (it was WRAPPED); it is never set by the engine so far */
    CHECK(AER_CELL_EXT == 4u && aer_cell_make(0, AER_CELL_EXT, 0, 0, 0).w_[0] == (1u << 23));
    CHECK(aer_cell_flags(&(aer_cell){ { 1u << 23, 0, 0 } }) == AER_CELL_EXT);
    aer_cell z;
    memset(&z, 0, sizeof z);
    CHECK(aer_cell_cp(&z) == 0 && aer_cell_flags(&z) == 0 && aer_cell_attrs(&z) == 0 && aer_cell_fg(&z) == 0 &&
          aer_cell_bg(&z) == 0 && aer_cell_mark_id(&z) == 0);
    aer_cell m0 = aer_cell_make(0, 0, 0, AER_COLOR_DEFAULT, AER_COLOR_DEFAULT);
    CHECK(memcmp(&m0, &z, sizeof z) == 0); /* the default blank cell is all-zero bytes */
    const uint32_t cols[] = { AER_COLOR_DEFAULT, AER_COLOR_PALETTE(0), AER_COLOR_PALETTE(1), AER_COLOR_PALETTE(255),
                              AER_COLOR_RGB(0, 0, 0), AER_COLOR_RGB(255, 255, 255), AER_COLOR_RGB(1, 2, 3) };
    const unsigned ncol = sizeof cols / sizeof cols[0];
    const unsigned ids[] = { 0, 1, 63, 64, 4095 };
    const uint32_t cps[] = { 0, 'a', 0x65e5, 0x10ffff };
    unsigned bad = 0;
    for (unsigned ic = 0; ic < ncol; ic++)
        for (unsigned ib = 0; ib < ncol; ib++)
            for (unsigned ii = 0; ii < sizeof ids / sizeof ids[0]; ii++)
                for (unsigned fl = 0; fl < 8; fl++)
                    for (unsigned at = 0; at < 256; at++) {
                        uint32_t cp = cps[(ic + ib + ii + fl + at) % 4];
                        aer_cell c = aer_cell_make(cp, fl, at, cols[ic], cols[ib]);
                        aer_cell_set_mark_id(&c, ids[ii]);
                        if (aer_cell_cp(&c) != cp || aer_cell_flags(&c) != fl || aer_cell_attrs(&c) != at ||
                            aer_cell_fg(&c) != cols[ic] || aer_cell_bg(&c) != cols[ib] || aer_cell_mark_id(&c) != ids[ii])
                            bad++;
                        /* mutators touch only their own field */
                        aer_cell d = c;
                        aer_cell_set_flags(&d, (fl + 3) & 7u);
                        if (aer_cell_flags(&d) != ((fl + 3) & 7u) || aer_cell_cp(&d) != cp || aer_cell_attrs(&d) != at ||
                            aer_cell_fg(&d) != cols[ic] || aer_cell_bg(&d) != cols[ib] || aer_cell_mark_id(&d) != ids[ii])
                            bad++;
                        d = c;
                        aer_cell_set_cp(&d, 'q');
                        if (aer_cell_cp(&d) != 'q' || aer_cell_flags(&d) != fl || aer_cell_attrs(&d) != at ||
                            aer_cell_fg(&d) != cols[ic] || aer_cell_bg(&d) != cols[ib] || aer_cell_mark_id(&d) != ids[ii])
                            bad++;
                        d = c;
                        aer_cell_set_mark_id(&d, 4095u - ids[ii]);
                        if (aer_cell_mark_id(&d) != 4095u - ids[ii] || aer_cell_cp(&d) != cp || aer_cell_flags(&d) != fl ||
                            aer_cell_attrs(&d) != at || aer_cell_fg(&d) != cols[ic] || aer_cell_bg(&d) != cols[ib])
                            bad++;
                    }
    CHECK(bad == 0);
    /* every mark id 0..4095 round-trips */
    bad = 0;
    for (unsigned id = 0; id <= AER_MARK_IDS; id++) {
        aer_cell c = aer_cell_make(0x10ffff, 7, 255, AER_COLOR_RGB(255, 255, 255), AER_COLOR_RGB(255, 255, 255));
        aer_cell_set_mark_id(&c, id);
        if (aer_cell_mark_id(&c) != id || aer_cell_fg(&c) != AER_COLOR_RGB(255, 255, 255) ||
            aer_cell_bg(&c) != AER_COLOR_RGB(255, 255, 255) || aer_cell_attrs(&c) != 255 || aer_cell_flags(&c) != 7)
            bad++;
    }
    CHECK(bad == 0);
}

/* Scrollback arena capacity follows the 12-byte cell: lines kept for a fixed budget go up 4/3. */
static void test_sb_retention(void)
{
    const size_t budget = 1u << 20;
    const uint16_t cols = 2000;
    aer_term *t = aer_term_new(cols, 2, budget);
    CHECK(t != NULL);
    if (!t) return;
    static char line[2001 + 3];
    memset(line, 'x', cols);
    memcpy(line + cols, "\r\n", 3);
    for (int i = 0; i < 400; i++) aer_term_feed(t, (const uint8_t *)line, sizeof line - 1);
    size_t nmax = budget / 256u;
    size_t ccap = (budget - nmax * sizeof(aer_sbline)) / sizeof(aer_cell); /* the budget formula */
    CHECK(t->sb.nmax == nmax && t->sb.ccap == ccap);
    CHECK(t->sb.used == ccap * 12u + nmax * sizeof(aer_sbline) && t->sb.used <= budget);
    size_t kept = aer_term_history_lines(t), max12 = ccap / cols;
    size_t ccap16 = (budget - nmax * sizeof(aer_sbline)) / 16u, max16 = ccap16 / cols; /* the old 16-byte cell */
    CHECK(kept <= max12 && kept + 1 >= max12);
    CHECK(kept * 3 >= max16 * 4 - 3 && max12 * 3 >= max16 * 4 - 3);
    printf("sb retention: %zu lines (16-byte cells: <= %zu)\n", kept, max16);
    aer_term_free(t);
}

static void test_responses(void)
{
    aer_term *t = mk(10, 5);
    char b[600];
    feed(t, "\x1b[c");
    resp(t, b, sizeof b);
    CHECK(strcmp(b, "\x1b[?62;22c") == 0);
    feed(t, "\x1b[>c");
    resp(t, b, sizeof b);
    CHECK(strcmp(b, "\x1b[>0;0;0c") == 0);
    feed(t, "\x1b[5n");
    resp(t, b, sizeof b);
    CHECK(strcmp(b, "\x1b[0n") == 0);
    feed(t, "\x1b[3;4H\x1b[6n");
    resp(t, b, sizeof b);
    CHECK(strcmp(b, "\x1b[3;4R") == 0);
    feed(t, "\x1b[?25$p\x1b[?1$p\x1b[?2004$p\x1b[?9999$p\x1b[4$p");
    resp(t, b, sizeof b);
    CHECK(strcmp(b, "\x1b[?25;1$y\x1b[?1;2$y\x1b[?2004;2$y\x1b[?9999;0$y\x1b[4;2$y") == 0);
    feed(t, "\x1b[?2004h\x1b[?2004$p");
    resp(t, b, sizeof b);
    CHECK(strcmp(b, "\x1b[?2004;1$y") == 0);
    /* partial drain keeps remainder */
    feed(t, "\x1b[5n\x1b[5n");
    uint8_t two[2];
    CHECK(aer_term_take_response(t, two, 2) == 2);
    CHECK(resp(t, b, sizeof b) == 6);
    /* bound: flood of queries cannot grow the queue; entries are all-or-nothing */
    for (int i = 0; i < 1000; i++) feed(t, "\x1b[5n");
    size_t total = 0, n;
    while ((n = resp(t, b, sizeof b)) > 0) total += n;
    CHECK(total <= AER_RESP_MAX && total % 4 == 0 && total > 0);
    /* untrusted output cannot cause title/clipboard query echo */
    feed(t, "\x1b[21t\x1b[20t\x1b]52;c;?\x07");
    CHECK(resp(t, b, sizeof b) == 0);
    aer_term_free(t);
}

static void test_osc_title(void)
{
    aer_term *t = mk(10, 3);
    bool ch;
    CHECK(strcmp(aer_term_title(t, &ch), "") == 0 && !ch);
    feed(t, "\x1b]0;hello\x07");
    CHECK(strcmp(aer_term_title(t, &ch), "hello") == 0 && ch);
    aer_term_title(t, &ch);
    CHECK(!ch);
    feed(t, "\x1b]2;two\x1b\\ok");
    CHECK(strcmp(aer_term_title(t, &ch), "two") == 0 && ch);
    CHECK(ROW_IS(t, 0, "ok        "));
    feed(t, "\x1b]2;two\x07"); /* same title: no change */
    aer_term_title(t, &ch);
    CHECK(!ch);
    /* control and spoofing characters removed, invalid UTF-8 replaced */
    feed(t, "\x1b]0;a\x01" "b\x7f" "c\xc2\x85" "d\xe2\x80\xae" "e\xff" "f\x1b\\");
    CHECK(strcmp(aer_term_title(t, &ch), "abcde\xef\xbf\xbd" "f") == 0);
    /* icon-only OSC 1 ignored */
    feed(t, "\x1b]1;icon\x07");
    CHECK(strcmp(aer_term_title(t, &ch), "abcde\xef\xbf\xbd" "f") == 0);
    /* title capped at 256 bytes on a char boundary */
    {
        char big[1200] = "\x1b]0;";
        size_t n = 4;
        for (int i = 0; i < 300; i++) { big[n++] = (char)0xe2; big[n++] = (char)0x82; big[n++] = (char)0xac; }
        big[n++] = 7;
        aer_term_feed(t, (const uint8_t *)big, n);
        const char *ti = aer_term_title(t, &ch);
        CHECK(strlen(ti) == 255 && ch);
    }
    /* overflow >4 KiB: ignored, title unchanged, parser resyncs */
    {
        size_t n = 4 + 5000 + 1;
        uint8_t *big = malloc(n + 8);
        memcpy(big, "\x1b]0;", 4);
        memset(big + 4, 'A', 5000);
        big[4 + 5000] = 7;
        const char *before = strdup(aer_term_title(t, &ch));
        aer_term_feed(t, big, n);
        CHECK(strcmp(aer_term_title(t, &ch), before) == 0 && !ch);
        feed(t, "Z");
        CHECK(cp(t, 2, 0) == 'Z');
        free(big);
        free((void *)before);
    }
    /* CAN aborts OSC */
    feed(t, "\x1b]0;nope\x18Q");
    CHECK(strcmp(aer_term_title(t, &ch), "") != 0 && cp(t, 3, 0) == 'Q');
    aer_term_free(t);
}

static void test_modes_and_style(void)
{
    aer_term *t = mk(10, 3);
    CHECK(aer_term_modes(t) & AER_MODE_AUTOWRAP);
    CHECK(aer_term_get_cursor(t).visible);
    feed(t, "\x1b[?25l");
    CHECK(!aer_term_get_cursor(t).visible);
    feed(t, "\x1b[?25h");
    CHECK(aer_term_get_cursor(t).visible);
    feed(t, "\x1b[?1h");
    CHECK(aer_term_modes(t) & AER_MODE_CURSOR_KEYS_APP);
    feed(t, "\x1b[?1l");
    CHECK(!(aer_term_modes(t) & AER_MODE_CURSOR_KEYS_APP));
    feed(t, "\x1b[?2004h");
    CHECK(aer_term_modes(t) & AER_MODE_BRACKETED_PASTE);
    feed(t, "\x1b[?2004l");
    CHECK(!(aer_term_modes(t) & AER_MODE_BRACKETED_PASTE));
    feed(t, "\x1b=");
    CHECK(aer_term_modes(t) & AER_MODE_KEYPAD_APP);
    feed(t, "\x1b>");
    CHECK(!(aer_term_modes(t) & AER_MODE_KEYPAD_APP));
    feed(t, "\x1b[20h\nab");
    CHECK(aer_term_get_cursor(t).x == 2 && aer_term_get_cursor(t).y == 1); /* LNM: LF did CR */
    feed(t, "\x1b[20l");
    static const struct { int arg; int style; bool blink; } sty[] = {
        {0, 0, true}, {1, 0, true}, {2, 0, false}, {3, 1, true}, {4, 1, false}, {5, 2, true}, {6, 2, false}};
    for (size_t i = 0; i < sizeof sty / sizeof sty[0]; i++) {
        char b[16];
        snprintf(b, sizeof b, "\x1b[%d q", sty[i].arg);
        feed(t, b);
        aer_cursor c = aer_term_get_cursor(t);
        CHECK(c.style == sty[i].style && c.blink == sty[i].blink);
    }
    feed(t, "\x1b[9 q");
    CHECK(aer_term_get_cursor(t).style == 2);
    /* RIS */
    feed(t, "\x1b[?25l\x1b[31mxyz\x1b" "c");
    CHECK(aer_term_get_cursor(t).visible && aer_term_get_cursor(t).x == 0);
    CHECK(ROW_IS(t, 0, "          "));
    feed(t, "a");
    CHECK(aer_cell_fg(at(t, 0, 0)) == 0);
    aer_term_free(t);
}

static void test_dirty_bell(void)
{
    aer_term *t = mk(5, 4);
    aer_term_clear_damage(t);
    for (int y = 0; y < 4; y++) CHECK(!aer_term_row_dirty(t, (uint16_t)y));
    feed(t, "\x1b[3;1Hx");
    CHECK(aer_term_row_dirty(t, 2) && !aer_term_row_dirty(t, 0) && !aer_term_row_dirty(t, 3));
    CHECK(!aer_term_row_dirty(t, 99));
    aer_term_clear_damage(t);
    feed(t, "\x1b[2;1H\x1b[L");
    CHECK(aer_term_row_dirty(t, 1) && aer_term_row_dirty(t, 3) && !aer_term_row_dirty(t, 0));
    aer_term_clear_damage(t);
    CHECK(aer_term_take_bell(t) == 0);
    feed(t, "\x07\x07x\x07");
    CHECK(aer_term_take_bell(t) == 3 && aer_term_take_bell(t) == 0);
    /* BEL inside OSC terminates, not counted */
    feed(t, "\x1b]0;t\x07");
    CHECK(aer_term_take_bell(t) == 0);
    aer_term_free(t);
}

static void test_resize(void)
{
    aer_term *t = aer_term_new(6, 4, 1u << 16);
    feed(t, "r0\r\nr1\r\nr2\r\nr3");
    CHECK(aer_term_resize(t, 4, 2) == 0);
    CHECK(aer_term_cols(t) == 4 && aer_term_rows(t) == 2);
    ROW(t, 0, "r2  ");
    ROW(t, 1, "r3  ");
    CHECK(aer_term_history_lines(t) == 2); /* top rows moved to history */
    CHECK(aer_term_get_cursor(t).y == 1 && aer_term_get_cursor(t).x == 2);
    CHECK(aer_term_resize(t, 8, 5) == 0); /* growing pulls history back (reflow, A3) */
    ROW(t, 0, "r0      ");
    ROW(t, 1, "r1      ");
    ROW(t, 2, "r2      ");
    ROW(t, 3, "r3      ");
    ROW(t, 4, "        ");
    CHECK(aer_term_history_lines(t) == 0 && aer_term_get_cursor(t).y == 3);
    CHECK(aer_term_row_dirty(t, 4));
    CHECK(aer_term_resize(t, 0, 5) == -1);
    CHECK(aer_term_resize(t, 5, 0) == -1);
    CHECK(aer_term_resize(t, AER_TERM_MAX_DIM + 1, 5) == -1);
    CHECK(aer_term_cols(t) == 8 && aer_term_rows(t) == 5);
    ROW(t, 0, "r0      ");
    /* scroll region reset, cursor clamped, tabs extended */
    feed(t, "\x1b[2;3r\x1b[5;8H");
    CHECK(aer_term_resize(t, 3, 3) == 0);
    CHECK(t->top == 0 && t->bot == 2);
    CHECK(aer_term_get_cursor(t).x < 3 && aer_term_get_cursor(t).y < 3);
    CHECK(aer_term_resize(t, 20, 3) == 0);
    feed(t, "\r\t\t");
    CHECK(aer_term_get_cursor(t).x == 16);
    /* wide char cut by shrinking */
    aer_term_free(t);
    t = mk(4, 2);
    feed(t, "ab\xe6\x97\xa5");
    CHECK(aer_term_resize(t, 3, 2) == 0);
    CHECK(!(aer_cell_flags(at(t, 2, 0)) & AER_CELL_WIDE));
    /* resize while in alt screen */
    feed(t, "\x1b[?1049h");
    CHECK(aer_term_resize(t, 5, 3) == 0);
    feed(t, "\x1b[?1049l");
    CHECK(aer_term_get_cursor(t).y < 3);
    /* shrink while pending wrap */
    feed(t, "\x1b[2J\x1b[Habcde");
    CHECK(aer_term_resize(t, 2, 2) == 0);
    feed(t, "z");
    aer_term_free(t);
    /* invalid construction */
    CHECK(aer_term_new(0, 1, 0) == NULL);
    CHECK(aer_term_new(1, 0, 0) == NULL);
    CHECK(aer_term_new(AER_TERM_MAX_DIM + 1, 1, 0) == NULL);
    t = aer_term_new(AER_TERM_MAX_DIM, AER_TERM_MAX_DIM, 0); /* 256 MiB x2: may fail on small hosts */
    aer_term_free(t);
    t = aer_term_new(1, 1, 100);
    feed(t, "abc\r\n\r\n\x1b[2J");
    aer_term_free(t);
}

static void test_robustness(void)
{
    aer_term *t = mk(20, 3);
    /* >32 params: ignored, parser resyncs */
    feed(t, "\x1b[1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1mA");
    CHECK(cp(t, 0, 0) == 'A' && aer_cell_attrs(at(t, 0, 0)) == 0);
    CHECK(t->unsup.count > 0);
    /* CAN/SUB cancel */
    feed(t, "\x1b[3\x18" "B\x1b[3\x1a" "C");
    CHECK(cp(t, 1, 0) == 'B' && cp(t, 2, 0) == 'C');
    /* ESC inside CSI restarts */
    feed(t, "\x1b[3\x1b[1mD");
    CHECK(cp(t, 3, 0) == 'D' && (aer_cell_attrs(at(t, 3, 0)) & AER_ATTR_BOLD));
    /* C0 executes inside CSI without aborting */
    feed(t, "\x1b[1\r;3Hx");
    CHECK(aer_term_get_cursor(t).x >= 1);
    /* private marker mid-sequence -> ignored */
    uint64_t c0 = t->unsup.count;
    feed(t, "\x1b[1?hE");
    CHECK(cp(t, 4, 0) != 0 || aer_term_get_cursor(t).x > 0);
    (void)c0;
    /* DCS / APC / SOS / PM consumed and ignored until ST */
    feed(t, "\x1b[2J\x1b[H\x1bPq#0;2;0;0;0~~~\x1b\\a");
    CHECK(cp(t, 0, 0) == 'a');
    feed(t, "\x1b_Gsomething\x1b\\b\x1bXjunk\x1b\\c\x1b^junk\x1b\\d");
    CHECK(ROW_IS(t, 0, "abcd                "));
    /* too many intermediates / unknown ESC recorded, no state change */
    uint64_t before = t->unsup.count;
    feed(t, "\x1b(0\x1b#8\x1b[?9999h\x1b[?1005h\x1b[=5;7u\x1b[42p");
    CHECK(t->unsup.count >= before + 5);
    CHECK(ROW_IS(t, 0, "abcd                "));
    /* unsupported sequences never respond */
    char b[64];
    CHECK(resp(t, b, sizeof b) == 0);
    /* huge numeric parameters clamp */
    feed(t, "\x1b[99999999999999999999;99999999999999999999H");
    CHECK(aer_term_get_cursor(t).x == 19 && aer_term_get_cursor(t).y == 2);
    feed(t, "\x1b[99999999999@\x1b[99999999999P\x1b[99999999999L\x1b[99999999999M\x1b[99999999999S"
            "\x1b[99999999999T\x1b[99999999999X");
    /* lone ST and stray bytes */
    feed(t, "\x1b\\\x1b\\\x7f\x00 z");
    /* tab stops */
    feed(t, "\x1b[2J\x1b[H\x1b[3g\x1b[1;5H\x1bH\r\tX");
    CHECK(cp(t, 4, 0) == 'X');
    aer_term_free(t);
}

/* ---- split equivalence ---- */

static size_t snapshot(aer_term *t, uint8_t *out, size_t cap)
{
    size_t n = 0;
#define PUT(p, len)                                  \
    do {                                             \
        if (n + (len) > cap) abort();                \
        memcpy(out + n, (p), (len));                 \
        n += (len);                                  \
    } while (0)
    uint16_t cols = aer_term_cols(t), rows = aer_term_rows(t);
    PUT(&cols, 2);
    PUT(&rows, 2);
    for (uint16_t y = 0; y < rows; y++) PUT(aer_term_row(t, y), (size_t)cols * sizeof(aer_cell));
    aer_cursor c = aer_term_get_cursor(t);
    PUT(&c, sizeof c);
    uint32_t m = aer_term_modes(t);
    PUT(&m, 4);
    size_t hl = aer_term_history_lines(t);
    PUT(&hl, sizeof hl);
    for (size_t i = 0; i < hl; i++) {
        uint16_t len;
        const aer_cell *r = aer_term_history_row(t, i, &len);
        PUT(&len, 2);
        PUT(r, (size_t)len * sizeof(aer_cell));
    }
    uint8_t rb[AER_RESP_MAX];
    size_t rn = aer_term_take_response(t, rb, sizeof rb);
    PUT(&rn, sizeof rn);
    PUT(rb, rn);
    bool ch;
    const char *title = aer_term_title(t, &ch);
    PUT(title, strlen(title) + 1);
    PUT(&ch, 1);
    unsigned bell = aer_term_take_bell(t);
    PUT(&bell, sizeof bell);
    PUT(&t->unsup.count, sizeof t->unsup.count);
    for (uint16_t y = 0; y < rows; y++) { uint8_t d = aer_term_row_dirty(t, y); PUT(&d, 1); }
    return n;
#undef PUT
}

static uint32_t rng_state = 12345;
static uint32_t rnd(void)
{
    rng_state = rng_state * 1664525u + 1013904223u;
    return rng_state >> 8;
}

static void check_split(const uint8_t *in, size_t len, uint16_t cols, uint16_t rows, int mode)
{
    static uint8_t a[1 << 20], b[1 << 20];
    aer_term *t1 = aer_term_new(cols, rows, 4096), *t2 = aer_term_new(cols, rows, 4096);
    aer_term_feed(t1, in, len);
    size_t i = 0;
    while (i < len) {
        size_t n = mode == 0 ? 1 : 1 + rnd() % 7;
        if (n > len - i) n = len - i;
        aer_term_feed(t2, in + i, n);
        i += n;
    }
    size_t na = snapshot(t1, a, sizeof a), nb = snapshot(t2, b, sizeof b);
    CHECK(na == nb && memcmp(a, b, na) == 0);
    aer_term_free(t1);
    aer_term_free(t2);
}

static void test_split_equivalence(void)
{
    static const char *corpus[] = {
        "hello\r\nworld\x1b[1;31mred\x1b[0m\x1b[2;3Hxy\xe6\x97\xa5\xf0\x9f\x98\x80\xc3\xa9",
        "\x1b[38;2;1;2;3mA\x1b[38:2::4:5:6mB\x1b[48:5:9mC\x1b[mD\x1b]0;title\x07\x1b]2;t2\x1b\\E",
        "\x1b[?1049hALT\x1b[2;3r\n\n\n\x1b[?1049l\x1b[c\x1b[6n\x1b[?25$p\x1b[>c\x1b[5n",
        "\xe2\x82\xff\x80\xc0\xf0\x9f\x98\xed\xa0\x80\x1b[2\x18x\x1bPjunk\x1b\\y\x1b_apc\x1b\\z",
        "line1\nline2\nline3\nline4\nline5\nline6\nline7\n\x1b[3J\x1b[2Sab\x1b[3T\x1b[L\x1b[M\x1b[@\x1b[P\x1b[X",
        "\x07\x08\x09\x0b\x0c\x1b" "7\x1b[H\x1b" "8\x1bM\x1b" "D\x1b" "E\x1b" "c\x1b=\x1b>\x1b[4h\x1b[20h",
    };
    for (size_t i = 0; i < sizeof corpus / sizeof corpus[0]; i++) {
        check_split((const uint8_t *)corpus[i], strlen(corpus[i]), 7, 4, 0);
        check_split((const uint8_t *)corpus[i], strlen(corpus[i]), 20, 6, 0);
        for (int k = 0; k < 20; k++) check_split((const uint8_t *)corpus[i], strlen(corpus[i]), 9, 5, 1);
    }
    /* random byte streams biased towards control bytes */
    static const uint8_t pool[] = {0x1b, '[', ']', ';', ':', '?', '0', '1', '3', '8', 'm', 'H', 'J', 'K', 'r', 'h', 'l',
                                   'P', 0x07, 0x18, '\\', 0xe2, 0x82, 0xac, 0xf0, 0x9f, 0x80, 0xc3, 'a', 'b', ' ', '\n',
                                   '\r', '\t', 'c', 'n', '$', 'p', '>', 'q', 'S', 'T', '@', 'L', 'M', 'X'};
    for (int round = 0; round < 300; round++) {
        uint8_t buf[600];
        size_t n = 1 + rnd() % sizeof buf;
        for (size_t i = 0; i < n; i++) buf[i] = rnd() % 4 == 0 ? (uint8_t)rnd() : pool[rnd() % sizeof pool];
        check_split(buf, n, (uint16_t)(1 + rnd() % 12), (uint16_t)(1 + rnd() % 6), round & 1);
    }
}

static void test_split_exact_utf8_and_osc(void)
{
    /* every split point of a valid multi-byte + escape stream gives the same grid */
    static const char s[] = "\xf0\x9f\x98\x80\x1b[38;2;9;8;7m\xe6\x97\xa5\x1b]0;\xc3\xa9t\x07z";
    for (size_t k = 1; k < sizeof s - 1; k++) {
        aer_term *t = mk(10, 2);
        aer_term_feed(t, (const uint8_t *)s, k);
        aer_term_feed(t, (const uint8_t *)s + k, sizeof s - 1 - k);
        CHECK(cp(t, 0, 0) == 0x1f600 && cp(t, 2, 0) == 0x65e5 && cp(t, 4, 0) == 'z');
        CHECK(aer_cell_fg(at(t, 2, 0)) == AER_COLOR_RGB(9, 8, 7));
        bool ch;
        CHECK(strcmp(aer_term_title(t, &ch), "\xc3\xa9t") == 0);
        aer_term_free(t);
    }
}

static void test_dec_graphics(void)
{
    aer_term *t = mk(10, 3);
    feed(t, "\x1b(0lqk\x1b(Bq");          /* G0 = DEC graphics, then back to ASCII */
    CHECK(cp(t, 0, 0) == 0x250c && cp(t, 1, 0) == 0x2500 && cp(t, 2, 0) == 0x2510);
    CHECK(cp(t, 3, 0) == 'q');
    feed(t, "\r\n\x1b)0a\x0ex\x0fx");     /* G1 = graphics via SO/SI */
    CHECK(cp(t, 0, 1) == 'a' && cp(t, 1, 1) == 0x2502 && cp(t, 2, 1) == 'x');
    feed(t, "\x1b(0\x1b" "7\x1b(B\x1b" "8j");  /* DECSC/DECRC keep the charset */
    CHECK(cp(t, 3, 1) == 0x2518);
    feed(t, "\x1b" "cj");                   /* RIS resets to ASCII */
    CHECK(cp(t, 0, 0) == 'j');
    aer_term_free(t);
}

#include "hostile.inc"

/* A3: mouse/focus/sync/alt-scroll modes: exclusivity, DECRQM, defaults, RIS. */
static void test_mouse_modes(void)
{
    aer_term *t = mk(20, 5);
    char b[256];
    uint32_t m = aer_term_modes(t);
    CHECK((m & AER_MODE_MOUSE_TRACKING) == 0 && (m & AER_MODE_ALT_SCROLL));
    feed(t, "\x1b[?1000h\x1b[?1003h");
    m = aer_term_modes(t);
    CHECK((m & AER_MODE_MOUSE_TRACKING) == AER_MODE_MOUSE_MOTION); /* one tracking mode at a time */
    feed(t, "\x1b[?1000l"); /* resetting a mode that is not active changes nothing */
    CHECK((aer_term_modes(t) & AER_MODE_MOUSE_TRACKING) == AER_MODE_MOUSE_MOTION);
    feed(t, "\x1b[?1003l");
    CHECK((aer_term_modes(t) & AER_MODE_MOUSE_TRACKING) == 0);
    feed(t, "\x1b[?1006h\x1b[?1016h");
    m = aer_term_modes(t);
    CHECK((m & AER_MODE_MOUSE_SGR_PIXELS) && !(m & AER_MODE_MOUSE_SGR));
    feed(t, "\x1b[?1002h\x1b[?1004h\x1b[?2026h\x1b[?1007l");
    feed(t, "\x1b[?1002$p\x1b[?1000$p\x1b[?1016$p\x1b[?1006$p\x1b[?1004$p\x1b[?2026$p\x1b[?1007$p\x1b[?9$p");
    resp(t, b, sizeof b);
    CHECK(strcmp(b, "\x1b[?1002;1$y\x1b[?1000;2$y\x1b[?1016;1$y\x1b[?1006;2$y\x1b[?1004;1$y\x1b[?2026;1$y\x1b[?1007;2$y\x1b[?9;2$y") == 0);
    feed(t, "\x1b" "c"); /* RIS */
    m = aer_term_modes(t);
    CHECK((m & (AER_MODE_MOUSE_TRACKING | AER_MODE_MOUSE_SGR_PIXELS | AER_MODE_FOCUS_EVENTS | AER_MODE_SYNC_OUTPUT)) == 0);
    CHECK(m & AER_MODE_ALT_SCROLL);
    aer_term_free(t);
}

/* A3: OSC 52 clipboard write: decode, refusals, heap growth beyond AER_OSC_MAX, cap, splits. */
/* Differential: aer_grid_print_text (ground-state UTF-8/ASCII fast path) must leave exactly the
 * state the byte-at-a-time decoder leaves, for any input and any chunking. */
static bool same_term(const aer_term *a, const aer_term *b)
{
    aer_cursor ca = aer_term_get_cursor(a), cb = aer_term_get_cursor(b);
    if (memcmp(&ca, &cb, sizeof ca) || a->pending_wrap != b->pending_wrap) return false;
    for (uint16_t y = 0; y < a->rows; y++)
        if (memcmp(aer_term_row((aer_term *)a, y), aer_term_row((aer_term *)b, y), a->cols * sizeof(aer_cell))) return false;
    for (uint16_t y = 0; y < a->rows; y++)
        if (aer_term_row_flags(a, y, NULL) != aer_term_row_flags(b, y, NULL)) return false;
    size_t h = aer_term_history_lines(a);
    if (h != aer_term_history_lines(b)) return false;
    for (size_t i = 0; i < h; i++) {
        if (aer_term_history_flags(a, i, NULL) != aer_term_history_flags(b, i, NULL)) return false;
        uint16_t la, lb;
        const aer_cell *ra = aer_term_history_row(a, i, &la), *rb = aer_term_history_row(b, i, &lb);
        if (la != lb || (la && memcmp(ra, rb, la * sizeof *ra))) return false;
    }
    return true;
}

static void test_text_fastpath_differential(void)
{
    static const char *const pieces[] = {
        "hello world, plain ascii run ", "a", " ", "\xc3\xa9", "\xce\xa9\xce\xbc", "\xe4\xb8\xad\xe6\x96\x87", /* CJK wide */
        "\xf0\x9f\x98\x80", "e\xcc\x81", "\xcc\x88", "\xe2\x80\x8b", /* combining, ZWSP */ "\xc0\xaf", "\xe0\x80\x80",
        "\xed\xa0\x80", "\xf4\x90\x80\x80", "\xf5", "\x80", "\xe4\xb8", "\xf0\x9f", /* invalid / truncated */
        "\r", "\n", "\b", "\t", "\x1b[4h", "\x1b[4l", "\x1b(0", "\x1b(B", "\x0e", "\x0f", "\x1b[?7l", "\x1b[?7h",
        "\x1b[1;31m", "\x1b[0m", "\x1b[5G", "\x1b[3D", "\x1b[2;30H", "\x1b[K", "\x1b[2@", "\x1b[P", "\x7f",
        "\xef\xbf\xbd", "\xe3\x80\x80\xe3\x80\x80", "lqqk", "\xea\xb0\x80\xea\xb0\x81"};
    uint32_t seed = 12345;
    for (int round = 0; round < 300; round++) {
        aer_term *a = mk(31, 6), *b = mk(31, 6);
        char buf[4096];
        size_t n = 0;
        while (n < sizeof buf - 64) {
            seed = seed * 1103515245u + 12345u;
            const char *pc = pieces[(seed >> 16) % (sizeof pieces / sizeof pieces[0])];
            size_t l = strlen(pc);
            memcpy(buf + n, pc, l);
            n += l;
        }
        size_t off = 0;
        while (off < n) { /* identical random chunking for both */
            seed = seed * 1103515245u + 12345u;
            size_t k = 1 + (seed >> 16) % 97;
            if (k > n - off) k = n - off;
            aer_test_no_text_fastpath = false;
            aer_term_feed(a, (const uint8_t *)buf + off, k);
            aer_test_no_text_fastpath = true;
            aer_term_feed(b, (const uint8_t *)buf + off, k);
            aer_test_no_text_fastpath = false;
            off += k;
        }
        CHECK(same_term(a, b));
        aer_term_free(a);
        aer_term_free(b);
    }
}

#define AER_TEST_OSC7_BIG 2000
static void test_osc7(void)
{
    aer_term *t = mk(20, 5);
    const char *host;
    CHECK(aer_term_cwd(t, &host)[0] == 0 && host[0] == 0); /* nothing reported */
    feed(t, "\x1b]7;file://box/home/u/My%20Dir\x07");
    CHECK(!strcmp(aer_term_cwd(t, &host), "/home/u/My Dir") && !strcmp(host, "box"));
    feed(t, "\x1b]7;file:///tmp/%C3%A9\x1b\\"); /* empty host, UTF-8 escapes */
    CHECK(!strcmp(aer_term_cwd(t, &host), "/tmp/\xc3\xa9") && host[0] == 0);
    /* Rejected, value kept: other scheme, no path, bad escape, NUL, control char, short escape. */
    feed(t, "\x1b]7;http://x/a\x07\x1b]7;file://box\x07\x1b]7;file:///a%zz\x07\x1b]7;file:///a%00b\x07"
            "\x1b]7;file:///a%0ab\x07\x1b]7;file:///a%4\x07\x1b]7;file://b x/a\x07"); /* DEL is dropped by the parser */
    CHECK(!strcmp(aer_term_cwd(t, &host), "/tmp/\xc3\xa9") && host[0] == 0);
    char big[AER_TEST_OSC7_BIG];
    int k = snprintf(big, sizeof big, "\x1b]7;file:///");
    while (k < (int)sizeof big - 2) big[k++] = 'a'; /* path longer than the 1024-byte limit */
    big[k++] = '\x07';
    big[k] = 0;
    feed(t, big);
    CHECK(!strcmp(aer_term_cwd(t, NULL), "/tmp/\xc3\xa9"));
    char b[16];
    CHECK(resp(t, b, sizeof b) == 0);
    aer_term_free(t);
}

static void test_osc52(void)
{
    aer_term *t = mk(20, 5);
    size_t n;
    uint8_t *c;
    feed(t, "\x1b]52;c;aGVsbG8=\x07");
    c = aer_term_take_clipboard(t, &n);
    CHECK(c && n == 5 && memcmp(c, "hello", 5) == 0);
    free(c);
    CHECK(aer_term_take_clipboard(t, &n) == NULL && n == 0); /* taken once */
    feed(t, "\x1b]52;;aGk\x1b\\"); /* empty Pc = default selection; unpadded */
    c = aer_term_take_clipboard(t, &n);
    CHECK(c && n == 2 && memcmp(c, "hi", 2) == 0);
    free(c);
    char b[64];
    feed(t, "\x1b]52;c;?\x07\x1b]52;p;aGk=\x07\x1b]52;c;a$b=\x07\x1b]52;c;\x07\x1b]52;c;aG=k\x07");
    CHECK(aer_term_take_clipboard(t, &n) == NULL); /* read, primary-only, bad, empty, data after pad */
    CHECK(resp(t, b, sizeof b) == 0);                /* a read request is never answered */
    /* 600 KiB payload: beyond the inline buffer, fed in odd-sized pieces. */
    size_t raw = 600u << 10, enc = (raw + 2) / 3 * 4;
    uint8_t *src = malloc(raw);
    char *seq = malloc(enc + 16);
    for (size_t i = 0; i < raw; i++) src[i] = (uint8_t)(i * 7 + 3);
    static const char al[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t k = (size_t)snprintf(seq, enc + 16, "\x1b]52;c;");
    for (size_t i = 0; i < raw; i += 3) {
        uint32_t v = (uint32_t)src[i] << 16 | (i + 1 < raw ? (uint32_t)src[i + 1] << 8 : 0) | (i + 2 < raw ? src[i + 2] : 0);
        seq[k++] = al[v >> 18 & 63]; seq[k++] = al[v >> 12 & 63];
        seq[k++] = i + 1 < raw ? al[v >> 6 & 63] : '=';
        seq[k++] = i + 2 < raw ? al[v & 63] : '=';
    }
    seq[k++] = '\x07';
    for (size_t off = 0; off < k;) {
        size_t step = 1 + (off * 31) % 9001;
        if (step > k - off) step = k - off;
        aer_term_feed(t, (const uint8_t *)seq + off, step);
        off += step;
    }
    c = aer_term_take_clipboard(t, &n);
    CHECK(c && n == raw && memcmp(c, src, raw) == 0);
    free(c);
    CHECK(t->p.osc_ext == NULL); /* heap buffer released at the terminator */
    /* Over the cap: dropped, parser recovers. Other long OSCs never use the heap. */
    feed(t, "\x1b]52;c;");
    char *junk = malloc(1u << 20);
    memset(junk, 'A', 1u << 20);
    for (int i = 0; i < 5; i++) aer_term_feed(t, (const uint8_t *)junk, 1u << 20);
    feed(t, "\x07");
    CHECK(aer_term_take_clipboard(t, &n) == NULL && t->p.osc_ext == NULL);
    feed(t, "\x1b]2;");
    aer_term_feed(t, (const uint8_t *)junk, 8192);
    CHECK(t->p.osc_ext == NULL);
    feed(t, "\x18" "\x1b[2J\x1b[Hok");
    CHECK(cp(t, 0, 0) == 'o');
    /* Cancelled mid-payload (CAN) frees the heap buffer too; a pending clip is freed by term_free. */
    feed(t, "\x1b]52;c;");
    aer_term_feed(t, (const uint8_t *)junk, 8192);
    CHECK(t->p.osc_ext != NULL);
    feed(t, "\x18");
    CHECK(t->p.osc_ext == NULL);
    feed(t, "\x1b]52;c;aGk=\x07\x1b]52;c;");
    aer_term_feed(t, (const uint8_t *)junk, 8192); /* freed by aer_term_free mid-sequence */
    free(junk);
    free(seq);
    free(src);
    aer_term_free(t);
}

/* terminfo support: DECSTR soft reset, att610 blink (?12), DECCOLM/DECSCLM reset no-ops. */
static void test_soft_reset(void)
{
    aer_term *t = mk(20, 5);
    char b[128];
    feed(t, "AB\x1b[4h\x1b[?6h\x1b[?1h\x1b[?7l\x1b[?25l\x1b[1;31m\x1b[2;4r\x1b(0\x1b[?2004h\x1b[?1002h");
    feed(t, "\x1b[!p");
    uint32_t m = aer_term_modes(t);
    CHECK(!(m & (AER_MODE_INSERT | AER_MODE_ORIGIN | AER_MODE_CURSOR_KEYS_APP)));
    CHECK((m & AER_MODE_AUTOWRAP) && (m & AER_MODE_CURSOR_VISIBLE));
    CHECK((m & AER_MODE_BRACKETED_PASTE) && (m & AER_MODE_MOUSE_DRAG)); /* kept */
    CHECK(t->top == 0 && t->bot == 4 && t->pen_attrs == 0 && t->pen_fg == 0 && t->g[0] == 0);
    CHECK(cp(t, 0, 0) == 'A' && cp(t, 1, 0) == 'B'); /* screen kept */
    feed(t, "\x1b[?12h\x1b[?12$p\x1b[?12l\x1b[?12$p\x1b[?3$p\x1b[?4$p");
    resp(t, b, sizeof b);
    CHECK(strcmp(b, "\x1b[?12;1$y\x1b[?12;2$y\x1b[?3;4$y\x1b[?4;4$y") == 0);
    uint64_t before = t->unsup.count;
    feed(t, "\x1b[?3;4l");
    CHECK(t->unsup.count == before);
    feed(t, "\x1b[?3h");
    CHECK(t->unsup.count == before + 1);
    aer_term_free(t);
}


static void test_kitty_keyboard(void)
{
    aer_term *t = mk(20, 4);
    char r[64];
    CHECK(aer_term_kitty_flags(t) == 0);
    feed(t, "\x1b[?u");
    CHECK(resp(t, r, sizeof r) == strlen("\x1b[?0u") && strcmp(r, "\x1b[?0u") == 0);
    feed(t, "\x1b[>1u");                 /* push 1 */
    CHECK(aer_term_kitty_flags(t) == 1);
    feed(t, "\x1b[>31u\x1b[?u");         /* push all */
    CHECK(resp(t, r, sizeof r) == strlen("\x1b[?31u") && strcmp(r, "\x1b[?31u") == 0);
    feed(t, "\x1b[>255u");               /* unknown bits dropped */
    CHECK(aer_term_kitty_flags(t) == 31);
    feed(t, "\x1b[<u");
    CHECK(aer_term_kitty_flags(t) == 31);
    feed(t, "\x1b[<2u");
    CHECK(aer_term_kitty_flags(t) == 0);
    feed(t, "\x1b[<5u");                 /* pop past empty: flags 0, no crash */
    CHECK(aer_term_kitty_flags(t) == 0);
    feed(t, "\x1b[=5u");                 /* set */
    CHECK(aer_term_kitty_flags(t) == 5);
    feed(t, "\x1b[=2;2u");               /* or */
    CHECK(aer_term_kitty_flags(t) == 7);
    feed(t, "\x1b[=1;3u");               /* and-not */
    CHECK(aer_term_kitty_flags(t) == 6);
    feed(t, "\x1b[=1;9u");               /* bad mode: unchanged */
    CHECK(aer_term_kitty_flags(t) == 6);
    /* Per-screen stacks: the alternate screen starts from its own state. */
    feed(t, "\x1b[?1049h");
    CHECK(aer_term_kitty_flags(t) == 0);
    feed(t, "\x1b[>3u");
    CHECK(aer_term_kitty_flags(t) == 3);
    feed(t, "\x1b[?1049l");
    CHECK(aer_term_kitty_flags(t) == 6);
    /* Bounded stack: 40 pushes keep the newest AER_KKP_DEPTH saved values. */
    feed(t, "\x1b[=0u");
    for (unsigned i = 1; i <= 40; i++) {
        char b[16];
        snprintf(b, sizeof b, "\x1b[>%uu", i % 32u);
        feed(t, b);
    }
    CHECK(aer_term_kitty_flags(t) == 8);           /* 40 % 32 */
    feed(t, "\x1b[<u");
    CHECK(aer_term_kitty_flags(t) == 7);           /* 39 % 32 */
    feed(t, "\x1b[<15u");                          /* 16 saved entries: oldest is push 24's prior value */
    CHECK(aer_term_kitty_flags(t) == 24);
    feed(t, "\x1b[<u");
    CHECK(aer_term_kitty_flags(t) == 0);           /* stack emptied: reset */
    feed(t, "\x1b[u");                             /* SCORC still works (no params) */
    feed(t, "\x1b[>7u\x1b" "c");                   /* RIS clears */
    CHECK(aer_term_kitty_flags(t) == 0);
    /* modifyOtherKeys */
    CHECK(aer_term_modify_other_keys(t) == 0);
    feed(t, "\x1b[>4;2m");
    CHECK(aer_term_modify_other_keys(t) == 2);
    feed(t, "\x1b[?4m");
    CHECK(resp(t, r, sizeof r) == strlen("\x1b[>4;2m") && strcmp(r, "\x1b[>4;2m") == 0);
    feed(t, "\x1b[>4;9m");
    CHECK(aer_term_modify_other_keys(t) == 2);
    feed(t, "\x1b[>4m");
    CHECK(aer_term_modify_other_keys(t) == 0);
    feed(t, "\x1b[>4;1m\x1b[>m");
    CHECK(aer_term_modify_other_keys(t) == 0);
    feed(t, "\x1b[>1;1m");                         /* other resources: not offered, no effect */
    CHECK(aer_term_modify_other_keys(t) == 0);
    aer_term_free(t);
}

static void test_colors(void)
{
    aer_term *t = mk(10, 3);
    char r[256];
    uint32_t base[AER_COLOR_SLOTS], v;
    for (unsigned i = 0; i < AER_COLOR_SLOTS; i++) base[i] = i * 0x010101u;
    base[AER_COLOR_SLOT_FG] = 0x112233; base[AER_COLOR_SLOT_BG] = 0xa0b0c0; base[AER_COLOR_SLOT_CURSOR] = 0xff3038;
    aer_term_set_base_colors(t, base, true);
    feed(t, "\x1b]11;?\x07");                                   /* BEL in, BEL out */
    CHECK(resp(t, r, sizeof r) == strlen("\x1b]11;rgb:a0a0/b0b0/c0c0\x07") && strcmp(r, "\x1b]11;rgb:a0a0/b0b0/c0c0\x07") == 0);
    feed(t, "\x1b]10;?\x1b\\");                                 /* ST in, ST out */
    CHECK(resp(t, r, sizeof r) == strlen("\x1b]10;rgb:1111/2222/3333\x1b\\") && strcmp(r, "\x1b]10;rgb:1111/2222/3333\x1b\\") == 0);
    feed(t, "\x1b]4;1;?;255;?\x07");                            /* several in one */
    CHECK(resp(t, r, sizeof r) == strlen("\x1b]4;1;rgb:0101/0101/0101\x07\x1b]4;255;rgb:ffff/ffff/ffff\x07") && strcmp(r, "\x1b]4;1;rgb:0101/0101/0101\x07\x1b]4;255;rgb:ffff/ffff/ffff\x07") == 0);
    uint32_t g0 = aer_term_color_gen(t);
    feed(t, "\x1b]4;1;#ff8000\x07");
    CHECK(aer_term_color_override(t, 1, &v) && v == 0xff8000 && aer_term_color_gen(t) != g0);
    feed(t, "\x1b]4;2;rgb:f/80/1234\x07");                      /* 1, 2, 4 hex digits scaled */
    CHECK(aer_term_color_override(t, 2, &v) && v == 0xff8012);
    feed(t, "\x1b]4;3;#abc\x07\x1b]4;4;#123456789\x07\x1b]4;5;#ffff00000000\x07");
    CHECK(aer_term_color_override(t, 3, &v) && v == 0xa0b0c0);
    CHECK(aer_term_color_override(t, 4, &v) && v == 0x124578);
    CHECK(aer_term_color_override(t, 5, &v) && v == 0xff0000);
    /* malformed specs and indices are ignored */
    feed(t, "\x1b]4;6;rgb:1/2\x07\x1b]4;6;#12\x07\x1b]4;6;red\x07\x1b]4;256;#fff\x07\x1b]4;x;#fff\x07"
            "\x1b]4;6;rgb:12345/0/0\x07\x1b]4;6;rgb:1/2/3/\x07\x1b]4;6;#ggg\x07\x1b]4;0006;#fff\x07");
    CHECK(!aer_term_color_override(t, 6, &v));
    feed(t, "\x1b]4;1;?\x07");
    CHECK(resp(t, r, sizeof r) == strlen("\x1b]4;1;rgb:ffff/8080/0000\x07") && strcmp(r, "\x1b]4;1;rgb:ffff/8080/0000\x07") == 0);
    /* OSC 10 chains to 11 and 12 */
    feed(t, "\x1b]10;#010203;#040506;#070809\x07");
    CHECK(aer_term_color_override(t, AER_COLOR_SLOT_FG, &v) && v == 0x010203);
    CHECK(aer_term_color_override(t, AER_COLOR_SLOT_BG, &v) && v == 0x040506);
    CHECK(aer_term_color_override(t, AER_COLOR_SLOT_CURSOR, &v) && v == 0x070809);
    feed(t, "\x1b]111\x07");
    CHECK(!aer_term_color_override(t, AER_COLOR_SLOT_BG, &v) && aer_term_color_override(t, AER_COLOR_SLOT_FG, &v));
    feed(t, "\x1b]110\x07\x1b]112;\x07");
    CHECK(!aer_term_color_override(t, AER_COLOR_SLOT_FG, &v) && !aer_term_color_override(t, AER_COLOR_SLOT_CURSOR, &v));
    feed(t, "\x1b]104;1;3\x07");
    CHECK(!aer_term_color_override(t, 1, &v) && aer_term_color_override(t, 2, &v) && !aer_term_color_override(t, 3, &v));
    feed(t, "\x1b]104\x07");
    CHECK(!aer_term_color_override(t, 2, &v) && !aer_term_color_override(t, 5, &v));
    feed(t, "\x1b]4;9;#123456\x07\x1b" "c");                     /* RIS clears */
    CHECK(!aer_term_color_override(t, 9, &v));
    /* colour-scheme report and mode 2031 */
    feed(t, "\x1b[?996n");
    CHECK(resp(t, r, sizeof r) == strlen("\x1b[?997;1n") && strcmp(r, "\x1b[?997;1n") == 0);
    aer_term_set_base_colors(t, base, false);                   /* mode off: no unsolicited report */
    CHECK(resp(t, r, sizeof r) == 0);
    feed(t, "\x1b[?2031h\x1b[?2031$p");
    CHECK(resp(t, r, sizeof r) == strlen("\x1b[?2031;1$y") && strcmp(r, "\x1b[?2031;1$y") == 0);
    aer_term_set_base_colors(t, base, true);
    CHECK(resp(t, r, sizeof r) == strlen("\x1b[?997;1n") && strcmp(r, "\x1b[?997;1n") == 0);
    aer_term_set_base_colors(t, base, true);                    /* no change, no report */
    CHECK(resp(t, r, sizeof r) == 0);
    /* default palette before the front end sets one: xterm cube and greys */
    aer_term *d = mk(4, 2);
    feed(d, "\x1b]4;196;?;244;?;16;?\x07");
    CHECK(resp(d, r, sizeof r) == strlen("\x1b]4;196;rgb:ffff/0000/0000\x07\x1b]4;244;rgb:8080/8080/8080\x07\x1b]4;16;rgb:0000/0000/0000\x07") && strcmp(r, "\x1b]4;196;rgb:ffff/0000/0000\x07\x1b]4;244;rgb:8080/8080/8080\x07\x1b]4;16;rgb:0000/0000/0000\x07") == 0);
    aer_term_free(d);
    aer_term_free(t);
}

static void test_dcs(void)
{
    aer_term *t = mk(20, 10);
    char r[512];
#define RQ(in, want) do { feed(t, in); CHECK(resp(t, r, sizeof r) == strlen(want) && strcmp(r, want) == 0); } while (0)
    RQ("\x1bP$qm\x1b\\", "\x1bP1$r0m\x1b\\");
    RQ("\x1b[1;3;4;7;31;48;5;200m\x1bP$qm\x1b\\", "\x1bP1$r0;1;3;4;7;31;48:5:200m\x1b\\");
    RQ("\x1b[0;2;95;48;2;1;2;3m\x1bP$qm\x1b\\", "\x1bP1$r0;2;95;48:2::1:2:3m\x1b\\");
    RQ("\x1b[3;7r\x1bP$qr\x1b\\", "\x1bP1$r3;7r\x1b\\");
    RQ("\x1b[4 q\x1bP$q q\x1b\\", "\x1bP1$r4 q\x1b\\");
    RQ("\x1b[5 q\x1bP$q q\x1b\\", "\x1bP1$r5 q\x1b\\");
    RQ("\x1bP$q\"p\x1b\\", "\x1bP1$r62;1\"p\x1b\\");
    RQ("\x1bP$qEVIL\x1b\\", "\x1bP0$r\x1b\\");                       /* not echoed */
    /* XTGETTCAP: hex names; known values constant; unknown not echoed */
    RQ("\x1bP+q436f\x1b\\", "\x1bP1+r436F=323536\x1b\\");           /* Co=256 */
    RQ("\x1bP+q5463;45564c\x1b\\", "\x1bP1+r5463\x1b\\\x1bP0+r\x1b\\"); /* Tc boolean; EVL unknown */
    RQ("\x1bP+q5\x1b\\", "\x1bP0+r\x1b\\");                          /* odd hex */
    RQ("\x1bP+qzz\x1b\\", "\x1bP0+r\x1b\\");
    /* termination: only ST; CAN aborts; C0 inside is dropped; overlong is ignored */
    RQ("\x1bP$q\x07m\x1b\\", "\x1bP1$r0;2;95;48:2::1:2:3m\x1b\\");               /* BEL inside is dropped */
    feed(t, "\x1bP$qm\x18");
    CHECK(resp(t, r, sizeof r) == 0);
    feed(t, "\x1bP+q");
    for (int i = 0; i < 3000; i++) feed(t, "436f");
    feed(t, "\x1b\\");
    CHECK(resp(t, r, sizeof r) == 0);
    feed(t, "\x1bPq#0;2;0;0;0~~\x1b\\x");                             /* sixel: consumed, nothing printed but x */
    CHECK(resp(t, r, sizeof r) == 0);
#undef RQ
    aer_term_free(t);
}

static void test_notify(void)
{
    aer_term *t = mk(20, 4);
    char ti[300], bo[1100];
    bool ch;
    unsigned pct;
    CHECK(!aer_term_take_notification(t, ti, sizeof ti, bo, sizeof bo));
    feed(t, "\x1b]9;build done\x07");
    CHECK(aer_term_take_notification(t, ti, sizeof ti, bo, sizeof bo) && !strcmp(ti, "") && !strcmp(bo, "build done"));
    CHECK(!aer_term_take_notification(t, ti, sizeof ti, bo, sizeof bo));            /* once */
    feed(t, "\x1b]777;notify;Title;Body;with;semis\x1b\\");
    CHECK(aer_term_take_notification(t, ti, sizeof ti, bo, sizeof bo) && !strcmp(ti, "Title") && !strcmp(bo, "Body;with;semis"));
    feed(t, "\x1b]777;other;x;y\x07\x1b]9;1;100\x07\x1b]9;12\x07");            /* not notifications */
    CHECK(!aer_term_take_notification(t, ti, sizeof ti, bo, sizeof bo));
    /* sanitized: controls, bidi overrides dropped; newest wins */
    feed(t, "\x1b]9;first\x07\x1b]9;a\xc2\x9b" "b\xe2\x80\xae" "c\x07");
    CHECK(aer_term_take_notification(t, ti, sizeof ti, bo, sizeof bo) && !strcmp(bo, "abc"));
    /* kitty OSC 99: chunks by id, title/body, base64 */
    feed(t, "\x1b]99;i=1:d=0;Hel\x1b\\\x1b]99;i=1:d=0;lo\x1b\\");
    CHECK(!aer_term_take_notification(t, ti, sizeof ti, bo, sizeof bo));
    feed(t, "\x1b]99;i=1:p=body:e=1;d29ybGQ=\x1b\\");                             /* "world" */
    CHECK(aer_term_take_notification(t, ti, sizeof ti, bo, sizeof bo) && !strcmp(ti, "Hello") && !strcmp(bo, "world"));
    feed(t, "\x1b]99;i=a:d=0;old\x1b\\\x1b]99;i=b;new\x1b\\");                    /* other id discards */
    CHECK(aer_term_take_notification(t, ti, sizeof ti, bo, sizeof bo) && !strcmp(ti, "new") && !strcmp(bo, ""));
    feed(t, "\x1b]99;p=?;x\x1b\\\x1b]99;;\x1b\\\x1b]99;e=1;@@@\x1b\\\x1b]99;nometa\x1b\\");   /* query, empty, bad b64, no ';' */
    CHECK(!aer_term_take_notification(t, ti, sizeof ti, bo, sizeof bo));
    /* bounds: caller caps truncate at UTF-8 boundaries; stored caps hold */
    feed(t, "\x1b]9;\xc3\xa9\xc3\xa9\xc3\xa9\x07");
    char small[4];
    CHECK(aer_term_take_notification(t, ti, sizeof ti, small, sizeof small) && !strcmp(small, "\xc3\xa9"));
    {
        char big[3000] = "\x1b]99;p=body;";
        size_t l = strlen(big);
        memset(big + l, 'x', 2000);
        strcpy(big + l + 2000, "\x1b\\");
        feed(t, big);
        CHECK(aer_term_take_notification(t, ti, sizeof ti, bo, sizeof bo) && strlen(bo) == AER_NOTE_BODY_MAX);
    }
    /* progress */
    CHECK(aer_term_progress(t, &pct, &ch) == AER_PROGRESS_NONE && !ch);
    feed(t, "\x1b]9;4;1;42\x07");
    CHECK(aer_term_progress(t, &pct, &ch) == AER_PROGRESS_NORMAL && pct == 42 && ch);
    CHECK(aer_term_progress(t, &pct, &ch) == AER_PROGRESS_NORMAL && !ch);
    feed(t, "\x1b]9;4;2\x07");                                                   /* error keeps value */
    CHECK(aer_term_progress(t, &pct, &ch) == AER_PROGRESS_ERROR && pct == 42 && ch);
    feed(t, "\x1b]9;4;1;250\x07");
    CHECK(aer_term_progress(t, &pct, NULL) == AER_PROGRESS_NORMAL && pct == 100);
    feed(t, "\x1b]9;4;3\x07");
    CHECK(aer_term_progress(t, &pct, NULL) == AER_PROGRESS_INDETERMINATE);
    feed(t, "\x1b]9;4;5;1\x07\x1b]9;4;x\x07\x1b]9;4;1;2;3\x07\x1b]9;4;\x07");   /* malformed: unchanged */
    CHECK(aer_term_progress(t, &pct, &ch) == AER_PROGRESS_INDETERMINATE);
    feed(t, "\x1b]9;4;0\x07");
    CHECK(aer_term_progress(t, &pct, &ch) == AER_PROGRESS_NONE && pct == 0 && ch);
    feed(t, "\x1b]9;4;4;7\x07\x1b" "c");                                          /* RIS clears */
    CHECK(aer_term_progress(t, &pct, &ch) == AER_PROGRESS_NONE && ch);
    CHECK(resp(t, ti, sizeof ti) == 0);                                          /* never answered */
    aer_term_free(t);
}

/* ---- row metadata (P1c step 1) and OSC 133 (step 2) ---- */

static bool rw(aer_term *t, uint16_t y) { return (aer_term_row_flags(t, y, NULL) & AER_LINE_WRAPPED) != 0; }
static uint32_t rf_of(aer_term *t, uint16_t y, unsigned *st)
{
    uint8_t s;
    uint32_t f = aer_term_row_flags(t, y, &s);
    if (st) *st = s;
    return f;
}
static uint32_t hf_of(aer_term *t, size_t i, unsigned *st)
{
    uint8_t s;
    uint32_t f = aer_term_history_flags(t, i, &s);
    if (st) *st = s;
    return f;
}

/* Clear the screen and leave row 0 = "abcde" soft-wrapped into row 1 = "f" (5 columns). */
static void wrap_row5(aer_term *t) { feed(t, "\x1b[2J\x1b[H" "abcdef"); }

/* WRAPPED lives in the row metadata: set on wrap, cleared whenever the row's last cell is overwritten. */
static void test_row_wrapped_rules(void)
{
    static const struct { const char *seq; bool wrapped; const char *what; } cases[] = {
        { "", true, "nothing" },
        { "\x1b[1;5Hx", false, "print on the last column" },
        { "\x1b[1;2Hxy", true, "print short of the last cell" },
        { "\x1b[1;1H\x1b[1K", true, "EL 1 short of the last cell" },
        { "\x1b[1;1H\x1b[4X", true, "ECH short of the last cell" },
        { "\x1b[1;1H\x1b[5X", false, "ECH over the last cell" },
        { "\x1b[1;5H\x1b[X", false, "ECH on the last cell" },
        { "\x1b[1;5H\x1b[K", false, "EL 0 on the last column" },
        { "\x1b[1;3H\x1b[K", false, "EL 0 through the last column" },
        { "\x1b[1;5H\x1b[1K", false, "EL 1 reaching the last column" },
        { "\x1b[1;1H\x1b[2K", false, "EL 2" },
        { "\x1b[1;1H\x1b[P", false, "DCH" },
        { "\x1b[1;5H\x1b[P", false, "DCH on the last column" },
        { "\x1b[1;3H\x1b[@", false, "ICH" },
        { "\x1b[1;1H\x1b[9@", false, "ICH beyond the row" },
        { "\x1b[1;5H\x1b[@", false, "ICH on the last column" },
        { "\x1b[2;1H\x1b[P\x1b[2;1H\x1b[@\x1b[2;1H\x1b[K\x1b[2;1Hzz", true, "edits of another row" },
        { "\x1b[1;1H\x1b[J", false, "ED 0 from home" },
        { "\x1b[2;1H\x1b[1J", false, "ED 1 below the row" },
        { "\x1b[2J", false, "ED 2" },
        { "\x1b[1;1H\x1b[1J", true, "ED 1 on the row stops at the cursor" },
        { "\x1b[1;5H\x1b[?7l" "x\x1b[?7h", false, "print on the last column, autowrap off" },
        { "\x1b[1;4H\x1b[4h" "x\x1b[4l", false, "insert mode shifts into the last cell" },
    };
    aer_term *t = mk(5, 4);
    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        wrap_row5(t);
        CHECK(rw(t, 0) && !rw(t, 1) && aer_cell_flags(at(t, 4, 0)) == 0);
        feed(t, cases[i].seq);
        if (rw(t, 0) != cases[i].wrapped) fprintf(stderr, "  wrapped case: %s\n", cases[i].what);
        CHECK(rw(t, 0) == cases[i].wrapped);
        CHECK(!((*aer_row_meta(&t->grid[0], (unsigned)(0))) & AER_ROW_PADDED));
    }
    /* the pending-wrap state itself is not a wrap */
    feed(t, "\x1b[2J\x1b[H" "abcde");
    CHECK(!rw(t, 0));
    feed(t, "f");
    CHECK(rw(t, 0) && !rw(t, 1));
    aer_term_free(t);
    /* the bulk ASCII path and the UTF-8 fast path overwrite the last cell too */
    t = mk(10, 3);
    static const char *const heads[] = { "\x1b[2J\x1b[H0123456789a" };
    feed(t, heads[0]);
    CHECK(rw(t, 0));
    feed(t, "\x1b[1;1H" "abcdefghi");
    CHECK(rw(t, 0)); /* stops one short */
    feed(t, "j");
    CHECK(!rw(t, 0));
    feed(t, heads[0]);
    feed(t, "\x1b[1;3H" "abcdefgh"); /* 8 columns up to the last one: the bulk path */
    CHECK(!rw(t, 0));
    feed(t, heads[0]);
    feed(t, "\x1b[1;9H\xc3\xa9\xc3\xa9");
    CHECK(!rw(t, 0));
    feed(t, heads[0]);
    aer_test_no_text_fastpath = true;
    feed(t, "\x1b[1;8H\xc3\xa9\xc3\xa9\xc3\xa9");
    aer_test_no_text_fastpath = false;
    CHECK(!rw(t, 0));
    aer_term_free(t);
    /* wide-character halves: overwriting the lead of a wide char whose spacer is the last cell */
    t = mk(5, 3);
    feed(t, "abc\xe6\x97\xa5g"); /* the wide char fills columns 3-4, 'g' wraps */
    CHECK(rw(t, 0) && !((*aer_row_meta(&t->grid[0], (unsigned)(0))) & AER_ROW_PADDED));
    feed(t, "\x1b[1;4Hy");
    CHECK(!rw(t, 0) && cp(t, 4, 0) == 0);
    aer_term_free(t);
    /* wide at the last column wraps and leaves padding */
    t = mk(5, 3);
    feed(t, "abcd\xe6\x97\xa5");
    CHECK(rw(t, 0) && ((*aer_row_meta(&t->grid[0], (unsigned)(0))) & AER_ROW_PADDED) && cp(t, 4, 0) == 0 && aer_cell_flags(at(t, 4, 0)) == 0);
    CHECK(aer_cell_flags(at(t, 0, 1)) & AER_CELL_WIDE);
    feed(t, "\x1b[1;5Hz");
    CHECK(!rw(t, 0) && !((*aer_row_meta(&t->grid[0], (unsigned)(0))) & AER_ROW_PADDED));
    /* public flags never expose PADDED or reserved bits */
    CHECK((aer_term_row_flags(t, 0, NULL) & ~(uint32_t)(AER_LINE_WRAPPED | AER_LINE_PROMPT | AER_LINE_INPUT | AER_LINE_OUTPUT |
                                                        AER_LINE_DONE | AER_LINE_STATUS)) == 0);
    aer_term_free(t);
}

static void test_wrapped_history(void)
{
    /* a wrapped row is pushed whole (len == cols) and keeps its flag */
    aer_term *t = mk(5, 2);
    feed(t, "abcdefgh\r\nxy\r\nz");
    uint16_t len = 0;
    const aer_cell *r = aer_term_history_row(t, 0, &len);
    CHECK(aer_term_history_lines(t) == 2);
    CHECK(len == 5 && aer_cell_cp(&r[4]) == 'e' && (hf_of(t, 0, NULL) & AER_LINE_WRAPPED));
    CHECK(!(hf_of(t, 1, NULL) & AER_LINE_WRAPPED));
    r = aer_term_history_row(t, 1, &len);
    CHECK(len == 3 && aer_cell_cp(&r[0]) == 'f');
    aer_term_free(t);
    /* whole even when its tail is blank spaces */
    t = mk(5, 2);
    feed(t, "ab   c\r\n\r\n\r\n");
    r = aer_term_history_row(t, 0, &len);
    CHECK(r && len == 5 && (hf_of(t, 0, NULL) & AER_LINE_WRAPPED) && aer_cell_cp(&r[1]) == 'b');
    aer_term_free(t);
    /* a wrapped row ending in wide padding: stored whole, padding survives the reflow round trip */
    t = mk(5, 2);
    feed(t, "abcd\xe6\x97\xa5" "\r\n1\r\n2\r\n3");
    r = aer_term_history_row(t, 0, &len);
    CHECK(len == 5 && aer_cell_cp(&r[4]) == 0 && (hf_of(t, 0, NULL) & (AER_LINE_WRAPPED)));
    CHECK(aer_term_resize(t, 7, 2) == 0);
    r = aer_term_history_row(t, 0, &len);
    CHECK(len == 5 && aer_cell_cp(&r[4]) == 0x65e5 && !(hf_of(t, 0, NULL) & AER_LINE_WRAPPED)); /* spacer trimmed */
    CHECK(aer_term_resize(t, 5, 2) == 0);
    r = aer_term_history_row(t, 0, &len);
    CHECK(len == 5 && aer_cell_cp(&r[4]) == 0 && (hf_of(t, 0, NULL) & AER_LINE_WRAPPED) &&
          (aer_sb_meta(&t->sb, 0) & AER_ROW_PADDED));
    aer_term_free(t);
}

/* Row metadata follows the row pointers through every scroll operation. */
static void test_meta_lockstep(void)
{
    aer_term *t = mk(6, 8);
    uint32_t x = 99;
    const char *ops[] = { "\x1b[S", "\x1b[2S", "\x1b[3S", "\x1b[T", "\x1b[2T", "\x1b[3T", "\x1b[L", "\x1b[2L", "\x1b[M", "\x1b[3M",
                          "\x1b[9S", "\x1b[9T", "\x1b[4S", "\x1b[4T", "\n", "\x1bM" };
    for (int round = 0; round < 400; round++) {
        /* labelled screen: row y holds 'a'+y and a D mark with status y */
        feed(t, "\x1b[r\x1b[2J\x1b[H");
        for (int y = 0; y < 8; y++) {
            char b[64];
            snprintf(b, sizeof b, "\x1b[%d;1H%c\x1b]133;D;%d\x07", y + 1, 'a' + y, y);
            feed(t, b);
        }
        x = x * 1664525u + 1013904223u;
        int top = (int)(x >> 24) % 7, bot = top + 1 + (int)((x >> 16) & 0xff) % (8 - top - 1);
        char rg[32];
        snprintf(rg, sizeof rg, "\x1b[%d;%dr", top + 1, bot + 1);
        feed(t, rg);
        for (int k = 0; k < 6; k++) {
            x = x * 1664525u + 1013904223u;
            snprintf(rg, sizeof rg, "\x1b[%d;1H", (int)((x >> 20) % 8) + 1);
            feed(t, rg);
            feed(t, ops[(x >> 8) % (sizeof ops / sizeof *ops)]);
            for (int y = 0; y < 8; y++) {
                unsigned st = 99;
                uint32_t f = rf_of(t, (uint16_t)y, &st);
                uint32_t c = cp(t, 0, y);
                if (c == 0) CHECK(f == 0);
                else CHECK((f & (AER_LINE_DONE | AER_LINE_STATUS)) == (AER_LINE_DONE | AER_LINE_STATUS) && st == c - 'a');
            }
        }
    }
    aer_term_free(t);
    /* history receives the metadata of the pushed rows, in order */
    t = mk(6, 3);
    for (int i = 0; i < 10; i++) {
        char b[48];
        snprintf(b, sizeof b, "%c\x1b]133;D;%d\x07\r\n", 'a' + i, i + 1);
        feed(t, b);
    }
    size_t h = aer_term_history_lines(t);
    CHECK(h >= 8);
    for (size_t i = 0; i < h; i++) {
        unsigned st = 0;
        uint16_t len;
        const aer_cell *r = aer_term_history_row(t, i, &len);
        CHECK((hf_of(t, i, &st) & AER_LINE_STATUS) && r && len >= 1 && st == aer_cell_cp(&r[0]) - 'a' + 1);
    }
    aer_term_free(t);
}

static void test_osc133(void)
{
    aer_term *t = mk(20, 6);
    char b[64];
    unsigned st;
    uint64_t un0 = aer_term_unsupported(t)->count;
    feed(t, "\x1b]133;A\x07$ \x1b]133;B\x07ls\r\n\x1b]133;C\x07out\r\n\x1b]133;D;0\x07");
    CHECK(rf_of(t, 0, NULL) == (AER_LINE_PROMPT | AER_LINE_INPUT));
    CHECK(rf_of(t, 1, NULL) == AER_LINE_OUTPUT);
    CHECK(rf_of(t, 2, &st) == (AER_LINE_DONE | AER_LINE_STATUS) && st == 0);
    CHECK(rf_of(t, 3, NULL) == 0 && rf_of(t, 5, NULL) == 0);
    CHECK(aer_term_take_response(t, (uint8_t *)b, sizeof b) == 0); /* never answers */
    CHECK(aer_term_unsupported(t)->count == un0);                  /* and is not "unsupported" */
    ROW(t, 0, "$ ls                ");
    static const struct { const char *seq; bool has; unsigned val; } d[] = {
        { "D;0", true, 0 }, { "D;1", true, 1 }, { "D;127", true, 127 }, { "D;255", true, 255 }, { "D;256", true, 255 },
        { "D;300", true, 255 }, { "D;99999999999999999999", true, 255 }, { "D;0000000000000000000000000012", true, 12 },
        { "D;1;aid=7", true, 1 }, { "D;3;err=x;more", true, 3 }, { "D", false, 0 }, { "D;", false, 0 },
        { "D;;aid=7", false, 0 }, { "D;abc", false, 0 }, { "D;-1", false, 0 }, { "D;1x", false, 0 }, { "D; 1", false, 0 },
        { "D;+1", false, 0 }, { "D;1:2", false, 0 },
    };
    for (size_t i = 0; i < sizeof d / sizeof *d; i++) {
        feed(t, "\x1b[2J\x1b[H");
        snprintf(b, sizeof b, "\x1b]133;%s\x07", d[i].seq);
        feed(t, b);
        uint32_t f = rf_of(t, 0, &st);
        bool ok = (f & AER_LINE_DONE) && !!(f & AER_LINE_STATUS) == d[i].has && st == d[i].val &&
                  (f & (AER_LINE_PROMPT | AER_LINE_INPUT | AER_LINE_OUTPUT)) == 0;
        if (!ok) fprintf(stderr, "  status case %s\n", d[i].seq);
        CHECK(ok);
    }
    /* last D wins, with or without a status; flags accumulate */
    feed(t, "\x1b[2J\x1b[H\x1b]133;D;3\x07\x1b]133;A\x07\x1b]133;D;9\x07");
    CHECK(rf_of(t, 0, &st) == (AER_LINE_DONE | AER_LINE_STATUS | AER_LINE_PROMPT) && st == 9);
    feed(t, "\x1b]133;D\x07");
    CHECK(rf_of(t, 0, &st) == (AER_LINE_DONE | AER_LINE_PROMPT) && st == 0);
    /* extra parameters on A/B/C, ST terminator */
    feed(t, "\x1b[2J\x1b[H\x1b]133;A;aid=42;cl=m\x1b\\\x1b]133;B;x\x07\x1b]133;C;\x07");
    CHECK(rf_of(t, 0, NULL) == (AER_LINE_PROMPT | AER_LINE_INPUT | AER_LINE_OUTPUT));
    /* unknown, malformed and empty forms are ignored silently */
    feed(t, "\x1b[2J\x1b[H\x1b]133;Z\x07\x1b]133;a\x07\x1b]133;AB\x07\x1b]133;D1\x07\x1b]133;\x07\x1b]133;;A\x07\x1b]133;9\x07\x1b]133;E;x\x07");
    CHECK(rf_of(t, 0, NULL) == 0);
    CHECK(aer_term_take_response(t, (uint8_t *)b, sizeof b) == 0);
    feed(t, "\x1b]133\x07"); /* no parameter at all */
    CHECK(rf_of(t, 0, NULL) == 0);
    { /* split at every byte */
        const char *seq = "\x1b]133;D;42;aid=1\x07";
        feed(t, "\x1b[2J\x1b[H");
        for (size_t i = 0; seq[i]; i++) aer_term_feed(t, (const uint8_t *)seq + i, 1);
        CHECK(rf_of(t, 0, &st) == (AER_LINE_DONE | AER_LINE_STATUS) && st == 42);
    }
    /* accessors: out of range and NULL status */
    st = 77;
    CHECK(aer_term_row_flags(t, 6, (uint8_t *)&b[0]) == 0 && b[0] == 0 && aer_term_row_flags(t, 65535, NULL) == 0);
    CHECK(aer_term_history_flags(t, 0, (uint8_t *)&b[0]) == 0 && b[0] == 0 && aer_term_history_flags(t, (size_t)-1, NULL) == 0);
    aer_term_free(t);
}

static void test_osc133_lifetime(void)
{
    unsigned st;
    /* survives push into history, with the status */
    aer_term *t = mk(10, 3);
    feed(t, "\x1b]133;A\x07$ one\x1b]133;D;5\x07\r\ntwo\r\nthree\r\nfour\r\nfive");
    CHECK(aer_term_history_lines(t) == 2);
    CHECK(hf_of(t, 0, &st) == (AER_LINE_PROMPT | AER_LINE_DONE | AER_LINE_STATUS) && st == 5);
    CHECK(hf_of(t, 1, NULL) == 0);
    /* EL / ED 0 / ED 1 / ECH do not clear marks */
    feed(t, "\x1b[H\x1b]133;A\x07\x1b[2K");
    CHECK(rf_of(t, 0, NULL) == AER_LINE_PROMPT);
    feed(t, "\x1b[H\x1b[J");
    CHECK(rf_of(t, 0, NULL) == AER_LINE_PROMPT);
    feed(t, "\x1b[3;1H\x1b]133;C\x07\x1b[1J");
    CHECK(rf_of(t, 0, NULL) == AER_LINE_PROMPT && rf_of(t, 2, NULL) == AER_LINE_OUTPUT);
    feed(t, "\x1b[K\x1b[1K\x1b[2K\x1b[3X");
    CHECK(rf_of(t, 2, NULL) == AER_LINE_OUTPUT);
    /* ED 2 clears the screen marks; history keeps its own */
    feed(t, "\x1b[2J");
    for (uint16_t y = 0; y < 3; y++) CHECK(rf_of(t, y, NULL) == 0);
    CHECK(hf_of(t, 0, NULL) & AER_LINE_PROMPT);
    /* ED 3 forgets history together with its marks */
    feed(t, "\x1b[3J");
    CHECK(aer_term_history_lines(t) == 0);
    /* RIS clears */
    feed(t, "\x1b]133;A\x07\x1b[3;1H\x1b]133;D;1\x07\x1b" "c");
    for (uint16_t y = 0; y < 3; y++) CHECK(rf_of(t, y, NULL) == 0);
    /* scroll recycle clears the new bottom row */
    feed(t, "\x1b[3;1H\x1b]133;D;1\x07\n");
    CHECK(rf_of(t, 2, NULL) == 0 && rf_of(t, 1, NULL) == (AER_LINE_DONE | AER_LINE_STATUS));
    /* reverse index recycles the top row */
    feed(t, "\x1b[H\x1bM");
    CHECK(rf_of(t, 0, NULL) == 0 && rf_of(t, 2, NULL) == (AER_LINE_DONE | AER_LINE_STATUS));
    aer_term_free(t);
    /* the alternate screen is isolated */
    t = mk(10, 3);
    feed(t, "\x1b]133;A\x07");
    feed(t, "\x1b[?1049h");
    CHECK(rf_of(t, 0, NULL) == 0);
    feed(t, "\x1b]133;D;7\x07\n\n\n\n\n");
    CHECK(aer_term_history_lines(t) == 0); /* no history from the alternate screen */
    feed(t, "\x1b[?1049l");
    CHECK(rf_of(t, 0, NULL) == AER_LINE_PROMPT && rf_of(t, 2, NULL) == 0);
    feed(t, "\x1b[?1049h");
    CHECK(rf_of(t, 0, NULL) == 0 && rf_of(t, 1, NULL) == 0); /* entering clears the alternate screen */
    feed(t, "\x1b]133;C\x07");
    feed(t, "\x1b[?1049l\x1b]133;B\x07");
    CHECK(rf_of(t, 0, NULL) == (AER_LINE_PROMPT | AER_LINE_INPUT));
    aer_term_free(t);
}

static void test_osc133_resize(void)
{
    unsigned st;
    /* a mark on the continuation row of a soft-wrapped line follows that row's first cell */
    aer_term *t = mk(10, 5);
    feed(t, "\x1b]133;A\x07" "0123456789ABCDEF\x1b]133;D;4\x07\r\nnext");
    CHECK(rw(t, 0) && rf_of(t, 0, NULL) == (AER_LINE_PROMPT | AER_LINE_WRAPPED));
    CHECK(rf_of(t, 1, &st) == (AER_LINE_DONE | AER_LINE_STATUS) && st == 4);
    CHECK(aer_term_resize(t, 4, 8) == 0);
    /* 0123 | 4567 | 89AB | CDEF : source row 1 starts at cell 10 ('A'), which lands on new row 2 */
    ROW(t, 0, "0123");
    ROW(t, 2, "89AB");
    CHECK(rf_of(t, 0, NULL) == (AER_LINE_PROMPT | AER_LINE_WRAPPED));
    CHECK(rf_of(t, 1, NULL) == AER_LINE_WRAPPED);
    CHECK(rf_of(t, 2, &st) == (AER_LINE_WRAPPED | AER_LINE_DONE | AER_LINE_STATUS) && st == 4);
    CHECK(rf_of(t, 3, NULL) == 0);
    /* widen: both marks land on the single row; flags OR, the last D wins */
    CHECK(aer_term_resize(t, 30, 6) == 0);
    ROW(t, 0, "0123456789ABCDEF              ");
    CHECK(rf_of(t, 0, &st) == (AER_LINE_PROMPT | AER_LINE_DONE | AER_LINE_STATUS) && st == 4);
    aer_term_free(t);
    /* last D wins when merging */
    t = mk(10, 5);
    feed(t, "0123456789ABCDEF");
    feed(t, "\x1b[1;1H\x1b]133;D;1\x07\x1b[2;1H\x1b]133;D;2\x07");
    CHECK(aer_term_resize(t, 20, 5) == 0);
    CHECK(rf_of(t, 0, &st) == (AER_LINE_DONE | AER_LINE_STATUS) && st == 2);
    feed(t, "\x1b[1;1H\x1b]133;D\x07");
    CHECK(rf_of(t, 0, &st) == AER_LINE_DONE && st == 0);
    aer_term_free(t);
    /* marks reach history when a narrow reflow pushes rows out, and merge back on widening */
    t = mk(10, 3);
    feed(t, "\x1b]133;A\x07" "aaaaaaaaaabbbbbbbbbbcccc\x1b]133;D;9\x07");
    CHECK(aer_term_resize(t, 5, 3) == 0);
    size_t h = aer_term_history_lines(t);
    CHECK(h >= 2);
    CHECK(hf_of(t, 0, NULL) & AER_LINE_PROMPT);
    bool found = false;
    for (size_t i = 0; i < h; i++) found |= (hf_of(t, i, &st) & AER_LINE_STATUS) && st == 9;
    for (uint16_t y = 0; y < 3; y++) found |= (rf_of(t, y, &st) & AER_LINE_STATUS) && st == 9;
    CHECK(found);
    CHECK(aer_term_resize(t, 40, 3) == 0);
    unsigned sts = 0;
    uint32_t all = 0;
    for (size_t i = 0; i < aer_term_history_lines(t); i++) { all |= hf_of(t, i, &st); if (st) sts = st; }
    for (uint16_t y = 0; y < 3; y++) { all |= rf_of(t, y, &st); if (st) sts = st; }
    CHECK((all & (AER_LINE_PROMPT | AER_LINE_DONE | AER_LINE_STATUS)) == (AER_LINE_PROMPT | AER_LINE_DONE | AER_LINE_STATUS) && sts == 9);
    aer_term_free(t);
    /* height-only resize keeps marks with their rows, including history pulled back */
    t = mk(8, 3);
    for (int i = 0; i < 6; i++) {
        char b[48];
        snprintf(b, sizeof b, "r%d\x1b]133;D;%d\x07\r\n", i, i);
        feed(t, b);
    }
    CHECK(aer_term_resize(t, 8, 6) == 0);
    for (uint16_t y = 0; y < 6; y++) {
        uint32_t c = cp(t, 1, y);
        if (c) CHECK((rf_of(t, y, &st) & AER_LINE_STATUS) && st == c - '0');
    }
    CHECK(aer_term_resize(t, 8, 2) == 0);
    for (uint16_t y = 0; y < 2; y++) {
        uint32_t c = cp(t, 1, y);
        if (c) CHECK((rf_of(t, y, &st) & AER_LINE_STATUS) && st == c - '0');
    }
    for (size_t i = 0; i < aer_term_history_lines(t); i++) {
        uint16_t l;
        const aer_cell *r = aer_term_history_row(t, i, &l);
        CHECK(l >= 2 && (hf_of(t, i, &st) & AER_LINE_STATUS) && st == aer_cell_cp(&r[1]) - '0');
    }
    aer_term_free(t);
    /* alternate screen marks survive a resize of the alternate screen (truncate/pad, no reflow) */
    t = mk(10, 3);
    feed(t, "\x1b[?1049h\x1b]133;C\x07");
    CHECK(aer_term_resize(t, 6, 4) == 0);
    CHECK(rf_of(t, 0, NULL) == AER_LINE_OUTPUT);
    feed(t, "\x1b[?1049l");
    CHECK(rf_of(t, 0, NULL) == 0);
    aer_term_free(t);
}

/* Random OSC 133 payloads and random chunking: no crash, no reply, only public bits in the result. */
static void test_osc133_hostile(void)
{
    aer_term *t = mk(12, 4);
    static const char alpha[] = "0123456789;;;ABCDDDEFZ=-:+ x\xff";
    uint32_t x = 7;
    char b[300];
    for (int i = 0; i < 20000; i++) {
        x = x * 1664525u + 1013904223u;
        size_t n = (x >> 16) % 40, o = 0;
        o += (size_t)snprintf(b + o, sizeof b - o, "\x1b]133;");
        for (size_t k = 0; k < n; k++) {
            x = x * 1664525u + 1013904223u;
            b[o++] = alpha[(x >> 16) % (sizeof alpha - 1)];
        }
        b[o++] = (x & 1) ? '\x07' : '\x1b';
        if (!(x & 1)) b[o++] = '\\';
        size_t off = 0;
        while (off < o) {
            x = x * 1664525u + 1013904223u;
            size_t k = 1 + (x >> 16) % 7;
            if (k > o - off) k = o - off;
            aer_term_feed(t, (const uint8_t *)b + off, k);
            off += k;
        }
        if (i % 50 == 0) feed(t, "\n");
        if (i % 977 == 0) feed(t, "\x1b[2J");
    }
    uint8_t r[16];
    CHECK(aer_term_take_response(t, r, sizeof r) == 0);
    for (uint16_t y = 0; y < 4; y++) {
        unsigned st;
        uint32_t f = rf_of(t, y, &st);
        CHECK((f & ~(uint32_t)(AER_LINE_WRAPPED | AER_LINE_PROMPT | AER_LINE_INPUT | AER_LINE_OUTPUT | AER_LINE_DONE | AER_LINE_STATUS)) == 0);
        CHECK(!(f & AER_LINE_STATUS) || (f & AER_LINE_DONE));
        CHECK(((*aer_row_meta(&t->grid[0], (unsigned)(y))) & ~(AER_ROW_WRAPPED | AER_ROW_PADDED | AER_ROW_SEM_MASK | AER_ROW_STATUS_MASK)) == 0);
    }
    aer_term_free(t);
}

/* aer_row_meta's division-free row index: every width and row the grid allows (exhaustive). */
static void test_row_index(void)
{
    size_t bad = 0;
    for (unsigned cols = 1; cols <= AER_TERM_MAX_DIM; cols++) {
        uint64_t m = aer_row_rmul(cols);
        for (size_t y = 0; y < AER_TERM_MAX_DIM; y++) bad += aer_row_index(y * cols, m) != y;
    }
    CHECK(bad == 0);
}

int main(void)
{
    test_row_index();
    test_notify();
    test_dcs();
    test_colors();
    test_kitty_keyboard();
    test_dec_graphics();
    test_wcwidth();
    test_wcwidth_exhaustive();
    test_row_trim();
    test_cell_layout();
    test_sb_retention();
    test_sb_model();
    test_marks();
    test_basic_wrap();
    test_autowrap_off();
    test_cursor_moves();
    test_erase();
    test_insert_delete();
    test_scroll_region();
    test_alt_screen();
    test_sgr();
    test_utf8();
    test_wide();
    test_scrollback();
    test_responses();
    test_osc_title();
    test_modes_and_style();
    test_dirty_bell();
    test_resize();
    test_robustness();
    test_split_equivalence();
    test_split_exact_utf8_and_osc();
    test_hostile();
    test_mouse_modes();
    test_text_fastpath_differential();
    test_osc7();
    test_osc52();
    test_soft_reset();
    test_row_wrapped_rules();
    test_wrapped_history();
    test_meta_lockstep();
    test_osc133();
    test_osc133_lifetime();
    test_osc133_resize();
    test_osc133_hostile();
    printf("%d checks, %d failures\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
