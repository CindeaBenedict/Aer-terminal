#include "aer/layout.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int16_t alloc_node(aer_layout *l)
{
    for (int i = 0; i < AER_LAYOUT_MAX_NODES; i++)
        if (!l->n[i].used) {
            l->n[i] = (aer_lnode){ .parent = -1, .a = -1, .b = -1, .used = true, .ratio = 0.5f };
            return (int16_t)i;
        }
    return -1;
}

static bool is_leaf(const aer_layout *l, int i) { return l->n[i].a < 0; }

void aer_layout_init(aer_layout *l, uint32_t first_pane)
{
    memset(l, 0, sizeof *l);
    l->root = alloc_node(l);
    l->n[l->root].pane = first_pane;
    l->focus = l->root;
    l->zoomed = -1;
}

size_t aer_layout_count(const aer_layout *l)
{
    size_t c = 0;
    for (int i = 0; i < AER_LAYOUT_MAX_NODES; i++) c += l->n[i].used && is_leaf(l, i);
    return c;
}

uint32_t aer_layout_focused(const aer_layout *l) { return l->n[l->focus].pane; }

static int find_leaf(const aer_layout *l, uint32_t pane)
{
    for (int i = 0; i < AER_LAYOUT_MAX_NODES; i++)
        if (l->n[i].used && is_leaf(l, i) && l->n[i].pane == pane) return i;
    return -1;
}

bool aer_layout_focus_pane(aer_layout *l, uint32_t pane)
{
    int i = find_leaf(l, pane);
    if (i < 0) return false;
    l->focus = (int16_t)i;
    return true;
}

int aer_layout_split(aer_layout *l, enum aer_split s, uint32_t new_pane)
{
    if (aer_layout_count(l) >= AER_LAYOUT_MAX_PANES) return -1;
    int16_t f = l->focus;
    int16_t inner = alloc_node(l);
    if (inner < 0) return -1;
    int16_t leaf = alloc_node(l);
    if (leaf < 0) { l->n[inner].used = false; return -1; }
    aer_lnode *in = &l->n[inner];
    in->split = (uint8_t)s;
    in->parent = l->n[f].parent;
    in->a = f;
    in->b = leaf;
    if (in->parent < 0) l->root = inner;
    else if (l->n[in->parent].a == f) l->n[in->parent].a = inner;
    else l->n[in->parent].b = inner;
    l->n[f].parent = inner;
    l->n[leaf].parent = inner;
    l->n[leaf].pane = new_pane;
    l->focus = leaf;
    l->zoomed = -1;
    return 0;
}

static int16_t first_leaf(const aer_layout *l, int16_t i)
{
    while (!is_leaf(l, i)) i = l->n[i].a;
    return i;
}

static int remove_leaf(aer_layout *l, int16_t leaf)
{
    int16_t p = l->n[leaf].parent;
    if (p < 0) return -1; /* last pane */
    int16_t sib = l->n[p].a == leaf ? l->n[p].b : l->n[p].a;
    int16_t gp = l->n[p].parent;
    l->n[sib].parent = gp;
    if (gp < 0) l->root = sib;
    else if (l->n[gp].a == p) l->n[gp].a = sib;
    else l->n[gp].b = sib;
    l->n[leaf].used = l->n[p].used = false;
    if (l->focus == leaf || !l->n[l->focus].used) l->focus = first_leaf(l, sib);
    if (l->zoomed == leaf) l->zoomed = -1;
    return 0;
}

int aer_layout_close_focused(aer_layout *l) { return remove_leaf(l, l->focus); }

int aer_layout_remove(aer_layout *l, uint32_t pane)
{
    int i = find_leaf(l, pane);
    return i < 0 ? -1 : remove_leaf(l, (int16_t)i);
}

void aer_layout_toggle_zoom(aer_layout *l)
{
    l->zoomed = l->zoomed >= 0 ? -1 : (aer_layout_count(l) > 1 ? l->focus : -1);
}

