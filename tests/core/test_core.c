/* Self-contained tests for air_core. No framework: CHECK() counts failures, main returns non-zero. */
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

static void feed(air_term *t, const char *s) { air_term_feed(t, (const uint8_t *)s, strlen(s)); }
static air_term *mk(uint16_t c, uint16_t r) { air_term *t = air_term_new(c, r, 1u << 20); if (!t) abort(); return t; }
static const air_cell *at(air_term *t, int x, int y) { return &air_term_row(t, (uint16_t)y)[x]; }
static uint32_t cp(air_term *t, int x, int y) { return air_cell_cp(at(t, x, y)); }

/* Row as ASCII string (blank -> ' ', non-ASCII -> '?', spacer -> '_'). */
static const char *rowstr(air_term *t, int y)
{
    static char buf[8][4200];
    static int k;
    char *b = buf[k++ & 7];
    uint16_t cols = air_term_cols(t);
    for (int x = 0; x < cols; x++) {
        const air_cell *c = at(t, x, y);
        b[x] = (air_cell_flags(c) & AIR_CELL_WIDE_SPACER) ? '_' : air_cell_cp(c) == 0 ? ' ' : air_cell_cp(c) < 0x7f ? (char)air_cell_cp(c) : '?';
    }
    b[cols] = 0;
    return b;
}
#define ROW_IS(t, y, s) (strcmp(rowstr((t), (y)), (s)) == 0)

static void expect_row(air_term *t, int y, const char *s, int line)
{
    g_checks++;
    if (strcmp(rowstr(t, y), s) != 0) {
        g_fail++;
        fprintf(stderr, "FAIL line %d: row %d = \"%s\" want \"%s\"\n", line, y, rowstr(t, y), s);
    }
}
#define ROW(t, y, s) expect_row((t), (y), (s), __LINE__)

static size_t resp(air_term *t, char *out, size_t cap)
{
    size_t n = air_term_take_response(t, (uint8_t *)out, cap - 1);
    out[n] = 0;
    return n;
}

/* ---- tests ---- */

static void test_wcwidth(void)
{
    CHECK(air_wcwidth('a') == 1);
    CHECK(air_wcwidth(0x01) == -1);
    CHECK(air_wcwidth(0x7f) == -1);
    CHECK(air_wcwidth(0x85) == -1);
    CHECK(air_wcwidth(0x301) == 0);
    CHECK(air_wcwidth(0xe9) == 1);
    CHECK(air_wcwidth(0x4e00) == 2);
    CHECK(air_wcwidth(0xff21) == 2);
    CHECK(air_wcwidth(0xac00) == 2);
    CHECK(air_wcwidth(0x1f600) == 2);
    CHECK(air_wcwidth(0x20000) == 2);
    CHECK(air_wcwidth(0x200b) == 0);
    CHECK(air_wcwidth(0x3b1) == 1);
    CHECK(air_wcwidth(0xd800) == -1);
    CHECK(air_wcwidth(0x110000) == -1);
}

/* Reference: the previous binary-search implementation over the reviewed range tables. */
static int ref_in(const air_wrange *r, size_t n, uint32_t cp)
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
    if (ref_in(air_zero_ranges, sizeof air_zero_ranges / sizeof air_zero_ranges[0], cp)) return 0;
    if (ref_in(air_wide_ranges, sizeof air_wide_ranges / sizeof air_wide_ranges[0], cp)) return 2;
    return 1;
}

/* Exhaustive equivalence over the whole 32-bit domain's interesting part: every scalar value,
 * every surrogate, and boundary/out-of-range values. This is a complete check for cp <= 0x10FFFF. */
static void test_wcwidth_exhaustive(void)
{
    unsigned bad = 0;
    for (uint32_t cp = 0; cp <= 0x110000u; cp++)
        if (air_wcwidth(cp) != ref_wcwidth(cp)) bad++;
    static const uint32_t edge[] = {0x110001u, 0x1fffffu, 0x7fffffffu, 0xfffffffeu, 0xffffffffu};
    for (size_t i = 0; i < sizeof edge / sizeof edge[0]; i++)
        if (air_wcwidth(edge[i]) != -1) bad++;
    CHECK(bad == 0);
}

/* Differential test: air_row_trim against the plain per-cell loop on random rows whose tails mix
 * zero cells, blank spaces, wrapped flags and coloured blanks. */
static bool ref_blank(const air_cell *c)
{
    return (air_cell_cp(c) == 0 || air_cell_cp(c) == ' ') && air_cell_fg(c) == 0 && air_cell_bg(c) == 0 && air_cell_attrs(c) == 0 &&
           !(air_cell_flags(c) & AIR_CELL_WRAPPED);
}

static void test_row_trim(void)
{
    uint64_t x = 0x9e3779b97f4a7c15u;
    air_cell row[67];
    unsigned bad = 0;
    for (int iter = 0; iter < 200000; iter++) {
        size_t n = (size_t)(iter % 68);
        for (size_t i = 0; i < n; i++) {
            x ^= x << 13, x ^= x >> 7, x ^= x << 17;
            memset(&row[i], 0, sizeof row[i]);
            unsigned r = (unsigned)(x % 16);
            if (r == 0) row[i] = air_cell_make('a', 0, 0, 0, 0);
            else if (r == 1) row[i] = air_cell_make(' ', 0, 0, 0, 0);
            else if (r == 2) row[i] = air_cell_make(0, 0, 0, 0, 3);
            else if (r == 3) row[i] = air_cell_make(0, AIR_CELL_WRAPPED, 0, 0, 0);
            else if (r == 4) row[i] = air_cell_make(0, 0, 1, 0, 0);
            else if (r == 5) row[i] = air_cell_make(0, 0, 0, 1, 0);
            else if (r == 6) row[i] = air_cell_make(0, AIR_CELL_WIDE_SPACER, 0, 0, 0);
        }
        size_t want = n;
        while (want > 0 && ref_blank(&row[want - 1])) want--;
        if (air_row_trim(row, n) != want) bad++;
    }
    CHECK(bad == 0);
}

/* Model-based test of the scrollback arena invariants (see air_scrollback in internal.h). */
static void test_sb_model(void)
{
    enum { MAXC = 70, HIST = 4096 };
    static uint32_t pushed_id[HIST];
    static uint16_t pushed_len[HIST];
    uint64_t x = 0x243f6a8885a308d3u;
    unsigned bad = 0, iters = 0;
    static const size_t budgets[] = { 16, 40, 100, 256, 512, 1000, 1024, 4096, 6000, 65536 };
    for (size_t bi = 0; bi < sizeof budgets / sizeof budgets[0]; bi++)
        for (uint16_t cols = 1; cols <= MAXC; cols += 23) {
            air_term *t = air_term_new(cols, 2, budgets[bi]);
            if (!t) { bad++; continue; }
            size_t npushed = 0; /* storable pushes recorded in the model */
            air_cell row[MAXC];
            for (uint32_t id = 1; id <= 3000; id++) {
                x ^= x << 13, x ^= x >> 7, x ^= x << 17;
                uint16_t len = (uint16_t)(x % (cols + 1u));
                if (x % 5 == 0) len = 0;
                memset(row, 0, sizeof row);
                for (uint16_t k = 0; k < len; k++) row[k] = air_cell_make('a' + k % 26, 0, 0, id, 0);
                air_sb_push(t, row);
                const air_scrollback *sb = &t->sb;
                bool storable = sb->lines && len <= sb->ccap;
                if (storable) {
                    pushed_id[npushed % HIST] = id;
                    pushed_len[npushed % HIST] = len;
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
                    const air_cell *c = air_sb_line(sb, i, &l);
                    if (l != pushed_len[m]) { bad++; continue; }
                    for (uint16_t k = 0; k < l; k++)
                        if (air_cell_fg(&c[k]) != pushed_id[m] || air_cell_cp(&c[k]) != (uint32_t)('a' + k % 26)) { bad++; break; }
                }
                if (id % 97 == 0) /* pairwise physical non-overlap of live lines */
                    for (size_t i = 0; i < sb->count; i++)
                        for (size_t j = i + 1; j < sb->count; j++) {
                            const air_sbline *a = &sb->lines[(sb->head + i) % sb->nmax];
                            const air_sbline *b = &sb->lines[(sb->head + j) % sb->nmax];
                            if (!a->len || !b->len) continue;
                            size_t pa = (size_t)(a->start % sb->ccap), pb = (size_t)(b->start % sb->ccap);
                            if (pa + a->len > sb->ccap || pb + b->len > sb->ccap) bad++;
                            if (pa < pb + b->len && pb < pa + a->len) bad++;
                        }
            }
            air_term_free(t);
        }
    CHECK(iters > 0 && bad == 0);
}

