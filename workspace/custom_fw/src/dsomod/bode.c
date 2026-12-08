/* bode.c - Wave Gen > Bode Plot: the frequency response of a circuit, measured
 * with the D models' own signal generator.
 *
 * Wiring: the generator's output to the circuit's input and to CH1, the
 * circuit's output to CH2. The plot is CH2 / CH1, gain in dB and phase in
 * degrees, against the frequency (log scale), in the wave area (overlay).
 *
 *   dsomod bode start         sweep in the background (Bode Plot On)
 *   dsomod bode stop          cancel the sweep, or take the plot away (Off)
 *   dsomod bode status
 *   dsomod bode range N       0: 100 Hz-100 kHz  1: 10 Hz-10 kHz
 *                             2: 1 kHz-1 MHz   3: 10 Hz-1 MHz (Bode Range)
 *   dsomod bode run [-f F1] [-t F2] [-n POINTS_PER_DECADE]
 *                             in the foreground, the points on stdout
 *
 * For each frequency the generator is set to a sine of that frequency
 * (amplitude and offset stay as set in Wave Gen), the time base so that
 * the record holds at least 3 periods, and CH1 and CH2 to a V/div at which
 * the signal is 2 to 7 divisions high and not clipped. The record is then
 * read as Quick Fetch reads it (wave.c), and the DFT of each channel at the
 * generator frequency, with a Hann window, gives H = X2 / X1. A record is
 * used only once CH1's own frequency (its crossings) is the generator's, so
 * a record from before the change is not. A frequency at which CH1 has no
 * signal gives no point. Every setting the sweep
 * changes is read first and put back at the end, also after a cancel.
 * With a USB stick in, the points go to /mnt/udisk/dsomod_bode_NNN.csv.
 * Settings: /etc/dsomod/bode.conf (RANGE, PPD). State: /tmp/dsomod-bode.state
 * (SHOWN is what the Bode Plot item shows).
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

#define BODE_CONF  CONF_DIR "/bode.conf"
#define BODE_STATE "/tmp/dsomod-bode.state"
#define BODE_LOCK  "/tmp/dsomod-bode.lock"
#define MAX_PTS    200
#define TB_MAX     0.05                 /* s/div: slower is scan mode */
#define CODES_DIV  25.0                 /* record samples per division */
#define CLIP       124                  /* |sample| at or above: clipped */
#define BODE_DIV   5                    /* grid rows of the plot */

static const struct { double f1, f2; const char *name; } RANGES[] = {
    /* 0 first: the Bode Range item shows the first choice when there is no
     * bode.conf yet */
    { 100, 100e3, "100 Hz - 100 kHz" }, { 10, 10e3, "10 Hz - 10 kHz" },
    { 1e3, 1e6, "1 kHz - 1 MHz" }, { 10, 1e6, "10 Hz - 1 MHz" },
};
#define NRANGES ((int)(sizeof RANGES / sizeof *RANGES))

static volatile sig_atomic_t g_stop;
static void on_signal(int s) { (void)s; g_stop = 1; }
static int g_fg;                         /* "run": messages to stderr */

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
/* the answer, trimmed; 0 ok */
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

/* what the sweep changes: asked before, set back after */
static const char *const SAVED[] = {
    ":ACQuire:POINts", ":ACQuire:TYPE", ":CHANnel1:DISPlay", ":CHANnel2:DISPlay",
    ":CHANnel1:SCALe", ":CHANnel2:SCALe", ":CHANnel1:OFFSet", ":CHANnel2:OFFSet",
    ":TIMebase:SCALe", ":TRIGger:SWEep", ":TRIGger:EDGe:SOURce", ":TRIGger:EDGe:LEVel",
    ":DDS:TYPE", ":DDS:FREQ", ":DDS:SWITch", ":RUNning",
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
    return 0;
}

static void restore_settings(void)
{
    for (int i = 0; i < NSAVED; i++)
        if (g_saved[i][0]) setf("%s %s", SAVED[i], g_saved[i]);
}

