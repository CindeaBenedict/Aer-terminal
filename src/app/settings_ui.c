/* Settings page (see settings_ui.h). Layout, hit-testing and keyboard focus are derived from one
 * row list (build_rows), so drawing and input cannot disagree. Nothing here runs unless the
 * Settings tab is open. */
#include "settings_ui.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include "aer/term.h"
#include "input.h"
#include "keymap.h"

#define QMAX 64      /* search query bytes */
#define EMAX 1024    /* edit buffer bytes (largest STR setting is 1024) */
#define RMAX 128     /* rows: settings + headings */

enum row_kind { R_HEAD, R_SET, R_ABOUT };
typedef struct row { uint8_t kind; uint8_t page; int16_t idx; int y, h; } row;

/* Interactive targets inside the page. */
enum { T_NONE, T_NAV, T_SEARCH, T_ROW, T_CTRL, T_RESET_ROW, T_DEC, T_INC, T_SEG, T_OPEN, T_RELOAD, T_RESET_ALL };
typedef struct target { int kind, a, b; } target;

struct sui {
    enum sui_page page;
    char q[QMAX];            /* search query; non-empty = results across pages */
    size_t qlen;
    bool search_focus;
    int focus;               /* focused setting row (index into rows) or -1 */
    int edit;                /* setting idx being edited as text, or -1 */
    char ebuf[EMAX];
    size_t elen;
    int scroll;              /* device px */
    target hover, press;
    bool confirm_reset;      /* "Reset all" armed: the next activation resets */
    char status[160];
    bool status_err;
    row rows[RMAX];
    int nrows, content_h;
};

/* ---- schema mapping ---- */

enum sui_page sui_page_of(size_t idx)
{
    const char *sec = aer_settings[idx].section;
    if (!strcmp(sec, "keybindings")) return SUI_KEYBINDINGS;
    switch (idx) {
    case AER_SET_THEME: case AER_SET_OPACITY: case AER_SET_PADDING:
    case AER_SET_CURSOR_STYLE: case AER_SET_CURSOR_BLINK: return SUI_APPEARANCE;
    case AER_SET_FONT_FAMILY: case AER_SET_FONT_SIZE: return SUI_TYPOGRAPHY;
    case AER_SET_SCROLLBACK_MIB: return SUI_PERFORMANCE;
    case AER_SET_CLIPBOARD_WRITE: case AER_SET_NOTIFICATIONS: return SUI_PRIVACY;
    default: return SUI_GENERAL;
    }
}

static const char *const page_names[SUI_NPAGES] = { "General", "Appearance", "Typography", "Keybindings",
                                                    "Performance", "Privacy", "About" };
const char *sui_page_name(enum sui_page p) { return p < SUI_NPAGES ? page_names[p] : ""; }

static const char *const page_notes[SUI_NPAGES] = {
    "Sessions and the terminal type.",
    "Theme, cursor and spacing. Changes apply as you make them.",
    "The terminal face. Interface text uses the same face.",
    "Space-separated chords, e.g. \"ctrl+shift+c ctrl+Insert\"; \"none\" disables an action.",
    "Memory budgets. History is the largest memory user of a session.",
    "What programs running in the terminal may do.",
    "",
};

sui *sui_new(void)
{
    sui *s = calloc(1, sizeof *s);
    if (s) { s->focus = -1; s->edit = -1; }
    return s;
}

void sui_free(sui *s) { free(s); }
enum sui_page sui_current_page(const sui *s) { return s->page; }
const char *sui_status(const sui *s) { return s->status; }

static int sc(const sui_env *e, int v) { int r = (int)(v * e->scale + 0.5); return r < 1 && v > 0 ? 1 : r; }

static bool ci_contains(const char *hay, const char *needle)
{
    if (!*needle) return true;
    for (; *hay; hay++) {
        size_t i = 0;
        while (needle[i] && hay[i] && tolower((unsigned char)hay[i]) == tolower((unsigned char)needle[i])) i++;
        if (!needle[i]) return true;
    }
    return false;
}

static bool matches(const sui *s, size_t idx)
{
    const aer_setting_def *d = &aer_settings[idx];
    return ci_contains(d->label, s->q) || ci_contains(d->help, s->q) || ci_contains(d->key, s->q) ||
           ci_contains(page_names[sui_page_of(idx)], s->q);
}

/* ---- geometry ---- */

typedef struct geo {
    int cw, ch;
    int nav_x, nav_w, page_x, page_w, top;
    int row_h, head_h;
    bool stack;        /* narrow page: each row's control sits under its label */
    aer_rect act[3];   /* header actions in page coordinates (y before scrolling) */
} geo;

static const char *const act_label[3] = { "Open config file", "Reload", "Reset all" };

/* Responsive: wide windows put the nav at 216, page actions beside the first heading and controls
 * right of their labels. Narrow ones shrink the nav to its longest page name, put the actions on
 * their own (wrapping) line and stack controls under labels. Drawing and hit-testing both use this. */
