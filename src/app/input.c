#include "input.h"

#include <stdio.h>
#include <string.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include "aer/term.h"

static size_t put(char *out, size_t cap, const char *s, size_t n)
{
    if (n > cap) return 0;
    memcpy(out, s, n);
    return n;
}

/* ESC prefix (Alt) + s, all or nothing. */
static size_t put_alt(char *out, size_t cap, bool alt, const char *s, size_t n)
{
    size_t a = alt ? 1 : 0;
    if (n > cap || a > cap - n) return 0;
    if (a) out[0] = '\x1b';
    memcpy(out + a, s, n);
    return a + n;
}

/* xterm modifier parameter: 1 + shift(1) + alt(2) + ctrl(4). */
static unsigned modparam(unsigned mods)
{
    return 1u + ((mods & AER_MOD_SHIFT) ? 1u : 0u) + ((mods & AER_MOD_ALT) ? 2u : 0u) +
           ((mods & AER_MOD_CTRL) ? 4u : 0u);
}

/* CSI/SS3 letter keys: arrows, Home/End, F1-F4. */
static size_t letter_key(char final, bool ss3_plain, unsigned mods, char *out, size_t cap)
{
    unsigned m = modparam(mods);
    int n;
    if (m > 1) n = snprintf(out, cap, "\x1b[1;%u%c", m, final);
    else if (ss3_plain) n = snprintf(out, cap, "\x1bO%c", final);
    else n = snprintf(out, cap, "\x1b[%c", final);
    return n > 0 && (size_t)n < cap ? (size_t)n : 0;
}

static size_t tilde_key(unsigned code, unsigned mods, char *out, size_t cap)
{
    unsigned m = modparam(mods);
    int n = m > 1 ? snprintf(out, cap, "\x1b[%u;%u~", code, m) : snprintf(out, cap, "\x1b[%u~", code);
    return n > 0 && (size_t)n < cap ? (size_t)n : 0;
}

size_t aer_key_encode(uint32_t ks, const char *text, size_t tlen, unsigned mods,
                     uint32_t modes, char *out, size_t cap)
{
    bool app = modes & AER_MODE_CURSOR_KEYS_APP;
    switch (ks) {
    case XKB_KEY_Up: return letter_key('A', app, mods, out, cap);
    case XKB_KEY_Down: return letter_key('B', app, mods, out, cap);
    case XKB_KEY_Right: return letter_key('C', app, mods, out, cap);
    case XKB_KEY_Left: return letter_key('D', app, mods, out, cap);
    case XKB_KEY_Home: return letter_key('H', app, mods, out, cap);
    case XKB_KEY_End: return letter_key('F', app, mods, out, cap);
    case XKB_KEY_F1: return letter_key('P', true, mods, out, cap);
    case XKB_KEY_F2: return letter_key('Q', true, mods, out, cap);
    case XKB_KEY_F3: return letter_key('R', true, mods, out, cap);
    case XKB_KEY_F4: return letter_key('S', true, mods, out, cap);
    case XKB_KEY_Insert: return tilde_key(2, mods, out, cap);
    case XKB_KEY_Delete: case XKB_KEY_KP_Delete: return tilde_key(3, mods, out, cap);
    case XKB_KEY_Page_Up: return tilde_key(5, mods, out, cap);
    case XKB_KEY_Page_Down: return tilde_key(6, mods, out, cap);
    case XKB_KEY_F5: return tilde_key(15, mods, out, cap);
    case XKB_KEY_F6: return tilde_key(17, mods, out, cap);
    case XKB_KEY_F7: return tilde_key(18, mods, out, cap);
    case XKB_KEY_F8: return tilde_key(19, mods, out, cap);
    case XKB_KEY_F9: return tilde_key(20, mods, out, cap);
    case XKB_KEY_F10: return tilde_key(21, mods, out, cap);
    case XKB_KEY_F11: return tilde_key(23, mods, out, cap);
    case XKB_KEY_F12: return tilde_key(24, mods, out, cap);
    case XKB_KEY_ISO_Left_Tab: return put(out, cap, "\x1b[Z", 3);
    case XKB_KEY_Tab:
        if (mods & AER_MOD_SHIFT) return put(out, cap, "\x1b[Z", 3);
        return (mods & AER_MOD_ALT) ? put(out, cap, "\x1b\t", 2) : put(out, cap, "\t", 1);
    case XKB_KEY_Return: case XKB_KEY_KP_Enter: {
        bool lnm = modes & AER_MODE_LNM;
        return put_alt(out, cap, mods & AER_MOD_ALT, lnm ? "\r\n" : "\r", lnm ? 2 : 1);
    }
    case XKB_KEY_BackSpace: {
        return put_alt(out, cap, mods & AER_MOD_ALT, (mods & AER_MOD_CTRL) ? "\x08" : "\x7f", 1);
    }
    case XKB_KEY_Escape: return put(out, cap, "\x1b", 1);
    default: break;
    }
    if ((mods & AER_MOD_CTRL) && (ks == XKB_KEY_space || ks == XKB_KEY_2 || ks == XKB_KEY_at))
        return put(out, cap, "\0", 1);
    if (!tlen) return 0;
    return put_alt(out, cap, mods & AER_MOD_ALT, text, tlen);
}

