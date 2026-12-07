/* Key bindings: defaults reproduce the previous fixed shortcuts; custom chords, "none",
 * unknown names and conflicts are handled and reported. */
#include "keymap.h"
#include "input.h"

#include <stdio.h>
#include <string.h>
#include <xkbcommon/xkbcommon-keysyms.h>

static int failures, reports;
static char last[256];
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static void rep(void *ctx, unsigned line, const char *msg)
{
    (void)ctx; (void)line;
    reports++;
    snprintf(last, sizeof last, "%s", msg);
}

int main(void)
{
    aer_config c;
    aer_keymap km;
    const unsigned CS = AER_MOD_CTRL | AER_MOD_SHIFT;
    CHECK(aer_config_init(&c) == 0);
    aer_keymap_build(&km, &c, rep, NULL);
    CHECK(reports == 0);
    CHECK(aer_keymap_lookup(&km, XKB_KEY_C, CS) == AER_SET_KEY_COPY); /* shifted keysym */
    CHECK(aer_keymap_lookup(&km, XKB_KEY_c, CS) == AER_SET_KEY_COPY);
    CHECK(aer_keymap_lookup(&km, XKB_KEY_c, AER_MOD_CTRL) == -1);     /* Ctrl+C goes to the program */
    CHECK(aer_keymap_lookup(&km, XKB_KEY_V, CS) == AER_SET_KEY_PASTE);
    CHECK(aer_keymap_lookup(&km, XKB_KEY_F, CS) == AER_SET_KEY_SEARCH);
    CHECK(aer_keymap_lookup(&km, XKB_KEY_plus, CS) == AER_SET_KEY_FONT_BIGGER);
    CHECK(aer_keymap_lookup(&km, XKB_KEY_equal, CS) == AER_SET_KEY_FONT_BIGGER);
    CHECK(aer_keymap_lookup(&km, XKB_KEY_underscore, CS) == AER_SET_KEY_FONT_SMALLER);
    CHECK(aer_keymap_lookup(&km, XKB_KEY_parenright, CS) == AER_SET_KEY_FONT_RESET);
    CHECK(aer_keymap_lookup(&km, XKB_KEY_Page_Up, AER_MOD_SHIFT) == AER_SET_KEY_PAGE_UP);
    CHECK(aer_keymap_lookup(&km, XKB_KEY_Page_Up, 0) == -1);
    CHECK(aer_keymap_lookup(&km, XKB_KEY_End, AER_MOD_SHIFT) == AER_SET_KEY_SCROLL_BOTTOM);
    CHECK(aer_keymap_lookup(&km, XKB_KEY_C, CS | AER_MOD_ALT) == -1); /* extra modifier: no match */
    char err[128];
    CHECK(aer_config_set(&c, AER_SET_KEY_COPY, "ctrl+Insert ctrl+shift+c", err, sizeof err) == 0);
    CHECK(aer_config_set(&c, AER_SET_KEY_SEARCH, "none", err, sizeof err) == 0);
    CHECK(aer_config_set(&c, AER_SET_KEY_PASTE, "shift+Insert super+v", err, sizeof err) == 0);
    aer_keymap_build(&km, &c, rep, NULL);
    CHECK(reports == 0);
    CHECK(aer_keymap_lookup(&km, XKB_KEY_Insert, AER_MOD_CTRL) == AER_SET_KEY_COPY);
    CHECK(aer_keymap_lookup(&km, XKB_KEY_Insert, AER_MOD_SHIFT) == AER_SET_KEY_PASTE);
    CHECK(aer_keymap_lookup(&km, XKB_KEY_v, AER_MOD_SUPER) == AER_SET_KEY_PASTE);
    CHECK(aer_keymap_lookup(&km, XKB_KEY_F, CS) == -1); /* unbound: reaches the program */
    /* unknown names and conflicts are reported and skipped; the first in schema order wins */
    CHECK(aer_config_set(&c, AER_SET_KEY_SEARCH, "ctrl+shift+c ctrl+shift+nosuchkey ctrl+shift+y", err, sizeof err) == 0);
    aer_keymap_build(&km, &c, rep, NULL);
    CHECK(reports == 2);
    CHECK(aer_keymap_lookup(&km, XKB_KEY_C, CS) == AER_SET_KEY_COPY);
    CHECK(aer_keymap_lookup(&km, XKB_KEY_Y, CS) == AER_SET_KEY_SEARCH);
    CHECK(strstr(last, "nosuchkey") != NULL);
    aer_config_free(&c);
    if (failures) { fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    puts("keymap: all tests passed");
    return 0;
}
