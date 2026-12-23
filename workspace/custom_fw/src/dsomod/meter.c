/* meter.c - Utility > Apps > LCR Meter, Impedance, Part Tester and Voltmeter
 * (docs/METER.md).
 *
 *   dsomod meter lcr | sweep | part | volt   open the screen (the menu items)
 *   dsomod meter off              close it
 *   dsomod meter set NAME VALUE   a setting of the open meter, as in its
 *                                 menus: freq 10k, resistor 47, ch1 ac ...
 *   dsomod meter status           the last readings as KEY=VALUE
 *   dsomod meter run [lcr|...]    the job, in the foreground
 *
 * The LCR meter: the signal generator drives the part through a known
 * resistor; CH1 sees the generator's side, CH2 the point between the two.
 * The ratio of the two sines, amplitude and phase, gives the part's
 * impedance (mcalc.c). The same circuit makes a graph of it over the
 * frequency (meter_sweep.c) and tells parts apart by their current
 * (meter_part.c). The voltmeter reads the mean and the rms of both channels.
 *
 * phoenix goes on underneath, as the driver of the channels and the
 * generator: settings go to it over SCPI, its samples come through
 * pspec.c's shared memory (spec_shm.h), and with "full" set nothing that it
 * draws reaches the LCD and no key reaches it. The screen is drawn here
 * (meter_ui.c), on the framebuffer. Every setting is read first and put back
 * at the end; a second process waits for the job and puts them back if it
 * dies.
 *
 * The calibration (/etc/dsomod/meter.cal) is the meter's own. phoenix's
 * calibration is neither read nor written.
 */
#include "meter_int.h"
#include "mexact.h"
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <strings.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define METER_LOCK  "/tmp/dsomod-meter.lock"     /* the job's pid */
#define METER_LAST  "/tmp/dsomod-meter.last"     /* the last readings */
#define METER_SAVED "/tmp/dsomod-meter.saved"    /* phoenix's settings, until they are back */
#define METER_CMD   "/tmp/dsomod-meter.cmd"      /* NAME VALUE lines for the job (SIGUSR1) */
#define METER_CONF  CONF_DIR "/meter.conf"
#define METER_CAL   CONF_DIR "/meter.cal"
#define METER_CSV   USB_ROOT "/dsomod_meter.csv"

static const char *const SPEED[3] = { "Fast", "Medium", "Slow" };
const int MT_RECS[3] = { 1, 4, 16 };                         /* records a reading */
/* s/div for each test frequency: 7 to 9 periods on the screen */
static const double TB[MC_NF] = { 5e-3, 5e-3, 500e-6, 50e-6, 5e-6, 500e-9 };
#define TB_VOLT 10e-3

meter_set_t S;
meter_view_t V;
mc_cal_t CAL[MC_NP];
static spec_shm_t *g_shm;
static volatile sig_atomic_t g_term, g_kick;
static int g_quit;                       /* MENU on the main page */
volatile int g_restart;
int g_dirty;
static int g_dead;                       /* SCPI questions in a row without an answer */

static void on_term(int s) { (void)s; g_term = 1; }
static void on_kick(int s) { (void)s; g_kick = g_restart = 1; }

static int64_t now_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}

/* say: how the reading stands, with each one anew. answer: what a key did,
 * which stays for three seconds */
static int64_t g_told_us;
#define say    mt_say
#define answer mt_answer
static void told(int kind, const char *fmt, va_list ap)
{
    char b[sizeof V.msg];
    if (now_us() < g_told_us) return;
    vsnprintf(b, sizeof b, fmt, ap);
    if (V.msg_kind == kind && !strcmp(b, V.msg)) return;
    memcpy(V.msg, b, sizeof V.msg);
    V.msg_kind = kind;
    if (!g_dirty) g_dirty = 1;
}

void say(int kind, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    told(kind, fmt, ap);
    va_end(ap);
}

void answer(int kind, const char *fmt, ...)
{
    va_list ap;
    g_told_us = 0;
    va_start(ap, fmt);
    told(kind, fmt, ap);
    va_end(ap);
    g_told_us = now_us() + 3000000;
}

/* ========================================================== settings */
static int in(long v, int lo, int hi, int def) { return v >= lo && v <= hi ? (int)v : def; }

static meter_set_t S_was;                 /* as the file has them */
static void set_load(void)
{
    conf_t c = {0};
    conf_load(&c, METER_CONF);
    S.mode = in(conf_int(&c, "MODE", 0), 0, MT_N - 1, 0);
    S.fn = in(conf_int(&c, "FUNCTION", 0), 0, MF_N - 1, 0);
    S.freq = in(conf_int(&c, "FREQ", 2), 0, MC_NF - 1, 2);
    S.level = in(conf_int(&c, "LEVEL", 3), 0, MC_LEVELS - 1, 3);
    S.ri = in(conf_int(&c, "RESISTOR", 1), 0, MC_NR - 1, 1);
    S.place = in(conf_int(&c, "PLACE", 0), 0, 1, 0);
    S.circuit = in(conf_int(&c, "CIRCUIT", 0), 0, MM_N - 1, 0);
    S.speed = in(conf_int(&c, "SPEED", 1), 0, 2, 1);
    S.vfn[0] = in(conf_int(&c, "CH1", VF_DC), 0, VF_N - 1, VF_DC);
    S.vfn[1] = in(conf_int(&c, "CH2", VF_DC), 0, VF_N - 1, VF_DC);
    S.range = in(conf_int(&c, "RANGE", 0), 0, MC_NS, 0);
    S.show = in(conf_int(&c, "SHOW", 0), 0, SH_N - 1, 0);
    S.from = in(conf_int(&c, "FROM", 1), 0, MC_FROM - 1, 1);
    S.to = in(conf_int(&c, "TO", 3), 0, MC_TO - 1, 3);
    S.points = in(conf_int(&c, "POINTS", 1), 0, 3, 1);
    S.repeat = in(conf_int(&c, "REPEAT", 0), 0, 1, 0);
    S.drive = in(conf_int(&c, "DRIVE", 2), 0, 2, 2);
    S_was = S;
}

static void set_save(void)
{
    if (!memcmp(&S, &S_was, sizeof S)) return;
    conf_t c = {0};
    conf_set_int(&c, "MODE", S.mode);
    conf_set_int(&c, "FUNCTION", S.fn);
    conf_set_int(&c, "FREQ", S.freq);
    conf_set_int(&c, "LEVEL", S.level);
    conf_set_int(&c, "RESISTOR", S.ri);
    conf_set_int(&c, "PLACE", S.place);
    conf_set_int(&c, "CIRCUIT", S.circuit);
    conf_set_int(&c, "SPEED", S.speed);
    conf_set_int(&c, "CH1", S.vfn[0]);
    conf_set_int(&c, "CH2", S.vfn[1]);
    conf_set_int(&c, "RANGE", S.range);
    conf_set_int(&c, "SHOW", S.show);
    conf_set_int(&c, "FROM", S.from);
    conf_set_int(&c, "TO", S.to);
    conf_set_int(&c, "POINTS", S.points);
    conf_set_int(&c, "REPEAT", S.repeat);
    conf_set_int(&c, "DRIVE", S.drive);
    conf_save(&c, METER_CONF, "# dsomod meter: the LCR meter's and the voltmeter's settings (docs/METER.md)\n");
}

/* METER_DEBUG=1 in the environment: what the job does, on stderr */
static int g_debug;
#define DBG(...) do { if (g_debug) { fprintf(stderr, "%7.2f ", (double)(now_us() % 1000000000) / 1e6); fprintf(stderr, __VA_ARGS__); } } while (0)

/* =================================================== phoenix's settings */
static const char *const SAVED[] = {
    ":ACQuire:POINts", ":ACQuire:TYPE",
    ":CHANnel1:PROBe", ":CHANnel2:PROBe", ":CHANnel1:DISPlay", ":CHANnel2:DISPlay",
    ":CHANnel1:COUPling", ":CHANnel2:COUPling", ":CHANnel1:BWLimit", ":CHANnel2:BWLimit",
    ":CHANnel1:INVert", ":CHANnel2:INVert",
    ":CHANnel1:SCALe", ":CHANnel2:SCALe", ":CHANnel1:OFFSet", ":CHANnel2:OFFSet",
    ":TIMebase:SCALe", ":TIMebase:POSition",
    /* (both channels' levels, once one is moved: levels_save()) */
    ":TRIGger:EDGe:SOURce", ":TRIGger:EDGe:LEVel", ":TRIGger:EDGe:SOURce", ":TRIGger:EDGe:LEVel",
    ":TRIGger:EDGe:SOURce", ":TRIGger:EDGe:LEVel", ":TRIGger:MODE", ":TRIGger:SWEep",
    /* the generator: only the LCR meter's and the gain calibration's, from here on */
    ":DDS:TYPE", ":DDS:FREQ", ":DDS:AMP", ":DDS:OFFSet", ":DDS:WAVE:MODE", ":DDS:BURSt:SWITch", ":DDS:SWITch",
    ":RUNning",
};
#define NSAVED ((int)(sizeof SAVED / sizeof *SAVED))
#define PROBE0 2
#define SCALE0 12
#define OFFS0  14
#define LVL0   18
#define GEN0   26
#define GEN1   33
static char g_saved[NSAVED][40];
static uint8_t g_touched[NSAVED];        /* what has been set here since */

static int setf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static int setf(const char *fmt, ...)
{
    char cmd[128];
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
    DBG("%5lld ms %s%s\n", (long long)(now_us() - t0) / 1000, cmd, rc ? " FAILED" : "");
    free(a);
    if (g_shm) g_shm->alive_us = now_us();
    g_dead = rc ? g_dead + 1 : 0;
    return rc;
}

static int ask(const char *cmd, char *out, size_t n)
{
    char *a = NULL;
    size_t len = 0;
    out[0] = 0;
    int64_t t0 = now_us();
    int rc = scpi_call(cmd, strlen(cmd), &a, &len, 2500);
    DBG("%5lld ms %s%s\n", (long long)(now_us() - t0) / 1000, cmd, rc ? " FAILED" : "");
    if (g_shm) g_shm->alive_us = now_us();
    while (!rc && len && strchr("\r\n ", a[len - 1])) len--;
    if (!rc && len) { if (len >= n) len = n - 1; memcpy(out, a, len); out[len] = 0; }
    free(a);
    g_dead = rc ? g_dead + 1 : 0;
    return rc ? rc : out[0] ? 0 : SCPI_FAIL;
}

/* sets one of SAVED, unless phoenix had it already: some of them open a
 * menu of their own (the trigger's) */
static void put(const char *name, const char *v)
{
    const char *as = !strcmp(v, "ON") ? "1" : !strcmp(v, "OFF") ? "0" : v;           /* (what some of them answer) */
    for (int i = NSAVED - 1; i >= 0; i--) if (!strcmp(SAVED[i], name)) {
        if (!g_touched[i] && (!strcasecmp(g_saved[i], v) || !strcmp(g_saved[i], as))) return;
        break;
    }
    setf("%s %s", name, v);
}

/* Settings left behind by a job that died are the ones to put back, not
 * what that job had set */
