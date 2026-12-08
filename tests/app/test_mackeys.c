/* macOS key tables. Each row names the key on both sides: kVK value (checked against Carbon's
 * kVK_* constants when built on macOS) and evdev KEY_* (checked against linux/input-event-codes.h
 * when built on Linux), plus the US-layout character the shared kitty encoder must derive. */
#include <stdio.h>

#include "aer/key.h"
#include "input.h"
#include "keysym.h"
#include "mackeys.h"

#if defined(__linux__)
#include <linux/input-event-codes.h>
#define EV(name, num) KEY_##name
#else
#define EV(name, num) (num)
#endif
#if defined(__APPLE__)
#include <Carbon/Carbon.h>
#define KVK(name, num) kVK_##name
#else
#define KVK(name, num) (num)
#endif

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fprintf(stderr, "%s:%d: ", __FILE__, __LINE__); fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); fails++; } } while (0)

static const struct { int kvk, num; int ev, evnum; uint32_t pc101; const char *what; } rows[] = {
#define R(kn, kv, en, ev, ch) { KVK(kn, kv), kv, EV(en, ev), ev, ch, #kn },
    R(ANSI_A, 0x00, A, 30, 'a') R(ANSI_S, 0x01, S, 31, 's') R(ANSI_D, 0x02, D, 32, 'd')
    R(ANSI_F, 0x03, F, 33, 'f') R(ANSI_H, 0x04, H, 35, 'h') R(ANSI_G, 0x05, G, 34, 'g')
    R(ANSI_Z, 0x06, Z, 44, 'z') R(ANSI_X, 0x07, X, 45, 'x') R(ANSI_C, 0x08, C, 46, 'c')
    R(ANSI_V, 0x09, V, 47, 'v') R(ISO_Section, 0x0a, 102ND, 86, 0) R(ANSI_B, 0x0b, B, 48, 'b')
    R(ANSI_Q, 0x0c, Q, 16, 'q') R(ANSI_W, 0x0d, W, 17, 'w') R(ANSI_E, 0x0e, E, 18, 'e')
    R(ANSI_R, 0x0f, R, 19, 'r') R(ANSI_Y, 0x10, Y, 21, 'y') R(ANSI_T, 0x11, T, 20, 't')
    R(ANSI_1, 0x12, 1, 2, '1') R(ANSI_2, 0x13, 2, 3, '2') R(ANSI_3, 0x14, 3, 4, '3')
    R(ANSI_4, 0x15, 4, 5, '4') R(ANSI_6, 0x16, 6, 7, '6') R(ANSI_5, 0x17, 5, 6, '5')
    R(ANSI_Equal, 0x18, EQUAL, 13, '=') R(ANSI_9, 0x19, 9, 10, '9') R(ANSI_7, 0x1a, 7, 8, '7')
    R(ANSI_Minus, 0x1b, MINUS, 12, '-') R(ANSI_8, 0x1c, 8, 9, '8') R(ANSI_0, 0x1d, 0, 11, '0')
    R(ANSI_RightBracket, 0x1e, RIGHTBRACE, 27, ']') R(ANSI_O, 0x1f, O, 24, 'o') R(ANSI_U, 0x20, U, 22, 'u')
    R(ANSI_LeftBracket, 0x21, LEFTBRACE, 26, '[') R(ANSI_I, 0x22, I, 23, 'i') R(ANSI_P, 0x23, P, 25, 'p')
    R(Return, 0x24, ENTER, 28, 0) R(ANSI_L, 0x25, L, 38, 'l') R(ANSI_J, 0x26, J, 36, 'j')
    R(ANSI_Quote, 0x27, APOSTROPHE, 40, '\'') R(ANSI_K, 0x28, K, 37, 'k') R(ANSI_Semicolon, 0x29, SEMICOLON, 39, ';')
    R(ANSI_Backslash, 0x2a, BACKSLASH, 43, '\\') R(ANSI_Comma, 0x2b, COMMA, 51, ',') R(ANSI_Slash, 0x2c, SLASH, 53, '/')
    R(ANSI_N, 0x2d, N, 49, 'n') R(ANSI_M, 0x2e, M, 50, 'm') R(ANSI_Period, 0x2f, DOT, 52, '.')
    R(Tab, 0x30, TAB, 15, 0) R(Space, 0x31, SPACE, 57, ' ') R(ANSI_Grave, 0x32, GRAVE, 41, '`')
    R(Delete, 0x33, BACKSPACE, 14, 0) R(Escape, 0x35, ESC, 1, 0) R(RightCommand, 0x36, RIGHTMETA, 126, 0)
    R(Command, 0x37, LEFTMETA, 125, 0) R(Shift, 0x38, LEFTSHIFT, 42, 0) R(CapsLock, 0x39, CAPSLOCK, 58, 0)
    R(Option, 0x3a, LEFTALT, 56, 0) R(Control, 0x3b, LEFTCTRL, 29, 0) R(RightShift, 0x3c, RIGHTSHIFT, 54, 0)
    R(RightOption, 0x3d, RIGHTALT, 100, 0) R(RightControl, 0x3e, RIGHTCTRL, 97, 0) R(Function, 0x3f, FN, 464, 0)
    R(F17, 0x40, F17, 187, 0) R(ANSI_KeypadDecimal, 0x41, KPDOT, 83, 0) R(ANSI_KeypadMultiply, 0x43, KPASTERISK, 55, 0)
    R(ANSI_KeypadPlus, 0x45, KPPLUS, 78, 0) R(ANSI_KeypadClear, 0x47, NUMLOCK, 69, 0) R(VolumeUp, 0x48, VOLUMEUP, 115, 0)
    R(VolumeDown, 0x49, VOLUMEDOWN, 114, 0) R(Mute, 0x4a, MUTE, 113, 0) R(ANSI_KeypadDivide, 0x4b, KPSLASH, 98, 0)
    R(ANSI_KeypadEnter, 0x4c, KPENTER, 96, 0) R(ANSI_KeypadMinus, 0x4e, KPMINUS, 74, 0) R(F18, 0x4f, F18, 188, 0)
    R(F19, 0x50, F19, 189, 0) R(ANSI_KeypadEquals, 0x51, KPEQUAL, 117, 0) R(ANSI_Keypad0, 0x52, KP0, 82, 0)
    R(ANSI_Keypad1, 0x53, KP1, 79, 0) R(ANSI_Keypad2, 0x54, KP2, 80, 0) R(ANSI_Keypad3, 0x55, KP3, 81, 0)
    R(ANSI_Keypad4, 0x56, KP4, 75, 0) R(ANSI_Keypad5, 0x57, KP5, 76, 0) R(ANSI_Keypad6, 0x58, KP6, 77, 0)
    R(ANSI_Keypad7, 0x59, KP7, 71, 0) R(F20, 0x5a, F20, 190, 0) R(ANSI_Keypad8, 0x5b, KP8, 72, 0)
    R(ANSI_Keypad9, 0x5c, KP9, 73, 0) R(JIS_Yen, 0x5d, YEN, 124, 0) R(JIS_Underscore, 0x5e, RO, 89, 0)
    R(JIS_KeypadComma, 0x5f, KPCOMMA, 121, 0) R(F5, 0x60, F5, 63, 0) R(F6, 0x61, F6, 64, 0)
    R(F7, 0x62, F7, 65, 0) R(F3, 0x63, F3, 61, 0) R(F8, 0x64, F8, 66, 0) R(F9, 0x65, F9, 67, 0)
    R(JIS_Eisu, 0x66, MUHENKAN, 94, 0) R(F11, 0x67, F11, 87, 0) R(JIS_Kana, 0x68, HENKAN, 92, 0)
    R(F13, 0x69, F13, 183, 0) R(F16, 0x6a, F16, 186, 0) R(F14, 0x6b, F14, 184, 0) R(F10, 0x6d, F10, 68, 0)
    R(ContextualMenu, 0x6e, COMPOSE, 127, 0) R(F12, 0x6f, F12, 88, 0) R(F15, 0x71, F15, 185, 0)
    R(Help, 0x72, INSERT, 110, 0) R(Home, 0x73, HOME, 102, 0) R(PageUp, 0x74, PAGEUP, 104, 0)
    R(ForwardDelete, 0x75, DELETE, 111, 0) R(F4, 0x76, F4, 62, 0) R(End, 0x77, END, 107, 0)
    R(F2, 0x78, F2, 60, 0) R(PageDown, 0x79, PAGEDOWN, 109, 0) R(F1, 0x7a, F1, 59, 0)
    R(LeftArrow, 0x7b, LEFT, 105, 0) R(RightArrow, 0x7c, RIGHT, 106, 0) R(DownArrow, 0x7d, DOWN, 108, 0)
    R(UpArrow, 0x7e, UP, 103, 0)
#undef R
};

