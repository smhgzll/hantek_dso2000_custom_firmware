/* pwave.c - nograb.so: dsomod's trace renderer.
 *
 * phoenix gives libanolis each channel's samples just before it draws a
 * frame (anolis_wave_plot_set_wave_data: a list of segments of int16
 * samples, in "dots" of the channel's dot space) and then calls
 * anolis_wave_plot_waves(), which draws them on the plot's frame
 * (plot + 0xac, RGB565) as 1-pixel steps. This hook lets libanolis do all
 * of that into a scratch frame, so everything it works out on the way stays
 * exactly as it was, and then draws the same samples on the real frame
 * itself: anti-aliased, with the theme's line width and glow, and with an
 * intensity-graded persistence that follows the real acquisitions. Where
 * the drawing itself leaves nothing behind, only the working out is done.
 *
 * Only the look changes. The samples, their place in time (x) and their
 * value (y) are libanolis's own, mapped with libanolis's own numbers
 * (segment start and span, dot space centre and scale). Between two samples
 * the renderer draws a straight line, as libanolis does: nothing is
 * smoothed, interpolated (no sin x/x) or invented, so no edge, overshoot or
 * ringing appears that the samples do not have. (Smoothing, when it is on, is
 * done before, on the samples themselves: psmooth.c.)
 *
 * It draws only what it understands: YT mode, segments without a draw
 * callback, no extra display-type parameters. Anything else (XY mode, a
 * channel drawn by a callback, a libanolis it does not know) is left to
 * libanolis's own drawing, unchanged, for that frame. docs/UI_ARCHITECTURE.md
 * has the layout of the structures; docs/GRAPHICS_BENCHMARKS.md the costs.
 */
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <time.h>
#include <unistd.h>
#include <sys/syscall.h>
#include "theme.h"
#include "pcover.h"

#define HIDDEN __attribute__((visibility("hidden")))
void *phook_real_fn(const char *lib, const char *name) HIDDEN;
uint32_t phook_fb(uint32_t rgb) HIDDEN;
void theme_wave_params(wave_params_t *p) HIDDEN;
/* pspec.c: the spectrum mode's tap of the samples (0: not linked) */
void pspec_waves(void *plot) __attribute__((weak)) HIDDEN;

/* libanolis 20250418: the wave plot */
#define P_MODE      0x000       /* int: 0 YT, 1 XY */
#define P_DS_DEF    0x008       /* the default dot space (inline) */
#define P_W         0x09c
#define P_H         0x0a0
#define P_PIX       0x0ac       /* uint16_t *: the frame */
#define P_DISP      0x0c8       /* int: display type (Display > Type) */
#define DISP_DOTS   0
#define DISP_VECTORS 1
#define P_CALC      0x0d0       /* what it works out from a segment before drawing it ... */
#define P_CALC_N    0x038       /* ... bytes */
#define P_DISP_X    0x10c       /* void *: extra display-type parameters */
#define P_CUR       0x148       /* int: the channel being drawn */
#define P_WD        0x14c       /* void *[9]: wave data of each channel */
#define P_DS        0x170       /* void *[9]: dot space of each channel */
#define P_PERSIST   0x264       /* int: 0 off, 1 timed, 2 infinite */
#define P_PERSIST_T 0x268       /* int: persistence time, ms */
#define P_DOT_CB    0x69a28     /* a callback asked about each dot (scan and roll) */
#define P_ORDER_ON  0x69a30     /* int: draw the channels in P_ORDER's order */
#define P_ORDER     0x69a34     /* uint8_t[9] */
#define P_COLOR     0x69a3d     /* uint8_t[9][4]: B G R, already at the intensity */
/* wave data (phoenix's) and its segments (libanolis's list) */
#define WD_FIRST    0x48        /* first segment */
#define WD_COUNT    0x50        /* segments */
#define WD_FN       0x54        /* a draw callback instead of samples */
#define SG_DATA     0x04        /* int16_t * */
#define SG_N        0x08        /* int */
#define SG_START    0x10        /* double: first sample at the left edge */
#define SG_SPAN     0x18        /* double: samples across the dot space */
#define SG_DISP     0x20        /* double[2]: the range on the display */
#define SG_POS      0x30        /* double: its place on the display */
#define SG_NEXT     0x48
/* dot space: int cx, cy; double xscale, yscale (pixels a dot); int y0, y1,
 * dot0, dot1, x0, x1 */
#define DS_CY       0x04
#define DS_YS       0x10
#define DS_Y0       0x18
#define DS_Y1       0x1c
#define DS_X0       0x28
#define DS_X1       0x2c

#define NCH   9
#define MAXW  1024
#define MAXH  600
#define SUBMAX 4
#define NSMAX (MAXW * SUBMAX)
#define EMPTY_LO 0x7fffffff
#define EMPTY_HI (-0x7fffffff)

/* ------------------------------------------------------------ helpers */
static long long now_us(void)
{
    struct timespec t;
    if (syscall(SYS_clock_gettime, CLOCK_MONOTONIC, &t)) return 0;
    return (long long)t.tv_sec * 1000000LL + t.tv_nsec / 1000;
}

static inline uint16_t mix565(uint16_t a, uint16_t b, unsigned t)   /* t 0..256 */
{
    if (t >= 256) return b;
    uint32_t ra = a >> 11, ga = a >> 5 & 63, ba = a & 31;
    uint32_t rb = b >> 11, gb = b >> 5 & 63, bb = b & 31;
    uint32_t r = ra + (((int)(rb - ra) * (int)t) >> 8);
    uint32_t g = ga + (((int)(gb - ga) * (int)t) >> 8);
    uint32_t bl = ba + (((int)(bb - ba) * (int)t) >> 8);
    return (uint16_t)(r << 11 | g << 5 | bl);
}

/* mix565 with many pixels and one colour b: its channels apart (red << 16 |
 * blue, green), so that two multiplies a pixel are enough for a fixed t.
 * The same values as mix565, bit for bit */
