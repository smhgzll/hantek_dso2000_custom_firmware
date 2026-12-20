/* meter_part.c - Utility > Apps > Part Tester: what is it, and is it good
 * (docs/METER.md, "Part Tester").
 *
 * The LCR meter's circuit with a slow sine of up to 7 Vpp: the current
 * through the part against its voltage is on the screen all the time. A bent
 * curve is a diode, an LED, a zener, or two of them; its volts are then read
 * with a closer V/div, one way at a time. A straight one, or an ellipse, is a
 * resistor, a capacitor or a coil, which the LCR meter's readings at one to
 * three frequencies name. Transistors have three leads and the circuit has two:
 * the pairs are measured one after the other, and then the gain with 100 kohm
 * from collector to base, or a MOSFET's threshold with its gate on its drain.
 *
 * The arithmetic is in mpart.c.
 */
#include "meter_int.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define HZ      100.0
#define TB_IV   5e-3                      /* 7.7 periods */
#define R_BASE  100e3                     /* between collector and base */

static pt_look_t g_was;                   /* the curve of the last round, and of the part that was named */
static pt_look_t g_of;
static cpx g_far;                         /* V2/V1 at 100 kHz with nothing (or very little) there */
static int g_seen, g_far_on, g_take, g_none;
static pt_net_t g_net;
static double g_h1;
static double g_pp, g_vp;                 /* LS_NOSIGNAL: what CH1 has (mt_no_signal) */
static int g_step2 = 8;                   /* CH2's V/div step of the last curve */

void part_again(void)
{
    part_view_t *p = &V.pt;
    int three = p->three;
    memset(p, 0, sizeof *p);
    p->three = three;
    g_seen = g_far_on = g_take = g_none = 0;
    g_h1 = 0;
    memset(&g_net, 0, sizeof g_net);
}

/* the curve with the generator at vpp around off volts. LS_OK, LS_NOSIGNAL,
 * LS_OVER; LS_START: interrupted or no record */
static int take(double vpp, double off, int recs, pt_curve_t *o)
{
    static pt_acc_t a;
    mt_want_as_is();
    if (g_is.f != HZ) { g_want.s[0] = mt_step(vpp / 2 + fabs(off), 0); g_want.s[1] = g_step2; }      /* back from the readings */
    g_want.tb = TB_IV;
    g_want.f = HZ;
    g_want.dc_gen = 0;
    g_want.gen = 1;
    g_want.lvl[0] = g_want.lvl[1] = 0;
    g_want.ac = 0;
    /* the generator gives +-3.5 V with its offset: a smaller offset before a larger amplitude */
    if (fabs(off) < fabs(g_is.off) && vpp > g_is.vpp && g_is.gen && fabs(g_is.off) < 4) { g_want.off = off; mt_apply(); }
    g_want.vpp = vpp;
    g_want.off = off;
    mt_apply();
    memset(&a, 0, sizeof a);
    for (int k = 0, tries = 0; k < recs; ) {
        int n, moved = 0, over = 0, pk1 = 0;
        if (!mt_frame(3000)) return LS_START;
        double fs = mt_frame_rate(&n);
        if (fs <= 0) return LS_START;
        for (int c = 0; c < 2; c++) {
            mc_volt_t m;
            mc_volt(g_fr.x[c], n, &m);
            int pk = abs(m.lo) > abs(m.hi) ? abs(m.lo) : abs(m.hi), b = mt_fit(pk, g_is.s[c], MC_MS - 1);
            if (b != g_is.s[c]) { g_want.s[c] = b; moved = 1; }
            if (pk >= 126) over = 1;
            if (!c) pk1 = m.hi - m.lo;
        }
        if (moved && ++tries <= 12) { mt_apply(); memset(&a, 0, sizeof a); k = 0; continue; }
        if (over) return LS_OVER;
        g_step2 = g_is.s[1];
        g_pp = pk1; g_vp = pk1 / MC_CODES * MC_VD[g_is.s[0]] * V.probe[0];
        if (pk1 < 8 || pk1 / MC_CODES * MC_VD[g_is.s[0]] * V.probe[0] < 0.1 * vpp) return LS_NOSIGNAL;
        int s1 = g_is.s[0], s2 = g_is.s[1];
        /* both channels with one ruler: CH1's, and how CH2 differs from it at 100 Hz */
        double all = CV(0).gok[0] ? CV(0).gain[0][s1] * cabs(C.m[0][s1][0]) : 1;
        double kv[2] = { MC_VD[s1] / MC_CODES * V.probe[0], MC_VD[s2] / MC_CODES * V.probe[1] };
        double z[2] = { C.zok[0] ? C.zero[0][s1] : 0, C.zok[1] ? C.zero[1][s2] : 0 };
        if (C.match && C.mok[0][s1] && C.mok[1][s2]) { kv[0] *= all / cabs(C.m[0][s1][0]); kv[1] *= all / cabs(C.m[1][s2][0]); }
        if (pt_fold(&a, g_fr.x[0], g_fr.x[1], n, 2 * M_PI * HZ / fs, kv, z)) { if (++tries > 12) return LS_NOSIGNAL; continue; }
        k++;
    }
    pt_curve(&a, C.r[S.ri], V.probe[1] >= 10 ? 1e7 : 1e6, o);
    return o->wild > MT_WILD * o->v1 ? LS_WIRING : LS_OK;
}

