/* rtl_live.c - the RTL-SDR part of the receiver (rtlrx.c) on a PC with a real stick (docs/RTLSDR.md):
 *   rtl_live LO HI [STEP BW]     the band's spectrum, hop by hop, and its stations
 *   rtl_live check LO HI [NOT]   how clean each FM station of the band is, half a second each (but the one at NOT)
 *   rtl_live listen F [SECONDS]  one FM station, in pieces of half a second: how clean, and is anything missing */
#include "rtlrx.h"
#include "rdec.h"
#include "sdr.h"
#include "rds.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec * 1e-9; }
static int16_t iq[2 * 320000], pcm[80000];
static int32_t tmp[80000];
static sdr_t p; static sdr_cont_t cont;
static double one(double f, sdr_res_t *r)        /* seconds until it was known */
{
    double t = now(), gain = 0;
    int have = 0, lost;
    cont.on = 0;
    p.mode = SDR_FM; p.bw = 200e3; p.fs = RX_FS / RD_FM; p.clean = 1; p.deemph = 50e-6; p.cont = &cont; p.lite = p.hifi = 1;
    if (sdr_plan(&p) || rx_listen(f, RD_FM)) return -1;
    while (have < 0.3 * p.fs) { int n = rx_pairs(iq + 2 * have, 320000 - have, &lost); if (n < 0) return -1; have += n; usleep(5000); }
    sdr_run(&p, iq, have, pcm, tmp, 80000, &gain, r, NULL, NULL);
    return now() - t;
}
int main(int c, char **v)
{
    char err[96];
    double t = now();
    if (getenv("PPM")) rx_set(-1, atoi(getenv("PPM")));          /* the stick's crystal is so much too fast */
    if (rx_open(err, sizeof err)) { puts(err); return 1; }
    printf("%s, open after %.0f ms\n", rx_tuner(), 1e3 * (now() - t));
    int check = c > 3 && !strcmp(v[1], "check");
    double not = check && c > 4 ? atof(v[4]) : 0;
    if (check) { v++; c = 3; }
    if (c > 2 && strcmp(v[1], "listen")) {
        double lo = atof(v[1]), hi = atof(v[2]), step = c > 3 ? atof(v[3]) : 100e3, bw = c > 4 ? atof(v[4]) : 120e3, f0;
        t = now();
        int h = rx_sweep(lo, hi), k, n;
        while ((k = rx_step()) > 0) {}
        printf("%d hops in %.0f ms, gain %.1f dB\n", h, 1e3 * (now() - t), rx_gain() / 10.0);
        const float *m = rx_map(&f0, &n);
        if (!m) return 1;
        static sdr_st_t st[128];
        int s = sdr_stations(m, n, f0, RX_DF, lo, hi, step < 1e5 ? 0 : 87.5e6, step, bw, 0, 7, st, 128);
        printf("%d stations\n", s);
        if (check) {
            int good = 0;
            for (int i = 0; i < s; i++) {
                sdr_res_t r;
                if (fabs(st[i].f - not) < 5e4) continue;
                double d = one(st[i].f, &r);
                if (d < 0) return 1;
                good += r.snr > 8;
                printf("%8.1f %5.1f %5.1f dB %s%5.0f kHz%s", st[i].f / 1e6, st[i].db, r.snr, r.pilot > 0 ? "p" : " ", r.offset / 1e3, i % 4 == 3 ? "\n" : "  |");
            }
            printf("\n%d over 8 dB\n", good);
        } else for (int i = 0; i < s; i++) printf("%10.4f %5.1f%s", st[i].f / 1e6, st[i].db, i % 6 == 5 || i == s - 1 ? "\n" : "   ");
        rx_close();
        return 0;
    }
    if (c < 3) return 2;
    static rds_t rds; static float pic[643];
    double f = atof(v[2]), secs = c > 3 ? atof(v[3]) : 10, gain = 0;
    p.mode = SDR_FM; p.bw = 200e3; p.fs = RX_FS / RD_FM; p.clean = 1; p.deemph = 50e-6; p.cont = &cont; p.lite = p.hifi = 1;
    t = now();
    if (sdr_plan(&p) || rx_listen(f, RD_FM)) return 1;
    printf("tuned in %.0f ms\n", 1e3 * (now() - t));
    rds_clear(&rds); rds_start(&rds, p.r1);
    int have = 0, gaps = 0, pieces = 0; uint64_t all = 0;
    double t0 = now(), late = c > 4 ? atof(v[4]) : 0;
    while (now() - t0 < secs) {
        int lost, n = rx_pairs(iq + 2 * have, 320000 - have, &lost);
        if (n < 0) { puts("gone"); return 1; }
        have += n; all += (unsigned)n; gaps += lost;
        if (lost) printf("%.2f s: a gap\n", now() - t0);
        if (have < 0.5 * p.fs) { usleep(12000); continue; }
        sdr_res_t r;
        int o = sdr_run(&p, iq, have, pcm, tmp, 80000, &gain, &r, rds_feed, &rds);
        rds_end(&rds); rds_start(&rds, p.r1);
        double w = rx_live(f - 100e3, f + 100e3, 643, pic), top = -200, bot = 0;
        for (int i = 0; i < 643; i++) if (isfinite(pic[i])) { double d = 10 * log10(pic[i] + 1e-30); if (d > top) top = d; if (d < bot) bot = d; }
        if (pieces++ % 4 == 0 || r.snr < 10) printf("%.2f s: %d pairs, %d of sound, snr %.1f, offset %.0f Hz, rds %d/%d, gain %.1f, spectrum %.0f..%.0f dB (%.0f Hz)\n", now() - t0, have, o, r.snr, r.offset, rds.last, rds.total, rx_gain() / 10.0, bot, top, w);
        have = 0;
        if (late > 0 && pieces == 6) usleep((unsigned)(late * 1e6));       /* (a reader that is away too long) */
    }
    printf("%.4f of the pairs that the clock says, %d gaps\n", (double)all / (p.fs * (now() - t0)), gaps);
    rx_close();
    return 0;
}
