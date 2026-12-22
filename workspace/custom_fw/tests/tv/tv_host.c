/* tv_host.c - the TV's arithmetic (src/dsomod/tv.c) on a made-up PAL station
 * (tvgen.h), sampled the way the scope does it: undersampled at 250 MHz / div,
 * 8-bit codes, in runs with parts left out between them (proll.c).
 *
 *   tv_host test                 every case below, exit code 1 on a failure
 *   tv_host pic FV DIV OUT.ppm   one station, the frame as a picture
 *   tv_host dump CASE FILE       case CASE (0..) of the list, its runs into FILE as well
 *   tv_host replay FILE [OUT]    such a file decoded again, timed (also built for ARM:
 *                                the same as "dsomod tv bench FILE" on the scope) */
#include "../../src/dsomod/tv.h"
#include "tvgen.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef struct {                         /* (fields left out are 0) */
    double fv;                           /* the picture's carrier, Hz */
    int div;                             /* 0: tv_pick()'s */
    double amp, noise, ppm, snd;         /* codes at the sync tip; their spread; the station's clock off by; sound carrier */
    int run;                             /* samples a run */
    double share;                        /* of the time that is read */
    double secs;
    int colour;
    int gap;                             /* 1: a stream without gaps at tv_pick_gapless()'s rate (black and white) */
} case_t;

static uint32_t g_rand = 1;
static double urand(void) { g_rand = g_rand * 1664525u + 1013904223u; return (g_rand >> 8) / 16777216.0; }
static double grand(void) { double u = urand() + 1e-12, v = urand(); return sqrt(-2 * log(u)) * cos(2 * M_PI * v); }

static tv_t g_tv;
static tv_snd_t g_snd;
static FILE *g_dump;                     /* "dump": the runs go there as well */
static uint8_t g_x[2 * TV_ENV_MAX];
/* the sound: each sample with its time; how loud the tone came, how clean */
#define AUD_MAX 400000
static float g_aud[AUD_MAX];
static double g_aud_t[AUD_MAX];
static int g_naud;
static double g_snd_ns, g_tone, g_snr_snd, g_snd_off;

/* a 1 kHz tone fitted to the sound (a sin + b cos + c): its peak, and the rest against it */
static void tone_fit(void)
{
    double S[3][3] = { { 0 } }, R[3] = { 0 };
    for (int i = 0; i < g_naud; i++) {
        double t = g_aud_t[i], v[3] = { sin(2 * M_PI * 1e3 * t), cos(2 * M_PI * 1e3 * t), 1 };
        for (int a = 0; a < 3; a++) { R[a] += v[a] * g_aud[i]; for (int b = 0; b < 3; b++) S[a][b] += v[a] * v[b]; }
    }
    for (int a = 0; a < 3; a++) {                /* (Gauss, small enough) */
        for (int b = a + 1; b < 3; b++) {
            double f = S[b][a] / S[a][a];
            for (int k = 0; k < 3; k++) S[b][k] -= f * S[a][k];
            R[b] -= f * R[a];
        }
    }
    double x[3];
    for (int a = 2; a >= 0; a--) { x[a] = R[a]; for (int k = a + 1; k < 3; k++) x[a] -= S[a][k] * x[k]; x[a] /= S[a][a]; }
    double e = 0;
    for (int i = 0; i < g_naud; i++) {
        double t = g_aud_t[i], m = x[0] * sin(2 * M_PI * 1e3 * t) + x[1] * cos(2 * M_PI * 1e3 * t) + x[2];
        e += (g_aud[i] - m) * (g_aud[i] - m);
    }
    g_tone = hypot(x[0], x[1]);
    double rms = g_naud ? sqrt(e / g_naud) : 1;
    g_snr_snd = 20 * log10(g_tone / sqrt(2) / (rms > 1e-9 ? rms : 1e-9));
}

