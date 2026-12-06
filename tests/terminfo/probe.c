/* Feed stdin to a fresh air core; exit 1 (and name the sequence) if the core recorded any
 * sequence it does not implement. Used by tests/terminfo/check.sh. */
#include "../../src/core/internal.h"

#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv)
{
    static uint8_t buf[1 << 16];
    size_t n = fread(buf, 1, sizeof buf, stdin);
    air_term *t = air_term_new(80, 24, 0);
    if (!t) return 2;
    air_term_feed(t, buf, n);
    int rc = 0;
    if (t->unsup.count) {
        fprintf(stderr, "%s: unsupported kind=%c priv=%c inter=%c final=%c param=%u\n", argc > 1 ? argv[1] : "?",
                t->unsup.kind, t->unsup.priv ? t->unsup.priv : '-', t->unsup.inter ? t->unsup.inter : '-',
                t->unsup.final ? t->unsup.final : '-', t->unsup.first_param);
        rc = 1;
    }
    air_term_free(t);
    return rc;
}
