/* D1 ring: a producer pushes 4x the capacity of a deterministic byte stream in random-sized
 * chunks while a consumer drains in random-sized reads; the consumer must see exactly the stream
 * (no loss, duplication or reordering), and the producer must see "full" (the bound holds). */
#include "../../src/app/ring.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>

#define CAP 4096u
#define TOTAL (4u * 1024u * 1024u)
static uint8_t store[CAP];
static aer_ring R = { store, CAP, 0, 0 };
static _Atomic int saw_full;

static uint8_t byte_at(size_t i) { return (uint8_t)(i * 2654435761u >> 13); }

static void *producer(void *arg)
{
    (void)arg;
    unsigned seed = 1;
    size_t i = 0;
    while (i < TOTAL) {
        size_t n;
        uint8_t *p = aer_ring_write_span(&R, &n);
        if (aer_ring_used(&R) > CAP) abort(); /* invariant */
        if (!n) { saw_full = 1; continue; }
        size_t want = 1 + (size_t)(rand_r(&seed) % 1500);
        if (want > n) want = n;
        if (want > TOTAL - i) want = TOTAL - i;
        for (size_t k = 0; k < want; k++) p[k] = byte_at(i + k);
        aer_ring_write_commit(&R, want);
        i += want;
    }
    return NULL;
}

int main(void)
{
    pthread_t th;
    if (pthread_create(&th, NULL, producer, NULL)) return 1;
    while (!saw_full) {} /* consume only after the producer has hit the bound */
    unsigned seed = 2;
    uint8_t out[3000];
    size_t i = 0, bad = 0;
    while (i < TOTAL) {
        size_t got = aer_ring_read(&R, out, 1 + (size_t)(rand_r(&seed) % sizeof out));
        for (size_t k = 0; k < got; k++) bad += out[k] != byte_at(i + k);
        i += got;
    }
    pthread_join(th, NULL);
    if (bad || aer_ring_used(&R) != 0 || !saw_full) {
        fprintf(stderr, "ring: bad=%zu used=%zu saw_full=%d\n", bad, aer_ring_used(&R), (int)saw_full);
        return 1;
    }
    puts("ring: all tests passed");
    return 0;
}
