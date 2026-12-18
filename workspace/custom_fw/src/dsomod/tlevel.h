/* tlevel.h - the edge trigger's band and automatic level: the decisions of
 * ptrig.c, without phoenix, so "make test-trig" can check them on the PC.
 * Levels and signal extremes are codes of the screen, 25 to a division,
 * -128..127 (docs/TRIGGER.md#sensitivity, #auto-level). */
#ifndef TLEVEL_H
#define TLEVEL_H

#include <stdint.h>

enum { SENS_NORMAL, SENS_HIGH, SENS_LOW, SENS_AUTO };

/* phoenix's band h for a V/div step, at the chosen sensitivity: half of it
 * (at least 2 codes), or twice it. Auto starts from phoenix's (tl_noisy) */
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

/* Auto sensitivity, for one frame of the source: the band its noise asks for. A rising edge fires on the
 * way down when the signal, after it was below level - h, comes back up to the level before it is through:
 * half a period off on a slow sine with noise or another signal's steps on it (docs/TRIGGER_ENGINE.md).
 * So on each way down, from `far` above the level to `far` below it, the deepest point under the level
 * that has a point at or above the level after it says how wide the band must be: a band of that many
 * codes never arms there. A falling edge the same way upside down. far is 3/4 of the way from the level
 * to the frame's nearer extreme, the extremes taken at 4 and 96 % of its points: the Si5351's 10 MHz
 * square at 1 us/div had plateaus at -20 and 21 codes and spikes to -52 and 53 at its edges, and from the
 * spikes no way down ended on its plateau: the next edge up came back by 37 codes (measured). s: the points,
 * codes of the screen; pairs: they are the lowest and the highest of some samples each, in no known order
 * (the slow time bases), so that only a later pair's highest comes back: an edge inside one pair is not
 * noise. Returns the band (0: nothing came back), -1: the frame has no way down through the level;
 * *ways: how many ways down it has */
static inline int tl_back(const int16_t *s, int n, int level, int falling, int pairs, int *ways_out)
{
    int cnt[256] = { 0 }, lo = -128, hi = 127, step = pairs ? 2 : 1;
    for (int i = 0; i < n; i++) cnt[s[i] < -128 ? 0 : s[i] > 127 ? 255 : s[i] + 128]++;
    for (int sum = 0; lo < 127 && (sum += cnt[lo + 128]) <= n / 25; lo++) ;
    for (int sum = 0; hi > -128 && (sum += cnt[hi + 128]) <= n / 25; hi--) ;
    int g = falling ? -1 : 1, l = g * level, top = falling ? -lo : hi, bot = falling ? -hi : lo;
    int a = top - l < l - bot ? top - l : l - bot;
    if (ways_out) *ways_out = 0;
    if (a < 6) return -1;
    int far = a * 3 / 4, in = 0, low = 0, need = 0, ways = 0;
    for (int i = 0; i + step <= n; i += step) {
        int u = g * s[i], v = pairs ? g * s[i + 1] : u;
        int least = u < v ? u : v, most = u > v ? u : v;
        if (most >= l + far) { in = 1; low = least; if (least <= l - far) in = 0, ways++; continue; }
        if (!in) continue;
        if (most >= l && l - low > need) need = l - low;
        if (least < low) low = least;
        if (least <= l - far) { in = 0; ways++; }
    }
    if (ways_out) *ways_out = ways;
    return ways ? need : -1;
}

/* Auto sensitivity, every 200 ms: phoenix's band, or wider when the source's edge needs it. Two things say
 * so. need: the most the frames of the last second asked for (tl_back), -1: not known. And the captures
 * that went through the level on the asked slope (right) and on the other one (wrong) since the last call
 * (palign_slope). The frames do not show all the FPGA compares: at 200 us/div they hold one sample of 800,
 * and another signal's 10 MHz steps of 15 codes on a 1 kHz sine were in step with that, a slow wobble in
 * the frames, while the edge fired on the way down about as often as on the way up (measured on the real
 * scope). So a second in which 2 captures or more, an eighth of them or more, went the other way makes
 * the band half as wide again (4 codes more at least), and so do 5 s with 3 or more, a sixteenth; that is
 * learned until the V/div step (key) changes or a second passes without a trigger. With a small signal
 * the captures hardly tell a slope (the steps move the trigger along it); there the counter, which
 * compares with the same band, said 135 to 207 kHz for the 1 kHz sine, and with a band that kept all
 * captures on their slope, 1.2 kHz: noise that comes back on the way up counts that edge twice. So
 * 3 calls of a second with counting (the counter is no clock and says more than the frames' own
 * frequency) are taken the same way. From need the band is half as much more than it, and 2 codes:
 * a frame has only some of the samples the FPGA compares (with noise alone, 4 codes rms, a quarter more
 * still let 2 of 40 periods fire on the way down in a model). Never more than TL_PART tenths of the way
 * from the level to the signal's nearer extreme, so that a small signal still gets through it, nor than
 * 60 codes, as Noise Rej. (0.6 kept the counter of that small sine at 4 to 14 kHz.) A learned band is written at once, one from need after a second that asked
 * for 3 codes more; narrower after 5 s that asked for 4 less, or at once when the signal got too small
 * for it. A second without a trigger gives phoenix's back, and nothing more for 5 s; so do 5 s without
 * either reason. table: phoenix's band, h: the one now. Returns the band to write, 0 = none */
