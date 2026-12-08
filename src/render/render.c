#include "aer/render.h"

#include <math.h>
#include <stddef.h>

static inline uint32_t div255(uint32_t x) { return (x + 1 + (x >> 8)) >> 8; }

/* Blend premultiplied source colour rgb with coverage a over pixel d (premultiplied). */
static inline uint32_t blend(uint32_t d, uint32_t rgb, uint32_t a)
{
    uint32_t ia = 255 - a;
    uint32_t r = div255((rgb >> 16 & 0xff) * a + (d >> 16 & 0xff) * ia);
    uint32_t g = div255((rgb >> 8 & 0xff) * a + (d >> 8 & 0xff) * ia);
    uint32_t b = div255((rgb & 0xff) * a + (d & 0xff) * ia);
    uint32_t al = a + div255((d >> 24) * ia);
    return al << 24 | r << 16 | g << 8 | b;
}

static bool clip(const aer_canvas *cv, int *x, int *y, int *w, int *h)
{
    if (*x < 0) { *w += *x; *x = 0; }
    if (*y < 0) { *h += *y; *y = 0; }
    if (*x + *w > cv->w) *w = cv->w - *x;
    if (*y + *h > cv->h) *h = cv->h - *y;
    return *w > 0 && *h > 0;
}

void aer_fill(aer_canvas *cv, int x, int y, int w, int h, uint32_t rgb, uint8_t alpha)
{
    if (!clip(cv, &x, &y, &w, &h) || !alpha) return;
    uint32_t px;
    if (alpha == 255) px = 0xff000000u | (rgb & 0xffffff);
    else px = (uint32_t)alpha << 24 | div255((rgb >> 16 & 0xff) * alpha) << 16 |
              div255((rgb >> 8 & 0xff) * alpha) << 8 | div255((rgb & 0xff) * alpha);
    for (int j = 0; j < h; j++) {
        uint32_t *row = cv->px + (ptrdiff_t)(y + j) * cv->stride + x;
        for (int i = 0; i < w; i++) row[i] = px;
    }
}

/* Source-over fill with partial alpha (for shades and translucent overlays). */
static void fill_over(aer_canvas *cv, int x, int y, int w, int h, uint32_t rgb, uint32_t a)
{
    if (!clip(cv, &x, &y, &w, &h)) return;
    for (int j = 0; j < h; j++) {
        uint32_t *row = cv->px + (ptrdiff_t)(y + j) * cv->stride + x;
        for (int i = 0; i < w; i++) row[i] = blend(row[i], rgb, a);
    }
}

void aer_blend_mask(aer_canvas *cv, int x, int y, const aer_glyph *g, uint32_t rgb)
{
    if (!g || !g->alpha) return;
    rgb &= 0xffffff;
    int x0 = x, y0 = y, w = g->w, h = g->h;
    if (!clip(cv, &x0, &y0, &w, &h)) return;
    if (g->color) {
        for (int j = 0; j < h; j++) {
            const uint8_t *src = g->alpha + (ptrdiff_t)(y0 - y + j) * g->pitch + (ptrdiff_t)(x0 - x) * 4;
            uint32_t *dst = cv->px + (ptrdiff_t)(y0 + j) * cv->stride + x0;
            for (int i = 0; i < w; i++) {
                const uint8_t *s4 = src + 4 * i; /* B G R A, premultiplied */
                uint32_t a = s4[3], ia = 255 - a, d = dst[i];
                if (!a) continue;
                uint32_t r = s4[2] + div255((d >> 16 & 0xff) * ia);
                uint32_t gg = s4[1] + div255((d >> 8 & 0xff) * ia);
                uint32_t b = s4[0] + div255((d & 0xff) * ia);
                uint32_t al = a + div255((d >> 24) * ia);
                dst[i] = al << 24 | (r > 255 ? 255 : r) << 16 | (gg > 255 ? 255 : gg) << 8 | (b > 255 ? 255 : b);
            }
        }
        return;
    }
    for (int j = 0; j < h; j++) {
        const uint8_t *src = g->alpha + (ptrdiff_t)(y0 - y + j) * g->pitch + (x0 - x);
        uint32_t *dst = cv->px + (ptrdiff_t)(y0 + j) * cv->stride + x0;
        /* Branch-free, so it vectorises: blend() is exactly the identity at coverage 0 and exactly
         * 0xff000000|rgb at 255, because div255(255x) == x for x in 0..255 (proof: E20 in
         * docs/performance/EXPERIMENTS.md; exhaustive check in tests/render). */
#if defined(__clang__)
        for (int i = 0; i < w; i++) dst[i] = blend(dst[i], rgb, src[i]);
#else
        /* GCC vectorises the loop above only 4 wide and runs 52-64 % more instructions per frame
         * (EXPERIMENTS.md, E20 on Linux); keep the pre-E20 branches, which give the same pixels,
         * until native Linux timing decides. */
        for (int i = 0; i < w; i++) {
            uint32_t a = src[i];
            if (a == 255) dst[i] = 0xff000000u | rgb;
            else if (a) dst[i] = blend(dst[i], rgb, a);
        }
#endif
    }
}

