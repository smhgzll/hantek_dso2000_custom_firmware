/* calcheck.c - dsomod cal check: the scope against a known reference, at
 * every V/div step it fits on. Writes no calibration data (docs/CALIBRATION.md).
 *
 *   dsomod cal check CH REF [sine] [--limit PCT]
 *     CH     1 or 2
 *     REF    the reference at the probe tip, in volts ("1.5", "500m"):
 *            a DC level, or with "sine" a sine's peak-to-peak.
 *            0: the input grounded, which checks the offsets (0 V at the middle)
 *     PCT    the gain error marked as too large (default 3; a round number,
 *            not Hantek's specification)
 *
 * For each step (2 mV/div to 10 V/div, times the probe factor) at which the
 * reference fits (DC: 1 to 3.5 divisions from the middle; sine: 2 to 7
 * divisions high; 0 V: every step), the channel is set to it and four records
 * are read as Quick Fetch reads them (wave.c: 25 codes per division). DC: the
 * mean of every sample. Sine: the RMS over whole periods (from the first to
 * the last rising crossing) times 2 sqrt 2. The result is what phoenix shows,
 * since the FPGA applies the calibration before the samples reach the record.
 * The channel is DC coupled, at position 0, Auto trigger on it, 4000 points;
 * the other channel is left as it is (on or off: phoenix keeps separate
 * tables). Every setting it changes is asked first and put back at the end,
 * also after Ctrl-C. With a USB stick in, the rows go to
 * /mnt/udisk/dsomod_calcheck_NNN.csv.
 * Exit status: 0 every step that fits is within the limit, 1 one is not or
 * nothing fits, 2 could not run.
 */
#include "dsomod.h"
#include <fcntl.h>
#include <math.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <time.h>
#include <unistd.h>

#define CC_LOCK    "/tmp/dsomod-calcheck.lock"
#define CODES_DIV  25.0                 /* record samples per division */
#define CLIP       124                  /* |sample| at or above: clipped */
#define READS      4                    /* records per step */
#define DC_TB      0.01                 /* s/div for DC: a record spans several periods of mains hum */

static const double STEPS[] = { 2e-3, 5e-3, 10e-3, 20e-3, 50e-3, 100e-3, 200e-3, 500e-3, 1, 2, 5, 10 };
#define NSTEPS ((int)(sizeof STEPS / sizeof *STEPS))

static volatile sig_atomic_t g_stop;
static void on_signal(int s) { (void)s; g_stop = 1; }

static long now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static void nap_ms(long ms)
{
    long end = now_ms() + ms;
    while (!g_stop) {
        long left = end - now_ms();
        if (left <= 0) break;
        struct timespec t = { 0, (left > 100 ? 100 : left) * 1000000L };
        nanosleep(&t, NULL);
    }
}

/* ------------------------------------------------------------- SCPI */
static int ask(const char *cmd, char *out, size_t n)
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

/* what the check changes, for channel N (filled in by save_settings) */
static const char *const SAVED_FMT[] = {
    ":ACQuire:POINts", ":ACQuire:TYPE", ":CHANnel%d:DISPlay", ":CHANnel%d:SCALe",
    ":CHANnel%d:OFFSet", ":CHANnel%d:COUPling", ":TIMebase:SCALe", ":TRIGger:SWEep",
    ":TRIGger:EDGe:SOURce", ":TRIGger:EDGe:LEVel", ":RUNning",
};
#define NSAVED ((int)(sizeof SAVED_FMT / sizeof *SAVED_FMT))
static char g_key[NSAVED][32], g_saved[NSAVED][40];

static int save_settings(int ch, char *err, size_t el)
{
    for (int i = 0; i < NSAVED; i++) {
        char q[48];
        snprintf(g_key[i], sizeof g_key[i], SAVED_FMT[i], ch);
        snprintf(q, sizeof q, "%.40s?", g_key[i]);
        int rc = ask(q, g_saved[i], sizeof g_saved[i]);
        if (rc) { snprintf(err, el, "no answer to %s (%s)", q, scpi_strerror(rc)); return -1; }
    }
    return 0;
}

static void restore_settings(void)
{
    for (int i = 0; i < NSAVED; i++)
        if (g_saved[i][0]) setf("%s %s", g_key[i], g_saved[i]);
}

/* ------------------------------------------------------------- measuring */
typedef struct { double v; int clipped, periods; } meas1_t;

