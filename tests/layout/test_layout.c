#include "aer/layout.h"

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static const aer_rect A = { 0, 0, 1001, 601 };

static aer_rect rect_of(const aer_layout *l, uint32_t pane)
{
    aer_pane_rect rs[AER_LAYOUT_MAX_PANES];
    size_t n = aer_layout_rects(l, A, 1, rs, AER_LAYOUT_MAX_PANES);
    for (size_t i = 0; i < n; i++) if (rs[i].pane == pane) return rs[i].r;
    return (aer_rect){ -1, -1, -1, -1 };
}

static void test_split_geometry_and_focus(void)
{
    aer_layout l;
    aer_layout_init(&l, 1);
    CHECK(aer_layout_split(&l, AER_SPLIT_H, 2) == 0); /* 1 | 2 */
    CHECK(aer_layout_focused(&l) == 2);
    CHECK(aer_layout_split(&l, AER_SPLIT_V, 3) == 0); /* 1 | (2 / 3) */
    CHECK(aer_layout_count(&l) == 3);
    aer_rect r1 = rect_of(&l, 1), r2 = rect_of(&l, 2), r3 = rect_of(&l, 3);
    CHECK(r1.x == 0 && r1.w == 500 && r1.h == 601);
    CHECK(r2.x == 501 && r2.w == 500 && r2.y == 0 && r2.h == 300);
    CHECK(r3.y == 301 && r3.h == 300);
    /* Rects tile the area exactly: sum of areas + gaps. */
    CHECK(r1.w * r1.h + r2.w * r2.h + r3.w * r3.h + 1 * 601 + 500 * 1 == 1001 * 601);

    CHECK(aer_layout_focus_dir(&l, A, 1, AER_DIR_LEFT) && aer_layout_focused(&l) == 1);
    CHECK(!aer_layout_focus_dir(&l, A, 1, AER_DIR_LEFT));
    CHECK(aer_layout_focus_dir(&l, A, 1, AER_DIR_RIGHT) && aer_layout_focused(&l) == 2);
    CHECK(aer_layout_focus_dir(&l, A, 1, AER_DIR_DOWN) && aer_layout_focused(&l) == 3);
    CHECK(aer_layout_focus_dir(&l, A, 1, AER_DIR_UP) && aer_layout_focused(&l) == 2);
}

static void test_close_resize_zoom_swap(void)
{
    aer_layout l;
    aer_layout_init(&l, 1);
    aer_layout_split(&l, AER_SPLIT_H, 2);
    aer_layout_split(&l, AER_SPLIT_V, 3);
    CHECK(aer_layout_resize(&l, AER_DIR_LEFT, 0.1f)); /* focused 3: move vertical divider left */
    CHECK(rect_of(&l, 1).w == 400);
    CHECK(aer_layout_resize(&l, AER_DIR_DOWN, 0.2f));
    CHECK(rect_of(&l, 2).h == 420);
    for (int i = 0; i < 20; i++) aer_layout_resize(&l, AER_DIR_RIGHT, 0.1f);
    CHECK(rect_of(&l, 1).w == 950); /* clamped at 0.95 */

    aer_layout_toggle_zoom(&l);
    aer_pane_rect rs[4];
    CHECK(aer_layout_rects(&l, A, 1, rs, 4) == 1 && rs[0].pane == 3 && rs[0].r.w == 1001);
    aer_layout_toggle_zoom(&l);
    CHECK(aer_layout_rects(&l, A, 1, rs, 4) == 3);

    aer_layout_balance(&l);
    CHECK(rect_of(&l, 1).w == 500);
    CHECK(aer_layout_swap_dir(&l, A, 1, AER_DIR_LEFT)); /* 3 <-> 1 */
    CHECK(aer_layout_focused(&l) == 3 && rect_of(&l, 3).x == 0);

    CHECK(aer_layout_close_focused(&l) == 0);
    CHECK(aer_layout_count(&l) == 2);
    CHECK(rect_of(&l, 2).w == 1001 || rect_of(&l, 1).w == 1001);
    CHECK(aer_layout_remove(&l, 2) == 0);
    CHECK(aer_layout_count(&l) == 1 && aer_layout_focused(&l) == 1);
    CHECK(aer_layout_close_focused(&l) == -1); /* never remove the last pane */
}