/* Length of the well-formed UTF-8 sequence at p (1..4), 0 if malformed (overlong, surrogate,
 * > U+10FFFF, truncated). */
static size_t utf8_len(const unsigned char *p, size_t n)
{
    unsigned char c = p[0];
    size_t k;
    uint32_t cp;
    if (c < 0x80) return 1;
    if (c >= 0xc2 && c <= 0xdf) { k = 2; cp = c & 0x1fu; }
    else if (c >= 0xe0 && c <= 0xef) { k = 3; cp = c & 0x0fu; }
    else if (c >= 0xf0 && c <= 0xf4) { k = 4; cp = c & 0x07u; }
    else return 0;
    if (n < k) return 0;
    for (size_t i = 1; i < k; i++) {
        if ((p[i] & 0xc0) != 0x80) return 0;
        cp = cp << 6 | (p[i] & 0x3fu);
    }
    if ((k == 3 && cp < 0x800) || (k == 4 && (cp < 0x10000 || cp > 0x10ffff)) ||
        (cp >= 0xd800 && cp <= 0xdfff)) return 0;
    return k;
}

size_t aer_paste_encode(const char *text, size_t len, uint32_t modes, char *out, size_t cap)
{
    bool br = modes & AER_MODE_BRACKETED_PASTE;
    size_t n = 0;
    if (len > SIZE_MAX - 12 || cap < len + 12) return 0;
    if (br) { memcpy(out, "\x1b[200~", 6); n = 6; }
    const unsigned char *u = (const unsigned char *)text;
    for (size_t i = 0; i < len;) {
        unsigned char c = u[i];
        size_t k = utf8_len(u + i, len - i);
        /* Strip ESC so pasted data can never terminate bracketed paste or inject sequences;
         * other C0 except tab/newline, DEL, C1 (U+0080..U+009F, which 8-bit-aware programs may
         * read as CSI etc.) and malformed UTF-8 bytes are dropped too. Output never grows. */
        if (k == 0) { i++; continue; }
        if (k == 1) {
            if (c == '\n' && i > 0 && u[i - 1] == '\r') { i++; continue; } /* CRLF -> CR */
            if (!(c == 0x1b || (c < 0x20 && c != '\t' && c != '\n' && c != '\r') || c == 0x7f))
                out[n++] = c == '\n' ? '\r' : (char)c;
        } else if (!(c == 0xc2 && u[i + 1] < 0xa0)) {
            memcpy(out + n, u + i, k);
            n += k;
        }
        i += k;
    }
    if (br) { memcpy(out + n, "\x1b[201~", 6); n += 6; }
    return n;
}

