// tabs.c — open documents (editors + image previews) and the tab bar
#include "crankcase.h"
#include "editor.h"
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define TAB_H 34

// open documents live in a grown-on-demand array (no fixed tab cap). Nothing
// holds a pointer into it across a grow: cc_tabs_active() is fetched fresh each
// frame, editors are handed &docs[i].* within a single frame, and CcMusic is
// heap-allocated — so a realloc that moves the array is safe.
static CcDoc *docs = NULL;
static int docCount = 0, docCap = 0;
static int active = -1;

static void ensure_docs(int need)
{
    if (docCap >= need) return;
    int c = docCap ? docCap * 2 : 16;
    while (c < need) c *= 2;
    docs = realloc(docs, (size_t)c * sizeof(CcDoc));
    docCap = c;
}

CcDoc *cc_tabs_active(void) { return active >= 0 ? &docs[active] : NULL; }

static bool is_image(const char *path)
{
    const char *dot = strrchr(path, '.');
    if (!dot) return false;
    return strcasecmp(dot, ".png") == 0 || strcasecmp(dot, ".bmp") == 0 ||
           strcasecmp(dot, ".jpg") == 0 || strcasecmp(dot, ".gif") == 0;
}

static void doc_close(int i)
{
    if (docs[i].type == CC_DOC_EDIT) {
        if (docs[i].ed.buf.dirty) {
            if (cc_buf_save(&docs[i].ed.buf))
                cc_console_log("saved %s", docs[i].path);
        }
        cc_editor_free(&docs[i].ed);
    } else if (docs[i].type == CC_DOC_PAINT) {
        if (docs[i].pn.dirty) {
            if (cc_paint_save(&docs[i].pn))
                cc_console_log("saved %s", docs[i].path);
        }
        cc_paint_free(&docs[i].pn);
    } else if (docs[i].type == CC_DOC_FONT) {
        if (docs[i].fn.dirty) {
            if (cc_fnt_save(&docs[i].fn))
                cc_console_log("saved %s", docs[i].path);
        }
        cc_fnt_free(&docs[i].fn);
    } else if (docs[i].type == CC_DOC_SFX) {
        cc_sfx_free(&docs[i].sx);
    } else if (docs[i].type == CC_DOC_PDXINFO) {
        if (docs[i].px.dirty && cc_pdx_save(&docs[i].px))
            cc_console_log("saved %s", docs[i].path);
        cc_pdx_free(&docs[i].px);
    } else if (docs[i].type == CC_DOC_MUSIC) {
        if (docs[i].mu->dirty) {
            if (cc_music_save(docs[i].mu))
                cc_console_log("saved %s", docs[i].path);
        }
        cc_music_free(docs[i].mu);
        free(docs[i].mu);
    } else if (docs[i].type == CC_DOC_IMAGE) {
        UnloadTexture(docs[i].tex);
    }
    memmove(&docs[i], &docs[i+1], (size_t)(docCount - i - 1) * sizeof(CcDoc));
    docCount--;
    if (active >= docCount) active = docCount - 1;
}

void cc_tabs_close_all(void)
{
    while (docCount > 0) doc_close(0);
    active = -1;
}

void cc_tabs_save_all(void)
{
    for (int i = 0; i < docCount; i++) {
        bool ok = true, had = false;
        if (docs[i].type == CC_DOC_EDIT && docs[i].ed.buf.dirty) {
            had = true;
            ok = cc_buf_save(&docs[i].ed.buf);
        } else if (docs[i].type == CC_DOC_PAINT && docs[i].pn.dirty) {
            had = true;
            ok = cc_paint_save(&docs[i].pn);
        } else if (docs[i].type == CC_DOC_MUSIC && docs[i].mu->dirty) {
            had = true;
            ok = cc_music_save(docs[i].mu);
        } else if (docs[i].type == CC_DOC_FONT && docs[i].fn.dirty) {
            had = true;
            ok = cc_fnt_save(&docs[i].fn);
        } else if (docs[i].type == CC_DOC_PDXINFO && docs[i].px.dirty) {
            had = true;
            ok = cc_pdx_save(&docs[i].px);
        }
        if (had) cc_console_log(ok ? "saved %s" : "save FAILED: %s", docs[i].path);
    }
}