static geo geom(const sui_env *e, aer_rect a)
{
    geo g = { 0 };
    const aer_metrics *m = e->font ? aer_font_metrics(e->font) : NULL;
    g.cw = m ? m->cw : 8;
    g.ch = m ? m->ch : 16;
    bool narrow = a.w < sc(e, 760);
    int margin = narrow ? sc(e, 20) : sc(e, 40);
    g.nav_x = a.x;
    g.nav_w = narrow ? 11 * g.cw + sc(e, 34) : sc(e, 216);
    if (g.nav_w > a.w / 3) g.nav_w = a.w / 3;
    g.page_x = a.x + g.nav_w + margin;
    g.page_w = a.x + a.w - g.page_x - margin;
    if (g.page_w > sc(e, 820)) g.page_w = sc(e, 820);
    if (g.page_w < 10 * g.cw) g.page_w = 10 * g.cw;
    g.top = a.y + sc(e, 28);
    int chh = g.ch + sc(e, 12), gap = sc(e, 8), aw[3], all = 2 * gap;
    for (int k = 0; k < 3; k++) all += aw[k] = ((int)strlen(act_label[k]) + 2) * g.cw;
    if (g.page_w >= 12 * g.cw + sc(e, 24) + all) { /* beside the heading, right-aligned */
        int x = g.page_x + g.page_w;
        for (int k = 2; k >= 0; k--) {
            x -= aw[k];
            g.act[k] = (aer_rect){ x, g.top, aw[k], chh };
            x -= gap;
        }
    } else { /* own line above the heading, wrapping */
        int x = g.page_x, y = g.top;
        for (int k = 0; k < 3; k++) {
            if (x > g.page_x && x + aw[k] > g.page_x + g.page_w) { x = g.page_x; y += chh + gap; }
            g.act[k] = (aer_rect){ x, y, aw[k], chh };
            x += aw[k] + gap;
        }
        g.top = y + chh + sc(e, 24);
    }
    g.stack = g.page_w < 52 * g.cw;
    g.row_h = 2 * g.ch + sc(e, 22) + (g.stack ? chh + sc(e, 10) : 0);
    g.head_h = 2 * g.ch + sc(e, 36);
    return g;
}

/* Rows of the current view, laid out from y = 0 (page coordinates, before scrolling). */
static void build_rows(sui *s, const sui_env *e, const geo *g)
{
    (void)e;
    int n = 0, y = 0;
    bool searching = s->qlen > 0;
    for (int p = 0; p < SUI_NPAGES - 1; p++) {
        if (!searching && p != (int)s->page) continue;
        bool head = false;
        for (size_t i = 0; i < aer_settings_count && n < RMAX - 1; i++) {
            if ((int)sui_page_of(i) != p || (searching && !matches(s, i))) continue;
            if (!head) { /* search results: no page note, and air above every group but the first */
                if (searching && y) y += g->ch;
                int hh = searching ? g->head_h - g->ch : g->head_h;
                s->rows[n++] = (row){ R_HEAD, (uint8_t)p, -1, y, hh };
                y += hh;
                head = true;
            }
            s->rows[n++] = (row){ R_SET, (uint8_t)p, (int16_t)i, y, g->row_h };
            y += g->row_h;
        }
    }
    if (!searching && s->page == SUI_ABOUT) {
        s->rows[n++] = (row){ R_HEAD, SUI_ABOUT, -1, y, g->head_h };
        y += g->head_h;
        s->rows[n++] = (row){ R_ABOUT, SUI_ABOUT, -1, y, 10 * g->ch };
        y += 10 * g->ch;
    }
    s->nrows = n;
    s->content_h = y;
    if (s->focus >= n || (s->focus >= 0 && s->rows[s->focus].kind != R_SET)) s->focus = -1;
}

/* ---- control geometry (relative to the row's right edge) ---- */

static int seg_w(const geo *g, const char *c) { return ((int)strlen(c) + 2) * g->cw; }

static int ctrl_w(const sui_env *e, const geo *g, size_t idx)
{
    const aer_setting_def *d = &aer_settings[idx];
    switch (d->type) {
    case AER_CFG_BOOL: return sc(e, 40);
    case AER_CFG_ENUM: {
        int w = 0;
        for (const char *const *c = d->choices; *c; c++) w += seg_w(g, *c);
        return w;
    }
    case AER_CFG_INT: case AER_CFG_NUM: return 2 * g->ch + 8 * g->cw + 2 * sc(e, 6);
    default: {
        int w = g->page_w * 2 / 5;
        return w < 16 * g->cw ? 16 * g->cw : w;
    }
    }
}

/* Where a row's control and its "Reset" link go. Stacked: control under the label at the left,
 * Reset right of it; otherwise control at the right edge, Reset left of it. */
typedef struct cgeo { int cx, cy, cw, chh, rx, lw; } cgeo;

static cgeo ctrl_geo(const sui_env *e, const geo *g, size_t idx, int ry, int rh, bool def)
{
    cgeo c;
    int reset_w = 7 * g->cw + sc(e, 12);
    c.chh = g->ch + sc(e, 12);
    c.cw = ctrl_w(e, g, idx);
    if (g->stack) {
        int maxw = g->page_w - reset_w;
        if (aer_settings[idx].type == AER_CFG_STR || aer_settings[idx].type == AER_CFG_KEYS || c.cw > maxw) c.cw = maxw;
        c.cx = g->page_x;
        c.cy = ry + sc(e, 9) + 2 * g->ch + sc(e, 10);
        c.rx = c.cx + c.cw + sc(e, 6);
        c.lw = g->page_w;
    } else {
        c.cx = g->page_x + g->page_w - c.cw;
        c.cy = ry + (rh - c.chh) / 2;
        c.rx = c.cx - reset_w;
        c.lw = c.cx - g->page_x - sc(e, 16) - (def ? 0 : reset_w);
    }
    return c;
}

/* ---- config writes ---- */

static void set_status(sui *s, bool err, const char *msg)
{
    snprintf(s->status, sizeof s->status, "%s", msg);
    s->status_err = err;
}

/* Keymap problems (unknown key names, chords bound twice) of a config: count and the last message. */
typedef struct kprob { int n; char msg[160]; } kprob;
static void kprob_add(void *ctx, unsigned line, const char *msg)
{
    (void)line;
    kprob *k = ctx;
    k->n++;
    snprintf(k->msg, sizeof k->msg, "%s", msg);
}

static int key_problems(const aer_config *c, char *msg, size_t cap)
{
    static aer_keymap km; /* large; only used from the UI thread */
    kprob k = { 0, "" };
    aer_keymap_build(&km, c, kprob_add, &k);
    if (msg) snprintf(msg, cap, "%s", k.msg);
    return k.n;
}

