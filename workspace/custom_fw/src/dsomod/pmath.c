// SPDX-License-Identifier: GPL-2.0-or-later
/* pmath.c - nograb.so: Math's trace in integers, and the FFT's average
 * (phoenix 20250418 only; docs/PHOENIX_HOOKS.md, "Math and the FFT").
 *
 * phoenix works Math out in math_helper_process_data (0x5ef5c), once a frame
 * in the acquisition thread, all of it in doubles, on a CPU without a floating
 * point unit: several divisions a point for + - x /, and an FFT of 2048
 * points. pcover.c has a jump at that function already; what it lets through
 * comes here first. The settings are asked for with phoenix's own functions,
 * the results are the same (imath.h, tests/math).
 *
 * Left to phoenix: Auto Set's own use of the FFT (it reads the trace and
 * changes settings), and numbers imath.h refuses.
 *
 * The average (Math menu, FFT, "Average"; dsomod fft average N) is one of
 * powers, a line's mean stays what it is and the noise becomes a smooth floor.
 * It begins again with another source, window, V/div or sample rate, and a
 * stopped scope keeps what it has.
 */
#include <fcntl.h>
#include <limits.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#define HIDDEN __attribute__((visibility("hidden")))
#pragma GCC visibility push(hidden)
#define SFFT_CORE
#include "sfft.c"
#pragma GCC visibility pop
#include "imath.h"

void phook_report(const char *name, const char *state, const char *detail) HIDDEN;
void phook_report_at(const char *name, const char *state, const char *pre, uint32_t at, const char *post) HIDDEN;

#define FFT_CONF   "/etc/dsomod/fft.conf"
#define STATS      "/tmp/dsomod-math.stats"

#define MATH       0x5ef5cu             /* (pcover.c compares it, whole) */
#define ON         0x996d98u            /* u8 */
#define AUTOSET    0x996d90u            /* u8: Auto Set works with the FFT now */
#define OP         0x996d9cu            /* int: + - x / FFT */
#define BASE       0x996da0u            /* int: the vertical position, codes */
#define FFT_VOLTS  0x996da8u            /* u8: V/div of the FFT in Vrms */
#define SRC_A      0x996daau            /* u16 */
#define SRC_B      0x996dacu
#define FFT_SRC    0x996db8u
#define FFT_UNIT   0x996dbau            /* s16: 0 Vrms, else dB */
#define FFT_WIN    0x996dbcu            /* u16 */
#define FFT_DB     0x996dd4u            /* int: dB/div, an index into ... */
#define DB_TABLE   0xca878u             /* ... u8[7]: 1 2 5 10 20 50 100 */
#define GAINS      0xd24d8u             /* double[6]: the windows' coherent gains */
#define WINDOW     0x952c8u             /* void (int window, int n): fills WIN_TABLE */
#define WIN_TABLE  0x9ccf48u            /* double[2048], * 1024 */
#define PROBE_IDX  0x4024cu             /* void (int *index, int ch, int now) */
#define PROBE      0x4026cu             /* void (uint32_t *factor, int ch, int index) */
#define VDIV       0x3fa3cu             /* void (int64_t *uV, int ch, int now) */
#define OFFSET     0x3f86cu             /* int (int ch, int now): codes */
#define SCALE      0x5eb78u             /* int64_t (int m, int op, int unit): Math's V/div, uV */
#define FFT_SCALE  0x5e7ccu             /* int64_t (int index, int op, int unit, int ch) */
#define RATE       0x98dd48u            /* double: the points' sample rate */
#define RUNNING    0x98d164u            /* u8 */
#define CENTER     0x996dc0u            /* double: the FFT's centre frequency, Hz */
#define NOTIFY     0x41d68u             /* model_notify(listeners, name, value) */
#define LISTEN     0x41c14u             /* int model_add_listener(listeners, name, {function, argument}) */
#define SETUPS     0x714c8u             /* setup_get_listeners */
#define MATH_L     0x996e28u            /* Math's listeners */
#define ACQ_RATE   0x57cc0u             /* double (void): the record's sample rate */
#define F_POINTS   0x1ba                /* frame, u16 */

#define U8(a)  (*(const volatile uint8_t *)(uintptr_t)(a))
#define U16(a) (*(const volatile uint16_t *)(uintptr_t)(a))
#define I32(a) (*(const volatile int32_t *)(uintptr_t)(a))

