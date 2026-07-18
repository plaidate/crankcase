// synth.h — desktop audition synth: GM-lite patch bank over a raylib AudioStream
#pragma once
#include "smf.h"
#include <stdbool.h>

bool cc_synth_available(void);              // audio device came up
void cc_synth_pump(void);                   // call once per frame from the main loop
void cc_synth_play(const CcSong *song);     // copies the song; starts at tick 0
void cc_synth_set_loop(bool on);            // wrap to tick 0 at song end when on
void cc_synth_stop(void);
bool cc_synth_playing(void);
int  cc_synth_tick(void);                   // current playback tick (for the playhead)
void cc_synth_preview(int patch, int pitch);// one-shot note audition
void cc_synth_shutdown(void);
