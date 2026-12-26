/* cvgen.h - made-up composite video for the decoder's tests (cv_host.c): PAL,
 * NTSC, SECAM or without colour, with any number of half lines a field, with
 * the vertical syncs that televisions and old computers send. A line is worked
 * out in steps of 25 ns, its edges rounded as a real encoder's, and then
 * sampled wherever the scope would. */
#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>

enum { G_MONO, G_PAL, G_NTSC, G_SECAM };
enum { VS_STD, VS_LONG, VS_XOR };                /* pulses as a station sends them; four lines low without a break; the line syncs turned round in it */
enum { PIC_BARS, PIC_TEXT, PIC_BLACK, PIC_WHITE };

typedef struct {
    int sys, lh;                                 /* half lines a field */
    double line, fsc;                            /* a line (s); the subcarrier (Hz), 0: the system's own */
    int vs, pic;
    double burst, white;                         /* the burst's and the white's height against the standard's; 0: 1 */
    double hue;                                  /* NTSC: the chroma turned against the burst (degrees) */
} gen_t;

#define G_STEP 25e-9
#define G_N    2720                              /* 68 us */

static double g_ly[G_N], g_lu[G_N], g_lv[G_N], g_lp[G_N], g_la[G_N];     /* a line: luminance and syncs, U, V, SECAM's phase and amplitude */

static double g_fsc(const gen_t *g) { return g->fsc > 0 ? g->fsc : g->sys == G_NTSC ? 315e6 / 88 : 4433618.75; }

static void g_smooth(double *a, int w)           /* a raised cosine w steps long */
{
    static double o[G_N];
    double k[64], s = 0;
    for (int i = 0; i < w; i++) s += k[i] = 1 - cos(2 * M_PI * (i + 1) / (w + 1));
    for (int i = 0; i < G_N; i++) {
        double v = 0;
        for (int j = 0; j < w; j++) { int q = i + j - w / 2; v += k[j] * a[q < 0 ? 0 : q >= G_N ? G_N - 1 : q]; }
        o[i] = v / s;
    }
    memcpy(a, o, sizeof o);
}

/* 5 x 7 letters, a few of them */
static int g_letter(int c, int x, int y)
{
    static const uint8_t F[8][7] = { { 14, 17, 17, 31, 17, 17, 17 }, { 30, 17, 30, 17, 17, 17, 30 }, { 14, 17, 16, 16, 16, 17, 14 }, { 31, 16, 30, 16, 16, 16, 31 },
                                     { 17, 17, 17, 31, 17, 17, 17 }, { 14, 4, 4, 4, 4, 4, 14 }, { 17, 27, 21, 21, 17, 17, 17 }, { 14, 17, 19, 21, 25, 17, 14 } };
    return x < 5 && y < 7 ? F[c & 7][y] >> (4 - x) & 1 : 0;
}

/* red, green, blue at x (0 .. 1) of row r of `rows` */
static void g_rgb(const gen_t *g, double x, int r, int rows, double *R, double *G, double *B, double *ga)
{
    static const double BAR[8][3] = { {.75,.75,.75}, {.75,.75,0}, {0,.75,.75}, {0,.75,0}, {.75,0,.75}, {.75,0,0}, {0,0,.75}, {0,0,0} };
    double y = (r + 0.5) / rows;
    *ga = 0;
    if (g->pic == PIC_BLACK) { *R = *G = *B = 0; return; }
    if (g->pic == PIC_WHITE) { *R = *G = *B = 1; return; }
    if (g->pic == PIC_BARS) {
        if (y < 0.5) { const double *b = BAR[(int)(x * 8) & 7]; *R = b[0]; *G = b[1]; *B = b[2]; }
        else if (y < 0.75) { double v = floor(x * 6) / 5; *R = *G = *B = v > 1 ? 1 : v; }
        else { static const double F[4] = { 1e6, 2e6, 3e6, 4e6 }; *R = *G = *B = 0.5; *ga = F[(int)(x * 4) & 3]; }
        return;
    }
    /* a home computer: a border, 40 x 25 letters of 8 x 8 points, some in other colours */
    double px = (x - 0.115) / 0.77 * 320, py = (y - 0.13) / 0.74 * 200;
    *R = .45; *G = .45; *B = .95;
    if (px < 0 || px >= 320 || py < 0 || py >= 200) return;
    int cx = (int)px / 8, cy = (int)py / 8, on = (cx * 7 + cy * 3) % 5 != 0 && g_letter(cx * 5 + cy, (int)px % 8, (int)py % 8);
    int k = cy % 5;
    *R = .2; *G = .2; *B = .65;
    if (on) { *R = k == 1 || k == 4 ? 1 : k == 0 ? .95 : 0.1; *G = k == 1 ? .3 : k == 3 ? .5 : .95; *B = k == 0 ? .95 : k == 3 ? 1 : .2; }
}

