/* Wayland implementation of win.h: xdg-shell toplevel, wl_shm CPU buffers, fractional scale
 * (wp_fractional_scale_v1 + wp_viewporter) with integer fallback, xdg-decoration when offered,
 * xkbcommon keyboard with compose and repeat, cursor-shape-v1, wl_data_device clipboard and
 * zwp_primary_selection_v1 primary selection, zwp_text_input_v3 input methods, xdg-activation
 * attention requests. */
#include "win.h"

#include <errno.h>
#include <malloc.h>
#include <fcntl.h>
#include <locale.h>
#include <math.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/timerfd.h>
#include <time.h>
#include <unistd.h>
#include <wayland-client.h>
#include <xkbcommon/xkbcommon-compose.h>
#include <xkbcommon/xkbcommon.h>

#include "cursor-shape-v1-client-protocol.h"
#include "fractional-scale-v1-client-protocol.h"
#include "primary-selection-unstable-v1-client-protocol.h"
#include "text-input-unstable-v3-client-protocol.h"
#include "viewporter-client-protocol.h"
#include "xdg-activation-v1-client-protocol.h"
#include "xdg-decoration-unstable-v1-client-protocol.h"
#include "xdg-shell-client-protocol.h"

#define NBUF 3
#define PASTE_MAX (16u << 20)
#define MAX_SENDS 4                /* concurrent clipboard transfers to other clients */
#define SEND_DEADLINE_MS 5000      /* a receiver must take our selection within this time */
#define PASTE_DEADLINE_MS 5000     /* a source must deliver (and close) within this time */
#define IME_MAX 1024               /* bytes of preedit or commit text kept from the input method */

typedef struct wbuf {
    struct wl_buffer *b;
    uint32_t *px;
    size_t size;
    int w, h;
    bool busy;
    uint64_t frame;
} wbuf;

struct aer_win {
    aer_win_handler h;
    struct wl_display *dpy;
    struct wl_registry *reg;
    struct wl_compositor *comp;
    uint32_t comp_ver;
    struct wl_shm *shm;
    struct xdg_wm_base *wm;
    struct wl_seat *seat;
    struct wl_keyboard *kbd;
    struct wl_pointer *ptr;
    struct wl_data_device_manager *ddm;
    struct wl_data_device *ddev;
    struct zwp_primary_selection_device_manager_v1 *psm;
    struct zwp_primary_selection_device_v1 *pdev;
    struct xdg_activation_v1 *act;
    struct xdg_activation_token_v1 *act_tok; /* attention request in flight */
    struct zwp_text_input_manager_v3 *tim;
    struct zwp_text_input_v3 *ti;
    bool ti_on;                      /* enabled: our surface has text-input focus */
    int ime_rect[4];                 /* cursor rectangle, surface-local logical px */
    char *ime_pre, *ime_cm;          /* pending preedit / commit (applied on done) */
    int ime_pre_cur;
    struct zxdg_decoration_manager_v1 *decoman;
    struct zxdg_toplevel_decoration_v1 *deco;
    struct wp_fractional_scale_manager_v1 *fsm;
    struct wp_fractional_scale_v1 *fs;
    struct wp_viewporter *vpr;
    struct wp_viewport *vp;
    struct wp_cursor_shape_manager_v1 *csm;
    struct wp_cursor_shape_device_v1 *cdev;

    struct wl_surface *surf;
    struct xdg_surface *xsurf;
    struct xdg_toplevel *top;
    struct wl_callback *frame_cb;
    bool configured, ssd, translucent, read_prepared;

    aer_win_state st;
    int pending_w, pending_h;
    int int_scale;          /* integer buffer scale fallback */
    uint32_t frac120;       /* fractional scale * 120, 0 if unknown */
    int dev_w, dev_h;       /* buffer size in device pixels */
    wbuf buf[NBUF];
    wbuf *cur;
    aer_canvas canvas;

    /* keyboard */
    struct xkb_context *xkb;
    struct xkb_keymap *keymap;
    struct xkb_state *xstate;
    struct xkb_compose_table *ctable;
    struct xkb_compose_state *cstate;
    bool compose_tried;
    bool committed;      /* a frame was committed: deferred startup work may run */
    int repeat_rate, repeat_delay, tfd;
    uint32_t repeat_key;
    uint32_t last_serial;   /* most recent input serial (move/resize/selection) */
    uint32_t enter_serial;
    enum aer_ptr_shape shape;
    double px, py;
    unsigned mods;

    /* Selections, indexed by enum aer_sel: [CLIPBOARD] wl_data_device, [PRIMARY]
     * zwp_primary_selection. What we own is an immutable refcounted blob; each pending send to
     * another client holds a reference, so copying again never disturbs a transfer in flight. */
    struct selbox {
        void *src;              /* our source (wl_data_source / zwp_primary_selection_source_v1) */
        struct clip_blob *clip; /* its contents */
        void *offer;            /* current selection offer */
        void *pending;          /* newest offer, not yet known as selection (or drag and drop) */
        bool offer_utf8, offer_text, pending_utf8, pending_text;
    } sel[2];
    struct clip_send {
        int fd;
        size_t off;
        struct clip_blob *blob;
        int64_t deadline_ms;
    } sends[MAX_SENDS];
    int dfd;                         /* deadline timerfd (armed only while transfers pend) */
    int64_t paste_deadline_ms;
    int paste_fd;
    int paste_sel;                   /* which selection the pending paste reads */
    char *paste_buf;
    size_t paste_len;
};

/* ---- buffers ---- */

static void buf_release(void *data, struct wl_buffer *b)
{
    (void)b;
    ((wbuf *)data)->busy = false;
}
static const struct wl_buffer_listener buf_listener = { buf_release };

static void buf_free(wbuf *b)
{
    if (b->b) wl_buffer_destroy(b->b);
    if (b->px) munmap(b->px, b->size);
    *b = (wbuf){ 0 };
}

static bool buf_alloc(aer_win *w, wbuf *b, int width, int height)
{
    size_t stride = (size_t)width * 4, size = stride * (size_t)height;
    int fd = memfd_create("aer-shm", MFD_CLOEXEC | MFD_ALLOW_SEALING);
    if (fd < 0) return false;
    if (ftruncate(fd, (off_t)size) < 0) { close(fd); return false; }
    fcntl(fd, F_ADD_SEALS, F_SEAL_SHRINK | F_SEAL_SEAL);
    /* Populate in one kernel pass: the frame writes every pixel anyway, and per-page shmem faults
     * on first touch cost ~5-9 ms for a 4 MB buffer (E12). */
    void *px = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_POPULATE, fd, 0);
    if (px == MAP_FAILED) { close(fd); return false; }
    struct wl_shm_pool *pool = wl_shm_create_pool(w->shm, fd, (int32_t)size);
    b->b = wl_shm_pool_create_buffer(pool, 0, width, height, (int32_t)stride,
                                     w->translucent ? WL_SHM_FORMAT_ARGB8888 : WL_SHM_FORMAT_XRGB8888);
    wl_shm_pool_destroy(pool);
    close(fd);
    wl_buffer_add_listener(b->b, &buf_listener, b);
    b->px = px;
    b->size = size;
    b->w = width;
    b->h = height;
    b->frame = 0;
    return true;
}

static void update_device_size(aer_win *w)
{
    double s = w->frac120 ? w->frac120 / 120.0 : (double)w->int_scale;
    w->st.scale = s;
    w->dev_w = (int)lround(w->st.w * s);
    w->dev_h = (int)lround(w->st.h * s);
    if (w->dev_w < 1) w->dev_w = 1;
    if (w->dev_h < 1) w->dev_h = 1;
}

