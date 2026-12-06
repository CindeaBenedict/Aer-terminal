/* GUI front-end: one window, one terminal session (tabs/panes arrive with M4).
 * Event loop: Wayland fd, PTY, signalfd, key-repeat timer, cursor-blink timer, config inotify.
 * Rendering is damage-driven: rows changed since the target buffer's last frame are redrawn;
 * frames are paced by wl_surface.frame; nothing runs while idle (blink stops after 10 s idle). */
#include "gui.h"

#include <errno.h>
#include <limits.h>
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/inotify.h>
#include <sys/signalfd.h>
#include <sys/timerfd.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <xkbcommon/xkbcommon-keysyms.h>
#include <xkbcommon/xkbcommon.h>

#include "font.h"
#include "input.h"
#include "keymap.h"
#include "loop.h"
#include "aer/config.h"
#include "aer/render.h"
#include "aer/theme.h"
#include "search.h"
#include "session.h"
#include "win.h"

#define TITLEBAR_LOGICAL 36
#define EDGE_LOGICAL 6
#define BLINK_MS 530
#define BLINK_IDLE_STOP_MS 10000

typedef struct sel_pt { int x; long line; } sel_pt; /* line: absolute (history index space) */

typedef struct gui {
    aer_loop loop;
    aer_win *win;
    aer_win_state wst;      /* last configured window state (valid before win is set) */
    aer_config cfg;
    char cfg_path[PATH_MAX];
    int ino, sfd, blink_fd;
    aer_palette pal;
    aer_font *font;
    double font_scale, font_size;
    aer_session s;
    bool session_started, quit;
    int exit_code;

    /* geometry in device pixels */
    int dev_w, dev_h, title_h, pad, edge;
    uint16_t cols, rows;
    bool configured, focused, ssd, csd;

    /* damage tracking */
    uint64_t frame;        /* id of the last committed frame */
    uint64_t *row_mod;     /* per visible row: frame id at which it last changed */
    uint64_t chrome_mod;   /* titlebar/padding */
    bool want_draw;
    aer_cursor last_cur;
    bool last_blink_on;

    /* scrollback view and selection */
    long view_off;         /* lines scrolled back from live view */
    bool selecting, has_sel;
    sel_pt sel_a, sel_b;
    double click_time;
    int click_count;
    double scroll_acc;

    /* cursor blink */
    bool blink_on, blink_armed;
    double last_activity;

    /* CSD */
    int hover_btn;         /* 0 none, 1 minimize, 2 maximize, 3 close */
    char title[256];
    aer_cell *tmp_row;      /* history row expansion */
    const char *const *cmd; /* -e command, or NULL for the configured shell */
    bool font_reopen;       /* next open_font must re-match the family */
    aer_keymap keymap;
    /* scrollback search (Ctrl+Shift+F) */
    bool search_open, search_has;
    char search_q[1024];
    size_t search_len, search_n, search_i;
    sel_pt search_anchor; /* where the bar was opened (bottom of the screen) */
    aer_match search_m;
    /* AER_DEBUG_KEYS replay (debug aid, off unless set) */
    int keys_fd;
    const char *keys_next;
    /* mouse reporting */
    unsigned mouse_held;        /* bitmask of buttons down that were reported (1<<button) */
    uint32_t mouse_last_x, mouse_last_y; /* last reported motion position (cells or pixels) */
    /* synchronized output (mode 2026): presentation is held at most SYNC_MAX_MS */
    int sync_fd;                /* one-shot timer, created on first use */
    bool sync_armed, sync_expired;
} gui;

static double now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1e3 + (double)t.tv_nsec / 1e6;
}

/* AER_TRACE_STARTUP: phase timestamps (ms since aer_gui_main entry) on stderr. */
static int trace_on = -1;
static double trace_t0;
static struct {
    double render_ms, pump_ms;
    unsigned frames;
    size_t bytes;
    double lat_t0;      /* output arrival not yet shown, 0 = none */
    double lat[4096];   /* arrival -> commit of the frame showing it (ms) */
    unsigned nlat;
    double key_t0;      /* key handled, its echo not yet shown, 0 = none */
    double klat[4096];  /* key -> commit of the first frame showing output after it (ms) */
    unsigned nklat;
} stats;

