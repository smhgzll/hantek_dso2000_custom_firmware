/* smooth_test.c - host test of the smoothing arithmetic (src/dsomod/smooth.h,
 * docs/SMOOTHING.md): "make test-smooth".
 *
 * For every method and level: the noise that is left, the frequency where a
 * sine has lost 3 dB (against the tables in smooth.h), no shift in time, a
 * constant stays a constant, the rise of a step, spikes taken out and edges
 * left alone, short runs. With "-v" it prints the table of the document. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "smooth.h"

#define N 4000
static int16_t x[N], t16[N];
static int32_t y[N], t32[N];
static int bad, verbose;
#define OK(c, ...) do { if (!(c)) { printf("FAIL: " __VA_ARGS__); printf("\n"); bad++; } } while (0)

static double gauss(void)
{
    double u = (rand() + 1.0) / (RAND_MAX + 2.0), v = (rand() + 1.0) / (RAND_MAX + 2.0);
    return sqrt(-2 * log(u)) * cos(2 * M_PI * v);
}
static int run(int method, int level, int sp, int sigma) { return sm_run(x, y, t16, t32, N, method, level, sp, sigma); }

static double noise_left(int method, int level)
{
    double in = 0, out = 0;
    for (int r = 0; r < 20; r++) {
        for (int i = 0; i < N; i++) x[i] = (int16_t)lrint(20 + 6 * gauss());
        run(method, level, 0, sm_sigma(x, N, 1, 32));
        for (int i = 100; i < N - 100; i++) { double a = x[i] - 20, b = y[i] / 64.0 - 20; in += a * a; out += b * b; }
    }
    return sqrt(out / in);
}

/* amplitude of a sine after the filter, f in cycles a point */
static double gain(int method, int level, double f)
{
    double re = 0, im = 0;
    for (int i = 0; i < N; i++) x[i] = (int16_t)lrint(100 * sin(2 * M_PI * f * i));
    run(method, level, 0, 32);
    int a = 200, n = (int)(floor((N - 400) * f) / f);
    for (int i = 0; i < n; i++) { re += y[a + i] * sin(2 * M_PI * f * (a + i)); im += y[a + i] * cos(2 * M_PI * f * (a + i)); }
    return hypot(re, im) * 2 / n / 6400;
}

static double band(int method, int level)
{
    double lo = 0.001, hi = 0.45;
    for (int k = 0; k < 24; k++) { double m = (lo + hi) / 2; if (gain(method, level, m) > 0.7079) lo = m; else hi = m; }
    return lo;
}

/* a step of 100 codes at the middle: 10 % to 90 %, points; the overshoot, % */
static double rise(int method, int level, double *over)
{
    for (int i = 0; i < N; i++) x[i] = i < N / 2 ? -50 : 50;
    run(method, level, 0, 64);
    double a = 0, b = 0, top = -1e9;
    for (int i = 1; i < N; i++) {
        double p = y[i - 1] / 64.0, q = y[i] / 64.0;
        if (!a && q >= -40) a = i - 1 + (-40 - p) / (q - p);
        if (!b && q >= 40) b = i - 1 + (40 - p) / (q - p);
        if (q > top) top = q;
    }
    *over = top - 50;
    return b - a;
}

static const char *const NM[SM_N] = { "off", "low-pass", "peaks", "edges" };