aer_canvas *aer_win_begin(aer_win *w, uint64_t *last_frame)
{
    wbuf *pick = NULL;
    for (int i = 0; i < NBUF; i++) {
        wbuf *b = &w->buf[i];
        if (b->busy) continue;
        if (b->b && (b->w != w->dev_w || b->h != w->dev_h)) buf_free(b);
        if (!pick || (b->b && (!pick->b || b->frame > pick->frame))) pick = b; /* newest content */
    }
    if (!pick) return NULL; /* all held by compositor: caller retries on next frame/release */
    if (!pick->b && !buf_alloc(w, pick, w->dev_w, w->dev_h)) return NULL;
    w->cur = pick;
    *last_frame = pick->frame;
    w->canvas = (aer_canvas){ pick->px, pick->w, pick->h, pick->w };
    return &w->canvas;
}

void aer_win_damage(aer_win *w, int x, int y, int width, int height)
{
    wl_surface_damage_buffer(w->surf, x, y, width, height);
}

static void frame_done(void *data, struct wl_callback *cb, uint32_t t)
{
    (void)t;
    aer_win *w = data;
    wl_callback_destroy(cb);
    w->frame_cb = NULL;
    if (w->h.frame) w->h.frame(w->h.ud);
}
static const struct wl_callback_listener frame_listener = { frame_done };

static void ensure_compose(aer_win *w);

void aer_win_commit(aer_win *w, uint64_t frame_id)
{
    if (!w->cur) return;
    w->cur->frame = frame_id;
    w->cur->busy = true;
    if (w->vp) wp_viewport_set_destination(w->vp, w->st.w, w->st.h);
    else wl_surface_set_buffer_scale(w->surf, w->int_scale);
    if (!w->translucent) {
        struct wl_region *r = wl_compositor_create_region(w->comp);
        wl_region_add(r, 0, 0, w->st.w, w->st.h);
        wl_surface_set_opaque_region(w->surf, r);
        wl_region_destroy(r);
    }
    wl_surface_attach(w->surf, w->cur->b, 0, 0);
    w->frame_cb = wl_surface_frame(w->surf);
    wl_callback_add_listener(w->frame_cb, &frame_listener, w);
    wl_surface_commit(w->surf);
    w->cur = NULL;
    if (!w->compose_tried) wl_display_flush(w->dpy); /* first frame: send now; Compose loads in prepare */
    w->committed = true;
}

bool aer_win_frame_pending(const aer_win *w) { return w->frame_cb != NULL; }

/* ---- xdg ---- */

static void wm_ping(void *data, struct xdg_wm_base *wm, uint32_t serial)
{
    (void)data;
    xdg_wm_base_pong(wm, serial);
}
static const struct xdg_wm_base_listener wm_listener = { wm_ping };

static void emit_configure(aer_win *w)
{
    update_device_size(w);
    if (w->h.configure) w->h.configure(w->h.ud, &w->st);
}

static void xsurf_configure(void *data, struct xdg_surface *xs, uint32_t serial)
{
    aer_win *w = data;
    xdg_surface_ack_configure(xs, serial);
    if (w->pending_w > 0) w->st.w = w->pending_w;
    if (w->pending_h > 0) w->st.h = w->pending_h;
    w->configured = true;
    emit_configure(w);
}
static const struct xdg_surface_listener xsurf_listener = { xsurf_configure };

static void top_configure(void *data, struct xdg_toplevel *t, int32_t width, int32_t height,
                          struct wl_array *states)
{
    (void)t;
    aer_win *w = data;
    w->pending_w = width;
    w->pending_h = height;
    w->st.maximized = w->st.fullscreen = w->st.activated = w->st.tiled = false;
    uint32_t *s;
    wl_array_for_each(s, states) {
        switch (*s) {
        case XDG_TOPLEVEL_STATE_MAXIMIZED: w->st.maximized = true; break;
        case XDG_TOPLEVEL_STATE_FULLSCREEN: w->st.fullscreen = true; break;
        case XDG_TOPLEVEL_STATE_ACTIVATED: w->st.activated = true; break;
        case XDG_TOPLEVEL_STATE_TILED_LEFT: case XDG_TOPLEVEL_STATE_TILED_RIGHT:
        case XDG_TOPLEVEL_STATE_TILED_TOP: case XDG_TOPLEVEL_STATE_TILED_BOTTOM:
            w->st.tiled = true; break;
        default: break;
        }
    }
}
static void top_close(void *data, struct xdg_toplevel *t)
{
    (void)t;
    aer_win *w = data;
    if (w->h.close) w->h.close(w->h.ud);
}
static void top_bounds(void *d, struct xdg_toplevel *t, int32_t a, int32_t b) { (void)d; (void)t; (void)a; (void)b; }
static void top_caps(void *d, struct xdg_toplevel *t, struct wl_array *c) { (void)d; (void)t; (void)c; }
static const struct xdg_toplevel_listener top_listener = { top_configure, top_close, top_bounds, top_caps };

static void deco_configure(void *data, struct zxdg_toplevel_decoration_v1 *d, uint32_t mode)
{
    (void)d;
    aer_win *w = data;
    w->ssd = mode == ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE;
    w->st.ssd = w->ssd;
}
static const struct zxdg_toplevel_decoration_v1_listener deco_listener = { deco_configure };

static void fs_preferred(void *data, struct wp_fractional_scale_v1 *f, uint32_t scale120)
{
    (void)f;
    aer_win *w = data;
    if (scale120 == w->frac120) return;
    w->frac120 = scale120;
    if (w->configured) emit_configure(w);
}
static const struct wp_fractional_scale_v1_listener fs_listener = { fs_preferred };

static void surf_enter(void *d, struct wl_surface *s, struct wl_output *o) { (void)d; (void)s; (void)o; }
static void surf_leave(void *d, struct wl_surface *s, struct wl_output *o) { (void)d; (void)s; (void)o; }
static void surf_pref_scale(void *data, struct wl_surface *s, int32_t factor)
{
    (void)s;
    aer_win *w = data;
    if (factor < 1 || factor == w->int_scale) return;
    w->int_scale = factor;
    if (w->configured && !w->frac120) emit_configure(w);
}
static void surf_pref_transform(void *d, struct wl_surface *s, uint32_t t) { (void)d; (void)s; (void)t; }
static const struct wl_surface_listener surf_listener = { surf_enter, surf_leave, surf_pref_scale, surf_pref_transform };

/* ---- keyboard ---- */

static unsigned current_mods(aer_win *w)
{
    if (!w->xstate) return 0;
    unsigned m = 0;
    if (xkb_state_mod_name_is_active(w->xstate, XKB_MOD_NAME_SHIFT, XKB_STATE_MODS_EFFECTIVE) > 0) m |= 1;
    if (xkb_state_mod_name_is_active(w->xstate, XKB_MOD_NAME_ALT, XKB_STATE_MODS_EFFECTIVE) > 0) m |= 2;
    if (xkb_state_mod_name_is_active(w->xstate, XKB_MOD_NAME_CTRL, XKB_STATE_MODS_EFFECTIVE) > 0) m |= 4;
    if (xkb_state_mod_name_is_active(w->xstate, XKB_MOD_NAME_LOGO, XKB_STATE_MODS_EFFECTIVE) > 0) m |= 8;
    if (xkb_state_mod_name_is_active(w->xstate, XKB_MOD_NAME_CAPS, XKB_STATE_MODS_EFFECTIVE) > 0) m |= AER_MOD_CAPS_LOCK;
    if (xkb_state_mod_name_is_active(w->xstate, XKB_MOD_NAME_NUM, XKB_STATE_MODS_EFFECTIVE) > 0) m |= AER_MOD_NUM_LOCK;
    return m;
}

