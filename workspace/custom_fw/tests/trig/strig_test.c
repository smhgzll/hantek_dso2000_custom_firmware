/* strig_test.c - the software trigger (strig.h) on made-up records: band-limited
 * sine, square, triangle and pulse waves at numbers of samples a period that are
 * not whole, small and noisy signals, glitches, both slopes and Either, and two
 * channels at frequencies that are not in step. make test-trig */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "../../src/dsomod/strig.h"

static long checks, failed;
#define CHECK(c, ...) do { checks++; if (!(c)) { failed++; if (failed < 30) { printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); puts(""); } } } while (0)

static uint64_t rs = 88172645463325252ull;
static double rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return (double)(rs >> 11) / 9007199254740992.0; }
static double gauss(void) { double u = rnd() + 1e-12, v = rnd(); return sqrt(-2 * log(u)) * cos(2 * M_PI * v); }

/* ---- waves: the ideal shape through its first 40 harmonics below 0.45 of the sample rate */
enum { SINE, SQUARE, TRIANGLE, PULSE, KINDS };
static const char *NAME[KINDS] = { "sine", "square", "triangle", "pulse" };
#define HN 40
static double ca[KINDS][HN + 1], cb[KINDS][HN + 1], scale[KINDS], mid[KINDS];

static double ideal(int k, double u)
{
    u -= floor(u);
    if (k == SINE) return sin(2 * M_PI * u);
    if (k == SQUARE) return u < 0.5 ? 1 : -1;
    if (k == TRIANGLE) return u < 0.5 ? 4 * u - 1 : 3 - 4 * u;
    return u < 0.1 ? 1 : -1;                                   /* 10 % */
}

static void harmonics(void)
{
    const int N = 4096;
    for (int k = 0; k < KINDS; k++) {
        for (int h = 0; h <= HN; h++) {
            double a = 0, b = 0;
            for (int i = 0; i < N; i++) {
                double u = (double)i / N, x = ideal(k, u);
                a += x * cos(2 * M_PI * h * u);
                b += x * sin(2 * M_PI * h * u);
            }
            ca[k][h] = (h ? 2.0 : 1.0) * a / N;
            cb[k][h] = 2.0 * b / N;
        }
    }
}

typedef struct { int kind, nh; double p, ph, amp, off, sigma; } wave_t;

static double raw(const wave_t *w, double t)
{
    double u = t / w->p + w->ph, s = 0;
    for (int h = 1; h <= w->nh; h++) s += ca[w->kind][h] * cos(2 * M_PI * h * u) + cb[w->kind][h] * sin(2 * M_PI * h * u);
    return s;
}

/* the curve without noise, in codes: the band-limited wave between off - amp and off + amp */
static double value(const wave_t *w, double t)
{
    return w->off + w->amp * (raw(w, t) - mid[w->kind]) * scale[w->kind];
}

static void setup(wave_t *w)
{
    w->nh = (int)(0.45 * w->p);
    if (w->nh < 1) w->nh = 1;
    if (w->nh > HN) w->nh = HN;
    double lo = 1e9, hi = -1e9;
    for (int i = 0; i < 2000; i++) {
        double x = raw(w, i * w->p / 2000);
        if (x < lo) lo = x;
        if (x > hi) hi = x;
    }
    mid[w->kind] = (hi + lo) / 2;
    scale[w->kind] = 2 / (hi - lo);
}

static void record(const wave_t *w, int16_t *x, int n)
{
    for (int i = 0; i < n; i++) {
        long v = lround(value(w, i) + w->sigma * gauss());
        x[i] = (int16_t)(v < -128 ? -128 : v > 127 ? 127 : v);
    }
}

/* the curve's crossing of `lv` with that slope nearest to t, within 3 samples or a
 * quarter period; NAN: none. g_slope: the curve's steepness there, codes a sample */
