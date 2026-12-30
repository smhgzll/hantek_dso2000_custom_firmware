// SPDX-License-Identifier: GPL-2.0-or-later
/* pzoom.c - nograb.so: the Zoom window of a stopped record out of the FPGA's
 * memory (phoenix 20250418 only; docs/FIXES.md, "Zoom of a stopped record").
 *
 * phoenix reads 4000 points a channel for the wave area, whatever the memory
 * depth is, and stretches some of them over the Zoom window. At 8M points and
 * a zoom of 1000 that is 4 points for the whole window, although the record
 * has 8000 samples there.
 *
 * phoenix can do better, and does so when the time base is turned while the
 * scope is stopped: acq_rewindow_stopped_frame (0x587cc) reads the part of the
 * record that the new time base shows. Here the same function works once more
 * for each stopped picture, into a frame of our own, and is told the Zoom
 * window's time base and position instead of the main ones (tb_index and
 * position below, for this one thread and this one call). phoenix's own call
 * comes after it, so its buffers, its numbers and the FPGA's registers are
 * left as phoenix leaves them.
 *
 * The drawing thread then gets our points for the lower plot (zoom_set, the
 * call at 0x2d94c). Everything else in that window stays: references, Math,
 * the cursors, the grid. Running and in Roll, Zoom is phoenix's own.
 */
#include <stdint.h>
#include <string.h>
#include <time.h>
#include <pthread.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

#define HIDDEN __attribute__((visibility("hidden")))
void phook_report(const char *name, const char *state, const char *detail) HIDDEN;
void phook_report_at(const char *name, const char *state, const char *pre, uint32_t at, const char *post) HIDDEN;
int pla_call_hook(uint32_t site, uint32_t page, void *to) HIDDEN;      /* pla.c */
void psmooth_frame(char *frame, double rate, double points, int sum) HIDDEN;   /* psmooth.c */

#define SITE       0x2d94cu             /* wave_area_draw_frame: bl wave_plot_set_frame_data(&g_wave_zoom, frame) */
#define VENEER     0x9000u              /* a page under phoenix for the jump */
#define SET_DATA   0x29f24u             /* void (int *plot, void *frame) */
#define REWINDOW   0x587ccu             /* int (void *frame, int old) (pstop.c) */
#define TB_INDEX   0x3e348u             /* void (int *index, int now): now = 0: as it was when the record was taken */
#define POSITION   0x3e768u             /* void (int64_t *ps, int now) */
#define ZOOM_TB    0x3e9b8u             /* int64_t (void): the Zoom window's time base, fine steps and all, ps a division */
#define ALLOC      0x5acb4u             /* void *(const uint8_t on[9], int points, int meas, int two, int la) */
#define FREE       0x5af1cu             /* void (void *frame) */
#define FILL       0x586c0u             /* void (void *info, int ch): the channel's settings into the frame */
#define LA_ON      0x4ba84u             /* int (void) */
#define RATE_FN    0x57cd0u             /* double (void): RATE */

#define HORIZ      0x98c810u            /* phoenix's horizontal settings */
#define ZOOM_ON    0x98c9d0u            /* int */
#define TB_TABLE   0x98c890u            /* int64_t[]: ps a division */
#define TASK       0x98dd58u            /* int: Auto Set, self-calibration, ... */
#define READ_MODE  0x98d158u            /* int: 1 roll */
#define RUNNING    0x98d164u            /* u8 */
#define CHANGED    0x995ab4u            /* u8: settings changed: a summary begins anew */
#define POINTS     0x98d3b8u            /* int: points a channel in a frame */
#define RATE       0x98dd48u            /* double: points a second in the last frame */
#define SUMMARY    0x996c78u            /* u8: they are a min/max summary */

#define F_DATA     0x1ac                /* frame: the channels' points: +4 u8 on[9], +0x24 trace *[9] */
#define F_WINDOW   0x1e0                /* frame, 2 doubles each: T_START and T_SPAN; T_SEEN and T_SEEN_N */
#define F_SEEN     0x1d0
#define F_INFO     0x40                 /* a channel's settings at the frame's start; +0x10 double: samples a second */
#define T_START    0x10                 /* trace, doubles: the first point at the left edge, points across the window, ... */
#define T_SPAN     0x18
#define T_SEEN     0x20                 /* ... the part of them that the record has: from, how many */
#define T_SEEN_N   0x28
#define P_EACH     0x98                 /* plot, double: pixels a point, or -1: not said */

