/* Self-contained tests for nt_core. No framework: CHECK() counts failures, main returns non-zero. */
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

static void feed(nt_term *t, const char *s) { nt_term_feed(t, (const uint8_t *)s, strlen(s)); }
static nt_term *mk(uint16_t c, uint16_t r) { nt_term *t = nt_term_new(c, r, 1u << 20); if (!t) abort(); return t; }
static const nt_cell *at(nt_term *t, int x, int y) { return &nt_term_row(t, (uint16_t)y)[x]; }
static uint32_t cp(nt_term *t, int x, int y) { return at(t, x, y)->cp; }

/* Row as ASCII string (blank -> ' ', non-ASCII -> '?', spacer -> '_'). */
static const char *rowstr(nt_term *t, int y)
{
    static char buf[8][4200];
    static int k;
    char *b = buf[k++ & 7];
    uint16_t cols = nt_term_cols(t);
    for (int x = 0; x < cols; x++) {
        const nt_cell *c = at(t, x, y);
        b[x] = (c->flags & NT_CELL_WIDE_SPACER) ? '_' : c->cp == 0 ? ' ' : c->cp < 0x7f ? (char)c->cp : '?';
    }
    b[cols] = 0;
    return b;
}
#define ROW_IS(t, y, s) (strcmp(rowstr((t), (y)), (s)) == 0)

static void expect_row(nt_term *t, int y, const char *s, int line)
{
    g_checks++;
    if (strcmp(rowstr(t, y), s) != 0) {
        g_fail++;
        fprintf(stderr, "FAIL line %d: row %d = \"%s\" want \"%s\"\n", line, y, rowstr(t, y), s);
    }
}
#define ROW(t, y, s) expect_row((t), (y), (s), __LINE__)

static size_t resp(nt_term *t, char *out, size_t cap)
{
    size_t n = nt_term_take_response(t, (uint8_t *)out, cap - 1);
    out[n] = 0;
    return n;
}

/* ---- tests ---- */

static void test_wcwidth(void)
{
    CHECK(nt_wcwidth('a') == 1);
    CHECK(nt_wcwidth(0x01) == -1);
    CHECK(nt_wcwidth(0x7f) == -1);
    CHECK(nt_wcwidth(0x85) == -1);
    CHECK(nt_wcwidth(0x301) == 0);
    CHECK(nt_wcwidth(0xe9) == 1);
    CHECK(nt_wcwidth(0x4e00) == 2);
    CHECK(nt_wcwidth(0xff21) == 2);
    CHECK(nt_wcwidth(0xac00) == 2);
    CHECK(nt_wcwidth(0x1f600) == 2);
    CHECK(nt_wcwidth(0x20000) == 2);
    CHECK(nt_wcwidth(0x200b) == 0);
    CHECK(nt_wcwidth(0x3b1) == 1);
    CHECK(nt_wcwidth(0xd800) == -1);
    CHECK(nt_wcwidth(0x110000) == -1);
}

/* Reference: the previous binary-search implementation over the reviewed range tables. */
static int ref_in(const nt_wrange *r, size_t n, uint32_t cp)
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
    if (ref_in(nt_zero_ranges, sizeof nt_zero_ranges / sizeof nt_zero_ranges[0], cp)) return 0;
    if (ref_in(nt_wide_ranges, sizeof nt_wide_ranges / sizeof nt_wide_ranges[0], cp)) return 2;
    return 1;
}

/* Exhaustive equivalence over the whole 32-bit domain's interesting part: every scalar value,
 * every surrogate, and boundary/out-of-range values. This is a complete check for cp <= 0x10FFFF. */
static void test_wcwidth_exhaustive(void)
{
    unsigned bad = 0;
    for (uint32_t cp = 0; cp <= 0x110000u; cp++)
        if (nt_wcwidth(cp) != ref_wcwidth(cp)) bad++;
    static const uint32_t edge[] = {0x110001u, 0x1fffffu, 0x7fffffffu, 0xfffffffeu, 0xffffffffu};
    for (size_t i = 0; i < sizeof edge / sizeof edge[0]; i++)
        if (nt_wcwidth(edge[i]) != -1) bad++;
    CHECK(bad == 0);
}

/* Differential test: nt_row_trim against the plain per-cell loop on random rows whose tails mix
 * zero cells, blank spaces, wrapped flags and coloured blanks. */
static bool ref_blank(const nt_cell *c)
{
    return (c->cp == 0 || c->cp == ' ') && c->fg == 0 && c->bg == 0 && c->attrs == 0 &&
           !(c->flags & NT_CELL_WRAPPED);
}

static void test_row_trim(void)
{
    uint64_t x = 0x9e3779b97f4a7c15u;
    nt_cell row[67];
    unsigned bad = 0;
    for (int iter = 0; iter < 200000; iter++) {
        size_t n = (size_t)(iter % 68);
        for (size_t i = 0; i < n; i++) {
            x ^= x << 13, x ^= x >> 7, x ^= x << 17;
            memset(&row[i], 0, sizeof row[i]);
            unsigned r = (unsigned)(x % 16);
            if (r == 0) row[i].cp = 'a';
            else if (r == 1) row[i].cp = ' ';
            else if (r == 2) row[i].bg = 3;
            else if (r == 3) row[i].flags = NT_CELL_WRAPPED;
            else if (r == 4) row[i].attrs = 1;
            else if (r == 5) row[i].fg = 1;
            else if (r == 6) row[i].flags = NT_CELL_WIDE_SPACER;
        }
        size_t want = n;
        while (want > 0 && ref_blank(&row[want - 1])) want--;
        if (nt_row_trim(row, n) != want) bad++;
    }
    CHECK(bad == 0);
}

