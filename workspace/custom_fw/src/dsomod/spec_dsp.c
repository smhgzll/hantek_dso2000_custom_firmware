/* spec_dsp.c - spectra from samples (spec_dsp.h). Pure C; tests/spectrum
 * checks it against NumPy and SciPy on a PC. */
#include "spec_dsp.h"
#include "ddc.h"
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
    free(s->wpad); free(s->xbuf); free(s->out); free(s->work); free(s->droop);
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

/* ---------------------------------------------------------------- long records */
void spd_mix_table(int16_t *tab)
{
    for (int i = 0; i < DDC_TAB; i++) {
        double a = 2 * M_PI * i / DDC_TAB;
        tab[2 * i] = (int16_t)lrint(16384 * cos(a));
        tab[2 * i + 1] = (int16_t)lrint(16384 * sin(a));
    }
}

/* an offset at the input is a tone at -step: its phase goes on by step times
 * the decimation from pair to pair, a whole number of table entries */
static void iq_offset(int32_t *z, int cnt, uint32_t by, const int16_t *tab)
{
    int64_t si = 0, sq = 0;
    uint32_t k = 0;
    for (int i = 0; i < cnt; i++, k = (k + by) & (DDC_TAB - 1)) {
        int64_t co = tab[2 * k], sn = tab[2 * k + 1], a = z[2 * i], b = z[2 * i + 1];
        si += (a * co - b * sn) >> 14;                   /* times e^(+j k) */
        sq += (a * sn + b * co) >> 14;
    }
    si /= cnt; sq /= cnt;
    k = 0;
    for (int i = 0; i < cnt; i++, k = (k + by) & (DDC_TAB - 1)) {
        int64_t co = tab[2 * k], sn = tab[2 * k + 1];
        z[2 * i] -= (int32_t)((si * co + sq * sn) >> 14);
        z[2 * i + 1] -= (int32_t)((sq * co - si * sn) >> 14);
    }
}

/* 1 / |H|^2 of the three CICs at every bin, lowest frequency first. The same
 * for every spectrum, and two sines a bin take longer than the FFT on a CPU
 * without an FPU: calculated once, every 32nd bin, straight lines between
 * (0.001 dB) */
static int droop_make(spd_t *s, int D)
{
    int n = s->n, st = n >= 2048 ? 32 : 1;
    if (s->droop && s->droop_D == D) return 0;
    if (!s->droop && !(s->droop = malloc((size_t)n * sizeof *s->droop))) return -1;
    double a = 0;
    for (int k = 0; k <= n / 2; k += st) {                  /* (the two halves are alike) */
        double x = M_PI * ((double)k / n - 0.5), h = 1;
        if (D > 1 && x != 0) {
            h = sin(x) / (D * sin(x / D));
            if (h < 0.7) h = 0.7;                           /* (the outer part is never shown) */
        }
        h *= h * h;
        h = 1 / (h * h);
        for (int i = k ? 1 : st; i <= st; i++) {
            int b = k - st + i;
            s->droop[b] = (float)(k ? a + (h - a) * i / st : h);
            if (b) s->droop[n - b] = s->droop[b];
        }
        a = h;
    }
    s->droop_D = D;
    return 0;
}

int spd_iq(spd_t *s, const spd_cfg_t *c, const int32_t *iq, int cnt, int m, int d2, uint32_t step,
           const int16_t *tab, float *P, spd_info_t *info)
{
    int n = s->n, seg = s->seg, D = m * d2;
    if (!s->cplx || cnt - DDC_SETTLE < seg || D < 1 || droop_make(s, D)) return 0;
    int32_t *z = s->work;
    memcpy(z, iq + 2 * DDC_SETTLE, (size_t)seg * 2 * sizeof *z);
    memset(z + 2 * seg, 0, (size_t)(n - seg) * 2 * sizeof *z);
    /* only where 0 Hz is in the band */
    if (c->dc && (uint64_t)step * 2 * (uint32_t)D < DDC_TAB) iq_offset(z, seg, step * (uint32_t)D & (DDC_TAB - 1), tab);
    for (int j = 0; j < seg; j++) {
        int64_t w = s->wpad[j];
        z[2 * j] = (int32_t)(z[2 * j] * w >> 15);
        z[2 * j + 1] = (int32_t)(z[2 * j + 1] * w >> 15);
    }
    int e = normalize(z, 2 * n);
    sfft_cfft_full(&s->fft, z, &e);
    double fs_out = c->fs / D, g = 16384.0 * ldexp((double)D * D * D, -ddc_shift(m, d2));
    /* a sine of A samples is A / 2 in the band */
    double base = 2.0 * c->vpc * c->vpc / (s->s1 * s->s1) / (g * g), sc = ldexp(base, 2 * e);
    float scf = (float)sc;
    for (int k = 0; k < n; k++) {
        int b = (k + n / 2) & (n - 1);                   /* the lowest frequency first */
        int64_t r = z[2 * b], i = z[2 * b + 1];
        P[k] = (float)(uint64_t)(r * r + i * i) * scf * s->droop[k];
    }
    if (info) {
        fill_info(s, c, fs_out, 1, info);
        info->clipped = 0;
        info->bins = n;
        info->f0 = step * c->fs / DDC_TAB - fs_out / 2;
    }
    return 1;
}

