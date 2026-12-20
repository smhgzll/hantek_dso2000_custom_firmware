/* sfft_host.c - runs dsomod's spectrum engine (src/dsomod/sfft.c and
 * spec_meas.c) on a PC for tests/spectrum/test_engine.py, which checks the
 * answers against NumPy and SciPy. Input files: raw little-endian arrays.
 * Output: text, one value or one row per line.
 *
 *   sfft_host rfft N WIN PARAM x.i16        k re im      (true scale)
 *   sfft_host cfft N z.i16                  k re im      (N complex, int16 pairs)
 *   sfft_host win WIN N PARAM               metrics, then the coefficients
 *   sfft_host detect DET NPTS K0 K1 p.u64   one power per display point
 *   sfft_host goertzel N K x.i16            re im
 *   sfft_host dftat N F_OVER_FS WIN x.i16   re im
 *   sfft_host ddc D TPD F0 x.i16            re im per output
 *   sfft_host levels                        the log2 / dB tables' worst errors
 *   sfft_host detrend MODE x.i16            the samples after
 *   sfft_host spd N SEG WIN PARAM FS VPC OVL MAXSEG DC x.i16    Welch: info, then bins
 *   sfft_host zoom N SEG WIN FS VPC D TAPS CUT FC MAXSEG x.i16  zoom FFT: info, then bins
 *   sfft_host stft N WIN HOP FS x.i16       rows of bins
 *   sfft_host zspan FS VPC FC RBW x.i16     dt, then the envelope
 *   sfft_host counter FS FGUESS x.i16       f unc
 *   sfft_host meas P.f32 F0 DF ENBW LOBE AVG FMIN FMAX FUNC ARGS...   spec_meas.c
 *   sfft_host deep SEG N WIN FS VPC DC M D2 STEP x.u8  a long record through ddc.h: info, then bins
 *   sfft_host plan FLO FHI T NCH NREAD DEPTH TDIV FIXED      the record for a range
 *   sfft_host classify FSA FSB TOL FLIM FNOM a.txt b.txt   (lines "f p")
 */
#include "sfft.h"
#include "spec_dsp.h"
#include "spec_meas.h"
#include "ddc.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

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

static int win_type(const char *s)
{
    for (int i = 0; i < SW_N; i++) if (!strcmp(s, SW_NAMES[i])) return i;
    if (!strcmp(s, "none")) return -1;
    fprintf(stderr, "window %s?\n", s);
    exit(2);
}

static int cmd_rfft(int argc, char **argv)
{
    if (argc < 6) return 2;
    int n = atoi(argv[2]), wt = win_type(argv[3]);
    double prm = atof(argv[4]);
    size_t len;
    int16_t *x = slurp(argv[5], &len);
    if ((int)(len / 2) < n) { fprintf(stderr, "short input\n"); return 2; }
    sfft_t p;
    if (sfft_init(&p, n)) return 3;
    swin_t w = { 0 };
    if (wt >= 0 && sw_make(&w, wt, n, prm)) return 3;
    int32_t *out = malloc((size_t)(n + 2) * 4), *work = malloc((size_t)n * 4);
    int e = 0;
    sfft_rfft(&p, x, wt >= 0 ? w.w : NULL, out, work, &e);
    double sc = ldexp(1.0, e);
    for (int k = 0; k <= n / 2; k++) printf("%d %.10g %.10g\n", k, out[2 * k] * sc, out[2 * k + 1] * sc);
    return 0;
}

static int cmd_cfft(int argc, char **argv)
{
    if (argc < 4) return 2;
    int n = atoi(argv[2]);
    size_t len;
    int16_t *x = slurp(argv[3], &len);
    if ((int)(len / 4) < n) return 2;
    sfft_t p;
    if (sfft_init(&p, n)) return 3;
    int32_t *z = malloc((size_t)n * 8);
    for (int i = 0; i < 2 * n; i++) z[i] = (int32_t)x[i] << 12;
    int e = -12;
    sfft_cfft_full(&p, z, &e);
    double sc = ldexp(1.0, e);
    for (int k = 0; k < n; k++) printf("%d %.10g %.10g\n", k, z[2 * k] * sc, z[2 * k + 1] * sc);
    return 0;
}

