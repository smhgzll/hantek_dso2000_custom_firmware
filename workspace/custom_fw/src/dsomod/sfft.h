/* sfft.h - dsomod's fixed-point spectrum engine (docs/FFT_ENGINE.md).
 *
 * Written for the scope's ARM926EJ-S (ARMv5TE, 408 MHz, no FPU): the loops
 * that run per sample and the FFT itself are integer only. After the FFT a
 * spectrum is single-precision float per bin (one conversion, then the
 * averaging, detectors and measurements); doubles are used per setting
 * (window coefficients, tables) and for sums.
 *
 * The same file builds on a PC (tests/spectrum: checked against NumPy and
 * SciPy) and on the scope (dsomod). It has no phoenix or dsomod
 * dependencies.
 *
 * Number formats:
 *   samples    int16 (ADC codes or display "dots"; any scale)
 *   window     Q15 (w = coefficient * 32768, at most 32767)
 *   twiddles   Q30 (int32)
 *   FFT data   int32 with a block exponent (block floating point): the true
 *              value is data * 2^exp
 *   power      uint64 per bin, P = re^2 + im^2 of the scaled data; the true
 *              power is P * 4^exp
 *   levels     log2 in Q16 (int32), dB in Q8 (int32) where it says so
 */
#pragma once
#include <stdint.h>
#include <stddef.h>

#define SFFT_MIN_N   16
#define SFFT_MAX_N   (1 << 22)          /* the code allows it; RAM decides (FFT_ENGINE.md) */

/* ------------------------------------------------------------ FFT plan */
typedef struct {
    int n;                 /* real length (power of two) */
    int m;                 /* complex length n / 2 */
    int log2m;
    int32_t *tw;           /* n/2 complex Q30: e^(-2 pi i k / n), k = 0 .. n/2 - 1 */
    int radix4;            /* 1: radix-4 stages (with one radix-2 stage when log2m is odd) */
} sfft_t;

int  sfft_init(sfft_t *p, int n);       /* 0 ok, -1 bad length or no memory */
void sfft_free(sfft_t *p);
size_t sfft_bytes(int n);               /* RAM of a plan + its work buffer */

/* complex FFT in place: z = m complex int32 (re, im interleaved), m = p->m
 * (the plan's n / 2). *exp is added to (block floating point). Forward
 * transform: Z[k] = sum z[j] e^(-2 pi i j k / m). */
void sfft_cfft(const sfft_t *p, int32_t *z, int *exp);
/* the same with a plan of complex length p->n (for complex input such as
 * a zoom FFT's I/Q): z holds p->n complex values */
void sfft_cfft_full(const sfft_t *p, int32_t *z, int *exp);

/* real FFT of x[0..n) times the window w (Q15, NULL = rectangular):
 * out holds n/2 + 1 complex int32 (n + 2 int32), X[k] = out[k] * 2^exp with
 * X[k] = sum x[j] (w[j] / 32768) e^(-2 pi i j k / n). work: n int32. */
void sfft_rfft(const sfft_t *p, const int16_t *x, const int16_t *w, int32_t *out, int32_t *work, int *exp);

/* |X[k]|^2 of out (as above) into pw[0..n/2]; returns nothing; the true
 * power is pw[k] * 4^exp */
void sfft_power(const int32_t *out, int nbins, uint64_t *pw);

/* ------------------------------------------------------------ windows */
enum {
    SW_RECT, SW_HANN, SW_HAMMING, SW_BLACKMAN, SW_BH4, SW_FLATTOP, SW_KAISER,
    SW_GAUSS, SW_BARTLETT, SW_NUTTALL, SW_TUKEY, SW_N
};
extern const char *const SW_NAMES[SW_N];       /* "rect", "hann", ... */
extern const char *const SW_TITLES[SW_N];      /* "Rectangular", ... */
double sw_default_param(int type);             /* Kaiser beta 9, Gauss alpha 2.5, Tukey 0.5 */

typedef struct {
    int type, n;
    double param;
    int16_t *w;            /* n coefficients, Q15, periodic (DFT-even, as SciPy's fftbins=True) */
    /* from the Q15 coefficients actually used, by sw_make */
    double sum, sum2;      /* sum w, sum w^2 (w as 0..1) */
    double cg;             /* coherent gain: sum w / n */
    double enbw;           /* equivalent noise bandwidth, bins: n sum w^2 / (sum w)^2 */
    /* by sw_metrics (on demand: about 0.1 s on the scope) */
    double bw3, bw6;       /* -3 dB and -6 dB bandwidths of the main lobe, bins */
    double scallop_db;     /* loss for a tone half way between bins, dB (> 0) */
    double sidelobe_db;    /* highest side lobe against the main lobe, dB (< 0) */
    double null_bins;      /* the main lobe's first null, bins from the centre */
    double metric_n;       /* the length the bandwidths and losses were computed at */
} swin_t;

int  sw_make(swin_t *w, int type, int n, double param);   /* coefficients, cg, enbw; 0 ok */
void sw_metrics(swin_t *w);                               /* bw3, bw6, scallop_db, sidelobe_db */
void sw_free(swin_t *w);
/* |W(f)| / |W(0)| of the window at an offset of f bins (exact DFT of the
 * coefficients, double): used by the metrics and the tests */