/* Areas of the two children of internal node nd within r. */
static void split_rect(const aer_lnode *nd, aer_rect r, int gap, aer_rect *ra, aer_rect *rb)
{
    *ra = *rb = r;
    if (nd->split == AER_SPLIT_H) {
        int avail = r.w - gap > 0 ? r.w - gap : 0;
        ra->w = (int)((float)avail * nd->ratio + 0.5f);
        rb->x = r.x + ra->w + gap;
        rb->w = avail - ra->w;
    } else {
        int avail = r.h - gap > 0 ? r.h - gap : 0;
        ra->h = (int)((float)avail * nd->ratio + 0.5f);
        rb->y = r.y + ra->h + gap;
        rb->h = avail - ra->h;
    }
}

static void rects_rec(const aer_layout *l, int16_t i, aer_rect r, int gap, aer_pane_rect *out,
                      size_t cap, size_t *n)
{
    const aer_lnode *nd = &l->n[i];
    if (is_leaf(l, i)) {
        if (*n < cap) out[*n] = (aer_pane_rect){ nd->pane, r };
        (*n)++;
        return;
    }
    aer_rect ra, rb;
    split_rect(nd, r, gap, &ra, &rb);
    rects_rec(l, nd->a, ra, gap, out, cap, n);
    rects_rec(l, nd->b, rb, gap, out, cap, n);
}

size_t aer_layout_rects(const aer_layout *l, aer_rect area, int gap, aer_pane_rect *out, size_t cap)
{
    size_t n = 0;
    if (l->zoomed >= 0) {
        if (cap) out[0] = (aer_pane_rect){ l->n[l->zoomed].pane, area };
        return 1;
    }
    rects_rec(l, l->root, area, gap, out, cap, &n);
    return n;
}

static int divider_rec(const aer_layout *l, int16_t i, aer_rect r, int gap, int x, int y, int slop)
{
    if (is_leaf(l, i)) return -1;
    const aer_lnode *nd = &l->n[i];
    aer_rect ra, rb;
    split_rect(nd, r, gap, &ra, &rb);
    bool hit = nd->split == AER_SPLIT_H
                   ? x >= ra.x + ra.w - slop && x < rb.x + slop && y >= r.y && y < r.y + r.h
                   : y >= ra.y + ra.h - slop && y < rb.y + slop && x >= r.x && x < r.x + r.w;
    if (hit) return i;
    int k = divider_rec(l, nd->a, ra, gap, x, y, slop);
    return k >= 0 ? k : divider_rec(l, nd->b, rb, gap, x, y, slop);
}

int aer_layout_divider_at(const aer_layout *l, aer_rect area, int gap, int x, int y, int slop)
{
    if (l->zoomed >= 0 || slop < 0) return -1;
    return divider_rec(l, l->root, area, gap, x, y, slop);
}

bool aer_layout_drag(aer_layout *l, aer_rect area, int gap, int node, int x, int y)
{
    if (node < 0 || node >= AER_LAYOUT_MAX_NODES || !l->n[node].used || is_leaf(l, (int16_t)node)) return false;
    int16_t path[AER_LAYOUT_MAX_NODES];
    int depth = 0; /* ancestors of node, root last */
    for (int16_t i = l->n[node].parent; i >= 0 && depth < AER_LAYOUT_MAX_NODES; i = l->n[i].parent) path[depth++] = i;
    aer_rect r = area;
    int16_t child = (int16_t)node;
    for (int k = depth - 1; k >= 0; k--) { /* descend from the root to node's area */
        aer_rect ra, rb;
        split_rect(&l->n[path[k]], r, gap, &ra, &rb);
        child = k ? path[k - 1] : (int16_t)node;
        r = l->n[path[k]].a == child ? ra : rb;
    }
    aer_lnode *nd = &l->n[node];
    int avail = nd->split == AER_SPLIT_H ? r.w - gap : r.h - gap;
    if (avail <= 0) return false;
    int pos = nd->split == AER_SPLIT_H ? x - r.x : y - r.y;
    float ratio = ((float)pos - (float)gap / 2.0f) / (float)avail;
    if (ratio < 0.05f) ratio = 0.05f;
    if (ratio > 0.95f) ratio = 0.95f;
    bool changed = ratio != nd->ratio;
    nd->ratio = ratio;
    return changed;
}