static inline uint32_t rb565(uint16_t c) { return (uint32_t)(c >> 11) << 16 | (c & 31); }
static inline uint32_t g565(uint16_t c) { return c >> 5 & 63; }
/* brb, bg: the colour's channels times t; it = 256 - t */
static inline uint16_t mix_pre(uint16_t a, uint32_t brb, uint32_t bg, unsigned it)
{
    uint32_t rb = (rb565(a) * it + brb) >> 8, g = (g565(a) * it + bg) >> 8;
    return (uint16_t)((rb >> 16 & 31) << 11 | g << 5 | (rb & 31));
}

static inline uint16_t lighten565(uint16_t c, unsigned t)            /* towards white */
{
    return mix565(c, 0xffff, t);
}

static unsigned isqrt(unsigned v)
{
    unsigned r = 0, b = 1u << 30;
    while (b > v) b >>= 2;
    while (b) {
        if (v >= r + b) { v -= r + b; r = (r >> 1) + b; } else r >>= 1;
        b >>= 2;
    }
    return r;
}

static double rd_double(const void *p) { double d; memcpy(&d, p, sizeof d); return d; }
static int rd_int(const void *p, int off) { int v; memcpy(&v, (const char *)p + off, sizeof v); return v; }
static void *rd_ptr(const void *p, int off) { void *v; memcpy(&v, (const char *)p + off, sizeof v); return v; }

/* ------------------------------------------------------------ spans */
/* one channel's trace as, for each sub-column (1/SUB of a pixel), the
 * lowest and highest y (pixels * 256) of the line through its samples */
#define KMAX (SUBMAX * 16)                      /* the widest brush, sub-columns */
static int32_t g_lo_[NSMAX + 2 * KMAX], g_hi_[NSMAX + 2 * KMAX];
static int32_t *const g_lo = g_lo_ + KMAX, *const g_hi = g_hi_ + KMAX;     /* the line;
                                                * KMAX empty columns at each side */
static int32_t g_blo[NSMAX], g_bhi[NSMAX];     /* the line drawn with a brush */
static int g_ns, g_sub, g_jmin, g_jmax;

static inline void upd(int j, int32_t a, int32_t b)
{
    if (a > b) { int32_t t = a; a = b; b = t; }
    if (a < g_lo[j]) g_lo[j] = a;
    if (b > g_hi[j]) g_hi[j] = b;
    if (j < g_jmin) g_jmin = j;
    if (j > g_jmax) g_jmax = j;
}

/* a straight line between two samples (x in sub-columns * 65536) */
static void line_fill(int64_t xa, int32_t ya, int64_t xb, int32_t yb)
{
    int64_t ja = xa >> 16, jb = xb >> 16;
    if (jb < 0 || ja >= g_ns) return;
    if (ja == jb) { upd((int)ja, ya, yb); return; }
    int64_t dx = xb - xa;                            /* > 0 */
    /* y change per sub-column, * 65536 */
    int64_t slope = ((int64_t)(yb - ya) << 32) / dx;
    int j0 = ja < 0 ? 0 : (int)ja, j1 = jb >= g_ns ? g_ns - 1 : (int)jb;
    int32_t yl = j0 == ja ? ya : ya + (int32_t)((((int64_t)j0 << 16) - xa) * slope >> 32);
    for (int j = j0; j <= j1; j++) {
        int32_t yr = j == jb ? yb : ya + (int32_t)(((((int64_t)j + 1) << 16) - xa) * slope >> 32);
        upd(j, yl, yr);
        yl = yr;
    }
}

typedef struct {
    int64_t base, step;       /* x of sample i = base + i * step (sub-columns * 65536) */
    int32_t ybase, ystep;     /* y of value v = ybase - v * ystep (pixels * 256) */
    int i0, i1;               /* the samples that can be seen */
    int ymin, ymax;           /* rows of the dot space */
} map_t;

/* libanolis's mapping of one segment: sample i at x = x0 + (i - start) *
 * (x1 - x0 + 1) / span, value v at the 2-pixel band below cy - v * yscale */
static int seg_map(const void *seg, const void *ds, int w, int h, map_t *m)
{
    int n = rd_int(seg, SG_N);
    const int16_t *d = rd_ptr(seg, SG_DATA);
    if (!d || n < 1 || n > 4 * 1024 * 1024) return -1;
    double start = rd_double((const char *)seg + SG_START), span = rd_double((const char *)seg + SG_SPAN);
    int x0 = rd_int(ds, DS_X0), x1 = rd_int(ds, DS_X1);
    int y0 = rd_int(ds, DS_Y0), y1 = rd_int(ds, DS_Y1), cy = rd_int(ds, DS_CY);
    double ys = rd_double((const char *)ds + DS_YS);
    if (!(span > 0.01) || !(span < 1e9) || x0 < 0 || x1 >= w || x1 < x0 || y0 < 0 || y1 >= h || y1 < y0) return -1;
    if (!(ys > 0.05) || !(ys < 64)) return -1;
    double step = (double)(x1 - x0 + 1) * g_sub / span;          /* sub-columns a sample */
    m->step = (int64_t)(step * 65536.0);
    if (m->step <= 0) return -1;
    /* + half a pixel: libanolis fills the whole column a sample falls in,
     * so the sample shows at the column's centre */
    m->base = ((int64_t)x0 * g_sub << 16) - (int64_t)(start * step * 65536.0) + ((int64_t)g_sub << 15);
    m->ystep = (int32_t)(ys * 256.0);
    m->ybase = cy * 256 + m->ystep / 2;
    m->ymin = y0; m->ymax = y1;
    /* the samples from one before the left edge to one after the right */
    double a = start - 1.0, b = start + span + 1.0;
    m->i0 = a < 0 ? 0 : a > n - 1 ? n - 1 : (int)a;
    m->i1 = b < 0 ? 0 : b > n - 1 ? n - 1 : (int)b;
    (void)x1;
    return 0;
}

