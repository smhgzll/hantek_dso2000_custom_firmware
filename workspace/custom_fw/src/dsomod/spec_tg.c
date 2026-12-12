/* spec_tg.c - the spectrum analyzer's tracking generator: a stepped sweep
 * of the D models' built-in generator with the response measured on the
 * scope's own channels (scalar network analysis; docs/SPECTRUM_ARCHITECTURE.md).
 *
 * Wiring: generator -> T -> CH1 (the DUT's input) and the DUT -> CH2 (its
 * output). Each point: :DDS:FREQ f, a time base with at least 5 periods on
 * the screen (never slower than 50 ms/div: phoenix's scan mode), wait for a
 * capture made after the change, then a single-frequency DFT at exactly f
 * (Hann window) on both channels: gain = |X2| / |X1| (TGM_RATIO: the
 * generator's own level and flatness cancel), or |X2| against the set
 * amplitude (TGM_CH2: CH1 free, the generator's real level is not known).
 * A channel that clips or fills less than 2 divisions gets a new V/div and
 * the point is measured again (up to 4 times): one tone per point, so
 * auto-ranging really extends the range. The job (spec_job.c) calls
 * stg_step from its loop, so the screen and the keys stay live; settings
 * the sweep changes are asked for first and put back by stg_stop.
 * Range: the generator's 1 Hz - 25 MHz, frequencies below about 7 Hz are
 * skipped (they would need scan mode). Scalar only: no calibrated phase.
 */
#include "spec.h"
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#define TB_MAX 0.05                 /* s/div: slower is scan mode */
#define TB_MIN 5e-9
enum { PH_SET, PH_WAIT, PH_MEAS };

static int64_t now_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}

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

static double nice_up(double v)          /* the 1-2-5 step at or above v */
{
    double d = pow(10, floor(log10(v)));
    double m = v / d;
    return (m <= 1.0001 ? 1 : m <= 2.0001 ? 2 : m <= 5.0001 ? 5 : 10) * d;
}

/* settings the sweep changes */
static const char *const SAVED[] = {
    ":ACQuire:TYPE", ":CHANnel1:DISPlay", ":CHANnel2:DISPlay", ":CHANnel1:SCALe", ":CHANnel2:SCALe",
    ":TIMebase:SCALe", ":TRIGger:SWEep", ":TRIGger:EDGe:SOURce", ":DDS:TYPE", ":DDS:FREQ", ":DDS:AMP",
    ":DDS:WAVE:MODE", ":DDS:BURSt:SWITch", ":DDS:SWITch",
};
#define NSAVED ((int)(sizeof SAVED / sizeof *SAVED))

int stg_available(const spec_acq_t *a, char *why, size_t n)
{
    if (!a->has_gen) { snprintf(why, n, "no built-in generator (D models only): use an external one"); return 0; }
    if (bode_busy()) { snprintf(why, n, "the Bode plot's sweep uses the generator"); return 0; }
    if (curve_busy()) { snprintf(why, n, "the curve tracer uses the generator"); return 0; }
    if (arb_busy()) { snprintf(why, n, "the arbitrary waveform job uses the generator"); return 0; }
    why[0] = 0;
    return 1;
}