/* an unusable reading: what to say. 1: there is none */
static int bad(int st)
{
    static int quiet;
    part_view_t *p = &V.pt;
    if (mt_gone() || V.hold) return 1;
    if (st == LS_START) {
        if (++quiet >= 2) { mt_say(3, "No samples from the scope"); mt_say_again(); quiet = 0; }
        return 1;
    }
    quiet = 0;
    g_dirty = g_dirty ? g_dirty : 1;
    if (st == LS_OK) return 0;
    int now = st == LS_OVER ? PS_OVER : st == LS_WIRING ? PS_WIRING : PS_NOSIGNAL;
    if (p->known || p->state != now) g_dirty = 2;
    p->state = now;
    p->known = 0; p->c.n = 0; g_seen = g_far_on = 0;
    if (st == LS_OVER) mt_say(2, "Too much signal on a channel: Probes do not fit, or another signal");
    else if (st == LS_WIRING) mt_say(2, "CH2 gets another signal. It goes between the resistor and the part");
    else mt_no_signal(g_pp, g_vp, g_is.vpp);
    mt_last_write(0);
    return 1;
}

/* the same part as before? */
static int same(const pt_look_t *a, const pt_look_t *b)
{
    if (a->linear != b->linear) return 0;
    if (a->linear) {
        double r = C.r[S.ri] * 30;
        if (a->z > r && b->z > r) return 1;
        cpx d = a->z * cexp(a->deg * M_PI / 180 * I) - b->z * cexp(b->deg * M_PI / 180 * I);
        return a->z < 1e11 && b->z < 1e11 && cabs(d) < 0.12 * fmax(a->z, b->z) + 5 * (a->dz + b->dz) + 5e-5 * C.r[S.ri];
    }
    for (int d = 0; d < 2; d++) if (a->on[d] != b->on[d] || (a->on[d] && fabs(a->imax[d] - b->imax[d]) > 0.15 * fmax(a->imax[d], b->imax[d]))) return 0;
    return 1;
}

static void work(const char *what)
{
    V.pt.state = PS_WORK;
    mt_say(0, "%s\xe2\x80\xa6", what);
    g_dirty = 2;
}

/* a bent curve: its volts, one way at a time */
static int name_diode(const pt_look_t *l)
{
    double v[2] = { 0, 0 }, i[2] = { 0, 0 }, v01[2] = { 0, 0 }, half = MT_DRIVE[S.drive] * 0.97 / 2;
    work("A diode: reading its volts");
    for (int d = 0; d < 2; d++) {
        pt_curve_t c;
        if (!l->on[d]) continue;
        int st = take(half, d ? -half / 2 : half / 2, 2 * MT_RECS[S.speed], &c);
        if (st != LS_OK) return st;
        v[d] = pt_drop(&c, d, 0, &i[d]);
        if (i[d] > 2e-4) v01[d] = pt_drop(&c, d, 1e-4, NULL);
    }
    pt_diode(v, i, v01, &V.pt.two);
    return LS_OK;
}

/* the generator at the frequency fi of the calibration, the V/div for a part
 * of z ohms there. The amplitude stays, and the coupling where it can: each
 * change costs time */