static int cmd_win(int argc, char **argv)
{
    if (argc < 5) return 2;
    swin_t w;
    if (sw_make(&w, win_type(argv[2]), atoi(argv[3]), atof(argv[4]))) return 3;
    sw_metrics(&w);
    printf("null %.10g\n", w.null_bins);
    printf("cg %.10g\nenbw %.10g\nbw3 %.10g\nbw6 %.10g\nscallop %.10g\nsidelobe %.10g\nparam %.10g\n",
           w.cg, w.enbw, w.bw3, w.bw6, w.scallop_db, w.sidelobe_db, w.param);
    for (int j = 0; j < w.n; j++) printf("%d\n", w.w[j]);
    return 0;
}

static int cmd_detect(int argc, char **argv)
{
    if (argc < 7) return 2;
    int det = -1;
    for (int i = 0; i < SD_N; i++) if (!strcmp(argv[2], SD_NAMES[i])) det = i;
    if (det < 0 && strcmp(argv[2], "curve")) return 2;
    int npts = atoi(argv[3]);
    double k0 = atof(argv[4]), k1 = atof(argv[5]);
    size_t len;
    float *pw = slurp(argv[6], &len);
    float *out = malloc((size_t)npts * sizeof *out);
    if (!strcmp(argv[2], "curve")) sfft_curve(pw, (int)(len / 4), k0, k1, npts, out);
    else sfft_detect(pw, (int)(len / 4), k0, k1, npts, det, out);
    for (int c = 0; c < npts; c++) printf("%.9g\n", out[c]);
    return 0;
}

static int cmd_goertzel(int argc, char **argv)
{
    if (argc < 5) return 2;
    size_t len;
    int16_t *x = slurp(argv[4], &len);
    double re, im;
    sfft_goertzel(x, atoi(argv[2]), atof(argv[3]), &re, &im);
    printf("%.12g %.12g\n", re, im);
    return 0;
}

static int cmd_dftat(int argc, char **argv)
{
    if (argc < 6) return 2;
    int n = atoi(argv[2]), wt = win_type(argv[4]);
    size_t len;
    int16_t *x = slurp(argv[5], &len);
    swin_t w = { 0 };
    if (wt >= 0 && sw_make(&w, wt, n, 0)) return 3;
    double re, im;
    sfft_dft_at(x, wt >= 0 ? w.w : NULL, n, atof(argv[3]), &re, &im);
    printf("%.12g %.12g\n", re, im);
    return 0;
}

static int cmd_ddc(int argc, char **argv)     /* ddc D TAPS CUT F0 x.i16 */
{
    if (argc < 7) return 2;
    size_t len;
    int16_t *x = slurp(argv[6], &len);
    int n = (int)(len / 2);
    sddc_t d;
    if (sddc_init(&d, atoi(argv[2]), atoi(argv[3]), atof(argv[4]))) return 3;
    int32_t *iq = malloc((size_t)(n / d.decim + 1) * 8);
    int k = sddc_run(&d, x, n, atof(argv[5]), iq, n / d.decim + 1);
    printf("taps %d\n", d.taps);
    for (int i = 0; i < k; i++) printf("%d %d\n", iq[2 * i], iq[2 * i + 1]);
    return 0;
}

