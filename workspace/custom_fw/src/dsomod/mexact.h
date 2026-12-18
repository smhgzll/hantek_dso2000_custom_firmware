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

#define MX_KEEP 64                     /* single lengths kept, for mx_most() */
typedef struct { int n; int32_t first, min, max; int64_t sum; int32_t v[MX_KEEP]; } mx_len_t;

static inline void mx_add(mx_len_t *l, int32_t v)
{
    if (l->n < MX_KEEP) l->v[l->n] = v;
    if (!l->n++) { l->first = l->min = l->max = v; l->sum = v; return; }
    if (v < l->min) l->min = v;
    if (v > l->max) l->max = v;
    l->sum += v;
}

static inline int mx_same(const mx_len_t *l)
{
    return l->n && l->max - l->min <= MX_SAME + l->first / 50;
}

/* of four lengths or more: when three quarters of them are within 20 % of the
 * middle one, the mean of those (one false edge in a noisy wave makes two that are
 * not); 1/256 sample, 0 = they are not alike */
static inline double mx_most(const mx_len_t *l)
{
    int32_t o[MX_KEEP];
    int n = l->n < MX_KEEP ? l->n : MX_KEEP, k = 0;
    if (n < 4) return 0;
    for (int i = 0, j; i < n; i++) {
        for (j = i; j && o[j - 1] > l->v[i]; j--) o[j] = o[j - 1];
        o[j] = l->v[i];
    }
    int32_t mid = o[n / 2], off = MX_SAME + mid / 5;
    double sum = 0;
    for (int i = 0; i < n; i++) if (o[i] >= mid - off && o[i] <= mid + off) { sum += o[i]; k++; }
    return 4 * k >= 3 * n ? sum / k : 0;
}

/* samples: the mean when all the lengths are the same (a steady signal) or differ
 * by no more than `also` (1/256 sample), or the mean of most of them; otherwise the
 * first one, which is what phoenix measures; 0 = none */
static inline double mx_len(const mx_len_t *l, int from_ends, int32_t ends, int32_t also)
{
    if (!l->n) return 0;
    if (!mx_same(l) && l->max - l->min > also) {
        double most = mx_most(l);
        return (most > 0 ? most : l->first) / 256.0;
    }
    return (from_ends ? (double)ends : (double)l->sum) / l->n / 256.0;
}

typedef struct {
    double period;                     /* samples; 0: no whole period */
    double high, low;                  /* samples; 0: no whole pulse */
    int rising;                        /* the first crossing goes up */
    int clean;                         /* three periods or more, all the same, of 8 samples or more */
    int steady;                        /* one period or more, and no doubt which edge is which (20 % apart, with noise) */
    int whole;                         /* so many periods */
    int most;                          /* not steady, but three quarters of them are alike: period is the mean of those */
    int n[2];                          /* crossings: [1] up, [0] down */
    int32_t at[2], end[2];             /* the first and the last of them, 1/256 sample */
    int64_t sum[2];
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
            if (!o->n[to]++) o->at[to] = at;
            o->end[to] = at;
            o->sum[to] += at;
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
    /* (180 MHz at 500 MSa/s has 2.8 samples a period: one period alone can be 10 % off) */
    int32_t near = per[k].n ? MX_SAME + per[k].first / 5 : 0;
    o->period = mx_len(&per[k], 1, last[k] - begin[k], near);
    o->steady = per[k].n && per[k].max - per[k].min <= near;
    o->whole = per[k].n;
    o->most = !o->steady && mx_most(&per[k]) > 0;
    o->clean = per[k].n >= 3 && mx_same(&per[k]) && o->period >= 8;
    if (!o->steady) near = 0;
    o->high = mx_len(&wid[1], 0, 0, near);
    o->low = mx_len(&wid[0], 0, 0, near);
}

/* samples from an edge of wave a (ka: 1 up, 0 down) to one of wave b; 0 = one of
 * them has none. From the first edge on the screen to the first one, as
 * phoenix, but not when both waves are of one frequency and run already where
 * the screen begins: which edge is the first is then up to the screen's border,
 * and the value would jump by a period. Then it is the nearest one, and the mean
 * of all of them: from 0.45 periods before to 0.55 after it for the same kind,
 * from 0.25 before to 0.75 after it for the other (so that neither a wave and
 * itself nor a wave and its inverse are near an end of it) */
