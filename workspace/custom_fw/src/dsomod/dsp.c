/* dsp.c - signal analysis of a record: the frequency of a periodic signal,
 * and its harmonics (Math > Harmonics, harm.c; the Bode plot uses
 * dsp_est_freq).
 *
 * The scope's CPU (ARM926, 408 MHz) has no FPU: doubles are done in
 * software. The DFT here is therefore in integers: a 16384-entry Q15 sine
 * table read by a 32-bit phase accumulator, a Q15 window, 64-bit sums.
 * One DFT of 4000 samples is a few hundred thousand cycles; the same in
 * double would be about a hundred times as much.
 *
 * harm_analyze() on the samples of one channel (ADC codes):
 *   1. the frequency from the crossings of the mean (dsp_est_freq), then
 *      refined twice: the phase of the signal in the first and in the
 *      second half of the record, at the current estimate, differ by
 *      2 pi df (n/2) / fs;
 *   2. amplitude of the fundamental and of harmonics 2..10 below 0.45 fs:
 *      DFT at k f0 with a 4-term Blackman-Harris window (side lobes about
 *      -92 dB, main lobe +-4 bins: harmonics are apart by the number of
 *      periods in the record, so at least 6 periods are needed);
 *   3. THD = sqrt(sum Ak^2) / A1 over the harmonics measured; THD+N = the
 *      power of what is left when the fitted fundamental is taken away,
 *      sample by sample, over the fundamental's (the total power minus
 *      A1^2 / 2 would be the small difference of two large numbers: A1's
 *      rounding alone is as large as 8 bits' noise); the noise floor of one
 *      harmonic from the power that is neither.
 */
#include "dsomod.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define TBL_BITS 14
#define TBL      (1 << TBL_BITS)
#define TBL_SH   (32 - TBL_BITS)
static int16_t g_sin[TBL];

static void table_init(void)
{
    static int done;
    if (done) return;
    for (int i = 0; i < TBL; i++) g_sin[i] = (int16_t)lrint(32767.0 * sin(2 * M_PI * i / TBL));
    done = 1;
}

/* 4-term Blackman-Harris, Q15, length n (periodic); computed from the table */
typedef struct { int n; int16_t *w; int64_t sum, sum2; } win_t;

static int win_make(win_t *W, int n)
{
    if (W->n == n && W->w) return 0;
    free(W->w);
    memset(W, 0, sizeof *W);
    W->w = malloc((size_t)n * sizeof *W->w);
    if (!W->w) return -1;
    static const int32_t A[4] = { 11755, 16000, 4629, 383 };   /* 0.35875 0.48829 0.14128 0.01168, Q15 */
    for (int i = 0; i < n; i++) {
        int32_t v = A[0] * 32767;
        for (int k = 1; k < 4; k++) {
            uint32_t ph = (uint32_t)(((uint64_t)((uint64_t)i * k % (uint64_t)n) << 32) / (uint64_t)n);
            int32_t c = g_sin[((ph >> TBL_SH) + TBL / 4) & (TBL - 1)];
            v += (k & 1 ? -1 : 1) * A[k] * c;
        }
        int32_t q = (v + (1 << 14)) >> 15;
        W->w[i] = (int16_t)(q < 0 ? 0 : q > 32767 ? 32767 : q);
        W->sum += W->w[i];
        W->sum2 += (int64_t)W->w[i] * W->w[i];
    }
    W->n = n;
    return 0;
}

/* sum x[i] w[i] e^(-j ph(i)), ph(i) = ph0 + i dph (2^32 = one turn) */
static void idft(const int8_t *x, const int16_t *w, int n, uint32_t ph0, uint32_t dph, double *re, double *im)
{
    int64_t sr = 0, si = 0;
    uint32_t ph = ph0 + (1u << (TBL_SH - 1));            /* the nearest table entry */
    for (int i = 0; i < n; i++) {
        int32_t v = (int32_t)x[i] * w[i];
        sr += (int64_t)v * g_sin[((ph >> TBL_SH) + TBL / 4) & (TBL - 1)];
        si -= (int64_t)v * g_sin[ph >> TBL_SH];
        ph += dph;
    }
    *re = (double)sr;
    *im = (double)si;
}

static uint32_t turns(double f_over_fs)              /* phase step, 2^32 per turn */
{
    double t = f_over_fs - floor(f_over_fs);
    return (uint32_t)(int64_t)llround(t * 4294967296.0);
}

/* amplitude (codes, peak) of the sine at f in x[0..n) with window W */
static double amp(const int8_t *x, const win_t *W, double f_over_fs)
{
    double re, im;
    idft(x, W->w, W->n, 0, turns(f_over_fs), &re, &im);
    return 2 * hypot(re, im) / (32767.0 * (double)W->sum);
}

/* mean square of x without its fundamental (the sine at f_over_fs, fitted
 * with window W) and without its mean, codes^2, weighted with W^2 */
static double residual(const int8_t *x, const win_t *W, double f_over_fs)
{
    double re, im, k = 2 / (32767.0 * (double)W->sum);
    uint32_t d = turns(f_over_fs), ph = 1u << (TBL_SH - 1);
    idft(x, W->w, W->n, 0, d, &re, &im);
    int64_t c = llrint(re * k * 65536), s = llrint(-im * k * 65536), s0 = 0, s1 = 0, s2 = 0;
    for (int i = 0; i < W->n; i++) {
        int64_t fit = c * g_sin[((ph >> TBL_SH) + TBL / 4) & (TBL - 1)] + s * g_sin[ph >> TBL_SH];
        int32_t r = (int32_t)((((int64_t)x[i] << 31) - fit + (1 << 22)) >> 23);          /* 1/256 code */
        int32_t w2 = (int32_t)W->w[i] * W->w[i] >> 15;
        s0 += w2;
        s1 += (int64_t)r * w2;
        s2 += (int64_t)r * r * w2;
        ph += d;
    }
    if (s0 <= 0) return 0;
    double m = (double)s1 / (double)s0, v = (double)s2 / (double)s0 - m * m;
    return v > 0 ? v / 65536 : 0;
}

