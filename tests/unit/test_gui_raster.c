#include "unit.h"

#include <stdbool.h>
#include <time.h>

#include "gui_raster.h"

#define W 20
#define H 10
#define BLACK 0x000000u
#define WHITE 0xFFFFFFu

static int count_set(const Canvas *c) {
    int n = 0;
    for (int i = 0; i < c->w * c->h; i++)
        if (c->px[i] != BLACK) n++;
    return n;
}

static bool set(const Canvas *c, int x, int y) { return canvas_get(c, x, y) != BLACK; }

static void fresh(Canvas *c) {
    canvas_free(c);
    CHECK(canvas_init(c, W, H, BLACK));
}

static double ms_since(clock_t t0) { return (double)(clock() - t0) * 1000.0 / CLOCKS_PER_SEC; }

static void test_rect(Canvas *c) {
    fresh(c);
    canvas_rect(c, 2, 3, 4, 2, WHITE, true);
    CHECK_INT(count_set(c), 8);
    CHECK(set(c, 2, 3));
    CHECK(set(c, 5, 4));
    CHECK(!set(c, 6, 3));
    CHECK(!set(c, 2, 5));

    fresh(c);
    canvas_rect(c, 5, 1, 5, 5, WHITE, false);
    CHECK(set(c, 5, 1));
    CHECK(set(c, 9, 5));
    CHECK(set(c, 7, 1));
    CHECK(!set(c, 7, 3));
    CHECK_INT(count_set(c), 16);

    fresh(c);
    canvas_rect(c, 2, 2, 0, 3, WHITE, true);
    canvas_rect(c, 2, 2, 3, -1, WHITE, true);
    canvas_rect(c, 2, 2, 0, 3, WHITE, false);
    canvas_rect(c, 2, 2, 3, -1, WHITE, false);
    CHECK_INT(count_set(c), 0);

    /* 1-wide and 1-high outlines are solid */
    fresh(c);
    canvas_rect(c, 1, 1, 1, 3, WHITE, false);
    CHECK_INT(count_set(c), 3);
    fresh(c);
    canvas_rect(c, 1, 1, 4, 1, WHITE, false);
    CHECK_INT(count_set(c), 4);
}

static void test_circle(Canvas *c) {
    fresh(c);
    canvas_circle(c, 10, 5, 3, WHITE, true);
    CHECK_INT(count_set(c), 29);
    CHECK(set(c, 13, 5));
    CHECK(set(c, 12, 7));
    CHECK(!set(c, 13, 6));

    fresh(c);
    canvas_circle(c, 10, 5, 3, WHITE, false);
    CHECK(!set(c, 10, 5));
    CHECK(set(c, 13, 5));
    CHECK(set(c, 10, 8));

    fresh(c);
    canvas_circle(c, 10, 5, 0, WHITE, true);
    CHECK_INT(count_set(c), 1);
    CHECK(set(c, 10, 5));
    fresh(c);
    canvas_circle(c, 10, 5, 0, WHITE, false);
    CHECK_INT(count_set(c), 1);

    fresh(c);
    canvas_circle(c, 10, 5, -2, WHITE, true);
    CHECK_INT(count_set(c), 0);
}

static void test_line(Canvas *c) {
    fresh(c);
    canvas_line(c, 0, 0, 4, 4, WHITE, 1);
    CHECK_INT(count_set(c), 5);
    for (int i = 0; i < 5; i++) CHECK(set(c, i, i));

    fresh(c);
    canvas_line(c, 2, 5, 6, 5, WHITE, 3);
    CHECK_INT(count_set(c), 21);
    CHECK(set(c, 1, 4));
    CHECK(set(c, 7, 6));
    CHECK(!set(c, 0, 5));
    CHECK(!set(c, 8, 5));
    CHECK(!set(c, 4, 3));
    CHECK(!set(c, 4, 7));

    /* reversed ends draw the same pixels */
    fresh(c);
    canvas_line(c, 6, 5, 2, 5, WHITE, 3);
    CHECK_INT(count_set(c), 21);

    /* a single point */
    fresh(c);
    canvas_line(c, 3, 3, 3, 3, WHITE, 1);
    CHECK_INT(count_set(c), 1);

    /* thick 2 stamps from -(2-1)/2 = 0: x..x+1, y..y+1 */
    fresh(c);
    canvas_line(c, 5, 5, 5, 5, WHITE, 2);
    CHECK_INT(count_set(c), 4);
    CHECK(set(c, 5, 5));
    CHECK(set(c, 6, 6));
    CHECK(!set(c, 4, 4));

    /* a long line starting far outside draws exactly the pixels Bresenham
     * gives inside the buffer: here a 45-degree line through (0,0) */
    fresh(c);
    canvas_line(c, -1000, -1000, 1000, 1000, WHITE, 1);
    CHECK_INT(count_set(c), H);
    for (int i = 0; i < H; i++) CHECK(set(c, i, i));
}

