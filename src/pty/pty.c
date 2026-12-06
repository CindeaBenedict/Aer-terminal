#include "aer/pty.h"

#include <errno.h>
#include <fcntl.h>
#include <pwd.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

static const char *user_shell(void)
{
    const char *s = getenv("SHELL");
    if (s && s[0] == '/') return s;
    struct passwd *pw = getpwuid(getuid());
    if (pw && pw->pw_shell && pw->pw_shell[0] == '/') return pw->pw_shell;
    return "/bin/sh";
}

/* Child side after fork: only async-signal-safe calls until exec. Never returns. */
static void child_exec(const char *slave_name, const char *const *argv, const char *cwd,
                       const char *term, const char *shell)
{
    sigset_t all;
    sigemptyset(&all);
    sigprocmask(SIG_SETMASK, &all, NULL);
    for (int sig = 1; sig < NSIG; sig++) signal(sig, SIG_DFL); /* invalid sigs fail harmlessly */

    if (setsid() < 0) _exit(127);
    int s = open(slave_name, O_RDWR | O_NOCTTY);
    if (s < 0) _exit(127);
    if (ioctl(s, TIOCSCTTY, 0) < 0) _exit(127);
    if (dup2(s, 0) < 0 || dup2(s, 1) < 0 || dup2(s, 2) < 0) _exit(127);
    if (s > 2) close(s);
    /* Do not leak descriptors we inherited (from a launcher, IDE or test runner) to the shell. */
    if (close_range(3, ~0u, 0) < 0)
        for (int fd = 3; fd < 1024; fd++) close(fd);
    if (cwd && chdir(cwd) < 0) { /* keep inherited cwd */ }

    setenv("TERM", term, 1);
    setenv("COLORTERM", "truecolor", 1);
    unsetenv("COLUMNS");
    unsetenv("LINES");

    if (argv && argv[0]) {
        execvp(argv[0], (char *const *)argv);
    } else {
        /* Login-style argv[0] ("-zsh") so the shell reads its profile, as other terminals do. */
        const char *base = strrchr(shell, '/');
        base = base ? base + 1 : shell;
        char arg0[256];
        arg0[0] = '-';
        size_t n = strlen(base);
        if (n > sizeof arg0 - 2) n = sizeof arg0 - 2;
        memcpy(arg0 + 1, base, n);
        arg0[n + 1] = '\0';
        char *const sargv[] = { arg0, NULL };
        execv(shell, sargv);
    }
    _exit(127);
}

int aer_pty_spawn(aer_pty *p, const char *const *argv, const char *cwd, const char *term,
                 uint16_t cols, uint16_t rows)
{
    memset(p, 0, sizeof *p);
    p->master = -1;
    p->pid = -1;
    if (!term) term = "xterm-256color";

    p->wq = malloc(AER_PTY_WQ_CAP);
    if (!p->wq) return -ENOMEM;

    int err;
    int m = posix_openpt(O_RDWR | O_NOCTTY | O_CLOEXEC);
    if (m < 0) { err = -errno; goto fail; }
    char name[128];
    if (grantpt(m) < 0 || unlockpt(m) < 0 || ptsname_r(m, name, sizeof name) != 0) {
        err = -errno; close(m); goto fail;
    }
    struct winsize ws = { .ws_row = rows, .ws_col = cols };
    if (ioctl(m, TIOCSWINSZ, &ws) < 0) { err = -errno; close(m); goto fail; }

    /* Resolve the shell before fork: getpwuid is not async-signal-safe. */
    const char *shell = user_shell();
    pid_t pid = fork();
    if (pid < 0) { err = -errno; close(m); goto fail; }
    if (pid == 0) child_exec(name, argv, cwd, term, shell);

    int fl = fcntl(m, F_GETFL);
    if (fl < 0 || fcntl(m, F_SETFL, fl | O_NONBLOCK) < 0) {
        err = -errno;
        kill(pid, SIGKILL);
        waitpid(pid, NULL, 0);
        close(m);
        goto fail;
    }
    p->master = m;
    p->pid = pid;
    return 0;
fail:
    free(p->wq);
    p->wq = NULL;
    return err;
}

ssize_t aer_pty_read(aer_pty *p, uint8_t *buf, size_t cap)
{
    if (p->master < 0) return -1;
    for (;;) {
        ssize_t n = read(p->master, buf, cap);
        if (n > 0) return n;
        if (n == 0) return -1;
        if (errno == EINTR) continue;
        if (errno == EAGAIN || errno == EWOULDBLOCK) return 0;
        return -1; /* EIO: slave side closed */
    }
}

size_t aer_pty_flush(aer_pty *p)
{
    while (p->wq_len > 0 && p->master >= 0) {
        size_t chunk = AER_PTY_WQ_CAP - p->wq_head;
        if (chunk > p->wq_len) chunk = p->wq_len;
        ssize_t n = write(p->master, p->wq + p->wq_head, chunk);
        if (n < 0) {
            if (errno == EINTR) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) break;
            return (size_t)-1;
        }
        p->wq_head = (p->wq_head + (size_t)n) % AER_PTY_WQ_CAP;
        p->wq_len -= (size_t)n;
    }
    if (p->wq_len == 0) p->wq_head = 0;
    return p->wq_len;
}

int aer_pty_write(aer_pty *p, const uint8_t *buf, size_t len)
{
    if (p->master < 0 || len > AER_PTY_WQ_CAP - p->wq_len) return -1;
    size_t tail = (p->wq_head + p->wq_len) % AER_PTY_WQ_CAP;
    size_t first = AER_PTY_WQ_CAP - tail;
    if (first > len) first = len;
    memcpy(p->wq + tail, buf, first);
    memcpy(p->wq, buf + first, len - first);
    p->wq_len += len;
    aer_pty_flush(p);
    return 0;
}

int aer_pty_resize(aer_pty *p, uint16_t cols, uint16_t rows, uint16_t px_w, uint16_t px_h)
{
    if (p->master < 0) return -1;
    struct winsize ws = { .ws_row = rows, .ws_col = cols, .ws_xpixel = px_w, .ws_ypixel = px_h };
    return ioctl(p->master, TIOCSWINSZ, &ws) < 0 ? -1 : 0;
}

int aer_pty_reap(aer_pty *p)
{
    if (p->pid <= 0) return -1;
    int st;
    pid_t r;
    do r = waitpid(p->pid, &st, WNOHANG); while (r < 0 && errno == EINTR);
    if (r == 0) return 0;
    if (r < 0) { p->pid = -1; return -1; }
    p->exit_status = st;
    p->pid = -1;
    return 1;
}

void aer_pty_close(aer_pty *p)
{
    if (p->pid > 0) kill(-p->pid, SIGHUP);
    if (p->master >= 0) close(p->master);
    p->master = -1;
    free(p->wq);
    p->wq = NULL;
    p->wq_len = p->wq_head = 0;
}
