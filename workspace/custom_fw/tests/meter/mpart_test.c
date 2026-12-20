/* mpart_test.c - the part tester's arithmetic on a PC (make test-meter):
 * parts are worked out in the meter's circuit, sampled with 8 bits, noise and
 * a zero that is off, and named. */
#include "mpart.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_ok, g_bad;
#define CHECK(c, ...) do { if (c) g_ok++; else { g_bad++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); puts(""); } } while (0)

static double rnd(void) { return rand() / (RAND_MAX + 1.0); }
static double gauss(void) { return sqrt(-2 * log(1 - rnd())) * cos(2 * M_PI * rnd()); }

/* ---------------------------------------------------------- the parts */
/* a diode: volts at 1 mA, emission coefficient */
typedef struct { double v1, n; } dio_t;
static double dio(dio_t d, double v) { return d.v1 > 0 ? 1e-3 * exp(fmin((v - d.v1) / (d.n * 0.02585), 60)) - 1e-3 * exp(-d.v1 / (d.n * 0.02585)) : 0; }

typedef struct {
    double r;                            /* ohms, 0: none */
    dio_t f, b;                          /* a diode from the lead to ground, and one the other way */
    double hfe, rb, vbe;                 /* a transistor with rb from collector to base */
    int pnp;
    double vth, kp;                      /* a MOSFET with its gate on its drain */
} part_t;

static double amps(const part_t *p, double v)
{
    double i = 1e-9 * v;
    if (p->r > 0) i += v / p->r;
    i += dio(p->f, v) - dio(p->b, -v);
    if (p->hfe > 0) { double s = p->pnp ? -1 : 1, x = s * v; if (x > p->vbe) i += s * (p->hfe + 1) * (x - p->vbe) / p->rb; }
    if (p->vth != 0) { double s = p->vth < 0 ? -1 : 1, x = s * v - fabs(p->vth); if (x > 0) i += s * p->kp * x * x; }
    return i;
}

/* the point between the resistor and the part */
static double node(const part_t *p, double vg, double r)
{
    double lo = -8, hi = 8;
    for (int k = 0; k < 60; k++) { double m = (lo + hi) / 2; if ((vg - m) / r > amps(p, m)) lo = m; else hi = m; }
    return (lo + hi) / 2;
}

#define N 3850
static const double VD[] = { .01, .02, .05, .1, .2, .5, 1, 2 };
static double step_for(double pk) { int s = 0; while (s < 7 && pk > 4 * VD[s]) s++; return VD[s]; }

static void curve(const part_t *p, double amp, double off, double r, double rtrue, double zerr, double gain2, pt_curve_t *c)
{
    static int16_t x1[N], x2[N];
    pt_acc_t a;
    memset(&a, 0, sizeof a);
    double pk1 = 0, pk2 = 0;
    for (int i = 0; i < 400; i++) { double g = off + amp * sin(2 * M_PI * i / 400), v = node(p, g, rtrue); pk1 = fmax(pk1, fabs(g)); pk2 = fmax(pk2, fabs(v)); }
    double k[2] = { step_for(pk1) / 25, step_for(pk2) / 25 }, z[2] = { 0, 0 }, w = 2 * M_PI * 7.7 / N;
    for (int rec = 0; rec < 2; rec++) {
        double ph = 2 * M_PI * rnd();
        for (int i = 0; i < N; i++) {
            double g = off + amp * sin(w * i + ph), v = node(p, g, rtrue) * gain2;
            x1[i] = (int16_t)fmax(-128, fmin(127, lrint(g / k[0] + 1.7 * zerr + 0.7 * gauss())));
            x2[i] = (int16_t)fmax(-128, fmin(127, lrint(v / k[1] - 1.3 * zerr + 0.7 * gauss())));
        }
        CHECK(!pt_fold(&a, x1, x2, N, w, k, z), "fold");
    }
    pt_curve(&a, r, 1e6, c);
    CHECK(c->wild < 0.04 * c->v1, "%.3f V of %.2f do not repeat", c->wild, c->v1);
}

