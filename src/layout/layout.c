#include "air/layout.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int16_t alloc_node(air_layout *l)
{
    for (int i = 0; i < AIR_LAYOUT_MAX_NODES; i++)
        if (!l->n[i].used) {
            l->n[i] = (air_lnode){ .parent = -1, .a = -1, .b = -1, .used = true, .ratio = 0.5f };
            return (int16_t)i;
        }
    return -1;
}

static bool is_leaf(const air_layout *l, int i) { return l->n[i].a < 0; }

void air_layout_init(air_layout *l, uint32_t first_pane)
{
    memset(l, 0, sizeof *l);
    l->root = alloc_node(l);
    l->n[l->root].pane = first_pane;
    l->focus = l->root;
    l->zoomed = -1;
}

size_t air_layout_count(const air_layout *l)
{
    size_t c = 0;
    for (int i = 0; i < AIR_LAYOUT_MAX_NODES; i++) c += l->n[i].used && is_leaf(l, i);
    return c;
}

uint32_t air_layout_focused(const air_layout *l) { return l->n[l->focus].pane; }

static int find_leaf(const air_layout *l, uint32_t pane)
{
    for (int i = 0; i < AIR_LAYOUT_MAX_NODES; i++)
        if (l->n[i].used && is_leaf(l, i) && l->n[i].pane == pane) return i;
    return -1;
}

bool air_layout_focus_pane(air_layout *l, uint32_t pane)
{
    int i = find_leaf(l, pane);
    if (i < 0) return false;
    l->focus = (int16_t)i;
    return true;
}

