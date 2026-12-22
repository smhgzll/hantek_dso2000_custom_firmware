/* ddch.h - FM radio out of short runs of a stream that is faster than the wire
 * (docs/SDR.md, "Short holes"): what proll.c does with each run.
 *
 * A run is about a thousand samples, and the next one begins `period` samples
 * after it, ten thousand times a second. Eight samples at a time are mixed and
 * added up (ddcw.h's first stage), and a short filter (up to 32 of those pairs,
 * 10 us) gives a point every few of them: a handful of points a run, all that
 * the receiver needs to know of it (fmh.c). The mixer goes on through the part
 * that is left out, so the points of all runs are on one scale.
 */
#pragma once
#include "ddcw.h"
#include "fir16.h"

#define DDCH_MAXN 256                   /* pairs of a run, at most: 2048 samples */
#define DDCH_HALF 16                    /* half of the filter's taps, at most */
#define DDCH_PRE  10                    /* the pairs' shift: under 16384 at full scale (fir16_iq_even()) */

typedef struct {
    int blocks, step;                   /* ddcw.h's table; blocks from one run's start to the next one's in it */
    int n, half, hop, points;           /* pairs a run; the filter; pairs from point to point */
    int16_t h[DDCH_HALF] __attribute__((aligned(4)));
    int32_t tab[DDCW_BLOCKS * DDCW_ROW];
    int32_t y[2 * DDCH_MAXN];
} ddch_t;

/* tab, blocks: sdr_wide_table(); h: the first half of the taps, Q15 in sum (all of them); half: a multiple of 2 */
static inline void ddch_start(ddch_t *s, const int32_t *tab, int blocks, int run, int period, const int16_t *h, int half, int hop)
{
    for (int i = 0; i < blocks * DDCW_ROW; i++) s->tab[i] = tab[i];
    for (int i = 0; i < blocks * DDCW_ROW; i += DDCW_ROW) for (int j = 0; j < 2; j++)
        s->tab[i + j] = (int32_t)((uint32_t)s->tab[i + j] + (1u << (DDCH_PRE - 1)));
    s->blocks = blocks; s->step = period / DDCW_M % blocks;
    s->n = run / DDCW_M; s->half = half; s->hop = hop;
    s->points = (s->n - 2 * half) / hop + 1;
    for (int i = 0; i < half; i++) s->h[i] = h[i];
}

/* the run number k (counted from the stream's start; of it only k % blocks counts): its points to out, I and Q of each,
 * under 2^17. One that was cut short: `skip` points are missing at its start and at its end, and x is where it begins */
static inline void ddch_run(ddch_t *s, const uint8_t *x, uint32_t k, int skip, int32_t *out)
{
    const int points = s->points - 2 * skip, n = 2 * s->half + (points - 1) * s->hop;
    int at = (int)(((uint64_t)(k % (uint32_t)s->blocks) * (uint32_t)s->step + (uint32_t)(skip * s->hop)) % (uint32_t)s->blocks);
    int32_t *y = s->y;
    for (int j = 0; j < n; ) {
        int b = s->blocks - at < n - j ? s->blocks - at : n - j;
        ddcw_box(x + DDCW_M * j, s->tab + at * DDCW_ROW, y + 2 * j, b, DDCH_PRE);
        j += b; at += b;
        if (at == s->blocks) at = 0;
    }
    for (int j = 0; j < n; j++) y[j] = (int32_t)((uint32_t)y[2 * j + 1] << 16 | (uint16_t)y[2 * j]);
    for (int j = 0; j < points; j++, y += s->hop, out += 2) {
        int32_t i = 1 << 11, q = 1 << 11;
        fir16_iq_even(y, s->h, s->half, &i, &q);
        out[0] = i >> 12; out[1] = q >> 12;
    }
}
