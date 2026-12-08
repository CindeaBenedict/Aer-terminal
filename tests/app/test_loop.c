/* Event loop backend contract: fds, timers, signals, file watch. Runs against epoll on Linux and
 * kqueue on macOS; the same expectations hold for both. */
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "loop.h"

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static long now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000L + t.tv_nsec / 1000000L;
}

/* Run the loop until *flag reaches want or ms pass. */
static void spin(aer_loop *l, const int *flag, int want, int ms)
{
    long end = now_ms() + ms;
    while (*flag < want && now_ms() < end) aer_loop_run_once(l, (int)(end - now_ms()));
}

static int fd_hits, fd_ev;
static void on_fd(void *ctx, int fd, uint32_t ev)
{
    (void)ctx;
    char b[64];
    if (ev & AER_EV_IN) (void)!read(fd, b, sizeof b);
    fd_hits++;
    fd_ev |= (int)ev;
}

static int t_hits;
static void on_timer(void *ctx, int id, uint32_t ev)
{
    (void)ctx; (void)id;
    CHECK(ev == AER_EV_IN);
    t_hits++;
}

static int sig_hits, sig_last;
static void on_sig(void *ctx, int signo) { (void)ctx; sig_hits++; sig_last = signo; }

static int file_hits;
static void on_file(void *ctx) { (void)ctx; file_hits++; }

static void write_file(const char *path, const char *text)
{
    FILE *f = fopen(path, "w");
    CHECK(f != NULL);
    if (!f) return;
    fputs(text, f);
    fclose(f);
}

int main(void)
{
    aer_loop l;
    CHECK(aer_loop_init(&l) == 0);

    /* fds: readable, write interest on and off, delete. */
    int p[2];
    CHECK(pipe(p) == 0);
    CHECK(aer_loop_add(&l, p[0], AER_EV_IN, on_fd, NULL) == 0);
    CHECK(aer_loop_add(&l, p[0], AER_EV_IN, on_fd, NULL) < 0); /* duplicate refused */
    aer_loop_del(&l, p[0]);
    CHECK(aer_loop_add(&l, p[0], AER_EV_IN, on_fd, NULL) == 0);
    CHECK(aer_loop_run_once(&l, 0) == 0);
    CHECK(write(p[1], "x", 1) == 1);
    spin(&l, &fd_hits, 1, 1000);
    CHECK(fd_hits == 1 && (fd_ev & AER_EV_IN));
    CHECK(aer_loop_add(&l, p[1], AER_EV_IN, on_fd, NULL) == 0);
    CHECK(aer_loop_mod(&l, p[1], AER_EV_IN | AER_EV_OUT) == 0);
    fd_hits = fd_ev = 0;
    spin(&l, &fd_hits, 1, 1000);
    CHECK(fd_hits >= 1 && (fd_ev & AER_EV_OUT));
    CHECK(aer_loop_mod(&l, p[1], AER_EV_IN) == 0);
    fd_hits = 0;
    aer_loop_run_once(&l, 50);
    CHECK(fd_hits == 0); /* write interest removed, nothing to read */
    aer_loop_del(&l, p[1]);
    close(p[0]); /* reader gone: the loop must not hand out a closed fd */
    aer_loop_del(&l, p[0]);
    close(p[1]);
    CHECK(aer_loop_mod(&l, p[0], AER_EV_IN) < 0);

    /* Timers: one-shot fires once; repeat fires again; disarm stops it; delete frees the slot. */
    int t = aer_loop_timer_add(&l, on_timer, NULL);
    CHECK(t >= 0);
    aer_loop_run_once(&l, 30);
    CHECK(t_hits == 0); /* created disarmed */
    long t0 = now_ms();
    aer_loop_timer_set(&l, t, 20, false);
    spin(&l, &t_hits, 1, 1000);
    CHECK(t_hits == 1 && now_ms() - t0 >= 19);
    aer_loop_run_once(&l, 60);
    CHECK(t_hits == 1); /* one-shot */
    aer_loop_timer_set(&l, t, 10, true);
    spin(&l, &t_hits, 4, 2000);
    CHECK(t_hits >= 4);
    aer_loop_timer_set(&l, t, 0, true);
    int before = t_hits;
    aer_loop_run_once(&l, 50);
    CHECK(t_hits == before);
    aer_loop_timer_set(&l, t, 15, false); /* re-arm after disarm */
    spin(&l, &t_hits, before + 1, 1000);
    CHECK(t_hits == before + 1);
    aer_loop_timer_del(&l, t);
    int t2 = aer_loop_timer_add(&l, on_timer, NULL);
    CHECK(t2 >= 0);
    aer_loop_timer_set(&l, t2, 5, false);
    aer_loop_timer_set(&l, t2, 5, false); /* re-set before expiry: one expiry */
    before = t_hits;
    spin(&l, &t_hits, before + 1, 1000);
    aer_loop_run_once(&l, 40);
    CHECK(t_hits == before + 1);

    /* Signals arrive as callbacks, not handlers, and a second registration is refused. */
    static const int sigs[] = { SIGCHLD, SIGTERM, SIGUSR1 };
    CHECK(aer_loop_signals(&l, sigs, 3, on_sig, NULL) == 0);
    CHECK(aer_loop_signals(&l, sigs, 3, on_sig, NULL) < 0);
    kill(getpid(), SIGUSR1);
    spin(&l, &sig_hits, 1, 1000);
    CHECK(sig_hits == 1 && sig_last == SIGUSR1);
    pid_t pid = fork();
    if (pid == 0) _exit(7);
    sig_hits = 0;
    spin(&l, &sig_hits, 1, 2000);
    CHECK(sig_last == SIGCHLD);
    int st = 0;
    CHECK(waitpid(pid, &st, 0) == pid && WIFEXITED(st) && WEXITSTATUS(st) == 7); /* not auto-reaped */

    /* File watch: in-place write, replacement by rename, creation;. */
    char dir[] = "/tmp/aer-loop-XXXXXX";
    CHECK(mkdtemp(dir) != NULL);
    char path[256], tmp[256];
    snprintf(path, sizeof path, "%s/aer.conf", dir);
    snprintf(tmp, sizeof tmp, "%s/aer.conf.tmp", dir);
    CHECK(aer_loop_watch_file(&l, path, on_file, NULL) == 0); /* file does not exist yet */
    CHECK(aer_loop_watch_file(&l, path, on_file, NULL) < 0);
    write_file(path, "a\n"); /* create */
    spin(&l, &file_hits, 1, 1000);
    CHECK(file_hits >= 1);
    while (aer_loop_run_once(&l, 30) > 0) {}
    file_hits = 0;
    write_file(path, "b\n"); /* in place */
    spin(&l, &file_hits, 1, 1000);
    CHECK(file_hits >= 1);
    while (aer_loop_run_once(&l, 30) > 0) {}
    file_hits = 0;
    write_file(tmp, "c\n");
    CHECK(rename(tmp, path) == 0); /* atomic save */
    spin(&l, &file_hits, 1, 1000);
    CHECK(file_hits >= 1);
    while (aer_loop_run_once(&l, 30) > 0) {}
    file_hits = 0;
    write_file(path, "d\n"); /* the replacement is watched too */
    spin(&l, &file_hits, 1, 1000);
    CHECK(file_hits >= 1);
    while (aer_loop_run_once(&l, 30) > 0) {}
    unlink(path);
    rmdir(dir);

    aer_loop_fini(&l);
    if (fails) return 1;
    puts("loop: ok");
    return 0;
}
