#include "aer/config.h"

#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define AER_CONFIG_MAX_FILE (1u << 20)

const char *const aer_choice_cursor[] = { "block", "underline", "bar", NULL };
const char *const aer_choice_allow[] = { "allow", "deny", NULL };
const char *const aer_choice_theme[] = { "dark", "light", "system", NULL }; /* system: XDG Settings portal */
const char *const aer_choice_notify[] = { "unfocused", "always", "never", NULL };

const aer_setting_def aer_settings[] = {
#define AER_X_DEF(id, sec, k, ty, mn, mx, ch, df, ap, lb, hp) \
    { .section = sec, .key = k, .label = lb, .help = hp, .type = ty, .min = mn, .max = mx, \
      .choices = ch, .def = df, .apply = ap },
    AER_SETTINGS(AER_X_DEF)
#undef AER_X_DEF
};
const size_t aer_settings_count = sizeof aer_settings / sizeof aer_settings[0];

static void errf(char *err, size_t cap, const char *msg, const aer_setting_def *d)
{
    if (err && cap) snprintf(err, cap, "%s.%s: %s", d->section, d->key, msg);
}

/* Syntax of a KEYS value: "none", or chords separated by spaces; a chord is "+"-joined
 * modifiers followed by one key name of [A-Za-z0-9_] (at most 32 characters). */
static int keys_check(const char *t)
{
    if (!strcmp(t, "none")) return 0;
    int chords = 0;
    for (const char *p = t; *p;) {
        while (*p == ' ') p++;
        if (!*p) break;
        for (;;) {
            static const char *const mods[] = { "ctrl+", "shift+", "alt+", "super+" };
            size_t i = 0;
            for (; i < 4; i++) if (!strncmp(p, mods[i], strlen(mods[i]))) break;
            if (i == 4) break;
            p += strlen(mods[i]);
        }
        size_t n = 0;
        while (p[n] && p[n] != ' ') {
            char c = p[n];
            if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_')) return -1;
            n++;
        }
        if (n == 0 || n > 32) return -1;
        p += n;
        chords++;
    }
    return chords > 0 ? 0 : -1;
}

static int parse_str(const aer_setting_def *d, const char *t, aer_cfg_value *out, char *err, size_t cap)
{
    size_t n = strlen(t);
    if ((double)n > d->max) { errf(err, cap, "too long", d); return -1; }
    for (size_t i = 0; i < n; i++)
        if ((unsigned char)t[i] < 0x20 || t[i] == 0x7f) { errf(err, cap, "control characters are not allowed", d); return -1; }
    char *s = malloc(n + 1);
    if (!s) { errf(err, cap, "out of memory", d); return -1; }
    memcpy(s, t, n + 1);
    out->s = s;
    return 0;
}

/* Parse text into *out per the setting's type. On success for STR/KEYS, out->s is newly owned. */
static int parse_value(const aer_setting_def *d, const char *t, aer_cfg_value *out, char *err,
                       size_t cap)
{
    char *end;
    switch (d->type) {
    case AER_CFG_BOOL:
        if (!strcasecmp(t, "true") || !strcasecmp(t, "yes") || !strcasecmp(t, "on") || !strcmp(t, "1"))
            out->b = true;
        else if (!strcasecmp(t, "false") || !strcasecmp(t, "no") || !strcasecmp(t, "off") || !strcmp(t, "0"))
            out->b = false;
        else { errf(err, cap, "expected true or false", d); return -1; }
        return 0;
    case AER_CFG_INT: {
        errno = 0;
        long long v = strtoll(t, &end, 10);
        if (errno || end == t || *end) { errf(err, cap, "expected a whole number", d); return -1; }
        if ((double)v < d->min || (double)v > d->max) { errf(err, cap, "out of range", d); return -1; }
        out->i = v;
        return 0;
    }
    case AER_CFG_NUM: {
        errno = 0;
        double v = strtod(t, &end);
        if (errno || end == t || *end || !isfinite(v)) { errf(err, cap, "expected a number", d); return -1; }
        if (v < d->min || v > d->max) { errf(err, cap, "out of range", d); return -1; }
        out->n = v;
        return 0;
    }
    case AER_CFG_KEYS:
        if (keys_check(t) < 0) { errf(err, cap, "expected key chords like ctrl+shift+c, or none", d); return -1; }
        return parse_str(d, t, out, err, cap);
    case AER_CFG_STR:
        return parse_str(d, t, out, err, cap);
    case AER_CFG_ENUM:
        for (int i = 0; d->choices[i]; i++)
            if (!strcasecmp(t, d->choices[i])) { out->e = i; return 0; }
        errf(err, cap, "not one of the allowed choices", d);
        return -1;
    case AER_CFG_COLOR: {
        if (t[0] != '#' || strlen(t) != 7) { errf(err, cap, "expected #rrggbb", d); return -1; }
        unsigned long v = strtoul(t + 1, &end, 16);
        if (*end) { errf(err, cap, "expected #rrggbb", d); return -1; }
        out->rgb = (uint32_t)v;
        return 0;
    }
    }
    return -1;
}

