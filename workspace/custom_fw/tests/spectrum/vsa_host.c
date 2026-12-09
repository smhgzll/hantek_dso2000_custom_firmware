/* vsa_host.c - runs dsomod's vector signal analysis (src/dsomod/spec_vsa.c)
 * on a PC for tests/spectrum/test_vsa.py, which makes the signals with
 * NumPy and checks the answers. Plain C99 + POSIX timers: it also builds
 * for the scope (the bench makes its own signal).
 *
 *   vsa_host run FMT FS FC RSYM ALPHA MAXSYM VPC x.i16 [OUT [SPS_EYE EYE_MAX VEC_MAX]]
 *       x.i16: raw little-endian int16 samples, placed so that x[n] is the
 *       first byte of an inaccessible page (VSA_GUARD=lo in the
 *       environment: x[-1] is the last byte of one): a read outside the
 *       record crashes. Prints "key value" lines
 *       (ret 0/-1, err, the metrics, sizes). With OUT, writes OUT.sym
 *       (float32 I Q pairs), OUT.dec (uint8), OUT.eye and OUT.vec (float32
 *       I Q pairs). FMT: BPSK, QPSK, 8PSK, 16QAM or 0 .. 3.
 *   vsa_host bytes FMT FS FC RSYM ALPHA MAXSYM N      svsa_bytes
 *   vsa_host bench [FS RSYM FC ITER]
 *       QPSK (RRC 0.35, 8-bit codes, +-100 codes peak) of 16384 and 40000
 *       samples: CPU ms a run, svsa_bytes, symbols, refinement
 *       iterations, EVM. Default 25 MSa/s,
 *       250 kBd, 2 MHz, 20 runs.
 */
#define _POSIX_C_SOURCE 199309L
#define _DEFAULT_SOURCE                 /* MAP_ANONYMOUS */
#include "spec_vsa.h"
#include <sys/mman.h>
#include <unistd.h>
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

/* a copy of the samples against an inaccessible page (see the top) */
static int16_t *guarded(const int16_t *x, size_t n)
{
    size_t pg = (size_t)sysconf(_SC_PAGESIZE), bytes = n * 2, data = (bytes + pg - 1) / pg * pg;
    unsigned char *m = mmap(NULL, data + pg, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (m == MAP_FAILED) { perror("mmap"); exit(2); }
    const char *g = getenv("VSA_GUARD");
    int lo = g && !strcmp(g, "lo");
    unsigned char *d;
    if (lo) { mprotect(m, pg, PROT_NONE); d = m + pg; }
    else { mprotect(m + data, pg, PROT_NONE); d = m + data - bytes; }
    memcpy(d, x, bytes);
    return (int16_t *)d;
}

static int fmt_of(const char *s)
{
    for (int i = 0; i < SV_N; i++) if (!strcmp(s, SV_NAMES[i])) return i;
    return atoi(s);
}

static void cfg_of(char **a, svsa_cfg_t *c)
{
    memset(c, 0, sizeof *c);
    c->fmt = fmt_of(a[0]);
    c->fs = atof(a[1]);
    c->fc = atof(a[2]);
    c->rsym = atof(a[3]);
    c->alpha = atof(a[4]);
    c->max_sym = atoi(a[5]);
}

static void put_pairs(const char *path, const float *i, const float *q, int n)
{
    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); exit(2); }
    for (int k = 0; k < n; k++) { fwrite(&i[k], 4, 1, f); fwrite(&q[k], 4, 1, f); }
    fclose(f);
}

