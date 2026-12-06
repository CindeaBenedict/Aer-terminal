/* nt_session: one child process + terminal engine. Shared by headless and GUI front-ends. */
#ifndef NT_SESSION_H
#define NT_SESSION_H
#include <stdbool.h>
#include <stddef.h>
#include "nt/pty.h"
#include "nt/term.h"

/* Max bytes parsed per pump call: bounds latency for other events during output floods. */
#define NT_SESSION_PUMP_BUDGET (256u * 1024u)

typedef struct nt_session {
    nt_term *term;
    nt_pty pty;
    bool eof;      /* child side closed */
    bool exited;   /* child reaped */
} nt_session;

int nt_session_start(nt_session *s, const char *const *argv, const char *cwd, uint16_t cols,
                     uint16_t rows, size_t scrollback_bytes);
/* Read and parse available output up to the budget, then write terminal responses back.
 * Returns bytes parsed; sets s->eof at end of stream. *more = budget exhausted, data may remain. */
size_t nt_session_pump(nt_session *s, bool *more);
/* -1 only if the grid kept its old size; a failed PTY ioctl is logged, not reported. */
int nt_session_resize(nt_session *s, uint16_t cols, uint16_t rows, uint16_t px_w, uint16_t px_h);
void nt_session_stop(nt_session *s);

/* Append UTF-8 for cp to out (cap >= 4). Returns bytes written (0 for invalid scalar). */
size_t nt_utf8_encode(uint32_t cp, char *out);

#endif
