/* cv_host.c - the composite video decoder (src/dsomod/cvbs.c) on made-up
 * signals (cvgen.h), sampled as the scope does it: 250 MHz / div, 8 bits, in
 * one piece without gaps (and then decoded a field at a time, slower than it
 * comes, as the scope's processor is), or in runs with parts left out.
 *
 *   cv_host test                every case below, exit code 1 on a failure
 *   cv_host list                the cases
 *   cv_host pic CASE OUT.ppm    one of them, its frame as a picture
 *   cv_host dump CASE FILE      its samples as a recording ("dsomod tv play FILE")
 *   cv_host replay FILE [OUT.ppm]  a recording ("dsomod tv set record FILE"), decoded as "dsomod tv bench" does */
#include "../../src/dsomod/cvbs.h"
#include "cvgen.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

typedef struct {                         /* (fields left out are 0) */
    const char *name;
    gen_t g;
    int div;                             /* 250 MHz / div */
    double vpp;                          /* codes a volt */
    double noise, dc, ppm, hum;          /* codes; codes; the source's clock off by; volts of 50 Hz under it */
    int run; double share;               /* samples a run, of the time that is read; 0: without gaps */
    double secs;
    int set;                             /* the setting: CV_AUTO .. */
    int sys, bars, steps;                /* what must come out: the system; the most the colours may be off */
    double cover;
    double speed;                        /* without gaps: the decoder takes 1 / speed of the signal's time (0: 0.35) */
    double jit;                          /* how far the edge may move (pixels; 0: 1.5) */
} case_t;

static uint32_t g_rand = 1;
static double urand(void) { g_rand = g_rand * 1664525u + 1013904223u; return (g_rand >> 8) / 16777216.0; }
static double grand(void) { double u = urand() + 1e-12, v = urand(); return sqrt(-2 * log(u)) * cos(2 * M_PI * v); }

static uint16_t g_pix[TV_H][TV_W];
static uint32_t g_age[TV_H];
static uint8_t g_dirty[TV_H];
static cv_t g_cv;
static uint8_t g_x[65536] __attribute__((aligned(8)));
static FILE *g_dump;
static double g_locked;                  /* when the first line was drawn, s */

static void sample(const case_t *c, uint8_t *x, int n, uint64_t p)
{
    double fs = 250e6 / c->div, k = 1 + c->ppm * 1e-6;
    for (int i = 0; i < n; i++) {
        double t = (double)(p + (uint64_t)i) / fs * k, v = g_volt(&c->g, t);
        if (c->hum != 0) v += c->hum * sin(2 * M_PI * 50 * t);
        int q = (int)lrint(110 + c->dc + c->vpp * v + (c->noise > 0 ? c->noise * grand() : 0));
        x[i] = (uint8_t)(q < 0 ? 0 : q > 255 ? 255 : q);
    }
}

static void record(const uint8_t *x, uint32_t n, uint64_t p) { if (g_dump) { fwrite(&p, sizeof p, 1, g_dump); fwrite(&n, sizeof n, 1, g_dump); fwrite(x, 1, n, g_dump); } }

