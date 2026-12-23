/* sdr_host.c - the receiver on a PC.
 *   sdr_host run FILE FS FC MODE [BW] [OUT.wav]   FILE: samples of the scope's converter, unsigned bytes, 0x80 = 0
 *                                                  (as the FPGA gives them); mixed and decimated with ddc.h as pdeep.c does
 *   sdr_host test                                  made-up signals (make test-sdr)
 */
#include "../../src/dsomod/ddc.h"
#include "../../src/dsomod/ddch.h"
#include "../../src/dsomod/rds.h"
#include "../../src/dsomod/sdr.h"
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int16_t g_mix[2 * DDC_TAB];
static void mix_table(void)
{
    for (int i = 0; i < DDC_TAB; i++) { g_mix[2 * i] = (int16_t)lrint(16384 * cos(2 * M_PI * i / DDC_TAB)); g_mix[2 * i + 1] = (int16_t)lrint(16384 * sin(2 * M_PI * i / DDC_TAB)); }
}

/* as the job asks for it and pdeep.c does it */
static int pairs(const uint8_t *x, int n, double fs, double fc, double bw, int16_t **iq, sdr_t *p)
{
    int mirror, m, d2;
    double fa = sdr_alias(fc, fs, &mirror), want = bw * 2.5 > 20000 ? bw * (p->lite ? 1.25 : 2.5) : 20000;
    int D = ddc_split((int)(fs / want), &m, &d2);
    uint32_t step = (uint32_t)lrint(fa / fs * DDC_TAB);
    static ddc_t d;
    ddc_start(&d, g_mix, step, m, d2);
    int max = n / D + 8;
    int32_t *t = malloc((size_t)max * 8);
    int k = ddc_run(&d, x, n, t, max);
    *iq = malloc((size_t)k * 4);
    double top = 0;
    for (int i = DDC_SETTLE; i < k; i++) { double e = hypot(t[2 * i], t[2 * i + 1]); if (e > top) top = e; }
    double g = top > 0 ? 12000 / top : 1;
    for (int i = DDC_SETTLE; i < k; i++) { (*iq)[2 * (i - DDC_SETTLE)] = (int16_t)lrint(t[2 * i] * g); (*iq)[2 * (i - DDC_SETTLE) + 1] = (int16_t)lrint(t[2 * i + 1] * g); }
    free(t);
    p->fs = fs / D; p->mirror = mirror; p->off = fa - step * fs / DDC_TAB;
    return k - DDC_SETTLE;
}

/* the same out of a fast stream (proll.c, mix_wide()): the plan is r's */
static int pairs_wide(const uint8_t *x, int n, const sdr_rec_t *r, double fc, int16_t **iq, sdr_t *p)
{
    static int32_t tab[DDCW_BLOCKS * DDCW_ROW];
    static ddcw_t d;
    sdr_wide_table(r, tab);
    ddcw_start(&d, tab, r->wide, r->d2);
    int max = n / (8 * r->d2) + 8, k = 0;
    int32_t *t = malloc((size_t)max * 8);
    for (int at = 0, c = 0; at < n - 7; at += c) {       /* in the pieces that the ring gives */
        c = n - at < 2048 ? (n - at) & ~7 : at % 81920 == 79776 ? 2016 : 2048;
        k += ddcw_run(&d, x + at, c, t + 2 * k, max - k);
    }
    *iq = malloc((size_t)k * 4);
    double top = 0;
    for (int i = DDC_SETTLE; i < k; i++) { double e = hypot(t[2 * i], t[2 * i + 1]); if (e > top) top = e; }
    double g = top > 0 ? 12000 / top : 1;
    for (int i = DDC_SETTLE; i < k; i++) { (*iq)[2 * (i - DDC_SETTLE)] = (int16_t)lrint(t[2 * i] * g); (*iq)[2 * (i - DDC_SETTLE) + 1] = (int16_t)lrint(t[2 * i + 1] * g); }
    free(t);
    p->fs = r->out; p->off = sdr_alias(fc, r->fs, &p->mirror) - r->mid;
    /* what a sine of 100 codes should give, by the job's rule (sdr_job.c, sound()) */
    p->deemph = top / (100 / 2.0 * 16384 * 8 * r->d2 * r->d2 * r->d2 * ldexp(1, -ddcw_shift(r->d2)));
    return k - DDC_SETTLE;
}

static void wav(const char *name, const int16_t *v, int n, double rate)
{
    FILE *f = fopen(name, "wb");
    uint32_t r = (uint32_t)lrint(rate), b = (uint32_t)n * 2;
    uint32_t h[11] = { 0x46464952, 36 + b, 0x45564157, 0x20746d66, 16, 0x00010001, r, r * 2, 0x00100002, 0x61746164, b };
    fwrite(h, 1, 44, f); fwrite(v, 2, (size_t)n, f); fclose(f);
}

static int run(int argc, char **argv)
{
    FILE *f = fopen(argv[2], "rb");
    if (!f) return 1;
    static uint8_t x[8100000];
    int n = (int)fread(x, 1, sizeof x, f);
    fclose(f);
    double fs = atof(argv[3]), fc = atof(argv[4]);
    sdr_t p = { 0 };
    for (int i = 0; i < SDR_MODES; i++) if (!strcmp(argv[5], SDR_NAMES[i])) p.mode = i;
    p.bw = argc > 6 && atof(argv[6]) > 0 ? atof(argv[6]) : SDR_BW[p.mode];
    p.deemph = p.mode == SDR_FM ? 50e-6 : 0;
    int16_t *iq;
    int k = pairs(x, n, fs, fc, p.bw, &iq, &p);
    if (sdr_plan(&p)) { puts("rate too low"); return 1; }
    int max = 200000;
    int16_t *pcm = malloc((size_t)max * 2); int32_t *tmp = malloc((size_t)max * 4);
    static rds_t r;
    rds_clear(&r);
    if (p.mode == SDR_FM) rds_start(&r, p.r1);
    double g = 0; sdr_res_t s;
    clock_t c0 = clock();
    int o = sdr_run(&p, iq, k, pcm, tmp, max, &g, &s, p.mode == SDR_FM ? rds_feed : NULL, &r);
    int b = p.mode == SDR_FM ? rds_end(&r) : 0;
    printf("%.3f MHz %s: pairs %d at %.0f, d1 %d n1 %d r1 %.0f d2 %d n2 %d rate %.0f, sound %.3f s, %.0f ms\n", fc / 1e6, argv[5], k, p.fs, p.d1, p.n1, p.r1, p.d2, p.n2, p.rate, o / p.rate, 1e3 * (clock() - c0) / CLOCKS_PER_SEC);
    printf("  level %.0f snr %.1f dB offset %.0f Hz dev %.1f kHz pilot %.2f kHz depth %.2f peak %.1f\n", s.level, s.snr, s.offset, s.dev / 1e3, s.pilot / 1e3, s.depth, s.peak);
    if (p.mode == SDR_FM) printf("  rds: %d of %d blocks, PI %04X '%s' '%s' %s %s\n", b, r.total, r.pi, r.name, r.text, rds_pty(r.pty), r.clock);
    if (argc > 7) wav(argv[7], pcm, o, p.rate);
    return 0;
}

/* ------------------------------------------------------- made-up stations */
static int g_bad;
static void check(int ok, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    fputs(ok ? "ok   " : "FAIL ", stdout); vprintf(fmt, ap); putchar('\n');
    va_end(ap);
    if (!ok) g_bad++;
}

typedef struct { int mode; double f, a; } air_t;         /* a in the converter's steps */
#define BITS 4096
static uint8_t g_bits[BITS];                             /* RDS, as it goes out: the differential code on */
static int g_nbits;