static void test_marks(void)
{
    uint32_t mk_[4];
    air_term *t = mk(6, 3);
    feed(t, "e\xcc\x81x"); /* e + U+0301, then x */
    const air_cell *r = air_term_row(t, 0);
    CHECK(air_cell_cp(&r[0]) == 'e' && air_term_marks(t, &r[0], mk_, 4) == 1 && mk_[0] == 0x301);
    CHECK(air_cell_cp(&r[1]) == 'x' && air_cell_mark_id(&r[1]) == 0);
    CHECK(air_term_get_cursor(t).x == 2);
    /* identical sequences share one id */
    feed(t, "a\xcc\x81");
    r = air_term_row(t, 0);
    CHECK(air_cell_mark_id(&r[2]) == air_cell_mark_id(&r[0]) && t->marks.n == 1);
    /* at most AIR_MAX_MARKS marks per cell, in order */
    feed(t, "\r\no\xcc\x80\xcc\x81\xcc\x82\xcc\x83");
    r = air_term_row(t, 1);
    CHECK(air_term_marks(t, &r[0], mk_, 4) == 3 && mk_[0] == 0x300 && mk_[1] == 0x301 && mk_[2] == 0x302);
    /* overwriting a cell drops its marks */
    feed(t, "\rZ");
    r = air_term_row(t, 1);
    CHECK(air_cell_cp(&r[0]) == 'Z' && air_cell_mark_id(&r[0]) == 0);
    /* mark at column 0 with nothing before it: dropped, cursor unchanged */
    feed(t, "\r\n\xcc\x81");
    r = air_term_row(t, 2);
    CHECK(air_cell_mark_id(&r[0]) == 0 && air_term_get_cursor(t).x == 0);
    air_term_free(t);

    /* wide char: mark goes to the lead cell; pending-wrap: mark goes to the last column */
    t = mk(4, 2);
    feed(t, "\xe6\x97\xa5\xcc\x81"); /* U+65E5 + U+0301 */
    r = air_term_row(t, 0);
    CHECK((air_cell_flags(&r[0]) & AIR_CELL_WIDE) && air_term_marks(t, &r[0], mk_, 4) == 1 && air_cell_mark_id(&r[1]) == 0);
    feed(t, "\rabcd\xcc\x88");
    r = air_term_row(t, 0);
    CHECK(air_cell_cp(&r[3]) == 'd' && air_term_marks(t, &r[3], mk_, 4) == 1 && mk_[0] == 0x308);
    air_term_free(t);

    /* marks survive scrolling into history; a marked blank is not trimmed */
    t = air_term_new(4, 1, 1u << 16);
    feed(t, "ab \xcc\x81\r\nz");
    CHECK(air_term_history_lines(t) == 1);
    uint16_t len;
    const air_cell *h = air_term_history_row(t, 0, &len);
    CHECK(h && len == 3 && air_cell_cp(&h[2]) == ' ' && air_term_marks(t, &h[2], mk_, 4) == 1 && mk_[0] == 0x301);
    air_term_free(t);

    /* id table bounded: 4095 distinct sequences, then new ones are dropped, existing still work */
    t = mk(4, 2);
    unsigned made = 0;
    for (uint32_t m1 = 0x300; m1 < 0x370 && made < AIR_MARK_IDS + 50; m1++)
        for (uint32_t m2 = 0x300; m2 < 0x370 && made < AIR_MARK_IDS + 50; m2++, made++) {
            char b[16];
            int n = snprintf(b, sizeof b, "\ra%c%c%c%c", 0xc0 | (int)(m1 >> 6), 0x80 | (int)(m1 & 0x3f),
                             0xc0 | (int)(m2 >> 6), 0x80 | (int)(m2 & 0x3f));
            air_term_feed(t, (const uint8_t *)b, (size_t)n);
        }
    CHECK(t->marks.n == AIR_MARK_IDS);
    r = air_term_row(t, 0);
    CHECK(air_term_marks(t, &r[0], mk_, 4) <= 1); /* last pair dropped: at most the first mark */
    feed(t, "\re\xcc\x81");
    r = air_term_row(t, 0);
    CHECK(air_term_marks(t, &r[0], mk_, 4) == 1 && mk_[0] == 0x301); /* interned early: still found */
    air_term_free(t);
}

static void test_basic_wrap(void)
{
    air_term *t = mk(5, 3);
    feed(t, "abcde");
    CHECK(air_term_get_cursor(t).x == 4 && air_term_get_cursor(t).y == 0); /* pending wrap */
    ROW(t, 0, "abcde");
    feed(t, "f");
    ROW(t, 1, "f    ");
    CHECK(air_term_get_cursor(t).x == 1 && air_term_get_cursor(t).y == 1);
    CHECK(air_cell_flags(at(t, 4, 0)) & AIR_CELL_WRAPPED);
    /* CR after pending wrap does not wrap */
    feed(t, "\r\nabcde\rX");
    ROW(t, 2, "Xbcde");
    /* explicit LF at the pending state moves down once only */
    air_term_free(t);
    t = mk(5, 3);
    feed(t, "abcde\nZ");
    ROW(t, 1, "    Z"); /* LF keeps column; cursor was at col 4 */
    air_term_free(t);
}

static void test_autowrap_off(void)
{
    air_term *t = mk(4, 2);
    feed(t, "\x1b[?7l");
    CHECK(!(air_term_modes(t) & AIR_MODE_AUTOWRAP));
    feed(t, "abcdef");
    ROW(t, 0, "abcf");
    CHECK(air_term_get_cursor(t).y == 0);
    feed(t, "\x1b[?7h");
    CHECK(air_term_modes(t) & AIR_MODE_AUTOWRAP);
    air_term_free(t);
}

static void test_cursor_moves(void)
{
    air_term *t = mk(10, 5);
    feed(t, "\x1b[3;4H");
    CHECK(air_term_get_cursor(t).x == 3 && air_term_get_cursor(t).y == 2);
    feed(t, "\x1b[2A");
    CHECK(air_term_get_cursor(t).y == 0);
    feed(t, "\x1b[99B");
    CHECK(air_term_get_cursor(t).y == 4);
    feed(t, "\x1b[99C");
    CHECK(air_term_get_cursor(t).x == 9);
    feed(t, "\x1b[2D");
    CHECK(air_term_get_cursor(t).x == 7);
    feed(t, "\x1b[2E");
    CHECK(air_term_get_cursor(t).x == 0 && air_term_get_cursor(t).y == 4);
    feed(t, "\x1b[2F");
    CHECK(air_term_get_cursor(t).y == 2);
    feed(t, "\x1b[5G");
    CHECK(air_term_get_cursor(t).x == 4);
    feed(t, "\x1b[5d");
    CHECK(air_term_get_cursor(t).y == 4);
    feed(t, "\x1b[2;3f");
    CHECK(air_term_get_cursor(t).x == 2 && air_term_get_cursor(t).y == 1);
    feed(t, "\x1b[H");
    CHECK(air_term_get_cursor(t).x == 0 && air_term_get_cursor(t).y == 0);
    feed(t, "\x1b[;5H"); /* empty row param */
    CHECK(air_term_get_cursor(t).x == 4 && air_term_get_cursor(t).y == 0);
    feed(t, "\x1b[0;0H"); /* 0 means 1 */
    CHECK(air_term_get_cursor(t).x == 0 && air_term_get_cursor(t).y == 0);
    /* save/restore */
    feed(t, "\x1b[3;3H\x1b[31m\x1b" "7\x1b[H\x1b[0m\x1b" "8");
    CHECK(air_term_get_cursor(t).x == 2 && air_term_get_cursor(t).y == 2);
    feed(t, "x");
    CHECK(air_cell_fg(at(t, 2, 2)) == AIR_COLOR_PALETTE(1));
    /* BS / HT */
    feed(t, "\x1b[H\t");
    CHECK(air_term_get_cursor(t).x == 8);
    feed(t, "\t");
    CHECK(air_term_get_cursor(t).x == 9);
    feed(t, "\x1b[2Z");
    CHECK(air_term_get_cursor(t).x == 0);
    feed(t, "ab\b");
    CHECK(air_term_get_cursor(t).x == 1);
    air_term_free(t);
}

