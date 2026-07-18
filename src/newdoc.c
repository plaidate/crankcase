// newdoc.c — "New document" modal: create a source file, a 1-bit image
// (plain or imagetable), or a MIDI song, then open it in a tab.
//
// Creation reuses existing primitives: a code file is just an empty buffer that
// cc_editor_open tolerates (saved on cmd+S / build); an image is a blank
// transparent PNG written with GenImageColor+ExportImage (pdc reads alpha 0 as
// transparent); a song is a fresh cc_song_init written through cc_smf_write.
#include "crankcase.h"
#include "editor.h"       // cc_tabs_open, and (transitively) smf.h
#include "raygui.h"
#include <stdio.h>
#include <string.h>
#include <strings.h>

enum { ND_FILE, ND_IMAGE, ND_SONG };

// field ids for single-focus editing
enum { F_NONE = -1, F_NAME, F_W, F_H, F_CW, F_CH, F_COLS, F_ROWS };

static bool open_;
static int  kind = ND_FILE;
static char name[128] = "";
static int  imgW = 32, imgH = 32;
static bool table_;
static int  cellW = 16, cellH = 16, cols = 8, rows = 1;
static int  focus = F_NONE;

bool cc_newdoc_active(void) { return open_; }

void cc_newdoc_open(void)
{
    open_ = true;
    focus = F_NAME;
}

void cc_newdoc_demo(void)   // autopilot: land on the richest form for a screenshot
{
    open_ = true;
    kind = ND_IMAGE;
    table_ = true;
    focus = F_NONE;
    strncpy(name, "sprites", sizeof name - 1);
}

// where new files land: <root>/source if the project has one, else <root>, else "."
static void dest_dir(char *out, size_t cap)
{
    if (app.project.open) {
        if (app.project.hasSource) snprintf(out, cap, "%s/source", app.project.root);
        else snprintf(out, cap, "%s", app.project.root);
    } else {
        snprintf(out, cap, ".");
    }
}

static bool has_ext(const char *s, const char *ext)
{
    size_t ls = strlen(s), le = strlen(ext);
    return ls >= le && strcasecmp(s + ls - le, ext) == 0;
}

static void create(void)
{
    const char *nm = name;
    while (*nm == '/' || *nm == ' ') nm++;
    if (!nm[0]) { cc_console_log("new: name required"); return; }

    char dir[CC_PATH_MAX], path[CC_PATH_MAX];
    dest_dir(dir, sizeof dir);

    if (kind == ND_IMAGE) {
        char fname[192];
        if (table_) {
            int cw = cellW < 1 ? 1 : cellW, ch = cellH < 1 ? 1 : cellH;
            snprintf(fname, sizeof fname, "%s-table-%d-%d.png", nm, cw, ch);
        } else {
            snprintf(fname, sizeof fname, "%s%s", nm, has_ext(nm, ".png") ? "" : ".png");
        }
        snprintf(path, sizeof path, "%s/%s", dir, fname);
        int iw = table_ ? (cellW < 1 ? 1 : cellW) * (cols < 1 ? 1 : cols) : (imgW < 1 ? 1 : imgW);
        int ih = table_ ? (cellH < 1 ? 1 : cellH) * (rows < 1 ? 1 : rows) : (imgH < 1 ? 1 : imgH);
        Image img = GenImageColor(iw, ih, BLANK);   // (0,0,0,0) = fully transparent
        bool ok = ExportImage(img, path);
        UnloadImage(img);
        if (!ok) { cc_console_log("new image FAILED: %s", path); return; }
        cc_console_log("new image %s (%dx%d)", path, iw, ih);
    } else if (kind == ND_SONG) {
        snprintf(path, sizeof path, "%s/%s%s", dir, nm, has_ext(nm, ".mid") ? "" : ".mid");
        CcSong s;
        cc_song_init(&s);
        if (!cc_smf_write(&s, path)) { cc_console_log("new song FAILED: %s", path); return; }
        cc_console_log("new song %s", path);
    } else {
        snprintf(path, sizeof path, "%s/%s", dir, nm);
        FILE *f = fopen(path, "wb");            // touch it so the tree shows it
        if (!f) { cc_console_log("new file FAILED: %s", path); return; }
        fclose(f);
        cc_console_log("new file %s", path);
    }

    cc_project_rescan();
    cc_tabs_open(path);
    open_ = false;
    focus = F_NONE;
}

// confirm creation programmatically (Enter/Return handler; also drives autopilot)
void cc_newdoc_confirm(void) { if (open_) create(); }

// a text box that participates in single-field focus
static void text_field(Rectangle rc, char *buf, int cap, int id)
{
    if (GuiTextBox(rc, buf, cap, focus == id)) focus = (focus == id) ? F_NONE : id;
}
static void value_field(Rectangle rc, int *v, int lo, int hi, int id)
{
    if (GuiValueBox(rc, NULL, v, lo, hi, focus == id)) focus = (focus == id) ? F_NONE : id;
}

