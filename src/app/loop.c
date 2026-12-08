#include "loop.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#if defined(__linux__)
#include <sys/epoll.h>
#include <sys/inotify.h>
#include <sys/signalfd.h>
#include <sys/timerfd.h>
#define AER_EPOLL 1
#elif defined(__APPLE__) || defined(__FreeBSD__) || defined(__OpenBSD__) || defined(__NetBSD__)
#include <sys/event.h>
#include <sys/time.h>
#define AER_KQUEUE 1
#else
#error "aer: no event loop backend for this platform"
#endif

enum { K_FD, K_TIMER, K_SIGNAL, K_FILE };

static struct aer_loop_slot *find(aer_loop *l, int fd, int kind)
{
    for (int i = 0; i < AER_LOOP_MAX_FDS; i++)
        if (l->slots[i].fd == fd && (fd < 0 || l->slots[i].kind == kind)) return &l->slots[i];
    return NULL;
}

static void slot_clear(struct aer_loop_slot *s) { *s = (struct aer_loop_slot){ -1, 0, 0, NULL, NULL }; }

void aer_loop_set_wait(aer_loop *l, aer_loop_wait_fn wait, void *ctx)
{
    l->wait = wait;
    l->wait_ctx = ctx;
}

#ifdef AER_EPOLL

int aer_loop_init(aer_loop *l)
{
    memset(l, 0, sizeof *l);
    for (int i = 0; i < AER_LOOP_MAX_FDS; i++) slot_clear(&l->slots[i]);
    l->file_dir = l->file_fd = -1;
    l->fd = epoll_create1(EPOLL_CLOEXEC);
    return l->fd < 0 ? -1 : 0;
}

static int reg(aer_loop *l, int fd, int kind, uint32_t events, aer_loop_cb cb, void *ctx)
{
    struct aer_loop_slot *s = find(l, -1, 0);
    if (!s || fd < 0 || (kind == K_FD && find(l, fd, K_FD))) return -1;
    struct epoll_event ev = { .events = events, .data.ptr = s };
    if (epoll_ctl(l->fd, EPOLL_CTL_ADD, fd, &ev) < 0) return -1;
    *s = (struct aer_loop_slot){ fd, (uint8_t)kind, events, cb, ctx };
    return 0;
}

static void unreg(aer_loop *l, struct aer_loop_slot *s, bool close_fd)
{
    epoll_ctl(l->fd, EPOLL_CTL_DEL, s->fd, NULL);
    if (close_fd) close(s->fd);
    slot_clear(s);
}

void aer_loop_fini(aer_loop *l)
{
    for (int i = 0; i < AER_LOOP_MAX_FDS; i++) /* fds the loop created itself */
        if (l->slots[i].fd >= 0 && l->slots[i].kind != K_FD) close(l->slots[i].fd);
    if (l->fd >= 0) close(l->fd);
    l->fd = -1;
}

int aer_loop_add(aer_loop *l, int fd, uint32_t events, aer_loop_cb cb, void *ctx)
{
    return reg(l, fd, K_FD, events, cb, ctx);
}

int aer_loop_mod(aer_loop *l, int fd, uint32_t events)
{
    struct aer_loop_slot *s = find(l, fd, K_FD);
    if (!s) return -1;
    struct epoll_event ev = { .events = events, .data.ptr = s };
    if (epoll_ctl(l->fd, EPOLL_CTL_MOD, fd, &ev) < 0) return -1;
    s->events = events;
    return 0;
}

void aer_loop_del(aer_loop *l, int fd)
{
    struct aer_loop_slot *s = find(l, fd, K_FD);
    if (s) unreg(l, s, false);
}

int aer_loop_timer_add(aer_loop *l, aer_loop_cb cb, void *ctx)
{
    int fd = timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC);
    if (fd < 0) return -1;
    if (reg(l, fd, K_TIMER, EPOLLIN, cb, ctx) < 0) { close(fd); return -1; }
    return fd;
}

void aer_loop_timer_set(aer_loop *l, int id, uint32_t ms, bool repeat)
{
    if (!find(l, id, K_TIMER)) return;
    struct timespec v = { (time_t)(ms / 1000), (long)(ms % 1000) * 1000000L };
    struct itimerspec its = { .it_value = v };
    if (repeat) its.it_interval = v;
    timerfd_settime(id, 0, &its, NULL);
}

