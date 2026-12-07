/* aer_term: pure terminal engine (VT parser + grid + scrollback). No I/O, no platform headers.
 * Ownership: aer_term owns all cells; pointers returned by accessors are borrowed and valid
 * until the next call to aer_term_feed/resize/free on the same terminal.
 * Thread-safety: none; one owner thread. See docs/adr/0002, 0003. */
#ifndef AER_TERM_H
#define AER_TERM_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Colour encoding: bits 24..31 = kind, low 24 bits = payload. */
#define AER_COLOR_DEFAULT 0x00000000u              /* default fg or bg */
#define AER_COLOR_PALETTE(i) (0x01000000u | ((uint32_t)(i) & 0xffu))
#define AER_COLOR_RGB(r, g, b) (0x02000000u | ((uint32_t)(r) << 16) | ((uint32_t)(g) << 8) | (uint32_t)(b))
#define AER_COLOR_KIND(c) ((c) >> 24)
enum { AER_COLOR_KIND_DEFAULT = 0, AER_COLOR_KIND_PALETTE = 1, AER_COLOR_KIND_RGB = 2 };

enum aer_attr {
    AER_ATTR_BOLD = 1u << 0, AER_ATTR_DIM = 1u << 1, AER_ATTR_ITALIC = 1u << 2,
    AER_ATTR_UNDERLINE = 1u << 3, AER_ATTR_BLINK = 1u << 4, AER_ATTR_INVERSE = 1u << 5,
    AER_ATTR_HIDDEN = 1u << 6, AER_ATTR_STRIKE = 1u << 7,
};
enum aer_cell_flag {
    AER_CELL_WIDE = 1u << 0,        /* lead cell of a double-width character */
    AER_CELL_WIDE_SPACER = 1u << 1, /* right half of a wide character; cp = 0 */
    AER_CELL_EXT = 1u << 2,         /* decorations stored outside the cell (reserved; always 0 so far) */
};
/* Per-row flags (the row metadata word; bit numbers are private except these). Read them with
 * aer_term_row_flags / aer_term_history_flags. Row marks come from OSC 133 and are forgeable by
 * whatever writes to the terminal: never let them authorise an action. */
enum aer_line_flag {
    AER_LINE_WRAPPED = 1u,        /* the row soft-wrapped into the next one */
    AER_LINE_PROMPT = 1u << 4,    /* OSC 133;A */
    AER_LINE_INPUT = 1u << 5,     /* OSC 133;B */
    AER_LINE_OUTPUT = 1u << 6,    /* OSC 133;C */
    AER_LINE_DONE = 1u << 7,      /* OSC 133;D */
    AER_LINE_STATUS = 1u << 8,    /* D carried a numeric exit status (valid in *status) */
};
/* Combining marks: each cell carries a mark-sequence id (0 = none) into the terminal's interned
 * table; cp stays the base character. Read the marks with aer_term_marks(). */
#define AER_MAX_MARKS 3u      /* marks kept per cell; further marks are dropped */
#define AER_MARK_IDS 4095u    /* distinct mark sequences per terminal; when full, new ones are dropped */

/* 12-byte cell. The field layout is PRIVATE: read it only through the aer_cell_* accessors below;
 * construct/mutate it through src/core/internal.h. Three uint32 words (shifts and masks):
 *   w[0]: bits 0..20 code point (0 = empty), bit 21 WIDE, 22 WIDE_SPACER, 23 WRAPPED, 24..31 attrs
 *   w[1]: bits 0..25 fg colour (kind << 24 | payload), bits 26..31 mark id bits 0..5
 *   w[2]: bits 0..25 bg colour,                          bits 26..31 mark id bits 6..11
 * An all-default blank cell is all-zero bytes (memset clears are valid). */
typedef struct aer_cell {
    uint32_t w_[3]; /* private */
} aer_cell;
#define AER_CELL_CP_MASK 0x1fffffu
#define AER_CELL_FLAG_SHIFT 21u
#define AER_CELL_FLAG_MASK 0x7u
#define AER_CELL_ATTR_SHIFT 24u
#define AER_CELL_COLOR_MASK 0x3ffffffu
#define AER_CELL_MARK_SHIFT 26u
_Static_assert(sizeof(aer_cell) == 12, "aer_cell must be 12 bytes");
_Static_assert((AER_CELL_FLAG_MASK << AER_CELL_FLAG_SHIFT) == 0x00e00000u, "flag bits");