static void run_case(const case_t *c, double *ns)
{
    double fs = 250e6 / c->div;
    g_cv.pix = g_pix; g_cv.age = g_age; g_cv.dirty = g_dirty; g_cv.sys = c->set;
    memset(g_pix, 0, sizeof g_pix); memset(g_age, 0, sizeof g_age);
    cv_init(&g_cv, fs);
    clock_t used = 0;
    double smp = 0;
    g_locked = -1;
    uint64_t p = 64000, end = (uint64_t)(c->secs * fs);
    double speed = c->speed > 0 ? c->speed : 0.35;
    if (g_dump) {                                /* (a recording has everything; what is left out is up to who plays it) */
        int n = c->run ? c->run : 32768;
        while (p < end) { sample(c, g_x, n, p); record(g_x, (uint32_t)n, p); p += (uint64_t)(c->run ? ((uint64_t)(n / c->share * (0.8 + 0.4 * urand())) & ~63ull) : (uint64_t)n); }
        return;
    }
    double now = (double)p;                      /* without gaps: how far the stream is while the decoder works */
    while (p < end) {
        int n = c->run ? c->run : 32768;
        if (!c->run) {
            uint64_t q = cv_next(&g_cv, p, (uint64_t)now);
            if (g_cv.vlock != 1 && now - (double)p > 3 * 32768) q = ((uint64_t)now - 65536) & ~7ull;
            p = q;
            uint64_t e = cv_end(&g_cv, p);
            if (e > p && e - p <= (uint64_t)n) n = (int)(e - p);
            else if (e > p && e - p < (uint64_t)n / 4 * 5) n = (int)((e - p) / 2 + 7) & ~7;
            if ((double)(p + (uint64_t)n) > now) now = (double)(p + (uint64_t)n);
        }
        sample(c, g_x, n, p);
        clock_t t0 = clock();
        int u = cv_run(&g_cv, g_x, n, p);
        used += clock() - t0;
        smp += n;
        if (g_locked < 0 && g_cv.st.drawn) g_locked = (double)p / fs;
        if (c->run) p += (uint64_t)c->run + ((uint64_t)(c->run * (1 / c->share - 1) * (0.8 + 0.4 * urand())) & ~63ull);
        else { p += (uint64_t)u; now += u / speed; }
    }
    if (ns) *ns = (double)used / CLOCKS_PER_SEC * 1e9 / smp;
}

static void rgb_at(int row, int x, int *r, int *g, int *b)
{
    uint16_t v = g_pix[row][x];
    *r = (v >> 11) * 255 / 31; *g = (v >> 5 & 63) * 255 / 63; *b = (v & 31) * 255 / 31;
}

static void ppm(const char *path)
{
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", TV_W, 450);     /* (as the LCD shows it) */
    for (int y = 0; y < 450; y++) for (int x = 0; x < TV_W; x++) {
        int r = 0, g = 0, b = 0;
        if (g_cv.rows) rgb_at(y * g_cv.rows / 450, x, &r, &g, &b);
        fputc(r, f); fputc(g, f); fputc(b, f);
    }
    fclose(f);
}

static int g_fail;
static double g_edge;                    /* that edge's place against where it should be, pixels */
#define CHECK(c, ...) do { if (!(c)) { printf("  FAIL: "); printf(__VA_ARGS__); printf("\n"); g_fail++; } } while (0)
static int cmp_int(const void *a, const void *b) { return *(const int *)a - *(const int *)b; }

/* what bar b should look like, 0 .. 255: the colour is judged by the burst, so half a burst makes it twice as strong */
static int bar_want(const case_t *c, const int *b, int i, int colour, double wh)
{
    double y = 0.299 * b[0] + 0.587 * b[1] + 0.114 * b[2], v = !colour ? y : y + (b[i] - y) / (c->g.burst > 0 ? c->g.burst : 1);
    v *= wh;
    return (int)lrint(v < 0 ? 0 : v > 255 ? 255 : v);
}

/* the bars' and steps' colours where they should be: how far off in 9 rows of 10; the bars' mean colour, the worst; how much the
 * edge between the first two steps moves from row to row (pixels, 9 of 10 within) */
