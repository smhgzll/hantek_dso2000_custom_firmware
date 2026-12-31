/* calcheck.c - dsomod cal check: the scope against a known reference, at
 * every V/div step it fits on; dsomod cal resp: a channel's frequency
 * response with an external generator (below). Neither writes phoenix's
 * calibration data (docs/CALIBRATION.md).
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
#include "instr.h"
#include "resp.h"
#include "spec.h"
#include <ctype.h>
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
    settings_lent(1);
    return 0;
}

static void restore_settings(void)
{
    for (int i = 0; i < NSAVED; i++)
        if (g_saved[i][0]) setf("%s %s", g_key[i], g_saved[i]);
    settings_lent(0);
}

/* ------------------------------------------------------------- measuring */
typedef struct { double v; int clipped, periods, unclean; } meas1_t;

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

/* sine: peak-to-peak in divisions, of the sine that fits best over whole
 * periods. (Until 0.21.0 from the RMS, which counts noise and another
 * channel's signal as well: 40 mV of 97.5 MHz on 100 mV of 1 kHz made it 8 %
 * more.) When what is left without that sine has more than 0.45 of its RMS,
 * it is no sine (a square: 0.48), or something as large is on it, whose alias
 * may have been taken for the reference: no value then. */
#define REST_MAX 0.45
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
    double h = (mx - mn) * 0.3;          /* hysteresis: what is on the sine, to 0.4 of its height, does not count as periods */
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
    double re = 0, im = 0, s = 0, s2 = 0, w = 2 * M_PI * (ups - 1) / (last - first), k = last - first;
    for (int i = first; i < last; i++) {
        re += x[i] * cos(w * (i - first));
        im += x[i] * sin(w * (i - first));
        s += x[i];
        s2 += (double)x[i] * x[i];
    }
    double a = 2 * sqrt(re * re + im * im) / k, rest = s2 / k - s / k * (s / k) - a * a / 2;     /* the sine's height; the power of the rest */
    if (rest > REST_MAX * REST_MAX * a * a / 2) { m->unclean = 1; m->v = -1; return; }
    m->v = 2 * a / CODES_DIV;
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
        meas1_t m = { 0, 0, 0, 0 };
        if (sine) sine_pp(r.x[c], r.n, &m); else dc_mean(r.x[c], r.n, r.off[c], &m);
        wave_record_free(&r);
        if (m.clipped) out->clipped = 1;
        out->unclean += m.unclean;
        out->periods = m.periods;
        if (m.v >= 0 || !sine) v[got++] = m.v * vdiv;
        nap_ms(100 + (long)(14 * tb * 1000));
    }
    if (got < READS) {
        snprintf(err, el, !sine ? "no records" : out->unclean ? "not a clean sine: something else is on the signal (the other channel's?)" :
                          "no steady sine of 3 periods or more");
        return -1;
    }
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
    if (bode_busy() || curve_busy() || spec_busy() || meter_busy() || sdr_busy()) {
        fprintf(stderr, "cal check: the Bode plot, the curve tracer, the spectrum analyzer or the meter is running\n");
        return 2;
    }
    int lk = open(CC_LOCK, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (lk < 0 || flock(lk, LOCK_EX | LOCK_NB)) { fprintf(stderr, "cal check: one is running\n"); return 2; }

    char err[160] = "", pa[40];
    double probe = ins_probe(ch);
    if (!(probe > 0)) { fprintf(stderr, "cal check: the scope does not answer\n"); close(lk); return 2; }
    if (save_settings(ch, err, sizeof err)) { fprintf(stderr, "cal check: %s\n", err); close(lk); return 2; }
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);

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
            int mn = 127, mx = -128;
            for (int i = 0; r.x[c] && i < r.n; i++) { if (r.x[c][i] < mn) mn = r.x[c][i]; if (r.x[c][i] > mx) mx = r.x[c][i]; }
            /* much smaller than the reference: something else at this time base, such as the other channel's signal */
            if (r.x[c] && (mx - mn) * vd / CODES_DIV >= ref / 2) f = dsp_est_freq(r.x[c], r.n, r.fs);
            wave_record_free(&r);
            if (f <= 0) setf(":TIMebase:SCALe %g", round ? 1e-2 : 1e-3);   /* try others */
        }
        if (f <= 0) { printf("no sine found on CH%d%s%s\n", ch, err[0] ? ": " : "", err); rc = 2; goto out; }
        tb = tb_for(f);
        if (tb > 0.05) { printf("the sine (%.3g Hz) is too slow: 15 Hz or more\n", f); rc = 2; goto out; }
        printf("sine at %.4g Hz, %g s/div\n", f, tb);
    }
    setf(":TIMebase:SCALe %g", tb);

    char path[96] = "";
    FILE *csv = NULL;
    if (usb_mounted() && !next_csv(path, sizeof path) && (csv = fopen(path, "w")))
        fputs("channel,probe,reference,reference (V),V/div,divisions,measured (V),error (%),offset (div),clipped\r\n", csv);

    printf("  %-8s %6s  %-12s %s\n", "V/div", "divs", "measured", ref == 0 ? "offset" : "error");
    int tried = 0, beyond = 0, fitted = 0;
    double worst = 0, worst_vd = 0;
    for (int i = 0; i < NSTEPS && !g_stop; i++) {
        double vd = STEPS[i] * probe;
        char vs[24], ms[24];
        fmt_v(vs, sizeof vs, vd, 0);
        if (!fits(sine, ref, vd)) continue;
        fitted++;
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
    if (!tried) { printf(fitted ? "nothing measured\n" : "the reference fits on no V/div step\n"); rc = 1; }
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

/* ------------------------------------------------------------- cal resp */
/*
 *   dsomod cal resp CH [VPP] [--points N] [--profile NAME]
 *
 * The user feeds the channel a sine from an external generator and changes
 * its frequency by hand, keeping its amplitude; every new frequency (1 %
 * from the others) is measured: the time base for about 10 periods, four
 * records, the peak-to-peak from the RMS over whole periods (sine_pp), the
 * median. The V/div stays the same all along: VPP's step, or the step the
 * sine was found to fit at the start (at most 6 divisions). The gain is
 * against VPP, or without it against the lowest frequency (live: against
 * the first point). Ctrl-C or N points (64 at most) end it; then the points
 * by frequency, the -3 dB frequency, /tmp/dsomod-resp.csv, a CSV on the
 * stick, and with --profile a spectrum calibration profile (spec_io.c).
 *
 * The frequency comes from the FPGA's counter (R 0x04/0x06, phoenix's
 * :MEASure:CHANnel<n>:FREQ?), which a record cannot alias; without one,
 * from records, searched from the fastest time base down so that the first
 * one with 4 periods or more sees the sine below its Nyquist frequency.
 * Each of the four records must agree with it within 2 %: a frequency that
 * changes during the reads is measured again.
 */
#define RESP_CSV   "/tmp/dsomod-resp.csv"

static const double SEARCH_TB[] = { 1e-7, 1e-6, 1e-5, 1e-4, 1e-3, 1e-2 };
#define NSEARCH ((int)(sizeof SEARCH_TB / sizeof *SEARCH_TB))

static double counter_hz(int ch)
{
    char q[40], a[40];
    snprintf(q, sizeof q, ":MEASure:CHANnel%d:FREQ?", ch);
    if (ask(q, a, sizeof a)) return 0;
    double f = atof(a);
    return isfinite(f) && f > 0 ? f : 0;
}

/* a record's frequency: 0 none (fewer than 4 periods, or fewer than 3
 * samples per period), -1 no record */
static double record_hz(int c, char *err, size_t el)
{
    rec_t r;
    if (wave_record(&r, err, el)) return -1;
    double f = 0;
    if (r.x[c] && r.fs > 0) {
        f = dsp_est_freq(r.x[c], r.n, r.fs);
        if (f > 0 && (f * r.n / r.fs < 4 || f > r.fs / 3)) f = 0;
    }
    wave_record_free(&r);
    return f;
}

static double search_hz(int c, char *err, size_t el)
{
    for (int i = 0; i < NSEARCH && !g_stop; i++) {
        setf(":TIMebase:SCALe %g", SEARCH_TB[i]);
        nap_ms(300 + (long)(3 * 14 * SEARCH_TB[i] * 1000));
        double f = record_hz(c, err, el);
        if (f) return f;
    }
    return 0;
}

/* the step the sine fits on at the start: its height at 10 ms/div, where a
 * record sees every phase of a sine above 15 Hz; -1 nothing to see */
static int resp_autorange(int ch, int c, const double *steps, char *err, size_t el)
{
    int i = NSTEPS - 1;
    setf(":TIMebase:SCALe %g", DC_TB);
    for (int round = 0; round < 8 && !g_stop; round++) {
        setf(":CHANnel%d:SCALe %g", ch, steps[i]);
        nap_ms(500 + (long)(3 * 14 * DC_TB * 1000));
        rec_t r;
        int got = 0;
        for (int t = 0; t < 5 && !got && !g_stop; t++) {
            if (wave_record(&r, err, el)) return -1;
            if (!r.x[c]) { wave_record_free(&r); snprintf(err, el, "CH%d is off", c + 1); return -1; }
            if (fabs(r.vdiv[c] / steps[i] - 1) <= 0.01) got = 1;
            else { wave_record_free(&r); nap_ms(300); }
        }
        if (!got) { snprintf(err, el, "no records"); return -1; }
        int mn = 127, mx = -128;
        for (int k = 0; k < r.n; k++) { if (r.x[c][k] < mn) mn = r.x[c][k]; if (r.x[c][k] > mx) mx = r.x[c][k]; }
        wave_record_free(&r);
        double vpp = (mx - mn) / CODES_DIV * steps[i];
        if (mx >= CLIP || mn <= -CLIP) {
            if (i == NSTEPS - 1) { snprintf(err, el, "clipped at %g V/div", steps[i]); return -1; }
            vpp = 12 * steps[i];                      /* more than the screen */
        }
        int j = resp_step(vpp, steps, NSTEPS, 6);
        if (j < 0) j = NSTEPS - 1;
        if (j == i && !(mx >= CLIP || mn <= -CLIP)) {
            if (mx - mn < 25) { snprintf(err, el, "no sine of a division or more on CH%d: connect the generator first", c + 1); return -1; }
            return i;
        }
        i = j;
    }
    snprintf(err, el, g_stop ? "cancelled" : "no steady height");
    return -1;
}

/* four records at vd, tb: the median peak-to-peak; each record's frequency
 * within 2 % of f. 0 ok, 1 the frequency changed, -1 error */
static int resp_measure(int c, double vd, double tb, double f, resp_pt_t *p, char *err, size_t el)
{
    double v[READS], fr[READS];
    int got = 0;
    memset(p, 0, sizeof *p);
    nap_ms(300 + (long)(3 * 14 * tb * 1000));
    for (int tries = 0; got < READS && tries < READS * 3 && !g_stop; tries++) {
        rec_t r;
        if (wave_record(&r, err, el)) return -1;
        if (!r.x[c]) { wave_record_free(&r); snprintf(err, el, "CH%d is off", c + 1); return -1; }
        if (fabs(r.vdiv[c] / vd - 1) > 0.01) { wave_record_free(&r); nap_ms(300); continue; }
        meas1_t m = { 0, 0, 0, 0 };
        sine_pp(r.x[c], r.n, &m);
        double rf = r.fs > 0 ? dsp_est_freq(r.x[c], r.n, r.fs) : 0;
        wave_record_free(&r);
        if (rf <= 0 || fabs(rf / f - 1) > 0.02) return 1;
        if (m.v < 0) { nap_ms(100 + (long)(14 * tb * 1000)); continue; }
        if (m.clipped) p->clipped = 1;
        fr[got] = rf;
        v[got++] = m.v * vd;
        nap_ms(100 + (long)(14 * tb * 1000));
    }
    if (g_stop) return -1;
    if (got < READS) { snprintf(err, el, "no steady sine of 3 periods or more"); return -1; }
    for (int i = 1; i < got; i++)
        for (int j = i; j > 0 && v[j] < v[j - 1]; j--) { double t = v[j]; v[j] = v[j - 1]; v[j - 1] = t; }
    for (int i = 1; i < got; i++)
        for (int j = i; j > 0 && fr[j] < fr[j - 1]; j--) { double t = fr[j]; fr[j] = fr[j - 1]; fr[j - 1] = t; }
    p->vpp = (v[got / 2 - 1] + v[got / 2]) / 2;
    p->f = (fr[got / 2 - 1] + fr[got / 2]) / 2;
    p->spread_db = v[0] > 0 ? 20 * log10(v[got - 1] / v[0]) : 0;
    return 0;
}

static void fmt_hz(char *b, size_t n, double f)
{
    if (f >= 1e6) snprintf(b, n, "%#.4g MHz", f / 1e6);
    else if (f >= 1e3) snprintf(b, n, "%#.4g kHz", f / 1e3);
    else snprintf(b, n, "%#.4g Hz", f);
}

static int profile_name_ok(const char *n)
{
    if (!n[0] || n[0] == '.' || strlen(n) >= 32) return 0;
    for (const char *q = n; *q; q++)
        if (!isalnum((unsigned char)*q) && *q != '-' && *q != '_' && *q != '.') return 0;
    return 1;
}

static int next_resp_csv(char *path, size_t n)
{
    for (int i = 1; i < 1000; i++) {
        snprintf(path, n, USB_ROOT "/dsomod_resp_%03d.csv", i);
        if (!file_exists(path)) return 0;
    }
    return -1;
}

static void resp_write_csv(const char *path, int ch, double vd, double probe, const char *bw,
                           double ref, const resp_pt_t *p, int n)
{
    FILE *f = fopen(path, "w");
    if (!f) return;
    char rs[24] = "lowest frequency";
    if (ref > 0) snprintf(rs, sizeof rs, "%.6g", ref);
    fputs("channel,V/div,probe,bandwidth limit,reference (V pp),frequency (Hz),measured (V pp),gain (dB),spread (dB),clipped\r\n", f);
    for (int i = 0; i < n; i++)
        fprintf(f, "CH%d,%g,%g,%s,%s,%.6g,%.6g,%.3f,%.3f,%d\r\n", ch, vd, probe, bw, rs,
                p[i].f, p[i].vpp, p[i].db, p[i].spread_db, p[i].clipped);
    fclose(f);
}

int cal_resp(int argc, char **argv)
{
    int ch = argc > 2 ? atoi(argv[2]) : 0, maxpts = RESP_MAX, i0 = 3;
    double ref = 0;
    const char *prof = NULL;
    if (ch != 1 && ch != 2) goto usage;
    if (argc > 3 && argv[3][0] != '-') {
        if (parse_volts(argv[3], &ref) || ref <= 0) goto usage;
        i0 = 4;
    }
    for (int i = i0; i < argc; i++) {
        if (!strcmp(argv[i], "--points") && i + 1 < argc) {
            maxpts = atoi(argv[++i]);
            if (maxpts < 1 || maxpts > RESP_MAX) goto usage;
        } else if (!strcmp(argv[i], "--profile") && i + 1 < argc) {
            prof = argv[++i];
            if (!profile_name_ok(prof)) { fprintf(stderr, "cal resp: a profile name is letters, digits, - _ . (31 at most)\n"); return 2; }
        } else goto usage;
    }
    if (bode_busy() || curve_busy() || spec_busy() || meter_busy() || sdr_busy()) {
        fprintf(stderr, "cal resp: the Bode plot, the curve tracer, the spectrum analyzer or the meter is running\n");
        return 2;
    }
    int lk = open(CC_LOCK, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (lk < 0 || flock(lk, LOCK_EX | LOCK_NB)) { fprintf(stderr, "cal resp: a cal check or cal resp is running\n"); return 2; }

    char err[160] = "", pa[40], bw[16] = "?";
    double probe = ins_probe(ch);
    if (!(probe > 0)) { fprintf(stderr, "cal resp: the scope does not answer\n"); close(lk); return 2; }
    if (save_settings(ch, err, sizeof err)) { fprintf(stderr, "cal resp: %s\n", err); close(lk); return 2; }
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);

    double steps[NSTEPS];
    for (int i = 0; i < NSTEPS; i++) steps[i] = STEPS[i] * probe;
    int other_on = !ask(ch == 1 ? ":CHANnel2:DISPlay?" : ":CHANnel1:DISPlay?", pa, sizeof pa) &&
                   (atoi(pa) == 1 || !strcmp(pa, "ON"));
    if (!ask(ch == 1 ? ":CHANnel1:BWLimit?" : ":CHANnel2:BWLimit?", pa, sizeof pa))
        snprintf(bw, sizeof bw, "%s", atoi(pa) == 1 || !strcmp(pa, "ON") ? "on" : "off");
    int c = ch - 1, rc = 0, n = 0;
    static resp_pt_t pts[RESP_MAX];

    setf(":RUNning ON");
    setf(":ACQuire:POINts 4000");
    setf(":ACQuire:TYPE NORMal");
    setf(":CHANnel%d:DISPlay ON", ch);
    setf(":CHANnel%d:COUPling DC", ch);
    setf(":CHANnel%d:OFFSet 0", ch);
    setf(":TRIGger:SWEep AUTO");
    setf(":TRIGger:EDGe:SOURce CHANnel%d", ch);
    setf(":TRIGger:EDGe:LEVel %g", 0.0);

    double vd;
    if (ref > 0) {
        int i = resp_step(ref, steps, NSTEPS, 6);
        if (i < 0) { printf("cal resp: %g V peak-to-peak is more than 6 divisions at %g V/div\n", ref, steps[NSTEPS - 1]); rc = 2; goto out; }
        vd = steps[i];
    } else {
        int i = resp_autorange(ch, c, steps, err, sizeof err);
        if (i < 0) { printf("cal resp: %s\n", g_stop ? "cancelled" : err); rc = 2; goto out; }
        vd = steps[i];
    }
    setf(":CHANnel%d:SCALe %g", ch, vd);

    char vs[24], rs[24], fs1[24], ms[24];
    fmt_v(vs, sizeof vs, vd, 0);
    fmt_v(rs, sizeof rs, ref, 1);
    printf("cal resp: CH%d at %s/div, probe x%g, 20 MHz limit %s, CH%d %s; gain against %s%s\n", ch, vs, probe, bw,
           3 - ch, other_on ? "on" : "off", ref > 0 ? rs : "the first point", ref > 0 ? " peak-to-peak" : "");
    printf("change the generator's frequency, not its amplitude; each new one is measured.\n"
           "Ctrl-C ends (or %d points).\n", maxpts);
    printf("  %-12s %-12s %s\n", "frequency", "measured", "gain");
    fflush(stdout);

    double tb_now = -1, said_slow = 0;
    int said_none = 0, use_counter = 1, moved = 0;
    while (!g_stop && n < maxpts) {
        double f = use_counter ? counter_hz(ch) : 0;
        if (f > 0 && resp_near(pts, n, f, 0.01) >= 0) { nap_ms(400); continue; }
        if (f <= 0) {                                 /* no counter: from records */
            double rf = tb_now > 0 ? record_hz(c, err, sizeof err) : 0;
            if (rf < 0) { printf("cal resp: %s\n", err); rc = 2; break; }
            if (rf > 0 && resp_near(pts, n, rf, 0.01) >= 0) { nap_ms(400); continue; }
            f = search_hz(c, err, sizeof err);
            tb_now = -1;
            if (f < 0) { printf("cal resp: %s\n", err); rc = 2; break; }
            if (f == 0) {
                if (!said_none && !g_stop) { printf("  (no sine on CH%d)\n", ch); fflush(stdout); said_none = 1; }
                nap_ms(1000);
                continue;
            }
            if (resp_near(pts, n, f, 0.01) >= 0) { setf(":TIMebase:SCALe %g", tb_for(f)); tb_now = tb_for(f); continue; }
        }
        said_none = 0;
        double tb = tb_for(f);
        if (tb > 0.05) {
            if (fabs(said_slow / f - 1) > 0.01) { printf("  %.3g Hz is too slow: 15 Hz or more\n", f); fflush(stdout); said_slow = f; }
            nap_ms(1000);
            continue;
        }
        if (tb != tb_now) { setf(":TIMebase:SCALe %g", tb); tb_now = tb; }
        resp_pt_t p;
        int r = resp_measure(c, vd, tb, f, &p, err, sizeof err);
        if (g_stop) break;
        if (r > 0 || (r == 0 && resp_near(pts, n, p.f, 0.01) >= 0)) {
            /* the records disagree with f, or say a frequency already measured:
             * the generator moved, or the counter counts something else */
            if (++moved >= 3 && use_counter && counter_hz(ch) > 0) {
                fmt_hz(fs1, sizeof fs1, f);
                printf("  (the counter's %s does not match the records: frequencies from records from now on)\n", fs1);
                fflush(stdout);
                use_counter = 0;
                moved = 0;
                tb_now = -1;
            }
            continue;
        }
        moved = 0;
        if (r < 0) {
            if (strstr(err, "is off") || !strcmp(err, "no records")) { printf("cal resp: %s\n", err); rc = 2; break; }
            fmt_hz(fs1, sizeof fs1, f);
            printf("  %-12s %s\n", fs1, err);
            fflush(stdout);
            nap_ms(1000);
            continue;
        }
        pts[n] = p;
        double r0 = ref > 0 ? ref : pts[0].vpp;
        pts[n].db = 20 * log10(p.vpp / r0);
        fmt_hz(fs1, sizeof fs1, p.f);
        fmt_v(ms, sizeof ms, p.vpp, 1);
        printf("  %-12s %-12s %+.2f dB%s\n", fs1, ms, pts[n].db, p.clipped ? "  CLIPPED" : "");
        fflush(stdout);
        n++;
    }
    if (rc) goto out;
    if (!n) { printf("no points\n"); rc = 1; goto out; }

    resp_sort(pts, n);
    resp_gain(pts, n, ref);
    fmt_hz(fs1, sizeof fs1, pts[0].f);
    printf("%d point(s) by frequency, gain against %s:\n", n, ref > 0 ? "the reference" : fs1);
    for (int i = 0; i < n; i++) {
        char a[24], b[24];
        fmt_hz(a, sizeof a, pts[i].f);
        fmt_v(b, sizeof b, pts[i].vpp, 1);
        printf("  %-12s %-12s %+.2f dB%s\n", a, b, pts[i].db, pts[i].clipped ? "  CLIPPED" : "");
    }
    resp_pt_t ok[RESP_MAX];
    int nok = 0;
    for (int i = 0; i < n; i++) if (!pts[i].clipped) ok[nok++] = pts[i];
    double f3 = resp_cross(ok, nok, 3);
    if (nok >= 2) {
        char a[24], b[24];
        fmt_hz(a, sizeof a, ok[0].f);
        fmt_hz(b, sizeof b, ok[nok - 1].f);
        if (f3 > 0) { fmt_hz(ms, sizeof ms, f3); printf("-3 dB (against %s) at %s\n", a, ms); }
        else printf("no -3 dB point (against %s) up to %s\n", a, b);
    }
    resp_write_csv(RESP_CSV, ch, vd, probe, bw, ref, pts, n);
    char path[96] = "";
    if (usb_mounted() && !next_resp_csv(path, sizeof path)) {
        resp_write_csv(path, ch, vd, probe, bw, ref, pts, n);
        sync();
        printf("CSV: %s\n", path);
    }
    if (prof) {
        spec_cal_t pc;
        memset(&pc, 0, sizeof pc);
        pc.max_gain_db = 10;
        snprintf(pc.name, sizeof pc.name, "%s", prof);
        time_t t = time(NULL);
        strftime(pc.date, sizeof pc.date, "%Y-%m-%d", localtime(&t));
        for (int i = 0; i < nok; i++) {
            pc.f[pc.n] = ok[i].f;
            pc.corr_db[pc.n] = 0.0 - ok[i].db;            /* not -0 */
            pc.unc_db[pc.n] = ok[i].spread_db / 2 > 0.1 ? ok[i].spread_db / 2 : 0.1;
            pc.n++;
        }
        if (!pc.n) printf("profile %s: no point that did not clip\n", prof);
        else if (sio_save_cal(prof, &pc)) printf("profile %s: cannot write it\n", prof);
        else printf("profile: " SPEC_CAL_DIR "/%s.csv (%d points)\n", prof, pc.n);
    }
out:
    restore_settings();
    close(lk);
    return rc;
usage:
    fprintf(stderr, "usage: dsomod cal resp CH [VPP] [--points N] [--profile NAME]\n"
                    "  a sine from an external generator; change its frequency, Ctrl-C ends.\n"
                    "  VPP: its peak-to-peak at the probe tip (\"2\", \"500m\"); without it, the gain is\n"
                    "  against the lowest frequency. N: 1..%d. NAME: also a spectrum calibration profile.\n", RESP_MAX);
    return 2;
}
