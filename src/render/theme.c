#include "nt/theme.h"

#include <math.h>
#include <string.h>

/* Original palettes for this project (not copied from any published theme). Tuned so every
 * ANSI foreground except black/bright-black meets WCAG AA (4.5:1) against the background;
 * enforced by tests/render/test_render.c. */
static const uint32_t dark16[16] = {
    0x1c1f25, 0xec7a83, 0x93cc7e, 0xe6c47f, 0x74a7f2, 0xc893e8, 0x63c7cc, 0xc9cdd5,
    0x5c6370, 0xf3929a, 0xabe096, 0xf1d699, 0x93bdf8, 0xd8adf1, 0x83d9dc, 0xf0f2f5,
};
static const uint32_t light16[16] = {
    0x22252b, 0xb5303c, 0x2f7a24, 0x7f5900, 0x2457b8, 0x7d34ab, 0x0d6e77, 0x5d626c,
    0x6f7480, 0xa82733, 0x276b1d, 0x6e4d00, 0x1d4ba3, 0x6d2b98, 0x0a5f67, 0x464a52,
};

static void fill_cube(nt_palette *p)
{
    static const uint8_t lv[6] = { 0, 95, 135, 175, 215, 255 };
    for (int i = 0; i < 216; i++)
        p->ansi[16 + i] = (uint32_t)lv[i / 36] << 16 | (uint32_t)lv[(i / 6) % 6] << 8 | lv[i % 6];
    for (int i = 0; i < 24; i++) {
        uint32_t g = (uint32_t)(8 + 10 * i);
        p->ansi[232 + i] = g << 16 | g << 8 | g;
    }
}

void nt_palette_init(nt_palette *p, enum nt_theme_id id)
{
    memset(p, 0, sizeof *p);
    fill_cube(p);
    if (id == NT_THEME_LIGHT) {
        memcpy(p->ansi, light16, sizeof light16);
        p->bg = 0xfafafb; p->fg = 0x23262d; p->cursor = 0x2c5fd0; p->cursor_text = 0xffffff;
        p->selection = 0xd3def5;
        p->surface = 0xf0f1f3; p->surface_raised = 0xffffff; p->border = 0xdcdee3;
        p->text = 0x23262d; p->text_muted = 0x666b75; p->accent = 0x2c5fd0;
        p->accent_text = 0xffffff; p->danger = 0xb5303c; p->focus_ring = 0x2c5fd0;
    } else {
        memcpy(p->ansi, dark16, sizeof dark16);
        p->bg = 0x121418; p->fg = 0xd7dae0; p->cursor = 0xe8eaef; p->cursor_text = 0x121418;
        p->selection = 0x2a3445;
        p->surface = 0x181b20; p->surface_raised = 0x1f232a; p->border = 0x2a2e36;
        p->text = 0xe3e5ea; p->text_muted = 0x8b919c; p->accent = 0x7aa5f5;
        p->accent_text = 0x0f1218; p->danger = 0xec7a83; p->focus_ring = 0x7aa5f5;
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

double nt_contrast(uint32_t a, uint32_t b)
{
    double la = luminance(a), lb = luminance(b);
    return la > lb ? (la + 0.05) / (lb + 0.05) : (lb + 0.05) / (la + 0.05);
}
