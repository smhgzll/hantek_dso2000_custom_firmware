/* mcalc_test.c - the LCR meter's and the voltmeter's arithmetic on a PC
 * (make test-meter): a circuit is worked out, sampled with 8 bits and
 * noise through two channels that differ, and measured back. */
#include "mcalc.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_ok, g_bad;
#define CHECK(c, ...) do { if (c) g_ok++; else { g_bad++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); puts(""); } } while (0)

static double rnd(void) { return rand() / (RAND_MAX + 1.0); }
static double gauss(void) { return sqrt(-2 * log(1 - rnd())) * cos(2 * M_PI * rnd()); }

#define N 3850
static const double TB[MC_NF] = { 5e-3, 5e-3, 5e-4, 5e-5, 5e-6, 5e-7 };
static int g_ideal;

/* a place of the calibration: one of the six frequencies, or any (MC_FX) */
static double g_fx = 3e3;
static double fq(int f) { return f < MC_NF ? MC_F[f] : g_fx; }
static double tbq(int f) { return f < MC_NF ? TB[f] : 0.5 / g_fx; }

/* the channels: gain by step, a delay, the attenuators' own phase */
static cpx chan(int h, int s, int f)
{
    if (g_ideal) return 1;
    double g = (h ? 0.96 : 1.0) * (1 + 0.012 * sin(3.1 * s + 2 * h));
    double t = h ? 350e-12 + 60e-12 * sin(1.7 * s) : 40e-12 * cos(2.3 * s);
    return g * cexp(-2 * M_PI * fq(f) * t * I);
}

static void take(cpx v, int h, int s, int f, int16_t *x, double ph)
{
    double w = 2 * M_PI * fq(f) * 15.4 * tbq(f) / N;
    cpx a = v * chan(h, s, f) / MC_VD[s] * MC_CODES * cexp(ph * I);
    for (int i = 0; i < N; i++) {
        double y = creal(a * cexp(w * i * I)) + (h ? -2.3 : 1.6) + (g_ideal ? 0 : gauss());
        if (!g_ideal) y += 0.4 * sin(M_PI * y / (h ? 70 : 50));          /* the converter is not straight */
        x[i] = (int16_t)lrint(y > 127 ? 127 : y < -128 ? -128 : y);
    }
}

static cpx measure_one(cpx v, int h, int s, int f)
{
    static int16_t x[N];
    mc_sine_t a;
    take(v, h, s, f, x, 2 * M_PI * rnd());
    if (mc_sine(x, N, 2 * M_PI * fq(f) * 15.4 * tbq(f) / N, &a)) { printf("no sine\n"); exit(1); }
    return a.a;
}

static int step_for(cpx v) { int s = 0; while (s < MC_NS - 1 && cabs(v) > 4 * MC_VD[s]) s++; return s; }

static cpx measure(const mc_cal_t *c, cpx v1, cpx v2, int s1, int s2, int f, int recs, double *spread)
{
    static int16_t x[2][N];
    double w = 2 * M_PI * fq(f) * 15.4 * tbq(f) / N, e2 = 0;
    cpx sum = 0, r[64];
    for (int k = 0; k < recs; k++) {
        double ph = 2 * M_PI * rnd();
        mc_sine_t a, b;
        take(v1, 0, s1, f, x[0], ph);
        take(v2, 1, s2, f, x[1], ph);
        if (mc_sine(x[0], N, w, &a) || mc_sine(x[1], N, w, &b)) { printf("no sine\n"); exit(1); }
        sum += r[k] = mc_ratio(c, a.a, b.a, s1, s2, f);
    }
    sum /= recs;
    for (int k = 0; k < recs; k++) e2 += pow(cabs(r[k] - sum), 2);
    if (spread) *spread = sqrt(e2 / recs / recs);
    return sum;
}

