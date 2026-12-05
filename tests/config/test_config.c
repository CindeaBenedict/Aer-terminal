#include "nt/config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static unsigned reports;
static void rep(void *ctx, unsigned line, const char *msg) { (void)ctx; (void)line; (void)msg; reports++; }

static char *slurp(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    static char buf[8192];
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = '\0';
    return buf;
}

static void test_defaults_valid(void)
{
    nt_config c;
    CHECK(nt_config_init(&c) == 0); /* every schema default must parse */
    CHECK(NT_SET_COUNT == nt_settings_count);
    CHECK(nt_cfg_i(&c, NT_SET_SCROLLBACK_MIB) == 8);
    CHECK(nt_cfg_n(&c, NT_SET_FONT_SIZE) == 11.0);
    CHECK(!strcmp(nt_cfg_s(&c, NT_SET_FONT_FAMILY), "monospace"));
    CHECK(nt_cfg_e(&c, NT_SET_THEME) == 0);
    for (size_t i = 0; i < nt_settings_count; i++) CHECK(!c.set[i]);
    nt_config_free(&c);
}

static void test_parse_and_validate(void)
{
    nt_config c;
    nt_config_init(&c);
    const char *t =
        "# comment\n[font]\nsize = 13.5\nfamily = \" Iosevka \"\n"
        "[terminal]\ncursor-style = BAR\nscrollback-mib = 99999\ncursor-blink = maybe\n"
        "bogus = 1\nnot a key line\n[appearance\n[appearance]\nbackground-opacity = nan\n";
    reports = 0;
    nt_config_parse(&c, t, strlen(t), rep, NULL);
    CHECK(nt_cfg_n(&c, NT_SET_FONT_SIZE) == 13.5);
    CHECK(!strcmp(nt_cfg_s(&c, NT_SET_FONT_FAMILY), " Iosevka "));
    CHECK(nt_cfg_e(&c, NT_SET_CURSOR_STYLE) == 2);
    CHECK(nt_cfg_i(&c, NT_SET_SCROLLBACK_MIB) == 8); /* out of range: default kept */
    CHECK(!nt_cfg_b(&c, NT_SET_CURSOR_BLINK));
    CHECK(nt_cfg_n(&c, NT_SET_OPACITY) == 1.0);
    CHECK(reports == 6); /* range, bool, unknown key, bad line, bad section, nan */
    char err[128];
    CHECK(nt_config_set(&c, NT_SET_SHELL, "/bin/zsh\x1b[31m", err, sizeof err) == -1);
    CHECK(strstr(err, "control") != NULL);
    CHECK(nt_config_set(&c, NT_SET_PADDING, "12", err, sizeof err) == 0);
    CHECK(nt_config_set(&c, NT_SET_PADDING, "12px", err, sizeof err) == -1);
    CHECK(nt_cfg_i(&c, NT_SET_PADDING) == 12);
    nt_config_reset(&c, NT_SET_PADDING);
    CHECK(nt_cfg_i(&c, NT_SET_PADDING) == 8 && !c.set[NT_SET_PADDING]);
    nt_config_free(&c);
}

static void test_save_roundtrip_preserves_comments(void)
{
    char dir[] = "/tmp/nt-cfg-XXXXXX";
    CHECK(mkdtemp(dir) != NULL);
    char path[256];
    snprintf(path, sizeof path, "%s/sub/nt.conf", dir);

    nt_config c;
    nt_config_init(&c);
    nt_config_set(&c, NT_SET_FONT_SIZE, "14", NULL, 0);
    CHECK(nt_config_save(&c, path) == 0); /* creates parent dir */
    char *s = slurp(path);
    CHECK(s && strstr(s, "[font]\nsize = 14\n"));

    FILE *f = fopen(path, "w");
    fputs("# my notes\n[font]\n# keep me\nsize = 14\nfamily = Hack\n[custom]\nx = y\n", f);
    fclose(f);
    nt_config d;
    nt_config_init(&d);
    CHECK(nt_config_load(&d, path, NULL, NULL) == 0);
    CHECK(!strcmp(nt_cfg_s(&d, NT_SET_FONT_FAMILY), "Hack"));
    nt_config_set(&d, NT_SET_FONT_SIZE, "15", NULL, 0);
    nt_config_reset(&d, NT_SET_FONT_FAMILY);
    nt_config_set(&d, NT_SET_THEME, "light", NULL, 0);
    CHECK(nt_config_save(&d, path) == 0);
    s = slurp(path);
    CHECK(s && !strcmp(s, "# my notes\n[font]\n# keep me\nsize = 15\n[custom]\nx = y\n\n[appearance]\ntheme = light\n"));

    nt_config e;
    nt_config_init(&e);
    nt_config_load(&e, path, NULL, NULL);
    CHECK(nt_cfg_n(&e, NT_SET_FONT_SIZE) == 15 && nt_cfg_e(&e, NT_SET_THEME) == 1);
    CHECK(!strcmp(nt_cfg_s(&e, NT_SET_FONT_FAMILY), "monospace"));
    nt_config_free(&c);
    nt_config_free(&d);
    nt_config_free(&e);
    unlink(path);
    char sub[300];
    snprintf(sub, sizeof sub, "%s/sub", dir);
    rmdir(sub);
    rmdir(dir);
}

static void test_missing_file(void)
{
    nt_config c;
    nt_config_init(&c);
    CHECK(nt_config_load(&c, "/nonexistent/nt/nt.conf", NULL, NULL) == 0);
    nt_config_free(&c);
}

int main(void)
{
    test_defaults_valid();
    test_parse_and_validate();
    test_save_roundtrip_preserves_comments();
    test_missing_file();
    if (failures) { fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    puts("config: all tests passed");
    return 0;
}
