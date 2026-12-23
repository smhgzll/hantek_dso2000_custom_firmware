/* dab_job.c - Utility > Apps > DAB: the digital radio stations that are on the
 * air, on the LCD (docs/DAB.md).
 *
 *   dsomod dab on                  open the screen (the menu item)
 *   dsomod dab off                 close it
 *   dsomod dab set NAME VALUE      block 7B|next|prev, stay on|off, input ch1,
 *                                  range auto, scan 1
 *   dsomod dab status              what it found, as JSON
 *   dsomod dab run                 the job, in the foreground
 *
 * The antenna is at CH1 or CH2. All of Band III is looked at once (1 GSa/s),
 * then a short record of each block tells whether there is DAB in it, and
 * the blocks that are strong enough are read, one after the other, until
 * the names of all their stations are there (dab.c). No sound: that needs all
 * of the time without a gap, and the wire from the FPGA carries 12 million
 * samples a second, where the FM stations fall onto the block.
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
#include "rds.h"
#include "instr.h"
#include "mcalc.h"
#include "sdr.h"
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
static int g_quit, g_dead, g_debug, g_dirty = 1, g_again, g_next, g_setup = 1;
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
    if (b != V.sel) { V.sel = b; V.top = 0; g_dirty |= 1; }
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
    if (g_setup) {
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
    if (V.over) say(2, 0, "The input is too strong: choose a larger Range or a shorter antenna");
    else if (S.stay && !V.b[V.sel].lists && V.b[V.sel].cn > -90 && V.b[V.sel].cn <= WEAK) {
        if (V.b[V.sel].cn > THERE) say(2, 0, "Block %s: DAB is there, %.1f dB; its list needs about 5. Move the antenna", DAB_NAME[V.sel], V.b[V.sel].cn);
        else say(2, 0, "Block %s: nothing heard yet. Move the antenna, Signal shows what helps", DAB_NAME[V.sel]);
    } else if (V.phase == DP_READ && V.now >= 0 && !V.b[V.now].lists) say(0, 0, "Block %s: waiting for its list of stations\xe2\x80\xa6", DAB_NAME[V.now]);
    else if (V.phase == DP_READ && V.now >= 0 && V.b[V.now].state != DB_DONE) {
        if (left > 1 && !S.stay) say(0, 0, "Block %s: collecting the names, %d more to read", DAB_NAME[V.now], left - 1);
        else say(0, 0, "Block %s: collecting the names", DAB_NAME[V.now]);
    }
    else if (n) say(1, 0, "%d ensemble%s, %d stations. The list only: the sound needs more than the scope can read", n, n == 1 ? "" : "s", st);
    else if (weak) say(2, 0, "DAB is there, but too weak: a better antenna, or another place for it");
    else say(2, 0, "No DAB found. Is the antenna at CH%d? Try it at the window, 32 cm long and upright", S.input + 1);
}

/* ============================================================ the keys */
enum { A_NONE, A_SCAN, A_STAY, A_INPUT, A_RANGE, A_CLOSE };
static const struct { const char *label; int lists; } ITEM[] = {
    [A_NONE] = { "", 0 }, [A_SCAN] = { "Scan Again", 0 }, [A_STAY] = { "Stay Here", 1 }, [A_INPUT] = { "Input", 1 }, [A_RANGE] = { "Range", 1 }, [A_CLOSE] = { "Close", 0 },
};
static const uint8_t MENU[MENU_ITEMS] = { A_SCAN, A_STAY, A_INPUT, A_RANGE, A_CLOSE };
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

static void act(int a)
{
    if (a == A_CLOSE) g_quit = 1;
    if (a == A_SCAN) { g_setup = 1; g_user_us = 0; }
}

static void menu_fill(void)
{
    menu_t *m = &V.m;
    static char t[MENU_LIST][20];
    snprintf(m->title, sizeof m->title, "DAB");
    snprintf(m->page, sizeof m->page, "1/1");
    for (int i = 0; i < MENU_ITEMS; i++) {
        int a = MENU[i], cur = 0;
        memset(&m->it[i], 0, sizeof m->it[i]);
        m->it[i].on = 1;
        m->it[i].action = !ITEM[a].lists;
        snprintf(m->it[i].label, sizeof m->it[i].label, "%s", ITEM[a].label);
        int n = choices(a, &cur, t);
        if (n) snprintf(m->it[i].value, sizeof m->it[i].value, "%s", cur >= 0 ? t[cur] : "\xe2\x80\x94");
        if (i == m->sel && n) { m->nlist = n; m->cur = cur; memcpy(m->list, t, sizeof m->list); }
    }
}

