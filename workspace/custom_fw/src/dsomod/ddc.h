/* ddc.h - a narrow band out of a long record (docs/SPECTRUM_ARCHITECTURE.md,
 * "Zoom"): mixed down to 0 Hz and decimated while the samples come out of the
 * FPGA's memory, so that four million of them leave at most 16384 I/Q pairs.
 *
 * Shared by nograb.so (pdeep.c: the loop, integers only, no library) and by
 * the spectrum job (the numbers around it); tests/spectrum runs it on a PC.
 *
 * Two stages: a mixer and a third order CIC that keeps every m-th sample
 * (m 2..8, 32-bit sums), then a third order CIC for the rest (d2 up to 32,
 * 64-bit sums). The mixer's frequency is a whole number of fs / 4096, so its
 * table holds it exactly: no phase is rounded, no spur comes from it. What a
 * CIC takes from the edges of its band is known and given back by the job
 * (ddc_gain2). Only a small part of the output band is ever shown (1/13 at
 * most: DDC_OVER), where what folds back into it is 80 dB down and more.
 *
 * The mixer walks through its table in strides, and at almost every sample
 * the CPU's small cache had to fetch another line of it: most of the time went
 * there. ddc_start() therefore lays the table out in the order it is used, up
 * to where it repeats, and the loop reads it from front to back.
 */
#pragma once
#include <stdint.h>

#define DDC_TAB   4096              /* mixer table: pairs of cos, sin, Q14 */
#define DDC_MAXM  8
#define DDC_MAXD2 32
#define DDC_OVER  12                /* output rate / band, at least */

typedef struct {
    uint32_t idx, mask;             /* the place in seq; seq repeats after mask + 1 pairs */
    int m, d2, im, id;              /* the stages' factors and places */
    int sh;                         /* what the output was shifted right by (< 0: left) */
    uint32_t ai[3], aq[3], ci[3], cq[3];
    uint64_t bi[3], bq[3], di[3], dq[3];
    int32_t seq[DDC_TAB + DDC_MAXM];    /* cos below, -sin above, in the order of use, and a little of its start again */
} ddc_t;

/* the shift that brings the output to 2^28 .. 2^30 at full scale */
static inline int ddc_shift(int m, int d2)
{
    uint32_t d = (uint32_t)m * (uint32_t)d2;
    uint64_t g = (uint64_t)d * d * d;
    int l = 0;
    while (g >>= 1) l++;
    return l - 8;
}

static inline void ddc_start(ddc_t *s, const int16_t *tab, uint32_t step, int m, int d2)
{
    uint8_t *p = (uint8_t *)s;
    for (unsigned i = 0; i < sizeof *s - sizeof s->seq; i++) ((volatile uint8_t *)p)[i] = 0;
    step &= DDC_TAB - 1;
    uint32_t len = step ? DDC_TAB / (step & -step) : 1;
    s->mask = len - 1;
    for (uint32_t i = 0; i < len + DDC_MAXM; i++) {
        const int16_t *t = tab + 2 * (i * step & (DDC_TAB - 1));
        s->seq[i] = (int32_t)((uint32_t)-t[1] << 16 | (uint16_t)t[0]);
    }
    s->m = m; s->d2 = d2;
    s->sh = ddc_shift(m, d2);
}

static inline int32_t ddc_out(uint64_t v, int sh)
{
    int64_t x = (int64_t)v;
    return (int32_t)(sh >= 0 ? x >> sh : (int64_t)((uint64_t)x << -sh));
}

/* the second stage, for one output of the first; 1 = *out got a pair */
static inline int ddc_second(ddc_t *s, int32_t yi, int32_t yq, int32_t *out)
{
    if (s->d2 == 1) {
        out[0] = ddc_out((uint64_t)(int64_t)yi, s->sh);
        out[1] = ddc_out((uint64_t)(int64_t)yq, s->sh);
        return 1;
    }
    s->bi[0] += (uint64_t)(int64_t)yi; s->bi[1] += s->bi[0]; s->bi[2] += s->bi[1];
    s->bq[0] += (uint64_t)(int64_t)yq; s->bq[1] += s->bq[0]; s->bq[2] += s->bq[1];
    if (++s->id < s->d2) return 0;
    s->id = 0;
    uint64_t v = s->bi[2], t, w = s->bq[2];
    for (int k = 0; k < 3; k++) {
        t = v - s->di[k]; s->di[k] = v; v = t;
        t = w - s->dq[k]; s->dq[k] = w; w = t;
    }
    out[0] = ddc_out(v, s->sh);
    out[1] = ddc_out(w, s->sh);
    return 1;
}

