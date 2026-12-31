/* pwave_test.c - host test: the trace renderer's loops (pwave.c) against the
 * plain versions they replaced.
 *
 *   spans   the line through the samples: each sub-column's lowest and highest
 *           y may differ by 2/256 of a pixel (the plain version rounds twice)
 *   brush   the same numbers
 *   paint   the glow, the line and its core (or the phosphor) in one pass over
 *           blocks of 16 columns: the same pixels as three passes one after
 *           the other, each column by column
 *
 * on random samples, sample rates, widths, glows and colours. Then it times
 * both on two channels of 4000 samples (host CPU: a ratio, not scope timing).
 *
 *   make test-gfx */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "theme.h"
void *phook_real_fn(const char *lib, const char *name) { (void)lib; (void)name; return NULL; }
int pcover(const void *plot) { (void)plot; return 0; }
static const int8_t *g_rests;            /* what psmooth.c would give */
const int8_t *psmooth_rest(const int16_t *d, int i0, int i1) { (void)d; (void)i0; (void)i1; return g_rests; }
uint32_t phook_fb(uint32_t rgb) { return rgb; }
void theme_wave_params(wave_params_t *p) { memset(p, 0, sizeof *p); }
/* palign.c's independent trigger: nothing moved */
int palign_view(int ch, const int16_t *d, int n, double start, double span, double *move, int *valid)
{ (void)ch; (void)d; (void)start; (void)span; (void)move; *valid = n; return 0; }
void pcopy_mark(int x, int y, int w, int h) { (void)x; (void)y; (void)w; (void)h; }
void pcopy_mark_all(void) { }
void pcopy_whole(const void *plot) { (void)plot; }
void pcopy_same_view(const void *plot) { (void)plot; }
void pcopy_fft_next(void) { }
void pcopy_fft_keep(void) { }
void pcopy_mark_traces(void) { }
int pcopy_fft(void) { return 0; }
#include "phwl.h"
#define PHWL_TEST
#include "phwl.c"
hwl_pic_t *phwl_begin(const void *plot, int w, int h, int n, const uint16_t *col, const uint16_t *core)
{ (void)plot; (void)w; (void)h; (void)n; (void)col; (void)core; return NULL; }
const hwl_lut_t *phwl_lut(int k) { (void)k; return NULL; }
const uint8_t *phwl_from(void) { return NULL; }
void phwl_drawn(int layer) { (void)layer; }
/* pstop.c: the scope runs */
int pstop_held(void) { return 0; }
int pstop_stopping(void) { return 0; }
#include "pwave.c"

#define W 770
#define H 400

/* ---- the plain versions (pwave.c until 2026-12-12); the plain spans are
 * spans_vectors_slow() */
static int32_t g_blo[NSMAX], g_bhi[NSMAX];
static int16_t g_clo[MAXW], g_chi[MAXW];
static void ref_brush(int r, int *ja, int *jb)
{
    brush_table(r);
    int K = g_next;
    int a = g_jmin - K, b = g_jmax + K;
    if (a < 0) a = 0;
    if (b > g_ns - 1) b = g_ns - 1;
    for (int j = a; j <= b; j++) {
        int32_t lo = EMPTY_LO, hi = EMPTY_HI;
        int k0 = j - K < g_jmin ? g_jmin - j : -K, k1 = j + K > g_jmax ? g_jmax - j : K;
        for (int k = k0; k <= k1; k++) {
            int q = j + k;
            if (g_ln[q].lo > g_ln[q].hi) continue;
            int e = g_ext[k < 0 ? -k : k];
            if (g_ln[q].lo - e < lo) lo = g_ln[q].lo - e;
            if (g_ln[q].hi + e > hi) hi = g_ln[q].hi + e;
        }
        g_blo[j] = lo; g_bhi[j] = hi;
    }
    *ja = a; *jb = b;
}

