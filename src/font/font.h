/* Font loading and glyph cache: fontconfig discovery, FreeType rasterization, per-codepoint
 * fallback. Produces aer_glyph coverage masks for the CPU renderer. One owner thread. */
#ifndef AER_FONT_H
#define AER_FONT_H
#include <stdbool.h>
#include <stdint.h>
#include "aer/render.h"

typedef struct aer_font aer_font;

/* family: fontconfig pattern (e.g. "monospace", "JetBrains Mono"). size_pt at 96 dpi,
 * multiplied by scale (output scale, may be fractional). NULL on failure. */
aer_font *aer_font_open(const char *family, double size_pt, double scale);
void aer_font_close(aer_font *f);
/* Startup skips fontconfig when a cached match is still valid and re-validates it on a
 * background thread. Poll from the owner thread: returns 1 once that validation finished and
 * chose different faces (the cache is already rewritten; the caller should re-open the font),
 * else 0. Non-blocking. */
int aer_font_check(aer_font *f);
/* Blocks until background validation (if any) has finished, so the caller may make
 * fontconfig calls, e.g. open another font, without two threads in fontconfig. */
void aer_font_quiesce(aer_font *f);
/* Change size/scale of an open font without re-matching (faces already chosen are kept).
 * Invalidates all glyph pointers previously returned. false on invalid arguments. */
bool aer_font_set_size(aer_font *f, double size_pt, double scale);

/* Cell metrics in device pixels. */
const aer_metrics *aer_font_metrics(const aer_font *f);

/* aer_glyph_fn-compatible lookup (ctx = aer_font *). Cached; NULL if no font has the glyph. */
const aer_glyph *aer_font_glyph(void *font, uint32_t cp, unsigned style);

/* Statistics for diagnostics. */
typedef struct aer_font_stats { size_t glyphs, bytes, faces; } aer_font_stats;
aer_font_stats aer_font_get_stats(const aer_font *f);

#endif