static void free_value(const aer_setting_def *d, aer_cfg_value *v)
{
    if (d->type == AER_CFG_STR || d->type == AER_CFG_KEYS) { free(v->s); v->s = NULL; }
}

int aer_config_init(aer_config *c)
{
    c->v = calloc(aer_settings_count, sizeof *c->v);
    c->set = calloc(aer_settings_count, sizeof *c->set);
    if (!c->v || !c->set) { free(c->v); free(c->set); c->v = NULL; c->set = NULL; return -1; }
    for (size_t i = 0; i < aer_settings_count; i++) {
        if (parse_value(&aer_settings[i], aer_settings[i].def, &c->v[i], NULL, 0) < 0) {
            aer_config_free(c); /* only on ENOMEM; defaults are tested */
            return -1;
        }
    }
    return 0;
}

void aer_config_free(aer_config *c)
{
    if (!c->v) return;
    for (size_t i = 0; i < aer_settings_count; i++) free_value(&aer_settings[i], &c->v[i]);
    free(c->v);
    free(c->set);
    c->v = NULL;
    c->set = NULL;
}

int aer_config_find(const char *section, const char *key)
{
    for (size_t i = 0; i < aer_settings_count; i++)
        if (!strcmp(aer_settings[i].section, section) && !strcmp(aer_settings[i].key, key)) return (int)i;
    return -1;
}

int aer_config_set(aer_config *c, size_t idx, const char *text, char *err, size_t errcap)
{
    if (idx >= aer_settings_count) return -1;
    aer_cfg_value v;
    if (parse_value(&aer_settings[idx], text, &v, err, errcap) < 0) return -1;
    free_value(&aer_settings[idx], &c->v[idx]);
    c->v[idx] = v;
    c->set[idx] = true;
    return 0;
}

void aer_config_reset(aer_config *c, size_t idx)
{
    if (idx >= aer_settings_count) return;
    aer_cfg_value v;
    if (parse_value(&aer_settings[idx], aer_settings[idx].def, &v, NULL, 0) < 0) return;
    free_value(&aer_settings[idx], &c->v[idx]);
    c->v[idx] = v;
    c->set[idx] = false;
}

size_t aer_config_format(const aer_config *c, size_t idx, char *out, size_t cap)
{
    const aer_setting_def *d = &aer_settings[idx];
    const aer_cfg_value *v = &c->v[idx];
    int n = 0;
    switch (d->type) {
    case AER_CFG_BOOL: n = snprintf(out, cap, "%s", v->b ? "true" : "false"); break;
    case AER_CFG_INT: n = snprintf(out, cap, "%lld", (long long)v->i); break;
    case AER_CFG_NUM: n = snprintf(out, cap, "%g", v->n); break;
    case AER_CFG_ENUM: n = snprintf(out, cap, "%s", d->choices[v->e]); break;
    case AER_CFG_COLOR: n = snprintf(out, cap, "#%06x", (unsigned)v->rgb); break;
    case AER_CFG_KEYS: n = snprintf(out, cap, "%s", v->s); break;
    case AER_CFG_STR: {
        size_t l = strlen(v->s);
        bool q = l && (v->s[0] == ' ' || v->s[l - 1] == ' ' || v->s[0] == '"');
        n = snprintf(out, cap, q ? "\"%s\"" : "%s", v->s);
        break;
    }
    }
    if (n < 0) n = 0;
    return (size_t)n < cap ? (size_t)n : cap - 1;
}

/* ---- line scanner shared by parse and save ---- */

struct line {
    const char *p; size_t len;          /* raw line without '\n' */
    char section[64];                   /* current section after this line */
    char key[64]; const char *val; size_t vlen; /* key line if key[0] */
    bool is_section, bad;
};

static const char *trim(const char *s, size_t *len)
{
    while (*len && (s[0] == ' ' || s[0] == '\t')) { s++; (*len)--; }
    while (*len && (s[*len - 1] == ' ' || s[*len - 1] == '\t' || s[*len - 1] == '\r')) (*len)--;
    return s;
}

