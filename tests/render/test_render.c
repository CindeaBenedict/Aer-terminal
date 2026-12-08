#include "aer/render.h"
#include "../../src/core/internal.h" /* aer_cell_make: test-only construction */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c); failures++; } } while (0)

#define W 80
#define H 40
static uint32_t buf[W * H];
static aer_canvas cv = { buf, W, H, W };
static uint32_t px(int x, int y) { return buf[y * W + x] & 0xffffff; }

static const uint8_t solid[4 * 6] = {
    255,255,255,255, 255,255,255,255, 255,255,255,255, 255,255,255,255, 255,255,255,255, 255,255,255,255 };
static const aer_glyph gsolid = { .left = 1, .top = 7, .w = 4, .h = 6, .pitch = 4, .alpha = solid };
static unsigned glyph_calls;
static const aer_glyph *fake_glyph(void *ctx, uint32_t cp, unsigned style)
{
    (void)ctx; (void)style;
    glyph_calls++;
    return cp == 'A' ? &gsolid : NULL;
}

static const aer_metrics M = { .cw = 8, .ch = 16, .ascent = 12, .line = 1, .underline_y = 14 };

static aer_cell cell(uint32_t cp, uint32_t fg, uint32_t bg, uint16_t attrs)
{
    return aer_cell_make(cp, 0, attrs, fg, bg);
}

static void test_palette_contrast(void)
{
    for (int t = 0; t < 2; t++) {
        aer_palette p;
        aer_palette_init(&p, (enum aer_theme_id)t);
        CHECK(aer_contrast(p.fg, p.bg) >= 7.0);
        CHECK(aer_contrast(p.text, p.surface) >= 7.0);
        CHECK(aer_contrast(p.text_muted, p.surface) >= 4.5);
        CHECK(aer_contrast(p.accent_text, p.accent) >= 4.5);
        CHECK(aer_contrast(p.cursor_text, p.cursor) >= 4.5);
        CHECK(aer_contrast(p.accent, p.surface) >= 3.0);     /* WCAG 1.4.11 non-text: indicators */
        CHECK(aer_contrast(p.focus_ring, p.surface) >= 3.0); /* visible keyboard focus */
        CHECK(aer_contrast(p.fg, p.match) >= 4.5);           /* text on the current search match */
        CHECK(aer_contrast(p.match, p.bg) >= 1.6);           /* match stands out from the background */
        CHECK(aer_contrast(p.match, p.selection) >= 1.25);   /* and from an ordinary selection */
        for (int i = 1; i < 16; i++) {
            if (i == 8) continue; /* bright black is intentionally low-contrast (comments) */
            if (t == 0 && i == 0) continue;
            if (aer_contrast(p.ansi[i], p.bg) < 4.5) {
                fprintf(stderr, "theme %d ansi %d contrast %.2f\n", t, i, aer_contrast(p.ansi[i], p.bg));
                failures++;
            }
        }
        CHECK(p.ansi[16] == 0x000000 && p.ansi[231] == 0xffffff && p.ansi[232] == 0x080808);
    }
}

static void test_row_basic(void)
{
    aer_palette p;
    aer_palette_init(&p, AER_THEME_DARK);
    memset(buf, 0, sizeof buf);
    aer_render_ctx r = { &cv, &M, &p, 2, 4, 255, fake_glyph, NULL, NULL, NULL };
    aer_cell row[4] = {
        cell('A', AER_COLOR_DEFAULT, AER_COLOR_DEFAULT, 0),
        cell('A', AER_COLOR_RGB(255, 0, 0), AER_COLOR_PALETTE(4), AER_ATTR_UNDERLINE),
        cell('A', AER_COLOR_RGB(0, 255, 0), AER_COLOR_DEFAULT, AER_ATTR_INVERSE),
        cell(0, 0, 0, 0),
    };
    aer_cursor cur = { .x = 3, .y = 0, .style = AER_CURSOR_BLOCK, .visible = true };
    aer_render_row(&r, 1, row, 4, NULL, 0, 3, cur, true);
    int oy = 4 + 16;
    CHECK(px(2, oy) == p.bg);                    /* cell 0 bg */
    CHECK(px(2 + 1, oy + 12 - 7) == p.fg);       /* glyph top-left pixel */
    CHECK(px(10, oy) == p.ansi[4]);              /* cell 1 palette bg */
    CHECK(px(10 + 1, oy + 5) == 0xff0000);       /* red glyph */
    CHECK(px(10, oy + 14) == 0xff0000);          /* underline */
    CHECK(px(18, oy) == 0x00ff00);               /* inverse: fg becomes bg */
    CHECK(px(18 + 1, oy + 5) == p.bg);           /* inverse glyph in default bg colour */
    CHECK(px(26, oy) == p.cursor);               /* block cursor */
    CHECK(px(1, oy) == 0 && px(2, oy - 1) == 0); /* nothing outside the row band/origin */
    CHECK(px(34, oy) == 0);
}

