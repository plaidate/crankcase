// sfx.c — sfxr-style sound-effect designer; exports 44.1k 16-bit mono WAV
#include "crankcase.h"
#include "editor.h"
#include "raygui.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SFX_SR 44100

static const char *waveNames[5] = { "square", "saw", "sine", "tri", "noise" };
static const char *presetNames[7] =
    { "pickup", "laser", "explosion", "powerup", "hit", "jump", "blip" };

static const CcSfxParams presets[7] = {
    // wave  atk    sus    dec    freq   slide   vibD  vibS  duty
    { 0,     0.00f, 0.05f, 0.25f, 880,   1600,   0.0f, 0,    0.5f },   // pickup
    { 1,     0.00f, 0.10f, 0.12f, 1400, -4200,   0.0f, 0,    0.3f },   // laser
    { 4,     0.00f, 0.20f, 0.90f, 320,  -260,    0.4f, 9,    0.5f },   // explosion
    { 0,     0.01f, 0.30f, 0.35f, 440,   900,    0.3f, 14,   0.5f },   // powerup
    { 4,     0.00f, 0.03f, 0.12f, 700,  -1800,   0.0f, 0,    0.5f },   // hit
    { 0,     0.00f, 0.12f, 0.20f, 330,   700,    0.0f, 0,    0.4f },   // jump
    { 2,     0.00f, 0.03f, 0.06f, 1100,  0,      0.0f, 0,    0.5f },   // blip
};

void cc_sfx_init(CcSfx *s)
{
    memset(s, 0, sizeof *s);
    s->p = presets[0];
    s->rng = 0xC0FFEE42u;
    s->exportN = 1;
}

void cc_sfx_free(CcSfx *s)
{
    if (s->haveSound) UnloadSound(s->sound);
    memset(s, 0, sizeof *s);
}

static float frand(CcSfx *s)     // 0..1
{
    s->rng = s->rng * 1664525u + 1013904223u;
    return (float)(s->rng >> 8) / 16777216.f;
}

static short *sfx_render(const CcSfxParams *p, int *outFrames)
{
    float total = p->attack + p->sustain + p->decay;
    if (total < 0.02f) total = 0.02f;
    int frames = (int)(total * SFX_SR) + 1;
    short *buf = malloc((size_t)frames * sizeof(short));
    float phase = 0, freq = p->freq;
    unsigned rng = 0x12345u;
    for (int i = 0; i < frames; i++) {
        float t = (float)i / SFX_SR;
        freq = p->freq + p->slide * t;
        if (freq < 20) freq = 20;
        if (freq > 12000) freq = 12000;
        float fmod2 = freq;
        if (p->vibDepth > 0)
            fmod2 *= 1.f + p->vibDepth * 0.5f * sinf(6.2831853f * p->vibSpeed * t);
        phase += fmod2 / SFX_SR;
        if (phase >= 1.f) phase -= 1.f;
        float smp;
        switch (p->wave) {
            case 0: smp = phase < p->duty ? 1.f : -1.f; break;
            case 1: smp = 2.f * phase - 1.f; break;
            case 2: smp = sinf(phase * 6.2831853f); break;
            case 3: smp = phase < 0.5f ? 4.f * phase - 1.f : 3.f - 4.f * phase; break;
            default:
                rng = rng * 1664525u + 1013904223u;
                smp = (float)(int)(rng >> 8) / 8388608.f - 1.f;
                break;
        }
        float env;
        if (t < p->attack) env = p->attack > 0 ? t / p->attack : 1.f;
        else if (t < p->attack + p->sustain) env = 1.f;
        else env = 1.f - (t - p->attack - p->sustain) / (p->decay > 0 ? p->decay : 1e-4f);
        if (env < 0) env = 0;
        float v = smp * env * 0.6f;
        buf[i] = (short)(v * 32767.f);
    }
    *outFrames = frames;
    return buf;
}

void cc_sfx_play(CcSfx *s)
{
    if (!IsAudioDeviceReady()) InitAudioDevice();
    if (!IsAudioDeviceReady()) return;
    int frames;
    short *buf = sfx_render(&s->p, &frames);
    Wave w = { .frameCount = (unsigned)frames, .sampleRate = SFX_SR,
               .sampleSize = 16, .channels = 1, .data = buf };
    if (s->haveSound) UnloadSound(s->sound);
    s->sound = LoadSoundFromWave(w);
    s->haveSound = true;
    free(buf);
    PlaySound(s->sound);
}

static bool sfx_export(CcSfx *s)
{
    int frames;
    short *buf = sfx_render(&s->p, &frames);
    Wave w = { .frameCount = (unsigned)frames, .sampleRate = SFX_SR,
               .sampleSize = 16, .channels = 1, .data = buf };
    const char *root = app.project.open ? app.project.root : ".";
    for (int i = s->exportN; i < 1000; i++) {
        snprintf(s->lastExport, sizeof s->lastExport, "%s/sfx-%s-%02d.wav",
                 root, presetNames[s->preset], i);
        FILE *probe = fopen(s->lastExport, "rb");
        if (probe) { fclose(probe); continue; }
        s->exportN = i + 1;
        break;
    }
    bool ok = ExportWave(w, s->lastExport);
    free(buf);
    return ok;
}

static void sfx_mutate(CcSfx *s)
{
    CcSfxParams *p = &s->p;
    p->freq     *= 0.7f + 0.6f * frand(s);
    p->slide    += (frand(s) - 0.5f) * 800;
    p->sustain  *= 0.6f + 0.8f * frand(s);
    p->decay    *= 0.6f + 0.8f * frand(s);
    p->vibDepth  = frand(s) < 0.5f ? 0 : frand(s) * 0.6f;
    p->vibSpeed  = 4 + frand(s) * 16;
    p->duty      = 0.15f + frand(s) * 0.7f;
    if (frand(s) < 0.2f) p->wave = (int)(frand(s) * 5) % 5;
}