static void scan_line(struct line *L)
{
    size_t n = L->len;
    const char *s = trim(L->p, &n);
    L->key[0] = '\0';
    L->is_section = L->bad = false;
    if (!n || s[0] == '#' || s[0] == ';') return;
    if (s[0] == '[') {
        if (s[n - 1] != ']' || n - 2 >= sizeof L->section) { L->bad = true; return; }
        memcpy(L->section, s + 1, n - 2);
        L->section[n - 2] = '\0';
        L->is_section = true;
        return;
    }
    const char *eq = memchr(s, '=', n);
    if (!eq) { L->bad = true; return; }
    size_t kl = (size_t)(eq - s);
    const char *k = trim(s, &kl);
    if (!kl || kl >= sizeof L->key) { L->bad = true; return; }
    memcpy(L->key, k, kl);
    L->key[kl] = '\0';
    size_t vl = n - (size_t)(eq + 1 - s);
    L->val = trim(eq + 1, &vl);
    if (vl >= 2 && L->val[0] == '"' && L->val[vl - 1] == '"') { L->val++; vl -= 2; }
    L->vlen = vl;
}

void aer_config_parse(aer_config *c, const char *text, size_t len, aer_cfg_report rep, void *ctx)
{
    struct line L = { 0 };
    unsigned lineno = 0;
    size_t off = 0;
    while (off < len) {
        const char *nl = memchr(text + off, '\n', len - off);
        L.p = text + off;
        L.len = nl ? (size_t)(nl - L.p) : len - off;
        off += L.len + 1;
        lineno++;
        scan_line(&L);
        char msg[160];
        if (L.bad) { if (rep) rep(ctx, lineno, "cannot parse line"); continue; }
        if (!L.key[0]) continue;
        int idx = aer_config_find(L.section, L.key);
        if (idx < 0) {
            snprintf(msg, sizeof msg, "unknown setting %s.%s (kept, ignored)", L.section, L.key);
            if (rep) rep(ctx, lineno, msg);
            continue;
        }
        char val[1100];
        if (L.vlen >= sizeof val) { if (rep) rep(ctx, lineno, "value too long"); continue; }
        memcpy(val, L.val, L.vlen);
        val[L.vlen] = '\0';
        if (aer_config_set(c, (size_t)idx, val, msg, sizeof msg) < 0 && rep) rep(ctx, lineno, msg);
    }
}

static char *read_file(const char *path, size_t *len)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return NULL;
    char *buf = malloc(AER_CONFIG_MAX_FILE + 1);
    size_t n = 0;
    if (buf) {
        for (;;) {
            ssize_t r = read(fd, buf + n, AER_CONFIG_MAX_FILE - n);
            if (r < 0 && errno == EINTR) continue;
            if (r < 0) { free(buf); buf = NULL; break; }
            if (r == 0) break;
            n += (size_t)r;
            if (n == AER_CONFIG_MAX_FILE) { free(buf); buf = NULL; errno = EFBIG; break; }
        }
    }
    int e = errno;
    close(fd);
    errno = e;
    if (buf) { buf[n] = '\0'; *len = n; }
    return buf;
}

int aer_config_load(aer_config *c, const char *path, aer_cfg_report rep, void *ctx)
{
    size_t len;
    char *text = read_file(path, &len);
    if (!text) return errno == ENOENT ? 0 : -1;
    aer_config_parse(c, text, len, rep, ctx);
    free(text);
    return 0;
}

/* Growable output buffer. */
struct obuf { char *p; size_t len, cap; bool oom; };
static void put(struct obuf *o, const char *s, size_t n)
{
    if (o->oom) return;
    if (n > SIZE_MAX - o->len - 1) { o->oom = true; return; }
    if (o->len + n + 1 > o->cap) {
        size_t nc = o->cap ? o->cap : 1024;
        while (nc < o->len + n + 1) nc *= 2;
        char *np = realloc(o->p, nc);
        if (!np) { o->oom = true; return; }
        o->p = np;
        o->cap = nc;
    }
    memcpy(o->p + o->len, s, n);
    o->len += n;
}
static void puts_(struct obuf *o, const char *s) { put(o, s, strlen(s)); }

static void put_setting(struct obuf *o, const aer_config *c, size_t i)
{
    char v[1100];
    size_t n = aer_config_format(c, i, v, sizeof v);
    puts_(o, aer_settings[i].key);
    puts_(o, " = ");
    put(o, v, n);
    puts_(o, "\n");
}

/* Emit set-but-not-yet-written settings belonging to section sec. */
static void flush_section(struct obuf *o, const aer_config *c, const char *sec, bool *written)
{
    for (size_t i = 0; i < aer_settings_count; i++)
        if (c->set[i] && !written[i] && !strcmp(aer_settings[i].section, sec)) {
            put_setting(o, c, i);
            written[i] = true;
        }
}