#define TL_PART 8
typedef struct { int h, learn, key, up, down, idle, hold, gone, n, right, wrong, n5, right5, wrong5, counting, level, settle; } tl_noise_t;
static inline int tl_noisy(tl_noise_t *w, int table, int h, int key, int level, int lo, int hi, int need,
                           int right, int wrong, int counting, int triggered)
{
    /* (for 2 s after a change the captures and the counter can be of what was before: not counted) */
    if (key != w->key) w->key = key, w->learn = 0, w->settle = 10;
    if (level != w->level) w->level = level, w->settle = 10;
    if (w->h && h != w->h) w->h = w->up = w->down = 0, w->settle = 10;     /* phoenix wrote its own */
    if (w->settle > 0) { w->settle--; right = wrong = counting = 0; }
    if (w->h) {
        w->idle = triggered ? 0 : w->idle + 1;
        if (w->idle >= 5) { *w = (tl_noise_t){ .key = key, .hold = 25 }; return table; }
    }
    if (w->hold) { w->hold--; return 0; }
    if (hi <= lo) { w->up = 0; return 0; }
    int a = level - lo < hi - level ? level - lo : hi - level, most = a * TL_PART / 10, cur = w->h ? w->h : h;
    if (most > 60) most = 60;
    w->right += right;
    w->wrong += wrong;
    w->counting += counting != 0;
    w->right5 += right;
    w->wrong5 += wrong;
    if (++w->n >= 5) {
        int all = w->right + w->wrong, all5 = w->right5 + w->wrong5, b = cur > w->learn ? cur : w->learn;
        if ((all >= 4 && w->wrong >= 2 && 8 * w->wrong >= all) || (w->wrong5 >= 3 && 16 * w->wrong5 >= all5) || w->counting >= 3) {
            w->learn = b + b / 2 > b + 4 ? b + b / 2 : b + 4;
            if (w->learn > 60) w->learn = 60;
            w->n5 = w->right5 = w->wrong5 = 0;
        } else if (++w->n5 >= 5) w->n5 = w->right5 = w->wrong5 = 0;
        w->n = w->right = w->wrong = w->counting = 0;
    }
    if (need < 0 && !w->learn) {
        w->up = 0;
        if (w->h && ++w->gone >= 25) { w->h = w->down = w->gone = 0; return table; }
        return 0;
    }
    w->gone = 0;
    int want = need < 0 ? 0 : need + need / 2 + 2, learned = w->learn > most ? most : w->learn;
    if (want > most) want = most;
    if (want < learned) want = learned;
    if (want < table) want = table;
    if (w->h && w->h > most) { w->h = want > table ? want : 0; w->up = w->down = 0; return want; }
    if (want > cur + 2) {
        w->down = 0;
        if (want != learned && ++w->up < 5) return 0;
    } else if (w->h && want < cur - 3) {
        w->up = 0;
        if (++w->down < 25) return 0;
    } else { w->up = w->down = 0; return 0; }
    w->up = w->down = 0;
    w->h = want > table ? want : 0;
    w->idle = 0;
    return want;
}

/* Auto sensitivity for the counter of the channel that is not the trigger's source (pmeas.c, once a
 * second). It counts the crossings of its own level and band, and nothing triggers on them: there is no
 * capture to tell a wrong edge by, only the frames and the counter itself. A 1 kHz sine of 3 Vpp with
 * ±0.3 V of a 10 MHz square on it, 15 codes each way at 500 mV/div, counted 509 kHz with the 15 codes it
 * had (real scope). base: the band it has without Auto (pmeas.c: a fifth of the height, 4 to 15); most:
 * the most it may have; need: what the frames of the last second asked for (tl_back), -1 not known;
 * counting: the counter said more than the frames' own frequency. Wider at once: to 1.5 times need and
 * 2 codes, or by half (4 codes at least) after a second of counting, which it keeps for that V/div step
 * (key); narrower after 10 s that asked for 4 codes less. For 2 s after a change the counter starts again
 * (writing the band clears it) and is not looked at. Returns the band */
typedef struct { int key, h, learn, down, settle; } tl_count_t;
static inline int tl_count(tl_count_t *w, int key, int base, int most, int need, int counting)
{
    if (key != w->key) *w = (tl_count_t){ .key = key, .settle = 2 };
    if (most < base) most = base;
    int cur = w->h ? w->h : base;
    if (w->settle > 0) { w->settle--; counting = 0; }
    if (counting) {
        int b = cur + cur / 2 > cur + 4 ? cur + cur / 2 : cur + 4;
        if (b > w->learn) w->learn = b;
    }
    int want = need >= 0 ? need + need / 2 + 2 : 0;
    if (want < w->learn) want = w->learn;
    if (want < base) want = base;
    if (want > most) want = most;
    if (want > cur || cur > most) w->down = 0;
    else if (want < cur - 3) { if (++w->down < 10) want = cur; else w->down = 0; }
    else { w->down = 0; want = cur; }
    if (want != cur) w->settle = 2;
    w->h = want;
    return want;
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