void cc_newdoc_draw(void)
{
    if (!open_) return;

    int W = GetScreenWidth(), H = GetScreenHeight();
    DrawRectangle(0, 0, W, H, (Color){ 0, 0, 0, 120 });   // dim behind the modal

    float bw = 460, bh = (kind == ND_IMAGE) ? 372 : 250;
    Rectangle box = { (float)W / 2 - bw / 2, (float)H / 2 - bh / 2, bw, bh };
    DrawRectangleRec(box, CC_PAPER);
    DrawRectangleLinesEx(box, 2, CC_INK);
    DrawTextEx(app.font, "New document", (Vector2){ box.x + 18, box.y + 14 }, 20, 0, CC_INK);

    float x = box.x + 18, y = box.y + 48;
    GuiToggleGroup((Rectangle){ x, y, 128, 28 }, "File;Image;Song", &kind);
    y += 44;

    DrawTextEx(app.font, "name", (Vector2){ x, y + 4 }, 16, 0, CC_INK_SOFT);
    text_field((Rectangle){ x + 60, y, bw - 96, 26 }, name, sizeof name, F_NAME);
    y += 40;

    char dir[CC_PATH_MAX];
    dest_dir(dir, sizeof dir);

    if (kind == ND_IMAGE) {
        GuiCheckBox((Rectangle){ x, y, 22, 22 }, "  imagetable (-table-w-h.png)", &table_);
        y += 34;
        if (table_) {
            DrawTextEx(app.font, "cell", (Vector2){ x, y + 4 }, 16, 0, CC_INK_SOFT);
            value_field((Rectangle){ x + 60, y, 70, 26 }, &cellW, 1, 1024, F_CW);
            DrawTextEx(app.font, "x", (Vector2){ x + 138, y + 4 }, 16, 0, CC_INK_SOFT);
            value_field((Rectangle){ x + 156, y, 70, 26 }, &cellH, 1, 1024, F_CH);
            y += 36;
            DrawTextEx(app.font, "grid", (Vector2){ x, y + 4 }, 16, 0, CC_INK_SOFT);
            value_field((Rectangle){ x + 60, y, 70, 26 }, &cols, 1, 256, F_COLS);
            DrawTextEx(app.font, "x", (Vector2){ x + 138, y + 4 }, 16, 0, CC_INK_SOFT);
            value_field((Rectangle){ x + 156, y, 70, 26 }, &rows, 1, 256, F_ROWS);
            y += 40;
            DrawTextEx(app.font,
                       TextFormat("%d frames  ->  %dx%d px sheet",
                                  cols * rows, cellW * cols, cellH * rows),
                       (Vector2){ x, y }, 16, 0, CC_INK_SOFT);
        } else {
            DrawTextEx(app.font, "size", (Vector2){ x, y + 4 }, 16, 0, CC_INK_SOFT);
            value_field((Rectangle){ x + 60, y, 70, 26 }, &imgW, 1, 4096, F_W);
            DrawTextEx(app.font, "x", (Vector2){ x + 138, y + 4 }, 16, 0, CC_INK_SOFT);
            value_field((Rectangle){ x + 156, y, 70, 26 }, &imgH, 1, 4096, F_H);
            y += 40;
            DrawTextEx(app.font, "blank transparent PNG", (Vector2){ x, y }, 16, 0, CC_INK_SOFT);
        }
        y += 26;
    } else if (kind == ND_SONG) {
        DrawTextEx(app.font, "120 bpm, one lead track (.mid)",
                   (Vector2){ x, y }, 16, 0, CC_INK_SOFT);
        y += 30;
    } else {
        DrawTextEx(app.font, "include an extension, e.g. enemy.lua",
                   (Vector2){ x, y }, 16, 0, CC_INK_SOFT);
        y += 30;
    }

    DrawTextEx(app.font, TextFormat("in %s/", dir),
               (Vector2){ x, box.y + bh - 74 }, 15, 0, CC_INK_SOFT);

    // buttons
    Rectangle create_r = { box.x + bw - 224, box.y + bh - 44, 100, 30 };
    Rectangle cancel_r = { box.x + bw - 114, box.y + bh - 44, 100, 30 };
    if (GuiButton(create_r, "Create")) create();
    if (GuiButton(cancel_r, "Cancel")) { open_ = false; focus = F_NONE; }

    if (IsKeyPressed(KEY_ESCAPE)) { open_ = false; focus = F_NONE; }
    // Enter creates only while not editing a value box (so digits can be typed)
    if (IsKeyPressed(KEY_ENTER) && (focus == F_NONE || focus == F_NAME)) create();
}
