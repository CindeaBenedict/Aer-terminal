/* aer_core internals. Layering: parser.c (bytes -> actions) -> dispatch.c (sequence semantics)
 * -> grid.c (cells, scrolling, scrollback). term.c is the public API. */
#ifndef AER_CORE_INTERNAL_H
#define AER_CORE_INTERNAL_H
#include "aer/term.h"

/* Cell construction and mutation (the layout is private to term.h). A freshly made cell has
 * mark id 0. Inputs are masked to their fields: cp < 2^21, colours < 2^26 (kind <= 2), flags are
 * AER_CELL_* bits, attrs fit 8 bits. */
static inline aer_cell aer_cell_make(uint32_t cp, unsigned flags, unsigned attrs, uint32_t fg, uint32_t bg)
{
    aer_cell c;
    c.w_[0] = (cp & AER_CELL_CP_MASK) | ((flags & AER_CELL_FLAG_MASK) << AER_CELL_FLAG_SHIFT) |
              ((attrs & 0xffu) << AER_CELL_ATTR_SHIFT);
    c.w_[1] = fg & AER_CELL_COLOR_MASK;
    c.w_[2] = bg & AER_CELL_COLOR_MASK;
    return c;
}
/* Replace the AER_CELL_* flag bits only; every other field (incl. the mark id) is preserved. */
static inline void aer_cell_set_flags(aer_cell *c, unsigned flags)
{
    c->w_[0] = (c->w_[0] & ~(AER_CELL_FLAG_MASK << AER_CELL_FLAG_SHIFT)) |
               ((flags & AER_CELL_FLAG_MASK) << AER_CELL_FLAG_SHIFT);
}
static inline void aer_cell_set_cp(aer_cell *c, uint32_t cp)
{
    c->w_[0] = (c->w_[0] & ~AER_CELL_CP_MASK) | (cp & AER_CELL_CP_MASK);
}
static inline void aer_cell_set_mark_id(aer_cell *c, unsigned id) /* id <= AER_MARK_IDS */
{
    c->w_[1] = (c->w_[1] & AER_CELL_COLOR_MASK) | ((id & 63u) << AER_CELL_MARK_SHIFT);
    c->w_[2] = (c->w_[2] & AER_CELL_COLOR_MASK) | (((id >> 6) & 63u) << AER_CELL_MARK_SHIFT);
}

#define AER_MAX_PARAMS 32u
#define AER_OSC_MAX 4096u
#define AER_OSC52_MAX (4u << 20) /* OSC 52 only: base64 bytes kept on the heap (3 MiB decoded) */
#define AER_RESP_MAX 1024u /* replies queued for the child (colour queries can be several at once) */
#define AER_TITLE_MAX 256u /* bytes, excluding NUL */
#define AER_CWD_MAX 1024u  /* OSC 7 path bytes, excluding NUL */
#define AER_HOST_MAX 255u  /* OSC 7 host bytes, excluding NUL */
#define AER_KKP_DEPTH 16u
#define AER_NOTE_TITLE_MAX 256u /* notification summary bytes, excluding NUL */
#define AER_NOTE_BODY_MAX 1024u  /* notification body bytes, excluding NUL */  /* kitty keyboard flag stack entries per screen */

/* Row metadata word (screen: *aer_row_meta(g, y); history: aer_sbline.meta). Bits 0/1 are private to the
 * core, 4..8 are the public AER_LINE_* marks (OSC 133), 16..23 the exit status of a D mark.
 * All other bits are reserved and zero. */
#define AER_ROW_WRAPPED 1u /* == AER_LINE_WRAPPED */
#define AER_ROW_PADDED 2u  /* last cell is wide-character padding, not content */
#define AER_ROW_EXT 4u     /* reserved: row has decorations (unused so far) */
#define AER_ROW_SEM_MASK 0x1f0u /* PROMPT|INPUT|OUTPUT|DONE|STATUS */
#define AER_ROW_STATUS_SHIFT 16u
#define AER_ROW_STATUS_MASK 0xff0000u
#define AER_ROW_PUBLIC (AER_ROW_WRAPPED | AER_ROW_SEM_MASK)
#define AER_ROW_LAST_CELL (AER_ROW_WRAPPED | AER_ROW_PADDED) /* bits that depend on the last cell */