static void spans_reset(void)
{
    for (int j = -KMAX; j < g_ns + KMAX; j++) g_lo[j] = EMPTY_LO;
    for (int j = -KMAX; j < g_ns + KMAX; j++) g_hi[j] = EMPTY_HI;
    g_jmin = g_ns; g_jmax = -1;
}

/* a smoothed channel's points are finer than their codes: the rest of
 * each, 1/64 code (psmooth.c), or NULL */
const int8_t *psmooth_rest(const int16_t *d, int i0, int i1) HIDDEN;

/* any numbers: 64 bits and a division for each sample */
static void spans_vectors_slow(const int16_t *d, const map_t *m)
{
    int64_t xp = m->base + (int64_t)m->i0 * m->step;
    int32_t yp = m->ybase - d[m->i0] * m->ystep;
    if (m->i0 == m->i1) { line_fill(xp, yp, xp, yp); return; }
    for (int i = m->i0 + 1; i <= m->i1; i++) {
        int64_t x = xp + m->step;
        int32_t y = m->ybase - d[i] * m->ystep;
        line_fill(xp, yp, x, y);
        xp = x; yp = y;
    }
}

static inline void flush(int j, int32_t lo, int32_t hi)
{
    if ((unsigned)j >= (unsigned)g_ns) return;
    if (lo < g_lo[j]) g_lo[j] = lo;
    if (hi > g_hi[j]) g_hi[j] = hi;
}

/* the same line with the usual numbers: the samples are equally far apart, so
 * one division gives 1 / step for all of them, and each sub-column's lowest
 * and highest y stay in registers until the line leaves it */
static inline __attribute__((always_inline)) void spans_core(const int16_t *d, const int8_t *f, const map_t *m)
{
    int64_t xa = m->base + (int64_t)m->i0 * m->step, xb = m->base + (int64_t)m->i1 * m->step;
    if (m->i0 >= m->i1 || xa < -(1 << 30) || xb > (1 << 30) || m->step > (1 << 26) ||
        m->ystep > 8191 || m->ystep < -8191) {
        spans_vectors_slow(d, m);
        return;
    }
    const int32_t step = (int32_t)m->step, ybase = m->ybase, ystep = m->ystep;
    /* inv / 2^(sh + 31) = 1 / step, with 31 to 32 significant bits */
    int sh = 31 - __builtin_clz((unsigned)step);
    uint32_t inv = (uint32_t)((((uint64_t)1 << (32 + sh)) - 1) / (unsigned)step);
    const uint32_t tcol = step >= 65536 ? (uint32_t)((uint64_t)65536 * inv >> (sh + 1)) : 0;
    int32_t x = (int32_t)xa, yp = ybase - d[m->i0] * ystep - (f ? f[m->i0] * ystep >> 6 : 0), lo = yp, hi = yp;
    int j = x >> 16, jfirst = j;
    const int16_t *p = d + m->i0 + 1, *pe = d + m->i1;
    if (f) f += m->i0 + 1;
    for (; p <= pe; p++) {
        int32_t y = ybase - *p * ystep;
        if (f) y -= *f++ * ystep >> 6;
        int32_t xn = x + step;
        int jn = xn >> 16;
        if (jn != j) {
            /* the line enters the next sub-columns: its y there. tt = the part
             * of the way from the last sample, * 2^31 */
            int32_t dy2 = (y - yp) * 2;
            uint32_t tt = (uint32_t)((uint64_t)(uint32_t)(((j + 1) << 16) - x) * inv >> (sh + 1));
            for (;;) {
                int32_t yc = yp + (int32_t)((int64_t)dy2 * (int32_t)tt >> 32);
                if (yc < lo) lo = yc;
                if (yc > hi) hi = yc;
                flush(j, lo, hi);
                lo = hi = yc;
                if (++j == jn) break;
                tt += tcol;
            }
        }
        if (y < lo) lo = y;
        if (y > hi) hi = y;
        x = xn; yp = y;
    }
    flush(j, lo, hi);
    if (j < 0 || jfirst >= g_ns) return;
    if (jfirst < 0) jfirst = 0;
    if (j >= g_ns) j = g_ns - 1;
    if (jfirst < g_jmin) g_jmin = jfirst;
    if (j > g_jmax) g_jmax = j;
}

/* (two copies of the loop: the usual one has no test for the rests in it) */
static void spans_vectors(const void *seg, const map_t *m)
{
    const int16_t *d = rd_ptr(seg, SG_DATA);
    const int8_t *f = psmooth_rest(d, m->i0, m->i1);
    if (f) spans_core(d, f, m); else spans_core(d, NULL, m);
}

/* ------------------------------------------------------------ brush */
/* the line drawn with a round brush of radius r (pixels * 256): a
 * sub-column's span grows by the brush's height at each horizontal distance */
static int g_ext[KMAX + 1], g_next = -1, g_ext_r = -1, g_ext_sub = -1;

static void brush_table(int r)
{
    if (r == g_ext_r && g_sub == g_ext_sub) return;
    int k = r * g_sub / 256;
    if (k > KMAX) k = KMAX;
    for (int i = 0; i <= k; i++) {
        int dx = i * 256 / g_sub;
        int v = r * r - dx * dx;
        g_ext[i] = v > 0 ? (int)isqrt((unsigned)v) : 0;
    }
    g_next = k; g_ext_r = r; g_ext_sub = g_sub;
}