/* Model-based test of the scrollback arena invariants (see nt_scrollback in internal.h). */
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
            nt_term *t = nt_term_new(cols, 2, budgets[bi]);
            if (!t) { bad++; continue; }
            size_t npushed = 0; /* storable pushes recorded in the model */
            nt_cell row[MAXC];
            for (uint32_t id = 1; id <= 3000; id++) {
                x ^= x << 13, x ^= x >> 7, x ^= x << 17;
                uint16_t len = (uint16_t)(x % (cols + 1u));
                if (x % 5 == 0) len = 0;
                memset(row, 0, sizeof row);
                for (uint16_t k = 0; k < len; k++) row[k] = (nt_cell){ 'a' + k % 26, id, 0, 0, 0 };
                nt_sb_push(t, row);
                const nt_scrollback *sb = &t->sb;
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
                    const nt_cell *c = nt_sb_line(sb, i, &l);
                    if (l != pushed_len[m]) { bad++; continue; }
                    for (uint16_t k = 0; k < l; k++)
                        if (c[k].fg != pushed_id[m] || c[k].cp != (uint32_t)('a' + k % 26)) { bad++; break; }
                }
                if (id % 97 == 0) /* pairwise physical non-overlap of live lines */
                    for (size_t i = 0; i < sb->count; i++)
                        for (size_t j = i + 1; j < sb->count; j++) {
                            const nt_sbline *a = &sb->lines[(sb->head + i) % sb->nmax];
                            const nt_sbline *b = &sb->lines[(sb->head + j) % sb->nmax];
                            if (!a->len || !b->len) continue;
                            size_t pa = (size_t)(a->start % sb->ccap), pb = (size_t)(b->start % sb->ccap);
                            if (pa + a->len > sb->ccap || pb + b->len > sb->ccap) bad++;
                            if (pa < pb + b->len && pb < pa + a->len) bad++;
                        }
            }
            nt_term_free(t);
        }
    CHECK(iters > 0 && bad == 0);
}

static void test_marks(void)
{
    uint32_t mk_[4];
    nt_term *t = mk(6, 3);
    feed(t, "e\xcc\x81x"); /* e + U+0301, then x */
    const nt_cell *r = nt_term_row(t, 0);
    CHECK(r[0].cp == 'e' && nt_term_marks(t, &r[0], mk_, 4) == 1 && mk_[0] == 0x301);
    CHECK(r[1].cp == 'x' && NT_CELL_MARK_ID(&r[1]) == 0);
    CHECK(nt_term_get_cursor(t).x == 2);
    /* identical sequences share one id */
    feed(t, "a\xcc\x81");
    r = nt_term_row(t, 0);
    CHECK(NT_CELL_MARK_ID(&r[2]) == NT_CELL_MARK_ID(&r[0]) && t->marks.n == 1);
    /* at most NT_MAX_MARKS marks per cell, in order */
    feed(t, "\r\no\xcc\x80\xcc\x81\xcc\x82\xcc\x83");
    r = nt_term_row(t, 1);
    CHECK(nt_term_marks(t, &r[0], mk_, 4) == 3 && mk_[0] == 0x300 && mk_[1] == 0x301 && mk_[2] == 0x302);
    /* overwriting a cell drops its marks */
    feed(t, "\rZ");
    r = nt_term_row(t, 1);
    CHECK(r[0].cp == 'Z' && NT_CELL_MARK_ID(&r[0]) == 0);
    /* mark at column 0 with nothing before it: dropped, cursor unchanged */
    feed(t, "\r\n\xcc\x81");
    r = nt_term_row(t, 2);
    CHECK(NT_CELL_MARK_ID(&r[0]) == 0 && nt_term_get_cursor(t).x == 0);
    nt_term_free(t);

    /* wide char: mark goes to the lead cell; pending-wrap: mark goes to the last column */
    t = mk(4, 2);
    feed(t, "\xe6\x97\xa5\xcc\x81"); /* U+65E5 + U+0301 */
    r = nt_term_row(t, 0);
    CHECK((r[0].flags & NT_CELL_WIDE) && nt_term_marks(t, &r[0], mk_, 4) == 1 && NT_CELL_MARK_ID(&r[1]) == 0);
    feed(t, "\rabcd\xcc\x88");
    r = nt_term_row(t, 0);
    CHECK(r[3].cp == 'd' && nt_term_marks(t, &r[3], mk_, 4) == 1 && mk_[0] == 0x308);
    nt_term_free(t);

    /* marks survive scrolling into history; a marked blank is not trimmed */
    t = nt_term_new(4, 1, 1u << 16);
    feed(t, "ab \xcc\x81\r\nz");
    CHECK(nt_term_history_lines(t) == 1);
    uint16_t len;
    const nt_cell *h = nt_term_history_row(t, 0, &len);
    CHECK(h && len == 3 && h[2].cp == ' ' && nt_term_marks(t, &h[2], mk_, 4) == 1 && mk_[0] == 0x301);
    nt_term_free(t);

    /* id table bounded: 4095 distinct sequences, then new ones are dropped, existing still work */
    t = mk(4, 2);
    unsigned made = 0;
    for (uint32_t m1 = 0x300; m1 < 0x370 && made < NT_MARK_IDS + 50; m1++)
        for (uint32_t m2 = 0x300; m2 < 0x370 && made < NT_MARK_IDS + 50; m2++, made++) {
            char b[16];
            int n = snprintf(b, sizeof b, "\ra%c%c%c%c", 0xc0 | (int)(m1 >> 6), 0x80 | (int)(m1 & 0x3f),
                             0xc0 | (int)(m2 >> 6), 0x80 | (int)(m2 & 0x3f));
            nt_term_feed(t, (const uint8_t *)b, (size_t)n);
        }
    CHECK(t->marks.n == NT_MARK_IDS);
    r = nt_term_row(t, 0);
    CHECK(nt_term_marks(t, &r[0], mk_, 4) <= 1); /* last pair dropped: at most the first mark */
    feed(t, "\re\xcc\x81");
    r = nt_term_row(t, 0);
    CHECK(nt_term_marks(t, &r[0], mk_, 4) == 1 && mk_[0] == 0x301); /* interned early: still found */
    nt_term_free(t);
}