/* Find the neighbour leaf in direction d: the pane whose edge is adjacent and whose span
 * overlaps most with the focused pane (ties: nearest to the focused pane's centre). */
static int neighbour(const aer_layout *l, aer_rect area, int gap, enum aer_dir d)
{
    aer_pane_rect rs[AER_LAYOUT_MAX_PANES];
    size_t n = aer_layout_rects(l, area, gap, rs, AER_LAYOUT_MAX_PANES);
    if (l->zoomed >= 0) return -1;
    aer_rect f = { 0 };
    uint32_t fp = aer_layout_focused(l);
    for (size_t i = 0; i < n; i++) if (rs[i].pane == fp) f = rs[i].r;
    int best = -1;
    long best_score = -1;
    for (size_t i = 0; i < n; i++) {
        if (rs[i].pane == fp) continue;
        aer_rect r = rs[i].r;
        bool adj;
        long overlap;
        if (d == AER_DIR_LEFT || d == AER_DIR_RIGHT) {
            adj = d == AER_DIR_LEFT ? r.x + r.w + gap == f.x : f.x + f.w + gap == r.x;
            int lo = r.y > f.y ? r.y : f.y, hi = r.y + r.h < f.y + f.h ? r.y + r.h : f.y + f.h;
            overlap = hi - lo;
        } else {
            adj = d == AER_DIR_UP ? r.y + r.h + gap == f.y : f.y + f.h + gap == r.y;
            int lo = r.x > f.x ? r.x : f.x, hi = r.x + r.w < f.x + f.w ? r.x + r.w : f.x + f.w;
            overlap = hi - lo;
        }
        if (adj && overlap > best_score) { best_score = overlap; best = find_leaf(l, rs[i].pane); }
    }
    return best_score > 0 ? best : -1;
}

bool aer_layout_focus_dir(aer_layout *l, aer_rect area, int gap, enum aer_dir d)
{
    int i = neighbour(l, area, gap, d);
    if (i < 0) return false;
    l->focus = (int16_t)i;
    return true;
}

bool aer_layout_swap_dir(aer_layout *l, aer_rect area, int gap, enum aer_dir d)
{
    int i = neighbour(l, area, gap, d);
    if (i < 0) return false;
    uint32_t t = l->n[i].pane;
    l->n[i].pane = l->n[l->focus].pane;
    l->n[l->focus].pane = t;
    l->focus = (int16_t)i; /* focus follows the moved pane */
    return true;
}

bool aer_layout_resize(aer_layout *l, enum aer_dir d, float delta)
{
    enum aer_split want = (d == AER_DIR_LEFT || d == AER_DIR_RIGHT) ? AER_SPLIT_H : AER_SPLIT_V;
    /* Nearest ancestor split in the right orientation; moving its divider in direction d. */
    for (int16_t c = l->focus, p = l->n[c].parent; p >= 0; c = p, p = l->n[p].parent) {
        aer_lnode *pn = &l->n[p];
        if (pn->split != want) continue;
        float sign = (d == AER_DIR_RIGHT || d == AER_DIR_DOWN) ? 1.0f : -1.0f;
        float r = pn->ratio + sign * delta;
        if (r < 0.05f) r = 0.05f;
        if (r > 0.95f) r = 0.95f;
        bool changed = r != pn->ratio;
        pn->ratio = r;
        (void)c;
        return changed;
    }
    return false;
}

/* Panes along axis o: same-orientation splits add up, perpendicular splits take the max. */
static int span(const aer_layout *l, int16_t i, uint8_t o)
{
    if (is_leaf(l, i)) return 1;
    int a = span(l, l->n[i].a, o), b = span(l, l->n[i].b, o);
    return l->n[i].split == o ? a + b : (a > b ? a : b);
}

void aer_layout_balance(aer_layout *l)
{
    for (int i = 0; i < AER_LAYOUT_MAX_NODES; i++) {
        if (!l->n[i].used || is_leaf(l, i)) continue;
        /* Weight by panes along this axis so 3 side-by-side panes get 1/3 each. */
        int a = span(l, l->n[i].a, l->n[i].split), b = span(l, l->n[i].b, l->n[i].split);
        l->n[i].ratio = (float)a / (float)(a + b);
    }
}

