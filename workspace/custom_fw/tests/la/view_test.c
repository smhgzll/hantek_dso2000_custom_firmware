/* view_test.c - la_view.c and the decoders that can stop and go on
 * (la_decode.c), on a PC: each answer against the plain way to get it.
 *   cc -Isrc/dsomod tests/la/view_test.c src/dsomod/la_view.c src/dsomod/la_decode.c */
#include "la_view.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

long conf_int(const conf_t *c, const char *k, long def) { (void)c; (void)k; return def; }

static unsigned checks, failed;
#define CHECK(ok, ...) do { checks++; if (!(ok)) { if (failed++ < 20) { printf("FAIL " __VA_ARGS__); puts(""); } } } while (0)

static uint32_t g_r = 12345;
static uint32_t rnd(uint32_t n) { g_r = g_r * 1664525u + 1013904223u; return (uint32_t)((uint64_t)(g_r ^ g_r >> 15) * n >> 32); }

/* ------------------------------------------------------------ made-up buses */
static uint8_t *g_b;
static uint32_t g_n, g_max;
static void put(uint8_t v, uint32_t len) { while (len-- && g_n < g_max) g_b[g_n++] = v; }

static void make_uart(int ch, double bit, uint32_t gap)
{
    uint8_t h = (uint8_t)(1u << ch);
    double t = g_n;
    unsigned v = rnd(256) << 1 | 0x200;
    if (!rnd(40)) v &= 0x1ff;                                /* a bad stop bit */
    for (int k = 0; k < 10; k++) { t += bit; put(v >> k & 1 ? h : 0, (uint32_t)t > g_n ? (uint32_t)t - g_n : 0); }
    put(h, rnd(3) ? rnd(4) : rnd(gap) + 1);
}

static void make_i2c(int scl, int sda, uint32_t q, uint32_t gap)
{
    uint8_t c = (uint8_t)(1u << scl), d = (uint8_t)(1u << sda);
    put(c | d, rnd(gap) + 2); put(c, q);
    for (int n = (int)rnd(5) + 1; n; n--)
        for (int k = 0, v = (int)rnd(512); k < 9; k++) {
            uint8_t x = v >> k & 1 ? d : 0;
            put(x, q); put(c | x, q); put(x, 1);
        }
    put(0, q); put(c, q); put(c | d, q);
}

static void make_spi(int clk, int mosi, int cs, uint32_t q, uint32_t gap)
{
    uint8_t c = (uint8_t)(1u << clk), d = (uint8_t)(1u << mosi), s = cs >= 0 ? (uint8_t)(1u << cs) : 0;
    put(s, rnd(gap) + 1);
    for (int k = (int)rnd(40) + 1; k; k--) { uint8_t x = rnd(2) ? d : 0; put(x, q); put(c | x, q); }
    put(0, 1); put(s, 1);
}

static int same(const la_ann_t *a, const la_ann_t *b)
{
    return a->s == b->s && a->e == b->e && a->value == b->value && a->row == b->row && a->kind == b->kind && !strcmp(a->text, b->text);
}

