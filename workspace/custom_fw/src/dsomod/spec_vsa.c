/* spec_vsa.c - vector signal analysis (digital demodulation): what it
 * measures and how is in spec_vsa.h. Own code; tests/spectrum/test_vsa.py
 * checks it against NumPy-made signals.
 *
 * Number formats (no FPU on the scope: integer wherever a loop runs over
 * the record):
 *   x         int16 ADC codes, copied with a left shift so that the DDC's
 *             integer output keeps fraction bits
 *   z, Z      the DDC's output (int32 complex) scaled to 2^26 .. 2^27, and
 *             its FFT (block floating point, sfft.c)
 *   y         the matched filter's output, int32 complex scaled to
 *             2^13 .. 2^14; true value y * 2^ey codes
 *   tables    sine Q15 (4096 points), Lagrange coefficients Q14 and their
 *             derivatives Q12 (1025 phases x 8 taps)
 *   time      Q32.32 samples of y (int64) for the symbol instants
 *   symbols   float, per symbol; double for sums and the small solves
 */
#include "spec_vsa.h"
#include "sfft.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

const char *const SV_NAMES[SV_N] = { "BPSK", "QPSK", "8PSK", "16QAM" };

#define MIN_SYM   20
#define MAX_ITER  12
/* lock failed: EVM above 0.35 of the distance between neighbouring ideal
 * points (BPSK 70 %, QPSK 49 %, 8PSK 27 %, 16QAM 22 %; noise alone gives
 * more: about 120, 69, 56 and 30 %) */
static const double EVM_FAIL[SV_N] = { 70.0, 49.5, 26.8, 22.1 };

/* ---------------------------------------------------------------- tables */
#define ST_BITS 12
#define ST_N    (1 << ST_BITS)
#define ST_MASK (ST_N - 1)
static int16_t g_st[ST_N];                  /* sin(2 pi i / ST_N), Q15 (32767) */

#define LG_TAPS 8                           /* points y[i - 3] .. y[i + 4] */
#define LG_PH   1024                        /* phases of the fraction mu */
static int16_t g_lg[LG_PH + 1][LG_TAPS];    /* Lagrange coefficients, Q14 */
static int16_t g_lgd[LG_PH + 1][LG_TAPS];   /* their derivative d/dmu, Q12 */
static int g_tables;

/* the 8 Lagrange basis polynomials at mu (nodes -3 .. 4) */
static void lagrange(double mu, double h[LG_TAPS])
{
    for (int j = 0; j < LG_TAPS; j++) {
        double p = 1;
        for (int i = 0; i < LG_TAPS; i++)
            if (i != j) p *= (mu - (i - 3)) / (double)(j - i);
        h[j] = p;
    }
}

static void tables_init(void)
{
    if (g_tables) return;
    /* a quarter of the sine by the recurrence s[k+1] = 2 cos(d) s[k] - s[k-1]
     * (two libm calls instead of a thousand), the rest by symmetry */
    double c2 = 2 * cos(2 * M_PI / ST_N), s0 = 0, s1 = sin(2 * M_PI / ST_N);
    double q[ST_N / 4 + 1];
    q[0] = 0;
    for (int k = 1; k <= ST_N / 4; k++) { q[k] = s1; double t = c2 * s1 - s0; s0 = s1; s1 = t; }
    q[ST_N / 4] = 1;
    for (int k = 0; k < ST_N; k++) {
        int m = k & (ST_N / 2 - 1);                 /* 0 .. half - 1 */
        double v = m <= ST_N / 4 ? q[m] : q[ST_N / 2 - m];
        g_st[k] = (int16_t)lrint((k < ST_N / 2 ? v : -v) * 32767.0);
    }
    /* Lagrange rows; the derivative by central differences of the exact
     * polynomials one phase apart (error ~ 1e-7) */
    double hm[LG_TAPS], h0[LG_TAPS], hp[LG_TAPS];
    lagrange(-1.0 / LG_PH, hm);
    lagrange(0, h0);
    for (int p = 0; p <= LG_PH; p++) {
        lagrange((p + 1.0) / LG_PH, hp);
        for (int j = 0; j < LG_TAPS; j++) {
            g_lg[p][j] = (int16_t)lrint(h0[j] * 16384.0);
            g_lgd[p][j] = (int16_t)lrint((hp[j] - hm[j]) * (LG_PH / 2.0) * 4096.0);
        }
        memcpy(hm, h0, sizeof hm);
        memcpy(h0, hp, sizeof h0);
    }
    g_tables = 1;
}

/* cos and sin of a phase in turns (2^32 = one turn), linear interpolation */
static void phasor(uint32_t ph, float *c, float *s)
{
    uint32_t i = ph >> (32 - ST_BITS);
    int32_t f = (int32_t)((ph >> (16 - ST_BITS)) & 0xffff);
    int32_t a = g_st[i], b = g_st[(i + 1) & ST_MASK];
    int32_t ca = g_st[(i + ST_N / 4) & ST_MASK], cb = g_st[(i + 1 + ST_N / 4) & ST_MASK];
    *s = (float)(a + (((b - a) * f) >> 16)) * (1.0f / 32767.0f);
    *c = (float)(ca + (((cb - ca) * f) >> 16)) * (1.0f / 32767.0f);
}

/* cos(2 pi t) for t in turns (0 .. 0.25 here), Q15 with 32768 = 1 */
static int32_t cos_q15(float t)
{
    float pos = (t + 0.25f) * ST_N;
    int i = (int)pos;
    float f = pos - (float)i;
    int32_t a = g_st[i & ST_MASK], b = g_st[(i + 1) & ST_MASK];
    return (int32_t)lrintf(((float)a + f * (float)(b - a)) * (32768.0f / 32767.0f));
}

/* y (int32 complex, ny points) at time tq (Q32 samples): value (Q14 of y's
 * units) and slope per sample (Q12); clamped inside the record */
static void interp(const int32_t *y, int ny, int64_t tq, int32_t o[4])
{
    int64_t i = tq >> 32;
    int p = (int)(((uint64_t)(uint32_t)tq + (1u << 21)) >> 22);     /* 0 .. 1024 */
    if (i < 3) { i = 3; p = 0; }
    if (i > ny - 5) { i = ny - 5; p = LG_PH; }
    const int32_t *s = y + 2 * (i - 3);
    const int16_t *h = g_lg[p], *d = g_lgd[p];
    int32_t vr = 0, vi = 0, dr = 0, di = 0;
    for (int j = 0; j < LG_TAPS; j++) {
        int32_t a = s[2 * j], b = s[2 * j + 1];
        vr += a * h[j]; vi += b * h[j];
        dr += a * d[j]; di += b * d[j];
    }
    o[0] = vr; o[1] = vi; o[2] = dr; o[3] = di;
}

/* ---------------------------------------------------------------- complex */
typedef struct { double r, i; } cx;
static cx cx_mk(double r, double i) { cx z; z.r = r; z.i = i; return z; }
static cx cx_mul(cx a, cx b) { return cx_mk(a.r * b.r - a.i * b.i, a.r * b.i + a.i * b.r); }
static cx cx_cj(cx a) { return cx_mk(a.r, -a.i); }
static cx cx_add(cx a, cx b) { return cx_mk(a.r + b.r, a.i + b.i); }
static cx cx_sub(cx a, cx b) { return cx_mk(a.r - b.r, a.i - b.i); }
static double cx_n2(cx a) { return a.r * a.r + a.i * a.i; }
static cx cx_div(cx a, cx b)
{
    double d = cx_n2(b);
    return cx_mk((a.r * b.r + a.i * b.i) / d, (a.i * b.r - a.r * b.i) / d);
}

/* G x = b, n <= 3, Gaussian elimination with partial pivoting; -1 singular */
static int cx_solve(int n, cx G[3][3], cx b[3], cx x[3])
{
    double scale = 0;
    for (int r = 0; r < n; r++) for (int c = 0; c < n; c++) if (cx_n2(G[r][c]) > scale) scale = cx_n2(G[r][c]);
    if (!(scale > 0)) return -1;
    for (int k = 0; k < n; k++) {
        int pv = k;
        for (int r = k + 1; r < n; r++) if (cx_n2(G[r][k]) > cx_n2(G[pv][k])) pv = r;
        if (!(cx_n2(G[pv][k]) > scale * 1e-20)) return -1;
        if (pv != k) {
            for (int c = 0; c < n; c++) { cx t = G[k][c]; G[k][c] = G[pv][c]; G[pv][c] = t; }
            cx t = b[k]; b[k] = b[pv]; b[pv] = t;
        }
        for (int r = k + 1; r < n; r++) {
            cx f = cx_div(G[r][k], G[k][k]);
            for (int c = k; c < n; c++) G[r][c] = cx_sub(G[r][c], cx_mul(f, G[k][c]));
            b[r] = cx_sub(b[r], cx_mul(f, b[k]));
        }
    }
    for (int k = n - 1; k >= 0; k--) {
        cx s = b[k];
        for (int c = k + 1; c < n; c++) s = cx_sub(s, cx_mul(G[k][c], x[c]));
        x[k] = cx_div(s, G[k][k]);
    }
    return 0;
}