size_t aer_mouse_encode(enum aer_mouse_kind kind, int button, bool held, unsigned mods, uint32_t col,
                        uint32_t row, uint32_t px, uint32_t py, uint32_t modes, char *out, size_t cap)
{
    uint32_t track = modes & AER_MODE_MOUSE_TRACKING;
    if (!track || button < 0 || button > 7) return 0;
    bool wheel = button >= 4;
    if (track == AER_MODE_MOUSE_X10 && kind != AER_MOUSE_PRESS) return 0;
    if (kind == AER_MOUSE_MOTION) {
        if (track == AER_MODE_MOUSE_PRESS || wheel) return 0;
        if (track == AER_MODE_MOUSE_DRAG && !held) return 0;
    }
    if (wheel && kind == AER_MOUSE_RELEASE) return 0; /* wheel "buttons" have no release */
    bool sgr = modes & (AER_MODE_MOUSE_SGR | AER_MODE_MOUSE_SGR_PIXELS);
    unsigned cb;
    if (wheel) cb = 64u + (unsigned)(button - 4);
    else if (button == 0) cb = 3; /* motion with no button */
    else cb = (unsigned)(button - 1);
    if (kind == AER_MOUSE_RELEASE && !sgr) cb = 3; /* legacy release does not say which */
    if (kind == AER_MOUSE_MOTION) cb += 32;
    if (track != AER_MODE_MOUSE_X10) {
        if (mods & AER_MOD_SHIFT) cb += 4;
        if (mods & AER_MOD_ALT) cb += 8;
        if (mods & AER_MOD_CTRL) cb += 16;
    }
    int n;
    if (sgr) {
        bool pix = modes & AER_MODE_MOUSE_SGR_PIXELS;
        uint32_t x = (pix ? px : col) + 1, y = (pix ? py : row) + 1;
        n = snprintf(out, cap, "\x1b[<%u;%u;%u%c", cb, (unsigned)x, (unsigned)y, kind == AER_MOUSE_RELEASE ? 'm' : 'M');
    } else {
        if (col > 222 || row > 222) return 0; /* not representable in one byte */
        if (cap < 6) return 0;
        out[0] = '\x1b'; out[1] = '['; out[2] = 'M';
        out[3] = (char)(32 + cb); out[4] = (char)(33 + col); out[5] = (char)(33 + row);
        return 6;
    }
    return n > 0 && (size_t)n < cap ? (size_t)n : 0;
}


/* ---- kitty keyboard protocol / modifyOtherKeys ---- */

/* evdev KEY_* codes 2..53 on PC-101 US (unshifted). */
uint32_t aer_key_pc101(uint32_t kc)
{
    static const char row[] = "\0\0" "1234567890-=\0\0" "qwertyuiop[]\0\0" "asdfghjkl;'`\0\\" "zxcvbnm,./";
    if (kc == 57) return ' ';
    if (kc < sizeof row - 1 && row[kc]) return (uint8_t)row[kc];
    return 0;
}

enum { KF_NONE, KF_LETTER, KF_TILDE, KF_U }; /* functional key form */
typedef struct { uint8_t form; char letter; uint32_t num; uint8_t modbit; } kfunc;

