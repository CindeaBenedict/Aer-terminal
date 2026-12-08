/* Minimal dependency-free D-Bus session-bus client (no libdbus/sd-bus).
 *
 * Purpose: desktop notifications (org.freedesktop.Notifications.Notify) and
 * following the XDG Settings portal colour-scheme preference.
 *
 * Event-loop integration (single-threaded, non-blocking, lazy):
 *   - Nothing happens until the first aer_dbus_notify()/aer_dbus_watch_scheme().
 *   - Those calls (and aer_dbus_dispatch) may open, change or close the socket.
 *     After each of them the owner re-reads aer_dbus_fd()/aer_dbus_events() and
 *     updates its epoll registration (ADD when fd changes from -1, MOD when only
 *     the events change, DEL when it becomes -1).
 *   - Call aer_dbus_dispatch(d, revents) when epoll reports the fd.
 *   - The on_scheme callback runs inside aer_dbus_dispatch; it must not call any
 *     aer_dbus function.
 *   - A connection that has not finished authentication and Hello within 5 s is
 *     dropped by the next call.
 * Everything received is untrusted and validated; any protocol error closes the
 * connection (aer_dbus_last_error() says why); a later call reconnects, rate
 * limited to one attempt per 5 s after a failure.
 */
#ifndef AER_DBUS_H
#define AER_DBUS_H

#include <stddef.h>
#include <stdint.h>
#include <sys/epoll.h>
#include <sys/socket.h>
#include <sys/un.h>

#define AER_DBUS_MAX_MSG (1u << 20)    /* total message bytes accepted/sent */
#define AER_DBUS_MAX_SUMMARY 256u      /* bytes, after sanitizing */
#define AER_DBUS_MAX_BODY 1024u

#ifndef AER_SCHEME_DEFINED
#define AER_SCHEME_DEFINED
enum { AER_SCHEME_NONE = 0, AER_SCHEME_DARK = 1, AER_SCHEME_LIGHT = 2 };
#endif

typedef struct aer_dbus aer_dbus;

/* ---- Public API ---- */
aer_dbus *aer_dbus_new(void (*on_scheme)(void *ud, int scheme), void *ud);
void aer_dbus_free(aer_dbus *d);
int aer_dbus_fd(const aer_dbus *d);          /* -1 while not connected */
uint32_t aer_dbus_events(const aer_dbus *d); /* EPOLLIN | optional EPOLLOUT; 0 if no fd */
void aer_dbus_dispatch(aer_dbus *d, uint32_t revents);
/* Sanitizes (UTF-8, no C0/C1, summary<=256 B, body<=1024 B) and sends; queued
 * (max 8, oldest notification dropped) until connected. 0 ok, -1 not possible now. */
int aer_dbus_notify(aer_dbus *d, const char *summary, const char *body);
/* ReadOne (fallback Read) of org.freedesktop.appearance color-scheme plus
 * AddMatch for SettingChanged; re-armed automatically after a reconnect. */
int aer_dbus_watch_scheme(aer_dbus *d);
const char *aer_dbus_last_error(const aer_dbus *d); /* NULL if none */

/* ---- Wire layer, exposed for tests and the fuzz target ---- */
enum { AER_DBUS_CALL = 1, AER_DBUS_RETURN = 2, AER_DBUS_ERROR = 3, AER_DBUS_SIGNAL = 4 };

typedef struct {
  uint8_t type, flags;
  uint32_t serial, reply_serial; /* reply_serial 0 when absent */
  const char *path, *iface, *member, *error, *dest, *sender; /* NULL if absent */
  const char *sig;                                           /* "" if absent */
  const uint8_t *body;
  size_t body_len;
} aer_dbus_msg;

/* 1 parsed (*consumed set), 0 need more bytes, -1 malformed. Strings point into buf. */
int aer_dbus_msg_parse(const uint8_t *buf, size_t len, aer_dbus_msg *m, size_t *consumed);
/* Full structural validation of the body against m->sig: 0 ok, -1 malformed. */
int aer_dbus_body_check(const aer_dbus_msg *m);
/* Reply of ReadOne/Read: v(u) or v(v(u)). 1 -> *scheme set, 0 other shape, -1 malformed. */
int aer_dbus_parse_scheme_reply(const aer_dbus_msg *m, int *scheme);
/* SettingChanged(ssv) for appearance/color-scheme. 1 -> *scheme, 0 ignore, -1 malformed. */
int aer_dbus_parse_setting_changed(const aer_dbus_msg *m, int *scheme);

/* Builders return the message length, or 0 if cap is too small. */
size_t aer_dbus_build_hello(uint8_t *out, size_t cap, uint32_t serial);
size_t aer_dbus_build_notify(uint8_t *out, size_t cap, uint32_t serial, const char *summary,
                             const char *body); /* texts must already be sanitized */
size_t aer_dbus_build_read_one(uint8_t *out, size_t cap, uint32_t serial, int legacy_read);
size_t aer_dbus_build_add_match(uint8_t *out, size_t cap, uint32_t serial);
size_t aer_dbus_build_get_id(uint8_t *out, size_t cap, uint32_t serial);

size_t aer_dbus_sanitize(char *out, size_t cap, const char *in, size_t max_bytes);
/* As above, then &, < and > become entities (never split): for a notification body. */
size_t aer_dbus_sanitize_markup(char *out, size_t cap, const char *in, size_t max_bytes);
int aer_dbus_parse_address(const char *addr, struct sockaddr_un *sa, socklen_t *slen);

/* ---- Test hooks ---- */
aer_dbus *aer_dbus_new_with_fd(void (*on_scheme)(void *ud, int scheme), void *ud, int fd);
int aer_dbus_ping(aer_dbus *d);            /* queue read-only org.freedesktop.DBus.GetId */
int aer_dbus_ping_done(const aer_dbus *d); /* 1 valid reply, -1 failed, 0 pending */

#endif
