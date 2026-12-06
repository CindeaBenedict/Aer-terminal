#include "font.h"

#include <fontconfig/fontconfig.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_OUTLINE_H
#include FT_SYNTHESIS_H
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define MAX_FALLBACK 16
#define ARENA_CHUNK (256u * 1024u)

/* FreeType 26.6 fixed point -> double. */
static double f26(long v) { return (double)v / 64.0; }

typedef struct face {
    FT_Face ft;
    bool synth_bold, synth_italic;
} face;

typedef struct entry {
    uint32_t key;  /* cp << 2 | style; 0 = empty slot (cp 0 never cached) */
    bool missing;  /* negative cache */
    aer_glyph g;
} entry;

typedef struct chunk { struct chunk *next; size_t used; uint8_t data[]; } chunk;

/* A resolved face: what fontconfig chose for one style. Plain data, no fontconfig/FreeType
 * objects, so it can be produced on another thread and stored in the match cache. */
typedef struct fdesc {
    bool ok, synth_bold, synth_italic;
    int index;
    char path[PATH_MAX];
} fdesc;
typedef struct fmatch { fdesc st[4]; } fmatch; /* regular, bold, italic, bold-italic */

struct aer_font {
    FT_Library lib;
    double px;
    face styles[4];          /* regular, bold, italic, bold-italic */
    bool style_open[4];      /* styles 1-3 open lazily on first use (idle PSS: E13) */
    FcPattern *pattern;      /* for fallback search */
    FcFontSet *fallback_set; /* lazily sorted */
    int fallback_next;       /* next index in fallback_set to try opening */
    face fallback[MAX_FALLBACK];
    FT_Face emoji;           /* fontconfig "emoji" family, opened lazily */
    bool emoji_tried;
    int nfallback;
    aer_metrics m;
    entry *tab;
    size_t cap, count;
    chunk *arena;
    size_t arena_bytes;
    char *family;            /* requested family (owned) */
    fmatch used;             /* faces currently loaded */
    /* Background validation of a cache hit. Ownership: the thread writes only vmatch, vok,
     * vpattern and vdone; the owner reads them only after pthread_join (fc_sync). While the
     * thread runs, the owner makes no fontconfig call. vpx and family are read-only for it. */
    pthread_t vthread;
    bool vthread_live, vok;
    atomic_bool vdone;
    double vpx;
    fmatch vmatch;
    FcPattern *vpattern;
};

static void size_face(const aer_font *f, FT_Face ft)
{
    if (FT_IS_SCALABLE(ft)) {
        FT_Set_Char_Size(ft, 0, (FT_F26Dot6)lround(f->px * 64.0), 72, 72);
    } else if (ft->num_fixed_sizes > 0) { /* bitmap font: nearest strike */
        int best = 0;
        for (int i = 1; i < ft->num_fixed_sizes; i++)
            if (fabs(f26(ft->available_sizes[i].y_ppem) - f->px) <
                fabs(f26(ft->available_sizes[best].y_ppem) - f->px)) best = i;
        FT_Select_Size(ft, best);
    }
}

static bool open_face(aer_font *f, const char *path, int index, face *out)
{
    FT_Face ft;
    if (index < 0 || FT_New_Face(f->lib, path, index, &ft)) return false;
    if (!ft->size) { FT_Done_Face(ft); return false; }
    size_face(f, ft);
    out->ft = ft;
    return true;
}