static inline int mx_delay(const mx_t *a, int ka, const mx_t *b, int kb, double *out)
{
    if (!a->n[ka] || !b->n[kb]) return 0;
    double d = (b->at[kb] - a->at[ka]) / 256.0, t = (a->period + b->period) / 2, off = a->period - b->period;
    int n = a->n[ka] > b->n[kb] ? a->n[ka] : b->n[kb];
    if (off < 0) off = -off;
    if (a->steady && b->steady && a->period > 0 && b->period > 0 && off * n < t / 4 &&
        a->at[ka] <= 282 * t && b->at[kb] <= 282 * t) {     /* (1.1 periods) */
        double from = ka == kb ? -0.45 * t : -0.25 * t;
        d = (double)b->sum[kb] / b->n[kb] / 256 - (double)a->sum[ka] / a->n[ka] / 256 - (b->n[kb] - a->n[ka]) * t / 2;
        while (d < from) d += t;
        while (d >= from + t) d -= t;
    }
    *out = d;
    return 1;
}

/* a trace that was drawn p samples later in its record than it was captured (the independent
 * trigger, palign.c): its edges where they are on the screen as captured (n samples), so that
 * mx_delay() picks the edge it would pick there. Of a steady wave the first edge is within a
 * period of the screen's start and the last within a period of its end; any other is only moved.
 * (An edge just at the screen's border may be one that mx_scan() would not have counted there,
 * for its hysteresis: then it is a period away from the one it would have given) */
static inline void mx_move(mx_t *m, double p, int n)
{
    int32_t s = (int32_t)(p * 256 + (p < 0 ? -0.5 : 0.5)), t = (int32_t)(m->period * 256 + 0.5), w = (n - 1) * 256;
    if (!s) return;
    for (int k = 0; k < 2; k++) {
        if (!m->n[k]) continue;
        m->at[k] += s;
        m->end[k] += s;
        m->sum[k] += (int64_t)s * m->n[k];
        if (!m->steady || t <= 0) continue;
        int32_t a = (m->at[k] % t + t) % t;
        m->sum[k] += (int64_t)(a - m->at[k]) * m->n[k];   /* (the same edges, a whole number of periods on) */
        m->at[k] = a;
        m->end[k] = w - ((w - m->end[k]) % t + t) % t;
    }
}

/* samples from level a to level b (1/256 code; up: a < b, down: a > b), the
 * same way over all the edges; 0 = none. An edge that turns round and goes back
 * through the middle before b is none: the tops of a fast wave are not all of one
 * height, and the next edge would then end it, a period too late. First only the edges
 * that go straight on count: 180 MHz of 13 codes with 150 and 50 MHz from the other channel's
 * signal on it turned round between a and b without reaching the other side, and RISE said 7.7 ns for 2.5.
 * Back by an eighth of the way and 2 codes is a turn. Only when there is no
 * other edge one that turns counts, as with phoenix */
static inline double mx_edge(const int16_t *s, int n, int32_t a, int32_t b)
{
    int up = b > a;
    int32_t mid = (a + b) / 2, far = up ? mid + MX_HYST * 256 : mid - MX_HYST * 256, back = 2 * mid - far;
    int32_t turn = (up ? b - a : a - b) / 8 + 512;
    for (int turned = -1; turned < 2; turned++) {
        int have = 0, armed = 0, over = 0;
        int32_t ta = 0, best = 0;
        mx_len_t l = { 0 };
        for (int i = 0; i + 1 < n; i++) {
            int32_t x = s[i] * 256, y = s[i + 1] * 256;
            if (have && turned < 0) {
                if (up ? x > best : x < best) best = x;
                if (up ? best - x > turn : x - best > turn) have = armed = over = 0;
            }
            if (have && !turned) {
                if (up ? x > far : x < far) over = 1;
                else if (over && (up ? x < back : x > back)) have = armed = over = 0;
            }
            if (up ? x < a : x > a) armed = 1;
            if (armed && (up ? x <= a && y > a : x >= a && y < a)) { ta = mx_at(s, i, a); have = 1; over = 0; best = y; }
            if (have && (up ? x <= b && y > b : x >= b && y < b)) {
                mx_add(&l, mx_at(s, i, b) - ta);
                have = armed = over = 0;
            }
        }
        if (l.n) return mx_len(&l, 0, 0, MX_SAME + l.first / 2);
    }
    return 0;
}

