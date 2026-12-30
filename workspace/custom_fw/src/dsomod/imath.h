// SPDX-License-Identifier: GPL-2.0-or-later
/* imath.h - Math's trace in integers: CH1 + - x / CH2 and the FFT, for a CPU
 * without a floating point unit (docs/PHOENIX_HOOKS.md, "Math and FFT").
 *
 * phoenix works each point out in doubles, several divisions a point. The
 * formulas here are its own, the results are its own as well: + and - to the
 * last bit, x, / and the FFT but for values that lie on the edge between two
 * codes (tests/math compares them with phoenix's own function).
 *
 *   d    a point minus its channel's offset, in codes (25 a division)
 *   u    microvolts a division with the probe's factor; U: Math's own
 *   base Math's vertical position, in codes
 *
 *   + -  t = trunc(d1 u1 / 25) +- trunc(d2 u2 / 25);  y = trunc(25 t / U + base)
 *   x    y = trunc(d1 d2 u1 u2 / (25 U 10^6) + base)
 *   /    y = trunc(25 d1 u1 / (d2 u2 U / 10^6) + base);  d2 = 0: the point before
 *
 * and y is held within -128 .. 127. No dependencies but sfft.h.
 */
#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>
#include "sfft.h"

#define IM_LO (-256)
#define IM_N  512                       /* points seldom lie outside: those are worked out one by one */

/* trunc(d u / 25) * 25 / U as floor and rest, for each d */
typedef struct {
    int64_t u, U;
    int sign, ok;
    int32_t q[IM_N];
    int64_t r[IM_N];
} im_lin_t;

static int64_t im_floor(int64_t a, int64_t b)          /* b > 0 */
{
    int64_t q = a / b;
    return a % b < 0 ? q - 1 : q;
}

static int im_part(int d, int64_t u, int64_t U, int sign, int32_t *q, int64_t *r)
{
    int64_t t = d * u / 25 * 25 * sign, f = im_floor(t, U);
    *r = t - f * U;
    *q = f > (1 << 28) ? 1 << 28 : f < -(1 << 28) ? -(1 << 28) : (int32_t)f;
    return f == *q;
}

static void im_lin(im_lin_t *t, int64_t u, int64_t U, int sign)
{
    if (t->u == u && t->U == U && t->sign == sign) return;
    t->u = u; t->U = U; t->sign = sign; t->ok = 1;
    for (int i = 0; i < IM_N; i++) if (!im_part(i + IM_LO, u, U, sign, &t->q[i], &t->r[i])) t->ok = 0;
}

static inline int im_clamp(int v) { return v < -128 ? -128 : v > 127 ? 127 : v; }

/* 0 = done; -1 = numbers this cannot do (a Math scale of nearly nothing) */
static int im_sum(int16_t *y, const int16_t *a, const int16_t *b, int n, int offa, int offb, int base, im_lin_t *ta, im_lin_t *tb)
{
    if (!ta->ok || !tb->ok || ta->U != tb->U || base < -(1 << 20) || base > 1 << 20) return -1;
    const int64_t U = ta->U;
    for (int i = 0; i < n; i++) {
        int da = (int16_t)(a[i] - offa), db = (int16_t)(b[i] - offb), qa, qb;
        int64_t r;
        unsigned ia = (unsigned)(da - IM_LO), ib = (unsigned)(db - IM_LO);
        if (__builtin_expect(ia < IM_N && ib < IM_N, 1)) {
            qa = ta->q[ia]; qb = tb->q[ib];
            r = ta->r[ia] + tb->r[ib];
        } else {
            int64_t ra, rb;
            if (!im_part(da, ta->u, U, ta->sign, &qa, &ra) || !im_part(db, tb->u, U, tb->sign, &qb, &rb)) return -1;
            r = ra + rb;
        }
        int q = qa + qb + base;
        if (r >= U) { q++; r -= U; }
        if (q < 0 && r) q++;            /* towards zero */
        y[i] = (int16_t)im_clamp(q);
    }
    return 0;
}

/* a 32.32 number and a base, towards zero. A result a hair below a code (the
 * constants are rounded) is that code */
