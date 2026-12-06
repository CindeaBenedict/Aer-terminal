/* Design tokens: one palette per theme drives terminal colours and all interface chrome.
 * See docs/design/DESIGN_SYSTEM.md. Colours are 0xRRGGBB. */
#ifndef AIR_THEME_H
#define AIR_THEME_H
#include <stdint.h>

typedef struct air_palette {
    uint32_t ansi[256];      /* 0..15 theme, 16..255 xterm cube + greys */
    uint32_t fg, bg, cursor, cursor_text, selection;
    uint32_t match;          /* current search match background (with an accent underline) */
    /* Interface tokens */
    uint32_t surface;        /* chrome: title bar, tab strip, sidebars */
    uint32_t surface_raised; /* popovers: command palette, menus */
    uint32_t border;         /* hairlines between panes and around popovers */
    uint32_t text, text_muted, accent, accent_text, danger, focus_ring;
} air_palette;

enum air_theme_id { AIR_THEME_DARK = 0, AIR_THEME_LIGHT = 1 };

void air_palette_init(air_palette *p, enum air_theme_id id);

/* WCAG 2.x contrast ratio between two colours, e.g. 4.5 for AA body text. */
double air_contrast(uint32_t a, uint32_t b);

#endif
