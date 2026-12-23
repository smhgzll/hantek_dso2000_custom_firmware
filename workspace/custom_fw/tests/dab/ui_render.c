/* ui_render.c - host test: the DAB screen (dab_ui.c) with made-up blocks, as
 * pictures, in one theme.
 *
 *   ui_render OUTDIR     writes OUTDIR/NAME.ppm for each screen
 *
 * run by "make test-dab" (the theme: $UI_THEME_ROOT at build time). */
#include "dab_app.h"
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

static uint32_t g_seed = 5;
static double rnd(void) { g_seed = g_seed * 1664525 + 1013904223; return g_seed / 4294967296.0; }

static dab_ens_t *ensemble(int n)
{
    static const char *const NAME[12] = { "Radio One", "Jazz & More", "Talk 24", "Klassik", "T\xc3\xbcrk\xc3\xa7" "e Pop", "Sport Extra", "Oldies", "News Now", "Kids", "Rock Antenne X", "Long Station Nam", "Traffic" };
    static const int8_t PTY[12] = { 10, 24, 3, 14, 26, 4, 27, 1, 20, 11, 0, 0 };
    dab_ens_t *e = calloc(1, sizeof *e);
    dab_clear(e);
    e->eid = 0x1234; snprintf(e->name, sizeof e->name, "Test Ensemble"); e->ecc = 0xe3; e->lto = 6; e->mjd = 61397; e->utc_s = 42127; e->nsrv = n;
    for (int i = 0; i < n; i++) {
        dab_srv_t *s = &e->srv[i];
        s->sid = i == 11 ? 0xe1c01234u : 0x1201u + (uint32_t)i; s->data = i == 11; s->named = i != 9; s->nc = 1; s->pty = PTY[i % 12]; s->lang = 9;
        snprintf(s->name, sizeof s->name, "%s", NAME[i % 12]);
        s->c[0].ps = 1; s->c[0].type = i == 3 ? 0 : 63; s->c[0].tmid = s->data ? 3 : 0; s->c[0].sub = (uint8_t)(i + 1);
        dab_sub_t *u = &e->sub[i + 1];
        u->known = 1; u->fec_b = 1; u->level = 3; u->kbps = i == 3 ? 128 : 48 + 8 * (i % 6); u->size = (uint16_t)(u->kbps * 3 / 4);
    }
    return e;
}

