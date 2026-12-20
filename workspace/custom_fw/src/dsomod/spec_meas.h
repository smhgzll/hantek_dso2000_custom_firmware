/* spec_meas.h - measurements on a spectrum (spec_dsp.h's scale: power per
 * bin in volts rms squared, a band's power = the sum of its bins / ENBW).
 * Pure C: tests/spectrum checks every function against NumPy on a PC.
 * Definitions and limits: docs/FFT_ENGINE.md, "Measurements".
 */
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "sfft.h"

typedef struct {
    const float *p;        /* power per bin, V^2 */
    int nbins;
    double f0, df;         /* frequency of bin 0 and the bin spacing, Hz */
    double enbw;           /* the window's ENBW, bins */
    int lobe;              /* bins each side of a tone that belong to it (main lobe + 1) */
    int avg;               /* spectra power-averaged into p (>= 1) */
    double fmin, fmax;     /* the valid range, Hz: nothing outside is measured */
    const sw_interp_t *ip; /* the window's correction of a peak's parabola, or NULL */
    double fs, f_top;      /* sampled at fs, with an input that passes something up to f_top: what is above
                            * fs / 2 is somewhere else here. 0: not known, or it cannot be */
} spm_t;

static inline double spm_freq(const spm_t *s, double k) { return s->f0 + k * s->df; }
double spm_bin(const spm_t *s, double f);              /* fractional bin of f */

typedef struct {
    double f;              /* interpolated frequency, Hz */
    double p;              /* interpolated peak power, V^2 */
    int k;                 /* the bin */
} spm_peak_t;

/* a peak at bin k refined by a parabola through the dB levels, and by the
 * window's table when there is one */
void spm_peak_at(const spm_t *s, int k, spm_peak_t *pk);
/* the largest (dir >= 0) or smallest (dir < 0) bin in [fa, fb] */
int  spm_extreme(const spm_t *s, double fa, double fb, int dir, spm_peak_t *pk);
/* peaks in [fa, fb] at least thresh (V^2) whose level falls by exc_db on
 * both sides before anything higher (the usual "peak excursion"); sorted by
 * level, the largest first; returns how many (at most max) */
int  spm_peaks(const spm_t *s, double fa, double fb, double thresh, double exc_db, spm_peak_t *out, int max);
/* the nearest such peak left (dir -1) or right (dir +1) of f; 0 found */
int  spm_next_peak(const spm_t *s, double f, int dir, double thresh, double exc_db, spm_peak_t *pk);

/* power in [fa, fb], V^2 (edge bins by the fraction inside) */
double spm_band_power(const spm_t *s, double fa, double fb);
/* the noise floor in [fa, fb] as power per bin (V^2): the median bin,
 * corrected for the statistics of an averaged periodogram */
double spm_floor(const spm_t *s, double fa, double fb);
double spm_quantile(const float *p, int n, double q);   /* powers: the level that the part q of them does not exceed */

typedef struct { double power, psd, lo, hi; } spm_chp_t;          /* V^2, V^2/Hz, Hz */
int  spm_chp(const spm_t *s, double fc, double bw, spm_chp_t *r);

typedef struct { double lo, hi, bw, centre, total; } spm_obw_t;
int  spm_obw(const spm_t *s, double fa, double fb, double pct, spm_obw_t *r);

/* the x dB bandwidth of the peak at f: where the level first falls x dB
 * below it on each side (interpolated in dB); 0 found */
int  spm_xdb(const spm_t *s, double f, double xdb, double *lo, double *hi);

typedef struct {
    double main;           /* V^2 */
    double lo[3], hi[3];   /* adjacent, 1st and 2nd alternate channels, V^2 (< 0: outside the range) */
} spm_acpr_t;
int  spm_acpr(const spm_t *s, double fc, double bw_main, double spacing, double bw_adj, spm_acpr_t *r);

/* The fundamental: the peak whose multiples explain the other peaks best, not
 * the highest one (a signal's second or third harmonic is often higher).
 * last, cnt: the last answer and what the trigger's counter says (Hz, 0
 * none); they decide between two that fit alike. f1 is refined over all the
 * harmonics found. Returns how many peaks belong to it (the fundamental
 * counts; 0: no signal) */
int  spm_fundamental(const spm_t *s, double last, double cnt, spm_peak_t *f1);

#define SPM_MAXH 20
typedef struct {
    int n;                 /* harmonics listed: 1 (fundamental) .. n */
    double f[SPM_MAXH + 1], p[SPM_MAXH + 1];   /* Hz, V^2 (band power over the lobe) */
    int valid[SPM_MAXH + 1];                    /* 0: above fmax (not measured) */
    int found[SPM_MAXH + 1];                    /* 1: a peak of its own over the noise, so there is one */
    int nfound;                                 /* of those, the fundamental too */
    double thd;            /* sum of the valid H2.. powers / H1 (ratio of powers) */
    double thdn;           /* everything but H1 and DC / H1 */
    int nvalid;
} spm_harm_t;
/* the multiples of f1 (known within +-u Hz) in [fa, fb] that have a peak of
 * their own, 10 dB over the noise: at most max, the lowest first, no higher
 * than the hmax-th. h gets their numbers */