/* Resolve family with weight/slant to a font file (fontconfig only; no FreeType). */
static bool resolve_style(const char *family, int weight, int slant, double px, fdesc *d, FcPattern **keep)
{
    memset(d, 0, sizeof *d);
    FcPattern *p = FcNameParse((const FcChar8 *)family);
    if (!p) return false;
    FcPatternAddInteger(p, FC_WEIGHT, weight);
    FcPatternAddInteger(p, FC_SLANT, slant);
    FcPatternAddDouble(p, FC_PIXEL_SIZE, px);
    FcConfigSubstitute(NULL, p, FcMatchPattern);
    FcDefaultSubstitute(p);
    FcResult r;
    FcPattern *m = FcFontMatch(NULL, p, &r);
    FcChar8 *file;
    int got_w = weight, got_s = slant;
    if (m && FcPatternGetString(m, FC_FILE, 0, &file) == FcResultMatch && strlen((const char *)file) < sizeof d->path) {
        strcpy(d->path, (const char *)file);
        FcPatternGetInteger(m, FC_INDEX, 0, &d->index);
        FcPatternGetInteger(m, FC_WEIGHT, 0, &got_w);
        FcPatternGetInteger(m, FC_SLANT, 0, &got_s);
        d->synth_bold = weight >= FC_WEIGHT_BOLD && got_w < FC_WEIGHT_DEMIBOLD;
        d->synth_italic = slant != FC_SLANT_ROMAN && got_s == FC_SLANT_ROMAN;
        d->ok = true;
    }
    if (m) FcPatternDestroy(m);
    if (keep && d->ok) *keep = p;
    else FcPatternDestroy(p);
    return d->ok;
}

/* All four styles. *keep receives the regular pattern (for fallback sorting). */
static bool resolve_all(const char *family, double px, fmatch *m, FcPattern **keep)
{
    static const int w[4] = { FC_WEIGHT_REGULAR, FC_WEIGHT_BOLD, FC_WEIGHT_REGULAR, FC_WEIGHT_BOLD };
    static const int sl[4] = { FC_SLANT_ROMAN, FC_SLANT_ROMAN, FC_SLANT_ITALIC, FC_SLANT_ITALIC };
    memset(m, 0, sizeof *m);
    *keep = NULL;
    if (!FcInit()) return false;
    if (!resolve_style(family, w[0], sl[0], px, &m->st[0], keep) &&
        !resolve_style("monospace", w[0], sl[0], px, &m->st[0], keep)) return false;
    for (int i = 1; i < 4; i++) resolve_style(family, w[i], sl[i], px, &m->st[i], NULL);
    return true;
}

static bool fmatch_eq(const fmatch *a, const fmatch *b)
{
    for (int i = 0; i < 4; i++) {
        const fdesc *x = &a->st[i], *y = &b->st[i];
        if (x->ok != y->ok) return false;
        if (x->ok && (x->index != y->index || x->synth_bold != y->synth_bold ||
                      x->synth_italic != y->synth_italic || strcmp(x->path, y->path) != 0)) return false;
    }
    return true;
}

/* Open a resolved bold/italic face on first use. Missing faces are synthesized from regular.
 * Text that never uses a style never maps its font file. */
static void open_style(aer_font *f, int i)
{
    if (f->style_open[i]) return;
    f->style_open[i] = true;
    const fdesc *d = &f->used.st[i];
    face fc = { 0 };
    if (d->ok && open_face(f, d->path, d->index, &fc)) {
        fc.synth_bold = d->synth_bold;
        fc.synth_italic = d->synth_italic;
        f->styles[i] = fc;
    } else {
        f->styles[i] = (face){ NULL, i & 1, i >= 2 };
    }
}

/* Open the regular face now; the other styles are recorded for open_style. */
static bool load_all(aer_font *f, const fmatch *m)
{
    if (!m->st[0].ok || !open_face(f, m->st[0].path, m->st[0].index, &f->styles[0])) return false;
    f->style_open[0] = true;
    for (int i = 1; i < 4; i++) { f->styles[i] = (face){ NULL, i & 1, i >= 2 }; f->style_open[i] = false; }
    f->used = *m;
    return true;
}

/* ---- match cache: $XDG_CACHE_HOME/aer/font-match-v1 ----
 * Valid only while a stat signature of the fontconfig configuration, its cache directories, the
 * user font directories and the chosen font files is unchanged. A hit is still re-validated by a
 * full fontconfig match on a background thread (changes the signature cannot see, such as a font
 * added in a sub-directory, self-heal: aer_font_check reports it and the cache is rewritten). */

