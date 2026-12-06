/* aer_session input path (A2/F11): input larger than the PTY write queue is streamed, never
 * dropped; later input (typed keys, terminal replies) stays strictly behind it; bounded. */
#include "../../src/app/session.h"

#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c); failures++; } } while (0)

/* Drive the session until the child exits (bounded). */
static void drive(aer_session *s, int timeout_ms)
{
    for (int waited = 0; waited < timeout_ms;) {
        struct pollfd p = { s->pty.master, (short)(POLLIN | (aer_session_want_write(s) ? POLLOUT : 0)), 0 };
        int r = poll(&p, 1, 20);
        if (r == 0) waited += 20;
        if (r > 0 && (p.revents & POLLOUT)) aer_session_flush(s);
        if (r > 0 && (p.revents & (POLLIN | POLLHUP | POLLERR))) {
            bool more;
            aer_session_pump(s, &more);
        }
        if (aer_pty_reap(&s->pty) == 1) { s->exited = true; break; }
    }
}

static void test_large_input_ordered(void)
{
    char path[] = "/tmp/aer-session-XXXXXX";
    int fd = mkstemp(path);
    CHECK(fd >= 0);
    close(fd);
    enum { BIG = 1u << 20 };
    const char tail[] = "typed-after";
    char cmd[512];
    /* raw mode (no line discipline limits or echo); start reading only after a delay so the
     * write queue fills and the session must hold the rest. */
    snprintf(cmd, sizeof cmd, "stty raw -echo; sleep 0.3; head -c %u > %s", (unsigned)(BIG + sizeof tail - 1), path);
    const char *argv[] = { "/bin/sh", "-c", cmd, NULL };
    aer_session s;
    CHECK(aer_session_start(&s, argv, NULL, 80, 24, 0) == 0);
    usleep(100000); /* let stty run before data arrives */
    char *big = malloc(BIG);
    for (size_t i = 0; i < BIG; i++) big[i] = (char)('a' + i % 26);
    CHECK(aer_session_send(&s, big, BIG) == 0);
    CHECK(s.in_pend != NULL); /* larger than the queue: held, not dropped */
    CHECK(aer_session_send(&s, tail, sizeof tail - 1) == 0);
    /* A reply-generating query from the child side would also queue behind; emulate one. */
    aer_term_feed(s.term, (const uint8_t *)"\x1b[c", 3);
    drive(&s, 10000);
    CHECK(s.exited && WIFEXITED(s.pty.exit_status) && WEXITSTATUS(s.pty.exit_status) == 0);
    FILE *f = fopen(path, "rb");
    char *got = malloc(BIG + 64);
    size_t n = f ? fread(got, 1, BIG + 64, f) : 0;
    if (f) fclose(f);
    CHECK(n == BIG + sizeof tail - 1);
    CHECK(n >= BIG && memcmp(got, big, BIG) == 0);
    CHECK(n == BIG + sizeof tail - 1 && memcmp(got + BIG, tail, sizeof tail - 1) == 0);
    free(big);
    free(got);
    unlink(path);
    aer_session_stop(&s);
}

static void test_bound(void)
{
    const char *argv[] = { "/bin/sh", "-c", "sleep 2", NULL };
    aer_session s;
    CHECK(aer_session_start(&s, argv, NULL, 80, 24, 0) == 0);
    size_t chunk = 4u << 20;
    char *b = calloc(1, chunk);
    int accepted = 0, refused = 0;
    for (int i = 0; i < 12; i++) {
        if (aer_session_send(&s, b, chunk) == 0) accepted++;
        else refused++;
    }
    CHECK(accepted >= 8 && accepted <= 9); /* 32 MiB pending bound (+ the 256 KiB queue) */
    CHECK(refused >= 3);
    CHECK(s.in_len - s.in_off <= AER_SESSION_INPUT_MAX);
    free(b);
    aer_session_stop(&s);
    for (int i = 0; i < 200 && aer_pty_reap(&s.pty) == 0; i++) usleep(10000);
}

int main(void)
{
    test_large_input_ordered();
    test_bound();
    if (failures) { fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    puts("session: all tests passed");
    return 0;
}
