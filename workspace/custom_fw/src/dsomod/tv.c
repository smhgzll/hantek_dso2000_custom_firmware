/* tv.c - the TV's arithmetic (tv.h, docs/TV.md): envelope, syncs, lines, colour.
 *
 * Integers where it runs for every sample (the processor has no floating
 * point unit), floats once a line or a run. */
#include "tv.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* -DTV_PROF: the processor's time of each step of tv_run(), in tv_prof[] (ns; docs/TV.md, "Measured") */
#ifdef TV_PROF
int64_t tv_prof[TV_PROF_N];
static int64_t g_pt;
static int64_t prof_now(void) { struct timespec t; clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t); return (int64_t)t.tv_sec * 1000000000 + t.tv_nsec; }
#define PROF0() (g_pt = prof_now())
#define PROF(i) do { int64_t t_ = prof_now(); tv_prof[i] += t_ - g_pt; g_pt = t_; } while (0)
#else
#define PROF0() do {} while (0)
#define PROF(i) do {} while (0)
#endif

/* The processor (ARM926, ARMv5TE) multiplies two halves of registers and adds in one cycle (SMLAxy), where a whole
 * 32-bit multiply takes two to four. M_BT(a, b, c) = c + a's bottom half times b's top half (signed 16 bits each).
 * Elsewhere (the tests on a PC) the same in plain C */
#if defined(__arm__) && defined(__ARM_FEATURE_DSP)
#include <arm_acle.h>
#define M_BB(a, b, c) __smlabb((int32_t)(a), (int32_t)(b), (c))
#define M_BT(a, b, c) __smlabt((int32_t)(a), (int32_t)(b), (c))
#define M_TB(a, b, c) __smlatb((int32_t)(a), (int32_t)(b), (c))
#define M_TT(a, b, c) __smlatt((int32_t)(a), (int32_t)(b), (c))
#else
static inline int32_t h_lo(uint32_t v) { return (int16_t)(uint16_t)v; }
static inline int32_t h_hi(uint32_t v) { return (int16_t)(uint16_t)(v >> 16); }
#define M_BB(a, b, c) ((c) + h_lo(a) * h_lo(b))
#define M_BT(a, b, c) ((c) + h_lo(a) * h_hi(b))
#define M_TB(a, b, c) ((c) + h_hi(a) * h_lo(b))
#define M_TT(a, b, c) ((c) + h_hi(a) * h_hi(b))
#endif

/* 4 samples at p (p 4-aligned), as one word: the first in the lowest byte */
static inline uint32_t ld4(const uint8_t *p)
{
    uint32_t v;
    memcpy(&v, __builtin_assume_aligned(p, 4), 4);
    return v;
}

/* ------------------------------------------------------------ envelope
 * The carrier near fs / 4: the samples times 1, -j, -1, j make it complex and
 * bring it near 0 Hz. Every even sample is then the real part, every odd one
 * the imaginary part half a sample away; that one is interpolated onto the even
 * places by a half-band filter (8 taps, its other band 40 dB down), and the
 * envelope is the length of the pair. The signs of the pattern fall out: what
 * is left is one sign that both parts share, and the length does not see it. */
static uint16_t g_sq[1024];                      /* sqrt(i) * 2048 for i = 256 .. 1023 */

static void sq_init(void)
{
    if (g_sq[1023]) return;
    for (int i = 256; i < 1024; i++) g_sq[i] = (uint16_t)lrint(sqrt((double)i) * 2048.0);
}

static inline int isq(uint32_t v)                /* sqrt(v), 10 bits of it right */
{
    if (!v) return 0;
    int n = __builtin_clz(v) & ~1;
    return g_sq[(v << n) >> 22] >> (n >> 1);
}

/* weights of the half-band's taps (Q12, both sides together 4096), signs of the pattern included */
#define W0 2607
#define W1 736
#define W2 308
#define W3 131

/* the half-band's taps on the odd samples o[k-4] .. o[k+3] (W3, W2, W1, W0, -W0, -W1, -W2, -W3), a pair a word */
#define PK2(lo, hi) ((uint32_t)(uint16_t)(int16_t)(hi) << 16 | (uint16_t)(int16_t)(lo))
static const uint32_t g_qc[4] = { PK2(W3, W2), PK2(W1, W0), PK2(-W0, -W1), PK2(-W2, -W3) };

/* Q of envelope sample k one at a time: at the ends the nearest odd sample in place of what is not there */
static int q_one(const uint8_t *x, int m, int k)
{
    int d0, d1, d2, d3;
    if (k >= 4 && k + 4 <= m) {
        const uint8_t *p = x + 2 * k + 1;
        d0 = p[-2] - p[0]; d1 = p[-4] - p[2]; d2 = p[-6] - p[4]; d3 = p[-8] - p[6];
    } else {
        int q[8];
        for (int i = 0; i < 8; i++) {
            int j = k - 4 + i;
            j = j < 0 ? 0 : j > m - 1 ? m - 1 : j;
            q[i] = x[2 * j + 1];
        }
        d0 = q[3] - q[4]; d1 = q[2] - q[5]; d2 = q[1] - q[6]; d3 = q[0] - q[7];
    }
    return (W0 * d0 + W1 * d1 + W2 * d2 + W3 * d3) >> 8;
}

/* Q of envelope samples k0 .. k0 + cnt - 1 into q. Two at a time where it can (x 4-aligned): five words hold the
 * odd samples o[k-4] .. o[k+4] in their halves ((w >> 8) & 0x00FF00FF), 16 one-cycle multiplies give both, the same
 * sums as q_one() */
static void env_q(int16_t *q, const uint8_t *x, int m, int k0, int cnt, int fast)
{
    int k = k0, end = k0 + cnt;
    for (; k < end && (!fast || k < 4 || (k & 1)); k++) q[k - k0] = (int16_t)q_one(x, m, k);
    const uint32_t M = 0x00FF00FFu, C01 = g_qc[0], C23 = g_qc[1], C45 = g_qc[2], C67 = g_qc[3];
    for (; k + 2 <= end && k + 5 <= m; k += 2) {
        const uint8_t *p = x + 2 * k - 8;        /* the word with o[k-4] and o[k-3] */
        uint32_t a = (ld4(p) >> 8) & M, b = (ld4(p + 4) >> 8) & M, c = (ld4(p + 8) >> 8) & M, d = (ld4(p + 12) >> 8) & M;
        uint32_t f = (ld4(p + 16) >> 8) & M;
        int32_t q0 = M_BB(a, C01, 0), q1 = M_TB(a, C01, 0);
        q0 = M_TT(a, C01, q0); q1 = M_BT(b, C01, q1);
        q0 = M_BB(b, C23, q0); q1 = M_TB(b, C23, q1);
        q0 = M_TT(b, C23, q0); q1 = M_BT(c, C23, q1);
        q0 = M_BB(c, C45, q0); q1 = M_TB(c, C45, q1);
        q0 = M_TT(c, C45, q0); q1 = M_BT(d, C45, q1);
        q0 = M_BB(d, C67, q0); q1 = M_TB(d, C67, q1);
        q0 = M_TT(d, C67, q0); q1 = M_BT(f, C67, q1);
        q[k - k0] = (int16_t)(q0 >> 8); q[k + 1 - k0] = (int16_t)(q1 >> 8);
    }
    for (; k < end; k++) q[k - k0] = (int16_t)q_one(x, m, k);
}