/* ------------------------------------------------------------- the record */
typedef struct {
    double fs, vdiv[2];
    int n;                               /* samples per channel */
    int8_t *x[2];
} rec_t;

static double hfield(const char *h, int at, int len)
{
    char b[16];
    memcpy(b, h + at, (size_t)len); b[len] = 0;
    return strtod(b, NULL);
}

/* both channels of the record now in memory; 0 ok */
static int read_record(rec_t *r, char *err, size_t el)
{
    char *buf;
    size_t len;
    memset(r, 0, sizeof *r);
    if (wave_fetch_mem(&buf, &len, err, el)) return -1;
    const char *h = buf;
    if (len < WAVE_HDR + 4000 || h[75] != '1' || h[76] != '1') {
        free(buf);
        snprintf(err, el, len < WAVE_HDR + 4000 ? "record too short" : "CH1 and CH2 are not both on");
        return -1;
    }
    r->fs = hfield(h, 79, 9);
    r->vdiv[0] = hfield(h, 47, 7);
    r->vdiv[1] = hfield(h, 54, 7);
    size_t data = len - WAVE_HDR;
    r->n = (int)(data / 2);
    r->x[0] = malloc((size_t)r->n);
    r->x[1] = malloc((size_t)r->n);
    if (!r->x[0] || !r->x[1] || r->fs <= 0 || r->vdiv[0] <= 0 || r->vdiv[1] <= 0) {
        free(r->x[0]); free(r->x[1]); free(buf);
        snprintf(err, el, "unexpected record header");
        return -1;
    }
    /* 2000-byte blocks, CH1 and CH2 in turn */
    const int8_t *d = (const int8_t *)(buf + WAVE_HDR);
    int k[2] = { 0, 0 };
    for (size_t b = 0; b * 2000 < data; b++) {
        int ch = (int)(b & 1);
        size_t m = data - b * 2000 < 2000 ? data - b * 2000 : 2000;
        for (size_t i = 0; i < m && k[ch] < r->n; i++) r->x[ch][k[ch]++] = d[b * 2000 + i];
    }
    r->n = k[0] < k[1] ? k[0] : k[1];
    free(buf);
    return 0;
}

static void free_record(rec_t *r) { free(r->x[0]); free(r->x[1]); }

/* DFT of one channel at w (radians per sample), Hann window, mean removed;
 * result in samples (ADC codes), scaled to the sine's peak amplitude */
static void dft(const int8_t *x, int n, double w, double *re, double *im)
{
    double mean = 0, sw = 0, sr = 0, si = 0;
    for (int i = 0; i < n; i++) mean += x[i];
    mean /= n;
    /* e^-jwi and cos(2 pi i / (n-1)) by rotation */
    double cr = 1, ci = 0, c1 = cos(w), s1 = -sin(w);
    double hc = 1, hs = 0, h1 = cos(2 * M_PI / (n - 1)), hs1 = sin(2 * M_PI / (n - 1));
    for (int i = 0; i < n; i++) {
        double win = 0.5 - 0.5 * hc, v = (x[i] - mean) * win;
        sw += win;
        sr += v * cr; si += v * ci;
        double t = cr * c1 - ci * s1; ci = cr * s1 + ci * c1; cr = t;
        t = hc * h1 - hs * hs1; hs = hc * hs1 + hs * h1; hc = t;
    }
    *re = 2 * sr / sw;
    *im = 2 * si / sw;
}

/* ------------------------------------------------------------- scales */
static double nice_up(double v)          /* the 1-2-5 step at or above v */
{
    double d = pow(10, floor(log10(v)));
    double m = v / d;
    return (m <= 1.0001 ? 1 : m <= 2.0001 ? 2 : m <= 5.0001 ? 5 : 10) * d;
}