void cc_tabs_open_sfx(void)
{
    for (int i = 0; i < docCount; i++)
        if (docs[i].type == CC_DOC_SFX) { active = i; return; }
    ensure_docs(docCount + 1);
    CcDoc *d = &docs[docCount];
    memset(d, 0, sizeof *d);
    strncpy(d->path, "SFX designer", sizeof d->path - 1);
    cc_sfx_init(&d->sx);
    d->type = CC_DOC_SFX;
    active = docCount++;
}

void cc_tabs_open(const char *path)
{
    for (int i = 0; i < docCount; i++) {
        if (strcmp(docs[i].path, path) == 0) { active = i; return; }
    }
    ensure_docs(docCount + 1);

    CcDoc *d = &docs[docCount];
    memset(d, 0, sizeof *d);
    strncpy(d->path, path, sizeof d->path - 1);

    const char *dot = strrchr(path, '.');
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    if (strcmp(base, "pdxinfo") == 0) {
        cc_pdx_open(&d->px, path);
        d->type = CC_DOC_PDXINFO;
    } else if (dot && strcasecmp(dot, ".fnt") == 0) {
        if (!cc_fnt_open(&d->fn, path)) {
            cc_console_log("cannot load font: %s", path);
            return;
        }
        d->type = CC_DOC_FONT;
    } else if (dot && (strcasecmp(dot, ".mid") == 0 || strcasecmp(dot, ".midi") == 0)) {
        d->mu = calloc(1, sizeof(CcMusic));
        if (!cc_music_open(d->mu, path)) {
            cc_console_log("cannot load MIDI: %s", path);
            free(d->mu);
            d->mu = NULL;
            return;
        }
        d->type = CC_DOC_MUSIC;
    } else if (dot && strcasecmp(dot, ".png") == 0) {
        if (!cc_paint_open(&d->pn, path)) {
            cc_console_log("cannot load image: %s", path);
            return;
        }
        d->type = CC_DOC_PAINT;
    } else if (is_image(path)) {
        d->tex = LoadTexture(path);
        if (d->tex.id == 0) { cc_console_log("cannot load image: %s", path); return; }
        d->type = CC_DOC_IMAGE;
    } else {
        cc_editor_open(&d->ed, path);
        d->type = CC_DOC_EDIT;
    }
    active = docCount++;
}

void cc_goto(const char *path, int line)
{
    cc_tabs_open(path);
    CcDoc *d = cc_tabs_active();
    if (d && d->type == CC_DOC_EDIT) cc_editor_goto(&d->ed, line);
}

static const char *basename_of(const char *p)
{
    const char *b = strrchr(p, '/');
    return b ? b + 1 : p;
}

static void image_draw(CcDoc *d, Rectangle r)
{
    DrawRectangleRec(r, CC_PAPER);
    int scale = 1;
    while ((d->tex.width * (scale + 1) < r.width - 40) &&
           (d->tex.height * (scale + 1) < r.height - 60) && scale < 8) scale++;
    float w = (float)d->tex.width * scale, h = (float)d->tex.height * scale;
    Vector2 pos = { r.x + (r.width - w) / 2, r.y + (r.height - h) / 2 };
    DrawRectangle((int)pos.x - 4, (int)pos.y - 4, (int)w + 8, (int)h + 8, CC_PAPER_LO);
    DrawTextureEx(d->tex, pos, 0, (float)scale, WHITE);
    DrawRectangleLines((int)pos.x - 4, (int)pos.y - 4, (int)w + 8, (int)h + 8, CC_INK);
    DrawTextEx(app.font, TextFormat("%dx%d @ %dx", d->tex.width, d->tex.height, scale),
               (Vector2){ r.x + 12, r.y + r.height - 28 }, 18, 0, CC_INK_SOFT);
}

