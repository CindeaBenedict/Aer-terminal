#include "search.h"

#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

static uint32_t fold_cp(uint32_t c)
{
    if (c >= 'A' && c <= 'Z') return c + 32;
    if (c >= 0xc0 && c <= 0xde && c != 0xd7) return c + 32;    /* Latin-1 */
    if (c >= 0x391 && c <= 0x3a9 && c != 0x3a2) return c + 32; /* Greek */
    if (c >= 0x410 && c <= 0x42f) return c + 32;               /* Cyrillic */
    if (c >= 0x400 && c <= 0x40f) return c + 80;
    return c;
}

size_t aer_search_prepare(const char *utf8, size_t len, uint32_t *q, size_t cap, int *fold)
{
    const unsigned char *s = (const unsigned char *)utf8;
    size_t n = 0, i = 0;
    bool upper = false;
    while (i < len && n < cap) {
        uint32_t c = s[i];
        size_t need = c < 0x80 ? 1 : (c & 0xe0) == 0xc0 ? 2 : (c & 0xf0) == 0xe0 ? 3 : (c & 0xf8) == 0xf0 ? 4 : 0;
        if (need == 0 || i + need > len) { c = 0xfffd; i++; }
        else if (need > 1) {
            c &= 0x7fu >> need;
            bool ok = true;
            for (size_t k = 1; k < need; k++) {
                if ((s[i + k] & 0xc0) != 0x80) { ok = false; break; }
                c = c << 6 | (s[i + k] & 0x3fu);
            }
            if (!ok) { c = 0xfffd; i++; } else i += need;
        } else i++;
        if (fold_cp(c) != c) upper = true;
        q[n++] = c;
    }
    *fold = !upper;
    return n;
}

static bool row_wrapped(const aer_search_src *s, long line)
{
    uint16_t len = 0;
    const aer_cell *r = s->row(s->ctx, line, &len);
    return r && len == s->cols && len > 0 && s->flags && (s->flags(s->ctx, line) & AER_LINE_WRAPPED);
}

/* First line of the logical line (chunk) containing `line`. */
static long logical_start(const aer_search_src *s, long line)
{
    long l = line;
    while (l > s->first && line - l < (long)AER_SEARCH_LINE_ROWS - 1 && row_wrapped(s, l - 1)) l--;
    return l;
}

typedef struct lbuf {
    uint32_t *cp;
    long *line;
    int *x;
    size_t n, cap;
} lbuf;

/* Collect the logical line starting at l0 into b; returns the line after it. */
static long collect(const aer_search_src *s, long l0, lbuf *b, int fold)
{
    b->n = 0;
    long l = l0;
    for (unsigned k = 0; k < AER_SEARCH_LINE_ROWS && l <= s->last; k++, l++) {
        uint16_t len = 0;
        const aer_cell *r = s->row(s->ctx, l, &len);
        int w = r ? (len < s->cols ? len : s->cols) : 0;
        bool wrapped = row_wrapped(s, l);
        if (wrapped && w > 0 && aer_cell_cp(&r[w - 1]) == 0 && !(aer_cell_flags(&r[w - 1]) & AER_CELL_WIDE_SPACER)) {
            /* Padding left when a wide char did not fit at the end: not part of the text. */
            uint16_t nl = 0;
            const aer_cell *nr = l < s->last ? s->row(s->ctx, l + 1, &nl) : NULL;
            if (nr && nl > 0 && (aer_cell_flags(&nr[0]) & AER_CELL_WIDE)) w--;
        }
        for (int x = 0; x < w && b->n < b->cap; x++) {
            if (aer_cell_flags(&r[x]) & AER_CELL_WIDE_SPACER) continue;
            uint32_t c = aer_cell_cp(&r[x]) ? aer_cell_cp(&r[x]) : ' ';
            b->cp[b->n] = fold ? fold_cp(c) : c;
            b->line[b->n] = l;
            b->x[b->n] = x;
            b->n++;
        }
        if (!wrapped) return l + 1;
    }
    return l;
}

