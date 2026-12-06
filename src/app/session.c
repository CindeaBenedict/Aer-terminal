#include "session.h"

#include <stdio.h>
#include <errno.h>
#include <string.h>

int nt_session_start(nt_session *s, const char *const *argv, const char *cwd, uint16_t cols,
                     uint16_t rows, size_t scrollback_bytes)
{
    memset(s, 0, sizeof *s);
    s->term = nt_term_new(cols, rows, scrollback_bytes);
    if (!s->term) return -ENOMEM;
    int r = nt_pty_spawn(&s->pty, argv, cwd, NULL, cols, rows);
    if (r < 0) {
        nt_term_free(s->term);
        s->term = NULL;
        return r;
    }
    return 0;
}

size_t nt_session_pump(nt_session *s, bool *more)
{
    uint8_t buf[64 * 1024];
    size_t total = 0;
    *more = false;
    while (!s->eof) {
        if (total >= NT_SESSION_PUMP_BUDGET) { *more = true; break; }
        ssize_t n = nt_pty_read(&s->pty, buf, sizeof buf);
        if (n == 0) break;
        if (n < 0) { s->eof = true; break; }
        nt_term_feed(s->term, buf, (size_t)n);
        total += (size_t)n;
    }
    uint8_t resp[512];
    size_t rn;
    while ((rn = nt_term_take_response(s->term, resp, sizeof resp)) > 0)
        if (nt_pty_write(&s->pty, resp, rn) < 0) break; /* queue full: drop reply */
    return total;
}

int nt_session_resize(nt_session *s, uint16_t cols, uint16_t rows, uint16_t px_w, uint16_t px_h)
{
    if (nt_term_resize(s->term, cols, rows) < 0) return -1;
    /* The grid has the new size now; callers must adopt it even if the ioctl fails, or their
     * view of the geometry and the grid's would disagree. The child just keeps the old size. */
    if (nt_pty_resize(&s->pty, cols, rows, px_w, px_h) < 0) fprintf(stderr, "nt: TIOCSWINSZ failed\n");
    return 0;
}

void nt_session_stop(nt_session *s)
{
    nt_pty_close(&s->pty);
    nt_term_free(s->term);
    s->term = NULL;
}

size_t nt_utf8_encode(uint32_t cp, char *o)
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
