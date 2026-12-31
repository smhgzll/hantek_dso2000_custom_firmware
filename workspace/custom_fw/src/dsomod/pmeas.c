/* pmeas.c - the part of nograb.so that makes phoenix's measurements exact:
 * FREQ, PERIOD, the pulse widths, the duty cycles, rise and fall time, and
 * the levels VTOP, VBASE, VMID and VAMP with overshoot and preshoot (levels()
 * below).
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
 * Every one of these functions is compared whole (FNV-1a) first: with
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
 * frequency that the counted one folds to, when the count is too fast for the
 * points and steady as a clock (mx_too_fast), or when a summary has less than
 * 8 points a period and the counter says otherwise. The widths, duty cycles
 * and edge times then have no value: they would be those of a wave that does
 * not exist.
 *
 * The alias note: in the first two of these cases the wave on the screen is
 * wrong as well, not only coarse, and a note on the screen says so, after
 * three seconds in a row. A count of noise does not pass that test.
 *
 * Scan and Roll (100 ms/div and slower): while the trace is being written
 * phoenix measures nothing but the samples of its last read, 32 to a few
 * hundred of 4000, so every value jumps. filled() says which samples the
 * screen shows: all of them are measured, here_only() keeps the edges to the
 * longer side of the place where a scan writes, because the wave breaks there.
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
#include "tlevel.h"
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
    { 0x96924, 448, 0xb345baa6 },      /* levels: int (int16_t high[5], int16_t low[5], int 5, int16_t *s, uint n) */
    { 0x96d90, 732, 0x820dc08b },      /* the crossings from the end: as 0x96ae4 */
    { 0x978fc, 168, 0xeb78a3a0 },      /* (max - top) / (top - base): int (double *out, int16_t *high, int16_t *low, int 5) */
    { 0x97854, 168, 0xccaf312f },      /* (base - min) / (top - base): the same */
    { 0x53100, 2860, 0x873d7375 },     /* the delays between two channels: two() (with the address that it loads) */
    { 0xb7ce4, 144, 0x4e740baa },      /* the DVM box's frequency up to 2 kHz: double (int ch) */
    { 0x51830, 6096, 0x7f209c2d },     /* meas_compute_channel, which calls them all (only looked at, as the rest) */
    { 0x50e2c, 376, 0xf1dbb49a },      /* statistics: void (void *place, double value) */
    { 0x56a7c, 12, 0xe70f145e },       /* int (void): the scope runs */
    { 0xbf4a4, 152, 0x931be179 },      /* int (int reg, uint64_t *): four FPGA registers at once */
};

/* 0x96ae4 after the two instructions that the jump took (the third one uses
 * the flags of the second) */
HIDDEN int pmeas_find_rest(int *edge, char *falling, uint16_t *count, unsigned max, short top, short base, double part, const int16_t *s, unsigned n);
__asm__(".text\n.arm\n.align 2\n.hidden pmeas_find_rest\n.global pmeas_find_rest\n"
        ".type pmeas_find_rest, %function\npmeas_find_rest:\n"
        "    push {r4-r11, lr}\n    cmp r2, #0\n    ldr pc, 1f\n1:  .word 0x96aec\n");

/* 0x96d90 begins with the same two */
HIDDEN int pmeas_back_rest(int *edge, char *falling, uint16_t *count, unsigned max, short top, short base, double part, const int16_t *s, unsigned n);
__asm__(".text\n.arm\n.align 2\n.hidden pmeas_back_rest\n.global pmeas_back_rest\n"
        ".type pmeas_back_rest, %function\npmeas_back_rest:\n"
        "    push {r4-r11, lr}\n    cmp r2, #0\n    ldr pc, 1f\n1:  .word 0x96d98\n");

/* ---- Scan and Roll: what the screen shows */
#define P_READMODE 0x98d158u           /* int: 0 = captures with a trigger, 1 roll, 2 scan */
#define P_RING     0x98dd60u           /* phoenix's buffer of both (pkeep.c) */
#define P_RING_ALL (P_RING + 0x7d08u)  /* int: its length, 4000 */
#define P_RING_FULL (P_RING + 0x7d18u) /* int: written to its end at least once */
#define SLOW_SITE  0x5d638u            /* its call for Scan and Roll in 0x5d03c */
#define SLOW_PAGE  0x8000u             /* ppace.c's */
int pla_call_hook(uint32_t site, uint32_t page, void *to) HIDDEN;      /* pla.c */

static const char *g_frame;            /* the one being measured */
static struct { const int16_t *s; } g_wrote[2];            /* per channel: the first sample of the sweep before, behind the newest one, or NULL */

/* the samples from, to of the drawn part (lo to hi) that were taken; at: the first one of the sweep before, or 0 */
static void filled(const char *frame, int lo, int hi, int *from, int *to, int *at)
{
    int mode = *(volatile int *)P_READMODE, w = *(const uint16_t *)(frame + 0x1b4), full = *(volatile int *)P_RING_FULL;
    *from = lo; *to = hi; *at = 0;
    if (mode == 1 && !full) {                                  /* a roll fills from the right */
        int first = *(volatile int *)P_RING_ALL - w;
        if (first > lo) *from = first < hi ? first : hi;
    } else if (mode == 2 && w + 1 < hi) {
        if (!full) *to = w + 1 > lo ? w + 1 : lo;
        else if (w + 1 > lo) *at = w + 1;
    }
}

/* the longer side of the break, when there is one in s[0..n) */
static int here_only(const int16_t **s, int n)
{
    for (int i = 0; i < 2; i++) {
        const int16_t *b = g_wrote[i].s;
        if (!b || b <= *s || b >= *s + n) continue;
        int left = (int)(b - *s);
        if (left >= n - left) return left;
        *s = b;
        return n - left;
    }
    return n;
}

/* the arguments of phoenix's call: r0 to r3 */
static void slow_args(uint32_t *r) __attribute__((used, noinline));
static void slow_args(uint32_t *r)
{
    double lo, len;
    if (r[0] > 1 || !g_frame) return;
    const char *buf = *(const char *const *)(g_frame + 0x1ac), *t = buf ? *(const char *const *)(buf + 0x24 + 4 * r[0]) : (void *)0;
    if (!t || !*(const int16_t *const *)(t + 4)) return;
    memcpy(&lo, t + 0x20, 8);
    memcpy(&len, t + 0x28, 8);
    if (!(lo >= 0 && len >= 16 && lo + len <= 4000)) return;
    int from, to, at;
    filled(g_frame, (int)lo, (int)lo + (int)len, &from, &to, &at);
    r[1] = (uint32_t)(uintptr_t)(*(const int16_t *const *)(t + 4) + from);
    r[2] = (uint32_t)(to - from);
    r[3] = (uint32_t)from;
}
HIDDEN void pmeas_slow(void);
__asm__(".text\n.arm\n.align 2\n.hidden pmeas_slow\n.global pmeas_slow\n.type pmeas_slow, %function\npmeas_slow:\n"
        "    push {r0-r3, ip, lr}\n    mov r0, sp\n    bl slow_args\n    pop {r0-r3, ip, lr}\n    ldr pc, 1f\n1:  .word 0x51830\n");

/* The levels. phoenix takes the fifth highest and fifth lowest point for top and
 * base, so five points of ringing make them the same as max and min, and
 * between max and min it looks for the 10 %, 50 % and 90 %. mx_levels() finds
 * where the wave rests. For overshoot and preshoot phoenix takes the levels again,
 * of a piece around one edge, and the two of a falling edge are each other's. */
static struct { const int16_t *s; int n, shot; mx_lv_t v; double shoot[4]; } g_lv;
static int g_falls;                    /* the piece asked for last goes down */

static int levels(int16_t *high, int16_t *low, int k, const int16_t *s, unsigned n)
{
    if (!high || !low) return -1;
    if (!s) return -2;
    if (k < 5 || k > 10) return -3;
    if (n < 21) return -4;
    mx_lv_t v;
    if ((char *)low - (char *)high == 12) {                 /* (its places on the stack) the whole wave */
        mx_levels(s, (int)n, &v);
        g_lv.s = s; g_lv.n = (int)n; g_lv.v = v; g_lv.shot = 0;
    } else {
        v = g_lv.v;
        if (s < g_lv.s || s + n > g_lv.s + g_lv.n) mx_levels(s, (int)n, &v);
        g_falls = 2 * s[0] > v.top + v.base;
        for (unsigned i = 0; i < n; i++) {
            if (!i || s[i] > v.max) v.max = s[i];
            if (!i || s[i] < v.min) v.min = s[i];
        }
    }
    for (int i = 0; i < k; i++) { high[i] = (int16_t)v.max; low[i] = (int16_t)v.min; }
    high[k - 1] = (int16_t)v.top;
    low[k - 1] = (int16_t)v.base;
    return 0;
}