static bool lbuf_init(lbuf *b, int cols)
{
    b->cap = (size_t)AER_SEARCH_LINE_ROWS * (size_t)(cols > 0 ? cols : 1);
    b->cp = malloc(b->cap * sizeof *b->cp);
    b->line = malloc(b->cap * sizeof *b->line);
    b->x = malloc(b->cap * sizeof *b->x);
    b->n = 0;
    if (b->cp && b->line && b->x) return true;
    free(b->cp); free(b->line); free(b->x);
    return false;
}

static void lbuf_free(lbuf *b) { free(b->cp); free(b->line); free(b->x); }

static bool at(const lbuf *b, size_t i, const uint32_t *q, size_t qn)
{
    if (b->n - i < qn) return false;
    for (size_t k = 0; k < qn; k++) if (b->cp[i + k] != q[k]) return false;
    return true;
}

static void fill(const aer_search_src *s, const lbuf *b, size_t i, size_t qn, aer_match *m)
{
    size_t e = i + qn - 1;
    m->line0 = b->line[i];
    m->x0 = b->x[i];
    m->line1 = b->line[e];
    uint16_t len = 0;
    const aer_cell *r = s->row(s->ctx, b->line[e], &len);
    int w = r && b->x[e] < len && (aer_cell_flags(&r[b->x[e]]) & AER_CELL_WIDE) ? 2 : 1;
    m->x1 = b->x[e] + w;
}

static bool before(long l, int x, long line, int px) { return l < line || (l == line && x < px); }

static void fold_query(const uint32_t *q, size_t qn, int fold, uint32_t *out)
{
    for (size_t k = 0; k < qn; k++) out[k] = fold ? fold_cp(q[k]) : q[k];
}

int aer_search_find(const aer_search_src *s, const uint32_t *q, size_t qn, int fold, long line, int x,
                    int dir, aer_match *m)
{
    if (qn == 0 || qn > AER_SEARCH_QUERY_MAX || s->first > s->last) return 0;
    uint32_t fq[AER_SEARCH_QUERY_MAX];
    fold_query(q, qn, fold, fq);
    lbuf b;
    if (!lbuf_init(&b, s->cols)) return 0;
    if (line > s->last) { line = s->last; x = s->cols; }
    if (line < s->first) { line = s->first; x = -1; }
    int found = 0;
    long l0 = logical_start(s, line);
    if (dir < 0) {
        for (;;) {
            collect(s, l0, &b, fold);
            for (size_t i = b.n; i-- > 0;)
                if (before(b.line[i], b.x[i], line, x) && at(&b, i, fq, qn)) { fill(s, &b, i, qn, m); found = 1; break; }
            if (found || l0 <= s->first) break;
            l0 = logical_start(s, l0 - 1);
        }
    } else {
        while (l0 <= s->last) {
            long next = collect(s, l0, &b, fold);
            for (size_t i = 0; i < b.n; i++)
                if (before(line, x, b.line[i], b.x[i]) && at(&b, i, fq, qn)) { fill(s, &b, i, qn, m); found = 1; break; }
            if (found) break;
            l0 = next;
        }
    }
    lbuf_free(&b);
    return found;
}

size_t aer_search_count(const aer_search_src *s, const uint32_t *q, size_t qn, int fold, long line, int x,
                        size_t *nbefore)
{
    if (nbefore) *nbefore = 0;
    if (qn == 0 || qn > AER_SEARCH_QUERY_MAX || s->first > s->last) return 0;
    uint32_t fq[AER_SEARCH_QUERY_MAX];
    fold_query(q, qn, fold, fq);
    lbuf b;
    if (!lbuf_init(&b, s->cols)) return 0;
    size_t n = 0;
    for (long l0 = s->first; l0 <= s->last && n < AER_SEARCH_COUNT_MAX;) {
        long next = collect(s, l0, &b, fold);
        for (size_t i = 0; i + qn <= b.n && n < AER_SEARCH_COUNT_MAX; i++) {
            if (!at(&b, i, fq, qn)) continue;
            if (nbefore && before(b.line[i], b.x[i], line, x)) (*nbefore)++;
            n++; /* overlapping, like navigation */
        }
        l0 = next;
    }
    lbuf_free(&b);
    return n;
}
