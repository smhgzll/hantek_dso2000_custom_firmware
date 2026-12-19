/* curve.c - Wave Gen > Curve Tracer (experimental feature CURVE,
 * docs/EXPERIMENTAL.md#curve-tracer): the current against the voltage of a
 * two-lead part, with the D models' own signal generator and one resistor.
 *
 * Wiring: the generator's output to CH1 and to the part's first lead; the
 * part's second lead to CH2 and through a resistor R (Wave Gen > Curve R) to
 * ground. The voltage across the part is CH1 - CH2, its current CH2 / R.
 *
 *   dsomod curve start | stop | status
 *   dsomod curve r OHMS          10, 100, 1000 or 10000 (Curve R)
 *   dsomod curve run [-r OHMS] [-n COUNT] [-o FILE.csv]
 *                                in the foreground, the values on stdout
 *
 * The job reads every setting it changes first and puts it back at the end
 * (as bode.c): the generator to a 100 Hz sine and on (amplitude and offset
 * stay as set in Wave Gen: they set the voltage range), 2 ms/div and 4K
 * memory (2.8 periods), both channels on, DC, offsets 0, trigger on CH1.
 * Then, about every 1.5 s, a record (wave.c) gives the curve: the samples
 * of the rising and the falling halves of the generator's sine, each
 * averaged in 100 voltage bins, drawn in the wave area (overlay graph
 * panel; Bode Plot uses it too, so only one of them runs). V/div follows
 * both signals (2 to 7 divisions, not clipped). Turned off with a USB stick
 * in, the last curve goes to /mnt/udisk/dsomod_curve_NNN.csv.
 *
 * The menu's command only starts the job or signals it: it must not use
 * SCPI or wait (NATIVE_UI_INTEGRATION.md).
 */
#include "dsomod.h"
#include "overlay.h"
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define CURVE_CONF  CONF_DIR "/curve.conf"     /* R (Curve R) */
#define CURVE_STATE "/tmp/dsomod-curve.state"  /* SHOWN (what Curve Tracer shows), PID */
#define CURVE_LAST  "/tmp/dsomod-curve.last"   /* the last result, for status */
#define CURVE_LOCK  "/tmp/dsomod-curve.lock"
#define CURVE_HZ    100.0
#define CURVE_TB    2e-3
#define NB          100                        /* voltage bins of each half */
#define CODES_DIV   25.0
#define CLIP        124
#define GX          10                         /* plot grid */
#define GY          8

static const int RS[] = { 10, 100, 1000, 10000 };
#define NRS ((int)(sizeof RS / sizeof *RS))

static volatile sig_atomic_t g_stop, g_kick;
static void on_stop(int s) { (void)s; g_stop = 1; }
static void on_kick(int s) { (void)s; g_kick = 1; }

static long now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static void nap_ms(long ms)                     /* ends early on a signal */
{
    long end = now_ms() + ms;
    while (!g_stop && !g_kick) {
        long left = end - now_ms();
        if (left <= 0) break;
        struct timespec t = { 0, (left > 100 ? 100 : left) * 1000000L };
        nanosleep(&t, NULL);
    }
}

/* ------------------------------------------------------------- SCPI */
static int ask(const char *cmd, char *out, size_t n)    /* trimmed answer; 0 ok */
{
    char *a = NULL;
    size_t len = 0;
    out[0] = 0;
    int rc = scpi_call(cmd, strlen(cmd), &a, &len, 5000);
    if (rc) return rc;
    while (len && (a[len - 1] == '\n' || a[len - 1] == '\r' || a[len - 1] == ' ')) len--;
    if (len >= n) len = n - 1;
    if (a) memcpy(out, a, len);
    out[len] = 0;
    free(a);
    return len ? 0 : SCPI_FAIL;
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
    int rc = scpi_call(cmd, strlen(cmd), &a, &len, 5000);
    free(a);
    return rc;
}

