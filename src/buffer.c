// buffer.c — editable line-based text buffer with undo/redo (no raylib deps)
#include "buffer.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

// UTF-8: byte length of the sequence a lead byte starts, and continuation test
static int utf8_len(unsigned char c)
{
    if (c < 0x80) return 1;
    if ((c >> 5) == 0x6) return 2;
    if ((c >> 4) == 0xE) return 3;
    if ((c >> 3) == 0x1E) return 4;
    return 1;
}
static bool utf8_cont(unsigned char c) { return (c & 0xC0) == 0x80; }

static void line_reserve(CcLine *l, int cap)
{
    if (l->cap >= cap) return;
    int c = l->cap ? l->cap : 32;
    while (c < cap) c *= 2;
    l->s = realloc(l->s, c);
    l->cap = c;
}

static void lines_reserve(CcBuffer *b, int count)
{
    if (b->lineCap >= count) return;
    int c = b->lineCap ? b->lineCap : 64;
    while (c < count) c *= 2;
    b->lines = realloc(b->lines, c * sizeof(CcLine));
    b->lineCap = c;
}

static void line_set(CcLine *l, const char *s, int len)
{
    line_reserve(l, len + 1);
    memcpy(l->s, s, len);
    l->s[len] = '\0';
    l->len = len;
}

void cc_buf_init(CcBuffer *b)
{
    memset(b, 0, sizeof *b);
    lines_reserve(b, 1);
    b->lines[0] = (CcLine){ 0 };
    line_set(&b->lines[0], "", 0);
    b->lineCount = 1;
}

void cc_buf_free(CcBuffer *b)
{
    for (int i = 0; i < b->lineCount; i++) free(b->lines[i].s);
    free(b->lines);
    for (int i = 0; i < b->editCount; i++) free(b->edits[i].text);
    free(b->edits);
    memset(b, 0, sizeof *b);
}

bool cc_buf_load(CcBuffer *b, const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 0 || sz > 8 * 1024 * 1024) { fclose(f); return false; }
    char *data = malloc((size_t)sz + 1);
    size_t got = fread(data, 1, (size_t)sz, f);
    data[got] = '\0';
    fclose(f);
    if (memchr(data, '\0', got)) { free(data); return false; }   // binary

    cc_buf_free(b);
    strncpy(b->path, path, sizeof b->path - 1);

    int n = 1;
    for (size_t i = 0; i < got; i++) if (data[i] == '\n') n++;
    lines_reserve(b, n);
    b->lineCount = 0;
    char *p = data;
    for (;;) {
        char *nl = strchr(p, '\n');
        int len = nl ? (int)(nl - p) : (int)strlen(p);
        while (len > 0 && p[len-1] == '\r') len--;
        b->lines[b->lineCount] = (CcLine){ 0 };
        line_set(&b->lines[b->lineCount], p, len);
        b->lineCount++;
        if (!nl) break;
        p = nl + 1;
    }
    free(data);
    return true;
}

bool cc_buf_save(CcBuffer *b)
{
    if (!b->path[0]) return false;
    FILE *f = fopen(b->path, "wb");
    if (!f) return false;
    for (int i = 0; i < b->lineCount; i++) {
        fwrite(b->lines[i].s, 1, b->lines[i].len, f);
        if (i + 1 < b->lineCount) fputc('\n', f);
    }
    fclose(f);
    b->dirty = false;
    b->savedPos = b->editPos;
    return true;
}

static void mark_edit(CcBuffer *b) { b->dirty = true; b->version++; }

// --- selection ---------------------------------------------------------------

bool cc_buf_has_sel(const CcBuffer *b) { return b->ax != b->cx || b->ay != b->cy; }

void cc_buf_sel_range(const CcBuffer *b, int *y0, int *x0, int *y1, int *x1)
{
    if (b->ay < b->cy || (b->ay == b->cy && b->ax <= b->cx)) {
        *y0 = b->ay; *x0 = b->ax; *y1 = b->cy; *x1 = b->cx;
    } else {
        *y0 = b->cy; *x0 = b->cx; *y1 = b->ay; *x1 = b->ax;
    }
}

static char *range_text(const CcBuffer *b, int y0, int x0, int y1, int x1)
{
    size_t total = 0;
    for (int y = y0; y <= y1; y++) {
        int s = (y == y0) ? x0 : 0;
        int e = (y == y1) ? x1 : b->lines[y].len;
        total += (size_t)(e - s) + 1;
    }
    char *out = malloc(total + 1);
    size_t o = 0;
    for (int y = y0; y <= y1; y++) {
        int s = (y == y0) ? x0 : 0;
        int e = (y == y1) ? x1 : b->lines[y].len;
        memcpy(out + o, b->lines[y].s + s, (size_t)(e - s));
        o += (size_t)(e - s);
        if (y < y1) out[o++] = '\n';
    }
    out[o] = '\0';
    return out;
}