/* Load the file, change one setting (text == NULL: reset to default), save. */
static int write_setting(sui *s, const sui_env *e, size_t idx, const char *text)
{
    aer_config c;
    if (aer_config_init(&c) < 0) { set_status(s, true, "Out of memory."); return SUI_REDRAW; }
    if (aer_config_load(&c, e->cfg_path, NULL, NULL) < 0) {
        aer_config_free(&c);
        set_status(s, true, "Could not read the config file.");
        return SUI_REDRAW;
    }
    char err[160] = "";
    int before = aer_settings[idx].type == AER_CFG_KEYS ? key_problems(&c, NULL, 0) : 0;
    if (text) {
        int r = aer_config_set(&c, idx, text, err, sizeof err);
        if (r == 0 && aer_settings[idx].type == AER_CFG_KEYS && key_problems(&c, err, sizeof err) > before)
            r = -1; /* a binding that would not work, or would take a chord from another action */
        if (r < 0) {
            aer_config_free(&c);
            const char *why = strstr(err, ": "); /* keymap messages start with "keybindings.<key>: " */
            char msg[sizeof s->status];
            snprintf(msg, sizeof msg, "%.40s: %.110s", aer_settings[idx].label, why ? why + 2 : err[0] ? err : "invalid value");
            set_status(s, true, msg);
            return SUI_REDRAW;
        }
    } else {
        aer_config_reset(&c, idx);
    }
    int r = aer_config_save(&c, e->cfg_path);
    aer_config_free(&c);
    if (r < 0) { set_status(s, true, "Could not write the config file."); return SUI_REDRAW; }
    set_status(s, false, "");
    return SUI_CHANGED;
}

static int reset_all(sui *s, const sui_env *e)
{
    aer_config c;
    if (aer_config_init(&c) < 0) return SUI_REDRAW;
    if (aer_config_load(&c, e->cfg_path, NULL, NULL) < 0) { aer_config_free(&c); return SUI_REDRAW; }
    for (size_t i = 0; i < aer_settings_count; i++) aer_config_reset(&c, i);
    int r = aer_config_save(&c, e->cfg_path);
    aer_config_free(&c);
    s->confirm_reset = false;
    if (r < 0) { set_status(s, true, "Could not write the config file."); return SUI_REDRAW; }
    set_status(s, false, "All settings were reset to their defaults.");
    return SUI_CHANGED;
}

/* "Default" means not set in the config file: Reset removes the line, so the default applies. */
static bool is_default(const sui_env *e, size_t idx) { return !e->cfg->set[idx]; }

/* Change a non-text setting by one step (dir -1/+1), or toggle/select. */
static int step(sui *s, const sui_env *e, size_t idx, int dir, int seg)
{
    const aer_setting_def *d = &aer_settings[idx];
    char buf[64];
    switch (d->type) {
    case AER_CFG_BOOL:
        return write_setting(s, e, idx, aer_cfg_b(e->cfg, idx) ? "false" : "true");
    case AER_CFG_ENUM: {
        int n = 0;
        while (d->choices[n]) n++;
        int v = seg >= 0 ? seg : (aer_cfg_e(e->cfg, idx) + dir + n) % n;
        if (v == aer_cfg_e(e->cfg, idx)) return SUI_NONE;
        return write_setting(s, e, idx, d->choices[v]);
    }
    case AER_CFG_INT: {
        int64_t v = aer_cfg_i(e->cfg, idx) + dir;
        if (v < (int64_t)d->min || v > (int64_t)d->max) return SUI_NONE;
        snprintf(buf, sizeof buf, "%lld", (long long)v);
        return write_setting(s, e, idx, buf);
    }
    case AER_CFG_NUM: {
        double st = d->max - d->min <= 2 ? 0.05 : 0.5, v = aer_cfg_n(e->cfg, idx) + dir * st;
        v = (double)(long long)(v / st + (v >= 0 ? 0.5 : -0.5)) * st; /* stay on the step grid */
        if (v < d->min - 1e-9 || v > d->max + 1e-9) return SUI_NONE;
        snprintf(buf, sizeof buf, "%.2f", v);
        return write_setting(s, e, idx, buf);
    }
    default: return SUI_NONE;
    }
}

static void begin_edit(sui *s, const sui_env *e, size_t idx)
{
    s->edit = (int)idx;
    s->elen = aer_config_format(e->cfg, idx, s->ebuf, sizeof s->ebuf);
    s->search_focus = false;
    set_status(s, false, "");
}

/* Write the field. On a validation error the field stays open (with the message) so nothing typed
 * is lost silently. */
static int commit_edit(sui *s, const sui_env *e)
{
    int idx = s->edit;
    s->edit = -1;
    if (idx < 0) return SUI_REDRAW;
    s->ebuf[s->elen] = 0;
    char cur[EMAX];
    aer_config_format(e->cfg, (size_t)idx, cur, sizeof cur);
    if (!strcmp(cur, s->ebuf)) return SUI_REDRAW;
    int r = write_setting(s, e, (size_t)idx, s->ebuf);
    if (r != SUI_CHANGED && s->status_err) s->edit = idx;
    return r;
}

/* ---- hit testing ---- */

static int nav_item_y(const sui_env *e, const geo *g, aer_rect a, int i)
{
    return a.y + sc(e, 20) + g->ch + sc(e, 16) + sc(e, 16) + i * (g->ch + sc(e, 14));
}

static aer_rect search_rect(const sui_env *e, const geo *g, aer_rect a)
{
    return (aer_rect){ a.x + sc(e, 12), a.y + sc(e, 20), g->nav_w - sc(e, 24), g->ch + sc(e, 16) };
}


static bool in(aer_rect r, int x, int y) { return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h; }

