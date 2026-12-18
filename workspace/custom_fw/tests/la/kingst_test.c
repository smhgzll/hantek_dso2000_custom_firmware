/* kingst_test.c - la_kingst.h on a PC: the model from the EEPROM bytes, the
 * register contents, and the sample stream against an independent packer.
 *
 * It checks that dsomod does what its notes on the protocol say. It cannot
 * show that the notes are right: no real LA1010 was there to try.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <stdio.h>
#include <stdlib.h>
#include "la_kingst.h"

static long checks, wrong;
#define CHECK(c, ...) do { checks++; if (!(c)) { wrong++; printf("WRONG %d: ", __LINE__); printf(__VA_ARGS__); puts(""); } } while (0)

static void models(void)
{
    uint8_t m = 0;
    static const struct { uint8_t magic; const char *stem; } la1010[] = {
        { 0x04, "la1010a0" }, { 0x07, "la1010a1" }, { 0x0a, "la1010a2" } };
    for (int i = 0; i < 3; i++) {
        uint8_t g = la1010[i].magic;
        uint8_t e[8] = { g, (uint8_t)~g, 0, 0xff, g, (uint8_t)~g, 0, 0xff };
        const kingst_model_t *k = kingst_model(e, &m);
        CHECK(k && m == g && !strcmp(k->stem, la1010[i].stem) && k->stream_only, "magic %02x", g);
        e[0] ^= 0x10;                       /* the first copy damaged: the second one */
        k = kingst_model(e, &m);
        CHECK(k && m == g && !strcmp(k->stem, la1010[i].stem), "second copy of %02x", g);
    }
    /* the second byte picks the version */
    uint8_t a[8] = { 2, 0xfd, 1, 0xfe, 2, 0xfd, 1, 0xfe }, b[8] = { 2, 0xfd, 0, 0xff, 2, 0xfd, 0, 0xff };
    CHECK(kingst_model(a, NULL) && !strcmp(kingst_model(a, NULL)->stem, "la2016a1"), "02/01");
    CHECK(kingst_model(b, NULL) && !strcmp(kingst_model(b, NULL)->stem, "la2016"), "02/00");
    CHECK(!kingst_model(a, NULL)->stream_only, "the LA2016 is not driven");
    uint8_t ff[8], zero[8] = { 0 }, odd[8] = { 0x77, 0x88, 0, 0xff, 0x77, 0x88, 0, 0xff };
    memset(ff, 0xff, sizeof ff);
    CHECK(!kingst_model(ff, &m) && !m, "erased EEPROM");
    CHECK(!kingst_model(zero, &m) && !m, "zero EEPROM");
    CHECK(!kingst_model(odd, &m) && m == 0x77, "unknown model keeps its number");
}

static void fpga(void)
{
    CHECK(kingst_fpga_ready(0, 0x85e1, 0), "idle");
    CHECK(kingst_fpga_ready(0, 0x85e9, 0), "idle, finished");
    CHECK(kingst_fpga_ready(0, 0, 0), "run state 0");
    CHECK(!kingst_fpga_ready(0xff, 0xffff, 0xff), "not configured");
    CHECK(!kingst_fpga_ready(0, 0xffff, 0), "run state ffff");
    CHECK(!kingst_fpga_ready(0, 0x85e0, 0), "85e0: not idle");
    CHECK(!kingst_fpga_ready(0, 0x85e1, 1), "PWM output on");
}