static int cmp_d(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

static void print_pct(const char *what, double *v, unsigned n)
{
    if (!n) return;
    qsort(v, n, sizeof *v, cmp_d);
    fprintf(stderr, "aer: %s n=%u p50=%.3f p95=%.3f p99=%.3f max=%.3f ms\n", what, n, v[n / 2],
            v[n * 95 / 100], v[n * 99 / 100], v[n - 1]);
}

static void print_stats(void)
{
    fprintf(stderr, "aer: stats frames=%u render_ms=%.2f pump_ms=%.2f bytes=%zu\n", stats.frames,
            stats.render_ms, stats.pump_ms, stats.bytes);
    print_pct("output->commit", stats.lat, stats.nlat);
    /* Includes the shell's echo round trip through the PTY, which aer does not control. */
    print_pct("key->commit", stats.klat, stats.nklat);
}
static void trace(const char *what)
{
    if (trace_on < 0) {
        trace_on = getenv("AER_TRACE_STARTUP") != NULL;
        trace_t0 = now_ms();
    }
    if (trace_on) fprintf(stderr, "aer: %-22s %7.2f ms\n", what, now_ms() - trace_t0);
}

static void mark_all(gui *g)
{
    uint64_t next = g->frame + 1;
    for (int y = 0; y < g->rows; y++) g->row_mod[y] = next;
    g->chrome_mod = next;
    g->want_draw = true;
}

static void mark_row(gui *g, int y)
{
    if (y >= 0 && y < g->rows) { g->row_mod[y] = g->frame + 1; g->want_draw = true; }
}

/* ---- config application ---- */

static void cfg_report(void *ctx, unsigned line, const char *msg)
{
    gui *g = ctx;
    if (line) fprintf(stderr, "aer: %s:%u: %s\n", g->cfg_path, line, msg);
    else fprintf(stderr, "aer: %s: %s\n", g->cfg_path, msg);
}

static int scaled(gui *g, int logical) { return (int)lround(logical * (g->font_scale > 0 ? g->font_scale : 1.0)); }

static void layout(gui *g);

/* Re-sizes the open font (scale/zoom change: no fontconfig matching) unless a full re-open is
 * needed (first open, family change). */
static bool open_font(gui *g, double scale)
{
    double size = aer_cfg_n(&g->cfg, AER_SET_FONT_SIZE) + g->font_size;
    if (size < 4) size = 4;
    if (g->font && !g->font_reopen) {
        if (!aer_font_set_size(g->font, size, scale)) return false;
        g->font_scale = scale;
        return true;
    }
    g->font_reopen = false;
    aer_font_quiesce(g->font); /* one fontconfig thread at a time */
    aer_font *f = aer_font_open(aer_cfg_s(&g->cfg, AER_SET_FONT_FAMILY), size, scale);
    if (!f) { fprintf(stderr, "aer: cannot open font '%s'\n", aer_cfg_s(&g->cfg, AER_SET_FONT_FAMILY)); return false; }
    aer_font_close(g->font);
    g->font = f;
    g->font_scale = scale;
    return true;
}

static void apply_config(gui *g, bool initial)
{
    aer_palette_init(&g->pal, aer_cfg_e(&g->cfg, AER_SET_THEME) == 1 ? AER_THEME_LIGHT : AER_THEME_DARK);
    double opacity = aer_cfg_n(&g->cfg, AER_SET_OPACITY);
    if (g->win) aer_win_set_translucent(g->win, opacity < 1.0);
    aer_keymap_build(&g->keymap, &g->cfg, cfg_report, g);
    if (!initial) {
        g->font_reopen = true; /* family may have changed */
        open_font(g, g->font_scale);
        layout(g);
        mark_all(g);
    }
}

static void reload_config(gui *g)
{
    aer_config c;
    if (aer_config_init(&c) < 0) return;
    if (aer_config_load(&c, g->cfg_path, cfg_report, g) < 0) { aer_config_free(&c); return; }
    aer_config_free(&g->cfg);
    g->cfg = c;
    apply_config(g, false);
}

/* ---- layout ---- */

static void layout(gui *g)
{
    if (!g->font) return;
    const aer_metrics *m = aer_font_metrics(g->font);
    const aer_win_state *st = (&g->wst);
    g->dev_w = (int)lround(st->w * st->scale);
    g->dev_h = (int)lround(st->h * st->scale);
    g->ssd = g->wst.ssd;
    g->csd = !g->ssd && !st->fullscreen;
    g->title_h = g->csd ? scaled(g, TITLEBAR_LOGICAL) : 0;
    g->pad = scaled(g, (int)aer_cfg_i(&g->cfg, AER_SET_PADDING));
    g->edge = (g->csd && !st->maximized && !st->tiled) ? EDGE_LOGICAL : 0;
    int cols = (g->dev_w - 2 * g->pad) / m->cw, rows = (g->dev_h - g->title_h - 2 * g->pad) / m->ch;
    if (cols < 2) cols = 2;
    if (rows < 1) rows = 1;
    if (cols > 1000) cols = 1000;
    if (rows > 500) rows = 500;
    if (cols != g->cols || rows != g->rows) {
        uint64_t *rm = calloc((size_t)rows, sizeof *rm);
        aer_cell *tr = calloc((size_t)cols, sizeof *tr);
        if (!rm || !tr) { free(rm); free(tr); return; }
        if (g->session_started &&
            aer_session_resize(&g->s, (uint16_t)cols, (uint16_t)rows, (uint16_t)(cols * m->cw),
                              (uint16_t)(rows * m->ch)) < 0) { free(rm); free(tr); return; }
        free(g->row_mod);
        free(g->tmp_row);
        g->row_mod = rm;
        g->tmp_row = tr;
        g->cols = (uint16_t)cols;
        g->rows = (uint16_t)rows;
        g->has_sel = false;
        if (g->session_started) { /* reflow changes the history length: keep the view in range */
            long max = (long)aer_term_history_lines(g->s.term);
            if (g->view_off > max) g->view_off = max;
        }
    }
    mark_all(g);
}

/* ---- visible rows, history view ---- */

static long history_lines(gui *g) { return (long)aer_term_history_lines(g->s.term); }

static const aer_cell *view_row(gui *g, int y)
{
    long hist = history_lines(g);
    long line = hist + y - g->view_off;
    if (line >= hist) return aer_term_row(g->s.term, (uint16_t)(line - hist));
    uint16_t len = 0;
    const aer_cell *h = line >= 0 ? aer_term_history_row(g->s.term, (size_t)line, &len) : NULL;
    memset(g->tmp_row, 0, (size_t)g->cols * sizeof *g->tmp_row);
    if (h) memcpy(g->tmp_row, h, (size_t)(len < g->cols ? len : g->cols) * sizeof *h);
    return g->tmp_row;
}

static void set_view(gui *g, long off)
{
    long max = history_lines(g);
    if (aer_term_modes(g->s.term) & AER_MODE_ALT_SCREEN) max = 0;
    if (off < 0) off = 0;
    if (off > max) off = max;
    if (off != g->view_off) { g->view_off = off; mark_all(g); }
}

/* ---- selection ---- */

static bool sel_norm(gui *g, sel_pt *a, sel_pt *b)
{
    if (!g->has_sel) return false;
    *a = g->sel_a;
    *b = g->sel_b;
    if (b->line < a->line || (b->line == a->line && b->x < a->x)) { sel_pt t = *a; *a = *b; *b = t; }
    return !(a->line == b->line && a->x == b->x);
}

/* The current search match is shown while the selection still is that match (a click or a
 * resize replaces or clears it). */
static bool match_shown(const gui *g)
{
    return g->search_open && g->search_has && g->has_sel && g->sel_a.line == g->search_m.line0 &&
           g->sel_a.x == g->search_m.x0 && g->sel_b.line == g->search_m.line1 && g->sel_b.x == g->search_m.x1;
}

static int row_spans(gui *g, int y, aer_span *sp)
{
    sel_pt a, b;
    if (!sel_norm(g, &a, &b)) return 0;
    long line = history_lines(g) + y - g->view_off;
    if (line < a.line || line > b.line) return 0;
    int x0 = line == a.line ? a.x : 0, x1 = line == b.line ? b.x : g->cols;
    if (x1 <= x0) return 0;
    *sp = (aer_span){ x0, x1, match_shown(g) ? g->pal.match : g->pal.selection };
    return 1;
}

static const aer_cell *abs_row(gui *g, long line, uint16_t *len)
{
    long hist = history_lines(g);
    if (line >= hist) { *len = g->cols; return aer_term_row(g->s.term, (uint16_t)(line - hist)); }
    return line >= 0 ? aer_term_history_row(g->s.term, (size_t)line, len) : NULL;
}

static void copy_selection(gui *g)
{
    sel_pt a, b;
    if (!sel_norm(g, &a, &b)) return;
    /* Per cell: base + AER_MAX_MARKS marks, 4 UTF-8 bytes each. */
    size_t cap = (size_t)(b.line - a.line + 1) * ((size_t)g->cols * 4 * (1 + AER_MAX_MARKS) + 1) + 1, n = 0;
    if (cap > (64u << 20)) return;
    char *out = malloc(cap);
    if (!out) return;
    for (long line = a.line; line <= b.line; line++) {
        uint16_t len = 0;
        const aer_cell *r = abs_row(g, line, &len);
        int x0 = line == a.line ? a.x : 0, x1 = line == b.line ? b.x : g->cols;
        /* History rows may be wider than the window (no reflow): cap is sized for g->cols. */
        if (x1 > len) x1 = len;
        if (x1 > g->cols) x1 = g->cols;
        if (x0 < 0) x0 = 0;
        size_t start = n, keep = n;
        for (int x = x0; r && x < x1; x++) {
            if (r[x].flags & AER_CELL_WIDE_SPACER) continue;
            uint32_t cp = r[x].cp ? r[x].cp : ' ';
            n += aer_utf8_encode(cp, out + n);
            uint32_t mk[AER_MAX_MARKS];
            size_t nm = aer_term_marks(g->s.term, &r[x], mk, AER_MAX_MARKS);
            for (size_t i = 0; i < nm && i < AER_MAX_MARKS; i++) n += aer_utf8_encode(mk[i], out + n);
            if (cp != ' ' || nm) keep = n;
        }
        bool wrapped = r && len > 0 && len == g->cols && (r[len - 1].flags & AER_CELL_WRAPPED);
        if (line != b.line && !wrapped) { n = keep; out[n++] = '\n'; }
        else if (line == b.line) n = keep > start || n == start ? keep : n;
    }
    aer_win_set_clipboard(g->win, out, n);
    free(out);
}

static bool is_word(uint32_t cp) { return cp > ' ' && !strchr("\"'`()[]{}<>|;,", (int)(cp < 128 ? cp : 'a')); }

static void select_word(gui *g, int x, long line)
{
    uint16_t len = 0;
    const aer_cell *r = abs_row(g, line, &len);
    if (len > g->cols) len = (uint16_t)g->cols; /* history rows can be wider than the window */
    if (!r || x >= len || !is_word(r[x].cp)) return;
    int a = x, b = x;
    while (a > 0 && is_word(r[a - 1].cp)) a--;
    while (b + 1 < len && is_word(r[b + 1].cp)) b++;
    g->sel_a = (sel_pt){ a, line };
    g->sel_b = (sel_pt){ b + 1, line };
    g->has_sel = true;
}

/* ---- drawing ---- */

static void draw_text(gui *g, aer_canvas *cv, int x, int baseline, const char *s, uint32_t rgb, int max_w)
{
    const aer_metrics *m = aer_font_metrics(g->font);
    const unsigned char *p = (const unsigned char *)s;
    int pen = x;
    while (*p && pen + m->cw <= x + max_w) {
        uint32_t cp = *p++;
        if (cp >= 0xc0) { /* decode UTF-8 (title is sanitized UTF-8) */
            int n = cp >= 0xf0 ? 3 : cp >= 0xe0 ? 2 : 1;
            cp &= 0x3fu >> n;
            while (n-- && (*p & 0xc0) == 0x80) cp = cp << 6 | (*p++ & 0x3fu);
        }
        const aer_glyph *gl = aer_font_glyph(g->font, cp, 0);
        if (gl) aer_blend_mask(cv, pen + gl->left, baseline - gl->top, gl, rgb);
        pen += (aer_wcwidth(cp) == 2 ? 2 : 1) * m->cw;
    }
}

static void draw_titlebar(gui *g, aer_canvas *cv)
{
    int h = g->title_h, w = g->dev_w;
    aer_fill(cv, 0, 0, w, h, g->pal.surface, 255);
    aer_fill(cv, 0, h - scaled(g, 1), w, scaled(g, 1), g->pal.border, 255);
    const aer_metrics *m = aer_font_metrics(g->font);
    int bw = scaled(g, 40), icon = scaled(g, 10);
    double lw = g->font_scale > 1.4 ? 1.5 * g->font_scale / 1.5 : 1.2;
    uint32_t fg = g->focused ? g->pal.text : g->pal.text_muted;
    for (int i = 1; i <= 3; i++) {
        int bx = w - bw * (4 - i), cx = bx + bw / 2, cy = h / 2;
        if (g->hover_btn == i) {
            int r = scaled(g, 14);
            aer_fill_rounded(cv, cx - r, cy - r, 2 * r, 2 * r, r, i == 3 ? g->pal.danger : g->pal.border, 255);
        }
        uint32_t ic = (g->hover_btn == 3 && i == 3) ? g->pal.accent_text : fg;
        double hi = icon / 2.0;
        if (i == 1) aer_stroke_line(cv, cx - hi, cy + 0.5, cx + hi, cy + 0.5, lw, ic);
        else if (i == 2) {
            aer_stroke_line(cv, cx - hi, cy - hi, cx + hi, cy - hi, lw, ic);
            aer_stroke_line(cv, cx + hi, cy - hi, cx + hi, cy + hi, lw, ic);
            aer_stroke_line(cv, cx + hi, cy + hi, cx - hi, cy + hi, lw, ic);
            aer_stroke_line(cv, cx - hi, cy + hi, cx - hi, cy - hi, lw, ic);
        } else {
            aer_stroke_line(cv, cx - hi, cy - hi, cx + hi, cy + hi, lw, ic);
            aer_stroke_line(cv, cx + hi, cy - hi, cx - hi, cy + hi, lw, ic);
        }
    }
    /* Title centred in the space left of the buttons. */
    int avail = w - 3 * bw - 2 * scaled(g, 16);
    int tw = 0;
    for (const unsigned char *p = (const unsigned char *)g->title; *p; p++) tw += (*p & 0xc0) != 0x80;
    tw *= m->cw;
    if (tw > avail) tw = avail;
    int tx = (w - tw) / 2;
    if (tx + tw > w - 3 * bw - scaled(g, 16)) tx = w - 3 * bw - scaled(g, 16) - tw;
    if (tx < scaled(g, 16)) tx = scaled(g, 16);
    draw_text(g, cv, tx, (h - m->ch) / 2 + m->ascent, g->title, fg, avail);
}

/* Search bar: a raised panel over the top-right of the grid. Returns its height (device px). */
static void search_bar_rect(gui *g, int *x, int *y, int *w, int *h)
{
    const aer_metrics *m = aer_font_metrics(g->font);
    int grid_w = g->cols * m->cw, inset = scaled(g, 8);
    *w = 36 * m->cw;
    if (*w > grid_w - 2 * inset) *w = grid_w - 2 * inset;
    if (*w < 8 * m->cw) *w = grid_w;
    *h = m->ch + 2 * scaled(g, 6);
    *x = g->pad + grid_w - *w - inset;
    if (*x < 0) *x = 0;
    *y = g->title_h + g->pad + inset / 2;
}

static void draw_search_bar(gui *g, aer_canvas *cv)
{
    const aer_metrics *m = aer_font_metrics(g->font);
    int x, y, w, h;
    search_bar_rect(g, &x, &y, &w, &h);
    int r = scaled(g, 6), b = scaled(g, 1);
    aer_fill_rounded(cv, x, y, w, h, r, g->pal.focus_ring, 255);
    aer_fill_rounded(cv, x + b, y + b, w - 2 * b, h - 2 * b, r - b > 0 ? r - b : 0, g->pal.surface_raised, 255);
    char status[32];
    if (!g->search_len) snprintf(status, sizeof status, "Find");
    else if (!g->search_has) snprintf(status, sizeof status, "No matches");
    else snprintf(status, sizeof status, "%zu of %zu", g->search_i, g->search_n);
    int sw = (int)strlen(status) * m->cw, pad = scaled(g, 10), base = y + (h - m->ch) / 2 + m->ascent;
    draw_text(g, cv, x + w - pad - sw, base, status, g->pal.text_muted, sw);
    int qx = x + pad, qmax = w - 3 * pad - sw;
    /* Show the end of a long query. */
    const char *q = g->search_q;
    size_t qlen = g->search_len, cells = 0;
    for (size_t i = 0; i < qlen; i++) cells += ((unsigned char)q[i] & 0xc0) != 0x80;
    while (qmax > 0 && (int)cells * m->cw > qmax - m->cw && qlen) {
        do { q++; qlen--; } while (qlen && ((unsigned char)*q & 0xc0) == 0x80);
        cells--;
    }
    char shown[sizeof g->search_q];
    memcpy(shown, q, qlen);
    shown[qlen] = 0;
    draw_text(g, cv, qx, base, shown, g->pal.text, qmax);
    int cx = qx + (int)cells * m->cw; /* caret */
    if (g->focused) aer_fill(cv, cx, y + (h - m->ch) / 2, scaled(g, 2) > 1 ? scaled(g, 2) : 1, m->ch, g->pal.accent, 255);
    aer_win_damage(g->win, x, y, w, h);
}

static size_t term_marks(void *ctx, const aer_cell *c, uint32_t *out, size_t cap)
{
    return aer_term_marks(ctx, c, out, cap);
}

static void render_frame(gui *g);
enum { SYNC_MAX_MS = 150 }; /* an application cannot freeze the display longer than this */

static void on_sync_timer(void *ctx, int fd, uint32_t ev);
static void on_keys_timer(void *ctx, int fd, uint32_t ev);
static void keys_arm(gui *g, long ms);

/* Mode 2026: while set, frames are not presented (the app is mid-update), bounded in time. */
static bool sync_hold(gui *g)
{
    bool on = aer_term_modes(g->s.term) & AER_MODE_SYNC_OUTPUT;
    if (!on) {
        if (g->sync_armed) {
            struct itimerspec off = { 0 };
            timerfd_settime(g->sync_fd, 0, &off, NULL);
        }
        g->sync_armed = g->sync_expired = false;
        return false;
    }
    if (g->sync_expired) return false;
    if (!g->sync_armed) {
        if (g->sync_fd < 0) {
            g->sync_fd = timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC);
            if (g->sync_fd < 0 || aer_loop_add(&g->loop, g->sync_fd, EPOLLIN, on_sync_timer, g) < 0) return false;
        }
        struct itimerspec its = { .it_value = { 0, SYNC_MAX_MS * 1000000L } };
        timerfd_settime(g->sync_fd, 0, &its, NULL);
        g->sync_armed = true;
    }
    return true;
}

