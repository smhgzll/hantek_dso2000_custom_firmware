/* sdr_job.c - Utility > Apps > SDR and RTL-SDR, a receiver (docs/SDR.md,
 * docs/RTLSDR.md).
 *
 *   dsomod rtl ...                the same commands for a receiver whose signal comes from an
 *                                  RTL-SDR stick at the USB port (rtlrx.c), not from CH1 or CH2:
 *                                  one job, one screen, other bands and settings of its own
 *   dsomod sdr on                  open the screen (the menu item)
 *   dsomod sdr off                 close it
 *   dsomod sdr set NAME VALUE      a setting of the open receiver: freq 102.6M,
 *                                  band fm, mode am, step 9k, listen off ...
 *   dsomod sdr do best|next|prev|scan
 *   dsomod sdr status              what it hears, as JSON
 *   dsomod sdr run                 the job, in the foreground
 *
 * The antenna is at CH1 or CH2. The spectrum around the tuned frequency comes
 * first; then one capture after the other is read through a narrow band around
 * the station (pdeep.c), as long a piece of time as one capture holds, and
 * made into sound (sdr.c). Reading takes longer than the piece lasts, so the
 * sound has gaps. The scope has no loudspeaker: the pieces are WAV files in
 * /tmp that the web page plays (web.c, /api/sdr).
 *
 * Pieces: Gapless has no records: phoenix goes to roll mode,
 * nograb.so's stream (proll.c) reads the FPGA's ring as it is written, at a
 * rate of at most GAP_FS, and leaves the station's pairs in a ring in the
 * shared memory; the job takes them from there, half a second and more at a
 * time, and the sound of one follows the last without a gap (sdr_t.cont).
 *
 * phoenix goes on underneath, as with the meter (meter.c): settings go to it
 * over SCPI, are read first and put back at the end; a second process does
 * that if the job dies.
 */
#include "gensnd.h"
#include "rtlrx.h"
#include "sdr_app.h"
#include "instr.h"
#include "mcalc.h"
#include "spec_dsp.h"
#include "spec_shm.h"
#include "ddc.h"
#include "ddcw.h"
#include "pairs16.h"
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define SDR_LOCK  "/tmp/dsomod-sdr.lock"         /* the job's pid */
#define SDR_JSON  "/tmp/dsomod-sdr.json"         /* what it hears (GET /api/sdr) */
#define SDR_SAVED "/tmp/dsomod-sdr.saved"        /* phoenix's settings, until they are back */
#define SDR_CMD   "/tmp/dsomod-sdr.cmd"          /* NAME VALUE lines for the job (SIGUSR1) */
#define SDR_CONF  (g_rtl ? CONF_DIR "/rtl.conf" : CONF_DIR "/sdr.conf")
#define SDR_WAVS  8                              /* the last pieces kept for the web page (web.c) */
#define SDR_BWL   15e6                           /* below this the scope's 20 MHz limit is on: FM stations stay out */

static const double STEPS[13] = { 10, 100, 500, 1e3, 5e3, 25e3 / 3, 9e3, 10e3, 12.5e3, 25e3, 50e3, 100e3, 1e6 };
static const double SPANS[12] = { 50e3, 100e3, 200e3, 500e3, 1e6, 2e6, 5e6, 10e6, 20e6, 50e6, 100e6, 200e6 };
static const double BWS[SDR_MODES][5] = {
    [SDR_FM] = { 120e3, 150e3, 180e3, 200e3, 250e3 }, [SDR_NFM] = { 8e3, 12.5e3, 16e3, 25e3, 40e3 }, [SDR_AM] = { 4e3, 6e3, 8e3, 10e3, 16e3 },
    [SDR_USB] = { 1.8e3, 2.4e3, 2.8e3, 3.5e3, 5e3 }, [SDR_LSB] = { 1.8e3, 2.4e3, 2.8e3, 3.5e3, 5e3 }, [SDR_CW] = { 100, 200, 500, 1e3, 2e3 } };
static const int SQ[5] = { 0, 3, 6, 10, 15 };
static const char *const HOW[SDR_HOWS] = { "Auto", "Long", "Clean", "Smooth", "Gapless" };
static const char *const GENV[6] = { "Off", "0.1 Vpp", "0.2 Vpp", "0.5 Vpp", "1 Vpp", "2 Vpp" };
static const int RFG[12] = { 0, 37, 87, 125, 157, 197, 229, 280, 338, 386, 421, 496 };       /* the stick's gains that are offered, tenths of a dB */
static const char *const DEEMPH[3] = { "Off", "50 \xc2\xb5s", "75 \xc2\xb5s" };

static sdr_set_t S, S_was;
static sdr_view_t V;
static spec_shm_t *g_shm;
static volatile sig_atomic_t g_term, g_kick;
static int g_quit, g_dirty, g_dead;
static int g_retune;                     /* the frequency or what belongs to it changed: what is on its way is of no use */
static int g_resetup;                    /* the input changed: level and survey again */
static int64_t g_moved_us;               /* the last turn of a knob */
static mouse_t g_mouse;
static int g_debug;
static int g_rtl;                        /* the source: 0 CH1 or CH2, 1 a stick (rtlrx.c) */
#define WHO (g_rtl ? "RTL-SDR" : "SDR")
static void toast(const char *what) { char b[96]; snprintf(b, sizeof b, "%s%s", WHO, what); toast_post(b); }

static void on_term(int s) { (void)s; g_term = 1; }
static void on_kick(int s) { (void)s; g_kick = 1; }

static int64_t now_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}
#define DBG(...) do { if (g_debug) { fprintf(stderr, "%7.2f ", (double)(now_us() % 1000000000) / 1e6); fprintf(stderr, __VA_ARGS__); } } while (0)