#define ENV_B 512                                /* envelope samples a batch (their Q in a buffer that stays in the cache) */

/* The same arithmetic as one loop with everything in it would do, in two: Q a batch at a time (env_q()), then the
 * zero at the sound, the notch and the length. (On the scope it was 152 to 209 ns a sample in one loop: eight byte
 * loads, the constants as chains of shifts and adds, 32-bit multiplies and too few registers) */
int tv_env(int16_t *e, const uint8_t *x, int n, int dc16, int sr, int si, const tv_notch_t *nz)
{
    int m = n / 2;
    if (m <= 0) return 0;
    sq_init();
    int16_t q[ENV_B];
    const int fast = !((uintptr_t)x & 3), nsi = -si;
    /* the first sample's I and Q start the filters, as if it had been there before */
    int I = (x[0] << 4) - dc16, Q = q_one(x, m, 0);
    int pi = I, pq = Q;
    int32_t xr = I, xi = Q, yr, yi;
    if (sr | si) { xr = I - ((sr * I - si * Q) >> 14); xi = Q - ((sr * Q + si * I) >> 14); }
    yr = xr; yi = xi;
    for (int k0 = 0; k0 < m; k0 += ENV_B) {
        int cnt = m - k0 < ENV_B ? m - k0 : ENV_B;
        env_q(q, x, m, k0, cnt, fast);
        const uint8_t *xe = x + 2 * k0;
        int16_t *ee = e + k0;
        if (nz) {                                /* Gapless: the zero, then a narrow notch (z - e^jw z_-1 + r e^jw y_-1) */
            /* 16-bit products here too: |(I, Q)| <= 5553 (4080 and 3767), the zero at most doubles it (11106), the
             * notch's impulse response sums to 2 at most (22212): every value fits 16 bits, the squares' sum 31 */
            const int zr = nz->zr, zi = nz->zi, nzi = -nz->zi, pr = nz->pr, pim = nz->pi, npi = -nz->pi;
            for (int j = 0; j < cnt; j++) {
                int i0 = (xe[2 * j] << 4) - dc16, q0 = q[j];
                int ar = i0 - (M_BB(sr, pi, M_BB(nsi, pq, 0)) >> 14), ai = q0 - (M_BB(sr, pq, M_BB(si, pi, 0)) >> 14);
                pi = i0; pq = q0;
                int32_t ur = ar - (M_BB(zr, xr, M_BB(nzi, xi, 0)) >> 14) + (M_BB(pr, yr, M_BB(npi, yi, 0)) >> 14);
                int32_t ui = ai - (M_BB(zr, xi, M_BB(zi, xr, 0)) >> 14) + (M_BB(pr, yi, M_BB(pim, yr, 0)) >> 14);
                xr = ar; xi = ai; yr = ur; yi = ui;
                ee[j] = (int16_t)isq((uint32_t)M_BB(ui, ui, M_BB(ur, ur, 0)));
            }
        } else if (sr | si) {                    /* Colour: the zero at the sound carrier (z - e^jw z_-1), 16-bit products */
            for (int j = 0; j < cnt; j++) {
                int i0 = (xe[2 * j] << 4) - dc16, q0 = q[j];
                int ar = i0 - (M_BB(sr, pi, M_BB(nsi, pq, 0)) >> 14), ai = q0 - (M_BB(sr, pq, M_BB(si, pi, 0)) >> 14);
                pi = i0; pq = q0;
                ee[j] = (int16_t)isq((uint32_t)M_BB(ai, ai, M_BB(ar, ar, 0)));
            }
        } else {
            for (int j = 0; j < cnt; j++) {
                int i0 = (xe[2 * j] << 4) - dc16, q0 = q[j];
                ee[j] = (int16_t)isq((uint32_t)M_BB(q0, q0, M_BB(i0, i0, 0)));
            }
        }
    }
    return m;
}

void tv_dc(tv_t *tv, const uint8_t *x, int n)
{
    uint32_t s = 0;
    int k = 0;
    for (int i = 0; i < n; i += 4, k++) s += x[i] + x[i + 1];     /* (two neighbours: the carrier's halves cancel) */
    if (!k) return;
    int dc = (int)(s * 8 / (uint32_t)k);         /* mean * 16 */
    tv->dc16 = tv->dc16 ? tv->dc16 + (dc - tv->dc16) / 4 : dc;
}

/* --------------------------------------------------------- sample rate */
double tv_fold(double fs, double f, int *mirror)
{
    double a = fmod(f, fs);
    if (mirror) *mirror = a > fs / 2;
    return a <= fs / 2 ? a - fs / 4 : fs * 0.75 - a;
}

double tv_gap_width(double fs, double f, double *under)
{
    int mir;
    double c = tv_fold(fs, f, &mir), room = 0.184 * fs;
    /* the picture: 0.75 MHz under its carrier where the half-band filter passes it, and as far above as it does */
    if (under) *under = mir ? room - c : c + room;
    return mir ? c + room : room - c;
}

int tv_pick_gapless(double f, int *div, double *off, double *bw)
{
    double best = -1e9, boff = 0, bb = 0;
    int bdiv = 24;
    for (int d = 24; d <= 31; d++) {
        int mir;
        double fs = 250e6 / d, c = tv_fold(fs, f, &mir), s = mir ? -1 : 1, room = 0.184 * fs, under, b = tv_gap_width(fs, f, &under);
        if (under < 0.75e6 || b < 1.5e6) continue;
        /* the sound: where it falls on the picture (folded back), the farther from the carrier the better; near 0 or
         * fs / 2 it lies on itself */
        double a = fmod(f + TV_SOUND, fs), fa = a > fs / 2 ? fs - a : a;
        if (fa < 150e3 || fa > fs / 2 - 150e3) continue;
        double zs = tv_fold(fs, f + TV_SOUND, NULL), v = (zs - c) * s;
        double score = fmin(b, 3.5e6) + (fabs(zs) > room ? 1e6 : 0.4 * fmin(fabs(v), 2.5e6)) - (fabs(v) < 0.5e6 ? 2e6 : 0);
        if (score > best) { best = score; bdiv = d; boff = c; bb = b; }
    }
    if (div) *div = bdiv;
    if (off) *off = boff;
    if (bw) *bw = bb;
    return best > -1e9 ? 0 : -1;
}

/* the picture from 0.9 MHz under its carrier to 5 MHz over it (the colour's side bands) where the half-band filter passes
 * all (0.184 fs): mv, how far inside; the sound (5.5 MHz) at least on this side of fs / 4: ms. Both >= 0: it fits */
static int fits(double fs, double f, double *mv, double *ms, double *c)
{
    int mir;
    double cc = tv_fold(fs, f, &mir), s = mir ? -1 : 1;
    double a = cc - 0.9e6 * s, b = cc + 5.0e6 * s, lo = fmin(a, b), hi = fmax(a, b), room = 0.184 * fs;
    double v = fmin(room - hi, lo + room), w = 0.25 * fs - fabs(cc + TV_SOUND * s);
    if (mv) *mv = v;
    if (ms) *ms = w;
    if (c) *c = cc;
    return v >= 0 && w >= 0;
}

