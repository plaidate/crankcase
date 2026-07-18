// buffer.h — editable line-based text buffer with undo/redo (no raylib deps)
#pragma once
#include <stdbool.h>
#include <stddef.h>

typedef struct {
    char *s;
    int len, cap;
} CcLine;

typedef struct {
    int  type;          // 0 = inserted text, 1 = deleted text
    int  y, x;          // position of the edit (start)
    char *text;         // the text inserted/deleted (owned)
    int  len;
    bool chain;         // undone/redone together with the previous entry
} CcEdit;

typedef struct {
    char path[1024];
    CcLine *lines;
    int lineCount, lineCap;
    int cx, cy;         // cursor: byte column, line
    int ax, ay;         // selection anchor (== cursor when no selection)
    int wantCol;        // preferred column for vertical movement
    bool dirty;
    long version;       // bumped on every edit (for relex caching)
    CcEdit *edits;      // undo stack; [0, editPos) undoable, [editPos, editCount) redoable
    int editCount, editCap, editPos;
    int savedPos;       // editPos at last save (for dirty tracking)
    bool joinNext;      // one-shot: force the next edit to chain (multi-caret grouping)
} CcBuffer;

void cc_buf_init(CcBuffer *b);
void cc_buf_free(CcBuffer *b);
bool cc_buf_load(CcBuffer *b, const char *path);
bool cc_buf_save(CcBuffer *b);

bool cc_buf_has_sel(const CcBuffer *b);
void cc_buf_sel_range(const CcBuffer *b, int *y0, int *x0, int *y1, int *x1);
char *cc_buf_sel_text(const CcBuffer *b);       // malloc'd, NULL if no selection
void cc_buf_select_all(CcBuffer *b);

void cc_buf_insert(CcBuffer *b, const char *text);  // at cursor; replaces selection
void cc_buf_newline(CcBuffer *b);                   // insert \n + auto-indent
void cc_buf_backspace(CcBuffer *b);
void cc_buf_delete_key(CcBuffer *b);
void cc_buf_delete_sel(CcBuffer *b);

void cc_buf_undo(CcBuffer *b);
void cc_buf_redo(CcBuffer *b);
void cc_buf_join_next(CcBuffer *b);     // force the next edit to chain to the previous

void cc_buf_move(CcBuffer *b, int dx, int dy, bool sel);
void cc_buf_move_word(CcBuffer *b, int dir, bool sel);
void cc_buf_home(CcBuffer *b, bool sel);
void cc_buf_end(CcBuffer *b, bool sel);
void cc_buf_doc_start(CcBuffer *b, bool sel);
void cc_buf_doc_end(CcBuffer *b, bool sel);
void cc_buf_set_cursor(CcBuffer *b, int y, int x, bool sel);

// identifier chain (letters/digits/_/./:) ending at the cursor; returns start col
int cc_buf_word_start(const CcBuffer *b);