static double g_slope;
static double truth(const wave_t *w, double t, double lv, int slope)
{
    double span = w->p / 4 > 3 ? w->p / 4 : 3, best = NAN, step = span / 384;
    for (double a = t - span; a < t + span; a += step) {
        double fa = value(w, a) - lv, fb = value(w, a + step) - lv;
        int up = fa < 0 && fb >= 0, down = fa > 0 && fb <= 0;
        if (!((slope == ST_RISE && up) || (slope == ST_FALL && down))) continue;
        double l = a, r = a + step;
        for (int k = 0; k < 40; k++) {
            double m = (l + r) / 2, fm = value(w, m) - lv;
            if ((fm < 0) == (fa < 0)) l = m; else r = m;
        }
        if (isnan(best) || fabs(l - t) < fabs(best - t)) best = l;
    }
    if (!isnan(best)) g_slope = fabs(value(w, best + 0.01) - value(w, best - 0.01)) / 0.02;
    return best;
}

static al_w_t L[AL_ONE], R[AL_ONE];

/* the error of the place found, in samples, for one record: NAN when none was found */
static double one(const wave_t *w, int16_t *x, int n, st_cfg_t *c, double *found)
{
    record(w, x, n);
    st_env_t e;
    st_env(x, n, &e);
    st_hit_t h;
    int64_t ref = (int64_t)(n / 2) * AL_ONE + (int64_t)(rnd() * AL_ONE);
    if (!st_find(x, n, c, &e, ref, (int)w->p + 2, &h)) return NAN;
    double at = (double)h.at / AL_ONE;
    if (found) *found = at;
    double t = truth(w, at, h.level, h.slope);
    return isnan(t) ? 1e9 : at - t;
}