/* what the circuit does: the generator behind 50 ohms, CH1, R and the part */
static const double RT[MC_NR] = { 46.8, 1004, 9960, 100300 };
static cpx yin(int f) { return 1e-6 + 2 * M_PI * fq(f) * 110e-12 * I; }       /* with a cable */
static void circuit(cpx zx, int place, int ri, int f, double amp, cpx *v1, cpx *v2)
{
    double w = 2 * M_PI * fq(f);
    cpx zp = zx + 0.012 + w * 25e-9 * I;                     /* the leads */
    cpx yp = 1 / zp + w * 0.8e-12 * I;                       /* and what is beside the part */
    cpx up = place == MC_GND ? RT[ri] : 1 / yp, lo = place == MC_GND ? 1 / (yp + yin(f)) : 1 / (1 / RT[ri] + yin(f));
    cpx node = 1 / (1 / (up + lo) + yin(f));
    *v1 = amp * node / (node + 50);
    *v2 = *v1 * lo / (up + lo);
}

static cpx lcr(const mc_cal_t *c, cpx zx, int place, int ri, int f, int raw, double *unc)
{
    cpx v1, v2;
    double sp;
    circuit(zx, place, ri, f, 1, &v1, &v2);
    int s1 = step_for(v1), s2 = step_for(v2);
    cpx r = measure(c, v1, v2, s1, s2, f, 8, &sp);
    if (unc) *unc = mc_unc(c, r, sp, place, ri, f, s1, s2, 1, NULL);
    return mc_z(c, r, place, ri, f, 1, raw);
}

/* a sine of the generator: n counts, off: where between two counts it sits */
static double dac(int n, double off)
{
    double s = 0;
    for (int i = 0; i < 4096; i++) { double q = sin(2 * M_PI * (i + 0.5) / 4096); s += floor(n * q + off) * q; }
    return s / 2048;
}

/* ruler: the generator's settings link the V/div steps (as in meter.c) */
static void calibrate(mc_cal_t *c, int ruler)
{
    static cpx q[MC_PAIRS][MC_NF];
    static double amp[MC_MS][MC_NF];
    static mc_cal_t none[MC_NP];
    double ga = 0.834;
    mc_cal_init(none);
    for (int k = 0; k < MC_PAIRS; k++) {
        int s1, s2, n;
        mc_pair(k, &s1, &s2);
        double vpp = mc_gen_vpp(6.8 * MC_VD[s2], ga, &n);
        CHECK(n == (int)floor(vpp * 2048 * ga / 7) && vpp <= 7, "generator's setting %g, %d counts", vpp, n);
        for (int f = 0; f < MC_NF; f++) {
            double lsb = MC_GEN_COUNT(ga) * 1.013 * (1 - 0.01 * f), sum = 0;      /* the generator is off, and not flat */
            cpx v = dac(n, 0.23) * lsb;
            q[k][f] = measure(none, v, v, s1, s2, f, 6, 0);
            if (k >= MC_MS) continue;
            for (int i = 0; i < (n < 30 ? 4 : 1); i++) sum += cabs(measure_one(dac(n, 0.23 + i / 4.0) * lsb, 0, s1, f)) * MC_VD[s1] / n;
            amp[k][f] = sum / (n < 30 ? 4 : 1);
        }
    }
    mc_match(c, q, ruler ? amp : NULL);
    for (int i = 0; i < MC_NR; i++) { c->r[i] = RT[i]; c->rok[i] = 1; }
    for (int p = 0; p < 2; p++) for (int i = 0; i < MC_NR; i++) {
        for (int f = 0; f < MC_NF; f++) c->yo[p][i][f] = 1 / lcr(c, 1e15, p, i, f, 1, 0);
        c->ok_o[p][i] = 1;
        for (int f = 0; f < MC_NF; f++) c->zs[p][i][f] = lcr(c, 0, p, i, f, 1, 0);
        c->ok_s[p][i] = 1;
    }
}

/* CH1 and CH2 swapped: no part that is wired right is taken for it, and it is
 * found where the resistor fits the part. (A pure capacitor or coil of a
 * tenth or ten times the resistor is the hard one: swapped, it reads as a
 * part with 1/10 of resistance below 0.) */
