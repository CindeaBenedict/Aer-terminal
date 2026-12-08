#include "keysym.h"

#include <string.h>
#include <strings.h>

/* X11 names of the printable ASCII characters 0x20..0x7e (letters and digits name themselves). */
static const char *const ascii_names[95] = {
    "space", "exclam", "quotedbl", "numbersign", "dollar", "percent", "ampersand", "apostrophe",
    "parenleft", "parenright", "asterisk", "plus", "comma", "minus", "period", "slash",
    NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL,
    "colon", "semicolon", "less", "equal", "greater", "question", "at",
    NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL,
    NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL,
    "bracketleft", "backslash", "bracketright", "asciicircum", "underscore", "grave",
    NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL,
    NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL,
    "braceleft", "bar", "braceright", "asciitilde",
};

/* X11 names of Latin-1 0xa0..0xff. */
static const char *const latin1_names[96] = {
    "nobreakspace", "exclamdown", "cent", "sterling", "currency", "yen", "brokenbar", "section",
    "diaeresis", "copyright", "ordfeminine", "guillemetleft", "notsign", "hyphen", "registered",
    "macron", "degree", "plusminus", "twosuperior", "threesuperior", "acute", "mu", "paragraph",
    "periodcentered", "cedilla", "onesuperior", "ordmasculine", "guillemetright", "onequarter",
    "onehalf", "threequarters", "questiondown", "Agrave", "Aacute", "Acircumflex", "Atilde",
    "Adiaeresis", "Aring", "AE", "Ccedilla", "Egrave", "Eacute", "Ecircumflex", "Ediaeresis",
    "Igrave", "Iacute", "Icircumflex", "Idiaeresis", "ETH", "Ntilde", "Ograve", "Oacute",
    "Ocircumflex", "Otilde", "Odiaeresis", "multiply", "Oslash", "Ugrave", "Uacute", "Ucircumflex",
    "Udiaeresis", "Yacute", "THORN", "ssharp", "agrave", "aacute", "acircumflex", "atilde",
    "adiaeresis", "aring", "ae", "ccedilla", "egrave", "eacute", "ecircumflex", "ediaeresis",
    "igrave", "iacute", "icircumflex", "idiaeresis", "eth", "ntilde", "ograve", "oacute",
    "ocircumflex", "otilde", "odiaeresis", "division", "oslash", "ugrave", "uacute", "ucircumflex",
    "udiaeresis", "yacute", "thorn", "ydiaeresis",
};