static void brush(int r, int *ja, int *jb)
{
    brush_table(r);
    int K = g_next;
    int a = g_jmin - K, b = g_jmax + K;
    if (a < 0) a = 0;
    if (b > g_ns - 1) b = g_ns - 1;
    /* a column without the line holds EMPTY_LO and EMPTY_HI: no limit for the
     * others, and lo > hi when there is none near */
    const int e0 = g_ext[0];
    for (int j = a; j <= b; j++) {
        const int32_t *pl = g_lo + j, *ph = g_hi + j;
        int32_t lo = pl[0] - e0, hi = ph[0] + e0;
        for (int k = 1; k <= K; k++) {
            int e = g_ext[k];
            int32_t l = pl[k] < pl[-k] ? pl[k] : pl[-k], h = ph[k] > ph[-k] ? ph[k] : ph[-k];
            if (l - e < lo) lo = l - e;
            if (h + e > hi) hi = h + e;
        }
        g_blo[j] = lo; g_bhi[j] = hi;
    }
    *ja = a; *jb = b;
}

/* ------------------------------------------------------------ coverage */
/* the brushed spans of sub-columns ja..jb -> coverage of each pixel (box
 * filter: the part of the pixel's area under the line), then out(x, y, a)
 * with a = 0..256 */
static uint16_t g_acc[MAXH];

typedef struct {
    uint16_t *fr; int w;
    uint16_t col; unsigned alpha;    /* 0..256 */
    uint8_t *ph; unsigned gain;      /* phosphor: add hits there instead */
} out_t;

static void cover(int ja, int jb, int ymin, int ymax, const out_t *o)
{
    int sh = g_sub == 4 ? 2 : g_sub == 2 ? 1 : 0;
    int32_t top = ymin * 256, bot = (ymax + 1) * 256;
    const int xa = ja / g_sub, xb = jb / g_sub, w = o->w;
    const unsigned alpha = o->alpha;
    const uint16_t ink = o->col;
    const uint32_t irb = rb565(ink), ig = g565(ink);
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
            if (ra == rb) { g_acc[ra] += (uint16_t)(hi - lo); continue; }
            g_acc[ra] += (uint16_t)(((ra + 1) << 8) - lo);
            for (int r = ra + 1; r < rb; r++) g_acc[r] += 256;
            g_acc[rb] += (uint16_t)(hi - (rb << 8));
        }
        if (rmin > rmax) continue;
        if (o->ph) {
            uint8_t *p = o->ph + rmin * w + x;
            for (int r = rmin; r <= rmax; r++, p += w) {
                unsigned a = g_acc[r] >> sh;
                g_acc[r] = 0;
                unsigned v = *p + (a * o->gain >> 8);
                *p = (uint8_t)(v > 255 ? 255 : v);
            }
            continue;
        }
        uint16_t *p = o->fr + rmin * w + x;
        for (int r = rmin; r <= rmax; r++, p += w) {
            unsigned a = (g_acc[r] >> sh) * alpha >> 8;
            g_acc[r] = 0;
            if (a >= 256) *p = ink;
            else if (a) *p = mix_pre(*p, irb * a, ig * a, 256 - a);
        }
    }
}

/* the glow: each pixel column's span of the brushed line (whole rows),
 * grown by d pixels in every direction (the nearest columns' spans, d
 * columns away at most, also d rows up and down) for d = 1..G; the rows
 * each step adds get alpha a(d), falling with d. One pass, each row once. */
static int16_t g_clo[MAXW], g_chi[MAXW];

static __attribute__((noinline)) void halo(int ja, int jb, int ymin, int ymax, int G, unsigned A, const out_t *o)
{
    int xa = ja / g_sub, xb = jb / g_sub, w = o->w;
    if (G > 12) G = 12;
    struct { uint32_t rb, g; unsigned it; } al[13];
    for (int d = 1; d <= G; d++) {
        unsigned q = (unsigned)(G + 1 - d) * 256 / (unsigned)(G + 1);        /* 1 .. 0 */
        unsigned a = A * (q * q >> 8) >> 8;
        if (a > 256) a = 256;
        al[d].rb = rb565(o->col) * a; al[d].g = g565(o->col) * a; al[d].it = 256 - a;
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
        g_clo[x] = (int16_t)(lo >> 8);
        g_chi[x] = (int16_t)((hi - 1) >> 8);
    }
    int x0 = xa - G < 0 ? 0 : xa - G, x1 = xb + G >= w ? w - 1 : xb + G;
    uint16_t *const fr = o->fr;
    for (int x = x0; x <= x1; x++) {
        int mlo = 32767, mhi = -32767;
        if (x >= xa && x <= xb) { mlo = g_clo[x]; mhi = g_chi[x]; }
        int pl = mlo, ph = mhi;                     /* rows done so far */
        for (int d = 1; d <= G; d++) {
            int l = x - d, r = x + d;
            if (l >= xa && l <= xb) { if (g_clo[l] < mlo) mlo = g_clo[l]; if (g_chi[l] > mhi) mhi = g_chi[l]; }
            if (r >= xa && r <= xb) { if (g_clo[r] < mlo) mlo = g_clo[r]; if (g_chi[r] > mhi) mhi = g_chi[r]; }
            if (mlo > mhi) continue;
            int L = mlo - d, H = mhi + d;
            int ya, yb, yc, yd;                     /* new rows: ya..yb and yc..yd */
            if (pl > ph) { ya = L; yb = H; yc = 1; yd = 0; }
            else { ya = L; yb = pl - 1; yc = ph + 1; yd = H; }
            if (ya < ymin) ya = ymin;
            if (yb > ymax) yb = ymax;
            if (yc < ymin) yc = ymin;
            if (yd > ymax) yd = ymax;
            pl = L; ph = H;
            const unsigned it = al[d].it;
            if (it == 256) continue;                /* too faint to see */
            const uint32_t brb = al[d].rb, bg = al[d].g;
            uint16_t *p = fr + ya * w + x;
            for (int n = yb - ya; n >= 0; n--, p += w) *p = mix_pre(*p, brb, bg, it);
            p = fr + yc * w + x;
            for (int n = yd - yc; n >= 0; n--, p += w) *p = mix_pre(*p, brb, bg, it);
        }
    }
}

/* sample points: each sample its own anti-aliased disc of radius r
 * (pixels * 256), centred where libanolis puts the sample; used for
 * Display > Type = Dots, and on vectors when samples are far apart */
