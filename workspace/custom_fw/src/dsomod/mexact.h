/* mexact.h - periods, pulse widths and edge times between the samples, for
 * pmeas.c (phoenix's measurements) and tests/meas/mexact_test.c.
 *
 * The crossings of a level are found with a hysteresis of 4 codes, as phoenix
 * finds them, and placed between the two samples beside the level by a
 * straight line. Positions are 24.8 fixed point (1/256 sample): the scope's
 * CPU has no FPU, and a screen can hold 1800 periods. */
#ifndef DSOMOD_MEXACT_H
#define DSOMOD_MEXACT_H
#include <stdint.h>

#define MX_HYST  4                     /* codes, as phoenix */
#define MX_SAME  (256 + 154)           /* 1.6 samples: lengths that differ by less are the same */

typedef struct { int n; int32_t first, min, max; int64_t sum; } mx_len_t;

static inline void mx_add(mx_len_t *l, int32_t v)
{
    if (!l->n++) { l->first = l->min = l->max = v; l->sum = v; return; }
    if (v < l->min) l->min = v;
    if (v > l->max) l->max = v;
    l->sum += v;
}

static inline int mx_same(const mx_len_t *l)
{
    return l->n && l->max - l->min <= MX_SAME + l->first / 50;
}

/* samples: the mean when all the lengths are the same (a steady signal),
 * otherwise the first one, which is what phoenix measures; 0 = none */
static inline double mx_len(const mx_len_t *l, int from_ends, int32_t ends)
{
    if (!l->n) return 0;
    if (!mx_same(l)) return l->first / 256.0;
    return (from_ends ? (double)ends : (double)l->sum) / l->n / 256.0;
}

typedef struct {
    double period;                     /* samples; 0: no whole period */
    double high, low;                  /* samples; 0: no whole pulse */
    int rising;                        /* the first crossing goes up */
    int clean;                         /* three periods or more, all the same, of 8 samples or more */
} mx_t;

/* where the line through samples j and j + 1 meets the level (1/256 code) */
static inline int32_t mx_at(const int16_t *s, int j, int32_t level)
{
    int32_t d = s[j + 1] - s[j];
    return d ? j * 256 + (level - s[j] * 256) / d : j * 256 + 128;
}

/* level: 1/256 code */
static inline void mx_scan(const int16_t *s, int n, int32_t level, mx_t *o)
{
    mx_len_t per[2] = { { 0 } }, wid[2] = { { 0 } };        /* [1]: from a rising edge on */
    int32_t last[2] = { 0, 0 }, begin[2] = { 0, 0 };
    int seen[2] = { 0, 0 }, st = -1, first = -1, mid = level >> 8, from = 0;
    *o = (mx_t){ 0 };
    for (int i = 0; i < n; i++) {
        int x = s[i], to;
        if (st != 1 && x > mid + MX_HYST) to = 1;
        else if (st != 0 && x < mid - MX_HYST) to = 0;
        else continue;
        if (st >= 0) {
            int j = i - 1;                                  /* the last sample on the old side */
            if (to) while (j > from && s[j] * 256 > level) j--;
            else    while (j > from && s[j] * 256 < level) j--;
            int32_t at = mx_at(s, j, level);
            if (first < 0) first = to;
            if (seen[to]) mx_add(&per[to], at - last[to]);
            else { seen[to] = 1; begin[to] = at; }
            if (seen[!to]) mx_add(&wid[!to], at - last[!to]);
            last[to] = at;
        }
        st = to;
        from = i;
    }
    if (first < 0) return;
    o->rising = first;
    /* pulses of changing width (PWM): only the edge they start at is steady */
    int k = mx_same(&per[first]) || !mx_same(&per[!first]) ? first : !first;
    o->period = mx_len(&per[k], 1, last[k] - begin[k]);
    o->clean = per[k].n >= 3 && mx_same(&per[k]) && o->period >= 8;
    o->high = mx_len(&wid[1], 0, 0);
    o->low = mx_len(&wid[0], 0, 0);
}

/* samples from level a to level b (1/256 code; up: a < b, down: a > b), the
 * same way over all the edges; 0 = none */
static inline double mx_edge(const int16_t *s, int n, int32_t a, int32_t b)
{
    int up = b > a, have = 0, armed = 0;
    int32_t ta = 0;
    mx_len_t l = { 0 };
    for (int i = 0; i + 1 < n; i++) {
        int32_t x = s[i] * 256, y = s[i + 1] * 256;
        if (up ? x < a : x > a) armed = 1;
        if (armed && (up ? x <= a && y > a : x >= a && y < a)) { ta = mx_at(s, i, a); have = 1; }
        if (have && (up ? x <= b && y > b : x >= b && y < b)) {
            mx_add(&l, mx_at(s, i, b) - ta);
            have = armed = 0;
        }
    }
    return mx_len(&l, 0, 0);
}
/* the frequency that f Hz shows as at this sample rate */
static inline double mx_fold(double f, double rate)
{
    double r = f / rate;
    r -= (double)(long)(r + 0.5);
    return (r < 0 ? -r : r) * rate;
}

/* does a wave of f Hz look like one of got Hz at this sample rate? */
static inline int mx_folds(double f, double rate, double got)
{
    double d = mx_fold(f, rate), r = got - d;
    return (r < 0 ? -r : r) <= 0.002 * rate + 0.01 * d;
}

/* the counter has f Hz, more than half of the sample rate; the wave on the
 * screen (points: points a second) is what is left of it. sure: the counts are
 * one clock's. Its wave can be a line (50 MHz at 25 MSa/s is always caught at the
 * same place) or ragged (at 500 kSa/s the signal's own jitter is a part of the
 * slow wave's edges), so a sure count needs no proof by the wave: only a clean
 * wave of another frequency speaks against it */
static inline int mx_too_fast(double f, double rate, double points, int sure, const mx_t *m)
{
    if (!(f > 0.505 * rate) || !(rate > 0)) return 0;
    if (m->period > 0 && mx_folds(f, rate, points / m->period)) return 1;
    return sure && !m->clean;
}

/* two counts of a second each: from one clock (20 ppm)? Noise that crosses the
 * level f times a second differs by about the root of 2 f: 100 ppm and more up to
 * 200 MHz */
static inline int mx_same_clock(double a, double b)
{
    double d = a - b;
    return a > 0 && (d < 0 ? -d : d) <= 2 + 2e-5 * a;
}
#endif