/* max and min were meant as the levels */
static void rest_levels(short *top, short *base, const int16_t *s, unsigned n)
{
    if (s != g_lv.s || (int)n != g_lv.n || *top != g_lv.v.max || *base != g_lv.v.min) return;
    *top = (short)g_lv.v.top;
    *base = (short)g_lv.v.base;
}

static int back(int *edge, char *falling, uint16_t *count, unsigned max, short top, short base, double part, const int16_t *s, unsigned n)
{
    rest_levels(&top, &base, s, n);
    return pmeas_back_rest(edge, falling, count, max, top, base, part, s, n);
}

/* what 0x96ae4 was asked for last: the middle, 90 %, 10 % */
static struct { const int *edge; const int16_t *s; unsigned n; int top, base, e0, e1, made; } g_f[3];
static mx_t g_mx;
static int g_mx_ok;                    /* g_mx is g_f[0]'s */
static struct { int ok, t; double period; } g_times;      /* the last mx_times() of g_f[0] */
static int g_made;                     /* g_f[0]'s edges are made up: see find() */
static int g_few;                      /* made up for a slow wave with fewer than 3 crossings: see few_edges() */
static double counted(const int *edge);
static double few_edges(void);
static void note_wave(const int16_t *s, unsigned n, int level);

#define SMALLEST 16                    /* codes: the smallest wave with RISE and FALL (made-up sines with noise: 8 % rms) */