static void wiring(const mc_cal_t *c, const char *name)
{
    int wrong = 0, found = 0, n = 0;
    for (int p = 0; p < 2; p++) for (int ri = 0; ri < MC_NR; ri++) for (int f = 0; f < MC_NF; f++) for (int k = 0; k < 15; k++) {
        static const double PART[3] = { 0, 90, -90 };
        double s = pow(10, -1 + (k / 3) * 0.5), u, sp;
        cpx z = RT[ri] * s * cexp(PART[k % 3] * M_PI / 180 * I), v1, v2;
        cpx m = lcr(c, z, p, ri, f, 0, &u);
        if (mc_impossible(m, u)) { if (!wrong++) printf("%s: place %d R %g, %g Hz, part %g %+gj reads %g %+gj, error %g\n", name, p, RT[ri], MC_F[f], creal(z), cimag(z), creal(m), cimag(m), u); }
        circuit(z, p, ri, f, 1, &v1, &v2);
        int s1 = step_for(v2), s2 = step_for(v1);
        cpx r = measure(c, v2, v1, s1, s2, f, 8, &sp);
        u = mc_unc(c, r, sp, p, ri, f, s1, s2, 1, NULL);
        if (u > 0.2) continue;                               /* (shown as a rough reading, or as none) */
        n++;
        found += mc_impossible(mc_z(c, r, p, ri, f, 1, 0), u);
    }
    CHECK(!wrong, "%s: %d parts wired right taken for swapped channels", name, wrong);
    CHECK(found > n * 0.8, "%s: swapped channels found %d of %d times", name, found, n);
    printf("swapped channels, %s: found %d of %d times\n", name, found, n);
}

/* spikes from outside are not the sine's peak; a sine cut off at the top is */
static void spikes(void)
{
    static int16_t x[N];
    mc_sine_t a;
    double w = 2 * M_PI * MC_F[2] * 15.4 * TB[2] / N;
    for (int k = 0; k < 3; k++) {
        double amp = k == 1 ? 140 : 87;
        for (int i = 0; i < N; i++) { double y = amp * cos(w * i + 1); x[i] = (int16_t)lrint(y > 127 ? 127 : y < -128 ? -128 : y); }
        if (k == 2) for (int i = 0; i < 40; i++) x[700 + 5 * i] = i & 1 ? 127 : -128;
        mc_sine(x, N, w, &a);
        if (k == 1) CHECK(a.hi >= 126 && a.lo <= -126, "overdriven: %d..%d", a.lo, a.hi);
        else CHECK(abs(a.hi - 87) <= 1 && abs(a.lo + 87) <= 1, "sine of 87 codes%s: %d..%d", k ? " with spikes" : "", a.lo, a.hi);
    }
}

/* the error of what is shown, and the frequency to take: a 25 uH coil with
 * 2.2 ohm of wire at 1 kHz (as on the first real scope) is a resistor */