double sw_response(const swin_t *w, double f_bins);

/* What sfft_parabolic says for a tone d off its bin, d = 0 .. 0.5 in SW_IP_N
 * steps: off[], the offset it gives, and add[], the dB its vertex lacks. A
 * parabola misses the lobe of most windows by a few hundredths of a bin and
 * some tenths of a dB, the flat top's by up to 0.2 bins, the rectangle's by
 * 2.7 dB. pad: bins of the FFT to one bin of the window (zero padding);
 * step: the parabola's outer points are that many bins away, one bin of the
 * window (nearer, the flat top's ripple would mislead it), and d counts in
 * steps. */
#define SW_IP_N 33
typedef struct { int step; float off[SW_IP_N], add[SW_IP_N]; } sw_interp_t;   /* step 0: not made */
void   sw_interp_make(sw_interp_t *t, const swin_t *w, double pad);
double sw_interp(const sw_interp_t *t, double d, double *peak_db);   /* the true offset in bins; *peak_db corrected */

/* ------------------------------------------------------------ levels */
int32_t  sfft_log2_q16(uint64_t v);     /* log2(v) * 65536; v = 0 -> INT32_MIN */
uint64_t sfft_exp2_q16(int32_t l);      /* 2^(l / 65536), l >= 0, saturates */
/* 10 log10 of a power pw * 4^exp, in Q8 dB (1/256 dB) */
int32_t  sfft_db_q8(uint64_t pw, int exp);
static inline double sfft_q8_to_db(int32_t q) { return q / 256.0; }

/* ------------------------------------------------------------ detectors */
enum { SD_SAMPLE, SD_POS, SD_NEG, SD_NORMAL, SD_RMS, SD_AVG, SD_LOGAVG, SD_N };
extern const char *const SD_NAMES[SD_N];
/* reduce bins [k0, k1] (fractional bin numbers) of p (power per bin, any
 * linear unit) to npts display points; out[c] in the same unit. Column c
 * covers the bins whose centres lie in [k0 + c per, k0 + (c + 1) per).
 * SD_SAMPLE: the middle bin; SD_POS / SD_NEG: the largest / smallest;
 * SD_NORMAL: Rosenfell (see sfft.c); SD_RMS: mean power; SD_AVG: mean
 * magnitude, squared (voltage average); SD_LOGAVG: mean of the log, as a
 * power. With fewer bins than points each column takes the nearest bin (no
 * interpolation: the trace shows steps, not invented detail). */
void sfft_detect(const float *p, int nbins, double k0, double k1, int npts, int det, float *out);
/* many points a bin: a curve through the bins, straight in dB between two */
void sfft_curve(const float *p, int nbins, double k0, double k1, int npts, float *out);

/* ------------------------------------------------------------ single bins */
/* DFT of x (int16) with window w (Q15 or NULL) at a frequency f / fs (any
 * real number, not only bins): phase accumulator and a Q15 sine table,
 * 64-bit sums. re, im as sum x w e^(-i phi). */
void sfft_dft_at(const int16_t *x, const int16_t *w, int n, double f_over_fs, double *re, double *im);
/* Goertzel at bin frequency k (may be fractional): fixed-point recursion,
 * Q30 coefficient, 64-bit state; the generalized form (exact for any k) */
void sfft_goertzel(const int16_t *x, int n, double k, double *re, double *im);

/* ------------------------------------------------------------ peaks */
/* the fractional offset of a peak at bin k from the three levels around it
 * (parabola through the dB values; |d| <= 0.5) and the level at the vertex
 * (dB) */
double sfft_parabolic(double l_left, double l_mid, double l_right, double *peak_db);

/* ------------------------------------------------------------ zoom / DDC */
typedef struct {
    int decim;             /* D */
    int taps;              /* FIR length (odd) */
    double cutoff;         /* -6 dB point of the low-pass, / input rate */
    int hshift;            /* h is scaled by 2^(15 + hshift) (narrow filters have small taps) */
    int16_t *h;            /* Blackman-windowed sinc, unit DC gain */
} sddc_t;
/* transition width about 5.5 / taps (of the input rate); 0 ok */
int  sddc_init(sddc_t *d, int decim, int taps, double cutoff_over_fs);
void sddc_free(sddc_t *d);
/* mix x (int16, n samples) down by f0 / fs with a phase accumulator,
 * low-pass and keep every D-th sample: iq gets up to (n - taps) / D + 1
 * complex int32 values in the input's units (a tone of amplitude A at f0
 * gives |iq| = A / 2); returns how many */
int  sddc_run(const sddc_t *d, const int16_t *x, int n, double f0_over_fs, int32_t *iq, int max_out);

/* ------------------------------------------------------------ helpers */
static inline int sfft_is_pow2(int n) { return n > 0 && (n & (n - 1)) == 0; }
int sfft_ilog2(uint32_t v);             /* floor(log2 v), v > 0 */
/* the largest power of two <= v (at least SFFT_MIN_N) */
int sfft_pow2_floor(int v);
/* removes the mean (dc = 1) or a fitted line (dc = 2) from x in place */
void sfft_detrend(int16_t *x, int n, int mode);