static double timebase_for(double f)     /* >= 3 periods in 14 divisions */
{
    return nice_up(3.0 / f / 14.0);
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

/* CH1's frequency from its rising crossings of the mean, with a hysteresis of
 * a quarter of the peak-to-peak and linear interpolation; 0 if there is no
 * signal or not one full period. It tells a record taken after the generator
 * changed frequency from one taken before. */
static double est_freq(const int8_t *x, int n, double fs)
{
    int mn = 127, mx = -128;
    double mean = 0;
    for (int i = 0; i < n; i++) { mean += x[i]; if (x[i] < mn) mn = x[i]; if (x[i] > mx) mx = x[i]; }
    mean /= n;
    if (mx - mn < 16) return 0;
    double hy = (mx - mn) / 4.0, first = -1, last = -1, cand = -1;
    int armed = 0, periods = 0;
    for (int i = 1; i < n; i++) {
        if (x[i] < mean - hy) { armed = 1; cand = -1; continue; }
        if (!armed) continue;
        if (x[i - 1] < mean && x[i] >= mean)
            cand = i - 1 + (mean - x[i - 1]) / (double)(x[i] - x[i - 1]);
        if (x[i] > mean + hy && cand >= 0) {
            if (first < 0) first = cand; else periods++;
            last = cand; armed = 0; cand = -1;
        }
    }
    return periods && last > first ? periods * fs / (last - first) : 0;
}

/* ------------------------------------------------------------- state */
typedef struct { int shown, running, pid, points; char file[96], error[96]; } bstate_t;

static void state_write(const bstate_t *s)
{
    char tmp[64];
    snprintf(tmp, sizeof tmp, "%s.%d", BODE_STATE, (int)getpid());
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    fprintf(f, "# dsomod bode (bode.c)\nSHOWN=%d\nRUNNING=%d\nPID=%d\nPOINTS=%d\nFILE=%s\nERROR=%s\n",
            s->shown, s->running, s->pid, s->points, s->file, s->error);
    if (fclose(f) || rename(tmp, BODE_STATE)) unlink(tmp);
}

static void state_read(bstate_t *s)
{
    memset(s, 0, sizeof *s);
    conf_t c = {0};
    if (conf_load(&c, BODE_STATE)) return;
    s->shown = (int)conf_int(&c, "SHOWN", 0);
    s->running = (int)conf_int(&c, "RUNNING", 0);
    s->pid = (int)conf_int(&c, "PID", 0);
    s->points = (int)conf_int(&c, "POINTS", 0);
    snprintf(s->file, sizeof s->file, "%s", conf_get(&c, "FILE", ""));
    snprintf(s->error, sizeof s->error, "%s", conf_get(&c, "ERROR", ""));
}

static int bode_alive(void)
{
    int fd = open(BODE_LOCK, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (fd < 0) return 0;
    int busy = flock(fd, LOCK_EX | LOCK_NB) && errno == EWOULDBLOCK;
    close(fd);
    return busy;
}

static int bode_range(void)
{
    conf_t c = {0};
    conf_load(&c, BODE_CONF);
    long r = conf_int(&c, "RANGE", 0);
    return r >= 0 && r < NRANGES ? (int)r : 0;
}

/* ------------------------------------------------------------- the plot */
typedef struct { double f, db, deg, v1, v2; } point_t;

static void fmt_hz(char *b, size_t n, double f)
{
    if (f >= 1e6) snprintf(b, n, "%gM", f / 1e6);
    else if (f >= 1e3) snprintf(b, n, "%gk", f / 1e3);
    else snprintf(b, n, "%g", f);
}

static uint16_t map01(double v)          /* 0..1 -> 0..65535 */
{
    if (v < 0) v = 0;
    if (v > 1) v = 1;
    return (uint16_t)(v * 65535 + 0.5);
}

static void plot(ovl_t *o, const point_t *p, int np, double f1, double f2, const char *status, uint32_t scol)
{
    if (!o) return;
    double dmax = -1e9, dmin = 1e9, pmax = -1e9, pmin = 1e9;
    for (int i = 0; i < np; i++) {
        if (p[i].db > dmax) dmax = p[i].db;
        if (p[i].db < dmin) dmin = p[i].db;
        if (p[i].deg > pmax) pmax = p[i].deg;
        if (p[i].deg < pmin) pmin = p[i].deg;
    }
    if (!np) { dmax = 0; dmin = -40; pmax = 0; pmin = -90; }
    /* Both axes share the BODE_DIV grid rows: the smallest step at which all
     * points fit (a tenth of a division over the edge is let through), the
     * top at a multiple of it. The gain gets 1 dB of room above. */
    static const double DSTEP[] = { 5, 10, 20, 40, 80 }, PSTEP[] = { 15, 30, 45, 90, 180, 360 };
    double step = 0, dtop = 0, pstep = 0, ptop = 0;
    for (int i = 0; i < 5 && !step; i++) {
        double t = ceil((dmax + 1) / DSTEP[i]) * DSTEP[i];
        if (i == 4 || t - BODE_DIV * DSTEP[i] <= dmin + 0.1 * DSTEP[i]) { step = DSTEP[i]; dtop = t; }
    }
    for (int i = 0; i < 6 && !pstep; i++) {
        double t = ceil((pmax - 0.1 * PSTEP[i]) / PSTEP[i]) * PSTEP[i];
        if (i == 5 || t - BODE_DIV * PSTEP[i] <= pmin + 0.1 * PSTEP[i]) { pstep = PSTEP[i]; ptop = t; }
    }
    dtop += 0.0; ptop += 0.0;            /* ceil(-0.3) is -0: no "-0" label */
    double dbot = dtop - BODE_DIV * step, pbot = ptop - BODE_DIV * pstep;
    double lx1 = log10(f1), lx2 = log10(f2);

    ovl_panel_t *q = ovl_begin(o, OVL_P_GRAPH);
    uint32_t seq = q->seq;
    memset(q, 0, sizeof *q);
    q->seq = seq;
    char a[16], b[16];
    fmt_hz(a, sizeof a, f1); fmt_hz(b, sizeof b, f2);
    ovl_line(q, 0, 0xd8dee9, "Bode CH2/CH1  %s-%s Hz   gain dB   phase deg", a, b);
    ovl_line(q, 1, scol, "%s", status);
    q->x = 20; q->y = 30; q->w = 960; q->h = 940;
    q->box = OVL_BOX_SOLID; q->box_rgb = 0x0c1218; q->frame_rgb = 0x7b8794; q->grid_rgb = 0x39424e;
    int decades = (int)(lx2 - lx1 + 0.5);
    q->grid_x = (uint8_t)(decades > 0 ? decades : 1); q->grid_y = BODE_DIV;
    q->series[0].rgb = 0x39c5cf;                 /* gain */
    q->series[1].rgb = 0xf2a03d;                 /* phase */
    int n = np > OVL_PTS ? OVL_PTS : np;
    for (int i = 0; i < n; i++) {
        uint16_t x = map01((log10(p[i].f) - lx1) / (lx2 - lx1));
        q->series[0].x[i] = q->series[1].x[i] = x;
        q->series[0].y[i] = map01((dtop - p[i].db) / (dtop - dbot));
        q->series[1].y[i] = map01((ptop - p[i].deg) / (ptop - pbot));
    }
    q->series[0].n = q->series[1].n = (uint16_t)n;
    q->nseries = 2;
    int k = 0;
    for (int g = 0; g <= BODE_DIV && k < OVL_LABELS; g++, k++) {
        q->label[k].x = 0; q->label[k].y = map01(g / (double)BODE_DIV); q->label[k].rgb = 0x39c5cf;
        snprintf(q->label[k].text, sizeof q->label[k].text, "%+.0f", dtop - g * step);
    }
    for (int g = 0; g <= BODE_DIV && k < OVL_LABELS; g++, k++) {
        q->label[k].x = 65535; q->label[k].y = map01(g / (double)BODE_DIV); q->label[k].rgb = 0xf2a03d;
        snprintf(q->label[k].text, sizeof q->label[k].text, "%+.0f", ptop - g * pstep);
    }
    for (int d = 1; d < decades && k < OVL_LABELS; d++, k++) {   /* inner decade lines */
        q->label[k].x = map01((double)d / decades); q->label[k].y = 65535; q->label[k].rgb = 0x9aa5b1;
        fmt_hz(q->label[k].text, sizeof q->label[k].text, f1 * pow(10, d));
    }
    q->nlabels = (uint8_t)k;
    q->ttl = 65535; q->show = 1;
    ovl_end(o, OVL_P_GRAPH);
}

/* ------------------------------------------------------------- the sweep */
static void say(int bg, ovl_t *o, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static void say(int bg, ovl_t *o, const char *fmt, ...)
{
    char m[160];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(m, sizeof m, fmt, ap);
    va_end(ap);
    if (bg) toast_post(m); else fprintf(stderr, "bode: %s\n", m);
    (void)o;
}

static int next_csv(char *path, size_t n)
{
    for (int i = 1; i < 1000; i++) {
        snprintf(path, n, USB_ROOT "/dsomod_bode_%03d.csv", i);
        if (!file_exists(path)) return 0;
    }
    return -1;
}

/* a cancelled sweep never shows On again (stop() has written SHOWN=0) */
static void sweep_state(bstate_t *st)
{
    if (g_stop) st->shown = 0;
    state_write(st);
}

static int sweep(double f1, double f2, int ppd, int bg)
{
    int lk = open(BODE_LOCK, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (lk < 0 || flock(lk, LOCK_EX | LOCK_NB)) {
        if (!bg) fprintf(stderr, "bode: a sweep is running\n");
        return 1;
    }
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);

    bstate_t st = { .shown = 1, .running = 1, .pid = (int)getpid() };
    sweep_state(&st);
    ovl_t *o = ovl_map();
    static point_t pts[MAX_PTS];
    int np = 0, total = (int)ceil(log10(f2 / f1) * ppd - 1e-9) + 1;
    if (total > MAX_PTS) total = MAX_PTS;
    char err[160] = "", status[128], path[96] = "";
    FILE *csv = NULL;

    plot(o, pts, 0, f1, f2, "reading the settings ...", 0xd8dee9);
    if (save_settings(err, sizeof err)) {
        st.running = 0; snprintf(st.error, sizeof st.error, "%.90s", err); sweep_state(&st);
        plot(o, pts, 0, f1, f2, "phoenix does not answer", 0xff5a5a);
        say(bg, o, "Bode: %s", err);
        close(lk);
        return 1;
    }
    double p1 = 1, p2 = 1;
    char pa[24];
    if (!ask(":CHANnel1:PROBe?", pa, sizeof pa)) p1 = atof(pa) > 0 ? atof(pa) : 1;
    if (!ask(":CHANnel2:PROBe?", pa, sizeof pa)) p2 = atof(pa) > 0 ? atof(pa) : 1;
    double lo[2] = { 0.002 * p1, 0.002 * p2 }, hi[2] = { 10 * p1, 10 * p2 };

    /* the sweep's settings */
    setf(":RUNning ON");
    setf(":ACQuire:POINts 4000");
    setf(":ACQuire:TYPE NORMal");
    setf(":CHANnel1:DISPlay ON"); setf(":CHANnel2:DISPlay ON");
    setf(":CHANnel1:OFFSet 0"); setf(":CHANnel2:OFFSet 0");
    setf(":TRIGger:SWEep AUTO"); setf(":TRIGger:EDGe:SOURce CHANnel1");
    setf(":DDS:TYPE SINE"); setf(":DDS:SWITch ON");
    double vdiv[2] = { atof(g_saved[4]), atof(g_saved[5]) }, tb = 0;
    for (int c = 0; c < 2; c++) if (vdiv[c] < lo[c] || vdiv[c] > hi[c]) vdiv[c] = 1 * (c ? p2 : p1);
    setf(":CHANnel1:SCALe %g", vdiv[0]); setf(":CHANnel2:SCALe %g", vdiv[1]);
    /* Trigger on the sine's middle: at 20 and 50 ms/div phoenix gave no
     * record for 10 s and more while Auto found no trigger (emulator). */
    double level = 0;
    if (!ask(":DDS:OFFSet?", pa, sizeof pa)) level = atof(pa);
    setf(":TRIGger:EDGe:LEVel %g", level);

    if (usb_mounted() && !next_csv(path, sizeof path) && (csv = fopen(path, "w")))
        fputs("frequency (Hz),gain (dB),phase (deg),CH1 (Vpp),CH2 (Vpp)\r\n", csv);
    snprintf(st.file, sizeof st.file, "%s", csv ? path + sizeof USB_ROOT : "");

    int skipped = 0;
    double prev_deg = 0;
    /* how far CH1 may be from the generator frequency: well below one step */
    double tol = 0.4 * (pow(10, 1.0 / ppd) - 1);
    if (tol > 0.05) tol = 0.05;
    for (int i = 0; i < total && !g_stop; i++) {
        double f = i == total - 1 ? f2 : f1 * pow(10, (double)i / ppd);
        double want_tb = timebase_for(f);
        if (want_tb > TB_MAX) { skipped++; continue; }    /* would need scan mode */
        setf(":DDS:FREQ %g", f);
        if (want_tb != tb) { tb = want_tb; setf(":TIMebase:SCALe %g", tb); }
        char hz[16];
        fmt_hz(hz, sizeof hz, f);
        snprintf(status, sizeof status, "%d/%d  %s Hz ...", i + 1, total, hz);
        plot(o, pts, np, f1, f2, status, 0xd8dee9);
        /* Read until both channels fit and CH1 is at f: a record can still be
         * one from before the frequency change. */
        rec_t r;
        int ok = 0, nosig = 0;
        const char *why = "";
        for (int round = 0; round < 6 && !g_stop; round++) {
            nap_ms(250 + (long)(2.5 * 16 * tb * 1000));   /* two fresh records */
            if (read_record(&r, err, sizeof err)) break;
            double nv[2];
            for (int c = 0; c < 2; c++) nv[c] = rescale(r.x[c], r.n, r.vdiv[c], lo[c], hi[c]);
            if (nv[0] || nv[1]) {
                free_record(&r);
                why = "";
                for (int c = 0; c < 2; c++)
                    if (nv[c]) { vdiv[c] = nv[c]; setf(":CHANnel%d:SCALe %g", c + 1, nv[c]); }
                if (nv[0]) setf(":TRIGger:EDGe:LEVel %g", level);   /* (in case it moved) */
                continue;
            }
            double fe = est_freq(r.x[0], r.n, r.fs);
            if (fe > 0 && fabs(fe / f - 1) < tol) { ok = 1; break; }
            free_record(&r);
            why = fe > 0 ? "CH1 is not at the generator frequency" : "no signal on CH1";
            if (!fe && ++nosig >= 2) break;
        }
        if (g_stop) { if (ok) free_record(&r); break; }
        if (!ok && err[0]) { snprintf(st.error, sizeof st.error, "%.90s", err); break; }
        if (!ok && !why[0]) {                            /* V/div did not settle: take what there is */
            if (read_record(&r, err, sizeof err)) { snprintf(st.error, sizeof st.error, "%.90s", err); break; }
            double fe = est_freq(r.x[0], r.n, r.fs);
            if (fe > 0 && fabs(fe / f - 1) < tol) ok = 1;
            else { free_record(&r); why = fe > 0 ? "CH1 is not at the generator frequency" : "no signal on CH1"; }
        }
        if (!ok) {
            skipped++;
            if (g_fg) fprintf(stderr, "bode: %s Hz: %s\n", hz, why);
            continue;
        }
        double w = 2 * M_PI * f / r.fs, r1, i1, r2, i2;
        dft(r.x[0], r.n, w, &r1, &i1);
        dft(r.x[1], r.n, w, &r2, &i2);
        double a1 = hypot(r1, i1), a2 = hypot(r2, i2);
        double v1 = a1 * r.vdiv[0] / CODES_DIV, v2 = a2 * r.vdiv[1] / CODES_DIV;
        double periods = f * r.n / r.fs;
        free_record(&r);
        if (a1 < 8 || periods < 1.5) {                  /* no usable signal on CH1 */
            skipped++;
            if (!g_fg) continue;
            fprintf(stderr, "bode: %s Hz: no signal on CH1 (%.1f codes, %.1f periods)\n", hz, a1, periods);
            continue;
        }
        point_t *p = &pts[np];
        p->f = f;
        p->db = 20 * log10((v2 > 1e-12 ? v2 : 1e-12) / v1);
        double deg = (atan2(i2, r2) - atan2(i1, r1)) * 180 / M_PI;
        while (deg - prev_deg > 180) deg -= 360;
        while (deg - prev_deg < -180) deg += 360;
        p->deg = prev_deg = deg;
        p->v1 = 2 * v1; p->v2 = 2 * v2;
        np++;
        st.points = np;
        sweep_state(&st);
        if (csv) {
            fprintf(csv, "%g,%.3f,%.2f,%.4g,%.4g\r\n", p->f, p->db, p->deg, p->v1, p->v2);
            fflush(csv);
        }
        if (!bg) { printf("%g\t%.3f\t%.2f\t%.4g\t%.4g\n", p->f, p->db, p->deg, p->v1, p->v2); fflush(stdout); }
        snprintf(status, sizeof status, "%d/%d  %s Hz: %+.1f dB %+.0f deg", i + 1, total, hz, p->db, p->deg);
        plot(o, pts, np, f1, f2, status, 0xd8dee9);
    }
    restore_settings();
    if (csv) { fflush(csv); fsync(fileno(csv)); fclose(csv); sync(); }
    st.running = 0;
    if (g_stop) snprintf(status, sizeof status, "cancelled: %d points", np);
    else if (st.error[0]) snprintf(status, sizeof status, "stopped: %.36s", st.error);
    else {
        const char *base = strrchr(st.file, '/');
        snprintf(status, sizeof status, "%d points%s%s%.24s", np, skipped ? ", some skipped" : "",
                 csv ? ", " : "", csv ? (base ? base + 1 : st.file) : "");
    }
    plot(o, pts, np, f1, f2, status, st.error[0] ? 0xff5a5a : 0x7fd17f);
    if (g_stop) { st.shown = 0; if (o) ovl_hide(o, OVL_P_GRAPH); }
    sweep_state(&st);
    if (!g_stop) {
        if (st.error[0]) say(bg, o, "Bode stopped: %s", st.error);
        else if (bg) say(bg, o, "Bode: %d points%s%s", np, csv ? " in " : "", csv ? st.file : "");
    }
    close(lk);
    return st.error[0] ? 1 : 0;
}

/* ------------------------------------------------------------- commands */
static int start(void)
{
    if (bode_alive()) {
        bstate_t s;
        state_read(&s);
        puts(s.shown ? "Bode: a sweep is running" : "Bode: the last sweep is still stopping, try again");
        return 0;
    }
    if (!scpi_available()) { puts("Bode: phoenix's SCPI hook is not running"); return 1; }
    char self[256] = "/usr/bin/dsomod";
    ssize_t n = readlink("/proc/self/exe", self, sizeof self - 1);
    if (n > 0) self[n] = 0;
    bstate_t s = { .shown = 1, .running = 1 };
    state_write(&s);                     /* (the item shows On at once) */
    fflush(stdout);
    pid_t p = fork();
    if (p < 0) { s.shown = s.running = 0; state_write(&s); puts("Bode: cannot start"); return 1; }
    if (p == 0) {
        setsid();
        if (fork() == 0) {
            int nul = open("/dev/null", O_RDWR);
            if (nul >= 0) { dup2(nul, 0); dup2(nul, 1); dup2(nul, 2); if (nul > 2) close(nul); }
            execl(self, "dsomod", "bode", "run", "--bg", (char *)NULL);
            _exit(127);
        }
        _exit(0);
    }
    waitpid(p, NULL, 0);
    printf("Bode: sweep %s; CH1 = generator, CH2 = circuit output\n", RANGES[bode_range()].name);
    return 0;
}

/* wait: for the sweep to have put the settings back. Not from the menu: the
 * menu's command runs on phoenix's UI thread, and the sweep's SCPI calls
 * wait for that thread, so waiting there only ends in the menu's timeout.
 * A cancelled sweep takes its plot away and writes SHOWN=0 itself. */
static int stop(int wait)
{
    bstate_t s;
    state_read(&s);
    if (bode_alive()) {
        if (s.pid > 1) kill(s.pid, SIGTERM);
        if (!wait) {
            s.shown = 0;                 /* (what the item shows now) */
            state_write(&s);
            puts("Bode: cancelled, the settings are put back");
            return 0;
        }
        for (int i = 0; i < 200 && bode_alive(); i++) nap_ms(50);
        if (bode_alive()) { puts("Bode: did not stop"); return 1; }
        puts("Bode: cancelled, settings put back");
    } else {
        puts("Bode plot off");
    }
    ovl_t *o = ovl_map();
    if (o) ovl_hide(o, OVL_P_GRAPH);
    state_read(&s);
    s.shown = 0; s.running = 0;
    state_write(&s);
    return 0;
}

int bode_switch(const char *v)
{
    if (!strcmp(v, "1")) return start();
    if (!strcmp(v, "0")) return stop(0);
    puts("usage: dsomod native bode 0|1");
    return 2;
}

int bode_set_range(const char *v)
{
    int r = v && v[0] >= '0' && v[0] < '0' + NRANGES && !v[1] ? v[0] - '0' : -1;
    if (r < 0) { puts("usage: dsomod bode range 0-3"); return 2; }
    conf_t c = {0};
    conf_load(&c, BODE_CONF);
    conf_set_int(&c, "RANGE", r);
    if (conf_save(&c, BODE_CONF, "# dsomod Bode plot (Wave Gen > Bode Range): RANGE 0-3, PPD points per decade\n")) {
        puts("Bode: cannot save the setting");
        return 1;
    }
    printf("Bode range %s%s\n", RANGES[r].name, bode_alive() ? " (from the next sweep)" : "");
    return 0;
}

int cmd_bode(int argc, char **argv)
{
    const char *c = argc > 1 ? argv[1] : "status";
    if (!strcmp(c, "start")) return start();
    if (!strcmp(c, "stop")) return stop(1);
    if (!strcmp(c, "range")) return bode_set_range(argc > 2 ? argv[2] : NULL);
    if (!strcmp(c, "status")) {
        bstate_t s;
        state_read(&s);
        int alive = bode_alive();
        printf("bode: %s, range %s\n", alive ? "sweeping" : s.shown ? "plot shown" : "off", RANGES[bode_range()].name);
        if (s.points || s.file[0]) printf("points: %d%s%s\n", s.points, s.file[0] ? ", file " USB_ROOT "/" : "", s.file);
        if (!alive && s.error[0]) printf("last stop: %s\n", s.error);
        return 0;
    }
    if (!strcmp(c, "run")) {
        conf_t cf = {0};
        conf_load(&cf, BODE_CONF);
        int r = bode_range(), bg = 0;
        double f1 = RANGES[r].f1, f2 = RANGES[r].f2;
        int ppd = (int)conf_int(&cf, "PPD", 10);
        for (int i = 2; i < argc; i++) {
            if (!strcmp(argv[i], "--bg")) bg = 1;
            else if (!strcmp(argv[i], "-f") && i + 1 < argc) f1 = atof(argv[++i]);
            else if (!strcmp(argv[i], "-t") && i + 1 < argc) f2 = atof(argv[++i]);
            else if (!strcmp(argv[i], "-n") && i + 1 < argc) ppd = atoi(argv[++i]);
            else { fprintf(stderr, "bode run: unknown %s\n", argv[i]); return 2; }
        }
        if (!(f1 >= 1 && f2 > f1 && f2 <= 25e6) || ppd < 1 || ppd > 50) {
            fprintf(stderr, "bode run: want 1 <= F1 < F2 <= 25 MHz, 1-50 points per decade\n");
            return 2;
        }
        g_fg = !bg;
        return sweep(f1, f2, ppd, bg);
    }
    fprintf(stderr, "usage: dsomod bode start | stop | status | range 0-3 | run [-f F1] [-t F2] [-n PPD]\n");
    return 2;
}
