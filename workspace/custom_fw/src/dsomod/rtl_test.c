/* rtl_test.c - dsomod rtl test [SECONDS] [wait]: how an RTL-SDR stick does at this
 * scope's USB port (docs/RTLSDR.md): what it is, whether the samples come
 * without a loss and what of the processor that takes, at several rates, and
 * what the receiver's own arithmetic takes. */
#include "dsomod.h"
#include "rdec.h"
#include "rtl.h"
#include "rtlrx.h"
#include "sdr.h"
#include "rds.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec + t.tv_nsec * 1e-9; }
static double mine(void) { struct timespec t; clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t); return (double)t.tv_sec + t.tv_nsec * 1e-9; }

/* jiffies of the processor: all, and those that nobody used */
static int jiffies(double *all, double *idle)
{
    unsigned long long v[8] = { 0 };
    FILE *f = fopen("/proc/stat", "r");
    int n = f ? fscanf(f, "cpu %llu %llu %llu %llu %llu %llu %llu %llu", v, v + 1, v + 2, v + 3, v + 4, v + 5, v + 6, v + 7) : 0;
    if (f) fclose(f);
    *all = 0;
    for (int i = 0; i < 8; i++) *all += (double)v[i];
    *idle = (double)v[3] + (double)v[4];
    return n < 4;
}

static void rate(rtl_t *r, double fs, double secs)
{
    static uint8_t b[16384];
    double is = rtl_rate(r, fs, 0), a0, i0, a1, i1;
    if (!(is > 0) || rtl_freq(r, 98e6) || rtl_start(r, 800)) { printf("%8.0f: does not start\n", fs); return; }
    double t = now();
    while (now() - t < 0.3) { if (rtl_read(r, b, sizeof b) < 0) { puts("the stick is gone"); return; } usleep(2000); }
    rtl_count_t c0, c1;
    rtl_counts(r, &c0); jiffies(&a0, &i0);
    double t0 = now(), p0 = mine();
    while (now() - t0 < secs) {
        int n;
        while ((n = rtl_read(r, b, sizeof b)) > 0) {}
        if (n < 0) { puts("the stick is gone"); return; }
        usleep(20000);
    }
    double dt = now() - t0;
    rtl_counts(r, &c1); jiffies(&a1, &i1);
    double got = (double)(c1.bytes - c0.bytes), want = 2 * is * dt;
    printf("%8.0f a second: %.2f MB/s, %.1f %% of them came, %u blocks bad, processor %.0f %% busy (%.0f %% by reading)\n", is, got / dt / 1e6, 100 * got / want, c1.bad - c0.bad,
           a1 > a0 ? 100 * (1 - (i1 - i0) / (a1 - a0)) : 0, 100 * (mine() - p0) / dt);
    fflush(stdout);
    if (fs == RX_FS) {                                                   /* how commands do while samples come: rtl.c, enter() */
        int n, k = rtl_poke(r, 60, &n);
        rtl_count_t c;
        rtl_counts(r, &c);
        printf("  commands while samples come: %d of %d failed (%s)\n", k, n, k ? strerror(c.ctl_err) : "none");
    }
    rtl_stop(r);
    if (fs == RX_FS) {
        int n, k = rtl_poke(r, 60, &n);
        printf("  without samples: %d of %d failed\n", k, n);
    }
    fflush(stdout);
}

