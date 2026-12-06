#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gui.h"
#include "headless.h"

static void usage(FILE *f)
{
    fputs("usage: aer [--version] [--headless] [--size COLSxROWS] [-e CMD [ARGS...] | -- CMD [ARGS...]]\n", f);
}

int main(int argc, char **argv)
{
    unsigned cols = 80, rows = 24;
    int headless = 0, i = 1;
    for (; i < argc; i++) {
        if (!strcmp(argv[i], "--headless")) headless = 1;
        else if (!strcmp(argv[i], "--size") && i + 1 < argc) {
            if (sscanf(argv[++i], "%ux%u", &cols, &rows) != 2 || !cols || !rows || cols > 4096 ||
                rows > 4096) { usage(stderr); return 2; }
        } else if (!strcmp(argv[i], "--") || !strcmp(argv[i], "-e")) { i++; break; }
        else if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) { usage(stdout); return 0; }
        else if (!strcmp(argv[i], "--version") || !strcmp(argv[i], "-v")) { puts("aer " AER_VERSION); return 0; }
        else { usage(stderr); return 2; }
    }
    const char *const *cmd = i < argc ? (const char *const *)&argv[i] : NULL;
    if (!headless) return aer_gui_main(cmd);
    return aer_headless_main(cmd, (uint16_t)cols, (uint16_t)rows);
}
