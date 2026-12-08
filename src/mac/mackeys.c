#include "mackeys.h"

#include "aer/key.h"
#include "keysym.h"

/* Index: kVK_* value (0x00..0x7f). Values: evdev KEY_* (linux/input-event-codes.h). */
static const uint8_t evdev[128] = {
    [0x00] = 30,  /* A */        [0x01] = 31,  /* S */        [0x02] = 32,  /* D */
    [0x03] = 33,  /* F */        [0x04] = 35,  /* H */        [0x05] = 34,  /* G */
    [0x06] = 44,  /* Z */        [0x07] = 45,  /* X */        [0x08] = 46,  /* C */
    [0x09] = 47,  /* V */        [0x0a] = 86,  /* ISO § -> 102ND */ [0x0b] = 48, /* B */
    [0x0c] = 16,  /* Q */        [0x0d] = 17,  /* W */        [0x0e] = 18,  /* E */
    [0x0f] = 19,  /* R */        [0x10] = 21,  /* Y */        [0x11] = 20,  /* T */
    [0x12] = 2,   /* 1 */        [0x13] = 3,   /* 2 */        [0x14] = 4,   /* 3 */
    [0x15] = 5,   /* 4 */        [0x16] = 7,   /* 6 */        [0x17] = 6,   /* 5 */
    [0x18] = 13,  /* = */        [0x19] = 10,  /* 9 */        [0x1a] = 8,   /* 7 */
    [0x1b] = 12,  /* - */        [0x1c] = 9,   /* 8 */        [0x1d] = 11,  /* 0 */
    [0x1e] = 27,  /* ] */        [0x1f] = 24,  /* O */        [0x20] = 22,  /* U */
    [0x21] = 26,  /* [ */        [0x22] = 23,  /* I */        [0x23] = 25,  /* P */
    [0x24] = 28,  /* Return */   [0x25] = 38,  /* L */        [0x26] = 36,  /* J */
    [0x27] = 40,  /* ' */        [0x28] = 37,  /* K */        [0x29] = 39,  /* ; */
    [0x2a] = 43,  /* \ */        [0x2b] = 51,  /* , */        [0x2c] = 53,  /* / */
    [0x2d] = 49,  /* N */        [0x2e] = 50,  /* M */        [0x2f] = 52,  /* . */
    [0x30] = 15,  /* Tab */      [0x31] = 57,  /* Space */    [0x32] = 41,  /* ` */
    [0x33] = 14,  /* Delete (backspace) */ [0x35] = 1, /* Escape */
    [0x36] = 126, /* right Command -> RIGHTMETA */ [0x37] = 125, /* Command -> LEFTMETA */
    [0x38] = 42,  /* Shift */    [0x39] = 58,  /* CapsLock */ [0x3a] = 56,  /* Option -> LEFTALT */
    [0x3b] = 29,  /* Control */  [0x3c] = 54,  /* right Shift */ [0x3d] = 100, /* right Option */
    [0x3e] = 97,  /* right Control */
    [0x40] = 187, /* F17 */      [0x41] = 83,  /* keypad . */ [0x43] = 55,  /* keypad * */
    [0x45] = 78,  /* keypad + */ [0x47] = 69,  /* keypad Clear -> NUMLOCK (same position) */
    [0x48] = 115, /* volume up */ [0x49] = 114, /* volume down */ [0x4a] = 113, /* mute */
    [0x4b] = 98,  /* keypad / */ [0x4c] = 96,  /* keypad Enter */ [0x4e] = 74, /* keypad - */
    [0x4f] = 188, /* F18 */      [0x50] = 189, /* F19 */      [0x51] = 117, /* keypad = */
    [0x52] = 82,  /* keypad 0 */ [0x53] = 79,  /* keypad 1 */ [0x54] = 80,  /* keypad 2 */
    [0x55] = 81,  /* keypad 3 */ [0x56] = 75,  /* keypad 4 */ [0x57] = 76,  /* keypad 5 */
    [0x58] = 77,  /* keypad 6 */ [0x59] = 71,  /* keypad 7 */ [0x5a] = 190, /* F20 */
    [0x5b] = 72,  /* keypad 8 */ [0x5c] = 73,  /* keypad 9 */ [0x5d] = 124, /* JIS ¥ -> YEN */
    [0x5e] = 89,  /* JIS _ -> RO */ [0x5f] = 121, /* JIS keypad , -> KPCOMMA */
    [0x60] = 63,  /* F5 */       [0x61] = 64,  /* F6 */       [0x62] = 65,  /* F7 */
    [0x63] = 61,  /* F3 */       [0x64] = 66,  /* F8 */       [0x65] = 67,  /* F9 */
    [0x66] = 94,  /* JIS Eisu -> MUHENKAN */ [0x67] = 87, /* F11 */ [0x68] = 92, /* JIS Kana -> HENKAN */
    [0x69] = 183, /* F13 */      [0x6a] = 186, /* F16 */      [0x6b] = 184, /* F14 */
    [0x6d] = 68,  /* F10 */      [0x6e] = 127, /* context menu -> COMPOSE */ [0x6f] = 88, /* F12 */
    [0x71] = 185, /* F15 */      [0x72] = 110, /* Help -> INSERT (same position) */
    [0x73] = 102, /* Home */     [0x74] = 104, /* Page Up */  [0x75] = 111, /* forward Delete */
    [0x76] = 62,  /* F4 */       [0x77] = 107, /* End */      [0x78] = 60,  /* F2 */
    [0x79] = 109, /* Page Down */ [0x7a] = 59, /* F1 */       [0x7b] = 105, /* Left */
    [0x7c] = 106, /* Right */    [0x7d] = 108, /* Down */     [0x7e] = 103, /* Up */
};