void aer_loop_timer_del(aer_loop *l, int id)
{
    struct aer_loop_slot *s = find(l, id, K_TIMER);
    if (s) unreg(l, s, true);
}

int aer_loop_signals(aer_loop *l, const int *sigs, int n, aer_loop_signal_cb cb, void *ctx)
{
    if (l->sig_cb) return -1;
    sigset_t mask;
    sigemptyset(&mask);
    for (int i = 0; i < n; i++) sigaddset(&mask, sigs[i]);
    if (sigprocmask(SIG_BLOCK, &mask, NULL) < 0) return -1;
    int fd = signalfd(-1, &mask, SFD_NONBLOCK | SFD_CLOEXEC);
    if (fd < 0) return -1;
    if (reg(l, fd, K_SIGNAL, EPOLLIN, NULL, NULL) < 0) { close(fd); return -1; }
    l->sig_cb = cb;
    l->sig_ctx = ctx;
    return 0;
}

int aer_loop_watch_file(aer_loop *l, const char *path, aer_loop_file_cb cb, void *ctx)
{
    if (l->file_cb || snprintf(l->file_path, sizeof l->file_path, "%s", path) >= (int)sizeof l->file_path) return -1;
    char dir[sizeof l->file_path];
    memcpy(dir, l->file_path, sizeof dir);
    char *slash = strrchr(dir, '/');
    if (!slash) return -1;
    *slash = '\0';
    int fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (fd < 0) return -1;
    if (inotify_add_watch(fd, *dir ? dir : "/", IN_CLOSE_WRITE | IN_MOVED_TO | IN_CREATE) < 0 ||
        reg(l, fd, K_FILE, EPOLLIN, NULL, NULL) < 0) {
        close(fd);
        return -1;
    }
    l->file_dir = fd;
    l->file_cb = cb;
    l->file_ctx = ctx;
    return 0;
}

static void dispatch(aer_loop *l, struct aer_loop_slot *s, uint32_t events)
{
    switch (s->kind) {
    case K_FD:
        s->cb(s->ctx, s->fd, events);
        break;
    case K_TIMER: {
        uint64_t n;
        if (read(s->fd, &n, sizeof n) == (ssize_t)sizeof n) s->cb(s->ctx, s->fd, AER_EV_IN);
        break;
    }
    case K_SIGNAL: {
        struct signalfd_siginfo si;
        int fd = s->fd;
        while (read(fd, &si, sizeof si) == (ssize_t)sizeof si) l->sig_cb(l->sig_ctx, (int)si.ssi_signo);
        break;
    }
    case K_FILE: {
        char buf[4096] __attribute__((aligned(__alignof__(struct inotify_event))));
        const char *base = strrchr(l->file_path, '/') + 1;
        bool hit = false;
        ssize_t n;
        while ((n = read(s->fd, buf, sizeof buf)) > 0)
            for (char *p = buf; p + sizeof(struct inotify_event) <= buf + n;) {
                struct inotify_event *e = (struct inotify_event *)p;
                if (e->len && !strcmp(e->name, base)) hit = true;
                p += sizeof *e + e->len;
            }
        if (hit) l->file_cb(l->file_ctx);
        break;
    }
    }
}

int aer_loop_run_once(aer_loop *l, int timeout_ms)
{
    if (l->wait) {
        if (l->wait(l->wait_ctx, l->fd, timeout_ms) < 0) return -1;
        timeout_ms = 0;
    }
    struct epoll_event evs[16];
    int n = epoll_wait(l->fd, evs, 16, timeout_ms);
    if (n < 0) return errno == EINTR ? 0 : -1;
    for (int i = 0; i < n; i++) {
        struct aer_loop_slot *s = evs[i].data.ptr;
        /* A callback may delete other slots; deleted slots have fd -1. */
        if (s->fd >= 0) dispatch(l, s, evs[i].events);
    }
    return n;
}

#endif /* AER_EPOLL */

#ifdef AER_KQUEUE

/* One kqueue holds every source. Timer idents are slot indices (EVFILT_TIMER idents are a
 * separate namespace from fds); a timer's slot.fd is TIMER_BASE + index so it never
 * collides with a real fd in find(). */
#define TIMER_BASE (INT_MAX - AER_LOOP_MAX_FDS)

static int kev(aer_loop *l, uintptr_t ident, int16_t filter, uint16_t flags, uint32_t fflags, intptr_t data, void *ud)
{
    struct kevent k;
    EV_SET(&k, ident, filter, flags, fflags, data, ud);
    return kevent(l->fd, &k, 1, NULL, 0, NULL);
}

