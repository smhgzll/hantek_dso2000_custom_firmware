/* dab_job.c - Utility > Apps > DAB: the digital radio stations that are on the
 * air, on the LCD (docs/DAB.md).
 *
 *   dsomod dab on                  open the screen (the menu item)
 *   dsomod dab off                 close it
 *   dsomod dab set NAME VALUE      block 7B|next|prev, play SID|BLOCK:SID|off,
 *                                  stay on|off, input ch1, range auto, scan 1,
 *                                  screen name|full
 *   dsomod dab status              what it found, as JSON
 *   dsomod dab run                 the job, in the foreground
 *
 * The antenna is at CH1 or CH2. All of Band III is looked at once (1 GSa/s),
 * then a short record of each block tells whether there is DAB in it, and
 * the blocks that are strong enough are read, one after the other, until
 * the names of all their stations are there (dab.c). A station's sound goes to
 * the web page ("the sound" below).
 *
 * The list lasts 5 of 96 ms. A record at 250 MSa/s lasts 32, so one of four
 * has it; reading one for nothing takes a second. But once a list was found,
 * the next ones come exactly every 96 ms: from then on pdeep.c leaves out
 * the records that do not have it, and reads only that part of the others
 * (dreq.per_us).
 *
 * phoenix goes on underneath, as with the receiver (sdr_job.c): settings go to
 * it over SCPI, are read first and put back at the end; a second process does
 * that if the job dies.
 */
#include "dab_app.h"
#include "dark.h"
#include "rds.h"
#include "instr.h"
#include "mcalc.h"
#include "sdr.h"
#include "dabsnd.h"
#include "ddcb.h"
#include "spec_dsp.h"
#include "spec_shm.h"
#include "ddc.h"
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

#define DAB_LOCK  "/tmp/dsomod-dab.lock"        /* the job's pid */
#define DAB_JSON  "/tmp/dsomod-dab.json"        /* what it found (dsomod dab status) */
#define DAB_SAVED "/tmp/dsomod-dab.saved"       /* phoenix's settings, until they are back */
#define DAB_CMD   "/tmp/dsomod-dab.cmd"         /* NAME VALUE lines for the job (SIGUSR1) */
#define DAB_LOG   "/tmp/dsomod-dab.log"         /* with /tmp/dsomod-dab.debug */
#define DAB_CONF  CONF_DIR "/dab.conf"

#define FRAME_US  96000
#define NEED_US   6283                          /* the silence, the reference symbol, the list (DAB_NEED) */
#define EDGE_US   1500                          /* read more than that on both sides */
#define LOOK      5e-3                          /* seconds of a block that tell whether there is DAB in it */
#define SUR_N     8192
#define SUR_DF    (1e9 / SUR_N)
#define NSUR      4                             /* records for the picture of the band */
#define WEAK      2.0                           /* dB: under that no list is waited for */
#define QUIET     3.0                           /* dB over the quietest place: blocks under it are looked at last */
#define THERE     -3.0                          /* dB: under that a look shows nothing */

/* dab.conf */
static struct { int block, stay, input, vdiv; } S, S_was;       /* vdiv: 0 auto, else MC_VD's step + 1 */

static dab_view_t V;
static dab_t g_d;
static dab_res_t g_r;
static spec_shm_t *g_shm;
static volatile sig_atomic_t g_term, g_kick;
static int g_quit, g_dead, g_debug, g_dirty = 1, g_again, g_next, g_setup = 1, g_stale;    /* stale: a request for a record is not waited for any more */
static int64_t g_user_us;                       /* the last time somebody chose a block */
static mouse_t g_mouse;
static int64_t g_told_us;

static void on_term(int s) { (void)s; g_term = 1; }
static void on_kick(int s) { (void)s; g_kick = 1; }
static int64_t now_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}
#define DBG(...) do { if (g_debug) { fprintf(stderr, "%7.2f ", (double)(now_us() % 1000000000) / 1e6); fprintf(stderr, __VA_ARGS__); } } while (0)

