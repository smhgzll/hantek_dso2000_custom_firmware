/* spec_emi.c - EMI pre-compliance detectors (spec_emi.h): the CISPR band
 * table, the Gaussian IF envelope and the peak, quasi-peak and
 * CISPR-average detectors. Pre-compliance only: not a CISPR 16-1-1
 * receiver. Checked on a PC by tests/spectrum/test_emi.py.
 *
 * Envelope: the record is scaled up to fill int16 (so the DDC's integer
 * output keeps fraction bits), mixed down by f and decimated by sfft.c's
 * DDC to 256 to 512 times bw6, then filtered by the Gaussian (Q30 taps,
 * 64-bit sums) at every R-th output (the envelope at 32 to 64 bw6). The
 * DDC decimates only so far because its output is rounded to whole
 * units: an impulse leaves a few outputs, and at 32 bw6 their rounding
 * would move its envelope by up to 1 %. Integer per sample; the magnitude
 * of each envelope value is computed in double.
 *
 * Detector: C charged through Rc while the envelope is above its voltage
 * and discharged through Rd; each step is the exact solution for an input
 * constant over the step (so a steady sine settles at the same voltage for
 * any step), then the meter's two first-order sections. A record that
 * repeats is not simulated for seconds: the detector's voltage at the loop
 * start in the periodic steady state is the root of V -> (V after one loop)
 * - V (regula falsi, Illinois), the meter's state its affine fixed point.
 */
#include "spec_emi.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#define SQRT2 1.41421356237309504880

/* ---------------------------------------------------------------- bands */
/* cispr.json: Spike / R&S FPC / data sheets; the C/D meter 100 ms is recalled */
static const semi_band_t BANDS[3] = {
    { "A", 9e3, 150e3, 200.0, 45e-3, 500e-3, 160e-3, 160e-3 },
    { "B", 150e3, 30e6, 9e3, 1e-3, 160e-3, 160e-3, 160e-3 },
    { "C/D", 30e6, 1e9, 120e3, 1e-3, 550e-3, 100e-3, 100e-3 },
};

const semi_band_t *semi_band(int band)
{
    band &= 0xff;                               /* flags (SEMI_QP_RECT) aside */
    return band >= SEMI_A && band <= SEMI_C ? &BANDS[band - SEMI_A] : NULL;
}

double semi_bimp(double bw6)
{
    return bw6 * sqrt(M_PI) / (2 * sqrt(log(2.0)));
}

/* ---------------------------------------------------------------- envelope plan */
#define DDC_RATE    256.0   /* the DDC's output rate: at least 256 bw6 */
#define ENV_RATE    32.0    /* the envelope's rate: at least 32 bw6 */
#define ALIAS_BW6   2.0     /* nothing may alias within +-2 bw6 (the Gaussian is -96 dB there) */
#define DDC_HALF_TW 3.0     /* Blackman sinc: -74 dB from 2.75 / taps past the cutoff */

typedef struct { int D, R, L, G, nd, ne; double cut, dt, t0; } plan_t;

static int mkplan(int n, double fs, double bw6, plan_t *p)
{
    memset(p, 0, sizeof *p);
    if (n < 0 || !(fs > 0) || !(bw6 > 0) || fs < 4 * bw6 || fs > 1e8 * bw6) return -1;
    double r = fs / (DDC_RATE * bw6);
    p->D = r >= 2 ? (int)r : 1;
    double fd = fs / p->D;
    if (p->D == 1) {                            /* no decimation: a 3-tap Blackman sinc is [0 1 0] */
        p->L = 3;
        p->cut = 0.25;
    } else {
        p->cut = 0.5 / p->D;                    /* -6 dB at fd / 2 */
        double half = fd / 2 - ALIAS_BW6 * bw6; /* stop band from fd - 2 bw6 on */
        p->L = (int)ceil(DDC_HALF_TW * fs / half) | 1;
    }
    p->R = fd / (ENV_RATE * bw6) >= 2 ? (int)(fd / (ENV_RATE * bw6)) : 1;
    p->G = 2 * (int)(SEMI_GAUSS_K * fd / semi_bimp(bw6)) + 1;
    p->nd = n >= p->L ? (n - p->L) / p->D + 1 : 0;
    p->ne = p->nd >= p->G ? (p->nd - p->G) / p->R + 1 : 0;
    p->dt = (double)p->D * p->R / fs;
    /* DDC output k is centred on sample k D + (L - 1) / 2, envelope value j
     * on DDC output j R + (G - 1) / 2 */
    p->t0 = ((p->G - 1) / 2.0 * p->D + (p->L - 1) / 2.0) / fs;
    return 0;
}

