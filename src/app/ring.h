/* Bounded single-producer/single-consumer byte ring (design D1, docs/engineering/MACOS-PORT.md).
 * One thread calls only ring_write_* (producer), one only ring_read_* (consumer).
 * Invariant: 0 <= head - tail <= cap, with head/tail free-running counters (unsigned wrap is
 * defined). The producer publishes bytes with a release store of head; the consumer reads head
 * with acquire, so every byte below head is visible to it; symmetrically for tail, so the producer
 * never overwrites a byte the consumer has not finished copying. */
#ifndef AER_RING_H
#define AER_RING_H
#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

typedef struct aer_ring {
    uint8_t *buf;
    size_t cap; /* power of two */
    _Atomic size_t head, tail;
} aer_ring;

static inline size_t aer_ring_used(aer_ring *r)
{
    return atomic_load_explicit(&r->head, memory_order_acquire) -
           atomic_load_explicit(&r->tail, memory_order_acquire);
}

/* Producer: contiguous free span to write into (0 = full). */
static inline uint8_t *aer_ring_write_span(aer_ring *r, size_t *n)
{
    size_t h = atomic_load_explicit(&r->head, memory_order_relaxed);
    size_t t = atomic_load_explicit(&r->tail, memory_order_acquire);
    size_t free_ = r->cap - (h - t), off = h & (r->cap - 1), tail_room = r->cap - off;
    *n = free_ < tail_room ? free_ : tail_room;
    return r->buf + off;
}
static inline void aer_ring_write_commit(aer_ring *r, size_t n)
{
    atomic_store_explicit(&r->head, atomic_load_explicit(&r->head, memory_order_relaxed) + n, memory_order_release);
}

/* Consumer: copy out up to cap bytes; returns bytes copied. */
static inline size_t aer_ring_read(aer_ring *r, uint8_t *out, size_t cap)
{
    size_t t = atomic_load_explicit(&r->tail, memory_order_relaxed);
    size_t h = atomic_load_explicit(&r->head, memory_order_acquire);
    size_t n = h - t, got = 0;
    if (n > cap) n = cap;
    while (got < n) {
        size_t off = (t + got) & (r->cap - 1), k = r->cap - off;
        if (k > n - got) k = n - got;
        memcpy(out + got, r->buf + off, k);
        got += k;
    }
    atomic_store_explicit(&r->tail, t + got, memory_order_release);
    return got;
}
#endif