static uint64_t fnv(uint64_t h, const void *p, size_t n)
{
    const unsigned char *b = p;
    for (size_t i = 0; i < n; i++) { h ^= b[i]; h *= 0x100000001b3ULL; }
    return h;
}

static uint64_t sig_path(uint64_t h, const char *path)
{
    struct stat st;
    h = fnv(h, path, strlen(path) + 1);
    if (stat(path, &st) == 0) {
        int64_t v[4] = { st.st_mtim.tv_sec, st.st_mtim.tv_nsec, (int64_t)st.st_size, (int64_t)st.st_ino };
        h = fnv(h, v, sizeof v);
    } else {
        int e = errno;
        h = fnv(h, &e, sizeof e);
    }
    return h;
}

static uint64_t sig_join(uint64_t h, const char *dir, const char *leaf)
{
    char p[PATH_MAX];
    if (!dir || !*dir) return fnv(h, "-", 1);
    int n = snprintf(p, sizeof p, "%s%s", dir, leaf);
    return n > 0 && (size_t)n < sizeof p ? sig_path(h, p) : fnv(h, "!", 1);
}

static uint64_t match_sig(const char *family, const fmatch *m)
{
    const char *home = getenv("HOME"), *xc = getenv("XDG_CONFIG_HOME"), *xd = getenv("XDG_DATA_HOME"),
               *xk = getenv("XDG_CACHE_HOME"), *fcf = getenv("FONTCONFIG_FILE"), *fcp = getenv("FONTCONFIG_PATH");
    uint64_t h = fnv(0xcbf29ce484222325ULL, "aer-font-match-1", sizeof "aer-font-match-1");
    h = fnv(h, family, strlen(family) + 1);
    h = fnv(h, fcf ? fcf : "", fcf ? strlen(fcf) + 1 : 1);
    h = fnv(h, fcp ? fcp : "", fcp ? strlen(fcp) + 1 : 1);
    h = sig_path(h, fcf && *fcf == '/' ? fcf : "/etc/fonts/fonts.conf");
    h = sig_path(h, "/etc/fonts/conf.d");
    h = sig_path(h, "/var/cache/fontconfig");
    h = sig_path(h, "/usr/share/fonts");
    h = sig_path(h, "/usr/local/share/fonts");
    if (xc && *xc) { h = sig_join(h, xc, "/fontconfig"); h = sig_join(h, xc, "/fontconfig/fonts.conf"); h = sig_join(h, xc, "/fontconfig/conf.d"); }
    else { h = sig_join(h, home, "/.config/fontconfig"); h = sig_join(h, home, "/.config/fontconfig/fonts.conf"); h = sig_join(h, home, "/.config/fontconfig/conf.d"); }
    h = (xd && *xd) ? sig_join(h, xd, "/fonts") : sig_join(h, home, "/.local/share/fonts");
    h = (xk && *xk) ? sig_join(h, xk, "/fontconfig") : sig_join(h, home, "/.cache/fontconfig");
    h = sig_join(h, home, "/.fonts.conf");
    h = sig_join(h, home, "/.fonts");
    for (int i = 0; i < 4; i++) {
        const fdesc *d = &m->st[i];
        h = fnv(h, &d->ok, sizeof d->ok);
        if (d->ok) {
            int v[3] = { d->index, d->synth_bold, d->synth_italic };
            h = fnv(h, v, sizeof v);
            h = sig_path(h, d->path);
        }
    }
    return h;
}

static bool cache_path(char *out, size_t cap, bool mkdirs)
{
    const char *xk = getenv("XDG_CACHE_HOME"), *home = getenv("HOME");
    char dir[PATH_MAX];
    int n;
    if (xk && *xk == '/') n = snprintf(dir, sizeof dir, "%s/aer", xk);
    else if (home && *home == '/') n = snprintf(dir, sizeof dir, "%s/.cache/aer", home);
    else return false;
    if (n <= 0 || (size_t)n >= sizeof dir) return false;
    if (mkdirs) {
        char parent[PATH_MAX];
        memcpy(parent, dir, (size_t)n + 1);
        *strrchr(parent, '/') = 0;
        if (mkdir(parent, 0700) < 0 && errno != EEXIST) return false;
        if (mkdir(dir, 0700) < 0 && errno != EEXIST) return false;
        /* Only write into a directory we own that nobody else can write. */
        struct stat st;
        if (lstat(dir, &st) < 0 || !S_ISDIR(st.st_mode) || st.st_uid != geteuid() || (st.st_mode & 022))
            return false;
    }
    n = snprintf(out, cap, "%s/font-match-v1", dir);
    return n > 0 && (size_t)n < cap;
}