static const char *const SAVED[] = {
    ":ACQuire:POINts", ":ACQuire:TYPE", ":CHANnel1:DISPlay", ":CHANnel2:DISPlay",
    ":CHANnel1:SCALe", ":CHANnel2:SCALe", ":CHANnel1:OFFSet", ":CHANnel2:OFFSet",
    ":CHANnel1:COUPling", ":CHANnel2:COUPling",
    ":TIMebase:SCALe", ":TRIGger:SWEep", ":TRIGger:EDGe:SOURce", ":TRIGger:EDGe:LEVel",
    ":DDS:TYPE", ":DDS:FREQ", ":DDS:WAVE:MODE", ":DDS:BURSt:SWITch", ":DDS:SWITch", ":RUNning",
};
#define NSAVED ((int)(sizeof SAVED / sizeof *SAVED))
static char g_saved[NSAVED][40];

static int save_settings(char *err, size_t el)
{
    for (int i = 0; i < NSAVED; i++) {
        char q[48];
        snprintf(q, sizeof q, "%s?", SAVED[i]);
        int rc = ask(q, g_saved[i], sizeof g_saved[i]);
        if (rc) { snprintf(err, el, "no answer to %s (%s)", q, scpi_strerror(rc)); return -1; }
    }
    settings_lent(1);
    return 0;
}

static void restore_settings(void)
{
    for (int i = 0; i < NSAVED; i++)
        if (g_saved[i][0] && !dds_off(SAVED[i], g_saved[i])) setf("%s %s", SAVED[i], g_saved[i]);
    settings_lent(0);
}

/* ------------------------------------------------------------- state */
static int read_r(void)
{
    conf_t c = {0};
    conf_load(&c, CURVE_CONF);
    long r = conf_int(&c, "R", 100);
    for (int i = 0; i < NRS; i++) if (RS[i] == r) return (int)r;
    return 100;
}

static int state_int(const char *k)
{
    conf_t c = {0};
    if (conf_load(&c, CURVE_STATE)) return 0;
    return (int)conf_int(&c, k, 0);
}

static void state_write(int shown, int pid)
{
    char tmp[64];
    snprintf(tmp, sizeof tmp, "%s.%d", CURVE_STATE, (int)getpid());
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    fprintf(f, "# dsomod curve tracer (curve.c)\nSHOWN=%d\nPID=%d\n", shown, pid);
    if (fclose(f) || rename(tmp, CURVE_STATE)) unlink(tmp);
}

