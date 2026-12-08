/* bench_core FILE [COLS ROWS]: feed FILE through aer_term_feed in 64 KiB chunks, print MiB/s. */
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "aer/term.h"

static size_t CH = 65536;
int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: bench_core FILE [COLS ROWS]\n");
        return 2;
    }
    if (getenv("CH")) CH = (size_t)atoi(getenv("CH"));
    unsigned cols = argc > 3 ? (unsigned)atoi(argv[2]) : 120, rows = argc > 3 ? (unsigned)atoi(argv[3]) : 40;
    FILE *f = fopen(argv[1], "rb");
    if (!f) {
        perror("open");
        return 1;
    }
    if (fseek(f, 0, SEEK_END) != 0) return 1;
    long sz = ftell(f);
    if (sz <= 0 || fseek(f, 0, SEEK_SET) != 0) return 1;
    uint8_t *data = malloc((size_t)sz);
    if (!data || fread(data, 1, (size_t)sz, f) != (size_t)sz) {
        fprintf(stderr, "read failed\n");
        return 1;
    }
    fclose(f);
    aer_term *t = aer_term_new((uint16_t)cols, (uint16_t)rows, 8u << 20);
    if (!t) return 1;
    struct timespec a, b;
    clock_gettime(CLOCK_MONOTONIC, &a);
    for (size_t off = 0; off < (size_t)sz; off += CH) {
        size_t n = (size_t)sz - off < CH ? (size_t)sz - off : CH;
        aer_term_feed(t, data + off, n);
    }
    clock_gettime(CLOCK_MONOTONIC, &b);
    double s = (double)(b.tv_sec - a.tv_sec) + (double)(b.tv_nsec - a.tv_nsec) / 1e9;
    printf("bytes=%ld seconds=%.4f MiB/s=%.1f history_lines=%zu\n", sz, s, (double)sz / 1048576.0 / s,
           aer_term_history_lines(t));
    aer_term_free(t);
    free(data);
    return 0;
}