static void advice(const mc_cal_t *c)
{
    static const struct { double l, cap, rs; int ri, f, want; } T[] = {
        { 25e-6, 0, 2.2, 1, 2, 4 }, { 25e-6, 0, 2.2, 1, 5, 5 }, { 0.1, 0, 60, 1, 0, 0 }, { 0, 100e-9, 1, 1, 2, 2 }, { 0, 100e-9, 1, 1, 0, 3 }, { 0, 1e-9, 1, 1, 2, 4 } };
    for (unsigned i = 0; i < sizeof T / sizeof *T; i++) {
        double w = 2 * M_PI * MC_F[T[i].f], u = 0;
        cpx z = T[i].rs + (T[i].l ? w * T[i].l : -1 / (w * T[i].cap)) * I;
        mc_part_t p;
        cpx r = mc_r_of(c, z, MC_GND, T[i].ri, T[i].f, 1), z2 = mc_z(c, r, MC_GND, T[i].ri, T[i].f, 1, 0);
        CHECK(cabs(z2 / z - 1) < 1e-6, "there and back: %g %+gj of %g %+gj", creal(z2), cimag(z2), creal(z), cimag(z));
        r = mc_r_of(c, z, MC_TOP, T[i].ri, T[i].f, 1); z2 = mc_z(c, r, MC_TOP, T[i].ri, T[i].f, 1, 0);
        CHECK(cabs(z2 / z - 1) < 1e-6, "there and back at CH1: %g %+gj of %g %+gj", creal(z2), cimag(z2), creal(z), cimag(z));
        mc_part(z, MC_F[T[i].f], T[i].l ? MF_L : MF_C, MM_AUTO, 0, &p);
        u = mc_shown_unc(&p, 0.02);
        CHECK(fabs(u - 0.02 * cabs(z) / fabs(cimag(z))) < 1e-9, "error of the value shown: %g", u);
        int b = mc_best_f(c, &p, MC_GND, T[i].ri, T[i].f, 1, 1);
        printf("%g H %g F at %g Hz with %g ohm: take %g Hz\n", T[i].l, T[i].cap, MC_F[T[i].f], RT[T[i].ri], MC_F[b]);
        CHECK(b == T[i].want, "frequency to take: %g", MC_F[b]);
    }
    /* the resistor: 100 kohm needs a larger one than 1 kohm, 10 ohm a smaller one than 100 kohm; a small coil gains nothing by 47 ohm */
    static const struct { double re, im; int ri, f, want; } R[] = { { 1e5, 0, 1, 2, 3 }, { 2.6, 16, 1, 4, 1 }, { 10, 0, 3, 2, 1 } };
    for (unsigned i = 0; i < sizeof R / sizeof *R; i++) {
        mc_part_t p;
        mc_part(R[i].re + R[i].im * I, MC_F[R[i].f], MF_AUTO, MM_AUTO, 0, &p);
        int b = mc_best_r(c, &p, MC_GND, R[i].ri, R[i].f, 1, 1);
        printf("%g %+gj with %g ohm: take %g ohm\n", R[i].re, R[i].im, RT[R[i].ri], RT[b]);
        CHECK(b == R[i].want, "%g %+gj with %g ohm: take %g", R[i].re, R[i].im, RT[R[i].ri], RT[b]);
    }
}

static double worst_pair(const mc_cal_t *c, int same)
{
    double worst = 0;
    for (int s1 = 0; s1 < MC_MS; s1++) for (int s2 = 0; s2 < MC_MS; s2++) for (int f = 0; f < MC_NF; f++) {
        if (same != (s1 == s2)) continue;
        cpx t = chan(1, s2, f) / chan(0, s1, f), m = c->m[1][s2][f] / c->m[0][s1][f];
        if (cabs(m / t - 1) > worst) worst = cabs(m / t - 1);
    }
    return worst;
}