double spd_rate(int depth, double tdiv, int nch)
{
    double max = depth > 40000 ? 250e6 : 1e9;
    if (nch > 1) max /= 2;
    double fs = depth / (16 * tdiv);
    if (fs >= max * 0.999) return max;
    if (fs > 251e6) return 500e6;
    /* a whole divider of 250 MHz; 8M points at 5 ms/div would need 2.5: the scope takes 5 (seen on a real one) */
    double k = 250e6 / fs;
    return 250e6 / lrint(fabs(k - rint(k)) > 0.01 * k ? 2 * k : k);
}

/* what a depth and a time base give for the range; 0: the rate is under over
 * times its top (the highest rate there is always does) */
static int record_of(const spd_want_t *w, int depth, double tdiv, double over, spd_rec_t *r)
{
    double fs = spd_rate(depth, tdiv, w->nch), rec = depth / fs, t = w->t < rec ? w->t : rec;
    if (fs < over * w->f_hi && fs < 0.99e9 / (w->nch > 1 ? 2 : 1)) return 0;
    r->depth = depth; r->tdiv = tdiv; r->fs = fs;
    /* as many pairs as hold the band with room to spare (ddc.h) */
    double span = w->f_hi - w->f_lo, use = t * fs < depth - 8 ? t * fs : depth - 8;
    int pairs = 8192, D = (int)(use / (pairs + DDC_SETTLE));
    if (D > 1 && span * DDC_OVER > fs / D) {
        int most = (int)(fs / (span * DDC_OVER));
        pairs = 16384;
        D = (int)(use / (pairs + DDC_SETTLE));
        if (D > most) D = most;
    }
    D = D > 1 ? ddc_split(D, &r->m, &r->d2) : 1;
    if (D < 2) {                                         /* the samples themselves */
        r->m = r->d2 = 1;
        r->step = 0;
        r->n = depth < 16384 ? depth & ~7 : 16384;
        r->seg = t * fs < r->n ? (int)(t * fs) : r->n;
        r->t = r->seg / fs;
        return 1;
    }
    r->n = (pairs + DDC_SETTLE) * D + 8;                 /* (pdeep.c reads whole words) */
    r->step = (uint32_t)lrint((w->f_lo + w->f_hi) / 2 / fs * DDC_TAB);
    r->seg = pairs;
    r->t = pairs * (double)D / fs;
    return 1;
}

int spd_plan_record(const spd_want_t *w, spd_rec_t *r)
{
    static const int DEPTH[] = { 40000, 400000, 4000000 };
    static const double STEP[] = { 5, 2, 1 };
    const double cheap = 530000;                         /* samples read in half a second */
    spd_rec_t now, best, x;
    int have = w->depth > 0 && w->tdiv > 0 && w->tdiv < 0.09 && record_of(w, w->depth, w->tdiv, w->fixed ? 0 : 1.999, &now), any = 0;
    if (w->fixed) {
        if (have) *r = now;
        return have ? 0 : -1;
    }
    for (int d = 0; d < 3; d++) {
        double last = 0;
        for (int e = -2; e >= -9; e--)
            for (int i = 0; i < 3; i++) {
                double td = STEP[i] * pow(10, e);
                if (td > 0.06 || !record_of(w, DEPTH[d], td, 2.05, &x) || x.fs == last) continue;
                last = x.fs;                             /* (faster time bases repeat the highest rate) */
                double c = (double)x.n * w->nread, b = any ? (double)best.n * w->nread : 0;
                int better = !any || x.t > 1.15 * best.t ||
                             (x.t > 0.87 * best.t && (b > cheap ? c < 0.9 * b : c <= cheap && x.fs > 1.1 * best.fs));
                if (better) best = x;
                any = 1;
            }
    }
    if (!any && !have) return -1;
    /* a change of the scope's settings costs half a second: only for a reason
     * (a much lower rate is one: what lies above half of it folds down into
     * the view) */
    if (have && (!any || (now.t > 0.6 * best.t && (double)now.n * w->nread <= 4 * cheap && now.fs >= 0.45 * best.fs))) best = now;
    *r = best;
    return 0;
}