void aer_fill_rounded(aer_canvas *cv, int x, int y, int w, int h, int radius, uint32_t rgb,
                     uint8_t alpha)
{
    if (radius * 2 > w) radius = w / 2;
    if (radius * 2 > h) radius = h / 2;
    if (radius <= 0) { fill_over(cv, x, y, w, h, rgb, alpha); return; }
    fill_over(cv, x, y + radius, w, h - 2 * radius, rgb, alpha);
    for (int j = 0; j < radius; j++) {
        for (int pass = 0; pass < 2; pass++) {
            int py = pass ? y + h - 1 - j : y + j;
            if (py < 0 || py >= cv->h) continue;
            double dy = radius - j - 0.5;
            for (int i = 0; i < w; i++) {
                int px = x + i;
                if (px < 0 || px >= cv->w) continue;
                double dx = i < radius ? radius - i - 0.5 : (i >= w - radius ? i - (w - radius) + 0.5 : 0);
                double cov = (i < radius || i >= w - radius) ? radius - sqrt(dx * dx + dy * dy) + 0.5 : 1.0;
                if (cov <= 0) continue;
                if (cov > 1) cov = 1;
                uint32_t *d = cv->px + (ptrdiff_t)py * cv->stride + px;
                *d = blend(*d, rgb, (uint32_t)(cov * alpha + 0.5));
            }
        }
    }
}

void aer_stroke_line(aer_canvas *cv, double x0, double y0, double x1, double y1, double width,
                    uint32_t rgb)
{
    double hw = width / 2.0;
    int bx0 = (int)floor((x0 < x1 ? x0 : x1) - hw - 1), bx1 = (int)ceil((x0 > x1 ? x0 : x1) + hw + 1);
    int by0 = (int)floor((y0 < y1 ? y0 : y1) - hw - 1), by1 = (int)ceil((y0 > y1 ? y0 : y1) + hw + 1);
    if (bx0 < 0) bx0 = 0;
    if (by0 < 0) by0 = 0;
    if (bx1 > cv->w) bx1 = cv->w;
    if (by1 > cv->h) by1 = cv->h;
    double dx = x1 - x0, dy = y1 - y0, len2 = dx * dx + dy * dy;
    for (int y = by0; y < by1; y++) {
        for (int x = bx0; x < bx1; x++) {
            double px = x + 0.5 - x0, py = y + 0.5 - y0;
            double t = len2 > 0 ? (px * dx + py * dy) / len2 : 0;
            if (t < 0) t = 0;
            if (t > 1) t = 1;
            double ex = px - t * dx, ey = py - t * dy;
            double cov = hw + 0.5 - sqrt(ex * ex + ey * ey);
            if (cov <= 0) continue;
            if (cov > 1) cov = 1;
            uint32_t *d = cv->px + (ptrdiff_t)y * cv->stride + x;
            *d = blend(*d, rgb, (uint32_t)(cov * 255 + 0.5));
        }
    }
}

uint32_t aer_resolve_color(const aer_palette *p, uint32_t c, bool fg)
{
    switch (AER_COLOR_KIND(c)) {
    case AER_COLOR_KIND_PALETTE: return p->ansi[c & 0xff];
    case AER_COLOR_KIND_RGB: return c & 0xffffff;
    default: return fg ? p->fg : p->bg;
    }
}

static uint32_t mix(uint32_t a, uint32_t b, uint32_t t /* 0..255 weight of a */)
{
    return div255((a >> 16 & 0xff) * t + (b >> 16 & 0xff) * (255 - t)) << 16 |
           div255((a >> 8 & 0xff) * t + (b >> 8 & 0xff) * (255 - t)) << 8 |
           div255((a & 0xff) * t + (b & 0xff) * (255 - t));
}

/* ---- box drawing ---- */