int tv_fits(double fs, double f) { return fits(fs, f, NULL, NULL, NULL); }

int tv_pick(double f, int *div, double *off)
{
    double best = -1e9, boff = 0;
    int bdiv = 10, fit = 0;
    for (int d = 8; d <= 14; d++) {
        double fs = 250e6 / d, mv, ms, c;
        int ok = fits(fs, f, &mv, &ms, &c);
        double score = (ok ? 10e6 : 0) + fmin(mv, 1e6) + fmin(ms, 0) + d * 0.1e6;      /* (a lower rate: more of the time is received) */
        if (score > best) { best = score; bdiv = d; boff = c; fit = ok; }
    }
    if (div) *div = bdiv;
    if (off) *off = boff;
    return fit ? 0 : -1;
}

/* --------------------------------------------------------------- setup */
void tv_init(tv_t *tv, double fs, double fv)
{
    int colour = tv->colour, swap = tv->swap, b = tv->bright, c = tv->contrast, s = tv->sat;
    memset(tv, 0, sizeof *tv);
    tv->colour = colour; tv->swap = swap; tv->bright = b; tv->contrast = c; tv->sat = s;
    tv->fs = fs;
    tv->fv = fv;
    tv->fe = fs / 2;
    tv->off = tv_fold(fs, fv, &tv->mirror);
    /* the sound carrier in the pairs: where it folds to (off + 5.5 MHz, - when folded the other way, unless it folds
     * again), and half their rate more for the sign that both parts share (tv_env()) */
    double zs = tv_fold(fs, fv + TV_SOUND, NULL), zc = tv_fold(fs, fv + TV_FSC, NULL);
    double w = 2 * M_PI * (zs + tv->fe / 2) / tv->fe;
    tv->scr = (int)lrint(cos(w) * 16384); tv->sci = (int)lrint(sin(w) * 16384);
    /* without colour: a narrow notch where the subcarrier lies (a pattern on coloured parts otherwise, and the
     * stronger where it folds near the picture's carrier), if it lies among the pairs at all */
    if (fabs(zc) < 0.45 * tv->fe) {
        double wc = 2 * M_PI * (zc + tv->fe / 2) / tv->fe, r = 0.85;
        tv->cn.zr = (int)lrint(cos(wc) * 16384); tv->cn.zi = (int)lrint(sin(wc) * 16384);
        tv->cn.pr = (int)lrint(r * cos(wc) * 16384); tv->cn.pi = (int)lrint(r * sin(wc) * 16384);
        if (!tv->cn.zr) tv->cn.zr = 1;           /* (0 means none) */
    }
    /* what the zero leaves of the subcarrier, against the picture's carrier (the colour is scaled by its burst anyway) */
    tv->cgain = (float)(fabs(sin(M_PI * (zc - zs) / tv->fe)) / fabs(sin(M_PI * (tv->off - zs) / tv->fe)));
    tv->P = tv->fe / TV_FH;
    /* the luminance's notch on the subcarrier, and the chroma's window: as many samples as put a zero onto twice the
     * subcarrier, twice as many (the same zero) as long as it stays under 0.9 us: less noise */
    double fsc = TV_FSC / tv->fe, f2 = fabs(2 * fsc - floor(2 * fsc + 0.5)), bw = 1e9;
    tv->cw = cos(2 * M_PI * fsc);
    tv->W = 7;
    for (int k = 5; k <= 12; k++) {
        double r = fabs(sin(M_PI * k * f2) / (k * sin(M_PI * f2)));
        if (r < bw) { bw = r; tv->W = k; }
    }
    if (2 * tv->W <= 0.9 * tv->fe * 1e-6 + 1) tv->W *= 2;
    tv->vsw = -1;
    sq_init();
}

/* ---------------------------------------------------------------- syncs */
typedef struct { float t0, t1; int kind; } pulse_t;
enum { PK_NONE, PK_H, PK_E, PK_B };
#define MAXP 96

/* the pulses above thr (envelope, 16ths) in the mean of B samples (about half a microsecond: the noise sqrt(B)
 * times smaller, the pulses hardly wider): leading and trailing edge; those cut by the run's ends are left out. The
 * window's sum runs along (one sample in, one out); where an edge is, it is counted again backwards. (It was a
 * prefix sum in an array of 160 KB, which the cache does not hold: three times the time on the scope) */
static inline int win_sum(const int16_t *e, int a, int B)
{
    int v = 0;
    for (int i = 0; i < B; i++) v += e[a + i];
    return v;
}

static int find_pulses(const int16_t *e, int m, int thr, int hy, double fe, int B, pulse_t *p)
{
    int h = B / 2, n = 0, in = 0, lo = h + 1, hi = m - B + h;
    float t0 = 0, mid = (float)(B - 1) / 2.f - (float)h;      /* (the window's middle against k) */
    int T = thr * B, H = hy * B;
#define SUM(k) win_sum(e, (k) - h, B)
    if (lo + 1 >= hi) return 0;
    int v = SUM(lo + 1);
    for (int k = lo + 1; k < hi; v += e[k + 1 - h + B - 1] - e[k - h], k++) {
        if (!in && v > T + H) {
            int j = k;
            while (j > lo + 1 && SUM(j - 1) > T) j--;
            int a = SUM(j - 1), b = SUM(j);
            t0 = j == lo + 1 ? -1 : (float)(j - 1) + mid + (b > a ? (float)(T - a) / (float)(b - a) : 0.5f);
            in = 1;
        } else if (in && v < T - H) {
            int j = k;
            while (j > lo + 1 && SUM(j - 1) < T) j--;
            int a = SUM(j - 1), b = SUM(j);
            float t1 = (float)(j - 1) + mid + (a > b ? (float)(a - T) / (float)(a - b) : 0.5f);
            in = 0;
            if (t0 >= 0 && n < MAXP) {
                float w = (t1 - t0) / (float)fe * 1e6f;
                p[n].t0 = t0; p[n].t1 = t1;
                p[n].kind = w >= 3.4f && w <= 6.5f ? PK_H : w >= 1.4f && w < 3.4f ? PK_E : w >= 14.f && w <= 31.f ? PK_B : PK_NONE;
                n++;
            }
        }
    }
#undef SUM
    return n;
}

static float mean_at(const int16_t *e, int m, double from, double to)
{
    int a = (int)ceil(from), b = (int)floor(to);
    if (a < 0) a = 0;
    if (b > m - 1) b = m - 1;
    if (b < a) return -1;
    int32_t s = 0;
    for (int k = a; k <= b; k++) s += e[k];
    return (float)s / (float)(b - a + 1);
}

/* ---------------------------------------------------------------- colour */
static int16_t g_sin[1024];                      /* sin, Q14 */
static uint16_t g_g565[256];
static void sin_init(void)
{
    if (g_sin[256]) return;
    for (int i = 0; i < 1024; i++) g_sin[i] = (int16_t)lrint(sin(2 * M_PI * i / 1024.0) * 16384.0);
    for (int v = 0; v < 256; v++) g_g565[v] = (uint16_t)((v >> 3) << 11 | (v >> 2) << 5 | (v >> 3));
}

