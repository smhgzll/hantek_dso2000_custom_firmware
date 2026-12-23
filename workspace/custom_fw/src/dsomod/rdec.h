/* rdec.h - an RTL-SDR stick's pairs made fewer (docs/RTLSDR.md): 960,000 a
 * second of 8 bits to 320,000 of 16, and for the narrow kinds of radio on to
 * 80,000 or 40,000. Integers only; tests/sdr/rtl_host.c runs it on a PC.
 *
 * The first step sees every byte, so I and Q go through the filter together:
 * I + 65536 Q in one word, a multiplication for both. The low half is right
 * as long as its sum stays within 16 bits; hence the groups of taps, each
 * with |c| summing up to 255 at most. */
#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>

#define RD_D 3
#define RD_T 24                          /* taps, symmetric */
#define RD_BLK 1536                      /* pairs at a time, a multiple of RD_D */

static inline double rd_bessel(double x) { double s = 1, t = 1; for (int k = 1; k < 30; k++) { t *= x / (2 * k); s += t * t; } return s; }
/* a low-pass with its -6 dB at fc (of the rate), a Kaiser window; the sum is 1 */
static inline void rd_lowpass(double *h, int n, double fc, double beta)
{
    double sum = 0;
    for (int i = 0; i < n; i++) {
        double t = i - (n - 1) / 2.0, u = 2 * t / (n - 1), a = 2 * M_PI * fc * t;
        h[i] = (fabs(t) < 1e-9 ? 1 : sin(a) / a) * rd_bessel(beta * sqrt(1 - u * u > 0 ? 1 - u * u : 0));
        sum += h[i];
    }
    for (int i = 0; i < n; i++) h[i] /= sum;
}

typedef struct {
    int32_t c[RD_T / 2];                 /* from the outside in; the last one, then the one before it .. are in groups of their own */
    double gain;                         /* what a pair of (1, 0) makes: units of the output for a step of the converter */
    int left;                            /* words kept in b[] */
    uint32_t b[RD_T + RD_BLK + RD_D];
} rdec_t;

static inline void rdec_open(rdec_t *d)
{
    double h[RD_T];
    memset(d, 0, sizeof *d);
    rd_lowpass(h, RD_T, 0.5 * (100e3 + 220e3) / 960e3, 4.6);
    /* groups: the middle tap (both sides: 2 |c| <= 255), the next one, all the others */
    double k = 127.0 / h[RD_T / 2 - 1], rest = 0;
    for (int i = 0; i < RD_T / 2 - 2; i++) rest += 2 * fabs(h[i]);
    if (rest * k > 250) k = 250 / rest;
    double sum = 0;
    for (int i = 0; i < RD_T / 2; i++) { d->c[i] = (int32_t)lrint(h[i] * k); sum += 2 * d->c[i]; }
    d->gain = sum / 4;                   /* (>> 2 below) */
}

static inline void rd_put(int16_t *o, uint32_t a, uint32_t b, uint32_t c)
{
    int32_t i = (int16_t)a + (int16_t)b + (int16_t)c;
    int32_t q = ((int32_t)(a - (uint32_t)(int32_t)(int16_t)a) >> 16) + ((int32_t)(b - (uint32_t)(int32_t)(int16_t)b) >> 16) + ((int32_t)(c - (uint32_t)(int32_t)(int16_t)c) >> 16);
    o[0] = (int16_t)(i >> 2); o[1] = (int16_t)(q >> 2);
}

/* n pairs of bytes to pairs of 16 bits; returns how many (about n / RD_D) */
static inline int rdec_run(rdec_t *d, const uint8_t *in, int n, int16_t *out)
{
    int o = 0;
    while (n > 0) {
        int m = n < RD_BLK ? n : RD_BLK, k = d->left;
        uint32_t *w = d->b + k;
        const uint8_t *e = in + 2 * m;
        for (; in < e; in += 2) *w++ = (uint32_t)in[0] + ((uint32_t)in[1] << 16) - 0x00800080u;      /* (a borrow of I's is taken back in rd_put()) */
        n -= m; k += m;
        const uint32_t *x = d->b;
        const int32_t *c = d->c;
        for (; k >= RD_T; k -= RD_D, x += RD_D, o++) {
#define RD(i) (uint32_t)c[i] * (x[i] + x[RD_T - 1 - i])
            uint32_t a = RD(0) + RD(1) + RD(2) + RD(3) + RD(4) + RD(5) + RD(6) + RD(7) + RD(8) + RD(9);
            rd_put(out + 2 * o, a, RD(10), RD(11));
#undef RD
        }
        memmove(d->b, x, (size_t)k * sizeof *x);
        d->left = k;
    }
    return o;
}

/* pairs of 16 bits, every m-th: what lies within pass (of the rate) stays, from 1 / m - pass on nothing does */
#define RF_T 128
#define RF_BLK 1024
typedef struct { int m, n, left; int16_t h[RF_T]; int16_t b[2 * (RF_T + RF_BLK)]; } rfir_t;
static inline void rfir_open(rfir_t *f, int m, double pass)
{
    double h[RF_T], tw = 1.0 / m - 2 * pass;
    memset(f, 0, sizeof *f);
    f->m = m;
    f->n = (int)(52 / (14.36 * tw)) + 1;
    if (f->n > RF_T) f->n = RF_T;
    f->n &= ~1;
    rd_lowpass(h, f->n, 0.5 / m, 5.6);
    for (int i = 0; i < f->n; i++) f->h[i] = (int16_t)lrint(h[i] * 32768);
}
static inline int rfir_run(rfir_t *f, const int16_t *in, int n, int16_t *out)
{
    int o = 0;
    while (n > 0) {
        int m = n < RF_BLK ? n : RF_BLK, k = f->left;
        memcpy(f->b + 2 * k, in, (size_t)m * 4);
        in += 2 * m; n -= m; k += m;
        const int16_t *x = f->b;
        for (; k >= f->n; k -= f->m, x += 2 * f->m, o++) {
            int32_t a = 1 << 14, b = 1 << 14;
            const int16_t *p = x;
            for (int i = 0; i < f->n; i++, p += 2) { a += f->h[i] * p[0]; b += f->h[i] * p[1]; }
            out[2 * o] = (int16_t)(a >> 15); out[2 * o + 1] = (int16_t)(b >> 15);
        }
        memmove(f->b, x, (size_t)k * 4);
        f->left = k;
    }
    return o;
}
