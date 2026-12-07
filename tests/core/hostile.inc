/* Independent negative/regression tests for the aer_core untrusted-input paths (M1.4 QA review).
 * Included by test_core.c (shares CHECK, g_fail, internal.h). Everything here is prefixed h_.
 *
 * Entries marked "REGRESSION Kn" assert behaviour for defects found and fixed in M1.4; they document a
 * real defect found in review (see the review report) and must not be weakened. */

static int h_prints;
#define HCHECK(c, ctx)                                                                      \
    do {                                                                                    \
        g_checks++;                                                                         \
        if (!(c)) {                                                                         \
            g_fail++;                                                                       \
            if (h_prints++ < 40) fprintf(stderr, "FAIL %s:%d: %s [%s]\n", __FILE__, __LINE__, #c, (ctx)); \
        }                                                                                   \
    } while (0)

static void h_feed(aer_term *t, const char *s) { aer_term_feed(t, (const uint8_t *)s, strlen(s)); }
static void h_feedn(aer_term *t, const void *s, size_t n) { aer_term_feed(t, (const uint8_t *)s, n); }

static aer_term *h_mk(uint16_t c, uint16_t r, size_t sb)
{
    aer_term *t = aer_term_new(c, r, sb);
    if (!t) abort();
    return t;
}

/* Strict UTF-8 validator (no overlongs, surrogates, > U+10FFFF). */
static bool h_utf8_ok(const char *s)
{
    const uint8_t *p = (const uint8_t *)s;
    while (*p) {
        if (*p < 0x80) { p++; continue; }
        int need;
        uint32_t cp, min;
        if (*p >= 0xc2 && *p <= 0xdf) { need = 1; cp = *p & 0x1f; min = 0x80; }
        else if (*p >= 0xe0 && *p <= 0xef) { need = 2; cp = *p & 0x0f; min = 0x800; }
        else if (*p >= 0xf0 && *p <= 0xf4) { need = 3; cp = *p & 0x07; min = 0x10000; }
        else return false;
        p++;
        while (need--) {
            if ((*p & 0xc0) != 0x80) return false;
            cp = (cp << 6) | (*p & 0x3f);
            p++;
        }
        if (cp < min || cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff)) return false;
    }
    return true;
}

/* Decode a valid-UTF-8 string and report whether it holds any code point for which pred is true. */
static bool h_title_has(const char *s, bool (*pred)(uint32_t))
{
    const uint8_t *p = (const uint8_t *)s;
    while (*p) {
        uint32_t c = *p;
        int need = 0;
        if (c >= 0xf0) { c &= 7; need = 3; }
        else if (c >= 0xe0) { c &= 15; need = 2; }
        else if (c >= 0xc0) { c &= 31; need = 1; }
        p++;
        while (need-- > 0 && *p) c = (c << 6) | (*p++ & 0x3f);
        if (pred(c)) return true;
    }
    return false;
}
static bool h_is_control(uint32_t c) { return c < 0x20 || (c >= 0x7f && c <= 0x9f); }
static bool h_is_bidi(uint32_t c)
{
    return c == 0x061c || c == 0x200e || c == 0x200f || (c >= 0x202a && c <= 0x202e) ||
           (c >= 0x2066 && c <= 0x2069);
}

/* Structural invariants that must hold after ANY input. */
static void h_inv(aer_term *t, const char *ctx)
{
    uint16_t cols = aer_term_cols(t), rows = aer_term_rows(t);
    aer_cursor c = aer_term_get_cursor(t);
    HCHECK(c.x < cols && c.y < rows, ctx);
    HCHECK(!t->pending_wrap || t->cx == cols - 1, ctx);
    HCHECK(t->top <= t->bot && t->bot < rows, ctx);
    HCHECK(t->resp_len <= AER_RESP_MAX && t->resp_head < AER_RESP_MAX, ctx);
    HCHECK(strlen(t->title) <= AER_TITLE_MAX && h_utf8_ok(t->title), ctx);
    HCHECK(!h_title_has(t->title, h_is_control), ctx);
    for (int s = 0; s < 2; s++) {
        for (uint16_t y = 0; y < rows; y++) {
            const aer_cell *r = t->grid[s].rows[y];
            for (uint16_t x = 0; x < cols; x++) {
                const aer_cell *k = &r[x];
                if (aer_cell_flags(k) & AER_CELL_WIDE) {
                    HCHECK(x + 1 < cols && (aer_cell_flags(&r[x + 1]) & AER_CELL_WIDE_SPACER), ctx);
                }
                if (aer_cell_flags(k) & AER_CELL_WIDE_SPACER) {
                    HCHECK(x > 0 && (aer_cell_flags(&r[x - 1]) & AER_CELL_WIDE) && aer_cell_cp(k) == 0, ctx);
                }
                HCHECK(aer_cell_cp(k) < 0x110000 && !(aer_cell_cp(k) >= 0xd800 && aer_cell_cp(k) <= 0xdfff), ctx);
                HCHECK(aer_cell_mark_id(k) <= t->marks.n, ctx);
            }
        }
    }
    size_t hl = aer_term_history_lines(t);
    for (size_t i = 0; i < hl; i += 1 + hl / 8) {
        uint16_t len;
        const aer_cell *r = aer_term_history_row(t, i, &len);
        HCHECK(r || len == 0, ctx);
    }
    HCHECK(aer_term_history_row(t, hl, NULL) == NULL, ctx);
}

