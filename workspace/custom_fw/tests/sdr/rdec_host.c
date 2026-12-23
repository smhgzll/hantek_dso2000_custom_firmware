/* rdec_host.c - host test: how an RTL-SDR stick's pairs are made fewer
 * (src/dsomod/rdec.h, docs/RTLSDR.md): what is in the channel stays as it
 * was, what would fold into it is gone, the strongest signal does not
 * overflow, and it does not matter in which portions the pairs come. */
#include "rdec.h"
#include <stdio.h>
#include <stdlib.h>
static int bad;
static void check(int ok, const char *what, double a, double b) { if (!ok) { bad++; printf("FAILED: %s (%g, %g)\n", what, a, b); } }
/* the strength of a tone at fr (of the rate) */
static double level(const int16_t *o, int n, double fr)
{
    double a = 0, b = 0;
    for (int i = n / 4; i < n; i++) { double c = cos(2 * M_PI * fr * i), s = sin(2 * M_PI * fr * i); a += o[2 * i] * c + o[2 * i + 1] * s; b += o[2 * i + 1] * c - o[2 * i] * s; }
    return hypot(a, b) / (n - n / 4);
}
int main(void)
{
    enum { N = 192000 };
    static uint8_t in[2 * N + 4] __attribute__((aligned(4)));
    static int16_t o[N], o2[N];
    static rdec_t d;
    static const struct { int m; double pass, stop, in, out; } K[3] = { { 4, 75e3, 160e3, 0.5, -30 }, { 12, 25e3, 55e3, 0.3, -44 }, { 24, 14e3, 26e3, 0.3, -44 } };
    for (int j = 0; j < 3; j++) {
        const int m = K[j].m;
        double worst_in = 0, worst_out = -200, at_out = 0, edge = 0;
        for (int k = -240; k <= 240; k++) {
            double hz = k * 2e3 + (abs(k) == 240 ? 500 : 0), ph = 0;
            for (int i = 0; i < N; i++, ph += 2 * M_PI * hz / 960e3) for (int c = 0; c < 2; c++) in[2 * i + c] = (uint8_t)lrint(127.5 + 126 * (c ? sin(ph) : cos(ph)) + (rand() / (RAND_MAX + 1.0) - .5));
            rdec_open(&d, m);
            int n = 0, n2;
            for (int at = 0; at < N; ) { int l = 1 + rand() % 5000; if (l > N - at) l = N - at; n += rdec_run(&d, in + 2 * at, l, o + 2 * n); at += l; }
            double g = 20 * log10(level(o, n, hz / (960e3 / m)) / (126 * RD_GAIN) + 1e-9);
            rdec_open(&d, m);
            n2 = rdec_run(&d, in, N, o2);
            check(n == n2 && !memcmp(o, o2, (size_t)n * 4), "the same in one go", n, n2);
            check(abs(n - N / m) <= d.t / d.m + 1, "how many", n, N / m);
            if (fabs(hz) <= K[j].pass) { if (fabs(g) > fabs(worst_in)) worst_in = g; }
            else if (fabs(hz) >= K[j].stop && g > worst_out) worst_out = g, at_out = hz;
            if (k == 50) edge = g;
        }
        printf("960,000 to %d,000: %d taps, +-%.0f kHz within %.2f dB, at 100 kHz %.1f dB, from %.0f kHz on %.1f dB (at %.0f)\n", 960 / m, d.t, K[j].pass / 1e3, fabs(worst_in), edge, K[j].stop / 1e3, worst_out, at_out / 1e3);
        check(fabs(worst_in) < K[j].in, "the channel is flat", worst_in, 0);
        check(worst_out < K[j].out, "nothing folds into the channel", worst_out, 0);
        /* full scale, square, and the worst that can be: every sample against the sign of what it is multiplied by */
        static const uint8_t E[2] = { 0, 255 };
        static const int H[7] = { -1, 0, 9, 16, 9, 0, -1 };
        static double all[2 * RD_T + 8];
        memset(all, 0, sizeof all);
        rdec_open(&d, m);
        for (int i = 0; i < d.t; i++) for (int q = 0; q < 7; q++) all[2 * i + q] += H[q] * d.h[i < d.t / 2 ? i : d.t - 1 - i];
        const int len = 2 * d.t + 5;
        for (int t = 0; t < 24; t++) {
            for (int i = 0; i < 2 * N; i++) in[i] = t < 4 ? E[(i & 1 ? t >> 1 : t) & 1] : E[rand() & 1];
            if (t > 15) for (int i = 0; i < N; i++) { double c = all[(i + t) % len]; in[2 * i] = E[(c > 0) ^ (t & 1)]; in[2 * i + 1] = E[(c > 0) ^ (t >> 1 & 1)]; }
            rdec_open(&d, m);
            int n = rdec_run(&d, in, N, o);
            for (int i = 8; i < n; i++) for (int c = 0; c < 2; c++) {
                double v = 0;                            /* as it should be, in plain numbers; the first step's k-th is made of the pairs 2 k - 6 .. 2 k */
                for (int q = 0; q < len; q++) v += all[q] * (in[2 * (m * i + q - 6) + c] - 128);
                v /= 8192;
                if (fabs(o[2 * i + c] - v) > 3) { check(0, "full scale", o[2 * i + c], v); i = n; break; }
            }
        }
    }
    puts(bad ? "FAILED" : "rdec: ok");
    return bad != 0;
}