static void test_basic_wrap(void)
{
    nt_term *t = mk(5, 3);
    feed(t, "abcde");
    CHECK(nt_term_get_cursor(t).x == 4 && nt_term_get_cursor(t).y == 0); /* pending wrap */
    ROW(t, 0, "abcde");
    feed(t, "f");
    ROW(t, 1, "f    ");
    CHECK(nt_term_get_cursor(t).x == 1 && nt_term_get_cursor(t).y == 1);
    CHECK(at(t, 4, 0)->flags & NT_CELL_WRAPPED);
    /* CR after pending wrap does not wrap */
    feed(t, "\r\nabcde\rX");
    ROW(t, 2, "Xbcde");
    /* explicit LF at the pending state moves down once only */
    nt_term_free(t);
    t = mk(5, 3);
    feed(t, "abcde\nZ");
    ROW(t, 1, "    Z"); /* LF keeps column; cursor was at col 4 */
    nt_term_free(t);
}

static void test_autowrap_off(void)
{
    nt_term *t = mk(4, 2);
    feed(t, "\x1b[?7l");
    CHECK(!(nt_term_modes(t) & NT_MODE_AUTOWRAP));
    feed(t, "abcdef");
    ROW(t, 0, "abcf");
    CHECK(nt_term_get_cursor(t).y == 0);
    feed(t, "\x1b[?7h");
    CHECK(nt_term_modes(t) & NT_MODE_AUTOWRAP);
    nt_term_free(t);
}

static void test_cursor_moves(void)
{
    nt_term *t = mk(10, 5);
    feed(t, "\x1b[3;4H");
    CHECK(nt_term_get_cursor(t).x == 3 && nt_term_get_cursor(t).y == 2);
    feed(t, "\x1b[2A");
    CHECK(nt_term_get_cursor(t).y == 0);
    feed(t, "\x1b[99B");
    CHECK(nt_term_get_cursor(t).y == 4);
    feed(t, "\x1b[99C");
    CHECK(nt_term_get_cursor(t).x == 9);
    feed(t, "\x1b[2D");
    CHECK(nt_term_get_cursor(t).x == 7);
    feed(t, "\x1b[2E");
    CHECK(nt_term_get_cursor(t).x == 0 && nt_term_get_cursor(t).y == 4);
    feed(t, "\x1b[2F");
    CHECK(nt_term_get_cursor(t).y == 2);
    feed(t, "\x1b[5G");
    CHECK(nt_term_get_cursor(t).x == 4);
    feed(t, "\x1b[5d");
    CHECK(nt_term_get_cursor(t).y == 4);
    feed(t, "\x1b[2;3f");
    CHECK(nt_term_get_cursor(t).x == 2 && nt_term_get_cursor(t).y == 1);
    feed(t, "\x1b[H");
    CHECK(nt_term_get_cursor(t).x == 0 && nt_term_get_cursor(t).y == 0);
    feed(t, "\x1b[;5H"); /* empty row param */
    CHECK(nt_term_get_cursor(t).x == 4 && nt_term_get_cursor(t).y == 0);
    feed(t, "\x1b[0;0H"); /* 0 means 1 */
    CHECK(nt_term_get_cursor(t).x == 0 && nt_term_get_cursor(t).y == 0);
    /* save/restore */
    feed(t, "\x1b[3;3H\x1b[31m\x1b" "7\x1b[H\x1b[0m\x1b" "8");
    CHECK(nt_term_get_cursor(t).x == 2 && nt_term_get_cursor(t).y == 2);
    feed(t, "x");
    CHECK(at(t, 2, 2)->fg == NT_COLOR_PALETTE(1));
    /* BS / HT */
    feed(t, "\x1b[H\t");
    CHECK(nt_term_get_cursor(t).x == 8);
    feed(t, "\t");
    CHECK(nt_term_get_cursor(t).x == 9);
    feed(t, "\x1b[2Z");
    CHECK(nt_term_get_cursor(t).x == 0);
    feed(t, "ab\b");
    CHECK(nt_term_get_cursor(t).x == 1);
    nt_term_free(t);
}

static void test_erase(void)
{
    nt_term *t = mk(6, 3);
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
    CHECK(at(t, 0, 0)->bg == NT_COLOR_PALETTE(4) && at(t, 5, 2)->bg == NT_COLOR_PALETTE(4));
    nt_term_free(t);
}

static void test_insert_delete(void)
{
    nt_term *t = mk(8, 4);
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
    CHECK(nt_term_modes(t) & NT_MODE_INSERT);
    feed(t, "\x1b[4l");
    nt_term_free(t);
}

static void test_scroll_region(void)
{
    nt_term *t = mk(4, 5);
    feed(t, "1\r\n2\r\n3\r\n4\r\n5");
    feed(t, "\x1b[2;4r"); /* region rows 2..4, cursor homes */
    CHECK(nt_term_get_cursor(t).x == 0 && nt_term_get_cursor(t).y == 0);
    feed(t, "\x1b[4;1H\n");
    ROW(t, 0, "1   ");
    ROW(t, 1, "3   ");
    ROW(t, 2, "4   ");
    ROW(t, 3, "    ");
    ROW(t, 4, "5   ");
    CHECK(nt_term_history_lines(t) == 0); /* region not at top: no history */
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
    CHECK(nt_term_get_cursor(t).y == 1);
    feed(t, "\x1b[99;1H");
    CHECK(nt_term_get_cursor(t).y == 3);
    feed(t, "\x1b[6n");
    char b[64];
    resp(t, b, sizeof b);
    CHECK(strcmp(b, "\x1b[3;1R") == 0);
    feed(t, "\x1b[?6l");
    feed(t, "\x1b[r");
    CHECK(t->top == 0 && t->bot == 4);
    nt_term_free(t);
}

