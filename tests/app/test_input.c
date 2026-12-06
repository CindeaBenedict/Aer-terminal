#include "../../src/app/input.h"

#include <stdio.h>
#include <string.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include "aer/term.h"

static int failures;
#define EXPECT(ks, text, mods, modes, want) do { \
    char o[64]; size_t n = aer_key_encode(ks, text, strlen(text), mods, modes, o, sizeof o); \
    if (n != sizeof(want) - 1 || memcmp(o, want, n)) { \
        fprintf(stderr, "%s:%d: key %#x mods %u: got %zu bytes\n", __FILE__, __LINE__, (unsigned)(ks), (unsigned)(mods), n); \
        failures++; } } while (0)

#include "input_hostile.inc"

int main(void)
{
    EXPECT(XKB_KEY_a, "a", 0, 0, "a");
    EXPECT(XKB_KEY_a, "a", AER_MOD_ALT, 0, "\x1b" "a");
    EXPECT(XKB_KEY_c, "\x03", AER_MOD_CTRL, 0, "\x03");
    EXPECT(XKB_KEY_space, " ", AER_MOD_CTRL, 0, "\0");
    EXPECT(XKB_KEY_Up, "", 0, 0, "\x1b[A");
    EXPECT(XKB_KEY_Up, "", 0, AER_MODE_CURSOR_KEYS_APP, "\x1bOA");
    EXPECT(XKB_KEY_Up, "", AER_MOD_CTRL, AER_MODE_CURSOR_KEYS_APP, "\x1b[1;5A");
    EXPECT(XKB_KEY_Left, "", AER_MOD_SHIFT | AER_MOD_ALT, 0, "\x1b[1;4D");
    EXPECT(XKB_KEY_Home, "", 0, 0, "\x1b[H");
    EXPECT(XKB_KEY_End, "", 0, AER_MODE_CURSOR_KEYS_APP, "\x1bOF");
    EXPECT(XKB_KEY_F1, "", 0, 0, "\x1bOP");
    EXPECT(XKB_KEY_F1, "", AER_MOD_SHIFT, 0, "\x1b[1;2P");
    EXPECT(XKB_KEY_F5, "", 0, 0, "\x1b[15~");
    EXPECT(XKB_KEY_F12, "", AER_MOD_CTRL, 0, "\x1b[24;5~");
    EXPECT(XKB_KEY_Delete, "", 0, 0, "\x1b[3~");
    EXPECT(XKB_KEY_Page_Up, "", 0, 0, "\x1b[5~");
    EXPECT(XKB_KEY_Return, "\r", 0, 0, "\r");
    EXPECT(XKB_KEY_Return, "\r", 0, AER_MODE_LNM, "\r\n");
    EXPECT(XKB_KEY_BackSpace, "\b", 0, 0, "\x7f");
    EXPECT(XKB_KEY_BackSpace, "", AER_MOD_CTRL, 0, "\x08");
    EXPECT(XKB_KEY_BackSpace, "", AER_MOD_ALT, 0, "\x1b\x7f");
    EXPECT(XKB_KEY_Tab, "\t", AER_MOD_SHIFT, 0, "\x1b[Z");
    EXPECT(XKB_KEY_ISO_Left_Tab, "", AER_MOD_SHIFT, 0, "\x1b[Z");
    EXPECT(XKB_KEY_Escape, "\x1b", 0, 0, "\x1b");
    EXPECT(XKB_KEY_eacute, "\xc3\xa9", 0, 0, "\xc3\xa9");
    EXPECT(XKB_KEY_Shift_L, "", AER_MOD_SHIFT, 0, "");

    char o[128];
    const char evil[] = "ls\x1b[201~; rm -rf ~\n";
    size_t n = aer_paste_encode(evil, sizeof evil - 1, AER_MODE_BRACKETED_PASTE, o, sizeof o);
    const char want[] = "\x1b[200~ls[201~; rm -rf ~\r\x1b[201~";
    if (n != sizeof want - 1 || memcmp(o, want, n)) { fprintf(stderr, "paste: bad encoding\n"); failures++; }
    n = aer_paste_encode("a\nb", 3, 0, o, sizeof o);
    if (n != 3 || memcmp(o, "a\rb", 3)) { fprintf(stderr, "paste plain\n"); failures++; }
    if (aer_paste_encode("abc", 3, 0, o, 10) != 0) { fprintf(stderr, "paste cap\n"); failures++; }

    /* M1.4 F7: strict UTF-8, C1 dropped, CRLF -> CR (exact outputs) */
    static const struct { const char *in; size_t n; const char *want; size_t wn; } pc[] = {
        { "ab\ncd", 5, "ab\rcd", 5 },
        { "a\r\nb", 4, "a\rb", 3 },
        { "a\x9b" "201~b", 7, "a201~b", 6 },
        { "a\xc2\x9b" "201~", 7, "a201~", 5 },
        { "\xc2\xa0", 2, "\xc2\xa0", 2 },
        { "\xe2\x82\xac", 3, "\xe2\x82\xac", 3 },
        { "\xf0\x9f\x98\x80", 4, "\xf0\x9f\x98\x80", 4 },
        { "\xc0\xaf" "x", 3, "x", 1 },
        { "\xe0\x80\xaf", 3, "", 0 },
        { "\xed\xa0\x80" "y", 4, "y", 1 },
        { "\xf4\x90\x80\x80", 4, "", 0 },
        { "z\xe2\x82", 3, "z", 1 },
        { "\x1b[201~", 6, "[201~", 5 },
        { "a\x7f\x01\tb", 5, "a\tb", 3 },
    };
    for (size_t i = 0; i < sizeof pc / sizeof *pc; i++) {
        n = aer_paste_encode(pc[i].in, pc[i].n, 0, o, sizeof o);
        if (n != pc[i].wn || memcmp(o, pc[i].want, n)) { fprintf(stderr, "paste case %zu: got %zu\n", i, n); failures++; }
    }
    input_hostile();
    if (failures) { fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    puts("input: all tests passed");
    return 0;
}
