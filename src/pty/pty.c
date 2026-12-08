#include "aer/pty.h"

#include <errno.h>
#include <stdbool.h>
#include <fcntl.h>
#include <pwd.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>
#ifdef __APPLE__
#include <libproc.h>
#endif

static const char *user_shell(void)
{
    const char *s = getenv("SHELL");
    if (s && s[0] == '/') return s;
    struct passwd *pw = getpwuid(getuid());
    if (pw && pw->pw_shell && pw->pw_shell[0] == '/') return pw->pw_shell;
    return "/bin/sh";
}

/* Everything the child needs, built before fork so the child makes only async-signal-safe calls
 * (fork may happen while other threads hold locks, e.g. the allocator's). */
typedef struct spawn_plan {
    char *path;        /* resolved executable for execve */
    char **argv;       /* argv for execve (points into caller strings or arg0) */
    char **envp;       /* environment for execve */
    char arg0[256];    /* login-style "-shell" */
    int max_fd;        /* close_range fallback bound */
#ifdef __APPLE__
    int *fds;          /* descriptors >= 3 open in the parent (no close_range on macOS) */
    int nfds;
#endif
} spawn_plan;

extern char **environ;

static void plan_free(spawn_plan *sp)
{
    if (sp->envp) {
        for (char **e = sp->envp; *e; e++)
            if (!strncmp(*e, "TERM=", 5) || !strncmp(*e, "COLORTERM=", 10) || !strncmp(*e, "TERM_PROGRAM=", 13)) free(*e);
    }
    free(sp->envp);
    free(sp->argv);
    free(sp->path);
#ifdef __APPLE__
    free(sp->fds);
#endif
}

/* Parent's environment minus TERM/COLORTERM/COLUMNS/LINES/TERM_PROGRAM(_VERSION), plus TERM=term,
 * COLORTERM=truecolor and TERM_PROGRAM=aer (an outer terminal's name must not leak through).
 * macOS: an app started from Finder has no locale variables, so shells would run in the C
 * locale; LC_CTYPE=UTF-8 is added when LANG, LC_ALL and LC_CTYPE are all unset (as Terminal.app
 * does). */
static char **build_env(const char *term)
{
    size_t n = 0;
    for (char **e = environ; e && *e; e++) n++;
    char **env = calloc(n + 5, sizeof *env);
    if (!env) return NULL;
    size_t k = 0;
    for (char **e = environ; e && *e; e++) {
        if (!strncmp(*e, "TERM=", 5) || !strncmp(*e, "COLORTERM=", 10) || !strncmp(*e, "COLUMNS=", 8) ||
            !strncmp(*e, "LINES=", 6) || !strncmp(*e, "TERM_PROGRAM=", 13) || !strncmp(*e, "TERM_PROGRAM_VERSION=", 21))
            continue;
        env[k++] = *e; /* borrowed: stays valid until exec (single-threaded use of environ) */
    }
    size_t tl = strlen(term);
    char *t = malloc(5 + tl + 1);
    char *c = strdup("COLORTERM=truecolor"), *pg = strdup("TERM_PROGRAM=aer");
    if (!t || !c || !pg) { free(t); free(c); free(pg); free(env); return NULL; }
    memcpy(t, "TERM=", 5);
    memcpy(t + 5, term, tl + 1);
    env[k++] = t;
    env[k++] = c;
    env[k++] = pg;
#ifdef __APPLE__
    if (!getenv("LANG") && !getenv("LC_ALL") && !getenv("LC_CTYPE")) env[k++] = (char *)"LC_CTYPE=UTF-8"; /* static */
#endif
    env[k] = NULL;
    return env;
}

static bool is_exec_file(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0 && S_ISREG(st.st_mode) && access(p, X_OK) == 0;
}

/* execvp's PATH search, done in the parent. Returns a malloc'd path: argv0 itself if it contains
 * a slash; else the first regular executable file on PATH; else "" (the child then exits 127
 * without exec: a bare name must never resolve against the working directory). */
static char *resolve_path(const char *argv0)
{
    if (strchr(argv0, '/')) return strdup(argv0);
    const char *path = getenv("PATH");
    if (!path || !*path) path = "/usr/local/bin:/usr/bin:/bin";
    size_t al = strlen(argv0);
    for (const char *p = path;;) {
        const char *q = strchr(p, ':');
        size_t dl = q ? (size_t)(q - p) : strlen(p);
        if (dl == 0) { p = q ? q + 1 : p + dl; if (!q) break; continue; } /* empty entry: skip (not cwd) */
        char *cand = malloc(dl + 1 + al + 1);
        if (!cand) return NULL;
        memcpy(cand, p, dl);
        cand[dl] = '/';
        memcpy(cand + dl + 1, argv0, al + 1);
        if (is_exec_file(cand)) return cand;
        free(cand);
        if (!q) break;
        p = q + 1;
    }
    return strdup("");
}

