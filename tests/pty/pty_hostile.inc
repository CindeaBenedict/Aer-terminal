/* Negative / lifecycle tests for aer_pty (M1.4 QA review). Included by test_pty.c (shares CHECK,
 * failures, run()). */

#include <dirent.h>
#include <sys/resource.h>

#ifdef __APPLE__
#define H_FD_DIR "/dev/fd" /* fdesc: lists the calling process's descriptors */
#else
#define H_FD_DIR "/proc/self/fd"
#endif

/* Open descriptors in this process, not counting the directory handle used to count them. */
static int h_fd_count(void)
{
    DIR *d = opendir(H_FD_DIR);
    if (!d) return -1;
    int n = 0;
    while (readdir(d)) n++;
    closedir(d);
#ifdef __APPLE__
    return n - 1; /* the DIR's own fd (macOS fdesc lists no "." or "..") */
#else
    return n - 3; /* ".", "..", and the DIR's own fd */
#endif
}

static int h_max_fd(void)
{
    DIR *d = opendir(H_FD_DIR);
    int mx = 0, self = d ? dirfd(d) : -1;
    struct dirent *e;
    while (d && (e = readdir(d)))
        if (e->d_name[0] != '.' && atoi(e->d_name) != self && atoi(e->d_name) > mx) mx = atoi(e->d_name);
    if (d) closedir(d);
    return mx;
}

/* Reap with a bounded wait; returns 1 when reaped. */
static int h_reap(aer_pty *p)
{
    for (int i = 0; i < 300; i++) {
        int r = aer_pty_reap(p);
        if (r != 0) return r == 1;
        usleep(10000);
    }
    return 0;
}

/* A child that never reads: the write queue accepts at most AER_PTY_WQ_CAP bytes beyond what the
 * kernel buffers, then refuses without queueing anything; close kills the child. */
static void h_test_write_queue_bound(void)
{
    aer_pty p;
#ifdef __APPLE__
    /* macOS discards input past a full canonical line (MAX_CANON) instead of blocking the
     * writer, so only a raw-mode reader exerts backpressure. */
    const char *argv[] = { "/bin/sh", "-c", "stty raw; exec sleep 100", NULL };
    CHECK(aer_pty_spawn(&p, argv, NULL, NULL, 80, 24) == 0);
    usleep(200000); /* stty has run */
#else
    const char *argv[] = { "/bin/sleep", "100", NULL };
    CHECK(aer_pty_spawn(&p, argv, NULL, NULL, 80, 24) == 0);
#endif
    pid_t pid = p.pid;
    uint8_t chunk[1024];
    memset(chunk, 'x', sizeof chunk);
    size_t accepted = 0;
    int rejected = 0;
    for (int i = 0; i < 4096 && !rejected; i++) {
        size_t before = aer_pty_pending(&p);
        if (aer_pty_write(&p, chunk, sizeof chunk) == 0) {
            accepted += sizeof chunk;
        } else {
            rejected = 1;
            CHECK(aer_pty_pending(&p) == before); /* a refused write queues nothing */
        }
        CHECK(aer_pty_pending(&p) <= AER_PTY_WQ_CAP);
    }
    CHECK(rejected);
    CHECK(accepted <= AER_PTY_WQ_CAP + 1024 * 1024); /* queue + whatever the kernel buffered */
    CHECK(aer_pty_pending(&p) > AER_PTY_WQ_CAP - 2 * sizeof chunk);
    /* oversize writes are refused outright, zero-length writes are harmless */
    static uint8_t huge[AER_PTY_WQ_CAP + 1];
    CHECK(aer_pty_write(&p, huge, sizeof huge) == -1);
    size_t pend = aer_pty_pending(&p);
    CHECK(aer_pty_write(&p, chunk, 0) == 0 && aer_pty_pending(&p) <= pend); /* queues nothing; the flush may
                                                                         drain what the tty freed */
    aer_pty_flush(&p); /* still blocked: must return promptly with the queue intact */
    CHECK(aer_pty_pending(&p) <= AER_PTY_WQ_CAP);
    /* close while the queue is full and the child is alive */
    aer_pty_close(&p);
    CHECK(aer_pty_pending(&p) == 0 && p.master == -1 && p.wq == NULL);
    CHECK(aer_pty_write(&p, chunk, 1) == -1);
    CHECK(aer_pty_flush(&p) == 0);
    uint8_t b[8];
    CHECK(aer_pty_read(&p, b, sizeof b) == -1);
    CHECK(aer_pty_resize(&p, 10, 10, 0, 0) == -1);
    CHECK(h_reap(&p));
    CHECK(WIFSIGNALED(p.exit_status) && WTERMSIG(p.exit_status) == SIGHUP);
    CHECK(p.pid == -1 && aer_pty_reap(&p) == -1);
    aer_pty_close(&p); /* second close is a no-op */
    (void)pid;
}

