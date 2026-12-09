/* spec_dsp.c - spectra from samples (spec_dsp.h). Pure C; tests/spectrum
 * checks it against NumPy and SciPy on a PC. */
#include "spec_dsp.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

size_t spd_bytes(int n, int cplx)
{
    /* plan twiddles n/2 complex, window + samples int16, out/work int32 */
    size_t b = (size_t)n * 4 + (size_t)n * 4;
    b += cplx ? (size_t)n * 8 * 2 : (size_t)(n + 2) * 4 + (size_t)n * 4;
    return b;
}

static int init_common(spd_t *s, int n, int seg, int win, double wparam, int cplx)
{
    memset(s, 0, sizeof *s);
    if (seg < 2 || seg > n) return -1;
    if (sfft_init(&s->fft, n)) return -1;
    if (sw_make(&s->w, win, seg, wparam)) { sfft_free(&s->fft); return -1; }
    s->n = n; s->seg = seg; s->win = win; s->wparam = s->w.param; s->cplx = cplx;
    s->wpad = calloc((size_t)n, sizeof *s->wpad);
    s->xbuf = calloc((size_t)n, sizeof *s->xbuf);
    s->out = malloc((size_t)(cplx ? 2 * n : n + 2) * sizeof *s->out);
    s->work = malloc((size_t)(cplx ? 2 * n : n) * sizeof *s->work);
    if (!s->wpad || !s->xbuf || !s->out || !s->work) { spd_free(s); return -1; }
    memcpy(s->wpad, s->w.w, (size_t)seg * sizeof *s->wpad);
    s->s1 = s->w.sum; s->s2 = s->w.sum2;
    return 0;
}

int spd_init(spd_t *s, int n, int seg, int win, double wparam)
{
    return init_common(s, n, seg, win, wparam, 0);
}

int spd_init_complex(spd_t *s, int n, int seg, int win, double wparam)
{
    return init_common(s, n, seg, win, wparam, 1);
}

void spd_free(spd_t *s)
{
    sfft_free(&s->fft);
    sw_free(&s->w);
    free(s->wpad); free(s->xbuf); free(s->out); free(s->work);
    memset(s, 0, sizeof *s);
}

static int count_clip(const int16_t *x, int n, const spd_cfg_t *c)
{
    if (c->clip_lo >= c->clip_hi) return 0;
    int k = 0;
    for (int i = 0; i < n; i++) k += x[i] <= c->clip_lo || x[i] >= c->clip_hi;
    return k;
}

static void fill_info(const spd_t *s, const spd_cfg_t *c, double fs, int segs, spd_info_t *info)
{
    if (!info) return;
    info->segs = segs;
    info->df = fs / s->n;
    info->enbw_bins = s->n * s->s2 / (s->s1 * s->s1);
    info->rbw = fs * s->s2 / (s->s1 * s->s1);
    info->t_used = s->seg / fs;
    info->fs_used = fs;
    (void)c;
}

/* |out[k]|^2 * scale added to P[k] (bins 0 .. nb - 1); edge bins (DC and
 * Nyquist of a real FFT) get half */
static void add_power(const int32_t *out, int nb, double scale, int real, float *P)
{
    float sc = (float)scale, sh = (float)(scale / 2);
    for (int k = 0; k < nb; k++) {
        int64_t r = out[2 * k], i = out[2 * k + 1];
        float v = (float)(uint64_t)(r * r + i * i);
        P[k] += v * ((real && (k == 0 || k == nb - 1)) ? sh : sc);
    }
}

int spd_power(spd_t *s, const spd_cfg_t *c, const int16_t *x, int len, float *P, spd_info_t *info)
{
    int n = s->n, seg = s->seg, nb = n / 2 + 1;
    if (len < seg || s->cplx) return 0;
    int ov = c->overlap < 0 ? 0 : c->overlap > 90 ? 90 : c->overlap;
    int hop = seg - seg * ov / 100;
    if (hop < 1) hop = 1;
    int avail = 1 + (len - seg) / hop, K = c->max_seg < 1 ? 1 : c->max_seg;
    if (K > avail) K = avail;
    memset(P, 0, (size_t)nb * sizeof *P);
    double v2 = c->vpc * c->vpc, base = 2.0 * v2 / (s->s1 * s->s1) / K;
    for (int g = 0; g < K; g++) {
        memcpy(s->xbuf, x + (size_t)g * hop, (size_t)seg * sizeof *x);
        if (c->dc) sfft_detrend(s->xbuf, seg, c->dc);
        int e;
        sfft_rfft(&s->fft, s->xbuf, s->wpad, s->out, s->work, &e);
        add_power(s->out, nb, ldexp(base, 2 * e), 1, P);
    }
    int used = (K - 1) * hop + seg;
    if (info) {
        fill_info(s, c, c->fs, K, info);
        info->clipped = count_clip(x, used, c);
        info->bins = nb;
        info->f0 = 0;
    }
    return K;
}