static void judge(const case_t *c, int colour, int *bars, int *steps, int *mean, double *cover, double *jit)
{
    static const int BAR[8][3] = { {191,191,191}, {191,191,0}, {0,191,191}, {0,191,0}, {191,0,191}, {191,0,0}, {0,0,191}, {0,0,0} };
    static int eb[TV_H], es[TV_H], ed[TV_H];
    int rows = g_cv.rows, n = 0, nb = 0, ns = 0, ne = 0;
    long sum[8][3] = { { 0 } };
    *bars = *steps = *mean = 999; *cover = 0; *jit = 99;
    if (!rows) return;
    for (int y = 0; y < rows; y++) n += g_age[y] > 0;
    *cover = (double)n / rows;
    if (c->g.pic != PIC_BARS) return;
    double wh = c->g.white > 1 ? 1 : c->g.white > 0 ? c->g.white : 1;      /* (brighter than white is turned down to it) */
    for (int y = rows / 20; y < rows * 9 / 20; y++) {
        if (!g_age[y]) continue;
        int worst = 0;
        for (int k = 0; k < 8; k++) {
            int s[3] = { 0, 0, 0 }, w[3];
            for (int x = k * TV_W / 8 + TV_W / 32; x < k * TV_W / 8 + 3 * TV_W / 32; x++) { int r, g, b; rgb_at(y, x, &r, &g, &b); s[0] += r; s[1] += g; s[2] += b; }
            for (int i = 0; i < 3; i++) { s[i] /= TV_W / 16; sum[k][i] += s[i]; w[i] = bar_want(c, BAR[k], i, colour, wh); }
            for (int i = 0; i < 3; i++) if (abs(s[i] - w[i]) > worst) worst = abs(s[i] - w[i]);
        }
        eb[nb++] = worst;
    }
    for (int k = 0; k < 8 && nb; k++) {
        if (!k) *mean = 0;
        for (int i = 0; i < 3; i++) {
            int d = abs((int)(sum[k][i] / nb) - bar_want(c, BAR[k], i, colour, wh));
            if (d > *mean) *mean = d;
        }
        if (getenv("CV_BARS")) printf("    bar %d: %3ld %3ld %3ld (want %3d %3d %3d)\n", k, sum[k][0] / nb, sum[k][1] / nb, sum[k][2] / nb, BAR[k][0], BAR[k][1], BAR[k][2]);
    }
    for (int y = rows * 21 / 40; y < rows * 29 / 40; y++) {
        if (!g_age[y]) continue;
        int worst = 0, r, g, b;
        for (int k = 0; k < 6; k++) {
            int s = 0;
            for (int x = k * TV_W / 6 + TV_W / 24; x < k * TV_W / 6 + 3 * TV_W / 24; x++) { rgb_at(y, x, &r, &g, &b); s += g; }
            s /= TV_W / 12;
            int d = abs(s - (int)lrint(k / 5.0 * 255 * wh));
            if (d > worst) worst = d;
        }
        es[ns++] = worst;
        /* the edge from the 5th step to the 6th: where 12 pixels on each side differ most, between two pixels by a parabola */
        const int E = TV_W * 5 / 6;
        long at[41], d[41];
        for (int i = 0; i < 41; i++) { at[i] = 0; for (int j = 0; j < 12; j++) { rgb_at(y, E - 20 + i + j, &r, &g, &b); at[i] += g; rgb_at(y, E - 21 + i - j, &r, &g, &b); at[i] -= g; } }
        int top = 1;
        memcpy(d, at, sizeof d);
        for (int i = 2; i < 40; i++) if (d[i] > d[top]) top = i;
        long q = d[top - 1] - 2 * d[top] + d[top + 1];
        ed[ne++] = (E - 20 + top) * 100 - 50 + (q ? (int)(50 * (d[top - 1] - d[top + 1]) / q) : 0);
    }
    qsort(eb, (size_t)nb, sizeof *eb, cmp_int); qsort(es, (size_t)ns, sizeof *es, cmp_int); qsort(ed, (size_t)ne, sizeof *ed, cmp_int);
    if (nb) *bars = eb[nb * 9 / 10];
    if (ns) *steps = es[ns * 9 / 10];
    if (ne > 10) { *jit = (ed[ne * 19 / 20] - ed[ne / 20]) / 100.0; g_edge = ed[ne / 2] / 100.0 + 0.5 - TV_W * 5 / 6.0; }
}

