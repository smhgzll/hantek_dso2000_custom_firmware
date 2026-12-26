/* cv_arm.c: cvbs.c's ARM loops against the same in C, with made-up numbers. Built for the scope's processor and run by
 * arm.sh (make test-tv-arm); exit code 0: all equal */
#include "../../src/dsomod/cvbs.c"
#include <stdio.h>

static uint32_t rs = 12345;
static uint32_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5; return rs; }
static int rng(int a, int b) { return a + (int)(rnd() % (uint32_t)(b - a + 1)); }

int main(void)
{
    static uint8_t x[2048];
    static uint32_t a[2048], b[2048], add[2][2 * PAIRS], yw[1024], pa[PAIRS + 4], pb[PAIRS + 4];
    int bad = 0, clamped = 0, n = 0;
    tables();
    for (int r = 0; r < 3000 && !bad; r++) {
        for (int i = 0; i < 2048; i++) x[i] = r & 1 ? (uint8_t)rnd() : (uint8_t)(128 + 100 * sin(i * (0.3 + r * 0.001)));
        int m = rng(480, 700), o = rng(8, 40);
        int g1 = rng(-9000, 9000), g2 = rng(-9000, 9000), g0 = rng(0, 32767);
        klum_t k = { rng(-2000000, 2000000), (uint32_t)(g0 & 0xFFFF) | (uint32_t)g1 << 16, g2, rng(0, 12288), rng(0, 12288) };
        luma_c(x + o, a, a + m, &k, 1); luma_1(x + o, b, b + m, &k);
        if (memcmp(a, b, 4 * (size_t)m)) { printf("luma differs, round %d\n", r); bad++; }
        kmix_t q = { rnd(), rnd(), g_cs + (r & 2 ? 256 : 0) };
        mix_c(x + o, a, a + m, &q, 1); mix_1(x + o, b, b + m, &q);
        if (memcmp(a, b, 4 * (size_t)m)) { printf("mix differs, round %d\n", r); bad++; }
        /* the colour: gains from faint to far too much */
        int e = rng(0, 14), W = rng(4, 9), up = r >> 1 & 1;
        kchr_t c = { rng(0, 65535), rng(60000, 180000), a + W, rng(-1 << 18, 1 << 18) >> rng(0, 6), rng(-1 << 18, 1 << 18) >> rng(0, 6), rng(-1 << 17, 1 << 17) >> rng(0, 6),
                     rng(-1 << 17, 1 << 17) >> rng(0, 6), 0x10001u << e, ~(0x10001u * ((2u << e) - 1)), NEUTRAL, up ? 0xFFFF0000u : 0xFFFFu, 0 };
        for (int i = 0; i < 2 * PAIRS; i++) add[0][i] = add[1][i] = rnd();
        for (int p = 0; p < 2; p++) {
            c.end = add[0] + PAIRS; chroma_c(add[0], a, &c, p);
            c.end = add[1] + PAIRS; if (p) chroma_p(add[1], a, &c); else chroma_n(add[1], a, &c);
            if (memcmp(add[0], add[1], sizeof add[0])) { printf("colour differs, round %d, %s\n", r, p ? "PAL" : "NTSC"); bad++; }
        }
        for (int i = 0; i < PAIRS; i++) { uint32_t t = a[(c.off + i * c.dc) / 65536 + W] - a[(c.off + i * c.dc) / 65536]; clamped += ((t + c.lim) & c.out) != 0; n++; }
        /* the pixels: colours and luminance over their whole range */
        for (int i = 0; i < PAIRS; i++) add[0][i] = (uint32_t)(rng(1, 511) + TPX) << 20 | (uint32_t)rng(1, 511) << 10 | (uint32_t)rng(1, 511);
        int32_t y0 = 6000;
        for (int i = 0; i < 1024; i++) { int32_t y1 = rng(0, 12288); yw[i] = (uint32_t)y0 + ((uint32_t)((y1 - y0) / 2) << 16); y0 = y1; }
        kpix_t z = { rng(32768, 98303), rng(50000, 100000), g_px + 192, pa + PAIRS };
        memset(pa, 0, sizeof pa); memset(pb, 0, sizeof pb);
        pixels_c(pa, yw, add[0], &z); z.end = pb + PAIRS; pixels_1(pb, yw, add[0], &z);
        if (memcmp(pa, pb, sizeof pa)) { printf("pixels differ, round %d\n", r); bad++; }
    }
    printf("cv_arm: %s; %d of %d colours were held at their limit\n", bad ? "DIFFERENT" : "the ARM loops and C are equal", clamped, n);
    return bad != 0;
}
