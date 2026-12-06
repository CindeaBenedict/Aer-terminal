/* Minimal epoll dispatcher: fd -> callback. Single thread; no timers unless a timerfd is added. */
#ifndef AIR_LOOP_H
#define AIR_LOOP_H
#include <stdbool.h>
#include <stdint.h>

#define AIR_LOOP_MAX_FDS 64

typedef void (*air_loop_cb)(void *ctx, int fd, uint32_t events);

typedef struct air_loop {
    int epfd;
    bool quit;
    struct air_loop_slot { int fd; air_loop_cb cb; void *ctx; } slots[AIR_LOOP_MAX_FDS];
} air_loop;

int air_loop_init(air_loop *l);
void air_loop_fini(air_loop *l);
/* events: EPOLLIN/EPOLLOUT... Returns 0 or -1. */
int air_loop_add(air_loop *l, int fd, uint32_t events, air_loop_cb cb, void *ctx);
int air_loop_mod(air_loop *l, int fd, uint32_t events);
void air_loop_del(air_loop *l, int fd);
/* Wait once (timeout_ms -1 = forever) and dispatch. Returns events dispatched, -1 on error. */
int air_loop_run_once(air_loop *l, int timeout_ms);

#endif