static void test_erase(void)
{
    air_term *t = mk(6, 3);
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
    CHECK(air_cell_bg(at(t, 0, 0)) == AIR_COLOR_PALETTE(4) && air_cell_bg(at(t, 5, 2)) == AIR_COLOR_PALETTE(4));
    air_term_free(t);
}

static void test_insert_delete(void)
{
    air_term *t = mk(8, 4);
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
    CHECK(air_term_modes(t) & AIR_MODE_INSERT);
    feed(t, "\x1b[4l");
    air_term_free(t);
}

static void test_scroll_region(void)
{
    air_term *t = mk(4, 5);
    feed(t, "1\r\n2\r\n3\r\n4\r\n5");
    feed(t, "\x1b[2;4r"); /* region rows 2..4, cursor homes */
    CHECK(air_term_get_cursor(t).x == 0 && air_term_get_cursor(t).y == 0);
    feed(t, "\x1b[4;1H\n");
    ROW(t, 0, "1   ");
    ROW(t, 1, "3   ");
    ROW(t, 2, "4   ");
    ROW(t, 3, "    ");
    ROW(t, 4, "5   ");
    CHECK(air_term_history_lines(t) == 0); /* region not at top: no history */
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
    CHECK(air_term_get_cursor(t).y == 1);
    feed(t, "\x1b[99;1H");
    CHECK(air_term_get_cursor(t).y == 3);
    feed(t, "\x1b[6n");
    char b[64];
    resp(t, b, sizeof b);
    CHECK(strcmp(b, "\x1b[3;1R") == 0);
    feed(t, "\x1b[?6l");
    feed(t, "\x1b[r");
    CHECK(t->top == 0 && t->bot == 4);
    air_term_free(t);
}

static void test_alt_screen(void)
{
    air_term *t = mk(6, 3);
    feed(t, "main\r\nline2\x1b[2;3H");
    feed(t, "\x1b[?1049h");
    CHECK(air_term_modes(t) & AIR_MODE_ALT_SCREEN);
    ROW(t, 0, "      ");
    feed(t, "alt\r\n\r\n\r\n\r\nx"); /* scroll in alt: no history */
    CHECK(air_term_history_lines(t) == 0);
    feed(t, "\x1b[?1049l");
    CHECK(!(air_term_modes(t) & AIR_MODE_ALT_SCREEN));
    ROW(t, 0, "main  ");
    ROW(t, 1, "line2 ");
    CHECK(air_term_get_cursor(t).x == 2 && air_term_get_cursor(t).y == 1);
    feed(t, "\x1b[?47h");
    CHECK(air_term_modes(t) & AIR_MODE_ALT_SCREEN);
    feed(t, "\x1b[?47l");
    ROW(t, 0, "main  ");
    feed(t, "\x1b[?1047h\x1b[?1047l");
    ROW(t, 0, "main  ");
    air_term_free(t);
}

static void test_sgr(void)
{
    air_term *t = mk(40, 3);
    feed(t, "\x1b[1;3;4;5;7;8;9;2mA");
    CHECK(air_cell_attrs(at(t, 0, 0)) == (AIR_ATTR_BOLD | AIR_ATTR_ITALIC | AIR_ATTR_UNDERLINE | AIR_ATTR_BLINK |
                                 AIR_ATTR_INVERSE | AIR_ATTR_HIDDEN | AIR_ATTR_STRIKE | AIR_ATTR_DIM));
    feed(t, "\x1b[22;23;24;25;27;28;29mB");
    CHECK(air_cell_attrs(at(t, 1, 0)) == 0);
    feed(t, "\x1b[31;42mC");
    CHECK(air_cell_fg(at(t, 2, 0)) == AIR_COLOR_PALETTE(1) && air_cell_bg(at(t, 2, 0)) == AIR_COLOR_PALETTE(2));
    feed(t, "\x1b[91;102mD");
    CHECK(air_cell_fg(at(t, 3, 0)) == AIR_COLOR_PALETTE(9) && air_cell_bg(at(t, 3, 0)) == AIR_COLOR_PALETTE(10));
    feed(t, "\x1b[39;49mE");
    CHECK(air_cell_fg(at(t, 4, 0)) == 0 && air_cell_bg(at(t, 4, 0)) == 0);
    feed(t, "\x1b[38;5;200;48;5;17mF");
    CHECK(air_cell_fg(at(t, 5, 0)) == AIR_COLOR_PALETTE(200) && air_cell_bg(at(t, 5, 0)) == AIR_COLOR_PALETTE(17));
    feed(t, "\x1b[38;2;1;2;3;48;2;250;251;252mG");
    CHECK(air_cell_fg(at(t, 6, 0)) == AIR_COLOR_RGB(1, 2, 3) && air_cell_bg(at(t, 6, 0)) == AIR_COLOR_RGB(250, 251, 252));
    feed(t, "\x1b[38:5:99mH\x1b[48:5:100mI");
    CHECK(air_cell_fg(at(t, 7, 0)) == AIR_COLOR_PALETTE(99) && air_cell_bg(at(t, 8, 0)) == AIR_COLOR_PALETTE(100));
    feed(t, "\x1b[38:2:10:20:30mJ");
    CHECK(air_cell_fg(at(t, 9, 0)) == AIR_COLOR_RGB(10, 20, 30));
    feed(t, "\x1b[38:2::40:50:60mK"); /* with empty colour-space id */
    CHECK(air_cell_fg(at(t, 10, 0)) == AIR_COLOR_RGB(40, 50, 60));
    feed(t, "\x1b[48:2:0:7:8:9;1mL");
    CHECK(air_cell_bg(at(t, 11, 0)) == AIR_COLOR_RGB(7, 8, 9) && (air_cell_attrs(at(t, 11, 0)) & AIR_ATTR_BOLD));
    feed(t, "\x1b[mM");
    CHECK(air_cell_fg(at(t, 12, 0)) == 0 && air_cell_bg(at(t, 12, 0)) == 0 && air_cell_attrs(at(t, 12, 0)) == 0);
    /* out-of-range colours ignored; sequence still consumed */
    feed(t, "\x1b[38;5;300mN\x1b[38;2;1;2;999mO");
    CHECK(air_cell_fg(at(t, 13, 0)) == 0 && air_cell_fg(at(t, 14, 0)) == 0);
    /* underline sub-parameter */
    feed(t, "\x1b[4:3mP\x1b[4:0mQ");
    CHECK((air_cell_attrs(at(t, 15, 0)) & AIR_ATTR_UNDERLINE) && !(air_cell_attrs(at(t, 16, 0)) & AIR_ATTR_UNDERLINE));
    /* truncated extended colour does not crash and swallows the rest */
    feed(t, "\x1b[0;38;2;1mR");
    CHECK(cp(t, 17, 0) == 'R');
    air_term_free(t);
}

