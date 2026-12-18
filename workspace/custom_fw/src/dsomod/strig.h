/* strig.h - a trigger in software: where a channel's record crosses a level,
 * to a part of a sample (docs/TRIGGER_ENGINE.md#software-trigger-engine).
 *
 * Used by nograb.so (palign.c) and by the host test (tests/trig/strig_test.c).
 * Plain C: nothing is allocated or copied, the record is read where it lies.
 *
 * Samples and levels are the record's codes (-128..127, 25 to a division), as
 * phoenix keeps its trigger levels. Places are counted in 1/400 of a sample
 * (AL_ONE of palign.h) from the record's first sample.
 *
 * A crossing, as the FPGA's comparator makes one: the signal was `band` codes on
 * the other side of the level (it is armed), then it reaches the level. With
 * slope Either both are armed apart. Then:
 *  - glitches: with `width` w > 1 the signal is on the old side for the w samples
 *    before and on the new side for the w samples from the crossing on;
 *  - noise: with `noise` the band is at least 6 times the noise (st_env), but not
 *    more than a third of the signal's height for that reason. 4 times was not
 *    enough: in the middle of the band 2 times the noise arms it and 2 times fires
 *    it (tests/trig). And a slow edge is placed by a straight line through up to 32
 *    samples around the crossing, not by the two next to it: the noise of the place
 *    is then up to 5 times smaller;
 *  - a level that the signal does not reach past its band goes to the middle of
 *    the signal with `adapt`;
 *  - between the two samples: a straight line, or with the tables l and r the
 *    8-sample sinc of palign.h (better near the Nyquist rate, 16 points of the
 *    curve more for each crossing; tests/trig/strig_test.c measures both).
 */
#ifndef STRIG_H
#define STRIG_H
#include <stdint.h>
#include "palign.h"
#include "thold.h"

enum { ST_RISE, ST_FALL, ST_EITHER };          /* phoenix's numbers (0x98cbec) */

typedef struct {
    int level;              /* codes */
    int band;               /* hysteresis, codes */
    int slope;              /* ST_RISE, ST_FALL, ST_EITHER */
    int width;              /* glitch rejection: samples on each side; 0 or 1: none */
    int noise;              /* 1: the band is at least 4 times the noise */
    int adapt;              /* 1: the middle of the signal when the level is not crossed */
    const al_w_t *l, *r;    /* the sinc between the samples; 0: a straight line */
} st_cfg_t;

typedef struct { int lo, hi, noise; } st_env_t;    /* codes; noise: rms in 1/16 code */

typedef struct {
    int64_t at;             /* 1/400 sample */
    int level, band, slope; /* what was used; slope ST_RISE or ST_FALL */
} st_hit_t;

#define ST_NOISE_N 8192     /* samples looked at for the noise */

/* The extremes of x[0..n) and its noise. The noise is taken from the second
 * difference x[i-1] - 2 x[i] + x[i+1]: a slow signal has almost none, a
 * square wave some at its edges only, so the median is the noise's. For
 * noise of rms s the second difference has rms s * sqrt(6) and a median of
 * 0.6745 of that: s = median / 1.652. A signal of fewer than about 20 samples
 * a period has a second difference of its own and looks noisier than it is:
 * the cap of a quarter of its height in st_find takes care of that. */
static void st_env(const int16_t *x, int n, st_env_t *e)
{
    int lo = 32767, hi = -32768;
    for (int i = 0; i < n; i++) {
        if (x[i] < lo) lo = x[i];
        if (x[i] > hi) hi = x[i];
    }
    e->lo = n > 0 ? lo : 0;
    e->hi = n > 0 ? hi : 0;
    e->noise = 0;
    int m = n < ST_NOISE_N ? n : ST_NOISE_N, h[64] = { 0 }, c = 0;
    for (int i = 1; i + 1 < m; i++) {
        int d = x[i - 1] - 2 * x[i] + x[i + 1];
        if (d < 0) d = -d;
        h[d > 63 ? 63 : d]++;
        c++;
    }
    if (c < 8) return;
    /* the median, with the codes spread evenly over each step: -0.5..0.5 */
    int half = c / 2, sum = 0, k = 0;
    while (k < 63 && sum + h[k] <= half) sum += h[k++];
    int64_t med16 = h[k] ? (int64_t)16 * k + ((int64_t)16 * (half - sum)) / h[k] - (k ? 8 : 0) : 16 * k;
    if (med16 < 0) med16 = 0;
    e->noise = (int)((med16 * 1000 + 826) / 1652);
}

