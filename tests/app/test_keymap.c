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
    air_config c;
    air_keymap km;
    const unsigned CS = AIR_MOD_CTRL | AIR_MOD_SHIFT;
    CHECK(air_config_init(&c) == 0);
    air_keymap_build(&km, &c, rep, NULL);
    CHECK(reports == 0);
    CHECK(air_keymap_lookup(&km, XKB_KEY_C, CS) == AIR_SET_KEY_COPY); /* shifted keysym */
    CHECK(air_keymap_lookup(&km, XKB_KEY_c, CS) == AIR_SET_KEY_COPY);
    CHECK(air_keymap_lookup(&km, XKB_KEY_c, AIR_MOD_CTRL) == -1);     /* Ctrl+C goes to the program */
    CHECK(air_keymap_lookup(&km, XKB_KEY_V, CS) == AIR_SET_KEY_PASTE);
    CHECK(air_keymap_lookup(&km, XKB_KEY_F, CS) == AIR_SET_KEY_SEARCH);
    CHECK(air_keymap_lookup(&km, XKB_KEY_plus, CS) == AIR_SET_KEY_FONT_BIGGER);
    CHECK(air_keymap_lookup(&km, XKB_KEY_equal, CS) == AIR_SET_KEY_FONT_BIGGER);
    CHECK(air_keymap_lookup(&km, XKB_KEY_underscore, CS) == AIR_SET_KEY_FONT_SMALLER);
    CHECK(air_keymap_lookup(&km, XKB_KEY_parenright, CS) == AIR_SET_KEY_FONT_RESET);
    CHECK(air_keymap_lookup(&km, XKB_KEY_Page_Up, AIR_MOD_SHIFT) == AIR_SET_KEY_PAGE_UP);
    CHECK(air_keymap_lookup(&km, XKB_KEY_Page_Up, 0) == -1);
    CHECK(air_keymap_lookup(&km, XKB_KEY_End, AIR_MOD_SHIFT) == AIR_SET_KEY_SCROLL_BOTTOM);
    CHECK(air_keymap_lookup(&km, XKB_KEY_C, CS | AIR_MOD_ALT) == -1); /* extra modifier: no match */
    char err[128];
    CHECK(air_config_set(&c, AIR_SET_KEY_COPY, "ctrl+Insert ctrl+shift+c", err, sizeof err) == 0);
    CHECK(air_config_set(&c, AIR_SET_KEY_SEARCH, "none", err, sizeof err) == 0);
    CHECK(air_config_set(&c, AIR_SET_KEY_PASTE, "shift+Insert super+v", err, sizeof err) == 0);
    air_keymap_build(&km, &c, rep, NULL);
    CHECK(reports == 0);
    CHECK(air_keymap_lookup(&km, XKB_KEY_Insert, AIR_MOD_CTRL) == AIR_SET_KEY_COPY);
    CHECK(air_keymap_lookup(&km, XKB_KEY_Insert, AIR_MOD_SHIFT) == AIR_SET_KEY_PASTE);
    CHECK(air_keymap_lookup(&km, XKB_KEY_v, AIR_MOD_SUPER) == AIR_SET_KEY_PASTE);
    CHECK(air_keymap_lookup(&km, XKB_KEY_F, CS) == -1); /* unbound: reaches the program */
    /* unknown names and conflicts are reported and skipped; the first in schema order wins */
    CHECK(air_config_set(&c, AIR_SET_KEY_SEARCH, "ctrl+shift+c ctrl+shift+nosuchkey ctrl+shift+g", err, sizeof err) == 0);
    air_keymap_build(&km, &c, rep, NULL);
    CHECK(reports == 2);
    CHECK(air_keymap_lookup(&km, XKB_KEY_C, CS) == AIR_SET_KEY_COPY);
    CHECK(air_keymap_lookup(&km, XKB_KEY_G, CS) == AIR_SET_KEY_SEARCH);
    CHECK(strstr(last, "nosuchkey") != NULL);
    air_config_free(&c);
    if (failures) { fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    puts("keymap: all tests passed");
    return 0;
}