static void kb_keymap(void *data, struct wl_keyboard *k, uint32_t format, int32_t fd, uint32_t size)
{
    (void)k;
    aer_win *w = data;
    if (format != WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1) { close(fd); return; }
    char *map = mmap(NULL, size, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (map == MAP_FAILED) return;
    struct xkb_keymap *km = xkb_keymap_new_from_buffer(w->xkb, map, strnlen(map, size),
                                                       XKB_KEYMAP_FORMAT_TEXT_V1, XKB_KEYMAP_COMPILE_NO_FLAGS);
    munmap(map, size);
    if (!km) return;
    struct xkb_state *st = xkb_state_new(km);
    if (!st) { xkb_keymap_unref(km); return; }
    if (w->xstate) xkb_state_unref(w->xstate);
    if (w->keymap) xkb_keymap_unref(w->keymap);
    w->keymap = km;
    w->xstate = st;
}

static void stop_repeat(aer_win *w)
{
    w->repeat_key = 0;
    struct itimerspec off = { 0 };
    timerfd_settime(w->tfd, 0, &off, NULL);
}

static void kb_enter(void *data, struct wl_keyboard *k, uint32_t serial, struct wl_surface *s, struct wl_array *keys)
{
    (void)k; (void)s; (void)keys;
    aer_win *w = data;
    w->last_serial = serial;
    if (w->h.focus) w->h.focus(w->h.ud, true);
}

static void kb_leave(void *data, struct wl_keyboard *k, uint32_t serial, struct wl_surface *s)
{
    (void)k; (void)s; (void)serial;
    aer_win *w = data;
    stop_repeat(w);
    if (w->h.focus) w->h.focus(w->h.ud, false);
}

/* The locale's Compose table costs ~5 ms to compile: done after the first frame is committed
 * (or at the first key press if that comes earlier), never on the first-frame path. */
static const char *compose_locale(void);
static void ensure_compose(aer_win *w)
{
    if (w->compose_tried) return;
    w->compose_tried = true;
    w->ctable = xkb_compose_table_new_from_locale(w->xkb, compose_locale(), XKB_COMPOSE_COMPILE_NO_FLAGS);
    if (w->ctable) w->cstate = xkb_compose_state_new(w->ctable, XKB_COMPOSE_STATE_NO_FLAGS);
}

/* Code point of the key's shift level (0) or (1) in the active layout, lowercased for level 0. */
static uint32_t level_cp(aer_win *w, xkb_keycode_t code, unsigned level)
{
    const xkb_keysym_t *syms;
    xkb_layout_index_t lay = xkb_state_key_get_layout(w->xstate, code);
    if (lay == XKB_LAYOUT_INVALID) lay = 0;
    if (xkb_keymap_key_get_syms_by_level(w->keymap, code, lay, level, &syms) != 1) return 0;
    xkb_keysym_t ks = level ? syms[0] : xkb_keysym_to_lower(syms[0]);
    uint32_t cp = xkb_keysym_to_utf32(ks);
    return cp >= 0x20 && cp != 0x7f ? cp : 0;
}

static void send_key(aer_win *w, uint32_t key, xkb_keysym_t sym, const char *text, size_t n, uint8_t action)
{
    if (!w->h.key) return;
    xkb_keycode_t code = key + 8;
    aer_key_event ev = { sym, text, n, w->mods, level_cp(w, code, 0), level_cp(w, code, 1), key, action };
    w->h.key(w->h.ud, &ev);
}

static void emit_key(aer_win *w, uint32_t key, uint8_t action)
{
    ensure_compose(w);
    xkb_keycode_t code = key + 8;
    xkb_keysym_t sym = xkb_state_key_get_one_sym(w->xstate, code);
    char text[64];
    int n = 0;
    if (w->cstate && xkb_compose_state_feed(w->cstate, sym) == XKB_COMPOSE_FEED_ACCEPTED) {
        switch (xkb_compose_state_get_status(w->cstate)) {
        case XKB_COMPOSE_COMPOSING: return;
        case XKB_COMPOSE_COMPOSED:
            n = xkb_compose_state_get_utf8(w->cstate, text, sizeof text);
            sym = xkb_compose_state_get_one_sym(w->cstate);
            xkb_compose_state_reset(w->cstate);
            goto emit;
        case XKB_COMPOSE_CANCELLED: xkb_compose_state_reset(w->cstate); return;
        default: break;
        }
    }
    n = xkb_state_key_get_utf8(w->xstate, code, text, sizeof text);
emit:
    if (n < 0) n = 0;
    if ((size_t)n >= sizeof text) n = sizeof text - 1;
    send_key(w, key, sym, text, (size_t)n, action);
}

static void kb_key(void *data, struct wl_keyboard *k, uint32_t serial, uint32_t time, uint32_t key, uint32_t state)
{
    (void)k; (void)time;
    aer_win *w = data;
    w->last_serial = serial;
    if (!w->xstate) return;
    if (state == WL_KEYBOARD_KEY_STATE_RELEASED) {
        if (key == w->repeat_key) stop_repeat(w);
        send_key(w, key, xkb_state_key_get_one_sym(w->xstate, key + 8), "", 0, AER_KEY_RELEASE);
        return;
    }
    emit_key(w, key, AER_KEY_PRESS);
    if (w->repeat_rate > 0 && xkb_keymap_key_repeats(w->keymap, key + 8)) {
        w->repeat_key = key;
        long iv = 1000000000L / w->repeat_rate;
        struct itimerspec its = {
            .it_value = { w->repeat_delay / 1000, (long)(w->repeat_delay % 1000) * 1000000L },
            .it_interval = { iv / 1000000000L, iv % 1000000000L },
        };
        timerfd_settime(w->tfd, 0, &its, NULL);
    }
}

static void kb_mods(void *data, struct wl_keyboard *k, uint32_t serial, uint32_t dep, uint32_t lat,
                    uint32_t lock, uint32_t group)
{
    (void)k; (void)serial;
    aer_win *w = data;
    if (!w->xstate) return;
    xkb_state_update_mask(w->xstate, dep, lat, lock, 0, 0, group);
    w->mods = current_mods(w);
}

static void kb_repeat(void *data, struct wl_keyboard *k, int32_t rate, int32_t delay)
{
    (void)k;
    aer_win *w = data;
    w->repeat_rate = rate;
    w->repeat_delay = delay;
}
static const struct wl_keyboard_listener kb_listener = { kb_keymap, kb_enter, kb_leave, kb_key, kb_mods, kb_repeat };

void aer_win_timer(aer_win *w)
{
    uint64_t n;
    if (read(w->tfd, &n, sizeof n) != (ssize_t)sizeof n) return;
    if (!w->repeat_key) return;
    if (n > 4) n = 4; /* we were stalled: do not flood */
    while (n--) emit_key(w, w->repeat_key, AER_KEY_REPEAT);
}

/* ---- pointer ---- */

static uint32_t shape_to_wp(enum aer_ptr_shape s)
{
    switch (s) {
    case AER_PTR_TEXT: return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_TEXT;
    case AER_PTR_HAND: return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_POINTER;
    case AER_PTR_RESIZE_N: return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_N_RESIZE;
    case AER_PTR_RESIZE_S: return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_S_RESIZE;
    case AER_PTR_RESIZE_E: return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_E_RESIZE;
    case AER_PTR_RESIZE_W: return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_W_RESIZE;
    case AER_PTR_RESIZE_NE: return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_NE_RESIZE;
    case AER_PTR_RESIZE_NW: return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_NW_RESIZE;
    case AER_PTR_RESIZE_SE: return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_SE_RESIZE;
    case AER_PTR_RESIZE_SW: return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_SW_RESIZE;
    case AER_PTR_RESIZE_COL: return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_COL_RESIZE;
    case AER_PTR_RESIZE_ROW: return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_ROW_RESIZE;
    default: return WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT;
    }
}

void aer_win_set_pointer(aer_win *w, enum aer_ptr_shape s)
{
    if (s == w->shape) return;
    w->shape = s;
    if (w->cdev && w->enter_serial) wp_cursor_shape_device_v1_set_shape(w->cdev, w->enter_serial, shape_to_wp(s));
}

static void ptr_enter(void *data, struct wl_pointer *p, uint32_t serial, struct wl_surface *s, wl_fixed_t x, wl_fixed_t y)
{
    (void)p; (void)s;
    aer_win *w = data;
    w->enter_serial = serial;
    w->px = wl_fixed_to_double(x);
    w->py = wl_fixed_to_double(y);
    if (w->cdev) wp_cursor_shape_device_v1_set_shape(w->cdev, serial, shape_to_wp(w->shape));
    if (w->h.pointer) w->h.pointer(w->h.ud, AER_PTR_ENTER, w->px, w->py, 0, w->mods);
}
static void ptr_leave(void *data, struct wl_pointer *p, uint32_t serial, struct wl_surface *s)
{
    (void)p; (void)s; (void)serial;
    aer_win *w = data;
    if (w->h.pointer) w->h.pointer(w->h.ud, AER_PTR_LEAVE, w->px, w->py, 0, w->mods);
}
static void ptr_motion(void *data, struct wl_pointer *p, uint32_t t, wl_fixed_t x, wl_fixed_t y)
{
    (void)p; (void)t;
    aer_win *w = data;
    w->px = wl_fixed_to_double(x);
    w->py = wl_fixed_to_double(y);
    if (w->h.pointer) w->h.pointer(w->h.ud, AER_PTR_MOTION, w->px, w->py, 0, w->mods);
}
static void ptr_button(void *data, struct wl_pointer *p, uint32_t serial, uint32_t t, uint32_t button, uint32_t state)
{
    (void)p; (void)t;
    aer_win *w = data;
    w->last_serial = serial;
    int b = button == 0x110 ? AER_BTN_LEFT : button == 0x112 ? AER_BTN_MIDDLE : button == 0x111 ? AER_BTN_RIGHT : 0;
    if (!b) return;
    if (w->h.pointer)
        w->h.pointer(w->h.ud, state == WL_POINTER_BUTTON_STATE_PRESSED ? AER_PTR_PRESS : AER_PTR_RELEASE,
                     w->px, w->py, b, w->mods);
}
static void ptr_axis(void *data, struct wl_pointer *p, uint32_t t, uint32_t axis, wl_fixed_t v)
{
    (void)p; (void)t;
    aer_win *w = data;
    if (axis != WL_POINTER_AXIS_VERTICAL_SCROLL) return;
    /* 10 units of continuous axis ~ one line (libinput convention for wheels: 15 per notch). */
    if (w->h.scroll) w->h.scroll(w->h.ud, w->px, w->py, wl_fixed_to_double(v) / 10.0, w->mods);
}
static void ptr_frame(void *d, struct wl_pointer *p) { (void)d; (void)p; }
static void ptr_axis_source(void *d, struct wl_pointer *p, uint32_t s) { (void)d; (void)p; (void)s; }
static void ptr_axis_stop(void *d, struct wl_pointer *p, uint32_t t, uint32_t a) { (void)d; (void)p; (void)t; (void)a; }
static void ptr_axis_discrete(void *d, struct wl_pointer *p, uint32_t a, int32_t v) { (void)d; (void)p; (void)a; (void)v; }
static void ptr_axis_v120(void *d, struct wl_pointer *p, uint32_t a, int32_t v) { (void)d; (void)p; (void)a; (void)v; }
static void ptr_axis_dir(void *d, struct wl_pointer *p, uint32_t a, uint32_t v) { (void)d; (void)p; (void)a; (void)v; }
static const struct wl_pointer_listener ptr_listener = {
    ptr_enter, ptr_leave, ptr_motion, ptr_button, ptr_axis, ptr_frame, ptr_axis_source,
    ptr_axis_stop, ptr_axis_discrete, ptr_axis_v120, ptr_axis_dir,
};

/* ---- clipboard ---- */

struct clip_blob { size_t refs, len; char data[]; };
static void blob_unref(struct clip_blob *b) { if (b && --b->refs == 0) free(b); }

static int64_t now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

/* Arm the deadline timer for the earliest pending transfer, or disarm it (no idle wakeups). */
static void deadline_rearm(aer_win *w)
{
    int64_t next = w->paste_fd >= 0 ? w->paste_deadline_ms : INT64_MAX;
    for (int i = 0; i < MAX_SENDS; i++)
        if (w->sends[i].fd >= 0 && w->sends[i].deadline_ms < next) next = w->sends[i].deadline_ms;
    if (w->dfd < 0) { /* created on first use: no fd while nothing was ever transferred */
        if (next == INT64_MAX) return;
        w->dfd = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK);
        if (w->dfd < 0) return; /* transfers still finish; only the deadline is lost */
        if (w->h.watch_fd) w->h.watch_fd(w->h.ud, w->dfd, AER_WATCH_IN);
    }
    struct itimerspec its = { 0 };
    if (next != INT64_MAX) {
        int64_t d = next - now_ms();
        if (d < 1) d = 1;
        its.it_value.tv_sec = d / 1000;
        its.it_value.tv_nsec = (d % 1000) * 1000000;
    }
    timerfd_settime(w->dfd, 0, &its, NULL);
}