static void test_utf8(void)
{
    air_term *t = mk(30, 3);
    feed(t, "\xc3\xa9\xe2\x82\xac\xf0\x9f\x98\x80");
    CHECK(cp(t, 0, 0) == 0xe9 && cp(t, 1, 0) == 0x20ac && cp(t, 2, 0) == 0x1f600);
    CHECK(air_cell_flags(at(t, 2, 0)) & AIR_CELL_WIDE);
    CHECK(air_cell_flags(at(t, 3, 0)) & AIR_CELL_WIDE_SPACER);
    air_term_free(t);

    struct { const char *in; size_t len; unsigned nfffd; } bad[] = {
        {"\x80", 1, 1}, {"\xbf", 1, 1}, {"\xc0\x80", 2, 2}, {"\xc1\xbf", 2, 2},
        {"\xe0\x80\x80", 3, 3}, {"\xe0\x9f\xbf", 3, 3}, {"\xed\xa0\x80", 3, 3},
        {"\xf0\x80\x80\x80", 4, 4}, {"\xf4\x90\x80\x80", 4, 4}, {"\xf5", 1, 1}, {"\xff", 1, 1},
        {"\xe2\x82", 2, 1}, {"\xe2\x82" "A", 3, 1}, {"\xf0\x9f\x98" "A", 4, 1},
        {"\xe2" "A", 2, 1}, {"\xc3\xc3\xa9", 3, 1},
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        t = mk(30, 3);
        air_term_feed(t, (const uint8_t *)bad[i].in, bad[i].len);
        feed(t, "\x1b[c"); /* flush: truncated sequence at EOF is resolved by following ESC */
        unsigned n = 0;
        for (int x = 0; x < 30; x++) n += cp(t, x, 0) == 0xfffd;
        CHECK(n == bad[i].nfffd);
        air_term_free(t);
    }
    /* ESC mid-sequence aborts decoder, then parses normally */
    t = mk(10, 2);
    feed(t, "\xe2\x82\x1b[2CZ");
    CHECK(cp(t, 0, 0) == 0xfffd && cp(t, 3, 0) == 'Z');
    air_term_free(t);
    /* C1 bytes are text errors, not controls */
    t = mk(10, 2);
    feed(t, "\x9b" "1;2H" "\x9d" "0;x\x07");
    CHECK(cp(t, 0, 0) == 0xfffd && air_term_get_cursor(t).y == 0);
    air_term_free(t);
    /* U+0085 encoded is a C1 scalar: not printed */
    t = mk(10, 2);
    feed(t, "\xc2\x85" "a");
    CHECK(cp(t, 0, 0) == 'a');
    air_term_free(t);
}

static void test_wide(void)
{
    air_term *t = mk(6, 3);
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
    CHECK(air_cell_flags(at(t, 5, 0)) & AIR_CELL_WRAPPED);
    /* erase part of wide */
    feed(t, "\x1b[2J\x1b[1;1H\xe6\x97\xa5\x1b[1;2H\x1b[K");
    ROW(t, 0, "      ");
    /* ECH on lead */
    feed(t, "\x1b[1;1H\xe6\x97\xa5\x1b[1;1H\x1b[X");
    ROW(t, 0, "      ");
    /* DCH between halves */
    feed(t, "\x1b[1;1Hab\xe6\x97\xa5\x1b[1;4H\x1b[P");
    CHECK(!(air_cell_flags(at(t, 3, 0)) & AIR_CELL_WIDE_SPACER));
    /* ICH pushing lead to the edge */
    feed(t, "\x1b[2J\x1b[1;5H\xe6\x97\xa5\x1b[1;1H\x1b[@");
    CHECK(!(air_cell_flags(at(t, 5, 0)) & AIR_CELL_WIDE));
    /* cols == 1 cannot hold wide */
    air_term_free(t);
    t = mk(1, 2);
    feed(t, "\xe6\x97\xa5" "a");
    CHECK(cp(t, 0, 0) == 'a');
    air_term_free(t);
    /* combining mark dropped (documented M1 gap); width-0 does not move cursor */
    t = mk(5, 2);
    feed(t, "e\xcc\x81x");
    ROW(t, 0, "ex   ");
    air_term_free(t);
}

static void test_scrollback(void)
{
    air_term *t = air_term_new(5, 2, 1u << 20);
    feed(t, "a\r\nb\r\nc\r\nd");
    CHECK(air_term_history_lines(t) == 2);
    uint16_t len = 99;
    const air_cell *h = air_term_history_row(t, 0, &len);
    CHECK(h && len == 1 && air_cell_cp(&h[0]) == 'a');
    h = air_term_history_row(t, 1, &len);
    CHECK(h && len == 1 && air_cell_cp(&h[0]) == 'b');
    CHECK(air_term_history_row(t, 2, &len) == NULL && len == 0);
    feed(t, "\r\n\r\n\r\n"); /* blank lines: len 0 */
    h = air_term_history_row(t, air_term_history_lines(t) - 1, &len);
    CHECK(h && len == 0);
    feed(t, "\x1b[3J");
    CHECK(air_term_history_lines(t) == 0);
    air_term_free(t);

    /* budget eviction: each full 4-col line costs 64 bytes; ring slots cost 16 each */
    t = air_term_new(4, 2, 1024);
    for (int i = 0; i < 200; i++) {
        char b[16];
        snprintf(b, sizeof b, "%03d\r\n", i);
        feed(t, b);
    }
    size_t n = air_term_history_lines(t);
    CHECK(n > 0 && n < 100);
    CHECK(t->sb.used <= t->sb.budget);
    uint16_t l;
    const air_cell *last = air_term_history_row(t, n - 1, &l);
    CHECK(last && air_cell_cp(&last[0]) == '1' && air_cell_cp(&last[1]) == '9' && air_cell_cp(&last[2]) == '8'); /* newest retained */
    const air_cell *first = air_term_history_row(t, 0, &l);
    CHECK(first && (air_cell_cp(&first[0]) != '0' || air_cell_cp(&first[1]) != '0' || air_cell_cp(&first[2]) != '0')); /* oldest evicted */
    air_term_free(t);

    /* no scrollback */
    t = air_term_new(4, 2, 0);
    feed(t, "1\r\n2\r\n3\r\n4");
    CHECK(air_term_history_lines(t) == 0);
    air_term_free(t);
    /* tiny budget never exceeded */
    t = air_term_new(4, 2, 40);
    feed(t, "1\r\n2\r\n3\r\n4\r\nabcd\r\nabcd\r\n");
    CHECK(t->sb.used <= 40);
    air_term_free(t);
    /* long line larger than budget dropped, no crash */
    t = air_term_new(200, 2, 512);
    for (int i = 0; i < 20; i++) feed(t, "xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx\r\n");
    CHECK(t->sb.used <= 512);
    air_term_free(t);
}