static target hit(sui *s, const sui_env *e, aer_rect a, int x, int y)
{
    geo g = geom(e, a);
    build_rows(s, e, &g);
    if (x < a.x + g.nav_w) {
        if (in(search_rect(e, &g, a), x, y)) return (target){ T_SEARCH, 0, 0 };
        for (int i = 0; i < SUI_NPAGES; i++) {
            int iy = nav_item_y(e, &g, a, i);
            if (y >= iy && y < iy + g.ch + sc(e, 14)) return (target){ T_NAV, i, 0 };
        }
        return (target){ T_NONE, 0, 0 };
    }
    for (int k = 0; k < 3; k++) {
        aer_rect r = g.act[k];
        r.y -= s->scroll;
        if (in(r, x, y)) return (target){ T_OPEN + k, 0, 0 };
    }
    for (int i = 0; i < s->nrows; i++) {
        const row *r = &s->rows[i];
        int ry = g.top + r->y - s->scroll;
        if (r->kind != R_SET || y < ry || y >= ry + r->h || x < g.page_x || x >= g.page_x + g.page_w) continue;
        size_t idx = (size_t)r->idx;
        cgeo cg = ctrl_geo(e, &g, idx, ry, r->h, is_default(e, idx));
        int cw = cg.cw, cx = cg.cx, cy = cg.cy, chh = cg.chh;
        if (!is_default(e, idx) && x >= cg.rx && x < cg.rx + 7 * g.cw && y >= cy && y < cy + chh)
            return (target){ T_RESET_ROW, i, 0 };
        if (x >= cx && x < cx + cw && y >= cy && y < cy + chh) {
            const aer_setting_def *d = &aer_settings[idx];
            if (d->type == AER_CFG_ENUM) {
                int sx = cx, k = 0;
                for (const char *const *c = d->choices; *c; c++, k++) {
                    if (x < sx + seg_w(&g, *c)) return (target){ T_SEG, i, k };
                    sx += seg_w(&g, *c);
                }
            }
            if (d->type == AER_CFG_INT || d->type == AER_CFG_NUM) {
                if (x < cx + g.ch + sc(e, 6)) return (target){ T_DEC, i, 0 };
                if (x >= cx + cw - g.ch - sc(e, 6)) return (target){ T_INC, i, 0 };
            }
            return (target){ T_CTRL, i, 0 };
        }
        return (target){ T_ROW, i, 0 };
    }
    return (target){ T_NONE, 0, 0 };
}

static void ensure_visible(sui *s, const sui_env *e, aer_rect a)
{
    if (s->focus < 0) return;
    geo g = geom(e, a);
    const row *r = &s->rows[s->focus];
    int top = g.top + r->y - s->scroll, bottom = top + r->h;
    if (top < a.y) s->scroll -= a.y - top;
    else if (bottom > a.y + a.h) s->scroll += bottom - (a.y + a.h);
    if (s->scroll < 0) s->scroll = 0;
}

static void clamp_scroll(sui *s, const sui_env *e, aer_rect a)
{
    geo g = geom(e, a);
    int max = g.top - a.y + s->content_h + sc(e, 40) - a.h;
    if (s->scroll > max) s->scroll = max;
    if (s->scroll < 0) s->scroll = 0;
}

static int activate(sui *s, const sui_env *e, target t)
{
    switch (t.kind) {
    case T_NAV:
        s->page = (enum sui_page)t.a;
        s->qlen = 0;
        s->q[0] = 0;
        s->search_focus = false;
        s->focus = -1;
        s->edit = -1;
        s->scroll = 0;
        s->confirm_reset = false;
        set_status(s, false, "");
        return SUI_REDRAW;
    case T_SEARCH: s->search_focus = true; s->edit = -1; return SUI_REDRAW;
    case T_OPEN: return SUI_OPEN_CONFIG;
    case T_RELOAD: set_status(s, false, "Reloaded from the config file."); return SUI_RELOAD;
    case T_RESET_ALL:
        if (!s->confirm_reset) {
            s->confirm_reset = true;
            set_status(s, false, "Activate \"Reset all\" again to restore every default.");
            return SUI_REDRAW;
        }
        return reset_all(s, e);
    default: break;
    }
    if (t.a < 0 || t.a >= s->nrows || s->rows[t.a].kind != R_SET) return SUI_NONE;
    size_t idx = (size_t)s->rows[t.a].idx;
    s->focus = t.a;
    s->search_focus = false;
    const aer_setting_def *d = &aer_settings[idx];
    switch (t.kind) {
    case T_RESET_ROW: s->edit = -1; return write_setting(s, e, idx, NULL);
    case T_SEG: return step(s, e, idx, 0, t.b);
    case T_DEC: return step(s, e, idx, -1, -1);
    case T_INC: return step(s, e, idx, 1, -1);
    case T_CTRL: case T_ROW:
        if (d->type == AER_CFG_STR || d->type == AER_CFG_KEYS) {
            if (s->edit == (int)idx) return SUI_NONE;
            begin_edit(s, e, idx);
            return SUI_REDRAW;
        }
        if (d->type == AER_CFG_BOOL) return step(s, e, idx, 1, -1);
        return SUI_REDRAW;
    default: return SUI_NONE;
    }
}

int sui_pointer(sui *s, const sui_env *e, aer_rect a, int ev, int x, int y, int button)
{
    target t = ev == 3 ? (target){ T_NONE, 0, 0 } : hit(s, e, a, x, y);
    int r = SUI_NONE;
    if (memcmp(&t, &s->hover, sizeof t)) { s->hover = t; r = SUI_REDRAW; }
    if (button != 1) return r;
    if (ev == 1) { s->press = t; return r; }
    if (ev == 2) {
        bool same = !memcmp(&t, &s->press, sizeof t);
        s->press = (target){ T_NONE, 0, 0 };
        if (!same || t.kind == T_NONE) return r;
        bool changed = false;
        bool same_field = (t.kind == T_CTRL || t.kind == T_ROW) && t.a >= 0 && t.a < s->nrows &&
                          s->rows[t.a].kind == R_SET && s->rows[t.a].idx == s->edit;
        if (s->edit >= 0 && !same_field) { /* leaving a field commits it; an invalid value keeps it open */
            if (commit_edit(s, e) == SUI_CHANGED) changed = true;
            else if (s->edit >= 0) return SUI_REDRAW;
        }
        if (t.kind != T_RESET_ALL) s->confirm_reset = false;
        int c = activate(s, e, t);
        if (changed && (c == SUI_NONE || c == SUI_REDRAW)) c = SUI_CHANGED; /* the commit still needs a reload */
        return c ? c : SUI_REDRAW;
    }
    return r;
}

