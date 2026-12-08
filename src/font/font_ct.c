/* Core Text font backend (macOS): implements font.h with system font matching and fallback,
 * rasterising into the shared glyph cache (gcache.h). See docs/engineering/MACOS-PORT.md §4.
 * Sizes: on macOS a point is one logical pixel (72 dpi), the platform convention, so size 11 is
 * Terminal.app's default size; px = size_pt * scale. No background thread: Core Text matching
 * uses the system font server's in-memory database, so aer_font_check/quiesce are no-ops. */
#include "font.h"
#include "gcache.h"

#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

typedef struct ctface {
    CTFontRef font;
    bool synth_bold; /* drawn with a stroke: no bold face exists */
} ctface;

struct aer_font {
    double px;
    char *family;
    ctface styles[4];     /* regular, bold, italic, bold-italic; 1-3 opened on first use */
    bool style_open[4];
    CTFontRef emoji;      /* Apple Color Emoji, opened on first use */
    bool emoji_tried;
    aer_metrics m;
    gcache gc;
    CGColorSpaceRef gray, rgb;
    size_t fallbacks;     /* fallback fonts created, for stats */
};

static CTFontRef create_base(const char *family, double px)
{
    if (!strcmp(family, "monospace") || !*family) /* the user's fixed-pitch font (Menlo by default) */
        return CTFontCreateUIFontForLanguage(kCTFontUIFontUserFixedPitch, px, NULL);
    CFStringRef name = CFStringCreateWithCString(kCFAllocatorDefault, family, kCFStringEncodingUTF8);
    if (!name) return NULL;
    CTFontRef f = CTFontCreateWithName(name, px, NULL);
    CFRelease(name);
    return f; /* Core Text substitutes a default font for unknown names: never NULL in practice */
}

/* Style i (1 bold, 2 italic, 3 both) from the regular face: the real face if the family has it,
 * else synthetic (italic: 12 degree shear in the font matrix; bold: stroke at draw time). */
static void open_style(aer_font *f, int i)
{
    if (f->style_open[i]) return;
    f->style_open[i] = true;
    CTFontSymbolicTraits want = (i & 1 ? kCTFontTraitBold : 0) | (i & 2 ? kCTFontTraitItalic : 0);
    CTFontRef base = f->styles[0].font;
    CTFontRef r = CTFontCreateCopyWithSymbolicTraits(base, 0.0, NULL, want, want);
    bool bold_ok = true;
    if (!r && (i & 2)) { /* no italic: shear the regular (or bold) face */
        static const CGAffineTransform shear = { 1, 0, 0.21256, 1, 0, 0 }; /* tan 12 deg */
        CTFontRef b = (i & 1) ? CTFontCreateCopyWithSymbolicTraits(base, 0.0, NULL, kCTFontTraitBold, kCTFontTraitBold) : NULL;
        bold_ok = !(i & 1) || b != NULL;
        CTFontDescriptorRef d = CTFontCopyFontDescriptor(b ? b : base);
        r = CTFontCreateWithFontDescriptor(d, f->px, &shear);
        CFRelease(d);
        if (b) CFRelease(b);
    } else if (!r) {
        r = (CTFontRef)CFRetain(base);
        bold_ok = false;
    }
    f->styles[i] = (ctface){ r, !bold_ok };
}

static void compute_metrics(aer_font *f)
{
    CTFontRef ft = f->styles[0].font;
    int asc = (int)ceil(CTFontGetAscent(ft)), desc = (int)ceil(CTFontGetDescent(ft));
    UniChar m = 'M';
    CGGlyph g = 0;
    int adv = 0;
    if (CTFontGetGlyphsForCharacters(ft, &m, &g, 1)) {
        CGSize a;
        CTFontGetAdvancesForGlyphs(ft, kCTFontOrientationHorizontal, &g, &a, 1);
        adv = (int)lround(a.width);
    }
    if (adv <= 0) adv = (int)ceil(f->px * 0.6);
    f->m.cw = adv;
    f->m.ch = asc + desc;
    f->m.ascent = asc;
    int thick = (int)lround(CTFontGetUnderlineThickness(ft));
    f->m.line = thick < 1 ? 1 : thick;
    int upos = asc - (int)lround(CTFontGetUnderlinePosition(ft)); /* position is negative below the baseline */
    if (upos <= asc) upos = asc + 1 + f->m.line / 2;
    if (upos + f->m.line > f->m.ch) upos = f->m.ch - f->m.line;
    f->m.underline_y = upos;
}

static void release_faces(aer_font *f)
{
    for (int i = 0; i < 4; i++) {
        if (f->styles[i].font) CFRelease(f->styles[i].font);
        f->styles[i] = (ctface){ NULL, false };
        f->style_open[i] = false;
    }
    if (f->emoji) CFRelease(f->emoji);
    f->emoji = NULL;
    f->emoji_tried = false;
}