static int cmd_levels(void)
{
    double e2 = 0, edb = 0, ex = 0;
    uint64_t v = 1;
    for (int i = 0; i < 2000000; i++) {
        v = v * 6364136223846793005ull + 1442695040888963407ull;
        uint64_t x = v >> (i % 63);
        if (!x) continue;
        double t = log2((double)x), g = sfft_log2_q16(x) / 65536.0;
        if (fabs(t - g) > e2) e2 = fabs(t - g);
        int ex2 = (i % 21) - 10;
        double tdb = 10 * log10((double)x) + 20 * ex2 * log10(2.0), gdb = sfft_db_q8(x, ex2) / 256.0;
        if (fabs(tdb - gdb) > edb) edb = fabs(tdb - gdb);
        int32_t l = (int32_t)(v >> 40) & 0x3fffff;           /* 0 .. 64 in Q16 */
        if (l < (63 << 16)) {
            double te = pow(2.0, l / 65536.0), ge = (double)sfft_exp2_q16(l);
            double r = fabs(ge - te) / te;
            if (te > 1e6 && r > ex) ex = r;
        }
    }
    printf("log2 %.3g\ndb %.3g\nexp2rel %.3g\n", e2, edb, ex);
    return 0;
}

static int cmd_detrend(int argc, char **argv)
{
    if (argc < 4) return 2;
    size_t len;
    int16_t *x = slurp(argv[3], &len);
    int n = (int)(len / 2);
    sfft_detrend(x, n, atoi(argv[2]));
    for (int i = 0; i < n; i++) printf("%d\n", x[i]);
    return 0;
}

/* time per FFT on this machine (the scope's numbers come from `dsomod
 * spectrum bench` in the emulator, see SPECTRUM_BENCHMARKS.md) */
static int cmd_bench(int argc, char **argv)
{
    int n = argc > 2 ? atoi(argv[2]) : 4096, reps = argc > 3 ? atoi(argv[3]) : 100;
    sfft_t p;
    swin_t w;
    if (sfft_init(&p, n) || sw_make(&w, SW_BH4, n, 0)) return 3;
    int16_t *x = malloc((size_t)n * 2);
    int32_t *out = malloc((size_t)(n + 2) * 4), *work = malloc((size_t)n * 4);
    for (int i = 0; i < n; i++) x[i] = (int16_t)(100 * sin(i * 0.1));
    struct timespec a, b;
    clock_gettime(CLOCK_MONOTONIC, &a);
    int e;
    for (int r = 0; r < reps; r++) sfft_rfft(&p, x, w.w, out, work, &e);
    clock_gettime(CLOCK_MONOTONIC, &b);
    printf("%d %.3f us\n", n, ((b.tv_sec - a.tv_sec) * 1e9 + (b.tv_nsec - a.tv_nsec)) / 1e3 / reps);
    return 0;
}

static void print_info(const spd_info_t *i)
{
    printf("info %d %d %d %.12g %.12g %.12g %.12g %.12g\n", i->segs, i->clipped, i->bins, i->df, i->f0,
           i->enbw_bins, i->rbw, i->fs_used);
}

static int cmd_spd(int argc, char **argv)
{
    if (argc < 12) return 2;
    spd_t s;
    if (spd_init(&s, atoi(argv[2]), atoi(argv[3]), win_type(argv[4]), atof(argv[5]))) return 3;
    spd_cfg_t c = { .fs = atof(argv[6]), .vpc = atof(argv[7]), .overlap = atoi(argv[8]), .max_seg = atoi(argv[9]),
                    .dc = atoi(argv[10]), .clip_lo = -128, .clip_hi = 127 };
    size_t len;
    int16_t *x = slurp(argv[11], &len);
    float *P = malloc((size_t)(s.n / 2 + 1) * sizeof *P);
    spd_info_t inf;
    if (!spd_power(&s, &c, x, (int)(len / 2), P, &inf)) return 4;
    print_info(&inf);
    for (int k = 0; k < inf.bins; k++) printf("%.9g\n", P[k]);
    return 0;
}