static inline uint32_t aer_cell_cp(const aer_cell *c) { return c->w_[0] & AER_CELL_CP_MASK; }
static inline unsigned aer_cell_flags(const aer_cell *c) /* AER_CELL_* bits */
{
    return (c->w_[0] >> AER_CELL_FLAG_SHIFT) & AER_CELL_FLAG_MASK;
}
static inline unsigned aer_cell_attrs(const aer_cell *c) { return c->w_[0] >> AER_CELL_ATTR_SHIFT; }
static inline uint32_t aer_cell_fg(const aer_cell *c) { return c->w_[1] & AER_CELL_COLOR_MASK; }
static inline uint32_t aer_cell_bg(const aer_cell *c) { return c->w_[2] & AER_CELL_COLOR_MASK; }
static inline unsigned aer_cell_mark_id(const aer_cell *c)
{
    return (c->w_[1] >> AER_CELL_MARK_SHIFT) | ((c->w_[2] >> AER_CELL_MARK_SHIFT) << 6);
}

enum aer_mode {
    AER_MODE_CURSOR_KEYS_APP = 1u << 0, /* DECCKM */
    AER_MODE_AUTOWRAP = 1u << 1,        /* DECAWM */
    AER_MODE_CURSOR_VISIBLE = 1u << 2,  /* DECTCEM */
    AER_MODE_ALT_SCREEN = 1u << 3,      /* 47/1047/1049 */
    AER_MODE_BRACKETED_PASTE = 1u << 4, /* 2004 */
    AER_MODE_KEYPAD_APP = 1u << 5,      /* DECKPAM */
    AER_MODE_ORIGIN = 1u << 6,          /* DECOM */
    AER_MODE_INSERT = 1u << 7,          /* IRM */
    AER_MODE_LNM = 1u << 8,             /* LF also does CR */
    /* Mouse tracking: at most one of these four is set (xterm semantics). */
    AER_MODE_MOUSE_X10 = 1u << 9,       /* 9: presses only, no modifiers */
    AER_MODE_MOUSE_PRESS = 1u << 10,    /* 1000: press and release */
    AER_MODE_MOUSE_DRAG = 1u << 11,     /* 1002: plus motion while a button is held */
    AER_MODE_MOUSE_MOTION = 1u << 12,   /* 1003: plus all motion */
    /* Mouse coordinate encoding: at most one; neither = legacy X10 bytes. */
    AER_MODE_MOUSE_SGR = 1u << 13,      /* 1006 */
    AER_MODE_MOUSE_SGR_PIXELS = 1u << 14, /* 1016 */
    AER_MODE_FOCUS_EVENTS = 1u << 15,   /* 1004: CSI I / CSI O on focus change */
    AER_MODE_SYNC_OUTPUT = 1u << 16,    /* 2026: hold presentation until reset */
    AER_MODE_ALT_SCROLL = 1u << 17,     /* 1007: wheel sends arrows on the alt screen (default on) */
    AER_MODE_THEME_REPORT = 1u << 18,   /* 2031: report dark/light changes (CSI ? 997 ; 1|2 n) */
};

enum aer_cursor_style { AER_CURSOR_BLOCK = 0, AER_CURSOR_UNDERLINE = 1, AER_CURSOR_BAR = 2 };

typedef struct aer_cursor {
    uint16_t x, y;
    uint8_t style; /* enum aer_cursor_style (DECSCUSR) */
    bool visible, blink;
} aer_cursor;

typedef struct aer_term aer_term;

/* cols/rows >= 1 and <= AER_TERM_MAX_DIM. scrollback_bytes: byte budget for history (0 = none).
 * Returns NULL on invalid size or allocation failure. */
#define AER_TERM_MAX_DIM 4096u
aer_term *aer_term_new(uint16_t cols, uint16_t rows, size_t scrollback_bytes);
void aer_term_free(aer_term *t);

/* Consume untrusted output from the child. Any split point is valid. Never fails. */
void aer_term_feed(aer_term *t, const uint8_t *buf, size_t len);

/* Returns 0 on success, -1 on invalid size or allocation failure (terminal unchanged). */
int aer_term_resize(aer_term *t, uint16_t cols, uint16_t rows);

uint16_t aer_term_cols(const aer_term *t);
uint16_t aer_term_rows(const aer_term *t);
const aer_cell *aer_term_row(const aer_term *t, uint16_t y); /* visible row, cols cells */
aer_cursor aer_term_get_cursor(const aer_term *t);
uint32_t aer_term_modes(const aer_term *t); /* enum aer_mode bitmask */
/* Kitty keyboard protocol flags in force on the active screen (AER_KKP_* bits, 0 = legacy). */
enum aer_kkp_flag {
    AER_KKP_DISAMBIGUATE = 1u << 0, AER_KKP_EVENT_TYPES = 1u << 1, AER_KKP_ALTERNATE_KEYS = 1u << 2,
    AER_KKP_ALL_AS_ESCAPES = 1u << 3, AER_KKP_ASSOCIATED_TEXT = 1u << 4,
};
#define AER_KKP_ALL 0x1fu
unsigned aer_term_kitty_flags(const aer_term *t);
/* xterm modifyOtherKeys level set by CSI > 4 ; n m (0 off, 1, 2). */
unsigned aer_term_modify_other_keys(const aer_term *t);
#define AER_MODE_MOUSE_TRACKING (AER_MODE_MOUSE_X10 | AER_MODE_MOUSE_PRESS | AER_MODE_MOUSE_DRAG | AER_MODE_MOUSE_MOTION)