static void rlc_setup(int fi, cpx z)
{
    double R = C.r[S.ri], v = MT_DRIVE[S.drive] / 2;
    mt_want_as_is();
    g_want.f = MC_F[fi];
    if (!mt_tb_fits(g_want.tb, g_want.f)) g_want.tb = mt_tb(g_want.f);
    g_want.off = 0;
    g_want.vpp = 2 * v;
    g_want.dc_gen = 0; g_want.gen = 1;
    g_want.s[0] = mt_step(v, 0);
    g_want.s[1] = mt_step(v * cabs(z / (z + R)), 1);
    /* the generator's small offset is all across a capacitor, however large
     * that is; and 100 Hz is calibrated with AC */
    g_want.ac = !fi || (cabs(z) < R && cimag(z) < -0.3 * fabs(creal(z)));
}

/* a straight one: the LCR meter's readings, as many as it needs */
typedef struct { mc_part_t q[MC_NF]; double u[MC_NF], lim[MC_NF]; uint8_t st[MC_NF]; } rlc_t;

/* the reading at fi, for a part of about at ohms there. LS_* */
static int rlc_read(rlc_t *a, int fi, cpx at, cpx *z)
{
    ratio_t r;
    double R = C.r[S.ri], loss;
    rlc_setup(fi, at);
    int e = mt_ratio(fi, S.speed ? 2 * S.speed : 1, 1, 0, &r);
    if (e != LS_OK) return e;
    *z = mc_z(&C, r.r, MC_GND, S.ri, fi, V.probe[1], 0);
    double u = mc_unc(&C, r.r, r.noise, MC_GND, S.ri, fi, g_is.s[0], g_is.s[1], V.probe[1], &loss), az = cabs(*z);
    int below = mc_impossible(*z, u);
    a->st[fi] = az > 20 * R && (below || u > 0.5) ? PR_OPEN : az < R / 20 && (below || u > 0.8) ? PR_SHORT : below ? PR_USELESS : PR_OK;
    if (a->st[fi] != PR_OK) return e;
    mc_part(*z, MC_F[fi], MF_AUTO, MM_AUTO, 0, &a->q[fi]);
    a->u[fi] = mc_shown_unc(&a->q[fi], u);
    a->lim[fi] = loss * az;
    return e;
}

static int name_rlc(const pt_look_t *l)
{
    static const int TOP = 4;                                /* 100 kHz: where data sheets have an electrolytic's ESR */
    static rlc_t a;
    part_view_t *p = &V.pt;
    cpx z = l->z > 1e11 ? 1e9 : l->z * cexp(l->deg * M_PI / 180 * I);
    int none = 0, small = 0, best = -1, b, e;
    work("R, C or L: reading it");
    memset(&p->two, 0, sizeof p->two);
    memset(&a, 0, sizeof a);
    for (int fi, was = 0; (fi = pt_next(l, C.r[S.ri], a.q, a.u, a.st, best)) >= 0; was = fi) {
        /* from the last reading: a C or a coil goes with the frequency */
        double k = MC_F[fi] / MC_F[was];
        if ((e = rlc_read(&a, fi, creal(z) + (cimag(z) < 0 ? cimag(z) / k : cimag(z) * k) * I, &z)) != LS_OK) return e;
        none += a.st[fi] == PR_OPEN;
        small += a.st[fi] == PR_SHORT;
        if (a.st[fi] == PR_OK) best = mc_best_f(&C, &a.q[fi], MC_GND, S.ri, fi, MT_DRIVE[S.drive] / 2, V.probe[1]);
    }
    uint8_t ok[MC_NF];
    for (int f = 0; f < MC_NF; f++) ok[f] = a.st[f] == PR_OK;
    b = pt_rlc(a.q, a.u, ok);
    if (b < 0 || a.u[b] > 0.6) {
        p->two.kind = small > none ? PK_SHORT : PK_NOTHING;
        p->two.what = small > none ? "Short circuit" : "Nothing connected";
        if (!small) p->two.note = "Or less than a few picofarads, or far more ohms than this can see";
        return LS_OK;
    }
    const mc_part_t *q = &a.q[b];
    p->rlc = *q; p->f = MC_F[b]; p->unc = a.u[b];
    p->two.kind = q->fn == MF_C ? PK_C : q->fn == MF_L ? PK_L : q->az < 0.3 ? PK_SHORT : PK_R;
    p->two.what = p->two.kind == PK_C ? "Capacitor" : p->two.kind == PK_L ? "Coil" : p->two.kind == PK_SHORT ? "Short circuit" : "Resistor";
    /* whether a large capacitor is still good its ESR says, and that is
     * drowned by the capacitor itself where its farads are read */
    if (p->two.kind == PK_C && a.st[TOP] == PR_NONE && 1 / (2 * M_PI * MC_F[TOP] * q->c) < C.r[S.ri] / 100) {
        if ((e = rlc_read(&a, TOP, 0.2, &z)) != LS_OK) return e;
    }
    if (p->two.kind == PK_C && b < TOP && a.st[TOP] == PR_OK) b = TOP;
    p->loss = a.q[b].rs; p->loss_f = MC_F[b]; p->loss_lim = a.lim[b];
    return LS_OK;
}

