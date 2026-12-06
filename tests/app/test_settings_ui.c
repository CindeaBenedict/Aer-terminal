/* Settings page model, without a display: every schema setting is on exactly one page, keyboard
 * and pointer edits are validated and written to the config file (comments preserved), invalid
 * values are rejected with a message, per-row and global reset work, search filters across pages. */
#include "settings_ui.h"
#include "input.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <xkbcommon/xkbcommon-keysyms.h>

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static char path[256];
static aer_config cfg;
static aer_palette pal;
static sui_env env;

static void reload(void)
{
    aer_config_free(&cfg);
    CHECK(aer_config_init(&cfg) == 0);
    CHECK(aer_config_load(&cfg, path, NULL, NULL) == 0);
    env.cfg = &cfg;
}

/* Run an event; reload the config like the app does when the file changed. */
static int run(int r)
{
    if (r == SUI_CHANGED) reload();
    return r;
}

static int key(sui *s, uint32_t ks, const char *t)
{
    return run(sui_key(s, &env, ks, t, strlen(t), 0));
}

static void type(sui *s, const char *t)
{
    for (; *t; t++) {
        char c[2] = { *t, 0 };
        key(s, (uint32_t)(unsigned char)*t, c);
    }
}

static char *slurp(void)
{
    static char buf[8192];
    FILE *f = fopen(path, "r");
    size_t n = f ? fread(buf, 1, sizeof buf - 1, f) : 0;
    if (f) fclose(f);
    buf[n] = 0;
    return buf;
}

