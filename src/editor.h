// editor.h — code editor widget, autocomplete, paint editor, open-document tabs
#pragma once
#include "raylib.h"
#include "buffer.h"
#include "lexer.h"
#include "canvas.h"
#include "tmapcore.h"
#include "smf.h"

typedef struct {
    const char *sym;    // full symbol from apidb
    int off;            // offset into sym where the user's prefix starts matching
} CcMatch;

typedef struct {
    CcBuffer buf;
    CcLang lang;
    float scrollY;
    float scrollX;      // horizontal scroll (px) for long lines
    double lastInput;   // for cursor blink reset
    int *lexStates;     // state entering each line (cache)
    int lexCap;
    long lexVersion;
    // completion popup
    bool completing;
    CcMatch matches[8];
    int matchCount, matchSel;
    int prefixLen;
    // find/replace bar (cmd+F)
    bool findOpen;
    int  findField;     // 0 = find, 1 = replace
    char findBuf[128], replBuf[128];
    // multi-cursor: EXTRA carets beyond the primary (buffer) cursor. Each carries
    // a selection (anchor). cmd+click adds one; cmd+D adds the next word match.
    int caretY[64], caretX[64], caretAY[64], caretAX[64];
    int nCaret;
} CcEditor;

void cc_editor_open(CcEditor *e, const char *path);
void cc_editor_free(CcEditor *e);
void cc_editor_draw(CcEditor *e, Rectangle r);   // draw + handle input
void cc_editor_goto(CcEditor *e, int line);      // cursor to a 1-based line + scroll to it
void cc_editor_multi_demo(CcEditor *e);          // autopilot: exercise multi-cursor

// complete.c
void cc_complete_update(CcEditor *e);            // rebuild matches from cursor prefix
void cc_complete_accept(CcEditor *e);
void cc_complete_close(CcEditor *e);
void cc_complete_draw(CcEditor *e, Rectangle r, Vector2 cursorPx, float rowH);

// paint.c — 1-bit paint editor (also imagetable-aware for *-table-w-h.png)
#define CC_PAINT_UNDO 64

typedef struct {
    CcCanvas cv;
    char path[1024];
    bool dirty;
    int tool;               // 0 pencil, 1 line, 2 rect, 3 rect-fill, 4 ellipse, 5 fill
    unsigned char color;    // CV_BLACK / CV_WHITE / CV_CLEAR
    int brush;              // 1, 2, 4, 8
    int pattern;            // 0 = solid, else 1-based index into the pattern table
    float zoom;
    float panX, panY;       // canvas origin offset within the canvas area
    bool stroking, panning;
    int sx, sy, lx, ly;     // shape-start / last-pencil canvas coords
    long version, texVersion;
    Texture2D tex;          // cached canvas texture
    unsigned char *rgba;
    // imagetable (cellW == 0 when plain image)
    int cellW, cellH;
    int animFps;
    bool animPlay;
    bool onion;             // ghost neighbouring frames behind the preview
    double animLast;
    int animFrame;
    // undo/redo: full-canvas snapshots
    unsigned char *undos[CC_PAINT_UNDO]; int undoCount;
    unsigned char *redos[CC_PAINT_UNDO]; int redoCount;
} CcPaint;

bool cc_paint_open(CcPaint *p, const char *path);
void cc_paint_free(CcPaint *p);
bool cc_paint_save(CcPaint *p);
void cc_paint_draw(CcPaint *p, Rectangle r);
void cc_paint_demo(CcPaint *p);     // autopilot: exercise tools for smoke shots

// tilemap.c — grid-editor view over string-grid blocks in Lua sources
typedef struct {
    bool valid, scanned, defsLoaded;
    CcGridScan scan;
    long scanVersion;
    int block;
    CcTileDef defs[CC_MAX_DEFS];
    int defN;
    char palette[80];
    int palN, sel;
    int tool;               // 0 stamp, 1 rect, 2 fill
    float zoom, panX, panY;
    bool stroking;
    int sx, sy;
} CcTmap;

// music.c — piano roll editor for .mid documents
#define CC_MUSIC_UNDO 32

