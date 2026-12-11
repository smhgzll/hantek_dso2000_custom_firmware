/* resp_test.c - host test: `dsomod cal resp`'s arithmetic (src/dsomod/resp.c)
 * on made-up points: a first-order low-pass and a second-order one of known
 * corner, the V/div choice, the nearest point, the sort and the gains.
 *
 *   cc -O2 -Wall -Wextra -I../../src/dsomod -o resp_test resp_test.c -lm && ./resp_test
 *   (make test-resp does this) */
#include <math.h>
#include <stdio.h>
#include "resp.c"

static int checks, failed;

static void ok(int cond, const char *what)
{
    checks++;
    if (!cond) { failed++; printf("FAIL: %s\n", what); }
}

static void near(double got, double want, double tol, const char *what)
{
    checks++;
    if (!(fabs(got - want) <= tol)) { failed++; printf("FAIL: %s: %.6g, expected %.6g\n", what, got, want); }
}

/* points of 1 kHz .. 500 MHz, 1-2-5 steps, in a shuffled order */
static int make(resp_pt_t *p, double fc, int order, double vpp0)
{
    static const double m[] = { 1, 2, 5 };
    int n = 0;
    for (double d = 1e3; d < 1e8 * 1.01; d *= 10)
        for (int k = 0; k < 3 && n < RESP_MAX; k++) {
            double f = d * m[k], r = f / fc;
            p[n].f = f;
            p[n].vpp = vpp0 / (order == 1 ? sqrt(1 + r * r) : sqrt(1 + r * r * r * r));
            p[n].clipped = 0;
            n++;
        }
    for (int i = 0; i < n; i += 2) {                   /* shuffle: swap pairs */
        int j = (i * 7 + 3) % n;
        resp_pt_t t = p[i]; p[i] = p[j]; p[j] = t;
    }
    return n;
}

int main(void)
{
    resp_pt_t p[RESP_MAX];

    /* first order, fc = 3 MHz: sort, gains against the lowest, -3 dB */
    int n = make(p, 3e6, 1, 2.0);
    resp_sort(p, n);
    int sorted = 1;
    for (int i = 1; i < n; i++) if (p[i].f <= p[i - 1].f) sorted = 0;
    ok(sorted, "sorted by frequency");
    near(p[0].f, 1e3, 1e-9, "lowest first");
    resp_gain(p, n, 0);
    near(p[0].db, 0, 1e-9, "lowest is 0 dB");
    near(p[n - 1].f, 5e8, 1e-3, "highest last");
    /* against 1 kHz, which is itself 0.0000005 dB down */
    near(p[n - 1].db, -20 * log10(sqrt(1 + (p[n - 1].f / 3e6) * (p[n - 1].f / 3e6))) +
                      20 * log10(sqrt(1 + (1e3 / 3e6) * (1e3 / 3e6))), 1e-9, "gain at 500 MHz");
    double f3 = resp_cross(p, n, 3);
    /* between 2 and 5 MHz, interpolated in log f on a curve that is not a
     * straight line there: within 10 % of the true corner */
    ok(f3 > 2e6 && f3 < 5e6, "first order: -3 dB between 2 and 5 MHz");
    near(f3 / 3e6, 1, 0.10, "first order: -3 dB near 3 MHz");

    /* the same with points 1 % apart around the corner: within 1 % */
    resp_pt_t q[3];
    for (int i = 0; i < 3; i++) {
        q[i].f = i == 0 ? 1e3 : 3e6 * (i == 1 ? 0.99 : 1.01);
        double r = q[i].f / 3e6;
        q[i].vpp = 1 / sqrt(1 + r * r);
    }
    resp_gain(q, 3, 0);
    near(resp_cross(q, 3, 3) / 3e6, 1, 0.01, "first order: fine points");

    /* second order, fc = 40 MHz, against a reference 1 dB above */
    n = make(p, 40e6, 2, 1.0);
    resp_sort(p, n);
    double ref = pow(10, 1 / 20.0);
    resp_gain(p, n, ref);
    near(p[0].db, -1, 1e-6, "against the reference: -1 dB at 1 kHz");
    f3 = resp_cross(p, n, 3);
    ok(f3 > 20e6 && f3 < 50e6, "second order: -3 dB between 20 and 50 MHz");
    /* steeper: 1-2-5 points put it about 18 % low (the docs say to add
     * points near the corner) */
    near(f3 / 40e6, 1, 0.25, "second order: -3 dB near 40 MHz");
    for (int i = 0; i < 3; i++) {
        q[i].f = i == 0 ? 1e3 : 40e6 * (i == 1 ? 0.99 : 1.01);
        double r = q[i].f / 40e6;
        q[i].vpp = 1 / sqrt(1 + r * r * r * r);
    }
    resp_gain(q, 3, 0);
    near(resp_cross(q, 3, 3) / 40e6, 1, 0.01, "second order: fine points");

    /* flat: no -3 dB */
    for (int i = 0; i < n; i++) p[i].vpp = 1.0;
    resp_gain(p, n, 0);
    near(resp_cross(p, n, 3), 0, 0, "flat: none");
    near(resp_cross(p, 1, 3), 0, 0, "one point: none");

    /* a peak first, then the fall: -3 dB against the first point */
    resp_pt_t k[4] = { { 1e3, 1.0, 0, 0, 0 }, { 1e6, 1.4, 0, 0, 0 }, { 1e7, 0.9, 0, 0, 0 }, { 1e8, 0.5, 0, 0, 0 } };
    resp_gain(k, 4, 0);
    f3 = resp_cross(k, 4, 3);
    double want = exp(log(1e7) + (20 * log10(0.9) + 3) / (20 * log10(0.9) - 20 * log10(0.5)) * (log(1e8) - log(1e7)));
    near(f3, want, want * 1e-9, "after a peak: interpolated between 10 and 100 MHz");

    /* nearest point */
    resp_pt_t a[3] = { { 1000, 1, 0, 0, 0 }, { 5000, 1, 0, 0, 0 }, { 20000, 1, 0, 0, 0 } };
    ok(resp_near(a, 3, 1009, 0.01) == 0, "near: 1009 is 1000's");
    ok(resp_near(a, 3, 1011, 0.01) == -1, "near: 1011 is new");
    ok(resp_near(a, 3, 19900, 0.01) == 2, "near: 19900 is 20000's");
    ok(resp_near(a, 0, 1000, 0.01) == -1, "near: no points");

    /* the V/div step: the smallest with the sine at most 6 divisions high */
    static const double st[] = { 2e-3, 5e-3, 10e-3, 20e-3, 50e-3, 100e-3, 200e-3, 500e-3, 1, 2, 5, 10 };
    ok(resp_step(3.0, st, 12, 6) == 7, "3 Vpp: 500 mV/div");
    ok(resp_step(3.1, st, 12, 6) == 8, "3.1 Vpp: 1 V/div");
    ok(resp_step(0.01, st, 12, 6) == 0, "10 mVpp: 2 mV/div");
    ok(resp_step(0.012, st, 12, 6) == 0, "12 mVpp: 2 mV/div (6 divisions)");
    ok(resp_step(61, st, 12, 6) == -1, "61 Vpp: none");

    /* gains of nothing */
    resp_gain(p, 0, 0);
    resp_pt_t z[2] = { { 1e3, 0, 0, 0, 0 }, { 1e4, 1, 0, 0, 0 } };
    resp_gain(z, 2, 1);
    ok(isinf(z[0].db) && z[0].db < 0, "0 V: minus infinity");

    printf("resp_test: %d checks, %d failed\n", checks, failed);
    return failed != 0;
}
