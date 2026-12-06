/* Negative / property tests for key and paste encoding (M1.4 QA review). Included by test_input.c.
 * REGRESSION entries cover defects found and fixed in M1.4; do not weaken them. */

#define HFAIL(...) do { fprintf(stderr, "%s:%d: ", __FILE__, __LINE__); fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); failures++; } while (0)

static uint64_t h_state = 0x243f6a8885a308d3ull;
static uint32_t h_rnd(void)
{
    h_state ^= h_state >> 12;
    h_state ^= h_state << 25;
    h_state ^= h_state >> 27;
    return (uint32_t)((h_state * 2685821657736338717ull) >> 32);
}

/* Paste: for any payload, bracketed output is exactly ESC[200~ + body + ESC[201~ with no other ESC;
 * no C0 other than HT/CR survives; output never exceeds len + 12; guard bytes are untouched. */
static void h_paste_property(void)
{
    static const unsigned char interesting[] = {0x00, 0x01, 0x03, 0x04, 0x07, 0x08, 0x09, 0x0a, 0x0d, 0x15, 0x16, 0x1a,
                                                0x1b, 0x1c, 0x1f, 0x20, 0x7e, 0x7f, 0x80, 0x9b, 0x9d, 0x9c, 0xc2, 0xff, '[', '2', '0', '1', '~', ']'};
    for (int iter = 0; iter < 3000; iter++) {
        size_t len = h_rnd() % 64;
        unsigned char in[64];
        for (size_t i = 0; i < len; i++) in[i] = interesting[h_rnd() % sizeof interesting];
        if (iter % 7 == 0 && len >= 6) memcpy(in + h_rnd() % (len - 5), "\x1b[201~", 6);
        for (int br = 0; br < 2; br++) {
            unsigned char buf[64 + 12 + 8];
            memset(buf, 0xA5, sizeof buf);
            size_t cap = len + 12;
            size_t n = aer_paste_encode((const char *)in, len, br ? AER_MODE_BRACKETED_PASTE : 0, (char *)buf, cap);
            if (n > cap) { HFAIL("paste wrote %zu > cap %zu", n, cap); continue; }
            for (size_t i = cap; i < sizeof buf; i++)
                if (buf[i] != 0xA5) { HFAIL("paste wrote past cap at %zu", i); break; }
            size_t b0 = 0, b1 = n;
            if (br) {
                if (n < 12 || memcmp(buf, "\x1b[200~", 6) || memcmp(buf + n - 6, "\x1b[201~", 6)) { HFAIL("bracket framing iter %d", iter); continue; }
                b0 = 6;
                b1 = n - 6;
            }
            for (size_t i = b0; i < b1; i++) {
                if (buf[i] == 0x1b) { HFAIL("ESC in paste body iter %d br %d", iter, br); break; }
                if (buf[i] < 0x20 && buf[i] != '\t' && buf[i] != '\r') { HFAIL("C0 %#x in paste body", buf[i]); break; }
                if (buf[i] == 0x7f) { HFAIL("DEL in paste body"); break; }
            }
            /* Contract (M1.4 F7): the body is strict UTF-8 without C1 (U+0080..U+009F); every
             * allowed ASCII input byte survives in order (LF -> CR, CRLF -> CR); malformed bytes
             * are dropped, so the body never exceeds the input. */
            if (b1 - b0 > len) HFAIL("paste body grew iter %d", iter);
            for (size_t i = b0; i < b1;) {
                unsigned char c = buf[i];
                size_t q = c < 0x80 ? 1 : c >= 0xc2 && c <= 0xdf ? 2 : c >= 0xe0 && c <= 0xef ? 3 : c >= 0xf0 && c <= 0xf4 ? 4 : 0;
                bool ok = q && i + q <= b1;
                for (size_t j = 1; ok && j < q; j++) ok = (buf[i + j] & 0xc0) == 0x80;
                if (ok && q == 2 && c == 0xc2 && buf[i + 1] < 0xa0) ok = false; /* C1 */
                if (!ok) { HFAIL("paste body not strict UTF-8 / has C1 at %zu iter %d", i, iter); break; }
                i += q;
            }
            size_t k = b0;
            for (size_t i = 0; i < len; i++) {
                unsigned char c = in[i];
                if (c >= 0x80 || c == 0x1b || c == 0x7f || (c < 0x20 && c != '\t' && c != '\n' && c != '\r')) continue;
                if (c == '\n' && i > 0 && in[i - 1] == '\r') continue;
                unsigned char want = c == '\n' ? '\r' : c;
                while (k < b1 && buf[k] >= 0x80) k++;
                if (k >= b1 || buf[k] != want) { HFAIL("paste ASCII mismatch iter %d", iter); break; }
                k++;
            }
            while (k < b1 && buf[k] >= 0x80) k++;
            if (k != b1) HFAIL("paste has extra ASCII iter %d", iter);
            /* too-small buffer is refused, never overrun */
            if (aer_paste_encode((const char *)in, len, br ? AER_MODE_BRACKETED_PASTE : 0, (char *)buf, len + 11) != 0)
                HFAIL("paste accepted cap len+11");
        }
    }
    /* targeted: end marker injection and its split forms */
    static const char *const evil[] = {"\x1b[201~", "\x1b\x1b[201~", "\x1b[20\x1b[201~1~", "a\x1b[201~\x1b[200~b", ("\x1b" "]0;x\x07"), "\x03\x04\x1a"};
    for (size_t e = 0; e < sizeof evil / sizeof *evil; e++) {
        char o[64];
        size_t n = aer_paste_encode(evil[e], strlen(evil[e]), AER_MODE_BRACKETED_PASTE, o, sizeof o);
        size_t escs = 0;
        for (size_t i = 0; i < n; i++) escs += (unsigned char)o[i] == 0x1b;
        if (escs != 2) HFAIL("evil paste %zu: %zu ESC bytes in output", e, escs);
    }
    /* empty / NULL-ish payloads */
    char o[32];
    if (aer_paste_encode("", 0, AER_MODE_BRACKETED_PASTE, o, sizeof o) != 12) HFAIL("empty bracketed paste");
    if (aer_paste_encode("", 0, 0, o, sizeof o) != 0) HFAIL("empty plain paste");
    /* modes with unrelated bits must not enable brackets */
    if (aer_paste_encode("x", 1, AER_MODE_AUTOWRAP | AER_MODE_LNM, o, sizeof o) != 1) HFAIL("paste unrelated modes");
}