static uint16_t r_acc[MAXH];
static void ref_cover(int ja, int jb, int ymin, int ymax, const out_t *o)
{
    int sh = g_sub == 4 ? 2 : g_sub == 2 ? 1 : 0;
    int32_t top = ymin * 256, bot = (ymax + 1) * 256;
    int xa = ja / g_sub, xb = jb / g_sub;
    for (int x = xa; x <= xb; x++) {
        int rmin = MAXH, rmax = -1;
        for (int s = 0; s < g_sub; s++) {
            int j = x * g_sub + s;
            if (j < ja || j > jb) continue;
            int32_t lo = g_blo[j], hi = g_bhi[j];
            if (lo >= hi) continue;
            if (lo < top) lo = top;
            if (hi > bot) hi = bot;
            if (lo >= hi) continue;
            int ra = lo >> 8, rb = (hi - 1) >> 8;
            if (ra < rmin) rmin = ra;
            if (rb > rmax) rmax = rb;
            if (ra == rb) { r_acc[ra] += (uint16_t)(hi - lo); continue; }
            r_acc[ra] += (uint16_t)(((ra + 1) << 8) - lo);
            for (int r = ra + 1; r < rb; r++) r_acc[r] += 256;
            r_acc[rb] += (uint16_t)(hi - (rb << 8));
        }
        for (int r = rmin; r <= rmax; r++) {
            unsigned a = r_acc[r] >> sh;
            r_acc[r] = 0;
            if (!a) continue;
            if (o->ph) {
                uint8_t *p = o->ph + r * o->w + x;
                unsigned v = *p + (a * o->gain >> 8);
                *p = (uint8_t)(v > 255 ? 255 : v);
            } else {
                uint16_t *p = o->fr + r * o->w + x;
                *p = mix565(*p, o->col, a * o->alpha >> 8);
            }
        }
    }
}

static void ref_halo(int ja, int jb, int ymin, int ymax, int G, unsigned A, const out_t *o)
{
    int xa = ja / g_sub, xb = jb / g_sub, w = o->w;
    if (G > 12) G = 12;
    unsigned al[13];
    for (int d = 1; d <= G; d++) {
        unsigned q = (unsigned)(G + 1 - d) * 256 / (unsigned)(G + 1);
        al[d] = A * (q * q >> 8) >> 8;
    }
    for (int x = xa; x <= xb; x++) {
        int32_t lo = EMPTY_LO, hi = EMPTY_HI;
        for (int s = 0; s < g_sub; s++) {
            int j = x * g_sub + s;
            if (j < ja || j > jb || g_blo[j] >= g_bhi[j]) continue;
            if (g_blo[j] < lo) lo = g_blo[j];
            if (g_bhi[j] > hi) hi = g_bhi[j];
        }
        if (lo >= hi) { g_clo[x] = 32767; g_chi[x] = -32767; continue; }
        int r0 = lo >> 8, r1 = (hi - 1) >> 8;
        g_clo[x] = (int16_t)(r0 < -FAR ? -FAR : r0 > FAR ? FAR : r0);
        g_chi[x] = (int16_t)(r1 < -FAR ? -FAR : r1 > FAR ? FAR : r1);
    }
    int x0 = xa - G < 0 ? 0 : xa - G, x1 = xb + G >= w ? w - 1 : xb + G;
    for (int x = x0; x <= x1; x++) {
        int mlo = 32767, mhi = -32767;
        if (x >= xa && x <= xb) { mlo = g_clo[x]; mhi = g_chi[x]; }
        int pl = mlo, ph = mhi;
        for (int d = 1; d <= G; d++) {
            int l = x - d, r = x + d;
            if (l >= xa && l <= xb) { if (g_clo[l] < mlo) mlo = g_clo[l]; if (g_chi[l] > mhi) mhi = g_chi[l]; }
            if (r >= xa && r <= xb) { if (g_clo[r] < mlo) mlo = g_clo[r]; if (g_chi[r] > mhi) mhi = g_chi[r]; }
            if (mlo > mhi) continue;
            int L = mlo - d, H_ = mhi + d;
            int ya, yb, yc, yd;
            if (pl > ph) { ya = L; yb = H_; yc = 1; yd = 0; }
            else { ya = L; yb = pl - 1; yc = ph + 1; yd = H_; }
            if (ya < ymin) ya = ymin;
            if (yb > ymax) yb = ymax;
            if (yc < ymin) yc = ymin;
            if (yd > ymax) yd = ymax;
            uint16_t *col = o->fr + x;
            unsigned a = al[d];
            for (int y = ya; y <= yb; y++) col[y * w] = mix565(col[y * w], o->col, a);
            for (int y = yc; y <= yd; y++) col[y * w] = mix565(col[y * w], o->col, a);
            pl = L; ph = H_;
        }
    }
}

