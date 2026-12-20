/* spec_job.c - the "dsomod spectrum" job (docs/SPECTRUM_ARCHITECTURE.md).
 *
 * One process, started by Math > Spectrum, ended by Spectrum Off:
 *  - makes the shared memory (spec_shm.h) and asks nograb.so (pspec.c) for
 *    phoenix's frames, the picture and the remapped keys;
 *  - asks phoenix (SCPI, every 2 s and after a change) for what the samples
 *    mean: time base, sample rate, V/div, probe, run state;
 *  - for each new acquisition: the spectrum of the channel(s) (spec_dsp.c),
 *    the calibration profile, the detector to the display points, VBW,
 *    the traces, markers, measurements, limit test, waterfall and density;
 *  - draws the screen (spec_ui.c) into the shared picture;
 *  - reads the front panel keys pspec.c took and the menu's actions
 *    (SPEC_CMD), and writes its results (SPEC_LAST, SPEC_TRACE) for the
 *    CLI, the SCPI commands and the web page;
 *  - puts back what it changed in phoenix (time base) when it ends.
 * Nothing here runs on phoenix's threads; phoenix keeps acquiring.
 */
#include "spec.h"
#include "ddc.h"
#include "mouse.h"
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static volatile sig_atomic_t g_term, g_kick;
static void on_term(int s) { (void)s; g_term = 1; }
static void on_kick(int s) { (void)s; g_kick = 1; }

static spec_shm_t *g_shm;
static spec_set_t S;
static spec_acq_t A;
static spec_chan_t C[2];
static spec_view_t V;
static spec_cal_t g_cal;
static int g_cal_ok;
static spd_t g_plan;
static int g_plan_n, g_plan_seg, g_plan_win, g_bins_cap;
static sw_interp_t g_ip;                /* the plan's window */
static double g_plan_param;
/* records from the FPGA's memory (pdeep.c): a band of one, its own spectrum */
static spd_t g_zplan;
static int g_zplan_win = -1;
static sw_interp_t g_zip;
static const spec_deep_t *g_rec;        /* the record worked on, in the shared memory; NULL: phoenix's samples */
static int g_zoom;                      /* the spectrum is a band of it (the job's samples g_x: its end) */
static struct {                         /* with a band: the rest of the spectrum, from those samples */
    spd_t plan;
    sw_interp_t ip;
    int win, ok, nbins;
    float *P;
    spd_info_t info;
    spm_t m;                            /* the last one, of channel c, made at us */
    int c;
    int64_t us;
    double fs, vpc;
} g_wide = { .win = -1 };
/* the signal: the fundamental of what is at the input, wherever the view is */
static struct { int ch, hits; double f, u, v2, top; int64_t us; uint32_t at; } g_sig;       /* u: how well f is known; top: the highest
                                                                             * peak there is, V^2 */
static double g_mk_sig;                /* where Auto put the marker: on the signal */
static uint32_t g_cnt[2], g_cnt_was[2];
static int g_cnt_same[2];               /* the FPGA's counters (Hz), and how often they said the same */
static spec_tg_t g_tg;
static semi_env_t g_semi;
static int g_semi_ok, g_emi_rr;
static int64_t g_vsa_us;
static uint32_t g_frame_r;
static int16_t *g_x[2];                 /* the samples analysed (int16, sample units) */
static int g_xn, g_xcap;
static int g_frozen, g_single;
static double g_saved_tdiv;             /* phoenix's time base when the job started */
static int g_tdiv_changed;
static int g_saved_depth, g_depth_changed;   /* and its memory depth */
static int g_replan;                    /* ask for a record again */
static int g_faster;                    /* a wider range was asked for: auto_acq() */
static int64_t g_last_spec_us, g_meta_us;
static double g_upd_dt = 0.1;           /* seconds between spectra (measured) */
static uint32_t g_spectra;
static float g_vbw[2][SPEC_NPTS];
static int g_vbw_ok[2];
static int g_tr_count[SPEC_TRACES];
static char g_toast[96];
static double g_baseline_imd3 = NAN;    /* analyzer baseline (dBc), "do baseline" */
static double g_spurs[64];
static int g_nspurs;
static double g_lim_f[128], g_lim_hi[128], g_lim_lo[128];
static int g_nlim;
static struct { double f, v2; int on; } g_fixed[SPEC_MARKERS];

static int64_t now_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}

static void nap_ms(long ms)
{
    struct timespec t = { ms / 1000, (ms % 1000) * 1000000L };
    nanosleep(&t, NULL);
}

static void toast(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void toast(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_toast, sizeof g_toast, fmt, ap);
    va_end(ap);
    toast_post(g_toast);
}

/* ------------------------------------------------------------- SCPI */
static int ask(const char *cmd, char *out, size_t n)
{
    char *a = NULL;
    size_t len = 0;
    out[0] = 0;
    int rc = scpi_call(cmd, strlen(cmd), &a, &len, 3000);
    if (rc) { free(a); return rc; }
    while (len && (a[len - 1] == '\n' || a[len - 1] == '\r' || a[len - 1] == ' ')) len--;
    if (len >= n) len = n - 1;
    if (a) memcpy(out, a, len);
    out[len] = 0;
    free(a);
    return len ? 0 : SCPI_FAIL;
}

static double askd(const char *cmd, double def)
{
    char b[48];
    if (ask(cmd, b, sizeof b)) return def;
    char *e;
    double d = strtod(b, &e);
    return e == b ? def : d;
}

static int setf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static int setf(const char *fmt, ...)
{
    char cmd[128];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(cmd, sizeof cmd, fmt, ap);
    va_end(ap);
    char *a = NULL;
    size_t len = 0;
    int rc = scpi_call(cmd, strlen(cmd), &a, &len, 3000);
    free(a);
    return rc;
}

/* ------------------------------------------------------------- the model */
static void model_detect(void)
{
    char m[32] = "";
    if (sysinf_get("Model", m, sizeof m)) m[0] = 0;
    snprintf(A.model, sizeof A.model, "%s", m[0] ? m : "unknown");
    /* DSO2C10 / 2D10: 100 MHz, DSO2C15 / 2D15: 150 MHz (Hantek's data) */
    A.bw_nominal = strstr(m, "15") ? 150e6 : strstr(m, "10") ? 100e6 : 0;
    A.has_gen = strstr(m, "2D") != NULL;
}

