/* tvmath.h - what the two picture decoders (tv.c, cvbs.c) count with: sine and
 * angle out of tables, for a processor without a floating point unit. Each
 * file that includes it has its own tables (4 KB of sine, 4 KB of angles). */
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

static uint16_t g_at[1025];                      /* atan(i / 1024), 65536 a turn, 4 times over (so 32768 at 45 degrees) */
static uint32_t g_rc[512];                       /* 2^26 / (512 + i + 0.5) */

static inline void at_init(void)
{
    if (g_at[1024]) return;
    for (int i = 0; i <= 1024; i++) g_at[i] = (uint16_t)lrint(atan(i / 1024.0) / (2 * M_PI) * 65536.0 * 4.0);
    for (int i = 0; i < 512; i++) g_rc[i] = (uint32_t)lrint(67108864.0 / (512 + i + 0.5));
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
    uint32_t r = ((small >> 17) * g_rc[(big >> 22) - 512]) >> 15;        /* small / big, Q16 (about) */
    if (r > 65536) r = 65536;
    uint32_t i = r >> 6, f = r & 63;
    uint32_t a = (g_at[i] + (((uint32_t)(g_at[i + (i < 1024)] - g_at[i]) * f) >> 6) + 2) >> 2;     /* 0 .. 8192 */
    if (sw) a = 16384 - a;
    if (x < 0) a = 32768 - a;
    return (uint16_t)(y < 0 ? 65536 - a : a);
}