/* is the wave's period a chance value? Not when its periods are alike. Else
 *  - with fewer than eight samples a period: 175 MHz with 7 codes of height at 500 MSa/s has three, and
 *    edges get lost between them; FREQ read 29 to 172 MHz;
 *  - from 15 MHz on, when most of them are not alike. 180 MHz with as much of another channel's 50 MHz on
 *    it read 47 to 100 MHz, a new value with each frame.
 * And alike or not, from 15 MHz on when the counter says something else: in that wave the periods of one frame
 * in three are within 20 % of each other by chance.
 * Slower ones keep the first period, as phoenix has it: bursts, or data. period: samples; points and rate:
 * a second; count: the counter, Hz, 0 = it does not say */
#define MX_FAST 15e6
static inline int mx_chance(const mx_t *m, double period, double points, double rate, double count)
{
    if (!m->steady && period < 8 * (points > rate ? points / rate : 1)) return 1;
    double got = period > 0 ? points / period : 0;
    if (got < MX_FAST) return 0;
    if (!m->steady && !m->most) return 1;
    return count >= MX_FAST && (got < 0.9 * count || got > 1.1 * count);
}

/* does the wave look the same `period` points later? The mean difference between the two, against
 * the mean distance from its middle: two pieces of an irregular wave are about as far apart as that */
static inline int mx_like(const int16_t *s, int n, double period)
{
    int k = (int)period, m = n - k - 1;
    if (k < 8 || m < k / 2) return 0;
    int32_t part = (int32_t)((period - k) * 256), sum = 0;
    int64_t apart = 0, wide = 0;
    for (int i = 0; i < n; i++) sum += s[i];
    sum = (int32_t)((int64_t)sum * 256 / n);
    for (int i = 0; i < m; i++) {
        int32_t d = s[i + k] * (256 - part) + s[i + k + 1] * part - s[i] * 256, w = s[i] * 256 - sum;
        apart += d < 0 ? -d : d;
        wide += w < 0 ? -w : w;
    }
    return apart < wide / 5 + m * (int64_t)200;             /* (0.8 codes: noise) */
}

/* A wave with a second hump goes through its middle twice a period, and its edges do not say how
 * long one is. The counter can know: its level is the trigger's. So its frequency is right when the wave
 * repeats with that period, and not with a half or a third of it (every second edge missed) */
static inline int mx_repeats(const int16_t *s, int n, double period)
{
    return mx_like(s, n, period) && !mx_like(s, n, period / 2) && !mx_like(s, n, period / 3);
}

/* sin(pi f) for 0 <= f <= 1 (cos of pi (f - 1/2) by its series: 2e-7 at most) */
static inline double mx_sinpi(double f)
{
    double x = 3.14159265358979 * (f - 0.5), x2 = x * x;
    return 1 - x2 / 2 * (1 - x2 / 12 * (1 - x2 / 30 * (1 - x2 / 56 * (1 - x2 / 90))));
}

/* The wave `period` points later, between the samples by a windowed sinc of 12 samples, so that it holds
 * with 2.5 to 8 points a period too (100 MHz at 500 MSa/s), where a line between two samples is off by up
 * to a fifth of the height: summed, how far that is from each sample (*apart) and each sample from the mean
 * (*wide), 1024 a code. Returns how many samples were compared, 0: too few */