/* ------------------------------------------------------------- shm */
static spec_shm_t *shm_make(void)
{
    int fd = open(SPEC_SHM, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (fd < 0) return NULL;
    struct stat st;
    if (fstat(fd, &st) || st.st_size != (off_t)sizeof(spec_shm_t)) {
        if (ftruncate(fd, 0) || ftruncate(fd, sizeof(spec_shm_t))) { close(fd); return NULL; }
    }
    void *p = mmap(NULL, sizeof(spec_shm_t), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (p == MAP_FAILED) return NULL;
    spec_shm_t *s = p;
    s->alive_us = now_us();
    s->on = 0; s->keys_on = 0; s->img_ready = -1;
    s->keymask[0] = s->keymask[1] = 0;
    s->key_r = s->key_w;
    s->size = sizeof(spec_shm_t);
    s->version = SPEC_VERSION;
    __sync_synchronize();
    s->magic = SPEC_MAGIC;
    return s;
}

/* the keys the spectrum mode takes from phoenix (spec_shm.h numbering):
 * knobs but V0 (multi), their presses but V0's, and Auto */
static void keys_take(int on)
{
    uint32_t m0 = 0, m1 = 0;
    if (on) {
        int codes[] = { 19, 29, 30, 31, 32, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 47, 48, 49, 50, 51, 52 };
        for (unsigned i = 0; i < sizeof codes / sizeof *codes; i++) {
            int c = codes[i];
            if (c < 32) m0 |= 1u << c; else m1 |= 1u << (c - 32);
        }
    }
    g_shm->keymask[0] = m0;
    g_shm->keymask[1] = m1;
    g_shm->keys_on = on;
}

/* ------------------------------------------------------------- meta */
static void meta_refresh(void)
{
    A.tdiv = askd(":TIMebase:SCALe?", A.tdiv > 0 ? A.tdiv : 1e-3);
    A.fs_acq = askd(":ACQuire:SRATe?", 0);
    char b[32];
    for (int c = 0; c < 2; c++) {
        char q[32];
        snprintf(q, sizeof q, ":CHANnel%d:SCALe?", c + 1);
        A.vdiv[c] = askd(q, A.vdiv[c] > 0 ? A.vdiv[c] : 1);
        snprintf(q, sizeof q, ":CHANnel%d:PROBe?", c + 1);
        A.probe[c] = askd(q, 1);
        snprintf(q, sizeof q, ":CHANnel%d:DISPlay?", c + 1);
        if (!ask(q, b, sizeof b)) A.on[c] = b[0] == '1' || !strncasecmp(b, "ON", 2);
    }
    if (!ask(":RUNning?", b, sizeof b)) A.running = !strncasecmp(b, "RUN", 3) || !strncasecmp(b, "ON", 2) || b[0] == '1';
    A.depth = (int)askd(":ACQuire:POINts?", A.depth);
    g_meta_us = now_us();
}

/* the same, one question at a time: all nine in a row stopped the picture
 * for the better part of a second, every two seconds */
static void meta_step(void)
{
    static unsigned k;
    char q[32], b[32];
    int c = k & 1;
    switch (k++ % 11) {
    case 0: A.tdiv = askd(":TIMebase:SCALe?", A.tdiv > 0 ? A.tdiv : 1e-3); break;
    case 1: A.fs_acq = askd(":ACQuire:SRATe?", A.fs_acq); break;
    case 2: case 3:
        snprintf(q, sizeof q, ":CHANnel%d:SCALe?", c + 1);
        A.vdiv[c] = askd(q, A.vdiv[c] > 0 ? A.vdiv[c] : 1);
        break;
    case 4: case 5:
        snprintf(q, sizeof q, ":CHANnel%d:PROBe?", c + 1);
        A.probe[c] = askd(q, A.probe[c] > 0 ? A.probe[c] : 1);
        break;
    case 6: case 7:
        snprintf(q, sizeof q, ":CHANnel%d:DISPlay?", c + 1);
        if (!ask(q, b, sizeof b)) A.on[c] = b[0] == '1' || !strncasecmp(b, "ON", 2);
        break;
    case 8: A.depth = (int)askd(":ACQuire:POINts?", A.depth); break;
    default:
        if (!ask(":RUNning?", b, sizeof b)) A.running = !strncasecmp(b, "RUN", 3) || !strncasecmp(b, "ON", 2) || b[0] == '1';
    }
    g_meta_us = now_us();
}

/* ------------------------------------------------------------- sources */
static int ensure_x(int n)
{
    if (n <= g_xcap) return 0;
    for (int c = 0; c < 2; c++) {
        int16_t *p = realloc(g_x[c], (size_t)n * sizeof *p);
        if (!p) return -1;
        g_x[c] = p;
    }
    g_xcap = n;
    return 0;
}

static spec_frame_t g_fr;

/* the newest frame pspec.c tapped; 1 if there is a new one */
static int take_frame(void)
{
    uint32_t w = g_shm->frame_w;
    if (w == g_frame_r) return 0;
    uint32_t idx = w - 1;
    A.missed = idx - g_frame_r;
    spec_frame_t *f = &g_shm->fr[idx % SPEC_FRAMES];
    for (int tries = 0; tries < 4; tries++) {
        uint32_t s1 = f->seq;
        if (s1 & 1) { nap_ms(1); continue; }
        __sync_synchronize();
        size_t head = offsetof(spec_frame_t, x);
        memcpy(&g_fr, f, head);
        for (int c = 0; c < 2; c++) {
            int n = g_fr.n[c] > SPEC_MAXPTS ? SPEC_MAXPTS : g_fr.n[c] < 0 ? 0 : g_fr.n[c];
            memcpy(g_fr.x[c], f->x[c], (size_t)n * 2);
        }
        __sync_synchronize();
        if (f->seq == s1) { g_frame_r = w; return 1; }
    }
    g_frame_r = w;
    return 0;
}

/* the ADC's range in sample units: a dot outside it is a clipped sample.
 * The dots are ADC codes around the screen's centre (25 a division,
 * SPEC_CODES_DIV), so the converter's -128..127 is the screen and a bit */
static void clip_check(int c, const int16_t *x, int n, int lo, int hi)
{
    int k = 0;
    for (int i = 0; i < n; i++) k += x[i] <= lo || x[i] >= hi;
    A.clipped[c] = k;
}

/* the part of the time the FFT sees: in scan and roll the records overlap,
 * so it cannot pass 1 */
static double duty_of(double rec_s, double frame_ms)
{
    double d = frame_ms > 0 ? rec_s / (frame_ms / 1000) : 0;
    return d > 1 ? 1 : d;
}

/* the time between captures, smoothed; skipped: captures not seen in between */
static void frame_time(int64_t t, uint32_t skipped)
{
    if (A.t_us) {
        double dt = (t - A.t_us) / 1e3 / (skipped + 1);
        if (dt > 0 && dt < 10000) A.frame_ms = A.frame_ms > 0 && dt < 4 * A.frame_ms && dt > A.frame_ms / 4
                                             ? A.frame_ms * 0.8 + dt * 0.2 : dt;
    }
    A.t_us = t;
}

/* fills g_x from the live tap; 1 = new data */
static int src_live(void)
{
    if (!take_frame()) return 0;
    int n = 0;
    for (int c = 0; c < 2; c++) {
        /* at fast time bases phoenix fills only what the screen shows (200
         * ns/div: 1570 of 4064 samples); the rest is 0 and no signal */
        int m = g_fr.n[c] > SPEC_MAXPTS ? SPEC_MAXPTS : g_fr.n[c], lim = (int)ceil(g_fr.start[c] + g_fr.span[c]);
        if (lim >= 64) while (m > lim && !g_fr.x[c][m - 1]) m--;
        if (m > n) n = m;
    }
    for (int c = 0; c < 2; c++) if (g_fr.n[c] > n) g_fr.n[c] = n;
    if (n < 64 || ensure_x(n)) return 0;
    g_rec = NULL; g_zoom = 0;
    A.decim = 1; A.read_ms = 0;
    frame_time(g_fr.t_us, A.missed);
    /* the scales phoenix had when it drew this; the rest again when they moved */
    static int64_t tb, vd[2];
    if (g_fr.tb_ps > 0 && (g_fr.tb_ps != tb || g_fr.vdiv[0] != vd[0] || g_fr.vdiv[1] != vd[1])) {
        if (tb) meta_refresh();
        tb = g_fr.tb_ps; vd[0] = g_fr.vdiv[0]; vd[1] = g_fr.vdiv[1];
    }
    if (g_fr.tb_ps > 0) A.tdiv = g_fr.tb_ps * 1e-12;
    for (int c = 0; c < 2; c++)
        if (g_fr.vdiv[c] > 0) A.vdiv[c] = g_fr.vdiv[c] * 1e-6 * (A.probe[c] > 0 ? A.probe[c] : 1);
    A.frame = g_fr.frame;
    A.n = n;
    for (int c = 0; c < 2; c++) {
        int m = g_fr.n[c];
        C[c].on = m >= 64;
        if (!C[c].on) continue;
        memcpy(g_x[c], g_fr.x[c], (size_t)m * 2);
        for (int i = m; i < n; i++) g_x[c][i] = 0;
        /* ys: pixels a dot; 50 pixels a division */
        double ys = g_fr.ys[c] > 0 ? g_fr.ys[c] : 2.0;
        A.vpc[c] = A.vdiv[c] * ys / 50.0;
        /* the converter's range: 25 codes a division, codes -128..127 */
        double codes_per_dot = ys / 2.0;
        int lim = (int)floor(127.0 / codes_per_dot);
        clip_check(c, g_x[c], m, -lim - 1, lim);
    }
    /* samples across the dot space (50 pixels a division): the sample rate */
    int cs = C[0].on ? 0 : 1;
    double span = g_fr.span[cs];
    double divs = g_fr.x1[cs] > g_fr.x0[cs] ? (g_fr.x1[cs] - g_fr.x0[cs] + 1) / SPEC_PX_DIV : SPEC_DIVS_H;
    A.fs = span > 0 && A.tdiv > 0 ? span / (divs * A.tdiv) : 0;
    /* the screen's samples at phoenix's own rate (within 5 %): take that
     * rate exactly; fewer: a compressed screen record */
    if (A.fs_acq > 0 && A.fs > 0 && fabs(A.fs / A.fs_acq - 1) < 0.05) A.fs = A.fs_acq;
    A.decimated = A.fs_acq > 0 && A.fs > 0 && A.fs < A.fs_acq * 0.9;
    A.interp = A.fs_acq > 0 && A.fs > A.fs_acq * 1.1;
    A.ok = A.fs > 0;
    A.rec_s = A.fs > 0 ? n / A.fs : 0;
    A.duty = duty_of(A.rec_s, A.frame_ms);
    g_xn = n;
    return A.ok;
}

/* ------------------------------------------------------------- long records */
static double f_top(void);
static double f_reach(void);
static int two_channels(void);
static double enbw_of(int win);

/* the spectrum comes from the FPGA's memory (pdeep.c): as much of the record
 * as the span wants, so that a closer look shows more */
static int deep_on(void)
{
    return S.detail && S.src == SRC_LIVE && S.app == APP_SPEC && g_shm && g_shm->deep_ok;
}

/* and the scope's settings follow the span: what is shown is what was asked
 * for, not what the present sample rate reaches. So a signal the scope's
 * bandwidth holds is never an alias, whatever the time base was */
static int deep_free(void)
{
    return deep_on() && S.autoacq && A.running;
}
static double g_want_lo, g_want_hi;                            /* the range the record was asked for */
static int64_t g_change_us;                                    /* the scope's settings were changed for it then */

static struct { int depth, nch; double tdiv, fs; } g_rate;      /* of the last record */

/* a record of more samples than this takes a while to read: the first answer
 * to a new view comes from the newest part of it, the whole of it follows */
#define QUICK_N 400000
static struct { spd_rec_t r; int chans; uint32_t after; } g_whole;

static void deep_post(const spd_rec_t *r, int chans)
{
    spec_dreq_t *q = &g_shm->dreq;
    uint32_t id = q->seq & ~1u;
    q->seq = id | 1;
    __sync_synchronize();
    q->chans = chans;
    q->n = r->n; q->m = r->m; q->d2 = r->d2; q->step = r->step; q->fs = r->m > 1 ? r->fs : 0;
    __sync_synchronize();
    id += 2;
    q->seq = id ? id : 2;
}

static void deep_ask(const spd_rec_t *r, int chans)
{
    g_whole.after = 0;
    if (r->m * r->d2 > 1 && r->n > 3 * QUICK_N / 2) {
        spd_rec_t q = *r;
        q.n = QUICK_N;
        deep_post(&q, chans);
        g_whole.r = *r; g_whole.chans = chans; g_whole.after = g_shm->dreq.seq;
    } else deep_post(r, chans);
}

/* phoenix's memory depth and time base for a record */
static void deep_set(int depth, double tdiv)
{
    if (depth && depth != A.depth) {
        if (!g_depth_changed) { g_saved_depth = A.depth; g_depth_changed = 1; }
        if (!g_tdiv_changed) { g_saved_tdiv = A.tdiv; g_tdiv_changed = 1; }   /* (the depth moves it) */
        setf(":ACQuire:POINts %d", depth);
        A.depth = depth;
        A.tdiv = 0;
    }
    if (fabs(tdiv / (A.tdiv > 0 ? A.tdiv : 1) - 1) > 0.01) {
        if (!g_tdiv_changed) { g_saved_tdiv = A.tdiv; g_tdiv_changed = 1; }
        setf(":TIMebase:SCALe %g", tdiv);
        A.tdiv = tdiv;
    }
    g_meta_us = g_change_us = now_us();
}

/* what the depth and the time base were before */
static void deep_put_back(void)
{
    if (g_depth_changed && g_saved_depth > 0) { setf(":ACQuire:POINts %d", g_saved_depth); A.depth = g_saved_depth; }
    if (g_tdiv_changed && g_saved_tdiv > 0) { setf(":TIMebase:SCALe %g", g_saved_tdiv); A.tdiv = g_saved_tdiv; }
    g_depth_changed = g_tdiv_changed = 0;
}

/* Which record the view wants, and how much of it. Called all the time; works
 * only when something it depends on has changed. The band is asked for at once
 * from the records there are; the scope's settings follow when the knob has
 * been still for a moment. */
static void deep_want(void)
{
    static spd_want_t was;
    static int was_chans;
    static int64_t moved;
    static int settled = 1;
    if (!deep_on()) { was.f_hi = 0; return; }
    double top = deep_free() ? f_reach() : f_top(), span = S.span, fa = S.center - span / 2, fb = S.center + span / 2;
    if (fa < 0) fa = 0;
    if (fb > top) fb = top;
    if (fb <= fa) { fa = 0; fb = top; }
    spd_want_t w;
    memset(&w, 0, sizeof w);                             /* (compared as a whole) */
    w.f_lo = g_want_lo = fa; w.f_hi = g_want_hi = fb;
    w.nch = two_channels() ? 2 : 1;
    w.depth = A.depth; w.tdiv = A.tdiv;
    /* the rate the last record really had, should it not be the usual one; a
     * stopped scope keeps its record whatever is set since */
    if (g_rate.fs > 0 && (!A.running || (g_rate.depth == A.depth && g_rate.nch == w.nch && fabs(g_rate.tdiv / A.tdiv - 1) < 0.01))) {
        w.depth = g_rate.depth;
        if (fabs(spd_rate(w.depth, w.tdiv, w.nch) / g_rate.fs - 1) > 0.001) w.tdiv = w.depth / (16 * g_rate.fs);
    }
    int chans = S.mode == SM_BOTH ? 3 : S.mode == SM_CH2 ? 2 : 1;
    w.nread = chans == 3 && w.nch == 2 ? 2 : 1;
    w.fixed = !S.autoacq || !A.running;
    /* 300 resolution bandwidths across the span (Fast half, High Res twice as
     * many), or the RBW that was set; a span holds 700 of them at most: the
     * graph has no more points */
    double enbw = enbw_of(S.win), bins = S.profile == PR_FAST ? 150 : S.profile == PR_HIRES ? 600 : 300;
    if (S.rbw > 0) bins = (fb - fa) / S.rbw;
    if (bins > 700) bins = 700;
    if (bins < 10) bins = 10;
    w.t = enbw * bins / (fb - fa);
    if (w.t > 0.8) w.t = 0.8;
    int64_t t = now_us();
    if (g_replan || chans != was_chans || memcmp(&w, &was, sizeof w)) {
        if (w.f_lo != was.f_lo || w.f_hi != was.f_hi || w.t != was.t) { moved = t; settled = 0; }
        else if (w.depth != was.depth || w.tdiv != was.tdiv || w.nch != was.nch || w.fixed != was.fixed) { moved = t; settled = 0; }
        g_replan = 0;
        was = w; was_chans = chans;
        spd_want_t now = w;
        now.fixed = 1;
        spd_rec_t r;
        /* a time base of scan mode has no captures: some samples, until it changes */
        if (S.span <= 0 || spd_plan_record(&now, &r)) r = (spd_rec_t){ .n = SPEC_MAXPTS, .m = 1, .d2 = 1 };
        deep_ask(&r, chans);
    }
    if (settled || t - moved < 250000) return;
    settled = 1;
    spd_rec_t r;
    if (w.fixed || S.span <= 0 || spd_plan_record(&w, &r)) return;
    if (r.depth == w.depth && r.tdiv == w.tdiv) return;          /* what there is will do */
    if (r.depth != A.depth || fabs(r.tdiv / A.tdiv - 1) > 0.01) deep_set(r.depth, r.tdiv);
}

/* a record pdeep.c has read; 1 = new data in g_x, and in g_rec for the band */
static int src_deep(void)
{
    uint32_t w = g_shm->deep_w;
    if (w == g_shm->deep_r) return 0;
    const spec_deep_t *d = &g_shm->deep[(w - 1) & 1];
    __sync_synchronize();
    g_shm->deep_r = w;                               /* (the next one goes into the other half) */
    if ((d->seq & 1) || d->nraw < 64 || d->nraw > SPEC_MAXPTS || !(d->fs > 0) || ensure_x(d->nraw)) return 0;
    if (g_whole.after && d->id == g_whole.after) { g_whole.after = 0; deep_post(&g_whole.r, g_whole.chans); }
    int zoom = d->m > 1;
    if (zoom && S.span > 0) {                        /* not of the view any more */
        double mid = d->step * d->fs / DDC_TAB, half = d->fs / (2.0 * d->m * d->d2);
        double some = 0.1 * (g_want_hi - g_want_lo);     /* asked for before, and a part of it only */
        if (d->id != (g_shm->dreq.seq & ~1u) && (mid + half < g_want_hi - some || mid - half > g_want_lo + some)) return 0;
    }
    /* from before the scope took its new settings */
    if (g_change_us && deep_free()) {
        if (d->fs < 1.99 * g_want_hi && now_us() - g_change_us < 3000000) return 0;
        g_change_us = 0;
    }
    g_rec = d;
    g_zoom = zoom;
    g_rate.depth = d->depth; g_rate.fs = d->fs; g_rate.tdiv = d->tb_ps * 1e-12; g_rate.nch = two_channels() ? 2 : 1;
    if (d->running) frame_time(d->t_us, 0); else { A.t_us = d->t_us; A.frame_ms = 0; }
    A.missed = 0;
    A.frame = d->arms;
    A.n = d->n;
    A.fs = A.fs_acq = d->fs;
    A.decimated = A.interp = 0;
    A.decim = d->m * d->d2;
    A.read_ms = d->read_us / 1e3;
    for (int c = 0; c < 2; c++) {
        C[c].on = d->chans >> c & 1;
        if (d->cnt[c] && fabs((double)d->cnt[c] - g_cnt_was[c]) <= 2 + 0.005 * d->cnt[c]) g_cnt_same[c]++; else g_cnt_same[c] = 0;
        g_cnt_was[c] = d->cnt[c];
        g_cnt[c] = g_cnt_same[c] >= 2 ? d->cnt[c] : 0;
        if (!C[c].on) continue;
        if (d->vdiv[c] > 0) A.vdiv[c] = d->vdiv[c] * 1e-6 * (A.probe[c] > 0 ? A.probe[c] : 1);
        A.vpc[c] = A.vdiv[c] / SPEC_CODES_DIV;
        A.clipped[c] = d->clipped[c];
        memcpy(g_x[c], d->raw[c], (size_t)d->nraw * 2);
    }
    g_xn = d->nraw;
    A.ok = 1;
    A.rec_s = d->n / d->fs;
    A.duty = duty_of(A.rec_s, A.frame_ms);
    return 1;
}

static int live(void) { return deep_on() ? src_deep() : src_live(); }

/* for the actions that need a spectrum of everything at the scope's present
 * settings: the samples of one record, of another sample rate than not_fs */
static int one_record(double not_fs, int ms)
{
    int64_t t0 = now_us();
    uint32_t fr0 = g_shm->frame_w;
    if (deep_on()) {
        spd_rec_t r = { .n = SPEC_MAXPTS, .m = 1, .d2 = 1 };
        deep_post(&r, 3);
        g_replan = 1;
    }
    while (now_us() - t0 < ms * 1000LL) {
        g_shm->alive_us = now_us();
        nap_ms(20);
        if (deep_on()) { if (src_deep() && !g_zoom && (not_fs <= 0 || fabs(A.fs / not_fs - 1) > 0.01)) return 1; }
        else if (g_shm->frame_w - fr0 >= 3 && src_live()) return 1;
    }
    return 0;
}

/* Quick Fetch: phoenix's record (pauses its acquisition; at most 40K) */
static int src_record(char *err, size_t el)
{
    char b[24];
    if (!ask(":ACQuire:POINts?", b, sizeof b) && atoi(b) > 40000) {
        snprintf(err, el, "memory %dK: High Res reads 4K or 40K records", atoi(b) / 1000);
        return 0;
    }
    rec_t r;
    if (wave_record(&r, err, el)) return 0;
    if (ensure_x(r.n)) { wave_record_free(&r); return 0; }
    A.n = r.n;
    A.fs = r.fs;
    A.decimated = A.interp = 0;
    A.t_us = now_us();
    for (int c = 0; c < 2; c++) {
        C[c].on = r.x[c] != NULL;
        if (!C[c].on) continue;
        for (int i = 0; i < r.n; i++) g_x[c][i] = r.x[c][i];
        A.vpc[c] = r.vdiv[c] / SPEC_CODES_DIV;
        clip_check(c, g_x[c], r.n, -127, 126);
    }
    wave_record_free(&r);
    g_xn = A.n;
    A.ok = 1;
    int64_t t = A.t_us;
    static int64_t last;
    if (last) A.frame_ms = (t - last) / 1e3;
    last = t;
    A.rec_s = A.n / A.fs;
    A.duty = duty_of(A.rec_s, A.frame_ms);
    return 1;
}

/* a labelled synthetic test signal: two tones, a weak one and noise, at
 * the current settings' scale (SPEC_SRC synthetic; the screen says so) */
static int src_synth(void)
{
    int n = 8192;
    if (ensure_x(n)) return 0;
    static uint32_t seed = 12345;
    static double ph1, ph2;
    double fs = 1e9, f1 = 40.1e6, f2 = 70.3e6;     /* inside Native on every model */
    for (int i = 0; i < n; i++) {
        seed = seed * 1664525u + 1013904223u;
        double u = ((seed >> 8) & 0xffff) / 65536.0 - 0.5;
        double v = 60 * cos(ph1) + 0.6 * cos(ph2) + 2 * u;
        ph1 += 2 * M_PI * f1 / fs; ph2 += 2 * M_PI * f2 / fs;
        g_x[0][i] = (int16_t)lrint(v);
        g_x[1][i] = (int16_t)lrint(30 * cos(ph1 * 0.5) + 2 * u);
    }
    ph1 = fmod(ph1, 2 * M_PI); ph2 = fmod(ph2, 2 * M_PI);
    A.n = n; A.fs = fs; A.decimated = A.interp = 0; A.ok = 1; A.t_us = now_us();
    A.rec_s = n / fs; A.frame_ms = 80; A.duty = A.rec_s / 0.08;
    for (int c = 0; c < 2; c++) { C[c].on = 1; A.vpc[c] = 0.1 / SPEC_CODES_DIV; A.clipped[c] = 0; }
    g_xn = n;
    nap_ms(80);
    return 1;
}

/* samples from a file on the USB stick (SigMF or CSV, sio_load_file);
 * analysed again every half second like a stopped record */
static int src_file(char *err, size_t el)
{
    static char loaded[64];
    static int16_t *fx;
    static int fn;
    static double ffs, fvpc;
    static int64_t last;
    int64_t t = now_us();
    if (!S.file[0]) { snprintf(err, el, "no file chosen (FILE)"); return 0; }
    if (strcmp(loaded, S.file)) {
        char path[128];
        snprintf(path, sizeof path, USB_ROOT "/%s", S.file);
        free(fx);
        fx = NULL;
        loaded[0] = 0;
        if (sio_load_file(path, &fx, &fn, &ffs, &fvpc, err, el)) return 0;
        snprintf(loaded, sizeof loaded, "%s", S.file);
        last = 0;
    }
    if (t - last < 500000) return 0;
    last = t;
    int n = fn > SPEC_VSA_MAXN * 16 ? SPEC_VSA_MAXN * 16 : fn;
    if (ensure_x(n)) { snprintf(err, el, "out of memory"); return 0; }
    memcpy(g_x[0], fx, (size_t)n * 2);
    A.n = n; A.fs = ffs; A.decimated = A.interp = 0; A.ok = 1; A.t_us = t;
    A.rec_s = n / ffs; A.frame_ms = 500; A.duty = A.rec_s / 0.5;
    C[0].on = 1; C[1].on = 0;
    A.vpc[0] = fvpc; A.clipped[0] = 0;
    g_xn = n;
    return 1;
}

/* ------------------------------------------------------------- analysis */
/* the window, its parameter and the RBW the analysis uses: EMI takes a
 * Gaussian window whose -6 dB width is the CISPR band's RBW (spec_emi.h),
 * cut at +-4 sigma (SW_GAUSS parameter 4: sigma = seg / 8) */
static int eff_win(void) { return S.app == APP_EMI ? SW_GAUSS : S.win; }
static double eff_param(void) { return S.app == APP_EMI ? 4.0 : 0; }

static double enbw_of(int win)
{
    static double cache[SW_N];
    if (cache[win] > 0) return cache[win];
    swin_t w;
    if (sw_make(&w, win, 1024, win == SW_GAUSS ? 4.0 : 0)) return 1.5;
    cache[win] = w.enbw;
    sw_free(&w);
    return cache[win];
}

/* the record length a manual RBW needs, at most the record */
static int seg_for(double rbw, int n)
{
    int seg = n;
    if (S.app == APP_EMI && A.fs > 0) {
        const semi_band_t *b = semi_band(S.emi ? S.emi : EMI_B);
        /* Gaussian: B6 = 0.3748 fs / sigma (samples), sigma = seg / 8 */
        double want = b ? 8 * 0.3748 * A.fs / b->rbw6 : n;
        if (want < seg) seg = (int)want;
    } else if (rbw > 0 && A.fs > 0) {
        double want = enbw_of(eff_win()) * A.fs / rbw;
        if (want < seg) seg = (int)want;
    }
    if (S.profile == PR_FAST && seg > 2048) seg = 2048;
    if (seg < 64) seg = 64;
    return seg;
}

/* room for nb bins of each channel */
static int bins_room(int nb)
{
    if (nb <= g_bins_cap) return 0;
    for (int c = 0; c < 2; c++) {
        float *a = realloc(C[c].P, (size_t)nb * 4), *b = realloc(C[c].Praw, (size_t)nb * 4),
              *d = realloc(C[c].Pavg, (size_t)nb * 4), *e = realloc(C[c].Mavg, (size_t)nb * 4),
              *f = realloc(C[c].Pmax, (size_t)nb * 4);
        if (a) C[c].P = a;
        if (b) C[c].Praw = b;
        if (d) C[c].Pavg = d;
        if (e) C[c].Mavg = e;
        if (f) C[c].Pmax = f;
        if (!a || !b || !d || !e || !f) return -1;
        C[c].navg = C[c].nemi = 0;
    }
    g_bins_cap = nb;
    return 0;
}

static int plan(int n, int seg)
{
    int win = eff_win();
    double par = eff_param();
    if (g_plan.n == n && g_plan_seg == seg && g_plan_win == win && g_plan_param == par) return 0;
    spd_free(&g_plan);
    g_plan_n = 0;
    if (spd_init(&g_plan, n, seg, win, par)) return -1;
    g_plan_n = n; g_plan_seg = seg; g_plan_win = win; g_plan_param = par;
    sw_interp_make(&g_ip, &g_plan.w, n / (double)seg);
    if (bins_room(n / 2 + 1)) return -1;
    for (int c = 0; c < 2; c++) C[c].navg = C[c].nemi = 0;
    return 0;
}

/* half the rate the samples were taken at: phoenix's interpolated points
 * between them carry nothing above it. While the scope's settings follow the
 * view (deep_free) it is half the highest rate there is: what the present
 * record does not reach stays empty until the next one is there */
static double nyq(void)
{
    if (deep_free()) return two_channels() ? 250e6 : 500e6;
    return (A.interp && A.fs_acq > 0 ? A.fs_acq : A.fs) / 2;
}

static double fmax_ok(void)
{
    double ny = nyq();
    if (!A.bw_nominal) return ny;
    return ny < A.bw_nominal ? ny : A.bw_nominal;
}

static void finish(spec_chan_t *ch);

/* bins of a (padded) FFT from a tone's middle to the window's first zero */
static int lobe_of(const spd_t *p)
{
    double null = 4;
    switch (p->win) {
    case SW_RECT: null = 1; break;
    case SW_HANN: case SW_HAMMING: case SW_BARTLETT: case SW_TUKEY: null = 2; break;
    case SW_BLACKMAN: case SW_KAISER: case SW_GAUSS: null = 3; break;
    case SW_BH4: case SW_NUTTALL: null = 4; break;
    case SW_FLATTOP: null = 5; break;
    }
    return p->seg > 0 ? (int)ceil(null * p->n / (double)p->seg) + 1 : 5;
}

/* a band of a long record: the I/Q pairs pdeep.c left */
static void analyse_band(int c)
{
    spec_chan_t *ch = &C[c];
    const spec_deep_t *d = g_rec;
    int seg = d->niq - DDC_SETTLE >= 16384 ? 16384 : d->niq - DDC_SETTLE >= 8192 ? 8192 : 0, win = eff_win();
    if (!seg) { ch->on = 0; return; }
    if (g_zplan.n != 16384 || g_zplan.seg != seg || g_zplan_win != win) {
        spd_free(&g_zplan);
        g_zplan_win = -1;
        if (spd_init_complex(&g_zplan, 16384, seg, win, eff_param())) { ch->on = 0; return; }
        g_zplan_win = win;
        sw_interp_make(&g_zip, &g_zplan.w, 16384.0 / seg);
    }
    if (bins_room(16384)) { ch->on = 0; return; }
    spd_cfg_t cfg = { .fs = d->fs, .vpc = A.vpc[c], .max_seg = 1, .dc = S.dc ? 1 : 0 };
    if (!spd_iq(&g_zplan, &cfg, d->iq[c], d->niq, d->m, d->d2, d->step, g_shm->mix, ch->Praw, &ch->info)) { ch->on = 0; return; }
    if (ch->nbins != ch->info.bins || ch->df != ch->info.df || ch->f0 != ch->info.f0) ch->navg = 0;   /* another band */
    ch->nbins = ch->info.bins;
    ch->f0 = ch->info.f0;
    ch->df = ch->info.df;
    finish(ch);
}

/* live, the input has passed more than half the rate holds: its filter is no
 * wall. Four times the bandwidth is still seen of a strong square wave */
static void folds(spm_t *m)
{
    m->fs = S.src == SRC_LIVE ? A.fs : 0;
    m->f_top = 4 * (A.bw_nominal > 0 ? A.bw_nominal : 150e6);
}

/* with a band: the spectrum of everything, from the samples at the record's
 * end. It only says where the signal is, and how it looks outside the view.
 * One that is at most age us old will do */
static int wide(int c, spm_t *m, int64_t age)
{
    int n = 8192, win = eff_win();
    int64_t t = now_us();
    if (!g_zoom || g_xn < n) return -1;
    if (g_wide.win == win && g_wide.us && g_wide.c == c && g_wide.fs == A.fs && g_wide.vpc == A.vpc[c] && t >= g_wide.us && t - g_wide.us < age) {
        *m = g_wide.m;
        return 0;
    }
    g_wide.us = 0;
    if (!g_wide.P) g_wide.P = malloc((size_t)(n / 2 + 1) * sizeof *g_wide.P);
    if (!g_wide.P) return -1;
    if (g_wide.win != win) {
        spd_free(&g_wide.plan);
        g_wide.win = -1;
        if (spd_init(&g_wide.plan, n, n, win, eff_param())) return -1;
        g_wide.win = win;
        sw_interp_make(&g_wide.ip, &g_wide.plan.w, 1);
    }
    spd_cfg_t cfg = { .fs = A.fs, .vpc = A.vpc[c], .overlap = 50, .max_seg = 1, .dc = S.dc ? 1 : 0 };
    if (!spd_power(&g_wide.plan, &cfg, g_x[c], g_xn, g_wide.P, &g_wide.info)) return -1;
    double top = A.fs / 2;
    if (!S.ext && A.bw_nominal > 0 && A.bw_nominal < top) top = A.bw_nominal;
    *m = (spm_t){ .p = g_wide.P, .nbins = g_wide.info.bins, .f0 = 0, .df = g_wide.info.df, .enbw = g_wide.info.enbw_bins,
                  .avg = 1, .fmin = 0, .fmax = top, .ip = &g_wide.ip };
    m->lobe = lobe_of(&g_wide.plan);
    folds(m);
    g_wide.m = *m; g_wide.c = c; g_wide.us = t; g_wide.fs = A.fs; g_wide.vpc = A.vpc[c];
    return 0;
}

static void analyse(int c)
{
    spec_chan_t *ch = &C[c];
    if (g_zoom) { analyse_band(c); return; }
    int n = g_xn, seg = seg_for(S.rbw, n);
    int N = S.fftn >= 64 && sfft_is_pow2(S.fftn) && S.fftn >= seg ? S.fftn : 1;
    if (N == 1) { N = 64; while (N < seg) N <<= 1; }
    if (S.profile == PR_FAST && N > 4096) N = 4096;
    if (N > 65536) N = 65536;
    if (seg > N) seg = N;
    if (plan(N, seg)) { ch->on = 0; return; }
    spd_cfg_t cfg = { .fs = A.fs, .vpc = A.vpc[c], .overlap = 50,
                      .max_seg = S.profile == PR_FAST ? 1 : 64, .dc = S.dc ? 1 : 0, .clip_lo = -32768, .clip_hi = 32767 };
    if (!spd_power(&g_plan, &cfg, g_x[c], n, ch->Praw, &ch->info)) { ch->on = 0; return; }
    if (ch->nbins != ch->info.bins || ch->f0 != 0 || ch->df != ch->info.df) ch->navg = ch->nemi = 0;
    ch->nbins = ch->info.bins;
    ch->f0 = 0;
    ch->df = ch->info.df;
    finish(ch);
}

/* the calibration and the averages */
static void finish(spec_chan_t *ch)
{
    memcpy(ch->P, ch->Praw, (size_t)ch->nbins * 4);
    /* the calibration profile: a correction per frequency, never more gain
     * than the profile allows (no amplifying the noise floor) */
    if (S.cal && g_cal_ok)
        for (int k = 0; k < ch->nbins; k++) {
            double unc, d = sio_cal_db(&g_cal, ch->f0 + k * ch->df, &unc);
            if (d) ch->P[k] *= (float)pow(10, d / 10);
        }
    /* the measurements' average (power, linear) */
    int want = 1;
    for (int t = 0; t < SPEC_TRACES; t++) if (S.trace[t] == TM_AVG) want = S.avg;
    if (ch->navg < want) ch->navg++;
    else ch->navg = want;
    float a = 1.0f / (float)ch->navg;
    for (int k = 0; k < ch->nbins; k++) ch->Pavg[k] = ch->navg == 1 ? ch->P[k] : ch->Pavg[k] + (ch->P[k] - ch->Pavg[k]) * a;
    /* EMI: peak hold of the power and the average of the magnitude across
     * captures (the CISPR average detector averages the envelope, not the
     * power); both restart with traces_reset */
    if (S.app == APP_EMI) {
        ch->nemi++;
        float b = 1.0f / (float)ch->nemi;
        for (int k = 0; k < ch->nbins; k++) {
            float m = sqrtf(ch->P[k]);
            if (ch->nemi == 1) { ch->Pmax[k] = ch->P[k]; ch->Mavg[k] = m; }
            else {
                if (ch->P[k] > ch->Pmax[k]) ch->Pmax[k] = ch->P[k];
                ch->Mavg[k] += (m - ch->Mavg[k]) * b;
            }
        }
    }
}

static spm_t spm_of(int c)
{
    spec_chan_t *ch = &C[c];
    spm_t m = { .p = ch->Pavg, .nbins = ch->nbins, .f0 = ch->f0, .df = ch->df, .enbw = ch->info.enbw_bins,
                .avg = ch->navg, .fmin = 0, .fmax = S.ext ? nyq() : fmax_ok() };
    double top = ch->f0 + (ch->nbins - 1) * ch->df;      /* what was measured */
    if (m.fmax > top) m.fmax = top;
    if (m.fmin < ch->f0) m.fmin = ch->f0;
    m.lobe = lobe_of(g_zoom ? &g_zplan : &g_plan);
    m.ip = g_zoom ? &g_zip : &g_ip;
    folds(&m);
    return m;
}

/* where the peaks begin: the first bin past the lobe of what is at 0 Hz (an
 * offset). With few samples and a wide window that is a good part of the
 * range: 3.9 MHz at 100 ns/div with the flat top */
static double dc_lobe(const spm_t *s) { return s->f0 <= 0 ? (s->lobe - 0.01) * s->df : s->fmin; }

static int wanted(int c) { return S.mode == SM_BOTH || S.mode == (c ? SM_CH2 : SM_CH1); }
static int main_chan(void)
{
    return S.mode == SM_CH2 ? 1 : 0;
}

/* ------------------------------------------------------------- the view */
/* Native: up to the nominal bandwidth; Extended: up to fs / 2 */
static double f_top(void)
{
    double top = nyq(), lim = S.ext ? top : fmax_ok();
    return lim <= 0 || lim > top ? top : lim;
}

/* 1 GSa/s with one channel on, 500 MSa/s with two: the scope's channels
 * count, also one that is not analysed */
static int two_channels(void)
{
    return (C[0].on && C[1].on) || (S.src == SRC_LIVE && A.on[0] && A.on[1]);
}

/* as f_top(), but with the time base free to get faster */
static double f_reach(void)
{
    double top = f_top(), m = two_channels() ? 250e6 : 500e6;
    if (S.src != SRC_LIVE || !S.autoacq || S.app != APP_SPEC || (deep_on() && !A.running)) return top;
    if (!S.ext && A.bw_nominal > 0 && A.bw_nominal < m) m = A.bw_nominal;
    return m > top ? m : top;
}

static void freq_range(void)
{
    double fa = S.center - S.span / 2, fb = S.center + S.span / 2;
    double top = nyq();
    if (S.app == APP_EMI) {                     /* the CISPR band, as far as the samples reach */
        const semi_band_t *b = semi_band(S.emi ? S.emi : EMI_B);
        if (b) { fa = b->f_lo; fb = b->f_hi; }
        double lim = S.ext ? top : fmax_ok();
        if (fb > lim) fb = lim;
    } else if (S.app == APP_VSA) {              /* around the carrier */
        double fc = S.vfc > 0 ? S.vfc : V.vsa_ok ? V.vsa.fc_found : 0;
        double bw = S.vrate * (1 + S.valpha);
        if (fc > 0) { fa = fc - 1.5 * bw; fb = fc + 1.5 * bw; }
        else { fa = 0; fb = top; }
    }
    double lim = f_top();
    if (fa < 0) fa = 0;
    if (fb > lim) fb = lim;
    if (fb <= fa) { fa = 0; fb = lim; }
    V.f_lo = fa; V.f_hi = fb;
    V.fmax_avail = top;
    V.fmax_ok = fmax_ok();
    V.ext_on = S.ext;
}

static void detect(int c, float *out)
{
    spec_chan_t *ch = &C[c];
    double k0 = (V.f_lo - ch->f0) / ch->df, k1 = (V.f_hi - ch->f0) / ch->df;
    if (k1 - k0 < 0.4 * V.npts) sfft_curve(ch->P, ch->nbins, k0, k1, V.npts, out);
    else sfft_detect(ch->P, ch->nbins, k0, k1, V.npts, S.det, out);
}

static void traces(void)
{
    static float det[2][SPEC_NPTS];
    for (int c = 0; c < 2; c++) {
        if (!C[c].on) continue;
        detect(c, det[c]);
        /* VBW: a video filter across successive spectra (post-detection);
         * it changes nothing once VBW is above the update rate */
        if (S.vbw > 0) {
            double al = 1 - exp(-2 * M_PI * S.vbw * g_upd_dt);
            if (!g_vbw_ok[c]) { memcpy(g_vbw[c], det[c], sizeof det[c]); g_vbw_ok[c] = 1; }
            for (int i = 0; i < V.npts; i++) g_vbw[c][i] += (float)al * (det[c][i] - g_vbw[c][i]);
            memcpy(det[c], g_vbw[c], (size_t)V.npts * 4);
        } else g_vbw_ok[c] = 0;
    }
    for (int t = 0; t < SPEC_TRACES; t++) {
        int c = S.mode == SM_BOTH ? (t & 1) : main_chan();
        V.tr_ch[t] = c;
        int m = S.trace[t];
        V.tr_on[t] = m != TM_OFF && C[c].on;
        if (m == TM_OFF || !C[c].on) { g_tr_count[t] = 0; continue; }
        float *tr = V.tr[t], *d = det[c];
        int first = g_tr_count[t] == 0;
        switch (m) {
        case TM_WRITE: memcpy(tr, d, (size_t)V.npts * 4); break;
        case TM_MAXH: for (int i = 0; i < V.npts; i++) if (first || d[i] > tr[i]) tr[i] = d[i]; break;
        case TM_MINH: for (int i = 0; i < V.npts; i++) if (first || d[i] < tr[i]) tr[i] = d[i]; break;
        case TM_AVG: {
            int k = g_tr_count[t] + 1 > S.avg ? S.avg : g_tr_count[t] + 1;
            float a = 1.0f / k;
            for (int i = 0; i < V.npts; i++) tr[i] = first ? d[i] : tr[i] + (d[i] - tr[i]) * a;
            break;
        }
        case TM_VIEW: if (first) memcpy(tr, d, (size_t)V.npts * 4); break;
        }
        g_tr_count[t]++;
    }
}

static void traces_reset(void)
{
    memset(g_tr_count, 0, sizeof g_tr_count);
    g_vbw_ok[0] = g_vbw_ok[1] = 0;
    C[0].navg = C[1].navg = 0;
    V.dens_ns = 0;
    if (V.dens) memset(V.dens, 0, (size_t)V.dens_w * V.dens_h * sizeof *V.dens);
    for (int c = 0; c < 2; c++) C[c].nemi = 0;
}

static int g_fit;                        /* scale_fit() for so many spectra still: > 0 from Auto, < 0 after the start */
static int64_t g_fit_us;                 /* since then */
static void fit_for(int n) { g_fit = n; g_fit_us = now_us(); }

/* what a spectrum costs, ms: the FFTs, the search and the measurements, the
 * picture (dsomod spectrum status) */
static struct { int64_t at; double fft, find, draw; } g_cost;
static void cost(double *ms)
{
    int64_t t = now_us();
    *ms = *ms * 0.7 + 0.3 * (t - g_cost.at) / 1e3;
    g_cost.at = t;
}

static double lvl(double v2) { return sui_level(&S, v2); }
static double step125(double v, int up);
static void ref_usual(void);

/* the value of trace t at frequency f (V^2): the nearest display point */
static double trace_at(int t, double f)
{
    if (V.npts < 2 || V.f_hi <= V.f_lo) return 0;
    int i = (int)floor((f - V.f_lo) / (V.f_hi - V.f_lo) * V.npts);
    if (i < 0) i = 0;
    if (i >= V.npts) i = V.npts - 1;
    return V.tr[t][i];
}

static void fmt_f(char *b, size_t n, double f)
{
    double a = fabs(f);
    if (a >= 1e9) snprintf(b, n, "%.6f GHz", f / 1e9);
    else if (a >= 1e6) snprintf(b, n, "%.6f MHz", f / 1e6);
    else if (a >= 1e3) snprintf(b, n, "%.4f kHz", f / 1e3);
    else snprintf(b, n, "%.2f Hz", f);
}

static void fmt_fs(char *b, size_t n, double f)          /* short */
{
    double a = fabs(f) * 1.00005;
    if (a >= 1e9) snprintf(b, n, "%.4g GHz", f / 1e9);
    else if (a >= 1e6) snprintf(b, n, "%.4g MHz", f / 1e6);
    else if (a >= 1e3) snprintf(b, n, "%.4g kHz", f / 1e3);
    else snprintf(b, n, "%.4g Hz", f);
}

static const char *unit_name(void) { return SU_NAMES[S.unit]; }

/* a power as text with the unit; lvn: the bare number for the results */
static const char *lvs(double v2, int dec, int per_hz)
{
    static char b[4][32];
    static int n;
    n = (n + 1) % 4;
    return spu_text(b[n], sizeof b[n], S.unit, lvl(v2), dec, per_hz);
}

static const char *lvn(double v2)
{
    static char b[4][24];
    static int n;
    n = (n + 1) % 4;
    snprintf(b[n], sizeof b[n], spu_is_log(S.unit) ? "%.4f" : "%.6g", lvl(v2));
    return b[n];
}

/* a reference level just above a power: the next whole dB, the next 1-2-5 step */
static double ref_over(double v2)
{
    double l = lvl(v2);
    return spu_is_log(S.unit) ? ceil(l) : l > 0 ? step125(l, 1) : 1;
}

/* ------------------------------------------------------------- the signal */
static int near_multiple(double f, double of, double tol)
{
    double h = floor(f / of + 0.5);
    return h >= 1 && h < 400 && fabs(f - h * of) <= tol + 0.002 * of ? (int)h : 0;
}

/* A view far below the signal has a rate that does not hold it: the highest
 * peak is the signal where the sampling folds it to, and the counter, which
 * needs no samples, says which frequency that is. The peak's V^2; 0: not so */
static double above_rate(const spm_t *w, double cnt)
{
    spm_peak_t pk;
    if (!(w->fs > 0) || cnt <= w->fs / 2) return 0;
    double at = fmod(cnt, w->fs), lo = dc_lobe(w);
    if (at > w->fs / 2) at = w->fs - at;
    return !spm_extreme(w, lo, w->fmax, 1, &pk) && pk.p > 20 * spm_floor(w, lo, w->fmax) && fabs(pk.f - at) < 2 * w->df + 1e-6 * cnt ? pk.p : 0;
}

/* not seen for a few seconds and three spectra: one of a 4M record takes
 * longer than that */
static int sig_old(void) { return now_us() - g_sig.us > 5000000 && g_spectra - g_sig.at > 3; }

/* f has a peak in the spectrum of everything, 13 dB over the noise, or is
 * what the counter says */
static int still_there(const spm_t *w, double f, double cnt)
{
    spm_peak_t pk;
    double d = 2 * w->df + 1e-3 * f, lo = dc_lobe(w);
    if (cnt > 0 && fabs(f / cnt - 1) < 1e-3) return 1;
    return f > lo + d && f + d < w->fmax && !spm_extreme(w, f - d, f + d, 1, &pk) && pk.p > 20 * spm_floor(w, lo, w->fmax);
}

/* Which frequency the input's signal has: the fundamental, also when a
 * harmonic is higher, and also while the view is somewhere else. From the
 * whole spectrum (with a band: the one of the record's last samples), then
 * the band itself where it holds more detail. A signal too slow for those is
 * found by the FPGA's counter.
 * The whole spectrum beside a band costs as much as a third of the band's:
 * while the signal is known and the counter says the same, it is looked at
 * every one and a half seconds; the band itself every time. */
static void signal_find(int c)
{
    static struct { int c, k; int64_t us; double fs, f, u, v2, cnt; } said_w;    /* what the whole one said */
    static spm_t w;
    static double said;                                  /* another signal, seen once */
    spm_t s = spm_of(c);
    spm_peak_t pk;
    int64_t t = now_us();
    int wideok = 1, k = 0, again = 0;
    if (g_sig.ch != c || sig_old()) g_sig.f = 0;
    double f = 0, u = 0, v2 = 0, slow, cnt = g_rec ? g_cnt[c] : 0;
    if (!g_zoom) { w = s; said_w.f = 0; }
    else if (g_sig.f > 0 && !(said > 0) && said_w.f > 0 && said_w.c == c && said_w.fs == A.fs && t - said_w.us < 1500000 && t >= said_w.us &&
             fabs(cnt - said_w.cnt) <= 1e-3 * cnt) again = 1;
    else wideok = !wide(c, &w, 0);
    slow = wideok ? dc_lobe(&w) : 0;
    if (again) { f = said_w.f; u = said_w.u; v2 = said_w.v2; k = said_w.k; }
    else if (wideok && cnt > 0 && (v2 = above_rate(&w, cnt)) > 0) { f = cnt; u = 1; k = 1; }
    else if (wideok && (k = spm_fundamental(&w, g_sig.f, cnt, &pk))) {
        f = pk.f; v2 = pk.p; u = 0.1 * w.df;
        /* a counter that says less than this spectrum can show is right: what
         * was found there are harmonics of it */
        if (cnt > 0 && cnt < 0.7 * slow && near_multiple(f, cnt, w.df)) { f = cnt; u = 1; v2 = 0; }
    } else if (cnt > 0 && cnt < slow) { f = cnt; u = 1; }
    if (g_zoom && !again) {
        said_w.c = c; said_w.k = k; said_w.us = t; said_w.fs = A.fs; said_w.f = wideok ? f : 0; said_w.u = u; said_w.v2 = v2; said_w.cnt = cnt;
    }
    if (g_zoom) {
        spm_peak_t z;
        double lo = dc_lobe(&s), f0 = s.f0 > 0 ? s.f0 : 0;
        if (lo < f0) lo = f0;
        if (f > lo + 2 * u && f + 2 * u + s.lobe * s.df < s.fmax) {       /* in the band: there it is known better */
            double fl = spm_floor(&s, lo, s.fmax), d = 3 * u + 2 * s.df;
            if (!spm_extreme(&s, f - d, f + d, 1, &z) && z.p > 10 * fl) { f = z.f; v2 = z.p; u = 0.1 * s.df; k = k ? k : 1; }
        } else if (!(f > 0)) {
            int kz = spm_fundamental(&s, g_sig.f, cnt, &z), h;
            if (kz) {
                double last = g_sig.f > 0 ? g_sig.f : cnt;
                if (last > 0 && last < 0.9 * z.f && (h = near_multiple(z.f, last, s.df))) { f = z.f / h; u = 0.1 * s.df / h; v2 = g_sig.v2; }
                else { f = z.f; v2 = z.p; u = 0.1 * s.df; }
                k = kz;
            }
        }
    }
    /* a short record sees an AM signal at one place of its envelope: the highest of late */
    if (g_sig.ch != c) g_sig.top = 0;
    if (wideok && !again) g_sig.top = fmax(0.9 * g_sig.top, spm_extreme(&w, dc_lobe(&w), w.fmax, 1, &pk) ? 0 : pk.p);
    if (!(f > 0)) return;                                /* the last one stays for a few seconds */
    /* one record alone does not make it another signal while the one there
     * was is still to be seen: the next has to say the same */
    if (g_sig.f > 0 && fabs(f / g_sig.f - 1) > 0.02 && !(said > 0 && fabs(f / said - 1) < 0.02) && wideok && still_there(&w, g_sig.f, cnt)) {
        said = f;
        g_sig.us = t; g_sig.at = g_spectra;
        return;
    }
    said = 0;
    if (!(v2 > 0) && g_sig.f > 0 && fabs(g_sig.f / f - 1) < 0.01) v2 = g_sig.v2;
    g_sig.ch = c; g_sig.f = f; g_sig.u = u; g_sig.v2 = v2; g_sig.us = t; g_sig.at = g_spectra; g_sig.hits = k;
}

static double signal_f(int c) { return g_sig.f > 0 && g_sig.ch == c && !sig_old() ? g_sig.f : 0; }

/* the harmonics in view, for the graph: found where the fundamental says they
 * are, each with a peak of its own */
static void harmonics_view(void)
{
    static spm_peak_t pk[SPEC_HARMS];
    static int h[SPEC_HARMS];
    int c = V.tr_ch[0];
    V.nharm = V.nalias = 0;
    V.fund = signal_f(c);
    V.fund_v2 = g_sig.v2;
    V.rbw = C[c].info.rbw;
    if (!(V.fund > 0) || !C[c].on || S.harm == HL_OFF) return;
    spm_t s = spm_of(c);
    int n = spm_multiples(&s, V.fund, g_sig.u, V.f_lo, V.f_hi, 99, pk, h, SPEC_HARMS);
    for (int i = 0; i < n; i++) {
        V.harm[i].h = h[i]; V.harm[i].f = pk[i].f; V.harm[i].v2 = pk[i].p;
        if (h[i] == 1) V.fund_v2 = pk[i].p;
    }
    V.nharm = n;
    /* the highest found says the frequency best; the input passes about twice
     * its nominal bandwidth */
    double f1 = V.fund, u = g_sig.u, bw = A.bw_nominal > 0 ? A.bw_nominal : 150e6;
    if (n && h[n - 1] > 0) { f1 = pk[n - 1].f / h[n - 1]; u = 0.1 * s.df / h[n - 1]; }
    if (u > g_sig.u) { f1 = V.fund; u = g_sig.u; }
    n = S.src == SRC_LIVE ? spm_aliases(&s, f1, u, A.fs, 2 * bw, V.f_lo, V.f_hi, pk, h, SPEC_ALIASES) : 0;
    for (int i = 0; i < n; i++) {
        V.alias[i].h = h[i]; V.alias[i].f = pk[i].f; V.alias[i].ft = h[i] * f1; V.alias[i].v2 = pk[i].p;
    }
    V.nalias = n;
}

/* ------------------------------------------------------------- markers */
enum { PK_PREV = -1, PK_SIGNAL, PK_NEXT, PK_LOWER, PK_MIN, PK_HIGHEST };
static void peak_to(int m, double f_from, int how)
{
    int c = V.tr_ch[S.mk_trace[m] - 1];
    if (!C[c].on) return;
    spm_t s = spm_of(c);
    s.fmin = V.f_lo; s.fmax = V.f_hi < V.fmax_avail ? V.f_hi : V.fmax_avail;
    double th = spu_to_v2(S.unit, S.thresh - S.offset, S.rref, 0.5 * pow(127 * A.vpc[c], 2));
    spm_peak_t pk;
    int ok = -1;
    double f1 = how == PK_SIGNAL ? signal_f(c) : 0, dc = dc_lobe(&s);
    if (f1 > 0 && f1 >= s.fmin && f1 <= s.fmax) {       /* the signal: its fundamental, whatever is higher */
        pk.f = f1;
        ok = 0;
    } else if (how == PK_SIGNAL || how == PK_HIGHEST)   /* the highest, past the DC lobe */
        ok = spm_extreme(&s, s.fmin > dc ? s.fmin : dc, s.fmax, 1, &pk);
    else if (how == PK_NEXT || how == PK_PREV) ok = spm_next_peak(&s, f_from, how, th, S.excursion, &pk);
    else if (how == PK_LOWER) {                         /* the next lower one */
        spm_peak_t list[32];
        int np = spm_peaks(&s, s.fmin, s.fmax, th, S.excursion, list, 32);
        double cur = trace_at(S.mk_trace[m] - 1, f_from);
        for (int i = 0; i < np; i++) if (list[i].p < cur * 0.999 && fabs(list[i].f - f_from) > s.df) { pk = list[i]; ok = 0; break; }
    } else if (how == PK_MIN) ok = spm_extreme(&s, s.fmin, s.fmax, -1, &pk);
    if (ok) { toast("Marker %d: no peak there", m + 1); return; }
    S.mk_f[m] = pk.f;
    if (S.mk_mode[m] == MK_OFF) S.mk_mode[m] = MK_NORMAL;
}

/* the Peak key: the signal; when the marker is on it already, the highest */
static void peak_key(int m)
{
    double was = S.mk_f[m], df = C[V.tr_ch[S.mk_trace[m] - 1]].df;
    int on = S.mk_mode[m] != MK_OFF;
    peak_to(m, 0, PK_SIGNAL);
    if (on && fabs(S.mk_f[m] - was) < 2 * df) peak_to(m, 0, PK_HIGHEST);
}

static void markers(void)
{
    for (int m = 0; m < SPEC_MARKERS; m++) {
        V.mk[m].on = S.mk_mode[m] != MK_OFF && V.tr_on[S.mk_trace[m] - 1];
        if (!V.mk[m].on) continue;
        if (S.mk_track && m == S.mkr - 1) peak_to(m, S.mk_f[m], PK_SIGNAL);
        double f = S.mk_f[m];
        int t = S.mk_trace[m] - 1, c = V.tr_ch[t];
        double v = trace_at(t, f);
        V.mk[m].f = f;
        V.mk[m].mode = S.mk_mode[m];
        V.mk[m].valid = f >= V.f_lo && f <= V.f_hi && f <= V.fmax_avail;
        char fb[24];
        fmt_f(fb, sizeof fb, f);
        switch (S.mk_mode[m]) {
        case MK_FIXED:
            if (!g_fixed[m].on || g_fixed[m].f != f) { g_fixed[m].on = 1; g_fixed[m].f = f; g_fixed[m].v2 = v; }
            v = g_fixed[m].v2;
            snprintf(V.mk[m].txt, sizeof V.mk[m].txt, "F%d %s %s", m + 1, fb, lvs(v, 2, 0));
            break;
        case MK_DELTA: {
            int r = S.mk_ref[m] - 1;
            if (r == m || r < 0) r = 0;
            double vr = trace_at(S.mk_trace[r] - 1, S.mk_f[r]);
            char df[24];
            fmt_fs(df, sizeof df, f - S.mk_f[r]);
            snprintf(V.mk[m].txt, sizeof V.mk[m].txt, "D%d-%d %s %+.2f dB", m + 1, r + 1, df,
                     10 * log10((v > 1e-30 ? v : 1e-30) / (vr > 1e-30 ? vr : 1e-30)));
            break;
        }
        case MK_NOISE: {
            spm_t s = spm_of(c);
            double w = 0.01 * (V.f_hi - V.f_lo);
            if (w < 5 * s.df) w = 5 * s.df;
            double p = spm_band_power(&s, f - w / 2, f + w / 2) / w;      /* V^2 / Hz */
            snprintf(V.mk[m].txt, sizeof V.mk[m].txt, "N%d %s %s", m + 1, fb, lvs(p, 1, 1));
            v = p * C[c].info.rbw;
            break;
        }
        case MK_BAND: {
            spm_t s = spm_of(c);
            double p = spm_band_power(&s, f - S.chbw / 2, f + S.chbw / 2);
            char bw[24];
            fmt_fs(bw, sizeof bw, S.chbw);
            snprintf(V.mk[m].txt, sizeof V.mk[m].txt, "B%d %s (%s) %s", m + 1, fb, bw, lvs(p, 2, 0));
            break;
        }
        default:
            snprintf(V.mk[m].txt, sizeof V.mk[m].txt, "M%d %s %s%s", m + 1, fb, lvs(v, 2, 0),
                     V.mk[m].valid ? "" : " (off screen)");
        }
        V.mk[m].v = v;
    }
}

/* ------------------------------------------------------------- measurements */
static void mline(uint32_t rgb, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void mline(uint32_t rgb, const char *fmt, ...)
{
    if (V.nmeas >= 10) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(V.meas[V.nmeas], sizeof V.meas[0], fmt, ap);
    va_end(ap);
    V.meas_rgb[V.nmeas++] = rgb;
}

#define C_TXT  0
#define C_DIM  1
#define C_WARN 2
#define C_BAD  3
#define C_GOOD 4

static void res(const char *k, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static char g_res[2048];
static size_t g_resn;
static void res(const char *k, const char *fmt, ...)
{
    if (g_resn >= sizeof g_res - 64) return;
    g_resn += snprintf(g_res + g_resn, sizeof g_res - g_resn, "%s=", k);
    va_list ap;
    va_start(ap, fmt);
    g_resn += vsnprintf(g_res + g_resn, sizeof g_res - g_resn, fmt, ap);
    va_end(ap);
    if (g_resn < sizeof g_res - 1) g_res[g_resn++] = '\n';
    g_res[g_resn] = 0;
}

static void measure(void)
{
    V.nmeas = 0;
    V.nband = 0;
    g_resn = 0; g_res[0] = 0;
    int c = main_chan();
    if (!C[c].on) return;
    spm_t s = spm_of(c);
    /* Extended: above the nominal bandwidth too (somebody asked for that
     * range); a peak from there says that its level is not verified */
    double fa = V.f_lo, fb = S.ext || V.f_hi < V.fmax_ok ? V.f_hi : V.fmax_ok;
    double fs2 = 0.5 * pow(127 * A.vpc[c], 2);
    char b1[24], b2[24], b3[24];
    /* always: the peak and the noise floor of the shown range */
    spm_peak_t pk;
    double dc = dc_lobe(&s);
    if (!spm_extreme(&s, fa > dc ? fa : dc, fb, 1, &pk)) {
        fmt_f(b1, sizeof b1, pk.f);
        res("PEAK_F", "%.6f", pk.f);
        res("PEAK", "%s", lvn(pk.p));
        snprintf(V.info[1], sizeof V.info[1], "Peak %s @ %s%s", lvs(pk.p, 2, 0), b1,
                 pk.f > V.fmax_ok + 1 ? " (level not verified)" : "");
    }
    /* the signal's fundamental says more than the highest peak, where it is in view */
    double f1 = signal_f(c);
    if (f1 > 0) {
        res("SIGNAL_F", "%.6f", f1);
        if (f1 >= fa && f1 <= fb && V.nharm && V.harm[0].h == 1) {
            int n = 0;
            for (int i = 1; i < V.nharm; i++) n += V.harm[i].h > 1;
            fmt_f(b1, sizeof b1, V.harm[0].f);
            snprintf(V.info[1], sizeof V.info[1], "Signal %s @ %s%s", lvs(V.harm[0].v2, 2, 0), b1,
                     V.harm[0].f > V.fmax_ok + 1 ? " (level not verified)" : "");
            if (n) snprintf(V.info[1] + strlen(V.info[1]), sizeof V.info[1] - strlen(V.info[1]), "  +%d harmonic%s", n, n > 1 ? "s" : "");
        }
        for (int i = 0; i < V.nalias; i++) {              /* where it is seen, where it is, the level it has there */
            char k[8];
            snprintf(k, sizeof k, "AV%d", V.alias[i].h);
            res(k, "%.6f,%.6f,%s", V.alias[i].f, V.alias[i].ft, lvn(V.alias[i].v2));
        }
        for (int i = 0; i < V.nharm; i++) {
            char k[12];
            snprintf(k, sizeof k, "HV%d", V.harm[i].h);
            if (V.fund_v2 > 0) res(k, "%.6f,%s,%.2f", V.harm[i].f, lvn(V.harm[i].v2), 10 * log10(V.harm[i].v2 / V.fund_v2));
            else res(k, "%.6f,%s", V.harm[i].f, lvn(V.harm[i].v2));
        }
    }
    double fl = spm_floor(&s, fa > dc ? fa : dc, fb);
    res("FLOOR_PSD", "%.4g", fl / (s.enbw * s.df));
    /* what compares levels across the range stays where they are verified */
    if (S.meas == MS_HARM || S.meas == MS_NOISE || S.meas == MS_IMD) s.fmax = V.fmax_ok;
    switch (S.meas) {
    case MS_CHP: {
        spm_chp_t r;
        double fc = S.mk_mode[S.mkr - 1] ? S.mk_f[S.mkr - 1] : S.center;
        V.band[V.nband].lo = fc - S.chbw / 2; V.band[V.nband].hi = fc + S.chbw / 2;
        V.band[V.nband].kind = 0; snprintf(V.band[V.nband].label, sizeof V.band[0].label, "Main"); V.nband++;
        if (spm_chp(&s, fc, S.chbw, &r)) { V.chp_ok = 0; break; }
        V.chp_ok = 1;
        V.chp_power = lvl(r.power);
        V.chp_psd = lvl(r.psd);
        res("CHP", "%s", lvn(r.power)); res("CHP_PSD", "%s", lvn(r.psd));
        if (C[c].info.rbw > 0.04 * S.chbw) mline(C_WARN, "RBW above 4 %% of the channel");
        break;
    }
    case MS_OBW: {
        spm_obw_t r;
        if (spm_obw(&s, fa, fb, S.obwpct, &r)) { mline(C_WARN, "OBW: no power in the span"); break; }
        fmt_fs(b1, sizeof b1, r.bw); fmt_f(b2, sizeof b2, r.centre);
        V.band[V.nband].lo = r.lo; V.band[V.nband].hi = r.hi; V.band[V.nband].kind = 2;
        snprintf(V.band[V.nband].label, sizeof V.band[0].label, "OBW"); V.nband++;
        mline(C_TXT, "Occupied BW %.4g %%", S.obwpct);
        mline(C_GOOD, "%s", b1);
        mline(C_TXT, "centre %s", b2);
        fmt_fs(b3, sizeof b3, r.centre - S.center);
        mline(C_DIM, "error %s  total %s", b3, lvs(r.total, 2, 0));
        res("OBW", "%.3f", r.bw); res("OBW_CENTRE", "%.3f", r.centre); res("OBW_TOTAL", "%s", lvn(r.total));
        break;
    }
    case MS_XDB: {
        double lo, hi, lo60, hi60;
        double f = S.mk_mode[S.mkr - 1] ? S.mk_f[S.mkr - 1] : pk.f;
        if (spm_xdb(&s, f, S.xdb, &lo, &hi)) { mline(C_WARN, "%.0f dB bandwidth: edge not found", S.xdb); break; }
        fmt_fs(b1, sizeof b1, hi - lo);
        mline(C_TXT, "-%.4g dB bandwidth", S.xdb);
        mline(C_GOOD, "%s", b1);
        if ((hi - lo) < 5 * s.df) mline(C_WARN, "only %.1f bins wide: coarse", (hi - lo) / s.df);
        if (!spm_xdb(&s, f, 60, &lo60, &hi60) && hi - lo > 0) mline(C_DIM, "shape 60/%.0f: %.2f", S.xdb, (hi60 - lo60) / (hi - lo));
        res("XDB_BW", "%.4f", hi - lo);
        break;
    }
    case MS_ACPR: {
        spm_acpr_t r;
        /* the channels on the graph: main, then the adjacent ones on each side */
        V.band[V.nband].lo = S.center - S.chbw / 2; V.band[V.nband].hi = S.center + S.chbw / 2;
        V.band[V.nband].kind = 0; snprintf(V.band[V.nband].label, sizeof V.band[0].label, "Main"); V.nband++;
        for (int sd = -1; sd <= 1; sd += 2) {
            double fcn = S.center + sd * S.acsp;
            V.band[V.nband].lo = fcn - S.acbw / 2; V.band[V.nband].hi = fcn + S.acbw / 2;
            V.band[V.nband].kind = 1;
            snprintf(V.band[V.nband].label, sizeof V.band[0].label, sd < 0 ? "Lower" : "Upper");
            V.nband++;
        }
        V.acpr_ok = 0;
        if (spm_acpr(&s, S.center, S.chbw, S.acsp, S.acbw, &r)) break;
        V.acpr_ok = 1;
        V.acpr_main = lvl(r.main);
        for (int i = 0; i < 3; i++) {
            V.acpr_lo[i] = r.lo[i] > 0 ? lvl(r.lo[i]) : NAN;
            V.acpr_hi[i] = r.hi[i] > 0 ? lvl(r.hi[i]) : NAN;
            char lo[16] = "-", hi[16] = "-";
            if (r.lo[i] > 0) snprintf(lo, sizeof lo, "%.2f", 10 * log10(r.lo[i] / r.main));
            if (r.hi[i] > 0) snprintf(hi, sizeof hi, "%.2f", 10 * log10(r.hi[i] / r.main));
            char k[16];
            snprintf(k, sizeof k, "ACPR_L%d", i); res(k, "%s", lo);
            snprintf(k, sizeof k, "ACPR_U%d", i); res(k, "%s", hi);
        }
        res("ACPR_MAIN", "%s", lvn(r.main));
        if (C[c].info.rbw > 0.04 * S.chbw) mline(C_WARN, "RBW above 4 %% of the channel: too wide");
        if (S.center + S.acsp + S.acbw / 2 > V.fmax_ok) mline(C_WARN, "a channel is above the nominal bandwidth");
        break;
    }
    case MS_HARM: {
        spm_harm_t r;
        spm_t w;
        /* a band that does not hold the first three: from the whole spectrum */
        if (g_zoom && (!(f1 > s.fmin) || 3.1 * f1 > s.fmax) && !wide(c, &w, 2000000) && f1 > dc_lobe(&w)) s = w;
        if (spm_harmonics(&s, f1 > dc_lobe(&s) && f1 < s.fmax ? f1 : 0, 20, &r)) { mline(C_WARN, "Harmonics: no fundamental"); break; }
        fmt_f(b1, sizeof b1, r.f[1]);
        mline(C_TXT, "H1 %s %s", b1, lvs(r.p[1], 2, 0));
        if (r.nvalid > 0)
            mline(C_GOOD, "THD %.3f %% (%.1f dB)  THD+N %.3f %%", 100 * sqrt(r.thd), 10 * log10(r.thd + 1e-30),
                  100 * sqrt(r.thdn));
        else mline(C_GOOD, "THD: no harmonic in range  THD+N %.3f %%", 100 * sqrt(r.thdn));
        char l[72] = "";
        int shown = 0, lines = 0;
        for (int h = 2; h <= r.n && lines < 6; h++) {    /* those that are there: the others are noise */
            if (!r.found[h]) continue;
            size_t L = strlen(l);
            snprintf(l + L, sizeof l - L, "H%d %.1f  ", h, 10 * log10(r.p[h] / r.p[1]));
            if (++shown % 4 == 0) { mline(C_TXT, "%s", l); l[0] = 0; lines++; }
        }
        if (l[0]) mline(C_TXT, "%s", l);
        if (!shown && r.nvalid > 0) mline(C_DIM, "no harmonic over the noise");
        res("HARMONICS", "%d", r.nfound - 1);
        if (r.nvalid < r.n - 1) {
            fmt_fs(b2, sizeof b2, V.fmax_ok);
            mline(C_WARN, "H%d+ above %s: not measured", r.nvalid + 2, b2);
        }
        res("H1_F", "%.6f", r.f[1]); if (r.nvalid > 0) res("THD", "%.6g", sqrt(r.thd));
        res("THDN", "%.6g", sqrt(r.thdn));
        for (int h = 2; h <= r.n; h++) if (r.valid[h]) { char k[8]; snprintf(k, sizeof k, "H%d", h); res(k, "%.2f", 10 * log10(r.p[h] / r.p[1])); }
        break;
    }
    case MS_NOISE: {
        spm_noise_t r;
        if (spm_noise(&s, 0, &r)) { mline(C_WARN, "Noise: no signal"); break; }
        mline(C_TXT, "SNR %.1f  SINAD %.1f dB", r.snr, r.sinad);
        mline(C_GOOD, "SFDR %.1f dBc  ENOB %.2f", r.sfdr, r.enob);
        mline(C_TXT, "THD %.1f dB  floor %s", r.thd, lvs(r.floor_psd, 1, 1));
        res("SNR", "%.2f", r.snr); res("SINAD", "%.2f", r.sinad); res("SFDR", "%.2f", r.sfdr);
        res("ENOB", "%.3f", r.enob); res("NOISE_PSD", "%s", lvn(r.floor_psd));
        break;
    }
    case MS_IMD: {
        spm_imd_t r;
        if (spm_imd(&s, 0, 0, &r)) { mline(C_WARN, "IMD: two tones needed"); break; }
        fmt_fs(b1, sizeof b1, r.f1); fmt_fs(b2, sizeof b2, r.f2);
        mline(C_TXT, "Tones %s, %s", b1, b2);
        mline(C_GOOD, "IMD3 %.1f dBc  IMD2 %.1f dBc", r.imd3_dbc, r.imd2_dbc);
        mline(C_TXT, "OIP3 %s (estimate)", lvs(r.oip3_v2, 2, 0));
        if (!isnan(g_baseline_imd3))
            mline(r.imd3_dbc > g_baseline_imd3 + 6 ? C_TXT : C_WARN, "analyzer baseline IMD3 %.1f dBc", g_baseline_imd3);
        else mline(C_DIM, "no analyzer baseline (Measure > Baseline)");
        res("IMD3", "%.2f", r.imd3_dbc); res("IMD2", "%.2f", r.imd2_dbc); res("OIP3", "%s", lvn(r.oip3_v2));
        break;
    }
    case MS_PN: {
        double offs[4] = { 10 * s.df * s.lobe, 30 * s.df * s.lobe, 100 * s.df * s.lobe, 300 * s.df * s.lobe }, out[4];
        double fc = S.mk_mode[S.mkr - 1] ? S.mk_f[S.mkr - 1] : pk.f;
        if (spm_phase_noise(&s, fc, offs, 4, out) < 0) { mline(C_WARN, "Phase noise: no carrier"); break; }
        mline(C_TXT, "Phase noise (experimental)");
        for (int i = 0; i < 4; i++) {
            if (isnan(out[i])) continue;
            fmt_fs(b1, sizeof b1, offs[i]);
            mline(C_GOOD, "%s: %.1f dBc/Hz", b1, out[i]);
            char k[16]; snprintf(k, sizeof k, "PN%d", i); res(k, "%.1f@%.0f", out[i], offs[i]);
        }
        mline(C_DIM, "ADC noise + jitter limit it");
        break;
    }
    case MS_SPUR: {
        spm_peak_t list[16];
        double th = spu_to_v2(S.unit, S.thresh - S.offset, S.rref, fs2);
        int np = spm_peaks(&s, fa > dc ? fa : dc, fb, th, S.excursion, list, 16);
        mline(C_TXT, "Spurs above %s: %d", lvs(th, 0, 0), np);
        for (int i = 0; i < np && i < 8; i++) {
            char k[16]; snprintf(k, sizeof k, "SPUR%d", i); res(k, "%.3f,%s", list[i].f, lvn(list[i].p));
        }
        break;
    }
    }
}

/* ------------------------------------------------------------- the Peaks screen */
/* what the alias check found, kept for its source and sample rate */
static struct { int n, ch; double fs; struct { double f; char t[40]; } p[8]; } g_cls;

/* the table: the highest peaks over the threshold (the same two settings as
 * the marker's peak search), past the DC lobe */
static void peak_rows(void)
{
    V.npeaks = 0;
    if (S.view != VW_PEAKS || S.app != APP_SPEC) return;
    int c = V.tr_ch[S.mk_trace[S.mkr - 1] - 1];
    if (c < 0 || c > 1 || !C[c].on) c = main_chan();
    if (!C[c].on) return;
    spm_t s = spm_of(c);
    spm_peak_t list[8];
    double dc = dc_lobe(&s), hi = V.f_hi < V.fmax_avail ? V.f_hi : V.fmax_avail;
    double th = spu_to_v2(S.unit, S.thresh - S.offset, S.rref, 0.5 * pow(127 * A.vpc[c], 2));
    int np = spm_peaks(&s, V.f_lo > dc ? V.f_lo : dc, hi, th, S.excursion, list, 8);
    for (int i = 0; i < np; i++) {
        char f[24];
        const char *note = "";
        fmt_f(f, sizeof f, list[i].f);
        for (int j = 0; j < g_nspurs; j++) if (fabs(g_spurs[j] - list[i].f) < 3 * s.df) note = "the scope's own";
        if (g_cls.ch == c && g_cls.fs == A.fs)
            for (int j = 0; j < g_cls.n; j++) if (fabs(g_cls.p[j].f - list[i].f) < 3 * s.df) note = g_cls.p[j].t;
        char hn[24];
        for (int j = 0; j < V.nalias && !note[0]; j++) if (fabs(V.alias[j].f - list[i].f) < 2 * s.df) {
            snprintf(hn, sizeof hn, "alias of harmonic %d", V.alias[j].h);
            note = hn;
        }
        if (!note[0])
            for (int j = 0; j < V.nharm; j++) if (fabs(V.harm[j].f - list[i].f) < 2 * s.df) {
                if (V.harm[j].h == 1) note = "the signal";
                else { snprintf(hn, sizeof hn, "harmonic %d", V.harm[j].h); note = hn; }
            }
        snprintf(V.peaks[V.npeaks++], sizeof V.peaks[0], "%s\t%s\t%.1f dBc\t%s", f, lvs(list[i].p, 2, 0),
                 10 * log10(list[i].p / list[0].p), note);
    }
}

/* ------------------------------------------------------------- limits / trigger */
static void limits(void)
{
    V.lim_on = S.limit && g_nlim >= 2;
    if (!V.lim_on) return;
    int c = main_chan();
    double fs2 = 0.5 * pow(127 * A.vpc[c], 2);
    int fail = 0;
    for (int i = 0; i < V.npts; i++) {
        double f = V.f_lo + (i + 0.5) * (V.f_hi - V.f_lo) / V.npts;
        int j = 0;
        while (j < g_nlim - 1 && g_lim_f[j + 1] < f) j++;
        if (f < g_lim_f[0] || f > g_lim_f[g_nlim - 1]) { V.lim_hi[i] = V.lim_lo[i] = 0; continue; }
        double t = g_lim_f[j + 1] > g_lim_f[j] ? (f - g_lim_f[j]) / (g_lim_f[j + 1] - g_lim_f[j]) : 0;
        double hi = g_lim_hi[j] + t * (g_lim_hi[j + 1] - g_lim_hi[j]);
        double lo = g_lim_lo[j] + t * (g_lim_lo[j + 1] - g_lim_lo[j]);
        V.lim_hi[i] = (float)spu_to_v2(S.unit, hi - S.offset, S.rref, fs2);
        V.lim_lo[i] = lo > -299 ? (float)spu_to_v2(S.unit, lo - S.offset, S.rref, fs2) : 0;
        float v = V.tr[0][i];
        if (V.tr_on[0] && (v > V.lim_hi[i] || (V.lim_lo[i] > 0 && v < V.lim_lo[i]))) fail = 1;
    }
    V.lim_fail = fail;
    if (fail) V.lim_fails++;
}

/* software trigger after the capture: 1 = show this spectrum */
static int trigger_ok(void)
{
    if (S.trig == TR_FREE) return 1;
    int c = main_chan();
    spm_t s = spm_of(c);
    double fs2 = 0.5 * pow(127 * A.vpc[c], 2);
    double lv = spu_to_v2(S.unit, S.trig_lvl - S.offset, S.rref, fs2);
    if (S.trig == TR_POWER) return spm_band_power(&s, V.f_lo, V.f_hi) >= lv;
    if (S.trig == TR_PEAK) {
        spm_peak_t pk;
        return !spm_extreme(&s, V.f_lo, V.f_hi, 1, &pk) && pk.p >= lv;
    }
    if (S.trig == TR_MASK) return V.lim_fail;
    return 1;
}

/* ------------------------------------------------------------- waterfall, density */
/* the graph row (0 top) of a power in the density picture */
static int dens_row(double v2, int dh)
{
    double L = lvl(v2 > 0 ? v2 : 1e-30);
    double f = spu_is_log(S.unit) ? (S.ref - L) / (S.dbdiv * 10) : 1 - L / (S.ref > 0 ? S.ref : 1);
    int r = (int)lrint(f * (dh - 1));
    return r < 0 ? 0 : r >= dh ? dh - 1 : r;
}

static void wf_density(void)
{
    if (!V.tr_on[0]) return;
    if (S.view != VW_WF) V.wf_n = 0;                     /* only while it is shown: 770 logarithms a row */
    if (S.view != VW_WF && S.view != VW_DENS) return;
    int c = V.tr_ch[0];
    static float hi[SPEC_NPTS], lo[SPEC_NPTS];
    spec_chan_t *ch = &C[c];
    double k0 = (V.f_lo - ch->f0) / ch->df, k1 = (V.f_hi - ch->f0) / ch->df;
    sfft_detect(ch->P, ch->nbins, k0, k1, V.npts, SD_POS, hi);   /* this capture only, not the held trace */
    /* waterfall: a row per capture, 0.5 dB steps over the 127.5 dB below
     * the reference level, its time, and a mark where captures were lost */
    if (!S.wf_pause && S.view == VW_WF) {
        if (!V.wf) V.wf = calloc((size_t)SPEC_WF_ROWS * SPEC_NPTS, 1);
        if (V.wf) {
            /* every row is drawn over one frequency axis: rows of another range would lie */
            static double f_lo, f_hi;
            static int lin = -1;
            if (V.wf_npts != V.npts || f_lo != V.f_lo || f_hi != V.f_hi || lin != spu_is_log(S.unit)) V.wf_n = 0;
            V.wf_npts = V.npts; f_lo = V.f_lo; f_hi = V.f_hi; lin = spu_is_log(S.unit);
            int64_t prev = V.wf_n ? V.wf_t[V.wf_head] : 0;
            /* a gap: the time since the last row is well over the usual
             * (a pause: stopped, frozen, settings changed); the captures
             * the job skips between rows are the duty cycle's business */
            static double row_dt;
            double dt = prev ? (A.t_us - prev) / 1e6 : 0;
            int gap = prev && row_dt > 0 && dt > 2.5 * row_dt;
            if (dt > 0 && dt < 30) row_dt = row_dt > 0 ? row_dt * 0.9 + (dt < 2.5 * row_dt ? dt : row_dt) * 0.1 : dt;
            for (int r = 0; r < S.wf_rows; r++) {
                V.wf_head = (V.wf_head + 1) % SPEC_WF_ROWS;
                uint8_t *row = V.wf + (size_t)V.wf_head * SPEC_NPTS;
                float base = (float)(sui_wf_top(&S) - 127.5);
                V.wf_base[V.wf_head] = base;
                for (int i = 0; i < V.npts; i++) {
                    double q = (sui_wf_level(&S, hi[i]) - base) * 2;
                    row[i] = (uint8_t)(q < 0 ? 0 : q > 255 ? 255 : lrint(q));
                }
                V.wf_t[V.wf_head] = A.t_us;
                V.wf_gap[V.wf_head] = !r && gap;
                if (V.wf_n < SPEC_WF_ROWS) V.wf_n++;
            }
        }
    }
    if (S.view != VW_DENS) return;
    /* density: every pixel the trace passes (between the column's lowest
     * and highest bin, joined to the next column as a line) gets a hit
     * (256, Q8.8); older hits fade with the persistence, measured in
     * wall-clock time (exp(-dt / persistence)); infinite: no fading */
    sfft_detect(ch->P, ch->nbins, k0, k1, V.npts, SD_NEG, lo);
    int dw = V.gw, dh = V.gh;
    if (!V.dens || V.dens_w != dw || V.dens_h != dh) {
        free(V.dens);
        V.dens = calloc((size_t)dw * dh, sizeof *V.dens);
        V.dens_w = dw; V.dens_h = dh; V.dens_ns = 0;
        if (!V.dens) return;
    }
    static int64_t last;
    double dt = last && A.t_us > last ? (A.t_us - last) / 1e6 : 0;
    last = A.t_us;
    if (!S.d_inf && dt > 0 && V.dens_ns > 0) {
        double d = exp(-dt * 1000 / (S.d_pers_ms > 1 ? S.d_pers_ms : 1));
        uint32_t q = (uint32_t)(d * 65536);
        size_t n = (size_t)dw * dh;
        for (size_t i = 0; i < n; i++) if (V.dens[i]) V.dens[i] = (uint32_t)(((uint64_t)V.dens[i] * q) >> 16);
        V.dens_ns *= d;
    }
    int py0 = -1, py1 = -1;
    for (int i = 0; i < V.npts && i < dw; i++) {
        int a = dens_row(hi[i], dh), b = dens_row(lo[i], dh);       /* a: top (higher level) */
        int r0 = a, r1 = b;
        if (py0 >= 0) { if (py1 < r0) r0 = py1; if (py0 > r1) r1 = py0; }   /* reach the previous column */
        uint32_t *col = V.dens + (size_t)i * dh;
        for (int r = r0; r <= r1; r++) if (col[r] < 0xffffff00u) col[r] += 256;
        py0 = a; py1 = b;
    }
    V.dens_ns += 1;
}

/* Color Auto Adjust: the lowest and highest density hue from what is there */
static void dens_auto(void)
{
    if (!V.dens || V.dens_ns <= 0) { toast("Density: nothing collected yet"); return; }
    uint32_t mx = 0, mn = 0xffffffffu;
    size_t n = (size_t)V.dens_w * V.dens_h;
    for (size_t i = 0; i < n; i++) if (V.dens[i]) { if (V.dens[i] > mx) mx = V.dens[i]; if (V.dens[i] < mn) mn = V.dens[i]; }
    if (!mx) return;
    double pmax = mx / (256.0 * V.dens_ns), pmin = mn / (256.0 * V.dens_ns);
    S.d_hi = (int)ceil(pmax * 100); if (S.d_hi > 100) S.d_hi = 100; if (S.d_hi < 1) S.d_hi = 1;
    S.d_lo = (int)floor(pmin * 100); if (S.d_lo >= S.d_hi) S.d_lo = S.d_hi - 1;
    V.dens_pmax = pmax; V.dens_pmin = pmin;
    toast("Density hues %d %% .. %d %%", S.d_lo, S.d_hi);
}

/* zero span: the power at CENTER (RBW) against the time of the record */
static void zero_span(void)
{
    int c = main_chan();
    static float env[16384];
    double dt = 0;
    double rbw = S.rbw > 0 ? S.rbw : A.fs / 100;
    int k = spd_zerospan(g_x[c], g_xn, A.fs, A.vpc[c], S.center, rbw, env, 16384, &dt);
    V.time_n = 0;
    V.nmeas = 0;
    if (k < 4) {
        mline(C_WARN, "Zero span: RBW too narrow for %d samples", g_xn);
        return;
    }
    /* to the display points */
    for (int i = 0; i < V.npts; i++) {
        int a = i * k / V.npts, b = (i + 1) * k / V.npts;
        if (b <= a) b = a + 1;
        float mx = 0;
        for (int j = a; j < b && j < k; j++) if (env[j] > mx) mx = env[j];
        V.time[i] = mx;
    }
    V.time_n = V.npts;
    V.time_span = k * dt;
    /* bursts: on above the half way level (dB) */
    float mx = 0, mn = 1e30f;
    for (int j = 0; j < k; j++) { if (env[j] > mx) mx = env[j]; if (env[j] < mn) mn = env[j]; }
    double th = sqrt((double)mx * (mn > 0 ? mn : mx * 1e-6));
    int on = 0, edges = 0, first_rise = -1, last_rise = -1, rises = 0;
    double on_t = 0, sum = 0, sum_on = 0;
    for (int j = 0; j < k; j++) {
        int o = env[j] > th;
        if (o && !on && j) { rises++; if (first_rise < 0) first_rise = j; last_rise = j; }
        if (o != on && j) edges++;
        on = o;
        sum += env[j];
        if (o) { on_t += dt; sum_on += env[j]; }
    }
    char b1[24];
    fmt_fs(b1, sizeof b1, rbw);
    mline(C_TXT, "Zero span (software, one record)");
    mline(C_DIM, "RBW %s  %.3g s", b1, k * dt);
    mline(C_GOOD, "peak %s  avg %s", lvs(mx, 2, 0), lvs(sum / k, 2, 0));
    if (edges >= 2 && on_t > 0) {
        mline(C_TXT, "on %s  duty %.1f %%", lvs(sum_on / (on_t / dt), 2, 0), 100 * on_t / (k * dt));
        if (rises >= 2) mline(C_TXT, "PRF %.4g Hz", (rises - 1) / ((last_rise - first_rise) * dt));
    }
}

/* ------------------------------------------------------------- EMI */
/* the preset limit at f in V^2 (0: none) */
static double emi_lim_v2(int qp, double f)
{
    double d = sio_emi_limit(S.emilim, qp, f);
    if (isnan(d)) return 0;
    double v = 1e-6 * pow(10, d / 20);
    return v * v;
}

static int cmp_f(const void *a, const void *b)
{
    double x = ((const spec_emisig_t *)a)->f, y = ((const spec_emisig_t *)b)->f;
    return x < y ? -1 : x > y;
}

/* the EMI pre-scan: log-spaced display points from the peak hold and the
 * magnitude average; the signal table from the peak hold's peaks; the
 * quasi-peak of one signal per capture (round robin) from this capture's
 * envelope at the band's RBW, accepted only when the envelope is steady
 * (CW) or repeats at least 20 times in the record */
static void emi_update(void)
{
    int c = main_chan();
    spec_chan_t *ch = &C[c];
    int band = S.emi ? S.emi : EMI_B;
    const semi_band_t *b = semi_band(band);
    V.tr_on[0] = ch->on; V.tr_ch[0] = c;
    for (int t = 1; t < SPEC_TRACES; t++) V.tr_on[t] = 0;
    if (!ch->on || !b || V.f_hi <= V.f_lo * 1.01 || ch->nemi < 1) { V.nemi = 0; return; }
    double flo = V.f_lo, fhi = V.f_hi, lr = log(fhi / flo);
    int n = V.npts;
    for (int i = 0; i < n; i++) {
        double fa = flo * exp(lr * i / n), fb = flo * exp(lr * (i + 1) / n);
        int ka = (int)floor(fa / ch->df + 0.5), kb = (int)floor(fb / ch->df + 0.5);
        if (kb <= ka) kb = ka + 1;
        if (ka < 0) ka = 0;
        if (kb > ch->nbins) kb = ch->nbins;
        float pk = 0, av = 0;
        for (int k = ka; k < kb; k++) {
            if (ch->Pmax[k] > pk) pk = ch->Pmax[k];
            if (ch->Mavg[k] * ch->Mavg[k] > av) av = ch->Mavg[k] * ch->Mavg[k];
        }
        V.tr[0][i] = pk;
        V.emi_avg[i] = av;
        double fc = sqrt(fa * fb);
        V.emi_lim_qp[i] = (float)emi_lim_v2(1, fc);
        V.emi_lim_avg[i] = (float)emi_lim_v2(0, fc);
    }
    /* signals: peaks of the peak hold above the limit minus the margin (or,
     * without a limit, 10 dB above the floor) */
    spm_t m = spm_of(c);
    m.p = ch->Pmax;
    double lo = flo > (m.lobe + 1) * m.df ? flo : (m.lobe + 1) * m.df;
    double fl = spm_floor(&m, lo, fhi);
    static spm_peak_t pk[48];
    int np = spm_peaks(&m, lo, fhi, fl * 10, S.excursion, pk, 48);
    spec_emisig_t old[SPEC_EMI_SIG];
    int nold = V.nemi;
    memcpy(old, V.emi, sizeof old);
    V.nemi = 0;
    for (int i = 0; i < np && V.nemi < SPEC_EMI_SIG; i++) {
        double lq = sio_emi_limit(S.emilim, 1, pk[i].f);
        double pkdb = 20 * log10(sqrt(pk[i].p) / 1e-6);
        if (!isnan(lq) && pkdb < lq - S.emimargin) continue;
        spec_emisig_t *e = &V.emi[V.nemi++];
        memset(e, 0, sizeof *e);
        e->f = pk[i].f;
        e->peak = sqrt(pk[i].p);
        int k = (int)lrint(pk[i].f / ch->df);
        e->cavg = k >= 0 && k < ch->nbins ? ch->Mavg[k] : 0;
        e->lim_qp = lq;
        e->lim_avg = sio_emi_limit(S.emilim, 0, pk[i].f);
        e->qp_ok = 0;
        snprintf(e->why, sizeof e->why, "not measured yet");
        for (int j = 0; j < nold; j++)                   /* keep an earlier QP of the same signal */
            if (fabs(old[j].f - e->f) < 3 * ch->df) { e->qp = old[j].qp; e->qp_ok = old[j].qp_ok; memcpy(e->why, old[j].why, sizeof e->why); }
    }
    qsort(V.emi, (size_t)V.nemi, sizeof V.emi[0], cmp_f);
    if (V.emi_sel >= V.nemi) V.emi_sel = 0;
    /* quasi-peak of one signal */
    if (!V.nemi) return;
    if (!g_semi_ok || g_semi.n != g_xn || g_semi.fs != A.fs || g_semi.bw6 != b->rbw6) {
        if (g_semi_ok) semi_env_free(&g_semi);
        g_semi_ok = !semi_env_init(&g_semi, g_xn, A.fs, b->rbw6);
    }
    int i = g_emi_rr++ % V.nemi;
    spec_emisig_t *e = &V.emi[i];
    if (!g_semi_ok || g_semi.ne < 8) {
        int need = semi_env_min_n(A.fs, b->rbw6);
        e->qp_ok = 0;
        snprintf(e->why, sizeof e->why, "record too short: %d samples needed", need);
        return;
    }
    float *env = malloc((size_t)g_semi.ne * sizeof *env);
    if (!env) return;
    int k = semi_env_run(&g_semi, g_x[c], A.vpc[c], e->f, env, g_semi.ne);
    semi_det_t d;
    if (k >= 8 && !semi_detect(env, k, g_semi.dt, band, &d)) {
        int steady = d.qp_ok && d.periods == 0;
        e->qp_ok = d.qp_ok && (steady || d.periods >= 20);
        e->qp = d.qp;
        if (!d.qp_ok) snprintf(e->why, sizeof e->why, "%.47s", d.why);
        else if (!e->qp_ok) snprintf(e->why, sizeof e->why, "%d repetitions: 20 needed", d.periods);
        else snprintf(e->why, sizeof e->why, steady ? "steady (CW)" : "%d repetitions", d.periods);
    }
    free(env);
}

/* ------------------------------------------------------------- VSA */
static void vsa_update(int fresh)
{
    int64_t t = now_us();
    if (!fresh || (t - g_vsa_us < 1000000 && V.vsa_ok)) return;   /* at most once a second */
    g_vsa_us = t;
    int c = main_chan();
    int n = g_xn > SPEC_VSA_MAXN ? SPEC_VSA_MAXN : g_xn;
    double nsym = A.fs > 0 ? n * S.vrate / A.fs : 0;
    svsa_free(&V.vsa);
    V.vsa_ok = V.vsa_sync = 0;
    char b1[24];
    fmt_fs(b1, sizeof b1, A.fs);
    b1[strcspn(b1, "H")] = 0;                        /* "500 M", for Sa/s */
    if (!C[c].on) { snprintf(V.vsa_why, sizeof V.vsa_why, "CH%d is off", c + 1); return; }
    if (A.fs < 4 * S.vrate) {
        snprintf(V.vsa_why, sizeof V.vsa_why, "%sSa/s is under 4 samples a symbol: use a faster time base", b1);
        return;
    }
    if (nsym < 100) {
        snprintf(V.vsa_why, sizeof V.vsa_why, "%.0f symbols in the capture, 100 needed: use a slower time base or a longer record",
                 nsym);
        return;
    }
    svsa_cfg_t cfg = { .fmt = S.vfmt, .fs = A.fs, .fc = S.vfc, .rsym = S.vrate, .alpha = S.valpha,
                       .max_sym = S.vlen, .sps_eye = 8, .eye_max = 160, .vec_max = 400 };
    int64_t t0 = now_us();
    int rc = svsa_run(&cfg, g_x[c], n, A.vpc[c], &V.vsa);
    V.vsa_ms = (now_us() - t0) / 1e3;
    if (rc) { snprintf(V.vsa_why, sizeof V.vsa_why, "%s", V.vsa.err); return; }
    V.vsa_ok = 1;
    /* the lock check before anything is shown (research 5.6) */
    if (V.vsa.nsym < 100) snprintf(V.vsa_why, sizeof V.vsa_why, "only %d symbols analysed: 100 needed", V.vsa.nsym);
    else if (V.vsa.evm_rms_pct > 30) snprintf(V.vsa_why, sizeof V.vsa_why, "EVM %.1f %%: above 30 %%", V.vsa.evm_rms_pct);
    else if (S.vfmt != SV_16QAM && V.vsa.phase_err_rms_deg > 10)
        snprintf(V.vsa_why, sizeof V.vsa_why, "phase error %.1f deg rms: carrier not stable", V.vsa.phase_err_rms_deg);
    else { V.vsa_sync = 1; V.vsa_why[0] = 0; }
}

/* ------------------------------------------------------------- one update */
static void status_line(void)
{
    char fs[24], rb[24], n[16];
    int c = main_chan();
    snprintf(fs, sizeof fs, "%.4gSa/s", A.fs);
    if (A.fs >= 1e9) snprintf(fs, sizeof fs, "%.3g GSa/s", A.fs / 1e9);
    else if (A.fs >= 1e6) snprintf(fs, sizeof fs, "%.3g MSa/s", A.fs / 1e6);
    else if (A.fs >= 1e3) snprintf(fs, sizeof fs, "%.3g kSa/s", A.fs / 1e3);
    fmt_fs(rb, sizeof rb, C[c].info.rbw);
    double b6 = S.app == APP_EMI && g_plan.seg > 0 ? 2.998 * A.fs / g_plan.seg : 0;
    if (b6 > 0) { char t[24]; fmt_fs(t, sizeof t, b6); snprintf(rb, sizeof rb, "%s (-6 dB)", t); }
    if (g_rec && A.n >= 1000000) snprintf(n, sizeof n, "%.2fM", A.n / 1e6);          /* samples the spectrum is made of */
    else if (g_rec && A.n >= 100000) snprintf(n, sizeof n, "%.0fk", A.n / 1e3);
    else snprintf(n, sizeof n, "%d", g_rec ? A.n : g_plan.n);
    char vbw[32] = "off";
    if (S.vbw > 0) { char t[24]; fmt_fs(t, sizeof t, S.vbw); snprintf(vbw, sizeof vbw, "%s (averaging)", t); }
    snprintf(V.status, sizeof V.status, "%s|%s|%s|%s|N %s%s|RBW %s|VBW %s|%.1f/s|%s",
             V.ext_on ? "EXTENDED" : "NATIVE", g_frozen ? "FROZEN" : A.running ? "RUN" : "STOP",
             S.mode == SM_BOTH ? "CH1+CH2" : S.mode == SM_CH2 ? "CH2" : "CH1", fs, n,
             !g_rec && g_plan.seg < g_plan.n ? "*" : "", rb, vbw, V.fps,
             S.src == SRC_SYNTH ? "SYNTHETIC" : S.src == SRC_RECORD ? "RECORD" : S.src == SRC_FILE ? "FILE" :
             A.decimated ? "INVALID: COMPRESSED" : g_zoom ? "ZOOM" : "LIVE");
    char cf[24], sp[24], st[24], sto[24];
    /* what the graph shows (the settings may ask for more than the samples reach) */
    fmt_f(cf, sizeof cf, S.span > 0 ? (V.f_lo + V.f_hi) / 2 : S.center);
    fmt_fs(sp, sizeof sp, S.span > 0 ? V.f_hi - V.f_lo : 0);
    fmt_fs(st, sizeof st, V.f_lo);
    fmt_fs(sto, sizeof sto, V.f_hi);
    snprintf(V.info[0], sizeof V.info[0], "Center %s|Span %s|%s - %s", cf, sp, st, sto);
    V.clip = (wanted(0) && A.clipped[0]) || (wanted(1) && A.clipped[1]);
    V.warn[0] = 0;
    /* phoenix reads full-rate samples while running only when the screen
     * holds 4000 or fewer; otherwise it gets a compressed screen record
     * (docs/SPECTRUM_KNOWN_LIMITATIONS.md): no spectrum of that is valid */
    if (S.src == SRC_LIVE && A.decimated)
        snprintf(V.warn, sizeof V.warn, "NOT VALID: compressed screen record. Faster time base, or Stop + Source Record");
    else if (S.src == SRC_LIVE && A.interp) {
        char t[24];
        fmt_fs(t, sizeof t, nyq());
        snprintf(V.warn, sizeof V.warn, "phoenix interpolates at this time base: up to %s; 100 ns/div for more samples", t);
    }
    else if (V.clip) snprintf(V.warn, sizeof V.warn, "ADC CLIPPED (CH%d): spurs are the scope's; larger V/div",
                         wanted(0) && A.clipped[0] ? 1 : 2);
    else if (b6 > 0 && semi_band(S.emi ? S.emi : EMI_B) && b6 > 1.2 * semi_band(S.emi ? S.emi : EMI_B)->rbw6) {
        const semi_band_t *bb = semi_band(S.emi ? S.emi : EMI_B);
        char t1[24], t2[24];
        fmt_fs(t1, sizeof t1, b6); fmt_fs(t2, sizeof t2, bb->rbw6);
        snprintf(V.warn, sizeof V.warn, "RBW %s is wider than CISPR's %s: a %d-sample record is needed (Source: Record)",
                 t1, t2, (int)ceil(8 * 0.3748 * A.fs / bb->rbw6));
    }
    else if (S.app == APP_VSA && V.vsa_ok && V.clip) snprintf(V.warn, sizeof V.warn, "ADC clipped: EVM is the scope's");
    else if (S.cal && !g_cal_ok) snprintf(V.warn, sizeof V.warn, "calibration profile %s missing", S.calname);
    else if (S.app == APP_EMI)
        snprintf(V.warn, sizeof V.warn, "dBuV into 50 ohm needs a 50 ohm feed-through (LISN output). Never connect mains");
    else if (S.app != APP_SPEC) V.warn[0] = 0;
    else if (S.unit == SU_DBM || S.unit == SU_WATT)
        snprintf(V.warn, sizeof V.warn, "dBm into %.0f ohm: the input is 1 Mohm, use a %.0f ohm feed-through",
                 S.rref, S.rref);
}

static void write_last(void)
{
    char tmp[64];
    snprintf(tmp, sizeof tmp, "%s.%d", SPEC_LAST, (int)getpid());
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    int c = main_chan();
    fprintf(f, "# dsomod spectrum: the job's last results (spec_job.c)\nPID=%d\nTIME=%ld\nFRAME=%u\nMISSED=%u\n",
            (int)getpid(), (long)time(NULL), A.frame, A.missed);
    fprintf(f, "MODEL=%s\nBW_NOMINAL=%.0f\nFS=%.6g\nFS_ACQ=%.6g\nDECIMATED=%d\nVALID=%d\nN=%d\nSEG=%d\nSAMPLES=%d\n", A.model,
            A.bw_nominal, A.fs, A.fs_acq, A.decimated, !(S.src == SRC_LIVE && A.decimated), g_zoom ? g_zplan.n : g_plan.n,
            g_zoom ? g_zplan.seg : g_plan.seg, g_rec ? A.n : g_xn);
    if (g_rec) fprintf(f, "DEEP=1\nDEPTH=%d\nDECIM=%d\nREAD_MS=%.1f\nCOUNTER=%u,%u\n", A.depth, A.decim, A.read_ms, g_cnt[0], g_cnt[1]);
    fprintf(f, "RBW=%.6g\nDF=%.6g\nENBW_BINS=%.5f\nF_LO=%.6f\nF_HI=%.6f\nFMAX_OK=%.6f\nFMAX=%.6f\nEXT=%d\nUPDATE_S=%.3f\n",
            C[c].info.rbw, C[c].df, C[c].info.enbw_bins, V.f_lo, V.f_hi, V.fmax_ok, f_top(), S.ext, g_upd_dt);
    fprintf(f, "CLIPPED=%d\nRUNNING=%d\nFROZEN=%d\nUNIT=%s\nCAL=%d\nCAL_OK=%d\nLIMIT_FAIL=%d\nLIMIT_FAILS=%d\nSPECTRA=%u\n",
            V.clip, A.running, g_frozen, unit_name(), S.cal, g_cal_ok, V.lim_fail, V.lim_fails, g_spectra);
    for (int m = 0; m < SPEC_MARKERS; m++)
        if (V.mk[m].on) fprintf(f, "MK%d=%.6f,%s\n", m + 1, V.mk[m].f, lvn(V.mk[m].v));
    if (S.view == VW_PEAKS && S.app == APP_SPEC)                  /* frequency, level, dBc, note: tabs between */
        for (int i = 0; i < V.npeaks; i++) fprintf(f, "PK%d=%s\n", i + 1, V.peaks[i]);
    fputs(g_res, f);
    fprintf(f, "APP=%s\nFRAME_MS=%.2f\nREC_S=%.6g\nDUTY=%.6g\nFFT_MS=%.1f\nFIND_MS=%.1f\nDRAW_MS=%.1f\n", SPEC_APP_NAMES[S.app], A.frame_ms, A.rec_s, A.duty,
            g_cost.fft, g_cost.find, g_cost.draw);
    if (S.app == APP_EMI)
        for (int i = 0; i < V.nemi; i++) {
            const spec_emisig_t *e = &V.emi[i];
            fprintf(f, "EMI%d=%.3f,%.2f,", i + 1, e->f, 20 * log10(e->peak / 1e-6));
            if (e->qp_ok) fprintf(f, "%.2f", 20 * log10(e->qp / 1e-6)); else fputs("nm", f);
            fprintf(f, ",%.2f,%s\n", 20 * log10((e->cavg > 1e-12 ? e->cavg : 1e-12) / 1e-6), e->why);
        }
    if (S.app == APP_VSA) {
        fprintf(f, "VSA_SYNC=%d\nVSA_MS=%.1f\n", V.vsa_sync, V.vsa_ms);
        if (V.vsa_ok && V.vsa_sync) {
            const svsa_res_t *r = &V.vsa;
            fprintf(f, "EVM_RMS=%.4f\nEVM_PK=%.4f\nMAG_ERR=%.4f\nPHASE_ERR=%.4f\nFREQ_ERR=%.4f\nCLOCK_ERR_PPM=%.3f\n"
                    "IQ_OFFSET=%.2f\nMER=%.3f\nQUAD_ERR=%.4f\nGAIN_IMB=%.4f\nRHO=%.6f\nSYMBOLS=%d\nFC=%.3f\n",
                    r->evm_rms_pct, r->evm_pk_pct, r->mag_err_rms_pct, r->phase_err_rms_deg, r->freq_err_hz,
                    r->clock_err_ppm, r->iq_offset_db, r->mer_db, r->quad_err_deg, r->gain_imb_db, r->rho, r->nsym,
                    r->fc_found);
        } else fprintf(f, "VSA_WHY=%s\n", V.vsa_why);
    }
    if (S.app == APP_TG)
        fprintf(f, "TG_RUNNING=%d\nTG_DONE=%d\nTG_N=%d\nTG_MAX_DB=%.3f\nTG_FMAX=%.3f\nTG_BW3_LO=%.3f\nTG_BW3_HI=%.3f\n"
                "TG_FAILS=%d\nTG_SWEEPS=%d\nTG_PASSES=%d\nTG_MSG=%s\n", g_tg.running, g_tg.done, g_tg.n, g_tg.max_db,
                g_tg.f_max, g_tg.bw3_lo, g_tg.bw3_hi, g_tg.fails_last, g_tg.sweeps, g_tg.passes, g_tg.msg);
    for (int i = 0; i < V.nmeas; i++) fprintf(f, "LINE%d=%s\n", i, V.meas[i]);
    fprintf(f, "STATUS=%s\n", V.status);
    if (fclose(f) || rename(tmp, SPEC_LAST)) unlink(tmp);
    sio_save_trace(SPEC_TRACE, &S, &V);
}

/* choice lists that depend on the acquisition (menuext.c units_from) */
static void write_menu_lists(void)
{
    static double last_fs, last_span;
    int c = main_chan();
    if (A.fs == last_fs && S.span == last_span) return;
    last_fs = A.fs; last_span = S.span;
    char tmp[64];
    snprintf(tmp, sizeof tmp, "%s.%d", SPEC_MENU, (int)getpid());
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    /* RBW: what the record allows: the whole record, then halves (Welch); a
     * band's record is made as long as the RBW wants it */
    double enbw = enbw_of(S.win);
    fputs("RBW_UNITS=Auto", f);
    char vals[512] = "0";
    int seg = g_xn > 0 ? g_xn : 4096;
    if (g_zoom) seg = (int)(A.fs * enbw * 700 / (S.span > 0 ? S.span : 1));
    for (int k = 0; k < 8 && seg >= 64 && A.fs > 0; k++, seg /= 2) {
        double r = enbw * A.fs / seg;
        char b[24];
        fmt_fs(b, sizeof b, r);
        fprintf(f, ",%s", b);
        size_t L = strlen(vals);
        snprintf(vals + L, sizeof vals - L, ",%.6g", r * 1.0001);
    }
    fprintf(f, "\nRBW_VALUES=%s\n", vals);
    /* channel bandwidths: fractions of the span */
    fputs("CHBW_UNITS=", f);
    double fr[] = { 0.02, 0.05, 0.1, 0.2, 0.5 };
    char v2[256] = "";
    for (int i = 0; i < 5; i++) {
        char b[24];
        fmt_fs(b, sizeof b, S.span * fr[i]);
        fprintf(f, "%s%s", i ? "," : "", b);
        size_t L = strlen(v2);
        snprintf(v2 + L, sizeof v2 - L, "%s%.6g", i ? "," : "", S.span * fr[i]);
    }
    fprintf(f, "\nCHBW_VALUES=%s\n", v2);
    (void)c;
    if (fclose(f) || rename(tmp, SPEC_MENU)) unlink(tmp);
}

/* ------------------------------------------------------------- settings changes */
static void load_aux(void)
{
    g_cal_ok = S.cal && S.calname[0] && !sio_load_cal(S.calname, &g_cal, NULL, 0);
    g_nlim = sio_load_limit(SPEC_LIMIT, g_lim_f, g_lim_hi, g_lim_lo, 128);
    g_nspurs = sio_load_spurs(SPEC_SPURMAP, g_spurs, 64);
}

static void state_write(void)
{
    spec_save(&S, SPEC_STATE);
}

/* 10 dBm, or the same level in the unit in use */
static void ref_usual(void)
{
    S.ref = S.unit == SU_DBFS ? 0 : S.unit == SU_DBM ? 10 : ref_over(0.99 * spu_to_v2(SU_DBM, 10, S.rref, 1));
}

static void app_enter(const spec_set_t *old)
{
    /* the generator and EMI screens have their own scale: the spectrum's comes back after them */
    static struct { int have, unit; double ref, dbdiv; } sp;
    if (old->app == APP_SPEC) { sp.have = 1; sp.unit = old->unit; sp.ref = old->ref; sp.dbdiv = old->dbdiv; }
    else if (S.app == APP_SPEC && S.unit == old->unit && S.ref == old->ref && S.dbdiv == old->dbdiv) {   /* not a preset's own */
        if (sp.have) { S.unit = sp.unit; S.ref = sp.ref; S.dbdiv = sp.dbdiv; }
        else if (old->app == APP_TG) ref_usual();
    }
    if (old->app == APP_SPEC && S.app != APP_SPEC && g_depth_changed) deep_put_back();   /* the others have their own ways */
    if (old->app == APP_TG && g_tg.running) stg_stop(&g_tg, &A);
    if (S.app == APP_EMI) {
        /* dBuV, the band's range; 100 dBuV at the top */
        S.unit = SU_DBUV; S.ref = 100; S.dbdiv = 10; S.trace[0] = TM_WRITE;
        toast("EMI pre-scan: pre-compliance only, not a CISPR 16-1-1 receiver");
    }
    if (S.app == APP_TG) {
        char why[96];
        S.ref = 10; S.dbdiv = 10;
        if (!stg_available(&A, why, sizeof why)) toast("Tracking generator: %s", why);
        else sio_load_tgnorm(SPEC_TGNORM, &g_tg);
    }
    if (S.app == APP_VSA) g_vsa_us = 0;
    state_write();
}

/* Range > 500 MHz (EXT): 1 GSa/s needs the other channel off. It is switched
 * off here and comes back with the range, the input, or at the end. With
 * both inputs analysed the range ends at 250 MHz. */
static void clamp_freq(void);
static int g_ch_off;                                     /* the channel that was switched off, 1 or 2 */

static void other_channel(void)
{
    int other = !S.ext || S.src != SRC_LIVE || S.mode == SM_BOTH || S.mode == SM_OFF ? 0 : S.mode == SM_CH1 ? 2 : 1;
    if (g_ch_off && g_ch_off != other) {
        setf(":CHANnel%d:DISPlay ON", g_ch_off);
        A.on[g_ch_off - 1] = 1;
        g_ch_off = 0;
        g_meta_us = 0;
    }
    if (!other || !A.on[other - 1] || !A.on[2 - other]) return;
    setf(":CHANnel%d:DISPlay OFF", other);
    A.on[other - 1] = 0;
    g_ch_off = other;
    g_meta_us = 0;
    toast("CH%d is off meanwhile: 1 GSa/s needs one channel", other);
}

static void range_changed(void)
{
    other_channel();
    S.span = S.ext || A.bw_nominal <= 0 ? 500e6 : A.bw_nominal;
    clamp_freq();                                        /* (f_reach: what this rate can show) */
    S.center = S.span / 2;
    g_faster = 1;
    state_write();
    if (S.ext && S.mode == SM_BOTH) toast("CH1+CH2: up to 250 MHz; 500 MHz with one input");
}

static void reload_state(void)
{
    spec_set_t old = S;
    int fd = open(SPEC_STATE ".lock", O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (fd >= 0) flock(fd, LOCK_EX);
    spec_load(&S, SPEC_STATE);
    if (fd >= 0) close(fd);
    if (old.win != S.win || old.det != S.det || old.rbw != S.rbw || old.mode != S.mode || old.unit != S.unit ||
        old.profile != S.profile || old.src != S.src || memcmp(old.trace, S.trace, sizeof S.trace) || old.dc != S.dc)
        traces_reset();
    if (old.cal != S.cal || strcmp(old.calname, S.calname) || old.limit != S.limit) load_aux();
    if (old.span != S.span || old.center != S.center) g_faster = 1;
    if (old.ref != S.ref || old.dbdiv != S.dbdiv || old.unit != S.unit) g_fit = 0;
    if (old.span != S.span || old.center != S.center || old.ref != S.ref || old.dbdiv != S.dbdiv ||
        old.view != S.view || old.emi != S.emi || old.app != S.app) traces_reset();
    if (old.app != S.app) app_enter(&old);
    if (old.ext != S.ext) range_changed();
    else if (old.mode != S.mode || old.src != S.src) other_channel();
}

/* the time base for a span: the slowest of phoenix's 1-2-5 steps whose
 * sample rate still covers the span's top (samples on screen: as now). It
 * gets faster only for a range somebody asked for (a knob, a setting): the
 * analyzer opens with the whole range of the scope's own time base, and the
 * settings say more than that then (g_faster) */
static void auto_acq(void)
{
    if (!S.autoacq || S.src != SRC_LIVE || A.fs <= 0 || A.tdiv <= 0 || S.span <= 0 || deep_on()) return;
    double stop = S.center + S.span / 2;
    double pts = A.fs * SPEC_DIVS_H * A.tdiv;            /* samples on the screen */
    if (pts < 100) return;
    if (A.fs_acq > 0 && pts < 3850) pts = 3850;          /* fast time bases show a part of the record */
    double best = 0, fmax = two_channels() ? 500e6 : 1e9;
    if (stop > nyq() * 1.001 ? !g_faster : 0) return;
    double need = stop * 1.02;                           /* (the whole range: up to half the highest rate) */
    if (need > fmax * 0.499) need = fmax * 0.499;
    static const double steps[] = { 1, 2, 5 };
    for (int e = -9; e <= 1; e++)
        for (int i = 0; i < 3; i++) {
            double td = steps[i] * pow(10, e);
            double fs = pts / (SPEC_DIVS_H * td);
            if (fs > fmax) fs = fmax;                    /* faster time bases keep the highest rate */
            if (fs / 2 >= need && td > best) best = td;
        }
    if (best > 0 && fabs(best / A.tdiv - 1) > 0.01) {
        if (!g_tdiv_changed) { g_saved_tdiv = A.tdiv; g_tdiv_changed = 1; }
        setf(":TIMebase:SCALe %g", best);
        A.tdiv = best;
        traces_reset();
        g_meta_us = 0;                                   /* ask again soon */
    }
}

/* The other screens take phoenix's own samples of the screen, and with a deep
 * memory those are a compressed picture nothing can be worked out from: 4000
 * points then, at a time base whose rate the screen can use. What it was
 * comes back with the other settings */
static void apps_acq(void)
{
    static int app = APP_SPEC, emi;
    static double rate;
    int other = S.app != app || S.emi != emi || S.vrate != rate;     /* another screen or band: its own time base */
    if (S.app == APP_SPEC || S.src != SRC_LIVE || !S.autoacq || !A.running) return;
    if (!(A.decimated && A.depth > 4000) && !(other && g_depth_changed && A.depth == 4000)) return;
    app = S.app; emi = S.emi; rate = S.vrate;
    double need = 0, td = A.tdiv;
    if (S.app == APP_EMI) { const semi_band_t *b = semi_band(S.emi ? S.emi : EMI_B); if (b) need = 2.2 * b->f_hi; }
    else if (S.app == APP_VSA) need = fmax(8 * S.vrate, 2.5 * (S.vfc > 0 ? S.vfc + S.vrate : S.vrate));
    if (need > 0) {
        double most = two_channels() ? 500e6 : 1e9;
        if (need > most) need = most;
        td = step125(4000 / (SPEC_DIVS_H * need) * 1.001, 0);      /* the next step down: that rate or more */
    }
    deep_set(4000, td);
    traces_reset();
}

/* ------------------------------------------------------------- keys */
static double step125(double v, int up)
{
    double e = pow(10, floor(log10(v) + 1e-9)), m = v / e;
    double steps[] = { 1, 2, 5, 10 };
    if (up) { for (int i = 0; i < 4; i++) if (steps[i] > m * 1.001) return steps[i] * e; return 20 * e; }
    for (int i = 3; i >= 0; i--) if (steps[i] < m * 0.999) return steps[i] * e;
    return 0.5 * e;
}

/* volts and watts have no dB/div: both knobs move the top, 1 uV (W) to 200 */
static double ref_step(int up)
{
    double r = step125(S.ref > 0 ? S.ref : 1, up);
    return r < 1e-6 ? 1e-6 : r > 200 ? 200 : r;
}

static void clamp_freq(void)
{
    if (S.app != APP_SPEC) return;                       /* the other screens' sample rates say nothing about it */
    double top = A.fs > 0 ? f_reach() : 500e6;
    if (S.span > top) S.span = top;
    if (S.span < 0) S.span = 0;
    if (S.center < 0) S.center = 0;
    if (S.center > top) S.center = top;
}

/* what to keep in view while nobody chose a centre: the marker, else the
 * signal, else the strongest peak (13 dB over the mean: not the noise's highest bin) */
static int aim_at(double lo, double hi, double *f)
{
    int m = S.mkr - 1;
    if (V.mk[m].on && S.mk_f[m] >= lo && S.mk_f[m] <= hi) { *f = S.mk_f[m]; return 1; }
    int c = V.tr_ch[S.mk_trace[m] - 1];
    if (!C[c].on) return 0;
    double f1 = signal_f(c);
    if (f1 >= lo && f1 <= hi) { *f = f1; return 1; }     /* the signal, not its highest harmonic */
    spm_t s = spm_of(c);
    double dc = dc_lobe(&s);
    spm_peak_t pk;
    if (lo < dc) lo = dc;
    if (hi - lo < 20 * s.df || spm_extreme(&s, lo, hi, 1, &pk)) return 0;
    if (pk.p < 20 * spm_band_power(&s, lo, hi) / ((hi - lo) / s.df)) return 0;
    *f = pk.f;
    return 1;
}

/* a peak, 13 dB over the noise, near the middle of a span about the centre */
static int centre_holds(double span)
{
    int c = V.tr_ch[S.mk_trace[S.mkr - 1] - 1];
    if (!C[c].on) return 0;
    spm_t s = spm_of(c);
    double dc = dc_lobe(&s), lo = S.center - 0.4 * span, hi = S.center + 0.4 * span;
    spm_peak_t pk;
    if (lo < dc) lo = dc;
    if (lo < s.f0) lo = s.f0;
    return hi - lo > 4 * s.df && !spm_extreme(&s, lo, hi, 1, &pk) && pk.p > 20 * spm_floor(&s, V.f_lo, V.f_hi);
}

/* the span knob narrows and widens about the centre. From the whole range on,
 * as long as nobody else sets the centre, that would lose a signal away from
 * the middle (a 1 kHz tone in 0 to 250 kHz with the first step): the view
 * follows the signal then, up to the edges of the range. A centre somebody
 * set stays, as long as there is something at it */
static double g_aimed = -1;                            /* the centre span_knob() set last */
static int aimed(void) { return g_aimed > 0 && fabs(S.center - g_aimed) <= 1e-6 * S.center; }  /* (the file rounds it) */

static void span_knob(int wider)
{
    freq_range();
    double lo = V.f_lo, hi = V.f_hi, top = f_reach(), f;
    if (S.span <= 0) { if (wider) S.span = 1e3; return; }
    int ours = aimed();
    int whole = !ours && lo <= 0 && hi >= f_top() * 0.999;
    if (whole && S.span > hi - lo) S.span = hi - lo;
    if (whole) S.center = (lo + hi) / 2;               /* of what is shown; the setting can lie past the edges */
    S.span = step125(S.span, wider);
    g_faster = 1;
    int held = !whole && !ours && (wider || centre_holds(S.span));
    if (!wider && !held && aim_at(lo, hi, &f)) S.center = f;
    else if (!whole && !ours) return;
    if (S.span > top) S.span = top;
    if (S.center > top - S.span / 2) S.center = top - S.span / 2;
    if (S.center < S.span / 2) S.center = S.span / 2;
    g_aimed = S.center;
}

/* the view is the signal's (Auto, the span knob): it goes where the signal
 * goes, with the marker that is on it */
static void follow(void)
{
    static double was;
    static int moved;
    double f = signal_f(V.tr_ch[0]), old = was, in = 0.03 * (V.f_hi - V.f_lo);
    was = f;
    if (!(f > 0) || !aimed() || S.span <= 0 || (f > V.f_lo + in && f < V.f_hi - in)) { moved = 0; return; }
    if (fabs(f - old) > 0.02 * f || ++moved < 2) return;        /* it is there to stay */
    moved = 0;
    double mid = f, top = f_reach();
    if (mid > top - S.span / 2) mid = top - S.span / 2;
    if (mid < S.span / 2) mid = S.span / 2;
    if (fabs(mid - S.center) < 0.02 * S.span) return;    /* the edge of the range */
    int m = S.mkr - 1;
    if (S.mk_mode[m] == MK_NORMAL && g_mk_sig > 0 && fabs(S.mk_f[m] - g_mk_sig) < 1e-6 * g_mk_sig) S.mk_f[m] = g_mk_sig = f;
    S.center = g_aimed = mid;
    traces_reset();
    state_write();
}

/* the position knob moves the centre of what is shown */
static void center_knob(double by)
{
    freq_range();
    if (S.span > V.f_hi - V.f_lo && V.f_lo <= 0 && V.f_hi >= f_top() * 0.999) {
        S.span = V.f_hi - V.f_lo;
        S.center = (V.f_lo + V.f_hi) / 2;
    }
    S.center += by;
    g_faster = 1;
}

/* the whole range: the scope's bandwidth, or, when the settings do not follow
 * the span, what the time base from before the analyzer reaches */
static void full_span(void)
{
    if (deep_free()) g_faster = 1;                       /* (the settings come back when the analyzer closes) */
    else if (g_depth_changed) { deep_put_back(); g_meta_us = 0; }
    else if (g_tdiv_changed && g_saved_tdiv > 0) {
        setf(":TIMebase:SCALe %g", g_saved_tdiv);
        A.tdiv = g_saved_tdiv;
        g_meta_us = 0;
    }
    if (!deep_free()) g_tdiv_changed = g_faster = 0;
    g_aimed = -1;
    S.span = f_reach();
    S.center = S.span / 2;
}

/* Auto: the signal in the middle of a span of about a third of its frequency;
 * the second press: it and its harmonics, from 0 to the tenth */
static void auto_tune(void)
{
    int m = S.mkr - 1, c = main_chan();
    double f = signal_f(c), top = f_reach();
    char b[24];
    if (!(f > 0)) {                                     /* none in what there is: the highest of everything */
        S.center = f_top() / 2; S.span = f_top();
        freq_range();
        peak_to(m, 0, PK_HIGHEST);
        if (S.mk_mode[m] == MK_OFF) { toast("Auto: no signal found"); return; }
        f = S.mk_f[m];
    }
    g_faster = 1;
    double near = step125(f / 5 > 100 ? f / 5 : 100, 1);
    int there = fabs(S.center - f) < 0.02 * f && fabs(S.span / near - 1) < 0.01;
    fmt_fs(b, sizeof b, f);
    if (there) {
        S.span = 10.5 * f;
        if (S.span > top) S.span = top;
        S.center = S.span / 2;
        toast("Auto: %s and its harmonics", b);
    } else {
        S.center = f; S.span = near;
        toast("Auto: the signal, %s. Again: its harmonics", b);
    }
    S.mk_f[m] = f;
    if (S.mk_mode[m] == MK_OFF) S.mk_mode[m] = MK_NORMAL;
    g_mk_sig = f;
    g_aimed = S.center;
    double v = g_sig.top > g_sig.v2 ? g_sig.top : g_sig.v2;
    /* too slow for the spectrum there is: as high as the record's extremes allow */
    if (!(g_sig.v2 > 0) && g_rec) v = 0.5 * pow((g_rec->hi[c] - g_rec->lo[c]) / 2.0 * A.vpc[c], 2);
    if (v > 0) S.ref = spu_is_log(S.unit) ? ceil(lvl(v) / 5) * 5 + 5 : ref_over(v);
    fit_for(3);                                         /* and dB/div, when the new range is there */
}

static void key(int code, int value)
{
    int m = S.mkr - 1;
    double div = (V.f_hi - V.f_lo) / 10;
    int lin = S.app == APP_SPEC && !spu_is_log(S.unit);
    if (code >= 29 && code <= 36 && value != 1) return;   /* presses: act on the press only */
    if (code >= 37 && value != 0) return;                 /* a detent: the panel sends only a 0, the web page a 1 first */
    if (code == 19 && value != 1) return;
    if (S.app == APP_EMI && (code == 43 || code == 44)) {                     /* level: the signal */
        if (V.nemi) V.emi_sel = (V.emi_sel + (code == 43 ? 1 : V.nemi - 1)) % V.nemi;
        return;
    }
    if (S.app != APP_SPEC && (code == 51 || code == 52 || code == 36 || code == 41 || code == 42 || code == 31 ||
                              code == 19 || code == 43 || code == 44 || code == 32))
        return;                                       /* frequency keys belong to the spectrum */
    if ((code >= 37 && code <= 40) || (code >= 47 && code <= 50) || code == 29 || code == 30) g_fit = 0;      /* the user's own scale */
    switch (code) {
    case 51: span_knob(0); break;                                            /* tbase+ (clockwise) : narrower */
    case 52: span_knob(1); break;                                            /* tbase- : wider */
    case 36: full_span(); break;                                             /* tbase push */
    case 41: center_knob(div > 0 ? div / 5 : 1e3); break;                    /* hpos+ */
    case 42: center_knob(div > 0 ? -div / 5 : -1e3); break;
    case 31:
        if (!V.mk[m].on) peak_to(m, 0, PK_SIGNAL);
        S.center = S.mk_f[m];
        g_faster = 1;
        break;
    case 47: case 49:                                                            /* chNscale+ */
        if (lin) S.ref = ref_step(1); else S.dbdiv = S.dbdiv >= 20 ? 20 : step125(S.dbdiv, 1);
        break;
    case 48: case 50: if (lin) S.ref = ref_step(0); else S.dbdiv = S.dbdiv <= 1 ? 1 : step125(S.dbdiv, 0); break;
    case 37: case 39: S.ref = lin ? ref_step(1) : S.ref + (S.dbdiv >= 5 ? 5 : 1); break;      /* chNpos+ */
    case 38: case 40: S.ref = lin ? ref_step(0) : S.ref - (S.dbdiv >= 5 ? 5 : 1); break;
    case 29: {                                                                   /* ch1pos push: peak to ref */
        if (V.mk[m].on) S.ref = ref_over(V.mk[m].v);
        else { peak_to(m, 0, PK_SIGNAL); S.ref = ref_over(trace_at(S.mk_trace[m] - 1, S.mk_f[m])); }
        break;
    }
    case 30: ref_usual(); S.dbdiv = 10; break;
    case 35: case 34: break;
    case 43: case 44: {                                                          /* level: the marker */
        if (S.mk_mode[m] == MK_OFF) { S.mk_mode[m] = MK_NORMAL; S.mk_f[m] = S.center; }
        double st = (V.f_hi - V.f_lo) / (V.npts > 0 ? V.npts : 700);
        S.mk_f[m] += code == 43 ? st : -st;
        break;
    }
    case 32: peak_key(m); break;                                            /* level push: peak */
    case 19: auto_tune(); break;                                                 /* Auto */
    default: return;
    }
    clamp_freq();
    traces_reset();
    state_write();
}

/* ----------------------------------------------------------- the mouse */
/* On the graph: a click puts the marker there, on the peak that is close; the
 * wheel narrows and widens the span about the pointer; a drag moves what is
 * shown; a double click shows the whole range. EMI: a click chooses the
 * nearest signal. Everywhere else, and with the right button, the mouse
 * presses phoenix's keys as without the analyzer (ptrd.c). */
static mouse_t g_mouse;

static double part_at(int x) { return (x - V.gx) / (double)(V.gw > 1 ? V.gw - 1 : 1); }
static double freq_at(int x) { return V.f_lo + part_at(x) * (V.f_hi - V.f_lo); }

/* what is shown stays between 0 and the end of the range */
static void in_range(void)
{
    double top = f_reach();
    if (S.center > top - S.span / 2) S.center = top - S.span / 2;
    if (S.center < S.span / 2) S.center = S.span / 2;
    g_aimed = -1;                                        /* (the place is somebody's choice now: follow()) */
    g_faster = 1;
    freq_range();
}

/* the peak within a few pixels of f, else f */
static double peak_by(double f)
{
    int c = V.tr_ch[S.mk_trace[S.mkr - 1] - 1];
    if (!C[c].on || V.gw < 2 || S.span <= 0) return f;
    spm_t s = spm_of(c);
    double near = 7 * (V.f_hi - V.f_lo) / V.gw;
    if (near < 2 * s.df) near = 2 * s.df;
    spm_peak_t pk;
    if (spm_extreme(&s, f - near, f + near, 1, &pk) || fabs(pk.f - f) > near - s.df / 2 || pk.p < 10 * spm_floor(&s, V.f_lo, V.f_hi)) return f;
    return pk.f;
}

static void marker_at(double f)
{
    int m = S.mkr - 1;
    f = peak_by(f);
    S.mk_f[m] = f < 0 ? 0 : f;
    if (S.mk_mode[m] == MK_OFF) S.mk_mode[m] = MK_NORMAL;
}

static void zoom_at(int x, int wider)
{
    double f = peak_by(freq_at(x)), part = part_at(x), span = S.span;      /* (a peak stays under the pointer) */
    if (span <= 0) { if (wider) key(52, 0); return; }    /* (zero span) */
    if (span > V.f_hi - V.f_lo) span = V.f_hi - V.f_lo;
    span = step125(span, wider);
    if (wider && span >= f_reach()) { full_span(); freq_range(); return; }
    S.span = span;
    S.center = f - (part - 0.5) * span;
    in_range();
}

static int clicks(void)                                  /* 1: something changed */
{
    static double held;                                  /* the frequency that was taken hold of */
    static int from, moved;
    static int64_t tried;
    ptr_ev_t e;
    int id, twice, any = 0, view = 0;
    if (g_mouse.fd <= 0) {                               /* (usbkeys may start later, or again) */
        if (now_us() - tried < 3000000) return 0;
        tried = now_us();
        if (mouse_open(&g_mouse, 0, 0, 0, 0, PTR_PLOT | PTR_NORIGHT)) return 0;
    }
    while (mouse_read(&g_mouse, &e, &id, &twice)) {
        int in = e.x >= V.gx && e.x < V.gx + V.gw && e.y >= V.gy && V.f_hi > V.f_lo;
        if (S.app == APP_EMI) {
            double a = log(V.f_lo > 0 ? V.f_lo : 1e3), b = log(V.f_hi > 1e3 ? V.f_hi : 1e4), best = 40;
            if (e.type != PTR_DOWN || e.btn != PTR_LEFT) continue;
            for (int i = 0; i < V.nemi; i++) {
                double d = fabs(V.gx + (log(V.emi[i].f) - a) / (b - a) * (V.gw - 71) - e.x);      /* (emi_view()'s place) */
                if (d < best) { best = d; V.emi_sel = i; any = 1; }
            }
            continue;
        }
        if (S.app != APP_SPEC) continue;
        if (e.type == PTR_WHEEL) {
            if (e.hwheel) { center_knob(e.hwheel * (V.f_hi - V.f_lo) / 10); in_range(); view = 1; }
            if (in) for (int n = abs(e.wheel); n > 0; n--) { zoom_at(e.x, e.wheel < 0); view = 1; }
        } else if (e.type == PTR_DOWN && e.btn == PTR_LEFT) {
            moved = !in;
            from = e.x;
            held = freq_at(e.x);
            if (in && twice) { full_span(); freq_range(); view = moved = 1; }
        } else if (e.type == PTR_MOVE && (e.btn & PTR_LEFT)) {
            if (!moved && abs(e.x - from) > 5) moved = 2;
            if (moved != 2 || S.span <= 0) continue;
            S.span = V.f_hi - V.f_lo;                    /* (the whole range may be less than was set) */
            S.center = (V.f_lo + V.f_hi) / 2 + held - freq_at(e.x);
            in_range();
            view = 1;
        } else if (e.type == PTR_UP && e.btn == PTR_LEFT && !moved) { marker_at(held); any = 1; }
    }
    if (view) { clamp_freq(); traces_reset(); }
    if (view || any) state_write();
    return view || any;
}

/* ------------------------------------------------------------- actions */
static void act(const char *line)
{
    char a[32] = "", arg[96] = "";
    sscanf(line, "%31s %95[^\n]", a, arg);
    int m = S.mkr - 1, c = main_chan();
    char path[128], err[160];
    if (!strcmp(a, "peak")) peak_key(m);
    else if (!strcmp(a, "highest")) peak_to(m, 0, PK_HIGHEST);
    else if (!strcmp(a, "next")) peak_to(m, S.mk_f[m], PK_LOWER);
    else if (!strcmp(a, "next-left")) peak_to(m, S.mk_f[m], PK_PREV);
    else if (!strcmp(a, "next-right")) peak_to(m, S.mk_f[m], PK_NEXT);
    else if (!strcmp(a, "min")) peak_to(m, 0, PK_MIN);
    else if (!strcmp(a, "auto")) { auto_tune(); traces_reset(); }
    else if (!strcmp(a, "mkr-center")) { if (S.mk_mode[m]) S.center = S.mk_f[m]; }
    else if (!strcmp(a, "mkr-ref")) { if (S.mk_mode[m]) S.ref = ref_over(V.mk[m].v); }
    else if (!strcmp(a, "mkr-span")) {                       /* the span between the marker and its reference */
        int r = S.mk_ref[m] - 1;
        if (S.mk_mode[m] && S.mk_mode[r] && r != m) { S.center = (S.mk_f[m] + S.mk_f[r]) / 2; S.span = fabs(S.mk_f[m] - S.mk_f[r]) * 1.2; }
    }
    else if (!strcmp(a, "all-off")) for (int i = 0; i < SPEC_MARKERS; i++) S.mk_mode[i] = MK_OFF;
    else if (!strcmp(a, "counter")) {
        if (!S.mk_mode[m] || !C[c].on) toast("Counter: put a marker on a signal first");
        else {
            double unc, f;
            if (g_zoom) {                                /* a longer look than the samples: the band's peak */
                spm_t s = spm_of(c);
                spm_peak_t pk;
                double rbw = C[c].info.rbw;
                if (spm_extreme(&s, S.mk_f[m] - 2 * rbw, S.mk_f[m] + 2 * rbw, 1, &pk)) { toast("Counter: the marker is off the screen"); return; }
                f = pk.f;
                unc = rbw * sqrt(spm_floor(&s, V.f_lo, V.f_hi) / pk.p);
                if (unc < 0.005 * rbw) unc = 0.005 * rbw;
            } else f = spd_counter(g_x[c], g_xn, A.fs, S.mk_f[m], &unc);
            S.mk_f[m] = f;
            toast("Counter M%d: %.10g Hz +-%.2g (record %d samples; the sample clock's error adds)", m + 1, f, unc, g_zoom ? A.n : g_xn);
        }
    }
    else if (!strcmp(a, "harmonic-markers")) {
        peak_to(0, 0, PK_SIGNAL);
        for (int h = 2; h <= SPEC_MARKERS; h++) {
            double f = S.mk_f[0] * h;
            for (int i = 0; i < V.nharm; i++) if (V.harm[i].h == h) f = V.harm[i].f;
            S.mk_mode[h - 1] = f <= V.fmax_avail ? MK_NORMAL : MK_OFF;
            S.mk_f[h - 1] = f;
            S.mk_trace[h - 1] = S.mk_trace[0];
        }
    }
    else if (!strcmp(a, "freeze")) { g_frozen = !g_frozen; toast(g_frozen ? "Spectrum frozen" : "Spectrum live"); }
    else if (!strcmp(a, "single")) { g_single = 1; g_frozen = 0; }
    else if (!strcmp(a, "clear")) traces_reset();
    else if (!strcmp(a, "store-ref")) {
        memcpy(V.ref_tr, V.tr[0], sizeof V.ref_tr);
        V.ref_on = 1;
        if (!sio_save_trace(SPEC_REFFILE, &S, &V)) toast("Reference trace stored");
    }
    else if (!strcmp(a, "ref-off")) V.ref_on = 0;
    else if (!strcmp(a, "ref-on")) V.ref_on = 1;
    else if (!strcmp(a, "save")) {
        if (!sio_usb_name("dsomod_spec", "csv", path, sizeof path) && !sio_save_csv(path, &S, &A, &C[c], c)) {
            char js[140];
            snprintf(js, sizeof js, "%.*s.json", (int)(strlen(path) - 4), path);
            sio_save_json(js, &S, &A, &V);
            toast("Saved %s (+ .json)", path + sizeof USB_ROOT);
        } else toast("Save: no USB stick");
    }
    else if (!strcmp(a, "sigmf")) {
        if (sio_usb_name("dsomod_iq", "sigmf-meta", path, sizeof path)) { toast("SigMF: no USB stick"); return; }
        path[strlen(path) - strlen(".sigmf-meta")] = 0;
        if (sio_save_sigmf(path, &A, g_x[c], g_xn, c, A.vpc[c], err, sizeof err)) toast("SigMF: %s", err);
        else toast("Saved %s.sigmf-data/-meta", path + sizeof USB_ROOT);
    }
    else if (!strcmp(a, "baseline")) {
        spm_t s = spm_of(c);
        spm_imd_t r;
        s.fmax = V.fmax_ok;
        if (!spm_imd(&s, 0, 0, &r)) { g_baseline_imd3 = r.imd3_dbc; toast("IMD baseline %.1f dBc stored", r.imd3_dbc); }
        else toast("Baseline: two tones from the generator straight into the scope first");
    }
    else if (!strcmp(a, "spurmap")) {
        /* the scope's own spurs with the input terminated: every peak 10 dB
         * above the floor becomes an "internal spur" */
        spm_t s = spm_of(c);
        double fl = spm_floor(&s, V.f_lo, V.f_hi);
        spm_peak_t list[64];
        int np = spm_peaks(&s, V.f_lo, V.f_hi, fl * 10, 6, list, 64);
        FILE *f = fopen(SPEC_SPURMAP, "w");
        if (f) {
            fprintf(f, "# dsomod spectrum: internal spurs, input terminated (frequency Hz, level V^2)\n");
            for (int i = 0; i < np; i++) fprintf(f, "%.3f,%.4g\n", list[i].f, list[i].p);
            fclose(f);
        }
        g_nspurs = sio_load_spurs(SPEC_SPURMAP, g_spurs, 64);
        toast("Internal spur map: %d spurs stored", np);
    }
    else if (!strcmp(a, "alias")) {
        /* the same input at a second sample rate: what moves is an alias */
        if (S.src != SRC_LIVE || A.tdiv <= 0) { toast("Alias check: live source only"); return; }
        if (deep_on()) {                                 /* all of the spectrum, not a band */
            if (!one_record(0, 3000)) { toast("Alias check: no capture"); return; }
            analyse(c);
        }
        spm_t s = spm_of(c);
        double fl = spm_floor(&s, 0, V.fmax_avail);
        static spm_peak_t pa[32], pb[32];
        static spm_class_t cls[32];
        int na = spm_peaks(&s, dc_lobe(&s), V.fmax_avail, fl * 30, 6, pa, 32);
        double fs_a = A.fs, td = A.tdiv;
        double td2 = step125(td, 1);
        setf(":TIMebase:SCALe %g", td2);
        double tdiv_save = A.tdiv;
        A.tdiv = td2;
        int got = one_record(fs_a, 4000);
        if (got) analyse(c);
        spm_t s2 = spm_of(c);
        double fs_b = A.fs;
        int nb = got ? spm_peaks(&s2, dc_lobe(&s2), fs_b / 2, fl * 30, 6, pb, 32) : 0;
        setf(":TIMebase:SCALe %g", tdiv_save);
        A.tdiv = tdiv_save;
        A.fs = fs_a;                             /* (the end of act() fits the span to it) */
        if (!got) { toast("Alias check: no second capture"); return; }
        spm_ccfg_t cc = { .fs_a = fs_a, .fs_b = fs_b, .tol = 3 * s.df, .level_tol_db = 3, .f_limit = 2 * fs_a,
                          .f_nominal = A.bw_nominal, .clipped = V.clip, .spur_map = g_spurs, .n_spur = g_nspurs };
        spm_classify(&cc, pa, na, pb, nb, cls);
        g_cls.n = 0; g_cls.ch = c; g_cls.fs = fs_a;
        for (int i = 0; i < na && g_cls.n < 8; i++) {
            char extra[24] = "";
            if (cls[i].cls == SPC_ALIAS) { extra[0] = ' '; fmt_fs(extra + 1, sizeof extra - 1, cls[i].f_true); }
            g_cls.p[g_cls.n].f = cls[i].f;
            snprintf(g_cls.p[g_cls.n++].t, sizeof g_cls.p[0].t, "%s%s%s", SPC_NAMES[cls[i].cls], extra,
                     cls[i].flags & SPF_EXTENDED ? " ext" : "");
        }
        S.view = VW_PEAKS;
        toast("Alias check at %.4g and %.4g MSa/s: %d peaks classified", fs_a / 1e6, fs_b / 1e6, na);
        traces_reset();
    }
    else if (!strcmp(a, "autorange")) {
        /* ADC gain: the smallest V/div at which the channel is not clipped */
        double vd = A.vdiv[c];
        for (int i = 0; i < 6; i++) {
            if (A.clipped[c]) vd = step125(vd, 1);
            else {
                int mx = 0;
                for (int k = 0; k < g_xn; k++) { int v = abs(g_x[c][k]); if (v > mx) mx = v; }
                if (mx * 2.5 < 100) vd = step125(vd, 0); else break;
            }
            setf(":CHANnel%d:SCALe %g", c + 1, vd);
            nap_ms(600);
            meta_refresh();
            if (deep_on()) one_record(0, 2000); else src_live();
        }
        toast("ADC range: CH%d %.3g V/div", c + 1, A.vdiv[c]);
        traces_reset();
    }
    else if (!strcmp(a, "cal-point")) {
        /* arg: the reference level of the tone at the active marker, in the unit */
        double ref = atof(arg);
        if (!S.mk_mode[m] || !arg[0]) { toast("Cal point: marker on the reference tone, then do cal-point LEVEL"); return; }
        spec_cal_t cal;
        if (sio_load_cal(S.calname[0] ? S.calname : "default", &cal, NULL, 0)) {
            memset(&cal, 0, sizeof cal); cal.max_gain_db = 10;
            snprintf(cal.name, sizeof cal.name, "%s", S.calname[0] ? S.calname : "default");
        }
        int kb = (int)lround((S.mk_f[m] - C[c].f0) / C[c].df);
        if (kb < 0 || kb >= C[c].nbins) { toast("Cal point: the marker is off the screen"); return; }
        double meas = lvl(C[c].Praw[kb]);
        double corr = ref - meas;
        if (cal.n < 64) {
            int i = cal.n++;
            while (i > 0 && cal.f[i - 1] > S.mk_f[m]) { cal.f[i] = cal.f[i - 1]; cal.corr_db[i] = cal.corr_db[i - 1]; cal.unc_db[i] = cal.unc_db[i - 1]; i--; }
            cal.f[i] = S.mk_f[m]; cal.corr_db[i] = corr; cal.unc_db[i] = 0.5;
        }
        time_t t = time(NULL);
        strftime(cal.date, sizeof cal.date, "%Y-%m-%d", localtime(&t));
        if (sio_save_cal(cal.name, &cal)) toast("Cal: cannot write the profile");
        else { toast("Cal %s: %.4g MHz %+.2f dB (%d points)", cal.name, S.mk_f[m] / 1e6, corr, cal.n); load_aux(); }
    }
    else if (!strcmp(a, "dens-auto")) dens_auto();
    else if (!strcmp(a, "dens-clear") || !strcmp(a, "wf-clear")) { traces_reset(); V.wf_n = 0; }
    else if (!strcmp(a, "emi-next")) { if (V.nemi) V.emi_sel = (V.emi_sel + 1) % V.nemi; }
    else if (!strcmp(a, "emi-prev")) { if (V.nemi) V.emi_sel = (V.emi_sel + V.nemi - 1) % V.nemi; }
    else if (!strcmp(a, "tg-start") || !strcmp(a, "tg-stop") || !strcmp(a, "tg-norm") || !strcmp(a, "tg-norm-clear")) {
        if (S.app != APP_TG) { spec_set_t old = S; S.app = APP_TG; app_enter(&old); }
        if (!strcmp(a, "tg-start")) {
            if (stg_start(&g_tg, &S, &A, err, sizeof err)) toast("Tracking generator: %s", err);
            else toast("Tracking generator: sweeping %d points", g_tg.n);
        } else if (!strcmp(a, "tg-stop")) { stg_stop(&g_tg, &A); toast("Tracking generator stopped; settings put back"); }
        else if (!strcmp(a, "tg-norm")) {
            if (stg_normalize(&g_tg)) toast("Normalize: finish a thru sweep first (DUT replaced by a cable)");
            else { sio_save_tg(SPEC_TGNORM, &g_tg); S.tgnorm = 1; toast("Thru stored: the trace is now normalised"); }
        } else { g_tg.norm_n = 0; S.tgnorm = 0; unlink(SPEC_TGNORM); toast("Normalisation cleared"); }
    }
    else if (!strcmp(a, "tg-save")) {
        if (sio_usb_name("dsomod_tg", "csv", path, sizeof path) || sio_save_tg(path, &g_tg)) toast("Save: no USB stick");
        else toast("Saved %s", path + sizeof USB_ROOT);
    }
    else if (!strcmp(a, "vsa")) g_vsa_us = 0;
    else if (!strcmp(a, "emi-band")) { traces_reset(); }
    else toast("Spectrum: unknown action %s", a);
}

static void read_cmds(void)
{
    int fd = open(SPEC_CMD, O_RDWR | O_CLOEXEC);
    if (fd < 0) return;
    flock(fd, LOCK_EX);
    char buf[2048];
    ssize_t n = read(fd, buf, sizeof buf - 1);
    if (ftruncate(fd, 0)) { /* nothing */ }
    close(fd);
    if (n <= 0) return;
    buf[n] = 0;
    for (char *l = strtok(buf, "\n"); l; l = strtok(NULL, "\n")) act(l);
    clamp_freq();
    state_write();
}

/* ------------------------------------------------------------- the loop */
static void restore(void)
{
    deep_put_back();
    if (g_ch_off) setf(":CHANnel%d:DISPlay ON", g_ch_off);
    g_ch_off = 0;
}

static void render(void)
{
    int w = g_shm->plot_w > 0 ? g_shm->plot_w : 770, h = g_shm->plot_h > 0 ? g_shm->plot_h : 400;
    if (w > SPEC_IMG_W) w = SPEC_IMG_W;
    if (h > SPEC_IMG_H) h = SPEC_IMG_H;
    if (V.w != w || V.h != h) { sui_init(w, h); traces_reset(); }
    sui_layout(&V, &S, w, h);
    sui_set_acq(&A);
    int c = main_chan();
    sui_set_fs2(0.5 * pow(127 * (A.vpc[c] > 0 ? A.vpc[c] : 0.004), 2));
    V.tg = &g_tg;
    V.vis_w = g_shm->vis_w;
    int target = g_shm->img_ready == 0 ? 1 : 0;
    for (int i = 0; i < 50 && g_shm->reading == target + 1; i++) nap_ms(2);
    g_cost.at = now_us();
    sui_render(&V, &S, g_shm->img[target]);
    cost(&g_cost.draw);
    g_shm->img_w = w; g_shm->img_h = h;
    __sync_synchronize();
    g_shm->img_ready = target;
    g_shm->img_seq++;
}

/* ------------------------------------------------------------- the scale */

/* Reference level and dB/div for what is there: the highest near the top,
 * the noise low on the screen. An 8-bit record has 50 to 70 dB between them,
 * a long one more than 100: no one scale is right for both. After the start
 * only when the saved one leaves more than a third of the screen empty above
 * or below, or the peak outside */
static void scale_fit(void)
{
    if (!g_fit) return;
    int start = g_fit < 0, t = S.mk_trace[S.mkr - 1] - 1;
    if (S.app != APP_SPEC || !spu_is_log(S.unit) || S.src == SRC_FILE) { g_fit = 0; return; }
    if (t < 0 || !V.tr_on[t]) t = 0;
    if (!V.tr_on[t] || V.npts < 10) return;
    /* not from the record before: it has another band, or no detail yet (with
     * Zoom on Screen it never gets any) */
    const spec_chan_t *ch = &C[V.tr_ch[t]];
    double span = V.f_hi - V.f_lo;
    if (ch->f0 > V.f_lo + 0.05 * span || ch->f0 + ch->nbins * ch->df < V.f_hi - 0.05 * span) return;
    if (ch->info.rbw > span / 20 && now_us() - g_fit_us < 6000000) return;
    g_fit += start ? 1 : -1;
    double hi = 0, lo = spm_quantile(V.tr[t], V.npts, 0.1);
    for (int i = 0; i < V.npts; i++) if (V.tr[t][i] > hi) hi = V.tr[t][i];
    if (!(hi > 0) || !(lo > 0)) return;
    /* AM, or a signal whose frequency moves: the highest of late */
    if (g_sig.ch == V.tr_ch[t] && g_sig.top > hi && g_sig.f > V.f_lo && g_sig.f < V.f_hi) hi = g_sig.top;
    double top = lvl(hi), bot = lvl(lo) - 5, all = 10 * S.dbdiv;
    if (start && top <= S.ref && top > S.ref - 0.35 * all && bot < S.ref - 0.6 * all && bot > S.ref - 1.1 * all) return;
    S.ref = ceil(top / 5) * 5 + 5;
    double need = (S.ref - bot) / 10;
    S.dbdiv = need <= 5 ? 5 : need <= 10 ? 10 : 20;
    state_write();
}

static void update(void)
{
    int64_t t = now_us();
    if (g_last_spec_us) {
        double dt = (t - g_last_spec_us) / 1e6;
        g_upd_dt = dt > 0 && dt < 10 ? dt : g_upd_dt;
        V.fps = V.fps * 0.8 + 0.2 / (g_upd_dt > 0.01 ? g_upd_dt : 0.01);
    }
    g_last_spec_us = g_cost.at = t;
    for (int c = 0; c < 2; c++) {
        if (wanted(c) && C[c].on) analyse(c);
        else C[c].on = 0;
    }
    freq_range();
    g_spectra++;
    V.synthetic = S.src == SRC_SYNTH;
    if (S.app == APP_EMI) { emi_update(); return; }
    if (S.app == APP_TG) return;                       /* stg_step in the loop */
    if (S.app == APP_VSA) { traces(); vsa_update(1); return; }
    if (S.span == 0) { zero_span(); return; }
    V.time_n = 0;
    if (!trigger_ok()) { snprintf(V.warn, sizeof V.warn, "waiting: software trigger (after the capture)"); return; }
    traces();
    cost(&g_cost.fft);
    signal_find(V.tr_ch[0]);
    scale_fit();
    harmonics_view();
    follow();
    markers();
    peak_rows();
    measure();
    limits();
    cost(&g_cost.find);
    if (V.lim_fail && S.limact == LA_FREEZE) g_frozen = 1;
    if (V.lim_fail && S.limact == LA_SAVE) {
        static int64_t last;
        if (t - last > 5000000) { last = t; act("save"); }
    }
    wf_density();
    if (S.view == VW_TIME) {
        int c = main_chan();
        for (int i = 0; i < V.npts; i++) {
            int k = (int)((long)i * g_xn / V.npts);
            V.time[i] = (float)(g_x[c][k] * A.vpc[c]);
        }
        V.time_n = V.npts;
        V.time_span = g_xn / A.fs;
    }
    if (g_single) { g_single = 0; g_frozen = 1; }
}

int spec_job(int bg)
{
    int lk = open(SPEC_LOCK, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (lk < 0 || flock(lk, LOCK_EX | LOCK_NB)) {
        if (!bg) fprintf(stderr, "spectrum: the job runs already\n");
        return 1;
    }
    if (ftruncate(lk, 0)) {}                             /* an earlier job's pid */
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_term;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
    sa.sa_handler = on_kick;
    sigaction(SIGUSR1, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);
    /* phoenix redraws its own screen as often as it can and left the job 38 %
     * of the CPU; the job waits for phoenix's next record after each spectrum,
     * so neither can shut the other out */
    setpriority(PRIO_PROCESS, 0, -5);

    /* from here a kick reaches this job (spec.c's job_pid) */
    dprintf(lk, "%d\n", (int)getpid());
    spec_defaults(&S);
    int sl = open(SPEC_STATE ".lock", O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (sl >= 0) flock(sl, LOCK_EX);                     /* not over a setting being saved */
    if (spec_load(&S, SPEC_STATE)) spec_load(&S, SPEC_CONF);
    if (!bg && !S.mode) S.mode = SM_CH1;
    state_write();
    if (sl >= 0) close(sl);
    const char *who = view_wait(VIEW_SPECTRUM, VIEW_WAIT_MS);   /* (what they put back would undo our settings) */
    if (who && bg) { char m[80]; snprintf(m, sizeof m, "Spectrum: %s is still closing", who); toast_post(m); }
    model_detect();
    load_aux();
    unlink(SPEC_CMD);
    g_shm = shm_make();
    if (!g_shm) { if (!bg) fprintf(stderr, "spectrum: cannot make " SPEC_SHM "\n"); close(lk); return 1; }
    meta_refresh();
    if (S.ext) { other_channel(); g_faster = 1; }
    else if (A.bw_nominal > 0 && S.span > A.bw_nominal) { S.span = A.bw_nominal; S.center = S.span / 2; state_write(); }
    spd_mix_table(g_shm->mix);
    g_shm->deep_r = g_shm->deep_w;
    g_frame_r = g_shm->frame_w;
    write_last();
    sui_theme();
    g_shm->on = 1;
    fit_for(-2);
    keys_take(1);
    int64_t last_render = 0, last_last = 0, last_theme = now_us();
    int dirty = 1;
    while (!g_term) {
        int64_t t = now_us();
        g_shm->alive_us = t;
        if (g_kick) {
            g_kick = 0;
            reload_state();
            read_cmds();
            dirty = 1;
        }
        /* also without a kick: a job started by an On that was already followed
         * by Off reads "off" from the file. It must not stay (its auto_acq()
         * went on setting the time base behind the user's back) */
        if (!S.mode) break;
        /* keys pspec.c took */
        while (g_shm->key_r != g_shm->key_w) {
            spec_key_t k = g_shm->keys[g_shm->key_r % SPEC_KEYS];
            g_shm->key_r++;
            key(k.code, k.value);
            dirty = 1;
        }
        if (clicks()) dirty = 1;
        if (!g_meta_us || t - g_meta_us > 3000000) meta_refresh();   /* asked for, or held up */
        else if (t - g_meta_us > 220000) meta_step();
        if (t - last_theme > 5000000) { sui_theme(); last_theme = t; }
        int got = 0;
        char err[160] = "";
        if (!g_frozen) {
            deep_want();
            if (S.src == SRC_LIVE) got = live();
            else if (S.src == SRC_SYNTH) got = src_synth();
            else if (S.src == SRC_FILE) {
                static char last_err[160];
                got = src_file(err, sizeof err);
                if (!got && err[0] && strcmp(err, last_err)) toast("File: %s", err);
                snprintf(last_err, sizeof last_err, "%s", err);
            }
            else if (S.src == SRC_RECORD) {
                static int64_t last_rec;
                if (t - last_rec > 2000000) { last_rec = t; got = src_record(err, sizeof err); if (!got) toast("Record: %s", err); }
            }
        }
        if (S.app == APP_TG && g_tg.running) {
            int r = stg_step(&g_tg, &S, &A, C[0].on ? g_x[0] : NULL, C[1].on ? g_x[1] : NULL, g_xn, got);
            if (r == 2 || (r && got)) {
                stg_results(&g_tg, &S, g_lim_f, g_lim_hi, g_lim_lo, g_nlim);
                V.lim_on = S.limit && g_nlim >= 2;
                dirty = 1;
            }
        }
        if (got) {
            if (S.app == APP_TG) {
                for (int c = 0; c < 2; c++) if (C[c].on) analyse(c);
                freq_range();
            } else {
                update();
                if (S.app == APP_SPEC) auto_acq(); else apps_acq();
            }
            write_menu_lists();
            dirty = 1;
        } else if (dirty && A.ok) {
            /* the view moved: the spectrum there is, until the next one comes */
            static double lo, hi;
            freq_range();
            if (S.app == APP_SPEC && S.span > 0 && (lo != V.f_lo || hi != V.f_hi)) {
                lo = V.f_lo; hi = V.f_hi;
                traces();
                harmonics_view();
            }
            markers();
            peak_rows();
        }
        if (dirty && t - last_render > 60000) {
            status_line();
            render();
            last_render = t;
            dirty = 0;
        }
        if (t - last_last > 1000000) { write_last(); last_last = t; }
        if (!got) nap_ms(15);
    }
    /* off: give everything back */
    if (g_tg.running || g_tg.nsaved) stg_stop(&g_tg, &A);
    keys_take(0);
    mouse_close(&g_mouse);
    g_shm->on = 0;
    g_shm->img_ready = -1;
    restore();
    spec_save(&S, SPEC_CONF);
    unlink(SPEC_SHM);
    munmap(g_shm, sizeof(spec_shm_t));
    g_shm = NULL;
    spec_set_t s0;
    spec_defaults(&s0);
    spec_load(&s0, SPEC_STATE);
    /* stopped by a signal: the setting says off too. Turned off: a mode in it
     * now is a new "on" that came while this job was ending */
    if (s0.mode && g_term) { s0.mode = 0; spec_save(&s0, SPEC_STATE); }
    menu_sync();
    unlink(SPEC_LAST);
    if (ftruncate(lk, 0)) {}
    close(lk);
    if (!g_term) {
        spec_load(&s0, SPEC_STATE);
        if (s0.mode) execl("/proc/self/exe", "dsomod", "spectrum", "run", "--bg", (char *)NULL);
    }
    return 0;
}

/* ------------------------------------------------------------- diagnostics */
int spec_tap(int seconds)
{
    if (spec_busy()) { puts("the spectrum job runs: dsomod spectrum status"); return 1; }
    g_shm = shm_make();
    if (!g_shm) { puts("cannot make " SPEC_SHM); return 1; }
    meta_refresh();
    g_shm->on = 1;
    uint32_t start = g_shm->frame_w, drawn0 = g_shm->drawn;
    int64_t t0 = now_us();
    g_frame_r = start;
    for (int shown = 0; now_us() - t0 < (int64_t)seconds * 1000000; ) {
        g_shm->alive_us = now_us();
        if (shown < 60 && take_frame()) {
            shown++;
            printf("%7.2f s  frame %u  arms %u  %lld ps/div ", (g_fr.t_us - t0) / 1e6, g_fr.frame, g_fr.arms, (long long)g_fr.tb_ps);
            for (int c = 0; c < 2; c++) {
                int mn = 32767, mx = -32768;
                for (int i = 0; i < g_fr.n[c]; i++) { if (g_fr.x[c][i] < mn) mn = g_fr.x[c][i]; if (g_fr.x[c][i] > mx) mx = g_fr.x[c][i]; }
                if (g_fr.n[c]) printf(" CH%d n %d vdiv %lld ys %.4f span %.1f dots %d..%d hash %08x", c + 1, g_fr.n[c],
                                      (long long)g_fr.vdiv[c], g_fr.ys[c], g_fr.span[c], mn, mx, g_fr.hash[c]);
            }
            putchar('\n');
        }
        nap_ms(10);
    }
    g_frame_r = start;
    int got = take_frame();
    printf("phoenix drew %u frames in %d s, %u new acquisitions tapped; plot %dx%d; keypad fd %d\n",
           g_shm->drawn - drawn0, seconds, g_shm->frame_w - start, g_shm->plot_w, g_shm->plot_h, g_shm->keypad_fd);
    printf("time base %g s/div, phoenix's sample rate %g Sa/s; tap's look: %08x, segment samples %u %u\n", A.tdiv,
           A.fs_acq, g_shm->tapdbg[0], g_shm->tapdbg[1], g_shm->tapdbg[2]);
    if (got)
        for (int c = 0; c < 2; c++) {
            if (!g_fr.n[c]) { printf("CH%d: none\n", c + 1); continue; }
            int mn = 32767, mx = -32768;
            for (int i = 0; i < g_fr.n[c]; i++) { if (g_fr.x[c][i] < mn) mn = g_fr.x[c][i]; if (g_fr.x[c][i] > mx) mx = g_fr.x[c][i]; }
            double divs = g_fr.x1[c] > g_fr.x0[c] ? (g_fr.x1[c] - g_fr.x0[c] + 1) / SPEC_PX_DIV : SPEC_DIVS_H;
            double fs = g_fr.span[c] / (divs * A.tdiv);
            printf("CH%d: %d samples in %d segment(s), start %.2f span %.2f -> %.6g Sa/s; dots %d..%d; cy %d ys %.4f "
                   "y %d..%d x %d..%d; %.4g V/div\n", c + 1, g_fr.n[c], g_fr.segs[c], g_fr.start[c], g_fr.span[c], fs,
                   mn, mx, g_fr.cy[c], g_fr.ys[c], g_fr.y0[c], g_fr.y1[c], g_fr.x0[c], g_fr.x1[c], A.vdiv[c]);
            printf("  first: ");
            for (int i = 0; i < 16 && i < g_fr.n[c]; i++) printf("%d ", g_fr.x[c][i]);
            putchar('\n');
            /* does the whole record hold the signal? the range of each sixteenth */
            printf("  ranges:");
            for (int b = 0; b < 16; b++) {
                int i0 = (int)((long long)g_fr.n[c] * b / 16), i1 = (int)((long long)g_fr.n[c] * (b + 1) / 16), lo = 32767, hi = -32768;
                for (int i = i0; i < i1; i++) { if (g_fr.x[c][i] < lo) lo = g_fr.x[c][i]; if (g_fr.x[c][i] > hi) hi = g_fr.x[c][i]; }
                printf(" %d..%d", lo, hi);
            }
            putchar('\n');
        }
    g_shm->on = 0;
    unlink(SPEC_SHM);
    munmap(g_shm, sizeof(spec_shm_t));
    return 0;
}

int spec_bench(int argc, char **argv)
{
    static const int def[] = { 512, 1024, 2048, 4096, 8192, 16384, 32768, 65536 };
    int ns[16], k = 0;
    for (int i = 1; i < argc && k < 16; i++) ns[k++] = atoi(argv[i]);
    if (!k) for (unsigned i = 0; i < sizeof def / sizeof *def; i++) ns[k++] = def[i];
    printf("# dsomod spectrum bench: real FFT (BH4 window) + power, this CPU\n# N  ms/FFT  KB  FFTs/s\n");
    for (int i = 0; i < k; i++) {
        int n = ns[i];
        spd_t p;
        if (!sfft_is_pow2(n) || spd_init(&p, n, n, SW_BH4, 0)) { printf("%d: no memory\n", n); continue; }
        int16_t *x = malloc((size_t)n * 2);
        float *P = malloc((size_t)(n / 2 + 1) * 4);
        if (!x || !P) { printf("%d: no memory\n", n); free(x); free(P); spd_free(&p); continue; }
        for (int j = 0; j < n; j++) x[j] = (int16_t)(60 * sin(j * 0.1) + (j * 7919 % 13) - 6);
        spd_cfg_t c = { .fs = 1e9, .vpc = 0.004, .max_seg = 1 };
        int reps = n <= 4096 ? 20 : n <= 16384 ? 5 : 2;
        int64_t t0 = now_us();
        for (int r = 0; r < reps; r++) spd_power(&p, &c, x, n, P, NULL);
        double ms = (now_us() - t0) / 1000.0 / reps;
        printf("%7d %8.2f %6zu %8.1f\n", n, ms, (spd_bytes(n, 0) + (size_t)(n / 2 + 1) * 4 + (size_t)n * 2) / 1024,
               1000 / ms);
        free(x); free(P); spd_free(&p);
    }
    /* drawing: one full picture */
    if (sui_init(770, 400) == 0) {
        spec_defaults(&S);
        memset(&V, 0, sizeof V);
        A.fs = 1e9; A.ok = 1;
        freq_range();
        sui_layout(&V, &S, 770, 400);
        for (int i = 0; i < V.npts; i++) V.tr[0][i] = (float)(1e-6 * (1 + (i % 37)) + (i == 300 ? 0.1 : 0));
        V.tr_on[0] = 1;
        uint16_t *img = malloc(770 * 400 * 2);
        if (img) {
            int64_t t0 = now_us();
            for (int r = 0; r < 5; r++) sui_render(&V, &S, img);
            printf("# drawing a 770x400 spectrum screen: %.1f ms\n", (now_us() - t0) / 5000.0);
            free(img);
        }
    }
    return 0;
}
