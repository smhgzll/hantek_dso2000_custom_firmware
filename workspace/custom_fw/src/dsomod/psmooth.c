/* psmooth.c - the part of nograb.so that smooths a channel's trace: the
 * items Smooth, Level and Spikes in the CH1 and CH2 menus (docs/SMOOTHING.md;
 * the arithmetic: smooth.h).
 *
 * Where: in the acquisition thread, right after phoenix has put a capture's
 * points into the frame and before it measures them (0xb82b0, where pmeas.c
 * already stands). So the trace, the cursors and the measurements all see
 * the same smoothed points. phoenix takes new memory for each frame: the
 * points can be changed in place, nothing is smoothed twice.
 *
 * What stays as it was captured:
 *  - the record itself (the web page's captures, SCPI DATA:ALL, the decoders,
 *    segments) and Math, which phoenix works out before this place;
 *  - every point while the spectrum analyzer, the Bode plot or the curve
 *    tracer is on the screen: they need the signal, not a nicer picture;
 *  - every point while phoenix runs a task of its own (Auto Set, the
 *    self-calibration, the factory tests).
 *
 * Points and samples. The screen's points are not always the samples:
 *  - fast time bases have several points for each sample, drawn between
 *    them. A filter over neighbouring points would do next to nothing there,
 *    so it takes every st-th point: neighbours are one sample apart;
 *  - records of 40K and more come as a min/max summary, a low and a high
 *    point in turn. Both are smoothed on their own (every 2nd point): the
 *    band between them stays, it is what the signal does in between.
 *
 * Finer than a code. phoenix's points are whole codes (25 to a division,
 * about two pixels each), too coarse for a smooth line. The rest, 1/64 of a
 * code, is kept here beside the frame, and pwave.c asks for it when it draws
 * (psmooth_rest). phoenix's own painter and the measurements use the whole
 * codes.
 *
 * Auto. A filter set for yesterday's signal can take today's away: 50 MHz
 * under a low-pass of 15 MHz is a flat line without a frequency. The Auto key
 * is there to show the signal. So Auto finds and locks the bare signal; then
 * the channel's settings are tried on copies of a few captures, and come on by
 * themselves unless less than a fifth of the signal's height would be left. (Not
 * stricter: what a low-pass takes from a ringing square wave is half of its
 * power, and that is what it is for.) The one that would is paused: until the
 * signal is one that it leaves, until the next Auto or Undo Auto, or until the
 * channel's settings are changed. The settings themselves stay as they are, and
 * the note in the corner says what is paused. It also says so when a filter that
 * is on takes much of the signal.
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE                    /* struct stat64 */
#endif
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>
#include "smooth.h"
#include "overlay.h"
#include "pcover.h"

#define SMOOTH_CONF  "/etc/dsomod/smooth.conf"
#define SMOOTH_STATS "/tmp/dsomod-smooth.stats"
#define P_CH       0x98c9d8u           /* + 32 ch: uint8, on */
#define P_TASK     0x98dd58u           /* int: a task of phoenix's own runs */
#define P_READMODE 0x98d158u           /* int: 0 = captures with a trigger; otherwise scan and roll */
#define SIGMA_MIN  24                  /* codes * 64: a converter's own steps make this much */
#define SIGMA_MAX  384                 /* 6 codes: more is signal, not noise */

#define AUTO_UNDO  "/tmp/autoset_setup.tmp"     /* phoenix: the settings before Auto, until Undo Auto */

void menuext_say(const char *msg) HIDDEN;
int pspec_live(void) HIDDEN;           /* pspec.c: the analyzer takes samples */
int povl_main(const void *plot) HIDDEN;

typedef struct { uint8_t method, level, spikes; } set_t;
static set_t g_set[2];                 /* the GUI thread writes, a byte at a time */
static volatile int g_raw;             /* somebody needs the points as they are */
static volatile int g_tasked;          /* a task of phoenix's ran: was it Auto? Until that is known, as they are */
static volatile uint32_t g_ask;        /* the GUI thread counts up: odd = try the settings (Auto), even = take them all (Undo Auto) */
#define OFF_METHOD 1
#define OFF_SPIKES 2
static volatile uint8_t g_off[2];      /* what is paused */
static volatile uint32_t g_judged;     /* counts up when the settings were tried on every channel */