static void render(gui *g)
{
    if (!g->configured || !g->font || !g->session_started || aer_win_frame_pending(g->win)) return;
    if (sync_hold(g)) return; /* want_draw stays set */
    if (trace_on <= 0) { render_frame(g); return; }
    double t = now_ms();
    render_frame(g);
    double t1 = now_ms();
    stats.render_ms += t1 - t;
    stats.frames++;
    if (stats.lat_t0 > 0 && aer_win_frame_pending(g->win)) { /* a frame was committed */
        if (stats.nlat < sizeof stats.lat / sizeof stats.lat[0]) stats.lat[stats.nlat++] = t1 - stats.lat_t0;
        if (stats.key_t0 > 0 && stats.lat_t0 >= stats.key_t0) {
            if (stats.nklat < sizeof stats.klat / sizeof stats.klat[0]) stats.klat[stats.nklat++] = t1 - stats.key_t0;
            stats.key_t0 = 0;
        }
        stats.lat_t0 = 0;
    }
}

static void render_frame(gui *g)
{
    g->want_draw = false;
    uint64_t last;
    aer_canvas *cv = aer_win_begin(g->win, &last);
    if (!cv) { g->want_draw = true; return; }
    if (cv->w != g->dev_w || cv->h != g->dev_h) last = 0;
    const aer_metrics *m = aer_font_metrics(g->font);
    uint8_t alpha = (uint8_t)lround(aer_cfg_n(&g->cfg, AER_SET_OPACITY) * 255.0);
    int ox = g->pad, oy = g->title_h + g->pad;
    int grid_w = g->cols * m->cw, grid_h = g->rows * m->ch;

    if (last == 0 || g->chrome_mod > last) {
        /* Background around the grid (padding and remainder). */
        aer_fill(cv, 0, g->title_h, g->dev_w, oy - g->title_h, g->pal.bg, alpha);
        aer_fill(cv, 0, oy + grid_h, g->dev_w, g->dev_h - oy - grid_h, g->pal.bg, alpha);
        aer_fill(cv, 0, oy, ox, grid_h, g->pal.bg, alpha);
        aer_fill(cv, ox + grid_w, oy, g->dev_w - ox - grid_w, grid_h, g->pal.bg, alpha);
        if (g->csd) draw_titlebar(g, cv);
        aer_win_damage(g->win, 0, 0, g->dev_w, g->dev_h);
    }

    aer_cursor cur = aer_term_get_cursor(g->s.term);
    bool blink = cur.blink || aer_cfg_b(&g->cfg, AER_SET_CURSOR_BLINK);
    if (!(aer_term_modes(g->s.term) & AER_MODE_CURSOR_VISIBLE)) cur.visible = false;
    if (blink && g->focused && !g->blink_on) cur.visible = false;
    if (g->view_off > 0) cur.visible = false;
    int cfg_style = aer_cfg_e(&g->cfg, AER_SET_CURSOR_STYLE);
    if (cur.style == AER_CURSOR_BLOCK && !cur.blink && cfg_style != AER_CURSOR_BLOCK) cur.style = (uint8_t)cfg_style;

    aer_render_ctx rc = { cv, m, &g->pal, ox, oy, alpha, aer_font_glyph, g->font, term_marks, g->s.term };
    if (g->search_open) { /* rows under the bar are redrawn with it every frame */
        int bx, by, bw, bh;
        search_bar_rect(g, &bx, &by, &bw, &bh);
        for (int y = 0; y < g->rows && oy + y * m->ch < by + bh; y++) g->row_mod[y] = g->frame + 1;
    }
    for (int y = 0; y < g->rows; y++) {
        if (last != 0 && g->row_mod[y] <= last) continue;
        aer_span sp;
        int ns = row_spans(g, y, &sp);
        aer_render_row(&rc, y, view_row(g, y), g->cols, &sp, ns, y == cur.y ? cur.x : -1, cur, g->focused);
        aer_win_damage(g->win, ox, oy + y * m->ch, grid_w, m->ch);
    }
    if (match_shown(g)) { /* accent underline marks the current match */
        long top = history_lines(g) - g->view_off;
        int t = scaled(g, 2) > 1 ? scaled(g, 2) : 1;
        for (long l = g->search_m.line0; l <= g->search_m.line1; l++) {
            int y = (int)(l - top);
            if (y < 0 || y >= g->rows || (last != 0 && g->row_mod[y] <= last)) continue;
            int x0 = l == g->search_m.line0 ? g->search_m.x0 : 0, x1 = l == g->search_m.line1 ? g->search_m.x1 : g->cols;
            aer_fill(cv, ox + x0 * m->cw, oy + (y + 1) * m->ch - t, (x1 - x0) * m->cw, t, g->pal.accent, 255);
        }
    }
    if (g->search_open) draw_search_bar(g, cv);
    /* Debug aid for visual verification: AER_SCREENSHOT=path.ppm dumps every committed frame
     * exactly as rendered (device pixels). Off unless the variable is set. */
    const char *shot = getenv("AER_SCREENSHOT");
    if (shot) {
        FILE *f = fopen(shot, "wb");
        if (f) {
            fprintf(f, "P6\n%d %d\n255\n", cv->w, cv->h);
            for (int i = 0; i < cv->w * cv->h; i++) {
                uint32_t p = cv->px[i];
                unsigned char rgb[3] = { (unsigned char)(p >> 16), (unsigned char)(p >> 8), (unsigned char)p };
                fwrite(rgb, 1, 3, f);
            }
            fclose(f);
        }
    }
    aer_win_commit(g->win, ++g->frame);
    if (g->frame == 1) trace("first frame committed");
    if (g->frame == 1 && getenv("AER_DEBUG_KEYS")) {
        g->keys_fd = timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC);
        if (g->keys_fd >= 0 && aer_loop_add(&g->loop, g->keys_fd, EPOLLIN, on_keys_timer, g) == 0) {
            g->keys_next = getenv("AER_DEBUG_KEYS");
            keys_arm(g, 300);
        }
    }
    if (g->frame == 1 && getenv("AER_TRACE_STARTUP")) {
        struct timespec t;
        clock_gettime(CLOCK_REALTIME, &t);
        fprintf(stderr, "aer: first-frame-realtime-ns %lld\n", (long long)t.tv_sec * 1000000000LL + t.tv_nsec);
    }
}