int stg_start(spec_tg_t *t, const spec_set_t *s, spec_acq_t *a, char *err, size_t el)
{
    if (!stg_available(a, err, el)) return -1;
    double f1 = s->tgstart, f2 = s->tgstop;
    if (f1 < 1) f1 = 1;
    if (f2 > 25e6) f2 = 25e6;
    if (f2 <= f1) { snprintf(err, el, "stop must be above start"); return -1; }
    int n = s->tgpts < 3 ? 3 : s->tgpts > SPEC_TG_MAX ? SPEC_TG_MAX : s->tgpts;
    if (!t->running) {
        t->nsaved = 0;
        for (int i = 0; i < NSAVED; i++) {
            char q[48];
            snprintf(q, sizeof q, "%s?", SAVED[i]);
            if (ask(q, t->saved[i], sizeof t->saved[i])) { snprintf(err, el, "phoenix does not answer %s", q); return -1; }
            t->nsaved = i + 1;
        }
    }
    t->n = n;
    for (int i = 0; i < n; i++)
        t->f[i] = s->tglog ? f1 * pow(f2 / f1, (double)i / (n - 1)) : f1 + (f2 - f1) * i / (n - 1);
    memset(t->ok, 0, sizeof t->ok);
    memset(t->fail, 0, sizeof t->fail);
    t->done = 0; t->idx = 0; t->phase = PH_SET; t->tries = 0;
    t->msg[0] = 0;
    setf(":ACQuire:TYPE NORMal");
    setf(":CHANnel2:DISPlay ON");
    if (s->tgmode == TGM_RATIO) setf(":CHANnel1:DISPlay ON");
    setf(":TRIGger:SWEep AUTO");
    setf(":TRIGger:EDGe:SOURce CHANnel%d", s->tgmode == TGM_RATIO ? 1 : 2);
    setf(":DDS:WAVE:MODE OFF"); setf(":DDS:BURSt:SWITch OFF");
    setf(":DDS:TYPE SINE");
    setf(":DDS:AMP %g", s->tgamp);
    setf(":DDS:SWITch ON");
    for (int c = 0; c < 2; c++) t->vdiv[c] = a->vdiv[c] > 0 ? a->vdiv[c] : 1;
    t->tdiv = a->tdiv;
    t->running = 1;
    return 0;
}

void stg_stop(spec_tg_t *t, spec_acq_t *a)
{
    if (!t->running && !t->nsaved) return;
    for (int i = 0; i < t->nsaved; i++)
        if (t->saved[i][0] && !dds_off(SAVED[i], t->saved[i])) setf("%s %s", SAVED[i], t->saved[i]);
    if (t->nsaved >= 6) {
        a->vdiv[0] = atof(t->saved[3]); a->vdiv[1] = atof(t->saved[4]); a->tdiv = atof(t->saved[5]);
    }
    t->nsaved = 0;
    t->running = 0;
}

/* Hann window (Q15) for n samples and its sum (as sfft_dft_at weighs it), kept */
static const int16_t *hann(int n, double *sum)
{
    static int16_t *w;
    static int wn;
    static double ws;
    if (wn != n) {
        int16_t *p = realloc(w, (size_t)n * 2);
        if (!p) return NULL;
        w = p; wn = n; ws = 0;
        for (int i = 0; i < n; i++) {
            w[i] = (int16_t)lrint(32767 * (0.5 - 0.5 * cos(2 * M_PI * i / n)));
            ws += w[i] / 32768.0;
        }
    }
    *sum = ws;
    return w;
}

/* the amplitude (V peak) and phase of the tone at f in x */
static double tone(const int16_t *x, int n, double fs, double f, double vpc, double *ph)
{
    double ws;
    const int16_t *w = hann(n, &ws);
    if (!w || ws <= 0) return 0;
    double re, im;
    sfft_dft_at(x, w, n, f / fs, &re, &im);
    *ph = atan2(im, re);
    return 2 * sqrt(re * re + im * im) / ws * vpc;
}

/* V/div for a channel, or 0 if it fits: 2..7 divisions, not clipped */
static double rescale(const int16_t *x, int n, double vpc, double vdiv, int clipped)
{
    int mn = 32767, mx = -32768;
    for (int i = 0; i < n; i++) { if (x[i] < mn) mn = x[i]; if (x[i] > mx) mx = x[i]; }
    double pp = (mx - mn) * vpc / vdiv, want = vdiv;
    if (clipped) want = nice_up(vdiv * 2.01);
    else if (pp > 7) want = nice_up(vdiv * pp / 5);
    else if (pp < 2) want = nice_up(vdiv * (pp > 0.2 ? pp : 0.2) / 5);
    if (want < 0.002) want = 0.002;
    if (want > 10) want = 10;
    return fabs(want - vdiv) > vdiv * 0.01 ? want : 0;
}