/* the chroma demodulated around position c (envelope samples), w samples: Sc - j Ss of (e - its own low part) e^-j psi */
typedef struct { int32_t c, s; } cplx_t;

static inline int clamp8(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }

static inline uint16_t rgb565(int r, int g, int b, int swap)
{
    r = clamp8(r); g = clamp8(g); b = clamp8(b);
    if (swap) { int t = r; r = b; b = t; }
    return (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | (b >> 3));
}

/* ---------------------------------------------------------------- angles */
static uint16_t g_at[1025];                      /* atan(i / 1024), 65536 a turn, 4 times over (so 32768 at 45 degrees) */
static uint32_t g_rc[512];                       /* 2^26 / (512 + i + 0.5) */

static void at_init(void)
{
    if (g_at[1024]) return;
    for (int i = 0; i <= 1024; i++) g_at[i] = (uint16_t)lrint(atan(i / 1024.0) / (2 * M_PI) * 65536.0 * 4.0);
    for (int i = 0; i < 512; i++) g_rc[i] = (uint32_t)lrint(67108864.0 / (512 + i + 0.5));
}

/* the angle of (x, y), 65536 a turn */
static inline uint16_t iatan2(int32_t y, int32_t x)
{
    uint32_t ax = x < 0 ? 0u - (uint32_t)x : (uint32_t)x, ay = y < 0 ? 0u - (uint32_t)y : (uint32_t)y;
    int sw = ay > ax;
    uint32_t big = sw ? ay : ax, small = sw ? ax : ay;
    if (!big) return 0;
    int n = __builtin_clz(big);
    big <<= n; small <<= n;
    uint32_t r = ((small >> 17) * g_rc[(big >> 22) - 512]) >> 15;        /* small / big, Q16 (about) */
    if (r > 65536) r = 65536;
    uint32_t i = r >> 6, f = r & 63;
    uint32_t a = (g_at[i] + (((uint32_t)(g_at[i + (i < 1024)] - g_at[i]) * f) >> 6) + 2) >> 2;     /* 0 .. 8192 */
    if (sw) a = 16384 - a;
    if (x < 0) a = 32768 - a;
    return (uint16_t)(y < 0 ? 65536 - a : a);
}

/* -------------------------------------------------------------- a run */
typedef struct {
    double s;                                    /* the line's start, envelope samples into the run */
    int n;                                       /* lines since v0 */
    int line;                                    /* 0 .. 624: line - 1 */
    float tip, blank;
    cplx_t burst;                                /* demodulated burst, 0: none */
    int sw;                                      /* PAL: -1 V turned round, 1 not, 0 unknown */
    int32_t rr, ri;                              /* the burst turned back by 45 or 135 degrees: the subcarrier's phase, its length the burst's */
    uint32_t th;                                 /* that phase, Q32, as the mean of five lines */
} line_t;

/* the luminance of a line's samples k (k - kA in g_yf), 4 times the envelope, the notch on the subcarrier in it (na);
 * then a pixel's Y: between two samples, the blanking level taken off, times the gain (Q18; SMLAWB, one cycle, where
 * the gain fits 16 bits: (a * g) >> 16 >> 2 is the same as (a * g) >> 18) */
#if defined(__arm__) && defined(__ARM_FEATURE_DSP)
#define M_WB(a, b) __smlawb((int32_t)(a), (int32_t)(b), 0)
#else
#define M_WB(a, b) ((int32_t)(((int64_t)(int32_t)(a) * (int16_t)(b)) >> 16))
#endif
static inline __attribute__((always_inline)) int lum_y(const int32_t *yf, int32_t pos, int lb, int gq, int boff, const int fast)
{
    int k = pos >> 16, fr = pos >> 8 & 255;
    int y0 = yf[k], y1 = yf[k + 1];
    int yv = y0 + (((y1 - y0) * fr) >> 8);
    return fast ? (M_WB(lb - yv, gq) >> 2) + boff : (int)(((int64_t)(lb - yv) * gq >> 18) + boff);
}

/* a black and white row: two pixels a store (o 4-aligned) */
static inline __attribute__((always_inline)) void row_grey(uint16_t *o, const int32_t *yf, int32_t pos, int32_t ds, int lb, int gq, int boff, const int fast)
{
    for (int xx = 0; xx < TV_W; xx += 2, pos += 2 * ds) {
        int a = clamp8(lum_y(yf, pos, lb, gq, boff, fast)), b = clamp8(lum_y(yf, pos + ds, lb, gq, boff, fast));
        uint32_t w = g_g565[a] | (uint32_t)g_g565[b] << 16;
        memcpy(__builtin_assume_aligned(o + xx, 4), &w, 4);
    }
}

#define MAXL 128
static line_t g_l[MAXL];
#define CH_MAX 1100                              /* the chroma's running sums over a line (tv_run()) */
static uint32_t g_pc[CH_MAX + 1], g_ps[CH_MAX + 1];
static int32_t g_yf[CH_MAX + 2];
static int16_t g_ch[2][TV_W / 4 + 2][2];        /* the chroma (U, V) of the last line and this one, a cell of 4 pixels */

