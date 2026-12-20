/* ddc.h - a narrow band out of a long record (docs/SPECTRUM_ARCHITECTURE.md,
 * "Zoom"): mixed down to 0 Hz and decimated while the samples come out of the
 * FPGA's memory, so that four million of them leave at most 16384 I/Q pairs.
 *
 * Shared by nograb.so (pdeep.c: the loop, integers only, no library) and by
 * the spectrum job (the numbers around it); tests/spectrum runs it on a PC.
 *
 * Two stages: a mixer and a third order CIC that keeps every m-th sample
 * (m 2..8, 32-bit sums), then a third order CIC for the rest (d2 up to 32;
 * the receiver's long records up to 1024). Up to d2 = 32 the second one works
 * in 32 bits as well: its input is shifted right first (rounded) by as much as
 * keeps its output below 2^31, which is all a CIC needs (its sums may wrap).
 * What that rounding adds is 37 dB and more under the converter's own
 * quantisation. With a larger d2 the shift would grow too large: there the
 * second stage keeps 64-bit sums and no shift, as it always did. The mixer's frequency is a whole number of fs / 4096, so its
 * table holds it exactly: no phase is rounded, no spur comes from it. What a
 * CIC takes from the edges of its band is known and given back by the job
 * (ddc_gain2). Only a small part of the output band is ever shown (1/13 at
 * most: DDC_OVER), where what folds back into it is 80 dB down and more.
 *
 * The mixer walks through its table in strides, and at almost every sample
 * the CPU's small cache had to fetch another line of it: most of the time went
 * there. ddc_start() therefore lays the table out in the order it is used, up
 * to where it repeats, and the loop reads it from front to back.
 *
 * On the scope's processor the first stage runs over a whole stretch of the
 * table at a time, with its six sums in registers (ddc_first_m2 .. m8), and
 * the combs and the second stage after it, over what it left in y[]. Measured
 * on a real DSO2D15 (2026-12-21): 0.067 to 0.085 us a sample with m 5, d2 5,
 * 0.14 to 0.15 us before. The plain C way gives the same numbers to the bit.
 */
#pragma once
#include <stdint.h>

#define DDC_TAB   4096              /* mixer table: pairs of cos, sin, Q14 */
#define DDC_MAXM  8
#define DDC_MAXD2 32
#define DDC_OVER  12                /* output rate / band, at least */
#define DDC_Y     2048              /* first stage outputs of one go */
#define DDC_D2_32 32                /* up to this d2 the second stage works in 32 bits */