static void one(const la_dec_cfg_t *c, uint32_t rate)
{
    enum { MAX = 400000 };
    static la_ann_t all[MAX], part[MAX];
    char err[160];
    const uint8_t *b = g_b;
    uint32_t n = g_n;
    lav_sum_t s = { 0 };
    if (lav_sum_make(&s, b, n)) { puts("no memory"); exit(1); }
    uint8_t mask = (uint8_t)(1u << rnd(8) | 1u << rnd(8));

    /* the summary and the edges */
    for (int t = 0; t < 60; t++) {
        uint32_t a = rnd(n), e = a + rnd(t % 2 ? 700 : n - a) + 1;
        if (e > n) e = n;
        uint8_t hi, lo, o = 0, z = 0;
        lav_levels(&s, b, a, e, &hi, &lo);
        for (uint32_t i = a; i < e; i++) { o |= b[i]; z |= (uint8_t)~b[i]; }
        CHECK(hi == o && lo == z, "levels %u..%u: %02x %02x, want %02x %02x", a, e, hi, lo, o, z);
        uint8_t m = t % 3 ? mask : 0xff;
        long w = -1, p = -1;
        for (uint32_t i = a ? a : 1; i < n; i++) if ((b[i] ^ b[i - 1]) & m) { w = (long)i; break; }
        for (uint32_t i = a; i-- > 1;) if ((b[i] ^ b[i - 1]) & m) { p = (long)i; break; }
        long gw = lav_next(&s, b, n, a, m), gp = lav_prev(&s, b, n, a, m);
        CHECK(gw == w, "next from %u mask %02x: %ld, want %ld", a, m, gw, w);
        CHECK(gp == p, "prev before %u mask %02x: %ld, want %ld", a, m, gp, p);
    }

    /* in one go; in pieces; past the quiet parts */
    int k = la_decode(c, b, n, rate, all, MAX, err, sizeof err), bad = 0;
    CHECK(k >= 0 && k < MAX, "decode: %s", err);
    static const int size[] = { 1, 7, 512, 100000 };
    for (int q = 0; q < 8; q++) {
        la_dst_t st = { 0 };
        int got = 0;
        for (;;) {
            int j = la_decode_from(c, b, n, rate, &st, q & 4 ? &s : NULL, part + got, size[q & 3], err, sizeof err);
            got += j;
            if (j < size[q & 3]) break;
        }
        bad = got != k;
        for (int i = 0; i < got && !bad; i++) bad = !same(&all[i], &part[i]);
        CHECK(!bad, "proto %d in pieces of %d%s: %d items, want %d the same", c->proto, size[q & 3], q & 4 ? " with the summary" : "", got, k);
    }

    /* what is in view, from the kept places */
    lav_dec_t d = { 0 };
    CHECK(!lav_decode(&d, c, b, n, rate, &s, NULL, NULL, err, sizeof err) && d.total == (uint32_t)k, "kept places: %u items, want %d", d.total, k);
    for (int t = 0; t < 60; t++) {
        uint32_t a = rnd(n), e = a + rnd(t % 2 ? 3000 : n - a);
        int more, max = t % 5 ? MAX : 100, got = lav_items(&d, c, b, n, rate, &s, a, e, part, max, &more), f = 0, w = 0;
        while (f < k && all[f].e < a) f++;
        while (f + w < k && all[f + w].s <= e) w++;
        bad = got != (w > max ? max : w) || more != (w > max);
        for (int i = 0; i < got && !bad; i++) bad = !same(&all[f + i], &part[i]);
        CHECK(!bad, "proto %d items in %u..%u: %d%s, want %d", c->proto, a, e, got, more ? " and more" : "", w);
    }
    lav_dec_free(&d);
    lav_sum_free(&s);
}

int main(void)
{
    g_b = malloc(3000000);
    for (int r = 0; r < 90; r++) {
        la_dec_cfg_t c = { .baud = 115200, .cs = -1, .miso = -1, .proto = LA_DEC_UART + r % 3 };
        uint32_t gap = r % 2 ? 60 : 30000, rate = 1000000;
        c.uart_ch = (int)rnd(8);
        c.scl = (int)rnd(8); c.sda = (c.scl + 1 + (int)rnd(7)) % 8;
        c.clk = (int)rnd(8); c.mosi = (c.clk + 1 + (int)rnd(3)) % 8; c.cs = rnd(2) ? (c.clk + 5) % 8 : -1;
        c.spi_mode = (int)rnd(4);
        g_n = 0; g_max = r < 6 ? 3000000 : 1000 + rnd(400000);
        if (r % 10 == 9) g_max = 1 + rnd(600);               /* shorter than a block or two */
        uint32_t q = 1 + rnd(5);
        while (g_n < g_max) {
            if (c.proto == LA_DEC_UART) make_uart(c.uart_ch, rate / 115200.0, gap);
            else if (c.proto == LA_DEC_I2C) make_i2c(c.scl, c.sda, q, gap);
            else make_spi(c.clk, c.mosi, c.cs, q, gap);
        }
        if (r % 7 == 6) for (uint32_t i = 0; i < g_n; i += 1 + rnd(2000)) g_b[i] ^= (uint8_t)(1u << rnd(8));   /* spikes */
        one(&c, rate);
    }
    printf("%u checks, %u failed\n", checks, failed);
    return failed != 0;
}