static void send_close(aer_win *w, struct clip_send *cs)
{
    if (w->h.watch_fd) w->h.watch_fd(w->h.ud, cs->fd, 0);
    close(cs->fd);
    blob_unref(cs->blob);
    *cs = (struct clip_send){ .fd = -1 };
}

/* Write as much as the receiver accepts now; never blocks. */
static void send_pump(aer_win *w, struct clip_send *cs)
{
    while (cs->off < cs->blob->len) {
        ssize_t n = write(cs->fd, cs->blob->data + cs->off, cs->blob->len - cs->off);
        if (n > 0) { cs->off += (size_t)n; continue; }
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && errno == EAGAIN) return; /* wait for POLLOUT */
        break; /* EPIPE etc. */
    }
    send_close(w, cs);
}

static void paste_abort(aer_win *w);

enum { CLIP = 0, PRIM = 1 }; /* index of w->sel */

static void offer_free(int k, void *o)
{
    if (!o) return;
    if (k == PRIM) zwp_primary_selection_offer_v1_destroy(o);
    else wl_data_offer_destroy(o);
}

static void source_free(int k, void *src)
{
    if (!src) return;
    if (k == PRIM) zwp_primary_selection_source_v1_destroy(src);
    else wl_data_source_destroy(src);
}

static void sel_mime(aer_win *w, int k, void *o, const char *mime)
{
    struct selbox *b = &w->sel[k];
    if (o != b->pending) return; /* mime types are announced right after the offer */
    if (!strcmp(mime, "text/plain;charset=utf-8")) b->pending_utf8 = true;
    else if (!strcmp(mime, "text/plain") || !strcmp(mime, "UTF8_STRING")) b->pending_text = true;
}

/* A new offer is followed by the selection event (or, for the clipboard, drag-and-drop enter);
 * until then it must not replace the current offer. */
static void sel_new_offer(aer_win *w, int k, void *o)
{
    struct selbox *b = &w->sel[k];
    offer_free(k, b->pending);
    b->pending = o;
    b->pending_utf8 = b->pending_text = false;
}

static void sel_changed(aer_win *w, int k, void *o)
{
    struct selbox *b = &w->sel[k];
    if (o == b->offer) return;
    if (w->paste_sel == k) paste_abort(w); /* a paste from the previous selection is stale */
    offer_free(k, b->offer);
    b->offer = NULL;
    b->offer_utf8 = b->offer_text = false;
    if (o && o == b->pending) {
        b->offer = o;
        b->offer_utf8 = b->pending_utf8;
        b->offer_text = b->pending_text;
        b->pending = NULL;
    } else if (o) {
        offer_free(k, o); /* not announced by an offer event: protocol violation */
    }
}

