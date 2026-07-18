// synth.c — desktop audition synth: the midiplayer GM-lite bank on raylib audio.
// Recipes mirror midiplayer/source/patches.lua so what you hear in the IDE is
// as close as a desktop float mixer gets to the device sound engine.
#include "synth.h"
#include "raylib.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define SR 44100
#define STREAM_CHUNK 1024
#define MAX_VOICES 32

// patch -> {wave, attack, decay, sustain, release, volume}
// waves: 0 square, 1 saw, 2 sine, 3 triangle, 4 noise
typedef struct { int wave; float a, d, s, r, vol; } Recipe;
static const Recipe recipes[SMF_PATCHES] = {
    { 0, 0.005f, 0.10f, 0.55f, 0.08f, 0.20f },   // lead   (square)
    { 1, 0.000f, 0.12f, 0.15f, 0.05f, 0.24f },   // pluck  (saw)
    { 2, 0.050f, 0.10f, 0.70f, 0.20f, 0.11f },   // pad    (sine)
    { 2, 0.010f, 0.05f, 0.90f, 0.10f, 0.16f },   // organ  (sine)
    { 3, 0.002f, 0.08f, 0.70f, 0.03f, 0.32f },   // bass   (triangle)
    { 4, 0.000f, 0.08f, 0.00f, 0.02f, 0.40f },   // drums fallback
};

// drum kit: GM note -> {wave, decay, vol} (from patches.lua drumKit)
typedef struct { int note, wave; float decay, vol; } DrumVoice;
static const DrumVoice drums[] = {
    { 35, 2, 0.12f, 0.90f }, { 36, 2, 0.12f, 0.90f },
    { 38, 4, 0.09f, 0.50f }, { 39, 4, 0.07f, 0.45f }, { 40, 4, 0.06f, 0.42f },
    { 41, 3, 0.15f, 0.55f }, { 43, 3, 0.15f, 0.55f },
    { 45, 3, 0.12f, 0.50f }, { 47, 3, 0.12f, 0.50f },
    { 42, 4, 0.03f, 0.22f }, { 44, 4, 0.03f, 0.22f },
    { 46, 4, 0.18f, 0.22f }, { 49, 4, 0.35f, 0.28f }, { 51, 4, 0.20f, 0.20f },
};

typedef struct {
    bool on;
    int wave;
    float freq, phase;
    float a, d, s, r, vol;
    long age;               // samples since note-on
    long relAt;             // sample count when release starts (-1 = one-shot decay)
    unsigned rng;
} Voice;

typedef struct { long sample; long dur; int patch, pitch, vel; } SynthEv;

static struct {
    bool inited, ready, playing, loop;
    AudioStream stream;
    Voice voices[MAX_VOICES];
    SynthEv *evs;
    int evCount, evPos;
    long clock;             // samples since play start
    long endSample;
    int bpm;
} S;

static bool synth_init(void)
{
    if (S.inited) return S.ready;
    S.inited = true;
    InitAudioDevice();
    S.ready = IsAudioDeviceReady();
    if (!S.ready) return false;
    SetAudioStreamBufferSizeDefault(STREAM_CHUNK);
    S.stream = LoadAudioStream(SR, 32, 1);
    PlayAudioStream(S.stream);
    return true;
}

bool cc_synth_available(void) { return S.inited ? S.ready : true; }

void cc_synth_shutdown(void)
{
    if (S.inited && S.ready) {
        StopAudioStream(S.stream);
        UnloadAudioStream(S.stream);
        CloseAudioDevice();
    }
    free(S.evs);
    memset(&S, 0, sizeof S);
}

static float voice_sample(Voice *v)
{
    float smp;
    switch (v->wave) {
        case 0: smp = v->phase < 0.5f ? 1.f : -1.f; break;
        case 1: smp = 2.f * v->phase - 1.f; break;
        case 2: smp = sinf(v->phase * 6.2831853f); break;
        case 3: smp = v->phase < 0.5f ? 4.f * v->phase - 1.f : 3.f - 4.f * v->phase; break;
        default:
            v->rng = v->rng * 1664525u + 1013904223u;
            smp = (float)(int)(v->rng >> 8) / 8388608.f - 1.f;
            break;
    }
    v->phase += v->freq / SR;
    if (v->phase >= 1.f) v->phase -= 1.f;

    // ADSR (one-shot voices: attack/decay then die)
    float t = (float)v->age / SR;
    float env;
    if (v->relAt >= 0 && v->age >= v->relAt) {
        float level = v->s;
        if (t < v->a) level = v->a > 0 ? t / v->a : 1.f;
        else if (t < v->a + v->d)
            level = 1.f - (1.f - v->s) * (t - v->a) / (v->d > 0 ? v->d : 1e-6f);
        float rt = (float)(v->age - v->relAt) / SR;
        env = level * (1.f - rt / (v->r > 0 ? v->r : 1e-6f));
        if (env <= 0) { v->on = false; env = 0; }
    } else if (t < v->a) {
        env = v->a > 0 ? t / v->a : 1.f;
    } else if (t < v->a + v->d) {
        env = 1.f - (1.f - v->s) * (t - v->a) / (v->d > 0 ? v->d : 1e-6f);
    } else {
        env = v->s;
        if (v->s <= 0.f) {
            if (v->relAt < 0) v->on = false;    // one-shot finished its decay
            env = 0;
        }
    }
    v->age++;
    return smp * env * v->vol;
}