static int cmd_zoom(int argc, char **argv)
{
    if (argc < 13) return 2;
    spd_t s;
    if (spd_init_complex(&s, atoi(argv[2]), atoi(argv[3]), win_type(argv[4]), 0)) return 3;
    spd_cfg_t c = { .fs = atof(argv[5]), .vpc = atof(argv[6]), .overlap = 50, .max_seg = atoi(argv[11]), .dc = 0 };
    sddc_t d;
    if (sddc_init(&d, atoi(argv[7]), atoi(argv[8]), atof(argv[9]))) return 3;
    size_t len;
    int16_t *x = slurp(argv[12], &len);
    float *P = malloc((size_t)s.n * sizeof *P);
    spd_info_t inf;
    if (!spd_zoom(&s, &d, &c, x, (int)(len / 2), atof(argv[10]), P, &inf)) return 4;
    print_info(&inf);
    printf("valid %.9g\n", spd_zoom_valid(&d));
    for (int k = 0; k < inf.bins; k++) printf("%.9g\n", P[k]);
    return 0;
}

static int cmd_stft(int argc, char **argv)
{
    if (argc < 7) return 2;
    int n = atoi(argv[2]);
    spd_t s;
    if (spd_init(&s, n, n, win_type(argv[3]), 0)) return 3;
    spd_cfg_t c = { .fs = atof(argv[5]), .vpc = 1 };
    size_t len;
    int16_t *x = slurp(argv[6], &len);
    int maxr = (int)(len / 2) / atoi(argv[4]) + 1, nb = n / 2 + 1;
    float *rows = malloc((size_t)maxr * nb * sizeof *rows);
    int r = spd_stft(&s, &c, x, (int)(len / 2), atoi(argv[4]), rows, maxr, NULL);
    printf("rows %d\n", r);
    for (int i = 0; i < r * nb; i++) printf("%.9g\n", rows[i]);
    return 0;
}

static int cmd_zspan(int argc, char **argv)
{
    if (argc < 7) return 2;
    size_t len;
    int16_t *x = slurp(argv[6], &len);
    int n = (int)(len / 2);
    float *env = malloc((size_t)n * sizeof *env);
    double dt = 0;
    int k = spd_zerospan(x, n, atof(argv[2]), atof(argv[3]), atof(argv[4]), atof(argv[5]), env, n, &dt);
    printf("dt %.12g %d\n", dt, k);
    for (int i = 0; i < k; i++) printf("%.9g\n", env[i]);
    return 0;
}

static int cmd_counter(int argc, char **argv)
{
    if (argc < 5) return 2;
    size_t len;
    int16_t *x = slurp(argv[4], &len);
    double unc;
    double f = spd_counter(x, (int)(len / 2), atof(argv[2]), atof(argv[3]), &unc);
    printf("%.12g %.6g\n", f, unc);
    return 0;
}

static void pr_peak(const spm_peak_t *p) { printf("%.12g %.9g %d\n", p->f, p->p, p->k); }