/* a resistor, capacitor or coil that 1 kohm is too far from: the resistor that reads it closely, or -1 */
static int closer(const part_view_t *p)
{
    int f = 0;
    if (p->two.kind != PK_R && p->two.kind != PK_C && p->two.kind != PK_L) return -1;
    if (p->unc < 0.1) return -1;
    while (f < MC_NF - 1 && MC_F[f] < p->f) f++;
    int b = mc_best_r(&C, &p->rlc, MC_GND, S.ri, f, MT_DRIVE[S.drive] / 2, V.probe[1]);
    return b != S.ri ? b : -1;
}

static void hints(void)
{
    const part_view_t *p = &V.pt;
    char t[24];
    int b;
    if (S.ri != 1) mt_say(2, "Resistor: the part tester is made for %s", (mt_ohm(MC_R0[1], t, sizeof t), t));
    else if (!C.match) mt_say(2, "Not calibrated with Probes %dX: Calibrate on page 2", V.probe[1]);
    else if (p->two.kind == PK_NOTHING) mt_say(0, "Put a part between the two leads. Put capacitors in empty");
    else if (p->two.kind >= PK_DIODE && !C.zok[1]) mt_say(0, "Calibrate > Zero takes the last 20 mV or so out of the volts");
    else if (p->two.kind >= PK_DIODE) mt_say(1, "Turned round it reads the same with its sides changed");
    else if ((b = closer(p)) >= 0) mt_say(1, "For a closer reading: LCR Meter on page 2, with the %s resistor", (mt_ohm(MC_R0[b], t, sizeof t), t));
    else mt_say(1, "More about it: LCR Meter and Impedance on page 2");
}

static void part_two(void)
{
    part_view_t *p = &V.pt;
    static pt_curve_t c;
    pt_look_t l;
    if (g_far_on) {                                          /* nothing there: a small capacitor shows at 100 kHz only */
        ratio_t r;
        int s = g_is.s[1];
        rlc_setup(4, 1e9);
        if (g_far != 0) g_want.s[1] = s;
        int st = mt_ratio(4, 1, 1, 0, &r);
        if (bad(st)) return;
        p->state = PS_LIVE;
        if (g_far == 0) g_far = r.r;
        if (cabs(r.r - g_far) < 0.015 * cabs(g_far) + 0.002) { hints(); mt_last_write(0); return; }
        g_far_on = 0; g_seen = 0;
        p->known = 0;
        g_dirty = 2;
        mt_say(0, "Something changed: looking\xe2\x80\xa6");
        mt_last_write(1);
        return;
    }
    if (bad(take(MT_DRIVE[S.drive], 0, p->known ? 1 : 2, &c))) return;
    pt_look(&c, &l);
    p->c = c; p->look = l;
    if (p->known && same(&l, &g_of)) { p->state = PS_LIVE; hints(); mt_last_write(0); return; }
    /* twice the same: the leads are on it */
    int calm = g_seen && same(&l, &g_was);
    g_was = l; g_seen = 1;
    if (p->known) { p->known = 0; g_dirty = 2; mt_last_write(1); }
    p->state = PS_LIVE;
    mt_say(0, "Looking\xe2\x80\xa6");
    if (!calm) return;
    int st = l.linear ? name_rlc(&l) : name_diode(&l);
    if (bad(st)) return;
    g_of = l;
    g_seen = 0;
    p->known = 1;
    p->state = PS_LIVE;
    g_far = 0;
    g_far_on = l.linear && l.z > 30 * C.r[S.ri];
    g_dirty = 2;
    hints();
    mt_last_write(1);
}

/* ======================================================== transistors */
static void step_to(int s) { V.pt.step = s; g_take = g_none = 0; g_dirty = 2; }