static uint16_t g_disc[1024];
static int g_disc_r = -1;

static void disc_table(int r)
{
    if (r == g_disc_r) return;
    /* coverage by squared distance (pixels * 256)^2 >> 10: 1 inside r - 0.5,
     * 0 outside r + 0.5 */
    for (int i = 0; i < 1024; i++) {
        int d = (int)isqrt((unsigned)i << 10);
        int c = r + 128 - d;
        g_disc[i] = (uint16_t)(c < 0 ? 0 : c > 256 ? 256 : c);
    }
    g_disc_r = r;
}

static void dots(const void *seg, const map_t *m, int r, const out_t *o)
{
    disc_table(r);
    const int16_t *d = rd_ptr(seg, SG_DATA);
    const int8_t *f = psmooth_rest(d, m->i0, m->i1);
    int R = (r + 128) / 256 + 1;
    for (int i = m->i0; i <= m->i1; i++) {
        /* centre in pixels * 256 */
        int64_t xs = m->base + (int64_t)i * m->step;      /* sub-columns * 65536 */
        int32_t cx = (int32_t)(xs * 256 / g_sub >> 16);
        int32_t cy = m->ybase - d[i] * m->ystep - (f ? f[i] * m->ystep >> 6 : 0);
        int px = cx >> 8, py = cy >> 8;
        for (int y = py - R; y <= py + R; y++) {
            if (y < m->ymin || y > m->ymax) continue;
            int dy = (y * 256 + 128) - cy;
            for (int x = px - R; x <= px + R; x++) {
                if (x < 0 || x >= o->w) continue;
                int dx = (x * 256 + 128) - cx;
                unsigned dd = (unsigned)(dx * dx + dy * dy) >> 10;
                if (dd >= 1024) continue;
                unsigned a = g_disc[dd];
                if (!a) continue;
                if (o->ph) {
                    uint8_t *p = o->ph + y * o->w + x;
                    unsigned v = *p + (a * o->gain >> 8);
                    *p = (uint8_t)(v > 255 ? 255 : v);
                } else {
                    uint16_t *p = o->fr + y * o->w + x;
                    *p = mix565(*p, o->col, a * o->alpha >> 8);
                }
            }
        }
    }
}

/* ------------------------------------------------------------ phosphor */
typedef struct {
    void *plot;
    int w, h;
    uint8_t *ph[NCH];        /* intensity 0..255 of each pixel */
    uint32_t hash[NCH];      /* the last samples it took */
    long long t_hit[NCH];    /* when (us) */
    int on[NCH];
} pstate_t;
static pstate_t g_ps[4];

static pstate_t *pstate(void *plot, int w, int h)
{
    pstate_t *free_one = NULL;
    for (int i = 0; i < 4; i++) {
        if (g_ps[i].plot == plot) {
            if (g_ps[i].w == w && g_ps[i].h == h) return &g_ps[i];
            for (int c = 0; c < NCH; c++) { free(g_ps[i].ph[c]); g_ps[i].ph[c] = NULL; }
            g_ps[i].w = w; g_ps[i].h = h;
            return &g_ps[i];
        }
        if (!g_ps[i].plot && !free_one) free_one = &g_ps[i];
    }
    if (!free_one) return NULL;
    memset(free_one, 0, sizeof *free_one);
    free_one->plot = plot; free_one->w = w; free_one->h = h;
    return free_one;
}

static void phosphor_clear(pstate_t *s)
{
    for (int c = 0; c < NCH; c++) {
        if (s->ph[c]) memset(s->ph[c], 0, (size_t)s->w * s->h);
        s->hash[c] = 0;
        s->t_hit[c] = 0;
    }
}

static uint32_t samples_hash(void *wd)
{
    uint32_t h = 2166136261u;
    int k = 0;
    for (const char *sg = rd_ptr(wd, WD_FIRST); sg && k < 16; sg = rd_ptr(sg, SG_NEXT), k++) {
        const uint32_t *d = rd_ptr(sg, SG_DATA);
        int n = rd_int(sg, SG_N) / 2;
        if (!d || n <= 0 || n > 2 * 1024 * 1024) continue;
        for (int i = 0; i < n; i += 3) h = (h ^ d[i]) * 16777619u;
        h ^= (uint32_t)n;
    }
    return h;
}

/* fade every pixel by dt of tau (both ms) */
static void phosphor_decay(uint8_t *ph, int n, long dt_ms, long tau_ms)
{
    if (tau_ms <= 0) return;                           /* infinite */
    long f = dt_ms >= tau_ms ? 0 : 256 - dt_ms * 256 / tau_ms;   /* keep f/256 */
    unsigned sub = f >= 256 ? 0 : 1;
    uint32_t *w = (uint32_t *)ph;
    for (int q = 0; q < n / 4; q++) {
        if (!w[q]) continue;
        uint8_t *p = ph + 4 * q;
        for (int i = 0; i < 4; i++) {
            unsigned v = p[i];
            if (!v) continue;
            unsigned nv = v * (unsigned)f >> 8;
            if (nv + sub > v) nv = v > sub ? v - sub : 0;
            p[i] = (uint8_t)nv;
        }
    }
}

static uint16_t g_lut[PL_N][256];
static uint16_t g_lut_chan[NCH][256];
static uint16_t g_lut_chan_col[NCH];
static int g_lut_ok;

static uint16_t rgb565(uint32_t c) { return (uint16_t)((c >> 8 & 0xf800) | (c >> 5 & 0x07e0) | (c >> 3 & 0x001f)); }

/* intensity grades, as the panel shows them (phook_fb puts them in the
 * framebuffer's order): thermal blue .. white, rainbow violet .. red */
