/* tvgen.h - a made-up PAL B/G station for the TV's tests, the same picture as
 * the emulator's "pal" station (emu/suniv/qemu/hw/misc/hantek-dso-fpga.c):
 * 75 % colour bars in the upper half, six grey steps and gratings of 1 to 4 MHz
 * below them, and a white square that crosses the lowest part every 4 s. The
 * sound: 1 kHz, 30 kHz deviation, 5.5 MHz above the picture's carrier. */
#pragma once
#include <math.h>

#define G_LINE 64e-6
#define G_FSC  4433618.75

/* the video signal in volts: -0.3 sync, 0 blanking, 0.7 white; without what lies high in its band: the colour
 * (u sin + v cos of the subcarrier at t) and the gratings (ga sin gph), which a station sends in one side band */
static double g_video(double t, double *u, double *v, double *ga, double *gph)
{
    *u = *v = *ga = *gph = 0;
    double nl = floor(t / G_LINE), tau = t - nl * G_LINE;
    long n = (long)nl;
    int line = (int)(n % 625) + 1;               /* 1 .. 625 */
    double h = G_LINE / 2, eq = 2.35e-6, br = 27.3e-6, hs = 4.7e-6;
    /* the vertical sync: five equalising pulses, five broad ones, five equalising ones, half a line apart */
    double hl = (line - 1) * 2 + (tau >= h);    /* half lines since line 1 */
    double ht = tau >= h ? tau - h : tau;       /* into the half line */
    int k1 = (int)hl;                            /* field 1: 623.5 .. 625.5 eq, 1 .. 3 broad, 3.5 .. 5.5 eq */
    int f1pre = k1 >= 1245 && k1 <= 1249, f1br = k1 >= 0 && k1 <= 4, f1post = k1 >= 5 && k1 <= 9;
    int f2pre = k1 >= 620 && k1 <= 624, f2br = k1 >= 625 && k1 <= 629, f2post = k1 >= 630 && k1 <= 634;
    if (f1pre || f1post || f2pre || f2post) return ht < eq ? -0.3 : 0;  /* (u, v, ga are 0) */
    if (f1br || f2br) return ht < br ? -0.3 : 0;
    if (tau < hs) return -0.3;
    double chroma_u = 0, chroma_v = 0, y = 0;
    int sw = (n & 1) ? -1 : 1;                   /* PAL: V turned round on every other line */
    int vb = (line >= 311 && line <= 318) || line >= 623 || line <= 6;
    if (tau >= 5.6e-6 && tau < 7.85e-6 && !vb) { chroma_u = -0.15 / sqrt(2); chroma_v = 0.15 / sqrt(2); }
    int act = (line >= 23 && line <= 310) || (line >= 336 && line <= 623);
    if (act && tau >= 10.5e-6 && tau < 62.5e-6) {
        int row = line <= 310 ? 2 * (line - 23) : 2 * (line - 336) + 1;
        double x = (tau - 10.5e-6) / 52e-6, r = 0, g = 0, b = 0;
        if (row < 288) {
            static const double BAR[8][3] = { {.75,.75,.75}, {.75,.75,0}, {0,.75,.75}, {0,.75,0}, {.75,0,.75}, {.75,0,0}, {0,0,.75}, {0,0,0} };
            int k = (int)(x * 8);
            r = BAR[k][0]; g = BAR[k][1]; b = BAR[k][2];
        } else if (row < 384) {
            if (x < 0.5) { int k = (int)(x * 12); r = g = b = k / 5.0 > 1 ? 1 : k / 5.0; }
            else {
                static const double F[4] = { 1e6, 2e6, 3e6, 4e6 };
                int k = (int)((x - 0.5) * 8);
                r = g = b = 0.5;
                *ga = 0.4 * 0.7; *gph = 2 * M_PI * F[k] * (tau - 10.5e-6);
            }
        } else {
            double frame = floor(n / 625.0), pos = fmod(frame / 100.0, 1.0);    /* 4 s across */
            int in = x >= pos && x < pos + 0.09 && row >= 440 && row < 520;
            r = g = b = in ? 1 : 0.1;
        }
        y = 0.299 * r + 0.587 * g + 0.114 * b;
        chroma_u = 0.493 * (b - y) * 0.7;
        chroma_v = 0.877 * (r - y) * 0.7;
        y *= 0.7;
    }
    *u = chroma_u; *v = sw * chroma_v;
    return y;
}

/* all of it, as a set without a modulator would see it */
__attribute__((unused)) static double g_cvbs(double t)
{
    double u, v, ga, gph, y = g_video(t, &u, &v, &ga, &gph), w = 2 * M_PI * fmod(G_FSC * t, 1.0);
    return y + u * sin(w) + v * cos(w) + ga * sin(gph);
}

/* the station at time t, with its picture carrier at fv: amplitude 1 at the sync tip, and the sound carrier snd
 * (0.2 is 14 dB under it). Negative modulation: 0.125 is white. What is high in the picture's band (colour,
 * gratings) goes in the upper side band only, at twice the strength, as a station's filter leaves it: then an
 * envelope sees as much of it as of the rest */
static double g_rf(double t, double fv, double snd)
{
    double u, v, ga, gph, y = g_video(t, &u, &v, &ga, &gph), env = 1 - 0.875 * (y + 0.3);
    double ph = 2 * M_PI * fmod(fv * t, 1.0), pc = 2 * M_PI * fmod((fv + G_FSC) * t, 1.0);
    double fm = 2 * M_PI * fmod((fv + 5.5e6) * t, 1.0) - 30e3 / 1e3 * cos(2 * M_PI * 1e3 * t);
    double r = env * cos(ph) - 0.875 * (u * sin(pc) + v * cos(pc));
    if (ga != 0) r -= 0.875 * ga * sin(ph + gph);
    return r + snd * cos(fm);
}
