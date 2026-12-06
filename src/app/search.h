/* Scrollback search over logical lines (soft-wrapped rows joined), pure and platform-free.
 * Smart case: a query without upper-case letters matches case-insensitively. */
#ifndef AIR_SEARCH_H
#define AIR_SEARCH_H
#include <stddef.h>
#include <stdint.h>

#include "air/term.h"

#define AIR_SEARCH_QUERY_MAX 256u   /* code points */
#define AIR_SEARCH_LINE_ROWS 256u   /* a longer logical line is searched in chunks of this many rows */
#define AIR_SEARCH_COUNT_MAX 99999u /* counting stops here */

/* Row accessor: cells of absolute line `line` and their count in *len (may be < cols for
 * trimmed history rows). NULL = no such line. */
typedef const air_cell *(*air_row_fn)(void *ctx, long line, uint16_t *len);

typedef struct air_search_src {
    air_row_fn row;
    void *ctx;
    long first, last; /* searchable lines, inclusive */
    int cols;
} air_search_src;

/* Match: from (line0, x0) inclusive to (line1, x1) exclusive. */
typedef struct air_match { long line0, line1; int x0, x1; } air_match;

/* Prepare a query from UTF-8 (invalid bytes become U+FFFD). Returns the code point count. */
size_t air_search_prepare(const char *utf8, size_t len, uint32_t *q, size_t cap, int *fold);

/* dir < 0: the last match starting strictly before (line, x); dir > 0: the first match starting
 * strictly after it. Returns 1 and fills *m, or 0. */
int air_search_find(const air_search_src *s, const uint32_t *q, size_t qn, int fold, long line, int x,
                    int dir, air_match *m);

/* Number of matches in the source (capped at AIR_SEARCH_COUNT_MAX); *before receives how many
 * start before (line, x) (for "n of N"), if not NULL. */
size_t air_search_count(const air_search_src *s, const uint32_t *q, size_t qn, int fold, long line, int x,
                        size_t *before);

#endif