static bool cache_read(const char *family, fmatch *m)
{
    char path[PATH_MAX], line[PATH_MAX + 64];
    if (!cache_path(path, sizeof path, false)) return false;
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    FILE *fp = fd < 0 ? NULL : fdopen(fd, "r");
    if (!fp) { if (fd >= 0) close(fd); return false; }
    unsigned long long sig = 0;
    bool ok = fgets(line, sizeof line, fp) && strcmp(line, "aer-font-match 1\n") == 0 &&
              fgets(line, sizeof line, fp) && sscanf(line, "sig %16llx", &sig) == 1 &&
              fgets(line, sizeof line, fp) && strncmp(line, "family ", 7) == 0;
    if (ok) {
        line[strcspn(line, "\n")] = 0;
        ok = strcmp(line + 7, family) == 0;
    }
    memset(m, 0, sizeof *m);
    for (int i = 0; ok && i < 4; i++) {
        int idx, has, sb, si, off = 0;
        ok = fgets(line, sizeof line, fp) && strchr(line, '\n') &&
             sscanf(line, "style %*1d %1d %9d %1d %1d %n", &has, &idx, &sb, &si, &off) == 4 && off > 0 &&
             idx >= 0;
        if (!ok) break;
        line[strcspn(line, "\n")] = 0;
        fdesc *d = &m->st[i];
        d->ok = has == 1;
        d->index = idx;
        d->synth_bold = sb == 1;
        d->synth_italic = si == 1;
        if (d->ok) {
            size_t len = strlen(line + off);
            ok = len > 0 && len < sizeof d->path && line[off] == '/';
            if (ok) memcpy(d->path, line + off, len + 1);
        }
    }
    fclose(fp);
    return ok && m->st[0].ok && match_sig(family, m) == sig;
}

/* Returns false if the cache could not be written (the caller then removes a stale one). */
static bool cache_write(const char *family, const fmatch *m)
{
    char path[PATH_MAX], tmp[PATH_MAX + 16];
    if (strchr(family, '\n') || !cache_path(path, sizeof path, true)) return false;
    for (int i = 0; i < 4; i++) if (m->st[i].ok && strchr(m->st[i].path, '\n')) return false;
    int n = snprintf(tmp, sizeof tmp, "%s.XXXXXX", path);
    if (n <= 0 || (size_t)n >= sizeof tmp) return false;
    int fd = mkostemp(tmp, O_CLOEXEC); /* O_EXCL, mode 0600 */
    FILE *fp = fd < 0 ? NULL : fdopen(fd, "w");
    if (!fp) { if (fd >= 0) { close(fd); unlink(tmp); } return false; }
    fprintf(fp, "aer-font-match 1\nsig %016llx\nfamily %s\n", (unsigned long long)match_sig(family, m), family);
    for (int i = 0; i < 4; i++) {
        const fdesc *d = &m->st[i];
        fprintf(fp, "style %d %d %d %d %d %s\n", i, d->ok, d->index, d->synth_bold, d->synth_italic, d->ok ? d->path : "");
    }
    if (fclose(fp) != 0 || rename(tmp, path) != 0) { unlink(tmp); return false; }
    return true;
}

static void *validate_main(void *arg)
{
    aer_font *f = arg;
    f->vok = resolve_all(f->family, f->vpx, &f->vmatch, &f->vpattern);
    atomic_store_explicit(&f->vdone, true, memory_order_release);
    return NULL;
}

