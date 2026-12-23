/* ui_render.c - host test: the receiver's screen (sdr_ui.c) with made-up
 * stations, as pictures, in one theme.
 *
 *   ui_render OUTDIR     writes OUTDIR/NAME.ppm for each screen
 *
 * run by "make test-sdr" (the theme: $UI_THEME_ROOT at build time). */
#include "sdr_app.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

static void keys(menu_t *m, const char *page, const char *const t[5][2])
{
    memset(m, 0, sizeof *m);
    m->sel = -1;
    snprintf(m->title, sizeof m->title, "SDR"); snprintf(m->page, sizeof m->page, "%s", page);
    for (int i = 0; i < 5; i++) {
        if (!t[i][0]) continue;
        m->it[i].on = 1; m->it[i].action = !t[i][1][0];
        snprintf(m->it[i].label, 20, "%s", t[i][0]); snprintf(m->it[i].value, 20, "%s", t[i][1]);
    }
}

static uint32_t g_seed = 5;
static double rnd(void) { g_seed = g_seed * 1664525 + 1013904223; return g_seed / 4294967296.0; }

/* a spectrum of span round f with the stations in it, and its history */
static void air(sdr_view_t *v, double f, double span, double bw, const double (*st)[2], int n)
{
    v->f = f; v->t0 = f - span / 2; v->t1 = f + span / 2; v->top = -20; v->bot = -100; v->rbw = span / SV_TR;
    v->nst = 0;
    for (int y = -1; y < SV_WFH; y++)
        for (int i = 0; i < SV_TR; i++) {
            double x = v->t0 + (i + .5) * span / SV_TR, p = 1e-9 * -log(rnd() + 1e-9);
            for (int k = 0; k < n; k++) { double d = (x - st[k][0]) / (bw / 2); p += pow(10, st[k][1] / 10) * exp(-2 * d * d * d * d) * (0.3 + rnd()); }
            double db = x < 0 ? NAN : 10 * log10(p);
            if (y < 0) v->tr[i] = (float)db;
            else { double q = (db - v->bot) / (v->top - v->bot) * 255; v->wf[y][i] = (uint8_t)(x < 0 || q < 0 ? 0 : q > 255 ? 255 : q); }
        }
    for (int k = 0; k < n && k < SV_ST; k++) v->st[v->nst++] = (sdr_st_t){ .f = st[k][0], .db = st[k][1] + 88 };
}

static void piece(sdr_view_t *v, double w, double bw, double secs, double rate, double dbm, double snr)
{
    v->have = 1; v->chw = w; v->ctop = -10; v->cbot = -80; v->secs = secs; v->rate = rate; v->dbm = dbm; v->snr = snr; v->lock = snr > 3;
    for (int y = -1; y < SV_CWH; y++)
        for (int i = 0; i < SV_CH; i++) {
            double x = (i - SV_CH / 2.0) / SV_CH * w / (bw / 2), db = -70 + 4 * rnd() + (fabs(x) < 1 ? snr * (1 - 0.6 * x * x) * (0.8 + 0.2 * rnd()) : 0);
            if (y < 0) v->ch[i] = (float)db; else { double q = (db + 80) / 70 * 255; v->cwf[y][i] = (uint8_t)(q < 0 ? 0 : q > 255 ? 255 : q); }
        }
    for (int i = 0; i < SV_SND; i++) { double a = 100 * fabs(sin(i * 0.09) * sin(i * 0.031)) * (0.6 + 0.4 * rnd()); v->hi[i] = (int8_t)a; v->lo[i] = (int8_t)-(a * 0.9); }
}