char *cc_buf_sel_text(const CcBuffer *b)
{
    if (!cc_buf_has_sel(b)) return NULL;
    int y0, x0, y1, x1;
    cc_buf_sel_range(b, &y0, &x0, &y1, &x1);
    return range_text(b, y0, x0, y1, x1);
}

void cc_buf_select_all(CcBuffer *b)
{
    b->ay = 0; b->ax = 0;
    b->cy = b->lineCount - 1;
    b->cx = b->lines[b->cy].len;
}

// --- raw edits (no undo bookkeeping) ------------------------------------------

// insert text at (y,x); sets *ey,*ex to the position just after the insertion
static void raw_insert(CcBuffer *b, int y, int x, const char *text, int *ey, int *ex)
{
    const char *p = text;
    for (;;) {
        const char *nl = strchr(p, '\n');
        int len = nl ? (int)(nl - p) : (int)strlen(p);
        CcLine *l = &b->lines[y];
        if (!nl) {
            line_reserve(l, l->len + len + 1);
            memmove(l->s + x + len, l->s + x, (size_t)(l->len - x) + 1);
            memcpy(l->s + x, p, len);
            l->len += len;
            *ey = y; *ex = x + len;
            return;
        }
        // split the line at x: keep head+chunk here, tail moves to a new line
        lines_reserve(b, b->lineCount + 1);
        memmove(&b->lines[y+1], &b->lines[y],
                (size_t)(b->lineCount - y) * sizeof(CcLine));
        b->lineCount++;
        CcLine *next = &b->lines[y+1];       // original line contents
        CcLine tail = { 0 };
        line_set(&tail, next->s + x, next->len - x);
        CcLine head = { 0 };
        line_set(&head, next->s, x);
        line_reserve(&head, head.len + len + 1);
        memcpy(head.s + head.len, p, len);
        head.len += len;
        head.s[head.len] = '\0';
        free(next->s);
        b->lines[y] = head;
        b->lines[y+1] = tail;
        y++;
        x = 0;
        p = nl + 1;
    }
}

static void raw_delete(CcBuffer *b, int y0, int x0, int y1, int x1)
{
    if (y0 == y1) {
        CcLine *l = &b->lines[y0];
        memmove(l->s + x0, l->s + x1, (size_t)(l->len - x1) + 1);
        l->len -= x1 - x0;
        return;
    }
    CcLine *first = &b->lines[y0];
    CcLine *last = &b->lines[y1];
    line_reserve(first, x0 + (last->len - x1) + 1);
    memcpy(first->s + x0, last->s + x1, (size_t)(last->len - x1) + 1);
    first->len = x0 + (last->len - x1);
    for (int y = y0 + 1; y <= y1; y++) free(b->lines[y].s);
    memmove(&b->lines[y0+1], &b->lines[y1+1],
            (size_t)(b->lineCount - y1 - 1) * sizeof(CcLine));
    b->lineCount -= y1 - y0;
}

// --- undo ----------------------------------------------------------------

void cc_buf_join_next(CcBuffer *b) { b->joinNext = true; }

static void push_edit(CcBuffer *b, int type, int y, int x, char *text, bool chain)
{
    if (b->joinNext) { chain = true; b->joinNext = false; }   // multi-caret grouping
    // drop the redo tail
    for (int i = b->editPos; i < b->editCount; i++) free(b->edits[i].text);
    b->editCount = b->editPos;
    if (b->savedPos > b->editCount) b->savedPos = -1;   // saved state unreachable

    if (b->editCount == b->editCap) {
        b->editCap = b->editCap ? b->editCap * 2 : 64;
        b->edits = realloc(b->edits, b->editCap * sizeof(CcEdit));
    }
    b->edits[b->editCount++] = (CcEdit){ type, y, x, text, (int)strlen(text), chain };
    b->editPos = b->editCount;
}

static void apply_insert(CcBuffer *b, const CcEdit *e)
{
    int ey, ex;
    raw_insert(b, e->y, e->x, e->text, &ey, &ex);
    b->cy = ey; b->cx = ex;
}

static void apply_delete(CcBuffer *b, const CcEdit *e)
{
    int y1 = e->y, x1 = e->x;
    for (const char *p = e->text; *p; p++) {
        if (*p == '\n') { y1++; x1 = 0; }
        else x1++;
    }
    raw_delete(b, e->y, e->x, y1, x1);
    b->cy = e->y; b->cx = e->x;
}