/* air_cell is 12 bytes; every field round-trips without bleeding into its neighbours. */
static void test_cell_layout(void)
{
    CHECK(sizeof(air_cell) == 12);
    air_cell z;
    memset(&z, 0, sizeof z);
    CHECK(air_cell_cp(&z) == 0 && air_cell_flags(&z) == 0 && air_cell_attrs(&z) == 0 && air_cell_fg(&z) == 0 &&
          air_cell_bg(&z) == 0 && air_cell_mark_id(&z) == 0);
    air_cell m0 = air_cell_make(0, 0, 0, AIR_COLOR_DEFAULT, AIR_COLOR_DEFAULT);
    CHECK(memcmp(&m0, &z, sizeof z) == 0); /* the default blank cell is all-zero bytes */
    const uint32_t cols[] = { AIR_COLOR_DEFAULT, AIR_COLOR_PALETTE(0), AIR_COLOR_PALETTE(1), AIR_COLOR_PALETTE(255),
                              AIR_COLOR_RGB(0, 0, 0), AIR_COLOR_RGB(255, 255, 255), AIR_COLOR_RGB(1, 2, 3) };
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
                        air_cell c = air_cell_make(cp, fl, at, cols[ic], cols[ib]);
                        air_cell_set_mark_id(&c, ids[ii]);
                        if (air_cell_cp(&c) != cp || air_cell_flags(&c) != fl || air_cell_attrs(&c) != at ||
                            air_cell_fg(&c) != cols[ic] || air_cell_bg(&c) != cols[ib] || air_cell_mark_id(&c) != ids[ii])
                            bad++;
                        /* mutators touch only their own field */
                        air_cell d = c;
                        air_cell_set_flags(&d, (fl + 3) & 7u);
                        if (air_cell_flags(&d) != ((fl + 3) & 7u) || air_cell_cp(&d) != cp || air_cell_attrs(&d) != at ||
                            air_cell_fg(&d) != cols[ic] || air_cell_bg(&d) != cols[ib] || air_cell_mark_id(&d) != ids[ii])
                            bad++;
                        d = c;
                        air_cell_set_cp(&d, 'q');
                        if (air_cell_cp(&d) != 'q' || air_cell_flags(&d) != fl || air_cell_attrs(&d) != at ||
                            air_cell_fg(&d) != cols[ic] || air_cell_bg(&d) != cols[ib] || air_cell_mark_id(&d) != ids[ii])
                            bad++;
                        d = c;
                        air_cell_set_mark_id(&d, 4095u - ids[ii]);
                        if (air_cell_mark_id(&d) != 4095u - ids[ii] || air_cell_cp(&d) != cp || air_cell_flags(&d) != fl ||
                            air_cell_attrs(&d) != at || air_cell_fg(&d) != cols[ic] || air_cell_bg(&d) != cols[ib])
                            bad++;
                    }
    CHECK(bad == 0);
    /* every mark id 0..4095 round-trips */
    bad = 0;
    for (unsigned id = 0; id <= AIR_MARK_IDS; id++) {
        air_cell c = air_cell_make(0x10ffff, 7, 255, AIR_COLOR_RGB(255, 255, 255), AIR_COLOR_RGB(255, 255, 255));
        air_cell_set_mark_id(&c, id);
        if (air_cell_mark_id(&c) != id || air_cell_fg(&c) != AIR_COLOR_RGB(255, 255, 255) ||
            air_cell_bg(&c) != AIR_COLOR_RGB(255, 255, 255) || air_cell_attrs(&c) != 255 || air_cell_flags(&c) != 7)
            bad++;
    }
    CHECK(bad == 0);
}

/* Scrollback arena capacity follows the 12-byte cell: lines kept for a fixed budget go up 4/3. */
static void test_sb_retention(void)
{
    const size_t budget = 1u << 20;
    const uint16_t cols = 2000;
    air_term *t = air_term_new(cols, 2, budget);
    CHECK(t != NULL);
    if (!t) return;
    static char line[2001 + 3];
    memset(line, 'x', cols);
    memcpy(line + cols, "\r\n", 3);
    for (int i = 0; i < 400; i++) air_term_feed(t, (const uint8_t *)line, sizeof line - 1);
    size_t nmax = budget / 256u;
    size_t ccap = (budget - nmax * sizeof(air_sbline)) / sizeof(air_cell); /* the budget formula */
    CHECK(t->sb.nmax == nmax && t->sb.ccap == ccap);
    CHECK(t->sb.used == ccap * 12u + nmax * sizeof(air_sbline) && t->sb.used <= budget);
    size_t kept = air_term_history_lines(t), max12 = ccap / cols;
    size_t ccap16 = (budget - nmax * sizeof(air_sbline)) / 16u, max16 = ccap16 / cols; /* the old 16-byte cell */
    CHECK(kept <= max12 && kept + 1 >= max12);
    CHECK(kept * 3 >= max16 * 4 - 3 && max12 * 3 >= max16 * 4 - 3);
    printf("sb retention: %zu lines (16-byte cells: <= %zu)\n", kept, max16);
    air_term_free(t);
}

static void test_responses(void)
{
    air_term *t = mk(10, 5);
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
    CHECK(air_term_take_response(t, two, 2) == 2);
    CHECK(resp(t, b, sizeof b) == 6);
    /* bound: flood of queries cannot grow the queue; entries are all-or-nothing */
    for (int i = 0; i < 1000; i++) feed(t, "\x1b[5n");
    size_t total = 0, n;
    while ((n = resp(t, b, sizeof b)) > 0) total += n;
    CHECK(total <= AIR_RESP_MAX && total % 4 == 0 && total > 0);
    /* untrusted output cannot cause title/colour query echo */
    feed(t, "\x1b[21t\x1b[20t\x1b]10;?\x07\x1b]52;c;?\x07\x1bP$qm\x1b\\");
    CHECK(resp(t, b, sizeof b) == 0);
    air_term_free(t);
}

static void test_osc_title(void)
{
    air_term *t = mk(10, 3);
    bool ch;
    CHECK(strcmp(air_term_title(t, &ch), "") == 0 && !ch);
    feed(t, "\x1b]0;hello\x07");
    CHECK(strcmp(air_term_title(t, &ch), "hello") == 0 && ch);
    air_term_title(t, &ch);
    CHECK(!ch);
    feed(t, "\x1b]2;two\x1b\\ok");
    CHECK(strcmp(air_term_title(t, &ch), "two") == 0 && ch);
    CHECK(ROW_IS(t, 0, "ok        "));
    feed(t, "\x1b]2;two\x07"); /* same title: no change */
    air_term_title(t, &ch);
    CHECK(!ch);
    /* control and spoofing characters removed, invalid UTF-8 replaced */
    feed(t, "\x1b]0;a\x01" "b\x7f" "c\xc2\x85" "d\xe2\x80\xae" "e\xff" "f\x1b\\");
    CHECK(strcmp(air_term_title(t, &ch), "abcde\xef\xbf\xbd" "f") == 0);
    /* icon-only OSC 1 ignored */
    feed(t, "\x1b]1;icon\x07");
    CHECK(strcmp(air_term_title(t, &ch), "abcde\xef\xbf\xbd" "f") == 0);
    /* title capped at 256 bytes on a char boundary */
    {
        char big[1200] = "\x1b]0;";
        size_t n = 4;
        for (int i = 0; i < 300; i++) { big[n++] = (char)0xe2; big[n++] = (char)0x82; big[n++] = (char)0xac; }
        big[n++] = 7;
        air_term_feed(t, (const uint8_t *)big, n);
        const char *ti = air_term_title(t, &ch);
        CHECK(strlen(ti) == 255 && ch);
    }
    /* overflow >4 KiB: ignored, title unchanged, parser resyncs */
    {
        size_t n = 4 + 5000 + 1;
        uint8_t *big = malloc(n + 8);
        memcpy(big, "\x1b]0;", 4);
        memset(big + 4, 'A', 5000);
        big[4 + 5000] = 7;
        const char *before = strdup(air_term_title(t, &ch));
        air_term_feed(t, big, n);
        CHECK(strcmp(air_term_title(t, &ch), before) == 0 && !ch);
        feed(t, "Z");
        CHECK(cp(t, 2, 0) == 'Z');
        free(big);
        free((void *)before);
    }
    /* CAN aborts OSC */
    feed(t, "\x1b]0;nope\x18Q");
    CHECK(strcmp(air_term_title(t, &ch), "") != 0 && cp(t, 3, 0) == 'Q');
    air_term_free(t);
}

