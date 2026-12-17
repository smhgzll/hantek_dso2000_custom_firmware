/* pmeas.c - the part of nograb.so that makes phoenix's time measurements
 * exact: FREQ, PERIOD, the pulse widths, the duty cycles, rise and fall time.
 *
 * phoenix counts whole samples from the first to the third crossing of the
 * middle: one period, +-1 sample. With 20 samples a period (50 MHz at 1
 * GSa/s) that is steps of 5 %, with 5 samples (200 MHz) steps of 20 %; the
 * reading jumps between them. Here the crossings are placed between the
 * samples (mexact.h), and the mean of all periods on the screen is taken when
 * they are equal; when they are not (a data signal, a burst), it is the first
 * one, as phoenix does.
 *
 * How: meas_compute_channel (0x51830) has the crossings found by 0x96ae4 -
 * for the middle, and for 90 % and 10 % when a rise or fall time is wanted -
 * and hands them to one small function for each item. 0x96ae4 jumps to
 * find(), which runs it as it is and notes the samples and the levels. The
 * eight small functions jump to the ones below, with the same arguments;
 * they answer phoenix's own way when they were not called for the crossings
 * noted last. Same errors, same units, same conditions: phoenix decides
 * whether there is a value, this only makes it finer.
 *
 * Every one of the nine functions is compared whole (FNV-1a) first: with
 * another phoenix nothing is changed.
 *
 * The counter: the points on the screen are not enough for every signal. At a
 * slow time base the sample rate can be less than twice the signal's
 * frequency: phoenix draws a clean wave of a wrong, low frequency. And of a
 * record of 40K points or more the screen gets a min/max summary, so every
 * signal faster than the pairs of it reads as half the rate of its points
 * (2.5 MHz at 50 us/div, whatever the signal is). The FPGA counts the edges
 * of both inputs at its full rate all the time (R 0x04, R 0x06: phoenix's
 * on-screen counter), so frame() reads that once a second, and FREQ and PERIOD
 * are the counter's when the wave cannot have them: when it has the very
 * frequency that the counted one folds to, or when a summary has less than
 * 8 points a period and the counter says otherwise. The widths, duty cycles
 * and edge times then have no value: they would be those of a wave that does
 * not exist.
 *
 * The alias note: in the first of the two cases the wave on the screen is
 * wrong as well, not only coarse, and a note on the screen says so, after
 * three seconds in a row. A count of noise does not pass that test. A signal
 * that folds to less than one period on the screen cannot be told.
 */
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>
#include "mexact.h"
#include "overlay.h"

#define HIDDEN __attribute__((visibility("hidden")))
HIDDEN void phook_report(const char *name, const char *state, const char *detail);
HIDDEN void phook_report_at(const char *name, const char *state, const char *pre, uint32_t at, const char *post);

/* ---- phoenix 20250418 */
static const struct { uint32_t at, n, fnv; } FN[] = {
    { 0x96ae4, 664, 0x65d4cc65 },      /* int (int *edge, char *falling, uint16_t *count, int max, short top, short base, double part, short *s, uint n) */
    { 0x97a34, 164, 0xd8dd438b },      /* frequency: int (double *out, int *edge, char *falling, uint count, double dt) */
    { 0x979a4, 144, 0x5e83d625 },      /* period: the same */
    { 0x97e2c, 128, 0xe1258540 },      /* + width: the same */
    { 0x97eac, 124, 0x3af0c127 },      /* - width: the same */
    { 0x97ce0, 168, 0xe5b48282 },      /* + duty: without dt */
    { 0x97d88, 164, 0x01f1d374 },      /* - duty: the same */
    { 0x97adc, 256, 0xe22ee653 },      /* rise: (out, 90 %: edge, falling, count, 10 %: edge, falling, uint16_t count, double dt) */
    { 0x97bdc, 260, 0xdb39641b },      /* fall: the same */
};

/* 0x96ae4 after the two instructions that the jump took (the third one uses
 * the flags of the second) */
HIDDEN int pmeas_find_rest(int *edge, char *falling, uint16_t *count, unsigned max, short top, short base, double part, const int16_t *s, unsigned n);
__asm__(".text\n.arm\n.align 2\n.hidden pmeas_find_rest\n.global pmeas_find_rest\n"
        ".type pmeas_find_rest, %function\npmeas_find_rest:\n"
        "    push {r4-r11, lr}\n    cmp r2, #0\n    ldr pc, 1f\n1:  .word 0x96aec\n");

