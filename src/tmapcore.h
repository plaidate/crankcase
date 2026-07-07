// tmapcore.h — string-grid blocks inside Lua buffers (tile maps / string art)
// Scans a CcBuffer for runs of same-width quoted-string rows (allowing rows
// that are identifiers resolving to string constants, e.g. relic's `E,`),
// resolves row text, and writes cells back in place.
#pragma once
#include "buffer.h"

#define CC_MAX_BLOCKS 128
#define CC_MAX_CONSTS 64
#define CC_MAX_DEFS   64
#define CC_GRID_MAXW  256

typedef struct {
    char name[48];
    char value[CC_GRID_MAXW];
    int len;
} CcStrConst;

typedef struct {
    int line0;      // first buffer line of the block
    int nrows;
    int width;
} CcGridBlock;

typedef struct {
    CcGridBlock blocks[CC_MAX_BLOCKS];
    int count;
    CcStrConst consts[CC_MAX_CONSTS];
    int constCount;
} CcGridScan;

typedef struct {
    char ch;
    bool solid;
    char pat[16];       // WHITE/LIGHT/MID/DARK/BLACK or ""
    char kind[24];
} CcTileDef;

void cc_grid_scan(const CcBuffer *b, CcGridScan *s);
bool cc_grid_row(const CcBuffer *b, const CcGridScan *s, const CcGridBlock *blk,
                 int row, char *out, int cap);
bool cc_grid_set(CcBuffer *b, const CcGridScan *s, const CcGridBlock *blk,
                 int row, int col, char ch);

// scan all .lua files in the directory of `path` for Tiles.def entries
int cc_defs_scan(const char *path, CcTileDef *defs, int maxDefs);
