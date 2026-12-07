/* Key -> bytes for the PTY (xterm-compatible encoding). Pure; no platform state. */
#ifndef AER_INPUT_H
#define AER_INPUT_H
#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>

#include "aer/key.h"

/* keysym: XKB keysym. text: UTF-8 produced by the keymap (may be empty); it already includes
 * the Control transformation. term_modes: aer_term_modes(). Returns bytes written (0 = nothing
 * to send). out must hold at least 32 bytes. */
size_t aer_key_encode(uint32_t keysym, const char *text, size_t text_len, unsigned mods,
                     uint32_t term_modes, char *out, size_t cap);

/* Full key event encoder: kitty keyboard protocol (kitty_flags = aer_term_kitty_flags(),
 * AER_KKP_* bits), else xterm modifyOtherKeys (mok = aer_term_modify_other_keys(), 1 or 2), else
 * the legacy encoding above. Release events produce bytes only under AER_KKP_EVENT_TYPES.
 * Not reported: hyper/meta modifiers (not distinguished from alt/super by xkb on common layouts);
 * when one of a pair of modifier keys is released while the other is held, its bit is cleared. */
size_t aer_key_encode_event(const aer_key_event *e, uint32_t term_modes, unsigned kitty_flags, unsigned mok,
                            char *out, size_t cap);
/* evdev key code -> code point of that key on the PC-101 US layout (0 if none). */
uint32_t aer_key_pc101(uint32_t keycode);

/* Wrap pasted text for bracketed paste if enabled, removing ESC, C0 (except TAB/LF/CR), DEL, C1
 * and malformed UTF-8, so the paste cannot end early or inject sequences; LF and CRLF become CR;
 * never grows the text. Returns bytes written into out (cap must be >= len + 12). */
/* Mouse report for the active tracking mode and encoding (term modes). kind: press, release,
 * motion or wheel. button: 1 left, 2 middle, 3 right, 4..7 wheel up/down/left/right, 0 none
 * (motion without a button). col/row are 0-based cells; px/py 0-based pixels (mode 1016).
 * held: a button is down (motion reporting in 1002). Returns bytes written, 0 if the event is
 * not reported in this mode or does not fit the encoding (legacy coordinates > 222). */
enum aer_mouse_kind { AER_MOUSE_PRESS, AER_MOUSE_RELEASE, AER_MOUSE_MOTION };
size_t aer_mouse_encode(enum aer_mouse_kind kind, int button, bool held, unsigned mods, uint32_t col,
                        uint32_t row, uint32_t px, uint32_t py, uint32_t term_modes, char *out, size_t cap);

size_t aer_paste_encode(const char *text, size_t len, uint32_t term_modes, char *out, size_t cap);

#endif
