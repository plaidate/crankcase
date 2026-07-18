// paint.c — 1-bit paint editor: tools, patterns, zoom/pan, imagetable preview
#include "crankcase.h"
#include "editor.h"
#include "raygui.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// on-screen canvas colors (LCD-flavored)
#define PX_WHITE   (Color){ 0xE9, 0xE7, 0xDF, 0xFF }
#define PX_BLACK   (Color){ 0x24, 0x21, 0x1B, 0xFF }
#define CHK_A      (Color){ 0x9A, 0x98, 0x91, 0xFF }
#define CHK_B      (Color){ 0x8A, 0x88, 0x81, 0xFF }

#define TOOLBAR_W 56
#define PATBAR_H 46
#define SIDE_W 190

// 8x8 patterns (bit set = current color); index 0 = solid (no pattern)
static const unsigned char patterns[][8] = {
    { 0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55 },   // 50% checker
    { 0x88, 0x00, 0x22, 0x00, 0x88, 0x00, 0x22, 0x00 },   // 25%
    { 0x77, 0xFF, 0xDD, 0xFF, 0x77, 0xFF, 0xDD, 0xFF },   // 75%
    { 0x80, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00 },   // sparse dots
    { 0xFF, 0x00, 0x00, 0x00, 0xFF, 0x00, 0x00, 0x00 },   // horizontal lines
    { 0x88, 0x88, 0x88, 0x88, 0x88, 0x88, 0x88, 0x88 },   // vertical lines
    { 0x88, 0x44, 0x22, 0x11, 0x88, 0x44, 0x22, 0x11 },   // diagonal
    { 0x11, 0x22, 0x44, 0x88, 0x11, 0x22, 0x44, 0x88 },   // diagonal (other way)
    { 0x99, 0x66, 0x66, 0x99, 0x99, 0x66, 0x66, 0x99 },   // weave
    { 0xFF, 0x88, 0x88, 0x88, 0xFF, 0x08, 0x08, 0x08 },   // bricks
};
#define PATTERN_COUNT ((int)(sizeof patterns / sizeof *patterns))

static const unsigned char *cur_pat(const CcPaint *p)
{
    return p->pattern > 0 ? patterns[p->pattern - 1] : NULL;
}

// --- undo -------------------------------------------------------------------

static void snap_free_all(unsigned char **stack, int *count)
{
    for (int i = 0; i < *count; i++) free(stack[i]);
    *count = 0;
}

static void undo_push(CcPaint *p)
{
    snap_free_all(p->redos, &p->redoCount);
    if (p->undoCount == CC_PAINT_UNDO) {
        free(p->undos[0]);
        memmove(p->undos, p->undos + 1, (CC_PAINT_UNDO - 1) * sizeof(char *));
        p->undoCount--;
    }
    size_t sz = (size_t)p->cv.w * p->cv.h;
    p->undos[p->undoCount] = malloc(sz);
    memcpy(p->undos[p->undoCount], p->cv.px, sz);
    p->undoCount++;
}

static void paint_undo(CcPaint *p)
{
    if (p->undoCount == 0) return;
    size_t sz = (size_t)p->cv.w * p->cv.h;
    if (p->redoCount < CC_PAINT_UNDO) {
        p->redos[p->redoCount] = malloc(sz);
        memcpy(p->redos[p->redoCount], p->cv.px, sz);
        p->redoCount++;
    }
    memcpy(p->cv.px, p->undos[--p->undoCount], sz);
    free(p->undos[p->undoCount]);
    p->version++;
    p->dirty = true;
}

static void paint_redo(CcPaint *p)
{
    if (p->redoCount == 0) return;
    size_t sz = (size_t)p->cv.w * p->cv.h;
    if (p->undoCount < CC_PAINT_UNDO) {
        p->undos[p->undoCount] = malloc(sz);
        memcpy(p->undos[p->undoCount], p->cv.px, sz);
        p->undoCount++;
    }
    memcpy(p->cv.px, p->redos[--p->redoCount], sz);
    free(p->redos[p->redoCount]);
    p->version++;
    p->dirty = true;
}

