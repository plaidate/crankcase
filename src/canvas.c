// canvas.c — 1-bit + transparency pixel canvas with drawing ops (no raylib deps)
#include "canvas.h"
#include <stdlib.h>
#include <string.h>

bool cc_canvas_init(CcCanvas *c, int w, int h, unsigned char fill)
{
    if (w <= 0 || h <= 0 || w > 8192 || h > 8192) return false;
    c->w = w;
    c->h = h;
    c->px = malloc((size_t)w * h);
    if (!c->px) return false;
    memset(c->px, fill, (size_t)w * h);
    return true;
}

void cc_canvas_free(CcCanvas *c)
{
    free(c->px);
    memset(c, 0, sizeof *c);
}

void cc_canvas_copy(CcCanvas *dst, const CcCanvas *src)
{
    if (dst->w != src->w || dst->h != src->h) {
        cc_canvas_free(dst);
        cc_canvas_init(dst, src->w, src->h, CV_WHITE);
    }
    memcpy(dst->px, src->px, (size_t)src->w * src->h);
}

unsigned char cc_canvas_get(const CcCanvas *c, int x, int y)
{
    if (x < 0 || y < 0 || x >= c->w || y >= c->h) return CV_CLEAR;
    return c->px[y * c->w + x];
}

static void put(CcCanvas *c, int x, int y, unsigned char v, const unsigned char *pat)
{
    if (x < 0 || y < 0 || x >= c->w || y >= c->h) return;
    if (pat) {
        int bit = (pat[y & 7] >> (7 - (x & 7))) & 1;
        if (!bit) {
            if (v == CV_CLEAR) return;            // pattern eraser: skip clear bits
            v = (v == CV_BLACK) ? CV_WHITE : CV_BLACK;
        }
    }
    c->px[y * c->w + x] = v;
}

void cc_canvas_set(CcCanvas *c, int x, int y, unsigned char v)
{
    put(c, x, y, v, NULL);
}

void cc_canvas_stamp(CcCanvas *c, int x, int y, unsigned char v,
                     const unsigned char *pat, int brush)
{
    int off = brush / 2;
    for (int dy = 0; dy < brush; dy++)
        for (int dx = 0; dx < brush; dx++)
            put(c, x + dx - off, y + dy - off, v, pat);
}

void cc_canvas_line(CcCanvas *c, int x0, int y0, int x1, int y1, unsigned char v,
                    const unsigned char *pat, int brush)
{
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        cc_canvas_stamp(c, x0, y0, v, pat, brush);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void norm2(int *a, int *b) { if (*a > *b) { int t = *a; *a = *b; *b = t; } }

void cc_canvas_rect(CcCanvas *c, int x0, int y0, int x1, int y1, unsigned char v,
                    const unsigned char *pat, bool fill)
{
    norm2(&x0, &x1);
    norm2(&y0, &y1);
    for (int y = y0; y <= y1; y++)
        for (int x = x0; x <= x1; x++)
            if (fill || y == y0 || y == y1 || x == x0 || x == x1)
                put(c, x, y, v, pat);
}

void cc_canvas_ellipse(CcCanvas *c, int x0, int y0, int x1, int y1, unsigned char v,
                       const unsigned char *pat, bool fill)
{
    norm2(&x0, &x1);
    norm2(&y0, &y1);
    // work in doubled coordinates to handle even diameters without floats
    long cx2 = x0 + x1, cy2 = y0 + y1;
    long rx = x1 - x0 + 1, ry = y1 - y0 + 1;    // diameters
    long r = rx * rx * ry * ry;
    for (int y = y0; y <= y1; y++) {
        for (int x = x0; x <= x1; x++) {
            long ddx = 2 * x - cx2, ddy = 2 * y - cy2;
            long d = ddx * ddx * ry * ry + ddy * ddy * rx * rx;
            if (d <= r) {
                if (fill) { put(c, x, y, v, pat); continue; }
                // outline: keep only pixels with a neighbor outside the ellipse
                long dl = (ddx-2)*(ddx-2)*ry*ry + ddy*ddy*rx*rx;
                long dr = (ddx+2)*(ddx+2)*ry*ry + ddy*ddy*rx*rx;
                long du = ddx*ddx*ry*ry + (ddy-2)*(ddy-2)*rx*rx;
                long dd = ddx*ddx*ry*ry + (ddy+2)*(ddy+2)*rx*rx;
                if (dl > r || dr > r || du > r || dd > r) put(c, x, y, v, pat);
            }
        }
    }
}

void cc_canvas_flood(CcCanvas *c, int x, int y, unsigned char v,
                     const unsigned char *pat)
{
    if (x < 0 || y < 0 || x >= c->w || y >= c->h) return;
    unsigned char target = c->px[y * c->w + x];

    // collect the region into a mask first so pattern writes don't confuse the search
    unsigned char *mask = calloc((size_t)c->w * c->h, 1);
    if (!mask) return;
    int cap = 1024, top = 0;
    int *stack = malloc(cap * 2 * sizeof(int));
    if (!stack) { free(mask); return; }
    stack[0] = x; stack[1] = y; top = 1;
    while (top > 0) {
        top--;
        int px = stack[top*2], py = stack[top*2+1];
        if (px < 0 || py < 0 || px >= c->w || py >= c->h) continue;
        if (mask[py * c->w + px] || c->px[py * c->w + px] != target) continue;
        mask[py * c->w + px] = 1;
        if (top + 4 >= cap) {
            cap *= 2;
            stack = realloc(stack, cap * 2 * sizeof(int));
        }
        stack[top*2] = px+1; stack[top*2+1] = py; top++;
        stack[top*2] = px-1; stack[top*2+1] = py; top++;
        stack[top*2] = px; stack[top*2+1] = py+1; top++;
        stack[top*2] = px; stack[top*2+1] = py-1; top++;
    }
    for (int yy = 0; yy < c->h; yy++)
        for (int xx = 0; xx < c->w; xx++)
            if (mask[yy * c->w + xx]) put(c, xx, yy, v, pat);
    free(stack);
    free(mask);
}