int pcover_stock_math(int16_t *, uint32_t *, const int16_t *, const int16_t *, const char *) HIDDEN;

static int g_on;
static volatile int g_stock;            /* the setting MATH=phoenix: to compare */
static volatile struct { int ours, op; uint32_t n, us, most; } g_stat;
static volatile int g_avg = 1;          /* frames in the average */
static volatile int g_have;             /* so many are in it */
static im_lin_t g_a, g_b;
static im_div_t g_d;
static im_fft_t *g_f;                   /* 60 KB, from the first FFT on */
static im_mean_t *g_m;
static int g_win = -1;
static struct { int ch, win, n, run; int64_t u; double rate; } g_sig;     /* what the average is of */

static int64_t uv(int ch)                                 /* microvolts a division, the probe in it */
{
    int32_t i = 0;
    uint32_t f = 1;
    int64_t v = 0;
    ((void (*)(int32_t *, int, int))PROBE_IDX)(&i, ch, 1);
    ((void (*)(uint32_t *, int, int))PROBE)(&f, ch, i);
    ((void (*)(int64_t *, int, int))VDIV)(&v, ch, 1);
    return v * f;
}

static int fft(int16_t *out, const int16_t *x, int n)
{
    int ch = U16(FFT_SRC), win = U16(FFT_WIN), db = I32(FFT_DB), base = I32(BASE), avg = g_avg;
    if (win > 5 || db < 0 || db > 6) return 0;
    if (!g_f) {
        im_fft_t *f = calloc(1, sizeof *f);
        g_m = calloc(1, sizeof *g_m);
        if (!f || !g_m || sfft_init(&f->plan, IM_FFT)) { g_on = 0; return 0; }
        g_f = f;
    }
    if (g_win != win) {
        ((void (*)(int, int))WINDOW)(win, IM_FFT);
        im_window(g_f, (const double *)(uintptr_t)WIN_TABLE);
        g_win = win;
    }
    int64_t u = uv(ch), full = ((int64_t (*)(int, int, int, int))FFT_SCALE)(U8(FFT_VOLTS), 4, 0, ch);
    double rate = *(const volatile double *)(uintptr_t)RATE;
    if (u <= 0 || full <= 0) return 0;
    /* phoenix makes the stopped picture with other ends of the record: not a
     * new signal. Run is one */
    int run = U8(RUNNING);
    if (g_sig.ch != ch || g_sig.win != win || g_sig.u != u || g_sig.rate != rate || (run && (g_sig.n != n || !g_sig.run)) || avg < 2) g_m->n = 0;
    g_sig.ch = ch; g_sig.win = win; g_sig.u = u; g_sig.rate = rate; g_sig.n = n; g_sig.run = run;
    if (avg > 1 && g_m->n && !run) im_mean_out(g_f, g_m);       /* the same record once more */
    else {
        im_fft(g_f, x, n, ((int (*)(int, int))OFFSET)(ch, 1));
        if (avg > 1) im_mean(g_f, g_m, avg);
    }
    g_have = g_m->n;
    double k = 2 / (IM_FFT * ((const double *)(uintptr_t)GAINS)[win]);
    if ((int16_t)U16(FFT_UNIT)) im_db(out, g_f, 20 * log10(k * (double)u / 25e6), ((const uint8_t *)(uintptr_t)DB_TABLE)[db], base + 100);
    else im_volt(out, g_f, k * (double)u / (double)full, base - 25);
    return IM_BINS;
}

/* 1 = the trace is worked out, 0 = phoenix shall do it */
static int work(int16_t *out, uint32_t *points, const int16_t *x1, const int16_t *x2, const char *frame)
{
    if (!g_on || g_stock || U8(AUTOSET) || !x1) return 0;
    int op = I32(OP), n = *(const uint16_t *)(frame + F_POINTS), base = I32(BASE), r = -1;
    if (op == 4) {
        if (!(n = fft(out, x1, n))) return 0;
        *points = (uint32_t)n;
        return 1;
    }
    if (op < 0 || op > 4 || !x2) return 0;
    int a = U16(SRC_A), b = U16(SRC_B);
    int64_t ua = uv(a), ub = uv(b), U = ((int64_t (*)(int, int, int))SCALE)(0, op, 0);
    int offa = ((int (*)(int, int))OFFSET)(a, 1), offb = ((int (*)(int, int))OFFSET)(b, 1);
    if (ua <= 0 || ub <= 0 || U <= 0) return 0;
    if (op < 2) {
        im_lin(&g_a, ua, U, 1);
        im_lin(&g_b, ub, U, op ? -1 : 1);
        r = im_sum(out, x1, x2, n, offa, offb, base, &g_a, &g_b);
    } else if (op == 2) r = im_mul(out, x1, x2, n, offa, offb, base, (double)ua, (double)ub, (double)U);
    else r = im_div(out, x1, x2, n, offa, offb, base, (double)ua, (double)ub, (double)U, &g_d);
    if (r) return 0;
    *points = (uint32_t)n;
    return 1;
}

