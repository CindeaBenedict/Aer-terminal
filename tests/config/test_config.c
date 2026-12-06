#include "aer/config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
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
    aer_config c;
    CHECK(aer_config_init(&c) == 0); /* every schema default must parse */
    CHECK(AER_SET_COUNT == aer_settings_count);
    CHECK(aer_cfg_i(&c, AER_SET_SCROLLBACK_MIB) == 8);
    CHECK(aer_cfg_n(&c, AER_SET_FONT_SIZE) == 11.0);
    CHECK(!strcmp(aer_cfg_s(&c, AER_SET_FONT_FAMILY), "monospace"));
    CHECK(aer_cfg_e(&c, AER_SET_THEME) == 0);
    for (size_t i = 0; i < aer_settings_count; i++) CHECK(!c.set[i]);
    aer_config_free(&c);
}

static void test_parse_and_validate(void)
{
    aer_config c;
    aer_config_init(&c);
    const char *t =
        "# comment\n[font]\nsize = 13.5\nfamily = \" Iosevka \"\n"
        "[terminal]\ncursor-style = BAR\nscrollback-mib = 99999\ncursor-blink = maybe\n"
        "bogus = 1\nnot a key line\n[appearance\n[appearance]\nbackground-opacity = nan\n";
    reports = 0;
    aer_config_parse(&c, t, strlen(t), rep, NULL);
    CHECK(aer_cfg_n(&c, AER_SET_FONT_SIZE) == 13.5);
    CHECK(!strcmp(aer_cfg_s(&c, AER_SET_FONT_FAMILY), " Iosevka "));
    CHECK(aer_cfg_e(&c, AER_SET_CURSOR_STYLE) == 2);
    CHECK(aer_cfg_i(&c, AER_SET_SCROLLBACK_MIB) == 8); /* out of range: default kept */
    CHECK(!aer_cfg_b(&c, AER_SET_CURSOR_BLINK));
    CHECK(aer_cfg_n(&c, AER_SET_OPACITY) == 1.0);
    CHECK(reports == 6); /* range, bool, unknown key, bad line, bad section, nan */
    char err[128];
    CHECK(aer_config_set(&c, AER_SET_SHELL, "/bin/zsh\x1b[31m", err, sizeof err) == -1);
    CHECK(strstr(err, "control") != NULL);
    CHECK(aer_config_set(&c, AER_SET_PADDING, "12", err, sizeof err) == 0);
    CHECK(aer_config_set(&c, AER_SET_PADDING, "12px", err, sizeof err) == -1);
    CHECK(aer_cfg_i(&c, AER_SET_PADDING) == 12);
    aer_config_reset(&c, AER_SET_PADDING);
    CHECK(aer_cfg_i(&c, AER_SET_PADDING) == 8 && !c.set[AER_SET_PADDING]);
    aer_config_free(&c);
}

static void test_save_roundtrip_preserves_comments(void)
{
    char dir[] = "/tmp/aer-cfg-XXXXXX";
    CHECK(mkdtemp(dir) != NULL);
    char path[256];
    snprintf(path, sizeof path, "%s/sub/aer.conf", dir);

    aer_config c;
    aer_config_init(&c);
    aer_config_set(&c, AER_SET_FONT_SIZE, "14", NULL, 0);
    CHECK(aer_config_save(&c, path) == 0); /* creates parent dir */
    char *s = slurp(path);
    CHECK(s && strstr(s, "[font]\nsize = 14\n"));

    FILE *f = fopen(path, "w");
    fputs("# my notes\n[font]\n# keep me\nsize = 14\nfamily = Hack\n[custom]\nx = y\n", f);
    fclose(f);
    aer_config d;
    aer_config_init(&d);
    CHECK(aer_config_load(&d, path, NULL, NULL) == 0);
    CHECK(!strcmp(aer_cfg_s(&d, AER_SET_FONT_FAMILY), "Hack"));
    aer_config_set(&d, AER_SET_FONT_SIZE, "15", NULL, 0);
    aer_config_reset(&d, AER_SET_FONT_FAMILY);
    aer_config_set(&d, AER_SET_THEME, "light", NULL, 0);
    CHECK(aer_config_save(&d, path) == 0);
    s = slurp(path);
    CHECK(s && !strcmp(s, "# my notes\n[font]\n# keep me\nsize = 15\n[custom]\nx = y\n\n[appearance]\ntheme = light\n"));

    aer_config e;
    aer_config_init(&e);
    aer_config_load(&e, path, NULL, NULL);
    CHECK(aer_cfg_n(&e, AER_SET_FONT_SIZE) == 15 && aer_cfg_e(&e, AER_SET_THEME) == 1);
    CHECK(!strcmp(aer_cfg_s(&e, AER_SET_FONT_FAMILY), "monospace"));
    aer_config_free(&c);
    aer_config_free(&d);
    aer_config_free(&e);
    unlink(path);
    char sub[300];
    snprintf(sub, sizeof sub, "%s/sub", dir);
    rmdir(sub);
    rmdir(dir);
}