static const struct { const char *name; uint32_t ks; } named[] = {
    { "BackSpace", AER_KS_BackSpace }, { "Tab", AER_KS_Tab }, { "Return", AER_KS_Return },
    { "Pause", AER_KS_Pause }, { "Scroll_Lock", AER_KS_Scroll_Lock }, { "Escape", AER_KS_Escape },
    { "Home", AER_KS_Home }, { "Left", AER_KS_Left }, { "Up", AER_KS_Up }, { "Right", AER_KS_Right },
    { "Down", AER_KS_Down }, { "Page_Up", AER_KS_Page_Up }, { "Prior", AER_KS_Page_Up },
    { "Page_Down", AER_KS_Page_Down }, { "Next", AER_KS_Page_Down }, { "End", AER_KS_End },
    { "Begin", 0xff58u }, { "Print", AER_KS_Print }, { "Insert", AER_KS_Insert }, { "Menu", AER_KS_Menu },
    { "Num_Lock", AER_KS_Num_Lock }, { "Delete", AER_KS_Delete }, { "ISO_Left_Tab", AER_KS_ISO_Left_Tab },
    { "ISO_Level3_Shift", AER_KS_ISO_Level3_Shift }, { "ISO_Level5_Shift", AER_KS_ISO_Level5_Shift },
    { "KP_Enter", AER_KS_KP_Enter }, { "KP_Home", AER_KS_KP_Home }, { "KP_Left", AER_KS_KP_Left },
    { "KP_Up", AER_KS_KP_Up }, { "KP_Right", AER_KS_KP_Right }, { "KP_Down", AER_KS_KP_Down },
    { "KP_Page_Up", AER_KS_KP_Page_Up }, { "KP_Prior", AER_KS_KP_Page_Up },
    { "KP_Page_Down", AER_KS_KP_Page_Down }, { "KP_Next", AER_KS_KP_Page_Down }, { "KP_End", AER_KS_KP_End },
    { "KP_Begin", AER_KS_KP_Begin }, { "KP_Insert", AER_KS_KP_Insert }, { "KP_Delete", AER_KS_KP_Delete },
    { "KP_Multiply", AER_KS_KP_Multiply }, { "KP_Add", AER_KS_KP_Add }, { "KP_Separator", AER_KS_KP_Separator },
    { "KP_Subtract", AER_KS_KP_Subtract }, { "KP_Decimal", AER_KS_KP_Decimal }, { "KP_Divide", AER_KS_KP_Divide },
    { "KP_Equal", AER_KS_KP_Equal },
    { "Shift_L", AER_KS_Shift_L }, { "Shift_R", AER_KS_Shift_R }, { "Control_L", AER_KS_Control_L },
    { "Control_R", AER_KS_Control_R }, { "Caps_Lock", AER_KS_Caps_Lock }, { "Meta_L", AER_KS_Meta_L },
    { "Meta_R", AER_KS_Meta_R }, { "Alt_L", AER_KS_Alt_L }, { "Alt_R", AER_KS_Alt_R },
    { "Super_L", AER_KS_Super_L }, { "Super_R", AER_KS_Super_R }, { "Hyper_L", AER_KS_Hyper_L },
    { "Hyper_R", AER_KS_Hyper_R },
    { "XF86AudioLowerVolume", AER_KS_XF86AudioLowerVolume }, { "XF86AudioMute", AER_KS_XF86AudioMute },
    { "XF86AudioRaiseVolume", AER_KS_XF86AudioRaiseVolume }, { "XF86AudioPlay", AER_KS_XF86AudioPlay },
    { "XF86AudioStop", AER_KS_XF86AudioStop }, { "XF86AudioPrev", AER_KS_XF86AudioPrev },
    { "XF86AudioNext", AER_KS_XF86AudioNext }, { "XF86AudioRecord", AER_KS_XF86AudioRecord },
    { "XF86AudioPause", AER_KS_XF86AudioPause }, { "XF86AudioRewind", AER_KS_XF86AudioRewind },
    { "XF86AudioForward", AER_KS_XF86AudioForward },
    /* older spellings of Latin-1 names */
    { "guillemotleft", 0xabu }, { "guillemotright", 0xbbu }, { "masculine", 0xbau }, { "Ooblique", 0xd8u },
    { "Eth", 0xd0u }, { "Thorn", 0xdeu }, { "ooblique", 0xf8u },
};

static int cmp(const char *a, const char *b, bool ci) { return ci ? strcasecmp(a, b) : strcmp(a, b); }

/* Parse "F<n>" / "KP_<d>" / "U<hex>" style numbers: decimal or hex digits only, bounded. */
static bool number(const char *s, unsigned base, uint32_t max, uint32_t *out)
{
    uint32_t v = 0;
    if (!*s) return false;
    for (; *s; s++) {
        unsigned d;
        if (*s >= '0' && *s <= '9') d = (unsigned)(*s - '0');
        else if (base == 16 && *s >= 'a' && *s <= 'f') d = (unsigned)(*s - 'a' + 10);
        else if (base == 16 && *s >= 'A' && *s <= 'F') d = (unsigned)(*s - 'A' + 10);
        else return false;
        v = v * base + d;
        if (v > max) return false;
    }
    *out = v;
    return true;
}