/* Asynchronous: the receiver's fd is made non-blocking and written from the event loop as it
 * drains. At most MAX_SENDS concurrent transfers, each bounded by SEND_DEADLINE_MS. */
static void sel_send(aer_win *w, int k, int fd)
{
    struct clip_blob *blob = w->sel[k].clip;
    struct clip_send *cs = NULL;
    for (int i = 0; i < MAX_SENDS && !cs; i++) if (w->sends[i].fd < 0) cs = &w->sends[i];
    int fl = fcntl(fd, F_GETFL);
    if (!cs || !blob || fl < 0 || fcntl(fd, F_SETFL, fl | O_NONBLOCK) < 0) { close(fd); return; }
    *cs = (struct clip_send){ .fd = fd, .blob = blob, .deadline_ms = now_ms() + SEND_DEADLINE_MS };
    blob->refs++;
    send_pump(w, cs);
    if (cs->fd >= 0) {
        if (w->h.watch_fd) w->h.watch_fd(w->h.ud, fd, AER_WATCH_OUT);
        deadline_rearm(w);
    }
}

static void sel_cancelled(aer_win *w, int k, void *src)
{
    if (w->sel[k].src == src) w->sel[k].src = NULL;
    source_free(k, src);
}

/* wl_data_device (clipboard) */
static void offer_mime(void *data, struct wl_data_offer *o, const char *mime) { sel_mime(data, CLIP, o, mime); }
static void offer_actions(void *d, struct wl_data_offer *o, uint32_t a) { (void)d; (void)o; (void)a; }
static void offer_action(void *d, struct wl_data_offer *o, uint32_t a) { (void)d; (void)o; (void)a; }
static const struct wl_data_offer_listener offer_listener = { offer_mime, offer_actions, offer_action };

static void dd_offer(void *data, struct wl_data_device *dd, struct wl_data_offer *o)
{
    (void)dd;
    sel_new_offer(data, CLIP, o);
    wl_data_offer_add_listener(o, &offer_listener, data);
}
static void dd_enter(void *data, struct wl_data_device *dd, uint32_t s, struct wl_surface *sf, wl_fixed_t x, wl_fixed_t y, struct wl_data_offer *o)
{
    (void)dd; (void)s; (void)sf; (void)x; (void)y;
    aer_win *w = data;
    /* Drag and drop is not supported: drop the offer (a NULL accept is implied). */
    if (o && o == w->sel[CLIP].pending) { wl_data_offer_destroy(o); w->sel[CLIP].pending = NULL; }
}
static void dd_leave(void *d, struct wl_data_device *dd) { (void)d; (void)dd; }
static void dd_motion(void *d, struct wl_data_device *dd, uint32_t t, wl_fixed_t x, wl_fixed_t y) { (void)d; (void)dd; (void)t; (void)x; (void)y; }
static void dd_drop(void *d, struct wl_data_device *dd) { (void)d; (void)dd; }
static void dd_selection(void *data, struct wl_data_device *dd, struct wl_data_offer *o) { (void)dd; sel_changed(data, CLIP, o); }
static const struct wl_data_device_listener dd_listener = { dd_offer, dd_enter, dd_leave, dd_motion, dd_drop, dd_selection };

static void src_target(void *d, struct wl_data_source *s, const char *m) { (void)d; (void)s; (void)m; }
static void src_send(void *data, struct wl_data_source *s, const char *mime, int32_t fd) { (void)s; (void)mime; sel_send(data, CLIP, fd); }
static void src_cancelled(void *data, struct wl_data_source *s) { sel_cancelled(data, CLIP, s); }
static void src_dnd_drop(void *d, struct wl_data_source *s) { (void)d; (void)s; }
static void src_dnd_finished(void *d, struct wl_data_source *s) { (void)d; (void)s; }
static void src_action(void *d, struct wl_data_source *s, uint32_t a) { (void)d; (void)s; (void)a; }
static const struct wl_data_source_listener src_listener = { src_target, src_send, src_cancelled, src_dnd_drop, src_dnd_finished, src_action };

/* zwp_primary_selection_device_v1 (primary) */
static void poffer_mime(void *data, struct zwp_primary_selection_offer_v1 *o, const char *mime) { sel_mime(data, PRIM, o, mime); }
static const struct zwp_primary_selection_offer_v1_listener poffer_listener = { poffer_mime };
static void pd_offer(void *data, struct zwp_primary_selection_device_v1 *d, struct zwp_primary_selection_offer_v1 *o)
{
    (void)d;
    sel_new_offer(data, PRIM, o);
    zwp_primary_selection_offer_v1_add_listener(o, &poffer_listener, data);
}
static void pd_selection(void *data, struct zwp_primary_selection_device_v1 *d, struct zwp_primary_selection_offer_v1 *o) { (void)d; sel_changed(data, PRIM, o); }
static const struct zwp_primary_selection_device_v1_listener pd_listener = { pd_offer, pd_selection };
static void psrc_send(void *data, struct zwp_primary_selection_source_v1 *s, const char *mime, int32_t fd) { (void)s; (void)mime; sel_send(data, PRIM, fd); }
static void psrc_cancelled(void *data, struct zwp_primary_selection_source_v1 *s) { sel_cancelled(data, PRIM, s); }
static const struct zwp_primary_selection_source_v1_listener psrc_listener = { psrc_send, psrc_cancelled };

static const char *const text_mimes[] = { "text/plain;charset=utf-8", "text/plain", "UTF8_STRING" };

void aer_win_set_selection(aer_win *w, enum aer_sel which, const char *text, size_t len)
{
    int k = which == AER_SEL_PRIMARY ? PRIM : CLIP;
    if (k == PRIM ? !w->psm || !w->pdev : !w->ddm || !w->ddev) return;
    struct clip_blob *b = malloc(sizeof *b + (len ? len : 1));
    if (!b) return;
    b->refs = 1;
    b->len = len;
    memcpy(b->data, text, len);
    struct selbox *s = &w->sel[k];
    blob_unref(s->clip);
    s->clip = b;
    source_free(k, s->src);
    if (k == PRIM) {
        struct zwp_primary_selection_source_v1 *src = zwp_primary_selection_device_manager_v1_create_source(w->psm);
        zwp_primary_selection_source_v1_add_listener(src, &psrc_listener, w);
        for (size_t i = 0; i < sizeof text_mimes / sizeof *text_mimes; i++) zwp_primary_selection_source_v1_offer(src, text_mimes[i]);
        zwp_primary_selection_device_v1_set_selection(w->pdev, src, w->last_serial);
        s->src = src;
    } else {
        struct wl_data_source *src = wl_data_device_manager_create_data_source(w->ddm);
        wl_data_source_add_listener(src, &src_listener, w);
        for (size_t i = 0; i < sizeof text_mimes / sizeof *text_mimes; i++) wl_data_source_offer(src, text_mimes[i]);
        wl_data_device_set_selection(w->ddev, src, w->last_serial);
        s->src = src;
    }
}

static void paste_finish(aer_win *w)
{
    if (w->paste_fd < 0) return;
    if (w->h.watch_fd) w->h.watch_fd(w->h.ud, w->paste_fd, 0);
    close(w->paste_fd);
    w->paste_fd = -1;
    deadline_rearm(w);
    if (w->h.paste && w->paste_len) w->h.paste(w->h.ud, w->paste_buf, w->paste_len);
    free(w->paste_buf);
    w->paste_buf = NULL;
    w->paste_len = 0;
}

static void paste_abort(aer_win *w)
{
    if (w->paste_fd < 0) return;
    if (w->h.watch_fd) w->h.watch_fd(w->h.ud, w->paste_fd, 0);
    close(w->paste_fd);
    w->paste_fd = -1;
    deadline_rearm(w);
    free(w->paste_buf);
    w->paste_buf = NULL;
    w->paste_len = 0;
}