/* ---------------------------------------------------------------- constellations */
static int gray2(int v) { return v ^ (v >> 1); }

/* the ideal points (rms 1) and the power M whose mean removes the data */
static int con_make(int fmt, float *ci, float *cq, int *M)
{
    switch (fmt) {
    case SV_BPSK:
        ci[0] = 1; cq[0] = 0; ci[1] = -1; cq[1] = 0;
        *M = 2;
        return 2;
    case SV_QPSK: {
        float h = (float)sqrt(0.5);
        for (int k = 0; k < 4; k++) { ci[k] = (k & 1) ? -h : h; cq[k] = (k & 2) ? -h : h; }
        *M = 4;
        return 4;
    }
    case SV_8PSK:
        for (int k = 0; k < 8; k++) {
            ci[gray2(k)] = (float)cos(k * M_PI / 4);
            cq[gray2(k)] = (float)sin(k * M_PI / 4);
        }
        *M = 8;
        return 8;
    default: {
        float s = (float)(1 / sqrt(10.0));
        for (int i = 0; i < 4; i++)
            for (int q = 0; q < 4; q++) {
                int g = (gray2(i) << 2) | gray2(q);
                ci[g] = (2 * i - 3) * s;
                cq[g] = (2 * q - 3) * s;
            }
        *M = 4;
        return 16;
    }
    }
}

static int lvl4(float v)
{
    const float t = 0.63245553f;                       /* 2 / sqrt 10: between the levels */
    return v < 0 ? (v < -t ? 0 : 1) : (v < t ? 2 : 3);
}

/* the nearest ideal point's index */
static int slice(int fmt, float i, float q)
{
    switch (fmt) {
    case SV_BPSK: return i < 0;
    case SV_QPSK: return (i < 0) | ((q < 0) << 1);
    case SV_8PSK: {
        float a = fabsf(i), b = fabsf(q);
        int k;
        if (b < a * 0.41421356f) k = i >= 0 ? 0 : 4;                 /* within 22.5 degrees of the I axis */
        else if (a < b * 0.41421356f) k = q >= 0 ? 2 : 6;
        else k = i >= 0 ? (q >= 0 ? 1 : 7) : (q >= 0 ? 3 : 5);
        return gray2(k);
    }
    default: return (gray2(lvl4(i)) << 2) | gray2(lvl4(q));
    }
}

/* ---------------------------------------------------------------- plan */
typedef struct {
    int D, U, taps, nd, ny, N, E, nseg;
    double cut;                 /* DDC cut-off / fs */
    double fsd, fy, sps;        /* DDC output rate, y's rate, y samples a symbol */
    int nsym_max, sps_e, eye_max, vec_max;
} plan_t;

#define FAIL(...) do { snprintf(err, 96, __VA_ARGS__); return -1; } while (0)

static int make_plan(const svsa_cfg_t *c, int n, plan_t *p, char *err)
{
    memset(p, 0, sizeof *p);
    if (c->fmt < 0 || c->fmt >= SV_N) FAIL("unknown format %d", c->fmt);
    if (!(c->fs > 0) || !(c->rsym > 0)) FAIL("sample rate and symbol rate must be > 0");
    if (!(c->alpha >= 0.05 && c->alpha <= 1)) FAIL("roll-off %g outside 0.05 .. 1", c->alpha);
    if (!(c->fc >= 0) || c->fc >= c->fs / 2) FAIL("carrier %.6g Hz: 0 (find it) or below fs / 2", c->fc);
    if (n < 256) FAIL("too few samples (%d, at least 256)", n);
    double x = c->fs / c->rsym, bh = (1 + c->alpha) / 2 * c->rsym;
    if (x < 4) FAIL("symbol rate %.6g Bd above what %.6g Sa/s allows (fs / 4)", c->rsym, c->fs);
    if (c->fc > 0 && (c->fc - bh <= 0 || c->fc + bh >= c->fs / 2))
        FAIL("band %.6g +- %.6g Hz does not fit between 0 and fs / 2", c->fc, bh);
    /* 8 .. 16 samples a symbol: D = fs / (8 rsym) rounded down; below 8
     * samples a symbol in the record, D = 1 and y at twice the rate */
    p->D = x >= 16 ? (int)(x / 8) : 1;
    p->U = x < 8 ? 2 : 1;
    p->fsd = c->fs / p->D;
    p->fy = p->fsd * p->U;
    p->sps = p->fy / c->rsym;
    /* the low-pass keeps |f| <= bh flat and removes what would alias onto
     * it (from fsd - bh up); Blackman: transition ~5.5 / taps of fs */
    double stop = p->D > 1 ? p->fsd - bh : c->fs / 2, cut = (bh + stop) / 2;
    if (cut > 0.45 * c->fs) cut = 0.45 * c->fs;
    double tw = 2 * (cut - bh);
    int taps = (int)ceil(6.5 * c->fs / tw) | 1;
    if (taps < 15) taps = 15;
    if (taps > 4095) taps = 4095;
    if (taps > n / 2) FAIL("too few samples for the DDC filter (%d taps, %d samples)", taps, n);
    p->taps = taps;
    p->cut = cut / c->fs;
    p->nd = (n - taps) / p->D + 1;
    p->ny = p->nd * p->U;
    /* symbols near the ends miss part of the matched filter: skip about
     * 4.2 / alpha (the RRC's tail energy there is below 1e-5) */
    int E = (int)ceil(4.2 / c->alpha);
    if (E < 6) E = 6;
    if (E > 40) E = 40;
    double avail = p->ny / p->sps;
    while (avail - 2 * E - 1 < MIN_SYM && E > 3) E--;
    if (avail - 2 * E - 1 < MIN_SYM) FAIL("fewer than %d symbols in the record (%.0f)", MIN_SYM, avail - 2 * E - 1);
    p->E = E;
    int need = p->nd + (int)((E + 4) * p->sps / p->U) + 8, N = 64;
    while (N < need) N <<= 1;
    p->N = N;
    p->nsym_max = (int)avail + 2;
    if (c->max_sym > 0 && c->max_sym < p->nsym_max) p->nsym_max = c->max_sym;
    p->sps_e = c->sps_eye ? c->sps_eye : 8;
    if (p->sps_e < 2) p->sps_e = 2;
    if (p->sps_e > 32) p->sps_e = 32;
    p->eye_max = c->eye_max > 0 ? c->eye_max : c->eye_max < 0 ? p->nsym_max : 256;
    p->vec_max = c->vec_max > 0 ? c->vec_max : c->vec_max < 0 ? p->nsym_max : 512;
    if (c->fc == 0) {                       /* Welch segment for the carrier search: 16 bins across the band */
        int ns = 256;
        while (ns < 8 * c->fs / bh && ns < 16384) ns <<= 1;
        while (ns > n) ns >>= 1;
        p->nseg = ns;
    }
    return 0;
}

/* the FFT length sym_mpower uses for nsym symbols */
static int sym_fft_len(int nsym)
{
    int Ns = 64;
    while (Ns < 2 * nsym) Ns <<= 1;
    return Ns;
}

/* the FFT length mpower_fft uses (at most MP_MAX; then from the middle
 * 2/3 MP_MAX samples, enough to tell the true line from the others) */
#define MP_MAX 16384
static int mp_fft_len(int N) { return N < MP_MAX ? N : MP_MAX; }

