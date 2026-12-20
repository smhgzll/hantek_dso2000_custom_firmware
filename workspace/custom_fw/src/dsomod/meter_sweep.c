/* meter_sweep.c - Utility > Apps > Impedance: the LCR meter's circuit at many
 * frequencies, as a graph (docs/METER.md, "Impedance").
 *
 * Each point is a reading of the LCR meter, with what its calibration knows
 * there (mcalc.c, mc_cal_at). The points come coarse first, every eighth, then
 * the ones between: the whole curve is there after a few seconds and gets
 * finer. What takes time is not the reading, it is phoenix's change of a time
 * base (about a second) and of a V/div: the time base stays while enough
 * periods are on the screen and enough samples in a period, the passes go up
 * and down in turn, and the V/div is the one the measured points beside this
 * one foretell. */
#include "meter_int.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static float g_volt[SW_MAX][2];           /* what each channel had at the points measured, volts at the peak */
static const int RECS[3] = { 1, 2, 8 };   /* records a point, by Speed */
static int g_next, g_stride, g_quiet;
static int g_wild;                        /* points where CH2 had more than the sine */
static int g_down;                        /* this pass goes from the high end to the low one */
static int g_aim = -1;                    /* where the cursor goes when that point is there, -1: the user has moved it */
static int64_t g_t0;

static int64_t now_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}

/* a point's frequency, with as many digits as the points need */
static double f_at(int i)
{
    sweep_view_t *w = &V.sw;
    double f = w->f0 * pow(w->f1 / w->f0, (double)i / (w->n - 1)), gap = f * (pow(w->f1 / w->f0, 1.0 / (w->n - 1)) - 1);
    double d = pow(10, floor(log10(gap / 20)));
    if (d < 0.001) d = 0.001;
    return floor(f / d + 0.5) * d;
}

/* f0 0: the range of the menu */
void sweep_range(double f0, double f1)
{
    V.sw.zoomed = f0 > 0;
    V.sw.f0 = f0 > 0 ? f0 : MT_FROM[S.from];
    V.sw.f1 = f0 > 0 ? f1 : MT_TO[S.to];
}

/* (the cursor may still be on its way to its point) */
static double cursor_f(void) { return V.sw.p[g_aim >= 0 ? g_aim : V.sw.cur].f; }

static double g_stay;                    /* > 0: where the cursor is to be after sweep_again() */
void sweep_again(void)
{
    sweep_view_t *w = &V.sw;
    double at = g_stay > 0 ? g_stay : w->n > 1 ? cursor_f() : 0;
    g_stay = 0;
    w->n = MT_POINTS[S.points];
    for (int i = 0; i < w->n; i++) { w->p[i].f = (float)f_at(i); w->p[i].unc = -1; }
    w->done = w->nres = 0;
    w->state = SW_START;
    w->secs = 0;
    /* the cursor stays at its frequency */
    g_aim = w->n / 2;
    if (at >= w->f0 && at <= w->f1) g_aim = (int)lrint(log(at / w->f0) / log(w->f1 / w->f0) * (w->n - 1));
    w->cur = g_aim;
    g_next = 0; g_stride = 8; g_quiet = g_wild = 0; g_down = 0;
    g_t0 = now_us();
}

/* three times closer or wider; f goes to the place part of the graph, 0 its
 * left edge, 1 its right one, as far as From and To allow */
static void zoom(double f, double part, int in)
{
    sweep_view_t *w = &V.sw;
    double lo = log(MT_FROM[S.from]), hi = log(MT_TO[S.to]), h = log(w->f1 / w->f0) * (in ? 1 / 3.0 : 3);
    if (in && h < 4e-5) { mt_answer(0, "Zoom: this is as close as it goes"); return; }
    if (!in && !w->zoomed) { mt_answer(0, "Zoom: this is the whole range. From and To set it"); return; }
    if (h >= (hi - lo) * 0.999) sweep_range(0, 0);
    else {
        double a = log(f) - part * h;
        if (a + h > hi) a = hi - h;
        if (a < lo) a = lo;
        sweep_range(exp(a), exp(a + h));
    }
    V.hold = 0;
    g_stay = f;
    sweep_again();
    g_restart = 1;
}
void sweep_zoom(int in) { zoom(cursor_f(), 0.5, in); }
/* the mouse: what is under the pointer stays there */
void sweep_zoom_at(double f, int in) { zoom(f, log(f / V.sw.f0) / log(V.sw.f1 / V.sw.f0), in); }

