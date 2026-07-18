// search.c — project-wide find (cmd+shift+F) and go-to-definition.
// Both walk the project's already-scanned file list and read text files line by
// line; find shows a results overlay, definition jumps straight to the source.
#include "crankcase.h"
#include "editor.h"
#include "raygui.h"
#include <stdio.h>
#include <string.h>
#include <strings.h>

#define MAX_HITS 400

typedef struct { char file[CC_PATH_MAX]; int line; char text[160]; } Hit;

static bool open_;
static char query[128];
static Hit  hits[MAX_HITS];
static int  hitCount, sel, scroll;

bool cc_search_active(void) { return open_; }
void cc_search_open(void) { open_ = true; }

static bool is_ident(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '_';
}

static bool is_text_file(const char *name)
{
    const char *dot = strrchr(name, '.');
    if (!dot) return strcmp(name, "pdxinfo") == 0 || strcmp(name, "Makefile") == 0;
    return !strcasecmp(dot, ".lua") || !strcasecmp(dot, ".c") || !strcasecmp(dot, ".h") ||
           !strcasecmp(dot, ".md") || !strcasecmp(dot, ".txt") || !strcasecmp(dot, ".json");
}

static const char *ci_find(const char *hay, const char *needle)
{
    size_t nl = strlen(needle);
    if (!nl) return NULL;
    for (; *hay; hay++)
        if (strncasecmp(hay, needle, nl) == 0) return hay;
    return NULL;
}

static const char *basename_of(const char *p)
{
    const char *b = strrchr(p, '/');
    return b ? b + 1 : p;
}

// walk project text files, recording every line that contains the query
static void run_search(void)
{
    hitCount = 0; sel = 0; scroll = 0;
    if (!query[0] || !app.project.open) return;
    for (int n = 0; n < app.project.nodeCount && hitCount < MAX_HITS; n++) {
        CcNode *nd = &app.project.nodes[n];
        if (nd->isDir || !is_text_file(nd->name)) continue;
        FILE *f = fopen(nd->path, "r");
        if (!f) continue;
        char line[1024];
        int ln = 0;
        while (fgets(line, sizeof line, f) && hitCount < MAX_HITS) {
            ln++;
            if (!ci_find(line, query)) continue;
            Hit *h = &hits[hitCount++];
            strncpy(h->file, nd->path, sizeof h->file - 1);
            h->file[sizeof h->file - 1] = '\0';
            h->line = ln;
            const char *s = line;
            while (*s == ' ' || *s == '\t') s++;
            strncpy(h->text, s, sizeof h->text - 1);
            h->text[sizeof h->text - 1] = '\0';
            char *nlc = strpbrk(h->text, "\r\n");
            if (nlc) *nlc = '\0';
        }
        fclose(f);
    }
    cc_console_log("find \"%s\": %d match%s", query, hitCount, hitCount == 1 ? "" : "es");
}

// a line "defines" word if it holds it as a whole identifier next to a cue
// (function/local before it, or = / ( right after it)
static bool line_defines(const char *line, const char *word)
{
    size_t wl = strlen(word);
    for (const char *p = strstr(line, word); p; p = strstr(p + wl, word)) {
        bool lb = (p == line) || !is_ident(p[-1]);
        bool rb = !is_ident(p[wl]);
        if (!lb || !rb) continue;
        const char *after = p + wl;
        while (*after == ' ' || *after == '\t') after++;
        if (*after == '=' || *after == '(') return true;
        const char *fn = strstr(line, "function");
        if (fn && fn < p) return true;
        if (strstr(line, "local ")) return true;
    }
    return false;
}

bool cc_search_definition(const char *word, char *outFile, size_t cap, int *outLine)
{
    if (!word[0] || !app.project.open) return false;
    for (int n = 0; n < app.project.nodeCount; n++) {
        CcNode *nd = &app.project.nodes[n];
        if (nd->isDir || !is_text_file(nd->name)) continue;
        FILE *f = fopen(nd->path, "r");
        if (!f) continue;
        char line[1024];
        int ln = 0;
        bool found = false;
        while (fgets(line, sizeof line, f)) {
            ln++;
            if (line_defines(line, word)) { found = true; break; }
        }
        fclose(f);
        if (found) {
            strncpy(outFile, nd->path, cap - 1);
            outFile[cap - 1] = '\0';
            *outLine = ln;
            return true;
        }
    }
    return false;
}