static int plan_build(spawn_plan *sp, const char *const *argv, const char *term, const char *shell)
{
    memset(sp, 0, sizeof *sp);
    sp->envp = build_env(term);
    if (!sp->envp) return -ENOMEM;
    if (argv && argv[0]) {
        size_t n = 0;
        while (argv[n]) n++;
        sp->argv = calloc(n + 1, sizeof *sp->argv);
        sp->path = resolve_path(argv[0]);
        if (!sp->argv || !sp->path) { plan_free(sp); return -ENOMEM; }
        for (size_t i = 0; i < n; i++) sp->argv[i] = (char *)argv[i];
    } else {
        /* Login-style argv[0] ("-zsh") so the shell reads its profile, as other terminals do. */
        const char *base = strrchr(shell, '/');
        base = base ? base + 1 : shell;
        size_t n = strlen(base);
        if (n > sizeof sp->arg0 - 2) n = sizeof sp->arg0 - 2;
        sp->arg0[0] = '-';
        memcpy(sp->arg0 + 1, base, n);
        sp->arg0[n + 1] = '\0';
        sp->argv = calloc(2, sizeof *sp->argv);
        sp->path = strdup(shell);
        if (!sp->argv || !sp->path) { plan_free(sp); return -ENOMEM; }
        sp->argv[0] = sp->arg0;
    }
    struct rlimit rl;
    rlim_t lim = getrlimit(RLIMIT_NOFILE, &rl) == 0 ? rl.rlim_cur : 1024;
    sp->max_fd = lim == RLIM_INFINITY || lim > (1u << 20) ? (1 << 20) : (int)lim;
#ifdef __APPLE__
    /* The open descriptors, listed once here (~10) instead of max_fd close() calls in the child. */
    int bytes = proc_pidinfo(getpid(), PROC_PIDLISTFDS, 0, NULL, 0);
    if (bytes > 0) {
        bytes += 16 * (int)PROC_PIDLISTFD_SIZE; /* room for fds opened meanwhile */
        struct proc_fdinfo *fi = malloc((size_t)bytes);
        sp->fds = malloc((size_t)bytes / PROC_PIDLISTFD_SIZE * sizeof *sp->fds + sizeof *sp->fds);
        if (fi && sp->fds && (bytes = proc_pidinfo(getpid(), PROC_PIDLISTFDS, 0, fi, bytes)) > 0)
            for (int i = 0; i < bytes / (int)PROC_PIDLISTFD_SIZE; i++)
                if (fi[i].proc_fd > 2) sp->fds[sp->nfds++] = fi[i].proc_fd;
        free(fi);
        if (!sp->fds || bytes <= 0) sp->nfds = -1; /* listing failed: sweep to max_fd */
    }
#endif
    return 0;
}

/* Child side after fork: only async-signal-safe calls until exec. Never returns. */
static void child_exec(int s, const spawn_plan *sp, const char *cwd)
{
    /* Default dispositions first, then unblock: no parent handler can run in the child. */
    struct sigaction dfl;
    memset(&dfl, 0, sizeof dfl);
    dfl.sa_handler = SIG_DFL;
    for (int sig = 1; sig < NSIG; sig++) sigaction(sig, &dfl, NULL); /* invalid sigs fail harmlessly */
    sigset_t all;
    sigemptyset(&all);
    sigprocmask(SIG_SETMASK, &all, NULL);

    if (setsid() < 0) _exit(127);
    if (ioctl(s, TIOCSCTTY, 0) < 0) _exit(127); /* the slave opened by the parent */
    if (dup2(s, 0) < 0 || dup2(s, 1) < 0 || dup2(s, 2) < 0) _exit(127);
    if (s > 2) close(s);
    /* Do not leak descriptors we inherited (from a launcher, IDE or test runner) to the shell.
     * Fallback for kernels without close_range: every fd up to RLIMIT_NOFILE (capped at 2^20). */
#ifdef __APPLE__
    if (sp->nfds >= 0 && sp->fds) {
        int hi = 2;
        for (int i = 0; i < sp->nfds; i++) {
            close(sp->fds[i]);
            if (sp->fds[i] > hi) hi = sp->fds[i];
        }
        /* fds another thread opened after the listing get the lowest free numbers */
        for (int fd = 3; fd <= hi + 64 && fd < sp->max_fd; fd++) close(fd);
    } else {
        for (int fd = 3; fd < sp->max_fd; fd++) close(fd);
    }
#else
    if (close_range(3, ~0u, 0) < 0)
        for (int fd = 3; fd < sp->max_fd; fd++) close(fd);
#endif
    if (cwd && chdir(cwd) < 0) { /* keep inherited cwd */ }
    /* Not found on PATH: exit 127 like a shell. No /bin/sh retry for shebang-less scripts
     * (execvp's ENOEXEC fallback); such scripts need an interpreter or a #! line. */
    if (sp->path[0]) execve(sp->path, sp->argv, sp->envp);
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
#ifdef __APPLE__
    int m = posix_openpt(O_RDWR | O_NOCTTY); /* macOS documents only these flags */
    if (m >= 0) fcntl(m, F_SETFD, FD_CLOEXEC);
#else
    int m = posix_openpt(O_RDWR | O_NOCTTY | O_CLOEXEC);
#endif
    if (m < 0) { err = -errno; goto fail; }
    char name[128];
    if (grantpt(m) < 0 || unlockpt(m) < 0 || ptsname_r(m, name, sizeof name) != 0) {
        err = -errno; close(m); goto fail;
    }
    /* The parent opens the slave and holds it across fork (openpty order). macOS refuses
     * TIOCSWINSZ on a master whose slave was never opened, and resets the size when the last
     * slave descriptor closes, so the size is set here and the child inherits the open slave. */
    int sl = open(name, O_RDWR | O_NOCTTY | O_CLOEXEC);
    if (sl < 0) { err = -errno; close(m); goto fail; }
    struct winsize ws = { .ws_row = rows, .ws_col = cols };
    if (ioctl(sl, TIOCSWINSZ, &ws) < 0) { err = -errno; close(sl); close(m); goto fail; }

    /* Resolve the shell, PATH and environment before fork (see spawn_plan). */
    spawn_plan sp;
    if ((err = plan_build(&sp, argv, term, user_shell())) < 0) { close(sl); close(m); goto fail; }
    pid_t pid = fork();
    if (pid < 0) { err = -errno; plan_free(&sp); close(sl); close(m); goto fail; }
    if (pid == 0) child_exec(sl, &sp, cwd); /* dup2 onto 0-2 clears FD_CLOEXEC on the copies */
    close(sl);
    plan_free(&sp);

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