static uint32_t now_us(void)
{
    struct timespec t;
    if (syscall(SYS_clock_gettime, CLOCK_MONOTONIC, &t)) return 0;
    return (uint32_t)t.tv_sec * 1000000u + (uint32_t)t.tv_nsec / 1000u;
}

/* from pcover.c's jump, with phoenix's arguments and its return value */
HIDDEN int pmath_run(int16_t *out, uint32_t *points, const int16_t *x1, const int16_t *x2, const char *frame);
int pmath_run(int16_t *out, uint32_t *points, const int16_t *x1, const int16_t *x2, const char *frame)
{
    if (!U8(ON)) return pcover_stock_math(out, points, x1, x2, frame);
    uint32_t t = now_us();
    int ours = work(out, points, x1, x2, frame), r = ours ? 0 : pcover_stock_math(out, points, x1, x2, frame);
    t = now_us() - t;
    if (ours != g_stat.ours || I32(OP) != g_stat.op) { g_stat.n = 0; g_stat.us = 0; g_stat.most = 0; }
    g_stat.ours = ours; g_stat.op = I32(OP);
    g_stat.us += t; g_stat.n++;
    if (t > g_stat.most) g_stat.most = t;
    return r;
}

static void write_stats(void)
{
    static const char *const NAME[5] = { "add", "subtract", "multiply", "divide", "fft" };
    char b[200];
    uint32_t n = g_stat.n;
    if (!n || (unsigned)g_stat.op > 4) return;
    int l = snprintf(b, sizeof b, "op=%s by=%s frames=%u avg_us=%u max_us=%u average=%d of %d points=%d rate=%ld\n", NAME[g_stat.op], g_stat.ours ? "integer" : "phoenix",
                     (unsigned)n, (unsigned)(g_stat.us / n), (unsigned)g_stat.most, g_have, g_avg, g_sig.n, (long)g_sig.rate);
    g_stat.n = 0;                           /* (the acquisition thread adds to it meanwhile: a frame may be lost here) */
    g_stat.us = 0; g_stat.most = 0;
    int fd = syscall(SYS_open, STATS, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return;
    syscall(SYS_write, fd, b, l);
    syscall(SYS_close, fd);
}

static void tell(const char *name, void *value)
{
    ((void (*)(void *, const char *, void *))NOTIFY)((void *)(uintptr_t)MATH_L, name, value);
}

/* The FFT's centre frequency. phoenix holds it below half the sample rate, but
 * only while the FFT's menu is open, and for good: after a look at a slow time
 * base the frequency that was set is gone; with another menu open the FFT lies
 * outside the picture instead. Here: it is always inside, and what was set
 * comes back with the sample rate */
static void centre(void)
{
    static double want = -1, left = -1;
    volatile double *c = (volatile double *)(uintptr_t)CENTER;
    double now = *c, half = ((double (*)(void))ACQ_RATE)() / 2;
    if (!(half > 0)) return;
    if (now != left && !(want > half && now == (double)(int64_t)half)) want = now;  /* set by hand, SCPI or a setup; else phoenix's own limit */
    double to = want < half ? want : (double)(int64_t)half;
    left = to;
    if (to == now) return;
    *c = to;
    tell("math_fft_freq", NULL);
}

/* The vertical position: phoenix has one for all five operations, in codes. The
 * FFT's reference level and the zero of A + B have nothing to do with each
 * other: each keeps its own */
static int g_pos[2], g_setup;           /* + - x /, FFT; g_setup: 1 = a setup was loaded, 2 = Default Setup */

static void position(void)
{
    static int op = -1, last;
    int k = I32(OP) == 4, base = I32(BASE), was = g_setup;
    if (was) {
        g_setup = 0;
        if (was == 2) g_pos[0] = g_pos[1] = 0;
        op = -1;
    }
    if (op >= 0 && k != op && base == last) {               /* (another value at the same time: a program set both) */
        g_pos[op] = base;
        if (g_pos[k] != base) {
            *(volatile int32_t *)(uintptr_t)BASE = base = g_pos[k];
            tell("math_b", (void *)(uintptr_t)BASE);
        }
    }
    op = k; last = base;
}

static int on_setup(void *arg, const char *name, const void *value)
{
    (void)name; (void)value;
    g_setup = (int)(intptr_t)arg;
    return 0;
}

/* from phook.c's background hook, every frame; the settings once a second (GUI thread) */
HIDDEN void pmath_tick(void);
void pmath_tick(void)
{
    static time_t at;
    struct timespec t;
    if (!g_on) return;
    position();
    if (U8(ON) && I32(OP) == 4) centre();
    if (syscall(SYS_clock_gettime, CLOCK_MONOTONIC, &t) || t.tv_sec == at) return;
    at = t.tv_sec;
    char b[256];
    if (t.tv_sec % 3 == 0) write_stats();
    int n = 0, v = 1, stock = 0, fd = syscall(SYS_open, FFT_CONF, O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        n = syscall(SYS_read, fd, b, sizeof b - 1);
        syscall(SYS_close, fd);
    }
    b[n > 0 ? n : 0] = 0;
    const char *p = b;
    for (; p && *p; p = strchr(p, '\n'), p = p ? p + 1 : p) {
        if (!strncmp(p, "AVERAGE=", 8)) v = atoi(p + 8);
        else if (!strncmp(p, "MATH=phoenix", 12)) stock = 1;
    }
    g_stock = stock;
    g_avg = v < 1 ? 1 : v > 128 ? 128 : v;
}

static uint32_t fnv1a(uint32_t at, uint32_t n)
{
    const volatile uint8_t *p = (const volatile uint8_t *)(uintptr_t)at;
    uint32_t h = 0x811c9dc5u;
    for (uint32_t i = 0; i < n; i++) h = (h ^ p[i]) * 0x01000193u;
    return h;
}

/* from phook.c, once; cover: pcover.c's jump is in place */
HIDDEN void pmath_start(int cover);
void pmath_start(int cover)
{
    static int started;
    if (started) return;
    started = 1;
    static const struct { uint32_t at, n, fnv; } FN[] = {
        { 0x4024c, 32, 0x3099e205 },
        { 0x4026c, 20, 0x137b1ff8 },
        { 0x3fa3c, 236, 0x7468f46b },
        { 0x3f86c, 24, 0x4163f3fb },
        { 0x5eb78, 84, 0x51872b58 },
        { 0x5e7cc, 200, 0x23c217fe },
        { 0x952c8, 1136, 0xf41f39b8 },
        { 0xd24d8, 48, 0xa3ca3a0a },
        { 0xca878, 7, 0x1839e515 },
        { 0x41c14, 340, 0xe3cfcc60 },
        { 0x41d68, 112, 0xd3496734 },
        { 0x714c8, 8, 0xa58b0a46 },
        { 0x57cc0, 12, 0x737bce9e },
    };
    for (unsigned i = 0; i < sizeof FN / sizeof FN[0]; i++)
        if (fnv1a(FN[i].at, FN[i].n) != FN[i].fnv) {
            phook_report_at("math", "stock", "the code at ", FN[i].at, " differs: phoenix works Math out in floating point");
            return;
        }
    if (!cover) { phook_report("math", "stock", "no jump at Math's function (cover)"); return; }
    void *setups = ((void *(*)(void))SETUPS)();
    struct { int (*fn)(void *, const char *, const void *); void *arg; } l = { on_setup, (void *)1 }, d = { on_setup, (void *)2 };
    ((int (*)(void *, const char *, const void *))LISTEN)(setups, "setupl", &l);
    ((int (*)(void *, const char *, const void *))LISTEN)(setups, "setupd", &d);
    g_on = 1;
    phook_report("math", "on", "Math and the FFT in integers; the FFT keeps its centre frequency and has its own position");
}
