// smf.h — song model + Standard MIDI File read/write (no raylib deps)
// Conventions match the midiplayer module: format 1, 480 TPQN, one track per
// part with its own channel, drums on channel 10 (index 9), track-name meta
// carries the GM-lite patch name (lead/pluck/pad/organ/bass/drums).
#pragma once
#include <stdbool.h>

#define SMF_TPQN        480
#define SMF_MAX_TRACKS  8
#define SMF_MAX_NOTES   1024
#define SMF_PATCHES     6

extern const char *smfPatchNames[SMF_PATCHES];   // lead pluck pad organ bass drums

typedef struct {
    int tick, len;      // start / duration in ticks
    int pitch, vel;     // MIDI note number / velocity 1-127
} CcNote;

typedef struct {
    int patch;          // index into smfPatchNames
    int noteCount;
    CcNote notes[SMF_MAX_NOTES];
} CcMTrack;

typedef struct {
    int bpm;
    int trackCount;
    CcMTrack tracks[SMF_MAX_TRACKS];
} CcSong;

void cc_song_init(CcSong *s);                    // 120 bpm, one lead track
int  cc_song_end_tick(const CcSong *s);          // last note-off tick
bool cc_song_add_note(CcSong *s, int track, int tick, int len, int pitch, int vel);
void cc_song_del_note(CcSong *s, int track, int idx);
int  cc_song_note_at(const CcSong *s, int track, int tick, int pitch); // -1 if none

bool cc_smf_read(CcSong *s, const char *path);
bool cc_smf_write(const CcSong *s, const char *path);
