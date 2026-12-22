/* tv.h - Utility > Apps > TV: a PAL B/G receiver out of the FPGA's raw
 * samples (docs/TV.md). tv.c is the arithmetic alone, without the scope, so
 * that it runs on a PC as well (tests/tv).
 *
 * The samples come in runs (proll.c, dreq.run): a run is a few hundred
 * microseconds without a gap, then as much is left out. Every run is turned
 * into the picture's envelope (tv_env()), its sync pulses are found, and each
 * whole line in it goes to its place in the frame, which is known from the
 * vertical sync of an earlier run and the line period. So the picture is made
 * of bands of lines from different moments; a still one is whole after a few
 * fields. */
#pragma once
#include <stdint.h>

#define TV_W      600                    /* pixels across the picture (52 us) */
#define TV_H      576                    /* rows of a frame: both fields */
#define TV_LINES  625
#define TV_FH     15625.0                /* lines a second */
#define TV_FSC    4433618.75             /* PAL's colour subcarrier */
#define TV_SOUND  5.5e6                  /* B/G: the sound carrier above the picture's */
#define TV_ENV_MAX 40960                 /* envelope samples of one run, at most (a run of 81,920 samples) */

/* a notch among the envelope's pairs: zero e^jw, pole r e^jw (Q14); zr 0: none */
typedef struct { int zr, zi, pr, pi; } tv_notch_t;

typedef struct {
    uint32_t runs, lines, drawn;         /* runs and lines seen, lines put into the frame */
    uint32_t hsync, vsync, lost;         /* line syncs, vertical syncs; runs where the lines did not fit the timing */
    uint32_t colour;                     /* lines with a colour burst */
    float level;                         /* the sync tip, of the converter's half range (1.0: it fills it) */
    float snr;                           /* dB: sync height against the noise on the back porch */
} tv_stats_t;

typedef struct {
    /* set before tv_init(), or later */
    double fs;                           /* the input's sample rate */
    double fv;                           /* the picture's carrier, Hz (where it folds to is worked out from it) */
    int colour;                          /* 0: black and white */
    int swap;                            /* 1: red and blue change places in the pixels (the panel's order) */
    int bright, contrast, sat;           /* -100 .. 100, 0 as sent */
    /* what it knows */
    double fe, P;                        /* envelope samples a second; of a line (nominal at first, then measured) */
    double off;                          /* the picture's carrier from fs / 4 after folding, Hz */
    int mirror;                          /* 1: folded the other way round (the sound below the picture) */
    int scr, sci;                        /* the sound carrier as e^j w in the envelope's pairs, Q14: a zero is put there */
    tv_notch_t cn;                       /* without colour: a notch on the subcarrier */
    float cgain;                         /* how much of the subcarrier that leaves, against the picture's carrier */
    double cw;                           /* cos of the subcarrier's step, envelope samples */
    int W;                               /* the chroma's window, envelope samples */
    int dc16;                            /* the converter's zero, 16ths of a code */
    float tip, blank, noise;             /* envelope levels: sync tip, blanking; the back porch's spread */
    int vlock;                           /* 1: where line 1 lies is known */
    double v0;                           /* absolute envelope position where line 1 began (some frame) */
    double vlast;                        /* where the last vertical sync was seen */
    double tlast;                        /* the last run's start */
    int vsw;                             /* PAL: (line count since v0 + vsw) & 1 = 1 on lines with V turned round; -1 unknown */
    uint32_t field;                      /* fields so far, by the clock */
    /* the frame: rows of RGB565 */
    uint16_t pix[TV_H][TV_W];
    uint32_t age[TV_H];                  /* the field when each row was written */
    uint8_t dirty[TV_H];
    tv_stats_t st;
    /* scratch */
    int16_t env[TV_ENV_MAX + 16];
} tv_t;

void tv_init(tv_t *tv, double fs, double fv);
/* the converter's zero, from codes 0..255 (once in a while; the mean of a run is good) */
void tv_dc(tv_t *tv, const uint8_t *x, int n);
/* n samples of a run, starting at sample abs0 of the stream (abs0 even, n even and <= 2 * TV_ENV_MAX) */
void tv_run(tv_t *tv, const uint8_t *x, int n, uint64_t abs0);
/* envelope of the picture's carrier: e[k] = 16 |z| at input sample 2k, for a carrier near fs / 4, with a zero at
 * the sound carrier (sr, si: e^j w, Q14; 0, 0: none) and a notch nz (NULL: none). Returns n / 2 */