static float slider(Rectangle r, const char *label, float v, float lo, float hi)
{
    DrawTextEx(app.font, label, (Vector2){ r.x, r.y - 1 }, 14, 0, CC_INK_SOFT);
    Rectangle sr = { r.x + 92, r.y, r.width - 150, 18 };
    float out = v;
    GuiSlider(sr, NULL, NULL, &out, lo, hi);
    DrawTextEx(app.font, TextFormat("%.2f", out),
               (Vector2){ sr.x + sr.width + 8, r.y }, 14, 0, CC_INK);
    return out;
}

static bool ui_btn2(Rectangle r, const char *label, bool active)
{
    Vector2 m = GetMousePosition();
    bool hot = CheckCollisionPointRec(m, r);
    DrawRectangleRec(r, active ? CC_YELLOW : (hot ? CC_PAPER : CC_PAPER_HI));
    DrawRectangleLinesEx(r, 2, CC_INK);
    Vector2 sz = MeasureTextEx(app.font, label, 15, 0);
    DrawTextEx(app.font, label,
               (Vector2){ r.x + (r.width - sz.x) / 2, r.y + (r.height - sz.y) / 2 },
               15, 0, CC_INK);
    return hot && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
}

void cc_sfx_draw(CcSfx *s, Rectangle r)
{
    DrawRectangleRec(r, CC_PAPER);
    float x = r.x + 24, y = r.y + 20;
    CcSfxParams *p = &s->p;

    DrawTextEx(app.font, "SFX designer", (Vector2){ x, y }, 20, 0, CC_INK);
    y += 34;

    // preset row
    float bx = x;
    for (int i = 0; i < 7; i++) {
        float bw = MeasureTextEx(app.font, presetNames[i], 15, 0).x + 22;
        if (ui_btn2((Rectangle){ bx, y, bw, 28 }, presetNames[i], s->preset == i)) {
            s->preset = i;
            s->p = presets[i];
            cc_sfx_play(s);
        }
        bx += bw + 6;
    }
    y += 42;

    // wave row
    bx = x;
    DrawTextEx(app.font, "wave", (Vector2){ x, y + 5 }, 14, 0, CC_INK_SOFT);
    bx += 92;
    for (int i = 0; i < 5; i++) {
        float bw = MeasureTextEx(app.font, waveNames[i], 15, 0).x + 20;
        if (ui_btn2((Rectangle){ bx, y, bw, 26 }, waveNames[i], p->wave == i))
            p->wave = i;
        bx += bw + 6;
    }
    y += 40;

    float sw = fminf(560, r.width - 60);
    p->attack   = slider((Rectangle){ x, y, sw, 18 }, "attack",  p->attack, 0, 0.5f); y += 30;
    p->sustain  = slider((Rectangle){ x, y, sw, 18 }, "sustain", p->sustain, 0, 1.0f); y += 30;
    p->decay    = slider((Rectangle){ x, y, sw, 18 }, "decay",   p->decay, 0.01f, 2.0f); y += 30;
    p->freq     = slider((Rectangle){ x, y, sw, 18 }, "freq",    p->freq, 40, 3000); y += 30;
    p->slide    = slider((Rectangle){ x, y, sw, 18 }, "slide",   p->slide, -5000, 5000); y += 30;
    p->vibDepth = slider((Rectangle){ x, y, sw, 18 }, "vib depth", p->vibDepth, 0, 1); y += 30;
    p->vibSpeed = slider((Rectangle){ x, y, sw, 18 }, "vib speed", p->vibSpeed, 0, 30); y += 30;
    p->duty     = slider((Rectangle){ x, y, sw, 18 }, "duty",    p->duty, 0.1f, 0.9f); y += 40;

    if (ui_btn2((Rectangle){ x, y, 90, 32 }, "play", false)) cc_sfx_play(s);
    if (ui_btn2((Rectangle){ x + 100, y, 110, 32 }, "randomize", false)) {
        sfx_mutate(s);
        cc_sfx_play(s);
    }
    if (ui_btn2((Rectangle){ x + 220, y, 130, 32 }, "export WAV", false)) {
        if (sfx_export(s)) cc_console_log("exported %s", s->lastExport);
        else cc_console_log("export FAILED");
    }
    y += 44;
    if (s->lastExport[0])
        DrawTextEx(app.font, TextFormat("last: %s", s->lastExport),
                   (Vector2){ x, y }, 14, 0, CC_INK_SOFT);
    y += 24;
    float dur = p->attack + p->sustain + p->decay;
    DrawTextEx(app.font, TextFormat("length %.2fs   ~%d KB as 16-bit WAV",
               dur, (int)(dur * SFX_SR * 2 / 1024)),
               (Vector2){ x, y }, 14, 0, CC_INK_SOFT);

    // waveform preview
    Rectangle wf = { x, y + 26, fminf(700, r.width - 60), 90 };
    if (wf.y + wf.height < r.y + r.height) {
        DrawRectangleRec(wf, CC_PAPER_HI);
        DrawRectangleLinesEx(wf, 2, CC_INK);
        int frames;
        short *buf = sfx_render(p, &frames);
        int step = frames / (int)wf.width;
        if (step < 1) step = 1;
        float mid = wf.y + wf.height / 2;
        for (int i = 0; i < (int)wf.width - 2 && i * step < frames; i++) {
            float v = buf[i * step] / 32768.f;
            DrawLine((int)(wf.x + 1 + i), (int)mid, (int)(wf.x + 1 + i),
                     (int)(mid - v * (wf.height / 2 - 4)), CC_INK);
        }
        free(buf);
    }
}
