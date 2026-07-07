// fnt.c — Playdate .fnt metrics editor: widths, tracking, kerning view, preview.
// Glyph pixels live in the companion -table-w-h.png; the Edit-PNG button opens
// it in the paint editor.
#include "crankcase.h"
#include "editor.h"
#include "raygui.h"
#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define SIDE_W 230

static bool find_companion_png(CcFont *f)
{
    char dir[1024], base[256];
    strncpy(dir, f->path, sizeof dir - 1);
    dir[sizeof dir - 1] = '\0';
    char *slash = strrchr(dir, '/');
    const char *fname = slash ? slash + 1 : dir;
    strncpy(base, fname, sizeof base - 1);
    base[sizeof base - 1] = '\0';
    char *dot = strrchr(base, '.');
    if (dot) *dot = '\0';
    if (slash) *slash = '\0';
    else strcpy(dir, ".");

    DIR *d = opendir(dir);
    if (!d) return false;
    struct dirent *de;
    size_t blen = strlen(base);
    while ((de = readdir(d))) {
        if (strncmp(de->d_name, base, blen) != 0) continue;
        int cw, ch;
        if (sscanf(de->d_name + blen, "-table-%d-%d.png", &cw, &ch) == 2) {
            snprintf(f->pngPath, sizeof f->pngPath, "%s/%s", dir, de->d_name);
            f->cellW = cw;
            f->cellH = ch;
            closedir(d);
            return true;
        }
    }
    closedir(d);
    return false;
}

bool cc_fnt_open(CcFont *f, const char *path)
{
    memset(f, 0, sizeof *f);
    strncpy(f->path, path, sizeof f->path - 1);
    f->tracking = 0;

    FILE *fp = fopen(path, "r");
    if (!fp) return false;
    char line[256];
    while (fgets(line, sizeof line, fp)) {
        char *nl = strpbrk(line, "\r\n");
        if (nl) *nl = '\0';
        if (!line[0]) continue;
        // comment lines are "--..." with no tab ("-\t7" is the hyphen glyph!)
        if (line[0] == '-' && line[1] == '-' && !strchr(line, '\t')) continue;
        char *eq = strchr(line, '=');
        if (eq && strncmp(line, "tracking", 8) == 0) {
            f->tracking = atoi(eq + 1);
            continue;
        }
        // name<TAB...>value
        char *tab = strchr(line, '\t');
        if (!tab) continue;
        *tab = '\0';
        char *val = tab + 1;
        while (*val == '\t' || *val == ' ') val++;
        int num = atoi(val);
        size_t nameLen = strlen(line);
        if (nameLen == 0 || nameLen >= 8) continue;
        bool isSpace = strcmp(line, "space") == 0;
        // kerning pair: exactly two ASCII glyph chars (and not "space")
        if (!isSpace && nameLen == 2 && f->kernCount < CC_FNT_MAX_KERNS &&
            (unsigned char)line[0] < 0x80 && (unsigned char)line[1] < 0x80) {
            strncpy(f->kerns[f->kernCount].pair, line, 7);
            f->kerns[f->kernCount].adj = num;
            f->kernCount++;
        } else if (f->glyphCount < CC_FNT_MAX_GLYPHS) {
            strncpy(f->glyphs[f->glyphCount].name, line, 7);
            f->glyphs[f->glyphCount].width = num;
            f->glyphCount++;
        }
    }
    fclose(fp);
    if (f->glyphCount == 0) return false;

    if (find_companion_png(f)) {
        f->tex = LoadTexture(f->pngPath);
        if (f->tex.id) f->cols = f->tex.width / (f->cellW > 0 ? f->cellW : 1);
    }
    if (f->cols <= 0) f->cols = 16;
    return true;
}

void cc_fnt_free(CcFont *f)
{
    if (f->tex.id) UnloadTexture(f->tex);
    memset(f, 0, sizeof *f);
}

