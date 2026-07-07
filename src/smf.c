// smf.c — song model + Standard MIDI File read/write (no raylib deps)
#include "smf.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

const char *smfPatchNames[SMF_PATCHES] =
    { "lead", "pluck", "pad", "organ", "bass", "drums" };

// GM program used when writing each patch (drums live on channel 9 instead)
static const int patchProgram[SMF_PATCHES] = { 80, 27, 89, 19, 33, 0 };

void cc_song_init(CcSong *s)
{
    memset(s, 0, sizeof *s);
    s->bpm = 120;
    s->trackCount = 1;
}

int cc_song_end_tick(const CcSong *s)
{
    int end = 0;
    for (int t = 0; t < s->trackCount; t++)
        for (int i = 0; i < s->tracks[t].noteCount; i++) {
            const CcNote *n = &s->tracks[t].notes[i];
            if (n->tick + n->len > end) end = n->tick + n->len;
        }
    return end;
}

bool cc_song_add_note(CcSong *s, int track, int tick, int len, int pitch, int vel)
{
    if (track < 0 || track >= s->trackCount) return false;
    CcMTrack *tr = &s->tracks[track];
    if (tr->noteCount >= SMF_MAX_NOTES) return false;
    if (tick < 0 || len <= 0 || pitch < 0 || pitch > 127) return false;
    tr->notes[tr->noteCount++] = (CcNote){ tick, len, pitch, vel };
    return true;
}

void cc_song_del_note(CcSong *s, int track, int idx)
{
    if (track < 0 || track >= s->trackCount) return;
    CcMTrack *tr = &s->tracks[track];
    if (idx < 0 || idx >= tr->noteCount) return;
    memmove(&tr->notes[idx], &tr->notes[idx + 1],
            (size_t)(tr->noteCount - idx - 1) * sizeof(CcNote));
    tr->noteCount--;
}

int cc_song_note_at(const CcSong *s, int track, int tick, int pitch)
{
    if (track < 0 || track >= s->trackCount) return -1;
    const CcMTrack *tr = &s->tracks[track];
    for (int i = tr->noteCount - 1; i >= 0; i--) {
        const CcNote *n = &tr->notes[i];
        if (n->pitch == pitch && tick >= n->tick && tick < n->tick + n->len) return i;
    }
    return -1;
}

// --- reader ----------------------------------------------------------------------

typedef struct { const unsigned char *p, *end; } Rd;

// bounded primitives: a truncated file must fail gracefully, not over-read
static int rd_u32(Rd *r) { if (r->p + 4 > r->end) { r->p = r->end; return 0; } unsigned v = ((unsigned)r->p[0]<<24)|((unsigned)r->p[1]<<16)|((unsigned)r->p[2]<<8)|r->p[3]; r->p += 4; return (int)v; }
static int rd_u16(Rd *r) { if (r->p + 2 > r->end) { r->p = r->end; return 0; } int v = (r->p[0]<<8)|r->p[1]; r->p += 2; return v; }
static int rd_u8(Rd *r) { return r->p < r->end ? *r->p++ : 0; }

static int rd_vlq(Rd *r)
{
    int v = 0;
    for (int i = 0; i < 4 && r->p < r->end; i++) {
        int b = rd_u8(r);
        v = (v << 7) | (b & 0x7F);
        if (!(b & 0x80)) break;
    }
    return v;
}

static int patch_for(const char *name, int channel, int program)
{
    for (int i = 0; i < SMF_PATCHES; i++)
        if (name && strcasecmp(name, smfPatchNames[i]) == 0) return i;
    if (channel == 9) return 5;                              // drums
    if (program >= 32 && program <= 39) return 4;            // bass
    if (program >= 88 && program <= 95) return 2;            // pad
    if (program >= 16 && program <= 23) return 3;            // organ
    if (program >= 24 && program <= 31) return 1;            // pluck
    return 0;                                                // lead
}

