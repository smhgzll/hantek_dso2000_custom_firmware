/* spec_dsp.h - spectra from samples: Welch averaging, zoom FFT, STFT rows,
 * zero span envelopes and a frequency counter, on top of sfft.c. Pure C
 * (no phoenix or dsomod dependencies): tests/spectrum runs it on a PC.
 *
 * Scale of every spectrum here: power per bin in volts rms squared, such
 * that a sine of peak amplitude A volts that sits on a bin centre reads
 * A^2 / 2 in that bin (an "amplitude-correct" spectrum). Noise spreads over
 * the window's ENBW: a band's power is the sum of its bins / ENBW (bins),
 * and the density is a bin / (ENBW * df). docs/FFT_ENGINE.md.
 */
#pragma once
#include "sfft.h"

typedef struct {
    int n;                 /* FFT length (power of two) */
    int seg;               /* samples per segment, <= n (n - seg zeros padded) */
    int win;               /* SW_* */
    double wparam;
    sfft_t fft;
    swin_t w;              /* the window over seg samples (metrics on demand) */
    int16_t *wpad;         /* n coefficients: w, then zeros */
    int16_t *xbuf;         /* n samples */
    int32_t *out, *work;   /* n + 2, n (complex plans: 2n each) */
    int cplx;              /* a complex (zoom) plan */
    float *droop;          /* spd_iq(): what the CICs of droop_D lost at a bin, made good (n values) */
    int droop_D;
    double s1, s2;         /* sum w, sum w^2 over seg (w as 0..1) */
} spd_t;

typedef struct {
    double fs;             /* sample rate, Hz */
    double vpc;            /* volts at the input per sample unit (probe included) */
    int overlap;           /* Welch overlap, percent (0 .. 90) */
    int max_seg;           /* Welch: average at most this many segments (>= 1) */
    int dc;                /* 0: as is, 1: mean removed, 2: line removed (per segment) */
    int clip_lo, clip_hi;  /* samples <= clip_lo or >= clip_hi count as clipped */
} spd_cfg_t;

typedef struct {
    int segs;              /* segments averaged */
    int clipped;           /* clipped samples in what was used */
    int bins;              /* bins written */
    double df;             /* bin spacing, Hz (fs / n, or fs_out / n for zoom) */
    double f0;             /* frequency of bin 0, Hz */
    double enbw_bins;      /* the window's ENBW in bins of this FFT */
    double rbw;            /* resolution bandwidth = ENBW in Hz (fs sum w^2 / (sum w)^2) */
    double t_used;         /* seconds of signal one segment spans */
    double fs_used;        /* the rate the FFT ran at (fs, or fs / D for zoom) */
} spd_info_t;

int  spd_init(spd_t *s, int n, int seg, int win, double wparam);   /* 0 ok */
int  spd_init_complex(spd_t *s, int n, int seg, int win, double wparam);
void spd_free(spd_t *s);
size_t spd_bytes(int n, int complex_plan);

/* Welch power spectrum of x[0..len): segments of s->seg samples, hop by
 * (100 - overlap) %, at most max_seg of them, power averaged. P gets
 * n / 2 + 1 bins (bin k at k fs / n); with seg < n the FFT interpolates
 * between bins (zero padding: finer bin spacing, the same RBW; info->rbw
 * says so). Returns segments used (0: len < seg, nothing done). */
int  spd_power(spd_t *s, const spd_cfg_t *c, const int16_t *x, int len, float *P, spd_info_t *info);

/* zoom FFT: mix down by fc, low-pass (dd) and decimate, then a complex FFT
 * of n points (s from spd_init_complex). P gets n bins from fc - fs_out / 2
 * up (fs_out = fs / D), the scale as above. The outer 10 % at each end is
 * the low-pass's transition band: info->bins is n, and the caller shows
 * only the inner part (spd_zoom_valid). Returns segments used. */
int  spd_zoom(spd_t *s, const sddc_t *dd, const spd_cfg_t *c, const int16_t *x, int len, double fc,
              float *P, spd_info_t *info);
double spd_zoom_valid(const sddc_t *dd);    /* the usable fraction of fs_out, centred */

/* one spectrum per hop (no averaging) for a spectrogram: rows of n/2 + 1
 * bins, at most max_rows; returns rows written */
int  spd_stft(spd_t *s, const spd_cfg_t *c, const int16_t *x, int len, int hop, float *rows, int max_rows,
              spd_info_t *info);

/* zero span: the power in a band (rbw wide, Hz, centred on fc) against time.
 * env gets mean-square volts (rms^2) per output sample at fs / decim;
 * returns the count (at most max). *dt = the output's sample period. */
int  spd_zerospan(const int16_t *x, int len, double fs, double vpc, double fc, double rbw,
                  float *env, int max, double *dt);

/* frequency counter on samples: refines a peak near f_guess (Hz) by
 * maximising |DFT(f)| (Blackman-Harris window) to 1e-4 bin; *unc gets a
 * 1-sigma estimate from the record's SNR (Cramer-Rao bound, at least
 * 1e-3 bin). The answer is only as good as the sample clock (docs). */
double spd_counter(const int16_t *x, int n, double fs, double f_guess, double *unc);

/* ---------------------------------------------------------------- long records (ddc.h, pdeep.c) */
/* the power spectrum of the I/Q pairs a record was brought down to: iq holds
 * cnt pairs (ddc.h's first DDC_SETTLE are skipped), taken at fs with the
 * factors m, d2 and the mixer at step (fs / 4096). One segment of s->seg
 * pairs; P gets s->n bins, info->f0 is the first one's frequency. What the
 * decimation takes from the edges is given back. tab: the mixer's table (an
 * offset at the input is taken out with it when c->dc is set) */
int  spd_iq(spd_t *s, const spd_cfg_t *c, const int32_t *iq, int cnt, int m, int d2, uint32_t step,
            const int16_t *tab, float *P, spd_info_t *info);
void spd_mix_table(int16_t *tab);           /* ddc.h's, DDC_TAB pairs */

/* which record shows f_lo..f_hi with a given length of time: the memory
 * depth, the time base, how many samples of it and what to do with them */
typedef struct {
    double f_lo, f_hi;                      /* the range wanted */
    double t;                               /* seconds of signal wanted (the RBW is the window's ENBW / t) */
    int nch;                                /* channels the scope has on (1, 2): they share the rate */
    int nread;                              /* channels read */
    int depth;                              /* what the scope is set to now */
    double tdiv;
    int fixed;                              /* 1: those stay */
} spd_want_t;
typedef struct {
    int depth;                              /* points */
    double tdiv;                            /* s/div */
    double fs;                              /* the rate that gives */
    int n;                                  /* samples of a channel */
    int m, d2;                              /* 1, 1: the samples themselves */
    uint32_t step;                          /* the band's middle, fs / 4096 */
    int seg;                                /* pairs (or samples) that go into the spectrum */
    double t;                               /* seconds they span */
} spd_rec_t;
/* the sample rate phoenix takes for a depth and a time base */
double spd_rate(int depth, double tdiv, int nch);
/* 0 = r is set; -1 = no setting of the scope reaches f_hi */
int  spd_plan_record(const spd_want_t *w, spd_rec_t *r);
