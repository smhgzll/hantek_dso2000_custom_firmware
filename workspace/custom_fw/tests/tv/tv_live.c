/* tv_live.c - the TV's job (src/dsomod/tv_job.c) with composite video on a PC:
 * its stream comes from here, as the reader in phoenix (proll.c) writes it
 * into the shared memory, and what it sets over SCPI (V/div) changes the
 * samples as it would on the scope. The emulator has no fast stream, so this
 * is where the live part runs: fields left out when the decoder is slower
 * than the signal, the ring's end, the range by itself, a gap, a recording made and one played.
 *
 *   tv_live CASE OUTDIR     one case, 6 to 20 seconds; exit code 1 on a failure
 *   tv_live list            how many there are, and what */
#include <string.h>
#include <time.h>
#include "../../src/dsomod/cvbs.h"

/* a decoder as slow as a scope's processor: 300 ns a sample at least, or the signal would never come faster than it is decoded */
#define SLOW_NS 300
/* what the job said it does not want is not fetched, the ring has other samples there: these, and none may get to the decoder */
#define POISON 0x00FF00FFu
static int t_poison;
static int slow_run(cv_t *c, const uint8_t *x, int n, uint64_t abs0)
{
    for (int k = 0; k + 8 <= n; k += 32) { uint32_t v[2]; memcpy(v, x + k, 8); t_poison += v[0] == POISON && v[1] == POISON; }
    struct timespec a, b, w;
    clock_gettime(CLOCK_MONOTONIC, &a);
    int r = cv_run(c, x, n, abs0);
    clock_gettime(CLOCK_MONOTONIC, &b);
    int64_t left = (int64_t)n * SLOW_NS - ((b.tv_sec - a.tv_sec) * 1000000000LL + b.tv_nsec - a.tv_nsec);
    if (left > 0) { w.tv_sec = left / 1000000000; w.tv_nsec = left % 1000000000; nanosleep(&w, NULL); }
    return r;
}
#define cv_run slow_run
#include "../../src/dsomod/tv_job.c"
#undef cv_run
#undef T                                 /* (mui.h's short names) */
#undef K
#include "cvgen.h"

/* ------------------------------------------------------- what the job needs around it */
const double MC_VD[MC_NS] = { 2e-3, 5e-3, 10e-3, 20e-3, 50e-3, .1, .2, .5, 1, 2, 5, 10 };
static fb_t t_fb = { .bpp = 16 };
static double t_vd = 1, t_probe = 1;             /* CH1's V/div as phoenix has it (at the probe's tip) */
static int t_bwl = -1, t_cmds;