static double run_case(const case_t *c, double *cpu_ns)
{
    int div = c->div;
    double off = 0, bw = 0;
    if (c->gap) tv_pick_gapless(c->fv, &div, &off, &bw);
    else if (!div) tv_pick(c->fv, &div, &off);
    double fs = 250e6 / div;
    g_tv.colour = c->colour;
    tv_init(&g_tv, fs, c->fv);
    tv_snd_init(&g_snd, fs, c->fv);
    g_naud = 0;
    clock_t sused = 0;
    static int16_t pcm[4096];
    uint64_t p = 1000 * 64;
    double end = c->secs * fs, k = 1 + c->ppm * 1e-6;
    clock_t used = 0;
    long smp = 0;
    while (p < end) {
        for (int i = 0; i < c->run; i++) {
            double t = (double)(p + (uint64_t)i) / fs * k;
            int v = (int)lrint(128 + 1.3 + c->amp * g_rf(t, c->fv, c->snd) + c->noise * grand());
            g_x[i] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
        }
        if (g_dump) { uint32_t n = (uint32_t)c->run; fwrite(&p, sizeof p, 1, g_dump); fwrite(&n, sizeof n, 1, g_dump); fwrite(g_x, 1, n, g_dump); }
        clock_t t0 = clock();
        tv_dc(&g_tv, g_x, c->run);
        tv_run(&g_tv, g_x, c->run, p);
        used += clock() - t0;
        if (c->snd > 0) {
            /* the sound: on from the last run without a gap, else a piece of its own (its first samples left out) */
            t0 = clock();
            int cont = c->share >= 1;
            if (!cont) tv_snd_reset(&g_snd);
            tv_snd_dc(&g_snd, g_tv.dc16);
            int o = tv_snd_run(&g_snd, g_x, c->run, pcm, 4096);
            sused += clock() - t0;
            static uint64_t made;                /* sound samples so far (without gaps: their times follow from it) */
            if (p == 1000 * 64) made = 0;
            double D = 8.0 * g_snd.r2 * g_snd.r3;
            for (int j = 0; j < o && g_naud < AUD_MAX; j++) {
                double at = cont ? (double)(made + (uint64_t)j) * D : (double)p + 8.0 * g_snd.r2 * (4 + (j + 1) * g_snd.r3);
                if (!cont && j < 6) continue;
                if (cont && made + (uint64_t)j < 3000) continue;      /* (the first tenth of a second: the mean is not known yet) */
                g_aud[g_naud] = pcm[j]; g_aud_t[g_naud++] = at / fs * k;
            }
            made += (uint64_t)o;
        }
        smp += c->run;
        double gap = c->run * (1 / c->share - 1) * (0.8 + 0.4 * urand());
        p += (uint64_t)c->run + ((uint64_t)gap & ~63ull);
    }
    if (cpu_ns) *cpu_ns = (double)used / CLOCKS_PER_SEC * 1e9 / (double)smp;
    g_snd_ns = (double)sused / CLOCKS_PER_SEC * 1e9 / (double)smp;
    g_snd_off = tv_snd_offset(&g_snd);
    tone_fit();
    return fs;
}

static void rgb_at(int row, int x, int *r, int *g, int *b)
{
    uint16_t v = g_tv.pix[row][x];
    *r = (v >> 11) << 3; *g = (v >> 5 & 63) << 2; *b = (v & 31) << 3;
}

static void ppm(const char *path)
{
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", TV_W, TV_H);
    for (int y = 0; y < TV_H; y++) for (int x = 0; x < TV_W; x++) {
        int r, g, b;
        rgb_at(y, x, &r, &g, &b);
        fputc(r, f); fputc(g, f); fputc(b, f);
    }
    fclose(f);
}

static int g_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("  FAIL: "); printf(__VA_ARGS__); printf("\n"); g_fail++; } } while (0)

/* the bars' and steps' colours where they should be: how far off they are in 9 rows of 10 (a row or two that is
 * older or without its burst is no failure) */