static inline int mx_apart(const int16_t *s, int n, double period, int64_t *apart, int64_t *wide)
{
    int k = (int)period, m = n - k - 12;
    if (m > 1024) m = 1024;                                  /* (enough, and quick: 12k products) */
    if (!(period >= 2) || m < 24) return 0;
    double f = period - k, sp = mx_sinpi(f), t[12], all = 0;
    int32_t tap[12];
    int64_t sum = 0;
    for (int j = -5; j <= 6; j++) {
        double u = j - f, w = u / 6.5;
        w = (1 - w * w) * (1 - w * w);
        t[j + 5] = w * (u > -1e-9 && u < 1e-9 ? 1 : (j & 1 ? sp : -sp) / (3.14159265358979 * u));
        all += t[j + 5];
    }
    for (int j = 0; j < 12; j++) tap[j] = (int32_t)(t[j] / all * 1024 + (t[j] < 0 ? -0.5 : 0.5));
    for (int i = 0; i < n; i++) sum += s[i];
    int64_t mean = sum * 1024 / n;
    *apart = *wide = 0;
    for (int i = 5; i < 5 + m; i++) {
        int32_t v = 0;
        for (int j = 0; j < 12; j++) v += tap[j] * s[i + k - 5 + j];
        int64_t d = v - (int64_t)s[i] * 1024, w = (int64_t)s[i] * 1024 - mean;
        *apart += d < 0 ? -d : d;
        *wide += w < 0 ? -w : w;
    }
    return m;
}

/* does the wave repeat after `period` points? Alike then and after twice as long: a wave not in step
 * drifts away from itself there, unless its frequency is within some 4 % of it (simulated). Not longer:
 * the scope's sampling clock moves by about a quarter of a ns at 1.48 MHz (docs/KNOWN_ISSUES.md), and a
 * record of 50 MHz with 100 MHz on it was 0.04 of its height from itself after 20 ns, 0.07 after 40,
 * 0.14 after 80, 0.26 after 160 and 0.38 after 320 ns, and again 0.13 after 640 */
static inline int mx_again(const int16_t *s, int n, double period)
{
    int64_t a, w;
    for (int j = 1; j <= 2; j++) {
        int m = mx_apart(s, n, j * period, &a, &w);
        if (!m || !(a < w / 5 + m * (int64_t)819)) return 0;            /* (0.8 codes: noise) */
    }
    return 1;
}

/* A wave with a second hump that goes through the counter's level is counted twice (or three times) a
 * period. Then it is not the same one count later, though it is after two (three). The counter's frequency
 * is to be divided by the number returned: 1 when the wave repeats with the count, or nothing is sure (also
 * below 2.5 points a count, where the sinc is not good enough); 0 when it is far from itself one count
 * later and not the same after two or three either. (4 counts are not three counts' whole periods, so a
 * wave of three is not taken for one of two) */
static inline int mx_times(const int16_t *s, int n, double period)
{
    int64_t a1, w1;
    if (!(period >= 2.5) || !mx_apart(s, n, period, &a1, &w1) || a1 < w1 / 2) return 1;    /* (a fifth or less: alike; in between: not sure) */
    for (int t = 2; t <= 3; t++)
        if (mx_again(s, n, t * period)) return t;
    return 0;
}

/* The period (samples) of a wave that goes up through `level` (1/256 code) t times a period, as
 * mx_scan() sees it: from the first upward crossing to the last one of its kind, over all the samples,
 * where the jitter of single ones counts the less, the more periods there are. 0 when the crossings
 * are not t a period: their distances t apart not all alike, or not near `about` */
#define MX_EVERY 1024
static inline double mx_every(const int16_t *s, int n, int32_t level, int t, double about)
{
    int32_t c[MX_EVERY];
    int nc = 0, st = -1, mid = level >> 8, from = 0;
    for (int i = 0; i < n && nc < MX_EVERY; i++) {
        int x = s[i], to;
        if (st != 1 && x > mid + MX_HYST) to = 1;
        else if (st != 0 && x < mid - MX_HYST) to = 0;
        else continue;
        if (st >= 0 && to) {
            int j = i - 1;
            while (j > from && s[j] * 256 > level) j--;
            c[nc++] = mx_at(s, j, level);
        }
        st = to;
        from = i;
    }
    if (t < 1 || nc < 2 * t + 1 || !(about > 0)) return 0;
    int32_t lo = (int32_t)(about * 256 * 0.9), hi = (int32_t)(about * 256 * 1.1);
    for (int k = 0; k + t < nc; k++)
        if (c[k + t] - c[k] < lo || c[k + t] - c[k] > hi) return 0;
    int whole = (nc - 1) / t;
    return (c[whole * t] - c[0]) / 256.0 / whole;
}