size_t svsa_bytes(const svsa_cfg_t *cfg, int n)
{
    plan_t p;
    char err[96];
    if (!cfg || make_plan(cfg, n, &p, err)) return 0;
    size_t b = 0;
    if (p.nseg) {
        int nb = p.nseg / 2 + 1;
        b += sfft_bytes(p.nseg) + (size_t)p.nseg * 2 + (size_t)nb * 8 + (size_t)nb * 4 * 3;
    }
    b += (size_t)n * 2 + (size_t)p.taps * 2;                     /* shifted copy, DDC taps */
    b += (size_t)p.N * 8 + (size_t)p.U * p.N * 8;                 /* Z, y */
    b += (size_t)p.U * p.N * 4;                                   /* FFT twiddles */
    size_t ns = (size_t)p.nsym_max;
    b += ns * 16 + ns * 9;                                        /* v, slope; si, sq, dec */
    size_t nm = (size_t)mp_fft_len(p.N), nf = (size_t)sym_fft_len(p.nsym_max);
    b += (nf * 12 + ns * 8 > nm * 4 ? nf * 12 + ns * 8 : nm * 4); /* symbols' M-th power FFT or y's plan */
    size_t ne = (size_t)(p.eye_max < p.nsym_max ? p.eye_max : p.nsym_max);
    size_t nv = (size_t)(p.vec_max < p.nsym_max ? p.vec_max : p.nsym_max);
    b += ne * (size_t)(2 * p.sps_e + 1) * 8 + nv * (size_t)p.sps_e * 8;
    return b;
}

/* ---------------------------------------------------------------- carrier search */
/* the k-th smallest of v[0..n) (Wirth's selection; v is reordered) */
static float kth(float *v, int n, int k)
{
    int l = 0, m = n - 1;
    while (l < m) {
        float x = v[k];
        int i = l, j = m;
        do {
            while (v[i] < x) i++;
            while (x < v[j]) j--;
            if (i <= j) { float t = v[i]; v[i] = v[j]; v[j] = t; i++; j--; }
        } while (i <= j);
        if (j < k) l = i;
        if (k < i) m = j;
    }
    return v[k];
}

/* the centre of the occupied band: Welch average (Hann), smoothed over a
 * quarter of the half bandwidth, the midpoint of the -10 dB edges around
 * the highest point */
static int find_carrier(const int16_t *x, int n, const plan_t *p, const svsa_cfg_t *c, double *fc, char *err)
{
    int ns = p->nseg, nb = ns / 2 + 1, ret = -1;
    sfft_t pl;
    swin_t w;
    memset(&w, 0, sizeof w);
    if (sfft_init(&pl, ns)) FAIL("no memory");
    int32_t *out = malloc((size_t)(ns + 2) * 4), *work = malloc((size_t)ns * 4);
    uint64_t *pw = malloc((size_t)nb * 8);
    float *P = calloc((size_t)nb, 4), *Q = malloc((size_t)nb * 4), *R = malloc((size_t)nb * 4);
    if (!out || !work || !pw || !P || !Q || !R || sw_make(&w, SW_HANN, ns, 0)) { snprintf(err, 96, "no memory"); goto done; }
    int K = ns < n ? (n - ns) / (ns / 2) + 1 : 1;
    if (K > 16) K = 16;
    int hop = K > 1 ? (n - ns) / (K - 1) : 0;
    for (int s = 0; s < K; s++) {
        int e = 0;
        sfft_rfft(&pl, x + (size_t)s * hop, w.w, out, work, &e);
        sfft_power(out, nb, pw);
        float sc = ldexpf(1.0f, 2 * e);
        for (int k = 0; k < nb; k++) P[k] += (float)pw[k] * sc;
    }
    double df = c->fs / ns, bh = (1 + c->alpha) / 2 * c->rsym;
    int ws = (int)(bh / df / 4), k0 = 4, k1 = nb - 4;
    if (ws < 1) ws = 1;
    if (k1 - k0 < 8) { snprintf(err, 96, "no carrier found (record too short)"); goto done; }
    for (int k = 0; k < nb; k++) {
        if (k < k0 || k >= k1) { Q[k] = 0; continue; }
        double s = 0;
        int a = k - ws < k0 ? k0 : k - ws, b = k + ws >= k1 ? k1 - 1 : k + ws;
        for (int j = a; j <= b; j++) s += P[j];
        Q[k] = (float)(s / (b - a + 1));
    }
    int kp = k0;
    for (int k = k0; k < k1; k++) if (Q[k] > Q[kp]) kp = k;
    memcpy(R, Q + k0, (size_t)(k1 - k0) * 4);
    float floor20 = kth(R, k1 - k0, (k1 - k0) / 5);           /* 20 % point: noise even when the band is wide */
    if (!(Q[kp] > 10 * floor20)) { snprintf(err, 96, "no carrier found (no band 10 dB above the noise)"); goto done; }
    float thr = 0.1f * Q[kp];
    if (thr < 3 * floor20) thr = 3 * floor20;
    int a = kp, b = kp;
    while (a > k0 && Q[a - 1] >= thr) a--;
    while (b < k1 - 1 && Q[b + 1] >= thr) b++;
    double kl = a > k0 ? a - (Q[a] - thr) / (Q[a] - Q[a - 1]) : a;
    double kr = b < k1 - 1 ? b + (Q[b] - thr) / (Q[b] - Q[b + 1]) : b;
    double wid = (kr - kl) * df;
    if (wid < 0.3 * c->rsym || wid > 3 * c->rsym) {
        snprintf(err, 96, "no carrier found (band %.4g Hz wide, %.4g Bd expected)", wid, c->rsym);
        goto done;
    }
    *fc = (kl + kr) / 2 * df;
    ret = 0;
done:
    sfft_free(&pl);
    sw_free(&w);
    free(out); free(work); free(pw); free(P); free(Q); free(R);
    return ret;
}

/* ---------------------------------------------------------------- matched filter */
/* Y = Z H: the RRC response centred on f_off (Hz) on Z's N bins (bin
 * spacing df), into Y of U N bins (zero elsewhere: U = 2 doubles the rate) */
static void matched(const int32_t *Z, int N, int U, double df, double f_off, double rsym, double alpha, int32_t *Y)
{
    memset(Y, 0, (size_t)U * N * 8);
    double bh = (1 + alpha) / 2 * rsym, bf = (1 - alpha) / 2 * rsym;
    int k0 = (int)ceil((f_off - bh) / df), k1 = (int)floor((f_off + bh) / df);
    if (k0 <= -N / 2) k0 = -N / 2 + 1;
    if (k1 >= N / 2) k1 = N / 2 - 1;
    float koff = (float)(f_off / df), dff = (float)df, fbf = (float)bf, tsc = (float)(1 / (4 * alpha * rsym));
    for (int kk = k0; kk <= k1; kk++) {
        float u = fabsf((float)kk - koff) * dff;
        int32_t h = u <= fbf ? 32768 : cos_q15((u - fbf) * tsc);   /* cos(pi / (2 alpha) (u - bf) / rsym) */
        int ki = kk < 0 ? kk + N : kk, ko = kk < 0 ? kk + U * N : kk;
        Y[2 * ko] = (int32_t)(((int64_t)Z[2 * ki] * h + (1 << 14)) >> 15);
        Y[2 * ko + 1] = (int32_t)(((int64_t)Z[2 * ki + 1] * h + (1 << 14)) >> 15);
    }
}

static uint32_t max_abs(const int32_t *v, int cnt)
{
    uint32_t m = 0;
    for (int i = 0; i < cnt; i++) {
        uint32_t a = v[i] < 0 ? (uint32_t)-(int64_t)v[i] : (uint32_t)v[i];
        if (a > m) m = a;
    }
    return m;
}

/* v * 2^s (s > 0) or v / 2^-s rounded, in place */
static void shift_all(int32_t *v, int cnt, int s)
{
    if (s > 0) for (int i = 0; i < cnt; i++) v[i] = (int32_t)((int64_t)v[i] * ((int64_t)1 << s));
    else if (s < 0) {
        int64_t r = (int64_t)1 << (-s - 1);
        for (int i = 0; i < cnt; i++) v[i] = (int32_t)(((int64_t)v[i] + r) >> -s);
    }
}

/* y = IFFT(Y) (conjugate, forward FFT, conjugate), scaled to 2^13 .. 2^14
 * over its first ny points; returns the exponent added (y_true = y 2^e
 * in Z's units), or INT32_MIN if y is all zero */
static int inverse(const sfft_t *pl, int32_t *Y, int MN, int ny, int logN)
{
    for (int k = 0; k < MN; k++) Y[2 * k + 1] = -Y[2 * k + 1];
    int e = 0;
    sfft_cfft_full(pl, Y, &e);
    for (int k = 0; k < MN; k++) Y[2 * k + 1] = -Y[2 * k + 1];
    uint32_t m = max_abs(Y, 2 * ny);
    if (!m) return INT32_MIN;
    int s = 13 - sfft_ilog2(m);
    shift_all(Y, 2 * ny, s);                      /* past ny nothing is read */
    return e - logN - s;
}