void cc_tabs_draw(Rectangle r)
{
    Rectangle bar = { r.x, r.y, r.width, TAB_H };
    Rectangle content = { r.x, r.y + TAB_H, r.width, r.height - TAB_H };

    DrawRectangleRec(bar, CC_PAPER_LO);
    DrawRectangle((int)bar.x, (int)(bar.y + bar.height - 2), (int)bar.width, 2, CC_INK);

    Vector2 m = GetMousePosition();
    bool click = IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
    float x = bar.x + 4;
    int closeReq = -1;

    for (int i = 0; i < docCount; i++) {
        const char *name = basename_of(docs[i].path);
        bool dirty = (docs[i].type == CC_DOC_EDIT && docs[i].ed.buf.dirty) ||
                     (docs[i].type == CC_DOC_PAINT && docs[i].pn.dirty) ||
                     (docs[i].type == CC_DOC_MUSIC && docs[i].mu->dirty) ||
                     (docs[i].type == CC_DOC_FONT && docs[i].fn.dirty) ||
                     (docs[i].type == CC_DOC_PDXINFO && docs[i].px.dirty);
        const char *label = dirty ? TextFormat("%s *", name) : name;
        float tw = MeasureTextEx(app.font, label, 16, 0).x + 40;
        Rectangle tab = { x, bar.y + 4, tw, TAB_H - 6 };
        Rectangle xr = { x + tw - 24, tab.y + 5, 18, 18 };

        if (i == active) {
            DrawRectangleRec(tab, CC_PAPER);
            DrawRectangleLinesEx(tab, 2, CC_INK);
        } else if (CheckCollisionPointRec(m, tab)) {
            DrawRectangleRec(tab, CC_PAPER_HI);
        }
        DrawTextEx(app.font, label, (Vector2){ x + 10, tab.y + 6 }, 16, 0, CC_INK);
        DrawTextEx(app.font, "x", (Vector2){ xr.x + 5, xr.y + 1 }, 16, 0,
                   CheckCollisionPointRec(m, xr) ? CC_INK : CC_INK_SOFT);

        if (click && CheckCollisionPointRec(m, xr)) closeReq = i;
        else if (click && CheckCollisionPointRec(m, tab)) active = i;

        x += tw + 4;
        if (x > bar.x + bar.width - 60) break;
    }
    if (closeReq >= 0) doc_close(closeReq);

    // Code/Map toggle for Lua files containing grid blocks
    if (active >= 0 && docs[active].type == CC_DOC_EDIT) {
        cc_tmap_refresh(&docs[active]);
        if (docs[active].tm.valid) {
            Rectangle tg = { bar.x + bar.width - 76, bar.y + 4, 70, TAB_H - 6 };
            bool hot = CheckCollisionPointRec(m, tg);
            DrawRectangleRec(tg, docs[active].mapMode ? CC_YELLOW : (hot ? CC_PAPER_HI : CC_PAPER));
            DrawRectangleLinesEx(tg, 2, CC_INK);
            DrawTextEx(app.font, docs[active].mapMode ? "Code" : "Map",
                       (Vector2){ tg.x + 12, tg.y + 6 }, 16, 0, CC_INK);
            if (hot && click) docs[active].mapMode = !docs[active].mapMode;
        }
    }

    if (active < 0) {
        DrawRectangleRec(content, CC_PAPER);
        const char *hint = app.project.open
            ? "select a file in the project tree"
            : "Open a project (toolbar) or: crankcase --project <dir>";
        Vector2 sz = MeasureTextEx(app.font, hint, 18, 0);
        DrawTextEx(app.font, hint,
                   (Vector2){ content.x + (content.width - sz.x) / 2,
                              content.y + (content.height - sz.y) / 2 },
                   18, 0, CC_INK_SOFT);
        return;
    }

    CcDoc *d = &docs[active];
    if (d->type == CC_DOC_EDIT) {
        if (d->mapMode && d->tm.valid) cc_tmap_draw(d, content);
        else cc_editor_draw(&d->ed, content);
    }
    else if (d->type == CC_DOC_PAINT) cc_paint_draw(&d->pn, content);
    else if (d->type == CC_DOC_MUSIC) cc_music_draw(d->mu, content);
    else if (d->type == CC_DOC_FONT) cc_fnt_draw(&d->fn, content);
    else if (d->type == CC_DOC_SFX) cc_sfx_draw(&d->sx, content);
    else if (d->type == CC_DOC_PDXINFO) cc_pdx_draw(&d->px, content);
    else image_draw(d, content);
}