bool cc_fnt_save(CcFont *f)
{
    FILE *fp = fopen(f->path, "w");
    if (!fp) return false;
    fprintf(fp, "tracking=%d\n", f->tracking);
    for (int i = 0; i < f->glyphCount; i++)
        fprintf(fp, "%s\t%d\n", f->glyphs[i].name, f->glyphs[i].width);
    for (int i = 0; i < f->kernCount; i++)
        fprintf(fp, "%s\t%d\n", f->kerns[i].pair, f->kerns[i].adj);
    fclose(fp);
    f->dirty = false;
    return true;
}

static int glyph_index(const CcFont *f, char c)
{
    if (c == ' ') {
        for (int i = 0; i < f->glyphCount; i++)
            if (strcmp(f->glyphs[i].name, "space") == 0) return i;
        return -1;
    }
    for (int i = 0; i < f->glyphCount; i++)
        if (f->glyphs[i].name[0] == c && f->glyphs[i].name[1] == '\0') return i;
    return -1;
}

static bool ui_btn(Rectangle r, const char *label)
{
    Vector2 m = GetMousePosition();
    bool hot = CheckCollisionPointRec(m, r);
    DrawRectangleRec(r, hot ? CC_PAPER : CC_PAPER_HI);
    DrawRectangleLinesEx(r, 2, CC_INK);
    Vector2 sz = MeasureTextEx(app.font, label, 16, 0);
    DrawTextEx(app.font, label,
               (Vector2){ r.x + (r.width - sz.x) / 2, r.y + (r.height - sz.y) / 2 },
               16, 0, CC_INK);
    return hot && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
}

