/* rtlrx.c - an RTL-SDR stick for the receiver (rtlrx.h, docs/RTLSDR.md) */
#include "rtlrx.h"
#include "rdec.h"
#include "rtl.h"
#include "sfft.h"
#include <math.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define KEEP 32768                       /* the last pairs, for the spectrum */
#define CHUNK 16384                      /* bytes read at a time */
#define FULL2 (255.0 * 255.0)            /* (the samples are taken as 2 u - 255) */

static struct {
    rtl_t *r;
    int want, gain, ppm;                 /* tenths of a dB; -1: automatic; the one that is set */
    int auto_i;                          /* automatic: rtl_gains[] of it */
    double lo;                           /* the frequency in the middle */
    int over;
    /* how full the converter is, since the last look */
    uint32_t seen, clip; uint64_t sum2; int peak;
    int64_t look_us, low_us;
    /* the map */
    float *map; double f0; int n, have;
    int hop, hops, tries;
    /* a channel */
    int m, on;
    rdec_t dec;
    uint8_t *keep; int at; uint32_t fresh;
    /* what is missing: bytes against the clock */
    int64_t t0; uint64_t bytes; double base, low; int nlow; uint32_t bad;
    int paused;                          /* by a change of the gain: that is known */
} X = { .want = -1, .auto_i = 22 };

static int64_t now_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000; }

static void gain_to(int tenths) { if (X.r && tenths != X.gain) { rtl_gain(X.r, tenths); X.gain = tenths; X.t0 = 0; X.paused = 1; } }
static void gain_now(void) { gain_to(X.want >= 0 ? X.want : rtl_gains[X.auto_i]); }

int rx_is(void) { return X.r != NULL; }
int rx_locked(void) { return X.r && rtl_locked(X.r); }
const char *rx_tuner(void) { return X.r ? rtl_tuner(X.r) : ""; }
int rx_gain(void) { return X.gain; }
int rx_over(void) { return X.over; }
int rx_waiting(void) { return X.r && X.on; }
double rx_middle(void) { return X.lo; }
void rx_forget(void) { X.have = 0; }

static int wait_for(uint8_t *b, int n);

/* A stick was seen that had stuck: after every start it sent the same bytes, whatever it was tuned to, to every program. A USB reset
 * makes that, and no order of its registers was found that ends it; taking it out does. Real samples have noise: two starts are
 * never alike */
static int frozen(void)
{
    static uint8_t b[2][CHUNK];
    for (int i = 0; i < 2; i++) if (rtl_start(X.r, 100) || wait_for(b[i], CHUNK) || wait_for(b[i], CHUNK)) return 0;      /* (the start is always the same: no signal yet) */
    return !memcmp(b[0], b[1], CHUNK);
}

static int open_it(char *err, size_t n);
int rx_open(char *err, size_t n)
{
    if (X.r) return 0;
    if (open_it(err, n)) return -1;
    gain_to(402);                        /* (with none there might be no noise) */
    const int ice = frozen();
    gain_now();
    if (!ice && !rtl_start(X.r, 1600)) return 0;
    snprintf(err, n, ice ? "The RTL-SDR stick has stuck: take it out and put it in again" : "The RTL-SDR stick gives no samples");
    rx_close();
    return -1;
}

static int open_it(char *err, size_t n)
{
    if (!X.map) X.map = malloc(((size_t)(RX_MOST / RX_DF) + 2 * RX_N) * sizeof *X.map);
    if (!X.keep) X.keep = malloc(KEEP * 2);
    if (!X.map || !X.keep) { snprintf(err, n, "Not enough memory"); return -1; }
    if (!(X.r = rtl_open(err, n))) return -1;
    X.gain = -2; X.on = 0; X.have = 0; X.lo = 0;
    rtl_ppm(X.r, X.ppm);
    if (!(rtl_rate(X.r, RX_FS, 0) > 0)) { snprintf(err, n, "The RTL-SDR stick does not take the sampling rate"); rx_close(); return -1; }
    gain_now();
    if (rtl_freq(X.r, 100e6)) { snprintf(err, n, "The RTL-SDR stick gives no samples"); rx_close(); return -1; }
    return 0;
}

void rx_close(void)
{
    if (X.r) rtl_close(X.r);
    X.r = NULL; X.on = 0; X.have = 0;
}

void rx_set(int gain, int ppm)
{
    if (ppm != X.ppm) { X.ppm = ppm; if (X.r) { rtl_ppm(X.r, ppm); if (X.lo > 0) rtl_freq(X.r, X.lo); } X.have = 0; }
    X.want = gain;
    if (X.r) gain_now();
}