static void voice_start(int patch, int pitch, int vel, long durSamples)
{
    int slot = 0;
    long oldest = -1;
    for (int i = 0; i < MAX_VOICES; i++) {
        if (!S.voices[i].on) { slot = i; oldest = -1; break; }
        if (S.voices[i].age > oldest) { oldest = S.voices[i].age; slot = i; }
    }
    Voice *v = &S.voices[slot];
    memset(v, 0, sizeof *v);
    v->on = true;
    v->rng = 0x9E3779B9u ^ (unsigned)pitch * 2654435761u;

    if (patch == 5) {
        const DrumVoice *dv = NULL;
        for (size_t i = 0; i < sizeof drums / sizeof *drums; i++)
            if (drums[i].note == pitch) dv = &drums[i];
        int wave = dv ? dv->wave : 4;
        v->wave = wave;
        v->freq = (wave == 4) ? 100.f : 440.f * powf(2.f, (pitch - 69) / 12.f);
        v->a = 0;
        v->d = dv ? dv->decay : 0.08f;
        v->s = 0;
        v->r = 0.02f;
        v->vol = (dv ? dv->vol : 0.40f) * (vel / 127.f);
        v->relAt = -1;                       // one-shot: dies at end of decay
    } else {
        const Recipe *rc = &recipes[patch];
        v->wave = rc->wave;
        v->freq = 440.f * powf(2.f, (pitch - 69) / 12.f);
        v->a = rc->a; v->d = rc->d; v->s = rc->s; v->r = rc->r;
        v->vol = rc->vol * (vel / 127.f);
        v->relAt = durSamples > 0 ? durSamples : SR / 8;
    }
}

static long tick_to_sample(int tick, int bpm)
{
    return (long)((double)tick / SMF_TPQN * 60.0 / bpm * SR);
}

static int ev_cmp(const void *a, const void *b)
{
    long d = ((const SynthEv *)a)->sample - ((const SynthEv *)b)->sample;
    return d < 0 ? -1 : d > 0 ? 1 : 0;
}

void cc_synth_play(const CcSong *song)
{
    if (!synth_init()) return;
    cc_synth_stop();

    int total = 0;
    for (int t = 0; t < song->trackCount; t++) total += song->tracks[t].noteCount;
    free(S.evs);
    S.evs = malloc((size_t)(total ? total : 1) * sizeof(SynthEv));
    S.evCount = 0;
    S.bpm = song->bpm > 0 ? song->bpm : 120;
    for (int t = 0; t < song->trackCount; t++) {
        const CcMTrack *tr = &song->tracks[t];
        for (int i = 0; i < tr->noteCount; i++) {
            const CcNote *n = &tr->notes[i];
            long on = tick_to_sample(n->tick, S.bpm);
            long off = tick_to_sample(n->tick + n->len, S.bpm);
            S.evs[S.evCount++] = (SynthEv){ on, off - on, tr->patch, n->pitch,
                                            n->vel > 0 ? n->vel : 100 };
        }
    }
    qsort(S.evs, S.evCount, sizeof(SynthEv), ev_cmp);

    S.evPos = 0;
    S.clock = 0;
    S.endSample = tick_to_sample(cc_song_end_tick(song), S.bpm) + SR / 2;
    S.playing = true;
}

void cc_synth_set_loop(bool on) { S.loop = on; }

void cc_synth_stop(void)
{
    S.playing = false;
    for (int i = 0; i < MAX_VOICES; i++) S.voices[i].on = false;
}

bool cc_synth_playing(void) { return S.playing; }

int cc_synth_tick(void)
{
    if (!S.playing) return -1;
    return (int)((double)S.clock / SR * S.bpm / 60.0 * SMF_TPQN);
}

void cc_synth_preview(int patch, int pitch)
{
    if (!synth_init()) return;
    voice_start(patch, pitch, 100, SR / 4);
}

void cc_synth_pump(void)
{
    if (!S.inited || !S.ready) return;
    static float buf[STREAM_CHUNK];
    while (IsAudioStreamProcessed(S.stream)) {
        for (int i = 0; i < STREAM_CHUNK; i++) {
            if (S.playing) {
                while (S.evPos < S.evCount && S.evs[S.evPos].sample <= S.clock) {
                    SynthEv *e = &S.evs[S.evPos++];
                    voice_start(e->patch, e->pitch, e->vel, e->dur);
                }
                S.clock++;
                if (S.clock > S.endSample) {
                    if (S.loop && S.endSample > 0) { S.clock = 0; S.evPos = 0; }
                    else S.playing = false;
                }
            }
            float mix = 0;
            for (int vi = 0; vi < MAX_VOICES; vi++)
                if (S.voices[vi].on) mix += voice_sample(&S.voices[vi]);
            buf[i] = mix > 1.f ? 1.f : (mix < -1.f ? -1.f : mix);
        }
        UpdateAudioStream(S.stream, buf, STREAM_CHUNK);
    }
}
