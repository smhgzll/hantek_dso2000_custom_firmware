/* dab_host.c - the DAB decoder (src/dsomod/dab.c) on made-up blocks, on a PC.
 *   dab_host test            all cases, exit code 1 when one fails
 *   dab_host rec FILE BLOCK  a record of the scope (.dsow) and one block of it
 * "converter": 8-bit samples at a rate of the scope's, FM stations beside and
 * the neighbouring blocks, through the FPGA reader's mixer (ddc.h) as pdeep.c
 * does it. */
#include <stdio.h>
#include <time.h>
#include "dabgen.h"
#include "../../src/dsomod/dab.h"
#include "../../src/dsomod/ddc.h"
#include "../../src/dsomod/rds.h"

static const dg_srv_t SRV[] = {
    { 0x1201, "Radio One", 1, 0, 72, 96, 1, 10, 9 }, { 0x1202, "Jazz & More", 2, 72, 66, 88, 1, 24, 9 }, { 0x1203, "Talk 24", 3, 138, 48, 64, 1, 3, 8 },
    { 0x1204, "Klassik", 4, 186, 96, 128, 0, 14, 8 }, { 0x1205, "T\x9crk\x8d " "FM", 5, 282, 54, 72, 1, 25, 41 }, { 0x1206, "Sport", 6, 336, 36, 48, 1, 4, 9 },
    { 0x1207, "Oldies", 7, 372, 66, 88, 1, 27, 9 }, { 0x1208, "News Now", 8, 438, 48, 64, 1, 1, 9 } };
static const dg_ens_t ENS = { 0x1234, "Test Ensemble", 8, SRV };
static const dg_srv_t SRV2[] = { { 0x2201, "Next Door", 9, 0, 72, 96, 1, 10, 9 } };
static const dg_ens_t ENS2 = { 0x2234, "Neighbour", 1, SRV2 };

static uint64_t g_r = 88172645463325252ull;
static double uni(void) { g_r ^= g_r << 13; g_r ^= g_r >> 7; g_r ^= g_r << 17; return (double)(g_r >> 11) / 9007199254740992.0; }
static double gauss(void) { return sqrt(-2 * log(uni() + 1e-300)) * cos(2 * M_PI * uni()); }

static float complex *A, *B;
static int g_bad;
static void verdict(int ok, const char *name) { printf("%s %s\n", ok ? "ok  " : "BAD ", name); if (!ok) g_bad++; }

/* pairs at fs: the block with echoes, off Hz from the middle, noise cn dB under it (in its 1.536 MHz) */
static int16_t *pairs(double t0, double secs, double fs, double off, double cn, int mirror, int echo, int *n)
{
    *n = (int)(secs * fs);
    int16_t *o = malloc((size_t)*n * 4);
    double s = pow(10, -cn / 20) * sqrt(fs / 1.536e6) * M_SQRT1_2;
    for (int i = 0; i < *n; i++) {
        double t = t0 + i / fs;
        float complex v = dg_at(A, t);
        if (echo) v = (v + 0.6f * I * dg_at(A, t - 18e-6) + 0.4f * dg_at(A, t - 90e-6)) / 1.233f;
        double w = 2 * M_PI * fmod(off * i / fs, 1);
        v *= cos(w) + sin(w) * I;
        v += s * gauss() + s * gauss() * I;
        if (mirror) v = conjf(v);
        double a = 3000 * creal(v), b = 3000 * cimag(v);
        o[2 * i] = (int16_t)(a > 32767 ? 32767 : a < -32767 ? -32767 : a); o[2 * i + 1] = (int16_t)(b > 32767 ? 32767 : b < -32767 ? -32767 : b);
    }
    return o;
}