void tv_run(tv_t *tv, const uint8_t *x, int n, uint64_t abs0)
{
    tv_stats_t *st = &tv->st;
    if (n > 2 * TV_ENV_MAX) n = 2 * TV_ENV_MAX;
    n &= ~1;
    if (n < 4000) return;
    sin_init();
    at_init();
    st->runs++;
    PROF0();
    tv_dc(tv, x, n);
    PROF(0);
    int m = tv_env(tv->env, x, n, tv->dc16, tv->scr, tv->sci, tv->colour || !tv->cn.zr ? NULL : &tv->cn);
    PROF(1);
    const int16_t *e = tv->env;
    double fe = tv->fe, P = tv->P, us = fe * 1e-6;
    double base = (double)(abs0 / 2);            /* the run's first envelope sample, absolute */
    tv->tlast = base;

    /* the levels: the sync tip is the highest the envelope goes for longer (the 97th per cent) */
    static uint16_t hist[512];
    memset(hist, 0, sizeof hist);
    for (int k = 2; k < m - 2; k += 2) { int v = (e[k - 1] + 2 * e[k] + e[k + 1]) >> 5; hist[v > 511 ? 511 : v]++; }
    int want = m / 2 * 3 / 100, acc = 0, top = 511;
    for (; top > 0; top--) if ((acc += hist[top]) >= want) break;
    float tip = (float)(top * 8 + 4);
    float blank = tv->blank > 0 && tv->tip > 0 && fabsf(tv->tip / tip - 1) < 0.3f ? tv->blank * tip / tv->tip : tip * 0.75f;
    int thr = (int)(blank + 0.55f * (tip - blank)), hy = (int)((tip - blank) * 0.08f) + 2;
    if (tip < 64) return;                        /* nothing there (4 codes) */
    PROF(2);

    static pulse_t p[MAXP];
    int B = (int)lrint(0.5 * us);
    int np = find_pulses(e, m, thr, hy, fe, B < 3 ? 3 : B, p);
    PROF(3);

    /* the line syncs that belong together: the same place within a line */
    double ph[MAXP];
    int nh = 0, hi[MAXP];
    for (int i = 0; i < np; i++) if (p[i].kind == PK_H) { hi[nh] = i; ph[nh++] = fmod(p[i].t0, P); }
    st->hsync += (uint32_t)nh;
    if (nh < 2) { st->lost += nh > 0; return; }
    int best = 0, bc = 0;
    double tol = 0.5 * us + 1.0;
    {   /* (every pair: in integers, 65536ths of a sample; in doubles, which the processor does in software, this was
         * a tenth of the picture's time with the long pieces of Gapless) */
        int32_t pq[MAXP], Pq = (int32_t)lrint(P * 65536.0), Ph = (int32_t)lrint(P / 2 * 65536.0), tq = (int32_t)lrint(tol * 65536.0);
        for (int i = 0; i < nh; i++) pq[i] = (int32_t)lrint(ph[i] * 65536.0);
        for (int i = 0; i < nh; i++) {
            int c = 0;
            for (int j = 0; j < nh; j++) { int32_t d = pq[i] - pq[j]; if (d < 0) d = -d; if (d > Ph) d = Pq - d; c += d < tq; }
            if (c > bc) { bc = c; best = i; }
        }
    }
    if (bc < 2) { st->lost++; return; }
    /* a straight line through them: where line k of the run starts, a + b k */
    double sk = 0, st_ = 0, skk = 0, skt = 0, t_first = p[hi[best]].t0;
    int cnt = 0;
    for (int i = 0; i < nh; i++) {
        double d = fabs(ph[i] - ph[best]); if (d > P / 2) d = P - d;
        if (d >= tol) continue;
        double t = p[hi[i]].t0, k = floor((t - t_first) / P + 0.5);
        sk += k; st_ += t; skk += k * k; skt += k * t; cnt++;
    }
    double den = cnt * skk - sk * sk, b = P, a;
    if (cnt >= 4 && den > 0) {
        b = (cnt * skt - sk * st_) / den;
        if (fabs(b / P - 1) > 0.002) b = P;      /* (the pulses lie: not the line period) */
    }
    a = (st_ - b * sk) / cnt;
    if (cnt >= 6 && b != P) tv->P = P = P + (b - P) * 0.05;
    while (a - b > -0.5 * us) a -= b;            /* the first line start at or before the run's start */

    /* the vertical sync: the first broad pulse after an equalising one, half a line before it */
    for (int i = 1; i < np; i++) {
        if (p[i].kind != PK_B || p[i - 1].kind != PK_E) continue;
        double gap = (p[i].t0 - p[i - 1].t0) / P;
        if (gap < 0.4 || gap > 0.6) continue;
        double f = (p[i].t0 - a) / b;
        f -= floor(f);
        int second = f > 0.25 && f < 0.75;       /* broad pulses start half a line off in the second field */
        double v0 = base + p[i].t0 - (second ? 312.5 * b : 0);
        st->vsync++;
        if (tv->vlock == 1) {
            double nl = (v0 - tv->v0) / P, k = floor(nl / 625 + 0.5);
            if (fabs(nl - 625 * k) < 0.3) {
                if (k >= 25) tv->P = P = (v0 - tv->v0) / (625 * k);       /* over a second and more: the line period to a millionth */
                if (k >= 25 || tv->vlast - tv->v0 < 0.5 * fe) tv->v0 = v0;
            } else if (tv->vlast > 0 && base - tv->vlast < 0.2 * fe) {
                tv->v0 = v0;                     /* twice in a short while somewhere else: that is where it is now */
                tv->vsw = -1;
            }
        } else { tv->v0 = v0; tv->vlock = 1; tv->vsw = -1; }
        tv->vlast = base + p[i].t0;
        break;
    }
    if (!tv->vlock) {
        if (st->runs < 200) return;              /* no vertical sync for a while: the lines go somewhere anyway */
        tv->v0 = base + a; tv->vlock = 2;
    }

    /* the run's lines */
    PROF(4);
    int nl = 0;
    double end = m - 63.0 * us;
    float tips = 0, blanks = 0, nse = 0;
    int nlv = 0;
    for (int k = 0; nl < MAXL; k++) {
        double s = a + k * b;
        if (s > end) break;
        if (s < 0.5 * us) continue;
        line_t *L = &g_l[nl];
        L->s = s;
        double nlines = (base + s - tv->v0) / P;
        L->n = (int)floor(nlines + 0.5);
        int r = L->n % TV_LINES;
        L->line = r < 0 ? r + TV_LINES : r;
        L->tip = mean_at(e, m, s + 1.0 * us, s + 4.0 * us);
        L->blank = mean_at(e, m, s + 8.2 * us, s + 10.2 * us);
        L->burst.c = L->burst.s = 0; L->sw = 0;
        int act = (L->line >= 22 && L->line <= 309) || (L->line >= 335 && L->line <= 622);
        if (act && L->tip > L->blank) {
            tips += L->tip; blanks += L->blank; nlv++;
            /* the back porch's spread: the noise */
            int a0 = (int)(s + 8.4 * us), a1 = (int)(s + 10.0 * us);
            float mu = L->blank, v = 0;
            for (int j = a0; j <= a1; j++) v += (e[j] - mu) * (e[j] - mu);
            nse += v / (float)(a1 - a0 + 1);
        }
        nl++;
    }
    st->lines += (uint32_t)nl;
    if (nlv) {
        tips /= (float)nlv; blanks /= (float)nlv; nse = sqrtf(nse / (float)nlv);
        tv->tip = tv->tip > 0 ? tv->tip + (tips - tv->tip) * 0.25f : tips;
        tv->blank = tv->blank > 0 ? tv->blank + (blanks - tv->blank) * 0.25f : blanks;
        tv->noise = tv->noise > 0 ? tv->noise + (nse - tv->noise) * 0.25f : nse;
    }
    float S = tv->tip - tv->blank;
    PROF(5);
    if (S < 8) return;
    st->level = tv->tip / 2048.f;
    st->snr = 20.f * log10f(S / (tv->noise > 0.5f ? tv->noise : 0.5f));

    /* colour: the burst of each line, then which lines have V turned round */
    double fsc = TV_FSC / fe;                    /* subcarrier cycles an envelope sample */
    uint32_t dpsi = (uint32_t)llround(fsc * 4294967296.0);
    if (tv->colour) {
        for (int i = 0; i < nl; i++) {
            line_t *L = &g_l[i];
            int a0 = (int)ceil(L->s + 5.8 * us), a1 = (int)floor(L->s + 7.6 * us);
            if (a1 - a0 < 8) continue;
            float mu = mean_at(e, m, a0, a1);
            int32_t c = 0, sn = 0;
            uint32_t psi = (uint32_t)a0 * dpsi;
            for (int j = a0; j <= a1; j++, psi += dpsi) {
                int v = e[j] - (int)mu;
                c += v * g_sin[((psi >> 22) + 256) & 1023];
                sn += v * g_sin[psi >> 22];
            }
            L->burst.c = c >> 8; L->burst.s = sn >> 8;
        }
        /* A = Sc - j Ss; with the neighbour's: A conj(An) = |A| |An| e^jd, d 90 degrees one way or the other. (Vectors,
         * not angles: the processor has no floating point unit) */
        for (int i = 0; i < nl; i++) {
            line_t *L = &g_l[i];
            line_t *N = i + 1 < nl ? &g_l[i + 1] : i > 0 ? &g_l[i - 1] : NULL;
            if (!N || N->n - L->n != (N > L ? 1 : -1) || (!L->burst.c && !L->burst.s) || (!N->burst.c && !N->burst.s)) continue;
            int64_t lr = L->burst.c, li = -(int64_t)L->burst.s, nr = N->burst.c, ni = -(int64_t)N->burst.s;
            float pr = (float)(lr * nr + li * ni), pi = (float)(li * nr - lr * ni);
            if (pr * pr > 0.3188f * (pr * pr + pi * pi)) continue;        /* (d more than 0.6 rad from 90 degrees) */
            L->sw = pi < 0 ? 1 : -1;             /* 45 degrees: V as it is, 135: turned round */
            tv->vsw = ((L->n & 1) ^ (L->sw < 0)) & 1;
        }
        for (int i = 0; i < nl; i++) {           /* the others by the count of lines, once that is known */
            line_t *L = &g_l[i];
            if (!L->sw && tv->vsw >= 0 && (L->burst.c || L->burst.s)) L->sw = ((L->n + tv->vsw) & 1) ? -1 : 1;
            if (!L->sw) continue;
            int32_t ar = L->burst.c >> 2, ai = -(L->burst.s >> 2);
            if (L->sw > 0) { L->rr = ar + ai; L->ri = ai - ar; }         /* A e^-j45 */
            else { L->rr = ai - ar; L->ri = -ai - ar; }                  /* A e^-j135 */
        }
        /* the subcarrier's phase hardly moves from line to line (by 4 degrees with the clocks 40 ppm apart): the
         * mean of five lines, weighed by their bursts (the sum of the vectors), is less noisy than one */
        for (int i = 0; i < nl; i++) {
            if (!g_l[i].sw) continue;
            int32_t sr = 0, si = 0;
            for (int j = i - 2; j <= i + 2; j++) {
                if (j < 0 || j >= nl || !g_l[j].sw || abs(g_l[j].n - g_l[i].n) > 2) continue;
                sr += g_l[j].rr; si += g_l[j].ri;
            }
            g_l[i].th = (uint32_t)iatan2(si, sr) << 16;
        }
    }

    PROF(6);
    /* the luminance's filter: a notch on the subcarrier (3 taps a, 1 - 2a, a) in colour; the chroma's window */
    double cw = tv->cw;
    int na = tv->colour ? (int)lrint(256.0 / (2 * (1 - cw))) : 0, W = tv->W;
    float Ygain = 255.f / (S * 7.f / 3.f) * (1.f + tv->contrast / 100.f);
    int gq = (int)lrintf(Ygain * 65536.f);
    int boff = tv->bright * 255 / 200;
    float csat = 1.f + tv->sat / 100.f;
    float bl = tv->blank;
    double step = 52.0 * us / TV_W;
    uint32_t fld = 0;
    int prev_n = -1000;
    static int32_t ucell[TV_W / 4 + 2], vcell[TV_W / 4 + 2];
    for (int i = 0; i < nl; i++) {
        line_t *L = &g_l[i];
        int ln = L->line;
        int row = ln >= 22 && ln <= 309 ? 2 * (ln - 22) : ln >= 335 && ln <= 622 ? 2 * (ln - 335) + 1 : -1;
        if (row < 0 || row >= TV_H) continue;
        double nf = (base + L->s - tv->v0) / (312.5 * P);
        fld = (uint32_t)(nf < 0 ? 0 : nf);
        double p0 = L->s + 10.5 * us;
        if (p0 + TV_W * step + 2 >= m) continue;
        /* luminance: each sample once (it was twice a pixel), the pixels from those below */
        int32_t pos = (int32_t)lrint(p0 * 65536.0), ds = (int32_t)lrint(step * 65536.0);
        int lb = (int)lrintf(bl * 4.f);           /* (the filtered samples are 4 times as large) */
        int kA = pos >> 16, kB = ((pos + (TV_W - 1) * ds) >> 16) + 2;
        if (kB - kA > CH_MAX) continue;          /* (cannot be: 600 pixels of 1.35 samples at most) */
        if (na) for (int k = kA; k < kB; k++) g_yf[k - kA] = (na * (e[k - 1] + e[k + 1]) + (256 - 2 * na) * e[k]) >> 6;
        else for (int k = kA; k < kB; k++) g_yf[k - kA] = e[k] << 2;
        const int32_t *yf = g_yf;
        pos -= (int32_t)((uint32_t)kA << 16);    /* (pos from sample kA on: yf's own index; the fraction stays) */
        const int fastg = gq > 0 && gq < 32768;
        PROF(7);
        int col = tv->colour && L->sw && (L->burst.c || L->burst.s);
        if (col) {
            /* the chroma, a cell of 4 pixels: (e - luminance) e^-j psi summed over W samples, turned by -theta */
            double bamp = sqrt((double)L->burst.c * L->burst.c + (double)L->burst.s * L->burst.s) * 256.0 / 16384.0 * 2.0 /
                          (floor(L->s + 7.6 * us) - ceil(L->s + 5.8 * us) + 1);
            if (bamp < S * 0.15 * tv->cgain) col = 0;      /* under a third of what it should be: no colour (the colour killer) */
            else {
                /* envelope chroma to 0..255 of luminance, the burst's strength as the scale; the band-pass's gain on the
                 * subcarrier undone; Q24, the products below being a 16th */
                double kc = 0.2143 / bamp * 255.0 * csat * 2.0 / W / 16384.0 * 16.0 / (2 - 2 * cw);
                int64_t kq = (int64_t)llrint(kc * 16777216.0), ks = kq * L->sw;
                /* the subcarrier's phase psi + theta: A e^-j theta = Vr + j Vi right away, Vr the sum with the cosine */
                int32_t pc = (int32_t)lrint((p0 + 1.5 * step - (W - 1) / 2.0) * 65536.0) + 32768, dc = (int32_t)lrint(4 * step * 65536.0);
                /* the phase of sample j is j dpsi + theta whichever cell it is summed for, so each sample's products
                 * are made once and a cell's sums are differences of running sums (in uint32: the differences are
                 * right even where the running sums wrap). Where cells are 3.6 samples apart and W is 10, that is
                 * a third of the multiplies; on the scope hardly faster than a sum per window, the running sums'
                 * stores costing about what the multiplies saved */
                int jA = pc >> 16, jB = ((pc + (TV_W / 4 - 1) * dc) >> 16) + W;
                if (jB - jA >= CH_MAX) jB = jA;  /* (cannot be: 600 pixels of 1.35 samples at most, and W <= 24) */
                {
                    uint32_t psi = (uint32_t)jA * dpsi + L->th, ac = 0, as = 0;
                    g_pc[0] = g_ps[0] = 0;
                    for (int j = jA; j < jB; j++, psi += dpsi) {
                        int v = 2 * e[j] - e[j - 1] - e[j + 1];          /* (the subcarrier, without the luminance below it) */
                        ac += (uint32_t)((v * g_sin[((psi >> 22) + 256) & 1023]) >> 4);
                        as += (uint32_t)((v * g_sin[psi >> 22]) >> 4);
                        g_pc[j - jA + 1] = ac; g_ps[j - jA + 1] = as;
                    }
                }
                for (int c = 0; c < TV_W / 4; c++, pc += dc) {
                    int j0 = (pc >> 16) - jA;
                    if (jB == jA) { ucell[c] = vcell[c] = 0; continue; }
                    int32_t sc = (int32_t)(g_pc[j0 + W] - g_pc[j0]), ss = (int32_t)(g_ps[j0 + W] - g_ps[j0]);
                    ucell[c] = (int32_t)((ss * kq) >> 24);                /* U = -Vi, Vi = -Ss */
                    vcell[c] = (int32_t)((sc * ks) >> 24);
                }
                /* PAL's delay line: the mean with the line before, where that came in the same run */
                int pal = prev_n == L->n - 1;
                for (int c = 0; c < TV_W / 4; c++) {
                    int U = ucell[c], V = vcell[c];
                    if (pal) { U = (U + g_ch[0][c][0]) / 2; V = (V + g_ch[0][c][1]) / 2; }
                    g_ch[0][c][0] = (int16_t)ucell[c]; g_ch[0][c][1] = (int16_t)vcell[c];
                    ucell[c] = U; vcell[c] = V;
                }
                ucell[TV_W / 4] = ucell[TV_W / 4 - 1]; vcell[TV_W / 4] = vcell[TV_W / 4 - 1];
                prev_n = L->n;
                st->colour++;
            }
        }
        if (!col) prev_n = -1000;
        PROF(8);
        uint16_t *o = tv->pix[row];
        if (col) {
            for (int xx = 0; xx < TV_W; xx++, pos += ds) {
                int c = xx >> 2, f = xx & 3;
                int U = ucell[c] + (((ucell[c + 1] - ucell[c]) * f) >> 2), V = vcell[c] + (((vcell[c + 1] - vcell[c]) * f) >> 2);
                int Y = fastg ? lum_y(yf, pos, lb, gq, boff, 1) : lum_y(yf, pos, lb, gq, boff, 0);
                o[xx] = rgb565(Y + ((V * 1167) >> 10), Y - ((U * 404 + V * 595) >> 10), Y + ((U * 2081) >> 10), tv->swap);
            }
        } else if (!((uintptr_t)o & 3)) {
            if (fastg) row_grey(o, yf, pos, ds, lb, gq, boff, 1);
            else row_grey(o, yf, pos, ds, lb, gq, boff, 0);
        } else {
            for (int xx = 0; xx < TV_W; xx++, pos += ds) o[xx] = g_g565[clamp8(lum_y(yf, pos, lb, gq, boff, 0))];
        }
        tv->age[row] = fld + 1;
        tv->dirty[row] = 1;
        st->drawn++;
        int other = row ^ 1;                     /* the other field's row beside it: this one's copy while it is old */
        if (tv->age[other] + 6 < fld + 1) {
            memcpy(tv->pix[other], o, sizeof tv->pix[0]);
            tv->age[other] = fld > 3 ? fld - 3 : 1;
            tv->dirty[other] = 1;
        }
        PROF(9);
    }
    tv->field = fld;
}