/* ---- state digest for differential (split-equivalence) checks ---- */
static uint64_t h_fnv(uint64_t h, const void *p, size_t n)
{
    const uint8_t *b = p;
    for (size_t i = 0; i < n; i++) { h ^= b[i]; h *= 1099511628211ull; }
    return h;
}
static uint64_t h_digest(aer_term *t)
{
    uint64_t h = 1469598103934665603ull;
    uint16_t cols = aer_term_cols(t), rows = aer_term_rows(t);
    for (int s = 0; s < 2; s++)
        for (uint16_t y = 0; y < rows; y++) h = h_fnv(h, t->grid[s].rows[y], (size_t)cols * sizeof(aer_cell));
    aer_cursor c = aer_term_get_cursor(t);
    h = h_fnv(h, &c, sizeof c);
    h = h_fnv(h, &t->pending_wrap, sizeof t->pending_wrap);
    h = h_fnv(h, &t->top, sizeof t->top);
    h = h_fnv(h, &t->bot, sizeof t->bot);
    h = h_fnv(h, &t->modes, sizeof t->modes);
    h = h_fnv(h, &t->pen_fg, 4);
    h = h_fnv(h, &t->pen_bg, 4);
    h = h_fnv(h, &t->pen_attrs, 2);
    h = h_fnv(h, t->title, strlen(t->title));
    h = h_fnv(h, &t->title_changed, 1);
    h = h_fnv(h, &t->bell, sizeof t->bell);
    h = h_fnv(h, &t->unsup.count, sizeof t->unsup.count);
    uint8_t rb[AER_RESP_MAX];
    size_t rn = aer_term_take_response(t, rb, sizeof rb);
    h = h_fnv(h, rb, rn);
    size_t hl = aer_term_history_lines(t);
    h = h_fnv(h, &hl, sizeof hl);
    for (size_t i = 0; i < hl; i++) {
        uint16_t len;
        const aer_cell *r = aer_term_history_row(t, i, &len);
        h = h_fnv(h, &len, sizeof len);
        if (len) h = h_fnv(h, r, (size_t)len * sizeof *r);
    }
    return h;
}

/* xorshift64*: deterministic. */
static uint64_t h_rng_state;
static uint32_t h_rnd(void)
{
    h_rng_state ^= h_rng_state >> 12;
    h_rng_state ^= h_rng_state << 25;
    h_rng_state ^= h_rng_state >> 27;
    return (uint32_t)((h_rng_state * 2685821657736338717ull) >> 32);
}

static const char *const h_tokens[] = {
    "\x1b[", "\x1b]0;", "\x1b]2;", "\x1b", "\x07", "\x18", "\x1a", "\x1b\\", "\x1bP", "\x1b_", "\x1bX", "\x1b^",
    "\xe6\x97\xa5", "e\xcc\x81", "a", "bc", "\n", "\r", "\t", "\b", "\x0e", "\x0f", "\x7f",
    "\x1b[?1049h", "\x1b[?1049l", "\x1b[?47h", "\x1b[?47l", "\x1b[?1047h", "\x1b[4h", "\x1b[4l", "\x1b[?7l",
    "\x1b[?7h", "\x1b[?6h", "\x1b[?6l", "\x1b[20h", "\x1b[?25l", "\x1b[?2004h",
    "0", "1", "5", "9", "65535", "99999999999", ";", ":", "?", ">", "<", "=", " ", "$", "!", "\"",
    "\xff", "\xc3", "\xe6\x97", "\xf0\x9f", "\xc0\xaf", "\xed\xa0\x80", "\xf4\x90\x80\x80", "\x9b", "\x9d", "\x9c",
    "H", "m", "r", "J", "K", "L", "M", "@", "P", "S", "T", "X", "c", "n", "p", "q", "h", "l", "A", "B", "C", "D",
    "E", "F", "G", "d", "I", "Z", "g", "s", "u", "f", "\x1b" "7", "\x1b" "8", "\x1b" "M", "\x1b" "D", "\x1b" "E",
    "\x1b" "c", "\x1b" "H", "\x1b(0", "\x1b)0", "\x1b(B", "\x1b#8",
};
#define H_NTOK (sizeof h_tokens / sizeof h_tokens[0])
static size_t h_gen(uint8_t *out, size_t cap, size_t ntok)
{
    size_t n = 0;
    for (size_t i = 0; i < ntok; i++) {
        const char *tk = h_tokens[h_rnd() % H_NTOK];
        size_t l = strlen(tk);
        if (n + l > cap) break;
        memcpy(out + n, tk, l);
        n += l;
    }
    return n;
}

/* ---- tests ---- */

/* Exhaustive CSI sweep: every final byte x private marker x intermediate x hostile parameter list,
 * on 3 geometries including 1x1, over a grid pre-populated with wide characters. Nothing may
 * break the structural invariants or crash (ASan/UBSan). */
static void h_test_csi_sweep(void)
{
    static const char *const markers[] = {"", "<", "=", ">", "?"};
    static const char *const inters[] = {"", " ", "$", "!"};
    static const char *const params[] = {
        "", "0", "1", "2", "65535", "65536", "99999999999999999999", ";", ";;;", "1:2:3", "::", "4:3",
        "38:2::1:2:3", "38;2;1;2;3",
        "1;2;3;4;5;6;7;8;9;10;11;12;13;14;15;16;17;18;19;20;21;22;23;24;25;26;27;28;29;30;31;32",
        "1;2;3;4;5;6;7;8;9;10;11;12;13;14;15;16;17;18;19;20;21;22;23;24;25;26;27;28;29;30;31;32;33",
        "99999;99999", "3;1", "2;99", "1049", "0;0;0;0",
    };
    static const uint16_t geo[][2] = {{7, 5}, {1, 1}, {2, 3}};
    const char *setup = "\xe6\x97\xa5\xe6\x97\xa5\xe6\x97\xa5\xe6\x97\xa5" "a\x1b[2;3Hb\xe6\x97\xa5\r\n\x1b[31;44mxyz\x1b[0m"
                        "\x1b[4;2H\xe6\x97\xa5" "e\xcc\x81";
    char seq[256];
    for (size_t g = 0; g < 3; g++)
        for (int f = 0x40; f <= 0x7e; f++)
            for (size_t m = 0; m < 5; m++)
                for (size_t in = 0; in < 4; in++)
                    for (size_t pi = 0; pi < sizeof params / sizeof *params; pi++) {
                        aer_term *t = h_mk(geo[g][0], geo[g][1], 4096);
                        h_feed(t, setup);
                        snprintf(seq, sizeof seq, "\x1b[%s%s%s%c", markers[m], params[pi], inters[in], f);
                        h_feed(t, seq);
                        h_feed(t, "Z\xe6\x97\xa5Z"); /* parser must be back in ground state and usable */
                        char ctx[300];
                        snprintf(ctx, sizeof ctx, "geo %zu seq %s final %c", g, seq + 2, f);
                        h_inv(t, ctx);
                        aer_term_free(t);
                    }
}

