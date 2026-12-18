/* tlevel_test.c - tlevel.h (the edge trigger's band and Auto Level) against
 * a small model of the edge trigger: it arms when the signal has been below
 * level - h and fires when it then reaches the level (rising), the other
 * way round for falling. make test-trig */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "../../src/dsomod/tlevel.h"

static long checks, failed;
#define CHECK(c, ...) do { checks++; if (!(c)) { failed++; if (failed < 20) { printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); puts(""); } } } while (0)

/* does a sine between lo and hi trigger at this level? */
static int fires(int level, int h, int lo, int hi, int falling)
{
    int armed = 0;
    for (int i = 0; i < 720; i++) {
        int c = (int)lround((hi + lo) / 2.0 + (hi - lo) / 2.0 * sin(i * M_PI / 180));
        if (falling) {
            if (c > level + h) armed = 1;
            else if (armed && c <= level) return 1;
        } else {
            if (c < level - h) armed = 1;
            else if (armed && c >= level) return 1;
        }
    }
    return 0;
}

/* the model runs `calls` ticks of 200 ms; returns the levels set */
static int run(tl_auto_t *a, int *level, int h, int lo, int hi, int falling, int calls)
{
    int sets = 0;
    for (int i = 0; i < calls; i++) {
        int n = tl_step(a, fires(*level, h, lo, hi, falling), *level, h, lo, hi);
        if (n != NO_LEVEL) { *level = n; sets++; }
    }
    return sets;
}

/* the level after Auto: where the edges of a wave are clear of its humps */
static int cleared(int kind, double amp, double ph, double off)
{
    int32_t h[256] = { 0 };
    for (int f = 0; f < 4; f++)
        for (int i = 0; i < 600; i++) {
            double t = i / 150.0 + ph + f * 0.21, p = t - floor(t), x;
            if (kind == 0) x = sin(2 * M_PI * t);
            else if (kind == 1) x = p < 0.5 ? 1 : -1;
            else if (kind == 2) x = p < 0.5 ? 4 * p - 1 : 3 - 4 * p;
            else if (kind == 3) x = p < 0.1 ? 1 : -1;
            else if (kind == 4) x = p < 0.3 ? 1 : p < 0.6 ? 0 : -1;                /* a step in the middle */
            else x = (sin(2 * M_PI * t) + 0.75 * sin(4 * M_PI * t + 2.6)) / 1.55;  /* a hump in the middle */
            h[(int)lrint(amp * x + off + (rand() % 2001 - 1000) / 1000.0) + 128]++;
        }
    return tl_clear(h, (int)lrint(off));
}

static void clear_test(void)
{
    for (int r = 0; r < 2000; r++) {
        double amp = 12 + rand() % 60, off = rand() % 100 - 50, ph = rand() / (double)RAND_MAX;
        for (int k = 0; k < 4; k++) {
            int l = cleared(k, amp, ph, off);
            CHECK(l == NO_LEVEL, "kind %d of %g: %d", k, amp, l);
        }
        int l = cleared(4, amp, ph, off), d = abs(l - (int)lrint(off));
        CHECK(l != NO_LEVEL && d >= amp / 8 && d <= 0.7 * amp, "step: %d, amp %g", l - (int)off, amp);
        l = cleared(5, amp, ph, off);
        d = abs(l - (int)lrint(off));
        CHECK(l == NO_LEVEL || d <= 0.7 * amp, "hump: %d, amp %g", l - (int)off, amp);
    }
}

/* Auto's source of two signals */
static void source_test(void)
{
    static const struct { double f[2], size[2]; int s; } T[] = {
        { { 180e6, 50e6 }, { 1, 2 }, 1 }, { { 50e6, 180e6 }, { 2, 1 }, 0 },     /* the slow one */
        { { 50e6, 50.008e6 }, { 2, 2 }, 0 }, { { 50.008e6, 50e6 }, { 2, 2 }, 0 }, /* the same: the first */
        { { 1100, 900 }, { 2, 2 }, 0 }, { { 1000, 500 }, { 2, 2 }, 1 },     /* a count of 10 ms; a divider by two */
        { { 1e6, 50 }, { 3.3, 0.2 }, 0 }, { { 50, 1e6 }, { 0.2, 3.3 }, 1 },     /* hum on the other probe */
        { { 1e6, 1e3 }, { 3.3, 0.8 }, 1 },
        { { 1e6, 0 }, { 1, 1 }, 0 }, { { 0, 1e6 }, { 1, 1 }, 1 },               /* one of them is not known */
        { { 1e6, 1e3 }, { 1, 0 }, 0 }, { { 1e6, 1e3 }, { 0, 1 }, 1 }, { { 0, 0 }, { 0, 0 }, -1 },
    };
    for (unsigned i = 0; i < sizeof T / sizeof T[0]; i++) {
        int s = tl_source(T[i].f, T[i].size);
        CHECK(s == T[i].s, "source %u: %d, not %d", i, s, T[i].s);
    }
    /* a wave counted twice a period; 10 ms */
    static const double H[][3] = {
        { 100.0002e6, 50.0001e6, 50.0001e6 }, { 50e6, 50e6, 50e6 }, { 30e6, 10.0001e6, 10.0001e6 },
        { 180e6, 74e6, 180e6 }, { 180e6, 0, 180e6 }, { 180e6, 1000, 180e6 },     /* a mixture; nothing counted */
        { 8100, 4000, 4000 }, { 50, 50, 50 }, { 1e6, 0.67e6, 1e6 },
    };
    for (unsigned i = 0; i < sizeof H / sizeof H[0]; i++) {
        double f = tl_humps(H[i][0], H[i][1], 100);
        CHECK(f == H[i][2], "humps %u: %g, not %g", i, f, H[i][2]);
    }
}