void aer_win_request_paste(aer_win *w, enum aer_sel which)
{
    int k = which == AER_SEL_PRIMARY && w->pdev ? PRIM : CLIP; /* no primary: the clipboard */
    struct selbox *s = &w->sel[k];
    if (w->paste_fd >= 0 || !s->offer || !(s->offer_utf8 || s->offer_text)) return;
    if (s->src && s->clip) { /* we own the selection: no round trip */
        if (w->h.paste) w->h.paste(w->h.ud, s->clip->data, s->clip->len);
        return;
    }
    int p[2];
    if (pipe2(p, O_CLOEXEC | O_NONBLOCK) < 0) return;
    const char *mime = s->offer_utf8 ? "text/plain;charset=utf-8" : "text/plain";
    if (k == PRIM) zwp_primary_selection_offer_v1_receive(s->offer, mime, p[1]);
    else wl_data_offer_receive(s->offer, mime, p[1]);
    close(p[1]);
    w->paste_sel = k;
    wl_display_flush(w->dpy);
    w->paste_fd = p[0];
    w->paste_deadline_ms = now_ms() + PASTE_DEADLINE_MS; /* a source that never closes its pipe */
    if (w->h.watch_fd) w->h.watch_fd(w->h.ud, p[0], AER_WATCH_IN);
    deadline_rearm(w);
}

void aer_win_fd_ready(aer_win *w, int fd)
{
    if (fd == w->dfd) { /* deadline: drop expired transfers */
        uint64_t n;
        if (read(fd, &n, sizeof n) < 0) { /* spurious */ }
        int64_t t = now_ms();
        for (int i = 0; i < MAX_SENDS; i++)
            if (w->sends[i].fd >= 0 && w->sends[i].deadline_ms <= t) send_close(w, &w->sends[i]);
        if (w->paste_fd >= 0 && w->paste_deadline_ms <= t) paste_abort(w);
        deadline_rearm(w);
        return;
    }
    for (int i = 0; i < MAX_SENDS; i++)
        if (w->sends[i].fd == fd) {
            send_pump(w, &w->sends[i]);
            deadline_rearm(w);
            return;
        }
    if (fd != w->paste_fd) return;
    for (;;) {
        if (w->paste_len >= PASTE_MAX) { paste_finish(w); return; } /* bounded */
        char *nb = realloc(w->paste_buf, w->paste_len + 65536);
        if (!nb) { paste_finish(w); return; }
        w->paste_buf = nb;
        ssize_t n = read(fd, w->paste_buf + w->paste_len, 65536);
        if (n > 0) { w->paste_len += (size_t)n; continue; }
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && errno == EAGAIN) return;
        paste_finish(w); /* EOF or error */
        return;
    }
}

/* ---- input method (text-input-v3) ---- */

/* Length of the valid UTF-8 sequence at s (strict: no overlongs, surrogates or values past
 * U+10FFFF), or 0. */
static size_t utf8_valid(const unsigned char *s, size_t n)
{
    unsigned char c = s[0];
    if (c < 0x80) return 1;
    size_t len = c >= 0xc2 && c <= 0xdf ? 2 : c >= 0xe0 && c <= 0xef ? 3 : c >= 0xf0 && c <= 0xf4 ? 4 : 0;
    if (!len || len > n) return 0;
    unsigned char lo = 0x80, hi = 0xbf; /* bounds of the second byte */
    if (c == 0xe0) lo = 0xa0;
    else if (c == 0xed) hi = 0x9f;
    else if (c == 0xf0) lo = 0x90;
    else if (c == 0xf4) hi = 0x8f;
    if (s[1] < lo || s[1] > hi) return 0;
    for (size_t i = 2; i < len; i++)
        if ((s[i] & 0xc0) != 0x80) return 0;
    return len;
}

/* Copy of input-method text: valid UTF-8 only, at most IME_MAX bytes of whole characters, C0,
 * DEL and C1 controls removed (it is typed into a terminal, so it must not carry control
 * sequences in any encoding). Invalid bytes are dropped. */
static char *ime_dup(const char *s)
{
    size_t n = strnlen(s, 4 * IME_MAX);
    char *o = malloc(IME_MAX + 1);
    if (!o) return NULL;
    const unsigned char *u = (const unsigned char *)s;
    size_t k = 0;
    for (size_t i = 0; i < n;) {
        size_t l = utf8_valid(u + i, n - i);
        if (!l) { i++; continue; }
        bool ctl = (l == 1 && (u[i] < 0x20 || u[i] == 0x7f)) || (l == 2 && u[i] == 0xc2 && u[i + 1] < 0xa0);
        if (!ctl) {
            if (k + l > IME_MAX) break;
            memcpy(o + k, u + i, l);
            k += l;
        }
        i += l;
    }
    o[k] = 0;
    return o;
}

static void ime_send_rect(aer_win *w)
{
    zwp_text_input_v3_set_cursor_rectangle(w->ti, w->ime_rect[0], w->ime_rect[1], w->ime_rect[2], w->ime_rect[3]);
}

static void ime_clear(aer_win *w)
{
    free(w->ime_pre);
    free(w->ime_cm);
    w->ime_pre = w->ime_cm = NULL;
}

static void ti_enter(void *data, struct zwp_text_input_v3 *ti, struct wl_surface *sf)
{
    aer_win *w = data;
    if (sf != w->surf) return;
    w->ti_on = true;
    zwp_text_input_v3_enable(ti);
    zwp_text_input_v3_set_content_type(ti, ZWP_TEXT_INPUT_V3_CONTENT_HINT_NONE, ZWP_TEXT_INPUT_V3_CONTENT_PURPOSE_TERMINAL);
    ime_send_rect(w);
    zwp_text_input_v3_commit(ti);
}
static void ti_leave(void *data, struct zwp_text_input_v3 *ti, struct wl_surface *sf)
{
    (void)sf;
    aer_win *w = data;
    if (!w->ti_on) return;
    w->ti_on = false;
    zwp_text_input_v3_disable(ti);
    zwp_text_input_v3_commit(ti);
    ime_clear(w);
    if (w->h.ime_preedit) w->h.ime_preedit(w->h.ud, "", 0, -1);
}
static void ti_preedit(void *data, struct zwp_text_input_v3 *ti, const char *text, int32_t begin, int32_t end)
{
    (void)ti; (void)end;
    aer_win *w = data;
    free(w->ime_pre);
    w->ime_pre = text && *text ? ime_dup(text) : NULL;
    w->ime_pre_cur = begin; /* byte offset; -1 hides the caret */
}
static void ti_commit(void *data, struct zwp_text_input_v3 *ti, const char *text)
{
    (void)ti;
    aer_win *w = data;
    free(w->ime_cm);
    w->ime_cm = text && *text ? ime_dup(text) : NULL;
}
static void ti_delete(void *d, struct zwp_text_input_v3 *ti, uint32_t before, uint32_t after)
{
    (void)d; (void)ti; (void)before; (void)after; /* no surrounding text is ever sent */
}
/* Applies the double-buffered state: commit text first, then the new preedit (empty unless one
 * arrived in this batch). A serial mismatch only means our own state is stale; the text events
 * still apply. */
static void ti_done(void *data, struct zwp_text_input_v3 *ti, uint32_t serial)
{
    (void)ti; (void)serial;
    aer_win *w = data;
    char *cm = w->ime_cm, *pre = w->ime_pre;
    int cur = w->ime_pre_cur;
    w->ime_cm = w->ime_pre = NULL;
    if (cm && *cm && w->h.ime_commit) w->h.ime_commit(w->h.ud, cm, strlen(cm));
    size_t pl = pre ? strlen(pre) : 0;
    if (cur < 0 || (size_t)cur > pl) cur = -1;
    if (w->h.ime_preedit) w->h.ime_preedit(w->h.ud, pre ? pre : "", pl, cur);
    free(cm);
    free(pre);
}
static const struct zwp_text_input_v3_listener ti_listener = { ti_enter, ti_leave, ti_preedit, ti_commit, ti_delete, ti_done };