/* ---------------------------------------------------------------- sound
 * Step 1 runs for every sample and costs most: the sample less the zero, times
 * a sine and a cosine from the table, two integrators each. Every 8th sample
 * the combs, then step 2 the same way with three, then the angle. */
int tv_snd_init(tv_snd_t *s, double fs, double fv)
{
    memset(s, 0, sizeof *s);
    sin_init();
    at_init();
    s->fs = fs;
    double a = fmod(fv + TV_SOUND, fs);
    s->sign = a > fs / 2 ? -1 : 1;
    s->fa = a > fs / 2 ? fs - a : a;
    s->dph = (uint32_t)llrint(s->fa / fs * 4294967296.0);
    for (int j = 0; j < 8; j++) {
        s->cr[j] = (int16_t)lrint(cos(2 * M_PI * s->fa / fs * j) * 16384); s->ci[j] = (int16_t)lrint(-sin(2 * M_PI * s->fa / fs * j) * 16384);
        s->cr0 += s->cr[j]; s->ci0 += s->ci[j];
        s->pk[j] = (uint32_t)(uint16_t)s->ci[j] << 16 | (uint16_t)s->cr[j];
    }
    s->dc = 128;
    s->r2 = (int)lrint(fs / 8 / 330e3);
    if (s->r2 < 2) s->r2 = 2;
    s->fd = fs / 8 / s->r2;
    s->r3 = (int)lrint(s->fd / 32e3);
    if (s->r3 < 2) s->r3 = 2;
    s->rate = s->fd / s->r3;
    /* sizes: a sample 8 bits, the table 14, a sum of 8 3 more: 25 and a sign. Taken down to 16 before it is turned
     * (14 bits more), and so into step 2, which adds 3 log2(r2) */
    /* the angle step per pair: 65536 a turn. 50 kHz -> 16384 */
    s->gain = (int)lrint(s->fd / 65536.0 / 50e3 * 16384.0 * 4096.0);
    s->inv3 = (int)lrint(65536.0 / (s->r3 * s->r3));
    s->ade = (int)lrint((1 - exp(-1 / (s->fd * 50e-6))) * 32768);
    s->ahp = (int)lrint((1 - exp(-2 * M_PI * 20 / s->rate)) * 32768);
    tv_snd_reset(s);
    return s->fa < 150e3 || s->fa > fs / 2 - 150e3 ? -1 : 0;
}

