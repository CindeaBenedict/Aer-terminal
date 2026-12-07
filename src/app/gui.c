/* GUI front-end: one window with tabs; each tab is a pane tree (aer_layout) of terminal sessions.
 * Event loop: Wayland fd, PTYs, signalfd, key-repeat timer, cursor-blink timer, config inotify.
 * Rendering is damage-driven at three levels: the title bar (title_mod), the whole content area
 * (bg_mod: gaps, padding, every pane) and per pane rows (row_mod); a level is redrawn when it
 * changed after the target buffer's last frame. Frames are paced by wl_surface.frame; nothing
 * runs while idle (blink stops after 10 s idle). */
#include "gui.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/inotify.h>
#include <sys/signalfd.h>
#include <sys/stat.h>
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
#include "dbus.h"
#include "aer/config.h"
#include "aer/layout.h"
#include "aer/render.h"
#include "aer/theme.h"
#include "search.h"
#include "session.h"
#include "settings_ui.h"
#include "win.h"
#include "icon_data.h"

#define TITLEBAR_LOGICAL 36
#define EDGE_LOGICAL 6
#define BLINK_MS 530
#define BLINK_IDLE_STOP_MS 10000
#define MAX_PANES 32 /* all tabs together; bounded by the event loop's fd table */
#define MAX_TABS 32
#define TAB_MIN_LOGICAL 96
#define TAB_MAX_LOGICAL 220
#define NEWTAB_LOGICAL 36
#define BTN_LOGICAL 40
#define MENU_LOGICAL 36
#define ICON_LOGICAL 18 /* app icon in the title bar */
#define ICON_SLOT_LOGICAL 34
#define SIDEBAR_LOGICAL 240

typedef struct sel_pt { int x; long line; } sel_pt; /* line: absolute (history index space) */

typedef struct gui gui;

typedef struct pane {
    gui *g;
    uint32_t id;           /* index in gui.panes, also the layout payload */
    aer_session s;
    aer_rect box;          /* pane area in device px (inside it: padding, then the grid) */
    uint16_t cols, rows;
    double note_tok, note_t; /* desktop-notification token bucket (see notify) */
    uint64_t *row_mod;     /* per visible row: frame id at which it last changed */
    aer_cell *tmp_row;     /* history row expansion */
    aer_cursor last_cur;
    long view_off;         /* lines scrolled back from the live view */
    double scroll_acc;
    bool selecting, has_sel;
    sel_pt sel_a, sel_b;
    unsigned mouse_held;   /* reported buttons down (1 << button) */
    uint32_t mouse_last_x, mouse_last_y;
    char title[256];
    aer_palette *pal;      /* theme plus the program's colour overrides (OSC 4/10/11/12); NULL = none */
    uint32_t pal_gen, pal_epoch;
} pane;

typedef struct tab {
    aer_layout lay;
    int arrange;            /* next tiling preset for next-layout (enum aer_arrange) */
} tab;

struct gui {
    uint8_t keys_down[32]; /* evdev codes < 256 whose press went to a pane (release pairing) */
    aer_loop loop;
    aer_win *win;
    aer_win_state wst;      /* last configured window state (valid before win is set) */
    aer_config cfg;
    char cfg_path[PATH_MAX];
    int ino, sfd, blink_fd;
    aer_palette pal;
    aer_font *font;
    double font_scale, font_size;
    bool quit;
    int exit_status;        /* wait status of the last pane to exit */
    bool any_exited;

    pane *panes[MAX_PANES];
    pid_t orphans[2 * MAX_PANES]; /* children of closed panes (sent SIGHUP), reaped on SIGCHLD */
    tab tabs[MAX_TABS];
    int ntabs, cur;         /* tabs, active tab */

    /* geometry in device pixels */
    int dev_w, dev_h, bar_h, pad, edge, gap;
    bool configured, focused, ssd, csd;
    bool focus_mode;        /* title bar and sidebar hidden: only the terminal is shown */
    bool side_open;         /* menu sidebar shown (docked left of the panes) */
    int side_w;             /* its width in device px, 0 when closed */
    unsigned char *icon_px; /* app icon scaled to icon_sz device px (premultiplied BGRA), cached */
    int icon_sz;

    /* damage tracking */
    uint64_t frame;         /* id of the last committed frame */
    uint64_t title_mod;     /* title bar */
    uint64_t bg_mod;        /* content area: gaps, padding, all panes */
    uint32_t theme_epoch;   /* bumped when the palette is rebuilt from the configuration */
    bool attention;         /* a bell asked for attention since focus was lost */
    pane *copy_p;           /* pane in copy mode, or NULL */
    sel_pt copy_c, copy_a;  /* copy-mode cursor and visual anchor (absolute lines) */
    int copy_vis;           /* 0 none, 1 characters, 2 lines */
    pane *qs_p;             /* pane in quick select, or NULL */
    struct qs_match { long line0, line1; int x0, x1; uint32_t off, len; } qs[26]; /* bottom first */
    int qs_n;
    char *qs_text;          /* the matches' text, owned while quick select is on */
    char ime[1025];         /* input-method composition shown at the focused cursor */
    size_t ime_len;
    int ime_cur;            /* caret byte offset, -1 hidden */
    aer_dbus *dbus;         /* session bus, created on first use (notification, system theme) */
    int dbus_fd;            /* fd registered in the loop, -1 none */
    int sys_scheme;         /* AER_SCHEME_* from the portal (theme = system) */
    bool scheme_watched;
    bool want_draw;

    double click_time;
    int click_count;
    pane *ptr_pane;         /* pane a pointer press started in (selection, mouse reports) */
    int drag_node;          /* layout node whose divider is being dragged, or -1 */
    bool tab_drag;          /* the current tab is being dragged along the strip */
    int swallow_btn;        /* button whose press dismissed a menu: its release is dropped */
    sui *set;               /* Settings tab state while that tab exists, else NULL */
    bool set_active;        /* the Settings tab is shown instead of the current terminal tab */
    uint64_t set_mod;       /* frame that last changed the Settings page */
    char about[6][320];     /* About page lines, refreshed when the page is drawn */
    struct {                /* context menu or command palette (popover) */
        bool open, armed;   /* armed: a press landed inside, so its release may activate */
        bool palette;       /* command palette: a filter line above the items, scrolled list */
        int x, y, w, ih, n, sel;
        int top, vis;       /* palette: first shown item, rows shown */
        char q[64];         /* palette filter */
        size_t qn;
        struct { uint8_t act; int16_t key; const char *label; } it[64];
    } menu;

    bool blink_on, blink_armed;
    double last_activity;

    int hover;              /* title bar element under the pointer (HIT_*) */
    char title[256];        /* window title: the focused pane's */
    const char *const *cmd; /* -e command for the first pane, or NULL for the configured shell */
    bool font_reopen;       /* next open_font must re-match the family */
    aer_keymap keymap;

    /* scrollback search (bound to one pane) */
    pane *search_p;
    bool search_has;
    char search_q[1024];
    size_t search_len, search_n, search_i;
    sel_pt search_anchor;
    aer_match search_m;

    int keys_fd;            /* AER_DEBUG_KEYS replay */
    const char *keys_next;
    int sync_fd;            /* mode 2026 cap timer, created on first use */
    bool sync_armed, sync_expired;
};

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

/* ---- panes and tabs ---- */

static tab *cur_tab(gui *g) { return &g->tabs[g->cur]; }
static pane *focused(gui *g) { return g->ntabs ? g->panes[aer_layout_focused(&cur_tab(g)->lay)] : NULL; }

/* Is p shown (in the active tab, and not hidden by a zoomed sibling)? */
static bool pane_visible(gui *g, const pane *p)
{
    const aer_layout *l = &cur_tab(g)->lay;
    if (l->zoomed >= 0) return l->n[l->zoomed].pane == p->id;
    for (int i = 0; i < AER_LAYOUT_MAX_NODES; i++)
        if (l->n[i].used && l->n[i].a < 0 && l->n[i].pane == p->id) return true;
    return false;
}

static void mark_pane(pane *p)
{
    uint64_t next = p->g->frame + 1;
    for (int y = 0; y < p->rows; y++) p->row_mod[y] = next;
    p->g->want_draw = true;
}

static void mark_row(pane *p, int y)
{
    if (y >= 0 && y < p->rows) { p->row_mod[y] = p->g->frame + 1; p->g->want_draw = true; }
}

static void mark_title(gui *g) { g->title_mod = g->frame + 1; g->want_draw = true; }
static void mark_bg(gui *g) { g->bg_mod = g->frame + 1; g->want_draw = true; }
static void mark_set(gui *g) { g->set_mod = g->frame + 1; g->want_draw = true; }
/* Tabs shown in the strip: terminal tabs, then the Settings tab while it exists. */
static int strip_n(gui *g) { return g->ntabs + (g->set != NULL); }
static int strip_cur(gui *g) { return g->set_active ? g->ntabs : g->cur; }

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

static void pane_theme(gui *g, pane *p);
static const aer_palette *pane_pal(gui *g, pane *p, bool *changed);
static void watch_scheme(gui *g);
static void notify(gui *g, pane *p, const char *title, const char *body);

/* Light palette: configured light, or system with the desktop preferring light. */
static bool theme_light(const gui *g)
{
    int t = aer_cfg_e(&g->cfg, AER_SET_THEME);
    return t == 1 || (t == 2 && g->sys_scheme == AER_SCHEME_LIGHT);
}