/* ms: it stays that long whatever else there is to say; 0: until the next one */
static void say(int kind, int ms, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static void say(int kind, int ms, const char *fmt, ...)
{
    char b[sizeof V.msg];
    va_list ap;
    if (!ms && g_told_us && now_us() < g_told_us) return;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    g_told_us = ms ? now_us() + ms * 1000LL : 0;
    if (!strcmp(b, V.msg) && kind == V.kind) return;
    memcpy(V.msg, b, sizeof b);
    V.kind = kind;
    g_dirty |= 2;
}

/* ============================================================ settings */
static int block_of(const char *s)
{
    for (int i = 0; i < DAB_BLOCKS; i++) if (!strcasecmp(DAB_NAME[i], s)) return i;
    return -1;
}

static void set_load(void)
{
    conf_t c = { 0 };
    conf_load(&c, DAB_CONF);
    S.block = conf_int(&c, "BLOCK", 0);
    if (S.block < 0 || S.block >= DAB_BLOCKS) S.block = 0;
    S.stay = conf_int(&c, "STAY", 0) == 1;
    S.input = conf_int(&c, "INPUT", 1) == 2;
    S.vdiv = conf_int(&c, "RANGE", 0);
    if (S.vdiv < 0 || S.vdiv > MC_NS) S.vdiv = 0;
    S_was = S;
}

static void set_save(void)
{
    if (!memcmp(&S, &S_was, sizeof S)) return;
    conf_t c = { 0 };
    conf_set_int(&c, "BLOCK", S.block);
    conf_set_int(&c, "STAY", S.stay);
    conf_set_int(&c, "INPUT", S.input + 1);
    conf_set_int(&c, "RANGE", S.vdiv);
    conf_save(&c, DAB_CONF, "# dsomod dab: the DAB screen's settings (docs/DAB.md)\n");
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
static int g_probe[2] = { 1, 1 };
static int g_vd = -1, g_chan = -1, g_depth;     /* what phoenix has been told */
static double g_tdiv;
static int64_t g_set_us;                        /* the last change: records started before it do not count */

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
    int rc = scpi_call(cmd, strlen(cmd), &a, &len, 2500);
    free(a);
    DBG("%s%s\n", cmd, rc ? " FAILED" : "");
    if (g_shm) g_shm->alive_us = now_us();
    g_dead = rc ? g_dead + 1 : 0;
    return rc;
}

static int saved_read(void)              /* left behind by a job that died */
{
    char l[96];
    int n = 0;
    FILE *f = fopen(DAB_SAVED, "r");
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
        FILE *f = fopen(DAB_SAVED ".new", "w");
        if (!f) return -1;
        for (int i = 0; i < NSAVED; i++) fprintf(f, "%s %s\n", SAVED[i], g_saved[i]);
        if (fclose(f) || rename(DAB_SAVED ".new", DAB_SAVED)) return -1;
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
    unlink(DAB_SAVED);
    settings_lent(0);
}

/* nobody waits for the record any more: phoenix leaves it half read and is there for the settings */
static void drop(void) { g_shm->dreq.seq |= 1; }

static void scope(int depth, double tdiv)
{
    int moved = 0;
    if (depth != g_depth || !(g_tdiv > 0) || fabs(tdiv / g_tdiv - 1) > 0.01) drop();
    if (depth != g_depth) { setf(":ACQuire:POINts %d", depth); g_depth = depth; g_tdiv = 0; moved = 1; }      /* (the depth moves the time base) */
    if (!(g_tdiv > 0) || fabs(tdiv / g_tdiv - 1) > 0.01) { setf(":TIMebase:SCALe %g", tdiv); g_tdiv = tdiv; moved = 1; }
    if (moved) g_set_us = now_us();
}

static void vdiv_to(int k)
{
    if (k == g_vd) return;
    g_vd = k;
    setf(":CHANnel%d:SCALe %g", S.input + 1, MC_VD[k] * g_probe[S.input]);
    g_set_us = now_us() + 60000;
}

static void input_to(void)
{
    if (g_chan != S.input) {
        setf(":CHANnel%d:DISPlay ON", S.input + 1);
        setf(":CHANnel%d:DISPlay OFF", 2 - S.input);
        setf(":CHANnel%d:COUPling AC", S.input + 1);
        setf(":CHANnel%d:BWLimit OFF", S.input + 1);
        setf(":CHANnel%d:OFFSet 0", S.input + 1);
        g_chan = S.input; g_vd = -1;
    }
    if (S.vdiv) vdiv_to(S.vdiv - 1); else if (g_vd < 0) vdiv_to(4);
    g_set_us = now_us() + 150000;
}

/* ============================================================ records */
static struct { uint32_t seq; int block, div; double fs; int lng; int64_t win_us, at; dab_plan_t p; } R;      /* the one asked for; block -1: the survey */

static void post(int block, const dab_plan_t *p, int64_t win_us, int len_us)     /* win_us, len_us: only that part of it; 0: all */
{
    spec_dreq_t *q = &g_shm->dreq;
    uint32_t id = q->seq | 1;
    q->seq = id;
    __sync_synchronize();
    q->chans = 1 << S.input;
    q->roll = q->wide = q->run = q->unit = q->raw = q->period = 0;
    q->n = p ? p->n : SPEC_MAXPTS; q->m = p ? p->m : 1; q->d2 = p ? p->d2 : 1; q->step = p ? p->step : 0;
    q->lng = p != NULL; q->div = p && !p->own ? p->div : 0; q->fs = p ? p->fs : 0;
    q->win_us = win_us; q->per_us = win_us ? FRAME_US : 0; q->len_us = win_us ? len_us : 0;
    __sync_synchronize();
    q->seq = ++id ? id : (id = 2);
    memset(&R, 0, sizeof R);
    R.seq = id; R.block = block; R.fs = p ? p->fs : 1e9; R.lng = p != NULL; R.win_us = win_us; R.at = now_us();
    if (p) { R.p = *p; R.div = p->div; }
}

/* the answer to the request, made with the present settings; NULL: none yet. It may be used until the one after the next */
static const spec_deep_t *take(void)
{
    uint32_t w = g_shm->deep_w;
    if (w == g_shm->deep_r) return NULL;
    const spec_deep_t *d = &g_shm->deep[(w - 1) & 1];
    __sync_synchronize();
    double vd = d->vdiv[S.input] * 1e-6;
    int ok = !(d->seq & 1) && d->id == R.seq && fabs(d->fs / R.fs - 1) < 0.001 && d->armed_us >= g_set_us && (d->chans >> S.input & 1) &&
             (vd <= 0 || fabs(vd / MC_VD[g_vd] - 1) < 0.01) && (R.lng ? d->nlq > 64 : d->nraw > 64);
    if (!ok) DBG("left out: id %u/%u fs %g/%g vdiv %g armed %lld nlq %d nraw %d\n", d->id, R.seq, d->fs, R.fs, vd, (long long)(d->armed_us - g_set_us), d->nlq, d->nraw);
    /* phoenix did not keep the settings (sdr_job.c, take()): they are sent once more */
    if (!ok && !(d->seq & 1) && d->id == R.seq && g_depth > 0 && g_tdiv > 0 && d->armed_us > g_set_us + 500000 &&
        (d->depth != g_depth || fabs(d->tb_ps * 1e-12 / g_tdiv - 1) > 0.01)) g_again = 1;
    g_shm->deep_r = w;
    if (ok) R.at = now_us();
    return ok ? d : NULL;
}

/* ============================================================ the work */
static float *g_sur, *g_p;                      /* V^2 a bin, 0 .. 500 MHz; sums of g_nsur records */
static int g_nsur;
static spd_t g_real;
static double g_per = 0.11e-6;                  /* seconds that reading a sample takes */

static double g_calc_ms;                        /* the last list's */

/* ============================================================ the sound
 * A station's sound is in a symbol or two of every 24 ms. phoenix stands still while it plays; proll.c takes a short record of just those
 * symbols each time (dreq.roll 2), dabsnd.c makes AAC units of them, and the web page makes the sound of these: /tmp/dsomod-dab-N.aac,
 * the last DAB_PIECES of them. The display's own noise is as strong as the station at the end of a wire, so only a name is on it. */
#define DAB_PIECES   16
#define PIECE_UNITS  12                         /* 0.48 s of three units a superframe */
#define SILENT_US    1900                       /* the silence, and a bit on both sides */
#define COVERED      -4.0                       /* dB of the block over what falls onto it, by the survey: with less it is not tried (what is measured then is some 7 dB better: 0 gave 8, -8 gave -1, and 7 are needed) */
#define COVER        "%s: at %.3g MSa/s, the rate for its sound, other signals cover block %s"
#define SEEK_US      25000000                   /* so long a station is looked for that has not been heard yet */
#define AGAIN_US     120000000                  /* and one that was */
#define EAR_US       300000000                  /* so long it plays without a web page that listens */
#define LIT_US       12000000                   /* the screen stays on that long after a key */
#define JOB_NICE     (-5)
#define PLAY_NICE    (-15)                      /* before the other programs: a login over SSH takes the processor for a second */
#define LATE_US      2573                       /* a list's time out of phoenix's records is that much too early: its automatic trigger waits (measured) */
enum { PL_OFF, PL_BASE, PL_FIND, PL_LEARN, PL_ON };
static struct {
    int state, block, div;
    uint32_t sid;
    char name[16 * 3 + 1];
    dab_sub_t sub;
    dabs_t *d;
    double fs, off; int mirror;                 /* the samples; where the block is in the pairs */
    uint32_t id, r;                             /* the request; records taken */
    int64_t win;                                /* its frame 0 */
    double epoch, per;                          /* the same exactly, and a frame's length in our time, us */
    double ppm;                                 /* of the last station's clock */
    int tries, sure, lost;                      /* sure: the silence before the list was found */
    int64_t lit_us, post_us, told_us, right_us, ear_us, seek_us; int heard;
    struct timespec ear;
    int thin, nth;                          /* it is behind: some records are left out */
    uint32_t run, piece; int nu, len; uint8_t *b;   /* the piece that is being filled */
    dabs_au_t au;
    int units, bad, share;                      /* in this stretch of 2 s; of a hundred units so many were right */
    int over;
} P;
#define PIECE_MAX (PIECE_UNITS * 1400)

/* The display's light at a quarter while only the station's name is on it: at full light it disturbs too (docs/DAB.md).
 * What it was is in a file, for the case that this program dies meanwhile */
#define LIGHT     "/sys/class/backlight/backlight/brightness"
#define LIGHT_WAS "/tmp/dsomod-light"
#define LIGHT_DIM 25
static int num(const char *file) { int v = -1; FILE *f = fopen(file, "r"); if (f) { if (fscanf(f, "%d", &v) != 1) v = -1; fclose(f); } return v; }
static int num_put(const char *file, int v) { FILE *f = fopen(file, "w"); if (!f) return -1; int r = fprintf(f, "%d\n", v) < 0; return fclose(f) || r ? -1 : 0; }
static void dim(int on)
{
    int was = num(LIGHT_WAS), is = num(LIGHT);
    if (on && was < 0 && is > LIGHT_DIM && !num_put(LIGHT_WAS, is)) num_put(LIGHT, LIGHT_DIM);
    if (!on && was >= 0) {
        if (is == LIGHT_DIM) num_put(LIGHT, was);          /* (else somebody has set it since) */
        unlink(LIGHT_WAS);
    }
}

static void piece_out(void)
{
    char name[48];
    if (!P.nu) return;
    snprintf(name, sizeof name, "/tmp/dsomod-dab-%u.aac", (P.piece + 1) % DAB_PIECES);
    FILE *f = fopen(DAB_JSON ".aac", "w");
    if (f) {
        uint32_t n = P.piece + 1;
        const uint8_t h[4] = { (uint8_t)(n >> 24), (uint8_t)(n >> 16), (uint8_t)(n >> 8), (uint8_t)n };
        int ok = fwrite(h, 4, 1, f) == 1 && fwrite(P.b, 1, (size_t)P.len, f) == (size_t)P.len;
        if (fclose(f) || !ok || rename(DAB_JSON ".aac", name)) unlink(DAB_JSON ".aac"); else P.piece++;
    }
    P.nu = P.len = 0;
}
static void pieces_away(void) { for (int i = 0; i < DAB_PIECES; i++) { char b[48]; snprintf(b, sizeof b, "/tmp/dsomod-dab-%d.aac", i); unlink(b); } }

/* a unit: two bytes length (0: it did not come right), one how it is coded, one the units of a superframe; then the unit */
static void unit(void *who, const dabs_au_t *a, const uint8_t *b, int n)
{
    if (!a) {                                           /* a whole superframe is lost: as many empty units, so that the sound keeps its time */
        const dabs_au_t was = P.au;
        for (int i = 0; i < was.of; i++) unit(who, &was, NULL, 0);
        return;
    }
    P.au = *a;
    P.units++; if (!b) P.bad++; else P.right_us = now_us();
    if (n > 1396) n = 0;
    uint8_t *o = P.b + P.len;
    o[0] = (uint8_t)(n >> 8); o[1] = (uint8_t)n; o[2] = (uint8_t)(a->rate48 | a->sbr << 1 | a->stereo << 2 | a->ps << 3 | a->mps << 4); o[3] = a->of;
    if (n) memcpy(o + 4, b, (size_t)n);
    P.len += 4 + n;
    if (++P.nu == PIECE_UNITS) piece_out();
}

/* the divider: one that leaves 2.5 million pairs a second, whose records are read before the next one starts, and with the least noise */
static int play_div(int b, int syms, double *cn)
{
    static const uint8_t Q[] = { 2, 4, 5, 10 };
    int best = 0;
    for (unsigned i = 0; i < sizeof Q; i++) {
        double fs = 250e6 / Q[i], t = syms * DAB_L / (double)DAB_RATE + 1e-4, f;
        if (t + t * fs / 12.1e6 + 1.2e-3 > 24e-3) continue;
        f = sdr_fold(g_sur, SUR_N / 2 + 1, SUR_DF, dab_freq(b), 1.54e6, fs);
        if (f > -90 && (!best || f > *cn + 1)) { best = Q[i]; *cn = f; }     /* dB of the block over what falls onto it, the converter's noise too */
    }
    return best;
}

/* records of len us from now on, one at each of us[0..n-1] after a frame's start */
static void cuts(int n, const double *us, double len, double per)
{
    spec_dreq_t *q = &g_shm->dreq;
    uint32_t id = q->seq | 1;
    q->seq = id;
    __sync_synchronize();
    int64_t t = now_us() + 60000, f = (int64_t)ceil(((double)t - P.epoch) / P.per);
    P.epoch += (double)f * P.per;
    P.win = (int64_t)P.epoch;
    q->chans = 1 << S.input; q->roll = 2; q->wide = q->run = q->unit = q->raw = q->period = 0; q->per_us = 0; q->lng = 0; q->n = 0;
    q->div = P.div; q->fs = P.fs; q->ncut = n; q->per = per; q->win_us = P.win; q->len_us = (int)ceil(len);
    for (int i = 0; i < n; i++) q->cut_us[i] = (int)floor(us[i]);
    g_shm->cut_shift = 0;
    __sync_synchronize();
    q->seq = ++id ? id : (id = 2);
    P.id = id; P.r = 0; P.post_us = now_us();
}

/* The silence at a frame's start is looked for first, all over the 96 ms: from frame to frame the records move on by a bit less than their
 * length. (Where phoenix's records had the list is only a hint: their time is some ms wrong now and then) */
static void find(void)
{
    double us[4], len = 0, all = 0;
    int n = 1;
    for (int k = 1; k <= 4; k++) {                          /* records in a frame, each read before the next one */
        double l = (FRAME_US / (double)k - 1500) / (1 + P.fs / 12.1e6);
        if (l > 8000) l = 8000;
        if (l > 2500 && k * (l - SILENT_US) > all) { all = k * (l - SILENT_US); len = l; n = k; }
    }
    for (int i = 0; i < n; i++) us[i] = i * (double)FRAME_US / n - 6000 - (len - SILENT_US);       /* (the first record is not taken: the second looks where it is expected) */
    P.state = PL_FIND; P.sure = P.tries = 0; V.play = 1;
    cuts(n, us, len, FRAME_US + len - SILENT_US);
}

static void find_list(void)                                 /* the list behind the silence that was found, once a frame */
{
    double at = -EDGE_US;
    P.sure = 1; P.tries = 0;
    cuts(1, &at, NEED_US + 2 * EDGE_US, P.per);
}

/* What the scope's screen shows. While a station plays: black with its name, and all of it for LIT_US after a key.
 * pump() draws what screen() decides. (Switching the display off is not DAB's own: dark.h) */
static int g_full;                              /* all of it, for a comparison (dsomod dab set screen full) */
static void screen(void)
{
    int is = P.state && !g_full && now_us() - P.lit_us > LIT_US ? DN_NAME : DN_FULL;
    if (is == V.screen) return;
    V.screen = is;
    dim(is == DN_NAME);
    g_dirty |= 1;
}

static void play_stop(void)
{
    if (P.state == PL_OFF) return;
    P.state = PL_OFF;
    setpriority(PRIO_PROCESS, 0, JOB_NICE);
    drop();
    g_full = 0;
    g_shm->dreq.roll = 0;
    if (P.d) { dabs_shut(P.d); free(P.d); P.d = NULL; }
    free(P.b); P.b = NULL;
    pieces_away();
    V.play = 0; g_stale = 1;
    setf(":RUNning ON");
    g_set_us = now_us();
    V.phase = DP_READ; V.now = -1;
    g_dirty |= 1;
}

/* The FPGA has other settings for each kind of divider (dab_plan()), and phoenix is who writes them: so before it stands still it takes a
 * record with the divider wanted, in the long memory. A little of that is read, to see that it is so */
static int play_base(void)
{
    float seen[DAB_DIVS + 1];
    dab_plan_t p;
    for (int i = 0; i <= DAB_DIVS; i++) seen[i] = i == P.div ? 40 : -60;
    if (dab_plan(g_sur, SUR_N / 2 + 1, SUR_DF, dab_freq(P.block), seen, 0, g_per, &p) || p.div != P.div) return -1;
    p.n = 65536;
    scope(p.depth, p.tdiv);
    post(P.block, &p, 0, 0);
    P.state = PL_BASE; P.post_us = now_us();
    return 0;
}

static struct { int b, lists; uint32_t sid; int64_t until; } g_wish;       /* a station that is to play when its block's list is there */
static void select_block(int b, int user);
static int station(int b, uint32_t sid)                  /* its place in the block's list, or -1 */
{
    const dab_blk_t *k = &V.b[b];
    for (int i = 0; k->e && i < k->e->nsrv; i++) if (k->e->srv[i].sid == sid) return i;
    return -1;
}

static void play_start(int b, uint32_t sid, int lit)     /* lit: the screen stays on for so many us: somebody stands before it */
{
    dab_blk_t *k = &V.b[b];
    const dab_srv_t *s = NULL;
    const dab_sub_t *u = NULL;
    const char *codec = "";
    char prot[8];
    double cn = 0;
    int full = g_full;
    play_stop();
    g_full = full;                              /* (from one station to the next it stays as it is) */
    for (int i = 0; k->e && i < k->e->nsrv; i++) if (k->e->srv[i].sid == sid) s = &k->e->srv[i];
    if (s && s->data) { say(2, 4000, "That is not a station with sound"); return; }
    if (!s || !k->lists || !(u = dab_sound(k->e, s, &codec, prot)) || !u->known || (!s->named && k->lists < 6)) {      /* its block's list comes first: as soon as it says where the station is, it plays */
        if (g_wish.sid != sid || g_wish.b != b || !g_wish.until) { g_wish.sid = sid; g_wish.b = b; g_wish.until = now_us() + 60000000; }
        g_wish.lists = k->lists;
        select_block(b, 1);
        g_next = 1;
        say(1, 5000, "The list of block %s comes first, then it plays", DAB_NAME[b]);
        return;
    }
    g_wish.until = 0;
    if (strcmp(codec, "DAB+")) { say(2, 4000, "This station still sends the old way (DAB, MP2): only DAB+ can be played"); return; }
    if (!(P.d = malloc(sizeof *P.d)) || !(P.b = malloc(PIECE_MAX))) { free(P.d); P.d = NULL; say(3, 4000, "Not enough memory"); return; }
    P.div = play_div(b, (u->start + u->size - 1) / 48 - u->start / 48 + 2, &cn);
    dabs_open(P.d);
    P.d->unit = unit;
    P.sub = *u; P.block = b; P.sid = sid;
    if (!P.div || dabs_station(P.d, u, 0, 0, 0)) {
        say(2, 5000, "This station sends %d kbit/s, %s: more than the scope can read", u->kbps, prot);
        dabs_shut(P.d); free(P.d); P.d = NULL; free(P.b); P.b = NULL;
        return;
    }
    rds_plain(s->name, P.name, sizeof P.name);
    P.fs = 250e6 / P.div;
    if (cn < COVERED) {
        DBG("play %s: %.1f dB at %.4g MSa/s, not tried\n", P.name, cn, P.fs / 1e6);
        say(2, 8000, COVER, P.name, P.fs / 1e6, DAB_NAME[b]);
        dabs_shut(P.d); free(P.d); P.d = NULL; free(P.b); P.b = NULL;
        return;
    }
    P.off = ddcb_make(&g_shm->block, sdr_alias(dab_freq(b), P.fs, &P.mirror), 100 / P.div);
    P.nu = P.len = P.units = P.bad = P.lost = P.over = P.thin = 0; P.share = -1;
    P.run = P.run + 1 > (uint32_t)(now_us() / 1000000) ? P.run + 1 : (uint32_t)(now_us() / 1000000);       /* (another number each time, also after this job was started again) */
    setpriority(PRIO_PROCESS, 0, PLAY_NICE);
    P.told_us = P.right_us = P.ear_us = P.seek_us = now_us(); P.heard = 0; P.lit_us = P.told_us - LIT_US + lit;
    DBG("play %s: %d kbit/s, %s, CU %d + %d, %.4g MSa/s, block at %.0f Hz%s in the pairs, %.1f dB over what falls onto it\n", P.name, u->kbps, prot, u->start, u->size, P.fs / 1e6, P.off,
        P.mirror ? ", mirrored" : "", cn);
    if (play_base()) { say(3, 5000, "No time base for this station"); play_stop(); return; }
    snprintf(V.pname, sizeof V.pname, "%s", P.name); V.kbps = u->kbps; V.pcn = -99;
    P.per = FRAME_US * (1 + P.ppm * 1e-6);
    P.epoch = (double)(k->frame_us ? k->frame_us : now_us()) + LATE_US;
    V.phase = DP_PLAY; V.now = b; V.play = 1; V.psid = sid; V.quality = -1;
    g_dirty |= 1;
}

static void play_find(uint32_t i, const uint32_t *ring)
{
    static int16_t *x;
    static uint32_t room;
    uint32_t a = g_shm->cut[i].at, n = g_shm->cut[i].n;
    if (!P.sure) {
        int s = dabs_silence(ring, a, SPEC_CUTRING - 1, (int)n);
        if (s < 0) return;
        double e = (double)g_shm->cut[i].t_us + s * 1e6 / DDCB_RATE, d = fmod(e - P.epoch, P.per);
        if (d > P.per / 2) d -= P.per;
        DBG("play: a silence, %.1f ms from where it was expected\n", d / 1000);
        P.epoch = e;
        find_list();
        return;
    }
    if (n > room) { free(x); room = 0; if (!(x = malloc(n * 4))) return; room = n; }
    int32_t hi = 1;
    int sh = 0;
    for (uint32_t j = 0; j < n; j += 3) { int32_t v = abs((int16_t)ring[(a + j) & (SPEC_CUTRING - 1)]); if (v > hi) hi = v; }
    while (hi << (sh + 1) <= 16000) sh++;
    for (uint32_t j = 0; j < n; j++) { uint32_t p = ring[(a + j) & (SPEC_CUTRING - 1)]; int32_t u = (int16_t)p * (1 << sh), v = ((int32_t)p >> 16) * (1 << sh); x[2 * j] = (int16_t)(u > 32000 ? 32000 : u < -32000 ? -32000 : u); x[2 * j + 1] = (int16_t)(v > 32000 ? 32000 : v < -32000 ? -32000 : v); }
    dab_piece(&g_d, x, (int)n, DDCB_RATE, P.off, P.mirror, &g_r, V.b[P.block].e);
    DBG("play: a list looked for: %.1f dB, %d frames, sync %.2f, %d of %d right, offset %.0f Hz, at %d\n", g_r.cn, g_r.frames, g_r.sync, g_r.good, g_r.fibs, g_r.offset, g_r.at);
    if (g_r.guard > 0) V.b[P.block].cn = (float)g_r.cn;
    if (g_r.good && g_r.at >= 0) {
        int rc = dabs_station(P.d, &P.sub, P.off, P.mirror, g_r.offset);
        double us, len;
        if (rc) { say(3, 5000, "Not enough memory"); play_stop(); return; }
        P.epoch = (double)g_shm->cut[i].t_us + (g_r.at - DAB_G - DAB_NULL) * 1e6 / DAB_RATE;
        P.state = PL_LEARN;
        dabs_where(P.d, -1, &us, &len);
        cuts(1, &us, len, P.per);
        P.d->epoch = P.epoch; P.d->per = P.per;
        return;
    }
    if (++P.tries >= 4) { P.epoch += 12000; find(); }       /* it was another silence: on behind it */
}

static void play(void)
{
    const uint32_t *ring = (const uint32_t *)(const void *)&g_shm->liq[0][0];
    int64_t t = now_us();
    if (P.state == PL_BASE) {
        if (g_again) { g_again = 0; g_depth = 0; g_tdiv = 0; play_base(); }
        if (take()) { drop(); setf(":RUNning OFF"); find(); }
        else if (t - P.post_us > 12000000) { say(3, 5000, "The scope does not take records for this station"); play_stop(); }
        return;
    }
    if (g_shm->sq_id != P.id) {
        if (t - P.post_us > 6000000) { say(3, 5000, "The scope does not start the short records"); play_stop(); }
        return;
    }
    if (g_shm->sq_state < 0) { say(3, 5000, "The short records stopped"); play_stop(); return; }
    uint32_t w = g_shm->cut_w;
    if (w - P.r > SPEC_CUTS - 2 || (w != P.r && g_shm->sq_w - g_shm->cut[P.r % SPEC_CUTS].at > SPEC_CUTRING * 7 / 8)) { P.lost += (int)(w - P.r) - 1; P.r = w - 1; }
    for (int m = 0; P.r != w && m < 6; m++, P.r++) {
        uint32_t i = P.r % SPEC_CUTS;
        if (P.state == PL_FIND) { uint32_t id = P.id; play_find(i, ring); if (P.id == id && P.state) P.r = P.sure ? g_shm->cut_w : P.r + 1; return; }
        int no = g_shm->cut[i].no;
        /* The processor has had something else to do (a login takes seconds of it): every fourth record is left out until this has caught
         * up. The code gets over that; not over all that are in the ring at once, when it is full */
        if (w - P.r > 16) P.thin = 1; else if (w - P.r < 4) P.thin = 0;
        if (P.thin && P.state == PL_ON && ++P.nth % 4 == 0) { P.lost++; continue; }
        if (g_shm->cut[i].lo < -126 && g_shm->cut[i].hi > 125) P.over++;
        if (P.state == PL_LEARN) {
            if (!dabs_learn(P.d, ring, g_shm->cut[i].at, SPEC_CUTRING - 1, (int)g_shm->cut[i].n, no, g_shm->cut[i].t_us)) continue;
            double us[4], len = 0;
            DBG("play: learnt: %.1f dB, clock %.2f ppm, block at %.0f Hz\n", P.d->cn, (P.d->per / FRAME_US - 1) * 1e6, P.d->fc);
            P.epoch = P.d->epoch; P.per = P.d->per; P.ppm = (P.per / FRAME_US - 1) * 1e6;
            for (int j = 0; j < 4; j++) dabs_where(P.d, j, &us[j], &len);
            cuts(4, us, len, P.per);
            P.d->epoch = P.epoch;
            P.state = PL_ON; P.right_us = t; V.play = 2; P.heard = 1;
            g_dirty |= 1;
            return;
        }
        dabs_cut(P.d, ring, g_shm->cut[i].at, SPEC_CUTRING - 1, (int)g_shm->cut[i].n, no, g_shm->cut[i].t_us);
        /* the records follow the station's clock */
        double f = no / 4;
        g_shm->cut_shift = (int32_t)lrint(P.d->epoch + f * P.d->per - ((double)P.win + f * g_shm->dreq.per));
    }
    if (P.state != PL_ON) {
        if (t - P.seek_us > (P.heard ? AGAIN_US : SEEK_US)) {      /* (its list can be read all the same: that is at another rate, one frame at a time) */
            if (P.heard) say(2, 60000, "Stopped: %s is gone", P.name);
            else say(2, 60000, COVER, P.name, P.fs / 1e6, DAB_NAME[P.block]);
            play_stop();
        }
        return;
    }
    P.seek_us = t;
    if (t - P.told_us > 2000000) {
        struct stat st;
        if (!stat(DAB_EAR, &st) && (st.st_mtim.tv_sec != P.ear.tv_sec || st.st_mtim.tv_nsec != P.ear.tv_nsec)) { P.ear = st.st_mtim; P.ear_us = t; }
        if (t - P.ear_us > EAR_US) { say(2, 60000, "Stopped: no web page has listened for five minutes"); play_stop(); return; }
        P.share = V.quality = P.units ? (P.units - P.bad) * 100 / P.units : t - P.right_us > 2500000 ? 0 : -1;
        DBG("play: %d of %d units, %.1f dB, %u records, %u left out, %d not taken, clock %.2f ppm, block at %.0f Hz, off by %.2f us, %d bytes put right, %d clicks, %d of %d symbols noisy, reader %d of 1000, codes %d..%d\n",
            P.units - P.bad, P.units, P.d->cn, w, g_shm->cut_lost, P.lost, (P.d->per / FRAME_US - 1) * 1e6, P.d->fc, P.d->slip, P.d->fixed, P.d->clicks, P.d->noisy, P.d->syms, g_shm->sq_cpu, g_shm->cut[(w - 1) % SPEC_CUTS].lo, g_shm->cut[(w - 1) % SPEC_CUTS].hi);
        P.units = P.bad = P.d->fixed = P.d->clicks = P.d->noisy = P.d->syms = 0; P.told_us = t;
        V.b[P.block].cn = V.pcn = (float)P.d->cn;
        g_dirty |= 2;
    }
    if (t - P.right_us > 5000000) { DBG("play: lost it\n"); P.right_us = t; P.epoch = P.d->epoch; find(); }     /* once more from the list on */
}

static void picture(void)                       /* Band III out of the survey */
{
    float hi = -300, lo = 300;
    double least = 0;
    int w = (int)(1.54e6 / SUR_DF + 0.5);
    for (int i = 0; i < DV_SPEC; i++) {
        double k = (DV_F0 + (i + 0.5) * (DV_F1 - DV_F0) / DV_SPEC) / SUR_DF;
        int a = (int)k;
        double t = k - a, p = ((1 - t) * g_sur[a] + t * g_sur[a + 1]) / g_nsur, v = p > 0 ? 10 * log10(p / 50 / 1e-3) : NAN;
        V.spec[i] = (float)v;
        if (v > hi) hi = (float)v;
        if (v < lo) lo = (float)v;
    }
    if (hi < lo) return;
    V.hi = hi + 2; V.lo = lo - 2;
    if (V.hi - V.lo < 20) V.hi = V.lo + 20;
    V.have = 1;
    double s = 0;
    int b0 = (int)(174e6 / SUR_DF), b1 = (int)(240e6 / SUR_DF);
    for (int i = 0; i < w; i++) s += g_sur[b0 + i];
    least = s;
    for (int i = b0; i + w < b1; i++) { s += g_sur[i + w] - g_sur[i]; if (s < least) least = s; }
    for (int i = 0; i < DAB_BLOCKS; i++) {
        int a = (int)((dab_freq(i) - 0.77e6) / SUR_DF + 0.5);
        s = 0;
        for (int j = 0; j < w; j++) s += g_sur[a + j];
        V.b[i].level = least > 0 ? (float)(10 * log10(s / least)) : 0;
    }
}

static void select_block(int b, int user)
{
    if (b < 0 || b >= DAB_BLOCKS) return;
    if (user) g_user_us = now_us();
    if (b != V.sel) { V.sel = b; V.top = V.cur = 0; g_dirty |= 1; }
    if (user) S.block = b;
}

static int complete(const dab_blk_t *k)         /* is there nothing left to wait for? */
{
    const dab_ens_t *e = k->e;
    if (!e || !e->name[0] || !e->nsrv || k->lists < 3 || k->still < 6) return 0;
    if (k->lists > 60) return 1;
    for (int i = 0; i < e->nsrv; i++) {
        const char *codec;
        char p[8];
        const dab_sub_t *u;
        if (!e->srv[i].named && !e->srv[i].data) return 0;
        if (!e->srv[i].data && (!(u = dab_sound(e, &e->srv[i], &codec, p)) || !u->kbps)) return 0;
    }
    return 1;
}

/* which block next: the chosen one while it has something to give or Stay is on, else the one that is being read, up to TURN records,
 * else the strongest one that is not finished; -1: none */
#define TURN 30
static int choose_next(void)
{
    int best = -1;
    const dab_blk_t *c = V.now >= 0 ? &V.b[V.now] : NULL;
    if (S.stay) return V.sel;
    if (g_user_us && V.b[V.sel].state >= DB_SIGNAL && V.b[V.sel].state < DB_DONE) return V.sel;
    if (V.phase == DP_READ && c && (c->state == DB_SIGNAL || c->state == DB_LIST) && c->reads - c->since < TURN) return V.now;
    for (int i = 0; i < DAB_BLOCKS; i++) {
        const dab_blk_t *k = &V.b[i];
        if (k->state != DB_SIGNAL && k->state != DB_LIST) continue;
        if (best < 0 || k->cn - 10 * (k->reads / TURN) > V.b[best].cn - 10 * (V.b[best].reads / TURN)) best = i;      /* (one that does not end lets the others in) */
    }
    return best;
}

static void tick(void);

/* a strong block beside this one, whose edge is heard here (measured: 6 to 7 dB under it, with its symbols' timing) */
static int edge(int i)
{
    for (int j = i - 1; j <= i + 1; j += 2)
        if (j >= 0 && j < DAB_BLOCKS && V.b[j].state >= DB_SIGNAL && V.b[j].level > V.b[i].level + 3) return 1;
    return 0;
}

/* The list of a block that is heard well but whose record had none: it begins at another moment of the 96 ms. Records may follow
 * each other at a multiple of 96 ms, and then all of them have the same gap (seen on a real scope: 17 in a row). So only those are
 * read that show a part which was not looked at yet, half of what one can show, and that part only. 0: any will do */
static int64_t hunt(dab_blk_t *k, double rec_us, int *len_us)
{
    int best = 0, at = 0, had = 0, w = (int)((rec_us - NEED_US) / 2000);
    for (int i = 0; i < 96; i++) {
        had |= k->none[i];
        int n = 0;
        while (n < 96 && !k->none[(i + n) % 96]) n++;
        if (n > best) { best = n; at = i; }
    }
    if (!had || w < 2) return 0;
    if (!best) { memset(k->none, 0, sizeof k->none); return 0; }
    if (w > best) w = best;
    if (w < 2) w = 2;                                               /* (a gap of one: with its neighbour) */
    *len_us = w * 1000 + NEED_US + 100;
    return at * 1000 + FRAME_US;
}

static void work(void)
{
    static int asked, look, tries, nlook;
    static int64_t idle_us;
    const spec_deep_t *d;
    if (P.state && !g_setup) { g_next = 0; play(); return; }
    if (g_wish.until && V.sel != g_wish.b) g_wish.until = 0;        /* another block was chosen since */
    if (g_wish.until && V.b[g_wish.b].lists != g_wish.lists) {
        if (now_us() < g_wish.until) play_start(g_wish.b, g_wish.sid, 0);
        else { g_wish.until = 0; say(2, 5000, "Its block's list did not say where it is"); }
        if (P.state) return;
    }
    if (g_setup) {
        play_stop();
        g_setup = 0; asked = tries = nlook = 0; g_nsur = 0; V.over = 0; V.phase = DP_SETUP; V.now = -1; V.have = 0;
        for (int i = 0; i < DAB_BLOCKS; i++) {
            dab_ens_t *e = V.b[i].e;
            memset(&V.b[i], 0, sizeof V.b[i]);
            V.b[i].cn = -99;
            for (int j = 0; j <= DAB_DIVS; j++) V.b[i].seen[j] = -99;
            free(e);
        }
        g_dirty |= 1;
    }
    if (g_stale) { g_stale = 0; asked = 0; }
    if (g_again) { g_again = 0; if (asked) { DBG("other settings than asked for: sent again\n"); asked = 0; g_depth = 0; g_tdiv = 0; } }
    if (asked && g_shm->deep_at) R.at = now_us();        /* (it is being read) */
    if (asked && now_us() - R.at > 12000000) {      /* a command was lost, phoenix takes its time, or no list comes where it was expected */
        DBG("no record\n");
        if (R.block >= 0) { V.b[R.block].frame_us = 0; memset(V.b[R.block].none, 0, sizeof V.b[0].none); }
        asked = 0; g_depth = 0; g_tdiv = 0; R.at = now_us();
        setf(":RUNning ON");
    }
    if (g_next) {                                           /* another block was chosen: the one that is being read goes on when it is still its turn */
        g_next = 0;
        if (V.phase >= DP_READ && !(V.phase == DP_READ && asked && choose_next() == R.block)) { asked = 0; V.phase = DP_READ; }
    }
    switch (V.phase) {
    case DP_SETUP:                                          /* V/div, and all that is there up to 500 MHz */
        if (!asked) {
            drop();
            input_to();
            scope(40000, 2e-6);
            g_set_us = now_us() + 100000;
            post(-1, NULL, 0, 0);
            asked = 1;
            say(0, 0, "Setting the input\xe2\x80\xa6");
            return;
        }
        if (!(d = take())) return;
        {
            int pk = -d->lo[S.input] > d->hi[S.input] ? -d->lo[S.input] : d->hi[S.input];
            V.over = d->clipped[S.input] > d->n / 2000;
            DBG("input: peak %d, clipped %d, step %d\n", pk, d->clipped[S.input], g_vd);
            if (!S.vdiv && tries < 12) {
                int k = g_vd;
                if (V.over) k++;
                else while (k > 0 && pk * MC_VD[g_vd] / MC_VD[k - 1] < 105) k--;
                if (k >= MC_NS) k = MC_NS - 1;
                if (k != g_vd) { vdiv_to(k); tries++; g_nsur = 0; return; }      /* (the same request: the next record answers it) */
            }
            spd_info_t in;
            spd_cfg_t c = { .fs = d->fs, .vpc = MC_VD[g_vd] * g_probe[S.input] / 25.0, .overlap = 50, .max_seg = 3, .dc = 1, .clip_lo = -128, .clip_hi = 127 };
            if (!spd_power(&g_real, &c, d->raw[S.input], d->nraw, g_p, &in)) return;
            for (int i = 0; i <= SUR_N / 2; i++) g_sur[i] = g_nsur ? g_sur[i] + g_p[i] : g_p[i];
            if (++g_nsur < NSUR) return;
            picture();
        }
        V.phase = DP_LOOK; asked = 0;
        g_dirty |= 1;
        return;
    case DP_LOOK: {                                         /* a short record of each block, the strongest first; those with DAB are read before the quiet ones are looked at */
        dab_plan_t p;
        if (!asked) {
            look = -1;
            for (int i = 0; i < DAB_BLOCKS; i++) if (V.b[i].state == DB_NEW && (look < 0 || V.b[i].level > V.b[look].level)) look = i;
            if (S.stay) look = V.b[V.sel].state == DB_NEW ? V.sel : -1;
            if (look < 0 || (!S.stay && V.b[look].level < QUIET && choose_next() >= 0)) { V.phase = DP_READ; V.now = -1; g_dirty |= 1; return; }
            if (!V.b[look].looks) nlook++;
            if (dab_plan(g_sur, SUR_N / 2 + 1, SUR_DF, dab_freq(look), NULL, LOOK, g_per, &p)) { V.b[look].state = DB_NONE; return; }
            scope(p.depth, p.tdiv);
            post(look, &p, 0, 0);
            V.now = look; asked = 1;
            g_dirty |= 1;
            if (S.stay) say(0, 0, "Looking for DAB: block %s", DAB_NAME[look]);
            else say(0, 0, "Looking for DAB: block %s, %d of %d", DAB_NAME[look], nlook, DAB_BLOCKS);
            return;
        }
        if (!(d = take())) return;
        dab_blk_t *k = &V.b[look];
        if (d->n > 100000) g_per = 0.7 * g_per + 0.3 * d->read_us * 1e-6 / d->n;
        dab_piece(&g_d, g_shm->liq[d - g_shm->deep], d->nlq, d->fs / (d->m * d->d2), R.p.off, R.p.mirror, &g_r, NULL);
        k->cn = k->seen[1] = (float)g_r.cn;
        /* something faint counts when it is there in both halves of two records, and is not the edge of a strong block beside it */
        if (g_r.cn > WEAK) k->state = DB_SIGNAL;
        else if (g_r.cn > THERE && g_r.both > THERE && !edge(look)) { if (k->looks++) k->state = DB_WEAK; }
        else k->state = DB_NONE;
        DBG("%s: guard %.3f, %.1f dB (both halves %.1f), level %.1f dB; read %d in %d ms (wire %d, mixer %d)\n", DAB_NAME[look], g_r.guard, g_r.cn, g_r.both, k->level, d->n, d->read_us / 1000,
            d->wire_us / 1000, d->ddc_us / 1000);
        asked = 0;
        g_dirty |= 1;
        return; }
    case DP_READ: {
        if (!asked) {
            int b = choose_next();
            if (b >= 0 && b != V.now) V.b[b].since = V.b[b].reads;
            V.now = b;
            for (int i = 0; b < 0 && i < DAB_BLOCKS; i++) if (V.b[i].state == DB_NEW) { V.phase = DP_LOOK; return; }
            if (b < 0) {
                V.phase = DP_IDLE; idle_us = now_us(); g_dirty |= 1;
                for (int i = 0; i < DAB_BLOCKS; i++)        /* what is shown: a block that has stations, the strongest */
                    if (!g_user_us && V.b[i].lists && (b < 0 || V.b[i].cn > V.b[b].cn)) b = i;
                if (b >= 0) select_block(b, 0);
                return;
            }
            if (!g_user_us || now_us() - g_user_us > 60000000) { g_user_us = 0; select_block(b, 0); }
            dab_blk_t *k = &V.b[b];
            dab_plan_t p;
            if (dab_plan(g_sur, SUR_N / 2 + 1, SUR_DF, dab_freq(b), k->seen, 0, g_per, &p)) { k->state = DB_WEAK; g_dirty |= 1; if (S.stay) { V.phase = DP_IDLE; idle_us = now_us(); } return; }
            if (k->frame_us && k->vain > 2) k->frame_us = 0;             /* (not where it was expected: all of a record again) */
            int64_t win = k->frame_us ? k->frame_us - EDGE_US : 0;
            int len = NEED_US + 2 * EDGE_US;
            if (!win) win = hunt(k, p.n / p.fs * 1e6, &len);
            DBG("%s: %.4g MSa/s (by %d%s), %d points %g s/div, n %d, m %d d2 %d, %.1f dB expected%s\n", DAB_NAME[b], p.fs / 1e6, p.div, p.own ? ", its own" : "", p.depth,
                p.tdiv, p.n, p.m, p.d2, p.cn, k->frame_us ? ", only the list" : win ? ", where it was not looked yet" : "");
            scope(p.depth, p.tdiv);
            post(b, &p, win, len);
            if (!k->frame_us) R.win_us = 0;                             /* (it means: the list is expected there) */
            asked = 1;
            g_dirty |= 1;
            return;
        }
        if (!(d = take())) return;
        dab_blk_t *k = &V.b[R.block];
        if (!R.win_us && d->n > 100000) g_per = 0.7 * g_per + 0.3 * d->read_us * 1e-6 / d->n;
        if (d->clipped[S.input] > d->n / 300 && !S.vdiv) { say(2, 3000, "The signal became stronger: once more from the start"); g_setup = 1; return; }
        if (!k->e && (k->e = malloc(sizeof *k->e))) dab_clear(k->e);
        if (!k->e) return;
        uint32_t was = k->e->changes;
        int64_t t0 = now_us();
        double out = d->fs / (d->m * d->d2);
        dab_piece(&g_d, g_shm->liq[d - g_shm->deep], d->nlq, out, R.p.off, R.p.mirror, &g_r, k->e);
        g_calc_ms = (now_us() - t0) / 1e3;
        k->reads++; k->frames += g_r.frames;
        if (g_r.guard > 0) { float c = (float)g_r.cn; k->seen[R.div] = k->seen[R.div] > -90 ? 0.6f * k->seen[R.div] + 0.4f * c : c; k->cn = k->seen[R.div]; }
        V.fs = d->fs;
        if (g_r.frames) { k->npt = g_r.npt; memcpy(k->pt, g_r.pt, sizeof k->pt); } else if (k->vain > 4) k->npt = 0;
        int64_t t0us = d->armed_us + (int64_t)((d->depth - d->skip - d->n) / d->fs * 1e6);       /* the piece's start */
        if (g_r.good) {
            memset(k->none, 0, sizeof k->none);
            /* where the silence before it began, in the scope's time */
            int64_t f = t0us + (int64_t)((g_r.at - DAB_G - DAB_NULL) / (double)DAB_RATE * 1e6);
            int moved = 0;
            if (k->frame_us) { int64_t q = (f - k->frame_us) % FRAME_US; moved = (int)(q > FRAME_US / 2 ? q - FRAME_US : q < -FRAME_US / 2 ? q + FRAME_US : q); }
            DBG("%s: the list's time moved by %d us\n", DAB_NAME[R.block], moved);
            k->lists++; k->vain = 0; k->offset = g_r.offset; k->last_us = now_us();
            k->still = k->e->changes == was ? k->still + 1 : 0;
            k->frame_us = f;
            if (!R.win_us || abs(moved) > 400) asked = 0;        /* from now on only that part; or it wandered off */
            k->state = complete(k) ? DB_DONE : DB_LIST;
        } else {
            k->vain++;
            if (!g_r.frames && !R.win_us && g_r.cn > WEAK) {        /* it does not begin in there: elsewhere the next time */
                for (int64_t t = (t0us + 999) / 1000; (t + 1) * 1000 + NEED_US <= t0us + (int64_t)(d->n / d->fs * 1e6); t++) k->none[t % 96] = 1;
                asked = 0;
            }
        }
        DBG("%s: %.1f dB, %d frames, sync %.2f, %d of %d right, %d services, %d named; read %d in %d ms, worked out in %.0f ms\n", DAB_NAME[R.block], g_r.cn, g_r.frames, g_r.sync,
            g_r.good, g_r.fibs, k->e->nsrv, dab_named(k->e, NULL), d->n, d->read_us / 1000, g_calc_ms);
        /* no list although it was there several times, or no signal any more: the others first */
        double top = -99;                                          /* (at the rate where it was heard best) */
        for (int i = 1; i <= DAB_DIVS; i++) if (k->seen[i] > top) top = k->seen[i];
        if (!k->lists) k->state = k->reads >= 25 || k->frames >= 4 || (k->reads >= 3 && top <= WEAK) ? top > THERE && !edge(R.block) ? DB_WEAK : DB_NONE : DB_SIGNAL;
        if (k->state <= DB_WEAK || top <= WEAK) asked = 0;
        if (k->vain > 2 && R.win_us) asked = 0;
        int b = choose_next();
        if (b != R.block || k->state == DB_DONE) asked = 0;
        if (S.stay && k->state == DB_DONE) { V.phase = DP_IDLE; idle_us = now_us(); }
        else if (k->vain == 4) asked = 0;                     /* (what was measured may speak for another rate) */
        g_dirty |= 1;
        return; }
    case DP_PLAY: V.phase = DP_READ; return;
    case DP_IDLE:                                           /* all is read: what is shown is kept fresh, a list now and then */
        V.now = -1;
        if (choose_next() >= 0 && (!S.stay || now_us() - idle_us > 5000000)) { V.phase = DP_READ; asked = 0; }
        return;
    }
}

static void hint(void)
{
    int n = 0, st = 0, left = 0, weak = 0;
    for (int i = 0; i < DAB_BLOCKS; i++) {
        const dab_blk_t *k = &V.b[i];
        int s = 0;
        if (k->e && k->lists) { n++; dab_named(k->e, &s); st += s; }
        left += k->state == DB_SIGNAL || k->state == DB_LIST; weak += k->state == DB_WEAK;
    }
    if (V.phase < DP_READ) return;
    if (P.state) {
        if (P.state != PL_ON) say(0, 0, "%s: looking for its place in the block\xe2\x80\xa6", P.name);
        else if (P.share < 60 && now_us() - P.told_us < 2000000 && V.quality >= 0) say(2, 0, "%s: too weak, %d %% comes right. Move the antenna", P.name, P.share);
        else say(1, 0, "%s plays on the web page, tab DAB. Soon only its name stays here: less noise", P.name);
        return;
    }
    if (V.over) say(2, 0, "The input is too strong: choose a larger Range or a shorter antenna");
    else if (S.stay && !V.b[V.sel].lists && V.b[V.sel].cn > -90 && V.b[V.sel].cn <= WEAK) {
        if (V.b[V.sel].cn > THERE) say(2, 0, "Block %s: DAB is there, %.1f dB; its list needs about 5. Move the antenna", DAB_NAME[V.sel], V.b[V.sel].cn);
        else say(2, 0, "Block %s: nothing heard yet. Move the antenna, Signal shows what helps", DAB_NAME[V.sel]);
    } else if (V.phase == DP_READ && V.now >= 0 && !V.b[V.now].lists) say(0, 0, "Block %s: waiting for its list of stations\xe2\x80\xa6", DAB_NAME[V.now]);
    else if (V.phase == DP_READ && V.now >= 0 && V.b[V.now].state != DB_DONE) {
        if (left > 1 && !S.stay) say(0, 0, "Block %s: collecting the names, %d more to read", DAB_NAME[V.now], left - 1);
        else say(0, 0, "Block %s: collecting the names", DAB_NAME[V.now]);
    }
    else if (n) say(1, 0, "%d ensemble%s, %d stations. T/DIV chooses one, F1 plays it on the web page", n, n == 1 ? "" : "s", st);
    else if (weak) say(2, 0, "DAB is there, but too weak: a better antenna, or another place for it");
    else say(2, 0, "No DAB found. Is the antenna at CH%d? Try it at the window, 32 cm long and upright", S.input + 1);
}

/* ============================================================ the keys */
enum { A_NONE, A_PLAY, A_SCAN, A_STAY, A_INPUT, A_RANGE, A_OFF, A_CLOSE };
static const struct { const char *label; int lists; } ITEM[] = {
    [A_NONE] = { "", 0 }, [A_PLAY] = { "Play", 0 }, [A_SCAN] = { "Scan Again", 0 }, [A_STAY] = { "Stay Here", 1 }, [A_INPUT] = { "Input", 1 }, [A_RANGE] = { "Range", 1 }, [A_OFF] = { "Display Off", 0 }, [A_CLOSE] = { "Close", 0 },
};
#define PAGES 2
static const uint8_t MENUS[PAGES][MENU_ITEMS] = { { A_PLAY, A_SCAN, A_STAY, A_OFF, A_CLOSE }, { A_INPUT, A_RANGE } };
static int g_page;
#define MENU (MENUS[g_page])
static int64_t g_list_us;

static int choices(int a, int *cur, char t[MENU_LIST][20])
{
    int n = 0;
    *cur = -1;
    switch (a) {
    case A_STAY: snprintf(t[0], 20, "Off"); snprintf(t[1], 20, "On"); *cur = S.stay; return 2;
    case A_INPUT: snprintf(t[0], 20, "CH1"); snprintf(t[1], 20, "CH2"); *cur = S.input; return 2;
    case A_RANGE:
        snprintf(t[n++], 20, "Auto");
        for (int i = 0; i < MC_NS && n < MENU_LIST; i++) {
            double v = MC_VD[i];
            if (v < 1) snprintf(t[n], 20, "%g mV", v * 1e3); else snprintf(t[n], 20, "%g V", v);
            n++;
        }
        *cur = S.vdiv < n ? S.vdiv : 0;
        return n;
    }
    return 0;
}

static void choose(int a, int k)
{
    switch (a) {
    case A_STAY: S.stay = k != 0; g_next = 1; break;
    case A_INPUT: if (k != S.input) { S.input = k; V.input = k; g_setup = 1; } break;
    case A_RANGE: if (k != S.vdiv) { S.vdiv = k; g_vd = -1; g_setup = 1; } break;
    }
    g_dirty |= 1;
}

static void play_key(int i)                     /* the station i of the block that is shown: plays it, or stops it */
{
    const dab_ens_t *e = V.b[V.sel].e;
    if (!e || i < 0 || i >= e->nsrv) { if (P.state) play_stop(); else say(2, 4000, "Choose a block with stations first: V0, and T/DIV for the station"); return; }
    int same = P.state && P.block == V.sel && P.sid == e->srv[i].sid;
    if (same) play_stop(); else play_start(V.sel, e->srv[i].sid, 2500000);
}

static void act(int a)
{
    if (a == A_PLAY) play_key(V.cur);
    if (a == A_CLOSE) g_quit = 1;
    if (a == A_OFF && dark_set(1)) say(2, 4000, "The display does not take the command");
    if (a == A_SCAN) { g_setup = 1; g_user_us = 0; }
}

static void menu_fill(void)
{
    menu_t *m = &V.m;
    static char t[MENU_LIST][20];
    snprintf(m->title, sizeof m->title, "DAB");
    snprintf(m->page, sizeof m->page, "%c/%c", '1' + g_page, '0' + PAGES);
    for (int i = 0; i < MENU_ITEMS; i++) {
        int a = MENU[i], cur = 0;
        memset(&m->it[i], 0, sizeof m->it[i]);
        if (a == A_NONE) continue;
        m->it[i].on = 1;
        m->it[i].action = !ITEM[a].lists;
        const dab_ens_t *e = V.b[V.sel].e;
        int stop = a == A_PLAY && P.state && (!e || (P.block == V.sel && V.cur < e->nsrv && e->srv[V.cur].sid == P.sid));
        snprintf(m->it[i].label, sizeof m->it[i].label, "%s", stop ? "Stop" : ITEM[a].label);
        int n = choices(a, &cur, t);
        if (n) snprintf(m->it[i].value, sizeof m->it[i].value, "%s", cur >= 0 ? t[cur] : "\xe2\x80\x94");
        if (i == m->sel && n) { m->nlist = n; m->cur = cur; memcpy(m->list, t, sizeof m->list); }
    }
}

static void list_close(void) { if (V.m.sel >= 0) { V.m.sel = -1; g_dirty |= 1; } }

static void scroll(int d)                       /* the station that is chosen */
{
    int n = dui_rows(V.b[V.sel].e), c = V.cur + d;
    if (c > n - 1) c = n - 1;
    if (c < 0) c = 0;
    int t = V.top;
    if (c < t) t = c;
    if (c > t + DV_ROWS - 1) t = c - DV_ROWS + 1;
    if (t != V.top || c != V.cur) { V.top = t; V.cur = c; g_dirty |= 1; }
}

static void to_signal(int d)                    /* the next block with DAB in it */
{
    for (int i = V.sel + d; i >= 0 && i < DAB_BLOCKS; i += d)
        if (V.b[i].state >= DB_WEAK) { select_block(i, 1); g_next = 1; return; }
}

/* codes as in sdr_job.c: F1 .. F5 2..6, page 7, V0 45 / 46 and push 33, Level 43 / 44, T/DIV 51 / 52 */
static void key(int code, int value)
{
    int knob = code >= PANEL_KNOB_FIRST && code <= PANEL_KNOB_LAST;
    if (knob ? value != 0 : value != 1) return;
    static char t[MENU_LIST][20];
    if (code >= 2 && code <= 6) {
        int i = code - 2, a = MENU[i], cur = 0;
        if (a == A_NONE) return;
        if (!ITEM[a].lists) { list_close(); act(a); return; }
        int n = choices(a, &cur, t);
        if (V.m.sel == i && n) choose(a, (cur + 1) % n);
        V.m.sel = i;
        g_list_us = now_us();
        g_dirty |= 1;
        return;
    }
    if ((code == 45 || code == 46) && V.m.sel >= 0) {
        int a = MENU[V.m.sel], cur = 0, n = choices(a, &cur, t), k = cur + (code == 45 ? 1 : -1);
        if (k >= 0 && k < n) choose(a, k);
        g_list_us = now_us();
        return;
    }
    switch (code) {
    case 45: case 46: select_block(V.sel + (code == 45 ? 1 : -1), 1); g_next = 1; break;
    case 43: case 44: to_signal(code == 43 ? 1 : -1); break;
    case 51: case 52: scroll(code == 51 ? 1 : -1); break;
    case 15: case 16: choose(A_INPUT, code - 15); break;    /* CH1, CH2 */
    case 7: list_close(); g_page = (g_page + 1) % PAGES; g_dirty |= 1; break;
    case 33: list_close(); break;
    case 1: if (V.m.sel >= 0) list_close(); else g_quit = 1; break;
    }
}

/* the screen shows only the station's name: a key brings all of it back, and does nothing else then */
static int lit(void)
{
    P.lit_us = now_us();
    if (V.screen == DN_FULL) return 0;
    screen();
    return 1;
}

static void clicks(void)
{
    ptr_ev_t e;
    int id, twice;
    while (mouse_read(&g_mouse, &e, &id, &twice)) {
        if (lit()) continue;
        if (e.type == PTR_WHEEL && e.wheel) {
            int up = e.wheel > 0, n = abs(e.wheel);
            if (id >= MS_KEY && id < MS_KEY + MENU_ITEMS) { if (!ITEM[MENU[id - MS_KEY]].lists) continue; V.m.sel = id - MS_KEY; g_dirty |= 1; }
            if (V.m.sel < 0) { if (id == DS_LIST || id >= DS_ROW) scroll(up ? -n : n); else if (id >= DS_BLOCK && id < DS_LIST) { select_block(V.sel + (up ? 1 : -1), 1); g_next = 1; } continue; }
            for (; n > 0; n--) key(up ? 46 : 45, 0);
            continue;
        }
        if (e.type != PTR_DOWN) continue;
        if (id >= DS_ROW && id < DS_ROW + DV_ROWS && e.btn == PTR_LEFT) { int was = V.cur; list_close(); scroll(V.top + id - DS_ROW - V.cur); if (twice && was == V.cur) play_key(V.cur); continue; }
        if (e.btn == PTR_RIGHT) { key(1, 1); continue; }
        if (e.btn != PTR_LEFT) continue;
        if (id == MS_OUT) list_close();
        else if (id >= DS_BLOCK && id < DS_BLOCK + DAB_BLOCKS) { select_block(id - DS_BLOCK, 1); g_next = 1; }
        else if (id >= MS_LIST && id < MS_CARD) { if (V.m.sel >= 0) choose(MENU[V.m.sel], id - MS_LIST); list_close(); }
        else if (id == MS_PAGE) key(7, 1);
        else if (id >= MS_KEY && id < MS_PAGE) { if (V.m.sel == id - MS_KEY) list_close(); else key(2 + id - MS_KEY, 1); }
    }
}

/* ============================================================ status */
static void jtext(FILE *f, const char *k, const char *s)
{
    fprintf(f, ",\"%s\":\"", k);
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') fprintf(f, "\\%c", c); else if (c < 32) fprintf(f, "\\u%04x", c); else fputc(c, f);
    }
    fputc('"', f);
}

