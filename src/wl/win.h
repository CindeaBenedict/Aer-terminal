/* Native window: platform-neutral interface (Wayland now, X11 later implements the same).
 * Coordinates in callbacks are logical pixels; drawing happens in device pixels
 * (logical * scale, scale may be fractional). Single-threaded; the owner polls nt_win_fd(). */
#ifndef NT_WIN_H
#define NT_WIN_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "nt/render.h"

typedef struct nt_win nt_win;

enum nt_ptr_shape { NT_PTR_DEFAULT, NT_PTR_TEXT, NT_PTR_HAND, NT_PTR_RESIZE_N, NT_PTR_RESIZE_S,
                    NT_PTR_RESIZE_E, NT_PTR_RESIZE_W, NT_PTR_RESIZE_NE, NT_PTR_RESIZE_NW,
                    NT_PTR_RESIZE_SE, NT_PTR_RESIZE_SW, NT_PTR_RESIZE_COL, NT_PTR_RESIZE_ROW };
enum nt_edge { NT_EDGE_NONE = 0, NT_EDGE_TOP = 1, NT_EDGE_BOTTOM = 2, NT_EDGE_LEFT = 4,
               NT_EDGE_RIGHT = 8 }; /* combinable for corners */
enum nt_ptr_ev { NT_PTR_ENTER, NT_PTR_LEAVE, NT_PTR_MOTION, NT_PTR_PRESS, NT_PTR_RELEASE };
enum { NT_BTN_LEFT = 1, NT_BTN_MIDDLE = 2, NT_BTN_RIGHT = 3 };

typedef struct nt_win_state {
    int w, h;          /* logical size */
    double scale;      /* device pixels per logical pixel */
    bool maximized, fullscreen, activated, tiled;
    bool ssd;          /* compositor draws decorations */
} nt_win_state;

typedef struct nt_win_handler {
    void *ud;
    void (*configure)(void *ud, const nt_win_state *st); /* size/scale/state changed */
    void (*close)(void *ud);                              /* user asked to close */
    void (*key)(void *ud, uint32_t keysym, const char *text, size_t len, unsigned mods); /* press/repeat */
    void (*focus)(void *ud, bool in);
    void (*pointer)(void *ud, enum nt_ptr_ev ev, double x, double y, int button, unsigned mods);
    void (*scroll)(void *ud, double x, double y, double lines, unsigned mods); /* lines > 0 = down */
    void (*frame)(void *ud);                              /* compositor wants a new frame */
    void (*paste)(void *ud, const char *data, size_t len); /* clipboard data arrived */
    /* Window needs fd polled (add) or no longer (remove); call nt_win_fd_ready when readable. */
    void (*watch_fd)(void *ud, int fd, bool add);
} nt_win_handler;

/* Connect and create a toplevel. w/h: initial logical size. NULL on failure (no compositor). */
nt_win *nt_win_open(const nt_win_handler *hd, const char *app_id, const char *title, int width,
                    int height, bool translucent);
void nt_win_destroy(nt_win *w);
/* Returns before the initial configure: it is delivered by nt_win_dispatch. Until then the
 * initial logical size may be replaced (e.g. once font metrics are known). */
void nt_win_set_size_hint(nt_win *w, int width, int height);

/* Event loop integration. */
int nt_win_fd(const nt_win *w);        /* display connection fd: poll for input */
int nt_win_timer_fd(const nt_win *w);  /* key-repeat timer fd */
int nt_win_prepare(nt_win *w);         /* before polling; returns -1 if the connection died */
int nt_win_dispatch(nt_win *w, bool readable); /* after polling; -1 if the connection died */
void nt_win_timer(nt_win *w);          /* timer fd readable */
void nt_win_fd_ready(nt_win *w, int fd); /* an fd from watch_fd became readable */

const nt_win_state *nt_win_get_state(const nt_win *w);
bool nt_win_has_ssd(const nt_win *w);  /* compositor draws decorations */

/* Drawing. begin returns a canvas in device pixels and the frame id this buffer last showed
 * (0 = contents undefined: redraw everything). damage in device pixels. commit presents. */
nt_canvas *nt_win_begin(nt_win *w, uint64_t *last_frame);
void nt_win_damage(nt_win *w, int x, int y, int width, int height);
void nt_win_commit(nt_win *w, uint64_t frame_id);
bool nt_win_frame_pending(const nt_win *w);

void nt_win_set_title(nt_win *w, const char *title);
/* Switch between opaque (XRGB) and translucent (ARGB) buffers; takes effect next frame. */
void nt_win_set_translucent(nt_win *w, bool translucent);
void nt_win_set_pointer(nt_win *w, enum nt_ptr_shape s);
void nt_win_begin_move(nt_win *w);
void nt_win_begin_resize(nt_win *w, unsigned edges);
void nt_win_toggle_maximize(nt_win *w);
void nt_win_minimize(nt_win *w);

/* Clipboard: own the selection with UTF-8 text (copied); request paste (async -> handler.paste). */
void nt_win_set_clipboard(nt_win *w, const char *text, size_t len);
void nt_win_request_paste(nt_win *w);

#endif