/* the crossing between x[i-1] and x[i], from x[i-1], 1/400 sample */
static int st_between(const int16_t *x, int n, int i, int lv, const st_cfg_t *c)
{
    int a = x[i - 1], b = x[i];
    if (c->l && c->r && i - 4 >= 0 && i + 3 < n) {
        int p = a * 256 - lv * 256;
        for (int f = 25; f <= AL_ONE; f += 25) {
            int q = (f == AL_ONE ? b * 256 : al_at(x + i - 1, f, c->l, c->r)) - lv * 256;
            if (!q) return f;
            if ((p < 0) != (q < 0)) return f - 25 + (int)((int64_t)25 * p / (p - q));
            p = q;
        }
    }
    if (a == b) return 0;
    return (int)(((int64_t)(lv - a) * AL_ONE) / (b - a));
}

/* A slow edge with noise on it: a straight line through 2 m samples around the
 * crossing, for the largest m (32, 16, 8, 4) whose samples are no farther from the
 * line than the noise says. The line is fitted around x[i] first, then again around
 * where it crossed. 1/400 sample from x[i-1], or AL_NONE; *dir: the line's slope,
 * 1 up, -1 down */
static int64_t st_line(const int16_t *x, int n, int c, int m, int lv, int64_t t, int *dir)
{
    if (c - m < 0 || c + m > n) return INT64_MIN;
    /* u = 2 (k - c) + 1: half samples from the middle of x[c-1] and x[c] */
    int64_t sy = 0, syy = 0, suy = 0, suu = 0, nn = 2 * (int64_t)m;
    for (int k = c - m; k < c + m; k++) {
        int u = 2 * (k - c) + 1;
        sy += x[k];
        syy += (int64_t)x[k] * x[k];
        suy += (int64_t)u * x[k];
        suu += (int64_t)u * u;
    }
    if (suy == 0) return INT64_MIN;
    /* the squares about the line y = sy / nn + suy / suu * u, * nn * suu; rms > t / 160 code? */
    int64_t ss = nn * suu * syy - suu * sy * sy - nn * suy * suy;
    if (ss * 25600 > nn * nn * suu * t * t) return INT64_MIN;
    *dir = suy > 0 ? 1 : -1;
    /* where the line is at the level, from x[c-1]: (u + 1) / 2 samples */
    int64_t num = 200 * ((lv * nn - sy) * suu + nn * suy), den = nn * suy;
    if (den < 0) { num = -num; den = -den; }
    return (num >= 0 ? num + den / 2 : num - den / 2) / den;
}

static int st_fit(const int16_t *x, int n, int i, int lv, int noise16, int *dir)
{
    /* integers only: the scope's ARM926 has no floating point */
    int64_t t = 14 * (int64_t)noise16 + 60;             /* 10 * the largest rms about the line, 1/16 code */
    for (int m = 32; m >= 4; m /= 2) {
        int c = i;
        for (int pass = 0; pass < 2; pass++) {
            int64_t f = st_line(x, n, c, m, lv, t, dir);
            if (f == INT64_MIN || f < -(int64_t)m * AL_ONE / 2 || f > (int64_t)m * AL_ONE / 2) break;
            int64_t at = (int64_t)(c - 1 - (i - 1)) * AL_ONE + f;          /* from x[i-1] */
            int moved = (int)((at + (at >= 0 ? AL_ONE / 2 : -AL_ONE / 2)) / AL_ONE);
            if (pass || (moved >= -m / 8 && moved <= m / 8)) {
                if (at < -(int64_t)8 * AL_ONE * 4 || at > (int64_t)8 * AL_ONE * 4) break;
                return (int)at;
            }
            c = i + moved;
        }
    }
    return AL_NONE;
}

/* 1: the w samples before i are below the level and the w from i on are at or above it
 * (dir 1), or the other way round (dir -1) */
static int st_steady(const int16_t *x, int n, int i, int lv, int dir, int w)
{
    if (w <= 1) return 1;
    if (i - w < 0 || i + w > n) return 0;
    for (int k = 1; k <= w; k++)
        if (dir * (x[i - k] - lv) >= 0) return 0;
    for (int k = 0; k < w; k++)
        if (dir * (x[i + k] - lv) < 0) return 0;
    return 1;
}