/* Auto sensitivity against a model of the FPGA's edge, which compares every sample: a slow wave (P samples
 * a period; a sine, or a square with edges of 1/80 of the period) with another signal's steps on it (`inter`
 * codes, not in step) and noise (sigma). The frames hold every D-th sample, or the lowest and the highest
 * of each D (Peak Detect, and the min/max summary at slow time bases) */
typedef struct { double amp, inter, fi, sigma; int square; } sig_t;
#define P 20000
#define D 10

static double gauss(void)
{
    double u = (rand() + 1.0) / (RAND_MAX + 2.0), v = (rand() + 1.0) / (RAND_MAX + 2.0);
    return sqrt(-2 * log(u)) * cos(2 * M_PI * v);
}

static double slow(const sig_t *g, long i)
{
    double x = sin(2 * M_PI * (double)i / P);
    if (g->square) x = x * 40 > 1 ? 1 : x * 40 < -1 ? -1 : x * 40;
    return g->amp * x;
}

static int code(const sig_t *g, long i)
{
    double v = slow(g, i) + g->inter * sin(2 * M_PI * g->fi * (double)i + 1) + g->sigma * gauss();
    long c = lround(v);
    return c < -128 ? -128 : c > 127 ? 127 : (int)c;
}

/* fires of the edge with band h at level 0 in `periods` periods, and how many were on the other slope */
static int fpga(const sig_t *g, int h, int falling, int periods, int *wrong)
{
    int armed = 0, fired = 0;
    *wrong = 0;
    for (long i = 0; i < (long)periods * P; i++) {
        int v = falling ? -code(g, i) : code(g, i);
        if (v < -h) armed = 1;
        else if (armed && v >= 0) {
            armed = 0;
            fired++;
            double up = cos(2 * M_PI * (double)i / P);
            if (falling ? up > 0 : up < 0) ++*wrong;
        }
    }
    return fired;
}

/* the most tl_back of `frames` frames of n points asks for */
static int need_of(const sig_t *g, int falling, int frames, int n, int minmax)
{
    static int16_t f[8192];
    int most = -1;
    for (int k = 0; k < frames; k++) {
        long at = (long)(rand() % 50) * P / 7;
        for (int j = 0; j < n; j += 1 + minmax) {
            if (!minmax) { f[j] = (int16_t)code(g, at + (long)j * D); continue; }
            int lo = 127, hi = -128;
            for (int q = 0; q < D; q++) {
                int c = code(g, at + (long)j / 2 * D + q);
                lo = c < lo ? c : lo;
                hi = c > hi ? c : hi;
            }
            f[j] = (int16_t)lo;
            f[j + 1] = (int16_t)hi;
        }
        int b = tl_back(f, n, 0, falling, minmax, NULL);
        if (b > most) most = b;
    }
    return most;
}

/* one capture: the first fire after `at`, 1 on the asked (rising) slope, -1 on the other, 0 none in 2 periods */
static int capture(const sig_t *g, int h, long at)
{
    int armed = 0;
    for (long i = at; i < at + 2L * P; i++) {
        int v = code(g, i);
        if (v < -h) armed = 1;
        else if (armed && v >= 0) return cos(2 * M_PI * (double)i / P) < 0 ? -1 : 1;
    }
    return 0;
}

/* the band tl_noisy writes after 3 s of that need; table: phoenix's */
static int band_for(int table, int need, double amp)
{
    tl_noise_t w = { 0 };
    int h = table, lo = 128 - (int)amp, hi = 128 + (int)amp;
    for (int i = 0; i < 15; i++) {
        int b = tl_noisy(&w, table, h, 5, 128, lo, hi, need, 0, 0, 0, 1);       /* (no capture on the other slope: the frames alone) */
        if (b) h = b;
    }
    return h;
}