/* Child gone: writes keep being accepted only up to the queue bound; flush reports a hard error
 * instead of spinning; read reports end of stream every time. */
static void h_test_write_after_child_exit(void)
{
    aer_pty p;
    const char *argv[] = { "/bin/true", NULL };
    CHECK(aer_pty_spawn(&p, argv, NULL, NULL, 80, 24) == 0);
    char out[64];
    run(&p, out, sizeof out, 2000);
    CHECK(p.pid == -1);
    uint8_t b[16];
    CHECK(aer_pty_read(&p, b, sizeof b) == -1 && aer_pty_read(&p, b, sizeof b) == -1);
    uint8_t chunk[4096];
    memset(chunk, 'y', sizeof chunk);
    int refused = 0;
    for (int i = 0; i < 200 && !refused; i++) {
        if (aer_pty_write(&p, chunk, sizeof chunk) < 0) refused = 1;
        CHECK(aer_pty_pending(&p) <= AER_PTY_WQ_CAP);
    }
    CHECK(refused); /* data for a dead child cannot accumulate beyond the bound */
    size_t fr = aer_pty_flush(&p); /* EIO -> hard error; EAGAIN -> remaining bytes */
    CHECK(fr == (size_t)-1 || fr == aer_pty_pending(&p));
    aer_pty_close(&p);
}

/* Spawn/close cycles over success, exec failure, bad cwd and bad cwd+argv leave no descriptors. */
static void h_test_fd_hygiene(void)
{
    int before = h_fd_count();
    CHECK(before >= 3);
    for (int i = 0; i < 40; i++) {
        aer_pty p;
        const char *ok[] = { "/bin/true", NULL };
        const char *bad[] = { "/nonexistent/aer-hostile", NULL };
        const char *empty[] = { "", NULL };
        const char *const *sets[] = { ok, bad, empty };
        const char *cwd = i % 3 == 2 ? "/nonexistent/dir" : NULL;
        CHECK(aer_pty_spawn(&p, sets[i % 3], cwd, NULL, 80, 24) == 0);
        char out[64];
        run(&p, out, sizeof out, 2000);
        if (i % 3 != 0) CHECK(WIFEXITED(p.exit_status) && WEXITSTATUS(p.exit_status) == 127);
        aer_pty_close(&p);
    }
    CHECK(h_fd_count() == before);
    /* close without ever reading, child killed by SIGHUP, then reaped */
    for (int i = 0; i < 20; i++) {
        aer_pty p;
        const char *argv[] = { "/bin/sleep", "100", NULL };
        CHECK(aer_pty_spawn(&p, argv, NULL, NULL, 80, 24) == 0);
        aer_pty_close(&p);
        CHECK(h_reap(&p));
    }
    CHECK(h_fd_count() == before);
}

/* Spawn failure paths report -errno and leave nothing open or allocated (LSan covers the queue). */
static void h_test_spawn_failures(void)
{
    int before = h_fd_count();
    struct rlimit old;
    CHECK(getrlimit(RLIMIT_NOFILE, &old) == 0);
    struct rlimit lim = old;
    lim.rlim_cur = (rlim_t)h_max_fd() + 1; /* the next descriptor cannot be opened */
    CHECK(setrlimit(RLIMIT_NOFILE, &lim) == 0);
    aer_pty p;
    const char *argv[] = { "/bin/true", NULL };
    int rc = aer_pty_spawn(&p, argv, NULL, NULL, 80, 24);
    CHECK(setrlimit(RLIMIT_NOFILE, &old) == 0);
    CHECK(rc < 0);
    CHECK(p.master == -1 && p.pid == -1 && p.wq == NULL);
    CHECK(h_fd_count() == before);

    /* fork failure (only when the limit is enforceable: not for root/CAP_SYS_RESOURCE) */
    struct rlimit oldp;
    CHECK(getrlimit(RLIMIT_NPROC, &oldp) == 0);
    struct rlimit lp = oldp;
    lp.rlim_cur = 1;
    if (setrlimit(RLIMIT_NPROC, &lp) == 0) {
        rc = aer_pty_spawn(&p, argv, NULL, NULL, 80, 24);
        setrlimit(RLIMIT_NPROC, &oldp);
        if (rc == 0) { /* limit not enforced for this user: clean up, nothing to assert */
            aer_pty_close(&p);
            h_reap(&p);
            fprintf(stderr, "pty: NOTE fork-failure case not enforceable here (skipped)\n");
        } else {
            CHECK(rc == -EAGAIN || rc < 0);
            CHECK(p.master == -1 && p.pid == -1 && p.wq == NULL);
        }
        CHECK(h_fd_count() == before);
    }
}

