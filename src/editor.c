// editor.c — code editor widget: rendering, keyboard/mouse input, clipboard
#include "crankcase.h"
#include "editor.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define ED_FONT 18
#define ED_ROWH 22
#define ED_TABW 4
#define ED_GUTTER 64

// syntax palette (LCD theme compatible)
#define COL_CODE    CC_INK
#define COL_KEYWORD (Color){ 0x00, 0x00, 0x00, 0xFF }
#define COL_STRING  (Color){ 0x6E, 0x51, 0x00, 0xFF }
#define COL_COMMENT (Color){ 0x86, 0x82, 0x78, 0xFF }
#define COL_NUMBER  (Color){ 0x1E, 0x46, 0x5A, 0xFF }

static float ed_charw(void)
{
    static float w = 0;
    if (w == 0) w = MeasureTextEx(app.font, "M", ED_FONT, 0).x;
    return w;
}

// byte length of the UTF-8 sequence a lead byte begins (visual columns count
// one per codepoint; storage stays raw bytes, drawn by DrawTextEx directly)
static int ed_utf8_len(unsigned char c)
{
    if (c < 0x80) return 1;
    if ((c >> 5) == 0x6) return 2;
    if ((c >> 4) == 0xE) return 3;
    if ((c >> 3) == 0x1E) return 4;
    return 1;
}

// --- byte col <-> visual col (tab expansion) --------------------------------

static int vis_col(const CcLine *l, int x)
{
    int v = 0, i = 0;
    while (i < x && i < l->len) {
        if (l->s[i] == '\t') { v = (v / ED_TABW + 1) * ED_TABW; i++; }
        else { v++; i += ed_utf8_len((unsigned char)l->s[i]); }
    }
    return v;
}

static int col_from_vis(const CcLine *l, int vx)
{
    int v = 0, i = 0;
    while (i < l->len) {
        int step = (l->s[i] == '\t') ? 1 : ed_utf8_len((unsigned char)l->s[i]);
        int nv = (l->s[i] == '\t') ? (v / ED_TABW + 1) * ED_TABW : v + 1;
        if (nv > vx) return (vx - v <= nv - vx) ? i : i + step;
        v = nv;
        i += step;
    }
    return l->len;
}

// expand a byte range of the line into buf with tabs as spaces; multibyte
// codepoints are copied through verbatim (DrawTextEx renders UTF-8); returns length
static int expand_range(const CcLine *l, int x0, int x1, char *buf, int cap)
{
    int v = vis_col(l, x0), o = 0;
    int i = x0;
    while (i < x1 && i < l->len && o + ED_TABW + 4 < cap) {
        if (l->s[i] == '\t') {
            int nv = (v / ED_TABW + 1) * ED_TABW;
            while (v < nv) { buf[o++] = ' '; v++; }
            i++;
        } else {
            int n = ed_utf8_len((unsigned char)l->s[i]);
            for (int k = 0; k < n && i < l->len; k++) buf[o++] = l->s[i++];
            v++;
        }
    }
    buf[o] = '\0';
    return o;
}

// --- lex state cache ----------------------------------------------------------

static void relex(CcEditor *e)
{
    if (e->lexVersion == e->buf.version && e->lexStates) return;
    if (e->lexCap < e->buf.lineCount + 1) {
        e->lexCap = e->buf.lineCount + 256;
        e->lexStates = realloc(e->lexStates, e->lexCap * sizeof(int));
    }
    int state = 0;
    CcTok toks[64];
    for (int y = 0; y < e->buf.lineCount; y++) {
        e->lexStates[y] = state;
        cc_lex_line(e->buf.lines[y].s, e->buf.lines[y].len, e->lang, state,
                    toks, 64, &state);
    }
    e->lexStates[e->buf.lineCount] = state;
    e->lexVersion = e->buf.version;
}

// --- lifecycle -----------------------------------------------------------------

// serialize the buffer to a newline-joined string (caller frees) — for the LSP
static char *ed_text(CcBuffer *b)
{
    size_t total = 1;
    for (int i = 0; i < b->lineCount; i++) total += (size_t)b->lines[i].len + 1;
    char *out = malloc(total);
    size_t o = 0;
    for (int i = 0; i < b->lineCount; i++) {
        memcpy(out + o, b->lines[i].s, (size_t)b->lines[i].len);
        o += (size_t)b->lines[i].len;
        if (i + 1 < b->lineCount) out[o++] = '\n';
    }
    out[o] = '\0';
    return out;
}