/* how far the frequency of a wave on the screen can be from its own (a part of
 * it): at 25 MHz and 16 codes, 3 periods of noise and of the scope's clock gave 3 % */
static inline double mx_spread(double period, int n, int pp)
{
    double whole = period > 0 ? n / period - 1 : 0, off;
    if (!(whole > 0.5)) whole = 0.5;
    off = 0.01 + 2 / (whole * (pp > 1 ? pp : 1));
    return off < 0.05 ? off : 0.05;
}

/* the mean of the last periods that were measured one by one (n: how many, newest
 * last): of the ones within 3 % of the middle one, so that a false edge does not
 * count. When the last three agree with each other and not with it the signal is another
 * one: *keep = 3, the mean of those */
#define MX_PERIODS 48
static inline double mx_mean_period(const uint32_t *p, int n, int *keep)
{
    uint32_t o[MX_PERIODS], mid;
    if (n < 1) return 0;
    if (n > MX_PERIODS) { p += n - MX_PERIODS; n = MX_PERIODS; }
    *keep = n;
    for (int i = 0; i < n; i++) {
        int j = i;
        for (; j && o[j - 1] > p[i]; j--) o[j] = o[j - 1];
        o[j] = p[i];
    }
    mid = o[n / 2];
    if (n > 3) {
        uint32_t lo = p[n - 1], hi = lo;
        for (int i = n - 3; i < n; i++) { lo = p[i] < lo ? p[i] : lo; hi = p[i] > hi ? p[i] : hi; }
        if (hi - lo <= lo / 16 && (lo > mid + mid / 32 || hi < mid - mid / 32)) {
            *keep = 3;
            return ((double)p[n - 1] + p[n - 2] + p[n - 3]) / 3;
        }
    }
    double sum = 0;
    int k = 0;
    for (int i = 0; i < n; i++) if (o[i] >= mid - mid / 32 && o[i] <= mid + mid / 32) { sum += o[i]; k++; }
    return sum / k;
}

/* the levels of a wave: max and min, and where it rests (top, base) */
typedef struct { int max, min, top, base; } mx_lv_t;
#define MX_BINS 512

/* one side of the histogram, from its outer end inwards: where most of the
 * points are, when that is a flat part (62 % of the side within pp / 32 + 1
 * codes of it); otherwise what phoenix takes, the fifth point from the end. A
 * sine has 41 % there, a triangle 25 %, a square wave with noise or ringing 75 %
 * and more */
static inline int mx_rest(const int32_t *h, int from, int step, int len, int pp)
{
    int w = 1 + pp / 32, all = 0, fifth = 0, sum = 0, best = 0, at = 0;
    for (int i = 0; i < len; i++) {
        if (all < 5) fifth = i;
        all += h[from + step * i];
    }
    if (pp < 8) return from + step * fifth;
    for (int i = -w; i < len; i++) {                        /* the window around i */
        if (i + w < len) sum += h[from + step * (i + w)];
        if (i - w > 0) sum -= h[from + step * (i - w - 1)];
        if (i >= 0 && sum > best) { best = sum; at = i; }
    }
    if (best < all * 0.62) return from + step * fifth;
    int64_t m = 0;
    for (int i = at - w; i <= at + w; i++) if (i >= 0 && i < len) m += (int64_t)h[from + step * i] * i;
    return from + step * (int)((2 * m + best) / (2 * best));
}

