/* air_term: pure terminal engine (VT parser + grid + scrollback). No I/O, no platform headers.
 * Ownership: air_term owns all cells; pointers returned by accessors are borrowed and valid
 * until the next call to air_term_feed/resize/free on the same terminal.
 * Thread-safety: none; one owner thread. See docs/adr/0002, 0003. */
#ifndef AIR_TERM_H
#define AIR_TERM_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Colour encoding: bits 24..31 = kind, low 24 bits = payload. */
#define AIR_COLOR_DEFAULT 0x00000000u              /* default fg or bg */
#define AIR_COLOR_PALETTE(i) (0x01000000u | ((uint32_t)(i) & 0xffu))
#define AIR_COLOR_RGB(r, g, b) (0x02000000u | ((uint32_t)(r) << 16) | ((uint32_t)(g) << 8) | (uint32_t)(b))
#define AIR_COLOR_KIND(c) ((c) >> 24)
enum { AIR_COLOR_KIND_DEFAULT = 0, AIR_COLOR_KIND_PALETTE = 1, AIR_COLOR_KIND_RGB = 2 };

enum air_attr {
    AIR_ATTR_BOLD = 1u << 0, AIR_ATTR_DIM = 1u << 1, AIR_ATTR_ITALIC = 1u << 2,
    AIR_ATTR_UNDERLINE = 1u << 3, AIR_ATTR_BLINK = 1u << 4, AIR_ATTR_INVERSE = 1u << 5,
    AIR_ATTR_HIDDEN = 1u << 6, AIR_ATTR_STRIKE = 1u << 7,
};
enum air_cell_flag {
    AIR_CELL_WIDE = 1u << 0,        /* lead cell of a double-width character */
    AIR_CELL_WIDE_SPACER = 1u << 1, /* right half of a wide character; cp = 0 */
    AIR_CELL_WRAPPED = 1u << 2,     /* set on the LAST cell of a row that soft-wrapped */
};
/* Combining marks: each cell carries a mark-sequence id (0 = none) into the terminal's interned
 * table; cp stays the base character. Read the marks with air_term_marks(). */
#define AIR_MAX_MARKS 3u      /* marks kept per cell; further marks are dropped */
#define AIR_MARK_IDS 4095u    /* distinct mark sequences per terminal; when full, new ones are dropped */

/* 12-byte cell. The field layout is PRIVATE: read it only through the air_cell_* accessors below;
 * construct/mutate it through src/core/internal.h. Three uint32 words (shifts and masks):
 *   w[0]: bits 0..20 code point (0 = empty), bit 21 WIDE, 22 WIDE_SPACER, 23 WRAPPED, 24..31 attrs
 *   w[1]: bits 0..25 fg colour (kind << 24 | payload), bits 26..31 mark id bits 0..5
 *   w[2]: bits 0..25 bg colour,                          bits 26..31 mark id bits 6..11
 * An all-default blank cell is all-zero bytes (memset clears are valid). */
typedef struct air_cell {
    uint32_t w_[3]; /* private */
} air_cell;
#define AIR_CELL_CP_MASK 0x1fffffu
#define AIR_CELL_FLAG_SHIFT 21u
#define AIR_CELL_FLAG_MASK 0x7u
#define AIR_CELL_ATTR_SHIFT 24u
#define AIR_CELL_COLOR_MASK 0x3ffffffu
#define AIR_CELL_MARK_SHIFT 26u
_Static_assert(sizeof(air_cell) == 12, "air_cell must be 12 bytes");
_Static_assert((AIR_CELL_FLAG_MASK << AIR_CELL_FLAG_SHIFT) == 0x00e00000u, "flag bits");

static inline uint32_t air_cell_cp(const air_cell *c) { return c->w_[0] & AIR_CELL_CP_MASK; }
static inline unsigned air_cell_flags(const air_cell *c) /* AIR_CELL_* bits */
{
    return (c->w_[0] >> AIR_CELL_FLAG_SHIFT) & AIR_CELL_FLAG_MASK;
}
static inline unsigned air_cell_attrs(const air_cell *c) { return c->w_[0] >> AIR_CELL_ATTR_SHIFT; }
static inline uint32_t air_cell_fg(const air_cell *c) { return c->w_[1] & AIR_CELL_COLOR_MASK; }
static inline uint32_t air_cell_bg(const air_cell *c) { return c->w_[2] & AIR_CELL_COLOR_MASK; }
static inline unsigned air_cell_mark_id(const air_cell *c)
{
    return (c->w_[1] >> AIR_CELL_MARK_SHIFT) | ((c->w_[2] >> AIR_CELL_MARK_SHIFT) << 6);
}