typedef struct aer_grid {
    aer_cell *cells; /* rows*cols */
    aer_cell **rows; /* row-pointer ring: rotated on scroll, no cell copying */
    uint32_t *meta;  /* row metadata by PHYSICAL row, so scrolling moves only the row pointers;
                      * read it through aer_row_meta (same allocation as rows) */
    uint64_t rmul;   /* floor(2^36 / cols) + 1: physical row = (cell offset * rmul) >> 36 */
} aer_grid;

/* Metadata word of screen row y of g. A row's cell offset is y*cols exactly, with y, cols <= 2^12,
 * and cols*rmul = 2^36 + e with 0 < e <= cols, so the product is y*2^36 + y*e with y*e < 2^24:
 * the shift yields y with no division (checked exhaustively by test_row_index). */
static inline uint64_t aer_row_rmul(unsigned cols) { return ((uint64_t)1 << 36) / cols + 1; }
static inline size_t aer_row_index(size_t off, uint64_t rmul) { return (size_t)(((uint64_t)off * rmul) >> 36); }
static inline uint32_t *aer_row_meta(const aer_grid *g, unsigned y)
{
    return &g->meta[aer_row_index((size_t)(g->rows[y] - g->cells), g->rmul)];
}

/* Scrollback: one circular cell arena + one index ring, both allocated once (first push).
 * Positions are virtual (monotonic uint64 cell counters); physical offset = pos % ccap. A line
 * never straddles the physical end: if it would, its start skips to the next lap.
 * Invariants (checked by test_sb_model): count <= nmax; the live lines are lines[head..head+count)
 * in age order with non-decreasing starts; for every live line L, start(L) + len(L) + nspan(L) <= tail and
 * tail - start(oldest) <= ccap, hence live lines never overlap physically;
 * used = ccap*sizeof(aer_cell) + nmax*sizeof(aer_sbline) <= budget (exact, constant after setup). */
typedef struct aer_sbline {
    uint64_t start; /* virtual cell position */
    uint16_t len;   /* cells; 0 = blank line */
    uint16_t nspan; /* decoration span records after the cells (always 0 so far) */
    uint32_t meta;  /* row metadata word */
} aer_sbline;
_Static_assert(sizeof(aer_sbline) == 16, "aer_sbline must be 16 bytes");

typedef struct aer_scrollback {
    aer_cell *cells;    /* arena, ccap cells */
    aer_sbline *lines;  /* index ring, nmax entries */
    size_t ccap, nmax;
    size_t head, count;
    uint64_t tail;     /* virtual end of the newest line */
    size_t budget, used;
} aer_scrollback;

/* Interned combining-mark sequences: id i (1..n) -> seq[i-1]. Grows to at most AER_MARK_IDS
 * entries (64 KiB) and is never shrunk during the terminal's life, so ids in scrollback stay
 * valid. Open-addressing hash of 8192 uint16 slots (load <= 0.5). */
typedef struct aer_markseq { uint32_t cp[AER_MAX_MARKS]; uint32_t n; } aer_markseq;
typedef struct aer_marks {
    aer_markseq *seq;
    uint16_t *hash; /* AER_MARK_HASH slots, 0 = empty, else id */
    unsigned n, cap;
} aer_marks;
#define AER_MARK_HASH 8192u
#define AER_MARK_PROBES 32u /* max linear-probe steps per lookup/insert */

typedef struct aer_saved {
    uint16_t x, y;
    uint32_t fg, bg;
    uint16_t attrs;
    bool wrap, origin;
    uint8_t g[2], gl; /* charsets (DECSC saves them) */
} aer_saved;