static void h_test_param_bounds(void)
{
    aer_term *t = h_mk(20, 10, 1 << 16);
    /* values saturate; cursor clamps to the grid */
    h_feed(t, "\x1b[99999999999999999999;99999999999999999999H");
    CHECK(aer_term_get_cursor(t).x == 19 && aer_term_get_cursor(t).y == 9);
    h_feed(t, "\x1b[65535A");
    CHECK(aer_term_get_cursor(t).y == 0);
    h_feed(t, "\x1b[65535B");
    CHECK(aer_term_get_cursor(t).y == 9);
    h_feed(t, "\x1b[65535D");
    CHECK(aer_term_get_cursor(t).x == 0);
    h_feed(t, "\x1b[65535C");
    CHECK(aer_term_get_cursor(t).x == 19);
    h_feed(t, "\x1b[3;4H\x1b[99999E");
    CHECK(aer_term_get_cursor(t).x == 0 && aer_term_get_cursor(t).y == 9);
    h_feed(t, "\x1b[99999F");
    CHECK(aer_term_get_cursor(t).x == 0 && aer_term_get_cursor(t).y == 0);
    h_feed(t, "\x1b[99999G");
    CHECK(aer_term_get_cursor(t).x == 19);
    h_feed(t, "\x1b[99999d");
    CHECK(aer_term_get_cursor(t).y == 9);
    h_feed(t, "\x1b[65535I");
    CHECK(aer_term_get_cursor(t).x == 19);
    h_feed(t, "\x1b[65535Z");
    CHECK(aer_term_get_cursor(t).x == 0);
    h_feed(t, "\x1b[65535@\x1b[65535P\x1b[65535X\x1b[65535L\x1b[65535M\x1b[65535S\x1b[65535T");
    h_inv(t, "huge counts");

    /* exactly 32 parameters execute; 33 make the whole sequence ignored (and are noted) */
    aer_term *u = h_mk(20, 10, 0);
    h_feed(u, "\x1b[5;5H\x1b[2;2;2;2;2;2;2;2;2;2;2;2;2;2;2;2;2;2;2;2;2;2;2;2;2;2;2;2;2;2;2;3H");
    CHECK(aer_term_unsupported(u)->count == 0);
    CHECK(aer_term_get_cursor(u).x == 1 && aer_term_get_cursor(u).y == 1); /* 32 params: executed */
    uint64_t before = aer_term_unsupported(u)->count;
    h_feed(u, "\x1b[5;5H\x1b[1;2;3;4;5;6;7;8;9;10;11;12;13;14;15;16;17;18;19;20;21;22;23;24;25;26;27;28;29;30;31;32;33H");
    CHECK(aer_term_unsupported(u)->count == before + 1);
    CHECK(aer_term_get_cursor(u).x == 4 && aer_term_get_cursor(u).y == 4); /* H not executed */
    h_feed(u, "ok");
    CHECK(cp(u, 4, 4) == 'o' && cp(u, 5, 4) == 'k');
    /* 100k parameters: bounded memory, parser recovers, the final byte is not executed */
    for (int i = 0; i < 100000; i++) h_feed(u, i == 0 ? "\x1b[1;" : "1;");
    h_feed(u, "Hz");
    CHECK(cp(u, 6, 4) == 'z');
    /* intermediate overflow: ignored, no state change */
    h_feed(u, "\x1b[1;1H\x1b[ !\"#H" "Q");
    CHECK(cp(u, 0, 0) == 'Q');
    h_inv(u, "param overflow");
    aer_term_free(u);
    aer_term_free(t);
}

static void h_test_interruptions(void)
{
    aer_term *t = h_mk(30, 4, 0);
    bool ch;
    /* CAN / SUB abort a CSI: the final byte is then plain text, not a command */
    h_feed(t, "\x1b[3\x18" "1mA");
    CHECK(cp(t, 0, 0) == '1' && cp(t, 1, 0) == 'm' && cp(t, 2, 0) == 'A' && aer_cell_fg(at(t, 2, 0)) == 0);
    h_feed(t, "\x1b[3\x1a" "1mB");
    CHECK(cp(t, 3, 0) == '1' && cp(t, 5, 0) == 'B' && aer_cell_fg(at(t, 5, 0)) == 0);
    /* ESC aborts the CSI and starts a new one */
    h_feed(t, "\x1b[1;2\x1b[3;5Hx");
    CHECK(cp(t, 4, 2) == 'x');
    /* CAN/SUB aborting an OSC: title must not change */
    h_feed(t, "\x1b]0;first\x07");
    CHECK(strcmp(aer_term_title(t, &ch), "first") == 0 && ch);
    h_feed(t, "\x1b]0;evil\x18zz");
    CHECK(strcmp(aer_term_title(t, &ch), "first") == 0 && !ch);
    h_feed(t, "\x1b]0;evil\x1a zz");
    CHECK(strcmp(aer_term_title(t, &ch), "first") == 0 && !ch);
    /* DCS/APC/PM/SOS: consumed and discarded, BEL/C0 do not terminate, CAN and ST do */
    h_feed(t, "\x1b[1;1H\x1b[2J");
    h_feed(t, "\x1bPq#0;2;0;0;0\x07\x0a\x0d" "abc\x1b\\" "D");
    CHECK(cp(t, 0, 0) == 'D' && cp(t, 1, 0) == 0);
    h_feed(t, "\x1b_apc payload\x07\x1b\\" "E\x1b^pm\x18" "F\x1bXsos\x1b\\" "G");
    CHECK(cp(t, 1, 0) == 'E' && cp(t, 2, 0) == 'F' && cp(t, 3, 0) == 'G');
    /* huge DCS: bounded (no storage), recovers */
    h_feed(t, "\x1bP");
    for (int i = 0; i < 100000; i++) h_feed(t, "0123456789");
    h_feed(t, "\x1b\\" "H");
    CHECK(cp(t, 4, 0) == 'H');
    /* DCS carrying an ESC-introduced CSI aborts the string and the CSI executes (xterm-like) */
    h_feed(t, "\x1b[1;1H\x1b[2J\x1bPzzz\x1b[3;3H" "I");
    CHECK(cp(t, 2, 2) == 'I');
    /* 8-bit C1 introducers are not honoured: ground UTF-8 only */
    h_feed(t, "\x1b[1;1H\x1b[2J\x9b" "31mX");
    CHECK(cp(t, 0, 0) == 0xfffd && cp(t, 1, 0) == '3' && cp(t, 2, 0) == '1' && cp(t, 3, 0) == 'm');
    CHECK(aer_cell_fg(at(t, 4, 0)) == 0);
    h_feed(t, "\x1b[2J\x1b[1;1H\xc2\x9b" "31mX"); /* U+009B in UTF-8 */
    CHECK(cp(t, 0, 0) == '3' && cp(t, 1, 0) == '1' && cp(t, 2, 0) == 'm' && aer_cell_fg(at(t, 3, 0)) == 0);
    h_feed(t, "\x1b[2J\x1b[1;1H\x9d" "0;pwn\x9c");
    CHECK(strcmp(aer_term_title(t, &ch), "first") == 0);
    /* ESC inside an OSC ends it; the following sequence runs normally */
    h_feed(t, "\x1b]0;ab\x1b[4;5Hq");
    CHECK(cp(t, 4, 3) == 'q');
    h_inv(t, "interruptions");
    aer_term_free(t);
}