/* ---------------------------------------------------------------- carrier */
/* the centre frequency of group j (g bins each) of an N-bin spectrum */
static double grp_f(int j, int g, int N, double df)
{
    double kc = j * g + (g - 1) / 2.0;
    return (kc >= N / 2 ? kc - N : kc) * df;
}

/* the centre of Z's power (the occupied band at baseband) and the standard
 * deviation of that estimate. Integer powers summed in groups of bins (at
 * most 1024 groups), then the centroid within +-(bh + 0.15 rsym) of the
 * last estimate, four times (noise in the window pulls towards its middle).
 * The spread treats every bin as an independent exponential variable
 * (a periodogram of random data), corrected for the zero padding. */
static double centroid(const int32_t *Z, int N, int nd, double df, double bh, double rsym, double *sig)
{
    int ng = N < 1024 ? N : 1024, g = N / ng;
    double G[1024];                                                /* 8 KB of stack */
    for (int j = 0; j < ng; j++) {
        uint64_t s = 0;
        for (int k = j * g; k < (j + 1) * g; k++) {
            int64_t a = Z[2 * k], b = Z[2 * k + 1];
            s += (uint64_t)(a * a + b * b) >> 8;
        }
        G[j] = (double)s;
    }
    double f = 0, win = bh + 0.15 * rsym, sp = 0, sv = 0;
    for (int it = 0; it < 4; it++) {
        double s = 0, sf = 0;
        for (int j = 0; j < ng; j++) {
            double fj = grp_f(j, g, N, df);
            if (fabs(fj - f) <= win) { s += G[j]; sf += G[j] * fj; }
        }
        if (!(s > 0)) break;
        f = sf / s;
        sp = s;
    }
    for (int j = 0; j < ng; j++) {
        double d = grp_f(j, g, N, df) - f;
        if (fabs(d) <= win) sv += d * d * G[j] * G[j];
    }
    double pad = nd < N ? (double)N / nd : 1;
    *sig = sp > 0 ? sqrt(sv / g * pad) / sp : rsym;
    return f;
}

/* a plan for n points (a power of two, at most big->n) with every
 * (big->n / n)-th twiddle of a larger plan: no libm (sfft_init computes
 * its table with cos and sin, slow in soft float) */
static int subplan(const sfft_t *big, int n, sfft_t *p)
{
    if (n > big->n) return sfft_init(p, n);
    memset(p, 0, sizeof *p);
    p->tw = malloc((size_t)n * sizeof *p->tw);
    if (!p->tw) return -1;
    p->n = n;
    p->m = n / 2;
    p->log2m = sfft_ilog2((uint32_t)p->m);
    int st = big->n / n;
    for (int k = 0; k < n / 2; k++) {
        p->tw[2 * k] = big->tw[2 * k * st];
        p->tw[2 * k + 1] = big->tw[2 * k * st + 1];
    }
    return 0;
}

/* (s / |s|)^M of the symbols (16QAM: the inner and corner points only, on
 * the diagonals, whose 4th power is a pure line), FFT: the strongest line
 * in cycles a symbol (aliased: true + k) and its power over the mean bin
 * power (at most the number of symbols used). 0 ok, -1 no line, -2 no
 * memory */
static int sym_mpower(const float *v, int nsym, int M, int corners, const sfft_t *big,
                      double *fsym, double *ratio, int *used)
{
    int Ns = sym_fft_len(nsym);
    sfft_t pl;
    int32_t *w = calloc((size_t)Ns, 8);
    float *t = malloc((size_t)nsym * 8);
    if (!w || !t || subplan(big, Ns, &pl)) { free(w); free(t); return -2; }
    double s2 = 0;
    for (int i = 0; i < nsym; i++) s2 += v[2 * i] * v[2 * i] + v[2 * i + 1] * v[2 * i + 1];
    float g = (float)(1 / sqrt(s2 / nsym + 1e-30)), mx = 0;    /* rms -> 1 */
    *used = 0;
    for (int i = 0; i < nsym; i++) {
        float a = v[2 * i] * g, b = v[2 * i + 1] * g, p2 = a * a + b * b;
        if (!(p2 > 1e-6f) || (corners && p2 > 0.6f && p2 < 1.4f)) { t[2 * i] = t[2 * i + 1] = 0; continue; }
        for (int m = 1; m < M; m <<= 1) { float t2 = a * a - b * b; b = 2 * a * b; a = t2; }
        float u = 1 / p2;                                           /* / |s|^M */
        for (int m = 2; m < M; m <<= 1) u *= u;
        a *= u; b *= u;
        t[2 * i] = a; t[2 * i + 1] = b;
        (*used)++;
        if (fabsf(a) > mx) mx = fabsf(a);
        if (fabsf(b) > mx) mx = fabsf(b);
    }
    int ret = -1;
    if (mx > 0) {
        float sc = 134217728.0f / mx;                                /* to 2^27 */
        for (int i = 0; i < 2 * nsym; i++) w[i] = (int32_t)lrintf(t[i] * sc);
        int e = 0;
        sfft_cfft_full(&pl, w, &e);
        double sum = 0, best = -1;
        int kp = 0;
        for (int k = 0; k < Ns; k++) {
            double pw = (double)w[2 * k] * w[2 * k] + (double)w[2 * k + 1] * w[2 * k + 1];
            sum += pw;
            if (pw > best) { best = pw; kp = k; }
        }
        if (sum > 0) {
            double l[3];
            for (int j = -1; j <= 1; j++) {
                int k = (kp + j + Ns) % Ns;
                double pw = (double)w[2 * k] * w[2 * k] + (double)w[2 * k + 1] * w[2 * k + 1];
                l[j + 1] = 10 * log10(pw > 0 ? pw : 1e-30);
            }
            double f = (kp + sfft_parabolic(l[0], l[1], l[2], NULL)) / Ns;
            *fsym = f > 0.5 ? f - 1 : f;
            *ratio = best / (sum / Ns);
            ret = 0;
        }
    }
    sfft_free(&pl);
    free(w); free(t);
    return ret;
}

/* the M-th power of y's decimated-rate samples ka .. kb - 1 (normalised by
 * their rms, integer), FFT of Nm = mp_fft_len(N) points, in place in y:
 * afterwards y[0 .. Nm) holds W. 0 ok, -1 y is zero, -2 no memory */
static int mpower_fft(int32_t *y, int U, int N, int ka, int kb, int M, const sfft_t *big)
{
    int Nm = mp_fft_len(N), L = kb - ka;
    if (Nm < N && L > Nm / 3 * 2) { ka += (L - Nm / 3 * 2) / 2; kb = ka + Nm / 3 * 2; }
    int64_t s2 = 0;
    for (int k = ka; k < kb; k++) {
        int64_t a = y[2 * U * k], b = y[2 * U * k + 1];
        s2 += a * a + b * b;
    }
    double rms = sqrt((double)s2 / (kb - ka));
    if (!(rms >= 1)) return -1;
    int64_t g = (int64_t)llround(65536.0 * 4096.0 / rms);         /* rms -> 2^12 */
    const int64_t lim = (int64_t)1 << 24;
    int off = Nm < N ? ka : 0;
    for (int j = 0; j < Nm; j++) {                                 /* reads 2U(j + off) >= writes 2j: safe in place */
        int k = j + off;
        if (k < ka || k >= kb) { y[2 * j] = y[2 * j + 1] = 0; continue; }
        int64_t a = ((int64_t)y[2 * U * k] * g) >> 16, b = ((int64_t)y[2 * U * k + 1] * g) >> 16;
        for (int m = 1; m < M; m <<= 1) {
            int64_t a2 = (a * a - b * b) >> 12, b2 = (2 * a * b) >> 12;
            a = a2 > lim ? lim : a2 < -lim ? -lim : a2;
            b = b2 > lim ? lim : b2 < -lim ? -lim : b2;
        }
        y[2 * j] = (int32_t)a;
        y[2 * j + 1] = (int32_t)b;
    }
    int e = 0;
    if (Nm == big->n) sfft_cfft_full(big, y, &e);
    else {
        sfft_t pl;
        if (subplan(big, Nm, &pl)) return -2;
        sfft_cfft_full(&pl, y, &e);
        sfft_free(&pl);
    }
    return 0;
}