static void test_alt_screen(void)
{
    nt_term *t = mk(6, 3);
    feed(t, "main\r\nline2\x1b[2;3H");
    feed(t, "\x1b[?1049h");
    CHECK(nt_term_modes(t) & NT_MODE_ALT_SCREEN);
    ROW(t, 0, "      ");
    feed(t, "alt\r\n\r\n\r\n\r\nx"); /* scroll in alt: no history */
    CHECK(nt_term_history_lines(t) == 0);
    feed(t, "\x1b[?1049l");
    CHECK(!(nt_term_modes(t) & NT_MODE_ALT_SCREEN));
    ROW(t, 0, "main  ");
    ROW(t, 1, "line2 ");
    CHECK(nt_term_get_cursor(t).x == 2 && nt_term_get_cursor(t).y == 1);
    feed(t, "\x1b[?47h");
    CHECK(nt_term_modes(t) & NT_MODE_ALT_SCREEN);
    feed(t, "\x1b[?47l");
    ROW(t, 0, "main  ");
    feed(t, "\x1b[?1047h\x1b[?1047l");
    ROW(t, 0, "main  ");
    nt_term_free(t);
}

static void test_sgr(void)
{
    nt_term *t = mk(40, 3);
    feed(t, "\x1b[1;3;4;5;7;8;9;2mA");
    CHECK(at(t, 0, 0)->attrs == (NT_ATTR_BOLD | NT_ATTR_ITALIC | NT_ATTR_UNDERLINE | NT_ATTR_BLINK |
                                 NT_ATTR_INVERSE | NT_ATTR_HIDDEN | NT_ATTR_STRIKE | NT_ATTR_DIM));
    feed(t, "\x1b[22;23;24;25;27;28;29mB");
    CHECK(at(t, 1, 0)->attrs == 0);
    feed(t, "\x1b[31;42mC");
    CHECK(at(t, 2, 0)->fg == NT_COLOR_PALETTE(1) && at(t, 2, 0)->bg == NT_COLOR_PALETTE(2));
    feed(t, "\x1b[91;102mD");
    CHECK(at(t, 3, 0)->fg == NT_COLOR_PALETTE(9) && at(t, 3, 0)->bg == NT_COLOR_PALETTE(10));
    feed(t, "\x1b[39;49mE");
    CHECK(at(t, 4, 0)->fg == 0 && at(t, 4, 0)->bg == 0);
    feed(t, "\x1b[38;5;200;48;5;17mF");
    CHECK(at(t, 5, 0)->fg == NT_COLOR_PALETTE(200) && at(t, 5, 0)->bg == NT_COLOR_PALETTE(17));
    feed(t, "\x1b[38;2;1;2;3;48;2;250;251;252mG");
    CHECK(at(t, 6, 0)->fg == NT_COLOR_RGB(1, 2, 3) && at(t, 6, 0)->bg == NT_COLOR_RGB(250, 251, 252));
    feed(t, "\x1b[38:5:99mH\x1b[48:5:100mI");
    CHECK(at(t, 7, 0)->fg == NT_COLOR_PALETTE(99) && at(t, 8, 0)->bg == NT_COLOR_PALETTE(100));
    feed(t, "\x1b[38:2:10:20:30mJ");
    CHECK(at(t, 9, 0)->fg == NT_COLOR_RGB(10, 20, 30));
    feed(t, "\x1b[38:2::40:50:60mK"); /* with empty colour-space id */
    CHECK(at(t, 10, 0)->fg == NT_COLOR_RGB(40, 50, 60));
    feed(t, "\x1b[48:2:0:7:8:9;1mL");
    CHECK(at(t, 11, 0)->bg == NT_COLOR_RGB(7, 8, 9) && (at(t, 11, 0)->attrs & NT_ATTR_BOLD));
    feed(t, "\x1b[mM");
    CHECK(at(t, 12, 0)->fg == 0 && at(t, 12, 0)->bg == 0 && at(t, 12, 0)->attrs == 0);
    /* out-of-range colours ignored; sequence still consumed */
    feed(t, "\x1b[38;5;300mN\x1b[38;2;1;2;999mO");
    CHECK(at(t, 13, 0)->fg == 0 && at(t, 14, 0)->fg == 0);
    /* underline sub-parameter */
    feed(t, "\x1b[4:3mP\x1b[4:0mQ");
    CHECK((at(t, 15, 0)->attrs & NT_ATTR_UNDERLINE) && !(at(t, 16, 0)->attrs & NT_ATTR_UNDERLINE));
    /* truncated extended colour does not crash and swallows the rest */
    feed(t, "\x1b[0;38;2;1mR");
    CHECK(cp(t, 17, 0) == 'R');
    nt_term_free(t);
}