int scpi_call(const char *cmd, size_t n, char **out, size_t *len, int ms)
{
    (void)n; (void)ms;
    double v;
    if (sscanf(cmd, ":CHANnel1:SCALe %lf", &v) == 1) t_vd = v;
    if (!strncmp(cmd, ":CHANnel1:BWLimit", 17)) t_bwl = strstr(cmd, "ON") != NULL;
    t_cmds++;
    *out = NULL; *len = 0;
    return 0;
}
int ins_ask(const char *c, char *o, size_t n) { (void)c; snprintf(o, n, "0"); return 0; }
double ins_probe(int ch) { (void)ch; return t_probe; }
void ins_pause(long ms) { (void)ms; }
int ins_detach(const char *const a[]) { (void)a; return 0; }
int conf_load(conf_t *c, const char *p) { (void)c; (void)p; return -1; }
int conf_save(const conf_t *c, const char *p, const char *h) { (void)c; (void)p; (void)h; return 0; }
long conf_int(const conf_t *c, const char *k, long d) { (void)c; (void)k; return d; }
void conf_set_int(conf_t *c, const char *k, long v) { (void)c; (void)k; (void)v; }
void settings_lent(int on) { (void)on; }
int toast_post(const char *t) { (void)t; return 0; }
void view_take(unsigned m) { (void)m; }
const char *view_wait(unsigned m, int ms) { (void)m; (void)ms; return NULL; }
int panel_rb_swap(void) { return 0; }
int scpi_available(void) { return 1; }
int file_exists(const char *p) { (void)p; return 0; }
int read_file(const char *p, char *b, size_t n) { (void)p; (void)b; (void)n; return -1; }
fb_t *mui_fb(void) { return &t_fb; }
int mui_open(void) { return 0; }
void mui_close(void) {}
void mui_status(const char *t) { (void)t; }
uint32_t mui_k(int k) { (void)k; return 0; }
void mui_background(int y, int h) { (void)y; (void)h; }
int mui_text(int f, int x, int b, const char *s, uint32_t c) { (void)f; (void)x; (void)b; (void)s; (void)c; return 0; }
void mui_menu(const menu_t *m) { (void)m; }
int mui_list_box(const menu_t *m, int *x, int *y, int *w, int *h) { (void)m; (void)x; (void)y; (void)w; (void)h; return 0; }
void mui_menu_spots(mouse_t *m, const menu_t *q) { (void)m; (void)q; }
void fb_fill(fb_t *f, int x, int y, int w, int h, uint32_t c) { (void)f; (void)x; (void)y; (void)w; (void)h; (void)c; }
void fb_flush(fb_t *f) { (void)f; }
void fb_flush_part(fb_t *f, int x, int y, int w, int h) { (void)f; (void)x; (void)y; (void)w; (void)h; }
void fb_put(fb_t *f, int x, int y, int w, int h, const void *p, int s) { (void)f; (void)x; (void)y; (void)w; (void)h; (void)p; (void)s; }
int mouse_open(mouse_t *m, int x, int y, int w, int h, int f) { (void)m; (void)x; (void)y; (void)w; (void)h; (void)f; return -1; }
void mouse_close(mouse_t *m) { (void)m; }
void mouse_clear(mouse_t *m) { (void)m; }
int mouse_read(mouse_t *m, ptr_ev_t *e, int *i, int *t) { (void)m; (void)e; (void)i; (void)t; return 0; }

/* -------------------------------------------------------------- the signal and the reader */
typedef struct {
    const char *name;
    gen_t g;
    int sharp;
    double volt;                                 /* what 1 V of the signal is at the scope's socket */
    double probe;                                /* as the scope is set */
    double speed;                                /* 1: it comes in real time */
    int gap, rec, hold;                          /* a hole in the stream after 5 s; a recording; Hold */
    int vd;                                      /* the V/div it must find: MC_VD's step */
} live_t;

static float *t_sig;                             /* one round of the signal: a whole number of frames */
static int16_t *t_cod;                           /* ... in 1/16 of a code at V/div t_cvd */
static double t_cvd;
static uint32_t t_n;
static uint64_t t_at;                            /* the next sample of the signal */
static uint32_t t_w;                             /* the ring's bytes written; Sharp: runs */
static int64_t t_us, t_sec;
static int t_lo, t_hi, t_clip, t_off;
static uint64_t t_left;                          /* bytes not fetched */

static void signal_make(const live_t *c, double fs)
{
    double T = c->g.line * c->g.lh / 2 * 8;      /* eight fields: PAL's colours are where they were (nearly) */
    t_n = (uint32_t)lrint(T * fs);
    t_sig = malloc(t_n * sizeof *t_sig);
    double m = 0;
    for (uint32_t i = 0; i < t_n; i++) { double v = g_volt(&c->g, i / fs + 8 * T); t_sig[i] = (float)v; m += v; }
    for (uint32_t i = 0; i < t_n; i++) t_sig[i] -= (float)(m / t_n);           /* (AC coupling) */
}

static uint8_t one(const live_t *c, uint64_t k)
{
    static uint32_t r = 1;
    r = r * 1664525u + 1013904223u;
    if (t_cvd != t_vd / t_probe) {
        t_cvd = t_vd / t_probe;
        if (!t_cod) t_cod = malloc(t_n * sizeof *t_cod);
        for (uint32_t i = 0; i < t_n; i++) { double v = t_sig[i] * c->volt / t_cvd * MC_CODES * 16; t_cod[i] = (int16_t)(v > 4000 ? 4000 : v < -4000 ? -4000 : lrint(v)); }
    }
    int q = ((t_off ? 0 : t_cod[k % t_n]) + (int)(r >> 27) - 16 + 8) >> 4;
    if (q < -128) q = -128;
    if (q > 127) q = 127;
    if (q == -128 || q == 127) t_clip++;
    if (q < t_lo) t_lo = q;
    if (q > t_hi) t_hi = q;
    return (uint8_t)(q + 128);
}

