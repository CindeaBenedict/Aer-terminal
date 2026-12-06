#include "air/layout.h"

#include <stdio.h>
#include <string.h>

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static const air_rect A = { 0, 0, 1001, 601 };

static air_rect rect_of(const air_layout *l, uint32_t pane)
{
    air_pane_rect rs[AIR_LAYOUT_MAX_PANES];
    size_t n = air_layout_rects(l, A, 1, rs, AIR_LAYOUT_MAX_PANES);
    for (size_t i = 0; i < n; i++) if (rs[i].pane == pane) return rs[i].r;
    return (air_rect){ -1, -1, -1, -1 };
}

static void test_split_geometry_and_focus(void)
{
    air_layout l;
    air_layout_init(&l, 1);
    CHECK(air_layout_split(&l, AIR_SPLIT_H, 2) == 0); /* 1 | 2 */
    CHECK(air_layout_focused(&l) == 2);
    CHECK(air_layout_split(&l, AIR_SPLIT_V, 3) == 0); /* 1 | (2 / 3) */
    CHECK(air_layout_count(&l) == 3);
    air_rect r1 = rect_of(&l, 1), r2 = rect_of(&l, 2), r3 = rect_of(&l, 3);
    CHECK(r1.x == 0 && r1.w == 500 && r1.h == 601);
    CHECK(r2.x == 501 && r2.w == 500 && r2.y == 0 && r2.h == 300);
    CHECK(r3.y == 301 && r3.h == 300);
    /* Rects tile the area exactly: sum of areas + gaps. */
    CHECK(r1.w * r1.h + r2.w * r2.h + r3.w * r3.h + 1 * 601 + 500 * 1 == 1001 * 601);

    CHECK(air_layout_focus_dir(&l, A, 1, AIR_DIR_LEFT) && air_layout_focused(&l) == 1);
    CHECK(!air_layout_focus_dir(&l, A, 1, AIR_DIR_LEFT));
    CHECK(air_layout_focus_dir(&l, A, 1, AIR_DIR_RIGHT) && air_layout_focused(&l) == 2);
    CHECK(air_layout_focus_dir(&l, A, 1, AIR_DIR_DOWN) && air_layout_focused(&l) == 3);
    CHECK(air_layout_focus_dir(&l, A, 1, AIR_DIR_UP) && air_layout_focused(&l) == 2);
}

static void test_close_resize_zoom_swap(void)
{
    air_layout l;
    air_layout_init(&l, 1);
    air_layout_split(&l, AIR_SPLIT_H, 2);
    air_layout_split(&l, AIR_SPLIT_V, 3);
    CHECK(air_layout_resize(&l, AIR_DIR_LEFT, 0.1f)); /* focused 3: move vertical divider left */
    CHECK(rect_of(&l, 1).w == 400);
    CHECK(air_layout_resize(&l, AIR_DIR_DOWN, 0.2f));
    CHECK(rect_of(&l, 2).h == 420);
    for (int i = 0; i < 20; i++) air_layout_resize(&l, AIR_DIR_RIGHT, 0.1f);
    CHECK(rect_of(&l, 1).w == 950); /* clamped at 0.95 */

    air_layout_toggle_zoom(&l);
    air_pane_rect rs[4];
    CHECK(air_layout_rects(&l, A, 1, rs, 4) == 1 && rs[0].pane == 3 && rs[0].r.w == 1001);
    air_layout_toggle_zoom(&l);
    CHECK(air_layout_rects(&l, A, 1, rs, 4) == 3);

    air_layout_balance(&l);
    CHECK(rect_of(&l, 1).w == 500);
    CHECK(air_layout_swap_dir(&l, A, 1, AIR_DIR_LEFT)); /* 3 <-> 1 */
    CHECK(air_layout_focused(&l) == 3 && rect_of(&l, 3).x == 0);

    CHECK(air_layout_close_focused(&l) == 0);
    CHECK(air_layout_count(&l) == 2);
    CHECK(rect_of(&l, 2).w == 1001 || rect_of(&l, 1).w == 1001);
    CHECK(air_layout_remove(&l, 2) == 0);
    CHECK(air_layout_count(&l) == 1 && air_layout_focused(&l) == 1);
    CHECK(air_layout_close_focused(&l) == -1); /* never remove the last pane */
}