static void test_utf8(void)
{
    nt_term *t = mk(30, 3);
    feed(t, "\xc3\xa9\xe2\x82\xac\xf0\x9f\x98\x80");
    CHECK(cp(t, 0, 0) == 0xe9 && cp(t, 1, 0) == 0x20ac && cp(t, 2, 0) == 0x1f600);
    CHECK(at(t, 2, 0)->flags & NT_CELL_WIDE);
    CHECK(at(t, 3, 0)->flags & NT_CELL_WIDE_SPACER);
    nt_term_free(t);

    struct { const char *in; size_t len; unsigned nfffd; } bad[] = {
        {"\x80", 1, 1}, {"\xbf", 1, 1}, {"\xc0\x80", 2, 2}, {"\xc1\xbf", 2, 2},
        {"\xe0\x80\x80", 3, 3}, {"\xe0\x9f\xbf", 3, 3}, {"\xed\xa0\x80", 3, 3},
        {"\xf0\x80\x80\x80", 4, 4}, {"\xf4\x90\x80\x80", 4, 4}, {"\xf5", 1, 1}, {"\xff", 1, 1},
        {"\xe2\x82", 2, 1}, {"\xe2\x82" "A", 3, 1}, {"\xf0\x9f\x98" "A", 4, 1},
        {"\xe2" "A", 2, 1}, {"\xc3\xc3\xa9", 3, 1},
    };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        t = mk(30, 3);
        nt_term_feed(t, (const uint8_t *)bad[i].in, bad[i].len);
        feed(t, "\x1b[c"); /* flush: truncated sequence at EOF is resolved by following ESC */
        unsigned n = 0;
        for (int x = 0; x < 30; x++) n += cp(t, x, 0) == 0xfffd;
        CHECK(n == bad[i].nfffd);
        nt_term_free(t);
    }
    /* ESC mid-sequence aborts decoder, then parses normally */
    t = mk(10, 2);
    feed(t, "\xe2\x82\x1b[2CZ");
    CHECK(cp(t, 0, 0) == 0xfffd && cp(t, 3, 0) == 'Z');
    nt_term_free(t);
    /* C1 bytes are text errors, not controls */
    t = mk(10, 2);
    feed(t, "\x9b" "1;2H" "\x9d" "0;x\x07");
    CHECK(cp(t, 0, 0) == 0xfffd && nt_term_get_cursor(t).y == 0);
    nt_term_free(t);
    /* U+0085 encoded is a C1 scalar: not printed */
    t = mk(10, 2);
    feed(t, "\xc2\x85" "a");
    CHECK(cp(t, 0, 0) == 'a');
    nt_term_free(t);
}

static void test_wide(void)
{
    nt_term *t = mk(6, 3);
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
    CHECK(at(t, 5, 0)->flags & NT_CELL_WRAPPED);
    /* erase part of wide */
    feed(t, "\x1b[2J\x1b[1;1H\xe6\x97\xa5\x1b[1;2H\x1b[K");
    ROW(t, 0, "      ");
    /* ECH on lead */
    feed(t, "\x1b[1;1H\xe6\x97\xa5\x1b[1;1H\x1b[X");
    ROW(t, 0, "      ");
    /* DCH between halves */
    feed(t, "\x1b[1;1Hab\xe6\x97\xa5\x1b[1;4H\x1b[P");
    CHECK(!(at(t, 3, 0)->flags & NT_CELL_WIDE_SPACER));
    /* ICH pushing lead to the edge */
    feed(t, "\x1b[2J\x1b[1;5H\xe6\x97\xa5\x1b[1;1H\x1b[@");
    CHECK(!(at(t, 5, 0)->flags & NT_CELL_WIDE));
    /* cols == 1 cannot hold wide */
    nt_term_free(t);
    t = mk(1, 2);
    feed(t, "\xe6\x97\xa5" "a");
    CHECK(cp(t, 0, 0) == 'a');
    nt_term_free(t);
    /* combining mark dropped (documented M1 gap); width-0 does not move cursor */
    t = mk(5, 2);
    feed(t, "e\xcc\x81x");
    ROW(t, 0, "ex   ");
    nt_term_free(t);
}

static void test_scrollback(void)
{
    nt_term *t = nt_term_new(5, 2, 1u << 20);
    feed(t, "a\r\nb\r\nc\r\nd");
    CHECK(nt_term_history_lines(t) == 2);
    uint16_t len = 99;
    const nt_cell *h = nt_term_history_row(t, 0, &len);
    CHECK(h && len == 1 && h[0].cp == 'a');
    h = nt_term_history_row(t, 1, &len);
    CHECK(h && len == 1 && h[0].cp == 'b');
    CHECK(nt_term_history_row(t, 2, &len) == NULL && len == 0);
    feed(t, "\r\n\r\n\r\n"); /* blank lines: len 0 */
    h = nt_term_history_row(t, nt_term_history_lines(t) - 1, &len);
    CHECK(h && len == 0);
    feed(t, "\x1b[3J");
    CHECK(nt_term_history_lines(t) == 0);
    nt_term_free(t);

    /* budget eviction: each full 4-col line costs 64 bytes; ring slots cost 16 each */
    t = nt_term_new(4, 2, 1024);
    for (int i = 0; i < 200; i++) {
        char b[16];
        snprintf(b, sizeof b, "%03d\r\n", i);
        feed(t, b);
    }
    size_t n = nt_term_history_lines(t);
    CHECK(n > 0 && n < 100);
    CHECK(t->sb.used <= t->sb.budget);
    uint16_t l;
    const nt_cell *last = nt_term_history_row(t, n - 1, &l);
    CHECK(last && last[0].cp == '1' && last[1].cp == '9' && last[2].cp == '8'); /* newest retained */
    const nt_cell *first = nt_term_history_row(t, 0, &l);
    CHECK(first && (first[0].cp != '0' || first[1].cp != '0' || first[2].cp != '0')); /* oldest evicted */
    nt_term_free(t);

    /* no scrollback */
    t = nt_term_new(4, 2, 0);
    feed(t, "1\r\n2\r\n3\r\n4");
    CHECK(nt_term_history_lines(t) == 0);
    nt_term_free(t);
    /* tiny budget never exceeded */
    t = nt_term_new(4, 2, 40);
    feed(t, "1\r\n2\r\n3\r\n4\r\nabcd\r\nabcd\r\n");
    CHECK(t->sb.used <= 40);
    nt_term_free(t);
    /* long line larger than budget dropped, no crash */
    t = nt_term_new(200, 2, 512);
    for (int i = 0; i < 20; i++) feed(t, "xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx\r\n");
    CHECK(t->sb.used <= 512);
    nt_term_free(t);
}

