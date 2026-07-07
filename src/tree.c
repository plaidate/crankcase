// tree.c — project file tree pane with fold/unfold and file selection
#include "crankcase.h"
#include "editor.h"
#include "raygui.h"
#include <string.h>
#include <strings.h>

static bool has_ext(const char *name, const char *ext)
{
    size_t nl = strlen(name), el = strlen(ext);
    return nl > el && strcasecmp(name + nl - el, ext) == 0;
}

static int node_icon(const CcNode *n)
{
    if (n->isDir) return n->expanded ? ICON_FOLDER_OPEN : ICON_FOLDER;
    if (has_ext(n->name, ".png") || has_ext(n->name, ".gif") ||
        has_ext(n->name, ".bmp") || has_ext(n->name, ".jpg")) return ICON_FILETYPE_IMAGE;
    if (has_ext(n->name, ".wav") || has_ext(n->name, ".mp3") ||
        has_ext(n->name, ".mid")) return ICON_FILETYPE_AUDIO;
    if (has_ext(n->name, ".lua") || has_ext(n->name, ".c") ||
        has_ext(n->name, ".h")) return ICON_FILETYPE_TEXT;
    return ICON_FILE;
}

// index just past the subtree rooted at i (children have depth > nodes[i].depth)
static int subtree_end(const CcProject *p, int i)
{
    int d = p->nodes[i].depth;
    int j = i + 1;
    while (j < p->nodeCount && p->nodes[j].depth > d) j++;
    return j;
}

void cc_tree_draw(Rectangle r)
{
    CcProject *p = &app.project;
    const float rowH = 26;

    DrawRectangleRec(r, CC_PAPER_HI);
    DrawRectangle((int)(r.x + r.width - 2), (int)r.y, 2, (int)r.height, CC_INK);

    if (!p->open) {
        DrawTextEx(app.font, "no project", (Vector2){ r.x + 12, r.y + 12 }, 18, 0, CC_INK_SOFT);
        return;
    }

    // count visible rows (skipping collapsed subtrees) for scroll clamping
    int visible = 0;
    for (int i = 0; i < p->nodeCount; ) {
        visible++;
        if (p->nodes[i].isDir && !p->nodes[i].expanded) i = subtree_end(p, i);
        else i++;
    }

    float maxScroll = visible * rowH - r.height;
    if (maxScroll < 0) maxScroll = 0;
    Vector2 mouse = GetMousePosition();
    if (CheckCollisionPointRec(mouse, r)) {
        p->treeScroll -= GetMouseWheelMove() * rowH * 3;
    }
    if (p->treeScroll < 0) p->treeScroll = 0;
    if (p->treeScroll > maxScroll) p->treeScroll = maxScroll;

    bool clicked = IsMouseButtonPressed(MOUSE_BUTTON_LEFT) && CheckCollisionPointRec(mouse, r);

    BeginScissorMode((int)r.x, (int)r.y, (int)r.width, (int)r.height);
    int row = 0;
    for (int i = 0; i < p->nodeCount; ) {
        CcNode *n = &p->nodes[i];
        float y = r.y + row * rowH - p->treeScroll;

        if (y > r.y + r.height) break;
        if (y + rowH >= r.y) {
            Rectangle rowRect = { r.x, y, r.width, rowH };
            bool hot = CheckCollisionPointRec(mouse, rowRect);

            if (i == p->selected)
                DrawRectangleRec(rowRect, CC_YELLOW);
            else if (hot)
                DrawRectangleRec(rowRect, CC_PAPER);

            float x = r.x + 8 + n->depth * 18;
            GuiDrawIcon(node_icon(n), (int)x, (int)(y + 5), 1, CC_INK);
            DrawTextEx(app.font, n->name, (Vector2){ x + 22, y + 4 }, 18, 0, CC_INK);

            if (clicked && hot) {
                if (n->isDir) {
                    n->expanded = !n->expanded;
                } else {
                    p->selected = i;
                    cc_tabs_open(n->path);
                }
            }
        }

        row++;
        if (n->isDir && !n->expanded) i = subtree_end(p, i);
        else i++;
    }
    EndScissorMode();

    if (maxScroll > 0) {
        float frac = r.height / (visible * rowH);
        float barH = r.height * frac;
        if (barH < 20) barH = 20;
        float barY = r.y + (p->treeScroll / maxScroll) * (r.height - barH);
        DrawRectangle((int)(r.x + r.width - 8), (int)barY, 4, (int)barH, CC_INK_SOFT);
    }
}