/* Non-text keys: legacy-form keys, special C0 keys and the PUA table. form KF_NONE = text key. */
static kfunc key_func(uint32_t ks)
{
    kfunc f = { KF_NONE, 0, 0, 0 };
#define L(k, c) case k: f.form = KF_LETTER; f.letter = c; f.num = 1; return f;
#define T(k, n) case k: f.form = KF_TILDE; f.num = n; return f;
#define U(k, n) case k: f.form = KF_U; f.num = n; return f;
#define M(k, n, b) case k: f.form = KF_U; f.num = n; f.modbit = b; return f;
    switch (ks) {
    L(XKB_KEY_Up, 'A') L(XKB_KEY_Down, 'B') L(XKB_KEY_Right, 'C') L(XKB_KEY_Left, 'D')
    L(XKB_KEY_Home, 'H') L(XKB_KEY_End, 'F') L(XKB_KEY_F1, 'P') L(XKB_KEY_F2, 'Q') L(XKB_KEY_F4, 'S')
    T(XKB_KEY_Insert, 2) T(XKB_KEY_Delete, 3) T(XKB_KEY_Page_Up, 5) T(XKB_KEY_Page_Down, 6)
    T(XKB_KEY_F3, 13) T(XKB_KEY_F5, 15) T(XKB_KEY_F6, 17) T(XKB_KEY_F7, 18) T(XKB_KEY_F8, 19)
    T(XKB_KEY_F9, 20) T(XKB_KEY_F10, 21) T(XKB_KEY_F11, 23) T(XKB_KEY_F12, 24)
    U(XKB_KEY_Escape, 27) U(XKB_KEY_Return, 13) U(XKB_KEY_Tab, 9) U(XKB_KEY_ISO_Left_Tab, 9)
    U(XKB_KEY_BackSpace, 127)
    U(XKB_KEY_Caps_Lock, 57358) U(XKB_KEY_Scroll_Lock, 57359) U(XKB_KEY_Num_Lock, 57360)
    U(XKB_KEY_Print, 57361) U(XKB_KEY_Pause, 57362) U(XKB_KEY_Menu, 57363)
    U(XKB_KEY_KP_0, 57399) U(XKB_KEY_KP_1, 57400) U(XKB_KEY_KP_2, 57401) U(XKB_KEY_KP_3, 57402)
    U(XKB_KEY_KP_4, 57403) U(XKB_KEY_KP_5, 57404) U(XKB_KEY_KP_6, 57405) U(XKB_KEY_KP_7, 57406)
    U(XKB_KEY_KP_8, 57407) U(XKB_KEY_KP_9, 57408) U(XKB_KEY_KP_Decimal, 57409)
    U(XKB_KEY_KP_Divide, 57410) U(XKB_KEY_KP_Multiply, 57411) U(XKB_KEY_KP_Subtract, 57412)
    U(XKB_KEY_KP_Add, 57413) U(XKB_KEY_KP_Enter, 57414) U(XKB_KEY_KP_Equal, 57415)
    U(XKB_KEY_KP_Separator, 57416) U(XKB_KEY_KP_Left, 57417) U(XKB_KEY_KP_Right, 57418)
    U(XKB_KEY_KP_Up, 57419) U(XKB_KEY_KP_Down, 57420) U(XKB_KEY_KP_Page_Up, 57421)
    U(XKB_KEY_KP_Page_Down, 57422) U(XKB_KEY_KP_Home, 57423) U(XKB_KEY_KP_End, 57424)
    U(XKB_KEY_KP_Insert, 57425) U(XKB_KEY_KP_Delete, 57426) U(XKB_KEY_KP_Begin, 57427)
    U(XKB_KEY_XF86AudioPlay, 57428) U(XKB_KEY_XF86AudioPause, 57429) U(XKB_KEY_XF86AudioStop, 57432)
    U(XKB_KEY_XF86AudioForward, 57433) U(XKB_KEY_XF86AudioRewind, 57434)
    U(XKB_KEY_XF86AudioNext, 57435) U(XKB_KEY_XF86AudioPrev, 57436) U(XKB_KEY_XF86AudioRecord, 57437)
    U(XKB_KEY_XF86AudioLowerVolume, 57438) U(XKB_KEY_XF86AudioRaiseVolume, 57439)
    U(XKB_KEY_XF86AudioMute, 57440)
    M(XKB_KEY_Shift_L, 57441, AER_MOD_SHIFT) M(XKB_KEY_Control_L, 57442, AER_MOD_CTRL)
    M(XKB_KEY_Alt_L, 57443, AER_MOD_ALT) M(XKB_KEY_Super_L, 57444, AER_MOD_SUPER)
    M(XKB_KEY_Hyper_L, 57445, 0) M(XKB_KEY_Meta_L, 57446, 0)
    M(XKB_KEY_Shift_R, 57447, AER_MOD_SHIFT) M(XKB_KEY_Control_R, 57448, AER_MOD_CTRL)
    M(XKB_KEY_Alt_R, 57449, AER_MOD_ALT) M(XKB_KEY_Super_R, 57450, AER_MOD_SUPER)
    M(XKB_KEY_Hyper_R, 57451, 0) M(XKB_KEY_Meta_R, 57452, 0)
    M(XKB_KEY_ISO_Level3_Shift, 57453, 0) M(XKB_KEY_ISO_Level5_Shift, 57454, 0)
    default: break;
    }
#undef L
#undef T
#undef U
#undef M
    if (ks >= XKB_KEY_F13 && ks <= XKB_KEY_F35) { f.form = KF_U; f.num = 57376 + (ks - XKB_KEY_F13); }
    return f;
}