static void print_res(const svsa_res_t *r, int ret)
{
    printf("ret %d\nerr %s\n", ret, ret ? r->err : "-");
    if (ret) return;
    printf("nsym %d\nevm_rms %.9g\nevm_pk %.9g\nevm_pk_sym %d\nmag_err %.9g\nphase_err %.9g\n", r->nsym,
           r->evm_rms_pct, r->evm_pk_pct, r->evm_pk_sym, r->mag_err_rms_pct, r->phase_err_rms_deg);
    printf("fc_found %.12g\nfreq_err %.9g\nrsym_found %.12g\nclock_ppm %.9g\n", r->fc_found, r->freq_err_hz,
           r->rsym_found, r->clock_err_ppm);
    printf("iq_offset %.9g\nmer %.9g\nquad_err %.9g\ngain_imb %.9g\nrho %.12g\namp_v %.9g\n", r->iq_offset_db,
           r->mer_db, r->quad_err_deg, r->gain_imb_db, r->rho, r->amp_v);
    printf("sps_eye %d\neye_n %d\nvec_n %d\nncon %d\nt_first %.12g\ndecim %d\ntaps %d\nsps %.9g\niters %d\n",
           r->sps_eye, r->eye_n, r->vec_n, r->ncon, r->t_first, r->decim, r->taps, r->sps, r->iters);
    for (int k = 0; k < r->ncon; k++) printf("con %d %.9g %.9g\n", k, r->con_i[k], r->con_q[k]);
}

static int cmd_run(int argc, char **argv)
{
    if (argc < 10) return 2;
    svsa_cfg_t c;
    cfg_of(argv + 2, &c);
    double vpc = atof(argv[8]);
    if (argc > 13) { c.sps_eye = atoi(argv[11]); c.eye_max = atoi(argv[12]); c.vec_max = atoi(argv[13]); }
    size_t len;
    int16_t *raw = slurp(argv[9], &len);
    int16_t *x = guarded(raw, len / 2);
    free(raw);
    svsa_res_t r;
    int ret = svsa_run(&c, x, (int)(len / 2), vpc, &r);
    print_res(&r, ret);
    if (!ret && argc > 10) {
        char path[512];
        snprintf(path, sizeof path, "%s.sym", argv[10]);
        put_pairs(path, r.si, r.sq, r.nsym);
        snprintf(path, sizeof path, "%s.dec", argv[10]);
        FILE *f = fopen(path, "wb");
        if (!f) { perror(path); return 2; }
        fwrite(r.dec, 1, (size_t)r.nsym, f);
        fclose(f);
        snprintf(path, sizeof path, "%s.eye", argv[10]);
        put_pairs(path, r.eye_i, r.eye_q, r.eye_n * (2 * r.sps_eye + 1));
        snprintf(path, sizeof path, "%s.vec", argv[10]);
        put_pairs(path, r.vi, r.vq, r.vec_n);
    }
    svsa_free(&r);
    return 0;
}

static int cmd_bytes(int argc, char **argv)
{
    if (argc < 9) return 2;
    svsa_cfg_t c;
    cfg_of(argv + 2, &c);
    printf("%lu\n", (unsigned long)svsa_bytes(&c, atoi(argv[8])));
    return 0;
}

/* ---------------------------------------------------------------- bench */
static double rrc(double t, double a)                 /* t in symbols; the raised cosine peaks at 1 */
{
    if (fabs(t) < 1e-9) return 1 - a + 4 * a / M_PI;
    if (fabs(fabs(4 * a * t) - 1) < 1e-9)
        return a / sqrt(2) * ((1 + 2 / M_PI) * sin(M_PI / (4 * a)) + (1 - 2 / M_PI) * cos(M_PI / (4 * a)));
    return (sin(M_PI * t * (1 - a)) + 4 * a * t * cos(M_PI * t * (1 + a))) / (M_PI * t * (1 - 16 * a * a * t * t));
}