static void status_write(void)
{
    static const char *const PHASE[] = { "setup", "look", "read", "idle", "play" };
    static const char *const SCREEN[] = { "full", "name" };
    static const char *const STATE[] = { "new", "none", "weak", "signal", "list", "done" };
    static int64_t at;
    static int was, scr;
    int64_t t = now_us();
    if (t - at < 1000000 && P.state == was && V.screen == scr) return;
    at = t; was = P.state; scr = V.screen;
    FILE *f = fopen(DAB_JSON ".new", "w");
    if (!f) return;
    fprintf(f, "{\"open\":1,\"phase\":\"%s\",\"block\":\"%s\",\"now\":\"%s\",\"stay\":%d,\"input\":%d,\"range\":%d,\"vdiv\":%g,\"over\":%d,\"fs\":%.0f,\"calc_ms\":%.0f,\"kind\":%d,\"screen\":\"%s\"",
            PHASE[V.phase], DAB_NAME[V.sel], V.now >= 0 ? DAB_NAME[V.now] : "", S.stay, S.input + 1, S.vdiv, g_vd >= 0 ? MC_VD[g_vd] : 0, V.over, V.fs, g_calc_ms, V.kind, SCREEN[V.screen]);
    jtext(f, "message", V.msg);
    if (P.state) {
        static const char *const HOW[] = { "", "base", "find", "learn", "on" };
        fprintf(f, ",\"play\":{\"state\":\"%s\",\"block\":\"%s\",\"sid\":\"%04X\",\"kbps\":%d,\"right\":%d,\"cn\":%.1f,\"run\":%u,\"piece\":%u,\"rate\":%d,\"sbr\":%d,\"ps\":%d,\"stereo\":%d,\"fs\":%.0f,\"screen\":\"%s\"",
                HOW[P.state], DAB_NAME[P.block], (unsigned)P.sid, P.sub.kbps, P.share, P.d->cn, P.run, P.piece, P.au.rate48 ? 48000 : 32000, P.au.sbr, P.au.ps, P.au.stereo, P.fs, SCREEN[V.screen]);
        jtext(f, "name", P.name);
        fputc('}', f);
    }
    fprintf(f, ",\"blocks\":[");
    for (int i = 0; i < DAB_BLOCKS; i++) {
        const dab_blk_t *k = &V.b[i];
        fprintf(f, "%s{\"name\":\"%s\",\"f\":%.0f,\"state\":\"%s\",\"level\":%.1f", i ? "," : "", DAB_NAME[i], dab_freq(i), STATE[k->state], k->level);
        if (k->cn > -90) fprintf(f, ",\"cn\":%.1f", k->cn);
        if (k->reads) fprintf(f, ",\"reads\":%d,\"lists\":%d", k->reads, k->lists);
        const dab_ens_t *e = k->lists ? k->e : NULL;
        if (e) {
            char b[24];
            dab_time(e, b, sizeof b);
            fprintf(f, ",\"offset\":%.0f,\"eid\":\"%04X\",\"cu\":%d,\"fibs\":%d,\"bad\":%d", k->offset, (unsigned)e->eid, dab_cu(e), e->fibs, e->bad);
            jtext(f, "ensemble", e->name);
            jtext(f, "time", b);
            fprintf(f, ",\"services\":[");
            for (int j = 0; j < e->nsrv; j++) {
                const dab_srv_t *s = &e->srv[j];
                const char *codec = "";
                char p[8] = "";
                const dab_sub_t *u = dab_sound(e, s, &codec, p);
                fprintf(f, "%s{\"sid\":\"%0*X\",\"data\":%d,\"kbps\":%d", j ? "," : "", s->data ? 8 : 4, (unsigned)s->sid, s->data, u ? u->kbps : 0);
                jtext(f, "name", s->named ? s->name : "");
                jtext(f, "codec", u ? codec : "");
                jtext(f, "protection", u ? p : "");
                jtext(f, "kind", s->pty > 0 ? rds_pty(s->pty) : "");
                jtext(f, "language", s->lang > 0 ? dab_lang(s->lang) : "");
                fputc('}', f);
            }
            fputc(']', f);
        }
        fputc('}', f);
    }
    fprintf(f, "]}\n");
    if (fclose(f) || rename(DAB_JSON ".new", DAB_JSON)) unlink(DAB_JSON ".new");
}