static void rds_make(uint16_t pi, const char *ps, const char *rt)       /* 0A and 2A groups by turns, 4A once */
{
    int n = 0, k = 0, last = 0;
    for (int g = 0; n + 104 <= BITS; g++) {
        uint16_t d[4] = { pi, 0, 0, 0 };
        if (g == 5) { long mjd = 61394; int h = 18, m = 42, o = 6;      /* 2026-12-20 18:42 UTC, +3 h */
            d[1] = (uint16_t)(4 << 12 | 10 << 5 | (mjd >> 15 & 3)); d[2] = (uint16_t)((mjd & 0x7fff) << 1 | h >> 4); d[3] = (uint16_t)((h & 15) << 12 | m << 6 | o); }
        else if (g & 1) { int at = k++ % 16; char c[4]; for (int i = 0; i < 4; i++) c[i] = (size_t)(4 * at + i) < strlen(rt) ? rt[4 * at + i] : (size_t)(4 * at + i) == strlen(rt) ? '\r' : ' ';
            d[1] = (uint16_t)(2 << 12 | 10 << 5 | at); d[2] = (uint16_t)((uint8_t)c[0] << 8 | (uint8_t)c[1]); d[3] = (uint16_t)((uint8_t)c[2] << 8 | (uint8_t)c[3]); }
        else { int at = g / 2 % 4; d[1] = (uint16_t)(1 << 10 | 10 << 5 | 1 << 3 | at); d[2] = 0xe0cd; d[3] = (uint16_t)((uint8_t)ps[2 * at] << 8 | (uint8_t)ps[2 * at + 1]); }
        for (int b = 0; b < 4; b++) { uint32_t w = rds_word(d[b], b); for (int i = 25; i >= 0; i--) { last ^= (int)(w >> i & 1); g_bits[n++] = (uint8_t)last; } }
    }
    g_nbits = n;
}

static uint32_t g_seed = 1;
static double rnd(void) { g_seed = g_seed * 1664525 + 1013904223; return g_seed / 4294967296.0; }

/* what the converter gives: the stations, noise (steps rms), rounded to bytes */
static void air(uint8_t *x, int n, double fs, const air_t *st, int ns, double noise, double t0)
{
    double *ph = calloc((size_t)ns, sizeof *ph);
    for (int i = 0; i < n; i++) {
        double t = t0 + i / fs, v = 0;
        for (int k = 0; k < ns; k++) {
            double c = 2 * M_PI * fmod(st[k].f * t, 1), a = st[k].a;
            switch (st[k].mode) {
            case SDR_AM: v += a * (1 + 0.5 * sin(2 * M_PI * 800 * t)) * cos(c); break;
            case SDR_USB: v += a / 2 * (cos(c + 2 * M_PI * 700 * t) + cos(c + 2 * M_PI * 1900 * t)); break;
            case SDR_LSB: v += a / 2 * (cos(c - 2 * M_PI * 700 * t) + cos(c - 2 * M_PI * 1900 * t)); break;
            case SDR_CW: v += a * cos(c); break;
            case SDR_NFM: v += a * cos(c - 2500 / 1000.0 * cos(2 * M_PI * 1000 * t)); break;
            default: {                                   /* 1 kHz at 45 kHz of deviation, the pilot at 6.75 kHz, RDS at 3 kHz */
                double b = t * 1187.5, u = b - floor(b), r = g_nbits ? sin(2 * M_PI * u) * (g_bits[(long)b % g_nbits] ? 1 : -1) * cos(2 * M_PI * 57000 * t + 0.7) : 0;
                ph[k] += 2 * M_PI * 3000 * r / fs;
                v += a * cos(c - 45 * cos(2 * M_PI * 1000 * t) - 6750 / 19000.0 * cos(2 * M_PI * 19000 * t) + ph[k]);
            } }
        }
        double g = noise ? noise * sqrt(-2 * log(rnd() + 1e-12)) * cos(2 * M_PI * rnd()) : rnd() - 0.5;
        long y = lrint(128 + v + g);
        x[i] = (uint8_t)(y < 0 ? 0 : y > 255 ? 255 : y);
    }
    free(ph);
}

/* the part of a tone in the sound, dB over everything else; the sound's middle */
static double tone(const int16_t *v, int n, double rate, const double *f, int nf, double *amp)
{
    int a = n / 8, b = n - n / 8;
    double *y = malloc((size_t)n * sizeof *y), m = 0, tot = 0, rest = 0;
    for (int i = a; i < b; i++) m += v[i];
    m /= b - a;
    for (int i = a; i < b; i++) { y[i] = v[i] - m; tot += y[i] * y[i]; }
    for (int pass = 0; pass < 3; pass++)
        for (int k = 0; k < nf; k++) {
            double c = 0, s = 0, w = 2 * M_PI * f[k] / rate;
            for (int i = a; i < b; i++) { c += y[i] * cos(w * i); s += y[i] * sin(w * i); }
            c *= 2.0 / (b - a); s *= 2.0 / (b - a);
            for (int i = a; i < b; i++) y[i] -= c * cos(w * i) + s * sin(w * i);
            if (!pass && amp) amp[k] = hypot(c, s);
        }
    for (int i = a; i < b; i++) rest += y[i] * y[i];
    free(y);
    return 10 * log10((tot - rest) / (rest + 1e-9));
}

static uint8_t g_x[8100000];
static int16_t g_pcm[200000];
static int32_t g_tmp[200000];

static double hear(const char *name, int mode, double bw, double fc, double fs, int n, const air_t *st, int ns, double noise, const double *f, int nf, double want, sdr_res_t *s, double *amp, int *len, double *rate, rds_t *r, double t0)
{
    sdr_t p = { 0 };
    p.mode = mode; p.bw = bw ? bw : SDR_BW[mode]; p.deemph = mode == SDR_FM ? 50e-6 : 0;
    air(g_x, n, fs, st, ns, noise, t0);
    int16_t *iq;
    int k = pairs(g_x, n, fs, fc, p.bw, &iq, &p);
    if (sdr_plan(&p)) { check(0, "%s: no plan", name); free(iq); return 0; }
    if (r) rds_start(r, p.r1);
    double g = 0;
    int o = sdr_run(&p, iq, k, g_pcm, g_tmp, 200000, &g, s, r ? rds_feed : NULL, r);
    if (r) rds_end(r);
    free(iq);
    double q = tone(g_pcm, o, p.rate, f, nf, amp);
    if (len) *len = o;
    if (rate) *rate = p.rate;
    int top = 0;
    for (int i = 0; i < o; i++) if (abs(g_pcm[i]) > top) top = abs(g_pcm[i]);
    check(q > want && top > 4000 && top < 32767, "%s: the tone is %.1f dB over the rest (%.0f), %.3f s at %.0f Hz%s, loudest %d", name, q, want, o / p.rate, p.rate, p.mirror ? ", band turned round" : "", top);
    return q;
}

