/* fmh.h - FM radio out of short runs with short holes between them (ddch.h,
 * docs/SDR.md, "Short holes"). Pure C, integers for the samples: tests/sdr
 * runs it on a PC.
 *
 * Of each run a handful of points is known. How the signal's phase goes through
 * them says where it is in the run's middle (a) and how fast it turns there
 * (b); the pilot and the difference of left and right, which are in it as well,
 * are told from the sound by their place in the pilot's turn. The phase is
 * known but for whole turns, and how many of those went by in a hole follows
 * from how fast it turned before it and behind it: the hole is too short for a
 * programme to change much. So the phase is followed through all runs, and the
 * sound between them is known, not guessed.
 */
#pragma once
#include <stdint.h>

#define FMH_MAXM  24                    /* points a run */
#define FMH_OUT   3                     /* sound samples a run, at most .. */
static inline int fmh_out(double Tr) { return Tr > 66e-6 ? 3 : 2; }      /* .. and with runs of this distance */
#define FMH_W     4                     /* runs on each side that a sound sample is made of */
#define FMH_GO    512                   /* runs at a time */
#define FMH_KEEP  16

/* a run that was cut short to catch up lacks this many points at its start and at its end: they are zeros */
static inline int fmh_cut(int points) { return points < 7 ? 0 : points < 12 ? 1 : points / 6; }

typedef struct {                        /* a run's shape: what is made of its points, about the whole run's middle */
    int skip, m, mid;                   /* points that are missing at the start; that are there; the one of them next to the middle */
    int32_t wa[FMH_MAXM], wb[FMH_MAXM], w2c[FMH_MAXM], w2s[FMH_MAXM], w1c[FMH_MAXM], w1s[FMH_MAXM];      /* 2^-24 */
    double gc, gs, ka, kb, k2c, k2s;    /* what a pilot of 1 gives in x and y, a, b, c, s */
    int32_t qa, qb;                     /* the same for left less right, 2^-15: in a, b */
    int32_t inv[64];                    /* 2^-14: how much of it is seen, by the pilot's turn */
} fmh_shape_t;

typedef struct {
    /* fmh_plan() */
    int m, mirror;                      /* points a run; mirror: the pairs have the band turned round */
    fmh_shape_t s[2];                   /* whole; cut short */
    double dt, Tr;                      /* s from point to point, from run to run */
    int32_t od;                         /* the carrier's place, 1/65536 turn a point .. */
    int32_t oT;                         /* .. and 2^-20 turn a run */
    int out, grid;                      /* sound samples a run; lag[]'s steps in T */
    float lag[3][8 * 4 + 1];            /* the sound's covariances */
    /* fmh_weights() */
    double na, nb;                      /* noise of a and b over the sound's strength that the weights are for */
    int32_t wp[4 + 7], ws[FMH_OUT][4 * FMH_W + 2];                    /* 2^-14: the next phase; the sound */
    /* what goes on from call to call */
    int on, have;                       /* have: runs in keep[] */
    uint32_t th, dth;                   /* the pilot's turn at the next run, 2^-32; a run */
    double pc, ps, amp;                 /* the pilot as last found: in th's cosine, in its sine; its strength */
    int32_t fo; uint32_t acc;           /* the middle that is taken out of b, and of a up to now */
    double loud, sn;                    /* the sound's strength (Hz) and the noise, as seen lately */
    uint32_t a[FMH_KEEP + FMH_GO], u[FMH_KEEP + FMH_GO];              /* 2^-20 turn: a less the middle; the same with its whole turns */
    int32_t b[FMH_KEEP + FMH_GO], d[FMH_KEEP + FMH_GO];               /* 2^-20 turn a run; left less right */
    uint8_t ok[FMH_KEEP + FMH_GO];
} fmh_t;

typedef struct {
    double level, snr;                  /* the points' amplitude; dB, from how steady it is */
    double offset, dev, pilot;          /* Hz */
    double doubt;                       /* the share of the holes whose turns were not sure (a third of a turn and more off) */
    int missing, cut;                   /* runs that were not there (all their points 0); that were cut short */
} fmh_res_t;

/* points a run, their distance, a run's (s); off: the carrier's place in the pairs, Hz; 0 ok */
int fmh_plan(fmh_t *h, int points, double dt, double Tr, double off, int mirror);
/* n runs of h->m pairs each (under 16384), one after the other, a run that was lost as zeros. sound: fmh_out() samples a run, 2^-20 turn in T;
 * returns how many (the first call's are fewer: the last few runs wait for those behind them) */
int fmh_run(fmh_t *h, const int16_t *iq, int n, int32_t *sound, int max, fmh_res_t *r);
