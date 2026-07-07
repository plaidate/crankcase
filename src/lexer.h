// lexer.h — per-line syntax tokenizer for Lua and C (highlighting only)
#pragma once

typedef enum { CC_LANG_NONE, CC_LANG_LUA, CC_LANG_C } CcLang;
typedef enum { CC_TK_KEYWORD, CC_TK_STRING, CC_TK_COMMENT, CC_TK_NUMBER } CcTokKind;

typedef struct {
    int start, len;
    CcTokKind kind;
} CcTok;

// lex state carried across lines: 0 = normal, 1 = C block comment,
// 2 = Lua long comment, 3 = Lua long string
int cc_lex_line(const char *s, int len, CcLang lang, int stateIn,
                CcTok *toks, int maxToks, int *stateOut);

CcLang cc_lang_for_path(const char *path);
