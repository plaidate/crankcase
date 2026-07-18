// project.c — open a Playdate project directory: pdxinfo, layout detection, file tree
#include "crankcase.h"
#include "editor.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

static bool is_dir(const char *path)
{
    struct stat st;
    return (stat(path, &st) == 0) && S_ISDIR(st.st_mode);
}

static bool is_file(const char *path)
{
    struct stat st;
    return (stat(path, &st) == 0) && S_ISREG(st.st_mode);
}

static bool skip_entry(const char *name, bool isDir)
{
    if (name[0] == '.') return true;                 // hidden, .git, .DS_Store
    if (strcmp(name, "__pycache__") == 0) return true;
    size_t len = strlen(name);
    if (len > 4 && strcasecmp(name + len - 4, ".pdx") == 0) return true;
    (void)isDir;
    return false;
}

typedef struct { char name[128]; bool isDir; } Entry;

static int entry_cmp(const void *a, const void *b)
{
    const Entry *ea = a, *eb = b;
    if (ea->isDir != eb->isDir) return ea->isDir ? -1 : 1;   // dirs first
    return strcasecmp(ea->name, eb->name);
}

static void scan_dir(CcProject *p, const char *path, int depth)
{
    if (depth > 8 || p->nodeCount >= CC_MAX_NODES) return;

    DIR *d = opendir(path);
    if (!d) return;

    Entry entries[512];
    int n = 0;
    struct dirent *de;
    while ((de = readdir(d)) && n < 512) {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) continue;
        char full[CC_PATH_MAX];
        snprintf(full, sizeof full, "%s/%s", path, de->d_name);
        bool dir = is_dir(full);
        if (skip_entry(de->d_name, dir)) continue;
        strncpy(entries[n].name, de->d_name, sizeof entries[n].name - 1);
        entries[n].name[sizeof entries[n].name - 1] = '\0';
        entries[n].isDir = dir;
        n++;
    }
    closedir(d);

    qsort(entries, n, sizeof(Entry), entry_cmp);

    for (int i = 0; i < n && p->nodeCount < CC_MAX_NODES; i++) {
        CcNode *node = &p->nodes[p->nodeCount++];
        snprintf(node->path, sizeof node->path, "%s/%s", path, entries[i].name);
        strncpy(node->name, entries[i].name, sizeof node->name - 1);
        node->name[sizeof node->name - 1] = '\0';
        node->isDir = entries[i].isDir;
        node->depth = depth;
        node->expanded = (depth == 0 && strcasecmp(entries[i].name, "source") == 0);
        if (node->isDir) scan_dir(p, node->path, depth + 1);
    }
}

static void parse_pdxinfo(CcProject *p)
{
    char path[CC_PATH_MAX];
    const char *dirs[] = { "source", "Source", "." };
    FILE *f = NULL;
    for (int i = 0; i < 3 && !f; i++) {
        snprintf(path, sizeof path, "%s/%s/pdxinfo", p->root, dirs[i]);
        f = fopen(path, "r");
    }
    if (!f) return;

    char line[512];
    while (fgets(line, sizeof line, f)) {
        char *nl = strpbrk(line, "\r\n");
        if (nl) *nl = '\0';
        if (strncmp(line, "name=", 5) == 0) {
            strncpy(p->name, line + 5, sizeof p->name - 1);
            p->name[sizeof p->name - 1] = '\0';
        } else if (strncmp(line, "bundleID=", 9) == 0) {
            strncpy(p->bundleId, line + 9, sizeof p->bundleId - 1);
            p->bundleId[sizeof p->bundleId - 1] = '\0';
        }
    }
    fclose(f);
}

bool cc_project_open(const char *path)
{
    char root[CC_PATH_MAX];
    strncpy(root, path, sizeof root - 1);
    root[sizeof root - 1] = '\0';
    size_t len = strlen(root);
    while (len > 1 && root[len-1] == '/') root[--len] = '\0';

    if (!is_dir(root)) {
        cc_console_log("cannot open project: %s is not a directory", root);
        return false;
    }

    CcProject *p = &app.project;
    memset(p, 0, sizeof *p);
    strncpy(p->root, root, sizeof p->root - 1);
    p->selected = -1;

    // name fallback: directory basename
    const char *base = strrchr(root, '/');
    strncpy(p->name, base ? base + 1 : root, sizeof p->name - 1);
    parse_pdxinfo(p);

    char probe[CC_PATH_MAX];
    snprintf(probe, sizeof probe, "%s/Makefile", root);
    p->hasMakefile = is_file(probe);
    snprintf(probe, sizeof probe, "%s/source", root);
    p->hasSource = is_dir(probe);
    if (!p->hasSource) {
        snprintf(probe, sizeof probe, "%s/Source", root);
        p->hasSource = is_dir(probe);
    }

    scan_dir(p, root, 0);
    p->open = true;

    cc_tabs_close_all();
    cc_console_log("opened project: %s (%s)", p->name, p->root);
    cc_console_log("  build: %s", p->hasMakefile ? "Makefile" :
                   (p->hasSource ? "pdc" : "none detected"));
    return true;
}

// Re-scan the file tree in place after a file is created/deleted, WITHOUT the
// tab-closing reset that cc_project_open does (that would drop open documents).
void cc_project_rescan(void)
{
    CcProject *p = &app.project;
    if (!p->open) return;

    char probe[CC_PATH_MAX];
    snprintf(probe, sizeof probe, "%s/Makefile", p->root);
    p->hasMakefile = is_file(probe);
    snprintf(probe, sizeof probe, "%s/source", p->root);
    p->hasSource = is_dir(probe);
    if (!p->hasSource) {
        snprintf(probe, sizeof probe, "%s/Source", p->root);
        p->hasSource = is_dir(probe);
    }

    p->nodeCount = 0;
    scan_dir(p, p->root, 0);
    if (p->selected >= p->nodeCount) p->selected = -1;
}