static void moved(void)
{
    g_dirty = g_dirty ? g_dirty : 1;
    mt_soon = 1;
    mt_last_write(1);
}

/* by points; 0: to the next resonance */
void sweep_cursor(int by)
{
    sweep_view_t *w = &V.sw;
    g_aim = -1;
    if (!by) {                                               /* the next resonance */
        int best = -1;
        for (int r = 0; r < w->nres; r++) {
            int k = 0;
            for (int i = 0; i < w->n; i++) if (w->p[i].unc >= 0 && fabs(w->p[i].f - w->res[r].f) < fabs(w->p[k].f - w->res[r].f)) k = i;
            if (best < 0 || (k > w->cur && best <= w->cur)) best = k;
        }
        if (best < 0) { mt_answer(0, w->state == SW_DONE ? "No resonance in this range" : "No resonance so far"); return; }
        w->cur = best;
    } else {
        w->cur += by;
        if (w->cur < 0) w->cur = 0;
        if (w->cur >= w->n) w->cur = w->n - 1;
        /* onto a point that is there */
        for (int d = 0; d < w->n && w->done; d++) {
            int k = w->cur + (by > 0 ? d : -d);
            if (k < 0 || k >= w->n) k = w->cur - (by > 0 ? d : -d);
            if (k >= 0 && k < w->n && w->p[k].unc >= 0) { w->cur = k; break; }
        }
    }
    moved();
}

/* to the measured point next to f */
void sweep_at(double f)
{
    sweep_view_t *w = &V.sw;
    int k = -1;
    for (int i = 0; i < w->n; i++)
        if (w->p[i].unc >= 0 && (k < 0 || fabs(log(w->p[i].f / f)) < fabs(log(w->p[k].f / f)))) k = i;
    if (k < 0) return;
    g_aim = -1;
    if (k != w->cur) { w->cur = k; moved(); }
}

/* is there a part of the curve that the leads may have made? */
static int leads(void)
{
    int n = 0;
    for (int i = 0; i < V.sw.n; i++) n += V.sw.p[i].unc >= MT_HINT && V.sw.p[i].own < MT_HINT;
    return n > 0;
}

static void status(void)
{
    sweep_view_t *w = &V.sw;
    char a[24], b[24];
    if (g_wild * 3 > w->done) { mt_say(2, "CH2 has more than the generator's sine: another signal, or a diode or the like"); return; }
    if (w->state == SW_DONE) {
        if (!C.match) mt_say(2, CAL[0].match || CAL[1].match ? "Not calibrated with Probes %dX: Calibrate on page 4" : "Not calibrated (Probes %dX): Calibrate on page 4", V.probe[1]);
        else if (leads()) mt_say(2, "The faint part has the leads in it: Calibrate > Open and Short take them out");
        else if (!C.ok_o[S.place][S.ri] || !C.ok_s[S.place][S.ri]) mt_say(0, "Done. Calibrate > Open and Short take the leads out of the curve");
        else mt_say(1, "Done in %.0f s. V0 moves the cursor, its push goes to a resonance", w->secs);
        return;
    }
    mt_hz(w->f0, a, sizeof a); mt_hz(w->f1, b, sizeof b);
    mt_say(0, "Measuring %.20s to %.20s: %d of %d", a, b, w->done, w->n);
}

/* Between two points measured: between their volts. Beyond them: on as it
 * went from the second nearest to the nearest. 0: not known yet */
