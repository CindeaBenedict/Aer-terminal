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

