/* tlevel.h - the edge trigger's band and automatic level: the decisions of
 * ptrig.c, without phoenix, so "make test-trig" can check them on the PC.
 * Levels and signal extremes are codes of the screen, 25 to a division,
 * -128..127 (docs/TRIGGER.md#sensitivity, #auto-level). */
#ifndef TLEVEL_H
#define TLEVEL_H

enum { SENS_NORMAL, SENS_HIGH, SENS_LOW };

/* phoenix's band h for a V/div step, at the chosen sensitivity: half of it
 * (at least 2 codes), or twice it */
static inline int tl_band(int h, int sens)
{
    if (sens == SENS_HIGH) { h = (h + 1) / 2; return h < 2 ? 2 : h; }
    if (sens == SENS_LOW) return h * 2 > 60 ? 60 : h * 2;
    return h;
}

/* how the signal lies to the level and its band: 1 = the edge can fire on
 * either slope (the signal goes a band below the level and a band above it) */
static inline int tl_inside(int level, int h, int lo, int hi)
{
    return lo < level - h && hi > level + h;
}

/* phoenix's band is 15 codes at 5 to 50 and 200 mV/div, but 7 at 100 mV/div and from 500 mV/div
 * up. On a slow edge (a 1 kHz sine of 4 divisions on a real scope) the noise goes through 7
 * codes 15 to 25 times a second: the edge fires on the wrong slope and the counter counts
 * them. So a signal that goes well past the level on both sides gets 15 there too, until it gets
 * smaller or the trigger is missed. Called every 200 ms; returns the band to write, 0 = none. */
#define TL_WIDE 15
typedef struct { int on, good, idle, hold; } tl_wide_t;
static inline int tl_wide(tl_wide_t *w, int table, int h, int level, int lo, int hi, int triggered)
{
    if (w->on && h != TL_WIDE) w->on = w->good = 0;                 /* phoenix wrote its own */
    if (w->on) {
        w->idle = triggered ? 0 : w->idle + 1;
        if (w->idle < 5 && table < TL_WIDE && tl_inside(level, TL_WIDE + 2, lo, hi)) return 0;
        w->on = w->good = 0;
        w->hold = 25;
        return table;
    }
    if (w->hold) { w->hold--; return 0; }
    if (!triggered || h != table || table >= TL_WIDE || !tl_inside(level, TL_WIDE + 5, lo, hi)) { w->good = 0; return 0; }
    if (++w->good < 5) return 0;
    w->on = 1;
    w->idle = 0;
    return TL_WIDE;
}

/* The FPGA compares single samples with the band, and the samples of a fast wave
 * miss its tops: at 180 MHz and 500 MSa/s the highest one of a period can be as low
 * as cos(pi * 180 / 500) = 0.43 of the height. With phoenix's 15 codes and a
 * wave of 18 the counter showed 109 to 179.8 MHz for 180 MHz, and edges were
 * missed for the trigger too; with 8 codes it was right. This is the largest band for a
 * signal that goes `a` codes past the level on its smaller side and counts f
 * times a second: 0.6 of that height (1 - 4 x^2 for the cosine). An edge this fast
 * is through the band in a sample or two, so noise needs no more. A wide band
 * makes f too low, the next one is then a little narrower, until all the edges
 * count. 1000: no limit */
#define TL_ANY 1000
static inline int tl_fast(int a, double f)
{
    if (!(f >= 15e6)) return TL_ANY;
    double x = f < 225e6 ? f / 500e6 : 0.45, h = 0.6 * a * (1 - 4 * x * x);
    return h < 2 ? 2 : (int)h;
}

/* called every 200 ms, with the band h of now and phoenix's (table); returns the
 * one to write, 0 = none. A write starts the counters anew: for a second or two they
 * say 0. So the band is given back only when there was no fast signal for 5 s. Until
 * then the signal is taken for the fast one it was: phoenix writes its own band again
 * with some settings (500 ns to 20 us/div), the count then says some hundred Hz, and
 * by that nobody would know the signal again */
typedef struct { int on, idle; double f; } tl_hold_t;
static inline int tl_hold(tl_hold_t *s, int table, int h, int level, int lo, int hi, double f)
{
    int fast = f >= 15e6, a = level - lo < hi - level ? level - lo : hi - level;
    if (fast) s->f = f;
    else if (s->on) f = s->f;
    int most = hi > lo && a > 0 ? tl_fast(a, f) : TL_ANY;
    if (!fast || most >= table) {
        if (!s->on) return 0;
        if (++s->idle >= 25) {
            s->on = s->idle = 0;
            return h < table ? table : 0;
        }
        if (most >= table) return 0;
    } else {
        s->on = 1;
        s->idle = 0;
    }
    return h > most + 1 || h < most - 2 ? most : 0;
}

/* the middle of the signal, if an edge there could fire; else NO_LEVEL */
#define NO_LEVEL 1000
#define LEVEL_LIMIT 100                 /* the marker's range, 4 divisions */
static inline int tl_middle(int h, int lo, int hi)
{
    if (hi - lo < 2 * h + 4) return NO_LEVEL;       /* too small for the band */
    int m = (hi + lo) / 2;
    if (m > LEVEL_LIMIT) m = LEVEL_LIMIT;
    if (m < -LEVEL_LIMIT) m = -LEVEL_LIMIT;
    return tl_inside(m, h, lo, hi) ? m : NO_LEVEL;
}

