// main.c — Crankcase shell: window, layout, toolbar, autopilot smoke mode
#include "crankcase.h"
#include "editor.h"
#include "synth.h"
#define RAYGUI_IMPLEMENTATION
#include "raygui.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

CcApp app;

static void find_sdk(void)
{
    const char *env = getenv("PLAYDATE_SDK_PATH");
    if (env && env[0]) {
        strncpy(app.sdkPath, env, sizeof app.sdkPath - 1);
    } else {
        // ~/.Playdate/config: "SDKRoot\t<path>"
        const char *home = getenv("HOME");
        char cfg[CC_PATH_MAX];
        snprintf(cfg, sizeof cfg, "%s/.Playdate/config", home ? home : "");
        FILE *f = fopen(cfg, "r");
        if (f) {
            char line[CC_PATH_MAX];
            while (fgets(line, sizeof line, f)) {
                if (strncmp(line, "SDKRoot", 7) == 0) {
                    char *p = line + 7;
                    while (*p == ' ' || *p == '\t') p++;
                    char *nl = strpbrk(p, "\r\n");
                    if (nl) *nl = '\0';
                    strncpy(app.sdkPath, p, sizeof app.sdkPath - 1);
                    break;
                }
            }
            fclose(f);
        }
        if (!app.sdkPath[0] && home)
            snprintf(app.sdkPath, sizeof app.sdkPath, "%s/Developer/PlaydateSDK", home);
    }

    char vpath[CC_PATH_MAX];
    snprintf(vpath, sizeof vpath, "%s/VERSION.txt", app.sdkPath);
    FILE *vf = fopen(vpath, "r");
    if (vf) {
        if (fgets(app.sdkVersion, sizeof app.sdkVersion, vf)) {
            char *nl = strpbrk(app.sdkVersion, "\r\n");
            if (nl) *nl = '\0';
        }
        fclose(vf);
    }
}

static void toolbar_draw(Rectangle r)
{
    DrawRectangleRec(r, CC_PAPER);
    DrawRectangle((int)r.x, (int)(r.y + r.height - 2), (int)r.width, 2, CC_INK);

    float x = 10, y = r.y + 8, h = r.height - 16;
    bool building = (app.buildState == BUILD_RUNNING);

    if (GuiButton((Rectangle){ x, y, 110, h }, GuiIconText(ICON_FOLDER_FILE_OPEN, "Open")))
        cc_open_dialog_start();
    x += 122;

    if (GuiButton((Rectangle){ x, y, 90, h }, GuiIconText(ICON_FILE_ADD, "New")))
        cc_newdoc_open();
    x += 102;

    if (building) GuiDisable();
    if (GuiButton((Rectangle){ x, y, 110, h }, GuiIconText(ICON_GEAR, "Build")))
        cc_build_start();
    x += 118;
    if (GuiButton((Rectangle){ x, y, 100, h }, GuiIconText(ICON_PLAYER_PLAY, "Run")))
        cc_run_simulator();
    x += 108;
    if (building) GuiEnable();

    if (GuiButton((Rectangle){ x, y, 100, h }, GuiIconText(ICON_PLAYER_STOP, "Stop")))
        cc_stop_simulator();
    x += 112;

    if (GuiButton((Rectangle){ x, y, 110, h }, GuiIconText(ICON_FILE_EXPORT, "Device")))
        cc_device_deploy();
    x += 122;

    if (GuiButton((Rectangle){ x, y, 90, h }, GuiIconText(ICON_WAVE, "SFX")))
        cc_tabs_open_sfx();
    x += 102;

    // build status
    const char *status = "";
    Color scol = CC_INK_SOFT;
    if (building) {
        const char sp[] = "|/-\\";
        status = TextFormat("building %c", sp[(app.frame / 8) % 4]);
        scol = CC_INK;
    } else if (app.buildState == BUILD_OK) {
        status = "build OK";
    } else if (app.buildState == BUILD_FAIL) {
        status = "build FAILED";
        scol = CC_INK;
    }
    DrawTextEx(app.font, status, (Vector2){ x + 8, y + 6 }, 18, 0, scol);

    // right side: project name + SDK version
    const char *info = app.project.open
        ? TextFormat("%s   SDK %s", app.project.name, app.sdkVersion)
        : TextFormat("Crankcase   SDK %s", app.sdkVersion);
    Vector2 sz = MeasureTextEx(app.font, info, 18, 0);
    DrawTextEx(app.font, info, (Vector2){ r.x + r.width - sz.x - 14, y + 6 }, 18, 0, CC_INK);
}