/* ---- session / terminal updates ---- */

static void after_output(gui *g)
{
    aer_term *t = g->s.term;
    bool any = false;
    for (uint16_t y = 0; y < g->rows; y++)
        if (aer_term_row_dirty(t, y)) { any = true; if (g->view_off == 0) mark_row(g, y); }
    aer_term_clear_damage(t);
    if (any && g->view_off > 0) mark_all(g);
    aer_cursor c = aer_term_get_cursor(t);
    if (c.x != g->last_cur.x || c.y != g->last_cur.y || c.visible != g->last_cur.visible ||
        c.style != g->last_cur.style) {
        mark_row(g, g->last_cur.y);
        mark_row(g, c.y);
        g->last_cur = c;
    }
    bool changed;
    const char *title = aer_term_title(t, &changed);
    if (changed) {
        snprintf(g->title, sizeof g->title, "%s", title[0] ? title : "aer");
        size_t tl = strlen(g->title); /* truncation must not split a UTF-8 sequence */
        if (tl == sizeof g->title - 1) {
            size_t k = tl;
            while (k > 0 && ((unsigned char)g->title[k - 1] & 0xc0) == 0x80) k--;
            if (k > 0 && (unsigned char)g->title[k - 1] >= 0xc0) {
                unsigned char lead = (unsigned char)g->title[k - 1];
                size_t need = lead >= 0xf0 ? 4 : lead >= 0xe0 ? 3 : 2;
                if (tl - (k - 1) < need) g->title[k - 1] = 0;
            }
        }
        aer_win_set_title(g->win, g->title);
        g->chrome_mod = g->frame + 1;
        g->want_draw = true;
    }
    aer_term_take_bell(t); /* visual bell: M2 */
    size_t clen;
    uint8_t *clip = aer_term_take_clipboard(t, &clen);
    if (clip && aer_cfg_e(&g->cfg, AER_SET_CLIPBOARD_WRITE) == 0) aer_win_set_clipboard(g->win, (const char *)clip, clen);
    free(clip);
}