#define U8(a)  (*(const volatile uint8_t *)(uintptr_t)(a))
#define U8W(a) (*(volatile uint8_t *)(uintptr_t)(a))
#define I32(a) (*(const volatile int32_t *)(uintptr_t)(a))
#define KEEP   500000                   /* us: read again then, if nothing changed (smoothing can) */
#define MOST   200000                   /* us: no summary by then: phoenix's own points */
#define NOWN   4
#define NOF    4

typedef struct {
    char *f;                            /* our frame, 0: none */
    const void *of[NOF];                /* phoenix's frames it belongs to */
    int next, idx, busy;
    int64_t pos, at;
    uint8_t info[2 * F_INFO];           /* phoenix's frame when it was read */
} own_t;

static int g_on;
static own_t g_own[NOWN];
static int g_cur = -1;                  /* the last one read */
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static volatile long g_tid;             /* the acquisition thread */
static volatile int g_swap;             /* it reads for the Zoom window now */
static volatile int g_idx;
static int64_t g_pos;
static volatile uint32_t g_reads, g_us, g_drawn;

static int64_t now_us(void)
{
    struct timespec t;
    if (syscall(SYS_clock_gettime, CLOCK_MONOTONIC, &t)) return 0;
    return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}

static double rd(const char *p) { double d; memcpy(&d, p, sizeof d); return d; }
static void wr(char *p, double d) { memcpy(p, &d, sizeof d); }
static char *data(char *f) { return *(char **)(f + F_DATA); }
static char **traces(char *f) { return (char **)(data(f) + 0x24); }

/* phoenix's two questions, answered as phoenix does, but for the reading above */
static int ours(void) { return g_swap && syscall(SYS_gettid) == g_tid; }

static void tb_index(int32_t *o, int now) __attribute__((used, noinline));
static void tb_index(int32_t *o, int now)
{
    *o = !now ? I32(HORIZ + 0x44) : ours() ? g_idx : I32(HORIZ + 12);
}

static void position(int64_t *o, int now) __attribute__((used, noinline));
static void position(int64_t *o, int now)
{
    *o = !now ? *(const volatile int64_t *)(uintptr_t)(HORIZ + 0x48) :
         ours() ? g_pos : *(const volatile int64_t *)(uintptr_t)(HORIZ + 0x10);
}

/* the rate of the frame's points: the drawing thread asks for it, and must not
 * get the one of our reading (Zoom with the FFT: a division by zero) */
static double g_rate;                   /* phoenix's, while ours works */
static volatile uint32_t g_turn;

static double points_rate(void) __attribute__((used, noinline));
static double points_rate(void)
{
    double v;
    uint32_t t;
    if (ours()) return *(const volatile double *)(uintptr_t)RATE;
    do {
        t = g_turn;
        __sync_synchronize();
        v = g_swap ? g_rate : *(const volatile double *)(uintptr_t)RATE;
        __sync_synchronize();
    } while (t != g_turn);
    return v;
}

static void forget(const void *frame)                 /* (locked) phoenix takes a frame's memory again and again */
{
    for (int i = 0; i < NOWN; i++)
        for (int k = 0; k < NOF; k++) if (!frame || g_own[i].of[k] == frame) g_own[i].of[k] = NULL;
}

/* from pdeep.c in every round of the acquisition thread */
HIDDEN void pzoom_round(void);
void pzoom_round(void)
{
    if (!g_on) return;
    if (!g_tid) g_tid = syscall(SYS_gettid);
    if (g_cur < 0 || !U8(RUNNING)) return;
    pthread_mutex_lock(&g_lock);        /* the next record: nothing of the old one */
    forget(NULL);
    g_cur = -1;
    pthread_mutex_unlock(&g_lock);
}

