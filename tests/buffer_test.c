// buffer_test.c — headless unit tests for the editor buffer (no raylib)
#include "../src/buffer.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails = 0;
#define CHECK(cond) do { \
        if (!(cond)) { fails++; printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); } \
    } while (0)

static char *buf_text(CcBuffer *b)
{
    size_t total = 0;
    for (int i = 0; i < b->lineCount; i++) total += (size_t)b->lines[i].len + 1;
    char *out = malloc(total + 1);
    size_t o = 0;
    for (int i = 0; i < b->lineCount; i++) {
        memcpy(out + o, b->lines[i].s, b->lines[i].len);
        o += b->lines[i].len;
        if (i + 1 < b->lineCount) out[o++] = '\n';
    }
    out[o] = '\0';
    return out;
}

#define CHECK_TEXT(b, want) do { \
        char *t = buf_text(b); \
        if (strcmp(t, want) != 0) { fails++; \
            printf("FAIL %s:%d  text=[%s] want=[%s]\n", __FILE__, __LINE__, t, want); } \
        free(t); \
    } while (0)

int main(void)
{
    CcBuffer b;

    // init: one empty line
    cc_buf_init(&b);
    CHECK(b.lineCount == 1);
    CHECK_TEXT(&b, "");

    // plain insert
    cc_buf_insert(&b, "hello");
    CHECK_TEXT(&b, "hello");
    CHECK(b.cx == 5 && b.cy == 0);
    CHECK(b.dirty);

    // multi-line insert splits correctly
    cc_buf_insert(&b, " world\nsecond\nthird");
    CHECK_TEXT(&b, "hello world\nsecond\nthird");
    CHECK(b.cy == 2 && b.cx == 5);

    // newline with auto-indent
    cc_buf_free(&b);
    cc_buf_init(&b);
    cc_buf_insert(&b, "    indented");
    cc_buf_newline(&b);
    CHECK_TEXT(&b, "    indented\n    ");
    CHECK(b.cy == 1 && b.cx == 4);

    // backspace joins lines (home on an all-space line toggles straight to col 0)
    cc_buf_home(&b, false);
    CHECK(b.cx == 0);
    cc_buf_backspace(&b);
    CHECK_TEXT(&b, "    indented    ");

    // selection: extract + delete across lines
    cc_buf_free(&b);
    cc_buf_init(&b);
    cc_buf_insert(&b, "aaa\nbbb\nccc");
    cc_buf_set_cursor(&b, 0, 1, false);
    cc_buf_set_cursor(&b, 2, 2, true);       // select a[aa\nbbb\ncc]c
    CHECK(cc_buf_has_sel(&b));
    char *sel = cc_buf_sel_text(&b);
    CHECK(sel && strcmp(sel, "aa\nbbb\ncc") == 0);
    free(sel);
    cc_buf_delete_sel(&b);
    CHECK_TEXT(&b, "ac");

    // undo / redo full roundtrip
    cc_buf_undo(&b);
    CHECK_TEXT(&b, "aaa\nbbb\nccc");
    cc_buf_undo(&b);
    CHECK_TEXT(&b, "");
    CHECK(!b.dirty);                          // back to initial state
    cc_buf_redo(&b);
    CHECK_TEXT(&b, "aaa\nbbb\nccc");
    cc_buf_redo(&b);
    CHECK_TEXT(&b, "ac");

    // replace-selection undoes as one step (delete+insert chained)
    cc_buf_free(&b);
    cc_buf_init(&b);
    cc_buf_insert(&b, "abcdef");
    cc_buf_set_cursor(&b, 0, 1, false);
    cc_buf_set_cursor(&b, 0, 5, true);
    cc_buf_insert(&b, "X");
    CHECK_TEXT(&b, "aXf");
    cc_buf_undo(&b);
    CHECK_TEXT(&b, "abcdef");

    // delete key at end of line joins with next
    cc_buf_free(&b);
    cc_buf_init(&b);
    cc_buf_insert(&b, "one\ntwo");
    cc_buf_set_cursor(&b, 0, 3, false);
    cc_buf_delete_key(&b);
    CHECK_TEXT(&b, "onetwo");

    // word movement
    cc_buf_free(&b);
    cc_buf_init(&b);
    cc_buf_insert(&b, "foo bar_baz  qux");
    cc_buf_doc_start(&b, false);
    cc_buf_move_word(&b, 1, false);
    CHECK(b.cx == 3);
    cc_buf_move_word(&b, 1, false);
    CHECK(b.cx == 11);
    cc_buf_move_word(&b, -1, false);
    CHECK(b.cx == 4);

    // word_start for completion (includes dots)
    cc_buf_free(&b);
    cc_buf_init(&b);
    cc_buf_insert(&b, "x = playdate.gra");
    CHECK(cc_buf_word_start(&b) == 4);

    // undo coalescing: a run of single-char inserts undoes as one step
    cc_buf_free(&b);
    cc_buf_init(&b);
    cc_buf_insert(&b, "a");
    cc_buf_insert(&b, "b");
    cc_buf_insert(&b, "c");
    CHECK_TEXT(&b, "abc");
    cc_buf_undo(&b);
    CHECK_TEXT(&b, "");                        // whole typing run undone at once

    // ...but a cursor move breaks the coalescing run
    cc_buf_free(&b);
    cc_buf_init(&b);
    cc_buf_insert(&b, "a");
    cc_buf_insert(&b, "b");
    cc_buf_set_cursor(&b, 0, 0, false);
    cc_buf_insert(&b, "c");
    CHECK_TEXT(&b, "cab");
    cc_buf_undo(&b);
    CHECK_TEXT(&b, "ab");                      // only the post-move "c" is removed

    // UTF-8: the cursor moves and deletes by whole codepoints, not bytes
    cc_buf_free(&b);
    cc_buf_init(&b);
    cc_buf_insert(&b, "a\xC3\xA9" "b");        // a e-acute b  (e-acute = 2 bytes)
    CHECK(b.lines[0].len == 4);
    cc_buf_doc_start(&b, false);
    cc_buf_move(&b, 1, 0, false);              // over 'a'
    CHECK(b.cx == 1);
    cc_buf_move(&b, 1, 0, false);              // over the 2-byte codepoint
    CHECK(b.cx == 3);
    cc_buf_move(&b, -1, 0, false);
    CHECK(b.cx == 1);
    cc_buf_doc_end(&b, false);
    cc_buf_backspace(&b);                      // deletes 'b'
    CHECK_TEXT(&b, "a\xC3\xA9");
    cc_buf_backspace(&b);                      // deletes the whole 2-byte codepoint
    CHECK_TEXT(&b, "a");
    CHECK(b.cx == 1);

    // save / load roundtrip
    cc_buf_free(&b);
    cc_buf_init(&b);
    cc_buf_insert(&b, "line1\n\tline2\n\nline4");
    strncpy(b.path, "build/buffer_test_tmp.txt", sizeof b.path - 1);
    CHECK(cc_buf_save(&b));
    CHECK(!b.dirty);
    CcBuffer b2;
    cc_buf_init(&b2);
    CHECK(cc_buf_load(&b2, "build/buffer_test_tmp.txt"));
    char *t1 = buf_text(&b);
    char *t2 = buf_text(&b2);
    CHECK(strcmp(t1, t2) == 0);
    free(t1); free(t2);
    remove("build/buffer_test_tmp.txt");

    // dirty tracking across save + undo
    cc_buf_insert(&b2, "!");
    CHECK(b2.dirty);
    cc_buf_undo(&b2);
    CHECK(!b2.dirty || b2.savedPos == -1);    // fresh load: savedPos 0, back to 0 edits

    cc_buf_free(&b);
    cc_buf_free(&b2);

    if (fails == 0) { printf("buffer_test: all tests passed\n"); return 0; }
    printf("buffer_test: %d FAILURES\n", fails);
    return 1;
}
