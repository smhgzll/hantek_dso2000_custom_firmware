/* sdr.h - the receiver behind Apps > SDR: a station's I/Q pairs to sound
 * (FM with RDS, narrow FM, AM, USB, LSB, CW), and which sample rate hears it
 * best.
 * Pure C without phoenix or dsomod: tests/sdr runs it on a PC. The samples
 * go through integers only: the scope's CPU has no floating point unit.
 * docs/SDR.md.
 *
 * pairs (int16 I, Q; pdeep.c) -> mixer for what the FPGA reader's coarse one
 * left -> channel filter, every d1-th pair (r1) -> demodulator -> low-pass,
 * every d2-th value (rate) -> de-emphasis, gain -> int16 sound
 */
#pragma once
#include <stdint.h>
#include "spec_dsp.h"
#include "fmh.h"

enum { SDR_FM, SDR_NFM, SDR_AM, SDR_USB, SDR_LSB, SDR_CW, SDR_MODES };
extern const char *const SDR_NAMES[SDR_MODES];
extern const double SDR_BW[SDR_MODES];      /* the bandwidth a mode usually has, Hz */

#define SDR_MAXT1 256                       /* taps of the two filters */
#define SDR_MAXT2 512
#define SDR_BLOCK 2048                      /* pairs at a time */
#define SDR_CWTONE 700                      /* CW: a carrier at the tuned frequency sounds as this, Hz */

/* Gapless: the pieces follow each other without a gap, and what one call of
 * sdr_run() leaves (the filters' last pairs, the phases, the sound's middle)
 * the next one goes on with. on = 0: the first piece of a stream */
typedef struct {
    int on;
    uint32_t ph, ps;                        /* the mixer's and the side band's phase */
    int have, skip, nx, skx;                /* in bz, bx: what is kept, where the next output starts */
    int32_t li, lq;                         /* FM: the last pair (lite: li, its phase) */
    int64_t y, dc;                          /* de-emphasis; the sound's middle, << 16 */
    uint32_t u; int32_t v;                  /* runs: the sound sample behind the last known one, and that one's value */
    int32_t bz[SDR_BLOCK + SDR_MAXT1];
    int16_t bx[SDR_BLOCK + SDR_MAXT2] __attribute__((aligned(4)));
} sdr_cont_t;

/* a stream with parts left out (spec_shm.h, dreq.run): the pairs are runs of
 * SDR_RUNS_HOP * k of them, each started at a sound sample of its own (at[]).
 * The sound has every sample; those that nothing was received for lie on
 * straight lines, and marks[] says which ones are real: first sample, how many */
#define SDR_RUNS_HOP 8                      /* pairs a sound sample */
typedef struct {
    int n, pairs;                           /* runs; pairs in each */
    const uint32_t *at;
    int16_t (*marks)[2]; int nmarks, max;
    uint32_t from;                          /* the first sample of this call, on the runs' own scale */
} sdr_runs_t;

typedef struct {
    int mode;
    double fs;                              /* pairs a second */
    double bw;                              /* Hz, the whole channel (USB, LSB: the side band) */
    double off;                             /* where the carrier is in the pairs, Hz from their middle */
    int mirror;                             /* the pairs have the band turned round (an odd fold) */
    double deemph;                          /* s; 0 none */
    int lite;                               /* FM with cont only: a third of the work, for a stream (sdr.c, fm_lite()) */
    int hifi;                               /* lite: 15 kHz of sound, not 13 */
    int clean;                              /* lite: the pairs hold the station and nothing beside it: no filter before the demodulator */
    /* from sdr_plan() */
    int d1, n1, d2, n2;
    int16_t h1[SDR_MAXT1] __attribute__((aligned(4))), h2[2][SDR_MAXT2] __attribute__((aligned(4)));      /* Q15 in sum; h2[1]: one place later (fir16.h) */
    double r1, rate;                        /* after the filter; of the sound */
    double shift;                           /* USB, LSB: the side band's middle, Hz */
    void (*tick)(void);                     /* called every SDR_BLOCK pairs (the job's keys), or NULL */
    sdr_cont_t *cont;                       /* NULL: each call is a piece of its own; else Gapless */
    sdr_runs_t *runs;                       /* lite with cont: runs, not a stream without gaps; or NULL */
    fmh_t *holes;                           /* the same for short holes: the pairs are fmh.h's points, planned by sdr_plan() from points
                                             * and Tr, the period (fs: the points that a second has room for, 1 / their distance); or NULL */
    int points; double Tr;
} sdr_t;