/* ============================================================ commands */
static int command(const char *n, const char *v, int go)
{
    static char t[MENU_LIST][20];
    static const struct { const char *name; int a; } NAMES[] = { { "stay", A_STAY }, { "input", A_INPUT }, { "range", A_RANGE } };
    if (!strcasecmp(n, "block")) {
        int b = block_of(v), d = !strcasecmp(v, "next") ? 1 : !strcasecmp(v, "prev") ? -1 : 0;
        if (b < 0 && !d) return -1;
        if (go) { if (d) to_signal(d); else { select_block(b, 1); g_next = 1; } }
        return 0;
    }
    if (!strcasecmp(n, "play")) {                       /* a station's identifier, "7B:1201" or in the block that is shown; or off */
        char *end;
        const char *c = strchr(v, ':');
        char bn[8] = "";
        if (!strcasecmp(v, "off")) { if (go) { g_wish.until = 0; play_stop(); } return 0; }
        if (c && (size_t)(c - v) < sizeof bn) memcpy(bn, v, (size_t)(c - v));
        int b = c ? block_of(bn) : V.sel;
        unsigned long sid = strtoul(c ? c + 1 : v, &end, 16);
        if (b < 0 || *end || !sid) return -1;
        if (!go) return 0;
        int at = station(b, (uint32_t)sid);
        for (int i = 0; !c && at < 0 && i < DAB_BLOCKS; i++) if ((at = station(i, (uint32_t)sid)) >= 0) b = i;      /* (no block given: the one that has it) */
        select_block(b, 1);
        if (at >= 0) scroll(at - V.cur);
        play_start(b, (uint32_t)sid, 0);
        return 0;
    }
    if (!strcasecmp(n, "screen")) {                     /* what it shows while a station plays: its name only, or all */
        int full = !strcasecmp(v, "full");
        if (!full && strcasecmp(v, "name")) return -1;
        if (go) { g_full = full; P.lit_us = now_us() - LIT_US - 1; }
        return 0;
    }
    if (!strcasecmp(n, "scan")) { if (go) act(A_SCAN); return 0; }
    for (unsigned i = 0; i < sizeof NAMES / sizeof *NAMES; i++) {
        if (strcasecmp(n, NAMES[i].name)) continue;
        int cur, m = choices(NAMES[i].a, &cur, t), k = -1;
        if (NAMES[i].a == A_STAY) k = !strcasecmp(v, "on") || !strcmp(v, "1") ? 1 : !strcasecmp(v, "off") || !strcmp(v, "0") ? 0 : -1;
        else for (int q = 0; q < m && k < 0; q++) if (!strcasecmp(t[q], v)) k = q;
        if (k < 0) return -1;
        if (go) choose(NAMES[i].a, k);
        return 0;
    }
    return -1;
}