int aer_loop_init(aer_loop *l)
{
    memset(l, 0, sizeof *l);
    for (int i = 0; i < AER_LOOP_MAX_FDS; i++) slot_clear(&l->slots[i]);
    l->file_dir = l->file_fd = -1;
    l->fd = kqueue();
    if (l->fd < 0) return -1;
    fcntl(l->fd, F_SETFD, FD_CLOEXEC);
    return 0;
}

void aer_loop_fini(aer_loop *l)
{
    if (l->file_dir >= 0) close(l->file_dir);
    if (l->file_fd >= 0) close(l->file_fd);
    if (l->fd >= 0) close(l->fd); /* drops every registered filter */
    l->fd = l->file_dir = l->file_fd = -1;
}

/* Bring the kernel's read/write filters of s in line with events. */
static int sync_fd(aer_loop *l, struct aer_loop_slot *s, uint32_t events)
{
    uint32_t old = s->events;
    if ((events ^ old) & AER_EV_IN &&
        kev(l, (uintptr_t)s->fd, EVFILT_READ, (events & AER_EV_IN) ? EV_ADD : EV_DELETE, 0, 0, s) < 0 &&
        (events & AER_EV_IN))
        return -1;
    if ((events ^ old) & AER_EV_OUT &&
        kev(l, (uintptr_t)s->fd, EVFILT_WRITE, (events & AER_EV_OUT) ? EV_ADD : EV_DELETE, 0, 0, s) < 0 &&
        (events & AER_EV_OUT))
        return -1;
    s->events = events;
    return 0;
}

int aer_loop_add(aer_loop *l, int fd, uint32_t events, aer_loop_cb cb, void *ctx)
{
    struct aer_loop_slot *s = find(l, -1, 0);
    if (!s || fd < 0 || find(l, fd, K_FD)) return -1;
    *s = (struct aer_loop_slot){ fd, K_FD, 0, cb, ctx };
    /* A slot with no filter still gets EOF/error through a read filter, as epoll reports HUP/ERR
     * unasked; register it so a peer hang-up is noticed. */
    if (sync_fd(l, s, events | AER_EV_IN) < 0) { slot_clear(s); return -1; }
    s->events = events | AER_EV_IN;
    return 0;
}

int aer_loop_mod(aer_loop *l, int fd, uint32_t events)
{
    struct aer_loop_slot *s = find(l, fd, K_FD);
    return s ? sync_fd(l, s, events | AER_EV_IN) : -1;
}

void aer_loop_del(aer_loop *l, int fd)
{
    struct aer_loop_slot *s = find(l, fd, K_FD);
    if (!s) return;
    sync_fd(l, s, 0);
    slot_clear(s);
}

int aer_loop_timer_add(aer_loop *l, aer_loop_cb cb, void *ctx)
{
    struct aer_loop_slot *s = find(l, -1, 0);
    if (!s) return -1;
    int id = TIMER_BASE + (int)(s - l->slots);
    *s = (struct aer_loop_slot){ id, K_TIMER, 0, cb, ctx };
    return id;
}

void aer_loop_timer_set(aer_loop *l, int id, uint32_t ms, bool repeat)
{
    struct aer_loop_slot *s = find(l, id, K_TIMER);
    if (!s) return;
    uintptr_t ident = (uintptr_t)(s - l->slots);
    if (s->events) kev(l, ident, EVFILT_TIMER, EV_DELETE, 0, 0, NULL);
    s->events = 0;
    if (!ms) return;
    /* data is milliseconds by default; EV_ONESHOT for single expiries. */
    if (kev(l, ident, EVFILT_TIMER, (uint16_t)(EV_ADD | (repeat ? 0 : EV_ONESHOT)), 0, (intptr_t)ms, s) == 0)
        s->events = repeat ? 2u : 1u;
}

void aer_loop_timer_del(aer_loop *l, int id)
{
    struct aer_loop_slot *s = find(l, id, K_TIMER);
    if (!s) return;
    aer_loop_timer_set(l, id, 0, false);
    slot_clear(s);
}