static void arm_blink(gui *g)
{
    aer_cursor c = aer_term_get_cursor(g->s.term);
    bool want = g->focused && (c.blink || aer_cfg_b(&g->cfg, AER_SET_CURSOR_BLINK)) &&
                now_ms() - g->last_activity < BLINK_IDLE_STOP_MS;
    if (want == g->blink_armed) return;
    g->blink_armed = want;
    struct itimerspec its = { 0 };
    if (want) its.it_value.tv_nsec = its.it_interval.tv_nsec = BLINK_MS * 1000000L;
    timerfd_settime(g->blink_fd, 0, &its, NULL);
    if (!want && !g->blink_on) { g->blink_on = true; mark_row(g, c.y); }
}

static void activity(gui *g)
{
    g->last_activity = now_ms();
    if (!g->blink_on) { g->blink_on = true; mark_row(g, g->last_cur.y); }
    arm_blink(g);
}

static void on_pty(void *ctx, int fd, uint32_t ev)
{
    gui *g = ctx;
    (void)fd;
    if (ev & EPOLLOUT) aer_session_flush(&g->s);
    if (ev & (EPOLLIN | EPOLLHUP | EPOLLERR)) {
        bool more;
        double t = trace_on > 0 ? now_ms() : 0;
        size_t got = aer_session_pump(&g->s, &more);
        if (got) { after_output(g); activity(g); }
        if (trace_on > 0) {
            stats.pump_ms += now_ms() - t;
            stats.bytes += got;
            if (got && stats.lat_t0 == 0) stats.lat_t0 = t;
        }
    }
    if (g->s.eof) aer_loop_del(&g->loop, g->s.pty.master);
    else aer_loop_mod(&g->loop, g->s.pty.master, EPOLLIN | (aer_session_want_write(&g->s) ? EPOLLOUT : 0u));
}

static void send_bytes(gui *g, const char *b, size_t n)
{
    if (!n || g->s.eof) return;
    if (aer_session_send(&g->s, b, n) < 0) fprintf(stderr, "aer: input dropped (child not reading)\n");
    if (aer_session_want_write(&g->s)) aer_loop_mod(&g->loop, g->s.pty.master, EPOLLIN | EPOLLOUT);
}

static bool start_session(gui *g)
{
    const char *shell = aer_cfg_s(&g->cfg, AER_SET_SHELL);
    const char *argv[] = { "/bin/sh", "-c", shell, NULL };
    const char *const *cmd = g->cmd ? g->cmd : shell[0] ? argv : NULL;
    size_t sb = (size_t)aer_cfg_i(&g->cfg, AER_SET_SCROLLBACK_MIB) << 20;
    int r = aer_session_start(&g->s, cmd, NULL, g->cols, g->rows, sb);
    if (r < 0) { fprintf(stderr, "aer: cannot start shell: %s\n", strerror(-r)); return false; }
    aer_loop_add(&g->loop, g->s.pty.master, EPOLLIN, on_pty, g);
    g->session_started = true;
    return true;
}

/* ---- window callbacks ---- */

static void on_configure(void *ud, const aer_win_state *st)
{
    gui *g = ud;
    g->wst = *st;
    trace("configure");
    if (!g->font || fabs(st->scale - g->font_scale) > 1e-6) open_font(g, st->scale);
    trace("configure: font ready");
    g->configured = true;
    layout(g);
}

static void on_close(void *ud) { ((gui *)ud)->quit = true; }

static void send_bytes(gui *g, const char *b, size_t n);

static void on_focus(void *ud, bool in)
{
    gui *g = ud;
    g->focused = in;
    if (g->session_started && (aer_term_modes(g->s.term) & AER_MODE_FOCUS_EVENTS))
        send_bytes(g, in ? "\x1b[I" : "\x1b[O", 3);
    g->chrome_mod = g->frame + 1;
    mark_row(g, g->last_cur.y);
    activity(g);
}

static void font_delta(gui *g, double d)
{
    g->font_size = d == 0 ? 0 : g->font_size + d;
    if (open_font(g, g->font_scale)) layout(g);
}

/* ---- scrollback search ---- */

static const aer_cell *search_row(void *ctx, long line, uint16_t *len) { return abs_row(ctx, line, len); }

static aer_search_src search_src(gui *g)
{
    long hist = history_lines(g);
    bool alt = aer_term_modes(g->s.term) & AER_MODE_ALT_SCREEN; /* history belongs to the primary screen */
    return (aer_search_src){ search_row, g, alt ? hist : 0, hist + g->rows - 1, g->cols };
}

/* Find from (line, x) in direction dir; on success select the match and bring it into view. */
static void search_go(gui *g, long line, int x, int dir)
{
    uint32_t q[AER_SEARCH_QUERY_MAX];
    int fold;
    size_t qn = aer_search_prepare(g->search_q, g->search_len, q, AER_SEARCH_QUERY_MAX, &fold);
    aer_search_src src = search_src(g);
    aer_match m;
    g->search_has = qn && aer_search_find(&src, q, qn, fold, line, x, dir, &m);
    g->search_n = g->search_i = 0;
    if (g->search_has) {
        g->search_m = m;
        size_t before;
        g->search_n = aer_search_count(&src, q, qn, fold, m.line0, m.x0, &before);
        g->search_i = before + 1;
        g->sel_a = (sel_pt){ m.x0, m.line0 };
        g->sel_b = (sel_pt){ m.x1, m.line1 };
        g->has_sel = true;
        g->selecting = false;
        long hist = history_lines(g), top = hist - g->view_off, bot = top + g->rows - 1;
        if (m.line0 < top || m.line1 > bot) set_view(g, hist - m.line0 - g->rows / 2); /* centre it */
    } else {
        g->has_sel = false;
    }
    mark_all(g);
}

static void search_close(gui *g)
{
    g->search_open = false;
    mark_all(g);
    g->chrome_mod = g->frame + 1;
}