static void test_clip(Canvas *c) {
    clock_t t0;

    fresh(c);
    t0 = clock();
    canvas_line(c, -1000000000, 0, 1000000000, 5, WHITE, 1);
    CHECK(ms_since(t0) < 50.0 * UNIT_TIME_SCALE);
    CHECK_INT(count_set(c), W);   /* y is about 2.5 across the buffer: one pixel per column */

    fresh(c);
    t0 = clock();
    canvas_rect(c, -5, -5, 1000000, 1000000, WHITE, true);
    CHECK(ms_since(t0) < 50.0 * UNIT_TIME_SCALE);
    CHECK_INT(count_set(c), W * H);

    fresh(c);
    t0 = clock();
    canvas_rect(c, -5, -5, 1000000, 1000000, WHITE, false);
    CHECK(ms_since(t0) < 50.0 * UNIT_TIME_SCALE);
    CHECK_INT(count_set(c), 0);   /* the border is far away */

    fresh(c);
    t0 = clock();
    canvas_circle(c, 1000000, 5, 999995, WHITE, true);
    CHECK(ms_since(t0) < 50.0 * UNIT_TIME_SCALE);
    CHECK(set(c, 5, 5));
    CHECK(!set(c, 4, 5));   /* x = 5 is exactly on the circle: 999995^2 */

    fresh(c);
    t0 = clock();
    canvas_circle(c, 1000000, 5, 999995, WHITE, false);
    CHECK(ms_since(t0) < 50.0 * UNIT_TIME_SCALE);
    CHECK(set(c, 5, 5));
    CHECK(!set(c, 10, 5));

    /* int extremes must neither overflow nor take long */
    fresh(c);
    t0 = clock();
    canvas_rect(c, -2000000000, -2000000000, 2147483647, 2147483647, WHITE, true);
    canvas_circle(c, 2000000000, -2000000000, 2000000000, WHITE, true);
    canvas_circle(c, 0, 0, 2147483647, WHITE, false);
    canvas_line(c, -2000000000, 2000000000, 2000000000, -2000000000, WHITE, 100);
    canvas_line(c, -2147483647 - 1, -2147483647 - 1, 2147483647, 2147483647, WHITE, 1);
    canvas_text(c, -2000000000, 5, "abc", 3, WHITE, 8);
    CHECK(ms_since(t0) < 50.0 * UNIT_TIME_SCALE);
    fresh(c);
    canvas_rect(c, 3, 3, 2147483647, 2147483647, WHITE, true);
    CHECK(set(c, 19, 9));
    CHECK(!set(c, 2, 3));
}