static char *take(char *frame, int idx, int64_t pos)
{
    uint8_t on[12] = { 0 };
    memcpy(on, data(frame) + 4, 4);
    char *f = ((char *(*)(const uint8_t *, int, int, int, int))ALLOC)(on, I32(POINTS), 0, 0, ((int (*)(void))LA_ON)());
    if (!f) return NULL;
    uint8_t sum = U8(SUMMARY), mine;
    g_idx = idx; g_pos = pos; g_rate = *(const volatile double *)(uintptr_t)RATE;
    __sync_synchronize();
    g_swap = 1;
    __sync_fetch_and_add(&g_turn, 1);
    for (int c = 0; c < 4; c++) ((void (*)(void *, int))FILL)(f + F_INFO * c, c);
    /* more than 4000 samples in the window: the FPGA makes a summary of them
     * first, and phoenix asks for it in steps, one a call. It must begin anew
     * for ours, and again for phoenix's own call after it */
    int r;
    U8W(CHANGED) = 1;
    for (int64_t t = now_us(); (r = ((int (*)(void *, int))REWINDOW)(f, 0)) < 0 && !U8(RUNNING) && now_us() - t < MOST;) usleep(1000);
    if (!U8(RUNNING)) U8W(CHANGED) = 1;
    double rate = *(const volatile double *)(uintptr_t)RATE;
    mine = U8(SUMMARY);
    *(volatile double *)(uintptr_t)RATE = g_rate;
    U8W(SUMMARY) = sum;
    __sync_fetch_and_add(&g_turn, 1);
    g_swap = 0;
    __sync_fetch_and_add(&g_turn, 1);
    for (int c = 0; r >= 0 && c < 2; c++)
        if (on[c]) {
            const char *t = traces(f)[c];
            if (!t || !(rd(t + T_SPAN) >= 1) || !(rd(t + T_SPAN) < 1e6) || !(rd(t + T_SEEN_N) >= 1)) r = -1;
        }
    if (r < 0 || !(rate > 0)) { ((void (*)(void *))FREE)(f); return NULL; }
    psmooth_frame(f, rd(f + 0x10), rate, mine);
    return f;
}

/* from pstop.c, in the acquisition thread, just before phoenix works a stopped picture out */
HIDDEN void pzoom_stopped(void *frame);
void pzoom_stopped(void *frame)
{
    if (!g_on || syscall(SYS_gettid) != g_tid) return;                   /* (saving a reference: another thread's frame) */
    int idx = I32(HORIZ + 0x30), want = I32(ZOOM_ON) && !I32(TASK) && I32(READ_MODE) != 1 && idx >= 0 && idx < I32(HORIZ + 12);
    int64_t pos = *(const volatile int64_t *)(uintptr_t)(HORIZ + 0x28), t = now_us();
    int at = -1;
    pthread_mutex_lock(&g_lock);
    forget(frame);
    if (want && g_cur >= 0) {
        own_t *o = &g_own[g_cur];
        if (o->idx == idx && o->pos == pos && t - o->at < KEEP && !memcmp(o->info, frame, sizeof o->info)) {
            o->of[o->next] = frame; o->next = (o->next + 1) % NOF;
            want = 0;
        }
    }
    char *old = NULL;
    if (want) {
        for (int i = 1; i < NOWN && at < 0; i++) if (!g_own[(g_cur + i + NOWN) % NOWN].busy) at = (g_cur + i + NOWN) % NOWN;
        if (at >= 0) { old = g_own[at].f; g_own[at].f = NULL; memset(g_own[at].of, 0, sizeof g_own[at].of); }
    }
    pthread_mutex_unlock(&g_lock);
    if (old) ((void (*)(void *))FREE)(old);
    if (at < 0) return;
    char *f = take(frame, idx, pos);
    if (!f) return;
    g_reads++; g_us = (uint32_t)(now_us() - t);
    pthread_mutex_lock(&g_lock);
    own_t *o = &g_own[at];
    o->f = f; o->idx = idx; o->pos = pos; o->at = t;
    memcpy(o->info, frame, sizeof o->info);
    o->of[0] = frame; o->next = 1;
    g_cur = at;
    pthread_mutex_unlock(&g_lock);
}

