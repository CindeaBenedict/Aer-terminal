/* PTY lifecycle tests: output, exit status, resize, write path, fd hygiene, hangup. */
#include "aer/pty.h"

#include <errno.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c); failures++; } } while (0)

/* Collect output until EOF or timeout; then reap (blocking, bounded). */
static size_t run(aer_pty *p, char *out, size_t cap, int timeout_ms)
{
    size_t len = 0;
    struct pollfd pfd = { .fd = p->master, .events = POLLIN };
    for (;;) {
        if (aer_pty_pending(p)) aer_pty_flush(p);
        pfd.events = (short)(POLLIN | (aer_pty_pending(p) ? POLLOUT : 0));
        int r = poll(&pfd, 1, timeout_ms);
        if (r <= 0) break;
        if (!(pfd.revents & (POLLIN | POLLHUP | POLLERR))) continue;
        ssize_t n = aer_pty_read(p, (uint8_t *)out + len, cap - 1 - len);
        if (n < 0) break;
        len += (size_t)n;
        if (len >= cap - 1) break;
    }
    out[len] = '\0';
    for (int i = 0; i < 200 && aer_pty_reap(p) == 0; i++) usleep(10000);
    return len;
}

static void test_output_and_status(void)
{
    aer_pty p;
    const char *argv[] = { "/bin/sh", "-c", "printf 'hello'; exit 7", NULL };
    CHECK(aer_pty_spawn(&p, argv, NULL, NULL, 80, 24) == 0);
    char out[256];
    run(&p, out, sizeof out, 2000);
    CHECK(strstr(out, "hello") != NULL);
    CHECK(p.pid == -1 && WIFEXITED(p.exit_status) && WEXITSTATUS(p.exit_status) == 7);
    aer_pty_close(&p);
}

static void test_env_and_size(void)
{
    aer_pty p;
    const char *argv[] = { "/bin/sh", "-c", "echo \"$TERM $COLORTERM <$TERM_PROGRAM> ${TERM_PROGRAM_VERSION-unset}\"; stty size", NULL };
    setenv("TERM_PROGRAM", "outer", 1); /* an enclosing terminal's identity must not leak through */
    setenv("TERM_PROGRAM_VERSION", "9.9", 1);
    CHECK(aer_pty_spawn(&p, argv, NULL, "xterm-256color", 132, 43) == 0);
    unsetenv("TERM_PROGRAM");
    unsetenv("TERM_PROGRAM_VERSION");
    char out[512];
    run(&p, out, sizeof out, 2000);
    CHECK(strstr(out, "xterm-256color truecolor <aer> unset") != NULL);
    CHECK(strstr(out, "43 132") != NULL);
    aer_pty_close(&p);
}

static void test_resize(void)
{
    aer_pty p;
    const char *argv[] = { "/bin/sh", "-c", "read x; stty size", NULL };
    CHECK(aer_pty_spawn(&p, argv, NULL, NULL, 80, 24) == 0);
    CHECK(aer_pty_resize(&p, 100, 30, 0, 0) == 0);
    CHECK(aer_pty_write(&p, (const uint8_t *)"go\n", 3) == 0);
    char out[512];
    run(&p, out, sizeof out, 2000);
    CHECK(strstr(out, "30 100") != NULL);
    aer_pty_close(&p);
}

static void test_write_roundtrip_large(void)
{
    /* 200 KiB through cat in raw mode: exercises EAGAIN and the queue wrap. */
    aer_pty p;
    const char *argv[] = { "/bin/sh", "-c", "stty raw -echo; head -c 204800 | wc -c", NULL };
    CHECK(aer_pty_spawn(&p, argv, NULL, NULL, 80, 24) == 0);
    usleep(100000); /* let stty apply before data arrives */
    static uint8_t data[204800];
    memset(data, 'a', sizeof data);
    CHECK(aer_pty_write(&p, data, sizeof data) == 0);
    CHECK(aer_pty_write(&p, data, sizeof data) == -1 || aer_pty_pending(&p) <= AER_PTY_WQ_CAP);
    char out[512];
    run(&p, out, sizeof out, 3000);
    CHECK(strstr(out, "204800") != NULL);
    aer_pty_close(&p);
}

static void test_no_fd_leak(void)
{
    aer_pty p;
    /* Child's open fds: 0,1,2 plus the one ls uses to read the directory. */
#ifdef __APPLE__
    /* macOS ls (fts) also holds "." open: 0,1,2, cwd and /dev/fd. */
    const char *argv[] = { "/bin/sh", "-c", "ls /dev/fd | wc -l", NULL };
    const char *want = "5";
#else
    const char *argv[] = { "/bin/sh", "-c", "ls /proc/self/fd | wc -l", NULL };
    const char *want = "4";
#endif
    CHECK(aer_pty_spawn(&p, argv, NULL, NULL, 80, 24) == 0);
    char out[256];
    run(&p, out, sizeof out, 2000);
    CHECK(strstr(out, want) != NULL);
    aer_pty_close(&p);
}

static void test_hangup_on_close(void)
{
    aer_pty p;
    const char *argv[] = { "/bin/sleep", "100", NULL };
    CHECK(aer_pty_spawn(&p, argv, NULL, NULL, 80, 24) == 0);
    pid_t pid = p.pid;
    aer_pty_close(&p);
    int st = 0;
    CHECK(waitpid(pid, &st, 0) == pid);
    CHECK(WIFSIGNALED(st) && WTERMSIG(st) == SIGHUP);
}