static void test_modes_and_style(void)
{
    air_term *t = mk(10, 3);
    CHECK(air_term_modes(t) & AIR_MODE_AUTOWRAP);
    CHECK(air_term_get_cursor(t).visible);
    feed(t, "\x1b[?25l");
    CHECK(!air_term_get_cursor(t).visible);
    feed(t, "\x1b[?25h");
    CHECK(air_term_get_cursor(t).visible);
    feed(t, "\x1b[?1h");
    CHECK(air_term_modes(t) & AIR_MODE_CURSOR_KEYS_APP);
    feed(t, "\x1b[?1l");
    CHECK(!(air_term_modes(t) & AIR_MODE_CURSOR_KEYS_APP));
    feed(t, "\x1b[?2004h");
    CHECK(air_term_modes(t) & AIR_MODE_BRACKETED_PASTE);
    feed(t, "\x1b[?2004l");
    CHECK(!(air_term_modes(t) & AIR_MODE_BRACKETED_PASTE));
    feed(t, "\x1b=");
    CHECK(air_term_modes(t) & AIR_MODE_KEYPAD_APP);
    feed(t, "\x1b>");
    CHECK(!(air_term_modes(t) & AIR_MODE_KEYPAD_APP));
    feed(t, "\x1b[20h\nab");
    CHECK(air_term_get_cursor(t).x == 2 && air_term_get_cursor(t).y == 1); /* LNM: LF did CR */
    feed(t, "\x1b[20l");
    static const struct { int arg; int style; bool blink; } sty[] = {
        {0, 0, true}, {1, 0, true}, {2, 0, false}, {3, 1, true}, {4, 1, false}, {5, 2, true}, {6, 2, false}};
    for (size_t i = 0; i < sizeof sty / sizeof sty[0]; i++) {
        char b[16];
        snprintf(b, sizeof b, "\x1b[%d q", sty[i].arg);
        feed(t, b);
        air_cursor c = air_term_get_cursor(t);
        CHECK(c.style == sty[i].style && c.blink == sty[i].blink);
    }
    feed(t, "\x1b[9 q");
    CHECK(air_term_get_cursor(t).style == 2);
    /* RIS */
    feed(t, "\x1b[?25l\x1b[31mxyz\x1b" "c");
    CHECK(air_term_get_cursor(t).visible && air_term_get_cursor(t).x == 0);
    CHECK(ROW_IS(t, 0, "          "));
    feed(t, "a");
    CHECK(air_cell_fg(at(t, 0, 0)) == 0);
    air_term_free(t);
}

static void test_dirty_bell(void)
{
    air_term *t = mk(5, 4);
    air_term_clear_damage(t);
    for (int y = 0; y < 4; y++) CHECK(!air_term_row_dirty(t, (uint16_t)y));
    feed(t, "\x1b[3;1Hx");
    CHECK(air_term_row_dirty(t, 2) && !air_term_row_dirty(t, 0) && !air_term_row_dirty(t, 3));
    CHECK(!air_term_row_dirty(t, 99));
    air_term_clear_damage(t);
    feed(t, "\x1b[2;1H\x1b[L");
    CHECK(air_term_row_dirty(t, 1) && air_term_row_dirty(t, 3) && !air_term_row_dirty(t, 0));
    air_term_clear_damage(t);
    CHECK(air_term_take_bell(t) == 0);
    feed(t, "\x07\x07x\x07");
    CHECK(air_term_take_bell(t) == 3 && air_term_take_bell(t) == 0);
    /* BEL inside OSC terminates, not counted */
    feed(t, "\x1b]0;t\x07");
    CHECK(air_term_take_bell(t) == 0);
    air_term_free(t);
}

static void test_resize(void)
{
    air_term *t = air_term_new(6, 4, 1u << 16);
    feed(t, "r0\r\nr1\r\nr2\r\nr3");
    CHECK(air_term_resize(t, 4, 2) == 0);
    CHECK(air_term_cols(t) == 4 && air_term_rows(t) == 2);
    ROW(t, 0, "r2  ");
    ROW(t, 1, "r3  ");
    CHECK(air_term_history_lines(t) == 2); /* top rows moved to history */
    CHECK(air_term_get_cursor(t).y == 1 && air_term_get_cursor(t).x == 2);
    CHECK(air_term_resize(t, 8, 5) == 0); /* growing pulls history back (reflow, A3) */
    ROW(t, 0, "r0      ");
    ROW(t, 1, "r1      ");
    ROW(t, 2, "r2      ");
    ROW(t, 3, "r3      ");
    ROW(t, 4, "        ");
    CHECK(air_term_history_lines(t) == 0 && air_term_get_cursor(t).y == 3);
    CHECK(air_term_row_dirty(t, 4));
    CHECK(air_term_resize(t, 0, 5) == -1);
    CHECK(air_term_resize(t, 5, 0) == -1);
    CHECK(air_term_resize(t, AIR_TERM_MAX_DIM + 1, 5) == -1);
    CHECK(air_term_cols(t) == 8 && air_term_rows(t) == 5);
    ROW(t, 0, "r0      ");
    /* scroll region reset, cursor clamped, tabs extended */
    feed(t, "\x1b[2;3r\x1b[5;8H");
    CHECK(air_term_resize(t, 3, 3) == 0);
    CHECK(t->top == 0 && t->bot == 2);
    CHECK(air_term_get_cursor(t).x < 3 && air_term_get_cursor(t).y < 3);
    CHECK(air_term_resize(t, 20, 3) == 0);
    feed(t, "\r\t\t");
    CHECK(air_term_get_cursor(t).x == 16);
    /* wide char cut by shrinking */
    air_term_free(t);
    t = mk(4, 2);
    feed(t, "ab\xe6\x97\xa5");
    CHECK(air_term_resize(t, 3, 2) == 0);
    CHECK(!(air_cell_flags(at(t, 2, 0)) & AIR_CELL_WIDE));
    /* resize while in alt screen */
    feed(t, "\x1b[?1049h");
    CHECK(air_term_resize(t, 5, 3) == 0);
    feed(t, "\x1b[?1049l");
    CHECK(air_term_get_cursor(t).y < 3);
    /* shrink while pending wrap */
    feed(t, "\x1b[2J\x1b[Habcde");
    CHECK(air_term_resize(t, 2, 2) == 0);
    feed(t, "z");
    air_term_free(t);
    /* invalid construction */
    CHECK(air_term_new(0, 1, 0) == NULL);
    CHECK(air_term_new(1, 0, 0) == NULL);
    CHECK(air_term_new(AIR_TERM_MAX_DIM + 1, 1, 0) == NULL);
    t = air_term_new(AIR_TERM_MAX_DIM, AIR_TERM_MAX_DIM, 0); /* 256 MiB x2: may fail on small hosts */
    air_term_free(t);
    t = air_term_new(1, 1, 100);
    feed(t, "abc\r\n\r\n\x1b[2J");
    air_term_free(t);
}

