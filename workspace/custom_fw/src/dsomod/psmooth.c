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
 * is there to show the signal, so it switches the smoothing off (and Undo
 * Auto switches it on again). And a filter that takes a signal away says so in
 * the note in the corner.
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
#define MENU_SYNC  "/tmp/dsomod-menusync"       /* menuext.c: the items read their files again */

void menuext_say(const char *msg) HIDDEN;
int pspec_live(void) HIDDEN;           /* pspec.c: the analyzer takes samples */
int povl_main(const void *plot) HIDDEN;

typedef struct { uint8_t method, level, spikes; } set_t;
static set_t g_set[2];                 /* the GUI thread writes, a byte at a time */
static volatile int g_raw;             /* somebody needs the points as they are */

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

/* does the filter take the signal away? From about 1000 of the points: m * m *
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

/* less than half the power (-3 dB) is left, in most of the last frames */
static volatile uint8_t g_cut[2];
static void cuts(int ch, int yes)
{
    static int n[2];
    n[ch] += yes ? 1 : -2;
    if (yes && n[ch] >= 8) { n[ch] = 12; g_cut[ch] = 1; }
    else if (n[ch] <= 0) { n[ch] = 0; g_cut[ch] = 0; }
}

/* t: one channel's points in the frame (+4 the points, +8 how many there is
 * room for, +0x20 and +0x28 what is measured, +0x30 and +0x38 what is shown).
 * cut: a point that does not follow the one before it, or 0 */
static int channel(char *t, int ch, int st, int cut)
{
    int16_t *s = *(int16_t **)(t + 4);
    int room = *(int *)(t + 8);
    double a = rd_double(t + 0x20), an = rd_double(t + 0x28), b = rd_double(t + 0x30), bn = rd_double(t + 0x38);
    if (!s || room < 16 || room > 4 * 1024 * 1024) return 0;
    if (!(a >= 0 && an >= 0 && a + an < 1e8)) a = an = 0;
    if (!(b >= 0 && bn >= 0 && b + bn < 1e8)) b = bn = 0;
    if (an < 1) { a = b; an = bn; }
    if (bn < 1) { b = a; bn = an; }
    double lo = a < b ? a : b, hi = a + an > b + bn ? a + an : b + bn;
    /* (the painter looks at one point more on both sides) */
    int from = lo < 2 ? 0 : (int)lo - 2, to = hi + 3 > room ? room : (int)hi + 3, n = to - from;
    if (n < 16 || n > 262144) return 0;
    s += from;
    cut = cut > from + 8 && cut < to - 8 ? cut - from : 0;
    if (cut || n / st < 8) st = 1;
    int now = sm_sigma(s, n, st, SIGMA_MIN);
    if (now > SIGMA_MAX) now = SIGMA_MAX;
    int was = g_sigma[ch];                      /* steady from frame to frame, unless it jumps */
    g_sigma[ch] = !was || now > 2 * was || 2 * now < was ? now : (3 * was + now + 2) / 4;
    int k = -1;
    if (n <= REST_N) {
        k = g_rest_next;
        g_rest_next = (k + 1) % RESTS;
        g_rest[k].s = NULL;
    }
    forget(s);
    set_t o = g_set[ch];
    int cnt = 0, m, pp;
    uint64_t before = power(s, n, &m, &pp);
    int sig = signal_like(before, m, pp);
    int8_t *r = k < 0 ? NULL : g_rest[k].r;
    for (int p = 0; p < st; p++) cnt += one_phase(s, r, p, st, ((cut ? cut : n) - p + st - 1) / st, &o, g_sigma[ch]);
    if (cut) cnt += one_phase(s + cut, r ? r + cut : NULL, 0, 1, n - cut, &o, g_sigma[ch]);
    g_spikes[ch] = cnt;
    cuts(ch, sig && 2 * power(s, n, &m, &pp) < before);
    if (k >= 0) {
        g_rest[k].n = n;
        g_rest[k].sum = look(s, n);
        __sync_synchronize();
        g_rest[k].s = s;
    }
    return n;
}

/* ------------------------------------------------------------ each frame */
static struct { volatile float rate; volatile int raw; } g_now;          /* the last frame's, for the note */
static volatile uint32_t g_frames, g_us, g_us_max;
static volatile int g_st, g_len;

static uint32_t now_us(void)
{
    struct timespec t;
    if (syscall(SYS_clock_gettime, CLOCK_MONOTONIC, &t)) return 0;
    return (uint32_t)t.tv_sec * 1000000u + (uint32_t)(t.tv_nsec / 1000);
}

static int wanted(const set_t *s) { return s->method || s->spikes; }

/* from pmeas.c's frame(), in the acquisition thread. rate: samples a second;
 * points: points a second; sum: they are a min/max summary */