/* ---- tiling presets ---- */

static void leaves_in_order(const aer_layout *l, int16_t i, uint32_t *ids, size_t *n)
{
    if (is_leaf(l, i)) { ids[(*n)++] = l->n[i].pane; return; }
    leaves_in_order(l, l->n[i].a, ids, n);
    leaves_in_order(l, l->n[i].b, ids, n);
}

static int16_t new_leaf(aer_layout *t, uint32_t pane, int16_t parent)
{
    int16_t i = alloc_node(t);
    if (i >= 0) { t->n[i].pane = pane; t->n[i].parent = parent; }
    return i;
}

static int16_t new_inner(aer_layout *t, uint8_t split, float ratio, int16_t parent)
{
    int16_t i = alloc_node(t);
    if (i >= 0) { t->n[i].split = split; t->n[i].ratio = ratio; t->n[i].parent = parent; }
    return i;
}

/* ids[0..k) side by side (H) or stacked (V), equal shares: ids[0] | chain(rest), ratio 1/k. */
static int16_t build_chain(aer_layout *t, const uint32_t *ids, size_t k, uint8_t split, int16_t parent)
{
    if (k == 1) return new_leaf(t, ids[0], parent);
    int16_t in = new_inner(t, split, 1.0f / (float)k, parent);
    if (in < 0) return -1;
    int16_t a = new_leaf(t, ids[0], in), b = build_chain(t, ids + 1, k - 1, split, in);
    if (a < 0 || b < 0) return -1;
    t->n[in].a = a;
    t->n[in].b = b;
    return in;
}

/* Rows of up to cols panes, stacked with equal row heights. */
static int16_t build_rows(aer_layout *t, const uint32_t *ids, size_t n, size_t cols, int16_t parent)
{
    if (n <= cols) return build_chain(t, ids, n, AER_SPLIT_H, parent);
    size_t rows = (n + cols - 1) / cols;
    int16_t in = new_inner(t, AER_SPLIT_V, 1.0f / (float)rows, parent);
    if (in < 0) return -1;
    int16_t a = build_chain(t, ids, cols, AER_SPLIT_H, in), b = build_rows(t, ids + cols, n - cols, cols, in);
    if (a < 0 || b < 0) return -1;
    t->n[in].a = a;
    t->n[in].b = b;
    return in;
}

int aer_layout_arrange(aer_layout *l, enum aer_arrange a)
{
    uint32_t ids[AER_LAYOUT_MAX_PANES];
    size_t n = 0;
    leaves_in_order(l, l->root, ids, &n);
    uint32_t focus = aer_layout_focused(l);
    aer_layout t;
    memset(&t, 0, sizeof t);
    int16_t root;
    if (a == AER_ARRANGE_COLUMNS) root = build_chain(&t, ids, n, AER_SPLIT_H, -1);
    else if (a == AER_ARRANGE_ROWS) root = build_chain(&t, ids, n, AER_SPLIT_V, -1);
    else if (a == AER_ARRANGE_GRID) {
        size_t cols = 1;
        while (cols * cols < n) cols++;
        root = build_rows(&t, ids, n, cols, -1);
    } else if (a == AER_ARRANGE_MAIN) {
        if (n == 1) root = new_leaf(&t, ids[0], -1);
        else {
            uint32_t rest[AER_LAYOUT_MAX_PANES];
            size_t k = 0;
            for (size_t i = 0; i < n; i++) if (ids[i] != focus) rest[k++] = ids[i];
            root = new_inner(&t, AER_SPLIT_H, 0.6f, -1);
            int16_t m = root >= 0 ? new_leaf(&t, focus, root) : -1;
            int16_t s = root >= 0 ? build_chain(&t, rest, k, AER_SPLIT_V, root) : -1;
            if (m < 0 || s < 0) root = -1;
            else { t.n[root].a = m; t.n[root].b = s; }
        }
    } else return -1;
    if (root < 0) return -1;
    t.root = root;
    t.zoomed = -1;
    int f = find_leaf(&t, focus);
    t.focus = (int16_t)(f >= 0 ? f : first_leaf(&t, root));
    *l = t;
    return 0;
}