static inline int im_out(int64_t v, int base)
{
    v += (int64_t)base * ((int64_t)1 << 32);
    int64_t w = v < 0 ? -v : v;
    w += 1 << 16;
    int q = w >> 40 ? 255 : (int)(w >> 32);
    return im_clamp(v < 0 ? -q : q);
}

static int64_t im_q32(double k, double most) { return (int64_t)((k > most ? most : k) * 4294967296.0 + 0.5); }

static int im_mul(int16_t *y, const int16_t *a, const int16_t *b, int n, int offa, int offb, int base, double ua, double ub, double U)
{
    if (!(U > 0) || base < -(1 << 20) || base > 1 << 20) return -1;
    /* codes for a product of 1. A large factor: a small product is out of the
     * picture already; a small one gets more bits, the product needs them */
    double kd = ua * ub / (25e6 * U);
    int sh = 0;
    while (kd < 0.5 && sh < 24) { kd *= 2; sh++; }
    const int64_t k = im_q32(kd, 2048);
    const int most = kd < 1 ? 1 << 30 : 1 << 19;
    for (int i = 0; i < n; i++) {
        int p = (int16_t)(a[i] - offa) * (int16_t)(b[i] - offb);
        if (p > most) p = most; else if (p < -most) p = -most;
        y[i] = (int16_t)im_out((p * k) >> sh, base);
    }
    return 0;
}

typedef struct { double k; int64_t r[IM_N]; } im_div_t;

static int im_div(int16_t *y, const int16_t *a, const int16_t *b, int n, int offa, int offb, int base, double ua, double ub, double U, im_div_t *t)
{
    if (!(U > 0) || !(ub > 0) || base < -(1 << 20) || base > 1 << 20) return -1;
    double k = ua / ub / (U * 1e-6) * 25;
    if (t->k != k) {
        for (int i = 0; i < IM_N; i++) {
            int d = i + IM_LO;
            t->r[i] = !d ? 0 : d < 0 ? -im_q32(k / -d, 65536) : im_q32(k / d, 65536);
        }
        t->k = k;
    }
    for (int i = 0; i < n; i++) {
        int da = (int16_t)(a[i] - offa), db = (int16_t)(b[i] - offb);
        unsigned ib = (unsigned)(db - IM_LO);
        if (!db) { y[i] = i ? y[i - 1] : 0; continue; }
        int64_t r = ib < IM_N ? t->r[ib] : db < 0 ? -im_q32(k / -db, 65536) : im_q32(k / db, 65536);
        if (da > 8191) da = 8191; else if (da < -8191) da = -8191;
        y[i] = (int16_t)im_out(da * r, base);
    }
    return 0;
}

/* ------------------------------------------------------------ FFT */
#define IM_FFT  2048
#define IM_BINS (IM_FFT / 2)

typedef struct {
    sfft_t plan;
    int16_t win[IM_FFT], in[IM_FFT];
    int32_t out[IM_FFT + 2], work[IM_FFT];
    uint64_t p[IM_BINS + 1];            /* the powers of the last frame, or their mean; * 4^exp */
    int exp;
    int wexp;                           /* win is the window * 2^-wexp: the flat top one is higher than 1 */
} im_fft_t;

/* phoenix's window (coefficients * 1024) as Q15 */
static void im_window(im_fft_t *f, const double *w)
{
    double hi = 0;
    for (int i = 0; i < IM_FFT; i++) if (fabs(w[i]) > hi) hi = fabs(w[i]);
    f->wexp = hi > 1024.5 ? 1 : 0;
    for (int i = 0; i < IM_FFT; i++) {
        long c = lrint(w[i] * (f->wexp ? 16 : 32));
        f->win[i] = (int16_t)(c > 32767 ? 32767 : c < -32767 ? -32767 : c);
    }
}

/* the transform of n points (less than 2048: zeros behind them) into f->p, f->exp */
static void im_fft(im_fft_t *f, const int16_t *x, int n, int off)
{
    if (n > IM_FFT) n = IM_FFT;
    for (int i = 0; i < n; i++) f->in[i] = (int16_t)(x[i] - off);
    memset(f->in + n, 0, (size_t)(IM_FFT - n) * sizeof f->in[0]);
    f->exp = 0;
    sfft_rfft(&f->plan, f->in, f->win, f->out, f->work, &f->exp);
    sfft_power(f->out, IM_BINS, f->p);
    f->exp += f->wexp;
}