/* what 0x96ae4 was asked for last: the middle, 90 %, 10 % */
static struct { const int *edge; const int16_t *s; unsigned n; int top, base, e0, e1; } g_f[3];
static mx_t g_mx;
static int g_mx_ok;                    /* g_mx is g_f[0]'s */

static int find(int *edge, char *falling, uint16_t *count, unsigned max, short top, short base, double part, const int16_t *s, unsigned n)
{
    int rc = pmeas_find_rest(edge, falling, count, max, top, base, part, s, n), k = part > 0.8 ? 1 : part < 0.2 ? 2 : 0;
    if (k == 0) g_mx_ok = 0;
    g_f[k].edge = rc ? (void *)0 : edge;
    if (rc) return rc;
    g_f[k].s = s; g_f[k].n = n; g_f[k].top = top; g_f[k].base = base;
    g_f[k].e0 = edge[0]; g_f[k].e1 = edge[1];
    return 0;
}

static int mine(int k, const int *edge)
{
    return g_f[k].edge && edge == g_f[k].edge && edge[0] == g_f[k].e0 && edge[1] == g_f[k].e1;
}

static const mx_t *exact(const int *edge)
{
    if (!mine(0, edge)) return (void *)0;
    if (!g_mx_ok) {
        mx_scan(g_f[0].s, (int)g_f[0].n, (g_f[0].top + g_f[0].base) * 128, &g_mx);
        g_mx_ok = 1;
    }
    return &g_mx;
}

/* samples of one period; phoenix's: from the first to the third crossing */
static double period(const int *edge)
{
    const mx_t *m = exact(edge);
    double whole = edge[2] - edge[0];
    /* (the first crossing may be one that phoenix sees and mexact.h does not:
     * a signal that begins in the middle) */
    return m && m->period > 0 ? m->period : whole;
}

/* the first pulse of one kind; i: phoenix's place of its end in edge[] */
static double width(const int *edge, const char *falling, int high)
{
    const mx_t *m = exact(edge);
    double w = m ? (high ? m->high : m->low) : 0;
    int i = (falling[0] == 1) == !!high ? 2 : 1;
    return w > 0 ? w : edge[i] - edge[i - 1];
}

/* what frame() found for the frame that is measured now */
static struct { const int16_t *s; double count, last; } g_in[2];   /* its samples; the counter, Hz: 0 = none, or not steady */
static double g_points, g_rate;        /* points a second; samples a second */
static int g_sum;                      /* the points are a min/max summary of more samples */

/* does a wave of f Hz look like one of got Hz at this sample rate? */
static int folds(double f, double rate, double got)
{
    double r = f / rate, d;
    r -= (double)(long)(r + 0.5);
    d = (r < 0 ? -r : r) * rate;
    r = got - d;
    return (r < 0 ? -r : r) <= 0.002 * rate + 0.01 * d;
}

/* the counter's frequency when the points cannot have the signal's, or 0 */
static double counted(const int *edge)
{
    const mx_t *m = exact(edge);
    int ch = g_f[0].s == g_in[0].s ? 0 : g_f[0].s == g_in[1].s ? 1 : -1;
    if (!m || !(m->period > 0) || ch < 0 || !(g_in[ch].count > 0)) return 0;
    double f = g_in[ch].count, got = g_points / m->period;
    if (g_sum) return m->period < 8 && f > 0.45 * got && (f < 0.97 * got || f > 1.03 * got) ? f : 0;
    return f > 0.505 * g_rate && folds(f, g_rate, got) ? f : 0;
}

static int m_freq(double *out, const int *edge, const char *falling, unsigned count, double dt)
{
    if (!out) return -1;
    if (!edge || !falling || count < 3) return -2;
    if (!(dt > 0)) return -3;
    double f = counted(edge);
    *out = f > 0 ? f : 1.0 / (period(edge) * dt);
    return 0;
}

static int m_period(double *out, const int *edge, const char *falling, unsigned count, double dt)
{
    if (!out) return -1;
    if (!edge || !falling || count < 3) return -2;
    if (!(dt > 0)) return -3;
    double f = counted(edge);
    *out = f > 0 ? 1.0 / f : period(edge) * dt;
    return 0;
}

static int width_out(double *out, const int *edge, const char *falling, unsigned count, double dt, int high)
{
    if (!out) return -1;
    if (!edge || !falling || count < 2 || counted(edge) > 0) return -2;
    *out = width(edge, falling, high) * dt;
    return 0;
}

