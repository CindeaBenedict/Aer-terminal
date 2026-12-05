/* Minimal epoll dispatcher: fd -> callback. Single thread; no timers unless a timerfd is added. */
#ifndef NT_LOOP_H
#define NT_LOOP_H
#include <stdbool.h>
#include <stdint.h>

#define NT_LOOP_MAX_FDS 64

typedef void (*nt_loop_cb)(void *ctx, int fd, uint32_t events);

typedef struct nt_loop {
    int epfd;
    bool quit;
    struct nt_loop_slot { int fd; nt_loop_cb cb; void *ctx; } slots[NT_LOOP_MAX_FDS];
} nt_loop;

int nt_loop_init(nt_loop *l);
void nt_loop_fini(nt_loop *l);
/* events: EPOLLIN/EPOLLOUT... Returns 0 or -1. */
int nt_loop_add(nt_loop *l, int fd, uint32_t events, nt_loop_cb cb, void *ctx);
int nt_loop_mod(nt_loop *l, int fd, uint32_t events);
void nt_loop_del(nt_loop *l, int fd);
/* Wait once (timeout_ms -1 = forever) and dispatch. Returns events dispatched, -1 on error. */
int nt_loop_run_once(nt_loop *l, int timeout_ms);

#endif