/* as meter_part.c does it: both ways with +-3.5 V, then each way that conducts alone */
static int two(const part_t *p, pt_two_t *o, pt_look_t *l, double zerr, double g2)
{
    pt_curve_t c;
    double v[2] = { 0 }, i[2] = { 0 }, v01[2] = { 0 };
    curve(p, 3.4, 0, 1000, 1004, zerr, g2, &c);
    pt_look(&c, l);
    if (l->linear) return 0;
    for (int d = 0; d < 2; d++) {
        if (!l->on[d]) continue;
        curve(p, 1.7, d ? -1.7 : 1.7, 1000, 1004, zerr, g2, &c);
        v[d] = pt_drop(&c, d, 0, &i[d]);
        if (i[d] > 2e-4) v01[d] = pt_drop(&c, d, 1e-4, NULL);
    }
    pt_diode(v, i, v01, o);
    return 1;
}

/* pins 1-2, 1-3, 2-3; cal: with the channels calibrated */
static void pair_curves(const part_t t[3], pt_net_t *n, int cal)
{
    static const int A[3] = { 0, 0, 1 }, B[3] = { 1, 2, 2 };
    pt_curve_t c;
    memset(n, 0, sizeof *n);
    for (int k = 0; k < 3; k++) { curve(&t[k], 3.4, 0, 1000, 1004, rnd() * 2 - 1, cal ? 0.996 + 0.008 * rnd() : 0.97 + 0.06 * rnd(), &c); pt_net_put(n, A[k], B[k], &c, cal ? 1e5 : 1.5e4); }
}

/* a transistor with pins b, c, e as the three pairs see it */
static void bjt(int pnp, int b, int c, int e, double damper, part_t t[3])
{
    static const int A[3] = { 0, 0, 1 }, B[3] = { 1, 2, 2 };
    memset(t, 0, 3 * sizeof *t);
    for (int k = 0; k < 3; k++) {
        int x = A[k], y = B[k];
        dio_t be = { 0.665, 1.05 }, bc = { 0.640, 1.05 }, dm = { 0.6, 1.5 };
        if (x == b || y == b) {
            dio_t d = x == e || y == e ? be : bc;
            if ((x == b) != pnp) t[k].f = d; else t[k].b = d;
        } else if (damper > 0) { if ((x == e) != pnp) t[k].f = dm; else t[k].b = dm; }
        (void)c;
    }
}

