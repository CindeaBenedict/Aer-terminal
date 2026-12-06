/* launch_ns OUTFILE PROGRAM ARGS...: write CLOCK_REALTIME ns to OUTFILE immediately before
 * execve(PROGRAM). Pair with stamp_ns run inside the terminal to time launch -> command start
 * without the shell/`date` process overhead (~3-6 ms) of a shell-based harness. */
#define _GNU_SOURCE
#include <stdio.h>
#include <time.h>
#include <unistd.h>
int main(int argc, char **argv)
{
    if (argc < 3) { fprintf(stderr, "usage: launch_ns OUTFILE PROGRAM ARGS...\n"); return 2; }
    FILE *f = fopen(argv[1], "w");
    if (!f) return 2;
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    fprintf(f, "%lld\n", (long long)t.tv_sec * 1000000000LL + t.tv_nsec);
    fclose(f);
    execvp(argv[2], argv + 2);
    perror("execvp");
    return 127;
}