static void part_tests(const mc_cal_t *cal, const mc_cal_t *raw, double mul)
{
    static const struct { const char *name; int fn, f, place, ri; double v, want; } T[] = {
        { "0.1 ohm", MF_R, 2, MC_GND, 0, 0.1, 0.04 }, { "1 ohm", MF_R, 2, MC_GND, 0, 1, 0.01 }, { "10 ohm", MF_R, 2, MC_GND, 0, 10, 0.01 },
        { "100 ohm", MF_R, 2, MC_GND, 1, 100, 0.01 }, { "1 kohm", MF_R, 2, MC_GND, 1, 1e3, 0.01 }, { "10 kohm", MF_R, 2, MC_GND, 2, 1e4, 0.01 },
        { "100 kohm", MF_R, 2, MC_GND, 3, 1e5, 0.01 }, { "1 Mohm", MF_R, 2, MC_TOP, 3, 1e6, 0.02 }, { "10 Mohm", MF_R, 2, MC_TOP, 3, 1e7, 0.06 },
        { "10 pF", MF_C, 4, MC_TOP, 3, 10e-12, 0.03 }, { "10 pF", MF_C, 4, MC_TOP, 2, 10e-12, 0.03 }, { "10 pF", MF_C, 5, MC_GND, 1, 10e-12, 0.15 }, { "47 pF", MF_C, 5, MC_GND, 1, 47e-12, 0.04 }, { "100 pF", MF_C, 5, MC_GND, 1, 100e-12, 0.03 }, { "100 pF", MF_C, 4, MC_TOP, 2, 100e-12, 0.015 }, { "1 nF", MF_C, 4, MC_GND, 1, 1e-9, 0.015 },
        { "100 nF", MF_C, 2, MC_GND, 1, 100e-9, 0.01 }, { "10 uF", MF_C, 2, MC_GND, 0, 10e-6, 0.01 }, { "1000 uF", MF_C, 0, MC_GND, 0, 1e-3, 0.015 },
        { "10000 uF", MF_C, 0, MC_GND, 0, 1e-2, 0.04 },
        { "0.1 uH", MF_L, 5, MC_GND, 0, 1e-7, 0.06 }, { "1 uH", MF_L, 5, MC_GND, 0, 1e-6, 0.02 }, { "100 uH", MF_L, 4, MC_GND, 0, 1e-4, 0.015 },
        { "10 mH", MF_L, 3, MC_GND, 1, 1e-2, 0.015 }, { "1 H", MF_L, 2, MC_GND, 2, 1, 0.015 },
    };
    puts("  part         place   R      calibrated       error  estimate  not calibrated");
    for (unsigned i = 0; i < sizeof T / sizeof T[0]; i++) {
        double w = 2 * M_PI * MC_F[T[i].f], u, u2;
        cpx z = T[i].fn == MF_R ? T[i].v : T[i].fn == MF_C ? 0.01 / (w * T[i].v) - 1 / (w * T[i].v) * I : w * T[i].v * (0.02 + I);
        mc_part_t a, b;
        mc_part(lcr(cal, z, T[i].place, T[i].ri, T[i].f, 0, &u), MC_F[T[i].f], MF_AUTO, MM_SER, 0, &a);
        mc_part(lcr(raw, z, T[i].place, T[i].ri, T[i].f, 0, &u2), MC_F[T[i].f], T[i].fn, MM_SER, 0, &b);
        double va = T[i].fn == MF_R ? a.r : T[i].fn == MF_C ? a.c : a.l, vb = T[i].fn == MF_R ? b.r : T[i].fn == MF_C ? b.c : b.l;
        double e = va / T[i].v - 1, e2 = vb / T[i].v - 1;
        printf("  %-12s %-5s %7.0f  %12.5g  %+7.2f %%  %5.2f %%  %+8.1f %%\n", T[i].name, T[i].place ? "top" : "gnd", RT[T[i].ri], va, e * 100, u * 100, e2 * 100);
        CHECK(a.fn == T[i].fn, "%s: taken for kind %d", T[i].name, a.fn);
        CHECK(fabs(e) < T[i].want * mul, "%s: %.2f %% off", T[i].name, e * 100);
        CHECK(fabs(e) < 3 * u, "%s: %.2f %% off, the estimate was %.2f %%", T[i].name, e * 100, u * 100);
    }
}