/* the largest |W|^2 within a bin of the fractional bin b */
static double wscore(const int32_t *W, int N, double b)
{
    int k0 = (int)floor(b);
    double best = 0;
    for (int k = k0 - 1; k <= k0 + 2; k++) {
        int i = ((k % N) + N) % N;
        double pw = (double)W[2 * i] * W[2 * i] + (double)W[2 * i + 1] * W[2 * i + 1];
        if (pw > best) best = pw;
    }
    return best;
}

/* ---------------------------------------------------------------- symbol clock */
/* Oerder & Meyr in blocks of lb symbols: X_b = sum |y|^2 e^(-j 2 pi k / sps)
 * over y[a .. b); a line through the block phases gives the phase (-> t0, a
 * symbol instant) and the slope (-> T, the true samples a symbol); q is the
 * line's coherent strength over sum |y|^2. The slope is kept only if it
 * makes the blocks add up better than the nominal rate does (by 10 %):
 * with a weak line (small roll-off, short blocks) the block phases are
 * mostly self-noise, and the refinement finds a small clock error anyway. */
#define OM_MAXB 256                 /* blocks at most (8 KB of stack) */
static int om_timing(const int32_t *y, int a, int b, double sps, int lb, double *t0, double *T, double *q)
{
    uint32_t dph = (uint32_t)llround(4294967296.0 / sps);
    double blk = lb * sps;
    int nb = (int)((b - a) / blk);
    if (nb < 3) { nb = 1; blk = b - a; }
    if (nb > OM_MAXB) { nb = OM_MAXB; blk = (double)(b - a) / nb; }
    double xr[OM_MAXB], xi[OM_MAXB], kc[OM_MAXB], ph[OM_MAXB], tot = 0;
    for (int i = 0; i < nb; i++) {
        int k0 = a + (int)(i * blk), k1 = a + (int)((i + 1) * blk);
        if (k1 > b) k1 = b;
        int64_t sr = 0, si = 0, st = 0;
        uint32_t p = dph * (uint32_t)k0;
        for (int k = k0; k < k1; k++, p += dph) {
            int32_t yr = y[2 * k], yi = y[2 * k + 1];
            int32_t pw = yr * yr + yi * yi;                     /* < 2^29 */
            uint32_t ix = p >> (32 - ST_BITS);
            sr += (int64_t)pw * g_st[(ix + ST_N / 4) & ST_MASK];
            si -= (int64_t)pw * g_st[ix];
            st += pw;
        }
        xr[i] = (double)sr / 32767; xi[i] = (double)si / 32767;
        kc[i] = (k0 + k1 - 1) / 2.0;
        tot += (double)st;
    }
    if (!(tot > 0)) return -1;
    double s = 0;                                                /* rad a sample */
    if (nb > 1) {
        /* the slope from the mean product of neighbours (robust), then the
         * phases unwrapped about that line and fitted (weights |X_b|) */
        double pr = 0, pi = 0;
        for (int i = 1; i < nb; i++) {
            pr += xr[i] * xr[i - 1] + xi[i] * xi[i - 1];
            pi += xi[i] * xr[i - 1] - xr[i] * xi[i - 1];
        }
        s = atan2(pi, pr) / blk;
        double sw = 0, sk = 0, sp = 0;
        for (int i = 0; i < nb; i++) {
            double pred = s * (kc[i] - kc[0]), v = atan2(xi[i], xr[i]) - atan2(xi[0], xr[0]);
            v -= 2 * M_PI * floor((v - pred) / (2 * M_PI) + 0.5);
            ph[i] = v;
            double w = hypot(xr[i], xi[i]);
            sw += w; sk += w * kc[i]; sp += w * v;
        }
        double km = sk / sw, pm = sp / sw, skk = 0, skp = 0;
        for (int i = 0; i < nb; i++) {
            double w = hypot(xr[i], xi[i]);
            skk += w * (kc[i] - km) * (kc[i] - km);
            skp += w * (kc[i] - km) * (ph[i] - pm);
        }
        if (skk > 0) s = skp / skk;
        double a0 = pm - s * km + atan2(xi[0], xr[0]);             /* phase at k = 0 */
        double cr = 0, ci = 0, nr = 0, ni = 0;
        for (int i = 0; i < nb; i++) {
            double f = a0 + s * kc[i];
            cr += xr[i] * cos(f) + xi[i] * sin(f);
            ci += xi[i] * cos(f) - xr[i] * sin(f);
            nr += xr[i]; ni += xi[i];
        }
        if (hypot(cr, ci) > 1.1 * hypot(nr, ni)) {
            *q = hypot(cr, ci) / tot;
            *T = 1 / (1 / sps + s / (2 * M_PI));
            *t0 = -a0 * *T / (2 * M_PI);
        } else {
            *q = hypot(nr, ni) / tot;
            *T = sps;
            *t0 = -atan2(ni, nr) * sps / (2 * M_PI);
        }
    } else {
        *q = hypot(xr[0], xi[0]) / tot;
        *T = sps;
        *t0 = -atan2(xi[0], xr[0]) * sps / (2 * M_PI);
    }
    return 0;
}

/* ---------------------------------------------------------------- symbols */
typedef struct {
    const int32_t *y;
    int ny, nsym, nc;
    int64_t tcq, Tq;            /* t_c and T, Q32 samples */
    uint32_t dph;               /* phase ramp, turns a symbol (2^32 = 1) */
} grid_t;

static void grid_set(grid_t *g, double tc, double T, double w)
{
    g->tcq = (int64_t)llround(tc * 4294967296.0);
    g->Tq = (int64_t)llround(T * 4294967296.0);
    g->dph = (uint32_t)(int64_t)llround(w / (2 * M_PI) * 4294967296.0);
}

/* v_n = y(t_n) e^(-j w (n - nc)) and the slope dv (per sample), Q14 / Q12
 * scaled to y's units */
static void sample_all(const grid_t *g, float *v, float *dv)
{
    for (int n = 0; n < g->nsym; n++) {
        int32_t o[4];
        interp(g->y, g->ny, g->tcq + (int64_t)(n - g->nc) * g->Tq, o);
        float c, s;
        phasor((uint32_t)(n - g->nc) * g->dph, &c, &s);
        float zr = o[0] * (1.0f / 16384), zi = o[1] * (1.0f / 16384);
        float dr = o[2] * (1.0f / 4096), di = o[3] * (1.0f / 4096);
        v[2 * n] = zr * c + zi * s; v[2 * n + 1] = zi * c - zr * s;
        dv[2 * n] = dr * c + di * s; dv[2 * n + 1] = di * c - dr * s;
    }
}

/* the correction m = (conj(A) w - B conj(w)) / (|A|^2 - |B|^2), w = v - C,
 * as m = P w + Q conj(w) with P, Q floats */
typedef struct { float pr, pi, qr, qi, cr, ci; } corr_t;

static int corr_make(cx A, cx B, cx C, corr_t *k)
{
    double det = cx_n2(A) - cx_n2(B);
    if (!(fabs(det) > 1e-30)) return -1;
    k->pr = (float)(A.r / det); k->pi = (float)(-A.i / det);
    k->qr = (float)(-B.r / det); k->qi = (float)(-B.i / det);
    k->cr = (float)C.r; k->ci = (float)C.i;
    return 0;
}

static void corr_apply(const corr_t *k, float vr, float vi, float *mr, float *mi)
{
    float wr = vr - k->cr, wi = vi - k->ci;
    *mr = k->pr * wr - k->pi * wi + k->qr * wr + k->qi * wi;
    *mi = k->pr * wi + k->pi * wr + k->qi * wr - k->qr * wi;
}

/* least squares of v = A d + B conj(d) + C over the decisions (from the
 * per-point counts and sums of v); BPSK: B = 0 */
static int fit_abc(int nc, int bpsk, const double *cnt, const double *sr, const double *si,
                   const float *ci, const float *cq, cx *A, cx *B, cx *C)
{
    int n = bpsk ? 2 : 3;
    cx G[3][3], b[3], x[3];
    memset(G, 0, sizeof G); memset(b, 0, sizeof b); memset(x, 0, sizeof x);
    for (int p = 0; p < nc; p++) {
        if (cnt[p] <= 0) continue;
        cx ph[3];
        ph[0] = cx_mk(ci[p], cq[p]);
        if (bpsk) ph[1] = cx_mk(1, 0);
        else { ph[1] = cx_mk(ci[p], -cq[p]); ph[2] = cx_mk(1, 0); }
        cx S = cx_mk(sr[p], si[p]);
        for (int r = 0; r < n; r++) {
            for (int c = 0; c < n; c++) {
                cx t = cx_mul(cx_cj(ph[r]), ph[c]);
                G[r][c] = cx_add(G[r][c], cx_mk(t.r * cnt[p], t.i * cnt[p]));
            }
            b[r] = cx_add(b[r], cx_mul(cx_cj(ph[r]), S));
        }
    }
    if (cx_solve(n, G, b, x)) return -1;
    *A = x[0];
    if (bpsk) { *B = cx_mk(0, 0); *C = x[1]; }
    else { *B = x[1]; *C = x[2]; }
    return 0;
}