/* Before any fontconfig call by the owner: finish validation and adopt its pattern. */
static void fc_sync(aer_font *f)
{
    if (!f->vthread_live) return;
    pthread_join(f->vthread, NULL);
    f->vthread_live = false;
    if (!f->pattern) { f->pattern = f->vpattern; f->vpattern = NULL; }
    if (f->vpattern) { FcPatternDestroy(f->vpattern); f->vpattern = NULL; }
}

static void compute_metrics(aer_font *f)
{
    FT_Face ft = f->styles[0].ft;
    int asc, desc, adv = 0;
    if (FT_IS_SCALABLE(ft)) {
        asc = (int)ceil(f26(ft->size->metrics.ascender));
        desc = (int)ceil(-f26(ft->size->metrics.descender));
    } else {
        asc = (int)ceil(f26(ft->size->metrics.ascender));
        desc = (int)ceil(f26(ft->size->metrics.height)) - asc;
    }
    if (!FT_Load_Char(ft, 'M', FT_LOAD_DEFAULT | FT_LOAD_TARGET_LIGHT))
        adv = (int)lround(f26(ft->glyph->advance.x));
    if (adv <= 0) adv = (int)ceil(f->px * 0.6);
    f->m.cw = adv;
    f->m.ch = asc + desc;
    f->m.ascent = asc;
    int thick = 1;
    if (FT_IS_SCALABLE(ft) && ft->underline_thickness > 0)
        thick = (int)lround(f26(FT_MulFix(ft->underline_thickness, ft->size->metrics.y_scale)));
    f->m.line = thick < 1 ? 1 : thick;
    int upos = asc + 1 + f->m.line / 2;
    if (FT_IS_SCALABLE(ft) && ft->underline_position)
        upos = asc - (int)lround(f26(FT_MulFix(ft->underline_position, ft->size->metrics.y_scale)));
    if (upos + f->m.line > f->m.ch) upos = f->m.ch - f->m.line;
    f->m.underline_y = upos;
}

aer_font *aer_font_open(const char *family, double size_pt, double scale)
{
    if (!(size_pt > 0) || !(scale > 0)) return NULL;
    aer_font *f = calloc(1, sizeof *f);
    if (!f) return NULL;
    f->px = size_pt * 96.0 / 72.0 * scale;
    f->family = strdup(family);
    if (!f->family || FT_Init_FreeType(&f->lib)) { free(f->family); free(f); return NULL; }
    fmatch *m = malloc(sizeof *m);
    bool ok = false;
    if (m && cache_read(family, m) && load_all(f, m)) {
        /* Hit: faces open without fontconfig; validate in the background. */
        f->vpx = f->px;
        atomic_init(&f->vdone, false);
        f->vthread_live = pthread_create(&f->vthread, NULL, validate_main, f) == 0;
        if (!f->vthread_live) { /* no thread: validate inline so fallback fonts still work */
            validate_main(f);
            f->pattern = f->vpattern;
            f->vpattern = NULL;
        }
        ok = true;
    } else if (m) {
        for (int i = 0; i < 4; i++) if (f->styles[i].ft) FT_Done_Face(f->styles[i].ft);
        memset(f->styles, 0, sizeof f->styles);
        if (resolve_all(family, f->px, m, &f->pattern) && load_all(f, m)) {
            cache_write(family, m);
            ok = true;
        }
    }
    free(m);
    if (!ok) { aer_font_close(f); return NULL; }
    compute_metrics(f);
    f->cap = 1024;
    f->tab = calloc(f->cap, sizeof *f->tab);
    if (!f->tab) { aer_font_close(f); return NULL; }
    return f;
}

int aer_font_check(aer_font *f)
{
    if (!f->vthread_live || !atomic_load_explicit(&f->vdone, memory_order_acquire)) return 0;
    fc_sync(f);
    if (!f->vok || fmatch_eq(&f->vmatch, &f->used)) return 0;
    /* A stale cache that cannot be rewritten must go, or every re-open would hit it again. */
    if (!cache_write(f->family, &f->vmatch)) {
        char path[PATH_MAX];
        if (cache_path(path, sizeof path, false)) unlink(path);
    }
    return 1;
}