static void test_modes(void)
{
    static const double T1000[] = { 1000 }, T800[] = { 800 }, TS[] = { 700, 1900 }, TC[] = { SDR_CWTONE };
    sdr_res_t s;
    double a[2];
    air_t st[4] = { { SDR_AM, 1.008e6, 20 } };
    hear("AM 1008 kHz", SDR_AM, 0, 1.008e6, 10e6, 4000000, st, 1, 1, T800, 1, 30, &s, a, NULL, NULL, NULL, 0);
    check(fabs(s.depth - 0.5) < 0.05, "AM: depth %.2f", s.depth);
    st[1] = (air_t){ SDR_AM, 1.026e6, 40 };              /* two channels on, twice as strong */
    hear("AM with a stronger neighbour", SDR_AM, 0, 1.008e6, 10e6, 4000000, st, 2, 1, T800, 1, 28, &s, a, NULL, NULL, NULL, 0);
    st[0] = (air_t){ SDR_USB, 14.2e6, 20 };
    hear("USB 14.2 MHz", SDR_USB, 0, 14.2e6, 50e6, 4000000, st, 1, 1, TS, 2, 25, &s, a, NULL, NULL, NULL, 0);
    check(fabs(20 * log10(a[0] / a[1])) < 1.5, "USB: the two tones are equal to %.1f dB", fabs(20 * log10(a[0] / a[1])));
    hear("USB, odd fold", SDR_USB, 0, 14.2e6, 25e6, 4000000, st, 1, 1, TS, 2, 25, &s, a, NULL, NULL, NULL, 0);
    st[0] = (air_t){ SDR_LSB, 7.1e6, 20 };
    hear("LSB 7.1 MHz", SDR_LSB, 0, 7.1e6, 25e6, 4000000, st, 1, 1, TS, 2, 25, &s, a, NULL, NULL, NULL, 0);
    hear("LSB, odd fold", SDR_LSB, 0, 7.1e6, 10e6, 4000000, st, 1, 1, TS, 2, 25, &s, a, NULL, NULL, NULL, 0);
    st[1] = (air_t){ SDR_USB, 7.1e6, 40 };               /* the other side band, twice as strong */
    hear("LSB with the other side band in use", SDR_LSB, 0, 7.1e6, 25e6, 4000000, st, 2, 1, TS, 2, 25, &s, a, NULL, NULL, NULL, 0);
    st[0] = (air_t){ SDR_CW, 14.02e6, 10 };
    st[1] = (air_t){ SDR_CW, 14.0215e6, 30 };            /* 1.5 kHz on */
    hear("CW 14.02 MHz", SDR_CW, 0, 14.02e6, 50e6, 4000000, st, 2, 1, TC, 1, 25, &s, a, NULL, NULL, NULL, 0);
    hear("CW, odd fold", SDR_CW, 0, 14.02e6, 25e6, 4000000, st, 2, 1, TC, 1, 25, &s, a, NULL, NULL, NULL, 0);
    st[0] = (air_t){ SDR_NFM, 145.5e6, 20 };
    hear("NFM 145.5 MHz", SDR_NFM, 0, 145.5e6, 50e6, 4000000, st, 1, 1, T1000, 1, 25, &s, a, NULL, NULL, NULL, 0);
    check(fabs(s.dev - 2500) < 250 && fabs(s.offset) < 30, "NFM: %.0f Hz of deviation, %.0f Hz off", s.dev, s.offset);
    st[0].f += 700;
    hear("NFM, 700 Hz off", SDR_NFM, 0, 145.5e6, 25e6, 4000000, st, 1, 1, T1000, 1, 25, &s, a, NULL, NULL, NULL, 0);
    check(fabs(s.offset - 700) < 40, "NFM: 700 Hz off, %.0f found", s.offset);

    static rds_t r;
    rds_clear(&r);
    rds_make(0x3abc, "RADYO 1 ", "Merhaba d\x99nya, \x9c""ark\x9e: DSO");        /* (letters of the RDS table) */
    st[0] = (air_t){ SDR_FM, 103.6e6, 20 };
    hear("FM 103.6 MHz", SDR_FM, 0, 103.6e6, 50e6, 8000000, st, 1, 1, T1000, 1, 35, &s, a, NULL, NULL, &r, 0);
    check(fabs(s.pilot - 6750) < 500 && fabs(s.offset) < 300, "FM: pilot at %.2f kHz, %.0f Hz off", s.pilot / 1e3, s.offset);
    check(r.last >= r.total - 1 && r.total >= 6 && r.pi == 0x3abc, "RDS: %d of %d blocks, PI %04X", r.last, r.total, (unsigned)r.pi);
    /* a weak one, and the texts over several pieces */
    for (int i = 1; i < 24; i++) {
        air(g_x, 4000000, 25e6, st, 1, 8, i * 1.21);
        int16_t *iq; sdr_t p = { .mode = SDR_FM, .bw = SDR_BW[SDR_FM], .deemph = 50e-6 }; double g = 0;
        int k = pairs(g_x, 4000000, 25e6, 103.6e6, p.bw, &iq, &p);
        sdr_plan(&p); rds_start(&r, p.r1); sdr_run(&p, iq, k, g_pcm, g_tmp, 200000, &g, &s, rds_feed, &r); rds_end(&r); free(iq);
    }
    check(r.bad * 10 < r.blocks && r.groups > 20, "RDS: 24 pieces at 0.16 s, %d groups, %d of %d blocks wrong", r.groups, r.bad, r.blocks);
    check(!strcmp(r.name, "RADYO 1") && r.text[0] && r.pty == 10, "RDS: name '%s', text '%s', clock '%s', %s", r.name, r.text, r.clock, rds_pty(r.pty));
}

static void test_rds(void)
{
    static rds_t r;
    static uint8_t b[BITS];
    rds_clear(&r);
    rds_make(0x1234, "DSO MOD ", "Istasyon: \xec\xf0");
    for (int i = 0; i < g_nbits; i++) b[i] = (uint8_t)(g_bits[i] ^ (i ? g_bits[i - 1] : 0));
    int n = rds_bits(&r, b + 37, g_nbits - 37);          /* starts anywhere */
    check(n > 100 && r.pi == 0x1234 && !strcmp(r.name, "DSO MOD"), "RDS bits: %d blocks, '%s' '%s' %s", n, r.name, r.text, r.clock);
    check(!strcmp(r.clock, "2026-12-20 21:42"), "RDS: the clock, %s", r.clock);
    check(!strncmp(r.text, "Istasyon: ", 10), "RDS: the text, %s", r.text);
    char o[200];
    rds_plain(r.text, o, sizeof o);
    int plain = 1;
    for (char *c = o; *c; c++) if (*c & 0x80) plain = 0;
    check(plain, "RDS: the text in plain letters, %s", o);
    rds_clear(&r);
    for (int i = 0; i < BITS; i++) b[i] = rnd() > 0.5;
    n = rds_bits(&r, b, BITS);
    check(r.groups == 0 || !r.name[0], "RDS: noise gives no name (%d blocks by chance)", n);
}