static int cmd_meas(int argc, char **argv)
{
    if (argc < 12) return 2;
    size_t len;
    float *P = slurp(argv[2], &len);
    spm_t s = { .p = P, .nbins = (int)(len / 4), .f0 = atof(argv[3]), .df = atof(argv[4]), .enbw = atof(argv[5]),
                .lobe = atoi(argv[6]), .avg = atoi(argv[7]), .fmin = atof(argv[8]), .fmax = atof(argv[9]) };
    static sw_interp_t ip;                      /* SFFT_IP="window n param pad": correct the peaks */
    char wn[32];
    int nw;
    double par, pad;
    swin_t w;
    if (getenv("SFFT_IP") && sscanf(getenv("SFFT_IP"), "%31s %d %lf %lf", wn, &nw, &par, &pad) == 4 &&
        !sw_make(&w, win_type(wn), nw, par)) { sw_interp_make(&ip, &w, pad); s.ip = &ip; sw_free(&w); }
    const char *f = argv[10];
    char **a = argv + 11;
    int na = argc - 11;
    #define A(i) (i < na ? atof(a[i]) : 0)
    if (!strcmp(f, "peaks")) {
        spm_peak_t pk[64];
        int n = spm_peaks(&s, A(0), A(1), A(2), A(3), pk, (int)A(4) > 64 ? 64 : (int)A(4));
        for (int i = 0; i < n; i++) pr_peak(&pk[i]);
    } else if (!strcmp(f, "next")) {
        spm_peak_t pk;
        if (!spm_next_peak(&s, A(0), (int)A(1), A(2), A(3), &pk)) pr_peak(&pk);
    } else if (!strcmp(f, "max")) {
        spm_peak_t pk;
        if (!spm_extreme(&s, A(0), A(1), (int)A(2), &pk)) pr_peak(&pk);
    } else if (!strcmp(f, "band")) {
        printf("%.12g\n", spm_band_power(&s, A(0), A(1)));
    } else if (!strcmp(f, "floor")) {
        printf("%.12g\n", spm_floor(&s, A(0), A(1)));
    } else if (!strcmp(f, "chp")) {
        spm_chp_t r;
        if (!spm_chp(&s, A(0), A(1), &r)) printf("%.12g %.12g %.12g %.12g\n", r.power, r.psd, r.lo, r.hi);
    } else if (!strcmp(f, "obw")) {
        spm_obw_t r;
        if (!spm_obw(&s, A(0), A(1), A(2), &r)) printf("%.12g %.12g %.12g %.12g %.12g\n", r.lo, r.hi, r.bw, r.centre, r.total);
    } else if (!strcmp(f, "xdb")) {
        double lo, hi;
        if (!spm_xdb(&s, A(0), A(1), &lo, &hi)) printf("%.12g %.12g\n", lo, hi);
    } else if (!strcmp(f, "acpr")) {
        spm_acpr_t r;
        if (!spm_acpr(&s, A(0), A(1), A(2), A(3), &r))
            printf("%.12g %.12g %.12g %.12g %.12g %.12g %.12g\n", r.main, r.lo[0], r.hi[0], r.lo[1], r.hi[1], r.lo[2], r.hi[2]);
    } else if (!strcmp(f, "harm")) {
        spm_harm_t r;
        if (!spm_harmonics(&s, A(0), (int)A(1), &r)) {
            printf("%.12g %.12g %d\n", r.thd, r.thdn, r.nvalid);
            for (int h = 1; h <= r.n; h++) printf("%d %.12g %.12g %d %d\n", h, r.f[h], r.p[h], r.valid[h], r.found[h]);
        }
    } else if (!strcmp(f, "fund")) {                     /* last fs f_top cnt */
        spm_peak_t pk;
        s.fs = A(1); s.f_top = A(2);
        int k = spm_fundamental(&s, A(0), A(3), &pk);
        printf("%d ", k);
        if (k) pr_peak(&pk); else puts("");
    } else if (!strcmp(f, "alias")) {                    /* f1 u fs f_top fa fb */
        spm_peak_t pk[16];
        int h[16], k = spm_aliases(&s, A(0), A(1), A(2), A(3), A(4), A(5), pk, h, 16);
        for (int i = 0; i < k; i++) { printf("%d ", h[i]); pr_peak(&pk[i]); }
    } else if (!strcmp(f, "noise")) {
        spm_noise_t r;
        if (!spm_noise(&s, A(0), &r))
            printf("%.12g %.12g %.12g %.12g %.9g %.9g %.9g %.9g %.12g %.9g %.12g\n", r.f_sig, r.sig, r.noise, r.dist,
                   r.snr, r.sinad, r.thd, r.sfdr, r.f_spur, r.enob, r.floor_psd);
    } else if (!strcmp(f, "imd")) {
        spm_imd_t r;
        if (!spm_imd(&s, A(0), A(1), &r))
            printf("%.12g %.12g %.12g %.12g %.12g %.12g %.12g %.12g %.12g %.12g %.9g %.9g %.12g\n", r.f1, r.f2, r.p1, r.p2,
                   r.f3l, r.f3h, r.p3l, r.p3h, r.p2d, r.p2s, r.imd3_dbc, r.imd2_dbc, r.oip3_v2);
    } else if (!strcmp(f, "pn")) {
        double offs[16], out[16];
        int n = na - 1 > 16 ? 16 : na - 1;
        for (int i = 0; i < n; i++) offs[i] = A(i + 1);
        if (spm_phase_noise(&s, A(0), offs, n, out) >= 0)
            for (int i = 0; i < n; i++) printf("%.9g\n", out[i]);
    } else return 2;
    #undef A
    return 0;
}

