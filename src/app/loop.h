/* Minimal event loop: fds, timers, signals and one file watch, dispatched to callbacks. Single
 * thread. Backends: epoll + timerfd + signalfd + inotify on Linux, one kqueue on macOS/BSD (see
 * docs/engineering/MACOS-PORT.md §3). Nothing wakes the process unless a source is ready. */
#ifndef AER_LOOP_H
#define AER_LOOP_H
#include <stdbool.h>
#include <stdint.h>

#define AER_LOOP_MAX_FDS 64

/* Event bits (equal to the epoll values, so Linux needs no translation). */
enum { AER_EV_IN = 0x1, AER_EV_OUT = 0x4, AER_EV_ERR = 0x8, AER_EV_HUP = 0x10 };

/* fd callbacks get the fd and AER_EV_* bits; timer callbacks get the timer id and AER_EV_IN. */
typedef void (*aer_loop_cb)(void *ctx, int fd, uint32_t events);
typedef void (*aer_loop_signal_cb)(void *ctx, int signo);
typedef void (*aer_loop_file_cb)(void *ctx);
/* Platform wait (macOS: the AppKit run loop): block until fd is readable, a platform event was
 * handled or timeout_ms passed (-1 = forever). Returns -1 on a fatal error. */
typedef int (*aer_loop_wait_fn)(void *ctx, int fd, int timeout_ms);

typedef struct aer_loop {
    int fd;                 /* epoll or kqueue descriptor */
    bool quit;
    aer_loop_signal_cb sig_cb;
    void *sig_ctx;
    aer_loop_file_cb file_cb;
    void *file_ctx;
    int file_dir, file_fd;  /* watched directory and file (kqueue); inotify fd in file_dir (Linux) */
    char file_path[1024];
    aer_loop_wait_fn wait;
    void *wait_ctx;
    struct aer_loop_slot { int fd; uint8_t kind; uint32_t events; aer_loop_cb cb; void *ctx; } slots[AER_LOOP_MAX_FDS];
} aer_loop;

int aer_loop_init(aer_loop *l);
void aer_loop_fini(aer_loop *l);
/* Watch fd for AER_EV_IN/AER_EV_OUT (ERR/HUP are always reported). Returns 0 or -1. */
int aer_loop_add(aer_loop *l, int fd, uint32_t events, aer_loop_cb cb, void *ctx);
int aer_loop_mod(aer_loop *l, int fd, uint32_t events);
void aer_loop_del(aer_loop *l, int fd);

/* Timers: created disarmed. Returns an id >= 0, or -1. set: first expiry after ms (0 disarms);
 * repeat: then every ms. A callback runs once per wakeup even if several periods passed. */
int aer_loop_timer_add(aer_loop *l, aer_loop_cb cb, void *ctx);
void aer_loop_timer_set(aer_loop *l, int id, uint32_t ms, bool repeat);
void aer_loop_timer_del(aer_loop *l, int id);

/* Deliver sigs[0..n) through the loop instead of handlers; call before spawning children (the
 * Linux backend blocks them; children reset their mask). SIGCHLD keeps its default disposition
 * so waitpid still sees exit statuses. One registration per loop. Returns 0 or -1. */
int aer_loop_signals(aer_loop *l, const int *sigs, int n, aer_loop_signal_cb cb, void *ctx);

/* Call cb after the file at path may have changed: written, replaced by rename, or created (its
 * directory must exist). One watch per loop. Returns 0 or -1. */
int aer_loop_watch_file(aer_loop *l, const char *path, aer_loop_file_cb cb, void *ctx);

/* Install a platform wait (see aer_loop_wait_fn); NULL restores the plain kernel wait. */
void aer_loop_set_wait(aer_loop *l, aer_loop_wait_fn wait, void *ctx);

/* Wait once (timeout_ms -1 = forever) and dispatch. Returns events dispatched, -1 on error. */
int aer_loop_run_once(aer_loop *l, int timeout_ms);

#endif
