/* Glyph cache shared by the font backends (FreeType, Core Text): open-addressing table keyed by
 * cp << 2 | style with negative entries, bitmaps in a chunked arena. Header-only (static inline)
 * so the lookup stays inlined into aer_font_glyph, the per-cell hot path. */
#ifndef AER_GCACHE_H
#define AER_GCACHE_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "aer/render.h"

#define GCACHE_CHUNK (256u * 1024u)

typedef struct gc_entry {
    uint32_t key;  /* cp << 2 | style; 0 = empty slot (cp 0 never cached) */
    bool missing;  /* negative cache */
    aer_glyph g;
} gc_entry;

typedef struct gc_chunk { struct gc_chunk *next; size_t used; uint8_t data[]; } gc_chunk;

typedef struct gcache {
    gc_entry *tab;
    size_t cap, count; /* cap: power of two */
    gc_chunk *arena;
    size_t arena_bytes;
} gcache;

static inline bool gcache_init(gcache *c)
{
    memset(c, 0, sizeof *c);
    c->cap = 1024;
    c->tab = calloc(c->cap, sizeof *c->tab);
    return c->tab != NULL;
}

static inline void gcache_clear(gcache *c)
{
    for (gc_chunk *k = c->arena, *n; k; k = n) { n = k->next; free(k); }
    c->arena = NULL;
    c->arena_bytes = 0;
    if (c->tab) memset(c->tab, 0, c->cap * sizeof *c->tab);
    c->count = 0;
}

static inline void gcache_free(gcache *c)
{
    gcache_clear(c);
    free(c->tab);
    c->tab = NULL;
}

/* Bitmap memory valid until gcache_clear. NULL if n exceeds a chunk or allocation fails. */
static inline uint8_t *gcache_alloc(gcache *c, size_t n)
{
    if (n > GCACHE_CHUNK) return NULL;
    if (!c->arena || c->arena->used + n > GCACHE_CHUNK) {
        gc_chunk *k = malloc(sizeof *k + GCACHE_CHUNK);
        if (!k) return NULL;
        k->next = c->arena;
        k->used = 0;
        c->arena = k;
        c->arena_bytes += GCACHE_CHUNK;
    }
    uint8_t *p = c->arena->data + c->arena->used;
    c->arena->used += n;
    return p;
}

static inline uint32_t gcache_hash(uint32_t k)
{
    k ^= k >> 16; k *= 0x7feb352dU; k ^= k >> 15; k *= 0x846ca68bU; k ^= k >> 16;
    return k;
}

static inline bool gcache_grow(gcache *c)
{
    size_t ncap = c->cap * 2;
    gc_entry *ntab = calloc(ncap, sizeof *ntab);
    if (!ntab) return false;
    for (size_t i = 0; i < c->cap; i++) {
        if (!c->tab[i].key) continue;
        size_t j = gcache_hash(c->tab[i].key) & (ncap - 1);
        while (ntab[j].key) j = (j + 1) & (ncap - 1);
        ntab[j] = c->tab[i];
    }
    free(c->tab);
    c->tab = ntab;
    c->cap = ncap;
    return true;
}

/* Entry for key: existing (*fresh = false) or newly claimed with key set (*fresh = true; the
 * caller fills g and missing). NULL only if the table cannot grow. Load factor <= 3/4. */
static inline gc_entry *gcache_slot(gcache *c, uint32_t key, bool *fresh)
{
    size_t i = gcache_hash(key) & (c->cap - 1);
    while (c->tab[i].key) {
        if (c->tab[i].key == key) { *fresh = false; return &c->tab[i]; }
        i = (i + 1) & (c->cap - 1);
    }
    if ((c->count + 1) * 4 > c->cap * 3) {
        if (!gcache_grow(c)) return NULL;
        i = gcache_hash(key) & (c->cap - 1);
        while (c->tab[i].key) i = (i + 1) & (c->cap - 1);
    }
    gc_entry *e = &c->tab[i];
    e->key = key;
    c->count++;
    *fresh = true;
    return e;
}

/* Code points drawn from the colour emoji font when it has them (emoji presentation). */
static inline bool gcache_emoji_presentation(uint32_t cp)
{
    return (cp >= 0x1f300 && cp <= 0x1f5ff) || (cp >= 0x1f600 && cp <= 0x1f64f) ||
           (cp >= 0x1f680 && cp <= 0x1f6ff) || (cp >= 0x1f900 && cp <= 0x1f9ff) ||
           (cp >= 0x1fa70 && cp <= 0x1faff) || (cp >= 0x1f1e6 && cp <= 0x1f1ff) ||
           (cp >= 0x2600 && cp <= 0x26ff && aer_wcwidth(cp) == 2) ||
           (cp >= 0x2700 && cp <= 0x27bf && aer_wcwidth(cp) == 2);
}

/* Colour (BGRA, premultiplied) bitmap src (sw x sh, pitch bytes) -> glyph fitting the code
 * point's cell span (cells x cw by ch), box-filter downscaled, centred vertically. */
static inline bool gcache_colour(gcache *c, const aer_metrics *m, int cells, const uint8_t *src, int sw, int sh,
                                 int pitch, aer_glyph *out)
{
    double sx = (double)(cells * m->cw) / sw, sy = (double)m->ch / sh;
    double sc = sx < sy ? sx : sy;
    if (sc > 1.0) sc = 1.0;
    int dw = (int)(sw * sc + 0.5), dh = (int)(sh * sc + 0.5);
    if (dw < 1) dw = 1;
    if (dh < 1) dh = 1;
    uint8_t *dst = gcache_alloc(c, (size_t)dw * (size_t)dh * 4);
    if (!dst) return false;
    for (int y = 0; y < dh; y++) {
        int y0 = y * sh / dh, y1 = (y + 1) * sh / dh;
        if (y1 <= y0) y1 = y0 + 1;
        for (int x = 0; x < dw; x++) {
            int x0 = x * sw / dw, x1 = (x + 1) * sw / dw;
            if (x1 <= x0) x1 = x0 + 1;
            unsigned acc[4] = { 0, 0, 0, 0 }, n = 0;
            for (int yy = y0; yy < y1; yy++)
                for (int xx = x0; xx < x1; xx++, n++)
                    for (int k = 0; k < 4; k++) acc[k] += src[(ptrdiff_t)yy * pitch + xx * 4 + k];
            for (int k = 0; k < 4; k++) dst[((size_t)y * (size_t)dw + (size_t)x) * 4 + (size_t)k] = (uint8_t)(acc[k] / n);
        }
    }
    *out = (aer_glyph){ .left = (cells * m->cw - dw) / 2, .top = m->ascent - (m->ch - dh) / 2,
                       .w = dw, .h = dh, .pitch = dw * 4, .alpha = dst, .color = true };
    return true;
}

#endif
