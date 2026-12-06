/* Font loading and glyph cache: fontconfig discovery, FreeType rasterization, per-codepoint
 * fallback. Produces air_glyph coverage masks for the CPU renderer. One owner thread. */
#ifndef AIR_FONT_H
#define AIR_FONT_H
#include <stdbool.h>
#include <stdint.h>
#include "air/render.h"

typedef struct air_font air_font;

/* family: fontconfig pattern (e.g. "monospace", "JetBrains Mono"). size_pt at 96 dpi,
 * multiplied by scale (output scale, may be fractional). NULL on failure. */
air_font *air_font_open(const char *family, double size_pt, double scale);
void air_font_close(air_font *f);
/* Startup skips fontconfig when a cached match is still valid and re-validates it on a
 * background thread. Poll from the owner thread: returns 1 once that validation finished and
 * chose different faces (the cache is already rewritten; the caller should re-open the font),
 * else 0. Non-blocking. */
int air_font_check(air_font *f);
/* Blocks until background validation (if any) has finished, so the caller may make
 * fontconfig calls, e.g. open another font, without two threads in fontconfig. */
void air_font_quiesce(air_font *f);
/* Change size/scale of an open font without re-matching (faces already chosen are kept).
 * Invalidates all glyph pointers previously returned. false on invalid arguments. */
bool air_font_set_size(air_font *f, double size_pt, double scale);

/* Cell metrics in device pixels. */
const air_metrics *air_font_metrics(const air_font *f);

/* air_glyph_fn-compatible lookup (ctx = air_font *). Cached; NULL if no font has the glyph. */
const air_glyph *air_font_glyph(void *font, uint32_t cp, unsigned style);

/* Statistics for diagnostics. */
typedef struct air_font_stats { size_t glyphs, bytes, faces; } air_font_stats;
air_font_stats air_font_get_stats(const air_font *f);

#endif