static void report(const case_t *c, double ns)
{
    int bars, steps, mean, sys = c->sys;
    double cover, jit;
    judge(c, sys != CV_MONO, &bars, &steps, &mean, &cover, &jit);
    const cv_stats_t *s = &g_cv.st;
    double L = c->g.line / (1 + c->ppm * 1e-6), perr = g_cv.P > 0 ? (g_cv.P / g_cv.us * 1e-6 / L - 1) * 1e6 : 999;
    printf("%-44s %5.2f MSa/s: %-5s %5.1f lines, %6.3f Hz, lock %d after %.0f ms, %u of %u lines drawn, %u with colour, vsync %u, sync %.0f burst %.1f white %.0f noise %.1f codes, line %+.1f ppm, "
           "subcarrier %+.0f Hz, rows %.0f %% of %d, bars off by %d (mean %d), steps %d, edge %+.2f +-%.2f px, %.1f ns a sample\n",
           c->name, 250.0 / c->div, cv_sys_name(g_cv.csys), cv_lines(&g_cv), cv_field_hz(&g_cv), g_cv.vlock, g_locked * 1e3, s->drawn, s->lines, s->colour, s->vsync, s->sync, s->burst, s->white, s->noise, perr,
           g_cv.dfsc, cover * 100, g_cv.rows, bars, mean, steps, g_edge, jit / 2, ns);
    CHECK(g_cv.vlock == 1, "no vertical lock");
    CHECK(g_cv.lh == c->g.lh, "%.1f lines a field, not %.1f", g_cv.lh / 2.0, c->g.lh / 2.0);
    CHECK(g_cv.csys == sys, "taken for %s, not %s", cv_sys_name(g_cv.csys), cv_sys_name(sys));
    CHECK(fabs(perr) < 30, "line period off by %.1f ppm", perr);
    CHECK(cover >= (c->cover > 0 ? c->cover : 0.99), "only %.0f %% of the rows", cover * 100);
    if (c->g.pic == PIC_BARS) {
        CHECK(bars <= c->bars && steps <= c->steps, "colours off by %d / %d", bars, steps);
        CHECK(mean <= (c->bars > 60 ? 30 : 16), "the bars' mean colour off by %d", mean);
        CHECK(jit < (c->jit > 0 ? c->jit : 1.5), "the edge moves by %.2f pixels", jit);
        CHECK(fabs(g_edge) < 3, "the edge is %.1f pixels away from its place", g_edge);
    }
}

/* where fields begin and end (cv_next(), cv_end()): from any sample on, to the end of a picture, and from there to the newest
 * field that has begun, a line and a half before its vertical sync; an interlaced one's other half comes next */
static void fields(const case_t *c)
{
    if (g_cv.vlock != 1) return;
    double P = g_cv.P, Tf = P * g_cv.lh / 2;
    int bad = 0;
    for (double t = 0; t < 2 * Tf; t += 997) {
        uint64_t at = (uint64_t)(g_cv.v0 + 10 * Tf + t), e = cv_end(&g_cv, at), q = cv_next(&g_cv, e, e + (uint64_t)(5.3 * Tf)), q1 = cv_next(&g_cv, e, e);
        double a = ((double)q - g_cv.v0) / Tf, b = ((double)q1 - g_cv.v0) / Tf, near = a + 1.5 * P / Tf, k = floor(near + 0.5);
        double in = (double)at - g_cv.v0 - floor(((double)at - g_cv.v0) / Tf) * Tf;
        if (e <= at || (double)(e - at) > Tf + 2 * P) bad |= 1;                                 /* a picture's end is within a field */
        if (fabs(near - k) * Tf > 10) bad |= 2;                                                 /* a field's start */
        if ((double)(q - e) < 3.2 * Tf || (double)(q - e) > 5.3 * Tf) bad |= 4;                 /* the newest one */
        if ((g_cv.lh & 1) && ((int64_t)(k - floor(b + 1.6 * P / Tf + 0.5)) & 1)) bad |= 8;      /* the other half */
        if ((double)(cv_end(&g_cv, q) - q) < Tf - 6 * P) bad |= 16;                             /* all of it is wanted, not a tail */
        if (cv_next(&g_cv, q, q + 5000) != q) bad |= 32;
        if (in > 25 * P && in < 250 * P && cv_next(&g_cv, at, at + (uint64_t)(5 * Tf)) != at) bad |= 64;      /* never out of the midst of a picture */
    }
    CHECK(!bad, "%s: where fields begin and end is wrong (%d)", c->name, bad);
}