/* ------------------------------------------------------------ the rest below one code */
#define REST_N 8192                    /* points; longer traces have several points to a pixel */
#define RESTS  12                      /* frames on their way (4 at most), for two channels, and spare */
static struct { const int16_t *s; int n; uint32_t sum; int8_t r[REST_N]; } g_rest[RESTS];
static int g_rest_next;

/* so that new points at an old address are not taken for the old ones */
static uint32_t look(const int16_t *s, int n)
{
    uint32_t h = (uint32_t)n;
    int st = n / 61 + 1;
    for (int i = 0; i < n; i += st) h = (h ^ (uint16_t)s[i]) * 16777619u;
    return (h ^ (uint16_t)s[n - 1]) * 16777619u;
}

/* GUI thread: what belongs to the points d[i0..i1], to be used with the same
 * numbers (1/64 code each), or NULL */
HIDDEN const int8_t *psmooth_rest(const int16_t *d, int i0, int i1);
HIDDEN const int8_t *psmooth_rest(const int16_t *d, int i0, int i1)
{
    for (int k = 0; k < RESTS; k++) {
        const int16_t *s = g_rest[k].s;
        if (!s || d + i0 < s || d + i1 >= s + g_rest[k].n) continue;
        return look(s, g_rest[k].n) == g_rest[k].sum ? g_rest[k].r + (d - s) : NULL;
    }
    return NULL;
}

static void forget(const int16_t *s)
{
    for (int k = 0; k < RESTS; k++) if (g_rest[k].s == s) g_rest[k].s = NULL;
}

/* ------------------------------------------------------------ one trace */
static uint32_t now_us(void)
{
    struct timespec t;
    if (syscall(SYS_clock_gettime, CLOCK_MONOTONIC, &t)) return 0;
    return (uint32_t)t.tv_sec * 1000000u + (uint32_t)(t.tv_nsec / 1000);
}

static int16_t g_x[SM_MAX], g_t16[SM_MAX];
static int32_t g_y[SM_MAX], g_t32[SM_MAX];
static int16_t g_keep[SM_MAX / 4];     /* the points before a part, as they were */
static int g_sigma[2], g_spikes[2];

#define MARGIN 80                      /* more than any filter looks to one side (54 and 3) */

/* every st-th point of s from k on, n of them; r: where the rests go */
static int one_phase(int16_t *s, int8_t *r, int k, int st, int n, const set_t *o, int sigma)
{
    int cnt = 0, kept = 0;
    for (int at = 0; at < n; ) {
        int len = n - at > SM_MAX - 2 * MARGIN ? SM_MAX - 2 * MARGIN : n - at;
        int after = n - at - len > MARGIN ? MARGIN : n - at - len, m = 0;
        for (int i = 0; i < kept; i++) g_x[m++] = g_keep[i];
        for (int i = at; i < at + len + after; i++) g_x[m++] = s[k + i * st];
        cnt += sm_run(g_x, g_y, g_t16, g_t32, m, o->method, o->level, o->spikes, sigma);
        for (int i = 0; i < len; i++) {
            int y = g_y[kept + i], v = (y + 32) >> 6;
            s[k + (at + i) * st] = (int16_t)v;
            if (r) r[k + (at + i) * st] = (int8_t)(y - v * 64);
        }
        int all = kept + len, keep = all > MARGIN ? MARGIN : all;
        for (int i = 0; i < keep; i++) g_keep[i] = g_x[all - keep + i];
        kept = keep;
        at += len;
    }
    return cnt;
}

static double rd_double(const char *p) { double d; memcpy(&d, p, sizeof d); return d; }

/* how much of the signal does a filter leave? From about 1000 of the points: m * m *
 * the mean square about the mean. The steps are uneven: with a steady one a
 * signal of as many points (50 MHz has 10 at 500 MSa/s) would stand still */
#define POWER_N 1024
static uint64_t power(const int16_t *s, int n, int *m, int *pp)
{
    int st = n / POWER_N + 1, lo = s[0], hi = s[0], k = 0;
    uint32_t h = 1;
    int64_t a = 0, b = 0;
    for (int i = 0; i < n; k++) {
        int v = s[i];
        h = h * 1664525u + 1013904223u;
        i += 1 + (int)((h >> 16) % (uint32_t)(2 * st - 1));       /* st on average */
        a += v; b += v * v;
        if (v < lo) lo = v;
        if (v > hi) hi = v;
    }
    *m = k; *pp = hi - lo;
    return (uint64_t)(k * b - a * a);
}