enum { PS_GROUND, PS_ESC, PS_ESC_INTER, PS_CSI_ENTRY, PS_CSI_PARAM, PS_CSI_INTER, PS_CSI_IGNORE,
       PS_OSC, PS_STR_IGNORE, PS_DCS };

typedef struct aer_parser {
    uint8_t state;
    uint8_t u_need, u_lo, u_hi; /* UTF-8 decoder */
    uint32_t u_cp;
    uint8_t priv, ninter, inter[2];
    uint8_t nparams;
    bool have_cur, cur_sub, overflow;
    uint32_t cur;
    uint16_t params[AER_MAX_PARAMS];
    uint32_t sub_mask; /* bit i: params[i] was introduced by ':' */
    uint16_t osc_len;
    bool osc_overflow;
    bool osc_bel; /* the OSC being dispatched ended with BEL (replies mirror it), else ST */
    uint8_t osc[AER_OSC_MAX];
    uint8_t *osc_ext;          /* OSC 52 beyond AER_OSC_MAX; freed when the sequence ends */
    size_t osc_ext_len, osc_ext_cap;
} aer_parser;

/* Record of the most recent sequence we recognised syntactically but do not implement. */
typedef struct aer_unsupported {
    uint64_t count;
    char kind; /* 'C' CSI, 'E' ESC, 'O' OSC, 'M' DEC mode, 'S' SGR */
    uint8_t priv, inter, final;
    uint16_t first_param;
} aer_unsupported;

struct aer_term {
    uint16_t cols, rows;
    aer_grid grid[2];
    int cur; /* 0 primary, 1 alternate */
    uint8_t *dirty;
    uint16_t cx, cy;
    bool pending_wrap;
    uint16_t top, bot; /* scroll region, inclusive */
    uint32_t pen_fg, pen_bg;
    uint16_t pen_attrs;
    uint8_t g[2];  /* G0/G1 designation: 0 ASCII, 1 DEC special graphics */
    uint8_t gl;    /* active set: 0 = G0 (SI), 1 = G1 (SO) */
    uint32_t modes;
    uint8_t cursor_style;
    bool cursor_blink;
    aer_saved saved[2];
    uint8_t *tabs;
    aer_scrollback sb;
    aer_parser p;
    uint8_t resp[AER_RESP_MAX];
    size_t resp_head, resp_len;
    char title[AER_TITLE_MAX + 1];
    bool title_changed;
    char cwd[AER_CWD_MAX + 1];   /* OSC 7 working directory ("" = not reported) */
    char cwd_host[AER_HOST_MAX + 1];
    uint8_t *clip;   /* decoded OSC 52 payload waiting for aer_term_take_clipboard */
    size_t clip_len;
    unsigned bell;
    aer_unsupported unsup;
    aer_marks marks;
    /* Kitty keyboard protocol: current flags and a bounded stack of earlier values, one set per
     * screen (index = cur). A push onto a full stack evicts the oldest entry (spec). */
    uint8_t kkp_flags[2];
    uint8_t kkp_stack[2][AER_KKP_DEPTH];
    uint8_t kkp_n[2];
    uint8_t modify_other_keys; /* xterm modifyOtherKeys level 0..2 (CSI > 4 ; n m) */
    /* Colours (0xRRGGBB) by slot (palette 0..255, then fg, bg, cursor): base from the front end,
     * overrides set by OSC 4/10/11/12 (bit set in col_set), cleared by OSC 104/110..112 and RIS. */
    uint32_t col_base[AER_COLOR_SLOTS];
    uint32_t col_ovr[AER_COLOR_SLOTS];
    uint32_t col_set[(AER_COLOR_SLOTS + 31) / 32];
    uint32_t col_gen; /* bumped on every override change */
    bool col_dark;    /* theme is dark (mode 2031 / CSI ? 996 n) */
    struct aer_note *note; /* desktop notification being assembled / waiting; NULL until first use */
    uint8_t prog_state, prog_value; /* OSC 9;4 progress (enum aer_progress, 0..100) */
    bool prog_changed;
};