static float g_p[8192];
static void test_choose(void)
{
    const double df = 500e6 / 8192;
    sdr_rec_t r;
    for (int i = 0; i < 8192; i++) g_p[i] = 1e-3f;
    #define PUT(f, a) g_p[(int)((f) / df)] = (float)(a)
    PUT(103.6e6, 1); PUT(99.0e6, 1); PUT(88.2e6, 1);
    int rc = sdr_choose(g_p, 8192, df, 103.6e6, 200e3, SDR_FM, SDR_AUTO, 1e-6, 0, &r);
    check(rc == 0 && r.fold > 10 && r.t > 0.05, "FM: %d points at %g s/div = %.1f MSa/s, %.2f s, %.0f dB over what falls onto it", r.depth, r.tdiv, r.fs / 1e6, r.t, r.fold);
    double auto_t = r.t;
    sdr_choose(g_p, 8192, df, 103.6e6, 200e3, SDR_FM, SDR_LONG, 1e-6, 0, &r);
    check(r.t >= auto_t, "FM: Long gives %.2f s at %.1f MSa/s, %.0f dB", r.t, r.fs / 1e6, r.fold);
    sdr_choose(g_p, 8192, df, 103.6e6, 200e3, SDR_FM, SDR_CLEAN, 1e-6, 0, &r);
    check(r.t <= auto_t, "FM: Clean gives %.2f s at %.1f MSa/s, %.0f dB", r.t, r.fs / 1e6, r.fold);
    {
        sdr_rec_t a2, sm;
        sdr_choose(g_p, 8192, df, 103.6e6, 200e3, SDR_FM, SDR_LONG, 0.24e-6, 1, &a2);
        sdr_choose(g_p, 8192, df, 103.6e6, 200e3, SDR_FM, SDR_SMOOTH, 0.24e-6, 1, &sm);
        double ha = a2.t / (a2.depth / a2.fs + a2.n * 0.24e-6 + 0.7), hs = sm.t / (sm.depth / sm.fs + sm.n * 0.24e-6 + 0.7);
        check(hs >= ha && sm.fs <= a2.fs, "FM: Smooth hears %.0f %% of the time at %.1f MSa/s (%.0f dB), Long %.0f %% at %.1f MSa/s (%.0f dB)", 100 * hs, sm.fs / 1e6, sm.fold, 100 * ha, a2.fs / 1e6, a2.fold);
    }
    PUT(103.6e6 - 50e6, 10);                             /* a strong one that folds onto it at 50 and at 25 MSa/s */
    sdr_choose(g_p, 8192, df, 103.6e6, 200e3, SDR_FM, SDR_AUTO, 1e-6, 0, &r);
    check(r.fold > 10 && fabs(fmod(50e6, r.fs)) > 1, "FM with one that folds at 50 MSa/s: takes %.1f MSa/s, %.0f dB", r.fs / 1e6, r.fold);
    /* a band with a station every 200 kHz: 100.4 MHz has its mirror, 99.6 MHz, on it at 10, 25 and 50 MSa/s */
    memset(g_p, 0, sizeof g_p);
    for (int i = 0; i < 8192; i++) g_p[i] = 1e-3f;
    for (double f = 87.6e6; f < 108e6; f += 200e3) PUT(f, 0.3 + 0.7 * fabs(sin(f / 1e6 * 2.3)));
    PUT(99.6e6, 0.8); PUT(100.4e6, 1);
    sdr_choose(g_p, 8192, df, 100.4e6, 200e3, SDR_FM, SDR_AUTO, 0.6e-6, 0, &r);
    double fold0 = r.fold, t0 = r.t;
    rc = sdr_choose(g_p, 8192, df, 100.4e6, 200e3, SDR_FM, SDR_AUTO, 0.6e-6, 1, &r);
    check(!rc && (r.fold > fold0 || r.t > 2 * t0), "100.4 MHz in a full band: %.2f s, %.0f dB with phoenix's rates, %.2f s, %.0f dB at 250 / %d MSa/s", t0, fold0, r.t, r.fold, r.div);
    memset(g_p, 0, sizeof g_p);
    PUT(103.6e6, 1); PUT(99.0e6, 1); PUT(88.2e6, 1); PUT(53.6e6, 10);
    spd_rec_t q;
    double base;
    int mirror = 0, got = sdr_look(g_p, 8192, df, 145.45e6, 145.55e6, 4.5e-3, &q, &base, &mirror);
    check(!got && q.t > 2e-3, "100 kHz round 145.5 MHz: %d points, %.1f MSa/s, %.2f ms, %d samples", q.depth, q.fs / 1e6, q.t * 1e3, q.n);
    double fa = q.step * q.fs / DDC_TAB, f = mirror ? base - fa : base + fa;
    check(fabs(f - 145.5e6) < 30e3, "its middle is at %.3f MHz", f / 1e6);
    check(sdr_look(g_p, 8192, df, 118e6, 137e6, 50e-6, &q, &base, &mirror), "118 to 137 MHz lies over an edge of every rate");
    int m, d2, bad = 0;
    for (int d = 1; d < 8192; d++) { int e = sdr_split(d, &m, &d2); if (e > d || e < d * 0.75 || m * d2 != e || m > 8 || d2 > 1024) bad++; }
    check(!bad, "the reader's factors: %d of 8191 wrong", bad);
    int mir;
    check(fabs(sdr_alias(103.6e6, 50e6, &mir) - 3.6e6) < 1 && !mir, "103.6 MHz at 50 MSa/s is at 3.6 MHz");
    check(fabs(sdr_alias(14.2e6, 25e6, &mir) - 10.8e6) < 1 && mir, "14.2 MHz at 25 MSa/s is at 10.8 MHz, turned round");
}

static void test_stations(void)
{
    static float p[4096];
    const double df = 20.5e6 / 4096, f0 = 87.5e6;
    for (int seed = 0, all = 0; seed < 20; seed++) {     /* noise alone */
        for (int i = 0; i < 4096; i++) p[i] = (float)(-log(rnd() + 1e-12));
        sdr_st_t st[64];
        all += sdr_stations(p, 4096, f0, df, 87.5e6, 108e6, 87.5e6, 100e3, 200e3, 0, 6, st, 64);
        if (seed == 19) check(all <= 2, "20 bands of noise: %d stations", all);
    }
    static const double at[4] = { 88.2e6, 99.0e6, 99.4e6, 103.6e6 };
    for (int i = 0; i < 4096; i++) { double f = f0 + (i + .5) * df; for (int k = 0; k < 4; k++) if (fabs(f - at[k]) < 60e3) p[i] += 40; }
    sdr_st_t st[64];
    int n = sdr_stations(p, 4096, f0, df, 87.5e6, 108e6, 87.5e6, 100e3, 200e3, 0, 6, st, 64), good = n == 4;
    for (int i = 0; i < n && i < 4; i++) good &= fabs(st[i].f - at[i]) < 1e3;
    check(good, "4 stations: %d found, %.1f %.1f %.1f %.1f MHz", n, st[0].f / 1e6, st[1].f / 1e6, st[2].f / 1e6, st[3].f / 1e6);
    /* bins wider than the channels: one carrier is one station; and a side band's frequency */
    for (int i = 0; i < 4096; i++) p[i] = (float)(-log(rnd() + 1e-12));
    { double k = 3.5e6 / 30e3; for (int i = (int)k - 3; i <= (int)k + 4; i++) { double x = i - k, h = fabs(x) < 1e-6 ? 1 : sin(M_PI * x) / (M_PI * x) / (1 - x * x + 1e-9); p[i] += (float)(1e6 * h * h); } }
    n = sdr_stations(p, 19000 / 30, 118e6, 30e3, 118e6, 137e6, 118e6, 50e3 / 3, 8e3, 0, 10, st, 64);
    check(n == 1 && fabs(st[0].f - 121.5e6) < 20e3, "one strong carrier in wide bins: %d found, %.4f MHz", n, st[0].f / 1e6);
    for (int i = 0; i < 4096; i++) p[i] = (float)(-log(rnd() + 1e-12));
    for (int i = 0; i < 4096; i++) { double f = 14.19e6 + i * 20; if (f > 14.2003e6 && f < 14.2027e6) p[i] += 50; }
    n = sdr_stations(p, 1000, 14.19e6, 20, 14.19e6, 14.21e6, 0, 100, 2.8e3, 1.4e3, 6, st, 64);
    check(n == 1 && fabs(st[0].f - 14.2001e6) < 300, "a voice in the upper side band: %d found, %.4f MHz", n, st[0].f / 1e6);
}

/* sdr_band(): a band with a station every 200 kHz, no quiet channel in it, of many strengths; bins of 31 kHz with the evenness of a
 * hundred looks. And the rate that sdr_gapless() chooses out of the same bins, with their sums, is as good as it says: sdr_fold()
 * without the sums weighs the bins at a channel's ends a little differently, up to 0.3 dB. (The other tests keep their random numbers) */
