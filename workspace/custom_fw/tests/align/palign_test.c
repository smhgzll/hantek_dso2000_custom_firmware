/* palign_test.c - palign.h: where a made-up edge crosses the trigger level
 * between two samples, records moved by a part of a sample, and the weights
 * for both. cc, `make test-align` */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "../../src/dsomod/palign.h"

static long checks, failed;
#define CHECK(c, ...) do { checks++; if (!(c)) { failed++; if (failed < 20) { printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); puts(""); } } } while (0)

static al_w_t L[AL_ONE], R[AL_ONE];
static al_wide_t T[AL_ONE];

/* al_weights() against the formula it is a short form of */
static double i0(double z)
{
    double t = 1, s = 1;
    for (int n = 1; n < 40; n++) { t *= z * z / 4 / (n * n); s += t; }
    return s;
}
static void weights(void)
{
    al_weights(L, R);
    for (int f = 0; f < AL_ONE; f++) {
        double w[8], sum = 0;
        int all = 0;
        for (int k = 0; k < 8; k++) {
            double x = k < 4 ? f / (double)AL_ONE + k : k - 3 - f / (double)AL_ONE;
            w[k] = (x < 1e-9 ? 1 : sin(M_PI * x) / (M_PI * x)) * i0(5 * sqrt(fmax(0, 1 - x * x / 16)));
            sum += w[k];
        }
        for (int k = 0; k < 8; k++) {
            int v = k < 4 ? L[f][k] : R[f][k - 4];
            CHECK(fabs(v - 65536 * w[k] / sum) < 5, "weight %d,%d: %d, not %.1f", f, k, v, 65536 * w[k] / sum);
            CHECK((k < 4 ? L : R)[f][4 + k % 4] == 0, "weight %d,%d is used", f, 4 + k);
            all += v;
        }
        CHECK(all == 65536, "sum %d: %d", f, all);
        CHECK(!f || (L[f][0] == R[AL_ONE - f][0] || abs(L[f][0] - R[AL_ONE - f][0]) < 5), "not the same from both sides at %d", f);
    }
    /* how far it draws sines from where they are, %% of the height */
    static const struct { double cyc, max; } S[] = { { 0.05, 0.25 }, { 0.1, 0.25 }, { 0.2, 0.15 }, { 0.3, 0.45 } };
    for (unsigned i = 0; i < sizeof S / sizeof S[0]; i++)
        for (int f = 0; f < AL_ONE; f++) {
            double w = 2 * M_PI * S[i].cyc, re = 0, im = 0;
            for (int k = 0; k < 4; k++) {
                double a = w * (-k - f / (double)AL_ONE), b = w * (1 + k - f / (double)AL_ONE);
                re += (L[f][k] * cos(a) + R[f][k] * cos(b)) / 65536;
                im += (L[f][k] * sin(a) + R[f][k] * sin(b)) / 65536;
            }
            CHECK(100 * hypot(re - 1, im) < S[i].max, "%.2f cycles a sample, step %d: %.2f %% off", S[i].cyc, f, 100 * hypot(re - 1, im));
        }
}

/* the 16 weights: how far they draw a sine from where it is, %% of the height */
static void wide(void)
{
    al_wide_weights(T);
    static const struct { double cyc, max; } S[] = { { 0.02, 0.05 }, { 0.1, 0.05 }, { 0.2, 0.06 }, { 0.3, 0.07 }, { 0.36, 0.2 }, { 0.38, 0.2 }, { 0.40, 2.5 } };
    for (int f = 0; f < AL_ONE; f++) {
        int all = 0;
        for (int k = 0; k < 2 * AL_SIDE; k++) {
            all += T[f][k];
            CHECK(!f || abs(T[f][k] - T[AL_ONE - f][2 * AL_SIDE - 1 - k]) < 5, "16 weights: not the same from both sides at %d", f);
        }
        CHECK(all == 65536, "16 weights: sum %d: %d", f, all);
        for (unsigned i = 0; i < sizeof S / sizeof S[0]; i++) {
            double w = 2 * M_PI * S[i].cyc, re = 0, im = 0;
            for (int k = 0; k < 2 * AL_SIDE; k++) {
                double a = w * (k - (AL_SIDE - 1) - f / (double)AL_ONE);
                re += T[f][k] * cos(a) / 65536;
                im += T[f][k] * sin(a) / 65536;
            }
            CHECK(100 * hypot(re - 1, im) < S[i].max, "16 weights, %.2f cycles a sample, step %d: %.2f %% off", S[i].cyc, f, 100 * hypot(re - 1, im));
        }
    }
    /* whole points of a record, from any place and at any step */
    static int16_t x[1200], d[900];
    for (int i = 0; i < 1200; i++) x[i] = (int16_t)lround(100 * sin(2 * M_PI * 0.36 * i));
    for (int step = 8; step <= 900; step += 41)
        for (int at = 10 * AL_ONE; at < 11 * AL_ONE; at += 57) {
            int n = (1150 * AL_ONE - at) / step, worst = 0;
            if (n > 899) n = 899;
            d[n] = 12345;
            al_draw(d, n, x, 1200, at, step, T);
            for (int i = 0; i < n; i++) {
                int e = abs(d[i] - (int)lround(100 * sin(2 * M_PI * 0.36 * (at + (double)i * step) / AL_ONE)));
                if (e > worst) worst = e;
            }
            CHECK(worst <= 1 && d[n] == 12345, "180 MHz from %d/400, step %d: %d codes off", at, step, worst);
        }
    /* at the ends: nothing read outside (the numbers there are far off), the last sample goes on */
    for (int i = 0; i < 1200; i++) x[i] = (int16_t)(i < 400 || i >= 440 ? 30000 : 20);
    for (int at = 0; at < 45 * AL_ONE; at += 33) {
        al_draw(d, 3, x + 400, 40, at, 150, T);
        CHECK(d[0] == 20 && d[1] == 20 && d[2] == 20, "at the ends: %d %d %d", d[0], d[1], d[2]);
    }
}