HIDDEN void psmooth_frame(char *frame, double rate, double points, int sum);
HIDDEN void psmooth_frame(char *frame, double rate, double points, int sum)
{
    if (!wanted(&g_set[0]) && !wanted(&g_set[1])) return;
    int raw = g_raw || *(volatile int *)P_TASK != 0;
    g_now.raw = raw;
    if (raw) return;
    const char *buf = *(const char *const *)(frame + 0x1ac);
    if (!buf) return;
    /* scan: the new points run over the last picture, from +0x1b4 on it is the old one */
    int st = 1, cut = *(volatile int *)P_READMODE ? *(const uint16_t *)(frame + 0x1b4) : 0;
    if (sum) st = 2;
    else if (rate > 0 && points > 1.5 * rate && points < 1000 * rate) st = (int)(points / rate + 0.5);
    /* a summary's pairs are the samples here */
    g_now.rate = (float)(sum ? points / 2 : rate);
    uint32_t t0 = now_us();
    int len = 0;
    for (int ch = 0; ch < 2; ch++) {
        if (!wanted(&g_set[ch]) || !*(volatile uint8_t *)(uintptr_t)(P_CH + 32u * (unsigned)ch)) continue;
        char *t = *(char *const *)(buf + 0x24 + 4 * ch);
        if (t) len += channel(t, ch, st, cut);
    }
    uint32_t us = now_us() - t0;
    g_st = st; g_len = len;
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
/* the file's text with every method and spikes setting off, the rest as it is;
 * returns how many were on, or -1 without enough room */
static int all_off(char *out, size_t n, const char *b)
{
    int was_on = 0;
    size_t o = 0;
    while (*b) {
        const char *e = b, *k = b, *eq;
        while (*e && *e != '\n') e++;
        while (*k == ' ' || *k == '\t') k++;
        size_t len = (size_t)(e - b);
        if ((!strncmp(k, "CH1_", 4) || !strncmp(k, "CH2_", 4)) &&
            (!strncmp(k + 4, "METHOD=", 7) || !strncmp(k + 4, "SPIKES=", 7))) {
            eq = k + 11;
            const char *v = eq;
            while (*v == ' ' || *v == '"') v++;
            was_on += strncmp(v, "off", 3) != 0;
            if (o + (size_t)(eq - b) + 4 >= n) return -1;
            memcpy(out + o, b, (size_t)(eq - b)); o += (size_t)(eq - b);
            memcpy(out + o, "off", 3); o += 3;
        } else {
            if (o + len + 1 >= n) return -1;
            memcpy(out + o, b, len); o += len;
        }
        if (*e) { out[o++] = '\n'; e++; }
        b = e;
    }
    out[o] = 0;
    return was_on;
}

static int load(char *b, size_t n)
{
    int got = -1, fd = syscall(SYS_open, SMOOTH_CONF, O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        got = syscall(SYS_read, fd, b, n - 1);
        syscall(SYS_close, fd);
    }
    b[got > 0 ? got : 0] = 0;
    return got > 0 && got < (int)n - 1;       /* all of it */
}

static int store(const char *b)
{
    int n = (int)strlen(b), fd = syscall(SYS_open, SMOOTH_CONF ".new", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return 0;
    int ok = syscall(SYS_write, fd, b, n) == n;
    syscall(SYS_close, fd);
    if (!ok || syscall(SYS_rename, SMOOTH_CONF ".new", SMOOTH_CONF)) return 0;
    fd = syscall(SYS_open, MENU_SYNC, O_WRONLY | O_CREAT | O_CLOEXEC, 0644);
    if (fd >= 0) syscall(SYS_close, fd);
    return 1;
}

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

/* once a second. phoenix keeps the settings before Auto in a file, for Undo
 * Auto: new = Auto was pressed (or asked for over SCPI), gone = undone */
static void auto_key(void)
{
    static uint64_t was;
    static int looked;
    static char old[1024], off[1024], now[1024];
    uint64_t t = written(AUTO_UNDO);
    if (t == was && looked) return;
    int first = !looked;
    was = t; looked = 1;
    if (first) return;
    int whole = load(now, sizeof now);
    if (t) {
        if (whole && all_off(off, sizeof off, now) > 0 && store(off)) {
            memcpy(old, now, sizeof old);
            menuext_say("Auto: smoothing is off now (CH menu, Smooth)");
        } else if (strcmp(now, off)) old[0] = 0;
    } else {
        if (old[0] && whole && !strcmp(now, off) && store(old)) menuext_say("Smoothing is on again, as before Auto");
        old[0] = 0;
    }
}

static void write_stats(void)
{
    char b[200];
    uint32_t f = g_frames;
    int n = snprintf(b, sizeof b, "frames=%u avg_us=%u max_us=%u points=%d every=%d noise64=%d,%d spikes=%d,%d cut=%d,%d\n",
                     (unsigned)f, f ? (unsigned)(g_us / f) : 0, (unsigned)g_us_max, g_len, g_st,
                     g_sigma[0], g_sigma[1], g_spikes[0], g_spikes[1], g_cut[0], g_cut[1]);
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
    uint32_t t = now_us();
    if (once && t - conf_at < 1000000u) return;
    once = 1;
    conf_at = t;
    auto_key();
    read_conf();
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
    static int on_[2], cut_[2];
    if (g_raw || g_now.raw || (!wanted(&g_set[0]) && !wanted(&g_set[1]))) return NULL;
    int on[2], cut[2] = { g_cut[0], g_cut[1] };
    for (int ch = 0; ch < 2; ch++) on[ch] = wanted(&g_set[ch]) && *(volatile uint8_t *)(uintptr_t)(P_CH + 32u * (unsigned)ch);
    if (!on[0] && !on[1]) return NULL;
    if (p.nlines && !memcmp(of, g_set, sizeof of) && rate == g_now.rate && on[0] == on_[0] && on[1] == on_[1] &&
        cut[0] == cut_[0] && cut[1] == cut_[1]) return &p;
    memcpy(of, g_set, sizeof of);
    rate = g_now.rate;
    p.corner = OVL_BL;
    p.box = OVL_BOX_DIM;
    p.style = OVL_ST_PROP;
    p.nlines = 0;
    for (int ch = 0; ch < 2; ch++) {
        const set_t *s = &of[ch];
        char *t = p.line[p.nlines].text, f[24];
        on_[ch] = on[ch]; cut_[ch] = cut[ch];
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
        if (cut[ch]) snprintf(t + n, OVL_COLS - n, "%s cuts the signal", s->method ? "," : " no spikes,");
        else if (s->spikes) snprintf(t + n, OVL_COLS - n, "%s no spikes", s->method ? "," : "");
    }
    return &p;
}