void cc_editor_open(CcEditor *e, const char *path)
{
    memset(e, 0, sizeof *e);
    cc_buf_init(&e->buf);
    if (!cc_buf_load(&e->buf, path)) {
        cc_buf_init(&e->buf);
        strncpy(e->buf.path, path, sizeof e->buf.path - 1);
    }
    e->lang = cc_lang_for_path(path);
    e->lexVersion = -1;

    const char *dot = strrchr(path, '.');
    if (dot && strcmp(dot, ".lua") == 0 && app.project.open) {
        cc_lsp_start(app.project.root);           // idempotent
        char *t = ed_text(&e->buf);
        cc_lsp_sync(path, t, true);
        free(t);
    }
}

void cc_editor_free(CcEditor *e)
{
    cc_buf_free(&e->buf);
    free(e->lexStates);
    memset(e, 0, sizeof *e);
}

void cc_editor_goto(CcEditor *e, int line)
{
    int ly = line < 1 ? 0 : line - 1;
    if (ly >= e->buf.lineCount) ly = e->buf.lineCount - 1;
    cc_buf_set_cursor(&e->buf, ly, 0, false);
    float top = (ly - 6) * (float)ED_ROWH;   // leave a few lines of context above
    e->scrollY = top < 0 ? 0 : top;
    e->scrollX = 0;
    e->lastInput = GetTime();
}

static bool ed_ident(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '_';
}

// forward decls for the multi-cursor demo (helpers are defined lower down)
static void caret_add(CcEditor *e, int y, int x, int ay, int ax);
static void carets_apply(CcEditor *e, int kind, const char *s);

void cc_editor_multi_demo(CcEditor *e)   // autopilot: place 3 carets and type at all
{
    if (e->buf.lineCount < 3) return;
    cc_buf_set_cursor(&e->buf, 0, 0, false);
    e->nCaret = 0;
    caret_add(e, 1, 0, 1, 0);
    caret_add(e, 2, 0, 2, 0);
    carets_apply(e, 0, ">> ");
}

// the identifier the cursor sits within (for go-to-definition)
static void word_under_cursor(const CcBuffer *b, char *out, int cap)
{
    const CcLine *l = &b->lines[b->cy];
    int s = b->cx, e = b->cx;
    while (s > 0 && ed_ident(l->s[s - 1])) s--;
    while (e < l->len && ed_ident(l->s[e])) e++;
    int n = e - s;
    if (n > cap - 1) n = cap - 1;
    if (n < 0) n = 0;
    memcpy(out, l->s + s, (size_t)n);
    out[n] = '\0';
}

// --- input -------------------------------------------------------------------

static bool key_go(int key) { return IsKeyPressed(key) || IsKeyPressedRepeat(key); }

// --- multi-cursor -----------------------------------------------------------
#define MAXCARET 64
typedef struct { int y, x, ay, ax; } Caret;

static int caret_desc(const void *a, const void *b)   // bottom-right first
{
    const Caret *p = a, *q = b;
    return (p->y != q->y) ? q->y - p->y : q->x - p->x;
}

static void carets_clear(CcEditor *e) { e->nCaret = 0; }

static void caret_add(CcEditor *e, int y, int x, int ay, int ax)
{
    if (e->nCaret >= MAXCARET) return;
    if (y == e->buf.cy && x == e->buf.cx) return;
    for (int i = 0; i < e->nCaret; i++)
        if (e->caretY[i] == y && e->caretX[i] == x) return;
    e->caretY[e->nCaret] = y;  e->caretX[e->nCaret] = x;
    e->caretAY[e->nCaret] = ay; e->caretAX[e->nCaret] = ax;
    e->nCaret++;
}

// apply a same-line text op at every caret, shifting siblings and grouping the
// lot into one undo. kind: 0 insert s, 1 backspace, 2 delete-forward.
static void carets_apply(CcEditor *e, int kind, const char *s)
{
    CcBuffer *b = &e->buf;
    Caret cs[MAXCARET + 1];
    int n = 0;
    cs[n++] = (Caret){ b->cy, b->cx, b->ay, b->ax };
    for (int i = 0; i < e->nCaret; i++)
        cs[n++] = (Caret){ e->caretY[i], e->caretX[i], e->caretAY[i], e->caretAX[i] };
    qsort(cs, n, sizeof(Caret), caret_desc);

    for (int i = 0; i < n; i++) {
        int line = cs[i].y;
        b->cy = cs[i].y; b->cx = cs[i].x; b->ay = cs[i].ay; b->ax = cs[i].ax;
        bool hadSel = (b->ax != b->cx || b->ay != b->cy);
        int editCol = b->cx;
        if (kind == 0 && hadSel && b->ay == b->cy) editCol = b->ax < b->cx ? b->ax : b->cx;
        else if (kind == 1) editCol = b->cx - 1;
        int preLen = b->lines[line].len;

        if (i > 0) cc_buf_join_next(b);
        if (kind == 0) cc_buf_insert(b, s);
        else if (kind == 1) cc_buf_backspace(b);
        else cc_buf_delete_key(b);

        bool sameLine = (b->cy == line);
        int delta = sameLine ? b->lines[line].len - preLen : 0;
        cs[i].y = b->cy; cs[i].x = b->cx; cs[i].ay = b->cy; cs[i].ax = b->cx;
        if (sameLine && delta) {
            for (int j = 0; j < n; j++) {
                if (j == i) continue;
                if (cs[j].y  == line && cs[j].x  > editCol) { cs[j].x  += delta; if (cs[j].x  < 0) cs[j].x  = 0; }
                if (cs[j].ay == line && cs[j].ax > editCol) { cs[j].ax += delta; if (cs[j].ax < 0) cs[j].ax = 0; }
            }
        }
    }
    b->cy = cs[n-1].y; b->cx = cs[n-1].x; b->ay = cs[n-1].ay; b->ax = cs[n-1].ax;
    e->nCaret = 0;
    for (int i = 0; i < n - 1; i++) caret_add(e, cs[i].y, cs[i].x, cs[i].ay, cs[i].ax);
}

