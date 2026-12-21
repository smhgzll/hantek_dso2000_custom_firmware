/* fir16.h - sums of products of 16-bit numbers, the inner loops of the
 * receiver's filters (sdr.c, rds.c). The scope's CPU multiplies two halves of
 * words and adds the product in one cycle, which a compiler does not find for
 * arrays. The C below gives the same numbers on other machines.
 *
 * n: a multiple of 4 (pad the taps with zeros). h, and z or x: at addresses
 * that are multiples of 4. */
#pragma once
#include <stdint.h>

#if defined __arm__ && !defined __thumb__ && defined __ARM_FEATURE_DSP
#define FIR16_ASM 1
#endif

/* pairs (I in the lower half of each word, Q in the upper one) by real taps */
static inline void fir16_iq(const int32_t *z, const int16_t *h, int n, int32_t *si, int32_t *sq)
{
#ifdef FIR16_ASM
    int32_t i = *si, q = *sq;
    uint32_t a, b, c;
    __asm__("1: ldr %[c], [%[h]], #4\n"
            "   ldr %[a], [%[z]], #4\n"
            "   ldr %[b], [%[z]], #4\n"
            "   smlabb %[i], %[a], %[c], %[i]\n"
            "   smlatb %[q], %[a], %[c], %[q]\n"
            "   ldr %[a], [%[z]], #4\n"
            "   smlabt %[i], %[b], %[c], %[i]\n"
            "   smlatt %[q], %[b], %[c], %[q]\n"
            "   ldr %[c], [%[h]], #4\n"
            "   ldr %[b], [%[z]], #4\n"
            "   subs %[n], %[n], #4\n"
            "   smlabb %[i], %[a], %[c], %[i]\n"
            "   smlatb %[q], %[a], %[c], %[q]\n"
            "   smlabt %[i], %[b], %[c], %[i]\n"
            "   smlatt %[q], %[b], %[c], %[q]\n"
            "   bne 1b\n"
            : [i] "+r" (i), [q] "+r" (q), [z] "+r" (z), [h] "+r" (h), [n] "+r" (n), [a] "=&r" (a), [b] "=&r" (b), [c] "=&r" (c)
            : : "cc", "memory");
    *si = i; *sq = q;
#else
    for (int k = 0; k < n; k++) {
        *si += (int32_t)(int16_t)z[k] * h[k];
        *sq += (z[k] >> 16) * h[k];
    }
#endif
}

/* the same two with taps that are the same from both ends (h: the first half of
 * them; n: how many that half has, a multiple of 2 for the pairs and of 4 for
 * the others). The two that share a tap are added first, both halves of a
 * word in one go, so |I|, |Q|, |x| have to stay at 16383 and under. (What
 * carries over from the lower half is one unit in the upper one.) */
static inline void fir16_iq_even(const int32_t *z, const int16_t *h, int n, int32_t *si, int32_t *sq)
{
    const int32_t *y = z + 2 * n;
#ifdef FIR16_ASM
    int32_t i = *si, q = *sq;
    uint32_t a, b, c, d;
    __asm__("1: ldr %[a], [%[z]], #4\n"
            "   ldr %[b], [%[y], #-4]!\n"
            "   ldr %[c], [%[h]], #4\n"
            "   ldr %[d], [%[z]], #4\n"
            "   add %[a], %[a], %[b]\n"
            "   ldr %[b], [%[y], #-4]!\n"
            "   smlabb %[i], %[a], %[c], %[i]\n"
            "   smlatb %[q], %[a], %[c], %[q]\n"
            "   add %[d], %[d], %[b]\n"
            "   smlabt %[i], %[d], %[c], %[i]\n"
            "   subs %[n], %[n], #2\n"
            "   smlatt %[q], %[d], %[c], %[q]\n"
            "   bne 1b\n"
            : [i] "+r" (i), [q] "+r" (q), [z] "+r" (z), [y] "+r" (y), [h] "+r" (h), [n] "+r" (n), [a] "=&r" (a), [b] "=&r" (b), [c] "=&r" (c), [d] "=&r" (d)
            : : "cc", "memory");
    *si = i; *sq = q;
#else
    for (int k = 0; k < n; k++) {
        uint32_t a = (uint32_t)z[k] + (uint32_t)*--y;
        *si += (int32_t)(int16_t)a * h[k];
        *sq += ((int32_t)a >> 16) * h[k];
    }
#endif
}

/* x at a multiple of 4 */
static inline int32_t fir16_even(const int16_t *x, const int16_t *h, int n)
{
#ifdef FIR16_ASM
    const int16_t *y = x + 2 * n;
    int32_t s = 0;
    uint32_t a, b, c, d;
    __asm__("1: ldr %[a], [%[x]], #4\n"
            "   ldr %[b], [%[y], #-4]!\n"
            "   ldr %[c], [%[h]], #4\n"
            "   ldr %[d], [%[x]], #4\n"
            "   add %[a], %[a], %[b], ror #16\n"
            "   ldr %[b], [%[y], #-4]!\n"
            "   smlabb %[s], %[a], %[c], %[s]\n"
            "   smlatt %[s], %[a], %[c], %[s]\n"
            "   ldr %[c], [%[h]], #4\n"
            "   add %[d], %[d], %[b], ror #16\n"
            "   subs %[n], %[n], #4\n"
            "   smlabb %[s], %[d], %[c], %[s]\n"
            "   smlatt %[s], %[d], %[c], %[s]\n"
            "   bne 1b\n"
            : [s] "+r" (s), [x] "+r" (x), [y] "+r" (y), [h] "+r" (h), [n] "+r" (n), [a] "=&r" (a), [b] "=&r" (b), [c] "=&r" (c), [d] "=&r" (d)
            : : "cc", "memory");
    return s;
#else
    typedef int32_t __attribute__((may_alias)) two_t;
    const two_t *a = (const two_t *)(const void *)x, *b = (const two_t *)(const void *)(x + 2 * n);
    int32_t s = 0;
    for (int k = 0; k < n; k += 2) {
        uint32_t w = (uint32_t)*--b, v = (uint32_t)*a++ + (w >> 16 | w << 16);
        s += (int32_t)(int16_t)v * h[k] + ((int32_t)v >> 16) * h[k + 1];
    }
    return s;
#endif
}

static inline int32_t fir16(const int16_t *x, const int16_t *h, int n)
{
#ifdef FIR16_ASM
    int32_t s = 0, t = 0;
    uint32_t a, b, c, d;
    __asm__("1: ldr %[a], [%[x]], #4\n"
            "   ldr %[c], [%[h]], #4\n"
            "   ldr %[b], [%[x]], #4\n"
            "   ldr %[d], [%[h]], #4\n"
            "   smlabb %[s], %[a], %[c], %[s]\n"
            "   smlatt %[t], %[a], %[c], %[t]\n"
            "   subs %[n], %[n], #4\n"
            "   smlabb %[s], %[b], %[d], %[s]\n"
            "   smlatt %[t], %[b], %[d], %[t]\n"
            "   bne 1b\n"
            : [s] "+r" (s), [t] "+r" (t), [x] "+r" (x), [h] "+r" (h), [n] "+r" (n), [a] "=&r" (a), [b] "=&r" (b), [c] "=&r" (c), [d] "=&r" (d)
            : : "cc", "memory");
    return s + t;
#else
    int32_t s = 0;
    for (int k = 0; k < n; k++) s += (int32_t)x[k] * h[k];
    return s;
#endif
}