int semi_env_plan(int n, double fs, double bw6, double *dt, double *t0)
{
    plan_t p;
    if (mkplan(n, fs, bw6, &p)) return -1;
    if (dt) *dt = p.dt;
    if (t0) *t0 = p.t0;
    return p.ne;
}

int semi_env_min_n(double fs, double bw6)
{
    plan_t p;
    if (mkplan(0, fs, bw6, &p)) return -1;
    return p.L + (p.G - 1) * p.D;
}

/* ---------------------------------------------------------------- envelope */
void semi_env_free(semi_env_t *e)
{
    sddc_free(&e->ddc);
    free(e->g);
    free(e->xs);
    free(e->iq);
    memset(e, 0, sizeof *e);
}

int semi_env_init(semi_env_t *e, int n, double fs, double bw6)
{
    plan_t p;
    memset(e, 0, sizeof *e);
    if (mkplan(n, fs, bw6, &p)) return -1;
    e->n = n; e->fs = fs; e->bw6 = bw6;
    e->D = p.D; e->R = p.R; e->G = p.G; e->nd = p.nd; e->ne = p.ne; e->dt = p.dt; e->t0 = p.t0;
    if (!p.ne) return 0;                        /* too short: nothing to set up */
    if (sddc_init(&e->ddc, p.D, p.L, p.cut)) { memset(e, 0, sizeof *e); return -1; }
    e->g = malloc((size_t)p.G * sizeof *e->g);
    e->xs = malloc((size_t)n * sizeof *e->xs);
    e->iq = malloc((size_t)p.nd * 2 * sizeof *e->iq);
    double *gd = malloc((size_t)p.G * sizeof *gd);
    if (!e->g || !e->xs || !e->iq || !gd) { free(gd); semi_env_free(e); return -1; }
    /* the Gaussian h(t) = B_imp exp(-pi (B_imp t)^2) sampled at fs / D, unit DC gain */
    double bt = semi_bimp(bw6) * p.D / fs, c = (p.G - 1) / 2.0, s = 0;
    for (int k = 0; k < p.G; k++) {
        gd[k] = exp(-M_PI * (bt * (k - c)) * (bt * (k - c)));
        s += gd[k];
    }
    for (int k = 0; k < p.G; k++) e->g[k] = (int32_t)lrint(gd[k] / s * 1073741824.0);
    free(gd);
    return 0;
}

int semi_env_run(semi_env_t *e, const int16_t *x, double vpc, double f, float *env, int max)
{
    if (!e || e->ne <= 0 || !x || !env || max <= 0) return 0;
    int n = e->n, lo = 0, hi = 0, G = e->G, s = 0;
    for (int i = 0; i < n; i++) {
        if (x[i] < lo) lo = x[i];
        if (x[i] > hi) hi = x[i];
    }
    /* scale by 2^s: 8-bit codes gain 7 or 8 fraction bits at the DDC's output */
    while (s < 14 && hi * (2 << s) <= 32767 && lo * (2 << s) >= -32768) s++;
    int32_t m = (int32_t)1 << s;
    for (int i = 0; i < n; i++) e->xs[i] = (int16_t)(x[i] * m);
    int nd = sddc_run(&e->ddc, e->xs, n, f / e->fs, e->iq, e->nd);
    int ne = nd >= G ? (nd - G) / e->R + 1 : 0;
    if (ne > max) ne = max;
    /* iq is A / 2 for a tone of amplitude A (times 2^s), the taps sum to 2^30 */
    double sc = 2.0 * vpc / ((double)m * 1073741824.0);
    int c = (G - 1) / 2;
    for (int j = 0; j < ne; j++) {
        const int32_t *p = e->iq + 2 * j * e->R;
        int64_t si = (int64_t)e->g[c] * p[2 * c], sq = (int64_t)e->g[c] * p[2 * c + 1];
        for (int k = 0; k < c; k++) {             /* symmetric taps: one product per pair */
            int q = G - 1 - k;
            si += (int64_t)e->g[k] * (p[2 * k] + p[2 * q]);
            sq += (int64_t)e->g[k] * (p[2 * k + 1] + p[2 * q + 1]);
        }
        double a = (double)si, b = (double)sq;
        env[j] = (float)(sqrt(a * a + b * b) * sc);
    }
    return ne > 0 ? ne : 0;
}

