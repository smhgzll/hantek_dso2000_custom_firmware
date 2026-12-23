/* rdec.h - an RTL-SDR stick's pairs made fewer (docs/RTLSDR.md): 960,000 a
 * second of 8 bits to 240,000 of 16 for FM radio, to 80,000 or 40,000 for the
 * narrow kinds of radio. Integers only; tests/sdr/rdec_host.c runs it on a PC.
 *
 * The first step sees every byte, so it is the cheapest that there is: every
 * second pair, out of seven, with shifts and additions, I and Q in one word.
 * What it lets through at the far end is 30 dB down or more where it would
 * fold into the channel. The second step is one filter to the last rate. */
#pragma once
#include "fir16.h"
#include <math.h>
#include <stdint.h>
#include <string.h>

#define RD_FM 4                          /* FM radio: the station, and nothing beside it */
#define RD_T 160                         /* taps at most */
#define RD_BLK 1024
#define RD_GAIN 96.0                     /* units of the output for a step of the converter: a sine that fills it is 12240 */

static inline double rd_bessel(double x) { double s = 1, t = 1; for (int k = 1; k < 30; k++) { t *= x / (2 * k); s += t * t; } return s; }

typedef struct {
    int m, t;                            /* every m-th of the second step; its taps, the same from both ends */
    uint32_t e1, e2, e3, o1, o2;         /* the first step: the even pairs before, the odd ones */
    int odd; uint8_t last[2];            /* half of a two is here */
    int left;
    int16_t h[RD_T / 2] __attribute__((aligned(4)));
    int32_t b[RD_T + RD_BLK];
} rdec_t;

/* m: RD_FM; 12: +-25 kHz stay; 24: +-14 kHz */
static inline void rdec_open(rdec_t *d, int m)
{
    double h[RD_T / 2], sum = 0;
    memset(d, 0, sizeof *d);
    d->m = m / 2;
    d->t = m == RD_FM ? 24 : m == 12 ? 60 : 148;
    d->e1 = d->e2 = d->e3 = d->o1 = d->o2 = 0x00800080;
    const double fc = m == RD_FM ? 116e3 / 480e3 : 1.0 / m, beta = m == RD_FM ? 3.6 : 5.6;      /* -6 dB there, of 480,000 */
    for (int i = 0; i < d->t / 2; i++) {
        double t = i - (d->t - 1) / 2.0, u = 2 * t / (d->t - 1);
        h[i] = sin(2 * M_PI * fc * t) / t * rd_bessel(beta * sqrt(1 - u * u));
        sum += 2 * h[i];
    }
    for (int i = 0; i < d->t / 2; i++) d->h[i] = (int16_t)lrint(h[i] / sum * 32768 * RD_GAIN / 128);
}

/* n pairs of bytes to pairs of 16 bits; returns how many (about n / m) */
static inline int rdec_run(rdec_t *d, const uint8_t *in, int n, int16_t *out)
{
    int o = 0;
    while (n > 0) {
        int32_t *w = d->b + d->left;
        uint32_t e1 = d->e1, e2 = d->e2, e3 = d->e3, o1 = d->o1, o2 = d->o2;
        /* a borrow from the lower half makes the upper one wrong by 1 of 4096 */
#define RD_STEP(e0, o0) do { \
            uint32_t a_ = e1 + e2; \
            *w++ = (int32_t)((o2 << 4) + (a_ << 3) + a_ - (e0) - e3 - 0x10001000u); \
            e3 = e2; e2 = e1; e1 = (e0); o2 = o1; o1 = (o0); } while (0)
        if (d->odd) {
            RD_STEP((uint32_t)d->last[0] | (uint32_t)d->last[1] << 16, (uint32_t)in[0] | (uint32_t)in[1] << 16);
            in += 2; n--; d->odd = 0;
        }
        int k = n / 2 < RD_BLK - 1 ? n / 2 : RD_BLK - 1;
        n -= 2 * k;
        if (!((uintptr_t)in & 3)) for (; k; k--, in += 4) {
            uint32_t p;
            memcpy(&p, __builtin_assume_aligned(in, 4), 4);
            uint32_t e0 = (p & 0xff) | (p & 0xff00) << 8, q = p >> 16;
            q = (q & 0xff) | (q & 0xff00) << 8;
            RD_STEP(e0, q);
        } else for (; k; k--, in += 4) RD_STEP((uint32_t)in[0] | (uint32_t)in[1] << 16, (uint32_t)in[2] | (uint32_t)in[3] << 16);
#undef RD_STEP
        if (n == 1) { d->last[0] = in[0]; d->last[1] = in[1]; d->odd = 1; n = 0; }
        d->e1 = e1; d->e2 = e2; d->e3 = e3; d->o1 = o1; d->o2 = o2;
        int have = (int)(w - d->b);
        const int32_t *x = d->b;
        const int t = d->t, m = d->m;
        for (; have >= t; have -= m, x += m, o++) {
            int32_t i = 4096, q = 4096;
            fir16_iq_even(x, d->h, t / 2, &i, &q);
            out[2 * o] = (int16_t)(i >> 13); out[2 * o + 1] = (int16_t)(q >> 13);
        }
        if (have < 0) have = 0;
        memmove(d->b, x, (size_t)have * sizeof *x);
        d->left = have;
    }
    return o;
}