static void h_test_osc_bounds_and_title(void)
{
    aer_term *t = h_mk(20, 3, 0);
    bool ch;
    static uint8_t big[8200];
    /* exactly AER_OSC_MAX bytes of OSC body is accepted (and truncated to the title limit) */
    memcpy(big, "\x1b]0;", 4);
    memset(big + 4, 'a', AER_OSC_MAX - 2);
    big[4 + AER_OSC_MAX - 2] = 7;
    h_feedn(t, big, 5 + AER_OSC_MAX - 2);
    CHECK(strlen(aer_term_title(t, &ch)) == AER_TITLE_MAX && ch);
    /* one byte more: ignored, noted as unsupported, title unchanged */
    uint64_t u0 = aer_term_unsupported(t)->count;
    memset(big + 4, 'b', AER_OSC_MAX - 1);
    big[4 + AER_OSC_MAX - 1] = 7;
    h_feedn(t, big, 5 + AER_OSC_MAX - 1);
    CHECK(aer_term_title(t, &ch)[0] == 'a' && !ch);
    CHECK(aer_term_unsupported(t)->count == u0 + 1);
    /* huge OSC (1 MiB), then a normal OSC works again (overflow flag reset) */
    h_feed(t, "\x1b]0;");
    for (int i = 0; i < 1024 * 16; i++) h_feedn(t, big, 64);
    h_feed(t, "\x07\x1b]2;after\x07");
    CHECK(strcmp(aer_term_title(t, &ch), "after") == 0 && ch);
    /* multi-byte content truncated on a code point boundary */
    h_feed(t, "\x1b]0;");
    for (int i = 0; i < 1300; i++) h_feed(t, "\xe2\x82\xac"); /* euro, 3 bytes; 3900 < AER_OSC_MAX */
    h_feed(t, "\x07");
    const char *ti = aer_term_title(t, &ch);
    CHECK(strlen(ti) <= AER_TITLE_MAX && strlen(ti) % 3 == 0 && h_utf8_ok(ti));
    /* control bytes, C1, bidi overrides, BOM, invalid UTF-8 */
    h_feed(t, "\x1b]0;a\xc2\x85" "b\xe2\x80\xae" "c\xe2\x81\xa6" "d\xef\xbb\xbf" "e\x7f" "f\xc0\xaf" "g\xed\xa0\x80"
              "h\xf4\x90\x80\x80" "i\xff" "j\x07");
    ti = aer_term_title(t, &ch);
    CHECK(h_utf8_ok(ti) && !h_title_has(ti, h_is_control));
    CHECK(strchr(ti, 'a') && strchr(ti, 'j'));
    CHECK(strstr(ti, "\xe2\x80\xae") == NULL && strstr(ti, "\xe2\x81\xa6") == NULL);
    h_feed(t, "\x1b]0;x\x01\x02\x03y\x1b\\");
    CHECK(strcmp(aer_term_title(t, &ch), "xy") == 0);
    /* title query is never answered; icon-name OSC is ignored */
    h_feed(t, "\x1b[21t\x1b[20t\x1b[22;0t\x1b[23;0t");
    uint8_t r[64];
    CHECK(aer_term_take_response(t, r, sizeof r) == 0);
    h_feed(t, "\x1b]1;icon\x07");
    CHECK(strcmp(aer_term_title(t, &ch), "xy") == 0);
    h_feed(t, "\x1b]0;\x07"); /* empty title clears */
    CHECK(aer_term_title(t, &ch)[0] == 0 && ch);
    h_feed(t, "\x1b]0;same\x07");
    aer_term_title(t, &ch);
    h_feed(t, "\x1b]0;same\x07");
    aer_term_title(t, &ch);
    CHECK(!ch);
    /* malformed Ps: noted as unsupported, title untouched */
    uint64_t u1 = aer_term_unsupported(t)->count;
    h_feed(t, "\x1b];x\x07\x1b]abc\x07\x1b]0\x07\x1b]99999999999;x\x07\x1b]\x07");
    CHECK(aer_term_unsupported(t)->count == u1 + 5);
    CHECK(strcmp(aer_term_title(t, &ch), "same") == 0);
    /* OSC 52 (clipboard), 7/8/9/777/133, font query: never answered, never applied */
    h_feed(t, "\x1b]52;c;?\x07\x1b]52;c;ZXZpbA==\x07"
              "\x1b]7;file:///etc\x07\x1b]8;;http://x\x07\x1b]9;n\x07\x1b]777;notify;a;b\x07\x1b]133;A\x07\x1b]50;?\x07");
    CHECK(aer_term_take_response(t, r, sizeof r) == 0);
    CHECK(strcmp(aer_term_title(t, &ch), "same") == 0);
    h_inv(t, "osc");
    aer_term_free(t);
}

/* REGRESSION K1 (fixed in M1.4; was low): U+061C ARABIC LETTER MARK is a bidirectional control but is not in
 * title_forbidden() (src/core/dispatch.c). All other bidi controls are stripped. */
static void h_test_title_bidi_k2(void)
{
    aer_term *t = h_mk(20, 3, 0);
    bool ch;
    h_feed(t, "\x1b]0;a\xd8\x9c" "b\x07");
    CHECK(!h_title_has(aer_term_title(t, &ch), h_is_bidi)); /* regression K1 (fixed M1.4) */
    aer_term_free(t);
}