/* what has come since the last call */
static void produce(const live_t *c)
{
    spec_shm_t *s = g_shm;
    spec_dreq_t *q = &s->dreq;
    int64_t t = now_us();
    uint8_t *ring = (uint8_t *)&s->liq[0][0];
    if (!q->seq) return;
    if (s->sq_id != q->seq) {                    /* a new request: from its start */
        s->sq_id = q->seq; s->sq_state = 1; s->sq_w = s->sq_nrun = s->sq_over = s->sq_gap = 0; spec_holes_none(s);
        t_w = 0; t_us = t_sec = t; t_lo = 127; t_hi = -128; t_clip = 0;
    }
    double fs = 250e6 / q->div;
    uint64_t n = (uint64_t)((double)(t - t_us) * 1e-6 * fs * c->speed);
    if (n < 4096) return;
    if (n > (1 << 20)) n = 1 << 20;              /* (the first time, or this program was not let run) */
    n &= ~63ull;
    if (q->run) {                                /* runs: 52 % of the time */
        static uint64_t base, till;
        static uint32_t id;
        if (id != q->seq) { id = q->seq; base = till = 0; }
        till += n;
        uint64_t step = ((uint64_t)(q->run / 0.52)) & ~(uint64_t)(q->unit - 1);
        for (; base + (uint64_t)q->run <= till; base += step) {
            for (int i = 0; i < q->run; i++) ring[((uint64_t)t_w * (uint32_t)q->run + (uint64_t)i) % SPEC_RAW] = one(c, base + (uint64_t)i);
            s->sq_run[t_w % SPEC_RUNS] = (uint32_t)(base / (uint64_t)q->unit);
            __sync_synchronize();
            s->sq_nrun = ++t_w; s->sq_w = t_w * (uint32_t)q->run;
        }
        t_at = base;
    } else {
        const uint32_t P = 27328;                /* (whole pieces, as proll.c's wide_loop() takes them) */
        n -= n % P;
        if (!n) return;
        for (uint64_t o = 0; o < n; o += P) {
            uint32_t b = s->sq_sb, a = s->sq_sa;
            static int late;                     /* (now and then one does not come in time, wherever that is) */
            if (a != b && !(b - a < 4u * SPEC_RAW && t_w - a < b - a && b - t_w >= P)) late++;
            if ((b - a < 4u * SPEC_RAW && t_w - a < b - a && b - t_w >= P) || (a != b && late % 61 == 60)) {
                for (uint32_t i = 0; i < P; i++) ring[(t_w + i) % SPEC_RAW] = (t_w + i) & 1 ? 0 : 255;
                spec_hole(s, t_w, P);
                t_left += P;
            } else for (uint32_t i = 0; i < P; i++) ring[(t_w + i) % SPEC_RAW] = one(c, t_at + i);
            t_w += P; t_at += P;
            __sync_synchronize();
            s->sq_w = t_w;
        }
    }
    t_us += (int64_t)((double)n * 1e6 / fs / c->speed);
    if (t - t_sec > 1000000) { s->sq_lo = t_lo; s->sq_hi = t_hi; s->sq_clip = (int)(t_clip / c->speed); t_lo = 127; t_hi = -128; t_clip = 0; t_sec = t; }
}

static int g_fail;
#define CHECK(c, ...) do { if (!(c)) { printf("  FAIL: "); printf(__VA_ARGS__); printf("\n"); g_fail++; } } while (0)

static void ins_wait(void) { struct timespec w = { 0, 500000 }; nanosleep(&w, NULL); }

static void run_for(const live_t *c, double s)
{
    int64_t end = now_us() + (int64_t)(s * 1e6);
    while (now_us() < end) {
        produce(c);
        if (g_retune) tune();
        if (G.on) take(30);
        measure();
        ins_wait();
    }
}

static int fresh(double s)                       /* % of the rows drawn within the last s seconds of the signal */
{
    int n = 0, f = (int)(s * cv_field_hz(&g_cv));
    for (int y = 0; y < g_cv.rows; y++) n += g_tv.age[y] && (int)(g_cv.field - (g_tv.age[y] - 1)) <= f;
    return g_cv.rows ? n * 100 / g_cv.rows : 0;
}