static int m_high(double *out, const int *edge, const char *falling, unsigned count, double dt)
{
    return width_out(out, edge, falling, count, dt, 1);
}

static int m_low(double *out, const int *edge, const char *falling, unsigned count, double dt)
{
    return width_out(out, edge, falling, count, dt, 0);
}

static int duty_out(double *out, const int *edge, const char *falling, unsigned count, int high)
{
    if (!out) return -1;
    if (!edge || !falling || count < 3 || counted(edge) > 0) return -2;
    *out = width(edge, falling, high) / period(edge);
    return 0;
}

static int m_duty(double *out, const int *edge, const char *falling, unsigned count)
{
    return duty_out(out, edge, falling, count, 1);
}

static int m_nduty(double *out, const int *edge, const char *falling, unsigned count)
{
    return duty_out(out, edge, falling, count, 0);
}

/* from the level of `a` to the one of `b`; whole: phoenix's samples */
static double edge_time(const int *e90, const int *e10, int up, double whole)
{
    if (!mine(1, e90) || !mine(2, e10)) return whole;
    int top = g_f[1].top, base = g_f[1].base;
    int32_t hi = base * 256 + (top - base) * 2304 / 10, lo = base * 256 + (top - base) * 256 / 10;
    double t = mx_edge(g_f[1].s, (int)g_f[1].n, up ? lo : hi, up ? hi : lo);
    return t > 0 ? t : whole;
}

/* phoenix's: the first crossing of one kind in `a`, then the first one of
 * the same kind after it in `b` */
static int edge_out(double *out, const int *a, const char *af, unsigned an, const int *b, const char *bf, unsigned bn, int falling, double dt, const int *e90, const int *e10)
{
    unsigned i = 0;
    if (g_f[0].edge && g_f[1].s == g_f[0].s && counted(g_f[0].edge) > 0) return -5;
    while (i < an && af[i] != falling) i++;
    if (i == an) return -5;
    for (unsigned k = 0; k < bn; k++)
        if (bf[k] == falling && (unsigned)a[i] < (unsigned)b[k]) {
            *out = edge_time(e90, e10, !falling, b[k] - a[i]) * dt;
            return 0;
        }
    return -5;
}

static int m_rise(double *out, const int *e90, const char *f90, unsigned n90, const int *e10, const char *f10, unsigned n10, double dt)
{
    n90 &= 0xffff; n10 &= 0xffff;
    if (!out) return -1;
    if (!e90 || !f90) return -2;
    if (!e10 || !f10) return -3;
    if (!n90) return -4;
    return edge_out(out, e10, f10, n10, e90, f90, n90, 0, dt, e90, e10);
}

static int m_fall(double *out, const int *e90, const char *f90, unsigned n90, const int *e10, const char *f10, unsigned n10, double dt)
{
    n90 &= 0xffff; n10 &= 0xffff;
    if (!out) return -1;
    if (!e90 || !f90) return -2;
    if (!e10 || !f10) return -3;
    if (!n90) return -4;
    return edge_out(out, e90, f90, n90, e10, f10, n10, 1, dt, e90, e10);
}

static uint32_t fnv1a(uint32_t at, uint32_t n)
{
    const volatile uint8_t *p = (const volatile uint8_t *)(uintptr_t)at;
    uint32_t h = 0x811c9dc5u;
    for (uint32_t i = 0; i < n; i++) h = (h ^ p[i]) * 0x01000193u;
    return h;
}

static int g_boxes_ok;                 /* this phoenix's list of boxes is where it should be */

/* ---- the counter and the alias note */
#define P_FRAME    0xb82b0u            /* char *(char *frame + 0x328): once for each frame, in the acquisition thread */
#define P_COUNT    0xbfa10u            /* uint64 (int ch): the counter, R 0x04 or R 0x06 */
#define P_POINTS   0x56f14u            /* int (int 1): the memory depth, points */
#define P_GATE     0x9bfff4u           /* uint16 x 2: W 0x24, 0x25 as written; 0: never, the FPGA's own 1 s */
#define P_RATE     0x98dd40u           /* double x 3: the sample rate; points a second of a frame; of one in sweep 1 */
#define P_SWEEP    0x98cbd4u           /* int */
#define P_CH       0x98c9d8u           /* + 32 ch: uint8, on */
#define P_READMODE 0x98d158u           /* int: 0 = captures with a trigger */
#define GATE_HZ    125000000.0
#define RATE_MAX   1e9                 /* one channel, up to 40K points; half of it with two */
static const struct { uint32_t at, n, fnv; } NOTE[] = {
    { P_FRAME, 1228, 0x1e25bd23 }, { P_COUNT, 156, 0x5b70f84b }, { P_POINTS, 52, 0x21fd5ce0 },
};
static struct { double f, rate; const char *hint; int ch; } g_al;  /* what the note says */
static volatile unsigned g_al_show;                        /* 0: no note, otherwise a new number for each */