/* in pieces of 4000 bytes, as pdeep.c reads them */
static int cmd_deep(int argc, char **argv)
{
    if (argc < 12) return 2;
    int seg = atoi(argv[2]), n = atoi(argv[3]), m = atoi(argv[8]), d2 = atoi(argv[9]);
    uint32_t step = (uint32_t)atoi(argv[10]);
    size_t len;
    uint8_t *x = slurp(argv[11], &len);
    static int16_t tab[2 * DDC_TAB];
    spd_mix_table(tab);
    int max = (int)(len / (size_t)(m * d2)) + 1, k = 0;
    int32_t *iq = malloc((size_t)max * 8);
    ddc_t d;
    ddc_start(&d, tab, step, m, d2);
    for (size_t i = 0; i < len; i += 4000) k += ddc_run(&d, x + i, len - i > 4000 ? 4000 : (int)(len - i), iq + 2 * k, max - k);
    spd_t s;
    if (spd_init_complex(&s, n, seg, win_type(argv[4]), 0)) return 3;
    spd_cfg_t c = { .fs = atof(argv[5]), .vpc = atof(argv[6]), .dc = atoi(argv[7]), .max_seg = 1 };
    float *P = malloc((size_t)n * sizeof *P);
    spd_info_t inf;
    if (!spd_iq(&s, &c, iq, k, m, d2, step, tab, P, &inf)) return 4;
    print_info(&inf);
    for (int i = 0; i < inf.bins; i++) printf("%.9g\n", P[i]);
    return 0;
}

static int cmd_plan(int argc, char **argv)
{
    if (argc < 10) return 2;
    spd_want_t w = { .f_lo = atof(argv[2]), .f_hi = atof(argv[3]), .t = atof(argv[4]), .nch = atoi(argv[5]), .nread = atoi(argv[6]),
                     .depth = atoi(argv[7]), .tdiv = atof(argv[8]), .fixed = atoi(argv[9]) };
    spd_rec_t r;
    if (spd_plan_record(&w, &r)) { puts("none"); return 0; }
    printf("%d %.9g %.9g %d %d %d %u %d %.9g\n", r.depth, r.tdiv, r.fs, r.n, r.m, r.d2, r.step, r.seg, r.t);
    return 0;
}

static int read_peaks(const char *path, spm_peak_t *pk, int max)
{
    FILE *f = fopen(path, "r");
    int n = 0;
    if (!f) return 0;
    while (n < max && fscanf(f, "%lf %lf", &pk[n].f, &pk[n].p) == 2) pk[n++].k = 0;
    fclose(f);
    return n;
}

static int cmd_classify(int argc, char **argv)
{
    if (argc < 9) return 2;
    static spm_peak_t a[256], b[256];
    static spm_class_t o[256];
    int na = read_peaks(argv[7], a, 256), nb = read_peaks(argv[8], b, 256);
    spm_ccfg_t c = { .fs_a = atof(argv[2]), .fs_b = atof(argv[3]), .tol = atof(argv[4]), .level_tol_db = 3,
                     .f_limit = atof(argv[5]), .f_nominal = atof(argv[6]) };
    spm_classify(&c, a, na, b, nb, o);
    for (int i = 0; i < na; i++) printf("%.9g %s %d %.9g %d\n", o[i].f, SPC_NAMES[o[i].cls], o[i].flags, o[i].f_true, o[i].harm);
    return 0;
}