static void say(sdr_view_t *v, int kind, const char *t) { v->msg_kind = kind; snprintf(v->msg, sizeof v->msg, "%s", t); }

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : ".";
    fb_t *b = mui_fb();
    b->w = 800; b->h = 480; b->bpp = 32; b->stride = 3200;
    b->back = calloc(800 * 480, 4); b->mem = calloc(800 * 480, 4);
    mui_open();
    static const char *const FM[5][2] = { { "Band", "FM Radio" }, { "", "" }, { "Mode", "WFM" }, { "Bandwidth", "200 kHz" }, { "Step", "100 kHz" } };
    static const char *const HAM[5][2] = { { "Band", "Amateur" }, { "Part", "20 m" }, { "Mode", "USB" }, { "Bandwidth", "2.8 kHz" }, { "Step", "100 Hz" } };
    static const char *const P2[5][2] = { { "Listen", "On" }, { "Strongest", "" }, { "Pieces", "Auto" }, { "Squelch", "10 dB" }, { "Save Sound", "On" } };
    static sdr_set_t s = { .band = SB_FM, .mode = SDR_FM, .bw = 200e3, .step = 100e3, .span = 5e6, .deemph = 1, .listen = 1 };
    static sdr_view_t v;
    mui_status("Starting\xe2\x80\xa6"); ppm(dir, "0_start");

    keys(&v.m, "1/3", FM);
    v.f = 103.6e6; v.phase = SP_SETUP; v.dbm = v.snr = NAN;
    for (int i = 0; i < SV_TR; i++) v.tr[i] = NAN;
    rds_clear(&v.rds);
    say(&v, 0, "Looking what there is\xe2\x80\xa6");
    sui_draw(&s, &v, SD_ALL); ppm(dir, "1_setup");

    static const double F[][2] = { { 102.0e6, -52 }, { 102.6e6, -38 }, { 103.0e6, -45 }, { 103.6e6, -30 }, { 104.4e6, -60 }, { 105.2e6, -41 } };
    air(&v, 103.6e6, 5e6, 150e3, F, 6);
    v.phase = SP_READ; v.at = 1900000; v.of = 4000000; v.fs = 50e6; v.fold = 22;
    say(&v, 0, "Waiting for the first piece of sound\xe2\x80\xa6");
    sui_draw(&s, &v, SD_ALL); ppm(dir, "2_first");

    piece(&v, 300e3, 200e3, 0.16, 41667, -30, 41);
    v.lock = 2; v.piece = 7; v.web = 1; v.r.offset = 120; v.r.dev = 61e3; v.r.pilot = 6700; v.r.level = 3000; v.r.snr = 41;
    v.rds.pi = 0x3abc; v.rds.pty = 10; v.rds.tp = 1; v.rds.last = 6; v.rds.total = 6;
    snprintf(v.rds.name, sizeof v.rds.name, "RADYO 1"); snprintf(v.rds.text, sizeof v.rds.text, "\xe2\x80\xa6" "Merhaba d\xc3\xbcnya, \xc5\x9f" "ark\xc4\xb1: DSO"); snprintf(v.rds.clock, sizeof v.rds.clock, "2026-12-20 21:42");
    say(&v, 0, "Auto: strongest station.  Level: next station.  V0: step.  T/DIV: span");
    sui_draw(&s, &v, SD_ALL); ppm(dir, "3_fm");
    memset(v.rds.text, 'W', 64); v.rds.text[64] = 0; snprintf(v.rds.name, sizeof v.rds.name, "WWWWWWWW"); v.rds.pty = 13; v.rds.ta = 1; v.f = 103.612345e6;
    sui_draw(&s, &v, SD_ALL); ppm(dir, "3_fm_long");

    keys(&v.m, "2/3", P2);
    s.squelch = 10; v.quiet = 1; v.snr = 2; v.lock = 0; v.rec = 1; v.rec_s = 73; v.over = 1; rds_clear(&v.rds); v.f = 88.2e6;
    say(&v, 2, "Too strong for the input: a shorter antenna, or a larger Range");
    sui_draw(&s, &v, SD_ALL); ppm(dir, "4_quiet");
    v.quiet = v.over = v.rec = v.web = 0; s.squelch = 0;

    static const double H[][2] = { { 14.076e6, -48 }, { 14.2e6, -39 }, { 14.233e6, -55 }, { 14.271e6, -50 } };
    keys(&v.m, "1/3", HAM);
    s = (sdr_set_t){ .band = SB_HAM, .mode = SDR_USB, .bw = 2.8e3, .step = 100, .span = 200e3, .listen = 1 };
    air(&v, 14.2e6, 200e3, 3e3, H, 4);
    piece(&v, 8.4e3, 5.6e3, 0.076, 8138, -39, 33);
    v.r.snr = NAN; v.r.pilot = 0; v.f = 14.20012e6;
    say(&v, 0, "Auto: strongest station.  Level: next station.  V0: step.  T/DIV: span");
    sui_draw(&s, &v, SD_ALL); ppm(dir, "5_ham");
    v.m.sel = 1; v.m.nlist = 12; v.m.cur = 5;
    for (int k = 0; k < 12; k++) snprintf(v.m.list[k], 20, "%d m", 160 - 12 * k);
    sui_draw(&s, &v, SD_ALL); ppm(dir, "6_list");
    v.m.sel = -1;

    static const double M[][2] = { { 1.008e6, -35 }, { 891e3, -50 }, { 1.341e6, -58 } };
    s = (sdr_set_t){ .band = SB_MW, .mode = SDR_AM, .bw = 10e3, .step = 9e3, .span = 1e6, .listen = 0 };
    v.m.it[0] = (typeof(v.m.it[0])){ "Band", "Medium Wave", 1, 0 }; v.m.it[1].on = 0;
    air(&v, 1.008e6, 1e6, 9e3, M, 3); v.have = 0; v.phase = SP_VIEW;
    sui_draw(&s, &v, SD_ALL); ppm(dir, "7_am_view");

    static double A[64][2];                              /* the whole range, as many stations as there can be */
    for (int k = 0; k < 64; k++) { A[k][0] = 2e6 + 3.8e6 * k; A[k][1] = -70 + 40 * rnd(); }
    s = (sdr_set_t){ .band = SB_FREE, .mode = SDR_NFM, .bw = 16e3, .step = 12.5e3, .span = 200e6, .listen = 1 };
    snprintf(v.m.it[0].value, 20, "Free");
    air(&v, 60.0125e6, 200e6, 400e3, (const double (*)[2])A, 64); v.phase = SP_SCAN;
    sui_draw(&s, &v, SD_ALL); ppm(dir, "8_free");

    static double B[100][2];                             /* a full FM band in 20 MHz: marks that do not run into one another */
    for (int k = 0; k < 100; k++) { B[k][0] = 88.1e6 + 200e3 * k; B[k][1] = -70 + 30 * rnd(); }
    s = (sdr_set_t){ .band = SB_FM, .mode = SDR_FM, .bw = 200e3, .step = 100e3, .span = 20e6, .listen = 1 };
    snprintf(v.m.it[0].value, 20, "FM Radio");
    air(&v, 98.1e6, 20e6, 150e3, (const double (*)[2])B, 100); v.phase = SP_VIEW;
    sui_draw(&s, &v, SD_ALL); ppm(dir, "9_full");

    /* the RTL-SDR stick: other bands, its gain at the top; the spectrum alone; no stick */
    static const char *const R1[5][2] = { { "Band", "FM Radio" }, { "", "" }, { "Mode", "WFM" }, { "Bandwidth", "200 kHz" }, { "Step", "100 kHz" } };
    static const char *const R3[5][2] = { { "Gain", "Auto" }, { "Span", "5 MHz" }, { "De-emphasis", "50 \xc2\xb5s" }, { "", "" }, { "Close", "" } };
    sb_use(1);
    keys(&v.m, "1/3", R1); snprintf(v.m.title, sizeof v.m.title, "RTL-SDR");
    s = (sdr_set_t){ .band = SB_FM, .mode = SDR_FM, .bw = 200e3, .step = 100e3, .span = 5e6, .deemph = 1, .listen = 1 };
    v.rtl = 1; v.gain = 402; v.web = 1; v.gen = 1; v.gap = 1; v.share = 1;
    air(&v, 103.6e6, 5e6, 150e3, F, 6);
    v.phase = SP_READ; v.at = 90000; v.of = 160000; v.t0 = v.f - 2.5e6;
    piece(&v, 320e3, 200e3, 0.5, 40000, -52, 25);
    v.lock = 2; v.r.dev = 61e3; v.r.pilot = 6700;
    snprintf(v.rds.name, sizeof v.rds.name, "RADYO 1"); v.rds.pty = 10;
    say(&v, 0, "Auto: strongest station.  Level: next station.  V0: step.  T/DIV: span");
    sui_draw(&s, &v, SD_ALL); ppm(dir, "10_rtl");
    fb_t *w = mui_fb();                                  /* drawn alone, the spectrum has to look as it did in the whole picture */
    static uint32_t all[800 * 480];
    memcpy(all, w->back, sizeof all);
    sui_draw(&s, &v, SD_VIEW);
    if (memcmp(all, w->back, sizeof all)) { puts("FAILED: the spectrum drawn alone is not the same"); return 1; }
    keys(&v.m, "3/3", R3); snprintf(v.m.title, sizeof v.m.title, "RTL-SDR");
    v.rtl = -1; v.phase = SP_SETUP; v.have = v.lock = v.gen = 0; v.nst = 0; v.dbm = v.snr = NAN; rds_clear(&v.rds);
    say(&v, 2, "No RTL-SDR stick at the USB port: plug it in, it is found by itself");
    sui_draw(&s, &v, SD_ALL); ppm(dir, "11_rtl_none");
    return 0;
}
