/* PTY lifecycle tests: output, exit status, resize, write path, fd hygiene, hangup. */
#include "nt/pty.h"

#include <errno.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c); failures++; } } while (0)

/* Collect output until EOF or timeout; then reap (blocking, bounded). */
static size_t run(nt_pty *p, char *out, size_t cap, int timeout_ms)
{
    size_t len = 0;
    struct pollfd pfd = { .fd = p->master, .events = POLLIN };
    for (;;) {
        if (nt_pty_pending(p)) nt_pty_flush(p);
        pfd.events = (short)(POLLIN | (nt_pty_pending(p) ? POLLOUT : 0));
        int r = poll(&pfd, 1, timeout_ms);
        if (r <= 0) break;
        if (!(pfd.revents & (POLLIN | POLLHUP | POLLERR))) continue;
        ssize_t n = nt_pty_read(p, (uint8_t *)out + len, cap - 1 - len);
        if (n < 0) break;
        len += (size_t)n;
        if (len >= cap - 1) break;
    }
    out[len] = '\0';
    for (int i = 0; i < 200 && nt_pty_reap(p) == 0; i++) usleep(10000);
    return len;
}

static void test_output_and_status(void)
{
    nt_pty p;
    const char *argv[] = { "/bin/sh", "-c", "printf 'hello'; exit 7", NULL };
    CHECK(nt_pty_spawn(&p, argv, NULL, NULL, 80, 24) == 0);
    char out[256];
    run(&p, out, sizeof out, 2000);
    CHECK(strstr(out, "hello") != NULL);
    CHECK(p.pid == -1 && WIFEXITED(p.exit_status) && WEXITSTATUS(p.exit_status) == 7);
    nt_pty_close(&p);
}

static void test_env_and_size(void)
{
    nt_pty p;
    const char *argv[] = { "/bin/sh", "-c", "echo \"$TERM $COLORTERM\"; stty size", NULL };
    CHECK(nt_pty_spawn(&p, argv, NULL, "xterm-256color", 132, 43) == 0);
    char out[512];
    run(&p, out, sizeof out, 2000);
    CHECK(strstr(out, "xterm-256color truecolor") != NULL);
    CHECK(strstr(out, "43 132") != NULL);
    nt_pty_close(&p);
}

static void test_resize(void)
{
    nt_pty p;
    const char *argv[] = { "/bin/sh", "-c", "read x; stty size", NULL };
    CHECK(nt_pty_spawn(&p, argv, NULL, NULL, 80, 24) == 0);
    CHECK(nt_pty_resize(&p, 100, 30, 0, 0) == 0);
    CHECK(nt_pty_write(&p, (const uint8_t *)"go\n", 3) == 0);
    char out[512];
    run(&p, out, sizeof out, 2000);
    CHECK(strstr(out, "30 100") != NULL);
    nt_pty_close(&p);
}

static void test_write_roundtrip_large(void)
{
    /* 200 KiB through cat in raw mode: exercises EAGAIN and the queue wrap. */
    nt_pty p;
    const char *argv[] = { "/bin/sh", "-c", "stty raw -echo; head -c 204800 | wc -c", NULL };
    CHECK(nt_pty_spawn(&p, argv, NULL, NULL, 80, 24) == 0);
    usleep(100000); /* let stty apply before data arrives */
    static uint8_t data[204800];
    memset(data, 'a', sizeof data);
    CHECK(nt_pty_write(&p, data, sizeof data) == 0);
    CHECK(nt_pty_write(&p, data, sizeof data) == -1 || nt_pty_pending(&p) <= NT_PTY_WQ_CAP);
    char out[512];
    run(&p, out, sizeof out, 3000);
    CHECK(strstr(out, "204800") != NULL);
    nt_pty_close(&p);
}

static void test_no_fd_leak(void)
{
    nt_pty p;
    /* Child's open fds: 0,1,2 plus the one ls uses to read the directory. */
    const char *argv[] = { "/bin/sh", "-c", "ls /proc/self/fd | wc -l", NULL };
    CHECK(nt_pty_spawn(&p, argv, NULL, NULL, 80, 24) == 0);
    char out[256];
    run(&p, out, sizeof out, 2000);
    CHECK(strstr(out, "4") != NULL);
    nt_pty_close(&p);
}

static void test_hangup_on_close(void)
{
    nt_pty p;
    const char *argv[] = { "/bin/sleep", "100", NULL };
    CHECK(nt_pty_spawn(&p, argv, NULL, NULL, 80, 24) == 0);
    pid_t pid = p.pid;
    nt_pty_close(&p);
    int st = 0;
    CHECK(waitpid(pid, &st, 0) == pid);
    CHECK(WIFSIGNALED(st) && WTERMSIG(st) == SIGHUP);
}

static void test_bad_exec(void)
{
    nt_pty p;
    const char *argv[] = { "/nonexistent/nt-test-binary", NULL };
    CHECK(nt_pty_spawn(&p, argv, NULL, NULL, 80, 24) == 0);
    char out[64];
    run(&p, out, sizeof out, 2000);
    CHECK(WIFEXITED(p.exit_status) && WEXITSTATUS(p.exit_status) == 127);
    nt_pty_close(&p);
}

#include "pty_hostile.inc"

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
    if (failures) { fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    puts("pty: all tests passed");
    return 0;
}
