/* sfft.c - dsomod's fixed-point spectrum engine. Formats and rules: sfft.h;
 * how it works and what it costs: docs/FFT_ENGINE.md.
 *
 * Own code (no third-party FFT): a radix-2 decimation-in-time complex FFT
 * with Q30 twiddles and block floating point, the usual split that turns an
 * n/2-point complex FFT into an n-point real one, and SciPy-compatible
 * windows. Checked against NumPy and SciPy by tests/spectrum.
 */
#include "sfft.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* ---------------------------------------------------------------- helpers */
int sfft_ilog2(uint32_t v)
{
    return v ? 31 - __builtin_clz(v) : -1;
}

int sfft_pow2_floor(int v)
{
    if (v < SFFT_MIN_N) return SFFT_MIN_N;
    return 1 << sfft_ilog2((uint32_t)v);
}

static inline uint32_t uabs32(int32_t v) { return v < 0 ? (uint32_t)-(int64_t)v : (uint32_t)v; }

/* (a * b) >> 30, rounded; b is a Q30 twiddle (|b| <= 2^30) */
static inline int32_t mq30(int32_t a, int32_t b)
{
    return (int32_t)(((int64_t)a * b + (1 << 29)) >> 30);
}

/* ---------------------------------------------------------------- plan */
size_t sfft_bytes(int n)
{
    /* twiddles n/2 complex Q30 + work n int32 + output n+2 int32 */
    return (size_t)n * 4 + (size_t)n * 4 + (size_t)(n + 2) * 4;
}

int sfft_init(sfft_t *p, int n)
{
    memset(p, 0, sizeof *p);
    if (!sfft_is_pow2(n) || n < SFFT_MIN_N || n > SFFT_MAX_N) return -1;
    p->n = n;
    p->m = n / 2;
    p->log2m = sfft_ilog2((uint32_t)p->m);
    p->tw = malloc((size_t)n * sizeof *p->tw);          /* n/2 complex */
    if (!p->tw) return -1;
    /* e^(-2 pi i k / n), k = 0 .. n/2 - 1, from one octant (cos and sin of
     * 2 pi k / n for k <= n/8): fewer libm calls on a CPU without an FPU */
    int q = n / 4, o = n / 8;
    double *c = malloc((size_t)(q + 1) * sizeof *c), *s = malloc((size_t)(q + 1) * sizeof *s);
    if (!c || !s) { free(c); free(s); free(p->tw); p->tw = NULL; return -1; }
    for (int k = 0; k <= o; k++) {
        double a = 2 * M_PI * k / n;
        c[k] = cos(a); s[k] = sin(a);
    }
    for (int k = o + 1; k <= q; k++) { c[k] = s[q - k]; s[k] = c[q - k]; }
    for (int k = 0; k < p->m; k++) {
        double cr, si;
        if (k <= q) { cr = c[k]; si = s[k]; }
        else { cr = -s[k - q]; si = c[k - q]; }            /* angle = pi/2 + (k - q) step */
        p->tw[2 * k] = (int32_t)llround(cr * 1073741824.0);
        p->tw[2 * k + 1] = (int32_t)llround(-si * 1073741824.0);
    }
    free(c); free(s);
    return 0;
}

void sfft_free(sfft_t *p)
{
    free(p->tw);
    memset(p, 0, sizeof *p);
}

/* ---------------------------------------------------------------- complex FFT */
static void bitrev(int32_t *z, int m)
{
    for (int i = 1, j = 0; i < m; i++) {
        int bit = m >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) {
            int32_t t = z[2 * i]; z[2 * i] = z[2 * j]; z[2 * j] = t;
            t = z[2 * i + 1]; z[2 * i + 1] = z[2 * j + 1]; z[2 * j + 1] = t;
        }
    }
}

static uint32_t or_abs(const int32_t *z, int cnt)
{
    uint32_t o = 0;
    for (int i = 0; i < cnt; i++) o |= uabs32(z[i]);
    return o;
}

/* shift every value by s (> 0: right, rounded; < 0: left) */
static void rescale(int32_t *z, int cnt, int s)
{
    if (s > 0) {
        int32_t r = 1 << (s - 1);
        for (int i = 0; i < cnt; i++) z[i] = (z[i] + r) >> s;
    } else if (s < 0) {
        for (int i = 0; i < cnt; i++) z[i] = (int32_t)((uint32_t)z[i] << -s);
    }
}

/* Block floating point: before a stage, every component must be below
 * 2^29, so that a + w b (at most 1 + sqrt 2 times the largest component)
 * stays inside int32. A stage that would come too close is done on halved
 * inputs (rounded) and the exponent goes up by one. */