static int mkdir_parent(const char *path)
{
    char dir[4096];
    size_t n = strlen(path);
    if (n >= sizeof dir) return -1;
    memcpy(dir, path, n + 1);
    for (char *p = dir + 1; *p; p++) {
        if (*p != '/') continue;
        *p = '\0';
        if (mkdir(dir, 0700) < 0 && errno != EEXIST) return -1;
        *p = '/';
    }
    return 0;
}

int aer_config_save(const aer_config *c, const char *path)
{
    size_t len = 0;
    char *old = read_file(path, &len);
    if (!old && errno != ENOENT) return -1;
    bool *written = calloc(aer_settings_count, sizeof *written);
    struct obuf o = { 0 };
    if (!written) { free(old); return -1; }

    if (!old) puts_(&o, "# aer configuration. Edited by aer Settings; comments are preserved.\n");
    struct line L = { 0 };
    size_t off = 0;
    while (old && off < len) {
        const char *nl = memchr(old + off, '\n', len - off);
        L.p = old + off;
        L.len = nl ? (size_t)(nl - L.p) : len - off;
        off += L.len + 1;
        char prev[64];
        memcpy(prev, L.section, sizeof prev);
        scan_line(&L);
        if (L.is_section) flush_section(&o, c, prev, written); /* append before leaving */
        int idx = L.key[0] ? aer_config_find(L.section, L.key) : -1;
        if (idx >= 0) {
            if (c->set[idx] && !written[idx]) { put_setting(&o, c, (size_t)idx); written[idx] = true; }
            continue; /* reset (unset) or duplicate lines are dropped */
        }
        put(&o, L.p, L.len);
        puts_(&o, "\n");
    }
    flush_section(&o, c, L.section, written);
    /* Sections that did not exist yet. */
    for (size_t i = 0; i < aer_settings_count; i++) {
        if (!c->set[i] || written[i]) continue;
        puts_(&o, "\n[");
        puts_(&o, aer_settings[i].section);
        puts_(&o, "]\n");
        flush_section(&o, c, aer_settings[i].section, written);
    }
    free(old);
    free(written);
    if (o.oom) { free(o.p); return -1; }

    /* A symlinked config (dotfile managers) is written through: save to its target, keeping the
     * link. The existing file's permissions are kept; a new file is private (0600). */
    char real[4096];
    struct stat st;
    mode_t mode = 0600;
    if (lstat(path, &st) == 0 && S_ISLNK(st.st_mode) && realpath(path, real)) path = real;
    if (stat(path, &st) == 0 && S_ISREG(st.st_mode)) mode = st.st_mode & 07777;
    char tmp[4200];
    int r = -1;
    if (snprintf(tmp, sizeof tmp, "%s.tmp", path) < (int)sizeof tmp && mkdir_parent(path) == 0) {
        unlink(tmp); /* a stale one from an interrupted save; never follow a link planted there */
        int fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
        if (fd >= 0 && fchmod(fd, mode) != 0) { close(fd); unlink(tmp); fd = -1; }
        if (fd >= 0) {
            size_t done = 0;
            while (done < o.len) {
                ssize_t w = write(fd, o.p + done, o.len - done);
                if (w < 0 && errno == EINTR) continue;
                if (w <= 0) break;
                done += (size_t)w;
            }
            bool ok = done == o.len && fsync(fd) == 0;
            if (close(fd) == 0 && ok && rename(tmp, path) == 0) r = 0;
            else unlink(tmp);
        }
    }
    free(o.p);
    return r;
}

static int config_path_in(char *out, size_t cap, const char *app)
{
    const char *x = getenv("XDG_CONFIG_HOME");
    int n;
    if (x && x[0] == '/') n = snprintf(out, cap, "%s/%s/%s.conf", x, app, app);
    else {
        const char *h = getenv("HOME");
        if (!h || h[0] != '/') return -1;
        n = snprintf(out, cap, "%s/.config/%s/%s.conf", h, app, app);
    }
    return n > 0 && (size_t)n < cap ? 0 : -1;
}

/* aer/aer.conf; if it does not exist but a pre-rename air/air.conf or nt/nt.conf does, that file
 * is used (and keeps being edited in place) so existing configurations continue to work. */
int aer_config_default_path(char *out, size_t cap)
{
    if (config_path_in(out, cap, "aer") < 0) return -1;
    if (access(out, F_OK) == 0) return 0;
    static const char *const legacy_names[] = {"air", "nt"};
    char legacy[4096];
    for (size_t i = 0; i < sizeof legacy_names / sizeof legacy_names[0]; i++) {
        if (config_path_in(legacy, sizeof legacy, legacy_names[i]) == 0 && access(legacy, F_OK) == 0 &&
            strlen(legacy) < cap) {
            memcpy(out, legacy, strlen(legacy) + 1);
            return 0;
        }
    }
    return 0;
}