/* Re-size every face already opened (no fontconfig matching), drop all cached glyphs. */
bool aer_font_set_size(aer_font *f, double size_pt, double scale)
{
    if (!(size_pt > 0) || !(scale > 0)) return false;
    f->px = size_pt * 96.0 / 72.0 * scale;
    for (int i = 0; i < 4; i++) if (f->styles[i].ft) size_face(f, f->styles[i].ft);
    for (int i = 0; i < f->nfallback; i++) size_face(f, f->fallback[i].ft);
    if (f->emoji) size_face(f, f->emoji);
    for (chunk *c = f->arena, *n; c; c = n) { n = c->next; free(c); }
    f->arena = NULL;
    f->arena_bytes = 0;
    memset(f->tab, 0, f->cap * sizeof *f->tab);
    f->count = 0;
    compute_metrics(f);
    return true;
}

void aer_font_quiesce(aer_font *f) { if (f) fc_sync(f); }

void aer_font_close(aer_font *f)
{
    if (!f) return;
    fc_sync(f);
    free(f->family);
    for (int i = 0; i < 4; i++) if (f->styles[i].ft) FT_Done_Face(f->styles[i].ft);
    for (int i = 0; i < f->nfallback; i++) FT_Done_Face(f->fallback[i].ft);
    if (f->emoji) FT_Done_Face(f->emoji);
    if (f->fallback_set) FcFontSetDestroy(f->fallback_set);
    if (f->pattern) FcPatternDestroy(f->pattern);
    if (f->lib) FT_Done_FreeType(f->lib);
    for (chunk *c = f->arena, *n; c; c = n) { n = c->next; free(c); }
    free(f->tab);
    free(f);
}

const aer_metrics *aer_font_metrics(const aer_font *f) { return &f->m; }

static uint8_t *arena_alloc(aer_font *f, size_t n)
{
    if (n > ARENA_CHUNK) return NULL;
    if (!f->arena || f->arena->used + n > ARENA_CHUNK) {
        chunk *c = malloc(sizeof *c + ARENA_CHUNK);
        if (!c) return NULL;
        c->next = f->arena;
        c->used = 0;
        f->arena = c;
        f->arena_bytes += ARENA_CHUNK;
    }
    uint8_t *p = f->arena->data + f->arena->used;
    f->arena->used += n;
    return p;
}

/* Open the next fontconfig fallback font that covers cp (fonts are opened lazily, once). */
static FT_Face open_fallback(aer_font *f, uint32_t cp)
{
    fc_sync(f);
    if (!f->pattern) return NULL;
    if (!f->fallback_set) {
        FcResult r;
        f->fallback_set = FcFontSort(NULL, f->pattern, FcTrue, NULL, &r);
        f->fallback_next = 1; /* index 0 is the primary match */
    }
    while (f->fallback_set && f->fallback_next < f->fallback_set->nfont && f->nfallback < MAX_FALLBACK) {
        FcPattern *p = f->fallback_set->fonts[f->fallback_next++];
        FcCharSet *cs;
        FcChar8 *file;
        int idx = 0;
        if (FcPatternGetCharSet(p, FC_CHARSET, 0, &cs) != FcResultMatch || !FcCharSetHasChar(cs, cp)) continue;
        if (FcPatternGetString(p, FC_FILE, 0, &file) != FcResultMatch) continue;
        FcPatternGetInteger(p, FC_INDEX, 0, &idx);
        face fc = { 0 };
        if (!open_face(f, (const char *)file, idx, &fc)) continue;
        f->fallback[f->nfallback++] = fc;
        if (FT_Get_Char_Index(fc.ft, cp)) return fc.ft;
    }
    return NULL;
}

/* Emoji presentation by default (subset of Unicode Emoji_Presentation=Yes): prefer the colour
 * emoji font even when the text font has a monochrome outline for the code point. */