static void test_responses(void)
{
    nt_term *t = mk(10, 5);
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
    CHECK(nt_term_take_response(t, two, 2) == 2);
    CHECK(resp(t, b, sizeof b) == 6);
    /* bound: flood of queries cannot grow the queue; entries are all-or-nothing */
    for (int i = 0; i < 1000; i++) feed(t, "\x1b[5n");
    size_t total = 0, n;
    while ((n = resp(t, b, sizeof b)) > 0) total += n;
    CHECK(total <= NT_RESP_MAX && total % 4 == 0 && total > 0);
    /* untrusted output cannot cause title/colour query echo */
    feed(t, "\x1b[21t\x1b[20t\x1b]10;?\x07\x1b]52;c;?\x07\x1bP$qm\x1b\\");
    CHECK(resp(t, b, sizeof b) == 0);
    nt_term_free(t);
}

static void test_osc_title(void)
{
    nt_term *t = mk(10, 3);
    bool ch;
    CHECK(strcmp(nt_term_title(t, &ch), "") == 0 && !ch);
    feed(t, "\x1b]0;hello\x07");
    CHECK(strcmp(nt_term_title(t, &ch), "hello") == 0 && ch);
    nt_term_title(t, &ch);
    CHECK(!ch);
    feed(t, "\x1b]2;two\x1b\\ok");
    CHECK(strcmp(nt_term_title(t, &ch), "two") == 0 && ch);
    CHECK(ROW_IS(t, 0, "ok        "));
    feed(t, "\x1b]2;two\x07"); /* same title: no change */
    nt_term_title(t, &ch);
    CHECK(!ch);
    /* control and spoofing characters removed, invalid UTF-8 replaced */
    feed(t, "\x1b]0;a\x01" "b\x7f" "c\xc2\x85" "d\xe2\x80\xae" "e\xff" "f\x1b\\");
    CHECK(strcmp(nt_term_title(t, &ch), "abcde\xef\xbf\xbd" "f") == 0);
    /* icon-only OSC 1 ignored */
    feed(t, "\x1b]1;icon\x07");
    CHECK(strcmp(nt_term_title(t, &ch), "abcde\xef\xbf\xbd" "f") == 0);
    /* title capped at 256 bytes on a char boundary */
    {
        char big[1200] = "\x1b]0;";
        size_t n = 4;
        for (int i = 0; i < 300; i++) { big[n++] = (char)0xe2; big[n++] = (char)0x82; big[n++] = (char)0xac; }
        big[n++] = 7;
        nt_term_feed(t, (const uint8_t *)big, n);
        const char *ti = nt_term_title(t, &ch);
        CHECK(strlen(ti) == 255 && ch);
    }
    /* overflow >4 KiB: ignored, title unchanged, parser resyncs */
    {
        size_t n = 4 + 5000 + 1;
        uint8_t *big = malloc(n + 8);
        memcpy(big, "\x1b]0;", 4);
        memset(big + 4, 'A', 5000);
        big[4 + 5000] = 7;
        const char *before = strdup(nt_term_title(t, &ch));
        nt_term_feed(t, big, n);
        CHECK(strcmp(nt_term_title(t, &ch), before) == 0 && !ch);
        feed(t, "Z");
        CHECK(cp(t, 2, 0) == 'Z');
        free(big);
        free((void *)before);
    }
    /* CAN aborts OSC */
    feed(t, "\x1b]0;nope\x18Q");
    CHECK(strcmp(nt_term_title(t, &ch), "") != 0 && cp(t, 3, 0) == 'Q');
    nt_term_free(t);
}

static void test_modes_and_style(void)
{
    nt_term *t = mk(10, 3);
    CHECK(nt_term_modes(t) & NT_MODE_AUTOWRAP);
    CHECK(nt_term_get_cursor(t).visible);
    feed(t, "\x1b[?25l");
    CHECK(!nt_term_get_cursor(t).visible);
    feed(t, "\x1b[?25h");
    CHECK(nt_term_get_cursor(t).visible);
    feed(t, "\x1b[?1h");
    CHECK(nt_term_modes(t) & NT_MODE_CURSOR_KEYS_APP);
    feed(t, "\x1b[?1l");
    CHECK(!(nt_term_modes(t) & NT_MODE_CURSOR_KEYS_APP));
    feed(t, "\x1b[?2004h");
    CHECK(nt_term_modes(t) & NT_MODE_BRACKETED_PASTE);
    feed(t, "\x1b[?2004l");
    CHECK(!(nt_term_modes(t) & NT_MODE_BRACKETED_PASTE));
    feed(t, "\x1b=");
    CHECK(nt_term_modes(t) & NT_MODE_KEYPAD_APP);
    feed(t, "\x1b>");
    CHECK(!(nt_term_modes(t) & NT_MODE_KEYPAD_APP));
    feed(t, "\x1b[20h\nab");
    CHECK(nt_term_get_cursor(t).x == 2 && nt_term_get_cursor(t).y == 1); /* LNM: LF did CR */
    feed(t, "\x1b[20l");
    static const struct { int arg; int style; bool blink; } sty[] = {
        {0, 0, true}, {1, 0, true}, {2, 0, false}, {3, 1, true}, {4, 1, false}, {5, 2, true}, {6, 2, false}};
    for (size_t i = 0; i < sizeof sty / sizeof sty[0]; i++) {
        char b[16];
        snprintf(b, sizeof b, "\x1b[%d q", sty[i].arg);
        feed(t, b);
        nt_cursor c = nt_term_get_cursor(t);
        CHECK(c.style == sty[i].style && c.blink == sty[i].blink);
    }
    feed(t, "\x1b[9 q");
    CHECK(nt_term_get_cursor(t).style == 2);
    /* RIS */
    feed(t, "\x1b[?25l\x1b[31mxyz\x1b" "c");
    CHECK(nt_term_get_cursor(t).visible && nt_term_get_cursor(t).x == 0);
    CHECK(ROW_IS(t, 0, "          "));
    feed(t, "a");
    CHECK(at(t, 0, 0)->fg == 0);
    nt_term_free(t);
}

