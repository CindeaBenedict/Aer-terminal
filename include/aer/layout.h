/* Pane tree for one tab: binary splits with ratios, stored in a fixed node array.
 * Pure geometry and topology; panes are identified by caller-owned ids (e.g. session index).
 * Serializes to a compact text form for layout presets and session restore:
 *   leaf: "p<id>"   split: "h(<ratio>,<a>,<b>)" side by side, "v(<ratio>,<a>,<b>)" stacked. */
#ifndef AER_LAYOUT_H
#define AER_LAYOUT_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AER_LAYOUT_MAX_PANES 64
#define AER_LAYOUT_MAX_NODES (2 * AER_LAYOUT_MAX_PANES - 1)

enum aer_split { AER_SPLIT_H = 0 /* left|right */, AER_SPLIT_V = 1 /* top/bottom */ };
enum aer_dir { AER_DIR_LEFT, AER_DIR_RIGHT, AER_DIR_UP, AER_DIR_DOWN };

typedef struct aer_rect { int x, y, w, h; } aer_rect;

typedef struct aer_lnode {
    int16_t parent, a, b; /* -1 = none; leaf has a = b = -1 */
    uint8_t split;        /* enum aer_split (internal nodes) */
    bool used;
    float ratio;          /* share of first child, 0.05..0.95 */
    uint32_t pane;        /* leaf payload */
} aer_lnode;

typedef struct aer_layout {
    aer_lnode n[AER_LAYOUT_MAX_NODES];
    int16_t root, focus;  /* focus: a leaf node index */
    int16_t zoomed;       /* leaf shown full-size, or -1 */
} aer_layout;

void aer_layout_init(aer_layout *l, uint32_t first_pane);
size_t aer_layout_count(const aer_layout *l); /* number of panes */
/* Split the focused pane; the new pane gets focus. Returns 0 or -1 (full). */
int aer_layout_split(aer_layout *l, enum aer_split s, uint32_t new_pane);
/* Remove the focused pane (not the last). Focus moves to its sibling subtree. */
int aer_layout_close_focused(aer_layout *l);
/* Remove a specific pane wherever it is. */
int aer_layout_remove(aer_layout *l, uint32_t pane);
uint32_t aer_layout_focused(const aer_layout *l);
bool aer_layout_focus_pane(aer_layout *l, uint32_t pane);
/* Move focus to the nearest pane in a direction given the current geometry. */
bool aer_layout_focus_dir(aer_layout *l, aer_rect area, int gap, enum aer_dir d);
/* Grow/shrink the focused pane along a direction by delta (fraction of parent, e.g. 0.05). */
bool aer_layout_resize(aer_layout *l, enum aer_dir d, float delta);
/* Swap the focused pane with its neighbour in a direction (keyboard pane rearrangement). */
bool aer_layout_swap_dir(aer_layout *l, aer_rect area, int gap, enum aer_dir d);
void aer_layout_toggle_zoom(aer_layout *l);
/* Internal node whose divider (the gap between its children, widened by slop px on each side)
 * contains (x, y), or -1. Outer dividers win at junctions. -1 while zoomed. */
int aer_layout_divider_at(const aer_layout *l, aer_rect area, int gap, int x, int y, int slop);
/* Move node's divider so it is centred on the pointer (x for side-by-side, y for stacked),
 * clamped to 5..95%. Returns true if the ratio changed. */
bool aer_layout_drag(aer_layout *l, aer_rect area, int gap, int node, int x, int y);
/* Equalize all ratios. */
void aer_layout_balance(aer_layout *l);

/* Tiling presets: rebuild the tree over the same panes (in reading order: left-to-right,
 * top-to-bottom of the current tree), keeping the focused pane focused, with equal shares.
 *   COLUMNS: all side by side.  ROWS: all stacked.
 *   GRID: ceil(sqrt(n)) columns per row, rows stacked (the last row may hold fewer panes).
 *   MAIN: the focused pane on the left (60 %), the others stacked on the right.
 * Unzooms. Returns 0, or -1 if the tree could not be rebuilt (l unchanged). */
enum aer_arrange { AER_ARRANGE_COLUMNS, AER_ARRANGE_ROWS, AER_ARRANGE_GRID, AER_ARRANGE_MAIN };
int aer_layout_arrange(aer_layout *l, enum aer_arrange a);
/* Auto-tiling split: split the focused pane along its longer side in the given geometry (side by
 * side when wider than tall, else stacked). Returns the split used, or -1 (full). */
int aer_layout_split_auto(aer_layout *l, aer_rect area, int gap, uint32_t new_pane);

typedef struct aer_pane_rect { uint32_t pane; aer_rect r; } aer_pane_rect;
/* Compute pane rectangles (gap = border width between panes). Returns count. */
size_t aer_layout_rects(const aer_layout *l, aer_rect area, int gap, aer_pane_rect *out, size_t cap);

/* Text form. Returns length written (excluding NUL) or 0 if cap is too small. */
size_t aer_layout_save(const aer_layout *l, char *out, size_t cap);
/* Parse text form. Pane ids are taken from the text. Returns 0 or -1 (invalid; l unchanged). */
int aer_layout_load(aer_layout *l, const char *text);

#endif