/* Auto Level, called every 200 ms. It acts after WAIT calls without a
 * trigger, on extremes that stayed within 4 codes for two calls, and not
 * again for the same signal, level and band when that did not help. A level
 * someone just moved is left alone for MOVED calls more. */
#define TL_WAIT  5
#define TL_MOVED 10
typedef struct {
    int wait;                            /* calls without a trigger; < 0: longer */
    int level, seen;                     /* the level at the last call */
    int lo, hi, have;                    /* the extremes at the last call */
    int tlo, thi, tlevel, th, tried;     /* what was tried last */
} tl_auto_t;

static inline int tl_near(int a, int b) { return a - b < 5 && b - a < 5; }

/* state: 0 no trigger, 1 triggered, 2 not known at this moment. Returns the
 * level to set, or NO_LEVEL. */
static inline int tl_step(tl_auto_t *a, int state, int level, int h, int lo, int hi)
{
    int same = a->have && tl_near(lo, a->lo) && tl_near(hi, a->hi);
    a->lo = lo; a->hi = hi; a->have = 1;
    if (!a->seen || level != a->level) {
        if (a->seen) a->wait = TL_WAIT - TL_MOVED;
        a->seen = 1; a->level = level;
    }
    if (state == 1) { a->wait = 0; a->tried = 0; return NO_LEVEL; }
    if (state == 0 && a->wait < TL_WAIT) a->wait++;
    if (a->wait < TL_WAIT || !same || tl_inside(level, h, lo, hi)) return NO_LEVEL;
    if (a->tried && a->tlevel == level && a->th == h && tl_near(lo, a->tlo) && tl_near(hi, a->thi)) return NO_LEVEL;
    int m = tl_middle(h, lo, hi);
    if (m == NO_LEVEL || m == level) return NO_LEVEL;
    a->tried = 1; a->tlevel = m; a->th = h; a->tlo = lo; a->thi = hi;
    a->level = m; a->wait = 0;
    return m;
}

/* Auto puts the level into the middle of the wave. When the wave has a hump or a step just there, the edge
 * fires now on the hump, now after it: 50 MHz with another channel's 100 MHz on it stood at two
 * places. h: how many points have each code (+ 128). The level is better where the wave is the
 * shortest time. It is moved when the wave is longer at the middle than a triangle would be, and by
 * four tenths or more shorter at another level, a fifth of the height or more from top and base: to the
 * middle of the widest range of such levels. NO_LEVEL: it is good as it is */
static inline int tl_clear(const int32_t h[256], int level)
{
    int lo = 0, hi = 255, all = 0, best = 0, wide = 0, run = 0;
    while (lo < 256 && !h[lo]) lo++;
    while (hi > lo && !h[hi]) hi--;
    int pp = hi - lo, w = pp / 16 > 1 ? pp / 16 : 1, at = level + 128, near = 0, min = 1 << 30;
    if (pp < 16 || at - w < lo || at + w > hi) return NO_LEVEL;
    for (int i = lo; i <= hi; i++) all += h[i];
    for (int i = at - w; i <= at + w; i++) near += h[i];
    if ((double)near * pp < 1.2 * (2 * w + 1) * all) return NO_LEVEL;
    for (int turn = 0; turn < 2; turn++)                        /* the shortest time, then the levels with not much more */
        for (int l = lo + pp / 5; l <= hi - pp / 5; l++) {
            int sum = 0;
            for (int i = l - w; i <= l + w; i++) sum += h[i];
            if (!turn) { if (sum < min) min = sum; continue; }
            run = sum <= 1.4 * min && sum <= 0.6 * near ? run + 1 : 0;
            if (run > wide) { wide = run; best = l - run / 2; }
        }
    return wide ? best - 128 : NO_LEVEL;
}

/* Auto counts with a band of 10 codes, 5 % of a wave of 200. A wave with a second, smaller hump in each
 * period is counted twice by that: 50 MHz with another channel's 100 MHz on it was 100 MHz. `again` is a
 * count with a band of a quarter of the wave. When it is a whole number of times less, it is right. Not
 * when it is something between: in a mixture of two signals it only misses the lower tops */
static inline double tl_humps(double f, double again, double gate_hz)
{
    if (!(again >= 20 * gate_hz) || !(f > 1.5 * again)) return f;
    double n = f / again, whole = (double)(int)(n + 0.5), off = n - whole, can = 0.01 + 1.5 * n * gate_hz / again;
    return whole <= 10 && (off < 0 ? -off : off) <= (can < 0.1 ? can : 0.1) ? again : f;
}

/* Which of two signals Auto takes for the trigger and the time base: f their frequencies
 * (any unit, 0 = not known), size their heights in volts, 0 = no wave there. The slowest one:
 * a signal made by dividing another stands still then, and so does the other one, and a few
 * periods of it are on the screen. The first of two that are nearly as fast (the count of
 * 10 ms is not sure to 25 % for a slow one), and none of less than a fifth of the larger
 * one's height: hum on an open probe. -1: none, as phoenix has it */
static inline int tl_source(const double f[2], const double size[2])
{
    double big = size[0] > size[1] ? size[0] : size[1];
    int s = -1;
    for (int c = 0; c < 2; c++)
        if (f[c] > 0 && size[c] > 0 && size[c] * 5 >= big && (s < 0 || f[c] < 0.75 * f[s])) s = c;
    return s;
}

#endif