static int saved_read(void)
{
    char l[96];
    int n = 0;
    FILE *f = fopen(METER_SAVED, "r");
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

static int saved_write(void)
{
    FILE *f = fopen(METER_SAVED ".new", "w");
    if (!f) return -1;
    for (int i = 0; i < NSAVED; i++) fprintf(f, "%s %s\n", SAVED[i], g_saved[i]);
    return fclose(f) || rename(METER_SAVED ".new", METER_SAVED) ? -1 : 0;
}

/* phoenix has a trigger level for each channel and tells the source's */
static void levels_save(void)
{
    if (strcmp(g_saved[LVL0], "-")) return;
    for (int c = 0; c < 2; c++) {
        char *l = g_saved[LVL0 + 2 * c + 1], q[40], b[40];
        setf(":TRIGger:EDGe:SOURce CHANnel%d", c + 1);
        if (ask(":TRIGger:EDGe:LEVel?", l, sizeof g_saved[0])) { strcpy(l, "-"); continue; }
        snprintf(g_saved[LVL0 + 2 * c], sizeof g_saved[0], "CHANnel%d", c + 1);
        /* (it keeps the place on the screen, in divisions; by now the V/div
         * and the channel's place are the meter's: the place is 0) */
        snprintf(q, sizeof q, ":CHANnel%d:SCALe?", c + 1);
        double now = ask(q, b, sizeof b) ? 0 : atof(b), was = atof(g_saved[SCALE0 + c]);
        if (now > 0 && was > 0) snprintf(l, sizeof g_saved[0], "%.6e", atof(l) / now * was - atof(g_saved[OFFS0 + c]));
    }
    saved_write();
}

static int settings_save(void)
{
    if (saved_read()) { memset(g_touched, 1, sizeof g_touched); settings_lent(1); return 1; }     /* from a run that was cut off */
    for (int i = 0; i < NSAVED; i++) {
        char q[48];
        g_saved[i][0] = 0;
        if ((!V.has_gen && i >= GEN0 && i < GEN1) || (i >= LVL0 && i < LVL0 + 4)) { strcpy(g_saved[i], "-"); continue; }
        snprintf(q, sizeof q, "%s?", SAVED[i]);
        if (ask(q, g_saved[i], sizeof g_saved[i]) && ask(q, g_saved[i], sizeof g_saved[i])) return -1;
    }
    if (saved_write()) return -1;
    settings_lent(1);
    return 0;
}

/* all: whatever may have been changed (by a job that died) */
static void settings_back(int all)
{
    for (int i = 0; i < NSAVED; i++) {
        if (!g_saved[i][0] || !strcmp(g_saved[i], "-") || !(all || g_touched[i])) continue;
        int rc = dds_off(SAVED[i], g_saved[i]) ? 0 : setf("%s %s", SAVED[i], g_saved[i]);
        DBG("back: %s %s (%d)\n", SAVED[i], g_saved[i], rc);
    }
    unlink(METER_SAVED);
    settings_lent(0);
}

/* ================================================= the keys, the screen */
static void key(int code, int value);
static void menu_fill(void);
static mouse_t g_mouse;
static void clicks(void);

static int phoenix_away(void)            /* stopped on purpose: its screen belongs to somebody else */
{
    static int64_t at;
    static int away;
    int64_t t = now_us();
    if (t - at > 300000) { at = t; away = file_exists(PHOENIX_STOPPED); }
    return away;
}

int mt_soon;                              /* a key did something: no waiting with g_dirty 1 */
#define g_soon mt_soon

/* keys, heartbeat, the screen; every wait of the job comes through here.
 * 0: go on; 1: the job ends */
static int pump(int ms)
{
    int64_t end = now_us() + (int64_t)ms * 1000;
    static int64_t drawn, tried;
    static int cost;                                         /* us the last drawing took */
    for (;;) {
        int64_t t = now_us();
        g_shm->alive_us = t;
        if (phoenix_away()) g_term = 1;
        if (g_term) return 1;
        while (g_shm->key_r != g_shm->key_w) {
            spec_key_t k = g_shm->keys[g_shm->key_r % SPEC_KEYS];
            g_shm->key_r++;
            key(k.code, k.value);
        }
        if (g_mouse.fd > 0) { if (g_dirty < 2) clicks(); }   /* (the spots are those of the last drawing) */
        else if (t - tried > 3000000) { tried = t; if (!mouse_open(&g_mouse, 0, 0, 800, 480, 0)) g_dirty = 2; }
        if (g_dirty && (g_dirty > 1 || g_soon || t - drawn > (cost > 40000 ? 3 * cost : 120000))) {     /* (at most a quarter of the time) */
            int all = g_dirty > 1;
            g_dirty = g_soon = 0;
            menu_fill();
            for (int c = 0; c < 2; c++) V.gok[c] = CV(c).gok[c];
            mui_draw(&S, &V, &C, all);
            mui_spots(&g_mouse, &S, &V);
            drawn = now_us();
            cost = (int)(drawn - t);
            DBG("drawn in %d ms, all %d\n", (int)((drawn - t) / 1000), all);
        }
        t = now_us();
        if (t >= end) return g_term || g_quit;
        struct timespec n = { 0, (end - t > 15000 ? 15000 : end - t) * 1000L };
        nanosleep(&n, NULL);
    }
}

/* ======================================================== acquisition */
acq_t g_is, g_want;
static double g_fs;
static int64_t g_gate_us;                /* records started before this are older than the settings */
static int g_gate;                       /* when a record does not say when it was started. 2: wait for
                                          * the first one drawn after it, 1: two captures more */
static uint32_t g_gate_arms, g_frame_r;
spec_frame_t g_fr;

/* no record fits for a while: a command was lost, or the scope took another
 * value than the one sent. Everything is sent again with the next apply() */
#define say_again mt_say_again
void say_again(void)
{
    g_is.s[0] = g_is.s[1] = -1;
    g_is.ac = -1;
    g_is.full[0] = g_is.full[1] = -1;
    g_is.tb = 0;
}

#define want_as_is mt_want_as_is
void want_as_is(void)
{
    int s[2] = { g_want.s[0], g_want.s[1] };
    g_want = g_is;
    for (int c = 0; c < 2; c++) if (g_want.s[c] < 0) g_want.s[c] = s[c] < 0 ? 8 : s[c];     /* (not told yet) */
    g_want.settle = 0;
    g_want.full[0] = g_want.full[1] = 0;
}

static int foreign(double pp, double volts, double vpp) { return pp > 12 && volts > 0.03 * vpp; }      /* (an open probe picks up a little) */
void mt_no_signal(double pp, double volts, double vpp)
{
    int was = V.other;
    V.other = foreign(pp, volts, vpp);
    if (V.other != was) g_dirty = 2;
    if (V.other) say(2, "CH1 has another signal. Only Gen Out and the resistor belong there");
    else say(2, "No signal on CH1: Gen Out goes to CH1 and to the resistor");
}

static int cpl(int ac) { return setf(":CHANnel1:COUPling %s", ac ? "AC" : "DC") | setf(":CHANnel2:COUPling %s", ac ? "AC" : "DC"); }

/* sends what differs. The tap leaves out records with an old V/div or time
 * base itself; a change of the generator it cannot see, so after each one
 * the captures in progress are let go by (frame()) */
#define apply mt_apply
void apply(void)
{
    acq_t *i = &g_is, *w = &g_want;
    int n = 0;
    for (int c = 0; c < 2; c++) if (i->s[c] != w->s[c]) { setf(":CHANnel%d:SCALe %g", c + 1, MC_VD[w->s[c]] * V.probe[c]); n++; }
    /* relays and the generator. (A record is all from after its start: the
     * FPGA fills the part before the trigger first. The time base alone
     * needs nothing more) */
    int settle = n || i->gen != w->gen || i->f != w->f || i->vpp != w->vpp || i->off != w->off || i->dc_gen != w->dc_gen ? 60000 : 5000;
    if (i->ac != w->ac) { cpl(w->ac); n++; settle = 200000; }
    for (int c = 0; c < 2; c++) if (i->full[c] != w->full[c]) {
        setf(":CHANnel%d:BWLimit %s", c + 1, w->full[c] ? "OFF" : "ON");
        n++;
        if (settle < 60000) settle = 60000;
    }
    if (i->tb != w->tb) {
        char b[32];
        setf(":TIMebase:SCALe %g", w->tb);
        g_fs = ask(":ACQuire:SRATe?", b, sizeof b) ? 0 : atof(b);
        n++;
    }
    for (int c = 0; c < 2; c++) if (i->lvl[c] != w->lvl[c]) {
        levels_save();
        setf(":TRIGger:EDGe:SOURce CHANnel%d", c + 1);
        setf(":TRIGger:EDGe:LEVel %g", w->lvl[c] / MC_CODES * MC_VD[w->s[c]] * V.probe[c]);
        if (c) setf(":TRIGger:EDGe:SOURce CHANnel1");
        n++;
    }
    if (w->gen) {
        if (i->dc_gen != w->dc_gen || i->gen != w->gen) { setf(":DDS:TYPE %s", w->dc_gen ? "DC" : "SINE"); n++; }
        if (!w->dc_gen && (i->f != w->f || i->dc_gen != w->dc_gen)) { setf(":DDS:FREQ %.9g", w->f); n++; }
        if (!w->dc_gen && (i->vpp != w->vpp || i->dc_gen != w->dc_gen)) { setf(":DDS:AMP %g", w->vpp); n++; }
        if (i->off != w->off || i->gen != w->gen || i->dc_gen != w->dc_gen) { setf(":DDS:OFFSet %g", w->off); n++; }
        if (i->gen != w->gen) setf(":DDS:SWITch ON");
    }
    if (settle < w->settle && i->f != w->f) settle = w->settle;
    *i = *w;
    if (!n) return;
    DBG("settings: %d sent, %g s/div, steps %d %d, levels %d %d\n", n, w->tb, w->s[0], w->s[1], w->lvl[0], w->lvl[1]);
    g_gate = 2;
    g_gate_us = now_us() + settle;
}

static int frame_copy(const spec_frame_t *f)
{
    uint32_t q = f->seq;
    __sync_synchronize();
    if (q & 1) return 0;
    memcpy(&g_fr, f, offsetof(spec_frame_t, x));
    for (int c = 0; c < 2; c++) {
        int n = g_fr.n[c] < 0 ? 0 : g_fr.n[c] > SPEC_MAXPTS ? SPEC_MAXPTS : g_fr.n[c];
        g_fr.n[c] = n;
        memcpy(g_fr.x[c], f->x[c], (size_t)n * 2);
    }
    __sync_synchronize();
    return f->seq == q;
}

/* g_fr was captured with the settings phoenix has been told last */
static int frame_fits(void)
{
    if (g_fr.n[0] <= 64 || g_fr.n[1] <= 64 || (g_fr.armed_us ? g_fr.armed_us : g_fr.t_us) <= g_gate_us) return 0;
    if (g_fr.armed_us) g_gate = 0;
    if (g_gate == 2) { g_gate = 1; g_gate_arms = g_fr.arms; return 0; }
    if (g_gate == 1) { if (g_fr.arms - g_gate_arms < 2) return 0; g_gate = 0; }
    if (g_fr.tb_ps > 0 && fabs(g_fr.tb_ps * 1e-12 / g_is.tb - 1) > 0.01) return 0;
    for (int c = 0; c < 2; c++) if (g_fr.vdiv[c] > 0 && fabs(g_fr.vdiv[c] * 1e-6 / MC_VD[g_is.s[c]] - 1) > 0.01) return 0;
    return 1;
}

/* the next record that belongs to the settings. 1 yes, 0 none in time or
 * interrupted (a setting, a key, the end) */
#define frame mt_frame
int frame(int ms)
{
    int64_t end = now_us() + (int64_t)ms * 1000;
    for (;;) {
        if (pump(0) || g_restart) return 0;
        /* (phoenix draws the plot twice a capture, the second time without
         * samples: every one in the ring is looked at, not only the newest) */
        uint32_t w = g_shm->frame_w;
        if (w - g_frame_r > SPEC_FRAMES - 1) g_frame_r = w - (SPEC_FRAMES - 1);
        while (w != g_frame_r) {
            const spec_frame_t *f = &g_shm->fr[g_frame_r++ % SPEC_FRAMES];
            if (frame_copy(f) && frame_fits()) return 1;
            DBG("record left out: n %d %d gate %d arms %u tb %lld vdiv %lld %lld t %lld\n", g_fr.n[0], g_fr.n[1], g_gate, g_fr.arms,
                (long long)g_fr.tb_ps, (long long)g_fr.vdiv[0], (long long)g_fr.vdiv[1], (long long)((g_fr.armed_us ? g_fr.armed_us : g_fr.t_us) - g_gate_us));
        }
        if (now_us() > end) return 0;
        if (pump(8)) return 0;
    }
}

/* samples a second, and how many of them phoenix has filled */
#define frame_rate mt_frame_rate
double frame_rate(int *n)
{
    int m = 0;
    for (int c = 0; c < 2; c++) {
        int k = g_fr.n[c], lim = (int)ceil(g_fr.start[c] + g_fr.span[c]);
        if (lim >= 64) while (k > lim && !g_fr.x[c][k - 1]) k--;
        if (!c || k < m) m = k;
    }
    *n = m;
    double divs = g_fr.x1[0] > g_fr.x0[0] ? (g_fr.x1[0] - g_fr.x0[0] + 1) / 50.0 : 15.4;
    double fs = g_fr.span[0] > 0 ? g_fr.span[0] / (divs * g_is.tb) : 0;
    if (g_fs > 0 && fs > 0 && fabs(fs / g_fs - 1) < 0.05) fs = g_fs;
    return fs;
}

/* the V/div step for a channel whose largest sample is pk codes from the
 * middle at step s; the same one while it fits */
#define fit mt_fit
int fit(int pk, int s, int top)
{
    if (pk >= 126) return s + 3 < top ? s + 3 : top;         /* off the screen: far up, then straight down to the right one */
    if (pk >= 120) return s + (s < top);
    if (pk > 108) return s < top ? s + 1 : s;
    double v = pk * MC_VD[s];
    int b = s;
    while (b > 0 && v <= 96 * MC_VD[b - 1]) b--;
    return b;
}

#define ratio mt_ratio
int ratio(int fi, int recs, int range, int raw, ratio_t *o)
{
    cpx sum = 0, s1 = 0, s2 = 0, rr[64];
    mc_cal_t plain = { .match = 0 };                          /* the channels as they are */
    const mc_cal_t *cal = raw ? &plain : &C;
    memset(o, 0, sizeof *o);
    apply();
    if (recs > 64) recs = 64;
    for (int k = 0, tries = 0; k < recs; ) {
        if (!frame(3000)) return LS_START;
        int n;
        double fs = frame_rate(&n);
        mc_sine_t a[2];
        if (fs <= 0) return LS_START;
        double w = 2 * M_PI * mc_freq(&C, fi) / fs;
        DBG("record: n %d fs %g (%g) steps %d %d\n", n, fs, g_fs, g_is.s[0], g_is.s[1]);
        if (mc_sine(g_fr.x[0], n, w, &a[0]) || mc_sine(g_fr.x[1], n, w, &a[1])) {
            if (++tries > 8) return LS_START;
            continue;
        }
        int moved = 0, over = 0;
        DBG("  CH1 %.3f resid %.3f  CH2 %.3f resid %.3f  %d..%d %d..%d\n", cabs(a[0].a), a[0].resid, cabs(a[1].a), a[1].resid, a[0].lo, a[0].hi, a[1].lo, a[1].hi);
        for (int c = 0; c < 2; c++) {
            int pk = abs(a[c].lo) > abs(a[c].hi) ? abs(a[c].lo) : abs(a[c].hi), s = g_is.s[c];
            if (range) { int b = fit(pk, s, MC_MS - 1); if (b != s) { g_want.s[c] = b; moved = 1; } }
            if (pk >= 126) over = 1;
        }
        if (moved && ++tries <= 12) {                        /* again, from the start */
            apply();
            sum = s1 = s2 = 0; k = 0;
            continue;
        }
        if (over) return LS_OVER;
        /* a sine of this frequency on CH1, or there is nothing to measure */
        if (cabs(a[0].a) < 4 || cabs(a[0].a) * MC_VD[g_is.s[0]] / MC_CODES * V.probe[0] < g_is.vpp * 0.02 || a[0].resid > cabs(a[0].a)) {
            o->pp = a[0].hi - a[0].lo;
            o->vp = o->pp * MC_VD[g_is.s[0]] / MC_CODES * V.probe[0];
            return LS_NOSIGNAL;
        }
        double wild = a[1].resid * MC_VD[g_is.s[1]] * V.probe[1] / (cabs(a[0].a) * MC_VD[g_is.s[0]] * V.probe[0]);
        if (wild > o->wild) o->wild = wild;
        rr[k] = mc_ratio(cal, a[0].a, a[1].a, g_is.s[0], g_is.s[1], fi);
        /* (each record starts at another phase: only the ratio can be averaged) */
        sum += rr[k]; s1 += cabs(a[0].a); s2 += cabs(a[1].a);
        k++;
    }
    o->r = sum / recs; o->a1 = s1 / recs; o->a2 = s2 / recs; o->n = recs;
    double e = 0;
    for (int k = 0; k < recs; k++) e += creal((rr[k] - o->r) * conj(rr[k] - o->r));
    o->noise = recs > 1 ? sqrt(e / (recs - 1) / recs) : 0.5 / MC_CODES * MC_VD[g_is.s[1]] / MC_VD[g_is.s[0]] / fmax(creal(o->a1) / MC_CODES, 0.1) * 0.05;
    return LS_OK;
}

int mt_gone(void) { return g_restart || g_term || g_quit; }

/* 6 to 15 periods on the screen. From 1 MHz on 500 ns/div: at faster ones
 * the samples get few, and then phoenix makes them up */
double mt_tb(double f)
{
    double want = 0.39 / f, d = 1e-9;
    while (d * 10 <= want) d *= 10;
    double t = want <= d ? d : want <= 2 * d ? 2 * d : want <= 5 * d ? 5 * d : 10 * d;
    return t < 500e-9 ? 500e-9 : t;
}

/* (changing it takes phoenix about a second: who can, keeps it) */
int mt_tb_fits(double t, double f)
{
    double n = 16 * f * t;
    return t >= 500e-9 && n >= 5 && (n <= 160 || t <= 500e-9);
}

int mt_step(double volts, int ch)
{
    int b = 0;
    while (b < MC_MS - 1 && fabs(volts) / V.probe[ch] * MC_CODES > 85 * MC_VD[b]) b++;
    return b;
}

/* =================================================== the LCR meter */
static void lcr_setup(void)
{
    want_as_is();
    g_want.tb = TB[S.freq];
    g_want.f = MC_F[S.freq];
    g_want.vpp = MT_LEVEL[S.level];
    g_want.off = 0;
    g_want.dc_gen = 0;
    g_want.gen = 1;
    g_want.lvl[0] = g_want.lvl[1] = 0;
    g_want.ac = 1;                                           /* an offset of the generator would push small sines off the screen */
}

#define last_write mt_last_write

static void lcr_read(void)
{
    ratio_t q;
    int fi = S.freq, ri = S.ri, place = S.place;
    lcr_setup();
    /* a start near the truth: CH1 sees nearly all of the generator's voltage */
    int st = ratio(fi, MT_RECS[S.speed], 1, 0, &q);
    if (g_restart || g_term || g_quit || V.hold) return;
    lcr_view_t *l = &V.l;
    static int quiet;
    if (st == LS_START) {                                    /* no record; now and then that happens after a change */
        if (++quiet >= 2) { l->st = LS_START; say(3, "No samples from the scope"); say_again(); }
        return;
    }
    quiet = 0;
    g_dirty = g_dirty ? g_dirty : 1;
    if (st == LS_NOSIGNAL) { l->st = st; mt_no_signal(q.pp, q.vp, g_is.vpp); last_write(0); return; }
    if (st == LS_OVER) { l->st = st; say(2, "Too much signal on a channel: lower Level"); last_write(0); return; }
    cpx z = mc_z(&C, q.r, place, ri, fi, V.probe[1], 0);
    double w1 = creal(q.a1) * MC_VD[g_is.s[0]] / MC_CODES * V.probe[0] / sqrt(2), v1 = w1, v2 = w1 * cabs(q.r);
    double vr = v1 * cabs(1 - q.r);
    l->vx = place == MC_GND ? v2 : vr;
    l->ix = l->vx / fmax(cabs(z), 1e-6);
    l->f = MC_F[fi];
    l->unc = mc_unc(&C, q.r, q.noise, place, ri, fi, g_is.s[0], g_is.s[1], V.probe[1], &l->loss);
    mc_part(z, l->f, S.fn, S.circuit, l->st == LS_OK ? l->p.fn : 0, &l->p);
    /* Nothing between the leads: what is left is the error of the open value;
     * a short: that of the leads. Both may come out below 0, which in between
     * is wrong wiring */
    int below0 = mc_impossible(z, l->unc);
    l->st = cabs(z) > 20 * C.r[ri] && (below0 || l->unc > 0.5) ? LS_NOPART : cabs(z) < C.r[ri] / 20 && (below0 || l->unc > 0.8) ? LS_SMALL : below0 ? LS_WIRING : LS_OK;
    l->uv = mc_shown_unc(&l->p, l->unc);
    /* another frequency is sooner set than another resistor soldered in */
    int bf = l->st == LS_OK && l->uv > 0.03 ? mc_best_f(&C, &l->p, place, ri, fi, w1 * sqrt(2), V.probe[1]) : fi;
    int b = l->st == LS_OK && l->uv > 0.03 && bf == fi ? mc_best_r(&C, &l->p, place, ri, fi, w1 * sqrt(2), V.probe[1]) : ri;
    l->best = b != ri ? b : -1;
    char t[24];
    if (l->st == LS_NOPART) say(0, "No part between the leads, or far more than %s can measure", (mt_ohm(C.r[ri], t, sizeof t), t));
    else if (q.wild > MT_WILD) say(2, "CH2 has more than this sine: another signal, or a diode or the like (Part Tester)");
    else if (l->st == LS_WIRING) say(2, "Check the wiring: CH1 and CH2 are swapped, or get another signal");
    /* the signal is good, only what is leads and what is part is not known */
    else if (l->st == LS_SMALL && !C.ok_s[place][ri] && l->loss < 0.3) say(2, "As small as the leads: do Calibrate > Short (page 3), then measure again");
    else if (l->st == LS_SMALL && ri) say(2, "Far less than %s can measure: use a smaller resistor (and set Resistor)", (mt_ohm(C.r[ri], t, sizeof t), t));
    else if (l->st == LS_SMALL) say(0, "A short: less than the meter can tell");
    else if (bf != fi) say(2, "For a closer reading set Frequency to %s", (mt_hz(MC_F[bf], t, sizeof t), t));
    else if (!C.match && (CAL[0].match || CAL[1].match)) say(2, "Not calibrated with Probes %dX: Calibrate on page 3", V.probe[1]);
    else if (!C.match) say(2, "Not calibrated: Calibrate on page 3 finds how CH1 and CH2 differ");
    else if (l->best >= 0) say(2, "For a closer reading use the %s resistor (and set Resistor)", (mt_ohm(MC_R0[l->best], t, sizeof t), t));
    else if (place == MC_TOP && mc_open_gnd(&C, ri) < 0) say(2, "Do Open once with Part To GND: it measures CH2's input and cable");
    else if (!C.ok_o[place][ri] || !C.ok_s[place][ri]) say(0, "Calibrate > Open and Short take the leads out of the reading");
    else say(1, "Calibrated: channels, leads%s", C.rok[ri] ? ", resistor" : "");
    last_write(0);
}

/* =================================================== the voltmeter */
static double g_acc[2][6]; static int g_nacc;                /* sums of the records of one reading */
static double g_count[2];                                   /* each channel's frequency, by the FPGA's counter (volt_count) */
static uint8_t g_guess[2];                                   /* that is look_fast()'s, the counter has not answered yet */
static int g_codes[2];                                       /* and its height in the last record */

static void volt_setup(void)
{
    int gen = g_is.gen;
    want_as_is();
    g_want.tb = TB_VOLT;
    g_want.ac = 0;
    g_want.gen = gen;                                        /* the generator stays as it is */
    /* The 20 MHz limit keeps the noise out of small voltages. It is a slope
     * and no wall: a third less at 20 MHz, four fifths at 100. So only where
     * noise is all there is, or most of it: a wave of a division and more
     * has no need of it, whatever its frequency */
    for (int c = 0; c < 2; c++) g_want.full[c] = S.vfn[c] != VF_OFF && g_codes[c] >= (g_is.s[c] < 3 ? 25 : 10);
}

/* the generator as the user had it: the voltmeter and the calibration's
 * pages leave it alone */
static void gen_back(void)
{
    for (int i = GEN0; i < GEN1; i++) {
        if (!g_touched[i]) continue;
        if (!dds_off(SAVED[i], g_saved[i])) setf("%s %s", SAVED[i], g_saved[i]);
        g_touched[i] = 0;
    }
    g_is.gen = g_is.dc_gen = 0;
    g_is.f = g_is.vpp = 0; g_is.off = 1e9;
    g_gate = 2;
    g_gate_us = now_us() + 60000;
}

/* The FPGA counts each channel's crossings of its own trigger level for a
 * second: right at any frequency, but in whole hertz. The record has the
 * digits of a slow one; that it is not a fast one's shadow the counter knows */
static void volt_count(void)
{
    static int64_t at;
    int64_t t = now_us();
    if (t - at < 900000) return;
    at = t;
    for (int c = 0; c < 2; c++) {
        char q[40], b[32];
        if (S.vfn[c] == VF_OFF) continue;
        snprintf(q, sizeof q, ":MEASure:CHANnel%d:FREQ?", c + 1);
        double f = ask(q, b, sizeof b) ? 0 : atof(b);
        /* (phoenix has no answer now and then: twice is no other signal) */
        static int none[2];
        if (f > 0.5 && f < 1e9) { g_count[c] = f; none[c] = g_guess[c] = 0; }
        else if (++none[c] > 2 || g_codes[c] < 12) g_count[c] = 0;
    }
}

static double volt_hz(int c, const mc_volt_t *m, int n, double fs)
{
    static mx_t x;
    int h = m->hi - m->lo, mid = (m->hi + m->lo) / 2;
    if (h < (g_is.s[c] < 3 ? 16 : 12)) return 0;             /* (noise) */
    /* a wave that does not go through the level is not counted: 0 to 5 V */
    if (h >= 25 && abs(g_is.lvl[c] - mid) > h / 4) { g_want.lvl[c] = mid; return 0; }
    mx_scan(g_fr.x[c], n, (m->hi + m->lo) * 128, &x);
    double f = x.period > 0 && x.steady ? fs / x.period : 0;
    return f > 0 && x.period >= 5 && fabs(f - g_count[c]) < 1.6 + 0.01 * f ? f : g_guess[c] ? 0 : g_count[c];
}

/* A record of 10 ms/div has 25000 samples a second: a wave of a multiple of
 * that (100 kHz, 1 MHz: what generators give) looks like a DC voltage, and
 * which one is chance. Others are sampled all over, and mean and rms are
 * right. The slowest time base at which neither the wave nor its double (the
 * rms') stands still */
static double tb_for(int c)
{
    static const double T[] = { TB_VOLT, 5e-3, 2e-3, 1e-3, 5e-4, 2e-4, 1e-4, 5e-5, 2e-5, 1e-5, 5e-6, 2e-6 };
    double f = g_count[c];
    for (unsigned i = 0; i < sizeof T / sizeof *T && f > 5000; i++) {
        double fs = 250 / T[i], w = 15.4 * T[i], a = fabs(f - fs * floor(f / fs + 0.5)), b = fabs(2 * f - fs * floor(2 * f / fs + 0.5));
        if (a * w > 5 && b * w > 5) return T[i];
    }
    return f > 5000 ? T[11] : TB_VOLT;
}

/* A look at 10 us/div: 25 million samples a second, and records that come
 * quickly. It finds the V/div of a DC voltage, and fast waves that look like
 * one at 10 ms/div: the channel's level then goes through the wave, so that
 * it is counted, and its frequency is known. slow: the record at 10 ms/div */
#define TB_FAST 1e-5
static void look_fast(const mc_volt_t slow[2], const int use[2])
{
    double tb = g_want.tb;
    for (int k = 0; k < 6; k++) {
        int n, moved = 0;
        g_want.tb = TB_FAST;
        apply();
        if (!frame(3000)) break;
        double fs = frame_rate(&n);
        for (int c = 0; c < 2; c++) {
            static mx_t x;
            mc_volt_t m;
            mc_volt(g_fr.x[c], n, &m);
            int h = m.hi - m.lo, was = slow[c].hi - slow[c].lo, pk = abs(m.lo) > abs(m.hi) ? abs(m.lo) : abs(m.hi), s = g_is.s[c];
            int dc = was < 25 && slow[c].hi < 126 && slow[c].lo > -126;
            if (use[c] && !S.range) {
                int b = fit(pk, s, MC_NS - 1);               /* (a slow wave is only passing by here: not down) */
                if (b > s || (b < s && dc)) { g_want.s[c] = b; moved = 1; }
            }
            if (h < 8 || (dc && h < was + 5) || pk >= 126) continue;
            mx_scan(g_fr.x[c], n, (m.hi + m.lo) * 128, &x);
            if (x.period <= 0) continue;
            DBG("CH%d: a fast wave, %d codes, %.0f Hz\n", c + 1, h, fs / x.period);
            g_want.lvl[c] = (m.hi + m.lo) / 2;
            /* (a wave above half the rate looks slower here, never faster:
             * what the counter said before stays until it counts again) */
            if (g_count[c] < fs / x.period) { g_count[c] = fs / x.period; g_guess[c] = 1; }
        }
        if (!moved) break;
    }
    g_want.tb = tb;
}

static void volt_read(void)
{
    static int turn;
    static double seen[2];                                   /* volts, after the last quick look */
    static int64_t seen_us;
    static int looked;
    volt_setup();
    if (g_is.s[0] < 0 && g_is.s[1] < 0 && !S.range) {        /* just opened: the V/div first, with quick records */
        static const mc_volt_t none[2];
        const int both[2] = { 1, 1 };
        look_fast(none, both);
        if (g_restart || g_term || g_quit) return;
        seen_us = now_us();
        looked = 1;
    }
    /* one time base for both, or in turns */
    double tb[2] = { tb_for(0), tb_for(1) };
    for (int c = 0; c < 2; c++) if (S.vfn[c] == VF_OFF) tb[c] = tb[!c];
    if (tb[0] == tb[1]) turn = 0;
    g_want.tb = tb[turn];
    int use[2] = { tb[0] == tb[turn], tb[1] == tb[turn] };
    if (g_want.tb != g_is.tb || memcmp(g_want.full, g_is.full, sizeof g_is.full)) g_nacc = 0;
    apply();
    if (g_restart) g_nacc = 0;
    if (!frame(3000)) {
        static int quiet;
        if (g_restart || g_term || g_quit) { g_nacc = 0; quiet = 0; return; }
        if (++quiet >= 2) { say(3, "No samples from the scope"); say_again(); }
        return;
    }
    mc_volt_t m[2];
    int n, moved = 0;
    double fs = frame_rate(&n);
    for (int c = 0; c < 2; c++) {
        mc_volt(g_fr.x[c], n, &m[c]);
        int pk = abs(m[c].lo) > abs(m[c].hi) ? abs(m[c].lo) : abs(m[c].hi);
        if (!use[c]) continue;
        g_codes[c] = m[c].hi - m[c].lo;
        V.v[c].st = pk >= 126 ? LS_OVER : LS_OK;
        if (S.range) continue;
        int b = fit(pk, g_is.s[c], MC_NS - 1);
        if (b != g_is.s[c]) { g_want.s[c] = b; moved = 1; }
    }
    /* a DC voltage, and another one than before: is it one? And another V/div
     * is found sooner with quick records */
    int ask_it = 0, slow_tb = g_is.tb == TB_VOLT;
    for (int c = 0; c < 2; c++) {
        double v = m[c].mean * MC_VD[g_is.s[c]];
        if (S.vfn[c] == VF_OFF || !slow_tb) continue;
        if (looked) seen[c] = v;
        if (V.v[c].st == LS_OVER && !S.range) ask_it = 2;
        else if (m[c].hi - m[c].lo < 25 && fabs(v - seen[c]) > 3 * MC_VD[g_is.s[c]] + 0.02 * fabs(v)) ask_it |= 1;
    }
    if (slow_tb) looked = 0;
    if (ask_it && (moved || now_us() - seen_us > 1500000)) {
        look_fast(m, use);
        seen_us = now_us();
        looked = moved = 1;
    }
    if (moved) { apply(); g_nacc = 0; return; }
    for (int c = 0; c < 2; c++) if (use[c]) V.v[c].hz = volt_hz(c, &m[c], n, fs);
    if (memcmp(g_is.lvl, g_want.lvl, sizeof g_is.lvl)) { apply(); g_nacc = 0; return; }
    if (!g_nacc) memset(g_acc, 0, sizeof g_acc);
    for (int c = 0; c < 2; c++) {
        double k = MC_VD[g_is.s[c]] / MC_CODES * V.probe[c] * (CV(c).gok[c] ? CV(c).gain[c][g_is.s[c]] : 1);
        double z = C.zok[c] ? C.zero[c][g_is.s[c]] : 0, nz = C.zok[c] ? C.noise[c][g_is.s[c]] : 0;
        double ac2 = m[c].ac * m[c].ac - nz * nz;
        g_acc[c][0] += (m[c].mean - z) * k;
        g_acc[c][1] += (ac2 > 0.1 ? ac2 : 0) * k * k;        /* (less than a third of a code: the converter's steps) */
        g_acc[c][2] += (m[c].hi - m[c].lo) * k;
    }
    if (++g_nacc < MT_RECS[S.speed]) return;
    n = g_nacc; g_nacc = 0;
    if (V.hold) return;
    if (tb[0] != tb[1]) turn ^= 1;
    for (int c = 0; c < 2; c++) {
        volt_view_t *v = &V.v[c];
        if (!use[c]) continue;
        v->step = g_is.s[c];
        v->dc = g_acc[c][0] / n;
        v->ac = sqrt(g_acc[c][1] / n);
        v->acdc = sqrt(g_acc[c][1] / n + v->dc * v->dc);
        v->vpp = g_acc[c][2] / n;
        v->v = S.vfn[c] == VF_AC ? v->ac : S.vfn[c] == VF_ACDC ? v->acdc : v->dc;
        if (v->st != LS_OK) continue;
        if (!v->n) { v->lo = v->hi = v->v; v->sum = 0; v->mstep = v->step; }
        if (v->step > v->mstep) v->mstep = v->step;
        if (v->v < v->lo) v->lo = v->v;
        if (v->v > v->hi) v->hi = v->v;
        v->sum += v->v; v->n++;
    }
    int cal = 1, off = 0, over = 0;
    for (int c = 0; c < 2; c++) if (S.vfn[c] != VF_OFF) { cal &= C.zok[c] && CV(c).gok[c]; if (V.v[c].st == LS_OVER) over |= 1 << c; } else off++;
    if (over) say(3, S.range ? "%s: too high for this range. Range Auto finds the right one" : "%s: too high. Disconnect it, or use a 10X probe", over == 3 ? "CH1 and CH2" : over == 2 ? "CH2" : "CH1");
    else if (off == 2) say(0, "Both channels are off: CH1 or CH2 turns one on");
    else if (!cal) say(0, "Not calibrated: Hantek's limits, 3 %% and a tenth of a division. Calibrate on page 2");
    else say(1, "Calibrated: zero and gain");
    g_dirty = g_dirty ? g_dirty : 1;
    last_write(0);
    volt_count();
}

/* =========================================================== results */
void last_write(int now)
{
    static int64_t at;
    int64_t t = now_us();
    if (!now && t - at < 300000) return;
    at = t;
    FILE *f = fopen(METER_LAST ".new", "w");
    if (!f) return;
    static const char *const ST[] = { "start", "ok", "no part", "no signal", "overload", "too small", "wiring" };
    fprintf(f, "MODE=%s\nHOLD=%d\n", MT_MODE[S.mode], V.hold);
    if (S.mode == MT_SWEEP) sweep_last(f);
    else if (S.mode == MT_PART) part_last(f);
    else if (S.mode == MT_LCR) {
        const mc_part_t *p = &V.l.p;
        fprintf(f, "STATE=%s\nFREQ=%g\nLEVEL=%g\nRESISTOR=%g\nPLACE=%s\nV1DIV=%g\nV2DIV=%g\n", ST[V.l.st], MC_F[S.freq], MT_LEVEL[S.level],
                C.r[S.ri], S.place ? "top" : "gnd", MC_VD[g_is.s[0]], MC_VD[g_is.s[1]]);
        if (V.l.st == LS_OK) {
            mt_val_t a, b;
            mt_values(p, &a, &b);
            fprintf(f, "SHOWN=%s\nVALUE=%.6g\nC=%.6g\nL=%.6g\nR=%.6g\nRS=%.6g\nXS=%.6g\nZ=%.6g\nDEG=%.4f\nD=%.5f\nQ=%.5g\nVX=%.5g\nIX=%.5g\nUNCERTAINTY=%.4f\nLOSS_LIMIT=%.4f\n",
                    a.name, a.v, p->c, p->l, p->r, p->rs, p->xs, p->az, p->deg, p->d, p->q, V.l.vx, V.l.ix, V.l.uv, V.l.loss);
        }
    } else for (int c = 0; c < 2; c++) {
        const volt_view_t *v = &V.v[c];
        fprintf(f, "CH%d=%s\nCH%d_STATE=%s\nCH%d_DC=%.6g\nCH%d_AC=%.6g\nCH%d_ACDC=%.6g\nCH%d_VPP=%.5g\nCH%d_HZ=%.8g\nCH%d_VDIV=%g\n", c + 1, MT_VF[S.vfn[c]],
                c + 1, ST[v->st], c + 1, v->dc, c + 1, v->ac, c + 1, v->acdc, c + 1, v->vpp, c + 1, v->hz, c + 1, MC_VD[v->step] * V.probe[c]);
    }
    if (fclose(f) || rename(METER_LAST ".new", METER_LAST)) unlink(METER_LAST ".new");
}

/* Writing to the flash or a stick can take seconds, and a job without a
 * heartbeat loses the screen: a child does it. fn's result, -1: none */
#define beside mt_beside
int beside(int (*fn)(void))
{
    pid_t p = fork();
    if (p < 0) return fn();
    if (!p) _exit(fn() ? 1 : 0);
    int st = 0;
    for (pid_t w; (w = waitpid(p, &st, WNOHANG)) != p && (w >= 0 || errno == EINTR); ) {
        struct timespec n = { 0, 20000000 };
        g_shm->alive_us = now_us();
        nanosleep(&n, NULL);
    }
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

static int csv_write(void);
static void csv_save(void)
{
    if (!usb_mounted()) { answer(2, "Save: no USB stick"); return; }
    if (S.mode == MT_LCR ? V.l.st != LS_OK : S.mode == MT_SWEEP ? V.sw.done < 2 : S.mode == MT_PART && !V.pt.c.n) { answer(2, "Save: no reading yet"); return; }
    if (S.mode == MT_SWEEP || S.mode == MT_PART) {           /* a file of its own for each */
        const char *what = S.mode == MT_SWEEP ? "impedance" : "part";
        int i = 1;
        do snprintf(V.file, sizeof V.file, USB_ROOT "/dsomod_%s_%03d.csv", what, i); while (file_exists(V.file) && ++i < 1000);
        if (beside(S.mode == MT_SWEEP ? sweep_csv : part_csv)) answer(3, "Save: the USB stick did not take it");
        else answer(1, "Saved to %s", V.file + sizeof USB_ROOT);
        return;
    }
    if (beside(csv_write)) answer(3, "Save: the USB stick did not take it");
    else answer(1, "Saved to dsomod_meter.csv");
}

static int csv_write(void)
{
    int fresh = !file_exists(METER_CSV);
    FILE *f = fopen(METER_CSV, "a");
    if (!f) return 1;
    if (fresh) fputs("time,kind,settings,name,value,unit,name 2,value 2,unit 2,Rs (ohm),Xs (ohm),estimated error (%)\r\n", f);
    char tm[32];
    time_t t = time(NULL);
    strftime(tm, sizeof tm, "%Y-%m-%d %H:%M:%S", localtime(&t));
    if (S.mode == MT_LCR) {
        mt_val_t a, b;
        mt_values(&V.l.p, &a, &b);
        fprintf(f, "%s,LCR,%g Hz %g Vpp %g ohm,%s,%.6g,%s,%s,%.6g,%s,%.6g,%.6g,%.2f\r\n", tm, MC_F[S.freq], MT_LEVEL[S.level], C.r[S.ri],
                a.name, a.v, !strcmp(a.unit, "\xce\xa9") ? "ohm" : a.unit, S.fn == MF_Z ? "phase" : b.name, b.v,
                !strcmp(b.unit, "\xce\xa9") ? "ohm" : S.fn == MF_Z ? "deg" : b.unit, V.l.p.rs, V.l.p.xs, V.l.uv * 100);
    } else for (int c = 0; c < 2; c++)
        if (S.vfn[c] != VF_OFF)
            fprintf(f, "%s,CH%d,%g V/div,%s,%.6g,V,frequency,%.8g,Hz,,,\r\n", tm, c + 1, MC_VD[V.v[c].step] * V.probe[c], MT_VF[S.vfn[c]], V.v[c].v, V.v[c].hz);
    int bad = fflush(f) || fsync(fileno(f));
    return fclose(f) || bad;
}

/* ======================================================= calibration */
static int cal_write(void) { return mc_cal_save(CAL, METER_CAL); }
static void cal_store(void)
{
    if (beside(cal_write)) { answer(3, "The calibration could not be saved"); return; }
    answer(1, "Calibration saved");
}

static void line(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void line(const char *fmt, ...)
{
    if (V.w.nline >= WZ_LINES) return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(V.w.line[V.w.nline++], sizeof V.w.line[0], fmt, ap);
    va_end(ap);
}

static void wiz_fail(const char *why) { V.w.state = WS_FAIL; V.w.nline = 0; line("%s", why); g_dirty = 2; }

static void progress(int done, int total, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static void progress(int done, int total, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(V.w.now, sizeof V.w.now, fmt, ap);
    va_end(ap);
    V.w.done = done; V.w.total = total;
    g_dirty = g_dirty ? g_dirty : 1;
}

static int wiz_gone(void) { return V.page != PG_WIZ || V.w.state != WS_RUN || g_term || g_quit; }

static mc_cal_t g_new;                   /* measured, not yet taken */

/* phoenix's coefficient for the generator's amplitude (docs/GENCAL.md) */
static double gen_coeff(void)
{
    double a = 1, b;
    if (gencal_read(&a, &b) || !(a > 0.3 && a < 3)) a = 1;
    return a;
}

/* Both channels on the generator: their ratio at each V/div and frequency,
 * and how high CH1 shows each setting of the generator */
#define DITHER 4
static void cal_channels(void)
{
    static cpx q[MC_PAIRS][MC_NF];
    static double amp[MC_MS][MC_NF];
    int have[MC_PAIRS] = { 0 }, done = 0, total = (MC_PAIRS + 1) * MC_NF;
    int p = V.probe[0] > V.probe[1] ? V.probe[0] : V.probe[1];
    double ga = gen_coeff();
    memset(amp, 0, sizeof amp);
    if (V.probe[0] != V.probe[1]) { wiz_fail("CH1 and CH2 need the same Probe setting"); return; }
    for (int s = MC_MS - 1; s >= 0; s--) for (int link = 0; link < 2; link++) {
        int k = link ? MC_MS + MC_MS - 2 - s : s, s1, s2, n;
        if (link && (k < MC_MS || k >= MC_PAIRS)) continue;
        mc_pair(k, &s1, &s2);
        double full = 6.8 * MC_VD[s2] * p, vpp = mc_gen_vpp(full, ga, &n);       /* nearly seven divisions on CH2 */
        if (full > 7 && vpp < 2.5 * MC_VD[s1] * p) { done += MC_NF; continue; }                  /* more than the generator has */
        double sum = 0;
        for (int i = 0; i < MC_NF + (n < 30 && !link ? DITHER - 1 : 0); i++) {
            /* A small sine is only a few of the generator's counts high: it
             * comes out a little off, depending on where between two counts
             * it sits. At 1 kHz it is moved by parts of a count; the mean is
             * right, and what it differs by holds for every frequency */
            int f = i < MC_NF ? i : 2;
            char a[16], b[16];
            mt_vdiv(s2, p, a, sizeof a); mt_hz(MC_F[f], b, sizeof b);
            progress(done < total - 1 ? done++ : done, total, "%s/div, %s", a, b);
            lcr_setup();
            g_want.tb = TB[f]; g_want.f = MC_F[f]; g_want.vpp = vpp;
            g_want.off = i < MC_NF ? 0 : (i - MC_NF + 1.0) / DITHER * MC_GEN_COUNT(ga);
            g_want.s[0] = s1; g_want.s[1] = s2;
            ratio_t r;
            int st = LS_START;
            for (int tries = 0; tries < 3 && st == LS_START && !wiz_gone(); tries++) st = ratio(f, 4, 0, 1, &r);
            /* noise from outside, most of it at the smallest V/div: as many
             * records as it takes to get below 0.03 %, four seconds at most */
            if (st == LS_OK && r.noise > 3e-4) {
                double many = 4 * pow(r.noise / 3e-4, 2);
                ratio_t r2;
                if (ratio(f, many > 48 ? 48 : (int)many + 2, 0, 1, &r2) == LS_OK) r = r2;
            }
            if (wiz_gone()) return;
            if (st == LS_START) { wiz_fail("No samples from the scope"); return; }
            if (st == LS_NOSIGNAL) { wiz_fail(foreign(r.pp, r.vp, g_is.vpp) ? "CH1 has another signal: only Gen Out and the resistor belong there" : "No signal on CH1: is it on Gen Out, is the Probe setting right?"); return; }
            if (st == LS_OVER) { wiz_fail("A channel is overdriven: is the Probe setting right?"); return; }
            if (cabs(r.r - 1) > 0.35) {
                char m[72];
                snprintf(m, sizeof m, "CH2 reads %.0f %% of CH1: are both on Gen Out, with equal probes?", cabs(r.r) * 100);
                wiz_fail(m);
                return;
            }
            double h = creal(r.a1) * MC_VD[s1] / n;
            if (i < MC_NF) q[k][f] = r.r;
            if (i < MC_NF && !link) amp[s][f] = h;
            if (f == 2) sum += h;
        }
        if (n < 30 && !link) {
            double fix = sum / DITHER / amp[s][2];
            DBG("step %d: %d counts, the mean is %.4f of the first\n", s, n, fix);
            for (int f = 0; f < MC_NF; f++) amp[s][f] *= fix;
        }
        have[k] = 1;
    }
    /* With 10X probes the generator is too small for the highest steps. How
     * they differ from the highest one it reached is the scope's doing, not
     * the probe's: known when the channels were compared with 1X, too */
    const mc_cal_t *one = &CAL[0];
    int known = p > 1 && one->match == 2, top = MC_MS - 1;
    while (top > 0 && !have[top]) top--;
    for (int k = top + 1; k < MC_MS; k++) for (int f = 0; f < MC_NF; f++) {
        q[k][f] = q[top][f]; amp[k][f] = amp[top][f];
        if (!known) continue;
        q[k][f] *= one->m[1][k][f] / one->m[0][k][f] * one->m[0][top][f] / one->m[1][top][f];
        amp[k][f] *= cabs(one->m[0][k][f] / one->m[0][top][f]);
    }
    for (int k = MC_MS; k < MC_PAIRS; k++) if (!have[k]) {
        int s1, s2;
        mc_pair(k, &s1, &s2);
        for (int f = 0; f < MC_NF; f++) q[k][f] = q[s2][f];
    }
    g_new = C;
    mc_match(&g_new, q, amp);
    /* the leads were measured with the old numbers */
    memset(g_new.ok_o, 0, sizeof g_new.ok_o);
    memset(g_new.ok_s, 0, sizeof g_new.ok_s);
    V.w.nline = 0;
    line("V/div\tCH2 shows\tCH2 comes");
    for (int s = 0; s < MC_MS; s++) {
        double g, d;
        char a[16], b[16];
        mc_diff(&g_new, s, &g, &d);
        mt_vdiv(s, p, a, sizeof a);
        if (s <= top || known) line("%s\t%+.2f %%\t%.0f ps %s", a, (g - 1) * 100, fabs(d * 1e12), d < 0 ? "earlier" : "later");
        else { mt_vdiv(top, p, b, sizeof b); line("%s\ttaken as %s\tGen Out is too small for it", a, b); }
    }
    V.w.state = WS_DONE;
    g_dirty = 2;
}

static void cal_leads(int shorted)
{
    int p = S.place, ri = S.ri;
    cpx v[MC_NF];
    double err[MC_NF], rr = C.r[ri];
    for (int f = 0; f < MC_NF; f++) {
        char b[16];
        mt_hz(MC_F[f], b, sizeof b);
        progress(f, MC_NF, "%s", b);
        lcr_setup();
        g_want.tb = TB[f]; g_want.f = MC_F[f];
        ratio_t r;
        int st = LS_START;
        for (int tries = 0; tries < 3 && st == LS_START && !wiz_gone(); tries++) st = ratio(f, 16, 1, 0, &r);
        if (wiz_gone()) return;
        if (st != LS_OK) { wiz_fail(st == LS_NOSIGNAL ? foreign(r.pp, r.vp, g_is.vpp) ? "CH1 has another signal: only Gen Out and the resistor belong there" : "No signal on CH1: check the wiring" : st == LS_OVER ? "Too much signal: lower Level" : "No samples from the scope"); return; }
        cpx z = mc_z(&C, r.r, p, ri, f, V.probe[1], 1);
        double w = 2 * M_PI * MC_F[f];
        if (shorted ? cabs(z) > 0.2 * rr && cabs(z) > 20 : cabs(z) < 5 * rr && cabs(1 / z) > 2e-6 + w * 1e-9) {
            wiz_fail(shorted ? "That is no short: connect the two leads to each other" : "There is a part between the leads: take it out");
            return;
        }
        v[f] = shorted ? z : 1 / z;
        /* the share of r that can be noise. Where both channels see nearly
         * the same (open to ground, shorted at CH1), what stays of their
         * difference counts too: 100 kohm tells no short from 100 ohm */
        double e = r.noise + (shorted == (p == MC_TOP) ? 1e-3 : 1e-5);
        err[f] = shorted ? e * rr : e / rr;
        /* CH2's input and cable are between the leads too: never below 0 */
        if (!shorted && p == MC_GND && cimag(v[f]) < -w * 8e-12 - 3 * err[f] - (C.match ? 0 : 0.05 / rr)) {
            wiz_fail("CH1 and CH2 are swapped: CH1 goes to Gen Out, CH2 to the part");
            return;
        }
        DBG("leads %s: %g %+gj, error %g\n", b, creal(v[f]), cimag(v[f]), err[f]);
    }
    mc_leads(v, err);
    /* a small resistor does not see the 1 Mohm of CH2's input. A large one
     * beside which it is later counted (part at CH1) does */
    if (!shorted && p == MC_GND) for (int f = 0; f < MC_NF; f++) if (creal(v[f]) <= 0) v[f] += 1 / (V.probe[1] >= 10 ? 1e7 : 1e6);
    g_new = C;
    V.w.nline = 0;
    line(shorted ? "Frequency\tResistance\tInductance" : "Frequency\tCapacitance\tLeakage");
    int some = 0;
    for (int f = 0; f < MC_NF; f++) some |= cabs(v[f]) > 0;
    for (int f = 0; f < MC_NF; f++) {
        char b[16], n1[16], n2[16], p1[4], p2[4];
        double re = creal(v[f]), x = cimag(v[f]) / (2 * M_PI * MC_F[f]);
        mt_hz(MC_F[f], b, sizeof b);
        if (shorted) {
            g_new.zs[p][ri][f] = v[f];
            mc_fmt(re, 3, -3, 3, n1, p1);
            mc_fmt(x, 3, -9, 0, n2, p2);
            line("%s\t%s %s\xce\xa9\t%s %sH", b, n1, p1, n2, p2);
        } else {
            g_new.yo[p][ri][f] = v[f];
            mc_fmt(x, 3, -12, -3, n1, p1);
            if (re > 0) { mc_fmt(1 / re, 3, 0, 6, n2, p2); line("%s\t%s %sF\t%s %s\xce\xa9", b, n1, p1, n2, p2); }
            else line("%s\t%s %sF\tnone", b, n1, p1);
        }
    }
    char t[24];
    if (shorted) g_new.ok_s[p][ri] = 1;
    else { g_new.ok_o[p][ri] = 1; g_new.ok_s[p][ri] = 0; }   /* the short is measured against the open one: again */
    line("%s", "");
    if (!some) line("Less than this resistor can tell: taken as none");
    line("For the %s resistor, part %s", (mt_ohm(MC_R0[ri], t, sizeof t), t), p ? "at CH1" : "to ground");
    V.w.state = WS_DONE;
    g_dirty = 2;
}

/* all V/div steps with the inputs at 0 V */
static void cal_zero(void)
{
    g_new = C;
    V.w.nline = 0;
    line("V/div\tCH1\tCH2");
    for (int s = 0; s < MC_NS; s++) {
        char a[16];
        mt_vdiv(s, 1, a, sizeof a);
        progress(s, MC_NS, "%s/div", a);
        volt_setup();
        g_want.s[0] = g_want.s[1] = s;
        apply();
        double z[2] = { 0, 0 }, v[2] = { 0, 0 };
        for (int k = 0; k < 4; k++) {
            int ok = frame(3000) || frame(3000), n;
            if (wiz_gone()) return;
            if (!ok) { wiz_fail("No samples from the scope"); return; }
            frame_rate(&n);
            for (int c = 0; c < 2; c++) { mc_volt_t m; mc_volt(g_fr.x[c], n, &m); z[c] += m.mean / 4; v[c] += m.ac * m.ac / 4; }
        }
        for (int c = 0; c < 2; c++) {
            if (fabs(z[c]) > 60 || v[c] > 400) {
                char m[72];
                snprintf(m, sizeof m, "CH%d is not at 0 V: its tip goes to its own ground clip", c + 1);
                wiz_fail(m);
                return;
            }
            g_new.zero[c][s] = z[c];
            g_new.noise[c][s] = sqrt(v[c]);
        }
        double k = MC_VD[s] / MC_CODES;
        if (s < WZ_LINES - 2 || s == MC_NS - 1) line("%s\t%+.3g mV\t%+.3g mV", a, z[0] * k * 1e3, z[1] * k * 1e3);
    }
    g_new.zok[0] = g_new.zok[1] = 1;
    V.w.state = WS_DONE;
    g_dirty = 2;
}

/* a known voltage on one channel: its factor at each step the voltage fits;
 * the others as the nearest one, with what the channel comparison knows */
static double g_gain_off;                /* what the generator is set to */
static int gain_measure(int c, double *v, int s, int recs)   /* volts without a factor, at step s */
{
    volt_setup();
    if (V.has_gen) { g_want.gen = 1; g_want.dc_gen = 1; g_want.off = g_gain_off; }     /* (for as long as the question is open) */
    g_want.s[c] = s;
    apply();
    double sum = 0;
    for (int k = 0; k < recs; k++) {
        int n;
        if (!frame(3000) && !frame(3000)) return -1;
        frame_rate(&n);
        mc_volt_t m;
        mc_volt(g_fr.x[c], n, &m);
        if (m.lo <= -126 || m.hi >= 126) return 1;
        sum += m.mean;
    }
    *v = (sum / recs - (C.zok[c] ? C.zero[c][s] : 0)) * MC_VD[s] / MC_CODES * V.probe[c];
    return 0;
}

/* the factor at step s. The converter is not quite straight: one voltage
 * would put its error there into the factor. With the generator the line
 * through seven is taken; the multimeter's number says how long a volt of
 * the generator is. 0 ok, 1 does not fit the screen, -1 no samples */
static int gain_at(int c, int s, double ref, double *shown, double *k)
{
    int e = gain_measure(c, shown, s, 8);
    if (e) return e;
    *k = ref / *shown;
    if (!V.has_gen) return 0;
    double zero = 0, sv = 0, sx = 0, sxx = 0, sxv = 0, v;
    int n = 0;
    for (int i = -3; i <= 3 && !e; i++) {
        g_gain_off = i;
        e = i == 3 ? (v = *shown, 0) : gain_measure(c, &v, s, 4);
        if (wiz_gone()) break;
        if (!i) zero = v;
        n++; sx += i; sxx += i * i; sv += v; sxv += i * v;
    }
    g_gain_off = 3;
    if (e) return e;
    double slope = (n * sxv - sx * sv) / (n * sxx - sx * sx);
    if (slope > 0.1) *k = (ref - zero * *k) / 3 / slope;
    return 0;
}

static void cal_gain(void)
{
    int c = V.w.ch, got = 0, near[MC_NS], linked = CV(c).match == 2;
    double ref = V.w.val, k[MC_NS], base = 0;
    g_new = CV(c);
    V.w.nline = 0;
    line("V/div\tshown\tfactor");
    for (int s = 0; s < MC_NS; s++) {
        near[s] = -1;
        double div = fabs(ref) / (MC_VD[s] * V.probe[c]), v;
        if (div > 4.3 || div < 0.9) continue;
        char a[16];
        mt_vdiv(s, V.probe[c], a, sizeof a);
        progress(s, MC_NS, "%s/div", a);
        int e = gain_at(c, s, ref, &v, &k[s]);
        if (wiz_gone()) return;
        if (e < 0) { wiz_fail("No samples from the scope"); return; }
        if (e) continue;
        if (!(v / ref > 0.7 && v / ref < 1.4)) {
            char m[72];
            snprintf(m, sizeof m, "CH%d reads %.3f V: that is too far from %.3f V", c + 1, v, ref);
            wiz_fail(m);
            return;
        }
        near[s] = s; got++;
        line("%s\t%.4f V\t%.4f", a, v, k[s]);
    }
    if (!got) { wiz_fail("This voltage fits no V/div: use one between 0.1 V and 40 V"); return; }
    /* the steps it did not fit: the channel comparison knows how they differ
     * (at 100 Hz, the closest it has to DC); without it, as the nearest one */
    int nb = 0;
    for (int s = 0; s < MC_MS && linked; s++) if (near[s] >= 0 && CV(c).mok[c][s]) { base += k[s] * cabs(CV(c).m[c][s][0]); nb++; }
    for (int s = 0; s < MC_NS; s++) {
        int b = -1;
        for (int d = 0; d < MC_NS && b < 0; d++) {
            if (s - d >= 0 && near[s - d] >= 0) b = s - d;
            else if (s + d < MC_NS && near[s + d] >= 0) b = s + d;
        }
        g_new.gain[c][s] = b != s && nb && CV(c).mok[c][s] ? base / nb / cabs(CV(c).m[c][s][0]) : k[b];
    }
    g_new.gok[c] = 1;
    line("%s", "");
    line(linked && nb ? "The others: from the comparison of the channels" : V.has_gen ? "The others: as the nearest of these. Channels first is better" : "The others: as the nearest of these");
    if (!CV(c).zok[c]) line("Zero was not done: an offset is in these factors");
    V.w.state = WS_DONE;
    g_dirty = 2;
}

/* ======================================================= the soft keys */
enum { AC_NONE, AC_FN, AC_FREQ, AC_LEVEL, AC_RES, AC_PLACE, AC_CIRC, AC_SPEED, AC_REL, AC_PROBE, AC_PROBE1, AC_PROBE2, AC_SAVE,
       AC_VOLT, AC_LCR, AC_SWEEP, AC_PART, AC_CAL, AC_CLOSE, AC_CH1, AC_CH2, AC_RANGE, AC_MINMAX,
       AC_WCH, AC_WRES, AC_WOPEN, AC_WSHORT, AC_WZERO, AC_WGAIN1, AC_WGAIN2, AC_WCLEAR, AC_BACK,
       AC_SHOW, AC_FROM, AC_TO, AC_ZIN, AC_ZOUT, AC_POINTS, AC_REPEAT, AC_AGAIN, AC_TEST, AC_DRIVE };
static const struct { const char *label; int lists; } ITEM[] = {
    [AC_FN] = { "Measure", 1 }, [AC_FREQ] = { "Frequency", 1 }, [AC_LEVEL] = { "Level", 1 }, [AC_RES] = { "Resistor", 1 },
    [AC_PLACE] = { "Part", 1 }, [AC_CIRC] = { "Circuit", 1 }, [AC_SPEED] = { "Speed", 1 }, [AC_REL] = { "Relative", 1 },
    [AC_PROBE] = { "Probes", 1 }, [AC_PROBE1] = { "CH1 Probe", 1 }, [AC_PROBE2] = { "CH2 Probe", 1 }, [AC_SAVE] = { "Save to USB", 0 },
    [AC_VOLT] = { "Voltmeter", 0 }, [AC_LCR] = { "LCR Meter", 0 }, [AC_CAL] = { "Calibrate", 0 }, [AC_CLOSE] = { "Close", 0 },
    [AC_CH1] = { "CH1", 1 }, [AC_CH2] = { "CH2", 1 }, [AC_RANGE] = { "Range", 1 }, [AC_MINMAX] = { "Reset Min/Max", 0 },
    [AC_WCH] = { "Channels", 0 }, [AC_WRES] = { "Resistors", 0 }, [AC_WOPEN] = { "Open", 0 }, [AC_WSHORT] = { "Short", 0 },
    [AC_WZERO] = { "Zero", 0 }, [AC_WGAIN1] = { "CH1 Gain", 0 }, [AC_WGAIN2] = { "CH2 Gain", 0 }, [AC_WCLEAR] = { "Clear All", 0 },
    [AC_BACK] = { "Back", 0 }, [AC_SWEEP] = { "Impedance", 0 }, [AC_PART] = { "Part Tester", 0 },
    [AC_SHOW] = { "Show", 1 }, [AC_FROM] = { "From", 1 }, [AC_TO] = { "To", 1 }, [AC_ZIN] = { "Zoom In", 0 }, [AC_ZOUT] = { "Zoom Out", 0 },
    [AC_POINTS] = { "Points", 1 }, [AC_REPEAT] = { "Repeat", 1 }, [AC_AGAIN] = { "Again", 0 }, [AC_TEST] = { "Test", 1 }, [AC_DRIVE] = { "Level", 1 },
};
static const uint8_t M_LCR[3][MENU_ITEMS] = {
    { AC_FN, AC_FREQ, AC_LEVEL, AC_RES, AC_PLACE }, { AC_CIRC, AC_SPEED, AC_REL, AC_PROBE, AC_SAVE }, { AC_CAL, AC_SWEEP, AC_PART, AC_VOLT, AC_CLOSE } };
static const uint8_t M_VOLT[2][MENU_ITEMS] = { { AC_CH1, AC_CH2, AC_RANGE, AC_REL, AC_MINMAX }, { AC_PROBE1, AC_PROBE2, AC_SPEED, AC_SAVE, AC_CAL } };
static const uint8_t M_VOLT3[2][MENU_ITEMS] = { { AC_CLOSE, 0, 0, 0, 0 }, { AC_LCR, AC_SWEEP, AC_PART, AC_CLOSE, 0 } };
static const uint8_t M_SWEEP[4][MENU_ITEMS] = { { AC_SHOW, AC_FROM, AC_TO, AC_ZIN, AC_ZOUT }, { AC_POINTS, AC_SPEED, AC_LEVEL, AC_RES, AC_PLACE },
    { AC_AGAIN, AC_REPEAT, AC_PROBE, AC_SAVE, 0 }, { AC_CAL, AC_LCR, AC_PART, AC_VOLT, AC_CLOSE } };
static const uint8_t M_PART[2][MENU_ITEMS] = { { AC_TEST, AC_DRIVE, AC_RES, AC_PROBE, AC_SAVE }, { AC_CAL, AC_LCR, AC_SWEEP, AC_VOLT, AC_CLOSE } };
static const uint8_t M_CAL[2][MENU_ITEMS] = { { AC_WCH, AC_WRES, AC_WOPEN, AC_WSHORT, AC_BACK }, { AC_WZERO, AC_WGAIN1, AC_WGAIN2, AC_WCLEAR, AC_BACK } };
static int g_page, g_calpage;
static int64_t g_list_us;                /* the open list's last use */

static const uint8_t *menu_row(int *pages, int *page)
{
    if (V.page == PG_CAL) { *pages = V.has_gen ? 2 : 1; *page = V.has_gen ? g_calpage : 0; return M_CAL[V.has_gen ? g_calpage : 1]; }
    *page = g_page;
    *pages = S.mode == MT_SWEEP ? 4 : S.mode == MT_PART ? 2 : 3;
    if (S.mode == MT_LCR) return M_LCR[g_page];
    if (S.mode == MT_SWEEP) return M_SWEEP[g_page];
    if (S.mode == MT_PART) return M_PART[g_page];
    return g_page == 2 ? M_VOLT3[V.has_gen] : M_VOLT[g_page];
}

/* the choices of an item: how many, the one in use, their texts */
static int choices(int a, int *cur, char t[13][20])
{
    int n = 0;
    char b[24];
    switch (a) {
    case AC_FN: for (n = 0; n < MF_N; n++) snprintf(t[n], 20, "%s", MT_FN[n]); *cur = S.fn; break;
    case AC_FREQ: for (n = 0; n < MC_NF; n++) mt_hz(MC_F[n], t[n], 20); *cur = S.freq; break;
    case AC_LEVEL: for (n = 0; n < MC_LEVELS; n++) snprintf(t[n], 20, "%g Vpp", MT_LEVEL[n]); *cur = S.level; break;
    case AC_RES: for (n = 0; n < MC_NR; n++) mt_ohm(MC_R0[n], t[n], 20); *cur = S.ri; break;
    case AC_PLACE: snprintf(t[0], 20, "To GND"); snprintf(t[1], 20, "At CH1"); n = 2; *cur = S.place; break;
    case AC_CIRC: for (n = 0; n < MM_N; n++) snprintf(t[n], 20, "%s", MT_CIRC[n]); *cur = S.circuit; break;
    case AC_SPEED: for (n = 0; n < 3; n++) snprintf(t[n], 20, "%s", SPEED[n]); *cur = S.speed; break;
    case AC_REL: snprintf(t[0], 20, "Off"); snprintf(t[1], 20, "On"); n = 2; *cur = S.mode == MT_LCR ? V.l.rel : V.v[0].rel || V.v[1].rel; break;
    case AC_PROBE: case AC_PROBE1: case AC_PROBE2:
        for (n = 0; n < 4; n++) { snprintf(t[n], 20, "%dX", MC_PROBE[n]); if (MC_PROBE[n] == V.probe[a == AC_PROBE2]) *cur = n; }
        break;
    case AC_CH1: case AC_CH2: for (n = 0; n < VF_N; n++) snprintf(t[n], 20, "%s", MT_VF[n]); *cur = S.vfn[a == AC_CH2]; break;
    case AC_RANGE:
        snprintf(t[n++], 20, "Auto");
        for (int s = 0; s < MC_NS; s++) { mt_vdiv(s, 1, b, sizeof b); snprintf(t[n++], 20, "%.14s/div", b); }
        *cur = S.range;
        break;
    case AC_SHOW: for (n = 0; n < SH_N; n++) snprintf(t[n], 20, "%s", MT_SHOW[n]); *cur = S.show; break;
    case AC_FROM: for (n = 0; n < MC_FROM; n++) mt_hz(MT_FROM[n], t[n], 20); *cur = S.from; break;
    case AC_TO: for (n = 0; n < MC_TO; n++) mt_hz(MT_TO[n], t[n], 20); *cur = S.to; break;
    case AC_POINTS: for (n = 0; n < 4; n++) snprintf(t[n], 20, "%d", MT_POINTS[n]); *cur = S.points; break;
    case AC_REPEAT: snprintf(t[0], 20, "Off"); snprintf(t[1], 20, "On"); n = 2; *cur = S.repeat; break;
    case AC_TEST: snprintf(t[0], 20, "Part"); snprintf(t[1], 20, "Transistor"); n = 2; *cur = V.pt.three; break;
    case AC_DRIVE: for (n = 0; n < 3; n++) snprintf(t[n], 20, "%g Vpp", MT_DRIVE[n]); *cur = S.drive; break;
    }
    return n;
}

static void probe_set(int c, int p)
{
    if (V.probe[c] == p) return;
    V.probe[c] = p;
    setf(":CHANnel%d:PROBe %d", c + 1, p);
    g_is.s[c] = -1;                                          /* the same V/div at the input again */
}

static void minmax_reset(void) { for (int c = 0; c < 2; c++) V.v[c].n = 0; }

static void choose(int a, int k)
{
    switch (a) {
    case AC_FN: S.fn = k; break;
    case AC_FREQ: S.freq = k; break;
    case AC_LEVEL: S.level = k; break;
    case AC_RES: S.ri = k; break;
    case AC_PLACE: S.place = k; break;
    case AC_CIRC: S.circuit = k; break;
    case AC_SPEED: S.speed = k; break;
    case AC_REL:
        if (S.mode == MT_LCR) {
            mt_val_t x, y;
            if (k && V.l.st != LS_OK) { answer(2, "Relative: no reading yet"); break; }
            mt_values(&V.l.p, &x, &y);
            V.l.rel = k; V.l.ref = x.v;
        } else {
            int any = 0;
            for (int c = 0; c < 2; c++) {
                V.v[c].rel = k && S.vfn[c] != VF_OFF && V.v[c].n && V.v[c].st == LS_OK;
                V.v[c].ref = V.v[c].v;
                any |= V.v[c].rel;
            }
            if (k && !any) answer(2, "Relative: no reading yet");
        }
        break;
    case AC_PROBE: probe_set(0, MC_PROBE[k]); probe_set(1, MC_PROBE[k]); break;
    case AC_PROBE1: case AC_PROBE2: probe_set(a == AC_PROBE2, MC_PROBE[k]); minmax_reset(); break;
    case AC_CH1: case AC_CH2: S.vfn[a == AC_CH2] = k; V.v[a == AC_CH2].rel = 0; V.v[a == AC_CH2].n = 0; break;
    case AC_RANGE: S.range = k; break;
    case AC_SHOW: S.show = k; return;                        /* (the points stay) */
    case AC_REPEAT: S.repeat = k; return;
    case AC_FROM: S.from = k; if (MT_TO[S.to] < 9.9 * MT_FROM[k]) S.to = k ? k - 1 : 0; sweep_range(0, 0); break;
    case AC_TO: S.to = k; if (MT_TO[k] < 9.9 * MT_FROM[S.from]) S.from = k + 1; sweep_range(0, 0); break;
    case AC_POINTS: S.points = k; break;
    case AC_TEST: V.pt.three = k; break;
    case AC_DRIVE: S.drive = k; break;
    }
    if (S.mode == MT_SWEEP) sweep_again();
    if (S.mode == MT_PART) part_again();
    if (a == AC_FN || a == AC_CIRC || a == AC_FREQ) V.l.rel = 0;
    if (a != AC_REL) g_restart = 1;
}

/* the wizard's keys; V0 push and MENU do the same as the first and the last */
static const char *const *wiz_row(void)
{
    static const char *const R[][MENU_ITEMS] = {
        [WS_ASK] = { "Start", NULL, NULL, NULL, "Cancel" }, [WS_RUN] = { NULL, NULL, NULL, NULL, "Cancel" },
        [WS_DONE] = { "Save", NULL, NULL, NULL, "Discard" }, [WS_FAIL] = { "Again", NULL, NULL, NULL, "Cancel" },
        [WS_EDIT] = { "\xe2\x86\x90 Digit", "Digit \xe2\x86\x92", NULL, "Go On", "Cancel" } };
    static const char *const RES[MENU_ITEMS] = { "\xe2\x86\x90 Digit", "Digit \xe2\x86\x92", "Next Resistor", "Save", "Back" };
    static const char *const CLR[MENU_ITEMS] = { "Delete", NULL, NULL, NULL, "Cancel" };
    return V.w.state == WS_EDIT && V.w.kind == WZ_RES ? RES : V.w.state == WS_ASK && V.w.kind == WZ_CLEAR ? CLR : R[V.w.state];
}

static void menu_fill(void)
{
    menu_t *m = &V.m;
    if (V.page == PG_WIZ) {
        const char *const *r = wiz_row();
        memset(m->it, 0, sizeof m->it);
        snprintf(m->title, sizeof m->title, "Calibrate");
        m->page[0] = 0; m->sel = -1;
        for (int i = 0; i < MENU_ITEMS; i++) if (r[i]) { m->it[i].on = 1; snprintf(m->it[i].label, sizeof m->it[i].label, "%s", r[i]); }
        return;
    }
    int pages, page, cur = 0;
    const uint8_t *row = menu_row(&pages, &page);
    static char t[13][20];
    snprintf(m->title, sizeof m->title, "%s", V.page == PG_CAL ? "Calibrate" : MT_TITLE[S.mode]);
    snprintf(m->page, sizeof m->page, "%d/%d", (page + 1) & 7, pages & 7);
    for (int i = 0; i < MENU_ITEMS; i++) {
        int a = row[i];
        memset(&m->it[i], 0, sizeof m->it[i]);
        if (!a || (a == AC_LCR && !V.has_gen)) continue;
        m->it[i].on = 1;
        m->it[i].action = !ITEM[a].lists;
        snprintf(m->it[i].label, sizeof m->it[i].label, "%s", ITEM[a].label);
        int n = choices(a, &cur, t);
        if (n) snprintf(m->it[i].value, sizeof m->it[i].value, "%s", t[cur]);
        int all = 0;
        for (int k = 0; k < MC_NR; k++) all += C.rok[k];
        const char *v = a == AC_WCH ? (C.match ? "done" : "not done") : a == AC_WOPEN ? (C.ok_o[S.place][S.ri] ? "done" : "not done")
                      : a == AC_WSHORT ? (C.ok_s[S.place][S.ri] ? "done" : "not done") : a == AC_WZERO ? (C.zok[0] && C.zok[1] ? "done" : "not done")
                      : a == AC_WGAIN1 ? (CV(0).gok[0] ? "done" : "not done") : a == AC_WGAIN2 ? (CV(1).gok[1] ? "done" : "not done") : NULL;
        if (v) snprintf(m->it[i].value, sizeof m->it[i].value, "%s", v);
        if (a == AC_WRES) snprintf(m->it[i].value, sizeof m->it[i].value, "%d of %d set", all, MC_NR);
        if (i == m->sel && n) { m->nlist = n; m->cur = cur; memcpy(m->list, t, sizeof m->list); }
    }
}

#define list_close mt_list_close
void list_close(void) { if (V.m.sel >= 0) { V.m.sel = -1; g_dirty = 2; } }

static void page_to(int page) { V.page = page; V.m.sel = -1; g_dirty = 2; g_restart = 1; V.msg[0] = 0; V.msg_kind = 0; g_told_us = 0; }

static void wiz_open(int kind, int ch)
{
    memset(&V.w, 0, sizeof V.w);
    V.w.kind = kind;
    V.w.ch = ch;
    V.w.state = WS_ASK;
    if (kind == WZ_RES) { V.w.state = WS_EDIT; V.w.ch = S.ri; V.w.val = C.r[S.ri]; V.w.step = V.w.val >= 9e3 ? 10 : V.w.val >= 900 ? 1 : 0.1; }
    page_to(PG_WIZ);
}

static void act(int a)
{
    switch (a) {
    case AC_SAVE: csv_save(); break;
    case AC_VOLT: case AC_LCR: case AC_SWEEP: case AC_PART:
        S.mode = a == AC_VOLT ? MT_VOLT : a == AC_LCR ? MT_LCR : a == AC_SWEEP ? MT_SWEEP : MT_PART;
        g_page = 0; V.hold = 0;
        minmax_reset();
        if (S.mode == MT_SWEEP) sweep_again();
        if (S.mode == MT_PART) part_again();
        page_to(PG_MAIN);
        last_write(1);                                       /* (`meter status` must not name the mode before) */
        break;
    case AC_ZIN: case AC_ZOUT: sweep_zoom(a == AC_ZIN); break;
    case AC_AGAIN: V.hold = 0; sweep_again(); g_restart = 1; break;
    case AC_CAL: g_calpage = S.mode == MT_VOLT; page_to(PG_CAL); break;
    case AC_CLOSE: g_quit = 1; break;
    case AC_MINMAX: minmax_reset(); answer(1, "Min, max and mean start again"); break;
    case AC_BACK: page_to(PG_MAIN); break;
    case AC_WCH: wiz_open(WZ_CHANNELS, 0); break;
    case AC_WRES: wiz_open(WZ_RES, 0); break;
    case AC_WOPEN: wiz_open(WZ_OPEN, 0); break;
    case AC_WSHORT: wiz_open(WZ_SHORT, 0); break;
    case AC_WZERO: wiz_open(WZ_ZERO, 0); break;
    case AC_WGAIN1: wiz_open(WZ_GAIN, 0); break;
    case AC_WGAIN2: wiz_open(WZ_GAIN, 1); break;
    case AC_WCLEAR: wiz_open(WZ_CLEAR, 0); break;
    }
}

static void wiz_key(int code)
{
    wiz_t *w = &V.w;
    int edit = w->state == WS_EDIT, push = code == 33 || code == (edit ? 5 : 2), menu = code == 1 || code == 6;
    if (edit) {
        if (code == 45 || code == 46) {
            double v = w->val + (code == 45 ? w->step : -w->step);
            if (w->kind == WZ_RES ? v >= 0.1 && v <= 2e6 : fabs(v) <= 400) w->val = v;
        } else if (code == 41 || code == 42 || code == 2 || code == 3) {     /* the digit: H-POS or F1, F2 */
            double s = w->step * (code == 42 || code == 2 ? 10 : 0.1);
            if (w->kind == WZ_RES ? s >= 0.0099 && s <= 1.01e5 : s >= 0.00099 && s <= 101) w->step = s;
        } else if (w->kind == WZ_RES && (code == 4 || code == 7)) {          /* F3 or Page: the next resistor */
            w->ch = (w->ch + 1) % MC_NR;
            w->val = C.r[w->ch];
            w->step = w->val >= 9e3 ? 10 : w->val >= 900 ? 1 : 0.1;
        } else if (push) {
            if (w->kind == WZ_RES) {
                double b = MC_R0[w->ch];
                if (w->val < b * 0.5 || w->val > b * 2) { answer(2, "That is too far from this resistor's value"); g_dirty = 2; return; }
                C.r[w->ch] = w->val; C.rok[w->ch] = 1;
                /* open and short were worked out with the old value */
                for (int n = 0; n < MC_NP; n++) for (int p = 0; p < 2; p++) CAL[n].ok_o[p][w->ch] = CAL[n].ok_s[p][w->ch] = 0;
                mc_cal_share(CAL, mc_probe_n(V.probe[1]));
                cal_store();
            } else w->state = WS_RUN;
        } else if (menu) { page_to(PG_CAL); return; }
        else return;
        g_dirty = 2;
        return;
    }
    if (menu) { page_to(PG_CAL); if (w->state == WS_RUN) answer(0, "Cancelled: nothing was changed"); return; }
    if (!push) return;
    if (w->state == WS_ASK) {
        if (w->kind == WZ_CLEAR) { mc_cal_init(CAL); unlink(METER_CAL); page_to(PG_CAL); answer(1, "The meter's calibration is cleared"); return; }
        w->state = WS_RUN;
    } else if (w->state == WS_DONE) {
        int n = mc_probe_n(V.probe[w->kind == WZ_GAIN ? w->ch : 1]);
        CAL[n] = g_new;
        mc_cal_share(CAL, n);
        page_to(PG_CAL);
        cal_store();
        return;
    }
    else if (w->state == WS_FAIL) w->state = WS_ASK;
    g_dirty = 2;
}

/* codes as in web.c's KEYS: f1..f5 2..6, page 7, V0 45 / 46 and push 33 */
static void key(int code, int value)
{
    DBG("key %d %d\n", code, value);
    int knob = code >= PANEL_KNOB_FIRST && code <= PANEL_KNOB_LAST;
    if (knob ? value != 0 : value != 1) return;
    if (V.page == PG_WIZ) { wiz_key(code); return; }
    int pages, page;
    const uint8_t *row = menu_row(&pages, &page);
    if (code >= 2 && code <= 6) {
        int i = code - 2, a = row[i];
        if (!a || !V.m.it[i].on) return;
        if (!ITEM[a].lists) { list_close(); act(a); g_dirty = 2; return; }
        static char t[13][20];
        int cur = 0, n = choices(a, &cur, t);
        if (V.m.sel == i && n) choose(a, (cur + 1) % n);     /* pressed again: the next one */
        V.m.sel = i;
        g_list_us = now_us();
        g_dirty = 2;
        return;
    }
    if ((code == 45 || code == 46) && V.m.sel >= 0) {
        static char t[13][20];
        int a = row[V.m.sel], cur = 0, n = choices(a, &cur, t), k = cur + (code == 45 ? 1 : -1);
        if (k >= 0 && k < n) choose(a, k);
        g_list_us = now_us();
        g_dirty = 2;
        return;
    }
    if (V.page == PG_MAIN && V.m.sel < 0 && S.mode == MT_PART && part_key(code)) { g_dirty = 2; return; }
    if (V.page == PG_MAIN && V.m.sel < 0 && S.mode == MT_SWEEP) {
        if (code == 45 || code == 46 || code == 41 || code == 42) {      /* (a knob's events all have value 0) */
            static long long last;
            static int run;
            long long now = now_us();
            run = now - last < 120000 ? run + 1 : 0;
            last = now;
            sweep_cursor((code == 45 || code == 41 ? 1 : -1) * (run > 4 ? 3 : 1));      /* turned on quickly: three points a step */
            return;
        }
        if (code == 33) { sweep_cursor(0); return; }
        if (code == 51 || code == 52) { sweep_zoom(code == 51); g_dirty = 2; return; }                   /* as the time base: clockwise is closer */
        if (code == 36) { sweep_range(0, 0); sweep_again(); g_restart = 1; g_dirty = 2; return; }
        if (code == 21 && V.sw.state == SW_DONE) { act(AC_AGAIN); g_dirty = 2; return; }
    }
    switch (code) {
    case 33:                                                 /* V0 push: closes a list, else Relative */
        if (V.m.sel >= 0) list_close();
        else if (S.mode == MT_PART || S.mode == MT_SWEEP) break;
        else if (V.page == PG_MAIN) { choose(AC_REL, !(S.mode == MT_LCR ? V.l.rel : V.v[0].rel || V.v[1].rel)); g_dirty = 2; }
        break;
    case 7:
        if (V.page == PG_CAL) g_calpage = (g_calpage + 1) % pages; else g_page = (g_page + 1) % pages;
        V.m.sel = -1;
        g_dirty = 2;
        break;
    case 1:
        if (V.m.sel >= 0) list_close(); else if (V.page == PG_CAL) page_to(PG_MAIN); else g_quit = 1;
        break;
    case 21: if (V.page == PG_MAIN) { V.hold = !V.hold; g_restart = 1; g_dirty = 2; last_write(1); } break;   /* Run/Stop */
    case 9: if (V.page == PG_MAIN) { csv_save(); g_dirty = 2; } break;                                   /* Save */
    case 18: {                                               /* Measure: the next meter */
        static const uint8_t NEXT[MT_N] = { [MT_LCR] = AC_SWEEP, [MT_SWEEP] = AC_PART, [MT_PART] = AC_VOLT, [MT_VOLT] = AC_LCR };
        if (V.page == PG_MAIN && V.has_gen) act(NEXT[S.mode]);
        break; }
    case 15: case 16: if (V.page == PG_MAIN && S.mode == MT_VOLT) { choose(code == 15 ? AC_CH1 : AC_CH2, (S.vfn[code - 15] + 1) % VF_N); g_dirty = 2; } break;
    }
}

/* An item of the menu from elsewhere on the screen: its page is turned to and
 * its key pressed */
static void item(int a)
{
    int pages = 1, page, *at = V.page == PG_CAL ? &g_calpage : &g_page, was = *at;
    list_close();
    for (*at = 0; *at < pages; ++*at) {
        const uint8_t *row = menu_row(&pages, &page);
        for (int i = 0; i < MENU_ITEMS; i++) if (row[i] == a) { menu_fill(); key(2 + i, 1); g_dirty = 2; return; }
    }
    *at = was;
}

static void card_item(int i)
{
    static const uint8_t LCR[6] = { AC_FN, AC_FREQ, AC_LEVEL, AC_RES, AC_CIRC, AC_SPEED };
    if (S.mode == MT_LCR && i < 6) item(LCR[i]);
    else if (S.mode == MT_VOLT && i < 2) item(AC_CH1 + i);
}

/* The mouse, as the keys: a click on a soft key, on an entry of its list, on
 * the page number; a card or a line of Calibrate is its key. The right
 * button is Menu, the wheel the V0 knob. On the
 * impedance graph a click moves the cursor there, the wheel zooms there and a
 * double click shows the whole range. */
static void clicks(void)
{
    ptr_ev_t e;
    int id, twice;
    while (g_dirty < 2 && mouse_read(&g_mouse, &e, &id, &twice)) {
        if (e.type == PTR_WHEEL && e.wheel) {
            int up = e.wheel > 0, n = abs(e.wheel), v0 = up ? 46 : 45;
            if (id == MS_PLOT) { sweep_zoom_at(mui_plot_f(&V.sw, e.x), up); g_dirty = 2; continue; }
            if (V.page == PG_WIZ) v0 = up ? 45 : 46;         /* the number: up is more */
            else if (id >= MS_KEY && id < MS_KEY + MENU_ITEMS) {
                int pages, page, i = id - MS_KEY, a = menu_row(&pages, &page)[i];
                if (!ITEM[a].lists) continue;
                V.m.sel = i;                                 /* its list, and the next one of it */
            }
            else if (id >= MS_CARD && id < MS_CAL) card_item(id - MS_CARD);      /* the same */
            for (; n > 0; n--) key(v0, 0);
            continue;
        }
        if (id == MS_PLOT && (e.type == PTR_DOWN || e.type == PTR_MOVE) && !(e.btn & ~PTR_LEFT)) {
            if (twice) key(36, 1); else sweep_at(mui_plot_f(&V.sw, e.x));
            continue;
        }
        if (e.type != PTR_DOWN) continue;
        if (e.btn == PTR_RIGHT) { key(1, 1); continue; }
        if (e.btn != PTR_LEFT) continue;
        if (id == MS_PAGE) key(7, 1);
        else if (id == MS_OUT) list_close();
        else if (id == MS_PUSH) key(33, 1);
        else if (id == MS_MENU) key(1, 1);
        else if (id >= MS_CAL) item(AC_WCH + id - MS_CAL);
        else if (id >= MS_CARD) card_item(id - MS_CARD);
        else if (id >= MS_LIST) {
            int pages, page;
            choose(menu_row(&pages, &page)[V.m.sel], id - MS_LIST);
            list_close();
        } else if (id >= MS_RES) { if (id - MS_RES < V.sw.nres) sweep_at(V.sw.res[id - MS_RES].f); }
        else if (id >= MS_KEY && V.m.sel == id - MS_KEY) list_close();
        else if (id >= MS_KEY) key(2 + id - MS_KEY, 1);
    }
}

/* ======================================================= meter set */
static const struct { const char *name; int a; } NAMES[] = {
    { "mode", 0 }, { "measure", AC_FN }, { "freq", AC_FREQ }, { "level", AC_LEVEL }, { "resistor", AC_RES }, { "part", AC_PLACE },
    { "circuit", AC_CIRC }, { "speed", AC_SPEED }, { "relative", AC_REL }, { "probes", AC_PROBE }, { "probe1", AC_PROBE1 }, { "probe2", AC_PROBE2 },
    { "ch1", AC_CH1 }, { "ch2", AC_CH2 }, { "range", AC_RANGE }, { "show", AC_SHOW }, { "from", AC_FROM }, { "to", AC_TO },
    { "points", AC_POINTS }, { "repeat", AC_REPEAT }, { "test", AC_TEST }, { "drive", AC_DRIVE },
};
#define NNAMES ((int)(sizeof NAMES / sizeof *NAMES))
/* "dsomod meter do save" */
static const struct { const char *name; int a; } DO[] = { { "save", AC_SAVE }, { "again", AC_AGAIN }, { "zoom-in", AC_ZIN }, { "zoom-out", AC_ZOUT } };
#define NDO ((int)(sizeof DO / sizeof *DO))

/* v against a choice's text, without blanks; its beginning is enough: "10k"
 * is "10 kHz" and "10 k", "100" is "100 Hz" (the first that fits) */
static int text_fits(const char *t, const char *v)
{
    for (; *v; t++) {
        if (*t == ' ') continue;
        if (*v == ' ') { v++; t--; continue; }
        if (!*t || (*t | 32) != (*v | 32)) return 0;
        v++;
    }
    return 1;
}

static int name_of(const char *s) { for (int i = 0; i < NNAMES; i++) if (!strcasecmp(s, NAMES[i].name)) return i; return -1; }

static int choice_of(int i, const char *v)
{
    static char t[13][20];
    int cur = 0, n = MT_N;
    if (NAMES[i].a) n = choices(NAMES[i].a, &cur, t);
    else for (int k = 0; k < MT_N; k++) strcpy(t[k], MT_MODE[k]);
    for (int k = 0; k < n; k++) if (text_fits(t[k], v)) return k;
    return -1;
}

static void cmds(void)
{
    char l[64], n[24], v[24];
    FILE *f = fopen(METER_CMD, "r+");
    if (!f) return;
    if (flock(fileno(f), LOCK_EX)) {}
    while (fgets(l, sizeof l, f)) {
        if (sscanf(l, "%23s %23[^\n]", n, v) != 2) continue;
        if (!strcmp(n, "do")) {
            for (int d = 0; d < NDO; d++) if (!strcmp(v, DO[d].name) && V.page == PG_MAIN && (DO[d].a == AC_SAVE || S.mode == MT_SWEEP)) act(DO[d].a);
            continue;
        }
        int i = name_of(n), k = i < 0 ? -1 : choice_of(i, v);
        if (k < 0 || V.page == PG_WIZ) continue;
        if (NAMES[i].a) choose(NAMES[i].a, k);
        else if (k != S.mode && (k == MT_VOLT || V.has_gen)) act(k == MT_VOLT ? AC_VOLT : k == MT_LCR ? AC_LCR : k == MT_SWEEP ? AC_SWEEP : AC_PART);
    }
    if (ftruncate(fileno(f), 0)) {}
    fclose(f);
    g_dirty = 2;
}

/* ============================================================ the job */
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
    s->size = sizeof *s;
    s->version = SPEC_VERSION;
    __sync_synchronize();
    s->magic = SPEC_MAGIC;
    return s;
}

static void signals(void)
{
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_term;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
    sa.sa_handler = on_kick;
    sigaction(SIGUSR1, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);
}

/* the settings both meters need, once */
static void base_setup(void)
{
    char n[32];
    put(":RUNning", "ON");
    put(":ACQuire:POINts", "4000");
    put(":ACQuire:TYPE", "NORMal");
    for (int c = 1; c <= 2; c++) {
        static const char *const CH[][2] = { { "DISPlay", "ON" }, { "INVert", "OFF" }, { "BWLimit", "ON" }, { "OFFSet", "0" } };
        for (int k = 0; k < 4; k++) { snprintf(n, sizeof n, ":CHANnel%d:%s", c, CH[k][0]); put(n, CH[k][1]); }
    }
    put(":TIMebase:POSition", "0");
    put(":TRIGger:MODE", "EDGE");
    put(":TRIGger:SWEep", "AUTO");
    if (strcasecmp(g_saved[LVL0 + 4], "CHANnel1")) levels_save();        /* CH1's level is not the one just asked for */
    put(":TRIGger:EDGe:SOURce", "CHANnel1");
    put(":TRIGger:EDGe:LEVel", "0");
    memset(&g_is, 0, sizeof g_is);
    g_is.s[0] = g_is.s[1] = -1; g_is.ac = -1; g_is.off = 1e9;
    g_want = g_is;
    g_want.s[0] = g_want.s[1] = 8;
}

static int job(int mode)
{
    int lk = open(METER_LOCK, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (lk < 0 || flock(lk, LOCK_EX | LOCK_NB)) { fprintf(stderr, "meter: it is open already\n"); return 1; }
    if (ftruncate(lk, 0)) {}
    dprintf(lk, "%d\n", (int)getpid());
    signals();
    g_debug = getenv("METER_DEBUG") != NULL;
    if (file_exists("/tmp/dsomod-meter.debug") && freopen("/tmp/dsomod-meter.log", "a", stderr)) { setvbuf(stderr, NULL, _IOLBF, 0); g_debug = 1; }
    set_load();
    char model[32];
    V.has_gen = !model_no_gen(model, sizeof model);
    S.mode = !V.has_gen ? MT_VOLT : mode >= 0 ? mode : S.mode;
    mc_cal_load(CAL, METER_CAL);
    V.m.sel = -1;
    V.l.best = -1;
    sweep_range(0, 0);
    sweep_again();
    part_again();
    if (mui_open()) { fprintf(stderr, "meter: no screen\n"); return 1; }
    mui_status("Starting\xe2\x80\xa6");
    int rc = 0;
    const char *who = NULL;
    for (int i = 0; i < 24 && (who = view_wait(VIEW_METER, 500)) && !g_term; i++) {}      /* it puts its settings back first */
    if (who) { toast_post("Meter: another screen is still closing"); rc = 1; goto out; }
    if (!(g_shm = shm_make())) { toast_post("Meter: not enough memory"); rc = 1; goto out; }      /* (the shared memory only after that: the other screen removes its file as the last thing it does, and phoenix would not find ours) */
    g_shm->keys_on = 1; g_shm->full = 1; g_shm->on = 1;
    g_frame_r = g_shm->frame_w;
    int old = settings_save();
    if (old < 0) { toast_post("Meter: the scope does not answer"); rc = 1; goto out; }
    for (int c = 0; c < 2; c++) {
        int p = (int)(atof(g_saved[PROBE0 + c]) + 0.5);      /* "1.000e+01" */
        if (p < 1 || p > 1000) { toast_post("Meter: the scope does not say its probe setting"); rc = 1; goto out; }
        V.probe[c] = p;
        if (old) setf("%s %d", SAVED[PROBE0 + c], p);
    }
    base_setup();
    menu_fill();
    g_dirty = 2;
    while (!g_term && !g_quit) {
        if (g_restart) { g_restart = 0; g_nacc = 0; }
        if (g_kick) { g_kick = 0; cmds(); }
        if (V.m.sel >= 0 && now_us() - g_list_us > 4000000) list_close();
        menu_fill();
        if (g_dead > 6) { toast_post("Meter: the scope stopped answering"); rc = 1; break; }
        if (V.page == PG_WIZ && V.w.state == WS_RUN) {
            g_restart = 0;
            switch (V.w.kind) {
            case WZ_CHANNELS: cal_channels(); break;
            case WZ_OPEN: cal_leads(0); break;
            case WZ_SHORT: cal_leads(1); break;
            case WZ_ZERO: cal_zero(); break;
            case WZ_GAIN:
                if (V.w.total) { cal_gain(); break; }
                {   /* first what it reads, as a start for the number */
                    double v = 0;
                    int s = 11;
                    g_gain_off = 3;
                    progress(0, MC_NS, "Reading CH%d", V.w.ch + 1);
                    for (int k = 0; k < 6; k++) {
                        int e = gain_measure(V.w.ch, &v, s, 2);
                        if (e < 0 || wiz_gone()) break;
                        int t = s;
                        while (t > 0 && fabs(v) < 3.8 * MC_VD[t - 1] * V.probe[V.w.ch]) t--;
                        if (t == s) break;
                        s = t;
                    }
                    if (wiz_gone()) break;
                    V.w.val = floor(v * 1000 + 0.5) / 1000;
                    V.w.step = fabs(v) >= 10 ? 0.01 : 0.001;
                    V.w.total = 1;
                    V.w.state = WS_EDIT;
                    g_dirty = 2;
                }
                break;
            default: page_to(PG_CAL);
            }
            continue;
        }
        if (g_is.gen && V.page != PG_WIZ && (S.mode == MT_VOLT || g_is.dc_gen)) gen_back();
        if (V.page != PG_MAIN || V.hold) { if (pump(30)) break; continue; }
        if (S.mode == MT_LCR) lcr_read(); else if (S.mode == MT_SWEEP) sweep_read(); else if (S.mode == MT_PART) part_read(); else volt_read();
        if (g_restart) menu_fill();
    }
    cmds();                                                  /* "set" right before "off" counts */
    mui_status("Closing\xe2\x80\xa6");
    int64_t t0 = now_us();
    if (!phoenix_away()) settings_back(0);
    DBG("settings back in %lld ms\n", (long long)(now_us() - t0) / 1000);
out:
    if (g_shm) { g_shm->on = 0; g_shm->full = 0; g_shm->keys_on = 0; }
    mouse_close(&g_mouse);
    mui_close();
    if (g_shm) unlink(SPEC_SHM);
    unlink(METER_LAST);
    if (ftruncate(lk, 0)) {}
    close(lk);
    set_save();                                              /* last: the flash can take seconds */
    return rc;
}

/* ============================================================ control */
static int job_pid(void)
{
    char b[16] = "";
    int fd = open(METER_LOCK, O_RDWR | O_CLOEXEC);
    if (fd < 0) return 0;
    int busy = flock(fd, LOCK_EX | LOCK_NB) && errno == EWOULDBLOCK;
    ssize_t n = busy ? read(fd, b, sizeof b - 1) : 0;
    close(fd);
    return n > 0 ? atoi(b) : 0;
}

int meter_busy(void) { return job_pid() > 1; }
void meter_close(void) { int p = job_pid(); if (p > 1) kill(p, SIGTERM); }

/* the job in a process of its own; when it dies, its settings are put back */
static int guard(int mode)
{
    signal(SIGHUP, SIG_IGN);
    pid_t p = fork();
    if (p < 0) return 1;
    if (!p) _exit(job(mode));
    int st = 0;
    while (waitpid(p, &st, 0) < 0 && errno == EINTR) {}
    if (WIFSIGNALED(st)) {
        unlink(SPEC_SHM);
        if (saved_read()) settings_back(1);
        toast_post("The meter stopped with an error; the settings are back");
        return 1;
    }
    return WEXITSTATUS(st);
}

static int tell(int pid, const char *name, const char *v)
{
    FILE *f = fopen(METER_CMD, "a");
    if (!f || flock(fileno(f), LOCK_EX)) return 1;
    fprintf(f, "%s %s\n", name, v);
    if (fclose(f)) return 1;
    return kill(pid, SIGUSR1) ? 1 : 0;
}

static int mode_of(const char *s) { for (int k = 0; k < MT_N; k++) if (!strcmp(s, MT_MODE[k])) return k; return -1; }

/* from the menu: on phoenix's UI thread, so it only starts the job */
int meter_start(const char *what)
{
    int mode = mode_of(what);
    char model[32];
    if (mode < 0) { printf("Meter: lcr, sweep, part or volt, not %s\n", what); return 2; }
    if (mode != MT_VOLT && model_no_gen(model, sizeof model)) { printf("%s: the %s has no signal generator (D models only)\n", MT_TITLE[mode], model); return 1; }
    if (!scpi_available()) { puts("Meter: phoenix's SCPI hook is not running"); return 1; }
    int pid = job_pid();
    if (pid > 1) return tell(pid, "mode", what);             /* open already (a console): change its mode */
    view_take(VIEW_METER);
    const char *const a[] = { "dsomod", "meter", "run", what, "--bg", NULL };
    if (ins_detach(a)) { puts("Meter: cannot start"); return 1; }
    return 0;
}

int cmd_meter(int argc, char **argv)
{
    const char *c = argc > 1 ? argv[1] : "status";
    if (mode_of(c) >= 0) return meter_start(c);
    if (!strcmp(c, "off")) {
        meter_close();
        for (int i = 0; i < 200 && meter_busy(); i++) ins_pause(50);
        puts(meter_busy() ? "Meter: did not stop" : "Meter: closed");
        return meter_busy();
    }
    if (!strcmp(c, "status")) {
        char b[1200];
        printf("OPEN=%d\n", meter_busy());
        if (meter_busy() && read_file(METER_LAST, b, sizeof b) > 0) fputs(b, stdout);
        return 0;
    }
    if (!strcmp(c, "set") && argc > 3) {
        int pid = job_pid(), i = name_of(argv[2]);
        if (pid < 2) { puts("Meter: it is not open"); return 1; }
        if (i < 0 || choice_of(i, argv[3]) < 0) {
            static char t[13][20];
            int cur, n = i > 0 ? choices(NAMES[i].a, &cur, t) : 0;
            printf("Meter: %s can be", i < 0 ? "the name" : NAMES[i].name);
            for (int k = 0; i < 0 ? k < NNAMES : k < n; k++) printf("%s %s", k ? "," : "", i < 0 ? NAMES[k].name : t[k]);
            puts(i == 0 ? " lcr, volt, sweep, part" : "");
            return 2;
        }
        return tell(pid, argv[2], argv[3]);
    }
    if (!strcmp(c, "do") && argc > 2) {
        int pid = job_pid();
        if (pid < 2) { puts("Meter: it is not open"); return 1; }
        for (int d = 0; d < NDO; d++) if (!strcmp(argv[2], DO[d].name)) return tell(pid, "do", argv[2]);
        puts("Meter: do save, again, zoom-in, zoom-out");
        return 2;
    }
    if (!strcmp(c, "run")) return guard(argc > 2 ? mode_of(argv[2]) : -1);
    fprintf(stderr, "usage: dsomod meter lcr | sweep | part | volt | off | status | set NAME VALUE | do save|again|zoom-in|zoom-out | run [lcr|sweep|part|volt]\n");
    return 2;
}
