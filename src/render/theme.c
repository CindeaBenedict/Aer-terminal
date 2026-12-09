#include "aer/theme.h"

#include <math.h>
#include <string.h>

/* aer palettes, derived from the brand assets (data/logos/): graphite (icon body #383943), silver
 * (glyph #a5a9b3..#c7cad2), frosted white, and Swiss red (wordmark dot #da0f13/#e1161a), which
 * is used sparingly as the accent. Original (not copied from any published theme). Tuned so every
 * ANSI foreground except black/bright-black meets WCAG AA (4.5:1) against the background;
 * enforced by tests/render/test_render.c. */
static const uint32_t dark16[16] = {
    0x25262c, 0xf0686c, 0x93cc7e, 0xe6c47f, 0x74a7f2, 0xc893e8, 0x63c7cc, 0xc7cad2,
    0x60636d, 0xf58b8e, 0xabe096, 0xf1d699, 0x93bdf8, 0xd8adf1, 0x83d9dc, 0xf4f5f7,
};
static const uint32_t light16[16] = {
    0x1b1c21, 0xc4161a, 0x2f7a24, 0x7f5900, 0x2457b8, 0x7d34ab, 0x0d6e77, 0x5f636d,
    0x6f727b, 0xa8121a, 0x276b1d, 0x6e4d00, 0x1d4ba3, 0x6d2b98, 0x0a5f67, 0x3f424a,
};

static void fill_cube(aer_palette *p)
{
    static const uint8_t lv[6] = { 0, 95, 135, 175, 215, 255 };
    for (int i = 0; i < 216; i++)
        p->ansi[16 + i] = (uint32_t)lv[i / 36] << 16 | (uint32_t)lv[(i / 6) % 6] << 8 | lv[i % 6];
    for (int i = 0; i < 24; i++) {
        uint32_t g = (uint32_t)(8 + 10 * i);
        p->ansi[232 + i] = g << 16 | g << 8 | g;
    }
}

void aer_palette_init(aer_palette *p, enum aer_theme_id id)
{
    memset(p, 0, sizeof *p);
    fill_cube(p);
    if (id == AER_THEME_LIGHT) {
        memcpy(p->ansi, light16, sizeof light16);
        /* Design system (docs/design/DESIGN_SYSTEM.md), light: background #F8F9FA, frame #E9EAED,
         * elevated #FFFFFF, borders #D5D8DE, text #17181C / #626873, accent #D52B27. */
        p->bg = 0xf8f9fa; p->fg = 0x17181c; p->cursor = 0x17181c; p->cursor_text = 0xf8f9fa;
        p->selection = 0xd5d8de; p->match = 0xbcc0cb;
        p->surface = 0xe9eaed; p->surface_raised = 0xffffff; p->border = 0xd5d8de;
        p->text = 0x17181c; p->text_muted = 0x626873; p->accent = 0xd52b27;
        p->accent_text = 0xffffff; p->danger = 0xb3121a; p->focus_ring = 0x17181c;
    } else {
        memcpy(p->ansi, dark16, sizeof dark16);
        /* Design system, dark: background #101114, frame #181A1F, elevated #22242A, borders #343740,
         * text #F2F3F5 / #9297A3, accent #FF3038. Terminal text stays a step softer than UI text. */
        p->bg = 0x101114; p->fg = 0xdfe1e6; p->cursor = 0xf2f3f5; p->cursor_text = 0x101114;
        p->selection = 0x343740; p->match = 0x4a4d58;
        p->surface = 0x181a1f; p->surface_raised = 0x22242a; p->border = 0x343740;
        p->text = 0xf2f3f5; p->text_muted = 0x9297a3; p->accent = 0xff3038;
        p->accent_text = 0x101114; /* white on #FF3038 is 3.7:1; ink reaches 5.2:1 (AA) */ p->danger = 0xff3038; p->focus_ring = 0xf2f3f5;
    }
}

static double lin(uint32_t c8)
{
    double c = c8 / 255.0;
    return c <= 0.04045 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4);
}

static double luminance(uint32_t rgb)
{
    return 0.2126 * lin(rgb >> 16 & 0xff) + 0.7152 * lin(rgb >> 8 & 0xff) + 0.0722 * lin(rgb & 0xff);
}

double aer_contrast(uint32_t a, uint32_t b)
{
    double la = luminance(a), lb = luminance(b);
    return la > lb ? (la + 0.05) / (lb + 0.05) : (lb + 0.05) / (la + 0.05);
}
