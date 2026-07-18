// tilemap.c — grid editor view for string-grid blocks in Lua files (maps & art)
#include "crankcase.h"
#include "editor.h"
#include "raygui.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define PAL_W 56
#define BAR_H 40

static Color pat_color(const CcTmap *t, char ch, bool *solid)
{
    *solid = false;
    for (int i = 0; i < t->defN; i++) {
        if (t->defs[i].ch != ch) continue;
        *solid = t->defs[i].solid;
        const char *p = t->defs[i].pat;
        if (strcmp(p, "BLACK") == 0) return (Color){ 0x24, 0x21, 0x1B, 0xFF };
        if (strcmp(p, "DARK") == 0)  return (Color){ 0x6E, 0x6A, 0x60, 0xFF };
        if (strcmp(p, "MID") == 0)   return (Color){ 0xA0, 0x9E, 0x96, 0xFF };
        if (strcmp(p, "LIGHT") == 0) return (Color){ 0xC8, 0xC6, 0xBE, 0xFF };
        return (Color){ 0xE9, 0xE7, 0xDF, 0xFF };
    }
    return (Color){ 0xE9, 0xE7, 0xDF, 0xFF };
}

static void build_palette(CcDoc *d)
{
    CcTmap *t = &d->tm;
    t->palN = 0;
#define ADD(c) do { \
        bool seen = false; \
        for (int _i = 0; _i < t->palN; _i++) if (t->palette[_i] == (c)) seen = true; \
        if (!seen && t->palN < 79) t->palette[t->palN++] = (c); \
    } while (0)
    ADD('.');
    for (int i = 0; i < t->defN; i++) ADD(t->defs[i].ch);
    if (t->scan.count > 0) {
        const CcGridBlock *blk = &t->scan.blocks[t->block];
        char row[CC_GRID_MAXW + 1];
        for (int y = 0; y < blk->nrows; y++) {
            if (!cc_grid_row(&d->ed.buf, &t->scan, blk, y, row, sizeof row)) continue;
            for (int x = 0; x < blk->width; x++)
                if (row[x] >= 33 && row[x] < 127) ADD(row[x]);
        }
    }
#undef ADD
    if (t->sel >= t->palN) t->sel = 0;
}

void cc_tmap_refresh(CcDoc *d)
{
    CcTmap *t = &d->tm;
    if (!t->defsLoaded) {
        t->defN = cc_defs_scan(d->path, t->defs, CC_MAX_DEFS);
        t->defsLoaded = true;
    }
    if (t->scanVersion != d->ed.buf.version || !t->scanned) {
        cc_grid_scan(&d->ed.buf, &t->scan);
        t->scanVersion = d->ed.buf.version;
        t->scanned = true;
        if (t->block >= t->scan.count) t->block = t->scan.count ? t->scan.count - 1 : 0;
        t->valid = t->scan.count > 0;
        build_palette(d);
    }
}

static void grid_fill(CcDoc *d, const CcGridBlock *blk, int x, int y, char ch)
{
    CcTmap *t = &d->tm;
    int w = blk->width, h = blk->nrows;
    char *cells = malloc((size_t)w * h);
    char row[CC_GRID_MAXW + 1];
    for (int r = 0; r < h; r++) {
        if (!cc_grid_row(&d->ed.buf, &t->scan, blk, r, row, sizeof row)) { free(cells); return; }
        memcpy(cells + r * w, row, w);
    }
    char target = cells[y * w + x];
    if (target == ch) { free(cells); return; }
    int cap = 256, top = 0;
    int *stack = malloc(cap * 2 * sizeof(int));
    stack[0] = x; stack[1] = y; top = 1;
    while (top > 0) {
        top--;
        int px = stack[top*2], py = stack[top*2+1];
        if (px < 0 || py < 0 || px >= w || py >= h) continue;
        if (cells[py * w + px] != target) continue;
        cells[py * w + px] = ch;
        cc_grid_set(&d->ed.buf, &t->scan, blk, py, px, ch);
        if (top + 4 >= cap) { cap *= 2; stack = realloc(stack, cap * 2 * sizeof(int)); }
        stack[top*2] = px+1; stack[top*2+1] = py; top++;
        stack[top*2] = px-1; stack[top*2+1] = py; top++;
        stack[top*2] = px; stack[top*2+1] = py+1; top++;
        stack[top*2] = px; stack[top*2+1] = py-1; top++;
    }
    free(stack);
    free(cells);
}