static void build_luts(void)
{
    static const uint32_t TH[] = { 0x1040ff, 0x00e0ff, 0x20ff40, 0xffff20, 0xff3010, 0xffffff };
    static const uint32_t RB[] = { 0x8020ff, 0x2050ff, 0x00d0ff, 0x20ff60, 0xffef20, 0xff2020 };
    for (int p = 1; p < PL_N; p++) {
        const uint32_t *k = p == PL_RAINBOW ? RB : TH;
        for (int i = 0; i < 256; i++) {
            int seg = i * 5 / 256, f = i * 5 % 256;
            uint32_t a = k[seg], b = k[seg + 1], o = 0;
            for (int s = 0; s < 24; s += 8) {
                int ca = a >> s & 255, cb = b >> s & 255;
                o |= (uint32_t)(ca + ((cb - ca) * f >> 8)) << s;
            }
            g_lut[p][i] = rgb565(phook_fb(o));
        }
    }
    g_lut_ok = 1;
}

/* a channel's colour by grade: dim and saturated when rare, its own colour,
 * then lighter when hit often */
static const uint16_t *chan_lut(int c, uint16_t col)
{
    if (g_lut_chan_col[c] == col && g_lut_chan[c][255]) return g_lut_chan[c];
    for (int i = 0; i < 256; i++)
        g_lut_chan[c][i] = i < 200 ? col : lighten565(col, (unsigned)(i - 200) * 3);
    g_lut_chan[c][0] = col;
    g_lut_chan_col[c] = col;
    return g_lut_chan[c];
}

static void phosphor_draw(uint16_t *fr, const uint8_t *ph, int n, const uint16_t *lut)
{
    const uint32_t *w = (const uint32_t *)ph;
    for (int q = 0; q < n / 4; q++) {
        if (!w[q]) continue;
        for (int i = 4 * q; i < 4 * q + 4; i++) {
            unsigned v = ph[i];
            if (!v) continue;
            /* alpha rises fast: a pixel hit once is clearly there */
            unsigned a = v >= 96 ? 256 : 64 + v * 2;
            fr[i] = mix565(fr[i], lut[v], a);
        }
    }
}

/* ------------------------------------------------------------ stats */
static struct { long long frames, eng_sum, eng_max, stock_sum, stock_max, last, t0; int fallback, disp; char why[48]; } ST;

static void stats(long long t)
{
    if (!ST.t0) ST.t0 = t;
    if (t - ST.last < 5000000) return;
    char b[320];
    long long fps10 = ST.frames && t > ST.t0 ? ST.frames * 10000000LL / (t - ST.t0) : 0;
    int n = snprintf(b, sizeof b,
        "frames=%lld fps=%lld.%lld engine_avg_us=%lld engine_max_us=%lld stock_avg_us=%lld stock_max_us=%lld "
        "fallback_frames=%d disp=%d last_fallback=%s\n",
        ST.frames, fps10 / 10, fps10 % 10, ST.frames ? ST.eng_sum / ST.frames : 0, ST.eng_max,
        ST.frames ? ST.stock_sum / ST.frames : 0, ST.stock_max, ST.fallback, ST.disp, ST.why[0] ? ST.why : "-");
    int fd = syscall(SYS_open, WAVE_STATS ".tmp", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd >= 0) {
        syscall(SYS_write, fd, b, n);
        syscall(SYS_close, fd);
        syscall(SYS_rename, WAVE_STATS ".tmp", WAVE_STATS);
    }
    ST.last = t; ST.t0 = t;
    ST.frames = ST.eng_sum = ST.eng_max = ST.stock_sum = ST.stock_max = 0;
    ST.fallback = 0;
}

static int fallback(const char *why)
{
    ST.fallback++;
    snprintf(ST.why, sizeof ST.why, "%s", why);
    return 0;
}

/* ------------------------------------------------------------ the hook */
static int g_drew;                  /* the last frame was ours */
HIDDEN int wave_engine_drew(void) { return g_drew; }

/* can we draw this frame? */
static int understood(const uint8_t *pb)
{
    if (rd_int(pb, P_MODE) != 0) return fallback("xy");
    if (rd_ptr(pb, P_DISP_X)) return fallback("disp-param");
    int w = rd_int(pb, P_W), h = rd_int(pb, P_H);
    if (w < 64 || h < 32 || w > MAXW || h > MAXH || !rd_ptr(pb, P_PIX)) return fallback("size");
    for (int c = 0; c < NCH; c++) {
        const uint8_t *wd = rd_ptr(pb, P_WD + 4 * c);
        if (wd && rd_ptr(wd, WD_FN)) return fallback("callback");
    }
    return 1;
}