static void test_text(Canvas *c) {
    fresh(c);
    canvas_text(c, 0, 0, "\xC3\xA9", 2, WHITE, 8);
    CHECK(set(c, 0, 0));
    CHECK(set(c, 5, 0));
    CHECK(set(c, 0, 6));
    CHECK(set(c, 5, 6));
    CHECK(!set(c, 1, 1));
    CHECK(!set(c, 6, 0));
    CHECK(!set(c, 0, 7));

    Canvas d;
    CHECK(canvas_init(&d, 40, 30, BLACK));
    canvas_text(&d, 0, 0, "\xC3\xA9", 2, WHITE, 16);
    CHECK(set(&d, 11, 13));
    CHECK(set(&d, 0, 0));
    CHECK(set(&d, 1, 1));
    CHECK(!set(&d, 2, 2));
    CHECK(!set(&d, 12, 0));
    canvas_free(&d);

    /* clipped and partly outside text must be safe */
    fresh(c);
    canvas_text(c, -3, -3, "Hi", 2, WHITE, 8);
    canvas_text(c, 18, 8, "Hi", 2, WHITE, 64);
    canvas_text(c, 0, 0, "", 0, WHITE, 8);

    /* an invalid byte draws one box */
    fresh(c);
    canvas_text(c, 0, 0, "\xFF", 1, WHITE, 8);
    CHECK(set(c, 5, 6));
    CHECK_INT(canvas_text_width("\xFF", 1, 8), 8);

    /* a second character starts 8 pixels to the right */
    fresh(c);
    canvas_text(c, 0, 0, "\xC3\xA9\xC3\xA9", 4, WHITE, 8);
    CHECK(set(c, 8, 0));
    CHECK(set(c, 13, 6));
    CHECK(!set(c, 6, 0));
}

static void test_font(void) {
    for (int i = 0; i < 8; i++) CHECK_INT(gui_font[0][i], 0);
    for (int g = 1; g < 96; g++) {
        int any = 0, bad = 0;
        for (int r = 0; r < 8; r++) {
            if (gui_font[g][r]) any = 1;
            if (r == 7 && gui_font[g][r]) bad = 1;
            if (gui_font[g][r] & 0x03) bad = 1;   /* columns 6-7 */
        }
        CHECK(any);
        CHECK(!bad);
    }
    /* the box: full top and bottom rows, sides only in between */
    CHECK_INT(gui_font[95][0], 0xFC);
    CHECK_INT(gui_font[95][6], 0xFC);
    for (int r = 1; r < 6; r++) CHECK_INT(gui_font[95][r], 0x84);
    /* every glyph differs from every other */
    int dup = 0;
    for (int a = 0; a < 96; a++)
        for (int b = a + 1; b < 96; b++)
            if (memcmp(gui_font[a], gui_font[b], 8) == 0) dup++;
    CHECK_INT(dup, 0);
}

static void test_width(void) {
    CHECK_INT(canvas_text_width("abc", 3, 16), 48);
    CHECK_INT(canvas_text_width("\xC3\xA9", 2, 8), 8);
    CHECK_INT(canvas_text_width("", 0, 8), 0);
    CHECK_INT(canvas_text_width("abc", 3, 12), 48);   /* round(12/8) = 2 */
    CHECK_INT(canvas_text_width("abc", 3, 11), 24);   /* round(11/8) = 1 */
}

static void test_colors(void) {
    uint32_t v = 0;
    CHECK(color_by_name("Orange", 6, &v));
    CHECK_INT(v, 0xFFA500);
    uint32_t a = 1, b = 2;
    CHECK(color_by_name("grey", 4, &a));
    CHECK(color_by_name("GRAY", 4, &b));
    CHECK_INT(a, b);
    CHECK_INT(a, 0x808080);
    CHECK(!color_by_name("nope", 4, &v));
    CHECK(!color_by_name("", 0, &v));
    CHECK(!color_by_name("gra", 3, &v));
    CHECK(!color_by_name("grayy", 5, &v));
    CHECK(color_by_name("green", 5, &v));
    CHECK_INT(v, 0x008000);
    CHECK(color_by_name("olive", 5, &v));
    CHECK_INT(v, 0x808000);
    int n = 0;
    const char *const *names = color_names(&n);
    CHECK_INT(n, 20);
    int resolved = 0;
    for (int i = 0; i < n; i++)
        if (color_by_name(names[i], strlen(names[i]), &v)) resolved++;
    CHECK_INT(resolved, 20);
}

static void run_tests(void) {
    Canvas c = {0, 0, NULL};
    test_rect(&c);
    test_circle(&c);
    test_line(&c);
    test_clip(&c);
    test_text(&c);
    test_font();
    test_width();
    test_colors();
    canvas_free(&c);
    CHECK(!canvas_init(&c, 0, 5, 0));
    canvas_free(&c);
}

UNIT_MAIN()