// --- load / save ---------------------------------------------------------------

static void parse_table_name(CcPaint *p)
{
    const char *t = strstr(p->path, "-table-");
    if (!t) return;
    int cw = 0, ch = 0;
    if (sscanf(t + 7, "%d-%d", &cw, &ch) == 2 && cw > 0 && ch > 0 &&
        p->cv.w % cw == 0 && p->cv.h % ch == 0) {
        p->cellW = cw;
        p->cellH = ch;
    }
}

bool cc_paint_open(CcPaint *p, const char *path)
{
    memset(p, 0, sizeof *p);
    strncpy(p->path, path, sizeof p->path - 1);

    Image img = LoadImage(path);
    if (img.data == NULL) return false;
    ImageFormat(&img, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
    if (!cc_canvas_init(&p->cv, img.width, img.height, CV_WHITE)) {
        UnloadImage(img);
        return false;
    }
    // Bayer 4x4 ordered dither on import: pure b/w pixels are unaffected,
    // grayscale/color sources gain the standard Playdate dither look
    static const int bayer4[4][4] = {
        {  0,  8,  2, 10 }, { 12,  4, 14,  6 },
        {  3, 11,  1,  9 }, { 15,  7, 13,  5 },
    };
    const unsigned char *d = img.data;
    for (int i = 0; i < img.width * img.height; i++) {
        unsigned char r = d[i*4], g = d[i*4+1], b = d[i*4+2], a = d[i*4+3];
        int lum = (r * 299 + g * 587 + b * 114) / 1000;
        int x = i % img.width, y = i / img.width;
        int threshold = (bayer4[y & 3][x & 3] * 255 + 128) / 16;
        p->cv.px[i] = (a < 128) ? CV_CLEAR : (lum <= threshold ? CV_BLACK : CV_WHITE);
    }
    UnloadImage(img);

    p->tool = 0;
    p->color = CV_BLACK;
    p->brush = 1;
    p->zoom = 0;            // 0 = fit on first draw
    p->animFps = 10;
    p->animPlay = true;
    p->version = 1;
    parse_table_name(p);
    return true;
}

void cc_paint_free(CcPaint *p)
{
    cc_canvas_free(&p->cv);
    if (p->tex.id) UnloadTexture(p->tex);
    free(p->rgba);
    snap_free_all(p->undos, &p->undoCount);
    snap_free_all(p->redos, &p->redoCount);
    memset(p, 0, sizeof *p);
}

bool cc_paint_save(CcPaint *p)
{
    int n = p->cv.w * p->cv.h;
    unsigned char *out = malloc((size_t)n * 4);
    for (int i = 0; i < n; i++) {
        unsigned char v = p->cv.px[i];
        unsigned char lum = (v == CV_BLACK) ? 0 : 255;
        unsigned char a = (v == CV_CLEAR) ? 0 : 255;
        out[i*4] = lum; out[i*4+1] = lum; out[i*4+2] = lum; out[i*4+3] = a;
    }
    Image img = {
        .data = out, .width = p->cv.w, .height = p->cv.h,
        .mipmaps = 1, .format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8,
    };
    bool ok = ExportImage(img, p->path);
    free(out);
    if (ok) p->dirty = false;
    return ok;
}

// --- canvas texture cache ------------------------------------------------------

static void refresh_tex(CcPaint *p)
{
    if (p->texVersion == p->version && p->tex.id) return;
    int n = p->cv.w * p->cv.h;
    if (!p->rgba) p->rgba = malloc((size_t)n * 4);
    for (int i = 0; i < n; i++) {
        unsigned char v = p->cv.px[i];
        Color c = (v == CV_BLACK) ? PX_BLACK : PX_WHITE;
        unsigned char a = (v == CV_CLEAR) ? 0 : 255;
        p->rgba[i*4] = c.r; p->rgba[i*4+1] = c.g; p->rgba[i*4+2] = c.b; p->rgba[i*4+3] = a;
    }
    if (!p->tex.id) {
        Image img = {
            .data = p->rgba, .width = p->cv.w, .height = p->cv.h,
            .mipmaps = 1, .format = PIXELFORMAT_UNCOMPRESSED_R8G8B8A8,
        };
        p->tex = LoadTextureFromImage(img);
        SetTextureFilter(p->tex, TEXTURE_FILTER_POINT);
    } else {
        UpdateTexture(p->tex, p->rgba);
    }
    p->texVersion = p->version;
}

// swap two imagetable frames' pixels (frame index = row-major over the sheet)
static void swap_frames(CcPaint *p, int a, int b)
{
    if (p->cellW <= 0) return;
    int cols = p->cv.w / p->cellW;
    int frames = cols * (p->cv.h / p->cellH);
    if (a < 0 || b < 0 || a >= frames || b >= frames || a == b) return;
    int ax = (a % cols) * p->cellW, ay = (a / cols) * p->cellH;
    int bx = (b % cols) * p->cellW, by = (b / cols) * p->cellH;
    for (int y = 0; y < p->cellH; y++)
        for (int x = 0; x < p->cellW; x++) {
            int ia = (ay + y) * p->cv.w + (ax + x);
            int ib = (by + y) * p->cv.w + (bx + x);
            unsigned char t = p->cv.px[ia];
            p->cv.px[ia] = p->cv.px[ib];
            p->cv.px[ib] = t;
        }
}

// imagetable frame clipboard (one cell's pixels), shared across paint docs
static unsigned char *g_frameClip = NULL;
static int g_fcW, g_fcH;

static void frame_copy(CcPaint *p)
{
    if (p->cellW <= 0) return;
    int cols = p->cv.w / p->cellW, f = p->animFrame;
    int x0 = (f % cols) * p->cellW, y0 = (f / cols) * p->cellH;
    free(g_frameClip);
    g_frameClip = malloc((size_t)p->cellW * p->cellH);
    for (int y = 0; y < p->cellH; y++)
        memcpy(g_frameClip + y * p->cellW, p->cv.px + (y0 + y) * p->cv.w + x0, (size_t)p->cellW);
    g_fcW = p->cellW; g_fcH = p->cellH;
    cc_console_log("copied frame %d", f + 1);
}

static void frame_paste(CcPaint *p)
{
    if (p->cellW <= 0 || !g_frameClip || g_fcW != p->cellW || g_fcH != p->cellH) return;
    int cols = p->cv.w / p->cellW, f = p->animFrame;
    int x0 = (f % cols) * p->cellW, y0 = (f / cols) * p->cellH;
    undo_push(p);
    for (int y = 0; y < p->cellH; y++)
        memcpy(p->cv.px + (y0 + y) * p->cv.w + x0, g_frameClip + y * p->cellW, (size_t)p->cellW);
    p->version++;
    p->dirty = true;
    cc_console_log("pasted into frame %d", f + 1);
}

// --- UI helpers ------------------------------------------------------------------

static bool tool_button(Rectangle r, int icon, bool active, const char *fallback)
{
    Vector2 m = GetMousePosition();
    bool hot = CheckCollisionPointRec(m, r);
    DrawRectangleRec(r, active ? CC_YELLOW : (hot ? CC_PAPER_HI : CC_PAPER));
    DrawRectangleLinesEx(r, 2, CC_INK);
    if (icon >= 0)
        GuiDrawIcon(icon, (int)(r.x + r.width/2 - 8), (int)(r.y + r.height/2 - 8), 1, CC_INK);
    else
        DrawTextEx(app.font, fallback,
                   (Vector2){ r.x + 8, r.y + r.height/2 - 8 }, 16, 0, CC_INK);
    return hot && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
}

static void draw_pattern_swatch(Rectangle r, int patIdx)
{
    for (int y = 0; y < 8; y++)
        for (int x = 0; x < 8; x++) {
            bool on = patIdx == 0 ||
                      ((patterns[patIdx-1][y & 7] >> (7 - (x & 7))) & 1);
            DrawRectangle((int)(r.x + x * r.width / 8), (int)(r.y + y * r.height / 8),
                          (int)(r.width / 8 + 1), (int)(r.height / 8 + 1),
                          on ? PX_BLACK : PX_WHITE);
        }
}

// --- main draw + input ---------------------------------------------------------------

void cc_paint_draw(CcPaint *p, Rectangle r)
{
    if (cc_newdoc_active() || cc_search_active()) return;   // a modal owns input
    Rectangle tools = { r.x, r.y, TOOLBAR_W, r.height - PATBAR_H };
    Rectangle pats  = { r.x, r.y + r.height - PATBAR_H, r.width, PATBAR_H };
    Rectangle side  = { r.x + r.width - SIDE_W, r.y, SIDE_W, r.height - PATBAR_H };
    Rectangle area  = { r.x + TOOLBAR_W, r.y,
                        r.width - TOOLBAR_W - SIDE_W, r.height - PATBAR_H };

    // fit zoom on first draw
    if (p->zoom <= 0) {
        float z = fminf((area.width - 40) / p->cv.w, (area.height - 40) / p->cv.h);
        p->zoom = fmaxf(1, floorf(z));
        p->panX = (area.width - p->cv.w * p->zoom) / 2;
        p->panY = (area.height - p->cv.h * p->zoom) / 2;
    }

    bool super = IsKeyDown(KEY_LEFT_SUPER) || IsKeyDown(KEY_RIGHT_SUPER);
    bool shift = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
    if (super && IsKeyPressed(KEY_Z)) { if (shift) paint_redo(p); else paint_undo(p); }
    if (super && IsKeyPressed(KEY_S)) {
        if (cc_paint_save(p)) cc_console_log("saved %s", p->path);
        else cc_console_log("save FAILED: %s", p->path);
    }
    if (super && IsKeyPressed(KEY_C) && p->cellW > 0) frame_copy(p);
    if (super && IsKeyPressed(KEY_V) && p->cellW > 0) frame_paste(p);

    Vector2 m = GetMousePosition();
    float z = p->zoom;
    Vector2 origin = { area.x + p->panX, area.y + p->panY };
    int mcx = (int)floorf((m.x - origin.x) / z);
    int mcy = (int)floorf((m.y - origin.y) / z);
    bool inArea = CheckCollisionPointRec(m, area);

    // zoom (wheel) around the mouse position
    if (inArea) {
        float wheel = GetMouseWheelMove();
        if (wheel != 0) {
            float nz = z * (wheel > 0 ? 1.25f : 0.8f);
            nz = fmaxf(0.5f, fminf(32, nz));
            if (nz >= 1) nz = roundf(nz);
            p->panX += (m.x - origin.x) * (1 - nz / z);
            p->panY += (m.y - origin.y) * (1 - nz / z);
            p->zoom = nz;
            z = nz;
            origin = (Vector2){ area.x + p->panX, area.y + p->panY };
        }
    }

    // pan: right-drag
    if (inArea && IsMouseButtonDown(MOUSE_BUTTON_RIGHT)) {
        Vector2 d = GetMouseDelta();
        p->panX += d.x;
        p->panY += d.y;
    }

    // tools
    const unsigned char *pat = cur_pat(p);
    if (inArea && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        if (p->tool == 0) {                     // pencil
            undo_push(p);
            cc_canvas_stamp(&p->cv, mcx, mcy, p->color, pat, p->brush);
            p->lx = mcx; p->ly = mcy;
            p->stroking = true;
            p->version++; p->dirty = true;
        } else if (p->tool == 5) {              // fill
            undo_push(p);
            cc_canvas_flood(&p->cv, mcx, mcy, p->color, pat);
            p->version++; p->dirty = true;
        } else {                                // shapes: start
            p->sx = mcx; p->sy = mcy;
            p->stroking = true;
        }
    }
    if (p->stroking && p->tool == 0 && IsMouseButtonDown(MOUSE_BUTTON_LEFT)) {
        if (mcx != p->lx || mcy != p->ly) {
            cc_canvas_line(&p->cv, p->lx, p->ly, mcx, mcy, p->color, pat, p->brush);
            p->lx = mcx; p->ly = mcy;
            p->version++; p->dirty = true;
        }
    }
    if (p->stroking && IsMouseButtonReleased(MOUSE_BUTTON_LEFT)) {
        if (p->tool >= 1 && p->tool <= 4) {
            undo_push(p);
            switch (p->tool) {
                case 1: cc_canvas_line(&p->cv, p->sx, p->sy, mcx, mcy, p->color, pat, p->brush); break;
                case 2: cc_canvas_rect(&p->cv, p->sx, p->sy, mcx, mcy, p->color, pat, false); break;
                case 3: cc_canvas_rect(&p->cv, p->sx, p->sy, mcx, mcy, p->color, pat, true); break;
                case 4: cc_canvas_ellipse(&p->cv, p->sx, p->sy, mcx, mcy, p->color, pat, false); break;
            }
            p->version++; p->dirty = true;
        }
        p->stroking = false;
    }

    // --- render canvas area ---
    DrawRectangleRec(area, CC_PAPER_LO);
    BeginScissorMode((int)area.x, (int)area.y, (int)area.width, (int)area.height);

    // transparency checkerboard behind the image
    float ix0 = fmaxf(origin.x, area.x), iy0 = fmaxf(origin.y, area.y);
    float ix1 = fminf(origin.x + p->cv.w * z, area.x + area.width);
    float iy1 = fminf(origin.y + p->cv.h * z, area.y + area.height);
    for (float cy = iy0; cy < iy1; cy += 8)
        for (float cx = ix0; cx < ix1; cx += 8) {
            bool alt = ((int)((cx - origin.x) / 8) + (int)((cy - origin.y) / 8)) & 1;
            DrawRectangle((int)cx, (int)cy,
                          (int)fminf(8, ix1 - cx), (int)fminf(8, iy1 - cy),
                          alt ? CHK_A : CHK_B);
        }

    refresh_tex(p);
    DrawTextureEx(p->tex, origin, 0, z, WHITE);
    DrawRectangleLines((int)origin.x - 1, (int)origin.y - 1,
                       (int)(p->cv.w * z) + 2, (int)(p->cv.h * z) + 2, CC_INK);

    // pixel grid
    if (z >= 8) {
        int gx0 = (int)fmaxf(0, floorf((area.x - origin.x) / z));
        int gx1 = (int)fminf(p->cv.w, ceilf((area.x + area.width - origin.x) / z));
        int gy0 = (int)fmaxf(0, floorf((area.y - origin.y) / z));
        int gy1 = (int)fminf(p->cv.h, ceilf((area.y + area.height - origin.y) / z));
        Color grid = { 0x32, 0x2F, 0x28, 40 };
        for (int x = gx0; x <= gx1; x++)
            DrawLine((int)(origin.x + x * z), (int)iy0, (int)(origin.x + x * z), (int)iy1, grid);
        for (int y = gy0; y <= gy1; y++)
            DrawLine((int)ix0, (int)(origin.y + y * z), (int)ix1, (int)(origin.y + y * z), grid);
    }

    // imagetable cell grid
    if (p->cellW > 0) {
        Color cellCol = { 0xFF, 0xC5, 0x00, 170 };
        for (int x = 0; x <= p->cv.w; x += p->cellW)
            DrawLine((int)(origin.x + x * z), (int)iy0, (int)(origin.x + x * z), (int)iy1, cellCol);
        for (int y = 0; y <= p->cv.h; y += p->cellH)
            DrawLine((int)ix0, (int)(origin.y + y * z), (int)ix1, (int)(origin.y + y * z), cellCol);
    }

    // shape preview while dragging
    if (p->stroking && p->tool >= 1 && p->tool <= 4) {
        Color pv = { 0xFF, 0xC5, 0x00, 200 };
        Vector2 a = { origin.x + (p->sx + 0.5f) * z, origin.y + (p->sy + 0.5f) * z };
        Vector2 b = { origin.x + (mcx + 0.5f) * z, origin.y + (mcy + 0.5f) * z };
        float rx0 = origin.x + fminf(p->sx, mcx) * z;
        float ry0 = origin.y + fminf(p->sy, mcy) * z;
        float rw = (fabsf((float)(mcx - p->sx)) + 1) * z;
        float rh = (fabsf((float)(mcy - p->sy)) + 1) * z;
        if (p->tool == 1) DrawLineEx(a, b, 2, pv);
        else if (p->tool == 4) DrawEllipseLines((int)(rx0 + rw/2), (int)(ry0 + rh/2),
                                                rw/2, rh/2, pv);
        else DrawRectangleLinesEx((Rectangle){ rx0, ry0, rw, rh }, 2, pv);
    }

    // hover pixel outline
    if (inArea && mcx >= 0 && mcy >= 0 && mcx < p->cv.w && mcy < p->cv.h && z >= 4)
        DrawRectangleLinesEx((Rectangle){ origin.x + mcx * z, origin.y + mcy * z, z, z },
                             1, CC_YELLOW);
    EndScissorMode();

    // --- left tool strip ---
    DrawRectangleRec(tools, CC_PAPER_HI);
    DrawRectangle((int)(tools.x + tools.width - 2), (int)tools.y, 2, (int)tools.height, CC_INK);
    float ty = tools.y + 6;
    static const int toolIcons[6] = {
        ICON_PENCIL, ICON_CROSSLINE, ICON_BOX, ICON_BOX_GRID, ICON_PLAYER_RECORD, ICON_COLOR_BUCKET
    };
    for (int i = 0; i < 6; i++) {
        if (tool_button((Rectangle){ tools.x + 8, ty, 40, 34 }, toolIcons[i], p->tool == i, NULL))
            p->tool = i;
        ty += 38;
    }
    ty += 6;
    // colors: black, white, transparent
    for (int i = 0; i < 3; i++) {
        Rectangle cr = { tools.x + 8, ty, 40, 26 };
        unsigned char cval = (i == 0) ? CV_BLACK : (i == 1) ? CV_WHITE : CV_CLEAR;
        if (cval == CV_CLEAR) {
            DrawRectangleRec(cr, CHK_A);
            for (int k = 0; k < 5; k++)
                DrawRectangle((int)cr.x + k * 16, (int)cr.y + (k & 1) * 13,
                              (int)fminf(8, cr.x + 40 - (cr.x + k * 16)), 13, CHK_B);
        } else {
            DrawRectangleRec(cr, cval == CV_BLACK ? PX_BLACK : PX_WHITE);
        }
        DrawRectangleLinesEx(cr, p->color == cval ? 3 : 1,
                             p->color == cval ? CC_YELLOW : CC_INK);
        if (CheckCollisionPointRec(m, cr) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
            p->color = cval;
        ty += 30;
    }
    ty += 6;
    // brush sizes
    static const int sizes[4] = { 1, 2, 4, 8 };
    for (int i = 0; i < 4; i++) {
        Rectangle br = { tools.x + 8 + (i % 2) * 21, ty + (i / 2) * 21, 19, 19 };
        bool active = p->brush == sizes[i];
        DrawRectangleRec(br, active ? CC_YELLOW : CC_PAPER);
        DrawRectangleLinesEx(br, 1, CC_INK);
        int d = sizes[i] + 2;
        DrawRectangle((int)(br.x + (br.width - d) / 2), (int)(br.y + (br.height - d) / 2),
                      d, d, CC_INK);
        if (CheckCollisionPointRec(m, br) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
            p->brush = sizes[i];
    }

    // --- pattern strip ---
    DrawRectangleRec(pats, CC_PAPER_HI);
    DrawRectangle((int)pats.x, (int)pats.y, (int)pats.width, 2, CC_INK);
    float px = pats.x + 8;
    for (int i = 0; i <= PATTERN_COUNT; i++) {
        Rectangle sr = { px, pats.y + 7, 32, 32 };
        draw_pattern_swatch(sr, i);
        DrawRectangleLinesEx(sr, p->pattern == i ? 3 : 1,
                             p->pattern == i ? CC_YELLOW : CC_INK);
        if (CheckCollisionPointRec(m, sr) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
            p->pattern = i;
        px += 38;
    }
    DrawTextEx(app.font, TextFormat("%dx%d  %.0f%%", p->cv.w, p->cv.h, p->zoom * 100),
               (Vector2){ px + 12, pats.y + 14 }, 16, 0, CC_INK_SOFT);

    // --- side panel: preview / imagetable animation ---
    DrawRectangleRec(side, CC_PAPER_HI);
    DrawRectangle((int)side.x, (int)side.y, 2, (int)side.height, CC_INK);
    float sy = side.y + 10;

    if (p->cellW > 0) {
        int cols = p->cv.w / p->cellW;
        int rows = p->cv.h / p->cellH;
        int frames = cols * rows;
        DrawTextEx(app.font, TextFormat("table %dx%d", p->cellW, p->cellH),
                   (Vector2){ side.x + 12, sy }, 16, 0, CC_INK);
        sy += 22;
        DrawTextEx(app.font, TextFormat("%d frames", frames),
                   (Vector2){ side.x + 12, sy }, 16, 0, CC_INK_SOFT);
        sy += 28;

        if (p->animPlay && GetTime() - p->animLast > 1.0 / p->animFps) {
            p->animFrame = (p->animFrame + 1) % frames;
            p->animLast = GetTime();
        }
        if (p->animFrame >= frames) p->animFrame = 0;

        int fs = 1;
        while (p->cellW * (fs + 1) <= SIDE_W - 30 && p->cellH * (fs + 1) <= 140) fs++;
        Rectangle fr = { side.x + (SIDE_W - p->cellW * fs) / 2, sy,
                         (float)p->cellW * fs, (float)p->cellH * fs };
        DrawRectangleRec(fr, PX_WHITE);
        // onion skin: ghost the previous + next frame behind the current one
        if (p->onion && frames > 1) {
            int nb[2] = { (p->animFrame + frames - 1) % frames, (p->animFrame + 1) % frames };
            Color ghost = { 0x24, 0x21, 0x1B, 70 };
            for (int k = 0; k < 2; k++) {
                Rectangle gs = { (float)(nb[k] % cols) * p->cellW,
                                 (float)(nb[k] / cols) * p->cellH,
                                 (float)p->cellW, (float)p->cellH };
                DrawTexturePro(p->tex, gs, fr, (Vector2){ 0, 0 }, 0, ghost);
            }
        }
        Rectangle src = { (float)(p->animFrame % cols) * p->cellW,
                          (float)(p->animFrame / cols) * p->cellH,
                          (float)p->cellW, (float)p->cellH };
        DrawTexturePro(p->tex, src, fr, (Vector2){ 0, 0 }, 0, WHITE);
        DrawRectangleLinesEx((Rectangle){ fr.x - 2, fr.y - 2, fr.width + 4, fr.height + 4 },
                             2, CC_INK);
        sy += fr.height + 14;

        // transport
        if (tool_button((Rectangle){ side.x + 12, sy, 34, 28 },
                        p->animPlay ? ICON_PLAYER_PAUSE : ICON_PLAYER_PLAY, false, NULL))
            p->animPlay = !p->animPlay;
        if (tool_button((Rectangle){ side.x + 52, sy, 28, 28 }, -1, false, "-") && p->animFps > 1)
            p->animFps--;
        if (tool_button((Rectangle){ side.x + 84, sy, 28, 28 }, -1, false, "+") && p->animFps < 50)
            p->animFps++;
        DrawTextEx(app.font, TextFormat("%dfps", p->animFps),
                   (Vector2){ side.x + 118, sy + 5 }, 16, 0, CC_INK);
        sy += 36;

        // frame select (pauses playback) + reorder (swap with neighbour)
        if (tool_button((Rectangle){ side.x + 12, sy, 28, 26 }, -1, false, "<")) {
            p->animPlay = false; p->animFrame = (p->animFrame + frames - 1) % frames;
        }
        DrawTextEx(app.font, TextFormat("frm %d/%d", p->animFrame + 1, frames),
                   (Vector2){ side.x + 46, sy + 4 }, 15, 0, CC_INK);
        if (tool_button((Rectangle){ side.x + 150, sy, 28, 26 }, -1, false, ">")) {
            p->animPlay = false; p->animFrame = (p->animFrame + 1) % frames;
        }
        sy += 34;
        DrawTextEx(app.font, "move", (Vector2){ side.x + 12, sy + 4 }, 15, 0, CC_INK_SOFT);
        if (tool_button((Rectangle){ side.x + 58, sy, 28, 26 }, -1, false, "<") && frames > 1) {
            int to = (p->animFrame + frames - 1) % frames;
            undo_push(p); swap_frames(p, p->animFrame, to);
            p->animFrame = to; p->animPlay = false; p->version++; p->dirty = true;
        }
        if (tool_button((Rectangle){ side.x + 90, sy, 28, 26 }, -1, false, ">") && frames > 1) {
            int to = (p->animFrame + 1) % frames;
            undo_push(p); swap_frames(p, p->animFrame, to);
            p->animFrame = to; p->animPlay = false; p->version++; p->dirty = true;
        }
        if (tool_button((Rectangle){ side.x + 128, sy, 50, 26 }, -1, p->onion, "onion"))
            p->onion = !p->onion;
        sy += 34;
        if (tool_button((Rectangle){ side.x + 12, sy, 60, 26 }, -1, false, "copy")) frame_copy(p);
        if (tool_button((Rectangle){ side.x + 78, sy, 66, 26 }, -1, false, "paste")) frame_paste(p);
    } else {
        DrawTextEx(app.font, "preview", (Vector2){ side.x + 12, sy }, 16, 0, CC_INK);
        sy += 24;
        float ps = fminf((SIDE_W - 24.0f) / p->cv.w, 150.0f / p->cv.h);
        if (ps > 1) ps = floorf(ps);
        Rectangle pr = { side.x + 12, sy, p->cv.w * ps, p->cv.h * ps };
        DrawRectangleRec(pr, PX_WHITE);
        DrawTexturePro(p->tex, (Rectangle){ 0, 0, (float)p->cv.w, (float)p->cv.h },
                       pr, (Vector2){ 0, 0 }, 0, WHITE);
        DrawRectangleLinesEx((Rectangle){ pr.x - 2, pr.y - 2, pr.width + 4, pr.height + 4 },
                             2, CC_INK);
    }
}

// autopilot: exercise the drawing ops so smoke screenshots show real output
void cc_paint_demo(CcPaint *p)
{
    int w = p->cv.w, h = p->cv.h;
    undo_push(p);
    cc_canvas_rect(&p->cv, 1, 1, w - 2, h - 2, CV_BLACK, NULL, false);
    cc_canvas_line(&p->cv, 2, 2, w - 3, h - 3, CV_BLACK, NULL, 1);
    cc_canvas_ellipse(&p->cv, w / 4, h / 4, 3 * w / 4, 3 * h / 4, CV_BLACK, patterns[0], false);
    cc_canvas_flood(&p->cv, w / 2, h / 2, CV_BLACK, patterns[1]);
    p->version++;
    p->dirty = true;
}