/* ---- */
static uint32_t R = 2463534242u;
static uint32_t rnd(void) { R ^= R << 13; R ^= R >> 17; R ^= R << 5; return R; }
static int rr(int a, int b) { return a + (int)(rnd() % (unsigned)(b - a + 1)); }

static int16_t samples[200000];
static struct { char b[128]; } seg;

static void make_samples(int n)
{
    int kind = rr(0, 3), v = rr(-150, 150), a = rr(1, 200), per = rr(2, 3000);
    for (int i = 0; i < n; i++) {
        if (kind == 0) v += rr(-3, 3);                                   /* slow */
        else if (kind == 1) v = i % per < per / 2 ? a : -a;              /* square */
        else if (kind == 2) v = rr(-a, a);                               /* noise */
        else v = (int)((long)a * (abs(i % per - per / 2) * 4 - per) / per); /* triangle */
        if (rnd() % 5000 == 0) v = rr(-32768, 32767);                    /* far off the screen */
        samples[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
    }
}

static void make_map(map_t *m, int n)
{
    double span = rnd() % 3 ? rr(2, n) : rr(2, 40), start = rr(-20, n / 2) + rr(0, 99) / 100.0, ys = rr(20, 400) / 100.0;
    if (rnd() % 10 == 0) ys = rr(1, 60);
    double step = (double)W * g_sub / span;
    int x0 = rnd() % 4 ? 0 : rr(0, 300);
    m->step = (int64_t)(step * 65536.0);
    m->base = ((int64_t)x0 * g_sub << 16) - (int64_t)(start * step * 65536.0) + ((int64_t)g_sub << 15);
    m->ystep = (int32_t)(ys * 256.0);
    m->ybase = rr(0, H) * 256 + m->ystep / 2;
    m->ymin = rnd() % 4 ? 0 : rr(0, 100); m->ymax = rnd() % 4 ? H - 1 : rr(200, H - 1);
    double a = start - 1.0, b = start + span + 1.0;
    m->i0 = a < 0 ? 0 : a > n - 1 ? n - 1 : (int)a;
    m->i1 = b < 0 ? 0 : b > n - 1 ? n - 1 : (int)b;
}

static int32_t lo2[NSMAX], hi2[NSMAX];
static uint16_t f1[W * H] __attribute__((aligned(32))), f2[W * H];
static uint8_t p1[W * H], p2[W * H];
static double ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }

#ifndef LAYER_RUNS
#define LAYER_RUNS 300
#endif
/* ---- the layer (phwl.c): the traces as bytes of a palette, blended over the
 * frame by the display, against the same traces drawn into the frame */
static int d5(uint16_t a, uint16_t b)               /* the largest difference of a colour, in 1/31 */
{
    int r = abs((a >> 11) - (b >> 11)), g = abs((a >> 5 & 63) - (b >> 5 & 63)) / 2, u = abs((a & 31) - (b & 31));
    return r > g ? r > u ? r : u : g > u ? g : u;
}

