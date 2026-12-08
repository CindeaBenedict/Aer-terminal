/* aer_desktop over the session bus: keeps the loop registration in step with the connection
 * (it can open or close inside any aer_dbus call). */
#include "desktop.h"

#include <stdlib.h>

#include "dbus.h"

_Static_assert(AER_NOTE_MAX_TITLE == AER_DBUS_MAX_SUMMARY && AER_NOTE_MAX_BODY == AER_DBUS_MAX_BODY,
               "notification limits match the bus limits");

struct aer_desktop {
    aer_loop *loop;
    aer_dbus *bus;
    int fd; /* fd registered in the loop, -1 none */
    bool watched;
};

static void on_bus(void *ctx, int fd, uint32_t ev);

static void sync_fd(aer_desktop *d)
{
    int fd = aer_dbus_fd(d->bus);
    if (fd != d->fd && d->fd >= 0) aer_loop_del(d->loop, d->fd);
    if (fd >= 0) {
        uint32_t ev = aer_dbus_events(d->bus);
        if (fd != d->fd || aer_loop_mod(d->loop, fd, ev) < 0)
            if (aer_loop_add(d->loop, fd, ev, on_bus, d) < 0) fd = -1; /* fd table full: bus unused */
    }
    d->fd = fd;
}

static void on_bus(void *ctx, int fd, uint32_t ev)
{
    aer_desktop *d = ctx;
    (void)fd;
    aer_dbus_dispatch(d->bus, ev);
    sync_fd(d);
}

aer_desktop *aer_desktop_new(aer_loop *loop, aer_desktop_scheme_cb on_scheme, void *ud)
{
    aer_desktop *d = calloc(1, sizeof *d);
    if (!d) return NULL;
    d->loop = loop;
    d->fd = -1;
    if (!(d->bus = aer_dbus_new(on_scheme, ud))) { free(d); return NULL; }
    return d;
}

void aer_desktop_free(aer_desktop *d)
{
    if (!d) return;
    if (d->fd >= 0) aer_loop_del(d->loop, d->fd);
    aer_dbus_free(d->bus); /* closes its socket */
    free(d);
}

int aer_desktop_watch_scheme(aer_desktop *d)
{
    if (d->watched) return 0;
    int r = aer_dbus_watch_scheme(d->bus);
    if (r == 0) d->watched = true;
    sync_fd(d);
    return r;
}

void aer_desktop_notify(aer_desktop *d, const char *title, const char *body)
{
    aer_dbus_notify(d->bus, title, body);
    sync_fd(d);
}