/* spm_quantile() against sorting: random lengths, many equal values, sorted ones */
static int cmp_flt(const void *a, const void *b) { float x = *(const float *)a, y = *(const float *)b; return x < y ? -1 : x > y; }
static int cmd_quantile(void)
{
    static float p[9000], t[9000];
    int bad = 0;
    for (int r = 0; r < 3000; r++) {
        int n = r < 60 ? 1 + r / 3 : 1 + rand() % (r % 10 ? 900 : 9000), kind = rand() % 4;
        for (int i = 0; i < n; i++) {
            float x = (float)(pow(10, rand() / (double)RAND_MAX * 18 - 15));
            p[i] = kind == 0 ? x : kind == 1 ? (float)(rand() % 5) : kind == 2 ? (float)i : (float)(n - i);
        }
        memcpy(t, p, (size_t)n * sizeof *t);
        qsort(t, (size_t)n, sizeof *t, cmp_flt);
        double med = n & 1 ? t[n / 2] : 0.5 * ((double)t[n / 2 - 1] + t[n / 2]);
        bad += spm_quantile(p, n, 0.5) != med || spm_quantile(p, n, 0.1) != (double)t[(int)(0.1 * n)];
    }
    printf("%d\n", bad);
    return 0;
}

/* what spd_iq() gives back to the edges of a band against the formula: the
 * largest difference in dB over the part that is shown */
static int cmd_droop(void)
{
    static int32_t iq[2 * (16384 + 8)];
    static float P[16384];
    static int16_t tab[2 * 4096];
    double worst = 0;
    spd_mix_table(tab);
    for (int i = 0; i < 2 * (16384 + 8); i++) iq[i] = (rand() % 2001 - 1000) * 65536;
    for (int t = 0; t < 2; t++) {
        spd_t p;
        int n = t ? 16384 : 1024;
        if (spd_init_complex(&p, n, n, SW_BH4, 0)) return 3;
        for (int d2 = 1; d2 <= 32; d2 += d2 == 1 ? 1 : 6)
            for (int m = 2; m <= 8; m += 3) {
                spd_cfg_t c = { .fs = 250e6, .vpc = 0.004, .max_seg = 1 };
                spd_info_t in;
                if (!spd_iq(&p, &c, iq, n + 8, m, d2, 100, tab, P, &in)) return 4;
                int D = m * d2;
                for (int k = 0; k < n; k++) {
                    double x = M_PI * ((double)k / n - 0.5), h = x ? sin(x) / (D * sin(x / D)) : 1;
                    if (h < 0.72) continue;
                    double e = fabs(10 * log10(p.droop[k] * pow(h, 6)));
                    if (e > worst) worst = e;
                }
            }
        spd_free(&p);
    }
    printf("%.6f\n", worst);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 2) return 2;
    if (!strcmp(argv[1], "droop")) return cmd_droop();
    if (!strcmp(argv[1], "quantile")) return cmd_quantile();
    const char *c = argv[1];
    if (!strcmp(c, "rfft")) return cmd_rfft(argc, argv);
    if (!strcmp(c, "cfft")) return cmd_cfft(argc, argv);
    if (!strcmp(c, "win")) return cmd_win(argc, argv);
    if (!strcmp(c, "detect")) return cmd_detect(argc, argv);
    if (!strcmp(c, "goertzel")) return cmd_goertzel(argc, argv);
    if (!strcmp(c, "dftat")) return cmd_dftat(argc, argv);
    if (!strcmp(c, "ddc")) return cmd_ddc(argc, argv);
    if (!strcmp(c, "levels")) return cmd_levels();
    if (!strcmp(c, "detrend")) return cmd_detrend(argc, argv);
    if (!strcmp(c, "bench")) return cmd_bench(argc, argv);
    if (!strcmp(c, "spd")) return cmd_spd(argc, argv);
    if (!strcmp(c, "zoom")) return cmd_zoom(argc, argv);
    if (!strcmp(c, "stft")) return cmd_stft(argc, argv);
    if (!strcmp(c, "zspan")) return cmd_zspan(argc, argv);
    if (!strcmp(c, "counter")) return cmd_counter(argc, argv);
    if (!strcmp(c, "meas")) return cmd_meas(argc, argv);
    if (!strcmp(c, "deep")) return cmd_deep(argc, argv);
    if (!strcmp(c, "plan")) return cmd_plan(argc, argv);
    if (!strcmp(c, "classify")) return cmd_classify(argc, argv);
    return 2;
}