static void transistor_done(void)
{
    const pt_three_t *t = &V.pt.tr;
    step_to(TR_DONE);
    if (t->kind == P3_CHARGED) mt_say(2, "Touch all three pins together with a finger, then start again");
    else if (t->kind == P3_NOTHING) mt_say(2, "No current anywhere: not connected, or broken");
    else mt_say(1, "V0 push: the next transistor");
    mt_last_write(1);
}

static void part_three(void)
{
    part_view_t *p = &V.pt;
    static const int A[3] = { 0, 0, 1 }, B[3] = { 1, 2, 2 };
    static pt_curve_t c;
    double v = MT_DRIVE[S.drive];
    if (p->step == TR_DONE) { mt_frame(100); return; }
    int gain = p->step == TR_GAIN || p->step == TR_GAIN2, now = g_take, pnp = p->tr.kind == P3_PNP;
    int st = gain ? take(v * 0.97 / 2, (pnp ? -1 : 1) * v * 0.97 / 4, now ? 4 : 1, &c) : take(v, 0, now ? 3 : 1, &c);
    if (bad(st)) { if (st != LS_START) g_take = 0; return; }
    p->c = c;
    pt_look(&c, &p->look);
    p->state = PS_LIVE;
    if (!now) {
        if (S.ri != 1) hints();
        else if (p->look.linear) mt_say(0, p->look.z < 20 * C.r[S.ri] ? "It conducts both ways, like a resistor" : "No current now");
        else mt_say(0, p->look.on[0] && p->look.on[1] ? "It conducts both ways, like two diodes" : p->look.on[0] ? "It conducts with the lead above ground" : "It conducts with the lead below ground");
        mt_last_write(0);
        return;
    }
    g_take = 0;
    if (p->step <= TR_23) {
        pt_net_put(&g_net, A[p->step], B[p->step], &c, C.match ? 1e5 : 1.5e4);
        if (p->step < TR_23) { step_to(p->step + 1); return; }
        pt_three(&g_net, &p->tr);
        int k = p->tr.kind;
        if (k == P3_NPN || k == P3_PNP) step_to(TR_GAIN);
        else if (k == P3_MOS) step_to(TR_GATE);
        else transistor_done();
        return;
    }
    if (gain) {
        double ic, h = pt_hfe(&c, pnp, p->tr.v[0], R_BASE, &ic);
        if (h <= 0 && !g_none) { g_none = 1; mt_answer(2, "No current: is the 100 k\xce\xa9 in? V0 push again goes on without it"); return; }
        if (h <= 0) { p->guess = 1; transistor_done(); return; }
        if (p->step == TR_GAIN) {
            p->hfe = h; p->ic = ic;
            if (h >= (p->tr.damper ? 8 : 50)) { transistor_done(); return; }
            /* too little: the other way round. The junctions' drops only made a guess */
            g_h1 = h;
            if (p->tr.damper) pt_other(&p->tr); else { int e = p->tr.e; p->tr.e = p->tr.c; p->tr.c = e; }
            step_to(TR_GAIN2);
            return;
        }
        if (h >= g_h1) { p->hfe = h; p->ic = ic; }
        else if (p->tr.damper) pt_other(&p->tr);
        else { int e = p->tr.e; p->tr.e = p->tr.c; p->tr.c = e; }
        if (p->hfe < 2 && !p->tr.damper) { p->tr.kind = P3_DUAL; p->hfe = 0; }
        transistor_done();
        return;
    }
    /* a MOSFET: gate and drain on one side, the source on the other. First as
     * an N channel; a P channel has its source where that one has its drain */
    p->vth = p->look.imax[0] > 3e-4 ? pt_drop(&c, 0, 2.5e-4, NULL) : 0;
    if (p->step == TR_GATE && !(p->vth > 0)) { step_to(TR_GATE2); return; }
    if (p->step == TR_GATE2) { p->guess = !(p->vth > 0); if (p->vth > 0) { int s = p->tr.c; p->tr.c = p->tr.e; p->tr.e = s; p->vth = -p->vth; } }
    transistor_done();
}

void part_read(void) { if (V.pt.three) part_three(); else part_two(); }

int part_key(int code)
{
    part_view_t *p = &V.pt;
    if (!p->three) return 0;
    if (code == 33) { if (p->step == TR_DONE) part_again(); else g_take = 1; return 1; }
    if (code == 1 && p->step != TR_12) { part_again(); g_restart = 1; mt_answer(0, "From the start"); return 1; }
    return 0;
}