#define BFP_LIMIT (1u << 29)

/* radix-2 DIT on size complex values; twiddle for butterfly k of a stage
 * of length len: tw[k * circle / len] (circle = the table's full turn) */
static void cfft_core(int32_t *z, int size, const int32_t *tw, int circle, int *exp)
{
    bitrev(z, size);
    uint32_t mx = or_abs(z, 2 * size);
    for (int len = 2; len <= size; len <<= 1) {
        int half = len >> 1, step = circle / len;
        int sh = mx >= BFP_LIMIT;
        uint32_t nmx = 0;
        for (int i = 0; i < size; i += len) {
            int32_t *a = z + 2 * i, *b = z + 2 * (i + half);
            for (int k = 0; k < half; k++) {
                int32_t ar = a[2 * k], ai = a[2 * k + 1], br = b[2 * k], bi = b[2 * k + 1];
                if (sh) { ar = (ar + 1) >> 1; ai = (ai + 1) >> 1; br = (br + 1) >> 1; bi = (bi + 1) >> 1; }
                int32_t wr = tw[2 * k * step], wi = tw[2 * k * step + 1];
                int32_t tr, ti;
                if (k == 0) { tr = br; ti = bi; }        /* w = 1 */
                else {
                    tr = (int32_t)(((int64_t)br * wr - (int64_t)bi * wi + (1 << 29)) >> 30);
                    ti = (int32_t)(((int64_t)br * wi + (int64_t)bi * wr + (1 << 29)) >> 30);
                }
                int32_t xr = ar + tr, xi = ai + ti, yr = ar - tr, yi = ai - ti;
                a[2 * k] = xr; a[2 * k + 1] = xi; b[2 * k] = yr; b[2 * k + 1] = yi;
                nmx |= uabs32(xr) | uabs32(xi) | uabs32(yr) | uabs32(yi);
            }
        }
        if (sh) (*exp)++;
        mx = nmx;
    }
}

void sfft_cfft(const sfft_t *p, int32_t *z, int *exp)
{
    cfft_core(z, p->m, p->tw, p->n, exp);
}

void sfft_cfft_full(const sfft_t *p, int32_t *z, int *exp)
{
    /* complex length n: the table has e^(-2 pi i k / n) for k < n/2, which is
     * every twiddle a size-n transform needs */
    cfft_core(z, p->n, p->tw, p->n, exp);
}

/* ---------------------------------------------------------------- real FFT */
void sfft_rfft(const sfft_t *p, const int16_t *x, const int16_t *w, int32_t *out, int32_t *work, int *exp)
{
    int n = p->n, m = p->m;
    /* windowed samples, exact: int16 * Q15 < 2^30; X = sum x w / 32768 */
    int e = w ? -15 : 0;
    if (w) for (int j = 0; j < n; j++) work[j] = (int32_t)x[j] * w[j];
    else for (int j = 0; j < n; j++) work[j] = x[j];
    /* use the headroom: the largest component to 2^27 .. 2^28 */
    uint32_t mx = or_abs(work, n);
    if (mx) {
        int b = sfft_ilog2(mx);              /* mx in [2^b, 2^(b+1)) */
        int s = b - 27;
        rescale(work, n, s);
        e += s;
    }
    /* z[j] = x[2j] + i x[2j+1]: work is already in that order */
    cfft_core(work, m, p->tw, n, &e);
    /* the split needs two more bits: a + conj(b) and w (a - conj(b)) */
    mx = or_abs(work, n);
    int s = 0;
    while ((mx >> s) >= (1u << 28)) s++;
    if (s) { rescale(work, n, s); e += s; }
    /* X'[k] = 2 X[k] = A + W^k B, A = Z[k] + conj(Z[m-k]), B = -i (Z[k] - conj(Z[m-k])) */
    int32_t zr = work[0], zi = work[1];
    out[0] = 2 * (zr + zi); out[1] = 0;
    out[2 * m] = 2 * (zr - zi); out[2 * m + 1] = 0;
    for (int k = 1; k < m; k++) {
        int32_t ar = work[2 * k], ai = work[2 * k + 1];
        int32_t br = work[2 * (m - k)], bi = -work[2 * (m - k) + 1];     /* conj */
        int32_t Ar = ar + br, Ai = ai + bi;
        int32_t Dr = ar - br, Di = ai - bi;
        int32_t Br = Di, Bi = -Dr;                                       /* -i D */
        int32_t wr = p->tw[2 * k], wi = p->tw[2 * k + 1];
        int32_t tr = (int32_t)(((int64_t)Br * wr - (int64_t)Bi * wi + (1 << 29)) >> 30);
        int32_t ti = (int32_t)(((int64_t)Br * wi + (int64_t)Bi * wr + (1 << 29)) >> 30);
        out[2 * k] = Ar + tr;
        out[2 * k + 1] = Ai + ti;
    }
    *exp = e - 1;
}

