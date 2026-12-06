/* aer_session: one child process + terminal engine. Shared by headless and GUI front-ends. */
#ifndef AER_SESSION_H
#define AER_SESSION_H
#include <stdbool.h>
#include <stddef.h>
#include "aer/pty.h"
#include "aer/term.h"

/* Max bytes parsed per pump call: bounds latency for other events during output floods. */
#define AER_SESSION_PUMP_BUDGET (256u * 1024u)

typedef struct aer_session {
    aer_term *term;
    aer_pty pty;
    bool eof;      /* child side closed */
    bool exited;   /* child reaped */
    /* Ordered input that did not fit the PTY write queue (large pastes, replies behind them).
     * Bounded by AER_SESSION_INPUT_MAX; drained by aer_session_flush. */
    uint8_t *in_pend;
    size_t in_len, in_off, in_cap;
} aer_session;

#define AER_SESSION_INPUT_MAX (32u << 20)

int aer_session_start(aer_session *s, const char *const *argv, const char *cwd, uint16_t cols,
                     uint16_t rows, size_t scrollback_bytes);
/* Read and parse available output up to the budget, then write terminal responses back.
 * Returns bytes parsed; sets s->eof at end of stream. *more = budget exhausted, data may remain. */
size_t aer_session_pump(aer_session *s, bool *more);
/* -1 only if the grid kept its old size; a failed PTY ioctl is logged, not reported. */
int aer_session_resize(aer_session *s, uint16_t cols, uint16_t rows, uint16_t px_w, uint16_t px_h);
void aer_session_stop(aer_session *s);
/* Queue input for the child, strictly in order after anything already pending. 0, or -1 if it
 * was dropped (bound reached, out of memory, or the child is gone). */
int aer_session_send(aer_session *s, const void *b, size_t n);
/* On POLLOUT: flush the PTY queue and move pending input into it. */
void aer_session_flush(aer_session *s);
static inline bool aer_session_want_write(const aer_session *s) { return aer_pty_pending(&s->pty) || s->in_pend; }

/* Append UTF-8 for cp to out (cap >= 4). Returns bytes written (0 for invalid scalar). */
size_t aer_utf8_encode(uint32_t cp, char *out);

#endif