/* the bars' colours in every row: the share of rows where they are right, % */
static int colours_right(void)
{
    static const int BAR[8][3] = { {191,191,191}, {191,191,0}, {0,191,191}, {0,191,0}, {191,0,191}, {191,0,0}, {0,0,191}, {0,0,0} };
    int n = 0, all = 0;
    for (int y = g_cv.rows / 20; y < g_cv.rows * 9 / 20; y++) {
        int ok = 1;
        for (int k = 0; k < 8; k++) {
            int s[3] = { 0, 0, 0 };
            for (int x = k * TV_W / 8 + 25; x < k * TV_W / 8 + 50; x++) { uint16_t v = g_tv.pix[y][x]; s[0] += (v >> 11) * 255 / 31; s[1] += (v >> 5 & 63) * 255 / 63; s[2] += (v & 31) * 255 / 31; }
            for (int i = 0; i < 3; i++) if (abs(s[i] / 25 - BAR[k][i]) > 45) ok = 0;
        }
        n += ok; all++;
    }
    return all ? n * 100 / all : 0;
}

#define L64   64e-6
#define LNTSC (1 / 15734.2657)
static const live_t C[] = {
    { "PAL, 312 lines, 1 V", { G_PAL, 624, L64, 0, VS_STD, PIC_BARS }, 0, 1, 1, 1, .vd = 6 },
    { "PAL, 625 lines interlaced, 1 V, a gap, then a recording", { G_PAL, 625, L64, 0, VS_STD, PIC_BARS }, 0, 1, 1, 1, .gap = 1, .rec = 1, .vd = 6 },
    { "NTSC, 262 lines, without the 75 ohms (2 V)", { G_NTSC, 524, 228 / (315e6 / 88), 0, VS_STD, PIC_BARS }, 0, 2, 1, 1, .vd = 7 },
    { "NTSC, 525 lines interlaced, 10X probe", { G_NTSC, 525, LNTSC, 0, VS_STD, PIC_BARS }, 0, 0.1, 10, 1, .vd = 3 },
    { "SECAM, 625 lines, Sharp", { G_SECAM, 625, L64, 0, VS_STD, PIC_BARS }, 1, 1, 1, 1, .vd = 6 },
    { "PAL, 312 lines, Sharp, Hold, then no signal", { G_PAL, 624, L64, 0, VS_STD, PIC_BARS }, 1, 1, 1, 1, .hold = 1, .vd = 6 },
};
#define NC ((int)(sizeof C / sizeof *C))

/* the share of rows that look as they did in the picture was, % */
static int rows_same(uint16_t was[][TV_W])
{
    int n = 0;
    for (int y = 0; y < g_cv.rows; y++) {
        long d = 0;
        for (int x = 0; x < TV_W; x++) {
            uint16_t a = was[y][x], b = g_tv.pix[y][x];
            d += abs((a >> 11) - (b >> 11)) + abs((a >> 5 & 63) - (b >> 5 & 63)) / 2 + abs((a & 31) - (b & 31));
        }
        n += d < TV_W * 9;                       /* (a tenth of the way from black to white, all three colours together) */
    }
    return g_cv.rows ? n * 100 / g_cv.rows : 0;
}

/* a recording played round and round whose length is not a whole number of fields: at each round's start the fields
 * stand somewhere else, and the picture must stay where it is */