/* 0xb82b0 after the two instructions that the jump took (as above) */
HIDDEN char *pmeas_frame_rest(char *p);
__asm__(".text\n.arm\n.align 2\n.hidden pmeas_frame_rest\n.global pmeas_frame_rest\n"
        ".type pmeas_frame_rest, %function\npmeas_frame_rest:\n"
        "    ldrb r3, [r0, #20]\n    cmp r3, #0\n    ldr pc, 1f\n1:  .word 0xb82b8\n");

/* a channel's samples in a frame, as meas_compute_channel gets them */
static const int16_t *samples(const char *frame, int ch, int *n)
{
    const char *buf = *(const char *const *)(frame + 0x1ac), *t = buf ? *(const char *const *)(buf + 0x24 + 4 * ch) : NULL;
    double from, len;
    if (!t) return NULL;
    const int16_t *s = *(const int16_t *const *)(t + 4);
    memcpy(&from, t + 0x20, 8);
    memcpy(&len, t + 0x28, 8);
    if (!s || !(from >= 0 && from < 65536 && len >= 16 && len <= 65536)) return NULL;
    *n = (int)len;
    return s + (int)from;
}

/* the samples in a period, 0 = no wave */
static double wave_period(const int16_t *s, int n)
{
    int lo = s[0], hi = s[0];
    for (int i = 1; i < n; i++) {
        if (s[i] < lo) lo = s[i];
        if (s[i] > hi) hi = s[i];
    }
    if (hi - lo < 4 * MX_HYST) return 0;
    mx_t m;
    mx_scan(s, n, (lo + hi) * 128, &m);
    return m.period;
}

HIDDEN void psmooth_frame(char *frame, double rate, double points, int sum);   /* psmooth.c */

static void count(char *p)
{
    static struct { int look, seen, like, hits; } c[2];
    static double rate;                        /* of the second that ends */
    static long at;
    struct timespec t;
    int on[2], hit = -1;
    memcpy(&g_rate, (const void *)P_RATE, 8);
    memcpy(&g_points, (const char *)P_RATE + (*(volatile int *)P_SWEEP == 1 ? 16 : 8), 8);
    /* (when there are more points than samples, the rest is drawn between them) */
    g_sum = g_points < 0.99 * g_rate;
    for (int i = 0; i < 2; i++) on[i] = *(volatile uint8_t *)(P_CH + 32u * (unsigned)i) != 0;
    if (g_rate != rate || g_sum) c[0].look = c[1].look = 0;
    for (int i = 0, n; i < 2; i++) {
        g_in[i].s = samples(p - 0x328, i, &n);
        if (!c[i].look || !g_in[i].s) continue;
        double got = wave_period(g_in[i].s, n);
        c[i].seen++;
        if (got > 0 && folds(g_in[i].count, g_rate, g_points / got)) c[i].like++;
    }
    if (syscall(SYS_clock_gettime, CLOCK_MONOTONIC, &t) || t.tv_sec == at) return;
    at = t.tv_sec;
    uint32_t gate = *(volatile uint16_t *)P_GATE | (uint32_t)*(volatile uint16_t *)(P_GATE + 2) << 16;
    for (int i = 0; i < 2; i++) {
        double f = on[i] ? (double)((uint64_t (*)(int))P_COUNT)(i) * (gate ? GATE_HZ / gate : 1) : 0;
        int steady = f > 0 && f < 2e9 && f <= g_in[i].last * 1.01 + 2 && f >= g_in[i].last * 0.99 - 2;
        g_in[i].last = f;
        g_in[i].count = steady ? f : 0;
        /* (a second without a frame to look at says nothing) */
        if (!c[i].look || !steady || (c[i].seen && 2 * c[i].like < c[i].seen)) c[i].hits = 0;
        else if (c[i].seen && c[i].hits < 3) c[i].hits++;
        c[i].look = steady && !g_sum && g_rate > 0 && f > 0.505 * g_rate && *(volatile int *)P_READMODE == 0;
        c[i].seen = c[i].like = 0;
        if (!c[i].look) c[i].hits = 0;
        if (c[i].hits == 3 && hit < 0) hit = i;
    }
    rate = g_rate;
    if (hit < 0) { g_al_show = 0; return; }
    int two = on[0] && on[1], deep = ((int (*)(int))P_POINTS)(1) > 40000;
    const char *hint = deep ? "choose 4K or 40K memory" : rate < (two ? 0.495 : 0.99) * RATE_MAX ? "use a faster time base" :
                       two ? "switch one channel off" : "the scope's limit";
    if (!g_al_show || g_al.ch != hit || g_al.rate != rate || g_al.hint != hint ||
        g_al.f > g_in[hit].count * 1.001 || g_al.f < g_in[hit].count * 0.999) {
        static unsigned number;
        g_al_show = 0;
        __sync_synchronize();
        g_al.f = g_in[hit].count; g_al.rate = rate; g_al.hint = hint; g_al.ch = hit;
        __sync_synchronize();
        g_al_show = ++number ? number : ++number;
    }
}