int sui_scroll(sui *s, const sui_env *e, aer_rect a, double lines)
{
    geo g = geom(e, a);
    build_rows(s, e, &g);
    int old = s->scroll;
    s->scroll += (int)(lines * g.ch * 3);
    clamp_scroll(s, e, a);
    return old != s->scroll ? SUI_REDRAW : SUI_NONE;
}

/* Length of the valid UTF-8 sequence at p (n bytes available) that is not a control character
 * (C0, DEL, C1), or 0. Rejects overlong forms, surrogates and code points above U+10FFFF. */
static size_t utf8_ok(const unsigned char *p, size_t n)
{
    unsigned c = p[0];
    if (c < 0x80) return c >= 0x20 && c != 0x7f;
    size_t k = c >= 0xf0 ? 4 : c >= 0xe0 ? 3 : c >= 0xc2 ? 2 : 0;
    if (!k || c > 0xf4 || k > n) return 0;
    uint32_t cp = c & (0x7fu >> k);
    for (size_t i = 1; i < k; i++) {
        if ((p[i] & 0xc0) != 0x80) return 0;
        cp = cp << 6 | (p[i] & 0x3fu);
    }
    if ((k == 3 && cp < 0x800) || (k == 4 && (cp < 0x10000 || cp > 0x10ffff)) || (cp >= 0xd800 && cp <= 0xdfff) ||
        (cp >= 0x80 && cp <= 0x9f))
        return 0;
    return k;
}

/* Append t, dropping invalid UTF-8 and control characters; never splits a sequence at the cap. */
static void text_insert(char *buf, size_t *len, size_t cap, const char *t, size_t n)
{
    const unsigned char *p = (const unsigned char *)t;
    for (size_t i = 0; i < n;) {
        size_t k = utf8_ok(p + i, n - i);
        if (!k) { i++; continue; }
        if (*len + k + 1 > cap) break;
        memcpy(buf + *len, p + i, k);
        *len += k;
        i += k;
    }
    buf[*len] = 0;
}

static void text_backspace(char *buf, size_t *len)
{
    while (*len > 0) { /* remove one UTF-8 sequence */
        unsigned char c = (unsigned char)buf[--(*len)];
        if ((c & 0xc0) != 0x80) break;
    }
    buf[*len] = 0;
}

static int move_focus(sui *s, int dir)
{
    int n = s->nrows, i = s->focus;
    for (int k = 0; k < n; k++) {
        i = i < 0 ? (dir > 0 ? 0 : n - 1) : i + dir;
        if (i < 0 || i >= n) return SUI_NONE;
        if (s->rows[i].kind == R_SET) { s->focus = i; s->search_focus = false; return SUI_REDRAW; }
    }
    return SUI_NONE;
}

int sui_key(sui *s, const sui_env *e, uint32_t ks, const char *text, size_t len, unsigned mods)
{
    aer_rect none = { 0, 0, 1 << 20, 1 << 20 };
    geo g = geom(e, none);
    build_rows(s, e, &g);
    bool ctrl = mods & AER_MOD_CTRL;
    if (s->edit >= 0) { /* text field */
        switch (ks) {
        case XKB_KEY_Escape: s->edit = -1; return SUI_REDRAW;
        case XKB_KEY_Return: case XKB_KEY_KP_Enter: return commit_edit(s, e);
        case XKB_KEY_BackSpace: text_backspace(s->ebuf, &s->elen); return SUI_REDRAW;
        case XKB_KEY_u: if (ctrl) { s->elen = 0; s->ebuf[0] = 0; return SUI_REDRAW; } break;
        default: break;
        }
        if (len && !ctrl) { text_insert(s->ebuf, &s->elen, sizeof s->ebuf, text, len); return SUI_REDRAW; }
        return SUI_NONE;
    }
    switch (ks) {
    case XKB_KEY_Escape:
        if (s->qlen || s->search_focus) { s->qlen = 0; s->q[0] = 0; s->search_focus = false; s->scroll = 0; return SUI_REDRAW; }
        if (s->confirm_reset) { s->confirm_reset = false; set_status(s, false, ""); return SUI_REDRAW; }
        return SUI_NONE;
    case XKB_KEY_Down: case XKB_KEY_Tab: return move_focus(s, 1);
    case XKB_KEY_Up: case XKB_KEY_ISO_Left_Tab: return move_focus(s, -1);
    case XKB_KEY_Page_Down: case XKB_KEY_Page_Up:
        if (s->qlen) return SUI_NONE;
        s->page = (enum sui_page)((s->page + (ks == XKB_KEY_Page_Down ? 1 : SUI_NPAGES - 1)) % SUI_NPAGES);
        s->focus = -1;
        s->scroll = 0;
        s->confirm_reset = false;
        return SUI_REDRAW;
    case XKB_KEY_Left: case XKB_KEY_Right:
        if (s->focus < 0) return SUI_NONE;
        return step(s, e, (size_t)s->rows[s->focus].idx, ks == XKB_KEY_Right ? 1 : -1, -1);
    case XKB_KEY_Return: case XKB_KEY_KP_Enter: case XKB_KEY_space:
        if (s->focus < 0 || (ks == XKB_KEY_space && s->search_focus)) break;
        return activate(s, e, (target){ T_CTRL, s->focus, 0 });
    case XKB_KEY_BackSpace:
        if (!s->qlen) return SUI_NONE;
        text_backspace(s->q, &s->qlen);
        s->focus = -1;
        s->scroll = 0;
        return SUI_REDRAW;
    case XKB_KEY_Delete:
        if (s->focus < 0) return SUI_NONE;
        return write_setting(s, e, (size_t)s->rows[s->focus].idx, NULL);
    default: break;
    }
    if (len && !ctrl && (unsigned char)text[0] >= 0x20) { /* type to search */
        text_insert(s->q, &s->qlen, sizeof s->q, text, len);
        s->search_focus = true;
        s->focus = -1;
        s->scroll = 0;
        return SUI_REDRAW;
    }
    return SUI_NONE;
}