static int64_t g_told_us;
static void say(int kind, int ms, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static void say(int kind, int ms, const char *fmt, ...)      /* ms: it stays that long; 0: until the next one */
{
    char b[sizeof V.msg];
    va_list ap;
    if (!ms && now_us() < g_told_us) return;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    g_told_us = ms ? now_us() + ms * 1000LL : 0;
    if (V.msg_kind == kind && !strcmp(b, V.msg)) return;
    memcpy(V.msg, b, sizeof V.msg);
    V.msg_kind = kind;
    g_dirty |= SD_STATE;
}

/* ========================================================== settings */
static double band_start(int b) { return SB_BAND[b].start; }

static void set_load(void)
{
    conf_t c = {0};
    char k[16];
    int fresh = conf_load(&c, SDR_CONF);
    S.band = (int)conf_int(&c, "BAND", SB_FM);
    if (S.band < 0 || S.band >= SB_N) S.band = SB_FM;
    const sb_band_t *b = &SB_BAND[S.band];
    for (int i = 0; i < SB_N; i++) {
        snprintf(k, sizeof k, "FREQ%d", i);
        double f = conf_int(&c, k, 0);
        S.f[i] = f >= SB_BAND[i].lo && f <= SB_BAND[i].hi ? f : 0;       /* 0: never been there */
    }
    S.mode = (int)conf_int(&c, "MODE", b->mode);
    if (S.mode < 0 || S.mode >= SDR_MODES) S.mode = b->mode;
    S.bw = conf_int(&c, "BW", (long)b->bw);
    if (!(S.bw >= 50 && S.bw <= 300e3)) S.bw = SDR_BW[S.mode];
    int i = (int)conf_int(&c, "STEP", -1);
    S.step = i >= 0 && i < 13 ? STEPS[i] : b->step;
    S.span = conf_int(&c, "SPAN", (long)b->span);
    if (!(S.span >= SPANS[0] && S.span <= SPANS[11])) S.span = b->span;
    S.how = (int)conf_int(&c, "SOUND", 0);
    if (S.how < 0 || S.how >= SDR_HOWS) S.how = 0;
    S.deemph = (int)conf_int(&c, "DEEMPHASIS", 1);
    if (S.deemph < 0 || S.deemph > 2) S.deemph = 1;
    S.squelch = (int)conf_int(&c, "SQUELCH", 0);
    if (S.squelch < 0 || S.squelch > 40) S.squelch = 0;
    S.ch = conf_int(&c, "INPUT", 1) == 2;
    S.vdiv = (int)conf_int(&c, "RANGE", 0);
    if (S.vdiv < 0 || S.vdiv > MC_NS) S.vdiv = 0;
    S.listen = conf_int(&c, "LISTEN", 1) != 0;
    S.gen = (int)conf_int(&c, "GEN_SOUND", 0);
    if (S.gen < 0 || S.gen > 5) S.gen = 0;
    S.rf = (int)conf_int(&c, "GAIN", 0);
    if (S.rf < 0 || S.rf > 12) S.rf = 0;
    S.ppm = (int)conf_int(&c, "PPM", 0);
    if (S.ppm < -200 || S.ppm > 200) S.ppm = 0;
    if (g_rtl) { S.how = S.ch = S.vdiv = 0; if (S.span > 20e6) S.span = 20e6; }
    S_was = S;
    if (fresh) S_was.band = -1;
}

static void set_save(void)
{
    if (!memcmp(&S, &S_was, sizeof S)) return;
    conf_t c = {0};
    char k[16];
    conf_set_int(&c, "BAND", S.band);
    for (int i = 0; i < SB_N; i++) if (S.f[i] > 0) { snprintf(k, sizeof k, "FREQ%d", i); conf_set_int(&c, k, lrint(S.f[i])); }
    conf_set_int(&c, "MODE", S.mode);
    conf_set_int(&c, "BW", lrint(S.bw));
    for (int i = 0; i < 13; i++) if (fabs(STEPS[i] - S.step) < 1) conf_set_int(&c, "STEP", i);
    conf_set_int(&c, "SPAN", lrint(S.span));
    if (g_rtl) { conf_set_int(&c, "GAIN", S.rf); conf_set_int(&c, "PPM", S.ppm); }
    else { conf_set_int(&c, "SOUND", S.how); conf_set_int(&c, "INPUT", S.ch + 1); conf_set_int(&c, "RANGE", S.vdiv); }
    conf_set_int(&c, "DEEMPHASIS", S.deemph);
    conf_set_int(&c, "SQUELCH", S.squelch);
    conf_set_int(&c, "LISTEN", S.listen);
    conf_set_int(&c, "GEN_SOUND", S.gen);
    conf_save(&c, SDR_CONF, "# dsomod sdr: the receiver's settings (docs/SDR.md)\n");
}

/* =================================================== phoenix's settings */
static const char *const SAVED[] = {
    ":ACQuire:POINts", ":ACQuire:TYPE",
    ":CHANnel1:DISPlay", ":CHANnel2:DISPlay",
    ":CHANnel1:COUPling", ":CHANnel2:COUPling", ":CHANnel1:BWLimit", ":CHANnel2:BWLimit",
    ":CHANnel1:SCALe", ":CHANnel2:SCALe", ":CHANnel1:OFFSet", ":CHANnel2:OFFSet",
    ":TIMebase:MODE", ":TIMebase:SCALe", ":TIMebase:POSition", ":TRIGger:MODE", ":TRIGger:SWEep", ":RUNning",
};
#define NSAVED ((int)(sizeof SAVED / sizeof *SAVED))
static char g_saved[NSAVED][40];
static uint8_t g_touched[NSAVED];
static int g_probe[2];
static int g_depth, g_vd;                /* what phoenix has been told: points; MC_VD's step */
static double g_tdiv;
static int g_bwl, g_chan;                /* the 20 MHz limit; the channel that is on */
static int64_t g_set_us;                 /* the last change: records started before it do not count */
static int g_again;                      /* phoenix has other settings than the ones that were sent */

static int setf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static int setf(const char *fmt, ...)
{
    char cmd[96];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(cmd, sizeof cmd, fmt, ap);
    va_end(ap);
    for (int i = 0; i < NSAVED; i++) {
        size_t k = strlen(SAVED[i]);
        if (!strncmp(cmd, SAVED[i], k) && cmd[k] == ' ') g_touched[i] = 1;
    }
    char *a = NULL;
    size_t len = 0;
    int64_t t0 = now_us();
    int rc = scpi_call(cmd, strlen(cmd), &a, &len, 2500);
    free(a);
    DBG("%5lld ms %s%s\n", (long long)(now_us() - t0) / 1000, cmd, rc ? " FAILED" : "");
    if (g_shm) g_shm->alive_us = now_us();
    g_dead = rc ? g_dead + 1 : 0;
    return rc;
}

/* ------------------------------------------- the sound at GEN OUT (pgen.c)
 * phoenix sets its generator to a burst that waits for its start; from then on nograb.so plays the sound with it. What was
 * set before is asked for when it is first used, kept in a file until it is back, and the last line switches the output
 * on again if it was on. (Not with the other settings: a scope without a generator does not know them) */
#define GEN_SAVED "/tmp/dsomod-sdr.gen"
static const char *const GENS[] = { ":DDS:WAVE:MODE", ":DDS:TYPE", ":DDS:FREQ", ":DDS:AMP", ":DDS:OFFSet", ":DDS:BURSt:TYPE", ":DDS:BURSt:CNT", ":DDS:BURSt:SRC", ":DDS:BURSt:SWITch", ":DDS:SWITch" };
#define NGENS ((int)(sizeof GENS / sizeof *GENS))
static struct { int on, level, bad; uint32_t id; int64_t at; } g_gen;      /* on: it was set up, with this level; bad: it could not */

static int gen_save(void)
{
    char v[NGENS][40], q[48];
    if (file_exists(GEN_SAVED)) return 0;                    /* (left behind by a job that died: those are the ones) */
    for (int i = 0; i < NGENS; i++) {
        snprintf(q, sizeof q, "%s?", GENS[i]);
        if ((ins_ask(q, v[i], sizeof v[i]) && ins_ask(q, v[i], sizeof v[i])) || !v[i][0]) return -1;
        g_shm->alive_us = now_us();
    }
    FILE *f = fopen(GEN_SAVED ".new", "w");
    if (!f) return -1;
    for (int i = 0; i < NGENS; i++) fprintf(f, "%s %s\n", GENS[i], v[i]);
    if (fclose(f) || rename(GEN_SAVED ".new", GEN_SAVED)) return -1;
    return 0;
}

static void gen_back(void)
{
    char l[96];
    FILE *f = fopen(GEN_SAVED, "r");
    if (!f) return;
    setf(":DDS:SWITch OFF");
    while (fgets(l, sizeof l, f)) { l[strcspn(l, "\n")] = 0; if (!strncmp(l, ":DDS:", 5)) setf("%s", l); }
    fclose(f);
    unlink(GEN_SAVED);
}

static void gen_off(void)
{
    if (!g_gen.on) return;
    g_shm->gs_on = 0;
    for (int i = 0; i < 40 && g_shm->gs_done != g_gen.id && g_shm->gs_state >= 0; i++) { g_shm->alive_us = now_us(); ins_pause(10); }
    gen_back();
    g_gen.on = 0;
    V.gen = 0;
}

static void gen_on(int level)
{
    if (gen_save()) { g_gen.bad = 1; V.gen = -1; say(2, 6000, "Gen Sound: this scope has no signal generator"); return; }
    setf(":DDS:SWITch OFF"); setf(":DDS:WAVE:MODE OFF"); setf(":DDS:TYPE SINE"); setf(":DDS:FREQ 8"); setf(":DDS:OFFSet 0"); setf(":DDS:AMP %.*s", (int)strcspn(GENV[level], " "), GENV[level]);
    setf(":DDS:BURSt:TYPE N_CYCLE"); setf(":DDS:BURSt:CNT 1"); setf(":DDS:BURSt:SRC MANU"); setf(":DDS:BURSt:SWITch ON"); setf(":DDS:SWITch ON");
    static uint32_t id;
    if (!++id) id = 1;
    g_gen.on = 1; g_gen.level = level; g_gen.id = id; g_gen.at = now_us();
    g_shm->gs_flush = g_shm->gs_w;
    g_shm->gs_state = 0;
    __sync_synchronize();
    g_shm->gs_on = id;
    V.gen = 0;
}

/* now and then: is it as it should be? */
static void gen_tend(void)
{
    int want = S.listen && !g_gen.bad ? S.gen : 0;
    if (g_gen.on && (g_shm->gs_state < 0 || (!g_shm->gs_state && now_us() - g_gen.at > 13000000))) {
        g_gen.bad = 1;
        gen_off();
        V.gen = -1;
        say(3, 8000, "Gen Sound: the generator did not start (dsomod report tells why)");
        g_dirty |= SD_ALL;
        return;
    }
    if (g_gen.on && want != g_gen.level) { gen_off(); g_dirty |= SD_ALL; }
    if (want && !g_gen.on) { gen_on(want); g_dirty |= SD_ALL; }
    if (!g_gen.bad) { int on = g_gen.on && g_shm->gs_state > 0; if (on != V.gen) { V.gen = on; g_dirty |= SD_ALL; } }      /* (said when it plays) */
}

/* a piece of sound for it. A rate is said when it changes; Gapless begins with more than a second in hand, since the pieces are not all of one length */
static void gen_feed(const int16_t *pcm, int n, double rate, int gap)
{
    spec_shm_t *s = g_shm;
    uint32_t w = s->gs_w, mhz = (uint32_t)lrint(rate * 1000), k = s->gs_nseg;
    if (!g_gen.on || n < 1 || n > (int)GS_RING / 2) return;
    if (!k || s->gs_rate[(k - 1) % GS_SEGS] != mhz) { s->gs_at[k % GS_SEGS] = w; s->gs_rate[k % GS_SEGS] = mhz; __sync_synchronize(); s->gs_nseg = k + 1; }
    s->gs_pre = gap ? (uint32_t)(1.1 * rate) : 0;
    for (int i = 0; i < n; i++) s->gs_pcm[(w + (uint32_t)i) % GS_RING] = pcm[i];
    __sync_synchronize();
    s->gs_w = w + (uint32_t)n;
}

static int saved_read(void)              /* left behind by a job that died */
{
    char l[96];
    int n = 0;
    FILE *f = fopen(SDR_SAVED, "r");
    if (!f) return 0;
    while (n < NSAVED && fgets(l, sizeof l, f)) {
        l[strcspn(l, "\n")] = 0;
        size_t k = strlen(SAVED[n]);
        if (strncmp(l, SAVED[n], k) || l[k] != ' ') break;
        snprintf(g_saved[n++], sizeof g_saved[0], "%s", l + k + 1);
    }
    fclose(f);
    return n == NSAVED;
}

static int settings_save(void)
{
    if (saved_read()) memset(g_touched, 1, sizeof g_touched);
    else {
        for (int i = 0; i < NSAVED; i++) {
            char q[48];
            snprintf(q, sizeof q, "%s?", SAVED[i]);
            if (ins_ask(q, g_saved[i], sizeof g_saved[i]) && ins_ask(q, g_saved[i], sizeof g_saved[i])) return -1;
            g_shm->alive_us = now_us();
        }
        FILE *f = fopen(SDR_SAVED ".new", "w");
        if (!f) return -1;
        for (int i = 0; i < NSAVED; i++) fprintf(f, "%s %s\n", SAVED[i], g_saved[i]);
        if (fclose(f) || rename(SDR_SAVED ".new", SDR_SAVED)) return -1;
    }
    settings_lent(1);
    for (int c = 0; c < 2; c++) {
        double p = ins_probe(c + 1);
        if (p < 1 && (p = ins_probe(c + 1)) < 1) return -1;
        g_probe[c] = (int)(p + 0.5);
    }
    return 0;
}

static void settings_back(int all)
{
    for (int i = 0; i < NSAVED; i++)
        if (g_saved[i][0] && (all || g_touched[i])) setf("%s %s", SAVED[i], g_saved[i]);
    unlink(SDR_SAVED);
    settings_lent(0);
}

/* ------------------------------------------------- what is set, when */
static void scope(int depth, double tdiv)
{
    int moved = 0;
    if (depth != g_depth) { setf(":ACQuire:POINts %d", depth); g_depth = depth; g_tdiv = 0; moved = 1; }      /* (the depth moves the time base) */
    if (!(g_tdiv > 0) || fabs(tdiv / g_tdiv - 1) > 0.01) { setf(":TIMebase:SCALe %g", tdiv); g_tdiv = tdiv; moved = 1; }
    if (moved) g_set_us = now_us();
}

static void vdiv_to(int k)
{
    if (k == g_vd) return;
    g_vd = k;
    setf(":CHANnel%d:SCALe %g", S.ch + 1, MC_VD[k] * g_probe[S.ch]);
    g_set_us = now_us() + 60000;
}

static void input_to(void)
{
    int bwl = V.f < SDR_BWL;
    if (g_chan != S.ch) {
        setf(":CHANnel%d:DISPlay ON", S.ch + 1);
        setf(":CHANnel%d:DISPlay OFF", 2 - S.ch);
        setf(":CHANnel%d:COUPling AC", S.ch + 1);
        setf(":CHANnel%d:OFFSet 0", S.ch + 1);
        g_chan = S.ch; g_bwl = -1; g_vd = -1;
    }
    if (g_bwl != bwl) { setf(":CHANnel%d:BWLimit %s", S.ch + 1, bwl ? "ON" : "OFF"); g_bwl = bwl; }
    if (S.vdiv) vdiv_to(S.vdiv - 1); else if (g_vd < 0) vdiv_to(4);
    g_set_us = now_us() + 150000;
}

/* ============================================================ records */
static struct { double fs, mid, share, out, T; int n, m, d2, lng, wide, run, points, period; uint32_t step, seq; int64_t at; } R;       /* the one asked for */

/* gap: Gapless, the stream's plan; NULL: records */
static void post_as(double fs, int n, int m, int d2, uint32_t step, int lng, int div, const sdr_rec_t *gap)
{
    spec_dreq_t *q = &g_shm->dreq;
    uint32_t id = q->seq | 1;
    q->seq = id;
    __sync_synchronize();
    q->chans = 1 << S.ch;
    q->n = n; q->m = m; q->d2 = d2; q->step = step; q->lng = lng; q->div = div; q->roll = gap != NULL; q->wide = gap ? gap->wide : 0;
    q->run = gap ? gap->run : 0; q->unit = gap ? gap->unit : 0;
    q->period = gap ? gap->period : 0;
    if (q->period) { q->hop = gap->hop; q->half = gap->half; memcpy(q->taps, gap->taps, sizeof q->taps); }
    if (q->wide) sdr_wide_table(gap, g_shm->wtab);
    q->fs = m > 1 ? fs : 0;
    __sync_synchronize();
    q->seq = ++id ? id : (id = 2);
    R.fs = fs; R.n = n; R.m = m; R.d2 = d2; R.step = step; R.lng = lng; R.wide = gap ? gap->wide : 0; R.run = gap && !gap->period ? gap->run / (m * d2) : 0; R.share = gap && gap->run ? gap->share : 1; R.mid = gap ? gap->mid : step * fs / DDC_TAB; R.seq = id; R.at = now_us();
    R.points = gap && gap->period ? gap->points : 0; R.period = gap ? gap->period : 0; R.T = R.points ? gap->period / fs : 0;       /* short holes: all is received, so to say */
    R.out = R.points ? R.points / R.T : fs / (m * d2) * R.share;
    V.of = n;
}
static void post(double fs, int n, int m, int d2, uint32_t step, int lng, int div) { post_as(fs, n, m, d2, step, lng, div, NULL); }

/* ============================================================ Gapless */
#define GAP_FS    1.6e6                  /* the highest rate: proll.c read 1.5 MSa/s without a loss on a real DSO2D15 */
#define GAP_WIDE  10.5e6                 /* and of a fast stream (ddcw.h, dreq.wide): 12 MB a second is what the wire gives */
#define GAP_RUNS  32e6                   /* and of one that is faster than the wire, with short parts left out (dreq.run) */
#define GAP_LEAST 190e3                  /* and the lowest that is tried when it cannot keep up */
#define GAP_MIN   0.45                   /* seconds of sound at a time, at least .. */
#define GAP_MINW  0.8                    /* a fast stream leaves less of the processor: fewer, longer pieces, so less around them */
#define GAP_MAX   1.0                    /* .. and at most */
#define GAP_PAIRS 280000                 /* (room for that) */
#define GAP_FM    4.0                    /* FM radio: dB over all that falls onto the station at such a rate, at least. The sound is 25 dB
                                          * clean at 6, 15 at 4, 12 at 3 (calculated, sdr.c, fm_clean()). A bare wire gave up to 11 at
                                          * 10 MSa/s for the strongest stations and about -6 at 1.6 */
#define GAP_TRY   3.3                    /* and how much it has to be to be tried (the spectrum shows it to a dB or so) */
#define GAP_GOOD  20.0                   /* clean enough: no other rate is tried */
#define GAP_SNR   4.8                    /* and what its sound has to show then, by its strength from sample to sample: 4.9 is 3 dB over
                                          * the others, 5.5 is 4, 6.1 is 5, 7.7 is 7, from 10 on it is the ratio itself (calculated) */
#define GAP_AGAIN 30000000               /* us until the input is looked at again when it was not: the antenna may be tuned by then */
static struct {
    int on;                              /* the stream is asked for (phase SP_READ) */
    int roll;                            /* phoenix was told roll mode */
    int js;                              /* the ring's pairs >> this for sdr.c; -1: not chosen yet */
    uint32_t rd, last_w;                 /* the next pair to take; sq_w when it last moved */
    uint32_t run;                        /* parts left out: the next run to take (rd = run * R.run) */
    int look;                            /* FM radio: this many more sounds may be bad before it is not the station */
    uint32_t gap; int cut;               /* the last sq_gap that was dealt with; 1: this sound ends at a gap */
    int64_t start_us, last_us, look_us, gap_us[3];       /* gap_us: when the last gaps were */
    double gain;
    int16_t *iq;                         /* GAP_PAIRS pairs */
} G;
static sdr_cont_t g_cont;
static int g_nogap;                      /* Gapless failed: Long until Pieces is chosen again */
static double g_gapfs = GAP_FS;          /* the highest rate that this scope keeps up with, as far as is known */
static double g_widefs = GAP_WIDE;       /* the same for a fast stream; 0: it cannot */
static double g_runsfs = GAP_RUNS;       /* and with parts left out */
static int g_holes;                      /* short holes (dsomod_ring.ko): 1 the module is there, -1 it is not or it did not work, 0 not looked yet */
static int g_dense;                      /* twice as many of them, half as long (dense_pick()) */
static struct { double doubt, was, secs; int64_t again; int vain, idle; } D;   /* vain: how often in a row the denser runs were of no use */
static fmh_t g_fmh;

static int holes(void)
{
    if (!g_holes) {
        if (!file_exists("/dev/dsomod-ring") && system("modprobe dsomod_ring >/dev/null 2>&1")) { }
        for (int i = 0; i < 20 && !file_exists("/dev/dsomod-ring"); i++) usleep(10000);
        g_holes = file_exists("/dev/dsomod-ring") ? 1 : -1;
        DBG("gapless FM: %s\n", g_holes > 0 ? "short holes" : "no dsomod_ring.ko: longer parts left out");
    }
    if (g_debug && file_exists("/tmp/dsomod-sdr-dense")) g_dense = 1;
    return g_holes > 0 && !file_exists("/tmp/dsomod-sdr-noholes") ? 1 + g_dense : 0;       /* (the file: to compare) */
}
/* the plan for one divider */
static int plan_div(int div, sdr_rec_t *r)
{
    int h = holes(), bad = h && div < 32 ? sdr_holes_plan(V.f, S.bw, S.mode, div, h == 2, r) : (div < 20 ? sdr_runs_plan : sdr_wide_plan)(V.f, S.bw, S.mode, div, r);
    if (!bad && !r->run) r->share = 1;
    return bad;
}
#define MARKS_MAX 1500
static int16_t g_marks[MARKS_MAX][2];    /* the last sound's real samples when parts were left out (sdr.h) */
static sdr_runs_t g_runs = { .marks = g_marks, .max = MARKS_MAX };

static int64_t g_unfit_us;               /* FM radio, Gapless: when the station did not stand out enough; 0: it did */
static double g_unfit_db;                /* by how much it did */
static double g_unheard;                 /* the station that did not come through in a stream although it should have */
static uint64_t g_skip;                  /* dividers under 64 that were tried (try_next()) */
static int g_div, g_best_div;            /* the one that was chosen of them, 0: none yet; the cleanest up to now */
static double g_cleanest = -99;          /* how clean, dB */
static void tries_reset(void);

static int gapless(void) { return S.how == SDR_GAPLESS && !g_nogap; }

static void roll_to(int on)
{
    if (G.roll == on) return;
    G.roll = on;
    setf(":TIMebase:MODE %s", on ? "ROLL" : "MAIN");
    g_depth = 0; g_tdiv = 0;             /* (phoenix sets a time base of its own) */
    g_set_us = now_us() + 200000;
}

/* the answer to the request, made with the present settings; NULL: none yet.
 * It may be used until the one after the next */
static const spec_deep_t *take(void)
{
    uint32_t w = g_shm->deep_w;
    if (w == g_shm->deep_r) return NULL;
    const spec_deep_t *d = &g_shm->deep[(w - 1) & 1];
    __sync_synchronize();
    double vd = d->vdiv[S.ch] * 1e-6;
    int ok = !(d->seq & 1) && d->id == R.seq && fabs(d->fs / R.fs - 1) < 0.001 && d->armed_us >= g_set_us && (d->chans >> S.ch & 1) &&
             (vd <= 0 || fabs(vd / MC_VD[g_vd] - 1) < 0.01) && (R.lng ? d->nlq > 64 : R.m > 1 ? d->niq > 64 : d->nraw > 64);
    if (!ok) DBG("left out: id %u/%u fs %g/%g vdiv %g armed %lld nlq %d niq %d nraw %d\n", d->id, R.seq, d->fs, R.fs, vd,
                 (long long)(d->armed_us - g_set_us), d->nlq, d->niq, d->nraw);
    g_shm->deep_r = w;
    /* with the settings that were sent, but at another rate: that is what they give */
    if (!ok && R.lng && !g_shm->dreq.div && !(d->seq & 1) && d->id == R.seq && d->armed_us >= g_set_us && d->depth == g_depth && fabs(d->tb_ps * 1e-12 / g_tdiv - 1) < 0.01 && d->fs > 0) {
        sdr_rate_is(g_depth, g_tdiv, d->fs);
        g_retune = 1;
    }
    /* started well after the settings were sent, and with others: phoenix did
     * not keep them. (It leaves roll mode in its own time, and then sets a
     * time base of its own: a :TIMebase:SCALe right after the :TIMebase:MODE
     * MAIN is lost.) They are sent once more, step() */
    if (!ok && !(d->seq & 1) && d->id == R.seq && g_depth > 0 && g_tdiv > 0 && d->armed_us > g_set_us + 500000 &&
        (d->depth != g_depth || fabs(d->tb_ps * 1e-12 / g_tdiv - 1) > 0.01)) g_again = 1;
    if (ok) R.at = now_us();
    return ok ? d : NULL;
}

/* ============================================================= tuning */
static double band_lo(void) { return SB_BAND[S.band].lo; }
static double band_hi(void) { return SB_BAND[S.band].hi; }

static void forget(void)                 /* what was heard belongs to another station */
{
    rds_clear(&V.rds);
    V.have = 0; V.lock = 0; V.quiet = 0;
    V.r = (sdr_res_t){ .snr = NAN, .depth = NAN };
    V.dbm = V.snr = NAN;
    if (g_shm) g_shm->gs_flush = g_shm->gs_w;
}

static int64_t g_still_us;               /* the frequency is changing: wait until then */
static void retune(void)
{
    forget();
    g_retune = 1;
    g_still_us = now_us() + (now_us() - g_moved_us < 700000 ? 300000 : 0);
    g_moved_us = now_us();
    g_dirty |= SD_ALL;
}

static int g_fine;                       /* 1 + the station that is looked at closely for its frequency */
static int g_check;                      /* 1 + the station whose sound tells whether its frequency is right */
static int stick_near(double f);
static void tune(double f)
{
    if (g_fine) { g_fine = 0; if (V.phase == SP_SCAN) V.phase = SP_VIEW; }
    g_check = 0;
    if (f < band_lo()) f = band_lo();
    if (f > band_hi()) f = band_hi();
    if (fabs(f - V.f) < 0.5) return;
    if ((f < SDR_BWL) != (V.f < SDR_BWL)) g_resetup = 1;
    V.f = S.f[S.band] = f;
    if (g_rtl && stick_near(f)) return;                  /* (within what the stick sends already: the sound goes on) */
    if (g_widefs > 0) g_widefs = GAP_WIDE;               /* (another station, another try) */
    tries_reset();
    retune();
}

static void tune_by(double step, int n)  /* onto the band's grid, then along it */
{
    double base = SB_BAND[S.band].base, k = (V.f - base) / step;
    k = n > 0 ? floor(k + 1e-6) + n : n < 0 ? ceil(k - 1e-6) + n : floor(k + 0.5);
    double f = base + k * step;
    if (f < band_lo() - 1) f = n ? base + floor((band_hi() - base) / step + 1e-6) * step : band_lo();      /* round at the ends */
    if (f > band_hi() + 1) f = n ? base + ceil((band_lo() - base) / step - 1e-6) * step : band_hi();
    tune(f);
}

static int g_best;                       /* go to the strongest station once the stations are known */
static double g_res;                     /* the list's frequencies are this far apart in the spectrum they come from */
static double side(void) { return S.mode == SDR_USB ? S.bw / 2 : S.mode == SDR_LSB ? -S.bw / 2 : 0; }     /* the channel's middle from its frequency */
static void band_to(int b, int seg)
{
    const sb_band_t *q = &SB_BAND[b];
    int was = V.f < SDR_BWL;
    g_fine = 0;
    S.band = b;
    S.mode = q->mode; S.bw = q->bw; S.step = q->step; S.span = q->span;
    V.nst = 0;
    if (seg >= 0 && seg < q->nseg) {
        const sb_seg_t *g = &SB_SEG[q->seg0 + seg];
        if (!(S.f[b] >= g->lo && S.f[b] <= g->hi)) S.f[b] = q->base + ceil(((g->lo + g->hi) / 2 - q->base) / q->step) * q->step;
        S.mode = g->mode;
        S.bw = SDR_BW[g->mode];
        S.step = g->mode == SDR_NFM ? 12.5e3 : q->step;
    } else g_best = !S.f[b] && b != SB_FREE && b != SB_VLF;
    if (!(S.f[b] > 0)) S.f[b] = band_start(b);
    V.f = S.f[b];
    if ((V.f < SDR_BWL) != was) g_resetup = 1;
    V.phase = SP_SCAN;
    retune();
}

static int seg_now(void)
{
    const sb_band_t *q = &SB_BAND[S.band];
    for (int i = 0; i < q->nseg; i++) if (V.f >= SB_SEG[q->seg0 + i].lo && V.f <= SB_SEG[q->seg0 + i].hi) return i;
    return -1;
}

/* stations that turned out not to be heard, although the spectrum promised it (two on one frequency): Next goes past them for ten
 * minutes */
static struct { double f; int64_t us; } g_deaf[16];
static int g_ndeaf;
static int gapless(void);
static int unheard(double f)
{
    for (int i = 0; i < 16; i++) if (g_deaf[i].us && fabs(g_deaf[i].f - f) < 1e3 && now_us() - g_deaf[i].us < 600000000) return gapless();
    return 0;
}

static uint64_t g_known;                 /* stations whose frequency has been looked at closely */
static void to_station(int at)
{
    tune(V.st[at].f);
    g_check = at + 1;
    if (g_res <= 0.4 * S.step || g_known >> at & 1) return;
    g_fine = at + 1; V.phase = SP_SCAN; g_retune = 1;
}

static void station(int dir)             /* 0: the strongest */
{
    if (!V.nst) { g_best = !dir; V.phase = SP_SCAN; g_retune = 1; say(0, 2500, "Looking for stations\xe2\x80\xa6"); return; }
    int at = -1;
    if (!dir) {                          /* (of a full band those that can be heard over the rest: within 4 dB of the best) */
        double top = -99;
        for (int i = 0; i < V.nst; i++) if (!unheard(V.st[i].f) && V.st[i].q > top) top = V.st[i].q;
        for (int i = 0; i < V.nst; i++) if (!unheard(V.st[i].f) && V.st[i].q >= top - 4 && (at < 0 || V.st[i].p > V.st[at].p)) at = i;
        if (at < 0) at = 0;
    }
    else if (dir > 0) { for (int i = 0; i < V.nst && at < 0; i++) if (V.st[i].f > V.f + 0.3 * S.step && !unheard(V.st[i].f)) at = i; if (at < 0) at = 0; }
    else { for (int i = V.nst - 1; i >= 0 && at < 0; i--) if (V.st[i].f < V.f - 0.3 * S.step && !unheard(V.st[i].f)) at = i; if (at < 0) at = V.nst - 1; }
    to_station(at);
}

/* ======================================================= the spectrum */
static float *g_sur;                     /* the survey: V^2 a bin, 0 .. 500 MHz, sums of g_nsur records */
static int g_nsur;
#define SUR_N 8192
#define SUR_DF (1e9 / SUR_N)

/* FM radio: the band in detail. The survey above looks for 66 us in all, with bins of 122 kHz: too rough where there is a station
 * every 200 kHz, and it was wrong by 2 dB and more about what falls onto one. This is 1.6 ms at 250 MSa/s with bins of 31 kHz
 * (0.9 dB, on records of a real band; more does not help), and the survey for all that is outside. Stations do not change their
 * strength, so it stays right, and a change of the station needs no record: straight to the next stream (work()) */
#define MAP_DF    (250e6 / 8192)
#define MAP_N     16384                  /* bins, to 500 MHz: four for one of the survey's */
#define MAP_STEP  1600                   /* the mixer's: 97.66 MHz */
#define MAP_M     8
#define MAP_SEG   1024                   /* pairs at 250 MHz / 8: the same bins, from MAP_AT on */
#define MAP_AT    2688
#define MAP_LO    87.2e6
#define MAP_HI    108.3e6
static float *g_map;
static int64_t g_map_us;                 /* when it was made; 0: there is none */
static int map_on(void) { return g_map_us && S.mode == SDR_FM && V.f > MAP_LO + 2e5 && V.f < MAP_HI - 2e5; }
#define BAND map_on() ? g_map : g_sur, map_on() ? MAP_N + 1 : SUR_N / 2 + 1, map_on() ? MAP_DF : SUR_DF

static double dbm(double v2) { return v2 > 0 ? 10 * log10(v2 / 50 / 1e-3) : -200; }
/* the same to 0.02 dB for thousands of values: a logarithm takes this CPU 10 us */
static float dbm_fast(float v2)
{
    static float m[129];
    if (!m[128]) for (int i = 0; i < 129; i++) m[i] = (float)(10 * log10(1 + i / 128.0));
    union { float f; uint32_t u; } x = { .f = v2 };
    if (!(v2 > 1e-30f)) return -200;
    return (float)((int)(x.u >> 23) - 127) * 3.0103f + m[((x.u & 0x7fffff) + 0x8000) >> 16] + 13.0103f;
}
static double vpc(void) { return MC_VD[g_vd] * g_probe[S.ch] / 25.0; }

static spd_t g_real, g_cplx;
static int g_real_n, g_real_seg, g_cplx_n, g_cplx_seg;
static float *g_p;                       /* room for 16384 bins */

static int plan_real(int n, int seg)
{
    if (g_real_n == n && g_real_seg == seg) return 0;
    spd_free(&g_real); g_real_n = 0;
    if (spd_init(&g_real, n, seg, SW_HANN, 0)) return -1;
    g_real_n = n; g_real_seg = seg;
    return 0;
}

static int plan_cplx(int n, int seg)
{
    if (g_cplx_n == n && g_cplx_seg == seg) return 0;
    spd_free(&g_cplx); g_cplx_n = 0;
    if (spd_init_complex(&g_cplx, n, seg, SW_HANN, 0)) return -1;
    g_cplx_n = n; g_cplx_seg = seg;
    return 0;
}

/* the record for a range; 0 ok */
static spd_rec_t g_rec;
static struct { int on, mirror; double base; } g_turn;       /* the record has the range folded down (sdr_look) */
static int range_post(double lo, double hi, double bins)
{
    spd_want_t w;
    memset(&w, 0, sizeof w);
    w.f_lo = lo < 0 ? 0 : lo; w.f_hi = hi > 500e6 ? 500e6 : hi;
    w.t = 1.5 * bins / (w.f_hi - w.f_lo);
    if (w.t > 0.4) w.t = 0.4;
    w.nch = w.nread = 1;
    /* (not "what there is will do": at a lower rate more of what is above folds into the picture) */
    if (spd_plan_record(&w, &g_rec)) return -1;
    spd_rec_t low;
    double base;
    int mirror;
    g_turn.on = 0;
    if (g_rec.t < 0.5 * w.t && g_nsur && !sdr_look(g_sur, SUR_N / 2 + 1, SUR_DF, w.f_lo, w.f_hi, w.t, &low, &base, &mirror) && low.t > 1.5 * g_rec.t) {
        g_rec = low;
        g_turn.on = 1; g_turn.mirror = mirror; g_turn.base = base;
    }
    scope(g_rec.depth, g_rec.tdiv);
    post(g_rec.fs, g_rec.n, g_rec.m, g_rec.d2, g_rec.step, 0, 0);
    DBG("view %g .. %g%s: %d points %g s/div fs %g n %d m %d d2 %d\n", w.f_lo, w.f_hi, g_turn.on ? " folded" : "", g_rec.depth, g_rec.tdiv, g_rec.fs, g_rec.n, g_rec.m, g_rec.d2);
    return 0;
}

/* its power, V^2 a bin, into g_p; bins, 0 none */
static int range_power(const spec_deep_t *d, double *f0, double *df)
{
    spd_info_t in;
    spd_cfg_t c = { .fs = d->fs, .vpc = vpc(), .overlap = 50, .max_seg = 1, .dc = 1, .clip_lo = -128, .clip_hi = 127 };
    memset(&in, 0, sizeof in);
    if (d->m > 1) {
        int seg = g_rec.seg < d->niq - DDC_SETTLE ? g_rec.seg : d->niq - DDC_SETTLE, n = 256;
        while (n < seg) n *= 2;
        if (n > 16384 || plan_cplx(n, seg)) return 0;
        if (!spd_iq(&g_cplx, &c, d->iq[S.ch], d->niq, d->m, d->d2, d->step, g_shm->mix, g_p, &in)) return 0;
    } else {
        int seg = g_rec.seg < d->nraw ? g_rec.seg : d->nraw, n = 256;
        while (n < seg) n *= 2;
        if (n > 16384 || plan_real(n, seg)) return 0;
        if (!spd_power(&g_real, &c, d->raw[S.ch] + d->nraw - seg, seg, g_p, &in)) return 0;
        in.f0 = 0;
    }
    if (g_turn.on) {
        if (g_turn.mirror) for (int i = 0, j = in.bins - 1; i < j; i++, j--) { float t = g_p[i]; g_p[i] = g_p[j]; g_p[j] = t; }
        in.f0 = g_turn.mirror ? g_turn.base - in.f0 - (in.bins - 1) * in.df : g_turn.base + in.f0;
    }
    *f0 = in.f0; *df = in.df;
    V.rbw = in.rbw;
    return in.bins;
}

static int by_float(const void *a, const void *b) { float x = *(const float *)a, y = *(const float *)b; return (x > y) - (x < y); }

static void scale(const float *x, int n, float *top, float *bot, float least)
{
    static float q[SV_TR];
    int m = 0;
    for (int i = 0; i < n; i++) if (isfinite(x[i])) q[m++] = x[i];
    if (m < 8) return;
    qsort(q, (size_t)m, sizeof *q, by_float);
    float b = 5 * floorf((q[m / 5] - 6) / 5), t = 5 * ceilf((q[m - 1] + 4) / 5);
    if (t < b + least) t = b + least;
    if (!(fabsf(*bot - b) < 6) || !(fabsf(*top - t) < 8) || q[m - 1] > *top - 1) { *bot = b; *top = t; }       /* (not with every record) */
}

static uint8_t shade(float v, float top, float bot)
{
    float q = (v - bot) / (top - bot) * 255;
    return !(q > 0) ? 0 : q > 255 ? 255 : (uint8_t)q;
}

/* the waterfall goes along with the frequency; another span starts it anew */
static void fall_to(double lo, double hi)
{
    double px = (lo - V.t0) / (hi - lo) * SV_TR;
    int n = fabs(px) < SV_TR ? (int)lrint(px) : SV_TR;
    if (fabs((hi - lo) - (V.t1 - V.t0)) > 1 || n >= SV_TR || n <= -SV_TR) { memset(V.wf, 0, sizeof V.wf); return; }
    if (n) for (int r = 0; r < SV_WFH; r++) {
        uint8_t *w = V.wf[r];
        if (n > 0) { memmove(w, w + n, (size_t)(SV_TR - n)); memset(w + SV_TR - n, 0, (size_t)n); }
        else { memmove(w - n, w, (size_t)(SV_TR + n)); memset(w, 0, (size_t)-n); }
    }
}

/* how strong the channel is, from the spectrum, as long as there is no piece
 * that says it better */
static void view_level(int nb, double f0, double df)
{
    double a = V.f + side() - S.bw / 2 - f0, in = 0;
    int k0 = (int)ceil(a / df), k1 = (int)floor((a + S.bw) / df), m = 0;
    if (k1 <= k0) { k0 = (int)lrint((a + S.bw / 2) / df) - 1; k1 = k0 + 2; }
    if (k0 < 0 || k1 >= nb) return;
    for (int i = k0; i <= k1; i++) in += g_p[i];
    for (int i = 0, st = nb / 2048 + 1; i < nb; i += st) g_p[m++] = g_p[i];
    qsort(g_p, (size_t)m, sizeof *g_p, by_float);
    double noise = g_p[m / 2] / 0.693 * (k1 - k0 + 1);       /* (the median of noise power is 0.69 of its mean) */
    V.dbm = dbm(in / 1.5);
    V.snr = in > noise * 1.02 ? 10 * log10(in / noise - 1) : -17;
    V.lock = V.snr > 6;
}

static uint32_t g_trace;                 /* counts the spectra */
static void view_take_in(const spec_deep_t *d)
{
    double f0, df, lo = V.f - S.span / 2, hi = V.f + S.span / 2;
    int nb = range_power(d, &f0, &df);
    if (!nb) return;
    double k0 = (lo - f0) / df, k1 = (hi - f0) / df;
    static float o[SV_TR];
    if (k1 - k0 > SV_TR) sfft_detect(g_p, nb, k0, k1, SV_TR, SD_POS, o); else sfft_curve(g_p, nb, k0, k1, SV_TR, o);
    for (int i = 0; i < SV_TR; i++) {
        double f = lo + (i + 0.5) * S.span / SV_TR, k = (f - f0) / df;
        V.tr[i] = f < 0 || k < 0 || k > nb - 1 ? NAN : (float)dbm(o[i]);
    }
    fall_to(lo, hi);
    V.t0 = lo; V.t1 = hi;
    scale(V.tr, SV_TR, &V.top, &V.bot, 40);
    memmove(V.wf[1], V.wf[0], sizeof V.wf - sizeof V.wf[0]);
    for (int i = 0; i < SV_TR; i++) V.wf[0][i] = isfinite(V.tr[i]) ? shade(V.tr[i], V.top, V.bot) : 0;
    if (!V.have) view_level(nb, f0, df);
    g_trace++;
    g_dirty |= SD_ALL;
}

/* the spectrum around the station out of the map (as good as it can be without a record) */
static void view_from_map(void)
{
    double lo = V.f - S.span / 2, hi = V.f + S.span / 2;
    static float o[SV_TR];
    sfft_curve(g_map, MAP_N + 1, lo / MAP_DF, hi / MAP_DF, SV_TR, o);
    for (int i = 0; i < SV_TR; i++) { double f = lo + (i + 0.5) * S.span / SV_TR; V.tr[i] = f < 0 ? NAN : (float)dbm(o[i]); }
    fall_to(lo, hi);
    V.t0 = lo; V.t1 = hi; V.rbw = 1.5 * MAP_DF;
    scale(V.tr, SV_TR, &V.top, &V.bot, 40);
    memmove(V.wf[1], V.wf[0], sizeof V.wf - sizeof V.wf[0]);
    for (int i = 0; i < SV_TR; i++) V.wf[0][i] = isfinite(V.tr[i]) ? shade(V.tr[i], V.top, V.bot) : 0;
    g_trace++;
    g_dirty |= SD_ALL;
}

/* the record for the map: 1 done */
static int map_take_in(const spec_deep_t *d)
{
    static int32_t z[2 * (MAP_SEG + DDC_SETTLE)];
    const int16_t *x = g_shm->liq[d - g_shm->deep];
    int64_t t = now_us();
    int looks = 0;
    if (plan_cplx(MAP_SEG, MAP_SEG)) return 0;
    spd_info_t in;
    spd_cfg_t c = { .fs = 250e6, .vpc = vpc(), .overlap = 50, .max_seg = 1, .dc = 0, .clip_lo = -128, .clip_hi = 127 };
    for (int i = 0; i <= MAP_N; i++) g_map[i] = g_sur[(i + 2) / 4] / (float)(4 * (g_nsur ? g_nsur : 1));
    const int from = (int)ceil(MAP_LO / MAP_DF), to = (int)floor(MAP_HI / MAP_DF);
    for (int a = 0; a + MAP_SEG + DDC_SETTLE <= d->nlq; a += MAP_SEG / 2) {
        for (int i = 0; i < 2 * (MAP_SEG + DDC_SETTLE); i++) z[i] = (int32_t)((uint32_t)(int32_t)x[2 * a + i] << d->lsh);
        if (!spd_iq(&g_cplx, &c, z, MAP_SEG + DDC_SETTLE, MAP_M, 1, MAP_STEP, g_shm->mix, g_p, &in)) return 0;
        for (int i = from; i <= to; i++) g_map[i] = looks ? g_map[i] + g_p[i - MAP_AT] : g_p[i - MAP_AT];
        looks++;
        if (!(looks & 15)) g_shm->alive_us = now_us();
    }
    if (looks < 8) return 0;
    for (int i = from; i <= to; i++) g_map[i] /= (float)looks;
    g_map_us = now_us();
    int64_t t1 = g_map_us;
    V.nst = sdr_band(g_map, MAP_N + 1, MAP_DF, band_lo(), band_hi(), SB_BAND[S.band].base, 100e3, 200e3, GAP_FM, V.st, SV_ST);       /* (whatever the knob's step is) */
    g_res = 0; g_known = 0;                                  /* (no closer look: they are where they are) */
    DBG("map: %d looks, read %d ms, spectrum in %d ms, %d stations in %d ms\n", looks, d->read_us / 1000, (int)((t1 - t) / 1000), V.nst, (int)((now_us() - t1) / 1000));
    if (g_debug) for (int i = 0; i < V.nst; i++) DBG("map: %.1f %.1f dB, %.1f over the rest at its best\n", V.st[i].f / 1e6, V.st[i].db, V.st[i].q);
    if (g_debug) { FILE *f = fopen("/tmp/dsomod-sdr.map", "w"); if (f) { fwrite(g_map, 4, MAP_N + 1, f); fclose(f); } }
    if (g_best) {
        g_best = 0;
        if (V.nst) station(0); else say(2, 4000, "No station found in this band");
    } else if (!V.nst) say(0, 2500, "No station found in this band");
    return 1;
}

/* the whole band for the list of its stations (Free: what the spectrum shows) */
static void scan_range(double *lo, double *hi)
{
    const sb_band_t *q = &SB_BAND[S.band];
    int g = seg_now();
    *lo = band_lo(); *hi = band_hi();
    if (g >= 0) { *lo = SB_SEG[q->seg0 + g].lo; *hi = SB_SEG[q->seg0 + g].hi; }
    if (S.band == SB_FREE || (q->nseg && g < 0)) { *lo = V.f - S.span / 2; *hi = V.f + S.span / 2; }
    if (*lo < band_lo()) *lo = band_lo();
    if (*hi > band_hi()) *hi = band_hi();
}

/* One record is an instant of 0.1 ms, and there an FM station is a thin line
 * wherever its sound has it at the moment, up to 75 kHz beside its frequency.
 * The mean of several records is a hump around the right place, 60 % as wide as
 * the channel, so that stations 200 kHz apart stay two. The others get a
 * smoother noise out of it. g_p of `want` answers to the same request, in g_p;
 * how many there are so far */
static int mean_of(int nb, double f0, double df, uint32_t request, int want)
{
    static float *sum;
    static int bins, have;
    static uint32_t id;
    static double at, res;
    if (!nb || (!sum && !(sum = malloc(16384 * sizeof *sum)))) return want;
    if (nb != bins || f0 != at || df != res || have >= want || request != id) have = 0;
    bins = nb; at = f0; res = df; id = request;
    for (int i = 0; i < nb; i++) sum[i] = have ? sum[i] + g_p[i] : g_p[i];
    if (++have == want) for (int i = 0; i < nb; i++) g_p[i] = sum[i] / (float)want;
    return have;
}

/* the channel beside the one that the list gave, with all that can be it. 1 = done */
static double fine_half(void) { return 1.5 * g_res + S.bw; }
static int fine_take_in(const spec_deep_t *d)
{
    double f0, df, rbw = V.rbw, half = fine_half(), near = (g_res > S.step ? g_res : S.step) * 1.01;
    sdr_st_t st[8];
    int at = g_fine - 1, nb = range_power(d, &f0, &df), b = -1, want = S.mode == SDR_FM ? 8 : 1;
    V.rbw = rbw;
    if (mean_of(nb, f0, df, d->id, want) < want) return 0;
    g_fine = 0;
    int n = nb ? sdr_stations(g_p, nb, f0, df, V.f - half + S.bw / 2, V.f + half - S.bw / 2, SB_BAND[S.band].base, S.step, S.mode == SDR_FM ? 0.6 * S.bw : S.bw, side(), -100, st, 8) : 0;      /* (there may be no quiet channel beside it) */
    for (int i = 0; i < n; i++) if (fabs(st[i].f - V.f) <= near && (b < 0 || st[i].p > st[b].p)) b = i;      /* (not the neighbour, if that is stronger) */
    DBG("closer: %d found, df %g: %.1f is at %.1f\n", n, df, V.f, b < 0 ? 0 : st[b].f);
    if (b < 0 || at >= V.nst) return 1;
    V.st[at].f = st[b].f;
    g_known |= 1ull << at;
    tune(st[b].f);
    g_check = at + 1;
    return 1;
}

/* the station came out of the list, and its sound says that the carrier is more than half a channel step beside it: go
 * there, once. (Tuned by hand it stays where it is) */
static void carrier_take_in(void)
{
    int at = g_check - 1;
    double n = floor(V.r.offset / S.step + 0.5);
    if (!g_check || (S.mode != SDR_FM && S.mode != SDR_NFM) || !(V.r.snr > 4.5)) return;
    g_check = 0;
    if (!n || fabs(V.r.offset) < 0.6 * S.step || fabs(n) > 2 || at >= V.nst) return;
    DBG("closer: %.1f is %.0f Hz off, so %.1f\n", V.f, V.r.offset, V.f + n * S.step);
    V.st[at].f = V.f + n * S.step;
    tune(V.st[at].f);
}

/* 1 = the list is there */
static int scan_take_in(const spec_deep_t *d)
{
    double f0, df, lo, hi, rbw = V.rbw;
    int nb = range_power(d, &f0, &df), want = S.mode == SDR_FM ? 8 : 4, have;
    V.rbw = rbw;
    if ((have = mean_of(nb, f0, df, d->id, want)) < want) {
        if (g_best) say(0, 1500, "Looking for stations\xe2\x80\xa6 %d of %d", have, want);
        return 0;
    }
    scan_range(&lo, &hi);
    double step = S.step;                /* a grid as fine as the spectrum can tell, at least */
    while (step < 0.4 * df) step *= 2;
    V.nst = nb ? sdr_stations(g_p, nb, f0, df, lo, hi, SB_BAND[S.band].base, step, S.mode == SDR_FM ? 0.6 * S.bw : S.bw, side(), S.mode == SDR_FM ? 8 : 10, V.st, 64) : 0;      /* (g_known has a bit for each) */
    g_res = df;
    g_known = 0;
    DBG("%d stations, df %g\n", V.nst, df);
    if (g_best) {
        g_best = 0;
        if (V.nst) station(0); else say(2, 4000, "No station found in this band");
    } else if (!V.nst && S.band != SB_FREE) say(0, 2500, "No station found in this band");
    return 1;
}

/* ============================================================ a piece */
static void pump_tick(void);

static double g_gain;                    /* the sound's, from piece to piece */
static double g_per = 0.5e-6;            /* seconds that reading a sample takes */
static int64_t g_heard_us;
static int16_t *g_pcm;
static int32_t *g_tmp;
#define PCM_MAX 80000                    /* a second and more of it */

static void wav_head(uint32_t h[11], uint32_t rate, uint32_t bytes)
{
    const uint32_t v[11] = { 0x46464952, 36 + bytes, 0x45564157, 0x20746d66, 16, 0x00010001, rate, rate * 2, 0x00100002, 0x61746164, bytes };
    memcpy(h, v, sizeof v);
}

/* a child writes to the stick: it can take seconds, and a job without a
 * heartbeat loses the screen */
static int beside(int (*fn)(void))
{
    pid_t p = fork();
    if (p < 0) return fn();
    if (!p) _exit(fn());
    int st = 0;
    for (pid_t w; (w = waitpid(p, &st, WNOHANG)) != p && (w >= 0 || errno == EINTR); ) {
        struct timespec n = { 0, 20000000 };
        g_shm->alive_us = now_us();
        nanosleep(&n, NULL);
    }
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

static char g_rec_file[96];
static uint32_t g_rec_rate, g_rec_bytes;
static int g_rec_n;                      /* samples to write */
static int rec_write(void)
{
    uint32_t h[11];
    /* without the stick this path is a folder in the scope's own flash */
    if (!usb_mounted()) return 2;
    int fd = open(g_rec_file, O_RDWR | O_CLOEXEC | (g_rec_bytes ? 0 : O_CREAT), 0644);
    if (fd < 0) return 1;
    wav_head(h, g_rec_rate, g_rec_bytes + (uint32_t)g_rec_n * 2);
    size_t n = (size_t)g_rec_n * 2;
    int bad = pwrite(fd, g_pcm, n, 44 + (off_t)g_rec_bytes) != (ssize_t)n || pwrite(fd, h, 44, 0) != 44 || fsync(fd);
    return close(fd) || bad;
}

static void rec_to(int on)
{
    if (on && !usb_mounted()) { say(2, 4000, "Save Sound: no USB stick"); on = 0; }
    if (V.rec && !on && V.rec_s > 0) say(1, 5000, "Saved to %s", g_rec_file + sizeof USB_ROOT);
    V.rec = on;
    V.rec_s = 0;
    g_rec_file[0] = 0;
    if (on) say(1, 4000, "Every piece of sound goes to the USB stick from now on");
}

static void rec_piece(int n, double rate)
{
    uint32_t r = (uint32_t)lrint(rate);
    if (!g_rec_file[0] || r != g_rec_rate) {         /* another rate is another file */
        char b[16];
        const char *u;
        sui_freq(V.f, b, sizeof b, &u);
        int i = 1;
        do snprintf(g_rec_file, sizeof g_rec_file, USB_ROOT "/dsomod_%s%s_%03d.wav", b, u, i); while (file_exists(g_rec_file) && ++i < 1000);
        g_rec_rate = r; g_rec_bytes = 0;
    }
    g_rec_n = n;
    int bad = beside(rec_write);
    if (bad) {
        V.rec = 0; g_rec_file[0] = 0;
        say(3, 6000, bad == 2 ? "Save Sound is off: the USB stick was pulled out" : "Save Sound is off: the USB stick did not take it");
        return;
    }
    g_rec_bytes += (uint32_t)n * 2;
    V.rec_s += n / rate;
}

/* the channel's spectrum and how it changes through the piece; how much is in
 * the channel and how far over the rest */
static void channel_look(const int16_t *iq, int n, double fs, double off, int mirror, double full)
{
    int N = 256;
    while (N < 4096 && N * S.bw / fs < 40) N *= 2;
    while (N > 64 && n / N < 4) N /= 2;
    sfft_t pl;
    if (sfft_init(&pl, N)) return;
    int rows = n / N < SV_CWH ? n / N : SV_CWH;
    double w = 1.25 * S.bw > 0.5 * fs ? fs : 2.5 * S.bw, mid = S.mode == SDR_USB ? S.bw / 2 : S.mode == SDR_LSB ? -S.bw / 2 : 0;
    if (mirror) { off = -off; }
    int32_t *z = malloc((size_t)N * 8 + (size_t)N * 4 * 2 + (size_t)N * 2);
    if (!z || rows < 1) { free(z); sfft_free(&pl); return; }
    float *sum = (float *)(z + 2 * N), *row = sum + N;
    int16_t *win = (int16_t *)(row + N);
    for (int i = 0; i < N; i++) win[i] = (int16_t)lrint(16383.5 * (1 - cos(2 * M_PI * i / N)));
    memset(sum, 0, (size_t)N * 4);
    static float rdb[SV_CWH][SV_CH];
    static int place[SV_CH];             /* the bin of each column */
    for (int i = 0; i < SV_CH; i++) place[i] = (int)lrint((off + mid + ((i + 0.5) / SV_CH - 0.5) * w) / fs * N + N / 2.0);
    double sc = full * full / 2 / (0.25 * N * N);    /* V^2 rms of a sine on a bin; full: volts a unit of the pairs */
    for (int r = 0; r < rows; r++) {
        const int16_t *x = iq + 2 * ((int64_t)(n - N) * r / (rows > 1 ? rows - 1 : 1));
        for (int i = 0; i < N; i++) { z[2 * i] = x[2 * i] * win[i] >> 3; z[2 * i + 1] = (mirror ? -x[2 * i + 1] : x[2 * i + 1]) * win[i] >> 3; }
        int e = 0;
        sfft_cfft_full(&pl, z, &e);
        float g = (float)ldexp(sc / (4096.0 * 4096), 2 * e);
        for (int k = 0; k < N; k++) {
            int b = (k + N / 2) & (N - 1);
            int64_t a = z[2 * b], c = z[2 * b + 1];
            row[k] = (float)(uint64_t)(a * a + c * c) * g;
            sum[k] += row[k];
        }
        for (int i = 0; i < SV_CH; i++) {
            int k = place[i];
            rdb[r][i] = k < 0 || k >= N ? NAN : dbm_fast(row[k]);
        }
        pump_tick();
    }
    for (int k = 0; k < N; k++) sum[k] /= (float)rows;
    for (int i = 0; i < SV_CH; i++) {
        int k = (int)lrint((off + mid + ((i + 0.5) / SV_CH - 0.5) * w) / fs * N + N / 2.0);
        V.ch[i] = k < 0 || k >= N ? NAN : (float)dbm(sum[k]);
    }
    /* in the channel, and the density beside it */
    double in = 0;
    int nin = 0, nq = 0;
    for (int k = 0; k < N; k++) {
        double f = (k - N / 2.0) * fs / N - off - mid;
        if (fabs(f) <= S.bw / 2) { in += sum[k]; nin++; }
        else if (fabs(f) > 0.6 * S.bw && fabs(f) < 0.45 * fs) row[nq++] = sum[k];
    }
    if (nq > 4 && nin) {
        qsort(row, (size_t)nq, sizeof *row, by_float);
        double noise = row[nq / 3] * 1.2 * nin;      /* (the third of them: a neighbour may be there) */
        V.dbm = dbm(in / 1.5);                       /* (Hann's noise bandwidth) */
        V.snr = in > noise * 1.02 ? 10 * log10(in / noise - 1) : -17;
    }
    V.chw = w;
    V.ctop = V.cbot = 0;
    scale(V.ch, SV_CH, &V.ctop, &V.cbot, 30);
    for (int r = 0; r < SV_CWH; r++) for (int i = 0; i < SV_CH; i++) {
        float v = rdb[r * rows / SV_CWH][i];
        V.cwf[r][i] = isfinite(v) ? shade(v, V.ctop + 3, V.cbot) : 0;
    }
    free(z);
    sfft_free(&pl);
}

/* n pairs to sound, from a record at fsr with ddc.h's m, d2 and the band's
 * middle at mid, its pairs >> lsh. cont: a piece of the Gapless stream, on
 * from the last one (wide: mixed by ddcw.h) */
static int sound(const int16_t *iq, int n, double fsr, int m, int d2, double mid, int lsh, int cont, int wide)      /* (R.run: runs, in g_runs) */
{
    static sdr_t p;
    double f = V.f, full;
    int D = m * d2, sh = wide ? ddcw_shift(d2) : ddc_shift(m, d2), o, joined = cont && g_cont.on;
    if (!joined) {
        memset(&p, 0, sizeof p);
        p.mode = S.mode; p.bw = S.bw;
        p.fs = fsr / D;
        double fa = sdr_alias(f, fsr, &p.mirror);
        p.off = fa - mid;
        p.deemph = S.mode == SDR_FM ? (S.deemph == 1 ? 50e-6 : S.deemph == 2 ? 75e-6 : 0) : 0;
        p.tick = pump_tick;
        p.lite = cont && S.mode == SDR_FM;
        p.runs = p.lite && R.run ? &g_runs : NULL;
        p.holes = p.lite && R.points ? &g_fmh : NULL;
        if (p.holes) { p.points = R.points; p.Tr = R.T; p.fs = g_shm->dreq.hop > 0 ? fsr / (DDCW_M * g_shm->dreq.hop) : 0; }
        if (sdr_plan(&p)) { say(3, 4000, "This bandwidth is too wide"); return -1; }
    }
    p.cont = cont ? &g_cont : NULL;
    /* a sine of A codes is A / 2 in ddc.h's pairs, times 2^14 (its table) and D^3, shifted; ddcw.h's first stage is a sum
     * of m, not a CIC of the third order */
    full = 2 * vpc() * ldexp(1.0 / (16384.0 * D * d2 * d2 * (wide ? 1 : m * m)), sh + lsh);
    int64_t t0 = now_us();
    if (p.holes) V.slim = 0;                         /* (its points show nothing beside the channel) */
    else if (!cont || t0 - G.look_us > (wide ? 20000000 : p.lite ? 3000000 : 1500000)) {      /* (Gapless: it costs a tenth of a second and more) */
        channel_look(iq, p.runs ? R.run * 2 : n, p.fs, p.off, p.mirror, full);
        G.look_us = t0;
        V.slim = 0;
    }
    if (g_retune || g_term) return -1;
    int64_t t1 = now_us();
    int fm = S.mode == SDR_FM && S.how != SDR_SMOOTH && !cont;      /* Smooth: no RDS, less to do */
    if (fm) rds_start(&V.rds, p.r1);
    o = sdr_run(&p, iq, n, g_pcm, g_tmp, PCM_MAX, cont ? &G.gain : &g_gain, &V.r, fm ? rds_feed : NULL, &V.rds);
    if (g_retune || g_term || o < 100) return -1;
    if (fm) rds_end(&V.rds);
    if (p.lite) V.snr = V.r.snr;                     /* (its pairs show nothing beside the channel) */
    if (p.holes) { double v = V.r.level * vpc() * ldexp(1, lsh - 9); V.dbm = dbm(v * v / 2); }       /* (ddch.h: 512 for a code) */
    V.rate = p.rate; V.secs = o / p.rate; V.fs = fsr; V.joined = joined;
    if (g_check) { carrier_take_in(); if (g_retune) return -1; }
    DBG("%s: %d pairs, look %lld ms, sound %lld ms, %.2f s at %.0f, %.1f dBm snr %.1f, offset %.0f, pilot %.0f, rds %d/%d\n", cont ? "gapless" : "piece", n, (long long)(t1 - t0) / 1000,
        (long long)(now_us() - t1) / 1000, V.secs, V.rate, V.dbm, V.snr, V.r.offset, V.r.pilot, V.rds.last, V.rds.total);
    if (p.holes) {
        DBG("holes: %.1f %% of the turns not sure, %d of %d runs not read in time, %d cut short; the ring %d per mille full, %u times over, %u short lists\n", 100 * V.r.doubt, V.r.missing, n / p.points, V.r.cut, (int)g_shm->sq_fill, g_shm->sq_over, g_shm->sq_cut);
        FILE *t = g_debug && file_exists("/tmp/dsomod-sdr-dump") ? fopen("/tmp/dsomod-sdr.points", "a") : NULL;      /* (to look at on a PC) */
        if (t) { double h[8] = { p.points, p.fs, p.Tr, p.off, p.mirror, n, o, joined }; fwrite(h, sizeof h, 1, t); fwrite(iq, 4, (size_t)n, t); fclose(t); }
    }
    return o;
}

/* the sound of n samples in g_pcm: its picture, the web page's file, the stick */
static void sound_out(int o)
{
    static int shut;                                 /* the last one was not sent */
    V.lock = V.snr < 4 ? 0 : S.mode == SDR_FM && V.r.pilot > 0 ? 2 : 1;
    V.quiet = S.squelch && !(V.snr >= S.squelch);
    for (int i = 0; i < SV_SND && !(V.gap && R.wide); i++) {
        int a = (int)((int64_t)o * i / SV_SND), b = (int)((int64_t)o * (i + 1) / SV_SND), l = 0, h = 0;
        for (int k = a; k < b; k++) { if (g_pcm[k] < l) l = g_pcm[k]; if (g_pcm[k] > h) h = g_pcm[k]; }
        V.lo[i] = (int8_t)(V.quiet ? 0 : l >> 8); V.hi[i] = (int8_t)(V.quiet ? 0 : h >> 8);
    }
    V.have = 1;
    g_dirty |= V.joined ? SD_PIECE : SD_ALL;
    if (V.quiet) { shut = 1; return; }
    /* a short rise and fall: no click where a piece begins and ends (Gapless: only where the sound begins) */
    int fade = (int)(0.004 * V.rate);
    for (int i = 0; i < fade && i < o / 2; i++) {
        if (!V.joined || shut) g_pcm[i] = (int16_t)(g_pcm[i] * i / fade);
        if (!V.gap || G.cut) g_pcm[o - 1 - i] = (int16_t)(g_pcm[o - 1 - i] * i / fade);
    }
    shut = 0;
    gen_feed(g_pcm, o, V.rate, V.gap);
    uint32_t h[11];
    char name[48];
    wav_head(h, (uint32_t)lrint(V.rate), (uint32_t)o * 2);
    /* parts were left out: which samples are real, behind the sound, for the web page (docs/WEB_API.md); others leave it alone */
    struct { uint32_t id, bytes; uint16_t version, n; int32_t deemph; } k = { 0x646d7364, 0, 1, 0, 0 };
    if (V.runs) {
        k.n = (uint16_t)g_runs.nmarks; k.bytes = 8 + 4u * k.n;
        k.deemph = S.deemph ? (int32_t)lrint(32768 * (1 - exp(-1 / ((S.deemph == 1 ? 50e-6 : 75e-6) * V.rate)))) : 0;
        h[1] += 8 + k.bytes;
    }
    snprintf(name, sizeof name, "/tmp/dsomod-sdr-%u.wav", (V.piece + 1) % SDR_WAVS);
    FILE *w = fopen(SDR_JSON ".wav", "w");
    if (w) {
        int ok = fwrite(h, 44, 1, w) == 1 && fwrite(g_pcm, 2, (size_t)o, w) == (size_t)o;
        if (V.runs) ok = ok && fwrite(&k, sizeof k, 1, w) == 1 && fwrite(g_marks, 4, k.n, w) == k.n;
        if (fclose(w) || !ok || rename(SDR_JSON ".wav", name)) unlink(SDR_JSON ".wav"); else V.piece++;
    }
    if (V.rec) rec_piece(o, V.rate);
}

static void piece(const spec_deep_t *d)
{
    int o = sound(g_shm->liq[d - g_shm->deep] + 2 * DDC_SETTLE, d->nlq - DDC_SETTLE, d->fs, d->m, d->d2, d->step * d->fs / DDC_TAB, d->lsh, 0, 0);
    if (o < 0) return;
    V.runs = 0;
    V.read_ms = d->read_us / 1000; V.wire_ms = d->wire_us / 1000; V.ddc_ms = d->ddc_us / 1000; V.mhz = d->mhz; V.smp = d->n;
    DBG("read %d ms (wire %d ms at %d MHz)\n", d->read_us / 1000, d->wire_us / 1000, d->mhz);
    sound_out(o);
}

/* Gapless: what proll.c left in the ring since the last time */
static void gap_fail(const char *why)
{
    g_nogap = 1; G.on = 0; V.gap = 0;
    say(3, 9000, "%s", why);
    g_retune = 1;
}

/* it cannot keep up: half the rate. 0: it is the lowest already */
static int gap_slower(void)
{
    const int dense = g_dense;
    tries_reset();
    if (R.points && dense) {
        D.again = INT64_MAX;
        DBG("gapless: not so many short holes here\n");
        G.on = 0;
        V.phase = SP_PLAN;
        return 1;
    }
    if (R.points) {                                      /* short holes: as many reads at every rate */
        g_holes = -1;
        DBG("gapless: no short holes here\n");
        G.on = 0;
        V.phase = SP_PLAN;
        return 1;
    }
    if (R.run) {                                         /* parts left out: the reader has the same to do at every rate */
        g_runsfs = 0;
        DBG("gapless: no parts left out here\n");
        G.on = 0;
        V.phase = SP_PLAN;
        return 1;
    }
    if (R.wide) {                                        /* a fast stream: a little slower, then only the others */
        g_widefs = R.fs * 0.95 > 7e6 ? R.fs * 0.95 : 0;
        DBG("gapless: too fast, now %.2f MSa/s at most\n", g_widefs / 1e6);
        G.on = 0;
        V.phase = SP_PLAN;
        return 1;
    }
    double less = S.mode == SDR_FM ? g_gapfs * 0.8 : g_gapfs / 2;
    if (less < (S.mode == SDR_FM ? 4 * S.bw : GAP_LEAST)) return 0;
    g_gapfs = less;
    DBG("gapless: too fast, now %.0f kSa/s at most\n", g_gapfs / 1e3);
    G.on = 0;
    V.phase = SP_PLAN;
    return 1;
}
/* the envelope's variation to dB over what falls onto the station (calculated, fm_clean(); GAP_SNR) */
static double fold_heard(double snr)
{
    return snr >= 10 ? snr : snr >= 7.7 ? 7 + (snr - 7.7) * 1.3 : snr >= 6.1 ? 5 + (snr - 6.1) * 1.25 : 5 + (snr - 6.1) * 1.67;
}
static void gap_seen(const char *why)
{
    int64_t t = now_us(), third = G.gap_us[2], last = G.gap_us[0];
    G.gap_us[2] = G.gap_us[1]; G.gap_us[1] = G.gap_us[0]; G.gap_us[0] = t;
    V.gaps += g_cont.on != 0;                            /* (before the first sound there is nothing to break) */
    g_cont.on = 0;
    DBG("gapless: a gap, %u: %s (the FPGA's ring was %d per mille full)\n", V.gaps, why, (int)g_shm->sq_fill);
    if (g_dense && R.points && last && t - last < 30000000) { gap_slower(); return; }      /* twice as many short holes are worth less than a sound without breaks */
    if (third && t - third < (R.wide ? 6000000 : 15000000)) gap_slower();     /* the fourth in a quarter of a minute. (A fast stream has no
                                                          * slower one that is as clean: with a gap now and then it still is far more than pieces) */
}

/* What the spectrum says about a rate is a guess: the stations beside this one count for less or more than they should,
 * or they were weaker at that moment. So the sound decides. A rate at which it is not clean is left for the next best one,
 * as long as that promises more, four at most; then the cleanest of them is taken. When the station was heard at none, it
 * goes on in pieces and starts over in five minutes. clean: this one's, dB, NOT_HEARD. 0: it stays */
#define NOT_HEARD -99
static int try_next(double clean)
{
    int n = __builtin_popcountll(g_skip), div = (int)lrint(250e6 / R.fs);
    sdr_rec_t r;
    if (clean > g_cleanest) { g_cleanest = clean; g_best_div = div; }
    if (div < 64) g_skip |= 1ull << div;
    DBG("gapless FM: by %d snr %.1f, %.0f dB clean\n", div, V.r.snr, clean);
    if (R.wide && div < 64 && n < (map_on() ? 1 : 3) && !sdr_gapless(BAND, V.f, S.bw, S.mode, g_gapfs, g_widefs, g_runsfs, S.mode == SDR_FM ? holes() : 0, g_skip, &r) &&
        r.wide && r.fold >= GAP_TRY && r.clean > g_cleanest + 2) ;
    else if (g_best_div == div) return 0;
    else if (g_best_div) g_div = g_best_div;
    else {
        g_unfit_db = fold_heard(V.r.snr);
        g_unheard = V.f;
        g_deaf[g_ndeaf].f = V.f; g_deaf[g_ndeaf].us = now_us(); g_ndeaf = (g_ndeaf + 1) % 16;
        g_unfit_us = now_us() + 300000000 - GAP_AGAIN;
    }
    G.on = 0;
    V.phase = SP_PLAN;
    return 1;
}
static void tries_reset(void) { g_dense = 0; memset(&D, 0, sizeof D); g_skip = 0; g_div = g_best_div = 0; g_cleanest = NOT_HEARD; g_unheard = 0; }

/* A programme with loud highs goes round more than once in a hole, and which turn it is cannot be told (fmh.h). Runs half as
 * long, twice as often, have holes half as long: more of the turns are sure then. They cost the processor more, and a weak
 * station has too little in each of them, so they are taken only when they are needed and do help. 1: the stream starts afresh */
#define DENSE_SNR 11.5
#define DENSE_IDLE 250                   /* per mille of the processor that have to be idle: they take 120 to 150 */

/* how much of the processor nobody used since the last call, per mille; at least two seconds, -1: not known yet */
static int idle_part(void)
{
    static int64_t at;
    static unsigned long long was_all, was_idle;
    static int part = -1;
    int64_t t = now_us();
    if (t - at < 2000000) return part;
    unsigned long long v[8] = { 0 }, all = 0;
    FILE *f = fopen("/proc/stat", "r");
    int n = f ? fscanf(f, "cpu %llu %llu %llu %llu %llu %llu %llu %llu", v, v + 1, v + 2, v + 3, v + 4, v + 5, v + 6, v + 7) : 0;
    if (f) fclose(f);
    if (n < 4) return part = -1;
    for (int i = 0; i < 8; i++) all += v[i];
    part = t - at < 6000000 && all > was_all ? (int)((v[3] - was_idle) * 1000 / (all - was_all)) : -1;
    at = t; was_all = all; was_idle = v[3];
    return part;
}

static int dense_pick(void)
{
    int64_t t = now_us();
    const int idle = idle_part();
    double by = V.secs / 3;
    if (!R.points) return 0;
    D.doubt = D.secs > 0 ? D.doubt + (V.r.doubt - D.doubt) * (by < 1 ? by : 1) : V.r.doubt;
    D.secs += V.secs;
    D.idle = idle < 0 || D.secs < 3 ? idle : (3 * D.idle + idle) / 4;
    if (D.secs < 2.5 || t < D.again) return 0;
    int go = 0;
    if (!g_dense) { if ((go = D.doubt > 0.1 && V.r.snr >= DENSE_SNR && D.idle >= DENSE_IDLE)) D.was = D.doubt; }
    else if (D.doubt > 0.8 * D.was) { go = 1; D.again = t + (60000000LL << D.vain); if (D.vain < 4) D.vain++; }      /* (each change is heard: a second of silence) */
    else if (D.secs > 60 && D.doubt < 0.05) { go = 1; D.again = t + 20000000; D.vain = 0; }
    if (!go) return 0;
    g_dense ^= 1;
    DBG("gapless: %.1f %% of the turns not sure, %d per mille idle, now %s\n", 100 * D.doubt, D.idle, g_dense ? "twice as many short holes" : "half as many short holes");
    D.secs = 0;
    g_div = (int)lrint(250e6 / R.fs);
    G.on = 0;
    V.phase = SP_PLAN;
    return 1;
}

static void stream_take(void)
{
    spec_shm_t *s = g_shm;
    int64_t t = now_us();
    if (s->sq_id != R.seq) {                             /* not there yet */
        if (t - G.start_us > 8000000) gap_fail("Gapless did not start: Pieces is Long for now (it needs phoenix 20250418 with dsomod's hooks)");
        return;
    }
    if (s->sq_state == -3) { g_holes = -1; G.on = 0; V.phase = SP_PLAN; DBG("gapless: no short holes here\n"); return; }
    if (s->sq_state == -2) { g_widefs = g_runsfs = 0; G.on = 0; V.phase = SP_PLAN; DBG("gapless: no fast streams here\n"); return; }
    if (s->sq_state < 0) { if (!gap_slower()) gap_fail("Gapless stopped: the scope's processor could not keep up. Pieces is Long for now"); return; }
    uint32_t w = s->sq_w;
    __sync_synchronize();
    if (w != G.last_w) { G.last_w = w; G.last_us = t; }
    else if (t - G.last_us > 3000000) { G.roll = 0; roll_to(1); G.last_us = t; DBG("gapless: nothing for 3 s, roll mode again\n"); }      /* phoenix left roll mode */
    V.cpu = s->sq_cpu;
    V.over = s->sq_clip > R.fs / 500;
    if (V.over && !S.vdiv) { g_resetup = 1; return; }
    double out = R.out;
    uint32_t gap = s->sq_gap, have = w - G.rd;
    G.cut = 0;
    if (R.run) {                                         /* whole runs, and none is lost without a note: a long pause is one between two of them */
        uint32_t nr = s->sq_nrun;
        __sync_synchronize();
        have = (nr - G.run) * (uint32_t)R.run;
        gap = G.gap;
        if (have > SPEC_RING - out / 4 || nr - G.run > SPEC_RUNS - 100) {
            G.run = nr - (uint32_t)(out * GAP_MINW / R.run); G.rd = G.run * (uint32_t)R.run; have = (nr - G.run) * (uint32_t)R.run;
            gap_seen("the receiver was late");
            if (!G.on) return;
        }
    }
    if (gap != G.gap) {                                  /* the FPGA's ring overran there: the sound before it first, if there is enough of it */
        int32_t left = (int32_t)(gap - G.rd);
        if (left < out / 10 || have > SPEC_RING - out / 4) {
            if (left > 0) G.rd = gap;
            G.gap = gap;
            have = w - G.rd;
            gap_seen("the reader was late");
            if (!G.on) return;
        } else { have = (uint32_t)left; G.cut = 1; }
    }
    if (have > SPEC_RING - out / 4) {                    /* the job was too slow: the ring is about to go round (it holds 2 s of FM radio, more of the others) */
        G.rd = w - (uint32_t)(out * GAP_MIN) - (R.wide ? (uint32_t)(out * (GAP_MINW - GAP_MIN)) : 0);
        if (R.points) G.rd -= G.rd % (uint32_t)R.points;
        have = w - G.rd;
        gap_seen("the receiver was late");
        if (!G.on) return;
    }
    if (have < out * (R.wide && g_cont.on ? GAP_MINW : GAP_MIN) && !G.cut) return;
    if (R.points && w > 0xf0000000u) { G.on = 0; V.phase = SP_PLAN; return; }        /* (whole runs only: after most of a day it starts anew) */
    int n = have > out * GAP_MAX ? (int)(out * GAP_MAX) : (int)have;
    if (n > GAP_PAIRS) n = GAP_PAIRS;
    if (R.points) n -= n % R.points;
    if (R.run) {
        static uint32_t at[MARKS_MAX];
        n = n / R.run < MARKS_MAX ? n / R.run : MARKS_MAX;
        for (int i = 0; i < n; i++) at[i] = s->sq_run[(G.run + (uint32_t)i) % SPEC_RUNS];
        /* a tenth of a second and more was not read: the sound starts anew behind it */
        double most = R.fs / (R.m * R.d2) / SDR_RUNS_HOP / 10;
        if (g_cont.on && at[0] - g_cont.u > most) { gap_seen("the reader was held up"); if (!G.on) return; }
        for (int i = 1; i < n; i++) if (at[i] - at[i - 1] > most) n = i;
        g_runs.at = at; g_runs.n = n; g_runs.pairs = R.run;
        G.run += (uint32_t)n;
        n *= R.run;
    }
    if (n < (int)have) G.cut = 0;                        /* (not its last part yet) */
    const int32_t *ring = (const int32_t *)(const void *)&s->liq[0][0];
    /* 16 bits for sdr.c: room for 4 times as strong at first; stronger later: smaller from then on */
    int first = (int)(SPEC_RING - (G.rd & (SPEC_RING - 1)));      /* pairs up to the ring's end, then from its start */
    if (first > n) first = n;
    int js = G.js < 0 ? 0 : G.js;
    for (int again = 0; ; again++) {
        if (G.js >= 0 || again) {
            uint32_t top = pairs16(G.iq, ring + 2 * (G.rd & (SPEC_RING - 1)), first, js);
            if (n > first) top |= pairs16(G.iq + 2 * first, ring, n - first, js);
            if (!(top >> js >> 14) || again) break;      /* (sdr.c, fm_lite(): under 16384) */
        }
        int32_t big = 0;
        for (int i = 0; i < n; i += 3) {                 /* (every third: the envelope does not jump) */
            const int32_t *x = ring + 2 * ((G.rd + (uint32_t)i) & (SPEC_RING - 1));
            int32_t a = x[0] < 0 ? -x[0] : x[0], b = x[1] < 0 ? -x[1] : x[1];
            if (a > big) big = a;
            if (b > big) big = b;
        }
        int was = js;
        while ((big >> js) > (G.js < 0 ? 6000 : S.mode == SDR_FM ? 14000 : 23000)) js++;
        if (js == was && G.js >= 0) break;
    }
    if (G.js >= 0 && js > G.js) {
        static sdr_t q;                                  /* (only mode and cont count) */
        q.mode = S.mode; q.cont = &g_cont;
        sdr_cont_scale(&q, js - G.js, &G.gain);
        DBG("gapless: stronger, pairs >> %d\n", js);
    }
    G.js = js;
    G.rd += (uint32_t)n;
    R.at = t;
    V.runs = R.run > 0;
    int o = sound(G.iq, n, R.fs, R.m, R.d2, R.mid, js, 1, R.wide);
    if (o < 0) return;
    V.read_ms = V.wire_ms = V.ddc_ms = 0; V.mhz = 0; V.smp = (int)(R.points ? n / R.points * (double)R.period : n * (double)R.m * R.d2);
    if (G.look && V.r.snr < GAP_SNR) {                   /* nothing of it is heard before it is known to be the station */
        if (!--G.look || (map_on() && V.r.snr < GAP_SNR - 1)) try_next(NOT_HEARD);
        return;
    }
    if (G.look) {
        double c = (R.points ? sdr_clean_holes : sdr_clean)(fold_heard(V.r.snr), R.share);
        if (R.points && V.r.doubt > 0.1 && (g_dense || V.r.snr < DENSE_SNR)) c -= 60 * (V.r.doubt - 0.1);        /* (a third: nothing was sure) */
        if (c < GAP_GOOD && !map_on() && try_next(c)) return;       /* (the map chose the best rate: no silence for another) */
    }
    G.look = 0;
    sound_out(o);
    dense_pick();
}

/* ================================================= the RTL-SDR stick
 * Its pairs come without a gap, whatever the station: no rate to choose, nothing folds. What takes time is another frequency
 * (30 ms). A sweep over the band makes the map: the spectrum, and the list of stations out of it; the middle of the map is
 * renewed from what is heard. */
#define UNIT 0.05                        /* dbm() of it is 0: levels are dB under a full converter, less the gain */
#define STICK_PIECE 0.5                  /* seconds of sound at a time, */
#define STICK_FIRST 0.3                  /* and of the first */
static struct {
    int on, sweeping, have, m, tight;    /* have: pairs in G.iq; tight: the processor did not keep up: FM radio without RDS */
    double fs, off, bw; int mode;
    int64_t again_us, view_us, look_us;
    unsigned rds_n;                      /* pieces since the last change */
    char err[96];
} K;

/* the spectrum on the screen. fresh: only with something new from the stick */
static void stick_view(int fresh)
{
    static float o[SV_TR];
    double lo = V.f - S.span / 2, hi = V.f + S.span / 2, f0 = 0, w;
    int n = 0, map = S.span > RX_WIDE * 1.001;
    if (fresh) { if (!((w = rx_live(lo, hi, map ? 0 : SV_TR, o)) > 0)) return; }
    else map = 1;
    if (map) {
        const float *m = rx_map(&f0, &n);
        if (!m) { if (!fresh) { fall_to(lo, hi); for (int i = 0; i < SV_TR; i++) V.tr[i] = NAN; V.t0 = lo; V.t1 = hi; } return; }
        double k0 = (lo - f0) / RX_DF, k1 = (hi - f0) / RX_DF;
        if (k1 - k0 > SV_TR) sfft_detect(m, n, k0, k1, SV_TR, SD_POS, o); else sfft_curve(m, n, k0, k1, SV_TR, o);
        for (int i = 0; i < SV_TR; i++) { double k = k0 + (i + 0.5) * (k1 - k0) / SV_TR; if (k < -0.5 || k > n - 0.5) o[i] = NAN; }
        w = 1.5 * RX_DF;
        if (!K.on || !S.listen) {
            memcpy(g_p, m, (size_t)n * sizeof *g_p);
            for (int i = 0; i < n; i++) g_p[i] *= (float)(1.5 * UNIT);
            view_level(n, f0, RX_DF);
        }
    }
    for (int i = 0; i < SV_TR; i++) V.tr[i] = isnan(o[i]) ? NAN : dbm_fast(o[i] * (float)UNIT);
    fall_to(lo, hi);
    V.t0 = lo; V.t1 = hi; V.rbw = w;
    scale(V.tr, SV_TR, &V.top, &V.bot, 40);
    memmove(V.wf[1], V.wf[0], sizeof V.wf - sizeof V.wf[0]);
    for (int i = 0; i < SV_TR; i++) V.wf[0][i] = isfinite(V.tr[i]) ? shade(V.tr[i], V.top, V.bot) : 0;
    g_trace++;
    g_dirty |= fresh ? SD_VIEW : SD_ALL;
}

/* Where the stick's middle has to be for the station, and what its pairs are made fewer by. In its middle the stick has a thin
 * line of its own: FM does not mind, for the others it stays outside of the channel */
static double stick_off(double *reach)
{
    double w = S.bw / 2, off = S.mode == SDR_FM || S.mode == SDR_NFM ? 0 : S.mode == SDR_USB ? 1500 : S.mode == SDR_LSB ? -1500 : w + 1500;
    *reach = fabs(off) + (S.mode == SDR_USB || S.mode == SDR_LSB ? S.bw : w);
    return off;
}
static int stick_listen(void)
{
    double reach, off = stick_off(&reach);
    K.on = K.sweeping = K.have = 0;
    K.m = S.mode == SDR_FM ? 4 : reach <= 14e3 ? 24 : 12;
    K.fs = RX_FS / K.m; K.off = off; K.mode = S.mode; K.bw = S.bw;
    if (rx_listen(V.f - off, K.m)) return -1;
    if (!rx_locked()) say(2, 5000, "The stick's tuner does not reach this frequency");
    K.on = 1; g_cont.on = 0; G.gain = 0; G.cut = 0;
    K.look_us = 0; K.view_us = now_us();
    memset(G.gap_us, 0, sizeof G.gap_us);
    V.of = (int)(STICK_PIECE * K.fs); V.fs = RX_FS;
    V.gap = S.listen; V.gaps = 0; V.share = 1; V.runs = 0; V.fold = NAN;
    return 0;
}
/* a turn of the knob inside of what comes already (not FM radio): only the mixer moves, and the sound goes on */
static int stick_near(double f)
{
    if (!K.on || V.phase != SP_READ || g_retune || K.mode != S.mode || K.bw != S.bw || S.mode == SDR_FM) return 0;
    double off = f - rx_middle(), pass = K.m == 24 ? 14e3 : 25e3, lo, hi;
    lo = off + (S.mode == SDR_USB ? 0 : S.mode == SDR_LSB ? -S.bw : -S.bw / 2); hi = lo + S.bw;
    if (lo < -pass || hi > pass || (S.mode != SDR_NFM && lo < 700 && hi > -700)) return 0;
    K.off = off;
    g_moved_us = now_us();
    stick_view(0);
    return 1;
}

/* n pairs of G.iq to sound */
static int stick_sound(int n)
{
    static sdr_t p;
    const int joined = g_cont.on, fm = S.mode == SDR_FM;
    if (!joined) {
        memset(&p, 0, sizeof p);
        p.mode = S.mode; p.bw = S.bw; p.fs = K.fs; p.off = K.off; p.tick = pump_tick;
        p.deemph = fm ? (S.deemph == 1 ? 50e-6 : S.deemph == 2 ? 75e-6 : 0) : 0;
        p.lite = fm; p.hifi = !K.tight; p.clean = fm;
        if (sdr_plan(&p)) { say(3, 4000, "This bandwidth is too wide"); return -1; }
    }
    p.off = K.off;
    p.cont = &g_cont;
    int64_t t0 = now_us();
    const double full = sqrt(2 * UNIT) / rx_full() / pow(10, rx_gain() / 200.0);
    if (t0 - K.look_us > (fm && V.calm ? 10000000 : 900000)) {      /* (150 ms of work, for the picture that the words are there instead of) */ channel_look(G.iq, n, p.fs, p.off, 0, full); K.look_us = t0; }
    if (g_retune || g_term) return -1;
    int64_t t1 = now_us();
    /* its name and text are known soon, and change seldom: then every fourth piece is enough, and every second one until then */
    if (!joined) K.rds_n = 0;
    const int rds = fm && !K.tight && (K.rds_n < 40 ? K.rds_n % 2 == 0 : K.rds_n % 4 == 0);
    K.rds_n++;
    if (rds) rds_start(&V.rds, p.r1);
    int o = sdr_run(&p, G.iq, n, g_pcm, g_tmp, PCM_MAX, &G.gain, &V.r, rds ? rds_feed : NULL, &V.rds);
    if (g_retune || g_term || o < 100) return -1;
    if (rds) rds_end(&V.rds);
    if (fm) { V.snr = V.r.snr; V.dbm = dbm(V.r.level * full * V.r.level * full / 2); }      /* (beside the channel are the neighbours) */
    V.rate = p.rate; V.secs = o / p.rate; V.joined = joined;
    if (g_check) { carrier_take_in(); if (g_retune) return -1; }
    DBG("stick: %d pairs, look %d ms, sound %d ms, %.2f s at %.0f, %.1f dB snr %.1f, offset %.0f, pilot %.0f, rds %d/%d, gain %.1f\n", n, (int)((t1 - t0) / 1000), (int)((now_us() - t1) / 1000), V.secs, V.rate,
        V.dbm, V.snr, V.r.offset, V.r.pilot, V.rds.last, V.rds.total, rx_gain() / 10.0);
    return o;
}

static void stick_gone(const char *why)
{
    K.on = K.sweeping = 0; V.gap = 0; V.rtl = -1;
    V.phase = SP_SETUP;
    K.again_us = now_us() + 1000000;
    snprintf(K.err, sizeof K.err, "%s", why);
    forget();
    DBG("stick: %s\n", why);
    g_dirty |= SD_ALL;
}

static void stick_take(void)
{
    int lost, n = rx_pairs(G.iq + 2 * K.have, GAP_PAIRS - K.have, &lost);
    int64_t t = now_us();
    if (n < 0) { stick_gone("The RTL-SDR stick was pulled out"); return; }
    K.have += n;
    V.over = rx_over();
    if (V.gain != rx_gain()) { V.gain = rx_gain(); g_dirty |= SD_STATE; }
    if (lost == 1) {                                     /* a click, and on it goes */
        int64_t third = G.gap_us[2];
        G.gap_us[2] = G.gap_us[1]; G.gap_us[1] = G.gap_us[0]; G.gap_us[0] = t;
        V.gaps++;
        DBG("stick: a gap, %u, after %.1f s\n", V.gaps, (t - G.gap_us[1]) * 1e-6);
        if (third && t - third < 15000000 && S.mode == SDR_FM && !K.tight) { K.tight = 1; g_cont.on = 0; rds_clear(&V.rds); DBG("stick: too much to do, now the short way without RDS\n"); }
    }
    if (!S.listen) { K.have = 0; if (t - K.view_us > 200000) { K.view_us = t; stick_view(1); } return; }
    if (K.have < (g_cont.on ? STICK_PIECE : STICK_FIRST) * K.fs) return;
    n = K.have; K.have = 0;
    int o = stick_sound(n);
    if (o < 0) return;
    sound_out(o);
    if (now_us() - K.view_us > (V.calm ? 1500000 : 450000)) { K.view_us = now_us(); stick_view(1); }
}

/* what to do next, as work() */
static void stick_work(void)
{
    int64_t t = now_us();
    if (!rx_is()) {
        if (V.rtl > 0) stick_gone("The RTL-SDR stick was pulled out");
        if (t < K.again_us) return;
        K.again_us = t + 1000000;
        g_shm->alive_us = t;
        rx_set(S.rf ? RFG[S.rf - 1] : -1, S.ppm);
        if (rx_open(K.err, sizeof K.err)) { if (!V.rtl) g_dirty |= SD_ALL; V.rtl = -1; return; }
        DBG("stick: %s, open in %d ms\n", rx_tuner(), (int)((now_us() - t) / 1000));
        V.rtl = 1; V.gain = rx_gain(); K.err[0] = 0; K.tight = 0;
        V.phase = SP_SCAN; g_retune = 0;
        g_dirty |= SD_ALL;
    }
    if (g_resetup) { g_resetup = 0; g_retune = 1; }
    if (g_retune) { g_retune = 0; K.on = K.sweeping = 0; V.gap = 0; if (V.phase != SP_SCAN) V.phase = SP_VIEW; }
    switch (V.phase) {
    case SP_SCAN: {                                          /* the band, for the list of its stations */
        static double lo, hi;
        static int64_t at;
        static int hops;
        if (!K.sweeping) {
            scan_range(&lo, &hi);
            if (hi - lo > 22e6) { lo = V.f - 11e6 > lo ? V.f - 11e6 : lo; hi = lo + 22e6 < hi ? lo + 22e6 : hi; }
            double more = (RX_MOST - (hi - lo)) / 2;         /* and what the screen shows beside its ends */
            if (more > S.span / 2) more = S.span / 2;
            K.sweeping = 1; at = t;
            hops = rx_sweep(lo - more, hi + more);
            if (hops < 1) { stick_gone("The RTL-SDR stick does not answer"); return; }
        }
        int left = rx_step();
        if (left < 0) { stick_gone("The RTL-SDR stick does not answer"); return; }
        if (V.gain != rx_gain()) { V.gain = rx_gain(); g_dirty |= SD_STATE; }
        if (left) { if (hops > 4) say(0, 300, "Looking for stations\xe2\x80\xa6 %d %%", 100 - 100 * left / hops); return; }
        double f0;
        int n;
        const float *m = rx_map(&f0, &n);
        K.sweeping = 0;
        V.phase = SP_VIEW;
        if (!m) return;
        double step = S.step, bw = S.bw;
        if (S.mode == SDR_FM) { step = 100e3; bw = 120e3; }
        while (step < 0.4 * RX_DF) step *= 2;
        V.nst = sdr_stations(m, n, f0, RX_DF, lo, hi, SB_BAND[S.band].base, step, bw, side(), S.mode == SDR_FM ? 7 : 10, V.st, SV_ST);
        g_res = 0; g_known = 0;                              /* (they are where they are: no closer look) */
        DBG("stick: %d hops in %d ms, %d stations, gain %.1f\n", hops, (int)((now_us() - at) / 1000), V.nst, rx_gain() / 10.0);
        if (g_debug) { unsigned c, a, b; int e; rx_trouble(&c, &a, &b, &e); DBG("stick: %u commands, %u again, %u failed (%d)\n", c, a, b, e); }
        if (g_best) {
            g_best = 0;
            if (V.nst) station(0); else say(2, 4000, "No station found in this band");
        } else if (!V.nst && S.band != SB_FREE) say(0, 2500, "No station found in this band");
        return; }
    case SP_VIEW: {
        double lo = V.f - S.span / 2, hi = V.f + S.span / 2;
        const int wide = S.span > RX_WIDE * 1.001;
        if (wide && (K.sweeping || !rx_covers(lo, hi))) {
            if (!K.sweeping) { if (t < g_still_us) { stick_view(0); return; } K.sweeping = 1; if (rx_sweep(lo, hi) < 1) { stick_gone("The RTL-SDR stick does not answer"); return; } }
            int left = rx_step();
            if (left < 0) { stick_gone("The RTL-SDR stick does not answer"); return; }
            if (left) return;
            K.sweeping = 0;
        }
        stick_view(0);
        if (S.listen || !wide) V.phase = SP_PLAN;
        else rx_forget();                                    /* the same once more: a spectrum that lives */
        return; }
    case SP_PLAN:
        if (t < g_still_us) return;                          /* (a knob that is being turned) */
        if (stick_listen()) { stick_gone("The RTL-SDR stick does not answer"); return; }
        V.phase = SP_READ;
        g_dirty |= SD_STATE;
        return;
    default:
        stick_take();
    }
}

/* ============================================================== status */
static void jtext(FILE *f, const char *s)
{
    for (; *s; s++) if (*s == '"' || *s == '\\') fprintf(f, "\\%c", *s); else if ((unsigned char)*s >= 32) fputc(*s, f);
}
static void jnum(FILE *f, const char *k, double v, const char *fmt)
{
    fprintf(f, ",\"%s\":", k);
    if (isfinite(v)) fprintf(f, fmt, v); else fputs("null", f);
}

static void status_write(int now)
{
    static int64_t at;
    int64_t t = now_us();
    static uint32_t piece;                   /* Gapless: told at once, else seldom (it takes time) */
    if (V.gap && V.piece != piece) now = 1;
    if (!now && t - at < (!V.web ? 2000000 : V.gap ? 1500000 : 400000)) return;
    piece = V.piece;
    at = t;
    struct stat st;
    V.web = !stat("/tmp/dsomod-sdr.web", &st) && time(NULL) - st.st_mtime >= -5 && time(NULL) - st.st_mtime < 8;
    FILE *f = fopen(SDR_JSON ".new", "w");
    if (!f) return;
    static const char *const PH[] = { "setup", "view", "scan", "read", "plan" };
    fprintf(f, "{\"open\":1,\"f\":%.1f,\"band\":%d,\"seg\":%d,\"mode\":\"%s\",\"bw\":%g,\"step\":%.6g,\"span\":%g,\"sound\":%d,\"deemph\":%d,\"squelch\":%d,\"input\":%d,\"range\":%d,\"listen\":%d,\"rec\":%d",
            V.f, S.band, seg_now(), SDR_NAMES[S.mode], S.bw, S.step, S.span, S.how, S.deemph, S.squelch, S.ch + 1, S.vdiv, S.listen, V.rec);
    fprintf(f, ",\"phase\":\"%s\",\"at\":%d,\"of\":%d,\"piece\":%u,\"quiet\":%d,\"lock\":%d,\"over\":%d", PH[V.phase], V.at, V.of, V.piece, V.quiet, V.lock, V.over);
    jnum(f, "rate", V.have ? V.rate : NAN, "%.0f"); jnum(f, "secs", V.have ? V.secs : NAN, "%.3f");
    fprintf(f, ",\"samples\":%d,\"read_ms\":%d,\"wire_ms\":%d,\"ddc_ms\":%d,\"wire_mhz\":%d", V.smp, V.read_ms, V.wire_ms, V.ddc_ms, V.mhz);
    fprintf(f, ",\"gen\":%d,\"gen_state\":%d,\"gen_dry\":%u,\"gen_late\":%u", S.gen, V.gen, g_shm->gs_under, g_shm->gs_late);
    if (g_rtl) { fprintf(f, ",\"rtl\":%d,\"tuner\":\"%s\",\"gain\":%d,\"gain_db\":%.1f,\"ppm\":%d", V.rtl, rx_tuner(), S.rf, V.gain / 10.0, S.ppm); }
    fprintf(f, ",\"gapless\":%d,\"joined\":%d,\"gaps\":%u,\"reader_cpu\":%.1f,\"share\":%.2f,\"dense\":%d,\"idle\":%.1f", V.gap, V.joined, V.gaps, V.cpu / 10.0, V.gap ? V.share : 1.0, V.gap && g_dense, D.idle / 10.0);
    jnum(f, "dbm", V.dbm, "%.1f"); jnum(f, "snr", V.snr, "%.1f"); jnum(f, "offset", V.have && (S.mode == SDR_FM || S.mode == SDR_NFM) ? V.r.offset : NAN, "%.0f");
    jnum(f, "dev", V.have && V.r.dev > 0 ? V.r.dev : NAN, "%.0f"); jnum(f, "depth", V.have ? V.r.depth : NAN, "%.3f"); jnum(f, "fs", V.have ? V.fs : NAN, "%.0f");
    const rds_t *r = &V.rds;
    fprintf(f, ",\"rds\":{\"pi\":%d,\"pty\":%d,\"kind\":\"%s\",\"tp\":%d,\"ta\":%d,\"good\":%d,\"all\":%d,\"name\":\"", r->pi, r->pty, rds_pty(r->pty), r->tp, r->ta, r->blocks - r->bad, r->blocks);
    jtext(f, r->name); fputs("\",\"text\":\"", f); jtext(f, r->text); fputs("\",\"clock\":\"", f); jtext(f, r->clock);
    fputs("\"},\"stations\":[", f);
    for (int i = 0; i < V.nst; i++) fprintf(f, "%s[%.0f,%.1f]", i ? "," : "", V.st[i].f, V.st[i].db);
    /* (the trace as text: made when it is new, not with every piece of a stream) */
    static char trace[SV_TR / 2 * 6 + 8];
    static uint32_t made;
    if (made != g_trace) {
        char *o = trace;
        made = g_trace;
        for (int i = 0; i + 1 < SV_TR && V.t1 > V.t0 && o < trace + sizeof trace - 8; i += 2) {
            float a = V.tr[i], b = V.tr[i + 1], v = a > b ? a : b;
            if (i) *o++ = ',';
            o += isfinite(v) && fabsf(v) < 999 ? sprintf(o, "%d", (int)lrintf(v)) : sprintf(o, "null");
        }
        *o = 0;
    }
    fprintf(f, "],\"t0\":%.0f,\"t1\":%.0f,\"top\":%g,\"bot\":%g,\"trace\":[%s", V.t0, V.t1, V.top, V.bot, trace);
    fputs("],\"message\":\"", f);
    jtext(f, V.msg);
    fputs("\"}\n", f);
    if (fclose(f) || rename(SDR_JSON ".new", SDR_JSON)) unlink(SDR_JSON ".new");
}

/* ======================================================= the soft keys */
enum { A_NONE, A_BAND, A_PART, A_MODE, A_BW, A_STEP, A_LISTEN, A_GEN, A_BEST, A_HOW, A_SQ, A_REC, A_SPAN, A_IN, A_VD, A_DE, A_RF, A_PPM, A_CLOSE };
static const struct { const char *label; int lists; } ITEM[] = {
    [A_BAND] = { "Band", 1 }, [A_PART] = { "Part", 1 }, [A_MODE] = { "Mode", 1 }, [A_BW] = { "Bandwidth", 1 }, [A_STEP] = { "Step", 1 },
    [A_LISTEN] = { "Listen", 1 }, [A_GEN] = { "Gen Sound", 1 }, [A_BEST] = { "Strongest", 0 }, [A_HOW] = { "Pieces", 1 }, [A_SQ] = { "Squelch", 1 }, [A_REC] = { "Save Sound", 1 },
    [A_SPAN] = { "Span", 1 }, [A_IN] = { "Input", 1 }, [A_VD] = { "Range", 1 }, [A_DE] = { "De-emphasis", 1 }, [A_RF] = { "Gain", 1 }, [A_CLOSE] = { "Close", 0 },
};
static const uint8_t MENUS[2][4][MENU_ITEMS] = {
    { { A_BAND, A_PART, A_MODE, A_BW, A_STEP }, { A_LISTEN, A_GEN, A_BEST, A_SQ, A_REC }, { A_HOW, A_SPAN, A_IN, A_VD, A_DE }, { A_CLOSE } },
    { { A_BAND, A_PART, A_MODE, A_BW, A_STEP }, { A_LISTEN, A_GEN, A_BEST, A_SQ, A_REC }, { A_RF, A_SPAN, A_DE, A_NONE, A_CLOSE } } };
#define PAGES (g_rtl ? 3 : 4)
#define MENU MENUS[g_rtl]
#define NSPANS (g_rtl ? 9 : 12)          /* (a stick's spectrum is put together: 20 MHz take it 1.7 s) */
static int g_page;
static int64_t g_list_us;

static int near(const double *v, int n, double x)
{
    int b = 0;
    for (int i = 1; i < n; i++) if (fabs(v[i] - x) < fabs(v[b] - x)) b = i;
    return b;
}

static int choices(int a, int *cur, char t[MENU_LIST][20])
{
    int n = 0;
    *cur = 0;
    switch (a) {
    case A_BAND: for (; n < SB_N; n++) snprintf(t[n], 20, "%s", SB_BAND[n].name); *cur = S.band; break;
    case A_PART: for (; n < SB_BAND[S.band].nseg; n++) snprintf(t[n], 20, "%s", SB_SEG[SB_BAND[S.band].seg0 + n].name); *cur = seg_now(); break;
    case A_MODE: for (; n < SDR_MODES; n++) snprintf(t[n], 20, "%s", SUI_MODE[n]); *cur = S.mode; break;
    case A_BW: for (; n < 5; n++) sui_hz(BWS[S.mode][n], t[n], 20); *cur = near(BWS[S.mode], 5, S.bw); break;
    case A_STEP: for (; n < 13; n++) sui_hz(STEPS[n], t[n], 20); *cur = near(STEPS, 13, S.step); break;
    case A_SPAN: for (; n < NSPANS; n++) sui_hz(SPANS[n], t[n], 20); *cur = near(SPANS, NSPANS, S.span); break;
    case A_RF: snprintf(t[n++], 20, "Auto"); for (; n < 13; n++) snprintf(t[n], 20, "%.1f dB", RFG[n - 1] / 10.0); *cur = S.rf; break;
    case A_LISTEN: snprintf(t[0], 20, "Off"); snprintf(t[1], 20, "On"); n = 2; *cur = S.listen; break;
    case A_GEN: for (; n < 6; n++) snprintf(t[n], 20, "%s", GENV[n]); *cur = S.gen; break;
    case A_REC: snprintf(t[0], 20, "Off"); snprintf(t[1], 20, "On"); n = 2; *cur = V.rec; break;
    case A_HOW: for (; n < SDR_HOWS; n++) snprintf(t[n], 20, "%s", HOW[n]); *cur = S.how; break;
    case A_SQ: for (; n < 5; n++) { if (n) snprintf(t[n], 20, "%d dB", SQ[n]); else snprintf(t[n], 20, "Off"); if (SQ[n] == S.squelch) *cur = n; } break;
    case A_IN: snprintf(t[0], 20, "CH1"); snprintf(t[1], 20, "CH2"); n = 2; *cur = S.ch; break;
    case A_DE: for (; n < 3; n++) snprintf(t[n], 20, "%s", DEEMPH[n]); *cur = S.deemph; break;
    case A_VD:
        snprintf(t[n++], 20, "Auto");
        for (int s = 0; s < MC_NS && n < MENU_LIST; s++) { double v = MC_VD[s] * g_probe[S.ch]; if (v < 0.9995) snprintf(t[n++], 20, "%.4g mV/div", v * 1e3); else snprintf(t[n++], 20, "%.4g V/div", v); }
        *cur = S.vdiv;
        break;
    }
    return n;
}

static void choose(int a, int k)
{
    switch (a) {
    case A_BAND: if (k != S.band) band_to(k, -1); break;
    case A_PART: band_to(S.band, k); break;
    case A_MODE: if (k != S.mode) { S.mode = k; S.bw = SDR_BW[k]; V.nst = 0; retune(); } break;
    case A_BW: S.bw = BWS[S.mode][k]; V.nst = 0; retune(); break;
    case A_STEP: S.step = STEPS[k]; break;
    case A_SPAN: S.span = SPANS[k]; retune(); break;
    case A_LISTEN: S.listen = k; g_retune = 1; break;
    case A_GEN: S.gen = k; g_gen.bad = 0; if (k && !S.listen) { S.listen = 1; g_retune = 1; } break;
    case A_REC: rec_to(k); if (V.rec && !S.listen) { S.listen = 1; g_retune = 1; } break;
    case A_HOW: S.how = k; g_nogap = 0; g_gapfs = GAP_FS; g_widefs = GAP_WIDE; g_runsfs = GAP_RUNS; g_holes = 0; g_unfit_us = 0; tries_reset(); g_retune = 1;
        if (k == SDR_GAPLESS) g_resetup = 1;                 /* the rate goes by what is at the input: now, not when the receiver was opened */
        break;
    case A_SQ: S.squelch = SQ[k]; break;
    case A_IN: if (k != S.ch) { S.ch = k; g_resetup = 1; V.nst = 0; retune(); } break;
    case A_VD: S.vdiv = k; g_resetup = 1; retune(); break;
    case A_DE: S.deemph = k; if (g_rtl) g_retune = 1; break;
    case A_RF: S.rf = k; rx_set(k ? RFG[k - 1] : -1, S.ppm); rx_forget(); break;
    }
    g_dirty |= SD_ALL;
}

static void act(int a)
{
    if (a == A_BEST) station(0);
    else if (a == A_CLOSE) g_quit = 1;
}

static void list_close(void) { if (V.m.sel >= 0) { V.m.sel = -1; g_dirty |= SD_ALL; } }

static void menu_fill(void)
{
    menu_t *m = &V.m;
    static char t[MENU_LIST][20];
    snprintf(m->title, sizeof m->title, "%s", WHO);
    snprintf(m->page, sizeof m->page, "%d/%d", (g_page + 1) & 7, PAGES);
    for (int i = 0; i < MENU_ITEMS; i++) {
        int a = MENU[g_page][i], cur = 0;
        memset(&m->it[i], 0, sizeof m->it[i]);
        if (!a || (a == A_PART && !SB_BAND[S.band].nseg)) continue;
        if (a == A_DE && S.mode != SDR_FM) continue;
        m->it[i].on = 1;
        m->it[i].action = !ITEM[a].lists;
        snprintf(m->it[i].label, sizeof m->it[i].label, "%s", ITEM[a].label);
        int n = choices(a, &cur, t);
        if (a == A_BW && n) sui_hz(S.bw, m->it[i].value, sizeof m->it[i].value);
        else if (n) snprintf(m->it[i].value, sizeof m->it[i].value, "%s", cur >= 0 ? t[cur] : "\xe2\x80\x94");
        if (i == m->sel && n) { m->nlist = n; m->cur = cur; memcpy(m->list, t, sizeof m->list); }
    }
}

/* codes as in meter.c: F1 .. F5 2..6, page 7, V0 45 / 46 and push 33, H-POS
 * 41 / 42 and 31, Level 43 / 44 and 32, T/DIV 51 / 52 and 36 */
static void key(int code, int value)
{
    int knob = code >= PANEL_KNOB_FIRST && code <= PANEL_KNOB_LAST;
    if (knob ? value != 0 : value != 1) return;
    static char t[MENU_LIST][20];
    if (code >= 2 && code <= 6) {
        int i = code - 2, a = MENU[g_page][i], cur = 0;
        if (!V.m.it[i].on) return;
        if (!ITEM[a].lists) { list_close(); act(a); g_dirty |= SD_ALL; return; }
        int n = choices(a, &cur, t);
        if (V.m.sel == i && n) choose(a, (cur + 1) % n);
        V.m.sel = i;
        g_list_us = now_us();
        g_dirty |= SD_ALL;
        return;
    }
    if ((code == 45 || code == 46) && V.m.sel >= 0) {
        int a = MENU[g_page][V.m.sel], cur = 0, n = choices(a, &cur, t), k = cur + (code == 45 ? 1 : -1);
        if (k >= 0 && k < n) choose(a, k);
        g_list_us = now_us();
        g_dirty |= SD_ALL;
        return;
    }
    static long long last;
    static int run;
    long long now = now_us();
    if (knob) { run = now - last < 100000 ? run + 1 : 0; last = now; }
    int fast = run > 12 ? 10 : run > 5 ? 3 : 1;
    switch (code) {
    case 45: case 46: tune_by(S.step, (code == 45 ? 1 : -1) * fast); break;
    case 41: case 42: tune(V.f + (code == 41 ? 1 : -1) * S.step / 10); break;          /* between the channels */
    case 43: case 44: station(code == 43 ? 1 : -1); break;
    case 51: case 52: {
        int k = near(SPANS, NSPANS, S.span) + (code == 51 ? -1 : 1);
        if (k >= 0 && k < NSPANS) { S.span = SPANS[k]; g_retune = 1; g_moved_us = now; g_dirty |= SD_ALL; }
        break; }
    case 36: S.span = SB_BAND[S.band].span; g_retune = 1; g_dirty |= SD_ALL; break;
    case 31: tune_by(S.step, 0); break;
    case 33: if (V.m.sel >= 0) list_close(); else tune_by(S.step, 0); break;
    case 19: case 32: station(0); break;                     /* Auto, Level push */
    case 21: choose(A_LISTEN, !S.listen); break;             /* Run/Stop */
    case 9: choose(A_REC, !V.rec); break;                    /* Save */
    case 15: case 16: if (!g_rtl) choose(A_IN, code - 15); break;        /* CH1, CH2 */
    case 7: g_page = (g_page + 1) % PAGES; V.m.sel = -1; g_dirty |= SD_ALL; break;
    case 1: if (V.m.sel >= 0) list_close(); else g_quit = 1; break;
    }
}

static void item(int a)                  /* a menu item from elsewhere on the screen */
{
    list_close();
    for (int p = 0; p < PAGES; p++) for (int i = 0; i < MENU_ITEMS; i++) if (MENU[p][i] == a) { g_page = p; menu_fill(); key(2 + i, 1); return; }
}

/* a click on the spectrum tunes there, the wheel turns on by a step (over the
 * spectrum: the span); the rest as in meter.c */
static void clicks(void)
{
    static const uint8_t CARD[4] = { A_BAND, A_MODE, A_BW, A_STEP };
    ptr_ev_t e;
    int id, twice;
    while (!(g_dirty & SD_ALL) && mouse_read(&g_mouse, &e, &id, &twice)) {
        if (e.type == PTR_WHEEL && e.wheel) {
            int up = e.wheel > 0, n = abs(e.wheel);
            if (id == MS_PLOT) { key(up ? 51 : 52, 0); continue; }
            if (id >= MS_KEY && id < MS_KEY + MENU_ITEMS) { if (!ITEM[MENU[g_page][id - MS_KEY]].lists) continue; V.m.sel = id - MS_KEY; }
            if (V.m.sel >= 0) up = !up;                      /* (a list goes down with the wheel) */
            for (; n > 0; n--) key(up ? 45 : 46, 0);
            continue;
        }
        if (e.type != PTR_DOWN) continue;
        if (e.btn == PTR_RIGHT) { key(1, 1); continue; }
        if (e.btn != PTR_LEFT) continue;
        if (id == MS_PLOT) {
            double f = sui_plot_f(&V, &S, e.x), base = SB_BAND[S.band].base;
            int at = -1;                                     /* a station near the place, else the next step */
            for (int i = 0; i < V.nst; i++) if (fabs(V.st[i].f - f) < S.span * 6 / SV_TR && (at < 0 || V.st[i].p > V.st[at].p)) at = i;
            if (at >= 0) to_station(at); else tune(base + floor((f - base) / S.step + 0.5) * S.step);
        }
        else if (id == MS_PAGE) key(7, 1);
        else if (id == MS_OUT) list_close();
        else if (id >= MS_CARD && id < MS_CARD + 4) item(CARD[id - MS_CARD]);
        else if (id >= MS_LIST && id < MS_CARD) { choose(MENU[g_page][V.m.sel], id - MS_LIST); list_close(); }
        else if (id >= MS_KEY && id < MS_PAGE) { if (V.m.sel == id - MS_KEY) list_close(); else key(2 + id - MS_KEY, 1); }
    }
}

/* ============================================================ commands */
static const struct { const char *name; int a; } NAMES[] = {
    { "freq", 0 }, { "band", A_BAND }, { "part", A_PART }, { "mode", A_MODE }, { "bw", A_BW }, { "step", A_STEP }, { "span", A_SPAN },
    { "listen", A_LISTEN }, { "gen", A_GEN }, { "pieces", A_HOW }, { "squelch", A_SQ }, { "save", A_REC }, { "input", A_IN }, { "range", A_VD }, { "deemph", A_DE }, { "gain", A_RF }, { "ppm", A_PPM }, { "do", -1 },
};
#define NNAMES ((int)(sizeof NAMES / sizeof *NAMES))
static const char *const DO[4] = { "best", "next", "prev", "scan" };

/* "98.1M", "1008k", "98.1" (below 1000: MHz), "98100000"; 0: no number */
static double freq_of(const char *s)
{
    char *e;
    double v = strtod(s, &e);
    while (*e == ' ') e++;
    if (e == s || !(v > 0)) return 0;
    if (*e == 'k' || *e == 'K') return v * 1e3;
    if (*e == 'm' || *e == 'M') return v * 1e6;
    if (*e && strncasecmp(e, "hz", 2)) return 0;
    return *e ? v : v < 1000 ? v * 1e6 : v;
}

static int text_fits(const char *t, const char *v)           /* the beginning of a choice, without blanks */
{
    for (; *v; t++) {
        if (*t == ' ') continue;
        if (*v == ' ') { v++; t--; continue; }
        if (!*t || (*t | 32) != (*v | 32)) return 0;
        v++;
    }
    return 1;
}

/* does it (go) or only looks whether it is a command; 0 ok */
static int command(const char *n, const char *v, int go)
{
    static char t[MENU_LIST][20];
    int i = 0, cur, k = -1;
    while (i < NNAMES && strcasecmp(n, NAMES[i].name)) i++;
    if (i == NNAMES) return -1;
    if (g_rtl ? NAMES[i].a == A_IN || NAMES[i].a == A_VD || NAMES[i].a == A_HOW : NAMES[i].a == A_RF || NAMES[i].a == A_PPM) return -1;       /* (the other source's) */
    if (NAMES[i].a == A_PPM) {
        char *e;
        long x = strtol(v, &e, 10);
        if (e == v || *e || x < -200 || x > 200) return -1;
        if (go && x != S.ppm) { S.ppm = (int)x; rx_set(S.rf ? RFG[S.rf - 1] : -1, S.ppm); V.phase = SP_SCAN; g_retune = 1; }
        return 0;
    }
    if (!NAMES[i].a) {
        double f = freq_of(v);
        if (!(f >= SB_BAND[SB_FREE].lo && f <= SB_BAND[SB_FREE].hi)) return -1;
        if (go) { if (f < band_lo() || f > band_hi()) { S.f[SB_FREE] = f; band_to(SB_FREE, -1); return 0; }
            for (i = 0; i < V.nst && fabs(V.st[i].f - f) > 1; i++) {}
            if (i < V.nst) to_station(i); else tune(f); }
        return 0;
    }
    if (NAMES[i].a < 0) {
        while (++k < 4 && strcmp(v, DO[k])) {}
        if (k == 4) return -1;
        if (go) { if (k == 3) { V.nst = g_fine = 0; V.phase = SP_SCAN; g_retune = 1; } else station(k == 0 ? 0 : k == 1 ? 1 : -1); }
        return 0;
    }
    if (NAMES[i].a == A_BW || NAMES[i].a == A_SPAN || NAMES[i].a == A_STEP) {       /* numbers: the nearest one */
        char *e;
        double x = strtod(v, &e);
        if (e == v || !(x > 0)) return -1;
        if (*e == 'k' || *e == 'K') x *= 1e3; else if (*e == 'M' || *e == 'm') x *= 1e6;
        if (go) choose(NAMES[i].a, NAMES[i].a == A_BW ? near(BWS[S.mode], 5, x) : NAMES[i].a == A_SPAN ? near(SPANS, NSPANS, x) : near(STEPS, 13, x));
        return 0;
    }
    if (!go && NAMES[i].a == A_PART) return 0;               /* (its list is the band's) */
    if (NAMES[i].a == A_BAND) {                              /* the usual short names */
        static const struct { const char *s, *l; } SHORT[] = { { "lw", "longwave" }, { "mw", "mediumwave" }, { "sw", "shortwave" }, { "ham", "amateur" } };
        for (k = 0; k < 4; k++) if (!strcasecmp(v, SHORT[k].s)) v = SHORT[k].l;
        k = -1;
    }
    int m = choices(NAMES[i].a, &cur, t);
    for (int q = 0; q < m && k < 0; q++) if (text_fits(t[q], v)) k = q;
    if (k < 0) return -1;
    if (go) choose(NAMES[i].a, k);
    return 0;
}

static void cmds(void)
{
    char l[64], n[16], v[24];
    FILE *f = fopen(SDR_CMD, "r+");
    if (!f) return;
    if (flock(fileno(f), LOCK_EX)) {}
    while (fgets(l, sizeof l, f)) if (sscanf(l, "%15s %23[^\n]", n, v) == 2) command(n, v, 1);
    if (ftruncate(fileno(f), 0)) {}
    fclose(f);
    g_dirty |= SD_ALL;
}

/* ============================================================ the job */
static int phoenix_away(void)
{
    static int64_t at;
    static int away;
    int64_t t = now_us();
    if (t - at > 300000) { at = t; away = file_exists(PHOENIX_STOPPED); }
    return away;
}

/* keys, heartbeat, the screen. all: the graphs too (not while a piece is
 * being worked on: they would show half of it) */
static int64_t g_pumped;
static void pump(int all)
{
    static int64_t drawn, tried;
    static int cost;
    int64_t t = g_pumped = now_us();
    g_shm->alive_us = t;
    if (phoenix_away()) g_term = 1;
    if (g_term) return;
    while (g_shm->key_r != g_shm->key_w) {
        spec_key_t k = g_shm->keys[g_shm->key_r % SPEC_KEYS];
        g_shm->key_r++;
        key(k.code, k.value);
    }
    if (g_mouse.fd > 0) clicks();
    else if (t - tried > 3000000) { tried = t; if (!mouse_open(&g_mouse, 0, 0, 800, 480, 0)) g_dirty |= SD_ALL; }
    int at = V.phase != SP_READ ? 0 : g_rtl ? K.have : G.on ? (int)(g_shm->sq_id == R.seq ? g_shm->sq_w - G.rd : 0) : g_shm->deep_at;
    if (at != V.at) { V.at = at; R.at = t; if (t - drawn > 400000 && !(G.on && R.wide) && !(g_rtl && V.calm)) g_dirty |= SD_STATE; }
    if (V.m.sel >= 0 && t - g_list_us > 4000000) list_close();
    int what = g_dirty & (all || g_retune ? SD_ALL | SD_PIECE | SD_VIEW | SD_STATE : SD_STATE);
    /* (Gapless: the sound comes first, the screen follows twice a second at most, with a fast stream every five seconds) */
    if (!what || t - drawn < (cost > 40000 ? 2 * cost : 60000) + (g_rtl && V.calm && !(what & SD_ALL) ? 10 * cost : 0) + (!G.on || what & SD_ALL ? 0 : !R.wide ? 400000 : what & SD_STATE ? 1000000 : 5000000)) return;
    g_dirty &= what & SD_ALL ? 0 : ~what;
    if (g_told_us && t > g_told_us) { g_told_us = 0; V.msg[0] = 0; V.msg_kind = 0; }
    menu_fill();
    V.calm = (G.on && R.wide) || (g_rtl && K.on && S.listen && S.mode == SDR_FM);
    if (!V.calm) V.slim = 0;
    sui_draw(&S, &V, what);
    V.slim = 1;                                          /* (until the channel was looked at again) */
    sui_spots(&g_mouse, &S, &V);
    drawn = now_us();
    cost = (int)(drawn - t);
    DBG("drawn in %d ms, %s\n", cost / 1000, what & SD_ALL ? "all" : what & SD_PIECE ? "piece" : what & SD_VIEW ? "spectrum" : "state");
}

static void pump_tick(void) { if (now_us() - g_pumped > 60000) pump(0); }

static void hint(void)                   /* nothing else to say */
{
    if (g_rtl && V.rtl <= 0) say(2, 0, "%s: plug it in, it is found by itself", K.err[0] ? K.err : "Looking for the RTL-SDR stick");
    else if (V.over) say(2, 0, g_rtl ? "The signal is too strong for the stick: choose a lower Gain or a shorter antenna" : "The input is too strong: choose a larger Range or a shorter antenna");
    else if (!S.listen) say(0, 0, "Listen is off: press Run/Stop to hear this station");
    else if (gapless() && S.mode == SDR_FM && g_unfit_us) say(2, 0, "In pieces: this station needs a tuned antenna for Gapless (now %+.0f dB, %.0f needed)", g_unfit_db, GAP_FM);
    else if (V.have && !V.lock) say(0, 0, "Only noise here. Auto goes to the strongest station, the Level knob to the next one");
    else if (V.quiet) say(0, 0, "Squelch: too weak to open");
    else if (g_gen.on && !V.gen) say(0, 0, "Gen Sound: the generator is being set, a few seconds\xe2\x80\xa6");
    else if (V.gen > 0) say(0, 0, "The sound is at GEN OUT, up to %s: headphones or an amplifier", GENV[g_gen.level]);
    else if (V.have && !V.web) say(0, 0, "To hear it: the scope's web page, SDR, Play. Or Gen Sound: at GEN OUT");
    else if (V.have) say(0, 0, "Auto: strongest station.  Level: next station.  V0: step.  T/DIV: span");
    else say(0, 0, "Waiting for the first piece of sound\xe2\x80\xa6");
}

/* FM radio in Gapless with the map there: no record is needed for another station */
static int straight(void) { return S.listen && gapless() && map_on() && g_unheard != V.f; }

/* what to do next; called again and again */
static void work(void)
{
    static int asked, tries, nview;
    static int64_t view_us;
    const spec_deep_t *d;
    if (g_resetup) { g_resetup = 0; g_retune = 0; V.phase = SP_SETUP; asked = tries = 0; g_nsur = 0; g_map_us = 0; V.over = 0; G.on = V.gap = 0; }
    if (g_retune) { g_retune = 0; asked = nview = 0; G.on = V.gap = 0; if (V.phase != SP_SETUP && V.phase != SP_SCAN) V.phase = straight() ? SP_PLAN : SP_VIEW; if (V.phase == SP_PLAN) { int64_t t = now_us(); view_from_map(); DBG("spectrum out of the map in %d ms\n", (int)((now_us() - t) / 1000)); } }
    if (G.roll && !G.on && V.phase != SP_PLAN) roll_to(0);     /* records need phoenix's normal mode */
    if (g_again) { g_again = 0; if (asked && !G.on) { DBG("other settings than asked for: sent again\n"); asked = 0; g_depth = 0; g_tdiv = 0; } }
    /* no answer for long: a command was lost, phoenix takes its time */
    if (asked && now_us() - R.at > 12000000 + (int64_t)(R.n * g_per * 2e6)) { DBG("no record\n"); asked = 0; g_depth = 0; g_tdiv = 0; R.at = now_us(); setf(":RUNning ON"); }
    switch (V.phase) {
    case SP_SETUP:                                           /* V/div, and all that is there up to 500 MHz */
        if (!asked) {
            input_to();
            scope(40000, 2e-6);
            g_set_us = now_us() + 100000;
            post(1e9, SPEC_MAXPTS, 1, 1, 0, 0, 0);
            asked = 1;
            return;
        }
        if (!(d = take())) return;
        {
            int pk = -d->lo[S.ch] > d->hi[S.ch] ? -d->lo[S.ch] : d->hi[S.ch];
            V.over = d->clipped[S.ch] > d->n / 2000;
            DBG("input: peak %d, clipped %d, step %d\n", pk, d->clipped[S.ch], g_vd);
            if (!S.vdiv && tries < 12) {
                int k = g_vd;
                if (V.over) k++;
                else while (k > 0 && pk * MC_VD[g_vd] / MC_VD[k - 1] < 100) k--;
                if (k >= MC_NS) k = MC_NS - 1;
                if (k != g_vd) { vdiv_to(k); tries++; g_nsur = 0; return; }      /* (the same request: the next record answers it) */
            }
            spd_info_t in;
            spd_cfg_t c = { .fs = d->fs, .vpc = vpc(), .overlap = 50, .max_seg = 3, .dc = 1, .clip_lo = -128, .clip_hi = 127 };
            if (plan_real(SUR_N, SUR_N) || !spd_power(&g_real, &c, d->raw[S.ch], d->nraw, g_p, &in)) return;
            for (int i = 0; i <= SUR_N / 2; i++) g_sur[i] = g_nsur ? g_sur[i] + g_p[i] : g_p[i];
            if (++g_nsur < 4) return;
            if (g_debug) { FILE *f = fopen("/tmp/dsomod-sdr.sur", "w"); if (f) { fwrite(g_sur, 4, SUR_N / 2 + 1, f); fclose(f); } }
        }
        V.phase = !g_fine && (V.nst || S.band == SB_FREE) && !(S.band == SB_FM && S.mode == SDR_FM) ? SP_VIEW : SP_SCAN;
        asked = 0;
        return;
    case SP_SCAN:
        if (S.band == SB_FM && S.mode == SDR_FM && !g_fine) {        /* FM radio: the map */
            if (!asked) {
                scope(400000, 1e-4);
                post(250e6, 399984, MAP_M, 1, MAP_STEP, 1, 1);
                asked = 1;
                return;
            }
            if (!(d = take()) || !map_take_in(d)) return;
            asked = 0;
            if (g_retune) { V.phase = SP_VIEW; return; }     /* (to the strongest one) */
            V.phase = straight() ? SP_PLAN : SP_VIEW;
            if (V.phase == SP_PLAN) view_from_map();
            return;
        }
        if (!asked) {
            double lo, hi;
            scan_range(&lo, &hi);
            if (g_fine) {
                double h = fine_half(), b = 50 * h / S.bw;
                if (range_post(V.f - h, V.f + h, b < 60 ? 60 : b > 1000 ? 1000 : b)) { g_fine = 0; V.phase = SP_VIEW; return; }
                asked = 1;
                return;
            }
            if (range_post(lo, hi, 3 * (hi - lo) / S.bw > 700 ? 700 : 3 * (hi - lo) / S.bw < 200 ? 200 : 3 * (hi - lo) / S.bw)) { V.phase = SP_VIEW; return; }
            asked = 1;
            return;
        }
        if (!(d = take())) return;
        if (!(g_fine ? fine_take_in(d) : scan_take_in(d))) return;       /* (the same request: the next record answers it) */
        V.phase = SP_VIEW;
        asked = 0;
        return;
    case SP_VIEW:
        if (!asked) {
            if (range_post(V.f - S.span / 2, V.f + S.span / 2, 300)) { say(3, 0, "The scope cannot show this range"); return; }
            asked = 1; nview = 0;
            return;
        }
        if (!(d = take())) return;
        view_take_in(d);
        view_us = now_us();
        nview++;
        if (S.listen && now_us() - g_moved_us > 700000) { V.phase = SP_PLAN; asked = 0; }
        return;
    case SP_PLAN: {
        sdr_rec_t r;
        if (straight() && now_us() < g_still_us) return;     /* (a knob that is being turned) */
        int64_t plan_us = now_us();
        int fits = gapless() && !sdr_gapless(BAND, V.f, S.bw, S.mode, g_gapfs, g_widefs, g_runsfs, S.mode == SDR_FM ? holes() : 0, g_skip, &r);
        if (gapless() && S.mode == SDR_FM) {                 /* a band full of stations does not fit into the rate: only one that stands out does */
            double db = fits ? r.fold : -99;
            if (g_unheard && now_us() > g_unfit_us + GAP_AGAIN) { tries_reset(); fits = !sdr_gapless(BAND, V.f, S.bw, S.mode, g_gapfs, g_widefs, g_runsfs, holes(), 0, &r); db = fits ? r.fold : -99; }
            if (g_unheard == V.f) { fits = 0; db = g_unfit_db; }
            int div;
            FILE *t = fopen("/tmp/dsomod-sdr-div", "r");          /* (for trials: this divider) */
            if (t) { if (fscanf(t, "%d", &div) == 1 && !plan_div(div, &r)) { fits = 1; db = r.fold = 99; r.clean = 99; } fclose(t); }
            if (g_div && !plan_div(g_div, &r)) { fits = 1; r.fold = db = GAP_FM; r.clean = g_cleanest; }
            else fits = fits && (db >= GAP_TRY || file_exists("/tmp/dsomod-sdr-anyway"));      /* (the file: to see what the processor does) */
            DBG("gapless FM: %.1f dB over the rest at best, %s (chosen in %d ms, %d ms after the change)\n", db, fits ? "go" : "not enough", (int)((now_us() - plan_us) / 1000), (int)((now_us() - g_moved_us) / 1000));
            sdr_rec_t all;                                   /* (what is said about it: without parts left out) */
            if (!fits && r.run && !sdr_gapless(BAND, V.f, S.bw, S.mode, g_gapfs, g_widefs, 0, holes(), g_skip, &all)) db = all.fold;
            g_unfit_db = db;
            if (fits) g_unfit_us = 0; else if (g_unheard != V.f) g_unfit_us = now_us();
        }
        if (gapless() && (fits || S.mode != SDR_FM)) {
            if (!fits) {
                say(3, 0, "This frequency cannot be received");
                V.phase = SP_VIEW; asked = 0; g_moved_us = now_us() + 3000000;
                return;
            }
            DBG("gapless: fs %g (by %d%s), %.1f dB over the rest, m %d d2 %d, %.0f pairs a second, %.0f %% received, %.0f dB clean\n", r.fs, r.div, r.period ? ", short holes" : r.run ? ", parts left out" : r.wide ? ", fast" : "",
                r.fold, r.m, r.d2, r.out, 100 * r.share, r.clean);
            V.fold = r.fold;
            roll_to(1);
            post_as(r.fs, 0, r.m, r.d2, r.step, 0, r.div, &r);
            V.of = (int)(R.out * GAP_MIN); V.share = r.period ? 1 : r.share;
            g_cont.on = 0; G.on = 1; G.js = -1; G.rd = G.last_w = G.gap = G.run = 0; G.cut = 0; G.gain = 0;
            G.start_us = G.last_us = now_us(); G.look_us = 0;
            memset(G.gap_us, 0, sizeof G.gap_us);
            G.look = S.mode == SDR_FM && !g_div && !file_exists("/tmp/dsomod-sdr-anyway") ? 2 : 0;
            V.gap = 1; V.gaps = 0;
            g_heard_us = now_us();
            V.phase = SP_READ; asked = 1;
            g_dirty |= SD_STATE;
            return;
        }
        if (G.roll) {                                        /* from a stream to pieces: phoenix has to leave roll mode first, which takes it a while */
            V.phase = SP_VIEW; asked = 0;
            return;
        }
        if (sdr_choose(g_sur, SUR_N / 2 + 1, SUR_DF, V.f, S.bw, S.mode, S.how == SDR_GAPLESS ? SDR_LONG : S.how, g_per, g_shm->deep_ok > 1, &r)) {
            say(3, 0, "This frequency cannot be received");
            V.phase = SP_VIEW; asked = 0; g_moved_us = now_us() + 3000000;
            return;
        }
        DBG("listen: %d points %g s/div fs %g (by %d), %.3f s, %.1f dB over the rest, m %d d2 %d\n", r.depth, r.tdiv, r.fs, r.div, r.t, r.fold, r.m, r.d2);
        V.fold = r.fold;
        scope(r.depth, r.tdiv);
        post(r.fs, r.n, r.m, r.d2, r.step, 1, r.div);
        g_heard_us = now_us();
        V.phase = SP_READ; asked = 1;
        g_dirty |= SD_STATE;
        return; }
    case SP_READ:
        if (G.on) { stream_take(); return; }
        if (!(d = take())) return;
        if (d->n > 100000) g_per = 0.5 * g_per + 0.5 * d->read_us * 1e-6 / d->n;
        if (d->clipped[S.ch] > d->n / 500 && !S.vdiv) { g_resetup = 1; return; }
        V.over = d->clipped[S.ch] > d->n / 500;
        piece(d);
        g_heard_us = now_us();
        if (gapless() && g_unfit_us && now_us() - g_unfit_us > GAP_AGAIN) { g_resetup = 1; return; }       /* is the antenna tuned now? */
        if (now_us() - view_us > 60000000) { V.phase = SP_VIEW; asked = 0; }      /* the spectrum, once a minute */
        return;
    }
}

static spec_shm_t *shm_make(void)
{
    int fd = open(SPEC_SHM, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (fd < 0) return NULL;
    struct stat st;
    if (fstat(fd, &st) || st.st_size != (off_t)sizeof(spec_shm_t))
        if (ftruncate(fd, 0) || ftruncate(fd, sizeof(spec_shm_t))) { close(fd); return NULL; }
    spec_shm_t *s = mmap(NULL, sizeof *s, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (s == MAP_FAILED) return NULL;
    s->alive_us = now_us();
    s->on = 0; s->keys_on = 0; s->img_ready = -1; s->full = 0;
    s->keymask[0] = s->keymask[1] = 0xffffffffu;             /* every key */
    s->key_r = s->key_w;
    s->deep_r = s->deep_w;
    spd_mix_table(s->mix);
    s->size = sizeof *s;
    s->version = SPEC_VERSION;
    __sync_synchronize();
    s->magic = SPEC_MAGIC;
    return s;
}

static int job_pid(void);
static int job_source(void);
static int job(void)
{
    int lk = open(SDR_LOCK, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    for (int i = 0; lk < 0 || flock(lk, LOCK_EX | LOCK_NB); i++) {      /* (with the other source: it is being closed) */
        if (lk < 0 || job_source() == g_rtl || i > 300) { fprintf(stderr, "sdr: it is open already\n"); return 1; }
        usleep(50000);
    }
    if (ftruncate(lk, 0)) {}
    dprintf(lk, "%d %d\n", (int)getpid(), g_rtl);
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_term;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
    sa.sa_handler = on_kick;
    sigaction(SIGUSR1, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);
    g_debug = getenv("SDR_DEBUG") != NULL;
    if (file_exists("/tmp/dsomod-sdr.debug") && freopen("/tmp/dsomod-sdr.log", "a", stderr)) { setvbuf(stderr, NULL, _IOLBF, 0); g_debug = 1; }
    set_load();
    V.m.sel = -1;
    V.bot = -90; V.top = -40;
    for (int i = 0; i < SV_TR; i++) V.tr[i] = NAN;
    g_chan = g_bwl = g_vd = -1;
    if (!(S.f[S.band] > 0)) { g_best = S.band != SB_FREE && S.band != SB_VLF; S.f[S.band] = band_start(S.band); }
    V.f = S.f[S.band];
    forget();
    g_resetup = 1;
    g_p = malloc(16385 * sizeof *g_p);
    g_sur = malloc((SUR_N / 2 + 1) * sizeof *g_sur);
    g_map = malloc((MAP_N + 1) * sizeof *g_map);
    g_pcm = malloc(PCM_MAX * sizeof *g_pcm);
    g_tmp = malloc(PCM_MAX * sizeof *g_tmp);
    G.iq = malloc(GAP_PAIRS * 2 * sizeof *G.iq);
    if (!g_p || !g_sur || !g_map || !g_pcm || !g_tmp || !G.iq || mui_open()) { fprintf(stderr, "sdr: no screen or no memory\n"); return 1; }
    mui_status("Starting\xe2\x80\xa6");
    int rc = 0;
    const char *who = NULL;
    for (int i = 0; i < 24 && (who = view_wait(VIEW_SDR, 500)) && !g_term; i++) {}      /* it puts its settings back first */
    if (who) { toast(": another screen is still closing"); rc = 1; goto out; }
    if (!(g_shm = shm_make())) { toast(": not enough memory"); rc = 1; goto out; }      /* (the shared memory only after that: the other screen removes its file as the last thing it does, and phoenix would not find ours) */
    g_shm->keys_on = 1; g_shm->full = 2; g_shm->on = 1;
    if (settings_save()) { toast(": the scope does not answer"); rc = 1; goto out; }
    if (g_rtl) {                                             /* nothing of the scope's inputs is used: it has less to do then */
        setf(":RUNning STOP");
        if (file_exists(GEN_SAVED)) gen_back();
        goto loop;
    }
    for (int i = 0; i < 40 && !g_shm->deep_ok && !g_term; i++) { g_shm->alive_us = now_us(); ins_pause(50); }      /* (pdeep.c sees the file with phoenix's next round) */
    setf(":RUNning ON");
    for (int i = 0; i < 60 && !g_shm->deep_ok && !g_term; i++) { g_shm->alive_us = now_us(); ins_pause(50); }
    if (!g_shm->deep_ok) { toast_post("SDR needs phoenix 20250418 with dsomod's hooks"); rc = 1; goto back; }
    if (file_exists(GEN_SAVED)) gen_back();                  /* (left behind by a job that died) */
    setf(":ACQuire:TYPE NORMal");
    setf(":TIMebase:POSition 0");
    setf(":TRIGger:MODE EDGE");
    setf(":TRIGger:SWEep AUTO");
loop:
    g_dirty = SD_ALL;
    while (!g_term && !g_quit) {
        if (g_kick) { g_kick = 0; cmds(); status_write(1); }
        if (g_dead > 6) { toast(": the scope stopped answering"); rc = 1; break; }
        if (g_rtl) stick_work(); else work();
        gen_tend();
        /* Gapless: before the other programs, or whatever starts beside it (a shell script, a page of the
         * web server) breaks the sound; the FPGA's reader in phoenix has real-time priority anyway */
        static int first;
        if (first != (G.on || K.on)) { first = !first; setpriority(PRIO_PROCESS, 0, first ? -8 : 0); }
        hint();
        pump(1);
        status_write(0);
        struct timespec n = { 0, G.on && R.wide ? 40000000 : K.on ? 25000000 : K.sweeping ? 1000000 : 12000000 };      /* (a fast stream needs the processor, and each look empties its cache) */
        nanosleep(&n, NULL);
    }
    if (V.rec) rec_to(0);
    if (!phoenix_away()) gen_off();
back:
    rx_close();
    mui_status("Closing\xe2\x80\xa6");
    g_shm->dreq.seq = 0;
    if (!phoenix_away()) {
        if (G.roll) { setf(":TIMebase:MODE MAIN"); usleep(300000); }   /* (it leaves roll mode in its own time: the rest after that) */
        settings_back(0);
    }
out:
    if (g_shm) { g_shm->on = 0; g_shm->full = 0; g_shm->keys_on = 0; }
    mouse_close(&g_mouse);
    mui_close();
    if (g_shm) unlink(SPEC_SHM);
    unlink(SDR_JSON);
    for (int i = 0; i < SDR_WAVS; i++) { char b[48]; snprintf(b, sizeof b, "/tmp/dsomod-sdr-%d.wav", i); unlink(b); }
    if (ftruncate(lk, 0)) {}
    close(lk);
    set_save();                                              /* last: the flash can take seconds */
    return rc;
}

/* ============================================================ control */
static int job_pid(void)
{
    char b[16] = "";
    int fd = open(SDR_LOCK, O_RDWR | O_CLOEXEC);
    if (fd < 0) return 0;
    int busy = flock(fd, LOCK_EX | LOCK_NB) && errno == EWOULDBLOCK;
    ssize_t n = busy ? read(fd, b, sizeof b - 1) : 0;
    close(fd);
    return n > 0 ? atoi(b) : 0;
}

static int job_source(void)              /* of the open receiver: 1 the stick */
{
    char b[24] = "";
    int p = 0, s = 0;
    return read_file(SDR_LOCK, b, sizeof b) > 0 && sscanf(b, "%d %d", &p, &s) == 2 && s == 1;
}

int sdr_busy(void) { return job_pid() > 1; }
void sdr_close(void) { int p = job_pid(); if (p > 1) kill(p, SIGTERM); }

static int guard(void)                   /* the job in a process of its own; when it dies, its settings are put back */
{
    signal(SIGHUP, SIG_IGN);
    pid_t p = fork();
    if (p < 0) return 1;
    if (!p) _exit(job());
    int st = 0;
    while (waitpid(p, &st, 0) < 0 && errno == EINTR) {}
    if (WIFSIGNALED(st)) {
        unlink(SPEC_SHM);
        unlink(SDR_JSON);
        gen_back();
        if (saved_read()) settings_back(1);
        toast_post("The receiver stopped with an error; the settings are back");
        return 1;
    }
    return WEXITSTATUS(st);
}

/* from the menu: on phoenix's UI thread, so it only starts the job */
int sdr_start(int rtl)
{
    if (!scpi_available()) { puts("SDR: phoenix's SCPI hook is not running"); return 1; }
    if (job_pid() > 1) { if (job_source() == rtl) return 0; sdr_close(); }
    view_take(VIEW_SDR);
    const char *const a[] = { "dsomod", rtl ? "rtl" : "sdr", "run", "--bg", NULL };
    if (ins_detach(a)) { puts("SDR: cannot start"); return 1; }
    return 0;
}

/* a command for the open receiver: msg says what is wrong, 0 ok */
int sdr_tell(const char *name, const char *v, char *msg, size_t ml)
{
    int pid = job_pid();
    if (pid < 2) { snprintf(msg, ml, "SDR: it is not open"); return 1; }
    for (const char *s = v; *s; s++) if ((unsigned char)*s < 32) { snprintf(msg, ml, "SDR: not a value"); return 2; }
    g_probe[0] = g_probe[1] = 1;
    sb_use(g_rtl = job_source());
    if (strlen(v) > 23 || command(name, v, 0)) { snprintf(msg, ml, "SDR: no %.20s %.30s", name, v); return 2; }
    FILE *f = fopen(SDR_CMD, "a");
    if (!f || flock(fileno(f), LOCK_EX)) { if (f) fclose(f); snprintf(msg, ml, "SDR: no room in /tmp"); return 1; }
    fprintf(f, "%s %s\n", name, v);
    if (fclose(f) || kill(pid, SIGUSR1)) { snprintf(msg, ml, "SDR: it does not listen"); return 1; }
    return 0;
}

/* what GET /api/sdr answers, malloc'd; the bands are always in it */
char *sdr_json(void)
{
    char *b = NULL;
    size_t n = 0;
    static char cur[24000];
    int busy = sdr_busy(), got = busy ? read_file(SDR_JSON, cur, sizeof cur) : 0;
    sb_use(busy && job_source());
    FILE *f = open_memstream(&b, &n);
    if (!f) return NULL;
    char *e = got > 0 ? strrchr(cur, '}') : NULL;
    if (e) { *e = 0; fputs(cur, f); } else fprintf(f, "{\"open\":%d", sdr_busy());
    fputs(",\"bands\":[", f);
    for (int i = 0; i < SB_N; i++) {
        const sb_band_t *q = &SB_BAND[i];
        fprintf(f, "%s{\"name\":\"%s\",\"lo\":%.0f,\"hi\":%.0f,\"parts\":[", i ? "," : "", q->name, q->lo, q->hi);
        for (int k = 0; k < q->nseg; k++) fprintf(f, "%s\"%s\"", k ? "," : "", SB_SEG[q->seg0 + k].name);
        fputs("]}", f);
    }
    fputs("]}\n", f);
    if (fclose(f)) { free(b); return NULL; }
    return b;
}

int cmd_sdr(int argc, char **argv)
{
    const char *c = argc > 1 ? argv[1] : "status";
    char msg[96];
    g_rtl = !strcmp(argv[0], "rtl");
    if (g_rtl && !strcmp(c, "test")) return cmd_rtl_test(argc - 1, argv + 1);
    sb_use(g_rtl);
    if (!strcmp(c, "on")) return sdr_start(g_rtl);
    if (!strcmp(c, "off")) {
        sdr_close();
        for (int i = 0; i < 200 && sdr_busy(); i++) ins_pause(50);
        puts(sdr_busy() ? "SDR: did not stop" : "SDR: closed");
        return sdr_busy();
    }
    if (!strcmp(c, "status")) { char *b = sdr_json(); if (b) fputs(b, stdout); free(b); return !b; }
    if ((!strcmp(c, "set") && argc > 3) || (!strcmp(c, "do") && argc > 2)) {
        int set = c[0] == 's', rc = sdr_tell(set ? argv[2] : "do", set ? argv[3] : argv[2], msg, sizeof msg);
        if (rc) puts(msg);
        return rc;
    }
    if (!strcmp(c, "run")) return guard();
    if (g_rtl) fprintf(stderr, "usage: dsomod rtl on | off | status | do best|next|prev|scan | run | test [SECONDS] [wait] |\n"
                               "       set freq 98.1M | band free|fm|air...|marine|pmr446 | gain auto|0|28... | ppm N | ... (as dsomod sdr, without input, range, pieces)\n");
    else fprintf(stderr, "usage: dsomod sdr on | off | status | do best|next|prev|scan | run |\n"
                    "       set freq 98.1M | band fm|mw|sw|lw|air... | part 49m | mode wfm|nfm|am|usb|lsb|cw | bw 10k | step 9k | span 5M |\n"
                    "           listen on|off | pieces auto|long|clean|smooth|gapless | squelch off|6 | input ch1|ch2 | range auto | deemph off|50|75 | save on|off |\n"
                    "           gen off|0.1|0.2|0.5|1|2   (the sound at GEN OUT, Vpp)\n");
    return 2;
}
