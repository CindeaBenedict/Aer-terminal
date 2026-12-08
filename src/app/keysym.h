/* Key symbols: the X11/XKB keysym values (a protocol constant set, so Wayland keysyms pass
 * through unchanged), defined in-tree so the shared code needs no xkbcommon (macOS has none).
 * Text keys are their Latin-1 code point, or 0x01000000 + code point beyond Latin-1.
 * tests/app/test_keysym.c checks every value and name against xkbcommon on Linux. */
#ifndef AER_KEYSYM_H
#define AER_KEYSYM_H
#include <stdbool.h>
#include <stdint.h>

#define AER_KS_NoSymbol 0x0000u
#define AER_KS_space 0x0020u
#define AER_KS_at 0x0040u
#define AER_KS_dollar 0x0024u
#define AER_KS_parenright 0x0029u
#define AER_KS_plus 0x002bu
#define AER_KS_equal 0x003du
#define AER_KS_asciicircum 0x005eu
#define AER_KS_underscore 0x005fu
#define AER_KS_0 0x0030u
#define AER_KS_1 0x0031u
#define AER_KS_2 0x0032u
#define AER_KS_A 0x0041u
#define AER_KS_C 0x0043u
#define AER_KS_F 0x0046u
#define AER_KS_G 0x0047u
#define AER_KS_H 0x0048u
#define AER_KS_I 0x0049u
#define AER_KS_L 0x004cu
#define AER_KS_M 0x004du
#define AER_KS_V 0x0056u
#define AER_KS_Y 0x0059u
#define AER_KS_a 0x0061u
#define AER_KS_b 0x0062u
#define AER_KS_c 0x0063u
#define AER_KS_d 0x0064u
#define AER_KS_e 0x0065u
#define AER_KS_f 0x0066u
#define AER_KS_g 0x0067u
#define AER_KS_h 0x0068u
#define AER_KS_i 0x0069u
#define AER_KS_j 0x006au
#define AER_KS_k 0x006bu
#define AER_KS_l 0x006cu
#define AER_KS_q 0x0071u
#define AER_KS_u 0x0075u
#define AER_KS_v 0x0076u
#define AER_KS_w 0x0077u
#define AER_KS_y 0x0079u
#define AER_KS_aring 0x00e5u
#define AER_KS_eacute 0x00e9u
#define AER_KS_ISO_Level3_Shift 0xfe03u
#define AER_KS_ISO_Level5_Shift 0xfe11u
#define AER_KS_ISO_Left_Tab 0xfe20u
#define AER_KS_BackSpace 0xff08u
#define AER_KS_Tab 0xff09u
#define AER_KS_Return 0xff0du
#define AER_KS_Pause 0xff13u
#define AER_KS_Scroll_Lock 0xff14u
#define AER_KS_Escape 0xff1bu
#define AER_KS_Home 0xff50u
#define AER_KS_Left 0xff51u
#define AER_KS_Up 0xff52u
#define AER_KS_Right 0xff53u
#define AER_KS_Down 0xff54u
#define AER_KS_Page_Up 0xff55u
#define AER_KS_Page_Down 0xff56u
#define AER_KS_End 0xff57u
#define AER_KS_Print 0xff61u
#define AER_KS_Insert 0xff63u
#define AER_KS_Menu 0xff67u
#define AER_KS_Num_Lock 0xff7fu
#define AER_KS_KP_Enter 0xff8du
#define AER_KS_KP_Home 0xff95u
#define AER_KS_KP_Left 0xff96u
#define AER_KS_KP_Up 0xff97u
#define AER_KS_KP_Right 0xff98u
#define AER_KS_KP_Down 0xff99u
#define AER_KS_KP_Page_Up 0xff9au
#define AER_KS_KP_Page_Down 0xff9bu
#define AER_KS_KP_End 0xff9cu
#define AER_KS_KP_Begin 0xff9du
#define AER_KS_KP_Insert 0xff9eu
#define AER_KS_KP_Delete 0xff9fu
#define AER_KS_KP_Multiply 0xffaau
#define AER_KS_KP_Add 0xffabu
#define AER_KS_KP_Separator 0xffacu
#define AER_KS_KP_Subtract 0xffadu
#define AER_KS_KP_Decimal 0xffaeu
#define AER_KS_KP_Divide 0xffafu
#define AER_KS_KP_0 0xffb0u
#define AER_KS_KP_1 0xffb1u
#define AER_KS_KP_2 0xffb2u
#define AER_KS_KP_3 0xffb3u
#define AER_KS_KP_4 0xffb4u
#define AER_KS_KP_5 0xffb5u
#define AER_KS_KP_6 0xffb6u
#define AER_KS_KP_7 0xffb7u
#define AER_KS_KP_8 0xffb8u
#define AER_KS_KP_9 0xffb9u
#define AER_KS_KP_Equal 0xffbdu
#define AER_KS_F1 0xffbeu
#define AER_KS_F2 0xffbfu
#define AER_KS_F3 0xffc0u
#define AER_KS_F4 0xffc1u
#define AER_KS_F5 0xffc2u
#define AER_KS_F6 0xffc3u
#define AER_KS_F7 0xffc4u
#define AER_KS_F8 0xffc5u
#define AER_KS_F9 0xffc6u
#define AER_KS_F10 0xffc7u
#define AER_KS_F11 0xffc8u
#define AER_KS_F12 0xffc9u
#define AER_KS_F13 0xffcau
#define AER_KS_F35 0xffe0u
#define AER_KS_Shift_L 0xffe1u
#define AER_KS_Shift_R 0xffe2u
#define AER_KS_Control_L 0xffe3u
#define AER_KS_Control_R 0xffe4u
#define AER_KS_Caps_Lock 0xffe5u
#define AER_KS_Meta_L 0xffe7u
#define AER_KS_Meta_R 0xffe8u
#define AER_KS_Alt_L 0xffe9u
#define AER_KS_Alt_R 0xffeau
#define AER_KS_Super_L 0xffebu
#define AER_KS_Super_R 0xffecu
#define AER_KS_Hyper_L 0xffedu
#define AER_KS_Hyper_R 0xffeeu
#define AER_KS_Delete 0xffffu
#define AER_KS_XF86AudioLowerVolume 0x1008ff11u
#define AER_KS_XF86AudioMute 0x1008ff12u
#define AER_KS_XF86AudioRaiseVolume 0x1008ff13u
#define AER_KS_XF86AudioPlay 0x1008ff14u
#define AER_KS_XF86AudioStop 0x1008ff15u
#define AER_KS_XF86AudioPrev 0x1008ff16u
#define AER_KS_XF86AudioNext 0x1008ff17u
#define AER_KS_XF86AudioRecord 0x1008ff1cu
#define AER_KS_XF86AudioPause 0x1008ff31u
#define AER_KS_XF86AudioRewind 0x1008ff3eu
#define AER_KS_XF86AudioForward 0x1008ff97u

/* Keysym for a key name as used in the config ("Page_Up", "F5", "comma", "a", "é", "U20AC").
 * ci: ignore case, preferring the lower-case letter. AER_KS_NoSymbol if unknown. */
uint32_t aer_keysym_from_name(const char *name, bool ci);
/* Lower-case form of a Latin-1 or Unicode keysym (others unchanged). */
uint32_t aer_keysym_to_lower(uint32_t ks);
/* Code point a keysym types (text keys, BackSpace/Tab/Return/Escape/Delete, keypad digits and
 * operators), 0 if none. */
uint32_t aer_keysym_to_utf32(uint32_t ks);
/* Keysym that types code point cp (inverse of the above for text). */
static inline uint32_t aer_keysym_from_utf32(uint32_t cp)
{
    return (cp >= 0x20 && cp < 0x7f) || (cp >= 0xa0 && cp <= 0xff) ? cp : cp ? 0x01000000u | cp : 0;
}

#endif