void sfft_power(const int32_t *out, int nbins, uint64_t *pw)
{
    for (int k = 0; k < nbins; k++) {
        int64_t r = out[2 * k], i = out[2 * k + 1];
        pw[k] = (uint64_t)(r * r) + (uint64_t)(i * i);
    }
}

/* ---------------------------------------------------------------- levels */
static int32_t g_log2_tbl[257];
#ifndef SFFT_CORE       /* (pmath.c takes the FFT and the logarithm only: the rest needs a newer glibc than the scope's) */
static uint32_t g_exp2_tbl[257];
#endif
static int g_lvl_init;

static void lvl_init(void)
{
    if (g_lvl_init) return;
    for (int i = 0; i <= 256; i++) {
#ifdef SFFT_CORE
        g_log2_tbl[i] = (int32_t)lrint(log10(1.0 + i / 256.0) / 0.30102999566398120 * 65536.0);
#else
        g_log2_tbl[i] = (int32_t)lrint(log2(1.0 + i / 256.0) * 65536.0);
        double e = pow(2.0, i / 256.0) * 2147483648.0;          /* Q31, 2^31 .. 2^32 */
        g_exp2_tbl[i] = e >= 4294967295.0 ? 4294967295u : (uint32_t)llround(e);
#endif
    }
    g_lvl_init = 1;
}

int32_t sfft_log2_q16(uint64_t v)
{
    if (!v) return INT32_MIN;
    lvl_init();
    int e = 63 - __builtin_clzll(v);
    uint32_t m = e >= 31 ? (uint32_t)(v >> (e - 31)) : (uint32_t)(v << (31 - e));   /* [2^31, 2^32) */
    uint32_t idx = (m >> 23) & 0xff, frac = (m >> 7) & 0xffff;
    int32_t a = g_log2_tbl[idx], b = g_log2_tbl[idx + 1];
    return (int32_t)((uint32_t)e << 16) + a + (int32_t)(((int64_t)(b - a) * frac) >> 16);
}

#ifndef SFFT_CORE
uint64_t sfft_exp2_q16(int32_t l)
{
    if (l < 0) return 0;
    lvl_init();
    int ip = l >> 16;
    uint32_t fp = (uint32_t)l & 0xffff, idx = fp >> 8, fr = fp & 0xff;
    if (ip >= 64) return UINT64_MAX;
    uint64_t a = g_exp2_tbl[idx], b = g_exp2_tbl[idx + 1];
    uint64_t man = a + (((b - a) * fr) >> 8);                     /* Q31 */
    return ip >= 31 ? man << (ip - 31) : man >> (31 - ip);
}

int32_t sfft_db_q8(uint64_t pw, int exp)
{
    if (!pw) return INT32_MIN / 2;
    int64_t l = (int64_t)sfft_log2_q16(pw) + ((int64_t)2 * exp << 16);
    /* 10 log10(2) / 256 = 0.011759; * 2^24 = 197283 */
    return (int32_t)((l * 197283 + (1 << 23)) >> 24);
}

/* ---------------------------------------------------------------- windows */
const char *const SW_NAMES[SW_N] = {
    "rect", "hann", "hamming", "blackman", "bh4", "flattop", "kaiser", "gauss", "bartlett", "nuttall", "tukey",
};
const char *const SW_TITLES[SW_N] = {
    "Rectangular", "Hann", "Hamming", "Blackman", "Blackman-Harris", "Flat top", "Kaiser", "Gaussian",
    "Bartlett", "Nuttall", "Tukey",
};

double sw_default_param(int type)
{
    return type == SW_KAISER ? 9.0 : type == SW_GAUSS ? 2.5 : type == SW_TUKEY ? 0.5 : 0;
}

static double bessel_i0(double x)
{
    double s = 1, t = 1, h = x * x / 4;
    for (int k = 1; k < 200; k++) {
        t *= h / ((double)k * k);
        s += t;
        if (t < s * 1e-17) break;
    }
    return s;
}

/* the periodic (DFT-even) window's value at j (0 <= j < n), as SciPy's
 * get_window(..., fftbins=True): the symmetric window of n + 1 points,
 * without its last point */