int stg_step(spec_tg_t *t, const spec_set_t *s, spec_acq_t *a, const int16_t *x1, const int16_t *x2, int n, int fresh)
{
    if (!t->running) return 0;
    if (t->idx >= t->n) { t->running = 0; return 0; }
    double f = t->f[t->idx];
    switch (t->phase) {
    case PH_SET: {
        double tb = nice_up(5.0 / f / SPEC_DIVS_H);
        if (tb < TB_MIN) tb = TB_MIN;
        if (tb > TB_MAX) {                               /* would need scan mode */
            t->ok[t->idx] = 0;
            t->idx++; t->done = t->idx;
            snprintf(t->msg, sizeof t->msg, "%.3g Hz skipped: below what 50 ms/div shows", f);
            return 1;
        }
        setf(":DDS:FREQ %.6f", f);
        if (fabs(tb / (t->tdiv > 0 ? t->tdiv : 1) - 1) > 0.01) { setf(":TIMebase:SCALe %g", tb); t->tdiv = tb; a->tdiv = tb; }
        t->t_set = now_us();
        t->phase = PH_WAIT;
        t->tries = 0;
        t->nfresh = 0;
        t->stale = 0;
        return 1;
    }
    case PH_WAIT: {
        /* a capture that began after the change. phoenix waits 0.5 s after
         * any settings command and keeps a queue of two frames, so: two
         * screens' time plus 0.65 s, then the second new frame after that */
        int64_t settle = (int64_t)(2 * SPEC_DIVS_H * t->tdiv * 1e6) + 650000;
        if (fresh && a->t_us > t->t_set + settle && ++t->nfresh >= 2) t->phase = PH_MEAS;
        else if (now_us() - t->t_set > 12000000) {
            t->ok[t->idx] = 0;
            snprintf(t->msg, sizeof t->msg, "no capture at %.4g Hz", f);
            t->idx++; t->done = t->idx; t->phase = PH_SET;
        }
        return 1;
    }
    case PH_MEAS: {
        if (!x2 || n < 64 || a->fs <= 2 * f) {
            snprintf(t->msg, sizeof t->msg, a->fs <= 2 * f ? "sample rate too low for %.4g Hz" : "no CH2 samples", f);
            t->ok[t->idx] = 0;
            t->idx++; t->done = t->idx; t->phase = PH_SET;
            return 1;
        }
        int ratio = s->tgmode == TGM_RATIO;
        double nv[2] = { 0, 0 };
        if (t->tries < 4) {
            if (ratio && x1) nv[0] = rescale(x1, n, a->vpc[0], t->vdiv[0], a->clipped[0]);
            nv[1] = rescale(x2, n, a->vpc[1], t->vdiv[1], a->clipped[1]);
        }
        if (nv[0] || nv[1]) {
            for (int c = 0; c < 2; c++)
                if (nv[c]) { setf(":CHANnel%d:SCALe %g", c + 1, nv[c]); t->vdiv[c] = nv[c]; a->vdiv[c] = nv[c]; }
            t->tries++;
            t->t_set = now_us();
            t->nfresh = 0;
            t->phase = PH_WAIT;
            return 1;
        }
        /* the reference channel must hold the tone just set: a frame from
         * before the change (phoenix re-windows the old capture for a new
         * time base) has another frequency. Wait for the next one */
        const int16_t *xr = ratio && x1 ? x1 : x2;
        double unc, fm = spd_counter(xr, n, a->fs, f, &unc);
        if (!(fabs(fm - f) <= 0.02 * f + 2 * a->fs / n) && t->stale < 6) {
            t->stale++;
            t->nfresh = 1;
            t->phase = PH_WAIT;
            return 1;
        }
        double p1 = 0, p2 = 0;
        double a2 = tone(x2, n, a->fs, f, a->vpc[1], &p2);
        double g;
        if (ratio) {
            double a1 = x1 ? tone(x1, n, a->fs, f, a->vpc[0], &p1) : 0;
            if (a1 <= 0) { t->ok[t->idx] = 0; snprintf(t->msg, sizeof t->msg, "no signal on CH1 at %.4g Hz", f); }
            g = a1 > 0 ? 20 * log10((a2 > 1e-12 ? a2 : 1e-12) / a1) : -200;
        } else g = 20 * log10((a2 > 1e-12 ? a2 : 1e-12) / (s->tgamp / 2));
        double ph = (p2 - p1) * 180 / M_PI;
        while (ph > 180) ph -= 360;
        while (ph <= -180) ph += 360;
        t->g_db[t->idx] = g;
        t->ph[t->idx] = ph;
        t->ok[t->idx] = g > -199;
        t->idx++;
        t->done = t->idx;
        t->phase = PH_SET;
        if (t->idx >= t->n) {
            t->sweeps++;
            if (s->tgcont) { t->idx = 0; }
            else { stg_stop(t, a); snprintf(t->msg, sizeof t->msg, "sweep done; phoenix's settings put back"); }
            return 2;                                    /* a sweep finished */
        }
        return 1;
    }
    }
    return 1;
}