static bool open_faces(aer_font *f)
{
    CTFontRef base = create_base(f->family, f->px);
    if (!base) return false;
    f->styles[0] = (ctface){ base, false };
    f->style_open[0] = true;
    compute_metrics(f);
    return true;
}

aer_font *aer_font_open(const char *family, double size_pt, double scale)
{
    if (!(size_pt > 0) || !(scale > 0)) return NULL;
    aer_font *f = calloc(1, sizeof *f);
    if (!f) return NULL;
    f->px = size_pt * scale;
    f->family = strdup(family);
    f->gray = CGColorSpaceCreateDeviceGray();
    f->rgb = CGColorSpaceCreateDeviceRGB();
    if (!f->family || !f->gray || !f->rgb || !open_faces(f) || !gcache_init(&f->gc)) {
        aer_font_close(f);
        return NULL;
    }
    return f;
}

int aer_font_check(aer_font *f) { (void)f; return 0; }
void aer_font_quiesce(aer_font *f) { (void)f; }

bool aer_font_set_size(aer_font *f, double size_pt, double scale)
{
    if (!(size_pt > 0) || !(scale > 0)) return false;
    double px = size_pt * scale;
    CTFontRef base = CTFontCreateCopyWithAttributes(f->styles[0].font, px, NULL, NULL);
    if (!base) return false;
    release_faces(f);
    f->px = px;
    f->styles[0] = (ctface){ base, false };
    f->style_open[0] = true;
    compute_metrics(f);
    gcache_clear(&f->gc);
    return true;
}

void aer_font_close(aer_font *f)
{
    if (!f) return;
    release_faces(f);
    if (f->gray) CGColorSpaceRelease(f->gray);
    if (f->rgb) CGColorSpaceRelease(f->rgb);
    gcache_free(&f->gc);
    free(f->family);
    free(f);
}

const aer_metrics *aer_font_metrics(const aer_font *f) { return &f->m; }

static size_t utf16(uint32_t cp, UniChar out[2])
{
    if (cp < 0x10000) { out[0] = (UniChar)cp; return 1; }
    cp -= 0x10000;
    out[0] = (UniChar)(0xd800 + (cp >> 10));
    out[1] = (UniChar)(0xdc00 + (cp & 0x3ff));
    return 2;
}

static bool has_glyph(CTFontRef font, const UniChar *u, size_t n, CGGlyph *g)
{
    CGGlyph gs[2] = { 0, 0 };
    if (!CTFontGetGlyphsForCharacters(font, u, gs, (CFIndex)n) || !gs[0]) return false;
    *g = gs[0];
    return true;
}

static CTFontRef emoji_font(aer_font *f)
{
    if (!f->emoji_tried) {
        f->emoji_tried = true;
        f->emoji = CTFontCreateWithName(CFSTR("Apple Color Emoji"), f->px, NULL);
    }
    return f->emoji;
}

/* Face that draws cp in style. Returns a font the caller must CFRelease, its glyph, and whether
 * bold must be synthesised. NULL if no installed font has the character. */
static CTFontRef face_for(aer_font *f, uint32_t cp, unsigned style, CGGlyph *g, bool *synth_bold)
{
    UniChar u[2];
    size_t n = utf16(cp, u);
    *synth_bold = false;
    if (gcache_emoji_presentation(cp)) {
        CTFontRef e = emoji_font(f);
        if (e && has_glyph(e, u, n, g)) return (CTFontRef)CFRetain(e);
    }
    int si = (int)(style & 3);
    open_style(f, si);
    if (has_glyph(f->styles[si].font, u, n, g)) {
        *synth_bold = f->styles[si].synth_bold;
        return (CTFontRef)CFRetain(f->styles[si].font);
    }
    /* System fallback cascade for this character, at the style's size and matrix. */
    CFStringRef s = CFStringCreateWithCharacters(kCFAllocatorDefault, u, (CFIndex)n);
    if (!s) return NULL;
    CTFontRef fb = CTFontCreateForString(f->styles[si].font, s, CFRangeMake(0, (CFIndex)n));
    CFRelease(s);
    if (!fb) return NULL;
    if (!has_glyph(fb, u, n, g)) { CFRelease(fb); return NULL; }
    f->fallbacks++;
    *synth_bold = (style & 1) && !(CTFontGetSymbolicTraits(fb) & kCTFontTraitBold);
    return fb;
}