/* all that waits; -1 gone */
static int drop(void)
{
    static uint8_t b[CHUNK];
    int n;
    while ((n = rtl_read(X.r, b, sizeof b)) > 0) {}
    return n;
}

static int tune(double f)
{
    if (rtl_freq(X.r, f)) return -1;
    X.lo = f;
    return drop();                       /* (the new frequency is settled when the call returns) */
}

/* exactly n bytes; -1: gone, or nothing comes */
static int wait_for(uint8_t *b, int n)      /* (declared above) */
{
    int64_t t = now_us();
    for (int got = 0; got < n; ) {
        int k = rtl_read(X.r, b + got, n - got);
        if (k < 0) return -1;
        got += k;
        if (k) { t = now_us(); continue; }
        if (now_us() - t > 1000000) return -1;
        struct pollfd p = { .fd = rtl_fd(X.r), .events = POLLOUT };
        poll(&p, 1, 20);
    }
    return 0;
}

/* how full the converter is: every 16th pair */
static void level(const uint8_t *b, int n)
{
    uint32_t s = 0;
    for (int i = 0; i + 1 < n; i += 32) {
        int a = 2 * b[i] - 255, c = 2 * b[i + 1] - 255;
        s += (uint32_t)(a * a + c * c) >> 2;
        X.clip += (b[i] == 0) + (b[i] == 255) + (b[i + 1] == 0) + (b[i + 1] == 255);
        X.seen += 2;
    }
    X.sum2 += s;
}
static double full_rms(void) { return X.seen ? sqrt(4.0 * (double)X.sum2 / X.seen) / 255 : 0; }        /* 0 .. 0.7 */
static void level_clear(void) { X.seen = X.clip = 0; X.sum2 = 0; }

/* -------------------------------------------------------- the spectrum */
static sfft_t g_pl;
static int g_n;
static int16_t *g_win;
static int32_t *g_z;
static float *g_sum;
static int plan(int n)
{
    if (g_n == n) return 0;
    if (g_n) sfft_free(&g_pl);
    g_n = 0;
    free(g_win); free(g_z); free(g_sum);
    g_win = malloc((size_t)n * 2); g_z = malloc((size_t)n * 8); g_sum = malloc((size_t)n * 4);
    if (!g_win || !g_z || !g_sum || sfft_init(&g_pl, n)) { free(g_win); free(g_z); free(g_sum); g_win = NULL; g_z = NULL; g_sum = NULL; return -1; }
    for (int i = 0; i < n; i++) g_win[i] = (int16_t)lrint(16383.5 * (1 - cos(2 * M_PI * i / n)));
    g_n = n;
    return 0;
}

/* the mean of looks spectra of n bins, spread over the pairs, the lowest frequency first, in g_sum */
static int power(const uint8_t *b, int pairs, int n, int looks)
{
    if (plan(n) || pairs < n) return -1;
    if (looks < 1) looks = 1;
    memset(g_sum, 0, (size_t)n * 4);
    for (int l = 0; l < looks; l++) {
        const uint8_t *x = b + 2 * (int)((int64_t)(pairs - n) * l / (looks > 1 ? looks - 1 : 1));
        for (int i = 0; i < n; i++) { g_z[2 * i] = (2 * x[2 * i] - 255) * g_win[i] >> 5; g_z[2 * i + 1] = (2 * x[2 * i + 1] - 255) * g_win[i] >> 5; }
        int e = 0;
        sfft_cfft_full(&g_pl, g_z, &e);
        float g = (float)ldexp(1, 2 * e);
        for (int k = 0; k < n; k++) {
            int q = (k + n / 2) & (n - 1);
            int64_t re = g_z[2 * q], im = g_z[2 * q + 1];
            g_sum[k] += (float)(uint64_t)(re * re + im * im) * g;
        }
    }
    /* a sine of 255 is 255 * n / 2 * 32767 / 32 on its bin; a power is spread over 1.5 of them (Hann) */
    float g = (float)(1 / (FULL2 * 0.25 * n * n * 1024.0 * 1024 * 1.5 * looks) / pow(10, X.gain / 100.0));
    for (int k = 0; k < n; k++) g_sum[k] *= g;
    return 0;
}