int stg_normalize(spec_tg_t *t)
{
    if (t->done < t->n || t->n < 2) return -1;
    memcpy(t->norm, t->g_db, sizeof t->norm);
    t->norm_n = t->n;
    t->norm_f0 = t->f[0];
    t->norm_f1 = t->f[t->n - 1];
    return 0;
}

/* the limit table at f (dB; linear interpolation in log f); 0 none there */
static int lim_at(const double *lf, const double *lh, const double *ll, int nl, double f, double *hi, double *lo)
{
    if (nl < 2 || f < lf[0] || f > lf[nl - 1]) return 0;
    int j = 0;
    while (j < nl - 2 && lf[j + 1] < f) j++;
    double u = lf[j + 1] > lf[j] ? (log(f) - log(lf[j])) / (log(lf[j + 1]) - log(lf[j])) : 0;
    *hi = lh[j] + u * (lh[j + 1] - lh[j]);
    *lo = ll[j] + u * (ll[j + 1] - ll[j]);
    return 1;
}

void stg_results(spec_tg_t *t, const spec_set_t *s, const double *lim_f, const double *lim_hi,
                 const double *lim_lo, int nlim)
{
    int n = t->done;
    double mx = -1e9;
    int im = -1;
    for (int i = 0; i < n; i++) {
        if (!t->ok[i]) continue;
        double g = t->g_db[i] - (s->tgnorm && t->norm_n == t->n ? t->norm[i] : 0);
        if (g > mx) { mx = g; im = i; }
    }
    t->bw3_lo = t->bw3_hi = 0;
    if (im < 0) return;
    t->max_db = mx; t->f_max = t->f[im]; t->il_db = -mx;
    /* -3 dB crossings either side of the maximum, interpolated in log f */
    double lv = mx - 3;
    t->bw3_lo = t->f[0];
    for (int i = im; i > 0; i--) {
        double ga = t->g_db[i - 1] - (s->tgnorm && t->norm_n == t->n ? t->norm[i - 1] : 0);
        double gb = t->g_db[i] - (s->tgnorm && t->norm_n == t->n ? t->norm[i] : 0);
        if (t->ok[i - 1] && ga < lv && gb >= lv) {
            double u = (lv - ga) / (gb - ga);
            t->bw3_lo = exp(log(t->f[i - 1]) + u * (log(t->f[i]) - log(t->f[i - 1])));
            break;
        }
    }
    t->bw3_hi = 0;
    for (int i = im; i + 1 < n; i++) {
        double ga = t->g_db[i] - (s->tgnorm && t->norm_n == t->n ? t->norm[i] : 0);
        double gb = t->g_db[i + 1] - (s->tgnorm && t->norm_n == t->n ? t->norm[i + 1] : 0);
        if (t->ok[i + 1] && ga >= lv && gb < lv) {
            double u = (ga - lv) / (ga - gb);
            t->bw3_hi = exp(log(t->f[i]) + u * (log(t->f[i + 1]) - log(t->f[i])));
            break;
        }
    }
    /* the limit test of a finished sweep */
    if (s->limit && nlim >= 2 && n == t->n) {
        int fails = 0;
        for (int i = 0; i < n; i++) {
            double hi, lo;
            t->fail[i] = 0;
            if (!t->ok[i] || !lim_at(lim_f, lim_hi, lim_lo, nlim, t->f[i], &hi, &lo)) continue;
            double g = t->g_db[i] - (s->tgnorm && t->norm_n == t->n ? t->norm[i] : 0);
            if (g > hi || (lo > -299 && g < lo)) { t->fail[i] = 1; fails++; }
        }
        t->fails_last = fails;
        if (!fails) t->passes++;
    }
}