bool cc_smf_read(CcSong *s, const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 14 || sz > 4 * 1024 * 1024) { fclose(f); return false; }
    unsigned char *data = malloc((size_t)sz);
    if (!data) { fclose(f); return false; }
    size_t got = fread(data, 1, (size_t)sz, f);
    fclose(f);
    if (got != (size_t)sz || memcmp(data, "MThd", 4) != 0) { free(data); return false; }

    Rd r = { data + 4, data + sz };
    int hlen = rd_u32(&r);
    rd_u16(&r);                     // format
    int ntrk = rd_u16(&r);
    int division = rd_u16(&r);
    // a malformed header length must not push the cursor outside the buffer
    if (division <= 0 || hlen < 6 || (long)hlen + 8 > sz) { free(data); return false; }
    r.p = data + 8 + hlen;

    cc_song_init(s);
    s->trackCount = 0;

    for (int t = 0; t < ntrk && r.p + 8 <= r.end; t++) {
        if (memcmp(r.p, "MTrk", 4) != 0) break;
        r.p += 4;
        int len = rd_u32(&r);
        if (len < 0 || r.p + len > r.end) len = (int)(r.end - r.p);   // truncated/malformed
        Rd tr = { r.p, r.p + len };
        r.p += len;

        CcMTrack cur;
        memset(&cur, 0, sizeof cur);
        char name[64] = "";
        int channel = -1, program = -1;
        long tick = 0;
        int status = 0;
        // pending note-ons: pitch -> start tick (channels folded together)
        int pendTick[128];
        int pendVel[128];
        for (int i = 0; i < 128; i++) pendTick[i] = -1;

        while (tr.p < tr.end) {
            tick += rd_vlq(&tr);
            if (tr.p >= tr.end) break;
            int b = *tr.p;
            if (b & 0x80) { status = b; tr.p++; }
            if (status == 0xFF) {                            // meta
                int type = rd_u8(&tr);
                int mlen = rd_vlq(&tr);
                if (mlen > tr.end - tr.p) mlen = (int)(tr.end - tr.p);   // clamp to available
                if (type == 0x51 && mlen == 3) {
                    int uspq = (tr.p[0]<<16)|(tr.p[1]<<8)|tr.p[2];
                    if (uspq > 0) s->bpm = (int)(60000000.0 / uspq + 0.5);
                } else if (type == 0x03 && mlen > 0) {
                    int n = mlen < 63 ? mlen : 63;
                    memcpy(name, tr.p, n);
                    name[n] = '\0';
                }
                tr.p += mlen;
                continue;
            }
            int hi = status & 0xF0, ch = status & 0x0F;
            if (hi == 0x90 || hi == 0x80) {
                // mask to 7 bits: a corrupt data byte must not index pend[] OOB
                int pitch = rd_u8(&tr) & 0x7F, vel = rd_u8(&tr) & 0x7F;
                if (channel < 0) channel = ch;
                if (hi == 0x90 && vel > 0) {
                    if (pendTick[pitch] < 0) { pendTick[pitch] = (int)tick; pendVel[pitch] = vel; }
                } else if (pendTick[pitch] >= 0) {
                    long scaled0 = (long)pendTick[pitch] * SMF_TPQN / division;
                    long scaled1 = tick * SMF_TPQN / division;
                    if (cur.noteCount < SMF_MAX_NOTES && scaled1 > scaled0)
                        cur.notes[cur.noteCount++] = (CcNote){ (int)scaled0,
                            (int)(scaled1 - scaled0), pitch, pendVel[pitch] };
                    pendTick[pitch] = -1;
                }
            } else if (hi == 0xC0) {
                program = rd_u8(&tr);
                if (channel < 0) channel = ch;
            } else if (hi == 0xD0) {
                tr.p += 1;
            } else if (hi == 0xA0 || hi == 0xB0 || hi == 0xE0) {
                tr.p += 2;
            } else if (status == 0xF0 || status == 0xF7) {   // sysex
                int mlen = rd_vlq(&tr);
                if (mlen > tr.end - tr.p) mlen = (int)(tr.end - tr.p);   // clamp to available
                tr.p += mlen;
            } else {
                break;                                        // lost sync
            }
        }

        if (cur.noteCount > 0 && s->trackCount < SMF_MAX_TRACKS) {
            cur.patch = patch_for(name[0] ? name : NULL, channel, program);
            s->tracks[s->trackCount++] = cur;
        }
    }
    free(data);
    if (s->trackCount == 0) s->trackCount = 1;
    return true;
}

// --- writer --------------------------------------------------------------------

typedef struct {
    unsigned char *d;
    size_t n, cap;
} Wr;

static void wr_bytes(Wr *w, const void *p, size_t n)
{
    if (w->n + n > w->cap) {
        while (w->n + n > w->cap) w->cap = w->cap ? w->cap * 2 : 4096;
        w->d = realloc(w->d, w->cap);
    }
    memcpy(w->d + w->n, p, n);
    w->n += n;
}