static void cmds(void)
{
    char l[64], n[16], v[24];
    FILE *f = fopen(DAB_CMD, "r+");
    if (!f) return;
    if (flock(fileno(f), LOCK_EX)) {}
    while (fgets(l, sizeof l, f)) if (sscanf(l, "%15s %23[^\n]", n, v) == 2) command(n, v, 1);
    if (ftruncate(fileno(f), 0)) {}
    fclose(f);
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

/* heartbeat, keys, the screen: between two steps of the work, and while a list is worked out (dab.h, tick) */
static int64_t g_pumped;
static void pump(void)
{
    static int64_t drawn, tried;
    static int cost;
    int64_t t = g_pumped = now_us();
    g_shm->alive_us = t;
    if (phoenix_away()) g_term = 1;
    if (g_term) return;
    if (g_kick) { g_kick = 0; cmds(); }
    while (g_shm->key_r != g_shm->key_w) {
        spec_key_t k = g_shm->keys[g_shm->key_r % SPEC_KEYS];
        g_shm->key_r++;
        if (!lit()) key(k.code, k.value);
    }
    if (g_mouse.fd > 0) clicks();
    else if (t - tried > 3000000) { tried = t; if (!mouse_open(&g_mouse, 0, 0, 800, 480, 0)) g_dirty |= 1; }
    if (V.m.sel >= 0 && t - g_list_us > 4000000) list_close();
    if (g_told_us && t > g_told_us) g_told_us = 0;
    screen();
    if (!g_dirty || t - drawn < (cost > 40000 ? 2 * cost : 60000)) return;
    int all = g_dirty & 1;
    g_dirty = 0;
    if (V.screen == DN_NAME) {
        static float cn;
        static int right;                                    /* (only what is another now: each drawing takes the processor from the sound) */
        if (all || fabsf(V.pcn - cn) >= 0.05f || V.quality != right) { dui_name(&V, all); drawn = now_us(); }
        cn = V.pcn; right = V.quality;
        return;
    }
    menu_fill();
    if (all) { dui_draw(&V); dui_spots(&g_mouse, &V); } else dui_top(&V);
    drawn = now_us();
    if (all) cost = (int)(drawn - t);
}
static void tick(void) { if (now_us() - g_pumped > 60000) pump(); }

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
    s->keymask[0] = s->keymask[1] = 0xffffffffu;
    s->key_r = s->key_w;
    s->deep_r = s->deep_w;
    s->size = sizeof *s;
    s->version = SPEC_VERSION;
    __sync_synchronize();
    s->magic = SPEC_MAGIC;
    return s;
}