int main(void)
{
    size_t n = sizeof rows / sizeof rows[0];
    int seen[128] = { 0 };
    for (size_t i = 0; i < n; i++) {
        CHECK(rows[i].kvk == rows[i].num, "kVK_%s = %#x, table says %#x", rows[i].what, rows[i].kvk, rows[i].num);
        CHECK(rows[i].ev == rows[i].evnum, "evdev for %s: header %d, table %d", rows[i].what, rows[i].ev, rows[i].evnum);
        CHECK(aer_mac_evdev((uint16_t)rows[i].num) == (uint32_t)rows[i].ev, "aer_mac_evdev(%s) = %u, want %d", rows[i].what,
              aer_mac_evdev((uint16_t)rows[i].num), rows[i].ev);
        if (rows[i].pc101)
            CHECK(aer_key_pc101(aer_mac_evdev((uint16_t)rows[i].num)) == rows[i].pc101, "pc101 of %s = %u", rows[i].what,
                  aer_key_pc101(aer_mac_evdev((uint16_t)rows[i].num)));
        /* Text keys get their keysym from the characters typed; every other key needs one here
         * (except Fn, ISO § and the JIS keys, which type text or nothing). */
        bool text = rows[i].pc101 != 0;
        uint32_t ks = aer_mac_keysym((uint16_t)rows[i].num);
        if (text) CHECK(ks == 0, "%s is a text key but has keysym %#x", rows[i].what, ks);
        else if (rows[i].num != 0x3f && rows[i].num != 0x0a && rows[i].num != 0x5d && rows[i].num != 0x5e &&
                 rows[i].num != 0x66 && rows[i].num != 0x68)
            CHECK(ks != 0, "%s has no keysym", rows[i].what);
        if (rows[i].num < 128) seen[rows[i].num]++;
    }
    for (int k = 0; k < 128; k++) {
        CHECK(seen[k] <= 1, "kVK %#x listed twice", k);
        if (!seen[k] && k != 0x3f) CHECK(aer_mac_evdev((uint16_t)k) == 0, "kVK %#x mapped but not tested", k);
    }
    /* Keysyms: spot checks against the names the shared encoder switches on. */
    CHECK(aer_mac_keysym(0x7e) == AER_KS_Up && aer_mac_keysym(0x7a) == AER_KS_F1 && aer_mac_keysym(0x5a) == AER_KS_F13 + 7,
          "arrow/function keysyms");
    CHECK(aer_mac_keysym(0x75) == AER_KS_Delete && aer_mac_keysym(0x33) == AER_KS_BackSpace, "delete keys");
    for (uint16_t k = 0; k < 128; k++) {
        uint32_t ks = aer_mac_keysym(k);
        if (ks >= AER_KS_F1 && ks <= AER_KS_F35) {
            char name[8];
            snprintf(name, sizeof name, "F%u", ks - AER_KS_F1 + 1);
            CHECK(aer_keysym_from_name(name, false) == ks, "F-key %s", name);
        }
    }
    /* Modifiers: Option is Alt, Command is Super, Caps Lock is a lock bit; device bits ignored. */
    CHECK(aer_mac_mods(AER_NS_SHIFT | AER_NS_CONTROL) == (AER_MOD_SHIFT | AER_MOD_CTRL), "shift+ctrl");
    CHECK(aer_mac_mods(AER_NS_OPTION | AER_NS_COMMAND) == (AER_MOD_ALT | AER_MOD_SUPER), "opt+cmd");
    CHECK(aer_mac_mods(AER_NS_CAPS | AER_NS_NUMPAD | AER_NS_FUNCTION | 0xffffu) == AER_MOD_CAPS_LOCK, "locks and device bits");
    CHECK(aer_mac_modifier_key(0x3c) == AER_NS_SHIFT && aer_mac_modifier_key(0x36) == AER_NS_COMMAND &&
          aer_mac_modifier_key(0x00) == 0, "modifier keys");
    /* Left and right modifiers by device bits; a modifier stays down while its twin is released. */
    CHECK(aer_mac_modifier_down(0x38, AER_NS_SHIFT | 0x2) == 1 && aer_mac_modifier_down(0x3c, AER_NS_SHIFT | 0x2) == 0,
          "left shift down, right up");
    CHECK(aer_mac_modifier_down(0x3c, AER_NS_SHIFT | 0x6) == 1 && aer_mac_modifier_down(0x38, AER_NS_SHIFT | 0x4) == 0,
          "right shift down after left released");
    CHECK(aer_mac_modifier_down(0x3e, AER_NS_CONTROL | 0x2000) == 1 && aer_mac_modifier_down(0x3b, AER_NS_CONTROL | 0x2000) == 0,
          "right control");
    CHECK(aer_mac_modifier_down(0x3d, AER_NS_OPTION | 0x40) == 1 && aer_mac_modifier_down(0x36, AER_NS_COMMAND | 0x10) == 1,
          "right option and command");
    CHECK(aer_mac_modifier_down(0x39, AER_NS_CAPS) == 1 && aer_mac_modifier_down(0x39, 0) == 0, "caps toggle");
    CHECK(aer_mac_modifier_down(0x00, ~0ull) == -1, "not a modifier");
    for (uint16_t k = 0; k < 128; k++) /* exactly the modifier keys answer */
        CHECK((aer_mac_modifier_down(k, 0) >= 0) == (aer_mac_modifier_key(k) != 0), "modifier set %#x", k);
#if defined(__APPLE__)
    CHECK(NSEventModifierFlagShift == AER_NS_SHIFT && NSEventModifierFlagCommand == AER_NS_COMMAND, "flag values");
#endif
    if (fails) return 1;
    printf("mackeys: ok (%zu keys)\n", n);
    return 0;
}