uint32_t aer_mac_evdev(uint16_t kvk)
{
    if (kvk == 0x3f) return 464; /* Fn: KEY_FN, beyond the 8-bit table */
    return kvk < 128 ? evdev[kvk] : 0;
}

uint32_t aer_mac_keysym(uint16_t kvk)
{
    switch (kvk) {
    case 0x24: return AER_KS_Return;
    case 0x30: return AER_KS_Tab;
    case 0x33: return AER_KS_BackSpace;
    case 0x35: return AER_KS_Escape;
    case 0x36: return AER_KS_Super_R;
    case 0x37: return AER_KS_Super_L;
    case 0x38: return AER_KS_Shift_L;
    case 0x39: return AER_KS_Caps_Lock;
    case 0x3a: return AER_KS_Alt_L;
    case 0x3b: return AER_KS_Control_L;
    case 0x3c: return AER_KS_Shift_R;
    case 0x3d: return AER_KS_Alt_R;
    case 0x3e: return AER_KS_Control_R;
    case 0x41: return AER_KS_KP_Decimal;
    case 0x43: return AER_KS_KP_Multiply;
    case 0x45: return AER_KS_KP_Add;
    case 0x47: return AER_KS_Num_Lock; /* Clear sits where Num Lock is */
    case 0x48: return AER_KS_XF86AudioRaiseVolume;
    case 0x49: return AER_KS_XF86AudioLowerVolume;
    case 0x4a: return AER_KS_XF86AudioMute;
    case 0x4b: return AER_KS_KP_Divide;
    case 0x4c: return AER_KS_KP_Enter;
    case 0x4e: return AER_KS_KP_Subtract;
    case 0x51: return AER_KS_KP_Equal;
    case 0x52: return AER_KS_KP_0;
    case 0x53: return AER_KS_KP_1;
    case 0x54: return AER_KS_KP_2;
    case 0x55: return AER_KS_KP_3;
    case 0x56: return AER_KS_KP_4;
    case 0x57: return AER_KS_KP_5;
    case 0x58: return AER_KS_KP_6;
    case 0x59: return AER_KS_KP_7;
    case 0x5b: return AER_KS_KP_8;
    case 0x5c: return AER_KS_KP_9;
    case 0x5f: return AER_KS_KP_Separator;
    case 0x6e: return AER_KS_Menu;
    case 0x72: return AER_KS_Insert; /* Help */
    case 0x73: return AER_KS_Home;
    case 0x74: return AER_KS_Page_Up;
    case 0x75: return AER_KS_Delete;
    case 0x77: return AER_KS_End;
    case 0x79: return AER_KS_Page_Down;
    case 0x7b: return AER_KS_Left;
    case 0x7c: return AER_KS_Right;
    case 0x7d: return AER_KS_Down;
    case 0x7e: return AER_KS_Up;
    case 0x7a: return AER_KS_F1;
    case 0x78: return AER_KS_F2;
    case 0x63: return AER_KS_F3;
    case 0x76: return AER_KS_F4;
    case 0x60: return AER_KS_F5;
    case 0x61: return AER_KS_F6;
    case 0x62: return AER_KS_F7;
    case 0x64: return AER_KS_F8;
    case 0x65: return AER_KS_F9;
    case 0x6d: return AER_KS_F10;
    case 0x67: return AER_KS_F11;
    case 0x6f: return AER_KS_F12;
    case 0x69: return AER_KS_F13;
    case 0x6b: return AER_KS_F13 + 1;
    case 0x71: return AER_KS_F13 + 2;
    case 0x6a: return AER_KS_F13 + 3;
    case 0x40: return AER_KS_F13 + 4;
    case 0x4f: return AER_KS_F13 + 5;
    case 0x50: return AER_KS_F13 + 6;
    case 0x5a: return AER_KS_F13 + 7;
    default: return 0;
    }
}

