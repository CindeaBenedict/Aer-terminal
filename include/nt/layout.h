/* Pane tree for one tab: binary splits with ratios, stored in a fixed node array.
 * Pure geometry and topology; panes are identified by caller-owned ids (e.g. session index).
 * Serializes to a compact text form for layout presets and session restore:
 *   leaf: "p<id>"   split: "h(<ratio>,<a>,<b>)" side by side, "v(<ratio>,<a>,<b>)" stacked. */
#ifndef NT_LAYOUT_H
#define NT_LAYOUT_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NT_LAYOUT_MAX_PANES 64
#define NT_LAYOUT_MAX_NODES (2 * NT_LAYOUT_MAX_PANES - 1)

enum nt_split { NT_SPLIT_H = 0 /* left|right */, NT_SPLIT_V = 1 /* top/bottom */ };
enum nt_dir { NT_DIR_LEFT, NT_DIR_RIGHT, NT_DIR_UP, NT_DIR_DOWN };

typedef struct nt_rect { int x, y, w, h; } nt_rect;

typedef struct nt_lnode {
    int16_t parent, a, b; /* -1 = none; leaf has a = b = -1 */
    uint8_t split;        /* enum nt_split (internal nodes) */
    bool used;
    float ratio;          /* share of first child, 0.05..0.95 */
    uint32_t pane;        /* leaf payload */
} nt_lnode;

typedef struct nt_layout {
    nt_lnode n[NT_LAYOUT_MAX_NODES];
    int16_t root, focus;  /* focus: a leaf node index */
    int16_t zoomed;       /* leaf shown full-size, or -1 */
} nt_layout;

void nt_layout_init(nt_layout *l, uint32_t first_pane);
size_t nt_layout_count(const nt_layout *l); /* number of panes */
/* Split the focused pane; the new pane gets focus. Returns 0 or -1 (full). */
int nt_layout_split(nt_layout *l, enum nt_split s, uint32_t new_pane);
/* Remove the focused pane (not the last). Focus moves to its sibling subtree. */
int nt_layout_close_focused(nt_layout *l);
/* Remove a specific pane wherever it is. */
int nt_layout_remove(nt_layout *l, uint32_t pane);
uint32_t nt_layout_focused(const nt_layout *l);
bool nt_layout_focus_pane(nt_layout *l, uint32_t pane);
/* Move focus to the nearest pane in a direction given the current geometry. */
bool nt_layout_focus_dir(nt_layout *l, nt_rect area, int gap, enum nt_dir d);
/* Grow/shrink the focused pane along a direction by delta (fraction of parent, e.g. 0.05). */
bool nt_layout_resize(nt_layout *l, enum nt_dir d, float delta);
/* Swap the focused pane with its neighbour in a direction (keyboard pane rearrangement). */
bool nt_layout_swap_dir(nt_layout *l, nt_rect area, int gap, enum nt_dir d);
void nt_layout_toggle_zoom(nt_layout *l);
/* Equalize all ratios. */
void nt_layout_balance(nt_layout *l);

typedef struct nt_pane_rect { uint32_t pane; nt_rect r; } nt_pane_rect;
/* Compute pane rectangles (gap = border width between panes). Returns count. */
size_t nt_layout_rects(const nt_layout *l, nt_rect area, int gap, nt_pane_rect *out, size_t cap);

/* Text form. Returns length written (excluding NUL) or 0 if cap is too small. */
size_t nt_layout_save(const nt_layout *l, char *out, size_t cap);
/* Parse text form. Pane ids are taken from the text. Returns 0 or -1 (invalid; l unchanged). */
int nt_layout_load(nt_layout *l, const char *text);

#endif
