// music.c — piano roll editor for .mid documents (playdate.sound.sequence songs)
#include "crankcase.h"
#include "editor.h"
#include "synth.h"
#include "raygui.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define KEYS_W 64
#define TRACKS_W 150
#define BAR_H 44
#define ROW_H 14
#define LO_PITCH 24         // C1
#define HI_PITCH 96         // C7
#define SNAP (SMF_TPQN / 4) // 16th note

static const int durTicks[5] = { SMF_TPQN / 4, SMF_TPQN / 2, SMF_TPQN,
                                 SMF_TPQN * 2, SMF_TPQN * 4 };
static const char *durNames[5] = { "1/16", "1/8", "1/4", "1/2", "1" };

static void music_undo_push(CcMusic *m)
{
    if (m->undoCount == CC_MUSIC_UNDO) {
        free(m->undos[0]);
        memmove(m->undos, m->undos + 1, (CC_MUSIC_UNDO - 1) * sizeof(CcSong *));
        m->undoCount--;
    }
    m->undos[m->undoCount] = malloc(sizeof(CcSong));
    *m->undos[m->undoCount] = m->song;
    m->undoCount++;
    for (int i = 0; i < m->redoCount; i++) free(m->redos[i]);
    m->redoCount = 0;
}

static void music_undo(CcMusic *m)
{
    if (m->undoCount == 0) return;
    if (m->redoCount < CC_MUSIC_UNDO) {
        m->redos[m->redoCount] = malloc(sizeof(CcSong));
        *m->redos[m->redoCount] = m->song;
        m->redoCount++;
    }
    m->song = *m->undos[--m->undoCount];
    free(m->undos[m->undoCount]);
    m->dirty = true;
}

static void music_redo(CcMusic *m)
{
    if (m->redoCount == 0) return;
    if (m->undoCount < CC_MUSIC_UNDO) {
        m->undos[m->undoCount] = malloc(sizeof(CcSong));
        *m->undos[m->undoCount] = m->song;
        m->undoCount++;
    }
    m->song = *m->redos[--m->redoCount];
    free(m->redos[m->redoCount]);
    m->dirty = true;
}

bool cc_music_open(CcMusic *m, const char *path)
{
    memset(m, 0, sizeof *m);
    strncpy(m->path, path, sizeof m->path - 1);
    if (!cc_smf_read(&m->song, path)) return false;
    m->pxPerTick = 40.0f / SNAP;        // 40 px per 16th
    m->durSel = 0;
    m->sel = -1;
    m->scrollY = (HI_PITCH - 72) * ROW_H;   // roughly center on C5
    return true;
}

void cc_music_free(CcMusic *m)
{
    cc_synth_stop();
    for (int i = 0; i < m->undoCount; i++) free(m->undos[i]);
    for (int i = 0; i < m->redoCount; i++) free(m->redos[i]);
    memset(m, 0, sizeof *m);
}

bool cc_music_save(CcMusic *m)
{
    if (!cc_smf_write(&m->song, m->path)) return false;
    m->dirty = false;
    return true;
}

static bool is_black_key(int pitch)
{
    int pc = pitch % 12;
    return pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
}

static bool ui_button(Rectangle r, const char *label, bool active)
{
    Vector2 m = GetMousePosition();
    bool hot = CheckCollisionPointRec(m, r);
    DrawRectangleRec(r, active ? CC_YELLOW : (hot ? CC_PAPER : CC_PAPER_HI));
    DrawRectangleLinesEx(r, 2, CC_INK);
    Vector2 sz = MeasureTextEx(app.font, label, 16, 0);
    DrawTextEx(app.font, label,
               (Vector2){ r.x + (r.width - sz.x) / 2, r.y + (r.height - sz.y) / 2 },
               16, 0, CC_INK);
    return hot && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
}

// note clipboard, shared across music docs; ticks stored relative to the group
static CcNote g_clip[256];
static int g_clipN;

static bool music_is_sel(const CcMusic *m, int i)
{
    for (int k = 0; k < m->selCount; k++) if (m->selv[k] == i) return true;
    return false;
}

static void music_sort_sel(CcMusic *m)   // ascending, so descending deletes stay valid
{
    for (int a = 0; a < m->selCount; a++)
        for (int b = a + 1; b < m->selCount; b++)
            if (m->selv[b] < m->selv[a]) {
                int t = m->selv[a]; m->selv[a] = m->selv[b]; m->selv[b] = t;
            }
}