#ifndef __APPLE__
static uint64_t h_sig_field(const char *out, const char *key)
{
    const char *l = strstr(out, key);
    return l ? strtoull(l + strlen(key), NULL, 16) : ~0ull;
}
#endif

/* The child must start with default signal dispositions and an empty mask even when the parent
 * ignores/blocks signals, and with COLUMNS/LINES scrubbed. */
static void h_test_child_clean_state(void)
{
    sigset_t blk, oldset;
    sigemptyset(&blk);
    sigaddset(&blk, SIGUSR1);
    sigaddset(&blk, SIGTERM);
    pthread_sigmask(SIG_BLOCK, &blk, &oldset);
    signal(SIGUSR2, SIG_IGN);
    signal(SIGHUP, SIG_IGN);
    setenv("COLUMNS", "7", 1);
    setenv("LINES", "7", 1);
    aer_pty p;
    char out[4096];
#ifdef __APPLE__
    /* No /proc: a blocked or ignored SIGUSR1/SIGUSR2 in the child would let the shell survive
     * signalling itself and print "alive". */
    const char *argv[] = { "/bin/sh", "-c", "kill -USR1 $$; kill -USR2 $$; echo alive", NULL };
    CHECK(aer_pty_spawn(&p, argv, NULL, NULL, 80, 24) == 0);
    run(&p, out, sizeof out, 3000);
    aer_pty_close(&p);
    CHECK(strstr(out, "alive") == NULL);
#else
    const char *argv[] = { "/bin/sh", "-c", "exec cat /proc/self/status", NULL };
    CHECK(aer_pty_spawn(&p, argv, NULL, NULL, 80, 24) == 0);
    run(&p, out, sizeof out, 3000);
    aer_pty_close(&p);
    CHECK(h_sig_field(out, "SigBlk:\t") == 0);
    CHECK(h_sig_field(out, "SigIgn:\t") == 0);
#endif
    aer_pty q;
    const char *argv2[] = { "/bin/sh", "-c", "echo \"[${COLUMNS-unset}][${LINES-unset}]\"", NULL };
    CHECK(aer_pty_spawn(&q, argv2, NULL, NULL, 80, 24) == 0);
    run(&q, out, sizeof out, 3000);
    aer_pty_close(&q);
    CHECK(strstr(out, "[unset][unset]") != NULL);
    pthread_sigmask(SIG_SETMASK, &oldset, NULL);
    signal(SIGUSR2, SIG_DFL);
    signal(SIGHUP, SIG_DFL);
    unsetenv("COLUMNS");
    unsetenv("LINES");
}

/* Login-shell path: SHELL must be absolute; a relative SHELL is ignored (never exec'd via PATH),
 * an absolute but missing one fails as exit 127 rather than hanging. */
static void h_test_login_shell_env(void)
{
    char *old = getenv("SHELL") ? strdup(getenv("SHELL")) : NULL;
    aer_pty p;
    char out[256];
    setenv("SHELL", "/nonexistent/shell", 1);
    CHECK(aer_pty_spawn(&p, NULL, NULL, NULL, 80, 24) == 0);
    run(&p, out, sizeof out, 2000);
    CHECK(WIFEXITED(p.exit_status) && WEXITSTATUS(p.exit_status) == 127);
    aer_pty_close(&p);
    setenv("SHELL", "evil-relative-shell", 1);
    CHECK(aer_pty_spawn(&p, NULL, NULL, NULL, 80, 24) == 0);
    usleep(150000);
    CHECK(aer_pty_reap(&p) == 0); /* fell back to a real shell, which is alive waiting for input */
    aer_pty_close(&p);
    CHECK(h_reap(&p));
    if (old) setenv("SHELL", old, 1);
    else unsetenv("SHELL");
    free(old);
}

/* Extreme geometry must not crash or corrupt anything. */
static void h_test_resize_extremes(void)
{
    aer_pty p;
    const char *argv[] = { "/bin/sleep", "100", NULL };
    CHECK(aer_pty_spawn(&p, argv, NULL, NULL, 0, 0) == 0);
    (void)aer_pty_resize(&p, 65535, 65535, 65535, 65535);
    (void)aer_pty_resize(&p, 0, 0, 0, 0);
    CHECK(aer_pty_resize(&p, 1, 1, 0, 0) == 0);
    aer_pty_close(&p);
    CHECK(h_reap(&p));
}

static void test_pty_hostile(void)
{
    h_test_write_queue_bound();
    h_test_write_after_child_exit();
    h_test_fd_hygiene();
    h_test_spawn_failures();
    h_test_child_clean_state();
    h_test_login_shell_env();
    h_test_resize_extremes();
}
