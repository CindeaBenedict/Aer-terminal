/* CBMC: mark_intern (src/core/grid.c) from ANY table state satisfying
 *   n <= cap <= AER_MARK_IDS, seq has cap entries, every hash slot is 0 or an id in 1..n,
 * for any sequence of 1..AER_MAX_MARKS code points (allocation may fail):
 *  - terminates: the probe loop runs at most AER_MARK_PROBES times (unwinding assertion);
 *  - returns 0 or an id in 1..n' whose stored sequence equals the input;
 *  - keeps the invariant (n' <= cap' <= AER_MARK_IDS, every slot 0 or <= n'), and an existing id's
 *    sequence is unchanged, so ids already stored in cells stay valid. */
#include "../../src/core/grid.c"

unsigned nondet_unsigned(void);
uint32_t nondet_u32(void);
uint16_t nondet_u16(void);
_Bool nondet_bool(void);

int main(void)
{
    aer_marks m;
    m.n = nondet_unsigned();
    m.cap = nondet_unsigned();
    __CPROVER_assume(m.n <= m.cap && m.cap <= AER_MARK_IDS);
    m.seq = m.cap ? malloc(m.cap * sizeof *m.seq) : NULL;
    __CPROVER_assume(m.cap == 0 || m.seq != NULL);
    if (nondet_bool() && m.n == 0) {
        m.hash = NULL; /* first use: the table is allocated */
    } else {
        m.hash = malloc(AER_MARK_HASH * sizeof *m.hash);
        __CPROVER_assume(m.hash != NULL);
        __CPROVER_assume(__CPROVER_forall { unsigned k; (k < AER_MARK_HASH) ==> m.hash[k] <= m.n });
    }
    unsigned old_n = m.n;
    unsigned w = nondet_unsigned(); /* a witness existing id */
    __CPROVER_assume(old_n == 0 || (w >= 1 && w <= old_n));
    aer_markseq wold = old_n ? m.seq[w - 1] : (aer_markseq){0};

    uint32_t cp[AER_MAX_MARKS];
    uint32_t n = nondet_u32();
    __CPROVER_assume(n >= 1 && n <= AER_MAX_MARKS);
    for (unsigned i = 0; i < AER_MAX_MARKS; i++) cp[i] = nondet_u32();

    unsigned id = mark_intern(&m, cp, n);

    __CPROVER_assert(m.n <= m.cap && m.cap <= AER_MARK_IDS, "n <= cap <= AER_MARK_IDS");
    __CPROVER_assert(m.n == old_n || m.n == old_n + 1, "at most one new id");
    __CPROVER_assert(id <= m.n, "id is 0 or a valid id");
    if (id) {
        __CPROVER_assert(m.seq[id - 1].n == n, "stored length matches");
        unsigned j = nondet_unsigned();
        if (j < n) __CPROVER_assert(m.seq[id - 1].cp[j] == cp[j], "stored sequence matches");
    }
    if (old_n >= 1) __CPROVER_assert(memcmp(&m.seq[w - 1], &wold, sizeof wold) == 0, "existing ids unchanged");
    if (m.hash) {
        unsigned k = nondet_unsigned();
        __CPROVER_assume(k < AER_MARK_HASH);
        __CPROVER_assert(m.hash[k] <= m.n, "every hash slot is 0 or a valid id");
    }
    return 0;
}