static void carets_move(CcEditor *e, int dx, int dy, bool sel)
{
    CcBuffer *b = &e->buf;
    for (int i = 0; i < e->nCaret; i++) {
        int y = e->caretY[i], x = e->caretX[i];
        if (dy) {
            y += dy;
            if (y < 0) y = 0;
            if (y >= b->lineCount) y = b->lineCount - 1;
            if (x > b->lines[y].len) x = b->lines[y].len;
        } else if (dx > 0) {
            if (x < b->lines[y].len) x += ed_utf8_len((unsigned char)b->lines[y].s[x]);
        } else if (dx < 0) {
            if (x > 0) { x--; while (x > 0 && ((unsigned char)b->lines[y].s[x] & 0xC0) == 0x80) x--; }
        }
        e->caretY[i] = y; e->caretX[i] = x;
        if (!sel) { e->caretAY[i] = y; e->caretAX[i] = x; }
    }
}

// cmd+D: first press selects the word under the cursor; each subsequent press
// adds the next occurrence of that word as a new selected caret (single-line).
static void multi_select_next(CcEditor *e)
{
    CcBuffer *b = &e->buf;
    if (b->ax == b->cx && b->ay == b->cy && e->nCaret == 0) {
        const CcLine *l = &b->lines[b->cy];
        int s = b->cx, en = b->cx;
        while (s > 0 && ed_ident(l->s[s - 1])) s--;
        while (en < l->len && ed_ident(l->s[en])) en++;
        if (en > s) { b->ay = b->cy; b->ax = s; b->cx = en; }
        return;
    }
    if (b->ay != b->cy) return;
    int s = b->ax < b->cx ? b->ax : b->cx, en = b->ax < b->cx ? b->cx : b->ax;
    int wl = en - s;
    char word[128];
    if (wl <= 0 || wl >= (int)sizeof word) return;
    memcpy(word, b->lines[b->cy].s + s, (size_t)wl);
    word[wl] = '\0';
    int fromY = b->cy, fromX = en;
    for (int i = 0; i < e->nCaret; i++)
        if (e->caretY[i] > fromY || (e->caretY[i] == fromY && e->caretX[i] > fromX)) {
            fromY = e->caretY[i]; fromX = e->caretX[i];
        }
    for (int y = fromY; y < b->lineCount; y++) {
        int startx = (y == fromY) ? fromX : 0;
        for (int x = startx; x + wl <= b->lines[y].len; x++)
            if (memcmp(b->lines[y].s + x, word, (size_t)wl) == 0) { caret_add(e, y, x + wl, y, x); return; }
    }
    for (int y = 0; y <= b->cy; y++) {          // wrap to the top
        int endx = (y == b->cy) ? s : b->lines[y].len;
        for (int x = 0; x + wl <= endx; x++)
            if (memcmp(b->lines[y].s + x, word, (size_t)wl) == 0) { caret_add(e, y, x + wl, y, x); return; }
    }
}

// visual x (px, relative to the text origin) of a byte column on a line
static float col_px(const CcLine *l, int x) { return vis_col(l, x) * ed_charw(); }

static void ensure_visible(CcEditor *e, Rectangle r)
{
    float top = e->buf.cy * ED_ROWH;
    if (top < e->scrollY) e->scrollY = top;
    if (top + ED_ROWH > e->scrollY + r.height) e->scrollY = top + ED_ROWH - r.height;
    if (e->scrollY < 0) e->scrollY = 0;

    // horizontal: keep the cursor column inside the text viewport
    float cw = ed_charw();
    float curX = col_px(&e->buf.lines[e->buf.cy], e->buf.cx);
    float viewW = r.width - ED_GUTTER - 24;
    if (curX < e->scrollX) e->scrollX = curX;
    if (curX + cw > e->scrollX + viewW) e->scrollX = curX + cw - viewW;
    if (e->scrollX < 0) e->scrollX = 0;
}