/* the drawing thread: the points of the lower plot */
static void zoom_set(char *plot, char *frame) __attribute__((used, noinline));
static void zoom_set(char *plot, char *frame)
{
    void (*set)(void *, void *) = (void (*)(void *, void *))SET_DATA;
    own_t *o = NULL;
    static own_t *last;
    int idx = I32(HORIZ + 0x30);
    pthread_mutex_lock(&g_lock);
    if (last) last->busy = 0;           /* (the plot has kept its points until now) */
    last = NULL;
    for (int i = 0; frame && i < NOWN && !o; i++)
        for (int k = 0; k < NOF; k++)
            if (g_own[i].f && g_own[i].of[k] == frame && g_own[i].idx == idx &&
                g_own[i].pos == *(const volatile int64_t *)(uintptr_t)(HORIZ + 0x28)) o = &g_own[i];
    if (o) { o->busy = 1; last = o; }
    pthread_mutex_unlock(&g_lock);
    if (!o) { set(plot, frame); return; }
    /* fine steps: a part of the window that was read, around its middle */
    double part = (double)((int64_t (*)(void))ZOOM_TB)() / (double)*(const volatile int64_t *)(uintptr_t)(TB_TABLE + 8u * (unsigned)idx);
    if (!(part > 0.1 && part < 1)) part = 1;
    char *was[2] = { NULL, NULL };
    for (int c = 0; c < 2; c++) {
        char *t = traces(o->f)[c];
        if (!data(frame)[4 + c] || !data(o->f)[4 + c] || !t || !traces(frame)[c]) continue;
        /* (out of the frame's own numbers: the trace's may be a narrower window's already) */
        double a = rd(o->f + F_WINDOW), n = rd(o->f + F_WINDOW + 8), s = rd(o->f + F_SEEN), e = s + rd(o->f + F_SEEN + 8);
        a += n * (1 - part) / 2; n *= part;
        if (s < a) s = a;
        if (e > a + n) e = a + n;
        wr(t + T_START, a); wr(t + T_SPAN, n); wr(t + T_SEEN, s); wr(t + T_SEEN_N, e > s ? e - s : 0);
        was[c] = traces(frame)[c];
        traces(frame)[c] = t;
    }
    set(plot, frame);
    for (int c = 0; c < 2; c++) if (was[c]) traces(frame)[c] = was[c];
    if (was[0] || was[1]) { wr(plot + P_EACH, -1); g_drawn++; }
}

static uint32_t fnv1a(uint32_t at, uint32_t n)
{
    const volatile uint8_t *p = (const volatile uint8_t *)(uintptr_t)at;
    uint32_t h = 0x811c9dc5u;
    for (uint32_t i = 0; i < n; i++) h = (h ^ p[i]) * 0x01000193u;
    return h;
}

static int jump(uint32_t at, void *to)
{
    uintptr_t pg = at & ~0xfffu, len = (at + 8 - pg + 0xfff) & ~0xfffu;
    if (syscall(SYS_mprotect, pg, len, PROT_READ | PROT_WRITE | PROT_EXEC)) return -1;
    volatile uint32_t *f = (volatile uint32_t *)(uintptr_t)at;
    f[1] = (uint32_t)(uintptr_t)to;
    f[0] = 0xe51ff004;                          /* ldr pc, [pc, #-4] */
    syscall(SYS_mprotect, pg, len, PROT_READ | PROT_EXEC);
    syscall(0x0f0002, pg, pg + len, 0);         /* __ARM_NR_cacheflush */
    return 0;
}

/* from phook.c's background hook, once, after pstop_start(). stop: pstop.c is there, whose place calls pzoom_stopped */
HIDDEN void pzoom_start(int stop);
void pzoom_start(int stop)
{
    static int started;
    if (started) return;
    started = 1;
    static const struct { uint32_t at, n, fnv; } FN[] = {
        { TB_INDEX, 28, 0x208e6dc1 }, { POSITION, 40, 0xf4315e4e }, { 0x3e364u, 24, 0x345b1f52 }, { ZOOM_TB, 116, 0xdec7be41 },
        { SET_DATA, 64, 0x74eb85b3 }, { SITE - 20, 32, 0x3fa0db47 }, { ALLOC, 64, 0x79ef2f6c }, { FREE, 64, 0xc6bea89a },
        { FILL, 64, 0xe9c6bd23 }, { REWINDOW, 68, 0x37714fa0 }, { RATE_FN, 16, 0xabd75cad }, { LA_ON, 12, 0xbc41ce10 },
    };
    for (unsigned i = 0; i < sizeof FN / sizeof FN[0]; i++)
        if (fnv1a(FN[i].at, FN[i].n) != FN[i].fnv) {
            phook_report_at("zoom", "stock", "the code at ", FN[i].at, " differs: Zoom stretches the picture's points");
            return;
        }
    /* (these functions are asked by several threads: eight bytes each, before the scope's threads need them again
     * in a hurry; the first instruction goes in last) */
    if (!stop || jump(TB_INDEX, (void *)tb_index) || jump(POSITION, (void *)position) || jump(RATE_FN, (void *)points_rate) || pla_call_hook(SITE, VENEER, (void *)zoom_set)) {
        phook_report("zoom", "stock", "no room for the jump: Zoom stretches the picture's points");
        return;
    }
    g_on = 1;
    phook_report("zoom", "on", "a stopped record's Zoom window is read out of the memory");
}