static void test_missing_file(void)
{
    aer_config c;
    aer_config_init(&c);
    CHECK(aer_config_load(&c, "/nonexistent/aer/aer.conf", NULL, NULL) == 0);
    aer_config_free(&c);
}

/* Rename compatibility: aer.conf wins; without it an existing air/air.conf, then nt/nt.conf. */
static void test_legacy_path(void)
{
    char dir[] = "/tmp/aer-legacy-XXXXXX", p[512], want[512];
    CHECK(mkdtemp(dir) != NULL);
    setenv("XDG_CONFIG_HOME", dir, 1);
    CHECK(aer_config_default_path(p, sizeof p) == 0);
    snprintf(want, sizeof want, "%s/aer/aer.conf", dir);
    CHECK(strcmp(p, want) == 0); /* neither exists: new name */
    snprintf(want, sizeof want, "%s/nt", dir); mkdir(want, 0700);
    snprintf(want, sizeof want, "%s/nt/nt.conf", dir);
    FILE *f = fopen(want, "w"); CHECK(f != NULL); if (f) fclose(f);
    CHECK(aer_config_default_path(p, sizeof p) == 0);
    CHECK(strcmp(p, want) == 0); /* legacy only: legacy */
    char a[512]; snprintf(a, sizeof a, "%s/aer", dir); mkdir(a, 0700);
    snprintf(a, sizeof a, "%s/aer/aer.conf", dir);
    f = fopen(a, "w"); CHECK(f != NULL); if (f) fclose(f);
    CHECK(aer_config_default_path(p, sizeof p) == 0);
    CHECK(strcmp(p, a) == 0); /* both: new name */
    unlink(a); unlink(want);
    snprintf(a, sizeof a, "%s/aer", dir); rmdir(a);
    snprintf(a, sizeof a, "%s/nt", dir); rmdir(a);
    /* pre-rename air/air.conf is preferred over nt/nt.conf when aer/aer.conf is absent */
    char b[512]; snprintf(b, sizeof b, "%s/air", dir); mkdir(b, 0700);
    snprintf(want, sizeof want, "%s/nt", dir); mkdir(want, 0700);
    snprintf(want, sizeof want, "%s/nt/nt.conf", dir); f = fopen(want, "w"); if (f) fclose(f);
    snprintf(b, sizeof b, "%s/air/air.conf", dir); f = fopen(b, "w"); CHECK(f != NULL); if (f) fclose(f);
    CHECK(aer_config_default_path(p, sizeof p) == 0);
    CHECK(strcmp(p, b) == 0);
    unlink(b); unlink(want);
    snprintf(b, sizeof b, "%s/air", dir); rmdir(b);
    snprintf(b, sizeof b, "%s/nt", dir); rmdir(b);
    rmdir(dir);
    unsetenv("XDG_CONFIG_HOME");
}

static void test_keys_syntax(void)
{
    aer_config c;
    char err[128];
    CHECK(aer_config_init(&c) == 0);
    static const char *const ok[] = { "none", "ctrl+shift+c", "  ctrl+Insert   shift+Page_Up ", "F11", "super+alt+ctrl+shift+x" };
    static const char *const bad[] = { "", "   ", "ctrl+", "ctrl+shift+c+", "ctrl+-", "a!", "ctrl+shift+c,ctrl+v", "hyper+x",
                                       "ctrl+aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa" };
    for (size_t i = 0; i < sizeof ok / sizeof *ok; i++) CHECK(aer_config_set(&c, AER_SET_KEY_COPY, ok[i], err, sizeof err) == 0);
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) CHECK(aer_config_set(&c, AER_SET_KEY_COPY, bad[i], err, sizeof err) < 0);
    char out[64];
    CHECK(aer_config_set(&c, AER_SET_KEY_COPY, "ctrl+Insert", err, sizeof err) == 0);
    aer_config_format(&c, AER_SET_KEY_COPY, out, sizeof out);
    CHECK(strcmp(out, "ctrl+Insert") == 0);
    aer_config_free(&c);
}

int main(void)
{
    test_defaults_valid();
    test_parse_and_validate();
    test_save_roundtrip_preserves_comments();
    test_missing_file();
    test_legacy_path();
    test_keys_syntax();
    if (failures) { fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    puts("config: all tests passed");
    return 0;
}