int semi_envelope(const int16_t *x, int n, double fs, double vpc, double f, double bw6,
                  float *env, int max, double *dt)
{
    semi_env_t e;
    if (!x || !env || semi_env_init(&e, n, fs, bw6)) return -1;
    if (dt) *dt = e.dt;
    int r = semi_env_run(&e, x, vpc, f, env, max);
    semi_env_free(&e);
    return r;
}

/* ---------------------------------------------------------------- rectifier model */
/* SEMI_QP_RECT: the diode on the IF carrier. Averaged over a carrier cycle
 * the charging current is (e / (pi Rc)) fc(V / e), fc(c) = sin a - a c with
 * a = acos c (the conduction half-angle), so a steady sine leaves C at
 * c_inf e with fc(c_inf) / c_inf = pi Rc / Rd. Rc C is chosen so that the
 * sine's step response reaches 63 % of c_inf e in tc (the definition of
 * the charge time constant); Rd C = td as before. */
#define FC_N 1024
static float g_fc[FC_N + 2];               /* fc at c = i / FC_N */
static double g_t1[3], g_cinf[3];          /* per band: Rc C and c_inf */

static double fcond(double c)
{
    if (c >= 1) return 0;
    if (c < 0) c = 0;
    double x = c * FC_N;
    int i = (int)x;
    return g_fc[i] + (x - i) * (g_fc[i + 1] - g_fc[i]);
}

/* c_inf for Rc C = t1: the root of fc(c) - c pi t1 / td (decreasing in c) */
static double rect_cinf(double t1, double td)
{
    double lo = 0, hi = 1, k = M_PI * t1 / td;
    for (int it = 0; it < 60; it++) {
        double m = 0.5 * (lo + hi);
        if (fcond(m) > m * k) lo = m; else hi = m;
    }
    return 0.5 * (lo + hi);
}

/* the time a sine step takes from 0 to 63 % of c_inf: the integral of
 * dc / (dc/dt) (Simpson) */
static double rect_t63(double t1, double td)
{
    double ce = (1 - exp(-1.0)) * rect_cinf(t1, td), s = 0;
    enum { NS = 200 };
    for (int i = 0; i <= NS; i++) {
        double c = ce * i / NS, w = i == 0 || i == NS ? 1 : i % 2 ? 4 : 2;
        s += w / (fcond(c) / (M_PI * t1) - c / td);
    }
    return s * ce / NS / 3;
}

static void rect_init(int i, const semi_band_t *b)
{
    if (g_t1[i] > 0) return;
    if (!(g_fc[0] > 0)) {
        for (int k = 0; k <= FC_N; k++) {
            double c = (double)k / FC_N;
            g_fc[k] = (float)(sqrt(1 - c * c) - c * acos(c));
        }
        g_fc[FC_N + 1] = 0;
    }
    double lo = log(1e-3 * b->tc_charge), hi = log(10 * b->tc_charge);
    for (int it = 0; it < 60; it++) {                /* t63 grows with Rc C */
        double m = 0.5 * (lo + hi);
        if (rect_t63(exp(m), b->tc_discharge) < b->tc_charge) lo = m; else hi = m;
    }
    g_cinf[i] = rect_cinf(exp(0.5 * (lo + hi)), b->tc_discharge);
    g_t1[i] = exp(0.5 * (lo + hi));
}

