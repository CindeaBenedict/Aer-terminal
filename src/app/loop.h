/* Minimal epoll dispatcher: fd -> callback. Single thread; no timers unless a timerfd is added. */
#ifndef AER_LOOP_H
#define AER_LOOP_H
#include <stdbool.h>
#include <stdint.h>

#define AER_LOOP_MAX_FDS 64

typedef void (*aer_loop_cb)(void *ctx, int fd, uint32_t events);

typedef struct aer_loop {
    int epfd;
    bool quit;
    struct aer_loop_slot { int fd; aer_loop_cb cb; void *ctx; } slots[AER_LOOP_MAX_FDS];
} aer_loop;

int aer_loop_init(aer_loop *l);
void aer_loop_fini(aer_loop *l);
/* events: EPOLLIN/EPOLLOUT... Returns 0 or -1. */
int aer_loop_add(aer_loop *l, int fd, uint32_t events, aer_loop_cb cb, void *ctx);
int aer_loop_mod(aer_loop *l, int fd, uint32_t events);
void aer_loop_del(aer_loop *l, int fd);
/* Wait once (timeout_ms -1 = forever) and dispatch. Returns events dispatched, -1 on error. */
int aer_loop_run_once(aer_loop *l, int timeout_ms);

#endif