/* Arms "urdl": 0 none, 1 light, 2 heavy, 3 double. Index cp - 0x2500, for 0x2500..0x257f. */
static const char box_arms[128][5] = {
    "0101","0202","1010","2020","0101","0202","1010","2020","0101","0202","1010","2020",
    "0110","0210","0120","0220","0011","0012","0021","0022","1100","1200","2100","2200",
    "1001","1002","2001","2002","1110","1210","2110","1120","2120","2210","1220","2220",
    "1011","1012","2011","1021","2021","2012","1022","2022","0111","0112","0211","0212",
    "0121","0122","0221","0222","1101","1102","1201","1202","2101","2102","2201","2202",
    "1111","1112","1211","1212","2111","1121","2121","2112","2211","1122","1221","2212",
    "1222","2122","2221","2222","0101","0202","1010","2020",
    "0303","3030","0310","0130","0330","0013","0031","0033","1300","3100","3300","1003",
    "3001","3003","1310","3130","3330","1013","3031","3033","0313","0131","0333","1303",
    "3101","3303","1313","3131","3333",
    "arc","arc","arc","arc", /* 256d..2570 rounded corners */
    "", "", "",              /* 2571..2573 diagonals: font fallback */
    "0001","1000","0100","0010","0002","2000","0200","0020","0201","1020","0102","2010",
};

static void draw_arms(aer_canvas *cv, int x, int y, const aer_metrics *m, const char *a, uint32_t c)
{
    int t1 = m->line, t2 = m->line * 2 + (m->line == 1);
    int cx = x + m->cw / 2, cy = y + m->ch / 2;
    int tw[4]; /* thickness per arm */
    int maxv = 0, maxh = 0;
    for (int i = 0; i < 4; i++) {
        tw[i] = a[i] == '1' ? t1 : a[i] == '2' ? t2 : a[i] == '3' ? t1 * 3 : 0;
        if (i % 2 == 0 && tw[i] > maxv) maxv = tw[i];
        if (i % 2 == 1 && tw[i] > maxh) maxh = tw[i];
    }
    for (int i = 0; i < 4; i++) {
        if (!tw[i]) continue;
        bool dbl = a[i] == '3';
        int t = dbl ? t1 : tw[i];
        int offs[2] = { dbl ? -t1 : 0, dbl ? t1 : 0 };
        for (int k = 0; k < (dbl ? 2 : 1); k++) {
            int o = offs[k];
            if (i == 0) /* up */
                aer_fill(cv, cx - t / 2 + o, y, t, cy - y + (maxh + 1) / 2, c, 255);
            else if (i == 2) /* down */
                aer_fill(cv, cx - t / 2 + o, cy - maxh / 2, t, y + m->ch - (cy - maxh / 2), c, 255);
            else if (i == 1) /* right */
                aer_fill(cv, cx - maxv / 2, cy - t / 2 + o, x + m->cw - (cx - maxv / 2), t, c, 255);
            else /* left */
                aer_fill(cv, x, cy - t / 2 + o, cx - x + (maxv + 1) / 2, t, c, 255);
        }
    }
}

/* Rounded corner: quarter arc of radius r joining the two arms. q: 0 ╭ 1 ╮ 2 ╯ 3 ╰ */
static void draw_arc(aer_canvas *cv, int x, int y, const aer_metrics *m, int q, uint32_t c)
{
    double t = m->line;
    /* Same centre as straight arms: integer fills cover [c - t/2, c - t/2 + t). */
    double cx = x + m->cw / 2 - m->line / 2 + t / 2, cy = y + m->ch / 2 - m->line / 2 + t / 2;
    double r = (m->cw < m->ch ? m->cw : m->ch) / 2.0;
    double ax = (q == 0 || q == 3) ? cx + r : cx - r; /* arc centre */
    double ay = (q == 0 || q == 1) ? cy + r : cy - r;
    for (int j = 0; j < m->ch; j++) {
        for (int i = 0; i < m->cw; i++) {
            double px = x + i + 0.5, py = y + j + 0.5;
            bool in_q = ((q == 0 || q == 3) ? px <= ax : px >= ax) && ((q == 0 || q == 1) ? py <= ay : py >= ay);
            double cov;
            if (in_q) {
                double d = fabs(sqrt((px - ax) * (px - ax) + (py - ay) * (py - ay)) - r);
                cov = t / 2 + 0.5 - d;
            } else { /* straight continuation from arc end to cell edge */
                bool vert = (q == 0 || q == 1) ? py > ay : py < ay;
                double d = vert ? fabs(px - cx) : fabs(py - cy);
                bool on_arm = vert ? ((q == 0 || q == 3) ? px <= ax : px >= ax) : ((q == 0 || q == 1) ? py <= ay : py >= ay);
                cov = on_arm ? t / 2 + 0.5 - d : 0;
            }
            if (cov <= 0) continue;
            if (cov > 1) cov = 1;
            int X = x + i, Y = y + j;
            if (X < 0 || Y < 0 || X >= cv->w || Y >= cv->h) continue;
            uint32_t *d = cv->px + (ptrdiff_t)Y * cv->stride + X;
            *d = blend(*d, c, (uint32_t)(cov * 255 + 0.5));
        }
    }
}