/* a signal and not noise: 2 codes rms and more, and no more than 4.5 times that
 * from peak to peak (a square wave has 2, a sine 2.8, a triangle 3.5; noise 6
 * and more in so many points) */
static int signal_like(uint64_t p, int m, int pp)
{
    uint64_t mm = (uint64_t)m * (uint64_t)m;
    return p >= 4 * mm && 4 * (uint64_t)pp * (uint64_t)pp * mm < 81 * p;
}

/* less than a third of the power (58 % of the height) is left, in most of the last frames */
#define CUTS(before, after) (3 * (after) < (before))
static volatile uint8_t g_cut[2];
static int g_cuts[2];
static void cuts(int ch, int yes)
{
    g_cuts[ch] += yes ? 1 : -2;
    if (yes && g_cuts[ch] >= 8) { g_cuts[ch] = 12; g_cut[ch] = 1; }
    else if (g_cuts[ch] <= 0) { g_cuts[ch] = 0; g_cut[ch] = 0; }
}

/* what these settings leave of the signal's power, in per cent; -1: there is no signal. On a copy: the
 * frame stays as it is */
static int16_t g_copy[16384];
static int leaves(const int16_t *s, int n, int st, const set_t *o, int sigma)
{
    int m, pp;
    if (n > (int)(sizeof g_copy / sizeof *g_copy)) n = sizeof g_copy / sizeof *g_copy;
    memcpy(g_copy, s, (size_t)n * sizeof *s);
    uint64_t before = power(g_copy, n, &m, &pp);
    if (!signal_like(before, m, pp)) return -1;
    for (int p = 0; p < st; p++) one_phase(g_copy, NULL, p, st, (n - p + st - 1) / st, o, sigma);
    return (int)(100 * power(g_copy, n, &m, &pp) / before);
}
#define HIDES 4                        /* less: a fifth of the height, about a division of what Auto shows */
#define FITS  9                        /* that or more: 30 % of the height */

static int wanted(const set_t *s) { return s->method || s->spikes; }

static set_t without(set_t s, int off)
{
    if (off & OFF_METHOD) s.method = 0;
    if (off & OFF_SPIKES) s.spikes = 0;
    return s;
}

/* After Auto: everything on first; if most of TRY_N captures say that this hides the signal,
 * without the filter, then without the spikes setting, then without both.
 * (Slow time bases: what there is after TRY_US.) */
#define TRY_N    10
#define TRY_US   3000000u
static struct { int on, off, n, bad; uint32_t at; } g_try[2];

static int trying(void) { return g_try[0].on || g_try[1].on; }

/* try the channel's settings without off, or the next less of them that is
 * another one; with nothing left to try that is the answer */
static void try_next(int ch, int off)
{
    const set_t *s = &g_set[ch];
    while (off < (OFF_METHOD | OFF_SPIKES) && ((off & OFF_METHOD && !s->method) || (off & OFF_SPIKES && !s->spikes))) off++;
    set_t o = without(*s, off);
    g_try[ch].on = wanted(&o);
    g_try[ch].off = off;
    g_try[ch].n = g_try[ch].bad = 0;
    g_cuts[ch] = g_cut[ch] = 0;
    if (!g_try[ch].on) g_off[ch] = wanted(s) ? (uint8_t)off : 0;
}

/* one frame's answer, at the time t (us) */
static void tried(int ch, int hidden, uint32_t t)
{
    if (!g_try[ch].n++) g_try[ch].at = t;
    g_try[ch].bad += hidden;
    if (g_try[ch].n < TRY_N && t - g_try[ch].at < TRY_US) return;
    if (2 * g_try[ch].bad > g_try[ch].n) { try_next(ch, g_try[ch].off + 1); return; }
    g_try[ch].on = 0;
    g_off[ch] = (uint8_t)g_try[ch].off;
}

/* something is paused: do all the settings fit now? ok: one capture's answer, at the time t (us) */
static struct { int n; uint32_t at; } g_fit[2];
static void fitting(int ch, int ok, uint32_t t)
{
    if (!ok) { g_fit[ch].n = 0; return; }
    if (!g_fit[ch].n++) g_fit[ch].at = t;
    if (g_fit[ch].n < TRY_N && (g_fit[ch].n < 2 || t - g_fit[ch].at < TRY_US)) return;
    g_fit[ch].n = 0;
    g_off[ch] = 0;
}