static void test_bad_exec(void)
{
    aer_pty p;
    const char *argv[] = { "/nonexistent/aer-test-binary", NULL };
    CHECK(aer_pty_spawn(&p, argv, NULL, NULL, 80, 24) == 0);
    char out[64];
    run(&p, out, sizeof out, 2000);
    CHECK(WIFEXITED(p.exit_status) && WEXITSTATUS(p.exit_status) == 127);
    aer_pty_close(&p);
}

#include "pty_hostile.inc"

/* A2/F9: the child makes no allocator calls after fork, so spawning while another thread
 * constantly holds malloc's locks must never deadlock. Each spawn must finish within 2 s. */
static volatile int churn_stop;
static void *churn(void *arg)
{
    (void)arg;
    while (!churn_stop) {
        void *v[64];
        for (int i = 0; i < 64; i++) v[i] = malloc((size_t)(16 + i * 97));
        for (int i = 0; i < 64; i++) free(v[i]);
    }
    return NULL;
}

static void test_spawn_with_threads(void)
{
    pthread_t th[2];
    churn_stop = 0;
    for (int i = 0; i < 2; i++) CHECK(pthread_create(&th[i], NULL, churn, NULL) == 0);
    int ok = 0;
    for (int i = 0; i < 150; i++) {
        aer_pty p;
        const char *argv[] = { "true", NULL }; /* PATH lookup, done in the parent */
        if (aer_pty_spawn(&p, argv, NULL, NULL, 80, 24) != 0) { CHECK(0); break; }
        char out[64];
        run(&p, out, sizeof out, 2000);
        if (p.pid == -1 && WIFEXITED(p.exit_status) && WEXITSTATUS(p.exit_status) == 0) ok++;
        aer_pty_close(&p);
    }
    churn_stop = 1;
    for (int i = 0; i < 2; i++) pthread_join(th[i], NULL);
    CHECK(ok == 150);
}

/* PATH resolution in the parent: found, not found (127), and slash paths used as given. */
static void test_path_resolution(void)
{
    aer_pty p;
    char out[128];
    const char *a1[] = { "sh", "-c", "exit 5", NULL };
    CHECK(aer_pty_spawn(&p, a1, NULL, NULL, 80, 24) == 0);
    run(&p, out, sizeof out, 2000);
    CHECK(WIFEXITED(p.exit_status) && WEXITSTATUS(p.exit_status) == 5);
    aer_pty_close(&p);
    const char *a2[] = { "aer-no-such-command-xyz", NULL };
    CHECK(aer_pty_spawn(&p, a2, NULL, NULL, 80, 24) == 0);
    run(&p, out, sizeof out, 2000);
    CHECK(WIFEXITED(p.exit_status) && WEXITSTATUS(p.exit_status) == 127);
    aer_pty_close(&p);
    char *old = getenv("PATH") ? strdup(getenv("PATH")) : NULL;
    setenv("PATH", "::/nonexistent::/bin:/usr/bin", 1); /* empty entries are not cwd */
    const char *a3[] = { "sh", "-c", "exit 6", NULL };
    CHECK(aer_pty_spawn(&p, a3, NULL, NULL, 80, 24) == 0);
    run(&p, out, sizeof out, 2000);
    CHECK(WIFEXITED(p.exit_status) && WEXITSTATUS(p.exit_status) == 6);
    aer_pty_close(&p);
    /* A bare name not on PATH must not run ./name from the cwd (review M1); a directory on
     * PATH with the command's name is skipped (L1). */
    char dir[] = "/tmp/aer-pathtest-XXXXXX";
    CHECK(mkdtemp(dir) != NULL);
    char exe[256], sub[256];
    snprintf(exe, sizeof exe, "%s/aer-cwd-probe", dir);
    FILE *f = fopen(exe, "w");
    CHECK(f != NULL);
    if (f) { fputs("#!/bin/sh\nexit 42\n", f); fclose(f); }
    chmod(exe, 0700);
    snprintf(sub, sizeof sub, "%s/bin", dir);
    mkdir(sub, 0700);
    char subdir_cmd[300];
    snprintf(subdir_cmd, sizeof subdir_cmd, "%s/sh", sub);
    mkdir(subdir_cmd, 0700); /* a directory named "sh" earlier on PATH */
    char path[512];
    snprintf(path, sizeof path, "%s:/bin:/usr/bin", sub);
    setenv("PATH", path, 1);
    const char *a4[] = { "aer-cwd-probe", NULL };
    CHECK(aer_pty_spawn(&p, a4, dir, NULL, 80, 24) == 0);
    run(&p, out, sizeof out, 2000);
    CHECK(WIFEXITED(p.exit_status) && WEXITSTATUS(p.exit_status) == 127);
    aer_pty_close(&p);
    const char *a5[] = { "sh", "-c", "exit 7", NULL };
    CHECK(aer_pty_spawn(&p, a5, NULL, NULL, 80, 24) == 0);
    run(&p, out, sizeof out, 2000);
    CHECK(WIFEXITED(p.exit_status) && WEXITSTATUS(p.exit_status) == 7);
    aer_pty_close(&p);
    rmdir(subdir_cmd);
    rmdir(sub);
    unlink(exe);
    rmdir(dir);
    if (old) { setenv("PATH", old, 1); free(old); }
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    test_output_and_status();
    test_env_and_size();
    test_resize();
    test_write_roundtrip_large();
    test_no_fd_leak();
    test_hangup_on_close();
    test_bad_exec();
    test_pty_hostile();
    test_spawn_with_threads();
    test_path_resolution();
    if (failures) { fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    puts("pty: all tests passed");
    return 0;
}