int sui_paste(sui *s, const sui_env *e, const char *data, size_t len)
{
    (void)e;
    if (s->edit >= 0) { text_insert(s->ebuf, &s->elen, sizeof s->ebuf, data, len); return SUI_REDRAW; }
    text_insert(s->q, &s->qlen, sizeof s->q, data, len);
    s->search_focus = true;
    s->focus = -1;
    return SUI_REDRAW;
}

/* ---- drawing ---- */

static int text(const sui_env *e, aer_canvas *cv, int x, int base, const char *t, uint32_t rgb, int max_w, unsigned style)
{
    const aer_metrics *m = aer_font_metrics(e->font);
    const unsigned char *p = (const unsigned char *)t;
    int pen = x;
    while (*p) {
        uint32_t cp = *p++;
        if (cp >= 0xc0) {
            int n = cp >= 0xf0 ? 3 : cp >= 0xe0 ? 2 : 1;
            cp &= 0x3fu >> n;
            while (n-- && (*p & 0xc0) == 0x80) cp = cp << 6 | (*p++ & 0x3fu);
        }
        int adv = (aer_wcwidth(cp) == 2 ? 2 : 1) * m->cw;
        if (pen + adv > x + max_w) break;
        const aer_glyph *gl = aer_font_glyph(e->font, cp, style);
        if (gl) aer_blend_mask(cv, pen + gl->left, base - gl->top, gl, rgb);
        pen += adv;
    }
    return pen - x;
}

/* Text that does not fit ends with an ellipsis. */
static void text_fit(const sui_env *e, aer_canvas *cv, int x, int base, const char *t, uint32_t rgb, int max_w, unsigned st)
{
    const aer_metrics *m = aer_font_metrics(e->font);
    size_t cells = 0;
    for (const unsigned char *p = (const unsigned char *)t; *p; p++) cells += (*p & 0xc0) != 0x80;
    if ((int)cells * m->cw <= max_w) { text(e, cv, x, base, t, rgb, max_w, st); return; }
    if (max_w < m->cw) return;
    int w = text(e, cv, x, base, t, rgb, max_w - m->cw, st);
    text(e, cv, x + w, base, "\xe2\x80\xa6", rgb, m->cw, st);
}

static void outline(const sui_env *e, aer_canvas *cv, int x, int y, int w, int h, int r, uint32_t line, uint32_t fill)
{
    int t = sc(e, 1);
    aer_fill_rounded(cv, x, y, w, h, r, line, 255);
    aer_fill_rounded(cv, x + t, y + t, w - 2 * t, h - 2 * t, r > t ? r - t : 0, fill, 255);
}

static void draw_nav(sui *s, const sui_env *e, aer_canvas *cv, aer_rect a, const geo *g)
{
    const aer_palette *P = e->pal;
    const aer_metrics *m = aer_font_metrics(e->font);
    aer_fill(cv, a.x, a.y, g->nav_w, a.h, P->surface, 255);
    aer_fill(cv, a.x + g->nav_w - sc(e, 1), a.y, sc(e, 1), a.h, P->border, 255);
    aer_rect sr = search_rect(e, g, a);
    bool sf = s->search_focus;
    outline(e, cv, sr.x, sr.y, sr.w, sr.h, sc(e, 6), sf ? P->focus_ring : P->border, P->bg);
    int base = sr.y + (sr.h - m->ch) / 2 + m->ascent, tx = sr.x + sc(e, 10);
    if (s->qlen) {
        int w = text(e, cv, tx, base, s->q, P->text, sr.w - sc(e, 20) - m->cw, 0);
        if (sf) aer_fill(cv, tx + w + 1, sr.y + sc(e, 6), sc(e, 1) > 1 ? sc(e, 1) : 2, sr.h - sc(e, 12), P->text, 255);
    } else {
        const char *ph = 15 * m->cw <= sr.w - sc(e, 20) ? "Search settings" : "Search";
        text(e, cv, tx, base, ph, P->text_muted, sr.w - sc(e, 20), 0);
        if (sf) aer_fill(cv, tx, sr.y + sc(e, 6), sc(e, 1) > 1 ? sc(e, 1) : 2, sr.h - sc(e, 12), P->text, 255);
    }
    int ih = g->ch + sc(e, 14), inset = sc(e, 6);
    for (int i = 0; i < SUI_NPAGES; i++) {
        int iy = nav_item_y(e, g, a, i);
        bool cur = !s->qlen && (int)s->page == i;
        bool hov = s->hover.kind == T_NAV && s->hover.a == i;
        bool has = true;
        if (s->qlen) { /* dim pages without results */
            has = false;
            for (size_t k = 0; k < aer_settings_count && !has; k++) has = (int)sui_page_of(k) == i && matches(s, k);
        }
        if (cur || hov) aer_fill_rounded(cv, a.x + inset, iy + sc(e, 1), g->nav_w - 2 * inset, ih - sc(e, 2), sc(e, 6), P->surface_raised, 255);
        if (cur) aer_fill_rounded(cv, a.x + inset, iy + sc(e, 7), sc(e, 3), ih - sc(e, 14), sc(e, 1), P->accent, 255);
        text(e, cv, a.x + sc(e, 18), iy + (ih - m->ch) / 2 + m->ascent, page_names[i],
             cur || hov ? P->text : has ? P->text_muted : P->border, g->nav_w - sc(e, 30), 0);
    }
}