static void wr_u8(Wr *w, int v) { unsigned char b = (unsigned char)v; wr_bytes(w, &b, 1); }

static void wr_vlq(Wr *w, int v)
{
    unsigned char out[4];
    int n = 0;
    out[n++] = v & 0x7F;
    v >>= 7;
    while (v) { out[n++] = 0x80 | (v & 0x7F); v >>= 7; }
    while (n) wr_u8(w, out[--n]);
}

typedef struct { int tick; unsigned char ev[3]; } MidiEv;

static int ev_cmp(const void *a, const void *b)
{
    const MidiEv *ea = a, *eb = b;
    if (ea->tick != eb->tick) return ea->tick - eb->tick;
    // note-offs before note-ons at the same tick (clean retriggers)
    int offa = (ea->ev[0] & 0xF0) == 0x80, offb = (eb->ev[0] & 0xF0) == 0x80;
    return offb - offa;
}

static void write_chunk(FILE *f, const char *tag, const Wr *w)
{
    fwrite(tag, 1, 4, f);
    unsigned char b[4] = { w->n>>24, w->n>>16, w->n>>8, w->n };
    fwrite(b, 1, 4, f);
    fwrite(w->d, 1, w->n, f);
}

bool cc_smf_write(const CcSong *s, const char *path)
{
    FILE *f = fopen(path, "wb");
    if (!f) return false;

    unsigned char hdr[14] = { 'M','T','h','d', 0,0,0,6, 0,1, 0,
                              (unsigned char)(s->trackCount + 1),
                              SMF_TPQN >> 8, SMF_TPQN & 0xFF };
    fwrite(hdr, 1, 14, f);

    // meta track: 4/4 + tempo
    Wr meta = { 0 };
    wr_vlq(&meta, 0);
    wr_bytes(&meta, "\xff\x58\x04\x04\x02\x18\x08", 7);
    int uspq = (int)(60000000.0 / (s->bpm > 0 ? s->bpm : 120) + 0.5);
    wr_vlq(&meta, 0);
    unsigned char tempo[6] = { 0xFF, 0x51, 0x03,
        (unsigned char)(uspq>>16), (unsigned char)(uspq>>8), (unsigned char)uspq };
    wr_bytes(&meta, tempo, 6);
    wr_vlq(&meta, 0);
    wr_bytes(&meta, "\xff\x2f\x00", 3);
    write_chunk(f, "MTrk", &meta);
    free(meta.d);

    int nextCh = 0;
    for (int t = 0; t < s->trackCount; t++) {
        const CcMTrack *tr = &s->tracks[t];
        int ch = (tr->patch == 5) ? 9 : nextCh++;
        if (nextCh == 9) nextCh++;
        if (ch > 15) ch = 15;

        Wr w = { 0 };
        // track name = patch name (round-trip key)
        const char *pn = smfPatchNames[tr->patch];
        wr_vlq(&w, 0);
        wr_u8(&w, 0xFF); wr_u8(&w, 0x03); wr_vlq(&w, (int)strlen(pn));
        wr_bytes(&w, pn, strlen(pn));
        if (tr->patch != 5) {
            wr_vlq(&w, 0);
            wr_u8(&w, 0xC0 | ch);
            wr_u8(&w, patchProgram[tr->patch]);
        }

        MidiEv *evs = malloc((size_t)tr->noteCount * 2 * sizeof(MidiEv) + 1);
        int ne = 0;
        for (int i = 0; i < tr->noteCount; i++) {
            const CcNote *n = &tr->notes[i];
            evs[ne++] = (MidiEv){ n->tick,
                { (unsigned char)(0x90 | ch), (unsigned char)n->pitch,
                  (unsigned char)(n->vel > 0 ? n->vel : 100) } };
            evs[ne++] = (MidiEv){ n->tick + n->len,
                { (unsigned char)(0x80 | ch), (unsigned char)n->pitch, 0 } };
        }
        qsort(evs, ne, sizeof(MidiEv), ev_cmp);
        int last = 0;
        for (int i = 0; i < ne; i++) {
            wr_vlq(&w, evs[i].tick - last);
            wr_bytes(&w, evs[i].ev, 3);
            last = evs[i].tick;
        }
        free(evs);
        wr_vlq(&w, 0);
        wr_bytes(&w, "\xff\x2f\x00", 3);
        write_chunk(f, "MTrk", &w);
        free(w.d);
    }
    fclose(f);
    return true;
}
