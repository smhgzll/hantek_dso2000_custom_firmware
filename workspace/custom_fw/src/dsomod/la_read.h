/* la_read.h - how la.c reads an analyzer's stream without losing any of it:
 * how many transfers wait at the USB port and how large they are, and the
 * samples before the trigger put in order. No USB in here: tests/la/read_test.c
 * checks it on a PC, tests/la/slogic_test.c plays the reading with it.
 *
 * An analyzer can not pause. What it sends while the program does something
 * else goes into the transfers that wait, so all of them together are the
 * time the scope may be busy: the reserve. Up to 0.20.0 there were 16, for
 * 0.13 to 0.16 s; now there are as many as 1 s takes, 96 at most (1.5 MB, and
 * once more that much in the kernel): 1 s up to 1 MHz, 0.8 s at 2 MHz, 0.4 s
 * at 4 MHz.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef LA_READ_H
#define LA_READ_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define LA_URBS_MAX   96
#define LA_URBS_MIN   4
#define LA_URB_MAX    16384             /* larger ones need memory in one piece that a full scope does not have */
#define LA_RESERVE_MS 1000

typedef struct { size_t size; int n; } la_plan_t;

/* wire: bytes a second on the cable; reserve_ms 0: LA_RESERVE_MS */
static inline la_plan_t la_plan(uint32_t wire, int reserve_ms)
{
    la_plan_t p;
    /* about 10 ms of samples per transfer, 512-byte multiples (libsigrok does it so) */
    p.size = (wire / 100 + 511) & ~(size_t)511;
    if (p.size < 512) p.size = 512;
    if (p.size > LA_URB_MAX) p.size = LA_URB_MAX;
    if (reserve_ms <= 0) reserve_ms = LA_RESERVE_MS;
    uint64_t want = ((uint64_t)wire * (unsigned)reserve_ms / 1000 + p.size - 1) / p.size;
    p.n = want < LA_URBS_MIN ? LA_URBS_MIN : want > LA_URBS_MAX ? LA_URBS_MAX : (int)want;
    return p;
}

/* what n transfers hold, in ms */
static inline double la_plan_ms(la_plan_t p, int n, uint32_t wire) { return wire ? 1000.0 * (double)p.size * n / wire : 0; }

static inline void la_swap(uint8_t *a, uint8_t *b, size_t n)
{
    uint8_t t[4096];
    for (size_t k; n; a += k, b += k, n -= k) {
        k = n < sizeof t ? n : sizeof t;
        memcpy(t, a, k); memcpy(a, b, k); memcpy(b, t, k);
    }
}

/* The samples before the trigger went round and round in b[0 .. n); the oldest
 * is at k. Afterwards it is at 0. This takes a while (30 MB: about as long as
 * copying them), so it is done when nothing has to be read any more. */
static inline void la_turn(uint8_t *b, size_t n, size_t k)
{
    uint8_t t[4096];
    while (k && k < n) {
        size_t r = n - k;
        if (k <= sizeof t) { memcpy(t, b, k); memmove(b, b + k, r); memcpy(b + r, t, k); return; }
        if (r <= sizeof t) { memcpy(t, b + k, r); memmove(b + r, b, k); memcpy(b, t, r); return; }
        if (k <= r) { la_swap(b, b + k, k); b += k; n -= k; }
        else { la_swap(b, b + k, r); b += r; n -= r; k -= r; }
    }
}

#endif
