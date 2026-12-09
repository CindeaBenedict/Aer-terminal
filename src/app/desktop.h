/* Desktop services outside the window: notifications and the system dark/light preference.
 * Linux: session D-Bus (src/platform/linux/dbus/desktop_dbus.c). macOS: UserNotifications and AppKit
 * appearance (src/platform/macos/desktop_mac.m). Created lazily, off the startup path. */
#ifndef AER_DESKTOP_H
#define AER_DESKTOP_H
#include "loop.h"

typedef struct aer_desktop aer_desktop;

#ifndef AER_SCHEME_DEFINED
#define AER_SCHEME_DEFINED
enum { AER_SCHEME_NONE = 0, AER_SCHEME_DARK = 1, AER_SCHEME_LIGHT = 2 };
#endif

/* Notification text limits (bytes); longer text is cut by the caller. */
#define AER_NOTE_MAX_TITLE 256u
#define AER_NOTE_MAX_BODY 1024u

/* Colour scheme values: 0 no preference, 1 dark, 2 light (XDG portal numbering). The callback
 * runs from the event loop and may be called again with the same value. */
typedef void (*aer_desktop_scheme_cb)(void *ud, int scheme);

/* Nothing is connected until the first notify or watch call. NULL on allocation failure. */
aer_desktop *aer_desktop_new(aer_loop *loop, aer_desktop_scheme_cb on_scheme, void *ud);
void aer_desktop_free(aer_desktop *d);
/* Start following the system preference (reports the current value once known). 0 or -1. */
int aer_desktop_watch_scheme(aer_desktop *d);
/* Show a notification; best effort, never blocks. */
void aer_desktop_notify(aer_desktop *d, const char *title, const char *body);

#endif