void cc_fnt_draw(CcFont *f, Rectangle r)
{
    bool super = IsKeyDown(KEY_LEFT_SUPER) || IsKeyDown(KEY_RIGHT_SUPER);
    if (super && IsKeyPressed(KEY_S)) {
        if (cc_fnt_save(f)) cc_console_log("saved %s", f->path);
        else cc_console_log("save FAILED: %s", f->path);
    }

    const float prevH = 90;
    Rectangle side = { r.x + r.width - SIDE_W, r.y, SIDE_W, r.height - prevH };
    Rectangle grid = { r.x, r.y, r.width - SIDE_W, r.height - prevH };
    Rectangle prev = { r.x, r.y + r.height - prevH, r.width, prevH };
    Vector2 m = GetMousePosition();

    // --- glyph grid ---
    DrawRectangleRec(grid, CC_PAPER);
    int scale = 2;
    while ((f->cellW * (scale + 1) + 8) * 8 < grid.width && scale < 6) scale++;
    float cw = (float)f->cellW * scale + 8, chh = (float)f->cellH * scale + 22;
    int perRow = (int)((grid.width - 12) / cw);
    if (perRow < 1) perRow = 1;
    int rows = (f->glyphCount + perRow - 1) / perRow;
    float maxScroll = rows * chh - grid.height + 10;
    if (maxScroll < 0) maxScroll = 0;
    if (CheckCollisionPointRec(m, grid)) f->scroll -= GetMouseWheelMove() * chh;
    if (f->scroll < 0) f->scroll = 0;
    if (f->scroll > maxScroll) f->scroll = maxScroll;

    BeginScissorMode((int)grid.x, (int)grid.y, (int)grid.width, (int)grid.height);
    for (int i = 0; i < f->glyphCount; i++) {
        float gx = grid.x + 8 + (i % perRow) * cw;
        float gy = grid.y + 8 + (i / perRow) * chh - f->scroll;
        if (gy + chh < grid.y || gy > grid.y + grid.height) continue;
        Rectangle cell = { gx, gy, cw - 6, chh - 4 };
        if (i == f->sel) {
            DrawRectangleRec(cell, CC_YELLOW);
        } else if (CheckCollisionPointRec(m, cell)) {
            DrawRectangleRec(cell, CC_PAPER_HI);
        }
        if (f->tex.id) {
            Rectangle src = { (float)(i % f->cols) * f->cellW,
                              (float)(i / f->cols) * f->cellH,
                              (float)f->cellW, (float)f->cellH };
            DrawTexturePro(f->tex, src,
                           (Rectangle){ gx + 3, gy + 3, (float)f->cellW * scale,
                                        (float)f->cellH * scale },
                           (Vector2){ 0, 0 }, 0, CC_INK);
        }
        const char *nm = f->glyphs[i].name;
        DrawTextEx(app.font, TextFormat("%s %d", strcmp(nm, "space") ? nm : "sp",
                   f->glyphs[i].width),
                   (Vector2){ gx + 3, gy + f->cellH * scale + 5 }, 13, 0, CC_INK_SOFT);
        if (CheckCollisionPointRec(m, cell) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
            f->sel = i;
    }
    EndScissorMode();

    // --- side panel ---
    DrawRectangleRec(side, CC_PAPER_HI);
    DrawRectangle((int)side.x, (int)side.y, 2, (int)side.height, CC_INK);
    float sy = side.y + 12;
    CcGlyph *g = &f->glyphs[f->sel];
    DrawTextEx(app.font, TextFormat("glyph: %s", g->name),
               (Vector2){ side.x + 14, sy }, 17, 0, CC_INK);
    sy += 30;
    DrawTextEx(app.font, "width", (Vector2){ side.x + 14, sy + 5 }, 15, 0, CC_INK_SOFT);
    if (ui_btn((Rectangle){ side.x + 76, sy, 26, 26 }, "-") && g->width > 1) {
        g->width--;
        f->dirty = true;
    }
    DrawTextEx(app.font, TextFormat("%d", g->width), (Vector2){ side.x + 112, sy + 5 },
               16, 0, CC_INK);
    if (ui_btn((Rectangle){ side.x + 148, sy, 26, 26 }, "+") && g->width < f->cellW * 2) {
        g->width++;
        f->dirty = true;
    }
    sy += 36;
    DrawTextEx(app.font, "tracking", (Vector2){ side.x + 14, sy + 5 }, 15, 0, CC_INK_SOFT);
    if (ui_btn((Rectangle){ side.x + 96, sy, 26, 26 }, "-")) { f->tracking--; f->dirty = true; }
    DrawTextEx(app.font, TextFormat("%d", f->tracking), (Vector2){ side.x + 130, sy + 5 },
               16, 0, CC_INK);
    if (ui_btn((Rectangle){ side.x + 160, sy, 26, 26 }, "+")) { f->tracking++; f->dirty = true; }
    sy += 40;
    DrawTextEx(app.font, TextFormat("%d glyphs  cell %dx%d", f->glyphCount,
               f->cellW, f->cellH),
               (Vector2){ side.x + 14, sy }, 14, 0, CC_INK_SOFT);
    sy += 22;
    DrawTextEx(app.font, TextFormat("%d kerning pairs", f->kernCount),
               (Vector2){ side.x + 14, sy }, 14, 0, CC_INK_SOFT);
    sy += 30;
    if (f->pngPath[0] && ui_btn((Rectangle){ side.x + 14, sy, 150, 28 }, "edit glyph PNG"))
        cc_tabs_open(f->pngPath);

    // --- preview line ---
    DrawRectangleRec(prev, CC_PAPER_HI);
    DrawRectangle((int)prev.x, (int)prev.y, (int)prev.width, 2, CC_INK);
    const char *sample = "The quick brown fox 0123";
    float px = prev.x + 14;
    float py = prev.y + (prevH - f->cellH * 2) / 2;
    for (const char *c = sample; *c && f->tex.id; c++) {
        int gi = glyph_index(f, *c);
        if (gi < 0) { px += f->cellW; continue; }
        Rectangle src = { (float)(gi % f->cols) * f->cellW,
                          (float)(gi / f->cols) * f->cellH,
                          (float)f->cellW, (float)f->cellH };
        DrawTexturePro(f->tex, src,
                       (Rectangle){ px, py, (float)f->cellW * 2, (float)f->cellH * 2 },
                       (Vector2){ 0, 0 }, 0, CC_INK);
        px += (f->glyphs[gi].width + f->tracking) * 2;
    }
    if (!f->tex.id)
        DrawTextEx(app.font, "companion -table-w-h.png not found",
                   (Vector2){ prev.x + 14, prev.y + 30 }, 16, 0, CC_INK_SOFT);
}