void tv_snd_reset(tv_snd_t *s)
{
    memset(s->a2, 0, sizeof s->a2); memset(s->c2, 0, sizeof s->c2);
    memset(s->a3, 0, sizeof s->a3); memset(s->c3, 0, sizeof s->c3);
    s->k2 = s->k3 = 0;
    s->warm = 4;                                 /* (step 2 is full after 3 outputs) */
    s->de = s->hp;                               /* (the sound goes on from its mean) */
}

double tv_snd_offset(const tv_snd_t *s)
{
    return s->hp / 256.0 / 16384.0 * 50e3 * s->sign;
}

/* Step 1 for cnt blocks of 8 samples (x 4-aligned): each times e^-jwj (j = 0 .. 7) summed, less the zero's share,
 * >> 9, into bs as pairs. Two samples a word in halves (bytes 0 and 2, 1 and 3), the coefficients a pair a word: 16
 * one-cycle multiplies a block and nothing loaded but the samples, where the plain sums took 16 loads of coefficients
 * and of samples each. (On the scope 48 to 55 ns a sample for all of the sound, from 61 to 69. Tried and slower: the
 * turn in a loop of its own, and all three steps in one loop: a store to memory the cache does not hold waits for the
 * memory, the cache taking lines in only on reads, and one loop runs out of registers) */