/* the mean of the powers of the last frames: of all of them until there are
 * most, then each new one has 1 / most of the say. In 4^-10 units: 80 dB below
 * the noise of the converter */
typedef struct { int n; uint64_t m[IM_BINS]; } im_mean_t;

static void im_mean_out(im_fft_t *f, const im_mean_t *a)
{
    memcpy(f->p, a->m, sizeof a->m);
    f->exp = -10;
}

static void im_mean(im_fft_t *f, im_mean_t *a, int most)
{
    const int s = 2 * (f->exp + 10);
    if (a->n > most) a->n = most;
    if (a->n < most) a->n++;
    const int k = a->n, whole = k & (k - 1), sh = 31 - __builtin_clz((unsigned)k);
    for (int i = 0; i < IM_BINS; i++) {
        uint64_t p = f->p[i];
        p = s >= 0 ? (s > 62 || p >> (62 - s) ? (uint64_t)1 << 62 : p << s) : s > -64 ? p >> -s : 0;
        int64_t d = (int64_t)(p - a->m[i]);
        a->m[i] += (uint64_t)(k == 1 ? d : whole ? d / k : d >> sh);
    }
    im_mean_out(f, a);
}

/* y = trunc(25 / db * (10 log10(power) + add) + base); log2 comes in Q16, the codes are Q20 */
static void im_db(int16_t *y, const im_fft_t *f, double add, double db, int base)
{
    const int64_t k = llround(25 / db * 3.0102999566398120 * 1048576.0);
    const int64_t c = llround(add * 25 / db * 1048576.0) + k * f->exp * 2 + (int64_t)base * (1 << 20);
    for (int i = 0; i < IM_BINS; i++) {
        if (!f->p[i]) { y[i] = -2000; continue; }
        int64_t v = ((sfft_log2_q16(f->p[i]) * k) >> 16) + c;
        int q = (int)((v < 0 ? -v : v) >> 20);
        if (q > 2000) q = 2000;
        y[i] = (int16_t)(v < 0 ? -q : q);
    }
}

static uint32_t im_sqrt(uint64_t v)
{
    uint32_t r = 0;
    uint64_t m = 0;
    for (int i = 0; i < 32; i++) {      /* two bits of v, one of the root */
        m = m << 2 | v >> 62;
        v <<= 2;
        uint64_t t = ((uint64_t)r << 2) | 1;
        r <<= 1;
        if (m >= t) { m -= t; r |= 1; }
    }
    return r;
}

static void im_volt(int16_t *y, const im_fft_t *f, double gain, int base)    /* gain: codes for the root of a power of 1 */
{
    int e;
    double m = frexp(ldexp(gain, f->exp), &e);
    const uint32_t k = m > 0 ? (uint32_t)(m * 4294967295.0) : 0;
    for (int i = 0; i < IM_BINS; i++) {
        uint64_t p = f->p[i];
        int s = p ? __builtin_clzll(p) & ~1 : 0;
        /* root * 2^(s / 2) in 32 bits, times gain * 2^(32 - e) */
        int64_t v = (int64_t)(((uint64_t)im_sqrt(p << s) * k) >> 16);        /* * 2^(16 - e + s / 2) */
        int sh = 16 - e + s / 2;
        v = sh <= 0 ? (int64_t)1 << 40 : sh > 62 ? 0 : sh > 20 ? v >> (sh - 20) : sh < 20 && v >> 40 ? (int64_t)1 << 40 : v << (20 - sh);
        if (v > (int64_t)2000 << 20) v = (int64_t)2000 << 20;
        if (p) v |= 1;                  /* (a hair above a whole number: it counts below zero) */
        v += (int64_t)base * (1 << 20);
        int q = (int)((v < 0 ? -v : v) >> 20);
        y[i] = (int16_t)(v < 0 ? -q : q);
    }
}
