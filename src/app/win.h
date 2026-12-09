/* Native window: platform-neutral interface (Wayland now, X11 later implements the same).
 * Coordinates in callbacks are logical pixels; drawing happens in device pixels
 * (logical * scale, scale may be fractional). Single-threaded; the owner polls aer_win_fd(). */
#ifndef AER_WIN_H
#define AER_WIN_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "aer/key.h"
#include "aer/render.h"

typedef struct aer_win aer_win;

enum aer_ptr_shape { AER_PTR_DEFAULT, AER_PTR_TEXT, AER_PTR_HAND, AER_PTR_RESIZE_N, AER_PTR_RESIZE_S,
                    AER_PTR_RESIZE_E, AER_PTR_RESIZE_W, AER_PTR_RESIZE_NE, AER_PTR_RESIZE_NW,
                    AER_PTR_RESIZE_SE, AER_PTR_RESIZE_SW, AER_PTR_RESIZE_COL, AER_PTR_RESIZE_ROW };
enum aer_edge { AER_EDGE_NONE = 0, AER_EDGE_TOP = 1, AER_EDGE_BOTTOM = 2, AER_EDGE_LEFT = 4,
               AER_EDGE_RIGHT = 8 }; /* combinable for corners */
enum aer_ptr_ev { AER_PTR_ENTER, AER_PTR_LEAVE, AER_PTR_MOTION, AER_PTR_PRESS, AER_PTR_RELEASE };
enum { AER_BTN_LEFT = 1, AER_BTN_MIDDLE = 2, AER_BTN_RIGHT = 3 };

typedef struct aer_win_state {
    int w, h;          /* logical size */
    double scale;      /* device pixels per logical pixel */
    bool maximized, fullscreen, activated, tiled;
    bool ssd;          /* compositor draws decorations */
    /* The platform draws the window controls inside our title bar and resizes at the edges
     * (macOS traffic lights): the app draws no min/max/close and keeps inset_left logical px
     * free at the left of the bar. */
    bool native_controls;
    int inset_left;
} aer_win_state;

enum { AER_WATCH_IN = 1, AER_WATCH_OUT = 2 };

typedef struct aer_win_handler {
    void *ud;
    void (*configure)(void *ud, const aer_win_state *st); /* size/scale/state changed */
    void (*close)(void *ud);                              /* user asked to close */
    void (*key)(void *ud, const aer_key_event *ev); /* press, repeat and release */
    void (*focus)(void *ud, bool in);
    void (*pointer)(void *ud, enum aer_ptr_ev ev, double x, double y, int button, unsigned mods);
    void (*scroll)(void *ud, double x, double y, double lines, unsigned mods); /* lines > 0 = down */
    void (*frame)(void *ud);                              /* compositor wants a new frame */
    void (*paste)(void *ud, const char *data, size_t len); /* clipboard data arrived */
    /* Window needs fd polled for AER_WATCH_IN/OUT, or no longer (events 0); call
     * aer_win_fd_ready when it is ready. May be called again for the same fd to change events. */
    void (*watch_fd)(void *ud, int fd, unsigned events);
    /* Input method: text to type (no control characters), and the composition shown at the
     * cursor (len 0 = none; cursor = byte offset of the caret or -1). Both may be NULL. */
    void (*ime_commit)(void *ud, const char *text, size_t len);
    void (*ime_preedit)(void *ud, const char *text, size_t len, int cursor);
} aer_win_handler;

/* Connect and create a toplevel. w/h: initial logical size. NULL on failure (no compositor). */
aer_win *aer_win_open(const aer_win_handler *hd, const char *app_id, const char *title, int width,
                    int height, bool translucent);
void aer_win_destroy(aer_win *w);
/* Returns before the initial configure: it is delivered by aer_win_dispatch. Until then the
 * initial logical size may be replaced (e.g. once font metrics are known). */
void aer_win_set_size_hint(aer_win *w, int width, int height);

/* Event loop integration. */
int aer_win_fd(const aer_win *w);        /* display connection fd: poll for input */
int aer_win_timer_fd(const aer_win *w);  /* key-repeat timer fd */
int aer_win_prepare(aer_win *w);         /* before polling; returns -1 if the connection died */
int aer_win_dispatch(aer_win *w, bool readable); /* after polling; -1 if the connection died */
void aer_win_timer(aer_win *w);          /* timer fd readable */
void aer_win_fd_ready(aer_win *w, int fd); /* an fd from watch_fd became ready (or hung up) */

/* Hand the window the application's event loop. Backends whose events arrive on aer_win_fd
 * (Wayland) ignore it; backends with their own run loop (macOS) install a wait hook so PTYs,
 * timers and window events are served by one blocking wait. */
struct aer_loop;
void aer_win_bind_loop(aer_win *w, struct aer_loop *loop);

const aer_win_state *aer_win_get_state(const aer_win *w);
bool aer_win_has_ssd(const aer_win *w);  /* compositor draws decorations */

/* Drawing. begin returns a canvas in device pixels and the frame id this buffer last showed
 * (0 = contents undefined: redraw everything). damage in device pixels. commit presents. */
aer_canvas *aer_win_begin(aer_win *w, uint64_t *last_frame);
void aer_win_damage(aer_win *w, int x, int y, int width, int height);
void aer_win_commit(aer_win *w, uint64_t frame_id);
bool aer_win_frame_pending(const aer_win *w);

void aer_win_set_title(aer_win *w, const char *title);
/* Switch between opaque (XRGB) and translucent (ARGB) buffers; takes effect next frame. */
void aer_win_set_translucent(aer_win *w, bool translucent);
void aer_win_set_pointer(aer_win *w, enum aer_ptr_shape s);
void aer_win_begin_move(aer_win *w);
void aer_win_begin_resize(aer_win *w, unsigned edges);
void aer_win_toggle_maximize(aer_win *w);
void aer_win_minimize(aer_win *w);

/* Selections: own one with UTF-8 text (copied; a no-op if the compositor lacks it); request a
 * paste (async -> handler.paste). A primary paste falls back to the clipboard when the
 * compositor has no primary selection. */
enum aer_sel { AER_SEL_CLIPBOARD = 0, AER_SEL_PRIMARY = 1 };
void aer_win_set_selection(aer_win *w, enum aer_sel which, const char *text, size_t len);
void aer_win_request_paste(aer_win *w, enum aer_sel which);

/* Ask the compositor to draw the user's attention to the window (no focus change). */
void aer_win_request_attention(aer_win *w);

/* Where the text cursor is (surface-local logical px), so the input method places its popup. */
void aer_win_set_ime_rect(aer_win *w, int x, int y, int width, int height);

#endif