static void noise_test(void)
{
    /* tl_back by hand */
    static const int16_t A[] = { 50, 50, 10, -5, 3, -50, -50, 20, 50 }, B[] = { -50, -50, -10, 5, -3, 50, 50, -20, -50 };
    CHECK(tl_back(A, 9, 0, 0, 0, NULL) == 5, "came back from -5: %d", tl_back(A, 9, 0, 0, 0, NULL));
    CHECK(tl_back(B, 9, 0, 1, 0, NULL) == 5, "falling, upside down: %d", tl_back(B, 9, 0, 1, 0, NULL));
    CHECK(tl_back(A, 9, 0, 1, 0, NULL) == 0, "the way up of a falling edge needs nothing: %d", tl_back(A, 9, 0, 1, 0, NULL));
    static const int16_t C[] = { 50, 49, 48, 47 }, E[] = { 3, -2, 4, -3, 2 };
    CHECK(tl_back(C, 4, 0, 0, 0, NULL) == -1 && tl_back(E, 5, 0, 0, 0, NULL) == -1, "no way through the level: -1");
    CHECK(tl_back(A, 9, 60, 0, 0, NULL) == -1, "the level above the signal: -1");
    /* a square with spikes at its edges (the Si5351's 10 MHz at 1 us/div: plateaus of -20 and 21, spikes to 51
     * and -37): its ways down end on the plateau, the next edge up is not a way back */
    {
        static int16_t q[3850];
        for (int i = 0; i < 3850; i++) {
            int k = i % 25;
            q[i] = (int16_t)(k == 0 ? 51 : k < 12 ? 21 : k == 12 ? -37 : -20);
            if (i % 97 == 5) q[i] = (int16_t)(q[i] > 0 ? 53 : -52);
        }
        int wq = 0, bq = tl_back(q, 3850, 0, 0, 0, &wq);
        CHECK(bq == 0 && wq >= 150, "square with spikes: %d, %d ways", bq, wq);
    }
    /* min/max pairs: a later pair's highest comes back; an edge inside a pair does not */
    static const int16_t F[] = { 60, 60, 30, 40, -5, 20, -10, 5, -60, -60 }, G[] = { 60, 60, -60, 60, -60, -60, 60, 60, 61, -60, -60, -60 };
    int ways = -1;
    CHECK(tl_back(F, 10, 0, 0, 1, &ways) == 5 && ways == 1, "pairs: back from -5, %d, %d ways", tl_back(F, 10, 0, 0, 1, NULL), ways);
    CHECK(tl_back(G, 12, 0, 0, 1, &ways) == 0 && ways == 2, "pairs: edges inside pairs, %d, %d ways", tl_back(G, 12, 0, 0, 1, NULL), ways);
    static const int16_t H[] = { 60, 60, 30, 30, -20, 10, -60, -60 };
    CHECK(tl_back(H, 8, 0, 0, 1, &ways) == 0 && ways == 1, "pairs: -20 and 10 in one pair, %d", tl_back(H, 8, 0, 0, 1, NULL));
    CHECK(tl_back(H, 8, 0, 0, 0, &ways) == 20 && ways == 1, "the same as single points: back from -20, %d", tl_back(H, 8, 0, 0, 0, NULL));

    /* tl_noisy's steps (the extremes 75 codes from the level: at most 60) */
    tl_noise_t w = { 0 };
    int n = 0, b = 0;
    for (; n < 20 && !b; n++) b = tl_noisy(&w, 7, 7, 5, 128, 53, 203, 20, 0, 0, 0, 1);
    CHECK(n == 5 && b == 32 && w.h == 32, "a second of need 20: 32 after %d calls, %d", n, b);
    for (n = 0; n < 50; n++) CHECK(!tl_noisy(&w, 7, 32, 5, 128, 53, 203, 19 + n % 3, 0, 0, 0, 1), "steady: no writes");
    for (n = 0, b = 0; n < 40 && !b; n++) b = tl_noisy(&w, 7, 32, 5, 128, 53, 203, 12, 0, 0, 0, 1);
    CHECK(n == 25 && b == 20, "less need: 20 after 5 s (%d calls), %d", n, b);
    CHECK(tl_noisy(&w, 7, 20, 5, 128, 108, 148, 12, 0, 0, 0, 1) == 16, "the signal got small: at once 0.8 of 20");
    CHECK(!tl_noisy(&w, 7, 7, 5, 128, 108, 148, 12, 0, 0, 0, 1) && !w.h, "phoenix wrote its own: noticed");
    for (n = 0, b = 0; n < 20 && !b; n++) b = tl_noisy(&w, 7, 7, 5, 128, 108, 148, 12, 0, 0, 0, 1);
    CHECK(n == 4 && b == 16, "and again a second after that: %d after %d", b, n);
    for (n = 0, b = 0; n < 20 && !b; n++) b = tl_noisy(&w, 7, 16, 5, 128, 108, 148, 12, 0, 0, 0, 0);
    CHECK(n == 5 && b == 7 && !w.h, "no trigger for a second: phoenix's, %d after %d", b, n);
    for (n = 0; n < 25; n++) CHECK(!tl_noisy(&w, 7, 7, 5, 128, 108, 148, 12, 0, 0, 0, 1), "not again for 5 s");
    for (n = 0, b = 0; n < 20 && !b; n++) b = tl_noisy(&w, 7, 7, 5, 128, 108, 148, 12, 0, 0, 0, 1);
    CHECK(b == 16, "then again: %d", b);
    for (n = 0, b = 0; n < 40 && !b; n++) b = tl_noisy(&w, 7, 16, 5, 128, 108, 148, -1, 0, 0, 0, 1);
    CHECK(n == 25 && b == 7 && !w.h, "5 s without a need: phoenix's (%d calls)", n);
    w = (tl_noise_t){ 0 };
    for (n = 0; n < 50; n++) CHECK(!tl_noisy(&w, 7, 7, 5, 128, 53, 203, 3, 0, 0, 0, 1), "a little noise: phoenix's band stays");
    for (n = 0; n < 50; n++) CHECK(!tl_noisy(&w, 15, 15, 5, 128, 53, 203, 8, 0, 0, 0, 1), "need 8: phoenix's 15 is enough");
    w = (tl_noise_t){ 0 };
    for (n = 0, b = 0; n < 20 && !b; n++) b = tl_noisy(&w, 7, 7, 5, 128, 53, 203, 20, 0, 0, 0, 0);
    CHECK(n == 5 && b == 32, "Normal before its first trigger: written all the same, %d", b);
    for (n = 0, b = 0; n < 20 && !b; n++) b = tl_noisy(&w, 7, 32, 5, 128, 53, 203, 20, 0, 0, 0, 0);
    CHECK(n == 5 && b == 7, "and back when that did not help: %d after %d", b, n);
    w = (tl_noise_t){ 0 };
    for (n = 0, b = 0; n < 20 && !b; n++) b = tl_noisy(&w, 7, 7, 5, 128, 78, 178, 80, 0, 0, 0, 1);
    CHECK(b == 40, "the most is 0.8 of the way to the nearer extreme: %d", b);

    /* captures on the other slope, the frames say nothing: half as wide again each second, at once */
    w = (tl_noise_t){ 0 };
    int h = 15, seq[8] = { 0 }, k = 0;
    for (n = 0; n < 40; n++) {
        b = tl_noisy(&w, 7, h, 5, 128, 53, 203, 2, 2, 2, 0, 1);
        if (b) { h = b; if (k < 8) seq[k++] = b; CHECK(n % 5 == 4, "written at the end of a second: call %d", n); }
    }
    CHECK(k == 4 && seq[0] == 22 && seq[1] == 33 && seq[2] == 49 && seq[3] == 60, "15 -> %d -> %d -> %d -> %d (%d steps)",
          seq[0], seq[1], seq[2], seq[3], k);
    for (n = 0; n < 50; n++) CHECK(!tl_noisy(&w, 7, 60, 5, 128, 53, 203, 2, 3, 0, 0, 1), "learned: stays");
    CHECK(tl_noisy(&w, 7, 7, 5, 140, 53, 203, 2, 3, 0, 0, 1) == 50, "the level moved, phoenix wrote its own: the learned one at once, 0.8 of the new way");
    for (n = 0, b = 0; n < 40 && !b; n++) b = tl_noisy(&w, 7, 50, 6, 140, 53, 203, 2, 3, 0, 0, 1);
    CHECK(n == 25 && b == 7 && !w.h && !w.learn, "another V/div: forgotten, phoenix's after 5 s, %d after %d", b, n);
    w = (tl_noise_t){ 0 };
    for (n = 0; n < 100; n++) CHECK(!tl_noisy(&w, 7, 7, 5, 128, 53, 203, 2, 4, n % 15 == 0, 0, 1), "one wrong in 15 captures (3 s): nothing");
    w = (tl_noise_t){ 0 };
    for (n = 0, b = 0; n < 100 && !b; n++) b = tl_noisy(&w, 7, 7, 5, 128, 53, 203, 2, 3, n % 5 == 0, 0, 1);
    CHECK(b == 11 && n == 25, "one wrong in 16 captures, three times (after 2 s to settle): %d after %d calls", b, n);
    w = (tl_noise_t){ 0 };
    for (n = 0, b = 0; n < 20 && !b; n++) b = tl_noisy(&w, 7, 7, 5, 128, 53, 203, 2, 0, 0, n % 5 < 3, 1);
    CHECK(b == 11 && n == 15, "the counter far above the frames' ways, 3 calls of a second (after 2 s to settle): %d after %d", b, n);
    for (n = 0, b = 0; n < 20 && !b; n++) b = tl_noisy(&w, 7, 11, 5, 128, 53, 203, 2, 0, 0, 1, 1);
    CHECK(b == 16 && n == 5, "and on: %d after %d", b, n);
    for (n = 0, b = 0; n < 30 && !b; n++) b = tl_noisy(&w, 7, 16, 5, 129, 53, 203, 2, 0, 0, 1, 1);
    CHECK(b == 24 && n == 15, "the level moved: 2 s to settle first, %d after %d", b, n);
    w = (tl_noise_t){ 0 };
    for (n = 0; n < 50; n++) CHECK(!tl_noisy(&w, 7, 7, 5, 128, 53, 203, 2, 0, 0, n % 5 < 2, 1), "2 calls of a second: nothing");
    w = (tl_noise_t){ 0 };
    for (n = 0, b = 0; n < 20 && !b; n++) b = tl_noisy(&w, 7, 7, 5, 128, 0, 255, 80, 0, 0, 0, 1);
    CHECK(b == 60, "and never more than 60: %d", b);

    /* the slow sine of the real scope (1 kHz, 6 divisions) with another signal's 10 MHz steps of +-15 codes on it:
     * phoenix's 15 fires on the way down again and again, the Auto band never */
    srand(7);
    for (int falling = 0; falling < 2; falling++)
        for (int minmax = 0; minmax < 2; minmax++) {
            sig_t g = { 75, 15, 0.2063, 1, 0 };
            int need = need_of(&g, falling, 12, 4000, minmax), band = band_for(7, need, g.amp), wrong, all;
            CHECK(need >= 28 && need <= 34 && band >= 37 && band <= 60, "steps: need %d, band %d", need, band);
            all = fpga(&g, band, falling, 40, &wrong);
            CHECK(all >= 38 && wrong == 0, "steps, band %d: %d fires, %d on the other slope", band, all, wrong);
            int w15, all15 = fpga(&g, 15, falling, 40, &w15);
            CHECK(w15 >= 8, "steps, 15 codes: %d fires, only %d on the other slope", all15, w15);
            printf("Auto band, 40 periods of a sine of 75 codes with steps of 15, %s, %s frames: need %d, band %d: "
                   "%d fires, %d on the other slope; with 15: %d, %d\n", falling ? "falling" : "rising",
                   minmax ? "min/max" : "sampled", need, band, all, wrong, all15, w15);
        }

    /* the real scope's case: the steps in step with the frames (one sample of 10, a fifth of a step's period
     * each), a slow wobble that the frames do not show. 15 captures a second; what went the other way teaches */
    {
        sig_t g = { 75, 15, 0.2, 1, 0 };
        int need = need_of(&g, 0, 12, 4000, 0), h = 15, late = 0, first = 0;
        tl_noise_t w = { 0 };
        char seq[160];
        int at = snprintf(seq, sizeof seq, "15");
        for (int sec = 0; sec < 12; sec++) {
            int right = 0, wrong = 0;
            for (int c = 0; c < 15; c++) {
                int r = capture(&g, h, (long)(rand() % 1000) * P / 37);
                right += r > 0;
                wrong += r < 0;
            }
            if (sec == 0) first = wrong;
            if (sec >= 9) late += wrong;
            for (int call = 0; call < 5; call++) {
                int b = tl_noisy(&w, 7, h, 5, 128, 53, 203, need, call ? 0 : right, call ? 0 : wrong, 0, 1);
                if (b) { h = b; at += snprintf(seq + at, sizeof seq - (size_t)at, " -> %d", b); }
            }
        }
        CHECK(need <= 8 && first >= 3 && h >= 33 && late == 0, "in step: need %d, first second %d wrong, band %d, %d wrong at the end",
              need, first, h, late);
        printf("Auto band, steps in step with the frames: need %d; %d of 15 captures on the other slope in the first second; "
               "band %s; %d on the other slope in the last 3 s\n", need, first, seq, late);
    }

    /* small and large sines under the same steps in step with the frames: the captures tell little, the
     * counter (the same band, every edge; 10 periods a second here) says more than the frames' frequency.
     * The extremes are the steps' too, 15 codes further from the level */
    for (int amp = 22; amp <= 75; amp += 53) {
        sig_t g = { amp, 15, 0.2, 1, 0 };
        int h = 15, first = 0, last = 0, wrong;
        tl_noise_t w = { 0 };
        char seq[160];
        int at = snprintf(seq, sizeof seq, "15");
        for (int sec = 0; sec < 14; sec++) {
            int count = fpga(&g, h, 0, 10, &wrong);               /* the counter of a second */
            if (sec == 0) first = count;
            last = count;
            for (int call = 0; call < 5; call++) {
                int b = tl_noisy(&w, 7, h, 5, 128, 128 - amp - 15, 128 + amp + 15, 2, 0, 0, count > 10.2 + 2, 1);
                if (b) { h = b; at += snprintf(seq + at, sizeof seq - (size_t)at, " -> %d", b); }
            }
        }
        if (amp == 22) CHECK(first > 1000 && h == 29 && last * 20 <= first, "small sine: %d fires first, %d with band %d", first, last, h);
        else CHECK(first > 1000 && h <= 60 && last == 10, "large sine: %d fires first, %d with band %d", first, last, h);
        printf("Auto band, a sine of %d codes with steps of 15 in step with the frames: the counter %d for 10 periods with 15; "
               "band %s; then %d\n", amp, first, seq, last);
    }

    /* slower steps (10 points of a frame a period), and noise alone */
    {
        sig_t g = { 75, 12, 0.0103, 0.7, 0 };
        int need = need_of(&g, 0, 12, 4000, 0), band = band_for(7, need, g.amp), wrong, all = fpga(&g, band, 0, 40, &wrong);
        CHECK(wrong == 0 && all >= 38, "slower steps: need %d, band %d, %d fires, %d wrong", need, band, all, wrong);
        printf("Auto band, slower steps of 12: need %d, band %d: %d fires, %d on the other slope\n", need, band, all, wrong);
        sig_t q = { 75, 0, 0, 4, 0 };
        need = need_of(&q, 0, 12, 4000, 0), band = band_for(7, need, q.amp), all = fpga(&q, band, 0, 40, &wrong);
        CHECK(wrong <= 1 && all >= 38, "noise of 4 codes rms: need %d, band %d, %d fires, %d wrong", need, band, all, wrong);
        int w7, all7 = fpga(&q, 7, 0, 40, &w7);
        CHECK(w7 >= 5, "the same with phoenix's 7: only %d wrong", w7);
        printf("Auto band, noise of 4 codes rms: need %d, band %d: %d fires, %d on the other slope; with 7: %d, %d\n",
               need, band, all, wrong, all7, w7);
    }

    /* no more than phoenix's where nothing asks for it: a clean sine, a square wave with noise */
    {
        sig_t g = { 75, 0, 0, 0.6, 0 }, sq = { 75, 0, 0, 1, 1 };
        int need = need_of(&g, 0, 12, 4000, 0);
        CHECK(band_for(7, need, g.amp) == 7, "clean sine: need %d, band %d", need, band_for(7, need, g.amp));
        need = need_of(&sq, 0, 12, 4000, 0);
        CHECK(band_for(7, need, sq.amp) == 7, "square: need %d, band %d", need, band_for(7, need, sq.amp));
        sig_t fast = { 75, 0, 0, 1, 1 };
        fast.amp = 75;
        need = need_of(&fast, 0, 12, 4000, 1);
        CHECK(band_for(7, need, fast.amp) == 7, "square in min/max pairs: need %d, band %d", need, band_for(7, need, fast.amp));
    }

    /* a small signal under the same steps: the band is kept short of it, and the edge still fires */
    {
        sig_t g = { 22, 15, 0.2063, 1, 0 };
        int need = need_of(&g, 0, 12, 4000, 0), band = band_for(7, need, g.amp), wrong, all = fpga(&g, band, 0, 20, &wrong);
        CHECK(band <= 17 && all >= 19, "small signal: need %d, band %d, %d fires", need, band, all);
        printf("Auto band, a sine of 22 codes with steps of 15: need %d, band %d: %d fires in 20 periods, %d on the other slope\n",
               need, band, all, wrong);
    }
}