/* ------------------------------------------------------------- a sweep */
#define HOP_T 19200                      /* pairs a hop: 20 ms */
#define HOP_LOOKS 48
int rx_sweep(double lo, double hi)
{
    if (!X.r) return -1;
    X.on = 0;
    if (hi - lo > RX_MOST) { double m = (lo + hi) / 2; lo = m - RX_MOST / 2; hi = m + RX_MOST / 2; }
    if (lo < RTL_LO) lo = RTL_LO;
    if (hi > RTL_HI) hi = RTL_HI;
    X.hops = (int)ceil((hi - lo) / RX_WIDE - 1e-6);
    if (X.hops < 1) X.hops = 1;
    X.n = X.hops * RX_HOP;
    X.f0 = floor(((lo + hi) / 2 - X.n / 2 * RX_DF) / RX_DF + 0.5) * RX_DF;      /* (on a grid of its own bins: two maps of a place are alike) */
    X.hop = X.have = X.tries = 0;
    rtl_hold(X.r, 100);
    return X.hops;
}

/* more than one of a thousand samples at the end of the scale: that is too much */
static int clipped(void) { return X.seen > 200 && X.clip > X.seen / 1000 + 1; }

int rx_step(void)
{
    static uint8_t b[2 * HOP_T];
    if (!X.r) return -1;
    if (X.hop >= X.hops) return 0;
    if (tune(X.f0 + (X.hop + 0.5) * RX_WIDE)) { rx_close(); return -1; }
    if (wait_for(b, CHUNK) || wait_for(b, sizeof b)) { rx_close(); return -1; }      /* (the block that was being filled is dropped) */
    rtl_quiet(X.r);                      /* (a scope's processor cannot count and receive at a time) */
    level_clear();
    level(b, sizeof b);
    if (clipped() && X.want < 0 && X.auto_i > 2 && X.tries < 9) {      /* less gain, and all of it again: a map has one gain */
        X.auto_i = X.auto_i > 5 ? X.auto_i - 3 : 2;
        X.tries++; X.hop = 0;
        gain_now();
        return X.hops;
    }
    if (power(b, HOP_T, RX_N, HOP_LOOKS)) return -1;
    memcpy(X.map + X.hop * RX_HOP, g_sum + (RX_N - RX_HOP) / 2, RX_HOP * sizeof *X.map);
    if (++X.hop < X.hops) return X.hops - X.hop;
    X.have = 1;
    return 0;
}

const float *rx_map(double *f0, int *n)
{
    if (!X.have) return NULL;
    *f0 = X.f0; *n = X.n;
    return X.map;
}

int rx_covers(double lo, double hi)
{
    if (lo < RTL_LO) lo = RTL_LO;
    if (hi > RTL_HI) hi = RTL_HI;
    return X.have && lo >= X.f0 - RX_DF && hi <= X.f0 + (X.n + 1) * RX_DF;
}

/* ----------------------------------------------------------- a channel */
int rx_listen(double lo, int m)
{
    if (!X.r) return -1;
    gain_now();
    rtl_hold(X.r, 1600);
    if (tune(lo)) { rx_close(); return -1; }
    rdec_open(&X.dec, m);
    X.m = m; X.on = 1; X.at = 0; X.fresh = 0;
    X.t0 = 0; X.nlow = 0; X.base = NAN; X.paused = 0;
    level_clear(); X.look_us = X.low_us = now_us(); X.over = 0;
    return 0;
}

/* The converter should be full, but not overdriven: 3 dB less at once when it is, more after three quiet seconds */
static void gain_look(void)
{
    int64_t t = now_us();
    if (t - X.look_us < 250000 || X.seen < 2000) return;
    double rms = full_rms();
    int bad = clipped();
    X.look_us = t;
    level_clear();
    X.over = bad && (X.want >= 0 || X.auto_i <= 2);
    if (X.want >= 0) return;
    if (bad && X.auto_i > 2) { X.auto_i--; X.low_us = t + 10000000; gain_now(); return; }
    if (rms > 0.08) { if (X.low_us < t) X.low_us = t; return; }      /* (-22 dB) */
    if (t - X.low_us > 3000000 && X.auto_i < RTL_GAINS - 3) { X.auto_i++; X.low_us = t - 2000000; gain_now(); }
}

/* Is a part of the signal missing? The bytes that came lag behind the clock by what the transfers hold, 0 to 9 ms. What the
 * stick had to throw away makes that more for good */