typedef struct {
    int n;                                  /* sound samples */
    double level;                           /* the carrier's (SSB: the band's) amplitude, in units of the pairs, rms over the piece */
    double snr;                             /* dB in the channel, from how steady an FM carrier is; AM, SSB: NAN */
    double offset;                          /* FM: the carrier's frequency from the tuned one, Hz */
    double dev;                             /* FM: peak deviation, Hz (98 % of the samples) */
    double pilot;                           /* FM: deviation of the 19 kHz pilot, Hz; 0 none */
    double depth;                           /* AM: 0 .. 1 and more */
    double peak;                            /* the sound before the gain: Hz of deviation, or units of the pairs */
    int missing, cut;                            /* short holes: runs that were not read in time */
    double doubt;                           /* short holes: the share of them whose turns were not sure (fmh.h); a third: nothing was */
} sdr_res_t;

/* takes an FM station's signal before the sound's filter, for RDS (rds.h): x
 * in 1/65536 turns a sample at r1 */
typedef void (*sdr_mpx_t)(void *arg, const int16_t *x, int n);

/* the filters for p->mode, fs, bw, off, mirror, deemph; 0 ok, -1: fs is too
 * low for the bandwidth */
int sdr_plan(sdr_t *p);

/* n pairs to sound; at most max samples. gain (in and out): the sound's
 * volume from piece to piece, 0 at the start. tmp: room for the sound before
 * the gain, max values. With p->cont the sound goes on from the last call:
 * no fade, the middle is followed (20 Hz) instead of taken out a piece at a
 * time, and the gain moves to its new value along the piece */
int sdr_run(const sdr_t *p, const int16_t *iq, int n, int16_t *pcm, int32_t *tmp, int max, double *gain, sdr_res_t *r,
            sdr_mpx_t mpx, void *arg);
/* Gapless: the pairs come 2^dj times smaller from now on (a stronger signal);
 * what the stream keeps and the gain go with them, so the sound stays as loud */
void sdr_cont_scale(const sdr_t *p, int dj, double *gain);

/* Which rate: the scope has no filter in front of its converter, so at a low
 * rate (a long piece) everything at k fs +- f falls onto the station. p: power
 * in bins of df from 0 Hz, taken at a rate that folds nothing important.
 * Returns the station's power over all that falls onto it, dB, and noise with
 * it (the bins under the noise floor are in p as well) */
double sdr_fold(const float *p, int nbins, double df, double fc, double bw, double fs);

/* the record for a station: memory depth, time base and what the FPGA's reader
 * does with it. p, nbins, df: as for sdr_fold(); per: seconds that reading a
 * sample takes; how: SDR_AUTO, longer pieces that may be less clean, or the
 * cleanest. The one with the most sound for the time that it takes, less what
 * falls onto the station. anydiv: the FPGA can be told any whole divider of
 * 250 MHz (spec_shm.h, dreq.div), so there is a rate for nearly every station
 * where nothing strong falls onto it */
enum { SDR_AUTO, SDR_LONG, SDR_CLEAN, SDR_SMOOTH, SDR_GAPLESS, SDR_HOWS };     /* SMOOTH: the most sound for the time, much less clean; GAPLESS: sdr_gapless() */
typedef struct {
    int depth;                              /* points */
    double tdiv, fs;                        /* s/div, samples a second */
    int n, m, d2;                           /* samples read; ddc.h's factors (d2 up to 1024) */
    uint32_t step;
    double t, fold;                         /* seconds of sound; dB over the rest */
    double out;                             /* pairs a second */
    int div;                                /* the rate is 250 MSa/s by this, not the one that goes with depth and tdiv; 0: it is that */
    int wide;                               /* sdr_gapless(): mixed by ddcw.h, with so many blocks of eight samples in its table; 0: ddc.h */
    double mid;                             /* sdr_gapless(): the middle of the pairs' band in the sampled one, Hz */
    int period, hop, half, points;          /* sdr_gapless(): short holes (ddch.h): a run of `run` samples every `period`, its points; 0: not so */
    int16_t taps[16];
    int run, unit;                          /* sdr_gapless(): faster than the wire: only runs of so many samples, each at a multiple of unit; 0: all */
    double share, clean;                    /* of the time that is received then (else 1); how clean the sound should be, dB */
} sdr_rec_t;
/* what the scope really took for a setting, when it is another rate than that expected: sdr_choose() goes by it from then on */
void sdr_rate_is(int depth, double tdiv, double fs);
int sdr_choose(const float *p, int nbins, double df, double fc, double bw, int mode, int how, double per, int anydiv, sdr_rec_t *r);
/* Gapless: no record, a stream (proll.c reads the FPGA's ring in roll mode as
 * it is written) at 250 MHz / r->div, at most fsmax: the divider where the
 * least falls onto the station, and ddc.h's factors for it. Or a faster one, up
 * to fswide (0: none), mixed by ddcw.h (r->wide), when less falls onto the
 * station there. Or, up to fsrun (0: none; FM only), one that is faster than
 * the wire, with short parts left out (r->run). r->depth, tdiv, n, t are 0.
 * -1: none */
