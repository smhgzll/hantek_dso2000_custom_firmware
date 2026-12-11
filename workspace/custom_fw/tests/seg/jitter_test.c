/* jitter_test.c - host test: the crossing finder behind
 * `dsomod segments jitter` (src/dsomod/jitter.c), on made-up records.
 *
 * Each record is a sine of 8-bit codes whose rising edge crosses 0 at a
 * place known to a fraction of a sample. The test checks that the place is
 * found back, that the nearest edge of the right direction is taken, that
 * the window is kept, and the statistics.
 *
 *   make test-jitter
 *   (cc -O2 -Wall -Wextra -I../../src/dsomod -o jitter_test jitter_test.c -lm) */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "jitter.c"

#define N 4000
#define P 40.0                  /* samples per period */
#define A 100.0                 /* amplitude, codes */
#define C 2000.0                /* a rising crossing of 0 here, plus the shift */

static int fails, checks;

static void check(int ok, const char *what, double got, double want)
{
    checks++;
    if (!ok) { fails++; printf("FAIL %s: got %.4f, want %.4f\n", what, got, want); }
}

/* a sine of amplitude a around mid, rising through mid at C + shift */
static void sine(int8_t *x, double shift, double a, double mid)
{
    for (int i = 0; i < N; i++) {
        double v = mid + a * sin(2 * M_PI * (i - C - shift) / P);
        x[i] = (int8_t)lrint(v < -128 ? -128 : v > 127 ? 127 : v);
    }
}

int main(void)
{
    static int8_t x[N];
    double t = 0, level;
    int span;

    /* 1. the place, for 101 shifts from -0.5 to +0.5 sample */
    double got[101];
    double worst = 0;
    for (int k = 0; k <= 100; k++) {
        double s = -0.5 + k / 100.0;
        sine(x, s, A, 0);
        jit_level(x, N, &level, &span);
        int r = jit_cross(x, N, level, C, 0, N / 2.0, &t);
        check(r == 0, "a crossing is found", r, 0);
        double e = fabs(t - (C + s));
        if (e > worst) worst = e;
        got[k] = t;
    }
    check(worst < 0.05, "the place to 0.05 sample (sine, 8-bit codes)", worst, 0.05);
    check(span == 200, "span of a +-100 sine", span, 200);
    check(fabs(level) < 0.6, "level of a +-100 sine", level, 0);

    /* 2. their spread: evenly over one sample */
    double m, sd, pp;
    jit_stats(got, 101, &m, &sd, &pp);
    check(fabs(pp - 1.0) < 0.1, "peak to peak of shifts over one sample", pp, 1.0);
    check(fabs(sd - 0.293) < 0.02, "rms of shifts over one sample", sd, 0.293);
    check(fabs(m - C) < 0.02, "mean place", m, C);

    /* 3. the falling edge: through 0 half a period later */
    sine(x, 0.25, A, 0);
    int r = jit_cross(x, N, 0.0, C + P / 2 - 3, 1, N / 2.0, &t);
    check(r == 0 && fabs(t - (C + P / 2 + 0.25)) < 0.05, "falling edge", t, C + P / 2 + 0.25);
    r = jit_cross(x, N, 0.0, C + P / 2 - 3, 0, N / 2.0, &t);
    check(r == 0 && fabs(t - (C + 0.25)) < 0.05, "rising edge nearest, not the falling one", t, C + 0.25);

    /* 4. the nearest rising edge: one period later when asked near there */
    r = jit_cross(x, N, 0.0, C + P - 1, 0, N / 2.0, &t);
    check(r == 0 && fabs(t - (C + P + 0.25)) < 0.05, "nearest of several rising edges", t, C + P + 0.25);

    /* 5. the window: no rising edge within 2 samples of C + 10 */
    r = jit_cross(x, N, 0.0, C + 10, 0, 2.0, &t);
    check(r == -1, "nothing inside the window", r, -1);

    /* 6. a flat record: no span, no crossing */
    memset(x, 0, sizeof x);
    jit_level(x, N, &level, &span);
    check(span == 0, "flat: span 0", span, 0);
    r = jit_cross(x, N, level, C, 0, N / 2.0, &t);
    check(r == -1, "flat: no crossing", r, -1);

    /* 7. a sine that sits off the middle: the level is its middle */
    sine(x, -0.1, 50, 30);
    jit_level(x, N, &level, &span);
    check(fabs(level - 30) < 0.6, "level of a sine around 30", level, 30);
    r = jit_cross(x, N, level, C, 0, N / 2.0, &t);
    check(r == 0 && fabs(t - (C - 0.1)) < 0.08, "place of a sine around 30", t, C - 0.1);

    /* 8. the statistics of known values */
    double v[4] = { 1, 2, 3, 4 };
    jit_stats(v, 4, &m, &sd, &pp);
    check(fabs(m - 2.5) < 1e-9, "mean of 1..4", m, 2.5);
    check(fabs(sd - 1.2909944) < 1e-6, "sd of 1..4", sd, 1.2909944);
    check(fabs(pp - 3) < 1e-9, "pp of 1..4", pp, 3);
    jit_stats(v, 1, &m, &sd, &pp);
    check(sd == 0 && pp == 0, "one value: sd and pp 0", sd, 0);

    printf("jitter_test: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
