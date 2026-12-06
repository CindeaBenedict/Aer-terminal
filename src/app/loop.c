#include "loop.h"

#include <errno.h>
#include <string.h>
#include <sys/epoll.h>
#include <unistd.h>

int air_loop_init(air_loop *l)
{
    memset(l, 0, sizeof *l);
    for (int i = 0; i < AIR_LOOP_MAX_FDS; i++) l->slots[i].fd = -1;
    l->epfd = epoll_create1(EPOLL_CLOEXEC);
    return l->epfd < 0 ? -1 : 0;
}

void air_loop_fini(air_loop *l)
{
    if (l->epfd >= 0) close(l->epfd);
    l->epfd = -1;
}

static struct air_loop_slot *find(air_loop *l, int fd)
{
    for (int i = 0; i < AIR_LOOP_MAX_FDS; i++)
        if (l->slots[i].fd == fd) return &l->slots[i];
    return NULL;
}

int air_loop_add(air_loop *l, int fd, uint32_t events, air_loop_cb cb, void *ctx)
{
    struct air_loop_slot *s = find(l, -1);
    if (!s || fd < 0) return -1;
    struct epoll_event ev = { .events = events, .data.ptr = s };
    if (epoll_ctl(l->epfd, EPOLL_CTL_ADD, fd, &ev) < 0) return -1;
    *s = (struct air_loop_slot){ fd, cb, ctx };
    return 0;
}

int air_loop_mod(air_loop *l, int fd, uint32_t events)
{
    struct air_loop_slot *s = find(l, fd);
    if (!s) return -1;
    struct epoll_event ev = { .events = events, .data.ptr = s };
    return epoll_ctl(l->epfd, EPOLL_CTL_MOD, fd, &ev);
}

void air_loop_del(air_loop *l, int fd)
{
    struct air_loop_slot *s = find(l, fd);
    if (!s) return;
    epoll_ctl(l->epfd, EPOLL_CTL_DEL, fd, NULL);
    s->fd = -1;
    s->cb = NULL;
}

int air_loop_run_once(air_loop *l, int timeout_ms)
{
    struct epoll_event evs[16];
    int n = epoll_wait(l->epfd, evs, 16, timeout_ms);
    if (n < 0) return errno == EINTR ? 0 : -1;
    for (int i = 0; i < n; i++) {
        struct air_loop_slot *s = evs[i].data.ptr;
        /* A callback may delete other slots; deleted slots have fd -1 / cb NULL. */
        if (s->fd >= 0 && s->cb) s->cb(s->ctx, s->fd, evs[i].events);
    }
    return n;
}
