/* spec.c - dsomod's spectrum analyzer: settings, commands, the job's
 * start and stop (docs/SPECTRUM_ARCHITECTURE.md). The job itself is in
 * spec_job.c.
 *
 *   dsomod spectrum on|ch1|ch2|both|off    Math > Spectrum
 *   dsomod spectrum status                 the job, the last results
 *   dsomod spectrum set KEY VALUE ...      settings, in pairs (spec_set_key's table)
 *   dsomod spectrum get KEY | keys
 *   dsomod spectrum do ACTION [ARG]        peak, next, mkr-center, save, ... (spec_job.c)
 *   dsomod spectrum tap [SECONDS]          what phoenix's frames hold (diagnostics)
 *   dsomod spectrum bench [N ...]          FFT and drawing times on this CPU
 *   dsomod spectrum run [--bg]             the job, in the foreground
 *
 * Menu commands (dsomod spectrum set KEY VALUE | do ACTION) only write
 * the state file or append to the command file and poke the job with
 * SIGUSR1; they never use SCPI or wait (NATIVE_UI_INTEGRATION.md).
 */
#include "spec.h"
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

const char *const SPEC_MODE_NAMES[4] = { "off", "ch1", "ch2", "both" };
const char *const SPEC_APP_NAMES[APP_N] = { "spectrum", "tg", "emi", "vsa" };
const char *const SPEC_TM_NAMES[TM_N] = { "off", "write", "maxhold", "minhold", "average", "view" };
const char *const SPEC_VW_NAMES[VW_N] = { "spectrum", "waterfall", "density", "time", "peaks", "markers" };
const char *const SPEC_MS_NAMES[MS_N] = { "off", "chp", "obw", "xdb", "acpr", "harmonics", "noise", "imd",
                                          "phasenoise", "spurs" };
const char *const SPEC_PR_NAMES[PR_N] = { "fast", "balanced", "hires" };
const char *const SPEC_MK_NAMES[MK_N] = { "off", "normal", "delta", "fixed", "noise", "band" };
const char *const SPEC_TR_NAMES[TR_N] = { "free", "power", "mask", "peak" };
const char *const SPEC_SRC_NAMES[SRC_N] = { "live", "record", "file", "synthetic" };
const char *const SPEC_EMI_NAMES[EMI_N] = { "off", "a", "b", "c" };
const char *const SPEC_EL_NAMES[EL_N] = { "off", "classb", "classa", "file" };
const char *const SPEC_PAL_NAMES[PAL_N] = { "rainbow", "warm", "cool", "thermal", "viridis", "gray", "theme" };
const char *const SPEC_HL_NAMES[HL_N] = { "off", "numbers", "info" };
const char *const SPEC_TGM_NAMES[TGM_N] = { "ratio", "ch2" };

/* ------------------------------------------------------------- settings */
typedef struct {
    const char *key;
    char type;              /* i int, d double, s string, n name list (int) */
    size_t off;
    double lo, hi;
    const char *const *names; int nn;
} skey_t;

