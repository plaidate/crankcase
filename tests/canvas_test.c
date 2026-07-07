// canvas_test.c — headless unit tests for the 1-bit canvas (no raylib)
#include "../src/canvas.h"
#include <stdio.h>
#include <string.h>

static int fails = 0;
#define CHECK(cond) do { \
        if (!(cond)) { fails++; printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); } \
    } while (0)

static int count_val(const CcCanvas *c, unsigned char v)
{
    int n = 0;
    for (int i = 0; i < c->w * c->h; i++) if (c->px[i] == v) n++;
    return n;
}

int main(void)
{
    CcCanvas c;

    // init fills
    CHECK(cc_canvas_init(&c, 16, 16, CV_WHITE));
    CHECK(count_val(&c, CV_WHITE) == 256);

    // set/get + bounds safety
    cc_canvas_set(&c, 3, 4, CV_BLACK);
    CHECK(cc_canvas_get(&c, 3, 4) == CV_BLACK);
    CHECK(cc_canvas_get(&c, -1, 0) == CV_CLEAR);
    CHECK(cc_canvas_get(&c, 16, 0) == CV_CLEAR);
    cc_canvas_set(&c, -5, -5, CV_BLACK);      // must not crash or write
    cc_canvas_set(&c, 99, 99, CV_BLACK);

    // line endpoints and continuity
    cc_canvas_free(&c);
    cc_canvas_init(&c, 16, 16, CV_WHITE);
    cc_canvas_line(&c, 0, 0, 15, 15, CV_BLACK, NULL, 1);
    CHECK(cc_canvas_get(&c, 0, 0) == CV_BLACK);
    CHECK(cc_canvas_get(&c, 15, 15) == CV_BLACK);
    CHECK(count_val(&c, CV_BLACK) == 16);     // perfect diagonal

    // rect outline vs fill pixel counts
    cc_canvas_free(&c);
    cc_canvas_init(&c, 16, 16, CV_WHITE);
    cc_canvas_rect(&c, 2, 2, 9, 9, CV_BLACK, NULL, false);
    CHECK(count_val(&c, CV_BLACK) == 28);     // 8x8 outline = 4*8 - 4
    cc_canvas_rect(&c, 2, 2, 9, 9, CV_BLACK, NULL, true);
    CHECK(count_val(&c, CV_BLACK) == 64);
    // reversed corners normalize
    cc_canvas_rect(&c, 14, 14, 12, 12, CV_BLACK, NULL, true);
    CHECK(count_val(&c, CV_BLACK) == 73);

    // flood fill stays inside a closed boundary
    cc_canvas_free(&c);
    cc_canvas_init(&c, 16, 16, CV_WHITE);
    cc_canvas_rect(&c, 4, 4, 11, 11, CV_BLACK, NULL, false);
    cc_canvas_flood(&c, 7, 7, CV_BLACK, NULL);
    CHECK(count_val(&c, CV_BLACK) == 64);     // outline + 6x6 interior
    CHECK(cc_canvas_get(&c, 0, 0) == CV_WHITE);

    // flood fill on same value is a no-op (no infinite loop)
    cc_canvas_flood(&c, 0, 0, CV_WHITE, NULL);
    CHECK(cc_canvas_get(&c, 0, 0) == CV_WHITE);

    // 50% checker pattern: half color, half inverse
    cc_canvas_free(&c);
    cc_canvas_init(&c, 8, 8, CV_CLEAR);
    static const unsigned char checker[8] =
        { 0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55 };
    cc_canvas_rect(&c, 0, 0, 7, 7, CV_BLACK, checker, true);
    CHECK(count_val(&c, CV_BLACK) == 32);
    CHECK(count_val(&c, CV_WHITE) == 32);

    // pattern eraser: clear bits leave pixels untouched
    cc_canvas_free(&c);
    cc_canvas_init(&c, 8, 8, CV_BLACK);
    cc_canvas_rect(&c, 0, 0, 7, 7, CV_CLEAR, checker, true);
    CHECK(count_val(&c, CV_CLEAR) == 32);
    CHECK(count_val(&c, CV_BLACK) == 32);

    // ellipse: filled circle stays inside bounding box, outline is a subset
    cc_canvas_free(&c);
    cc_canvas_init(&c, 17, 17, CV_WHITE);
    cc_canvas_ellipse(&c, 2, 2, 14, 14, CV_BLACK, NULL, true);
    int filled = count_val(&c, CV_BLACK);
    CHECK(filled > 100 && filled <= 169);     // roughly pi/4 of 13x13, within box
    CHECK(cc_canvas_get(&c, 8, 8) == CV_BLACK);
    CHECK(cc_canvas_get(&c, 2, 2) == CV_WHITE);   // corners outside circle
    cc_canvas_free(&c);
    cc_canvas_init(&c, 17, 17, CV_WHITE);
    cc_canvas_ellipse(&c, 2, 2, 14, 14, CV_BLACK, NULL, false);
    int outline = count_val(&c, CV_BLACK);
    CHECK(outline > 20 && outline < filled);
    CHECK(cc_canvas_get(&c, 8, 8) == CV_WHITE);   // center hollow

    // brush stamp size
    cc_canvas_free(&c);
    cc_canvas_init(&c, 16, 16, CV_WHITE);
    cc_canvas_stamp(&c, 8, 8, CV_BLACK, NULL, 4);
    CHECK(count_val(&c, CV_BLACK) == 16);

    // copy
    CcCanvas d = { 0 };
    cc_canvas_copy(&d, &c);
    CHECK(d.w == 16 && d.h == 16);
    CHECK(memcmp(d.px, c.px, 256) == 0);

    cc_canvas_free(&c);
    cc_canvas_free(&d);

    if (fails == 0) { printf("canvas_test: all tests passed\n"); return 0; }
    printf("canvas_test: %d FAILURES\n", fails);
    return 1;
}