/* Is this a capture that has not been judged yet? phoenix sends the same one again and again until the next
 * is complete, at 500 ms/div for 8 s; and the first one is from before Auto's settings. sum: of all its
 * traces, t: now (us). Without a new one for TRY_WAIT (no trigger, Stop) the old one counts */
#define TRY_WAIT 30000000u
static struct { int seen; uint32_t sum, since; } g_cap;
static int another(uint32_t sum, uint32_t t)
{
    int first = !g_cap.seen;
    if (!first && sum == g_cap.sum) return t - g_cap.since >= TRY_WAIT;
    g_cap.seen = 1;
    g_cap.sum = sum;
    g_cap.since = t;
    return !first;
}

/* a channel's trace in a frame: n points from s on (0: not on the screen), every st-th a sample.
 * cut: a point that does not follow the one before it, or 0 */
typedef struct { int16_t *s; int n, st, cut; } trace_t;

/* t: phoenix's (+4 the points, +8 how many there is room for, +0x20 and +0x28 what is measured,
 * +0x30 and +0x38 what is shown) */
static trace_t trace(char *t, int st, int cut)
{
    const trace_t none = { NULL, 0, 1, 0 };
    int16_t *s = *(int16_t **)(t + 4);
    int room = *(int *)(t + 8);
    double a = rd_double(t + 0x20), an = rd_double(t + 0x28), b = rd_double(t + 0x30), bn = rd_double(t + 0x38);
    if (!s || room < 16 || room > 4 * 1024 * 1024) return none;
    if (!(a >= 0 && an >= 0 && a + an < 1e8)) a = an = 0;
    if (!(b >= 0 && bn >= 0 && b + bn < 1e8)) b = bn = 0;
    if (an < 1) { a = b; an = bn; }
    if (bn < 1) { b = a; bn = an; }
    double lo = a < b ? a : b, hi = a + an > b + bn ? a + an : b + bn;
    /* (the painter looks at one point more on both sides) */
    int from = lo < 2 ? 0 : (int)lo - 2, to = hi + 3 > room ? room : (int)hi + 3, n = to - from;
    if (n < 16 || n > 262144) return none;
    cut = cut > from + 8 && cut < to - 8 ? cut - from : 0;
    return (trace_t){ s + from, n, cut || n / st < 8 ? 1 : st, cut };
}

static int noise(int ch, const trace_t *t)
{
    int now = sm_sigma(t->s, t->n, t->st, SIGMA_MIN), was = g_sigma[ch];
    if (now > SIGMA_MAX) now = SIGMA_MAX;
    /* steady from frame to frame, unless it jumps */
    return g_sigma[ch] = !was || now > 2 * was || 2 * now < was ? now : (3 * was + now + 2) / 4;
}

static void smooth(int ch, const trace_t *t, const set_t *o)
{
    int16_t *s = t->s;
    int n = t->n, st = t->st, cut = t->cut, sigma = noise(ch, t), k = -1;
    if (n <= REST_N) {
        k = g_rest_next;
        g_rest_next = (k + 1) % RESTS;
        g_rest[k].s = NULL;
    }
    forget(s);
    int cnt = 0, m, pp;
    uint64_t before = power(s, n, &m, &pp);
    int sig = signal_like(before, m, pp);
    int8_t *r = k < 0 ? NULL : g_rest[k].r;
    for (int p = 0; p < st; p++) cnt += one_phase(s, r, p, st, ((cut ? cut : n) - p + st - 1) / st, o, sigma);
    if (cut) cnt += one_phase(s + cut, r ? r + cut : NULL, 0, 1, n - cut, o, sigma);
    g_spikes[ch] = cnt;
    cuts(ch, sig && CUTS(before, power(s, n, &m, &pp)));
    if (k >= 0) {
        g_rest[k].n = n;
        g_rest[k].sum = look(s, n);
        __sync_synchronize();
        g_rest[k].s = s;
    }
}

