// tmapcore.c — string-grid blocks inside Lua buffers (tile maps / string art)
#include "tmapcore.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool is_ident_char(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '_';
}

// classify a line: 0 = not a grid row; 1 = quoted literal; 2 = identifier row.
// For type 1 sets *q0/*q1 to the byte offsets just inside the quotes.
// For type 2 sets *q0/*q1 to the identifier's byte span.
static int classify_line(const char *s, int len, int *q0, int *q1, int *width,
                         const CcGridScan *scan)
{
    int i = 0;
    while (i < len && (s[i] == ' ' || s[i] == '\t')) i++;
    if (i >= len) return 0;

    if (s[i] == '"') {
        int start = ++i;
        while (i < len && s[i] != '"') {
            if (s[i] == '\\') return 0;         // escapes: not a plain grid row
            i++;
        }
        if (i >= len) return 0;
        int end = i++;
        // allow only `,` and whitespace (or a trailing comment) after the literal
        while (i < len && (s[i] == ',' || s[i] == ' ' || s[i] == '\t')) i++;
        if (i < len && !(s[i] == '-' && i + 1 < len && s[i+1] == '-')) return 0;
        *q0 = start;
        *q1 = end;
        *width = end - start;
        return 1;
    }

    if (is_ident_char(s[i]) && !(s[i] >= '0' && s[i] <= '9')) {
        int start = i;
        while (i < len && is_ident_char(s[i])) i++;
        int end = i;
        while (i < len && (s[i] == ',' || s[i] == ' ' || s[i] == '\t')) i++;
        if (i < len) return 0;
        // must resolve to a known string constant
        for (int c = 0; c < scan->constCount; c++) {
            const CcStrConst *k = &scan->consts[c];
            if ((int)strlen(k->name) == end - start &&
                strncmp(k->name, s + start, end - start) == 0) {
                *q0 = start;
                *q1 = end;
                *width = k->len;
                return 2;
            }
        }
    }
    return 0;
}

static void scan_consts(const CcBuffer *b, CcGridScan *s)
{
    s->constCount = 0;
    for (int y = 0; y < b->lineCount && s->constCount < CC_MAX_CONSTS; y++) {
        const char *ln = b->lines[y].s;
        int len = b->lines[y].len;
        // match: [local] NAME = "STR"  (suffix freeform)
        int i = 0;
        while (i < len && (ln[i] == ' ' || ln[i] == '\t')) i++;
        if (strncmp(ln + i, "local ", 6) == 0) i += 6;
        while (i < len && ln[i] == ' ') i++;
        int n0 = i;
        while (i < len && is_ident_char(ln[i])) i++;
        int n1 = i;
        if (n1 == n0 || n1 - n0 >= 48) continue;
        while (i < len && (ln[i] == ' ' || ln[i] == '\t')) i++;
        if (i >= len || ln[i] != '=') continue;
        i++;
        while (i < len && (ln[i] == ' ' || ln[i] == '\t')) i++;
        if (i >= len || ln[i] != '"') continue;
        int v0 = ++i;
        while (i < len && ln[i] != '"') {
            if (ln[i] == '\\') { v0 = -1; break; }
            i++;
        }
        if (v0 < 0 || i >= len || i - v0 >= CC_GRID_MAXW) continue;
        CcStrConst *k = &s->consts[s->constCount++];
        memcpy(k->name, ln + n0, n1 - n0);
        k->name[n1 - n0] = '\0';
        memcpy(k->value, ln + v0, i - v0);
        k->value[i - v0] = '\0';
        k->len = i - v0;
    }
}

void cc_grid_scan(const CcBuffer *b, CcGridScan *s)
{
    s->count = 0;
    scan_consts(b, s);

    int runStart = -1, runWidth = 0;
    for (int y = 0; y <= b->lineCount; y++) {
        int q0, q1, w = 0, type = 0;
        if (y < b->lineCount)
            type = classify_line(b->lines[y].s, b->lines[y].len, &q0, &q1, &w, s);

        if (type && w >= 8 && w < CC_GRID_MAXW && (runStart < 0 || w == runWidth)) {
            if (runStart < 0) { runStart = y; runWidth = w; }
            continue;
        }
        // run ends (or width changed)
        if (runStart >= 0 && y - runStart >= 4 && s->count < CC_MAX_BLOCKS) {
            s->blocks[s->count++] = (CcGridBlock){ runStart, y - runStart, runWidth };
        }
        runStart = -1;
        if (type && w >= 8 && w < CC_GRID_MAXW) { runStart = y; runWidth = w; }
    }
}

