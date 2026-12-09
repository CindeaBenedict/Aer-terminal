/* macOS keyboard translation: virtual key codes (kVK_*, layout independent, HIToolbox Events.h)
 * and NSEvent modifier flags -> the platform-neutral aer_key_event fields. Pure C, no Apple
 * headers, so it is built and tested on every platform (tests/platform/macos/test_mackeys.c). */
#ifndef AER_MACKEYS_H
#define AER_MACKEYS_H
#include <stdint.h>

/* NSEventModifierFlags bits (AppKit, stable since 10.0). */
enum {
    AER_NS_CAPS = 1u << 16, AER_NS_SHIFT = 1u << 17, AER_NS_CONTROL = 1u << 18, AER_NS_OPTION = 1u << 19,
    AER_NS_COMMAND = 1u << 20, AER_NS_NUMPAD = 1u << 21, AER_NS_FUNCTION = 1u << 23,
};

/* evdev key code of the key at that position (the same physical key on a PC keyboard), so the
 * shared kitty-protocol code can name the base-layout key. 0 if none. */
uint32_t aer_mac_evdev(uint16_t kvk);
/* Keysym of a non-text key (arrows, function, editing, keypad, modifiers), 0 for keys whose
 * keysym comes from the characters they type. */
uint32_t aer_mac_keysym(uint16_t kvk);
/* AER_MOD_* from NSEventModifierFlags. Option is Alt and Command is Super. */
unsigned aer_mac_mods(uint64_t ns_flags);
/* For flagsChanged events: the modifier bit (AER_NS_*) that this modifier key controls, or 0. */
uint32_t aer_mac_modifier_key(uint16_t kvk);
/* For flagsChanged events: whether modifier key kvk is now down. Uses the device-dependent bits
 * (IOKit NX_DEVICE*KEYMASK, low byte of the flags) so left and right keys are told apart; Caps
 * Lock reports its toggle state. -1 if kvk is not a modifier key. */
int aer_mac_modifier_down(uint16_t kvk, uint64_t ns_flags);

#endif