/* ---------------------------------------------------------------- QP detector */
typedef struct {
    double kinf;           /* Rd / (Rc + Rd) = 1 - tc / td: where a steady input leaves C */
    double cc, cd;         /* 1 - exp(-h / tc), 1 - exp(-h / td) */
    double gain;           /* 1 / kinf (rectifier: 1 / c_inf): a sine's peak reads its peak */
    int rect, nsub;        /* rectifier model: Heun sub-steps per step */
    double ra, rd, hs;     /* 1 / (pi Rc C), 1 / td, the sub-step */
} det_c;

static const semi_band_t *det_consts(int band, double h, det_c *q)
{
    const semi_band_t *b = semi_band(band);
    memset(q, 0, sizeof *q);
    if (!b) return NULL;
    q->kinf = 1 - b->tc_charge / b->tc_discharge;
    q->cc = -expm1(-h / b->tc_charge);
    q->cd = -expm1(-h / b->tc_discharge);
    q->gain = 1 / q->kinf;
    if (band & SEMI_QP_RECT) {
        int i = (band & 0xff) - SEMI_A;
        rect_init(i, b);
        q->rect = 1;
        q->gain = 1 / g_cinf[i];
        q->ra = 1 / (M_PI * g_t1[i]);
        q->rd = 1 / b->tc_discharge;
        q->nsub = (int)ceil(16 * h / g_t1[i]);
        if (q->nsub < 1) q->nsub = 1;
        q->hs = h / q->nsub;
    }
    return b;
}

static double rect_rate(double V, double e, const det_c *q)
{
    return e * fcond(V / e) * q->ra - V * q->rd;
}

/* one step of h with the envelope at e. Linear model: while the diode
 * conducts, C dV/dt = (e - V) / Rc - V / Rd, i.e. V -> e kinf at the rate
 * 1 / tc (exact for e constant over the step). Rectifier: Heun steps. */
static inline double det_step(double V, double e, const det_c *q)
{
    if (!(e > V)) return V - V * q->cd;
    if (!q->rect) return V + (e * q->kinf - V) * q->cc;
    for (int i = 0; i < q->nsub; i++) {
        double k1 = rect_rate(V, e, q);
        V += 0.5 * q->hs * (k1 + rect_rate(V + q->hs * k1, e, q));
    }
    return V;
}

static double det_loop(const float *u, int n, double V, const det_c *q)
{
    for (int k = 0; k < n; k++) V = det_step(V, u[k], q);
    return V;
}

/* the detector's voltage at the start of a loop of u[0..n) (then a decay
 * by xg) in the periodic steady state: the root of g(V) - V, g the voltage
 * after one loop. g' is in (0, 1), so the root is single and lies in
 * [0, umax] */
static double det_fixed(const float *u, int n, const det_c *q, double umax, double xg)
{
    double lo = 0, flo = det_loop(u, n, 0, q) * xg;
    if (!(flo > 0) || !(umax > 0)) return 0;
    double hi = umax, fhi = det_loop(u, n, hi, q) * xg - hi, x = lo;
    if (fhi >= 0) return hi;
    int side = 0;
    for (int it = 0; it < 200; it++) {
        x = hi - fhi * (hi - lo) / (fhi - flo);
        double fx = det_loop(u, n, x, q) * xg - x;
        if (fabs(fx) <= 1e-11 * umax || hi - lo <= 1e-11 * umax) break;
        if (fx > 0) { lo = x; flo = fx; if (side > 0) fhi /= 2; side = 1; }
        else { hi = x; fhi = fx; if (side < 0) flo /= 2; side = -1; }
    }
    return x;
}

/* the meter (two first-order sections of time constant tm) in its periodic
 * steady state for the input repeated end to end: u itself (q NULL, the
 * CISPR average) or the detector on u from V0 (the QP); the largest output
 * over one loop */
