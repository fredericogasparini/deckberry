/* The tempo of the RMX (handoff/rmx/roll/rx3_rmx_tempo.h, rx3_rmx_onset.h) on made-up music: a groove, a build-up of snare
   rolls and noise, the drop.
     gcc -O2 -Wall -Wno-unused-function -o /tmp/test-tempo pc/test-tempo.c -lm && /tmp/test-tempo
   With a raw recording (s16 stereo, 44.1 kHz) and its tempo x 100 it says how much of it was heard wrong:
     tail -c +45 REC001.WAV | /tmp/test-tempo 12700 */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include "../handoff/rmx/roll/rx3_rmx_onset.h"
#include "../handoff/rmx/roll/rx3_rmx_layers.h"

#define R 44100
static struct rmxt_state T;
static struct rmxn_state N;
static float *buf;
static long len;

static double noise(void) { return rand() / (double)RAND_MAX * 2 - 1; }
enum { KICK, SNARE, HAT };
static void hit(double t, int kind, double g)
{
    long a = t * R, n = kind == KICK ? R / 4 : kind == SNARE ? R / 6 : R / 25;
    double low = 0;
    for (long i = 0; i < n && a + i < len; i++) {
        double x = i / (double)R, v, w = noise();
        low += .5 * (w - low);
        if (kind == KICK) v = sin(2 * M_PI * (50 * x + 6 * (1 - exp(-x * 30)))) * exp(-x * 14);
        else if (kind == SNARE) v = (.6 * w + .5 * sin(2 * M_PI * 190 * x)) * exp(-x * 22);
        else v = (w - low) * exp(-x * 90);
        buf[a + i] += g * v;
    }
}

/* 32 beats of groove, 64 of build-up (rolls of 1, 2, 4 and 8 a beat), 16 of drop. */
static void song(double bpm)
{
    double b = 60 / bpm;
    len = R * b * 112;
    free(buf);
    buf = calloc(len, sizeof *buf);
    for (int i = 0; i < 112; i++) {
        double t = i * b, up = (i - 32) / 64.;
        if (i < 32 || i >= 96) {
            hit(t, KICK, .8); hit(t + b / 2, HAT, .3);
            if (i & 1) hit(t, SNARE, .4);
            for (int k = 0; k < 4; k++) hit(t + k * b / 4, HAT, .12);
        } else {
            int d = 1 << (i - 32) / 16;
            for (int k = 0; k < d; k++) hit(t + k * b / d, SNARE, .25 + .35 * up);
            for (int k = 0; k < 4; k++) if ((i * 4 + k) % 3 == 0) hit(t + k * b / 4, HAT, .4);
            for (long k = t * R; k < (t + b) * R && k < len; k++) buf[k] += .15 * up * noise();
        }
    }
}

static void block(const float *io, unsigned int deck) { rmxn_assist(&N, deck); rmxn_process(&N, &T, io, 128); }
static void reset(void) { rmxt_reset(&T, R); rmxn_reset(&N, R); }

/* Plays the song; after 4 s every reading must be `want`, for the roll and for the grid. */
static void play(unsigned int deck, unsigned int want)
{
    float io[256];
    for (long i = 0; i + 128 <= len; i += 128) {
        for (int k = 0; k < 128; k++) io[2 * k] = io[2 * k + 1] = buf[i + k] * .5f;
        block(io, deck);
        if (i < 4 * R) continue;
        unsigned int src, p = rmxt_pick(&T, deck, &src), g = T.pub_grid_bpm100;
        if (!rmxt_agrees(p, want) || (g && !rmxt_agrees(g, want)) || (deck && (p != want || (g && g != want)))) {
            printf("FAIL: at %.1f s, deck %u: %u, grid %u, should be %u\n", i / (double)R, deck, p, g, want);
            exit(1);
        }
    }
}

/* An OVERDUB loop of four snares on a grid that moves a few frames either way at every block: each is heard once a bar. */
static void loop_on_a_moving_grid(void)
{
    static struct rmxy y;
    static const int16_t click[2] = {32767, 32767};
    struct rmxy_sound sounds[RMXY_SOUNDS];
    const unsigned int beat = 20835, block = 64;
    for (int i = 0; i < 4; i++) { sounds[i].frames = click; sounds[i].length = 1; }
    rmxy_reset(&y);
    y.grid_unit = beat;
    y.bar = y.edge_bar = 4 * beat; y.synced = 1; y.hits = 4;
    for (unsigned int i = 0; i < 4; i++) { y.hit_at[i] = i * beat; y.hit_sound[i] = 1; }
    long heard = 0, n = 0;
    for (int passed = 0; n < 400L * beat; n += block, passed++) {
        float io[2 * 64] = {0};
        y.grid_rem = (n + 40 + rand() % 41 - 20) % beat;
        rmxy_process(&y, sounds, 0, 4 * beat, io, block);
        for (unsigned int i = 0; i < block; i++) heard += io[2 * i] != 0;
    }
    if (labs(heard - 400) > 1) { printf("FAIL: the loop played %ld hits, should be 400\n", heard); exit(1); }
}