static int rounds(const char *dir)
{
    static const live_t c = { "a recording played round and round", { G_NTSC, 524, 228 / (315e6 / 88), 0, VS_STD, PIC_BARS }, 0, 1, 1, 1 };
    const double fs = 250e6 / 24;
    static uint8_t b[20480];
    static uint16_t first[TV_H][TV_W];
    signal_make(&c, fs);
    t_vd = 0.2;
    printf("%s\n", c.name);
    for (int k = 0; k < 3; k++) {
        snprintf(P.path, sizeof P.path, "%s/round%d.tvr", dir, k);
        FILE *f = fopen(P.path, "wb");
        if (!f) { printf("  FAIL: %s cannot be written\n", P.path); return 1; }
        double fv = 0;
        int32_t fl = 5;
        uint32_t n = sizeof b, all = (uint32_t)(0.4 * fs) - (uint32_t)k * 60000;
        fwrite("TVR1", 4, 1, f); fwrite(&fs, 8, 1, f); fwrite(&fv, 8, 1, f); fwrite(&fl, 4, 1, f);
        for (uint64_t a = 0; a < all; a += n) {
            if (all - a < n) n = (uint32_t)(all - a) & ~7u;
            if (n < 64) break;
            for (uint32_t i = 0; i < n; i++) b[i] = one(&c, a + i);
            fwrite(&a, 8, 1, f); fwrite(&n, 4, 1, f); fwrite(b, 1, n, f);
        }
        fclose(f);
        tune();
        int low = 100, looks = 0, have = 0;
        double hz = 0;
        int64_t end = now_us() + 20000000;
        while (G.on && P.loops < 3 && now_us() < end) {
            take(5);
            if (!have && g_cv.vlock == 1 && g_cv.field > 12) { have = colours_right() >= 95; hz = cv_field_hz(&g_cv); memcpy(first, g_tv.pix, sizeof first); }
            else if (have) { int r = rows_same(first); if (r < low) low = r; looks++; }
            ins_wait();
        }
        printf("  %.2f fields a round: %u rounds, %d looks, %d %% of the rows as in the first round at the worst\n", all / fs * hz, P.loops, looks, low);
        CHECK(P.loops == 3 && looks > 50 && low >= 95, "the picture moved");
        fclose(P.f); P.f = NULL;
        unlink(P.path);
    }
    printf(g_fail ? "%d FAILED\n" : "ok\n", g_fail);
    return g_fail != 0;
}