int main(void)
{
    /* Page mapping covers the schema. */
    int per_page[SUI_NPAGES] = { 0 };
    for (size_t i = 0; i < aer_settings_count; i++) {
        enum sui_page p = sui_page_of(i);
        CHECK(p < SUI_ABOUT);
        per_page[p]++;
    }
    for (int p = 0; p < SUI_ABOUT; p++) CHECK(per_page[p] > 0);
    CHECK(per_page[SUI_KEYBINDINGS] > 30);

    char dir[] = "/tmp/aer-sui-XXXXXX";
    CHECK(mkdtemp(dir) != NULL);
    snprintf(path, sizeof path, "%s/aer.conf", dir);
    FILE *f = fopen(path, "w");
    CHECK(f != NULL);
    fputs("# my comment\n[appearance]\npadding = 4\n", f);
    fclose(f);
    aer_config_init(&cfg);
    reload();
    aer_palette_init(&pal, AER_THEME_DARK);
    env = (sui_env){ .font = NULL, .pal = &pal, .scale = 1.0, .cfg = &cfg, .cfg_path = path };

    sui *s = sui_new();
    CHECK(s && sui_current_page(s) == SUI_GENERAL);

    /* Appearance (schema order): cursor style, cursor blink, theme, opacity, padding. */
    CHECK(key(s, XKB_KEY_Page_Down, "") == SUI_REDRAW);
    CHECK(sui_current_page(s) == SUI_APPEARANCE);
    CHECK(key(s, XKB_KEY_Down, "") == SUI_REDRAW);
    CHECK(key(s, XKB_KEY_Right, "") == SUI_CHANGED);               /* cursor style: block -> underline */
    CHECK(aer_cfg_e(&cfg, AER_SET_CURSOR_STYLE) == 1);
    key(s, XKB_KEY_Down, "");
    CHECK(key(s, XKB_KEY_space, " ") == SUI_CHANGED);              /* blink on */
    CHECK(aer_cfg_b(&cfg, AER_SET_CURSOR_BLINK));
    key(s, XKB_KEY_Down, "");
    CHECK(key(s, XKB_KEY_Right, "") == SUI_CHANGED);               /* theme: dark -> light */
    CHECK(aer_cfg_e(&cfg, AER_SET_THEME) == AER_THEME_LIGHT);
    key(s, XKB_KEY_Down, "");
    CHECK(key(s, XKB_KEY_Right, "") == SUI_NONE);                  /* opacity already at max 1.0 */
    CHECK(key(s, XKB_KEY_Left, "") == SUI_CHANGED);
    CHECK(aer_cfg_n(&cfg, AER_SET_OPACITY) > 0.94 && aer_cfg_n(&cfg, AER_SET_OPACITY) < 0.96);
    key(s, XKB_KEY_Down, "");
    CHECK(key(s, XKB_KEY_Right, "") == SUI_CHANGED);               /* padding 4 -> 5 */
    CHECK(aer_cfg_i(&cfg, AER_SET_PADDING) == 5);
    CHECK(strstr(slurp(), "# my comment") != NULL);                 /* comments survive */
    CHECK(key(s, XKB_KEY_Delete, "") == SUI_CHANGED);              /* per-row reset */
    CHECK(aer_cfg_i(&cfg, AER_SET_PADDING) == 8 && !cfg.set[AER_SET_PADDING]);

    /* Typography: font size steps by 0.5 within bounds. */
    key(s, XKB_KEY_Page_Down, "");
    CHECK(sui_current_page(s) == SUI_TYPOGRAPHY);
    key(s, XKB_KEY_Down, "");
    key(s, XKB_KEY_Down, "");
    CHECK(key(s, XKB_KEY_Right, "") == SUI_CHANGED);
    CHECK(aer_cfg_n(&cfg, AER_SET_FONT_SIZE) > 11.49 && aer_cfg_n(&cfg, AER_SET_FONT_SIZE) < 11.51);

    /* General: text edit of the shell, commit with Return; Escape cancels. */
    key(s, XKB_KEY_Page_Up, "");
    key(s, XKB_KEY_Page_Up, "");
    CHECK(sui_current_page(s) == SUI_GENERAL);
    key(s, XKB_KEY_Down, "");
    CHECK(key(s, XKB_KEY_Return, "\r") == SUI_REDRAW);              /* begin editing */
    type(s, "/bin/sh");
    CHECK(key(s, XKB_KEY_Return, "\r") == SUI_CHANGED);
    CHECK(!strcmp(aer_cfg_s(&cfg, AER_SET_SHELL), "/bin/sh"));
    key(s, XKB_KEY_Return, "\r");
    type(s, "xyz");
    CHECK(key(s, XKB_KEY_Escape, "") == SUI_REDRAW);
    CHECK(!strcmp(aer_cfg_s(&cfg, AER_SET_SHELL), "/bin/sh"));

    /* Invalid value: TERM is limited to 64 bytes. File unchanged, message shown. */
    key(s, XKB_KEY_Down, "");
    key(s, XKB_KEY_Return, "\r");
    type(s, "0123456789012345678901234567890123456789012345678901234567890123456789");
    CHECK(key(s, XKB_KEY_Return, "\r") == SUI_REDRAW);
    CHECK(sui_status(s)[0] != 0);
    CHECK(!strcmp(aer_cfg_s(&cfg, AER_SET_TERM), "xterm-256color"));
    CHECK(key(s, XKB_KEY_Escape, "") == SUI_REDRAW);                /* the field stayed open: cancel it */
    /* Control bytes (C0, C1) and invalid UTF-8 never enter a field. */
    key(s, XKB_KEY_Return, "\r");
    CHECK(run(sui_paste(s, &env, "\xc2\x85\xff\xfe\xc3", 5)) == SUI_REDRAW);
    CHECK(run(sui_paste(s, &env, "a\x1b[31mb\n", 9)) == SUI_REDRAW);
    CHECK(key(s, XKB_KEY_Return, "\r") == SUI_CHANGED);
    CHECK(!strcmp(aer_cfg_s(&cfg, AER_SET_TERM), "xterm-256colora[31mb"));

    /* Key bindings: unknown key names and chords taken from another action are rejected. */
    key(s, XKB_KEY_Escape, "");
    type(s, "next tab");
    key(s, XKB_KEY_Down, "");
    key(s, XKB_KEY_Return, "\r");
    run(sui_key(s, &env, XKB_KEY_u, "", 0, AER_MOD_CTRL));
    type(s, "ctrl+Nonsense");
    CHECK(key(s, XKB_KEY_Return, "\r") == SUI_REDRAW);
    CHECK(strstr(sui_status(s), "unknown key name") != NULL);
    key(s, XKB_KEY_Return, "\r");
    run(sui_key(s, &env, XKB_KEY_u, "", 0, AER_MOD_CTRL));
    type(s, "ctrl+shift+c");                                        /* copy's chord */
    CHECK(key(s, XKB_KEY_Return, "\r") == SUI_REDRAW);
    CHECK(strstr(sui_status(s), "already bound") != NULL);
    key(s, XKB_KEY_Return, "\r");
    run(sui_key(s, &env, XKB_KEY_u, "", 0, AER_MOD_CTRL));
    type(s, "ctrl+F12");
    CHECK(key(s, XKB_KEY_Return, "\r") == SUI_CHANGED);
    CHECK(!strcmp(aer_cfg_s(&cfg, AER_SET_KEY_NEXT_TAB), "ctrl+F12"));
    CHECK(key(s, XKB_KEY_Escape, "") == SUI_REDRAW);                /* clears the search */

    /* Search: type to filter across pages; Escape clears. */
    key(s, XKB_KEY_Escape, "");
    type(s, "osc 52");
    CHECK(key(s, XKB_KEY_Down, "") == SUI_REDRAW);
    CHECK(key(s, XKB_KEY_Right, "") == SUI_CHANGED);               /* clipboard-write: allow -> deny */
    CHECK(aer_cfg_e(&cfg, AER_SET_CLIPBOARD_WRITE) == 1);
    CHECK(key(s, XKB_KEY_Escape, "") == SUI_REDRAW);

    /* Pointer: leaving a text field for another page commits it (and asks for a reload); an invalid
     * value keeps the field open with its message. Geometry without a font: 8x16 cells at scale 1. */
    aer_rect area = { 0, 0, 1600, 1000 };
    int gy = 20 + 16 + 16 + 16 + SUI_GENERAL * (16 + 14) + 5, ay = 20 + 16 + 16 + 16 + SUI_APPEARANCE * (16 + 14) + 5;
    run(sui_pointer(s, &env, area, 1, 20, gy, 1));
    run(sui_pointer(s, &env, area, 2, 20, gy, 1));
    key(s, XKB_KEY_Down, "");
    key(s, XKB_KEY_Return, "\r");
    run(sui_key(s, &env, XKB_KEY_u, "", 0, AER_MOD_CTRL));
    type(s, "/bin/bash");
    run(sui_pointer(s, &env, area, 1, 20, ay, 1));
    CHECK(run(sui_pointer(s, &env, area, 2, 20, ay, 1)) == SUI_CHANGED);
    CHECK(!strcmp(aer_cfg_s(&cfg, AER_SET_SHELL), "/bin/bash") && sui_current_page(s) == SUI_APPEARANCE);
    run(sui_pointer(s, &env, area, 1, 20, gy, 1));
    run(sui_pointer(s, &env, area, 2, 20, gy, 1));
    key(s, XKB_KEY_Down, "");
    key(s, XKB_KEY_Down, "");
    key(s, XKB_KEY_Return, "\r");
    type(s, "0123456789012345678901234567890123456789012345678901234567890123456789");
    run(sui_pointer(s, &env, area, 1, 20, ay, 1));
    CHECK(run(sui_pointer(s, &env, area, 2, 20, ay, 1)) == SUI_REDRAW);
    CHECK(sui_current_page(s) == SUI_GENERAL && sui_status(s)[0] != 0);
    key(s, XKB_KEY_Escape, "");

    int ny = 20 + 16 + 16 + 16 + SUI_ABOUT * (16 + 14) + 5;
    run(sui_pointer(s, &env, area, 1, 20, ny, 1));
    CHECK(run(sui_pointer(s, &env, area, 2, 20, ny, 1)) == SUI_REDRAW);
    CHECK(sui_current_page(s) == SUI_ABOUT);

    /* Reset all needs two activations. Its button is the rightmost header action. */
    int rx = 216 + 40 + 820 - 5, ry = 28 + 5;
    run(sui_pointer(s, &env, area, 1, rx, ry, 1));
    CHECK(run(sui_pointer(s, &env, area, 2, rx, ry, 1)) == SUI_REDRAW);
    CHECK(cfg.set[AER_SET_SHELL]);
    run(sui_pointer(s, &env, area, 1, rx, ry, 1));
    CHECK(run(sui_pointer(s, &env, area, 2, rx, ry, 1)) == SUI_CHANGED);
    for (size_t i = 0; i < aer_settings_count; i++) CHECK(!cfg.set[i]);
    CHECK(strstr(slurp(), "# my comment") != NULL);

    /* Narrow window (400 px): nav shrinks to 11 cells + 34, page actions get their own line and
     * wrap (Open config file, Reload; then Reset all below), so none is cut off or under the nav. */
    aer_rect narrow = { 0, 0, 400, 600 };
    run(sui_pointer(s, &env, narrow, 1, 300, 28 + 5, 1));
    CHECK(run(sui_pointer(s, &env, narrow, 2, 300, 28 + 5, 1)) == SUI_RELOAD);
    run(sui_pointer(s, &env, narrow, 1, 150, 28 + 28 + 8 + 5, 1));
    CHECK(run(sui_pointer(s, &env, narrow, 2, 150, 28 + 28 + 8 + 5, 1)) == SUI_REDRAW); /* Reset all armed */
    key(s, XKB_KEY_Escape, "");

    /* A symlinked config is written through to its target; the link and the mode are kept. */
    char target[300];
    snprintf(target, sizeof target, "%s/real.conf", dir);
    rename(path, target);
    chmod(target, 0644);
    CHECK(symlink("real.conf", path) == 0);
    reload();
    key(s, XKB_KEY_Page_Up, ""); /* General */
    while (sui_current_page(s) != SUI_PRIVACY) key(s, XKB_KEY_Page_Down, "");
    key(s, XKB_KEY_Down, "");
    CHECK(key(s, XKB_KEY_Right, "") == SUI_CHANGED);
    struct stat st;
    CHECK(lstat(path, &st) == 0 && S_ISLNK(st.st_mode));
    CHECK(stat(target, &st) == 0 && (st.st_mode & 0777) == 0644);
    CHECK(strstr(slurp(), "clipboard-write") != NULL);

    sui_free(s);
    aer_config_free(&cfg);
    unlink(target);
    unlink(path);
    rmdir(dir);
    if (failures) fprintf(stderr, "%d failure(s)\n", failures);
    return failures != 0;
}
