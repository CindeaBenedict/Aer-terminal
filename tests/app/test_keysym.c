/* keysym.c against xkbcommon (Linux only): every constant, every name, case folding and text. */
#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include <xkbcommon/xkbcommon.h>

#include "keysym.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fprintf(stderr, "%s:%d: ", __FILE__, __LINE__); fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); fails++; } } while (0)

static void name_ok(const char *name)
{
    uint32_t want = xkb_keysym_from_name(name, XKB_KEYSYM_NO_FLAGS);
    CHECK(aer_keysym_from_name(name, false) == want, "from_name(%s) = %#x, xkb %#x", name, aer_keysym_from_name(name, false), want);
    char v[64];
    for (int k = 0; k < 2; k++) {
        size_t i = 0;
        for (; name[i] && i < sizeof v - 1; i++) v[i] = (char)(k ? toupper((unsigned char)name[i]) : tolower((unsigned char)name[i]));
        v[i] = 0;
        uint32_t w = xkb_keysym_from_name(v, XKB_KEYSYM_CASE_INSENSITIVE);
        CHECK(aer_keysym_from_name(v, true) == w, "ci from_name(%s) = %#x, xkb %#x", v, aer_keysym_from_name(v, true), w);
    }
}

int main(void)
{
#define P(n) CHECK(AER_KS_##n == XKB_KEY_##n, "AER_KS_%s = %#x, xkb %#x", #n, (unsigned)AER_KS_##n, (unsigned)XKB_KEY_##n);
    P(NoSymbol)
    P(space)
    P(at)
    P(dollar)
    P(parenright)
    P(plus)
    P(equal)
    P(asciicircum)
    P(underscore)
    P(0)
    P(1)
    P(2)
    P(A)
    P(C)
    P(F)
    P(G)
    P(H)
    P(I)
    P(L)
    P(M)
    P(V)
    P(Y)
    P(a)
    P(b)
    P(c)
    P(d)
    P(e)
    P(f)
    P(g)
    P(h)
    P(i)
    P(j)
    P(k)
    P(l)
    P(q)
    P(u)
    P(v)
    P(w)
    P(y)
    P(aring)
    P(eacute)
    P(ISO_Level3_Shift)
    P(ISO_Level5_Shift)
    P(ISO_Left_Tab)
    P(BackSpace)
    P(Tab)
    P(Return)
    P(Pause)
    P(Scroll_Lock)
    P(Escape)
    P(Home)
    P(Left)
    P(Up)
    P(Right)
    P(Down)
    P(Page_Up)
    P(Page_Down)
    P(End)
    P(Print)
    P(Insert)
    P(Menu)
    P(Num_Lock)
    P(KP_Enter)
    P(KP_Home)
    P(KP_Left)
    P(KP_Up)
    P(KP_Right)
    P(KP_Down)
    P(KP_Page_Up)
    P(KP_Page_Down)
    P(KP_End)
    P(KP_Begin)
    P(KP_Insert)
    P(KP_Delete)
    P(KP_Multiply)
    P(KP_Add)
    P(KP_Separator)
    P(KP_Subtract)
    P(KP_Decimal)
    P(KP_Divide)
    P(KP_0)
    P(KP_1)
    P(KP_2)
    P(KP_3)
    P(KP_4)
    P(KP_5)
    P(KP_6)
    P(KP_7)
    P(KP_8)
    P(KP_9)
    P(KP_Equal)
    P(F1)
    P(F2)
    P(F3)
    P(F4)
    P(F5)
    P(F6)
    P(F7)
    P(F8)
    P(F9)
    P(F10)
    P(F11)
    P(F12)
    P(F13)
    P(F35)
    P(Shift_L)
    P(Shift_R)
    P(Control_L)
    P(Control_R)
    P(Caps_Lock)
    P(Meta_L)
    P(Meta_R)
    P(Alt_L)
    P(Alt_R)
    P(Super_L)
    P(Super_R)
    P(Hyper_L)
    P(Hyper_R)
    P(Delete)
    P(XF86AudioLowerVolume)
    P(XF86AudioMute)
    P(XF86AudioRaiseVolume)
    P(XF86AudioPlay)
    P(XF86AudioStop)
    P(XF86AudioPrev)
    P(XF86AudioNext)
    P(XF86AudioRecord)
    P(XF86AudioPause)
    P(XF86AudioRewind)
    P(XF86AudioForward)
#undef P
    static const uint32_t named[] = {
#define P(n) AER_KS_##n,
    P(NoSymbol)
    P(space)
    P(at)
    P(dollar)
    P(parenright)
    P(plus)
    P(equal)
    P(asciicircum)
    P(underscore)
    P(0)
    P(1)
    P(2)
    P(A)
    P(C)
    P(F)
    P(G)
    P(H)
    P(I)
    P(L)
    P(M)
    P(V)
    P(Y)
    P(a)
    P(b)
    P(c)
    P(d)
    P(e)
    P(f)
    P(g)
    P(h)
    P(i)
    P(j)
    P(k)
    P(l)
    P(q)
    P(u)
    P(v)
    P(w)
    P(y)
    P(aring)
    P(eacute)
    P(ISO_Level3_Shift)
    P(ISO_Level5_Shift)
    P(ISO_Left_Tab)
    P(BackSpace)
    P(Tab)
    P(Return)
    P(Pause)
    P(Scroll_Lock)
    P(Escape)
    P(Home)
    P(Left)
    P(Up)
    P(Right)
    P(Down)
    P(Page_Up)
    P(Page_Down)
    P(End)
    P(Print)
    P(Insert)
    P(Menu)
    P(Num_Lock)
    P(KP_Enter)
    P(KP_Home)
    P(KP_Left)
    P(KP_Up)
    P(KP_Right)
    P(KP_Down)
    P(KP_Page_Up)
    P(KP_Page_Down)
    P(KP_End)
    P(KP_Begin)
    P(KP_Insert)
    P(KP_Delete)
    P(KP_Multiply)
    P(KP_Add)
    P(KP_Separator)
    P(KP_Subtract)
    P(KP_Decimal)
    P(KP_Divide)
    P(KP_0)
    P(KP_1)
    P(KP_2)
    P(KP_3)
    P(KP_4)
    P(KP_5)
    P(KP_6)
    P(KP_7)
    P(KP_8)
    P(KP_9)
    P(KP_Equal)
    P(F1)
    P(F2)
    P(F3)
    P(F4)
    P(F5)
    P(F6)
    P(F7)
    P(F8)
    P(F9)
    P(F10)
    P(F11)
    P(F12)
    P(F13)
    P(F35)
    P(Shift_L)
    P(Shift_R)
    P(Control_L)
    P(Control_R)
    P(Caps_Lock)
    P(Meta_L)
    P(Meta_R)
    P(Alt_L)
    P(Alt_R)
    P(Super_L)
    P(Super_R)
    P(Hyper_L)
    P(Hyper_R)
    P(Delete)
    P(XF86AudioLowerVolume)
    P(XF86AudioMute)
    P(XF86AudioRaiseVolume)
    P(XF86AudioPlay)
    P(XF86AudioStop)
    P(XF86AudioPrev)
    P(XF86AudioNext)
    P(XF86AudioRecord)
    P(XF86AudioPause)
    P(XF86AudioRewind)
    P(XF86AudioForward)
#undef P
    };
    char buf[64];
    /* Canonical names of every constant, printable ASCII and F1..F35 parse back. */
    for (size_t i = 1; i < sizeof named / sizeof named[0]; i++) {
        CHECK(xkb_keysym_get_name(named[i], buf, sizeof buf) > 0, "name of %#x", named[i]);
        name_ok(buf);
    }
    for (uint32_t ks = 0x20; ks < 0x7f; ks++) {
        xkb_keysym_get_name(ks, buf, sizeof buf);
        name_ok(buf);
    }
    for (uint32_t ks = 0xa0; ks <= 0xff; ks++) {
        xkb_keysym_get_name(ks, buf, sizeof buf);
        name_ok(buf);
    }
    for (int f = 1; f <= 35; f++) { snprintf(buf, sizeof buf, "F%d", f); name_ok(buf); }
    for (int d = 0; d <= 9; d++) { snprintf(buf, sizeof buf, "KP_%d", d); name_ok(buf); }
    static const char *const aliases[] = { "Prior", "Next", "KP_Prior", "KP_Next", "Begin", "U20AC", "U1F600", "U0100",
                                           "U10FFFF", "guillemotleft", "masculine", "Ooblique", "ooblique", "Eth", "Thorn", "F0", "F36", "F01", "nosuchkey", "U", "U110000", "KP_10" };
    for (size_t i = 0; i < sizeof aliases / sizeof aliases[0]; i++) name_ok(aliases[i]);
    CHECK(aer_keysym_from_name("", false) == 0, "empty");
    CHECK(aer_keysym_from_name("é", false) == 0xe9 && aer_keysym_from_name("€", false) == 0x10020ac, "utf-8 names");

    /* Case folding and text over Latin-1, Unicode keysyms and the named keys. */
    for (uint32_t ks = 0x20; ks <= 0xff; ks++) {
        CHECK(aer_keysym_to_lower(ks) == xkb_keysym_to_lower(ks), "to_lower(%#x) = %#x, xkb %#x", ks, aer_keysym_to_lower(ks), xkb_keysym_to_lower(ks));
        CHECK(aer_keysym_to_utf32(ks) == xkb_keysym_to_utf32(ks) || ks < 0x20 || (ks >= 0x7f && ks < 0xa0), "to_utf32(%#x)", ks);
        uint32_t cp = xkb_keysym_to_utf32(ks);
        if (cp) CHECK(aer_keysym_from_utf32(cp) == xkb_utf32_to_keysym(cp), "from_utf32(%#x)", cp);
    }
    for (uint32_t cp = 0x100; cp <= 0x10ffff; cp += 0x101) {
        if (cp >= 0xd800 && cp <= 0xdfff) continue;
        uint32_t ks = 0x01000000u | cp;
        CHECK(aer_keysym_to_utf32(ks) == xkb_keysym_to_utf32(ks), "to_utf32(%#x)", ks);
    }
    for (size_t i = 1; i < sizeof named / sizeof named[0]; i++) {
        uint32_t ks = named[i];
        CHECK(aer_keysym_to_utf32(ks) == xkb_keysym_to_utf32(ks), "to_utf32(%#x) = %#x, xkb %#x", ks, aer_keysym_to_utf32(ks), xkb_keysym_to_utf32(ks));
        CHECK(aer_keysym_to_lower(ks) == xkb_keysym_to_lower(ks), "to_lower(%#x)", ks);
    }
    if (fails) return 1;
    puts("keysym: ok");
    return 0;
}