static double win_at(int type, int n, double prm, int j)
{
    double x = (double)j / n;                     /* 0 .. 1 (symmetric about 0.5) */
    double c1 = cos(2 * M_PI * x), c2, c3, c4;
    switch (type) {
    case SW_RECT: return 1;
    case SW_HANN: return 0.5 - 0.5 * c1;
    case SW_HAMMING: return 0.54 - 0.46 * c1;
    case SW_BLACKMAN: c2 = cos(4 * M_PI * x); return 0.42 - 0.5 * c1 + 0.08 * c2;
    case SW_BH4:
        c2 = cos(4 * M_PI * x); c3 = cos(6 * M_PI * x);
        return 0.35875 - 0.48829 * c1 + 0.14128 * c2 - 0.01168 * c3;
    case SW_NUTTALL:
        c2 = cos(4 * M_PI * x); c3 = cos(6 * M_PI * x);
        return 0.3635819 - 0.4891775 * c1 + 0.1365995 * c2 - 0.0106411 * c3;
    case SW_FLATTOP:
        c2 = cos(4 * M_PI * x); c3 = cos(6 * M_PI * x); c4 = cos(8 * M_PI * x);
        return 0.21557895 - 0.41663158 * c1 + 0.277263158 * c2 - 0.083578947 * c3 + 0.006947368 * c4;
    case SW_KAISER: {
        double r = 2 * x - 1;
        double a = 1 - r * r;
        return bessel_i0(prm * sqrt(a > 0 ? a : 0)) / bessel_i0(prm);
    }
    case SW_GAUSS: {
        double sd = n / (2.0 * prm), d = (j - n / 2.0) / sd;   /* alpha: std = n / (2 alpha) */
        return exp(-0.5 * d * d);
    }
    case SW_BARTLETT: return 1 - fabs(2 * x - 1);
    case SW_TUKEY: {
        if (prm <= 0) return 1;
        if (prm >= 1) return 0.5 - 0.5 * c1;
        if (x < prm / 2) return 0.5 * (1 + cos(M_PI * (2 * x / prm - 1)));
        if (x <= 1 - prm / 2) return 1;
        return 0.5 * (1 + cos(M_PI * (2 * x / prm - 2 / prm + 1)));
    }
    }
    return 1;
}

static int16_t q15(double v)
{
    double q = v * 32768.0;
    if (q > 32767) q = 32767;
    if (q < -32768) q = -32768;
    return (int16_t)lrint(q);
}

/* |W(f)| / |W(0)| by a direct DFT of the coefficients (rotation recurrence) */
static double resp(const int16_t *w, int n, double sum, double f)
{
    double c = cos(2 * M_PI * f / n), s = -sin(2 * M_PI * f / n);
    double ur = 1, ui = 0, re = 0, im = 0;
    for (int j = 0; j < n; j++) {
        re += w[j] * ur; im += w[j] * ui;
        double t = ur * c - ui * s;
        ui = ur * s + ui * c; ur = t;
        if ((j & 255) == 255) { double r = 1 / hypot(ur, ui); ur *= r; ui *= r; }   /* keep |u| = 1 */
    }
    return hypot(re, im) / (sum * 32768.0);
}

double sw_response(const swin_t *w, double f)
{
    return resp(w->w, w->n, w->sum, f);
}

/* the bandwidths, the scalloping loss and the highest side lobe, computed
 * on the window at a length of at most 256 (in bins they hardly depend on
 * the length: tests/spectrum compares them with SciPy at 65536 points).
 * About 350 evaluations of a 256-point DFT: some 0.1 s on the scope, so
 * only on demand. */
