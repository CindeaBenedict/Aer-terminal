/* CBMC: response ring (src/core/dispatch.c aer_resp_push, src/core/term.c aer_term_take_response).
 * Inductive step: from ANY ring state with head < AER_RESP_MAX and len <= AER_RESP_MAX,
 *  - a push of any length n is all-or-nothing, keeps len <= AER_RESP_MAX, never writes outside
 *    resp[], leaves the queued bytes unchanged and appends s[0..n) in order (FIFO);
 *  - a take of any capacity returns exactly min(len, cap) bytes, the oldest first, and keeps the
 *    ring invariant. Every n > AER_RESP_MAX takes the same early return, so n <= AER_RESP_MAX + 1
 *    covers all lengths (the loop bound is then 257 iterations; unwind 258). */
#define AER_VERSION "1.0.0" /* set by CMake for the real build */
#include "../../src/core/dispatch.c"
#include "../../src/core/term.c"

size_t nondet_size(void);

static aer_term T; /* static: the struct is large; its fields are set nondeterministically below */

static uint8_t logical(const aer_term *t, size_t k) { return t->resp[(t->resp_head + k) % AER_RESP_MAX]; }

int main(void)
{
    aer_term *t = &T;
    for (size_t i = 0; i < AER_RESP_MAX; i++) t->resp[i] = (uint8_t)nondet_size();
    t->resp_head = nondet_size();
    t->resp_len = nondet_size();
    __CPROVER_assume(t->resp_head < AER_RESP_MAX && t->resp_len <= AER_RESP_MAX);

    size_t old_len = t->resp_len, old_head = t->resp_head;
    size_t q = nondet_size(); /* a symbolic position, so one run checks every index */
    __CPROVER_assume(q < old_len);
    uint8_t old_q = logical(t, q);

    size_t n = nondet_size();
    __CPROVER_assume(n <= AER_RESP_MAX + 1);
    char *s = malloc(n + 1);
    __CPROVER_assume(s != NULL);

    aer_resp_push(t, s, n);
    __CPROVER_assert(t->resp_len <= AER_RESP_MAX && t->resp_head == old_head, "ring invariant after push");
    __CPROVER_assert(logical(t, q) == old_q, "queued bytes unchanged");
    if (n <= AER_RESP_MAX - old_len) {
        __CPROVER_assert(t->resp_len == old_len + n, "push stores all n bytes");
        size_t r = nondet_size();
        if (r < n) __CPROVER_assert(logical(t, old_len + r) == (uint8_t)s[r], "FIFO: appended in order");
    } else {
        __CPROVER_assert(t->resp_len == old_len, "too long: nothing stored");
    }

    size_t len_before = t->resp_len, cap = nondet_size();
    __CPROVER_assume(cap <= AER_RESP_MAX + 1);
    uint8_t *out = malloc(cap + 1);
    __CPROVER_assume(out != NULL);
    uint8_t first = len_before ? logical(t, 0) : 0;
    size_t got = aer_term_take_response(t, out, cap);
    __CPROVER_assert(got == (len_before < cap ? len_before : cap), "take returns min(len, cap)");
    __CPROVER_assert(t->resp_len == len_before - got && t->resp_head < AER_RESP_MAX, "ring invariant after take");
    if (got) __CPROVER_assert(out[0] == first, "take returns the oldest byte first");
    return 0;
}