/* one frame. While settings are tried after Auto, both channels stay as they are until both are judged */
static void both(const trace_t t[2])
{
    int bare = trying(), fresh = 0;
    uint32_t sum = 0, at = now_us();
    if (bare || g_off[0] || g_off[1]) {
        for (int ch = 0; ch < 2; ch++) {
            if (t[ch].n) sum = sum * 31 + look(t[ch].s, t[ch].n);
            else g_try[ch].on = 0;
        }
        fresh = another(sum, at);
    }
    for (int ch = 0; ch < 2; ch++) {
        set_t now = without(g_set[ch], g_off[ch]);
        if (!t[ch].n) continue;
        if (fresh && (bare ? g_try[ch].on : g_off[ch])) {
            set_t o = without(g_set[ch], bare ? g_try[ch].off : 0);
            int left = leaves(t[ch].s, t[ch].n, t[ch].st, &o, noise(ch, &t[ch]));
            if (bare) tried(ch, left >= 0 && left < HIDES, at);
            else fitting(ch, left >= FITS, at);
        }
        if (!bare && wanted(&now)) smooth(ch, &t[ch], &now);
    }
    if (bare && !trying()) g_judged++;
}

/* ------------------------------------------------------------ each frame */
static struct { volatile float rate; volatile int raw; } g_now;          /* the last frame's, for the note */
static volatile uint32_t g_frames, g_us, g_us_max;
static volatile int g_st, g_len;

/* what the GUI thread found out: Auto, Undo Auto, other settings */
static void asked(void)
{
    static uint32_t done;
    static set_t of[2];
    uint32_t ask = g_ask;
    for (int ch = 0; ch < 2; ch++) {
        int other = memcmp(&of[ch], &g_set[ch], sizeof of[ch]) != 0;
        if (!other && ask == done) continue;
        of[ch] = g_set[ch];
        g_try[ch].on = 0;
        g_off[ch] = 0;
        g_fit[ch].n = 0;
        if (ask != done && ask & 1) try_next(ch, 0);
    }
    if (ask != done) g_cap.seen = 0;
    done = ask;
}

/* from pmeas.c's frame(), in the acquisition thread. rate: samples a second;
 * points: points a second; sum: they are a min/max summary */
HIDDEN void psmooth_frame(char *frame, double rate, double points, int sum);
HIDDEN void psmooth_frame(char *frame, double rate, double points, int sum)
{
    int task = *(volatile int *)P_TASK != 0;
    if (task) g_tasked = 1;
    int raw = g_raw || g_tasked;           /* (g_tasked before g_ask: the GUI thread writes them the other way round) */
    if (!raw) asked();
    g_now.raw = raw || trying();
    if (raw || (!wanted(&g_set[0]) && !wanted(&g_set[1]))) return;
    const char *buf = *(const char *const *)(frame + 0x1ac);
    if (!buf) return;
    /* scan: the new points run over the last picture, from +0x1b4 on it is the old one */
    int st = 1, cut = *(volatile int *)P_READMODE ? *(const uint16_t *)(frame + 0x1b4) : 0;
    if (sum) st = 2;
    else if (rate > 0 && points > 1.5 * rate && points < 1000 * rate) st = (int)(points / rate + 0.5);
    /* a summary's pairs are the samples here */
    g_now.rate = (float)(sum ? points / 2 : rate);
    uint32_t t0 = now_us();
    trace_t tr[2] = { { 0 } };
    for (int ch = 0; ch < 2; ch++) {
        char *t = *(char *const *)(buf + 0x24 + 4 * ch);
        if (t && *(volatile uint8_t *)(uintptr_t)(P_CH + 32u * (unsigned)ch)) tr[ch] = trace(t, st, cut);
    }
    both(tr);
    uint32_t us = now_us() - t0;
    g_st = st; g_len = tr[0].n + tr[1].n;
    g_us += us;
    if (us > g_us_max) g_us_max = us;
    g_frames++;
}

/* ------------------------------------------------------------ settings */
static const char *const METHOD[SM_N] = { "off", "low", "peak", "edge" };
static const char *const SPIKES[4] = { "off", "low", "medium", "high" };

/* KEY= in the text b: where its value starts, or NULL */
static const char *conf_value(const char *b, const char *key)
{
    size_t kl = strlen(key);
    for (const char *l = b; *l; ) {
        while (*l == ' ' || *l == '\t') l++;
        if (!strncmp(l, key, kl) && l[kl] == '=') {
            l += kl + 1;
            while (*l == ' ' || *l == '"') l++;
            return l;
        }
        while (*l && *l != '\n') l++;
        if (*l) l++;
    }
    return NULL;
}

static int conf_choice(const char *b, const char *key, const char *const *val, int nval)
{
    const char *v = conf_value(b, key);
    for (int i = 0; v && i < nval; i++) if (!strncmp(v, val[i], strlen(val[i]))) return i;
    return 0;
}