/* the afterglow in the layer against the one in the frame */
static int after_test(uint16_t *f1, uint16_t *f2)
{
    enum { PITCH = (W + 15) / 16 * 16 };
    static uint8_t px[PITCH * H] __attribute__((aligned(16))), ph[W * H];
    int worst = 0;
    for (int it = 0; it < 40; it++) {
        uint16_t col = (uint16_t)rnd(), core = lighten565(col, PH_CORE);
        uint32_t pal[256]; uint8_t from[256]; hwl_lut_t lut[HWL_MAXCH];
        hwl_palette(pal, from, lut, 1, &col, &core);
        memset(px, 0, sizeof px);
        for (int i = 0; i < W * H; i++) { ph[i] = rnd() % 5 ? 0 : (uint8_t)rnd(); f1[i] = f2[i] = (uint16_t)rnd(); }
        hwl_pic_t pic = { .px = px, .pitch = PITCH };
        uint64_t prev[HWL_TILES] = { 0 };
        lay_t lay = { &pic, prev, lut[0].to, from };
        phosphor_layer(ph, W, H, &lay);
        g_lut_chan_col[0] = (uint16_t)~col;
        phosphor_draw(f1, ph, W * H, chan_lut(0, col));
        for (int y = 0; y < H; y++) hwl_row(f2 + y * W, px + y * PITCH, W, pal);
        for (int i = 0; i < W * H; i++) { int d = d5(f1[i], f2[i]); if (d > worst) worst = d; }
    }
    printf("layer, afterglow: differences up to %d/31\n", worst);
    return worst > 2;
}

static int layer_test(int16_t *samples, void *seg, uint16_t *f1, uint16_t *f2)
{
    enum { PITCH = (W + 15) / 16 * 16 };
    static uint8_t px[PITCH * (H + 1)] __attribute__((aligned(16)));
    static uint8_t want[HWL_TILES][64];
    long hist[4][32] = { { 0 } }, lit[4] = { 0 };       /* lines, with a core, dots; where two cross */
    int worst[4] = { 0 }, wx[4] = { 0 }, wy[4] = { 0 }, wit[4] = { 0 };
    for (int it = 0; it < LAYER_RUNS; it++) {
        const int nch = 1 + (it % 3 == 2), dot = it % 5 == 4;
        uint16_t col[2] = { (uint16_t)rnd(), (uint16_t)rnd() }, core[2];
        const int glow = !dot && rnd() % 3 != 0;
        uint32_t pal[256]; uint8_t from[256]; hwl_lut_t lut[HWL_MAXCH];
        for (int c = 0; c < 2; c++) core[c] = glow ? lighten565(col[c], 120) : col[c];
        hwl_palette(pal, from, lut, nch, col, core);
        memset(px, 0, sizeof px);
        hwl_pic_t pic = { .px = px, .pitch = PITCH };
        for (int i = 0; i < W * H; i++) f1[i] = f2[i] = rnd() % 8 ? 0x0841 : (uint16_t)rnd();
        static uint8_t two[W * H];              /* where both channels are */
        memset(two, 0, sizeof two);
        for (int c = 0; c < nch; c++) {
            uint64_t prev[HWL_TILES];
            memcpy(prev, pic.mask, sizeof prev);
            lay_t lay = { &pic, prev, lut[c].to, from };
            int n = dot ? rr(20, 900) : rr(2, 4000), v = 0;
            for (int i = 0; i < n; i++) { v += rr(-6, 6) * (it % 7 == 0 ? 20 : 1); if (v > 120 || v < -120) v /= 2; samples[i] = (int16_t)v; }
            g_sub = 1 << rnd() % 3; g_ns = W * g_sub;
            map_t m = { .base = (int64_t)(rr(-60, 60) * g_sub) * 65536, .step = (int64_t)g_ns * 65536 / n * rr(1, 3), .ybase = rr(40, H - 40) * 256,
                        .ystep = 256 * rr(1, 3), .i1 = n - 1, .ymax = H - 1 };
            out_t o = { f1, W, col[c], 256, NULL, 0 };
            int r = rr(glow ? 160 : 96, 512);
            static uint16_t was[W * H];
            memcpy(was, f1, sizeof was);
            if (dot) {
                dots(seg, &m, r + 32, &o);
                dots_layer(seg, &m, r + 32, W, &lay, 0);
            } else {
                spans_reset();
                spans_vectors(seg, &m);
                if (g_jmax < g_jmin) continue;
                paint_t q = { .ymin = 0, .ymax = H - 1, .G = glow ? rr(2, 9) : 0, .A = (unsigned)rr(40, 190), .core = glow, .cocol = core[c] };
                brush(0, r, &q.ja, &q.jb);
                if (q.core) brush(1, r * 2 / 5, &q.ka, &q.kb);
                paint_t q2 = q;
                paint(&q, &o);
                brush(0, r, &q2.ja, &q2.jb);
                if (q2.core) brush(1, r * 2 / 5, &q2.ka, &q2.kb);
                paint_layer(&q2, &lay, W);
            }
            for (int i = 0; i < W * H; i++) if (was[i] != f1[i]) two[i]++;
        }
        for (int y = 0; y < HWL_TILES; y++) for (int b = 0; b < TILE; b++) if (g_tile[y][b % 4]) { puts("layer: the piece is not empty"); return 1; }
        /* every byte lies in a marked tile */
        memset(want, 0, sizeof want);
        for (int y = 0; y < H; y++) for (int x = 0; x < PITCH; x++) {
            if (!px[y * PITCH + x]) continue;
            if (!(pic.mask[y >> 3] >> (x / 16) & 1)) { printf("layer: run %d: %d, %d outside the marked tiles\n", it, x, y); return 1; }
            if (x >= W) { printf("layer: run %d: beside the picture\n", it); return 1; }
        }
        for (int x = 0; x < PITCH; x++) if (px[H * PITCH + x]) { puts("layer: below the picture"); return 1; }
        for (int y = 0; y < H; y++) hwl_row(f2 + y * W, px + y * PITCH, W, pal);
        for (int i = 0; i < W * H; i++) {
            if (!two[i] && !px[i / W * PITCH + i % W]) { if (f1[i] != f2[i]) { puts("layer: a pixel beside the trace"); return 1; } continue; }
            int d = d5(f1[i], f2[i]);
            int k = two[i] > 1 ? 3 : dot ? 2 : glow;        /* (of two faint ones, one is left out) */
            lit[k]++;
            hist[k][d]++;
            if (d > worst[k]) { worst[k] = d; wx[k] = i % W; wy[k] = i / W; wit[k] = it; }
        }
    }
    static const char *const nm[] = { "lines", "with a core", "dots", "where two cross" };
    for (int k = 0; k < 4; k++) {
        printf("layer, %s: %ld pixels, differences in 1/31:", nm[k], lit[k]);
        for (int d = 0; d < 32; d++) if (hist[k][d]) printf(" %d: %.3f %%", d, 100. * hist[k][d] / lit[k]);
        printf("; worst in run %d at %d, %d\n", wit[k], wx[k], wy[k]);
    }
    return worst[0] > 2 || worst[1] > 5 || worst[2] > 2;
}

