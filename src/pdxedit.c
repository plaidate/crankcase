// pdxedit.c — pdxinfo metadata form + launcher-asset helper.
// Opening a file named "pdxinfo" gives a labelled form for the standard fields
// instead of raw text, and a launcher section that reports which launcher
// assets exist and can stamp correctly-sized blank PNGs into source/launcher/
// (the assets pdc bundles when imagePath=launcher).
#include "crankcase.h"
#include "editor.h"
#include "raygui.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

// launcher assets and their required pixel sizes (Playdate launcher spec)
static const struct { const char *file; int w, h; } launcherAssets[] = {
    { "card.png",        350, 155 },
    { "icon.png",         32,  32 },
    { "launchImage.png", 400, 240 },
};
#define LAUNCHER_N ((int)(sizeof launcherAssets / sizeof *launcherAssets))

bool cc_pdx_open(CcPdx *px, const char *path)
{
    memset(px, 0, sizeof *px);
    strncpy(px->path, path, sizeof px->path - 1);
    px->focus = -1;
    px->buildNumber = 1;
    strncpy(px->version, "1.0", sizeof px->version - 1);

    FILE *f = fopen(path, "r");
    if (f) {
        char line[512];
        while (fgets(line, sizeof line, f)) {
            char *nl = strpbrk(line, "\r\n"); if (nl) *nl = '\0';
            char *eq = strchr(line, '='); if (!eq) continue;
            *eq = '\0';
            const char *k = line, *v = eq + 1;
            if (!strcmp(k, "name"))             strncpy(px->name, v, sizeof px->name - 1);
            else if (!strcmp(k, "author"))      strncpy(px->author, v, sizeof px->author - 1);
            else if (!strcmp(k, "description")) strncpy(px->desc, v, sizeof px->desc - 1);
            else if (!strcmp(k, "bundleID"))    strncpy(px->bundleId, v, sizeof px->bundleId - 1);
            else if (!strcmp(k, "version"))     strncpy(px->version, v, sizeof px->version - 1);
            else if (!strcmp(k, "buildNumber")) px->buildNumber = atoi(v);
            else if (!strcmp(k, "imagePath"))   strncpy(px->imagePath, v, sizeof px->imagePath - 1);
        }
        fclose(f);
    }
    return true;   // a missing file just opens an empty form
}

void cc_pdx_free(CcPdx *px) { memset(px, 0, sizeof *px); }

bool cc_pdx_save(CcPdx *px)
{
    FILE *f = fopen(px->path, "w");
    if (!f) return false;
    if (px->name[0])      fprintf(f, "name=%s\n", px->name);
    if (px->author[0])    fprintf(f, "author=%s\n", px->author);
    if (px->desc[0])      fprintf(f, "description=%s\n", px->desc);
    if (px->bundleId[0])  fprintf(f, "bundleID=%s\n", px->bundleId);
    if (px->version[0])   fprintf(f, "version=%s\n", px->version);
    fprintf(f, "buildNumber=%d\n", px->buildNumber);
    if (px->imagePath[0]) fprintf(f, "imagePath=%s\n", px->imagePath);
    fclose(f);
    px->dirty = false;
    return true;
}

// directory that holds the pdxinfo (launcher/ lives beside it)
static void pdx_dir(const CcPdx *px, char *out, size_t cap)
{
    strncpy(out, px->path, cap - 1);
    out[cap - 1] = '\0';
    char *s = strrchr(out, '/');
    if (s) *s = '\0';
    else snprintf(out, cap, ".");
}