int main(int argc, char **argv)
{
    const char *projectArg = NULL;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--project") == 0 && i + 1 < argc) projectArg = argv[++i];
        else if (strcmp(argv[i], "--build") == 0) app.apBuild = true;
        else if (strcmp(argv[i], "--run") == 0) app.apRun = true;
        else if (strcmp(argv[i], "--openfile") == 0 && i + 1 < argc)
            strncpy(app.apOpenFile, argv[++i], sizeof app.apOpenFile - 1);
        else if (strcmp(argv[i], "--type") == 0 && i + 1 < argc)
            strncpy(app.apType, argv[++i], sizeof app.apType - 1);
        else if (strcmp(argv[i], "--paint-demo") == 0) app.apPaintDemo = true;
        else if (strcmp(argv[i], "--map-demo") == 0) app.apMapDemo = true;
        else if (strcmp(argv[i], "--music-demo") == 0) app.apMusicDemo = true;
        else if (strcmp(argv[i], "--sfx-demo") == 0) app.apSfxDemo = true;
        else if (strcmp(argv[i], "--new-demo") == 0) app.apNewDemo = true;
        else if (strcmp(argv[i], "--find-demo") == 0) app.apFindDemo = true;
        else if (strcmp(argv[i], "--multi-demo") == 0) app.apMultiDemo = true;
        else if (strcmp(argv[i], "--lsp-demo") == 0) app.apLspDemo = true;
        else if (strcmp(argv[i], "--shot") == 0 && i + 1 < argc) {
            app.apShot = true;
            strncpy(app.apShotPath, argv[++i], sizeof app.apShotPath - 1);
        }
        else if (!projectArg && argv[i][0] != '-') projectArg = argv[i];
    }

    SetConfigFlags(FLAG_WINDOW_RESIZABLE | FLAG_WINDOW_HIGHDPI | FLAG_VSYNC_HINT);
    SetTraceLogLevel(LOG_WARNING);
    InitWindow(1280, 800, "Crankcase");
    SetWindowMinSize(960, 600);
    SetTargetFPS(60);
    SetExitKey(KEY_NULL);

    cc_style_apply();

    // Load a real monospace font at a 2x atlas so text is crisp on retina
    // (the raylib default bitmap font only looks right at integer scales)
    // NOTE: .ttc collections fail to parse (stb inits at offset 0) and a failed
    // LoadFontEx returns the DEFAULT font with a valid texture id — so success
    // must be checked against the default font's texture, not id != 0
    const char *fontCandidates[] = {
        "/System/Library/Fonts/Monaco.ttf",
        "/System/Library/Fonts/Supplemental/Courier New.ttf",
    };
    // Build an extended glyph atlas so typed Unicode renders (a NULL/0 codepoint
    // list would bake ASCII only, showing every accent/dash/symbol as a box).
    // Ranges: ASCII, Latin-1 Supplement + Latin Extended-A/B (accents, x, 1/2,
    // deg), Greek (pi etc), General Punctuation (dashes/quotes), and a handful of
    // common math/UI symbols. Glyphs the font itself lacks still fall back.
    static int cps[1024];
    int nc = 0;
    for (int c = 0x20;   c <= 0x7E;  c++) cps[nc++] = c;
    for (int c = 0xA0;   c <= 0x24F; c++) cps[nc++] = c;
    for (int c = 0x370;  c <= 0x3FF; c++) cps[nc++] = c;
    for (int c = 0x2010; c <= 0x2027; c++) cps[nc++] = c;
    int extra[] = { 0x2190, 0x2191, 0x2192, 0x2193, 0x2212, 0x2248, 0x2260,
                    0x2264, 0x2265, 0x2713, 0x2717, 0x2605, 0x2022, 0x2026 };
    for (size_t k = 0; k < sizeof extra / sizeof *extra; k++) cps[nc++] = extra[k];

    app.font = GetFontDefault();
    for (size_t i = 0; i < sizeof fontCandidates / sizeof *fontCandidates; i++) {
        if (!FileExists(fontCandidates[i])) continue;
        Font f = LoadFontEx(fontCandidates[i], 36, cps, nc);
        if ((f.texture.id != 0) && (f.texture.id != GetFontDefault().texture.id)) {
            SetTextureFilter(f.texture, TEXTURE_FILTER_BILINEAR);
            app.font = f;
            break;
        }
    }
    GuiSetFont(app.font);
    GuiSetStyle(DEFAULT, TEXT_SIZE, 18);
    GuiSetStyle(DEFAULT, TEXT_SPACING, 0);

    find_sdk();
    cc_console_log("Crankcase M0 - SDK: %s (%s)", app.sdkPath,
                   app.sdkVersion[0] ? app.sdkVersion : "version unknown");

    if (projectArg) cc_project_open(projectArg);

    bool quit = false;
    while (!WindowShouldClose() && !quit) {
        app.frame++;

        char picked[CC_PATH_MAX];
        if (cc_open_dialog_poll(picked, sizeof picked)) cc_project_open(picked);

        // autopilot: --openfile at 15, --type at 45, --build at 30, --run 30 frames
        // after a good build, --shot screenshots (after the last step) and exits
        if (app.apOpenFile[0] && app.frame == 15) cc_tabs_open(app.apOpenFile);
        if (app.apType[0] && app.frame == 45) {
            CcDoc *d = cc_tabs_active();
            if (d && d->type == CC_DOC_EDIT) {
                cc_buf_doc_end(&d->ed.buf, false);
                cc_buf_newline(&d->ed.buf);
                for (const char *p = app.apType; *p; p++) {
                    char s[2] = { *p, 0 };
                    cc_buf_insert(&d->ed.buf, s);
                }
                cc_complete_update(&d->ed);
            }
        }
        if (app.apPaintDemo && app.frame == 45) {
            CcDoc *d = cc_tabs_active();
            if (d && d->type == CC_DOC_PAINT) cc_paint_demo(&d->pn);
        }
        if (app.apNewDemo && app.frame == 15) cc_newdoc_demo();
        if (app.apNewDemo && app.frame == 60) cc_newdoc_confirm();   // create + open it
        if (app.apFindDemo && app.frame == 15) cc_search_demo("Tiles");
        if (app.apMultiDemo && app.frame == 30) {
            CcDoc *d = cc_tabs_active();
            if (d && d->type == CC_DOC_EDIT) cc_editor_multi_demo(&d->ed);
        }
        if (app.apSfxDemo && app.frame == 15) cc_tabs_open_sfx();
        if (app.apSfxDemo && app.frame == 45) {
            CcDoc *d = cc_tabs_active();
            if (d && d->type == CC_DOC_SFX) cc_sfx_play(&d->sx);
        }
        if (app.apMusicDemo && app.frame == 45) {
            CcDoc *d = cc_tabs_active();
            if (d && d->type == CC_DOC_MUSIC) cc_music_demo(d->mu);
        }
        if (app.apMapDemo && app.frame == 45) {
            CcDoc *d = cc_tabs_active();
            if (d && d->type == CC_DOC_EDIT) {
                cc_tmap_refresh(d);
                if (d->tm.valid) {
                    d->mapMode = true;
                    // pick the widest block (a room map rather than 16px art)
                    for (int i = 0; i < d->tm.scan.count; i++)
                        if (d->tm.scan.blocks[i].width > d->tm.scan.blocks[d->tm.block].width)
                            d->tm.block = i;
                    CcGridBlock *blk = &d->tm.scan.blocks[d->tm.block];
                    for (int i = 2; i < blk->width - 2 && i < blk->nrows - 1; i++)
                        cc_grid_set(&d->ed.buf, &d->tm.scan, blk, i % blk->nrows, i, 'o');
                    for (int x = 3; x < 9 && x < blk->width; x++)
                        cc_grid_set(&d->ed.buf, &d->tm.scan, blk, 1, x, 'o');
                }
            }
        }
        if (app.apBuild && app.frame == 30 && app.project.open) cc_build_start();
        if (app.apBuild && app.buildDoneFrame == 0 &&
            (app.buildState == BUILD_OK || app.buildState == BUILD_FAIL))
            app.buildDoneFrame = app.frame;
        if (app.apRun && app.runFrame == 0 && app.buildState == BUILD_OK &&
            app.buildDoneFrame && app.frame >= app.buildDoneFrame + 30) {
            cc_run_simulator();
            app.runFrame = app.frame;
        }
        bool shotNow = false;
        if (app.apShot) {
            if (app.apRun) {
                if (app.runFrame && app.frame >= app.runFrame + 240) shotNow = true;
            } else if (app.apBuild) {
                if (app.buildDoneFrame && app.frame >= app.buildDoneFrame + 30) shotNow = true;
            } else if (app.frame >= (app.apLspDemo ? 1800 : app.apMusicDemo ? 240 : 90)) shotNow = true;
        }

        cc_synth_pump();

        float W = (float)GetScreenWidth();
        float H = (float)GetScreenHeight();
        const float toolbarH = 48, statusH = 28, consoleH = 180, treeW = 280;

        Rectangle rToolbar = { 0, 0, W, toolbarH };
        Rectangle rStatus  = { 0, H - statusH, W, statusH };
        Rectangle rConsole = { 0, H - statusH - consoleH, W, consoleH };
        Rectangle rTree    = { 0, toolbarH, treeW, H - toolbarH - statusH - consoleH };
        Rectangle rView    = { treeW, toolbarH, W - treeW, H - toolbarH - statusH - consoleH };

        BeginDrawing();
        ClearBackground(CC_PAPER);

        bool modal = cc_newdoc_active() || cc_search_active();
        if (modal) GuiLock();   // freeze the shell's raygui controls behind the modal

        cc_tabs_draw(rView);
        cc_tree_draw(rTree);
        cc_console_draw(rConsole);
        toolbar_draw(rToolbar);

        CcDoc *doc = cc_tabs_active();
        const char *statusText;
        if (doc && doc->type == CC_DOC_EDIT && doc->mapMode && doc->tm.valid)
            statusText = TextFormat("%s%s   map %dx%d   block %d/%d", doc->path,
                                    doc->ed.buf.dirty ? " *" : "",
                                    doc->tm.scan.blocks[doc->tm.block].width,
                                    doc->tm.scan.blocks[doc->tm.block].nrows,
                                    doc->tm.block + 1, doc->tm.scan.count);
        else if (doc && doc->type == CC_DOC_EDIT)
            statusText = TextFormat("%s%s   %d:%d", doc->path,
                                    doc->ed.buf.dirty ? " *" : "",
                                    doc->ed.buf.cy + 1, doc->ed.buf.cx + 1);
        else if (doc && doc->type == CC_DOC_MUSIC)
            statusText = TextFormat("%s%s   %d bpm   %d tracks", doc->path,
                                    doc->mu->dirty ? " *" : "",
                                    doc->mu->song.bpm, doc->mu->song.trackCount);
        else if (doc && doc->type == CC_DOC_PAINT)
            statusText = TextFormat("%s%s   %dx%d   %.0f%%", doc->path,
                                    doc->pn.dirty ? " *" : "",
                                    doc->pn.cv.w, doc->pn.cv.h, doc->pn.zoom * 100);
        else if (doc)
            statusText = doc->path;
        else
            statusText = app.project.open ? app.project.root : "no project";
        GuiStatusBar(rStatus, statusText);

        if (modal) GuiUnlock();
        cc_newdoc_draw();
        cc_search_draw();

        EndDrawing();

        if (shotNow) {
            // NOTE: TakeScreenshot double-applies the DPI scale on macOS HighDPI
            // (reads render*scale, but render already includes scale) — capture
            // through LoadImageFromScreen, which sizes the read correctly
            Image shot = LoadImageFromScreen();
            ExportImage(shot, app.apShotPath);
            UnloadImage(shot);
            quit = true;
        }
    }

    cc_lsp_stop();
    cc_synth_shutdown();
    CloseWindow();
    return 0;
}