static void base(const char *name, double secs, double fs, double off, double tune, double cn, int mirror, int echo, double least, double most)
{
    dab_t d; dab_ens_t e; dab_res_t r = { 0 };
    dab_open(&d, 700000); dab_clear(&e);
    int fibs = 0, good = 0, seen = 0, pieces = 6;
    double cnm = 0, o = 0;
    for (int i = 0; i < pieces; i++) {
        int n;
        int16_t *z = pairs(uni() * 0.3, secs, fs, off, cn, mirror, echo, &n);
        dab_piece(&d, z, n, fs, mirror ? -tune : tune, mirror, &r, &e);
        free(z);
        fibs += r.fibs; good += r.good; seen += r.frames; cnm += r.cn / pieces;
        if (r.frames) o = r.offset;
    }
    char b[300];
    double share = fibs ? (double)good / fibs : 0;
    snprintf(b, sizeof b, "%s, C/N %g dB: %d frames in %d pieces, %d of %d blocks right, measured %.1f dB, offset %.0f Hz (made %.0f)", name, cn, seen, pieces, good, fibs, cnm, o, off - tune);
    verdict(share >= least && share <= most && (!good || fabs(o - (off - tune)) < 60), b);
    dab_shut(&d);
}

static void show(const dab_ens_t *e)
{
    char t[40], p[8];
    dab_time(e, t, sizeof t);
    printf("     %04x \"%s\"  %s  ecc %02x  %d of 864 units, %d blocks right, %d wrong\n", (unsigned)e->eid, e->name, t, (unsigned)e->ecc, dab_cu(e), e->fibs, e->bad);
    for (int i = 0; i < e->nsrv; i++) {
        const dab_srv_t *s = &e->srv[i];
        const char *c = "data";
        const dab_sub_t *u = dab_sound(e, s, &c, p);
        printf("     %08x %-24s %-10s %-5s %3d kbit/s %-8s %-18s %s\n", (unsigned)s->sid, s->named ? s->name : "?", s->shrt, c, u ? u->kbps : 0, u ? p : "", rds_pty(s->pty), dab_lang(s->lang));
    }
}

static int right(const dab_ens_t *e, const dg_ens_t *w)
{
    char t[40];
    int ok = e->eid == w->eid && !strcmp(e->name, w->name) && e->nsrv == w->nsrv && e->ecc == 0xe3;
    dab_time(e, t, sizeof t);
    ok &= !strcmp(t, "2026-12-23 14:42");
    for (int i = 0; ok && i < w->nsrv; i++) {
        const char *c = "";
        char p[8], n[60]; size_t k = 0;
        const dab_srv_t *s = &e->srv[i];
        const dab_sub_t *u = dab_sound(e, s, &c, p);
        for (const char *q = w->srv[i].name; *q; q++) k += rds_letter(n + k, (uint8_t)*q);
        n[k] = 0;
        ok &= s->sid == w->srv[i].sid && !strcmp(s->name, n) && u && u->kbps == w->srv[i].kbps && !strcmp(c, w->srv[i].plus ? "DAB+" : "DAB") &&
              !strcmp(p, w->srv[i].plus ? "EEP 3A" : "UEP 3") && s->pty == w->srv[i].pty && s->lang == w->srv[i].lang;
        if (!ok) printf("     wrong: %s\n", w->srv[i].name);
    }
    return ok;
}

/* a record of the scope: volts at the converter, codes of vd / 25 */
typedef struct { double f, mv; } fm_t;
static uint8_t *converter(double t0, int n, double fs, double fc, double mv, double nb, const fm_t *fm, int nfm, double noise)
{
    uint8_t *x = malloc((size_t)n);
    for (int i = 0; i < n; i++) {
        double t = i / fs, c = fmod(fc * t, 1) * 2 * M_PI;
        float complex a = dg_at(A, t0 + t);
        double v = mv * (creal(a) * cos(c) - cimag(a) * sin(c));
        if (nb > 0)                         /* the blocks on both sides */
            for (int k = -1; k <= 1; k += 2) {
                double q = fmod((fc + k * 1.712e6) * t, 1) * 2 * M_PI;
                a = dg_at(B, t0 + t + 0.02 * k);
                v += nb * (creal(a) * cos(q) - cimag(a) * sin(q));
            }
        for (int k = 0; k < nfm; k++) v += fm[k].mv * sin(2 * M_PI * fmod(fm[k].f * t, 1) + 75e3 / (900.0 + 100 * k) * sin(2 * M_PI * (900 + 100 * k) * t));
        v += noise * gauss();
        int q = (int)lrint(v / 0.8) + 128;      /* 20 mV/div: 0.8 mV a code */
        x[i] = (uint8_t)(q < 0 ? 0 : q > 255 ? 255 : q);
    }
    return x;
}