void sw_metrics(swin_t *W)
{
    if (W->metric_n > 0 || !W->w) return;
    int nm = W->n > 256 ? 256 : W->n;
    int16_t *w = W->w;
    double sum = W->sum;
    int16_t *tmp = NULL;
    if (nm != W->n) {
        tmp = malloc((size_t)nm * sizeof *tmp);
        if (!tmp) return;
        sum = 0;
        for (int j = 0; j < nm; j++) { tmp[j] = q15(win_at(W->type, nm, W->param, j)); sum += tmp[j] / 32768.0; }
        w = tmp;
    }
    W->metric_n = nm;
    W->scallop_db = -20 * log10(resp(w, nm, sum, 0.5));
    /* half width where the response falls to a level: bisection on the main lobe */
    double lv[2] = { pow(10, -3 / 20.0), 0.5 }, bw[2];
    for (int t = 0; t < 2; t++) {
        double lo = 0, hi = 0.25;
        while (hi < nm / 4.0 && resp(w, nm, sum, hi) > lv[t]) { lo = hi; hi *= 2; }
        for (int it = 0; it < 40; it++) {
            double mid = (lo + hi) / 2;
            if (resp(w, nm, sum, mid) > lv[t]) lo = mid; else hi = mid;
        }
        bw[t] = 2 * (lo + hi) / 2;
    }
    W->bw3 = bw[0]; W->bw6 = bw[1];
    /* the main lobe ends at the first minimum; then the highest maximum
     * within the next 60 bins (the first side lobes are the highest for
     * these windows; for the flat top and Kaiser this covers them too) */
    double step = 0.1, f = step, prev = resp(w, nm, sum, 0), cur = resp(w, nm, sum, f);
    while (f < nm / 2.0 - step) {
        double nx = resp(w, nm, sum, f + step);
        if (cur <= prev && cur <= nx) break;
        prev = cur; cur = nx; f += step;
    }
    double edge = f, best = 0, fbest = edge;
    W->null_bins = edge;
    double end = edge + 24 < nm / 2.0 ? edge + 24 : nm / 2.0;
    for (double g = edge; g < end; g += 0.125) {
        double v = resp(w, nm, sum, g);
        if (v > best) { best = v; fbest = g; }
    }
    double a = fbest - 0.125 > edge ? fbest - 0.125 : edge, b = fbest + 0.125;
    for (int it = 0; it < 30; it++) {                       /* golden section */
        double c = b - (b - a) * 0.618034, d = a + (b - a) * 0.618034;
        if (resp(w, nm, sum, c) > resp(w, nm, sum, d)) b = d; else a = c;
    }
    double r = resp(w, nm, sum, (a + b) / 2);
    if (r > best) best = r;
    W->sidelobe_db = 20 * log10(best > 1e-12 ? best : 1e-12);
    free(tmp);
}

void sw_interp_make(sw_interp_t *t, const swin_t *W, double pad)
{
    int16_t w[256];
    int nm = W->n > 256 ? 256 : W->n;
    double sum = 0;
    memset(t, 0, sizeof *t);
    if (!W->w || nm < 16 || !(pad > 0)) return;
    int step = pad < 1.5 ? 1 : (int)(pad + 0.5);
    for (int j = 0; j < nm; j++) {
        w[j] = nm == W->n ? W->w[j] : q15(win_at(W->type, nm, W->param, j));
        sum += w[j] / 32768.0;
    }
    for (int i = 0; i < SW_IP_N; i++) {
        double d = 0.5 * i / (SW_IP_N - 1), l[3], top;
        for (int k = 0; k < 3; k++) {
            double r = resp(w, nm, sum, (k - 1 - d) * step / pad);
            l[k] = 20 * log10(r > 1e-9 ? r : 1e-9);
        }
        t->off[i] = (float)sfft_parabolic(l[0], l[1], l[2], &top);
        t->add[i] = (float)-top;
        if (i && t->off[i] <= t->off[i - 1]) t->off[i] = t->off[i - 1] + 1e-6f;    /* it must go up */
    }
    t->step = step;
}

double sw_interp(const sw_interp_t *t, double d, double *peak)
{
    double a = fabs(d), u;
    int i = 0;
    if (!t || !t->step) return d;
    while (i < SW_IP_N - 2 && t->off[i + 1] < a) i++;
    u = (a - t->off[i]) / (t->off[i + 1] - t->off[i]);
    u = u < 0 ? 0 : u > 1 ? 1 : u;
    if (peak) *peak += t->add[i] + u * (t->add[i + 1] - t->add[i]);
    u = 0.5 * t->step * (i + u) / (SW_IP_N - 1);
    return d < 0 ? -u : u;
}

int sw_make(swin_t *W, int type, int n, double param)
{
    memset(W, 0, sizeof *W);
    if (type < 0 || type >= SW_N || n < 2) return -1;
    if (type == SW_KAISER || type == SW_GAUSS || type == SW_TUKEY) {
        if (!(param > 0)) param = sw_default_param(type);
    } else param = 0;
    W->type = type; W->n = n; W->param = param;
    W->w = malloc((size_t)n * sizeof *W->w);
    if (!W->w) return -1;
    /* symmetric about n/2: compute half */
    for (int j = 0; j <= n / 2; j++) {
        int16_t v = q15(win_at(type, n, param, j));
        W->w[j] = v;
        if (j > 0) W->w[n - j] = v;
    }
    double s = 0, s2 = 0;
    for (int j = 0; j < n; j++) { double v = W->w[j] / 32768.0; s += v; s2 += v * v; }
    W->sum = s; W->sum2 = s2;
    W->cg = s / n;
    W->enbw = s > 0 ? n * s2 / (s * s) : 0;
    return 0;
}