/* DC: the mean, in divisions from the zero */
static void dc_mean(const int8_t *x, int n, int zero, meas1_t *m)
{
    double s = 0;
    for (int i = 0; i < n; i++) {
        s += x[i];
        if (x[i] >= CLIP || x[i] <= -CLIP) m->clipped = 1;
    }
    m->v = (s / n - zero) / CODES_DIV;
}

/* sine: peak-to-peak in divisions, from the RMS over whole periods */
static void sine_pp(const int8_t *x, int n, meas1_t *m)
{
    int mn = 127, mx = -128;
    double mean = 0;
    for (int i = 0; i < n; i++) {
        if (x[i] < mn) mn = x[i];
        if (x[i] > mx) mx = x[i];
        mean += x[i];
    }
    mean /= n;
    if (mx >= CLIP || mn <= -CLIP) m->clipped = 1;
    double h = (mx - mn) * 0.1;          /* hysteresis */
    int first = -1, last = -1, ups = 0, low = 0;
    for (int i = 0; i < n; i++) {
        if (x[i] < mean - h) low = 1;
        else if (low && x[i] >= mean) {
            low = 0;
            if (first < 0) first = i;
            last = i;
            ups++;
        }
    }
    m->periods = ups - 1;
    if (m->periods < 3 || last - first < 400) { m->v = -1; return; }
    double s = 0, s2 = 0;
    for (int i = first; i < last; i++) s += x[i];
    double mu = s / (last - first);
    for (int i = first; i < last; i++) s2 += (x[i] - mu) * (x[i] - mu);
    m->v = 2 * sqrt(2) * sqrt(s2 / (last - first)) / CODES_DIV;
}

static int fits(int sine, double ref, double vdiv)
{
    double d = fabs(ref) / vdiv;
    if (ref == 0) return 1;
    return sine ? d >= 2 && d <= 7 : d >= 1 && d <= 3.5;
}

/* "%#.4g": 4 digits, trailing zeros kept (3.000 V); steps without them (500 mV) */
static void fmt_v(char *b, size_t n, double v, int digits)
{
    double a = fabs(v);
    int milli = a < 1 && (a >= 1e-3 || a < 1e-9);           /* 0 in mV */
    double k = a >= 1 ? 1 : milli ? 1e3 : 1e6;
    const char *u = a >= 1 ? "V" : milli ? "mV" : "uV";
    if (digits) snprintf(b, n, "%#.4g %s", v * k, u);
    else snprintf(b, n, "%g %s", v * k, u);
}

static int next_csv(char *path, size_t n)
{
    for (int i = 1; i < 1000; i++) {
        snprintf(path, n, USB_ROOT "/dsomod_calcheck_%03d.csv", i);
        if (!file_exists(path)) return 0;
    }
    return -1;
}

static int parse_volts(const char *s, double *v)
{
    char *e;
    *v = strtod(s, &e);
    if (e == s) return -1;
    if (*e == 'm') { *v *= 1e-3; e++; }
    if (*e == 'V' || *e == 'v') e++;
    return *e || !isfinite(*v) ? -1 : 0;
}

/* one step: the channel at vdiv; median of READS records; 0 ok */
static int measure(int c, int sine, double vdiv, double tb, meas1_t *out, char *err, size_t el)
{
    double v[READS];
    int got = 0;
    memset(out, 0, sizeof *out);
    nap_ms(500 + (long)(3 * 14 * tb * 1000));        /* the relays, then fresh records */
    for (int tries = 0; got < READS && tries < READS * 3 && !g_stop; tries++) {
        rec_t r;
        if (wave_record(&r, err, el)) return -1;
        if (!r.x[c]) { wave_record_free(&r); snprintf(err, el, "CH%d is off", c + 1); return -1; }
        if (fabs(r.vdiv[c] / vdiv - 1) > 0.01) {       /* still the old scale */
            wave_record_free(&r);
            nap_ms(300);
            continue;
        }
        meas1_t m = { 0, 0, 0 };
        if (sine) sine_pp(r.x[c], r.n, &m); else dc_mean(r.x[c], r.n, r.off[c], &m);
        wave_record_free(&r);
        if (m.clipped) out->clipped = 1;
        out->periods = m.periods;
        if (m.v >= 0 || !sine) v[got++] = m.v * vdiv;
        nap_ms(100 + (long)(14 * tb * 1000));
    }
    if (got < READS) { snprintf(err, el, sine ? "no steady sine of 3 periods or more" : "no records"); return -1; }
    for (int i = 1; i < got; i++)                     /* sort for the median */
        for (int j = i; j > 0 && v[j] < v[j - 1]; j--) { double t = v[j]; v[j] = v[j - 1]; v[j - 1] = t; }
    out->v = (v[got / 2 - 1] + v[got / 2]) / 2;
    return 0;
}