static double noise(double rms)
{
    double s = 0;
    for (int i = 0; i < 12; i++) s += rand() / (double)RAND_MAX - 0.5;
    return s * rms;
}

/* edges of a sine: cycles a sample, height in codes; the crossing is `at`
 * samples after the 4th of the 8. Returns the rms of the mistake, in 1/1000
 * of a sample */
static double sines(double cyc, double amp, double rms, int level, int falling, int *none)
{
    double sum = 0;
    int n = 0;
    *none = 0;
    for (int i = 0; i < 2000; i++) {
        double at = i / 2000.0, ph = asin(level / amp);
        int16_t s[8];
        for (int k = 0; k < 8; k++)
            s[k] = (int16_t)lround(amp * sin(2 * M_PI * cyc * (k - 3 - at) * (falling ? -1 : 1) + ph) + noise(rms));
        int f = al_place(s, level, L, R);
        if (f == AL_NONE) { ++*none; continue; }
        double e = f / (double)AL_ONE - at;
        sum += e * e;
        n++;
    }
    return n ? 1000 * sqrt(sum / n) : 1e9;
}

int main(void)
{
    srand(3);
    weights();
    wide();
    int none;
    double e;
    /* 50 MHz at 500 MSa/s, 2.2 divisions high: as measured on the scope; whole codes */
    for (int fall = 0; fall < 2; fall++)
        for (int lv = -20; lv <= 20; lv += 10) {
            e = sines(0.1, 27, 0, lv, fall, &none);
            CHECK(e < (abs(lv) == 20 ? 30 : 20) && none < 40, "50 MHz, level %d: %.1f/1000 sample, %d not found", lv, e, none);
        }
    e = sines(0.1, 27, 0.5, 0, 0, &none);
    CHECK(e < 45 && none < 60, "50 MHz with noise: %.1f, %d", e, none);
    e = sines(0.3, 60, 0, 0, 0, &none);                         /* 150 MHz */
    CHECK(e < 30 && none < 40, "150 MHz: %.1f, %d", e, none);
    /* a slow edge, 1 code a sample, with noise: the line is better than two samples */
    e = sines(0.002, 80, 0.5, 0, 0, &none);
    CHECK(e < 260 && !none, "slow edge: %.1f, %d", e, none);
    {
        double two = 0;
        for (int i = 0; i < 2000; i++) {
            double at = i / 2000.0, a = lround(-at + noise(0.5)), b = lround(1 - at + noise(0.5));
            double f = a != b ? -a / (b - a) : 0.5;
            two += (f - at) * (f - at);
        }
        two = 1000 * sqrt(two / 2000);
        CHECK(e < two / 1.5, "the line (%.0f) against two samples (%.0f)", e, two);
    }
    /* a step: the crossing is between the two, not beside them */
    for (int hi = 4; hi < 100; hi += 7)
        for (int lv = -3; lv < hi; lv += 5) {
            int16_t s[8] = { -4, -4, -4, -4, (int16_t)hi, (int16_t)hi, (int16_t)hi, (int16_t)hi };
            int f = al_place(s, lv, L, R);
            CHECK(f >= 0 && f <= AL_ONE, "step to %d at %d: %d", hi, lv, f);
            CHECK(f == AL_NONE || f == AL_ONE || abs(al_at(s + 3, f, L, R) - lv * 256) <= 256 * (hi + 4) / 40 + 128,
                  "step to %d at %d: the curve has %d there", hi, lv, al_at(s + 3, f, L, R) / 256);
        }
    /* nothing to find */
    {
        int16_t flat[8] = { 5, 5, 5, 5, 5, 5, 5, 5 }, n[8] = { 4, 6, 5, 4, 6, 5, 4, 5 }, j[8] = { 0, 40, 0, 40, 41, 0, 40, 0 };
        CHECK(al_place(flat, 0, L, R) == AL_NONE, "flat");
        CHECK(al_place(n, -20, L, R) == AL_NONE, "noise away from the level");
        CHECK(al_place(j, 0, L, R) == AL_NONE, "both samples above the level: %d", al_place(j, 0, L, R));
    }
    /* any 8 numbers: no more than the line may say, nothing odd */
    for (int i = 0; i < 200000; i++) {
        int16_t s[8];
        int amp = 1 + rand() % 128;
        for (int k = 0; k < 8; k++) s[k] = (int16_t)(rand() % (2 * amp) - amp);
        int f = al_place(s, rand() % 256 - 128, L, R);
        CHECK(f == AL_NONE || (f >= -AL_ONE && f <= 2 * AL_ONE), "random: %d", f);
    }
    /* records moved by a part of a sample */
    static int16_t x[AL_MAX + 2], y[AL_MAX + 2];
    static const int LEN[] = { 8, 9, 100, 1200, AL_MAX };
    for (unsigned l = 0; l < sizeof LEN / sizeof LEN[0]; l++)
        for (int f = -AL_ONE; f <= 2 * AL_ONE; f += 37) {
            int n = LEN[l], worst = 0;
            for (int i = 0; i < n + 2; i++) x[i] = y[i] = (int16_t)lround(100 * sin(i * 0.4));
            al_shift(x + 1, n, f, T);
            CHECK(x[0] == y[0] && x[n + 1] == y[n + 1], "written outside");
            for (int i = 10; i < n - 10; i++) {
                int d = abs(x[1 + i] - (int)lround(100 * sin((i + 1 + f / (double)AL_ONE) * 0.4)));
                if (d > worst) worst = d;
            }
            CHECK(worst <= 1, "%d points moved by %d/400: %d codes off", n, f, worst);
        }
    /* records moved by any part of them (al_move): the same as al_shift where both can, the
     * curve itself farther, the end samples beyond the ends, nothing written outside */
    for (unsigned l = 0; l < sizeof LEN / sizeof LEN[0]; l++)
        for (int at = -60 * AL_ONE; at <= 60 * AL_ONE; at += 113) {
            int n = LEN[l], worst = 0, ends = 1;
            for (int i = 0; i < n + 2; i++) x[i] = y[i] = (int16_t)lround(100 * sin(i * 0.4));
            al_move(x + 1, n, at, T);
            CHECK(x[0] == y[0] && x[n + 1] == y[n + 1], "al_move wrote outside");
            if (n < 8) continue;
            /* before the start the first sample; well after the end the last (next to it the
             * curve has some of the samples before the end in it, as al_draw draws it) */
            for (int i = 0; i < n; i++) {
                double u = i + at / (double)AL_ONE;
                if (u < -0.001) { ends &= x[1 + i] == y[1]; continue; }
                if (u > n - 1 + AL_SIDE) { ends &= x[1 + i] == y[n]; continue; }
                if (u < 10 || u > n - 11) continue;
                int d = abs(x[1 + i] - (int)lround(100 * sin((u + 1) * 0.4)));
                if (d > worst) worst = d;
            }
            CHECK(worst <= 1 && ends, "al_move %d points by %d/400: %d codes off, ends %d", n, at, worst, ends);
            if (at >= -2 * AL_ONE && at < 3 * AL_ONE) {
                for (int i = 0; i < n + 2; i++) y[i] = (int16_t)lround(100 * sin(i * 0.4));
                al_shift(y + 1, n, at, T);
                int same = 1;                   /* (before the start al_shift has the curve through its first sample) */
                for (int i = 0; i < n; i++) if (i + at / (double)AL_ONE >= 0) same &= x[1 + i] == y[1 + i];
                CHECK(same, "al_move and al_shift differ: %d points by %d/400", n, at);
            }
        }
    /* 64 noisy records averaged at their places against at whole samples */
    {
        static int sum[2][200];
        for (int r = 0; r < 64; r++) {
            double at = rand() / (double)RAND_MAX;
            int16_t s[200];
            for (int i = 0; i < 200; i++) s[i] = (int16_t)lround(60 * sin(2 * M_PI * 0.2 * (i - 100 - at)) + noise(1));
            for (int i = 0; i < 200; i++) sum[0][i] += s[i];
            int f = al_place(s + 97, 0, L, R);
            CHECK(f != AL_NONE || at < 0.03 || at > 0.97, "record %d at %.2f", r, at);
            if (f != AL_NONE) al_shift(s, 200, f, T);
            for (int i = 0; i < 200; i++) sum[1][i] += s[i];
        }
        int hi[2] = { 0, 0 };
        for (int k = 0; k < 2; k++) for (int i = 50; i < 150; i++) if (sum[k][i] > hi[k]) hi[k] = sum[k][i];
        CHECK(hi[1] > 56 * 64 && hi[0] < hi[1] - 4 * 64, "average: top %d at the places, %d at whole samples (of 60)", hi[1] / 64, hi[0] / 64);
    }
    printf("palign: %ld checks, %ld failed\n", checks, failed);
    return failed != 0;
}
