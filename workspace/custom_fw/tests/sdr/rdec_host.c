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
    enum { N = 96000 };
    static uint8_t in[2 * N];
    static int16_t o[2 * N], o2[2 * N], q[2 * N];
    static rdec_t d; static rfir_t f;
    double worst_in = 0, worst_out = -200;
    for (int k = -48; k <= 48; k++) {
        double hz = k * 10e3, ph = 0;
        if (k == 48) hz = 479e3;
        for (int i = 0; i < N; i++, ph += 2 * M_PI * hz / 960e3) { in[2 * i] = (uint8_t)lrint(127.5 + 126 * cos(ph) + (rand() / (RAND_MAX + 1.0) - .5)); in[2 * i + 1] = (uint8_t)lrint(127.5 + 126 * sin(ph) + (rand() / (RAND_MAX + 1.0) - .5)); }
        rdec_open(&d);
        int n = 0, m2;
        for (int at = 0; at < N; ) { int m = 1 + rand() % 5000; if (m > N - at) m = N - at; n += rdec_run(&d, in + 2 * at, m, o + 2 * n); at += m; }
        double g = 20 * log10(level(o, n, hz / 320e3) / (126 * d.gain) + 1e-9);
        rdec_open(&d);
        m2 = rdec_run(&d, in, N, o2);
        check(n == m2 && !memcmp(o, o2, (size_t)n * 4), "the same in one go", n, m2);
        if (fabs(hz) <= 100e3) { if (fabs(g) > fabs(worst_in)) worst_in = g; }
        else if (fabs(hz) >= 220e3 && g > worst_out) worst_out = g;
    }
    check(fabs(worst_in) < 0.3, "the channel is flat", worst_in, 0);
    check(worst_out < -40, "nothing folds into the channel", worst_out, 0);
    printf("960,000 to 320,000: +-100 kHz within %.2f dB, from 220 kHz on %.1f dB\n", fabs(worst_in), worst_out);
    /* full scale, square: I and Q share a word */
    static const uint8_t E[2] = { 0, 255 };
    for (int t = 0; t < 64; t++) {
        for (int i = 0; i < 2 * N; i++) in[i] = t < 4 ? E[(i & 1 ? t >> 1 : t) & 1] : E[rand() & 1];
        rdec_open(&d);
        int n = rdec_run(&d, in, N, o);
        for (int i = 0; i < n; i++) for (int c = 0; c < 2; c++) {
            int32_t v = 0;                               /* as it should be, in plain numbers */
            for (int j = 0; j < RD_T; j++) v += d.c[j < RD_T / 2 ? j : RD_T - 1 - j] * (in[2 * (3 * i + j) + c] - 128);
            if (o[2 * i + c] != (int16_t)(v >> 2)) { check(0, "full scale", o[2 * i + c], v >> 2); i = n; break; }
        }
    }
    static const int M[2] = { 4, 8 };
    static const double PASS[2] = { 25e3, 14e3 };
    for (int k = 0; k < 2; k++) {
        double in_ = 0, out = -200;
        for (double hz = -160e3; hz < 160e3; hz += 1000) {
            rfir_open(&f, M[k], PASS[k] / 320e3);
            for (int i = 0; i < 16000; i++) { q[2 * i] = (int16_t)lrint(12000 * cos(2 * M_PI * hz / 320e3 * i)); q[2 * i + 1] = (int16_t)lrint(12000 * sin(2 * M_PI * hz / 320e3 * i)); }
            int n = 0;
            for (int at = 0; at < 16000; at += 1600) n += rfir_run(&f, q + 2 * at, 1600, o + 2 * n);
            double g = 20 * log10(level(o, n, hz / 320e3 * M[k]) / 12000 + 1e-9);
            if (fabs(hz) <= PASS[k]) { if (fabs(g) > fabs(in_)) in_ = g; }
            else if (fabs(hz) >= 320e3 / M[k] - PASS[k] && g > out) out = g;
        }
        printf("320,000 to %d,000: %d taps, +-%.0f kHz within %.2f dB, what folds there %.1f dB\n", 320 / M[k], f.n, PASS[k] / 1e3, fabs(in_), out);
        check(fabs(in_) < 0.5, "the narrow channel is flat", in_, 0);
        check(out < -45, "nothing folds into the narrow channel", out, 0);
    }
    puts(bad ? "FAILED" : "rdec: ok");
    return bad != 0;
}
