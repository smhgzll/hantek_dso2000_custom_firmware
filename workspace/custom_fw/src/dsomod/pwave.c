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
#include "pcopy.h"
#include "phwl.h"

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
#define MATH  8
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
typedef struct { int32_t lo, hi; } span_t;
static span_t g_ln_[NSMAX + 2 * KMAX];
static span_t *const g_ln = g_ln_ + KMAX;      /* the line; KMAX empty columns at each side */
static span_t g_br[2][NSMAX] __attribute__((aligned(32)));     /* the line drawn with a brush: [0] the line, [1] its core */
static int g_ns, g_sub, g_jmin, g_jmax;
static int g_used0 = 0, g_used1 = NSMAX - 1;   /* the columns of g_ln that may hold something */

static inline void upd(int j, int32_t a, int32_t b)
{
    if (a > b) { int32_t t = a; a = b; b = t; }
    if (a < g_ln[j].lo) g_ln[j].lo = a;
    if (b > g_ln[j].hi) g_ln[j].hi = b;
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

static void spans_empty(int a, int b) { for (; a <= b; a++) { g_ln[a].lo = EMPTY_LO; g_ln[a].hi = EMPTY_HI; } }

static void spans_reset(void)
{
    static int sides;
    if (!sides) { sides = 1; spans_empty(-KMAX, NSMAX + KMAX - 1); }
    spans_empty(g_used0, g_used1);
    g_used0 = 0; g_used1 = g_ns - 1;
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

static inline __attribute__((always_inline)) void flush(int j, int32_t lo, int32_t hi, int ns, int alone)
{
    if ((unsigned)j >= (unsigned)ns) return;
    if (alone || lo < g_ln[j].lo) g_ln[j].lo = lo;
    if (alone || hi > g_ln[j].hi) g_ln[j].hi = hi;
}

/* the same line with the usual numbers: the samples are equally far apart, so
 * one division gives 1 / step for all of them, and each sub-column's lowest
 * and highest y stay in registers until the line leaves it. alone: the only
 * segment, so each sub-column is written once, whatever it held */
static inline __attribute__((always_inline)) void spans_core(const int16_t *d, const int8_t *f, const map_t *m, const int alone)
{
    int64_t xa = m->base + (int64_t)m->i0 * m->step, xb = m->base + (int64_t)m->i1 * m->step;
    if (m->i0 >= m->i1 || xa < -(1 << 30) || xb > (1 << 30) || m->step > (1 << 26) ||
        m->ystep > 8191 || m->ystep < -8191) {
        if (alone) spans_reset();
        spans_vectors_slow(d, m);
        return;
    }
    const int32_t step = (int32_t)m->step, ybase = m->ybase, ystep = m->ystep;
    const int ns = g_ns;
    /* inv / 2^(sh + 31) = 1 / step, with 31 to 32 significant bits */
    int sh = 31 - __builtin_clz((unsigned)step);
    uint32_t inv = (uint32_t)((((uint64_t)1 << (32 + sh)) - 1) / (unsigned)step);
    const uint32_t tcol = step >= 65536 ? (uint32_t)((uint64_t)65536 * inv >> (sh + 1)) : 0;
    int32_t x = (int32_t)xa, yp = ybase - d[m->i0] * ystep - (f ? f[m->i0] * ystep >> 6 : 0), lo = yp, hi = yp;
    int j = x >> 16, jfirst = j;
    const int16_t *p = d + m->i0 + 1, *pe = d + m->i1;
    if (f) f += m->i0 + 1;
    for (; p <= pe; p++) {
        int32_t y = f ? ybase - *p * ystep - (*f++ * ystep >> 6) : ybase - *p * ystep;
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
                flush(j, lo, hi, ns, alone);
                lo = hi = yc;
                if (++j == jn) break;
                tt += tcol;
            }
        }
        if (y < lo) lo = y;
        if (y > hi) hi = y;
        x = xn; yp = y;
    }
    flush(j, lo, hi, ns, alone);
    if (j < 0 || jfirst >= ns) { if (alone) spans_reset(); return; }
    if (jfirst < 0) jfirst = 0;
    if (j >= ns) j = ns - 1;
    if (alone) {                                /* what the last trace left beside it */
        spans_empty(g_used0, g_used1 < jfirst - 1 ? g_used1 : jfirst - 1);
        spans_empty(g_used0 > j + 1 ? g_used0 : j + 1, g_used1);
        g_used0 = g_jmin = jfirst; g_used1 = g_jmax = j;
        return;
    }
    if (jfirst < g_jmin) g_jmin = jfirst;
    if (j > g_jmax) g_jmax = j;
}

/* (copies of the loop: the usual ones have no test for the rests in it) */
static void spans_vectors(const void *seg, const map_t *m)
{
    const int16_t *d = rd_ptr(seg, SG_DATA);
    const int8_t *f = psmooth_rest(d, m->i0, m->i1);
    if (f) spans_core(d, f, m, 0); else spans_core(d, NULL, m, 0);
}