static int find(int *edge, char *falling, uint16_t *count, unsigned max, short top, short base, double part, const int16_t *s, unsigned n)
{
    rest_levels(&top, &base, s, n);
    const int16_t *all = s;
    n = (unsigned)here_only(&s, (int)n);
    int off = (int)(s - all);
    int rc = pmeas_find_rest(edge, falling, count, max, top, base, part, s, n), k = part > 0.8 ? 1 : part < 0.2 ? 2 : 0;
    if (k == 0) g_mx_ok = g_made = g_few = g_times.ok = 0;
    g_f[k].edge = rc ? (void *)0 : edge;
    if (rc) return rc;
    g_f[k].s = s; g_f[k].n = n; g_f[k].top = top; g_f[k].base = base; g_f[k].made = 0;
    if (k == 0) note_wave(s, n, (top + base) * 128);
    /* phoenix's crossing goes 4 codes past the level: a sine below 45 codes (1.8
     * divisions) does not do that at 10 % and 90 %, and has no RISE and FALL. One
     * crossing made up here lets phoenix ask for them; mx_edge() needs no 4 codes */
    if (k && !*count && max >= 1 && n >= 16 && top - base >= SMALLEST) {
        edge[0] = 0; falling[0] = 0; *count = 1;
        g_f[k].made = 1;
    }
    g_f[k].e0 = edge[0]; g_f[k].e1 = edge[1];
    /* phoenix asks for a frequency only when there are three crossings. A
     * signal that the sample rate folds to a line has none: it gets three, so
     * that the counter is asked */
    if (k == 0 && *count < 3 && max >= 3 && n >= 16) {
        int was[3] = { edge[0], edge[1], edge[2] };
        for (int i = 0; i < 3; i++) edge[i] = (int)(n - 1) * i / 2;
        g_f[0].e0 = edge[0]; g_f[0].e1 = edge[1];
        int made = counted(edge) > 0, few = !made && few_edges() > 0;
        if (made || few) {
            for (int i = 0; i < 3; i++) falling[i] = i & 1;
            *count = 3;
            g_made = made;
            g_few = few;
        } else {
            for (int i = 0; i < 3; i++) edge[i] = was[i];
            g_f[0].e0 = was[0]; g_f[0].e1 = was[1];
        }
    }
    if (off) {                         /* phoenix counts from the first sample that it gave */
        for (unsigned i = 0; i < *count && i < max; i++) edge[i] += off;
        g_f[k].e0 = edge[0]; g_f[k].e1 = edge[1];
    }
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

#define RATE_MAX   1e9                 /* one channel, up to 40K points; half of it with two */

/* what frame() found for the frame that is measured now */
static struct {
    const int16_t *s;                  /* its samples */
    int n;
    int sure;                          /* sure: the counts of some seconds are one clock's, not noise */
    int clock;                         /* sure, or the clock it was up to 6 s ago: the counters start anew after a change */
    double count, last;                /* the counter, Hz: 0 = none, or not steady */
    double rough;                      /* its last value that was not 0, for 3 s: so many edges at least */
    double twice;                      /* the count when it is the one of the second before, too; else 0 */
} g_in[2];
/* the counter against the frames (mexact.h mx_count_vs_frame), each channel: the last frame's crossings
 * of the counter's level and band, r in t seconds (ok: of a frame that could be looked at), the most of
 * the second's frames; over: in the second that ended the counter counted more than the frames could
 * have (noise on the edges, faster than the points): Auto widens the band for that (ptrig.c, counters()) */
static struct { int r, ok, most, frames, over; double t; } g_cross[2];
static double g_points, g_rate;        /* points a second; samples a second */
static int g_sum;                      /* the points are a min/max summary of more samples */

static struct { int n, like, low; double f, sum, seems, top; } g_quick[2];    /* quick(): how fast the wave on the screen is, without the counter */

static int channel_of(const int16_t *s) { return s == g_in[0].s ? 0 : s == g_in[1].s ? 1 : -1; }

static double counted_of(int ch, const mx_t *m)
{
    if (!m || ch < 0) return 0;
    double f = g_in[ch].count;
    /* (a signal that the counter sees, but not steadily, for instance with another one on it: a slower record has
     * it folded all the same, and nobody knows its frequency) */
    if (!(f > 0) || !g_in[ch].clock)
        if (!g_sum && g_rate < 0.495 * RATE_MAX && g_in[ch].rough > 0.505 * g_rate && !m->clean) return -1;
    if (!(f > 0)) return 0;
    /* (a wave whose periods are not alike says nothing against the clock of a moment ago) */
    if (!g_sum) return mx_too_fast(f, g_rate, g_points, g_in[ch].sure || (g_in[ch].clock && !m->steady), m) ? f : 0;
    if (!(m->period > 0)) return 0;
    double got = g_points / m->period;
    return m->period < 8 && f > 0.45 * got && (f < 0.97 * got || f > 1.03 * got) ? f : 0;
}

/* the counter's frequency when the points cannot have the signal's, or 0 */
static double counted(const int *edge)
{
    return counted_of(channel_of(g_f[0].s), exact(edge));
}

/* Fewer than 3 crossings of the middle on the screen (less than a period of a slow wave), where phoenix
 * shows no FREQ: the counter's frequency when its counts are one clock's (the same twice) and the frame
 * agrees with it, within one crossing of the counter's level and band; else 0. Not when the counter is
 * not sure: noise counted on a slow edge (docs/MEASUREMENTS.md#the-counter-against-the-frame) */
static int agrees(int ch)
{
    return ch >= 0 && g_cross[ch].ok && g_in[ch].sure && g_in[ch].count > 0 &&
           mx_count_vs_frame(g_in[ch].count, g_cross[ch].r, g_cross[ch].t, g_points) == 0;
}

static double few_edges(void)
{
    int ch = channel_of(g_f[0].s);
    return agrees(ch) ? g_in[ch].count : 0;
}

/* a wave whose period is a chance value (mexact.h): no FREQ, PERIOD, widths and DUTY. Against a row of steady periods
 * only a count that was the same twice says something: after a change of the signal it is a second or two late */
static int ragged(const int *edge)
{
    const mx_t *m = exact(edge);
    int ch = channel_of(g_f[0].s);
    return m && mx_chance(m, period(edge), g_points, g_rate, ch < 0 || g_sum ? 0 : m->steady && m->whole > 3 ? g_in[ch].twice : g_in[ch].rough);
}

/* FREQ and PERIOD: the counter's also when the wave has the same frequency
 * as well as it can be read (0.3 % below 100 kHz, mx_spread: 1 to 5 % above) and the count is one clock's. It looks at a second, the wave on the
 * screen at some periods: at 10 ns/div they are 140 ns, where 0.5 ns is 0.4 % */
static int times_of(double p);
static double divided(double f, int t, double p);
static double edge_period(const int *edge);

static double frequency(const int *edge)
{
    double f = counted(edge), got;
    if (f != 0) return f;
    if (g_few) return few_edges();
    const mx_t *m = exact(edge);
    int ch = channel_of(g_f[0].s);
    /* (by the count's samples a period: with edges lost the wave seems to have more) */
    /* (and a second hump through the counter's level: the count is a multiple of it) */
    if (m && !m->steady && ch >= 0 && g_in[ch].clock && g_in[ch].count > g_rate / 8)
    {
        int t = times_of(g_points / g_in[ch].count);
        return t > 1 ? divided(g_in[ch].count, t, g_points / g_in[ch].count) : g_in[ch].count;   /* (0: not sure, the counter as before) */
    }
    if (!m || ch < 0) return 0;
    if (!g_sum && g_in[ch].twice > 0 && (!m->steady || ragged(edge)) && mx_repeats(g_f[0].s, (int)g_f[0].n, g_points / g_in[ch].twice))
        return g_in[ch].twice;
    got = m->period > 0 ? g_points / m->period : 0;
    /* (no count to go by, and edges lost next to half the sample rate; a slower record can have it folded) */
    if (!g_in[ch].clock && !g_sum && g_rate > 0.495 * RATE_MAX && g_quick[ch].seems > 0.25 * g_rate) return g_quick[ch].seems;
    if (!g_in[ch].sure || !(g_in[ch].count > 0)) return 0;
    f = g_in[ch].count;
    /* (no steady period in the middle's edges, and theirs much faster than a sure count that the frame agrees
     * with: a ripple's, as below) */
    if (!(got > 0)) {
        double p = edge_period(edge);
        return p > 0 && g_points / p > 1.5 * f && agrees(ch) ? f : 0;
    }
    /* (a slow edge with noise on it can count more than once) */
    double off = f < 100e3 ? 0.003 : mx_spread(m->period, (int)g_f[0].n, g_f[0].top - g_f[0].base);
    /* (the middle's edges much faster than a sure count that the frame agrees with at the counter's level and
     * band: they are a ripple's or noise's on a slower wave, as a 10 MHz coupled into a 10 kHz sine at 2 us/div.
     * Not when they are slower: a second hump, below) */
    if (!(got > (1 - off) * f && got < (1 + off) * f)) return got > 1.5 * f && agrees(ch) ? f : 0;
    /* (the edges can be a second hump's, the counter's too: see edge_period()) */
    int t = times_of(g_points / f);
    return t > 1 ? divided(f, t, g_points / f) : f;
}

/* mexact.h mx_times() of this frame's wave and a period of p points, once a frame (FREQ and PERIOD) */
static int times_of(double p)
{
    if (g_sum || !g_f[0].s || !(p >= 2.5)) return 1;
    if (!g_times.ok || g_times.period != p) {
        g_times.t = mx_times(g_f[0].s, (int)g_f[0].n, p);
        g_times.period = p;
        g_times.ok = 1;
    }
    return g_times.t;
}

/* The period (points) of a wave that repeats after t periods of p points and not after one (times_of()),
 * or 0: from the crossings of a level that it goes through t times a period or once, the same each period,
 * over the part that is measured (mexact.h mx_every). The middle first, then nearer its top and its base */
static double whole_period(int t, double p)
{
    static const int PART[] = { 128, 192, 64, 224, 32 };       /* 1/256 of the way from the base to the top */
    int top = g_f[0].top, base = g_f[0].base;
    for (int i = 0; i < (int)(sizeof PART / sizeof PART[0]); i++) {
        int32_t level = base * 256 + (top - base) * PART[i];
        double v = mx_every(g_f[0].s, (int)g_f[0].n, level, t, t * p);
        if (!(v > 0)) v = mx_every(g_f[0].s, (int)g_f[0].n, level, 1, t * p);
        if (v > 0) return v;
    }
    return 0;
}

/* f counted t times a period of the wave: its frequency, or -1 when the samples do not say it. The
 * counter's f / t when theirs agrees with it (the counter knows it better), else theirs: a counter level
 * near the top of the hump misses some of them (99.3 to 99.98 MHz for twice 50). Theirs is as good as the
 * part that is measured is long: within 1e-4 over 4000 points (400 periods of 50 MHz at 500 MSa/s), within
 * 0.5 % over the 140 ns of the screen at 10 ns/div */
static double divided(double f, int t, double p)
{
    double v = whole_period(t, p);
    if (!(v > 0)) return -1;
    double r = g_points / v, d = f / t / r - 1;
    return d > -1.5e-4 && d < 1.5e-4 ? f / t : r;
}

/* the edges' period, or 0: a wave with a second hump goes through its middle twice a period, and the edges
 * have half its period (with some points a period even when they look steady: 4.6 and 5.4 points apart
 * are within a fifth). When it repeats after two (three) of them and not after one (mexact.h mx_times),
 * its period is the record's (whole_period()), or there is none */
static double edge_period(const int *edge)
{
    double p = period(edge);
    if (!exact(edge)) return p;
    int t = times_of(p);
    return t < 2 ? p : whole_period(t, p);
}

static int m_freq(double *out, const int *edge, const char *falling, unsigned count, double dt)
{
    if (!out) return -1;
    if (!edge || !falling || count < 3) return -2;
    if (!(dt > 0)) return -3;
    double f = frequency(edge);
    if (f < 0 || (!(f > 0) && (g_made || g_few || ragged(edge)))) return -2;
    double p = f > 0 ? 0 : edge_period(edge);
    if (!(f > 0) && !(p > 0)) return -2;
    *out = f > 0 ? f : 1.0 / (p * dt);
    return 0;
}

static int m_period(double *out, const int *edge, const char *falling, unsigned count, double dt)
{
    if (!out) return -1;
    if (!edge || !falling || count < 3) return -2;
    if (!(dt > 0)) return -3;
    double f = frequency(edge);
    if (f < 0 || (!(f > 0) && (g_made || g_few || ragged(edge)))) return -2;
    double p = f > 0 ? 0 : edge_period(edge);
    if (!(f > 0) && !(p > 0)) return -2;
    *out = f > 0 ? 1.0 / f : p * dt;
    return 0;
}

static int width_out(double *out, const int *edge, const char *falling, unsigned count, double dt, int high)
{
    if (!out) return -1;
    if (!edge || !falling || count < 2 || g_made || g_few || counted(edge) != 0 || ragged(edge)) return -2;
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
    if (!edge || !falling || count < 3 || g_made || g_few || counted(edge) != 0 || ragged(edge)) return -2;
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
    double whole = 0;
    if (g_f[0].edge && g_f[1].s == g_f[0].s && (g_made || counted(g_f[0].edge) != 0)) return -5;
    if (!(mine(1, e90) && g_f[1].made) && !(mine(2, e10) && g_f[2].made)) {
        while (i < an && af[i] != falling) i++;
        for (unsigned k = 0; i < an && k < bn; k++)
            if (bf[k] == falling && (unsigned)a[i] < (unsigned)b[k]) {
                whole = b[k] - a[i];
                break;
            }
    }
    /* (phoenix may find the edges at one level and, 4 codes past the other, only some) */
    whole = edge_time(e90, e10, !falling, whole);
    if (!(whole > 0)) return -5;
    /* (longer than half a fast period, or than a whole one of the counter's: not one edge of this wave) */
    int ch = channel_of(g_f[1].s);
    if (ch >= 0 && !g_sum && g_rate > 0.495 * RATE_MAX && whole * g_quick[ch].seems > 0.6 * g_points) return -5;
    if (ch >= 0 && g_in[ch].clock && whole * g_in[ch].count > g_points) return -5;
    *out = whole * dt;
    return 0;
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

/* overshoot (after an edge) and preshoot (before it) */
static int shoot(double *out, const int16_t *high, const int16_t *low, int after)
{
    if (!out) return -1;
    if (!high || !low) return -2;
    int amp = g_lv.v.top - g_lv.v.base, falls = g_falls;
    if (amp < 2 * MX_HYST || !g_lv.s) return -3;
    if (g_f[0].s >= g_lv.s && g_f[0].s < g_lv.s + g_lv.n && g_f[0].edge && (g_made || counted(g_f[0].edge) != 0)) return -3;
    if (!g_lv.shot) {
        const int16_t *s = g_lv.s;
        int n = here_only(&s, g_lv.n);
        mx_shoot(s, n, &g_lv.v, g_lv.shoot);
        g_lv.shot = 1;
    }
    if ((const char *)low - (const char *)high == 12)       /* the wave has one edge only: which? */
        falls = g_lv.shoot[MX_FALL_OVER] >= 0;
    double v = g_lv.shoot[falls ? (after ? MX_FALL_OVER : MX_FALL_PRE) : (after ? MX_RISE_OVER : MX_RISE_PRE)];
    if (v < 0) return -3;
    *out = v / amp;
    return 0;
}

static int m_over(double *out, const int16_t *high, const int16_t *low, int k) { (void)k; return shoot(out, high, low, 1); }
static int m_pre(double *out, const int16_t *high, const int16_t *low, int k) { (void)k; return shoot(out, high, low, 0); }

/* ---- the delays between the edges of two channels (FRR, FFF, FRF, FFR and the
 * ones to the last edge). phoenix subtracts the places of the first crossings, whole
 * samples: the value jumps by a period whenever one channel's first edge leaves
 * the screen before the other's. mx_delay() says what it is here. */
#define D_COUNT   0x98d09cu            /* + 24 ch: int, crossings found */
#define D_CONFIG  0x98ce90u            /* the measurements' settings: int on, all, channel ... */
#define D_STATS   0x98ce9cu            /* int: statistics on */
#define D_MASK    0x98d060u            /* uint64 for each channel: the items worked out */
#define D_PLACES  0x98cf60u            /* 64 bytes for each box */
static struct { const int16_t *s; unsigned n; int level; } g_wave[2];    /* of this frame */

HIDDEN void pmeas_two_rest(int a, int b, uint64_t mask, double rate, char *ma, char *mb);
__asm__(".text\n.arm\n.align 2\n.hidden pmeas_two_rest\n.global pmeas_two_rest\n"
        ".type pmeas_two_rest, %function\npmeas_two_rest:\n"
        "    push {r4-r11, lr}\n    ldr r6, 1f\n    ldr pc, 2f\n1:  .word 0x98ce90\n2:  .word 0x53108\n");

static void note_wave(const int16_t *s, unsigned n, int level)
{
    for (int i = 0; i < 2; i++)        /* (a measuring range is a part of the wave) */
        if (g_in[i].s && s >= g_in[i].s && s + n <= g_in[i].s + g_in[i].n) {
            g_wave[i].s = s; g_wave[i].n = n; g_wave[i].level = level;
        }
}

/* rate: points a second; mask: a's items. phoenix works out a's and gives b the
 * same with the sign turned round, which is right for FRR and FFF only: from b's
 * rising edge to a's falling one is not the reverse of a's rising to b's falling. Each
 * is worked out for itself here */
static int g_two_on;
HIDDEN int pmeas_has_two(void) { return g_two_on; }    /* for pcover.c, which would put its jump here */
HIDDEN int pcover_idle(void);
HIDDEN void pcover_record(uint32_t settings, int special);      /* pcover.c: is this record measured? */
HIDDEN int pcover_same(void);                                   /* no: it has the values of the last one */
HIDDEN void pcover_keep(int ch, const char *values);

HIDDEN int palign_moved(int ch, double *points);    /* palign.c: the independent trigger's move of this frame */
HIDDEN void palign_frame(const char *frame);
HIDDEN void palign_slope(int ch, const int16_t *s, int n, double points);    /* palign.c: which way the source goes at the trigger */

static void delays(int a, int b, uint64_t mask, double rate, char *ma, char *mb)
{
    static const struct { uint8_t item, from, to, last; } D[] = {        /* 1: up, 0: down */
        { 21, 1, 1, 0 }, { 22, 0, 0, 0 }, { 26, 1, 0, 0 }, { 27, 0, 1, 0 },
        { 28, 1, 1, 1 }, { 29, 1, 0, 1 }, { 30, 0, 1, 1 }, { 31, 0, 0, 1 } };
    mx_t m[2];
    if (a < 0 || a > 1 || b < 0 || b > 1 || !g_wave[a].s || !g_wave[b].s) { pmeas_two_rest(a, b, mask, rate, ma, mb); return; }
    if (!*(volatile int *)(D_COUNT + 24u * (unsigned)a) || !*(volatile int *)(D_COUNT + 24u * (unsigned)b)) return;
    uint32_t want = ((uint32_t)mask | *(volatile uint32_t *)(D_MASK + 8u * (unsigned)b)) & 0xfc600000u;
    if (!want || !(rate > 0)) return;
    /* the independent trigger drew a channel from another place: its edges are put back where they
     * are as captured, by that many points; with Average the time between the two is not known
     * (docs/TRIGGER_ENGINE.md) */
    double p[2];
    if (!palign_moved(a, &p[0]) || !palign_moved(b, &p[1])) return;
    for (int i = 0; i < 2; i++) {
        int ch = i ? b : a;
        mx_scan(g_wave[ch].s, (int)g_wave[ch].n, g_wave[ch].level, &m[i]);
        if (counted_of(ch, &m[i]) != 0) return;             /* the wave on the screen is not the signal's */
        mx_move(&m[i], p[i], (int)g_wave[ch].n);
    }
    for (unsigned k = 0; k < sizeof D / sizeof D[0]; k++)
        for (int i = 0; i < 2 - (a == b); i++) {
            const mx_t *f = &m[i], *g = &m[!i];
            char *to = i ? mb : ma;
            double v;
            if (!(want >> D[k].item & 1)) continue;
            if (D[k].last) {
                if (!f->n[D[k].from] || !g->n[D[k].to]) continue;
                v = (g->end[D[k].to] - f->at[D[k].from]) / 256.0;
            } else if (!mx_delay(f, D[k].from, g, D[k].to, &v)) continue;
            v /= rate;
            memcpy(to + 8 * D[k].item, &v, 8);
            *(uint32_t *)(to + 0x100) |= 1u << D[k].item;
        }
    const volatile int *c = (const volatile int *)D_CONFIG;                /* [17] + 2 i: a box's channel, item */
    if (!*(volatile int *)D_STATS || c[1] || !((int (*)(void))0x56a7c)()) return;
    for (int i = 0; i < c[16]; i++) {
        unsigned item = (unsigned)c[18 + 2 * i];
        const char *from = c[17 + 2 * i] == a ? ma : mb;
        if (item > 31 || !(0xfc600000u >> item & 1) || !(*(const uint32_t *)(from + 0x100) >> item & 1)) continue;
        double v;
        memcpy(&v, from + 8 * item, 8);
        ((void (*)(void *, double))0x50e2c)((void *)(D_PLACES + 64u * (unsigned)i), v);
    }
}

static void two(int a, int b, uint64_t mask, double rate, char *ma, char *mb)
{
    if (pcover_idle() || pcover_same()) return;             /* nobody sees or reads them, or they are in the frame already */
    delays(a, b, mask, rate, ma, mb);
    pcover_keep(a, ma);
    if (b != a) pcover_keep(b, mb);
}

/* The DVM box's frequency is the counter's above 2000; below, 1e9 / (8 N), where N is
 * the last period in 8 ns steps (R 0x20, CH2: R 0x23): one period, so noise on the slow edge of
 * a 1 kHz sine makes it 985 to 1002 Hz. The mean of the last ones (two seconds) here. */
static double one_period(int ch)
{
    static struct { uint32_t p[MX_PERIODS]; int n; } c[2];
    uint64_t v = 0;
    int keep = 0;
    if (ch < 0 || ch > 1) return 0;
    ((int (*)(int, uint64_t *))0xbf4a4)(ch ? 0x23 : 0x20, &v);
    if (!v || v > 0xf0000000u || *(volatile int *)0x98dd58) {    /* (P_TASK: Auto Set asks for this one) */
        c[ch].n = 0;
        return v ? 125e6 / (double)v : 0;
    }
    if (c[ch].n == MX_PERIODS) { c[ch].n--; memmove(c[ch].p, c[ch].p + 1, 4 * (MX_PERIODS - 1)); }
    c[ch].p[c[ch].n++] = (uint32_t)v;
    double mean = mx_mean_period(c[ch].p, c[ch].n, &keep);
    if (keep < c[ch].n) { memmove(c[ch].p, c[ch].p + c[ch].n - keep, 4 * (unsigned)keep); c[ch].n = keep; }
    return mean > 0 ? 125e6 / mean : 0;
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
#define P_GATE     0x9bfff4u           /* uint16 x 2: W 0x24, 0x25 as written; 0: never, the counters stand at 0 */
#define P_SET_GATE 0xbf9a0u            /* int (uint32 ms, int 0): writes W 0x24, 0x25 */
#define P_WRITE    0xbf6a8u            /* int (int reg, int value): an FPGA register and its copy */
#define P_REGS     0x9bffacu           /* uint16 for each W register, as written */
#define P_RATE     0x98dd40u           /* double x 3: the sample rate; points a second of a frame; of one in sweep 1 */
#define P_SWEEP    0x98cbd4u           /* int */
#define P_CH       0x98c9d8u           /* + 32 ch: uint8, on */
#define P_VDIV     2                   /*   u16 */
#define P_OFFSET   20                  /*   int, level codes */
#define P_INVERT   29                  /*   u8: the screen's codes are the FPGA's, negated */
#define P_TRIGTYPE 0x98cbd0u           /* int: 0 = Edge */
#define P_TASK     0x98dd58u           /* int: Auto Set, calibration, tests */
#define P_AUTORANGE 0x9a62f9u          /* u8 */
#define GATE_HZ    125000000.0
static const struct { uint32_t at, n, fnv; } NOTE[] = {
    { P_FRAME, 1228, 0x1e25bd23 }, { P_COUNT, 156, 0x5b70f84b }, { P_POINTS, 52, 0x21fd5ce0 },
    { P_SET_GATE, 60, 0xaa8ec765 }, { P_WRITE, 76, 0xae655917 },
};
static int g_note_ok;                                      /* all of them are the known ones */
static struct { double f, rate; const char *hint; int ch, either; } g_al;  /* what the note says; either: f or rate - f */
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
    g_wrote[ch].s = NULL;
    if (!t) return NULL;
    const int16_t *s = *(const int16_t *const *)(t + 4);
    memcpy(&from, t + 0x20, 8);
    memcpy(&len, t + 0x28, 8);
    g_wrote[ch].s = NULL;
    if (!s || !(from >= 0 && from < 65536 && len >= 16 && len <= 65536)) return NULL;
    int a = (int)from, b = a + (int)len, at;
    if (*(volatile int *)P_READMODE && b <= 4000) {
        filled(frame, a, b, &a, &b, &at);
        if (at) g_wrote[ch].s = s + at;
        if (b - a < 16) return NULL;
    }
    s += a;
    *n = here_only(&s, b - a);
    return s;
}

static void range(const int16_t *s, int n, int *low, int *high)
{
    int lo = s[0], hi = s[0];
    for (int i = 1; i < n; i++) {
        lo = s[i] < lo ? s[i] : lo;
        hi = s[i] > hi ? s[i] : hi;
    }
    *low = lo;
    *high = hi;
}

static void wave(const int16_t *s, int n, int lo, int hi, mx_t *m)
{
    *m = (mx_t){ 0 };
    if (hi - lo >= 4 * MX_HYST) mx_scan(s, n, (lo + hi) * 128, m);
}

/* where each channel's wave was in the last three seconds that had a frame, in
 * level codes as the FPGA has them; hi < lo: not known. A second in which the V/div,
 * the position or Invert changed does not count: the relays and the offset move
 * the trace for a moment */
static struct { int lo, hi; } g_env[2];
static struct { int key, changed, lo[3], hi[3]; } g_win[2];

static void envelope(int ch, int lo, int hi)
{
    const char *c = (const char *)(uintptr_t)(P_CH + 32u * (unsigned)ch);
    int neg = *(const volatile uint8_t *)(c + P_INVERT) != 0, was = lo;
    int key = (*(const volatile int *)(c + P_OFFSET) * 64 + *(const volatile uint16_t *)(c + P_VDIV)) * 2 + neg;
    if (neg) lo = -hi, hi = -was;
    if (key != g_win[ch].key) {
        for (int i = 0; i < 3; i++) g_win[ch].lo[i] = 1 << 20, g_win[ch].hi[i] = -(1 << 20);
        g_win[ch].changed = 1;
        g_win[ch].key = key;
    }
    if (g_win[ch].changed) return;
    if (lo < g_win[ch].lo[0]) g_win[ch].lo[0] = lo;
    if (hi > g_win[ch].hi[0]) g_win[ch].hi[0] = hi;
}

/* for ptrig.c: 1 = known */
HIDDEN int pmeas_env(int ch, int *lo, int *hi)
{
    if (!g_note_ok || g_env[ch].hi <= g_env[ch].lo) return 0;
    *lo = g_env[ch].lo + 128;
    *hi = g_env[ch].hi + 128;
    return 1;
}

/* A signal that is fast and small for its V/div does not reach through phoenix's band: the counter
 * then says some hundred Hz for 175 MHz (2 V/div, 1.5 Vpp, the scope just switched on), and by that
 * count nobody would make the band smaller. With a wave of 7 codes and noise on it, a band of 9 made 95 MHz of 240, and that was
 * not enough for a smaller one. So three frames of each second are looked at: a steady wave of 15 MHz or more in all
 * three, the same one, is believed when the counter says less. */
static void quick(int ch, const int16_t *s, int n, int lo, int hi)
{
    if (g_quick[ch].n >= 3 || g_sum || g_rate < 100e6 || hi - lo < 4 || hi - lo > 128) return;
    mx_t m;
    int lag = g_points > g_rate ? (int)(g_points / g_rate + 0.5) : 1, part = 160 * lag;
    double f = mx_sine(s, n < 2 * part ? n : 2 * part, lag) * (g_points / lag);
    if (!(f > 0)) {
        wave(s, n < part ? n : part, lo, hi, &m);           /* (short: one lost edge in a long row is enough for not steady) */
        f = m.steady && m.period > 0 ? g_points / m.period : 0;
    }
    if (f >= 15e6 && (!g_quick[ch].n || (f > 0.95 * g_quick[ch].f && f < 1.05 * g_quick[ch].f))) g_quick[ch].like++;
    if (!g_quick[ch].n++) g_quick[ch].f = f;
    g_quick[ch].sum += f;
}

static void quick_second(int ch)
{
    g_quick[ch].seems = g_quick[ch].n == 3 && g_quick[ch].like == 3 ? g_quick[ch].sum / 3 : 0;
    g_quick[ch].sum = 0;
    g_quick[ch].n = g_quick[ch].like = 0;
}

/* For the trigger's band: how fast the signal is at least. The highest of the last seconds: a band that is too wide
 * makes the count lower, and a lower count would make the band wider still (180 MHz with another signal on it
 * went from 171 to 96 MHz). Less than half of it for 5 s is another signal */
HIDDEN double pmeas_count(int ch) { return g_quick[ch].top; }
static void top_second(int ch)
{
    double v = g_quick[ch].seems > g_in[ch].last ? g_quick[ch].seems : g_in[ch].last;
    if (v >= g_quick[ch].top) g_quick[ch].top = v, g_quick[ch].low = 0;
    else if (v > g_quick[ch].top / 2) g_quick[ch].low = 0;
    else if (++g_quick[ch].low >= 5) g_quick[ch].top = v, g_quick[ch].low = 0;
}

static void envelope_second(int ch)
{
    int *l = g_win[ch].lo, *h = g_win[ch].hi;
    int lo = l[0] < l[1] ? l[0] : l[1], hi = h[0] > h[1] ? h[0] : h[1];
    g_env[ch].lo = lo < l[2] ? lo : l[2];
    g_env[ch].hi = hi > h[2] ? hi : h[2];
    l[2] = l[1]; l[1] = l[0]; l[0] = 1 << 20;
    h[2] = h[1]; h[1] = h[0]; h[0] = -(1 << 20);
    g_win[ch].changed = 0;
}

HIDDEN void psmooth_frame(char *frame, double rate, double points, int sum);   /* psmooth.c */

/* Auto sensitivity (ptrig.c; tl_back in tlevel.h): the band that the noise on the edge trigger's source asks
 * for, the most of a second's frames; -1: not known. Only for the channel ptrig.c watches, and only with the
 * points as captured: Average and High Resolution have less noise in them than the samples the FPGA
 * compares, and an inverted channel's codes are not the FPGA's. Nor when the counter has a clock that the
 * frames have fewer than 8 points a period of: they show something folded (the Si5351's 10 MHz at 20 us/div
 * asked for 20 codes, and its captures went either way). Also the frames' own frequency (mexact.h: one
 * period of a steady wave; 0 = not known), for the counter, which counts with the same band. The other
 * channel the same way (with Auto, for its counter: counters() below), at its counter's level, on both
 * slopes */
#define P_TRIGSRC  0x98cbd8u           /* u16: the edge's source */
#define P_LEVEL    0x98cbdcu           /* + 4 src: int, the edge level code */
#define P_SLOPE    0x98cbecu           /* u16: 0 rising, 1 falling, 2 either */
#define P_ACQ      0x98d154u           /* int: 0 normal, 1 average, 2 peak detect, 3 high resolution */
static struct { volatile int ch, need[2], fast[2]; volatile double hz[2]; int most[2], frames[2], fasts[2], waves[2]; double sum[2]; } g_noise =
    { -1, { -1, -1 }, { 0, 0 }, { 0, 0 }, { 0, 0 }, { 0, 0 }, { 0, 0 }, { 0, 0 }, { 0, 0 } };
HIDDEN void pmeas_noise_watch(int ch) { g_noise.ch = ch; }
HIDDEN int pmeas_noise(int ch) { return ch == 0 || ch == 1 ? g_noise.need[ch] : -1; }
HIDDEN double pmeas_noise_hz(int ch) { return ch == 0 || ch == 1 ? g_noise.hz[ch] : 0; }
HIDDEN int pmeas_noise_fast(int ch) { return (ch == 0 || ch == 1) && g_noise.fast[ch]; }
HIDDEN double pmeas_counter(int ch) { return ch == 0 || ch == 1 ? g_in[ch].last : 0; }
HIDDEN int pmeas_counter_sure(int ch) { return (ch == 0 || ch == 1) && g_in[ch].sure; }   /* one clock's (mx_same_clock) */
HIDDEN int pmeas_counter_over(int ch) { return (ch == 0 || ch == 1) && g_cross[ch].over; }  /* more than the frames can have */

static void noise_frame(int ch, const int16_t *s, int n)
{
    int slope = *(volatile uint16_t *)P_SLOPE, acq = *(volatile int *)P_ACQ, src = g_noise.ch;
    if (src < 0 || ch < 0 || ch > 1 || *(volatile int *)P_TRIGTYPE != 0 || *(volatile uint16_t *)P_TRIGSRC != src ||
        (ch == src && slope > 1) || (acq != 0 && acq != 2) || *(volatile uint8_t *)(P_CH + 32u * (unsigned)ch + P_INVERT) ||
        *(volatile int *)P_READMODE || !(g_points > 0)) return;
    if (g_in[ch].sure && g_in[ch].last > g_points / 8) { g_noise.fasts[ch]++; return; }
    int b;
    if (ch == src) b = tl_back(s, n, *(volatile int *)(P_LEVEL + 4u * (unsigned)ch), slope == 1, g_sum, NULL);
    else {
        int level = (((const volatile uint16_t *)(uintptr_t)P_REGS)[0x13 + 2 * ch] >> 8) - 128, f = tl_back(s, n, level, 1, g_sum, NULL);
        b = tl_back(s, n, level, 0, g_sum, NULL);
        if (f > b) b = f;
    }
    if (b < 0) return;
    if (b > g_noise.most[ch]) g_noise.most[ch] = b;
    g_noise.frames[ch]++;
    if (g_sum) return;
    mx_t m;
    int lo, hi;
    range(s, n, &lo, &hi);
    wave(s, n, lo, hi, &m);
    if (m.steady && m.period > 0) g_noise.sum[ch] += g_points / m.period, g_noise.waves[ch]++;
}

static void noise_second(void)
{
    for (int i = 0; i < 2; i++) {
        int on = g_noise.ch >= 0;
        g_noise.need[i] = on && g_noise.frames[i] ? g_noise.most[i] : -1;
        g_noise.hz[i] = on && g_noise.waves[i] ? g_noise.sum[i] / g_noise.waves[i] : 0;
        g_noise.fast[i] = on && g_noise.fasts[i] > 0;
        g_noise.most[i] = g_noise.frames[i] = g_noise.fasts[i] = g_noise.waves[i] = 0;
        g_noise.sum[i] = 0;
    }
}

static int limit(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }

/* the codes of the next frames' points, for ptrig.c: after Auto the level is put where the wave is quick */
static struct { int32_t h[256]; int ch; volatile int left; } g_codes;
HIDDEN void pmeas_codes(int ch, int frames)
{
    g_codes.left = 0;
    __sync_synchronize();
    for (int i = 0; i < 256; i++) g_codes.h[i] = 0;
    g_codes.ch = ch;
    __sync_synchronize();
    g_codes.left = frames;
}
HIDDEN const int32_t *pmeas_codes_done(void) { return g_codes.left ? (void *)0 : g_codes.h; }

/* each frame: its crossings of the counter's level and band (W 0x13 to 0x16, as written), for g_cross. Only
 * with the points as captured (not Average or High Resolution: they lose a wave that is not the trigger's),
 * of a running scope that captures with a trigger, and not of an inverted channel (its codes are not the FPGA's) */
#define P_RUNNING  0x98d164u           /* u8 */
static void cross_frame(int ch, const int16_t *s, int n)
{
    int acq = *(volatile int *)P_ACQ;
    g_cross[ch].ok = 0;
    if (!s || n < 16 || !(g_points > 0) || (acq != 0 && acq != 2) || *(volatile int *)P_READMODE ||
        !*(volatile uint8_t *)P_RUNNING || *(volatile uint8_t *)(P_CH + 32u * (unsigned)ch + P_INVERT)) return;
    unsigned v = ((const volatile uint16_t *)(uintptr_t)P_REGS)[0x13 + 2 * ch];
    int level = (int)(v >> 8) - 128, h = (int)(v >> 8) - (int)(v & 255);
    g_cross[ch].r = mx_crossings(s, n, level, h);
    g_cross[ch].t = n / g_points;
    g_cross[ch].ok = 1;
    if (g_cross[ch].r > g_cross[ch].most) g_cross[ch].most = g_cross[ch].r;
    g_cross[ch].frames++;
}

static void count(char *p)
{
    static struct { int look, seen, like, hits, same, held, near, age; double known, shown; } c[2];
    static double rate;                        /* of the second that ends */
    static unsigned number;                    /* of the note */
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
        g_wave[i].s = NULL;
        if (!g_in[i].s) continue;
        g_in[i].n = n;
        palign_slope(i, g_in[i].s, n, g_points);
        noise_frame(i, g_in[i].s, n);
        cross_frame(i, g_in[i].s, n);
        int lo, hi;
        range(g_in[i].s, n, &lo, &hi);
        envelope(i, lo, hi);
        quick(i, g_in[i].s, n, lo, hi);
        if (g_codes.left > 0 && g_codes.ch == i) {
            for (int k = 0; k < n; k++) g_codes.h[limit(g_in[i].s[k] + 128)]++;
            g_codes.left--;
        }
        if (!c[i].look) continue;
        mx_t m;
        wave(g_in[i].s, n, lo, hi, &m);
        c[i].seen++;
        if (mx_too_fast(g_in[i].count, g_rate, g_points, g_in[i].sure, &m)) c[i].like++;
    }
    if (syscall(SYS_clock_gettime, CLOCK_MONOTONIC, &t) || t.tv_sec == at) return;
    at = t.tv_sec;
    noise_second();
    uint32_t gate = *(volatile uint16_t *)P_GATE | (uint32_t)*(volatile uint16_t *)(P_GATE + 2) << 16;
    for (int i = 0; i < 2; i++) {
        double f = on[i] && gate ? (double)((uint64_t (*)(int))P_COUNT)(i) * (GATE_HZ / gate) : 0;
        envelope_second(i);
        quick_second(i);
        /* (a change of a setting can spoil a count: the clock it was is known again at once) */
        int known = mx_same_clock(f, c[i].known);
        int steady = f > 0 && f < 2e9 && (known || (f <= g_in[i].last * 1.01 + 2 && f >= g_in[i].last * 0.99 - 2));
        c[i].same = !mx_same_clock(f, g_in[i].last) ? 0 : c[i].same < 3 ? c[i].same + 1 : 3;
        g_in[i].sure = steady && (c[i].same >= 2 || known);
        if (g_in[i].sure) c[i].known = f;
        g_in[i].last = f;
        g_cross[i].over = g_cross[i].frames > 0 && mx_count_vs_frame(f, g_cross[i].most, g_cross[i].t, g_points) == 1;
        g_cross[i].most = g_cross[i].frames = 0;
        top_second(i);
        if (f > 0) g_in[i].rough = f, c[i].age = 0;
        else if (++c[i].age > 3) g_in[i].rough = 0;
        g_in[i].count = g_in[i].twice = steady ? f : 0;
        /* (a new time base starts the counters anew, and the wave would show what is left of the frequency
         * for a second or two, with the other channel's level a few. The old count goes on as not sure: it counts only where the wave is its fold) */
        c[i].held = g_in[i].sure ? 6 : c[i].held > 0 ? c[i].held - 1 : 0;
        if (!steady && c[i].held && on[i]) g_in[i].count = c[i].known;
        double off = g_in[i].count - c[i].known;
        /* (only for 6 s after the last sure count: on noise two counts can be alike, and that is no reason to
         * show the frequency of the signal before) */
        g_in[i].clock = g_in[i].sure || (c[i].held && g_in[i].count > 0 && (off < 0 ? -off : off) <= 1e-3 * c[i].known);
        /* (a second without a frame to look at says nothing) */
        if (!c[i].look || !steady || (c[i].seen && 2 * c[i].like < c[i].seen)) c[i].hits = 0;
        else if (c[i].seen && c[i].hits < 3) c[i].hits++;
        c[i].look = steady && !g_sum && g_rate > 0 && f > 0.505 * g_rate && *(volatile int *)P_READMODE == 0;
        c[i].seen = c[i].like = 0;
        if (!c[i].look) c[i].hits = 0;
        if (c[i].hits == 3 && hit < 0) hit = i;
        /* two channels have 500 MSa/s each, the counters as well: 260 MHz is 240 for both. Nothing tells the two
         * apart, but the one who reads it can know */
        c[i].shown = g_in[i].sure ? f : g_quick[i].seems;
        if (!on[0] || !on[1] || g_sum || *(volatile int *)P_READMODE || !(c[i].shown > 0.2 * RATE_MAX)) c[i].near = 0;
        else if (c[i].near < 3) c[i].near++;
    }
    rate = g_rate;
    if (hit < 0) {
        int i = c[0].near == 3 ? 0 : c[1].near == 3 ? 1 : -1;
        if (i < 0) { g_al_show = 0; return; }
        if (!g_al_show || !g_al.either || g_al.ch != i || g_al.f > c[i].shown * 1.03 || g_al.f < c[i].shown * 0.97) {
            g_al_show = 0;
            __sync_synchronize();
            g_al.f = c[i].shown; g_al.rate = 0.5 * RATE_MAX; g_al.ch = i; g_al.either = 1;
            __sync_synchronize();
            g_al_show = ++number ? number : ++number;
        }
        return;
    }
    int two = on[0] && on[1], deep = ((int (*)(int))P_POINTS)(1) > 40000;
    const char *hint = deep ? "choose 4K or 40K memory" : rate < (two ? 0.495 : 0.99) * RATE_MAX ? "use a faster time base" :
                       two ? "switch one channel off" : "the scope's limit";
    if (!g_al_show || g_al.either || g_al.ch != hit || g_al.rate != rate || g_al.hint != hint ||
        g_al.f > g_in[hit].count * 1.001 || g_al.f < g_in[hit].count * 0.999) {
        g_al_show = 0;
        __sync_synchronize();
        g_al.either = 0;
        g_al.f = g_in[hit].count; g_al.rate = rate; g_al.hint = hint; g_al.ch = hit;
        __sync_synchronize();
        g_al_show = ++number ? number : ++number;
    }
}

/* the points are in the frame, nothing is measured yet: count() looks at
 * them as they were captured, then the smoothing has its turn */
static char *frame(char *p)
{
    palign_frame(p - 0x328);
    g_frame = p - 0x328;
    count(p);
    psmooth_frame(p - 0x328, g_rate, g_points, g_sum);
    uint32_t h = 0x811c9dc5u;
    for (uint32_t i = 0; i < 64; i += 4) h = (h ^ *(volatile uint32_t *)(P_CH + i)) * 0x01000193u;
    for (uint32_t i = 0; i < 24; i += 4) h = (h ^ *(volatile uint32_t *)(P_RATE + i)) * 0x01000193u;
    pcover_record((h ^ *(volatile uint32_t *)P_ACQ) * 0x01000193u, *(volatile uint8_t *)P_AUTORANGE);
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
    if (g_al.either) {
        char g[32];
        si(g, sizeof g, g_al.rate - g_al.f, "Hz");
        snprintf(p.line[0].text, OVL_COLS, "CH%d: %.14s, or %.14s", (g_al.ch & 1) + 1, f, g);
        snprintf(p.line[1].text, OVL_COLS, "Two channels cannot tell: switch one off");
    } else {
        snprintf(p.line[0].text, OVL_COLS, "Not the real wave: CH%d has %.14s", (g_al.ch & 1) + 1, f);
        snprintf(p.line[1].text, OVL_COLS, "%.12s is too slow: %s", r, g_al.hint);
    }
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

/* ---- Measure → Statistics with the digits its numbers hold.
 * phoenix writes every column with two decimals at most and drops the zeros
 * at the end (format_value_by_unit_kind(kind, -, v, text, 2, 1)): 10.0 kHz
 * is "10KHz" whether the values agree to a hertz or to a kilohertz. Here a
 * column goes on down to the spread of its own number (mexact.h
 * mx_stat_u2, mx_stat_decimals), and never shows less than phoenix:
 *   Cur, Max, Min   one value: Rmse, or half of Max - Min when more
 *   Avg             the mean of Count values: Rmse / sqrt(Count)
 *   Rmse            itself, to about Rmse / sqrt(2 Count)
 * At most 6 significant digits for times and frequencies (the crystal's), 4
 * for volts and percents: the 8-bit ADC's codes, averaged; the gain is good
 * to a few percent, so the 4th digit says how steady, not how right. With
 * no spread (the same value every time) or fewer than 2 values it is
 * phoenix's text. The drawing (0x66a20) asks meas_stats_get(box, column) and hands
 * the number to meas_format_stat_value(item, number, text) at once: both
 * jump here, the first only to say which box and column the number is. */
#define S_GET   0x517bcu               /* double meas_stats_get(int box, int column) */
#define S_FMT   0x54544u               /* void meas_format_stat_value(unsigned item, double, char *) */
#define S_KIND  0xca290u               /* int8 for each item: 1 time, 2 frequency, 3 volts, 5 percent */
#define S_UNIT  0x42ef4u               /* format_value_by_unit_kind(kind, -, double, char *, decimals, flags) */
static const struct { uint32_t at, n, fnv; } SFN[] = {
    { S_GET, 116, 0xc3b3c40c }, { S_FMT, 80, 0x59542b99 }, { S_KIND, 32, 0xe5ca058c },
};
static volatile int g_sbox = -1, g_scol = -1;
static volatile uint64_t g_sbits;

static double stats_get(int box, int col)
{
    static const unsigned char AT[6] = { 0x10, 0x28, 0x18, 0x20, 0x30, 0x38 };
    double v = 0;
    if (box >= 0 && box < 4 && col >= 0 && col < 6) {
        const char *b = (const char *)(uintptr_t)(D_PLACES + 64u * (unsigned)box);
        if (col == 5) { uint64_t n; memcpy(&n, b + AT[col], 8); v = (double)n; }
        else memcpy(&v, b + AT[col], 8);
    }
    uint64_t bits;
    memcpy(&bits, &v, 8);
    g_sbox = box; g_scol = col; g_sbits = bits;
    return v;
}

static void stats_format(unsigned item, double v, char *text)
{
    int kind = item < 32 ? *(const volatile int8_t *)(uintptr_t)(S_KIND + item) : 0, d = 0;
    int box = g_sbox, col = g_scol;
    uint64_t bits;
    memcpy(&bits, &v, 8);
    if (box >= 0 && box < 4 && col >= 0 && col < 5 && bits == g_sbits) {
        const char *b = (const char *)(uintptr_t)(D_PLACES + 64u * (unsigned)box);
        double avg, max, min, rmse;
        uint64_t n;
        memcpy(&avg, b + 0x28, 8);
        memcpy(&max, b + 0x18, 8);
        memcpy(&min, b + 0x20, 8);
        memcpy(&rmse, b + 0x30, 8);
        memcpy(&n, b + 0x38, 8);
        d = mx_stat_decimals(v, mx_stat_u2(col, avg, max, min, rmse, (double)n), kind == 1 || kind == 2 ? 6 : 4);
    }
    g_sbox = -1;
    ((void (*)(int, int, double, char *, int, int))S_UNIT)(kind, 2, v, text, d ? d : 2, d ? 0 : 1);
}

static void stats_start(void)
{
    for (unsigned i = 0; i < sizeof SFN / sizeof SFN[0]; i++)
        if (fnv1a(SFN[i].at, SFN[i].n) != SFN[i].fnv) {
            phook_report_at("stat_digits", "stock", "the function at ", SFN[i].at, " differs: phoenix's two decimals");
            return;
        }
    if (jump(S_FMT, (void *)stats_format) || jump(S_GET, (void *)stats_get)) {
        phook_report("stat_digits", "stock", "no write access to the code pages");
        return;
    }
    phook_report("stat_digits", "on", "Measure > Statistics: the digits the values' spread holds");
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
    g_note_ok = 1;
    phook_report("alias_note", "on", "FREQ and PERIOD from the counter, and a note, when the points are too few for the signal");
    phook_report("smooth", "on", "CH1 and CH2 menus: Smooth, Level, Spikes; before the measurements, not in the record");
}

/* ---- the boxes on the screen */
#define M_ON    0x98ce90u              /* int: measurements on */
#define M_ALL   0x98ce94u              /* int: all of one channel (a table), not the boxes */
#define M_SRC   0x98ce98u              /* int: the table's channel */
#define M_BOXES 0x98ced0u              /* int count, then {int ch, int item} each, 4 at most */
#define M_MASK  0x98d060u              /* uint64 for each channel: the items worked out */

/* how high phoenix's measurements stand at the bottom of the wave area, as
 * dso_wave_plot_draw_measurements (0x66a20) places them: a row of boxes 25,
 * Statistics 30 for each box and the heading, one channel's table 200;
 * -1: not known (another phoenix). For povl.c's notes at the bottom */
HIDDEN int pmeas_panel(void);
HIDDEN int pmeas_panel(void)
{
    if (g_boxes_ok <= 0) return -1;
    if (!*(volatile int *)M_ON) return 0;
    if (*(volatile int *)M_ALL) return 200;
    int n = *(volatile int *)M_BOXES;
    if (n < 0 || n > 4) n = 0;
    return *(volatile int *)D_STATS ? (n + 1) * 30 : 25;
}
HIDDEN void menuext_say(const char *msg);

/* Auto found a wave on these channels (bit 0 CH1, bit 1 CH2). One that has no
 * box at all gets a FREQ box then, when boxes are shown and there is room for
 * it: phoenix's Auto leaves the boxes as they are, and with a box for CH1 only
 * nothing said what CH2 had. A box that the user chose is never moved or
 * taken away. Asked for in Auto's thread, done in the GUI thread, where the
 * Measure menu adds them too (pmeas_tick) */
#define F_LADD  0x5430cu               /* void (int item, int ch): a box, unless it is there (four: the oldest goes) */
#define F_LAPP  0x540e8u               /* what it calls */
#define ITEM_FREQ 0
static volatile unsigned g_auto_ch;
HIDDEN void pmeas_auto(unsigned chans);
HIDDEN void pmeas_auto(unsigned chans) { g_auto_ch = chans & 3; }

static void auto_boxes(void)
{
    static int ok = -1;
    unsigned want = g_auto_ch;
    if (!want) return;
    g_auto_ch = 0;
    if (ok < 0) ok = fnv1a(F_LADD, 88) == 0xe61ac51bu && fnv1a(F_LAPP, 204) == 0x82bba884u;
    if (!ok || !*(volatile int *)M_ON || *(volatile int *)M_ALL) return;
    for (unsigned ch = 0; ch < 2; ch++) {
        int n = *(volatile int *)M_BOXES, has = 0;
        if (!(want >> ch & 1) || n < 0 || n > 3) continue;
        for (int i = 0; i < n; i++) has |= *(const volatile unsigned *)(uintptr_t)(M_BOXES + 4u + 8u * (unsigned)i) == ch;
        if (!has) ((void (*)(int, int))F_LADD)(ITEM_FREQ, (int)ch);
    }
}

/* The counters need two things that phoenix gives them only now and then
 * (GUI thread, once a second):
 *  - a gate. They stand at 0 until W 0x24 is written, which only the DVM and
 *    Auto Set do.
 *  - a level inside the signal. Each counts the edges that its channel's
 *    trigger level sees (W 0x13, 0x14: CH1; W 0x15, 0x16: CH2), and phoenix
 *    writes only the level of the trigger's source: the other channel has the
 *    one of the last time it was the source, wherever its trace is now. It gets
 *    the middle of its wave here. The trigger does not look at it, and phoenix
 *    writes its own again when the source or the trigger's type changes. Only
 *    with the types that use one channel: Edge, Pulse, Slope, Timeout, Window,
 *    Interval, Runt; before another one the old level is put back. */
static int reg(int r) { return ((const volatile uint16_t *)(uintptr_t)P_REGS)[r]; }
static void set_reg(int r, int v) { ((int (*)(int, int))P_WRITE)(r, v); }

static void counters(void)
{
    static struct { int held, was[2], set[2]; } c[2];
    static tl_count_t A[2];                     /* Auto sensitivity: its band from the noise (tlevel.h) */
    int type = *(volatile int *)P_TRIGTYPE, one = type >= 0 && type <= 8 && (0x1bb >> type & 1);
    if (!g_note_ok || *(volatile int *)P_TASK || *(volatile uint8_t *)P_AUTORANGE) return;
    if (!(*(volatile uint16_t *)P_GATE | *(volatile uint16_t *)(P_GATE + 2))) ((int (*)(uint32_t, int))P_SET_GATE)(1000, 0);
    int source = reg(0x1f) >> 2 & 7;
    for (int i = 0; i < 2; i++) {
        int r = 0x13 + 2 * i, lo = g_env[i].lo + 128, hi = g_env[i].hi + 128, pp = hi - lo;
        if (c[i].held && (reg(r) != c[i].set[0] || reg(r + 1) != c[i].set[1])) c[i].held = 0;
        if (!one && c[i].held) {
            set_reg(r, c[i].was[0]);
            set_reg(r + 1, c[i].was[1]);
            c[i].held = 0;
        }
        if (!one || i == source || !*(volatile uint8_t *)(P_CH + 32u * (unsigned)i) || pp < 10) { A[i].h = 0; continue; }
        int level = reg(r) >> 8, h = level - (reg(r) & 255), l = limit((lo + hi) / 2);
        int most = tl_fast(level - lo < hi - level ? level - lo : hi - level, pmeas_count(i)), want = 0;
        if (g_noise.ch >= 0 && g_noise.ch == source) {
            /* Auto: past the noise on its edges, as the source's (ptrig.c), at most 0.8 of half its height */
            int base = pp / 5 < 4 ? 4 : pp / 5 > 15 ? 15 : pp / 5, fast = tl_fast(pp / 2, pmeas_count(i)), cap = pp / 2 * TL_PART / 10;
            double hz = g_noise.hz[i];
            if (cap > 60) cap = 60;
            if (cap > fast) cap = fast;
            if (base > fast) base = fast;
            want = tl_count(&A[i], *(volatile uint16_t *)(P_CH + 32u * (unsigned)i + P_VDIV), base, cap, g_noise.need[i],
                            (hz > 0 && g_in[i].last > 1.02 * hz + 2 && !g_in[i].sure) || g_cross[i].over);
            if (level > lo + pp / 3 && level < hi - pp / 3 && h == want) continue;
        } else {
            int ours = A[i].h && h == A[i].h;       /* Auto's, still in: the band without it again */
            A[i].h = 0;
            if (!ours && level > lo + pp / 3 && level < hi - pp / 3 && h > 1 && h <= (pp < 15 ? 5 : pp / 3) && h <= most + 1) continue;
        }
        h = pp / 5 < 4 ? 4 : pp / 5 > 15 ? 15 : pp / 5;
        most = tl_fast(pp / 2, pmeas_count(i));
        if (h > most) h = most;
        if (want) h = want;
        if (!c[i].held) c[i].was[0] = reg(r), c[i].was[1] = reg(r + 1);
        c[i].set[0] = limit(l - h) | l << 8;
        c[i].set[1] = l | limit(l + h) << 8;
        c[i].held = 1;
        set_reg(r, c[i].set[0]);
        set_reg(r + 1, c[i].set[1]);
    }
}

/* Once a second, GUI thread.
 *  - phoenix works out the items in its masks and shows the ones in its
 *    list, or all of one channel as a table. Its menu sets the masks for
 *    that, but :MEASure:ADISplay only shows the one or the other: after OFF the
 *    boxes of the other channel show *****, and after ON most of the table.
 *    What is on the screen is put back in.
 *  - the Measure key, pressed again while its menu is open, switches all
 *    measurements off without a word; the next thing seen is a scope that
 *    does not measure. */
HIDDEN void pmeas_tick(void);
HIDDEN void pmeas_tick(void)
{
    static long at;
    static int was;
    struct timespec t;
    if (syscall(SYS_clock_gettime, CLOCK_MONOTONIC, &t) || t.tv_sec == at) return;
    at = t.tv_sec;
    counters();
    if (g_boxes_ok <= 0) return;
    auto_boxes();
    int on = *(volatile int *)M_ON != 0, all = *(volatile int *)M_ALL != 0, n = *(volatile int *)M_BOXES;
    if (was && !on && (all || n > 0)) menuext_say("Measurements off. The Measure key shows them again");
    was = on;
    unsigned src = *(volatile unsigned *)M_SRC;
    if (on && all && src < 4) *(volatile uint32_t *)(uintptr_t)(M_MASK + 8u * src) = 0xffffffffu;
    if (!on || all || n < 1 || n > 4) return;
    for (int i = 0; i < n; i++) {
        const volatile int *b = (const volatile int *)(uintptr_t)(M_BOXES + 4u + 8u * (unsigned)i);
        unsigned ch = (unsigned)b[0], item = (unsigned)b[1];
        if (ch < 4 && item < 64) *(volatile uint32_t *)(uintptr_t)(M_MASK + 8u * ch + item / 32 * 4) |= 1u << item % 32;
    }
}

/* pdeep.c, in every round of the acquisition thread, which counts the statistics too: phoenix clears a box's statistics
 * only when the box is added. Switched off and on again they went on with the old least, greatest and mean. */
HIDDEN void pmeas_round(void);
HIDDEN void pmeas_round(void)
{
    static int was;
    if (!g_boxes_ok) return;
    const volatile int *c = (const volatile int *)D_CONFIG;
    int on = c[0] && !c[1] && *(volatile int *)D_STATS;
    if (on && !was) memset((void *)D_PLACES, 0, 4 * 64);
    was = on;
}

/* called by phook.c from the GUI thread once phoenix draws */
HIDDEN void pmeas_start(void)
{
    static int started;
    static void *const NEW[] = { find, m_freq, m_period, m_high, m_low, m_duty, m_nduty, m_rise, m_fall, levels, back, m_over, m_pre, two, one_period };
    if (started) return;
    started = 1;
    note_start();
    stats_start();
    for (unsigned i = 0; i < sizeof FN / sizeof FN[0]; i++)
        if (fnv1a(FN[i].at, FN[i].n) != FN[i].fnv) {
            phook_report_at("meas_exact", "stock", "the function at ", FN[i].at, " differs: phoenix's own time measurements");
            return;
        }
    for (unsigned i = 0; i < sizeof NEW / sizeof NEW[0]; i++)
        if (jump(FN[i].at, NEW[i])) {          /* (the first one, or none) */
            phook_report("meas_exact", "stock", "no write access to the code pages");
            return;
        }
    if (fnv1a(SLOW_SITE - 136, 144) != 0x20fd6b86u || pla_call_hook(SLOW_SITE, SLOW_PAGE, (void *)pmeas_slow))
        phook_report("meas_slow", "stock", "the call at 0x5d638 differs: Scan and Roll are measured by their last few samples");
    else phook_report("meas_slow", "on", "Scan and Roll: all samples on the screen are measured");
    g_two_on = 1;
    g_boxes_ok = 1;                            /* (the same file: its variables have their places) */
    phook_report("meas_exact", "on", "times between the samples; top and base where the wave rests");
}