static int replay(const char *path, const char *out)
{
    FILE *f = fopen(path, "rb");
    char mg[4];
    double fs = 0, fv;
    int32_t fl = 0;
    if (!f || fread(mg, 4, 1, f) != 1 || memcmp(mg, "TVR1", 4) || fread(&fs, 8, 1, f) != 1 || fread(&fv, 8, 1, f) != 1 || fread(&fl, 4, 1, f) != 1 || !(fl & 4) || !(fs > 1e6 && fs < 50e6)) {
        fprintf(stderr, "%s: not a recording of composite video\n", path);
        return 2;
    }
    static uint8_t b[3 * 32768 + 65536] __attribute__((aligned(8)));
    int n = 0;
    uint64_t at = 0, a;
    uint32_t m;
    g_cv.pix = g_pix; g_cv.age = g_age; g_cv.dirty = g_dirty; g_cv.sys = getenv("CV_SYS") ? atoi(getenv("CV_SYS")) : CV_AUTO; g_cv.swap = getenv("CV_SWAP") != NULL;
    cv_init(&g_cv, fs);
    while (fread(&a, 8, 1, f) == 1 && fread(&m, 4, 1, f) == 1 && m <= 65536) {
        if (a != at + (uint64_t)n) n = 0;
        if (!n) at = a;
        if (fread(b + n, 1, m, f) != m) break;
        if (!(fl & 1)) { cv_run(&g_cv, b, (int)m, a); n = 0; at = 0; continue; }
        n += (int)m;
        int o = 0;
        while (n - o >= 32768) o += cv_run(&g_cv, b + o, 32768, at + (uint64_t)o);
        memmove(b, b + o, (size_t)(n - o));
        n -= o; at += (uint64_t)o;
    }
    fclose(f);
    uint32_t sum = 2166136261u;
    for (int y = 0; y < g_cv.rows; y++) for (int x = 0; x < TV_W; x++) sum = (sum ^ g_pix[y][x]) * 16777619u;
    const cv_stats_t *s = &g_cv.st;
    printf("%.2f MSa/s, %s, %.1f lines, %.3f Hz, %.1f Hz, lock %d, %u lines, %u drawn, %u with colour, vsync %u, lost %u of %u, sync %.1f white %.1f burst %.1f noise %.1f codes, frame %08x\n",
           fs / 1e6, cv_sys_name(g_cv.csys), cv_lines(&g_cv), cv_field_hz(&g_cv), cv_line_hz(&g_cv), g_cv.vlock, s->lines, s->drawn, s->colour, s->vsync, s->lost, s->runs, s->sync, s->white, s->burst, s->noise, sum);
    if (out) ppm(out);
    return 0;
}