static bool is_lock_or_mod_key(uint32_t num) { return (num >= 57358 && num <= 57360) || (num >= 57441 && num <= 57454); }

/* Appenders: return false when cap is exhausted (the caller then returns 0, all or nothing). */
static bool add_s(char *out, size_t cap, size_t *n, const char *s)
{
    size_t k = strlen(s);
    if (k > cap - *n) return false;
    memcpy(out + *n, s, k);
    *n += k;
    return true;
}
static bool add_u(char *out, size_t cap, size_t *n, const char *sep, uint32_t v)
{
    char d[16];
    size_t k = sizeof d;
    do { d[--k] = (char)('0' + v % 10u); v /= 10u; } while (v);
    if (!add_s(out, cap, n, sep) || sizeof d - k > cap - *n) return false;
    memcpy(out + *n, d + k, sizeof d - k);
    *n += sizeof d - k;
    return true;
}

/* Decodes well-formed UTF-8 text into printable code points; false if any is a control. */
static size_t text_cps(const char *s, size_t len, uint32_t *cp, size_t max, bool *ok)
{
    size_t n = 0, i = 0;
    *ok = true;
    while (i < len && n < max) {
        size_t k = utf8_len((const unsigned char *)s + i, len - i);
        if (!k) { *ok = false; return 0; }
        uint32_t c = (unsigned char)s[i] & (k == 1 ? 0x7fu : k == 2 ? 0x1fu : k == 3 ? 0x0fu : 0x07u);
        for (size_t j = 1; j < k; j++) c = c << 6 | ((unsigned char)s[i + j] & 0x3fu);
        if (c < 0x20 || (c >= 0x7f && c < 0xa0)) { *ok = false; return 0; }
        cp[n++] = c;
        i += k;
    }
    if (i < len) *ok = false;
    return n;
}

static size_t kitty_encode(const aer_key_event *e, uint32_t modes, unsigned fl, char *out, size_t cap)
{
    bool all = fl & AER_KKP_ALL_AS_ESCAPES, events = fl & AER_KKP_EVENT_TYPES;
    unsigned act = e->action;
    if (act == AER_KEY_RELEASE && !events) return 0;
    kfunc f = key_func(e->keysym);
    unsigned mods = e->mods & (AER_MOD_SHIFT | AER_MOD_ALT | AER_MOD_CTRL | AER_MOD_SUPER | AER_MOD_LOCKS);
    if (f.modbit) mods = act == AER_KEY_RELEASE ? mods & ~(unsigned)f.modbit : mods | f.modbit;
    if (f.form == KF_U && is_lock_or_mod_key(f.num) && !all) return 0;
    uint32_t cps[16];
    size_t ncp = 0;
    bool printable = false;
    if (e->text_len) ncp = text_cps(e->text, e->text_len, cps, 16, &printable);
    /* A text key, or a keypad key that types text (num lock on), unless reporting everything. */
    bool kp_text = f.form == KF_U && f.num >= 57399 && f.num <= 57416 && printable && ncp;
    bool text_key = f.form == KF_NONE || (kp_text && !all);
    if (!all) mods &= ~(unsigned)AER_MOD_LOCKS;
    unsigned strong = mods & (AER_MOD_ALT | AER_MOD_CTRL | AER_MOD_SUPER);
    if (!all) {
        if (text_key && !strong) { /* plain or shifted text stays text, without events */
            if (act == AER_KEY_RELEASE || !ncp || !printable) return 0;
            return put(out, cap, e->text, e->text_len);
        }
        if (f.form == KF_U && (f.num == 13 || f.num == 9 || f.num == 127) && mods == 0) {
            if (act == AER_KEY_RELEASE) return 0; /* Enter/Tab/Backspace stay legacy, no release */
            return aer_key_encode(e->keysym, e->text, e->text_len, 0, modes, out, cap);
        }
    }
    unsigned m = 1u + mods;
    bool ev = events && act != AER_KEY_PRESS;
    size_t n = 0;
    if (f.form == KF_LETTER || f.form == KF_TILDE) {
        if (m == 1 && !ev) return aer_key_encode(e->keysym, "", 0, 0, modes, out, cap);
        if (!add_u(out, cap, &n, "\x1b[", f.num) || !add_u(out, cap, &n, ";", m)) return 0;
        if (ev && !add_u(out, cap, &n, ":", act)) return 0;
        return add_s(out, cap, &n, f.form == KF_LETTER ? (char[2]){ f.letter, 0 } : "~") ? n : 0;
    }
    uint32_t code = f.form == KF_NONE ? e->base : f.num;
    bool txt = all && (fl & AER_KKP_ASSOCIATED_TEXT) && act != AER_KEY_RELEASE && printable && ncp;
    if (!code && !txt) return 0; /* nothing identifies this key */
    if (!add_u(out, cap, &n, "\x1b[", code)) return 0;
    if ((fl & AER_KKP_ALTERNATE_KEYS) && f.form == KF_NONE && code) {
        uint32_t sh = (mods & AER_MOD_SHIFT) && e->shifted && e->shifted != code ? e->shifted : 0;
        uint32_t bl = aer_key_pc101(e->keycode);
        if (bl == code) bl = 0;
        if (sh && !add_u(out, cap, &n, ":", sh)) return 0;
        if (bl && !add_u(out, cap, &n, sh ? ":" : "::", bl)) return 0;
    }
    if (m > 1 || ev) {
        if (!add_u(out, cap, &n, ";", m)) return 0;
        if (ev && !add_u(out, cap, &n, ":", act)) return 0;
    } else if (txt && !add_s(out, cap, &n, ";")) {
        return 0;
    }
    for (size_t i = 0; txt && i < ncp; i++)
        if (!add_u(out, cap, &n, i ? ":" : ";", cps[i])) return 0;
    return add_s(out, cap, &n, "u") ? n : 0;
}