static bool emoji_presentation(uint32_t cp)
{
    return (cp >= 0x1f300 && cp <= 0x1f5ff) || (cp >= 0x1f600 && cp <= 0x1f64f) ||
           (cp >= 0x1f680 && cp <= 0x1f6ff) || (cp >= 0x1f900 && cp <= 0x1f9ff) ||
           (cp >= 0x1fa70 && cp <= 0x1faff) || (cp >= 0x1f1e6 && cp <= 0x1f1ff) ||
           (cp >= 0x2600 && cp <= 0x26ff && aer_wcwidth(cp) == 2) ||
           (cp >= 0x2700 && cp <= 0x27bf && aer_wcwidth(cp) == 2);
}

static FT_Face emoji_face(aer_font *f)
{
    if (f->emoji_tried) return f->emoji;
    f->emoji_tried = true;
    fc_sync(f);
    fdesc *d = malloc(sizeof *d);
    face fc = { 0 };
    if (d && FcInit() && resolve_style("emoji", FC_WEIGHT_REGULAR, FC_SLANT_ROMAN, f->px, d, NULL) &&
        open_face(f, d->path, d->index, &fc) && FT_HAS_COLOR(fc.ft))
        f->emoji = fc.ft;
    else if (fc.ft) FT_Done_Face(fc.ft);
    free(d);
    return f->emoji;
}

/* Face for cp in style: the real style face, else regular/fallback with synthesis. */
static face *face_for(aer_font *f, uint32_t cp, unsigned style, face *tmp)
{
    if (emoji_presentation(cp)) {
        FT_Face e = emoji_face(f);
        if (e && FT_Get_Char_Index(e, cp)) { *tmp = (face){ e, false, false }; return tmp; }
    }
    open_style(f, (int)(style & 3));
    face *st = &f->styles[style & 3];
    if (st->ft && FT_Get_Char_Index(st->ft, cp)) return st;
    FT_Face ft = FT_Get_Char_Index(f->styles[0].ft, cp) ? f->styles[0].ft : NULL;
    for (int i = 0; !ft && i < f->nfallback; i++)
        if (FT_Get_Char_Index(f->fallback[i].ft, cp)) ft = f->fallback[i].ft;
    if (!ft) ft = open_fallback(f, cp);
    if (!ft) return NULL;
    *tmp = (face){ ft, (style & 1) != 0, (style & 2) != 0 };
    return tmp;
}

/* Colour (BGRA, premultiplied) glyph, e.g. emoji from a fixed-size bitmap strike: box-filter
 * downscale to fit the glyph's cell span (1 or 2 cells) and centre it vertically. */
static bool colour_glyph(aer_font *f, uint32_t cp, const FT_Bitmap *b, aer_glyph *out)
{
    int sw = (int)b->width, sh = (int)b->rows;
    int cells = aer_wcwidth(cp) == 2 ? 2 : 1;
    double sc = fmin((double)(cells * f->m.cw) / sw, (double)f->m.ch / sh);
    if (sc > 1.0) sc = 1.0;
    int dw = (int)lround(sw * sc), dh = (int)lround(sh * sc);
    if (dw < 1) dw = 1;
    if (dh < 1) dh = 1;
    uint8_t *dst = arena_alloc(f, (size_t)dw * (size_t)dh * 4);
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
                    for (int c = 0; c < 4; c++) acc[c] += b->buffer[(ptrdiff_t)yy * b->pitch + xx * 4 + c];
            for (int c = 0; c < 4; c++) dst[((size_t)y * (size_t)dw + (size_t)x) * 4 + (size_t)c] = (uint8_t)(acc[c] / n);
        }
    }
    *out = (aer_glyph){ .left = (cells * f->m.cw - dw) / 2, .top = f->m.ascent - (f->m.ch - dh) / 2,
                       .w = dw, .h = dh, .pitch = dw * 4, .alpha = dst, .color = true };
    return true;
}