int main(int argc, char **argv)
{
    static dab_view_t v;
    if (argc < 2) return 2;
    fb_t *b = mui_fb();
    b->w = 800; b->h = 480; b->bpp = 32; b->stride = 3200;
    b->back = calloc(800 * 480, 4); b->mem = calloc(800 * 480, 4);
    if (mui_open()) return 1;
    static const char *const L[5][2] = { { "Play", "" }, { "Scan Again", "" }, { "Stay Here", "Off" }, { "Screen Off", "" }, { "Close", "" } };
    v.m.sel = -1; snprintf(v.m.title, sizeof v.m.title, "DAB"); snprintf(v.m.page, sizeof v.m.page, "1/2");
    for (int i = 0; i < 5; i++) { v.m.it[i].on = 1; v.m.it[i].action = !L[i][1][0]; snprintf(v.m.it[i].label, 20, "%s", L[i][0]); snprintf(v.m.it[i].value, 20, "%s", L[i][1]); }
    v.now = -1; v.sel = 0;
    for (int i = 0; i < DAB_BLOCKS; i++) v.b[i].cn = -99;
    snprintf(v.msg, sizeof v.msg, "Setting the input\xe2\x80\xa6");
    dui_draw(&v); ppm(argv[1], "1-start");
    /* the band is there, half of the blocks looked at */
    v.have = 1; v.hi = -58; v.lo = -84; v.phase = DP_LOOK; v.now = 19; v.sel = 5;
    for (int i = 0; i < DV_SPEC; i++) {
        double f = DV_F0 + (i + .5) * (DV_F1 - DV_F0) / DV_SPEC, p = 1e-8;
        for (int k = 0; k < DAB_BLOCKS; k++) if ((k == 5 || k == 9 || (k >= 26 && k < 32)) && fabs(f - dab_freq(k)) < 0.768e6) p += k == 5 ? 3e-8 : k == 9 ? 1e-8 : 2e-7;
        v.spec[i] = (float)(10 * log10(p) + 1.5 * (rnd() - .5));
    }
    for (int i = 0; i < 19; i++) { v.b[i].state = DB_NONE; v.b[i].cn = -14; }
    v.b[5].state = DB_WEAK; v.b[5].cn = 1.4f; v.b[9].state = DB_WEAK; v.b[9].cn = -2;
    snprintf(v.msg, sizeof v.msg, "Looking for DAB: block 9D, 20 of 38");
    dui_draw(&v); ppm(argv[1], "2-look");
    v.sel = 7; dui_draw(&v); ppm(argv[1], "3-none");
    /* reading */
    for (int i = 19; i < DAB_BLOCKS; i++) { v.b[i].state = i >= 26 && i < 32 ? DB_SIGNAL : DB_NONE; v.b[i].cn = i >= 26 && i < 32 ? 9.5f - (float)(i % 4) : -12; }
    v.phase = DP_READ; v.now = v.sel = 28; v.b[28].reads = 3;
    snprintf(v.msg, sizeof v.msg, "Block 12A: waiting for its list of stations\xe2\x80\xa6");
    dui_draw(&v); ppm(argv[1], "4-wait");
    v.b[28].state = DB_LIST; v.b[28].e = ensemble(12); v.b[28].reads = 9; v.b[28].lists = 5; v.b[28].offset = -1240; v.b[28].npt = DAB_PTS;
    for (int i = 0; i < DAB_PTS; i++) for (int j = 0; j < 2; j++) { double z = (rnd() < .5 ? -40 : 40) + 14 * (rnd() + rnd() + rnd() - 1.5); v.b[28].pt[2 * i + j] = (int8_t)z; }
    snprintf(v.msg, sizeof v.msg, "Block 12A: collecting the names, 5 more to read");
    dui_draw(&v); ppm(argv[1], "5-names");
    v.top = 3;
    v.b[28].e->srv[9].named = 1; v.b[28].state = DB_DONE; v.b[29].state = DB_DONE; v.b[30].state = DB_DONE; v.b[26].state = v.b[27].state = v.b[31].state = DB_WEAK;
    v.now = -1; v.phase = DP_IDLE; v.kind = 1;
    snprintf(v.msg, sizeof v.msg, "3 ensembles, 35 stations. T/DIV chooses one, F1 plays it on the web page");
    dui_draw(&v); ppm(argv[1], "6-done");
    /* a station plays */
    v.phase = DP_PLAY; v.now = v.sel; v.play = 2; v.psid = v.b[28].e->srv[5].sid; v.cur = 5; v.top = 0; v.quality = 98; v.kind = 1;
    snprintf(v.m.it[0].label, 20, "Stop"); snprintf(v.msg, sizeof v.msg, "Sport Extra plays on the web page, tab DAB. Soon only its name stays here: less noise");
    dui_draw(&v); ppm(argv[1], "8-play");
    snprintf(v.pname, sizeof v.pname, "Sport Extra"); v.kbps = 88; v.pcn = -99; v.screen = DN_NAME; v.play = 1; v.quality = -1;
    dui_name(&v, 1); ppm(argv[1], "9-name-find");
    v.pcn = 8.4f; v.play = 2; v.quality = 98; dui_name(&v, 0); ppm(argv[1], "9-name");
    snprintf(v.pname, sizeof v.pname, "WWWWWWWWWWWWWWWW"); dui_name(&v, 1); ppm(argv[1], "9-name-wide");
    v.screen = DN_FULL;
    v.phase = DP_IDLE; v.now = -1; v.play = 0; v.psid = 0;
    snprintf(v.m.it[0].label, 20, "Input"); snprintf(v.m.it[0].value, 20, "CH1"); v.m.it[0].action = 0;
    snprintf(v.m.it[1].label, 20, "Range"); snprintf(v.m.it[1].value, 20, "Auto"); v.m.it[1].action = 0; snprintf(v.m.page, sizeof v.m.page, "2/2");
    for (int i = 2; i < 5; i++) v.m.it[i].on = 0;
    v.m.sel = 1; v.m.nlist = 13; v.m.cur = 0;
    static const char *const RG[13] = { "Auto", "2 mV", "5 mV", "10 mV", "20 mV", "50 mV", "100 mV", "200 mV", "500 mV", "1 V", "2 V", "5 V", "10 V" };
    for (int i = 0; i < 13; i++) snprintf(v.m.list[i], 20, "%s", RG[i]);
    dui_draw(&v); ppm(argv[1], "7-range");
    return 0;
}