static void h_test_scroll_region_edges(void)
{
    aer_term *t = h_mk(6, 6, 1 << 16);
    for (int y = 0; y < 6; y++) {
        char b[16];
        snprintf(b, sizeof b, "\x1b[%d;1H%c%c", (y + 1) % 10, 'a' + (y % 26), 'a' + (y % 26));
        h_feed(t, b);
    }
    /* invalid regions are ignored: region stays full-screen */
    h_feed(t, "\x1b[3;3r\x1b[4;2r\x1b[99;100r\x1b[6;6r\x1b[2;1r");
    CHECK(t->top == 0 && t->bot == 5);
    h_feed(t, "\x1b[2;99r"); /* bottom beyond screen clamps */
    CHECK(t->top == 1 && t->bot == 5);
    h_feed(t, "\x1b[0;0r"); /* defaults: full screen */
    CHECK(t->top == 0 && t->bot == 5);
    h_feed(t, "\x1b[2;4r"); /* rows 2..4 (0-based 1..3); cursor homes */
    CHECK(t->top == 1 && t->bot == 3 && aer_term_get_cursor(t).x == 0 && aer_term_get_cursor(t).y == 0);
    /* IL/DL with cursor outside the region do nothing; rows outside never change */
    h_feed(t, "\x1b[1;1H\x1b[5L\x1b[5M\x1b[6;1H\x1b[5L\x1b[5M");
    CHECK(ROW_IS(t, 1, "bb    ") && ROW_IS(t, 2, "cc    ") && ROW_IS(t, 3, "dd    "));
    h_feed(t, "\x1b[65535S");
    CHECK(ROW_IS(t, 0, "aa    ") && ROW_IS(t, 1, "      ") && ROW_IS(t, 3, "      ") && ROW_IS(t, 4, "ee    ") &&
          ROW_IS(t, 5, "ff    "));
    h_feed(t, "\x1b[2;1Hx\x1b[3;1Hy\x1b[4;1Hz\x1b[65535T");
    CHECK(ROW_IS(t, 1, "      ") && ROW_IS(t, 3, "      ") && ROW_IS(t, 0, "aa    ") && ROW_IS(t, 5, "ff    "));
    /* LF at the region bottom scrolls the region only; LF below the region just moves down */
    h_feed(t, "\x1b[2;1Hq\x1b[4;1H\n");
    CHECK(ROW_IS(t, 1, "      ") && ROW_IS(t, 0, "aa    ") && ROW_IS(t, 4, "ee    "));
    h_feed(t, "\x1b[5;1H\n\n\n\n");
    CHECK(aer_term_get_cursor(t).y == 5 && ROW_IS(t, 5, "ff    "));
    /* RI at the top margin scrolls down inside the region; above the margin it moves up */
    h_feed(t, "\x1b[2;1H\x1bM");
    CHECK(aer_term_get_cursor(t).y == 1);
    h_feed(t, "\x1b[1;1H\x1bM\x1bM");
    CHECK(aer_term_get_cursor(t).y == 0);
    /* origin mode: CUP is relative to the region and clamped to it; DSR relative */
    h_feed(t, "\x1b[?6h\x1b[99;99H");
    CHECK(aer_term_get_cursor(t).y == 3);
    h_feed(t, "\x1b[1;1H");
    CHECK(aer_term_get_cursor(t).y == 1);
    h_feed(t, "\x1b[6n");
    char r[32];
    resp(t, r, sizeof r);
    CHECK(strcmp(r, "\x1b[1;1R") == 0);
    h_feed(t, "\x1b[99A");
    CHECK(aer_term_get_cursor(t).y == 1); /* CUU stops at the top margin */
    h_feed(t, "\x1b[99B");
    CHECK(aer_term_get_cursor(t).y == 3);
    h_feed(t, "\x1b[?6l");
    h_inv(t, "scroll region");
    /* region starting at row 0 but not full height: scrolling out of it must not break history */
    h_feed(t, "\x1b[1;3r\x1b[1;1H" "1\n2\n3\n4\n5\n\x1b[65535S");
    h_inv(t, "partial region history");
    aer_term_free(t);

    /* 1-row terminal: every region request is invalid; scrolling works */
    aer_term *o = h_mk(5, 1, 4096);
    h_feed(o, "\x1b[1;1r\x1b[1;2r\x1b[0;1r");
    CHECK(o->top == 0 && o->bot == 0);
    h_feed(o, "abc\n\x1b" "Mxyz\x1b[3L\x1b[3M\x1b[9S\x1b[9T");
    h_inv(o, "1 row");
    aer_term_free(o);
}

static void h_test_wide_edges(void)
{
    /* 1-column terminal: a wide character never fits and is dropped; narrow ones still print */
    aer_term *t = h_mk(1, 3, 4096);
    h_feed(t, "\xe6\x97\xa5" "a\xe6\x97\xa5" "b\xe2\x82\xac");
    h_inv(t, "1col");
    CHECK(cp(t, 0, 0) == 'a' || cp(t, 0, 1) == 'b' || cp(t, 0, 2) != 0);
    h_feed(t, "\x1b[?7l\xe6\x97\xa5" "x\xe6\x97\xa5\x1b[4h\xe6\x97\xa5" "y\x1b[2@\x1b[2P\x1b[X");
    h_inv(t, "1col nowrap/insert");
    h_feed(t, "e\xcc\x81\xcc\x82\xcc\x83\xcc\x84z");
    h_inv(t, "1col marks");
    aer_term_free(t);

    /* 2 columns: wide at last column wraps (autowrap) or is dropped (no autowrap) */
    aer_term *u = h_mk(2, 3, 4096);
    h_feed(u, "a\xe6\x97\xa5");
    CHECK(cp(u, 0, 0) == 'a' && cp(u, 1, 0) == 0 && cp(u, 0, 1) == 0x65e5 && (aer_cell_flags(at(u, 1, 1)) & AER_CELL_WIDE_SPACER));
    h_inv(u, "2col wrap");
    aer_term_free(u);
    u = h_mk(2, 3, 4096);
    h_feed(u, "\x1b[?7la\xe6\x97\xa5" "b");
    CHECK(cp(u, 0, 0) == 'a' && cp(u, 1, 0) == 'b');
    h_inv(u, "2col nowrap");
    aer_term_free(u);

    /* overwriting either half of a wide cell blanks its partner */
    u = h_mk(6, 2, 4096);
    h_feed(u, "\xe6\x97\xa5\xe6\x97\xa5\x1b[1;2Hx");
    CHECK(cp(u, 0, 0) == 0 && cp(u, 1, 0) == 'x' && cp(u, 2, 0) == 0x65e5);
    h_inv(u, "overwrite spacer");
    h_feed(u, "\x1b[1;3Hy");
    h_inv(u, "overwrite lead");
    CHECK(cp(u, 2, 0) == 'y' && (aer_cell_flags(at(u, 3, 0)) & AER_CELL_WIDE_SPACER) == 0);
    aer_term_free(u);
    /* ICH/DCH/ECH/EL/ED slicing through a wide pair at every column */
    static const char *const ops[] = {"\x1b[@", "\x1b[3@", "\x1b[P", "\x1b[3P", "\x1b[X", "\x1b[2X", "\x1b[K",
                                      "\x1b[1K", "\x1b[1J", "\x1b[0J", "\x1b[9@", "\x1b[9P"};
    for (int col = 1; col <= 6; col++)
        for (size_t o = 0; o < sizeof ops / sizeof *ops; o++) {
            aer_term *v = h_mk(6, 2, 0);
            char b[64];
            h_feed(v, "\xe6\x97\xa5\xe6\x97\xa5\xe6\x97\xa5");
            snprintf(b, sizeof b, "\x1b[1;%dH%s", col, ops[o]);
            h_feed(v, b);
            char ctx[80];
            snprintf(ctx, sizeof ctx, "col %d op %zu", col, o);
            h_inv(v, ctx);
            aer_term_free(v);
        }
    /* insert mode filling a row with wide chars */
    u = h_mk(5, 2, 0);
    h_feed(u, "\x1b[4h\xe6\x97\xa5\xe6\x97\xa5\xe6\x97\xa5" "a\x1b[1;1H\xe6\x97\xa5\xe6\x97\xa5\xe6\x97\xa5");
    h_inv(u, "insert wide");
    aer_term_free(u);
}

