/* ddcb.h - a whole DAB block, 1.54 MHz, out of a short record (docs/DAB.md,
 * "The sound"): one filter that mixes, keeps the block and leaves 2.5 million
 * pairs a second. ddc.h does that for any band out of any record, in two
 * stages and with every sample going through six sums; here a pair is a sum
 * over 2.8 pairs' worth of samples (56 at 50 MSa/s), and the processor takes two
 * samples a time out of a word. At 50 MSa/s, what the stations with many bits
 * need, the filter's two halves are taken together: around its middle the
 * cosine is even and the sine odd, so two samples as far to the left as to the
 * right are added for the one and subtracted for the other, half the products.
 *
 * The filter: what falls onto the block's edge from 1 pair rate away is 28 dB
 * down, from further away (the FM stations) 73 dB. What it does to the block
 * itself, 4 dB less at the edges, is learnt with the way of the radio wave
 * (dabsnd.c).
 *
 * It mixes with the block's middle but starts anew with every pair, so the
 * pairs have the block where its frequency is in 2.5 million pairs a second
 * (ddcb_make() returns it): nothing is lost with that, the pairs' spectrum is a
 * circle.
 *
 * A pair is a word, I below and Q above, 16 bits each: the converter's own noise
 * is still several times the last bit, and nothing that comes in is too large.
 *
 * Shared by nograb.so (proll.c, without a library) and the job (ddcb_make()).
 */
#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>

#define DDCB_RATE 2500000
#define DDCB_MAXD 50                        /* samples a pair: 125 MSa/s */
#define DDCB_TAPS 144                       /* at most: 2.8 * 50, and up to 3 more in front of them; a multiple of 8 */
#define DDCB_FAST 20                        /* samples a pair where both halves are taken together, 56 long */
#define DDCB_SH   12

typedef struct {
    int32_t dec, taps;                      /* samples a pair; the filter's length, a multiple of 8 */
    int32_t bias[4][2];                     /* what the samples' 0, 0x80, comes to, and a half */
    uint32_t c[4][DDCB_TAPS] __attribute__((aligned(8)));    /* I below, Q above; for a pair that begins at byte 0 .. 3 of a word.
                                             * DDCB_FAST: for the samples 4 k .. 4 k + 3 of the left half I0 I2, Q0 Q2, I1 I3, Q1 Q3 */
} ddcb_t;

/* f: the block's middle in the samples, at fs = dec * DDCB_RATE. Returns where it is in the pairs, Hz */
static inline double ddcb_make(ddcb_t *s, double f, int dec)
{
    static const double A[6] = { 0.944917, 1, 0.051062, 0.001134, 0.012542, -0.000291 };      /* half a cosine series; tests/dab/filter.py */
    int n = dec * 14 / 5;
    memset(s, 0, sizeof *s);
    s->dec = dec; s->taps = (n + (dec & 1 ? 3 : dec & 2) + 7) & ~7;
    double top = 0, si = 0, sq = 0, w = 2 * M_PI * f / ((double)dec * DDCB_RATE), h[DDCB_TAPS];
    for (int i = 0; i < n; i++) {
        double t = (i - (n - 1) / 2.0) / dec, v = 0;
        for (int k = 0; k < 6; k++) v += A[k] * cos(2 * M_PI * k * t / 2.8);
        h[i] = v;
        if (fabs(v) > top) top = fabs(v);
        si += fabs(v * cos(w * t * dec)); sq += fabs(v * sin(w * t * dec));
    }
    if (sq > si) si = sq;
    double g = 32000 / top, m = ((32767 << DDCB_SH) - 128.0 * n) / (128 * si);       /* the largest number; the largest sum still has 16 bits */
    if (g > m) g = m;
    int32_t a[DDCB_TAPS], q[DDCB_TAPS], suma = 0, sumq = 0, half = 1 << (DDCB_SH - 1);
    for (int i = 0; i < n; i++) {
        double t = w * (i - (n - 1) / 2.0);
        a[i] = (int32_t)lrint(g * h[i] * cos(t)); q[i] = (int32_t)lrint(-g * h[i] * sin(t));
        suma += a[i]; sumq += q[i];
    }
    if (dec == DDCB_FAST) {
        int32_t ha = 0, hq = 0;
        for (int i = 0; i < n / 2; i++) {
            uint32_t *o = &s->c[0][(i & ~3) + (i & 1) * 2];
            o[0] |= ((uint32_t)a[i] & 0xffff) << (i & 2 ? 16 : 0); o[1] |= ((uint32_t)q[i] & 0xffff) << (i & 2 ? 16 : 0);
            ha += a[i]; hq += q[i];
        }
        s->bias[0][0] = -128 * suma - 512 * ha + half; s->bias[0][1] = -512 * hq + half;
    } else for (int b = 0; b < 4; b++) {
        for (int i = 0; i < n; i++) s->c[b][i + b] = ((uint32_t)a[i] & 0xffff) | (uint32_t)q[i] << 16;
        s->bias[b][0] = -128 * suma + half; s->bias[b][1] = -128 * sumq + half;
    }
    double r = fmod(f, DDCB_RATE);
    return r > DDCB_RATE / 2 ? r - DDCB_RATE : r;
}