/* a channel of one segment: drawn over what another trace left in g_ln, with other
 * sub-columns too; it must be as after spans_reset() */
static int alone_test(const void *seg)
{
    static span_t want[NSMAX];
    long cols = 0;
    for (int it = 0; it < 6000; it++) {
        int n = rnd() % 3 ? rr(2, 5000) : rr(2, 60000), ja, jb;
        map_t m;
        make_samples(n);
        if (it % 3) {                           /* the trace before it */
            g_sub = rnd() & 1 ? 4 : 2; g_ns = W * g_sub;
            make_map(&m, n);
            if (it % 3 == 1) spans_alone(seg, &m); else { spans_reset(); spans_vectors(seg, &m); }
        }
        g_sub = rnd() & 1 ? 4 : 2; g_ns = W * g_sub;
        make_map(&m, n);
        spans_alone(seg, &m);
        memcpy(want, g_ln, sizeof want); ja = g_jmin; jb = g_jmax;
        for (int j = 0; j < NSMAX; j++) if (want[j].lo <= want[j].hi && (j < ja || j > jb)) { printf("alone: run %d: a leftover in %d\n", it, j); return 1; }
        spans_reset();
        spans_vectors(seg, &m);
        if (ja != g_jmin || jb != g_jmax || memcmp(want, g_ln, sizeof want)) {
            printf("alone: run %d: another line, %d..%d and %d..%d\n", it, ja, jb, g_jmin, g_jmax);
            return 1;
        }
        cols += jb >= ja ? jb - ja + 1 : 0;
    }
    printf("a trace alone: 6000 over what others left, %ld columns, the same\n", cols);
    return 0;
}