/* a channel with one segment: no spans_reset() before it */
static void spans_alone(const void *seg, const map_t *m)
{
    const int16_t *d = rd_ptr(seg, SG_DATA);
    const int8_t *f = psmooth_rest(d, m->i0, m->i1);
    if (g_used1 >= g_ns) spans_reset();         /* (the picture was wider) */
    if (f) spans_core(d, f, m, 1); else spans_core(d, NULL, m, 1);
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

/* each pixel column's rows: c0..c1 have something of the line (c0 > c1: none;
 * off the screen too), f0..f1-1 all of it */
#define GMAX  12
#define FAR   16000
#define SOLID 40        /* fewer whole rows than this: filling them apart costs more than it saves */
#define CPAD (2 * GMAX)     /* (the glow goes G columns on, and looks G further) */
static int16_t g_c0_[MAXW + 2 * CPAD], g_c1_[MAXW + 2 * CPAD];
static int16_t *const g_c0 = g_c0_ + CPAD, *const g_c1 = g_c1_ + CPAD;
static int16_t g_f0[MAXW], g_f1[MAXW];

static inline void col_full(int set, int x, int *f0, int *f1)
{
    const span_t *b = g_br[set] + x * g_sub, *const e = b + g_sub;
    int32_t l1 = EMPTY_HI, h0 = EMPTY_LO;
    for (; b < e; b++) {
        if (b->lo > l1) l1 = b->lo;
        if (b->hi < h0) h0 = b->hi;
    }
    if (l1 >= h0) { *f0 = MAXH; *f1 = 0; return; }
    *f0 = l1 < 0 ? 0 : l1 > MAXH * 256 ? MAXH : (l1 + 255) >> 8;
    *f1 = h0 < 0 ? 0 : h0 > MAXH * 256 ? MAXH : h0 >> 8;
}

/* K = g_next, sub = g_sub: numbers the compiler knows, for the usual ones */
static inline __attribute__((always_inline)) void brush_core(int set, int xa, int xb, const int K, const int sub)
{
    int E[KMAX + 1];
    for (int k = 0; k <= K; k++) E[k] = g_ext[k];
    const span_t *l = g_ln + xa * sub;
    span_t *o = g_br[set] + xa * sub;
    for (int x = xa; x <= xb; x++) {
        int32_t lmin = EMPTY_LO, hmax = EMPTY_HI;
        for (int i = 0; i < sub; i++, l++, o++) {
            /* a column without the line holds EMPTY_LO and EMPTY_HI: no limit for the
             * others, and lo > hi when there is none near */
            int32_t lo = l->lo - E[0], hi = l->hi + E[0];
#pragma GCC unroll 8
            for (int k = 1; k <= K; k++) {
                const int e = E[k];
                int32_t a = l[k].lo, b = l[k].hi, c = l[-k].lo, d = l[-k].hi;
                if (c < a) a = c;
                if (d > b) b = d;
                if (a - e < lo) lo = a - e;
                if (b + e > hi) hi = b + e;
            }
            o->lo = lo; o->hi = hi;
            if (lo < hi) { if (lo < lmin) lmin = lo; if (hi > hmax) hmax = hi; }
        }
        if (set) continue;
        if (lmin >= hmax) { g_c0[x] = 32767; g_c1[x] = -32767; g_f0[x] = MAXH; g_f1[x] = 0; continue; }
        /* (a sample far off the screen: no row number of 16 bits) */
        int r0 = lmin >> 8, r1 = (hmax - 1) >> 8, f0 = MAXH, f1 = 0;
        g_c0[x] = (int16_t)(r0 < -FAR ? -FAR : r0 > FAR ? FAR : r0);
        g_c1[x] = (int16_t)(r1 < -FAR ? -FAR : r1 > FAR ? FAR : r1);
        if (hmax - lmin >= SOLID * 256) col_full(0, x, &f0, &f1);
        g_f0[x] = (int16_t)f0; g_f1[x] = (int16_t)f1;
    }
}

/* The brushed line in g_br[set], sub-columns *ja..*jb, and the rest of their
 * pixels' (empty); for set 0 each pixel column's rows as well. */
static void brush(int set, int r, int *ja, int *jb)
{
    brush_table(r);
    const int K = g_next;
    int a = g_jmin - K, b = g_jmax + K;
    if (a < 0) a = 0;
    if (b > g_ns - 1) b = g_ns - 1;
    const int xa = a / g_sub, xb = b / g_sub;
    if (g_sub == 4 && K == 4) brush_core(set, xa, xb, 4, 4);
    else if (g_sub == 4 && K == 3) brush_core(set, xa, xb, 3, 4);
    else if (g_sub == 4 && K == 2) brush_core(set, xa, xb, 2, 4);
    else if (g_sub == 4 && K == 1) brush_core(set, xa, xb, 1, 4);
    else brush_core(set, xa, xb, K, g_sub);
    *ja = a; *jb = b;
}

/* ------------------------------------------------------------ painting */
/* The frame is slow memory with rows of 1600 bytes: a column drawn from top
 * to bottom touches another cache line at every pixel, and a pixel written
 * without having been read is a memory access of its own (the ARM926 brings
 * a line into the cache when it is read only). So a trace is painted in
 * blocks of 16 pixel columns, a cache line wide, and in tiles of so few rows
 * that the cache holds them, the glow, the line and its hot core one after
 * the other in each; the rows that are under the line in all 16 columns are
 * filled a cache line at a time. */
#define BLK   16
#define TILE  128

typedef struct {
    uint16_t *fr; int w;
    uint16_t col; unsigned alpha;    /* 0..256 */
    uint8_t *ph; unsigned gain;      /* phosphor: add hits there instead */
} out_t;

/* The coverage of a column's rows (box filter: the part of the pixel's area
 * under the line, 0..256 for each sub-column). A row where a sub-column's span
 * begins or ends holds, in the low half, what it covers of that row more or
 * less than of the rows above, and in the high half the change from there on.
 * A tall column has long runs of rows with nothing. */
static int32_t g_acc[MAXH + 2];
#define ACC_PART(w) ((int)(int16_t)(w))
#define ACC_ON(w)   ((int)((w) - ACC_PART(w)) >> 16)

/* rows p0..p1-1 of pixel column x under the brushed line in g_br[set], from
 * row *r0 to *r1; *end: the first row where one ends. 0: none */
static inline __attribute__((always_inline)) int cover_acc(int set, int x, int p0, int p1, int *r0, int *r1, int *end)
{
    const int32_t top = p0 * 256, bot = p1 * 256;
    int rmin = MAXH, rmax = -1, first = MAXH;
    const span_t *b = g_br[set] + x * g_sub, *const e = b + g_sub;
    for (; b < e; b++) {
        int32_t lo = b->lo, hi = b->hi;
        if (lo < top) lo = top;
        if (hi > bot) hi = bot;
        if (lo >= hi) continue;
        hi--;
        const int ra = lo >> 8, rb = hi >> 8;
        if (ra < rmin) rmin = ra;
        if (rb > rmax) rmax = rb;
        if (rb < first) first = rb;
        g_acc[ra] += (256 << 16) + 256 - (lo & 255);
        g_acc[rb] += (hi & 255) - 255 - (256 << 16);
    }
    *r0 = rmin; *r1 = rmax; *end = first;
    return rmin <= rmax;
}

static void cover_col(int set, int x, int p0, int p1, const out_t *o)
{
    const int sh = g_sub == 4 ? 2 : g_sub == 2 ? 1 : 0, w = o->w;
    int rmin, rmax, end;
    if (!cover_acc(set, x, p0, p1, &rmin, &rmax, &end)) return;
    int32_t *q = g_acc + rmin, *const qe = g_acc + rmax + 1;
    int on = 0, again = 0;                      /* again: the row after a change has another sum */
    if (o->ph) {
        uint8_t *p = o->ph + rmin * w + x;
        unsigned add = 0;
        for (; q < qe; q++, p += w) {
            int32_t d = *q;
            if (d | again) {
                *q = 0;
                add = (unsigned)((on + ACC_PART(d)) >> sh) * o->gain >> 8;
                on += ACC_ON(d); again = d != 0;
            }
            unsigned v = *p + add;
            *p = (uint8_t)(v > 255 ? 255 : v);
        }
        return;
    }
    const uint32_t irb = rb565(o->col), ig = g565(o->col), alpha = o->alpha;
    uint32_t brb = 0, bg = 0, seen = ~0u, now = 0;      /* the last pixel mixed: the next is often the same */
    unsigned it = 256;
    uint16_t *p = o->fr + rmin * w + x;
    for (; q < qe; q++, p += w) {
        int32_t d = *q;
        if (d | again) {
            *q = 0;
            unsigned a = (unsigned)((on + ACC_PART(d)) >> sh) * alpha >> 8;
            on += ACC_ON(d); again = d != 0;
            brb = irb * a; bg = ig * a; it = 256 - a;
            seen = ~0u;
        }
        uint32_t v = *p;
        if (v != seen) { seen = v; now = mix_pre((uint16_t)v, brb, bg, it); }
        *p = (uint16_t)now;
    }
}

/* the glow: each pixel column's span of the brushed line (whole rows),
 * grown by d pixels in every direction (the nearest columns' spans, d
 * columns away at most, also d rows up and down) for d = 1..G; the rows
 * each step adds get alpha a(d), falling with d. */
typedef struct { uint32_t rb, g; unsigned it; uint32_t seen, now; } glow_t;    /* .., the last pixel mixed */
typedef struct { int16_t l[GMAX + 1], h[GMAX + 1]; } ring_t;    /* rows l[d]..h[d] at step d */

/* rings() for G = 2 and a column that has something of the line, as most have */
static inline __attribute__((always_inline)) void rings2(int x, int ymin, int ymax, ring_t *g)
{
    const int16_t *const c0 = g_c0 + x, *const c1 = g_c1 + x;
    int lo = c0[0], hi = c1[0], a = c0[-1], b = c0[1], c = c1[-1], d = c1[1];
    g->l[0] = (int16_t)lo; g->h[0] = (int16_t)hi;
    if (a < lo) lo = a;
    if (b < lo) lo = b;
    if (c > hi) hi = c;
    if (d > hi) hi = d;
    int l = lo - 1, h = hi + 1;
    if (l < ymin) l = ymin;
    if (h > ymax) h = ymax;
    g->l[1] = (int16_t)l; g->h[1] = (int16_t)h;
    a = c0[-2]; b = c0[2]; c = c1[-2]; d = c1[2];
    if (a < lo) lo = a;
    if (b < lo) lo = b;
    if (c > hi) hi = c;
    if (d > hi) hi = d;
    l = lo - 2; h = hi + 2;
    if (l < ymin) l = ymin;
    if (h > ymax) h = ymax;
    g->l[2] = (int16_t)l; g->h[2] = (int16_t)h;
}

static void rings(int x, int G, int ymin, int ymax, ring_t *g)
{
    if (G == 2 && g_c0[x] <= g_c1[x]) { rings2(x, ymin, ymax, g); return; }
    int lo = g_c0[x], hi = g_c1[x], some = lo <= hi;
    g->l[0] = (int16_t)(some ? lo : 0); g->h[0] = (int16_t)(some ? hi : -1);
    for (int d = 1; d <= G; d++) {
        int a = g_c0[x - d], b = g_c0[x + d];
        if (a < lo) lo = a;
        if (b < lo) lo = b;
        a = g_c1[x - d]; b = g_c1[x + d];
        if (a > hi) hi = a;
        if (b > hi) hi = b;
        if (lo > hi) { g->l[d] = 0; g->h[d] = -1; continue; }
        int l = lo - d, h = hi + d;
        if (l < ymin) l = ymin;
        if (h > ymax) h = ymax;
        /* the first ring of a column that the line itself does not touch */
        if (!some) { for (int k = 0; k < d; k++) { g->l[k] = (int16_t)l; g->h[k] = (int16_t)(l - 1); } some = 1; }
        g->l[d] = (int16_t)l; g->h[d] = (int16_t)h;
    }
}

/* n pixels at p, dw apart, one step's colour over them */
static inline __attribute__((always_inline)) uint16_t *glow_run(uint16_t *p, int n, int dw, glow_t *k)
{
    uint32_t seen = k->seen, now = k->now;
    for (; n > 0; n--) {
        uint32_t v = *p;
        if (v != seen) { seen = v; now = mix_pre((uint16_t)v, k->rb, k->g, k->it); }
        *p = (uint16_t)now;
        p += dw;
    }
    k->seen = seen; k->now = now;
    return p;
}

/* rows t..e-1 of a pixel column's glow */
static void glow_col(uint16_t *col, int w, const ring_t *g, int G, glow_t *al, int t, int e)
{
    int y = (g->l[0] < e ? g->l[0] : e) - 1;        /* above the line, going up */
    if (y >= t) {
        uint16_t *p = col + y * w;
        for (int d = 1; d <= G && y >= t; d++) {
            int l = g->l[d] > t ? g->l[d] : t;
            if (y < l) continue;
            p = glow_run(p, y - l + 1, -w, &al[d]);
            y = l - 1;
        }
    }
    y = g->h[0] + 1 > t ? g->h[0] + 1 : t;          /* and under it, going down */
    if (y < e) {
        uint16_t *p = col + y * w;
        for (int d = 1; d <= G && y < e; d++) {
            int h = g->h[d] < e ? g->h[d] : e - 1;
            if (y > h) continue;
            p = glow_run(p, h - y + 1, w, &al[d]);
            y = h + 1;
        }
    }
}

/* n rows of 16 pixels at p (a cache line's start) in one colour */
static void fill16(uint16_t *p, int n, int w, uint16_t ink)
{
    if (n <= 0) return;
    const uint32_t v = (uint32_t)ink << 16 | ink;
#ifdef __arm__
    __asm__ volatile(
        "mov r2, %3\n mov r3, r2\n mov r4, r2\n mov r5, r2\n mov r6, r2\n mov r7, r2\n mov r8, r2\n mov r9, r2\n"
        "1: stmia %0, {r2-r9}\n add %0, %0, %2\n subs %1, %1, #1\n bne 1b\n"
        : "+r"(p), "+r"(n) : "r"(w * 2), "r"(v)
        : "r2", "r3", "r4", "r5", "r6", "r7", "r8", "r9", "cc", "memory");
#else
    for (; n; n--, p += w) for (int i = 0; i < BLK; i++) p[i] = (uint16_t)v;
#endif
}

/* what to paint: the line in g_br[0] (sub-columns ja..jb) in o->col, over a
 * glow of G steps (0: none) that starts at alpha A, and on it, if core, the
 * line in g_br[1] (ka..kb) in cocol */
typedef struct { int ja, jb, ymin, ymax, G; unsigned A; int core, ka, kb; uint16_t cocol; } paint_t;

static void paint(const paint_t *c, const out_t *o)
{
    const int w = o->w, xa = c->ja / g_sub, xb = c->jb / g_sub, end = c->ymax + 1;
    const int cxa = c->ka / g_sub, cxb = c->kb / g_sub;
    int G = o->ph ? 0 : c->G > GMAX ? GMAX : c->G;
    glow_t al[GMAX + 1];
    for (int d = 1; d <= G; d++) {
        unsigned q = (unsigned)(G + 1 - d) * 256 / (unsigned)(G + 1);        /* 1 .. 0 */
        unsigned a = c->A * (q * q >> 8) >> 8;
        if (a > 256) a = 256;
        al[d].rb = rb565(o->col) * a; al[d].g = g565(o->col) * a; al[d].it = 256 - a; al[d].seen = ~0u; al[d].now = 0;
    }
    out_t oc = *o;
    oc.col = c->cocol;

    for (int x = xa - CPAD; x < xa; x++) { if (x >= -CPAD) { g_c0[x] = 32767; g_c1[x] = -32767; } }
    for (int x = xb + 1; x <= xb + CPAD; x++) { if (x < MAXW + CPAD) { g_c0[x] = 32767; g_c1[x] = -32767; } }
    while (G && al[G].it == 256) G--;               /* too faint to see */

    const int x0 = xa - G < 0 ? 0 : xa - G, x1 = xb + G >= w ? w - 1 : xb + G;
    const int whole = !o->ph && o->alpha >= 256 && !(w & 1);
    ring_t ring[BLK];
    for (int x = x0, e; x <= x1; x = e + 1) {
        e = x + BLK - 1 - (int)((uintptr_t)(o->fr + x) / 2 % BLK);          /* to the cache line's end */
        if (e > x1) e = x1;
        /* the block's rows r0..r1-1; s0..s1-1: all under the line; k0..k1-1:
         * all under its core */
        int r0 = MAXH, r1 = 0, s0 = whole && e - x == BLK - 1 && x >= xa && e <= xb ? 0 : MAXH, s1 = MAXH, k0, k1;
        for (int i = x; i <= e; i++) {
            int l = g_c0[i], h = g_c1[i];
            if (G) { ring_t *g = &ring[i - x]; rings(i, G, c->ymin, c->ymax, g); l = g->l[G]; h = g->h[G]; }
            if (l <= h) { if (l < r0) r0 = l; if (h >= r1) r1 = h + 1; }
            if (s0 < s1) { if (g_f0[i] > s0) s0 = g_f0[i]; if (g_f1[i] < s1) s1 = g_f1[i]; }
        }
        if (r0 < c->ymin) r0 = c->ymin;
        if (r1 > end) r1 = end;
        if (r0 >= r1) continue;
        if (!o->ph) pcopy_mark(x, r0, e - x + 1, r1 - r0);
        if (s0 < r0) s0 = r0;
        if (s1 > r1) s1 = r1;
        if (s1 - s0 < SOLID) s0 = s1 = r1;
        k0 = k1 = s1;
        if (c->core && s0 < s1 && x >= cxa && e <= cxb) {
            int a = s0, b = s1;
            for (int i = x; i <= e && a < b; i++) {
                int f0, f1;
                col_full(1, i, &f0, &f1);
                if (f0 > a) a = f0;
                if (f1 < b) b = f1;
            }
            if (b - a >= SOLID) { k0 = a; k1 = b; }
        }
        for (int t = r0, u; t < r1; t = u) {
            if (t == k0 && k0 < k1) { fill16(o->fr + k0 * w + x, k1 - k0, w, c->cocol); u = k1; continue; }
            int in = t >= s0 && t < s1;             /* the line's whole rows */
            u = t < s0 ? s0 : t < k0 ? k0 : t < s1 ? s1 : r1;
            if (u - t > TILE) u = t + TILE;
            if (in) fill16(o->fr + t * w + x, u - t, w, o->col);
            for (int i = x; i <= e; i++) {
                if (!in) {
                    if (G) glow_col(o->fr + i, w, &ring[i - x], G, al, t, u);
                    if (g_c0[i] < u && g_c1[i] >= t) cover_col(0, i, t, u, o);
                    else continue;
                }
                if (c->core && i >= cxa && i <= cxb) cover_col(1, i, t, u, &oc);
            }
        }
    }
}

/* ------------------------------------------------------------ painting into the layer */
/* The same shapes as paint(), for a picture of the display engine's layer
 * (phwl.c): a pixel is one byte, how much of the channel's colour it has
 * (hwl_lut_t), and nothing of what lies under it is needed. The picture's
 * memory is not cached, so the block's rows are made in a piece that is, and
 * go out four words at a time. prev: the tiles where another channel has been
 * in this frame; only there the picture is read.
 *
 * Of a block's rows only a tenth of the pixels has something of the line, so
 * no step may cost anything for the others: the columns put entries of the
 * palette into the piece at once, and its rows go out as they are. Where
 * another channel may lie the piece holds hwl_lut_t's numbers instead, and
 * tile_out() makes the entries (over() needs both). */
typedef struct { hwl_pic_t *pic; const uint64_t *prev; const uint8_t *to, *from; } lay_t;
static uint32_t g_tile[MAXH][BLK / 4];         /* (the lines use TILE rows of it) */

/* a piece's bytes: what is written for one of hwl_lut_t's numbers, and back */
typedef struct { const uint8_t *to, *from; } code_t;
static uint8_t g_same_code[256];                /* 0 .. 255: the numbers themselves */

static inline __attribute__((always_inline)) uint8_t *tile_run(uint8_t *p, int n, int dw, uint8_t v)
{
    for (; n >= 4; n -= 4, p += 4 * dw) { p[0] = v; p[dw] = v; p[2 * dw] = v; p[3 * dw] = v; }
    for (; n > 0; n--, p += dw) *p = v;
    return p;
}

/* as glow_col, rows t..e-1, col: row t in the piece */
static inline __attribute__((always_inline)) void tile_glow(uint8_t *col, const ring_t *g, int G, const uint8_t *al, int t, int e)
{
    int y = (g->l[0] < e ? g->l[0] : e) - 1;
    for (int d = 1; d <= G && y >= t; d++) {
        int l = g->l[d] > t ? g->l[d] : t;
        if (y < l) continue;
        tile_run(col + (l - t) * BLK, y - l + 1, BLK, al[d]);
        y = l - 1;
    }
    y = g->h[0] + 1 > t ? g->h[0] + 1 : t;
    for (int d = 1; d <= G && y < e; d++) {
        int h = g->h[d] < e ? g->h[d] : e - 1;
        if (y > h) continue;
        tile_run(col + (y - t) * BLK, h - y + 1, BLK, al[d]);
        y = h + 1;
    }
}

/* the line itself (the glow leaves its rows empty) */
static inline __attribute__((always_inline)) void tile_line(int x, int t, int e, const uint8_t *to)
{
    const int sh = g_sub == 4 ? 3 : g_sub == 2 ? 2 : 1, full = 256 * g_sub;     /* (a sum's 256ths, halved) */
    int r0, r1, end, on = 0;
    if (!cover_acc(0, x, t, e, &r0, &r1, &end)) return;
    uint8_t *p = (uint8_t *)g_tile[r0 - t] + x % BLK, v = 0;
    for (int y = r0; y <= r1; ) {
        const int32_t d = g_acc[y];
        if (!d) { *p = v; p += BLK; y++; continue; }
        g_acc[y] = 0;
        *p = to[(on + ACC_PART(d)) >> sh]; p += BLK; y++;
        on += ACC_ON(d);
        v = to[on >> sh];
        if (on == full && end > y) { p = tile_run(p, end - y, BLK, v); y = end; }   /* all of the pixels, until the first one ends */
    }
}

/* its core, over it */
static void tile_core(int x, int t, int e, const code_t *k)
{
    const int sh = g_sub == 4 ? 2 : g_sub == 2 ? 1 : 0;
    int r0, r1, end, on = 0;
    if (!cover_acc(1, x, t, e, &r0, &r1, &end)) return;
    uint8_t *p = (uint8_t *)g_tile[r0 - t] + x % BLK;
    const uint8_t hot = k->to[255];
    for (int y = r0; y <= r1; y++, p += BLK) {
        const int32_t d = g_acc[y];
        unsigned a = (unsigned)on;
        if (d) { g_acc[y] = 0; a = (unsigned)(on + ACC_PART(d)); on += ACC_ON(d); }
        a >>= sh;
        if (a >= 256) *p = hot;
        else if (a) {
            /* a pixel is either less transparent or on its way to the core's
             * colour: what is nearer to both at once */
            unsigned was = k->from[*p], bare = (128u - (was > 128 ? 128 : was)) * (256 - a) >> 8;    /* what still shows through, of 128 */
            *p = k->to[bare * 5 < a ? 128 + (a * 127 >> 8) : 128 - bare];
        }
    }
}

/* What is there already, of another channel (o), and the new pixel (n, v: how
 * much of its colour it has). On a solid pixel no half transparent one can
 * lie, or the background would show between two crossing lines: it is the one
 * or the other. Of two faint ones the stronger. */
static inline uint8_t over(uint8_t o, uint8_t n, uint8_t v, const uint8_t *from, const uint8_t *to)
{
    if (!v) return o;
    if (!o || v >= 128) return n;
    if (from[o] >= 112) return v >= 64 ? to[128] : o;
    return from[o] > v ? o : n;
}

/* rows t..e-1, the first one is row at of the piece */
static void tile_out(const lay_t *o, int x, int t, int e, int at)
{
    const int pitch = o->pic->pitch;
    const uint8_t *const to = o->to;
    uint32_t *d = (uint32_t *)(void *)(o->pic->px + t * pitch + x);
    const uint64_t bit = 1ull << (x / BLK);
    for (int y = t; y < e; y++, d += pitch / 4) {
        const uint32_t *w = g_tile[y - t + at];
        if (!(w[0] | w[1] | w[2] | w[3])) continue;
        const uint8_t *s = (const uint8_t *)w;
        uint32_t v[4];
        uint8_t *b = (uint8_t *)v;
        if (o->prev[y >> 3] & bit) {
            uint32_t was[4] = { d[0], d[1], d[2], d[3] };
            for (int i = 0; i < BLK; i++) b[i] = over(((const uint8_t *)was)[i], to[s[i]], s[i], o->from, to);
        } else for (int i = 0; i < BLK; i++) b[i] = to[s[i]];
#ifdef __arm__
        __asm__ volatile("ldmia %1, {r2-r5}\n stmia %0, {r2-r5}\n" : : "r"(d), "r"(v) : "r2", "r3", "r4", "r5", "memory");
#else
        for (int i = 0; i < 4; i++) d[i] = v[i];
#endif
    }
}

/* n rows of the piece, entries of the palette, nothing below them: out, and the piece is empty again */
static void tile_flush(uint32_t *d, int step, uint32_t *w, int n)
{
#ifdef __arm__
    __asm__ volatile(
        "mov r6, #0\n mov r7, #0\n"
        "1: ldmia %1, {r2-r5}\n orr ip, r2, r3\n orr ip, ip, r4\n orrs ip, ip, r5\n beq 2f\n"
        "stmia %0, {r2-r5}\n strd r6, [%1]\n strd r6, [%1, #8]\n"
        "2: add %1, %1, #16\n add %0, %0, %3\n subs %2, %2, #1\n bne 1b\n"
        : "+r"(d), "+r"(w), "+r"(n) : "r"(step) : "r2", "r3", "r4", "r5", "r6", "r7", "ip", "cc", "memory");
#else
    for (; n > 0; n--, w += BLK / 4, d += step / 4) {
        if (!(w[0] | w[1] | w[2] | w[3])) continue;
        for (int i = 0; i < BLK / 4; i++) { d[i] = w[i]; w[i] = 0; }
    }
#endif
}

static void lay_fill(const lay_t *o, int x, int t, int e, uint8_t v)
{
    const uint32_t q = v * 0x01010101u;
    uint32_t *d = (uint32_t *)(void *)(o->pic->px + t * o->pic->pitch + x);
    for (int n = e - t, step = o->pic->pitch; n > 0; n--, d += step / 4) {
#ifdef __arm__
        __asm__ volatile("mov r2, %1\n mov r3, r2\n mov r4, r2\n mov r5, r2\n stmia %0, {r2-r5}\n" : : "r"(d), "r"(q) : "r2", "r3", "r4", "r5", "memory");
#else
        for (int i = 0; i < 4; i++) d[i] = q;
#endif
    }
}

static void paint_layer(const paint_t *c, const lay_t *o, int w)
{
    const int xa = c->ja / g_sub, xb = c->jb / g_sub, end = c->ymax + 1;
    const int cxa = c->ka / g_sub, cxb = c->kb / g_sub;
    int G = c->G > GMAX ? GMAX : c->G;
    uint8_t al[2][GMAX + 1];                    /* the glow's steps: entries, numbers */
    if (!g_same_code[1]) for (int i = 0; i < 256; i++) g_same_code[i] = (uint8_t)i;
    const code_t code[2] = { { o->to, o->from }, { g_same_code, g_same_code } };
    for (int d = 1; d <= G; d++) {
        unsigned q = (unsigned)(G + 1 - d) * 256 / (unsigned)(G + 1), a = c->A * (q * q >> 8) >> 8;
        al[1][d] = (uint8_t)(a > 256 ? 128 : (a + 1) / 2);
        al[0][d] = o->to[al[1][d]];
    }
    while (G && !al[1][G]) G--;
    for (int x = xa - CPAD; x < xa; x++) { if (x >= -CPAD) { g_c0[x] = 32767; g_c1[x] = -32767; } }
    for (int x = xb + 1; x <= xb + CPAD; x++) { if (x < MAXW + CPAD) { g_c0[x] = 32767; g_c1[x] = -32767; } }
    const int x0 = xa - G < 0 ? 0 : xa - G, x1 = xb + G >= w ? w - 1 : xb + G;
    ring_t ring[BLK];
    for (int x = x0, e; x <= x1; x = e + 1) {
        const int bx = x / BLK * BLK;
        e = bx + BLK - 1 > x1 ? x1 : bx + BLK - 1;
        int r0 = MAXH, r1 = 0, s0 = e - x == BLK - 1 && x >= xa && e <= xb ? 0 : MAXH, s1 = MAXH, k0, k1;
        for (int i = x; i <= e; i++) {
            int l = g_c0[i], h = g_c1[i];
            if (G) { ring_t *g = &ring[i - x]; rings(i, G, c->ymin, c->ymax, g); l = g->l[G]; h = g->h[G]; }
            if (l <= h) { if (l < r0) r0 = l; if (h >= r1) r1 = h + 1; }
            if (s0 < s1) { if (g_f0[i] > s0) s0 = g_f0[i]; if (g_f1[i] < s1) s1 = g_f1[i]; }
        }
        if (r0 < c->ymin) r0 = c->ymin;
        if (r1 > end) r1 = end;
        if (r0 >= r1) continue;
        int two = 0;                            /* another channel may be here */
        for (int t = r0 >> 3; t <= (r1 - 1) >> 3; t++) {
            o->pic->mask[t] |= 1ull << (bx / BLK);
            two |= (int)(o->prev[t] >> (bx / BLK) & 1);
        }
        const code_t *const k = &code[two];
        if (s0 < r0) s0 = r0;
        if (s1 > r1) s1 = r1;
        if (s1 - s0 < SOLID) s0 = s1 = r1;
        /* whole rows of the line: the core's whole rows, or, without one, all */
        k0 = k1 = s1;
        if (!c->core) k0 = s0;
        else if (s0 < s1 && x >= cxa && e <= cxb) {
            int a = s0, b = s1;
            for (int i = x; i <= e && a < b; i++) {
                int f0, f1;
                col_full(1, i, &f0, &f1);
                if (f0 > a) a = f0;
                if (f1 < b) b = f1;
            }
            if (b - a >= SOLID) { k0 = a; k1 = b; }
        }
        for (int t = r0, u; t < r1; t = u) {
            if (t == k0 && k0 < k1) { lay_fill(o, bx, k0, k1, o->to[c->core ? 255 : 128]); u = k1; continue; }
            u = t < k0 ? k0 : r1;
            if (u - t > TILE) u = t + TILE;
            for (int i = x; i <= e; i++) {
                if (G == 2) tile_glow((uint8_t *)g_tile + i % BLK, &ring[i - x], 2, al[two], t, u);
                else if (G) tile_glow((uint8_t *)g_tile + i % BLK, &ring[i - x], G, al[two], t, u);
                if (g_c0[i] >= u || g_c1[i] < t) continue;
                tile_line(i, t, u, k->to);
                if (c->core && i >= cxa && i <= cxb) tile_core(i, t, u, k);
            }
            if (!two) { tile_flush((uint32_t *)(void *)(o->pic->px + t * o->pic->pitch + bx), o->pic->pitch, g_tile[0], u - t); continue; }
            tile_out(o, bx, t, u, 0);
            memset(g_tile, 0, (size_t)(u - t) * BLK);       /* (it is always left empty) */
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
        if (!o->ph) pcopy_mark(px - R, py - R, 2 * R + 1, 2 * R + 1);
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

/* The same discs in the layer's picture, a block of 16 columns after the
 * other: the samples come in the order of their columns. again: on the
 * channel's own line, which is there already. */
static int64_t floor_div(int64_t a, int64_t b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }

static void dots_layer(const void *seg, const map_t *m, int r, int w, const lay_t *o, int again)
{
    static uint64_t all[HWL_TILES];
    lay_t l = *o;
    if (again) { memset(all, 0xff, sizeof all); l.prev = all; }
    disc_table(r);
    const int16_t *d = rd_ptr(seg, SG_DATA);
    const int8_t *f = psmooth_rest(d, m->i0, m->i1);
    const int R = (r + 128) / 256 + 1, top = m->ymin;
    for (int bx = 0; bx < w; bx += BLK) {
        int64_t a = ((int64_t)(bx - R - 1) * g_sub << 16) - m->base, b = ((int64_t)(bx + BLK + R + 1) * g_sub << 16) - m->base;
        int64_t ia = floor_div(a, m->step), ib = floor_div(b, m->step) + 1;
        if (ia < m->i0) ia = m->i0;
        if (ib > m->i1) ib = m->i1;
        int lo = MAXH, hi = -1, xe = bx + BLK > w ? w : bx + BLK;
        for (int i = (int)ia; i <= (int)ib; i++) {
            int32_t cx = (int32_t)((m->base + (int64_t)i * m->step) * 256 / g_sub >> 16);
            int32_t cy = m->ybase - d[i] * m->ystep - (f ? f[i] * m->ystep >> 6 : 0);
            int px = cx >> 8, py = cy >> 8;
            int x0 = px - R < bx ? bx : px - R, x1 = px + R >= xe ? xe - 1 : px + R;
            int y0 = py - R < m->ymin ? m->ymin : py - R, y1 = py + R > m->ymax ? m->ymax : py + R;
            if (x0 > x1 || y0 > y1) continue;
            if (y0 < lo) lo = y0;
            if (y1 > hi) hi = y1;
            for (int y = y0; y <= y1; y++) {
                int dy = y * 256 + 128 - cy;
                uint8_t *p = (uint8_t *)g_tile[y - top] - bx;
                for (int x = x0; x <= x1; x++) {
                    int dx = x * 256 + 128 - cx;
                    unsigned dd = (unsigned)(dx * dx + dy * dy) >> 10;
                    if (dd < 1024) p[x] = (uint8_t)(p[x] + ((128 - p[x]) * g_disc[dd] >> 8));
                }
            }
        }
        if (lo > hi) continue;
        tile_out(&l, bx, lo, hi + 1, lo - top);
        memset(g_tile[lo - top], 0, (size_t)(hi + 1 - lo) * BLK);
        for (int t = lo >> 3; t <= hi >> 3; t++) o->pic->mask[t] |= 1ull << (bx / BLK);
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
/* the same in the layer's picture, in the channel's own colour: what
 * phosphor_draw() makes of a brightness as hwl_lut_t has it */
#define PH_CORE 165                             /* chan_lut's last entry: so much of the way to white */
static void phosphor_layer(const uint8_t *ph, int w, int h, const lay_t *o)
{
    static uint8_t as[256];
    static uint32_t row[(HWL_TILES * BLK + 4) / 4];
    if (!as[255])
        for (int v = 1; v < 256; v++) as[v] = (uint8_t)(v < 96 ? 32 + v : v < 200 ? 128 : 128 + (v - 200) * 127 / 55);
    for (int y = 0; y < h; y++) {
        memcpy(row, ph + y * w, (size_t)w);     /* (the map's rows start at any address) */
        for (int x = 0; x < w; x += BLK) {
            const uint32_t *q = row + x / 4;
            if (!(q[0] | q[1] | q[2] | q[3])) continue;
            uint8_t *t = (uint8_t *)g_tile[0];
            for (int i = 0; i < BLK; i++) t[i] = as[((const uint8_t *)q)[i]];
            tile_out(o, x, y, y + 1, 0);
            o->pic->mask[y >> 3] |= 1ull << (x / BLK);
        }
    }
    memset(g_tile[0], 0, BLK);
}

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
    pcopy_mark_traces();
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
static int g_held;                  /* this frame: stopped, the earlier traces stay as they are (pstop.c) */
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

static uint16_t chan_color(const uint8_t *pb, int c)
{
    const uint8_t *cb = pb + P_COLOR + 4 * c;
    return (uint16_t)((cb[2] >> 3) << 11 | (cb[1] >> 2) << 5 | cb[0] >> 3);
}
static int has_core(const wave_params_t *wp) { return wp->style == WV_GLOW && wp->perf != PF_PERFORMANCE && wp->width_q8 / 2 >= 160; }

/* Sub-columns of a pixel. Four, for the slope of a line between two samples;
 * with three samples and more in each pixel the line is a bar from the lowest
 * to the highest of them, and two are enough. */
static int sub_columns(const uint8_t *pb, const void *wd, const void *ds, const wave_params_t *wp)
{
    if (wp->perf == PF_PERFORMANCE) return 2;
    if (wp->perf != PF_BALANCED || rd_int(pb, P_DISP) == DISP_DOTS) return 4;
    const int w = rd_int(ds, DS_X1) - rd_int(ds, DS_X0) + 1;
    int k = 0;
    for (const char *sg = rd_ptr(wd, WD_FIRST); sg && k < 16; sg = rd_ptr(sg, SG_NEXT), k++)
        if (!(rd_double(sg + SG_SPAN) >= 3.0 * w)) return 4;
    return 2;
}

/* lay: into the layer's picture; NULL: into the frame */
static void draw_channel(const uint8_t *pb, int c, const wave_params_t *wp, pstate_t *ps, long long t, const lay_t *lay)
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
    uint16_t col = chan_color(pb, c);
    g_sub = sub_columns(pb, wd, ds, wp);
    g_ns = w * g_sub;

    /* the line through all of the channel's segments (Dots: no line) */
    int dotmode = rd_int(pb, P_DISP) == DISP_DOTS;
    int ymin = h, ymax = -1, k = 0, nm = 0;
    map_t ms[16];
    const char *sgs[16];
    for (const char *sg = rd_ptr(wd, WD_FIRST); sg && k < 16; sg = rd_ptr(sg, SG_NEXT), k++) {
        map_t *m = &ms[nm];
        if (seg_map(sg, ds, w, h, m)) continue;
        sgs[nm++] = sg;
        if (m->ymin < ymin) ymin = m->ymin;
        if (m->ymax > ymax) ymax = m->ymax;
    }
    if (!dotmode && nm == 1) spans_alone(sgs[0], &ms[0]);
    else if (!dotmode) { spans_reset(); for (int i = 0; i < nm; i++) spans_vectors(sgs[i], &ms[i]); }
    if (!nm || ymax < ymin || (!dotmode && g_jmax < g_jmin)) return;

    int r = wp->width_q8 / 2;
    if (r < 96) r = 96;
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
            long dt = ps->t_hit[c] && !g_held ? (long)((t - ps->t_hit[c]) / 1000) : 0;
            phosphor_decay(ps->ph[c], n, dt, tau);
            o.ph = ps->ph[c];
            o.gain = 120;
            if (dotmode) for (int i = 0; i < nm; i++) dots(sgs[i], &ms[i], r, &o);
            else { paint_t pt = { .ymin = ymin, .ymax = ymax }; brush(0, r, &pt.ja, &pt.jb); paint(&pt, &o); }
            ps->hash[c] = hs;
            ps->t_hit[c] = t;
        }
        if (lay) { phosphor_layer(ps->ph[c], w, h, lay); return; }
        if (!g_lut_ok) build_luts();
        const uint16_t *lut = wp->palette == PL_MONO ? chan_lut(c, col) : g_lut[wp->palette];
        phosphor_draw(fr, ps->ph[c], n, lut);
        return;
    }
    if (ps && ps->ph[c] && ps->on[c]) { free(ps->ph[c]); ps->ph[c] = NULL; ps->on[c] = 0; ps->hash[c] = 0; }

    if (dotmode) {
        for (int i = 0; i < nm; i++) {
            if (lay) dots_layer(sgs[i], &ms[i], r + 32, w, lay, i > 0);
            else dots(sgs[i], &ms[i], r + 32, &o);
        }
        return;
    }
    /* the line with its brush, on the glow (a halo that fades with the
     * distance from it); on the glow look also a hot core */
    paint_t pt = { .ymin = ymin, .ymax = ymax };
    brush(0, r, &pt.ja, &pt.jb);
    if (wp->style == WV_GLOW || wp->style == WV_SOFT) {
        int g = wp->glow;
        pt.G = wp->style == WV_SOFT ? 2 : 2 + g * (wp->perf == PF_PERFORMANCE ? 3 : wp->perf == PF_BALANCED ? 5 : 7) / 100;
        pt.A = wp->style == WV_SOFT ? 80 : (unsigned)(40 + g * 150 / 100);
    }
    if (has_core(wp)) {
        pt.core = 1;
        brush(1, r * 2 / 5, &pt.ka, &pt.kb);
        pt.cocol = lighten565(col, 120);
    }
    if (lay) {
        paint_layer(&pt, lay, w);
        for (int i = 0; i < nm; i++)
            if (ms[i].step >= (int64_t)8 * g_sub << 16) dots_layer(sgs[i], &ms[i], r + 200, w, lay, 1);
        return;
    }
    paint(&pt, &o);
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

/* Persistence of a stopped picture. phoenix clears it at Stop and switches it
 * off until the next Run; here the earlier traces stay on the screen as they
 * were (pstop_held). They go when the stopped trace itself changes, moved or
 * read anew with other settings: then they would not belong to it. (The
 * first second is left out: the record under way at Stop comes then.) */
int pstop_held(void) HIDDEN;            /* pstop.c: stopped, with persistence set */
int pstop_stopping(void) HIDDEN;        /* pstop.c: phoenix's pause for Stop, this moment */
typedef int (*preset_t)(void *);
static preset_t real_reset(void)
{
    static preset_t real;
    if (!real) real = (preset_t)phook_real_fn("libanolis", "anolis_wave_plot_persist_reset");
    return real;
}

static void persist_clear(void *plot)
{
    for (int i = 0; i < 4; i++) if (g_ps[i].plot == plot) phosphor_clear(&g_ps[i]);
    if (real_reset()) real_reset()(plot);
}

static uint32_t mix(uint32_t h, const void *p, int n)
{
    const uint8_t *b = p;
    for (int i = 0; i < n; i++) h = (h ^ b[i]) * 16777619u;
    return h;
}

static void hold(uint8_t *pb)
{
    static struct { void *plot; uint32_t key; long long since; } H[2];
    g_held = rd_int(pb, P_PERSIST) && pstop_held();
    int i = H[0].plot == pb ? 0 : H[1].plot == pb ? 1 : !H[0].plot ? 0 : 1;
    if (!g_held) { if (H[i].plot == pb) H[i].plot = NULL; return; }
    uint32_t k = 2166136261u;
    for (int c = 0; c < NCH; c++) {
        void *wd = rd_ptr(pb, P_WD + 4 * c);
        if (!wd || rd_ptr(wd, WD_FN)) continue;
        const void *ds = rd_ptr(pb, P_DS + 4 * c);
        uint32_t s = samples_hash(wd);
        int n = 0;
        k = mix(mix(k, &s, sizeof s), ds ? ds : pb + P_DS_DEF, DS_X1 + 4);
        for (const char *sg = rd_ptr(wd, WD_FIRST); sg && n < 16; sg = rd_ptr(sg, SG_NEXT), n++) k = mix(k, sg + SG_START, SG_POS + 8 - SG_START);
    }
    long long t = now_us();
    if (H[i].plot != pb) { H[i].plot = pb; H[i].since = t; }
    else if (k != H[i].key && t - H[i].since > 1000000) persist_clear(pb);
    H[i].key = k;
}

/* phoenix, from the drawing thread: the persistence as it is set, or off because the scope is stopped */
void anolis_wave_plot_enable_persist(void *plot, int on, int ms)
{
    static void (*real)(void *, int, int);
    if (!real) real = (void (*)(void *, int, int))phook_real_fn("libanolis", "anolis_wave_plot_enable_persist");
    if (!real || (!on && pstop_held())) return;
    real(plot, on, ms);
}

typedef int (*waves_t)(void *);
static int waves(void *plot);
/* libanolis's drawing. Every quarter of the persistence time it takes the
 * frame into the earlier traces and drops those that are too old; not
 * while they are held. */
static int stock_waves(waves_t real, void *plot)
{
    if (!g_held) return real(plot);
    int ms = rd_int(plot, P_PERSIST_T), never = 0x7fffffff;
    memcpy((uint8_t *)plot + P_PERSIST_T, &never, sizeof never);
    int r = real(plot);
    memcpy((uint8_t *)plot + P_PERSIST_T, &ms, sizeof ms);
    return r;
}

int anolis_wave_plot_waves(void *plot)
{
    if (pcopy_fft() == 1) pcopy_fft_keep();
    if (plot) { hold(plot); view_move(plot); }
    int r = waves(plot);
    view_back();
    pcopy_fft_next();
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
    if (!plot || !wp.engine || !understood(pb)) {
        if (plot && wp.engine) stats(now_us());
        pcopy_whole(plot);
        pcopy_mark_all();                     /* libanolis draws into the frame */
        return stock_waves(real, plot);
    }

    const int view = pcopy_fft();             /* the FFT's: this function runs twice for a frame */
    pcopy_same_view(plot);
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
            if (!scratch) { pcopy_whole(plot); pcopy_mark_all(); return stock_waves(real, plot); }
        }
        uint16_t *fr = rd_ptr(pb, P_PIX);
        memcpy(pb + P_PIX, &scratch, sizeof scratch);
        ret = stock_waves(real, plot);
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

    pstate_t *ps = pstate(plot, w, h);
    lay_t lay = { .pic = NULL };
    int lc[NCH], nl = 0, first = 0;
    static int math_at = -1;                  /* the FFT's view: the place of Math's colour in the layer's palette */
    /* an afterglow in the channels' own colours too; the rainbow has too many for the palette */
    const int after = rd_int(pb, P_PERSIST) || wp.style == WV_PHOSPHOR;
    if (!(after && (!ps || wp.palette != PL_MONO)) && w <= HWL_TILES * BLK && h <= HWL_TILES * 8) {
        uint16_t col[NCH], core[NCH];
        for (int k = 0; k < NCH; k++) {
            const void *wd = order[k] < NCH ? rd_ptr(pb, P_WD + 4 * order[k]) : NULL;
            if (!wd || !rd_ptr(wd, WD_FIRST)) continue;
            col[nl] = chan_color(pb, order[k]);
            core[nl] = after ? lighten565(col[nl], PH_CORE) :
                       has_core(&wp) && rd_int(pb, P_DISP) != DISP_DOTS ? lighten565(col[nl], 120) : col[nl];
            lc[nl++] = order[k];
        }
        int nc = nl;
        if (view == 2) {
            if (nl == 1 && lc[0] == MATH && math_at >= 0 && (lay.pic = phwl_more(plot)) != NULL) first = math_at;
        } else {
            math_at = -1;
            if (view && nl < NCH && (!nl || lc[nl - 1] != MATH)) {
                col[nc] = chan_color(pb, MATH);
                core[nc] = after ? lighten565(col[nc], PH_CORE) : has_core(&wp) && rd_int(pb, P_DISP) != DISP_DOTS ? lighten565(col[nc], 120) : col[nc];
                math_at = nc++;
            }
            if (nc) lay.pic = phwl_begin(plot, w, h, nc, col, core);
            if (!lay.pic) math_at = -1;
        }
    }
    /* what this call does not draw at all: the other one's channels keep their afterglow */
#define OTHERS(c) (view && (view == 2) != ((c) == MATH))
    if (lay.pic) {
        static uint64_t prev[HWL_TILES];
        if (ps && !after) for (int c = 0; c < NCH; c++) if (ps->ph[c]) { free(ps->ph[c]); ps->ph[c] = NULL; ps->on[c] = 0; ps->hash[c] = 0; }
        lay.prev = prev; lay.from = phwl_from();
        for (int k = 0; k < nl; k++) {
            memcpy(prev, lay.pic->mask, sizeof prev);
            lay.to = phwl_lut(first + k)->to;
            draw_channel(pb, lc[k], &wp, after ? ps : NULL, t0, &lay);
        }
        /* a channel that went off leaves no afterglow behind */
        if (after) for (int k = 0; k < NCH; k++) {
            const void *wd = order[k] < NCH ? rd_ptr(pb, P_WD + 4 * order[k]) : NULL;
            if (order[k] < NCH && (!wd || !rd_ptr(wd, WD_FIRST)) && !OTHERS(order[k])) draw_channel(pb, order[k], &wp, ps, t0, NULL);
        }
    } else {
        pcopy_whole(plot);                    /* into the frame: over its background */
        for (int k = 0; k < NCH; k++) if (order[k] < NCH) {
            const void *wd = rd_ptr(pb, P_WD + 4 * order[k]);
            if ((wd && rd_ptr(wd, WD_FIRST)) || !OTHERS(order[k])) draw_channel(pb, order[k], &wp, ps, t0, NULL);
        }
    }
    phwl_drawn(lay.pic != NULL);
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
int anolis_wave_plot_persist_reset(void *plot)
{
    if (!pstop_stopping()) persist_clear(plot);
    return 0;
}
