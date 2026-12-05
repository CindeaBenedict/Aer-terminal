/* Design tokens: one palette per theme drives terminal colours and all interface chrome.
 * See docs/design/DESIGN_SYSTEM.md. Colours are 0xRRGGBB. */
#ifndef NT_THEME_H
#define NT_THEME_H
#include <stdint.h>

typedef struct nt_palette {
    uint32_t ansi[256];      /* 0..15 theme, 16..255 xterm cube + greys */
    uint32_t fg, bg, cursor, cursor_text, selection;
    /* Interface tokens */
    uint32_t surface;        /* chrome: title bar, tab strip, sidebars */
    uint32_t surface_raised; /* popovers: command palette, menus */
    uint32_t border;         /* hairlines between panes and around popovers */
    uint32_t text, text_muted, accent, accent_text, danger, focus_ring;
} nt_palette;

enum nt_theme_id { NT_THEME_DARK = 0, NT_THEME_LIGHT = 1 };

void nt_palette_init(nt_palette *p, enum nt_theme_id id);

/* WCAG 2.x contrast ratio between two colours, e.g. 4.5 for AA body text. */
double nt_contrast(uint32_t a, uint32_t b);

#endif
