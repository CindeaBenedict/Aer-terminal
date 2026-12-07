/* Scrollback search: logical lines across soft wraps, wide chars, smart case, direction,
 * counts, bounds. Rows come from a fake source built from strings. */
#include "search.h"
#include "../../src/core/internal.h" /* aer_cell_make: test-only construction */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c); failures++; } } while (0)

enum { COLS = 10, MAXL = 64 };
static aer_cell rows[MAXL][COLS];
static uint16_t lens[MAXL];
static uint32_t rflags[MAXL];
static long nrows;

static const aer_cell *row_fn(void *ctx, long line, uint16_t *len)
{
    (void)ctx;
    if (line < 0 || line >= nrows) return NULL;
    *len = lens[line];
    return rows[line];
}

static uint32_t flags_fn(void *ctx, long line)
{
    (void)ctx;
    return line >= 0 && line < nrows ? rflags[line] : 0;
}

/* Append UTF-8 text as terminal output would: wrap at COLS (AER_LINE_WRAPPED on the row; a wide
 * char that does not fit leaves a blank padding cell), '\n' ends a line, '#' is U+4E00. */
static void put(const char *s)
{
    memset(rows, 0, sizeof rows);
    memset(lens, 0, sizeof lens);
    memset(rflags, 0, sizeof rflags);
    nrows = 1;
    int x = 0, fold;
    static uint32_t cps[4096];
    size_t n = aer_search_prepare(s, strlen(s), cps, 4096, &fold);
    for (size_t i = 0; i < n; i++) {
        uint32_t c = cps[i] == '#' ? 0x4e00 : cps[i];
        if (c == '\n') { nrows++; x = 0; continue; }
        int w = aer_wcwidth(c) == 2 ? 2 : 1;
        if (x + w > COLS) { rflags[nrows - 1] = AER_LINE_WRAPPED; lens[nrows - 1] = COLS; nrows++; x = 0; }
        aer_cell *cl = &rows[nrows - 1][x];
        *cl = aer_cell_make(c, w == 2 ? AER_CELL_WIDE : 0, 0, 0, 0);
        if (w == 2) rows[nrows - 1][x + 1] = aer_cell_make(0, AER_CELL_WIDE_SPACER, 0, 0, 0);
        x += w;
        if (x > lens[nrows - 1]) lens[nrows - 1] = (uint16_t)x;
    }
}

static aer_search_src src(void) { return (aer_search_src){ row_fn, NULL, 0, nrows - 1, COLS, flags_fn }; }

static int find(const char *q, long line, int x, int dir, aer_match *m)
{
    uint32_t cps[AER_SEARCH_QUERY_MAX];
    int fold;
    size_t n = aer_search_prepare(q, strlen(q), cps, AER_SEARCH_QUERY_MAX, &fold);
    aer_search_src s = src();
    return aer_search_find(&s, cps, n, fold, line, x, dir, m);
}

static size_t count(const char *q, long line, int x, size_t *before)
{
    uint32_t cps[AER_SEARCH_QUERY_MAX];
    int fold;
    size_t n = aer_search_prepare(q, strlen(q), cps, AER_SEARCH_QUERY_MAX, &fold);
    aer_search_src s = src();
    return aer_search_count(&s, cps, n, fold, line, x, before);
}

int main(void)
{
    aer_match m;
    put("hello\nabcdefghijKLMNOP\nfoo bar foo\n");
    /* lines: 0 "hello", 1 "abcdefghij"(wrapped), 2 "KLMNOP", 3 "foo bar fo"(wrapped) 4 "o", 5 "" */
    CHECK(nrows == 6);
    CHECK(find("ijkl", 99, 0, -1, &m) == 1); /* across a soft wrap, smart case folds */
    CHECK(m.line0 == 1 && m.x0 == 8 && m.line1 == 2 && m.x1 == 2);
    CHECK(find("ijKL", 99, 0, -1, &m) == 1);
    CHECK(find("IJKL", 99, 0, -1, &m) == 0); /* upper-case query is exact */
    CHECK(find("ohello", 99, 0, -1, &m) == 0); /* hard newline never joins */
    CHECK(find("foo", 99, 0, -1, &m) == 1 && m.line0 == 3 && m.x0 == 8 && m.line1 == 4 && m.x1 == 1);
    CHECK(find("foo", m.line0, m.x0, -1, &m) == 1 && m.line0 == 3 && m.x0 == 0);
    CHECK(find("foo", m.line0, m.x0, -1, &m) == 0); /* no wrap-around */
    CHECK(find("foo", -1, 0, 1, &m) == 1 && m.line0 == 3 && m.x0 == 0);
    CHECK(find("foo", m.line0, m.x0, 1, &m) == 1 && m.x0 == 8);
    CHECK(find("foo", m.line0, m.x0, 1, &m) == 0);
    CHECK(find("", 99, 0, -1, &m) == 0);
    size_t before;
    CHECK(count("foo", 3, 8, &before) == 2 && before == 1);
    CHECK(count("o", 99, 0, &before) == 6 && before == 6); /* hell-o, KLMN-O-P (smart case), f-o-o, f-o-o */
    CHECK(count("aa", 99, 0, NULL) == 0);
    put("aaaa");
    CHECK(count("aa", 99, 0, NULL) == 3); /* overlapping, same as navigation */
    /* wide chars: the spacer is skipped and the match covers both cells */
    put("ab#cd\nxx#");
    CHECK(find("b\xe4\xb8\x80" "c", 99, 0, -1, &m) == 1 && m.line0 == 0 && m.x0 == 1 && m.x1 == 5);
    CHECK(find("x\xe4\xb8\x80", 99, 0, -1, &m) == 1 && m.line0 == 1 && m.x0 == 1 && m.x1 == 4);
    /* a wide char that did not fit wraps early; the line still joins */
    put("abcdefghi#z");
    CHECK(nrows == 2 && find("i\xe4\xb8\x80z", 99, 0, -1, &m) == 1 && m.line0 == 0 && m.x0 == 8 && m.line1 == 1);
    /* non-Latin smart case */
    put("\xd0\x9f\xd1\x80\xd0\xb8\xd0\xb2\xd0\xb5\xd1\x82 \xce\x91\xce\xb8\xce\xae\xce\xbd\xce\xb1"); /* Привет Αθήνα */
    CHECK(find("\xd0\xbf\xd1\x80\xd0\xb8", 99, 0, -1, &m) == 1); /* при */
    CHECK(find("\xce\xb1\xce\xb8", 99, 0, -1, &m) == 1);         /* αθ */
    /* invalid UTF-8 in the query does not crash; it becomes U+FFFD */
    CHECK(find("\xff\xfe", 99, 0, -1, &m) == 0);
    /* long queries are cut at the cap; a long logical line is searched in bounded chunks */
    char big[600];
    memset(big, 'z', sizeof big - 1);
    big[sizeof big - 1] = 0;
    put(big); /* 599 cells: 60 rows, all wrapped except the last, beyond MAXL? no: 60 < 64 */
    CHECK(find(big, 99, 0, -1, &m) == 1); /* 256-cp query matches inside */
    CHECK(count("zz", 99, 0, NULL) == 598);
    /* empty source */
    nrows = 0;
    aer_search_src s0 = { row_fn, NULL, 0, -1, COLS, flags_fn };
    uint32_t q1 = 'a';
    CHECK(aer_search_find(&s0, &q1, 1, 1, 0, 0, -1, &m) == 0 && aer_search_count(&s0, &q1, 1, 1, 0, 0, NULL) == 0);
    if (failures) { fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    puts("search: all tests passed");
    return 0;
}
