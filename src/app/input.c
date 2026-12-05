#include "input.h"

#include <stdio.h>
#include <string.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include "nt/term.h"

static size_t put(char *out, size_t cap, const char *s, size_t n)
{
    if (n > cap) return 0;
    memcpy(out, s, n);
    return n;
}

/* xterm modifier parameter: 1 + shift(1) + alt(2) + ctrl(4). */
static unsigned modparam(unsigned mods)
{
    return 1u + ((mods & NT_MOD_SHIFT) ? 1u : 0u) + ((mods & NT_MOD_ALT) ? 2u : 0u) +
           ((mods & NT_MOD_CTRL) ? 4u : 0u);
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

size_t nt_key_encode(uint32_t ks, const char *text, size_t tlen, unsigned mods,
                     uint32_t modes, char *out, size_t cap)
{
    bool app = modes & NT_MODE_CURSOR_KEYS_APP;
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
        if (mods & NT_MOD_SHIFT) return put(out, cap, "\x1b[Z", 3);
        return (mods & NT_MOD_ALT) ? put(out, cap, "\x1b\t", 2) : put(out, cap, "\t", 1);
    case XKB_KEY_Return: case XKB_KEY_KP_Enter: {
        bool lnm = modes & NT_MODE_LNM;
        size_t n = 0;
        if (mods & NT_MOD_ALT) n += put(out + n, cap - n, "\x1b", 1);
        n += put(out + n, cap - n, lnm ? "\r\n" : "\r", lnm ? 2 : 1);
        return n;
    }
    case XKB_KEY_BackSpace: {
        size_t n = 0;
        if (mods & NT_MOD_ALT) n += put(out + n, cap - n, "\x1b", 1);
        n += put(out + n, cap - n, (mods & NT_MOD_CTRL) ? "\x08" : "\x7f", 1);
        return n;
    }
    case XKB_KEY_Escape: return put(out, cap, "\x1b", 1);
    default: break;
    }
    if ((mods & NT_MOD_CTRL) && (ks == XKB_KEY_space || ks == XKB_KEY_2 || ks == XKB_KEY_at))
        return put(out, cap, "\0", 1);
    if (!tlen) return 0;
    size_t n = 0;
    if (mods & NT_MOD_ALT) n += put(out, cap, "\x1b", 1);
    n += put(out + n, cap - n, text, tlen);
    return n;
}

size_t nt_paste_encode(const char *text, size_t len, uint32_t modes, char *out, size_t cap)
{
    bool br = modes & NT_MODE_BRACKETED_PASTE;
    size_t n = 0;
    if (cap < len + 12) return 0;
    if (br) { memcpy(out, "\x1b[200~", 6); n = 6; }
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)text[i];
        /* Strip ESC so pasted data can never terminate bracketed paste or inject sequences;
         * other C0 except tab/newline are dropped too (common terminal practice). */
        if (c == 0x1b || (c < 0x20 && c != '\t' && c != '\n' && c != '\r') || c == 0x7f) continue;
        out[n++] = c == '\n' ? '\r' : (char)c;
    }
    if (br) { memcpy(out + n, "\x1b[201~", 6); n += 6; }
    return n;
}