static int curve_alive(void)
{
    int fd = open(CURVE_LOCK, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (fd < 0) return 0;
    int busy = flock(fd, LOCK_EX | LOCK_NB) && errno == EWOULDBLOCK;
    close(fd);
    return busy;
}

int curve_busy(void) { return curve_alive(); }  /* bode.c: the generator and the graph are taken */

/* ------------------------------------------------------------- the curve */
typedef struct {
    int    nb[2];                               /* bins with samples: 0 rising, 1 falling */
    double v[2][NB], i[2][NB];                  /* their mean voltage and current */
    double vmin, vmax, imin, imax;
    double g, r2;                               /* least squares I = g V + b; r2 its fit */
    int    clipped, n, r;
} curve_t;

/* the volts of channel c's samples */
static void to_volts(const rec_t *r, int c, double *out)
{
    double k = r->vdiv[c] / CODES_DIV;
    for (int i = 0; i < r->n; i++) out[i] = (r->x[c][i] - r->off[c]) * k;
}

static void curve_compute(const rec_t *rec, int R, curve_t *c)
{
    int n = rec->n;
    memset(c, 0, sizeof *c);
    c->n = n; c->r = R;
    double *v1 = malloc(n * sizeof *v1), *v2 = malloc(n * sizeof *v2);
    if (!v1 || !v2) { free(v1); free(v2); return; }
    to_volts(rec, 0, v1);
    to_volts(rec, 1, v2);
    for (int i = 0; i < n; i++)
        for (int ch = 0; ch < 2; ch++) if (rec->x[ch][i] >= CLIP || rec->x[ch][i] <= -CLIP) c->clipped = 1;
    c->vmin = c->imin = 1e300; c->vmax = c->imax = -1e300;
    double sv = 0, si = 0, svv = 0, sii = 0, svi = 0;
    for (int k = 0; k < n; k++) {
        double v = v1[k] - v2[k], cur = v2[k] / R;
        if (v < c->vmin) c->vmin = v;
        if (v > c->vmax) c->vmax = v;
        if (cur < c->imin) c->imin = cur;
        if (cur > c->imax) c->imax = cur;
        sv += v; si += cur; svv += v * v; sii += cur * cur; svi += v * cur;
    }
    double cvv = svv / n - (sv / n) * (sv / n), cii = sii / n - (si / n) * (si / n), cvi = svi / n - (sv / n) * (si / n);
    c->g = cvv > 0 ? cvi / cvv : 0;
    c->r2 = cvv > 0 && cii > 0 ? cvi * cvi / (cvv * cii) : 0;
    /* rising or falling: the generator's slope over +-h samples (h: a 50th
     * of a period); flat parts (the tops) count for neither */
    int h = (int)(rec->fs / CURVE_HZ / 50);
    if (h < 1) h = 1;
    static double sv2[2][NB], si2[2][NB];
    static int cnt[2][NB];
    memset(sv2, 0, sizeof sv2); memset(si2, 0, sizeof si2); memset(cnt, 0, sizeof cnt);
    double span = c->vmax - c->vmin;
    for (int k = h; k < n - h && span > 0; k++) {
        double d = v1[k + h] - v1[k - h];
        if (d == 0) continue;
        int half = d > 0 ? 0 : 1, b = (int)((v1[k] - v2[k] - c->vmin) / span * NB);
        if (b >= NB) b = NB - 1;
        if (b < 0) b = 0;
        sv2[half][b] += v1[k] - v2[k]; si2[half][b] += v2[k] / R; cnt[half][b]++;
    }
    for (int half = 0; half < 2; half++)
        for (int b = 0; b < NB; b++)
            if (cnt[half][b]) {
                int j = c->nb[half]++;
                c->v[half][j] = sv2[half][b] / cnt[half][b];
                c->i[half][j] = si2[half][b] / cnt[half][b];
            }
    free(v1); free(v2);
}

/* the voltage at which the curve (both halves together) first reaches
 * current ik: going up from 0 V for ik > 0, down for ik < 0; 0 if never */
static int volt_at(const curve_t *c, double ik, double *vo)
{
    double v[2 * NB], i[2 * NB];
    int m = 0;
    for (int half = 0; half < 2; half++)
        for (int j = 0; j < c->nb[half]; j++) { v[m] = c->v[half][j]; i[m] = c->i[half][j]; m++; }
    /* sort by voltage (insertion: at most 200) */
    for (int a = 1; a < m; a++) {
        double tv = v[a], ti = i[a];
        int b = a - 1;
        while (b >= 0 && v[b] > tv) { v[b + 1] = v[b]; i[b + 1] = i[b]; b--; }
        v[b + 1] = tv; i[b + 1] = ti;
    }
    if (ik > 0) {
        for (int a = 1; a < m; a++)
            if (v[a] > 0 && i[a - 1] < ik && i[a] >= ik) { *vo = v[a - 1] + (ik - i[a - 1]) / (i[a] - i[a - 1]) * (v[a] - v[a - 1]); return 1; }
    } else {
        for (int a = m - 1; a > 0; a--)
            if (v[a - 1] < 0 && i[a] > ik && i[a - 1] <= ik) { *vo = v[a] + (ik - i[a]) / (i[a - 1] - i[a]) * (v[a - 1] - v[a]); return 1; }
    }
    return 0;
}

static void fmt_i(char *b, size_t n, double a)  /* current with its unit */
{
    double x = fabs(a);
    if (x < 1e-9) snprintf(b, n, "0");
    else if (x >= 1) snprintf(b, n, "%.3g A", a);
    else if (x >= 1e-3) snprintf(b, n, "%.3g mA", a * 1e3);
    else snprintf(b, n, "%.3g uA", a * 1e6);
}

static void fmt_r(char *b, size_t n, double r)
{
    if (r >= 1e6) snprintf(b, n, "%.4g Mohm", r / 1e6);
    else if (r >= 1e3) snprintf(b, n, "%.4g kohm", r / 1e3);
    else snprintf(b, n, "%.4g ohm", r);
}

/* lines 1 and 2 of the box: the ranges, then what the curve looks like */
static void describe(const curve_t *c, char *l1, char *l2, size_t n)
{
    char a[24], b[24];
    fmt_i(a, sizeof a, c->imin); fmt_i(b, sizeof b, c->imax);
    snprintf(l1, n, "V %+.3g..%+.3g  I %.9s..%.9s", c->vmin, c->vmax, a, b);
    double ipk = fmax(fabs(c->imin), fabs(c->imax));
    if (c->r2 > 0.998 && c->g > 0) {
        fmt_r(a, sizeof a, 1 / c->g);
        snprintf(l2, n, "linear: %s", a);
        return;
    }
    /* a knee: where the current reaches 1 mA (or a tenth of its peak) */
    double ik = ipk >= 2e-3 ? 1e-3 : ipk / 10, vf, vr;
    int f = ipk > 0 && volt_at(c, ik, &vf), r = ipk > 0 && volt_at(c, -ik, &vr);
    fmt_i(a, sizeof a, ik);
    if (f && r) snprintf(l2, n, "%.10s at %+.3f V and %+.3f V", a, fmax(-99, fmin(99, vf)), fmax(-99, fmin(99, vr)));
    else if (f) snprintf(l2, n, "%.10s at %+.3f V", a, fmax(-99, fmin(99, vf)));
    else if (r) snprintf(l2, n, "-%.10s at %+.3f V", a, fmax(-99, fmin(99, vr)));
    else snprintf(l2, n, "no current: open, or a smaller Curve R");
}

static double nice_up(double v)                 /* the 1-2-5 step at or above v */
{
    if (!(v > 0)) return 1;
    double d = pow(10, floor(log10(v)));
    double m = v / d;
    return (m <= 1.0001 ? 1 : m <= 2.0001 ? 2 : m <= 5.0001 ? 5 : 10) * d;
}

/* the 1-2-2.5-5 step at or above v (labels go on every second line) */
static double axis_step(double v)
{
    double d = pow(10, floor(log10(v)));
    double m = v / d;
    return (m <= 1.0001 ? 1 : m <= 2.0001 ? 2 : m <= 2.5001 ? 2.5 : m <= 5.0001 ? 5 : 10) * d;
}

/* an axis of div steps from lo that holds a..b (and 0) */
static void axis(double a, double b, int div, double *lo, double *step)
{
    if (a > 0) a = 0;
    if (b < 0) b = 0;
    if (b - a <= 0) b = a + 1e-6;
    double s = axis_step((b - a) / div);
    for (int k = 0; k < 8; k++) {
        double l = floor(a / s + 1e-9) * s;
        if (l + div * s >= b - 1e-12) { *lo = l + 0.0; *step = s; return; }
        s = axis_step(s * 1.01);
    }
    *lo = floor(a / s) * s; *step = s;
}

static uint16_t map01(double v)                 /* 0..1 -> 0..65535 */
{
    if (v < 0) v = 0;
    if (v > 1) v = 1;
    return (uint16_t)(v * 65535 + 0.5);
}

static void plot(ovl_t *o, const curve_t *c, int R, const char *l1, const char *l2, uint32_t col2)
{
    if (!o) return;
    ovl_panel_t *q = ovl_begin(o, OVL_P_GRAPH);
    uint32_t seq = q->seq;
    memset(q, 0, sizeof *q);
    q->seq = seq;
    char rr[24];
    fmt_r(rr, sizeof rr, R);
    ovl_line(q, 0, ovl_col(OC_TITLE), "Curve tracer  R %s  %.0f Hz   I against V", rr, CURVE_HZ);
    ovl_line(q, 1, ovl_col(OC_TEXT2), "%s", l1);
    ovl_line(q, 2, col2, "%s", l2);
    q->style = OVL_ST_TITLE | OVL_ST_PROP;
    q->x = 8; q->y = 8; q->w = 984; q->h = 988;          /* the whole wave area, phoenix's row of measurements too */
    q->box = OVL_BOX_SOLID; q->box_rgb = ovl_col(OC_BOX); q->frame_rgb = ovl_col(OC_FRAME); q->grid_rgb = ovl_col(OC_GRID);
    q->grid_x = GX; q->grid_y = GY;
    q->ttl = 30; q->show = 1;
    if (!c || (!c->nb[0] && !c->nb[1])) { ovl_end(o, OVL_P_GRAPH); return; }
    double vlo, vst, ilo, ist;
    axis(c->vmin, c->vmax, GX, &vlo, &vst);
    axis(c->imin, c->imax, GY, &ilo, &ist);
    double vhi = vlo + GX * vst, ihi = ilo + GY * ist;
    const uint32_t COL[2] = { ovl_col(OC_S1), ovl_col(OC_S2) };     /* rising, falling */
    for (int half = 0; half < 2; half++) {
        int m = c->nb[half] > OVL_PTS ? OVL_PTS : c->nb[half];
        q->series[half].rgb = COL[half];
        for (int j = 0; j < m; j++) {
            q->series[half].x[j] = map01((c->v[half][j] - vlo) / (vhi - vlo));
            q->series[half].y[j] = map01((ihi - c->i[half][j]) / (ihi - ilo));
        }
        q->series[half].n = (uint16_t)m;
    }
    /* the axes through 0 */
    q->series[2].rgb = q->series[3].rgb = ovl_col(OC_DIM);
    q->series[2].x[0] = 0; q->series[2].x[1] = 65535;
    q->series[2].y[0] = q->series[2].y[1] = map01(ihi / (ihi - ilo));
    q->series[3].y[0] = 0; q->series[3].y[1] = 65535;
    q->series[3].x[0] = q->series[3].x[1] = map01(-vlo / (vhi - vlo));
    q->series[2].n = q->series[3].n = 2;
    q->nseries = 4;
    /* labels: volts along the bottom (odd lines, away from the corner),
     * current on the left */
    int k = 0;
    double iu = fmax(fabs(ilo), fabs(ihi)) >= 1e-3 ? 1e3 : 1e6;
    for (int g = 1; g < GX && k < OVL_LABELS; g += 2, k++) {
        q->label[k].x = map01(g / (double)GX); q->label[k].y = 65535; q->label[k].rgb = ovl_col(OC_AXIS);
        char t[32];
        snprintf(t, sizeof t, "%gV", (vlo + g * vst) + 0.0);
        snprintf(q->label[k].text, sizeof q->label[k].text, "%.11s", t);
    }
    for (int g = 0; g <= GY && k < OVL_LABELS; g += 2, k++) {
        q->label[k].x = 0; q->label[k].y = map01(g / (double)GY); q->label[k].rgb = ovl_col(OC_AXIS);
        char t[32];
        snprintf(t, sizeof t, "%g%s", (ihi - g * ist) * iu + 0.0, iu == 1e3 ? "mA" : "uA");
        snprintf(q->label[k].text, sizeof q->label[k].text, "%.11s", t);
    }
    q->nlabels = (uint8_t)k;
    ovl_end(o, OVL_P_GRAPH);
}

static int write_csv(const char *path, const curve_t *c)
{
    FILE *f = fopen(path, "w");
    if (!f) return -1;
    fprintf(f, "voltage (V),current (A),half\r\n");
    for (int half = 0; half < 2; half++)
        for (int j = 0; j < c->nb[half]; j++)
            fprintf(f, "%.5g,%.5g,%s\r\n", c->v[half][j], c->i[half][j], half ? "falling" : "rising");
    fflush(f);
    fsync(fileno(f));
    return fclose(f);
}

static int next_csv(char *path, size_t n)
{
    for (int i = 1; i < 1000; i++) {
        snprintf(path, n, USB_ROOT "/dsomod_curve_%03d.csv", i);
        if (!file_exists(path)) return 0;
    }
    return -1;
}

static void write_last(const char *l0, const char *l1, const char *l2)
{
    char tmp[64];
    snprintf(tmp, sizeof tmp, "%s.%d", CURVE_LAST, (int)getpid());
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    fprintf(f, "# dsomod curve tracer: the last result (curve.c)\nTIME=%ld\nLINE0=%s\nLINE1=%s\nLINE2=%s\n",
            (long)time(NULL), l0, l1, l2);
    if (fclose(f) || rename(tmp, CURVE_LAST)) unlink(tmp);
}

/* new V/div for a channel, or 0 if it fits: 2..7 divisions, not clipped */
static double rescale(const int8_t *x, int n, double vdiv, double lo, double hi)
{
    int mn = 127, mx = -128;
    for (int i = 0; i < n; i++) { if (x[i] < mn) mn = x[i]; if (x[i] > mx) mx = x[i]; }
    double pp = (mx - mn) / CODES_DIV, want = vdiv;
    if (mx >= CLIP || mn <= -CLIP) want = nice_up(vdiv * 2.01);
    else if (pp > 7) want = nice_up(vdiv * pp / 5);
    else if (pp < 2) want = nice_up(vdiv * (pp > 0.2 ? pp : 0.2) / 5);
    if (want < lo) want = lo;
    if (want > hi) want = hi;
    return fabs(want - vdiv) > vdiv * 0.01 ? want : 0;
}

/* ------------------------------------------------------------- the job */
static int job(int fixed_r, int count, int bg, const char *out)
{
    int lk = open(CURVE_LOCK, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (lk < 0 || flock(lk, LOCK_EX | LOCK_NB)) {
        if (!bg) fprintf(stderr, "curve: the curve tracer runs; dsomod curve stop first\n");
        return 1;
    }
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_stop;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
    sa.sa_handler = on_kick;
    sigaction(SIGUSR1, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);
    if (bg) state_write(1, (int)getpid());
    ovl_t *o = ovl_map();
    char err[160] = "", l1[OVL_COLS] = "", l2[OVL_COLS] = "", l0[OVL_COLS];
    int R = fixed_r ? fixed_r : read_r();
    plot(o, NULL, R, "reading the settings ...", "", ovl_col(OC_TEXT));
    const char *who = view_wait(VIEW_CURVE, VIEW_WAIT_MS);
    if (who) snprintf(err, sizeof err, "%s is still closing", who);
    else plot(o, NULL, R, "reading the settings ...", "", ovl_col(OC_TEXT));   /* (a closing one hid the panel) */
    if (who || save_settings(err, sizeof err)) {
        plot(o, NULL, R, who ? "try again" : "phoenix does not answer", err, ovl_col(OC_ERR));
        if (bg) { toast_post(who ? "Curve tracer: another screen is still closing" : "Curve tracer: phoenix does not answer"); state_write(0, 0); }
        else fprintf(stderr, "curve: %s\n", err);
        close(lk);
        return 1;
    }
    double p1 = 1, p2 = 1;
    char pa[24];
    if (!ask(":CHANnel1:PROBe?", pa, sizeof pa)) p1 = atof(pa) > 0 ? atof(pa) : 1;
    if (!ask(":CHANnel2:PROBe?", pa, sizeof pa)) p2 = atof(pa) > 0 ? atof(pa) : 1;
    double lo[2] = { 0.002 * p1, 0.002 * p2 }, hi[2] = { 10 * p1, 10 * p2 };
    setf(":RUNning ON");
    setf(":ACQuire:POINts 4000");
    setf(":ACQuire:TYPE NORMal");
    setf(":CHANnel1:DISPlay ON"); setf(":CHANnel2:DISPlay ON");
    setf(":CHANnel1:COUPling DC"); setf(":CHANnel2:COUPling DC");
    setf(":CHANnel1:OFFSet 0"); setf(":CHANnel2:OFFSet 0");
    setf(":TIMebase:SCALe %g", CURVE_TB);
    setf(":TRIGger:SWEep AUTO"); setf(":TRIGger:EDGe:SOURce CHANnel1");
    setf(":DDS:WAVE:MODE OFF"); setf(":DDS:BURSt:SWITch OFF");      /* no modulation, no burst */
    setf(":DDS:TYPE SINE"); setf(":DDS:FREQ %g", CURVE_HZ); setf(":DDS:SWITch ON");
    double level = 0;
    if (!ask(":DDS:OFFSet?", pa, sizeof pa)) level = atof(pa);
    setf(":TRIGger:EDGe:LEVel %g", level);
    double vdiv[2] = { atof(g_saved[4]), atof(g_saved[5]) };
    for (int c = 0; c < 2; c++) if (vdiv[c] < lo[c] || vdiv[c] > hi[c]) vdiv[c] = c ? 0.5 * p2 : 1 * p1;
    setf(":CHANnel1:SCALe %g", vdiv[0]); setf(":CHANnel2:SCALe %g", vdiv[1]);

    static curve_t cur;
    int have = 0, done = 0;
    while (!g_stop && (count <= 0 || done < count)) {
        g_kick = 0;
        if (!fixed_r) R = read_r();
        nap_ms(have ? 1500 : 600);
        if (g_stop) break;
        if (g_kick) continue;                   /* (Curve R changed: again at once) */
        rec_t r;
        if (wave_record(&r, err, sizeof err)) {
            plot(o, have ? &cur : NULL, R, "cannot read the record", err, ovl_col(OC_ERR));
            nap_ms(1500);
            continue;
        }
        if (!r.x[0] || !r.x[1]) { wave_record_free(&r); plot(o, NULL, R, "CH1 and CH2 must both be on", "", ovl_col_or(OC_WARN, 0xf2c94c)); continue; }
        double nv[2];
        for (int c = 0; c < 2; c++) nv[c] = rescale(r.x[c], r.n, r.vdiv[c], lo[c], hi[c]);
        if (nv[0] || nv[1]) {                   /* a new V/div: a fresh record first */
            wave_record_free(&r);
            for (int c = 0; c < 2; c++) if (nv[c]) setf(":CHANnel%d:SCALe %g", c + 1, nv[c]);
            continue;
        }
        curve_t c;
        curve_compute(&r, R, &c);
        wave_record_free(&r);
        describe(&c, l1, l2, sizeof l1);
        uint32_t col = ovl_col(OC_OK);
        if (c.clipped) { snprintf(l2, sizeof l2, "clipped: the V/div is at its limit"); col = ovl_col(OC_ERR); }
        plot(o, &c, R, l1, l2, col);
        char rr[24];
        fmt_r(rr, sizeof rr, R);
        snprintf(l0, sizeof l0, "curve tracer, R %s", rr);
        write_last(l0, l1, l2);
        cur = c; have = 1; done++;
        if (!bg) { printf("%s\n%s\n\n", l1, l2); fflush(stdout); }
    }
    restore_settings();
    if (o) ovl_hide(o, OVL_P_GRAPH);
    char path[96] = "";
    if (have && out && out[0]) {
        if (write_csv(out, &cur)) fprintf(stderr, "curve: cannot write %s\n", out);
    } else if (have && bg && usb_mounted() && !next_csv(path, sizeof path)) {
        char m[128];
        if (write_csv(path, &cur)) snprintf(m, sizeof m, "Curve tracer off; cannot write %s", path);
        else { sync(); snprintf(m, sizeof m, "Curve tracer off; saved %s", path + sizeof USB_ROOT); }
        toast_post(m);
    }
    if (bg) state_write(0, 0);
    close(lk);
    return 0;
}

/* ------------------------------------------------------------- commands */
void curve_close(void)
{
    int pid = state_int("PID");
    if (curve_alive()) { if (pid > 1) kill(pid, SIGTERM); state_write(0, pid); }
    else if (state_int("SHOWN")) { state_write(0, 0); ovl_t *o = ovl_map(); if (o) ovl_hide(o, OVL_P_GRAPH); }
}

static int start(void)
{
    if (curve_alive()) { puts("Curve tracer: on"); return 0; }
    char model[32];
    if (model_no_gen(model, sizeof model)) {
        state_write(0, 0);
        printf("Curve tracer: the %s has no signal generator (D models only)\n", model);
        return 1;
    }
    if (!scpi_available()) { state_write(0, 0); puts("Curve tracer: phoenix's SCPI hook is not running"); return 1; }
    view_take(VIEW_CURVE);                       /* (the graph panel is ours now) */
    char self[256] = "/usr/bin/dsomod";
    ssize_t n = readlink("/proc/self/exe", self, sizeof self - 1);
    if (n > 0) self[n] = 0;
    state_write(1, 0);                           /* (the item shows On at once) */
    fflush(stdout);
    pid_t p = fork();
    if (p < 0) { state_write(0, 0); puts("Curve tracer: cannot start"); return 1; }
    if (p == 0) {
        setsid();
        if (fork() == 0) {
            int nul = open("/dev/null", O_RDWR);
            if (nul >= 0) { dup2(nul, 0); dup2(nul, 1); dup2(nul, 2); if (nul > 2) close(nul); }
            execl(self, "dsomod", "curve", "run", "--bg", (char *)NULL);
            _exit(127);
        }
        _exit(0);
    }
    waitpid(p, NULL, 0);
    puts("Curve tracer: CH1 = generator, CH2 = part to R to ground");
    return 0;
}

/* wait: for the job to have put the settings back (not from the menu: see
 * bode.c's stop) */
static int stop(int wait)
{
    int pid = state_int("PID");
    if (!curve_alive()) {
        state_write(0, 0);
        ovl_t *o = ovl_map();
        if (o) ovl_hide(o, OVL_P_GRAPH);
        puts("Curve tracer off");
        return 0;
    }
    if (pid > 1) kill(pid, SIGTERM);
    if (!wait) { state_write(0, pid); puts("Curve tracer off; the settings are put back"); return 0; }
    for (int i = 0; i < 200 && curve_alive(); i++) {
        struct timespec t = { 0, 50 * 1000000L };
        nanosleep(&t, NULL);
    }
    if (curve_alive()) { puts("Curve tracer: did not stop"); return 1; }
    puts("Curve tracer off; settings put back");
    return 0;
}

int curve_switch(const char *v)
{
    if (v && !strcmp(v, "1")) return start();
    if (v && !strcmp(v, "0")) return stop(0);
    puts("usage: dsomod native curve 0|1");
    return 2;
}

int curve_set_r(const char *v)
{
    int r = v ? atoi(v) : 0, ok = 0;
    for (int i = 0; i < NRS; i++) if (RS[i] == r) ok = 1;
    if (!ok) { puts("usage: dsomod curve r 10|100|1000|10000"); return 2; }
    conf_t c = {0};
    conf_load(&c, CURVE_CONF);
    conf_set_int(&c, "R", r);
    if (conf_save(&c, CURVE_CONF, "# dsomod curve tracer (Wave Gen > Curve R): R in ohms\n")) {
        puts("Curve tracer: cannot save the setting");
        return 1;
    }
    int pid = state_int("PID");
    if (curve_alive() && pid > 1) kill(pid, SIGUSR1);
    char rr[24];
    fmt_r(rr, sizeof rr, r);
    printf("Curve R %s\n", rr);
    return 0;
}

int cmd_curve(int argc, char **argv)
{
    const char *c = argc > 1 ? argv[1] : "status";
    if (!strcmp(c, "start")) return start();
    if (!strcmp(c, "stop")) return stop(1);
    if (!strcmp(c, "r")) return curve_set_r(argc > 2 ? argv[2] : NULL);
    if (!strcmp(c, "status")) {
        char rr[24];
        fmt_r(rr, sizeof rr, read_r());
        printf("curve tracer: %s, R %s\n", curve_alive() ? "on" : "off", rr);
        conf_t l = {0};
        if (!conf_load(&l, CURVE_LAST))
            for (int i = 1; i <= 2; i++) {
                char k[8];
                snprintf(k, sizeof k, "LINE%d", i);
                const char *t = conf_get(&l, k, NULL);
                if (t) printf("  %s\n", t);
            }
        return 0;
    }
    if (!strcmp(c, "run")) {
        int r = 0, count = 3, bg = 0;
        const char *out = NULL;
        for (int i = 2; i < argc; i++) {
            if (!strcmp(argv[i], "--bg")) bg = 1;
            else if (!strcmp(argv[i], "-r") && i + 1 < argc) r = atoi(argv[++i]);
            else if (!strcmp(argv[i], "-n") && i + 1 < argc) count = atoi(argv[++i]);
            else if (!strcmp(argv[i], "-o") && i + 1 < argc) out = argv[++i];
            else { fprintf(stderr, "curve run: unknown %s\n", argv[i]); return 2; }
        }
        if (r && r < 1) { fprintf(stderr, "curve run: -r OHMS\n"); return 2; }
        char model[32];
        if (model_no_gen(model, sizeof model)) { fprintf(stderr, "curve: the %s has no signal generator\n", model); return 1; }
        if (!bg) view_take(VIEW_CURVE);
        return job(r, bg ? 0 : count, bg, out);
    }
    fprintf(stderr, "usage: dsomod curve start | stop | status | r OHMS | run [-r OHMS] [-n COUNT] [-o FILE.csv]\n");
    return 2;
}