/* ============================================================ results */
static const char *const KIND[PK_N] = { "nothing", "short", "resistor", "capacitor", "coil", "diode", "LED", "zener", "two diodes", "two-way" };
static const char *const KIND3[P3_N] = { "nothing", "NPN", "PNP", "MOSFET", "N-JFET", "P-JFET", "two diodes", "diodes in a row", "diode", "potentiometer", "short", "charged MOSFET", "other" };

static void report(FILE *f, const char *sep, const char *eol)
{
    const part_view_t *p = &V.pt;
    const pt_two_t *t = &p->two;
#define L(name, fmt, ...) fprintf(f, "%s%s" fmt "%s", name, sep, __VA_ARGS__, eol)
    if (p->three) {
        L("STEP", "%d", p->step);
        if (p->step != TR_DONE) return;
        const pt_three_t *q = &p->tr;
        int mos = q->kind == P3_MOS, jf = q->kind == P3_JFET_N || q->kind == P3_JFET_P;
        L("KIND", "%s", mos && p->vth > 0 ? "N-MOSFET" : mos && p->vth < 0 ? "P-MOSFET" : KIND3[q->kind]);
        if (q->b >= 0) L(mos || jf ? "GATE" : q->kind == P3_POT ? "WIPER" : "BASE", "%d", q->b + 1);
        if (q->c >= 0) L(mos ? "DRAIN" : "COLLECTOR", "%d", q->c + 1);
        if (q->e >= 0) L(mos ? "SOURCE" : "EMITTER", "%d", q->e + 1);
        if (p->hfe > 0) { L("HFE", "%.1f", p->hfe); L("IC", "%.4g", p->ic); }
        if (p->vth != 0) L("VTH", "%.3f", p->vth);
        L("DROP1", "%.3f", q->v[0]); L("DROP2", "%.3f", q->v[1]);
        if (q->ohm > 0) L("OHM", "%.4g", q->ohm);
        return;
    }
    if (!p->known) return;
    L("KIND", "%s", KIND[t->kind]);
    L("NAME", "%s", t->what);
    if (t->kind >= PK_DIODE) {
        L("ANODE", "%s", t->dir ? "ground" : "lead");
        L("VF", "%.4f", t->vf); L("IF", "%.4g", t->iff);
        if (t->vf01 > 0) L("VF_01MA", "%.4f", t->vf01);
        if (t->vz > 0) { L("VZ", "%.4f", t->vz); L("IZ", "%.4g", t->iz); }
    } else if (t->kind == PK_R || t->kind == PK_C || t->kind == PK_L) {
        if (t->kind == PK_C) L("C", "%.6g", p->rlc.c);
        if (t->kind == PK_L) L("L", "%.6g", p->rlc.l);
        if (t->kind == PK_R) L("R", "%.6g", p->rlc.r);
        else { L("LOSS", "%.6g", p->loss); L("LOSS_HZ", "%g", p->loss_f); L("LOSS_LEAST", "%.3g", p->loss_lim); }
        L("FREQ", "%g", p->f); L("UNCERTAINTY", "%.4f", p->unc);
    }
#undef L
}

void part_last(FILE *f)
{
    static const char *const ST[] = { "start", "ok", "working", "no signal", "overload", "wiring" };
    fprintf(f, "STATE=%s\nTEST=%s\n", ST[V.pt.state], V.pt.three ? "transistor" : "part");
    fprintf(f, "LINEAR=%d\nBENT=%.4f\nIMAX=%.4g,%.4g\nZ=%.5g\nDEG=%.1f\n", V.pt.look.linear, V.pt.look.bent, V.pt.look.imax[0], V.pt.look.imax[1], V.pt.look.z, V.pt.look.deg);
    report(f, "=", "\n");
}

int part_csv(void)
{
    FILE *f = fopen(V.file, "w");
    if (!f) return 1;
    report(f, ",", "\r\n");
    fputs("voltage (V),current (A)\r\n", f);
    for (int b = 0; b < V.pt.c.n; b++) fprintf(f, "%.5g,%.5g\r\n", V.pt.c.v[b], V.pt.c.i[b]);
    int bad_ = fflush(f) || fsync(fileno(f));
    return fclose(f) || bad_;
}