static int job(void)
{
    int lk = open(DAB_LOCK, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (lk < 0 || flock(lk, LOCK_EX | LOCK_NB)) { fprintf(stderr, "dab: it is open already\n"); return 1; }
    if (ftruncate(lk, 0)) {}
    dprintf(lk, "%d\n", (int)getpid());
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_term;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
    sa.sa_handler = on_kick;
    sigaction(SIGUSR1, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);
    g_debug = getenv("DAB_DEBUG") != NULL;
    if (file_exists("/tmp/dsomod-dab.debug") && freopen(DAB_LOG, "a", stderr)) { setvbuf(stderr, NULL, _IOLBF, 0); g_debug = 1; }
    set_load();
    V.sel = S.block; V.input = S.input; V.now = -1; V.m.sel = -1;
    if (mui_open()) { fprintf(stderr, "dab: no screen\n"); return 1; }
    mui_status("Starting\xe2\x80\xa6");
    int rc = 0;
    const char *who = NULL;
    for (int i = 0; i < 24 && (who = view_wait(VIEW_DAB, 500)) && !g_term; i++) {}      /* it puts its settings back first */
    if (who) { toast_post("DAB: another screen is still closing"); rc = 1; goto out; }
    if (!(g_shm = shm_make())) { toast_post("DAB: not enough memory"); rc = 1; goto out; }      /* (the shared memory only after that: the other screen removes its file as the last thing it does, and phoenix would not find ours) */
    g_shm->keys_on = 1; g_shm->full = 2; g_shm->on = 1;
    g_sur = calloc(SUR_N / 2 + 2, sizeof *g_sur);
    g_p = malloc((SUR_N / 2 + 2) * sizeof *g_p);
    if (!g_sur || !g_p || spd_init(&g_real, SUR_N, SUR_N, SW_HANN, 0) || dab_open(&g_d, 280000)) { toast_post("DAB: not enough memory"); rc = 1; goto out; }
    g_d.tick = tick;
    spd_mix_table(g_shm->mix);
    if (settings_save()) { toast_post("DAB: the scope does not answer"); rc = 1; goto out; }
    for (int i = 0; i < 40 && !g_shm->deep_ok && !g_term; i++) { g_shm->alive_us = now_us(); ins_pause(50); }
    setf(":RUNning ON");
    for (int i = 0; i < 60 && !g_shm->deep_ok && !g_term; i++) { g_shm->alive_us = now_us(); ins_pause(50); }
    if (!g_shm->deep_ok) { toast_post("DAB needs phoenix 20250418 with dsomod's hooks"); rc = 1; goto back; }
    setf(":TIMebase:MODE MAIN");
    setf(":ACQuire:TYPE NORMal");
    setf(":TIMebase:POSition 0");
    setf(":TRIGger:MODE EDGE");
    setf(":TRIGger:SWEep AUTO");
    setpriority(PRIO_PROCESS, 0, JOB_NICE);
    while (!g_term && !g_quit) {
        pump();
        if (g_dead > 6) { toast_post("DAB: the scope stopped answering"); rc = 1; break; }
        work();
        hint();
        status_write();
        struct timespec n = { 0, 10000000 };
        nanosleep(&n, NULL);
    }
back:
    if (P.state) play_stop();
    dim(0);
    mui_status("Closing\xe2\x80\xa6");
    g_shm->dreq.seq = 0;
    if (!phoenix_away()) settings_back(0);
out:
    if (g_shm) { g_shm->on = 0; g_shm->full = 0; g_shm->keys_on = 0; }
    mouse_close(&g_mouse);
    mui_close();
    if (g_shm) unlink(SPEC_SHM);
    unlink(DAB_JSON);
    if (ftruncate(lk, 0)) {}
    close(lk);
    set_save();
    return rc;
}

/* ============================================================ control */
static int job_pid(void)
{
    char b[16] = "";
    int fd = open(DAB_LOCK, O_RDWR | O_CLOEXEC);
    if (fd < 0) return 0;
    int busy = flock(fd, LOCK_EX | LOCK_NB) && errno == EWOULDBLOCK;
    ssize_t n = busy ? read(fd, b, sizeof b - 1) : 0;
    close(fd);
    return n > 0 ? atoi(b) : 0;
}

int dab_busy(void) { return job_pid() > 1; }
void dab_close(void) { int p = job_pid(); if (p > 1) kill(p, SIGTERM); }

char *dab_json(void)                            /* the web page (web.c): GET /api/dab; malloc'd */
{
    struct stat st;
    int on = dab_busy();
    FILE *f = on ? fopen(DAB_JSON, "r") : NULL;
    char *b = NULL;
    if (f && !fstat(fileno(f), &st) && st.st_size > 2 && st.st_size < 1 << 20 && (b = malloc((size_t)st.st_size + 1))) {
        size_t n = fread(b, 1, (size_t)st.st_size, f);
        b[n] = 0;
    }
    if (f) fclose(f);
    if (!b && (b = malloc(24))) snprintf(b, 24, "{\"open\":%d}\n", on);
    return b;
}

int dab_tell(const char *name, const char *v, char *msg, size_t ml)
{
    int pid = job_pid();
    if (pid < 2) { snprintf(msg, ml, "DAB: it is not open"); return 1; }
    for (const char *s = v; *s; s++) if ((unsigned char)*s < 32) { snprintf(msg, ml, "DAB: not a value"); return 2; }
    if (strlen(v) > 23 || command(name, v, 0)) { snprintf(msg, ml, "DAB: no %.20s %.30s", name, v); return 2; }
    FILE *f = fopen(DAB_CMD, "a");
    if (!f || flock(fileno(f), LOCK_EX)) { if (f) fclose(f); snprintf(msg, ml, "DAB: no room in /tmp"); return 1; }
    fprintf(f, "%s %s\n", name, v);
    if (fclose(f) || kill(pid, SIGUSR1)) { snprintf(msg, ml, "DAB: it does not listen"); return 1; }
    return 0;
}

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
        unlink(DAB_JSON);
        pieces_away();
        dim(0);
        if (saved_read()) settings_back(1);
        toast_post("DAB stopped with an error; the settings are back");
        return 1;
    }
    return WEXITSTATUS(st);
}

