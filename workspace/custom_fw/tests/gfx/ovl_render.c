/* ovl_render.c - host test: draws overlay panels (overlay.h) the way
 * nograb.so does in phoenix's wave area, with povlui.c and ptext.c's text,
 * into a 770 x 400 RGB565 frame, for one theme's colours; writes a PPM.
 * The panels are made here like bode.c and harm.c make them (fixed numbers,
 * not a measurement). run.sh ovl builds and runs it for every theme.
 *
 *   ovl_render THEMEFILE OUT.ppm */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "overlay.h"
#include "theme.h"

#define HIDDEN __attribute__((visibility("hidden")))
int povl_styled(uint16_t *pix, int w, int h, const ovl_panel_t *p);

/* what ptext.c needs from the rest of nograb.so */
void *phook_real_fn(const char *lib, const char *name) { (void)lib; (void)name; return NULL; }
void theme_wave_params(wave_params_t *p) { memset(p, 0, sizeof *p); }
int pui_text(void *cv, int x, int y, const char *s, int n, uint32_t *fg) { return 0; }
uint32_t phook_fb(uint32_t rgb) { return rgb; }            /* the PPM shows framebuffer order */

static ui_params_t g_u;
void theme_ui(ui_params_t *u) { *u = g_u; }

static int hex6(const char *v, uint32_t *o) { char *e; if (*v == '#') v++; *o = (uint32_t)strtoul(v, &e, 16); return e - v == 6 ? 0 : -1; }

static void load(const char *path)
{
    static const uint32_t def[TC_N] = {
        0x0B1020, 0x0F1830, 0x080C18, 0x19243B, 0x2A3A5C, 0xD8E6F5, 0x0B1020, 0xD8E6F5,
        0x7C8DA8, 0x293950, 0x3E5478, 0xFFE363, 0x38E5FF, 0xFF70CC, 0x48EFA1, 0xFF5C7A, 0x9B8CFF,
    };
    memcpy(g_u.c, def, sizeof def);
    g_u.on = 1; g_u.radius = 8;
    FILE *f = fopen(path, "r");
    char l[160];
    while (f && fgets(l, sizeof l, f)) {
        char k[40], v[80];
        if (l[0] == '#' || sscanf(l, " %39[a-z_0-9] = %79s", k, v) != 2) continue;
        if (!strcmp(k, "radius")) g_u.radius = atoi(v);
        for (int i = 0; i < TC_N; i++) if (!strcmp(k, THEME_COLOR_KEYS[i])) hex6(v, &g_u.c[i]);
    }
    if (f) fclose(f);
}

/* a colour tagged with its role, as ovl_col() gives it (the low bits do not
 * matter with a theme on) */
#define R(role) ((uint32_t)((role) + 1) << 24 | 0x808080u)

static uint16_t c565(uint32_t c) { return (uint16_t)((c >> 8 & 0xf800) | (c >> 5 & 0x07e0) | (c >> 3 & 0x1f)); }

static void line(ovl_panel_t *p, int i, uint32_t rgb, const char *t)
{
    p->line[i].rgb = rgb;
    snprintf(p->line[i].text, OVL_COLS, "%s", t);
    if (p->nlines < i + 1) p->nlines = (uint8_t)(i + 1);
}

int main(int argc, char **argv)
{
    if (argc < 3) return 2;
    load(argv[1]);
    const int W = 770, H = 400;
    uint16_t *fr = malloc(W * H * 2);
    for (int y = 0; y < H; y++)                                /* background, grid, a trace */
        for (int x = 0; x < W; x++) {
            uint32_t c = g_u.c[TC_BG];
            if (x % 50 == 0 || y % 50 == 0) c = g_u.c[TC_GRID];
            fr[y * W + x] = c565(c);
        }
    for (int x = 0; x < W; x++) { int y = 200 - (int)(80 * sin(x / 40.0)); fr[y * W + x] = c565(g_u.c[TC_CH1]); }

    static ovl_panel_t b, h;
    /* a Bode plot (bode.c's layout; an RC low-pass at 1 kHz) */
    line(&b, 0, R(OC_TITLE), "Bode CH2/CH1  100-100k Hz   gain dB   phase deg");
    line(&b, 1, R(OC_OK), "31 points, dsomod_bode_005.csv");
    b.style = OVL_ST_TITLE | OVL_ST_PROP;
    b.x = 20; b.y = 30; b.w = 960; b.h = 940; b.box = OVL_BOX_SOLID; b.grid_rgb = R(OC_GRID); b.grid_x = 3; b.grid_y = 5;
    b.series[0].rgb = R(OC_S1); b.series[1].rgb = R(OC_S2);
    for (int i = 0; i < 31; i++) {
        double f = 100 * pow(10, i / 10.0), r = f / 1000;
        double db = -10 * log10(1 + r * r), ph = -atan(r) * 180 / M_PI;
        b.series[0].x[i] = b.series[1].x[i] = (uint16_t)(i * 65535 / 30);
        b.series[0].y[i] = (uint16_t)((0 - db) / 50 * 65535);
        b.series[1].y[i] = (uint16_t)((0 - ph) / 150 * 65535);
    }
    b.series[0].n = b.series[1].n = 31; b.nseries = 2;
    int k = 0;
    for (int g = 0; g <= 5; g++, k++) { b.label[k].y = (uint16_t)(g * 65535 / 5); b.label[k].rgb = R(OC_S1); snprintf(b.label[k].text, 12, "%+d", -10 * g); }
    for (int g = 0; g <= 5; g++, k++) { b.label[k].x = 65535; b.label[k].y = (uint16_t)(g * 65535 / 5); b.label[k].rgb = R(OC_S2); snprintf(b.label[k].text, 12, "%+d", -30 * g); }
    b.label[k].x = 21845; b.label[k].y = 65535; b.label[k].rgb = R(OC_AXIS); snprintf(b.label[k++].text, 12, "1k");
    b.label[k].x = 43690; b.label[k].y = 65535; b.label[k].rgb = R(OC_AXIS); snprintf(b.label[k++].text, 12, "10k");
    b.nlabels = (uint8_t)k;
    /* the harmonics box (harm.c's lines) */
    line(&h, 0, R(OC_TITLE), "CH1 harmonics  f0 1.0000 kHz  1.061 Vrms");
    line(&h, 1, R(OC_S1), "THD 4.85 %  -26.3 dB   THD+N 4.91 %");
    line(&h, 2, R(OC_TEXT2), "H2   -45.1   H3   -27.9   H4   -52.3 dBc");
    line(&h, 3, R(OC_TEXT2), "H5   -35.6   H6  <-70   H7   -40.2");
    line(&h, 4, R(OC_DIM), "16 periods, 4000 points, noise -76 dBc");
    h.style = OVL_ST_TITLE; h.corner = OVL_TL; h.box = OVL_BOX_DIM;

    const char *which = argc > 3 ? argv[3] : "both";
    if (strcmp(which, "harm")) povl_styled(fr, W, H, &b);
    else povl_styled(fr, W, H, &h);
    FILE *o = fopen(argv[2], "wb");
    fprintf(o, "P6\n%d %d\n255\n", W, H);
    for (int i = 0; i < W * H; i++) {
        uint16_t v = fr[i];
        unsigned char px[3] = { (unsigned char)((v >> 11) << 3), (unsigned char)((v >> 5 & 63) << 2), (unsigned char)((v & 31) << 3) };
        fwrite(px, 1, 3, o);
    }
    fclose(o);
    return 0;
}