#define L64   64e-6
#define LNTSC (1 / 15734.2657)
static const case_t C[] = {
    { "PAL, interlaced, a station's timing", { G_PAL, 625, L64, 0, VS_STD, PIC_BARS }, 24, 140, 0.7, .secs = 1, .sys = CV_PAL, .bars = 26, .steps = 12 },
    { "PAL, 312 lines (most home computers)", { G_PAL, 624, L64, 0, VS_STD, PIC_BARS }, 24, 140, 0.7, .secs = 1, .sys = CV_PAL, .bars = 26, .steps = 12 },
    { "PAL, 312 lines of 63.94 us, letters", { G_PAL, 624, 63 / 985248.0, 0, VS_STD, PIC_TEXT }, 24, 140, 0.7, .secs = 1, .sys = CV_PAL },
    { "PAL, 312 lines, long vertical sync", { G_PAL, 624, L64, 0, VS_LONG, PIC_BARS }, 24, 140, 0.7, .secs = 1, .sys = CV_PAL, .bars = 26, .steps = 12 },
    { "PAL, 311 lines of 64.28 us, long sync", { G_PAL, 622, 228 / 3546900.0, 0, VS_LONG, PIC_BARS }, 24, 140, 0.7, .secs = 1, .sys = CV_PAL, .bars = 26, .steps = 12 },
    { "NTSC, interlaced", { G_NTSC, 525, LNTSC, 0, VS_STD, PIC_BARS }, 24, 140, 0.7, .secs = 1, .sys = CV_NTSC, .bars = 30, .steps = 12 },
    { "NTSC, 262 lines", { G_NTSC, 524, 228 / (315e6 / 88), 0, VS_STD, PIC_BARS }, 24, 140, 0.7, .secs = 1, .sys = CV_NTSC, .bars = 30, .steps = 12 },
    { "NTSC, 262 lines, syncs turned round", { G_NTSC, 524, 228 / (315e6 / 88), 0, VS_XOR, PIC_TEXT }, 24, 140, 0.7, .secs = 1, .sys = CV_NTSC },
    { "NTSC, 263 lines", { G_NTSC, 526, 65 / 1022727.0, 0, VS_STD, PIC_BARS }, 24, 140, 0.7, .secs = 1, .sys = CV_NTSC, .bars = 30, .steps = 12 },
    { "SECAM, interlaced", { G_SECAM, 625, L64, 0, VS_STD, PIC_BARS }, 24, 140, 0.7, .secs = 1, .sys = CV_SECAM, .bars = 40, .steps = 12 },
    { "SECAM, 312 lines", { G_SECAM, 624, L64, 0, VS_STD, PIC_BARS }, 24, 140, 0.7, .secs = 1, .sys = CV_SECAM, .bars = 40, .steps = 12 },
    { "PAL 60 (525 lines, 4.43 MHz)", { G_PAL, 525, LNTSC, 0, VS_STD, PIC_BARS }, 24, 140, 0.7, .secs = 1, .sys = CV_PAL, .bars = 30, .steps = 12 },
    { "PAL M (525 lines, 3.58 MHz)", { G_PAL, 525, LNTSC, 3575611.49, VS_STD, PIC_BARS }, 24, 140, 0.7, .secs = 1, .sys = CV_PAL, .bars = 34, .steps = 12 },
    { "PAL N (625 lines, 3.58 MHz)", { G_PAL, 625, L64, 3582056.25, VS_STD, PIC_BARS }, 24, 140, 0.7, .secs = 1, .sys = CV_PAL, .bars = 34, .steps = 12 },
    { "black and white, 312 lines", { G_MONO, 624, L64, 0, VS_STD, PIC_BARS }, 24, 140, 0.7, .secs = 1, .sys = CV_MONO, .bars = 12, .steps = 12 },
    { "PAL set to black and white", { G_PAL, 624, L64, 0, VS_STD, PIC_BARS }, 24, 140, 0.7, .secs = 1, .set = CV_MONO, .sys = CV_MONO, .bars = 14, .steps = 12 },
    { "a black picture", { G_PAL, 624, L64, 0, VS_STD, PIC_BLACK }, 24, 140, 0.7, .secs = 1, .sys = CV_PAL },
    { "a white picture", { G_PAL, 624, L64, 0, VS_STD, PIC_WHITE }, 24, 140, 0.7, .secs = 1, .sys = CV_PAL },
    { "small (40 codes a volt)", { G_PAL, 624, L64, 0, VS_STD, PIC_BARS }, 24, 40, 0.5, .secs = 1, .sys = CV_PAL, .bars = 40, .steps = 16 },
    { "noisy", { G_PAL, 625, L64, 0, VS_STD, PIC_BARS }, 24, 120, 5, .secs = 1, .sys = CV_PAL, .bars = 45, .steps = 16, .jit = 4 },          /* (the noise in the picture moves the place that is measured, too) */
    { "white 40 % too bright", { G_PAL, 624, L64, 0, VS_STD, PIC_BARS, .white = 1.4 }, 24, 100, 0.7, .secs = 1.5, .sys = CV_PAL, .bars = 50, .steps = 16 },
    { "burst half as high", { G_NTSC, 524, 228 / (315e6 / 88), 0, VS_STD, PIC_BARS, .burst = 0.5 }, 24, 140, 0.7, .secs = 1, .sys = CV_NTSC, .bars = 40, .steps = 12 },
    { "clocks 100 ppm apart", { G_PAL, 624, L64, 0, VS_STD, PIC_BARS }, 24, 140, 0.7, .ppm = 100, .secs = 1, .sys = CV_PAL, .bars = 30, .steps = 12 },
    { "50 Hz hum, 0.2 V", { G_PAL, 625, L64, 0, VS_STD, PIC_BARS }, 24, 120, 0.7, .hum = 0.2, .secs = 1, .sys = CV_PAL, .bars = 34, .steps = 20 },
    { "decoder as fast as the signal", { G_PAL, 625, L64, 0, VS_STD, PIC_BARS }, 24, 140, 0.7, .secs = 0.6, .sys = CV_PAL, .bars = 26, .steps = 12, .speed = 1.5 },
    { "sharp: PAL, 312 lines, in runs", { G_PAL, 624, L64, 0, VS_STD, PIC_BARS }, 12, 140, 0.7, .run = 20480, .share = 0.4, .secs = 1.5, .sys = CV_PAL, .bars = 26, .steps = 12, .cover = 0.97 },
    { "sharp: NTSC, interlaced, in runs", { G_NTSC, 525, LNTSC, 0, VS_STD, PIC_BARS }, 12, 140, 0.7, .run = 20480, .share = 0.4, .secs = 2, .sys = CV_NTSC, .bars = 30, .steps = 12, .cover = 0.95 },
    { "sharp: SECAM, interlaced, in runs", { G_SECAM, 625, L64, 0, VS_STD, PIC_BARS }, 12, 140, 0.7, .run = 20480, .share = 0.4, .secs = 2, .sys = CV_SECAM, .bars = 40, .steps = 12, .cover = 0.95 },
};
#define NC ((int)(sizeof C / sizeof *C))