/* pwave_test [layer|traces]: one half only */
int main(int argc, char **argv)
{
    const char *only = argc > 1 ? argv[1] : "";
    int16_t *sp = samples;
    memcpy(seg.b + SG_DATA, &sp, sizeof sp);
    long bad = 0, worst = 0, cols = 0, off = 0;
    for (int it = 0; it < (strcmp(only, "layer") ? 6000 : 0); it++) {
        int n = rnd() % 3 ? rr(2, 5000) : rr(2, 100000), segs = rr(1, 3), jmn, jmx;
        map_t m[3];
        g_sub = rnd() & 1 ? 4 : 2; g_ns = W * g_sub;
        make_samples(n);
        for (int k = 0; k < segs; k++) make_map(&m[k], n);
        spans_reset();
        for (int k = 0; k < segs; k++) spans_vectors_slow(samples, &m[k]);
        for (int j = 0; j < NSMAX; j++) { lo2[j] = g_ln[j].lo; hi2[j] = g_ln[j].hi; } jmn = g_jmin; jmx = g_jmax;
        spans_reset();
        for (int k = 0; k < segs; k++) spans_vectors(&seg, &m[k]);
        if (g_jmin != jmn || g_jmax != jmx) { bad++; printf("range %d..%d, plain %d..%d\n", g_jmin, g_jmax, jmn, jmx); }
        for (int j = 0; j < g_ns; j++) {
            if (lo2[j] > hi2[j] && g_ln[j].lo > g_ln[j].hi) continue;
            /* off the screen by far the plain version's own error is larger */
            if (lo2[j] < -H * 256 * 4 || hi2[j] > H * 256 * 4) { off++; continue; }
            long a = labs((long)lo2[j] - g_ln[j].lo), b = labs((long)hi2[j] - g_ln[j].hi);
            cols++;
            if (a > worst) worst = a;
            if (b > worst) worst = b;
            if (a > 2 || b > 2) bad++;
        }
        if (bad) { printf("spans: run %d differs\n", it); return 1; }
        if (g_jmax < g_jmin) continue;
        int r = rr(96, 512), rk = r * 2 / 5, ja, jb, ja2, jb2, G = rnd() % 4 ? rr(1, 12) : 0;
        paint_t c = { .ymin = m[0].ymin, .ymax = m[0].ymax, .G = G, .A = (unsigned)rr(0, 256), .core = rnd() % 3 != 0, .cocol = (uint16_t)rnd() };
        for (int i = 0; i < W * H; i++) f1[i] = f2[i] = rnd() % 8 ? 0x0841 : (uint16_t)rnd();
        memset(p1, 0, sizeof p1); memset(p2, 0, sizeof p2);
        out_t o = { f1, W, (uint16_t)rnd(), (unsigned)(rnd() & 1 ? 256 : rr(0, 256)), NULL, 0 }, q = o;
        q.fr = f2;
        /* the three passes one after the other */
        for (int k = 0; k <= c.core; k++) {
            ref_brush(k ? rk : r, &ja2, &jb2);
            brush(k, k ? rk : r, &ja, &jb);
            if (ja != ja2 || jb != jb2) { puts("brush: range differs"); return 1; }
            for (int j = ja; j <= jb; j++) {
                int32_t lo = g_br[k][j].lo, hi = g_br[k][j].hi;
                if (g_blo[j] < g_bhi[j] ? g_blo[j] != lo || g_bhi[j] != hi : lo < hi) { puts("brush: differs"); return 1; }
            }
            if (k) { c.ka = ja; c.kb = jb; q.col = c.cocol; }
            else {
                c.ja = ja; c.jb = jb;
                if (G) ref_halo(ja, jb, c.ymin, c.ymax, G, c.A, &q);
                out_t h = q;
                h.ph = p2; h.gain = 120;
                ref_cover(ja, jb, c.ymin, c.ymax, &h);
            }
            ref_cover(ja, jb, c.ymin, c.ymax, &q);
        }
        paint(&c, &o);
        for (int i = 0; i < W * H; i++)
            if (f1[i] != f2[i]) { printf("paint: run %d differs at %d, %d\n", it, i % W, i / W); return 1; }
        o.ph = p1; o.gain = 120; c.core = 0;
        paint(&c, &o);
        if (memcmp(p1, p2, sizeof p1) || memcmp(f1, f2, sizeof f1)) { printf("paint (phosphor): run %d differs\n", it); return 1; }
        for (int i = 0; i < MAXH + 2; i++) if (g_acc[i]) { printf("paint: run %d leaves a sum at row %d\n", it, i); return 1; }
    }
    printf("traces: 6000 random ones: spans at most %ld/256 of a pixel apart (%ld columns), "
           "brush and paint the same\n", worst, cols);
    (void)off;

    if (strcmp(only, "layer") && alone_test(&seg)) return 1;
    if (strcmp(only, "traces") && (after_test(f1, f2) || layer_test(samples, &seg, f1, f2))) return 1;
    if (!strcmp(only, "layer")) return 0;

    /* a trace of 4000 samples, width 1.5, glow, core */
    g_sub = 4; g_ns = W * 4;
    for (int i = 0; i < 4000; i++) samples[i] = (int16_t)(abs(i % 1000 - 500) / 5);
    map_t m = { .base = 2 << 16, .step = (int64_t)W * 4 * 65536 / 4000, .ybase = 200 * 256, .ystep = 512, .i1 = 3999, .ymax = H - 1 };
    double t[2];
    for (int v = 0; v < 2; v++) {
        double t0 = ms();
        for (int k = 0; k < 400; k++) {
            out_t o = { f1, W, 0xfe40, 256, NULL, 0 };
            spans_reset();
            if (v) {
                paint_t c = { .ymax = H - 1, .G = 5, .A = 130, .core = 1, .cocol = 0xffff };
                spans_vectors(&seg, &m);
                brush(0, 192, &c.ja, &c.jb); brush(1, 77, &c.ka, &c.kb);
                paint(&c, &o);
                continue;
            }
            int ja, jb;
            spans_vectors_slow(samples, &m);
            ref_brush(192, &ja, &jb); ref_halo(ja, jb, 0, H - 1, 5, 130, &o); ref_cover(ja, jb, 0, H - 1, &o);
            ref_brush(77, &ja, &jb); o.col = 0xffff; ref_cover(ja, jb, 0, H - 1, &o);
        }
        t[v] = (ms() - t0) / 400;
    }
    /* a smoothed trace: the codes with their rests (1/64) are the same line as
     * the fine values on a scale 64 times as fine */
    {
        static int16_t fine[4000];
        static int8_t rest[4000];
        int diff = 0, cols2 = 0;
        for (int it = 0; it < 300; it++) {
            int n = rr(40, 4000);
            int v = 0;
            for (int i = 0; i < n; i++) {
                v += rr(-90, 90);
                if (v > 6000 || v < -6000) v /= 2;
                fine[i] = (int16_t)v;
                samples[i] = (int16_t)((v + 32) >> 6);
                rest[i] = (int8_t)(v - samples[i] * 64);
            }
            g_sub = it & 1 ? 4 : 2; g_ns = W * g_sub;
            map_t a = { 0, (int64_t)g_ns * 65536 / n, 200 * 256, 64 * rr(2, 14), 0, n - 1, 0, H - 1 }, b = a;
            b.ystep = a.ystep / 64;
            spans_reset(); g_rests = NULL; spans_vectors_slow(fine, &b);
            for (int j = 0; j < NSMAX; j++) { lo2[j] = g_ln[j].lo; hi2[j] = g_ln[j].hi; }
            spans_reset(); g_rests = rest; spans_vectors(&seg, &a); g_rests = NULL;
            for (int j = 0; j < g_ns; j++) {
                if (lo2[j] > hi2[j] && g_ln[j].lo > g_ln[j].hi) continue;
                cols2++;
                if (labs((long)lo2[j] - g_ln[j].lo) > 2 || labs((long)hi2[j] - g_ln[j].hi) > 2) diff++;
            }
        }
        printf("smoothed traces: %d columns, %d differ\n", cols2, diff);
        if (diff || cols2 < 100000) return 1;
    }
    printf("one channel's trace: plain %.0f us, now %.0f us (%.1f times as fast)\n", t[0] * 1e3, t[1] * 1e3, t[0] / t[1]);
    return 0;
}