static void h_test_alt_screen_resize(void)
{
    aer_term *t = h_mk(10, 6, 1 << 16);
    h_feed(t, "primary\r\n\xe6\x97\xa5\xe6\x97\xa5 line2\x1b[5;5H");
    h_feed(t, "\x1b[?1049h\x1b[2J\x1b[3;3HALT\xe6\x97\xa5");
    static const uint16_t sizes[][2] = {{3, 2}, {1, 1}, {40, 20}, {10, 6}, {2, 9}, {9, 2}, {4096, 1}, {1, 4096}, {7, 7}};
    for (size_t i = 0; i < sizeof sizes / sizeof *sizes; i++) {
        CHECK(aer_term_resize(t, sizes[i][0], sizes[i][1]) == 0);
        char ctx[64];
        snprintf(ctx, sizeof ctx, "alt resize %zu", i);
        h_inv(t, ctx);
        h_feed(t, "\xe6\x97\xa5\n\x1b[4L\x1b[2M\x1b[9;9Hq\n");
        h_inv(t, ctx);
    }
    CHECK(aer_term_modes(t) & AER_MODE_ALT_SCREEN);
    h_feed(t, "\x1b[?1049l");
    h_inv(t, "leave alt after resize");
    CHECK(!(aer_term_modes(t) & AER_MODE_ALT_SCREEN));
    /* 47 / 1047 without a saved cursor, and 1049 off while on primary */
    h_feed(t, "\x1b[?47h\x1b[?47h\x1b[?47l\x1b[?1047h\x1b[?1047l\x1b[?1049l\x1b[?1049l\x1b[?1049h\x1b[?1049h");
    aer_term_resize(t, 3, 3);
    h_inv(t, "mode churn");
    /* invalid resizes leave the terminal bit-identical and return -1 */
    uint64_t d0 = h_digest(t);
    CHECK(aer_term_resize(t, 0, 5) == -1 && aer_term_resize(t, 5, 0) == -1 && aer_term_resize(t, 0, 0) == -1);
    CHECK(aer_term_resize(t, AER_TERM_MAX_DIM + 1, 5) == -1 && aer_term_resize(t, 5, AER_TERM_MAX_DIM + 1) == -1);
    CHECK(aer_term_resize(t, 65535, 65535) == -1);
    CHECK(h_digest(t) == d0);
    CHECK(aer_term_new(0, 1, 0) == NULL && aer_term_new(1, 0, 0) == NULL && aer_term_new(4097, 1, 0) == NULL &&
          aer_term_new(1, 4097, 0) == NULL);
    aer_term_free(NULL); /* must be a no-op */
    aer_term_feed(NULL, (const uint8_t *)"x", 1);
    aer_term_free(t);

    /* resize while a wrap is pending, shrinking columns under wide cells */
    t = h_mk(8, 3, 1 << 16);
    h_feed(t, "12345678");
    CHECK(t->pending_wrap);
    aer_term_resize(t, 4, 3);
    h_inv(t, "pending wrap resize");
    h_feed(t, "\x1b[1;1H\xe6\x97\xa5\xe6\x97\xa5\xe6\x97\xa5\xe6\x97\xa5");
    aer_term_resize(t, 5, 3);
    aer_term_resize(t, 3, 3);
    h_inv(t, "shrink under wide");
    aer_term_free(t);
}

static void h_test_scrollback_budgets(void)
{
    static const size_t budgets[] = {0, 1, 15, 16, 17, 31, 32, 255, 256, 257, 4096, 65536};
    for (size_t b = 0; b < sizeof budgets / sizeof *budgets; b++) {
        aer_term *t = h_mk(20, 4, budgets[b]);
        for (int i = 0; i < 400; i++) {
            char l[64];
            snprintf(l, sizeof l, "line %d \xe6\x97\xa5 xxxxxxxxxxxxx\r\n", i);
            if (i % 50 == 0) h_feed(t, "\x1b[31m");
            h_feed(t, l);
            if (i % 70 == 0) aer_term_resize(t, (uint16_t)(1 + i % 25), (uint16_t)(1 + i % 6));
        }
        char ctx[40];
        snprintf(ctx, sizeof ctx, "budget %zu", budgets[b]);
        h_inv(t, ctx);
        /* history memory is bounded by the byte budget (exact accounting in sb.used) */
        CHECK(t->sb.used <= budgets[b]);
        h_feed(t, "\x1b[3J");
        CHECK(aer_term_history_lines(t) == 0);
        aer_term_free(t);
    }
}

