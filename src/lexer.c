// lexer.c — per-line syntax tokenizer for Lua and C (highlighting only)
#include "lexer.h"
#include <string.h>
#include <strings.h>

static const char *luaKw[] = {
    "and", "break", "do", "else", "elseif", "end", "false", "for", "function",
    "goto", "if", "in", "local", "nil", "not", "or", "repeat", "return",
    "then", "true", "until", "while", "self", "import", NULL
};
static const char *cKw[] = {
    "auto", "break", "case", "char", "const", "continue", "default", "do",
    "double", "else", "enum", "extern", "float", "for", "goto", "if", "inline",
    "int", "long", "register", "restrict", "return", "short", "signed",
    "sizeof", "static", "struct", "switch", "typedef", "union", "unsigned",
    "void", "volatile", "while", "bool", "true", "false", "NULL", "size_t",
    "uint8_t", "uint16_t", "uint32_t", "int8_t", "int16_t", "int32_t", NULL
};

static int is_ident(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '_';
}

static int is_kw(const char **kws, const char *s, int len)
{
    for (int i = 0; kws[i]; i++)
        if ((int)strlen(kws[i]) == len && strncmp(kws[i], s, len) == 0) return 1;
    return 0;
}

CcLang cc_lang_for_path(const char *path)
{
    const char *dot = strrchr(path, '.');
    if (!dot) return CC_LANG_NONE;
    if (strcasecmp(dot, ".lua") == 0) return CC_LANG_LUA;
    if (strcasecmp(dot, ".c") == 0 || strcasecmp(dot, ".h") == 0) return CC_LANG_C;
    return CC_LANG_NONE;
}

int cc_lex_line(const char *s, int len, CcLang lang, int stateIn,
                CcTok *toks, int maxToks, int *stateOut)
{
    int n = 0, i = 0, state = stateIn;
    const char **kws = (lang == CC_LANG_LUA) ? luaKw : cKw;

#define EMIT(st, ln, k) do { \
        if (n < maxToks && (ln) > 0) toks[n++] = (CcTok){ (st), (ln), (k) }; \
    } while (0)

    if (lang == CC_LANG_NONE) { *stateOut = 0; return 0; }

    while (i < len) {
        // continue multi-line regions
        if (state == 1) {                                   // C block comment
            int st = i;
            while (i < len && !(s[i] == '*' && i+1 < len && s[i+1] == '/')) i++;
            if (i < len) { i += 2; state = 0; }
            EMIT(st, i - st, CC_TK_COMMENT);
            continue;
        }
        if (state == 2 || state == 3) {                     // Lua long comment/string
            int st = i;
            int closed = 0;
            while (i < len) {
                if (s[i] == ']' && i+1 < len && s[i+1] == ']') { i += 2; closed = 1; break; }
                i++;
            }
            EMIT(st, i - st, state == 2 ? CC_TK_COMMENT : CC_TK_STRING);
            if (closed) state = 0;
            continue;
        }

        char c = s[i];

        if (lang == CC_LANG_LUA && c == '-' && i+1 < len && s[i+1] == '-') {
            if (i+3 < len && s[i+2] == '[' && s[i+3] == '[') {
                int st = i;
                int closed = 0;
                i += 4;
                while (i < len) {
                    if (s[i] == ']' && i+1 < len && s[i+1] == ']') { i += 2; closed = 1; break; }
                    i++;
                }
                if (!closed) state = 2;
                EMIT(st, i - st, CC_TK_COMMENT);
            } else {
                EMIT(i, len - i, CC_TK_COMMENT);
                i = len;
            }
            continue;
        }
        if (lang == CC_LANG_LUA && c == '[' && i+1 < len && s[i+1] == '[') {
            int st = i;
            int closed = 0;
            i += 2;
            while (i < len) {
                if (s[i] == ']' && i+1 < len && s[i+1] == ']') { i += 2; closed = 1; break; }
                i++;
            }
            if (!closed) state = 3;
            EMIT(st, i - st, CC_TK_STRING);
            continue;
        }
        if (lang == CC_LANG_C && c == '/' && i+1 < len && s[i+1] == '/') {
            EMIT(i, len - i, CC_TK_COMMENT);
            i = len;
            continue;
        }
        if (lang == CC_LANG_C && c == '/' && i+1 < len && s[i+1] == '*') {
            int st = i;
            int closed = 0;
            i += 2;
            while (i < len) {
                if (s[i] == '*' && i+1 < len && s[i+1] == '/') { i += 2; closed = 1; break; }
                i++;
            }
            if (!closed) state = 1;
            EMIT(st, i - st, CC_TK_COMMENT);
            continue;
        }
        if (lang == CC_LANG_C && c == '#') {                // preprocessor directive
            int st = i++;
            while (i < len && (s[i] == ' ' || is_ident(s[i]))) i++;
            EMIT(st, i - st, CC_TK_KEYWORD);
            continue;
        }
        if (c == '"' || c == '\'') {
            int st = i++;
            while (i < len && s[i] != c) {
                if (s[i] == '\\' && i+1 < len) i++;
                i++;
            }
            if (i < len) i++;
            EMIT(st, i - st, CC_TK_STRING);
            continue;
        }
        if (c >= '0' && c <= '9') {
            int st = i;
            while (i < len && (is_ident(s[i]) || s[i] == '.')) i++;
            EMIT(st, i - st, CC_TK_NUMBER);
            continue;
        }
        if (is_ident(c)) {
            int st = i;
            while (i < len && is_ident(s[i])) i++;
            if (is_kw(kws, s + st, i - st)) EMIT(st, i - st, CC_TK_KEYWORD);
            continue;
        }
        i++;
    }
#undef EMIT
    *stateOut = state;
    return n;
}
