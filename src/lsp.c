// lsp.c — a minimal Language Server Protocol client for lua-language-server.
// Spawns the server, does the initialize handshake, forwards didOpen/didChange
// for the buffer being edited, and parses publishDiagnostics notifications on a
// reader thread into a mutex-guarded per-file table the editor renders. Scope:
// diagnostics (the genuinely new capability; completion stays on the offline
// apidb and go-to-definition on the project search).
#include "crankcase.h"
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define LSP_MAX_FILES 16
#define LSP_MAX_DIAG  128

typedef struct { int line; int sev; char msg[200]; } LspDiag;
typedef struct { char uri[CC_PATH_MAX]; int n; LspDiag d[LSP_MAX_DIAG]; } LspFile;

static struct {
    bool running;
    pid_t pid;
    int in;                 // write to server stdin
    int out;                // read from server stdout
    pthread_t reader;
    pthread_mutex_t mx;
    LspFile files[LSP_MAX_FILES];
    int nFiles;
    int version;
} L = { .mx = PTHREAD_MUTEX_INITIALIZER };

// ---- JSON helpers ----------------------------------------------------------

// append s to *buf (grown) verbatim — for structural JSON, NOT string values
static void json_raw(char **buf, size_t *len, size_t *cap, const char *s)
{
    size_t al = strlen(s);
    if (*len + al + 1 > *cap) { *cap = (*cap + al + 64) * 2; *buf = realloc(*buf, *cap); }
    memcpy(*buf + *len, s, al);
    *len += al;
    (*buf)[*len] = '\0';
}

// append s to *buf (grown), escaping JSON string specials — for string values
static void json_escape(char **buf, size_t *len, size_t *cap, const char *s)
{
    for (; *s; s++) {
        const char *esc = NULL;
        char tmp[8];
        switch (*s) {
            case '"':  esc = "\\\""; break;
            case '\\': esc = "\\\\"; break;
            case '\n': esc = "\\n";  break;
            case '\r': esc = "\\r";  break;
            case '\t': esc = "\\t";  break;
            default:
                if ((unsigned char)*s < 0x20) { snprintf(tmp, sizeof tmp, "\\u%04x", *s); esc = tmp; }
        }
        char one[2] = { *s, 0 };
        const char *add = esc ? esc : one;
        size_t al = strlen(add);
        if (*len + al + 1 > *cap) { *cap = (*cap + al + 64) * 2; *buf = realloc(*buf, *cap); }
        memcpy(*buf + *len, add, al);
        *len += al;
    }
    (*buf)[*len] = '\0';
}

// path -> file:// URI (no percent-encoding; fine for local dev paths)
static void path_to_uri(const char *path, char *out, size_t cap)
{
    snprintf(out, cap, "file://%s", path);
}

// ---- transport -------------------------------------------------------------

static void lsp_send(const char *json)
{
    if (!L.running) return;
    char hdr[64];
    int hl = snprintf(hdr, sizeof hdr, "Content-Length: %zu\r\n\r\n", strlen(json));
    if (write(L.in, hdr, (size_t)hl) < 0) return;   // dead pipe = server went away
    if (write(L.in, json, strlen(json)) < 0) return;
}

// integer value following the first occurrence of key at/after *p; advances *p
static int scan_int_after(const char **p, const char *key)
{
    const char *q = strstr(*p, key);
    if (!q) { *p = NULL; return 0; }
    q += strlen(key);
    int v = (int)strtol(q, (char **)&q, 10);
    *p = q;
    return v;
}

// JSON string value following key into out (basic unescaping); advances *p
static void scan_str_after(const char **p, const char *key, char *out, size_t cap)
{
    out[0] = '\0';
    const char *q = strstr(*p, key);
    if (!q) return;
    q += strlen(key);
    while (*q == ' ') q++;
    if (*q != '"') return;
    q++;
    size_t o = 0;
    while (*q && *q != '"' && o + 1 < cap) {
        if (*q == '\\' && q[1]) { q++; out[o++] = (*q == 'n' || *q == 't') ? ' ' : *q; }
        else out[o++] = *q;
        q++;
    }
    out[o] = '\0';
    *p = q;
}

static LspFile *file_for(const char *uri, bool create)
{
    for (int i = 0; i < L.nFiles; i++)
        if (strcmp(L.files[i].uri, uri) == 0) return &L.files[i];
    if (!create || L.nFiles >= LSP_MAX_FILES) return NULL;
    LspFile *f = &L.files[L.nFiles++];
    strncpy(f->uri, uri, sizeof f->uri - 1);
    f->uri[sizeof f->uri - 1] = '\0';
    f->n = 0;
    return f;
}

