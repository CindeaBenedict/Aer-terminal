/* CBMC: CSI parameter accumulation (src/core/parser.c aer_parser_feed, csi_clear, param_push).
 * Inductive step: from ANY parser state in a CSI state that satisfies
 *   nparams <= AER_MAX_PARAMS, cur <= 65535, ninter <= 2,
 * feeding any 1..3 bytes from 0x20..0x7e (digits, ';', ':', private markers, intermediates and
 * final bytes; this covers both the digit fast path and the general branch) keeps that invariant,
 * never overflows the accumulator or indexes params[]/inter[] out of bounds, and dispatches a
 * final byte only with nparams <= AER_MAX_PARAMS and no overflow. Because the step starts from an
 * arbitrary invariant state, it holds for sequences of any length: one byte is the inductive step
 * of the outer loop; in the digit fast path the body depends only on (cur, have, parser fields, c),
 * all arbitrary within the invariant at the first iteration, so 3 bytes cover its inductive step too.
 * Stubs: the semantic layer (dispatch.c, grid.c) is replaced by stubs that check the parser's
 * postconditions at the call; C0, ESC and bytes >= 0x80 are outside this harness (they leave CSI). */
#include "../../src/core/parser.c"

uint8_t nondet_u8(void);
uint16_t nondet_u16(void);
uint32_t nondet_u32(void);
size_t nondet_size(void);

static unsigned csi_calls;
void aer_do_csi(aer_term *t, uint8_t final)
{
    __CPROVER_assert(t->p.nparams <= AER_MAX_PARAMS, "dispatch: nparams bounded");
    __CPROVER_assert(!t->p.overflow, "dispatch: never with overflowed params");
    __CPROVER_assert(final >= 0x40 && final <= 0x7e, "dispatch: final byte");
    __CPROVER_assert(t->p.nparams == 32 || (t->p.sub_mask >> t->p.nparams) == 0, "sub_mask only marks stored params");
    csi_calls++;
}
void aer_note_unsupported(aer_term *t, char k, uint8_t a, uint8_t b, uint8_t c, uint16_t d) { (void)t; (void)k; (void)a; (void)b; (void)c; (void)d; }
void aer_grid_print_ascii(aer_term *t, const uint8_t *s, size_t n) { (void)t; (void)s; (void)n; }
void aer_do_execute(aer_term *t, uint8_t c) { (void)t; (void)c; __CPROVER_assert(0, "no C0 in this harness"); }

static aer_term T;

int main(void)
{
    aer_parser *p = &T.p;
    __CPROVER_havoc_object(p); /* every parser field gets a nondeterministic value */
    __CPROVER_assume(p->state >= PS_CSI_ENTRY && p->state <= PS_CSI_IGNORE);
    p->u_need = 0;
    __CPROVER_assume(p->nparams <= AER_MAX_PARAMS && p->cur <= 65535u && p->ninter <= 2);
    __CPROVER_assume(p->nparams == 32 || (p->sub_mask >> p->nparams) == 0);

    size_t n = nondet_size();
    __CPROVER_assume(n >= 1 && n <= 3);
    uint8_t buf[3];
    __CPROVER_assume(buf[0] >= 0x20 && buf[0] <= 0x7e && buf[1] >= 0x20 && buf[1] <= 0x7e &&
                     buf[2] >= 0x20 && buf[2] <= 0x7e);

    aer_parser_feed(&T, buf, n);

    __CPROVER_assert(p->nparams <= AER_MAX_PARAMS, "nparams <= AER_MAX_PARAMS");
    __CPROVER_assert(p->cur <= 65535u, "accumulator saturates at 65535");
    __CPROVER_assert(p->ninter <= 2, "ninter <= 2");
    __CPROVER_assert(p->state == PS_GROUND || (p->state >= PS_CSI_ENTRY && p->state <= PS_CSI_IGNORE),
                     "stays in CSI or returns to ground");
    return 0;
}