static void draw_switch(const sui_env *e, aer_canvas *cv, int x, int y, bool on, bool hov)
{
    const aer_palette *P = e->pal;
    int w = sc(e, 40), h = sc(e, 22), k = h - sc(e, 6);
    if (on) aer_fill_rounded(cv, x, y, w, h, h / 2, P->accent, 255);
    else outline(e, cv, x, y, w, h, h / 2, hov ? P->text_muted : P->border, P->surface);
    int kx = on ? x + w - k - sc(e, 3) : x + sc(e, 3);
    aer_fill_rounded(cv, kx, y + sc(e, 3), k, k, k / 2, on ? P->accent_text : P->text_muted, 255);
}

static void draw_row(sui *s, const sui_env *e, aer_canvas *cv, const geo *g, int i, int ry)
{
    const aer_palette *P = e->pal;
    const aer_metrics *m = aer_font_metrics(e->font);
    const row *r = &s->rows[i];
    size_t idx = (size_t)r->idx;
    const aer_setting_def *d = &aer_settings[idx];
    bool focus = s->focus == i, hov_row = (s->hover.kind != T_NONE && s->hover.kind != T_NAV && s->hover.a == i);
    bool def = is_default(e, idx);
    cgeo cg = ctrl_geo(e, g, idx, ry, r->h, def);
    int cw = cg.cw, cx = cg.cx, chh = cg.chh, cy = cg.cy;
    if (focus) { /* keyboard focus: the design system's current-item treatment (raised fill, accent bar) */
        aer_fill_rounded(cv, g->page_x - sc(e, 14), ry + sc(e, 2), g->page_w + sc(e, 24), r->h - sc(e, 4), sc(e, 8),
                         P->surface_raised, 255);
        aer_fill_rounded(cv, g->page_x - sc(e, 14), ry + sc(e, 12), sc(e, 3), r->h - sc(e, 24), sc(e, 1), P->accent, 255);
    }
    aer_fill(cv, g->page_x, ry + r->h - sc(e, 1), g->page_w, sc(e, 1), P->border, 255); /* hairline below */
    int lx = g->page_x, lw = cg.lw;
    int b1 = ry + sc(e, 9) + m->ascent;
    text_fit(e, cv, lx, b1, d->label, P->text, lw, 0);
    text_fit(e, cv, lx, b1 + g->ch + sc(e, 2), d->help, P->text_muted, lw, 0);
    if (!def) {
        int rx = cg.rx;
        bool h = s->hover.kind == T_RESET_ROW && s->hover.a == i;
        text(e, cv, rx + g->cw / 2, cy + (chh - m->ch) / 2 + m->ascent, "Reset", h ? P->text : P->text_muted, 6 * g->cw, 0);
        if (h) aer_fill(cv, rx + g->cw / 2, cy + (chh - m->ch) / 2 + m->underline_y, 5 * g->cw, sc(e, 1), P->text, 255);
    }
    int base = cy + (chh - m->ch) / 2 + m->ascent;
    char val[EMAX];
    switch (d->type) {
    case AER_CFG_BOOL:
        draw_switch(e, cv, cx, cy + (chh - sc(e, 22)) / 2, aer_cfg_b(e->cfg, idx), hov_row);
        break;
    case AER_CFG_ENUM: {
        outline(e, cv, cx, cy, cw, chh, sc(e, 6), P->border, P->surface);
        int sx = cx, k = 0, cur = aer_cfg_e(e->cfg, idx);
        for (const char *const *c = d->choices; *c; c++, k++) {
            int w = seg_w(g, *c);
            bool h = s->hover.kind == T_SEG && s->hover.a == i && s->hover.b == k;
            if (k == cur) outline(e, cv, sx + sc(e, 2), cy + sc(e, 2), w - sc(e, 4), chh - sc(e, 4), sc(e, 5), P->border, P->surface_raised);
            else if (h) aer_fill_rounded(cv, sx + sc(e, 2), cy + sc(e, 2), w - sc(e, 4), chh - sc(e, 4), sc(e, 5), P->surface_raised, 255);
            text(e, cv, sx + g->cw, base, *c, k == cur || h ? P->text : P->text_muted, w - 2 * g->cw, 0);
            sx += w;
        }
        break;
    }
    case AER_CFG_INT: case AER_CFG_NUM: {
        outline(e, cv, cx, cy, cw, chh, sc(e, 6), P->border, P->surface);
        int bw = g->ch + sc(e, 6);
        bool hd = s->hover.kind == T_DEC && s->hover.a == i, hi = s->hover.kind == T_INC && s->hover.a == i;
        if (hd) aer_fill_rounded(cv, cx + sc(e, 2), cy + sc(e, 2), bw - sc(e, 2), chh - sc(e, 4), sc(e, 5), P->surface_raised, 255);
        if (hi) aer_fill_rounded(cv, cx + cw - bw, cy + sc(e, 2), bw - sc(e, 2), chh - sc(e, 4), sc(e, 5), P->surface_raised, 255);
        double sw = e->scale > 1.4 ? e->scale : 1.2, mid = cy + chh / 2.0, hl = g->ch / 4.0;
        double c1 = cx + bw / 2.0, c2 = cx + cw - bw / 2.0;
        aer_stroke_line(cv, c1 - hl, mid, c1 + hl, mid, sw, hd ? P->text : P->text_muted);
        aer_stroke_line(cv, c2 - hl, mid, c2 + hl, mid, sw, hi ? P->text : P->text_muted);
        aer_stroke_line(cv, c2, mid - hl, c2, mid + hl, sw, hi ? P->text : P->text_muted);
        aer_config_format(e->cfg, idx, val, sizeof val);
        int vw = (int)strlen(val) * g->cw;
        text(e, cv, cx + (cw - vw) / 2, base, val, P->text, cw - 2 * bw, 0);
        break;
    }
    default: {
        bool editing = s->edit == (int)idx;
        bool h = s->hover.a == i && (s->hover.kind == T_CTRL);
        outline(e, cv, cx, cy, cw, chh, sc(e, 6), editing ? P->focus_ring : h ? P->text_muted : P->border, editing ? P->bg : P->surface);
        const char *v = editing ? s->ebuf : (aer_config_format(e->cfg, idx, val, sizeof val), val);
        int maxw = cw - sc(e, 20) - g->cw;
        if (editing) { /* show the end of long input */
            size_t cells = 0;
            for (const unsigned char *p = (const unsigned char *)v; *p; p++) cells += (*p & 0xc0) != 0x80;
            while (cells * (size_t)g->cw > (size_t)maxw && *v) { v++; while ((*v & 0xc0) == 0x80) v++; cells--; }
            int w = text(e, cv, cx + sc(e, 10), base, v, P->text, maxw, 0);
            aer_fill(cv, cx + sc(e, 10) + w + 1, cy + sc(e, 6), sc(e, 1) > 1 ? sc(e, 1) : 2, chh - sc(e, 12), P->text, 255);
        } else {
            text_fit(e, cv, cx + sc(e, 10), base, v[0] ? v : "(empty)", v[0] ? P->text : P->text_muted, maxw, 0);
        }
        break;
    }
    }
}