static void test_band(void)
{
    enum { N = 4097 };
    static float p[N];
    const double df = 250e6 / 8192;
    int wrong = 0, missed = 0, weak = 0, all = 0, most = 0;
    double off = 0;
    const uint32_t seed0 = g_seed;
    for (int seed = 0; seed < 8; seed++) {
        static double at[103], db[103];
        int ns = 0;
        for (int i = 0; i < N; i++) p[i] = 0.02f;
        for (double f = 87.6e6; f < 107.95e6; f += 200e3) {
            at[ns] = f; db[ns] = rnd() < 0.15 ? 0 : 5 + 20 * rnd(); ns++;
            double w = 30e3 + 15e3 * rnd(), sum = 0;             /* how wide its sound makes it at the moment */
            for (int go = 0; go < 2; go++) for (int i = (int)((f - 2e5) / df); i <= (int)((f + 2e5) / df); i++) {
                double x = (i * df - f) / w, h = exp(-x * x / 2);
                if (go) p[i] += (float)(pow(10, db[ns - 1] / 10) * h / sum); else sum += h;
            }
        }
        for (int i = 0; i < N; i++) { double g = 0; for (int k = 0; k < 12; k++) g += rnd(); p[i] *= (float)(1 + 0.1 * (g - 6)); }
        sdr_st_t st[110];
        int n = sdr_band(p, N, df, 87.5e6, 108e6, 87.5e6, 100e3, 200e3, 4, st, 110);
        all += n;
        if (n > most) most = n;
        for (int i = 0; i < n; i++) {
            int k = (int)lrint((st[i].f - 87.6e6) / 200e3);
            if (fabs(st[i].f - at[k < 0 ? 0 : k > 102 ? 102 : k]) > 1e3) wrong++;
            sdr_rec_t r = { .fold = -99 };
            double best = -99;
            for (int q = 8; q < 32; q++) { double f = sdr_fold(p, N, df, st[i].f, 200e3, 250e6 / q); if (f > best) best = f; }
            if (fabs(best - st[i].q) > off) off = fabs(best - st[i].q);
            if (best < 3.6) weak++;
            if (sdr_gapless(p, N, df, st[i].f, 200e3, SDR_FM, 1.6e6, 0, 0, 1, 0, &r) || fabs(r.fold - sdr_fold(p, N, df, st[i].f, 200e3, r.fs)) > 0.35) wrong++;
        }
        for (int k = 0; k < ns; k++) {                           /* one that is heard at some rate has to be there, but not next to one of 7 dB more */
            double best = -99;
            int there = 0;
            for (int q = 8; q < 32; q++) { double f = sdr_fold(p, N, df, at[k], 200e3, 250e6 / q); if (f > best) best = f; }
            for (int i = 0; i < n; i++) there |= fabs(st[i].f - at[k]) < 1e3;
            if (db[k] > 8 && best > 5 && !there && (!k || db[k - 1] < db[k] + 7) && (k == ns - 1 || db[k + 1] < db[k] + 7)) missed++;
        }
    }
    check(!wrong && !weak && !missed && all > 8 * 30 && off < 0.35, "a band full of stations: %d found in 8 bands (%d at most), %d wrong, %d too weak, %d missed, dB off by %.2f", all, most, wrong, weak, missed, off);
    for (int i = 0; i < N; i++) p[i] = (float)(1 + 0.1 * (rnd() - 0.5));
    sdr_st_t st[110];
    int n = sdr_band(p, N, df, 87.5e6, 108e6, 87.5e6, 100e3, 200e3, 4, st, 110);
    memset(p, 0, sizeof p);
    int z = sdr_band(p, N, df, 87.5e6, 108e6, 87.5e6, 100e3, 200e3, 4, st, 110);
    check(!n && !z, "noise alone, and nothing at all: %d and %d stations", n, z);
    g_seed = seed0;
}

/* Gapless: a stream in pieces of all sizes is the same sound as all of it at
 * once, the joints cannot be heard, and a stronger signal (pairs 2x smaller
 * from the middle on) does not make it quieter */
/* FM radio in a stream: the light demodulator (sdr.c, fm_lite()) against the usual one, alone, between
 * strong neighbours, with another station on the same place after the fold, and in pieces of all sizes */
static void test_fm_stream(void)
{
    static const double T1000[] = { 1000 };
    static sdr_cont_t ct;
    static int16_t all[200000];
    const int n = 2400000;
    const struct { const char *name; double fs, f, noise; int ns; double least; } C[] = {
        { "alone", 250e6 / 160, 102.6e6, 0, 1, 44 },
        { "alone, the band turned round", 250e6 / 157, 103.6e6, 0, 1, 44 },
        { "neighbours at 200 kHz, twice as strong", 250e6 / 160, 102.6e6, 0, 3, 40 },
        { "another station 8 dB weaker on its place", 250e6 / 160, 102.6e6, 0, -2, 30 },
        { "at 1.0 MSa/s", 250e6 / 250, 102.4e6, 0, 1, 44 },
    };
    for (unsigned c = 0; c < sizeof C / sizeof C[0]; c++) {
        air_t st[3] = { { SDR_FM, C[c].f, 20 }, { SDR_NFM, C[c].f + 200e3, 40 }, { SDR_NFM, C[c].f - 200e3, 40 } };
        if (C[c].ns < 0) st[1] = (air_t){ SDR_CW, C[c].f + 10 * C[c].fs + 30e3, 8 };
        air(g_x, n, C[c].fs, st, C[c].ns < 0 ? -C[c].ns : C[c].ns, C[c].noise, 0);
        double q[3], a[1];
        int o = 0, whole = 0, pieces = 0;
        sdr_res_t s[2];
        for (int lite = 0; lite < 2; lite++) {
            sdr_t p = { 0 };
            double g = 0;
            int16_t *iq;
            p.mode = SDR_FM; p.bw = SDR_BW[SDR_FM]; p.lite = lite; p.deemph = 50e-6;
            int k = pairs(g_x, n, C[c].fs, C[c].f, p.bw, &iq, &p);
            if (sdr_plan(&p)) { check(0, "FM in a stream, %s: no plan", C[c].name); free(iq); return; }
            p.cont = &ct;
            memset(&ct, 0, sizeof ct);
            whole = sdr_run(&p, iq, k, g_pcm, g_tmp, 200000, &g, &s[lite], NULL, NULL);
            q[lite] = tone(g_pcm, whole, p.rate, T1000, 1, a);
            if (lite) {
                sdr_res_t u;
                memset(&ct, 0, sizeof ct);
                g = 0;
                for (int at = 0; at < k; pieces++) {
                    int len = 700 + (pieces * 7919) % 4100;
                    if (len > k - at) len = k - at;
                    int got = sdr_run(&p, iq + 2 * at, len, g_pcm, g_tmp, 200000, &g, &u, NULL, NULL);
                    memcpy(all + o, g_pcm, (size_t)got * 2);
                    o += got; at += len;
                }
                q[2] = tone(all, o, p.rate, T1000, 1, a);
            }
            free(iq);
        }
        check(o == whole && q[1] > C[c].least && (q[1] > q[0] - 1.5 || q[0] > 45) && q[2] > q[1] - 1.5,    /* (its own noise is 47 dB down) */
              "FM in a stream, %s: the tone %.1f dB over the rest (%.1f as in a piece), %.1f in %d pieces; snr %.1f (%.1f), off %.0f Hz (%.0f), deviation %.1f kHz (%.1f), pilot %.0f (%.0f)", C[c].name,
              q[1], q[0], q[2], pieces, s[1].snr, s[0].snr, s[1].offset, s[0].offset, s[1].dev / 1e3, s[0].dev / 1e3, s[1].pilot, s[0].pilot);
    }
}

