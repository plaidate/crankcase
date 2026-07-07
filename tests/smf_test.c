// smf_test.c — headless tests for the song model and SMF read/write round-trip
#include "../src/smf.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails = 0;
#define CHECK(cond) do { \
        if (!(cond)) { fails++; printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); } \
    } while (0)

#define TMP "build/smf_test_tmp.mid"
#define DEMO "../midiplayer/source/songs/demo.mid"

int main(void)
{
    CcSong *a = malloc(sizeof *a), *b = malloc(sizeof *b);

    // model basics
    cc_song_init(a);
    CHECK(a->bpm == 120 && a->trackCount == 1);
    CHECK(cc_song_add_note(a, 0, 0, 480, 60, 100));
    CHECK(cc_song_add_note(a, 0, 480, 240, 64, 90));
    CHECK(!cc_song_add_note(a, 0, -1, 240, 64, 90));      // bad tick
    CHECK(!cc_song_add_note(a, 5, 0, 240, 64, 90));       // bad track
    CHECK(cc_song_end_tick(a) == 720);
    CHECK(cc_song_note_at(a, 0, 500, 64) == 1);
    CHECK(cc_song_note_at(a, 0, 500, 60) == -1);          // note 0 ended at 480
    cc_song_del_note(a, 0, 0);
    CHECK(a->tracks[0].noteCount == 1);
    CHECK(a->tracks[0].notes[0].pitch == 64);

    // multi-track round-trip incl. drums channel + patch names
    cc_song_init(a);
    a->bpm = 96;
    a->trackCount = 3;
    a->tracks[0].patch = 0;    // lead
    a->tracks[1].patch = 4;    // bass
    a->tracks[2].patch = 5;    // drums
    for (int i = 0; i < 16; i++) {
        cc_song_add_note(a, 0, i * 240, 240, 60 + (i % 12), 100);
        cc_song_add_note(a, 1, i * 480, 480, 40 + (i % 5), 80);
        cc_song_add_note(a, 2, i * 240, 120, (i % 2) ? 38 : 36, 110);
    }
    CHECK(cc_smf_write(a, TMP));
    CHECK(cc_smf_read(b, TMP));
    CHECK(b->bpm == 96);
    CHECK(b->trackCount == 3);
    for (int t = 0; t < 3; t++) {
        CHECK(b->tracks[t].patch == a->tracks[t].patch);
        CHECK(b->tracks[t].noteCount == a->tracks[t].noteCount);
        for (int i = 0; i < b->tracks[t].noteCount; i++) {
            CHECK(b->tracks[t].notes[i].tick == a->tracks[t].notes[i].tick);
            CHECK(b->tracks[t].notes[i].len == a->tracks[t].notes[i].len);
            CHECK(b->tracks[t].notes[i].pitch == a->tracks[t].notes[i].pitch);
            CHECK(b->tracks[t].notes[i].vel == a->tracks[t].notes[i].vel);
        }
    }
    remove(TMP);

    // real-world file: midiplayer's demo song (lead/pad/bass/drums at 120)
    FILE *f = fopen(DEMO, "rb");
    if (f) {
        fclose(f);
        CHECK(cc_smf_read(b, DEMO));
        CHECK(b->trackCount == 4);
        CHECK(b->bpm == 120);
        int total = 0;
        bool sawDrums = false;
        for (int t = 0; t < b->trackCount; t++) {
            total += b->tracks[t].noteCount;
            if (b->tracks[t].patch == 5) sawDrums = true;
        }
        CHECK(total > 100);
        CHECK(sawDrums);
        // write our normalized form and re-read: stable
        CHECK(cc_smf_write(b, TMP));
        CcSong *c = malloc(sizeof *c);
        CHECK(cc_smf_read(c, TMP));
        CHECK(c->trackCount == b->trackCount);
        for (int t = 0; t < c->trackCount; t++)
            CHECK(c->tracks[t].noteCount == b->tracks[t].noteCount);
        free(c);
        remove(TMP);
    } else {
        printf("smf_test: NOTE demo.mid not found, skipped real-file case\n");
    }

    free(a);
    free(b);
    if (fails == 0) { printf("smf_test: all tests passed\n"); return 0; }
    printf("smf_test: %d FAILURES\n", fails);
    return 1;
}
