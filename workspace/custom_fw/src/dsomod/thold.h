/* thold.h - the trigger holdoff's count for the FPGA, for ptrig.c (which puts it right for
 * phoenix) and strig.h; tests/trig/strig_test.c. */
#ifndef DSOMOD_THOLD_H
#define DSOMOD_THOLD_H
#include <stdint.h>

/* The hardware holdoff: what goes to the FPGA (W 0x0a, 32 bits) for ps picoseconds with a clock
 * of `clock` Hz: the counts less one, rounded down as phoenix does; 0 up to 2^32 - 1 (34.36 s at
 * 125 MHz). phoenix 20250418 (0xbdbfc) multiplies ps by the clock in 64-bit integers first: past
 * 2^64 / clock ps (147.6 ms at 125 MHz) that wraps round, and 1 s became 14319534 counts (115 ms)
 * on a DSO2D15. Here a part at a time: microseconds, then what is left. 100 s at most */
static inline uint32_t st_hold_count(int64_t ps, uint32_t clock)
{
    if (ps <= 0 || !clock) return 0;
    if (ps > 100000000000000LL) ps = 100000000000000LL;
    uint64_t us = (uint64_t)ps / 1000000u, rest = (uint64_t)ps % 1000000u, a = us * clock;
    uint64_t n = a / 1000000u + (a % 1000000u * 1000000u + rest * clock) / 1000000000000u;
    if (n < 1) return 0;
    n--;
    return n > 0xffffffffu ? 0xffffffffu : (uint32_t)n;
}
#endif