bool cc_grid_row(const CcBuffer *b, const CcGridScan *s, const CcGridBlock *blk,
                 int row, char *out, int cap)
{
    if (row < 0 || row >= blk->nrows) return false;
    int y = blk->line0 + row;
    if (y >= b->lineCount) return false;
    int q0, q1, w;
    int type = classify_line(b->lines[y].s, b->lines[y].len, &q0, &q1, &w, s);
    if (!type || w != blk->width || w + 1 > cap) return false;
    if (type == 1) {
        memcpy(out, b->lines[y].s + q0, w);
        out[w] = '\0';
        return true;
    }
    for (int c = 0; c < s->constCount; c++) {
        const CcStrConst *k = &s->consts[c];
        if ((int)strlen(k->name) == q1 - q0 &&
            strncmp(k->name, b->lines[y].s + q0, q1 - q0) == 0) {
            memcpy(out, k->value, w);
            out[w] = '\0';
            return true;
        }
    }
    return false;
}

// replace buffer text [x0,x1) on line y with `text` via the undoable edit path
static void replace_span(CcBuffer *b, int y, int x0, int x1, const char *text)
{
    cc_buf_set_cursor(b, y, x0, false);
    cc_buf_set_cursor(b, y, x1, true);
    cc_buf_insert(b, text);
}

bool cc_grid_set(CcBuffer *b, const CcGridScan *s, const CcGridBlock *blk,
                 int row, int col, char ch)
{
    if (col < 0 || col >= blk->width) return false;
    char rowText[CC_GRID_MAXW + 1];
    if (!cc_grid_row(b, s, blk, row, rowText, sizeof rowText)) return false;
    if (rowText[col] == ch) return true;

    int y = blk->line0 + row;
    int q0, q1, w;
    int type = classify_line(b->lines[y].s, b->lines[y].len, &q0, &q1, &w, s);
    if (!type) return false;

    rowText[col] = ch;
    if (type == 1) {
        char cell[2] = { ch, 0 };
        replace_span(b, y, q0 + col, q0 + col + 1, cell);
    } else {
        // materialize the constant row as a quoted literal
        char lit[CC_GRID_MAXW + 4];
        snprintf(lit, sizeof lit, "\"%s\"", rowText);
        replace_span(b, y, q0, q1, lit);
    }
    return true;
}

// --- Tiles.def scanner -----------------------------------------------------------

static void parse_defs_in(const char *filePath, CcTileDef *defs, int *n, int maxDefs)
{
    FILE *f = fopen(filePath, "rb");
    if (!f) return;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0 || sz > 2 * 1024 * 1024) { fclose(f); return; }
    char *data = malloc((size_t)sz + 1);
    size_t got = fread(data, 1, (size_t)sz, f);
    data[got] = '\0';
    fclose(f);

    const char *p = data;
    while (*n < maxDefs && (p = strstr(p, "Tiles.def(")) != NULL) {
        p += 10;
        while (*p == ' ') p++;
        if (*p != '"' && *p != '\'') continue;
        char quote = *p++;
        char ch = *p ? *p++ : 0;
        if (!ch || *p != quote) continue;

        // window until the next def (or EOF) holds this def's properties
        const char *next = strstr(p, "Tiles.def(");
        size_t span = next ? (size_t)(next - p) : strlen(p);
        if (span > 4000) span = 4000;

        CcTileDef *d = NULL;
        for (int i = 0; i < *n; i++) if (defs[i].ch == ch) d = &defs[i];
        if (!d) { d = &defs[(*n)++]; memset(d, 0, sizeof *d); d->ch = ch; }

        char win[4001];
        memcpy(win, p, span);
        win[span] = '\0';
        if (strstr(win, "solid = true") || strstr(win, "solid=true")) d->solid = true;
        const char *pat = strstr(win, "Tiles.PAT.");
        if (pat) {
            pat += 10;
            int i = 0;
            while (i < 15 && is_ident_char(pat[i])) { d->pat[i] = pat[i]; i++; }
            d->pat[i] = '\0';
        }
        const char *kind = strstr(win, "kind = \"");
        if (!kind) kind = strstr(win, "kind=\"");
        if (kind) {
            kind = strchr(kind, '"') + 1;
            int i = 0;
            while (i < 23 && kind[i] && kind[i] != '"') { d->kind[i] = kind[i]; i++; }
            d->kind[i] = '\0';
        }
    }
    free(data);
}

int cc_defs_scan(const char *path, CcTileDef *defs, int maxDefs)
{
    char dir[1024];
    strncpy(dir, path, sizeof dir - 1);
    dir[sizeof dir - 1] = '\0';
    char *slash = strrchr(dir, '/');
    if (slash) *slash = '\0';
    else strcpy(dir, ".");

    int n = 0;
    DIR *d = opendir(dir);
    if (!d) return 0;
    struct dirent *de;
    while ((de = readdir(d)) && n < maxDefs) {
        size_t len = strlen(de->d_name);
        if (len < 5 || strcmp(de->d_name + len - 4, ".lua") != 0) continue;
        char full[1200];
        snprintf(full, sizeof full, "%s/%s", dir, de->d_name);
        parse_defs_in(full, defs, &n, maxDefs);
    }
    closedir(d);
    return n;
}