/* the symbol phase that brings the symbols' moduli closest to the
 * constellation's rings (|s|^2 / mean: 1 for PSK; 0.2, 1, 1.8 for 16QAM):
 * independent of the carrier, and sharper than |y|^2's line on short
 * records or small roll-offs. 16 phases across a symbol on at most the 300
 * symbols around the centre, parabola through the best three. Returns the
 * shift of t_c (samples, within half a symbol). */
static double timing_search(grid_t *g, double tc, double T, int qam, float *v, float *dv)
{
    grid_t h = *g;
    int n0 = g->nsym > 300 ? g->nc - 150 : 0;
    h.nsym = g->nsym > 300 ? 300 : g->nsym;
    h.nc = g->nc - n0;
    double D[16];
    for (int j = 0; j < 16; j++) {
        double sh = (j < 8 ? j : j - 16) * T / 16;
        grid_set(&h, tc + sh, T, 0);
        sample_all(&h, v, dv);
        double s2 = 0, d = 0;
        for (int i = 0; i < h.nsym; i++) s2 += v[2 * i] * v[2 * i] + v[2 * i + 1] * v[2 * i + 1];
        float ip = (float)(h.nsym / (s2 + 1e-30));
        /* 16QAM: the rings' scale by least squares (a short record's mean
         * power is not the constellation's: the mix of points varies) */
        for (int it = 0; qam && it < 3; it++) {
            double sr = 0, rr = 0;
            for (int i = 0; i < h.nsym; i++) {
                float p2 = v[2 * i] * v[2 * i] + v[2 * i + 1] * v[2 * i + 1], m = p2 * ip;
                float ring = m < 0.6f ? 0.2f : m < 1.4f ? 1.0f : 1.8f;
                sr += p2 * ring; rr += ring * ring;
            }
            if (sr > 0) ip = (float)(rr / sr);
        }
        for (int i = 0; i < h.nsym; i++) {
            float m = (v[2 * i] * v[2 * i] + v[2 * i + 1] * v[2 * i + 1]) * ip, e;
            if (qam) e = m < 0.6f ? m - 0.2f : m < 1.4f ? m - 1 : m - 1.8f;
            else e = m - 1;
            d += e * e;
        }
        D[j] = d;
    }
    int jb = 0;
    for (int j = 1; j < 16; j++) if (D[j] < D[jb]) jb = j;
    double l = D[(jb + 15) & 15], m = D[jb], r = D[(jb + 1) & 15], den = l - 2 * m + r, off = 0;
    if (den > 0) off = 0.5 * (l - r) / den;
    if (off > 0.5) off = 0.5;
    if (off < -0.5) off = -0.5;
    double sh = ((jb < 8 ? jb : jb - 16) + off) * T / 16;
    return sh;
}

/* ---------------------------------------------------------------- refinement */
typedef struct {
    int fmt, nc, bpsk;
    const float *ci, *cq;
    float *v, *dv;              /* the symbols (rotated) and their slopes */
    uint8_t *dec;
    grid_t g;
    double tc, T, w;            /* centre symbol's time, samples a symbol, rad a symbol */
    cx A, B, C;
} dd_t;

/* starting point: phase from the M-th power of the symbols, gain from their
 * rms, no imbalance or offset */
static void dd_start(dd_t *s, int M)
{
    double pr = 0, pi = 0, s2 = 0, er = 0, ei = 0;
    for (int i = 0; i < s->g.nsym; i++) s2 += s->v[2 * i] * s->v[2 * i] + s->v[2 * i + 1] * s->v[2 * i + 1];
    float g = (float)(1 / sqrt(s2 / s->g.nsym + 1e-30));
    for (int i = 0; i < s->g.nsym; i++) {
        float a = s->v[2 * i] * g, b = s->v[2 * i + 1] * g;
        for (int m = 1; m < M; m <<= 1) { float t2 = a * a - b * b; b = 2 * a * b; a = t2; }
        pr += a; pi += b;
    }
    for (int k = 0; k < s->nc; k++) {                            /* mean of the ideal points ^ M */
        double a = s->ci[k], b = s->cq[k];
        for (int m = 1; m < M; m <<= 1) { double t2 = a * a - b * b; b = 2 * a * b; a = t2; }
        er += a; ei += b;
    }
    double phi = (atan2(pi, pr) - atan2(ei, er)) / M, gain = sqrt(s2 / s->g.nsym);
    s->A = cx_mk(gain * cos(phi), gain * sin(phi));
    s->B = s->C = cx_mk(0, 0);
}

/* decisions with the current correction, then the least-squares fit of A,
 * B, C on them (per-point sums: two additions a symbol) */
static int dd_fit(dd_t *s, corr_t *K, float *mi_out, float *mq_out)
{
    double cnt[16], sr[16], si[16];
    memset(cnt, 0, sizeof cnt); memset(sr, 0, sizeof sr); memset(si, 0, sizeof si);
    if (corr_make(s->A, s->B, s->C, K)) return -1;
    for (int i = 0; i < s->g.nsym; i++) {
        float mr, mi;
        corr_apply(K, s->v[2 * i], s->v[2 * i + 1], &mr, &mi);
        int d = slice(s->fmt, mr, mi);
        s->dec[i] = (uint8_t)d;
        if (mi_out) { mi_out[i] = mr; mq_out[i] = mi; }
        cnt[d] += 1; sr[d] += s->v[2 * i]; si[d] += s->v[2 * i + 1];
    }
    return fit_abc(s->nc, s->bpsk, cnt, sr, si, s->ci, s->cq, &s->A, &s->B, &s->C);
}

/* iterated: decisions and fit, then one Gauss-Newton step of the phase
 * ramp (from Im(conj(u) e), u the model point, e the residual) and of the
 * timing (minimise sum |e + q (d0 + d1 n')|^2, q the slope), re-sampling.
 * Returns the passes made, -1 on a singular fit. */
static int dd_loop(dd_t *s, int maxit)
{
    float ur[16], ui[16], un2[16];
    corr_t K;
    double half = s->g.nsym / 2.0;
    int it;
    for (it = 0; it < maxit; it++) {
        if (dd_fit(s, &K, NULL, NULL)) return -1;
        for (int k = 0; k < s->nc; k++) {
            cx d = cx_mk(s->ci[k], s->cq[k]);
            cx u = cx_add(cx_add(cx_mul(s->A, d), cx_mul(s->B, cx_cj(d))), s->C);
            ur[k] = (float)u.r; ui[k] = (float)u.i; un2[k] = (float)cx_n2(u);
        }
        double fn = 0, fd = 0, S0 = 0, S1 = 0, S2 = 0, R0 = 0, R1 = 0;
        for (int i = 0; i < s->g.nsym; i++) {
            int d = s->dec[i];
            float er = s->v[2 * i] - ur[d], ei = s->v[2 * i + 1] - ui[d];
            float np = (float)(i - s->g.nc);
            float qr = s->dv[2 * i], qi = s->dv[2 * i + 1];
            float qq = qr * qr + qi * qi, re = qr * er + qi * ei;
            fn += np * (ur[d] * ei - ui[d] * er);
            fd += np * np * un2[d];
            S0 += qq; S1 += np * qq; S2 += np * np * qq;
            R0 += re; R1 += np * re;
        }
        double dw = fd > 0 ? fn / fd : 0, det = S0 * S2 - S1 * S1, d0 = 0, d1 = 0;
        if (det > 0) { d0 = -(S2 * R0 - S1 * R1) / det; d1 = -(S0 * R1 - S1 * R0) / det; }
        /* damping: at most a quarter symbol of shift or drift, half a radian of ramp */
        double lim = 0.25 * s->T;
        if (fabs(d0) > lim) d0 = d0 > 0 ? lim : -lim;
        if (fabs(d1) * half > lim) d1 = (d1 > 0 ? lim : -lim) / half;
        if (fabs(dw) * half > 0.5) dw = (dw > 0 ? 0.5 : -0.5) / half;
        s->w += dw; s->tc += d0; s->T += d1;
        grid_set(&s->g, s->tc, s->T, s->w);
        sample_all(&s->g, s->v, s->dv);
        if (it >= 1 && fabs(d0) < 1e-4 * s->T && fabs(d1) * half < 1e-4 * s->T && fabs(dw) * half < 1e-4) return it + 1;
    }
    return it;
}