static void test_serialize(void)
{
    aer_layout l, m;
    aer_layout_init(&l, 7);
    aer_layout_split(&l, AER_SPLIT_H, 8);
    aer_layout_split(&l, AER_SPLIT_V, 9);
    char buf[256];
    CHECK(aer_layout_save(&l, buf, sizeof buf) > 0);
    CHECK(!strcmp(buf, "h(0.500,p7,v(0.500,p8,p9))"));
    CHECK(aer_layout_load(&m, buf) == 0);
    char buf2[256];
    aer_layout_save(&m, buf2, sizeof buf2);
    CHECK(!strcmp(buf, buf2));
    CHECK(aer_layout_save(&l, buf, 8) == 0); /* too small */
    const char *bad[] = { "", "p", "x1", "h(0.5,p1)", "h(0.5,p1,p2", "h(2,p1,p2)", "h(0.5,p1,p1)",
                          "p1 ", "h(nan,p1,p2)", "v(0.5,p1,h(0.5,p2,p99999999999))" };
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) CHECK(aer_layout_load(&m, bad[i]) == -1);
    /* Deep nesting beyond capacity is rejected without overflow. */
    char deep[4096];
    size_t n = 0;
    for (int i = 0; i < 100; i++) n += (size_t)snprintf(deep + n, sizeof deep - n, "h(0.5,p%d,", i);
    n += (size_t)snprintf(deep + n, sizeof deep - n, "p999");
    for (int i = 0; i < 100; i++) deep[n++] = ')';
    deep[n] = '\0';
    CHECK(aer_layout_load(&m, deep) == -1);
}

static void test_capacity(void)
{
    aer_layout l;
    aer_layout_init(&l, 0);
    int ok = 0;
    for (uint32_t i = 1; i < 100; i++) ok += aer_layout_split(&l, (i & 1) ? AER_SPLIT_H : AER_SPLIT_V, i) == 0;
    CHECK(ok == AER_LAYOUT_MAX_PANES - 1);
    CHECK(aer_layout_count(&l) == AER_LAYOUT_MAX_PANES);
    aer_pane_rect rs[AER_LAYOUT_MAX_PANES];
    CHECK(aer_layout_rects(&l, A, 1, rs, AER_LAYOUT_MAX_PANES) == AER_LAYOUT_MAX_PANES);
}

static void test_divider_drag(void)
{
    aer_layout l;
    aer_layout_init(&l, 1);
    aer_layout_split(&l, AER_SPLIT_H, 2);
    aer_layout_split(&l, AER_SPLIT_V, 3); /* 1 | (2 / 3), dividers at x=500 and y=300 (x>500) */
    int root = l.root, inner = l.n[l.root].b;
    CHECK(aer_layout_divider_at(&l, A, 1, 500, 10, 0) == root);
    CHECK(aer_layout_divider_at(&l, A, 1, 499, 10, 0) == -1);
    CHECK(aer_layout_divider_at(&l, A, 1, 498, 10, 2) == root);
    CHECK(aer_layout_divider_at(&l, A, 1, 700, 300, 0) == inner);
    CHECK(aer_layout_divider_at(&l, A, 1, 100, 300, 0) == -1); /* inner divider spans only the right side */
    CHECK(aer_layout_divider_at(&l, A, 1, 500, 300, 3) == root); /* junction: outer wins */
    CHECK(aer_layout_divider_at(&l, A, 1, -5, 300, 3) == -1);
    CHECK(aer_layout_drag(&l, A, 1, root, 700, 10));
    CHECK(rect_of(&l, 1).w == 700 && rect_of(&l, 2).x == 701);
    CHECK(!aer_layout_drag(&l, A, 1, root, 700, 10)); /* unchanged */
    CHECK(aer_layout_drag(&l, A, 1, inner, 0, 450));
    int h2 = rect_of(&l, 2).h;
    CHECK(h2 >= 449 && h2 <= 450 && rect_of(&l, 3).y == h2 + 1);
    aer_layout_drag(&l, A, 1, root, -1000, 0); /* clamped to 5% */
    CHECK(rect_of(&l, 1).w == 50);
    aer_layout_drag(&l, A, 1, root, 99999, 0); /* clamped to 95% */
    CHECK(rect_of(&l, 1).w == 950);
    CHECK(!aer_layout_drag(&l, A, 1, -1, 0, 0) && !aer_layout_drag(&l, A, 1, AER_LAYOUT_MAX_NODES, 0, 0));
    int leaf = l.n[root].a;
    CHECK(!aer_layout_drag(&l, A, 1, leaf, 10, 10));
    aer_layout_toggle_zoom(&l);
    CHECK(aer_layout_divider_at(&l, A, 1, 500, 10, 0) == -1);
}

/* Arranged layouts tile the area exactly: n rects, disjoint, inside A, areas + gaps fill A. */
static void check_tiling(const aer_layout *l, size_t n)
{
    aer_pane_rect rs[AER_LAYOUT_MAX_PANES];
    size_t k = aer_layout_rects(l, A, 0, rs, AER_LAYOUT_MAX_PANES);
    CHECK(k == n);
    long area = 0;
    for (size_t i = 0; i < k; i++) {
        aer_rect r = rs[i].r;
        CHECK(r.x >= A.x && r.y >= A.y && r.x + r.w <= A.x + A.w && r.y + r.h <= A.y + A.h && r.w > 0 && r.h > 0);
        area += (long)r.w * r.h;
        for (size_t j = i + 1; j < k; j++) {
            aer_rect q = rs[j].r;
            bool apart = r.x + r.w <= q.x || q.x + q.w <= r.x || r.y + r.h <= q.y || q.y + q.h <= r.y;
            CHECK(apart);
        }
    }
    CHECK(area == (long)A.w * A.h); /* gap 0: exact cover */
}