/* a time base with about 10 periods of f in 14 divisions */
static double tb_for(double f)
{
    double t = 10.0 / f / 14.0, d = pow(10, floor(log10(t))), m = t / d;
    return (m <= 1.0001 ? 1 : m <= 2.0001 ? 2 : m <= 5.0001 ? 5 : 10) * d;
}

int cal_check(int argc, char **argv)
{
    int ch = argc > 2 ? atoi(argv[2]) : 0, sine = 0;
    double ref = 0, limit = 3;
    if ((ch != 1 && ch != 2) || argc < 4 || parse_volts(argv[3], &ref)) goto usage;
    for (int i = 4; i < argc; i++) {
        if (!strcmp(argv[i], "sine")) sine = 1;
        else if (!strcmp(argv[i], "--limit") && i + 1 < argc && atof(argv[i + 1]) > 0) limit = atof(argv[++i]);
        else goto usage;
    }
    if (sine && ref <= 0) { fprintf(stderr, "cal check: a sine needs its peak-to-peak (> 0)\n"); return 2; }
    if (bode_busy() || curve_busy() || spec_busy()) {
        fprintf(stderr, "cal check: the Bode plot, the curve tracer or the spectrum analyzer is running\n");
        return 2;
    }
    int lk = open(CC_LOCK, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (lk < 0 || flock(lk, LOCK_EX | LOCK_NB)) { fprintf(stderr, "cal check: one is running\n"); return 2; }

    char err[160] = "", pa[40];
    if (save_settings(ch, err, sizeof err)) { fprintf(stderr, "cal check: %s\n", err); close(lk); return 2; }
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);

    double probe = 1;
    if (!ask(ch == 1 ? ":CHANnel1:PROBe?" : ":CHANnel2:PROBe?", pa, sizeof pa) && atof(pa) > 0) probe = atof(pa);
    int other_on = !ask(ch == 1 ? ":CHANnel2:DISPlay?" : ":CHANnel1:DISPlay?", pa, sizeof pa) &&
                   (atoi(pa) == 1 || !strcmp(pa, "ON"));
    int c = ch - 1, rc = 0;

    setf(":RUNning ON");
    setf(":ACQuire:POINts 4000");
    setf(":ACQuire:TYPE NORMal");
    setf(":CHANnel%d:DISPlay ON", ch);
    setf(":CHANnel%d:COUPling DC", ch);
    setf(":CHANnel%d:OFFSet 0", ch);
    setf(":TRIGger:SWEep AUTO");
    setf(":TRIGger:EDGe:SOURce CHANnel%d", ch);
    setf(":TRIGger:EDGe:LEVel %g", 0.0);

    double tb = DC_TB;
    char rs[24];
    fmt_v(rs, sizeof rs, ref, 0);
    printf("cal check: CH%d, %s %s%s, probe x%g, CH%d %s, limit %g %%\n", ch,
           ref == 0 ? "input grounded," : sine ? "sine" : "DC", ref == 0 ? "0 V" : rs,
           sine ? " peak-to-peak" : "", probe, 3 - ch, other_on ? "on" : "off", limit);
    if (sine) {
        /* the frequency first, at a step it fits on, for the time base */
        double vd = 0;
        for (int i = 0; i < NSTEPS && !vd; i++) if (fits(1, ref, STEPS[i] * probe)) vd = STEPS[i] * probe;
        if (!vd) { printf("the reference fits on no V/div step\n"); rc = 1; goto out; }
        setf(":CHANnel%d:SCALe %g", ch, vd);
        double f = 0;
        for (int round = 0; round < 3 && !g_stop && f <= 0; round++) {
            if (!ask(":TIMebase:SCALe?", pa, sizeof pa)) tb = atof(pa) > 0 ? atof(pa) : 1e-3;
            nap_ms(600 + (long)(3 * 14 * tb * 1000));
            rec_t r;
            if (wave_record(&r, err, sizeof err)) break;
            if (r.x[c]) f = dsp_est_freq(r.x[c], r.n, r.fs);
            wave_record_free(&r);
            if (f <= 0) setf(":TIMebase:SCALe %g", round ? 1e-2 : 1e-3);   /* try others */
        }
        if (f <= 0) { printf("no sine found on CH%d%s%s\n", ch, err[0] ? ": " : "", err); rc = 2; goto out; }
        tb = tb_for(f);
        if (tb > 0.05) { printf("the sine (%.3g Hz) is too slow: 5 Hz or more\n", f); rc = 2; goto out; }
        printf("sine at %.4g Hz, %g s/div\n", f, tb);
    }
    setf(":TIMebase:SCALe %g", tb);

    char path[96] = "";
    FILE *csv = NULL;
    if (usb_mounted() && !next_csv(path, sizeof path) && (csv = fopen(path, "w")))
        fputs("channel,probe,reference,reference (V),V/div,divisions,measured (V),error (%),offset (div),clipped\r\n", csv);

    printf("  %-8s %6s  %-12s %s\n", "V/div", "divs", "measured", ref == 0 ? "offset" : "error");
    int tried = 0, beyond = 0;
    double worst = 0, worst_vd = 0;
    for (int i = 0; i < NSTEPS && !g_stop; i++) {
        double vd = STEPS[i] * probe;
        char vs[24], ms[24];
        fmt_v(vs, sizeof vs, vd, 0);
        if (!fits(sine, ref, vd)) continue;
        setf(":CHANnel%d:SCALe %g", ch, vd);
        meas1_t m;
        if (measure(c, sine, vd, tb, &m, err, sizeof err)) {
            if (g_stop) break;                          /* the read was cut short */
            if (ref == 0) printf("  %-8s %6s  %s\n", vs, "0", err);
            else printf("  %-8s %6.2f  %s\n", vs, fabs(ref) / vd, err);
            if (!strcmp(err, "no records") || strstr(err, "is off")) { rc = 2; break; }
            continue;
        }
        tried++;
        fmt_v(ms, sizeof ms, m.v, 1);
        double e = ref ? (m.v - ref) / fabs(ref) * 100 : m.v / vd;      /* %, or divisions */
        int bad = m.clipped || (ref ? fabs(e) > limit : 0);
        if (ref == 0) printf("  %-8s %6s  %-12s %+.3f div%s\n", vs, "0", ms, e,
                             m.clipped ? "  CLIPPED: is the input at 0 V?" : "");
        else printf("  %-8s %6.2f  %-12s %+.2f %%%s%s\n", vs, fabs(ref) / vd, ms, e,
                    m.clipped ? "  CLIPPED" : "", !m.clipped && bad ? "  beyond the limit" : "");
        if (csv) fprintf(csv, "CH%d,%g,%s,%.6g,%g,%.3f,%.6g,%s,%s,%d\r\n", ch, probe,
                         ref == 0 ? "grounded" : sine ? "sine pp" : "DC", ref, vd, fabs(ref) / vd, m.v,
                         ref ? (snprintf(pa, sizeof pa, "%.3f", e), pa) : "",
                         ref ? "" : (snprintf(rs, sizeof rs, "%.4f", e), rs), m.clipped);
        beyond += bad;
        if (fabs(e) > fabs(worst) || !worst_vd) { worst = e; worst_vd = vd; }
    }
    if (csv) { fclose(csv); sync(); }
    if (g_stop) { printf("cancelled\n"); rc = 2; goto out; }
    if (rc) goto out;
    char wv[24];
    fmt_v(wv, sizeof wv, worst_vd, 0);
    if (!tried) { printf("the reference fits on no V/div step\n"); rc = 1; }
    else if (ref == 0) printf("largest offset: %+.3f div at %s/div, %d step(s)\n", worst, wv, tried);
    else printf("largest error: %+.2f %% at %s/div; %d of %d step(s) beyond %g %% or clipped\n",
                worst, wv, beyond, tried, limit);
    if (path[0] && tried) printf("CSV: %s\n", path);
    if (beyond) rc = 1;
out:
    restore_settings();
    close(lk);
    return rc;
usage:
    fprintf(stderr, "usage: dsomod cal check CH REF [sine] [--limit PCT]\n"
                    "  REF in volts at the probe tip (\"1.5\", \"500m\"): DC level, a sine's peak-to-peak,\n"
                    "  or 0 with the input grounded (offsets). Writes no calibration data.\n");
    return 2;
}