/* from the menu: on phoenix's UI thread, so it only starts the job */
int dab_start(void)
{
    if (!scpi_available()) { puts("DAB: phoenix's SCPI hook is not running"); return 1; }
    if (job_pid() > 1) return 0;
    view_take(VIEW_DAB);
    const char *const a[] = { "dsomod", "dab", "run", "--bg", NULL };
    if (ins_detach(a)) { puts("DAB: cannot start"); return 1; }
    return 0;
}

int cmd_dab(int argc, char **argv)
{
    const char *c = argc > 1 ? argv[1] : "status";
    if (!strcmp(c, "on")) return dab_start();
    if (!strcmp(c, "off")) {
        dab_close();
        for (int i = 0; i < 200 && dab_busy(); i++) ins_pause(50);
        puts(dab_busy() ? "DAB: did not stop" : "DAB: closed");
        return dab_busy();
    }
    if (!strcmp(c, "status")) {
        char *b = dab_json();
        if (b) fputs(b, stdout);
        free(b);
        return 0;
    }
    if (!strcmp(c, "set") && argc > 3) {
        char msg[96];
        int r = dab_tell(argv[2], argv[3], msg, sizeof msg);
        if (r) puts(msg);
        return r;
    }
    if (!strcmp(c, "run")) return guard();
    fprintf(stderr, "usage: dsomod dab on | off | status | run |\n"
                    "       set block 7B|next|prev | play SID|off | stay on|off | input ch1|ch2 | range auto|\"20 mV\" | scan 1 | screen name|full\n");
    return 2;
}