/* the frequency of x from its rising crossings of mean, which count when the
 * samples have gone hy below it before and hy above it after */
static double cross_freq(const int8_t *x, int n, double fs, double mean, double hy)
{
    double first = -1, last = -1, cand = -1;
    int armed = 0, periods = 0;
    for (int i = 1; i < n; i++) {
        if (x[i] < mean - hy) { armed = 1; cand = -1; continue; }
        if (!armed) continue;
        if (x[i - 1] < mean && x[i] >= mean)
            cand = i - 1 + (mean - x[i - 1]) / (double)(x[i] - x[i - 1]);
        if (x[i] > mean + hy && cand >= 0) {
            if (first < 0) first = cand; else periods++;
            last = cand; armed = 0; cand = -1;
        }
    }
    return periods && last > first ? periods * fs / (last - first) : 0;
}

/* the frequency of x from its crossings of the mean, with linear
 * interpolation; 0 if there is no signal or not one full period. The
 * hysteresis is a quarter of the peak-to-peak. With fewer than 5 samples a
 * period not every period has samples that far out (near half the sample
 * rate they walk through the wave), so there it is small; a step from one
 * sample to the next is large then, and noise makes no crossings of its own. */
double dsp_est_freq(const int8_t *x, int n, double fs)
{
    int mn = 127, mx = -128;
    double mean = 0;
    for (int i = 0; i < n; i++) { mean += x[i]; if (x[i] < mn) mn = x[i]; if (x[i] > mx) mx = x[i]; }
    mean /= n;
    if (mx - mn < 16) return 0;
    double f = cross_freq(x, n, fs, mean, (mx - mn) / 4.0);
    if (f < fs / 12) return f;
    double fast = cross_freq(x, n, fs, mean, (mx - mn) / 32.0 > 2 ? (mx - mn) / 32.0 : 2);
    return fast > fs / 5 ? fast : f;
}

int harm_analyze(const int8_t *x, int n, double fs, harm_t *h)
{
    static win_t full, half;
    memset(h, 0, sizeof *h);
    h->kmax = 1;
    int mn = 127, mx = -128;
    for (int i = 0; i < n; i++) {
        if (x[i] < mn) mn = x[i];
        if (x[i] > mx) mx = x[i];
        if (x[i] >= HARM_CLIP || x[i] <= -HARM_CLIP) h->clipped++;
    }
    h->pp = n > 0 ? mx - mn : 0;
    if (n < 256 || fs <= 0 || h->pp < 16) return h->err = HARM_NOSIG;
    double f = dsp_est_freq(x, n, fs);
    if (f <= 0) return h->err = HARM_NOSIG;
    h->f0 = f;
    h->periods = f * n / fs;
    if (h->periods < HARM_MIN_PERIODS) return h->err = HARM_FEW;

    table_init();
    int n2 = n / 2;
    if (win_make(&full, n) || win_make(&half, n2)) return h->err = HARM_NOSIG;

    /* 1. refine: phase advance between the two halves */
    for (int it = 0; it < 3; it++) {
        uint32_t d = turns(f / fs);
        double r1, i1, r2, i2;
        idft(x, half.w, n2, 0, d, &r1, &i1);
        idft(x + n2, half.w, n2, d * (uint32_t)n2, d, &r2, &i2);
        double dphi = atan2(i2 * r1 - r2 * i1, r2 * r1 + i2 * i1);
        f += dphi * fs / (M_PI * 2 * n2);
    }
    h->f0 = f;
    h->periods = f * n / fs;

    /* 2. fundamental and harmonics */
    h->a1 = amp(x, &full, f / fs);
    if (h->a1 < 2) return h->err = HARM_NOSIG;
    int kmax = (int)floor(HARM_NYQ * fs / f);
    if (kmax > HARM_MAX) kmax = HARM_MAX;
    h->kmax = kmax < 1 ? 1 : kmax;
    double ak[HARM_MAX + 1] = { 0 }, sh = 0;
    for (int k = 2; k <= h->kmax; k++) {
        ak[k] = amp(x, &full, k * f / fs);
        sh += ak[k] * ak[k];
    }

    /* 3. power of the rest: harmonics and noise */
    double S2 = (double)full.sum2;
    double rest = residual(x, &full, f / fs);
    double p1 = h->a1 * h->a1 / 2;
    h->thd = sqrt(sh) / h->a1;
    if (rest < sh / 2) rest = sh / 2;                    /* (rounding: the harmonics are part of it) */
    h->thdn = sqrt(rest / p1);
    double noise = rest - sh / 2;
    if (noise < 1.0 / 12 / 64) noise = 1.0 / 12 / 64;   /* (floor: a 64th of a code's quantization noise) */
    double an = 2 * sqrt(noise) * sqrt(S2) / (double)full.sum;   /* noise in one harmonic's measurement */
    h->floor_dbc = 20 * log10(an / h->a1);
    h->thd_floor = sqrt(h->kmax > 1 ? h->kmax - 1 : 1) * an / h->a1;
    for (int k = 2; k <= h->kmax; k++) {
        h->dbc[k] = 20 * log10((ak[k] > 1e-9 ? ak[k] : 1e-9) / h->a1);
        h->below[k] = ak[k] < 2 * an;
    }
    return h->err = HARM_OK;
}