static double meter_fixed(const float *u, int n, double dt, double tm, const det_c *q, double V0)
{
    double cm = -expm1(-dt / tm), y1 = 0, y2 = 0, V = V0;
    for (int k = 0; k < n; k++) {                 /* from rest: b */
        double x = q ? (V = det_step(V, u[k], q)) : u[k];
        y1 += (x - y1) * cm;
        y2 += (y1 - y2) * cm;
    }
    /* free response over the loop: y1 -> a^n y1, y2 -> a^n y2 + n cm a^n y1
     * (a = 1 - cm); the fixed point of y -> M y + b */
    double om = -expm1(-n * dt / tm), an = 1 - om, beta = n * cm * an;
    double s1 = y1 / om, s2 = (y2 + beta * s1) / om, mx = s2;
    y1 = s1; y2 = s2; V = V0;
    for (int k = 0; k < n; k++) {
        double x = q ? (V = det_step(V, u[k], q)) : u[k];
        y1 += (x - y1) * cm;
        y2 += (y1 - y2) * cm;
        if (y2 > mx) mx = y2;
    }
    return mx;
}

/* QP of u[0..n) repeated end to end */
static double qp_periodic(const float *u, int n, double dt, int band)
{
    det_c q;
    double umax = 0;
    for (int k = 0; k < n; k++) if (u[k] > umax) umax = u[k];
    const semi_band_t *b = det_consts(band, dt, &q);
    if (!b || !(umax > 0)) return 0;
    double V0 = det_fixed(u, n, &q, umax, 1.0);
    return meter_fixed(u, n, dt, b->tm_meter, &q, V0) * q.gain / SQRT2;
}

double semi_qp_run(const float *env, int n, double dt, int band, int loops)
{
    det_c q;
    const semi_band_t *b = det_consts(band, dt, &q);
    if (!b || !env || n < 1 || !(dt > 0)) return 0;
    if (loops <= 0) return qp_periodic(env, n, dt, band);
    double cm = -expm1(-dt / b->tm_meter), V = 0, y1 = 0, y2 = 0, mx = 0;
    for (int l = 0; l < loops; l++) {
        int last = l == loops - 1;
        for (int k = 0; k < n; k++) {
            V = det_step(V, env[k], &q);
            y1 += (V - y1) * cm;
            y2 += (y1 - y2) * cm;
            if (last && y2 > mx) mx = y2;
        }
    }
    return mx * q.gain / SQRT2;
}

/* ---------------------------------------------------------------- impulse trains */
#define PULSE_W  2.5        /* one impulse's envelope over +-2.5 / B_imp (exp(-pi 6.25) = 3e-9) */
#define PULSE_NF 400        /* fine steps over that window */

/* one period of the meter for semi_qp_pulse: the detector from V0 over the
 * fine window (u, constants qf, meter cmf), then nc gap steps (meter cmc)
 * where it decays by xs a step (its mean over the first step V avgf).
 * in = 0: the free response (no input). y in/out; returns the largest y2 */
static double pulse_meter(const float *u, const det_c *qf, double cmf, double V0, int nc, double cmc,
                          double xs, double avgf, double *y, int in)
{
    double y1 = y[0], y2 = y[1], mx = y2, V = V0;
    for (int k = 0; k < PULSE_NF; k++) {
        double x = in ? (V = det_step(V, u[k], qf)) : 0;
        y1 += (x - y1) * cmf;
        y2 += (y1 - y2) * cmf;
        if (y2 > mx) mx = y2;
    }
    double v = in ? V * avgf : 0;
    for (int j = 0; j < nc; j++) {
        y1 += (v - y1) * cmc;
        y2 += (y1 - y2) * cmc;
        if (y2 > mx) mx = y2;
        v *= xs;
    }
    y[0] = y1;
    y[1] = y2;
    return mx;
}