static void draw_channel(const uint8_t *pb, int c, const wave_params_t *wp, pstate_t *ps, long long t)
{
    void *wd = rd_ptr(pb, P_WD + 4 * c);
    if (!wd || !rd_ptr(wd, WD_FIRST)) {
        if (ps && ps->ph[c] && ps->on[c]) { memset(ps->ph[c], 0, (size_t)ps->w * ps->h); ps->hash[c] = 0; }
        return;
    }
    const void *ds = rd_ptr(pb, P_DS + 4 * c);
    if (!ds) ds = pb + P_DS_DEF;
    int w = rd_int(pb, P_W), h = rd_int(pb, P_H);
    uint16_t *fr = rd_ptr(pb, P_PIX);
    const uint8_t *cb = pb + P_COLOR + 4 * c;
    uint16_t col = (uint16_t)((cb[2] >> 3) << 11 | (cb[1] >> 2) << 5 | cb[0] >> 3);

    /* the line through all of the channel's segments (Dots: no line) */
    int dotmode = rd_int(pb, P_DISP) == DISP_DOTS;
    spans_reset();
    int ymin = h, ymax = -1, k = 0, nm = 0;
    map_t ms[16];
    const char *sgs[16];
    for (const char *sg = rd_ptr(wd, WD_FIRST); sg && k < 16; sg = rd_ptr(sg, SG_NEXT), k++) {
        map_t *m = &ms[nm];
        if (seg_map(sg, ds, w, h, m)) continue;
        sgs[nm++] = sg;
        if (!dotmode) spans_vectors(sg, m);
        if (m->ymin < ymin) ymin = m->ymin;
        if (m->ymax > ymax) ymax = m->ymax;
    }
    if (!nm || ymax < ymin || (!dotmode && g_jmax < g_jmin)) return;

    int r = wp->width_q8 / 2;
    if (r < 96) r = 96;
    int ja, jb;
    out_t o = { fr, w, col, 256, NULL, 0 };

    /* persistence: phoenix's own (Display > Persist) or the phosphor look */
    int persist = rd_int(pb, P_PERSIST);
    if (ps && (persist || wp->style == WV_PHOSPHOR)) {
        int n = w * h;
        if (!ps->ph[c] && !(ps->ph[c] = calloc((size_t)n, 1))) return;
        ps->on[c] = 1;
        long tau = persist == 2 ? 0 : persist == 1 ? rd_int(pb, P_PERSIST_T) : wp->decay_ms;
        if (persist == 1 && tau <= 0) tau = 1000;
        uint32_t hs = samples_hash(wd);
        if (hs != ps->hash[c]) {                    /* a new acquisition */
            long dt = ps->t_hit[c] ? (long)((t - ps->t_hit[c]) / 1000) : 0;
            phosphor_decay(ps->ph[c], n, dt, tau);
            o.ph = ps->ph[c];
            o.gain = 120;
            if (dotmode) for (int i = 0; i < nm; i++) dots(sgs[i], &ms[i], r, &o);
            else { brush(r, &ja, &jb); cover(ja, jb, ymin, ymax, &o); }
            ps->hash[c] = hs;
            ps->t_hit[c] = t;
        }
        if (!g_lut_ok) build_luts();
        const uint16_t *lut = wp->palette == PL_MONO ? chan_lut(c, col) : g_lut[wp->palette];
        phosphor_draw(fr, ps->ph[c], n, lut);
        return;
    }
    if (ps && ps->ph[c] && ps->on[c]) { free(ps->ph[c]); ps->ph[c] = NULL; ps->on[c] = 0; ps->hash[c] = 0; }

    if (dotmode) {
        for (int i = 0; i < nm; i++) dots(sgs[i], &ms[i], r + 32, &o);
        return;
    }
    /* the line with its brush; the glow (a halo that fades with the
     * distance from it) under it, then the line itself */
    brush(r, &ja, &jb);
    if (wp->style == WV_GLOW || wp->style == WV_SOFT) {
        int g = wp->glow;
        int G = wp->style == WV_SOFT ? 2 : 2 + g * (wp->perf == PF_PERFORMANCE ? 3 : wp->perf == PF_BALANCED ? 5 : 7) / 100;
        unsigned A = wp->style == WV_SOFT ? 80 : (unsigned)(40 + g * 150 / 100);
        halo(ja, jb, ymin, ymax, G, A, &o);
    }
    o.alpha = 256;
    cover(ja, jb, ymin, ymax, &o);
    /* a hot core on the glow look */
    if (wp->style == WV_GLOW && wp->perf != PF_PERFORMANCE && r >= 160) {
        brush(r * 2 / 5, &ja, &jb);
        o.col = lighten565(col, 120);
        cover(ja, jb, ymin, ymax, &o);
        o.col = col;
    }
    /* the samples themselves, once they are 8 pixels apart or more */
    for (int i = 0; i < nm; i++)
        if (ms[i].step >= (int64_t)8 * g_sub << 16) dots(sgs[i], &ms[i], r + 200, &o);
}

/* libanolis's own drawing costs about as much as ours, and on the scratch
 * frame nobody sees it. When it leaves nothing behind but what it works out
 * before it draws each segment (P_CALC, P_CUR), do only that part, with the
 * function libanolis exports for it. Not with persistence (it keeps the last
 * frames) nor with a dot callback, unless the traces are covered (anyway):
 * then nothing is drawn at all. The inputs of the arithmetic and their
 * order are wave_plot_draw_chn_segments's. 0: it has to draw. */
typedef void (*calc_t)(void *out, const void *ds, const void *pos, const void *disp, const void *start);
static int stock_calc(uint8_t *pb, const uint8_t *order, int anyway)
{
    static calc_t calc;
    static int looked;
    if (!looked) { looked = 1; calc = (calc_t)phook_real_fn("libanolis", "anolis_wave_plot_cal_yt_wave_disp_param"); }
    if (!calc || (!anyway && (rd_int(pb, P_PERSIST) != 0 || rd_ptr(pb, P_DOT_CB)))) return 0;
    for (int k = 0; k < NCH; k++) {
        int c = order[k], n;
        if (c >= NCH) return 0;
        const char *wd = rd_ptr(pb, P_WD + 4 * c);
        if (!wd) continue;
        memcpy(pb + P_CUR, &c, sizeof c);
        const void *ds = rd_ptr(pb, P_DS + 4 * c);
        if (!ds) ds = pb + P_DS_DEF;
        n = rd_int(wd, WD_COUNT);
        for (const char *sg = rd_ptr(wd, WD_FIRST); sg && n > 0; sg = rd_ptr(sg, SG_NEXT), n--)
            if (rd_ptr(sg, SG_DATA)) calc(pb + P_CALC, ds, sg + SG_POS, sg + SG_DISP, sg + SG_START);
    }
    return 1;
}

/* Trigger > Edge > Align Independent, with no points between the samples (palign.c): the
 * channel that is not the source is drawn from its own crossing. Its segments start that many
 * samples later for this drawing, libanolis's working out and ours alike; their samples are not
 * touched, and the start is put back afterwards */
int palign_view(int ch, const int16_t *d, int n, double start, double span, double *move, int *valid) HIDDEN;
static struct { char *sg; double was; int n; } g_moved[16];
static int g_nmoved;