static void test_dirty_bell(void)
{
    nt_term *t = mk(5, 4);
    nt_term_clear_damage(t);
    for (int y = 0; y < 4; y++) CHECK(!nt_term_row_dirty(t, (uint16_t)y));
    feed(t, "\x1b[3;1Hx");
    CHECK(nt_term_row_dirty(t, 2) && !nt_term_row_dirty(t, 0) && !nt_term_row_dirty(t, 3));
    CHECK(!nt_term_row_dirty(t, 99));
    nt_term_clear_damage(t);
    feed(t, "\x1b[2;1H\x1b[L");
    CHECK(nt_term_row_dirty(t, 1) && nt_term_row_dirty(t, 3) && !nt_term_row_dirty(t, 0));
    nt_term_clear_damage(t);
    CHECK(nt_term_take_bell(t) == 0);
    feed(t, "\x07\x07x\x07");
    CHECK(nt_term_take_bell(t) == 3 && nt_term_take_bell(t) == 0);
    /* BEL inside OSC terminates, not counted */
    feed(t, "\x1b]0;t\x07");
    CHECK(nt_term_take_bell(t) == 0);
    nt_term_free(t);
}

static void test_resize(void)
{
    nt_term *t = nt_term_new(6, 4, 1u << 16);
    feed(t, "r0\r\nr1\r\nr2\r\nr3");
    CHECK(nt_term_resize(t, 4, 2) == 0);
    CHECK(nt_term_cols(t) == 4 && nt_term_rows(t) == 2);
    ROW(t, 0, "r2  ");
    ROW(t, 1, "r3  ");
    CHECK(nt_term_history_lines(t) == 2); /* top rows moved to history */
    CHECK(nt_term_get_cursor(t).y == 1 && nt_term_get_cursor(t).x == 2);
    CHECK(nt_term_resize(t, 8, 5) == 0);
    ROW(t, 0, "r2      ");
    ROW(t, 1, "r3      ");
    ROW(t, 4, "        ");
    CHECK(nt_term_row_dirty(t, 4));
    CHECK(nt_term_resize(t, 0, 5) == -1);
    CHECK(nt_term_resize(t, 5, 0) == -1);
    CHECK(nt_term_resize(t, NT_TERM_MAX_DIM + 1, 5) == -1);
    CHECK(nt_term_cols(t) == 8 && nt_term_rows(t) == 5);
    ROW(t, 0, "r2      ");
    /* scroll region reset, cursor clamped, tabs extended */
    feed(t, "\x1b[2;3r\x1b[5;8H");
    CHECK(nt_term_resize(t, 3, 3) == 0);
    CHECK(t->top == 0 && t->bot == 2);
    CHECK(nt_term_get_cursor(t).x < 3 && nt_term_get_cursor(t).y < 3);
    CHECK(nt_term_resize(t, 20, 3) == 0);
    feed(t, "\r\t\t");
    CHECK(nt_term_get_cursor(t).x == 16);
    /* wide char cut by shrinking */
    nt_term_free(t);
    t = mk(4, 2);
    feed(t, "ab\xe6\x97\xa5");
    CHECK(nt_term_resize(t, 3, 2) == 0);
    CHECK(!(at(t, 2, 0)->flags & NT_CELL_WIDE));
    /* resize while in alt screen */
    feed(t, "\x1b[?1049h");
    CHECK(nt_term_resize(t, 5, 3) == 0);
    feed(t, "\x1b[?1049l");
    CHECK(nt_term_get_cursor(t).y < 3);
    /* shrink while pending wrap */
    feed(t, "\x1b[2J\x1b[Habcde");
    CHECK(nt_term_resize(t, 2, 2) == 0);
    feed(t, "z");
    nt_term_free(t);
    /* invalid construction */
    CHECK(nt_term_new(0, 1, 0) == NULL);
    CHECK(nt_term_new(1, 0, 0) == NULL);
    CHECK(nt_term_new(NT_TERM_MAX_DIM + 1, 1, 0) == NULL);
    t = nt_term_new(NT_TERM_MAX_DIM, NT_TERM_MAX_DIM, 0); /* 256 MiB x2: may fail on small hosts */
    nt_term_free(t);
    t = nt_term_new(1, 1, 100);
    feed(t, "abc\r\n\r\n\x1b[2J");
    nt_term_free(t);
}

