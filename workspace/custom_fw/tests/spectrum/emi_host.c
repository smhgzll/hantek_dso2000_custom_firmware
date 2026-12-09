/* emi_host.c - runs dsomod's EMI detectors (src/dsomod/spec_emi.c) on a PC
 * for tests/spectrum/test_emi.py. Input files: raw little-endian arrays.
 * Output: text, one value or one row per line.
 *
 *   emi_host bands                          one band per line (0 .. 4; "none" for unknown)
 *   emi_host plan N FS BW6                  ne dt t0 D R G nd min_n
 *   emi_host env FS VPC F BW6 x.i16         "n dt t0", then the envelope (volts), one per line
 *   emi_host detect BAND DT env.f32         the detectors on an envelope (see put_det)
 *   emi_host scan BAND FS VPC F x.i16       envelope with the band's RBW, then the detectors:
 *                                           "n dt", then put_det
 *   emi_host qprun BAND DT LOOPS env.f32    semi_qp_run's reading
 *   emi_host train BAND REP AREA DT [S]     Gaussian-IF envelope of impulses of AREA V s at REP Hz
 *                                           (0: one isolated impulse), sampled every DT: the readings
 *                                           of semi_qp_run looped for S (6) x max(td, tm) as
 *                                           mk_cispr_ref.py does, semi_qp_run periodic, semi_qp_pulse
 *   emi_host cw BAND DT VRMS SECONDS        steady sine envelope: semi_qp_run over SECONDS, periodic,
 *                                           and semi_detect's peak qp cavg
 *   emi_host pulse BAND PEAK REP            semi_qp_pulse
 *   emi_host bench BAND FS N F REPS         seconds per semi_env_run and per semi_detect on this PC,
 *                                           and the work counts (DDC taps, Gaussian taps, env values)
 */
#include "spec_emi.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static void *slurp(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); exit(2); }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    void *b = malloc(n > 0 ? (size_t)n : 1);
    if (!b || fread(b, 1, (size_t)n, f) != (size_t)n) { fprintf(stderr, "read %s\n", path); exit(2); }
    fclose(f);
    *len = (size_t)n;
    return b;
}

static void put_det(const semi_det_t *d)
{
    printf("%.10g %.10g %.10g %d %.10g %.10g %d %.6f |%s\n", d->peak, d->qp, d->cavg, d->qp_ok, d->period_s,
           d->record_s, d->periods, d->corr, d->why);
}

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
}

static int cmd_bands(void)
{
    for (int i = 0; i <= 4; i++) {
        const semi_band_t *b = semi_band(i);
        if (!b) { printf("%d none\n", i); continue; }
        printf("%d %s %.10g %.10g %.10g %.10g %.10g %.10g %.10g %.10g\n", i, b->name, b->f_lo, b->f_hi, b->rbw6,
               b->tc_charge, b->tc_discharge, b->tm_meter, b->tm_avg, semi_bimp(b->rbw6));
    }
    return 0;
}

static int cmd_plan(char **a)
{
    int n = atoi(a[0]);
    double fs = atof(a[1]), bw6 = atof(a[2]), dt = 0, t0 = 0;
    int ne = semi_env_plan(n, fs, bw6, &dt, &t0);
    semi_env_t e;
    if (semi_env_init(&e, n, fs, bw6)) { printf("%d\n", ne); return 0; }
    printf("%d %.10g %.10g %d %d %d %d %d\n", ne, dt, t0, e.D, e.R, e.G, e.nd, semi_env_min_n(fs, bw6));
    semi_env_free(&e);
    return 0;
}

static int cmd_env(char **a)
{
    double fs = atof(a[0]), vpc = atof(a[1]), f = atof(a[2]), bw6 = atof(a[3]), dt = 0, t0 = 0;
    size_t len;
    int16_t *x = slurp(a[4], &len);
    int n = (int)(len / 2);
    float *env = malloc((size_t)(n + 1) * sizeof *env);
    int ne = semi_envelope(x, n, fs, vpc, f, bw6, env, n + 1, &dt);
    semi_env_plan(n, fs, bw6, NULL, &t0);
    printf("%d %.12g %.12g\n", ne, dt, t0);
    for (int i = 0; i < ne; i++) printf("%.9g\n", env[i]);
    return 0;
}

static int cmd_detect(char **a)
{
    int band = atoi(a[0]);
    double dt = atof(a[1]);
    size_t len;
    float *env = slurp(a[2], &len);
    semi_det_t d;
    int r = semi_detect(env, (int)(len / 4), dt, band, &d);
    if (r) printf("error %d ", r);
    put_det(&d);
    return 0;
}

static int cmd_scan(char **a)
{
    int band = atoi(a[0]);
    double fs = atof(a[1]), vpc = atof(a[2]), f = atof(a[3]), dt = 0;
    const semi_band_t *b = semi_band(band);
    if (!b) return 2;
    size_t len;
    int16_t *x = slurp(a[4], &len);
    int n = (int)(len / 2);
    float *env = malloc((size_t)(n + 1) * sizeof *env);
    int ne = semi_envelope(x, n, fs, vpc, f, b->rbw6, env, n + 1, &dt);
    printf("%d %.12g\n", ne, dt);
    if (ne > 0) {
        semi_det_t d;
        semi_detect(env, ne, dt, band, &d);
        put_det(&d);
    }
    return 0;
}

static int cmd_qprun(char **a)
{
    int band = atoi(a[0]), loops = atoi(a[2]);
    double dt = atof(a[1]);
    size_t len;
    float *env = slurp(a[3], &len);
    printf("%.12g\n", semi_qp_run(env, (int)(len / 4), dt, band, loops));
    return 0;
}

