/* harm_test.c - Math > Harmonics' arithmetic (src/dsomod/dsp.c) on made-up
 * 8-bit records: the fundamental, the harmonics and THD+N against what was
 * put in. make test-harm
 *
 * THD+N's truth: the rms of (sample - fundamental), its mean removed, over
 * the fundamental's rms. Rounding to 8 bits alone makes about 0.5 % at 3
 * divisions (75 codes) of amplitude. The limits: f0 within 0.03 of a bin
 * (1 / the record's length), amplitudes within 0.1 to 0.3 codes (rounding a
 * signal that repeats makes harmonics of its own), THD+N within 12 %.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "dsomod.h"

static int g_bad, g_n;

static double frand(void) { return (rand() + 0.5) / (RAND_MAX + 1.0); }
static double gauss(void) { return sqrt(-2 * log(frand())) * cos(2 * M_PI * frand()); }

static void ok(int good, const char *what, double got, double want)
{
    g_n++;
    if (!good) { g_bad++; printf("FAIL %s: %.6g, want %.6g\n", what, got, want); }
}

static void one(double per, double amp, double off, double ph, int n, double noise, double h3)
{
    static int8_t x[65536];
    double s = 0, s2 = 0, a = 0, b = 0;
    char w[128];
    harm_t h;
    for (int i = 0; i < n; i++) {
        double t = 2 * M_PI * i / per + ph;
        x[i] = (int8_t)lrint(amp * sin(t) + off + amp * h3 * sin(3 * t + 1) + noise * gauss());
    }
    /* the fundamental in the rounded samples (rounding moves it a little) */
    int m = (int)(floor(n / per) * per + 0.5);
    for (int i = 0; i < m; i++) { double t = 2 * M_PI * i / per + ph; a += x[i] * sin(t); b += x[i] * cos(t); }
    a *= 2.0 / m; b *= 2.0 / m;
    for (int i = 0; i < m; i++) {
        double t = 2 * M_PI * i / per + ph, e = x[i] - a * sin(t) - b * cos(t);
        s += e; s2 += e * e;
    }
    double truth = sqrt((s2 / m - s / m * (s / m)) / ((a * a + b * b) / 2));
    harm_analyze(x, n, 1e6, &h);
    snprintf(w, sizeof w, "period %g, amplitude %g, noise %g, H3 %g", per, amp, noise, h3);
    char t[200];
    snprintf(t, sizeof t, "%s: result", w); ok(h.err == HARM_OK, t, h.err, HARM_OK);
    if (h.err != HARM_OK) return;
    snprintf(t, sizeof t, "%s: f0", w); ok(fabs(h.f0 - 1e6 / per) < 0.03 * 1e6 / n, t, h.f0, 1e6 / per);
    snprintf(t, sizeof t, "%s: A1", w); ok(fabs(h.a1 - hypot(a, b)) < (per < 5 ? 0.15 : 0.1) + 0.1 * noise, t, h.a1, hypot(a, b));
    snprintf(t, sizeof t, "%s: THD+N %%", w); ok(fabs(h.thdn / truth - 1) < 0.12, t, 100 * h.thdn, 100 * truth);
    snprintf(t, sizeof t, "%s: THD+N not below THD", w); ok(h.thdn >= h.thd * 0.9999, t, h.thdn, h.thd);
    if (h3 > 0.005 && h.kmax >= 3) { snprintf(t, sizeof t, "%s: H3 dBc", w); ok(fabs(pow(10, h.dbc[3] / 20) - h3) * h.a1 < 0.15 + 0.15 * noise, t, h.dbc[3], 20 * log10(h3)); }
}

int main(void)
{
    static const double per[] = { 5, 12.5, 47.3, 50, 50.013, 123.4, 250, 400, 600.1 };
    static const int len[] = { 4000, 4064, 785 };
    srand(1);
    for (unsigned p = 0; p < sizeof per / sizeof *per; p++)
        for (unsigned l = 0; l < 3; l++)
            for (int k = 0; k < 12; k++) {
                if (len[l] < 6.5 * per[p]) continue;
                one(per[p], k & 1 ? 75 : 30, k % 3 * 0.37, 0.53 * k, len[l], (k >> 1) % 3 * 0.5, k >= 6 ? 0.01 * (k - 5) : 0);
            }
    /* up to 0.45 of the sample rate (450 MHz at 1 GSa/s) */
    static const double fast[] = { 0.2513, 0.301, 0.3331, 0.397, 0.4201, 0.449 };
    for (unsigned p = 0; p < sizeof fast / sizeof *fast; p++)
        for (unsigned l = 0; l < 3; l++)
            for (int k = 0; k < 12; k++)
                one(1 / fast[p], k & 1 ? 75 : 30, k % 3 * 0.37, 0.53 * k, len[l], (k >> 1) % 3 * 0.5, 0);
    printf("%d checks, %d wrong\n", g_n, g_bad);
    return g_bad != 0;
}