/* outs pairs, the first out of the samples from x on (at a word; its bytes from off on count), each step bytes later; written to o, every stride-th byte */
typedef struct { const uint8_t *x; const uint32_t *c; uint32_t *o; int32_t words, outs, step, stride, bi, bq; } ddcb_go_t;
#if defined __arm__ && !defined __thumb__ && defined __ARM_FEATURE_DSP && !defined DDC_NO_ASM
static __attribute__((naked, noinline, unused)) void ddcb_go(const ddcb_go_t *g)
{
    __asm__ volatile(
        "push {r0, r4-r11, lr}\n"
        "mov lr, r0\n"
        "ldmia lr, {r0, r1, r2}\n"
        "mov r12, #0xff\n"
        "orr r12, r12, #0xff0000\n"
        "ldr r5, [lr, #16]\n"
        "push {r5}\n"                       /* sp: pairs to go; +4: g */
        "1:\n"
        "ldr lr, [sp, #4]\n"
        "ldr r5, [lr, #12]\n"               /* words */
        "ldr r3, [lr, #28]\n"
        "ldr r4, [lr, #32]\n"
        "mov lr, r5\n"
        "2:\n"
        ".rept 2\n"
        "ldr r5, [r0], #4\n"
        "ldmia r1!, {r8-r11}\n"
        "and r6, r12, r5\n"                 /* samples 0 and 2 */
        "and r7, r12, r5, lsr #8\n"         /* 1 and 3 */
        "smlabb r3, r6, r8, r3\n"
        "smlabt r4, r6, r8, r4\n"
        "smlabb r3, r7, r9, r3\n"
        "smlabt r4, r7, r9, r4\n"
        "smlatb r3, r6, r10, r3\n"
        "smlatt r4, r6, r10, r4\n"
        "smlatb r3, r7, r11, r3\n"
        "smlatt r4, r7, r11, r4\n"
        ".endr\n"
        "subs lr, lr, #2\n"
        "bgt 2b\n"
        "ldr lr, [sp, #4]\n"
        "mov r3, r3, lsl #4\n"              /* the two sums >> 12, in one word */
        "mov r4, r4, asr #12\n"
        "mov r3, r3, lsr #16\n"
        "orr r3, r3, r4, lsl #16\n"
        "ldr r5, [lr, #12]\n"
        "ldr r6, [lr, #20]\n"               /* step */
        "ldr r1, [lr, #4]\n"
        "ldr r7, [lr, #24]\n"               /* stride, bytes */
        "sub r0, r0, r5, lsl #2\n"
        "add r0, r0, r6\n"
        "str r3, [r2], r7\n"
        "ldr r5, [sp]\n"
        "subs r5, r5, #1\n"
        "str r5, [sp]\n"
        "bne 1b\n"
        "add sp, sp, #4\n"
        "pop {r0, r4-r11, pc}\n");
    (void)g;
}
/* the same for DDCB_FAST: x at a word, one pair after the other */
static __attribute__((naked, noinline, unused)) void ddcb_go20(const uint8_t *x, const uint32_t *c, uint32_t *o, int outs, const int32_t bias[2])
{
    __asm__ volatile(
        "push {r4-r11, lr}\n"
        "ldr r5, [sp, #36]\n"
        "ldmia r5, {r4, r5}\n"
        "push {r4, r5}\n"
        "mov r9, r3\n"
        "mov r12, #0xff\n"
        "orr r12, r12, #0xff0000\n"
        "mov lr, #0x200\n"
        "orr lr, lr, #0x2000000\n"
        "1:\n"
        "ldmia sp, {r3, r4}\n"
        ".irp k, 0, 4, 8, 12, 16, 20, 24\n"
        "ldr r5, [r0, #\\k]\n"             /* the samples i .. i + 3 */
        "ldr r6, [r0, #52 - \\k]\n"        /* 52 - i .. 55 - i: their partners, the other way round */
        "ldrd r10, [r1], #8\n"
        "and r7, r12, r5\n"
        "and r8, r12, r6, ror #24\n"
        "add r7, r7, lr\n"                  /* (no half may become negative) */
        "add r7, r7, r8\n"                  /* the sums, + 512 */
        "sub r8, r7, r8, lsl #1\n"          /* and the differences */
        "smlabb r3, r7, r10, r3\n"
        "smlabb r4, r8, r11, r4\n"
        "smlatt r3, r7, r10, r3\n"
        "smlatt r4, r8, r11, r4\n"
        "ldrd r10, [r1], #8\n"
        "and r7, r12, r5, lsr #8\n"
        "and r8, r12, r6, ror #16\n"
        "add r7, r7, lr\n"
        "add r7, r7, r8\n"
        "sub r8, r7, r8, lsl #1\n"
        "smlabb r3, r7, r10, r3\n"
        "smlabb r4, r8, r11, r4\n"
        "smlatt r3, r7, r10, r3\n"
        "smlatt r4, r8, r11, r4\n"
        ".endr\n"
        "sub r1, r1, #112\n"
        "add r0, r0, #20\n"
        "mov r3, r3, lsl #4\n"
        "mov r4, r4, asr #12\n"
        "mov r3, r3, lsr #16\n"
        "orr r3, r3, r4, lsl #16\n"
        "str r3, [r2], #4\n"
        "subs r9, r9, #1\n"
        "bne 1b\n"
        "add sp, sp, #8\n"
        "pop {r4-r11, pc}\n");
    (void)x; (void)c; (void)o; (void)outs; (void)bias;
}
#else
static inline uint32_t ddcb_word(uint32_t a, uint32_t q) { return ((uint32_t)((int32_t)a >> DDCB_SH) & 0xffff) | (uint32_t)((int32_t)q >> DDCB_SH) << 16; }
static inline void ddcb_go(const ddcb_go_t *g)
{
    const uint8_t *x = g->x;
    uint32_t *o = g->o;
    for (int k = 0; k < g->outs; k++, x += g->step, o += g->stride / 4) {
        uint32_t a = (uint32_t)g->bi, q = (uint32_t)g->bq;
        for (int i = 0; i < 4 * g->words; i++) { a += (uint32_t)(x[i] * (int16_t)g->c[i]); q += (uint32_t)(x[i] * ((int32_t)g->c[i] >> 16)); }
        *o = ddcb_word(a, q);
    }
}
static inline void ddcb_go20(const uint8_t *x, const uint32_t *c, uint32_t *o, int outs, const int32_t bias[2])
{
    for (int k = 0; k < outs; k++, x += 20) {
        uint32_t a = (uint32_t)bias[0], q = (uint32_t)bias[1];
        for (int i = 0; i < 28; i++) {
            const uint32_t *w = c + (i & ~3) + (i & 1) * 2;
            int sh = i & 2 ? 16 : 0;
            a += (uint32_t)((x[i] + x[55 - i] + 512) * (int16_t)(w[0] >> sh)); q += (uint32_t)((x[i] - x[55 - i] + 512) * (int16_t)(w[1] >> sh));
        }
        *o++ = ddcb_word(a, q);
    }
}
#endif

/* pairs out of the samples x[*at ..n-1], x at a word and *at >= 0: as many as are whole, max at most; *at moves on */
static inline int ddcb_run(const ddcb_t *s, const uint8_t *x, int *at, int n, uint32_t *o, int max)
{
    int p = *at, d = s->dec, k = 0, all = 0;
    while (all < max && ((p + all * d) & ~3) + s->taps <= n) all++;
    if (d == DDCB_FAST) {                               /* (*at stays at a word then) */
        if (all) ddcb_go20(x + (p & ~3), s->c[0], o, all, s->bias[0]);
        *at += all * d;
        return all;
    }
    int ways = d & 3 ? d & 1 ? 4 : 2 : 1;               /* every so many begin at the same byte of a word */
    for (int w = 0; w < ways && w < all; w++, p += d) {
        ddcb_go_t g = { x + (p & ~3), s->c[p & 3], o + w, s->taps / 4, (all - w + ways - 1) / ways, ways * d, 4 * ways, s->bias[p & 3][0], s->bias[p & 3][1] };
        ddcb_go(&g);
        k += g.outs;
    }
    *at += all * d;
    return k;
}