int aer_layout_split_auto(aer_layout *l, aer_rect area, int gap, uint32_t new_pane)
{
    aer_pane_rect rs[AER_LAYOUT_MAX_PANES];
    size_t n = aer_layout_rects(l, area, gap, rs, AER_LAYOUT_MAX_PANES);
    uint32_t fp = aer_layout_focused(l);
    aer_rect f = area;
    for (size_t i = 0; i < n && i < AER_LAYOUT_MAX_PANES; i++) if (rs[i].pane == fp) f = rs[i].r;
    enum aer_split s = f.w > f.h ? AER_SPLIT_H : AER_SPLIT_V;
    return aer_layout_split(l, s, new_pane) == 0 ? (int)s : -1;
}

/* ---- text form ---- */

static bool save_rec(const aer_layout *l, int16_t i, char *out, size_t cap, size_t *len)
{
    const aer_lnode *nd = &l->n[i];
    int w;
    if (is_leaf(l, i)) w = snprintf(out + *len, cap - *len, "p%u", (unsigned)nd->pane);
    else w = snprintf(out + *len, cap - *len, "%c(%.3f,", nd->split == AER_SPLIT_H ? 'h' : 'v',
                      (double)nd->ratio);
    if (w < 0 || (size_t)w >= cap - *len) return false;
    *len += (size_t)w;
    if (is_leaf(l, i)) return true;
    if (!save_rec(l, nd->a, out, cap, len)) return false;
    if (*len + 1 >= cap) return false;
    out[(*len)++] = ',';
    if (!save_rec(l, nd->b, out, cap, len)) return false;
    if (*len + 1 >= cap) return false;
    out[(*len)++] = ')';
    out[*len] = '\0';
    return true;
}

size_t aer_layout_save(const aer_layout *l, char *out, size_t cap)
{
    size_t len = 0;
    if (!cap || !save_rec(l, l->root, out, cap, &len)) return 0;
    return len;
}

static int16_t parse_rec(aer_layout *l, const char **s, int16_t parent, int depth)
{
    if (depth > AER_LAYOUT_MAX_PANES) return -1;
    const char *p = *s;
    int16_t i = alloc_node(l);
    if (i < 0) return -1;
    l->n[i].parent = parent;
    if (*p == 'p') {
        char *end;
        unsigned long v = strtoul(p + 1, &end, 10);
        if (end == p + 1 || v > UINT32_MAX) return -1;
        l->n[i].pane = (uint32_t)v;
        *s = end;
        return i;
    }
    if ((*p != 'h' && *p != 'v') || p[1] != '(') return -1;
    l->n[i].split = *p == 'h' ? AER_SPLIT_H : AER_SPLIT_V;
    char *end;
    float r = strtof(p + 2, &end);
    if (end == p + 2 || *end != ',' || !(r >= 0.05f && r <= 0.95f)) return -1;
    l->n[i].ratio = r;
    *s = end + 1;
    int16_t a = parse_rec(l, s, i, depth + 1);
    if (a < 0 || **s != ',') return -1;
    (*s)++;
    int16_t b = parse_rec(l, s, i, depth + 1);
    if (b < 0 || **s != ')') return -1;
    (*s)++;
    l->n[i].a = a;
    l->n[i].b = b;
    return i;
}

int aer_layout_load(aer_layout *l, const char *text)
{
    aer_layout t;
    memset(&t, 0, sizeof t);
    const char *s = text;
    int16_t root = parse_rec(&t, &s, -1, 0);
    if (root < 0 || *s) return -1;
    /* Pane ids must be unique. */
    for (int i = 0; i < AER_LAYOUT_MAX_NODES; i++)
        for (int j = i + 1; j < AER_LAYOUT_MAX_NODES; j++)
            if (t.n[i].used && t.n[j].used && is_leaf(&t, i) && is_leaf(&t, j) &&
                t.n[i].pane == t.n[j].pane) return -1;
    t.root = root;
    t.focus = first_leaf(&t, root);
    t.zoomed = -1;
    *l = t;
    return 0;
}