/* the places on clean waves: a straight line and the sinc; also what each costs */
static void accuracy(void)
{
    static int16_t x[4096];
    static const double P[] = { 2.5, 2.7, 3.3, 4.3, 6.1, 7.9, 13.3, 55.7, 333.3 };
    printf("between the samples: error rms / largest in 1/400 sample, and rms in codes (the error times the\n"
           "steepness there; the samples' own rounding is 0.29). 60 codes, no noise:\n");
    printf("  %-8s %7s  %-22s %-22s\n", "wave", "samples", "straight line", "sinc (8 samples)");
    for (int k = 0; k < KINDS; k++)
        for (unsigned j = 0; j < sizeof P / sizeof P[0]; j++) {
            if (k != SINE && P[j] < 6) continue;            /* nothing of the shape is left there */
            double e2[2] = { 0, 0 }, emax[2] = { 0, 0 }, c2[2] = { 0, 0 };
            int got[2] = { 0, 0 }, tries = 200;
            for (int t = 0; t < tries; t++) {
                wave_t w = { k, 0, P[j], rnd(), 60, rnd() * 20 - 10, 0 };
                setup(&w);
                for (int m = 0; m < 2; m++) {
                    st_cfg_t c = { (int)lround(w.off + (rnd() - 0.5) * 30), 4, ST_RISE, 0, 0, 0, m ? L : 0, m ? R : 0 };
                    uint64_t keep = rs;
                    double err = one(&w, x, 4096, &c, 0);
                    if (!m) rs = keep;                      /* the same record and place for both */
                    else rs = keep, one(&w, x, 4096, &c, 0);
                    if (isnan(err)) continue;
                    got[m]++;
                    c2[m] += err * g_slope * err * g_slope;
                    err *= AL_ONE;
                    e2[m] += err * err;
                    if (fabs(err) > emax[m]) emax[m] = fabs(err);
                }
            }
            double r0 = sqrt(e2[0] / (got[0] ? got[0] : 1)), r1 = sqrt(e2[1] / (got[1] ? got[1] : 1));
            double q0 = sqrt(c2[0] / (got[0] ? got[0] : 1)), q1 = sqrt(c2[1] / (got[1] ? got[1] : 1));
            printf("  %-8s %7.1f  %6.1f / %-6.1f %5.2f   %6.1f / %-6.1f %5.2f\n", NAME[k], P[j], r0, emax[0], q0, r1, emax[1], q1);
            CHECK(got[0] == tries && got[1] == tries, "%s at %g: found %d and %d of %d", NAME[k], P[j], got[0], got[1], tries);
            /* the sinc: no more than the rounding of the samples from 3.3 samples a period on, and
             * better than the line below 4.3; 8 samples are not enough at 2.5 (palign.h) */
            if (k == SINE && P[j] >= 3.3) CHECK(q1 < 0.45, "sinc at %g: %.2f codes", P[j], q1);
            if (k == SINE && P[j] <= 4.3) CHECK(r1 < r0 / 2, "sinc not better at %g: %.1f, %.1f", P[j], r1, r0);
            if (k == SINE && P[j] >= 13) CHECK(q0 < 0.45, "line at %g: %.2f codes", P[j], q0);
            if (P[j] >= 6) CHECK(q1 <= q0 + 0.1, "%s at %g: sinc %.2f, line %.2f codes", NAME[k], P[j], q1, q0);
        }
    /* the cost: a crossing found in the middle of a 4096-sample record */
    wave_t w = { SINE, 0, 13.3, 0.1, 60, 0, 0.7 };
    setup(&w);
    record(&w, x, 4096);
    st_env_t e;
    st_env(x, 4096, &e);
    for (int m = 0; m < 2; m++) {
        st_cfg_t c = { 0, 4, ST_RISE, 0, 1, 1, m ? L : 0, m ? R : 0 };
        st_hit_t h;
        struct timespec a, b;
        volatile int64_t sink = 0;
        (void)sink;
        clock_gettime(CLOCK_MONOTONIC, &a);
        for (int i = 0; i < 200000; i++) { st_find(x, 4096, &c, &e, (int64_t)(2000 + i % 64) * AL_ONE, 16, &h); sink += h.at; }
        clock_gettime(CLOCK_MONOTONIC, &b);
        printf("  cost on this PC, %s: %.0f ns a crossing\n", m ? "sinc" : "straight line",
               ((b.tv_sec - a.tv_sec) * 1e9 + (b.tv_nsec - a.tv_nsec)) / 200000);
    }
    struct timespec a, b;
    clock_gettime(CLOCK_MONOTONIC, &a);
    volatile int sink = 0;
    for (int i = 0; i < 2000; i++) { x[i & 4095] ^= 1; st_env(x, 4096, &e); sink += e.noise; }
    (void)sink;
    clock_gettime(CLOCK_MONOTONIC, &b);
    printf("  cost on this PC, st_env of 4096 samples: %.0f ns\n", ((b.tv_sec - a.tv_sec) * 1e9 + (b.tv_nsec - a.tv_nsec)) / 2000);
}

/* every crossing of x[0..n) in turn, as the next search would find it */
static int all(const int16_t *x, int n, const st_cfg_t *c, const st_env_t *e, double *at, int max)
{
    int k = 0;
    int64_t from = 0;
    st_hit_t h;
    while (k < max && from < (int64_t)n * AL_ONE) {
        /* the first one from `from` on: the nearest to a place just before it, looking forward only */
        int lv, b;
        if (!st_levels(c, e, &lv, &b)) break;
        int64_t best = -1;
        for (int64_t r = from / AL_ONE; r < n; r += 64) {
            if (st_find(x, n, c, e, r * AL_ONE, 64, &h) && h.at >= from) { best = h.at; break; }
            if (st_find(x, n, c, e, r * AL_ONE + 64 * AL_ONE, 64, &h) && h.at >= from) { best = h.at; break; }
        }
        if (best < 0) break;
        /* make sure nothing earlier at or after `from` was skipped */
        while (st_find(x, n, c, e, from, (int)((best - from) / AL_ONE) + 1, &h) && h.at >= from && h.at < best) best = h.at;
        at[k++] = (double)best / AL_ONE;
        from = best + 1;
    }
    return k;
}