int air_layout_split(air_layout *l, enum air_split s, uint32_t new_pane)
{
    if (air_layout_count(l) >= AIR_LAYOUT_MAX_PANES) return -1;
    int16_t f = l->focus;
    int16_t inner = alloc_node(l);
    if (inner < 0) return -1;
    int16_t leaf = alloc_node(l);
    if (leaf < 0) { l->n[inner].used = false; return -1; }
    air_lnode *in = &l->n[inner];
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

static int16_t first_leaf(const air_layout *l, int16_t i)
{
    while (!is_leaf(l, i)) i = l->n[i].a;
    return i;
}

static int remove_leaf(air_layout *l, int16_t leaf)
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

int air_layout_close_focused(air_layout *l) { return remove_leaf(l, l->focus); }

int air_layout_remove(air_layout *l, uint32_t pane)
{
    int i = find_leaf(l, pane);
    return i < 0 ? -1 : remove_leaf(l, (int16_t)i);
}

void air_layout_toggle_zoom(air_layout *l)
{
    l->zoomed = l->zoomed >= 0 ? -1 : (air_layout_count(l) > 1 ? l->focus : -1);
}

/* Areas of the two children of internal node nd within r. */
static void split_rect(const air_lnode *nd, air_rect r, int gap, air_rect *ra, air_rect *rb)
{
    *ra = *rb = r;
    if (nd->split == AIR_SPLIT_H) {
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

static void rects_rec(const air_layout *l, int16_t i, air_rect r, int gap, air_pane_rect *out,
                      size_t cap, size_t *n)
{
    const air_lnode *nd = &l->n[i];
    if (is_leaf(l, i)) {
        if (*n < cap) out[*n] = (air_pane_rect){ nd->pane, r };
        (*n)++;
        return;
    }
    air_rect ra, rb;
    split_rect(nd, r, gap, &ra, &rb);
    rects_rec(l, nd->a, ra, gap, out, cap, n);
    rects_rec(l, nd->b, rb, gap, out, cap, n);
}

size_t air_layout_rects(const air_layout *l, air_rect area, int gap, air_pane_rect *out, size_t cap)
{
    size_t n = 0;
    if (l->zoomed >= 0) {
        if (cap) out[0] = (air_pane_rect){ l->n[l->zoomed].pane, area };
        return 1;
    }
    rects_rec(l, l->root, area, gap, out, cap, &n);
    return n;
}

static int divider_rec(const air_layout *l, int16_t i, air_rect r, int gap, int x, int y, int slop)
{
    if (is_leaf(l, i)) return -1;
    const air_lnode *nd = &l->n[i];
    air_rect ra, rb;
    split_rect(nd, r, gap, &ra, &rb);
    bool hit = nd->split == AIR_SPLIT_H
                   ? x >= ra.x + ra.w - slop && x < rb.x + slop && y >= r.y && y < r.y + r.h
                   : y >= ra.y + ra.h - slop && y < rb.y + slop && x >= r.x && x < r.x + r.w;
    if (hit) return i;
    int k = divider_rec(l, nd->a, ra, gap, x, y, slop);
    return k >= 0 ? k : divider_rec(l, nd->b, rb, gap, x, y, slop);
}

int air_layout_divider_at(const air_layout *l, air_rect area, int gap, int x, int y, int slop)
{
    if (l->zoomed >= 0 || slop < 0) return -1;
    return divider_rec(l, l->root, area, gap, x, y, slop);
}

bool air_layout_drag(air_layout *l, air_rect area, int gap, int node, int x, int y)
{
    if (node < 0 || node >= AIR_LAYOUT_MAX_NODES || !l->n[node].used || is_leaf(l, (int16_t)node)) return false;
    int16_t path[AIR_LAYOUT_MAX_NODES];
    int depth = 0; /* ancestors of node, root last */
    for (int16_t i = l->n[node].parent; i >= 0 && depth < AIR_LAYOUT_MAX_NODES; i = l->n[i].parent) path[depth++] = i;
    air_rect r = area;
    int16_t child = (int16_t)node;
    for (int k = depth - 1; k >= 0; k--) { /* descend from the root to node's area */
        air_rect ra, rb;
        split_rect(&l->n[path[k]], r, gap, &ra, &rb);
        child = k ? path[k - 1] : (int16_t)node;
        r = l->n[path[k]].a == child ? ra : rb;
    }
    air_lnode *nd = &l->n[node];
    int avail = nd->split == AIR_SPLIT_H ? r.w - gap : r.h - gap;
    if (avail <= 0) return false;
    int pos = nd->split == AIR_SPLIT_H ? x - r.x : y - r.y;
    float ratio = ((float)pos - (float)gap / 2.0f) / (float)avail;
    if (ratio < 0.05f) ratio = 0.05f;
    if (ratio > 0.95f) ratio = 0.95f;
    bool changed = ratio != nd->ratio;
    nd->ratio = ratio;
    return changed;
}

/* Find the neighbour leaf in direction d: the pane whose edge is adjacent and whose span
 * overlaps most with the focused pane (ties: nearest to the focused pane's centre). */
static int neighbour(const air_layout *l, air_rect area, int gap, enum air_dir d)
{
    air_pane_rect rs[AIR_LAYOUT_MAX_PANES];
    size_t n = air_layout_rects(l, area, gap, rs, AIR_LAYOUT_MAX_PANES);
    if (l->zoomed >= 0) return -1;
    air_rect f = { 0 };
    uint32_t fp = air_layout_focused(l);
    for (size_t i = 0; i < n; i++) if (rs[i].pane == fp) f = rs[i].r;
    int best = -1;
    long best_score = -1;
    for (size_t i = 0; i < n; i++) {
        if (rs[i].pane == fp) continue;
        air_rect r = rs[i].r;
        bool adj;
        long overlap;
        if (d == AIR_DIR_LEFT || d == AIR_DIR_RIGHT) {
            adj = d == AIR_DIR_LEFT ? r.x + r.w + gap == f.x : f.x + f.w + gap == r.x;
            int lo = r.y > f.y ? r.y : f.y, hi = r.y + r.h < f.y + f.h ? r.y + r.h : f.y + f.h;
            overlap = hi - lo;
        } else {
            adj = d == AIR_DIR_UP ? r.y + r.h + gap == f.y : f.y + f.h + gap == r.y;
            int lo = r.x > f.x ? r.x : f.x, hi = r.x + r.w < f.x + f.w ? r.x + r.w : f.x + f.w;
            overlap = hi - lo;
        }
        if (adj && overlap > best_score) { best_score = overlap; best = find_leaf(l, rs[i].pane); }
    }
    return best_score > 0 ? best : -1;
}

bool air_layout_focus_dir(air_layout *l, air_rect area, int gap, enum air_dir d)
{
    int i = neighbour(l, area, gap, d);
    if (i < 0) return false;
    l->focus = (int16_t)i;
    return true;
}

bool air_layout_swap_dir(air_layout *l, air_rect area, int gap, enum air_dir d)
{
    int i = neighbour(l, area, gap, d);
    if (i < 0) return false;
    uint32_t t = l->n[i].pane;
    l->n[i].pane = l->n[l->focus].pane;
    l->n[l->focus].pane = t;
    l->focus = (int16_t)i; /* focus follows the moved pane */
    return true;
}

bool air_layout_resize(air_layout *l, enum air_dir d, float delta)
{
    enum air_split want = (d == AIR_DIR_LEFT || d == AIR_DIR_RIGHT) ? AIR_SPLIT_H : AIR_SPLIT_V;
    /* Nearest ancestor split in the right orientation; moving its divider in direction d. */
    for (int16_t c = l->focus, p = l->n[c].parent; p >= 0; c = p, p = l->n[p].parent) {
        air_lnode *pn = &l->n[p];
        if (pn->split != want) continue;
        float sign = (d == AIR_DIR_RIGHT || d == AIR_DIR_DOWN) ? 1.0f : -1.0f;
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
static int span(const air_layout *l, int16_t i, uint8_t o)
{
    if (is_leaf(l, i)) return 1;
    int a = span(l, l->n[i].a, o), b = span(l, l->n[i].b, o);
    return l->n[i].split == o ? a + b : (a > b ? a : b);
}

void air_layout_balance(air_layout *l)
{
    for (int i = 0; i < AIR_LAYOUT_MAX_NODES; i++) {
        if (!l->n[i].used || is_leaf(l, i)) continue;
        /* Weight by panes along this axis so 3 side-by-side panes get 1/3 each. */
        int a = span(l, l->n[i].a, l->n[i].split), b = span(l, l->n[i].b, l->n[i].split);
        l->n[i].ratio = (float)a / (float)(a + b);
    }
}

/* ---- text form ---- */

static bool save_rec(const air_layout *l, int16_t i, char *out, size_t cap, size_t *len)
{
    const air_lnode *nd = &l->n[i];
    int w;
    if (is_leaf(l, i)) w = snprintf(out + *len, cap - *len, "p%u", (unsigned)nd->pane);
    else w = snprintf(out + *len, cap - *len, "%c(%.3f,", nd->split == AIR_SPLIT_H ? 'h' : 'v',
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

size_t air_layout_save(const air_layout *l, char *out, size_t cap)
{
    size_t len = 0;
    if (!cap || !save_rec(l, l->root, out, cap, &len)) return 0;
    return len;
}

static int16_t parse_rec(air_layout *l, const char **s, int16_t parent, int depth)
{
    if (depth > AIR_LAYOUT_MAX_PANES) return -1;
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
    l->n[i].split = *p == 'h' ? AIR_SPLIT_H : AIR_SPLIT_V;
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

int air_layout_load(air_layout *l, const char *text)
{
    air_layout t;
    memset(&t, 0, sizeof t);
    const char *s = text;
    int16_t root = parse_rec(&t, &s, -1, 0);
    if (root < 0 || *s) return -1;
    /* Pane ids must be unique. */
    for (int i = 0; i < AIR_LAYOUT_MAX_NODES; i++)
        for (int j = i + 1; j < AIR_LAYOUT_MAX_NODES; j++)
            if (t.n[i].used && t.n[j].used && is_leaf(&t, i) && is_leaf(&t, j) &&
                t.n[i].pane == t.n[j].pane) return -1;
    t.root = root;
    t.focus = first_leaf(&t, root);
    t.zoomed = -1;
    *l = t;
    return 0;
}
