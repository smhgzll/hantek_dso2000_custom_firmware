/* pcol.c - nograb.so: libanolis's two trace drawers without floating point
 * (libanolis 20250418 only; docs/PERFORMANCE.md).
 *
 * phoenix draws a trace with more samples than pixels as one vertical line a
 * column (libanolis 0x5bb70), a trace of dots with a dot a sample (0x5b3a0).
 * Both work out every single pixel in double precision: the sample's height
 * times the scale, and then two counters compared as doubles, for a block of
 * pixels that is nearly always one pixel big. The F1C200s has no floating
 * point unit, so that is about ten calls of the soft float library a pixel;
 * a band of noise over the whole screen took 130 ms a frame.
 *
 * Here the same pixels come from integers: the block's size and the limits
 * are worked out once for each scale and picture size, and the heights of
 * samples -512 .. 511 are in a table made with the same double arithmetic.
 * The callback that phoenix asks about each dot (roll, scan) is called as
 * before, with the same arguments and in the same order.
 *
 * tests/gfx/pcol_arm.c runs libanolis's own code next to this one on random
 * traces and compares the pictures. Both functions are compared whole
 * (FNV-1a) before the first use; another libanolis draws as it always did.
 */
#include <stdint.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

#define HIDDEN __attribute__((visibility("hidden")))
void *phook_real_fn(const char *lib, const char *name) HIDDEN;
void phook_report(const char *name, const char *state, const char *detail) HIDDEN;

#define F_COLUMN  0x5bb70u              /* void (plot, dot x, dot high, dot low, colour) */
#define F_DOTS    0x5b3a0u              /* int (plot, dot x, int16 *, n, colour) */
#define F_KNOWN   0x2ce30u              /* anolis_picture_fill, to find the library */

/* the wave plot (pwave.c has more of it) */
#define P_DS_DEF  0x008
#define P_W       0x09c
#define P_H       0x0a0
#define P_PIX     0x0ac
#define P_CUR     0x148
#define P_DS      0x170
#define P_DOT_CB  0x69a28
#define P_DOT_ARG 0x69a2c

typedef struct { int32_t cx, cy; double xs, ys; int32_t y0, y1, dot0, dot1, x0, x1; } space_t;
typedef int (*dot_cb_t)(void *arg, int chn, int *x, int *y, uint32_t *colour);

#define AT(p, off, type) (*(type *)((char *)(p) + (off)))

#define VMIN (-512)
#define VN   1024
typedef struct {
    double xs, ys;                      /* these belong together */
    int32_t w, h;
    int32_t bw, bh;                     /* a dot is this many pixels */
    int32_t cx, cy, dx, dy;             /* x < cx, y < cy: a column; dx, dy: dots (another rounding) */
    int16_t t[VN];                      /* a sample's height in pixels */
} scale_t;

static int same(double a, double b) { return !memcmp(&a, &b, sizeof a); }

/* how many of 0, 1, 2.. are below s, the way libanolis counts */
static int32_t steps(double s)
{
    int32_t n = 0;
    while (s > n) n++;
    return n;
}

