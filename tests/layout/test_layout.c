#include "nt/layout.h"

#include <stdio.h>
#include <string.h>

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static const nt_rect A = { 0, 0, 1001, 601 };

static nt_rect rect_of(const nt_layout *l, uint32_t pane)
{
    nt_pane_rect rs[NT_LAYOUT_MAX_PANES];
    size_t n = nt_layout_rects(l, A, 1, rs, NT_LAYOUT_MAX_PANES);
    for (size_t i = 0; i < n; i++) if (rs[i].pane == pane) return rs[i].r;
    return (nt_rect){ -1, -1, -1, -1 };
}

static void test_split_geometry_and_focus(void)
{
    nt_layout l;
    nt_layout_init(&l, 1);
    CHECK(nt_layout_split(&l, NT_SPLIT_H, 2) == 0); /* 1 | 2 */
    CHECK(nt_layout_focused(&l) == 2);
    CHECK(nt_layout_split(&l, NT_SPLIT_V, 3) == 0); /* 1 | (2 / 3) */
    CHECK(nt_layout_count(&l) == 3);
    nt_rect r1 = rect_of(&l, 1), r2 = rect_of(&l, 2), r3 = rect_of(&l, 3);
    CHECK(r1.x == 0 && r1.w == 500 && r1.h == 601);
    CHECK(r2.x == 501 && r2.w == 500 && r2.y == 0 && r2.h == 300);
    CHECK(r3.y == 301 && r3.h == 300);
    /* Rects tile the area exactly: sum of areas + gaps. */
    CHECK(r1.w * r1.h + r2.w * r2.h + r3.w * r3.h + 1 * 601 + 500 * 1 == 1001 * 601);

    CHECK(nt_layout_focus_dir(&l, A, 1, NT_DIR_LEFT) && nt_layout_focused(&l) == 1);
    CHECK(!nt_layout_focus_dir(&l, A, 1, NT_DIR_LEFT));
    CHECK(nt_layout_focus_dir(&l, A, 1, NT_DIR_RIGHT) && nt_layout_focused(&l) == 2);
    CHECK(nt_layout_focus_dir(&l, A, 1, NT_DIR_DOWN) && nt_layout_focused(&l) == 3);
    CHECK(nt_layout_focus_dir(&l, A, 1, NT_DIR_UP) && nt_layout_focused(&l) == 2);
}

static void test_close_resize_zoom_swap(void)
{
    nt_layout l;
    nt_layout_init(&l, 1);
    nt_layout_split(&l, NT_SPLIT_H, 2);
    nt_layout_split(&l, NT_SPLIT_V, 3);
    CHECK(nt_layout_resize(&l, NT_DIR_LEFT, 0.1f)); /* focused 3: move vertical divider left */
    CHECK(rect_of(&l, 1).w == 400);
    CHECK(nt_layout_resize(&l, NT_DIR_DOWN, 0.2f));
    CHECK(rect_of(&l, 2).h == 420);
    for (int i = 0; i < 20; i++) nt_layout_resize(&l, NT_DIR_RIGHT, 0.1f);
    CHECK(rect_of(&l, 1).w == 950); /* clamped at 0.95 */

    nt_layout_toggle_zoom(&l);
    nt_pane_rect rs[4];
    CHECK(nt_layout_rects(&l, A, 1, rs, 4) == 1 && rs[0].pane == 3 && rs[0].r.w == 1001);
    nt_layout_toggle_zoom(&l);
    CHECK(nt_layout_rects(&l, A, 1, rs, 4) == 3);

    nt_layout_balance(&l);
    CHECK(rect_of(&l, 1).w == 500);
    CHECK(nt_layout_swap_dir(&l, A, 1, NT_DIR_LEFT)); /* 3 <-> 1 */
    CHECK(nt_layout_focused(&l) == 3 && rect_of(&l, 3).x == 0);

    CHECK(nt_layout_close_focused(&l) == 0);
    CHECK(nt_layout_count(&l) == 2);
    CHECK(rect_of(&l, 2).w == 1001 || rect_of(&l, 1).w == 1001);
    CHECK(nt_layout_remove(&l, 2) == 0);
    CHECK(nt_layout_count(&l) == 1 && nt_layout_focused(&l) == 1);
    CHECK(nt_layout_close_focused(&l) == -1); /* never remove the last pane */
}

static void test_serialize(void)
{
    nt_layout l, m;
    nt_layout_init(&l, 7);
    nt_layout_split(&l, NT_SPLIT_H, 8);
    nt_layout_split(&l, NT_SPLIT_V, 9);
    char buf[256];
    CHECK(nt_layout_save(&l, buf, sizeof buf) > 0);
    CHECK(!strcmp(buf, "h(0.500,p7,v(0.500,p8,p9))"));
    CHECK(nt_layout_load(&m, buf) == 0);
    char buf2[256];
    nt_layout_save(&m, buf2, sizeof buf2);
    CHECK(!strcmp(buf, buf2));
    CHECK(nt_layout_save(&l, buf, 8) == 0); /* too small */
    const char *bad[] = { "", "p", "x1", "h(0.5,p1)", "h(0.5,p1,p2", "h(2,p1,p2)", "h(0.5,p1,p1)",
                          "p1 ", "h(nan,p1,p2)", "v(0.5,p1,h(0.5,p2,p99999999999))" };
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) CHECK(nt_layout_load(&m, bad[i]) == -1);
    /* Deep nesting beyond capacity is rejected without overflow. */
    char deep[4096];
    size_t n = 0;
    for (int i = 0; i < 100; i++) n += (size_t)snprintf(deep + n, sizeof deep - n, "h(0.5,p%d,", i);
    n += (size_t)snprintf(deep + n, sizeof deep - n, "p999");
    for (int i = 0; i < 100; i++) deep[n++] = ')';
    deep[n] = '\0';
    CHECK(nt_layout_load(&m, deep) == -1);
}

static void test_capacity(void)
{
    nt_layout l;
    nt_layout_init(&l, 0);
    int ok = 0;
    for (uint32_t i = 1; i < 100; i++) ok += nt_layout_split(&l, (i & 1) ? NT_SPLIT_H : NT_SPLIT_V, i) == 0;
    CHECK(ok == NT_LAYOUT_MAX_PANES - 1);
    CHECK(nt_layout_count(&l) == NT_LAYOUT_MAX_PANES);
    nt_pane_rect rs[NT_LAYOUT_MAX_PANES];
    CHECK(nt_layout_rects(&l, A, 1, rs, NT_LAYOUT_MAX_PANES) == NT_LAYOUT_MAX_PANES);
}

int main(void)
{
    test_split_geometry_and_focus();
    test_close_resize_zoom_swap();
    test_serialize();
    test_capacity();
    if (failures) { fprintf(stderr, "%d failure(s)\n", failures); return 1; }
    puts("layout: all tests passed");
    return 0;
}
