/* stamp_ns OUTFILE [SECONDS]: write CLOCK_REALTIME ns to OUTFILE (atomically via rename), then
 * optionally sleep SECONDS so the terminal stays open. The command run inside the terminal. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
int main(int argc, char **argv)
{
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    if (argc < 2) return 2;
    char tmp[4096];
    snprintf(tmp, sizeof tmp, "%s.tmp", argv[1]);
    FILE *f = fopen(tmp, "w");
    if (!f) return 2;
    fprintf(f, "%lld\n", (long long)t.tv_sec * 1000000000LL + t.tv_nsec);
    fclose(f);
    rename(tmp, argv[1]);
    if (argc > 2) usleep((useconds_t)(atof(argv[2]) * 1e6));
    return 0;
}