static void texts(void)
{
    static const struct { double v; int dig, lo, hi; const char *num, *pre; } T[] = {
        { 100.234e-9, 4, -12, -3, "100.2", "n" }, { 9.9999e-9, 4, -12, -3, "10.00", "n" }, { 999.96e-9, 4, -12, -3, "1.000", "\xc2\xb5" },
        { 0.0123, 4, -3, 6, "12.30", "m" }, { 47123, 4, -3, 6, "47.12", "k" }, { 1e-3, 4, -12, -3, "1.000", "m" }, { 2.2, 4, -12, -3, "2200", "m" },
        { -0.0000001, 4, 0, 6, "0.000", "" }, { 1234567, 5, -3, 6, "1.2346", "M" }, { 0.5e-12, 4, -12, -3, "0.500", "p" },
    };
    for (unsigned i = 0; i < sizeof T / sizeof T[0]; i++) {
        char n[16], p[4];
        mc_fmt(T[i].v, T[i].dig, T[i].lo, T[i].hi, n, p);
        CHECK(!strcmp(n, T[i].num) && !strcmp(p, T[i].pre), "%g: \"%s\" \"%s\"", T[i].v, n, p);
    }
    static const struct { double v, vd; const char *num, *unit; } V[] = {
        { 5.0123, 2, "5.012", "V" }, { 12.345, 5, "12.35", "V" }, { 0.00123456, 0.002, "1.235", "mV" }, { -0.00001, 2, "0.000", "V" },
        { 0.3217, 0.1, "0.3217", "V" }, { 48.21, 10, "48.21", "V" },
    };
    for (unsigned i = 0; i < sizeof V / sizeof V[0]; i++) {
        char n[16], u[4];
        mc_fmt_volts(V[i].v, V[i].vd, n, u);
        CHECK(!strcmp(n, V[i].num) && !strcmp(u, V[i].unit), "%g at %g: \"%s\" \"%s\"", V[i].v, V[i].vd, n, u);
    }
}

static void volts(void)
{
    static int16_t x[4000];
    for (int k = 0; k < 2; k++) {                            /* 12 codes of DC with 50 Hz hum of 30 codes; a 3.3 kHz sine */
        for (int i = 0; i < 4000; i++)
            x[i] = (int16_t)lrint(12 + (k ? 40 * sin(2 * M_PI * 3333.3 * i / 26000) : 30 * sin(2 * M_PI * 50 * i / 26000.0 + 1)) + gauss());
        mc_volt_t v;
        mc_volt(x, 4000, &v);
        double ac = (k ? 40 : 30) / sqrt(2);
        CHECK(fabs(v.mean - 12) < 0.08, "mean %.3f", v.mean);
        CHECK(fabs(v.ac / ac - 1) < 0.005, "ac %.3f of %.3f", v.ac, ac);
    }
}

/* the leads: small ones drown in the noise at low frequencies */
static void leads(void)
{
    cpx v[MC_NF];
    double err[MC_NF];
    for (int f = 0; f < MC_NF; f++) { err[f] = 2.5e-7; v[f] = 2 * M_PI * MC_F[f] * 19e-12 * I + (f & 1 ? 1.5e-7 : -1.2e-7) * (1 + I); }
    mc_leads(v, err);
    for (int f = 0; f < MC_NF; f++) {
        double c = cimag(v[f]) / (2 * M_PI * MC_F[f]);
        CHECK(c > 17e-12 && c < 22e-12, "leads: 19 pF at %g Hz, got %g", MC_F[f], c);
        CHECK(creal(v[f]) == 0, "leads: no conductance out of noise at %g Hz, got %g", MC_F[f], creal(v[f]));
    }
}

/* the impedance graph: any frequency with the calibration of six */
static void sweep(mc_cal_t *c)
{
    static const struct { const char *name; double r, l, c; } P[] = {
        { "100 nF", 0.2, 0, 100e-9 }, { "1 kohm", 1000, 0, 0 }, { "100 uH, 100 nF", 3, 100e-6, 100e-9 }, { "1 mH", 5, 1e-3, 0 }, { "220 ohm", 220, 0, 0 } };
    int n = 0, in = 0;
    double worst = 0;
    for (int k = 0; k < 5; k++) for (int i = 0; i <= 48; i++) {
        g_fx = 20 * pow(10, i / 48.0 * 5.7);                   /* 20 Hz to 10 MHz */
        mc_cal_at(c, g_fx);
        double w = 2 * M_PI * g_fx, unc;
        cpx zx = P[k].r + w * P[k].l * I + (P[k].c > 0 ? 1 / (w * P[k].c * I) : 0), z = lcr(c, zx, MC_GND, 1, MC_FX, 0, &unc);
        double e = cabs(z - zx) / cabs(zx);
        n++; in += e < unc * 1.3;
        if (unc < 0.05 && e > worst) worst = e;
        if (unc < 0.05) CHECK(e < 0.06, "sweep, %s at %.0f Hz: %.1f %% off, estimated %.1f", P[k].name, g_fx, e * 100, unc * 100);
    }
    CHECK(in > 0.97 * n, "sweep: %d of %d within the estimated error", in, n);
    printf("sweep: %d of %d within the estimated error, the worst where it is below 5 %%: %.1f %%\n", in, n, worst * 100);
    /* at the six themselves it is the calibration */
    for (int f = 0; f < MC_NF; f++) {
        mc_cal_at(c, MC_F[f]);
        for (int s = 0; s < MC_MS && f != 1; s++) CHECK(cabs(c->m[1][s][MC_FX] - c->m[1][s][f]) < 1e-9, "place %d step %d", f, s);
    }
}