/* FM radio in a fast stream (ddcw.h): against ddc.h on the same samples, wherever the station falls to */
static void test_wide(void)
{
    static const double T1000[] = { 1000 };
    static sdr_cont_t ct;
    const double df = 500e6 / 8192;
    const int n = 3000000;
    const struct { const char *name; double f, noise; int div, others; double least; } C[] = {
        { "2.4 MHz at 10 MSa/s", 102.4e6, 0, 25, 0, 55 },
        { "0.3 MHz at 10 MSa/s", 100.3e6, 0, 25, 0, 55 },
        { "4.6 MHz, the band turned round", 95.4e6, 0, 25, 0, 55 },
        { "at 8.62 MSa/s", 101.7e6, 0, 29, 0, 55 },
        { "between stations twice as strong 0.4 MHz away", 97.5e6, 0, 25, 1, 45 },
        { "another station 9 dB weaker on its place", 102.4e6, 0, 25, 2, 30 },
    };
    for (unsigned c = 0; c < sizeof C / sizeof C[0]; c++) {
        double fs = 250e6 / C[c].div, q[2], a[1];
        air_t st[4] = { { SDR_FM, C[c].f, 20 }, { SDR_NFM, C[c].f + 400e3, 40 }, { SDR_NFM, C[c].f - 400e3, 40 }, { SDR_NFM, C[c].f - 1250e3, 40 } };
        if (C[c].others == 2) st[1] = (air_t){ SDR_NFM, C[c].f - fs + 30e3, 7 };
        air(g_x, n, fs, st, C[c].others == 1 ? 4 : 1 + C[c].others / 2, C[c].noise, 0);
        sdr_rec_t r;
        if (sdr_wide_plan(C[c].f, 200e3, SDR_FM, C[c].div, &r)) { check(0, "FM in a fast stream, %s: no plan", C[c].name); continue; }
        double size = 0;
        sdr_res_t s[2];
        for (int w = 0; w < 2; w++) {
            sdr_t p = { 0 };
            double g = 0;
            int16_t *iq;
            p.mode = SDR_FM; p.bw = 200e3; p.lite = 1;
            int k = w ? pairs_wide(g_x, n, &r, C[c].f, &iq, &p) : pairs(g_x, n, fs, C[c].f, p.bw, &iq, &p);
            if (w) size = p.deemph;
            p.deemph = 50e-6;
            if (sdr_plan(&p)) { check(0, "FM in a fast stream, %s: no plan", C[c].name); free(iq); return; }
            p.cont = &ct;
            memset(&ct, 0, sizeof ct);
            int o = sdr_run(&p, iq, k, g_pcm, g_tmp, 200000, &g, &s[w], NULL, NULL);
            q[w] = tone(g_pcm, o, p.rate, T1000, 1, a);
            free(iq);
        }
        check(q[1] > C[c].least && (q[1] > q[0] - 1.5 || q[0] > 45) && fabs(s[1].offset - s[0].offset) < 300 && (C[c].others || fabs(size * 100 / 20 - 1) < 0.12),
              "FM in a fast stream, %s: the tone %.1f dB over the rest (%.1f by ddc.h), offset %.0f Hz (%.0f), deviation %.1f kHz (%.1f); m 8, d2 %d, %d blocks, middle %.4f MHz, %.0f pairs a second, level %.2f", C[c].name,
              q[1], q[0], s[1].offset, s[0].offset, s[1].dev / 1e3, s[0].dev / 1e3, r.d2, r.wide, r.mid / 1e6, r.out, size * 100 / 20);
    }
    /* which of them: a band full of stations asks for the fast one, a station that stands alone does not */
    for (int full = 0; full < 2; full++) {
        for (int i = 0; i < 8192; i++) g_p[i] = 1e-6f;
        for (double f = 88.1e6; full && f < 108e6; f += df) g_p[lrint(f / df)] = 0.02f;
        g_p[lrint(102.4e6 / df)] = 1;
        sdr_rec_t r;
        int rc = sdr_gapless(g_p, 8192, df, 102.4e6, 200e3, SDR_FM, 1.6e6, 10.5e6, 0, 0, 0, &r);
        check(!rc && (full ? r.wide && r.fs > 5e6 : !r.wide && r.fs <= 1.6e6) && r.fold > 6 && r.out >= 250e3, "FM Gapless, %s: %.2f MSa/s (%s), %.0f dB over what falls onto it, %.0f pairs a second",
              full ? "a full band" : "the station alone", r.fs / 1e6, r.wide ? "fast" : "slow", r.fold, r.out);
    }
}

/* a tone in the samples that marks[] calls real, dB over the rest of them; *at: its phase at the runs' sample 0, turns */
static double tone_at(const int16_t *v, const sdr_runs_t *u, double rate, double f, double *at)
{
    /* least squares with a constant, by hand: three unknowns */
    double A[3][4] = { { 0 } }, tot = 0, n = 0, m = 0;
    for (int pass = 0; pass < 2; pass++) {
        double rest = 0;
        for (int i = 0; i < u->nmarks; i++) for (int j = u->marks[i][0]; j < u->marks[i][0] + u->marks[i][1]; j++) {
            double w = 2 * M_PI * fmod(f / rate * ((double)u->from + j), 1), b[3] = { cos(w), sin(w), 1 };
            if (!pass) { for (int r = 0; r < 3; r++) { for (int c = 0; c < 3; c++) A[r][c] += b[r] * b[c]; A[r][3] += b[r] * v[j]; } n++; m += v[j]; continue; }
            double e = v[j] - A[0][3] * b[0] - A[1][3] * b[1] - A[2][3];
            rest += e * e; tot += (v[j] - m) * (v[j] - m);
        }
        if (pass) { *at = atan2(A[1][3], A[0][3]) / (2 * M_PI); return 10 * log10((tot - rest) / (rest + 1e-9)); }
        m /= n;
        for (int r = 0; r < 3; r++) {
            double d = A[r][r];
            for (int c = 0; c < 4; c++) A[r][c] /= d;
            for (int q = 0; q < 3; q++) if (q != r) { double g = A[q][r]; for (int c = 0; c < 4; c++) A[q][c] -= g * A[r][c]; }
        }
    }
    return 0;
}

