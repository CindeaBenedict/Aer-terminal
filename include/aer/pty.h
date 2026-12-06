/* aer_pty: child process on a pseudo-terminal with a bounded non-blocking write queue.
 * See docs/adr/0001. One owner thread. */
#ifndef AER_PTY_H
#define AER_PTY_H
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#define AER_PTY_WQ_CAP (256u * 1024u)

typedef struct aer_pty {
    int master; /* non-blocking, CLOEXEC; -1 when closed */
    pid_t pid;  /* child (session leader); -1 after reaped */
    int exit_status; /* waitpid status once reaped */
    size_t wq_head, wq_len;
    uint8_t *wq; /* AER_PTY_WQ_CAP ring */
} aer_pty;

/* argv NULL or argv[0] NULL -> user's login shell. term: value for TERM (NULL -> xterm-256color).
 * cwd: working directory for the child or NULL. Returns 0, or -errno with nothing left open. */
int aer_pty_spawn(aer_pty *p, const char *const *argv, const char *cwd, const char *term,
                 uint16_t cols, uint16_t rows);

/* Read available output. Returns bytes (>0), 0 if nothing available now (EAGAIN),
 * -1 at end of stream (child side closed: EIO/EOF) or on error. */
ssize_t aer_pty_read(aer_pty *p, uint8_t *buf, size_t cap);

/* Queue bytes for the child and try to write immediately. Returns 0, or -1 if the queue is
 * full (nothing queued: caller reports dropped input). */
int aer_pty_write(aer_pty *p, const uint8_t *buf, size_t len);
/* Write as much queued data as the kernel accepts. Returns remaining queued byte count, or
 * (size_t)-1 on a hard error. */
size_t aer_pty_flush(aer_pty *p);
static inline size_t aer_pty_pending(const aer_pty *p) { return p->wq_len; }

int aer_pty_resize(aer_pty *p, uint16_t cols, uint16_t rows, uint16_t px_w, uint16_t px_h);

/* Non-blocking reap. Returns 1 if the child was reaped (p->exit_status valid), 0 if still
 * running, -1 if there is no child. */
int aer_pty_reap(aer_pty *p);

/* Send SIGHUP to the child's process group (if alive) and close the master. Does not wait. */
void aer_pty_close(aer_pty *p);

#endif