/* the largest component of v[0..cnt) to 2^27 .. 2^28; returns the shift
 * applied (positive: values were divided by 2^shift) */
static int normalize(int32_t *v, int cnt)
{
    uint32_t o = 0;
    for (int i = 0; i < cnt; i++) o |= (uint32_t)(v[i] < 0 ? -(int64_t)v[i] : v[i]);
    if (!o) return 0;
    int b = sfft_ilog2(o), sh = b - 27;
    if (sh > 0) {
        int32_t r = 1 << (sh - 1);
        for (int i = 0; i < cnt; i++) v[i] = (v[i] + r) >> sh;
    } else if (sh < 0) {
        for (int i = 0; i < cnt; i++) v[i] = (int32_t)((uint32_t)v[i] << -sh);
    }
    return sh;
}

double spd_zoom_valid(const sddc_t *dd)
{
    double edge = dd->cutoff - 2.75 / dd->taps;       /* half the transition below the -6 dB point */
    double v = 2 * edge * dd->decim;
    return v < 0 ? 0 : v > 1 ? 1 : v;
}

int spd_zoom(spd_t *s, const sddc_t *dd, const spd_cfg_t *c, const int16_t *x, int len, double fc,
             float *P, spd_info_t *info)
{
    int n = s->n, seg = s->seg;
    if (!s->cplx || len < dd->taps) return 0;
    int nout = (len - dd->taps) / dd->decim + 1;
    if (nout < seg) return 0;
    int32_t *iq = malloc((size_t)nout * 8);
    if (!iq) return 0;
    nout = sddc_run(dd, x, len, fc / c->fs, iq, nout);
    if (c->dc) {                                      /* the mean of I and Q: a residue at fc */
        int64_t si = 0, sq = 0;
        for (int i = 0; i < nout; i++) { si += iq[2 * i]; sq += iq[2 * i + 1]; }
        int32_t mi = (int32_t)(si / nout), mq = (int32_t)(sq / nout);
        for (int i = 0; i < nout; i++) { iq[2 * i] -= mi; iq[2 * i + 1] -= mq; }
    }
    int ov = c->overlap < 0 ? 0 : c->overlap > 90 ? 90 : c->overlap;
    int hop = seg - seg * ov / 100;
    if (hop < 1) hop = 1;
    int avail = 1 + (nout - seg) / hop, K = c->max_seg < 1 ? 1 : c->max_seg;
    if (K > avail) K = avail;
    double fs_out = c->fs / dd->decim;
    /* the mixer's sine table peaks at 32767, not 32768 */
    double v2 = c->vpc * c->vpc * (32768.0 / 32767.0) * (32768.0 / 32767.0);
    double base = 2.0 * v2 / (s->s1 * s->s1) / K;
    float *tmp = calloc((size_t)n, sizeof *tmp);
    if (!tmp) { free(iq); return 0; }
    int32_t *z = s->work;
    for (int g = 0; g < K; g++) {
        const int32_t *src = iq + (size_t)2 * g * hop;
        /* |iq| < 2^15 (int16 input, unit DC gain): times Q15 fits int32;
         * any larger value (filter overshoot) is clamped */
        for (int j = 0; j < n; j++) {
            if (j >= seg) { z[2 * j] = z[2 * j + 1] = 0; continue; }
            int32_t a = src[2 * j], b = src[2 * j + 1], w = s->wpad[j];
            if (a > 65535) a = 65535;
            if (a < -65535) a = -65535;
            if (b > 65535) b = 65535;
            if (b < -65535) b = -65535;
            z[2 * j] = a * w; z[2 * j + 1] = b * w;
        }
        int e = -15 + normalize(z, 2 * n);
        sfft_cfft_full(&s->fft, z, &e);
        float sc = (float)ldexp(base, 2 * e);
        for (int k = 0; k < n; k++) {
            int64_t r = z[2 * k], i = z[2 * k + 1];
            tmp[(k + n / 2) & (n - 1)] += (float)(uint64_t)(r * r + i * i) * sc;   /* fftshift */
        }
    }
    memcpy(P, tmp, (size_t)n * sizeof *P);
    free(tmp);
    free(iq);
    if (info) {
        fill_info(s, c, fs_out, K, info);
        info->clipped = count_clip(x, len, c);
        info->bins = n;
        info->f0 = fc - fs_out / 2;
    }
    return K;
}