void cc_pdx_draw(CcPdx *px, Rectangle r)
{
    if (cc_newdoc_active()) return;

    bool super = IsKeyDown(KEY_LEFT_SUPER) || IsKeyDown(KEY_RIGHT_SUPER);
    if (super && IsKeyPressed(KEY_S)) {
        if (cc_pdx_save(px)) cc_console_log("saved %s", px->path);
        else cc_console_log("save FAILED: %s", px->path);
    }

    DrawRectangleRec(r, CC_PAPER);
    float x = r.x + 24, y = r.y + 20;
    float lw = 120, fw = fminf(380, r.width - lw - 80);
    DrawTextEx(app.font, "pdxinfo", (Vector2){ x, y }, 22, 0, CC_INK);
    y += 40;

    struct { const char *label; char *buf; int cap; int id; } F[] = {
        { "name",        px->name,     (int)sizeof px->name,     0 },
        { "author",      px->author,   (int)sizeof px->author,   1 },
        { "description", px->desc,     (int)sizeof px->desc,     2 },
        { "bundleID",    px->bundleId, (int)sizeof px->bundleId, 3 },
        { "version",     px->version,  (int)sizeof px->version,  4 },
        { "imagePath",   px->imagePath,(int)sizeof px->imagePath,5 },
    };
    for (int i = 0; i < 6; i++) {
        DrawTextEx(app.font, F[i].label, (Vector2){ x, y + 4 }, 16, 0, CC_INK_SOFT);
        if (GuiTextBox((Rectangle){ x + lw, y, fw, 26 }, F[i].buf, F[i].cap, px->focus == F[i].id))
            px->focus = (px->focus == F[i].id) ? -1 : F[i].id;
        y += 34;
    }
    DrawTextEx(app.font, "buildNumber", (Vector2){ x, y + 4 }, 16, 0, CC_INK_SOFT);
    if (GuiValueBox((Rectangle){ x + lw, y, 100, 26 }, NULL, &px->buildNumber, 1, 999999,
                    px->focus == 6))
        px->focus = (px->focus == 6) ? -1 : 6;
    y += 40;

    // any interaction with a field marks the doc dirty (GuiTextBox edits in place)
    if (px->focus >= 0) px->dirty = true;

    if (GuiButton((Rectangle){ x + lw, y, 100, 30 }, "Save")) {
        if (cc_pdx_save(px)) cc_console_log("saved %s", px->path);
    }
    DrawTextEx(app.font, "buildNumber must increase for a sideload to update in place",
               (Vector2){ x + lw + 116, y + 6 }, 13, 0, CC_INK_SOFT);
    y += 52;

    // --- launcher assets ---
    DrawTextEx(app.font, "launcher assets", (Vector2){ x, y }, 18, 0, CC_INK);
    y += 30;
    char dir[CC_PATH_MAX];
    pdx_dir(px, dir, sizeof dir);
    for (int i = 0; i < LAUNCHER_N; i++) {
        char full[CC_PATH_MAX];
        snprintf(full, sizeof full, "%s/launcher/%s", dir, launcherAssets[i].file);
        bool exists = FileExists(full);
        DrawTextEx(app.font,
                   TextFormat("%-16s %dx%d", launcherAssets[i].file,
                              launcherAssets[i].w, launcherAssets[i].h),
                   (Vector2){ x, y + 4 }, 15, 0, CC_INK);
        DrawTextEx(app.font, exists ? "present" : "missing",
                   (Vector2){ x + 250, y + 4 }, 15, 0, exists ? CC_INK : CC_INK_SOFT);
        if (exists) {
            if (GuiButton((Rectangle){ x + 350, y, 80, 24 }, "edit"))
                cc_tabs_open(full);
        } else if (GuiButton((Rectangle){ x + 350, y, 80, 24 }, "create")) {
            char ldir[CC_PATH_MAX];
            snprintf(ldir, sizeof ldir, "%s/launcher", dir);
            mkdir(ldir, 0755);
            Image img = GenImageColor(launcherAssets[i].w, launcherAssets[i].h, BLANK);
            if (ExportImage(img, full)) {
                cc_console_log("created %s", full);
                if (strcmp(px->imagePath, "launcher") != 0) {
                    strncpy(px->imagePath, "launcher", sizeof px->imagePath - 1);
                    px->dirty = true;
                }
                cc_project_rescan();
            } else {
                cc_console_log("create FAILED: %s", full);
            }
            UnloadImage(img);
        }
        y += 30;
    }
    DrawTextEx(app.font,
               "tip: launcher/ must reach the .pdx — build with `pdc source`, or cp -R the folder",
               (Vector2){ x, y + 8 }, 13, 0, CC_INK_SOFT);
}
