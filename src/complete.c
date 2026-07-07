// complete.c — offline Playdate API autocomplete (symbols from generated apidb.h)
#include "crankcase.h"
#include "editor.h"
#include "apidb.h"
#include <stdlib.h>
#include <string.h>

#define API_COUNT ((int)(sizeof ccApiSymbols / sizeof *ccApiSymbols))

void cc_complete_close(CcEditor *e)
{
    e->completing = false;
    e->matchCount = 0;
}

void cc_complete_update(CcEditor *e)
{
    CcBuffer *b = &e->buf;
    cc_complete_close(e);

    int start = cc_buf_word_start(b);
    int plen = b->cx - start;
    if (plen < 2 || plen > 100) return;
    const char *prefix = b->lines[b->cy].s + start;
    bool dotted = memchr(prefix, '.', plen) != NULL;

    // keep the 8 SHORTEST matches (alphabetical order floods the list with
    // deep symbols like graphics.animation.blinker.* before graphics.clear)
    for (int i = 0; i < API_COUNT; i++) {
        const char *sym = ccApiSymbols[i];
        int off = -1;
        if (strncmp(sym, prefix, plen) == 0) off = 0;
        else if (strncmp(sym, "playdate.", 9) == 0 &&
                 strncmp(sym + 9, prefix, plen) == 0) off = 9;
        else if (!dotted) {
            const char *last = strrchr(sym, '.');
            if (last && strncmp(last + 1, prefix, plen) == 0)
                off = (int)(last + 1 - sym);
        }
        if (off < 0 || (int)strlen(sym + off) <= plen) continue;

        CcMatch m = { sym, off };
        if (e->matchCount < 8) {
            e->matches[e->matchCount++] = m;
        } else {
            int worst = 0;
            for (int j = 1; j < 8; j++)
                if (strlen(e->matches[j].sym) > strlen(e->matches[worst].sym)) worst = j;
            if (strlen(sym) < strlen(e->matches[worst].sym)) e->matches[worst] = m;
        }
    }
    // order the popup shortest-first
    for (int i = 1; i < e->matchCount; i++)
        for (int j = i; j > 0 && strlen(e->matches[j].sym) < strlen(e->matches[j-1].sym); j--) {
            CcMatch t = e->matches[j];
            e->matches[j] = e->matches[j-1];
            e->matches[j-1] = t;
        }
    if (e->matchCount > 0) {
        e->completing = true;
        e->matchSel = 0;
        e->prefixLen = plen;
    }
}

void cc_complete_accept(CcEditor *e)
{
    if (!e->completing || e->matchCount == 0) return;
    CcMatch *m = &e->matches[e->matchSel];
    const char *rest = m->sym + m->off + e->prefixLen;
    if (*rest) cc_buf_insert(&e->buf, rest);
    cc_complete_close(e);
}

void cc_complete_draw(CcEditor *e, Rectangle r, Vector2 cursorPx, float rowH)
{
    if (!e->completing || e->matchCount == 0) return;

    float w = 0;
    for (int i = 0; i < e->matchCount; i++) {
        float sw = MeasureTextEx(app.font, e->matches[i].sym, 16, 0).x;
        if (sw > w) w = sw;
    }
    w += 24;
    if (w > 460) w = 460;
    float h = e->matchCount * 24 + 4;
    float px = cursorPx.x;
    float py = cursorPx.y + rowH + 2;
    if (px + w > r.x + r.width) px = r.x + r.width - w;
    if (py + h > r.y + r.height) py = cursorPx.y - h - 2;   // flip above

    DrawRectangle((int)px + 3, (int)py + 3, (int)w, (int)h, (Color){ 0, 0, 0, 60 });
    DrawRectangle((int)px, (int)py, (int)w, (int)h, CC_PAPER);
    DrawRectangleLines((int)px, (int)py, (int)w, (int)h, CC_INK);

    for (int i = 0; i < e->matchCount; i++) {
        float iy = py + 2 + i * 24;
        if (i == e->matchSel)
            DrawRectangle((int)px + 2, (int)iy, (int)w - 4, 24, CC_YELLOW);
        DrawTextEx(app.font, e->matches[i].sym,
                   (Vector2){ px + 10, iy + 3 }, 16, 0, CC_INK);
    }
}