void sw_free(swin_t *W)
{
    free(W->w);
    memset(W, 0, sizeof *W);
}

/* ---------------------------------------------------------------- detectors */
const char *const SD_NAMES[SD_N] = { "sample", "pos", "neg", "normal", "rms", "avg", "log" };

void sfft_curve(const float *p, int nbins, double k0, double k1, int npts, float *out)
{
    double per = (k1 - k0) / npts;
    int was = -2;
    float la = 0, ld = 0;
    for (int c = 0; c < npts; c++) {
        double k = k0 + (c + 0.5) * per;
        int i = (int)floor(k);
        if (i < -1 || i > nbins - 1) { out[c] = 0; continue; }           /* outside what was measured */
        if (i < 0 || i >= nbins - 1) { out[c] = p[i < 0 ? 0 : nbins - 1]; continue; }
        if (i != was) {
            la = logf(p[i] > 1e-30f ? p[i] : 1e-30f);
            ld = logf(p[i + 1] > 1e-30f ? p[i + 1] : 1e-30f) - la;
            was = i;
        }
        out[c] = expf(la + ld * (float)(k - i));
    }
}

void sfft_detect(const float *p, int nbins, double k0, double k1, int npts, int det, float *out)
{
    double per = (k1 - k0) / npts;
    for (int c = 0; c < npts; c++) {
        double a = k0 + c * per, b = a + per;
        if (per <= 1.0) {                                /* fewer bins than points */
            int kc = (int)floor((a + b) / 2 + 0.5);
            if (kc < -1 || kc > nbins) { out[c] = 0; continue; }     /* outside what was measured */
            if (kc < 0) kc = 0;
            if (kc >= nbins) kc = nbins - 1;
            out[c] = p[kc];
            continue;
        }
        /* the column covers the bins whose centres lie in [a, b) */
        int ia = (int)ceil(a), ib = (int)ceil(b) - 1;
        if (ib < ia) ib = ia;
        if (ia < 0) ia = 0;
        if (ib >= nbins) ib = nbins - 1;
        if (ia > ib) { out[c] = 0; continue; }
        int cnt = ib - ia + 1;
        switch (det) {
        case SD_POS: case SD_NEG: case SD_NORMAL: {
            float mx = p[ia], mn = p[ia];
            int imx = ia;
            for (int k = ia + 1; k <= ib; k++) {
                if (p[k] > mx) { mx = p[k]; imx = k; }
                if (p[k] < mn) mn = p[k];
            }
            if (det == SD_POS) out[c] = mx;
            else if (det == SD_NEG) out[c] = mn;
            else {
                /* Rosenfell: a column whose largest bin is inside it (the
                 * level rose and fell) is noise-like: odd columns show its
                 * minimum, even ones its maximum; a column with its largest
                 * bin at an edge (a slope, or a signal) shows the maximum */
                int noise = cnt > 2 && imx != ia && imx != ib;
                out[c] = noise && (c & 1) ? mn : mx;
            }
            break;
        }
        case SD_RMS: {
            double s = 0;
            for (int k = ia; k <= ib; k++) s += p[k];
            out[c] = (float)(s / cnt);
            break;
        }
        case SD_AVG: {
            double s = 0;
            for (int k = ia; k <= ib; k++) s += sqrtf(p[k]);
            double m = s / cnt;
            out[c] = (float)(m * m);
            break;
        }
        case SD_LOGAVG: {
            double s = 0;
            int used = 0;
            for (int k = ia; k <= ib; k++) if (p[k] > 0) { s += log2f(p[k]); used++; }
            out[c] = used ? (float)exp2(s / used) : 0;
            break;
        }
        default: out[c] = p[(ia + ib) / 2];          /* SD_SAMPLE: the bin in the middle */
        }
    }
}

/* ---------------------------------------------------------------- single bins */
#define TBL_BITS 14
#define TBL      (1 << TBL_BITS)
#define TBL_SH   (32 - TBL_BITS)
static int16_t g_sin[TBL];

static void sin_init(void)
{
    static int done;
    if (done) return;
    for (int i = 0; i < TBL; i++) g_sin[i] = (int16_t)lrint(32767.0 * sin(2 * M_PI * i / TBL));
    done = 1;
}

static uint32_t turns(double f_over_fs)                   /* phase step, 2^32 a turn */
{
    double t = f_over_fs - floor(f_over_fs);
    return (uint32_t)(int64_t)llround(t * 4294967296.0);
}