void cc_buf_undo(CcBuffer *b)
{
    while (b->editPos > 0) {
        CcEdit *e = &b->edits[--b->editPos];
        if (e->type == 0) apply_delete(b, e);   // undo insert = delete
        else apply_insert(b, e);                // undo delete = insert
        mark_edit(b);
        if (!e->chain) break;
    }
    b->ax = b->cx; b->ay = b->cy;
    b->dirty = (b->editPos != b->savedPos);
}

void cc_buf_redo(CcBuffer *b)
{
    while (b->editPos < b->editCount) {
        CcEdit *e = &b->edits[b->editPos++];
        if (e->type == 0) apply_insert(b, e);
        else apply_delete(b, e);
        mark_edit(b);
        if (b->editPos >= b->editCount || !b->edits[b->editPos].chain) break;
    }
    b->ax = b->cx; b->ay = b->cy;
    b->dirty = (b->editPos != b->savedPos);
}

// --- editing ops ------------------------------------------------------------

void cc_buf_delete_sel(CcBuffer *b)
{
    if (!cc_buf_has_sel(b)) return;
    int y0, x0, y1, x1;
    cc_buf_sel_range(b, &y0, &x0, &y1, &x1);
    char *text = range_text(b, y0, x0, y1, x1);
    push_edit(b, 1, y0, x0, text, false);
    raw_delete(b, y0, x0, y1, x1);
    b->cy = y0; b->cx = x0;
    b->ay = y0; b->ax = x0;
    mark_edit(b);
}

static void insert_chain(CcBuffer *b, const char *text, bool chain)
{
    push_edit(b, 0, b->cy, b->cx, strdup(text), chain);
    int ey, ex;
    raw_insert(b, b->cy, b->cx, text, &ey, &ex);
    b->cy = ey; b->cx = ex;
    b->ay = ey; b->ax = ex;
    mark_edit(b);
}

void cc_buf_insert(CcBuffer *b, const char *text)
{
    bool had = cc_buf_has_sel(b);
    if (had) cc_buf_delete_sel(b);
    // undo coalescing: a run of single-character typing undoes as one step. We
    // chain this insert to the previous one when it is a contiguous single-char
    // insert on the same line (a cursor move, delete, newline or undo all break
    // the run, since then the previous edit no longer ends exactly at the cursor).
    bool chain = had;
    if (!had && text[0] && !text[1] && text[0] != '\n' &&
        b->editPos == b->editCount && b->editCount > 0) {
        CcEdit *prev = &b->edits[b->editCount - 1];
        if (prev->type == 0 && prev->y == b->cy && prev->x + prev->len == b->cx &&
            prev->len > 0 && prev->text[prev->len - 1] != '\n')
            chain = true;
    }
    insert_chain(b, text, chain);
}

void cc_buf_newline(CcBuffer *b)
{
    bool had = cc_buf_has_sel(b);
    if (had) cc_buf_delete_sel(b);
    // auto-indent: copy leading whitespace of the current line
    CcLine *l = &b->lines[b->cy];
    int ind = 0;
    while (ind < b->cx && ind < l->len && (l->s[ind] == ' ' || l->s[ind] == '\t')) ind++;
    char text[256];
    text[0] = '\n';
    int n = ind < 254 ? ind : 254;
    memcpy(text + 1, l->s, n);
    text[n + 1] = '\0';
    insert_chain(b, text, had);
}

void cc_buf_backspace(CcBuffer *b)
{
    if (cc_buf_has_sel(b)) { cc_buf_delete_sel(b); return; }
    if (b->cx == 0 && b->cy == 0) return;
    int y0, x0;
    if (b->cx > 0) {
        y0 = b->cy; x0 = b->cx - 1;
        while (x0 > 0 && utf8_cont((unsigned char)b->lines[y0].s[x0])) x0--;   // whole codepoint
    } else { y0 = b->cy - 1; x0 = b->lines[y0].len; }
    char *text = range_text(b, y0, x0, b->cy, b->cx);
    push_edit(b, 1, y0, x0, text, false);
    raw_delete(b, y0, x0, b->cy, b->cx);
    b->cy = y0; b->cx = x0;
    b->ay = y0; b->ax = x0;
    mark_edit(b);
}