static void view_move(uint8_t *pb)
{
    g_nmoved = 0;
    if (rd_int(pb, P_MODE) != 0) return;
    for (int c = 0; c < 2; c++) {
        const char *wd = rd_ptr(pb, P_WD + 4 * c);
        if (!wd || rd_ptr(wd, WD_FN)) continue;
        int k = rd_int(wd, WD_COUNT);
        for (char *sg = rd_ptr(wd, WD_FIRST); sg && k > 0 && g_nmoved < 16; sg = rd_ptr(sg, SG_NEXT), k--) {
            const int16_t *d = rd_ptr(sg, SG_DATA);
            double start = rd_double(sg + SG_START), mv;
            int n = rd_int(sg, SG_N), valid;
            if (!d || !palign_view(c, d, n, start, rd_double(sg + SG_SPAN), &mv, &valid)) continue;
            g_moved[g_nmoved].sg = sg;
            g_moved[g_nmoved].n = n;
            g_moved[g_nmoved++].was = start;
            start += mv;
            memcpy(sg + SG_START, &start, sizeof start);
            if (valid < n) memcpy(sg + SG_N, &valid, sizeof valid);   /* (not the empty rest of the buffer) */
        }
    }
}

static void view_back(void)
{
    for (int i = 0; i < g_nmoved; i++) {
        memcpy(g_moved[i].sg + SG_START, &g_moved[i].was, sizeof g_moved[i].was);
        memcpy(g_moved[i].sg + SG_N, &g_moved[i].n, sizeof g_moved[i].n);
    }
    g_nmoved = 0;
}

typedef int (*waves_t)(void *);
static int waves(void *plot);
int anolis_wave_plot_waves(void *plot)
{
    if (plot) view_move(plot);
    int r = waves(plot);
    view_back();
    return r;
}

static int waves(void *plot)
{
    static waves_t real;
    static uint16_t *scratch;
    static int scratch_n;
    if (!real) real = (waves_t)phook_real_fn("libanolis", "anolis_wave_plot_waves");
    if (!real) return -1;
    if (pspec_waves) pspec_waves(plot);       /* the spectrum mode's tap, while the samples are attached */
    uint8_t *pb = plot;
    g_drew = 0;
    if (plot && pcover(plot) && understood(pb)) {   /* (pcover.c) nobody would see them */
        uint8_t o[NCH];
        if (rd_int(pb, P_ORDER_ON)) memcpy(o, pb + P_ORDER, NCH);
        else for (int c = 0; c < NCH; c++) o[c] = (uint8_t)c;
        stock_calc(pb, o, 1);
        g_drew = 1;
        return 0;
    }
    wave_params_t wp;
    theme_wave_params(&wp);
    if (!plot || !wp.engine) return real(plot);
    if (!understood(pb)) { stats(now_us()); return real(plot); }

    int w = rd_int(pb, P_W), h = rd_int(pb, P_H), ret = 0;
    uint8_t order[NCH];
    if (rd_int(pb, P_ORDER_ON)) memcpy(order, pb + P_ORDER, NCH);
    else for (int c = 0; c < NCH; c++) order[c] = (uint8_t)c;
    long long t0 = now_us();
#ifdef WAVE_CHECK
    /* a test build: both ways, compared (docs/GRAPHICS_BENCHMARKS.md) */
    static int same, differ;
    uint8_t mine[P_CALC_N];
    int mycur = -1, did = stock_calc(pb, order, 0);
    if (did) { memcpy(mine, pb + P_CALC, P_CALC_N); mycur = rd_int(pb, P_CUR); memset(pb + P_CALC, 0x55, P_CALC_N); }
    if (1) {
#else
    if (!stock_calc(pb, order, 0)) {
#endif
        /* libanolis draws its own traces where nobody sees them */
        if (scratch_n < w * h) {
            free(scratch);
            scratch = malloc((size_t)w * h * 2);
            scratch_n = scratch ? w * h : 0;
            if (!scratch) return real(plot);
        }
        uint16_t *fr = rd_ptr(pb, P_PIX);
        memcpy(pb + P_PIX, &scratch, sizeof scratch);
        ret = real(plot);
        memcpy(pb + P_PIX, &fr, sizeof fr);
    }
#ifdef WAVE_CHECK
    if (did) {
        uint8_t *q = pb + P_CALC;
        int ok = mycur == rd_int(pb, P_CUR);
        for (int i = 0; i < P_CALC_N; i++)          /* 0x55: it did not write that one */
            if (q[i] != mine[i] && !(q[i] == 0x55 && q[i & ~3] == 0x55)) ok = 0;
        if (ok) same++; else differ++;
    }
    snprintf(ST.why, sizeof ST.why, "same:%d,differ:%d,drawn:%d", same, differ, !did);
#endif
    long long t1 = now_us();

    g_sub = wp.perf == PF_PERFORMANCE ? 2 : 4;
    g_ns = w * g_sub;
    pstate_t *ps = pstate(plot, w, h);
    for (int k = 0; k < NCH; k++)
        if (order[k] < NCH) draw_channel(pb, order[k], &wp, ps, t0);
    g_drew = 1;

    long long t2 = now_us();
    ST.frames++;
    ST.stock_sum += t1 - t0; if (t1 - t0 > ST.stock_max) ST.stock_max = t1 - t0;
    ST.eng_sum += t2 - t1; if (t2 - t1 > ST.eng_max) ST.eng_max = t2 - t1;
    ST.disp = rd_int(pb, P_DISP);
    stats(t2);
    return ret;
}

/* phoenix clears the persistence (new settings, Clear Persist): ours too */
typedef int (*preset_t)(void *);
int anolis_wave_plot_persist_reset(void *plot)
{
    static preset_t real;
    if (!real) real = (preset_t)phook_real_fn("libanolis", "anolis_wave_plot_persist_reset");
    for (int i = 0; i < 4; i++) if (g_ps[i].plot == plot) phosphor_clear(&g_ps[i]);
    return real ? real(plot) : 0;
}