int spd_stft(spd_t *s, const spd_cfg_t *c, const int16_t *x, int len, int hop, float *rows, int max_rows,
             spd_info_t *info)
{
    int n = s->n, seg = s->seg, nb = n / 2 + 1, r = 0;
    if (hop < 1 || s->cplx) return 0;
    double v2 = c->vpc * c->vpc, base = 2.0 * v2 / (s->s1 * s->s1);
    for (int off = 0; off + seg <= len && r < max_rows; off += hop, r++) {
        float *P = rows + (size_t)r * nb;
        memset(P, 0, (size_t)nb * sizeof *P);
        memcpy(s->xbuf, x + off, (size_t)seg * sizeof *x);
        if (c->dc) sfft_detrend(s->xbuf, seg, c->dc);
        int e;
        sfft_rfft(&s->fft, s->xbuf, s->wpad, s->out, s->work, &e);
        add_power(s->out, nb, ldexp(base, 2 * e), 1, P);
    }
    if (info) {
        fill_info(s, c, c->fs, 1, info);
        info->clipped = count_clip(x, len, c);
        info->bins = nb;
        info->f0 = 0;
    }
    return r;
}

int spd_zerospan(const int16_t *x, int len, double fs, double vpc, double fc, double rbw,
                 float *env, int max, double *dt)
{
    if (!(rbw > 0) || !(fs > 0) || len < 16) return 0;
    double cut = rbw / 2 / fs;                        /* the I/Q low-pass: +-rbw/2 around fc */
    if (cut >= 0.49) cut = 0.49;
    int taps = (int)(11.0 / cut);                    /* Blackman: transition 5.5 / taps = cut / 2 */
    if (taps < 15) taps = 15;
    if (taps > len / 2) return 0;
    int D = (int)(fs / (4 * rbw));                   /* an output rate of at least 4 rbw */
    if (D < 1) D = 1;
    sddc_t dd;
    if (sddc_init(&dd, D, taps, cut)) return 0;
    int nout = (len - dd.taps) / D + 1;
    if (nout > max) nout = max;
    int32_t *iq = malloc((size_t)nout * 8);
    if (!iq) { sddc_free(&dd); return 0; }
    nout = sddc_run(&dd, x, len, fc / fs, iq, nout);
    double g = 2.0 * vpc * vpc * (32768.0 / 32767.0) * (32768.0 / 32767.0);
    for (int i = 0; i < nout; i++) {
        double a = iq[2 * i], b = iq[2 * i + 1];
        env[i] = (float)((a * a + b * b) * g);
    }
    free(iq);
    sddc_free(&dd);
    if (dt) *dt = D / fs;
    return nout;
}

double spd_counter(const int16_t *x, int n, double fs, double f, double *unc)
{
    swin_t w;
    if (n < 16 || sw_make(&w, SW_BH4, n, 0)) { if (unc) *unc = fs / (n > 0 ? n : 1); return f; }
    double bin = 1.0 / n, re, im;
    #define MAG(ff) (sfft_dft_at(x, w.w, n, (ff) / fs, &re, &im), re * re + im * im)
    double a = f / fs - bin, b = f / fs + bin;
    /* golden section on |X|^2 over +-1 bin */
    double gr = 0.6180339887, c1 = b - (b - a) * gr, c2 = a + (b - a) * gr;
    double m1 = MAG(c1 * fs), m2 = MAG(c2 * fs);
    for (int it = 0; it < 40 && (b - a) > 1e-4 * bin; it++) {
        if (m1 > m2) { b = c2; c2 = c1; m2 = m1; c1 = b - (b - a) * gr; m1 = MAG(c1 * fs); }
        else { a = c1; c1 = c2; m1 = m2; c2 = a + (b - a) * gr; m2 = MAG(c2 * fs); }
    }
    double fr = (a + b) / 2, pk = MAG(fr * fs);
    #undef MAG
    /* SNR: the tone's power against everything else in the record */
    double mean = 0, tot = 0;
    for (int i = 0; i < n; i++) mean += x[i];
    mean /= n;
    for (int i = 0; i < n; i++) tot += (x[i] - mean) * (x[i] - mean);
    tot /= n;
    double sig = 2 * pk / (w.sum * w.sum), noise = tot - sig;
    if (noise < tot * 1e-9) noise = tot * 1e-9;
    double snr = sig / noise;                        /* (A^2 / 2) / sigma^2 */
    /* Cramer-Rao: var(omega) >= 12 / (SNR N (N^2 - 1)) with SNR = A^2 / (2 sigma^2);
     * the window costs about its ENBW */
    double so = sqrt(12.0 / (snr * n * ((double)n * n - 1)) * w.enbw);
    double s_hz = so * fs / (2 * M_PI), floor_hz = 1e-3 * fs / n;
    if (unc) *unc = s_hz > floor_hz ? s_hz : floor_hz;
    sw_free(&w);
    return fr * fs;
}