/* slow noisy waves: one crossing a period with the noise's band, many without */
static void noise(void)
{
    static int16_t x[4096];
    static double at[512];
    for (int s = 1; s <= 4; s++) {
        double sigma = s * 0.75;
        int falses[2] = { 0, 0 }, periods = 0;
        for (int t = 0; t < 20; t++) {
            wave_t w = { t % KINDS == PULSE ? TRIANGLE : t % KINDS, 0, 900 + 200 * rnd(), rnd(), 30, rnd() * 10 - 5, sigma };
            setup(&w);
            record(&w, x, 4096);
            st_env_t e;
            st_env(x, 4096, &e);
            int want = 0;
            for (double u = 0; u < 4096; u += 1.0 / 8)
                if (value(&w, u) < w.off && value(&w, u + 1.0 / 8) >= w.off) want++;
            periods += want;
            for (int m = 0; m < 2; m++) {
                st_cfg_t c = { (int)lround(w.off), 2, ST_RISE, 0, m, 0, 0, 0 };
                int k = all(x, 4096, &c, &e, at, 512);
                falses[m] += abs(k - want) > 1 ? abs(k - want) : 0;
            }
        }
        printf("noise %.2f codes rms, slow waves of 30 codes: crossings too many, band 2: %d, with the noise's band: %d (%d periods)\n",
               sigma, falses[0], falses[1], periods);
        /* at 3 codes (a wave of 30 codes, 10 times the noise) a few are left: docs/TRIGGER_ENGINE.md */
        if (s < 4) CHECK(falses[1] == 0, "noise %.2f: %d wrong crossings with the noise's band", sigma, falses[1]);
        else CHECK(falses[1] <= periods / 20, "noise %.2f: %d wrong crossings with the noise's band", sigma, falses[1]);
        if (s >= 2) CHECK(falses[0] > 0, "noise %.2f: the test does not make wrong crossings without it", sigma);
    }
    /* the noise's size */
    for (int s = 1; s <= 8; s++) {
        double sigma = s * 0.5, sum = 0;
        for (int t = 0; t < 10; t++) {
            wave_t w = { t % KINDS, 0, 300 + 900 * rnd(), rnd(), 50, 0, sigma };
            setup(&w);
            record(&w, x, 4096);
            st_env_t e;
            st_env(x, 4096, &e);
            sum += e.noise / 16.0;
        }
        double got = sum / 10, want = sqrt(sigma * sigma + 1.0 / 12);
        printf("noise %.1f codes rms (with the codes' own %.2f): taken as %.2f\n", sigma, want, got);
        CHECK(fabs(got - want) < 0.2 * want + 0.15, "noise %.2f taken as %.2f", want, got);
    }
}

/* small signals with noise: still one place a period, near the right one */
static void small(void)
{
    static int16_t x[4096];
    for (int a = 3; a <= 12; a += 3) {
        double e2 = 0;
        int got = 0, tries = 200, wrong = 0;
        for (int t = 0; t < tries; t++) {
            wave_t w = { SINE, 0, 40 + 60 * rnd(), rnd(), a, 0, 0.6 };
            setup(&w);
            st_cfg_t c = { 0, 1, ST_RISE, 0, 1, 1, 0, 0 };
            double err = one(&w, x, 4096, &c, 0);
            if (isnan(err)) continue;
            got++;
            if (fabs(err) > w.p / 8) wrong++;
            else e2 += err * err;
        }
        printf("sine of %d codes and 0.6 noise: found %d of %d, wrong %d, rms %.3f sample\n", a, got, tries, wrong,
               sqrt(e2 / (got - wrong > 0 ? got - wrong : 1)));
        if (a >= 6) CHECK(got == tries && wrong == 0, "%d codes: found %d, wrong %d", a, got, wrong);
    }
}