static bool rasterize(aer_font *f, uint32_t cp, unsigned style, aer_glyph *out)
{
    CGGlyph g;
    bool synth_bold;
    CTFontRef font = face_for(f, cp, style, &g, &synth_bold);
    if (!font) return false;
    bool colour = (CTFontGetSymbolicTraits(font) & kCTFontTraitColorGlyphs) != 0;
    double stroke = synth_bold ? f->px / 24.0 : 0.0; /* FreeType embolden strength on Linux */
    CGRect r;
    CTFontGetBoundingRectsForGlyphs(font, kCTFontOrientationHorizontal, &g, &r, 1);
    *out = (aer_glyph){ 0 };
    if (r.size.width <= 0 || r.size.height <= 0) { CFRelease(font); return true; } /* blank glyph */
    /* Pixel box around the outline, 1 px apron for antialiasing and the bold stroke. */
    double pad = 1.0 + stroke;
    int x0 = (int)floor(r.origin.x - pad), y0 = (int)floor(r.origin.y - pad);
    int x1 = (int)ceil(r.origin.x + r.size.width + pad), y1 = (int)ceil(r.origin.y + r.size.height + pad);
    int w = x1 - x0, h = y1 - y0;
    if (w <= 0 || h <= 0 || w > 4096 || h > 4096) { CFRelease(font); return false; }
    size_t bpp = colour ? 4 : 1, pitch = (size_t)w * bpp;
    uint8_t *buf = calloc((size_t)h, pitch);
    if (!buf) { CFRelease(font); return false; }
    CGContextRef cx = CGBitmapContextCreate(buf, (size_t)w, (size_t)h, 8, pitch, colour ? f->rgb : f->gray,
                                            colour ? (kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little)
                                                   : kCGImageAlphaNone);
    bool ok = false;
    if (cx) {
        CGContextSetShouldAntialias(cx, true);
        CGContextSetShouldSmoothFonts(cx, false); /* grayscale coverage, no stem darkening */
        CGContextSetShouldSubpixelPositionFonts(cx, false);
        CGContextSetShouldSubpixelQuantizeFonts(cx, false);
        if (!colour) {
            CGContextSetGrayFillColor(cx, 1.0, 1.0); /* white on black: gray value = coverage */
            if (stroke > 0) {
                CGContextSetGrayStrokeColor(cx, 1.0, 1.0);
                CGContextSetLineWidth(cx, stroke);
                CGContextSetTextDrawingMode(cx, kCGTextFillStroke);
            }
        }
        /* Bitmap row 0 is the top (y1); the pen origin lands at (-x0, -y0) in user space. */
        CGPoint pos = { -x0, -y0 };
        CTFontDrawGlyphs(font, &g, &pos, 1, cx);
        CGContextFlush(cx);
        CGContextRelease(cx);
        if (colour) {
            ok = gcache_colour(&f->gc, &f->m, aer_wcwidth(cp) == 2 ? 2 : 1, buf, w, h, (int)pitch, out);
        } else {
            /* Keep only the box of non-zero coverage (E21): the apron is ~26 % of the pixels the
             * renderer would blend every frame, and blending coverage 0 is the identity (E20), so
             * the cropped glyph draws identically. FreeType already returns tight bitmaps. */
            int cx0 = w, cx1 = -1, cy0 = h, cy1 = -1;
            for (int j = 0; j < h; j++)
                for (int i = 0; i < w; i++)
                    if (buf[(size_t)j * pitch + (size_t)i]) {
                        if (i < cx0) cx0 = i;
                        if (i > cx1) cx1 = i;
                        if (j < cy0) cy0 = j;
                        cy1 = j;
                    }
            if (cx1 < 0) { /* no ink: a blank glyph */
                ok = true;
            } else {
                int tw = cx1 - cx0 + 1, th = cy1 - cy0 + 1;
                uint8_t *dst = gcache_alloc(&f->gc, (size_t)tw * (size_t)th);
                if (dst) {
                    for (int j = 0; j < th; j++)
                        memcpy(dst + (size_t)j * (size_t)tw, buf + (size_t)(cy0 + j) * pitch + (size_t)cx0, (size_t)tw);
                    *out = (aer_glyph){ .left = x0 + cx0, .top = y1 - cy0, .w = tw, .h = th, .pitch = tw, .alpha = dst };
                    ok = true;
                }
            }
        }
    }
    free(buf);
    CFRelease(font);
    return ok;
}

const aer_glyph *aer_font_glyph(void *font, uint32_t cp, unsigned style)
{
    aer_font *f = font;
    if (cp == 0 || cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff)) return NULL;
    bool fresh;
    gc_entry *e = gcache_slot(&f->gc, cp << 2 | (style & 3), &fresh);
    if (!e) return NULL;
    if (fresh) e->missing = !rasterize(f, cp, style, &e->g);
    return e->missing ? NULL : &e->g;
}

aer_font_stats aer_font_get_stats(const aer_font *f)
{
    return (aer_font_stats){ f->gc.count, f->gc.arena_bytes + f->gc.cap * sizeof(gc_entry), 4 + f->fallbacks };
}