static void apply_config(gui *g, bool initial)
{
    aer_palette_init(&g->pal, theme_light(g) ? AER_THEME_LIGHT : AER_THEME_DARK);
    g->theme_epoch++;
    if (aer_cfg_e(&g->cfg, AER_SET_THEME) == 2 && g->frame > 0) watch_scheme(g); /* switched at run time */
    for (int i = 0; i < MAX_PANES; i++)
        if (g->panes[i]) pane_theme(g, g->panes[i]);
    double opacity = aer_cfg_n(&g->cfg, AER_SET_OPACITY);
    if (g->win) aer_win_set_translucent(g->win, opacity < 1.0);
    aer_keymap_build(&g->keymap, &g->cfg, cfg_report, g);
    if (!initial) {
        g->font_reopen = true; /* family may have changed */
        open_font(g, g->font_scale);
        layout(g);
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

/* Grid size for a pane box. */
static void grid_size(gui *g, aer_rect box, int *cols, int *rows)
{
    const aer_metrics *m = aer_font_metrics(g->font);
    *cols = (box.w - 2 * g->pad) / m->cw;
    *rows = (box.h - 2 * g->pad) / m->ch;
    if (*cols < 2) *cols = 2;
    if (*rows < 1) *rows = 1;
    if (*cols > 1000) *cols = 1000;
    if (*rows > 500) *rows = 500;
}

/* Give a pane a new box; resizes its grid and PTY when the cell count changes. 0 or -1. */
static int pane_place(pane *p, aer_rect box)
{
    gui *g = p->g;
    const aer_metrics *m = aer_font_metrics(g->font);
    int cols, rows;
    grid_size(g, box, &cols, &rows);
    p->box = box;
    if (cols != p->cols || rows != p->rows) {
        uint64_t *rm = calloc((size_t)rows, sizeof *rm);
        aer_cell *tr = calloc((size_t)cols, sizeof *tr);
        if (!rm || !tr) { free(rm); free(tr); return -1; }
        if (p->s.term && aer_session_resize(&p->s, (uint16_t)cols, (uint16_t)rows, (uint16_t)(cols * m->cw),
                                            (uint16_t)(rows * m->ch)) < 0) { free(rm); free(tr); return -1; }
        free(p->row_mod);
        free(p->tmp_row);
        p->row_mod = rm;
        p->tmp_row = tr;
        p->cols = (uint16_t)cols;
        p->rows = (uint16_t)rows;
        p->has_sel = false;
        if (p->s.term) { /* reflow changes the history length: keep the view in range */
            long max = (long)aer_term_history_lines(p->s.term);
            if (p->view_off > max) p->view_off = max;
        }
    }
    mark_pane(p);
    return 0;
}

/* The sidebar docks on the right; the panes fill the rest. */
static aer_rect content_area(gui *g) { return (aer_rect){ 0, g->bar_h, g->dev_w - g->side_w, g->dev_h - g->bar_h }; }

/* Place the panes of the active tab. Hidden tabs keep their sizes until shown. */
static void place_tab(gui *g)
{
    if (!g->ntabs) return;
    aer_pane_rect rs[AER_LAYOUT_MAX_PANES];
    size_t n = aer_layout_rects(&cur_tab(g)->lay, content_area(g), g->gap, rs, AER_LAYOUT_MAX_PANES);
    for (size_t i = 0; i < n && i < AER_LAYOUT_MAX_PANES; i++) pane_place(g->panes[rs[i].pane], rs[i].r);
    mark_bg(g);
}

static void layout(gui *g)
{
    if (!g->font) return;
    g->menu.open = false; /* geometry changes: the next frame repaints everything anyway */
    const aer_win_state *st = &g->wst;
    g->dev_w = (int)lround(st->w * st->scale);
    g->dev_h = (int)lround(st->h * st->scale);
    g->ssd = g->wst.ssd;
    g->csd = !g->ssd && !st->fullscreen;
    /* With server decorations the tab strip appears only when there is more than one tab (the
     * Settings tab counts). Focus mode hides it, and the sidebar, entirely. */
    g->bar_h = !g->focus_mode && (g->csd || strip_n(g) > 1) ? scaled(g, TITLEBAR_LOGICAL) : 0;
    g->pad = scaled(g, (int)aer_cfg_i(&g->cfg, AER_SET_PADDING));
    g->gap = scaled(g, 1) > 0 ? scaled(g, 1) : 1;
    g->edge = (g->csd && !st->maximized && !st->tiled) ? EDGE_LOGICAL : 0;
    g->side_w = g->side_open && !g->focus_mode ? scaled(g, SIDEBAR_LOGICAL) : 0;
    if (g->side_w > g->dev_w / 2) g->side_w = g->dev_w / 2; /* never squeeze the panes away */
    place_tab(g);
    mark_title(g);
}

/* ---- visible rows, history view ---- */

static long history_lines(pane *p) { return (long)aer_term_history_lines(p->s.term); }

static const aer_cell *view_row(pane *p, int y)
{
    long hist = history_lines(p);
    long line = hist + y - p->view_off;
    if (line >= hist) return aer_term_row(p->s.term, (uint16_t)(line - hist));
    uint16_t len = 0;
    const aer_cell *h = line >= 0 ? aer_term_history_row(p->s.term, (size_t)line, &len) : NULL;
    memset(p->tmp_row, 0, (size_t)p->cols * sizeof *p->tmp_row);
    if (h) memcpy(p->tmp_row, h, (size_t)(len < p->cols ? len : p->cols) * sizeof *h);
    return p->tmp_row;
}

static void set_view(pane *p, long off)
{
    long max = history_lines(p);
    if (aer_term_modes(p->s.term) & AER_MODE_ALT_SCREEN) max = 0;
    if (off < 0) off = 0;
    if (off > max) off = max;
    if (off != p->view_off) { p->view_off = off; mark_pane(p); }
}

/* ---- selection ---- */

static bool sel_norm(pane *p, sel_pt *a, sel_pt *b)
{
    if (!p->has_sel) return false;
    *a = p->sel_a;
    *b = p->sel_b;
    if (b->line < a->line || (b->line == a->line && b->x < a->x)) { sel_pt t = *a; *a = *b; *b = t; }
    return !(a->line == b->line && a->x == b->x);
}

/* The current search match is shown while the selection still is that match (a click or a
 * resize replaces or clears it). */
static bool match_shown(const pane *p)
{
    const gui *g = p->g;
    return g->search_p == p && g->search_has && p->has_sel && p->sel_a.line == g->search_m.line0 &&
           p->sel_a.x == g->search_m.x0 && p->sel_b.line == g->search_m.line1 && p->sel_b.x == g->search_m.x1;
}

static int row_spans(pane *p, int y, aer_span *sp)
{
    sel_pt a, b;
    if (!sel_norm(p, &a, &b)) return 0;
    long line = history_lines(p) + y - p->view_off;
    if (line < a.line || line > b.line) return 0;
    int x0 = line == a.line ? a.x : 0, x1 = line == b.line ? b.x : p->cols;
    if (x1 <= x0) return 0;
    *sp = (aer_span){ x0, x1, match_shown(p) ? p->g->pal.match : p->g->pal.selection };
    return 1;
}

static const aer_cell *abs_row(pane *p, long line, uint16_t *len)
{
    long hist = history_lines(p);
    if (line >= hist) { *len = p->cols; return aer_term_row(p->s.term, (uint16_t)(line - hist)); }
    return line >= 0 ? aer_term_history_row(p->s.term, (size_t)line, len) : NULL;
}

/* Row flags (enum aer_line_flag) of an absolute line; 0 outside history and screen. */
static uint32_t abs_flags(pane *p, long line, uint8_t *status)
{
    long hist = history_lines(p);
    if (status) *status = 0;
    if (line < 0 || line >= hist + p->rows) return 0;
    return line >= hist ? aer_term_row_flags(p->s.term, (uint16_t)(line - hist), status)
                        : aer_term_history_flags(p->s.term, (size_t)line, status);
}

/* The line continues on the next one (soft wrap). */
static bool line_wrapped(pane *p, long line) { return abs_flags(p, line, NULL) & AER_LINE_WRAPPED; }

static void copy_selection(pane *p, enum aer_sel which)
{
    sel_pt a, b;
    if (!sel_norm(p, &a, &b)) return;
    /* Per cell: base + AER_MAX_MARKS marks, 4 UTF-8 bytes each. */
    size_t cap = (size_t)(b.line - a.line + 1) * ((size_t)p->cols * 4 * (1 + AER_MAX_MARKS) + 1) + 1, n = 0;
    if (cap > (64u << 20)) return;
    char *out = malloc(cap);
    if (!out) return;
    for (long line = a.line; line <= b.line; line++) {
        uint16_t len = 0;
        const aer_cell *r = abs_row(p, line, &len);
        int x0 = line == a.line ? a.x : 0, x1 = line == b.line ? b.x : p->cols;
        if (x1 > len) x1 = len;
        if (x1 > p->cols) x1 = p->cols; /* cap is sized for p->cols */
        if (x0 < 0) x0 = 0;
        size_t start = n, keep = n;
        for (int x = x0; r && x < x1; x++) {
            if (aer_cell_flags(&r[x]) & AER_CELL_WIDE_SPACER) continue;
            uint32_t cp = aer_cell_cp(&r[x]) ? aer_cell_cp(&r[x]) : ' ';
            n += aer_utf8_encode(cp, out + n);
            uint32_t mk[AER_MAX_MARKS];
            size_t nm = aer_term_marks(p->s.term, &r[x], mk, AER_MAX_MARKS);
            for (size_t i = 0; i < nm && i < AER_MAX_MARKS; i++) n += aer_utf8_encode(mk[i], out + n);
            if (cp != ' ' || nm) keep = n;
        }
        bool wrapped = line_wrapped(p, line);
        if (line != b.line && !wrapped) { n = keep; out[n++] = '\n'; }
        else if (line == b.line) n = keep > start || n == start || b.x >= p->cols ? keep : n; /* to the line end: no trailing blanks */
    }
    aer_win_set_selection(p->g->win, which, out, n);
    free(out);
}

static bool is_word(uint32_t cp) { return cp > ' ' && !strchr("\"'`()[]{}<>|;,", (int)(cp < 128 ? cp : 'a')); }

static void select_word(pane *p, int x, long line)
{
    uint16_t len = 0;
    const aer_cell *r = abs_row(p, line, &len);
    if (len > p->cols) len = (uint16_t)p->cols;
    if (!r || x >= len || !is_word(aer_cell_cp(&r[x]))) return;
    int a = x, b = x;
    while (a > 0 && is_word(aer_cell_cp(&r[a - 1]))) a--;
    while (b + 1 < len && is_word(aer_cell_cp(&r[b + 1]))) b++;
    p->sel_a = (sel_pt){ a, line };
    p->sel_b = (sel_pt){ b + 1, line };
    p->has_sel = true;
}

/* ---- title bar: tabs and window controls ---- */

enum { HIT_NONE = 0, HIT_MIN = 1, HIT_MAX = 2, HIT_CLOSE = 3, HIT_NEW = 4, HIT_MENU = 5, HIT_SETTINGS = 6, HIT_TAB = 100, HIT_TAB_CLOSE = 200,
       HIT_TILE = 290 /* + layout thumbnail 0..3 */, HIT_SIDE = 300 /* + sidebar item index */ };

typedef struct bar_geo {
    int icon_x, menu_x, menu_w, tab_x, tab_w, new_x, new_w, set_x, btn_w, nbtn;
} bar_geo;

static bar_geo bar_layout(gui *g)
{
    bar_geo b;
    b.btn_w = scaled(g, BTN_LOGICAL);
    b.nbtn = g->csd ? 3 : 0;
    b.new_w = scaled(g, NEWTAB_LOGICAL);
    b.icon_x = scaled(g, 10);
    b.menu_w = scaled(g, MENU_LOGICAL);
    b.set_x = scaled(g, ICON_SLOT_LOGICAL); /* settings sits left, next to the icon */
    b.tab_x = b.set_x + b.menu_w + scaled(g, 6);
    int avail = g->dev_w - b.tab_x - 2 * b.new_w - b.nbtn * b.btn_w - scaled(g, 48); /* keep a drag area */
    int n = strip_n(g) > 0 ? strip_n(g) : 1;
    b.tab_w = avail / n;
    if (b.tab_w > scaled(g, TAB_MAX_LOGICAL)) b.tab_w = scaled(g, TAB_MAX_LOGICAL);
    if (b.tab_w < scaled(g, TAB_MIN_LOGICAL)) b.tab_w = scaled(g, TAB_MIN_LOGICAL);
    b.new_x = b.tab_x + n * b.tab_w + scaled(g, 2);
    b.menu_x = b.new_x + b.new_w; /* the menu (sidebar) button follows "+" and opens on the right */
    return b;
}

/* Close-glyph square of tab i, in device px. */
static aer_rect tab_close_rect(gui *g, const bar_geo *b, int i)
{
    int s = scaled(g, 18);
    return (aer_rect){ b->tab_x + (i + 1) * b->tab_w - s - scaled(g, 9), (g->bar_h - s) / 2, s, s };
}

static int bar_hit(gui *g, double lx, double ly)
{
    double sc = g->wst.scale;
    int x = (int)(lx * sc), y = (int)(ly * sc);
    if (y >= g->bar_h || y < 0) return HIT_NONE;
    bar_geo b = bar_layout(g);
    if (b.nbtn && x >= g->dev_w - 3 * b.btn_w) return 3 - (g->dev_w - 1 - x) / b.btn_w; /* MIN, MAX, CLOSE */
    if (x >= b.tab_x && x < b.tab_x + strip_n(g) * b.tab_w) {
        int i = (x - b.tab_x) / b.tab_w;
        aer_rect c = tab_close_rect(g, &b, i);
        if (x >= c.x && x < c.x + c.w && y >= c.y && y < c.y + c.h) return HIT_TAB_CLOSE + i;
        return HIT_TAB + i;
    }
    if (x >= b.new_x && x < b.new_x + b.new_w) return HIT_NEW;
    if (x >= b.set_x && x < b.set_x + b.menu_w) return HIT_SETTINGS;
    if (x >= b.menu_x && x < b.menu_x + b.menu_w) return HIT_MENU;
    return HIT_NONE;
}

/* ---- drawing ---- */

/* Draw UTF-8 text; stops before max_w. Returns the pen advance. */
static int draw_text(gui *g, aer_canvas *cv, int x, int baseline, const char *s, uint32_t rgb, int max_w)
{
    const aer_metrics *m = aer_font_metrics(g->font);
    const unsigned char *p = (const unsigned char *)s;
    int pen = x;
    while (*p) {
        uint32_t cp = *p++;
        if (cp >= 0xc0) { /* decode UTF-8 (titles are sanitized UTF-8) */
            int n = cp >= 0xf0 ? 3 : cp >= 0xe0 ? 2 : 1;
            cp &= 0x3fu >> n;
            while (n-- && (*p & 0xc0) == 0x80) cp = cp << 6 | (*p++ & 0x3fu);
        }
        int adv = (aer_wcwidth(cp) == 2 ? 2 : 1) * m->cw;
        if (pen + adv > x + max_w) break;
        const aer_glyph *gl = aer_font_glyph(g->font, cp, 0);
        if (gl) aer_blend_mask(cv, pen + gl->left, baseline - gl->top, gl, rgb);
        pen += adv;
    }
    return pen - x;
}

/* Cells a UTF-8 string takes when drawn by draw_text (wide characters count 2). */
static int text_cells(const char *s, size_t len)
{
    const unsigned char *p = (const unsigned char *)s, *e = p + len;
    int n = 0;
    while (p < e) {
        uint32_t cp = *p++;
        if (cp >= 0xc0) {
            int k = cp >= 0xf0 ? 3 : cp >= 0xe0 ? 2 : 1;
            cp &= 0x3fu >> k;
            while (k-- && p < e && (*p & 0xc0) == 0x80) cp = cp << 6 | (*p++ & 0x3fu);
        }
        n += aer_wcwidth(cp) == 2 ? 2 : 1;
    }
    return n;
}

/* Text that does not fit ends with an ellipsis. */
static void draw_text_fit(gui *g, aer_canvas *cv, int x, int baseline, const char *s, uint32_t rgb, int max_w)
{
    const aer_metrics *m = aer_font_metrics(g->font);
    size_t cells = 0;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) cells += (*p & 0xc0) != 0x80;
    if ((int)cells * m->cw <= max_w) { draw_text(g, cv, x, baseline, s, rgb, max_w); return; }
    int w = draw_text(g, cv, x, baseline, s, rgb, max_w - m->cw);
    draw_text(g, cv, x + w, baseline, "\xe2\x80\xa6", rgb, m->cw);
}

static void draw_x(aer_canvas *cv, int cx, int cy, double hi, double lw, uint32_t c)
{
    aer_stroke_line(cv, cx - hi, cy - hi, cx + hi, cy + hi, lw, c);
    aer_stroke_line(cv, cx + hi, cy - hi, cx - hi, cy + hi, lw, c);
}

/* The app icon at n x n device px: area average of the 36 px premultiplied source, cached. */
static const unsigned char *icon_at(gui *g, int n)
{
    if (n <= 0 || n > 4 * AER_ICON_SIZE) return NULL;
    if (g->icon_px && g->icon_sz == n) return g->icon_px;
    unsigned char *px = malloc((size_t)n * (size_t)n * 4);
    if (!px) return NULL;
    const int S = AER_ICON_SIZE;
    for (int oy = 0; oy < n; oy++)
        for (int ox = 0; ox < n; ox++) {
            /* source span [ox*S/n, (ox+1)*S/n) in fixed point (1/n units) */
            unsigned acc[4] = { 0, 0, 0, 0 }, tot = 0;
            int x0 = ox * S, x1 = (ox + 1) * S, y0 = oy * S, y1 = (oy + 1) * S; /* scaled by n */
            for (int sy = y0 / n; sy * n < y1 && sy < S; sy++) {
                int wy = (sy + 1) * n < y1 ? (sy + 1) * n : y1;
                wy -= sy * n > y0 ? sy * n : y0;
                for (int sx = x0 / n; sx * n < x1 && sx < S; sx++) {
                    int wx = (sx + 1) * n < x1 ? (sx + 1) * n : x1;
                    wx -= sx * n > x0 ? sx * n : x0;
                    unsigned k = (unsigned)(wx * wy);
                    const unsigned char *q = aer_icon_bgra + ((size_t)sy * (size_t)S + (size_t)sx) * 4;
                    for (int c = 0; c < 4; c++) acc[c] += k * q[c];
                    tot += k;
                }
            }
            for (int c = 0; c < 4; c++) px[((size_t)oy * (size_t)n + (size_t)ox) * 4 + (size_t)c] = (unsigned char)(tot ? (acc[c] + tot / 2) / tot : 0);
        }
    free(g->icon_px);
    g->icon_px = px;
    g->icon_sz = n;
    return px;
}

static void draw_titlebar(gui *g, aer_canvas *cv)
{
    int h = g->bar_h, w = g->dev_w;
    const aer_metrics *m = aer_font_metrics(g->font);
    aer_fill(cv, 0, 0, w, h, g->pal.surface, 255);
    double lw = g->font_scale > 1.4 ? g->font_scale : 1.2;
    uint32_t fg = g->focused ? g->pal.text : g->pal.text_muted;
    bar_geo b = bar_layout(g);
    int base = (h - m->ch) / 2 + m->ascent;

    /* Tabs: rounded pills (after kitty's round powerline style), no dividers. The current tab is
     * the one filled pill in Swiss red; the others are quiet raised pills; "N  title" like kitty. */
    int cur = strip_cur(g), ns = strip_n(g);
    int ph = h - scaled(g, 12), py = (h - ph) / 2, pr = ph / 2, gapx = scaled(g, 3);
    for (int i = 0; i < ns; i++) {
        int x = b.tab_x + i * b.tab_w + gapx, pw = b.tab_w - 2 * gapx;
        bool active = i == cur, hov = g->hover == HIT_TAB + i || g->hover == HIT_TAB_CLOSE + i;
        uint32_t fill = active ? g->pal.accent : hov ? g->pal.selection : g->pal.surface_raised;
        uint32_t ink = active ? g->pal.accent_text : hov ? g->pal.text : g->pal.text_muted;
        aer_fill_rounded(cv, x, py, pw, ph, pr, fill, 255);
        aer_rect c = tab_close_rect(g, &b, i);
        int tx = x + scaled(g, 12), tw = (active || hov ? c.x : x + pw - scaled(g, 10)) - tx - scaled(g, 4);
        const char *title = "Settings";
        tab *t = i < g->ntabs ? &g->tabs[i] : NULL;
        if (t) {
            pane *p = g->panes[aer_layout_focused(&t->lay)];
            title = p->title[0] ? p->title : "aer";
            char nb[16];
            if (aer_layout_count(&t->lay) > 1) snprintf(nb, sizeof nb, "%d\xc2\xb7%zu", i + 1, aer_layout_count(&t->lay));
            else snprintf(nb, sizeof nb, "%d", i + 1);
            tx += draw_text(g, cv, tx, base, nb, active ? ink : g->pal.text_muted, tw) + m->cw;
            tw -= (int)strlen(nb) * m->cw;
        }
        draw_text_fit(g, cv, tx, base, title, ink, tw);
        if (t) { /* OSC 9;4 progress: a hairline along the bottom of the pill, no animation */
            unsigned pct;
            unsigned st = aer_term_progress(g->panes[aer_layout_focused(&t->lay)]->s.term, &pct, NULL);
            if (st != AER_PROGRESS_NONE) {
                int bh = scaled(g, 2) > 1 ? scaled(g, 2) : 1, bx = x + pr / 2, bw = pw - pr;
                /* On the red active pill everything is drawn in its ink (red would vanish); an
                 * error there is a solid full line. Elsewhere an error is drawn in danger red. */
                int fw = st == AER_PROGRESS_INDETERMINATE || (active && st == AER_PROGRESS_ERROR) ? bw : bw * (int)pct / 100;
                uint32_t col = active ? g->pal.accent_text : st == AER_PROGRESS_ERROR ? g->pal.danger :
                               st == AER_PROGRESS_NORMAL ? g->pal.accent : g->pal.text_muted;
                aer_fill(cv, bx, py + ph - bh - scaled(g, 2), bw, bh, active ? g->pal.accent_text : g->pal.border, active ? 70 : 255);
                if (fw > 0) aer_fill(cv, bx, py + ph - bh - scaled(g, 2), fw, bh, col, 255);
            }
        }
        if (active || hov) {
            if (g->hover == HIT_TAB_CLOSE + i)
                aer_fill_rounded(cv, c.x, c.y, c.w, c.h, c.w / 2, active ? g->pal.accent_text : g->pal.border, active ? 60 : 255);
            draw_x(cv, c.x + c.w / 2, c.y + c.h / 2, scaled(g, 4), lw, ink);
        }
    }
    /* App icon. */
    {
        int n = scaled(g, ICON_LOGICAL);
        const unsigned char *ic = icon_at(g, n);
        if (ic) {
            aer_glyph gl = { .left = 0, .top = 0, .w = n, .h = n, .pitch = n * 4, .alpha = ic, .color = true };
            aer_blend_mask(cv, b.icon_x, (h - n) / 2, &gl, 0);
        }
    }
    /* Menu button: three bars; raised while the sidebar is open or hovered. */
    {
        int cx = b.menu_x + b.menu_w / 2, cy = h / 2, r = scaled(g, 13), hi = scaled(g, 7), dy = scaled(g, 5);
        if (g->hover == HIT_MENU || g->side_open)
            aer_fill_rounded(cv, cx - r, cy - r, 2 * r, 2 * r, scaled(g, 6), g->pal.surface_raised, 255);
        for (int k = -1; k <= 1; k++) aer_stroke_line(cv, cx - hi, cy + k * dy + 0.5, cx + hi, cy + k * dy + 0.5, lw, fg);
    }
    /* New-tab button. */
    {
        int cx = b.new_x + b.new_w / 2, cy = h / 2, r = scaled(g, 13), hi = scaled(g, 5);
        if (g->hover == HIT_NEW) aer_fill_rounded(cv, cx - r, cy - r, 2 * r, 2 * r, scaled(g, 6), g->pal.surface_raised, 255);
        aer_stroke_line(cv, cx - hi, cy + 0.5, cx + hi, cy + 0.5, lw, fg);
        aer_stroke_line(cv, cx + 0.5, cy - hi, cx + 0.5, cy + hi, lw, fg);
    }
    /* Settings button: two sliders. */
    {
        int cx = b.set_x + b.menu_w / 2, cy = h / 2, r = scaled(g, 13), hi = scaled(g, 6), dy = scaled(g, 3);
        if (g->hover == HIT_SETTINGS || g->set_active)
            aer_fill_rounded(cv, cx - r, cy - r, 2 * r, 2 * r, scaled(g, 6), g->pal.surface_raised, 255);
        double y0 = cy - dy + 0.5, y1 = cy + dy + 0.5, k = scaled(g, 2);
        aer_stroke_line(cv, cx - hi, y0, cx + hi, y0, lw, fg);
        aer_stroke_line(cv, cx - hi, y1, cx + hi, y1, lw, fg);
        aer_fill_rounded(cv, cx + hi / 3 - (int)k, (int)y0 - (int)k - 1, 2 * (int)k + 1, 2 * (int)k + 2, (int)k, fg, 255);
        aer_fill_rounded(cv, cx - hi / 2 - (int)k, (int)y1 - (int)k - 1, 2 * (int)k + 1, 2 * (int)k + 2, (int)k, fg, 255);
    }
    /* Window controls. */
    int icon = scaled(g, 10);
    for (int i = 1; i <= b.nbtn; i++) {
        int bx = w - b.btn_w * (4 - i), cx = bx + b.btn_w / 2, cy = h / 2;
        if (g->hover == i) {
            int r = scaled(g, 14);
            aer_fill_rounded(cv, cx - r, cy - r, 2 * r, 2 * r, r, i == HIT_CLOSE ? g->pal.danger : g->pal.border, 255);
        }
        uint32_t ic = (g->hover == HIT_CLOSE && i == HIT_CLOSE) ? g->pal.accent_text : fg;
        double hi = icon / 2.0;
        if (i == HIT_MIN) aer_stroke_line(cv, cx - hi, cy + 0.5, cx + hi, cy + 0.5, lw, ic);
        else if (i == HIT_MAX) {
            aer_stroke_line(cv, cx - hi, cy - hi, cx + hi, cy - hi, lw, ic);
            aer_stroke_line(cv, cx + hi, cy - hi, cx + hi, cy + hi, lw, ic);
            aer_stroke_line(cv, cx + hi, cy + hi, cx - hi, cy + hi, lw, ic);
            aer_stroke_line(cv, cx - hi, cy + hi, cx - hi, cy - hi, lw, ic);
        } else {
            draw_x(cv, cx, cy, hi, lw, ic);
        }
    }
    aer_win_damage(g->win, 0, 0, w, h);
}

/* ---- menu sidebar ---- */
static void key_hint(gui *g, int key, char *out, size_t cap);

/* Docked on the right: a rounded card on the window frame, sections separated by hairlines. One
 * item table drives both drawing and hit-testing, so they cannot disagree. Rows below the window
 * are not shown. */
enum side_act { SA_HEADER, SA_DIVIDER, SA_TAB, SA_NEW_TAB, SA_SETTINGS, SA_FOCUS_MODE, SA_SPLIT_RIGHT, SA_SPLIT_DOWN,
                SA_SPLIT_AUTO, SA_ZOOM, SA_CLOSE_PANE, SA_TILES, SA_BALANCE };
typedef struct side_item { int act, arg, y, h; const char *label; int key; } side_item;
#define SIDE_MAX (MAX_TABS + 24)

static aer_rect side_card(gui *g)
{
    int m = scaled(g, 8);
    return (aer_rect){ g->dev_w - g->side_w + scaled(g, 2), g->bar_h + scaled(g, 2), g->side_w - scaled(g, 2) - m,
                       g->dev_h - g->bar_h - scaled(g, 2) - m };
}

/* Inner row rectangle (x, w) of the card. */
static void side_row_x(gui *g, int *x, int *w)
{
    aer_rect c = side_card(g);
    *x = c.x + scaled(g, 6);
    *w = c.w - scaled(g, 12);
}

static const char *const tile_names[4] = { "Columns", "Rows", "Grid", "Main and stack" };
static const int tile_keys[4] = { AER_SET_KEY_LAYOUT_COLUMNS, AER_SET_KEY_LAYOUT_ROWS, AER_SET_KEY_LAYOUT_GRID,
                                  AER_SET_KEY_LAYOUT_MAIN };

/* Layout thumbnails inside a SA_TILES item: four across, then a caption line. */
static aer_rect tile_rect(gui *g, const side_item *e, int k)
{
    int rx, rw, gap = scaled(g, 8);
    side_row_x(g, &rx, &rw);
    rx += scaled(g, 6);
    rw -= scaled(g, 12);
    int tw = (rw - 3 * gap) / 4;
    return (aer_rect){ rx + k * (tw + gap), e->y + scaled(g, 2), tw, tw * 3 / 4 };
}

static int side_items(gui *g, side_item *it)
{
    const aer_metrics *m = aer_font_metrics(g->font);
    int row = m->ch + scaled(g, 12), head = m->ch + scaled(g, 14), div = scaled(g, 13);
    int y = side_card(g).y + scaled(g, 6), n = 0, rx, rw;
    side_row_x(g, &rx, &rw);
    int tw = (rw - scaled(g, 12) - 3 * scaled(g, 8)) / 4, tiles = tw * 3 / 4 + scaled(g, 12) + m->ch;
#define SIDE_HEAD(t) (it[n++] = (side_item){ SA_HEADER, 0, y, head, (t), -1 }, y += head)
#define SIDE_DIV() (it[n++] = (side_item){ SA_DIVIDER, 0, y, div, NULL, -1 }, y += div)
#define SIDE_ITEM(a, arg, t, k) (it[n++] = (side_item){ (a), (arg), y, row, (t), (k) }, y += row)
    SIDE_HEAD("Tabs");
    for (int i = 0; i < g->ntabs; i++) SIDE_ITEM(SA_TAB, i, NULL, -1);
    SIDE_ITEM(SA_NEW_TAB, 0, "New tab", AER_SET_KEY_NEW_TAB);
    SIDE_ITEM(SA_SETTINGS, 0, "Settings", AER_SET_KEY_SETTINGS);
    SIDE_DIV();
    SIDE_HEAD("Panes");
    SIDE_ITEM(SA_SPLIT_RIGHT, 0, "Split right", AER_SET_KEY_SPLIT_RIGHT);
    SIDE_ITEM(SA_SPLIT_DOWN, 0, "Split down", AER_SET_KEY_SPLIT_DOWN);
    SIDE_ITEM(SA_SPLIT_AUTO, 0, "Split (auto)", AER_SET_KEY_SPLIT_AUTO);
    SIDE_ITEM(SA_ZOOM, 0, cur_tab(g)->lay.zoomed >= 0 ? "Unzoom" : "Zoom", AER_SET_KEY_ZOOM);
    SIDE_ITEM(SA_FOCUS_MODE, 0, "Focus mode", AER_SET_KEY_FOCUS_MODE);
    SIDE_ITEM(SA_CLOSE_PANE, 0, "Close pane", AER_SET_KEY_CLOSE);
    SIDE_DIV();
    SIDE_HEAD("Layouts");
    it[n++] = (side_item){ SA_TILES, 0, y, tiles, NULL, AER_SET_KEY_NEXT_LAYOUT };
    y += tiles;
    SIDE_ITEM(SA_BALANCE, 0, "Balance", AER_SET_KEY_BALANCE);
#undef SIDE_HEAD
#undef SIDE_DIV
#undef SIDE_ITEM
    return n;
}

static int side_hit(gui *g, double lx, double ly)
{
    int x = (int)(lx * g->wst.scale), y = (int)(ly * g->wst.scale);
    aer_rect c = side_card(g);
    if (!g->side_w || x < c.x || x >= c.x + c.w) return HIT_NONE;
    side_item it[SIDE_MAX];
    int n = side_items(g, it);
    for (int i = 0; i < n; i++) {
        const side_item *e = &it[i];
        if (e->act == SA_HEADER || e->act == SA_DIVIDER || y < e->y || y >= e->y + e->h || e->y + e->h > c.y + c.h) continue;
        if (e->act == SA_TILES) {
            for (int k = 0; k < 4; k++) {
                aer_rect r = tile_rect(g, e, k);
                if (x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h) return HIT_TILE + k;
            }
            return HIT_NONE;
        }
        return HIT_SIDE + i;
    }
    return HIT_NONE;
}

/* Zones of layout k inside r (a miniature of what the preset does with three or four panes). */
static void draw_tile(gui *g, aer_canvas *cv, aer_rect r, int k, bool hov)
{
    int p = scaled(g, 4), gp = scaled(g, 3), rz = scaled(g, 2);
    uint32_t zone = hov ? g->pal.accent : g->pal.text_muted;
    uint8_t za = hov ? 255 : 110;
    aer_fill_rounded(cv, r.x, r.y, r.w, r.h, scaled(g, 5), hov ? g->pal.accent : g->pal.border, 255);
    aer_fill_rounded(cv, r.x + 1, r.y + 1, r.w - 2, r.h - 2, scaled(g, 5) - 1, g->pal.surface, 255);
    int x = r.x + p, y = r.y + p, w = r.w - 2 * p, h = r.h - 2 * p;
    switch (k) {
    case AER_ARRANGE_COLUMNS:
        for (int i = 0; i < 3; i++)
            aer_fill_rounded(cv, x + i * (w + gp) / 3, y, (w - 2 * gp) / 3, h, rz, zone, za);
        break;
    case AER_ARRANGE_ROWS:
        for (int i = 0; i < 3; i++)
            aer_fill_rounded(cv, x, y + i * (h + gp) / 3, w, (h - 2 * gp) / 3, rz, zone, za);
        break;
    case AER_ARRANGE_GRID:
        for (int i = 0; i < 4; i++)
            aer_fill_rounded(cv, x + (i % 2) * (w + gp) / 2, y + (i / 2) * (h + gp) / 2, (w - gp) / 2, (h - gp) / 2, rz, zone, za);
        break;
    default: { /* main (60 %) and a stack of two */
        int mw = (w - gp) * 3 / 5;
        aer_fill_rounded(cv, x, y, mw, h, rz, zone, za);
        aer_fill_rounded(cv, x + mw + gp, y, w - mw - gp, (h - gp) / 2, rz, zone, za);
        aer_fill_rounded(cv, x + mw + gp, y + (h + gp) / 2, w - mw - gp, (h - gp) / 2, rz, zone, za);
        break;
    }
    }
}

static void draw_sidebar(gui *g, aer_canvas *cv)
{
    const aer_metrics *m = aer_font_metrics(g->font);
    int x0 = g->dev_w - g->side_w, top = g->bar_h, h = g->dev_h - top, pad = scaled(g, 12), rx, rw;
    aer_rect c = side_card(g);
    side_row_x(g, &rx, &rw);
    aer_fill(cv, x0, top, g->side_w, h, g->pal.surface, 255);
    side_item it[SIDE_MAX];
    int n = side_items(g, it);
    int ch = n ? it[n - 1].y + it[n - 1].h + scaled(g, 8) - c.y : c.h; /* the card ends after its content */
    if (ch < c.h) c.h = ch;
    aer_fill_rounded(cv, c.x, c.y, c.w, c.h, scaled(g, 12), g->pal.border, 255); /* hairline edge */
    aer_fill_rounded(cv, c.x + 1, c.y + 1, c.w - 2, c.h - 2, scaled(g, 12) - 1, g->pal.surface_raised, 255);
    char hint[32];
    for (int i = 0; i < n; i++) {
        const side_item *e = &it[i];
        if (e->y + e->h > c.y + c.h) break;
        int base = e->y + (e->h - m->ch) / 2 + m->ascent;
        if (e->act == SA_HEADER) {
            draw_text(g, cv, rx + pad - scaled(g, 4), base + scaled(g, 2), e->label, g->pal.text_muted, rw);
            continue;
        }
        if (e->act == SA_DIVIDER) {
            aer_fill(cv, rx + scaled(g, 4), e->y + e->h / 2, rw - scaled(g, 8), scaled(g, 1) > 1 ? scaled(g, 1) : 1, g->pal.border, 255);
            continue;
        }
        if (e->act == SA_TILES) {
            int hk = g->hover >= HIT_TILE && g->hover < HIT_TILE + 4 ? g->hover - HIT_TILE : -1;
            aer_rect t0 = tile_rect(g, e, 0);
            for (int k = 0; k < 4; k++) draw_tile(g, cv, tile_rect(g, e, k), k, k == hk);
            int cb = t0.y + t0.h + scaled(g, 6) + m->ascent, cx = rx + pad - scaled(g, 4);
            key_hint(g, hk >= 0 ? tile_keys[hk] : e->key, hint, sizeof hint);
            const char *cap = hk >= 0 ? tile_names[hk] : "Next layout";
            int hw = (int)strlen(hint) * m->cw;
            if (hint[0] && (int)strlen(cap) * m->cw + m->cw + hw <= rw - 2 * pad + scaled(g, 8))
                draw_text(g, cv, rx + rw - pad - hw, cb, hint, g->pal.text_muted, hw);
            draw_text_fit(g, cv, cx, cb, cap, hk >= 0 ? g->pal.text : g->pal.text_muted, rw - 2 * pad);
            continue;
        }
        bool hov = g->hover == HIT_SIDE + i, cur = e->act == SA_TAB && e->arg == g->cur && !g->set_active;
        if (hov || cur)
            aer_fill_rounded(cv, rx, e->y + scaled(g, 1), rw, e->h - scaled(g, 2), scaled(g, 8), g->pal.selection, 255);
        if (cur) aer_fill_rounded(cv, rx + scaled(g, 4), e->y + scaled(g, 8), scaled(g, 3), e->h - scaled(g, 16), scaled(g, 2), g->pal.accent, 255);
        int tx = rx + pad, tw = rw - 2 * pad;
        uint32_t col = cur || hov ? g->pal.text : g->pal.text_muted;
        if (e->act == SA_TAB) { /* "1  title", pane count on the right */
            tab *t = &g->tabs[e->arg];
            pane *fp = g->panes[aer_layout_focused(&t->lay)];
            if (aer_layout_count(&t->lay) > 1) {
                char nb[8];
                snprintf(nb, sizeof nb, "%zu", aer_layout_count(&t->lay));
                tw -= draw_text(g, cv, rx + rw - pad - (int)strlen(nb) * m->cw, base, nb, g->pal.text_muted, tw) + m->cw;
            }
            char ib[12];
            snprintf(ib, sizeof ib, "%d", e->arg + 1);
            int iw = draw_text(g, cv, tx, base, ib, cur ? g->pal.accent : g->pal.text_muted, tw) + m->cw;
            draw_text_fit(g, cv, tx + iw, base, fp->title[0] ? fp->title : "aer", col, tw - iw);
            continue;
        }
        key_hint(g, e->key, hint, sizeof hint);
        int hw = (int)strlen(hint) * m->cw, lw = (int)strlen(e->label) * m->cw;
        if (hint[0] && lw + m->cw + hw <= tw) draw_text(g, cv, rx + rw - pad - hw, base, hint, g->pal.text_muted, hw);
        draw_text_fit(g, cv, tx, base, e->label, col, tw);
    }
    aer_win_damage(g->win, x0, top, g->side_w, h);
}

/* Search bar: a raised panel over the top-right of the searched pane's grid. */
static void search_bar_rect(pane *p, int *x, int *y, int *w, int *h)
{
    gui *g = p->g;
    const aer_metrics *m = aer_font_metrics(g->font);
    int grid_w = p->cols * m->cw, inset = scaled(g, 8);
    *w = 36 * m->cw;
    if (*w > grid_w - 2 * inset) *w = grid_w - 2 * inset;
    if (*w < 8 * m->cw) *w = grid_w;
    *h = m->ch + 2 * scaled(g, 6);
    *x = p->box.x + g->pad + grid_w - *w - inset;
    if (*x < p->box.x) *x = p->box.x;
    *y = p->box.y + g->pad + inset / 2;
}

static void draw_search_bar(pane *p, aer_canvas *cv)
{
    gui *g = p->g;
    const aer_metrics *m = aer_font_metrics(g->font);
    int x, y, w, h;
    search_bar_rect(p, &x, &y, &w, &h);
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
    const char *q = g->search_q; /* show the end of a long query */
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
static void draw_menu(gui *g, aer_canvas *cv);
static void menu_close(gui *g);
static bool menu_key(gui *g, uint32_t ks, const char *text, size_t len);
static void palette_open(gui *g);
static void menu_open_pane(gui *g, int x, int y);
static void settings_show(gui *g);
static void settings_close(gui *g);
static sui_env settings_env(gui *g);
static void about_lines(gui *g, sui_env *e);
static void settings_do(gui *g, int cmd);
static void settings_key(gui *g, uint32_t ks, const char *text, size_t len, unsigned mods);
enum { SYNC_MAX_MS = 150 }; /* an application cannot freeze the display longer than this */

static void on_sync_timer(void *ctx, int fd, uint32_t ev);
static void qs_draw(gui *g, pane *p, aer_canvas *cv, int ox, int oy, uint64_t last);
static void on_keys_timer(void *ctx, int fd, uint32_t ev);
static void keys_arm(gui *g, long ms);

/* Mode 2026: while a visible pane has it set, frames are not presented, bounded in time. */
static bool sync_hold(gui *g)
{
    bool on = false;
    for (int i = 0; i < MAX_PANES && !on; i++)
        if (g->panes[i] && pane_visible(g, g->panes[i]) && (aer_term_modes(g->panes[i]->s.term) & AER_MODE_SYNC_OUTPUT)) on = true;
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
    if (!g->configured || !g->font || !g->ntabs || aer_win_frame_pending(g->win)) return;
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

/* Input-method composition over the cursor cell: underlined with a caret, kept within the row
 * (shifted left when it would run past the right edge). */
static void draw_preedit(gui *g, pane *p, aer_canvas *cv, const aer_palette *pal, int ox, int oy, int cx, int cy, uint8_t alpha)
{
    const aer_metrics *m = aer_font_metrics(g->font);
    int cells = text_cells(g->ime, g->ime_len);
    if (cells > p->cols) cells = p->cols;
    if (cx + cells > p->cols) cx = p->cols - cells;
    if (cx < 0) cx = 0;
    int x = ox + cx * m->cw, y = oy + cy * m->ch, w = cells * m->cw;
    aer_fill(cv, x, y, w, m->ch, pal->bg, alpha);
    draw_text(g, cv, x, y + m->ascent, g->ime, pal->fg, w);
    aer_fill(cv, x, y + m->underline_y, w, m->line, pal->fg, 255);
    if (g->ime_cur >= 0) {
        int cxp = x + text_cells(g->ime, (size_t)g->ime_cur) * m->cw;
        if (cxp > ox + p->cols * m->cw - m->line) cxp = ox + p->cols * m->cw - m->line;
        aer_fill(cv, cxp, y, m->line, m->ch, pal->fg, 255);
    }
}

static void render_pane(gui *g, pane *p, aer_canvas *cv, uint64_t last, uint8_t alpha, bool multi)
{
    const aer_metrics *m = aer_font_metrics(g->font);
    int ox = p->box.x + g->pad, oy = p->box.y + g->pad;
    int grid_w = p->cols * m->cw, grid_h = p->rows * m->ch;
    bool is_focus = p == focused(g), pal_changed;
    const aer_palette *pal = pane_pal(g, p, &pal_changed);
    if (last == 0 || g->bg_mod > last || pal_changed) {
        aer_rect b = p->box; /* padding and remainder around the grid */
        aer_fill(cv, b.x, b.y, b.w, oy - b.y, pal->bg, alpha);
        aer_fill(cv, b.x, oy + grid_h, b.w, b.y + b.h - oy - grid_h, pal->bg, alpha);
        aer_fill(cv, b.x, oy, ox - b.x, grid_h, pal->bg, alpha);
        aer_fill(cv, ox + grid_w, oy, b.x + b.w - ox - grid_w, grid_h, pal->bg, alpha);
        if (multi && is_focus) /* focused pane of a split: Swiss-red rule on its top edge */
            aer_fill(cv, b.x, b.y, b.w, scaled(g, 2), g->pal.accent, 255);
        aer_win_damage(g->win, b.x, b.y, b.w, b.h);
        last = 0; /* the grid area is redrawn with it */
    }

    aer_cursor cur = aer_term_get_cursor(p->s.term);
    bool blink = cur.blink || aer_cfg_b(&g->cfg, AER_SET_CURSOR_BLINK);
    bool focus = g->focused && is_focus;
    if (!(aer_term_modes(p->s.term) & AER_MODE_CURSOR_VISIBLE)) cur.visible = false;
    if (blink && focus && !g->blink_on) cur.visible = false;
    if (p->view_off > 0) cur.visible = false;
    int cfg_style = aer_cfg_e(&g->cfg, AER_SET_CURSOR_STYLE);
    if (cur.style == AER_CURSOR_BLOCK && !cur.blink && cfg_style != AER_CURSOR_BLOCK) cur.style = (uint8_t)cfg_style;

    aer_render_ctx rc = { cv, m, pal, ox, oy, alpha, aer_font_glyph, g->font, term_marks, p->s.term };
    bool searching = g->search_p == p;
    if (searching) { /* rows under the bar are redrawn with it every frame */
        int bx, by, bw, bh;
        search_bar_rect(p, &bx, &by, &bw, &bh);
        for (int y = 0; y < p->rows && oy + y * m->ch < by + bh; y++) p->row_mod[y] = g->frame + 1;
    }
    for (int y = 0; y < p->rows; y++) {
        if (last != 0 && p->row_mod[y] <= last) continue;
        aer_span sp;
        int ns = row_spans(p, y, &sp);
        aer_render_row(&rc, y, view_row(p, y), p->cols, &sp, ns, y == cur.y ? cur.x : -1, cur, focus);
        aer_win_damage(g->win, ox, oy + y * m->ch, grid_w, m->ch);
    }
    if (focus && g->ime_len && p->view_off == 0 && cur.y < p->rows && (last == 0 || p->row_mod[cur.y] > last))
        draw_preedit(g, p, cv, pal, ox, oy, cur.x, cur.y, alpha); /* that row was just redrawn */
    if (g->qs_p == p) qs_draw(g, p, cv, ox, oy, last);
    if (g->copy_p == p) { /* copy-mode cursor (hollow) and a mode label at the top right */
        long top = history_lines(p) - p->view_off;
        int y = (int)(g->copy_c.line - top), t = m->line;
        if (y >= 0 && y < p->rows && (last == 0 || p->row_mod[y] > last)) {
            int x = ox + g->copy_c.x * m->cw, yy = oy + y * m->ch;
            aer_fill(cv, x, yy, m->cw, t, g->pal.accent, 255);
            aer_fill(cv, x, yy + m->ch - t, m->cw, t, g->pal.accent, 255);
            aer_fill(cv, x, yy, t, m->ch, g->pal.accent, 255);
            aer_fill(cv, x + m->cw - t, yy, t, m->ch, g->pal.accent, 255);
        }
        if (last == 0 || p->row_mod[0] > last) {
            const char *lb = g->copy_vis == 2 ? "VISUAL LINE" : g->copy_vis ? "VISUAL" : "COPY";
            int lw = (int)strlen(lb) * m->cw, px = m->cw / 2;
            aer_fill(cv, ox + grid_w - lw - 2 * px, oy, lw + 2 * px, m->ch, g->pal.accent, 255);
            draw_text(g, cv, ox + grid_w - lw - px, oy + m->ascent, lb, g->pal.accent_text, lw);
        }
    }
    if (match_shown(p)) { /* accent underline marks the current match */
        long top = history_lines(p) - p->view_off;
        int t = scaled(g, 2) > 1 ? scaled(g, 2) : 1;
        for (long l = g->search_m.line0; l <= g->search_m.line1; l++) {
            int y = (int)(l - top);
            if (y < 0 || y >= p->rows || (last != 0 && p->row_mod[y] <= last)) continue;
            int x0 = l == g->search_m.line0 ? g->search_m.x0 : 0, x1 = l == g->search_m.line1 ? g->search_m.x1 : p->cols;
            aer_fill(cv, ox + x0 * m->cw, oy + (y + 1) * m->ch - t, (x1 - x0) * m->cw, t, g->pal.accent, 255);
        }
    }
    if (searching) draw_search_bar(p, cv);
}

static void render_frame(gui *g)
{
    g->want_draw = false;
    uint64_t last;
    aer_canvas *cv = aer_win_begin(g->win, &last);
    if (!cv) { g->want_draw = true; return; }
    if (cv->w != g->dev_w || cv->h != g->dev_h) last = 0;
    uint8_t alpha = (uint8_t)lround(aer_cfg_n(&g->cfg, AER_SET_OPACITY) * 255.0);

    aer_pane_rect rs[AER_LAYOUT_MAX_PANES];
    size_t n = aer_layout_rects(&cur_tab(g)->lay, content_area(g), g->gap, rs, AER_LAYOUT_MAX_PANES);
    if (last == 0 || g->bg_mod > last) { /* gaps between panes */
        aer_rect a = content_area(g);
        aer_fill(cv, a.x, a.y, a.w, a.h, g->pal.border, 255);
        aer_win_damage(g->win, a.x, a.y, a.w, a.h);
    }
    if (g->bar_h && (last == 0 || g->title_mod > last)) draw_titlebar(g, cv);
    if (g->side_w && (last == 0 || g->title_mod > last)) draw_sidebar(g, cv); /* same damage as the bar */
    if (g->set_active) { /* the Settings page replaces the terminal tab's panes; redrawn whole when changed */
        if (last == 0 || g->set_mod > last || g->bg_mod > last) {
            aer_rect a = content_area(g);
            sui_env e = settings_env(g);
            if (sui_current_page(g->set) == SUI_ABOUT) about_lines(g, &e); /* read only when drawn */
            sui_draw(g->set, &e, cv, a);
            aer_win_damage(g->win, a.x, a.y, a.w, a.h);
        }
    } else {
        for (size_t i = 0; i < n; i++) render_pane(g, g->panes[rs[i].pane], cv, last, alpha, n > 1);
    }
    if (g->menu.open) draw_menu(g, cv); /* small; redrawn whole on every frame while open */
    pane *fp = focused(g);
    if (fp && !g->set_active) { /* input-method popups go next to the cursor */
        const aer_metrics *m = aer_font_metrics(g->font);
        aer_cursor c = aer_term_get_cursor(fp->s.term);
        double sc = g->wst.scale > 0 ? g->wst.scale : 1;
        int cx = fp->box.x + g->pad + c.x * m->cw, cy = fp->box.y + g->pad + c.y * m->ch;
        aer_win_set_ime_rect(g->win, (int)(cx / sc), (int)(cy / sc), (int)ceil(m->cw / sc), (int)ceil(m->ch / sc));
    }

    /* Debug aid for visual verification: AER_SCREENSHOT=path.ppm dumps every committed frame
     * exactly as rendered (device pixels). Off unless the variable is set. */
    const char *shot = getenv("AER_SCREENSHOT");
    if (shot) {
        FILE *f = fopen(shot, "wb");
        if (f) {
            fprintf(f, "P6\n%d %d\n255\n", cv->w, cv->h);
            for (int i = 0; i < cv->w * cv->h; i++) {
                uint32_t px = cv->px[i];
                unsigned char rgb[3] = { (unsigned char)(px >> 16), (unsigned char)(px >> 8), (unsigned char)px };
                fwrite(rgb, 1, 3, f);
            }
            fclose(f);
        }
    }
    aer_win_commit(g->win, ++g->frame);
    if (g->frame == 1) trace("first frame committed");
    if (g->frame == 1 && aer_cfg_e(&g->cfg, AER_SET_THEME) == 2) watch_scheme(g); /* off the startup path */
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

/* The window title follows the focused pane. */
static void update_title(gui *g)
{
    pane *p = focused(g);
    const char *t = p && p->title[0] ? p->title : "aer";
    if (strcmp(t, g->title)) {
        snprintf(g->title, sizeof g->title, "%s", t);
        if (g->win) aer_win_set_title(g->win, g->title);
    }
    mark_title(g);
}

static void after_output(pane *p)
{
    gui *g = p->g;
    aer_term *t = p->s.term;
    bool any = false, vis = pane_visible(g, p);
    for (uint16_t y = 0; y < p->rows; y++)
        if (aer_term_row_dirty(t, y)) { any = true; if (p->view_off == 0 && vis) mark_row(p, y); }
    aer_term_clear_damage(t);
    if (any && p->view_off > 0 && vis) mark_pane(p);
    aer_cursor c = aer_term_get_cursor(t);
    if (c.x != p->last_cur.x || c.y != p->last_cur.y || c.visible != p->last_cur.visible ||
        c.style != p->last_cur.style) {
        mark_row(p, p->last_cur.y);
        mark_row(p, c.y);
        p->last_cur = c;
    }
    bool changed;
    const char *title = aer_term_title(t, &changed);
    if (changed) {
        snprintf(p->title, sizeof p->title, "%s", title);
        size_t tl = strlen(p->title); /* truncation must not split a UTF-8 sequence */
        if (tl == sizeof p->title - 1) {
            size_t k = tl;
            while (k > 0 && ((unsigned char)p->title[k - 1] & 0xc0) == 0x80) k--;
            if (k > 0 && (unsigned char)p->title[k - 1] >= 0xc0) {
                unsigned char lead = (unsigned char)p->title[k - 1];
                size_t need = lead >= 0xf0 ? 4 : lead >= 0xe0 ? 3 : 2;
                if (tl - (k - 1) < need) p->title[k - 1] = 0;
            }
        }
        update_title(g);
    }
    unsigned pct;
    aer_term_progress(t, &pct, &changed);
    if (changed) mark_title(g); /* the tab shows the focused pane's progress */
    char nt[AER_DBUS_MAX_SUMMARY + 1], nb[AER_DBUS_MAX_BODY + 1];
    if (aer_term_take_notification(t, nt, sizeof nt, nb, sizeof nb)) notify(g, p, nt, nb);
    if (aer_term_take_bell(t) && !g->focused && !g->attention) { /* once per unfocused period */
        g->attention = true;
        aer_win_request_attention(g->win);
    }
    size_t clen;
    uint8_t *clip = aer_term_take_clipboard(t, &clen);
    if (clip && aer_cfg_e(&g->cfg, AER_SET_CLIPBOARD_WRITE) == 0) aer_win_set_selection(g->win, AER_SEL_CLIPBOARD, (const char *)clip, clen);
    free(clip);
}

static void arm_blink(gui *g)
{
    pane *p = focused(g);
    if (!p) return;
    aer_cursor c = aer_term_get_cursor(p->s.term);
    bool want = g->focused && (c.blink || aer_cfg_b(&g->cfg, AER_SET_CURSOR_BLINK)) &&
                now_ms() - g->last_activity < BLINK_IDLE_STOP_MS;
    if (want == g->blink_armed) return;
    g->blink_armed = want;
    struct itimerspec its = { 0 };
    if (want) its.it_value.tv_nsec = its.it_interval.tv_nsec = BLINK_MS * 1000000L;
    timerfd_settime(g->blink_fd, 0, &its, NULL);
    if (!want && !g->blink_on) { g->blink_on = true; mark_row(p, c.y); }
}

static void activity(gui *g)
{
    g->last_activity = now_ms();
    pane *p = focused(g);
    if (p && !g->blink_on) { g->blink_on = true; mark_row(p, p->last_cur.y); }
    arm_blink(g);
}

/* ---- session bus: notifications and the system dark/light preference ---- */

static void on_dbus(void *ctx, int fd, uint32_t ev);

/* Keeps the loop registration in step with the bus connection (it can open or close inside
 * any aer_dbus call). */
static void dbus_sync(gui *g)
{
    int fd = g->dbus ? aer_dbus_fd(g->dbus) : -1;
    if (fd != g->dbus_fd && g->dbus_fd >= 0) aer_loop_del(&g->loop, g->dbus_fd);
    if (fd >= 0) {
        uint32_t ev = aer_dbus_events(g->dbus);
        if (fd != g->dbus_fd || aer_loop_mod(&g->loop, fd, ev) < 0) {
            if (aer_loop_add(&g->loop, fd, ev, on_dbus, g) < 0) fd = -1; /* fd table full: bus unused */
        }
    }
    g->dbus_fd = fd;
}

static void on_scheme(void *ud, int scheme)
{
    gui *g = ud;
    if (scheme == g->sys_scheme) return;
    g->sys_scheme = scheme;
    if (aer_cfg_e(&g->cfg, AER_SET_THEME) != 2) return;
    aer_palette_init(&g->pal, theme_light(g) ? AER_THEME_LIGHT : AER_THEME_DARK);
    g->theme_epoch++;
    for (int i = 0; i < MAX_PANES; i++)
        if (g->panes[i]) pane_theme(g, g->panes[i]);
    mark_bg(g);
    mark_set(g);
    mark_title(g);
}

static void on_dbus(void *ctx, int fd, uint32_t ev)
{
    gui *g = ctx;
    (void)fd;
    aer_dbus_dispatch(g->dbus, ev);
    dbus_sync(g);
}

static bool dbus_ready(gui *g)
{
    if (!g->dbus && !(g->dbus = aer_dbus_new(on_scheme, g))) return false;
    return true;
}

static void watch_scheme(gui *g)
{
    if (g->scheme_watched || !dbus_ready(g)) return;
    if (aer_dbus_watch_scheme(g->dbus) == 0) g->scheme_watched = true;
    dbus_sync(g);
}

/* Desktop notification from a program (OSC 9/99/777), subject to the notifications setting. */
static void notify(gui *g, pane *p, const char *title, const char *body)
{
    int policy = aer_cfg_e(&g->cfg, AER_SET_NOTIFICATIONS);
    if (policy == 2) return;
    if (policy == 0 && g->focused && p == focused(g)) return; /* the user is looking at it */
    /* Per pane: a burst of NOTE_BURST, then one per NOTE_EVERY_MS; the rest is dropped, so output
     * (a remote host, a crafted file) cannot flood the desktop. */
    const double NOTE_BURST = 3, NOTE_EVERY_MS = 5000;
    double t = now_ms();
    p->note_tok = p->note_t == 0 ? NOTE_BURST : p->note_tok + (t - p->note_t) / NOTE_EVERY_MS;
    if (p->note_tok > NOTE_BURST) p->note_tok = NOTE_BURST;
    p->note_t = t;
    if (p->note_tok < 1) return;
    p->note_tok -= 1;
    if (!dbus_ready(g)) return;
    aer_dbus_notify(g->dbus, title[0] ? title : p->title[0] ? p->title : "aer", body);
    dbus_sync(g);
}


static void on_pty(void *ctx, int fd, uint32_t ev)
{
    pane *p = ctx;
    gui *g = p->g;
    (void)fd;
    if (ev & EPOLLOUT) aer_session_flush(&p->s);
    if (ev & (EPOLLIN | EPOLLHUP | EPOLLERR)) {
        bool more;
        double t = trace_on > 0 ? now_ms() : 0;
        size_t got = aer_session_pump(&p->s, &more);
        if (got) { after_output(p); if (p == focused(g)) activity(g); }
        if (trace_on > 0) {
            stats.pump_ms += now_ms() - t;
            stats.bytes += got;
            if (got && stats.lat_t0 == 0) stats.lat_t0 = t;
        }
    }
    if (p->s.eof) aer_loop_del(&g->loop, p->s.pty.master);
    else aer_loop_mod(&g->loop, p->s.pty.master, EPOLLIN | (aer_session_want_write(&p->s) ? EPOLLOUT : 0u));
}

static void send_bytes(pane *p, const char *b, size_t n)
{
    if (!n || p->s.eof) return;
    if (aer_session_send(&p->s, b, n) < 0) fprintf(stderr, "aer: input dropped (child not reading)\n");
    if (aer_session_want_write(&p->s)) aer_loop_mod(&p->g->loop, p->s.pty.master, EPOLLIN | EPOLLOUT);
}

/* Working directory for a pane opened from p: the directory its shell reported with OSC 7 (when
 * on this host and it exists), else that of the program in the foreground of p (or its shell). */
static bool pane_cwd(pane *p, char *out, size_t cap)
{
    if (!p || p->s.pty.master < 0) return false;
    const char *host, *dir = aer_term_cwd(p->s.term, &host); /* OSC 7, if the shell reports it */
    char me[256] = "";
    gethostname(me, sizeof me - 1);
    struct stat st;
    if (dir[0] && (!host[0] || !strcmp(host, "localhost") || !strcmp(host, me)) && strlen(dir) < cap &&
        stat(dir, &st) == 0 && S_ISDIR(st.st_mode)) {
        memcpy(out, dir, strlen(dir) + 1);
        return true;
    }
    pid_t pid = tcgetpgrp(p->s.pty.master);
    if (pid <= 0) pid = p->s.pty.pid;
    if (pid <= 0) return false;
    char link[64];
    snprintf(link, sizeof link, "/proc/%d/cwd", (int)pid);
    ssize_t n = readlink(link, out, cap - 1);
    if (n <= 0) return false;
    out[n] = 0;
    return out[0] == '/';
}

/* Base colours and darkness for the terminal's colour queries (OSC 4/10/11/12, CSI ? 996 n). */
static void pane_theme(gui *g, pane *p)
{
    uint32_t base[AER_COLOR_SLOTS];
    memcpy(base, g->pal.ansi, sizeof g->pal.ansi);
    base[AER_COLOR_SLOT_FG] = g->pal.fg;
    base[AER_COLOR_SLOT_BG] = g->pal.bg;
    base[AER_COLOR_SLOT_CURSOR] = g->pal.cursor;
    aer_term_set_base_colors(p->s.term, base, !theme_light(g));
}

/* Palette for drawing the pane: the theme, or a private copy with the program's overrides.
 * *changed is set when the copy was rebuilt (the whole pane must be redrawn). */
static const aer_palette *pane_pal(gui *g, pane *p, bool *changed)
{
    uint32_t gen = aer_term_color_gen(p->s.term);
    *changed = false;
    if (gen == p->pal_gen && g->theme_epoch == p->pal_epoch) return p->pal ? p->pal : &g->pal;
    *changed = true;
    p->pal_gen = gen;
    p->pal_epoch = g->theme_epoch;
    aer_palette tmp = g->pal;
    bool any = false;
    uint32_t v;
    for (unsigned i = 0; i < 256; i++)
        if (aer_term_color_override(p->s.term, i, &v)) { tmp.ansi[i] = v; any = true; }
    if (aer_term_color_override(p->s.term, AER_COLOR_SLOT_FG, &v)) { tmp.fg = v; any = true; }
    if (aer_term_color_override(p->s.term, AER_COLOR_SLOT_BG, &v)) { tmp.bg = v; any = true; }
    if (aer_term_color_override(p->s.term, AER_COLOR_SLOT_CURSOR, &v)) { tmp.cursor = v; any = true; }
    if (!any) { free(p->pal); p->pal = NULL; return &g->pal; }
    if (!p->pal && !(p->pal = malloc(sizeof *p->pal))) return &g->pal; /* no memory: theme colours */
    *p->pal = tmp;
    return p->pal;
}

static void pane_free(pane *p)
{
    if (!p) return;
    p->g->panes[p->id] = NULL;
    free(p->pal);
    free(p->row_mod);
    free(p->tmp_row);
    free(p);
}

/* Create a pane with a session sized for box. cmd NULL: the configured shell. */
static pane *pane_new(gui *g, aer_rect box, const char *const *cmd, const char *cwd)
{
    int id = -1;
    for (int i = 0; i < MAX_PANES; i++) if (!g->panes[i]) { id = i; break; }
    if (id < 0) return NULL;
    pane *p = calloc(1, sizeof *p);
    if (!p) return NULL;
    p->g = g;
    p->id = (uint32_t)id;
    g->panes[id] = p;
    int cols = 100, rows = 30;
    if (g->font) grid_size(g, box, &cols, &rows);
    p->box = box;
    p->cols = (uint16_t)cols;
    p->rows = (uint16_t)rows;
    p->row_mod = calloc((size_t)rows, sizeof *p->row_mod);
    p->tmp_row = calloc((size_t)cols, sizeof *p->tmp_row);
    if (!p->row_mod || !p->tmp_row) { pane_free(p); return NULL; }
    const char *shell = aer_cfg_s(&g->cfg, AER_SET_SHELL);
    const char *argv[] = { "/bin/sh", "-c", shell, NULL };
    if (!cmd) cmd = shell[0] ? argv : NULL;
    size_t sb = (size_t)aer_cfg_i(&g->cfg, AER_SET_SCROLLBACK_MIB) << 20;
    int r = aer_session_start(&p->s, cmd, cwd, p->cols, p->rows, sb);
    if (r < 0) { fprintf(stderr, "aer: cannot start shell: %s\n", strerror(-r)); pane_free(p); return NULL; }
    if (aer_loop_add(&g->loop, p->s.pty.master, EPOLLIN, on_pty, p) < 0) {
        aer_session_stop(&p->s);
        pane_free(p);
        return NULL;
    }
    pane_theme(g, p);
    return p;
}

static void search_close(gui *g);
static void copy_close(gui *g);
static void qs_close(gui *g);

/* Focus moved (pane or tab): focus reports, title, borders, blink. */
static void focus_changed(gui *g, pane *old)
{
    pane *p = focused(g);
    g->drag_node = -1; /* tab or tree changed */
    if (old == p) return;
    if (g->search_p && g->search_p != p) search_close(g);
    if (g->copy_p && g->copy_p != p) copy_close(g);
    if (g->qs_p && g->qs_p != p) qs_close(g);
    if (g->focused) {
        if (old && g->panes[old->id] == old && (aer_term_modes(old->s.term) & AER_MODE_FOCUS_EVENTS)) send_bytes(old, "\x1b[O", 3);
        if (p && (aer_term_modes(p->s.term) & AER_MODE_FOCUS_EVENTS)) send_bytes(p, "\x1b[I", 3);
    }
    if (old && g->panes[old->id] == old) mark_row(old, old->last_cur.y);
    mark_bg(g);
    update_title(g);
    activity(g);
}

/* New tab running cmd (NULL: the shell; the first tab runs the command line's -e command). */
static void new_tab_cmd(gui *g, const char *const *cmd)
{
    if (g->ntabs >= MAX_TABS) return;
    pane *old = focused(g);
    char cwd[PATH_MAX];
    bool have = pane_cwd(old, cwd, sizeof cwd);
    pane *p = pane_new(g, content_area(g), cmd ? cmd : g->ntabs ? NULL : g->cmd, have ? cwd : NULL);
    if (!p) return;
    aer_layout_init(&g->tabs[g->ntabs].lay, p->id);
    g->cur = g->ntabs++;
    if (g->set_active) { g->set_active = false; mark_bg(g); }
    if (g->font) layout(g); /* places the new tab; the strip may have appeared (server decorations) */
    focus_changed(g, old);
}

static void new_tab(gui *g) { new_tab_cmd(g, NULL); }

/* s: AER_SPLIT_H / AER_SPLIT_V, or -1 to split along the focused pane's longer side (auto-tiling). */
static void split(gui *g, pane *old, int s)
{
    tab *t = cur_tab(g);
    if (aer_layout_count(&t->lay) >= AER_LAYOUT_MAX_PANES) return;
    char cwd[PATH_MAX];
    bool have = pane_cwd(old, cwd, sizeof cwd);
    aer_rect half = old->box; /* initial size; place_tab sets the real one */
    if (s == AER_SPLIT_H || (s < 0 && half.w > half.h)) half.w /= 2; else half.h /= 2;
    pane *p = pane_new(g, half, NULL, have ? cwd : NULL);
    if (!p) return;
    if (t->lay.zoomed >= 0) aer_layout_toggle_zoom(&t->lay);
    if ((s < 0 ? aer_layout_split_auto(&t->lay, content_area(g), g->gap, p->id)
               : aer_layout_split(&t->lay, (enum aer_split)s, p->id)) < 0) {
        aer_loop_del(&g->loop, p->s.pty.master);
        aer_session_stop(&p->s);
        pane_free(p);
        return;
    }
    place_tab(g);
    focus_changed(g, old);
}

/* Move the current tab to index to (the others keep their order). */
static void move_tab(gui *g, int to)
{
    if (g->set_active || to < 0 || to >= g->ntabs || to == g->cur) return;
    tab t = g->tabs[g->cur];
    if (to < g->cur) memmove(&g->tabs[to + 1], &g->tabs[to], (size_t)(g->cur - to) * sizeof t);
    else memmove(&g->tabs[g->cur], &g->tabs[g->cur + 1], (size_t)(to - g->cur) * sizeof t);
    g->tabs[to] = t;
    g->cur = to;
    mark_title(g);
}

static void switch_tab(gui *g, int i)
{
    if (i < 0 || i >= g->ntabs) return;
    if (g->set_active) { /* back from Settings: the terminal is repainted whole */
        g->set_active = false;
        mark_bg(g);
        mark_title(g);
        if (i == g->cur) { place_tab(g); return; }
    }
    if (i == g->cur) return;
    pane *old = focused(g);
    g->cur = i;
    place_tab(g);
    focus_changed(g, old);
}

/* Remove a pane whose child exited, or close it on request (SIGHUP to its process group). */
static void pane_remove(gui *g, pane *p)
{
    pane *old = focused(g);
    g->drag_node = -1; /* node indices change */
    if (g->search_p == p) search_close(g);
    if (g->copy_p == p) g->copy_p = NULL;
    if (g->qs_p == p) qs_close(g);
    if (g->ptr_pane == p) g->ptr_pane = NULL;
    int ti = -1;
    for (int i = 0; i < g->ntabs && ti < 0; i++) {
        const aer_layout *l = &g->tabs[i].lay;
        for (int k = 0; k < AER_LAYOUT_MAX_NODES; k++)
            if (l->n[k].used && l->n[k].a < 0 && l->n[k].pane == p->id) { ti = i; break; }
    }
    g->any_exited = p->s.exited; /* the status returned is the last removed pane's; a user close gives 0 */
    if (p->s.exited) g->exit_status = p->s.pty.exit_status;
    if (!p->s.eof) aer_loop_del(&g->loop, p->s.pty.master);
    pid_t pid = p->s.exited ? -1 : p->s.pty.pid;
    aer_session_stop(&p->s); /* SIGHUP to the process group */
    for (size_t i = 0; pid > 0 && i < sizeof g->orphans / sizeof g->orphans[0]; i++)
        if (g->orphans[i] <= 0) { g->orphans[i] = pid; pid = -1; }
    if (ti >= 0) {
        if (aer_layout_count(&g->tabs[ti].lay) > 1) aer_layout_remove(&g->tabs[ti].lay, p->id);
        else { /* last pane: the tab goes */
            memmove(&g->tabs[ti], &g->tabs[ti + 1], (size_t)(g->ntabs - ti - 1) * sizeof g->tabs[0]);
            g->ntabs--;
            if (g->cur > ti || g->cur >= g->ntabs) g->cur = g->cur > 0 ? g->cur - 1 : 0;
        }
    }
    pane_free(p);
    if (!g->ntabs) { g->quit = true; return; }
    layout(g);
    focus_changed(g, old == p ? NULL : old);
}

/* Panes whose child exited and whose output is drained are closed. */
static void reap_panes(gui *g)
{
    for (int i = 0; i < MAX_PANES; i++) {
        pane *p = g->panes[i]; /* exited is set by the SIGCHLD handler */
        if (p && p->s.eof && p->s.exited) pane_remove(g, p);
    }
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

static void on_focus(void *ud, bool in)
{
    gui *g = ud;
    g->focused = in;
    if (in) g->attention = false;
    pane *p = focused(g);
    if (p && (aer_term_modes(p->s.term) & AER_MODE_FOCUS_EVENTS)) send_bytes(p, in ? "\x1b[I" : "\x1b[O", 3);
    mark_title(g);
    if (p) mark_row(p, p->last_cur.y);
    activity(g);
}

static void font_delta(gui *g, double d)
{
    g->font_size = d == 0 ? 0 : g->font_size + d;
    if (open_font(g, g->font_scale)) layout(g);
}

/* ---- scrollback search ---- */

static const aer_cell *search_row(void *ctx, long line, uint16_t *len) { return abs_row(ctx, line, len); }
static uint32_t search_flags(void *ctx, long line) { return abs_flags(ctx, line, NULL); }

static aer_search_src search_src(pane *p)
{
    long hist = history_lines(p);
    bool alt = aer_term_modes(p->s.term) & AER_MODE_ALT_SCREEN; /* history belongs to the primary screen */
    return (aer_search_src){ search_row, p, alt ? hist : 0, hist + p->rows - 1, p->cols, search_flags };
}

/* Find from (line, x) in direction dir; on success select the match and bring it into view. */
static void search_go(gui *g, long line, int x, int dir)
{
    pane *p = g->search_p;
    uint32_t q[AER_SEARCH_QUERY_MAX];
    int fold;
    size_t qn = aer_search_prepare(g->search_q, g->search_len, q, AER_SEARCH_QUERY_MAX, &fold);
    aer_search_src src = search_src(p);
    aer_match m;
    g->search_has = qn && aer_search_find(&src, q, qn, fold, line, x, dir, &m);
    if (qn && !g->search_has && g->search_n) /* past the oldest/newest match: wrap around */
        g->search_has = dir < 0 ? aer_search_find(&src, q, qn, fold, src.last + 1, 0, -1, &m)
                                : aer_search_find(&src, q, qn, fold, src.first, -1, 1, &m);
    g->search_n = g->search_i = 0;
    if (g->search_has) {
        g->search_m = m;
        size_t before;
        g->search_n = aer_search_count(&src, q, qn, fold, m.line0, m.x0, &before);
        g->search_i = before + 1;
        p->sel_a = (sel_pt){ m.x0, m.line0 };
        p->sel_b = (sel_pt){ m.x1, m.line1 };
        p->has_sel = true;
        p->selecting = false;
        long hist = history_lines(p), top = hist - p->view_off, bot = top + p->rows - 1;
        if (m.line0 < top || m.line1 > bot) set_view(p, hist - m.line0 - p->rows / 2); /* centre it */
    } else {
        p->has_sel = false;
    }
    mark_pane(p);
}

static void search_close(gui *g)
{
    if (!g->search_p) return;
    mark_pane(g->search_p);
    g->search_p = NULL;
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

static void search_toggle(gui *g, pane *p)
{
    if (g->search_p) { search_close(g); return; }
    g->search_p = p;
    g->search_has = false;
    g->search_n = g->search_i = 0;
    g->search_anchor = (sel_pt){ p->cols, history_lines(p) - p->view_off + p->rows - 1 };
    if (g->search_len) search_go(g, g->search_anchor.line, g->search_anchor.x, -1); /* last query */
    mark_pane(p);
}

/* ---- copy mode: keyboard selection over the screen and history ---- */

static void copy_close(gui *g)
{
    if (!g->copy_p) return;
    mark_pane(g->copy_p);
    g->copy_p = NULL;
}

static long copy_first(pane *p) { return (aer_term_modes(p->s.term) & AER_MODE_ALT_SCREEN) ? history_lines(p) : 0; }
static long copy_last(pane *p) { return history_lines(p) + p->rows - 1; }

/* Word-motion class: 0 blank, 1 word, 2 other (brackets, quotes, separators). */
static int copy_class(pane *p, sel_pt c)
{
    uint16_t len = 0;
    const aer_cell *r = abs_row(p, c.line, &len);
    if (len > p->cols) len = (uint16_t)p->cols;
    int x = c.x;
    if (!r || x < 0 || x >= len) return 0;
    if (x > 0 && (aer_cell_flags(&r[x]) & AER_CELL_WIDE_SPACER)) x--;
    uint32_t cp = aer_cell_cp(&r[x]);
    return cp <= ' ' ? 0 : is_word(cp) ? 1 : 2;
}

/* One cell forward or back, across line ends. False at the first/last cell. */
static bool copy_step(pane *p, sel_pt *c, int dir)
{
    if (dir > 0) {
        if (c->x + 1 < p->cols) { c->x++; return true; }
        if (c->line >= copy_last(p)) return false;
        *c = (sel_pt){ 0, c->line + 1 };
        return true;
    }
    if (c->x > 0) { c->x--; return true; }
    if (c->line <= copy_first(p)) return false;
    *c = (sel_pt){ p->cols - 1, c->line - 1 };
    return true;
}

/* Selection follows the cursor in visual mode; the view follows the cursor. */
static void copy_sync(gui *g, pane *p)
{
    if (g->copy_vis) {
        sel_pt a = g->copy_a, b = g->copy_c;
        if (b.line < a.line || (b.line == a.line && b.x < a.x)) { sel_pt t = a; a = b; b = t; }
        if (g->copy_vis == 2) { a.x = 0; b.x = p->cols; }
        else b.x++;
        p->sel_a = a;
        p->sel_b = b;
        p->has_sel = true;
        p->selecting = false;
    }
    long hist = history_lines(p), top = hist - p->view_off;
    if (g->copy_c.line < top) set_view(p, hist - g->copy_c.line);
    else if (g->copy_c.line > top + p->rows - 1) set_view(p, hist - (g->copy_c.line - p->rows + 1));
    mark_pane(p);
}

static void copy_toggle(gui *g, pane *p)
{
    if (g->copy_p) { copy_close(g); return; }
    if (g->search_p) search_close(g);
    g->copy_p = p;
    g->copy_vis = 0;
    aer_cursor cur = aer_term_get_cursor(p->s.term);
    long hist = history_lines(p);
    g->copy_c = p->view_off ? (sel_pt){ 0, hist - p->view_off + p->rows / 2 }
                            : (sel_pt){ cur.x < p->cols ? cur.x : p->cols - 1, hist + cur.y };
    copy_sync(g, p);
}

/* y / Enter: copy the visual selection (or the cursor line) to the clipboard and primary. */
static void copy_yank(gui *g, pane *p)
{
    if (!g->copy_vis) {
        g->copy_a = g->copy_c;
        g->copy_vis = 2;
        copy_sync(g, p);
    }
    copy_selection(p, AER_SEL_CLIPBOARD);
    copy_selection(p, AER_SEL_PRIMARY);
    copy_close(g);
}

/* Keys in copy mode never reach the program. */
static void copy_key(gui *g, uint32_t ks, unsigned mods)
{
    pane *p = g->copy_p;
    sel_pt c = g->copy_c;
    long top = history_lines(p) - p->view_off, half = p->rows > 1 ? p->rows / 2 : 1, page = p->rows > 1 ? p->rows - 1 : 1;
    uint16_t len = 0;
    const aer_cell *r = abs_row(p, c.line, &len);
    int end = r ? (len < p->cols ? len : p->cols) : 0, k;
    sel_pt q;
    if (mods & AER_MOD_CTRL) {
        switch (ks) {
        case XKB_KEY_u: c.line -= half; break;
        case XKB_KEY_d: c.line += half; break;
        case XKB_KEY_b: c.line -= page; break;
        case XKB_KEY_f: c.line += page; break;
        case XKB_KEY_c: copy_close(g); return;
        default: return;
        }
    } else {
        switch (ks) {
        case XKB_KEY_Escape:
            if (!g->copy_vis) { copy_close(g); return; }
            g->copy_vis = 0;
            p->has_sel = false;
            break;
        case XKB_KEY_q: copy_close(g); return;
        case XKB_KEY_y: case XKB_KEY_Return: case XKB_KEY_KP_Enter: copy_yank(g, p); return;
        case XKB_KEY_v: case XKB_KEY_V: {
            int want = ks == XKB_KEY_v ? 1 : 2;
            if (g->copy_vis == want) { g->copy_vis = 0; p->has_sel = false; break; }
            if (!g->copy_vis) g->copy_a = c;
            g->copy_vis = want;
            break;
        }
        case XKB_KEY_h: case XKB_KEY_Left: if (c.x > 0) c.x--; break;
        case XKB_KEY_l: case XKB_KEY_Right: if (c.x < p->cols - 1) c.x++; break;
        case XKB_KEY_k: case XKB_KEY_Up: c.line--; break;
        case XKB_KEY_j: case XKB_KEY_Down: c.line++; break;
        case XKB_KEY_Page_Up: c.line -= page; break;
        case XKB_KEY_Page_Down: c.line += page; break;
        case XKB_KEY_w: /* start of the next word */
            if ((k = copy_class(p, c)) != 0) while (copy_step(p, &c, 1) && copy_class(p, c) == k) {}
            while (copy_class(p, c) == 0 && copy_step(p, &c, 1)) {}
            break;
        case XKB_KEY_b: /* start of this or the previous word */
            copy_step(p, &c, -1);
            while (copy_class(p, c) == 0 && copy_step(p, &c, -1)) {}
            k = copy_class(p, c);
            for (q = c; k && copy_step(p, &q, -1) && copy_class(p, q) == k;) c = q;
            break;
        case XKB_KEY_e: /* end of this or the next word */
            copy_step(p, &c, 1);
            while (copy_class(p, c) == 0 && copy_step(p, &c, 1)) {}
            k = copy_class(p, c);
            for (q = c; k && copy_step(p, &q, 1) && copy_class(p, q) == k;) c = q;
            break;
        case XKB_KEY_0: case XKB_KEY_Home: c.x = 0; break;
        case XKB_KEY_asciicircum:
            for (c.x = 0; c.x < end - 1 && copy_class(p, c) == 0; c.x++) {}
            break;
        case XKB_KEY_dollar: case XKB_KEY_End:
            for (c.x = end > 0 ? end - 1 : 0; c.x > 0 && copy_class(p, c) == 0; c.x--) {}
            break;
        case XKB_KEY_g: c = (sel_pt){ 0, copy_first(p) }; break;
        case XKB_KEY_G: c = (sel_pt){ 0, copy_last(p) }; break;
        case XKB_KEY_H: c.line = top; break;
        case XKB_KEY_M: c.line = top + p->rows / 2; break;
        case XKB_KEY_L: c.line = top + p->rows - 1; break;
        default: return;
        }
    }
    if (c.line < copy_first(p)) c.line = copy_first(p);
    if (c.line > copy_last(p)) c.line = copy_last(p);
    g->copy_c = c;
    copy_sync(g, p);
}

/* ---- quick select: label URLs, paths, hashes and addresses in view; a label copies one ---- */

typedef struct qs_cell { uint32_t cp; long line; int x; } qs_cell;

static void qs_close(gui *g)
{
    if (!g->qs_p) return;
    mark_pane(g->qs_p);
    g->qs_p = NULL;
    free(g->qs_text);
    g->qs_text = NULL;
    g->qs_n = 0;
}

static bool qs_url(const char *t)
{
    const char *c = strstr(t, "://");
    if (!c || c == t || !c[3] || !isalpha((unsigned char)t[0])) return false;
    for (const char *s = t; s < c; s++)
        if (!isalnum((unsigned char)*s) && !strchr("+.-", *s)) return false;
    return true;
}

static bool qs_hash(const char *t, size_t n)
{
    bool dig = false, let = false;
    if (n < 7 || n > 64) return false;
    for (size_t i = 0; i < n; i++) {
        if (isdigit((unsigned char)t[i])) dig = true;
        else if (t[i] >= 'a' && t[i] <= 'f') let = true;
        else return false;
    }
    return dig && let;
}

static bool qs_ip(const char *t)
{
    int parts = 0, digits = 0;
    for (; *t && *t != ':'; t++) {
        if (isdigit((unsigned char)*t)) { if (++digits > 3) return false; }
        else if (*t == '.' && digits) { parts++; digits = 0; }
        else return false;
    }
    if (parts != 3 || !digits) return false;
    if (*t == ':') { /* port */
        if (!t[1]) return false;
        for (t++; *t; t++) if (!isdigit((unsigned char)*t)) return false;
    }
    return true;
}

static bool qs_path(const char *t, size_t n)
{
    if (n < 2 || !strchr(t, '/')) return false;
    for (size_t i = 0; i < n; i++) if (t[i] != '/' && t[i] != '.') return true; /* not just slashes/dots */
    return false;
}

/* Tokens of one logical line (soft-wrapped rows joined); matches are appended to all/nall. */
static void qs_line(const qs_cell *c, size_t n, struct qs_match *all, int *nall, int cap, char *pool, size_t *pn, size_t pcap)
{
    static const char delim[] = " \t\"'`<>()[]{}|,;";
    size_t i = 0;
    while (i < n) {
        while (i < n && (c[i].cp < 128 && strchr(delim, (int)c[i].cp))) i++;
        size_t a = i;
        while (i < n && !(c[i].cp < 128 && strchr(delim, (int)c[i].cp))) i++;
        size_t b = i; /* token [a, b) */
        while (b > a && c[b - 1].cp < 128 && strchr(".:!?", (int)c[b - 1].cp)) b--;
        if (b <= a) continue;
        char t[1024];
        size_t tn = 0;
        bool ok = true;
        for (size_t k = a; k < b && ok; k++) {
            if (tn + 4 >= sizeof t) ok = false;
            else tn += aer_utf8_encode(c[k].cp, t + tn);
        }
        if (!ok) continue;
        t[tn] = 0;
        if (!(qs_url(t) || qs_ip(t) || qs_hash(t, tn) || qs_path(t, tn))) continue;
        if (*pn + tn > pcap) return;
        struct qs_match m = { c[a].line, c[b - 1].line, c[a].x, c[b - 1].x + (aer_wcwidth(c[b - 1].cp) == 2 ? 2 : 1),
                              (uint32_t)*pn, (uint32_t)tn };
        memcpy(pool + *pn, t, tn);
        *pn += tn;
        if (*nall == cap) { memmove(all, all + 1, sizeof *all * (size_t)(cap - 1)); (*nall)--; } /* keep the newest */
        all[(*nall)++] = m;
    }
}

static void qs_open(gui *g, pane *p)
{
    qs_close(g);
    if (g->copy_p) copy_close(g);
    if (g->search_p) search_close(g);
    long top = history_lines(p) - p->view_off;
    size_t cells = (size_t)p->cols * p->rows, pcap = cells * 4;
    qs_cell *c = malloc(sizeof *c * cells);
    char *pool = malloc(pcap + 1);
    enum { CAP = 256 };
    struct qs_match *all = malloc(sizeof *all * CAP);
    if (!c || !pool || !all) { free(c); free(pool); free(all); return; }
    int nall = 0;
    size_t pn = 0;
    for (int y = 0; y < p->rows;) {
        size_t n = 0;
        for (;;) {
            long line = top + y;
            uint16_t len = 0;
            const aer_cell *r = abs_row(p, line, &len);
            if (len > p->cols) len = (uint16_t)p->cols;
            for (int x = 0; r && x < len; x++) {
                if (aer_cell_flags(&r[x]) & AER_CELL_WIDE_SPACER) continue;
                uint32_t cp = aer_cell_cp(&r[x]);
                c[n++] = (qs_cell){ cp ? cp : ' ', line, x };
            }
            bool w = line_wrapped(p, line);
            y++;
            if (!w || y >= p->rows) break;
        }
        qs_line(c, n, all, &nall, CAP, pool, &pn, pcap);
    }
    free(c);
    /* The bottom-most matches get the labels, nearest first. */
    g->qs_n = 0;
    for (int i = nall - 1; i >= 0 && g->qs_n < 26; i--) g->qs[g->qs_n++] = all[i];
    free(all);
    if (!g->qs_n) { free(pool); return; }
    g->qs_text = pool;
    g->qs_p = p;
    mark_pane(p);
}

static const char qs_labels[] = "asdfghjklqwertyuiopzxcvbnm";

static void qs_key(gui *g, uint32_t ks, const char *text, size_t len)
{
    if (ks >= XKB_KEY_Shift_L && ks <= XKB_KEY_Hyper_R) return; /* a lone modifier press */
    if (ks == XKB_KEY_ISO_Level3_Shift || ks == XKB_KEY_ISO_Level5_Shift) return;
    const char *l = len == 1 ? strchr(qs_labels, text[0]) : NULL;
    if (l && text[0] && l - qs_labels < g->qs_n) {
        const struct qs_match *m = &g->qs[l - qs_labels];
        aer_win_set_selection(g->win, AER_SEL_CLIPBOARD, g->qs_text + m->off, m->len);
        aer_win_set_selection(g->win, AER_SEL_PRIMARY, g->qs_text + m->off, m->len);
    }
    qs_close(g); /* a label copies; any other key cancels */
}

static void qs_draw(gui *g, pane *p, aer_canvas *cv, int ox, int oy, uint64_t last)
{
    const aer_metrics *m = aer_font_metrics(g->font);
    long top = history_lines(p) - p->view_off;
    for (int i = 0; i < g->qs_n; i++) {
        const struct qs_match *q = &g->qs[i];
        for (long line = q->line0; line <= q->line1; line++) { /* accent underline over the match */
            int y = (int)(line - top);
            if (y < 0 || y >= p->rows || (last != 0 && p->row_mod[y] <= last)) continue;
            int x0 = line == q->line0 ? q->x0 : 0, x1 = line == q->line1 ? q->x1 : p->cols;
            aer_fill(cv, ox + x0 * m->cw, oy + (y + 1) * m->ch - m->line, (x1 - x0) * m->cw, m->line, g->pal.accent, 255);
        }
        int y = (int)(q->line0 - top);
        if (y < 0 || y >= p->rows || (last != 0 && p->row_mod[y] <= last)) continue;
        char lb[2] = { qs_labels[i], 0 };
        int x = ox + q->x0 * m->cw, yy = oy + y * m->ch;
        aer_fill(cv, x, yy, m->cw, m->ch, g->pal.accent, 255);
        draw_text(g, cv, x, yy + m->ascent, lb, g->pal.accent_text, m->cw);
    }
}

/* ---- shell integration (OSC 133 marks): prompt jumps and the last command's output ---- */

/* Scroll so the nearest prompt above (dir < 0) or below (dir > 0) the view's top line is at the top. */
static void prompt_jump(pane *p, int dir)
{
    long hist = history_lines(p), end = hist + p->rows, top = hist - p->view_off;
    for (long l = top + dir; l >= 0 && l < end; l += dir)
        if (abs_flags(p, l, NULL) & AER_LINE_PROMPT) { set_view(p, hist - l); return; }
    if (dir > 0) set_view(p, 0); /* no later prompt: back to the live screen */
}

/* Select and copy the output of the last finished command: from its OSC 133;C row up to the row
 * before the D (or the next prompt). A command still running (C without a later D) is skipped. */
static void copy_last_output(pane *p)
{
    long end = history_lines(p) + p->rows, stop = -1;
    for (long l = end - 1; l >= 0; l--) {
        uint32_t f = abs_flags(p, l, NULL);
        if (f & AER_LINE_OUTPUT && f & (AER_LINE_DONE | AER_LINE_PROMPT)) return; /* finished with no output */
        if ((f & AER_LINE_OUTPUT) && stop >= 0) {
            p->sel_a = (sel_pt){ 0, l };
            p->sel_b = (sel_pt){ p->cols, stop - 1 };
            p->has_sel = true;
            p->selecting = false;
            copy_selection(p, AER_SEL_CLIPBOARD);
            copy_selection(p, AER_SEL_PRIMARY);
            long hist = history_lines(p), top = hist - p->view_off;
            if (l < top || l >= top + p->rows) set_view(p, hist - l);
            mark_pane(p);
            return;
        }
        if (f & (AER_LINE_DONE | AER_LINE_PROMPT)) stop = l;
    }
}

static void side_toggle(gui *g);
static void focus_mode_toggle(gui *g);
static void arrange(gui *g, int mode);

static void key_to_pane(gui *g, pane *p, const aer_key_event *ev);

/* A key-bound action (AER_SET_KEY_*), from a shortcut or the command palette. False if id is not
 * one this function runs. */
static bool run_action(gui *g, pane *p, int id)
{
    long page = p->rows > 1 ? p->rows - 1 : 1;
    tab *t = cur_tab(g);
    aer_rect area = content_area(g);
    switch (id) {
    case AER_SET_KEY_COPY: copy_selection(p, AER_SEL_CLIPBOARD); return true;
    case AER_SET_KEY_PASTE: if (!g->search_p) aer_win_request_paste(g->win, AER_SEL_CLIPBOARD); return true; /* swallowed while searching */
    case AER_SET_KEY_SEARCH: copy_close(g); qs_close(g); search_toggle(g, p); return true;
    case AER_SET_KEY_COPY_MODE: qs_close(g); copy_toggle(g, p); return true;
    case AER_SET_KEY_PALETTE: qs_close(g); palette_open(g); return true;
    case AER_SET_KEY_PROMPT_PREV: prompt_jump(p, -1); return true;
    case AER_SET_KEY_PROMPT_NEXT: prompt_jump(p, 1); return true;
    case AER_SET_KEY_COPY_OUTPUT: copy_last_output(p); return true;
    case AER_SET_KEY_QUICK_SELECT: if (g->qs_p) qs_close(g); else qs_open(g, p); return true;
    case AER_SET_KEY_FONT_BIGGER: font_delta(g, 1); return true;
    case AER_SET_KEY_FONT_SMALLER: font_delta(g, -1); return true;
    case AER_SET_KEY_FONT_RESET: font_delta(g, 0); return true;
    case AER_SET_KEY_PAGE_UP: set_view(p, p->view_off + page); return true;
    case AER_SET_KEY_PAGE_DOWN: set_view(p, p->view_off - page); return true;
    case AER_SET_KEY_SCROLL_TOP: set_view(p, LONG_MAX); return true;
    case AER_SET_KEY_SCROLL_BOTTOM: set_view(p, 0); return true;
    case AER_SET_KEY_NEW_TAB: new_tab(g); return true;
    case AER_SET_KEY_CLOSE: pane_remove(g, p); return true;
    case AER_SET_KEY_NEXT_TAB: switch_tab(g, (g->cur + 1) % g->ntabs); return true;
    case AER_SET_KEY_PREV_TAB: switch_tab(g, (g->cur + g->ntabs - 1) % g->ntabs); return true;
    case AER_SET_KEY_SPLIT_RIGHT: split(g, p, AER_SPLIT_H); return true;
    case AER_SET_KEY_SPLIT_DOWN: split(g, p, AER_SPLIT_V); return true;
    case AER_SET_KEY_FOCUS_LEFT:
    case AER_SET_KEY_FOCUS_RIGHT:
    case AER_SET_KEY_FOCUS_UP:
    case AER_SET_KEY_FOCUS_DOWN: {
        static const enum aer_dir dirs[] = { AER_DIR_LEFT, AER_DIR_RIGHT, AER_DIR_UP, AER_DIR_DOWN };
        int a = id - AER_SET_KEY_FOCUS_LEFT;
        if (aer_layout_focus_dir(&t->lay, area, g->gap, dirs[a])) focus_changed(g, p);
        return true;
    }
    case AER_SET_KEY_ZOOM: aer_layout_toggle_zoom(&t->lay); place_tab(g); return true;
    case AER_SET_KEY_RESIZE_LEFT:
    case AER_SET_KEY_RESIZE_RIGHT:
    case AER_SET_KEY_RESIZE_UP:
    case AER_SET_KEY_RESIZE_DOWN: {
        static const enum aer_dir dirs[] = { AER_DIR_LEFT, AER_DIR_RIGHT, AER_DIR_UP, AER_DIR_DOWN };
        int a = id - AER_SET_KEY_RESIZE_LEFT;
        if (t->lay.zoomed < 0 && aer_layout_resize(&t->lay, dirs[a], 0.05f)) place_tab(g);
        return true;
    }
    case AER_SET_KEY_BALANCE: aer_layout_balance(&t->lay); place_tab(g); return true;
    case AER_SET_KEY_SPLIT_AUTO: split(g, p, -1); return true;
    case AER_SET_KEY_NEXT_LAYOUT: arrange(g, t->arrange); return true;
    case AER_SET_KEY_LAYOUT_COLUMNS: arrange(g, AER_ARRANGE_COLUMNS); return true;
    case AER_SET_KEY_LAYOUT_ROWS: arrange(g, AER_ARRANGE_ROWS); return true;
    case AER_SET_KEY_LAYOUT_GRID: arrange(g, AER_ARRANGE_GRID); return true;
    case AER_SET_KEY_LAYOUT_MAIN: arrange(g, AER_ARRANGE_MAIN); return true;
    case AER_SET_KEY_SIDEBAR: side_toggle(g); return true;
    case AER_SET_KEY_SETTINGS: settings_show(g); return true;
    case AER_SET_KEY_FOCUS_MODE: focus_mode_toggle(g); return true;
    case AER_SET_KEY_MOVE_TAB_LEFT: move_tab(g, g->cur - 1); return true;
    case AER_SET_KEY_MENU: { /* at the cursor cell of the focused pane */
        const aer_metrics *m = aer_font_metrics(g->font);
        aer_cursor c = aer_term_get_cursor(p->s.term);
        menu_open_pane(g, p->box.x + g->pad + c.x * m->cw, p->box.y + g->pad + (c.y + 1) * m->ch);
        return true;
    }
    case AER_SET_KEY_MOVE_TAB_RIGHT: move_tab(g, g->cur + 1); return true;
    default: return false;
    }
}

static void on_key(void *ud, const aer_key_event *ev)
{
    gui *g = ud;
    pane *p = focused(g);
    if (!p) return;
    if (ev->action == AER_KEY_RELEASE) { key_to_pane(g, p, ev); return; }
    uint32_t ks = ev->keysym;
    const char *text = ev->text;
    size_t len = ev->text_len;
    unsigned mods = ev->mods;
    activity(g);
    if (trace_on > 0 && stats.key_t0 == 0) stats.key_t0 = now_ms();
    if (menu_key(g, ks, text, len)) return;
    if (g->set_active) { settings_key(g, ks, text, len, mods); return; }
    int id = aer_keymap_lookup(&g->keymap, ks, mods);
    if (id >= 0 && run_action(g, p, id)) return;
    if (g->qs_p) { qs_key(g, ks, text, len); return; }
    if (g->copy_p) { copy_key(g, ks, mods); return; }
    if (g->search_p) { search_key(g, ks, text, len, mods); return; }
    key_to_pane(g, p, ev);
}

/* Encodes a key for the pane's program. A release is sent only for a key whose press was sent
 * (a shortcut, menu or search key never leaks a lone release). */
static void key_to_pane(gui *g, pane *p, const aer_key_event *ev)
{
    unsigned kc = ev->keycode < sizeof g->keys_down * 8 ? ev->keycode : 0;
    uint8_t bit = (uint8_t)(1u << (kc & 7));
    if (ev->action == AER_KEY_RELEASE) {
        if (!kc || !(g->keys_down[kc >> 3] & bit)) return;
        g->keys_down[kc >> 3] &= (uint8_t)~bit;
    } else if (kc) {
        g->keys_down[kc >> 3] |= bit;
    }
    char out[160];
    aer_term *t = p->s.term;
    size_t n = aer_key_encode_event(ev, aer_term_modes(t), aer_term_kitty_flags(t), aer_term_modify_other_keys(t),
                                    out, sizeof out);
    if (n) {
        if (ev->action != AER_KEY_RELEASE) set_view(p, 0);
        send_bytes(p, out, n);
    }
}

/* Text from the input method goes wherever typed text goes. It has no control characters. */
static void on_ime_commit(void *ud, const char *text, size_t len)
{
    gui *g = ud;
    if (g->set_active) {
        sui_env e = settings_env(g);
        settings_do(g, sui_key(g->set, &e, 0, text, len, 0));
        return;
    }
    if (g->search_p) { search_key(g, 0, text, len, 0); return; }
    if (g->copy_p) return;
    if (g->qs_p) { qs_key(g, 0, text, len); return; }
    pane *p = focused(g);
    if (!p) return;
    set_view(p, 0);
    send_bytes(p, text, len);
}

static void on_ime_preedit(void *ud, const char *text, size_t len, int cursor)
{
    gui *g = ud;
    if (len > sizeof g->ime - 1) len = sizeof g->ime - 1;
    if (cursor > (int)len) cursor = -1;
    if (len == g->ime_len && cursor == g->ime_cur && !memcmp(text, g->ime, len)) return;
    memcpy(g->ime, text, len);
    g->ime[len] = 0;
    g->ime_len = len;
    g->ime_cur = cursor;
    pane *p = focused(g);
    if (p) mark_pane(p); /* shown, moved or removed: repaint under it */
}

static void on_paste(void *ud, const char *data, size_t len)
{
    gui *g = ud;
    if (g->set_active) {
        sui_env e = settings_env(g);
        settings_do(g, sui_paste(g->set, &e, data, len));
        return;
    }
    pane *p = focused(g);
    if (!p) return;
    char *buf = malloc(len + 16);
    if (!buf) return;
    size_t n = aer_paste_encode(data, len, aer_term_modes(p->s.term), buf, len + 16);
    set_view(p, 0);
    send_bytes(p, buf, n);
    free(buf);
}

/* Pane of the active tab under a logical point, or NULL. */
static pane *pane_at(gui *g, double lx, double ly)
{
    int x = (int)(lx * g->wst.scale), y = (int)(ly * g->wst.scale);
    aer_pane_rect rs[AER_LAYOUT_MAX_PANES];
    size_t n = aer_layout_rects(&cur_tab(g)->lay, content_area(g), g->gap, rs, AER_LAYOUT_MAX_PANES);
    for (size_t i = 0; i < n; i++) {
        aer_rect r = rs[i].r;
        if (x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h) return g->panes[rs[i].pane];
    }
    return NULL;
}

/* Map a logical point to a cell of pane p (clamped). */
static sel_pt cell_at(pane *p, double lx, double ly)
{
    gui *g = p->g;
    const aer_metrics *m = aer_font_metrics(g->font);
    double s = g->wst.scale;
    int x = (int)floor((lx * s - p->box.x - g->pad + m->cw / 2.0) / m->cw);
    int y = (int)floor((ly * s - p->box.y - g->pad) / m->ch);
    if (x < 0) x = 0;
    if (x > p->cols) x = p->cols;
    if (y < 0) y = 0;
    if (y >= p->rows) y = p->rows - 1;
    return (sel_pt){ x, history_lines(p) + y - p->view_off };
}

static unsigned edge_at(gui *g, double lx, double ly)
{
    const aer_win_state *st = &g->wst;
    if (!g->edge) return AER_EDGE_NONE;
    unsigned e = 0;
    if (lx < g->edge) e |= AER_EDGE_LEFT;
    if (lx >= st->w - g->edge) e |= AER_EDGE_RIGHT;
    if (ly < g->edge) e |= AER_EDGE_TOP;
    if (ly >= st->h - g->edge) e |= AER_EDGE_BOTTOM;
    return e;
}

/* Report a pointer event to the program in p if it enabled mouse tracking. Shift keeps local
 * selection available (xterm convention). Returns true if the event was consumed. */
static bool mouse_report(pane *p, enum aer_ptr_ev ev, double lx, double ly, int button, unsigned mods, bool chrome)
{
    gui *g = p->g;
    uint32_t modes = aer_term_modes(p->s.term);
    if (!(modes & AER_MODE_MOUSE_TRACKING) || (mods & AER_MOD_SHIFT) || p->view_off) return false;
    if (chrome && !(ev == AER_PTR_RELEASE && p->mouse_held)) return false;
    const aer_metrics *m = aer_font_metrics(g->font);
    double s = g->wst.scale;
    double px = lx * s - p->box.x - g->pad, py = ly * s - p->box.y - g->pad;
    if (px < 0) px = 0;
    if (py < 0) py = 0;
    uint32_t col = (uint32_t)(px / m->cw), row = (uint32_t)(py / m->ch);
    if (col >= p->cols) col = (uint32_t)p->cols - 1;
    if (row >= p->rows) row = (uint32_t)p->rows - 1;
    enum aer_mouse_kind k;
    int b = button;
    if (ev == AER_PTR_PRESS) { k = AER_MOUSE_PRESS; p->mouse_held |= 1u << b; }
    else if (ev == AER_PTR_RELEASE) {
        if (!(p->mouse_held & (1u << b))) return false; /* press was not reported (e.g. Shift) */
        k = AER_MOUSE_RELEASE;
        p->mouse_held &= ~(1u << b);
    } else {
        bool pix = modes & AER_MODE_MOUSE_SGR_PIXELS; /* report motion only when the position changes */
        uint32_t ux = pix ? (uint32_t)px : col, uy = pix ? (uint32_t)py : row;
        if (ux == p->mouse_last_x && uy == p->mouse_last_y) return true;
        p->mouse_last_x = ux;
        p->mouse_last_y = uy;
        k = AER_MOUSE_MOTION;
        b = 0;
        for (int i = 1; i <= 3; i++) if (p->mouse_held & (1u << i)) { b = i; break; }
    }
    char out[64];
    size_t n = aer_mouse_encode(k, b, p->mouse_held != 0, mods, col, row, (uint32_t)px, (uint32_t)py, modes, out, sizeof out);
    if (n) send_bytes(p, out, n);
    return true;
}

/* Close tab i with all its panes. */
static void close_tab(gui *g, int i)
{
    while (i < g->ntabs && aer_layout_count(&g->tabs[i].lay) > 1)
        pane_remove(g, g->panes[aer_layout_focused(&g->tabs[i].lay)]);
    if (i < g->ntabs) pane_remove(g, g->panes[aer_layout_focused(&g->tabs[i].lay)]);
}

static void focus_mode_toggle(gui *g)
{
    g->focus_mode = !g->focus_mode;
    g->hover = HIT_NONE;
    layout(g);
    mark_bg(g);
    if (g->set_active) mark_set(g);
}

static void side_toggle(gui *g)
{
    if (g->focus_mode) { g->focus_mode = false; g->side_open = false; } /* the sidebar brings the chrome back */
    g->side_open = !g->side_open;
    g->hover = HIT_NONE;
    layout(g); /* panes reflow beside (or over the old place of) the sidebar */
    mark_bg(g);
}

static void arrange(gui *g, int mode)
{
    tab *t = cur_tab(g);
    if (aer_layout_arrange(&t->lay, (enum aer_arrange)mode) < 0) return;
    t->arrange = (mode + 1) % (AER_ARRANGE_MAIN + 1);
    g->drag_node = -1;
    place_tab(g);
    mark_title(g);
}

static void side_action(gui *g, int i)
{
    side_item it[SIDE_MAX];
    int n = side_items(g, it);
    pane *p = focused(g);
    if (i < 0 || i >= n || !p) return;
    tab *t = cur_tab(g);
    switch (it[i].act) {
    case SA_TAB: switch_tab(g, it[i].arg); break;
    case SA_NEW_TAB: new_tab(g); break;
    case SA_SETTINGS: settings_show(g); break;
    case SA_FOCUS_MODE: g->side_open = false; focus_mode_toggle(g); break;
    case SA_SPLIT_RIGHT: split(g, p, AER_SPLIT_H); break;
    case SA_SPLIT_DOWN: split(g, p, AER_SPLIT_V); break;
    case SA_SPLIT_AUTO: split(g, p, -1); break;
    case SA_ZOOM: aer_layout_toggle_zoom(&t->lay); place_tab(g); break;
    case SA_CLOSE_PANE: pane_remove(g, p); break;
    case SA_BALANCE: aer_layout_balance(&t->lay); place_tab(g); break;
    default: break;
    }
    mark_title(g);
}

/* ---- Settings tab ---- */

static void about_lines(gui *g, sui_env *e)
{
    long pss = -1;
    FILE *f = fopen("/proc/self/smaps_rollup", "re");
    if (f) {
        char line[128];
        while (fgets(line, sizeof line, f))
            if (!strncmp(line, "Pss:", 4)) { pss = strtol(line + 4, NULL, 10); break; }
        fclose(f);
    }
    int panes = 0;
    for (int i = 0; i < MAX_PANES; i++) panes += g->panes[i] != NULL;
    snprintf(g->about[0], sizeof g->about[0], "Version\t%s", AER_VERSION);
#if defined(__clang__)
    snprintf(g->about[1], sizeof g->about[1], "Build\tclang %d.%d, C17%s", __clang_major__, __clang_minor__,
#else
    snprintf(g->about[1], sizeof g->about[1], "Build\tgcc %d.%d, C17%s", __GNUC__, __GNUC_MINOR__,
#endif
#ifdef NDEBUG
             ", optimized");
#else
             ", debug");
#endif
    snprintf(g->about[2], sizeof g->about[2], "Renderer\tCPU, Wayland, display scale %.2f", g->wst.scale);
    if (pss >= 0) snprintf(g->about[3], sizeof g->about[3], "Memory\t%.1f MiB PSS (this process)", (double)pss / 1024.0);
    else snprintf(g->about[3], sizeof g->about[3], "Memory\tunavailable");
    snprintf(g->about[4], sizeof g->about[4], "Sessions\t%d pane%s in %d tab%s", panes, panes == 1 ? "" : "s",
             g->ntabs, g->ntabs == 1 ? "" : "s");
    snprintf(g->about[5], sizeof g->about[5], "Config file\t%.300s", g->cfg_path); /* display only */
    for (int i = 0; i < 6; i++) e->about[i] = g->about[i];
    e->about[6] = NULL;
}

static sui_env settings_env(gui *g)
{
    sui_env e = { .font = g->font, .pal = &g->pal, .scale = g->wst.scale > 0 ? g->wst.scale : 1.0, .cfg = &g->cfg,
                  .cfg_path = g->cfg_path };
    return e;
}

static void settings_show(gui *g)
{
    if (!g->set && !(g->set = sui_new())) return;
    if (g->set_active) return;
    g->set_active = true;
    g->focus_mode = false; /* its tab must be visible */
    g->menu.open = false;
    g->ptr_pane = NULL;
    g->drag_node = -1;
    layout(g); /* the strip gains a tab */
    mark_bg(g);
    mark_set(g);
    mark_title(g);
}

static void settings_close(gui *g)
{
    if (!g->set) return;
    sui_free(g->set);
    g->set = NULL;
    g->set_active = false;
    layout(g);
    mark_bg(g);
    mark_title(g);
}

/* Open the config file in the user's editor in a new tab; saving it applies the change live. */
static void open_config_file(gui *g)
{
    if (access(g->cfg_path, F_OK) != 0) {
        aer_config c; /* create it (directory too), with a header comment */
        if (aer_config_init(&c) == 0) { aer_config_save(&c, g->cfg_path); aer_config_free(&c); }
    }
    const char *const cmd[] = { "/bin/sh", "-c", "exec ${VISUAL:-${EDITOR:-vi}} \"$1\"", "aer-config", g->cfg_path, NULL };
    new_tab_cmd(g, cmd);
}

static void settings_do(gui *g, int cmd)
{
    switch (cmd) {
    case SUI_REDRAW: mark_set(g); break;
    case SUI_CHANGED: case SUI_RELOAD: reload_config(g); mark_bg(g); mark_set(g); mark_title(g); break;
    case SUI_OPEN_CONFIG: open_config_file(g); break;
    case SUI_CLOSE: settings_close(g); break;
    default: break;
    }
}

static void settings_key(gui *g, uint32_t ks, const char *text, size_t len, unsigned mods)
{
    switch (aer_keymap_lookup(&g->keymap, ks, mods)) { /* window-level actions stay available */
    case AER_SET_KEY_NEW_TAB: new_tab(g); return;
    case AER_SET_KEY_NEXT_TAB: switch_tab(g, 0); return; /* Settings is the last tab of the strip */
    case AER_SET_KEY_PREV_TAB: switch_tab(g, g->ntabs - 1); return;
    case AER_SET_KEY_SIDEBAR: side_toggle(g); return;
    case AER_SET_KEY_FOCUS_MODE: focus_mode_toggle(g); return;
    case AER_SET_KEY_SETTINGS: switch_tab(g, g->cur); return;
    case AER_SET_KEY_PALETTE: palette_open(g); return;
    case AER_SET_KEY_CLOSE: settings_close(g); return;
    case AER_SET_KEY_PASTE: aer_win_request_paste(g->win, AER_SEL_CLIPBOARD); return;
    case AER_SET_KEY_FONT_BIGGER: font_delta(g, 1); return;
    case AER_SET_KEY_FONT_SMALLER: font_delta(g, -1); return;
    case AER_SET_KEY_FONT_RESET: font_delta(g, 0); return;
    default: break;
    }
    sui_env e = settings_env(g);
    settings_do(g, sui_key(g->set, &e, ks, text, len, mods));
}

/* ---- context menu ---- */
enum menu_act { MA_NEW_TAB = 1, MA_MOVE_LEFT, MA_MOVE_RIGHT, MA_CLOSE_OTHERS, MA_CLOSE_TAB, MA_COPY, MA_PASTE,
                MA_SPLIT_RIGHT, MA_SPLIT_DOWN, MA_SPLIT_AUTO, MA_ZOOM, MA_FOCUS_MODE, MA_CLOSE_PANE,
                MA_ACTION /* palette: run the key action in .key */ };

static bool run_action(gui *g, pane *p, int id);

static void menu_add(gui *g, int act, int key, const char *label)
{
    if (g->menu.n < (int)(sizeof g->menu.it / sizeof g->menu.it[0]))
        g->menu.it[g->menu.n++] = (__typeof__(g->menu.it[0])){ (uint8_t)act, (int16_t)key, label };
}

/* First binding of a key setting, e.g. "ctrl+shift+t", or "" if none. */
static void key_hint(gui *g, int key, char *out, size_t cap)
{
    out[0] = 0;
    if (key < 0) return;
    const char *k = aer_cfg_s(&g->cfg, (size_t)key);
    size_t kl = k ? strcspn(k, " ") : 0;
    if (kl && kl < cap && strncmp(k, "none", kl) != 0) { memcpy(out, k, kl); out[kl] = 0; }
}

/* Size and place the menu at (x, y) device px, inside the window. */
static void menu_show(gui *g, int x, int y)
{
    const aer_metrics *m = aer_font_metrics(g->font);
    int pad = scaled(g, 12), wmax = 0;
    for (int i = 0; i < g->menu.n; i++) {
        char h[32];
        key_hint(g, g->menu.it[i].key, h, sizeof h);
        int w = (int)strlen(g->menu.it[i].label) * m->cw + (h[0] ? (int)strlen(h) * m->cw + 3 * m->cw : 0);
        if (w > wmax) wmax = w;
    }
    g->menu.w = wmax + 2 * pad;
    if (g->menu.w > g->dev_w) g->menu.w = g->dev_w;
    g->menu.ih = m->ch + scaled(g, 12);
    int h = g->menu.n * g->menu.ih + 2 * scaled(g, 4);
    g->menu.x = x + g->menu.w > g->dev_w ? g->dev_w - g->menu.w : x;
    g->menu.y = y + h > g->dev_h ? (y - h >= 0 ? y - h : 0) : y;
    if (g->menu.x < 0) g->menu.x = 0;
    g->menu.open = true;
    g->menu.armed = false;
    g->menu.palette = false;
    g->menu.sel = -1;
    g->menu.top = 0;
    g->menu.vis = g->menu.n;
    mark_title(g);
}

/* ---- command palette: every key action by name ---- */

static bool fuzzy_has(const char *label, const char *q, size_t qn, bool substring)
{
    if (!qn) return true;
    if (substring) {
        for (const char *s = label; *s; s++) {
            size_t i = 0;
            while (i < qn && s[i] && tolower((unsigned char)s[i]) == tolower((unsigned char)q[i])) i++;
            if (i == qn) return true;
        }
        return false;
    }
    size_t i = 0; /* subsequence */
    for (const char *s = label; *s && i < qn; s++)
        if (tolower((unsigned char)*s) == tolower((unsigned char)q[i])) i++;
    return i == qn;
}

/* Items matching the filter: substring matches first, then subsequence matches. */
static void palette_fill(gui *g)
{
    g->menu.n = 0;
    for (int pass = 0; pass < 2; pass++)
        for (size_t i = 0; i < aer_settings_count; i++) {
            if (strcmp(aer_settings[i].section, "keybindings") || i == AER_SET_KEY_PALETTE) continue;
            const char *lb = aer_settings[i].label;
            bool sub = fuzzy_has(lb, g->menu.q, g->menu.qn, true);
            if (pass == 0 ? sub : !sub && fuzzy_has(lb, g->menu.q, g->menu.qn, false)) menu_add(g, MA_ACTION, (int)i, lb);
        }
    g->menu.sel = g->menu.n ? 0 : -1;
    g->menu.top = 0;
    mark_bg(g); /* the list height changes: repaint what was under it */
    mark_title(g);
}

static void palette_open(gui *g)
{
    const aer_metrics *m = aer_font_metrics(g->font);
    menu_close(g);
    g->tab_drag = false;
    g->menu.qn = 0;
    g->menu.q[0] = 0;
    palette_fill(g); /* all actions: the width fits the longest */
    menu_show(g, 0, 0);
    int w = g->menu.w > scaled(g, 480) ? g->menu.w : scaled(g, 480);
    g->menu.w = w < g->dev_w ? w : g->dev_w;
    g->menu.x = (g->dev_w - g->menu.w) / 2;
    g->menu.y = g->bar_h + scaled(g, 12);
    int room = (g->dev_h - g->menu.y - scaled(g, 12)) / g->menu.ih - 1; /* minus the filter line */
    g->menu.vis = room < 12 ? (room > 1 ? room : 1) : 12;
    g->menu.palette = true;
    g->menu.sel = g->menu.n ? 0 : -1;
    (void)m;
}

static void palette_scroll(gui *g)
{
    if (g->menu.sel < g->menu.top) g->menu.top = g->menu.sel;
    if (g->menu.sel >= g->menu.top + g->menu.vis) g->menu.top = g->menu.sel - g->menu.vis + 1;
    if (g->menu.top < 0) g->menu.top = 0;
}

static void menu_close(gui *g)
{
    if (!g->menu.open) return;
    g->menu.open = false;
    mark_bg(g); /* repaint what was under it */
    mark_title(g);
}

static void menu_open_tab(gui *g, int i)
{
    g->tab_drag = false;
    switch_tab(g, i);
    g->menu.n = 0;
    menu_add(g, MA_NEW_TAB, AER_SET_KEY_NEW_TAB, "New tab");
    if (g->cur > 0) menu_add(g, MA_MOVE_LEFT, AER_SET_KEY_MOVE_TAB_LEFT, "Move left");
    if (g->cur + 1 < g->ntabs) menu_add(g, MA_MOVE_RIGHT, AER_SET_KEY_MOVE_TAB_RIGHT, "Move right");
    if (g->ntabs > 1) menu_add(g, MA_CLOSE_OTHERS, -1, "Close other tabs");
    menu_add(g, MA_CLOSE_TAB, -1, "Close tab");
    bar_geo b = bar_layout(g);
    menu_show(g, b.tab_x + i * b.tab_w, g->bar_h);
}

static void menu_open_pane(gui *g, int x, int y)
{
    g->tab_drag = false;
    pane *p = focused(g);
    if (!p) return;
    g->menu.n = 0;
    if (p->has_sel) menu_add(g, MA_COPY, AER_SET_KEY_COPY, "Copy");
    menu_add(g, MA_PASTE, AER_SET_KEY_PASTE, "Paste");
    menu_add(g, MA_SPLIT_RIGHT, AER_SET_KEY_SPLIT_RIGHT, "Split right");
    menu_add(g, MA_SPLIT_DOWN, AER_SET_KEY_SPLIT_DOWN, "Split down");
    menu_add(g, MA_SPLIT_AUTO, AER_SET_KEY_SPLIT_AUTO, "Split (auto-tile)");
    if (aer_layout_count(&cur_tab(g)->lay) > 1)
        menu_add(g, MA_ZOOM, AER_SET_KEY_ZOOM, cur_tab(g)->lay.zoomed >= 0 ? "Unzoom pane" : "Zoom pane");
    menu_add(g, MA_FOCUS_MODE, AER_SET_KEY_FOCUS_MODE, g->focus_mode ? "Leave focus mode" : "Focus mode");
    menu_add(g, MA_CLOSE_PANE, AER_SET_KEY_CLOSE, "Close pane");
    menu_show(g, x, y);
}

static void menu_run(gui *g, int i)
{
    if (i < 0 || i >= g->menu.n) return;
    int act = g->menu.it[i].act, key = g->menu.it[i].key;
    menu_close(g);
    if (act == MA_ACTION) {
        if (g->set_active && key != AER_SET_KEY_SETTINGS) switch_tab(g, g->cur); /* back to the panes */
        pane *fp = focused(g);
        if (fp) run_action(g, fp, key);
        return;
    }
    pane *p = focused(g);
    tab *t = cur_tab(g);
    switch (act) {
    case MA_NEW_TAB: new_tab(g); break;
    case MA_MOVE_LEFT: move_tab(g, g->cur - 1); break;
    case MA_MOVE_RIGHT: move_tab(g, g->cur + 1); break;
    case MA_CLOSE_OTHERS: /* close the tabs after, then before, the current one */
        while (g->ntabs > g->cur + 1) close_tab(g, g->ntabs - 1);
        while (g->cur > 0) close_tab(g, 0);
        break;
    case MA_CLOSE_TAB: close_tab(g, g->cur); break;
    case MA_COPY: if (p) copy_selection(p, AER_SEL_CLIPBOARD); break;
    case MA_PASTE: aer_win_request_paste(g->win, AER_SEL_CLIPBOARD); break;
    case MA_SPLIT_RIGHT: if (p) split(g, p, AER_SPLIT_H); break;
    case MA_SPLIT_DOWN: if (p) split(g, p, AER_SPLIT_V); break;
    case MA_SPLIT_AUTO: if (p) split(g, p, -1); break;
    case MA_ZOOM: aer_layout_toggle_zoom(&t->lay); place_tab(g); break;
    case MA_FOCUS_MODE: focus_mode_toggle(g); break;
    case MA_CLOSE_PANE: if (p) pane_remove(g, p); break;
    default: break;
    }
}

static int menu_index(gui *g, double lx, double ly)
{
    int x = (int)(lx * g->wst.scale), y = (int)(ly * g->wst.scale) - g->menu.y - scaled(g, 4);
    if (g->menu.palette) y -= g->menu.ih; /* the filter line */
    if (x < g->menu.x || x >= g->menu.x + g->menu.w || y < 0) return -1;
    int i = y / g->menu.ih;
    if (i >= g->menu.vis) return -1;
    i += g->menu.top;
    return i < g->menu.n ? i : -1;
}

/* While the menu is open it takes every pointer event: a press outside closes it. */
static void menu_pointer(gui *g, enum aer_ptr_ev ev, double x, double y, int button)
{
    int i = ev == AER_PTR_LEAVE ? -1 : menu_index(g, x, y);
    if (i != g->menu.sel && ev != AER_PTR_PRESS) { g->menu.sel = i; mark_title(g); }
    if (ev == AER_PTR_MOTION || ev == AER_PTR_ENTER) aer_win_set_pointer(g->win, AER_PTR_DEFAULT);
    if (ev == AER_PTR_PRESS) {
        if (i < 0) { menu_close(g); g->swallow_btn = button; return; } /* the release must not act */
        g->menu.armed = true;
    } else if (ev == AER_PTR_RELEASE && g->menu.armed && i >= 0 && button != AER_BTN_MIDDLE) {
        menu_run(g, i);
    }
}

static bool menu_key(gui *g, uint32_t ks, const char *text, size_t len)
{
    if (!g->menu.open) return false;
    int n = g->menu.n, s = g->menu.sel;
    if (g->menu.palette) {
        switch (ks) {
        case XKB_KEY_BackSpace:
            while (g->menu.qn > 0 && ((unsigned char)g->menu.q[g->menu.qn - 1] & 0xc0) == 0x80) g->menu.qn--;
            if (g->menu.qn > 0) g->menu.qn--;
            g->menu.q[g->menu.qn] = 0;
            palette_fill(g);
            return true;
        case XKB_KEY_Escape: case XKB_KEY_Down: case XKB_KEY_Up: case XKB_KEY_Tab: case XKB_KEY_ISO_Left_Tab:
        case XKB_KEY_Return: case XKB_KEY_KP_Enter: case XKB_KEY_Page_Up: case XKB_KEY_Page_Down:
            break;
        default:
            if (len && (unsigned char)text[0] >= 0x20 && text[0] != 0x7f && len < sizeof g->menu.q - g->menu.qn) {
                memcpy(g->menu.q + g->menu.qn, text, len);
                g->menu.qn += len;
                g->menu.q[g->menu.qn] = 0;
                palette_fill(g);
            }
            return true;
        }
        if (n == 0 && ks != XKB_KEY_Escape) return true;
        if (ks == XKB_KEY_Page_Up) { s = s - g->menu.vis < 0 ? 0 : s - g->menu.vis; goto moved; }
        if (ks == XKB_KEY_Page_Down) { s = s + g->menu.vis >= n ? n - 1 : s + g->menu.vis; goto moved; }
    } else {
        (void)text;
        (void)len;
    }
    switch (ks) {
    case XKB_KEY_Escape: menu_close(g); return true;
    case XKB_KEY_Down: case XKB_KEY_Tab: s = s < 0 ? 0 : (s + 1) % n; break;
    case XKB_KEY_Up: case XKB_KEY_ISO_Left_Tab: s = s <= 0 ? n - 1 : s - 1; break;
    case XKB_KEY_Home: s = 0; break;
    case XKB_KEY_End: s = n - 1; break;
    case XKB_KEY_Return: case XKB_KEY_KP_Enter: case XKB_KEY_space:
        if (s >= 0) menu_run(g, s);
        return true;
    default: return true; /* other keys are swallowed while the menu is open */
    }
moved:
    g->menu.sel = s;
    if (g->menu.palette) palette_scroll(g);
    mark_title(g);
    return true;
}

static void draw_menu(gui *g, aer_canvas *cv)
{
    const aer_metrics *m = aer_font_metrics(g->font);
    bool pal = g->menu.palette;
    int shown = g->menu.n < g->menu.vis ? g->menu.n : g->menu.vis;
    int rows = pal ? (shown > 0 ? shown : 1) + 1 : g->menu.n; /* the palette: a filter line, then results */
    int x = g->menu.x, y = g->menu.y, w = g->menu.w, v = scaled(g, 4), h = rows * g->menu.ih + 2 * v;
    int r = scaled(g, 8), hair = scaled(g, 1) > 1 ? scaled(g, 1) : 1, pad = scaled(g, 12);
    aer_fill_rounded(cv, x, y, w, h, r, g->pal.border, 255);
    aer_fill_rounded(cv, x + hair, y + hair, w - 2 * hair, h - 2 * hair, r - hair, g->pal.surface_raised, 255);
    if (pal) {
        int base = y + v + (g->menu.ih - m->ch) / 2 + m->ascent;
        int tw = draw_text(g, cv, x + pad, base, g->menu.qn ? g->menu.q : "", g->pal.text, w - 2 * pad - m->cw);
        if (!g->menu.qn) draw_text(g, cv, x + pad + m->cw, base, "Run an action", g->pal.text_muted, w - 2 * pad - m->cw);
        aer_fill(cv, x + pad + tw, y + v + (g->menu.ih - m->ch) / 2, m->line, m->ch, g->pal.accent, 255); /* caret */
        aer_fill(cv, x + hair, y + v + g->menu.ih - hair, w - 2 * hair, hair, g->pal.border, 255);
        if (!g->menu.n) draw_text(g, cv, x + pad, base + g->menu.ih, "No matching action", g->pal.text_muted, w - 2 * pad);
    }
    for (int i = pal ? g->menu.top : 0; i < g->menu.n && i < (pal ? g->menu.top + g->menu.vis : g->menu.n); i++) {
        int iy = y + v + (pal ? i - g->menu.top + 1 : i) * g->menu.ih;
        if (i == g->menu.sel)
            aer_fill_rounded(cv, x + v, iy, w - 2 * v, g->menu.ih, scaled(g, 6), g->pal.selection, 255);
        int base = iy + (g->menu.ih - m->ch) / 2 + m->ascent;
        char hint[32];
        key_hint(g, g->menu.it[i].key, hint, sizeof hint);
        int hw = (int)strlen(hint) * m->cw;
        if (hint[0]) draw_text(g, cv, x + w - pad - hw, base, hint, g->pal.text_muted, hw);
        draw_text_fit(g, cv, x + pad, base, g->menu.it[i].label, g->pal.text, w - 2 * pad - (hint[0] ? hw + m->cw : 0));
    }
    aer_win_damage(g->win, x, y, w, h);
}

static void bar_click(gui *g, int hit, int button)
{
    if (hit >= HIT_TAB) { /* close glyph (left button) or middle click anywhere on a tab closes it */
        int i = hit >= HIT_TAB_CLOSE ? hit - HIT_TAB_CLOSE : hit - HIT_TAB;
        bool close = hit >= HIT_TAB_CLOSE ? button == AER_BTN_LEFT || button == AER_BTN_MIDDLE : button == AER_BTN_MIDDLE;
        if (i == g->ntabs) { /* the Settings tab */
            if (close) settings_close(g);
            else if (button == AER_BTN_LEFT) settings_show(g);
        } else if (close) close_tab(g, i);
        else if (button == AER_BTN_LEFT) switch_tab(g, i);
        return;
    }
    if (button != AER_BTN_LEFT) return;
    if (hit == HIT_NEW) new_tab(g);
    else if (hit == HIT_SETTINGS) { if (g->set_active) switch_tab(g, g->cur); else settings_show(g); }
    else if (hit == HIT_MENU) side_toggle(g);
    else if (hit == HIT_MIN) aer_win_minimize(g->win);
    else if (hit == HIT_MAX) aer_win_toggle_maximize(g->win);
    else if (hit == HIT_CLOSE) g->quit = true;
}

static void on_pointer(void *ud, enum aer_ptr_ev ev, double x, double y, int button, unsigned mods)
{
    gui *g = ud;
    if (!g->font || !g->ntabs) return;
    if (ev == AER_PTR_RELEASE && g->swallow_btn && button == g->swallow_btn) { g->swallow_btn = 0; return; }
    if (g->menu.open) { menu_pointer(g, ev, x, y, button); return; }
    unsigned edge = edge_at(g, x, y);
    bool in_bar = !edge && y * g->wst.scale < g->bar_h;
    bool in_side = g->side_w && !edge && !in_bar && x * g->wst.scale >= g->dev_w - g->side_w;
    if ((ev == AER_PTR_RELEASE || ev == AER_PTR_MOTION) && (g->ptr_pane || g->drag_node >= 0)) {
        edge = 0; in_bar = in_side = false; /* press began in a pane or on a divider: finish there */
    }
    int hit = ev == AER_PTR_LEAVE ? HIT_NONE : in_bar ? bar_hit(g, x, y) : in_side ? side_hit(g, x, y) : HIT_NONE;
    if (g->tab_drag) { /* a tab pressed on the strip follows the pointer along it */
        if (ev == AER_PTR_MOTION) {
            bar_geo b = bar_layout(g);
            int x0 = (int)(x * g->wst.scale) - b.tab_x;
            int to = x0 < 0 ? 0 : x0 / (b.tab_w > 0 ? b.tab_w : 1);
            move_tab(g, to >= g->ntabs ? g->ntabs - 1 : to);
            return;
        }
        if (ev == AER_PTR_RELEASE || ev == AER_PTR_LEAVE) {
            g->tab_drag = false;
            g->hover = hit; /* the pointer is over a different tab now */
            mark_title(g);
            return;
        }
    }
    if (hit != g->hover) { g->hover = hit; mark_title(g); }
    if (g->set_active && !in_bar && !in_side && !edge) { /* the Settings page */
        double sc0 = g->wst.scale;
        int sev = ev == AER_PTR_MOTION || ev == AER_PTR_ENTER ? 0 : ev == AER_PTR_PRESS ? 1 : ev == AER_PTR_RELEASE ? 2 : 3;
        if (sev == 0) aer_win_set_pointer(g->win, AER_PTR_DEFAULT);
        sui_env e = settings_env(g);
        settings_do(g, sui_pointer(g->set, &e, content_area(g), sev, (int)(x * sc0), (int)(y * sc0), button));
        return;
    }
    pane *under = in_bar || edge || in_side ? NULL : pane_at(g, x, y);
    pane *p = g->ptr_pane ? g->ptr_pane : under;

    /* Dividers between panes: drag with the left button to resize. */
    double sc = g->wst.scale;
    if (g->drag_node >= 0) {
        if (ev == AER_PTR_MOTION &&
            aer_layout_drag(&cur_tab(g)->lay, content_area(g), g->gap, g->drag_node, (int)(x * sc), (int)(y * sc)))
            place_tab(g);
        if (ev == AER_PTR_RELEASE) g->drag_node = -1;
        return;
    }
    int div = in_bar || edge || in_side || g->ptr_pane || ev == AER_PTR_LEAVE ? -1
              : aer_layout_divider_at(&cur_tab(g)->lay, content_area(g), g->gap, (int)(x * sc), (int)(y * sc), scaled(g, 3));
    if (div >= 0) {
        if (ev == AER_PTR_PRESS && button == AER_BTN_LEFT) g->drag_node = div;
        else aer_win_set_pointer(g->win, cur_tab(g)->lay.n[div].split == AER_SPLIT_H ? AER_PTR_RESIZE_E : AER_PTR_RESIZE_S);
        return;
    }

    if (ev == AER_PTR_MOTION || ev == AER_PTR_ENTER) {
        static const enum aer_ptr_shape shapes[16] = {
            [AER_EDGE_TOP] = AER_PTR_RESIZE_N, [AER_EDGE_BOTTOM] = AER_PTR_RESIZE_S,
            [AER_EDGE_LEFT] = AER_PTR_RESIZE_W, [AER_EDGE_RIGHT] = AER_PTR_RESIZE_E,
            [AER_EDGE_TOP | AER_EDGE_LEFT] = AER_PTR_RESIZE_NW, [AER_EDGE_TOP | AER_EDGE_RIGHT] = AER_PTR_RESIZE_NE,
            [AER_EDGE_BOTTOM | AER_EDGE_LEFT] = AER_PTR_RESIZE_SW, [AER_EDGE_BOTTOM | AER_EDGE_RIGHT] = AER_PTR_RESIZE_SE,
        };
        aer_win_set_pointer(g->win, edge ? shapes[edge] : in_bar || in_side ? AER_PTR_DEFAULT : AER_PTR_TEXT);
        if (!p) return;
        if (ev == AER_PTR_MOTION && mouse_report(p, ev, x, y, 0, mods, edge || in_bar)) return;
        if (p->selecting && ev == AER_PTR_MOTION) {
            sel_pt c = cell_at(p, x, y);
            if (c.x != p->sel_b.x || c.line != p->sel_b.line) { p->sel_b = c; p->has_sel = true; mark_pane(p); }
        }
        return;
    }
    if (ev == AER_PTR_LEAVE) return;
    if (ev == AER_PTR_PRESS && button == AER_BTN_LEFT && edge) { aer_win_begin_resize(g->win, edge); return; }
    if (in_side) {
        if (ev == AER_PTR_RELEASE && button == AER_BTN_LEFT && hit >= HIT_SIDE) side_action(g, hit - HIT_SIDE);
        else if (ev == AER_PTR_RELEASE && button == AER_BTN_LEFT && hit >= HIT_TILE && hit < HIT_TILE + 4) {
            arrange(g, hit - HIT_TILE);
            mark_title(g);
        }
        return;
    }
    if (in_bar) {
        if (ev == AER_PTR_PRESS && button == AER_BTN_LEFT && hit == HIT_NONE) {
            double t = now_ms();
            bool dbl = t - g->click_time < 400;
            g->click_time = t;
            if (dbl) aer_win_toggle_maximize(g->win);
            else aer_win_begin_move(g->win);
        } else if (ev == AER_PTR_PRESS && hit >= HIT_TAB && button == AER_BTN_RIGHT) {
            int i = hit >= HIT_TAB_CLOSE ? hit - HIT_TAB_CLOSE : hit - HIT_TAB;
            if (i < g->ntabs) menu_open_tab(g, i);
        } else if (ev == AER_PTR_PRESS && hit >= HIT_TAB && hit < HIT_TAB_CLOSE && button == AER_BTN_LEFT) {
            bar_click(g, hit, button); /* tabs switch on press; dragging then reorders */
            g->tab_drag = g->ntabs > 1 && hit - HIT_TAB < g->ntabs;
        } else if (ev == AER_PTR_RELEASE && hit != HIT_NONE && !(hit >= HIT_TAB && hit < HIT_TAB_CLOSE && button == AER_BTN_LEFT)) {
            bar_click(g, hit, button);
        }
        return;
    }
    if (!p) return;
    if (ev == AER_PTR_PRESS && p != focused(g)) { /* click focuses a pane */
        pane *old = focused(g);
        aer_layout_focus_pane(&cur_tab(g)->lay, p->id);
        focus_changed(g, old);
    }
    if (ev == AER_PTR_PRESS) g->ptr_pane = p;
    if (mouse_report(p, ev, x, y, button, mods, false)) {
        if (ev == AER_PTR_RELEASE && !p->mouse_held && !p->selecting) g->ptr_pane = NULL;
        return;
    }
    if (ev == AER_PTR_PRESS && button == AER_BTN_RIGHT) { /* pane menu at the pointer */
        g->ptr_pane = NULL;
        menu_open_pane(g, (int)(x * g->wst.scale), (int)(y * g->wst.scale));
        return;
    }
    if (ev == AER_PTR_PRESS && button == AER_BTN_LEFT) {
        double t = now_ms();
        g->click_count = t - g->click_time < 400 ? g->click_count + 1 : 1;
        g->click_time = t;
        sel_pt c = cell_at(p, x, y);
        if (g->click_count == 2) {
            select_word(p, c.x, c.line);
            p->selecting = false;
            if (p->has_sel) copy_selection(p, AER_SEL_PRIMARY);
        } else if (g->click_count >= 3) {
            p->sel_a = (sel_pt){ 0, c.line };
            p->sel_b = (sel_pt){ p->cols, c.line };
            p->has_sel = true;
            p->selecting = false;
            copy_selection(p, AER_SEL_PRIMARY);
        } else {
            p->sel_a = p->sel_b = c;
            p->has_sel = false;
            p->selecting = true;
        }
        mark_pane(p);
    } else if (ev == AER_PTR_RELEASE && button == AER_BTN_LEFT) {
        if (p->selecting && p->has_sel) copy_selection(p, AER_SEL_PRIMARY); /* select to copy */
        p->selecting = false;
    } else if (ev == AER_PTR_PRESS && button == AER_BTN_MIDDLE) {
        aer_win_request_paste(g->win, AER_SEL_PRIMARY);
    }
    if (ev == AER_PTR_RELEASE && !p->selecting && !p->mouse_held) g->ptr_pane = NULL;
}

static void on_scroll(void *ud, double x, double y, double lines, unsigned mods)
{
    gui *g = ud;
    if (!g->font || !g->ntabs) return;
    if (g->set_active) {
        sui_env e = settings_env(g);
        settings_do(g, sui_scroll(g->set, &e, content_area(g), lines));
        return;
    }
    pane *p = pane_at(g, x, y);
    if (!p) return;
    p->scroll_acc += lines;
    int n = (int)p->scroll_acc;
    if (!n) return;
    p->scroll_acc -= n;
    uint32_t modes = aer_term_modes(p->s.term);
    if ((modes & AER_MODE_MOUSE_TRACKING) && !(mods & AER_MOD_SHIFT) && !p->view_off) {
        /* Wheel as buttons 4 (up) / 5 (down), one report per line. */
        for (int i = 0; i < abs(n); i++) mouse_report(p, AER_PTR_PRESS, x, y, n < 0 ? 4 : 5, mods, false);
        p->mouse_held &= ~(1u << 4 | 1u << 5); /* wheel buttons have no release */
        return;
    }
    if ((modes & (AER_MODE_ALT_SCREEN | AER_MODE_ALT_SCROLL)) == (AER_MODE_ALT_SCREEN | AER_MODE_ALT_SCROLL)) {
        /* Alternate-scroll: wheel becomes arrow keys in full-screen apps (less, vim). */
        char out[16];
        uint32_t ks = n < 0 ? XKB_KEY_Up : XKB_KEY_Down;
        size_t len = aer_key_encode(ks, "", 0, 0, modes, out, sizeof out);
        for (int i = 0; i < abs(n) * 3; i++) send_bytes(p, out, len);
    } else {
        set_view(p, p->view_off - n * 3);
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
 * on_key, one every 120 ms after the first frame; "@ms" waits; "mv:X,Y", "dn:X,Y", "up:X,Y"
 * (left button) and "mid:X,Y" (middle click) replay pointer events at logical coordinates;
 * "pre:TEXT" / "cm:TEXT" replay an input-method composition / commit ("pre:" clears).
 * Off unless the variable is set. */
static void keys_arm(gui *g, long ms)
{
    struct itimerspec its = { .it_value = { ms / 1000, (ms % 1000) * 1000000L } };
    timerfd_settime(g->keys_fd, 0, &its, NULL);
}

static void on_pointer(void *ud, enum aer_ptr_ev ev, double x, double y, int button, unsigned mods);
static void on_ime_commit(void *ud, const char *text, size_t len);
static void on_ime_preedit(void *ud, const char *text, size_t len, int cursor);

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
    if (!strncmp(tok, "pre:", 4) || !strncmp(tok, "cm:", 3)) {
        bool pre = tok[0] == 'p';
        const char *t = tok + (pre ? 4 : 3);
        if (pre) on_ime_preedit(g, t, strlen(t), (int)strlen(t));
        else on_ime_commit(g, t, strlen(t));
        if (g->keys_next) keys_arm(g, 120);
        return;
    }
    double px, py;
    char kind[4];
    if (sscanf(tok, "%3[a-z]:%lf,%lf", kind, &px, &py) == 3) { /* pointer, logical px */
        if (!strcmp(kind, "mv")) on_pointer(g, AER_PTR_MOTION, px, py, 0, 0);
        else if (!strcmp(kind, "dn")) on_pointer(g, AER_PTR_PRESS, px, py, AER_BTN_LEFT, 0);
        else if (!strcmp(kind, "up")) on_pointer(g, AER_PTR_RELEASE, px, py, AER_BTN_LEFT, 0);
        else if (!strcmp(kind, "rt")) {
            on_pointer(g, AER_PTR_PRESS, px, py, AER_BTN_RIGHT, 0);
            on_pointer(g, AER_PTR_RELEASE, px, py, AER_BTN_RIGHT, 0);
        } else if (!strcmp(kind, "mid")) {
            on_pointer(g, AER_PTR_PRESS, px, py, AER_BTN_MIDDLE, 0);
            on_pointer(g, AER_PTR_RELEASE, px, py, AER_BTN_MIDDLE, 0);
        }
        if (g->keys_next) keys_arm(g, 120);
        return;
    }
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
    if (ks != XKB_KEY_NoSymbol) {
        uint32_t lc = xkb_keysym_to_utf32(xkb_keysym_to_lower(ks));
        aer_key_event kev = { ks, text, (size_t)tl, mods, lc >= 0x20 ? lc : 0, 0, 0, AER_KEY_PRESS };
        on_key(g, &kev);
    }
    if (g->keys_next) keys_arm(g, 120);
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
    pane *p = focused(g);
    if (p) mark_row(p, p->last_cur.y);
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
            for (int i = 0; i < MAX_PANES; i++)
                if (g->panes[i] && !g->panes[i]->s.exited && aer_pty_reap(&g->panes[i]->s.pty) == 1) g->panes[i]->s.exited = true;
            for (size_t i = 0; i < sizeof g->orphans / sizeof g->orphans[0]; i++)
                if (g->orphans[i] > 0 && waitpid(g->orphans[i], NULL, WNOHANG) != 0) g->orphans[i] = 0;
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
    g->sfd = g->ino = g->blink_fd = g->sync_fd = g->keys_fd = g->drag_node = g->dbus_fd = -1;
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

    /* Startup is ordered so waits overlap work: the shell starts first (100x30 until the window
     * is configured); the window requests are sent without waiting for the compositor's
     * configure; font discovery (fontconfig, ~15-20 ms) runs while the compositor prepares that
     * configure; the event loop then receives it. */
    new_tab(g);
    if (!g->ntabs) return 1;
    trace("session started");

    aer_win_handler hd = { g, on_configure, on_close, on_key, on_focus, on_pointer, on_scroll,
                          on_frame, on_paste, on_watch, on_ime_commit, on_ime_preedit };
    g->win = aer_win_open(&hd, "dev.aer.terminal", "aer", 800, 600, aer_cfg_n(&g->cfg, AER_SET_OPACITY) < 1.0);
    if (!g->win) { fprintf(stderr, "aer: cannot connect to a Wayland compositor\n"); aer_session_stop(&focused(g)->s); return 1; }
    trace("window requested");

    /* Initial geometry from 1x metrics: 100x30 cells. */
    if (!open_font(g, 1.0)) { aer_session_stop(&focused(g)->s); aer_win_destroy(g->win); return 1; }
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
            if (open_font(g, g->font_scale)) layout(g);
        }
        if (g->want_draw) render(g);
        if (aer_win_prepare(g->win) < 0) break;
        wl_readable = false;
        if (aer_loop_run_once(&g->loop, -1) < 0) { aer_win_dispatch(g->win, false); break; }
        if (aer_win_dispatch(g->win, wl_readable) < 0) break;
        reap_panes(g);
    }

    if (trace_on > 0) print_stats();
    for (int i = 0; i < MAX_PANES; i++) { /* SIGHUP to shells still running */
        pane *p = g->panes[i];
        if (!p) continue;
        aer_session_stop(&p->s);
        pane_free(p);
    }
    waitpid(-1, NULL, WNOHANG);
    aer_win_destroy(g->win);
    aer_font_close(g->font);
    free(g->icon_px);
    sui_free(g->set);
    aer_config_free(&g->cfg);
    if (g->ino >= 0) close(g->ino);
    close(g->sfd);
    close(g->blink_fd);
    if (g->sync_fd >= 0) close(g->sync_fd);
    if (g->keys_fd >= 0) close(g->keys_fd);
    aer_dbus_free(g->dbus); /* closes its socket */
    aer_loop_fini(&g->loop);
    int st = g->exit_status;
    return g->any_exited && WIFEXITED(st) ? WEXITSTATUS(st) : 0;
}
