/* Native window: platform-neutral interface (Wayland now, X11 later implements the same).
 * Coordinates in callbacks are logical pixels; drawing happens in device pixels
 * (logical * scale, scale may be fractional). Single-threaded; the owner polls air_win_fd(). */
#ifndef AIR_WIN_H
#define AIR_WIN_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "air/render.h"

typedef struct air_win air_win;

enum air_ptr_shape { AIR_PTR_DEFAULT, AIR_PTR_TEXT, AIR_PTR_HAND, AIR_PTR_RESIZE_N, AIR_PTR_RESIZE_S,
                    AIR_PTR_RESIZE_E, AIR_PTR_RESIZE_W, AIR_PTR_RESIZE_NE, AIR_PTR_RESIZE_NW,
                    AIR_PTR_RESIZE_SE, AIR_PTR_RESIZE_SW, AIR_PTR_RESIZE_COL, AIR_PTR_RESIZE_ROW };
enum air_edge { AIR_EDGE_NONE = 0, AIR_EDGE_TOP = 1, AIR_EDGE_BOTTOM = 2, AIR_EDGE_LEFT = 4,
               AIR_EDGE_RIGHT = 8 }; /* combinable for corners */
enum air_ptr_ev { AIR_PTR_ENTER, AIR_PTR_LEAVE, AIR_PTR_MOTION, AIR_PTR_PRESS, AIR_PTR_RELEASE };
enum { AIR_BTN_LEFT = 1, AIR_BTN_MIDDLE = 2, AIR_BTN_RIGHT = 3 };

typedef struct air_win_state {
    int w, h;          /* logical size */
    double scale;      /* device pixels per logical pixel */
    bool maximized, fullscreen, activated, tiled;
    bool ssd;          /* compositor draws decorations */
} air_win_state;

enum { AIR_WATCH_IN = 1, AIR_WATCH_OUT = 2 };

typedef struct air_win_handler {
    void *ud;
    void (*configure)(void *ud, const air_win_state *st); /* size/scale/state changed */
    void (*close)(void *ud);                              /* user asked to close */
    void (*key)(void *ud, uint32_t keysym, const char *text, size_t len, unsigned mods); /* press/repeat */
    void (*focus)(void *ud, bool in);
    void (*pointer)(void *ud, enum air_ptr_ev ev, double x, double y, int button, unsigned mods);
    void (*scroll)(void *ud, double x, double y, double lines, unsigned mods); /* lines > 0 = down */
    void (*frame)(void *ud);                              /* compositor wants a new frame */
    void (*paste)(void *ud, const char *data, size_t len); /* clipboard data arrived */
    /* Window needs fd polled for AIR_WATCH_IN/OUT, or no longer (events 0); call
     * air_win_fd_ready when it is ready. May be called again for the same fd to change events. */
    void (*watch_fd)(void *ud, int fd, unsigned events);
} air_win_handler;

/* Connect and create a toplevel. w/h: initial logical size. NULL on failure (no compositor). */
air_win *air_win_open(const air_win_handler *hd, const char *app_id, const char *title, int width,
                    int height, bool translucent);
void air_win_destroy(air_win *w);
/* Returns before the initial configure: it is delivered by air_win_dispatch. Until then the
 * initial logical size may be replaced (e.g. once font metrics are known). */
void air_win_set_size_hint(air_win *w, int width, int height);

/* Event loop integration. */
int air_win_fd(const air_win *w);        /* display connection fd: poll for input */
int air_win_timer_fd(const air_win *w);  /* key-repeat timer fd */
int air_win_prepare(air_win *w);         /* before polling; returns -1 if the connection died */
int air_win_dispatch(air_win *w, bool readable); /* after polling; -1 if the connection died */
void air_win_timer(air_win *w);          /* timer fd readable */
void air_win_fd_ready(air_win *w, int fd); /* an fd from watch_fd became ready (or hung up) */

const air_win_state *air_win_get_state(const air_win *w);
bool air_win_has_ssd(const air_win *w);  /* compositor draws decorations */

/* Drawing. begin returns a canvas in device pixels and the frame id this buffer last showed
 * (0 = contents undefined: redraw everything). damage in device pixels. commit presents. */
air_canvas *air_win_begin(air_win *w, uint64_t *last_frame);
void air_win_damage(air_win *w, int x, int y, int width, int height);
void air_win_commit(air_win *w, uint64_t frame_id);
bool air_win_frame_pending(const air_win *w);

void air_win_set_title(air_win *w, const char *title);
/* Switch between opaque (XRGB) and translucent (ARGB) buffers; takes effect next frame. */
void air_win_set_translucent(air_win *w, bool translucent);
void air_win_set_pointer(air_win *w, enum air_ptr_shape s);
void air_win_begin_move(air_win *w);
void air_win_begin_resize(air_win *w, unsigned edges);
void air_win_toggle_maximize(air_win *w);
void air_win_minimize(air_win *w);

/* Clipboard: own the selection with UTF-8 text (copied); request paste (async -> handler.paste). */
void air_win_set_clipboard(air_win *w, const char *text, size_t len);
void air_win_request_paste(air_win *w);

#endif