/* ---- responses ---- */

/* Accepts only complete replies from the permission surface: DSR 5, CPR, DA1, DA2, DECRQM, and
 * the constant "not recognised" DECRQSS/XTGETTCAP replies. */
static bool h_reply_ok(const uint8_t *b, size_t n)
{
    size_t i = 0;
    while (i < n) {
        if (n - i >= 7 && (memcmp(b + i, "\x1bP0$r\x1b\\", 7) == 0 || memcmp(b + i, "\x1bP0+r\x1b\\", 7) == 0)) {
            i += 7;
            continue;
        }
        if (n - i < 4 || b[i] != 0x1b || b[i + 1] != '[') return false;
        i += 2;
        if (b[i] == '0' && b[i + 1] == 'n') { i += 2; continue; }
        bool q = b[i] == '?', gt = b[i] == '>';
        if (q || gt) i++;
        size_t d0 = i;
        while (i < n && b[i] >= '0' && b[i] <= '9') i++;
        if (i == d0 || i - d0 > 5 || i >= n) return false;
        if (gt) { /* ESC [ > 0;0;0 c */
            if (n - d0 < 6 || memcmp(b + d0, "0;0;0c", 6) != 0) return false;
            i = d0 + 6;
            continue;
        }
        if (b[i] != ';') return false;
        size_t e0 = i;
        i++;
        size_t d1 = i;
        while (i < n && b[i] >= '0' && b[i] <= '9') i++;
        if (i == d1 || i - d1 > 5 || i >= n) return false;
        if (b[i] == 'R' && !q) { i++; continue; }
        if (q && b[i] == 'c') { /* ESC [ ? 62;22 c */
            if (!(e0 - d0 == 2 && memcmp(b + d0, "62", 2) == 0 && i - d1 == 2 && memcmp(b + d1, "22", 2) == 0))
                return false;
            i++;
            continue;
        }
        if (b[i] == '$' && i + 1 < n && b[i + 1] == 'y') {
            if (i - d1 != 1 || b[d1] > '4' || b[d1] == '3') return false; /* Pm 0..2, or 4 (permanently reset) */
            i += 2;
            continue;
        }
        return false;
    }
    return true;
}

static void h_test_responses(void)
{
    aer_term *t = h_mk(80, 24, 0);
    uint8_t buf[AER_RESP_MAX + 64];
    /* attacker-controlled bytes in the stream never appear in a reply */
    h_feed(t, "\x1b]0;EVILTITLE\x07" "EVILTEXT\x1bP$qEVILDCS\x1b\\\x1b_EVILAPC\x1b\\\x1b[?EVIL$p");
    h_feed(t, "\x1b[c\x1b[>c\x1b[5n\x1b[6n\x1b[?1$p\x1b[4$p\x1b[?99999$p\x1b[99999$p\x1b[?2004$p\x1b[?1049$p");
    size_t n = aer_term_take_response(t, buf, sizeof buf);
    CHECK(n > 0 && h_reply_ok(buf, n));
    CHECK(memmem(buf, n, "EVIL", 4) == NULL);
    /* XTVERSION: a constant reply; nothing from the stream is echoed */
    {
        aer_term *v = h_mk(10, 5, 0);
        h_feed(v, "\x1b]2;EVIL\x07\x1b[>q\x1b[>0q");
        size_t vn = aer_term_take_response(v, buf, sizeof buf);
        static const char want[] = "\x1bP>|aer " AER_VERSION "\x1b\\";
        CHECK(vn == 2 * (sizeof want - 1) && memcmp(buf, want, sizeof want - 1) == 0 &&
              memcmp(buf + sizeof want - 1, want, sizeof want - 1) == 0);
        aer_term_free(v);
    }
    /* Kitty keyboard and modifyOtherKeys queries: replies carry only the stored flag values,
     * which are masked on input (no stream bytes are echoed). */
    {
        aer_term *k = h_mk(10, 5, 0);
        h_feed(k, "\x1b[>99999u\x1b[?u\x1b[>4;99999m\x1b[?4m\x1b[?EVILu");
        size_t kn = aer_term_take_response(k, buf, sizeof buf);
        static const char want[] = "\x1b[?31u\x1b[>4;2m";
        CHECK(kn == sizeof want - 1 && memcmp(buf, want, kn) == 0);
        aer_term_free(k);
    }
    /* Colour queries: replies are built only from stored colours, never from stream bytes; a
     * hostile index or spec produces nothing. */
    {
        aer_term *c = h_mk(10, 5, 0);
        h_feed(c, "\x1b]4;EVIL;?\x07\x1b]4;1;EVIL\x07\x1b]10;EVIL\x07\x1b]4;99999999;?\x07\x1b]4;-1;?\x07");
        CHECK(aer_term_take_response(c, buf, sizeof buf) == 0);
        for (int i = 0; i < 200; i++) h_feed(c, "\x1b]4;1;?;2;?;3;?\x07");  /* flood: bounded, whole replies */
        size_t cn = aer_term_take_response(c, buf, sizeof buf);
        CHECK(cn > 0 && cn <= AER_RESP_MAX && memmem(buf, cn, "EVIL", 4) == NULL);
        aer_term_free(c);
    }
    /* queries with no allowlisted reply are silent */
    static const char *const silent[] = {
        "\x1b[?6n", "\x1b[?15n", "\x1b[=c", "\x1b[1c", "\x1b[>1c", "\x1b[18t", "\x1b[14t", "\x1b[16t",
        "\x1b[19t", "\x1b[21t", "\x1b[?1;1;0S", "\x1b[>1q", "\x1b[?1;2S",
        "\x1bP+q\x1b\\", "\x1b]52;c;?\x07", ("\x1b" "Z"), "\x05", "\x1b[0x", "\x1b[1x",
        "\x1b[?2026$q", "\x1b[?$q", "\x1b[8;24;80t", "\x1b[?25;1$y",
    };
    for (size_t i = 0; i < sizeof silent / sizeof *silent; i++) {
        aer_term *s = h_mk(10, 5, 0);
        h_feed(s, silent[i]);
        size_t k = aer_term_take_response(s, buf, sizeof buf);
        char ctx[40];
        snprintf(ctx, sizeof ctx, "silent[%zu]", i);
        HCHECK(k == 0, ctx);
        aer_term_free(s);
    }
    /* flood without draining: the queue stays bounded and holds only whole, well-formed replies */
    aer_term *f = h_mk(200, 100, 0);
    for (int i = 0; i < 3000; i++) {
        char q[96];
        snprintf(q, sizeof q, "\x1b[%d;%dH\x1b[6n\x1b[c\x1b[?%d$p\x1b[5n\x1b[>c", 1 + i % 100, 1 + (i * 7) % 200, i);
        h_feed(f, q);
        HCHECK(f->resp_len <= AER_RESP_MAX, "flood bound");
    }
    size_t total = 0, k;
    uint8_t all[1024];
    while ((k = aer_term_take_response(f, buf, 7)) > 0) { /* odd drain size */
        CHECK(total + k <= sizeof all);
        memcpy(all + total, buf, k);
        total += k;
    }
    CHECK(total <= AER_RESP_MAX && total > 0 && h_reply_ok(all, total));
    CHECK(f->resp_len == 0 && aer_term_take_response(f, buf, 0) == 0);
    /* ring wrap-around: fill and partial drains interleaved; the drained stream is never torn */
    static uint8_t got[16384];
    size_t got_l = 0;
    for (int i = 0; i < 400; i++) {
        char q[32];
        snprintf(q, sizeof q, "\x1b[%d;%dH\x1b[6n", 1 + i % 99, 1 + (i * 13) % 199);
        h_feed(f, q);
        if (i % 5 == 4) {
            uint8_t tmp[40];
            size_t g = aer_term_take_response(f, tmp, 1 + (size_t)(i % 37));
            CHECK(got_l + g < sizeof got);
            memcpy(got + got_l, tmp, g);
            got_l += g;
        }
    }
    while ((k = aer_term_take_response(f, buf, 11)) > 0) {
        CHECK(got_l + k < sizeof got);
        memcpy(got + got_l, buf, k);
        got_l += k;
    }
    CHECK(h_reply_ok(got, got_l));
    /* CPR digits stay bounded at the maximum geometry */
    aer_term *m = h_mk(AER_TERM_MAX_DIM, 2, 0);
    h_feed(m, "\x1b[99999;99999H\x1b[6n");
    n = aer_term_take_response(m, buf, sizeof buf);
    CHECK(n == 9 && memcmp(buf, "\x1b[2;4096R", 9) == 0);
    aer_term_free(m);
    aer_term_free(f);
    aer_term_free(t);
}