double semi_qp_pulse(double peak, double rep_hz, int band)
{
    const semi_band_t *b = semi_band(band);
    if (!b || !(peak > 0) || !(rep_hz >= 0)) return 0;
    double bimp = semi_bimp(b->rbw6), td = b->tc_discharge, tm = b->tm_meter;
    double w = 2 * PULSE_W / bimp, T = rep_hz > 0 ? 1 / rep_hz : 0;
    /* closer than 0.5 / B_imp the in-phase sum is steady (ripple below
     * exp(-4 pi)): peak / (B_imp T), read as a sine of that peak */
    if (T > 0 && bimp * T < 0.5) return peak / (bimp * T) / SQRT2;
    double tw = T > 0 && T < w ? T : w, h = tw / PULSE_NF;
    float u[PULSE_NF];
    /* the window's envelope at the step midpoints; neighbours that reach
     * into it add in phase (the receiver tuned to a line of the train) */
    int M = T > 0 ? (int)ceil(w / T) + 1 : 0;
    double umax = 0;
    for (int k = 0; k < PULSE_NF; k++) {
        double t = -tw / 2 + (k + 0.5) * h, e = 0;
        for (int m = -M; m <= M; m++) e += exp(-M_PI * (bimp * (t - m * T)) * (bimp * (t - m * T)));
        u[k] = (float)(peak * e);
        if (u[k] > umax) umax = u[k];
    }
    det_c qf;
    det_consts(band, h, &qf);
    double cmf = -expm1(-h / tm);
    /* the gap after the window: the envelope is below 3e-9 of its peak */
    double tg = T > 0 ? T - tw : 8 * (td > tm ? td : tm);
    double hc = (td < tm ? td : tm) / 400;
    int nc = tg > 0 ? (int)ceil(tg / hc) : 0;
    if (nc) hc = tg / nc;
    double xs = exp(-hc / td), avgf = -expm1(-hc / td) * td / hc, cmc = -expm1(-hc / tm);
    double y[2] = { 0, 0 }, mx;
    if (T > 0) {
        double V0 = det_fixed(u, PULSE_NF, &qf, umax, exp(-tg / td));
        double f[2] = { 1, 0 };
        pulse_meter(u, &qf, cmf, V0, nc, cmc, xs, avgf, y, 1);    /* b */
        pulse_meter(u, &qf, cmf, V0, nc, cmc, xs, avgf, f, 0);    /* (a^n, n cm a^n) */
        double om = 1 - f[0];
        y[0] = y[0] / om;
        y[1] = (y[1] + f[1] * y[0]) / om;
        mx = pulse_meter(u, &qf, cmf, V0, nc, cmc, xs, avgf, y, 1);
    } else {
        mx = pulse_meter(u, &qf, cmf, 0, nc, cmc, xs, avgf, y, 1);
    }
    return mx * qf.gain / SQRT2;
}

/* ---------------------------------------------------------------- repetition */
#define AC_MAXN  512        /* autocorrelation on at most this many (block means) */
#define AC_LOBE  0.5        /* the zero-lag lobe ends where r drops below this */

/* normalized autocorrelation of x[0..n) - mu at lag k over the overlap */
static double corr_at(const float *x, int n, double mu, int k)
{
    double s = 0, e1 = 0, e2 = 0;
    for (int i = 0; i + k < n; i++) {
        double a = x[i] - mu, c = x[i + k] - mu;
        s += a * c;
        e1 += a * a;
        e2 += c * c;
    }
    return e1 > 0 && e2 > 0 ? s / sqrt(e1 * e2) : 0;
}

static double parab(double l, double m, double r)
{
    double d = l - 2 * m + r, off = d < 0 ? 0.5 * (l - r) / d : 0;
    return off > 0.5 ? 0.5 : off < -0.5 ? -0.5 : off;
}

/* the envelope's repetition period in samples (fractional), 0 if none:
 * the first autocorrelation peak past the zero-lag lobe that reaches
 * SEMI_PERIOD_R, at most n / 2 (two whole periods). Long envelopes are
 * searched on block means and refined at full rate. *rpk: the peak's r */