static double foresee(int i, int c)
{
    const sweep_view_t *w = &V.sw;
    int a = -1, b = -1;
    for (int d = 1; d < w->n && b < 0; d++) for (int s = -1; s <= 1; s += 2) {
        int k = i + s * d;
        if (k < 0 || k >= w->n || w->p[k].unc < 0 || !(g_volt[k][c] > 0)) continue;
        if (a < 0) a = k; else if (b < 0) b = k;
    }
    if (a < 0) return 0;
    double va = g_volt[a][c], vb = b < 0 ? va : g_volt[b][c];
    if (b < 0) return va;
    double v = va * pow(va / vb, (double)(i - a) / (a - b));
    return v > 10 * va ? 10 * va : v < va / 10 ? va / 10 : v;
}

/* The time base in use while it fits; else one that the points to come can
 * use as well */
static double time_base(double f)
{
    double slow = mt_tb(f);
    if (mt_tb_fits(g_is.tb, f)) return g_is.tb;
    if (!g_down || slow <= 500e-9) return slow;
    static const double M[3] = { 2, 2.5, 2 };                /* 1-2-5 */
    /* (not slower than 5 ms/div: a record has to come soon) */
    for (int k = (int)lrint(fmod(log10(slow) + 30, 1) * 10) / 3; mt_tb_fits(slow * M[k % 3], f) && slow * M[k % 3] < 6e-3; k++) slow *= M[k % 3];
    return slow;
}

/* one point of the sweep */
void sweep_read(void)
{
    sweep_view_t *w = &V.sw;
    if (w->state == SW_DONE) {
        if (S.repeat) {                                      /* again over the old ones, all in a row */
            g_next = 0; g_stride = 0; g_down = !g_down;
            w->state = SW_RUN;
            g_dirty = 2;
            g_t0 = now_us();
        } else { status(); mt_frame(100); return; }
    }
    /* (the number of points is a multiple of 8 and one: turned round, a pass has the same points) */
    int k = g_next;
    if (g_stride) while (k < w->n && w->p[g_down ? w->n - 1 - k : k].unc >= 0) k += g_stride;
    if (k >= w->n) {
        if (g_stride > 1) { g_stride /= 2; g_next = 0; g_down = !g_down; return; }
        w->secs = (now_us() - g_t0) / 1e6;
        w->state = SW_DONE;
        w->nres = mc_resonances(w->p, w->n, w->res, 3);
        status();
        g_dirty = 2;                                         /* (the pill at the top too) */
        mt_last_write(1);
        return;
    }
    int i = g_down ? w->n - 1 - k : k, side = i + 1 < w->n ? i + 1 : i - 1;
    double f = w->p[i].f, gap = fabs(w->p[side].f - f);
    mc_cal_at(&C, f);
    mt_want_as_is();
    g_want.tb = time_base(f);
    g_want.f = f;
    g_want.vpp = MT_LEVEL[S.level];
    g_want.off = 0;
    g_want.dc_gen = 0;
    g_want.gen = 1;
    g_want.lvl[0] = g_want.lvl[1] = 0;
    g_want.ac = 1;
    for (int c = 0; c < 2; c++) {
        double v = foresee(i, c);
        if (v > 0) g_want.s[c] = mt_step(v, c);
    }
    /* What is as narrow as the points are close needs that long to settle:
     * a crystal rings. (60 ms is what every change gets, meter.c) */
    g_want.settle = gap > 0 ? (int)fmin(0.8e6 / gap, 2e6) : 0;
    ratio_t q;
    int st = mt_ratio(MC_FX, RECS[S.speed], 1, 0, &q);
    if (mt_gone() || V.hold) return;
    if (st == LS_START) {
        if (++g_quiet >= 3) { mt_say(3, "No samples from the scope"); mt_say_again(); g_quiet = 0; }
        return;
    }
    g_quiet = 0;
    g_dirty = g_dirty ? g_dirty : 1;
    if (st == LS_NOSIGNAL || st == LS_OVER) {
        w->state = st == LS_OVER ? SW_OVER : SW_NOSIGNAL;
        if (st == LS_OVER) mt_say(2, "Too much signal on a channel: lower Level");
        else mt_say(2, "No signal on CH1: Gen Out goes to CH1 and to the resistor");
        g_t0 = now_us();
        mt_frame(300);
        return;
    }
    cpx z = mc_z(&C, q.r, S.place, S.ri, MC_FX, V.probe[1], 0);
    double own, u = mc_unc(&C, q.r, q.noise, S.place, S.ri, MC_FX, g_is.s[0], g_is.s[1], V.probe[1], &own);
    mc_pt_t *p = &w->p[i];
    if (p->unc < 0) { w->done++; g_wild += q.wild > MT_WILD; }
    g_volt[i][0] = (float)(creal(q.a1) * MC_VD[g_is.s[0]] / MC_CODES * V.probe[0]);
    g_volt[i][1] = (float)(creal(q.a2) * MC_VD[g_is.s[1]] / MC_CODES * V.probe[1]);
    p->re = (float)creal(z); p->im = (float)cimag(z); p->unc = (float)u; p->own = (float)own;
    if (w->state != SW_RUN) g_dirty = 2;
    w->state = SW_RUN;
    g_next = k + (g_stride ? g_stride : 1);
    if (w->p[w->cur].unc < 0 || (g_aim >= 0 && abs(i - g_aim) < abs(w->cur - g_aim))) w->cur = i;
    if (w->done > 4) w->nres = mc_resonances(w->p, w->n, w->res, 3);
    status();
    mt_last_write(0);
}