typedef struct aer_note {
    char title[AER_NOTE_TITLE_MAX + 1], body[AER_NOTE_BODY_MAX + 1];
    size_t tlen, blen;
    char id[33];  /* OSC 99 i= of the notification being assembled */
    bool open;    /* OSC 99 chunks pending (d=0 seen) */
    bool ready;   /* complete, waiting for aer_term_take_notification */
} aer_note;

/* parser.c */
void aer_parser_feed(aer_term *t, const uint8_t *p, size_t n);

/* dispatch.c */
void aer_do_execute(aer_term *t, uint8_t c);
void aer_do_esc(aer_term *t, uint8_t inter0, uint8_t ninter, uint8_t final);
void aer_do_csi(aer_term *t, uint8_t final);
void aer_do_osc(aer_term *t);
void aer_do_dcs(aer_term *t); /* DCS payload (after ESC P, before ST) is in p->osc[0..osc_len) */
void aer_osc_end(aer_parser *p);
void aer_reset_state(aer_term *t); /* RIS */
void aer_note_unsupported(aer_term *t, char kind, uint8_t priv, uint8_t inter, uint8_t final, uint16_t p0);

/* grid.c */
int aer_grid_alloc(aer_grid *g, uint16_t cols, uint16_t rows);
void aer_grid_free(aer_grid *g);
void aer_grid_print_ascii(aer_term *t, const uint8_t *s, size_t n);
void aer_grid_print(aer_term *t, uint32_t cp);
/* Ground-state fast path: prints the longest prefix of s made of printable ASCII and complete,
 * valid UTF-8 sequences (same validity rules as the parser's decoder), exactly as feeding it
 * through the state machine would. Returns the bytes consumed (0 if the fast path does not apply). */
size_t aer_grid_print_text(aer_term *t, const uint8_t *s, size_t n);
void aer_marks_free(aer_marks *m);
uint32_t aer_dec_graphics(uint8_t c); /* DEC special graphics -> Unicode (identity outside 0x5f..0x7e) */
void aer_grid_linefeed(aer_term *t);   /* IND */
void aer_grid_reverse_index(aer_term *t);
void aer_grid_scroll_up(aer_term *t, uint16_t top, uint16_t bot, uint16_t n, bool to_history);
void aer_grid_scroll_down(aer_term *t, uint16_t top, uint16_t bot, uint16_t n);
void aer_grid_erase(aer_term *t, uint16_t y, uint16_t x0, uint16_t x1); /* [x0,x1) */
void aer_grid_insert_cells(aer_term *t, uint16_t n);
void aer_grid_delete_cells(aer_term *t, uint16_t n);
void aer_grid_clear_screen(aer_term *t, int which);
void aer_grid_mark_all_dirty(aer_term *t);
void aer_sb_push(aer_term *t, const aer_cell *row, uint32_t meta);
size_t aer_row_trim(const aer_cell *row, size_t n); /* length without trailing blank cells */
void aer_sb_clear(aer_scrollback *sb);
void aer_sb_reset(aer_scrollback *sb); /* drop history, keep storage */
const aer_cell *aer_sb_line(const aer_scrollback *sb, size_t idx, uint16_t *len); /* idx < count */
uint32_t aer_sb_meta(const aer_scrollback *sb, size_t idx); /* idx < count */
int aer_grid_resize(aer_term *t, uint16_t cols, uint16_t rows);
void aer_tabs_reset(aer_term *t);
extern bool aer_test_no_text_fastpath; /* test hook: differential testing of aer_grid_print_text */
extern unsigned aer_test_fail_alloc; /* test hook: fail the Nth setup/resize allocation (0 = off) */

/* term.c */
void aer_resp_push(aer_term *t, const char *s, size_t n);

/* Test hook (not part of public API): unsupported-sequence record. */
const aer_unsupported *aer_term_unsupported(const aer_term *t);

#endif
