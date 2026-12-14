/* smooth.h - smoothing a trace: the arithmetic (docs/SMOOTHING.md).
 *
 * Used by nograb.so (psmooth.c) and by the host test (tests/smooth). Plain C,
 * integers only, no allocation. All filters are symmetric: they do not move
 * the trace in time. Samples are phoenix's codes (25 to a division); results
 * are codes * 64, so that the part below one code is not lost.
 *
 * Methods:
 *  SM_LOW   a low-pass filter close to a Gaussian (a binomial of 5 points,
 *           or three running means one after the other), what scopes call
 *           ERES or "enhanced resolution". The most smoothing for a given
 *           width, no overshoot; edges get slower.
 *  SM_PEAK  Savitzky-Golay: a parabola fitted to the points around each
 *           one. Keeps the height and the width of peaks better; less
 *           smoothing, and a little over- and undershoot at square edges.
 *  SM_EDGE  a bilateral filter: the mean of only those neighbours whose
 *           value is close to the point's own (close: by the trace's own
 *           noise). Flat parts get smooth, steep edges stay as they are.
 *  Spikes   a Hampel filter: a point that is further from the median of its
 *           neighbours than the noise explains is replaced by that median;
 *           the others are not touched.
 *
 * The noise is measured on the trace itself: the median of the differences
 * between neighbours, which edges and spikes hardly change.
 */
#ifndef SMOOTH_H
#define SMOOTH_H
#include <stdint.h>

enum { SM_OFF, SM_LOW, SM_PEAK, SM_EDGE, SM_N };
#define SM_LEVELS 5
#define SM_MAX    4096                  /* points in one run (a longer trace is done in strides or parts) */

/* widths in points: the running mean's (three of them), the fit's and the
 * bilateral filter's half width; level 1 of SM_LOW is the binomial */
static const uint8_t SM_BOX[SM_LEVELS]  = { 0, 5, 9, 19, 37 };
static const uint8_t SM_FIT[SM_LEVELS]  = { 3, 6, 10, 16, 25 };
static const uint8_t SM_NEAR[SM_LEVELS] = { 1, 2, 4, 7, 12 };
/* what is left of white noise (per mille), and the frequency where a sine
 * has lost 3 dB, per mille of the points a second (tests/smooth checks
 * both). SM_EDGE: the noise of a flat part; edges keep their bandwidth. */
static const uint16_t SM_NOISE[SM_N][SM_LEVELS] = {
    { 1000, 1000, 1000, 1000, 1000 }, { 523, 333, 246, 166, 124 }, { 579, 418, 331, 262, 210 }, { 682, 560, 453, 389, 338 },
};
static const uint16_t SM_BAND[SM_N][SM_LEVELS] = {
    { 500, 500, 500, 500, 500 }, { 130, 53, 29, 14, 7 }, { 160, 83, 51, 32, 21 }, { 0, 0, 0, 0, 0 },
};

static inline int sm_at(int i, int n) { return i < 0 ? 0 : i >= n ? n - 1 : i; }

/* the noise of a trace, codes * 64 (one standard deviation), at least
 * min64. st: the distance between neighbours in points */
static int sm_sigma(const int16_t *x, int n, int st, int min64)
{
    uint32_t h[64] = { 0 };
    int c = 0;
    for (int i = st; i < n; i++, c++) {
        int d = x[i] - x[i - st];
        if (d < 0) d = -d;
        h[d > 63 ? 63 : d]++;
    }
    if (!c) return min64;
    /* the median of |d|, between the whole codes: |d| = k stands for k - 1/2
     * to k + 1/2 (0: to 1/2) */
    uint32_t half = (uint32_t)c / 2, sum = 0;
    int k = 0;
    while (k < 63 && sum + h[k] <= half) sum += h[k++];
    int lo = k ? 64 * k - 32 : 0, w = k ? 64 : 32;
    int med = lo + (h[k] ? (int)((half - sum) * (uint32_t)w / h[k]) : 0);
    /* a difference of two has sqrt 2 times the noise of one; the median of
     * |d| is 0.6745 of its standard deviation: 1 / (0.6745 * 1.4142) */
    int s = med * 1048 / 1000;
    return s < min64 ? min64 : s;
}

/* ------------------------------------------------------------ spikes */
static inline int sm_med3(int a, int b, int c)
{
    return a > b ? (b > c ? b : a > c ? c : a) : (a > c ? a : b > c ? c : b);
}

static int sm_median(int16_t *v, int m)         /* sorts v */
{
    for (int i = 1; i < m; i++) {
        int16_t t = v[i];
        int j = i;
        while (j > 0 && v[j - 1] > t) { v[j] = v[j - 1]; j--; }
        v[j] = t;
    }
    return v[m / 2];
}

/* level 1 to 3: spikes of 1, 2, 3 points; y may not be x. The points
 * replaced. */
static int sm_spikes(const int16_t *x, int16_t *y, int n, int level, int sigma)
{
    static const uint8_t K[4] = { 0, 8, 6, 5 };         /* times the noise */
    int hw = level, thr = (sigma * K[level] + 63) / 64, cnt = 0;
    if (thr < 3) thr = 3;
    for (int i = 0; i < n; i++) {
        int v = x[i], m;
        y[i] = (int16_t)v;
        /* near both neighbours at that distance: no spike */
        int a = x[sm_at(i - hw, n)], b = x[sm_at(i + hw, n)];
        if (v - a <= thr && a - v <= thr && v - b <= thr && b - v <= thr) continue;
        if (hw == 1) m = sm_med3(a, v, b);
        else {
            int16_t w[7];
            for (int k = -hw; k <= hw; k++) w[k + hw] = x[sm_at(i + k, n)];
            m = sm_median(w, 2 * hw + 1);
        }
        if (v - m > thr || m - v > thr) { y[i] = (int16_t)m; cnt++; }
    }
    return cnt;
}