static double find_period(const float *env, int n, double *rpk)
{
    *rpk = 0;
    int m = (n + AC_MAXN - 1) / AC_MAXN, nb = n / m, kmax = nb / 2;
    if (kmax < 3) return 0;
    double *a = malloc((size_t)nb * sizeof *a), *S = malloc((size_t)(nb + 1) * sizeof *S);
    double *r = malloc((size_t)(kmax + 2) * sizeof *r), mu = 0, P = 0;
    if (!a || !S || !r) goto out;
    for (int j = 0; j < nb; j++) {
        double s = 0;
        for (int i = 0; i < m; i++) s += env[j * m + i];
        a[j] = s / m;
        mu += a[j];
    }
    mu /= nb;
    S[0] = 0;
    for (int j = 0; j < nb; j++) { a[j] -= mu; S[j + 1] = S[j] + a[j] * a[j]; }
    if (!(S[nb] > 0)) goto out;
    r[0] = 1;
    for (int k = 1; k <= kmax; k++) {
        double s = 0, e1 = S[nb - k], e2 = S[nb] - S[k];
        for (int i = 0; i + k < nb; i++) s += a[i] * a[i + k];
        r[k] = e1 > 0 && e2 > 0 ? s / sqrt(e1 * e2) : 0;
    }
    r[kmax + 1] = -1;
    int k0 = 1, best = -1;
    while (k0 <= kmax && r[k0] >= AC_LOBE) k0++;
    for (int k = k0; k <= kmax; k++) {
        if (r[k] > *rpk) *rpk = r[k];
        if (best < 0 && r[k] >= SEMI_PERIOD_R && r[k] >= r[k - 1] && r[k] >= r[k + 1]) best = k;
    }
    if (best < 0) goto out;
    *rpk = r[best];
    P = best < kmax ? best + parab(r[best - 1], r[best], r[best + 1]) : best;
    P *= m;
    if (m > 1 && n <= 8 * AC_MAXN) {             /* refine at full rate around it */
        double fmu = 0, rb = -2;
        int kb = 0, j0 = (best - 1) * m, j1 = (best + 1) * m;
        for (int i = 0; i < n; i++) fmu += env[i];
        fmu /= n;
        if (j0 < 1) j0 = 1;
        if (j1 > n / 2) j1 = n / 2;
        for (int j = j0; j <= j1; j++) {
            double c = corr_at(env, n, fmu, j);
            if (c > rb) { rb = c; kb = j; }
        }
        if (kb > 1 && kb < n / 2)
            P = kb + parab(corr_at(env, n, fmu, kb - 1), rb, corr_at(env, n, fmu, kb + 1));
        else if (kb)
            P = kb;
    }
out:
    free(a);
    free(S);
    free(r);
    return P;
}

/* ---------------------------------------------------------------- detectors */
int semi_detect(const float *env, int n, double dt, int band, semi_det_t *d)
{
    if (!d) return -1;
    memset(d, 0, sizeof *d);
    const semi_band_t *b = semi_band(band);
    if (!b || !env || n < 1 || !(dt > 0)) {
        snprintf(d->why, sizeof d->why, "bad arguments");
        return -1;
    }
    double mx = env[0], mn = env[0];
    for (int k = 1; k < n; k++) {
        if (env[k] > mx) mx = env[k];
        if (env[k] < mn) mn = env[k];
    }
    d->record_s = n * dt;
    d->peak = mx / SQRT2;
    if (!(mx > 0)) {                             /* nothing there: all three read 0 */
        d->qp_ok = 1;
        return 0;
    }
    int len = n;
    if (mn >= mx * pow(10.0, -SEMI_STEADY_DB / 20)) {
        d->qp_ok = 1;                            /* steady (CW): any loop of it reads the same */
    } else if (n < 8) {
        snprintf(d->why, sizeof d->why, "envelope too short to judge (%d values)", n);
    } else {
        double P = find_period(env, n, &d->corr);
        if (P > 0 && 2 * P <= n) {
            int k = (int)(n / P);
            len = (int)lrint(k * P);
            if (len > n) len = n;
            d->periods = k;
            d->period_s = P * dt;
            d->qp_ok = 1;
        } else {
            snprintf(d->why, sizeof d->why, "not repetitive: one burst, noise or period > %.3g ms",
                     n * dt / 2 * 1e3);
        }
    }
    d->qp = qp_periodic(env, len, dt, band);
    d->cavg = meter_fixed(env, len, dt, b->tm_avg, NULL, 0) / SQRT2;
    return 0;
}