/* FM radio faster than the wire: runs of the stream, the rest left out. What is real in the sound, and that it stays in step */
static void test_runs(void)
{
    static sdr_cont_t ct;
    static int32_t tab[DDCW_BLOCKS * DDCW_ROW], out[2 * 300000];
    static int16_t iq[2 * 300000], marks[2000][2];
    static uint32_t at[2000];
    static ddcw_t d;
    const int n = 8000000;
    const struct { double f, a2; int div; double least; } C[] = { { 102.4e6, 0, 18, 30 }, { 98.3e6, 0, 14, 30 }, { 106.1e6, 0, 12, 30 }, { 91.7e6, 0, 10, 30 }, { 89.9e6, 0, 8, 30 }, { 91.7e6, 7, 10, 22 } };
    for (unsigned c = 0; c < sizeof C / sizeof C[0]; c++) {
        sdr_rec_t r;
        if (sdr_runs_plan(C[c].f, 200e3, SDR_FM, C[c].div, &r)) { check(0, "FM with parts left out, by %d: no plan", C[c].div); continue; }
        air_t st[2] = { { SDR_FM, C[c].f, 20 }, { SDR_NFM, C[c].f - r.fs + 30e3, C[c].a2 } };
        air(g_x, n, r.fs, st, 2, 0, 0);
        sdr_wide_table(&r, tab);
        ddcw_start(&d, tab, r.wide, r.d2);
        int K = r.run / (8 * r.d2), k = 0, nr = 0, play = 2;
        for (long u = 3, a; (a = u * r.unit) + r.run <= n && nr < 2000; ) {
            at[nr++] = (uint32_t)u;
            ddcw_again(&d);
            int got = 0;
            for (int i = 0; i < r.run; ) { int m = r.run - i < 2048 ? r.run - i : 2048; got += ddcw_run(&d, g_x + a + i, m, out + 2 * (k + got), 256); i += m; }
            if (got != K) { check(0, "FM with parts left out: %d pairs, not %d", got, K); return; }
            k += K;
            u += lrint((r.run / 12.2e6 + 230e-6) * r.fs / r.unit) + (long)(rnd() * (2 * play + 1)) - play;
        }
        double top = 1;
        for (int i = 0; i < k; i++) if (i % K > 2) { double e = hypot(out[2 * i], out[2 * i + 1]); if (e > top) top = e; }
        for (int i = 0; i < 2 * k; i++) { long v = lrint(out[i] * (12000 / top)); iq[i] = (int16_t)(v > 16000 ? 16000 : v < -16000 ? -16000 : v); }
        sdr_runs_t u = { .pairs = K, .marks = marks, .max = 2000 };
        sdr_t p = { .mode = SDR_FM, .bw = 200e3, .lite = 1, .runs = &u, .cont = &ct, .fs = r.out };
        p.off = sdr_alias(C[c].f, r.fs, &p.mirror) - r.mid;
        if (sdr_plan(&p)) { check(0, "FM with parts left out: the demodulator has no plan"); return; }
        memset(&ct, 0, sizeof ct);
        double g = 0, q[2], ph[2], real = 0;
        uint32_t end = 0;
        int joined = 1;
        sdr_res_t s = { 0 };
        for (int half = 0; half < 2; half++) {
            u.at = at + half * (nr / 2); u.n = nr / 2;
            int o = sdr_run(&p, iq + 2 * half * (nr / 2) * K, u.n * K, g_pcm, g_tmp, 200000, &g, &s, NULL, NULL);
            q[half] = tone_at(g_pcm, &u, p.rate, 1000, &ph[half]);
            if (half && u.from != end) joined = 0;
            end = u.from + (uint32_t)o;
            real = 0;
            for (int i = 0; i < u.nmarks; i++) real += u.marks[i][1];
            real /= o;
        }
        double step = fabs(ph[1] - ph[0] - floor(ph[1] - ph[0] + 0.5));
        check(q[0] > C[c].least && q[1] > C[c].least && joined && step < 0.01 && fabs(real / r.share - 1) < 0.15 && fabs(s.offset) < 1500,
              "FM with parts left out, %.2f MSa/s%s: %.0f %% is real (planned %.0f), the tone in it %.1f and %.1f dB over the rest, in step to %.3f turns, offset %.0f Hz, snr %.1f; runs of %d pairs, %d samples each",
              r.fs / 1e6, C[c].a2 ? ", another station 9 dB weaker there" : "", 100 * real, 100 * r.share, q[0], q[1], step, s.offset, s.snr, K, u.marks[1][1]);
    }
    /* which kind: with 4 dB over the rest at best in a whole stream FM is at its cliff, so parts are left out; with 9 they are not */
    const double df = 500e6 / 8192;
    for (int c = 0; c < 2; c++) {
        double want = c ? 9 : 4.2, lev = 0.02;
        sdr_rec_t a, r;
        for (int k = 0; k < 2; k++) {
            for (int i = 0; i < 8192; i++) g_p[i] = 1e-6f;
            for (double f = 88.1e6; f < 108e6; f += df) g_p[lrint(f / df)] = (float)lev;
            g_p[lrint(102.4e6 / df)] = 1;
            if (sdr_gapless(g_p, 8192, df, 102.4e6, 200e3, SDR_FM, 1.6e6, 10.5e6, 0, 0, 0, &a)) a.fold = 99;
            if (!k) lev *= pow(10, (a.fold - want) / 10);
        }
        int rc = sdr_gapless(g_p, 8192, df, 102.4e6, 200e3, SDR_FM, 1.6e6, 10.5e6, 32e6, 0, 0, &r);
        check(!rc && fabs(a.fold - want) < 1 && (c ? !r.run : r.run && r.fold > a.fold + 1 && r.share > 0.5), "FM Gapless, %.1f dB over the rest at %.1f MSa/s: %s, %.1f MSa/s, %.1f dB, %.0f %% received, %.0f dB clean",
              a.fold, a.fs / 1e6, r.run ? "parts left out" : "all of it", r.fs / 1e6, r.fold, 100 * r.share, r.clean);
    }
}

static void test_gapless(void)
{
    static const double T800[] = { 800 }, T1000[] = { 1000 };
    static sdr_cont_t ct;
    static int16_t all[200000];
    const double fs = 250e6 / 160;
    const int n = 2400000;
    const struct { const char *name; int mode; air_t st; const double *f; } C[3] = {
        { "AM 1008 kHz", SDR_AM, { SDR_AM, 1.008e6, 20 }, T800 },
        { "NFM 145.5 MHz", SDR_NFM, { SDR_NFM, 145.5e6, 20 }, T1000 },
        { "USB 7.1 MHz", SDR_USB, { SDR_USB, 7.1e6, 20 }, NULL } };
    static const double TS[] = { 700, 1900 };
    for (int c = 0; c < 3; c++) {
        sdr_t p = { 0 };
        sdr_res_t s;
        double g = 0, a[2];
        p.mode = C[c].mode; p.bw = SDR_BW[p.mode];
        air(g_x, n, fs, &C[c].st, 1, 1, 0);
        int16_t *iq;
        int k = pairs(g_x, n, fs, C[c].st.f, p.bw, &iq, &p);
        if (sdr_plan(&p)) { check(0, "%s, Gapless: no plan", C[c].name); free(iq); continue; }
        p.cont = &ct;
        memset(&ct, 0, sizeof ct);
        int whole = sdr_run(&p, iq, k, g_pcm, g_tmp, 200000, &g, &s, NULL, NULL), o = 0, pieces = 0, at = 0, half = 0;
        double q1 = C[c].f ? tone(g_pcm, whole, p.rate, C[c].f, 1, a) : tone(g_pcm, whole, p.rate, TS, 2, a);
        memset(&ct, 0, sizeof ct);
        g = 0;
        while (at < k) {
            int len = 700 + (pieces * 7919) % 4100;
            if (len > k - at) len = k - at;
            if (!half && at >= k / 2) {
                half = o;
                for (int i = 2 * at; i < 2 * k; i++) iq[i] = (int16_t)(iq[i] >> 1);
                sdr_cont_scale(&p, 1, &g);
            }
            int got = sdr_run(&p, iq + 2 * at, len, g_pcm, g_tmp, 200000, &g, &s, NULL, NULL);
            memcpy(all + o, g_pcm, (size_t)got * 2);
            o += got; at += len; pieces++;
        }
        free(iq);
        double q = C[c].f ? tone(all, o, p.rate, C[c].f, 1, a) : tone(all, o, p.rate, TS, 2, a);
        double e1 = 0, e2 = 0;
        for (int i = o / 8; i < half - o / 16; i++) e1 += (double)all[i] * all[i];
        for (int i = half + o / 16; i < o - o / 8; i++) e2 += (double)all[i] * all[i];
        double louder = 10 * log10((e2 / (o - o / 8 - half - o / 16)) / (e1 / (half - o / 16 - o / 8)));
        check(o == whole && q > 25 && q > q1 - 1 && fabs(louder) < 1.5, "%s, Gapless: %d pieces, %d samples (%d at once), the tone %.1f dB over the rest (%.1f at once), %+.1f dB after the pairs got 2x smaller",
              C[c].name, pieces, o, whole, q, q1, louder);
    }
    /* the rate: below 1.6 MSa/s, where the FM band does not fall onto an AM station */
    const double df = 500e6 / 8192;
    sdr_rec_t r;
    for (int i = 0; i < 8192; i++) g_p[i] = 1e-5f;
    g_p[lrint(1.008e6 / df)] = 1;                        /* (a bin is at k df) */
    for (double f = 88.1e6; f < 108e6; f += 1.3e6) g_p[lrint(f / df)] = 3;
    int rc = sdr_gapless(g_p, 8192, df, 1.008e6, 10e3, SDR_AM, 1.6e6, 0, 0, 0, 0, &r);
    check(!rc && r.fs <= 1.6e6 && fabs(250e6 / r.div - r.fs) < 1 && r.fold > 20 && r.out >= 40e3 && fabs(r.out * r.m * r.d2 / r.fs - 1) < 1e-9 && !r.depth && !r.n,
          "Gapless AM 1008 kHz: 250 MHz / %d = %.0f kSa/s, %.0f dB over what falls onto it, %.0f pairs a second (m %d, d2 %d)", r.div, r.fs / 1e3, r.fold, r.out, r.m, r.d2);
    g_p[lrint(145.5e6 / df)] = 1;
    rc = sdr_gapless(g_p, 8192, df, 145.5e6, 12.5e3, SDR_NFM, 1.6e6, 0, 0, 0, 0, &r);
    check(!rc && r.fs <= 1.6e6 && r.fold > 20 && r.out >= 50e3, "Gapless NFM 145.5 MHz: %.0f kSa/s, %.0f dB, %.0f pairs a second", r.fs / 1e3, r.fold, r.out);
}