/* Key encoding: output never exceeds cap, never writes past it, and for the documented minimum
 * buffer (32) every keysym/mod/mode combination fits. */
static void h_key_bounds(void)
{
    static const unsigned modes_list[] = {0, AER_MODE_CURSOR_KEYS_APP, AER_MODE_LNM, AER_MODE_CURSOR_KEYS_APP | AER_MODE_LNM | AER_MODE_KEYPAD_APP};
    for (uint32_t ks = 0; ks < 0x20000; ks++) {
        if (ks > 0x400 && ks < 0xfd00) ks = 0xfd00;
        for (unsigned mods = 0; mods < 16; mods += (ks > 0xff00 ? 1 : 5))
            for (size_t mi = 0; mi < 4; mi++) {
                const char *text = (ks & 1) ? "\xc3\xa9" : "";
                size_t tl = strlen(text);
                unsigned char buf[40];
                memset(buf, 0xA5, sizeof buf);
                size_t n = aer_key_encode(ks, text, tl, mods, modes_list[mi], (char *)buf, 32);
                if (n > 32) { HFAIL("key %#x produced %zu > 32 bytes", ks, n); return; }
                for (size_t i = 32; i < sizeof buf; i++)
                    if (buf[i] != 0xA5) { HFAIL("key %#x wrote past cap", ks); return; }
            }
    }
    /* multi-byte text is passed through with Alt prefix, but long text with a small cap is the
     * regression K3 below */
    char o[32];
    size_t n = aer_key_encode(XKB_KEY_eacute, "\xc3\xa9", 2, AER_MOD_ALT, 0, o, sizeof o);
    if (n != 3 || memcmp(o, "\x1b\xc3\xa9", 3)) HFAIL("alt+e-acute");
    /* SUPER-only is not a modifier parameter */
    n = aer_key_encode(XKB_KEY_Up, "", 0, AER_MOD_SUPER, 0, o, sizeof o);
    if (n != 3 || memcmp(o, "\x1b[A", 3)) HFAIL("super+up");
    /* cap 0: nothing written, nothing returned */
    if (aer_key_encode(XKB_KEY_Up, "", 0, 0, 0, o, 0) != 0) HFAIL("cap 0 arrow");
    if (aer_key_encode(XKB_KEY_a, "a", 1, 0, 0, o, 0) != 0) HFAIL("cap 0 text");
}

/* REGRESSION K3 (fixed in M1.4; was low, not reachable with the GUI's 64-byte buffer and xkb's short text): with
 * Alt held and text longer than cap-1, aer_key_encode emits the lone ESC prefix and returns 1
 * instead of 0 (src/app/input.c: n += put(ESC) is not rolled back when put(text) fails; same for
 * Alt+Return/BackSpace with cap == 1). The result must be all-or-nothing. */
static void h_key_alltornothing_k3(void)
{
    char o[8];
    size_t n = aer_key_encode(XKB_KEY_a, "abcdefgh", 8, AER_MOD_ALT, 0, o, 4);
    if (n != 0) HFAIL("K3: Alt+overlong text with cap 4 returned %zu bytes (want 0)", n);
    n = aer_key_encode(XKB_KEY_Return, "\r", 1, AER_MOD_ALT, 0, o, 1);
    if (n != 0) HFAIL("K3: Alt+Return with cap 1 returned %zu bytes (want 0)", n);
}

static void input_hostile(void)
{
    h_paste_property();
    h_key_bounds();
    h_key_alltornothing_k3();
}