static void work_out(scale_t *k, double xs, double ys, int32_t w, int32_t h)
{
    k->xs = xs; k->ys = ys; k->w = w; k->h = h;
    k->bw = steps(xs); k->bh = steps(ys);
    k->cx = (int32_t)((w - xs) - 1.0); k->cy = (int32_t)((h - ys) - 1.0);
    k->dx = (int32_t)(w - (xs - 1.0)); k->dy = (int32_t)(h - (ys - 1.0));
    for (int i = 0; i < VN; i++) {
        int32_t v = (int32_t)((i + VMIN) * ys);
        k->t[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
    }
}

/* the scale in use: one drawing thread, two sizes at most (the zoom view).
 * NULL when another thread is in here */
static scale_t g_k[2];
static int g_busy, g_last;

static const scale_t *take(double xs, double ys, int32_t w, int32_t h)
{
    if (__sync_lock_test_and_set(&g_busy, 1)) return NULL;
    scale_t *k = &g_k[g_last];
    if (k->w == w && k->h == h && same(k->xs, xs) && same(k->ys, ys)) return k;
    k = &g_k[g_last ^= 1];
    if (!(k->w == w && k->h == h && same(k->xs, xs) && same(k->ys, ys))) work_out(k, xs, ys, w, h);
    return k;
}
static void give(void) { __sync_lock_release(&g_busy); }

static inline int32_t height(const scale_t *k, int32_t v)
{
    uint32_t i = (uint32_t)(v - VMIN);
    return i < VN ? k->t[i] : (int32_t)(v * k->ys);
}

static void block(uint16_t *p, int32_t w, int32_t bw, int32_t bh, uint16_t c)
{
    for (int32_t j = 0; j < bh; j++, p += w) for (int32_t i = 0; i < bw; i++) p[i] = c;
}

static space_t *space_of(void *plot)
{
    space_t *s = ((space_t **)((char *)plot + P_DS))[AT(plot, P_CUR, int32_t)];
    return s ? s : (space_t *)((char *)plot + P_DS_DEF);
}

/* one dot whose place the callback may change; phoenix's callback may also
 * change the colour, for this dot and the ones after it */
static void dot_asked(void *plot, const space_t *s, const scale_t *k, int32_t x, int32_t lim, int32_t v, uint32_t *colour)
{
    int xx = x, y = s->cy - height(k, v);
    if (y < s->y0 || y > s->y1 || y < 0 || y >= lim) return;
    if (AT(plot, P_DOT_CB, dot_cb_t)(AT(plot, P_DOT_ARG, void *), AT(plot, P_CUR, int32_t), &xx, &y, colour) < 0) return;
    if (y < 0 || y >= AT(plot, P_H, int32_t) - 1) return;
    int32_t w = AT(plot, P_W, int32_t);
    block(AT(plot, P_PIX, uint16_t *) + (w * y + xx), w, k->bw, k->bh, (uint16_t)*colour);
}

/* libanolis 0x5bb70: the dots lo .. hi at x, one after the other */
HIDDEN void pcol_column(void *plot, int32_t x, int32_t hi, int32_t lo, uint32_t colour)
{
    const space_t *s = space_of(plot);
    int32_t w = AT(plot, P_W, int32_t), h = AT(plot, P_H, int32_t);
    const scale_t *k = take(s->xs, s->ys, w, h);
    scale_t own;
    if (!k) { work_out(&own, s->xs, s->ys, w, h); k = &own; }
    x = (int32_t)(x * s->xs) + s->x0;
    if (x < 0 || x >= k->cx || lo > hi) goto out;
    if (AT(plot, P_DOT_CB, dot_cb_t)) {
        for (int32_t v = lo; v <= hi; v++) dot_asked(plot, s, k, x, k->cy, v, &colour);
        goto out;
    }
    int32_t top = s->y0 > 0 ? s->y0 : 0, end = k->cy < h - 1 ? k->cy : h - 1;    /* top <= y < end */
    if (s->y1 < end) end = s->y1 + 1;
    uint16_t *px = AT(plot, P_PIX, uint16_t *) + x;
    if (k->bw == 1 && s->ys == 1.0) {           /* a pixel for each step: one line without a gap */
        int32_t a = s->cy - hi, b = s->cy - lo + 1;
        if (a < top) a = top;
        if (b > end) b = end;
        for (px += a * w; a < b; a++, px += w) *px = (uint16_t)colour;
        goto out;
    }
    int32_t last = -1;
    for (int32_t v = lo; v <= hi; v++) {
        int32_t y = s->cy - height(k, v);
        if (y < top || y >= end || y == last) continue;
        last = y;
        if (k->bw == 1 && k->bh == 1) px[y * w] = (uint16_t)colour;
        else block(px + y * w, w, k->bw, k->bh, (uint16_t)colour);
    }
out:
    if (k != &own) give();
}

/* libanolis 0x5b3a0: n samples at one x, a dot each */
HIDDEN int pcol_dots(void *plot, int32_t x, const int16_t *d, int32_t n, uint32_t colour)
{
    const space_t *s = space_of(plot);
    int32_t w = AT(plot, P_W, int32_t), h = AT(plot, P_H, int32_t);
    const scale_t *k = take(s->xs, s->ys, w, h);
    scale_t own;
    if (!k) { work_out(&own, s->xs, s->ys, w, h); k = &own; }
    x = (int32_t)(x * s->xs) + s->x0;
    if (x < 0 || x >= k->dx) goto out;
    if (AT(plot, P_DOT_CB, dot_cb_t)) {
        for (int32_t i = 0; i < n; i++) dot_asked(plot, s, k, x, k->dy, d[i], &colour);
        goto out;
    }
    int32_t top = s->y0 > 0 ? s->y0 : 0, end = k->dy < h - 1 ? k->dy : h - 1;
    if (s->y1 < end) end = s->y1 + 1;
    uint16_t *px = AT(plot, P_PIX, uint16_t *) + x;
    for (int32_t i = 0; i < n; i++) {
        int32_t y = s->cy - height(k, d[i]);
        if (y < top || y >= end) continue;
        if (k->bw == 1 && k->bh == 1) px[y * w] = (uint16_t)colour;
        else block(px + y * w, w, k->bw, k->bh, (uint16_t)colour);
    }
out:
    if (k != &own) give();
    return 0;
}

#ifndef PCOL_TEST
static uint32_t fnv1a(const uint8_t *p, uint32_t n)
{
    uint32_t h = 0x811c9dc5u;
    for (uint32_t i = 0; i < n; i++) h = (h ^ p[i]) * 0x01000193u;
    return h;
}

static int jump(uint8_t *at, void *to)
{
    uintptr_t pg = (uintptr_t)at & ~0xfffu, len = ((uintptr_t)at + 8 - pg + 0xfff) & ~0xfffu;
    if (syscall(SYS_mprotect, pg, len, PROT_READ | PROT_WRITE | PROT_EXEC)) return -1;
    volatile uint32_t *f = (volatile uint32_t *)(void *)at;
    f[1] = (uint32_t)(uintptr_t)to;
    f[0] = 0xe51ff004;                          /* ldr pc, [pc, #-4] */
    syscall(SYS_mprotect, pg, len, PROT_READ | PROT_EXEC);
    syscall(0x0f0002, pg, pg + len, 0);         /* __ARM_NR_cacheflush */
    return 0;
}

/* from phook.c's background hook, once: in the drawing thread, so nobody is
 * in the two functions (phoenix 20250418, not in safe mode) */
HIDDEN void pcol_start(void)
{
    static int started;
    if (started) return;
    started = 1;
    static const struct { uint32_t at, n, fnv; void *to; } FN[] = {
        { F_COLUMN, 1088, 0x23db5a37, (void *)pcol_column },
        { F_DOTS, 1124, 0x6d4f4e65, (void *)pcol_dots },
    };
    uint8_t *lib = phook_real_fn("libanolis", "anolis_picture_fill");
    if (!lib || ((uintptr_t)(lib - F_KNOWN) & 0xfff)) {
        phook_report("columns", "stock", "libanolis is another one: it draws the traces its own way");
        return;
    }
    lib -= F_KNOWN;
    for (unsigned i = 0; i < 2; i++)
        if (fnv1a(lib + FN[i].at, FN[i].n) != FN[i].fnv) {
            phook_report("columns", "stock", "libanolis's drawing code differs: it draws the traces its own way");
            return;
        }
    int bad = 0;
    for (unsigned i = 0; i < 2 && !bad; i++) bad = jump(lib + FN[i].at, FN[i].to);
    phook_report("columns", bad ? "stock" : "on", bad ? "no write access to the code pages" : "the traces' pixels are worked out in integers");
}
#endif
