/* pairs16.h - the ring's 32-bit pairs to the 16 bits that sdr.c takes, and how large they are, in one go: from memory
 * that is not in the CPU's cache each look costs. The C gives the same numbers on other machines. */
#pragma once
#include <stdint.h>

#if defined __arm__ && !defined __thumb__ && defined __ARM_FEATURE_DSP
/* n: a multiple of 2, not 0; sh: 0 .. 16 */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
static __attribute__((naked, noinline, unused)) uint32_t pairs16_2(int16_t *to, const int32_t *x, int n, int sh)
{
    __asm__ volatile(
        "push {r4-r8, lr}\n"
        "rsb r12, r3, #16\n"
        "mov lr, #0\n"
        "1:\n"
        "ldm r1!, {r4, r5, r6, r7}\n"
        "eor r8, r4, r4, asr #31\n orr lr, lr, r8\n eor r8, r5, r5, asr #31\n orr lr, lr, r8\n"
        "eor r8, r6, r6, asr #31\n orr lr, lr, r8\n eor r8, r7, r7, asr #31\n orr lr, lr, r8\n"
        "mov r4, r4, lsl r12\n mov r5, r5, asr r3\n mov r4, r4, lsr #16\n orr r4, r4, r5, lsl #16\n"
        "mov r6, r6, lsl r12\n mov r7, r7, asr r3\n mov r6, r6, lsr #16\n orr r5, r6, r7, lsl #16\n"
        "subs r2, r2, #2\n"
        "stm r0!, {r4, r5}\n"
        "bgt 1b\n"
        "mov r0, lr\n"
        "pop {r4-r8, pc}\n");
}
#pragma GCC diagnostic pop
#define PAIRS16_ASM 1
#endif

/* n pairs, >> sh. Returns a number with the highest bit of the largest |value|: it is under 2^k when they all are */
static inline uint32_t pairs16(int16_t *to, const int32_t *x, int n, int sh)
{
    uint32_t top = 0;
#ifdef PAIRS16_ASM
    if (sh <= 16 && n > 1) { int m = n & ~1; top = pairs16_2(to, x, m, sh); to += 2 * m; x += 2 * m; n -= m; }
#endif
    for (n *= 2; n > 0; n--, x++) { top |= (uint32_t)(*x ^ (*x >> 31)); *to++ = (int16_t)(*x >> sh); }
    return top;
}