/* the counter of the channel that is not the source (tl_count, once a second): no captures to tell by,
 * only the frames and the counter itself */
static void count_test(void)
{
    tl_count_t w = { 0 };
    int b = tl_count(&w, 6, 15, 60, -1, 0);
    CHECK(b == 15, "nothing known: the base, %d", b);
    b = tl_count(&w, 6, 15, 60, 20, 0);
    CHECK(b == 32, "need 20: 32 at once, %d", b);
    b = tl_count(&w, 6, 15, 60, 50, 0);
    CHECK(b == 60, "need 50: the most, %d", b);
    int n;
    for (n = 1; n < 20 && (b = tl_count(&w, 6, 15, 60, 20, 0)) == 60; n++) ;
    CHECK(b == 32 && n == 10, "narrower after 10 s: %d after %d", b, n);
    b = tl_count(&w, 6, 15, 60, 30, 0);
    CHECK(b == 47, "wider at once again: %d", b);
    b = tl_count(&w, 6, 15, 60, 28, 0);
    CHECK(b == 47, "asked for 44, 3 codes less: kept, %d", b);
    w = (tl_count_t){ 0 };
    b = tl_count(&w, 3, 15, 60, -1, 1);
    int c = tl_count(&w, 3, 15, 60, -1, 1), d = tl_count(&w, 3, 15, 60, -1, 1);
    CHECK(b == 15 && c == 15 && d == 22, "counting: not in the first 2 s, then half as wide again: %d %d %d", b, c, d);
    b = tl_count(&w, 3, 15, 60, -1, 1);
    c = tl_count(&w, 3, 15, 60, -1, 1);
    d = tl_count(&w, 3, 15, 60, -1, 1);
    CHECK(b == 22 && c == 22 && d == 33, "and not for 2 s after the band changed: %d %d %d", b, c, d);
    for (n = 0; n < 30; n++) b = tl_count(&w, 3, 15, 60, 2, 0);
    CHECK(b == 33, "what was learned stays for the V/div: %d", b);
    b = tl_count(&w, 4, 15, 60, 2, 0);
    CHECK(b == 15, "another V/div: the base, %d", b);
    w = (tl_count_t){ 0 };
    b = tl_count(&w, 4, 15, 9, 20, 0);
    CHECK(b == 15, "a most under the base: the base, %d", b);
    w = (tl_count_t){ .key = 4, .h = 40 };
    b = tl_count(&w, 4, 15, 30, -1, 0);
    CHECK(b == 15, "the signal got smaller than the band: at once to what it asks for, %d", b);

    /* the model: 10 periods a second, the band at the middle; its height counts the steps (counters() takes
     * the extremes of the frames); need from the frames, as pmeas.c (both slopes) */
    struct { double amp, fi; int frames_need; } cases[] = { { 75, 0.2, 1 }, { 75, 0.0103, 1 }, { 22, 0.2, 1 }, { 75, 0, 1 } };
    for (unsigned k = 0; k < sizeof cases / sizeof cases[0]; k++) {
        sig_t g = { cases[k].amp, cases[k].fi ? 15 : 0, cases[k].fi, cases[k].fi ? 1 : 0.6, 0 };
        int pp = 2 * (int)(g.amp + g.inter), base = pp / 5 < 4 ? 4 : pp / 5 > 15 ? 15 : pp / 5, most = pp / 2 * TL_PART / 10;
        if (most > 60) most = 60;
        int up = need_of(&g, 0, 12, 4000, 0), dn = need_of(&g, 1, 12, 4000, 0), need = up > dn ? up : dn, wrong;
        tl_count_t q = { 0 };
        int h = base, first = 0, last = 0;
        char seq[160];
        int at = snprintf(seq, sizeof seq, "%d", base);
        for (int sec = 0; sec < 12; sec++) {
            int count = fpga(&g, h, 0, 10, &wrong);
            if (sec == 0) first = count;
            last = count;
            int nb = tl_count(&q, 5, base, most, need, count > 10.2 + 2);
            if (nb != h) { h = nb; at += snprintf(seq + at, sizeof seq - (size_t)at, " -> %d", nb); }
        }
        if (k == 0) CHECK(first > 1000 && last == 10, "the counter, steps in step: %d, then %d with %d", first, last, h);
        if (k == 1) CHECK(last == 10, "the counter, slower steps: %d, then %d with %d", first, last, h);
        if (k == 2) CHECK(h == most, "the counter, a small sine: %d, then %d with %d", first, last, h);
        if (k == 3) CHECK(h == base && first == 10 && last == 10, "the counter, a clean sine: %d with %d", last, h);
        printf("Auto band for the other channel's counter, a sine of %.0f codes%s: need %d from the frames; the counter %d for 10 "
               "periods with %d; band %s; then %d\n", g.amp, g.fi == 0.2 ? " with steps of 15 in step with the frames" :
               g.fi ? " with slower steps of 15" : ", clean", need, first, base, seq, last);
    }
}

