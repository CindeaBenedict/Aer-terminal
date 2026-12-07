/* Keyboard event passed from the platform layer to the key encoder. Plain data, no ownership. */
#ifndef AER_KEY_H
#define AER_KEY_H
#include <stddef.h>
#include <stdint.h>

/* Modifier bits. The values equal the kitty keyboard protocol's bits; the legacy encoder and
 * shortcut lookup only look at SHIFT/ALT/CTRL/SUPER. */
enum {
    AER_MOD_SHIFT = 1, AER_MOD_ALT = 2, AER_MOD_CTRL = 4, AER_MOD_SUPER = 8,
    AER_MOD_CAPS_LOCK = 64, AER_MOD_NUM_LOCK = 128,
};
#define AER_MOD_LOCKS (AER_MOD_CAPS_LOCK | AER_MOD_NUM_LOCK)

enum aer_key_action { AER_KEY_PRESS = 1, AER_KEY_REPEAT = 2, AER_KEY_RELEASE = 3 };

typedef struct aer_key_event {
    uint32_t keysym;   /* XKB keysym with the current modifiers applied */
    const char *text;  /* UTF-8 from the keymap/compose (Control already applied); may be empty */
    size_t text_len;
    unsigned mods;     /* AER_MOD_* active when the event happened (before a modifier key's own change) */
    uint32_t base;     /* code point of the key's unshifted level (lowercase), 0 if none */
    uint32_t shifted;  /* code point of the key's shift level, 0 if none */
    uint32_t keycode;  /* evdev key code (layout independent) */
    uint8_t action;    /* enum aer_key_action */
} aer_key_event;

#endif