// find next occurrence of e->findBuf from the cursor; selects it. wraps.
static bool find_next(CcEditor *e)
{
    CcBuffer *b = &e->buf;
    size_t flen = strlen(e->findBuf);
    if (flen == 0) return false;
    int y = b->cy, x = b->cx;
    for (int pass = 0; pass <= b->lineCount; pass++) {
        if (y >= b->lineCount) { y = 0; x = 0; }
        const CcLine *l = &b->lines[y];
        if (x <= l->len) {
            const char *hit = (x < l->len) ? strstr(l->s + x, e->findBuf) : NULL;
            if (hit) {
                int col = (int)(hit - l->s);
                cc_buf_set_cursor(b, y, col, false);
                cc_buf_set_cursor(b, y, col + (int)flen, true);
                return true;
            }
        }
        y++;
        x = 0;
    }
    return false;
}

static int replace_all(CcEditor *e)
{
    CcBuffer *b = &e->buf;
    if (!e->findBuf[0]) return 0;
    cc_buf_doc_start(b, false);
    int n = 0;
    while (find_next(e)) {
        cc_buf_insert(b, e->replBuf);
        n++;
        if (n > 100000) break;
    }
    return n;
}

static void handle_input(CcEditor *e, Rectangle r)
{
    if (cc_newdoc_active() || cc_search_active()) return;   // a modal owns input
    CcBuffer *b = &e->buf;
    bool super = IsKeyDown(KEY_LEFT_SUPER) || IsKeyDown(KEY_RIGHT_SUPER);
    bool shift = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
    bool alt   = IsKeyDown(KEY_LEFT_ALT) || IsKeyDown(KEY_RIGHT_ALT);
    bool edited = false, moved = false;

    // cmd+shift+F opens project-wide find (checked before the in-file find bar)
    if (super && shift && IsKeyPressed(KEY_F)) { cc_search_open(); return; }

    // find/replace bar owns the keyboard while open
    if (super && IsKeyPressed(KEY_F)) {
        e->findOpen = true;
        e->findField = 0;
        char *sel = cc_buf_sel_text(b);
        if (sel) {
            if (!strchr(sel, '\n')) {
                strncpy(e->findBuf, sel, sizeof e->findBuf - 1);
                e->findBuf[sizeof e->findBuf - 1] = '\0';
            }
            free(sel);
        }
        return;
    }
    if (e->findOpen) {
        char *field = e->findField ? e->replBuf : e->findBuf;
        size_t cap = e->findField ? sizeof e->replBuf : sizeof e->findBuf;
        int ch;
        while ((ch = GetCharPressed()) != 0) {
            size_t len = strlen(field);
            if (ch >= 32 && ch < 127 && len + 1 < cap) {
                field[len] = (char)ch;
                field[len + 1] = '\0';
            }
        }
        if (key_go(KEY_BACKSPACE)) {
            size_t len = strlen(field);
            if (len) field[len - 1] = '\0';
        }
        if (IsKeyPressed(KEY_TAB)) e->findField = !e->findField;
        if (IsKeyPressed(KEY_ESCAPE)) e->findOpen = false;
        if (key_go(KEY_ENTER)) {
            if (super) {                      // cmd+enter: replace current + next
                char *sel = cc_buf_sel_text(b);
                if (sel && strcmp(sel, e->findBuf) == 0) cc_buf_insert(b, e->replBuf);
                free(sel);
            }
            if (!find_next(e)) cc_console_log("not found: %s", e->findBuf);
        }
        // mouse still handled below for scroll/click, but no buffer typing
    }

    // typed characters (GLFW suppresses these while cmd is held)
    if (!super && !e->findOpen) {
        int ch;
        while ((ch = GetCharPressed()) != 0) {
            if (ch >= 32 && ch != 127) {          // any Unicode codepoint, not DEL
                int n = 0;
                const char *u = CodepointToUTF8(ch, &n);
                char s[8];
                if (n > 0 && n < (int)sizeof s) {
                    memcpy(s, u, (size_t)n);
                    s[n] = '\0';
                    if (e->nCaret) carets_apply(e, 0, s); else cc_buf_insert(b, s);
                    edited = true;
                }
            }
        }
    }

    if (!e->findOpen && (key_go(KEY_ENTER) || key_go(KEY_KP_ENTER))) {
        if (e->completing) cc_complete_accept(e);
        else { carets_clear(e); cc_buf_newline(b); }   // newline collapses multi-cursor
        edited = true;
    }
    if (!e->findOpen && key_go(KEY_TAB)) {
        if (e->completing) cc_complete_accept(e);
        else if (e->nCaret) carets_apply(e, 0, "\t");
        else cc_buf_insert(b, "\t");
        edited = true;
    }
    if (!e->findOpen && key_go(KEY_BACKSPACE)) {
        if (e->nCaret) carets_apply(e, 1, NULL); else cc_buf_backspace(b);
        edited = true;
    }
    if (!e->findOpen && key_go(KEY_DELETE)) {
        if (e->nCaret) carets_apply(e, 2, NULL); else cc_buf_delete_key(b);
        edited = true;
    }

    if (key_go(KEY_UP)) {
        // while the popup is open Up/Down navigate it and must NOT set moved,
        // or the moved-branch below would close the popup the same frame
        if (e->completing) { e->matchSel = (e->matchSel + e->matchCount - 1) % e->matchCount; }
        else {
            if (super) { cc_buf_doc_start(b, shift); carets_clear(e); }
            else { cc_buf_move(b, 0, -1, shift); if (e->nCaret) carets_move(e, 0, -1, shift); }
            moved = true;
        }
    }
    if (key_go(KEY_DOWN)) {
        if (e->completing) { e->matchSel = (e->matchSel + 1) % e->matchCount; }
        else {
            if (super) { cc_buf_doc_end(b, shift); carets_clear(e); }
            else { cc_buf_move(b, 0, 1, shift); if (e->nCaret) carets_move(e, 0, 1, shift); }
            moved = true;
        }
    }
    if (key_go(KEY_LEFT)) {
        if (super) { cc_buf_home(b, shift); carets_clear(e); }
        else if (alt) { cc_buf_move_word(b, -1, shift); carets_clear(e); }
        else { cc_buf_move(b, -1, 0, shift); if (e->nCaret) carets_move(e, -1, 0, shift); }
        moved = true;
    }
    if (key_go(KEY_RIGHT)) {
        if (super) { cc_buf_end(b, shift); carets_clear(e); }
        else if (alt) { cc_buf_move_word(b, 1, shift); carets_clear(e); }
        else { cc_buf_move(b, 1, 0, shift); if (e->nCaret) carets_move(e, 1, 0, shift); }
        moved = true;
    }
    int pageRows = (int)(r.height / ED_ROWH) - 2;
    if (key_go(KEY_PAGE_UP))   { cc_buf_move(b, 0, -pageRows, shift); carets_clear(e); moved = true; }
    if (key_go(KEY_PAGE_DOWN)) { cc_buf_move(b, 0, pageRows, shift); carets_clear(e); moved = true; }
    if (key_go(KEY_HOME)) { cc_buf_home(b, shift); carets_clear(e); moved = true; }
    if (key_go(KEY_END))  { cc_buf_end(b, shift); carets_clear(e); moved = true; }
    if (IsKeyPressed(KEY_ESCAPE)) { if (e->nCaret) carets_clear(e); cc_complete_close(e); }

    if (super) {
        if (IsKeyPressed(KEY_A)) { cc_buf_select_all(b); carets_clear(e); moved = true; }
        if (IsKeyPressed(KEY_D)) { multi_select_next(e); moved = true; }   // add next match
        if (IsKeyPressed(KEY_C)) {
            char *t = cc_buf_sel_text(b);
            if (t) { SetClipboardText(t); free(t); }
        }
        if (IsKeyPressed(KEY_X)) {
            char *t = cc_buf_sel_text(b);
            if (t) { SetClipboardText(t); free(t); cc_buf_delete_sel(b); edited = true; }
        }
        if (IsKeyPressed(KEY_V)) {
            const char *t = GetClipboardText();
            if (t && t[0]) { carets_clear(e); cc_buf_insert(b, t); edited = true; }
        }
        if (IsKeyPressed(KEY_Z)) {
            carets_clear(e);
            if (shift) cc_buf_redo(b); else cc_buf_undo(b);
            edited = true;
        }
        if (IsKeyPressed(KEY_S)) {
            if (cc_buf_save(b)) {
                cc_console_log("saved %s", b->path);
                char *t = ed_text(b);              // refresh LSP diagnostics
                cc_lsp_sync(b->path, t, false);
                free(t);
            } else cc_console_log("save FAILED: %s", b->path);
        }
        if (IsKeyPressed(KEY_G)) {          // go to definition of the word under the cursor
            char w[128];
            word_under_cursor(b, w, sizeof w);
            char file[CC_PATH_MAX];
            int line;
            if (w[0] && cc_search_definition(w, file, sizeof file, &line)) {
                cc_goto(file, line);        // may reallocate docs — stop touching b
                return;
            }
            cc_console_log("no definition: %s", w[0] ? w : "(no word under cursor)");
        }
    }

    // mouse
    Vector2 m = GetMousePosition();
    Rectangle text = { r.x + ED_GUTTER, r.y, r.width - ED_GUTTER, r.height };
    if (CheckCollisionPointRec(m, r)) {
        Vector2 wv = GetMouseWheelMoveV();
        if (shift) e->scrollX -= wv.y * ed_charw() * 3;   // shift+wheel = horizontal
        else {
            e->scrollY -= wv.y * ED_ROWH * 3;
            e->scrollX -= wv.x * ed_charw() * 3;          // trackpad horizontal swipe
        }
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            int y = (int)((m.y - r.y + e->scrollY) / ED_ROWH);
            y = y < 0 ? 0 : (y >= b->lineCount ? b->lineCount - 1 : y);
            int vx = (int)roundf((m.x - text.x - 10 + e->scrollX) / ed_charw());
            int col = col_from_vis(&b->lines[y], vx < 0 ? 0 : vx);
            if (super) caret_add(e, y, col, y, col);        // cmd+click adds a caret
            else { carets_clear(e); cc_buf_set_cursor(b, y, col, shift); }
            moved = true;
        }
    }
    if (IsMouseButtonDown(MOUSE_BUTTON_LEFT) && !IsMouseButtonPressed(MOUSE_BUTTON_LEFT) &&
        !super && CheckCollisionPointRec(m, text)) {
        int y = (int)((m.y - r.y + e->scrollY) / ED_ROWH);
        y = y < 0 ? 0 : (y >= b->lineCount ? b->lineCount - 1 : y);
        int vx = (int)roundf((m.x - text.x - 10 + e->scrollX) / ed_charw());
        cc_buf_set_cursor(b, y, col_from_vis(&b->lines[y], vx < 0 ? 0 : vx), true);
    }

    float maxScroll = b->lineCount * ED_ROWH - r.height;
    if (maxScroll < 0) maxScroll = 0;
    if (e->scrollY < 0) e->scrollY = 0;
    if (e->scrollY > maxScroll) e->scrollY = maxScroll;

    // horizontal clamp against the widest currently-visible line
    {
        float cw = ed_charw();
        int firstVis = (int)(e->scrollY / ED_ROWH);
        int lastVis = firstVis + (int)(r.height / ED_ROWH) + 1;
        if (lastVis > b->lineCount) lastVis = b->lineCount;
        int maxVis = 0;
        for (int y = firstVis; y < lastVis && y >= 0; y++) {
            int v = vis_col(&b->lines[y], b->lines[y].len);
            if (v > maxVis) maxVis = v;
        }
        float maxScrollX = maxVis * cw - (r.width - ED_GUTTER - 24);
        if (maxScrollX < 0) maxScrollX = 0;
        if (e->scrollX < 0) e->scrollX = 0;
        if (e->scrollX > maxScrollX) e->scrollX = maxScrollX;
    }

    if (edited) {
        e->lastInput = GetTime();
        ensure_visible(e, r);
        cc_complete_update(e);
    } else if (moved) {
        e->lastInput = GetTime();
        ensure_visible(e, r);
        cc_complete_close(e);
    }
}