/* the impedance graph: what its curve goes through, also where nobody knows
 * how much of it is the leads (no Short yet), but not where it is noise */
static void resonances(void)
{
    static mc_pt_t p[49];
    mc_res_t o[3];
    for (int k = 0; k < 3; k++) {                            /* 100 nF with its leads; 10 mH with 27 pF; as the first, only noise */
        double f0 = k == 1 ? 1e4 : 1e3, f1 = k == 1 ? 1e6 : 1e7, want = k == 1 ? 1 / (2 * M_PI * sqrt(10e-3 * 27e-12)) : 1 / (2 * M_PI * sqrt(120e-9 * 100e-9));
        for (int i = 0; i < 49; i++) {
            double f = f0 * pow(f1 / f0, i / 48.0), w = 2 * M_PI * f;
            cpx z = k == 1 ? 1 / (1 / (14 + w * 10e-3 * I) + w * 27e-12 * I + 1 / 80e3) : 0.08 + w * 120e-9 * I + 1 / (w * 100e-9 * I);
            p[i] = (mc_pt_t){ (float)f, (float)creal(z), (float)cimag(z), k ? 0.02f : 3.0f, k == 2 ? 0.9f : 0.05f };
        }
        int n = mc_resonances(p, 49, o, 3);
        CHECK(n == (k < 2), "resonances of %d: %d", k, n);
        if (n == 1) CHECK(o[0].par == (k == 1) && fabs(o[0].f / want - 1) < (k ? 2e-3 : 1e-5), "resonance %d at %g, should be %g", k, o[0].f, want);
        if (n == 1 && !k) CHECK(fabs(o[0].q / (2 * M_PI * want * 120e-9 / 0.08) - 1) < 1e-3, "its Q: %g", o[0].q);
    }
}