static int missing(int drained)
{
    rtl_count_t c;
    int64_t t = now_us();
    rtl_counts(X.r, &c);
    if (!X.t0) { X.t0 = t; X.bytes = c.bytes; X.bad = c.bad; X.nlow = 0; X.base = NAN; return 0; }
    double lag = (double)(t - X.t0) * 1e-3 - (double)(c.bytes - X.bytes) / (2 * RX_FS) * 1e3;       /* ms */
    if (!drained) {                                                  /* the reader does not catch up: more than the transfers hold is gone */
        if (isnan(X.base)) X.base = 0;                               /* (it was never through with all: slow from the start) */
        double most = X.base + c.room * (c.block / (2 * RX_FS) * 1e3);
        if (!(lag > most + 5)) return 0;
        X.base += lag - most; X.nlow = 0;
        return 1;
    }
    if (!X.nlow || lag < X.low) X.low = lag;
    if (lag < X.base) X.base = lag;                                  /* (never while it is NAN) */
    if (++X.nlow < 10) { int bad = c.bad != X.bad; X.bad = c.bad; return bad; }
    X.nlow = 0;
    if (isnan(X.base)) { X.base = X.low; return 0; }
    int lost = X.low > X.base + 6;
    X.base = lost ? X.low : X.base + 0.1 * (X.low - X.base);          /* (its clock is not ours: up to 0.1 ms a second) */
    return lost;
}

int rx_pairs(int16_t *iq, int max, int *lost)
{
    static uint8_t b[CHUNK] __attribute__((aligned(4)));
    int o = 0;
    *lost = 0;
    if (!X.r || !X.on) return -1;
    const int paused = X.paused;
    X.paused = 0;
    for (;;) {
        if (o + CHUNK / 2 / RD_FM + 2 > max) { *lost = missing(0); break; }
        int n = rtl_read(X.r, b, sizeof b);
        if (n < 0) { rx_close(); return -1; }
        if (!n) { *lost = missing(1); break; }
        n &= ~1;
        level(b, n);
        int k = n < KEEP * 2 - X.at ? n : KEEP * 2 - X.at;            /* a ring */
        memcpy(X.keep + X.at, b, (size_t)k);
        memcpy(X.keep, b + k, (size_t)(n - k));
        X.at = (X.at + n) % (KEEP * 2);
        X.fresh += (uint32_t)n;
        o += rdec_run(&X.dec, b, n / 2, iq + 2 * o);
    }
    if (paused) *lost = 2;
    gain_look();
    return o;
}

void rx_trouble(unsigned *cmds, unsigned *again, unsigned *failed, int *err)
{
    rtl_count_t c = { 0 };
    if (X.r) rtl_counts(X.r, &c);
    *cmds = c.cmds; *again = c.again; *failed = c.failed; *err = c.ctl_err;
}

double rx_full(void) { return 127.5 * RD_GAIN; }

double rx_live(double lo, double hi, int n, float *out)
{
    int N = 256, looks;
    if (!X.r || !X.on || X.fresh < KEEP * 2) return 0;
    while (n && N < 8192 && RX_FS / N > 1.3 * (hi - lo) / n) N *= 2;
    looks = N <= 1024 ? 24 : 32768 / N * 3 / 2;
    /* the ring in its order: turned round in place would cost a copy, so the newer part alone when it is long enough */
    static uint8_t *line;
    if (!line && !(line = malloc(KEEP * 2))) return 0;
    memcpy(line, X.keep + X.at, (size_t)(KEEP * 2 - X.at));
    memcpy(line + KEEP * 2 - X.at, X.keep, (size_t)X.at);
    if (power(line, KEEP, N, looks)) return 0;
    X.fresh = 0;
    double df = RX_FS / N, a = X.lo - RX_FS / 2;                     /* bin k is at a + k df */
    if (N >= 1024) { float m = (g_sum[N / 2 - 3] + g_sum[N / 2 + 3]) / 2; for (int k = -2; k <= 2; k++) if (g_sum[N / 2 + k] > m) g_sum[N / 2 + k] = m; }      /* the tuner's own line in the middle */
    /* the map's bins there */
    if (X.have) {
        int per = N / RX_N;
        for (int i = 0; i < X.n; i++) {
            double k = (X.f0 + i * RX_DF - a) / RX_DF;
            int q = (int)floor(k + 0.5);
            if (q < (RX_N - RX_HOP) / 2 || q >= (RX_N + RX_HOP) / 2) continue;
            float s = 0;
            for (int j = 0; j < per; j++) { int z = q * per + j - per / 2; if (z >= 0 && z < N) s += g_sum[z]; }
            X.map[i] = s;
        }
    }
    if (!n) return 1.5 * df;
    double k0 = (lo - a) / df, k1 = (hi - a) / df;
    if (k1 - k0 > n) sfft_detect(g_sum, N, k0, k1, n, SD_POS, out); else sfft_curve(g_sum, N, k0, k1, n, out);
    for (int i = 0; i < n; i++) if (fabs(lo + (i + 0.5) * (hi - lo) / n - X.lo) > RX_WIDE / 2) out[i] = NAN;
    return 1.5 * df;
}