/* c samples, 8 at most, through the mixer and the first three sums */
static inline void ddc_first(const uint8_t *x, const int32_t *t, int c, uint32_t *a, uint32_t *q)
{
    uint32_t a0 = a[0], a1 = a[1], a2 = a[2], q0 = q[0], q1 = q[1], q2 = q[2];
#if defined __arm__ && !defined __thumb__ && defined __ARM_FEATURE_DSP
    uint32_t v, w;
    __asm__("1: ldrb %[v], [%[x]], #1\n"
            "   ldr %[w], [%[t]], #4\n"
            "   sub %[v], %[v], #128\n"
            "   subs %[c], %[c], #1\n"
            "   smlabb %[a0], %[v], %[w], %[a0]\n"
            "   smlabt %[q0], %[v], %[w], %[q0]\n"
            "   add %[a1], %[a1], %[a0]\n"
            "   add %[a2], %[a2], %[a1]\n"
            "   add %[q1], %[q1], %[q0]\n"
            "   add %[q2], %[q2], %[q1]\n"
            "   bne 1b\n"
            : [a0] "+r" (a0), [a1] "+r" (a1), [a2] "+r" (a2), [q0] "+r" (q0), [q1] "+r" (q1), [q2] "+r" (q2),
              [x] "+r" (x), [t] "+r" (t), [c] "+r" (c), [v] "=&r" (v), [w] "=&r" (w)
            : : "cc", "memory");
#else
    do {
        int32_t v = (int32_t)*x++ - 128, w = *t++;
        a0 += (uint32_t)(v * (int16_t)w); a1 += a0; a2 += a1;
        q0 += (uint32_t)(v * (w >> 16)); q1 += q0; q2 += q1;
    } while (--c);
#endif
    a[0] = a0; a[1] = a1; a[2] = a2; q[0] = q0; q[1] = q1; q[2] = q2;
}

/* n samples as the FPGA gives them (0x80 = 0); pairs written to out (at most
 * max). Starts where the last call ended */
static inline int ddc_run(ddc_t *s, const uint8_t *x, int n, int32_t *out, int max)
{
    uint32_t idx = s->idx;
    int k = 0, m = s->m, im = s->im;
    const uint8_t *e = x + n;
    while (x < e) {
        int c = m - im;
        if (c > e - x) c = (int)(e - x);
        im += c;
        ddc_first(x, s->seq + idx, c, s->ai, s->aq);
        x += c;
        idx = (idx + (uint32_t)c) & s->mask;
        if (im < m) break;
        im = 0;
        uint32_t v = s->ai[2], w = s->aq[2], t;
        for (int j = 0; j < 3; j++) {
            t = v - s->ci[j]; s->ci[j] = v; v = t;
            t = w - s->cq[j]; s->cq[j] = w; w = t;
        }
        if (k < max) k += ddc_second(s, (int32_t)v, (int32_t)w, out + 2 * k);
    }
    s->idx = idx; s->im = im;
    return k;
}

/* pairs at the start that still see the empty filter; leave them out */
#define DDC_SETTLE 3

/* m and d2 for a decimation of at most d; returns the one they make, the
 * nearest below (1: none) */
static inline int ddc_split(int d, int *m, int *d2)
{
    int best = 1;
    *m = *d2 = 1;
    for (int a = DDC_MAXM; a >= 2; a--) {
        int b = d / a;
        if (b > DDC_MAXD2) b = DDC_MAXD2;
        if (b < 1 || a * b <= best || (b > 1 && a < 5)) continue;
        best = a * b; *m = a; *d2 = b;
    }
    return best;
}