static bool rasterize(aer_font *f, uint32_t cp, unsigned style, aer_glyph *out)
{
    face tmp;
    face *fc = face_for(f, cp, style, &tmp);
    if (!fc) return false;
    FT_Face ft = fc->ft;
    FT_Int32 flags = FT_LOAD_DEFAULT | FT_LOAD_TARGET_LIGHT;
    if (FT_HAS_COLOR(ft)) flags |= FT_LOAD_COLOR;
    if (FT_Load_Char(ft, cp, flags)) return false;
    FT_GlyphSlot gs = ft->glyph;
    if (gs->format == FT_GLYPH_FORMAT_OUTLINE) {
        if (fc->synth_italic) {
            FT_Matrix sh = { 0x10000, 0x0366a, 0, 0x10000 }; /* ~12 degree shear */
            FT_Outline_Transform(&gs->outline, &sh);
        }
        if (fc->synth_bold) FT_Outline_Embolden(&gs->outline, (FT_Pos)(f->px * 64.0 / 24.0));
    }
    if (FT_Render_Glyph(gs, FT_RENDER_MODE_NORMAL)) return false;
    FT_Bitmap *b = &gs->bitmap;
    int w = (int)b->width, h = (int)b->rows;
    *out = (aer_glyph){ .left = gs->bitmap_left, .top = gs->bitmap_top, .w = w, .h = h, .pitch = w };
    if (w == 0 || h == 0) { out->alpha = NULL; return true; }
    if (b->pixel_mode == FT_PIXEL_MODE_BGRA) return colour_glyph(f, cp, b, out);
    uint8_t *dst = arena_alloc(f, (size_t)w * (size_t)h);
    if (!dst) return false;
    for (int y = 0; y < h; y++) {
        const uint8_t *src = b->buffer + (ptrdiff_t)y * b->pitch;
        uint8_t *d = dst + (size_t)y * (size_t)w;
        if (b->pixel_mode == FT_PIXEL_MODE_GRAY) memcpy(d, src, (size_t)w);
        else if (b->pixel_mode == FT_PIXEL_MODE_MONO)
            for (int x = 0; x < w; x++) d[x] = (src[x >> 3] & (0x80 >> (x & 7))) ? 255 : 0;
        else memset(d, 0, (size_t)w);
    }
    out->alpha = dst;
    return true;
}

static uint32_t hash(uint32_t k)
{
    k ^= k >> 16; k *= 0x7feb352dU; k ^= k >> 15; k *= 0x846ca68bU; k ^= k >> 16;
    return k;
}

static bool grow(aer_font *f)
{
    size_t ncap = f->cap * 2;
    entry *ntab = calloc(ncap, sizeof *ntab);
    if (!ntab) return false;
    for (size_t i = 0; i < f->cap; i++) {
        if (!f->tab[i].key) continue;
        size_t j = hash(f->tab[i].key) & (ncap - 1);
        while (ntab[j].key) j = (j + 1) & (ncap - 1);
        ntab[j] = f->tab[i];
    }
    free(f->tab);
    f->tab = ntab;
    f->cap = ncap;
    return true;
}

const aer_glyph *aer_font_glyph(void *font, uint32_t cp, unsigned style)
{
    aer_font *f = font;
    if (cp == 0 || cp > 0x10ffff) return NULL;
    uint32_t key = cp << 2 | (style & 3);
    size_t i = hash(key) & (f->cap - 1);
    while (f->tab[i].key) {
        if (f->tab[i].key == key) return f->tab[i].missing ? NULL : &f->tab[i].g;
        i = (i + 1) & (f->cap - 1);
    }
    if ((f->count + 1) * 4 > f->cap * 3) {
        if (!grow(f)) return NULL;
        i = hash(key) & (f->cap - 1);
        while (f->tab[i].key) i = (i + 1) & (f->cap - 1);
    }
    entry *e = &f->tab[i];
    e->key = key;
    e->missing = !rasterize(f, cp, style, &e->g);
    f->count++;
    return e->missing ? NULL : &e->g;
}

aer_font_stats aer_font_get_stats(const aer_font *f)
{
    return (aer_font_stats){ f->count, f->arena_bytes + f->cap * sizeof(entry),
                            (size_t)(4 + f->nfallback) };
}