/* Keys while the search bar is open never reach the program. */
static void search_key(gui *g, uint32_t ks, const char *text, size_t len, unsigned mods)
{
    switch (ks) {
    case XKB_KEY_Escape: search_close(g); return;
    case XKB_KEY_Return:
    case XKB_KEY_KP_Enter:
        if (!g->search_has) { search_go(g, g->search_anchor.line, g->search_anchor.x, -1); return; }
        if (mods & AER_MOD_SHIFT) search_go(g, g->search_m.line0, g->search_m.x0, 1);
        else search_go(g, g->search_m.line0, g->search_m.x0, -1);
        return;
    case XKB_KEY_BackSpace:
        while (g->search_len > 0 && ((unsigned char)g->search_q[g->search_len - 1] & 0xc0) == 0x80) g->search_len--;
        if (g->search_len > 0) g->search_len--;
        break;
    default:
        if (mods & (AER_MOD_CTRL | AER_MOD_ALT | AER_MOD_SUPER)) return;
        if (len == 0 || (unsigned char)text[0] < 0x20 || text[0] == 0x7f) return;
        if (len > sizeof g->search_q - 1 - g->search_len) return;
        memcpy(g->search_q + g->search_len, text, len);
        g->search_len += len;
        break;
    }
    /* Query changed: incremental, the newest match before where the bar was opened. */
    search_go(g, g->search_anchor.line, g->search_anchor.x, -1);
}

static void search_toggle(gui *g)
{
    if (g->search_open) { search_close(g); return; }
    g->search_open = true;
    g->search_has = false;
    g->search_n = g->search_i = 0;
    g->search_anchor = (sel_pt){ g->cols, history_lines(g) - g->view_off + g->rows - 1 };
    if (g->search_len) search_go(g, g->search_anchor.line, g->search_anchor.x, -1); /* last query */
    mark_all(g);
}

static void on_key(void *ud, uint32_t ks, const char *text, size_t len, unsigned mods)
{
    gui *g = ud;
    activity(g);
    if (trace_on > 0 && stats.key_t0 == 0) stats.key_t0 = now_ms();
    long page = g->rows > 1 ? g->rows - 1 : 1;
    switch (aer_keymap_lookup(&g->keymap, ks, mods)) {
    case AER_SET_KEY_COPY: copy_selection(g); return;
    case AER_SET_KEY_PASTE: if (!g->search_open) aer_win_request_paste(g->win); return;
    case AER_SET_KEY_SEARCH: search_toggle(g); return;
    case AER_SET_KEY_FONT_BIGGER: font_delta(g, 1); return;
    case AER_SET_KEY_FONT_SMALLER: font_delta(g, -1); return;
    case AER_SET_KEY_FONT_RESET: font_delta(g, 0); return;
    case AER_SET_KEY_PAGE_UP: set_view(g, g->view_off + page); return;
    case AER_SET_KEY_PAGE_DOWN: set_view(g, g->view_off - page); return;
    case AER_SET_KEY_SCROLL_TOP: set_view(g, LONG_MAX); return;
    case AER_SET_KEY_SCROLL_BOTTOM: set_view(g, 0); return;
    default: break;
    }
    if (g->search_open) { search_key(g, ks, text, len, mods); return; }
    char out[64];
    size_t n = aer_key_encode(ks, text, len, mods, aer_term_modes(g->s.term), out, sizeof out);
    if (n) { set_view(g, 0); send_bytes(g, out, n); }
}

static void on_paste(void *ud, const char *data, size_t len)
{
    gui *g = ud;
    char *buf = malloc(len + 16);
    if (!buf) return;
    size_t n = aer_paste_encode(data, len, aer_term_modes(g->s.term), buf, len + 16);
    set_view(g, 0);
    send_bytes(g, buf, n);
    free(buf);
}

/* Map a logical point to a grid cell (clamped). */
static sel_pt cell_at(gui *g, double lx, double ly)
{
    const aer_metrics *m = aer_font_metrics(g->font);
    double s = (&g->wst)->scale;
    int x = (int)floor((lx * s - g->pad + m->cw / 2.0) / m->cw);
    int y = (int)floor((ly * s - g->title_h - g->pad) / m->ch);
    if (x < 0) x = 0;
    if (x > g->cols) x = g->cols;
    if (y < 0) y = 0;
    if (y >= g->rows) y = g->rows - 1;
    return (sel_pt){ x, history_lines(g) + y - g->view_off };
}

static unsigned edge_at(gui *g, double lx, double ly)
{
    const aer_win_state *st = (&g->wst);
    if (!g->edge) return AER_EDGE_NONE;
    unsigned e = 0;
    if (lx < g->edge) e |= AER_EDGE_LEFT;
    if (lx >= st->w - g->edge) e |= AER_EDGE_RIGHT;
    if (ly < g->edge) e |= AER_EDGE_TOP;
    if (ly >= st->h - g->edge) e |= AER_EDGE_BOTTOM;
    return e;
}

static int button_at(gui *g, double lx, double ly)
{
    const aer_win_state *st = (&g->wst);
    if (!g->csd || ly >= TITLEBAR_LOGICAL) return 0;
    int i = (int)((st->w - lx) / 40.0); /* 0 = close, 1 = maximize, 2 = minimize */
    return lx < st->w && i <= 2 ? 3 - i : 0;
}

/* Report a pointer event to the application if it enabled mouse tracking. Shift keeps local
 * selection available (xterm convention). Returns true if the event was consumed. */
static bool mouse_report(gui *g, enum aer_ptr_ev ev, double lx, double ly, int button, unsigned mods, bool chrome)
{
    uint32_t modes = aer_term_modes(g->s.term);
    if (!(modes & AER_MODE_MOUSE_TRACKING) || (mods & AER_MOD_SHIFT) || g->view_off) return false;
    if (chrome && !(ev == AER_PTR_RELEASE && g->mouse_held)) return false;
    const aer_metrics *m = aer_font_metrics(g->font);
    double s = g->wst.scale;
    double px = lx * s - g->pad, py = ly * s - g->title_h - g->pad;
    if (px < 0) px = 0;
    if (py < 0) py = 0;
    uint32_t col = (uint32_t)(px / m->cw), row = (uint32_t)(py / m->ch);
    if (col >= g->cols) col = (uint32_t)g->cols - 1;
    if (row >= g->rows) row = (uint32_t)g->rows - 1;
    enum aer_mouse_kind k;
    int b = button;
    if (ev == AER_PTR_PRESS) { k = AER_MOUSE_PRESS; g->mouse_held |= 1u << b; }
    else if (ev == AER_PTR_RELEASE) {
        if (!(g->mouse_held & (1u << b))) return false; /* press was not reported (e.g. Shift) */
        k = AER_MOUSE_RELEASE;
        g->mouse_held &= ~(1u << b);
    } else {
        /* Report motion only when the reported position changes. */
        bool pix = modes & AER_MODE_MOUSE_SGR_PIXELS;
        uint32_t ux = pix ? (uint32_t)px : col, uy = pix ? (uint32_t)py : row;
        if (ux == g->mouse_last_x && uy == g->mouse_last_y) return true;
        g->mouse_last_x = ux;
        g->mouse_last_y = uy;
        k = AER_MOUSE_MOTION;
        b = 0;
        for (int i = 1; i <= 3; i++) if (g->mouse_held & (1u << i)) { b = i; break; }
    }
    char out[64];
    size_t n = aer_mouse_encode(k, b, g->mouse_held != 0, mods, col, row, (uint32_t)px, (uint32_t)py, modes, out, sizeof out);
    if (n) send_bytes(g, out, n);
    return true;
}