static void read_conf(void)
{
    static char key[16];
    char b[512];
    int n = 0, fd = syscall(SYS_open, SMOOTH_CONF, O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        n = syscall(SYS_read, fd, b, sizeof b - 1);
        syscall(SYS_close, fd);
    }
    b[n > 0 ? n : 0] = 0;
    for (int ch = 0; ch < 2; ch++) {
        set_t s;
        snprintf(key, sizeof key, "CH%d_METHOD", ch + 1);
        s.method = (uint8_t)conf_choice(b, key, METHOD, SM_N);
        snprintf(key, sizeof key, "CH%d_SPIKES", ch + 1);
        s.spikes = (uint8_t)conf_choice(b, key, SPIKES, 4);
        snprintf(key, sizeof key, "CH%d_LEVEL", ch + 1);
        const char *v = conf_value(b, key);
        s.level = v && *v >= '1' && *v <= '0' + SM_LEVELS ? (uint8_t)(*v - '0') : 2;
        g_set[ch] = s;
    }
}

/* ------------------------------------------------------------ Auto */
/* when the file was written, 0: not there. (No stat(): the build's glibc would
 * tie it to a version the scope lacks.) */
static uint64_t written(const char *path)
{
#ifdef SYS_stat64
    struct stat64 s;
    _Static_assert(sizeof s == 104 && offsetof(struct stat64, st_mtim) == 80, "not the kernel's");
    if (syscall(SYS_stat64, path, &s)) return 0;
#else
    struct stat s;
    if (stat(path, &s)) return 0;
#endif
    return ((uint64_t)s.st_mtim.tv_sec << 30 | (uint64_t)s.st_mtim.tv_nsec) | 1;
}

/* phoenix keeps the settings before Auto in a file, for Undo Auto: new = Auto
 * was pressed (or asked for over SCPI), gone = undone */
static void auto_key(void)
{
    static uint64_t was;
    static int looked;
    uint64_t t = written(AUTO_UNDO);
    if (looked && t != was) g_ask = ((g_ask + 2) & ~1u) | (t != 0);
    was = t; looked = 1;
}

/* "Auto: CH1 Smooth, CH2 Spikes paused: it would hide the signal", once the
 * answers are there */
static void say_paused(void)
{
    static uint32_t said;
    static const char *const WHAT[4] = { "", "Smooth", "Spikes", "Smooth and Spikes" };
    char b[96];
    int n = 0;
    if (said == g_judged) return;
    said = g_judged;
    for (int ch = 0; ch < 2; ch++) {
        int off = g_off[ch] & ((g_set[ch].method ? OFF_METHOD : 0) | (g_set[ch].spikes ? OFF_SPIKES : 0));
        if (off) n += snprintf(b + n, sizeof b - n, "%s CH%d %s", n ? "," : "Auto:", ch + 1, WHAT[off]);
    }
    if (!n) return;
    snprintf(b + n, sizeof b - n, " paused: would hide the signal");
    menuext_say(b);
}