/* the envelope of a Gaussian IF filter's response to impulses of area A:
 * 2 A B_imp exp(-pi (B_imp t)^2) each (in phase where they overlap) */
static void add_pulse(float *env, int n, double dt, double tp, double pk, double bimp)
{
    double w = 4.0 / bimp;
    int k0 = (int)floor((tp - w) / dt), k1 = (int)ceil((tp + w) / dt);
    if (k0 < 0) k0 = 0;
    if (k1 > n - 1) k1 = n - 1;
    for (int k = k0; k <= k1; k++) {
        double u = bimp * (k * dt - tp);
        env[k] += (float)(pk * exp(-M_PI * u * u));
    }
}

static int cmd_train(char **a, int na)
{
    int band = atoi(a[0]);
    double rep = atof(a[1]), area = atof(a[2]), dt = atof(a[3]), settle = na > 4 ? atof(a[4]) : 6;
    const semi_band_t *b = semi_band(band);
    if (!b) return 2;
    double bimp = semi_bimp(b->rbw6), pk = 2 * area * bimp;
    double tmax = b->tc_discharge > b->tm_meter ? b->tc_discharge : b->tm_meter;
    double r_loop, r_per, r_pulse = semi_qp_pulse(pk, rep, band);
    if (rep > 0) {
        double T = 1 / rep;
        int n = (int)lround(T / dt);
        dt = T / n;
        float *env = calloc((size_t)n, sizeof *env);
        int M = (int)ceil(4.0 / (bimp * T)) + 1;
        for (int m = -M; m <= M; m++) add_pulse(env, n, dt, T / 2 + m * T, pk, bimp);
        int loops = (int)ceil(settle * tmax / T) + 3;
        r_loop = semi_qp_run(env, n, dt, band, loops);
        r_per = semi_qp_run(env, n, dt, band, 0);
        free(env);
    } else {
        double total = 4 * tmax + 0.1;
        int n = (int)lround(total / dt);
        float *env = calloc((size_t)n, sizeof *env);
        add_pulse(env, n, dt, 0.05, pk, bimp);
        r_loop = r_per = semi_qp_run(env, n, dt, band, 1);
        free(env);
    }
    printf("%.12g %.12g %.12g\n", r_loop, r_per, r_pulse);
    return 0;
}

static int cmd_cw(char **a)
{
    int band = atoi(a[0]);
    double dt = atof(a[1]), v = atof(a[2]), secs = atof(a[3]);
    int n = (int)lround(secs / dt);
    float *env = malloc((size_t)n * sizeof *env);
    for (int k = 0; k < n; k++) env[k] = (float)(sqrt(2.0) * v);
    semi_det_t d;
    semi_detect(env, n < 200 ? n : 200, dt, band, &d);
    printf("%.12g %.12g %.12g %.12g %.12g\n", semi_qp_run(env, n, dt, band, 1), semi_qp_run(env, 50, dt, band, 0),
           d.peak, d.qp, d.cavg);
    return 0;
}

static int cmd_pulse(char **a)
{
    printf("%.12g\n", semi_qp_pulse(atof(a[1]), atof(a[2]), atoi(a[0])));
    return 0;
}

static int cmd_bench(char **a)
{
    int band = atoi(a[0]), n = atoi(a[2]), reps = atoi(a[4]);
    double fs = atof(a[1]), f = atof(a[3]);
    const semi_band_t *b = semi_band(band);
    if (!b) return 2;
    int16_t *x = malloc((size_t)n * sizeof *x);
    unsigned s = 12345;
    for (int i = 0; i < n; i++) {
        s = s * 1103515245u + 12345u;
        x[i] = (int16_t)lrint(60 * cos(2 * M_PI * f / fs * i) + 30 * cos(2 * M_PI * (f + 3e3) / fs * i)
                              + (int)((s >> 16) % 5) - 2);
    }
    semi_env_t e;
    double t = now();
    if (semi_env_init(&e, n, fs, b->rbw6) || e.ne <= 0) { printf("no envelope\n"); return 0; }
    double t_init = now() - t;
    float *env = malloc((size_t)e.ne * sizeof *env);
    int ne = 0;
    t = now();
    for (int r = 0; r < reps; r++) ne = semi_env_run(&e, x, 1e-3, f, env, e.ne);
    double t_env = (now() - t) / reps;
    semi_det_t d;
    t = now();
    for (int r = 0; r < reps; r++) semi_detect(env, ne, e.dt, band, &d);
    double t_det = (now() - t) / reps;
    printf("%.6g %.6g %.6g %d %d %d %d %d %d\n", t_init, t_env, t_det, e.nd * e.ddc.taps, ne * (e.G / 2 + 1), ne,
           e.ddc.taps, e.G, e.D);
    semi_env_free(&e);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 2) return 2;
    const char *c = argv[1];
    char **a = argv + 2;
    int na = argc - 2;
    if (!strcmp(c, "bands")) return cmd_bands();
    if (!strcmp(c, "plan") && na >= 3) return cmd_plan(a);
    if (!strcmp(c, "env") && na >= 5) return cmd_env(a);
    if (!strcmp(c, "detect") && na >= 3) return cmd_detect(a);
    if (!strcmp(c, "scan") && na >= 5) return cmd_scan(a);
    if (!strcmp(c, "qprun") && na >= 4) return cmd_qprun(a);
    if (!strcmp(c, "train") && na >= 4) return cmd_train(a, na);
    if (!strcmp(c, "cw") && na >= 4) return cmd_cw(a);
    if (!strcmp(c, "pulse") && na >= 3) return cmd_pulse(a);
    if (!strcmp(c, "bench") && na >= 5) return cmd_bench(a);
    fprintf(stderr, "usage: see emi_host.c\n");
    return 2;
}
