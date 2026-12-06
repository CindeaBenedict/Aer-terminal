/* CPU renderer: draws terminal rows into an XRGB/ARGB8888 buffer. No platform headers.
 * Glyph rasterization is supplied by the caller (FreeType in the GUI, a fake in tests).
 * Box-drawing and block elements (U+2500..U+259F) are drawn procedurally so they join
 * seamlessly at any cell size. */
#ifndef AIR_RENDER_H
#define AIR_RENDER_H
#include <stdbool.h>
#include <stdint.h>
#include "air/term.h"
#include "air/theme.h"

typedef struct air_canvas {
    uint32_t *px;      /* premultiplied ARGB8888, row-major */
    int w, h, stride;  /* stride in pixels */
} air_canvas;

typedef struct air_glyph {
    int left, top;         /* bitmap origin relative to pen position on the baseline */
    int w, h, pitch;       /* bitmap size; pitch in bytes */
    const uint8_t *alpha;  /* 8-bit coverage, or premultiplied BGRA if color; NULL if empty */
    bool color;            /* colour glyph (emoji): drawn as-is, not tinted */
} air_glyph;

enum { AIR_STYLE_BOLD = 1, AIR_STYLE_ITALIC = 2 };
/* Return the glyph for cp in style (AIR_STYLE_*), or NULL if none. Result is borrowed until the
 * next call. */
typedef const air_glyph *(*air_glyph_fn)(void *ctx, uint32_t cp, unsigned style);

typedef struct air_metrics {
    int cw, ch;        /* cell size in pixels */
    int ascent;        /* baseline offset from cell top */
    int line;          /* underline / box line thickness in pixels (>= 1) */
    int underline_y;   /* underline offset from cell top */
} air_metrics;

typedef struct air_render_ctx {
    air_canvas *cv;
    const air_metrics *m;
    const air_palette *pal;
    int ox, oy;              /* grid origin in pixels (padding) */
    uint8_t bg_alpha;        /* 255 = opaque */
    air_glyph_fn glyph;
    void *glyph_ctx;
    /* Optional: combining marks of a cell (e.g. air_term_marks); NULL = none drawn. */
    size_t (*marks)(void *ctx, const air_cell *c, uint32_t *out, size_t cap);
    void *marks_ctx;
} air_render_ctx;

/* Optional per-row highlight range [x0, x1) e.g. selection or search match. */
typedef struct air_span { int x0, x1; uint32_t bg; } air_span;

/* Draw one visible row. cursor_x < 0 = no cursor on this row. */
void air_render_row(const air_render_ctx *r, int y, const air_cell *row, int cols,
                   const air_span *spans, int nspans, int cursor_x, air_cursor cursor,
                   bool focused);

/* Primitives (also used by UI chrome). Colors are 0xRRGGBB; alpha 0..255. Clipped. */
void air_fill(air_canvas *cv, int x, int y, int w, int h, uint32_t rgb, uint8_t alpha);
void air_blend_mask(air_canvas *cv, int x, int y, const air_glyph *g, uint32_t rgb);
/* Rounded rectangle with antialiased corners. */
void air_fill_rounded(air_canvas *cv, int x, int y, int w, int h, int radius, uint32_t rgb,
                     uint8_t alpha);

/* Antialiased line segment of the given width (device px), e.g. interface icons. */
void air_stroke_line(air_canvas *cv, double x0, double y0, double x1, double y1, double width,
                    uint32_t rgb);

/* Resolve a cell colour against the palette. fg selects the default fg vs bg. */
uint32_t air_resolve_color(const air_palette *p, uint32_t c, bool fg);

/* Draw cp procedurally if it is a supported box/block character. Returns true if drawn. */
bool air_draw_box(air_canvas *cv, int x, int y, const air_metrics *m, uint32_t cp, uint32_t rgb);

#endif