static void registers(void)
{
    const kingst_model_t *k = NULL;
    for (size_t i = 0; i < sizeof kingst_models / sizeof kingst_models[0]; i++)
        if (kingst_models[i].magic == 0x0a) k = &kingst_models[i];
    static const struct { uint32_t rate; unsigned div; } r[] = {
        { 20000, 40000 }, { 25000, 32000 }, { 50000, 16000 }, { 100000, 8000 }, { 200000, 4000 },
        { 250000, 3200 }, { 500000, 1600 }, { 1000000, 800 }, { 2000000, 400 }, { 3000000, 0 },
        { 4000000, 200 }, { 6000000, 0 }, { 8000000, 100 }, { 12000000, 0 }, { 16000000, 50 },
        { 24000000, 0 }, { 100000000, 8 }, { 200000000, 0 }, { 0, 0 }, { 10000, 0 } };
    for (size_t i = 0; i < sizeof r / sizeof r[0]; i++)
        CHECK(kingst_divider(k, r[i].rate) == r[i].div, "divider for %u: %u, want %u", r[i].rate,
              kingst_divider(k, r[i].rate), r[i].div);

    uint8_t t[4];
    static const struct { double v; int r56, r79; } th[] = {
        { 1.4, 543, 0xf2 }, { 0.4, 241, 0xf2 }, { 4.0, 845, 0 }, { 3.0, 543, 0 }, { 99, 845, 0 } };
    for (size_t i = 0; i < sizeof th / sizeof th[0]; i++) {
        kingst_threshold(th[i].v, t);
        int a = t[0] | t[1] << 8, b = t[2] | t[3] << 8;
        CHECK(abs(a - th[i].r56) <= 1 && b == th[i].r79, "%.1f V: %d %x", th[i].v, a, b);
    }
    uint8_t s[16];
    kingst_sampling(KINGST_SAMPLES_MAX, 800, s);
    uint64_t n = 0, pre = 0;
    for (int i = 4; i >= 0; i--) n = n << 8 | s[i], pre = pre << 8 | s[5 + i];
    CHECK(n == 10000000000ULL && pre == 0, "samples %llu, pre %llu", (unsigned long long)n, (unsigned long long)pre);
    CHECK(s[10] == 1 && !s[11] && !s[12], "pre-trigger memory");
    CHECK((s[13] | s[14] << 8) == 800 && !s[15], "divider bytes");
    kingst_channels(0x80ff, s);
    CHECK(s[0] == 0xff && s[1] == 0x80 && !s[2] && !s[3], "channel mask");
    for (int i = 4; i < 16; i++) CHECK(!s[i], "no trigger, byte %d", i);
}

/* samples -> the analyzer's stream, written from its description */
static size_t pack(const uint8_t *smp, size_t n, uint8_t *out)
{
    size_t o = 0;
    for (size_t g = 0; g + 16 <= n; g += 16)
        for (int ch = 0; ch < 8; ch++) {
            unsigned word = 0;
            for (int k = 15; k >= 0; k--) word = word * 2 + ((smp[g + (size_t)k] >> ch) & 1);
            out[o++] = word % 256;
            out[o++] = word / 256;
        }
    return o;
}

static void stream(void)
{
    enum { N = 16 * 4096 };
    static uint8_t smp[N], raw[N], got[N + 64];
    /* by hand: D3 high in sample 0 and 9 only */
    uint8_t one[16] = { 0 }, o16[32];
    one[6] = 0x01; one[7] = 0x02;
    kingst_unpack_t st = { { 0 }, 0 };
    size_t n = kingst_unpack8(&st, one, 16, o16);
    CHECK(n == 16, "one group: %zu samples", n);
    for (int k = 0; k < 16; k++) CHECK(o16[k] == (k == 0 || k == 9 ? 8 : 0), "by hand, sample %d: %02x", k, o16[k]);

    srand(1010);
    for (int i = 0; i < N; i++) smp[i] = (uint8_t)(rand() >> 7);
    size_t len = pack(smp, N, raw);
    CHECK(len == N, "as many bytes as samples: %zu", len);
    for (int round = 0; round < 400; round++) {
        kingst_unpack_t u = { { 0 }, 0 };
        size_t in = 0, out = 0;
        int max = round < 100 ? 1 + round : 1 + rand() % 5000;
        while (in < len) {
            size_t m = round == 0 ? len : 1 + (size_t)rand() % (size_t)max;
            if (m > len - in) m = len - in;
            size_t k = kingst_unpack8(&u, raw + in, m, got + out);
            CHECK(k <= m + 15 && k % 16 == 0, "%zu samples from %zu bytes", k, m);
            in += m;
            out += k;
        }
        CHECK(out == N && u.npart == 0 && !memcmp(got, smp, N), "round %d: %zu samples", round, out);
    }
}

int main(void)
{
    models();
    fpga();
    registers();
    stream();
    printf("kingst: %ld checks, %ld wrong\n", checks, wrong);
    return wrong != 0;
}