static void test_opacity_and_spans(void)
{
    aer_palette p;
    aer_palette_init(&p, AER_THEME_DARK);
    memset(buf, 0, sizeof buf);
    aer_render_ctx r = { &cv, &M, &p, 0, 0, 128, fake_glyph, NULL, NULL, NULL };
    aer_cell row[3] = { cell(0, 0, 0, 0), cell(0, 0, AER_COLOR_RGB(10, 20, 30), 0), cell(0, 0, 0, 0) };
    aer_span sel = { 2, 3, p.selection };
    aer_cursor cur = { 0 };
    aer_render_row(&r, 0, row, 3, &sel, 1, -1, cur, true);
    CHECK(buf[0] >> 24 == 128);                 /* default bg translucent */
    CHECK(buf[8] >> 24 == 255 && px(8, 0) == 0x0a141e);
    CHECK(px(16, 0) == p.selection);
}

static void test_box_joins(void)
{
    memset(buf, 0, sizeof buf);
    aer_metrics m = M;
    /* "─┼─" must form one unbroken horizontal line across three cells. */
    CHECK(aer_draw_box(&cv, 0, 0, &m, 0x2500, 0xffffff));
    CHECK(aer_draw_box(&cv, 8, 0, &m, 0x253c, 0xffffff));
    CHECK(aer_draw_box(&cv, 16, 0, &m, 0x2500, 0xffffff));
    for (int x = 0; x < 24; x++) CHECK(px(x, 8) == 0xffffff);
    for (int y = 0; y < 16; y++) CHECK(px(12, y) == 0xffffff); /* ┼ vertical full height */
    CHECK(px(4, 7) == 0 && px(4, 9) == 0);                      /* light line is 1px */
    CHECK(aer_draw_box(&cv, 0, 20, &m, 0x2588, 0x123456));       /* full block */
    CHECK(px(0, 20) == 0x123456 && px(7, 35) == 0x123456);
    CHECK(!aer_draw_box(&cv, 0, 0, &m, 0x2571, 0xffffff));       /* diagonals: font */
    CHECK(!aer_draw_box(&cv, 0, 0, &m, 'x', 0xffffff));
    memset(buf, 0, sizeof buf);
    CHECK(aer_draw_box(&cv, 0, 0, &m, 0x256d, 0xffffff));        /* ╭ reaches right and bottom edges */
    CHECK((buf[8 * W + 7] >> 24) > 200 && (buf[15 * W + 4] >> 24) > 200);
    CHECK(buf[0] == 0);
}

static void test_rounded_and_clip(void)
{
    memset(buf, 0, sizeof buf);
    aer_fill_rounded(&cv, 10, 10, 30, 20, 6, 0xffffff, 255);
    CHECK(buf[10 * W + 10] >> 24 < 40);   /* corner mostly transparent */
    CHECK(buf[20 * W + 25] >> 24 == 255); /* interior opaque */
    aer_fill(&cv, -5, -5, 1000, 1000, 0x010203, 255); /* clipped, no overflow under ASan */
    CHECK(px(W - 1, H - 1) == 0x010203);
    aer_blend_mask(&cv, W - 2, H - 2, &gsolid, 0xffffff);
    CHECK(px(W - 1, H - 1) == 0xffffff);
}

/* E20: the branch-free glyph blend equals the old branches exactly at coverage 0 (pixel kept) and
 * 255 (0xff000000|rgb stored). Each channel depends only on its own byte, so a pixel with all four
 * channels v and a colour with all three channels c, over every (v, c), covers the whole domain;
 * the colour also carries junk above bit 23, which must not reach the pixel. */
static void test_blend_exact_ends(void)
{
    uint8_t cov;
    const aer_glyph g = { .left = 0, .top = 0, .w = 1, .h = 1, .pitch = 1, .alpha = &cov };
    uint32_t one;
    aer_canvas c1 = { &one, 1, 1, 1 };
    int bad = 0;
    for (uint32_t v = 0; v < 256; v++)
        for (uint32_t c = 0; c < 256; c++) {
            uint32_t d = v * 0x01010101u, rgb = c * 0x010101u;
            cov = 0;
            one = d;
            aer_blend_mask(&c1, 0, 0, &g, rgb | 0x5a000000u);
            bad += one != d;
            cov = 255;
            one = d;
            aer_blend_mask(&c1, 0, 0, &g, rgb | 0x5a000000u);
            bad += one != (0xff000000u | rgb);
        }
    CHECK(bad == 0);
}

int main(void)
{
    test_blend_exact_ends();
    test_palette_contrast();
    test_row_basic();
    test_opacity_and_spans();
    test_box_joins();
    test_rounded_and_clip();
    if (failures) { fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    puts("render: all tests passed");
    return 0;
}
