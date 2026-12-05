/* nt_term: pure terminal engine (VT parser + grid + scrollback). No I/O, no platform headers.
 * Ownership: nt_term owns all cells; pointers returned by accessors are borrowed and valid
 * until the next call to nt_term_feed/resize/free on the same terminal.
 * Thread-safety: none; one owner thread. See docs/adr/0002, 0003. */
#ifndef NT_TERM_H
#define NT_TERM_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Colour encoding: bits 24..31 = kind, low 24 bits = payload. */
#define NT_COLOR_DEFAULT 0x00000000u              /* default fg or bg */
#define NT_COLOR_PALETTE(i) (0x01000000u | ((uint32_t)(i) & 0xffu))
#define NT_COLOR_RGB(r, g, b) (0x02000000u | ((uint32_t)(r) << 16) | ((uint32_t)(g) << 8) | (uint32_t)(b))
#define NT_COLOR_KIND(c) ((c) >> 24)
enum { NT_COLOR_KIND_DEFAULT = 0, NT_COLOR_KIND_PALETTE = 1, NT_COLOR_KIND_RGB = 2 };

enum nt_attr {
    NT_ATTR_BOLD = 1u << 0, NT_ATTR_DIM = 1u << 1, NT_ATTR_ITALIC = 1u << 2,
    NT_ATTR_UNDERLINE = 1u << 3, NT_ATTR_BLINK = 1u << 4, NT_ATTR_INVERSE = 1u << 5,
    NT_ATTR_HIDDEN = 1u << 6, NT_ATTR_STRIKE = 1u << 7,
};
enum nt_cell_flag {
    NT_CELL_WIDE = 1u << 0,        /* lead cell of a double-width character */
    NT_CELL_WIDE_SPACER = 1u << 1, /* right half of a wide character; cp = 0 */
    NT_CELL_WRAPPED = 1u << 2,     /* set on the LAST cell of a row that soft-wrapped */
};
/* Combining marks: flags bits 4..15 hold a mark-sequence id (0 = none) into the terminal's
 * interned table; cp stays the base character. Read the marks with nt_term_marks(). */
#define NT_CELL_MARK_SHIFT 4u
#define NT_CELL_MARK_ID(c) ((unsigned)((c)->flags >> NT_CELL_MARK_SHIFT))
#define NT_MAX_MARKS 3u      /* marks kept per cell; further marks are dropped */
#define NT_MARK_IDS 4095u    /* distinct mark sequences per terminal; when full, new ones are dropped */

typedef struct nt_cell {
    uint32_t cp;    /* Unicode scalar; 0 = empty (rendered as blank) */
    uint32_t fg, bg;
    uint16_t attrs; /* enum nt_attr */
    uint16_t flags; /* enum nt_cell_flag */
} nt_cell;

enum nt_mode {
    NT_MODE_CURSOR_KEYS_APP = 1u << 0, /* DECCKM */
    NT_MODE_AUTOWRAP = 1u << 1,        /* DECAWM */
    NT_MODE_CURSOR_VISIBLE = 1u << 2,  /* DECTCEM */
    NT_MODE_ALT_SCREEN = 1u << 3,      /* 47/1047/1049 */
    NT_MODE_BRACKETED_PASTE = 1u << 4, /* 2004 */
    NT_MODE_KEYPAD_APP = 1u << 5,      /* DECKPAM */
    NT_MODE_ORIGIN = 1u << 6,          /* DECOM */
    NT_MODE_INSERT = 1u << 7,          /* IRM */
    NT_MODE_LNM = 1u << 8,             /* LF also does CR */
};

enum nt_cursor_style { NT_CURSOR_BLOCK = 0, NT_CURSOR_UNDERLINE = 1, NT_CURSOR_BAR = 2 };

typedef struct nt_cursor {
    uint16_t x, y;
    uint8_t style; /* enum nt_cursor_style (DECSCUSR) */
    bool visible, blink;
} nt_cursor;

typedef struct nt_term nt_term;

/* cols/rows >= 1 and <= NT_TERM_MAX_DIM. scrollback_bytes: byte budget for history (0 = none).
 * Returns NULL on invalid size or allocation failure. */
#define NT_TERM_MAX_DIM 4096u
nt_term *nt_term_new(uint16_t cols, uint16_t rows, size_t scrollback_bytes);
void nt_term_free(nt_term *t);

/* Consume untrusted output from the child. Any split point is valid. Never fails. */
void nt_term_feed(nt_term *t, const uint8_t *buf, size_t len);

/* Returns 0 on success, -1 on invalid size or allocation failure (terminal unchanged). */
int nt_term_resize(nt_term *t, uint16_t cols, uint16_t rows);

uint16_t nt_term_cols(const nt_term *t);
uint16_t nt_term_rows(const nt_term *t);
const nt_cell *nt_term_row(const nt_term *t, uint16_t y); /* visible row, cols cells */
nt_cursor nt_term_get_cursor(const nt_term *t);
uint32_t nt_term_modes(const nt_term *t); /* enum nt_mode bitmask */

/* Damage: true if row y changed since last nt_term_clear_damage. */
bool nt_term_row_dirty(const nt_term *t, uint16_t y);
void nt_term_clear_damage(nt_term *t);

/* Bytes the terminal wants written back to the PTY (DA, DSR/CPR...). Copies up to cap bytes
 * and removes them from the internal bounded queue. Returns bytes copied. */
size_t nt_term_take_response(nt_term *t, uint8_t *out, size_t cap);

/* Window title set via OSC 0/2 (UTF-8, NUL-terminated, sanitized of C0/C1). *changed is set
 * true once after each change and then cleared. Never NULL. */
const char *nt_term_title(nt_term *t, bool *changed);

/* Bell count since last call (BEL in ground state). */
unsigned nt_term_take_bell(nt_term *t);

/* Scrollback history (primary screen only). Index 0 = oldest retained line.
 * *len receives the stored cell count (trailing blanks trimmed; may be < cols). */
size_t nt_term_history_lines(const nt_term *t);
const nt_cell *nt_term_history_row(const nt_term *t, size_t idx, uint16_t *len);
/* Combining marks attached to cell c (visible or history row of t), in input order. Returns the
 * count (0..NT_MAX_MARKS), writing at most cap code points to out. */
size_t nt_term_marks(const nt_term *t, const nt_cell *c, uint32_t *out, size_t cap);

/* Unicode column width of a scalar: 0 (combining/zero-width), 1, or 2. -1 for C0/C1 controls. */
int nt_wcwidth(uint32_t cp);

#endif