static int cmp_int(const void *a, const void *b) { return *(const int *)a - *(const int *)b; }
static int g_mean;                       /* the bars' mean colour: how far off, the worst of them */
static int picture_error(int colour, int *bars, int *steps, double *cover)
{
    static const int BAR[8][3] = { {191,191,191}, {191,191,0}, {0,191,191}, {0,191,0}, {191,0,191}, {191,0,0}, {0,0,191}, {0,0,0} };
    int n = 0, nb = 0, ns = 0;
    static int eb[TV_H], es[TV_H];
    for (int y = 0; y < TV_H; y++) n += g_tv.age[y] > 0;
    *cover = (double)n / TV_H;
    for (int y = 30; y < 260; y++) {
        if (!g_tv.age[y]) continue;
        int worst = 0;
        for (int k = 0; k < 8; k++) {
            int r = 0, g = 0, b = 0;
            for (int x = k * TV_W / 8 + TV_W / 32; x < k * TV_W / 8 + 3 * TV_W / 32; x++) { int rr, gg, bb; rgb_at(y, x, &rr, &gg, &bb); r += rr; g += gg; b += bb; }
            r /= TV_W / 16; g /= TV_W / 16; b /= TV_W / 16;
            int er, eg, eb_;
            if (colour) { er = BAR[k][0]; eg = BAR[k][1]; eb_ = BAR[k][2]; }
            else { int yy = (int)lrint(0.299 * BAR[k][0] + 0.587 * BAR[k][1] + 0.114 * BAR[k][2]); er = eg = eb_ = yy; }
            int d = abs(r - er); if (abs(g - eg) > d) d = abs(g - eg); if (abs(b - eb_) > d) d = abs(b - eb_);
            if (d > worst) worst = d;
        }
        eb[nb++] = worst;
    }
    for (int y = 296; y < 380; y++) {
        if (!g_tv.age[y]) continue;
        int worst = 0;
        for (int k = 0; k < 6; k++) {
            int s = 0;
            for (int x = k * TV_W / 12 + TV_W / 48; x < k * TV_W / 12 + 3 * TV_W / 48; x++) { int rr, gg, bb; rgb_at(y, x, &rr, &gg, &bb); s += gg; }
            s /= TV_W / 24;
            int d = abs(s - (int)lrint(k / 5.0 * 255));
            if (d > worst) worst = d;
        }
        es[ns++] = worst;
    }
    qsort(eb, (size_t)nb, sizeof *eb, cmp_int);
    qsort(es, (size_t)ns, sizeof *es, cmp_int);
    g_mean = 0;
    for (int k = 0; k < 8; k++) {
        long r = 0, g = 0, b = 0, c = 0;
        for (int y = 30; y < 260; y++) if (g_tv.age[y]) for (int x = k * TV_W / 8 + TV_W / 32; x < k * TV_W / 8 + 3 * TV_W / 32; x++) { int rr, gg, bb; rgb_at(y, x, &rr, &gg, &bb); r += rr; g += gg; b += bb; c++; }
        if (!c) { g_mean = 999; continue; }
        int er = BAR[k][0], eg = BAR[k][1], eb_ = BAR[k][2];
        if (!colour) er = eg = eb_ = (int)lrint(0.299 * BAR[k][0] + 0.587 * BAR[k][1] + 0.114 * BAR[k][2]);
        int d = abs((int)(r / c) - er); if (abs((int)(g / c) - eg) > d) d = abs((int)(g / c) - eg); if (abs((int)(b / c) - eb_) > d) d = abs((int)(b / c) - eb_);
        if (d > g_mean) g_mean = d;
        if (getenv("TV_BARS")) printf("    bar %d: %3ld %3ld %3ld (want %3d %3d %3d)\n", k, r / c, g / c, b / c, er, eg, eb_);
    }
    *bars = nb ? eb[nb * 9 / 10] : 999;
    *steps = ns ? es[ns * 9 / 10] : 999;
    return *bars > *steps ? *bars : *steps;
}