static void test_robustness(void)
{
    air_term *t = mk(20, 3);
    /* >32 params: ignored, parser resyncs */
    feed(t, "\x1b[1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1mA");
    CHECK(cp(t, 0, 0) == 'A' && air_cell_attrs(at(t, 0, 0)) == 0);
    CHECK(t->unsup.count > 0);
    /* CAN/SUB cancel */
    feed(t, "\x1b[3\x18" "B\x1b[3\x1a" "C");
    CHECK(cp(t, 1, 0) == 'B' && cp(t, 2, 0) == 'C');
    /* ESC inside CSI restarts */
    feed(t, "\x1b[3\x1b[1mD");
    CHECK(cp(t, 3, 0) == 'D' && (air_cell_attrs(at(t, 3, 0)) & AIR_ATTR_BOLD));
    /* C0 executes inside CSI without aborting */
    feed(t, "\x1b[1\r;3Hx");
    CHECK(air_term_get_cursor(t).x >= 1);
    /* private marker mid-sequence -> ignored */
    uint64_t c0 = t->unsup.count;
    feed(t, "\x1b[1?hE");
    CHECK(cp(t, 4, 0) != 0 || air_term_get_cursor(t).x > 0);
    (void)c0;
    /* DCS / APC / SOS / PM consumed and ignored until ST */
    feed(t, "\x1b[2J\x1b[H\x1bPq#0;2;0;0;0~~~\x1b\\a");
    CHECK(cp(t, 0, 0) == 'a');
    feed(t, "\x1b_Gsomething\x1b\\b\x1bXjunk\x1b\\c\x1b^junk\x1b\\d");
    CHECK(ROW_IS(t, 0, "abcd                "));
    /* too many intermediates / unknown ESC recorded, no state change */
    uint64_t before = t->unsup.count;
    feed(t, "\x1b(0\x1b#8\x1b[?9999h\x1b[?1005h\x1b[>5u\x1b[42p");
    CHECK(t->unsup.count >= before + 5);
    CHECK(ROW_IS(t, 0, "abcd                "));
    /* unsupported sequences never respond */
    char b[64];
    CHECK(resp(t, b, sizeof b) == 0);
    /* huge numeric parameters clamp */
    feed(t, "\x1b[99999999999999999999;99999999999999999999H");
    CHECK(air_term_get_cursor(t).x == 19 && air_term_get_cursor(t).y == 2);
    feed(t, "\x1b[99999999999@\x1b[99999999999P\x1b[99999999999L\x1b[99999999999M\x1b[99999999999S"
            "\x1b[99999999999T\x1b[99999999999X");
    /* lone ST and stray bytes */
    feed(t, "\x1b\\\x1b\\\x7f\x00 z");
    /* tab stops */
    feed(t, "\x1b[2J\x1b[H\x1b[3g\x1b[1;5H\x1bH\r\tX");
    CHECK(cp(t, 4, 0) == 'X');
    air_term_free(t);
}

/* ---- split equivalence ---- */

static size_t snapshot(air_term *t, uint8_t *out, size_t cap)
{
    size_t n = 0;
#define PUT(p, len)                                  \
    do {                                             \
        if (n + (len) > cap) abort();                \
        memcpy(out + n, (p), (len));                 \
        n += (len);                                  \
    } while (0)
    uint16_t cols = air_term_cols(t), rows = air_term_rows(t);
    PUT(&cols, 2);
    PUT(&rows, 2);
    for (uint16_t y = 0; y < rows; y++) PUT(air_term_row(t, y), (size_t)cols * sizeof(air_cell));
    air_cursor c = air_term_get_cursor(t);
    PUT(&c, sizeof c);
    uint32_t m = air_term_modes(t);
    PUT(&m, 4);
    size_t hl = air_term_history_lines(t);
    PUT(&hl, sizeof hl);
    for (size_t i = 0; i < hl; i++) {
        uint16_t len;
        const air_cell *r = air_term_history_row(t, i, &len);
        PUT(&len, 2);
        PUT(r, (size_t)len * sizeof(air_cell));
    }
    uint8_t rb[AIR_RESP_MAX];
    size_t rn = air_term_take_response(t, rb, sizeof rb);
    PUT(&rn, sizeof rn);
    PUT(rb, rn);
    bool ch;
    const char *title = air_term_title(t, &ch);
    PUT(title, strlen(title) + 1);
    PUT(&ch, 1);
    unsigned bell = air_term_take_bell(t);
    PUT(&bell, sizeof bell);
    PUT(&t->unsup.count, sizeof t->unsup.count);
    for (uint16_t y = 0; y < rows; y++) { uint8_t d = air_term_row_dirty(t, y); PUT(&d, 1); }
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
    air_term *t1 = air_term_new(cols, rows, 4096), *t2 = air_term_new(cols, rows, 4096);
    air_term_feed(t1, in, len);
    size_t i = 0;
    while (i < len) {
        size_t n = mode == 0 ? 1 : 1 + rnd() % 7;
        if (n > len - i) n = len - i;
        air_term_feed(t2, in + i, n);
        i += n;
    }
    size_t na = snapshot(t1, a, sizeof a), nb = snapshot(t2, b, sizeof b);
    CHECK(na == nb && memcmp(a, b, na) == 0);
    air_term_free(t1);
    air_term_free(t2);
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
        air_term *t = mk(10, 2);
        air_term_feed(t, (const uint8_t *)s, k);
        air_term_feed(t, (const uint8_t *)s + k, sizeof s - 1 - k);
        CHECK(cp(t, 0, 0) == 0x1f600 && cp(t, 2, 0) == 0x65e5 && cp(t, 4, 0) == 'z');
        CHECK(air_cell_fg(at(t, 2, 0)) == AIR_COLOR_RGB(9, 8, 7));
        bool ch;
        CHECK(strcmp(air_term_title(t, &ch), "\xc3\xa9t") == 0);
        air_term_free(t);
    }
}

static void test_dec_graphics(void)
{
    air_term *t = mk(10, 3);
    feed(t, "\x1b(0lqk\x1b(Bq");          /* G0 = DEC graphics, then back to ASCII */
    CHECK(cp(t, 0, 0) == 0x250c && cp(t, 1, 0) == 0x2500 && cp(t, 2, 0) == 0x2510);
    CHECK(cp(t, 3, 0) == 'q');
    feed(t, "\r\n\x1b)0a\x0ex\x0fx");     /* G1 = graphics via SO/SI */
    CHECK(cp(t, 0, 1) == 'a' && cp(t, 1, 1) == 0x2502 && cp(t, 2, 1) == 'x');
    feed(t, "\x1b(0\x1b" "7\x1b(B\x1b" "8j");  /* DECSC/DECRC keep the charset */
    CHECK(cp(t, 3, 1) == 0x2518);
    feed(t, "\x1b" "cj");                   /* RIS resets to ASCII */
    CHECK(cp(t, 0, 0) == 'j');
    air_term_free(t);
}

#include "hostile.inc"

/* A3: mouse/focus/sync/alt-scroll modes: exclusivity, DECRQM, defaults, RIS. */
static void test_mouse_modes(void)
{
    air_term *t = mk(20, 5);
    char b[256];
    uint32_t m = air_term_modes(t);
    CHECK((m & AIR_MODE_MOUSE_TRACKING) == 0 && (m & AIR_MODE_ALT_SCROLL));
    feed(t, "\x1b[?1000h\x1b[?1003h");
    m = air_term_modes(t);
    CHECK((m & AIR_MODE_MOUSE_TRACKING) == AIR_MODE_MOUSE_MOTION); /* one tracking mode at a time */
    feed(t, "\x1b[?1000l"); /* resetting a mode that is not active changes nothing */
    CHECK((air_term_modes(t) & AIR_MODE_MOUSE_TRACKING) == AIR_MODE_MOUSE_MOTION);
    feed(t, "\x1b[?1003l");
    CHECK((air_term_modes(t) & AIR_MODE_MOUSE_TRACKING) == 0);
    feed(t, "\x1b[?1006h\x1b[?1016h");
    m = air_term_modes(t);
    CHECK((m & AIR_MODE_MOUSE_SGR_PIXELS) && !(m & AIR_MODE_MOUSE_SGR));
    feed(t, "\x1b[?1002h\x1b[?1004h\x1b[?2026h\x1b[?1007l");
    feed(t, "\x1b[?1002$p\x1b[?1000$p\x1b[?1016$p\x1b[?1006$p\x1b[?1004$p\x1b[?2026$p\x1b[?1007$p\x1b[?9$p");
    resp(t, b, sizeof b);
    CHECK(strcmp(b, "\x1b[?1002;1$y\x1b[?1000;2$y\x1b[?1016;1$y\x1b[?1006;2$y\x1b[?1004;1$y\x1b[?2026;1$y\x1b[?1007;2$y\x1b[?9;2$y") == 0);
    feed(t, "\x1b" "c"); /* RIS */
    m = air_term_modes(t);
    CHECK((m & (AIR_MODE_MOUSE_TRACKING | AIR_MODE_MOUSE_SGR_PIXELS | AIR_MODE_FOCUS_EVENTS | AIR_MODE_SYNC_OUTPUT)) == 0);
    CHECK(m & AIR_MODE_ALT_SCROLL);
    air_term_free(t);
}