/* glitches: short pulses past the level are not edges with width */
static void glitches(void)
{
    static int16_t x[4096];
    int seen[2] = { 0, 0 }, rejected = 0, kept = 0;
    for (int t = 0; t < 300; t++) {
        wave_t w = { SQUARE, 0, 300 + 100 * rnd(), rnd(), 40, 0, 0.5 };
        setup(&w);
        record(&w, x, 4096);
        /* a glitch of 1 or 2 samples up from the low part and one down from the high part */
        int g = 0;
        for (int i = 20; i < 4070; i++) {
            double u = i / w.p + w.ph;
            u -= floor(u);
            if (fabs(u - 0.75) < 0.5 / w.p && !g) { x[i] = 40; if (t & 1) x[i + 1] = 40; g = i; }
            if (fabs(u - 0.25) < 0.5 / w.p) { x[i] = -40; }
        }
        if (!g) continue;
        st_env_t e;
        st_env(x, 4096, &e);
        for (int m = 0; m < 2; m++) {
            st_cfg_t c = { 0, 5, ST_RISE, m ? 4 : 0, 0, 0, 0, 0 };
            st_hit_t h;
            if (!st_find(x, 4096, &c, &e, (int64_t)g * AL_ONE, (int)w.p, &h)) continue;
            double at = (double)h.at / AL_ONE, tt = truth(&w, at, h.level, ST_RISE);
            int edge = !isnan(tt) && fabs(at - tt) < 0.5;
            if (!m) seen[edge]++;
            else if (edge) kept++;
            else rejected++;
        }
    }
    printf("glitches: without width the glitch was taken %d times, the edge %d; with width 4 the edge %d, a glitch %d\n",
           seen[0], seen[1], kept, rejected);
    CHECK(seen[0] > 250, "the glitches are not glitches: %d", seen[0]);
    CHECK(rejected == 0 && kept > 250, "width 4: edge %d, glitch %d", kept, rejected);
}

/* slopes: falling and Either; and the level to the middle with adapt */
static void slopes(void)
{
    static int16_t x[4096];
    int bad = 0, n = 0, rises = 0, falls = 0;
    for (int t = 0; t < 300; t++) {
        wave_t w = { t % 3, 0, 20 + 200 * rnd(), rnd(), 50, rnd() * 20 - 10, 0.5 };
        setup(&w);
        for (int s = ST_RISE; s <= ST_EITHER; s++) {
            st_cfg_t c = { (int)lround(w.off), 4, s, 0, 1, 0, L, R };
            double found = 0, err = one(&w, x, 4096, &c, &found);
            n++;
            if (isnan(err) || fabs(err) * g_slope > 2.5) { bad++; continue; }      /* 4 times the noise */
            if (s == ST_EITHER) {
                double tr = truth(&w, found, c.level, ST_RISE), sr = g_slope, tf = truth(&w, found, c.level, ST_FALL), sf = g_slope;
                if (!isnan(tr) && fabs(tr - found) * sr < 2.5) rises++;
                if (!isnan(tf) && fabs(tf - found) * sf < 2.5) falls++;
            }
        }
    }
    printf("slopes: %d of %d places wrong or missing; Either took %d rising and %d falling edges\n", bad, n, rises, falls);
    CHECK(bad == 0, "%d wrong", bad);
    CHECK(rises > 60 && falls > 60, "Either: %d up, %d down", rises, falls);
    /* the level beyond the signal */
    int none = 0, middle = 0;
    for (int t = 0; t < 100; t++) {
        wave_t w = { SINE, 0, 50 + 50 * rnd(), rnd(), 30, rnd() * 40 - 20, 0.5 };
        setup(&w);
        record(&w, x, 4096);
        st_env_t e;
        st_env(x, 4096, &e);
        st_cfg_t c = { (int)w.off + (t & 1 ? 45 : -45), 4, ST_RISE, 0, 0, 0, 0, 0 };
        st_hit_t h;
        if (!st_find(x, 4096, &c, &e, 2000 * AL_ONE, 120, &h)) none++;
        c.adapt = 1;
        if (st_find(x, 4096, &c, &e, 2000 * AL_ONE, 120, &h) && abs(h.level - (int)lround(w.off)) <= 2) middle++;
    }
    printf("a level beyond the signal: none %d of 100; with adapt in its middle %d of 100\n", none, middle);
    CHECK(none == 100 && middle == 100, "none %d, middle %d", none, middle);
}