int main(void)
{
    static mc_cal_t sets[MC_NP], nones[MC_NP], got[MC_NP];
#define cal  sets[0]
#define none nones[0]
#define back got[0]
    srand(7);
    mc_cal_init(sets);
    mc_cal_init(nones);

    g_ideal = 1;                                             /* ideal channels: equal */
    cpx one = measure(&none, 0.7, 0.35 * cexp(-0.5 * I), 6, 5, 2, 1, 0);
    CHECK(cabs(one - 0.5 * cexp(-0.5 * I)) < 4e-4, "ratio %g %g", creal(one), cimag(one));
    g_ideal = 0;

    double g, d;
    calibrate(&cal, 0);
    printf("channels compared, without the generator's settings as a ruler: at one V/div within %.2f %%, at different ones %.2f %%\n", worst_pair(&cal, 1) * 100, worst_pair(&cal, 0) * 100);
    CHECK(worst_pair(&cal, 1) < 0.008, "one step");
    CHECK(worst_pair(&cal, 0) < 0.05, "two steps");
    part_tests(&cal, &none, 3);
    calibrate(&cal, 1);
    printf("channels compared: at one V/div within %.2f %%, at different ones %.2f %%\n", worst_pair(&cal, 1) * 100, worst_pair(&cal, 0) * 100);
    CHECK(worst_pair(&cal, 1) < 0.008, "one step");
    CHECK(worst_pair(&cal, 0) < 0.015, "two steps");
    part_tests(&cal, &none, 3);
    mc_diff(&cal, 8, &g, &d);
    cpx t = chan(1, 8, 2) / chan(0, 8, 2);
    CHECK(fabs(g - cabs(t)) < 0.006, "gain %g of %g", g, cabs(t));
    CHECK(fabs(d - (-carg(chan(1, 8, 5) / chan(0, 8, 5)) / 2 / M_PI / 1e6)) < 60e-12, "delay %g", d);

    mc_part_t coil, small;
    mc_part(800 + 2 * M_PI * 1e3 * 0.1 * I, 1e3, MF_AUTO, MM_AUTO, 0, &coil);
    CHECK(coil.fn == MF_L && !coil.par && fabs(coil.l - 0.1) < 1e-6, "a coil with 800 ohm of wire: %g H", coil.l);
    mc_part(1 / (2 * M_PI * 1e3 * 1e-9 * I), 1e3, MF_AUTO, MM_AUTO, 0, &small);
    CHECK(small.fn == MF_C && small.par && fabs(small.c - 1e-9) < 1e-14, "1 nF: %g", small.c);
    sweep(&cal);
    wiring(&cal, "calibrated");
    wiring(&none, "not calibrated");
    spikes();
    advice(&cal);
    texts();
    volts();

    /* the file, whole and damaged */
    const char *p = "build/mcalc_test.cal";
    cal.zok[0] = 1; cal.gok[1] = 1;
    for (int s = 0; s < MC_NS; s++) { cal.zero[0][s] = s - 3.25; cal.noise[0][s] = 0.8; cal.gain[1][s] = 1 + s * 0.001; }
    /* a second one, for 10X probes: its own comparison, the same resistors */
    sets[1] = cal;
    sets[1].m[1][4][5] *= 1.02; sets[1].gok[1] = 0;
    mc_cal_share(sets, 0);
    CHECK(!mc_cal_save(sets, p), "save");
    CHECK(!mc_cal_load(got, p), "load");
    CHECK(back.match && back.ok_o[1][2] && back.ok_s[0][3] && back.zok[0] && !back.zok[1] && back.gok[1] && !back.gok[0] && back.rok[0], "groups");
    CHECK(cabs(back.m[1][4][5] - cal.m[1][4][5]) < 1e-7 && fabs(back.gain[1][7] - 1.007) < 1e-9, "values");
    CHECK(got[1].match == back.match && cabs(got[1].m[1][4][5] / back.m[1][4][5] - 1.02) < 1e-6 && !got[1].gok[1], "10X: its own comparison");
    CHECK(got[1].zok[0] && got[1].rok[0] && got[1].r[0] == back.r[0] && got[1].zero[0][3] == back.zero[0][3], "10X: the same resistors and zero");
    CHECK(!got[2].match && !got[2].ok_o[0][0] && got[2].rok[0], "100X: not calibrated");
    CHECK(mc_probe_n(1) == 0 && mc_probe_n(10) == 1 && mc_probe_n(1000) == 3 && mc_probe_n(5000) == 3, "probe settings");
    char cmd[400];
    snprintf(cmd, sizeof cmd, "head -c 3000 %s > %s.cut && sed 's/^M 1 3 2 .*/M 1 3 2 nan 5/' %s > %s.nan && sed '/^M 0 4 1/d' %s > %s.gap", p, p, p, p, p, p);
    CHECK(!system(cmd), "damage");
    snprintf(cmd, sizeof cmd, "%s.cut", p);
    CHECK(mc_cal_load(got, cmd) && !back.match && back.gain[1][7] == 1, "cut short");
    snprintf(cmd, sizeof cmd, "%s.nan", p);
    CHECK(mc_cal_load(got, cmd) && !back.match, "a number that is none");
    snprintf(cmd, sizeof cmd, "%s.gap", p);
    CHECK(!mc_cal_load(got, cmd) && !back.match && back.ok_o[0][0], "a line missing: only that group");

    leads();
    resonances();
    printf("%d checks, %d failed\n", g_ok + g_bad, g_bad);
    return g_bad != 0;
}