static inline void mx_levels(const int16_t *s, int n, mx_lv_t *o)
{
    int32_t h[MX_BINS] = { 0 };
    int lo = s[0], hi = s[0];
    for (int i = 1; i < n; i++) {
        lo = s[i] < lo ? s[i] : lo;
        hi = s[i] > hi ? s[i] : hi;
    }
    int pp = hi - lo;
    *o = (mx_lv_t){ hi, lo, hi, lo };
    if (pp >= MX_BINS) return;                              /* (8-bit codes: never) */
    for (int i = 0; i < n; i++) h[s[i] - lo]++;
    int side = pp * 2 / 5 + 1;                              /* the outer 40 % of the height */
    o->top = lo + mx_rest(h, pp, -1, side, pp);
    o->base = lo + mx_rest(h, 0, 1, side, pp);
}

/* how far the wave goes beyond top and base beside its edges, in codes, the mean
 * over the pulses: after a rising edge (over top), before a falling one (over
 * top), after a falling one (under base), before a rising one (under base). A
 * pulse's first half belongs to the edge it starts with, the second half to the
 * one it ends with; a wave without a whole pulse has what is on that side of its
 * edge. -1: there is no such edge */
enum { MX_RISE_OVER, MX_FALL_PRE, MX_FALL_OVER, MX_RISE_PRE };

static inline double mx_beyond(const int16_t *s, int a, int b, int high, const mx_lv_t *v)
{
    int m = s[a];
    for (int i = a + 1; i < b; i++) if (high ? s[i] > m : s[i] < m) m = s[i];
    m = high ? m - v->top : v->base - m;
    return m > 0 ? m : 0;
}