/* line n since the start (its first half line is 2 n), into the arrays */
static void g_line(const gen_t *g, long n)
{
    static long had = -1;
    static gen_t of;
    static int64_t key0;
    int big = g->lh >= 574, eq = big ? 5 : 6, br = big ? 5 : 6;
    int h[2] = { (int)((2 * n) % g->lh), (int)((2 * n + 1) % g->lh) };
    int vis = big ? 288 : 243, fv = big ? 44 : (g->lh & 1) ? 33 : 34, r = h[0] - fv, rows = (g->lh & 1) ? 2 * vis : vis;
    if (!(g->lh & 1)) r >>= 1;
    if (r < 0 || r >= rows) r = -1;
    /* what the line looks like: the same as the last one, often */
    int64_t key = r >= 0 ? (g->pic == PIC_TEXT ? 100 + r : (int64_t)100 + (r >= rows / 2) + (r >= rows * 3 / 4)) : h[0] < 20 || h[1] < 20 || h[0] > g->lh - 10 || h[1] > g->lh - 10 ? -(int64_t)h[0] * 1000 - h[1] : 99;
    if (g->sys == G_SECAM) key = key * 2 + (n & 1);
    if (had >= 0 && key == key0 && !memcmp(&of, g, sizeof of)) { had = n; return; }
    had = n; of = *g; key0 = key;
    double L = g->line, us = 1e-6, a0 = big ? 10.5 * us : 9.4 * us, aw = big ? 52 * us : 52.6 * us, wh = (g->white > 0 ? g->white : 1) * (big ? 0.7 : 0.714), sy = big ? -0.3 : -0.286;
    static double ga[G_N];
    for (int i = 0; i < G_N; i++) {
        double t = i * G_STEP, ht = fmod(t, L / 2);
        int half = t >= L / 2, q = t >= L ? (int)((2 * n + 2) % g->lh) : h[half], low = 0;
        if (g->vs == VS_STD) {
            if (q < br) low = ht < L / 2 - 4.7 * us;
            else if (q < br + eq || q >= g->lh - eq) low = ht < 2.35 * us;
            else low = !half && t < 4.7 * us;
        } else if (g->vs == VS_LONG) low = q < 8 ? 1 : !half && t < 4.7 * us;
        else low = (q < 6) != (!half && t < 4.7 * us);
        if (t >= L) low = 0;
        g_ly[i] = low ? sy : 0;
        g_lu[i] = g_lv[i] = ga[i] = 0;
        double x = (t - a0) / aw;
        if (r >= 0 && x >= 0 && x < 1) {
            double R, G, B;
            g_rgb(g, x, r, rows, &R, &G, &B, &ga[i]);
            double y = .299 * R + .587 * G + .114 * B;
            g_ly[i] = y * wh;
            g_lu[i] = .493 * (B - y) * wh; g_lv[i] = .877 * (R - y) * wh;
        }
    }
    g_smooth(g_ly, 9);                           /* 0.2 us: a picture of about 5 MHz */
    for (int i = 0; i < G_N; i++) if (ga[i] > 0) g_ly[i] += 0.2 * sin(2 * M_PI * ga[i] * (i * G_STEP - a0));
    g_smooth(g_lu, 24); g_smooth(g_lv, 24);      /* 1.3 MHz */
    if (g->sys == G_SECAM) {                     /* Db or Dr: pre-emphasis, the frequency's integral, the bell's amplitude */
        double *d = (n & 1) ? g_lv : g_lu, f0 = (n & 1) ? 4406250.0 : 4250000.0, dev = (n & 1) ? 280e3 : 230e3;
        double sc = (n & 1) ? -1.902 / .877 / wh : 1.505 / .493 / wh, K = 2 / (2 * M_PI * 85e3) / G_STEP;
        double b0 = (1 + K) / (1 + K / 3), b1 = (1 - K) / (1 + K / 3), a1 = (1 - K / 3) / (1 + K / 3), x1 = 0, y1 = 0, ph = 0;
        for (int i = 0; i < G_N; i++) {
            double v = d[i] * sc, y = b0 * v + b1 * x1 - a1 * y1, t = i * G_STEP;
            x1 = v; y1 = y;
            double df = y * dev, hi = (n & 1) ? 350e3 : 506e3, lo = (n & 1) ? -506e3 : -350e3;
            if (df > hi) df = hi;
            if (df < lo) df = lo;
            double f = f0 + df, F = f / 4286000.0 - 4286000.0 / f;
            ph += 2 * M_PI * f * G_STEP;
            g_lp[i] = ph;
            g_la[i] = r >= 0 && t > 5.6 * us && t < a0 + aw + 0.5 * us ? 0.0805 * sqrt((1 + 256 * F * F) / (1 + 1.5876 * F * F)) : 0;
        }
        return;
    }
    /* the burst: on the picture's lines, and on the blank ones that are no vertical sync */
    double ba = (g->burst > 0 ? g->burst : 1) * (big ? 0.15 : 0.143);
    int bu = r >= 0 || key == 99;
    for (int i = 0; i < G_N; i++) {
        double t = i * G_STEP, a = g->sys == G_NTSC ? 5.3 * us : 5.6 * us, b = g->sys == G_NTSC ? 7.8 * us : 7.85 * us, e = 0.15 * us;
        double w = t < a - e || t > b + e ? 0 : t < a + e ? 0.5 + 0.5 * sin(M_PI / 2 * (t - a) / e) : t > b - e ? 0.5 - 0.5 * sin(M_PI / 2 * (t - b) / e) : 1;
        if (!bu || w <= 0) continue;
        if (g->sys == G_NTSC) g_lu[i] -= ba * w;
        else if (g->sys == G_PAL) { g_lu[i] -= ba * w / sqrt(2); g_lv[i] += ba * w / sqrt(2); }
    }
}

/* the signal at time t, volts: 0 is blanking */
static double g_volt(const gen_t *g, double t)
{
    long n = (long)floor(t / g->line);
    double tau = t - n * g->line, p = tau / G_STEP;
    static long at = -1;
    static const gen_t *who;
    if (n != at || who != g) { g_line(g, n); at = n; who = g; }
    int i = (int)p;
    double f = p - i, y = g_ly[i] + f * (g_ly[i + 1] - g_ly[i]);
    if (g->sys == G_MONO) return y;
    if (g->sys == G_SECAM) return y + g_la[i] * sin(g_lp[i] + f * (g_lp[i + 1] - g_lp[i]));
    double w = 2 * M_PI * fmod(g_fsc(g) * t, 1.0), u = g_lu[i] + f * (g_lu[i + 1] - g_lu[i]), v = g_lv[i] + f * (g_lv[i + 1] - g_lv[i]);
    if (g->sys == G_PAL && (n & 1)) v = -v;
    if (g->hue != 0 && tau > 9e-6) w += g->hue * M_PI / 180;
    return y + u * sin(w) + v * cos(w);
}