bool aer_draw_box(aer_canvas *cv, int x, int y, const aer_metrics *m, uint32_t cp, uint32_t c)
{
    int cw = m->cw, ch = m->ch;
    if (cp >= 0x2500 && cp <= 0x257f) {
        const char *a = box_arms[cp - 0x2500];
        if (!a[0]) return false;
        if (a[0] == 'a') draw_arc(cv, x, y, m, (int)(cp - 0x256d), c);
        else draw_arms(cv, x, y, m, a, c);
        return true;
    }
    if (cp < 0x2580 || cp > 0x259f) return false;
    if (cp == 0x2580) aer_fill(cv, x, y, cw, ch / 2, c, 255);
    else if (cp <= 0x2588) { int h = ch * (int)(cp - 0x2580) / 8; aer_fill(cv, x, y + ch - h, cw, h, c, 255); }
    else if (cp <= 0x258f) aer_fill(cv, x, y, cw * (int)(0x2590 - cp) / 8, ch, c, 255);
    else if (cp == 0x2590) aer_fill(cv, x + cw / 2, y, cw - cw / 2, ch, c, 255);
    else if (cp <= 0x2593) fill_over(cv, x, y, cw, ch, c, 64u * (cp - 0x2590));
    else if (cp == 0x2594) aer_fill(cv, x, y, cw, (ch + 7) / 8, c, 255);
    else if (cp == 0x2595) aer_fill(cv, x + cw - (cw + 7) / 8, y, (cw + 7) / 8, ch, c, 255);
    else {
        static const uint8_t quad[10] = { 4, 8, 1, 1 | 4 | 8, 1 | 8, 1 | 2 | 4, 1 | 2 | 8, 2, 2 | 4, 2 | 4 | 8 };
        uint8_t q = quad[cp - 0x2596];
        int hw = cw / 2, hh = ch / 2;
        if (q & 1) aer_fill(cv, x, y, hw, hh, c, 255);
        if (q & 2) aer_fill(cv, x + hw, y, cw - hw, hh, c, 255);
        if (q & 4) aer_fill(cv, x, y + hh, hw, ch - hh, c, 255);
        if (q & 8) aer_fill(cv, x + hw, y + hh, cw - hw, ch - hh, c, 255);
    }
    return true;
}

/* ---- rows ---- */

