// crankcase.h — shared types and module interfaces for the Crankcase IDE shell (M0)
#pragma once

#include "raylib.h"
#include <stdbool.h>
#include <stddef.h>

#define CC_PATH_MAX   1024
#define CC_MAX_NODES  4096
#define CC_CON_LINES  2000
#define CC_CON_COLS   512

// Playdate LCD palette
#define CC_PAPER      (Color){ 0xB0, 0xAE, 0xA7, 0xFF }
#define CC_PAPER_HI   (Color){ 0xC2, 0xC0, 0xB9, 0xFF }
#define CC_PAPER_LO   (Color){ 0x9E, 0x9C, 0x95, 0xFF }
#define CC_INK        (Color){ 0x32, 0x2F, 0x28, 0xFF }
#define CC_INK_SOFT   (Color){ 0x6E, 0x6A, 0x60, 0xFF }
#define CC_YELLOW     (Color){ 0xFF, 0xC5, 0x00, 0xFF }

typedef struct {
    char path[CC_PATH_MAX];
    char name[128];
    bool isDir;
    int  depth;
    bool expanded;
} CcNode;

typedef struct {
    bool open;
    char root[CC_PATH_MAX];
    char name[128];             // pdxinfo name= or directory basename
    char bundleId[128];
    bool hasMakefile;
    bool hasSource;
    CcNode nodes[CC_MAX_NODES];
    int  nodeCount;
    float treeScroll;
    int  selected;              // node index, -1 none
} CcProject;

typedef enum { BUILD_IDLE, BUILD_RUNNING, BUILD_OK, BUILD_FAIL } CcBuildState;

typedef struct {
    char sdkPath[CC_PATH_MAX];
    char sdkVersion[64];
    Font font;                  // UI/mono font (system TTF, 2x atlas for retina)
    CcProject project;
    volatile CcBuildState buildState;
    // autopilot (smoke testing):
    // --project <dir> --build --run --openfile <f> --type <text> --shot <png>
    bool apBuild;
    bool apRun;
    bool apShot;
    char apShotPath[CC_PATH_MAX];
    char apOpenFile[CC_PATH_MAX];
    char apType[256];
    bool apPaintDemo;
    bool apMapDemo;
    bool apMusicDemo;
    bool apSfxDemo;
    bool apNewDemo;
    bool apFindDemo;
    bool apMultiDemo;
    bool apLspDemo;
    int  frame;
    int  buildDoneFrame;
    int  runFrame;
} CcApp;

extern CcApp app;

// style_playdate.c
void cc_style_apply(void);

// console.c (thread-safe logging)
void cc_console_log(const char *fmt, ...);
void cc_console_clear(void);
void cc_console_draw(Rectangle r);

// project.c
bool cc_project_open(const char *path);
void cc_project_rescan(void);       // re-scan the tree in place (keeps open tabs)

// newdoc.c — "New document" modal: create a file / 1-bit image / MIDI song
void cc_newdoc_open(void);
void cc_newdoc_draw(void);
void cc_newdoc_demo(void);          // autopilot: open the modal pre-filled for a shot
void cc_newdoc_confirm(void);       // create the pending document (Enter / autopilot)
bool cc_newdoc_active(void);

// tree.c
void cc_tree_draw(Rectangle r);

// search.c — project-wide find + go-to-definition
void cc_search_open(void);
void cc_search_draw(void);
bool cc_search_active(void);
void cc_search_demo(const char *query);
bool cc_search_definition(const char *word, char *outFile, size_t cap, int *outLine);

// build.c
void cc_build_start(void);

// lsp.c — Language Server Protocol client (lua-language-server): live diagnostics
void cc_lsp_start(const char *root);
void cc_lsp_stop(void);
bool cc_lsp_running(void);
void cc_lsp_sync(const char *path, const char *text, bool open);
int  cc_lsp_diag_lines(const char *path, int *out, int max);
const char *cc_lsp_diag_msg(const char *path, int line);

// run.c
void cc_run_simulator(void);
void cc_stop_simulator(void);
void cc_device_deploy(void);        // mount a connected Playdate's data disk + copy the pdx
void cc_open_dialog_start(void);
bool cc_open_dialog_poll(char *out, size_t cap);