// --- drawing ---------------------------------------------------------------------

static void draw_find_bar(CcEditor *e, Rectangle bar)
{
    Vector2 m = GetMousePosition();
    bool click = IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
    DrawRectangleRec(bar, CC_PAPER_HI);
    DrawRectangle((int)bar.x, (int)(bar.y + bar.height - 2), (int)bar.width, 2, CC_INK);

    Rectangle ff = { bar.x + 8, bar.y + 5, 220, 24 };
    Rectangle rf = { ff.x + ff.width + 8, bar.y + 5, 220, 24 };
    for (int i = 0; i < 2; i++) {
        Rectangle fr = i ? rf : ff;
        const char *txt = i ? e->replBuf : e->findBuf;
        bool act = e->findField == i;
        DrawRectangleRec(fr, CC_PAPER);
        DrawRectangleLinesEx(fr, act ? 2 : 1, act ? CC_INK : CC_INK_SOFT);
        DrawTextEx(app.font, txt[0] ? txt : (i ? "replace" : "find"),
                   (Vector2){ fr.x + 6, fr.y + 3 }, 16, 0,
                   txt[0] ? CC_INK : CC_INK_SOFT);
        if (act && fmod(GetTime(), 1.0) < 0.6) {
            float cw2 = MeasureTextEx(app.font, txt, 16, 0).x;
            DrawRectangle((int)(fr.x + 6 + cw2), (int)fr.y + 3, 2, 18, CC_INK);
        }
        if (click && CheckCollisionPointRec(m, fr)) e->findField = i;
    }
    float bx = rf.x + rf.width + 10;
    const char *labels[4] = { "next", "replace", "all", "x" };
    for (int i = 0; i < 4; i++) {
        float bw = MeasureTextEx(app.font, labels[i], 15, 0).x + 18;
        Rectangle br = { bx, bar.y + 5, bw, 24 };
        bool hot = CheckCollisionPointRec(m, br);
        DrawRectangleRec(br, hot ? CC_PAPER : CC_PAPER_HI);
        DrawRectangleLinesEx(br, 2, CC_INK);
        DrawTextEx(app.font, labels[i], (Vector2){ br.x + 9, br.y + 4 }, 15, 0, CC_INK);
        if (hot && click) {
            if (i == 0) {
                if (!find_next(e)) cc_console_log("not found: %s", e->findBuf);
            } else if (i == 1) {
                char *sel = cc_buf_sel_text(&e->buf);
                if (sel && strcmp(sel, e->findBuf) == 0) cc_buf_insert(&e->buf, e->replBuf);
                free(sel);
                find_next(e);
            } else if (i == 2) {
                cc_console_log("replaced %d occurrences", replace_all(e));
            } else {
                e->findOpen = false;
            }
        }
        bx += bw + 6;
    }
}