int main(int argc, char **argv)
{
    double ns = 0;
    if (argc >= 3 && !strcmp(argv[1], "replay")) return replay(argv[2], argc > 3 ? argv[3] : NULL);
    int i = argc > 2 ? atoi(argv[2]) : 0;
    if (i < 0 || i >= NC) i = 0;
    if (argc >= 2 && !strcmp(argv[1], "list")) { for (int k = 0; k < NC; k++) printf("%2d  %s\n", k, C[k].name); return 0; }
    if (argc >= 4 && !strcmp(argv[1], "dump")) {
        case_t c = C[i];
        if (argc > 4) c.secs = atof(argv[4]);
        if (!(g_dump = fopen(argv[3], "wb"))) { perror(argv[3]); return 2; }
        double fs = 250e6 / c.div, fv = 0;
        int32_t fl = (c.run ? 0 : 1) | 4;        /* 4: composite video (tv.h, "recordings") */
        fwrite("TVR1", 4, 1, g_dump); fwrite(&fs, sizeof fs, 1, g_dump); fwrite(&fv, sizeof fv, 1, g_dump); fwrite(&fl, sizeof fl, 1, g_dump);
        run_case(&c, NULL);
        return fclose(g_dump) != 0;
    }
    if (argc >= 4 && !strcmp(argv[1], "pic")) { run_case(&C[i], &ns); report(&C[i], ns); ppm(argv[3]); return 0; }
    if (argc < 2 || strcmp(argv[1], "test")) { fprintf(stderr, "usage: cv_host test [CASE] | list | pic CASE OUT.ppm | dump CASE FILE [SECONDS] | replay FILE [OUT.ppm]\n"); return 2; }
    for (int k = argc > 2 ? i : 0; k < (argc > 2 ? i + 1 : NC); k++) {
        run_case(&C[k], &ns);
        report(&C[k], ns);
        fields(&C[k]);
        if (getenv("TV_PPMDIR")) { char b[512]; snprintf(b, sizeof b, "%s/video%02d.ppm", getenv("TV_PPMDIR"), k); ppm(b); }
    }
    printf(g_fail ? "%d FAILED\n" : "all checks passed\n", g_fail);
    return g_fail != 0;
}