/* ---------------------------------------------------------------- matched filter pass */
typedef struct {
    const svsa_cfg_t *c;
    const plan_t *p;
    sfft_t pl;
    int32_t *Z, *Y;
    int logN, eZ;               /* Z true (codes) = Z 2^eZ */
} mf_t;

/* y = the matched filter (centre f_off, symbol rate rs) of the record;
 * returns 0 and *ey (y codes = y 2^ey), -1 if y is all zero */
static int mf_pass(mf_t *m, double f_off, double rs, int *ey)
{
    const plan_t *p = m->p;
    matched(m->Z, p->N, p->U, p->fsd / p->N, f_off, rs, m->c->alpha, m->Y);
    int e = inverse(&m->pl, m->Y, p->U * p->N, p->ny, m->logN);
    if (e == INT32_MIN) return -1;
    *ey = e + m->eZ;
    return 0;
}

/* ---------------------------------------------------------------- run */
void svsa_free(svsa_res_t *r)
{
    if (!r) return;
    free(r->si); free(r->sq); free(r->dec);
    free(r->eye_i); free(r->eye_q); free(r->vi); free(r->vq);
    r->si = r->sq = r->eye_i = r->eye_q = r->vi = r->vq = NULL;
    r->dec = NULL;
    r->nsym = r->eye_n = r->vec_n = 0;
}

/* the corrected trace point at symbol n + j / S (TqS = T / S, dphS the ramp / S) */
static void trace_point(const grid_t *g, const corr_t *k, int n, int j, int64_t TqS, int32_t dphS, float *mr, float *mi)
{
    int32_t o[4];
    interp(g->y, g->ny, g->tcq + (int64_t)(n - g->nc) * g->Tq + j * TqS, o);
    float c, s;
    phasor((uint32_t)(n - g->nc) * g->dph + (uint32_t)((int64_t)j * dphS), &c, &s);
    float zr = o[0] * (1.0f / 16384), zi = o[1] * (1.0f / 16384);
    corr_apply(k, zr * c + zi * s, zi * c - zr * s, mr, mi);
}

