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

/* A3: mouse reports, exact bytes per tracking mode and encoding. */
#define MOUSE(kind, btn, held, mods, col, row, px, py, modes, want) do { \
        char mo[64]; size_t mn = aer_mouse_encode(kind, btn, held, mods, col, row, px, py, modes, mo, sizeof mo); \
        if (mn != sizeof(want) - 1 || memcmp(mo, want, mn)) { \
            fprintf(stderr, "%s:%d: mouse got %zu bytes\n", __FILE__, __LINE__, mn); failures++; } } while (0)

static void test_mouse(void)
{
    const uint32_t X10 = AER_MODE_MOUSE_X10, P = AER_MODE_MOUSE_PRESS, D = AER_MODE_MOUSE_DRAG,
                   M = AER_MODE_MOUSE_MOTION, S = AER_MODE_MOUSE_SGR, PX = AER_MODE_MOUSE_SGR_PIXELS;
    MOUSE(AER_MOUSE_PRESS, 1, false, 0, 0, 0, 0, 0, 0, "");                    /* tracking off */
    MOUSE(AER_MOUSE_PRESS, 1, false, AER_MOD_SHIFT, 0, 0, 0, 0, X10, "\x1b[M !!"); /* X10: no mods */
    MOUSE(AER_MOUSE_RELEASE, 1, false, 0, 0, 0, 0, 0, X10, "");                /* X10: no release */
    MOUSE(AER_MOUSE_PRESS, 3, false, 0, 9, 4, 0, 0, P, "\x1b[M\"*%");
    MOUSE(AER_MOUSE_RELEASE, 3, false, 0, 9, 4, 0, 0, P, "\x1b[M#*%");          /* legacy release = 3 */
    MOUSE(AER_MOUSE_MOTION, 1, true, 0, 9, 4, 0, 0, P, "");                    /* 1000: no motion */
    MOUSE(AER_MOUSE_PRESS, 1, false, AER_MOD_CTRL, 0, 0, 0, 0, P | S, "\x1b[<16;1;1M");
    MOUSE(AER_MOUSE_RELEASE, 1, false, 0, 0, 0, 0, 0, P | S, "\x1b[<0;1;1m");
    MOUSE(AER_MOUSE_PRESS, 2, false, AER_MOD_ALT | AER_MOD_SHIFT, 0, 0, 0, 0, P | S, "\x1b[<13;1;1M");
    MOUSE(AER_MOUSE_MOTION, 1, true, 0, 4, 2, 0, 0, D | S, "\x1b[<32;5;3M");
    MOUSE(AER_MOUSE_MOTION, 0, false, 0, 4, 2, 0, 0, D | S, "");               /* 1002: needs a button */
    MOUSE(AER_MOUSE_MOTION, 0, false, 0, 0, 0, 0, 0, M | S, "\x1b[<35;1;1M");
    MOUSE(AER_MOUSE_PRESS, 4, false, 0, 0, 0, 0, 0, P | S, "\x1b[<64;1;1M");    /* wheel up */
    MOUSE(AER_MOUSE_PRESS, 5, false, AER_MOD_SHIFT, 0, 0, 0, 0, P | S, "\x1b[<69;1;1M");
    MOUSE(AER_MOUSE_RELEASE, 4, false, 0, 0, 0, 0, 0, P | S, "");              /* no wheel release */
    MOUSE(AER_MOUSE_PRESS, 1, false, 0, 223, 0, 0, 0, P, "");                  /* legacy limit */
    MOUSE(AER_MOUSE_PRESS, 1, false, 0, 222, 222, 0, 0, P, "\x1b[M \xff\xff");
    MOUSE(AER_MOUSE_PRESS, 1, false, 0, 500, 300, 0, 0, P | S, "\x1b[<0;501;301M"); /* SGR: no limit */
    MOUSE(AER_MOUSE_PRESS, 1, false, 0, 3, 3, 99, 49, P | PX, "\x1b[<0;100;50M"); /* 1016 pixels */
    /* Never writes past cap or returns a partial report, over all inputs. */
    const uint32_t tracks[] = { 0, X10, P, D, M }, encs[] = { 0, S, PX };
    for (size_t a = 0; a < 5; a++) for (size_t e = 0; e < 3; e++) for (int k = 0; k < 3; k++)
    for (int btn = -1; btn <= 8; btn++) for (unsigned mods = 0; mods < 16; mods++)
    for (size_t cap = 0; cap <= 24; cap++) {
        char buf[32];
        memset(buf, 0x5a, sizeof buf);
        size_t n = aer_mouse_encode((enum aer_mouse_kind)k, btn, btn > 0, mods, 4095, 4095, 65535, 65535,
                                    tracks[a] | encs[e], buf, cap);
        bool guard = true;
        for (size_t i = cap; i < sizeof buf; i++) guard &= buf[i] == 0x5a;
        if (n > cap || !guard || (n && buf[0] != '\x1b')) { fprintf(stderr, "mouse bound cap %zu n %zu\n", cap, n); failures++; }
    }
}


