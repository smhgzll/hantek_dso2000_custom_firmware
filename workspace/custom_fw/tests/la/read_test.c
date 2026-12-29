/* read_test.c - la_read.h on a PC: the reserve at every rate, and the
 * samples before the trigger put in order.
 *   cc -O2 -Isrc/dsomod -o build/read_test tests/la/read_test.c && build/read_test
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include "la_read.h"

static long checks, wrong;
#define CHECK(ok, ...) do { checks++; if (!(ok) && wrong++ < 20) { printf("WRONG: " __VA_ARGS__); printf("\n"); } } while (0)

static void plans(void)
{
    static const uint32_t R[] = { 20000, 25000, 50000, 100000, 200000, 250000, 500000, 1000000, 2000000, 3000000,
                                  4000000, 5000000, 6000000, 8000000, 10000000, 12000000, 16000000, 20000000, 24000000 };
    for (size_t i = 0; i < sizeof R / sizeof R[0]; i++) {
        la_plan_t p = la_plan(R[i], 0);
        double ms = la_plan_ms(p, p.n, R[i]);
        CHECK(p.size >= 512 && p.size <= LA_URB_MAX && p.size % 512 == 0, "%u Hz: %zu bytes", R[i], p.size);
        CHECK(p.n >= LA_URBS_MIN && p.n <= LA_URBS_MAX, "%u Hz: %d transfers", R[i], p.n);
        CHECK((R[i] <= 1000000) == (ms > 950) || R[i] == 1000000, "%u Hz: %.0f ms", R[i], ms);
        CHECK(p.n == LA_URBS_MAX || ms >= 1000, "%u Hz: %.0f ms with %d transfers", R[i], ms, p.n);
        /* never less than 0.20.0 had */
        int old = (int)(R[i] / 2 / p.size);
        old = old < 4 ? 4 : old > 16 ? 16 : old;
        CHECK(p.n >= old, "%u Hz: %d transfers, there were %d", R[i], p.n, old);
        for (int r = 1; r <= 1000; r += 37) {
            la_plan_t q = la_plan(R[i], r);
            CHECK(q.size == p.size && q.n >= LA_URBS_MIN && q.n <= p.n, "%u Hz, %d ms: %d", R[i], r, q.n);
            CHECK(q.n == LA_URBS_MAX || la_plan_ms(q, q.n, R[i]) >= r, "%u Hz, %d ms: only %.1f", R[i], r, la_plan_ms(q, q.n, R[i]));
        }
    }
}

static void one(size_t n, size_t k)
{
    uint8_t *a = malloc(n + 2), *b = malloc(n + 2);
    for (size_t i = 0; i < n + 2; i++) a[i] = b[i] = (uint8_t)(rand() >> 5);
    la_turn(b + 1, n, k);
    size_t bad = b[0] != a[0] || b[n + 1] != a[n + 1];
    for (size_t i = 0; i < n; i++) bad += b[1 + i] != a[1 + (i + k) % (n ? n : 1)];
    CHECK(!bad, "%zu samples from %zu on: %zu wrong", n, k, bad);
    free(a); free(b);
}

int main(void)
{
    srand(1);
    plans();
    for (size_t n = 1; n < 40; n++) for (size_t k = 0; k <= n; k++) one(n, k);
    static const size_t E[] = { 4095, 4096, 4097, 8191, 8192, 8193, 12288, 12289, 65536, 65537, 1000003 };
    for (size_t i = 0; i < sizeof E / sizeof E[0]; i++) {
        size_t n = E[i], ks[] = { 0, 1, 2, 4095, 4096, 4097, 8192, n / 3, n / 2, n - n / 3, n - 4097 < n ? n - 4097 : 0, n - 4096 < n ? n - 4096 : 0, n - 1, n };
        for (size_t j = 0; j < sizeof ks / sizeof ks[0]; j++) if (ks[j] <= n) one(n, ks[j]);
    }
    for (int i = 0; i < 300; i++) { size_t n = 1 + (size_t)rand() % 300000; one(n, (size_t)rand() % n); }
    printf("reading an analyzer: %ld checks, %ld wrong\n", checks, wrong);
    return wrong != 0;
}
