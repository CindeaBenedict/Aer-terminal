/* Key bindings: defaults reproduce the previous fixed shortcuts; custom chords, "none",
 * unknown names and conflicts are handled and reported. */
#include "keymap.h"
#include "input.h"
#include "keysym.h"

#include <stdio.h>
#include <string.h>

static int failures, reports;
static char last[256];
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static void rep(void *ctx, unsigned line, const char *msg)
{
    (void)ctx; (void)line;
    reports++;
    snprintf(last, sizeof last, "%s", msg);
}

/* The macOS defaults, expanded here on any platform: AER_KD is resolved where AER_SETTINGS is
 * expanded, so selecting the second argument yields exactly the strings a macOS build gets. */
#undef AER_KD
#define AER_KD(l, m) m
static const char *const mac_defaults[] = {
#define X(id, sec, key, type, lo, hi, ch, def, apply, label, help) [AER_SET_##id] = type == AER_CFG_KEYS ? def : NULL,
    AER_SETTINGS(X)
#undef X
};
#undef AER_KD
#define AER_KD(l, m) l
static const char *const linux_defaults[] = { /* likewise, on any platform */
#define X(id, sec, key, type, lo, hi, ch, def, apply, label, help) [AER_SET_##id] = type == AER_CFG_KEYS ? def : NULL,
    AER_SETTINGS(X)
#undef X
};

/* Every macOS default parses, nothing conflicts, and the Command shortcuts land where expected. */
static void test_mac_defaults(void)
{
    aer_config c;
    aer_keymap km;
    char err[128];
    CHECK(aer_config_init(&c) == 0);
    for (size_t i = 0; i < sizeof mac_defaults / sizeof mac_defaults[0]; i++)
        if (mac_defaults[i]) CHECK(aer_config_set(&c, i, mac_defaults[i], err, sizeof err) == 0);
    reports = 0;
    aer_keymap_build(&km, &c, rep, NULL);
    if (reports) fprintf(stderr, "mac defaults: %s\n", last);
    CHECK(reports == 0);
    const unsigned S = AER_MOD_SUPER;
    CHECK(aer_keymap_lookup(&km, AER_KS_c, S) == AER_SET_KEY_COPY);
    CHECK(aer_keymap_lookup(&km, AER_KS_v, S) == AER_SET_KEY_PASTE);
    CHECK(aer_keymap_lookup(&km, 't', S) == AER_SET_KEY_NEW_TAB);
    CHECK(aer_keymap_lookup(&km, AER_KS_w, S) == AER_SET_KEY_CLOSE);
    CHECK(aer_keymap_lookup(&km, AER_KS_equal, S) == AER_SET_KEY_FONT_BIGGER);
    CHECK(aer_keymap_lookup(&km, 0x7du /* braceright: Shift+] as macOS reports it */, S | AER_MOD_SHIFT) == AER_SET_KEY_NEXT_TAB);
    CHECK(aer_keymap_lookup(&km, AER_KS_Up, S) == AER_SET_KEY_PROMPT_PREV);
    CHECK(aer_keymap_lookup(&km, AER_KS_c, AER_MOD_CTRL) == -1); /* Ctrl+C reaches the program */
    CHECK(aer_keymap_lookup(&km, AER_KS_Left, AER_MOD_ALT) == -1); /* Option+arrows reach the shell */
    aer_config_free(&c);
}

int main(void)
{
    test_mac_defaults();
    aer_config c;
    aer_keymap km;
    const unsigned CS = AER_MOD_CTRL | AER_MOD_SHIFT;
    char err[128];
    CHECK(aer_config_init(&c) == 0);
    for (size_t i = 0; i < sizeof linux_defaults / sizeof linux_defaults[0]; i++)
        if (linux_defaults[i]) CHECK(aer_config_set(&c, i, linux_defaults[i], err, sizeof err) == 0);
    aer_keymap_build(&km, &c, rep, NULL);
    CHECK(reports == 0);
    CHECK(aer_keymap_lookup(&km, AER_KS_C, CS) == AER_SET_KEY_COPY); /* shifted keysym */
    CHECK(aer_keymap_lookup(&km, AER_KS_c, CS) == AER_SET_KEY_COPY);
    CHECK(aer_keymap_lookup(&km, AER_KS_c, AER_MOD_CTRL) == -1);     /* Ctrl+C goes to the program */
    CHECK(aer_keymap_lookup(&km, AER_KS_V, CS) == AER_SET_KEY_PASTE);
    CHECK(aer_keymap_lookup(&km, AER_KS_F, CS) == AER_SET_KEY_SEARCH);
    CHECK(aer_keymap_lookup(&km, AER_KS_plus, CS) == AER_SET_KEY_FONT_BIGGER);
    CHECK(aer_keymap_lookup(&km, AER_KS_equal, CS) == AER_SET_KEY_FONT_BIGGER);
    CHECK(aer_keymap_lookup(&km, AER_KS_underscore, CS) == AER_SET_KEY_FONT_SMALLER);
    CHECK(aer_keymap_lookup(&km, AER_KS_parenright, CS) == AER_SET_KEY_FONT_RESET);
    CHECK(aer_keymap_lookup(&km, AER_KS_Page_Up, AER_MOD_SHIFT) == AER_SET_KEY_PAGE_UP);
    CHECK(aer_keymap_lookup(&km, AER_KS_Page_Up, 0) == -1);
    CHECK(aer_keymap_lookup(&km, AER_KS_End, AER_MOD_SHIFT) == AER_SET_KEY_SCROLL_BOTTOM);
    CHECK(aer_keymap_lookup(&km, AER_KS_C, CS | AER_MOD_ALT) == -1); /* extra modifier: no match */
    CHECK(aer_config_set(&c, AER_SET_KEY_COPY, "ctrl+Insert ctrl+shift+c", err, sizeof err) == 0);
    CHECK(aer_config_set(&c, AER_SET_KEY_SEARCH, "none", err, sizeof err) == 0);
    CHECK(aer_config_set(&c, AER_SET_KEY_PASTE, "shift+Insert super+v", err, sizeof err) == 0);
    aer_keymap_build(&km, &c, rep, NULL);
    CHECK(reports == 0);
    CHECK(aer_keymap_lookup(&km, AER_KS_Insert, AER_MOD_CTRL) == AER_SET_KEY_COPY);
    CHECK(aer_keymap_lookup(&km, AER_KS_Insert, AER_MOD_SHIFT) == AER_SET_KEY_PASTE);
    CHECK(aer_keymap_lookup(&km, AER_KS_v, AER_MOD_SUPER) == AER_SET_KEY_PASTE);
    CHECK(aer_keymap_lookup(&km, AER_KS_F, CS) == -1); /* unbound: reaches the program */
    /* unknown names and conflicts are reported and skipped; the first in schema order wins */
    CHECK(aer_config_set(&c, AER_SET_KEY_SEARCH, "ctrl+shift+c ctrl+shift+nosuchkey ctrl+shift+y", err, sizeof err) == 0);
    aer_keymap_build(&km, &c, rep, NULL);
    CHECK(reports == 2);
    CHECK(aer_keymap_lookup(&km, AER_KS_C, CS) == AER_SET_KEY_COPY);
    CHECK(aer_keymap_lookup(&km, AER_KS_Y, CS) == AER_SET_KEY_SEARCH);
    CHECK(strstr(last, "nosuchkey") != NULL);
    aer_config_free(&c);
    if (failures) { fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    puts("keymap: all tests passed");
    return 0;
}
