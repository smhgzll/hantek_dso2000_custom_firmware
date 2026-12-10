/* pdraw_test.c - host test: pdraw.c's rounded boxes (pd_rrect,
 * pd_rrect_line) against the plain versions they replaced, which work out
 * every pixel's coverage. The fast versions must give the same pixels for
 * any box, radius, clip, colour, alpha and background, transparent ones
 * included. Then it times both for the 200 x 38 card of
 * docs/GRAPHICS_ENGINE_RESEARCH.md (host CPU: a ratio, not scope timing).
 *
 *   cc -O2 -I../../src/dsomod -o pdraw_test pdraw_test.c && ./pdraw_test
 *   (make test-gfx does this) */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define HIDDEN
int text_put(uint32_t *px, int stride, int x0, int y0, int x1, int y1, int face, const char *s,
             int x, int base, uint32_t fg)
{
    (void)px; (void)stride; (void)x0; (void)y0; (void)x1; (void)y1; (void)face; (void)s; (void)x;
    (void)base; (void)fg;
    return 0;
}
#include "pdraw.c"

/* ---- the plain versions (pdraw.c until 0.9.0) */
static void ref_rrect(const surf_t *s, int x, int y, int w, int h, int r, uint32_t top, uint32_t bot, unsigned alpha)
{
    if (w <= 0 || h <= 0) return;
    r = fix_r(r, w, h);
    for (int j = 0; j < h; j++) {
        int yy = y + j;
        if (yy < s->y0 || yy >= s->y1) continue;
        uint32_t c = h > 1 ? pd_mix(top, bot, (unsigned)(j * 256 / (h - 1))) : top;
        uint32_t *row = s->px + yy * s->stride;
        for (int i = 0; i < w; i++) {
            int xx = x + i;
            if (xx < s->x0 || xx >= s->x1) continue;
            unsigned a = rr_cov(i, j, w, h, r);
            if (a) row[xx] = over(row[xx], c, a * alpha >> 8);
        }
    }
}

static void ref_rrect_line(const surf_t *s, int x, int y, int w, int h, int r, uint32_t c, unsigned alpha)
{
    if (w <= 2 || h <= 2) { ref_rrect(s, x, y, w, h, r, c, c, alpha); return; }
    r = fix_r(r, w, h);
    int ri = r > 1 ? r - 1 : 0;
    for (int j = 0; j < h; j++) {
        int yy = y + j;
        if (yy < s->y0 || yy >= s->y1) continue;
        uint32_t *row = s->px + yy * s->stride;
        int inner_row = j > 0 && j < h - 1;
        for (int i = 0; i < w; i++) {
            int xx = x + i;
            if (xx < s->x0 || xx >= s->x1) continue;
            if (inner_row && i > 0 && i < w - 1 && ((i > r && i < w - 1 - r) || (j > r && j < h - 1 - r))) continue;
            int a = (int)rr_cov(i, j, w, h, r) - (int)rr_cov(i - 1, j - 1, w - 2, h - 2, ri);
            if (a > 0) row[xx] = over(row[xx], c, (unsigned)a * alpha >> 8);
        }
    }
}

static uint32_t rnd(void)
{
    static uint32_t v = 0x12345678;
    v ^= v << 13; v ^= v >> 17; v ^= v << 5;
    return v;
}

#define W 72
#define H 56

int main(void)
{
    static uint32_t a[W * H], b[W * H];
    static const unsigned alphas[] = { 0, 1, 52, 128, 210, 255, 256 };
    int bad = 0, n = 0;
    for (int t = 0; t < 200000 && bad < 5; t++) {
        unsigned bgkind = rnd() % 4;
        for (int k = 0; k < W * H; k++) {
            uint32_t v = rnd();
            a[k] = bgkind == 0 ? v | 0xff000000u : bgkind == 1 ? v & 0xffffff : bgkind == 2 ? v : 0;
        }
        memcpy(b, a, sizeof a);
        surf_t s = { 0, W, 0, 0, W, H };
        if (rnd() % 2) {                         /* a clip inside the picture */
            s.x0 = (int)(rnd() % W); s.x1 = s.x0 + (int)(rnd() % (W - s.x0 + 1));
            s.y0 = (int)(rnd() % H); s.y1 = s.y0 + (int)(rnd() % (H - s.y0 + 1));
        }
        int x = (int)(rnd() % (W + 20)) - 10, y = (int)(rnd() % (H + 20)) - 10;
        int w = (int)(rnd() % 64), h = (int)(rnd() % 48), r = (int)(rnd() % 34) - 2;
        uint32_t c1 = rnd() & 0xffffff, c2 = rnd() & 0xffffff;
        unsigned al = alphas[rnd() % 7];
        int line = rnd() % 2;
        s.px = a;
        if (line) ref_rrect_line(&s, x, y, w, h, r, c1, al); else ref_rrect(&s, x, y, w, h, r, c1, c2, al);
        s.px = b;
        if (line) pd_rrect_line(&s, x, y, w, h, r, c1, al); else pd_rrect(&s, x, y, w, h, r, c1, c2, al);
        n++;
        if (memcmp(a, b, sizeof a)) {
            bad++;
            printf("DIFF %s x=%d y=%d w=%d h=%d r=%d alpha=%u clip=%d,%d-%d,%d bg=%u\n",
                   line ? "pd_rrect_line" : "pd_rrect", x, y, w, h, r, al, s.x0, s.y0, s.x1, s.y1, bgkind);
        }
    }
    printf("%d cases, %d differ\n", n, bad);

    /* timing: a 200 x 38 card, radius 8, gradient, over an opaque picture */
    static uint32_t fb[800 * 480];
    for (int k = 0; k < 800 * 480; k++) fb[k] = 0xff102030u;
    surf_t s = { fb, 800, 0, 0, 800, 480 };
    for (int pass = 0; pass < 2; pass++) {
        struct timespec t0, t1;
        double us[2];
        for (int v = 0; v < 2; v++) {
            clock_gettime(CLOCK_MONOTONIC, &t0);
            for (int k = 0; k < 3000; k++) {
                unsigned al = k & 1 ? 256 : 200;
                if (v) { pd_rrect(&s, 100, 100, 200, 38, 8, 0x203040, 0x101820, al);
                         pd_rrect_line(&s, 100, 100, 200, 38, 8, 0x5080a0, al); }
                else   { ref_rrect(&s, 100, 100, 200, 38, 8, 0x203040, 0x101820, al);
                         ref_rrect_line(&s, 100, 100, 200, 38, 8, 0x5080a0, al); }
            }
            clock_gettime(CLOCK_MONOTONIC, &t1);
            us[v] = ((t1.tv_sec - t0.tv_sec) * 1e6 + (t1.tv_nsec - t0.tv_nsec) / 1e3) / 3000;
        }
        if (pass) printf("200x38 card, fill + outline: plain %.1f us, fast %.1f us (%.1fx)\n",
                         us[0], us[1], us[0] / us[1]);
    }
    return bad != 0;
}