/* half a second of a made-up FM station through all that the receiver does */
static void work(void)
{
    enum { N = 480000 };
    uint8_t *in = malloc(2 * N);
    int16_t *iq = malloc((N / RD_FM + 16) * 4), *pcm = malloc(40000 * 2);
    int32_t *tmp = malloc(40000 * 4);
    static rdec_t d; static sdr_t p; static sdr_cont_t cont; static rds_t rds;
    if (!in || !iq || !pcm || !tmp) { puts("not enough memory"); goto out; }
    {
        double ph = 0;
        int16_t s[1024];
        for (int i = 0; i < 1024; i++) s[i] = (int16_t)lrint(80 * sin(2 * M_PI * i / 1024));
        for (int i = 0; i < N; i++) { ph += 40 * s[(i * 3) & 1023] / 80.0; int k = (int)ph & 1023; in[2 * i] = (uint8_t)(128 + s[(k + 256) & 1023]); in[2 * i + 1] = (uint8_t)(128 + s[k]); }
        rdec_open(&d, RD_FM);
        double t = mine();
        int n = rdec_run(&d, in, N, iq);
        double a = mine() - t, g = 0;
        p.mode = SDR_FM; p.bw = 200e3; p.fs = RX_FS / RD_FM; p.clean = 1; p.deemph = 50e-6; p.cont = &cont; p.lite = p.hifi = 1;
        if (sdr_plan(&p)) goto out;
        rds_clear(&rds); rds_start(&rds, p.r1);
        sdr_res_t r;
        t = mine();
        sdr_run(&p, iq, n, pcm, tmp, 40000, &g, &r, rds_feed, &rds);
        rds_end(&rds);
        double b = mine() - t;
        cont.on = 0; p.hifi = 0; g = 0;
        double l = 0;
        if (!sdr_plan(&p)) { t = mine(); sdr_run(&p, iq, n, pcm, tmp, 40000, &g, &r, NULL, NULL); l = mine() - t; }
        printf("the receiver's work, of the processor: 960,000 to 240,000 pairs %.1f %%, FM radio with RDS %.1f %%, the short way without %.1f %%\n", 200 * a, 200 * b, 200 * l);
    }
out:
    free(in); free(iq); free(pcm); free(tmp);
}

int cmd_rtl_test(int argc, char **argv)
{
    const int wait = argc > 1 && !strcmp(argv[argc - 1], "wait");
    double secs = argc > 1 + wait ? atof(argv[1]) : 3;
    char name[96], err[96];
    if (!(secs >= 1 && secs <= 60)) { puts("1 to 60 seconds"); return 1; }
    if (sdr_busy()) { puts("Close SDR / RTL-SDR first"); return 1; }
    work();
    fflush(stdout);
    for (int i = 0; wait && i < 900 && !rtl_find(name, sizeof name); i++) sleep(1);          /* (the WiFi adapter goes out for the stick) */
    if (wait) sleep(2);
    if (!rtl_find(name, sizeof name)) { puts("No RTL-SDR stick at the USB port"); return 1; }
    printf("%s\n", name);
    double t = now();
    rtl_t *r = rtl_open(err, sizeof err);
    if (!r) { puts(err); return 1; }
    printf("tuner %s, open in %.0f ms\n", rtl_tuner(r), 1e3 * (now() - t));
    fflush(stdout);
    static const double FS[] = { RX_FS, 2.048e6 };
    for (unsigned i = 0; i < sizeof FS / sizeof *FS; i++) rate(r, FS[i], secs);
    rtl_close(r);
    if (rx_open(err, sizeof err)) { puts(err); return 1; }
    t = now();
    int h = rx_sweep(87.5e6, 108e6), k;
    while ((k = rx_step()) > 0) {}
    printf("87.5 to 108 MHz in %.1f s (%d hops), gain %.1f dB%s\n", now() - t, h, rx_gain() / 10.0, k < 0 ? ", the stick stopped answering" : "");
    double worst = 0, sum = 0;
    int bad = 0, n = 0;
    for (; k == 0 && n < 20; n++) {                                      /* from station to station */
        t = now();
        bad += rx_listen(n & 1 ? 95e6 : 98e6, RD_FM) != 0;
        if (!rx_is()) break;
        double d = now() - t;
        sum += d; if (d > worst) worst = d;
    }
    unsigned c, a, f; int e;
    rx_trouble(&c, &a, &f, &e);
    printf("%d changes of the frequency: %.0f ms each, %.0f at most, %d failed; %u commands, %u of them again, %u failed%s%s\n", n, n ? 1e3 * sum / n : 0, 1e3 * worst, bad, c, a, f, e ? ", " : "", e ? strerror(e) : "");
    rx_close();
    return 0;
}