static void music_copy(const CcMusic *m, const CcMTrack *tr)
{
    g_clipN = 0;
    int minTick = 1 << 30;
    for (int k = 0; k < m->selCount; k++)
        if (tr->notes[m->selv[k]].tick < minTick) minTick = tr->notes[m->selv[k]].tick;
    for (int k = 0; k < m->selCount && g_clipN < 256; k++) {
        CcNote n = tr->notes[m->selv[k]];
        n.tick -= minTick;
        g_clip[g_clipN++] = n;
    }
    cc_console_log("copied %d note%s", g_clipN, g_clipN == 1 ? "" : "s");
}

static void music_delete_sel(CcMusic *m, CcSong *sg)
{
    music_sort_sel(m);
    for (int k = m->selCount - 1; k >= 0; k--) cc_song_del_note(sg, m->track, m->selv[k]);
    m->selCount = 0;
    m->sel = -1;
    m->dirty = true;
}

void cc_music_draw(CcMusic *m, Rectangle r)
{
    if (cc_newdoc_active() || cc_search_active()) return;   // a modal owns input
    CcSong *sg = &m->song;
    Rectangle bar    = { r.x, r.y, r.width, BAR_H };
    Rectangle tracks = { r.x, r.y + BAR_H, TRACKS_W, r.height - BAR_H };
    Rectangle keys   = { r.x + TRACKS_W, r.y + BAR_H, KEYS_W, r.height - BAR_H };
    Rectangle roll   = { r.x + TRACKS_W + KEYS_W, r.y + BAR_H,
                         r.width - TRACKS_W - KEYS_W, r.height - BAR_H };

    bool super = IsKeyDown(KEY_LEFT_SUPER) || IsKeyDown(KEY_RIGHT_SUPER);
    bool shift = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
    if (super && IsKeyPressed(KEY_Z)) { if (shift) music_redo(m); else music_undo(m); }
    if (super && IsKeyPressed(KEY_S)) {
        if (cc_music_save(m)) cc_console_log("saved %s", m->path);
        else cc_console_log("save FAILED: %s", m->path);
    }
    if (IsKeyPressed(KEY_SPACE)) {
        if (cc_synth_playing()) cc_synth_stop();
        else cc_synth_play(sg);
    }
    cc_synth_set_loop(m->loop);

    Vector2 mp = GetMousePosition();

    // scroll / zoom
    if (CheckCollisionPointRec(mp, roll) || CheckCollisionPointRec(mp, keys)) {
        float wheel = GetMouseWheelMove();
        if (wheel != 0) {
            if (super) {
                float f = wheel > 0 ? 1.25f : 0.8f;
                float mtickf = (mp.x - roll.x + m->scrollX) / m->pxPerTick;
                m->pxPerTick = fmaxf(8.0f / SNAP, fminf(200.0f / SNAP, m->pxPerTick * f));
                m->scrollX = mtickf * m->pxPerTick - (mp.x - roll.x);
            } else if (shift) {
                m->scrollX -= wheel * 60;
            } else {
                m->scrollY -= wheel * ROW_H * 3;
            }
        }
        if (IsMouseButtonDown(MOUSE_BUTTON_RIGHT)) {
            Vector2 d = GetMouseDelta();
            m->scrollX -= d.x;
            m->scrollY -= d.y;
        }
    }
    float maxY = (HI_PITCH - LO_PITCH + 1) * ROW_H - roll.height;
    if (maxY < 0) maxY = 0;
    if (m->scrollY < 0) m->scrollY = 0;
    if (m->scrollY > maxY) m->scrollY = maxY;
    if (m->scrollX < 0) m->scrollX = 0;

    if (m->track >= sg->trackCount) m->track = sg->trackCount - 1;
    if (m->track < 0) m->track = 0;
    CcMTrack *tr = &sg->tracks[m->track];
    if (m->sel >= tr->noteCount) m->sel = -1;
    for (int k = 0; k < m->selCount; k++)
        if (m->selv[k] >= tr->noteCount) { m->selCount = 0; break; }

    // roll interactions: click empty = add + select; click a note = select;
    // drag its body = move (snap tick + pitch); drag its right edge = resize;
    // Backspace/Delete removes it, Up/Down nudge the selected note's velocity.
    int mtick = (int)((mp.x - roll.x + m->scrollX) / m->pxPerTick);
    int mpitch = HI_PITCH - (int)((mp.y - roll.y + m->scrollY) / ROW_H);
    bool inRoll = CheckCollisionPointRec(mp, roll) &&
                  mpitch >= LO_PITCH && mpitch <= HI_PITCH && mtick >= 0;

    if (m->marq) {                                    // commit rubber-band on release
        if (IsMouseButtonReleased(MOUSE_BUTTON_LEFT)) {
            int t0 = m->marqTick < mtick ? m->marqTick : mtick;
            int t1 = m->marqTick < mtick ? mtick : m->marqTick;
            int p0 = m->marqPitch < mpitch ? m->marqPitch : mpitch;
            int p1 = m->marqPitch < mpitch ? mpitch : m->marqPitch;
            m->selCount = 0;
            for (int i = 0; i < tr->noteCount && m->selCount < 32; i++) {
                CcNote *n = &tr->notes[i];
                if (n->pitch >= p0 && n->pitch <= p1 && n->tick + n->len > t0 && n->tick <= t1)
                    m->selv[m->selCount++] = i;
            }
            m->sel = m->selCount ? m->selv[0] : -1;
            m->marq = false;
        }
    } else if (inRoll && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        int hit = cc_song_note_at(sg, m->track, mtick, mpitch);
        if (shift && hit < 0) {                       // shift+drag empty = marquee
            m->marq = true; m->marqTick = mtick; m->marqPitch = mpitch; m->dragMode = 0;
        } else if (hit >= 0) {
            music_undo_push(m);
            if (!music_is_sel(m, hit)) { m->selv[0] = hit; m->selCount = 1; }
            m->sel = hit;
            CcNote *n = &tr->notes[hit];
            int handle = n->len > SNAP ? SNAP : n->len / 2 + 1;
            if (m->selCount <= 1 && mtick >= n->tick + n->len - handle) {
                m->dragMode = 2;                      // resize a single note
            } else {
                m->dragMode = 1;                      // move (whole selection if >1)
                m->dragTickOff = mtick - n->tick;
            }
            m->dirty = true;
        } else {
            music_undo_push(m);
            int snapped = (mtick / SNAP) * SNAP;
            if (cc_song_add_note(sg, m->track, snapped, durTicks[m->durSel], mpitch, 100)) {
                m->sel = tr->noteCount - 1;
                m->selv[0] = m->sel; m->selCount = 1;
                cc_synth_preview(tr->patch, mpitch);
            }
            m->dragMode = 0;
            m->dirty = true;
        }
    }
    if (m->dragMode && IsMouseButtonDown(MOUSE_BUTTON_LEFT) &&
        m->sel >= 0 && m->sel < tr->noteCount) {
        CcNote *anchor = &tr->notes[m->sel];
        if (m->dragMode == 1) {                       // move (group-aware)
            int nt = ((mtick - m->dragTickOff) / SNAP) * SNAP;
            if (nt < 0) nt = 0;
            int dt = nt - anchor->tick;
            int dp = (mpitch >= LO_PITCH && mpitch <= HI_PITCH) ? mpitch - anchor->pitch : 0;
            if (dt || dp) {
                if (m->selCount > 1) {
                    for (int k = 0; k < m->selCount; k++) {
                        CcNote *nn = &tr->notes[m->selv[k]];
                        int t = nn->tick + dt; nn->tick = t < 0 ? 0 : t;
                        int pp = nn->pitch + dp;
                        if (pp >= LO_PITCH && pp <= HI_PITCH) nn->pitch = pp;
                    }
                } else {
                    anchor->tick = nt;
                    if (dp) anchor->pitch = mpitch;
                }
                if (dp) cc_synth_preview(tr->patch, anchor->pitch);
                m->dirty = true;
            }
        } else {                                      // resize: snap length, >= 1/16
            int len = ((mtick - anchor->tick) / SNAP + 1) * SNAP;
            anchor->len = len < SNAP ? SNAP : len;
            m->dirty = true;
        }
    }
    if (IsMouseButtonReleased(MOUSE_BUTTON_LEFT)) m->dragMode = 0;

    // clipboard + selection-wide edits
    if (super && IsKeyPressed(KEY_C) && m->selCount > 0) music_copy(m, tr);
    if (super && IsKeyPressed(KEY_X) && m->selCount > 0) {
        music_copy(m, tr); music_undo_push(m); music_delete_sel(m, sg);
    }
    if (super && IsKeyPressed(KEY_V) && g_clipN > 0) {
        music_undo_push(m);
        int base = inRoll ? (mtick / SNAP) * SNAP : 0;
        m->selCount = 0;
        for (int k = 0; k < g_clipN; k++) {
            int idx = tr->noteCount;
            if (cc_song_add_note(sg, m->track, base + g_clip[k].tick, g_clip[k].len,
                                 g_clip[k].pitch, g_clip[k].vel) && m->selCount < 32)
                m->selv[m->selCount++] = idx;
        }
        m->sel = m->selCount ? m->selv[0] : -1;
        m->dirty = true;
        cc_console_log("pasted %d note%s", m->selCount, m->selCount == 1 ? "" : "s");
    }
    if (m->selCount > 0 && (IsKeyPressed(KEY_UP) || IsKeyPressed(KEY_DOWN))) {
        music_undo_push(m);
        int d = IsKeyPressed(KEY_UP) ? 8 : -8;
        for (int k = 0; k < m->selCount; k++) {
            CcNote *n = &tr->notes[m->selv[k]];
            int v = n->vel + d; n->vel = v < 1 ? 1 : (v > 127 ? 127 : v);
        }
        m->dirty = true;
    }
    if (m->selCount > 0 && (IsKeyPressed(KEY_BACKSPACE) || IsKeyPressed(KEY_DELETE))) {
        music_undo_push(m);
        music_delete_sel(m, sg);
    }

    // --- piano roll ---
    DrawRectangleRec(roll, CC_PAPER);
    BeginScissorMode((int)roll.x, (int)roll.y, (int)roll.width, (int)roll.height);
    for (int p = LO_PITCH; p <= HI_PITCH; p++) {
        float py = roll.y + (HI_PITCH - p) * ROW_H - m->scrollY;
        if (py + ROW_H < roll.y || py > roll.y + roll.height) continue;
        if (is_black_key(p))
            DrawRectangle((int)roll.x, (int)py, (int)roll.width, ROW_H, CC_PAPER_HI);
        if (p % 12 == 0)
            DrawLine((int)roll.x, (int)(py + ROW_H), (int)(roll.x + roll.width),
                     (int)(py + ROW_H), CC_INK_SOFT);
    }
    int firstBeat = (int)(m->scrollX / m->pxPerTick) / SMF_TPQN;
    for (int b = firstBeat; ; b++) {
        float px = roll.x + b * SMF_TPQN * m->pxPerTick - m->scrollX;
        if (px > roll.x + roll.width) break;
        Color c = (b % 4 == 0) ? CC_INK : (Color){ 0x32, 0x2F, 0x28, 60 };
        DrawLine((int)px, (int)roll.y, (int)px, (int)(roll.y + roll.height), c);
        if (b % 4 == 0)
            DrawTextEx(app.font, TextFormat("%d", b / 4 + 1),
                       (Vector2){ px + 4, roll.y + 2 }, 14, 0, CC_INK_SOFT);
    }
    // notes: all tracks ghosted, active track solid
    for (int t = 0; t < sg->trackCount; t++) {
        for (int i = 0; i < sg->tracks[t].noteCount; i++) {
            const CcNote *n = &sg->tracks[t].notes[i];
            if (n->pitch < LO_PITCH || n->pitch > HI_PITCH) continue;
            float px = roll.x + n->tick * m->pxPerTick - m->scrollX;
            float pw = n->len * m->pxPerTick;
            float py = roll.y + (HI_PITCH - n->pitch) * ROW_H - m->scrollY;
            if (px + pw < roll.x || px > roll.x + roll.width) continue;
            if (py + ROW_H < roll.y || py > roll.y + roll.height) continue;
            if (t == m->track) {
                int vh = 2 + (ROW_H - 4) * n->vel / 127;    // bar height tracks velocity
                float nw = fmaxf(pw - 1, 2);
                DrawRectangle((int)px, (int)py + 1 + (ROW_H - 2 - vh), (int)nw, vh, CC_INK);
                DrawRectangle((int)px + 1, (int)py + 2, 3, ROW_H - 4, CC_YELLOW);
                if (music_is_sel(m, i))
                    DrawRectangleLinesEx((Rectangle){ px, py + 1, nw, ROW_H - 2 }, 2, CC_YELLOW);
            } else {
                DrawRectangleLines((int)px, (int)py + 1, (int)fmaxf(pw - 1, 2), ROW_H - 2,
                                   CC_INK_SOFT);
            }
        }
    }
    // playhead
    int ptick = cc_synth_tick();
    if (ptick >= 0) {
        float px = roll.x + ptick * m->pxPerTick - m->scrollX;
        if (px >= roll.x && px <= roll.x + roll.width)
            DrawRectangle((int)px, (int)roll.y, 2, (int)roll.height, CC_YELLOW);
    }
    // hover cell (hidden while rubber-banding)
    if (inRoll && !m->marq) {
        int snapped = (mtick / SNAP) * SNAP;
        DrawRectangleLinesEx((Rectangle){
            roll.x + snapped * m->pxPerTick - m->scrollX,
            roll.y + (HI_PITCH - mpitch) * ROW_H - m->scrollY,
            durTicks[m->durSel] * m->pxPerTick, ROW_H }, 1, CC_YELLOW);
    }
    // marquee rubber-band
    if (m->marq) {
        float ax = roll.x + m->marqTick * m->pxPerTick - m->scrollX;
        float ay = roll.y + (HI_PITCH - m->marqPitch) * ROW_H - m->scrollY;
        Rectangle mr = { fminf(ax, mp.x), fminf(ay, mp.y),
                         fabsf(mp.x - ax), fabsf(mp.y - ay) };
        DrawRectangleRec(mr, (Color){ 0xFF, 0xC5, 0x00, 40 });
        DrawRectangleLinesEx(mr, 1, CC_YELLOW);
    }
    EndScissorMode();

    // --- keys column ---
    DrawRectangleRec(keys, CC_PAPER_HI);
    BeginScissorMode((int)keys.x, (int)keys.y, (int)keys.width, (int)keys.height);
    for (int p = LO_PITCH; p <= HI_PITCH; p++) {
        float py = keys.y + (HI_PITCH - p) * ROW_H - m->scrollY;
        if (py + ROW_H < keys.y || py > keys.y + keys.height) continue;
        if (is_black_key(p))
            DrawRectangle((int)keys.x, (int)py, (int)(keys.width * 0.6f), ROW_H, CC_INK);
        if (p % 12 == 0) {
            DrawTextEx(app.font, TextFormat("C%d", p / 12 - 1),
                       (Vector2){ keys.x + keys.width - 26, py + 1 }, 13, 0, CC_INK);
            DrawLine((int)keys.x, (int)(py + ROW_H), (int)(keys.x + keys.width),
                     (int)(py + ROW_H), CC_INK_SOFT);
        }
        Rectangle kr = { keys.x, py, keys.width, ROW_H };
        if (CheckCollisionPointRec(mp, kr) && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
            cc_synth_preview(sg->tracks[m->track].patch, p);
    }
    EndScissorMode();
    DrawRectangle((int)(keys.x + keys.width - 2), (int)keys.y, 2, (int)keys.height, CC_INK);

    // --- tracks panel ---
    DrawRectangleRec(tracks, CC_PAPER_HI);
    DrawRectangle((int)(tracks.x + tracks.width - 2), (int)tracks.y, 2, (int)tracks.height, CC_INK);
    float ty = tracks.y + 8;
    for (int t = 0; t < sg->trackCount; t++) {
        Rectangle row = { tracks.x + 6, ty, tracks.width - 14, 52 };
        if (t == m->track) {
            DrawRectangleRec(row, CC_PAPER);
            DrawRectangleLinesEx(row, 2, CC_INK);
        }
        DrawTextEx(app.font, TextFormat("track %d", t + 1),
                   (Vector2){ row.x + 8, ty + 5 }, 15, 0, CC_INK_SOFT);
        if (ui_button((Rectangle){ row.x + 8, ty + 24, 80, 22 },
                      smfPatchNames[sg->tracks[t].patch], false)) {
            music_undo_push(m);
            sg->tracks[t].patch = (sg->tracks[t].patch + 1) % SMF_PATCHES;
            m->dirty = true;
        }
        DrawTextEx(app.font, TextFormat("%d", sg->tracks[t].noteCount),
                   (Vector2){ row.x + 98, ty + 27 }, 14, 0, CC_INK_SOFT);
        if (CheckCollisionPointRec(mp, (Rectangle){ row.x, ty, row.width, 22 }) &&
            IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            m->track = t;
            m->sel = -1;
            m->selCount = 0;
        }
        ty += 58;
    }
    if (sg->trackCount < SMF_MAX_TRACKS &&
        ui_button((Rectangle){ tracks.x + 6, ty, 62, 24 }, "+track", false)) {
        music_undo_push(m);
        memset(&sg->tracks[sg->trackCount], 0, sizeof(CcMTrack));
        sg->tracks[sg->trackCount].patch = sg->trackCount % SMF_PATCHES;
        m->track = sg->trackCount++;
        m->sel = -1;
        m->selCount = 0;
        m->dirty = true;
    }
    if (sg->trackCount > 1 &&
        ui_button((Rectangle){ tracks.x + 74, ty, 62, 24 }, "-del", false)) {
        music_undo_push(m);
        memmove(&sg->tracks[m->track], &sg->tracks[m->track + 1],
                (size_t)(sg->trackCount - m->track - 1) * sizeof(CcMTrack));
        sg->trackCount--;
        if (m->track >= sg->trackCount) m->track = sg->trackCount - 1;
        m->sel = -1;
        m->selCount = 0;
        m->dirty = true;
    }

    // --- top bar ---
    DrawRectangleRec(bar, CC_PAPER_HI);
    DrawRectangle((int)bar.x, (int)(bar.y + bar.height - 2), (int)bar.width, 2, CC_INK);
    float bx = bar.x + 8;
    if (ui_button((Rectangle){ bx, bar.y + 7, 70, 28 },
                  cc_synth_playing() ? "stop" : "play", cc_synth_playing())) {
        if (cc_synth_playing()) cc_synth_stop();
        else cc_synth_play(sg);
    }
    bx += 82;
    if (ui_button((Rectangle){ bx, bar.y + 7, 28, 28 }, "-", false) && sg->bpm > 40) {
        sg->bpm -= 5;
        m->dirty = true;
    }
    DrawTextEx(app.font, TextFormat("%d bpm", sg->bpm), (Vector2){ bx + 34, bar.y + 13 },
               16, 0, CC_INK);
    if (ui_button((Rectangle){ bx + 110, bar.y + 7, 28, 28 }, "+", false) && sg->bpm < 300) {
        sg->bpm += 5;
        m->dirty = true;
    }
    bx += 152;
    for (int i = 0; i < 5; i++) {
        if (ui_button((Rectangle){ bx, bar.y + 7, 52, 28 }, durNames[i], m->durSel == i))
            m->durSel = i;
        bx += 56;
    }
    if (ui_button((Rectangle){ bx, bar.y + 7, 56, 28 }, "loop", m->loop))
        m->loop = !m->loop;
    bx += 64;
    if (m->sel >= 0 && m->sel < sg->tracks[m->track].noteCount) {
        DrawTextEx(app.font, TextFormat("vel %d", sg->tracks[m->track].notes[m->sel].vel),
                   (Vector2){ bx + 2, bar.y + 13 }, 15, 0, CC_INK);
        bx += 72;
    }
    DrawTextEx(app.font, "shift-drag select  cmd C/X/V  up/dn vel  del  space play",
               (Vector2){ bx + 6, bar.y + 13 }, 13, 0, CC_INK_SOFT);
}

// autopilot: drop a few bars of notes and start playback for smoke shots
void cc_music_demo(CcMusic *m)
{
    static const int melody[8] = { 69, 72, 76, 72, 74, 77, 76, 72 };   // A-C-E arps
    music_undo_push(m);
    if (m->song.trackCount < 2) {
        m->song.tracks[m->song.trackCount].patch = 4;   // bass
        m->song.trackCount++;
    }
    for (int i = 0; i < 8; i++) {
        cc_song_add_note(&m->song, 0, i * SNAP * 2, SNAP, melody[i], 100);
        if (i % 2 == 0)
            cc_song_add_note(&m->song, 1, i * SNAP * 2, SNAP * 2, melody[i] - 24, 100);
    }
    m->dirty = true;
    cc_synth_play(&m->song);
}