/* A3: OSC 52 clipboard write: decode, refusals, heap growth beyond AIR_OSC_MAX, cap, splits. */
/* Differential: air_grid_print_text (ground-state UTF-8/ASCII fast path) must leave exactly the
 * state the byte-at-a-time decoder leaves, for any input and any chunking. */
static bool same_term(const air_term *a, const air_term *b)
{
    air_cursor ca = air_term_get_cursor(a), cb = air_term_get_cursor(b);
    if (memcmp(&ca, &cb, sizeof ca) || a->pending_wrap != b->pending_wrap) return false;
    for (uint16_t y = 0; y < a->rows; y++)
        if (memcmp(air_term_row((air_term *)a, y), air_term_row((air_term *)b, y), a->cols * sizeof(air_cell))) return false;
    size_t h = air_term_history_lines(a);
    if (h != air_term_history_lines(b)) return false;
    for (size_t i = 0; i < h; i++) {
        uint16_t la, lb;
        const air_cell *ra = air_term_history_row(a, i, &la), *rb = air_term_history_row(b, i, &lb);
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
        air_term *a = mk(31, 6), *b = mk(31, 6);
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
            air_test_no_text_fastpath = false;
            air_term_feed(a, (const uint8_t *)buf + off, k);
            air_test_no_text_fastpath = true;
            air_term_feed(b, (const uint8_t *)buf + off, k);
            air_test_no_text_fastpath = false;
            off += k;
        }
        CHECK(same_term(a, b));
        air_term_free(a);
        air_term_free(b);
    }
}

#define AIR_TEST_OSC7_BIG 2000
static void test_osc7(void)
{
    air_term *t = mk(20, 5);
    const char *host;
    CHECK(air_term_cwd(t, &host)[0] == 0 && host[0] == 0); /* nothing reported */
    feed(t, "\x1b]7;file://box/home/u/My%20Dir\x07");
    CHECK(!strcmp(air_term_cwd(t, &host), "/home/u/My Dir") && !strcmp(host, "box"));
    feed(t, "\x1b]7;file:///tmp/%C3%A9\x1b\\"); /* empty host, UTF-8 escapes */
    CHECK(!strcmp(air_term_cwd(t, &host), "/tmp/\xc3\xa9") && host[0] == 0);
    /* Rejected, value kept: other scheme, no path, bad escape, NUL, control char, short escape. */
    feed(t, "\x1b]7;http://x/a\x07\x1b]7;file://box\x07\x1b]7;file:///a%zz\x07\x1b]7;file:///a%00b\x07"
            "\x1b]7;file:///a%0ab\x07\x1b]7;file:///a%4\x07\x1b]7;file://b x/a\x07"); /* DEL is dropped by the parser */
    CHECK(!strcmp(air_term_cwd(t, &host), "/tmp/\xc3\xa9") && host[0] == 0);
    char big[AIR_TEST_OSC7_BIG];
    int k = snprintf(big, sizeof big, "\x1b]7;file:///");
    while (k < (int)sizeof big - 2) big[k++] = 'a'; /* path longer than the 1024-byte limit */
    big[k++] = '\x07';
    big[k] = 0;
    feed(t, big);
    CHECK(!strcmp(air_term_cwd(t, NULL), "/tmp/\xc3\xa9"));
    char b[16];
    CHECK(resp(t, b, sizeof b) == 0);
    air_term_free(t);
}

static void test_osc52(void)
{
    air_term *t = mk(20, 5);
    size_t n;
    uint8_t *c;
    feed(t, "\x1b]52;c;aGVsbG8=\x07");
    c = air_term_take_clipboard(t, &n);
    CHECK(c && n == 5 && memcmp(c, "hello", 5) == 0);
    free(c);
    CHECK(air_term_take_clipboard(t, &n) == NULL && n == 0); /* taken once */
    feed(t, "\x1b]52;;aGk\x1b\\"); /* empty Pc = default selection; unpadded */
    c = air_term_take_clipboard(t, &n);
    CHECK(c && n == 2 && memcmp(c, "hi", 2) == 0);
    free(c);
    char b[64];
    feed(t, "\x1b]52;c;?\x07\x1b]52;p;aGk=\x07\x1b]52;c;a$b=\x07\x1b]52;c;\x07\x1b]52;c;aG=k\x07");
    CHECK(air_term_take_clipboard(t, &n) == NULL); /* read, primary-only, bad, empty, data after pad */
    CHECK(resp(t, b, sizeof b) == 0);                /* a read request is never answered */
    /* 600 KiB payload: beyond the inline buffer, fed in odd-sized pieces. */
    size_t raw = 600u << 10, enc = (raw + 2) / 3 * 4;
    uint8_t *src = malloc(raw);
    char *seq = malloc(enc + 16);
    for (size_t i = 0; i < raw; i++) src[i] = (uint8_t)(i * 7 + 3);
    static const char al[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t k = (size_t)sprintf(seq, "\x1b]52;c;");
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
        air_term_feed(t, (const uint8_t *)seq + off, step);
        off += step;
    }
    c = air_term_take_clipboard(t, &n);
    CHECK(c && n == raw && memcmp(c, src, raw) == 0);
    free(c);
    CHECK(t->p.osc_ext == NULL); /* heap buffer released at the terminator */
    /* Over the cap: dropped, parser recovers. Other long OSCs never use the heap. */
    feed(t, "\x1b]52;c;");
    char *junk = malloc(1u << 20);
    memset(junk, 'A', 1u << 20);
    for (int i = 0; i < 5; i++) air_term_feed(t, (const uint8_t *)junk, 1u << 20);
    feed(t, "\x07");
    CHECK(air_term_take_clipboard(t, &n) == NULL && t->p.osc_ext == NULL);
    feed(t, "\x1b]2;");
    air_term_feed(t, (const uint8_t *)junk, 8192);
    CHECK(t->p.osc_ext == NULL);
    feed(t, "\x18" "\x1b[2J\x1b[Hok");
    CHECK(cp(t, 0, 0) == 'o');
    /* Cancelled mid-payload (CAN) frees the heap buffer too; a pending clip is freed by term_free. */
    feed(t, "\x1b]52;c;");
    air_term_feed(t, (const uint8_t *)junk, 8192);
    CHECK(t->p.osc_ext != NULL);
    feed(t, "\x18");
    CHECK(t->p.osc_ext == NULL);
    feed(t, "\x1b]52;c;aGk=\x07\x1b]52;c;");
    air_term_feed(t, (const uint8_t *)junk, 8192); /* freed by air_term_free mid-sequence */
    free(junk);
    free(seq);
    free(src);
    air_term_free(t);
}

/* terminfo support: DECSTR soft reset, att610 blink (?12), DECCOLM/DECSCLM reset no-ops. */
static void test_soft_reset(void)
{
    air_term *t = mk(20, 5);
    char b[128];
    feed(t, "AB\x1b[4h\x1b[?6h\x1b[?1h\x1b[?7l\x1b[?25l\x1b[1;31m\x1b[2;4r\x1b(0\x1b[?2004h\x1b[?1002h");
    feed(t, "\x1b[!p");
    uint32_t m = air_term_modes(t);
    CHECK(!(m & (AIR_MODE_INSERT | AIR_MODE_ORIGIN | AIR_MODE_CURSOR_KEYS_APP)));
    CHECK((m & AIR_MODE_AUTOWRAP) && (m & AIR_MODE_CURSOR_VISIBLE));
    CHECK((m & AIR_MODE_BRACKETED_PASTE) && (m & AIR_MODE_MOUSE_DRAG)); /* kept */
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
    air_term_free(t);
}

int main(void)
{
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
    printf("%d checks, %d failures\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
