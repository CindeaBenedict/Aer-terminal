#include "session.h"

#include <stdio.h>
#include <errno.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>

int aer_session_start(aer_session *s, const char *const *argv, const char *cwd, uint16_t cols,
                     uint16_t rows, size_t scrollback_bytes)
{
    memset(s, 0, sizeof *s);
    s->term = aer_term_new(cols, rows, scrollback_bytes);
    if (!s->term) return -ENOMEM;
    int r = aer_pty_spawn(&s->pty, argv, cwd, NULL, cols, rows);
    if (r < 0) {
        aer_term_free(s->term);
        s->term = NULL;
        return r;
    }
    return 0;
}

size_t aer_session_pump(aer_session *s, bool *more)
{
    uint8_t buf[64 * 1024];
    size_t total = 0;
    *more = false;
    while (!s->eof) {
        if (total >= AER_SESSION_PUMP_BUDGET) { *more = true; break; }
        ssize_t n = aer_pty_read(&s->pty, buf, sizeof buf);
        if (n == 0) break;
        if (n < 0) { s->eof = true; break; }
        aer_term_feed(s->term, buf, (size_t)n);
        total += (size_t)n;
    }
    /* At least the core's whole reply queue (1 KiB), so it is taken in one piece and a send that
     * hits the input bound drops whole replies, never half of one. */
    uint8_t resp[1024];
    size_t rn;
    while ((rn = aer_term_take_response(s->term, resp, sizeof resp)) > 0)
        if (aer_session_send(s, resp, rn) < 0) break; /* bound reached: drop the replies */
    return total;
}

int aer_session_resize(aer_session *s, uint16_t cols, uint16_t rows, uint16_t px_w, uint16_t px_h)
{
    if (aer_term_resize(s->term, cols, rows) < 0) return -1;
    /* The grid has the new size now; callers must adopt it even if the ioctl fails, or their
     * view of the geometry and the grid's would disagree. The child just keeps the old size. */
    if (aer_pty_resize(&s->pty, cols, rows, px_w, px_h) < 0) fprintf(stderr, "aer: TIOCSWINSZ failed\n");
    return 0;
}

static void feed_input(aer_session *s)
{
    while (s->in_off < s->in_len) {
        size_t room = AER_PTY_WQ_CAP - aer_pty_pending(&s->pty), n = s->in_len - s->in_off;
        if (room == 0) break;
        if (n > room) n = room;
        if (aer_pty_write(&s->pty, s->in_pend + s->in_off, n) < 0) break;
        s->in_off += n;
    }
    if (s->in_off == s->in_len) { free(s->in_pend); s->in_pend = NULL; s->in_len = s->in_off = s->in_cap = 0; }
}

int aer_session_send(aer_session *s, const void *b, size_t n)
{
    if (!n) return 0;
    if (s->eof || s->pty.master < 0) return -1;
    if (!s->in_pend && aer_pty_write(&s->pty, b, n) == 0) return 0;
    if (n > AER_SESSION_INPUT_MAX - (s->in_len - s->in_off)) return -1;
    if (n > s->in_cap - s->in_len) {
        /* Compact only when it frees enough room or half the buffer is consumed, then grow
         * geometrically: amortised O(1) per byte even for keys typed behind a large paste. */
        if (s->in_off && (s->in_off >= s->in_cap / 2 || n <= s->in_cap - (s->in_len - s->in_off))) {
            memmove(s->in_pend, s->in_pend + s->in_off, s->in_len - s->in_off);
            s->in_len -= s->in_off;
            s->in_off = 0;
        }
        if (n > s->in_cap - s->in_len) {
            size_t need = s->in_len + n, cap = s->in_cap ? s->in_cap : 4096;
            while (cap < need) cap = cap > SIZE_MAX / 2 ? need : cap * 2;
            uint8_t *nb = realloc(s->in_pend, cap);
            if (!nb) return -1;
            s->in_pend = nb;
            s->in_cap = cap;
        }
    }
    memcpy(s->in_pend + s->in_len, b, n);
    s->in_len += n;
    feed_input(s);
    return 0;
}

void aer_session_flush(aer_session *s)
{
    aer_pty_flush(&s->pty);
    if (s->in_pend) feed_input(s);
}

void aer_session_stop(aer_session *s)
{
    free(s->in_pend);
    s->in_pend = NULL;
    s->in_len = s->in_off = s->in_cap = 0;
    aer_pty_close(&s->pty);
    aer_term_free(s->term);
    s->term = NULL;
}

size_t aer_utf8_encode(uint32_t cp, char *o)
{
    if (cp < 0x80) { o[0] = (char)cp; return 1; }
    if (cp < 0x800) {
        o[0] = (char)(0xc0 | (cp >> 6)); o[1] = (char)(0x80 | (cp & 0x3f));
        return 2;
    }
    if (cp >= 0xd800 && cp <= 0xdfff) return 0;
    if (cp < 0x10000) {
        o[0] = (char)(0xe0 | (cp >> 12)); o[1] = (char)(0x80 | ((cp >> 6) & 0x3f));
        o[2] = (char)(0x80 | (cp & 0x3f));
        return 3;
    }
    if (cp <= 0x10ffff) {
        o[0] = (char)(0xf0 | (cp >> 18)); o[1] = (char)(0x80 | ((cp >> 12) & 0x3f));
        o[2] = (char)(0x80 | ((cp >> 6) & 0x3f)); o[3] = (char)(0x80 | (cp & 0x3f));
        return 4;
    }
    return 0;
}