/* Damage: true if row y changed since last aer_term_clear_damage. */
bool aer_term_row_dirty(const aer_term *t, uint16_t y);
void aer_term_clear_damage(aer_term *t);

/* Bytes the terminal wants written back to the PTY (DA, DSR/CPR...). Copies up to cap bytes
 * and removes them from the internal bounded queue. Returns bytes copied. */
size_t aer_term_take_response(aer_term *t, uint8_t *out, size_t cap);

/* Window title set via OSC 0/2 (UTF-8, NUL-terminated, sanitized of C0/C1). *changed is set
 * true once after each change and then cleared. Never NULL. */
const char *aer_term_title(aer_term *t, bool *changed);
/* Working directory reported by the program via OSC 7 (file://host/path), percent-decoded: an
 * absolute path without control characters, or "" if none was reported. *host receives the host
 * part ("" if omitted); the caller decides whether that host is this machine. */
const char *aer_term_cwd(const aer_term *t, const char **host);

/* Clipboard write requested by OSC 52 (the newest one; earlier unclaimed requests are dropped).
 * Returns a malloc'd buffer the caller frees and owns, or NULL if none is pending. Requests to
 * READ the clipboard (OSC 52 "?") are never answered. The caller applies its own policy. */
uint8_t *aer_term_take_clipboard(aer_term *t, size_t *len);

/* Desktop notification requested with OSC 9 (iTerm2), OSC 777;notify (rxvt) or OSC 99 (kitty;
 * keys i/d/p/e, chunked). Copies the newest complete one (sanitized UTF-8, NUL-terminated,
 * truncated to the caps) and returns true once per request. title may be "" (OSC 9). */
bool aer_term_take_notification(aer_term *t, char *title, size_t tcap, char *body, size_t bcap);
/* Progress reported with OSC 9;4 (ConEmu / Windows Terminal). */
enum aer_progress { AER_PROGRESS_NONE = 0, AER_PROGRESS_NORMAL = 1, AER_PROGRESS_ERROR = 2,
                    AER_PROGRESS_INDETERMINATE = 3, AER_PROGRESS_PAUSED = 4 };
/* Returns enum aer_progress; *percent 0..100. *changed is set once after each change. */
unsigned aer_term_progress(aer_term *t, unsigned *percent, bool *changed);

/* Bell count since last call (BEL in ground state). */
unsigned aer_term_take_bell(aer_term *t);

/* Scrollback history (primary screen only). Index 0 = oldest retained line.
 * *len receives the stored cell count (trailing blanks trimmed; may be < cols). */
size_t aer_term_history_lines(const aer_term *t);
const aer_cell *aer_term_history_row(const aer_term *t, size_t idx, uint16_t *len);
/* Row flags (enum aer_line_flag, public bits only) of screen row y of the ACTIVE grid, or of
 * history line idx. *status (may be NULL) receives the OSC 133;D exit status clamped to 0..255,
 * or 0 when AER_LINE_STATUS is clear. Out-of-range y / idx return 0. */
uint32_t aer_term_row_flags(const aer_term *t, uint16_t y, uint8_t *status);
uint32_t aer_term_history_flags(const aer_term *t, size_t idx, uint8_t *status);
/* Combining marks attached to cell c (visible or history row of t), in input order. Returns the
 * count (0..AER_MAX_MARKS), writing at most cap code points to out. */
size_t aer_term_marks(const aer_term *t, const aer_cell *c, uint32_t *out, size_t cap);

/* Colour slots: palette 0..255, then default foreground, background and cursor. */
enum { AER_COLOR_SLOT_FG = 256, AER_COLOR_SLOT_BG = 257, AER_COLOR_SLOT_CURSOR = 258, AER_COLOR_SLOTS = 259 };
/* Base colours (0xRRGGBB per slot) from the front end's theme, and whether it is dark. Programs
 * query them with OSC 4/10/11/12 and CSI ? 996 n. If mode 2031 is set and darkness changes, a
 * theme report is queued. Overrides set by the program stay in force. */
void aer_term_set_base_colors(aer_term *t, const uint32_t base[AER_COLOR_SLOTS], bool dark);
/* Override generation: changes whenever the program sets or resets a colour (0 = never). */
uint32_t aer_term_color_gen(const aer_term *t);
/* True and *rgb set if the program overrode slot (OSC 4/10/11/12). */
bool aer_term_color_override(const aer_term *t, unsigned slot, uint32_t *rgb);

/* Unicode column width of a scalar: 0 (combining/zero-width), 1, or 2. -1 for C0/C1 controls. */
int aer_wcwidth(uint32_t cp);

#endif