static void report(const char *name, const case_t *c, double fs, double ns, int want_bars, double want_cover)
{
    int bars, steps;
    double cover;
    picture_error(c->colour, &bars, &steps, &cover);
    tv_stats_t *s = &g_tv.st;
    double Ptrue = g_tv.fe / TV_FH / (1 + c->ppm * 1e-6), perr = (g_tv.P - Ptrue) / Ptrue * 1e6;
    printf("%-34s fs %5.2f: lock %d, runs %u, lines %u drawn %u, vsync %u, colour %u, level %.2f, snr %.1f dB, "
           "line period %+.2f ppm, rows %.0f %%, bars off by %d (their mean %d), steps %d, %.1f ns a sample\n",
           name, fs / 1e6, g_tv.vlock, s->runs, s->lines, s->drawn, s->vsync, s->colour, s->level, s->snr, perr, cover * 100, bars, g_mean, steps, ns);
    if (c->snd > 0)
        printf("%-34s sound: %.0f samples/s, %d samples, tone %.0f (9378 for 30 kHz), %.1f dB clean, carrier %+.0f Hz off, %.1f ns a sample\n",
               "", g_snd.rate, g_naud, g_tone, g_snr_snd, g_snd_off, g_snd_ns);
    if (c->snd > 0) {
        CHECK(fabs(g_tone / 9378 - 1) < 0.05, "%s: the tone came %.0f, not 9378", name, g_tone);
        CHECK(g_snr_snd >= (c->share >= 1 ? 40 : 18), "%s: the sound only %.1f dB clean", name, g_snr_snd);
    }
    CHECK(g_tv.vlock == 1, "%s: no vertical lock", name);
    CHECK(fabs(perr) < 20, "%s: line period off by %.2f ppm", name, perr);
    CHECK(cover >= want_cover, "%s: only %.0f %% of the rows", name, cover * 100);
    CHECK(bars <= want_bars && steps <= want_bars, "%s: colours off by %d / %d", name, bars, steps);
    CHECK(g_mean <= (want_bars > 60 ? 30 : 15), "%s: the bars' mean colour off by %d", name, g_mean);
}

typedef struct { const char *name; case_t c; int bars; double cover; } named_t;
static const named_t T[] = {
    { "E3, colour, clean", { 55.25e6, 0, 70, 1.5, 0, 0.2, 20480, 0.40, 1.2, 1 }, 40, 0.97 },
    { "E3, black and white", { 55.25e6, 0, 70, 1.5, 0, 0.2, 20480, 0.40, 1.2, 0 }, 30, 0.97 },
    { "E3 at 25 MSa/s, 35 %", { 55.25e6, 10, 70, 1.5, 0, 0.2, 20480, 0.35, 1.2, 1 }, 40, 0.95 },
    { "E3 at 31.25 MSa/s (folded back)", { 55.25e6, 8, 70, 1.5, 0, 0.2, 20480, 0.30, 1.2, 1 }, 45, 0.93 },
    { "E3, station clock +40 ppm", { 55.25e6, 0, 70, 1.5, 40, 0.2, 20480, 0.40, 1.5, 1 }, 40, 0.97 },
    { "E3, noisy (weak station)", { 55.25e6, 0, 40, 5, 0, 0.2, 20480, 0.40, 1.5, 1 }, 130, 0.95 },
    { "E3, short runs (13,600)", { 55.25e6, 0, 70, 1.5, 0, 0.2, 13600, 0.40, 1.2, 1 }, 40, 0.95 },
    { "E5 (band III)", { 175.25e6, 0, 70, 1.5, 0, 0.2, 20480, 0.40, 1.2, 1 }, 45, 0.95 },
    { "E2, no sound carrier", { 48.25e6, 0, 70, 1.5, 0, 0, 20480, 0.40, 1.2, 1 }, 40, 0.97 },
    { "E3 without gaps (black and white)", { 55.25e6, 0, 70, 1.5, 0, 0.2, 32768, 1.0, 1.2, 0, 1 }, 40, 0.97 },
    { "E7 without gaps (black and white)", { 189.25e6, 0, 70, 1.5, 0, 0.2, 32768, 1.0, 1.2, 0, 1 }, 40, 0.97 },
    { "E10 without gaps (black and white)", { 210.25e6, 0, 70, 1.5, 0, 0.2, 32768, 1.0, 1.2, 0, 1 }, 40, 0.97 },
};
#define NT ((int)(sizeof T / sizeof *T))