static void record(const char *name, double fc, double fs, int m, int d2, double mv, double nb, const fm_t *fm, int nfm, double noise, int tries, int all)
{
    static int16_t tab[2 * DDC_TAB];
    static ddc_t c;
    dab_t d; dab_ens_t e; dab_res_t r;
    for (int i = 0; i < DDC_TAB; i++) { tab[2 * i] = (int16_t)lrint(16384 * cos(2 * M_PI * i / DDC_TAB)); tab[2 * i + 1] = (int16_t)lrint(16384 * sin(2 * M_PI * i / DDC_TAB)); }
    dab_open(&d, 700000); dab_clear(&e);
    double z = fmod(fc, fs);
    int mirror = z > fs / 2, n = 8000000 - 8000000 % (m * d2), good = 0, fibs = 0, frames = 0;
    if (mirror) z = fs - z;
    uint32_t step = (uint32_t)lrint(z / fs * DDC_TAB);
    double off = z - step * fs / DDC_TAB, out = fs / (m * d2), cn = 0;
    if (m * d2 >= 100 && n / fs < 0.04) n = 8000000;
    for (int i = 0; i < tries; i++) {
        double t0 = 0.096 * i + (n / fs > 0.11 ? 0.02 * uni() : 0.096 * 4 - 0.01);      /* a short one: begun so that it has the list; all four frames in turn */
        uint8_t *x = converter(t0, n, fs, fc, mv, nb, fm, nfm, noise);
        int32_t *w = malloc((size_t)(n / (m * d2) + 8) * 8);
        ddc_start(&c, tab, step, m, d2);
        int k = ddc_run(&c, x, n, w, n / (m * d2) + 8);
        int32_t mx = 1;
        for (int j = 0; j < 2 * k; j++) if (abs(w[j]) > mx) mx = abs(w[j]);
        int sh = 0;
        while (mx >> sh > 23000) sh++;
        int16_t *o = malloc((size_t)k * 4);
        for (int j = 0; j < 2 * k; j++) o[j] = (int16_t)(w[j] >> sh);
        good += dab_piece(&d, o, k, out, off, mirror, &r, &e);
        fibs += r.fibs; frames += r.frames; cn = r.cn;
        free(x); free(w); free(o);
    }
    char b[300];
    snprintf(b, sizeof b, "%s, %.3f MHz at %.1f MSa/s: %d frames in %d records, %d of %d blocks right, %.1f dB, offset %.0f Hz, sync %.1f, %d of 384 units",
             name, fc / 1e6, fs / 1e6, frames, tries, good, fibs, cn, r.offset, r.sync, dab_cu(&e));
    verdict(good == fibs && good > 0 && (!all || right(&e, &ENS)), b);
    if (all) show(&e);
    dab_shut(&d);
}

static int rec(const char *fn, const char *block)
{
    FILE *f = fopen(fn, "rb");
    uint8_t h[64];
    double fs, z; uint16_t hl; uint32_t n;
    if (!f || fread(h, 1, 64, f) != 64) { perror(fn); return 1; }
    memcpy(&hl, h + 6, 2); memcpy(&n, h + 8, 4); memcpy(&fs, h + 28, 8);
    int at = -1;
    for (int i = 0; i < DAB_BLOCKS; i++) if (!strcmp(DAB_NAME[i], block)) at = i;
    if (at < 0) return 1;
    fseek(f, hl, SEEK_SET);
    uint8_t *x = malloc(n);
    n = (uint32_t)fread(x, 1, n, f);
    fclose(f);
    for (uint32_t i = 0; i < n; i++) x[i] ^= 0x80;
    z = fmod(dab_freq(at), fs);
    int mirror = z > fs / 2, m = 5, d2 = (int)(fs / 5 / 2.5e6);
    if (mirror) z = fs - z;
    if (d2 < 1) d2 = 1;
    static int16_t tab[2 * DDC_TAB]; static ddc_t c;
    for (int i = 0; i < DDC_TAB; i++) { tab[2 * i] = (int16_t)lrint(16384 * cos(2 * M_PI * i / DDC_TAB)); tab[2 * i + 1] = (int16_t)lrint(16384 * sin(2 * M_PI * i / DDC_TAB)); }
    uint32_t step = (uint32_t)lrint(z / fs * DDC_TAB);
    int32_t *w = malloc((size_t)(n / (uint32_t)(m * d2) + 8) * 8), mx = 1;
    ddc_start(&c, tab, step, m, d2);
    int k = ddc_run(&c, x, (int)n, w, (int)n / (m * d2) + 8), sh = 0;
    for (int j = 0; j < 2 * k; j++) if (abs(w[j]) > mx) mx = abs(w[j]);
    while (mx >> sh > 23000) sh++;
    int16_t *o = malloc((size_t)k * 4);
    for (int j = 0; j < 2 * k; j++) o[j] = (int16_t)(w[j] >> sh);
    dab_t d; dab_ens_t e; dab_res_t r;
    dab_open(&d, 700000); dab_clear(&e);
    dab_piece(&d, o, k, fs / (m * d2), z - step * fs / DDC_TAB, mirror, &r, &e);
    printf("%s: guard %.3f, %.1f dB, frames %d, sync %.2f, offset %.0f Hz, blocks %d of %d\n", block, r.guard, r.cn, r.frames, r.sync, r.offset, r.good, r.fibs);
    if (r.good) show(&e);
    dab_shut(&d);
    return 0;
}

