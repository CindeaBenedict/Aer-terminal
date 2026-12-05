#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "headless.h"

static void usage(void)
{
    fputs("usage: nt [--headless] [--size COLSxROWS] [-e CMD [ARGS...] | -- CMD [ARGS...]]\n", stderr);
}

int main(int argc, char **argv)
{
    unsigned cols = 80, rows = 24;
    int headless = 0, i = 1;
    for (; i < argc; i++) {
        if (!strcmp(argv[i], "--headless")) headless = 1;
        else if (!strcmp(argv[i], "--size") && i + 1 < argc) {
            if (sscanf(argv[++i], "%ux%u", &cols, &rows) != 2 || !cols || !rows || cols > 4096 ||
                rows > 4096) { usage(); return 2; }
        } else if (!strcmp(argv[i], "--") || !strcmp(argv[i], "-e")) { i++; break; }
        else if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) { usage(); return 0; }
        else { usage(); return 2; }
    }
    const char *const *cmd = i < argc ? (const char *const *)&argv[i] : NULL;
    if (!headless) {
        fputs("nt: GUI backend not built yet (Wayland development files missing); use --headless\n", stderr);
        return 2;
    }
    return nt_headless_main(cmd, (uint16_t)cols, (uint16_t)rows);
}