uint32_t aer_keysym_from_name(const char *name, bool ci)
{
    size_t n = strlen(name);
    if (!n) return AER_KS_NoSymbol;
    if (n == 1 && (unsigned char)name[0] >= 0x20 && (unsigned char)name[0] < 0x7f) {
        uint32_t c = (unsigned char)name[0];
        if (ci && c >= 'A' && c <= 'Z') c += 32; /* prefer the lower-case letter */
        return c;
    }
    for (int i = 0; i < 95; i++)
        if (ascii_names[i] && !cmp(name, ascii_names[i], ci)) return (uint32_t)(0x20 + i);
    /* Ignoring case, "Aacute" and "aacute" both match: prefer the lower-case keysym. */
    uint32_t hit = AER_KS_NoSymbol;
    for (int i = 0; i < 96; i++)
        if (!cmp(name, latin1_names[i], ci)) {
            hit = (uint32_t)(0xa0 + i);
            if (aer_keysym_to_lower(hit) == hit) return hit;
        }
    for (size_t i = 0; i < sizeof named / sizeof named[0]; i++)
        if (!cmp(name, named[i].name, ci)) {
            if (!hit || aer_keysym_to_lower(named[i].ks) == named[i].ks) hit = named[i].ks;
            if (aer_keysym_to_lower(hit) == hit) return hit;
        }
    if (hit) return hit;
    uint32_t v;
    if ((name[0] == 'F' || (ci && name[0] == 'f')) && name[1] != '0' && number(name + 1, 10, 35, &v) && v >= 1)
        return AER_KS_F1 + v - 1;
    if (!strncmp(name, "KP_", 3) || (ci && !strncasecmp(name, "KP_", 3)))
        if (name[3] >= '0' && name[3] <= '9' && !name[4]) return AER_KS_KP_0 + (uint32_t)(name[3] - '0');
    if ((name[0] == 'U' || (ci && name[0] == 'u')) && n >= 5 && n <= 7 && number(name + 1, 16, 0x10ffff, &v) && v >= 0x100)
        return 0x01000000u | v;
    /* One UTF-8 character names itself (e.g. "é"). */
    uint32_t cp = 0;
    unsigned c0 = (unsigned char)name[0];
    size_t len = c0 >= 0xf0 ? 4 : c0 >= 0xe0 ? 3 : c0 >= 0xc2 ? 2 : 0;
    if (len && len == n) {
        cp = c0 & (0x3fu >> (len - 1));
        for (size_t i = 1; i < len; i++) {
            unsigned c = (unsigned char)name[i];
            if ((c & 0xc0) != 0x80) return AER_KS_NoSymbol;
            cp = cp << 6 | (c & 0x3f);
        }
        if (cp >= 0x80 && cp <= 0x10ffff && !(cp >= 0xd800 && cp <= 0xdfff)) return aer_keysym_from_utf32(cp);
    }
    return AER_KS_NoSymbol;
}

uint32_t aer_keysym_to_lower(uint32_t ks)
{
    if (ks >= 'A' && ks <= 'Z') return ks + 32;
    if (ks >= 0xc0 && ks <= 0xde && ks != 0xd7) return ks + 32; /* Latin-1 capitals, not × */
    return ks;
}

uint32_t aer_keysym_to_utf32(uint32_t ks)
{
    if ((ks >= 0x20 && ks < 0x7f) || (ks >= 0xa0 && ks <= 0xff)) return ks;
    if (ks >= 0x01000100u && ks <= 0x0110ffffu) return ks & 0x00ffffffu;
    switch (ks) {
    case AER_KS_BackSpace: return 8;
    case AER_KS_Tab: return 9;
    case AER_KS_Return: case AER_KS_KP_Enter: return 13;
    case AER_KS_Escape: return 27;
    case AER_KS_Delete: return 127;
    case AER_KS_KP_Multiply: return '*';
    case AER_KS_KP_Add: return '+';
    case AER_KS_KP_Separator: return ',';
    case AER_KS_KP_Subtract: return '-';
    case AER_KS_KP_Decimal: return '.';
    case AER_KS_KP_Divide: return '/';
    case AER_KS_KP_Equal: return '=';
    default: break;
    }
    if (ks >= AER_KS_KP_0 && ks <= AER_KS_KP_9) return '0' + (ks - AER_KS_KP_0);
    return 0;
}