/* ---- differential: whole vs split vs byte-at-a-time over hostile generated streams ---- */
static void h_test_split_differential(void)
{
    static uint8_t in[4096];
    for (uint32_t seed = 1; seed <= 300; seed++) {
        h_rng_state = 0x9e3779b97f4a7c15ull * seed + 1;
        size_t n = h_gen(in, sizeof in, 40 + seed % 400);
        uint16_t cols = (uint16_t)(1 + seed % 17), rows = (uint16_t)(1 + (seed / 3) % 9);
        aer_term *a = h_mk(cols, rows, 2048), *b = h_mk(cols, rows, 2048), *c = h_mk(cols, rows, 2048);
        aer_term_feed(a, in, n);
        for (size_t i = 0; i < n; i++) aer_term_feed(b, in + i, 1);
        for (size_t i = 0; i < n;) {
            size_t k = 1 + h_rnd() % 9;
            if (k > n - i) k = n - i;
            aer_term_feed(c, in + i, k);
            i += k;
        }
        uint64_t da = h_digest(a), db = h_digest(b), dc = h_digest(c);
        char ctx[48];
        snprintf(ctx, sizeof ctx, "seed %u (%zu bytes)", seed, n);
        HCHECK(da == db, ctx);
        HCHECK(da == dc, ctx);
        h_inv(a, ctx);
        aer_term_free(a);
        aer_term_free(b);
        aer_term_free(c);
    }
}

/* Random token streams interleaved with random resizes, invariants after every step. */
static void h_test_random_with_resize(void)
{
    static uint8_t in[512];
    h_rng_state = 0x1234567887654321ull;
    for (int round = 0; round < 40; round++) {
        aer_term *t = h_mk((uint16_t)(1 + h_rnd() % 12), (uint16_t)(1 + h_rnd() % 8), (h_rnd() % 4) * 700);
        for (int step = 0; step < 150; step++) {
            size_t n = h_gen(in, sizeof in, 1 + h_rnd() % 30);
            aer_term_feed(t, in, n);
            if (h_rnd() % 4 == 0) {
                uint16_t c = (uint16_t)(1 + h_rnd() % 20), r = (uint16_t)(1 + h_rnd() % 12);
                if (aer_term_resize(t, c, r) != 0) abort();
            }
            if (h_rnd() % 8 == 0) {
                uint8_t tmp[32];
                (void)aer_term_take_response(t, tmp, sizeof tmp);
                aer_term_clear_damage(t);
            }
            char ctx[48];
            snprintf(ctx, sizeof ctx, "round %d step %d", round, step);
            h_inv(t, ctx);
        }
        aer_term_free(t);
    }
}

/* REGRESSION K2 (fixed in M1.4; was low): DECRC / CSI u / 1049l restore the saved pending_wrap flag unconditionally
 * (src/core/dispatch.c cursor_restore). If the terminal was widened after the save, the cursor is
 * restored at the old column (< cols-1) with pending_wrap set, violating the invariant
 * "pending_wrap implies cx == cols-1": the next glyph wraps in the middle of the row. */
static void h_test_restore_wrap_k2(void)
{
    aer_term *t = h_mk(8, 3, 0);
    h_feed(t, "12345678\x1b" "7"); /* DECSC with a pending wrap at the last column */
    aer_term_resize(t, 20, 3);
    h_feed(t, "\x1b" "8");
    CHECK(!t->pending_wrap || t->cx == t->cols - 1); /* regression K2 (fixed M1.4) */
    aer_term_free(t);
}

static void test_hostile(void)
{
    h_test_param_bounds();
    h_test_interruptions();
    h_test_osc_bounds_and_title();
    h_test_title_bidi_k2();
    h_test_scroll_region_edges();
    h_test_wide_edges();
    h_test_alt_screen_resize();
    h_test_scrollback_budgets();
    h_test_responses();
    h_test_split_differential();
    h_test_random_with_resize();
    h_test_restore_wrap_k2();
    h_test_csi_sweep();
}
