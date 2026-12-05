/* nt_core internals. Layering: parser.c (bytes -> actions) -> dispatch.c (sequence semantics)
 * -> grid.c (cells, scrolling, scrollback). term.c is the public API. */
#ifndef NT_CORE_INTERNAL_H
#define NT_CORE_INTERNAL_H
#include "nt/term.h"

#define NT_MAX_PARAMS 32u
#define NT_OSC_MAX 4096u
#define NT_RESP_MAX 256u
#define NT_TITLE_MAX 256u /* bytes, excluding NUL */

typedef struct nt_grid {
    nt_cell *cells; /* rows*cols */
    nt_cell **rows; /* row-pointer ring: rotated on scroll, no cell copying */
} nt_grid;

/* Scrollback: one circular cell arena + one index ring, both allocated once (first push).
 * Positions are virtual (monotonic uint64 cell counters); physical offset = pos % ccap. A line
 * never straddles the physical end: if it would, its start skips to the next lap.
 * Invariants (checked by test_sb_model): count <= nmax; the live lines are lines[head..head+count)
 * in age order with non-decreasing starts; for every live line L, start(L) + len(L) <= tail and
 * tail - start(oldest) <= ccap, hence live lines never overlap physically;
 * used = ccap*sizeof(nt_cell) + nmax*sizeof(nt_sbline) <= budget (exact, constant after setup). */
typedef struct nt_sbline {
    uint64_t start; /* virtual cell position */
    uint16_t len;   /* cells; 0 = blank line */
} nt_sbline;

typedef struct nt_scrollback {
    nt_cell *cells;    /* arena, ccap cells */
    nt_sbline *lines;  /* index ring, nmax entries */
    size_t ccap, nmax;
    size_t head, count;
    uint64_t tail;     /* virtual end of the newest line */
    size_t budget, used;
} nt_scrollback;

/* Interned combining-mark sequences: id i (1..n) -> seq[i-1]. Grows to at most NT_MARK_IDS
 * entries (64 KiB) and is never shrunk during the terminal's life, so ids in scrollback stay
 * valid. Open-addressing hash of 8192 uint16 slots (load <= 0.5). */
typedef struct nt_markseq { uint32_t cp[NT_MAX_MARKS]; uint32_t n; } nt_markseq;
typedef struct nt_marks {
    nt_markseq *seq;
    uint16_t *hash; /* NT_MARK_HASH slots, 0 = empty, else id */
    unsigned n, cap;
} nt_marks;
#define NT_MARK_HASH 8192u
#define NT_MARK_PROBES 32u /* max linear-probe steps per lookup/insert */

typedef struct nt_saved {
    uint16_t x, y;
    uint32_t fg, bg;
    uint16_t attrs;
    bool wrap, origin;
    uint8_t g[2], gl; /* charsets (DECSC saves them) */
} nt_saved;

enum { PS_GROUND, PS_ESC, PS_ESC_INTER, PS_CSI_ENTRY, PS_CSI_PARAM, PS_CSI_INTER, PS_CSI_IGNORE,
       PS_OSC, PS_STR_IGNORE };

typedef struct nt_parser {
    uint8_t state;
    uint8_t u_need, u_lo, u_hi; /* UTF-8 decoder */
    uint32_t u_cp;
    uint8_t priv, ninter, inter[2];
    uint8_t nparams;
    bool have_cur, cur_sub, overflow;
    uint32_t cur;
    uint16_t params[NT_MAX_PARAMS];
    uint32_t sub_mask; /* bit i: params[i] was introduced by ':' */
    uint16_t osc_len;
    bool osc_overflow;
    uint8_t osc[NT_OSC_MAX];
} nt_parser;

/* Record of the most recent sequence we recognised syntactically but do not implement. */
typedef struct nt_unsupported {
    uint64_t count;
    char kind; /* 'C' CSI, 'E' ESC, 'O' OSC, 'M' DEC mode, 'S' SGR */
    uint8_t priv, inter, final;
    uint16_t first_param;
} nt_unsupported;

struct nt_term {
    uint16_t cols, rows;
    nt_grid grid[2];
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
    nt_saved saved[2];
    uint8_t *tabs;
    nt_scrollback sb;
    nt_parser p;
    uint8_t resp[NT_RESP_MAX];
    size_t resp_head, resp_len;
    char title[NT_TITLE_MAX + 1];
    bool title_changed;
    unsigned bell;
    nt_unsupported unsup;
    nt_marks marks;
};

/* parser.c */
void nt_parser_feed(nt_term *t, const uint8_t *p, size_t n);

/* dispatch.c */
void nt_do_execute(nt_term *t, uint8_t c);
void nt_do_esc(nt_term *t, uint8_t inter0, uint8_t ninter, uint8_t final);
void nt_do_csi(nt_term *t, uint8_t final);
void nt_do_osc(nt_term *t);
void nt_reset_state(nt_term *t); /* RIS */
void nt_note_unsupported(nt_term *t, char kind, uint8_t priv, uint8_t inter, uint8_t final, uint16_t p0);

/* grid.c */
int nt_grid_alloc(nt_grid *g, uint16_t cols, uint16_t rows);
void nt_grid_free(nt_grid *g);
void nt_grid_print_ascii(nt_term *t, const uint8_t *s, size_t n);
void nt_grid_print(nt_term *t, uint32_t cp);
void nt_marks_free(nt_marks *m);
uint32_t nt_dec_graphics(uint8_t c); /* DEC special graphics -> Unicode (identity outside 0x5f..0x7e) */
void nt_grid_linefeed(nt_term *t);   /* IND */
void nt_grid_reverse_index(nt_term *t);
void nt_grid_scroll_up(nt_term *t, uint16_t top, uint16_t bot, uint16_t n, bool to_history);
void nt_grid_scroll_down(nt_term *t, uint16_t top, uint16_t bot, uint16_t n);
void nt_grid_erase(nt_term *t, uint16_t y, uint16_t x0, uint16_t x1); /* [x0,x1) */
void nt_grid_insert_cells(nt_term *t, uint16_t n);
void nt_grid_delete_cells(nt_term *t, uint16_t n);
void nt_grid_clear_screen(nt_term *t, int which);
void nt_grid_mark_all_dirty(nt_term *t);
void nt_sb_push(nt_term *t, const nt_cell *row);
size_t nt_row_trim(const nt_cell *row, size_t n); /* length without trailing blank cells */
void nt_sb_clear(nt_scrollback *sb);
void nt_sb_reset(nt_scrollback *sb); /* drop history, keep storage */
const nt_cell *nt_sb_line(const nt_scrollback *sb, size_t idx, uint16_t *len); /* idx < count */
int nt_grid_resize(nt_term *t, uint16_t cols, uint16_t rows);
void nt_tabs_reset(nt_term *t);

/* term.c */
void nt_resp_push(nt_term *t, const char *s, size_t n);

/* Test hook (not part of public API): unsupported-sequence record. */
const nt_unsupported *nt_term_unsupported(const nt_term *t);

#endif