void sfft_dft_at(const int16_t *x, const int16_t *w, int n, double f_over_fs, double *re, double *im)
{
    sin_init();
    uint32_t ph = 0, dph = turns(f_over_fs);
    int64_t sr = 0, si = 0;
    for (int i = 0; i < n; i++) {
        int32_t v = w ? (int32_t)x[i] * w[i] : (int32_t)x[i] << 15;
        sr += (int64_t)v * g_sin[((ph >> TBL_SH) + TBL / 4) & (TBL - 1)];
        si -= (int64_t)v * g_sin[ph >> TBL_SH];
        ph += dph;
    }
    *re = (double)sr / (32768.0 * 32767.0);
    *im = (double)si / (32768.0 * 32767.0);
}

/* (s * m) / 2^sh for a 64-bit s, a 32-bit m and 1 <= sh <= 94, rounded,
 * without 128-bit types (the 96-bit product in two halves) */
static int64_t mul_sh(int64_t s, uint32_t m, int sh)
{
    int neg = s < 0;
    uint64_t us = neg ? (uint64_t)(-(s + 1)) + 1 : (uint64_t)s;
    uint64_t lo = (us & 0xffffffffu) * m, hi = (us >> 32) * m;
    uint64_t mid = (lo >> 32) + (hi & 0xffffffffu);
    uint64_t top = (hi >> 32) + (mid >> 32);                 /* bits 64 .. 95 */
    uint64_t low = (mid << 32) | (lo & 0xffffffffu);         /* bits 0 .. 63 */
    uint64_t r, bit;
    if (sh >= 64) { r = top >> (sh - 64); bit = sh == 64 ? low >> 63 : (top >> (sh - 65)) & 1; }
    else { r = (low >> sh) | (top << (64 - sh)); bit = (low >> (sh - 1)) & 1; }
    r += bit;
    return neg ? -(int64_t)r : (int64_t)r;
}

/* Goertzel in Reinsch's form: the recursion runs on the difference of two
 * states with the small coefficient 4 sin^2(w/2) (or 4 cos^2(w/2) above a
 * quarter of the sample rate) kept as a 32-bit mantissa and a shift, so
 * bins near DC and near Nyquist are as exact as the rest; 64-bit states */
void sfft_goertzel(const int16_t *x, int n, double k, double *re, double *im)
{
    double om = 2 * M_PI * k / n, c = cos(om);
    int up = c >= 0;
    double lam = up ? 4 * sin(om / 2) * sin(om / 2) : 4 * cos(om / 2) * cos(om / 2);
    uint32_t m = 0;
    int sh = 0;
    if (lam > 0) {
        int e;
        double fr = frexp(lam, &e);                          /* lam = fr 2^e, fr in [0.5, 1) */
        m = (uint32_t)llround(fr * 4294967296.0);
        if (m == 0) { m = 0x80000000u; e++; }               /* fr rounded up to 1 */
        sh = 32 - e;                                         /* lam = m 2^-sh */
        if (sh > 94) { m = 0; sh = 0; }                      /* below 2^-62: as zero */
    }
    /* the states carry F fraction bits: rounding lam * s to whole sample
     * units would add an error that varies with s, i.e. at the bin's own
     * frequency, and it would add up. F leaves room for the worst case
     * (k = 0: |s| <= n^2 / 2 * 2^15) in 62 bits */
    int F = 61 - (2 * sfft_ilog2((uint32_t)(n > 1 ? n : 2)) + 2 + 14);
    if (F > 24) F = 24;
    if (F < 0) F = 0;
    int64_t s = 0, d = 0;
    for (int i = 0; i < n; i++) {
        int64_t p = m ? mul_sh(s, m, sh) : 0, xi = (int64_t)x[i] << F;
        if (up) { d = d + xi - p; s = s + d; }               /* d = s_n - s_(n-1) */
        else { d = xi - d + p; s = d - s; }                  /* d = s_n + s_(n-1) */
    }
    double sc = ldexp(1.0, -F);
    double s2 = (up ? (double)(s - d) : (double)(d - s)) * sc, dd = (double)d * sc;
    /* y = s1 - e^(-i om) s2, with s1 - cos(om) s2 written without the
     * cancellation: d + lam/2 s2 (or d - lam/2 s2) */
    double yr = up ? dd + lam / 2 * s2 : dd - lam / 2 * s2, yi = sin(om) * s2;
    /* then the generalized correction e^(-i om (n - 1)) */
    double ph = -om * (n - 1), cr = cos(ph), ci = sin(ph);
    *re = yr * cr - yi * ci;
    *im = yr * ci + yi * cr;
}