static void test_serialize(void)
{
    air_layout l, m;
    air_layout_init(&l, 7);
    air_layout_split(&l, AIR_SPLIT_H, 8);
    air_layout_split(&l, AIR_SPLIT_V, 9);
    char buf[256];
    CHECK(air_layout_save(&l, buf, sizeof buf) > 0);
    CHECK(!strcmp(buf, "h(0.500,p7,v(0.500,p8,p9))"));
    CHECK(air_layout_load(&m, buf) == 0);
    char buf2[256];
    air_layout_save(&m, buf2, sizeof buf2);
    CHECK(!strcmp(buf, buf2));
    CHECK(air_layout_save(&l, buf, 8) == 0); /* too small */
    const char *bad[] = { "", "p", "x1", "h(0.5,p1)", "h(0.5,p1,p2", "h(2,p1,p2)", "h(0.5,p1,p1)",
                          "p1 ", "h(nan,p1,p2)", "v(0.5,p1,h(0.5,p2,p99999999999))" };
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) CHECK(air_layout_load(&m, bad[i]) == -1);
    /* Deep nesting beyond capacity is rejected without overflow. */
    char deep[4096];
    size_t n = 0;
    for (int i = 0; i < 100; i++) n += (size_t)snprintf(deep + n, sizeof deep - n, "h(0.5,p%d,", i);
    n += (size_t)snprintf(deep + n, sizeof deep - n, "p999");
    for (int i = 0; i < 100; i++) deep[n++] = ')';
    deep[n] = '\0';
    CHECK(air_layout_load(&m, deep) == -1);
}

static void test_capacity(void)
{
    air_layout l;
    air_layout_init(&l, 0);
    int ok = 0;
    for (uint32_t i = 1; i < 100; i++) ok += air_layout_split(&l, (i & 1) ? AIR_SPLIT_H : AIR_SPLIT_V, i) == 0;
    CHECK(ok == AIR_LAYOUT_MAX_PANES - 1);
    CHECK(air_layout_count(&l) == AIR_LAYOUT_MAX_PANES);
    air_pane_rect rs[AIR_LAYOUT_MAX_PANES];
    CHECK(air_layout_rects(&l, A, 1, rs, AIR_LAYOUT_MAX_PANES) == AIR_LAYOUT_MAX_PANES);
}

static void test_divider_drag(void)
{
    air_layout l;
    air_layout_init(&l, 1);
    air_layout_split(&l, AIR_SPLIT_H, 2);
    air_layout_split(&l, AIR_SPLIT_V, 3); /* 1 | (2 / 3), dividers at x=500 and y=300 (x>500) */
    int root = l.root, inner = l.n[l.root].b;
    CHECK(air_layout_divider_at(&l, A, 1, 500, 10, 0) == root);
    CHECK(air_layout_divider_at(&l, A, 1, 499, 10, 0) == -1);
    CHECK(air_layout_divider_at(&l, A, 1, 498, 10, 2) == root);
    CHECK(air_layout_divider_at(&l, A, 1, 700, 300, 0) == inner);
    CHECK(air_layout_divider_at(&l, A, 1, 100, 300, 0) == -1); /* inner divider spans only the right side */
    CHECK(air_layout_divider_at(&l, A, 1, 500, 300, 3) == root); /* junction: outer wins */
    CHECK(air_layout_divider_at(&l, A, 1, -5, 300, 3) == -1);
    CHECK(air_layout_drag(&l, A, 1, root, 700, 10));
    CHECK(rect_of(&l, 1).w == 700 && rect_of(&l, 2).x == 701);
    CHECK(!air_layout_drag(&l, A, 1, root, 700, 10)); /* unchanged */
    CHECK(air_layout_drag(&l, A, 1, inner, 0, 450));
    int h2 = rect_of(&l, 2).h;
    CHECK(h2 >= 449 && h2 <= 450 && rect_of(&l, 3).y == h2 + 1);
    air_layout_drag(&l, A, 1, root, -1000, 0); /* clamped to 5% */
    CHECK(rect_of(&l, 1).w == 50);
    air_layout_drag(&l, A, 1, root, 99999, 0); /* clamped to 95% */
    CHECK(rect_of(&l, 1).w == 950);
    CHECK(!air_layout_drag(&l, A, 1, -1, 0, 0) && !air_layout_drag(&l, A, 1, AIR_LAYOUT_MAX_NODES, 0, 0));
    int leaf = l.n[root].a;
    CHECK(!air_layout_drag(&l, A, 1, leaf, 10, 10));
    air_layout_toggle_zoom(&l);
    CHECK(air_layout_divider_at(&l, A, 1, 500, 10, 0) == -1);
}

int main(void)
{
    test_split_geometry_and_focus();
    test_close_resize_zoom_swap();
    test_serialize();
    test_capacity();
    test_divider_drag();
    if (failures) { fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    puts("layout: all tests passed");
    return 0;
}