void cc_buf_delete_key(CcBuffer *b)
{
    if (cc_buf_has_sel(b)) { cc_buf_delete_sel(b); return; }
    CcLine *l = &b->lines[b->cy];
    int y1, x1;
    if (b->cx < l->len) { y1 = b->cy; x1 = b->cx + utf8_len((unsigned char)l->s[b->cx]); }
    else if (b->cy + 1 < b->lineCount) { y1 = b->cy + 1; x1 = 0; }
    else return;
    char *text = range_text(b, b->cy, b->cx, y1, x1);
    push_edit(b, 1, b->cy, b->cx, text, false);
    raw_delete(b, b->cy, b->cx, y1, x1);
    b->ay = b->cy; b->ax = b->cx;
    mark_edit(b);
}

// --- movement ------------------------------------------------------------------

static void after_move(CcBuffer *b, bool sel)
{
    if (!sel) { b->ax = b->cx; b->ay = b->cy; }
}

void cc_buf_set_cursor(CcBuffer *b, int y, int x, bool sel)
{
    b->cy = clampi(y, 0, b->lineCount - 1);
    b->cx = clampi(x, 0, b->lines[b->cy].len);
    b->wantCol = b->cx;
    after_move(b, sel);
}

void cc_buf_move(CcBuffer *b, int dx, int dy, bool sel)
{
    if (dy != 0) {
        b->cy = clampi(b->cy + dy, 0, b->lineCount - 1);
        b->cx = clampi(b->wantCol, 0, b->lines[b->cy].len);
    } else if (dx != 0) {
        if (!sel && cc_buf_has_sel(b)) {
            // collapse selection to its edge
            int y0, x0, y1, x1;
            cc_buf_sel_range(b, &y0, &x0, &y1, &x1);
            if (dx < 0) { b->cy = y0; b->cx = x0; }
            else { b->cy = y1; b->cx = x1; }
        } else {
            // step by whole UTF-8 codepoints, wrapping across lines at the ends
            CcLine *l = &b->lines[b->cy];
            if (dx > 0) {
                if (b->cx >= l->len) {
                    if (b->cy + 1 < b->lineCount) { b->cy++; b->cx = 0; }
                } else {
                    b->cx += utf8_len((unsigned char)l->s[b->cx]);
                    if (b->cx > l->len) b->cx = l->len;
                }
            } else {
                if (b->cx == 0) {
                    if (b->cy > 0) { b->cy--; b->cx = b->lines[b->cy].len; }
                } else {
                    b->cx--;
                    while (b->cx > 0 && utf8_cont((unsigned char)l->s[b->cx])) b->cx--;
                }
            }
        }
        b->wantCol = b->cx;
    }
    after_move(b, sel);
}

static bool is_word(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '_';
}

void cc_buf_move_word(CcBuffer *b, int dir, bool sel)
{
    CcLine *l = &b->lines[b->cy];
    if (dir > 0) {
        if (b->cx >= l->len) { cc_buf_move(b, 1, 0, sel); return; }
        int x = b->cx;
        while (x < l->len && !is_word(l->s[x])) x++;
        while (x < l->len && is_word(l->s[x])) x++;
        b->cx = x;
    } else {
        if (b->cx == 0) { cc_buf_move(b, -1, 0, sel); return; }
        int x = b->cx;
        while (x > 0 && !is_word(l->s[x-1])) x--;
        while (x > 0 && is_word(l->s[x-1])) x--;
        b->cx = x;
    }
    b->wantCol = b->cx;
    after_move(b, sel);
}

void cc_buf_home(CcBuffer *b, bool sel)
{
    // toggle between first non-space and column 0
    CcLine *l = &b->lines[b->cy];
    int ind = 0;
    while (ind < l->len && (l->s[ind] == ' ' || l->s[ind] == '\t')) ind++;
    b->cx = (b->cx == ind) ? 0 : ind;
    b->wantCol = b->cx;
    after_move(b, sel);
}

void cc_buf_end(CcBuffer *b, bool sel)
{
    b->cx = b->lines[b->cy].len;
    b->wantCol = b->cx;
    after_move(b, sel);
}

void cc_buf_doc_start(CcBuffer *b, bool sel) { b->cy = 0; b->cx = 0; b->wantCol = 0; after_move(b, sel); }

void cc_buf_doc_end(CcBuffer *b, bool sel)
{
    b->cy = b->lineCount - 1;
    b->cx = b->lines[b->cy].len;
    b->wantCol = b->cx;
    after_move(b, sel);
}

int cc_buf_word_start(const CcBuffer *b)
{
    const CcLine *l = &b->lines[b->cy];
    int x = b->cx;
    while (x > 0) {
        char c = l->s[x-1];
        if (is_word(c) || c == '.' || c == ':') x--;
        else break;
    }
    return x;
}