static void handle_diagnostics(const char *body)
{
    const char *p = strstr(body, "\"uri\":");
    if (!p) return;
    char uri[CC_PATH_MAX];
    scan_str_after(&p, "\"uri\":", uri, sizeof uri);
    if (!uri[0]) return;
    pthread_mutex_lock(&L.mx);
    LspFile *f = file_for(uri, true);
    if (f) {
        f->n = 0;
        // walk the diagnostics array by brace depth so each TOP-LEVEL object is
        // one diagnostic (nested ranges/relatedInformation don't inflate the count)
        const char *arr = strstr(body, "\"diagnostics\":");
        if (arr) arr = strchr(arr, '[');
        int depth = 0;
        bool inStr = false;
        const char *objStart = NULL;
        for (const char *c = arr; c && *c && f->n < LSP_MAX_DIAG; c++) {
            if (inStr) { if (*c == '\\') c++; else if (*c == '"') inStr = false; continue; }
            if (*c == '"') { inStr = true; }
            else if (*c == '{') { if (depth == 0) objStart = c; depth++; }
            else if (*c == '}') {
                if (--depth == 0 && objStart) {
                    const char *lp = objStart;
                    int line = scan_int_after(&lp, "\"line\":");       // range.start.line
                    const char *sp = objStart;
                    int sev = scan_int_after(&sp, "\"severity\":");
                    char msg[200];
                    const char *mp = objStart;
                    scan_str_after(&mp, "\"message\":", msg, sizeof msg);
                    f->d[f->n].line = line;
                    f->d[f->n].sev = sev ? sev : 1;
                    strncpy(f->d[f->n].msg, msg, sizeof f->d[f->n].msg - 1);
                    f->d[f->n].msg[sizeof f->d[f->n].msg - 1] = '\0';
                    f->n++;
                    objStart = NULL;
                }
            } else if (*c == ']' && depth == 0) break;
        }
        cc_console_log("lsp: %d diagnostic%s in %s", f->n, f->n == 1 ? "" : "s",
                       strrchr(uri, '/') ? strrchr(uri, '/') + 1 : uri);
    }
    pthread_mutex_unlock(&L.mx);
}

static void *reader_main(void *arg)
{
    (void)arg;
    char hdr[256];
    while (L.running) {
        int contentLen = 0, hi = 0;
        while (L.running) {                 // read headers up to the blank line
            char ch;
            ssize_t r = read(L.out, &ch, 1);
            if (r <= 0) { L.running = false; return NULL; }
            if (ch == '\n') {
                hdr[hi] = '\0';
                if (hi == 0 || (hi == 1 && hdr[0] == '\r')) break;      // blank line
                if (strncmp(hdr, "Content-Length:", 15) == 0) contentLen = atoi(hdr + 15);
                hi = 0;
            } else if (hi < (int)sizeof hdr - 1) {
                hdr[hi++] = ch;
            }
        }
        if (contentLen <= 0 || contentLen > 4 * 1024 * 1024) continue;
        char *body = malloc((size_t)contentLen + 1);
        int got = 0;
        while (got < contentLen && L.running) {
            ssize_t r = read(L.out, body + got, (size_t)(contentLen - got));
            if (r <= 0) { L.running = false; break; }
            got += (int)r;
        }
        body[got] = '\0';
        if (strstr(body, "publishDiagnostics")) handle_diagnostics(body);
        free(body);
    }
    return NULL;
}

// ---- public API ------------------------------------------------------------