#define OFF(f) offsetof(spec_set_t, f)
#define I(k, f, lo, hi) { k, 'i', OFF(f), lo, hi, NULL, 0 }
#define D(k, f, lo, hi) { k, 'd', OFF(f), lo, hi, NULL, 0 }
#define N(k, f, tab, n) { k, 'n', OFF(f), 0, (n) - 1, tab, n }
static const skey_t KEYS[] = {
    N("MODE", mode, SPEC_MODE_NAMES, 4),
    N("APP", app, SPEC_APP_NAMES, APP_N),
    I("EXT", ext, 0, 1),
    D("CENTER", center, 0, 1e9),
    D("SPAN", span, 0, 1e9),
    D("RBW", rbw, 0, 1e9),
    D("VBW", vbw, 0, 1e4),
    N("WIN", win, SW_NAMES, SW_N),
    I("FFT", fftn, 0, 1 << 20),
    N("DET", det, SD_NAMES, SD_N),
    I("AVG", avg, 1, 1000),
    N("UNIT", unit, SU_NAMES, SU_N),
    D("RREF", rref, 1, 1e6),
    D("REF", ref, -200, 200),
    D("DBDIV", dbdiv, 0.1, 20),
    D("OFFSET", offset, -100, 100),
    N("VIEW", view, SPEC_VW_NAMES, VW_N),
    N("MEAS", meas, SPEC_MS_NAMES, MS_N),
    N("PROFILE", profile, SPEC_PR_NAMES, PR_N),
    N("SRC", src, SPEC_SRC_NAMES, SRC_N),
    I("DC", dc, 0, 2),
    N("TRIG", trig, SPEC_TR_NAMES, TR_N),
    D("TRIGLVL", trig_lvl, -300, 300),
    I("LIMIT", limit, 0, 1),
    I("LIMACT", limact, 0, LA_N - 1),
    I("CAL", cal, 0, 1),
    I("MKR", mkr, 1, SPEC_MARKERS),
    I("MKTABLE", mktable, 0, 1),
    I("MKTRACK", mk_track, 0, 1),
    I("AUTOACQ", autoacq, 0, 1),
    I("DETAIL", detail, 0, 1),
    N("HARM", harm, SPEC_HL_NAMES, HL_N),
    D("CHBW", chbw, 1, 1e9),
    D("ACSP", acsp, 1, 1e9),
    D("ACBW", acbw, 1, 1e9),
    D("OBWPCT", obwpct, 1, 99.99),
    D("XDB", xdb, 0.1, 100),
    D("THRESH", thresh, -300, 300),
    D("EXCURSION", excursion, 0.1, 60),
    D("DPERS", d_pers_ms, 10, 100000),
    I("DINF", d_inf, 0, 1),
    N("PALETTE", palette, SPEC_PAL_NAMES, PAL_N),
    I("DHI", d_hi, 1, 100),
    I("DLO", d_lo, 0, 99),
    I("DNL", d_nl, 0, 100),
    I("WFROWS", wf_rows, 1, 8),
    I("WFPAUSE", wf_pause, 0, 1),
    I("WFSEL", wf_sel, 0, SPEC_WF_ROWS - 1),
    D("TGSTART", tgstart, 1, 25e6),
    D("TGSTOP", tgstop, 1, 25e6),
    D("TGAMP", tgamp, 0.01, 10),
    I("TGPTS", tgpts, 3, SPEC_TG_MAX),
    I("TGLOG", tglog, 0, 1),
    N("TGMODE", tgmode, SPEC_TGM_NAMES, TGM_N),
    I("TGNORM", tgnorm, 0, 1),
    I("TGCONT", tgcont, 0, 1),
    N("EMI", emi, SPEC_EMI_NAMES, EMI_N),
    N("EMILIM", emilim, SPEC_EL_NAMES, EL_N),
    D("EMIMARGIN", emimargin, 0, 40),
    N("VFMT", vfmt, SV_NAMES, SV_N),
    D("VRATE", vrate, 1, 1e8),
    D("VALPHA", valpha, 0.05, 1),
    I("VLEN", vlen, 0, 100000),
    D("VFC", vfc, 0, 1e9),
    N("TRACE1", trace[0], SPEC_TM_NAMES, TM_N),
    N("TRACE2", trace[1], SPEC_TM_NAMES, TM_N),
    N("TRACE3", trace[2], SPEC_TM_NAMES, TM_N),
    N("TRACE4", trace[3], SPEC_TM_NAMES, TM_N),
#define MK(i) N("MK" #i "_MODE", mk_mode[i - 1], SPEC_MK_NAMES, MK_N), D("MK" #i "_F", mk_f[i - 1], 0, 1e9), \
              I("MK" #i "_REF", mk_ref[i - 1], 1, SPEC_MARKERS), I("MK" #i "_TRACE", mk_trace[i - 1], 1, SPEC_TRACES)
    MK(1), MK(2), MK(3), MK(4), MK(5), MK(6), MK(7), MK(8),
#undef MK
    { "CALNAME", 's', OFF(calname), 0, sizeof(((spec_set_t *)0)->calname), NULL, 0 },
    { "FILE", 's', OFF(file), 0, sizeof(((spec_set_t *)0)->file), NULL, 0 },
};
#define NKEYS ((int)(sizeof KEYS / sizeof *KEYS))

void spec_defaults(spec_set_t *s)
{
    memset(s, 0, sizeof *s);
    s->center = 50e6; s->span = 100e6;
    s->win = SW_BH4; s->det = SD_POS; s->avg = 8; s->unit = SU_DBM; s->rref = 50;
    s->ref = 10; s->dbdiv = 10; s->view = VW_SPEC; s->profile = PR_BAL; s->dc = 1;
    s->trace[0] = TM_WRITE;
    s->chbw = 1e6; s->acsp = 1e6; s->acbw = 1e6; s->obwpct = 99; s->xdb = 3;
    s->thresh = -80; s->excursion = 6;
    s->mkr = 1; s->autoacq = 1; s->detail = 1; s->harm = HL_INFO;
    for (int i = 0; i < SPEC_MARKERS; i++) { s->mk_ref[i] = 1; s->mk_trace[i] = 1; }
    s->d_pers_ms = 300; s->palette = PAL_RAINBOW; s->d_hi = 80; s->d_lo = 0; s->d_nl = 65;
    s->wf_rows = 1;
    s->tgstart = 1e3; s->tgstop = 20e6; s->tgamp = 1; s->tgpts = 101; s->tglog = 1;
    s->emi = EMI_B; s->emilim = EL_CLASSB; s->emimargin = 6;
    s->vfmt = SV_QPSK; s->vrate = 250e3; s->valpha = 0.35; s->vlen = 0;
}

static const skey_t *find_key(const char *k)
{
    for (int i = 0; i < NKEYS; i++) if (!strcasecmp(KEYS[i].key, k)) return &KEYS[i];
    return NULL;
}

int spec_key_desc(int i, char *out, size_t n)
{
    if (i < 0 || i >= NKEYS) return -1;
    const skey_t *k = &KEYS[i];
    size_t L = (size_t)snprintf(out, n, "%-10s", k->key);
    if (k->type == 'n')
        for (int j = 0; j < k->nn && L < n; j++) L += (size_t)snprintf(out + L, n - L, "%s%s", j ? "|" : " ", k->names[j]);
    else if (k->type == 's') snprintf(out + L, n - L, " text");
    else snprintf(out + L, n - L, " %g .. %g", k->lo, k->hi);
    return 0;
}

int spec_key_meta(int i, const char **key, char *type, double *lo, double *hi, const char *const **names, int *nn)
{
    if (i < 0 || i >= NKEYS) return -1;
    const skey_t *k = &KEYS[i];
    *key = k->key; *type = k->type; *lo = k->lo; *hi = k->hi; *names = k->names; *nn = k->nn;
    return 0;
}

int spec_keys(const char ***names)
{
    static const char *n[NKEYS];
    for (int i = 0; i < NKEYS; i++) n[i] = KEYS[i].key;
    *names = n;
    return NKEYS;
}

/* frequencies and levels may carry SI suffixes: 1.5M, 100k, 2G */
static int parse_num(const char *v, double *out)
{
    char *e;
    double d = strtod(v, &e);
    if (e == v) return -1;
    while (*e == ' ') e++;
    if (*e == 'k' || *e == 'K') { d *= 1e3; e++; }
    else if (*e == 'M') { d *= 1e6; e++; }
    else if (*e == 'G' || *e == 'g') { d *= 1e9; e++; }
    else if (*e == 'm') { d *= 1e-3; e++; }
    else if (*e == 'u') { d *= 1e-6; e++; }
    if (!isfinite(d)) return -1;
    *out = d;
    return 0;
}

/* SCREEN: what the analyzer shows, as one choice (Spectrum > Screen, the web
 * page's Screens): off, a view of the spectrum, or another app. It stands for
 * MODE, APP and VIEW; from off it starts on CH1. */
static const char *screen_name(const spec_set_t *s)
{
    return !s->mode ? "off" : s->app == APP_SPEC ? SPEC_VW_NAMES[s->view] : SPEC_APP_NAMES[s->app];
}

static int screen_set(spec_set_t *s, const char *v)
{
    while (*v == ' ') v++;
    if (!strcasecmp(v, "off")) { s->mode = 0; return 0; }
    int app = -1;
    for (int i = APP_SPEC + 1; i < APP_N; i++) if (!strcasecmp(v, SPEC_APP_NAMES[i])) app = i;
    for (int i = 0; i < VW_N; i++) if (!strcasecmp(v, SPEC_VW_NAMES[i])) { app = APP_SPEC; s->view = i; }
    if (app < 0) return -2;
    s->app = app;
    if (!s->mode) s->mode = SM_CH1;
    return 0;
}

/* another unit: the reference, the peak threshold and the trigger level stay
 * the same level, 100 dBuV = 0.1 Vrms. How many volts 0 dBFS is, is not known
 * here (the V/div): to and from dBFS they start at usual values. */
static double level_in(double l, int from, int to, double offset, double rref)
{
    l = spu_from_v2(to, spu_to_v2(from, l - (spu_is_log(from) ? offset : 0), rref, 1), rref, 1);
    if (!spu_is_log(to)) {                                   /* four digits are enough to read */
        double q = l > 0 ? pow(10, 3 - floor(log10(l))) : 1;
        return round(l * q) / q;
    }
    l = round((l + offset) * 100) / 100;
    return l < -300 ? -300 : l;
}

static void unit_set(spec_set_t *s, int unit)
{
    int old = s->unit;
    if (unit == old) return;
    s->unit = unit;
    double *lv[3] = { &s->ref, &s->thresh, &s->trig_lvl };
    static const double dbm[3] = { 10, -80, 0 }, dbfs[3] = { 0, -80, -20 };
    for (int i = 0; i < 3; i++) {
        int usual = old == SU_DBFS || (!spu_is_log(old) && *lv[i] <= 0);      /* no volts below 0 */
        if (unit == SU_DBFS) *lv[i] = dbfs[i];
        else *lv[i] = level_in(usual ? dbm[i] : *lv[i], usual ? SU_DBM : old, unit, usual ? 0 : s->offset, s->rref);
    }
    s->ref = s->ref > 200 ? 200 : s->ref < -200 ? -200 : s->ref;       /* the limits of REF in KEYS */
}

/* these two turn the analyzer on and off */
static int is_switch(const char *key) { return !strcasecmp(key, "MODE") || !strcasecmp(key, "SCREEN"); }

int spec_set_key(spec_set_t *s, const char *key, const char *val)
{
    const skey_t *k = find_key(key);
    if (!k) return strcasecmp(key, "SCREEN") ? -1 : screen_set(s, val);
    char *base = (char *)s + k->off;
    while (*val == ' ') val++;
    if (!strcmp(k->key, "UNIT")) {
        double d;
        int u = -1;
        for (int i = 0; i < k->nn; i++) if (!strcasecmp(val, k->names[i])) u = i;
        if (u < 0 && (parse_num(val, &d) || d < 0 || d >= SU_N)) return -2;
        unit_set(s, u < 0 ? (int)lround(d) : u);
        return 0;
    }
    if (k->type == 's') {
        size_t n = (size_t)k->hi;
        for (const char *p = val; *p; p++) if (*p == '/' || *p == '\n' || *p == '"') return -2;
        snprintf(base, n, "%s", val);
        return 0;
    }
    double d;
    if (k->type == 'n') {
        for (int i = 0; i < k->nn; i++)
            if (!strcasecmp(val, k->names[i])) { *(int *)base = i; return 0; }
    }
    if (parse_num(val, &d)) return -2;
    if (d < k->lo || d > k->hi) return -2;
    if (k->type == 'd') *(double *)base = d;
    else *(int *)base = (int)lround(d);
    return 0;
}

int spec_get_key(const spec_set_t *s, const char *key, char *out, size_t n)
{
    const skey_t *k = find_key(key);
    if (!k && !strcasecmp(key, "SCREEN")) { snprintf(out, n, "%s", screen_name(s)); return 0; }
    if (!k) return -1;
    const char *base = (const char *)s + k->off;
    if (k->type == 's') snprintf(out, n, "%s", base);
    else if (k->type == 'd') snprintf(out, n, "%.10g", *(const double *)base);
    else snprintf(out, n, "%d", *(const int *)base);
    return 0;
}

int spec_load(spec_set_t *s, const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    char line[160];
    while (fgets(line, sizeof line, f)) {
        char *e = strchr(line, '=');
        if (line[0] == '#' || !e) continue;
        *e = 0;
        char *v = e + 1;
        v[strcspn(v, "\r\n")] = 0;
        if (strcmp(line, "SCREEN")) spec_set_key(s, line, v);       /* it only repeats the others */
    }
    fclose(f);
    return 0;
}

int spec_save(const spec_set_t *s, const char *path)
{
    char tmp[96];
    snprintf(tmp, sizeof tmp, "%s.%d", path, (int)getpid());
    FILE *f = fopen(tmp, "w");
    if (!f) return -1;
    fprintf(f, "# dsomod spectrum analyzer settings (spec.c; docs/SPECTRUM_ARCHITECTURE.md)\n");
    for (int i = 0; i < NKEYS; i++) {
        char v[64];
        spec_get_key(s, KEYS[i].key, v, sizeof v);
        fprintf(f, "%s=%s\n", KEYS[i].key, v);
    }
    fprintf(f, "SCREEN=%s\n", screen_name(s));                      /* for the menu item */
    if (fclose(f) || rename(tmp, path)) { unlink(tmp); return -1; }
    return 0;
}

/* ------------------------------------------------------------- the job */
static int lock_busy(const char *path)
{
    int fd = open(path, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (fd < 0) return 0;
    int busy = flock(fd, LOCK_EX | LOCK_NB) && errno == EWOULDBLOCK;
    close(fd);
    return busy;
}

int spec_busy(void) { return lock_busy(SPEC_LOCK); }

static int job_pid(void)
{
    /* spec_job() writes it there before it reads the settings, so a setting
     * saved while the job starts is either read or kicked, never missed */
    FILE *f = fopen(SPEC_LOCK, "r");
    if (!f) return 0;
    int pid = 0;
    if (fscanf(f, "%d", &pid) != 1) pid = 0;
    fclose(f);
    return pid;
}

void spec_kick(void)
{
    int pid = job_pid();
    if (pid > 1 && spec_busy()) kill(pid, SIGUSR1);
}
#define kick spec_kick

void spec_close(void)
{
    spec_set_t s;
    if (!spec_busy()) return;
    spec_defaults(&s);
    if (!spec_load(&s, SPEC_STATE) && s.mode) spec_state_set("MODE", "0", NULL, 0);
    kick();
}

int spec_tg_busy(void)
{
    if (!spec_busy()) return 0;
    spec_set_t s;
    spec_defaults(&s);
    spec_load(&s, SPEC_STATE);
    return s.mode && s.app == APP_TG;
}

/* the state file: the settings of the running session (made from
 * spectrum.conf when the mode is turned on) */
static void state_init(spec_set_t *s)
{
    spec_defaults(s);
    if (spec_load(s, SPEC_STATE)) spec_load(s, SPEC_CONF);
}

int spec_state_set(const char *key, const char *val, char *msg, size_t ml)
{
    spec_set_t s;
    int fd = open(SPEC_STATE ".lock", O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (fd >= 0) flock(fd, LOCK_EX);
    state_init(&s);
    int ext = s.ext, r = spec_set_key(&s, key, val);
    /* Range chosen while the analyzer is off: it opens with the whole range
     * (the job does this itself when it runs, and knows the model's limit) */
    if (!r && s.ext != ext && !job_pid()) { s.span = 500e6; s.center = 250e6; }
    if (!r) r = spec_save(&s, SPEC_STATE) ? -3 : 0;
    if (fd >= 0) close(fd);
    if (msg) {
        if (r == -1) snprintf(msg, ml, "no setting %s", key);
        else if (r == -2) snprintf(msg, ml, "%s: bad value %s", key, val);
        else if (r == -3) snprintf(msg, ml, "cannot write " SPEC_STATE);
        else msg[0] = 0;
    }
    return r;
}

int spec_cmd(const char *line)
{
    int fd = open(SPEC_CMD, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    if (fd < 0) return -1;
    char b[160];
    int n = snprintf(b, sizeof b, "%s\n", line);
    int ok = write(fd, b, (size_t)n) == n;
    close(fd);
    return ok ? 0 : -1;
}

static int start_job(void)
{
    char self[256] = "/usr/bin/dsomod";
    ssize_t n = readlink("/proc/self/exe", self, sizeof self - 1);
    if (n > 0) self[n] = 0;
    fflush(stdout);
    pid_t p = fork();
    if (p < 0) return -1;
    if (p == 0) {
        setsid();
        if (fork() == 0) {
            int nul = open("/dev/null", O_RDWR);
            if (nul >= 0) { dup2(nul, 0); dup2(nul, 1); dup2(nul, 2); if (nul > 2) close(nul); }
            execl(self, "dsomod", "spectrum", "run", "--bg", (char *)NULL);
            _exit(127);
        }
        _exit(0);
    }
    waitpid(p, NULL, 0);
    return 0;
}

int spec_job(int bg);                       /* spec_job.c */
int spec_bench(int argc, char **argv);
int spec_tap(int seconds);

/* Math > Spectrum and Spectrum > Screen (SCREEN), Spectrum > Input (MODE:
 * off, CH1, CH2, CH1+CH2).
 * Returns at once. */
static int spec_switch_key(const char *key, const char *v)
{
    char msg[96];
    if (!feature_on("SPECTRUM")) { puts("Spectrum: the SPECTRUM feature is off (dsomod feature)"); return 1; }
    if (spec_state_set(key, v, msg, sizeof msg)) { printf("Spectrum: %s\n", msg); return 2; }
    spec_set_t s;
    state_init(&s);
    if (!s.mode) {
        kick();
        puts("Spectrum off");
        return 0;
    }
    view_take(VIEW_SPECTRUM);
    if (spec_busy()) kick();
    else if (!scpi_available()) { spec_state_set("MODE", "0", NULL, 0); puts("Spectrum: phoenix's SCPI hook is not running"); return 1; }
    else if (start_job()) { spec_state_set("MODE", "0", NULL, 0); puts("Spectrum: cannot start"); return 1; }
    static const char *const what[VW_N] = { "Spectrum", "Waterfall", "Density", "Time", "Peak table", "Marker table" };
    static const char *const apps[APP_N] = { "", "Tracking generator", "EMI pre-scan", "VSA" };
    printf("%s %s: knobs = span, centre, level; menu: Apps > Spectrum\n",
           s.app == APP_SPEC ? what[s.view] : apps[s.app],
           s.mode == SM_BOTH ? "CH1+CH2" : s.mode == SM_CH1 ? "CH1" : "CH2");
    return 0;
}

int spec_switch(const char *v) { return spec_switch_key("MODE", v); }

static int do_action(const char *act, const char *arg)
{
    char line[128];
    snprintf(line, sizeof line, "%s%s%s", act, arg ? " " : "", arg ? arg : "");
    if (!spec_busy()) { puts("Spectrum is off (Math > Spectrum)"); return 1; }
    if (spec_cmd(line)) { puts("Spectrum: cannot write " SPEC_CMD); return 1; }
    kick();
    return 0;                           /* the job answers with a toast when it has news */
}

int spec_post(const char *key, const char *val, char *msg, size_t ml)
{
    if (is_switch(key)) {
        int r = spec_state_set(key, val, msg, ml);
        if (r) return r;
        spec_set_t s;
        state_init(&s);
        if (s.mode) view_take(VIEW_SPECTRUM);
        if (s.mode && !spec_busy() && start_job()) { snprintf(msg, ml, "cannot start the job"); return -3; }
        kick();
        return 0;
    }
    if (!strcasecmp(key, "do")) {
        if (!spec_busy()) { snprintf(msg, ml, "spectrum is off"); return -3; }
        if (spec_cmd(val)) { snprintf(msg, ml, "cannot write " SPEC_CMD); return -3; }
        kick();
        msg[0] = 0;
        return 0;
    }
    int r = spec_state_set(key, val, msg, ml);
    if (!r) kick();
    return r;
}

static void print_last(void)
{
    FILE *f = fopen(SPEC_LAST, "r");
    if (!f) return;
    char line[256];
    while (fgets(line, sizeof line, f)) if (strncmp(line, "PID=", 4) && line[0] != '#') fputs(line, stdout);
    fclose(f);
}

int cmd_spectrum(int argc, char **argv)
{
    const char *c = argc > 1 ? argv[1] : "status";
    if (!strcmp(c, "on") || !strcmp(c, "ch1")) return spec_switch("1");
    if (!strcmp(c, "ch2")) return spec_switch("2");
    if (!strcmp(c, "both")) return spec_switch("3");
    if (!strcmp(c, "off")) return spec_switch("0");
    if (!strcmp(c, "status")) {
        spec_set_t s;
        state_init(&s);
        printf("spectrum: %s%s\n", SPEC_MODE_NAMES[s.mode & 3], spec_busy() ? " (job running)" : "");
        print_last();
        return 0;
    }
    if (!strcmp(c, "keys")) {
        for (int i = 0; i < NKEYS; i++) {
            char d[256];
            spec_key_desc(i, d, sizeof d);
            puts(d);
        }
        return 0;
    }
    if (!strcmp(c, "set") && argc > 3) {
        /* pairs; the ones that turn it on or off last, with the rest in place */
        char msg[96];
        int sw = 0;
        if (argc % 2) { fprintf(stderr, "spectrum: set takes pairs: KEY VALUE [KEY VALUE ...]\n"); return 2; }
        for (int i = 2; i < argc; i += 2) {
            if (is_switch(argv[i])) { sw = 1; continue; }
            if (spec_state_set(argv[i], argv[i + 1], msg, sizeof msg)) { fprintf(stderr, "spectrum: %s\n", msg); return 2; }
        }
        for (int i = 2; i < argc && sw; i += 2)
            if (is_switch(argv[i]) && spec_switch_key(argv[i], argv[i + 1])) return 1;
        if (!sw) kick();
        return 0;
    }
    if (!strcmp(c, "get") && argc > 2) {
        spec_set_t s;
        state_init(&s);
        char v[64];
        if (spec_get_key(&s, argv[2], v, sizeof v)) { fprintf(stderr, "spectrum: no setting %s\n", argv[2]); return 2; }
        puts(v);
        return 0;
    }
    if (!strcmp(c, "do") && argc > 2) return do_action(argv[2], argc > 3 ? argv[3] : NULL);
    if (!strcmp(c, "tap")) return spec_tap(argc > 2 ? atoi(argv[2]) : 3);
    if (!strcmp(c, "bench")) return spec_bench(argc - 1, argv + 1);
    if (!strcmp(c, "run")) return spec_job(argc > 2 && !strcmp(argv[2], "--bg"));
    fprintf(stderr,
            "usage: dsomod spectrum on|ch1|ch2|both|off | status | keys | set KEY VALUE ... | get KEY\n"
            "       | do ACTION [ARG] | tap [SECONDS] | bench [N ...] | run [--bg]\n");
    return 2;
}