static inline void mx_shoot(const int16_t *s, int n, const mx_lv_t *v, double out[4])
{
    int mid2 = v->top + v->base, st = -1, at = -1, first = -1, k[4] = { 0 };
    double sum[4] = { 0 };
    for (int i = 0; i < n; i++) {
        int x = 2 * s[i], to;
        if (st != 1 && x > mid2 + 2 * MX_HYST) to = 1;
        else if (st != 0 && x < mid2 - 2 * MX_HYST) to = 0;
        else continue;
        if (st >= 0) {
            if (at < 0) first = i;
            else if (i - at >= 2) {                         /* the pulse from at to i, on side st */
                int half = (at + i) / 2, o = st ? MX_RISE_OVER : MX_FALL_OVER, p = st ? MX_FALL_PRE : MX_RISE_PRE;
                sum[o] += mx_beyond(s, at, half, st, v); k[o]++;
                sum[p] += mx_beyond(s, half, i, st, v); k[p]++;
            }
            at = i;
        }
        st = to;
    }
    if (at >= 0) {
        int o = st ? MX_RISE_OVER : MX_FALL_OVER;           /* after the last edge, before the first one */
        if (!k[o]) { sum[o] = mx_beyond(s, at, n, st, v); k[o] = 1; }
        int up = 2 * s[first] > mid2, p = up ? MX_RISE_PRE : MX_FALL_PRE;
        if (!k[p]) { sum[p] = mx_beyond(s, 0, first, !up, v); k[p] = 1; }
    }
    for (int i = 0; i < 4; i++) out[i] = k[i] ? sum[i] / k[i] : -1;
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

/* The counter against the frame, for any signal and time base (docs/MEASUREMENTS.md#the-counter-against-the-frame).
 * mx_crossings: the frame's rising crossings of level L with band h, as the FPGA counts them (armed below
 * L - h, counted at L: docs/TRIGGER.md#the-hysteresis). A frame's points are some of the samples the
 * counter compares, so a signal the points can hold (16 of them a period or more) crosses there as often
 * as in the counter, give or take one at each end. mx_count_vs_frame: f Hz of the counter against r
 * crossings in t seconds of points a second:
 *  1  the counter counts more than twice what the frame can have, and 3 crossings more: what it counts
 *     is not the signal (noise on its edges, faster than the points, counted again),
 *  0  they agree: within one crossing,
 * -1  the frame cannot say (no count, or a signal too fast for its points, which then show it folded) */
static inline int mx_crossings(const int16_t *s, int n, int level, int h)
{
    int r = 0, armed = 0;
    if (h < 1) h = 1;
    for (int i = 0; i < n; i++) {
        if (s[i] < level - h) armed = 1;
        else if (armed && s[i] >= level) r++, armed = 0;
    }
    return r;
}

static inline int mx_count_vs_frame(double f, int r, double t, double points)
{
    if (!(f > 0) || !(t > 0) || !(points > 0) || r < 0 || f > points / 16) return -1;
    double e = f * t;                                   /* the crossings the count means for the frame */
    if (e > 2.0 * (r + 1) && e > r + 3) return 1;
    return e >= r - 1 && e <= r + 1 ? 0 : -1;
}

/* How many decimals a statistic of Measure → Statistics is worth, in the
 * unit phoenix writes it in (the steps of 1000 that put it between 1 and
 * 1000: 10 kHz is 10.000 KHz, 2.5 us is 2.500 us). v is the value, u2 the
 * square of its uncertainty (the shape of the values' spread, so no root is
 * needed: Rmse² for one value, Rmse² / Count for their mean). The decimals
 * go down to the place of the uncertainty's first digit, and stop where
 * the value has sig significant digits. 0: nothing beyond phoenix's own two
 * (an uncertainty of 0.01 of the unit or more, no spread, no value). */
static inline int mx_stat_decimals(double v, double u2, int sig)
{
    double a = v < 0 ? -v : v;
    if (!(a > 0) || !(u2 > 0) || a > 1e30 || u2 > 1e60 || sig < 1) return 0;
    double k = 1;
    while (a / k >= 1000) k *= 1000;
    while (a / k < 1 && k > 1e-15) k /= 1000;
    double s = a / k, t = u2 / (k * k);                   /* the value and u² in that unit */
    int ints = s >= 100 ? 3 : s >= 10 ? 2 : 1, d = 0;
    while (t < 0.999999 && d < 12) { t *= 100; d++; }     /* u's first digit: decimal place d */
    if (d > sig - ints) d = sig - ints;
    return d > 2 ? d : 0;
}

/* The square of the uncertainty of a column of Measure → Statistics, from
 * what phoenix keeps for the box: the mean, the largest and smallest value,
 * Rmse and Count. col: 0 Cur, 1 Avg, 2 Max, 3 Min, 4 Rmse.
 *   one value (Cur, Max, Min): Rmse, or half the range of the values when
 *     that is more (readings in steps, as a counter's hertz or the ADC's
 *     codes, that jump now and then: Rmse alone would be smaller than a step)
 *   the mean (Avg): Rmse² / Count; Rmse itself: Rmse² / (2 Count)
 * 0: no spread (the same value every time, or a spread below 1e-9 of the
 * values: the rounding of phoenix's sums), or fewer than 2 values. */
static inline double mx_stat_u2(int col, double avg, double max, double min, double rmse, double n)
{
    double ref = avg < 0 ? -avg : avg, half = (max - min) / 2;
    if (max > ref) ref = max;
    if (-min > ref) ref = -min;
    if (!(n >= 2) || !(ref > 0) || !(rmse >= 0) || !(half >= 0)) return 0;
    if (rmse <= 1e-9 * ref) rmse = 0;
    if (half <= 1e-9 * ref) half = 0;
    if (col == 1 || col == 4) return rmse * rmse / (col == 1 ? n : 2 * n);
    double u = rmse > half ? rmse : half;
    return u * u;
}

static inline double mx_root(double v)
{
    if (!(v > 0)) return 0;
    double r = v > 1 ? v : 1;
    for (int i = 0; i < 60; i++) {
        double q = (r + v / r) / 2;
        if (q >= r) break;
        r = q;
    }
    return r;
}

/* the angle of a cosine, in turns (0 to 0.5); good to 0.00002 */
static inline double mx_turns(double c)
{
    double x = c < 0 ? -c : c, a;
    if (x > 1) x = 1;
    a = mx_root(1 - x) * (1.5707288 + x * (-0.2121144 + x * (0.0742610 - 0.0187293 * x))) / 6.283185307;
    return c < 0 ? 0.5 - a : a;
}

/* cos of 0.15 to 0.5 turns */
static inline double mx_cos(double turns)
{
    double u = 6.283185307179586 * (0.5 - turns), q = u * u, t = 1, sum = 1;
    for (int k = 1; k <= 8; k++) sum += t *= -q / ((2 * k - 1) * (2 * k));
    return -sum;
}

/* the strongest line near f0 (periods a sample): the power of the samples at frequencies a third of a line's
 * width apart (Goertzel, a parabola as the window), and the top of a parabola through the best three. Other signals,
 * such as the radio stations a probe picks up, pull mx_sine's first guess by some percent, and this not */
#define MX_NEAR 320                    /* samples */
static inline double mx_peak(const int16_t *s, int n, int lag, double f0)
{
    float w[MX_NEAR];
    int m = (n - 1) / lag + 1, best = 0;
    if (m > MX_NEAR) m = MX_NEAR;
    double sum = 0, pw[35], step = 0.35 / m;
    for (int i = 0; i < m; i++) sum += s[i * lag];
    for (int i = 0; i < m; i++) {
        float x = (2.0f * (float)i + 1) / (float)m - 1;
        w[i] = ((float)s[i * lag] - (float)(sum / m)) * (1 - x * x);
    }
    for (int k = 0; k < 35; k++) {
        double f = f0 + (k - 17) * step;
        pw[k] = 0;
        if (f < 0.2 || f > 0.499) continue;
        float c = (float)(2 * mx_cos(f)), a = 0, b = 0;
        for (int i = 0; i < m; i++) { float y = w[i] + c * a - b; b = a; a = y; }
        pw[k] = (double)a * a + (double)b * b - (double)c * a * b;
        if (pw[k] > pw[best]) best = k;
    }
    if (best < 1 || best > 33 || !(pw[best - 1] > 0) || !(pw[best + 1] > 0)) return f0;
    double d = pw[best - 1] - 2 * pw[best] + pw[best + 1];
    return f0 + (best - 17 + (d < 0 ? 0.5 * (pw[best - 1] - pw[best + 1]) / d : 0)) * step;
}

/* The frequency of a wave with two to four samples a period, in periods a sample, or 0.
 * Crossings do not work there: next to half the sample rate the samples of a steady sine grow
 * and shrink, and the small ones do not get past the hysteresis. This looks at how alike
 * samples are that are one and two apart (r1, r2). Noise has nothing in either, so the result
 * does not move with it: cos w = 2 r1 / (sqrt(r2^2 + 8 r1^2) - r2) (Pisarenko's method for one sine).
 * With 160 samples a sine of 7 codes in noise of 3 rms is found within 2 % from 100 to 200 MHz at
 * 500 MSa/s, and mx_peak() then finds the line itself. What the sine has of the power must be 0.6 of it. Below a quarter of the rate it says 0:
 * noise through the input's 150 MHz looks like 60 to 80 MHz, and crossings do work there.
 * lag: points from one sample to the next */
static inline double mx_sine(const int16_t *s, int n, int lag)
{
    int64_t sum = 0, r0 = 0, r1 = 0, r2 = 0;
    int m = n - 2 * lag;
    if (lag < 1 || m < 30 * lag) return 0;
    for (int i = 0; i < n; i++) sum += s[i];
    int32_t mean = (int32_t)(sum * 16 / n);
    for (int i = 0; i < m; i++) {
        int32_t a = s[i] * 16 - mean, b = s[i + lag] * 16 - mean, c = s[i + 2 * lag] * 16 - mean;
        r0 += (int64_t)a * a;
        r1 += (int64_t)a * b;
        r2 += (int64_t)a * c;
    }
    if (r0 <= 0) return 0;
    double p = (double)r1 / (double)r0, q = (double)r2 / (double)r0, d = mx_root(q * q + 8 * p * p) - q;
    if (!(d > 0)) return 0;
    double c = 2 * p / d;
    c = c < -1 ? -1 : c > 1 ? 1 : c;
    double c2 = 2 * c * c - 1;
    if ((p * c + q * c2) / (c * c + c2 * c2) < 0.6) return 0;
    double f = mx_turns(c);
    if (f < 0.25) return 0;
    return mx_peak(s, n, lag, f);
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