void cc_lsp_start(const char *root)
{
    if (L.running) return;
    int inpipe[2], outpipe[2];
    if (pipe(inpipe) != 0 || pipe(outpipe) != 0) return;

    pid_t pid = fork();
    if (pid < 0) return;
    if (pid == 0) {                       // child: the server
        dup2(inpipe[0], STDIN_FILENO);
        dup2(outpipe[1], STDOUT_FILENO);
        close(inpipe[0]); close(inpipe[1]);
        close(outpipe[0]); close(outpipe[1]);
        int devnull = open("/dev/null", O_WRONLY);
        if (devnull >= 0) dup2(devnull, STDERR_FILENO);
        execl("/opt/homebrew/bin/lua-language-server", "lua-language-server", (char *)NULL);
        execlp("lua-language-server", "lua-language-server", (char *)NULL);
        _exit(127);
    }
    close(inpipe[0]);
    close(outpipe[1]);
    L.in = inpipe[1];
    L.out = outpipe[0];
    L.pid = pid;
    L.running = true;
    pthread_create(&L.reader, NULL, reader_main, NULL);
    pthread_detach(L.reader);

    char uri[CC_PATH_MAX];
    path_to_uri(root, uri, sizeof uri);
    char *msg = malloc(2048);
    size_t cap = 2048, len = 0;
    msg[0] = '\0';
    json_raw(&msg, &len, &cap,
        "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{"
        "\"processId\":null,\"rootUri\":\"");
    json_escape(&msg, &len, &cap, uri);
    json_raw(&msg, &len, &cap,
        "\",\"capabilities\":{\"textDocument\":{\"publishDiagnostics\":{}}}}}");
    lsp_send(msg);
    free(msg);
    lsp_send("{\"jsonrpc\":\"2.0\",\"method\":\"initialized\",\"params\":{}}");
    cc_console_log("lsp: started lua-language-server (indexing may take a moment)");
}

void cc_lsp_stop(void)
{
    if (!L.running) return;
    L.running = false;
    lsp_send("{\"jsonrpc\":\"2.0\",\"id\":99,\"method\":\"shutdown\",\"params\":null}");
    if (L.pid > 0) kill(L.pid, SIGTERM);
    close(L.in);
    close(L.out);
    L.pid = 0;
}

bool cc_lsp_running(void) { return L.running; }

// notify the server of a file's current text (open = version 1, else a change)
void cc_lsp_sync(const char *path, const char *text, bool open)
{
    if (!L.running) return;
    const char *dot = strrchr(path, '.');
    if (!dot || strcmp(dot, ".lua") != 0) return;   // lua only
    char uri[CC_PATH_MAX];
    path_to_uri(path, uri, sizeof uri);

    size_t cap = 256, len = 0;
    char *msg = malloc(cap);
    msg[0] = '\0';
    if (open) {
        json_raw(&msg, &len, &cap,
            "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/didOpen\",\"params\":{"
            "\"textDocument\":{\"languageId\":\"lua\",\"version\":1,\"uri\":\"");
        json_escape(&msg, &len, &cap, uri);
        json_raw(&msg, &len, &cap, "\",\"text\":\"");
        json_escape(&msg, &len, &cap, text);
        json_raw(&msg, &len, &cap, "\"}}}");
    } else {
        char v[32]; snprintf(v, sizeof v, "%d", L.version += 1);
        json_raw(&msg, &len, &cap,
            "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/didChange\",\"params\":{"
            "\"textDocument\":{\"version\":");
        json_raw(&msg, &len, &cap, v);
        json_raw(&msg, &len, &cap, ",\"uri\":\"");
        json_escape(&msg, &len, &cap, uri);
        json_raw(&msg, &len, &cap, "\"},\"contentChanges\":[{\"text\":\"");
        json_escape(&msg, &len, &cap, text);
        json_raw(&msg, &len, &cap, "\"}]}}");
    }
    lsp_send(msg);
    free(msg);
}

// copy the 0-based diagnostic lines for path into out[]; returns count
int cc_lsp_diag_lines(const char *path, int *out, int max)
{
    if (!L.running) return 0;
    char uri[CC_PATH_MAX];
    path_to_uri(path, uri, sizeof uri);
    int n = 0;
    pthread_mutex_lock(&L.mx);
    LspFile *f = file_for(uri, false);
    if (f) for (int i = 0; i < f->n && n < max; i++) out[n++] = f->d[i].line;
    pthread_mutex_unlock(&L.mx);
    return n;
}

// first diagnostic message on a given 0-based line, or NULL
const char *cc_lsp_diag_msg(const char *path, int line)
{
    if (!L.running) return NULL;
    char uri[CC_PATH_MAX];
    path_to_uri(path, uri, sizeof uri);
    static char buf[200];
    const char *res = NULL;
    pthread_mutex_lock(&L.mx);
    LspFile *f = file_for(uri, false);
    if (f) for (int i = 0; i < f->n; i++)
        if (f->d[i].line == line) { strncpy(buf, f->d[i].msg, sizeof buf - 1); buf[sizeof buf - 1] = 0; res = buf; break; }
    pthread_mutex_unlock(&L.mx);
    return res;
}