/* ---------------------------------------------------------------- peaks */
double sfft_parabolic(double l, double m, double r, double *peak)
{
    double d = l - 2 * m + r, off = 0;
    if (d < 0) off = 0.5 * (l - r) / d;
    if (off > 0.5) off = 0.5;
    if (off < -0.5) off = -0.5;
    if (peak) *peak = m - 0.25 * (l - r) * off;
    return off;
}

/* ---------------------------------------------------------------- zoom / DDC */
int sddc_init(sddc_t *d, int decim, int taps, double cutoff)
{
    memset(d, 0, sizeof *d);
    if (decim < 1 || taps < 3 || !(cutoff > 0 && cutoff < 0.5)) return -1;
    d->decim = decim;
    d->taps = taps | 1;
    d->cutoff = cutoff;
    d->h = malloc((size_t)d->taps * sizeof *d->h);
    if (!d->h) return -1;
    int L = d->taps;
    double fc = cutoff, *hd = malloc((size_t)L * sizeof *hd), s = 0;
    if (!hd) { free(d->h); d->h = NULL; return -1; }
    for (int t = 0; t < L; t++) {
        double u = t - (L - 1) / 2.0;
        double sn = u == 0 ? 2 * fc : sin(2 * M_PI * fc * u) / (M_PI * u);
        double bw = 0.42 - 0.5 * cos(2 * M_PI * t / (L - 1)) + 0.08 * cos(4 * M_PI * t / (L - 1));
        hd[t] = sn * bw;
        s += hd[t];
    }
    double mx = 0;
    for (int t = 0; t < L; t++) if (fabs(hd[t] / s) > mx) mx = fabs(hd[t] / s);
    while (d->hshift < 14 && mx * (2 << d->hshift) < 0.999) d->hshift++;
    double g = 32768.0 * (1 << d->hshift);
    for (int t = 0; t < L; t++) {
        double q = hd[t] / s * g;
        d->h[t] = (int16_t)(q > 32767 ? 32767 : q < -32768 ? -32768 : lrint(q));
    }
    free(hd);
    return 0;
}

void sddc_free(sddc_t *d)
{
    free(d->h);
    memset(d, 0, sizeof *d);
}

int sddc_run(const sddc_t *d, const int16_t *x, int n, double f0, int32_t *iq, int max_out)
{
    sin_init();
    int L = d->taps, D = d->decim, k = 0;
    uint32_t dph = turns(f0);
    /* output k uses samples k*D .. k*D + L - 1 (the filter's delay is
     * (L - 1) / 2 samples); the mixer's phase follows the sample index */
    for (int start = 0; start + L <= n && k < max_out; start += D, k++) {
        int64_t ai = 0, aq = 0;
        uint32_t ph = (uint32_t)((uint64_t)dph * (uint32_t)start);
        for (int t = 0; t < L; t++) {
            int32_t v = x[start + t];
            int32_t c = g_sin[((ph >> TBL_SH) + TBL / 4) & (TBL - 1)], s = g_sin[ph >> TBL_SH];
            int32_t mi = v * c, mq = -v * s;                    /* x e^(-i ph), Q15 */
            /* |mi| < 2^30, |h| < 2^15, the sum of |h| about 2^(15 + hshift) */
            ai += (int64_t)mi * d->h[t];
            aq += (int64_t)mq * d->h[t];
            ph += dph;
        }
        int sh = 30 + d->hshift;                               /* sine Q15, h Q(15 + hshift) */
        iq[2 * k] = (int32_t)((ai + ((int64_t)1 << (sh - 1))) >> sh);
        iq[2 * k + 1] = (int32_t)((aq + ((int64_t)1 << (sh - 1))) >> sh);
    }
    return k;
}

/* ---------------------------------------------------------------- detrend */
void sfft_detrend(int16_t *x, int n, int mode)
{
    if (n < 2 || mode <= 0) return;
    int64_t s = 0, sj = 0;
    for (int j = 0; j < n; j++) { s += x[j]; sj += (int64_t)j * x[j]; }
    double mean = (double)s / n, a = mean, b = 0;
    if (mode == 2) {
        double mj = (n - 1) / 2.0, sjj = (double)n * ((double)n * n - 1) / 12.0;   /* sum (j - mj)^2 */
        b = ((double)sj - mj * (double)s) / sjj;
        a = mean - b * mj;
    }
    /* x - (a + b j) in 16.16 fixed point steps */
    int64_t acc = llround(a * 65536.0), stp = llround(b * 65536.0);
    for (int j = 0; j < n; j++) {
        int32_t v = x[j] - (int32_t)((acc + 32768) >> 16);
        x[j] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
        acc += stp;
    }
}
#endif  /* SFFT_CORE */
