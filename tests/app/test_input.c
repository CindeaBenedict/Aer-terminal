#include "../../src/app/input.h"

#include <stdio.h>
#include <string.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include "air/term.h"

static int failures;
#define EXPECT(ks, text, mods, modes, want) do { \
    char o[64]; size_t n = air_key_encode(ks, text, strlen(text), mods, modes, o, sizeof o); \
    if (n != sizeof(want) - 1 || memcmp(o, want, n)) { \
        fprintf(stderr, "%s:%d: key %#x mods %u: got %zu bytes\n", __FILE__, __LINE__, (unsigned)(ks), (unsigned)(mods), n); \
        failures++; } } while (0)

#include "input_hostile.inc"

/* A3: mouse reports, exact bytes per tracking mode and encoding. */
#define MOUSE(kind, btn, held, mods, col, row, px, py, modes, want) do { \
        char mo[64]; size_t mn = air_mouse_encode(kind, btn, held, mods, col, row, px, py, modes, mo, sizeof mo); \
        if (mn != sizeof(want) - 1 || memcmp(mo, want, mn)) { \
            fprintf(stderr, "%s:%d: mouse got %zu bytes\n", __FILE__, __LINE__, mn); failures++; } } while (0)

static void test_mouse(void)
{
    const uint32_t X10 = AIR_MODE_MOUSE_X10, P = AIR_MODE_MOUSE_PRESS, D = AIR_MODE_MOUSE_DRAG,
                   M = AIR_MODE_MOUSE_MOTION, S = AIR_MODE_MOUSE_SGR, PX = AIR_MODE_MOUSE_SGR_PIXELS;
    MOUSE(AIR_MOUSE_PRESS, 1, false, 0, 0, 0, 0, 0, 0, "");                    /* tracking off */
    MOUSE(AIR_MOUSE_PRESS, 1, false, AIR_MOD_SHIFT, 0, 0, 0, 0, X10, "\x1b[M !!"); /* X10: no mods */
    MOUSE(AIR_MOUSE_RELEASE, 1, false, 0, 0, 0, 0, 0, X10, "");                /* X10: no release */
    MOUSE(AIR_MOUSE_PRESS, 3, false, 0, 9, 4, 0, 0, P, "\x1b[M\"*%");
    MOUSE(AIR_MOUSE_RELEASE, 3, false, 0, 9, 4, 0, 0, P, "\x1b[M#*%");          /* legacy release = 3 */
    MOUSE(AIR_MOUSE_MOTION, 1, true, 0, 9, 4, 0, 0, P, "");                    /* 1000: no motion */
    MOUSE(AIR_MOUSE_PRESS, 1, false, AIR_MOD_CTRL, 0, 0, 0, 0, P | S, "\x1b[<16;1;1M");
    MOUSE(AIR_MOUSE_RELEASE, 1, false, 0, 0, 0, 0, 0, P | S, "\x1b[<0;1;1m");
    MOUSE(AIR_MOUSE_PRESS, 2, false, AIR_MOD_ALT | AIR_MOD_SHIFT, 0, 0, 0, 0, P | S, "\x1b[<13;1;1M");
    MOUSE(AIR_MOUSE_MOTION, 1, true, 0, 4, 2, 0, 0, D | S, "\x1b[<32;5;3M");
    MOUSE(AIR_MOUSE_MOTION, 0, false, 0, 4, 2, 0, 0, D | S, "");               /* 1002: needs a button */
    MOUSE(AIR_MOUSE_MOTION, 0, false, 0, 0, 0, 0, 0, M | S, "\x1b[<35;1;1M");
    MOUSE(AIR_MOUSE_PRESS, 4, false, 0, 0, 0, 0, 0, P | S, "\x1b[<64;1;1M");    /* wheel up */
    MOUSE(AIR_MOUSE_PRESS, 5, false, AIR_MOD_SHIFT, 0, 0, 0, 0, P | S, "\x1b[<69;1;1M");
    MOUSE(AIR_MOUSE_RELEASE, 4, false, 0, 0, 0, 0, 0, P | S, "");              /* no wheel release */
    MOUSE(AIR_MOUSE_PRESS, 1, false, 0, 223, 0, 0, 0, P, "");                  /* legacy limit */
    MOUSE(AIR_MOUSE_PRESS, 1, false, 0, 222, 222, 0, 0, P, "\x1b[M \xff\xff");
    MOUSE(AIR_MOUSE_PRESS, 1, false, 0, 500, 300, 0, 0, P | S, "\x1b[<0;501;301M"); /* SGR: no limit */
    MOUSE(AIR_MOUSE_PRESS, 1, false, 0, 3, 3, 99, 49, P | PX, "\x1b[<0;100;50M"); /* 1016 pixels */
    /* Never writes past cap or returns a partial report, over all inputs. */
    const uint32_t tracks[] = { 0, X10, P, D, M }, encs[] = { 0, S, PX };
    for (size_t a = 0; a < 5; a++) for (size_t e = 0; e < 3; e++) for (int k = 0; k < 3; k++)
    for (int btn = -1; btn <= 8; btn++) for (unsigned mods = 0; mods < 16; mods++)
    for (size_t cap = 0; cap <= 24; cap++) {
        char buf[32];
        memset(buf, 0x5a, sizeof buf);
        size_t n = air_mouse_encode((enum air_mouse_kind)k, btn, btn > 0, mods, 4095, 4095, 65535, 65535,
                                    tracks[a] | encs[e], buf, cap);
        bool guard = true;
        for (size_t i = cap; i < sizeof buf; i++) guard &= buf[i] == 0x5a;
        if (n > cap || !guard || (n && buf[0] != '\x1b')) { fprintf(stderr, "mouse bound cap %zu n %zu\n", cap, n); failures++; }
    }
}

