// SPDX-License-Identifier: GPL-2.0-or-later
/* mean_test.c - the FFT's average (imath.h, im_mean) against one in doubles */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sfft.h"
#include "imath.h"

static im_fft_t F;
static im_mean_t M;
static double mean[IM_BINS], win[IM_FFT];

int main(void)
{
    if (sfft_init(&F.plan, IM_FFT)) return 1;
    for (int i = 0; i < IM_FFT; i++) win[i] = 1024 * (0.5 - 0.5 * cos(2 * M_PI * i / (IM_FFT - 1)));
    im_window(&F, win);
    srand(5);
    int bad = 0;
    static const int MOST[] = { 1, 2, 3, 16, 128 };
    for (unsigned t = 0; t < sizeof MOST / sizeof MOST[0]; t++) {
        double worst = 0, spread1 = 0, spread = 0;
        M.n = 0;
        for (int k = 1; k <= 200; k++) {
            int16_t x[4000];
            double amp = k % 7 ? 90 : 3, ph = rand();           /* a quiet frame now and then: another exponent */
            for (int i = 0; i < 4000; i++) x[i] = (int16_t)lrint(amp * sin(0.31 * i + ph) + (rand() % 7 - 3));
            im_fft(&F, x, 4000, 0);
            double one[IM_BINS], s = ldexp(1, 2 * F.exp);
            for (int i = 0; i < IM_BINS; i++) one[i] = (double)F.p[i] * s;
            int n = k < MOST[t] ? k : MOST[t];
            for (int i = 0; i < IM_BINS; i++) mean[i] = k == 1 ? one[i] : mean[i] + (one[i] - mean[i]) / n;
            im_mean(&F, &M, MOST[t]);
            if (M.n != n) { printf("FAIL %d frames counted, not %d\n", M.n, n); return 1; }
            double lo = 0, sq = 0, lo1 = 0, sq1 = 0;
            for (int i = 400; i < IM_BINS; i++) {
                double got = (double)F.p[i] * ldexp(1, 2 * F.exp), d = fabs(got - mean[i]), room = 1e-6 * mean[i] + 2 * 200 * ldexp(1, -20);
                if (d / room > worst) worst = d / room;
                double a = 10 * log10(mean[i] + 1e-9), b = 10 * log10(one[i] + 1e-9);
                lo += a; sq += a * a; lo1 += b; sq1 += b * b;
            }
            int c = IM_BINS - 400;
            spread = sqrt(sq / c - lo / c * lo / c); spread1 = sqrt(sq1 / c - lo1 / c * lo1 / c);
        }
        int ok = worst <= 1 && (MOST[t] < 16 || spread < spread1 / 2);
        printf("%s average of %3d: error %.3f of what is allowed; the noise spreads over %.1f dB, one frame's over %.1f dB\n", ok ? "ok  " : "FAIL", MOST[t], worst, spread, spread1);
        bad += !ok;
    }
    return bad != 0;
}
