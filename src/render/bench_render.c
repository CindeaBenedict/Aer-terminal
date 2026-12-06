/* bench_render FILE [FRAMES] [SCALE]: fill a 100x30 terminal with the first 64 KiB of FILE, then
 * render every row FRAMES times into a canvas sized like the GUI's grid (font "monospace" 11 pt
 * at SCALE, default 1.25). Prints the cold first frame (empty glyph cache) and warm frame times.
 * Waits 300 ms after opening the font so its background fontconfig validation has finished, as it
 * has in the GUI long before most output appears (AER_BENCH_NOWAIT=1 measures the worst case). */
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

#include "font.h"
#include "aer/render.h"
#include "aer/term.h"
#include "aer/theme.h"

static double now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1e3 + (double)t.tv_nsec / 1e6;
}

static size_t marks(void *ctx, const aer_cell *c, uint32_t *out, size_t cap) { return aer_term_marks(ctx, c, out, cap); }

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: bench_render FILE [FRAMES] [SCALE]\n"); return 2; }
    int frames = argc > 2 ? atoi(argv[2]) : 500;
    double scale = argc > 3 ? atof(argv[3]) : 1.25;
    FILE *f = fopen(argv[1], "rb");
    if (!f) { perror("open"); return 1; }
    static uint8_t buf[65536];
    size_t n = fread(buf, 1, sizeof buf, f);
    fclose(f);
    aer_term *t = aer_term_new(100, 30, 1u << 20);
    aer_font *font = aer_font_open("monospace", 11, scale);
    if (!t || !font || frames < 1) return 1;
    aer_term_feed(t, buf, n);
    if (!getenv("AER_BENCH_NOWAIT")) {
        usleep(300000);
        aer_font_check(font);
    }
    const aer_metrics *m = aer_font_metrics(font);
    aer_canvas cv = { NULL, 100 * m->cw, 30 * m->ch, 100 * m->cw };
    cv.px = calloc((size_t)cv.w * (size_t)cv.h, sizeof *cv.px);
    aer_palette pal;
    aer_palette_init(&pal, AER_THEME_DARK);
    if (!cv.px) return 1;
    aer_render_ctx rc = { &cv, m, &pal, 0, 0, 255, aer_font_glyph, font, marks, t };
    aer_cursor cur = aer_term_get_cursor(t);
    double a = now_ms();
    for (uint16_t y = 0; y < 30; y++) aer_render_row(&rc, y, aer_term_row(t, y), 100, NULL, 0, -1, cur, true);
    double cold = now_ms() - a;
    a = now_ms();
    for (int i = 0; i < frames; i++)
        for (uint16_t y = 0; y < 30; y++) aer_render_row(&rc, y, aer_term_row(t, y), 100, NULL, 0, -1, cur, true);
    double warm = (now_ms() - a) / frames;
    uint64_t sum = 0;
    for (size_t i = 0; i < (size_t)cv.w * (size_t)cv.h; i++) sum = sum * 31u + cv.px[i];
    printf("canvas=%dx%d cold_ms=%.3f warm_ms_per_frame=%.4f checksum=%016llx\n", cv.w, cv.h, cold, warm,
           (unsigned long long)sum);
    free(cv.px);
    aer_font_close(font);
    aer_term_free(t);
    return 0;
}