int tv_env(int16_t *e, const uint8_t *x, int n, int dc16, int sr, int si, const tv_notch_t *nz);
/* where a carrier at f folds to at fs: Hz from fs / 4, and 1 when its upper side band lies below it */
double tv_fold(double fs, double f, int *mirror);
/* the frame row that display row y of h shows (h rows from TV_H) */
static inline int tv_row(int y, int h) { return y * TV_H / h; }
/* a sample rate (250 MHz / div, div 8 .. 12) for a picture carrier at f Hz: where its channel folds into the
 * band around fs / 4 best; how far from fs / 4 the picture's carrier then lies (Hz, - when mirrored) */
int tv_pick(double f, int *div, double *off);
/* 1 when the whole picture with its colour fits at fs (else the colour is cut off: black and white only) */
int tv_fits(double fs, double f);
/* the same for a stream without gaps (250 MHz / 24 .. 31, 8 to 10.4 MSa/s): the picture without its colour, up to
 * bw Hz above its carrier (1.5 to 3.5 MHz), and the sound; -1 when no rate gives that */
int tv_pick_gapless(double f, int *div, double *off, double *bw);
/* Gapless at fs: how wide the picture is above its carrier f (and under it), Hz */
double tv_gap_width(double fs, double f, double *under);

/* ---------------------------------------------------------------- sound
 * FM at the sound carrier (the picture's + 5.5 MHz), straight out of the
 * samples: mixed down to 0 Hz and its rate cut in three steps (sums of 8,
 * CIC filters by r2 to 250 .. 420 kHz and by r3 to about 32 kHz), the frequency from
 * the angle between two pairs, 50 us de-emphasis. A stream without gaps gives
 * sound without gaps; runs give pieces, each run on its own (tv_snd_reset()). */
typedef struct {
    double fs, fd, rate;                 /* samples a second: in, at the discriminator, out */
    double fa;                           /* the sound carrier after folding, 0 .. fs / 2 */
    uint32_t ph, dph;                    /* its phase, Q32 */
    int sign;                            /* -1: folded the other way round, the deviation with it */
    int dc;                              /* the converter's zero, codes */
    int r2, r3, inv3, gain;              /* steps 2 and 3; 1 / r3^2 (Q16); the discriminator's scale (Q12) */
    int16_t cr[8], ci[8];                /* step 1: e^-jwj, j = 0 .. 7, Q14 (8 samples summed, then turned by the phase) */
    int32_t cr0, ci0;                    /* their sums (the zero's share) */
    uint32_t pk[8];                      /* ci << 16 | cr, a pair in one word (tv_snd_run()'s halves multiplied) */
    uint32_t a2[2][3], c2[2][3]; int k2; /* step 2 (CIC 3 by r2) */
    uint32_t a3[2], c3[2]; int k3;       /* step 3 (CIC 2 by r3) */
    int warm;                            /* outputs of step 2 still to throw away (the filters filling up) */
    uint16_t th;                         /* the last angle */
    int32_t de;                          /* de-emphasis, Q8 */
    int32_t hp;                          /* the mean (the carrier's offset): taken off, Q8 */
    int ade, ahp;                        /* their weights, Q15 */
    int32_t lo, hi;                      /* the deviation's range since tv_snd_level() (16384: 50 kHz) */
} tv_snd_t;

/* 0, or -1 when the sound carrier folds too near 0 or fs / 2 to be had */
int tv_snd_init(tv_snd_t *s, double fs, double fv);
/* before a run that does not follow on from the last samples */
void tv_snd_reset(tv_snd_t *s);
/* n samples (a multiple of 8) on from the last ones; up to max sound samples to out (16384: 50 kHz deviation), how
 * many */
int tv_snd_run(tv_snd_t *s, const uint8_t *x, int n, int16_t *out, int max);
/* the converter's zero for it (tv_t's dc16) */
static inline void tv_snd_dc(tv_snd_t *s, int dc16) { s->dc = (dc16 + 8) >> 4; }
/* the carrier's offset from where it should be, Hz (from the discriminator's mean) */
double tv_snd_offset(const tv_snd_t *s);

/* ------------------------------------------------------------ recordings
 * Runs as they came, in a file (tests/tv's "dump", dsomod tv bench): "TVR1",
 * fs and fv (doubles), flags (1: without gaps, 2: colour); then for each run
 * its first sample (uint64), its length (uint32) and its samples. Played
 * back through tv_run() and tv_snd_run(), timed */
typedef struct {
    int runs;
    uint64_t samples;
    double ns_pic, ns_snd;               /* processor time a sample: picture, sound */
    int sound;                           /* sound samples made (in pcm) */
} tv_bench_t;
int tv_replay(const char *path, tv_t *tv, tv_snd_t *snd, int16_t *pcm, int pcm_max, tv_bench_t *b);
#ifdef TV_PROF
#define TV_PROF_N 12                     /* the steps of tv_run(): zero, envelope, levels, pulses, lattice, lines, bursts, luminance, chroma, pixels */
extern int64_t tv_prof[TV_PROF_N];
#endif
