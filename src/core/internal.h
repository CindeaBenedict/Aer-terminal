/* air_core internals. Layering: parser.c (bytes -> actions) -> dispatch.c (sequence semantics)
 * -> grid.c (cells, scrolling, scrollback). term.c is the public API. */
#ifndef AIR_CORE_INTERNAL_H
#define AIR_CORE_INTERNAL_H
#include "air/term.h"

/* Cell construction and mutation (the layout is private to term.h). A freshly made cell has
 * mark id 0. Inputs are masked to their fields: cp < 2^21, colours < 2^26 (kind <= 2), flags are
 * AIR_CELL_* bits, attrs fit 8 bits. */
static inline air_cell air_cell_make(uint32_t cp, unsigned flags, unsigned attrs, uint32_t fg, uint32_t bg)
{
    air_cell c;
    c.w_[0] = (cp & AIR_CELL_CP_MASK) | ((flags & AIR_CELL_FLAG_MASK) << AIR_CELL_FLAG_SHIFT) |
              ((attrs & 0xffu) << AIR_CELL_ATTR_SHIFT);
    c.w_[1] = fg & AIR_CELL_COLOR_MASK;
    c.w_[2] = bg & AIR_CELL_COLOR_MASK;
    return c;
}
/* Replace the AIR_CELL_* flag bits only; every other field (incl. the mark id) is preserved. */
static inline void air_cell_set_flags(air_cell *c, unsigned flags)
{
    c->w_[0] = (c->w_[0] & ~(AIR_CELL_FLAG_MASK << AIR_CELL_FLAG_SHIFT)) |
               ((flags & AIR_CELL_FLAG_MASK) << AIR_CELL_FLAG_SHIFT);
}
static inline void air_cell_set_cp(air_cell *c, uint32_t cp)
{
    c->w_[0] = (c->w_[0] & ~AIR_CELL_CP_MASK) | (cp & AIR_CELL_CP_MASK);
}
static inline void air_cell_set_mark_id(air_cell *c, unsigned id) /* id <= AIR_MARK_IDS */
{
    c->w_[1] = (c->w_[1] & AIR_CELL_COLOR_MASK) | ((id & 63u) << AIR_CELL_MARK_SHIFT);
    c->w_[2] = (c->w_[2] & AIR_CELL_COLOR_MASK) | (((id >> 6) & 63u) << AIR_CELL_MARK_SHIFT);
}

#define AIR_MAX_PARAMS 32u
#define AIR_OSC_MAX 4096u
#define AIR_OSC52_MAX (4u << 20) /* OSC 52 only: base64 bytes kept on the heap (3 MiB decoded) */
#define AIR_RESP_MAX 256u
#define AIR_TITLE_MAX 256u /* bytes, excluding NUL */
#define AIR_CWD_MAX 1024u  /* OSC 7 path bytes, excluding NUL */
#define AIR_HOST_MAX 255u  /* OSC 7 host bytes, excluding NUL */

typedef struct air_grid {
    air_cell *cells; /* rows*cols */
    air_cell **rows; /* row-pointer ring: rotated on scroll, no cell copying */
} air_grid;

/* Scrollback: one circular cell arena + one index ring, both allocated once (first push).
 * Positions are virtual (monotonic uint64 cell counters); physical offset = pos % ccap. A line
 * never straddles the physical end: if it would, its start skips to the next lap.
 * Invariants (checked by test_sb_model): count <= nmax; the live lines are lines[head..head+count)
 * in age order with non-decreasing starts; for every live line L, start(L) + len(L) <= tail and
 * tail - start(oldest) <= ccap, hence live lines never overlap physically;
 * used = ccap*sizeof(air_cell) + nmax*sizeof(air_sbline) <= budget (exact, constant after setup). */
typedef struct air_sbline {
    uint64_t start; /* virtual cell position */
    uint16_t len;   /* cells; 0 = blank line */
} air_sbline;

typedef struct air_scrollback {
    air_cell *cells;    /* arena, ccap cells */
    air_sbline *lines;  /* index ring, nmax entries */
    size_t ccap, nmax;
    size_t head, count;
    uint64_t tail;     /* virtual end of the newest line */
    size_t budget, used;
} air_scrollback;

/* Interned combining-mark sequences: id i (1..n) -> seq[i-1]. Grows to at most AIR_MARK_IDS
 * entries (64 KiB) and is never shrunk during the terminal's life, so ids in scrollback stay
 * valid. Open-addressing hash of 8192 uint16 slots (load <= 0.5). */
typedef struct air_markseq { uint32_t cp[AIR_MAX_MARKS]; uint32_t n; } air_markseq;
typedef struct air_marks {
    air_markseq *seq;
    uint16_t *hash; /* AIR_MARK_HASH slots, 0 = empty, else id */
    unsigned n, cap;
} air_marks;
#define AIR_MARK_HASH 8192u
#define AIR_MARK_PROBES 32u /* max linear-probe steps per lookup/insert */

typedef struct air_saved {
    uint16_t x, y;
    uint32_t fg, bg;
    uint16_t attrs;
    bool wrap, origin;
    uint8_t g[2], gl; /* charsets (DECSC saves them) */
} air_saved;