/* the choice of the rate, on a survey as the scope takes it (power in bins of 1 GHz / 8192) */
static void rates(void)
{
    enum { N = 4097 };
    static float p[N];
    const double df = 1e9 / 8192;
    static const struct { const char *name; double fm, blk, noise; int least, most; } C[] = {
        { "strong FM, weak blocks: 250 MSa/s, where nothing falls onto them", 1e-6, 4e-10, 1e-11, 1, 1 },
        { "strong blocks, no FM: a rate whose record is longer than a frame", 0, 1e-7, 1e-11, 4, DAB_DIVS },
    };
    for (unsigned c = 0; c < sizeof C / sizeof *C; c++) {
        for (int i = 0; i < N; i++) {
            double f = i * df;
            p[i] = (float)C[c].noise;
            if (f > 87.5e6 && f < 108e6) p[i] += (float)C[c].fm;
            for (int b = 28; b < 32; b++) if (fabs(f - dab_freq(b)) < 0.768e6) p[i] += (float)C[c].blk;
        }
        for (int b = 28; b < 32; b++) {
            dab_plan_t r = { 0 };
            int bad = dab_plan(p, N, df, dab_freq(b), NULL, 0, 0.11e-6, &r);
            double z = r.step * r.fs / 4096 + r.off, f = fmod(dab_freq(b), r.fs);
            if (r.mirror) f = r.fs - f;
            char t[200];
            snprintf(t, sizeof t, "%s; %s: by %d, %d points, %g s/div, %d samples, m %d d2 %d, %.1f dB, %.0f %% of the lists", C[c].name, DAB_NAME[b], r.div, r.depth, r.tdiv, r.n, r.m, r.d2, r.cn, 100 * r.has);
            verdict(!bad && r.div >= C[c].least && r.div <= C[c].most && fabs(z - f) < 1 && fabs(r.off) < 125e3 && r.n <= r.depth && r.fs / (r.m * r.d2) >= 2.4e6 && r.fs / (r.m * r.d2) < 5.3e6 &&
                    r.n / (r.m * r.d2) <= 1 << 19 && (r.div == 1) == (r.own && r.div == 1), t);
        }
    }
    /* what was measured counts more than what was expected */
    float seen[DAB_DIVS + 1];
    dab_plan_t r = { 0 }, q = { 0 };
    for (int i = 0; i <= DAB_DIVS; i++) seen[i] = -99;
    dab_plan(p, N, df, dab_freq(30), seen, 0, 0.11e-6, &r);
    seen[r.div] = 0;
    dab_plan(p, N, df, dab_freq(30), seen, 0, 0.11e-6, &q);
    char t[100];
    snprintf(t, sizeof t, "a rate where nothing came: by %d, then by %d", r.div, q.div);
    verdict(r.div != q.div, t);
    dab_plan(p, N, df, dab_freq(5), NULL, 5e-3, 0.11e-6, &r);
    snprintf(t, sizeof t, "a look: by %d, %d samples", r.div, r.n);
    verdict(r.div == 1 && r.own && abs(r.n - 1250000) < 16, t);
}

