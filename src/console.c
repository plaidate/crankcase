// console.c — thread-safe scrolling log pane (inverted: ink background, paper text)
#include "crankcase.h"
#include "raygui.h"
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static pthread_mutex_t conMx = PTHREAD_MUTEX_INITIALIZER;
static char conLines[CC_CON_LINES][CC_CON_COLS];
static int conCount = 0;        // total lines ever added (ring buffer)
static float conScroll = 0;
static bool conFollow = true;

void cc_console_log(const char *fmt, ...)
{
    char buf[CC_CON_COLS];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);

    // split on newlines so multi-line messages land as separate rows
    pthread_mutex_lock(&conMx);
    char *save = NULL;
    for (char *tok = strtok_r(buf, "\n", &save); tok; tok = strtok_r(NULL, "\n", &save)) {
        size_t len = strlen(tok);
        while (len && (tok[len-1] == '\r')) tok[--len] = '\0';
        strncpy(conLines[conCount % CC_CON_LINES], tok, CC_CON_COLS - 1);
        conLines[conCount % CC_CON_LINES][CC_CON_COLS - 1] = '\0';
        conCount++;
    }
    pthread_mutex_unlock(&conMx);
}

void cc_console_clear(void)
{
    pthread_mutex_lock(&conMx);
    conCount = 0;
    conScroll = 0;
    conFollow = true;
    pthread_mutex_unlock(&conMx);
}

void cc_console_draw(Rectangle r)
{
    const float rowH = 20;
    const float pad = 8;

    DrawRectangleRec(r, CC_INK);

    pthread_mutex_lock(&conMx);
    int total = (conCount < CC_CON_LINES) ? conCount : CC_CON_LINES;
    int first = (conCount < CC_CON_LINES) ? 0 : conCount - CC_CON_LINES;

    Rectangle body = { r.x, r.y + 4, r.width, r.height - 8 };
    float maxScroll = total * rowH - body.height;
    if (maxScroll < 0) maxScroll = 0;

    if (CheckCollisionPointRec(GetMousePosition(), r)) {
        float wheel = GetMouseWheelMove();
        if (wheel != 0) {
            conScroll -= wheel * rowH * 3;
            conFollow = false;
        }
    }
    if (conFollow) conScroll = maxScroll;
    if (conScroll < 0) conScroll = 0;
    if (conScroll > maxScroll) conScroll = maxScroll;
    if (conScroll >= maxScroll - 0.5f) conFollow = true;

    BeginScissorMode((int)body.x, (int)body.y, (int)body.width, (int)body.height);
    int firstVis = (int)(conScroll / rowH);
    for (int i = firstVis; i < total; i++) {
        float y = body.y + i * rowH - conScroll;
        if (y > body.y + body.height) break;
        const char *line = conLines[(first + i) % CC_CON_LINES];
        Color col = CC_PAPER;
        if (strstr(line, "error") || strstr(line, "Error") ||
            strstr(line, "FAILED") || strstr(line, "failed"))
            col = CC_YELLOW;
        DrawTextEx(app.font, line, (Vector2){ body.x + pad, y }, 18, 0, col);
    }
    EndScissorMode();
    pthread_mutex_unlock(&conMx);

    // scrollbar
    if (maxScroll > 0) {
        float frac = body.height / (total * rowH);
        float barH = body.height * frac;
        if (barH < 20) barH = 20;
        float barY = body.y + (conScroll / maxScroll) * (body.height - barH);
        DrawRectangle((int)(r.x + r.width - 6), (int)barY, 4, (int)barH, CC_INK_SOFT);
    }
}