int main(void)
{
    EXPECT(XKB_KEY_a, "a", 0, 0, "a");
    EXPECT(XKB_KEY_a, "a", AIR_MOD_ALT, 0, "\x1b" "a");
    EXPECT(XKB_KEY_c, "\x03", AIR_MOD_CTRL, 0, "\x03");
    EXPECT(XKB_KEY_space, " ", AIR_MOD_CTRL, 0, "\0");
    EXPECT(XKB_KEY_Up, "", 0, 0, "\x1b[A");
    EXPECT(XKB_KEY_Up, "", 0, AIR_MODE_CURSOR_KEYS_APP, "\x1bOA");
    EXPECT(XKB_KEY_Up, "", AIR_MOD_CTRL, AIR_MODE_CURSOR_KEYS_APP, "\x1b[1;5A");
    EXPECT(XKB_KEY_Left, "", AIR_MOD_SHIFT | AIR_MOD_ALT, 0, "\x1b[1;4D");
    EXPECT(XKB_KEY_Home, "", 0, 0, "\x1b[H");
    EXPECT(XKB_KEY_End, "", 0, AIR_MODE_CURSOR_KEYS_APP, "\x1bOF");
    EXPECT(XKB_KEY_F1, "", 0, 0, "\x1bOP");
    EXPECT(XKB_KEY_F1, "", AIR_MOD_SHIFT, 0, "\x1b[1;2P");
    EXPECT(XKB_KEY_F5, "", 0, 0, "\x1b[15~");
    EXPECT(XKB_KEY_F12, "", AIR_MOD_CTRL, 0, "\x1b[24;5~");
    EXPECT(XKB_KEY_Delete, "", 0, 0, "\x1b[3~");
    EXPECT(XKB_KEY_Page_Up, "", 0, 0, "\x1b[5~");
    EXPECT(XKB_KEY_Return, "\r", 0, 0, "\r");
    EXPECT(XKB_KEY_Return, "\r", 0, AIR_MODE_LNM, "\r\n");
    EXPECT(XKB_KEY_BackSpace, "\b", 0, 0, "\x7f");
    EXPECT(XKB_KEY_BackSpace, "", AIR_MOD_CTRL, 0, "\x08");
    EXPECT(XKB_KEY_BackSpace, "", AIR_MOD_ALT, 0, "\x1b\x7f");
    EXPECT(XKB_KEY_Tab, "\t", AIR_MOD_SHIFT, 0, "\x1b[Z");
    EXPECT(XKB_KEY_ISO_Left_Tab, "", AIR_MOD_SHIFT, 0, "\x1b[Z");
    EXPECT(XKB_KEY_Escape, "\x1b", 0, 0, "\x1b");
    EXPECT(XKB_KEY_eacute, "\xc3\xa9", 0, 0, "\xc3\xa9");
    EXPECT(XKB_KEY_Shift_L, "", AIR_MOD_SHIFT, 0, "");

    char o[128];
    const char evil[] = "ls\x1b[201~; rm -rf ~\n";
    size_t n = air_paste_encode(evil, sizeof evil - 1, AIR_MODE_BRACKETED_PASTE, o, sizeof o);
    const char want[] = "\x1b[200~ls[201~; rm -rf ~\r\x1b[201~";
    if (n != sizeof want - 1 || memcmp(o, want, n)) { fprintf(stderr, "paste: bad encoding\n"); failures++; }
    n = air_paste_encode("a\nb", 3, 0, o, sizeof o);
    if (n != 3 || memcmp(o, "a\rb", 3)) { fprintf(stderr, "paste plain\n"); failures++; }
    if (air_paste_encode("abc", 3, 0, o, 10) != 0) { fprintf(stderr, "paste cap\n"); failures++; }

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
        n = air_paste_encode(pc[i].in, pc[i].n, 0, o, sizeof o);
        if (n != pc[i].wn || memcmp(o, pc[i].want, n)) { fprintf(stderr, "paste case %zu: got %zu\n", i, n); failures++; }
    }
    input_hostile();
    test_mouse();
    if (failures) { fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    puts("input: all tests passed");
    return 0;
}