void cc_tmap_draw(CcDoc *d, Rectangle r)
{
    if (cc_newdoc_active() || cc_search_active()) return;   // a modal owns input
    CcTmap *t = &d->tm;
    CcBuffer *b = &d->ed.buf;
    cc_tmap_refresh(d);

    Rectangle pal  = { r.x, r.y, PAL_W, r.height - BAR_H };
    Rectangle bar  = { r.x, r.y + r.height - BAR_H, r.width, BAR_H };
    Rectangle area = { r.x + PAL_W, r.y, r.width - PAL_W, r.height - BAR_H };

    DrawRectangleRec(area, CC_PAPER_LO);
    if (!t->valid) {
        DrawTextEx(app.font, "no grid blocks found", (Vector2){ area.x + 20, area.y + 20 },
                   18, 0, CC_INK_SOFT);
        return;
    }
    const CcGridBlock *blk = &t->scan.blocks[t->block];

    bool super = IsKeyDown(KEY_LEFT_SUPER) || IsKeyDown(KEY_RIGHT_SUPER);
    bool shift = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
    if (super && IsKeyPressed(KEY_Z)) { if (shift) cc_buf_redo(b); else cc_buf_undo(b); }
    if (super && IsKeyPressed(KEY_S)) {
        if (cc_buf_save(b)) cc_console_log("saved %s", b->path);
        else cc_console_log("save FAILED: %s", b->path);
    }

    // cell size: fit by default, wheel adjusts
    if (t->zoom <= 0) {
        float z = fminf((area.width - 20) / blk->width, (area.height - 20) / blk->nrows);
        t->zoom = fmaxf(8, fminf(40, floorf(z)));
        t->panX = (area.width - blk->width * t->zoom) / 2;
        t->panY = (area.height - blk->nrows * t->zoom) / 2;
    }
    Vector2 m = GetMousePosition();
    bool inArea = CheckCollisionPointRec(m, area);
    if (inArea) {
        float wheel = GetMouseWheelMove();
        if (wheel != 0) {
            float nz = fmaxf(6, fminf(48, t->zoom + (wheel > 0 ? 2 : -2)));
            t->panX += (m.x - (area.x + t->panX)) * (1 - nz / t->zoom);
            t->panY += (m.y - (area.y + t->panY)) * (1 - nz / t->zoom);
            t->zoom = nz;
        }
        if (IsMouseButtonDown(MOUSE_BUTTON_RIGHT)) {
            Vector2 dm = GetMouseDelta();
            t->panX += dm.x;
            t->panY += dm.y;
        }
    }
    float z = t->zoom;
    Vector2 origin = { area.x + t->panX, area.y + t->panY };
    int mcx = (int)floorf((m.x - origin.x) / z);
    int mcy = (int)floorf((m.y - origin.y) / z);
    bool onGrid = inArea && mcx >= 0 && mcy >= 0 && mcx < blk->width && mcy < blk->nrows;
    char selCh = t->palette[t->sel];

    // painting
    if (onGrid && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        if (t->tool == 0) cc_grid_set(b, &t->scan, blk, mcy, mcx, selCh);
        else if (t->tool == 2) grid_fill(d, blk, mcx, mcy, selCh);
        else { t->stroking = true; t->sx = mcx; t->sy = mcy; }
    }
    if (onGrid && t->tool == 0 && IsMouseButtonDown(MOUSE_BUTTON_LEFT))
        cc_grid_set(b, &t->scan, blk, mcy, mcx, selCh);
    if (t->stroking && IsMouseButtonReleased(MOUSE_BUTTON_LEFT)) {
        int x0 = t->sx < mcx ? t->sx : mcx, x1 = t->sx < mcx ? mcx : t->sx;
        int y0 = t->sy < mcy ? t->sy : mcy, y1 = t->sy < mcy ? mcy : t->sy;
        for (int y = y0; y <= y1; y++)
            for (int x = x0; x <= x1; x++)
                if (x >= 0 && y >= 0 && x < blk->width && y < blk->nrows)
                    cc_grid_set(b, &t->scan, blk, y, x, selCh);
        t->stroking = false;
    }
    // eyedropper: middle click
    if (onGrid && IsMouseButtonPressed(MOUSE_BUTTON_MIDDLE)) {
        char row[CC_GRID_MAXW + 1];
        if (cc_grid_row(b, &t->scan, blk, mcy, row, sizeof row)) {
            for (int i = 0; i < t->palN; i++)
                if (t->palette[i] == row[mcx]) t->sel = i;
        }
    }
    cc_tmap_refresh(d);    // painting bumped the buffer version: rescan before drawing

    // --- grid ---
    blk = &t->scan.blocks[t->block];
    BeginScissorMode((int)area.x, (int)area.y, (int)area.width, (int)area.height);
    char row[CC_GRID_MAXW + 1];
    float glyph = fmaxf(10, z * 0.55f);
    for (int y = 0; y < blk->nrows; y++) {
        if (!cc_grid_row(b, &t->scan, blk, y, row, sizeof row)) continue;
        float py = origin.y + y * z;
        if (py + z < area.y || py > area.y + area.height) continue;
        for (int x = 0; x < blk->width; x++) {
            float px = origin.x + x * z;
            if (px + z < area.x || px > area.x + area.width) continue;
            bool solid;
            Color bg = pat_color(t, row[x], &solid);
            DrawRectangle((int)px, (int)py, (int)ceilf(z), (int)ceilf(z), bg);
            if (solid)
                DrawRectangleLinesEx((Rectangle){ px + 1, py + 1, z - 2, z - 2 }, 2, CC_INK);
            if (row[x] != '.' && row[x] != ' ') {
                bool dark = (bg.r + bg.g + bg.b) < 360;
                char gl[2] = { row[x], 0 };
                Vector2 gs = MeasureTextEx(app.font, gl, glyph, 0);
                DrawTextEx(app.font, gl,
                           (Vector2){ px + (z - gs.x) / 2, py + (z - gs.y) / 2 },
                           glyph, 0, dark ? CC_PAPER : CC_INK);
            }
        }
    }
    // grid lines
    Color grid = { 0x32, 0x2F, 0x28, 50 };
    for (int x = 0; x <= blk->width; x++)
        DrawLine((int)(origin.x + x * z), (int)origin.y,
                 (int)(origin.x + x * z), (int)(origin.y + blk->nrows * z), grid);
    for (int y = 0; y <= blk->nrows; y++)
        DrawLine((int)origin.x, (int)(origin.y + y * z),
                 (int)(origin.x + blk->width * z), (int)(origin.y + y * z), grid);
    DrawRectangleLines((int)origin.x - 1, (int)origin.y - 1,
                       (int)(blk->width * z) + 2, (int)(blk->nrows * z) + 2, CC_INK);

    // rect preview / hover
    if (t->stroking && t->tool == 1) {
        float rx = origin.x + fminf(t->sx, mcx) * z;
        float ry = origin.y + fminf(t->sy, mcy) * z;
        DrawRectangleLinesEx((Rectangle){ rx, ry,
                             (fabsf((float)(mcx - t->sx)) + 1) * z,
                             (fabsf((float)(mcy - t->sy)) + 1) * z }, 2, CC_YELLOW);
    } else if (onGrid) {
        DrawRectangleLinesEx((Rectangle){ origin.x + mcx * z, origin.y + mcy * z, z, z },
                             2, CC_YELLOW);
    }
    EndScissorMode();

    // --- palette ---
    DrawRectangleRec(pal, CC_PAPER_HI);
    DrawRectangle((int)(pal.x + pal.width - 2), (int)pal.y, 2, (int)pal.height, CC_INK);
    float py = pal.y + 6;
    for (int i = 0; i < t->palN && py + 30 < pal.y + pal.height; i++) {
        Rectangle sw = { pal.x + 8, py, 40, 28 };
        bool solid;
        Color bg = pat_color(t, t->palette[i], &solid);
        DrawRectangleRec(sw, bg);
        DrawRectangleLinesEx(sw, i == t->sel ? 3 : 1, i == t->sel ? CC_YELLOW : CC_INK);
        if (t->palette[i] != '.') {
            bool dark = (bg.r + bg.g + bg.b) < 360;
            char gl[2] = { t->palette[i], 0 };
            DrawTextEx(app.font, gl, (Vector2){ sw.x + 15, sw.y + 5 }, 18, 0,
                       dark ? CC_PAPER : CC_INK);
        }
        if (CheckCollisionPointRec(m, sw) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
            t->sel = i;
        py += 32;
    }

    // --- bottom bar: tools + block nav ---
    DrawRectangleRec(bar, CC_PAPER_HI);
    DrawRectangle((int)bar.x, (int)bar.y, (int)bar.width, 2, CC_INK);
    const char *toolNames[3] = { "stamp", "rect", "fill" };
    float bx = bar.x + 8;
    for (int i = 0; i < 3; i++) {
        Rectangle tb = { bx, bar.y + 6, 74, 28 };
        bool hot = CheckCollisionPointRec(m, tb);
        DrawRectangleRec(tb, t->tool == i ? CC_YELLOW : (hot ? CC_PAPER : CC_PAPER_HI));
        DrawRectangleLinesEx(tb, 2, CC_INK);
        DrawTextEx(app.font, toolNames[i], (Vector2){ tb.x + 12, tb.y + 5 }, 16, 0, CC_INK);
        if (hot && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) t->tool = i;
        bx += 80;
    }
    bx += 12;
    Rectangle prev = { bx, bar.y + 6, 32, 28 };
    Rectangle next = { bx + 36, bar.y + 6, 32, 28 };
    for (int i = 0; i < 2; i++) {
        Rectangle nb = i ? next : prev;
        bool hot = CheckCollisionPointRec(m, nb);
        DrawRectangleRec(nb, hot ? CC_PAPER : CC_PAPER_HI);
        DrawRectangleLinesEx(nb, 2, CC_INK);
        DrawTextEx(app.font, i ? ">" : "<", (Vector2){ nb.x + 11, nb.y + 5 }, 16, 0, CC_INK);
        if (hot && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            t->block = (t->block + (i ? 1 : t->scan.count - 1)) % t->scan.count;
            t->zoom = 0;            // refit
            build_palette(d);
        }
    }
    DrawTextEx(app.font,
               TextFormat("block %d/%d   %dx%d   line %d", t->block + 1, t->scan.count,
                          blk->width, blk->nrows, blk->line0 + 1),
               (Vector2){ bx + 80, bar.y + 12 }, 16, 0, CC_INK_SOFT);
}