int svsa_run(const svsa_cfg_t *cfg, const int16_t *x, int n, double vpc, svsa_res_t *r)
{
    if (!r) return -1;
    memset(r, 0, sizeof *r);
    char *err = r->err;
    if (!cfg || !x) FAIL("no configuration or no samples");
    plan_t p;
    if (make_plan(cfg, n, &p, err)) return -1;
    tables_init();
    int M, nc = con_make(cfg->fmt, r->con_i, r->con_q, &M), bpsk = cfg->fmt == SV_BPSK;
    r->ncon = nc;
    r->decim = p.D; r->taps = p.taps; r->sps = p.sps; r->sps_eye = p.sps_e;

    int16_t *xs = NULL;
    mf_t mf;
    dd_t s;
    sddc_t dd;
    memset(&mf, 0, sizeof mf);
    memset(&s, 0, sizeof s);
    memset(&dd, 0, sizeof dd);
    mf.c = cfg; mf.p = &p;
    int ret = -1;
#undef FAIL
#define FAIL(...) do { snprintf(err, 96, __VA_ARGS__); goto out; } while (0)

    /* the carrier to mix with */
    int mx = 0;
    for (int i = 0; i < n; i++) { int a = x[i] < 0 ? -x[i] : x[i]; if (a > mx) mx = a; }
    if (!mx) FAIL("no signal (all samples zero)");
    double fc0 = cfg->fc;
    if (fc0 == 0) {
        if (find_carrier(x, n, &p, cfg, &fc0, err)) goto out;
        double bh = (1 + cfg->alpha) / 2 * cfg->rsym;
        if (fc0 - bh <= 0 || fc0 + bh >= cfg->fs / 2) FAIL("carrier found at %.6g Hz: band outside 0 .. fs / 2", fc0);
    }
    double t = fc0 / cfg->fs;                                     /* as sddc_run rounds it */
    uint32_t mixq = (uint32_t)(int64_t)llround((t - floor(t)) * 4294967296.0);
    double fmix = mixq / 4294967296.0 * cfg->fs;

    /* DDC on a copy shifted to the full int16 range, then the FFT of z */
    int sh = 0;
    while (sh < 15 && (mx << (sh + 1)) <= 32767) sh++;
    const int16_t *xd = x;
    if (sh) {
        xs = malloc((size_t)n * sizeof *xs);
        if (!xs) FAIL("no memory");
        for (int i = 0; i < n; i++) xs[i] = (int16_t)(x[i] * (1 << sh));
        xd = xs;
    }
    int N = p.N, UN = p.U * p.N, ny = p.ny;
    mf.logN = sfft_ilog2((uint32_t)N);
    mf.Z = malloc((size_t)N * 8);
    mf.Y = malloc((size_t)UN * 8);
    if (!mf.Z || !mf.Y) FAIL("no memory");
    if (sddc_init(&dd, p.D, p.taps, p.cut)) FAIL("no memory (DDC)");
    int nd = sddc_run(&dd, xd, n, fc0 / cfg->fs, mf.Z, p.nd);
    sddc_free(&dd);
    free(xs); xs = NULL;
    if (nd != p.nd) FAIL("DDC gave %d samples, %d expected", nd, p.nd);
    memset(mf.Z + 2 * nd, 0, (size_t)(N - nd) * 8);
    uint32_t mz = max_abs(mf.Z, 2 * nd);
    if (!mz) FAIL("no signal after the DDC");
    int sz = 26 - sfft_ilog2(mz);
    shift_all(mf.Z, 2 * nd, sz);
    if (sfft_init(&mf.pl, UN)) FAIL("no memory (FFT)");
    int eF = 0;
    if (p.U == 2) sfft_cfft(&mf.pl, mf.Z, &eF); else sfft_cfft_full(&mf.pl, mf.Z, &eF);
    mf.eZ = eF - sh - sz;

    /* carrier, coarse: the centre of the band */
    double df = p.fsd / N, bh = (1 + cfg->alpha) / 2 * cfg->rsym, sig;
    double fcen = centroid(mf.Z, N, nd, df, bh, cfg->rsym, &sig);
    if (sig < 0.005 * cfg->rsym) sig = 0.005 * cfg->rsym;
    int ey;
    if (mf_pass(&mf, fcen, cfg->rsym, &ey)) FAIL("no signal in the band");

    /* symbol clock (|y|^2 does not care about the carrier) */
    int edge = (int)ceil(p.E * p.sps);
    double avail = (ny - 2 * edge) / p.sps;
    int lb = (int)(avail / 3);                                   /* blocks of 64 .. 128 symbols */
    if (lb < 64) lb = 64;
    if (lb > 128) lb = 128;
    double t0, T, q;
    if (om_timing(mf.Y, edge, ny - edge, p.sps, lb, &t0, &T, &q)) FAIL("no signal in the band");
    if (q < 0.003 || fabs(T / p.sps - 1) > 0.01)
        FAIL("no symbol clock found (line %.3g, rate %+.0f ppm)", q, (p.sps / T - 1) * 1e6);

    /* the symbol grid */
    double lo = edge, hi = ny - 1 - edge;
    double first = t0 + ceil((lo - t0) / T) * T;
    int nsym = (int)floor((hi - first) / T) + 1;
    if (nsym > p.nsym_max) nsym = p.nsym_max;
    if (nsym < MIN_SYM) FAIL("fewer than %d symbols (%d)", MIN_SYM, nsym);
    s.fmt = cfg->fmt; s.nc = nc; s.bpsk = bpsk; s.ci = r->con_i; s.cq = r->con_q;
    s.g.y = mf.Y; s.g.ny = ny; s.g.nsym = nsym; s.g.nc = nsym / 2;
    s.tc = first + s.g.nc * T; s.T = T; s.w = 0;
    s.v = malloc((size_t)nsym * 8);
    s.dv = malloc((size_t)nsym * 8);
    s.dec = r->dec = malloc((size_t)nsym);
    r->si = malloc((size_t)nsym * 4);
    r->sq = malloc((size_t)nsym * 4);
    if (!s.v || !s.dv || !r->si || !r->sq || !r->dec) FAIL("no memory");

    /* the symbol phase by the symbols' moduli */
    s.tc += timing_search(&s.g, s.tc, s.T, cfg->fmt == SV_16QAM, s.v, s.dv);

    /* carrier, fine: the M-th power line of the symbols (aliased every
     * rsym / M); the alias by the centroid and by the line in the M-th
     * power of the oversampled y (true: the strongest of its cyclic lines) */
    grid_set(&s.g, s.tc, s.T, 0);
    sample_all(&s.g, s.v, s.dv);
    double fsym, ratio;
    int used;
    int rc = sym_mpower(s.v, nsym, M, cfg->fmt == SV_16QAM, &mf.pl, &fsym, &ratio, &used);
    if (rc) FAIL(rc == -2 ? "no memory" : "no signal in the band");
    double rs = p.fy / T;                                         /* the symbol rate found */
    int ka = (edge + p.U - 1) / p.U, kb = (ny - edge) / p.U;
    rc = mpower_fft(mf.Y, p.U, N, ka, kb, M, &mf.pl);
    if (rc) FAIL(rc == -2 ? "no memory" : "no signal in the band");
    int Nm = mp_fft_len(N);
    double f_off = 0, best = -1, dfm = p.fsd / Nm;
    for (int k = -M; k <= M; k++) {
        double f = (fsym + k) * rs / M, d = (f - fcen) / sig;
        if (fabs(f - fcen) > 0.5 * cfg->rsym || fabs(f) + bh >= p.fsd / 2) continue;
        double sc = wscore(mf.Y, Nm, f * M / dfm) * exp(-0.5 * d * d);
        if (sc > best) { best = sc; f_off = f; }
    }
    /* a line holding at least a quarter of the symbols' M-th power (noise:
     * about ln(FFT size) over the mean) */
    if (ratio < 6 || ratio < 0.25 * used || best < 0)
        FAIL("no carrier found (no %d-th power line: %.1f over the mean, %d symbols)", M, ratio, used);

    /* the matched filter on the carrier at the rate found, the symbols again */
    if (mf_pass(&mf, f_off, rs, &ey)) FAIL("no signal in the band");
    s.w = 2 * M_PI * f_off / rs;
    grid_set(&s.g, s.tc, s.T, s.w);
    sample_all(&s.g, s.v, s.dv);
    dd_start(&s, M);

    /* decision-directed refinement; once more on a filter at the refined
     * rate if the clock moved by more than 30 ppm */
    int it = dd_loop(&s, MAX_ITER);
    if (it < 0) FAIL("lock failed (singular fit)");
    double rs2 = p.fy / s.T;
    if (fabs(rs2 / rs - 1) > 30e-6) {
        int ey2;
        if (mf_pass(&mf, s.w * rs2 / (2 * M_PI), rs2, &ey2)) FAIL("no signal in the band");
        double k = ldexp(1.0, ey - ey2);                          /* y's new scale */
        s.A = cx_mk(s.A.r * k, s.A.i * k); s.B = cx_mk(s.B.r * k, s.B.i * k); s.C = cx_mk(s.C.r * k, s.C.i * k);
        ey = ey2;
        grid_set(&s.g, s.tc, s.T, s.w);
        sample_all(&s.g, s.v, s.dv);
        int it2 = dd_loop(&s, MAX_ITER);
        if (it2 < 0) FAIL("lock failed (singular fit)");
        it += it2;
    }
    r->iters = it;
    sfft_free(&mf.pl);
    free(mf.Z); mf.Z = NULL;

    /* the final fit on the final samples, then the decisions and metrics */
    corr_t K;
    if (dd_fit(&s, &K, NULL, NULL)) FAIL("lock failed (singular fit)");
    cx A = s.A, B = s.B, C = s.C;                                 /* what the symbols get (K) */
    if (dd_fit(&s, &K, r->si, r->sq)) FAIL("lock failed (singular fit)");
    r->nsym = nsym;
    double se = 0, smag = 0, sph = 0, srr = 0, smm = 0, xr = 0, xi = 0, epk = -1;
    for (int i = 0; i < nsym; i++) {
        int d = r->dec[i];
        float mr = r->si[i], mi = r->sq[i], cr = r->con_i[d], ci = r->con_q[d];
        float er = mr - cr, ei = mi - ci, e2 = er * er + ei * ei;
        se += e2;
        if (e2 > epk) { epk = e2; r->evm_pk_sym = i; }
        float mm = mr * mr + mi * mi, rr = cr * cr + ci * ci;
        float dm = sqrtf(mm) - sqrtf(rr);
        smag += dm * dm;
        float pr = mr * cr + mi * ci, pi = mi * cr - mr * ci;     /* m conj(r) */
        float a = atan2f(pi, pr);
        sph += a * a;
        srr += rr; smm += mm; xr += pr; xi += pi;
    }
    r->evm_rms_pct = 100 * sqrt(se / nsym);
    r->evm_pk_pct = 100 * sqrt(epk);
    r->mag_err_rms_pct = 100 * sqrt(smag / nsym);
    r->phase_err_rms_deg = sqrt(sph / nsym) * 180 / M_PI;
    r->mer_db = se > 0 ? 10 * log10(srr / se) : 200;
    r->rho = (xr * xr + xi * xi) / (srr * smm);
    double amp = sqrt(cx_n2(A) + cx_n2(B));
    double io = sqrt(cx_n2(C)) / amp;
    r->iq_offset_db = io > 1e-10 ? 20 * log10(io) : -200;
    if (bpsk) { r->gain_imb_db = NAN; r->quad_err_deg = NAN; }
    else {
        cx gi = cx_add(A, B), gq = cx_sub(A, B);
        r->gain_imb_db = 10 * log10(cx_n2(gi) / cx_n2(gq));
        double qd = atan2(gq.i, gq.r) - atan2(gi.i, gi.r);
        qd -= 2 * M_PI * floor(qd / (2 * M_PI) + 0.5);
        r->quad_err_deg = qd * 180 / M_PI;
    }
    r->amp_v = amp * ldexp(1.0, ey) * 2 * vpc;
    r->rsym_found = p.fy / s.T;
    r->clock_err_ppm = (r->rsym_found / cfg->rsym - 1) * 1e6;
    r->fc_found = fmix + s.w / (2 * M_PI) * r->rsym_found;
    r->freq_err_hz = cfg->fc > 0 ? r->fc_found - cfg->fc : 0;
    r->t_first = ((s.tc - s.g.nc * s.T) / p.U * p.D + (p.taps - 1) / 2.0) / cfg->fs;
    if (r->evm_rms_pct > EVM_FAIL[cfg->fmt]) FAIL("lock failed (EVM %.0f %%)", r->evm_rms_pct);

    /* eye and vector traces from the corrected matched-filter output */
    {
        int S = p.sps_e, ne = p.eye_max < nsym ? p.eye_max : nsym, nv = p.vec_max < nsym ? p.vec_max : nsym;
        int64_t TqS = s.g.Tq / S;
        int32_t dphS = (int32_t)lrint((double)(int32_t)s.g.dph / S);
        r->eye_i = malloc((size_t)ne * (2 * S + 1) * 4);
        r->eye_q = malloc((size_t)ne * (2 * S + 1) * 4);
        r->vi = malloc((size_t)nv * S * 4);
        r->vq = malloc((size_t)nv * S * 4);
        if (!r->eye_i || !r->eye_q || !r->vi || !r->vq) FAIL("no memory");
        for (int k = 0; k < ne; k++)
            for (int j = -S; j <= S; j++) {
                size_t o = (size_t)k * (2 * S + 1) + (size_t)(j + S);
                trace_point(&s.g, &K, k, j, TqS, dphS, &r->eye_i[o], &r->eye_q[o]);
            }
        for (int k = 0; k < nv; k++)
            for (int j = 0; j < S; j++) {
                size_t o = (size_t)k * S + (size_t)j;
                trace_point(&s.g, &K, k, j, TqS, dphS, &r->vi[o], &r->vq[o]);
            }
        r->eye_n = ne;
        r->vec_n = nv * S;
    }
    ret = 0;
out:
    free(xs); free(mf.Z); free(mf.Y); free(s.v); free(s.dv);
    sfft_free(&mf.pl);
    sddc_free(&dd);
    if (ret) {
        char keep[96];
        memcpy(keep, r->err, sizeof keep);
        svsa_free(r);
        memcpy(r->err, keep, sizeof keep);
    }
    return ret;
}
