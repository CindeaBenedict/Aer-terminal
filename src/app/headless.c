/* Headless front-end: run a command on a PTY through the engine, forward stdin, and on exit
 * print the final screen as UTF-8 text. Used for integration tests and scripting. */
#include "headless.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/signalfd.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "loop.h"
#include "session.h"

struct hl {
    air_loop loop;
    air_session s;
    int sfd;
    int quit_sig;      /* SIGINT/SIGTERM that stopped the loop, 0 if none */
    bool stdin_open;
    bool stdin_paused; /* removed from epoll while the PTY write queue is over half full */
};

static void on_stdin(void *ctx, int fd, uint32_t ev);

static void update_pty_interest(struct hl *h)
{
    if (h->s.pty.master < 0) return;
    /* Backpressure: a level-triggered stdin left in epoll would spin while we refuse to read. */
    bool full = h->s.in_pend || air_pty_pending(&h->s.pty) > AIR_PTY_WQ_CAP / 2;
    if (h->stdin_open && full && !h->stdin_paused) {
        air_loop_del(&h->loop, 0);
        h->stdin_paused = true;
    } else if (h->stdin_open && !full && h->stdin_paused) {
        h->stdin_paused = air_loop_add(&h->loop, 0, EPOLLIN, on_stdin, h) < 0;
    }
    air_loop_mod(&h->loop, h->s.pty.master,
                EPOLLIN | (air_session_want_write(&h->s) ? EPOLLOUT : 0u));
}

static void on_pty(void *ctx, int fd, uint32_t ev)
{
    struct hl *h = ctx;
    (void)fd;
    if (ev & EPOLLOUT) air_session_flush(&h->s);
    if (ev & (EPOLLIN | EPOLLHUP | EPOLLERR)) {
        bool more;
        air_session_pump(&h->s, &more);
    }
    if (h->s.eof) air_loop_del(&h->loop, h->s.pty.master);
    else update_pty_interest(h);
}

static void on_stdin(void *ctx, int fd, uint32_t ev)
{
    struct hl *h = ctx;
    (void)ev;
    uint8_t buf[4096];
    if (h->s.in_pend || air_pty_pending(&h->s.pty) > AIR_PTY_WQ_CAP / 2) { update_pty_interest(h); return; }
    ssize_t n = read(fd, buf, sizeof buf);
    if (n < 0 && (errno == EINTR || errno == EAGAIN)) return;
    if (n <= 0) {
        air_loop_del(&h->loop, fd);
        h->stdin_open = false;
        uint8_t eot = 4; /* ^D: canonical-mode EOF for the child */
        air_session_send(&h->s, &eot, 1);
    } else if (air_session_send(&h->s, buf, (size_t)n) < 0) {
        fprintf(stderr, "air: input dropped (queue full)\n");
    }
    update_pty_interest(h);
}

static void on_signal(void *ctx, int fd, uint32_t ev)
{
    struct hl *h = ctx;
    (void)ev;
    struct signalfd_siginfo si;
    while (read(fd, &si, sizeof si) == (ssize_t)sizeof si) {
        if (si.ssi_signo == SIGCHLD) {
            if (air_pty_reap(&h->s.pty) == 1) h->s.exited = true;
        } else {
            h->loop.quit = true; /* SIGINT/SIGTERM */
            h->quit_sig = (int)si.ssi_signo;
        }
    }
}

static void dump_screen(const air_term *t, FILE *out)
{
    char line[AIR_TERM_MAX_DIM * 4 * (1 + AIR_MAX_MARKS) + 2];
    for (uint16_t y = 0; y < air_term_rows(t); y++) {
        const air_cell *row = air_term_row(t, y);
        size_t len = 0, keep = 0;
        for (uint16_t x = 0; x < air_term_cols(t); x++) {
            if (air_cell_flags(&row[x]) & AIR_CELL_WIDE_SPACER) continue;
            uint32_t cp = air_cell_cp(&row[x]) ? air_cell_cp(&row[x]) : ' ';
            len += air_utf8_encode(cp, line + len);
            uint32_t mk[AIR_MAX_MARKS];
            size_t nm = air_term_marks(t, &row[x], mk, AIR_MAX_MARKS);
            for (size_t i = 0; i < nm && i < AIR_MAX_MARKS; i++) len += air_utf8_encode(mk[i], line + len);
            if (cp != ' ' || nm) keep = len;
        }
        line[keep] = '\n';
        fwrite(line, 1, keep + 1, out);
    }
}

int air_headless_main(const char *const *argv, uint16_t cols, uint16_t rows)
{
    struct hl h = { .sfd = -1, .stdin_open = true };
    sigset_t mask;
    sigemptyset(&mask);
    sigaddset(&mask, SIGCHLD);
    sigaddset(&mask, SIGINT);
    sigaddset(&mask, SIGTERM);
    sigprocmask(SIG_BLOCK, &mask, NULL);
    signal(SIGPIPE, SIG_IGN);

    if (air_loop_init(&h.loop) < 0) { perror("air: epoll"); return 1; }
    h.sfd = signalfd(-1, &mask, SFD_NONBLOCK | SFD_CLOEXEC);
    int r = air_session_start(&h.s, argv, NULL, cols, rows, 4u << 20);
    if (h.sfd < 0 || r < 0) {
        fprintf(stderr, "air: cannot start session: %s\n", strerror(r < 0 ? -r : errno));
        return 1;
    }
    air_loop_add(&h.loop, h.sfd, EPOLLIN, on_signal, &h);
    air_loop_add(&h.loop, h.s.pty.master, EPOLLIN, on_pty, &h);
    int fl = fcntl(0, F_GETFL);
    if (fl < 0 || fcntl(0, F_SETFL, fl | O_NONBLOCK) < 0 ||
        air_loop_add(&h.loop, 0, EPOLLIN, on_stdin, &h) < 0)
        h.stdin_open = false; /* e.g. /dev/null cannot be polled: treat as closed */
    if (!h.stdin_open) {
        uint8_t eot = 4;
        air_session_send(&h.s, &eot, 1);
    }

    while (!h.loop.quit && !(h.s.eof && h.s.exited)) {
        if (air_loop_run_once(&h.loop, -1) < 0) break;
    }
    if (!h.s.exited && h.s.pty.pid > 0) { /* interrupted: hang up, then kill after 1 s */
        pid_t pid = h.s.pty.pid;
        air_pty_close(&h.s.pty);
        int reaped = 0;
        for (int i = 0; i < 100 && (reaped = air_pty_reap(&h.s.pty)) == 0; i++)
            nanosleep(&(struct timespec){ 0, 10 * 1000 * 1000 }, NULL);
        if (reaped == 0) {
            kill(-pid, SIGKILL);
            kill(pid, SIGKILL);
            while (waitpid(pid, NULL, 0) < 0 && errno == EINTR) {}
            h.s.pty.pid = -1;
        }
    }
    dump_screen(h.s.term, stdout);
    int st = h.s.pty.exit_status;
    air_session_stop(&h.s);
    close(h.sfd);
    air_loop_fini(&h.loop);
    if (fl >= 0) fcntl(0, F_SETFL, fl); /* stdin may be the user's tty: restore its flags */
    if (h.quit_sig) return 128 + h.quit_sig; /* interrupted run is never reported as success */
    if (WIFEXITED(st)) return WEXITSTATUS(st);
    return 128 + (WIFSIGNALED(st) ? WTERMSIG(st) : 0);
}