static void on_pointer(void *ud, enum aer_ptr_ev ev, double x, double y, int button, unsigned mods)
{
    gui *g = ud;
    if (!g->font) return;
    unsigned edge = edge_at(g, x, y);
    int btn = button_at(g, x, y);
    bool in_title = g->csd && y < TITLEBAR_LOGICAL && !edge;
    if (ev == AER_PTR_LEAVE) btn = 0;
    if (btn != g->hover_btn) { g->hover_btn = btn; g->chrome_mod = g->frame + 1; g->want_draw = true; }

    if (ev == AER_PTR_MOTION || ev == AER_PTR_ENTER) {
        static const enum aer_ptr_shape shapes[16] = {
            [AER_EDGE_TOP] = AER_PTR_RESIZE_N, [AER_EDGE_BOTTOM] = AER_PTR_RESIZE_S,
            [AER_EDGE_LEFT] = AER_PTR_RESIZE_W, [AER_EDGE_RIGHT] = AER_PTR_RESIZE_E,
            [AER_EDGE_TOP | AER_EDGE_LEFT] = AER_PTR_RESIZE_NW, [AER_EDGE_TOP | AER_EDGE_RIGHT] = AER_PTR_RESIZE_NE,
            [AER_EDGE_BOTTOM | AER_EDGE_LEFT] = AER_PTR_RESIZE_SW, [AER_EDGE_BOTTOM | AER_EDGE_RIGHT] = AER_PTR_RESIZE_SE,
        };
        aer_win_set_pointer(g->win, edge ? shapes[edge] : in_title ? AER_PTR_DEFAULT : AER_PTR_TEXT);
        if (ev == AER_PTR_MOTION && mouse_report(g, ev, x, y, 0, mods, edge || in_title)) return;
        if (g->selecting && ev == AER_PTR_MOTION) {
            sel_pt p = cell_at(g, x, y);
            if (p.x != g->sel_b.x || p.line != g->sel_b.line) { g->sel_b = p; g->has_sel = true; mark_all(g); }
        }
        return;
    }
    if (mouse_report(g, ev, x, y, button, mods, edge || in_title)) return;
    if (ev == AER_PTR_PRESS && button == AER_BTN_LEFT) {
        if (edge) { aer_win_begin_resize(g->win, edge); return; }
        if (in_title) {
            double t = now_ms();
            bool dbl = t - g->click_time < 400;
            g->click_time = t;
            if (btn == 0 && dbl) aer_win_toggle_maximize(g->win);
            else if (btn == 0) aer_win_begin_move(g->win);
            return;
        }
        double t = now_ms();
        g->click_count = t - g->click_time < 400 ? g->click_count + 1 : 1;
        g->click_time = t;
        sel_pt p = cell_at(g, x, y);
        if (g->click_count == 2) { select_word(g, p.x, p.line); g->selecting = false; }
        else if (g->click_count >= 3) {
            g->sel_a = (sel_pt){ 0, p.line };
            g->sel_b = (sel_pt){ g->cols, p.line };
            g->has_sel = true;
            g->selecting = false;
        } else {
            g->sel_a = g->sel_b = p;
            g->has_sel = false;
            g->selecting = true;
        }
        mark_all(g);
    } else if (ev == AER_PTR_RELEASE && button == AER_BTN_LEFT) {
        if (in_title && btn && btn == g->hover_btn) {
            if (btn == 1) aer_win_minimize(g->win);
            else if (btn == 2) aer_win_toggle_maximize(g->win);
            else g->quit = true;
        }
        g->selecting = false;
    } else if (ev == AER_PTR_PRESS && button == AER_BTN_MIDDLE) {
        aer_win_request_paste(g->win);
    }
}

static void on_scroll(void *ud, double x, double y, double lines, unsigned mods)
{
    gui *g = ud;
    g->scroll_acc += lines;
    int n = (int)g->scroll_acc;
    if (!n) return;
    g->scroll_acc -= n;
    uint32_t modes = aer_term_modes(g->s.term);
    if ((modes & AER_MODE_MOUSE_TRACKING) && !(mods & AER_MOD_SHIFT) && !g->view_off) {
        /* Wheel as buttons 4 (up) / 5 (down), one report per line. */
        for (int i = 0; i < abs(n); i++) mouse_report(g, AER_PTR_PRESS, x, y, n < 0 ? 4 : 5, mods, false);
        g->mouse_held &= ~(1u << 4 | 1u << 5); /* wheel buttons have no release */
        return;
    }
    if ((modes & (AER_MODE_ALT_SCREEN | AER_MODE_ALT_SCROLL)) == (AER_MODE_ALT_SCREEN | AER_MODE_ALT_SCROLL)) {
        /* Alternate-scroll: wheel becomes arrow keys in full-screen apps (less, vim). */
        char out[16];
        uint32_t ks = n < 0 ? XKB_KEY_Up : XKB_KEY_Down;
        size_t len = aer_key_encode(ks, "", 0, 0, aer_term_modes(g->s.term), out, sizeof out);
        for (int i = 0; i < abs(n) * 3; i++) send_bytes(g, out, len);
    } else {
        set_view(g, g->view_off - n * 3);
    }
}

static void on_frame(void *ud) { gui *g = ud; if (g->want_draw) render(g); }

static void on_watch(void *ud, int fd, unsigned events);

/* ---- loop callbacks ---- */

static bool wl_readable;
static void on_wl(void *ctx, int fd, uint32_t ev) { (void)ctx; (void)fd; (void)ev; wl_readable = true; }
static void on_wl_timer(void *ctx, int fd, uint32_t ev) { (void)fd; (void)ev; aer_win_timer(((gui *)ctx)->win); }
static void on_watched(void *ctx, int fd, uint32_t ev) { (void)ev; aer_win_fd_ready(((gui *)ctx)->win, fd); }
static void on_watch(void *ud, int fd, unsigned events)
{
    gui *g = ud;
    if (!events) { aer_loop_del(&g->loop, fd); return; }
    uint32_t ev = ((events & AER_WATCH_IN) ? EPOLLIN : 0u) | ((events & AER_WATCH_OUT) ? EPOLLOUT : 0u);
    if (aer_loop_mod(&g->loop, fd, ev) < 0) aer_loop_add(&g->loop, fd, ev, on_watched, g);
}

/* Debug aid for visual verification of interactions (no input injection exists on some
 * compositors): AER_DEBUG_KEYS="ctrl+shift+f f o o Return @500 Escape" replays keys through
 * on_key, one every 120 ms after the first frame; "@ms" waits. Off unless the variable is set. */
static void keys_arm(gui *g, long ms)
{
    struct itimerspec its = { .it_value = { ms / 1000, (ms % 1000) * 1000000L } };
    timerfd_settime(g->keys_fd, 0, &its, NULL);
}

static void on_key(void *ud, uint32_t ks, const char *text, size_t len, unsigned mods);

static void on_keys_timer(void *ctx, int fd, uint32_t ev)
{
    gui *g = ctx;
    (void)ev;
    uint64_t n;
    if (read(fd, &n, sizeof n) != (ssize_t)sizeof n || !g->keys_next) return;
    const char *p = g->keys_next;
    while (*p == ' ') p++;
    if (!*p) { g->keys_next = NULL; return; }
    char tok[64];
    size_t k = 0;
    while (p[k] && p[k] != ' ' && k < sizeof tok - 1) { tok[k] = p[k]; k++; }
    tok[k] = 0;
    g->keys_next = p + k;
    if (tok[0] == '@') { keys_arm(g, strtol(tok + 1, NULL, 10)); return; }
    unsigned mods = 0;
    char *name = tok;
    for (;;) {
        if (!strncmp(name, "ctrl+", 5)) { mods |= AER_MOD_CTRL; name += 5; }
        else if (!strncmp(name, "shift+", 6)) { mods |= AER_MOD_SHIFT; name += 6; }
        else if (!strncmp(name, "alt+", 4)) { mods |= AER_MOD_ALT; name += 4; }
        else break;
    }
    xkb_keysym_t ks = xkb_keysym_from_name(name, XKB_KEYSYM_NO_FLAGS);
    char text[8] = { 0 };
    int tl = 0;
    if (ks != XKB_KEY_NoSymbol && !(mods & AER_MOD_CTRL)) {
        uint32_t cp = xkb_keysym_to_utf32(ks);
        if (cp >= 0x20 && cp != 0x7f) tl = (int)aer_utf8_encode(cp, text);
    }
    if (ks != XKB_KEY_NoSymbol) on_key(g, ks, text, (size_t)tl, mods);
    keys_arm(g, 120);
}