static void test_arrange(void)
{
    for (size_t n = 1; n <= 9; n++)
        for (int mode = AER_ARRANGE_COLUMNS; mode <= AER_ARRANGE_MAIN; mode++) {
            aer_layout l;
            aer_layout_init(&l, 100);
            for (uint32_t p = 1; p < n; p++) aer_layout_split(&l, (p & 1) ? AER_SPLIT_H : AER_SPLIT_V, 100 + p);
            aer_layout_focus_pane(&l, 100 + (uint32_t)(n / 2));
            aer_layout_toggle_zoom(&l);
            CHECK(aer_layout_arrange(&l, (enum aer_arrange)mode) == 0);
            CHECK(aer_layout_count(&l) == n);
            CHECK(aer_layout_focused(&l) == 100 + (uint32_t)(n / 2));
            CHECK(l.zoomed == -1);
            for (uint32_t p = 0; p < n; p++) CHECK(rect_of(&l, 100 + p).w > 0);
            check_tiling(&l, n);
            char buf[1024];
            aer_layout r;
            CHECK(aer_layout_save(&l, buf, sizeof buf) > 0 && aer_layout_load(&r, buf) == 0); /* still serializable */
        }
    /* Shapes. */
    aer_layout l;
    aer_layout_init(&l, 1);
    for (uint32_t p = 2; p <= 4; p++) aer_layout_split(&l, AER_SPLIT_V, p);
    aer_layout_arrange(&l, AER_ARRANGE_GRID); /* 2 x 2, equal */
    aer_rect r1 = rect_of(&l, 1), r2 = rect_of(&l, 2), r3 = rect_of(&l, 3), r4 = rect_of(&l, 4);
    CHECK(r1.y == r2.y && r3.y == r4.y && r1.x == r3.x && r2.x == r4.x && r1.y < r3.y && r1.x < r2.x);
    CHECK(r1.w - r2.w <= 1 && r2.w - r1.w <= 1 && r1.h - r3.h <= 1 && r3.h - r1.h <= 1);
    aer_layout_arrange(&l, AER_ARRANGE_COLUMNS); /* 4 equal columns, reading order kept */
    r1 = rect_of(&l, 1), r2 = rect_of(&l, 2), r3 = rect_of(&l, 3), r4 = rect_of(&l, 4);
    CHECK(r1.x < r2.x && r2.x < r3.x && r3.x < r4.x && r1.h == r4.h);
    CHECK(r1.w - r4.w <= 2 && r4.w - r1.w <= 2);
    aer_layout_focus_pane(&l, 3);
    aer_layout_arrange(&l, AER_ARRANGE_MAIN); /* 3 main on the left, 1 2 4 stacked right */
    r3 = rect_of(&l, 3);
    CHECK(r3.x == 0 && r3.h == A.h && r3.w > A.w / 2);
    CHECK(rect_of(&l, 1).y < rect_of(&l, 2).y && rect_of(&l, 2).y < rect_of(&l, 4).y);
    /* 3 panes in a grid: 2 columns, the last row is one full-width pane. */
    aer_layout_init(&l, 1);
    aer_layout_split(&l, AER_SPLIT_H, 2);
    aer_layout_split(&l, AER_SPLIT_H, 3);
    aer_layout_arrange(&l, AER_ARRANGE_GRID);
    CHECK(rect_of(&l, 3).w == A.w && rect_of(&l, 3).y > 0);
}

static void test_split_auto(void)
{
    aer_layout l;
    aer_layout_init(&l, 1);
    CHECK(aer_layout_split_auto(&l, A, 1, 2) == AER_SPLIT_H); /* 1001 x 601: wider -> side by side */
    CHECK(aer_layout_split_auto(&l, A, 1, 3) == AER_SPLIT_V); /* pane 2 is 500 x 601 -> stacked */
    CHECK(aer_layout_focused(&l) == 3);
    aer_layout_init(&l, 1);
    for (uint32_t p = 2; p <= AER_LAYOUT_MAX_PANES; p++) CHECK(aer_layout_split_auto(&l, A, 1, p) >= 0);
    CHECK(aer_layout_split_auto(&l, A, 1, 999) == -1); /* full */
}

int main(void)
{
    test_split_geometry_and_focus();
    test_close_resize_zoom_swap();
    test_serialize();
    test_capacity();
    test_divider_drag();
    test_arrange();
    test_split_auto();
    if (failures) { fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    puts("layout: all tests passed");
    return 0;
}