/* FM radio out of short runs with short holes (ddch.h, fmh.h), as proll.c leaves them: whole ones, some that were cut
 * short to catch up, some that were lost */
static void test_holes(void)
{
    static sdr_cont_t ct;
    static int32_t tab[DDCW_BLOCKS * DDCW_ROW];
    static int16_t iq[2 * 300000];
    static ddch_t d;
    static fmh_t h;
    const int n = 4000000;
    const struct { double f, noise; int div, dense, cut, lose; double least; } C[] = {
        { 102.4e6, 0, 10, 0, 0, 0, 40 }, { 89.9e6, 0, 10, 1, 0, 0, 38 }, { 98.3e6, 0, 14, 0, 0, 0, 40 }, { 106.1e6, 0, 14, 1, 0, 0, 38 }, { 91.7e6, 0, 20, 0, 0, 0, 36 }, { 95.1e6, 0, 31, 0, 0, 0, 30 },
        { 102.4e6, 24, 10, 0, 0, 0, 24 }, { 102.4e6, 24, 10, 0, 5, 0, 22 }, { 102.4e6, 0, 10, 0, 5, 15, 14 }, { 102.4e6, 0, 10, 1, 0, 30, 14 } };
    for (unsigned c = 0; c < sizeof C / sizeof C[0]; c++) {
        sdr_rec_t r;
        if (sdr_holes_plan(C[c].f, 200e3, SDR_FM, C[c].div, C[c].dense, &r)) { check(0, "FM with short holes, by %d: no plan", C[c].div); continue; }
        air_t st = { SDR_FM, C[c].f, 20 };
        air(g_x, n, r.fs, &st, 1, C[c].noise, 0);
        sdr_wide_table(&r, tab);
        ddch_start(&d, tab, r.wide, r.run, r.period, r.taps, r.half, r.hop);
        const int runs = (n - r.run) / r.period, first = 77;     /* (a stream does not begin at the ring's start) */
        int nr = 0, big = 0, lost = 0, cut = 0;
        for (int k = first; k < runs && (nr + 1) * r.points <= 300000; k++, nr++) {
            int32_t pt[2 * 64] = { 0 };
            int skip = C[c].cut && k / 40 % C[c].cut == 1 ? fmh_cut(r.points) : 0;
            if (k >= runs / 2 && k < runs / 2 + C[c].lose) lost++;
            else { ddch_run(&d, g_x + (long)k * r.period + skip * r.hop * DDCW_M, (uint32_t)k, skip, pt + 2 * skip); cut += skip > 0; }
            for (int i = 0; i < 2 * r.points; i++) { iq[2 * nr * r.points + i] = (int16_t)(pt[i] >> 1); if (abs(pt[i]) > big) big = abs(pt[i]); }
        }
        sdr_t p = { .mode = SDR_FM, .bw = 200e3, .lite = 1, .holes = &h, .points = r.points, .Tr = r.period / r.fs, .cont = &ct, .fs = r.out };
        p.off = sdr_alias(C[c].f, r.fs, &p.mirror) - r.mid;
        if (sdr_plan(&p)) { check(0, "FM with short holes: the demodulator has no plan"); return; }
        memset(&ct, 0, sizeof ct);
        sdr_res_t s = { 0 };
        double g = 0, doubt = 0, f = 1000;
        int o = 0, miss = 0, cuts = 0;
        for (int part = 0; part < 3; part++) {                   /* in three calls, of which nothing is to be heard */
            int a = nr * part / 3, b = nr * (part + 1) / 3;
            o += sdr_run(&p, iq + 2 * a * r.points, (b - a) * r.points, g_pcm + o, g_tmp, 200000 - o, &g, &s, NULL, NULL);
            miss += s.missing; cuts += s.cut;
            if (s.doubt > doubt) doubt = s.doubt;
        }
        double q = tone(g_pcm, o, p.rate, &f, 1, NULL), want = nr * p.Tr * p.rate;
        check(q > C[c].least && doubt < (C[c].noise ? 0.05 : 0.004) && miss == lost && cuts == cut && (lost > 0) == (C[c].lose > 0) && o > want - 40 && o <= want && fabs(s.offset) < 1500 && fabs(s.pilot - 6750) < 700,
              "FM with short holes, %.2f MSa/s, %d runs of %d samples a second%s: the tone %.1f dB over the rest, %d cut short, %d lost, %.2f %% of the turns not sure, offset %.0f Hz, pilot %.0f Hz, snr %.1f",
              r.fs / 1e6, (int)(1 / p.Tr), r.run, p.mirror ? ", the band turned round" : "", q, cuts, miss, 100 * doubt, s.offset, s.pilot, s.snr);
    }
}

static int test(void)
{
    double worst = 0;
    for (int i = 0; i < 200000; i++) {
        double a = rnd() * 2 * M_PI, m = exp(rnd() * 14 + 6);
        int32_t x = (int32_t)(m * cos(a)), y = (int32_t)(m * sin(a));
        double d = sdr_atan2(y, x) - atan2(y, x) / (2 * M_PI) * 65536;
        d -= 65536 * floor(d / 65536 + 0.5);
        if (fabs(d) > worst) worst = fabs(d);
    }
    check(worst < 1.6, "atan2: wrong by %.2f of 65536 at most", worst);
    worst = 0;
    for (int i = 0; i < 400000; i++) {
        double a = rnd() * 2 * M_PI, m = 200 + rnd() * 32000;
        int32_t x = (int32_t)(m * cos(a)), y = (int32_t)(m * sin(a));
        if (i < 2000) y = i & 1 ? x : -x;
        double d = sdr_phase(y, x) - atan2(y, x) / (2 * M_PI) * 65536;
        d -= 65536 * floor(d / 65536 + 0.5);
        if (fabs(d) > worst) worst = fabs(d);
    }
    check(worst < 20, "the streams' quicker one: wrong by %.1f of 65536 at most", worst);
    test_rds(); test_choose(); test_stations(); test_band(); test_modes(); test_gapless(); test_fm_stream(); test_wide(); test_runs(); test_holes();
    printf(g_bad ? "%d FAILED\n" : "all passed\n", g_bad);
    return g_bad != 0;
}

int main(int argc, char **argv)
{
    mix_table();
    if (argc > 5 && !strcmp(argv[1], "run")) return run(argc, argv);
    if (argc > 1 && !strcmp(argv[1], "test")) return test();
    return 2;
}