/* ------------------------------------------------------------ the filters */
/* one running mean of w (odd) points; a and b: n values each, codes * 64 */
static void sm_box(const int32_t *a, int32_t *b, int n, int w)
{
    int m = w / 2, inv = ((1 << 24) + w / 2) / w;
    int32_t s = 0;
    for (int k = -m; k <= m; k++) s += a[sm_at(k, n)];
    for (int i = 0; i < n; i++) {
        b[i] = (int32_t)(((int64_t)s * inv + (1 << 23)) >> 24);
        s += a[sm_at(i + m + 1, n)] - a[sm_at(i - m, n)];
    }
}

static void sm_low(const int16_t *x, int32_t *y, int32_t *t, int n, int level)
{
    int w = SM_BOX[level - 1];
    if (!w) {                                   /* 1 4 6 4 1 over 16 */
        for (int i = 0; i < n; i++)
            y[i] = 4 * (x[sm_at(i - 2, n)] + x[sm_at(i + 2, n)] + 4 * (x[sm_at(i - 1, n)] + x[sm_at(i + 1, n)]) + 6 * x[i]);
        return;
    }
    if (w > n) w = n | 1;
    for (int i = 0; i < n; i++) t[i] = x[i] * 64;
    sm_box(t, y, n, w);
    sm_box(y, t, n, w);
    sm_box(t, y, n, w);
}

/* the parabola's middle: sum of (A - 15 k^2) x[i + k], over D. The sums are
 * carried from point to point in whole numbers */
static void sm_peak(const int16_t *x, int32_t *y, int n, int level)
{
    int m = SM_FIT[level - 1];
    if (2 * m + 1 > n) m = (n - 1) / 2;
    if (m < 2) { for (int i = 0; i < n; i++) y[i] = x[i] * 64; return; }
    int32_t A = 3 * (3 * m * m + 3 * m - 1), D = (2 * m - 1) * (2 * m + 1) * (2 * m + 3), mm = m * m;
    int64_t inv = (((int64_t)64 << 32) + D / 2) / D;
    int32_t s0 = 0, s1 = 0, s2 = 0;
    for (int k = -m; k <= m; k++) { int32_t v = x[sm_at(k, n)]; s0 += v; s1 += k * v; s2 += k * k * v; }
    for (int i = 0; i < n; i++) {
        y[i] = (int32_t)(((int64_t)(A * s0 - 15 * s2) * inv + ((int64_t)1 << 31)) >> 32);
        int32_t o = x[sm_at(i - m, n)], v = x[sm_at(i + m + 1, n)];
        s0 -= o; s1 += m * o; s2 -= mm * o;
        s2 += s0 - 2 * s1; s1 -= s0;
        s0 += v; s1 += m * v; s2 += mm * v;
    }
}

/* the weight of a neighbour falls with the square of the difference, to 0
 * at 4 times the noise (Tukey's biweight: no exp() needed) */
static void sm_edge(const int16_t *x, int32_t *y, int n, int level, int sigma)
{
    int m = SM_NEAR[level - 1], r = (4 * sigma + 63) / 64;
    uint8_t w[256];
    if (r < 2) r = 2;
    if (r > 255) r = 255;
    for (int d = 0; d < 256; d++) {
        int q = d >= r ? 0 : 1024 - 1024 * d * d / (r * r);
        w[d] = (uint8_t)(q * q / (1024 * 1024 / 64));
    }
    for (int i = 0; i < n; i++) {
        int c = x[i];
        int32_t s = 0, ws = 0;
        int a = i - m < 0 ? 0 : i - m, b = i + m >= n ? n - 1 : i + m;
        for (int k = a; k <= b; k++) {
            int d = x[k] - c, e = d < 0 ? -d : d;
            if (e >= r) continue;
            s += w[e] * d; ws += w[e];
        }
        y[i] = c * 64 + (s * 64 + (s < 0 ? -ws : ws) / 2) / ws;      /* (ws: at least the point's own 64) */
    }
}

/* x (n points) -> y, codes * 64. sp: 0 to 3, level: 1 to 5. t16, t32: n
 * values of room each. sigma from sm_sigma(). The spikes replaced. */
static int sm_run(const int16_t *x, int32_t *y, int16_t *t16, int32_t *t32, int n, int method, int level, int sp, int sigma)
{
    int cnt = 0;
    if (sp > 0) { cnt = sm_spikes(x, t16, n, sp > 3 ? 3 : sp, sigma); x = t16; }
    if (level < 1) level = 1;
    if (level > SM_LEVELS) level = SM_LEVELS;
    if (method == SM_LOW) sm_low(x, y, t32, n, level);
    else if (method == SM_PEAK) sm_peak(x, y, n, level);
    else if (method == SM_EDGE) sm_edge(x, y, n, level, sigma);
    else for (int i = 0; i < n; i++) y[i] = x[i] * 64;
    return cnt;
}
#endif