static void list_close(void) { if (V.m.sel >= 0) { V.m.sel = -1; g_dirty |= 1; } }

static void scroll(int d)
{
    int n = dui_rows(V.b[V.sel].e), t = V.top + d;
    if (t > n - DV_ROWS) t = n - DV_ROWS;
    if (t < 0) t = 0;
    if (t != V.top) { V.top = t; g_dirty |= 1; }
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
    case 33: list_close(); break;
    case 1: if (V.m.sel >= 0) list_close(); else g_quit = 1; break;
    }
}

static void clicks(void)
{
    ptr_ev_t e;
    int id, twice;
    while (mouse_read(&g_mouse, &e, &id, &twice)) {
        if (e.type == PTR_WHEEL && e.wheel) {
            int up = e.wheel > 0, n = abs(e.wheel);
            if (id >= MS_KEY && id < MS_KEY + MENU_ITEMS) { if (!ITEM[MENU[id - MS_KEY]].lists) continue; V.m.sel = id - MS_KEY; g_dirty |= 1; }
            if (V.m.sel < 0) { if (id == DS_LIST) scroll(up ? -n : n); else if (id >= DS_BLOCK) { select_block(V.sel + (up ? 1 : -1), 1); g_next = 1; } continue; }
            for (; n > 0; n--) key(up ? 46 : 45, 0);
            continue;
        }
        if (e.type != PTR_DOWN) continue;
        if (e.btn == PTR_RIGHT) { key(1, 1); continue; }
        if (e.btn != PTR_LEFT) continue;
        if (id == MS_OUT) list_close();
        else if (id >= DS_BLOCK && id < DS_BLOCK + DAB_BLOCKS) { select_block(id - DS_BLOCK, 1); g_next = 1; }
        else if (id >= MS_LIST && id < MS_CARD) { if (V.m.sel >= 0) choose(MENU[V.m.sel], id - MS_LIST); list_close(); }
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
    static const char *const PHASE[] = { "setup", "look", "read", "idle" };
    static const char *const STATE[] = { "new", "none", "weak", "signal", "list", "done" };
    static int64_t at;
    int64_t t = now_us();
    if (t - at < 1000000) return;
    at = t;
    FILE *f = fopen(DAB_JSON ".new", "w");
    if (!f) return;
    fprintf(f, "{\"open\":1,\"phase\":\"%s\",\"block\":\"%s\",\"now\":\"%s\",\"stay\":%d,\"input\":%d,\"range\":%d,\"vdiv\":%g,\"over\":%d,\"fs\":%.0f,\"calc_ms\":%.0f,\"kind\":%d",
            PHASE[V.phase], DAB_NAME[V.sel], V.now >= 0 ? DAB_NAME[V.now] : "", S.stay, S.input + 1, S.vdiv, g_vd >= 0 ? MC_VD[g_vd] : 0, V.over, V.fs, g_calc_ms, V.kind);
    jtext(f, "message", V.msg);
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
        key(k.code, k.value);
    }
    if (g_mouse.fd > 0) clicks();
    else if (t - tried > 3000000) { tried = t; if (!mouse_open(&g_mouse, 0, 0, 800, 480, 0)) g_dirty |= 1; }
    if (V.m.sel >= 0 && t - g_list_us > 4000000) list_close();
    if (g_told_us && t > g_told_us) g_told_us = 0;
    if (!g_dirty || t - drawn < (cost > 40000 ? 2 * cost : 60000)) return;
    int all = g_dirty & 1;
    g_dirty = 0;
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
    g_shm = shm_make();
    if (!g_shm || mui_open()) { fprintf(stderr, "dab: no screen or no memory\n"); unlink(SPEC_SHM); return 1; }
    g_shm->keys_on = 1; g_shm->full = 2; g_shm->on = 1;
    mui_status("Starting\xe2\x80\xa6");
    int rc = 0;
    const char *who = NULL;
    for (int i = 0; i < 24 && (who = view_wait(VIEW_DAB, 500)) && !g_term; i++) g_shm->alive_us = now_us();
    if (who) { toast_post("DAB: another screen is still closing"); rc = 1; goto out; }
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
    setpriority(PRIO_PROCESS, 0, -5);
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
    mui_status("Closing\xe2\x80\xa6");
    g_shm->dreq.seq = 0;
    if (!phoenix_away()) settings_back(0);
out:
    g_shm->on = 0; g_shm->full = 0; g_shm->keys_on = 0;
    mouse_close(&g_mouse);
    mui_close();
    unlink(SPEC_SHM);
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
                    "       set block 7B|next|prev | stay on|off | input ch1|ch2 | range auto|\"20 mV\" | scan 1\n");
    return 2;
}
