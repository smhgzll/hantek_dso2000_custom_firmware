/* mexact_test.c - phoenix's time measurements between the samples (mexact.h)
 * on made-up records: a period, pulse width or edge time is known here, so the
 * answer can be held against it. Also prints what phoenix's whole samples give. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "../../src/dsomod/mexact.h"

#define N 4000
static int16_t s[N];
static int bad, checks;

static void chk(const char *what, double got, double want, double tol)
{
    checks++;
    if (fabs(got - want) <= tol) return;
    bad++;
    printf("BAD %-52s %.6g, want %.6g +- %.2g\n", what, got, want, tol);
}

static double noise(double rms)
{
    double u = (rand() + 1.0) / (RAND_MAX + 2.0), v = rand() / (double)RAND_MAX;
    return rms * sqrt(-2 * log(u)) * cos(2 * M_PI * v);
}

/* a pulse train with edges of `edge` samples (0 to 100 %), phase in samples */
static double pulse(double t, double per, double high, double edge)
{
    double x = fmod(fmod(t, per) + per, per);
    if (x < edge) return x / edge;
    if (x < high) return 1;
    if (x < high + edge) return 1 - (x - high) / edge;
    return 0;
}

int main(void)
{
    char w[96];
    mx_t m;
    /* sines: from 2.3 samples a period to one period on the screen */
    static const double P[] = { 2.3, 2.7, 3.3, 4.97, 6.62, 10.03, 19.9, 50.1, 333.3, 1500 };
    for (unsigned k = 0; k < sizeof P / sizeof P[0]; k++)
        for (int amp = 25; amp <= 100; amp += 25)
            for (int r = 0; r < 20; r++) {
                double ph = rand() / (double)RAND_MAX, rms = r & 1 ? 0.7 : 0;
                int off = rand() % 41 - 20;
                for (int i = 0; i < N; i++) s[i] = (int16_t)lrint(off + amp * sin(2 * M_PI * (i / P[k] + ph)) + noise(rms));
                mx_scan(s, N, off * 256, &m);
                if (P[k] < 2.5 && amp < 50) continue;       /* (near the limit, noise hides crossings) */
                snprintf(w, sizeof w, "sine, %g samples a period, %d codes, noise %.1f", P[k], amp, rms);
                chk(w, m.period / P[k], 1, 1.5 / N + (P[k] > 300 ? 0.15 * P[k] / N / (amp / 25.0) * 0.5 : 0));
                if (P[k] > 4) chk(w, m.high / m.period, 0.5, 0.02);
            }
    /* pulses: period, width, duty, edges */
    static const double H[] = { 0.1, 0.25, 0.5, 0.8 };
    for (unsigned k = 4; k < sizeof P / sizeof P[0]; k++)
        for (unsigned h = 0; h < 4; h++) {
            double per = P[k], high = per * H[h], ed = fmin(high, per - high) * 0.4;
            if (ed < 1.5) continue;
            double ph = rand() / (double)RAND_MAX * per;
            for (int i = 0; i < N; i++) s[i] = (int16_t)lrint(-50 + 100 * pulse(i + ph, per, high, ed));
            mx_scan(s, N, 0, &m);
            snprintf(w, sizeof w, "pulse, period %g, high %g, edges %g", per, high, ed);
            chk(w, m.period / per, 1, 1e-3);
            chk(w, m.high, high, 0.1);
            chk(w, m.low, per - high, 0.1);
            /* (a straight line between samples cannot follow edges of 1 to 2 samples) */
            double tol = ed < 2.5 ? 0.45 : 0.15 + ed * 0.01;
            chk(w, mx_edge(s, N, -40 * 256, 40 * 256), ed * 0.8, tol);
            chk(w, mx_edge(s, N, 40 * 256, -40 * 256), ed * 0.8, tol);
        }
    /* not steady: the first period and the first pulse, as phoenix */
    static const int BITS[] = { 0, 1, 0, 1, 1, 0, 0, 1, 1, 1, 0, 1, 0, 0, 0, 1, 0, 1, 1, 0 };
    for (int i = 0; i < N; i++) s[i] = BITS[i / 200] ? 60 : -60;
    mx_scan(s, N, 0, &m);
    chk("data, the first period", m.period, 400, 0.01);
    chk("data, the first pulse", m.high, 200, 0.01);
    chk("data, the first gap", m.low, 200, 0.01);
    chk("data, starts with a rising edge", m.rising, 1, 0);
    /* a steady period with another width each time (PWM) */
    for (int i = 0; i < N; i++) s[i] = i % 100 < 20 + (i / 100 * 37) % 60 ? 60 : -60;
    mx_scan(s, N, 0, &m);
    chk("PWM, the period", m.period, 100, 0.01);
    chk("PWM, the first whole pulse", m.high, 57, 0.01);
    /* nothing to measure */
    for (int i = 0; i < N; i++) s[i] = (int16_t)(i & 3);
    mx_scan(s, N, 256, &m);
    chk("no crossing: no period", m.period + m.high + m.low, 0, 0);
    chk("no crossing: no edge", mx_edge(s, N, 0, 512), 0, 4);
    for (int i = 0; i < N; i++) s[i] = i < 2000 ? -50 : 50;
    mx_scan(s, N, 0, &m);
    chk("one edge: no period", m.period + m.high + m.low, 0, 0);
    chk("one edge of one sample", mx_edge(s, N, -40 * 256, 40 * 256), 0.8, 0.01);
    chk("one edge up: none down", mx_edge(s, N, 40 * 256, -40 * 256), 0, 0);
    printf("%d checks, %d wrong\n", checks, bad);
    return bad != 0;
}
