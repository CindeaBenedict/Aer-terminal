/* Key -> bytes for the PTY (xterm-compatible encoding). Pure; no platform state. */
#ifndef NT_INPUT_H
#define NT_INPUT_H
#include <stddef.h>
#include <stdint.h>

enum { NT_MOD_SHIFT = 1, NT_MOD_ALT = 2, NT_MOD_CTRL = 4, NT_MOD_SUPER = 8 };

/* keysym: XKB keysym. text: UTF-8 produced by the keymap (may be empty); it already includes
 * the Control transformation. term_modes: nt_term_modes(). Returns bytes written (0 = nothing
 * to send). out must hold at least 32 bytes. */
size_t nt_key_encode(uint32_t keysym, const char *text, size_t text_len, unsigned mods,
                     uint32_t term_modes, char *out, size_t cap);

/* Wrap pasted text for bracketed paste if enabled, removing ESC, C0 (except TAB/LF/CR), DEL, C1
 * and malformed UTF-8, so the paste cannot end early or inject sequences; LF and CRLF become CR;
 * never grows the text. Returns bytes written into out (cap must be >= len + 12). */
size_t nt_paste_encode(const char *text, size_t len, uint32_t term_modes, char *out, size_t cap);

#endif
