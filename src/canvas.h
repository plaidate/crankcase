// canvas.h — 1-bit + transparency pixel canvas with drawing ops (no raylib deps)
#pragma once
#include <stdbool.h>

// pixel values
#define CV_BLACK 0
#define CV_WHITE 1
#define CV_CLEAR 2

typedef struct {
    int w, h;
    unsigned char *px;
} CcCanvas;

// pat: 8-byte 8x8 pattern rows (bit set = color, clear = inverse), or NULL for solid.
// For CV_CLEAR with a pattern, clear bits leave pixels untouched.

bool cc_canvas_init(CcCanvas *c, int w, int h, unsigned char fill);
void cc_canvas_free(CcCanvas *c);
void cc_canvas_copy(CcCanvas *dst, const CcCanvas *src);

unsigned char cc_canvas_get(const CcCanvas *c, int x, int y);
void cc_canvas_set(CcCanvas *c, int x, int y, unsigned char v);

void cc_canvas_stamp(CcCanvas *c, int x, int y, unsigned char v,
                     const unsigned char *pat, int brush);
void cc_canvas_line(CcCanvas *c, int x0, int y0, int x1, int y1, unsigned char v,
                    const unsigned char *pat, int brush);
void cc_canvas_rect(CcCanvas *c, int x0, int y0, int x1, int y1, unsigned char v,
                    const unsigned char *pat, bool fill);
void cc_canvas_ellipse(CcCanvas *c, int x0, int y0, int x1, int y1, unsigned char v,
                       const unsigned char *pat, bool fill);
void cc_canvas_flood(CcCanvas *c, int x, int y, unsigned char v,
                     const unsigned char *pat);
