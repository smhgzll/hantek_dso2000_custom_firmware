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
    /* 180 MHz at 500 MSa/s, 25 points a sample, drawn over 5.5 periods: its edges move by the clocks' 0.15 ns and
     * the tops differ, so one period is up to 6 % off and some tops stay below 90 % */
    {
        double worst = 0, steady = 0, rise = 0;
        for (int r = 0; r < 300; r++) {
            double ph = rand() / (double)RAND_MAX, mv[9], am[9], T = 138.9;
            int nn = 770, lo = 999, hi = -999;
            for (int i = 0; i < 9; i++) { mv[i] = noise(0.15 / 5.556); am[i] = 18 + noise(1.0); }
            for (int i = 0; i < nn; i++) {
                double t = i / T + ph;
                int c = (int)t;
                double u = t - c, j = mv[c] + (mv[c + 1] - mv[c]) * u, g = am[c] + (am[c + 1] - am[c]) * u;
                s[i] = (int16_t)lrint(g * sin(6.283185307179586 * (t + j)));
                lo = s[i] < lo ? s[i] : lo; hi = s[i] > hi ? s[i] : hi;
            }
            mx_scan(s, nn, (lo + hi) * 128, &m);
            double e = fabs(m.period / T - 1), rt = mx_edge(s, nn, lo * 256 + (hi - lo) * 26, lo * 256 + (hi - lo) * 230);
            worst = e > worst ? e : worst;
            rise = rt > rise ? rt : rise;
            chk("180 MHz: duty", 100 * m.high / m.period, 50, 5);
            steady += m.steady;
        }
        chk("180 MHz: the period, worst of 300", worst, 0, 0.025);
        chk("180 MHz: steady, all but a few of 300", steady, 300, 6);
        chk("180 MHz: the longest rise of 300 (a period is 139)", rise, 45, 22);
    }
    /* one false edge (a dip through the middle) among many: the others are the period */
    for (int i = 0; i < N; i++) s[i] = (int16_t)lrint(60 * sin(6.283185307179586 * i / 100));
    for (int i = 1520; i < 1526; i++) s[i] = -20;
    mx_scan(s, N, 0, &m);
    chk("a dip: the period", m.period, 100, 0.2); chk("a dip: the width", m.high, 50, 0.3); chk("a dip: not steady", m.steady, 0, 0);
    /* an edge that turns round: not measured beside others, but alone it is */
    for (int i = 0; i < N; i++) {
        int c = i / 100, p = i % 100;
        s[i] = (int16_t)(c & 1 ? (p < 10 ? 60 - 12 * p : -60) : p < 10 ? -60 + (c == 4 ? 9 : 12) * p : c == 4 ? 30 : 60);
        if (c == 5) s[i] = (int16_t)(p < 10 ? 30 - 6 * p : -30);
    }
    chk("a top that stays low: the other edges", mx_edge(s, N, -48 * 256, 48 * 256), 8, 0.2);
    for (int i = 0; i < N; i++) s[i] = (int16_t)(i < 500 ? -60 : i < 600 ? 30 : i < 700 ? -30 : 60);
    chk("one edge that turns round", mx_edge(s, N, -48 * 256, 48 * 256), 200, 1.1);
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
    /* what a fast signal looks like at a slow rate */
    chk("449 MHz at 500 MSa/s", mx_fold(449e6, 500e6), 51e6, 1);
    chk("10.007 MHz at 5 MSa/s", mx_fold(10.007e6, 5e6), 7000, 1);
    chk("50 MHz at 25 MSa/s", mx_fold(50e6, 25e6), 0, 1);
    chk("49.99886 MHz at 25 MSa/s", mx_fold(49.99886e6, 25e6), 1140, 1);
    chk("10 MHz at 25 MSa/s", mx_fold(10e6, 25e6), 10e6, 1);
    chk("the same wave", mx_folds(449e6, 500e6, 50.9e6), 1, 0);
    chk("another wave", mx_folds(449e6, 500e6, 40e6), 0, 0);
    /* a crystal's counts, and noise: the number of crossings in a second spreads by its root */
    chk("one clock", mx_same_clock(49998860, 49998301), 1, 0);
    chk("one slow clock", mx_same_clock(1000, 1001), 1, 0);
    chk("nothing counted", mx_same_clock(0, 0), 0, 0);
    srand(7);
    int passed = 0;
    for (int i = 0; i < 20000; i++) {
        double f = 1e5 * pow(2000, rand() / (double)RAND_MAX), z[2];        /* 100 kHz to 200 MHz */
        for (int k = 0; k < 2; k++) { z[k] = 0; for (int j = 0; j < 12; j++) z[k] += rand() / (double)RAND_MAX - 0.5; }
        passed += mx_same_clock(f + z[0] * sqrt(f), f + z[1] * sqrt(f));
    }
    chk("noise that looks like a clock, of 20000 pairs", passed, 0, 1600);   /* twice in a row: under 1 % */
    /* levels, and what goes beyond them: a square wave from -38 to 37 with ringing of 20 % after each edge,
     * 480 points a period; a dip of 5 before each rising edge and a bump of 8 before each falling one */
    mx_lv_t v;
    double sh[4];
    for (int noise = 0; noise < 2; noise++) {
        for (int i = 0; i < N; i++) {
            int ph = i % 480, high = ph < 240, p = ph % 240;
            double ring = 15 * cos(6.283185307179586 * p / 24) * exp(-p / 16.0);
            s[i] = (int16_t)lrint((high ? 37 + ring : -38 - ring) + (p > 225 ? (high ? 8 : -5) : 0) + (noise ? (rand() % 3) - 1 : 0));
        }
        mx_levels(s, N, &v);
        chk("square with ringing: top", v.top, 37, 0.5);
        chk("square with ringing: base", v.base, -38, 0.5);
        chk("square with ringing: max", v.max, 52, 1.1);
        mx_shoot(s, N, &v, sh);
        chk("after a rising edge", sh[MX_RISE_OVER], 15, 1.1);
        chk("before a falling edge", sh[MX_FALL_PRE], 8, 1.1);
        chk("after a falling edge", sh[MX_FALL_OVER], 15, 1.1);
        chk("before a rising edge", sh[MX_RISE_PRE], 5, 1.1);
    }
    for (int i = 0; i < N; i++) s[i] = (int16_t)lrint(80 * sin(6.283185307179586 * i / 333.3));
    mx_levels(s, N, &v);
    chk("a sine has no flat part: top", v.top, 80, 1);
    chk("a sine has no flat part: base", v.base, -80, 1);
    mx_shoot(s, N, &v, sh);
    chk("a sine: nothing beyond", sh[0] + sh[1] + sh[2] + sh[3], 0, 0.5);
    for (int i = 0; i < N; i++) s[i] = (int16_t)(i % 200 < 100 ? i % 200 - 50 : 150 - i % 200);
    mx_levels(s, N, &v);
    chk("a triangle: top", v.top, 50, 1);
    chk("a triangle: base", v.base, -50, 1);
    for (int i = 0; i < N; i++) s[i] = i % 1000 < 30 ? (i % 1000 < 3 ? 60 : 40) : -40;
    mx_levels(s, N, &v);
    chk("short pulses with a spike: top", v.top, 40, 0);
    chk("short pulses with a spike: base", v.base, -40, 0);
    for (int i = 0; i < N; i++) s[i] = i < 1500 ? -30 - (i > 1480) * 4 : i < 1510 ? 41 : 30;
    mx_levels(s, N, &v);
    mx_shoot(s, N, &v, sh);
    chk("one step: over", sh[MX_RISE_OVER], 11, 0);
    chk("one step: pre", sh[MX_RISE_PRE], 4, 0);
    chk("one step: no falling edge", sh[MX_FALL_OVER] + sh[MX_FALL_PRE], -2, 0);
    for (int i = 0; i < N; i++) s[i] = 12;
    mx_levels(s, N, &v);
    chk("a flat line", v.max == 12 && v.min == 12 && v.top == 12 && v.base == 12, 1, 0);
    mx_shoot(s, N, &v, sh);
    chk("a flat line: no edge", sh[0] + sh[1] + sh[2] + sh[3], -4, 0);
    /* the counter against the wave: 50 MHz at 25 MSa/s is a line, at 500 kSa/s a wave of 1.11 kHz with
     * ragged edges (the signal's own jitter of 0.5 ns is 9 degrees), at 450 MSa/s a clean one of 50 MHz */
    for (int i = 0; i < N; i++) s[i] = 40 + (rand() & 1);
    mx_scan(s, N, 40 * 256 + 128, &m);
    chk("a line and a sure count", mx_too_fast(49.99889e6, 25e6, 25e6, 1, &m), 1, 0);
    chk("a line and a count that moves", mx_too_fast(49.99889e6, 25e6, 25e6, 0, &m), 0, 0);
    int ragged = 0;
    for (int i = 0; i < N; i++) {
        double t = i / 500e3 + 0.5e-9 * (rand() / (double)RAND_MAX - 0.5) * 2;
        s[i] = (int16_t)(sin(6.283185307179586 * fmod(49.99889e6 * t, 1)) > 0 ? 50 : -50);
    }
    mx_scan(s, N, 0, &m);
    ragged = m.period > 0 && !mx_folds(49.99889e6, 500e3, 500e3 / m.period);
    chk("ragged edges: not the folded frequency", ragged, 1, 0);
    chk("ragged edges and a sure count", mx_too_fast(49.99889e6, 500e3, 500e3, 1, &m), 1, 0);
    chk("ragged edges, a count that moves", mx_too_fast(49.99889e6, 500e3, 500e3, 0, &m), 0, 0);
    for (int i = 0; i < N; i++) s[i] = (int16_t)(50 * sin(6.283185307179586 * i / 80));
    mx_scan(s, N, 0, &m);
    chk("clean", m.clean, 1, 0);
    chk("a clean wave of another frequency", mx_too_fast(330e3, 500e3, 500e3, 1, &m), 0, 0);
    chk("a clean wave that the count folds to", mx_too_fast(506250, 500e3, 500e3, 0, &m), 1, 0);
    chk("a count that the rate can show", mx_too_fast(6250, 500e3, 500e3, 1, &m), 0, 0);
    chk("no rate", mx_too_fast(6250, 0, 0, 1, &m), 0, 0);
    /* the delays: two waves, the same and shifted, wherever the screen begins */
    for (int k = 0; k < 400; k++) {
        static int16_t q[N];
        double T = 25 + rand() / (double)RAND_MAX * 300, at = rand() / (double)RAND_MAX * T, sh = k % 4 == 0 ? 0 : k % 4 == 1 ? T / 2 : (rand() / (double)RAND_MAX - 0.4) * 0.8 * T, d = 0;
        mx_t a, b;
        for (int i = 0; i < N; i++) {
            s[i] = (int16_t)lrint(60 * sin(6.283185307179586 * (i + at) / T) + (rand() & 1));
            q[i] = (int16_t)lrint(45 * sin(6.283185307179586 * (i + at - sh) / T) + (rand() & 1));
        }
        mx_scan(s, N, 128, &a);
        mx_scan(q, N, 128, &b);
        double tol = 0.3 + T / 200, same = sh < -0.45 * T ? sh + T : sh, other = sh + T / 2 >= 0.75 * T ? sh - T / 2 : sh + T / 2;
        chk("FRR", mx_delay(&a, 1, &b, 1, &d), 1, 0); chk("FRR", d, same, tol);
        chk("FFF", mx_delay(&a, 0, &b, 0, &d), 1, 0); chk("FFF", d, same, tol);
        if (fabs(sh + T / 2 - 0.75 * T) < 2 * tol) continue;
        chk("FRF", mx_delay(&a, 1, &b, 0, &d), 1, 0); chk("FRF", d, other, tol);
        chk("FFR", mx_delay(&a, 0, &b, 1, &d), 1, 0); chk("FFR", d, other, tol);
        chk("turned round", mx_delay(&b, 1, &a, 1, &d), 1, 0);
        chk("turned round", fabs(d) , k % 4 == 1 ? T / 2 : fabs(same) < 0.44 * T ? fabs(same) : fabs(d), tol);
    }
    /* a trace drawn from further on in its record (the independent trigger): its edges moved back
     * give the delays of the trace as captured, of one frequency and of two */
    int border = 0, all = 0;
    for (int k = 0; k < 600; k++) {
        enum { W = 600, L = 3 * N };
        static int16_t x[L], y[L];
        /* (one frequency, or two that phoenix's rule does not take for one: 20 % apart at least) */
        double Ta = 20 + rand() / (double)RAND_MAX * 150, r = 0.55 + rand() / (double)RAND_MAX * 1.2;
        if (r > 0.8 && r < 1.2) r = r < 1 ? 0.8 : 1.2;
        double Tb = k % 3 ? Ta * r : Ta;
        double pa = rand() / (double)RAND_MAX * Ta, pb = rand() / (double)RAND_MAX * Tb, d1 = 0, d2 = 0;
        int sq = k % 5 == 4, from = N, by = (int)lrint((rand() / (double)RAND_MAX - 0.5) * 2 * (k % 7 == 0 ? 6 * Tb : Tb));
        for (int i = 0; i < L; i++) {
            double u = sin(6.283185307179586 * (i + pa) / Ta), v = sin(6.283185307179586 * (i + pb) / Tb);
            x[i] = (int16_t)lrint((sq ? (u > 0 ? 50 : -50) : 60 * u) + (rand() & 1));
            y[i] = (int16_t)lrint((sq ? (v > 0 ? 40 : -40) : 45 * v) + (rand() & 1));
        }
        mx_t a, b, c;
        mx_scan(x + from, W, 128, &a);
        mx_scan(y + from, W, 128, &b);                     /* as captured */
        mx_scan(y + from + by, W, 128, &c);                /* drawn `by` samples later */
        mx_move(&c, by, W);
        snprintf(w, sizeof w, "moved back %d of %.1f, %s, %.1f / %.1f", by, Tb, sq ? "square" : "sine", Ta, Tb);
        for (int ka = 0; ka < 2; ka++)
            for (int kb = 0; kb < 2; kb++) {
                int o1 = mx_delay(&a, ka, &b, kb, &d1), o2 = mx_delay(&a, ka, &c, kb, &d2);
                chk(w, o2, o1, 0);
                if (!o1 || !o2) continue;
                /* (a square wave's edge is anywhere within its sample: two of them, one period apart, may be a
                 * sample apart in their places; the period's error adds up over the move) */
                double tol = (sq ? 1.1 : 0.6) + Tb / 100 + 0.003 * abs(by), e = fmod(fabs(d1 - d2), Tb);
                /* a whole period apart: an edge at the screen's border, or the nearest one near the end
                 * of its window (as the reading of a trace as captured jumps there from frame to frame) */
                if (fabs(d1 - d2) > tol && fmin(e, Tb - e) < tol) { border++; continue; }
                chk(w, d2, d1, tol);
            }
        double l1 = (b.end[1] - a.at[1]) / 256.0, l2 = (c.end[1] - a.at[1]) / 256.0, e = fmod(fabs(l1 - l2), Tb);
        double tl = (sq ? 1.1 : 0.6) + Tb / 100 + 0.003 * abs(by);
        if (fabs(l1 - l2) > tl && fmin(e, Tb - e) < tl) border++;
        else chk(w, l2, l1, tl);                              /* LRR */
        all += 5;
    }
    printf("  (moved back: %d of %d readings a whole period from the one as captured)\n", border, all);
    chk("moved back: a whole period from it, few", border < all / 25, 1, 0);
    /* the mean of single periods */
    {
        uint32_t p[60];
        int keep;
        for (int i = 0; i < 60; i++) p[i] = 125000 + (uint32_t)(rand() % 2001) - 1000;
        chk("periods: the mean", mx_mean_period(p, 48, &keep), 125000, 350); chk("periods: all kept", keep, 48, 0);
        chk("periods: more than fit", mx_mean_period(p, 60, &keep), 125000, 350); chk("periods: 48 kept", keep, 48, 0);
        p[20] = 900; p[41] = 61000; p[47] = 250000;
        chk("periods: false edges", mx_mean_period(p, 48, &keep), 125000, 350); chk("periods: false edges, all kept", keep, 48, 0);
        p[47] = 41700; chk("periods: one of another signal", mx_mean_period(p, 48, &keep), 125000, 350);
        p[46] = 41650; p[45] = 41660;
        chk("periods: another signal", mx_mean_period(p, 48, &keep), 41670, 1); chk("periods: three kept", keep, 3, 0);
        chk("periods: the first", mx_mean_period(p, 1, &keep), p[0], 0); chk("periods: none", mx_mean_period(p, 0, &keep), 0, 0);
    }
    /* three pulses, the same ones 7.4 periods later: the first to the first */
    {
        static int16_t q[N];
        mx_t a, b;
        double d = 0;
        for (int i = 0; i < N; i++) {
            s[i] = i >= 200 && i < 260 && (i - 200) % 20 < 10 ? 50 : -50;
            q[i] = i >= 348 && i < 408 && (i - 348) % 20 < 10 ? 50 : -50;
        }
        mx_scan(s, N, 0, &a);
        mx_scan(q, N, 0, &b);
        mx_delay(&a, 1, &b, 1, &d); chk("bursts", d, 148, 0.01);
        mx_delay(&a, 1, &b, 0, &d); chk("bursts, up to down", d, 158, 0.01);
        for (int i = 0; i < N; i++) q[i] = 0;
        mx_scan(q, N, 0, &b);
        chk("a wave without edges", mx_delay(&a, 1, &b, 1, &d), 0, 0);
    }
    /* RISE of 180 MHz with the other channel's 50 MHz square wave on it (a real record's lines): half of the edges turn round */
    {
        int late = 0, none = 0;
        for (int r = 0; r < 300; r++) {
            static int16_t q[700];
            static const double L[][2] = { { 180, 6.8 }, { 150, 2.7 }, { 50, 2.3 }, { 100, 1 }, { 80, 0.4 } };
            double ph[5];
            for (int k = 0; k < 5; k++) ph[k] = rand() / (double)RAND_MAX;
            for (int i = 0; i < 700; i++) {
                double x = 0;
                for (int k = 0; k < 5; k++) x += L[k][1] * sin(2 * M_PI * (L[k][0] / 500 * i + ph[k]));
                q[i] = (int16_t)lrint(x + noise(0.5));
            }
            double t = mx_edge(q, 700, -6 * 256, 6 * 256) * 2;       /* (levels that the tall periods reach) */
            none += !(t > 0);
            late += t > 3.4;                    /* ns; a sine has 1.64, with three samples a period and straight lines up to 2.5 */
        }
        chk("RISE with another signal on it: too long", late, 0, 3);
        chk("RISE with another signal on it: none", none, 0, 3);
    }
    /* two to four samples a period: the frequency from neighbouring samples */
    {
        static const double F[] = { 126, 150, 175.0245, 200, 220, 240, 246 };      /* MHz at 500 MSa/s */
        int wrong = 0, none = 0, heard = 0, slow = 0;
        for (unsigned k = 0; k < sizeof F / sizeof F[0]; k++)
            for (int lag = 1; lag < 20; lag += 6)
                for (int r = 0; r < 200; r++) {
                    static int16_t q[160 * 19];
                    double ph = rand() / (double)RAND_MAX, amp = r & 1 ? 12 : 7, rms = r & 1 ? 1.5 : 2;
                    for (int i = 0; i < 160 * lag; i++) q[i] = (int16_t)lrint(40 + amp * sin(2 * M_PI * (F[k] / 500 * i / lag + ph)) + noise(rms));
                    double f = mx_sine(q, 160 * lag, lag) * 500;
                    if (!(f > 0)) none++;
                    else if (fabs(f - F[k]) > 0.004 * F[k]) wrong++;
                }
        for (int r = 0; r < 2000; r++) {
            static int16_t q[160];
            double a = 0, b = 0, per = 10 + rand() % 400, ph = rand() / (double)RAND_MAX;
            for (int i = 0; i < 160; i++) {                 /* noise through about 70 MHz, twice */
                a += 0.6 * (noise(8) - a); b += 0.6 * (a - b); q[i] = (int16_t)lrint(b);
            }
            heard += mx_sine(q, 160, 1) > 0;
            for (int i = 0; i < 160; i++) q[i] = (int16_t)lrint((fmod(i / per + ph, 1) < 0.5 ? 30 : -30) + noise(1.5));
            slow += mx_sine(q, 160, 1) > 0;                 /* square waves up to 50 MHz */
        }
        chk("sine near half the rate: wrong", wrong, 0, 8);
        chk("sine near half the rate: not found", none, 0, 60);
        chk("noise taken for a sine", heard, 0, 0);
        chk("a slower square wave taken for a sine", slow, 0, 0);
        for (int i = 0; i < 200; i++) s[i] = 7;
        chk("a flat line", mx_sine(s, 160, 1), 0, 0);
        chk("too short", mx_sine(s, 31, 1), 0, 0);
        int pulled = 0;
        for (int r = 0; r < 500; r++) {                     /* 260 MHz seen as 240, and radio stations */
            static int16_t q[160];
            double ph[6];
            for (int k = 0; k < 6; k++) ph[k] = rand() / (double)RAND_MAX;
            for (int i = 0; i < 160; i++) {
                double x = 8 * sin(2 * M_PI * (0.48 * i + ph[0]));
                for (int k = 1; k < 6; k++) x += 1.3 * sin(2 * M_PI * ((86 + 4 * k) / 500.0 * i + ph[k]));
                q[i] = (int16_t)lrint(x + noise(1));
            }
            double f = mx_sine(q, 160, 1) * 500;
            pulled += f > 0 && fabs(f - 240) > 1;
        }
        chk("240 MHz with radio stations: more than 1 MHz off", pulled, 0, 5);
        double worst = 0;
        for (double x = -1; x <= 1; x += 0.001) worst = fmax(worst, fabs(mx_turns(x) - acos(x) / 2 / M_PI));
        chk("mx_turns against acos", worst, 0, 2e-5);
    }
    /* 180 MHz with as much 50 MHz on it, and its 100 and 150: no frequency by its edges. The counter said 106 MHz */
    {
        static const double F[4] = { 180, 50, 100, 150 }, A[4] = { 8.9, 8.7, 3.0, 3.6 };
        static int16_t q[760];
        int shown = 0, hidden = 0, bursts = 0, humps = 0, half = 0, mixed = 0, odd = 0;
        mx_t m;
        for (int r = 0; r < 4000; r++) {
            double fs = r & 1 ? 1000 : 500, ph = rand() / (double)RAND_MAX, p2 = rand() / (double)RAND_MAX;
            int n = r & 2 ? 152 : 304;
            for (int i = 0; i < n; i++) {
                double x = noise(0.6);
                for (int k = 0; k < 4; k++) x += A[k] * sin(2 * M_PI * (F[k] / fs * i + (k ? F[k] / 50 * p2 : ph)));
                q[i] = (int16_t)lrint(x);
            }
            mx_scan(q, n, 0, &m);
            shown += !mx_chance(&m, m.period, fs * 1e6, fs * 1e6, 106e6);
            double f = 20 + rand() % 160;                   /* a sine alone, the counter right or not there yet */
            for (int i = 0; i < n; i++) q[i] = (int16_t)lrint(20 * sin(2 * M_PI * (f / 1000 * i + ph)) + noise(0.6));
            mx_scan(q, n, 0, &m);
            hidden += mx_chance(&m, m.period, 1e9, 1e9, r & 4 ? f * 1e6 : 0);
            for (int i = 0; i < n; i++) q[i] = (int16_t)(i % 100 < 60 && i % 20 < 10 ? 30 : -30);     /* bursts of three, slow */
            mx_scan(q, n, 0, &m);
            bursts += mx_chance(&m, m.period, 1e6, 1e6, 30e3);
            odd += mx_repeats(q, n, 1e6 / 30e3);            /* (the counter's mean of them) */
            /* 50 MHz with a hump: the counter is right, or misses every second one */
            double per = 8 + rand() % 500 / 10.0, amp = 10 + rand() % 50;
            for (int i = 0; i < n; i++)
                q[i] = (int16_t)lrint(amp * (sin(2 * M_PI * (i / per + ph)) + 0.9 * sin(4 * M_PI * (i / per + ph) + 6.28 * p2)) + noise(0.6));
            humps += !mx_repeats(q, n, per);
            half += mx_repeats(q, n, 2 * per);
            for (int i = 0; i < n; i++)                     /* the mixture from above, and what the counter says for it */
                q[i] = (int16_t)lrint(9 * sin(2 * M_PI * (0.18 * i + ph)) + 9 * sin(2 * M_PI * (0.05 * i + p2)) + noise(0.6));
            mixed += mx_repeats(q, n, 1000.0 / (50 + rand() % 70));
        }
        chk("two signals in one: a frequency", shown, 0, 0);
        chk("a sine from 20 to 180 MHz: none", hidden, 0, 0);
        chk("bursts of 50 kHz: none", bursts, 0, 0);
        chk("a wave with a hump does not repeat", humps, 0, 0);
        chk("a wave with a hump repeats after two periods only", half, 0, 0);
        chk("two signals in one repeat", mixed, 0, 0);
        chk("bursts repeat with their mean rate", odd, 0, 0);
    }
    /* 2.5 to 8 points a period (100 MHz at 500 MSa/s): the counter's frequency is divided only for a wave that
     * repeats after two or three counts and not after one. Seen on the scope: CH2 with 50 MHz and a hump of
     * the 100 MHz on CH1, its level through the hump, counted 100 MHz */
    {
        static int16_t q[4000];
        int alone = 0, two = 0, three = 0, mixed = 0, small = 0, tries = 0;
        for (int r = 0; r < 3000; r++) {
            int n = r & 1 ? 4000 : 1000;
            double per = 2.5 + (rand() % 5500) / 1000.0, amp = 8 + rand() % 60, ph = rand() / (double)RAND_MAX,
                   p2 = rand() / (double)RAND_MAX, nz = 0.3 + (rand() % 10) / 10.0;
            for (int i = 0; i < n; i++) q[i] = (int16_t)lrint(amp * sin(2 * M_PI * (i / per + ph)) + noise(nz));
            alone += mx_times(q, n, per) != 1;              /* a sine: the count is right */
            for (int i = 0; i < n; i++)                     /* a sine of half the count's frequency, with a hump of it */
                q[i] = (int16_t)lrint(amp * (sin(2 * M_PI * (i / (2 * per) + ph)) + 0.9 * sin(2 * M_PI * (i / per + p2))) + noise(nz));
            two += mx_times(q, n, per) != 2;
            for (int i = 0; i < n; i++)                     /* a third, with a hump of three times its frequency */
                q[i] = (int16_t)lrint(amp * (sin(2 * M_PI * (i / (3 * per) + ph)) + 0.8 * sin(2 * M_PI * (i / per + p2))) + noise(nz));
            if (3 * per * 3 + 40 < n) { tries++; three += mx_times(q, n, per) != 3; }
            double g = 1.3 + (rand() % 1000) / 1000.0;     /* two signals not in step (4 % at least): never a division */
            if (fabs(g - 2) < 0.08 || fabs(g - 1.5) < 0.06) g += 0.16;     /* (with 3/2 the wave repeats after three) */
            for (int i = 0; i < n; i++)
                q[i] = (int16_t)lrint(amp * (sin(2 * M_PI * (i / per + ph)) + sin(2 * M_PI * (i / (per * g) + p2))) + noise(nz));
            int tm = mx_times(q, n, per);
            mixed += tm == 2 || tm == 3;
            if (tm == 2 || tm == 3) printf("  (divided by %d: %d points, a count of %.3f points, the other %.4f times as slow)\n", tm, n, per, g);
            for (int i = 0; i < n; i++)                     /* a little of the slower one only: the count is right */
                q[i] = (int16_t)lrint(amp * (sin(2 * M_PI * (i / per + ph)) + 0.15 * sin(2 * M_PI * (i / (2 * per) + p2))) + noise(nz));
            small += mx_times(q, n, per) != 1;
        }
        chk("2.5-8 points a period, a sine: count kept", alone, 0, 0);
        chk("a hump of twice the frequency: count / 2", two, 0, 0);
        chk("a hump of three times the frequency: count / 3", three, 0, 0);
        chk("two signals not in step: no division", mixed, 0, 0);
        chk("a little of half the frequency: count kept", small, 0, 0);
        chk("cases with room for three periods", tries > 1000, 1, 0);
        int k[3] = { 0, 0, 0 };                             /* the record from the scope, as it was: 10 points a period */
        for (int i = 0; i < 4000; i++)
            q[i] = (int16_t)lrint(-5 + 22 * sin(2 * M_PI * (i / 10.0 + 0.1)) + 12 * sin(2 * M_PI * (i / 5.0 + 0.3)) + noise(0.7));
        k[0] = mx_times(q, 4000, 5.0); k[1] = mx_times(q, 4000, 5.0 * 1.000004); k[2] = mx_times(q, 4000, 4.99998);
        chk("50 MHz with a 100 MHz hump at 500 MSa/s: count / 2", k[0] * 100 + k[1] * 10 + k[2], 222, 0);
        /* the edges have half its period (0.3 % off): every second crossing gives the whole one. Made
         * like a record of the scope: 43 codes of 50 MHz, 37 of 100 MHz, 8 of 150 MHz */
        int wrong = 0, got = 0, single = 0, twos = 0;
        for (int r = 0; r < 2000; r++) {
            double per = 5 + (rand() % 11000) / 1000.0, a = 15 + rand() % 50, ph = rand() / (double)RAND_MAX;
            double p2 = rand() / (double)RAND_MAX, p3 = rand() / (double)RAND_MAX, b = a * (0.7 + (rand() % 30) / 100.0);
            int top = -32768, base = 32767, ups = 0, st = -1;
            for (int i = 0; i < 4000; i++) {
                q[i] = (int16_t)lrint(a * sin(2 * M_PI * (i / per + ph)) + b * sin(2 * M_PI * (2 * i / per + p2))
                                      + 0.19 * a * sin(2 * M_PI * (3 * i / per + p3)) + noise(0.6));
                top = q[i] > top ? q[i] : top;
                base = q[i] < base ? q[i] : base;
            }
            int mid = (top + base) / 2;
            for (int i = 0; i < 4000; i++) {                /* how often it goes up through the middle, as mx_scan() */
                int to = st != 1 && q[i] > mid + MX_HYST ? 1 : st != 0 && q[i] < mid - MX_HYST ? 0 : -1;
                if (to < 0) continue;
                ups += st >= 0 && to;
                st = to;
            }
            double v = mx_every(q, 4000, (top + base) * 128, 2, per * (0.97 + (rand() % 60) / 1000.0));
            double x = ups / (4000 / per);
            twos += fabs(x - 2) < 0.01;
            got += fabs(x - 2) < 0.01 && v > 0;
            single += x < 1.25 && v > 0;
            wrong += v > 0 && fabs(v / per - 1) > 0.001;
        }
        chk("a hump: every second crossing, right to 0.1 % or none", wrong, 0, 0);
        printf("  (%d of %d waves through the middle twice a period: their period from every second crossing)\n", got, twos);
        chk("a hump: found in most that go through the middle twice", got > twos / 2 && twos > 50, 1, 0);
        chk("a hump: none when it goes through once", single, 0, 0);
    }
    {
        /* the counter against the frame. A 10 kHz sine of 3 Vpp at 1 V/div (42 codes each way) with a
         * 10 MHz square coupled into it, as on the DSO2D15 (2026-12-18): the counter, at the full rate,
         * counted 196 and 308 kHz with a band of 12 codes; the points (50 MSa/s, 5 us/div, 4000 of them
         * = 80 us) catch the 10 MHz at the same 5 phases every time and had 2 codes rms, 5 at most, and
         * one crossing with that band */
        static int16_t q[4000];
        int over = 0, agree = 0, unsure = 0, n = 4000;
        double pts = 50e6, t = n / pts;
        for (int k = 0; k < 200; k++) {
            double ph = rand() / (double)RAND_MAX, p2 = rand() / (double)RAND_MAX;
            for (int i = 0; i < n; i++)
                q[i] = (int16_t)lrint(42 * sin(2 * M_PI * (1e4 * i / pts + ph)) + 3 * sin(2 * M_PI * (i / 5.0 + p2)) + noise(1.2));
            int r = mx_crossings(q, n, 0, 12);
            /* (0.8 of a period on the screen: 0 or 1 crossing) the counter: 10 kHz, then with the spikes counted again (196 and 308 kHz were read) */
            over += mx_count_vs_frame(196e3, r, t, pts) == 1 && mx_count_vs_frame(308e3, r, t, pts) == 1;
            agree += mx_count_vs_frame(1e4, r, t, pts) == 0;
            unsure += mx_count_vs_frame(10e6, r, t, pts) == -1;     /* CH1's 10 MHz: too fast for these points */
        }
        chk("counter vs frame: 196 and 308 kHz over 10 kHz on the screen are too many", over, 200, 0);
        chk("counter vs frame: 10 kHz agrees with 0.8 of a period", agree, 200, 0);
        chk("counter vs frame: 10 MHz at 50 MSa/s cannot be told", unsure, 200, 0);
        /* a clean square of 1 kHz over 10 ms: 10 crossings, the count of 1 kHz agrees, twice it does not */
        for (int i = 0; i < 4000; i++) q[i] = (int16_t)((i / 200) % 2 ? 40 : -40);
        int r = mx_crossings(q, 4000, 0, 7);
        chk("crossings of a square, 10 periods", r, 10, 0);
        chk("1 kHz counted: agrees", mx_count_vs_frame(1000, r, 0.01, 4e5), 0, 0);
        chk("2 kHz counted (a second hump): not 'too many' (twice, but not 3 more than 11)", mx_count_vs_frame(2000, r, 0.01, 4e5), -1, 0);
        chk("20 kHz counted: too many", mx_count_vs_frame(20e3, r, 0.01, 4e5), 1, 0);
        chk("50 kHz counted: 8 points a period, cannot say", mx_count_vs_frame(50e3, r, 0.01, 4e5), -1, 0);
        chk("no crossings, a count of 10 Hz over 10 ms: agrees", mx_count_vs_frame(10, 0, 0.01, 4e5), 0, 0);
        chk("nothing counted: cannot say", mx_count_vs_frame(0, 3, 0.01, 4e5), -1, 0);
    }
    {   /* Measure > Statistics: decimals down to the uncertainty's first digit, in phoenix's unit */
        chk("10 kHz +- 0.3 Hz: 10.0000 KHz", mx_stat_decimals(1e4, 0.09, 6), 4, 0);
        chk("the mean of 10000 values of 10 kHz +- 30 Hz: the same", mx_stat_decimals(1e4, 900.0 / 1e4, 6), 4, 0);
        chk("10 kHz +- 100 Hz: phoenix's two decimals", mx_stat_decimals(1e4, 1e4, 6), 0, 0);
        chk("3.22 V +- 20 mV: phoenix's", mx_stat_decimals(3.22, 4e-4, 4), 0, 0);
        chk("3.22 V, mean of 10000 +- 20 mV: 3 decimals (4 digits for volts)", mx_stat_decimals(3.22, 4e-4 / 1e4, 4), 3, 0);
        chk("-3.22 V the same", mx_stat_decimals(-3.22, 4e-4 / 1e4, 4), 3, 0);
        chk("2.5 us +- 0.1 ns: 2.5000 us", mx_stat_decimals(2.5e-6, 1e-20, 6), 4, 0);
        chk("998 kHz +- 1 mHz: 6 digits, 998.000 KHz", mx_stat_decimals(998e3, 1e-6, 6), 3, 0);
        chk("no spread: phoenix's", mx_stat_decimals(1e4, 0, 6), 0, 0);
        chk("a value of 0: phoenix's", mx_stat_decimals(0, 1e-6, 6), 0, 0);
        chk("not a number: phoenix's", mx_stat_decimals(NAN, 1e-6, 6), 0, 0);
        /* between the limits, the last digit shown is u's first one: 10^-d <= u < 10^(1-d) */
        int off = 0, n = 0;
        for (int k = 0; k < 20000; k++) {
            double v = pow(10, -9 + 15 * (rand() / (double)RAND_MAX)), rel = pow(10, -7 + 5 * (rand() / (double)RAND_MAX));
            double u = v * rel;
            int d = mx_stat_decimals(v, u * u, 9);
            if (!d) continue;
            double unit = 1;
            while (v / unit >= 1000) unit *= 1000;
            while (v / unit < 1) unit /= 1000;
            double s = v / unit, us = u / unit, last = pow(10, -d);
            int ints = s >= 100 ? 3 : s >= 10 ? 2 : 1;
            if (d == 9 - ints) { if (us >= 10 * last * 1.000001) off++; continue; }   /* capped: u is no larger than one more digit */
            n++;
            off += !(last <= us * 1.000001 && us < 10 * last * 1.000001);
        }
        chk("statistics digits: the last one is the uncertainty's first", off, 0, 0);
        chk("statistics digits: cases in the middle", n > 5000, 1, 0);
    }
    {   /* the uncertainty of each Statistics column (cols: 0 Cur, 1 Avg, 2 Max, 3 Min, 4 Rmse) */
        /* a 10 kHz counter, 1 Hz steps, 10000 values between 9999 and 10001, Rmse 0.5 Hz */
        chk("Cur: half of Max - Min, as Rmse is smaller", mx_stat_u2(0, 1e4, 10001, 9999, 0.5, 1e4), 1, 1e-12);
        chk("Max: the same", mx_stat_u2(2, 1e4, 10001, 9999, 0.5, 1e4), 1, 1e-12);
        chk("Avg: Rmse^2 / Count", mx_stat_u2(1, 1e4, 10001, 9999, 0.5, 1e4), 0.25 / 1e4, 1e-15);
        chk("Rmse: Rmse^2 / (2 Count)", mx_stat_u2(4, 1e4, 10001, 9999, 0.5, 1e4), 0.25 / 2e4, 1e-15);
        chk("Cur: Rmse when it is the larger", mx_stat_u2(0, 3.22, 3.23, 3.21, 0.02, 100), 4e-4, 1e-12);
        /* the steady counter: every value 10000, no spread at all */
        chk("no spread: phoenix's", mx_stat_u2(0, 1e4, 1e4, 1e4, 0, 1e4), 0, 0);
        chk("no spread, Avg: phoenix's", mx_stat_u2(1, 1e4, 1e4, 1e4, 0, 1e4), 0, 0);
        /* the same value every time, Rmse left at a rounding rest of the running sum */
        chk("rounding rest in Rmse: no spread", mx_stat_u2(0, 2.96, 2.96, 2.96, 3e-16, 500), 0, 0);
        chk("rounding rest in Rmse, Avg: no spread", mx_stat_u2(1, 2.96, 2.96, 2.96, 3e-16, 500), 0, 0);
        chk("a negative value: the same rule", mx_stat_u2(0, -1.5, -1.49, -1.51, 0.002, 100), 1e-4, 1e-12);
        chk("one value: phoenix's", mx_stat_u2(0, 1e4, 1e4, 1e4, 0.5, 1), 0, 0);
        chk("all zero: phoenix's", mx_stat_u2(0, 0, 0, 0, 0, 100), 0, 0);
        chk("not a number: phoenix's", mx_stat_u2(0, NAN, 1, 0, 0.1, 100), 0, 0);
        chk("Max below Min (not filled yet): phoenix's", mx_stat_u2(0, 1, 0, 2, 0.1, 100), 0, 0);
        /* end to end: the steady 10 kHz counter with 1 Hz steps */
        chk("10 kHz, 1 Hz steps, Cur: 10.000 KHz",
            mx_stat_decimals(1e4, mx_stat_u2(0, 1e4, 10001, 9999, 0.5, 1e4), 6), 3, 0);
        chk("10 kHz, 1 Hz steps, Avg of 10000: 6 digits",
            mx_stat_decimals(1e4, mx_stat_u2(1, 1e4, 10001, 9999, 0.5, 1e4), 6), 4, 0);
    }
    printf("%d checks, %d wrong\n", checks, bad);
    return bad != 0;
}
