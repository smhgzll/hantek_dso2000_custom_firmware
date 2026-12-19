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
#define c cs[0]
    mui_status("Starting\xe2\x80\xa6"); ppm(dir, "0_start");

    v.l.st = LS_NOSIGNAL; v.l.best = -1;
    keys(&v.m, "LCR Meter", "1/3", L1, 0);
    snprintf(v.msg, sizeof v.msg, "No signal on CH1: Gen Out goes to CH1 and to the resistor"); v.msg_kind = 2;
    mui_draw(&s, &v, &c, 1); ppm(dir, "1_lcr_nothing");

    struct { const char *name; double re, im; int f; const char *msg; int kind; double unc; } P[] = {
        { "2_lcr_c", 1.9, -1 / (2 * M_PI * 1000 * 99.87e-9), 2, "Calibrated: channels, leads, resistor", 1, 0.011 },
        { "3_lcr_l", 12.3, 2 * M_PI * 1e4 * 1.0034e-3, 3, "Calibrate > Open and Short take the leads out of the reading", 0, 0.014 },
        { "4_lcr_r", 4701.2, -3.1, 2, "Not calibrated: Calibrate on page 3 finds how CH1 and CH2 differ", 2, 0.062 },
        { "5_lcr_z", 1503.4, -912.7, 2, "For a closer reading use the 10 k\xce\xa9 resistor (and set Resistor)", 2, 0.21 } };
    for (int k = 0; k < 4; k++) {
        s.freq = P[k].f; s.fn = k == 3 ? MF_Z : MF_AUTO;
        c.match = k != 2; c.rok[1] = 1; c.r[1] = 998.7;
        v.l.st = LS_OK; v.l.f = MC_F[s.freq]; v.l.unc = v.l.uv = P[k].unc; v.l.loss = 0.0066;
        mc_part(P[k].re + P[k].im * I, v.l.f, s.fn, 0, 0, &v.l.p);
        v.l.vx = 0.4012; v.l.ix = v.l.vx / v.l.p.az;
        snprintf(v.msg, sizeof v.msg, "%s", P[k].msg); v.msg_kind = P[k].kind;
        v.hold = k == 1; v.l.rel = k == 0 ? 0 : k == 1; v.l.ref = 1e-3;
        if (k == 3) keys(&v.m, "LCR Meter", "2/3", L2, 0);
        mui_draw(&s, &v, &c, 1); ppm(dir, P[k].name);
    }
    v.hold = 0; v.l.rel = 0; s.fn = 0; s.freq = 2;
    v.l.st = LS_WIRING; v.msg_kind = 2;
    snprintf(v.msg, sizeof v.msg, "Check the wiring: CH1 and CH2 are swapped, or get another signal");
    keys(&v.m, "LCR Meter", "1/3", L1, 0);
    mui_draw(&s, &v, &c, 1); ppm(dir, "5_lcr_wiring");
    v.l.st = LS_OK;
    keys(&v.m, "LCR Meter", "1/3", L1, 0);
    mc_part(1.9 - 1593.6 * I, 1000, 0, 0, 0, &v.l.p);
    v.m.sel = 1; v.m.nlist = 6; v.m.cur = 2;
    for (int k = 0; k < 6; k++) mt_hz(MC_F[k], v.m.list[k], 20);
    mui_draw(&s, &v, &c, 1); ppm(dir, "6_lcr_list");

    s.mode = MT_VOLT; v.m.sel = -1;
    keys(&v.m, "Voltmeter", "1/3", V1, 0);
    v.v[0] = (volt_view_t){ .st = LS_OK, .step = 8, .v = 3.2987, .dc = 3.2987, .ac = 0.0021, .vpp = 0.041, .lo = 3.2961, .hi = 3.3012, .sum = 3.2985, .n = 1 };
    v.v[1] = (volt_view_t){ .st = LS_OK, .step = 7, .v = 0.7071, .dc = -0.0012, .ac = 0.7071, .vpp = 2.004, .hz = 1000.02, .lo = 0.7068, .hi = 0.7074, .sum = 0.7071, .n = 1 };
    snprintf(v.msg, sizeof v.msg, "Not calibrated: Hantek's limits, 3 %% and a tenth of a division. Calibrate on page 2"); v.msg_kind = 0;
    mui_draw(&s, &v, &c, 1); ppm(dir, "7_volt");
    v.v[0].v = v.v[0].dc = -23.871; v.v[0].lo = -23.9; v.v[0].hi = -23.8; v.v[0].sum = -23.87; v.v[0].mstep = v.v[0].step = 11; s.vfn[1] = VF_OFF; v.v[0].rel = 1; v.v[0].ref = -12;
    mui_draw(&s, &v, &c, 1); ppm(dir, "8_volt_off");

    s.mode = MT_LCR; s.vfn[1] = VF_AC; v.page = PG_CAL; v.v[0].rel = 0;
    c.ok_o[0][1] = 1; c.match = 1; v.msg[0] = 0;
    keys(&v.m, "Calibrate", "1/2", C1, 1);
    mui_draw(&s, &v, &c, 1); ppm(dir, "9_cal");
    v.page = PG_WIZ;
    static const char *const W[] = { "a_channels", "b_open", "c_short", "d_res", "e_zero", "f_gain", "g_clear" };
    for (int k = 0; k < WZ_N; k++) {
        memset(&v.w, 0, sizeof v.w);
        v.w.kind = k;
        if (k == WZ_RES) { v.w.state = WS_EDIT; v.w.ch = 2; v.w.val = 9987; v.w.step = 10; }
        mui_draw(&s, &v, &c, 1); ppm(dir, W[k]);
    }
    memset(&v.w, 0, sizeof v.w);
    v.w.state = WS_RUN; v.w.done = 23; v.w.total = 60; snprintf(v.w.now, sizeof v.w.now, "50 mV/div, 10 kHz");
    mui_draw(&s, &v, &c, 1); ppm(dir, "h_run");
    v.w.kind = WZ_GAIN; v.w.state = WS_EDIT; v.w.val = 3.012; v.w.step = 0.001;
    mui_draw(&s, &v, &c, 1); ppm(dir, "i_gain_edit");
    v.w.kind = WZ_CHANNELS; v.w.state = WS_DONE; v.w.nline = 10;
    snprintf(v.w.line[0], 72, "V/div\tCH2 shows\tCH2 comes");
    for (int k = 1; k < 10; k++) { char t[16]; mt_vdiv(k - 1, 1, t, sizeof t); snprintf(v.w.line[k], 72, "%s\t%+.2f %%\t%.0f ps later", t, -4.1 + 0.2 * k, 130.0 + k); }
    mui_draw(&s, &v, &c, 1); ppm(dir, "j_done");
    v.w.state = WS_FAIL; v.w.nline = 1; snprintf(v.w.line[0], 72, "CH2 reads 10 %% of CH1: are both on Gen Out, with equal probes?");
    mui_draw(&s, &v, &c, 1); ppm(dir, "k_fail");
    return 0;
}