enum air_mode {
    AIR_MODE_CURSOR_KEYS_APP = 1u << 0, /* DECCKM */
    AIR_MODE_AUTOWRAP = 1u << 1,        /* DECAWM */
    AIR_MODE_CURSOR_VISIBLE = 1u << 2,  /* DECTCEM */
    AIR_MODE_ALT_SCREEN = 1u << 3,      /* 47/1047/1049 */
    AIR_MODE_BRACKETED_PASTE = 1u << 4, /* 2004 */
    AIR_MODE_KEYPAD_APP = 1u << 5,      /* DECKPAM */
    AIR_MODE_ORIGIN = 1u << 6,          /* DECOM */
    AIR_MODE_INSERT = 1u << 7,          /* IRM */
    AIR_MODE_LNM = 1u << 8,             /* LF also does CR */
    /* Mouse tracking: at most one of these four is set (xterm semantics). */
    AIR_MODE_MOUSE_X10 = 1u << 9,       /* 9: presses only, no modifiers */
    AIR_MODE_MOUSE_PRESS = 1u << 10,    /* 1000: press and release */
    AIR_MODE_MOUSE_DRAG = 1u << 11,     /* 1002: plus motion while a button is held */
    AIR_MODE_MOUSE_MOTION = 1u << 12,   /* 1003: plus all motion */
    /* Mouse coordinate encoding: at most one; neither = legacy X10 bytes. */
    AIR_MODE_MOUSE_SGR = 1u << 13,      /* 1006 */
    AIR_MODE_MOUSE_SGR_PIXELS = 1u << 14, /* 1016 */
    AIR_MODE_FOCUS_EVENTS = 1u << 15,   /* 1004: CSI I / CSI O on focus change */
    AIR_MODE_SYNC_OUTPUT = 1u << 16,    /* 2026: hold presentation until reset */
    AIR_MODE_ALT_SCROLL = 1u << 17,     /* 1007: wheel sends arrows on the alt screen (default on) */
};

enum air_cursor_style { AIR_CURSOR_BLOCK = 0, AIR_CURSOR_UNDERLINE = 1, AIR_CURSOR_BAR = 2 };

typedef struct air_cursor {
    uint16_t x, y;
    uint8_t style; /* enum air_cursor_style (DECSCUSR) */
    bool visible, blink;
} air_cursor;

typedef struct air_term air_term;

/* cols/rows >= 1 and <= AIR_TERM_MAX_DIM. scrollback_bytes: byte budget for history (0 = none).
 * Returns NULL on invalid size or allocation failure. */
#define AIR_TERM_MAX_DIM 4096u
air_term *air_term_new(uint16_t cols, uint16_t rows, size_t scrollback_bytes);
void air_term_free(air_term *t);

/* Consume untrusted output from the child. Any split point is valid. Never fails. */
void air_term_feed(air_term *t, const uint8_t *buf, size_t len);

/* Returns 0 on success, -1 on invalid size or allocation failure (terminal unchanged). */
int air_term_resize(air_term *t, uint16_t cols, uint16_t rows);

uint16_t air_term_cols(const air_term *t);
uint16_t air_term_rows(const air_term *t);
const air_cell *air_term_row(const air_term *t, uint16_t y); /* visible row, cols cells */
air_cursor air_term_get_cursor(const air_term *t);
uint32_t air_term_modes(const air_term *t); /* enum air_mode bitmask */
#define AIR_MODE_MOUSE_TRACKING (AIR_MODE_MOUSE_X10 | AIR_MODE_MOUSE_PRESS | AIR_MODE_MOUSE_DRAG | AIR_MODE_MOUSE_MOTION)

/* Damage: true if row y changed since last air_term_clear_damage. */
bool air_term_row_dirty(const air_term *t, uint16_t y);
void air_term_clear_damage(air_term *t);

/* Bytes the terminal wants written back to the PTY (DA, DSR/CPR...). Copies up to cap bytes
 * and removes them from the internal bounded queue. Returns bytes copied. */
size_t air_term_take_response(air_term *t, uint8_t *out, size_t cap);

/* Window title set via OSC 0/2 (UTF-8, NUL-terminated, sanitized of C0/C1). *changed is set
 * true once after each change and then cleared. Never NULL. */
const char *air_term_title(air_term *t, bool *changed);
/* Working directory reported by the program via OSC 7 (file://host/path), percent-decoded: an
 * absolute path without control characters, or "" if none was reported. *host receives the host
 * part ("" if omitted); the caller decides whether that host is this machine. */
const char *air_term_cwd(const air_term *t, const char **host);

/* Clipboard write requested by OSC 52 (the newest one; earlier unclaimed requests are dropped).
 * Returns a malloc'd buffer the caller frees and owns, or NULL if none is pending. Requests to
 * READ the clipboard (OSC 52 "?") are never answered. The caller applies its own policy. */
uint8_t *air_term_take_clipboard(air_term *t, size_t *len);

/* Bell count since last call (BEL in ground state). */
unsigned air_term_take_bell(air_term *t);

/* Scrollback history (primary screen only). Index 0 = oldest retained line.
 * *len receives the stored cell count (trailing blanks trimmed; may be < cols). */
size_t air_term_history_lines(const air_term *t);
const air_cell *air_term_history_row(const air_term *t, size_t idx, uint16_t *len);
/* Combining marks attached to cell c (visible or history row of t), in input order. Returns the
 * count (0..AIR_MAX_MARKS), writing at most cap code points to out. */
size_t air_term_marks(const air_term *t, const air_cell *c, uint32_t *out, size_t cap);

/* Unicode column width of a scalar: 0 (combining/zero-width), 1, or 2. -1 for C0/C1 controls. */
int air_wcwidth(uint32_t cp);

#endif