int main(int argc, char **argv)
{
    if (argc == 4 && !strcmp(argv[1], "rec")) return rec(argv[2], argv[3]);
    /* test: all of it; test 0 .. 3: a part (run.sh runs them side by side) */
    int part = argc > 2 ? atoi(argv[2]) : -1;
#define PART(k) if (part < 0 || part == (k))
    A = dg_make(&ENS, dab_tables, 1); B = dg_make(&ENS2, dab_tables, 7);
    PART(0) {
    rates();
    base("clean", 0.11, 2.5e6, 0, 0, 40, 0, 0, 1, 1);
    base("off by 3.3 kHz, tuned 20 kHz away", 0.11, 2.5e6, 23300, 20000, 20, 0, 0, 1, 1);
    base("the band turned round, off by -7.8 kHz", 0.11, 2.5e6, -27800, -20000, 20, 1, 0, 1, 1);
    base("echoes of 18 and 90 us, 2.0 MSa/s", 0.11, 2.0e6, 1200, 0, 15, 0, 1, 1, 1);
    base("at 5 MSa/s", 0.11, 5e6, -800, 0, 10, 0, 1, 1, 1);
    }
    PART(1) {
    base("weak", 0.11, 2.5e6, 900, 0, 7, 0, 1, 0.95, 1);
    base("weaker", 0.11, 2.5e6, 900, 0, 5, 0, 0, 0.8, 1);
    base("too weak", 0.11, 2.5e6, 900, 0, 0, 0, 0, 0, 0.1);
    }
    static const fm_t FM[] = { { 88.2e6, 20 }, { 93.7e6, 12 }, { 99.5e6, 25 }, { 104.1e6, 9 } };
    PART(2) {
    record("among FM stations and two blocks of the same strength", 227.36e6, 250e6, 5, 20, 3, 3, FM, 4, 1.5, 3, 0);
    record("at the band's other end, neighbours four times as strong", 174.928e6, 250e6, 5, 20, 2, 8, FM, 4, 1, 2, 0);
    }
    PART(3) {
    record("a long record", 227.36e6, 50e6, 5, 4, 3, 0, FM, 4, 1.5, 5, 1);
    }
    PART(1) {
    /* noise alone: nothing is found */
    dab_t d; dab_ens_t e; dab_res_t r; int n = 300000;
    dab_open(&d, 700000); dab_clear(&e);
    int16_t *z = malloc((size_t)n * 4);
    for (int i = 0; i < 2 * n; i++) z[i] = (int16_t)(3000 * gauss());
    dab_piece(&d, z, n, 2.5e6, 0, 0, &r, &e);
    char b[200];
    snprintf(b, sizeof b, "noise: guard %.3f, %.1f dB, %d frames, sync %.2f, %d blocks right", r.guard, r.cn, r.frames, r.sync, r.good);
    verdict(!r.good && r.guard < 0.08 && !e.eid, b);
    /* a carrier in the block's place, as an FM station's harmonic is: no DAB */
    for (int i = 0; i < n; i++) {
        double w = 2 * M_PI * fmod(0.31e6 * i / 2.5e6, 1) + 3 * sin(2 * M_PI * 1000 * (i / 2.5e6));
        z[2 * i] = (int16_t)(3000 * cos(w) + 300 * gauss()); z[2 * i + 1] = (int16_t)(3000 * sin(w) + 300 * gauss());
    }
    dab_piece(&d, z, n, 2.5e6, 0, 0, &r, &e);
    snprintf(b, sizeof b, "a carrier: guard %.3f, %.1f dB, %d frames, %d blocks right", r.guard, r.cn, r.frames, r.good);
    verdict(!r.good && r.guard < 0.15 && !e.eid, b);
    /* the time it takes on this PC, for a record of 32 ms */
    int k; int16_t *y = pairs(0.384 - 0.01, 0.032, 2.5e6, 0, 20, 0, 0, &k);
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    for (int i = 0; i < 20; i++) dab_piece(&d, y, k, 2.5e6, 0, 0, &r, &e);
    clock_gettime(CLOCK_MONOTONIC, &t1);
    dab_shut(&d); free(z); free(y);
    printf("%d pairs: %.2f ms\n", k, ((double)(t1.tv_sec - t0.tv_sec) * 1e3 + (double)(t1.tv_nsec - t0.tv_nsec) / 1e6) / 20);
    }
    puts(g_bad ? "FAILED" : "all passed");
    return g_bad != 0;
}