/* QPSK, RRC alpha 0.35, symbol amplitude 55 codes, quantized to 8 bits */
static int16_t *make_qpsk(int n, double fs, double rsym, double fc)
{
    const double a = 0.35, amp = 55;
    const int span = 16, res = 64;                     /* pulse table: +-16 symbols, 64 points a symbol */
    int nt = 2 * span * res + 1;
    double *pt = malloc((size_t)nt * sizeof *pt);
    int ns = (int)(n / fs * rsym) + 2 * span + 2;
    double *si = malloc((size_t)ns * sizeof *si), *sq = malloc((size_t)ns * sizeof *sq);
    int16_t *x = malloc((size_t)n * sizeof *x);
    if (!pt || !si || !sq || !x) exit(3);
    for (int k = 0; k < nt; k++) pt[k] = rrc((double)(k - span * res) / res, a);
    uint32_t lcg = 12345;
    for (int k = 0; k < ns; k++) {
        lcg = lcg * 1103515245u + 12345u;
        si[k] = (lcg >> 16 & 1) ? -sqrt(0.5) : sqrt(0.5);
        sq[k] = (lcg >> 17 & 1) ? -sqrt(0.5) : sqrt(0.5);
    }
    for (int i = 0; i < n; i++) {
        double ts = i / fs * rsym + span, ei = 0, eq = 0;      /* time in symbols; symbol k sits at k */
        int k0 = (int)ceil(ts - span), k1 = (int)floor(ts + span);
        for (int k = k0; k <= k1; k++) {
            if (k < 0 || k >= ns) continue;
            double pos = (ts - k + span) * res;
            int j = (int)pos;
            if (j < 0 || j + 1 >= nt) continue;
            double h = pt[j] + (pos - j) * (pt[j + 1] - pt[j]);
            ei += si[k] * h; eq += sq[k] * h;
        }
        double ph = 2 * M_PI * fc * i / fs;
        double v = amp * (ei * cos(ph) - eq * sin(ph));
        long q = lround(v);
        x[i] = (int16_t)(q > 127 ? 127 : q < -128 ? -128 : q);
    }
    free(pt); free(si); free(sq);
    return x;
}

static double now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t);            /* CPU time: steadier on a busy PC */
    return t.tv_sec * 1e3 + t.tv_nsec / 1e6;
}

static int cmd_bench(int argc, char **argv)
{
    double fs = argc > 2 ? atof(argv[2]) : 25e6, rsym = argc > 3 ? atof(argv[3]) : 250e3;
    double fc = argc > 4 ? atof(argv[4]) : 2e6;
    int iters = argc > 5 ? atoi(argv[5]) : 20;
    const int lens[2] = { 16384, 40000 };
    for (int li = 0; li < 2; li++) {
        int n = lens[li];
        int16_t *x = make_qpsk(n, fs, rsym, fc);
        svsa_cfg_t c;
        memset(&c, 0, sizeof c);
        c.fmt = SV_QPSK; c.fs = fs; c.fc = fc; c.rsym = rsym; c.alpha = 0.35;
        svsa_res_t r;
        int ret = svsa_run(&c, x, n, 0.016, &r);          /* warm-up: tables */
        if (ret) { printf("n %d failed: %s\n", n, r.err); free(x); continue; }
        int nsym = r.nsym, D = r.decim, taps = r.taps, it = r.iters;
        double evm = r.evm_rms_pct, sps = r.sps;
        svsa_free(&r);
        double t0 = now_ms();
        for (int k = 0; k < iters; k++) { svsa_run(&c, x, n, 0.016, &r); svsa_free(&r); }
        double ms = (now_ms() - t0) / iters;
        printf("n %d fs %.6g rsym %.6g: %.3f ms a run, svsa_bytes %lu, D %d taps %d sps %.3f, %d symbols, %d iterations, EVM %.3f %%\n",
               n, fs, rsym, ms, (unsigned long)svsa_bytes(&c, n), D, taps, sps, nsym, it, evm);
        free(x);
    }
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "usage: vsa_host run|bytes|bench ...\n"); return 2; }
    const char *c = argv[1];
    int r = 2;
    if (!strcmp(c, "run")) r = cmd_run(argc, argv);
    else if (!strcmp(c, "bytes")) r = cmd_bytes(argc, argv);
    else if (!strcmp(c, "bench")) r = cmd_bench(argc, argv);
    if (r == 2) fprintf(stderr, "bad arguments\n");
    return r;
}