int main(void)
{
    srand(5);
    pt_two_t o;
    pt_look_t l;
    static const struct { const char *name; part_t p; int kind, dir; double vf; const char *say; } T[] = {
        { "1N4148", { .f = { 0.60, 1.9 } }, PK_DIODE, 0, 0.60, "Silicon diode" },
        { "1N4148 turned", { .b = { 0.60, 1.9 } }, PK_DIODE, 1, 0.60, "Silicon diode" },
        { "1N4007", { .f = { 0.58, 1.8 } }, PK_DIODE, 0, 0.58, "Silicon diode" },
        { "1N5819", { .f = { 0.19, 1.05 } }, PK_DIODE, 0, 0.19, "Schottky or germanium diode" },
        { "red LED", { .f = { 1.66, 1.9 } }, PK_LED, 0, 1.66, "LED, red" },
        { "yellow LED", { .f = { 1.83, 1.9 } }, PK_LED, 0, 1.83, "LED, red, orange or yellow" },
        { "green LED", { .b = { 2.02, 2 } }, PK_LED, 1, 2.02, "LED, yellow or green" },
        { "blue LED", { .f = { 2.72, 2.5 } }, PK_LED, 0, 2.70, "LED, blue, white or bright green" },
        { "infrared LED", { .f = { 1.08, 1.6 } }, PK_LED, 0, 1.08, "Infrared LED" },
        { "zener 2.4 V", { .f = { 0.71, 1.1 }, .b = { 1.9, 8 } }, PK_ZENER, 0, 0.71, "Zener diode" },
        { "two crossed", { .f = { 0.6, 1.9 }, .b = { 0.6, 1.9 } }, PK_PAIR, 0, 0.60, "Two diodes, crossed" },
        { "two Schottkys crossed", { .f = { 0.2, 1.05 }, .b = { 0.2, 1.05 } }, PK_PAIR, 0, 0.20, "Two Schottky diodes, crossed" },
        { "two LEDs crossed", { .f = { 1.7, 1.9 }, .b = { 1.7, 1.9 } }, PK_TVS, 0, 1.7, "Two-way: TVS, two zeners, or two LEDs" },
    };
    for (int k = 0; k < (int)(sizeof T / sizeof *T); k++) for (int n = 0; n < 12; n++) {
        double z = rnd() * 2 - 1, g = n % 3 == 0 ? 1 : 0.97 + 0.06 * rnd();
        int nl = two(&T[k].p, &o, &l, z, g);
        CHECK(nl, "%s: taken as linear (bent %.3f)", T[k].name, l.bent);
        if (!nl) continue;
        int twins = T[k].kind == PK_PAIR || T[k].kind == PK_TVS;
        CHECK(o.kind == T[k].kind && (twins || o.dir == T[k].dir), "%s: kind %d dir %d vf %.3f vz %.3f (zero %.2f gain %.3f)", T[k].name, o.kind, o.dir, o.vf, o.vz, z, g);
        CHECK(!strcmp(o.what, T[k].say) || (g != 1 && !strncmp(o.what, T[k].say, 4)), "%s: \"%s\", %.3f V", T[k].name, o.what, o.vf);
        CHECK(fabs(o.vf - T[k].vf) < 0.03 + 0.04 * T[k].vf, "%s: %.3f V instead of %.3f at %.2f mA", T[k].name, o.vf, T[k].vf, o.iff * 1e3);
    }
    /* resistors are no diodes, and nothing is nothing */
    static const double R[] = { 0.01, 1, 10, 100, 1e3, 1e4, 1e5, 1e6, 1e9 };
    for (int k = 0; k < 9; k++) for (int n = 0; n < 12; n++) {
        part_t p = { .r = R[k] };
        double g = k < 1 || n % 2 ? 1 : 0.97 + 0.06 * rnd();
        int nl = two(&p, &o, &l, rnd() * 2 - 1, g);
        CHECK(!nl, "%g ohm: taken as a diode (bent %.3f)", R[k], l.bent);
        if (!nl && g == 1 && R[k] >= 100 && R[k] <= 1e4) CHECK(fabs(l.z / R[k] - 1) < 0.05, "%g ohm: %g", R[k], l.z);
    }

    /* three leads: every pin order */
    static const int PERM[6][3] = { { 0, 1, 2 }, { 0, 2, 1 }, { 1, 0, 2 }, { 1, 2, 0 }, { 2, 0, 1 }, { 2, 1, 0 } };
    pt_net_t net;
    pt_three_t q;
    part_t t[3];
    for (int k = 0; k < 6; k++) for (int pnp = 0; pnp < 2; pnp++) for (int dm = 0; dm < 2; dm++) for (int n = 0; n < 5; n++) {
        int b = PERM[k][0], c = PERM[k][1], e = PERM[k][2];
        bjt(pnp, b, c, e, dm, t);
        pair_curves(t, &net, n & 1);
        pt_three(&net, &q);
        if (dm && q.kind != (pnp ? P3_PNP : P3_NPN)) pt_other(&q);
        CHECK(q.kind == (pnp ? P3_PNP : P3_NPN) && q.b == b && q.damper == dm, "%s b%d c%d e%d%s: kind %d b%d c%d e%d damper %d", pnp ? "PNP" : "NPN", b, c, e, dm ? " damper" : "", q.kind, q.b, q.c, q.e, q.damper);
        if (dm) CHECK(q.c == c && q.e == e, "damper: collector %d emitter %d", q.c, q.e);
    }
    static const int A[3] = { 0, 0, 1 }, B[3] = { 1, 2, 2 };
    for (int k = 0; k < 6; k++) {
        int g = PERM[k][0], d = PERM[k][1], s = PERM[k][2];
        memset(t, 0, sizeof t);
        for (int i = 0; i < 3; i++) if (A[i] != g && B[i] != g) { dio_t bd = { 0.55, 1.5 }; if (A[i] == s) t[i].f = bd; else t[i].b = bd; }
        pair_curves(t, &net, k & 1); pt_three(&net, &q);
        CHECK(q.kind == P3_MOS && q.b == g && q.c == d && q.e == s, "MOS g%d d%d s%d: kind %d %d %d %d", g, d, s, q.kind, q.b, q.c, q.e);
        for (int i = 0; i < 3; i++) if (A[i] != g && B[i] != g) { memset(&t[i], 0, sizeof t[i]); t[i].r = 3; }
        pair_curves(t, &net, k & 1); pt_three(&net, &q);
        CHECK(q.kind == P3_CHARGED && q.b == g, "charged MOS: kind %d, gate %d not %d", q.kind, q.b, g);
        /* a JFET */
        for (int pch = 0; pch < 2; pch++) {
            memset(t, 0, sizeof t);
            for (int i = 0; i < 3; i++) { dio_t gd = { 0.7, 1.1 }; if (A[i] != g && B[i] != g) t[i].r = 180; else if ((A[i] == g) != pch) t[i].f = gd; else t[i].b = gd; }
            pair_curves(t, &net, k & 1); pt_three(&net, &q);
            CHECK(q.kind == (pch ? P3_JFET_P : P3_JFET_N) && q.b == g && fabs(q.ohm / 180 - 1) < 0.1, "JFET: kind %d gate %d not %d, %.0f ohm", q.kind, q.b, g, q.ohm);
        }
        /* two diodes in a row, s to d to g */
        memset(t, 0, sizeof t);
        for (int i = 0; i < 3; i++) {
            int a = A[i], b = B[i], far = a != d && b != d;
            dio_t x = { far ? 1.2 : 0.6, far ? 3.8 : 1.9 };
            int fwd = a == s || (a == d && b == g);
            if (fwd) t[i].f = x; else t[i].b = x;
        }
        pair_curves(t, &net, k & 1); pt_three(&net, &q);
        CHECK(q.kind == P3_CHAIN && q.b == d && q.e == s && q.c == g, "chain: kind %d %d %d %d", q.kind, q.b, q.c, q.e);
        /* a potentiometer, wiper d */
        memset(t, 0, sizeof t);
        for (int i = 0; i < 3; i++) t[i].r = A[i] != d && B[i] != d ? 10e3 : A[i] == s || B[i] == s ? 3e3 : 7e3;
        pair_curves(t, &net, 1); pt_three(&net, &q);
        CHECK(q.kind == P3_POT && q.b == d && fabs(q.ohm / 1e4 - 1) < 0.15, "pot: kind %d wiper %d not %d, %.0f ohm", q.kind, q.b, d, q.ohm);
    }
    memset(t, 0, sizeof t);
    for (int n = 0; n < 20; n++) { pair_curves(t, &net, n & 1); pt_three(&net, &q); CHECK(q.kind == P3_NOTHING, "nothing: kind %d", q.kind); }

    /* gain: 100 kohm from collector to base */
    static const double H[] = { 5, 40, 110, 250, 600 };
    for (int k = 0; k < 5; k++) for (int pnp = 0; pnp < 2; pnp++) for (int n = 0; n < 5; n++) {
        part_t p = { .hfe = H[k], .rb = 1e5, .vbe = 0.65, .pnp = pnp };
        pt_curve_t c;
        double ic;
        curve(&p, 1.7, pnp ? -1.7 : 1.7, 1000, 1004, rnd() - 0.5, 1, &c);
        double h = pt_hfe(&c, pnp, 0.66, 1e5, &ic);
        CHECK(fabs(h / H[k] - 1) < (H[k] < 20 ? 0.4 : 0.15), "gain %g: %.1f at %.2f mA", H[k], h, ic * 1e3);
    }
    /* a MOSFET's threshold */
    for (int n = 0; n < 10; n++) {
        part_t p = { .vth = n & 1 ? -1.9 : 1.9, .kp = 0.3, .f = { n & 1 ? 0.55 : 0, 1.5 }, .b = { n & 1 ? 0 : 0.55, 1.5 } };
        pt_curve_t c;
        curve(&p, 3.4, 0, 1000, 1004, 0, 1, &c);
        double v = pt_drop(&c, n & 1, 2.5e-4, NULL);
        CHECK(fabs(v - 1.93) < 0.08, "threshold %.3f", v);
    }
    /* something else on CH2: hum, a square wave */
    for (int k = 0; k < 6; k++) {
        static int16_t x1[N], x2[N];
        static const double HZ[3] = { 50, 137, 1000 };
        pt_acc_t a;
        pt_curve_t c;
        memset(&a, 0, sizeof a);
        for (int i = 0; i < N; i++) {
            double q = sin(2 * M_PI * 7.7 / N * HZ[k % 3] / 100 * i + 1);
            x1[i] = (int16_t)lrint(80 * sin(2 * M_PI * 7.7 / N * i));
            x2[i] = (int16_t)lrint(k > 2 ? (q > 0 ? 40 : 0) : 30 * q);
        }
        double kv[2] = { 0.04, 0.04 }, z[2] = { 0, 0 };
        CHECK(!pt_fold(&a, x1, x2, N, 2 * M_PI * 7.7 / N, kv, z), "fold");
        pt_curve(&a, 1000, 1e6, &c);
        CHECK((c.wild > 0.08 * c.v1) == (k % 3 != 2), "foreign %g Hz: %.3f of %.2f V", HZ[k % 3], c.wild, c.v1);       /* (1 kHz is a multiple: it repeats) */
    }
    /* what R, C and L look like over the frequencies */
    static const struct { const char *name; double r, l, c; int par, fn; } E[] = {
        { "100 nF", 0.1, 0, 100e-9, 0, MF_C }, { "1000 uF", 0.05, 10e-9, 1000e-6, 0, MF_C }, { "22 pF", 1, 0, 22e-12, 0, MF_C },
        { "10 uH", 0.1, 10e-6, 0, 0, MF_L }, { "1 mH 12 ohm", 12, 1e-3, 0, 0, MF_L }, { "1 H 500 ohm", 500, 1, 0, 0, MF_L },
        { "4.7 ohm", 4.7, 10e-9, 0, 0, MF_R }, { "1 kohm", 1000, 5e-9, 0, 0, MF_R }, { "470 kohm", 470e3, 0, 0.3e-12, 1, MF_R },
        { "10 kohm with 1 nF", 1e4, 0, 1e-9, 1, MF_R } };
    for (int k = 0; k < 10; k++) {
        mc_part_t p[MC_NF];
        double u[MC_NF];
        uint8_t st[MC_NF];
        for (int f = 0; f < MC_NF; f++) {
            double w = 2 * M_PI * MC_F[f];
            cpx z = E[k].par ? 1 / (1 / E[k].r + w * E[k].c * I) : E[k].r + w * E[k].l * I + (E[k].c > 0 ? 1 / (w * E[k].c * I) : 0);
            mc_part(z, MC_F[f], MF_AUTO, MM_AUTO, 0, &p[f]);
            double az = cabs(z), uz = 0.01 + 0.1 / az + az / 1e6 + w * 0.5e-12 * az + w * 1e-8 / az;
            u[f] = mc_shown_unc(&p[f], uz);
            st[f] = f != 1;
        }
        int b = pt_rlc(p, u, st);
        CHECK(b >= 0 && p[b].fn == E[k].fn, "%s: %d at %g Hz", E[k].name, b < 0 ? -1 : p[b].fn, b < 0 ? 0 : MC_F[b]);
        if (b >= 0 && E[k].fn == MF_C) CHECK(fabs(p[b].c / E[k].c - 1) < 0.05, "%s: %g", E[k].name, p[b].c);
        if (b >= 0 && E[k].fn == MF_L) CHECK(fabs(p[b].l / E[k].l - 1) < 0.05, "%s: %g", E[k].name, p[b].l);
    }
    /* the same parts read one frequency after the other, as the tester does:
     * the right answer, and after how many readings */
    static const struct { const char *name; double r, l, c; int par, fn, most; } PARTS[] = {
        { "nothing", 1e9, 0, 0.5e-12, 1, 0, 1 }, { "a wire", 0.03, 20e-9, 0, 0, 0, 2 }, { "100 nF", 0.1, 0, 100e-9, 0, MF_C, 1 },
        { "1 uF", 0.1, 5e-9, 1e-6, 0, MF_C, 1 }, { "1000 uF", 0.05, 10e-9, 1000e-6, 0, MF_C, 2 }, { "22 pF", 1, 0, 22e-12, 0, MF_C, 2 },
        { "1 nF", 1, 0, 1e-9, 0, MF_C, 1 }, { "1 uH", 0.05, 1e-6, 0, 0, MF_L, 2 }, { "10 uH", 0.1, 10e-6, 0, 0, MF_L, 2 },
        { "100 uH 5 ohm", 5, 100e-6, 0, 0, MF_L, 2 }, { "1 mH 12 ohm", 12, 1e-3, 0, 0, MF_L, 2 }, { "10 mH 12 ohm", 12, 10e-3, 0, 0, MF_L, 2 },
        { "1 H 500 ohm", 500, 1, 0, 0, MF_L, 3 }, { "1 ohm", 1, 10e-9, 0, 0, MF_R, 3 }, { "4.7 ohm", 4.7, 10e-9, 0, 0, MF_R, 2 },
        { "47 ohm", 47, 10e-9, 0, 0, MF_R, 2 }, { "1 kohm", 1000, 5e-9, 0, 0, MF_R, 1 }, { "47 kohm", 47e3, 0, 0.3e-12, 1, MF_R, 1 },
        { "10 kohm with 1 nF", 1e4, 0, 1e-9, 1, MF_R, 3 } };
    for (unsigned k = 0; k < sizeof PARTS / sizeof *PARTS; k++) {
        mc_part_t p[MC_NF];
        double u[MC_NF], all[MC_NF];
        uint8_t st[MC_NF] = { PR_NONE };
        pt_look_t look = { .linear = 1 };
        int n = 0, best = -1, fi;
#define ZAT(f) (PARTS[k].par ? 1 / (1 / PARTS[k].r + 2 * M_PI * (f) * PARTS[k].c * I) : PARTS[k].r + 2 * M_PI * (f) * PARTS[k].l * I + (PARTS[k].c > 0 ? 1 / (2 * M_PI * (f) * PARTS[k].c * I) : 0))
        cpx z0 = ZAT(100.0);
        look.z = cabs(z0) < 1e5 ? cabs(z0) : 1e12;
        look.deg = look.z < 1e11 ? carg(z0) * 180 / M_PI : 0;
        while ((fi = pt_next(&look, 1000, p, u, st, best)) >= 0 && n < 9) {
            for (int f = 0; f < MC_NF; f++) {
                double w = 2 * M_PI * MC_F[f], az = cabs(ZAT(MC_F[f]));
                all[f] = 0.01 + 0.1 / az + az / 2e5 + w * 1e-12 * az + w * 1e-8 / az;
            }
            cpx z = ZAT(MC_F[fi]);
            n++;
            if (cabs(z) > 20e3 && all[fi] > 0.5) { st[fi] = PR_OPEN; continue; }
            if (cabs(z) < 50 && all[fi] > 0.8) { st[fi] = PR_SHORT; continue; }
            mc_part(z, MC_F[fi], MF_AUTO, MM_AUTO, 0, &p[fi]);
            u[fi] = mc_shown_unc(&p[fi], all[fi]);
            st[fi] = PR_OK;
            best = fi;
            if (p[fi].fn == MF_C || p[fi].fn == MF_L) for (int f = 0; f < MC_NF; f++) if (all[f] < all[fi] / 1.5 && all[f] < all[best]) best = f;
        }
        for (int f = 0; f < MC_NF; f++) if (st[f] != PR_OK) st[f] = 0;
        int b = pt_rlc(p, u, st);
        if (b >= 0 && u[b] > 0.6) b = -1;
        CHECK((b < 0 ? 0 : p[b].fn) == PARTS[k].fn, "%s in steps: %d at %g Hz", PARTS[k].name, b < 0 ? 0 : p[b].fn, b < 0 ? 0 : MC_F[b]);
        CHECK(n <= PARTS[k].most, "%s: %d readings", PARTS[k].name, n);
        if (b >= 0 && PARTS[k].fn == MF_C) CHECK(fabs(p[b].c / PARTS[k].c - 1) < 0.08, "%s: %g", PARTS[k].name, p[b].c);
        if (b >= 0 && PARTS[k].fn == MF_L) CHECK(fabs(p[b].l / PARTS[k].l - 1) < 0.08, "%s: %g", PARTS[k].name, p[b].l);
    }
    printf("part tester: %d checks passed, %d failed\n", g_ok, g_bad);
    return g_bad != 0;
}