/* the points are in the frame, nothing is measured yet: count() looks at
 * them as they were captured, then the smoothing has its turn */
static char *frame(char *p)
{
    count(p);
    psmooth_frame(p - 0x328, g_rate, g_points, g_sum);
    return pmeas_frame_rest(p);
}

/* 449 MHz, 2.50 MSa/s */
static void si(char *b, size_t n, double f, const char *unit)
{
    static const char P[][2] = { "", "k", "M", "G" };
    int k = 0;
    while (f >= 999.5 && k < 3) { f /= 1000; k++; }
    int d = f < 9.995 ? 2 : f < 99.95 ? 1 : 0, m = d == 2 ? 100 : d ? 10 : 1, v = (int)(f * m + 0.5);
    if (v % m) snprintf(b, n, "%d.%0*d %s%s", v / m, d, v % m, P[k], unit);
    else snprintf(b, n, "%d %s%s", v / m, P[k], unit);
}

/* the note to draw now, or NULL; from povl.c for each frame it draws (GUI
 * thread). After Stop it stays: the wave on the screen is still that one.
 * ALIAS_FILE has its text, or nothing (for scripts and check_screens.py). */
#define ALIAS_FILE "/tmp/dsomod-alias"
static void note_file(const ovl_panel_t *p)
{
    char b[2 * OVL_COLS + 4];
    int n = p ? snprintf(b, sizeof b, "%s\n%s\n", p->line[0].text, p->line[1].text) : 0;
    int fd = syscall(SYS_open, ALIAS_FILE, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return;
    if (n > 0) syscall(SYS_write, fd, b, n);
    syscall(SYS_close, fd);
}

HIDDEN int pspec_top(void);
HIDDEN const ovl_panel_t *pmeas_note(void)
{
    static ovl_panel_t p;
    static unsigned shown;
    unsigned want = g_al_show;
    if (want && !*(volatile uint8_t *)(P_CH + 32u * (unsigned)g_al.ch)) want = 0;
    if (want == shown) return want && pspec_top() <= 0 ? &p : NULL;
    shown = want;
    if (!want) { note_file(NULL); return NULL; }
    char f[32], r[32];
    si(f, sizeof f, g_al.f, "Hz");
    si(r, sizeof r, g_al.rate, "Sa/s");
    p.corner = OVL_TC;
    p.box = OVL_BOX_DIM;
    p.style = OVL_ST_PROP;
    p.nlines = 2;
    p.line[0].rgb = (OC_WARN + 1u) << 24 | 0xf2c94c;
    p.line[1].rgb = (OC_TEXT + 1u) << 24 | 0xd8dee9;
    snprintf(p.line[0].text, OVL_COLS, "Not the real wave: CH%d has %.14s", (g_al.ch & 1) + 1, f);
    snprintf(p.line[1].text, OVL_COLS, "%.12s is too slow: %s", r, g_al.hint);
    note_file(&p);
    return pspec_top() <= 0 ? &p : NULL;
}

static int jump(uint32_t at, void *to)
{
    uintptr_t pg = at & ~0xfffu, len = (at + 8 - pg + 0xfff) & ~0xfffu;
    if (syscall(SYS_mprotect, pg, len, PROT_READ | PROT_WRITE | PROT_EXEC)) return -1;
    volatile uint32_t *f = (volatile uint32_t *)(uintptr_t)at;
    f[1] = (uint32_t)(uintptr_t)to;
    f[0] = 0xe51ff004;                         /* ldr pc, [pc, #-4] */
    syscall(SYS_mprotect, pg, len, PROT_READ | PROT_EXEC);
    syscall(0x0f0002, pg, pg + len, 0);        /* __ARM_NR_cacheflush */
    return 0;
}

static void note_start(void)
{
    for (unsigned i = 0; i < sizeof NOTE / sizeof NOTE[0]; i++)
        if (fnv1a(NOTE[i].at, NOTE[i].n) != NOTE[i].fnv) {
            phook_report_at("alias_note", "stock", "the function at ", NOTE[i].at, " differs: the counter is not read, no note");
            phook_report("smooth", "off", "the place for it was not found in this phoenix");
            return;
        }
    if (jump(P_FRAME, (void *)frame)) {
        phook_report("alias_note", "stock", "no write access to the code pages");
        phook_report("smooth", "off", "no write access to the code pages");
        return;
    }
    phook_report("alias_note", "on", "FREQ and PERIOD from the counter, and a note, when the points are too few for the signal");
    phook_report("smooth", "on", "CH1 and CH2 menus: Smooth, Level, Spikes; before the measurements, not in the record");
}

/* ---- the boxes on the screen */
#define M_ON    0x98ce90u              /* int: measurements on */
#define M_ALL   0x98ce94u              /* int: all of one channel (a table), not the boxes */
#define M_BOXES 0x98ced0u              /* int count, then {int ch, int item} each, 4 at most */
#define M_MASK  0x98d060u              /* uint64 for each channel: the items worked out */
HIDDEN void menuext_say(const char *msg);

/* Once a second, GUI thread.
 *  - phoenix works out the items in its masks and shows the ones in its
 *    list. :MEASure:ADISplay OFF takes the table off the screen and leaves
 *    its masks: the boxes of the other channel show ***** from then on (its
 *    own menu sets them again). The items of the boxes are put back in.
 *  - the Measure key, pressed again while its menu is open, switches all
 *    measurements off without a word; the next thing seen is a scope that
 *    does not measure. */
HIDDEN void pmeas_tick(void);
HIDDEN void pmeas_tick(void)
{
    static long at;
    static int was;
    struct timespec t;
    if (syscall(SYS_clock_gettime, CLOCK_MONOTONIC, &t) || t.tv_sec == at || g_boxes_ok <= 0) return;
    at = t.tv_sec;
    int on = *(volatile int *)M_ON != 0, all = *(volatile int *)M_ALL != 0, n = *(volatile int *)M_BOXES;
    if (was && !on && (all || n > 0)) menuext_say("Measurements off. The Measure key shows them again");
    was = on;
    if (!on || all || n < 1 || n > 4) return;
    for (int i = 0; i < n; i++) {
        const volatile int *b = (const volatile int *)(uintptr_t)(M_BOXES + 4u + 8u * (unsigned)i);
        unsigned ch = (unsigned)b[0], item = (unsigned)b[1];
        if (ch < 4 && item < 64) *(volatile uint32_t *)(uintptr_t)(M_MASK + 8u * ch + item / 32 * 4) |= 1u << item % 32;
    }
}

/* called by phook.c from the GUI thread once phoenix draws */
HIDDEN void pmeas_start(void)
{
    static int started;
    static void *const NEW[] = { find, m_freq, m_period, m_high, m_low, m_duty, m_nduty, m_rise, m_fall };
    if (started) return;
    started = 1;
    note_start();
    for (unsigned i = 0; i < sizeof FN / sizeof FN[0]; i++)
        if (fnv1a(FN[i].at, FN[i].n) != FN[i].fnv) {
            phook_report_at("meas_exact", "stock", "the function at ", FN[i].at, " differs: phoenix's own time measurements");
            return;
        }
    for (unsigned i = 0; i < sizeof FN / sizeof FN[0]; i++)
        if (jump(FN[i].at, NEW[i])) {          /* (the first one, or none) */
            phook_report("meas_exact", "stock", "no write access to the code pages");
            return;
        }
    g_boxes_ok = 1;                            /* (the same file: its variables have their places) */
    phook_report("meas_exact", "on", "frequency, period, widths, duty, rise and fall between the samples");
}