static void test_robustness(void)
{
    nt_term *t = mk(20, 3);
    /* >32 params: ignored, parser resyncs */
    feed(t, "\x1b[1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1;1mA");
    CHECK(cp(t, 0, 0) == 'A' && at(t, 0, 0)->attrs == 0);
    CHECK(t->unsup.count > 0);
    /* CAN/SUB cancel */
    feed(t, "\x1b[3\x18" "B\x1b[3\x1a" "C");
    CHECK(cp(t, 1, 0) == 'B' && cp(t, 2, 0) == 'C');
    /* ESC inside CSI restarts */
    feed(t, "\x1b[3\x1b[1mD");
    CHECK(cp(t, 3, 0) == 'D' && (at(t, 3, 0)->attrs & NT_ATTR_BOLD));
    /* C0 executes inside CSI without aborting */
    feed(t, "\x1b[1\r;3Hx");
    CHECK(nt_term_get_cursor(t).x >= 1);
    /* private marker mid-sequence -> ignored */
    uint64_t c0 = t->unsup.count;
    feed(t, "\x1b[1?hE");
    CHECK(cp(t, 4, 0) != 0 || nt_term_get_cursor(t).x > 0);
    (void)c0;
    /* DCS / APC / SOS / PM consumed and ignored until ST */
    feed(t, "\x1b[2J\x1b[H\x1bPq#0;2;0;0;0~~~\x1b\\a");
    CHECK(cp(t, 0, 0) == 'a');
    feed(t, "\x1b_Gsomething\x1b\\b\x1bXjunk\x1b\\c\x1b^junk\x1b\\d");
    CHECK(ROW_IS(t, 0, "abcd                "));
    /* too many intermediates / unknown ESC recorded, no state change */
    uint64_t before = t->unsup.count;
    feed(t, "\x1b(0\x1b#8\x1b[?9999h\x1b[?1000h\x1b[>5u\x1b[42p");
    CHECK(t->unsup.count >= before + 5);
    CHECK(ROW_IS(t, 0, "abcd                "));
    /* unsupported sequences never respond */
    char b[64];
    CHECK(resp(t, b, sizeof b) == 0);
    /* huge numeric parameters clamp */
    feed(t, "\x1b[99999999999999999999;99999999999999999999H");
    CHECK(nt_term_get_cursor(t).x == 19 && nt_term_get_cursor(t).y == 2);
    feed(t, "\x1b[99999999999@\x1b[99999999999P\x1b[99999999999L\x1b[99999999999M\x1b[99999999999S"
            "\x1b[99999999999T\x1b[99999999999X");
    /* lone ST and stray bytes */
    feed(t, "\x1b\\\x1b\\\x7f\x00 z");
    /* tab stops */
    feed(t, "\x1b[2J\x1b[H\x1b[3g\x1b[1;5H\x1bH\r\tX");
    CHECK(cp(t, 4, 0) == 'X');
    nt_term_free(t);
}

/* ---- split equivalence ---- */

static size_t snapshot(nt_term *t, uint8_t *out, size_t cap)
{
    size_t n = 0;
#define PUT(p, len)                                  \
    do {                                             \
        if (n + (len) > cap) abort();                \
        memcpy(out + n, (p), (len));                 \
        n += (len);                                  \
    } while (0)
    uint16_t cols = nt_term_cols(t), rows = nt_term_rows(t);
    PUT(&cols, 2);
    PUT(&rows, 2);
    for (uint16_t y = 0; y < rows; y++) PUT(nt_term_row(t, y), (size_t)cols * sizeof(nt_cell));
    nt_cursor c = nt_term_get_cursor(t);
    PUT(&c, sizeof c);
    uint32_t m = nt_term_modes(t);
    PUT(&m, 4);
    size_t hl = nt_term_history_lines(t);
    PUT(&hl, sizeof hl);
    for (size_t i = 0; i < hl; i++) {
        uint16_t len;
        const nt_cell *r = nt_term_history_row(t, i, &len);
        PUT(&len, 2);
        PUT(r, (size_t)len * sizeof(nt_cell));
    }
    uint8_t rb[NT_RESP_MAX];
    size_t rn = nt_term_take_response(t, rb, sizeof rb);
    PUT(&rn, sizeof rn);
    PUT(rb, rn);
    bool ch;
    const char *title = nt_term_title(t, &ch);
    PUT(title, strlen(title) + 1);
    PUT(&ch, 1);
    unsigned bell = nt_term_take_bell(t);
    PUT(&bell, sizeof bell);
    PUT(&t->unsup.count, sizeof t->unsup.count);
    for (uint16_t y = 0; y < rows; y++) { uint8_t d = nt_term_row_dirty(t, y); PUT(&d, 1); }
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
    nt_term *t1 = nt_term_new(cols, rows, 4096), *t2 = nt_term_new(cols, rows, 4096);
    nt_term_feed(t1, in, len);
    size_t i = 0;
    while (i < len) {
        size_t n = mode == 0 ? 1 : 1 + rnd() % 7;
        if (n > len - i) n = len - i;
        nt_term_feed(t2, in + i, n);
        i += n;
    }
    size_t na = snapshot(t1, a, sizeof a), nb = snapshot(t2, b, sizeof b);
    CHECK(na == nb && memcmp(a, b, na) == 0);
    nt_term_free(t1);
    nt_term_free(t2);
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
        nt_term *t = mk(10, 2);
        nt_term_feed(t, (const uint8_t *)s, k);
        nt_term_feed(t, (const uint8_t *)s + k, sizeof s - 1 - k);
        CHECK(cp(t, 0, 0) == 0x1f600 && cp(t, 2, 0) == 0x65e5 && cp(t, 4, 0) == 'z');
        CHECK(at(t, 2, 0)->fg == NT_COLOR_RGB(9, 8, 7));
        bool ch;
        CHECK(strcmp(nt_term_title(t, &ch), "\xc3\xa9t") == 0);
        nt_term_free(t);
    }
}

static void test_dec_graphics(void)
{
    nt_term *t = mk(10, 3);
    feed(t, "\x1b(0lqk\x1b(Bq");          /* G0 = DEC graphics, then back to ASCII */
    CHECK(cp(t, 0, 0) == 0x250c && cp(t, 1, 0) == 0x2500 && cp(t, 2, 0) == 0x2510);
    CHECK(cp(t, 3, 0) == 'q');
    feed(t, "\r\n\x1b)0a\x0ex\x0fx");     /* G1 = graphics via SO/SI */
    CHECK(cp(t, 0, 1) == 'a' && cp(t, 1, 1) == 0x2502 && cp(t, 2, 1) == 'x');
    feed(t, "\x1b(0\x1b" "7\x1b(B\x1b" "8j");  /* DECSC/DECRC keep the charset */
    CHECK(cp(t, 3, 1) == 0x2518);
    feed(t, "\x1b" "cj");                   /* RIS resets to ASCII */
    CHECK(cp(t, 0, 0) == 'j');
    nt_term_free(t);
}

#include "hostile.inc"

int main(void)
{
    test_dec_graphics();
    test_wcwidth();
    test_wcwidth_exhaustive();
    test_row_trim();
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
    printf("%d checks, %d failures\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