int aer_loop_signals(aer_loop *l, const int *sigs, int n, aer_loop_signal_cb cb, void *ctx)
{
    if (l->sig_cb) return -1;
    for (int i = 0; i < n; i++) {
        /* EVFILT_SIGNAL records delivery attempts even for ignored signals. SIGCHLD stays
         * default (ignoring it would auto-reap children). */
        if (sigs[i] != SIGCHLD) signal(sigs[i], SIG_IGN);
        if (kev(l, (uintptr_t)sigs[i], EVFILT_SIGNAL, EV_ADD, 0, 0, NULL) < 0) return -1;
    }
    l->sig_cb = cb;
    l->sig_ctx = ctx;
    return 0;
}

static int vnode_open(const char *path)
{
#ifdef O_EVTONLY
    return open(path, O_EVTONLY | O_CLOEXEC); /* does not keep the volume busy */
#else
    return open(path, O_RDONLY | O_CLOEXEC);
#endif
}

/* (Re)arm the file filter; the file may not exist yet (the directory filter covers creation). */
static void watch_file_fd(aer_loop *l)
{
    if (l->file_fd >= 0) close(l->file_fd); /* closing drops its filter */
    l->file_fd = vnode_open(l->file_path);
    if (l->file_fd >= 0)
        kev(l, (uintptr_t)l->file_fd, EVFILT_VNODE, EV_ADD | EV_CLEAR,
            NOTE_WRITE | NOTE_EXTEND | NOTE_DELETE | NOTE_RENAME | NOTE_ATTRIB, 0, NULL);
}

int aer_loop_watch_file(aer_loop *l, const char *path, aer_loop_file_cb cb, void *ctx)
{
    if (l->file_cb || snprintf(l->file_path, sizeof l->file_path, "%s", path) >= (int)sizeof l->file_path) return -1;
    char dir[sizeof l->file_path];
    memcpy(dir, l->file_path, sizeof dir);
    char *slash = strrchr(dir, '/');
    if (!slash) return -1;
    *slash = '\0';
    l->file_dir = vnode_open(*dir ? dir : "/");
    if (l->file_dir < 0) return -1;
    /* A directory's NOTE_WRITE fires when an entry is created, removed or renamed into it. */
    if (kev(l, (uintptr_t)l->file_dir, EVFILT_VNODE, EV_ADD | EV_CLEAR, NOTE_WRITE, 0, NULL) < 0) {
        close(l->file_dir);
        l->file_dir = -1;
        return -1;
    }
    watch_file_fd(l);
    l->file_cb = cb;
    l->file_ctx = ctx;
    return 0;
}

int aer_loop_run_once(aer_loop *l, int timeout_ms)
{
    if (l->wait) {
        if (l->wait(l->wait_ctx, l->fd, timeout_ms) < 0) return -1;
        timeout_ms = 0;
    }
    struct kevent evs[16];
    struct timespec ts = { timeout_ms / 1000, (long)(timeout_ms % 1000) * 1000000L };
    int n = kevent(l->fd, NULL, 0, evs, 16, timeout_ms < 0 ? NULL : &ts);
    if (n < 0) return errno == EINTR ? 0 : -1;
    bool file_hit = false;
    for (int i = 0; i < n; i++) {
        struct kevent *k = &evs[i];
        if (k->filter == EVFILT_SIGNAL) {
            if (l->sig_cb) l->sig_cb(l->sig_ctx, (int)k->ident);
            continue;
        }
        if (k->filter == EVFILT_VNODE) {
            file_hit = true;
            continue;
        }
        struct aer_loop_slot *s = k->udata;
        if (!s || s->fd < 0) continue; /* deleted by an earlier callback in this batch */
        if (k->filter == EVFILT_TIMER) {
            if (s->kind == K_TIMER && s->cb) {
                if (s->events == 1u) s->events = 0; /* one-shot expired */
                s->cb(s->ctx, s->fd, AER_EV_IN);
            }
            continue;
        }
        if (s->kind != K_FD || (uintptr_t)s->fd != k->ident) continue; /* slot reused this batch */
        uint32_t ev = k->filter == EVFILT_WRITE ? AER_EV_OUT : AER_EV_IN;
        if (k->flags & EV_EOF) ev |= AER_EV_HUP;
        if (k->flags & EV_ERROR) ev |= AER_EV_ERR;
        s->cb(s->ctx, s->fd, ev);
    }
    if (file_hit && l->file_cb) {
        watch_file_fd(l); /* the file may have been replaced by rename */
        l->file_cb(l->file_ctx);
    }
    return n;
}

#endif /* AER_KQUEUE */