void aer_render_row(const aer_render_ctx *r, int y, const aer_cell *row, int cols,
                   const aer_span *spans, int nspans, int cursor_x, aer_cursor cursor,
                   bool focused)
{
    const aer_metrics *m = r->m;
    const aer_palette *p = r->pal;
    int py = r->oy + y * m->ch;
    /* Row-band canvas: glyph overhang may cross columns but never into other rows, so
     * damage stays row-granular. */
    if (py >= r->cv->h || py + m->ch <= 0) return;
    aer_canvas band = { r->cv->px + (ptrdiff_t)py * r->cv->stride, r->cv->w, m->ch, r->cv->stride };
    if (py < 0 || py + m->ch > r->cv->h) return; /* partial rows: caller sizes grid to fit */

    bool block_cursor = cursor_x >= 0 && cursor_x < cols && cursor.visible && focused &&
                        cursor.style == AER_CURSOR_BLOCK;

    /* Pass 1: backgrounds, merged into runs. */
    int run_x = 0;
    uint32_t run_c = 0;
    uint8_t run_a = 0;
    for (int x = 0; x <= cols; x++) {
        uint32_t bgc = 0;
        uint8_t a = 255;
        if (x < cols) {
            const aer_cell *c = &row[x];
            bool inv = aer_cell_attrs(c) & AER_ATTR_INVERSE;
            uint32_t bgv = inv ? aer_cell_fg(c) : aer_cell_bg(c);
            bgc = aer_resolve_color(p, bgv, inv);
            /* Default background honours opacity; explicit colours stay opaque. */
            if (!inv && AER_COLOR_KIND(aer_cell_bg(c)) == AER_COLOR_KIND_DEFAULT) a = r->bg_alpha;
            for (int s = 0; s < nspans; s++)
                if (x >= spans[s].x0 && x < spans[s].x1) { bgc = spans[s].bg; a = 255; }
            if (block_cursor && x == cursor_x) { bgc = p->cursor; a = 255; }
        }
        if (x == cols || x == 0 || bgc != run_c || a != run_a) {
            if (x > run_x) aer_fill(&band, r->ox + run_x * m->cw, 0, (x - run_x) * m->cw, m->ch, run_c, run_a);
            run_x = x;
            run_c = bgc;
            run_a = a;
        }
    }

    /* Pass 2: glyphs and decorations. */
    for (int x = 0; x < cols; x++) {
        const aer_cell *c = &row[x];
        if (aer_cell_flags(c) & AER_CELL_WIDE_SPACER) continue;
        bool inv = aer_cell_attrs(c) & AER_ATTR_INVERSE;
        uint32_t fgc = aer_resolve_color(p, inv ? aer_cell_bg(c) : aer_cell_fg(c), !inv);
        if (block_cursor && x == cursor_x) fgc = p->cursor_text;
        else if (aer_cell_attrs(c) & AER_ATTR_DIM) fgc = mix(fgc, aer_resolve_color(p, aer_cell_bg(c), false), 150);
        int px = r->ox + x * m->cw;
        if (aer_cell_cp(c) > ' ' && !(aer_cell_attrs(c) & AER_ATTR_HIDDEN)) {
            if (!aer_draw_box(&band, px, 0, m, aer_cell_cp(c), fgc)) {
                unsigned style = (aer_cell_attrs(c) & AER_ATTR_BOLD ? AER_STYLE_BOLD : 0u) |
                                 (aer_cell_attrs(c) & AER_ATTR_ITALIC ? AER_STYLE_ITALIC : 0u);
                const aer_glyph *g = r->glyph ? r->glyph(r->glyph_ctx, aer_cell_cp(c), style) : NULL;
                if (g) aer_blend_mask(&band, px + g->left, m->ascent - g->top, g, fgc);
            }
        }
        int cells = (aer_cell_flags(c) & AER_CELL_WIDE) ? 2 : 1;
        if (aer_cell_mark_id(c) && r->marks && r->glyph && !(aer_cell_attrs(c) & AER_ATTR_HIDDEN)) {
            /* No shaping: a zero-advance mark with a negative left bearing is designed for the pen
             * position after its base; otherwise it is placed at the cell origin. */
            uint32_t mk[AER_MAX_MARKS];
            size_t n = r->marks(r->marks_ctx, c, mk, AER_MAX_MARKS);
            unsigned style = (aer_cell_attrs(c) & AER_ATTR_BOLD ? AER_STYLE_BOLD : 0u) |
                             (aer_cell_attrs(c) & AER_ATTR_ITALIC ? AER_STYLE_ITALIC : 0u);
            for (size_t i = 0; i < n && i < AER_MAX_MARKS; i++) {
                const aer_glyph *g = r->glyph(r->glyph_ctx, mk[i], style);
                if (!g || !g->alpha) continue;
                int pen = g->left < 0 ? px + cells * m->cw : px;
                aer_blend_mask(&band, pen + g->left, m->ascent - g->top, g, fgc);
            }
        }
        if (aer_cell_attrs(c) & AER_ATTR_UNDERLINE)
            aer_fill(&band, px, m->underline_y, cells * m->cw, m->line, fgc, 255);
        if (aer_cell_attrs(c) & AER_ATTR_STRIKE)
            aer_fill(&band, px, m->ascent - m->ch / 4, cells * m->cw, m->line, fgc, 255);
    }

    /* Pass 3: non-block or unfocused cursor. */
    if (cursor_x >= 0 && cursor_x < cols && cursor.visible && !block_cursor) {
        int px = r->ox + cursor_x * m->cw;
        int w = (aer_cell_flags(&row[cursor_x]) & AER_CELL_WIDE) ? 2 * m->cw : m->cw;
        int t = m->line > 1 ? m->line : 2;
        if (!focused) { /* hollow block */
            aer_fill(&band, px, 0, w, m->line, p->cursor, 255);
            aer_fill(&band, px, m->ch - m->line, w, m->line, p->cursor, 255);
            aer_fill(&band, px, 0, m->line, m->ch, p->cursor, 255);
            aer_fill(&band, px + w - m->line, 0, m->line, m->ch, p->cursor, 255);
        } else if (cursor.style == AER_CURSOR_BAR) {
            aer_fill(&band, px, 0, t, m->ch, p->cursor, 255);
        } else {
            aer_fill(&band, px, m->ch - t, w, t, p->cursor, 255);
        }
    }
}