/* The band and level to use for a signal of extremes e (e may be 0). 0: the signal
 * cannot cross that level */
static int st_levels(const st_cfg_t *c, const st_env_t *e, int *lv, int *band)
{
    int l = c->level, b = c->band < 0 ? 0 : c->band;
    if (e && c->noise) {
        int q = (6 * e->noise + 15) / 16, cap = (e->hi - e->lo) / 3;
        if (cap < b) cap = b;
        if (q > cap) q = cap;
        if (q > b) b = q;
    }
    if (e) {
        int rise = e->lo < l - b && e->hi >= l, fall = e->hi > l + b && e->lo <= l;
        int ok = c->slope == ST_RISE ? rise : c->slope == ST_FALL ? fall : rise || fall;
        if (!ok) {
            if (!c->adapt || e->hi - e->lo < 2) return 0;
            l = (e->lo + e->hi + 1) >> 1;
            if (b > (e->hi - e->lo) / 3) b = (e->hi - e->lo) / 3;
        }
    }
    *lv = l;
    *band = b;
    return 1;
}

/* The crossing nearest to `ref` (1/400 sample) at most `span` samples from it, in
 * x[0..n). e: st_env of the record (for noise and adapt; may be 0). 1: found */
static int st_find(const int16_t *x, int n, const st_cfg_t *c, const st_env_t *e, int64_t ref, int span, st_hit_t *hit)
{
    int lv, b;
    if (n < 2 || span < 1 || !st_levels(c, e, &lv, &b)) return 0;
    int64_t r = ref / AL_ONE, from = r - span, to = r + span + 2;
    if (from < 1) from = 1;
    if (to > n) to = n;
    int up = 0, dn = 0, found = 0;
    int64_t best = 0, bd = 0;
    int bslope = 0;
    int rise = c->slope != ST_FALL, fall = c->slope != ST_RISE;
    if (x[from - 1] < lv - b) up = 1;
    if (x[from - 1] > lv + b) dn = 1;
    for (int64_t j = from; j < to; j++) {
        int i = (int)j, v = x[i], s = -1, f = AL_NONE;
        if (rise && up && x[i - 1] < lv && v >= lv && st_steady(x, n, i, lv, 1, c->width)) s = ST_RISE;
        else if (fall && dn && x[i - 1] > lv && v <= lv && st_steady(x, n, i, lv, -1, c->width)) s = ST_FALL;
        /* slow, the step between the two samples less than 4 times the noise: the line through
         * the samples around places it, and a line that goes the other way is noise on the
         * other slope: not a crossing */
        if (s >= 0 && c->noise && e && e->noise > 0 && 16 * (v > x[i - 1] ? v - x[i - 1] : x[i - 1] - v) < 4 * e->noise) {
            int dir = 0;
            f = st_fit(x, n, i, lv, e->noise, &dir);
            if (f != AL_NONE && dir != (s == ST_RISE ? 1 : -1)) s = -1;
        }
        if (s == ST_RISE) up = 0;
        if (s == ST_FALL) dn = 0;
        if (v < lv - b) up = 1;
        if (v > lv + b) dn = 1;
        if (s < 0) continue;
        if (f == AL_NONE) f = st_between(x, n, i, lv, c);
        int64_t at = (int64_t)(i - 1) * AL_ONE + f, d = at > ref ? at - ref : ref - at;
        if (!found || d < bd) { found = 1; best = at; bd = d; bslope = s; }
        if (at > ref) break;                    /* the later ones are farther */
    }
    if (!found) return 0;
    hit->at = best;
    hit->level = lv;
    hit->band = b;
    hit->slope = bslope;
    return 1;
}

/* A holdoff in software: 1 when a frame at `now` may be shown, `hold` after the
 * last one shown (any unit, the same for both). It leaves frames out; it cannot
 * make the FPGA wait (docs/TRIGGER_ENGINE.md#holdoff) */
typedef struct { uint64_t last; int any; } st_hold_t;
static inline int st_hold(st_hold_t *h, uint64_t now, uint64_t hold)
{
    if (h->any && now - h->last < hold) return 0;
    h->last = now;
    h->any = 1;
    return 1;
}
#endif
