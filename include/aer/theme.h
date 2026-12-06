/* Design tokens: one palette per theme drives terminal colours and all interface chrome.
 * See docs/design/DESIGN_SYSTEM.md. Colours are 0xRRGGBB. */
#ifndef AER_THEME_H
#define AER_THEME_H
#include <stdint.h>

typedef struct aer_palette {
    uint32_t ansi[256];      /* 0..15 theme, 16..255 xterm cube + greys */
    uint32_t fg, bg, cursor, cursor_text, selection;
    uint32_t match;          /* current search match background (with an accent underline) */
    /* Interface tokens */
    uint32_t surface;        /* chrome: title bar, tab strip, sidebars */
    uint32_t surface_raised; /* popovers: command palette, menus */
    uint32_t border;         /* hairlines between panes and around popovers */
    uint32_t text, text_muted, accent, accent_text, danger, focus_ring;
} aer_palette;

enum aer_theme_id { AER_THEME_DARK = 0, AER_THEME_LIGHT = 1 };

void aer_palette_init(aer_palette *p, enum aer_theme_id id);

/* WCAG 2.x contrast ratio between two colours, e.g. 4.5 for AA body text. */
double aer_contrast(uint32_t a, uint32_t b);

#endif