static void write_stats(void)
{
    char b[200];
    uint32_t f = g_frames;
    int n = snprintf(b, sizeof b, "frames=%u avg_us=%u max_us=%u points=%d every=%d noise64=%d,%d spikes=%d,%d cut=%d,%d paused=%d,%d\n",
                     (unsigned)f, f ? (unsigned)(g_us / f) : 0, (unsigned)g_us_max, g_len, g_st,
                     g_sigma[0], g_sigma[1], g_spikes[0], g_spikes[1], g_cut[0], g_cut[1], g_off[0], g_off[1]);
    g_frames = 0; g_us = 0; g_us_max = 0;
    int fd = syscall(SYS_open, SMOOTH_STATS, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return;
    syscall(SYS_write, fd, b, n);
    syscall(SYS_close, fd);
}

/* from phook.c's background hook, after pcover_frame: every frame of every
 * plot (GUI thread) */
HIDDEN void psmooth_tick(const void *plot);
HIDDEN void psmooth_tick(const void *plot)
{
    static uint32_t conf_at, stats_at, once;
    if (!plot || !povl_main(plot)) return;
    g_raw = pcover(plot) != COVER_NONE || pspec_live();
    say_paused();
    uint32_t t = now_us();
    int task = *(volatile int *)P_TASK != 0, after = g_tasked && !task;          /* the frames wait for this */
    if (task) g_tasked = 1;
    if (once && !after && t - conf_at < 1000000u) return;
    once = 1;
    conf_at = t;
    auto_key();
    read_conf();
    if (after) { __sync_synchronize(); g_tasked = 0; }
    if (g_frames && t - stats_at >= 5000000u) { stats_at = t; write_stats(); }
}

/* ------------------------------------------------------------ the note */
/* 449 MHz, 2.5 kHz */
static void hz(char *b, size_t n, double f)
{
    static const char P[][2] = { "", "k", "M", "G" };
    int k = 0;
    while (f >= 999.5 && k < 3) { f /= 1000; k++; }
    if (f < 9.95) { int v = (int)(f * 10 + 0.5); snprintf(b, n, "%d.%d %sHz", v / 10, v % 10, P[k]); }
    else snprintf(b, n, "%d %sHz", (int)(f + 0.5), P[k]);
}

/* what is on, small, at the corner of the wave area: nobody should take a
 * smoothed trace for the bare signal. From povl.c for each frame (GUI
 * thread); NULL: nothing to say */
HIDDEN const ovl_panel_t *psmooth_note(void);
HIDDEN const ovl_panel_t *psmooth_note(void)
{
    static const char *const NAME[SM_N] = { "", "Low-pass", "Peaks", "Edges" };
    static ovl_panel_t p;
    static set_t of[2];
    static float rate;
    static int on_[2], cut_[2], off_[2];
    if (g_raw || g_now.raw || (!wanted(&g_set[0]) && !wanted(&g_set[1]))) return NULL;
    int on[2], cut[2] = { g_cut[0], g_cut[1] }, off[2] = { g_off[0], g_off[1] };
    for (int ch = 0; ch < 2; ch++) on[ch] = wanted(&g_set[ch]) && *(volatile uint8_t *)(uintptr_t)(P_CH + 32u * (unsigned)ch);
    if (!on[0] && !on[1]) return NULL;
    if (p.nlines && !memcmp(of, g_set, sizeof of) && rate == g_now.rate && on[0] == on_[0] && on[1] == on_[1] &&
        cut[0] == cut_[0] && cut[1] == cut_[1] && off[0] == off_[0] && off[1] == off_[1]) return &p;
    memcpy(of, g_set, sizeof of);
    rate = g_now.rate;
    p.corner = OVL_BL;
    p.box = OVL_BOX_DIM;
    p.style = OVL_ST_PROP;
    p.nlines = 0;
    for (int ch = 0; ch < 2; ch++) {
        set_t o = without(of[ch], off[ch]);         /* what works; the rest is paused */
        const set_t *s = &o;
        char *t = p.line[p.nlines].text, f[24];
        on_[ch] = on[ch]; cut_[ch] = cut[ch]; off_[ch] = off[ch];
        if (!on[ch]) continue;
        p.line[p.nlines++].rgb = cut[ch] ? (OC_WARN + 1u) << 24 | 0xf2c94c : (OC_TEXT2 + 1u) << 24 | 0xa9b4c2;
        int n = snprintf(t, OVL_COLS, "CH%d", ch + 1);
        if (s->method) {
            n += snprintf(t + n, OVL_COLS - n, " %s %d", NAME[s->method], s->level);
            int band = SM_BAND[s->method][s->level - 1];
            if (band && rate > 0) {
                hz(f, sizeof f, (double)rate * band / 1000);
                n += snprintf(t + n, OVL_COLS - n, ": up to %s", f);
            }
        }
        if (cut[ch]) { snprintf(t + n, OVL_COLS - n, "%s cuts the signal", s->method ? "," : " no spikes,"); continue; }
        if (s->spikes) n += snprintf(t + n, OVL_COLS - n, "%s no spikes", s->method ? "," : "");
        int m = of[ch].method && !s->method, k = of[ch].spikes && !s->spikes;
        if (!m && !k) continue;
        if (m && k) snprintf(t + n, OVL_COLS - n, " smoothing");
        else if (m) snprintf(t + n, OVL_COLS - n, "%s %s %d", s->spikes ? "," : "", NAME[of[ch].method], of[ch].level);
        else snprintf(t + n, OVL_COLS - n, "%s Spikes", s->method ? "," : "");
        n = (int)strlen(t);
        snprintf(t + n, OVL_COLS - n, wanted(s) ? " paused" : " paused: would hide the signal");
    }
    return &p;
}