void aer_win_set_ime_rect(aer_win *w, int x, int y, int width, int height)
{
    int r[4] = { x, y, width, height };
    if (!memcmp(r, w->ime_rect, sizeof r)) return;
    memcpy(w->ime_rect, r, sizeof r);
    if (!w->ti || !w->ti_on) return;
    ime_send_rect(w);
    zwp_text_input_v3_commit(w->ti);
}

/* ---- attention (xdg-activation) ---- */

static void tok_done(void *data, struct xdg_activation_token_v1 *tok, const char *token)
{
    aer_win *w = data;
    /* Without an input serial the compositor does not move focus; it marks the window as
     * wanting attention (GNOME: "aer is ready"). */
    xdg_activation_v1_activate(w->act, token, w->surf);
    xdg_activation_token_v1_destroy(tok);
    w->act_tok = NULL;
}
static const struct xdg_activation_token_v1_listener tok_listener = { tok_done };

void aer_win_request_attention(aer_win *w)
{
    if (!w->act || w->act_tok) return;
    w->act_tok = xdg_activation_v1_get_activation_token(w->act);
    xdg_activation_token_v1_add_listener(w->act_tok, &tok_listener, w);
    xdg_activation_token_v1_set_surface(w->act_tok, w->surf);
    xdg_activation_token_v1_commit(w->act_tok);
}

/* ---- seat / registry ---- */

static void seat_caps(void *data, struct wl_seat *s, uint32_t caps)
{
    aer_win *w = data;
    if ((caps & WL_SEAT_CAPABILITY_KEYBOARD) && !w->kbd) {
        w->kbd = wl_seat_get_keyboard(s);
        wl_keyboard_add_listener(w->kbd, &kb_listener, w);
    }
    if ((caps & WL_SEAT_CAPABILITY_POINTER) && !w->ptr) {
        w->ptr = wl_seat_get_pointer(s);
        wl_pointer_add_listener(w->ptr, &ptr_listener, w);
        if (w->csm) w->cdev = wp_cursor_shape_manager_v1_get_pointer(w->csm, w->ptr);
    }
}
static void seat_name(void *d, struct wl_seat *s, const char *n) { (void)d; (void)s; (void)n; }
static const struct wl_seat_listener seat_listener = { seat_caps, seat_name };

static void reg_global(void *data, struct wl_registry *r, uint32_t name, const char *iface, uint32_t ver)
{
    aer_win *w = data;
#define BIND(ifc, v) wl_registry_bind(r, name, &ifc, ver < (v) ? ver : (v))
    if (!strcmp(iface, wl_compositor_interface.name)) {
        w->comp_ver = ver < 6 ? ver : 6;
        w->comp = wl_registry_bind(r, name, &wl_compositor_interface, w->comp_ver);
    } else if (!strcmp(iface, wl_shm_interface.name)) w->shm = BIND(wl_shm_interface, 1);
    else if (!strcmp(iface, xdg_wm_base_interface.name)) {
        w->wm = BIND(xdg_wm_base_interface, 5);
        xdg_wm_base_add_listener(w->wm, &wm_listener, w);
    } else if (!strcmp(iface, wl_seat_interface.name) && !w->seat) {
        w->seat = BIND(wl_seat_interface, 7);
        wl_seat_add_listener(w->seat, &seat_listener, w);
    } else if (!strcmp(iface, wl_data_device_manager_interface.name)) w->ddm = BIND(wl_data_device_manager_interface, 3);
    else if (!strcmp(iface, zwp_primary_selection_device_manager_v1_interface.name)) w->psm = BIND(zwp_primary_selection_device_manager_v1_interface, 1);
    else if (!strcmp(iface, xdg_activation_v1_interface.name)) w->act = BIND(xdg_activation_v1_interface, 1);
    else if (!strcmp(iface, zwp_text_input_manager_v3_interface.name)) w->tim = BIND(zwp_text_input_manager_v3_interface, 1);
    else if (!strcmp(iface, zxdg_decoration_manager_v1_interface.name)) w->decoman = BIND(zxdg_decoration_manager_v1_interface, 1);
    else if (!strcmp(iface, wp_fractional_scale_manager_v1_interface.name)) w->fsm = BIND(wp_fractional_scale_manager_v1_interface, 1);
    else if (!strcmp(iface, wp_viewporter_interface.name)) w->vpr = BIND(wp_viewporter_interface, 1);
    else if (!strcmp(iface, wp_cursor_shape_manager_v1_interface.name)) w->csm = BIND(wp_cursor_shape_manager_v1_interface, 1);
#undef BIND
}
static void reg_remove(void *d, struct wl_registry *r, uint32_t n) { (void)d; (void)r; (void)n; }
static const struct wl_registry_listener reg_listener = { reg_global, reg_remove };

static const char *compose_locale(void)
{
    const char *l = getenv("LC_ALL");
    if (!l || !*l) l = getenv("LC_CTYPE");
    if (!l || !*l) l = getenv("LANG");
    return l && *l ? l : "C";
}

aer_win *aer_win_open(const aer_win_handler *hd, const char *app_id, const char *title, int width,
                    int height, bool translucent)
{
    aer_win *w = calloc(1, sizeof *w);
    if (!w) return NULL;
    w->h = *hd;
    w->tfd = -1;
    w->paste_fd = -1;
    for (int i = 0; i < MAX_SENDS; i++) w->sends[i].fd = -1;
    w->dfd = -1;
    w->int_scale = 1;
    w->translucent = translucent;
    w->st = (aer_win_state){ .w = width, .h = height, .scale = 1 };
    w->dpy = wl_display_connect(NULL);
    if (!w->dpy) { free(w); return NULL; }
    w->xkb = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    w->tfd = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK);
    w->reg = wl_display_get_registry(w->dpy);
    wl_registry_add_listener(w->reg, &reg_listener, w);
    wl_display_roundtrip(w->dpy);
    if (!w->comp || !w->shm || !w->wm || !w->xkb || w->tfd < 0) {
        fprintf(stderr, "aer: compositor lacks wl_compositor/wl_shm/xdg_wm_base\n");
        aer_win_destroy(w);
        return NULL;
    }
    if (w->seat && w->ddm) {
        w->ddev = wl_data_device_manager_get_data_device(w->ddm, w->seat);
        wl_data_device_add_listener(w->ddev, &dd_listener, w);
    }
    if (w->seat && w->psm) {
        w->pdev = zwp_primary_selection_device_manager_v1_get_device(w->psm, w->seat);
        zwp_primary_selection_device_v1_add_listener(w->pdev, &pd_listener, w);
    }
    if (w->seat && w->tim) {
        w->ti = zwp_text_input_manager_v3_get_text_input(w->tim, w->seat);
        zwp_text_input_v3_add_listener(w->ti, &ti_listener, w);
    }
    w->surf = wl_compositor_create_surface(w->comp);
    wl_surface_add_listener(w->surf, &surf_listener, w);
    if (w->fsm && w->vpr) {
        w->fs = wp_fractional_scale_manager_v1_get_fractional_scale(w->fsm, w->surf);
        wp_fractional_scale_v1_add_listener(w->fs, &fs_listener, w);
        w->vp = wp_viewporter_get_viewport(w->vpr, w->surf);
    }
    w->xsurf = xdg_wm_base_get_xdg_surface(w->wm, w->surf);
    xdg_surface_add_listener(w->xsurf, &xsurf_listener, w);
    w->top = xdg_surface_get_toplevel(w->xsurf);
    xdg_toplevel_add_listener(w->top, &top_listener, w);
    xdg_toplevel_set_app_id(w->top, app_id);
    xdg_toplevel_set_title(w->top, title);
    xdg_toplevel_set_min_size(w->top, 200, 120);
    if (w->decoman) {
        w->deco = zxdg_decoration_manager_v1_get_toplevel_decoration(w->decoman, w->top);
        zxdg_toplevel_decoration_v1_add_listener(w->deco, &deco_listener, w);
        zxdg_toplevel_decoration_v1_set_mode(w->deco, ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
    }
    wl_surface_commit(w->surf);
    /* No roundtrip here: the initial configure arrives through the caller's event loop, so the
     * compositor's configure latency overlaps the caller's own startup work (font discovery). */
    wl_display_flush(w->dpy);
    return w;
}