/* xterm modifyOtherKeys: CSI 27 ; m ; code ~ for modified keys whose legacy encoding loses
 * information (level 1) or for every modified key (level 2). Shift alone on a text key types. */
static size_t mok_encode(const aer_key_event *e, uint32_t modes, unsigned mok, char *out, size_t cap)
{
    if (e->action == AER_KEY_RELEASE) return 0;
    unsigned mods = e->mods & (AER_MOD_SHIFT | AER_MOD_ALT | AER_MOD_CTRL);
    kfunc f = key_func(e->keysym);
    uint32_t code = 0;
    bool special = f.form == KF_U && (f.num == 13 || f.num == 9 || f.num == 127 || f.num == 27);
    if (f.form == KF_NONE) /* with Control the keymap text is C0: use the key's level character */
        code = (mods & AER_MOD_SHIFT) && e->shifted ? e->shifted : e->base;
    else if (special)
        code = f.num;
    bool want = false;
    if (code && (mods & ~(unsigned)AER_MOD_SHIFT)) {
        if (mok >= 2) {
            want = true;
        } else if (mods & AER_MOD_CTRL) {
            /* Level 1: ctrl+shift, ctrl on a key without a C0 mapping, or modified Enter/Tab/BS/Esc. */
            bool c0 = (code >= 'a' && code <= 'z') || (code >= '2' && code <= '8') || code == '@' ||
                      code == '[' || code == '\\' || code == ']' || code == '^' || code == '_' ||
                      code == ' ' || code == '/' || code == '?';
            want = special || (mods & AER_MOD_SHIFT) || !c0;
        }
    }
    if (!want) return aer_key_encode(e->keysym, e->text, e->text_len, e->mods, modes, out, cap);
    size_t n = 0;
    if (!add_u(out, cap, &n, "\x1b[27;", 1u + mods) || !add_u(out, cap, &n, ";", code) || !add_s(out, cap, &n, "~"))
        return 0;
    return n;
}

size_t aer_key_encode_event(const aer_key_event *e, uint32_t modes, unsigned kitty_flags, unsigned mok,
                            char *out, size_t cap)
{
    if (kitty_flags & AER_KKP_ALL) return kitty_encode(e, modes, kitty_flags, out, cap);
    if (mok) return mok_encode(e, modes, mok, out, cap);
    if (e->action == AER_KEY_RELEASE) return 0;
    return aer_key_encode(e->keysym, e->text, e->text_len, e->mods, modes, out, cap);
}
