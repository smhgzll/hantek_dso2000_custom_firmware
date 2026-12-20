/* ui_render.c - host test: the meter's screens (meter_ui.c) with made-up
 * readings, as pictures, in one theme.
 *
 *   ui_render OUTDIR     writes OUTDIR/NAME.ppm for each screen
 *
 * run by "make test-meter" (the theme: $UI_THEME_ROOT at build time). */
#include "meter.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static void ppm(const char *dir, const char *name)
{
    char p[256];
    snprintf(p, sizeof p, "%s/%s.ppm", dir, name);
    FILE *f = fopen(p, "wb");
    if (!f) { perror(p); exit(1); }
    fb_t *b = mui_fb();
    fprintf(f, "P6 %d %d 255\n", b->w, b->h);
    for (int i = 0; i < b->w * b->h; i++) { uint32_t c = b->back[i]; fputc((int)(c >> 16 & 255), f); fputc((int)(c >> 8 & 255), f); fputc((int)(c & 255), f); }
    fclose(f);
}

static void keys(menu_t *m, const char *title, const char *page, const char *const t[5][2], int act)
{
    memset(m, 0, sizeof *m);
    m->sel = -1;
    snprintf(m->title, sizeof m->title, "%s", title); snprintf(m->page, sizeof m->page, "%s", page);
    for (int i = 0; i < 5; i++) {
        if (!t[i][0]) continue;
        m->it[i].on = 1; m->it[i].action = act || !t[i][1][0];
        snprintf(m->it[i].label, 20, "%s", t[i][0]); snprintf(m->it[i].value, 20, "%s", t[i][1]);
    }
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : ".";
    fb_t *b = mui_fb();
    b->w = 800; b->h = 480; b->bpp = 32; b->stride = 3200;
    b->back = calloc(800 * 480, 4); b->mem = calloc(800 * 480, 4);
    mui_open();
    static const char *const L1[5][2] = { { "Measure", "Auto" }, { "Frequency", "1 kHz" }, { "Level", "2 Vpp" }, { "Resistor", "1 k\xce\xa9" }, { "Part", "To GND" } };
    static const char *const L2[5][2] = { { "Circuit", "Auto" }, { "Speed", "Medium" }, { "Relative", "Off" }, { "Probes", "1X" }, { "Save to USB", "" } };
    static const char *const V1[5][2] = { { "CH1", "DC" }, { "CH2", "AC" }, { "Range", "Auto" }, { "Relative", "Off" }, { "Reset Min/Max", "" } };
    static const char *const C1[5][2] = { { "Channels", "done" }, { "Resistors", "2 of 4 set" }, { "Open", "done" }, { "Short", "not done" }, { "Back", "" } };
    meter_set_t s = { .mode = MT_LCR, .freq = 2, .level = 3, .ri = 1, .speed = 1, .vfn = { VF_DC, VF_AC } };
    meter_view_t v = { .has_gen = 1, .probe = { 1, 1 } };
    static mc_cal_t cs[MC_NP];
    mc_cal_init(cs);
#define K0 cs[0]
    mui_status("Starting\xe2\x80\xa6"); ppm(dir, "0_start");

    v.l.st = LS_NOSIGNAL; v.l.best = -1;
    keys(&v.m, "LCR Meter", "1/3", L1, 0);
    snprintf(v.msg, sizeof v.msg, "No signal on CH1: Gen Out goes to CH1 and to the resistor"); v.msg_kind = 2;
    mui_draw(&s, &v, &K0, 1); ppm(dir, "1_lcr_nothing");

    struct { const char *name; double re, im; int f; const char *msg; int kind; double unc; } P[] = {
        { "2_lcr_c", 1.9, -1 / (2 * M_PI * 1000 * 99.87e-9), 2, "Calibrated: channels, leads, resistor", 1, 0.011 },
        { "3_lcr_l", 12.3, 2 * M_PI * 1e4 * 1.0034e-3, 3, "Calibrate > Open and Short take the leads out of the reading", 0, 0.014 },
        { "4_lcr_r", 4701.2, -3.1, 2, "Not calibrated: Calibrate on page 3 finds how CH1 and CH2 differ", 2, 0.062 },
        { "5_lcr_z", 1503.4, -912.7, 2, "For a closer reading use the 10 k\xce\xa9 resistor (and set Resistor)", 2, 0.21 } };
    for (int k = 0; k < 4; k++) {
        s.freq = P[k].f; s.fn = k == 3 ? MF_Z : MF_AUTO;
        K0.match = k != 2; K0.rok[1] = 1; K0.r[1] = 998.7;
        v.l.st = LS_OK; v.l.f = MC_F[s.freq]; v.l.unc = v.l.uv = P[k].unc; v.l.loss = 0.0066;
        mc_part(P[k].re + P[k].im * I, v.l.f, s.fn, 0, 0, &v.l.p);
        v.l.vx = 0.4012; v.l.ix = v.l.vx / v.l.p.az;
        snprintf(v.msg, sizeof v.msg, "%s", P[k].msg); v.msg_kind = P[k].kind;
        v.hold = k == 1; v.l.rel = k == 0 ? 0 : k == 1; v.l.ref = 1e-3;
        if (k == 3) keys(&v.m, "LCR Meter", "2/3", L2, 0);
        mui_draw(&s, &v, &K0, 1); ppm(dir, P[k].name);
    }
    v.hold = 0; v.l.rel = 0; s.fn = 0; s.freq = 2;
    v.l.st = LS_WIRING; v.msg_kind = 2;
    snprintf(v.msg, sizeof v.msg, "Check the wiring: CH1 and CH2 are swapped, or get another signal");
    keys(&v.m, "LCR Meter", "1/3", L1, 0);
    mui_draw(&s, &v, &K0, 1); ppm(dir, "5_lcr_wiring");
    v.l.st = LS_OK;

    /* ------------------------------------------- the impedance graph */
    static const char *const S1[5][2] = { { "Show", "Z, Phase" }, { "From", "100 Hz" }, { "To", "10 MHz" }, { "Zoom In", "" }, { "Zoom Out", "" } };
    static const char *const P1[5][2] = { { "Test", "Part" }, { "Level", "7 Vpp" }, { "Resistor", "1 k\xce\xa9" }, { "Probes", "1X" }, { "Save to USB", "" } };
    meter_set_t so = s;
    K0.match = 2;
    s.mode = MT_SWEEP; s.ri = 1;
    v.msg_kind = 2; snprintf(v.msg, sizeof v.msg, "No signal on CH1: Gen Out goes to CH1 and to the resistor");
    v.sw.state = SW_NOSIGNAL; v.sw.n = 97; v.sw.cur = 40; v.sw.f0 = 100; v.sw.f1 = 1e7;
    for (int i = 0; i < 97; i++) v.sw.p[i].unc = -1;
    keys(&v.m, "Impedance", "1/4", S1, 0);
    mui_draw(&s, &v, &K0, 1); ppm(dir, "6_imp_nothing");
    static const char OTHER[] = "CH1 has another signal. Only Gen Out and the resistor belong there";
    v.other = 1; snprintf(v.msg, sizeof v.msg, "%s", OTHER);
    mui_draw(&s, &v, &K0, 1); ppm(dir, "6_imp_other");
    v.other = 0;
    static const struct { const char *name; double r, l, cs, cp, rp, f0, f1; int show, n, cur, state; } SW[] = {
        { "6_imp_cap", 0.08, 12e-9, 1e-6, 0, 0, 100, 1e7, SH_Z, 97, 78, SW_DONE }, { "6_imp_coil", 14, 2.2e-3, 0, 60e-12, 90e3, 100, 1e6, SH_Z, 97, 90, SW_DONE },
        { "6_imp_crystal", 25, 11.2e-3, 22.8e-15, 5e-12, 0, 9.95e6, 10.05e6, SH_Z, 193, 60, SW_DONE }, { "6_imp_resistor", 220, 5e-9, 0, 1e-12, 0, 100, 1e6, SH_Z, 49, 20, SW_DONE },
        { "6_imp_rx", 0.08, 12e-9, 1e-6, 0, 0, 100, 1e7, SH_RX, 97, 78, SW_DONE }, { "6_imp_c", 0.08, 12e-9, 1e-6, 0, 0, 100, 1e7, SH_C, 97, 20, SW_DONE },
        { "6_imp_l", 14, 2.2e-3, 0, 60e-12, 90e3, 100, 1e6, SH_L, 97, 50, SW_RUN } };
    for (int k = 0; k < 7; k++) {
        s.show = SW[k].show;
        sweep_view_t *q = &v.sw;
        q->n = SW[k].n; q->f0 = SW[k].f0; q->f1 = SW[k].f1; q->cur = SW[k].cur; q->state = SW[k].state; q->done = 0; q->zoomed = k == 2;
        for (int i = 0; i < q->n; i++) {
            double f = q->f0 * pow(q->f1 / q->f0, i / (q->n - 1.0)), om = 2 * M_PI * f;
            cpx z = SW[k].r + om * SW[k].l * I + (SW[k].cs > 0 ? 1 / (om * SW[k].cs * I) : 0);
            cpx y = 1 / z + om * SW[k].cp * I + (SW[k].rp > 0 ? 1 / SW[k].rp : 0);
            z = 1 / y;
            q->p[i] = (mc_pt_t){ (float)f, (float)creal(z), (float)cimag(z), 0.012f, 0.01f };
            if (SW[k].state == SW_RUN && i % 4 && i > 30) q->p[i].unc = -1; else q->done++;
        }
        q->nres = mc_resonances(q->p, q->n, q->res, 3);
        v.msg_kind = 1; snprintf(v.msg, sizeof v.msg, "Done in 38 s. V0 moves the cursor, its push goes to a resonance");
        mui_draw(&s, &v, &K0, 1); ppm(dir, SW[k].name);
    }
    /* --------------------------------------------- the part tester */
    s.mode = MT_PART; s.drive = 2;
    static const struct { const char *name; double vf[2], i[2], v01[2], r, c, l, f; } D[] = {
        { "7_part_diode", { 0.612, 0 }, { 1e-3, 0 }, { 0.497, 0 } }, { "7_part_led", { 0, 2.71 }, { 0, 0.62e-3 }, { 0, 2.53 } },
        { "7_part_zener", { 0.71, 2.4 }, { 1e-3, 0.9e-3 }, { 0.64, 0 } }, { "7_part_pair", { 0.6, 0.6 }, { 1e-3, 1e-3 }, { 0.5, 0 } },
        { "7_part_schottky", { 0.19, 0 }, { 1e-3, 0 }, { 0.12, 0 } },
        { "7_part_r", { 0 }, { 0 }, { 0 }, 1004, 0, 0, 1e3 }, { "7_part_c", { 0 }, { 0 }, { 0 }, 0.4, 102.6e-9, 0, 1e4 }, { "7_part_l", { 0 }, { 0 }, { 0 }, 2.1, 0, 22.4e-6, 1e5 },
        { "7_part_nothing", { 0 }, { 0 }, { 0 } } };
    keys(&v.m, "Part Tester", "1/2", P1, 0);
    memset(&v.pt, 0, sizeof v.pt);
    v.pt.state = PS_NOSIGNAL; v.other = 1; v.msg_kind = 2; snprintf(v.msg, sizeof v.msg, "%s", OTHER);
    mui_draw(&s, &v, &K0, 1); ppm(dir, "7_part_other");
    v.other = 0; v.msg_kind = 1;
    for (int k = 0; k < 9; k++) {
        part_view_t *q = &v.pt;
        memset(q, 0, sizeof *q);
        q->state = PS_LIVE; q->known = 1; q->c.n = PT_N; q->c.r = 1000; q->c.v1 = 3.4; q->f = D[k].f; q->unc = 0.011;
        int dio = D[k].vf[0] > 0 || D[k].vf[1] > 0;
        double w100 = 2 * M_PI * 100;
        cpx z = D[k].r + (D[k].c > 0 ? 1 / (w100 * D[k].c * I) : 0) + w100 * D[k].l * I;
        if (!dio && !(D[k].f > 0)) z = 1e9;
        for (int b = 0; b < PT_N; b++) {
            double ph = 2 * M_PI * (b + 0.5) / PT_N, g = 3.4 * sin(ph), x = g;
            if (dio) { if (D[k].vf[0] > 0 && x > D[k].vf[0]) x = D[k].vf[0] + 0.03 * (g - D[k].vf[0]); if (D[k].vf[1] > 0 && x < -D[k].vf[1]) x = -D[k].vf[1] + 0.03 * (g + D[k].vf[1]); q->c.v[b] = (float)x; q->c.i[b] = (float)((g - x) / 1000); }
            else { cpx i = 3.4 / (1000 + z) * cexp(ph * I); q->c.i[b] = (float)cimag(i); q->c.v[b] = (float)cimag(i * z); }
        }
        if (dio) pt_diode(D[k].vf, D[k].i, D[k].v01, &q->two);
        else if (D[k].f > 0) { mc_part(D[k].r + (D[k].c > 0 ? 1 / (2 * M_PI * D[k].f * D[k].c * I) : 0) + 2 * M_PI * D[k].f * D[k].l * I, D[k].f, 0, 0, 0, &q->rlc); q->two.kind = D[k].c > 0 ? PK_C : D[k].l > 0 ? PK_L : PK_R; q->two.what = D[k].c > 0 ? "Capacitor" : D[k].l > 0 ? "Coil" : "Resistor"; q->loss = q->rlc.rs; q->loss_f = D[k].c > 0 ? 1e5 : D[k].f; q->loss_lim = 0.02; }
        else { q->two.kind = PK_NOTHING; q->two.what = "Nothing connected"; }
        snprintf(v.msg, sizeof v.msg, "%s", dio ? "Turned round it reads the same with its sides changed" : "More about it: LCR Meter and Impedance on page 2");
        mui_draw(&s, &v, &K0, 1); ppm(dir, D[k].name);
    }
    static const struct { const char *name; int step; pt_three_t t; double hfe, ic, vth; int guess; } Q[] = {
        { "8_tr_step1", TR_12 }, { "8_tr_step3", TR_23 }, { "8_tr_gain", TR_GAIN, { .kind = P3_NPN, .b = 1, .c = 0, .e = 2 } }, { "8_tr_gain2", TR_GAIN2, { .kind = P3_PNP, .b = 1, .c = 2, .e = 0 } },
        { "8_tr_gate", TR_GATE, { .kind = P3_MOS, .b = 0, .c = 1, .e = 2, .v = { 0.55 } } }, { "8_tr_gate2", TR_GATE2, { .kind = P3_MOS, .b = 0, .c = 1, .e = 2, .v = { 0.55 } } },
        { "8_tr_npn", TR_DONE, { .kind = P3_NPN, .b = 1, .c = 0, .e = 2, .v = { 0.672, 0.661 } }, 287, 1.93e-3 }, { "8_tr_pnp", TR_DONE, { .kind = P3_PNP, .b = 1, .c = 0, .e = 2, .damper = 1, .v = { 0.672, 0.661 } }, 34, 1.1e-3 },
        { "8_tr_two", TR_DONE, { .kind = P3_NPN, .b = 1, .c = 0, .e = 2, .v = { 0.672, 0.661 } }, 0, 0, 0, 1 },
        { "8_tr_nmos", TR_DONE, { .kind = P3_MOS, .b = 0, .c = 1, .e = 2, .v = { 0.55 } }, 0, 0, 2.11 }, { "8_tr_mos", TR_DONE, { .kind = P3_MOS, .b = 0, .c = 1, .e = 2, .v = { 0.55 } }, 0, 0, 0, 1 },
        { "8_tr_charged", TR_DONE, { .kind = P3_CHARGED, .b = 0, .c = -1, .e = -1 } }, { "8_tr_pot", TR_DONE, { .kind = P3_POT, .b = 1, .c = -1, .e = -1, .ohm = 9870 } },
        { "8_tr_jfet", TR_DONE, { .kind = P3_JFET_N, .b = 2, .c = -1, .e = -1, .ohm = 212, .v = { 0.71, 0.7 } } } };
    for (int k = 0; k < (int)(sizeof Q / sizeof *Q); k++) {
        part_view_t *q = &v.pt;
        q->three = 1; q->step = Q[k].step; q->tr = Q[k].t; q->hfe = Q[k].hfe; q->ic = Q[k].ic; q->vth = Q[k].vth; q->guess = Q[k].guess;
        v.msg_kind = 1; snprintf(v.msg, sizeof v.msg, "%s", q->step == TR_DONE ? "V0 push: the next transistor" : "It conducts with the lead above ground");
        mui_draw(&s, &v, &K0, 1); ppm(dir, Q[k].name);
    }
    s = so;
    keys(&v.m, "LCR Meter", "1/3", L1, 0);
    mc_part(1.9 - 1593.6 * I, 1000, 0, 0, 0, &v.l.p);
    v.m.sel = 1; v.m.nlist = 6; v.m.cur = 2;
    for (int k = 0; k < 6; k++) mt_hz(MC_F[k], v.m.list[k], 20);
    mui_draw(&s, &v, &K0, 1); ppm(dir, "6_lcr_list");

    s.mode = MT_VOLT; v.m.sel = -1;
    keys(&v.m, "Voltmeter", "1/3", V1, 0);
    v.v[0] = (volt_view_t){ .st = LS_OK, .step = 8, .v = 3.2987, .dc = 3.2987, .ac = 0.0021, .vpp = 0.041, .lo = 3.2961, .hi = 3.3012, .sum = 3.2985, .n = 1 };
    v.v[1] = (volt_view_t){ .st = LS_OK, .step = 7, .v = 0.7071, .dc = -0.0012, .ac = 0.7071, .vpp = 2.004, .hz = 1000.02, .lo = 0.7068, .hi = 0.7074, .sum = 0.7071, .n = 1 };
    snprintf(v.msg, sizeof v.msg, "Not calibrated: Hantek's limits, 3 %% and a tenth of a division. Calibrate on page 2"); v.msg_kind = 0;
    mui_draw(&s, &v, &K0, 1); ppm(dir, "7_volt");
    v.v[0].v = v.v[0].dc = -23.871; v.v[0].lo = -23.9; v.v[0].hi = -23.8; v.v[0].sum = -23.87; v.v[0].mstep = v.v[0].step = 11; s.vfn[1] = VF_OFF; v.v[0].rel = 1; v.v[0].ref = -12;
    mui_draw(&s, &v, &K0, 1); ppm(dir, "8_volt_off");

    s.mode = MT_LCR; s.vfn[1] = VF_AC; v.page = PG_CAL; v.v[0].rel = 0;
    K0.ok_o[0][1] = 1; K0.match = 1; v.msg[0] = 0;
    keys(&v.m, "Calibrate", "1/2", C1, 1);
    mui_draw(&s, &v, &K0, 1); ppm(dir, "9_cal");
    v.page = PG_WIZ;
    static const char *const W[] = { "a_channels", "b_open", "c_short", "d_res", "e_zero", "f_gain", "g_clear" };
    for (int k = 0; k < WZ_N; k++) {
        memset(&v.w, 0, sizeof v.w);
        v.w.kind = k;
        if (k == WZ_RES) { v.w.state = WS_EDIT; v.w.ch = 2; v.w.val = 9987; v.w.step = 10; }
        mui_draw(&s, &v, &K0, 1); ppm(dir, W[k]);
    }
    memset(&v.w, 0, sizeof v.w);
    v.w.state = WS_RUN; v.w.done = 23; v.w.total = 60; snprintf(v.w.now, sizeof v.w.now, "50 mV/div, 10 kHz");
    mui_draw(&s, &v, &K0, 1); ppm(dir, "h_run");
    v.w.kind = WZ_GAIN; v.w.state = WS_EDIT; v.w.val = 3.012; v.w.step = 0.001;
    mui_draw(&s, &v, &K0, 1); ppm(dir, "i_gain_edit");
    v.w.kind = WZ_CHANNELS; v.w.state = WS_DONE; v.w.nline = 10;
    snprintf(v.w.line[0], 72, "V/div\tCH2 shows\tCH2 comes");
    for (int k = 1; k < 10; k++) { char t[16]; mt_vdiv(k - 1, 1, t, sizeof t); snprintf(v.w.line[k], 72, "%s\t%+.2f %%\t%.0f ps later", t, -4.1 + 0.2 * k, 130.0 + k); }
    mui_draw(&s, &v, &K0, 1); ppm(dir, "j_done");
    v.w.state = WS_FAIL; v.w.nline = 1; snprintf(v.w.line[0], 72, "CH2 reads 10 %% of CH1: are both on Gen Out, with equal probes?");
    mui_draw(&s, &v, &K0, 1); ppm(dir, "k_fail");
    return 0;
}
