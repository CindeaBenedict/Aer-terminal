/* Font loading and glyph cache: fontconfig discovery, FreeType rasterization, per-codepoint
 * fallback. Produces nt_glyph coverage masks for the CPU renderer. One owner thread. */
#ifndef NT_FONT_H
#define NT_FONT_H
#include <stdbool.h>
#include <stdint.h>
#include "nt/render.h"

typedef struct nt_font nt_font;

/* family: fontconfig pattern (e.g. "monospace", "JetBrains Mono"). size_pt at 96 dpi,
 * multiplied by scale (output scale, may be fractional). NULL on failure. */
nt_font *nt_font_open(const char *family, double size_pt, double scale);
void nt_font_close(nt_font *f);
/* Startup skips fontconfig when a cached match is still valid and re-validates it on a
 * background thread. Poll from the owner thread: returns 1 once that validation finished and
 * chose different faces (the cache is already rewritten; the caller should re-open the font),
 * else 0. Non-blocking. */
int nt_font_check(nt_font *f);
/* Blocks until background validation (if any) has finished, so the caller may make
 * fontconfig calls, e.g. open another font, without two threads in fontconfig. */
void nt_font_quiesce(nt_font *f);
/* Change size/scale of an open font without re-matching (faces already chosen are kept).
 * Invalidates all glyph pointers previously returned. false on invalid arguments. */
bool nt_font_set_size(nt_font *f, double size_pt, double scale);

/* Cell metrics in device pixels. */
const nt_metrics *nt_font_metrics(const nt_font *f);

/* nt_glyph_fn-compatible lookup (ctx = nt_font *). Cached; NULL if no font has the glyph. */
const nt_glyph *nt_font_glyph(void *font, uint32_t cp, unsigned style);

/* Statistics for diagnostics. */
typedef struct nt_font_stats { size_t glyphs, bytes, faces; } nt_font_stats;
nt_font_stats nt_font_get_stats(const nt_font *f);

#endif