static void go_to(int i)
{
    if (i < 0 || i >= hitCount) return;
    char file[CC_PATH_MAX];
    strncpy(file, hits[i].file, sizeof file - 1);
    file[sizeof file - 1] = '\0';
    int line = hits[i].line;
    open_ = false;
    cc_goto(file, line);
}

void cc_search_demo(const char *q)   // autopilot: open + run a query for a shot
{
    open_ = true;
    strncpy(query, q, sizeof query - 1);
    query[sizeof query - 1] = '\0';
    run_search();
}

void cc_search_draw(void)
{
    if (!open_) return;
    int W = GetScreenWidth(), H = GetScreenHeight();
    DrawRectangle(0, 0, W, H, (Color){ 0, 0, 0, 120 });

    float bw = 680, bh = 480;
    Rectangle box = { (float)W / 2 - bw / 2, (float)H / 2 - bh / 2, bw, bh };
    DrawRectangleRec(box, CC_PAPER);
    DrawRectangleLinesEx(box, 2, CC_INK);
    float x = box.x + 18, y = box.y + 16;
    DrawTextEx(app.font, "find in project", (Vector2){ x, y }, 20, 0, CC_INK);
    y += 36;

    // query box owns the keyboard while the overlay is up
    Rectangle qr = { x, y, bw - 150, 28 };
    GuiTextBox(qr, query, sizeof query, true);
    if (GuiButton((Rectangle){ x + bw - 124, y, 96, 28 }, "search")) run_search();
    y += 40;

    Vector2 m = GetMousePosition();
    bool click = IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
    if (IsKeyPressed(KEY_ENTER)) { if (hitCount) go_to(sel); else run_search(); }
    if (IsKeyPressed(KEY_DOWN) && sel < hitCount - 1) sel++;
    if (IsKeyPressed(KEY_UP)   && sel > 0) sel--;
    if (IsKeyPressed(KEY_ESCAPE)) { open_ = false; return; }

    Rectangle list = { x, y, bw - 36, box.y + bh - y - 20 };
    DrawRectangleRec(list, CC_PAPER_HI);
    DrawRectangleLinesEx(list, 1, CC_INK_SOFT);
    float rowH = 26;
    int visible = (int)(list.height / rowH);
    if (sel < scroll) scroll = sel;
    if (sel >= scroll + visible) scroll = sel - visible + 1;
    if (CheckCollisionPointRec(m, list)) scroll -= (int)GetMouseWheelMove();
    if (scroll > hitCount - visible) scroll = hitCount - visible;
    if (scroll < 0) scroll = 0;

    BeginScissorMode((int)list.x, (int)list.y, (int)list.width, (int)list.height);
    for (int i = scroll; i < hitCount && i < scroll + visible; i++) {
        float ry = list.y + (i - scroll) * rowH;
        Rectangle rr = { list.x, ry, list.width, rowH };
        if (i == sel) DrawRectangleRec(rr, CC_YELLOW);
        else if (CheckCollisionPointRec(m, rr)) DrawRectangleRec(rr, CC_PAPER);
        DrawTextEx(app.font, TextFormat("%s:%d", basename_of(hits[i].file), hits[i].line),
                   (Vector2){ rr.x + 8, ry + 5 }, 15, 0, CC_INK);
        DrawTextEx(app.font, hits[i].text, (Vector2){ rr.x + 200, ry + 5 }, 15, 0, CC_INK_SOFT);
        if (click && CheckCollisionPointRec(m, rr)) { sel = i; go_to(i); }
    }
    EndScissorMode();

    DrawTextEx(app.font,
               TextFormat("%d matches   enter: open   up/down: select   esc: close", hitCount),
               (Vector2){ x, box.y + bh - 18 }, 13, 0, CC_INK_SOFT);
}