int sweep_csv(void)
{
    FILE *f = fopen(V.file, "w");
    if (!f) return 1;
    fputs("frequency (Hz),|Z| (ohm),phase (deg),R (ohm),X (ohm),C series (F),L series (H),estimated error of |Z| (%),error of |Z| with the leads in it (%)\r\n", f);
    for (int i = 0; i < V.sw.n; i++) {
        const mc_pt_t *p = &V.sw.p[i];
        if (p->unc < 0) continue;
        double w = 2 * M_PI * p->f;
        fprintf(f, "%.9g,%.6g,%.3f,%.6g,%.6g,", p->f, hypot(p->re, p->im), atan2(p->im, p->re) * 180 / M_PI, p->re, p->im);
        if (p->im < 0) fprintf(f, "%.6g,,", -1 / (w * p->im)); else fprintf(f, ",%.6g,", p->im / w);
        fprintf(f, "%.2f,%.2f\r\n", p->unc * 100, p->own * 100);
    }
    int bad = fflush(f) || fsync(fileno(f));
    return fclose(f) || bad;
}

void sweep_last(FILE *f)
{
    static const char *const ST[] = { "start", "running", "done", "no signal", "overload" };
    const sweep_view_t *w = &V.sw;
    const mc_pt_t *p = &w->p[w->cur];
    fprintf(f, "STATE=%s\nFROM=%g\nTO=%g\nPOINTS=%d\nDONE=%d\nSECONDS=%.1f\nRESISTOR=%g\n", ST[w->state], w->f0, w->f1, w->n, w->done, w->secs, C.r[S.ri]);
    if (p->unc >= 0) fprintf(f, "CURSOR_HZ=%.9g\nCURSOR_Z=%.6g\nCURSOR_DEG=%.3f\nCURSOR_R=%.6g\nCURSOR_X=%.6g\n", p->f, hypot(p->re, p->im), atan2(p->im, p->re) * 180 / M_PI, p->re, p->im);
    for (int i = 0; i < w->nres; i++) fprintf(f, "RES%d=%s,%.6g,%.5g,%.4g\n", i + 1, w->res[i].par ? "parallel" : "series", w->res[i].f, w->res[i].z, w->res[i].q);
}