void cc_editor_draw(CcEditor *e, Rectangle r)
{
    CcBuffer *b = &e->buf;
    Rectangle findBar = { 0 };
    if (e->findOpen) {
        findBar = (Rectangle){ r.x, r.y, r.width, 34 };
        r.y += 34;
        r.height -= 34;
    }
    handle_input(e, r);
    relex(e);

    DrawRectangleRec(r, CC_PAPER);
    DrawRectangle((int)r.x, (int)r.y, ED_GUTTER, (int)r.height, CC_PAPER_HI);
    DrawRectangle((int)(r.x + ED_GUTTER), (int)r.y, 1, (int)r.height, CC_PAPER_LO);

    float cw = ed_charw();
    float textX = r.x + ED_GUTTER + 10 - e->scrollX;   // horizontal scroll offset
    int y0, x0, y1, x1;
    bool sel = cc_buf_has_sel(b);
    if (sel) cc_buf_sel_range(b, &y0, &x0, &y1, &x1);

    char ex[1024];
    CcTok toks[64];
    int firstVis = (int)(e->scrollY / ED_ROWH);
    Vector2 cursorPx = { 0 };

    // LSP diagnostics for this file (0-based lines)
    int diagL[128];
    int nDiag = cc_lsp_diag_lines(b->path, diagL, 128);

    // gutter line numbers — fixed, never horizontally scrolled or clipped by text
    for (int y = firstVis; y < b->lineCount; y++) {
        float py = r.y + y * ED_ROWH - e->scrollY;
        if (py > r.y + r.height) break;
        bool diag = false;
        for (int k = 0; k < nDiag; k++) if (diagL[k] == y) { diag = true; break; }
        if (diag) DrawRectangle((int)r.x + 2, (int)py + ED_ROWH / 2 - 3, 6, 6, CC_YELLOW);
        DrawTextEx(app.font, TextFormat("%4d", y + 1),
                   (Vector2){ r.x + 8, py + 2 }, ED_FONT, 0,
                   y == b->cy ? CC_INK : CC_INK_SOFT);
    }

    // text region — clipped so horizontally-scrolled glyphs never spill the gutter
    BeginScissorMode((int)(r.x + ED_GUTTER + 1), (int)r.y,
                     (int)(r.width - ED_GUTTER - 1), (int)r.height);
    for (int y = firstVis; y < b->lineCount; y++) {
        float py = r.y + y * ED_ROWH - e->scrollY;
        if (py > r.y + r.height) break;
        CcLine *l = &b->lines[y];

        // current-line tint + selection background
        if (y == b->cy && !sel)
            DrawRectangle((int)(r.x + ED_GUTTER + 1), (int)py,
                          (int)(r.width - ED_GUTTER - 1), ED_ROWH, CC_PAPER_HI);
        if (sel && y >= y0 && y <= y1) {
            int sxc = (y == y0) ? vis_col(l, x0) : 0;
            int exc = (y == y1) ? vis_col(l, x1) : vis_col(l, l->len) + 1;
            DrawRectangle((int)(textX + sxc * cw), (int)py,
                          (int)((exc - sxc) * cw), ED_ROWH, CC_YELLOW);
        }

        // tokens: draw whole line in code color, then overlay colored tokens
        expand_range(l, 0, l->len, ex, sizeof ex);
        DrawTextEx(app.font, ex, (Vector2){ textX, py + 2 }, ED_FONT, 0, COL_CODE);
        int st;
        int n = cc_lex_line(l->s, l->len, e->lang, e->lexStates[y], toks, 64, &st);
        for (int t = 0; t < n; t++) {
            Color col = COL_CODE;
            switch (toks[t].kind) {
                case CC_TK_KEYWORD: col = COL_KEYWORD; break;
                case CC_TK_STRING:  col = COL_STRING; break;
                case CC_TK_COMMENT: col = COL_COMMENT; break;
                case CC_TK_NUMBER:  col = COL_NUMBER; break;
            }
            int vs = vis_col(l, toks[t].start);
            char tb[512];
            expand_range(l, toks[t].start, toks[t].start + toks[t].len, tb, sizeof tb);
            // erase the plain text under the token, then draw colored
            Vector2 tp = { textX + vs * cw, py + 2 };
            Color bg = (y == b->cy && !sel) ? CC_PAPER_HI : CC_PAPER;
            if (sel && y >= y0 && y <= y1) {
                int sxc = (y == y0) ? vis_col(l, x0) : 0;
                int exc = (y == y1) ? vis_col(l, x1) : vis_col(l, l->len) + 1;
                if (vs >= sxc && vs < exc) bg = CC_YELLOW;
            }
            DrawRectangle((int)tp.x, (int)py, (int)(MeasureTextEx(app.font, tb, ED_FONT, 0).x), ED_ROWH, bg);
            DrawTextEx(app.font, tb, tp, ED_FONT, 0, col);
        }

        // diagnostic underline
        for (int k = 0; k < nDiag; k++) if (diagL[k] == y) {
            DrawRectangle((int)(r.x + ED_GUTTER + 1), (int)(py + ED_ROWH - 2),
                          (int)(r.width - ED_GUTTER - 1), 1, CC_YELLOW);
            break;
        }

        // cursor
        if (y == b->cy) {
            cursorPx = (Vector2){ textX + vis_col(l, b->cx) * cw, py };
            bool blink = fmod(GetTime() - e->lastInput, 1.0) < 0.6;
            if (blink)
                DrawRectangle((int)cursorPx.x - 1, (int)py + 1, 2, ED_ROWH - 2, CC_INK);
        }
    }
    // extra carets (multi-cursor): outlined selections + solid caret bars
    for (int c = 0; c < e->nCaret; c++) {
        int cyy = e->caretY[c], cxx = e->caretX[c];
        if (cyy < 0 || cyy >= b->lineCount) continue;
        float py = r.y + cyy * ED_ROWH - e->scrollY;
        if (py + ED_ROWH < r.y || py > r.y + r.height) continue;
        CcLine *cl = &b->lines[cyy];
        if (e->caretAY[c] == cyy && e->caretAX[c] != cxx) {
            int a = e->caretAX[c] < cxx ? e->caretAX[c] : cxx;
            int z = e->caretAX[c] < cxx ? cxx : e->caretAX[c];
            float axp = textX + vis_col(cl, a) * cw;
            float zxp = textX + vis_col(cl, z) * cw;
            DrawRectangleLines((int)axp, (int)py + 1, (int)(zxp - axp), ED_ROWH - 2, CC_YELLOW);
        }
        float cxp = textX + vis_col(cl, cxx) * cw;
        DrawRectangle((int)cxp - 1, (int)py + 1, 2, ED_ROWH - 2, CC_INK);
    }
    EndScissorMode();

    if (e->completing) cc_complete_draw(e, r, cursorPx, ED_ROWH);
    if (e->findOpen) draw_find_bar(e, findBar);

    // vertical scrollbar
    float maxScroll = b->lineCount * ED_ROWH - r.height;
    if (maxScroll > 0) {
        float frac = r.height / (b->lineCount * (float)ED_ROWH);
        float barH = r.height * frac < 20 ? 20 : r.height * frac;
        float barY = r.y + (e->scrollY / maxScroll) * (r.height - barH);
        DrawRectangle((int)(r.x + r.width - 8), (int)barY, 4, (int)barH, CC_INK_SOFT);
    }

    // horizontal scrollbar (only when the widest visible line overflows)
    {
        float viewW = r.width - ED_GUTTER - 1;
        int lastVis = firstVis + (int)(r.height / ED_ROWH) + 1;
        if (lastVis > b->lineCount) lastVis = b->lineCount;
        int maxVis = 0;
        for (int y = firstVis; y < lastVis && y >= 0; y++) {
            int v = vis_col(&b->lines[y], b->lines[y].len);
            if (v > maxVis) maxVis = v;
        }
        float contentW = maxVis * cw + 20;
        if (contentW > viewW) {
            float frac = viewW / contentW;
            float barW = viewW * frac < 24 ? 24 : viewW * frac;
            float maxSX = contentW - viewW;
            float barX = (r.x + ED_GUTTER + 1) + (e->scrollX / maxSX) * (viewW - barW);
            DrawRectangle((int)barX, (int)(r.y + r.height - 5), (int)barW, 3, CC_INK_SOFT);
        }
    }
}