int main(void)
{
    count_test();
    source_test();
    clear_test();
    noise_test();
    static const int T[] = { 25, 23, 25, 15, 15, 15, 15, 7, 15, 7 };     /* phoenix's table */
    for (int i = 0; i < 10; i++) {
        CHECK(tl_band(T[i], SENS_NORMAL) == T[i], "normal changes %d", T[i]);
        CHECK(tl_band(T[i], SENS_HIGH) == (T[i] + 1) / 2, "high of %d", T[i]);
        CHECK(tl_band(T[i], SENS_LOW) == 2 * T[i], "low of %d", T[i]);
        CHECK(tl_band(T[i], SENS_AUTO) == T[i], "auto starts from phoenix's %d", T[i]);
    }
    CHECK(tl_band(1, SENS_HIGH) == 2 && tl_band(50, SENS_LOW) == 60, "limits");

    /* every place of the signal and of the level: after 4 s the scope
     * triggers whenever a level could make it, the level moved at most once,
     * and a level that triggered was never touched */
    for (int h = 2; h <= 30; h += 4)
        for (int lo = -128; lo < 120; lo += 7)
            for (int hi = lo; hi <= 127; hi += 11)
                for (int l0 = -100; l0 <= 100; l0 += 25)
                    for (int fall = 0; fall < 2; fall++) {
                        tl_auto_t a = { 0 };
                        int level = l0, ok0 = fires(l0, h, lo, hi, fall);
                        int sets = run(&a, &level, h, lo, hi, fall, 20);
                        CHECK(sets <= 1, "h %d %d..%d from %d: %d moves", h, lo, hi, l0, sets);
                        if (ok0) CHECK(level == l0, "a working level %d moved to %d", l0, level);
                        int can = tl_middle(h, lo, hi) != NO_LEVEL;
                        if (can) CHECK(fires(level, h, lo, hi, fall), "h %d %d..%d from %d: at %d nothing", h, lo, hi, l0, level);
                        else CHECK(level == l0, "no usable signal %d..%d, level moved %d -> %d", lo, hi, l0, level);
                    }

    /* no signal: noise of a few codes never moves the level */
    tl_auto_t a = { 0 };
    int level = 60;
    srand(1);
    for (int i = 0; i < 20000; i++) {
        int n = tl_step(&a, 0, level, 7, -2 - rand() % 3, 2 + rand() % 3);
        CHECK(n == NO_LEVEL, "noise moved the level to %d", n);
    }

    /* a level someone turns stays alone for 2 s after the last step */
    a = (tl_auto_t){ 0 };
    level = 0;
    run(&a, &level, 7, -40, 40, 0, 10);
    for (int i = 0; i < 10; i++) {                  /* a step per call, out of the signal */
        level = 50 + i;
        CHECK(tl_step(&a, 0, level, 7, -40, 40) == NO_LEVEL, "moved while turned");
    }
    int t = 0;
    while (t < 100 && tl_step(&a, 0, level, 7, -40, 40) == NO_LEVEL) t++;
    CHECK(t >= 8 && t <= 11, "after the knob: %d calls", t);

    /* extremes that do not hold still (a slow signal) are not used */
    a = (tl_auto_t){ 0 };
    for (int i = 0; i < 200; i++) {
        int c = i % 2 * 20;
        CHECK(tl_step(&a, 0, 90, 7, -40 + c, 20 + c) == NO_LEVEL, "moving extremes used");
    }

    /* a state not known at the moment (waiting for a trigger) neither counts nor resets */
    a = (tl_auto_t){ 0 };
    int got = NO_LEVEL, calls = 0;
    while (got == NO_LEVEL && calls < 100) got = tl_step(&a, calls++ % 2 ? 2 : 0, 90, 7, -40, 20);
    CHECK(got == -10, "middle %d", got);
    CHECK(calls >= 2 * TL_WAIT - 1 && calls < 30, "%d calls", calls);

    /* the same signal that still does not trigger: tried once only */
    a = (tl_auto_t){ 0 };
    level = 90;
    int sets = 0;
    for (int i = 0; i < 500; i++) {
        int n = tl_step(&a, 0, level, 7, -40, 20);
        if (n != NO_LEVEL) { sets++; level = i % 2 ? 90 : 95; }      /* phoenix puts it elsewhere */
    }
    CHECK(sets < 60, "%d tries in 100 s", sets);

    /* 15 codes in place of 7 for a large signal: after a second, and back */
    tl_wide_t w = { 0 };
    int h = 7, n = 0;
    for (; n < 50 && h == 7; n++) { int b = tl_wide(&w, 7, h, 128, 103, 153, 1); if (b) h = b; }
    CHECK(h == TL_WIDE && n == 5, "wide after %d calls, %d", n, h);
    for (int i = 0; i < 100; i++) CHECK(!tl_wide(&w, 7, h, 128, 103, 153, i % 4 == 0), "stays with a trigger now and then");
    CHECK(tl_wide(&w, 7, h, 128, 112, 144, 1) == 7, "a smaller signal: phoenix's at once");
    for (n = 0; n < 24; n++) CHECK(!tl_wide(&w, 7, 7, 128, 103, 153, 1), "not again for 5 s");
    w = (tl_wide_t){ 0 };
    for (n = 0; n < 5; n++) h = tl_wide(&w, 7, 7, 128, 103, 153, 1);
    CHECK(h == TL_WIDE, "wide");
    for (n = 1; n < 20 && !tl_wide(&w, 7, TL_WIDE, 128, 103, 153, 0); n++) ;
    CHECK(n == 5, "no trigger: phoenix's after %d calls", n);
    w = (tl_wide_t){ 0 };
    for (n = 0; n < 5; n++) tl_wide(&w, 7, 7, 128, 103, 153, 1);
    CHECK(!tl_wide(&w, 7, 7, 140, 103, 153, 1) && !w.on, "phoenix wrote its band: noticed");
    for (int lev = 60; lev < 200; lev++)                /* only where both slopes can fire with 15 codes */
        for (int hi = 130; hi < 220; hi += 5) {
            w = (tl_wide_t){ 0 };
            int b = 0;
            for (n = 0; n < 6; n++) b |= tl_wide(&w, 7, 7, lev, 100, hi, 1);
            CHECK(!b || tl_inside(lev, TL_WIDE, 100, hi), "level %d, 100..%d", lev, hi);
            w = (tl_wide_t){ 0 };
            b = 0;
            for (n = 0; n < 9; n++) b |= tl_wide(&w, 15, 15, lev, 100, hi, 1) | tl_wide(&w, 7, 7, lev, 1, 0, 1);
            CHECK(!b, "15 already, or the signal not known");
        }

    /* fast signals: the counter (it compares single samples, one a period at each side of the band)
     * must get all the edges after the band was set by its own count a few times */
    for (int table = 7; table <= 25; table += 9)
        for (double f = 5e6; f < 195e6; f *= 1.13)
            for (int a = 9; a <= 100; a += 1 + a / 9) {
                if (a <= table) continue;                   /* phoenix's band: no trigger either when it is slow */
                int band = table, writes = 0, zero = 0;
                tl_hold_t on = { 0 };
                double seen = 0, want = 0;
                for (int t = 0; t < 60; t++) {              /* 12 s; the counter has a new number every second */
                    if (t % 5 == 4) {
                        int st = 0, cnt = 0;
                        double x = f / 500e6, ph = rand() / (double)RAND_MAX;
                        const int N = 20000;
                        for (int i = 0; i < N; i++) {
                            double s = a * sin(2 * M_PI * (x * i + ph)) + (rand() / (double)RAND_MAX - 0.5) * 2;
                            if (s < -band) st = 1;
                            else if (st && s >= 0) { st = 0; cnt++; }
                        }
                        seen = zero ? 0 : cnt * (500e6 / N);        /* (a write: the next second is lost) */
                        want = (int)(x * N) * (500e6 / N);
                        zero = 0;
                    }
                    int b = tl_hold(&on, table, band, 128, 128 - a, 128 + a, seen);
                    if (b) { band = b; writes++; zero = 1; }
                    CHECK(band >= 2 && band <= table, "band %d of %d", band, table);
                }
                CHECK(fabs(seen - want) < 0.001 * want + 4 * 500e6 / 20000, "%.1f MHz, %d codes, phoenix's band %d: counts %.1f with %d", f / 1e6, a, table, seen / 1e6, band);
                CHECK(writes < 5, "%.1f MHz, %d codes: %d writes", f / 1e6, a, writes);
            }
    {
        tl_hold_t on = { 0 };
        int n = 0, b = 0;
        CHECK(!tl_hold(&on, 15, 15, 128, 110, 146, 1e6) && !on.on, "a slow signal keeps phoenix's band");
        CHECK(tl_hold(&on, 15, 15, 128, 110, 146, 180e6) == 5 && on.on, "180 MHz, 18 codes: 5");
        for (int i = 0; i < 200; i++) CHECK(!tl_hold(&on, 15, 5, 128, 110 + i % 3, 146 + i % 2, i % 20 < 8 ? 0 : 180e6) && on.on, "held");
        CHECK(tl_hold(&on, 15, 15, 128, 110, 146, 180e6) == 5 && on.on, "phoenix wrote its own: again");
        CHECK(tl_hold(&on, 15, 15, 128, 110, 146, 350) == 5 && on.on, "phoenix wrote its own and the count says 350 Hz: again");
        CHECK(!tl_hold(&on, 15, 5, 128, 110, 146, 180e6) && on.on, "and it counts again");
        for (; n < 99 && !b; n++) b = tl_hold(&on, 15, 5, 128, 110, 146, 0);
        CHECK(n == 25 && b == 15 && !on.on, "no signal: phoenix's after %d calls, %d", n, b);
        CHECK(!tl_hold(&on, 15, 15, 128, 1, 0, 180e6) && !on.on, "extremes not known");
    }

    printf("%ld checks, %ld failed\n", checks, failed);
    return failed != 0;
}