int main(int argc, char **argv)
{
    verbose = argc > 1 && !strcmp(argv[1], "-v");
    if (verbose) printf("method    level  noise left  -3 dB (points/s)  rise of a step  overshoot\n");
    for (int m = SM_LOW; m < SM_N; m++)
        for (int l = 1; l <= SM_LEVELS; l++) {
            double n = noise_left(m, l), b = m == SM_EDGE ? 0 : band(m, l), ov, r = rise(m, l, &ov);
            if (verbose) printf("%-9s %d      %.3f       %.4f            %5.1f           %.1f %%\n", NM[m], l, n, b, r, ov);
            OK(fabs(n - SM_NOISE[m][l - 1] / 1000.0) < (m == SM_EDGE ? 0.03 : 0.01), "%s %d leaves %.3f of the noise, table %d", NM[m], l, n, SM_NOISE[m][l - 1]);
            if (m != SM_EDGE) OK(fabs(b - SM_BAND[m][l - 1] / 1000.0) < 0.0009, "%s %d: -3 dB at %.4f, table %d", NM[m], l, b, SM_BAND[m][l - 1]);
            if (m == SM_LOW) OK(ov < 0.02, "low-pass %d overshoots %.2f %%", l, ov);
            if (m == SM_EDGE) OK(r < 1.01, "edges %d: a step takes %.2f points", l, r);
            /* a constant stays, also at both ends; a ramp stays (no shift) */
            for (int i = 0; i < N; i++) x[i] = -77;
            run(m, l, 3, 32);
            for (int i = 0; i < N; i++) if (abs(y[i] + 77 * 64) > 1) { OK(0, "%s %d: a constant at %d became %.2f", NM[m], l, i, y[i] / 64.0); break; }
            for (int i = 0; i < N; i++) x[i] = (int16_t)(i / 20 - 100);
            run(m, l, 0, 32);
            for (int i = 200; i < N - 200; i++)
                if (fabs(y[i] / 64.0 - (i / 20.0 - 100)) > 1.0) { OK(0, "%s %d: a ramp is moved at %d: %.2f", NM[m], l, i, y[i] / 64.0); break; }
        }

    /* the noise it measures */
    for (double s = 0.5; s <= 12; s *= 1.6) {
        double e = 0;
        for (int r = 0; r < 20; r++) {
            for (int i = 0; i < N; i++) x[i] = (int16_t)lrint(40 * sin(i / 300.0) + s * gauss() + (i / 500 % 2 ? 60 : 0));
            e += sm_sigma(x, N, 1, 0) / 64.0 / 20;
        }
        double real = sqrt(s * s + 1 / 12.0);
        if (verbose) printf("noise %.2f codes: measured %.2f\n", real, e);
        OK(fabs(e / real - 1) < 0.2, "noise of %.2f codes measured as %.2f", real, e);
    }

    /* spikes of 1 to 3 points go, a square wave with noise keeps its edges */
    for (int sp = 1; sp <= 3; sp++) {
        static int16_t clean[N];
        int left = 0, hurt = 0, nsp = 0;
        for (int i = 0; i < N; i++) x[i] = clean[i] = (int16_t)(lrint(1.2 * gauss()) + (i / 200 % 2 ? 50 : -50));
        for (int i = 60; i < N - 60; i += 97) {
            if (i % 200 < 10 || i % 200 > 190) continue;
            for (int k = 0; k < sp; k++) x[i + k] = (int16_t)(x[i + k] + (i % 2 ? 40 : -40));
            nsp++;
        }
        int cnt = run(SM_OFF, 1, sp, sm_sigma(x, N, 1, 32));
        for (int i = 0; i < N; i++) {
            if (abs(y[i] / 64 - clean[i]) > 12) left++;
            if ((i % 200 < 5 || i % 200 > 194) && y[i] / 64 != x[i] && i % 200 != 0) hurt++;
        }
        if (verbose) printf("spikes %d: %d spikes of %d points, %d points replaced, %d left, %d changed near edges\n", sp, nsp, sp, cnt, left, hurt);
        OK(!left, "level %d leaves %d spike points", sp, left);
        OK(hurt <= 4, "level %d changes %d points at edges", sp, hurt);
        /* longer ones stay: they are signals */
        for (int i = 0; i < N; i++) x[i] = i % 100 < sp + 1 ? 60 : 0;
        cnt = run(SM_OFF, 1, sp, 32);
        OK(!cnt, "level %d takes out pulses of %d points (%d)", sp, sp + 1, cnt);
    }

    /* short runs: no crash, values inside the input's range (but SM_PEAK's overshoot) */
    for (int n = 1; n < 120; n++)
        for (int m = SM_OFF; m < SM_N; m++)
            for (int l = 1; l <= SM_LEVELS; l++) {
                static int16_t s[200], a16[200];
                static int32_t o[200], a32[200];
                for (int i = 0; i < 200; i++) { s[i] = (int16_t)(rand() % 200 - 100); o[i] = 0x55555555; a16[i] = 0x5555; a32[i] = 0x55555555; }
                sm_run(s, o, a16, a32, n, m, l, l % 4, sm_sigma(s, n, 1, 32));
                for (int i = 0; i < n; i++) if (abs(o[i]) > (m == SM_PEAK ? 190 : 101) * 64) { OK(0, "n %d %s %d: %d at %d", n, NM[m], l, o[i] / 64, i); break; }
                OK(o[n] == 0x55555555 && a16[n] == 0x5555 && a32[n] == 0x55555555, "n %d %s %d writes past its end", n, NM[m], l);
            }
    printf(bad ? "smooth: %d FAILED\n" : "smooth: all good\n", bad);
    return bad != 0;
}