/* Kitty keyboard protocol and modifyOtherKeys: exact bytes. KEV(keysym, text, mods, base, shifted,
 * evdev code, action, flags, mok, want). Spec examples are marked "spec". */
#define KEV(ks, text, mods, base, sh, kc, act, fl, mok, want) do { \
    aer_key_event e_ = { ks, text, strlen(text), mods, base, sh, kc, (uint8_t)(act) }; \
    char ko[160]; size_t kn = aer_key_encode_event(&e_, AER_MODE_AUTOWRAP, fl, mok, ko, sizeof ko); \
    if (kn != sizeof(want) - 1 || memcmp(ko, want, kn)) { \
        fprintf(stderr, "%s:%d: kitty got %zu bytes \"%.*s\"\n", __FILE__, __LINE__, kn, (int)kn, ko); failures++; } } while (0)

static void test_kitty(void)
{
    const unsigned D = AER_KKP_DISAMBIGUATE, E = AER_KKP_EVENT_TYPES, A = AER_KKP_ALTERNATE_KEYS,
                   R = AER_KKP_ALL_AS_ESCAPES, T = AER_KKP_ASSOCIATED_TEXT;
    const unsigned P = AER_KEY_PRESS, RP = AER_KEY_REPEAT, RL = AER_KEY_RELEASE;
    const unsigned S = AER_MOD_SHIFT, AL = AER_MOD_ALT, C = AER_MOD_CTRL, NL = AER_MOD_NUM_LOCK, CL = AER_MOD_CAPS_LOCK;
    /* legacy (flags 0): release sends nothing, press is the legacy encoding */
    KEV(XKB_KEY_a, "a", 0, 'a', 'A', 30, P, 0, 0, "a");
    KEV(XKB_KEY_a, "", 0, 'a', 'A', 30, RL, 0, 0, "");
    /* flag 1: text stays text; shifted text too; ctrl/alt combos become CSI u (spec) */
    KEV(XKB_KEY_a, "a", 0, 'a', 'A', 30, P, D, 0, "a");
    KEV(XKB_KEY_A, "A", S, 'a', 'A', 30, P, D, 0, "A");
    KEV(XKB_KEY_a, "a", NL | CL, 'a', 'A', 30, P, D, 0, "a");       /* locks not reported for text */
    KEV(XKB_KEY_i, "\t", C, 'i', 'I', 23, P, D, 0, "\x1b[105;5u");    /* ctrl+i != Tab */
    KEV(XKB_KEY_I, "\t", C | S, 'i', 'I', 23, P, D, 0, "\x1b[105;6u"); /* spec: ctrl+shift+i */
    KEV(XKB_KEY_a, "a", AL, 'a', 'A', 30, P, D, 0, "\x1b[97;3u");
    KEV(XKB_KEY_c, "\x03", C, 'c', 'C', 46, P, D, 0, "\x1b[99;5u");   /* ctrl+c no longer ^C */
    KEV(XKB_KEY_Escape, "\x1b", 0, 0, 0, 1, P, D, 0, "\x1b[27u");
    KEV(XKB_KEY_Return, "\r", 0, 0, 0, 28, P, D, 0, "\r");            /* Enter/Tab/BS stay legacy */
    KEV(XKB_KEY_Tab, "\t", 0, 0, 0, 15, P, D, 0, "\t");
    KEV(XKB_KEY_BackSpace, "\x7f", 0, 0, 0, 14, P, D, 0, "\x7f");
    KEV(XKB_KEY_Return, "\r", S, 0, 0, 28, P, D, 0, "\x1b[13;2u");    /* shift+Enter distinguishable */
    KEV(XKB_KEY_ISO_Left_Tab, "", S, 0, 0, 15, P, D, 0, "\x1b[9;2u");
    KEV(XKB_KEY_BackSpace, "\b", C, 0, 0, 14, P, D, 0, "\x1b[127;5u");
    KEV(XKB_KEY_Up, "", 0, 0, 0, 103, P, D, 0, "\x1b[A");
    KEV(XKB_KEY_Up, "", C, 0, 0, 103, P, D, 0, "\x1b[1;5A");
    KEV(XKB_KEY_F3, "", 0, 0, 0, 61, P, D, 0, "\x1bOR");
    KEV(XKB_KEY_F3, "", S, 0, 0, 61, P, D, 0, "\x1b[13;2~");          /* spec: never CSI 1;2R */
    KEV(XKB_KEY_F5, "", AL, 0, 0, 63, P, D, 0, "\x1b[15;3~");
    KEV(XKB_KEY_KP_Enter, "\r", 0, 0, 0, 96, P, D, 0, "\x1b[57414u");  /* keypad keys distinct */
    KEV(XKB_KEY_KP_1, "1", NL, 0, 0, 79, P, D, 0, "1");               /* keypad text types */
    KEV(XKB_KEY_KP_1, "1", NL | C, 0, 0, 79, P, D, 0, "\x1b[57400;5u");
    KEV(XKB_KEY_Shift_L, "", 0, 0, 0, 42, P, D, 0, "");               /* modifiers only with flag 8 */
    KEV(XKB_KEY_F13, "", 0, 0, 0, 183, P, D, 0, "\x1b[57376u");
    /* flag 2: repeat/release (spec forms) */
    KEV(XKB_KEY_a, "", C, 'a', 'A', 30, RL, D | E, 0, "\x1b[97;5:3u");
    KEV(XKB_KEY_a, "a", C, 'a', 'A', 30, RP, D | E, 0, "\x1b[97;5:2u");
    KEV(XKB_KEY_a, "", 0, 'a', 'A', 30, RL, D | E, 0, "");             /* text keys: no events */
    KEV(XKB_KEY_Escape, "", 0, 0, 0, 1, RL, D | E, 0, "\x1b[27;1:3u");
    KEV(XKB_KEY_Return, "", 0, 0, 0, 28, RL, D | E, 0, "");            /* legacy trio: no release */
    KEV(XKB_KEY_Up, "", 0, 0, 0, 103, RL, D | E, 0, "\x1b[1;1:3A");
    KEV(XKB_KEY_Delete, "", 0, 0, 0, 111, RP, D | E, 0, "\x1b[3;1:2~");
    /* flag 4: alternates (shifted only with shift; base layout when it differs) */
    KEV(XKB_KEY_A, "A", S | C, 'a', 'A', 30, P, D | A, 0, "\x1b[97:65;6u");
    KEV(XKB_KEY_a, "a", C, 'a', 'A', 30, P, D | A, 0, "\x1b[97;5u");
    KEV(0x6d1, "\x03", C, 0x441, 0x421, 46, P, D | A, 0, "\x1b[1089::99;5u"); /* spec: Cyrillic ctrl+es -> c */
    /* flag 8: everything is an escape code, locks reported, modifier keys with their own bit */
    KEV(XKB_KEY_a, "a", 0, 'a', 'A', 30, P, R, 0, "\x1b[97u");
    KEV(XKB_KEY_A, "A", S, 'a', 'A', 30, P, R, 0, "\x1b[97;2u");
    KEV(XKB_KEY_a, "a", CL, 'a', 'A', 30, P, R, 0, "\x1b[97;65u");
    KEV(XKB_KEY_Return, "\r", 0, 0, 0, 28, P, R, 0, "\x1b[13u");
    KEV(XKB_KEY_Return, "", 0, 0, 0, 28, RL, R | E, 0, "\x1b[13;1:3u");
    KEV(XKB_KEY_KP_1, "1", NL, 0, 0, 79, P, R, 0, "\x1b[57400;129u");
    KEV(XKB_KEY_Shift_L, "", 0, 0, 0, 42, P, R | E, 0, "\x1b[57441;2u");
    KEV(XKB_KEY_Shift_L, "", S, 0, 0, 42, RL, R | E, 0, "\x1b[57441;1:3u");
    KEV(XKB_KEY_Control_R, "", 0, 0, 0, 97, P, R, 0, "\x1b[57448;5u");
    KEV(XKB_KEY_Caps_Lock, "", 0, 0, 0, 58, P, R, 0, "\x1b[57358u");
    /* flag 16: associated text, only with flag 8, never on release, never control text */
    KEV(XKB_KEY_A, "A", S, 'a', 'A', 30, P, R | T, 0, "\x1b[97;2;65u");   /* spec */
    KEV(XKB_KEY_a, "a", 0, 'a', 'A', 30, P, R | T, 0, "\x1b[97;;97u");
    KEV(XKB_KEY_aring, "\xc3\xa5", 0, 0, 0, 0, P, R | T, 0, "\x1b[0;;229u"); /* spec form, unknown key */
    KEV(XKB_KEY_a, "", 0, 'a', 'A', 30, RL, R | T | E, 0, "\x1b[97;1:3u");
    KEV(XKB_KEY_c, "\x03", C, 'c', 'C', 46, P, R | T, 0, "\x1b[99;5u");
    KEV(XKB_KEY_a, "a", 0, 'a', 'A', 30, P, T, 0, "a");                   /* T without R: undefined by spec; text */
    /* every flag combination on a set of keys: never overflows, never emits C0 inside CSI u */
    static const uint32_t keys[] = { XKB_KEY_a, XKB_KEY_Return, XKB_KEY_Escape, XKB_KEY_Up, XKB_KEY_F3,
                                     XKB_KEY_KP_5, XKB_KEY_Shift_L, XKB_KEY_F35, XKB_KEY_XF86AudioMute, 0x10ffff };
    for (unsigned fl = 0; fl < 32; fl++)
        for (unsigned k = 0; k < sizeof keys / sizeof *keys; k++)
            for (unsigned m = 0; m < 256; m += 5)
                for (unsigned a = 1; a <= 3; a++)
                    for (size_t cap = 0; cap <= 40; cap += 8) {
                        aer_key_event e = { keys[k], "\xc3\xa5", 2, m, 0x10ffff, 0x10fffe, 255, (uint8_t)a };
                        char o[48];
                        size_t n = aer_key_encode_event(&e, 0, fl, 0, o, cap);
                        if (n > cap) { fprintf(stderr, "kitty sweep overflow\n"); failures++; }
                        if (n > 2 && o[0] == 0x1b && o[1] == '[')
                            for (size_t i = 2; i < n; i++)
                                if ((unsigned char)o[i] < 0x20) { fprintf(stderr, "kitty sweep C0\n"); failures++; break; }
                    }
    /* modifyOtherKeys */
    KEV(XKB_KEY_a, "\x01", C, 'a', 'A', 30, P, 0, 1, "\x01");               /* level 1: ctrl+a keeps ^A */
    KEV(XKB_KEY_A, "\x01", C | S, 'a', 'A', 30, P, 0, 1, "\x1b[27;6;65~");
    KEV(XKB_KEY_1, "1", C, '1', '!', 2, P, 0, 1, "\x1b[27;5;49~");
    KEV(XKB_KEY_Return, "\r", C, 0, 0, 28, P, 0, 1, "\x1b[27;5;13~");
    KEV(XKB_KEY_a, "a", AL, 'a', 'A', 30, P, 0, 1, "\x1b" "a");             /* level 1: alt stays ESC-prefix */
    KEV(XKB_KEY_a, "a", AL, 'a', 'A', 30, P, 0, 2, "\x1b[27;3;97~");
    KEV(XKB_KEY_a, "\x01", C, 'a', 'A', 30, P, 0, 2, "\x1b[27;5;97~");
    KEV(XKB_KEY_A, "A", S, 'a', 'A', 30, P, 0, 2, "A");                     /* shift alone types */
    KEV(XKB_KEY_Up, "", C, 0, 0, 103, P, 0, 2, "\x1b[1;5A");
    KEV(XKB_KEY_a, "", C, 'a', 'A', 30, RL, 0, 2, "");
    /* PC-101 base layout table */
    if (aer_key_pc101(30) != 'a' || aer_key_pc101(2) != '1' || aer_key_pc101(43) != '\\' || aer_key_pc101(57) != ' ' ||
        aer_key_pc101(28) != 0 || aer_key_pc101(0xffffffffu) != 0) { fprintf(stderr, "pc101\n"); failures++; }
}

int main(void)
{
    test_kitty();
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
    test_mouse();
    if (failures) { fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    puts("input: all tests passed");
    return 0;
}