/* Multiples of f1 above fs / 2, as far as f_top, that the sampling has put at
 * other places between fa and fb: pk[].f the place, h[] which one. Only
 * peaks, and only while such places are so few that a peak at one is not
 * chance. Returns how many */
int  spm_aliases(const spm_t *s, double f1, double u, double fs, double f_top, double fa, double fb, spm_peak_t *pk, int *h, int max);
int  spm_multiples(const spm_t *s, double f1, double u, double fa, double fb, int hmax, spm_peak_t *pk, int *h, int max);
/* f1 = 0: spm_fundamental's; nh: up to 20 */
int  spm_harmonics(const spm_t *s, double f1, int nh, spm_harm_t *r);

typedef struct {
    double f_sig, sig;     /* Hz, V^2 */
    double noise;          /* noise power in the analysis band, V^2 (excluded bins filled in) */
    double dist;           /* harmonics H2..H6 inside the range, V^2 */
    double snr, sinad, thd, sfdr;   /* dB (sfdr: carrier over the largest spur) */
    double f_spur;
    double enob;           /* (SINAD - 1.76) / 6.02 at this input level */
    double floor_psd;      /* V^2 / Hz */
} spm_noise_t;
int  spm_noise(const spm_t *s, double f_sig, spm_noise_t *r);

typedef struct {
    double f1, f2, p1, p2;             /* the tones */
    double f3l, f3h, p3l, p3h;         /* 2f1 - f2, 2f2 - f1 */
    double f2d, f2s, p2d, p2s;         /* f2 - f1, f1 + f2 (p < 0: outside the range) */
    double imd3_dbc, imd2_dbc;         /* the worse product against the mean tone level */
    double oip3_v2;                    /* tone power * (tone / IM3)^(1/2), V^2 */
} spm_imd_t;
int  spm_imd(const spm_t *s, double f1, double f2, spm_imd_t *r);

/* single-sideband noise L(f) at offsets (Hz) from a carrier at fc, dBc/Hz:
 * the median of the bins around each offset over the carrier's power */
int  spm_phase_noise(const spm_t *s, double fc, const double *offs, int n, double *dbc_hz);

/* ---------------------------------------------------------------- units */
enum { SU_DBM, SU_DBV, SU_DBMV, SU_DBUV, SU_DBFS, SU_VRMS, SU_WATT, SU_N };
extern const char *const SU_NAMES[SU_N];       /* "dBm", "dBV", ... */
/* a power (V^2 rms) in a unit: r_ref ohms for dBm / W, v2_fs the power of a
 * full-scale sine for dBFS. Logarithmic units below 1e-30 V^2 give -300. */
double spu_from_v2(int unit, double v2, double r_ref, double v2_fs);
double spu_to_v2(int unit, double val, double r_ref, double v2_fs);
/* a level of that unit as text: "-12.34 dBm" (dec decimals), "70.71 mVrms";
 * per_hz: a density, "-120.00 dBm/Hz", "1.2 uV/rtHz" (the root of V^2/Hz) */
const char *spu_text(char *b, size_t n, int unit, double level, int dec, int per_hz);
static inline int spu_is_log(int unit) { return unit != SU_VRMS && unit != SU_WATT; }

/* ---------------------------------------------------------------- alias / spur classes */
enum {
    SPC_SIGNAL,            /* the same frequency at both sample rates: in-band signal */
    SPC_PROBABLE,          /* seen once; nothing suggests an alias */
    SPC_ALIAS,             /* moves with the sample rate as an alias of f_true would */
    SPC_ALIAS_POSSIBLE,    /* moved, but no consistent true frequency was found */
    SPC_HARMONIC,          /* at k times (or the alias of k times) a stronger peak */
    SPC_INTERLEAVE,        /* at fs/2 - f or fs/4 +- f of a stronger peak */
    SPC_INTERNAL,          /* in the user's internal spur map */
    SPC_N
};
extern const char *const SPC_NAMES[SPC_N];
enum { SPF_CLIPPED = 1, SPF_UNCAL = 2, SPF_EXTENDED = 4 };    /* flags on top of a class */

typedef struct {
    double f, p;           /* as measured at fs_a */
    int cls, flags;
    double f_true;         /* SPC_ALIAS: the input frequency both captures agree on */
    int harm;              /* SPC_HARMONIC: k */
} spm_class_t;

typedef struct {
    double fs_a, fs_b;     /* the two sample rates (fs_b <= 0: one capture only) */
    double tol;            /* frequency tolerance, Hz */
    double level_tol_db;   /* an alias keeps its level within this */
    double f_limit;        /* candidates for f_true up to here (Hz) */
    double f_nominal;      /* the model's nominal bandwidth: above it SPF_EXTENDED */
    double f_cal;          /* the calibrated range's top (0: none): above it SPF_UNCAL */
    int clipped;           /* either capture clipped */
    const double *spur_map; int n_spur;   /* internal spurs (Hz) */
} spm_ccfg_t;

/* classify peaks a[] (seen at fs_a) using peaks b[] (fs_b) */
void spm_classify(const spm_ccfg_t *c, const spm_peak_t *a, int na, const spm_peak_t *b, int nb, spm_class_t *out);
/* where a real input at f appears when sampled at fs */
double spm_fold(double f, double fs);