static void on_sync_timer(void *ctx, int fd, uint32_t ev)
{
    gui *g = ctx;
    (void)ev;
    uint64_t n;
    if (read(fd, &n, sizeof n) != (ssize_t)sizeof n) return;
    g->sync_armed = false;
    g->sync_expired = true; /* present now; stays expired until the app resets 2026 */
    g->want_draw = true;
}

static void on_blink(void *ctx, int fd, uint32_t ev)
{
    gui *g = ctx;
    (void)ev;
    uint64_t n;
    if (read(fd, &n, sizeof n) != (ssize_t)sizeof n) return;
    g->blink_on = !g->blink_on;
    mark_row(g, g->last_cur.y);
    arm_blink(g); /* stops after idle */
}

static void on_inotify(void *ctx, int fd, uint32_t ev)
{
    gui *g = ctx;
    (void)ev;
    char buf[4096] __attribute__((aligned(__alignof__(struct inotify_event))));
    bool hit = false;
    ssize_t n;
    const char *base = strrchr(g->cfg_path, '/');
    base = base ? base + 1 : g->cfg_path;
    while ((n = read(fd, buf, sizeof buf)) > 0)
        for (char *p = buf; p < buf + n;) {
            struct inotify_event *e = (struct inotify_event *)p;
            if (e->len && !strcmp(e->name, base)) hit = true;
            p += sizeof *e + e->len;
        }
    if (hit) reload_config(g);
}

static void on_signal(void *ctx, int fd, uint32_t ev)
{
    gui *g = ctx;
    (void)ev;
    struct signalfd_siginfo si;
    while (read(fd, &si, sizeof si) == (ssize_t)sizeof si) {
        if (si.ssi_signo == SIGCHLD) {
            if (aer_pty_reap(&g->s.pty) == 1) g->s.exited = true;
        } else {
            g->quit = true;
        }
    }
}

static void watch_config(gui *g)
{
    char dir[PATH_MAX];
    snprintf(dir, sizeof dir, "%s", g->cfg_path);
    char *slash = strrchr(dir, '/');
    if (!slash) return;
    *slash = '\0';
    g->ino = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (g->ino < 0) return;
    /* Directory may not exist yet (no config): settings UI creates it; watch parent then. */
    if (inotify_add_watch(g->ino, dir, IN_CLOSE_WRITE | IN_MOVED_TO | IN_CREATE) < 0) {
        close(g->ino);
        g->ino = -1;
        return;
    }
    aer_loop_add(&g->loop, g->ino, EPOLLIN, on_inotify, g);
}

int aer_gui_main(const char *const *cmd)
{
    static gui G;
    gui *g = &G;
    g->sfd = g->ino = g->blink_fd = g->sync_fd = g->keys_fd = -1;
    g->blink_on = true;
    g->cmd = cmd;
    snprintf(g->title, sizeof g->title, "aer");

    sigset_t mask;
    sigemptyset(&mask);
    sigaddset(&mask, SIGCHLD);
    sigaddset(&mask, SIGINT);
    sigaddset(&mask, SIGTERM);
    sigprocmask(SIG_BLOCK, &mask, NULL);
    signal(SIGPIPE, SIG_IGN);

    trace("enter");
    if (aer_config_init(&g->cfg) < 0) return 1;
    if (aer_config_default_path(g->cfg_path, sizeof g->cfg_path) == 0)
        aer_config_load(&g->cfg, g->cfg_path, cfg_report, g);
    apply_config(g, true);
    if (aer_loop_init(&g->loop) < 0) return 1;

    trace("config loaded");
    g->cols = 100;
    g->rows = 30;
    g->row_mod = calloc(g->rows, sizeof *g->row_mod);
    g->tmp_row = calloc(g->cols, sizeof *g->tmp_row);
    if (!g->row_mod || !g->tmp_row) return 1;

    /* Startup is ordered so waits overlap work: the shell starts first; the window requests are
     * sent without waiting for the compositor's configure; font discovery (fontconfig, ~15-20 ms)
     * runs while the compositor prepares that configure; the event loop then receives it. */
    if (!start_session(g)) return 1;
    trace("session started");

    aer_win_handler hd = { g, on_configure, on_close, on_key, on_focus, on_pointer, on_scroll,
                          on_frame, on_paste, on_watch };
    g->win = aer_win_open(&hd, "dev.aer.terminal", "aer", 800, 600, aer_cfg_n(&g->cfg, AER_SET_OPACITY) < 1.0);
    if (!g->win) { fprintf(stderr, "aer: cannot connect to a Wayland compositor\n"); aer_session_stop(&g->s); return 1; }
    trace("window requested");

    /* Initial geometry from 1x metrics: 100x30 cells. */
    if (!open_font(g, 1.0)) { aer_session_stop(&g->s); aer_win_destroy(g->win); return 1; }
    trace("font opened (1x)");
    const aer_metrics *m = aer_font_metrics(g->font);
    int pad = (int)aer_cfg_i(&g->cfg, AER_SET_PADDING);
    aer_win_set_size_hint(g->win, 100 * m->cw + 2 * pad, 30 * m->ch + 2 * pad + TITLEBAR_LOGICAL);

    g->sfd = signalfd(-1, &mask, SFD_NONBLOCK | SFD_CLOEXEC);
    g->blink_fd = timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC);
    aer_loop_add(&g->loop, g->sfd, EPOLLIN, on_signal, g);
    aer_loop_add(&g->loop, g->blink_fd, EPOLLIN, on_blink, g);
    aer_loop_add(&g->loop, aer_win_fd(g->win), EPOLLIN, on_wl, g);
    aer_loop_add(&g->loop, aer_win_timer_fd(g->win), EPOLLIN, on_wl_timer, g);
    watch_config(g);

    while (!g->quit) {
        if (g->font && aer_font_check(g->font)) { /* cached font match was stale: re-open */
            g->font_reopen = true;
            if (open_font(g, g->font_scale)) { layout(g); mark_all(g); }
        }
        if (g->want_draw) render(g);
        if (aer_win_prepare(g->win) < 0) break;
        wl_readable = false;
        if (aer_loop_run_once(&g->loop, -1) < 0) { aer_win_dispatch(g->win, false); break; }
        if (aer_win_dispatch(g->win, wl_readable) < 0) break;
        if (g->s.eof && g->s.exited) break;
    }

    if (trace_on > 0) print_stats();
    int st = g->s.pty.exit_status;
    bool exited = g->s.exited;
    aer_session_stop(&g->s); /* SIGHUP to the shell if still running */
    if (!exited) waitpid(-1, NULL, WNOHANG);
    aer_win_destroy(g->win);
    aer_font_close(g->font);
    aer_config_free(&g->cfg);
    if (g->ino >= 0) close(g->ino);
    close(g->sfd);
    close(g->blink_fd);
    if (g->sync_fd >= 0) close(g->sync_fd);
    if (g->keys_fd >= 0) close(g->keys_fd);
    aer_loop_fini(&g->loop);
    free(g->row_mod);
    free(g->tmp_row);
    return exited && WIFEXITED(st) ? WEXITSTATUS(st) : 0;
}