/* how clean FM radio's sound is, dB, less what its ticks cost: the others on its place so far below it, that part of it received */
double sdr_clean(double fold, double share);
/* the same with short holes */
double sdr_clean_holes(double fold, double share);
/* skip: a bit for each divider under 64 not to take; holes: the scope can read short runs in a row (dsomod_ring.ko): instead of the fast
 * streams, whole or with parts left out */
int sdr_gapless(const float *p, int nbins, double df, double fc, double bw, int mode, double fsmax, double fswide, double fsrun, int holes, uint64_t skip, sdr_rec_t *r);
/* the fast stream at 250 MHz / div for this station (without fold); -1: too slow for the bandwidth */
int sdr_wide_plan(double fc, double bw, int mode, int div, sdr_rec_t *r);
/* the same with parts left out (without fold and clean) */
int sdr_runs_plan(double fc, double bw, int mode, int div, sdr_rec_t *r);
/* the same with short holes: r->period, run, hop, taps */
int sdr_holes_plan(double fc, double bw, int mode, int div, int dense, sdr_rec_t *r);
/* ddcw.h's table for r->wide: its words (blocks * 10) */
void sdr_wide_table(const sdr_rec_t *r, int32_t *tab);
/* the record that shows lo..hi for t seconds at a rate under twice that (a
 * long record has 250 MSa/s at most): the range folds down, between two
 * multiples of fs / 2, where the least falls onto it. p, nbins, df: as for
 * sdr_fold(). r is for the folded range; a frequency f of it is *base + f or,
 * *mirror, *base - f. -1: none is long enough */
int sdr_look(const float *p, int nbins, double df, double lo, double hi, double t, spd_rec_t *r, double *base, int *mirror);
/* ddc.h's factors for a decimation of d at most; returns what they make */
int sdr_split(int d, int *m, int *d2);

/* stations between lo and hi: p are bins of df, the first one at f0. One
 * channel of bw every step from base on, its middle mid away from the
 * station's frequency (a side band); those at least min_db over the quiet
 * ones, the strongest of its neighbours (of several as strong the middle
 * one). Two bins apart is one station. Returns how many, low to high */
typedef struct { double f, p, db, q; } sdr_st_t;   /* p: power in the units of p; db: over the quiet channels; q: sdr_band()'s, else 0 */
int sdr_stations(const float *p, int nbins, double f0, double df, double lo, double hi, double base, double step, double bw,
                 double mid, double min_db, sdr_st_t *st, int max);

/* The stations of a band that may be full (FM radio: one every 200 kHz), out of a spectrum with bins well under a channel and many
 * looks in it. There may be no quiet channel, so what counts is not how far one stands out: a station is stronger than what is a
 * step beside it, and there is a rate (250 MSa/s by 8 to 31) at which it is heard over all that folds onto it: q dB at the best
 * one, at least min_q. Returns how many */
int sdr_band(const float *p, int nbins, double df, double lo, double hi, double base, double step, double bw, double min_q, sdr_st_t *st, int max);

/* fc's place after sampling at fs; *mirror: the band is turned round */
double sdr_alias(double fc, double fs, int *mirror);

/* atan2 in 1/65536 turns, |error| < 1/65536 turn; for the tests */
int sdr_atan2(int32_t y, int32_t x);
/* the quicker one of the streams, at most 16 bits: |error| < 20/65536 turn */
int sdr_phase(int32_t y, int32_t x);