/* The grid under a steady groove: after 8 s no beat moves by more than 3 ms from one to the next. */
static void steady_grid(void)
{
    float io[256];
    song(126);
    reset();
    double was = 0, beat = 60. / 126 * R;
    for (long i = 0; i + 128 <= len && i < 32 * beat; i += 128) {
        for (int k = 0; k < 128; k++) io[2 * k] = io[2 * k + 1] = buf[i + k] * .5f;
        rmxn_force(&N, 12600);
        block(io, 0);
        double at = fmod(i + 128 - (double)T.pub_since, beat), d = fabs(at - was);
        if (d > beat / 2) d = beat - d;
        if (i > 8 * R) assert(d < .003 * R);
        was = at;
    }
}

int main(int argc, char **argv)
{
    unsigned int src;
    if (argc > 1) {
        unsigned int want = rmxt_fold(atoi(argv[1]));
        short s[256];
        float io[256];
        long n = 0, wrong = 0, blink = 0;
        reset();
        while (fread(s, 4, 128, stdin) == 128) {
            for (int i = 0; i < 256; i++) io[i] = s[i] / 32768.f;
            block(io, 0);
            n++;
            wrong += !rmxt_agrees(rmxt_pick(&T, 0, &src), want);
            blink += !T.pub_locked || T.pub_weak;
        }
        printf("wrong %.1f %%, blinking %.1f %% of %.0f s\n", 100. * wrong / n, 100. * blink / n, n * 128. / R);
        return 0;
    }
    for (int bpm = 92; bpm <= 178; bpm += 3) { song(bpm); reset(); play(0, bpm * 100); }

    /* The MASTER deck's number is used whatever is heard, its half-time analysis doubled. */
    song(100);
    reset(); play(12700, 12700);
    reset(); play(6350, 12700);
    assert(rmxt_pick(&T, 0, &src) && src == RMXT_AUTO);

    /* Silence: the last tempo heard is held, and the lock is gone (the number blinks). */
    reset(); play(0, 10000);
    static const float quiet[256];
    for (int i = 0; i < 3 * R / 128; i++) block(quiet, 0);
    assert(!T.pub_locked && rmxt_agrees(rmxt_pick(&T, 0, &src), 10000) && src == RMXT_AUTO);
    /* Another song then replaces it. */
    song(128);
    play(0, 12800);

    /* Another song with no silence between, one at 4/3 of the other's tempo too: heard within 12 s. */
    static const int pair[][2] = {{128, 96}, {96, 128}, {126, 132}, {140, 100}, {124, 174}};
    for (unsigned int k = 0; k < sizeof pair / sizeof *pair; k++) {
        song(pair[k][0]); reset(); play(0, pair[k][0] * 100);
        song(pair[k][1]);
        float io[256];
        long right = 0;                                  /* since when it has been right, at the end */
        for (long i = 0; i + 128 <= 15 * R; i += 128) {
            for (int j = 0; j < 128; j++) io[2 * j] = io[2 * j + 1] = buf[i + j] * .5f;
            block(io, 0);
            if (!rmxt_agrees(rmxt_pick(&T, 0, &src), pair[k][1] * 100)) right = i;
        }
        if (getenv("TIMES")) printf("%d then %d: %.1f s\n", pair[k][0], pair[k][1], right / (double)R);
        if (right > 12 * R) { printf("FAIL: %d then %d\n", pair[k][0], pair[k][1]); return 1; }
    }

    loop_on_a_moving_grid();
    steady_grid();

    /* The octave: kept a little past the edges, not further. */
    assert(rmxt_fold_near(9010, 0) == 9010 && rmxt_fold_near(8990, 9010) == 8990 && rmxt_fold_near(8800, 8990) == 17600);
    assert(rmxt_fold_near(9010, 17980) == 18020 && rmxt_fold_near(9200, 18020) == 9200 && rmxt_fold_near(17400, 12800) == 17400);
    puts("test-tempo: ok");
    return 0;
}