static void draw_page(sui *s, const sui_env *e, aer_canvas *cv, aer_rect a);

/* Everything is drawn into a sub-canvas of the area, so nothing can paint outside it (scrolled
 * rows, long text). Geometry depends on the area only through offsets, so layout is unchanged. */
void sui_draw(sui *s, const sui_env *e, aer_canvas *cv, aer_rect a)
{
    if (!e->font) return;
    if (a.x < 0 || a.y < 0 || a.w <= 0 || a.h <= 0 || a.x + a.w > cv->w || a.y + a.h > cv->h) return;
    aer_canvas sub = { cv->px + (ptrdiff_t)a.y * cv->stride + a.x, a.w, a.h, cv->stride };
    draw_page(s, e, &sub, (aer_rect){ 0, 0, a.w, a.h });
}

static void draw_page(sui *s, const sui_env *e, aer_canvas *cv, aer_rect a)
{
    const aer_palette *P = e->pal;
    const aer_metrics *m = aer_font_metrics(e->font);
    geo g = geom(e, a);
    build_rows(s, e, &g);
    clamp_scroll(s, e, a);
    ensure_visible(s, e, a);
    aer_fill(cv, a.x, a.y, a.w, a.h, P->bg, 255);

    /* Page: clip by skipping rows outside the area (all drawing stays inside the window). */
    for (int i = 0; i < s->nrows; i++) {
        const row *r = &s->rows[i];
        int ry = g.top + r->y - s->scroll;
        if (ry + r->h <= a.y || ry >= a.y + a.h) continue;
        if (r->kind == R_HEAD) {
            int b = ry + m->ascent + sc(e, 4);
            aer_fill(cv, g.page_x, ry, sc(e, 24), sc(e, 2), P->accent, 255); /* Swiss rule over the heading */
            text(e, cv, g.page_x, b + sc(e, 8), page_names[r->page], P->text, g.page_w, AER_STYLE_BOLD);
            const char *note = s->qlen ? "" : page_notes[r->page];
            text_fit(e, cv, g.page_x, b + sc(e, 8) + g.ch + sc(e, 4), note, P->text_muted, g.page_w, 0);
        } else if (r->kind == R_SET) {
            draw_row(s, e, cv, &g, i, ry);
        } else { /* About */
            int b = ry + m->ascent;
            text(e, cv, g.page_x, b, "aer", P->text, g.page_w, AER_STYLE_BOLD);
            text(e, cv, g.page_x + 4 * g.cw, b, "Nothing unnecessary.", P->text_muted, g.page_w, 0);
            b += g.ch + sc(e, 12);
            for (int k = 0; k < 8 && e->about[k]; k++) {
                const char *tab = strchr(e->about[k], '\t');
                char lab[48];
                size_t ll = tab ? (size_t)(tab - e->about[k]) : 0;
                if (ll >= sizeof lab) ll = sizeof lab - 1;
                memcpy(lab, e->about[k], ll);
                lab[ll] = 0;
                text(e, cv, g.page_x, b, lab, P->text_muted, 18 * g.cw, 0);
                text_fit(e, cv, g.page_x + 18 * g.cw, b, tab ? tab + 1 : e->about[k], P->text, g.page_w - 18 * g.cw, 0);
                b += g.ch + sc(e, 6);
            }
        }
    }
    /* Header actions on the first heading. */
    {
        const char *const *lab = act_label;
        for (int k = 0; k < 3; k++) {
            aer_rect r = g.act[k];
            r.y -= s->scroll;
            if (r.y + r.h <= a.y) continue;
            bool h = s->hover.kind == T_OPEN + k, danger = k == 2 && s->confirm_reset;
            outline(e, cv, r.x, r.y, r.w, r.h, sc(e, 6), danger ? P->danger : h ? P->text_muted : P->border,
                    h ? P->surface_raised : P->bg);
            text(e, cv, r.x + g.cw, r.y + (r.h - m->ch) / 2 + m->ascent, lab[k], danger ? P->danger : h ? P->text : P->text_muted,
                 r.w - 2 * g.cw, 0);
        }
    }
    if (s->status[0]) { /* status line at the bottom of the page */
        int y = a.y + a.h - g.ch - sc(e, 16);
        aer_fill(cv, g.page_x - sc(e, 12), y - sc(e, 6), g.page_w + sc(e, 24), g.ch + sc(e, 16), P->surface_raised, 255);
        text_fit(e, cv, g.page_x, y + m->ascent + sc(e, 2), s->status, s->status_err ? P->danger : P->text, g.page_w, 0);
    }
    draw_nav(s, e, cv, a, &g);
}