int main(int argc, char **argv)
{
    if (argc > 1 && !strcmp(argv[1], "list")) { printf("%d\n", NC + 1); return 0; }
    int k = argc > 1 ? atoi(argv[1]) : 0;
    if (argc < 3 || k < 0 || k > NC) { fprintf(stderr, "usage: tv_live CASE OUTDIR | list\n"); return 2; }
    char b[200], rec[24];
    g_debug = getenv("TV_DEBUG") != NULL;
    g_shm = calloc(1, sizeof *g_shm);
    set_load();
    if (k == NC) return rounds(argv[2]);
    const live_t *c = &C[k];
    choose(A_SRC, 1);
    if (c->sharp) choose(A_MODE, 1);
    t_probe = g_probe[0] = (int)c->probe;
    signal_make(c, 250e6 / (c->sharp ? 12 : 24));

    run_for(c, c->sharp ? 8.5 : 6.5);            /* (Sharp: its bands need up to 3 s for all rows, and that after the picture was found) */
    video_line(b, sizeof b);
    int fr = fresh(c->sharp ? 3 : 1.5), right = colours_right();
    double v = cv_volts(g_cv.st.sync), wh = cv_volts(g_cv.st.white), bu = cv_volts(2 * g_cv.st.burst);
    printf("%s: \"%s\"; %d %% of the rows new, colours right in %d %%, sync %.3f white %.3f burst %.3f V, %.3g V/div, %.1f of %.1f MSa/s decoded, lost %u, gaps %u\n", c->name, b, fr, right, v, wh, bu,
           MC_VD[g_vd], G.pic_s / 1e6, G.smp_s / 1e6, G.lost, g_shm->sq_over);
    CHECK(g_cv.vlock == 1 && g_cv.lh == c->g.lh, "%.1f lines, lock %d", g_cv.lh / 2.0, g_cv.vlock);
    CHECK(g_cv.csys == (c->g.sys == G_PAL ? CV_PAL : c->g.sys == G_NTSC ? CV_NTSC : CV_SECAM), "taken for %s", cv_sys_name(g_cv.csys));
    CHECK(fr >= 95, "only %d %% of the rows were drawn lately", fr);
    CHECK(right >= 95, "the colours are right in %d %% of the rows only", right);
    CHECK(g_vd == c->vd, "V/div %g, not %g", MC_VD[g_vd], MC_VD[c->vd]);
    CHECK(t_bwl == 1, "the 20 MHz limit is not on");
    double one_v = c->volt * c->probe, sy = c->g.sys == G_NTSC ? 0.286 : 0.3;
    CHECK(fabs(v / one_v - sy) < 0.02, "sync %.3f V, not %.3f", v, sy * one_v);
    CHECK(fabs(wh / one_v - 0.7) < 0.05, "white %.3f V, not %.3f", wh, 0.7 * one_v);
    CHECK((strstr(b, "missing?") != NULL) == (one_v > 1.5), "the line at the top: %s", b);
    CHECK(G.smp_s > 1.5 * G.pic_s, "it left nothing out: the test comes too slowly (%.1f of %.1f MSa/s)", G.pic_s / 1e6, G.smp_s / 1e6);
    printf("  %.1f fields/s; %.0f %% of the samples were not fetched\n", G.fields_s, 100.0 * (double)t_left / ((double)t_w + 1));
    CHECK(c->sharp || t_left > t_w / 8, "nothing was left to the reader to leave out");

    if (c->gap) {                                /* the ring overran: 100,000 samples and a bit are missing, and nobody says how many */
        t_at += 100123;
        g_shm->sq_gap = t_w & ~7u;
        g_shm->sq_over++;
        run_for(c, 2);
        printf("  after a gap: lock %d, colours right in %d %%\n", g_cv.vlock, colours_right());
        CHECK(g_cv.vlock == 1 && g_cv.lh == c->g.lh && colours_right() >= 95, "it did not find the picture again");
    }
    if (c->rec) {
        snprintf(rec, sizeof rec, "/tmp/tvl%d.tvr", (int)getpid());
        rec_open(rec);
        run_for(c, 1);
        rec_close("Recorded");
        FILE *f = fopen(rec, "rb");
        char mg[4] = "";
        double fs = 0, fv = 1;
        int32_t fl = 0;
        uint64_t a, last = 0, holes = 0, all = 0;
        uint32_t n;
        if (f) {
            if (fread(mg, 4, 1, f) != 1 || fread(&fs, 8, 1, f) != 1 || fread(&fv, 8, 1, f) != 1 || fread(&fl, 4, 1, f) != 1) fl = -1;
            while (fread(&a, 8, 1, f) == 1 && fread(&n, 4, 1, f) == 1 && !fseek(f, (long)n, SEEK_CUR)) { if (all && a != last) holes++; last = a + n; all += n; }
            fclose(f);
        }
        printf("  a recording: %.1f million samples, flags %d, %d holes\n", (double)all / 1e6, fl, (int)holes);
        CHECK(!memcmp(mg, "TVR1", 4) && fl == 5 && fv == 0 && !holes && all > 7000000, "the recording is not right");
        snprintf(b, sizeof b, "%s/live.tvr", argv[2]);
        if (rename(rec, b)) unlink(rec);
    }
    if (c->hold) {
        choose(A_FREEZE, 1);
        run_for(c, 2.5);
        video_line(b, sizeof b);
        printf("  held: \"%s\"\n", b);
        CHECK(strstr(b, "PAL") && strstr(b, "held"), "the line at the top while it is held");
        choose(A_FREEZE, 0);
        t_off = 1;
        run_for(c, 4.5);
        video_line(b, sizeof b);
        printf("  no signal: \"%s\"\n", b);
        CHECK(strstr(b, "No signal at CH1") != NULL, "the line at the top without a signal");
        t_off = 0;
        run_for(c, 9);                           /* (from 10 mV/div up again, a look every 2 s) */
        printf("  back: %.3g V/div, lock %d, colours right in %d %%\n", MC_VD[g_vd], g_cv.vlock, colours_right());
        CHECK(g_cv.vlock == 1 && g_vd == c->vd && colours_right() >= 95, "it did not come back");
    }
    choose(A_SRC, 0);                            /* and to the antenna: another stream, the other filter */
    run_for(c, 0.3);
    CHECK(!video() && t_bwl == 0 && g_tv.fs > 0 && G.div >= 8, "the antenna did not come back");
    int ant = g_vd;
    choose(A_SRC, 1);                            /* there and back: each begins with its own V/div */
    tune();
    CHECK(video() && t_bwl == 1 && g_vd == 6 && ant < 5, "V/div %g after the antenna's %g", MC_VD[g_vd], MC_VD[ant]);
    CHECK(!t_poison, "%d times samples were decoded that had not been fetched", t_poison);
    printf(g_fail ? "%d FAILED\n" : "ok\n", g_fail);
    return g_fail != 0;
}