static void snd_blocks(int32_t *bs, const uint8_t *x, int cnt, const uint32_t *pk, int32_t r0, int32_t i0)
{
    const uint32_t k0 = pk[0], k1 = pk[1], k2 = pk[2], k3 = pk[3], k4 = pk[4], k5 = pk[5], k6 = pk[6], k7 = pk[7], M = 0x00FF00FFu;
    for (int b = 0; b < cnt; b++, x += 8) {
        uint32_t w0 = ld4(x), w1 = ld4(x + 4);
        uint32_t e0 = w0 & M, o0 = (w0 >> 8) & M, e1 = w1 & M, o1 = (w1 >> 8) & M;
        int32_t br = M_BB(e0, k0, -r0), bi = M_BT(e0, k0, -i0);
        br = M_BB(o0, k1, br); bi = M_BT(o0, k1, bi);
        br = M_TB(e0, k2, br); bi = M_TT(e0, k2, bi);
        br = M_TB(o0, k3, br); bi = M_TT(o0, k3, bi);
        br = M_BB(e1, k4, br); bi = M_BT(e1, k4, bi);
        br = M_BB(o1, k5, br); bi = M_BT(o1, k5, bi);
        br = M_TB(e1, k6, br); bi = M_TT(e1, k6, bi);
        br = M_TB(o1, k7, br); bi = M_TT(o1, k7, bi);
        bs[2 * b] = br >> 9; bs[2 * b + 1] = bi >> 9;
    }
}

#define SND_B 256                                /* blocks of 8 samples through step 1 at a time */

int tv_snd_run(tv_snd_t *s, const uint8_t *x, int n, int16_t *out, int max)
{
    uint32_t ph = s->ph, dph8 = s->dph * 8;
    const int32_t r0 = s->cr0 * s->dc, i0 = s->ci0 * s->dc;
    int32_t bs[2 * SND_B];
    uint32_t al[2 * SND_B];                      /* (the samples moved to a word boundary, where they are not on one) */
    uint32_t A0 = s->a2[0][0], A1 = s->a2[0][1], A2 = s->a2[0][2], B0 = s->a2[1][0], B1 = s->a2[1][1], B2 = s->a2[1][2];
    int k2 = s->k2, r2 = s->r2, o = 0, nb = n / 8;
    for (int b0 = 0; b0 < nb; b0 += SND_B) {
        int cnt = nb - b0 < SND_B ? nb - b0 : SND_B;
        const uint8_t *src = x + 8 * b0;
        if ((uintptr_t)src & 3) { memcpy(al, src, (size_t)cnt * 8); src = (const uint8_t *)al; }
        snd_blocks(bs, src, cnt, s->pk, r0, i0);
        for (int b = 0; b < cnt; b++) {
            /* turned by e^-jwb */
            int32_t br = bs[2 * b], bi = bs[2 * b + 1];
            unsigned k = ph >> 22;
            int co = g_sin[(k + 256) & 1023], sn = g_sin[k];
            ph += dph8;
            int32_t zi = (br * co + bi * sn) >> 14, zq = (bi * co - br * sn) >> 14;
            /* step 2 */
            A0 += (uint32_t)zi; A1 += A0; A2 += A1;
            B0 += (uint32_t)zq; B1 += B0; B2 += B1;
            if (++k2 < r2) continue;
            k2 = 0;
            uint32_t ui = A2, uq = B2;
            for (int c = 0; c < 3; c++) {
                uint32_t ti = ui - s->c2[0][c], tq = uq - s->c2[1][c];
                s->c2[0][c] = ui; s->c2[1][c] = uq;
                ui = ti; uq = tq;
            }
            uint16_t th = iatan2((int32_t)uq, (int32_t)ui);
            int d = (int16_t)(uint16_t)(th - s->th);
            s->th = th;
            if (s->warm) { s->warm--; continue; }
            int f = (d * s->gain) >> 12;         /* 16384: 50 kHz */
            if (f < s->lo) s->lo = f;
            if (f > s->hi) s->hi = f;
            s->de += (int32_t)(((int64_t)(f * 256 - s->de) * s->ade) >> 15);
            /* step 3 */
            s->a3[0] += (uint32_t)s->de; s->a3[1] += s->a3[0];
            if (++s->k3 < s->r3) continue;
            s->k3 = 0;
            uint32_t u = s->a3[1], t = u - s->c3[0];
            s->c3[0] = u;
            uint32_t w = t - s->c3[1];
            s->c3[1] = t;
            int32_t y = (int32_t)(((int64_t)(int32_t)w * s->inv3) >> 16);  /* (it was Q8 * r3 * r3) */
            s->hp += (int32_t)(((int64_t)(y - s->hp) * s->ahp) >> 15);
            int v = ((y - s->hp) >> 8) * s->sign;
            if (o < max) out[o++] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
        }
    }
    s->ph = ph;
    s->a2[0][0] = A0; s->a2[0][1] = A1; s->a2[0][2] = A2; s->a2[1][0] = B0; s->a2[1][1] = B1; s->a2[1][2] = B2;
    s->k2 = k2;
    return o;
}

/* ---------------------------------------------------------- recordings */
static int64_t cpu_ns(void)
{
    struct timespec t;
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t);
    return (int64_t)t.tv_sec * 1000000000 + t.tv_nsec;
}

int tv_replay(const char *path, tv_t *tv, tv_snd_t *snd, int16_t *pcm, int pcm_max, tv_bench_t *b)
{
    FILE *f = fopen(path, "rb");
    char mg[4];
    double fs, fv;
    int32_t fl;
    memset(b, 0, sizeof *b);
    if (!f) return -1;
    if (fread(mg, 4, 1, f) != 1 || memcmp(mg, "TVR1", 4) || fread(&fs, sizeof fs, 1, f) != 1 || fread(&fv, sizeof fv, 1, f) != 1 ||
        fread(&fl, sizeof fl, 1, f) != 1 || !(fs > 1e6 && fs < 50e6)) { fclose(f); return -1; }
    uint8_t *x = malloc(2 * TV_ENV_MAX);
    if (!x) { fclose(f); return -1; }
    tv->colour = (fl & 2) != 0;
    tv_init(tv, fs, fv);
    tv_snd_init(snd, fs, fv);
    int64_t tp = 0, ts = 0;
    uint64_t a, last = 0;
    uint32_t n;
    while (fread(&a, sizeof a, 1, f) == 1 && fread(&n, sizeof n, 1, f) == 1 && n <= 2 * TV_ENV_MAX && fread(x, 1, n, f) == n) {
        int64_t t0 = cpu_ns();
        tv_run(tv, x, (int)n, a);
        int64_t t1 = cpu_ns();
        if (!(fl & 1) || a != last) tv_snd_reset(snd);               /* (a recording of the stream: where something was lost) */
        last = a + n;
        tv_snd_dc(snd, tv->dc16);
        int o = tv_snd_run(snd, x, (int)(n & ~7u), pcm ? pcm + b->sound : NULL, pcm ? pcm_max - b->sound : 0);
        int64_t t2 = cpu_ns();
        b->sound += o;
        tp += t1 - t0; ts += t2 - t1;
        b->runs++;
        b->samples += n;
    }
    free(x);
    fclose(f);
    if (b->samples) { b->ns_pic = (double)tp / (double)b->samples; b->ns_snd = (double)ts / (double)b->samples; }
    return b->runs ? 0 : -1;
}