typedef struct {
    uint32_t idx, mask;             /* the place in seq; seq repeats after mask + 1 pairs */
    int m, d2, im, id;              /* the stages' factors and places */
    int sh;                         /* what the output was shifted right by in all (< 0: left) */
    int pre, post;                  /* of it: before the second stage (rounded), after it */
    uint32_t ai[3], aq[3];          /* the first stage's sums: next to each other (the ARM loop loads all six) */
    uint32_t ci[3], cq[3], bi[3], bq[3], di[3], dq[3];
    uint64_t Bi[3], Bq[3], Di[3], Dq[3];    /* the same with a larger d2, in 64 bits */
    int32_t y[2 * DDC_Y];           /* the first stage's outputs of one go */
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
    for (unsigned i = 0; i < (unsigned)((uint8_t *)s->y - p); i++) ((volatile uint8_t *)p)[i] = 0;
    step &= DDC_TAB - 1;
    uint32_t len = step ? DDC_TAB / (step & -step) : 1;
    if (len < 256) len = 256;                /* (a short one several times: longer runs of whole chunks) */
    s->mask = len - 1;
    for (uint32_t i = 0; i < len + DDC_MAXM; i++) {
        const int16_t *t = tab + 2 * (i * step & (DDC_TAB - 1));
        s->seq[i] = (int32_t)((uint32_t)-t[1] << 16 | (uint16_t)t[0]);
    }
    s->m = m; s->d2 = d2;
    s->sh = ddc_shift(m, d2);
    s->pre = s->sh > 1 && d2 <= DDC_D2_32 ? s->sh - 1 : 0;     /* the second stage's output stays under 2^31 */
    s->post = s->sh - s->pre;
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

#if defined __arm__ && !defined __thumb__ && defined __ARM_FEATURE_DSP && !defined DDC_NO_ASM
/* the first stage for many chunks of M samples: acc = the six sums (ai, aq),
 * t the table from the right place on (it must not run past its end), y gets
 * the third sums after each chunk. Two samples at a time, so that a result is
 * not wanted by the next instruction */
#define DDC_FIRST_M(M) \
static __attribute__((naked, noinline, unused)) void ddc_first_m##M(uint32_t *acc, const uint8_t *x, const int32_t *t, int32_t *y, int chunks) \
{ \
    __asm__ volatile( \
        "push {r4-r11, lr}\n" \
        "ldr r12, [sp, #36]\n" \
        "push {r0}\n" \
        "ldm r0, {r4-r9}\n" \
        "1:\n" \
        ".rept " #M "/2\n" \
        "ldrb r10, [r1], #1\n" \
        "ldr r11, [r2], #4\n" \
        "ldrb r0, [r1], #1\n" \
        "ldr lr, [r2], #4\n" \
        "sub r10, r10, #128\n" \
        "smlabb r4, r10, r11, r4\n" \
        "smlabt r7, r10, r11, r7\n" \
        "sub r0, r0, #128\n" \
        "add r5, r5, r4\n" \
        "add r6, r6, r5\n" \
        "add r8, r8, r7\n" \
        "add r9, r9, r8\n" \
        "smlabb r4, r0, lr, r4\n" \
        "smlabt r7, r0, lr, r7\n" \
        "add r5, r5, r4\n" \
        "add r6, r6, r5\n" \
        "add r8, r8, r7\n" \
        "add r9, r9, r8\n" \
        ".endr\n" \
        ".if " #M " & 1\n" \
        "ldrb r10, [r1], #1\n" \
        "ldr r11, [r2], #4\n" \
        "sub r10, r10, #128\n" \
        "smlabb r4, r10, r11, r4\n" \
        "smlabt r7, r10, r11, r7\n" \
        "add r5, r5, r4\n" \
        "add r6, r6, r5\n" \
        "add r8, r8, r7\n" \
        "add r9, r9, r8\n" \
        ".endif\n" \
        "str r6, [r3], #4\n" \
        "str r9, [r3], #4\n" \
        "subs r12, r12, #1\n" \
        "bne 1b\n" \
        "pop {r0}\n" \
        "stm r0, {r4-r9}\n" \
        "pop {r4-r11, pc}\n"); \
}
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
DDC_FIRST_M(2) DDC_FIRST_M(3) DDC_FIRST_M(4) DDC_FIRST_M(5) DDC_FIRST_M(6) DDC_FIRST_M(7) DDC_FIRST_M(8)
#pragma GCC diagnostic pop
#define DDC_FIRSTS_ARM 1
#endif

/* the first stage for cn whole chunks; 1 = done the fast way */
static inline int ddc_chunks(ddc_t *s, const uint8_t *x, const int32_t *t, int cn)
{
#ifdef DDC_FIRSTS_ARM
    static void (*const F[DDC_MAXM + 1])(uint32_t *, const uint8_t *, const int32_t *, int32_t *, int) = {
        0, 0, ddc_first_m2, ddc_first_m3, ddc_first_m4, ddc_first_m5, ddc_first_m6, ddc_first_m7, ddc_first_m8 };
    F[s->m](s->ai, x, t, s->y, cn);
#else
    for (int j = 0; j < cn; j++, x += s->m, t += s->m) {
        ddc_first(x, t, s->m, s->ai, s->aq);
        s->y[2 * j] = (int32_t)s->ai[2]; s->y[2 * j + 1] = (int32_t)s->aq[2];
    }
#endif
    return 1;
}

/* one of I or Q in y (every second value): the first stage's combs, the
 * shift, the second stage's sums, in place */
static inline void ddc_mid(int32_t *y, int cn, uint32_t *c, uint32_t *b, int pre)
{
    uint32_t c0 = c[0], c1 = c[1], c2 = c[2], b0 = b[0], b1 = b[1], b2 = b[2], r = pre ? 1u << (pre - 1) : 0;
    for (int j = 0; j < cn; j++) {
        uint32_t v = (uint32_t)y[2 * j], t;
        t = v - c0; c0 = v; v = t;
        t = v - c1; c1 = v; v = t;
        t = v - c2; c2 = v; v = t;
        b0 += (uint32_t)((int32_t)(v + r) >> pre); b1 += b0; b2 += b1;
        y[2 * j] = (int32_t)b2;
    }
    c[0] = c0; c[1] = c1; c[2] = c2; b[0] = b0; b[1] = b1; b[2] = b2;
}

static inline int32_t ddc_out64(uint64_t v, int sh)
{
    int64_t x = (int64_t)v;
    return (int32_t)(sh >= 0 ? x >> sh : (int64_t)((uint64_t)x << -sh));
}

/* the same with d2 over DDC_D2_32: 64-bit sums, no shift before them */
static inline int ddc_tail64(ddc_t *s, int cn, int32_t *out, int max)
{
    int k = 0;
    for (int j = 0; j < cn; j++) {
        uint32_t v = (uint32_t)s->y[2 * j], w = (uint32_t)s->y[2 * j + 1], t;
        for (int q = 0; q < 3; q++) {
            t = v - s->ci[q]; s->ci[q] = v; v = t;
            t = w - s->cq[q]; s->cq[q] = w; w = t;
        }
        s->Bi[0] += (uint64_t)(int64_t)(int32_t)v; s->Bi[1] += s->Bi[0]; s->Bi[2] += s->Bi[1];
        s->Bq[0] += (uint64_t)(int64_t)(int32_t)w; s->Bq[1] += s->Bq[0]; s->Bq[2] += s->Bq[1];
        if (++s->id < s->d2) continue;
        s->id = 0;
        uint64_t a = s->Bi[2], b = s->Bq[2], u;
        for (int q = 0; q < 3; q++) {
            u = a - s->Di[q]; s->Di[q] = a; a = u;
            u = b - s->Dq[q]; s->Dq[q] = b; b = u;
        }
        if (k < max) { out[2 * k] = ddc_out64(a, s->sh); out[2 * k + 1] = ddc_out64(b, s->sh); k++; }
    }
    return k;
}

/* cn outputs of the first stage in y: the rest of the way; pairs to out */
static inline int ddc_tail(ddc_t *s, int cn, int32_t *out, int max)
{
    if (s->d2 > DDC_D2_32) return ddc_tail64(s, cn, out, max);
    int k = 0, d2 = s->d2, id = s->id, post = s->post;
    ddc_mid(s->y, cn, s->ci, s->bi, s->pre);
    ddc_mid(s->y + 1, cn, s->cq, s->bq, s->pre);
    for (int j = 0; j < cn; j++) {
        if (++id < d2) continue;
        id = 0;
        uint32_t v = (uint32_t)s->y[2 * j], w = (uint32_t)s->y[2 * j + 1], t;
        for (int q = 0; q < 3; q++) {          /* (with d2 = 1 these and the sums before cancel) */
            t = v - s->di[q]; s->di[q] = v; v = t;
            t = w - s->dq[q]; s->dq[q] = w; w = t;
        }
        if (k < max) {
            out[2 * k] = post >= 0 ? (int32_t)v >> post : (int32_t)(v << -post);
            out[2 * k + 1] = post >= 0 ? (int32_t)w >> post : (int32_t)(w << -post);
            k++;
        }
    }
    s->id = id;
    return k;
}

/* n samples as the FPGA gives them (0x80 = 0); pairs written to out (at most
 * max). Starts where the last call ended */
static inline int ddc_run(ddc_t *s, const uint8_t *x, int n, int32_t *out, int max)
{
    uint32_t idx = s->idx, len = s->mask + 1;
    int k = 0, m = s->m, im = s->im;
    const uint8_t *e = x + n;
    while (x < e) {
        int cn;
        if (im || e - x < m) {                  /* a chunk begun before, or one that ends later */
            int c = m - im;
            if (c > e - x) c = (int)(e - x);
            im += c;
            ddc_first(x, s->seq + idx, c, s->ai, s->aq);
            x += c;
            idx = (idx + (uint32_t)c) & s->mask;
            if (im < m) break;
            im = 0;
            s->y[0] = (int32_t)s->ai[2]; s->y[1] = (int32_t)s->aq[2];
            cn = 1;
        } else {                                /* whole chunks, as far as the table goes on (it has DDC_MAXM more) */
            uint32_t room = (len - idx + (uint32_t)m - 1) / (uint32_t)m;
            cn = (int)((e - x) / m);
            if ((uint32_t)cn > room) cn = (int)room;
            if (cn > DDC_Y) cn = DDC_Y;
            ddc_chunks(s, x, s->seq + idx, cn);
            x += cn * m;
            idx = (idx + (uint32_t)(cn * m)) & s->mask;
        }
        k += ddc_tail(s, cn, out + 2 * k, max - k);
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