unsigned aer_mac_mods(uint64_t f)
{
    unsigned m = 0;
    if (f & AER_NS_SHIFT) m |= AER_MOD_SHIFT;
    if (f & AER_NS_CONTROL) m |= AER_MOD_CTRL;
    if (f & AER_NS_OPTION) m |= AER_MOD_ALT;
    if (f & AER_NS_COMMAND) m |= AER_MOD_SUPER;
    if (f & AER_NS_CAPS) m |= AER_MOD_CAPS_LOCK;
    return m;
}

uint32_t aer_mac_modifier_key(uint16_t kvk)
{
    switch (kvk) {
    case 0x38: case 0x3c: return AER_NS_SHIFT;
    case 0x3b: case 0x3e: return AER_NS_CONTROL;
    case 0x3a: case 0x3d: return AER_NS_OPTION;
    case 0x36: case 0x37: return AER_NS_COMMAND;
    case 0x39: return AER_NS_CAPS;
    case 0x3f: return AER_NS_FUNCTION;
    default: return 0;
    }
}

int aer_mac_modifier_down(uint16_t kvk, uint64_t f)
{
    /* NX_DEVICE{L,R}{CTL,SHIFT,CMD,ALT}KEYMASK from IOKit/hidsystem/IOLLEvent.h. */
    switch (kvk) {
    case 0x3b: return (f & 0x0001u) != 0;     /* left Control */
    case 0x38: return (f & 0x0002u) != 0;     /* left Shift */
    case 0x3c: return (f & 0x0004u) != 0;     /* right Shift */
    case 0x37: return (f & 0x0008u) != 0;     /* left Command */
    case 0x36: return (f & 0x0010u) != 0;     /* right Command */
    case 0x3a: return (f & 0x0020u) != 0;     /* left Option */
    case 0x3d: return (f & 0x0040u) != 0;     /* right Option */
    case 0x3e: return (f & 0x2000u) != 0;     /* right Control */
    case 0x39: return (f & AER_NS_CAPS) != 0; /* toggle state */
    case 0x3f: return (f & AER_NS_FUNCTION) != 0;
    default: return -1;
    }
}