void aer_win_set_size_hint(aer_win *w, int width, int height)
{
    if (w->configured || width <= 0 || height <= 0) return;
    w->st.w = width;
    w->st.h = height;
}

void aer_win_destroy(aer_win *w)
{
    if (!w) return;
    paste_abort(w);
    for (int i = 0; i < NBUF; i++) buf_free(&w->buf[i]);
    if (w->frame_cb) wl_callback_destroy(w->frame_cb);
    for (int k = 0; k < 2; k++) {
        source_free(k, w->sel[k].src);
        offer_free(k, w->sel[k].offer);
        offer_free(k, w->sel[k].pending);
    }
    if (w->ddev) wl_data_device_destroy(w->ddev);
    if (w->pdev) zwp_primary_selection_device_v1_destroy(w->pdev);
    if (w->ti) zwp_text_input_v3_destroy(w->ti);
    if (w->act_tok) xdg_activation_token_v1_destroy(w->act_tok);
    if (w->act) xdg_activation_v1_destroy(w->act);
    if (w->tim) zwp_text_input_manager_v3_destroy(w->tim);
    ime_clear(w);
    if (w->deco) zxdg_toplevel_decoration_v1_destroy(w->deco);
    if (w->top) xdg_toplevel_destroy(w->top);
    if (w->xsurf) xdg_surface_destroy(w->xsurf);
    if (w->vp) wp_viewport_destroy(w->vp);
    if (w->fs) wp_fractional_scale_v1_destroy(w->fs);
    if (w->surf) wl_surface_destroy(w->surf);
    if (w->cdev) wp_cursor_shape_device_v1_destroy(w->cdev);
    if (w->kbd) wl_keyboard_destroy(w->kbd);
    if (w->ptr) wl_pointer_destroy(w->ptr);
    if (w->csm) wp_cursor_shape_manager_v1_destroy(w->csm);
    if (w->vpr) wp_viewporter_destroy(w->vpr);
    if (w->fsm) wp_fractional_scale_manager_v1_destroy(w->fsm);
    if (w->decoman) zxdg_decoration_manager_v1_destroy(w->decoman);
    if (w->ddm) wl_data_device_manager_destroy(w->ddm);
    if (w->psm) zwp_primary_selection_device_manager_v1_destroy(w->psm);
    if (w->seat) wl_seat_destroy(w->seat);
    if (w->wm) xdg_wm_base_destroy(w->wm);
    if (w->shm) wl_shm_destroy(w->shm);
    if (w->comp) wl_compositor_destroy(w->comp);
    if (w->reg) wl_registry_destroy(w->reg);
    if (w->dpy) wl_display_disconnect(w->dpy);
    if (w->cstate) xkb_compose_state_unref(w->cstate);
    if (w->ctable) xkb_compose_table_unref(w->ctable);
    if (w->xstate) xkb_state_unref(w->xstate);
    if (w->keymap) xkb_keymap_unref(w->keymap);
    if (w->xkb) xkb_context_unref(w->xkb);
    if (w->tfd >= 0) close(w->tfd);
    for (int i = 0; i < MAX_SENDS; i++) if (w->sends[i].fd >= 0) send_close(w, &w->sends[i]);
    if (w->dfd >= 0) { if (w->h.watch_fd) w->h.watch_fd(w->h.ud, w->dfd, 0); close(w->dfd); }
    blob_unref(w->sel[CLIP].clip);
    blob_unref(w->sel[PRIM].clip);
    free(w);
}

int aer_win_fd(const aer_win *w) { return wl_display_get_fd(w->dpy); }
int aer_win_timer_fd(const aer_win *w) { return w->tfd; }

int aer_win_prepare(aer_win *w)
{
    /* Compose table (~3-6 ms) loads after the first frame was sent and before the loop next
     * blocks, so it is ready before any key event is dispatched. */
    if (!w->compose_tried && w->committed) {
        ensure_compose(w);
        malloc_trim(0); /* startup work is done: return freed fontconfig/xkb scratch to the OS (E14) */
    }
    while (wl_display_prepare_read(w->dpy) != 0)
        if (wl_display_dispatch_pending(w->dpy) < 0) return -1;
    w->read_prepared = true;
    if (wl_display_flush(w->dpy) < 0 && errno != EAGAIN) {
        wl_display_cancel_read(w->dpy);
        w->read_prepared = false;
        return -1;
    }
    return 0;
}

int aer_win_dispatch(aer_win *w, bool readable)
{
    if (w->read_prepared) {
        w->read_prepared = false;
        if (readable) { if (wl_display_read_events(w->dpy) < 0) return -1; }
        else wl_display_cancel_read(w->dpy);
    }
    return wl_display_dispatch_pending(w->dpy) < 0 ? -1 : 0;
}

void aer_win_bind_loop(aer_win *w, struct aer_loop *loop) { (void)w; (void)loop; }

const aer_win_state *aer_win_get_state(const aer_win *w) { return &w->st; }
bool aer_win_has_ssd(const aer_win *w) { return w->ssd; }
void aer_win_set_title(aer_win *w, const char *t) { xdg_toplevel_set_title(w->top, t); }
void aer_win_begin_move(aer_win *w) { if (w->seat) xdg_toplevel_move(w->top, w->seat, w->last_serial); }
void aer_win_begin_resize(aer_win *w, unsigned e)
{
    static const uint32_t map[16] = {
        [AER_EDGE_TOP] = XDG_TOPLEVEL_RESIZE_EDGE_TOP, [AER_EDGE_BOTTOM] = XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM,
        [AER_EDGE_LEFT] = XDG_TOPLEVEL_RESIZE_EDGE_LEFT, [AER_EDGE_RIGHT] = XDG_TOPLEVEL_RESIZE_EDGE_RIGHT,
        [AER_EDGE_TOP | AER_EDGE_LEFT] = XDG_TOPLEVEL_RESIZE_EDGE_TOP_LEFT,
        [AER_EDGE_TOP | AER_EDGE_RIGHT] = XDG_TOPLEVEL_RESIZE_EDGE_TOP_RIGHT,
        [AER_EDGE_BOTTOM | AER_EDGE_LEFT] = XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM_LEFT,
        [AER_EDGE_BOTTOM | AER_EDGE_RIGHT] = XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM_RIGHT,
    };
    if (w->seat && e < 16 && map[e]) xdg_toplevel_resize(w->top, w->seat, w->last_serial, map[e]);
}
void aer_win_toggle_maximize(aer_win *w)
{
    if (w->st.maximized) xdg_toplevel_unset_maximized(w->top);
    else xdg_toplevel_set_maximized(w->top);
}
void aer_win_minimize(aer_win *w) { xdg_toplevel_set_minimized(w->top); }

void aer_win_set_translucent(aer_win *w, bool translucent)
{
    if (w->translucent == translucent) return;
    w->translucent = translucent;
    for (int i = 0; i < NBUF; i++) {
        if (w->buf[i].busy) w->buf[i].w = -1; /* reallocated once released */
        else buf_free(&w->buf[i]);
    }
    if (translucent) wl_surface_set_opaque_region(w->surf, NULL);
}