/* two channels that are not in step, the trigger on CH1: CH2 is placed by its own
 * crossing next to the trigger. Its place on the screen should not move from capture to
 * capture, whatever the phase between the two. rate: samples a second; f1, f2 in Hz */
static void two(double rate, double f1, double f2, int k1, int k2, double sigma)
{
    static int16_t a[4096], b[4096], keep[4096];
    const int n = 4096;
    double p1 = rate / f1, p2 = rate / f2, e2 = 0, emax = 0, c2 = 0;
    int got = 0, tries = 300, same = 1;
    for (int t = 0; t < tries; t++) {
        /* the hardware trigger holds CH1 at the record's middle; CH2 comes at any phase */
        wave_t w1 = { k1, 0, p1, 0, 40, 0, sigma }, w2 = { k2, 0, p2, rnd(), 35, 5, sigma };
        setup(&w1);
        double c1 = truth(&w1, 0, 0, ST_RISE);
        if (isnan(c1)) c1 = 0;
        w1.ph = -(n / 2 - c1) / p1;                         /* a rising crossing at n/2 */
        w1.ph -= floor(w1.ph);
        record(&w1, a, n);
        setup(&w2);
        record(&w2, b, n);
        memcpy(keep, b, sizeof keep);
        st_env_t e1, e2_;
        st_env(a, n, &e1);
        st_env(b, n, &e2_);
        st_cfg_t c1c = { 0, 4, ST_RISE, 0, 1, 0, L, R }, c2c = { 5, 4, ST_RISE, 0, 1, 0, L, R };
        st_hit_t h1, h2;
        /* the trigger, as the record's middle says; then CH2's crossing next to it */
        if (!st_find(a, n, &c1c, &e1, (int64_t)(n / 2) * AL_ONE, (int)p1 / 2 + 2, &h1)) continue;
        if (!st_find(b, n, &c2c, &e2_, h1.at, (int)p2 + 2, &h2)) continue;
        same &= !memcmp(keep, b, sizeof keep);
        got++;
        /* CH2 drawn from h2 - h1 later: where its true crossing lands, against the trigger */
        double t2 = truth(&w2, (double)h2.at / AL_ONE, 5, ST_RISE), d = (t2 - (double)h2.at / AL_ONE);
        if (isnan(t2)) d = 1e9;
        e2 += d * d;
        c2 += d * g_slope * d * g_slope;
        if (fabs(d) > emax) emax = fabs(d);
    }
    double rms = sqrt(e2 / (got ? got : 1)), rc = sqrt(c2 / (got ? got : 1)), noise = sqrt(sigma * sigma + 1.0 / 12);
    printf("CH1 %s %g Hz, CH2 %s %g Hz at %g Sa/s (%.1f and %.1f samples a period, noise %.1f): placed %d of %d;\n"
           "    CH2's crossing moves %.4f samples rms (%.3f at most), %.2f codes rms against noise of %.2f\n",
           NAME[k1], f1, NAME[k2], f2, rate, p1, p2, sigma, got, tries, rms, emax, rc, noise);
    CHECK(got == tries, "found %d of %d", got, tries);
    /* no more than the noise of one sample makes at the edge, and the interpolation adds to it (what a
     * trigger on CH2 itself would give at best); slow edges get less from the straight line */
    CHECK(rc <= 1.25 * noise && emax < p2 / 8, "CH2 moves by %.2f codes rms, %.3f samples at most", rc, emax);
    if (p2 > 300) CHECK(rc <= 0.75 * noise, "slow CH2: %.2f codes rms", rc);
    CHECK(same, "the record was changed");
}