int main(int argc, char **argv)
{
    if (argc >= 4 && !strcmp(argv[1], "dump")) {
        int i = atoi(argv[2]);
        if (i < 0 || i >= NT || !(g_dump = fopen(argv[3], "wb"))) { fprintf(stderr, "dump: no case %d or no file\n", i); return 2; }
        case_t c = T[i].c;
        int div = c.div; double off = 0, bw = 0;
        if (c.gap) tv_pick_gapless(c.fv, &div, &off, &bw); else if (!div) tv_pick(c.fv, &div, &off);
        double fs = 250e6 / div;
        int32_t fl = (c.share >= 1) | (c.colour ? 2 : 0);
        fwrite("TVR1", 4, 1, g_dump); fwrite(&fs, sizeof fs, 1, g_dump); fwrite(&c.fv, sizeof c.fv, 1, g_dump); fwrite(&fl, sizeof fl, 1, g_dump);
        double ns;
        run_case(&c, &ns);
        report(T[i].name, &c, fs, ns, T[i].bars, T[i].cover);
        fclose(g_dump);
        return g_fail != 0;
    }
    if (argc >= 3 && !strcmp(argv[1], "replay")) {
        tv_bench_t b;
        static int16_t pcm[1 << 20];
        if (tv_replay(argv[2], &g_tv, &g_snd, pcm, 1 << 20, &b)) { fprintf(stderr, "replay: cannot read %s\n", argv[2]); return 2; }
        int bars, steps;
        double cover;
        picture_error(g_tv.colour, &bars, &steps, &cover);
        printf("replay: %d runs, %llu samples at %.2f MSa/s: lock %d, lines %u drawn %u, vsync %u, colour %u, rows %.0f %%, bars off by %d (their mean %d), "
               "steps %d; %d sound samples; picture %.1f ns a sample, sound %.1f\n", b.runs, (unsigned long long)b.samples, g_tv.fs / 1e6, g_tv.vlock,
               g_tv.st.lines, g_tv.st.drawn, g_tv.st.vsync, g_tv.st.colour, cover * 100, bars, g_mean, steps, b.sound, b.ns_pic, b.ns_snd);
        if (argc >= 4) ppm(argv[3]);
        return 0;
    }
    if (argc >= 5 && !strcmp(argv[1], "pic")) {
        case_t c = { atof(argv[2]), atoi(argv[3]), 70, 2, 0, getenv("TV_SND") ? atof(getenv("TV_SND")) : 0.2, 20480, 0.4, 1.0, 1 };
        if (argc >= 6) c.noise = atof(argv[5]);
        double ns, fs = run_case(&c, &ns);
        report("picture", &c, fs, ns, 999, 0);
        ppm(argv[4]);
        return 0;
    }
    if (argc < 2 || strcmp(argv[1], "test")) { fprintf(stderr, "usage: tv_host test | pic FV DIV OUT.ppm [NOISE] | dump CASE FILE | replay FILE [OUT.ppm]\n"); return 2; }
    /* the rate for each VHF channel: a carrier at the band's middle part, and inside it */
    static const double CH[] = { 48.25e6, 55.25e6, 62.25e6, 175.25e6, 182.25e6, 189.25e6, 196.25e6, 203.25e6, 210.25e6, 217.25e6, 224.25e6 };
    int bad = 0;
    for (unsigned i = 0; i < sizeof CH / sizeof *CH; i++) {
        int div; double off;
        int r = tv_pick(CH[i], &div, &off);
        printf("E%-2u %.2f MHz: 250 / %d = %.2f MSa/s, the carrier %+.2f MHz from fs/4%s\n", i + 2, CH[i] / 1e6, div, 250.0 / div, off / 1e6, r ? " (does not fit whole)" : "");
        bad += r != 0 && i != 4 && i != 5;      /* E6 would need 250 / 7, E7 fits at no rate */
    }
    CHECK(bad == 0, "%d VHF channels besides E6 and E7 do not fit", bad);
    for (int i = 0; i < NT; i++) {
        double ns, fs = run_case(&T[i].c, &ns);
        report(T[i].name, &T[i].c, fs, ns, T[i].bars, T[i].cover);
        if (getenv("TV_PPMDIR")) { char b[512]; snprintf(b, sizeof b, "%s/case%d.ppm", getenv("TV_PPMDIR"), i); ppm(b); }
    }
    printf(g_fail ? "%d FAILED\n" : "all checks passed\n", g_fail);
    return g_fail != 0;
}