typedef struct {
    CcSong song;
    char path[1024];
    bool dirty;
    int track;              // selected track
    int durSel;             // index into the note-length row
    int sel;                // anchor note index in the active track, -1 = none
    int dragMode;           // 0 none, 1 move, 2 resize
    int dragTickOff;        // tick offset from note start when a move-drag grabbed
    bool loop;              // loop playback at song end
    int selv[32];           // multi-selection: note indices in the active track
    int selCount;
    bool marq;              // rubber-band selection in progress (shift+drag)
    int marqTick, marqPitch;
    float pxPerTick;
    float scrollX, scrollY;
    CcSong *undos[CC_MUSIC_UNDO]; int undoCount;
    CcSong *redos[CC_MUSIC_UNDO]; int redoCount;
} CcMusic;

bool cc_music_open(CcMusic *m, const char *path);
void cc_music_free(CcMusic *m);
bool cc_music_save(CcMusic *m);
void cc_music_draw(CcMusic *m, Rectangle r);
void cc_music_demo(CcMusic *m);

// fnt.c — Playdate .fnt metrics editor (glyph pixels edit via the paint doc)
#define CC_FNT_MAX_GLYPHS 512
#define CC_FNT_MAX_KERNS  256

typedef struct { char name[8]; int width; } CcGlyph;       // "space" or a char
typedef struct { char pair[8]; int adj; } CcKern;

typedef struct {
    char path[1024];
    char pngPath[1024];     // companion -table-w-h.png ("" if missing)
    int tracking;
    CcGlyph glyphs[CC_FNT_MAX_GLYPHS];
    int glyphCount;
    CcKern kerns[CC_FNT_MAX_KERNS];
    int kernCount;
    Texture2D tex;
    int cellW, cellH, cols;
    int sel;
    float scroll;
    bool dirty;
} CcFont;

bool cc_fnt_open(CcFont *f, const char *path);
void cc_fnt_free(CcFont *f);
bool cc_fnt_save(CcFont *f);
void cc_fnt_draw(CcFont *f, Rectangle r);

// sfx.c — sfxr-style sound designer (virtual tab; exports 16-bit mono WAV)
typedef struct {
    int wave;               // 0 square, 1 saw, 2 sine, 3 triangle, 4 noise
    float attack, sustain, decay;      // seconds
    float freq, slide;      // Hz, Hz/s
    float vibDepth, vibSpeed;          // 0..1, Hz
    float duty;             // square duty 0.1..0.9
} CcSfxParams;

typedef struct {
    CcSfxParams p;
    int preset;
    unsigned rng;
    bool haveSound;
    Sound sound;
    char lastExport[1024];
    int exportN;
} CcSfx;

void cc_sfx_init(CcSfx *s);
void cc_sfx_free(CcSfx *s);
void cc_sfx_draw(CcSfx *s, Rectangle r);
void cc_sfx_play(CcSfx *s);

// pdxedit.c — pdxinfo metadata form + launcher-asset helper
typedef struct {
    char path[1024];
    char name[128], author[128], desc[256], bundleId[128], version[32], imagePath[64];
    int  buildNumber;
    bool dirty;
    int  focus;             // index of the field being edited, -1 = none
} CcPdx;

bool cc_pdx_open(CcPdx *px, const char *path);
void cc_pdx_free(CcPdx *px);
bool cc_pdx_save(CcPdx *px);
void cc_pdx_draw(CcPdx *px, Rectangle r);

// tabs.c
typedef enum { CC_DOC_NONE, CC_DOC_EDIT, CC_DOC_IMAGE, CC_DOC_PAINT,
               CC_DOC_MUSIC, CC_DOC_FONT, CC_DOC_SFX, CC_DOC_PDXINFO } CcDocType;
typedef struct {
    CcDocType type;
    char path[1024];
    CcEditor ed;
    CcPaint pn;
    CcMusic *mu;            // heap: CcSong is large and few docs are music
    CcFont fn;
    CcSfx sx;
    CcPdx px;
    Texture2D tex;
    CcTmap tm;
    bool mapMode;
} CcDoc;

void cc_tabs_open_sfx(void);

void cc_tmap_refresh(CcDoc *d);
void cc_tmap_draw(CcDoc *d, Rectangle r);

void cc_tabs_open(const char *path);
void cc_goto(const char *path, int line);        // open path (if needed) + jump the editor to line
void cc_tabs_draw(Rectangle r);
void cc_tabs_save_all(void);
void cc_tabs_close_all(void);
CcDoc *cc_tabs_active(void);
