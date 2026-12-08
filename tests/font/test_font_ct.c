/* Core Text backend (macOS): glyph bitmaps are cropped to their ink (E21), so every edge row and
 * column of a grey glyph holds non-zero coverage; blank glyphs carry no bitmap. */
#include "font.h"

#include <stdio.h>

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static bool row_inked(const aer_glyph *g, int y)
{
    for (int x = 0; x < g->w; x++) if (g->alpha[y * g->pitch + x]) return true;
    return false;
}

static bool col_inked(const aer_glyph *g, int x)
{
    for (int y = 0; y < g->h; y++) if (g->alpha[y * g->pitch + x]) return true;
    return false;
}

int main(void)
{
    static const uint32_t extra[] = { 0xe9, 0x3a9, 0x416, 0x4e2d, 0x2192, 0x2026 };
    for (int s = 1; s <= 2; s++) {
        aer_font *f = aer_font_open("monospace", 11, s);
        CHECK(f != NULL);
        if (!f) break;
        int n = 0;
        for (uint32_t i = 0; i < 0x5e + sizeof extra / sizeof extra[0]; i++) {
            uint32_t cp = i < 0x5e ? 0x21 + i : extra[i - 0x5e];
            const aer_glyph *g = aer_font_glyph(f, cp, 0);
            if (!g || !g->alpha || g->color) continue;
            n++;
            CHECK(g->w > 0 && g->h > 0 && g->pitch == g->w);
            CHECK(row_inked(g, 0) && row_inked(g, g->h - 1) && col_inked(g, 0) && col_inked(g, g->w - 1));
        }
        CHECK(n >= 0x5e); /* every printable ASCII glyph has ink */
        const aer_glyph *sp = aer_font_glyph(f, ' ', 0);
        CHECK(sp && !sp->alpha); /* blank */
        aer_font_close(f);
    }
    if (failures) { fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    puts("font_ct: all tests passed");
    return 0;
}