static void holdoff(void)
{
    st_hold_t h = { 0, 0 };
    int shown = 0;
    for (uint64_t t = 0; t < 10000; t += 7) shown += st_hold(&h, t, 1000);   /* a frame every 7 ms, holdoff 1 s */
    CHECK(shown == 10, "shown %d of 10 s", shown);
    st_hold_t z = { 0, 0 };
    shown = 0;
    for (uint64_t t = 0; t < 1000; t += 7) shown += st_hold(&z, t, 0);
    CHECK(shown == 143, "no holdoff: %d", shown);
    /* the hardware holdoff's count (W 0x0a) at 125 MHz: as phoenix below 147.6 ms, right above it */
    static const struct { double s; uint32_t want, phoenix; } H[] = {
        { 20e-9, 1, 1 }, { 1e-3, 124999, 124999 }, { 0.1, 12499999, 12499999 }, { 0.14, 17499999, 17499999 },
        /* what phoenix wrote on a DSO2D15 (read back from its copy of the registers) */
        { 0.15, 18749999, 303254 }, { 0.2, 24999999, 6553254 }, { 1, 124999999, 14319534 }, { 5, 624999999, 16257444 },
        { 34, 4249999999u, 0 }, { 40, 0xffffffffu, 0 }, { 8e-9, 0, 0 }, { 0, 0, 0 } };
    for (unsigned i = 0; i < sizeof H / sizeof H[0]; i++) {
        int64_t ps = (int64_t)llround(H[i].s * 1e12);
        uint32_t got = st_hold_count(ps, 125000000u);
        CHECK(got == H[i].want, "holdoff %g s: %u counts, want %u", H[i].s, got, H[i].want);
        if (H[i].s > 30 || H[i].s < 10e-9) continue;
        /* phoenix's own way: the product in 64 bits (wraps), a double, / 1e12, - 1, to unsigned */
        double x = (double)((uint64_t)ps * 125000000u) / 1e12 - 1;
        uint32_t ph = x < 0 ? 0 : (uint32_t)x;
        CHECK(ph == H[i].phoenix, "phoenix's holdoff %g s: %u counts, seen %u", H[i].s, ph, H[i].phoenix);
    }
    /* against a long division in long double, from 8 ns to 34 s */
    int off = 0;
    for (int i = 0; i < 20000; i++) {
        int64_t ps = (int64_t)(8000 * pow(34e12 / 8000, i / 19999.0)) + (i * 7919) % 1000;
        long double x = (long double)ps * 125000000.0L / 1e12L;
        uint32_t want = x < 1 ? 0 : (uint32_t)(floorl(x) - 1);
        off += st_hold_count(ps, 125000000u) != want;
    }
    CHECK(off == 0, "holdoff counts: %d of 20000 not the exact ones", off);
}

int main(void)
{
    harmonics();
    al_weights(L, R);
    accuracy();
    noise();
    small();
    glitches();
    slopes();
    /* the owner's pairs, and frequencies in step, whole multiples, a phase between them */
    two(100e3, 100, 70, SINE, SINE, 0.7);
    two(1e6, 1e3, 1.3e3, SINE, SINE, 0.7);
    two(1e6, 1e3, 1.3e3, SQUARE, TRIANGLE, 0.7);
    two(250e6, 10e6, 7e6, SINE, SINE, 0.7);
    two(250e6, 10e6, 7e6, SQUARE, SQUARE, 0.7);
    two(500e6, 10e6, 7e6, SINE, SINE, 0.7);
    two(100e6, 1e6, 1e6, SINE, SINE, 0.7);
    two(100e6, 1e6, 2e6, SINE, PULSE, 0.7);
    two(100e6, 1e6, 3e6, TRIANGLE, SINE, 0.7);
    two(100e6, 1e6, 1.01e6, SINE, SINE, 2.0);
    holdoff();
    printf("%ld checks, %ld wrong\n", checks, failed);
    return failed != 0;
}