enum { PS_GROUND, PS_ESC, PS_ESC_INTER, PS_CSI_ENTRY, PS_CSI_PARAM, PS_CSI_INTER, PS_CSI_IGNORE,
       PS_OSC, PS_STR_IGNORE };

typedef struct air_parser {
    uint8_t state;
    uint8_t u_need, u_lo, u_hi; /* UTF-8 decoder */
    uint32_t u_cp;
    uint8_t priv, ninter, inter[2];
    uint8_t nparams;
    bool have_cur, cur_sub, overflow;
    uint32_t cur;
    uint16_t params[AIR_MAX_PARAMS];
    uint32_t sub_mask; /* bit i: params[i] was introduced by ':' */
    uint16_t osc_len;
    bool osc_overflow;
    uint8_t osc[AIR_OSC_MAX];
    uint8_t *osc_ext;          /* OSC 52 beyond AIR_OSC_MAX; freed when the sequence ends */
    size_t osc_ext_len, osc_ext_cap;
} air_parser;

/* Record of the most recent sequence we recognised syntactically but do not implement. */
typedef struct air_unsupported {
    uint64_t count;
    char kind; /* 'C' CSI, 'E' ESC, 'O' OSC, 'M' DEC mode, 'S' SGR */
    uint8_t priv, inter, final;
    uint16_t first_param;
} air_unsupported;

struct air_term {
    uint16_t cols, rows;
    air_grid grid[2];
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
    air_saved saved[2];
    uint8_t *tabs;
    air_scrollback sb;
    air_parser p;
    uint8_t resp[AIR_RESP_MAX];
    size_t resp_head, resp_len;
    char title[AIR_TITLE_MAX + 1];
    bool title_changed;
    char cwd[AIR_CWD_MAX + 1];   /* OSC 7 working directory ("" = not reported) */
    char cwd_host[AIR_HOST_MAX + 1];
    uint8_t *clip;   /* decoded OSC 52 payload waiting for air_term_take_clipboard */
    size_t clip_len;
    unsigned bell;
    air_unsupported unsup;
    air_marks marks;
};

/* parser.c */
void air_parser_feed(air_term *t, const uint8_t *p, size_t n);

/* dispatch.c */
void air_do_execute(air_term *t, uint8_t c);
void air_do_esc(air_term *t, uint8_t inter0, uint8_t ninter, uint8_t final);
void air_do_csi(air_term *t, uint8_t final);
void air_do_osc(air_term *t);
void air_osc_end(air_parser *p);
void air_reset_state(air_term *t); /* RIS */
void air_note_unsupported(air_term *t, char kind, uint8_t priv, uint8_t inter, uint8_t final, uint16_t p0);

/* grid.c */
int air_grid_alloc(air_grid *g, uint16_t cols, uint16_t rows);
void air_grid_free(air_grid *g);
void air_grid_print_ascii(air_term *t, const uint8_t *s, size_t n);
void air_grid_print(air_term *t, uint32_t cp);
/* Ground-state fast path: prints the longest prefix of s made of printable ASCII and complete,
 * valid UTF-8 sequences (same validity rules as the parser's decoder), exactly as feeding it
 * through the state machine would. Returns the bytes consumed (0 if the fast path does not apply). */
size_t air_grid_print_text(air_term *t, const uint8_t *s, size_t n);
void air_marks_free(air_marks *m);
uint32_t air_dec_graphics(uint8_t c); /* DEC special graphics -> Unicode (identity outside 0x5f..0x7e) */
void air_grid_linefeed(air_term *t);   /* IND */
void air_grid_reverse_index(air_term *t);
void air_grid_scroll_up(air_term *t, uint16_t top, uint16_t bot, uint16_t n, bool to_history);
void air_grid_scroll_down(air_term *t, uint16_t top, uint16_t bot, uint16_t n);
void air_grid_erase(air_term *t, uint16_t y, uint16_t x0, uint16_t x1); /* [x0,x1) */
void air_grid_insert_cells(air_term *t, uint16_t n);
void air_grid_delete_cells(air_term *t, uint16_t n);
void air_grid_clear_screen(air_term *t, int which);
void air_grid_mark_all_dirty(air_term *t);
void air_sb_push(air_term *t, const air_cell *row);
size_t air_row_trim(const air_cell *row, size_t n); /* length without trailing blank cells */
void air_sb_clear(air_scrollback *sb);
void air_sb_reset(air_scrollback *sb); /* drop history, keep storage */
const air_cell *air_sb_line(const air_scrollback *sb, size_t idx, uint16_t *len); /* idx < count */
int air_grid_resize(air_term *t, uint16_t cols, uint16_t rows);
void air_tabs_reset(air_term *t);
extern bool air_test_no_text_fastpath; /* test hook: differential testing of air_grid_print_text */
extern unsigned air_test_fail_alloc; /* test hook: fail the Nth setup/resize allocation (0 = off) */

/* term.c */
void air_resp_push(air_term *t, const char *s, size_t n);

/* Test hook (not part of public API): unsupported-sequence record. */
const air_unsupported *air_term_unsupported(const air_term *t);

#endif
