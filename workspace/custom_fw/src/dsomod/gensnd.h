/* gensnd.h - the receiver's sound out of the signal generator (docs/SDR.md,
 * "Sound at GEN OUT"): which quarter of the generator's wave table is written
 * when, and with what. No hardware in here: pgen.c does the writing, and
 * tests/sdr/gen_host.c plays it against a generator made of numbers.
 *
 * The generator repeats a table of 4096 points. It may be written while it
 * plays, 1024 points at a time and in order. So the sound goes round in it:
 * each quarter is written again after it was played. The table is played at
 * the sound's own rate, 8 times a second or so, and where the generator is in
 * it is known from the clock: it starts with the first point.
 *
 * Quarter k (counted from the start, not from the table's beginning) plays
 * from point 1024 k on. Its place in the table is free from 1024 (k - 3) on,
 * and it is written GS_WAIT points later: 20 ms at 32 kHz for the clock to be
 * wrong one way, 76 ms the other way or for whoever has the port.
 *
 * With no stream out of the FPGA (the sound is an RTL-SDR stick's) nothing
 * tells its clock: then GS_FREE, at 40 kHz 29 ms one way and 48 ms the other,
 * and now and then it starts again, where the sound is quiet
 * (gs_quiet(), gs_again()), before the two clocks are too far apart. */
#pragma once
#include <stdint.h>

#define GS_Q      1024                   /* points of a quarter */
#define GS_WAIT   640
#define GS_FREE   1152
#define GS_RING   (1u << 17)             /* spec_shm.h's gs_pcm: 3.3 s at 39 kHz */
#define GS_SEGS   8                      /* the last changes of the rate */

typedef struct {                         /* what the receiver gives */
    const volatile int16_t *pcm;         /* GS_RING samples */
    uint32_t w;                          /* written so far */
    uint32_t flush;                      /* all before this one is of no use any more */
    uint32_t pre;                        /* so many have to be there before it begins */
    uint32_t nseg;                       /* rates so far: sample seg_at[i % GS_SEGS] was the first with seg_rate[] (mHz) */
    const volatile uint32_t *seg_at, *seg_rate;
} gs_in_t;

typedef struct {
    double p;                            /* points played since the start */
    double rate, next;                   /* points a second; next: this rate from now on (the caller writes it, then sets both), 0 none */
    uint32_t k;                          /* the quarter that is written next */
    uint32_t still;                      /* from this quarter on nothing but zeros was written */
    uint32_t rd;                         /* the next sample to take */
    int run, last, err;
    uint32_t under, late;                /* it ran dry; quarters that came too late */
    int wait;                            /* GS_WAIT or GS_FREE */
    uint32_t from[8]; int loud[8];       /* of the last quarters: their first sample, how loud they are */
    double usual;                        /* how loud it is on the average */
} gs_t;

static inline double gs_rate_at(const gs_in_t *in, uint32_t at)
{
    uint32_t n = in->nseg, lo = n > GS_SEGS ? n - GS_SEGS : 0;
    for (uint32_t i = n; i > lo; i--) if ((int32_t)(at - in->seg_at[(i - 1) % GS_SEGS]) >= 0) return in->seg_rate[(i - 1) % GS_SEGS] / 1000.0;
    return n ? in->seg_rate[lo % GS_SEGS] / 1000.0 : 0;
}

/* is it time to write quarter k? A quarter that is too late is not written: the next one with the same place in the table is */
static inline int gs_due(gs_t *g)
{
    while (g->p > (double)GS_Q * g->k - 64) { g->k += 4; g->late++; }
    return g->p >= (double)GS_Q * ((double)g->k - 3) + g->wait;
}

/* how long until then, us */
static inline long gs_wait(const gs_t *g)
{
    double n = (double)GS_Q * ((double)g->k - 3) + g->wait - g->p;
    return n > 0 && g->rate > 0 ? (long)(n * 1e6 / g->rate) + 1 : 0;
}

/* the points of quarter k, -2047 .. 2047 */
static inline void gs_fill(gs_t *g, const gs_in_t *in, int16_t *out)
{
    int32_t over = (int32_t)(in->flush - g->rd);
    if (over > 0) { g->rd = in->flush; g->run = 0; }
    if (in->w - g->rd > GS_RING - 2 * GS_Q) { g->rd = in->w - in->pre; g->run = 0; g->late++; }     /* (it is not taken as fast as it comes: never seen) */
    g->next = 0;
    if (!g->run && in->w != g->rd && in->w - g->rd >= in->pre) {
        double r = gs_rate_at(in, g->rd);
        if (r > 0 && r != g->rate) {                                 /* another rate: when nothing of the old one is left */
            if (g->p >= (double)GS_Q * g->still) g->next = r;
        } else g->run = 1;
    }
    if (g->run || g->last) g->still = g->k + 1;
    uint32_t left = 0, n = in->nseg;                                  /* samples up to the next change of the rate */
    if (g->run) {
        left = in->w - g->rd;
        for (uint32_t i = n > GS_SEGS ? n - GS_SEGS : 0; i < n; i++) {
            int32_t d = (int32_t)(in->seg_at[i % GS_SEGS] - g->rd);
            if (d > 0 && (uint32_t)d < left && in->seg_rate[i % GS_SEGS] / 1000.0 != g->rate) left = (uint32_t)d;
        }
    }
    g->from[g->k & 7] = g->rd;
    int loud = 0;
    for (int i = 0; i < GS_Q; i++) {
        if (g->run && !left) { g->run = 0; g->under++; }
        if (g->run) { g->last = in->pcm[g->rd++ % GS_RING]; left--; }
        else g->last = g->last * 31 / 32;                            /* no click where it ends */
        int v = g->last + g->err, q = (v + 8) >> 4;                  /* 12 bits: what is lost goes to the next point */
        g->err = v - q * 16;
        if (q > 2047) { q = 2047; g->err = 0; } else if (q < -2047) { q = -2047; g->err = 0; }
        if (!g->last) q = g->err = 0;
        out[i] = (int16_t)q;
        loud += q < 0 ? -q : q;
    }
    g->loud[g->k & 7] = loud;
    g->usual += (loud - g->usual) / 200;                              /* (some five seconds) */
    g->k++;
}

/* starting again breaks the sound for some milliseconds, and leaves out or repeats what the clocks went apart: is this a place for it?
 * `s` seconds after the last start, from `from` s on; the longer it waited, the less quiet it has to be, and at four times that any will do */
static inline int gs_quiet(const gs_t *g, double s, double from)
{
    uint32_t q = (uint32_t)(g->p / GS_Q);
    double u = s / from;
    if (u < 1) return 0;
    return u >= 4 || !g->run || g->loud[q & 7] <= g->usual * (0.02 + 0.3 * (u - 1) * (u - 1) / 9);
}

/* from the table's first point again: what was written but not played yet comes once more */
static inline void gs_again(gs_t *g)
{
    uint32_t q = (uint32_t)(g->p / GS_Q);
    if (g->p >= 0 && (int32_t)(g->k - q) > 0 && g->k - q <= 4) {
        uint32_t at = g->from[q & 7] + (uint32_t)(g->p - (double)GS_Q * q);
        if ((int32_t)(g->rd - at) > 0) g->rd = at;
    }
    g->p = g->next = 0; g->k = g->still = 0; g->last = g->err = 0;
}
