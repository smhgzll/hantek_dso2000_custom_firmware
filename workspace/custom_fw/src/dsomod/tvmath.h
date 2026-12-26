/* tvmath.h - what the two picture decoders (tv.c, cvbs.c) count with: sine and
 * angle out of tables, for a processor without a floating point unit. Each
 * file that includes it has its own tables (2 KB of sine, 0.4 KB of angles). */
#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>

/* 4 samples at p (p 4-aligned), as one word: the first in the lowest byte */
static inline uint32_t ld4(const uint8_t *p)
{
    uint32_t v;
    memcpy(&v, __builtin_assume_aligned(p, 4), 4);
    return v;
}

static int16_t g_sin[1024];                      /* sin, Q14 */
static inline void sin_init(void)
{
    if (g_sin[256]) return;
    for (int i = 0; i < 1024; i++) g_sin[i] = (int16_t)lrint(sin(2 * M_PI * i / 1024.0) * 16384.0);
}

static uint16_t g_at[130];                       /* atan(i / 128), 65536 a turn, 4 times over (so 32768 at 45 degrees) */
static uint16_t g_rc[66];                        /* 2^21 / (64 + i): small tables, they stay in the cache (a straight line between two entries) */

static inline void at_init(void)
{
    if (g_at[128]) return;
    for (int i = 0; i < 130; i++) g_at[i] = (uint16_t)lrint(atan(i / 128.0) / (2 * M_PI) * 65536.0 * 4.0);
    for (int i = 0; i < 66; i++) g_rc[i] = (uint16_t)lrint(2097152.0 / (64 + i));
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
    const uint16_t *q = g_rc + (big >> 25) - 64;
    uint32_t rc = q[0] - (((uint32_t)(q[0] - q[1]) * (big >> 15 & 1023)) >> 10);           /* 2^46 / big */
    uint32_t r = ((small >> 16) * rc) >> 14;     /* small / big, Q16 (about) */
    if (r > 65536) r = 65536;
    const uint16_t *t = g_at + (r >> 9);
    uint32_t a = (t[0] + (((uint32_t)(t[1] - t[0]) * (r & 511)) >> 9) + 2) >> 2;            /* 0 .. 8192 */
    if (sw) a = 16384 - a;
    if (x < 0) a = 32768 - a;
    return (uint16_t)(y < 0 ? 65536 - a : a);
}
