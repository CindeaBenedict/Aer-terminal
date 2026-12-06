/* Pane tree for one tab: binary splits with ratios, stored in a fixed node array.
 * Pure geometry and topology; panes are identified by caller-owned ids (e.g. session index).
 * Serializes to a compact text form for layout presets and session restore:
 *   leaf: "p<id>"   split: "h(<ratio>,<a>,<b>)" side by side, "v(<ratio>,<a>,<b>)" stacked. */
#ifndef AIR_LAYOUT_H
#define AIR_LAYOUT_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AIR_LAYOUT_MAX_PANES 64
#define AIR_LAYOUT_MAX_NODES (2 * AIR_LAYOUT_MAX_PANES - 1)

enum air_split { AIR_SPLIT_H = 0 /* left|right */, AIR_SPLIT_V = 1 /* top/bottom */ };
enum air_dir { AIR_DIR_LEFT, AIR_DIR_RIGHT, AIR_DIR_UP, AIR_DIR_DOWN };

typedef struct air_rect { int x, y, w, h; } air_rect;

typedef struct air_lnode {
    int16_t parent, a, b; /* -1 = none; leaf has a = b = -1 */
    uint8_t split;        /* enum air_split (internal nodes) */
    bool used;
    float ratio;          /* share of first child, 0.05..0.95 */
    uint32_t pane;        /* leaf payload */
} air_lnode;

typedef struct air_layout {
    air_lnode n[AIR_LAYOUT_MAX_NODES];
    int16_t root, focus;  /* focus: a leaf node index */
    int16_t zoomed;       /* leaf shown full-size, or -1 */
} air_layout;

void air_layout_init(air_layout *l, uint32_t first_pane);
size_t air_layout_count(const air_layout *l); /* number of panes */
/* Split the focused pane; the new pane gets focus. Returns 0 or -1 (full). */
int air_layout_split(air_layout *l, enum air_split s, uint32_t new_pane);
/* Remove the focused pane (not the last). Focus moves to its sibling subtree. */
int air_layout_close_focused(air_layout *l);
/* Remove a specific pane wherever it is. */
int air_layout_remove(air_layout *l, uint32_t pane);
uint32_t air_layout_focused(const air_layout *l);
bool air_layout_focus_pane(air_layout *l, uint32_t pane);
/* Move focus to the nearest pane in a direction given the current geometry. */
bool air_layout_focus_dir(air_layout *l, air_rect area, int gap, enum air_dir d);
/* Grow/shrink the focused pane along a direction by delta (fraction of parent, e.g. 0.05). */
bool air_layout_resize(air_layout *l, enum air_dir d, float delta);
/* Swap the focused pane with its neighbour in a direction (keyboard pane rearrangement). */
bool air_layout_swap_dir(air_layout *l, air_rect area, int gap, enum air_dir d);
void air_layout_toggle_zoom(air_layout *l);
/* Internal node whose divider (the gap between its children, widened by slop px on each side)
 * contains (x, y), or -1. Outer dividers win at junctions. -1 while zoomed. */
int air_layout_divider_at(const air_layout *l, air_rect area, int gap, int x, int y, int slop);
/* Move node's divider so it is centred on the pointer (x for side-by-side, y for stacked),
 * clamped to 5..95%. Returns true if the ratio changed. */
bool air_layout_drag(air_layout *l, air_rect area, int gap, int node, int x, int y);
/* Equalize all ratios. */
void air_layout_balance(air_layout *l);

typedef struct air_pane_rect { uint32_t pane; air_rect r; } air_pane_rect;
/* Compute pane rectangles (gap = border width between panes). Returns count. */
size_t air_layout_rects(const air_layout *l, air_rect area, int gap, air_pane_rect *out, size_t cap);

/* Text form. Returns length written (excluding NUL) or 0 if cap is too small. */
size_t air_layout_save(const air_layout *l, char *out, size_t cap);
/* Parse text form. Pane ids are taken from the text. Returns 0 or -1 (invalid; l unchanged). */
int air_layout_load(air_layout *l, const char *text);

#endif
