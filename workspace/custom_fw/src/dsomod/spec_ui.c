/* spec_ui.c - the spectrum analyzer's screen (docs/SPECTRUM_ARCHITECTURE.md).
 *
 * The job (spec_job.c) fills a spec_view_t; sui_render() draws it as one
 * RGB565 picture the size of phoenix's wave area, which pspec.c copies over
 * phoenix's own plot after phoenix drew it. Everything is drawn here, in
 * the dsomod process: phoenix's thread only copies.
 *
 * Layout (the reference instruments': a settings header at the top, a
 * large graph, a readout or table under it; phoenix's soft-key menu opens
 * on the right as it always does):
 *   header    two lines: what is shown, centre/span (or start/stop),
 *             reference level; RBW, VBW, FFT size, sample rate, the
 *             capture's signal time, captures a second and the duty cycle
 *             (the share of time the analyzer sees: it is a burst analyzer)
 *   graph     spectrum, density, waterfall (+ the spectrum above it),
 *             time (zero span), tracking generator, EMI, or the VSA's four
 *             panes; colour bars at the left for density and waterfall
 *   table     ACPR / channel power, markers, peaks, EMI signals, the
 *             tracking generator's pass/fail table, measurement lines
 *   footer    the warning that matters most (clipping, dBm without a
 *             50 ohm termination, ...)
 *
 * Colours are the active dsomod theme's (theme.h keys, read here from
 * /etc/dsomod/theme.conf and the theme file), so every theme applies;
 * THEME=stock or no theme: dsomod's own dark palette. Text uses the
 * anti-aliased faces of dfonts.h (the ones nograb.so's ptext.c uses).
 * Integer drawing only, except one log10 per display point.
 */
#include "spec.h"
#include "theme.h"
#include "dfonts.h"
#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* ------------------------------------------------------------- colours */
static const uint32_t STOCK_COL[TC_N] = {
    [TC_BG] = 0x0b0f14, [TC_BG2] = 0x0b0f14, [TC_SCREEN] = 0x0b0f14,
    [TC_PANEL] = 0x141b24, [TC_PANEL_HI] = 0x222c38,
    [TC_FIELD] = 0xd8dee9, [TC_FIELD_TEXT] = 0x0b0f14,
    [TC_TEXT] = 0xd8dee9, [TC_TEXT_DIM] = 0x7b8794,
    [TC_GRID] = 0x39424e, [TC_AXIS] = 0x56616e,
    [TC_CH1] = 0xf2c230, [TC_CH2] = 0x39c5cf, [TC_MATH] = 0xff6ec7,
    [TC_RUN] = 0x3fb950, [TC_STOP] = 0xf85149, [TC_ACCENT] = 0x40c0ff,
};
static uint32_t g_c[TC_N];                 /* panel order 0xRRGGBB */
static int g_radius = 6, g_swap = -1;
static double g_fs2 = 1;                   /* V^2 of a full-scale sine */

static char *trim(char *s)
{
    while (isspace((unsigned char)*s)) s++;
    char *e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1])) *--e = 0;
    if (e - s >= 2 && *s == '"' && e[-1] == '"') { e[-1] = 0; s++; }
    return s;
}

void sui_theme(void)
{
    memcpy(g_c, STOCK_COL, sizeof g_c);
    g_radius = 6;
    if (g_swap < 0) g_swap = panel_rb_swap();
    char id[48] = "";
    FILE *f = fopen(THEME_CONF, "r");
    if (f) {
        char line[160];
        while (fgets(line, sizeof line, f))
            if (!strncmp(line, "THEME=", 6)) snprintf(id, sizeof id, "%s", trim(line + 6));
        fclose(f);
    }
    if (!id[0] || !strcmp(id, THEME_STOCK)) return;
    for (const char *p = id; *p; p++) if (!isalnum((unsigned char)*p) && *p != '-' && *p != '_') return;
    char path[128];
    snprintf(path, sizeof path, THEME_DIR_LOCAL "/%s.theme", id);
    f = fopen(path, "r");
    if (!f) {
        snprintf(path, sizeof path, THEME_DIR_STOCK "/%s.theme", id);
        f = fopen(path, "r");
    }
    if (!f) return;
    char line[160];
    while (fgets(line, sizeof line, f)) {
        char *h = strchr(line, '#');
        if (h && (h == line || h[-1] == ' ' || h[-1] == '\t') && !isxdigit((unsigned char)h[1])) *h = 0;
        char *e = strchr(line, '=');
        if (!e) continue;
        *e = 0;
        char *k = trim(line), *v = trim(e + 1);
        if (*v == '#') v++;
        if (!strcmp(k, "radius")) { int r = atoi(v); if (r >= 0 && r <= 16) g_radius = r; continue; }
        for (int i = 0; i < TC_N; i++)
            if (!strcmp(k, THEME_COLOR_KEYS[i]) && strlen(v) == 6) {
                char *x;
                unsigned long c = strtoul(v, &x, 16);
                if (!*x) g_c[i] = (uint32_t)c;
            }
    }
    fclose(f);
}

uint32_t sui_color(int which) { return which >= 0 && which < TC_N ? g_c[which] : 0xffffff; }

static uint16_t c565(uint32_t rgb)               /* panel order -> the frame's RGB565 */
{
    if (g_swap > 0) rgb = rb_swap(rgb);
    return (uint16_t)((rgb >> 8 & 0xf800) | (rgb >> 5 & 0x07e0) | (rgb >> 3 & 0x001f));
}

static uint32_t mix(uint32_t a, uint32_t b, unsigned t)   /* t 0..256 */
{
    uint32_t o = 0;
    for (int s = 0; s < 24; s += 8) {
        int ca = a >> s & 255, cb = b >> s & 255;
        o |= (uint32_t)(ca + ((cb - ca) * (int)t >> 8)) << s;
    }
    return o;
}

static inline uint16_t mix565(uint16_t a, uint16_t b, unsigned t)   /* t 0..256 */
{
    int ra = a >> 11, ga = a >> 5 & 63, ba = a & 31;
    int rb = b >> 11, gb = b >> 5 & 63, bb = b & 31;
    return (uint16_t)((ra + ((rb - ra) * (int)t >> 8)) << 11 | (ga + ((gb - ga) * (int)t >> 8)) << 5 |
                      (ba + ((bb - ba) * (int)t >> 8)));
}

#define C(k) c565(g_c[k])

/* ------------------------------------------------------------- levels */
void sui_set_fs2(double v2_fs) { g_fs2 = v2_fs > 0 ? v2_fs : 1; }

double sui_level(const spec_set_t *s, double v2)
{
    if (v2 < 1e-30) v2 = 1e-30;
    return spu_from_v2(s->unit, v2, s->rref, g_fs2) + (spu_is_log(s->unit) ? s->offset : 0);
}

double sui_v2(const spec_set_t *s, double level)
{
    return spu_to_v2(s->unit, level - (spu_is_log(s->unit) ? s->offset : 0), s->rref, g_fs2);
}

double sui_wf_level(const spec_set_t *s, double v2)
{
    return spu_is_log(s->unit) ? sui_level(s, v2) : spu_from_v2(SU_DBV, v2, s->rref, g_fs2);
}

double sui_wf_top(const spec_set_t *s)
{
    return spu_is_log(s->unit) ? s->ref : spu_from_v2(SU_DBV, sui_v2(s, s->ref > 0 ? s->ref : 1), s->rref, g_fs2);
}

/* ------------------------------------------------------------- palettes */
static uint16_t g_pal[256];
static int g_pal_id = -1;
static uint32_t g_pal_key;

static void pal_make(int id)
{
    static const uint32_t STOPS[PAL_N][6] = {
        [PAL_RAINBOW] = { 0x000080, 0x0000ff, 0x00ffff, 0x00ff00, 0xffff00, 0xff0000 },
        [PAL_WARM]    = { 0x280000, 0x800000, 0xd02000, 0xff7000, 0xffc000, 0xffffc0 },
        [PAL_COOL]    = { 0x000028, 0x002080, 0x0060d0, 0x00b0ff, 0x80ffff, 0xffffff },
        [PAL_THERMAL] = { 0x100010, 0x600080, 0xd00030, 0xff6000, 0xffd000, 0xffffff },
        [PAL_VIRIDIS] = { 0x440154, 0x3b528b, 0x21918c, 0x5ec962, 0xb5de2b, 0xfde725 },
        [PAL_GRAY]    = { 0x282828, 0x505050, 0x808080, 0xb0b0b0, 0xd8d8d8, 0xffffff },
    };
    uint32_t key = id == PAL_THEME ? g_c[TC_CH1] ^ g_c[TC_BG] * 7 : 0;
    if (id == g_pal_id && key == g_pal_key) return;
    g_pal_id = id; g_pal_key = key;
    uint32_t st[6];
    if (id == PAL_THEME) {
        st[0] = mix(g_c[TC_BG], g_c[TC_CH1], 64); st[1] = mix(g_c[TC_BG], g_c[TC_CH1], 140);
        st[2] = g_c[TC_CH1]; st[3] = mix(g_c[TC_CH1], g_c[TC_ACCENT], 128);
        st[4] = mix(g_c[TC_CH1], 0xffffff, 128); st[5] = 0xffffff;
    } else memcpy(st, STOPS[id >= 0 && id < PAL_N ? id : 0], sizeof st);
    for (int i = 0; i < 256; i++) {
        int seg = i * 5 / 256, f = (i * 5 % 256);
        g_pal[i] = c565(mix(st[seg], st[seg + 1 > 5 ? 5 : seg + 1], (unsigned)f));
    }
}

/* density p (0..1) -> palette index 1..255 (0: nothing there). Rigol's
 * settings: the lowest and highest density hue (% of the spectra that
 * passed the pixel) span the palette; the curve's non-linearity NL bends
 * it: y = x^g, g = 10^((50 - NL) / 50) (NL 50 linear, more lifts rare
 * signals) */
int sui_dens_index(const spec_set_t *s, double p, double pmin, double pmax)
{
    if (p <= 0) return 0;
    double lo = s->d_lo / 100.0, hi = s->d_hi / 100.0;
    (void)pmin; (void)pmax;
    if (hi <= lo) hi = lo + 0.01;
    double x = (p - lo) / (hi - lo);
    if (x < 0) x = 0;
    if (x > 1) x = 1;
    double y = pow(x, pow(10, (50 - s->d_nl) / 50.0));
    int k = 1 + (int)lrint(y * 254);
    return k > 255 ? 255 : k;
}

/* ------------------------------------------------------------- the picture */
static uint16_t *P;
static int W, H;

int sui_init(int w, int h)
{
    W = w; H = h;
    if (g_swap < 0) g_swap = panel_rb_swap();
    if (!g_c[TC_TEXT]) sui_theme();
    return 0;
}

void sui_free(void) {}

static inline void pset(int x, int y, uint16_t c) { if ((unsigned)x < (unsigned)W && (unsigned)y < (unsigned)H) P[y * W + x] = c; }
static inline void pblend(int x, int y, uint16_t c, unsigned a)
{
    if ((unsigned)x < (unsigned)W && (unsigned)y < (unsigned)H) {
        uint16_t *p = &P[y * W + x];
        *p = a >= 256 ? c : mix565(*p, c, a);
    }
}

static void fill(int x, int y, int w, int h, uint16_t c, unsigned a)
{
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > W) w = W - x;
    if (y + h > H) h = H - y;
    if (w <= 0 || h <= 0) return;
    for (int j = 0; j < h; j++) {
        uint16_t *p = P + (y + j) * W + x;
        if (a >= 256) for (int i = 0; i < w; i++) p[i] = c;
        else for (int i = 0; i < w; i++) p[i] = mix565(p[i], c, a);
    }
}

static void hline(int x0, int x1, int y, uint16_t c, unsigned a) { if (x1 >= x0) fill(x0, y, x1 - x0 + 1, 1, c, a); }
static void vline(int x, int y0, int y1, uint16_t c, unsigned a) { if (y1 >= y0) fill(x, y0, 1, y1 - y0 + 1, c, a); }

static void dot_h(int x0, int x1, int y, uint16_t c, unsigned a)
{
    for (int x = x0; x <= x1; x += 3) pblend(x, y, c, a);
}
static void dot_v(int x, int y0, int y1, uint16_t c, unsigned a)
{
    for (int y = y0; y <= y1; y += 3) pblend(x, y, c, a);
}

/* a filled rectangle with rounded corners (alpha a) */
static void rrect(int x, int y, int w, int h, int r, uint16_t c, unsigned a)
{
    if (r * 2 > h) r = h / 2;
    if (r * 2 > w) r = w / 2;
    for (int j = 0; j < h; j++) {
        int in = 0;
        if (j < r || j >= h - r) {
            int dy = j < r ? r - j : j - (h - r - 1);
            double dx = r - sqrt((double)r * r - (double)(dy - 0.5) * (dy - 0.5));
            in = (int)(dx + 0.5);
        }
        hline(x + in, x + w - 1 - in, y + j, c, a);
    }
}

static void rect_line(int x, int y, int w, int h, uint16_t c, unsigned a)
{
    hline(x, x + w - 1, y, c, a); hline(x, x + w - 1, y + h - 1, c, a);
    vline(x, y + 1, y + h - 2, c, a); vline(x + w - 1, y + 1, y + h - 2, c, a);
}

/* an anti-aliased line, ends in 1/16 pixel (Wu) */
static void line_aa(int x0, int y0, int x1, int y1, uint16_t c, unsigned a, int cx0, int cy0, int cx1, int cy1)
{
    int dx = x1 - x0, dy = y1 - y0;
    if (abs(dx) >= abs(dy)) {
        if (dx < 0) { int t = x0; x0 = x1; x1 = t; t = y0; y0 = y1; y1 = t; dx = -dx; dy = -dy; }
        int xa = (x0 + 8) >> 4, xb = (x1 + 8) >> 4;
        for (int x = xa; x <= xb; x++) {
            if (x < cx0 || x > cx1) continue;
            int yq = dx ? y0 + (int)((long)dy * ((x << 4) - x0) / dx) : y0;   /* 1/16 */
            int yi = yq >> 4, f = (yq & 15) << 4;
            if (yi >= cy0 && yi <= cy1) pblend(x, yi, c, a * (256 - f) >> 8);
            if (yi + 1 >= cy0 && yi + 1 <= cy1) pblend(x, yi + 1, c, a * f >> 8);
        }
    } else {
        if (dy < 0) { int t = x0; x0 = x1; x1 = t; t = y0; y0 = y1; y1 = t; dx = -dx; dy = -dy; }
        int ya = (y0 + 8) >> 4, yb = (y1 + 8) >> 4;
        for (int y = ya; y <= yb; y++) {
            if (y < cy0 || y > cy1) continue;
            int xq = dy ? x0 + (int)((long)dx * ((y << 4) - y0) / dy) : x0;
            int xi = xq >> 4, f = (xq & 15) << 4;
            if (xi >= cx0 && xi <= cx1) pblend(xi, y, c, a * (256 - f) >> 8);
            if (xi + 1 >= cx0 && xi + 1 <= cx1) pblend(xi + 1, y, c, a * f >> 8);
        }
    }
}

/* ------------------------------------------------------------- text */
enum { F_SMALL, F_TEXT, F_BIG, F_MONO };
static const dface_t *face(int f)
{
    switch (f) {
    case F_SMALL: return &DF_ui12;
    case F_BIG: return &DF_ui15;
    case F_MONO: return &DF_mono15;
    default: return &DF_ui14;
    }
}

static unsigned utf8(const char **s)
{
    const unsigned char *p = (const unsigned char *)*s;
    unsigned c = *p++;
    if (c >= 0xe0 && p[0] && p[1]) { c = (c & 15) << 12 | (p[0] & 63) << 6 | (p[1] & 63); p += 2; }
    else if (c >= 0xc0 && p[0]) { c = (c & 31) << 6 | (p[0] & 63); p++; }
    *s = (const char *)p;
    return c;
}

static const dglyph_t *glyph(const dface_t *fc, unsigned cp)
{
    int lo = 0, hi = fc->n - 1;
    while (lo <= hi) {
        int m = (lo + hi) / 2;
        if (fc->g[m].cp == cp) return &fc->g[m];
        if (fc->g[m].cp < cp) lo = m + 1; else hi = m - 1;
    }
    return cp != '?' ? glyph(fc, '?') : NULL;
}

static int text_w(int f, const char *s)
{
    const dface_t *fc = face(f);
    int w = 0;
    while (*s) { const dglyph_t *g = glyph(fc, utf8(&s)); if (g) w += g->adv; }
    return w;
}

/* text with its top at y; align 0 left, 1 centre, 2 right of x; returns the width */
static int text(int f, int x, int y, const char *s, uint16_t c, int align)
{
    const dface_t *fc = face(f);
    int w = text_w(f, s);
    if (align == 1) x -= w / 2;
    else if (align == 2) x -= w;
    int base = y + fc->base;
    while (*s) {
        const dglyph_t *g = glyph(fc, utf8(&s));
        if (!g) continue;
        const uint8_t *bits = fc->bits + g->off;
        int rb = (g->w + 1) / 2;
        for (int r = 0; r < g->h; r++) {
            int yy = base + g->y + r;
            if ((unsigned)yy >= (unsigned)H) continue;
            const uint8_t *row = bits + r * rb;
            for (int k = 0; k < g->w; k++) {
                unsigned q = k & 1 ? row[k >> 1] & 15 : row[k >> 1] >> 4;
                if (q) pblend(x + g->x + k, yy, c, q == 15 ? 256 : q * 17);
            }
        }
        x += g->adv;
    }
    return w;
}

static int textf(int f, int x, int y, uint16_t c, int align, const char *fmt, ...) __attribute__((format(printf, 6, 7)));
static int textf(int f, int x, int y, uint16_t c, int align, const char *fmt, ...)
{
    char b[200];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    return text(f, x, y, b, c, align);
}

/* a small rounded label */
static int badge(int x, int y, const char *t, uint16_t bg, uint16_t fg)
{
    int w = text_w(F_SMALL, t) + 10;
    rrect(x, y, w, 15, g_radius > 7 ? 7 : g_radius, bg, 256);
    text(F_SMALL, x + 5, y + 1, t, fg, 0);
    return w;
}

/* ------------------------------------------------------------- numbers */
static void fhz(char *b, size_t n, double f)
{
    double a = fabs(f) * 1.00005;                        /* 999.99 kHz is 1 MHz with four digits */
    const char *u = "Hz";
    double d = f;
    if (a >= 1e9) { d = f / 1e9; u = "GHz"; }
    else if (a >= 1e6) { d = f / 1e6; u = "MHz"; }
    else if (a >= 1e3) { d = f / 1e3; u = "kHz"; }
    snprintf(b, n, "%.4g %s", d, u);
}

/* as many decimals as a step of res needs, no zeros at the end */
static void fhz_res(char *b, size_t n, double f, double res)
{
    double a = fabs(f), u = a >= 1e9 ? 1e9 : a >= 1e6 ? 1e6 : a >= 1e3 ? 1e3 : 1;
    int d = 0;
    char t[32];
    for (;; u *= 1000) {
        d = res > 0 && res < u ? (int)ceil(log10(u / res) - 1e-6) : 0;
        snprintf(t, sizeof t, "%.*f", d > 9 ? 9 : d, f / u);
        if (u >= 1e9 || fabs(atof(t)) < 1000) break;     /* (999.9996 kHz with two decimals is 1 MHz) */
    }
    char *p = strchr(t, '.');
    if (p) {
        char *e = t + strlen(t) - 1;
        while (e > p && *e == '0') *e-- = 0;
        if (e == p) *e = 0;
    }
    snprintf(b, n, "%s %s", t, u == 1e9 ? "GHz" : u == 1e6 ? "MHz" : u == 1e3 ? "kHz" : "Hz");
}

static void fhz_long(char *b, size_t n, double f)
{
    double a = fabs(f);
    if (a >= 1e9) snprintf(b, n, "%.6f GHz", f / 1e9);
    else if (a >= 1e6) snprintf(b, n, "%.6f MHz", f / 1e6);
    else if (a >= 1e3) snprintf(b, n, "%.4f kHz", f / 1e3);
    else snprintf(b, n, "%.2f Hz", f);
}

static void fsec(char *b, size_t n, double t)
{
    double a = fabs(t);
    if (a >= 1) snprintf(b, n, "%.3g s", t);
    else if (a >= 1e-3) snprintf(b, n, "%.3g ms", t * 1e3);
    else if (a >= 1e-6) snprintf(b, n, "%.3g µs", t * 1e6);
    else snprintf(b, n, "%.3g ns", t * 1e9);
}

static const char *uname(const spec_set_t *s) { return SU_NAMES[s->unit]; }

/* ------------------------------------------------------------- layout */
#define HEAD_H SPEC_HEAD_H
#define FOOT_H 15
#define FREQ_H 14

static int table_rows(const spec_view_t *v, const spec_set_t *s)
{
    if (s->app == APP_TG) return 4;
    if (s->app == APP_EMI) return v->nemi > 5 ? 6 : v->nemi + 1 > 2 ? v->nemi + 1 : 2;
    if (s->app == APP_VSA) return 0;
    if (s->meas == MS_ACPR || s->meas == MS_CHP) return 4;
    int n = 0;
    if (s->mktable || s->view == VW_MKRS) {
        for (int m = 0; m < SPEC_MARKERS; m++) n += v->mk[m].on;
        n = n ? n + 1 : s->view == VW_MKRS ? 2 : 0;
        if (n > 6) n = 6;
    }
    if (s->view == VW_PEAKS) n = !v->npeaks ? 2 : v->npeaks + 1 > 6 ? 6 : v->npeaks + 1;
    return n;
}

void sui_layout(spec_view_t *v, const spec_set_t *s, int w, int h)
{
    v->w = w; v->h = h;
    int rows = table_rows(v, s);
    v->th = rows ? rows * 15 + 6 : 0;
    v->gx = 48;
    v->gy = HEAD_H + 2;
    v->gw = w - v->gx - 10;
    if (v->gw > SPEC_NPTS) v->gw = SPEC_NPTS;
    v->gh = h - v->gy - FREQ_H - FOOT_H - v->th - 2;
    if (v->gh < 60) { v->th = 0; v->gh = h - v->gy - FREQ_H - FOOT_H - 2; }
    v->tx = 4; v->ty = v->gy + v->gh + FREQ_H + 1; v->tw = w - 8;
    v->npts = v->gw;
}

/* ------------------------------------------------------------- shared parts */
typedef struct { const spec_view_t *v; const spec_set_t *s; double top, range; int lin; } scale_t;

static scale_t scale_of(const spec_view_t *v, const spec_set_t *s)
{
    scale_t k = { v, s, s->ref, s->dbdiv * 10, !spu_is_log(s->unit) };
    if (k.lin && k.top <= 0) k.top = 1;
    return k;
}

/* the y (1/16 pixel) of a power in the graph of height gh starting at gy */
static int ylev(const scale_t *k, double v2, int gy, int gh)
{
    double L = sui_level(k->s, v2);
    double f = k->lin ? 1 - L / k->top : (k->top - L) / k->range;
    if (f < -0.05) f = -0.05;
    if (f > 1.05) f = 1.05;
    return (int)lrint((gy + f * (gh - 1)) * 16);
}

static void graph_bg(int x, int y, int w, int h)
{
    uint32_t a = g_c[TC_BG], b = g_c[TC_BG2];
    for (int j = 0; j < h; j++) hline(x, x + w - 1, y + j, c565(mix(a, b, (unsigned)(j * 256 / (h > 1 ? h : 1)))), 256);
}

static void grid(int x, int y, int w, int h, int nx, int ny)
{
    uint16_t g = C(TC_GRID);
    for (int i = 1; i < nx; i++) dot_v(x + i * (w - 1) / nx, y, y + h - 1, g, 256);
    for (int j = 1; j < ny; j++) dot_h(x, x + w - 1, y + j * (h - 1) / ny, g, 256);
    rect_line(x, y, w, h, C(TC_AXIS), 256);
}

static void level_labels(const scale_t *k, int gy, int gh, int x_right)
{
    uint16_t c = C(TC_TEXT_DIM);
    for (int j = 0; j <= 10; j += k->lin ? 2 : 1) {
        int y = gy + j * (gh - 1) / 10 - 6;
        double L = k->lin ? k->top * (1 - j / 10.0) : k->top - j * k->range / 10;
        char b[16];
        if (k->lin) snprintf(b, sizeof b, "%.3g", L);
        else snprintf(b, sizeof b, fabs(L) < 1000 ? "%.0f" : "%.2g", L);
        if (k->range / 10 < 1 && !k->lin) snprintf(b, sizeof b, "%.1f", L);
        if (gh < 150 && (j & 1)) continue;
        text(F_SMALL, x_right, y, b, c, 2);
    }
}

static double xf(const spec_view_t *v, int i)        /* display point -> frequency (its middle) */
{
    return v->f_lo + (i + 0.5) * (v->f_hi - v->f_lo) / v->npts;
}

static int fx(const spec_view_t *v, double f)        /* frequency -> x pixel */
{
    if (v->f_hi <= v->f_lo) return v->gx;
    return v->gx + (int)lrint((f - v->f_lo) / (v->f_hi - v->f_lo) * (v->gw - 1));
}

static void freq_labels(const spec_view_t *v, const spec_set_t *s, int y)
{
    char a[24], b[24], c[24];
    uint16_t col = C(TC_TEXT_DIM);
    if (s->span > 0 && s->app == APP_SPEC) {
        fhz_res(a, sizeof a, v->f_lo, (v->f_hi - v->f_lo) / 200); fhz_res(b, sizeof b, v->f_hi, (v->f_hi - v->f_lo) / 200);
        fhz(c, sizeof c, (v->f_hi - v->f_lo) / 10);
        text(F_SMALL, v->gx, y, a, col, 0);
        textf(F_SMALL, v->gx + v->gw / 2, y, col, 1, "%s/div", c);
        text(F_SMALL, v->gx + v->gw - 1, y, b, col, 2);
    }
}

static void trace_poly(const spec_view_t *v, const scale_t *k, const float *tr, int n, uint16_t c, unsigned a,
                       int gy, int gh, double f_stop)
{
    int16_t ys[SPEC_NPTS];
    int last = n;
    for (int i = 0; i < n; i++) {
        if (xf(v, i) > f_stop) { last = i; break; }
        ys[i] = (int16_t)ylev(k, tr[i] > 0 ? tr[i] : 1e-30, gy, gh);
    }
    int cy0 = gy, cy1 = gy + gh - 1, cx0 = v->gx, cx1 = v->gx + v->gw - 1;
    for (int i = 1; i < last; i++)
        line_aa(((v->gx + i - 1) << 4) + 8, ys[i - 1], ((v->gx + i) << 4) + 8, ys[i], c, a, cx0, cy0, cx1, cy1);
    if (last == 1) pblend(v->gx, ys[0] >> 4, c, a);
}

static uint16_t trace_col(const spec_view_t *v, const spec_set_t *s, int t)
{
    int ch = v->tr_ch[t];
    uint16_t base = ch ? C(TC_CH2) : C(TC_CH1);
    if (s->mode == SM_BOTH && t < 2) return base;
    static const int other[4] = { -1, TC_MATH, TC_ACCENT, TC_RUN };
    return t ? C(other[t]) : base;
}

static void markers(const spec_view_t *v, const spec_set_t *s, const scale_t *k, int gy, int gh)
{
    for (int m = SPEC_MARKERS - 1; m >= 0; m--) {
        if (!v->mk[m].on || !v->mk[m].valid) continue;
        int x = fx(v, v->mk[m].f);
        int y = ylev(k, v->mk[m].v, gy, gh) >> 4;
        if (y < gy + 10) y = gy + 10;
        if (y > gy + gh - 1) y = gy + gh - 1;
        int active = m == s->mkr - 1;
        uint16_t c = active ? C(TC_ACCENT) : C(TC_TEXT);
        for (int j = 0; j < 7; j++) hline(x - (6 - j) / 2 - 0, x + (6 - j) / 2, y - 9 + j, c, 256);
        char b[4];
        snprintf(b, sizeof b, "%d", m + 1);
        text(F_SMALL, x, y - 23, b, c, 1);
    }
}

/* the signal's harmonics: the number over each peak, and its frequency and
 * level against the first where there is room */
typedef struct { int x0, y0, x1, y1; } box_t;

static int box_free(const box_t *b, const box_t *r, int n)
{
    for (int i = 0; i < n; i++)
        if (b->x0 < r[i].x1 + 3 && r[i].x0 < b->x1 + 3 && b->y0 < r[i].y1 + 1 && r[i].y0 < b->y1 + 1) return 0;
    return 1;
}

/* the graph's right end, or the open menu's left one */
static int right_edge(const spec_view_t *v)
{
    int r = v->gx + v->gw - 1;
    return v->vis_w > v->gx + v->gw / 2 && v->vis_w - 2 < r ? v->vis_w - 2 : r;
}

typedef struct { box_t b; char no[16], f[48], l[24]; int x, y, h, on; } hlab_t;

/* a place for each harmonic's label: the number alone, or with its frequency
 * and level; over its peak, higher, or beside it, never over another peak or
 * label. The first ones first. Returns how many found none. */
static int harm_places(hlab_t *a, int na, int info, const box_t *used, int nu, int x0, int y0, int x1, int y1)
{
    box_t r[2 * (SPEC_HARMS + SPEC_ALIASES) + SPEC_MARKERS + 2];
    int n = 0, left = 0;
    for (int i = 0; i < nu; i++) r[n++] = used[i];
    for (int i = 0; i < na; i++) {
        int w = text_w(F_SMALL, a[i].no), h = 13, peaks = n;
        if (info) {
            int f = text_w(F_SMALL, a[i].f), l = text_w(F_SMALL, a[i].l);
            w = f > w ? f : w;
            w = l > w ? l : w;
            h = 39;
            for (int j = 0; j < na; j++)
                if (j != i && abs(a[j].x - a[i].x) > 4) r[peaks++] = (box_t){ a[j].x - 1, a[j].y - 2, a[j].x + 1, y1 };
        }
        w += 6;
        a[i].on = 0;
        for (int place = 0; place < 5 && !a[i].on; place++) {
            box_t b = { a[i].x - w / 2, a[i].y - 5 - h - place * (h / 2 + 8), 0, 0 };
            if (place >= 3) {                            /* beside it */
                b.x0 = place == 3 ? a[i].x + 6 : a[i].x - 6 - w;
                b.y0 = a[i].y > y0 + 2 ? a[i].y : y0 + 2;
            } else if (b.x0 < x0) b.x0 = x0;
            else if (b.x0 + w > x1) b.x0 = x1 - w;
            b.x1 = b.x0 + w; b.y1 = b.y0 + h;
            if (b.x0 < x0 || b.x1 > x1 || b.y0 < y0 || b.y1 > y1 || !box_free(&b, r, peaks)) continue;
            a[i].b = b;
            a[i].on = 1;
            r[n++] = b;
        }
        left += !a[i].on;
    }
    return left;
}

static void harm_marks(const spec_view_t *v, const spec_set_t *s, const scale_t *k, int gy, int gh, int with_meas, int top_text)
{
    static hlab_t a[SPEC_HARMS + SPEC_ALIASES];
    box_t r[SPEC_MARKERS + 2];
    int n = 0, na = 0, x0 = v->gx + 1, x1 = v->gx + v->gw - 2, xr = right_edge(v) - 1, y0 = gy + 1, y1 = gy + gh - 1;
    if (s->harm == HL_OFF || (!v->nharm && !v->nalias)) return;
    /* what is there already: the markers' numbers, the measurement's text */
    for (int m = 0; m < SPEC_MARKERS; m++)
        if (v->mk[m].on && v->mk[m].valid) {
            int x = fx(v, v->mk[m].f), y = ylev(k, v->mk[m].v, gy, gh) >> 4;
            if (y < gy + 10) y = gy + 10;
            r[n++] = (box_t){ x - 5, y - 24, x + 5, y - 3 };
        }
    int panel = with_meas && v->nmeas && s->meas != MS_ACPR && s->meas != MS_CHP;
    if (panel) {
        int w = 0;
        for (int i = 0; i < v->nmeas; i++) { int t = text_w(F_SMALL, v->meas[i]); if (t > w) w = t; }
        r[n++] = (box_t){ xr - 6 - w - 14, gy + 6, xr, gy + 14 + v->nmeas * 14 };
    }
    for (int i = 0; i < v->nharm && na < SPEC_HARMS; i++) {
        hlab_t *q = &a[na];
        q->x = fx(v, v->harm[i].f);
        q->y = ylev(k, v->harm[i].v2, gy, gh) >> 4;
        if (q->y < gy + 2) q->y = gy + 2;
        if (q->y > gy + gh - 2) continue;                /* below the graph */
        q->h = v->harm[i].h;
        snprintf(q->no, sizeof q->no, "H%d", q->h);
        fhz_res(q->f, sizeof q->f, v->harm[i].f, v->rbw > 0 ? v->rbw / 4 : (v->f_hi - v->f_lo) / 1000);
        q->l[0] = 0;
        if (q->h == 1) spu_text(q->l, sizeof q->l, s->unit, sui_level(s, v->harm[i].v2), 1, 0);
        else if (v->fund_v2 > 0) snprintf(q->l, sizeof q->l, "%+.1f dBc", 10 * log10(v->harm[i].v2 / v->fund_v2));
        na++;
    }
    for (int i = 0; i < v->nalias; i++) {                /* in brackets: not really there */
        hlab_t *q = &a[na];
        char ft[24];
        fhz_res(ft, sizeof ft, v->alias[i].ft, v->rbw > 0 ? v->rbw / 4 : 1e3);
        if (i && na && q[-1].h < 0 && fabs(v->alias[i].f - v->alias[i - 1].f) < 1) {      /* two fold to one place: either can be it */
            int h = -q[-1].h, l = (int)strlen(q[-1].f);
            if (strchr(q[-1].no, '/')) continue;
            snprintf(q[-1].no, sizeof q->no, "(H%d/%d)", h, v->alias[i].h);
            snprintf(q[-1].f + l, sizeof q->f - (size_t)l, " / %s", ft);
            continue;
        }
        q->x = fx(v, v->alias[i].f);
        q->y = ylev(k, v->alias[i].v2, gy, gh) >> 4;
        if (q->y < gy + 2) q->y = gy + 2;
        if (q->y > gy + gh - 2) continue;
        q->h = -v->alias[i].h;
        snprintf(q->no, sizeof q->no, "(H%d)", v->alias[i].h);
        snprintf(q->f, sizeof q->f, "%s", ft);
        snprintf(q->l, sizeof q->l, "alias");
        na++;
    }
    /* the text over every peak, or, where they are too close, the numbers over
     * the peaks and the text in a list */
    int info = s->harm == HL_INFO && !harm_places(a, na, 1, r, n, x0, y0, x1, y1);
    if (!info) {
        if (s->harm == HL_INFO && !panel && na) {
            int wn = 0, wf = 0, wl = 0, top = y1, rows = na < 8 ? na : 8, w;
            if (rows > gh / 28) rows = gh / 28;
            for (int i = 0; i < na; i++) {
                int t = text_w(F_SMALL, a[i].no);
                if (t > wn) wn = t;
                if ((t = text_w(F_SMALL, a[i].f)) > wf) wf = t;
                if ((t = text_w(F_SMALL, a[i].l)) > wl) wl = t;
            }
            w = 8 + wn + 8 + wf + 8 + wl + 8;
            for (int i = 0; i < na; i++) if (a[i].x > xr - w - 12 && a[i].x < xr && a[i].y < top) top = a[i].y;
            int fit = (top - 20 - gy - 6) / 14;          /* over the peaks there */
            if (fit < 3) fit = 3;
            if (rows > fit) rows = fit;
            if (rows * 14 + 14 < gh && w < v->gw / 2) {
                int x = xr - 5 - w, y = gy + 6 + top_text;
                rrect(x, y, w, rows * 14 + 6, g_radius, C(TC_PANEL), 215);
                for (int i = 0; i < rows; i++) {
                    uint16_t c = C(a[i].h == 1 ? TC_ACCENT : a[i].h < 0 ? TC_TEXT_DIM : TC_TEXT);
                    text(F_SMALL, x + 8, y + 3 + i * 14, a[i].no, c, 0);
                    text(F_SMALL, x + 16 + wn + wf, y + 3 + i * 14, a[i].f, C(TC_TEXT), 2);
                    text(F_SMALL, x + w - 8, y + 3 + i * 14, a[i].l, C(TC_TEXT_DIM), 2);
                }
                r[n++] = (box_t){ x, y, x + w, y + rows * 14 + 6 };
            }
        }
        harm_places(a, na, 0, r, n, x0, y0, x1, y1);
    }
    for (int i = 0; i < na; i++) {
        if (!a[i].on) continue;
        const box_t *b = &a[i].b;
        int cx = (b->x0 + b->x1) / 2;
        uint16_t c = C(a[i].h == 1 ? TC_ACCENT : a[i].h < 0 ? TC_TEXT_DIM : TC_TEXT);
        rrect(b->x0, b->y0, b->x1 - b->x0, b->y1 - b->y0, 3, C(TC_PANEL), 190);
        text(F_SMALL, cx, b->y0, a[i].no, c, 1);
        if (info) {
            text(F_SMALL, cx, b->y0 + 13, a[i].f, C(TC_TEXT), 1);
            text(F_SMALL, cx, b->y0 + 26, a[i].l, C(TC_TEXT_DIM), 1);
        }
        if (a[i].x >= b->x0 && a[i].x <= b->x1 && a[i].y - 5 > b->y1) vline(a[i].x, b->y1 + 1, a[i].y - 4, c, 120);
    }
}

/* a panel of text lines at the graph's top right */
static void meas_panel(const spec_view_t *v, int x_right, int y)
{
    if (!v->nmeas) return;
    int w = 0;
    for (int i = 0; i < v->nmeas; i++) { int t = text_w(F_SMALL, v->meas[i]); if (t > w) w = t; }
    w += 14;
    int h = v->nmeas * 14 + 8;
    rrect(x_right - w, y, w, h, g_radius, C(TC_PANEL), 215);
    for (int i = 0; i < v->nmeas; i++) {
        static const int role[5] = { TC_TEXT, TC_TEXT_DIM, TC_ACCENT, TC_STOP, TC_RUN };
        uint32_t r = v->meas_rgb[i];
        text(F_SMALL, x_right - w + 7, y + 4 + i * 14, v->meas[i], C(role[r < 5 ? r : 0]), 0);
    }
}

/* Extended: the part above the nominal bandwidth */
static void extended_region(const spec_view_t *v, const spec_set_t *s, int gy, int gh)
{
    if (v->f_hi <= v->fmax_ok + 1) return;
    int x = fx(v, v->fmax_ok);
    if (x >= v->gx + v->gw - 1) return;
    int w = v->gx + v->gw - x;
    if (s->ext) {
        fill(x, gy, w, gh, C(TC_STOP), 22);
        vline(x, gy, gy + gh - 1, C(TC_STOP), 160);
        if (w > 90) text(F_SMALL, x + 4, gy + gh - 16, "EXTENDED: uncalibrated", C(TC_STOP), 0);
    } else {
        for (int j = 0; j < gh; j++)
            for (int i = (j * 3) % 8; i < w; i += 8) pblend(x + i, gy + j, C(TC_GRID), 140);
        vline(x, gy, gy + gh - 1, C(TC_AXIS), 256);
        if (w > 110) text(F_SMALL, x + 4, gy + gh - 16, "above nominal: Extended off", C(TC_TEXT_DIM), 0);
    }
}

/* measurement bands: channel power, ACPR channels, OBW */
static void bands(const spec_view_t *v, int gy, int gh)
{
    for (int b = 0; b < v->nband; b++) {
        int xa = fx(v, v->band[b].lo), xb = fx(v, v->band[b].hi);
        if (xb < v->gx || xa > v->gx + v->gw - 1) continue;
        int ka = xa < v->gx ? v->gx : xa, kb = xb > v->gx + v->gw - 1 ? v->gx + v->gw - 1 : xb;
        uint16_t c = v->band[b].kind == 0 ? C(TC_ACCENT) : v->band[b].kind == 1 ? C(TC_MATH) : C(TC_RUN);
        fill(ka, gy, kb - ka + 1, gh, c, v->band[b].kind == 0 ? 34 : 22);
        if (xa >= v->gx) vline(xa, gy, gy + gh - 1, c, 200);
        if (xb <= v->gx + v->gw - 1) vline(xb, gy, gy + gh - 1, c, 200);
        /* the bracket with arrows at the top, as the reference analyzers draw it */
        int yb = gy + 8 + (v->band[b].kind == 1 ? 10 : 0);
        hline(ka, kb, yb, c, 256);
        if (xa >= v->gx) for (int j = 1; j <= 3; j++) { pset(xa + j, yb - j, c); pset(xa + j, yb + j, c); }
        if (xb <= v->gx + v->gw - 1) for (int j = 1; j <= 3; j++) { pset(xb - j, yb - j, c); pset(xb - j, yb + j, c); }
        if (v->band[b].label[0] && kb - ka > text_w(F_SMALL, v->band[b].label) + 4)
            text(F_SMALL, (ka + kb) / 2, yb + 2, v->band[b].label, c, 1);
    }
}

/* ------------------------------------------------------------- header, footer */
static const char *app_title(const spec_view_t *v, const spec_set_t *s)
{
    (void)v;
    if (s->app == APP_TG) return "TRACKING GEN";
    if (s->app == APP_EMI) return "EMI PRE-SCAN";
    if (s->app == APP_VSA) return "VECTOR SIGNAL";
    if (s->span == 0) return "ZERO SPAN";
    switch (s->view) {
    case VW_WF: return "WATERFALL";
    case VW_DENS: return "DENSITY";
    case VW_TIME: return "TIME";
    default: return "SPECTRUM";
    }
}

/* V.status: NATIVE|RUN|CH1|fs|N n|RBW|VBW|fps|source (spec_job.c) */
static void header(const spec_view_t *v, const spec_set_t *s, const spec_acq_t *a)
{
    fill(0, 0, W, HEAD_H, C(TC_PANEL), 230);
    hline(0, W - 1, HEAD_H - 1, C(TC_GRID), 256);
    char f[9][40] = { "" };
    int nf = 0;
    const char *p = v->status;
    while (*p && nf < 9) {
        const char *e = strchr(p, '|');
        size_t n = e ? (size_t)(e - p) : strlen(p);
        if (n >= sizeof f[0]) n = sizeof f[0] - 1;
        memcpy(f[nf], p, n); f[nf][n] = 0; nf++;
        if (!e) break;
        p = e + 1;
    }
    int x = 4;
    x += badge(x, 2, app_title(v, s), C(TC_ACCENT), C(TC_FIELD_TEXT)) + 4;
    if (s->app != APP_TG) x += badge(x, 2, v->ext_on ? "EXTENDED" : "NATIVE", v->ext_on ? C(TC_STOP) : C(TC_PANEL_HI),
                                     v->ext_on ? C(TC_FIELD_TEXT) : C(TC_TEXT)) + 4;
    if (nf > 1) x += badge(x, 2, f[1], !strcmp(f[1], "RUN") ? C(TC_RUN) : C(TC_STOP), C(TC_FIELD_TEXT)) + 4;
    if (nf > 2) x += badge(x, 2, f[2], !strcmp(f[2], "CH2") ? C(TC_CH2) : C(TC_CH1), C(TC_FIELD_TEXT)) + 4;
    if (v->synthetic) x += badge(x, 2, "SYNTHETIC SIGNAL", C(TC_STOP), C(TC_FIELD_TEXT)) + 4;
    char b[120], shorter[64] = "", c1[24], c2[24];
    if (s->app == APP_TG) {
        fhz(c1, sizeof c1, s->tgstart); fhz(c2, sizeof c2, s->tgstop);
        snprintf(b, sizeof b, "Start %s   Stop %s   %d points %s", c1, c2, s->tgpts, s->tglog ? "log" : "linear");
    } else if (s->app == APP_EMI) {
        fhz(c1, sizeof c1, v->f_lo); fhz(c2, sizeof c2, v->f_hi);
        snprintf(b, sizeof b, "Start %s   Stop %s", c1, c2);
    } else if (s->app == APP_VSA) {
        double vr = s->vrate;
        snprintf(c1, sizeof c1, "%.4g %sBd", vr >= 1e6 ? vr / 1e6 : vr >= 1e3 ? vr / 1e3 : vr, vr >= 1e6 ? "M" : vr >= 1e3 ? "k" : "");
        if (s->vfc > 0) fhz(c2, sizeof c2, s->vfc); else snprintf(c2, sizeof c2, "auto");
        snprintf(b, sizeof b, "%s   %s   carrier %s   RRC %.2f", SV_NAMES[s->vfmt], c1, c2, s->valpha);
    } else {
        /* what the graph shows: the settings may ask for more than the
         * samples or the nominal bandwidth reach (freq_range()) */
        int cut = s->span > 0 && v->f_hi > v->f_lo;
        double fc = cut ? (v->f_lo + v->f_hi) / 2 : s->center, sp = cut ? v->f_hi - v->f_lo : s->span;
        fhz_long(c1, sizeof c1, fc); fhz(c2, sizeof c2, sp);
        snprintf(b, sizeof b, "Center %s   Span %s", c1, sp > 0 ? c2 : "0 Hz");
        fhz(c1, sizeof c1, fc);
        snprintf(shorter, sizeof shorter, "C %s  S %s", c1, sp > 0 ? c2 : "0 Hz");
    }
    char ref[48] = "";
    if (s->app == APP_SPEC || s->app == APP_EMI) {
        if (spu_is_log(s->unit)) snprintf(ref, sizeof ref, "Ref %.1f %s  %.3g dB/div", s->ref, s->app == APP_EMI ? "dBµV" : uname(s), s->dbdiv);
        else { char r[24]; snprintf(ref, sizeof ref, "Ref %s", spu_text(r, sizeof r, s->unit, s->ref, 2, 0)); }
    }
    /* the widest form that fits between the badges and the reference */
    const char *mid = b;
    int fm = F_TEXT, fr = F_TEXT, room = W - 6 - x - 6 - 10;
    if (text_w(fm, mid) + text_w(fr, ref) > room) fr = F_SMALL;
    if (text_w(fm, mid) + text_w(fr, ref) > room) fm = F_SMALL;
    if (text_w(fm, mid) + text_w(fr, ref) > room && shorter[0]) mid = shorter;
    text(fm, x + 6, fm == F_SMALL ? 3 : 2, mid, C(TC_TEXT), 0);
    if (ref[0]) text(fr, W - 6, fr == F_SMALL ? 3 : 2, ref, C(TC_TEXT), 2);
    /* line 2: the analysis and the acquisition */
    char acq[96] = "";
    if (a && a->rec_s > 0) {
        char r1[20];
        fsec(r1, sizeof r1, a->rec_s);
        if (a->frame_ms > 0)
            snprintf(acq, sizeof acq, "Acq %s/capture  %.1f/s  duty %.2f %%", r1, 1000 / a->frame_ms, 100 * a->duty);
        else snprintf(acq, sizeof acq, "Acq %s/capture", r1);
    }
    char pers[40] = "";
    if (s->view == VW_DENS && s->app == APP_SPEC) {
        if (s->d_inf) snprintf(pers, sizeof pers, "  Persist ∞");
        else snprintf(pers, sizeof pers, "  Persist %.0f ms", s->d_pers_ms);
    }
    if (s->app == APP_TG) snprintf(b, sizeof b, "Generator %.3g Vpp  %s  %s", s->tgamp,
                                   s->tgmode == TGM_RATIO ? "CH2/CH1" : "CH2 vs the set level", acq);
    else snprintf(b, sizeof b, "%s  %s  %s  %s  %s%s", nf > 5 ? f[5] : "", nf > 6 ? f[6] : "", nf > 4 ? f[4] : "",
                  nf > 3 ? f[3] : "", acq, pers);
    text(F_SMALL, 6, 18, b, C(TC_TEXT_DIM), 0);
    if (nf > 8) text(F_SMALL, W - 6, 18, f[8], !strcmp(f[8], "LIVE") || !strcmp(f[8], "ZOOM") ? C(TC_TEXT_DIM) : C(TC_STOP), 2);
}

static void footer(const spec_view_t *v)
{
    int y = H - FOOT_H;
    if (v->warn[0]) {
        fill(0, y, W, FOOT_H, C(TC_STOP), 60);
        text(F_SMALL, 6, y + 1, v->warn, C(TC_TEXT), 0);
    } else if (v->info[1][0]) text(F_SMALL, 6, y + 1, v->info[1], C(TC_TEXT_DIM), 0);
}

/* ------------------------------------------------------------- tables */
static void table_bg(const spec_view_t *v)
{
    if (!v->th) return;
    rrect(v->tx, v->ty, v->tw, v->th, g_radius, C(TC_PANEL), 230);
}

/* columns: x offsets (from tx), alignments */
static void row(const spec_view_t *v, int r, const int *cx, const int *al, int n, const char *const *cell,
                uint16_t c, const uint16_t *cc)
{
    int y = v->ty + 3 + r * 15;
    for (int i = 0; i < n; i++)
        if (cell[i] && cell[i][0]) text(F_SMALL, v->tx + cx[i], y, cell[i], cc ? cc[i] : c, al[i]);
}

static void acpr_table(const spec_view_t *v, const spec_set_t *s)
{
    char a[6][32], b[24];
    static const int cx[4] = { 10, 250, 360, 470 }, al[4] = { 0, 2, 2, 2 };
    const char *h[4] = { s->meas == MS_ACPR ? "ACPR" : "Channel power", "Power", s->meas == MS_ACPR ? "dBc" : "", "" };
    uint16_t dim = C(TC_TEXT_DIM), t = C(TC_TEXT);
    row(v, 0, cx, al, 3, h, dim, NULL);
    if (s->meas == MS_CHP) {
        if (!v->chp_ok) { const char *c[1] = { "the channel is outside the analysed range" }; row(v, 1, cx, al, 1, c, C(TC_STOP), NULL); return; }
        spu_text(a[0], sizeof a[0], s->unit, v->chp_power, 2, 0);
        spu_text(a[1], sizeof a[1], s->unit, v->chp_psd, 2, 1);
        const char *c1[2] = { "Channel power", a[0] };
        const char *c2[2] = { "Power density", a[1] };
        row(v, 1, cx, al, 2, c1, t, NULL);
        row(v, 2, cx, al, 2, c2, t, NULL);
        fhz(b, sizeof b, s->chbw);
        snprintf(a[2], sizeof a[2], "Channel BW %s", b);
        const char *c3[1] = { a[2] };
        row(v, 3, cx, al, 1, c3, dim, NULL);
        return;
    }
    if (!v->acpr_ok) { const char *c[1] = { "the main channel is outside the analysed range" }; row(v, 1, cx, al, 1, c, C(TC_STOP), NULL); return; }
    spu_text(a[0], sizeof a[0], s->unit, v->acpr_main, 2, 0);
    const char *c1[2] = { "Main channel", a[0] };
    row(v, 1, cx, al, 2, c1, t, NULL);
    for (int side = 0; side < 2; side++) {
        double p = side ? v->acpr_hi[0] : v->acpr_lo[0];
        if (isnan(p)) { snprintf(a[1], sizeof a[1], "outside"); a[2][0] = 0; }
        else {
            spu_text(a[1], sizeof a[1], s->unit, p, 2, 0);
            double rel = spu_is_log(s->unit) ? p - v->acpr_main : 10 * log10(sui_v2(s, p) / sui_v2(s, v->acpr_main));
            snprintf(a[2], sizeof a[2], "%.2f", rel);
        }
        const char *c[3] = { side ? "Upper (right) channel" : "Lower (left) channel", a[1], a[2] };
        row(v, 2 + side, cx, al, 3, c, t, NULL);
    }
    char m1[20], m2[20], m3[20];
    fhz(m1, sizeof m1, s->chbw); fhz(m2, sizeof m2, s->acbw); fhz(m3, sizeof m3, s->acsp);
    int y = v->ty + 3;
    textf(F_SMALL, v->tx + v->tw - 10, y + 15, dim, 2, "Main chn BW %s", m1);
    textf(F_SMALL, v->tx + v->tw - 10, y + 30, dim, 2, "Adj chn BW %s", m2);
    textf(F_SMALL, v->tx + v->tw - 10, y + 45, dim, 2, "Adj chn space %s", m3);
}

static void marker_table(const spec_view_t *v, const spec_set_t *s)
{
    static const int cx[1] = { 10 }, al[1] = { 0 };
    const char *h[1] = { "Markers" };
    row(v, 0, cx, al, 1, h, C(TC_TEXT_DIM), NULL);
    int r = 1;
    for (int m = 0; m < SPEC_MARKERS && r < 6; m++) {
        if (!v->mk[m].on) continue;
        const char *c[1] = { v->mk[m].txt };
        row(v, r++, cx, al, 1, c, m == s->mkr - 1 ? C(TC_ACCENT) : C(TC_TEXT), NULL);
    }
    if (r == 1) {
        const char *c[1] = { "no marker is on: push the Level knob, or Apps > Spectrum > Peak" };
        row(v, 1, cx, al, 1, c, C(TC_TEXT_DIM), NULL);
    }
}

static void peak_table(const spec_view_t *v, const spec_set_t *s)
{
    static const int cx[5] = { 10, 160, 290, 400, 430 }, al[5] = { 0, 2, 2, 2, 0 };
    const char *h[5] = { "Peaks", "Frequency", "Level", "", "" };
    row(v, 0, cx, al, 3, h, C(TC_TEXT_DIM), NULL);
    for (int i = 0; i < v->npeaks && i < 5; i++) {
        char no[8], t[sizeof v->peaks[0]];           /* "f<tab>level<tab>dBc<tab>note" */
        const char *c[5] = { no, t, "", "", "" };
        snprintf(no, sizeof no, "%d", i + 1);
        snprintf(t, sizeof t, "%s", v->peaks[i]);
        char *p = t;
        for (int k = 2; k < 5 && (p = strchr(p, '\t')); k++) { *p++ = 0; c[k] = p; }
        row(v, i + 1, cx, al, 5, c, C(TC_TEXT), NULL);
    }
    if (!v->npeaks) {
        char t[96];
        const char *c[1] = { t };
        snprintf(t, sizeof t, "no peak over %g %s (the web page's Peak threshold)", s->thresh, uname(s));
        row(v, 1, cx, al, 1, c, C(TC_TEXT_DIM), NULL);
    }
}

/* ------------------------------------------------------------- spectrum view */
static void spectrum_pane(const spec_view_t *v, const spec_set_t *s, int gy, int gh, int with_meas)
{
    scale_t k = scale_of(v, s);
    graph_bg(v->gx, gy, v->gw, gh);
    extended_region(v, s, gy, gh);
    bands(v, gy, gh);
    grid(v->gx, gy, v->gw, gh, 10, 10);
    level_labels(&k, gy, gh, v->gx - 4);
    double stop = s->ext ? v->fmax_avail : v->fmax_ok;
    if (v->lim_on) {
        trace_poly(v, &k, v->lim_hi, v->npts, C(TC_STOP), 200, gy, gh, stop);
        int any_lo = 0;
        for (int i = 0; i < v->npts; i++) any_lo |= v->lim_lo[i] > 0;
        if (any_lo) trace_poly(v, &k, v->lim_lo, v->npts, C(TC_STOP), 140, gy, gh, stop);
    }
    if (v->ref_on) trace_poly(v, &k, v->ref_tr, v->npts, C(TC_TEXT_DIM), 200, gy, gh, stop);
    for (int t = SPEC_TRACES - 1; t >= 0; t--)
        if (v->tr_on[t]) trace_poly(v, &k, v->tr[t], v->npts, trace_col(v, s, t), 256, gy, gh, stop);
    harm_marks(v, s, &k, gy, gh, with_meas, 0);
    markers(v, s, &k, gy, gh);
    if (with_meas && s->meas != MS_ACPR && s->meas != MS_CHP) meas_panel(v, right_edge(v) - 5, gy + 6);
    if (v->lim_on) {
        const char *t = v->lim_fail ? "FAIL" : "PASS";
        badge(v->gx + 6, gy + 6, t, v->lim_fail ? C(TC_STOP) : C(TC_RUN), C(TC_FIELD_TEXT));
    }
    text(F_SMALL, v->gx + 4, gy + 2 + (v->lim_on ? 18 : 0), uname(s), C(TC_TEXT_DIM), 0);
}

/* the colour bar at the left edge: top = palette's end */
static void colour_bar(int x, int y, int h, int w)
{
    for (int j = 0; j < h; j++) hline(x, x + w - 1, y + j, g_pal[255 - j * 255 / (h > 1 ? h - 1 : 1)], 256);
    rect_line(x - 1, y - 1, w + 2, h + 2, C(TC_AXIS), 256);
}

/* ------------------------------------------------------------- density */
static void density_view(const spec_view_t *v, const spec_set_t *s)
{
    int gy = v->gy, gh = v->gh;
    scale_t k = scale_of(v, s);
    graph_bg(v->gx, gy, v->gw, gh);
    pal_make(s->palette);
    if (v->dens && v->dens_ns > 0 && v->dens_w == v->gw && v->dens_h == gh) {
        /* p = H / (256 ns): a table of the colour of p in 1/1024 steps */
        static uint16_t lut[1025];
        static uint8_t has[1025];
        for (int i = 0; i <= 1024; i++) {
            int idx = sui_dens_index(s, i / 1024.0, v->dens_pmin, v->dens_pmax);
            lut[i] = g_pal[idx]; has[i] = idx > 0;
        }
        double sc = 1024.0 / (256.0 * v->dens_ns);
        uint32_t mul = (uint32_t)(sc * 65536.0 > 4e9 ? 4e9 : sc * 65536.0);
        for (int j = 0; j < gh; j++) {
            uint16_t *o = P + (gy + j) * W + v->gx;
            for (int i = 0; i < v->gw; i++) {
                uint32_t hv = v->dens[(size_t)i * v->dens_h + j];
                if (!hv) continue;
                uint64_t q = ((uint64_t)hv * mul) >> 16;
                if (q > 1024) q = 1024;
                if (!q) q = 1;
                if (has[q]) o[i] = lut[q];
            }
        }
    }
    extended_region(v, s, gy, gh);
    grid(v->gx, gy, v->gw, gh, 10, 10);
    level_labels(&k, gy, gh, v->gx - 12);
    colour_bar(3, gy, gh, 6);
    harm_marks(v, s, &k, gy, gh, 0, 14);
    markers(v, s, &k, gy, gh);
    /* the bar's meaning: density hues, as the settings set them */
    char b[64];
    snprintf(b, sizeof b, "density %d%% .. %d%%  curve %d", s->d_lo, s->d_hi, s->d_nl);
    text(F_SMALL, v->gx + v->gw - 6, gy + 3, b, C(TC_TEXT_DIM), 2);
    snprintf(b, sizeof b, "%.0f %s", v->dens_ns, lrint(v->dens_ns) == 1 ? "spectrum" : "spectra");
    text(F_SMALL, v->gx + 6, gy + 3, b, C(TC_TEXT_DIM), 0);
}

/* ------------------------------------------------------------- waterfall */
static void waterfall_view(const spec_view_t *v, const spec_set_t *s)
{
    int sh = v->gh * 36 / 100, gap = 4;
    spectrum_pane(v, s, v->gy, sh, 0);
    int wy = v->gy + sh + gap, wh = v->gh - sh - gap;
    graph_bg(v->gx, wy, v->gw, wh);
    pal_make(s->palette);
    double range = s->dbdiv * 10, bottom = sui_wf_top(s) - range;
    if (v->wf && v->wf_n > 0 && v->wf_npts == v->npts) {
        int rows = v->wf_n < wh ? v->wf_n : wh;
        int64_t t_new = v->wf_t[v->wf_head];
        float lut_base = 0;
        for (int r = 0; r < rows; r++) {
            int idx = (v->wf_head - r + SPEC_WF_ROWS) % SPEC_WF_ROWS;
            const uint8_t *q = v->wf + (size_t)idx * SPEC_NPTS;
            /* this row's 0.5 dB steps -> palette; rows share it until the
             * reference level moves (a table for each row was most of the
             * waterfall's time) */
            static uint16_t lut[256];
            if (!r || v->wf_base[idx] != lut_base) {
                lut_base = v->wf_base[idx];
                double at = (lut_base - bottom) / range * 255, step = 0.5 / range * 255;
                for (int i = 0; i < 256; i++) {
                    int c = (int)(at + i * step);
                    lut[i] = g_pal[c < 0 ? 0 : c > 255 ? 255 : c];
                }
            }
            uint16_t *o = P + (wy + r) * W + v->gx;
            for (int i = 0; i < v->npts; i++) o[i] = lut[q[i]];
            if (v->wf_gap[idx])                     /* a pause in the stream: dotted */
                for (int x = v->gx; x < v->gx + v->gw; x += 6) hline(x, x + 2, wy + r, C(TC_STOP), 256);
            if (s->wf_sel && r == s->wf_sel) hline(v->gx, v->gx + v->gw - 1, wy + r, C(TC_ACCENT), 256);
        }
        /* time labels on a panel at the right, every 40 rows */
        for (int r = 40; r < rows; r += 40) {
            int idx = (v->wf_head - r + SPEC_WF_ROWS) % SPEC_WF_ROWS;
            char b[24];
            fsec(b, sizeof b, (t_new - v->wf_t[idx]) / 1e6);
            char t[28];
            snprintf(t, sizeof t, "-%s", b);
            int tw = text_w(F_SMALL, t);
            fill(v->gx + v->gw - tw - 8, wy + r - 7, tw + 6, 14, C(TC_PANEL), 200);
            hline(v->gx + v->gw - 4 - tw - 10, v->gx + v->gw - tw - 9, wy + r, C(TC_TEXT), 256);
            text(F_SMALL, v->gx + v->gw - 5, wy + r - 7, t, C(TC_TEXT), 2);
        }
        if (v->wf_n < wh) {
            char b[48];
            snprintf(b, sizeof b, "%d rows", v->wf_n);
            text(F_SMALL, v->gx + v->gw - 4, wy + v->wf_n + 2, b, C(TC_TEXT_DIM), 2);
        }
    }
    rect_line(v->gx, wy, v->gw, wh, C(TC_AXIS), 256);
    colour_bar(v->gx - 12, wy, wh, 7);
    char b[24];
    if (spu_is_log(s->unit)) snprintf(b, sizeof b, "%.0f", s->ref);
    else snprintf(b, sizeof b, "0 dB");
    text(F_SMALL, v->gx - 15, wy, b, C(TC_TEXT_DIM), 2);
    snprintf(b, sizeof b, "%.0f", spu_is_log(s->unit) ? bottom : -range);
    text(F_SMALL, v->gx - 15, wy + wh - 13, b, C(TC_TEXT_DIM), 2);
    if (s->wf_pause) badge(v->gx + 6, wy + 4, "PAUSED", C(TC_STOP), C(TC_FIELD_TEXT));
}

/* ------------------------------------------------------------- time (zero span) */
static void time_view(const spec_view_t *v, const spec_set_t *s)
{
    int gy = v->gy, gh = v->gh;
    graph_bg(v->gx, gy, v->gw, gh);
    grid(v->gx, gy, v->gw, gh, 10, 10);
    if (v->time_n < 2) { text(F_TEXT, v->gx + v->gw / 2, gy + gh / 2 - 8, "no samples", C(TC_TEXT_DIM), 1); return; }
    int16_t ys[SPEC_NPTS];
    int n = v->time_n > v->gw ? v->gw : v->time_n;
    if (s->span == 0) {                                    /* power against time */
        scale_t k = scale_of(v, s);
        level_labels(&k, gy, gh, v->gx - 4);
        for (int i = 0; i < n; i++) ys[i] = (int16_t)ylev(&k, v->time[i], gy, gh);
    } else {                                               /* volts against time */
        float mx = 1e-12f;
        for (int i = 0; i < n; i++) if (fabsf(v->time[i]) > mx) mx = fabsf(v->time[i]);
        for (int i = 0; i < n; i++) ys[i] = (int16_t)lrint((gy + gh / 2.0 - v->time[i] / mx * (gh / 2.0 - 2)) * 16);
        char b[24];
        snprintf(b, sizeof b, "%.3g V", mx);
        text(F_SMALL, v->gx - 4, gy, b, C(TC_TEXT_DIM), 2);
    }
    for (int i = 1; i < n; i++)
        line_aa(((v->gx + i - 1) << 4) + 8, ys[i - 1], ((v->gx + i) << 4) + 8, ys[i], C(TC_CH1), 256,
                v->gx, gy, v->gx + v->gw - 1, gy + gh - 1);
    char b[24], c[24];
    fsec(b, sizeof b, v->time_span);
    fsec(c, sizeof c, v->time_span / 10);
    text(F_SMALL, v->gx, gy + gh + 1, "0", C(TC_TEXT_DIM), 0);
    textf(F_SMALL, v->gx + v->gw / 2, gy + gh + 1, C(TC_TEXT_DIM), 1, "%s/div (one capture, software)", c);
    text(F_SMALL, v->gx + v->gw - 1, gy + gh + 1, b, C(TC_TEXT_DIM), 2);
    meas_panel(v, right_edge(v) - 5, gy + 6);
}

/* ------------------------------------------------------------- log frequency axes */
static void log_grid(int x, int y, int w, int h, double flo, double fhi, int labels_y)
{
    uint16_t g = C(TC_GRID), d = C(TC_TEXT_DIM);
    double l0 = log10(flo), l1 = log10(fhi);
    for (int e = (int)floor(l0); e <= (int)ceil(l1); e++)
        for (int m = 1; m < 10; m++) {
            double f = m * pow(10, e);
            if (f < flo * 0.999 || f > fhi * 1.001) continue;
            int xx = x + (int)lrint((log10(f) - l0) / (l1 - l0) * (w - 1));
            if (m == 1) {
                vline(xx, y, y + h - 1, g, 256);
                char b[16];
                fhz(b, sizeof b, f);
                if (labels_y >= 0) text(F_SMALL, xx, labels_y, b, d, xx < x + 20 ? 0 : xx > x + w - 24 ? 2 : 1);
            } else dot_v(xx, y, y + h - 1, g, 160);
        }
    for (int j = 1; j < 10; j++) dot_h(x, x + w - 1, y + j * (h - 1) / 10, g, 256);
    rect_line(x, y, w, h, C(TC_AXIS), 256);
}

static int logx(double f, double flo, double fhi, int x, int w)
{
    if (f <= 0) f = flo;
    return x + (int)lrint((log10(f) - log10(flo)) / (log10(fhi) - log10(flo)) * (w - 1));
}

/* ------------------------------------------------------------- tracking generator */
static void tg_view(const spec_view_t *v, const spec_set_t *s)
{
    const spec_tg_t *t = v->tg;
    int gy = v->gy, gh = v->gh, gx = v->gx, gw = v->gw;
    graph_bg(gx, gy, gw, gh);
    double flo = s->tgstart, fhi = s->tgstop;
    if (fhi <= flo) fhi = flo * 10;
    int logs = s->tglog && flo > 0;
    if (logs) log_grid(gx, gy, gw, gh, flo, fhi, gy + gh + 1);
    else {
        grid(gx, gy, gw, gh, 10, 10);
        char a[20], b[20];
        fhz(a, sizeof a, flo); fhz(b, sizeof b, fhi);
        text(F_SMALL, gx, gy + gh + 1, a, C(TC_TEXT_DIM), 0);
        text(F_SMALL, gx + gw - 1, gy + gh + 1, b, C(TC_TEXT_DIM), 2);
    }
    /* scale: the reference level and dB/div apply to the gain (dB) */
    double top = s->ref, range = s->dbdiv * 10;
    for (int j = 0; j <= 10; j++) {
        char b[12];
        snprintf(b, sizeof b, "%.0f", top - j * range / 10);
        text(F_SMALL, gx - 4, gy + j * (gh - 1) / 10 - 6, b, C(TC_TEXT_DIM), 2);
    }
    text(F_SMALL, gx + 4, gy + 2, s->tgnorm && t && t->norm_n ? "dB (normalised)" : "dB (CH2/CH1)", C(TC_TEXT_DIM), 0);
    if (!t || t->done < 1) {
        text(F_TEXT, gx + gw / 2, gy + gh / 2 - 8, t && t->msg[0] ? t->msg : "Tracking generator: Sweep to start",
             C(TC_TEXT_DIM), 1);
    } else {
        int16_t xs[SPEC_TG_MAX], ys[SPEC_TG_MAX];
        int n = 0;
        for (int i = 0; i < t->done && i < SPEC_TG_MAX; i++) {
            if (!t->ok[i]) continue;
            double g = t->g_db[i];
            if (s->tgnorm && t->norm_n == t->n) g -= t->norm[i];
            xs[n] = (int16_t)((logs ? logx(t->f[i], flo, fhi, gx, gw) : gx + (int)lrint((t->f[i] - flo) / (fhi - flo) * (gw - 1))) * 16 + 8);
            double f = (top - g) / range;
            if (f < -0.05) f = -0.05;
            if (f > 1.05) f = 1.05;
            ys[n] = (int16_t)lrint((gy + f * (gh - 1)) * 16);
            n++;
        }
        if (s->tgnorm == 0 && t->norm_n == t->n)          /* the stored thru as a reference trace */
            for (int i = 1; i < t->norm_n; i++) {
                int x0 = logs ? logx(t->f[i - 1], flo, fhi, gx, gw) : gx + (int)lrint((t->f[i - 1] - flo) / (fhi - flo) * (gw - 1));
                int x1 = logs ? logx(t->f[i], flo, fhi, gx, gw) : gx + (int)lrint((t->f[i] - flo) / (fhi - flo) * (gw - 1));
                double a0 = (top - t->norm[i - 1]) / range, a1 = (top - t->norm[i]) / range;
                line_aa(x0 * 16 + 8, (int)((gy + a0 * (gh - 1)) * 16), x1 * 16 + 8, (int)((gy + a1 * (gh - 1)) * 16),
                        C(TC_TEXT_DIM), 200, gx, gy, gx + gw - 1, gy + gh - 1);
            }
        for (int i = 1; i < n; i++) line_aa(xs[i - 1], ys[i - 1], xs[i], ys[i], C(TC_CH2), 256, gx, gy, gx + gw - 1, gy + gh - 1);
        for (int i = 0; i < t->done && i < SPEC_TG_MAX; i++)
            if (t->fail[i]) {
                int x = logs ? logx(t->f[i], flo, fhi, gx, gw) : gx + (int)lrint((t->f[i] - flo) / (fhi - flo) * (gw - 1));
                vline(x, gy + gh - 6, gy + gh - 2, C(TC_STOP), 256);
            }
        /* the -3 dB points and the maximum */
        if (t->bw3_hi > 0 && t->done == t->n) {
            double lv = t->max_db - 3;
            double f2 = (top - lv) / range;
            int y = gy + (int)(f2 * (gh - 1));
            if (y > gy && y < gy + gh) dot_h(gx, gx + gw - 1, y, C(TC_ACCENT), 200);
        }
        if (t->running) {
            int i = t->done < t->n ? t->done : t->n - 1;
            int x = logs ? logx(t->f[i], flo, fhi, gx, gw) : gx + (int)lrint((t->f[i] - flo) / (fhi - flo) * (gw - 1));
            vline(x, gy, gy + gh - 1, C(TC_ACCENT), 120);
        }
    }
    /* limit line (the same file as the spectrum's, in dB) */
    if (v->lim_on && t && t->n) badge(gx + gw - 60, gy + 4, t->fails_last ? "FAIL" : "PASS",
                                      t->fails_last ? C(TC_STOP) : C(TC_RUN), C(TC_FIELD_TEXT));
}

static void tg_table(const spec_view_t *v, const spec_set_t *s)
{
    const spec_tg_t *t = v->tg;
    uint16_t dim = C(TC_TEXT_DIM), tx = C(TC_TEXT);
    int y = v->ty + 3, x = v->tx + 10;
    char a[24], b[24], c[24];
    if (!t || t->done < 2) {
        text(F_SMALL, x, y, "Insertion loss, maximum gain and the -3 dB bandwidth appear after a sweep.", dim, 0);
        text(F_SMALL, x, y + 15, "CH1: DUT input (generator through a T), CH2: DUT output. 1 Mohm inputs:", dim, 0);
        text(F_SMALL, x, y + 30, "terminate a 50 ohm DUT at its output. Scalar only (gain).", dim, 0);
        return;
    }
    fhz(a, sizeof a, t->f_max);
    textf(F_SMALL, x, y, tx, 0, "Max gain %.2f dB @ %s   Insertion loss %.2f dB", t->max_db, a, -t->max_db);
    if (t->bw3_hi > 0) {
        fhz(b, sizeof b, t->bw3_lo); fhz(c, sizeof c, t->bw3_hi);
        char d[24];
        fhz(d, sizeof d, t->bw3_hi - t->bw3_lo);
        textf(F_SMALL, x, y + 15, tx, 0, "-3 dB: %s .. %s  (BW %s)", t->bw3_lo > s->tgstart * 1.0001 ? b : "below start", c, d);
    } else text(F_SMALL, x, y + 15, "-3 dB: not inside the sweep", dim, 0);
    textf(F_SMALL, x, y + 30, dim, 0, "Points %d/%d  sweeps %d  %s", t->done, t->n, t->sweeps,
          s->tgnorm && t->norm_n ? "normalised to the stored thru" : t->norm_n ? "thru stored (Normalize off)" : "no thru stored");
    if (v->lim_on) {
        int x2 = v->tx + v->tw / 2 + 40;
        textf(F_SMALL, x2, y, t->fails_last ? C(TC_STOP) : C(TC_RUN), 0, "Limit test: %s", t->fails_last ? "FAIL" : "PASS");
        textf(F_SMALL, x2, y + 15, tx, 0, "Failed points %d", t->fails_last);
        textf(F_SMALL, x2, y + 30, tx, 0, "Pass count %d / %d   P/F ratio %.1f %%", t->passes, t->sweeps,
              t->sweeps ? 100.0 * t->passes / t->sweeps : 0.0);
    }
    if (t->msg[0]) text(F_SMALL, x, y + 45, t->msg, dim, 0);
}

/* ------------------------------------------------------------- EMI */
static double emi_dbuv(double v_rms) { return 20 * log10((v_rms > 1e-12 ? v_rms : 1e-12) / 1e-6); }

static void emi_view(const spec_view_t *v, const spec_set_t *s)
{
    int gy = v->gy, gh = v->gh, gx = v->gx, gw = v->gw - 70;    /* the bar meter at the right */
    graph_bg(gx, gy, gw, gh);
    double flo = v->f_lo > 0 ? v->f_lo : 1e3, fhi = v->f_hi > flo ? v->f_hi : flo * 10;
    log_grid(gx, gy, gw, gh, flo, fhi, gy + gh + 1);
    double top = s->ref, range = s->dbdiv * 10;
    for (int j = 0; j <= 10; j++) {
        char b[12];
        snprintf(b, sizeof b, "%.0f", top - j * range / 10);
        text(F_SMALL, gx - 4, gy + j * (gh - 1) / 10 - 6, b, C(TC_TEXT_DIM), 2);
    }
    text(F_SMALL, gx + 4, gy + 2, "dBµV", C(TC_TEXT_DIM), 0);
    /* traces: V.tr[0] = peak hold, emi_avg = average; points are log-spaced (spec_job.c) */
    const float *tr[4] = { v->emi_lim_qp, v->emi_lim_avg, v->emi_avg, v->tr[0] };
    uint16_t col[4] = { C(TC_STOP), C(TC_STOP), C(TC_ACCENT), C(TC_CH1) };
    unsigned al[4] = { 230, 130, 256, 256 };
    for (int k = 0; k < 4; k++) {
        if (k == 3 && !v->tr_on[0]) continue;
        int16_t ys[SPEC_NPTS];
        int n = v->npts, ok = 0;
        for (int i = 0; i < n; i++) {
            if (tr[k][i] <= 0) { ys[i] = INT16_MIN; continue; }
            double L = emi_dbuv(sqrt(tr[k][i]));
            double f = (top - L) / range;
            if (f < -0.05) f = -0.05;
            if (f > 1.05) f = 1.05;
            ys[i] = (int16_t)lrint((gy + f * (gh - 1)) * 16);
            ok = 1;
        }
        if (!ok) continue;
        for (int i = 1; i < n; i++) {
            if (ys[i] == INT16_MIN || ys[i - 1] == INT16_MIN) continue;
            int x0 = gx + (i - 1) * (gw - 1) / (n - 1), x1 = gx + i * (gw - 1) / (n - 1);
            line_aa(x0 * 16 + 8, ys[i - 1], x1 * 16 + 8, ys[i], col[k], al[k], gx, gy, gx + gw - 1, gy + gh - 1);
        }
    }
    /* "V" signal markers on the table's peaks */
    int sel = v->emi_sel < v->nemi ? v->emi_sel : 0, sx = v->nemi ? logx(v->emi[sel].f, flo, fhi, gx, gw) : 0, lastx = -99;
    for (int q = 0; q < v->nemi; q++) {
        int i = q == v->nemi - 1 ? sel : q < sel ? q : q + 1;     /* the selected one on top */
        const spec_emisig_t *e = &v->emi[i];
        int x = logx(e->f, flo, fhi, gx, gw);
        double L = emi_dbuv(e->peak);
        int y = gy + (int)((top - L) / range * (gh - 1));
        if (y < gy + 22) y = gy + 22;
        if (y > gy + gh) y = gy + gh;
        int over = (!isnan(e->lim_qp) && L > e->lim_qp) || (!isnan(e->lim_avg) && emi_dbuv(e->cavg) > e->lim_avg);
        uint16_t c = over ? C(TC_STOP) : i == v->emi_sel ? C(TC_ACCENT) : C(TC_TEXT);
        for (int j = 0; j < 6; j++) { pset(x - 5 + j, y - 16 + j * 2, c); pset(x - 5 + j, y - 15 + j * 2, c);
                                      pset(x + 5 - j, y - 16 + j * 2, c); pset(x + 5 - j, y - 15 + j * 2, c); }
        if (i != sel && (abs(x - sx) < 14 || x - lastx < 14)) continue;   /* too close: the table has it */
        lastx = x;
        textf(F_SMALL, x, y - 30, c, 1, "%d", i + 1);
    }
    /* the bar meter of the selected signal: Peak, QP, CAvg against the limits */
    int bx = gx + gw + 8, bw = 62;
    rrect(bx, gy, bw, gh, g_radius, C(TC_PANEL), 230);
    if (v->nemi > 0) {
        const spec_emisig_t *e = &v->emi[v->emi_sel < v->nemi ? v->emi_sel : 0];
        double vals[3] = { emi_dbuv(e->peak), e->qp_ok ? emi_dbuv(e->qp) : NAN, emi_dbuv(e->cavg) };
        double lims[3] = { e->lim_qp, e->lim_qp, e->lim_avg };
        const char *nm[3] = { "Pk", "QP", "Av" };
        int bt = gy + 20, bb = gy + gh - 30;
        for (int k = 0; k < 3; k++) {
            int x = bx + 6 + k * 19;
            vline(x + 7, bt, bb, C(TC_GRID), 256);
            if (!isnan(vals[k])) {
                double f = (top - vals[k]) / range;
                if (f < 0) f = 0;
                if (f > 1) f = 1;
                int y = bt + (int)(f * (bb - bt));
                int over = !isnan(lims[k]) && vals[k] > lims[k];
                fill(x + 2, y, 11, bb - y + 1, over ? C(TC_STOP) : k == 0 ? C(TC_CH1) : C(TC_ACCENT), 256);
            } else text(F_SMALL, x + 7, (bt + bb) / 2, "-", C(TC_TEXT_DIM), 1);
            if (!isnan(lims[k])) {
                double f = (top - lims[k]) / range;
                if (f >= 0 && f <= 1) hline(x, x + 14, bt + (int)(f * (bb - bt)), C(TC_STOP), 256);
            }
            text(F_SMALL, x + 7, bb + 3, nm[k], C(TC_TEXT_DIM), 1);
        }
        textf(F_SMALL, bx + bw / 2, gy + 3, C(TC_TEXT), 1, "#%d", (v->emi_sel < v->nemi ? v->emi_sel : 0) + 1);
    } else text(F_SMALL, bx + bw / 2, gy + 3, "no signal", C(TC_TEXT_DIM), 1);
}

static void emi_table(const spec_view_t *v)
{
    static const int cx[8] = { 8, 34, 58, 208, 258, 312, 390, 460 }, al[8] = { 0, 0, 0, 2, 2, 2, 2, 2 };
    const char *h[8] = { "No", "Tr", "Frequency", "Peak", "QP", "CAvg", "QP-Lim", "Avg-Lim" };
    row(v, 0, cx, al, 8, h, C(TC_TEXT_DIM), NULL);
    /* at the right: what this is not, the rows left out, the selected signal's QP */
    int x9 = v->tx + 478, sel = v->emi_sel < v->nemi ? v->emi_sel : 0;
    text(F_SMALL, x9, v->ty + 3, "Pre-compliance only: not a CISPR", C(TC_STOP), 0);
    text(F_SMALL, x9, v->ty + 18, "16-1-1 receiver. Levels in dBµV.", C(TC_STOP), 0);
    if (!v->nemi) { const char *c[1] = { "no signals above the limit minus the margin" }; row(v, 1, cx, al, 1, c, C(TC_TEXT_DIM), NULL); return; }
    if (v->nemi > 2) textf(F_SMALL, x9, v->ty + 33, C(TC_TEXT_DIM), 0, "QP of #%d: %s", sel + 1,
                           v->emi[sel].why[0] ? v->emi[sel].why : "measured");
    /* five rows: the selected signal is always one of them (the level knob) */
    int first = sel > 4 ? sel - 4 : 0;
    if (v->nemi > 5) textf(F_SMALL, x9, v->ty + 48, C(TC_TEXT_DIM), 0, "%d-%d of %d: level knob", first + 1, first + 5, v->nemi);
    for (int i = first; i < v->nemi && i < first + 5; i++) {
        const spec_emisig_t *e = &v->emi[i];
        char c[8][32];
        snprintf(c[0], 32, "%d", i + 1);
        snprintf(c[1], 32, "%d", e->trace + 1);
        fhz_long(c[2], 32, e->f);
        double pk = emi_dbuv(e->peak), av = emi_dbuv(e->cavg), qp = emi_dbuv(e->qp);
        snprintf(c[3], 32, "%.1f", pk);
        if (e->qp_ok) snprintf(c[4], 32, "%.1f", qp); else snprintf(c[4], 32, "n/m");
        snprintf(c[5], 32, "%.1f", av);
        double dq = e->qp_ok ? qp - e->lim_qp : pk - e->lim_qp;
        if (isnan(e->lim_qp)) snprintf(c[6], 32, "-"); else snprintf(c[6], 32, "%+.1f%s", dq, e->qp_ok ? "" : " pk");
        if (isnan(e->lim_avg)) snprintf(c[7], 32, "-"); else snprintf(c[7], 32, "%+.1f", av - e->lim_avg);
        const char *cell[8] = { c[0], c[1], c[2], c[3], c[4], c[5], c[6], c[7] };
        uint16_t t = i == v->emi_sel ? C(TC_ACCENT) : C(TC_TEXT), r = C(TC_STOP);
        uint16_t cc[8] = { t, t, t, t, e->qp_ok ? t : C(TC_TEXT_DIM), t,
                           !isnan(e->lim_qp) && dq > 0 ? r : t, !isnan(e->lim_avg) && av > e->lim_avg ? r : t };
        row(v, i - first + 1, cx, al, 8, cell, t, cc);
    }
}

/* ------------------------------------------------------------- VSA */
static void vsa_box(int x, int y, int w, int h, const char *title)
{
    graph_bg(x, y, w, h);
    rect_line(x, y, w, h, C(TC_AXIS), 256);
    text(F_SMALL, x + 4, y + 2, title, C(TC_TEXT_DIM), 0);
}

static void vsa_view(const spec_view_t *v, const spec_set_t *s)
{
    int gx = 4, gy = v->gy, gw = W - 8, gh = H - gy - FOOT_H - 2;
    int cw = (gw - 8) / 3, rh = (gh - 4) / 2;
    int sq = rh < cw ? rh : cw;
    /* panes: constellation, I/Q vector | eye, spectrum | metrics, symbols */
    int x1 = gx, x2 = gx + cw + 4, x3 = gx + 2 * (cw + 4), y1 = gy, y2 = gy + rh + 4;
    vsa_box(x1, y1, cw, rh, "Constellation");
    vsa_box(x2, y1, cw, rh, "I/Q vector");
    vsa_box(x1, y2, cw, rh, "Eye (I)");
    vsa_box(x2, y2, cw, rh, "Spectrum");
    rrect(x3, y1, gw - 2 * (cw + 4), gh, g_radius, C(TC_PANEL), 235);
    const svsa_res_t *r = &v->vsa;
    if (!v->vsa_ok || !v->vsa_sync) {
        const char *why = v->vsa_why[0] ? v->vsa_why : "waiting for a capture";
        text(F_TEXT, x1 + cw / 2, y1 + rh / 2 - 8, "not synchronised", C(TC_STOP), 1);
        text(F_SMALL, x3 + 8, y1 + 6, "No EVM and no constellation", C(TC_TEXT), 0);
        text(F_SMALL, x3 + 8, y1 + 21, "without a lock:", C(TC_TEXT), 0);
        /* wrap the reason */
        char b[100];
        snprintf(b, sizeof b, "%s", why);
        int y = y1 + 40;
        char *p = b;
        while (*p && y < y1 + gh - 16) {
            int n = (int)strlen(p), cut = n;
            while (text_w(F_SMALL, p) > gw - 2 * (cw + 4) - 16 && cut > 4) {
                cut--;
                while (cut > 0 && p[cut] != ' ') cut--;
                if (cut <= 0) { cut = n; break; }
                char keep = p[cut]; p[cut] = 0;
                int w = text_w(F_SMALL, p);
                p[cut] = keep;
                if (w <= gw - 2 * (cw + 4) - 16) break;
            }
            char keep = p[cut]; p[cut] = 0;
            text(F_SMALL, x3 + 8, y, p, C(TC_TEXT_DIM), 0);
            p[cut] = keep;
            p += cut;
            while (*p == ' ') p++;
            y += 15;
        }
    }
    if (v->vsa_ok && v->vsa_sync) {
        /* constellation: the symbols and the ideal points (rms 1: the frame is +-1.5) */
        int cx = x1 + cw / 2, cy = y1 + rh / 2 + 6, half = (sq - 24) / 2;
        dot_h(cx - half, cx + half, cy, C(TC_GRID), 256);
        dot_v(cx, cy - half, cy + half, C(TC_GRID), 256);
        double sc = half / 1.5;
        for (int i = 0; i < r->nsym; i++) {
            int x = cx + (int)lrint(r->si[i] * sc), y = cy - (int)lrint(r->sq[i] * sc);
            pblend(x, y, C(TC_CH1), 256); pblend(x + 1, y, C(TC_CH1), 128); pblend(x, y + 1, C(TC_CH1), 128);
        }
        for (int k = 0; k < r->ncon; k++) {
            int x = cx + (int)lrint(r->con_i[k] * sc), y = cy - (int)lrint(r->con_q[k] * sc);
            hline(x - 3, x + 3, y, C(TC_STOP), 256); vline(x, y - 3, y + 3, C(TC_STOP), 256);
        }
        /* vector: the corrected baseband between the symbols */
        cx = x2 + cw / 2;
        dot_h(cx - half, cx + half, cy, C(TC_GRID), 256);
        dot_v(cx, cy - half, cy + half, C(TC_GRID), 256);
        int nv = r->vec_n > 4096 ? 4096 : r->vec_n;
        for (int i = 1; i < nv; i++)
            line_aa((int)lrint((cx + r->vi[i - 1] * sc) * 16), (int)lrint((cy - r->vq[i - 1] * sc) * 16),
                    (int)lrint((cx + r->vi[i] * sc) * 16), (int)lrint((cy - r->vq[i] * sc) * 16), C(TC_CH2), 90,
                    x2 + 1, y1 + 14, x2 + cw - 2, y1 + rh - 2);
        /* eye: I over two symbols */
        int ep = 2 * r->sps_eye + 1;
        int ex0 = x1 + 8, ew = cw - 16, ey = y2 + rh / 2 + 6, eh = rh / 2 - 14;
        int ne = r->eye_n > 160 ? 160 : r->eye_n;
        for (int k = 0; k < ne; k++)
            for (int i = 1; i < ep; i++) {
                float a = r->eye_i[k * ep + i - 1], b = r->eye_i[k * ep + i];
                line_aa((ex0 + (i - 1) * ew / (ep - 1)) * 16, (int)lrint((ey - a / 1.5 * eh) * 16),
                        (ex0 + i * ew / (ep - 1)) * 16, (int)lrint((ey - b / 1.5 * eh) * 16), C(TC_CH1), 60,
                        x1 + 1, y2 + 14, x1 + cw - 2, y2 + rh - 2);
            }
        dot_v(ex0 + ew / 2, y2 + 14, y2 + rh - 2, C(TC_ACCENT), 200);
    }
    /* spectrum pane: trace 1 of the analysed channel, scaled to its own peak */
    {
        int px = x2 + 2, py = y2 + 16, pw = cw - 4, ph = rh - 18;
        float mx = 0;
        for (int i = 0; i < v->npts; i++) if (v->tr[0][i] > mx) mx = v->tr[0][i];
        if (v->tr_on[0] && mx > 0) {
            int prev = -1;
            for (int i = 0; i < pw; i++) {
                int k = i * v->npts / pw;
                double db = 10 * log10((v->tr[0][k] > 0 ? v->tr[0][k] : 1e-30) / mx);
                if (db < -80) db = -80;
                int y = py + (int)(-db / 80 * (ph - 1));
                if (prev >= 0) line_aa((px + i - 1) * 16 + 8, prev * 16, (px + i) * 16 + 8, y * 16, C(TC_CH1), 256,
                                       px, py, px + pw - 1, py + ph - 1);
                prev = y;
            }
            char a[20], b[20];
            fhz(a, sizeof a, v->f_lo); fhz(b, sizeof b, v->f_hi);
            text(F_SMALL, px + 2, py + ph - 14, a, C(TC_TEXT_DIM), 0);
            text(F_SMALL, px + pw - 2, py + ph - 14, b, C(TC_TEXT_DIM), 2);
            text(F_SMALL, px + pw - 2, py - 14, "10 dB/div", C(TC_TEXT_DIM), 2);
        }
    }
    if (!v->vsa_ok || !v->vsa_sync) return;
    /* metrics (Keysight 89600 definitions, spec_vsa.h) */
    int mx = x3 + 8, my = y1 + 6, vx = x3 + gw - 2 * (cw + 4) - 10;
    uint16_t t = C(TC_TEXT), d = C(TC_TEXT_DIM);
    char b[32];
#define MROW(name, fmt, val) do { text(F_SMALL, mx, my, name, d, 0); snprintf(b, sizeof b, fmt, val); \
                                  text(F_SMALL, vx, my, b, t, 2); my += 14; } while (0)
    MROW("EVM rms", "%.2f %%", r->evm_rms_pct);
    MROW("EVM peak", "%.2f %%", r->evm_pk_pct);
    MROW("Mag error", "%.2f %%rms", r->mag_err_rms_pct);
    MROW("Phase error", "%.2f °rms", r->phase_err_rms_deg);
    MROW("Freq error", "%.4g Hz", r->freq_err_hz);
    MROW("Clock error", "%.1f ppm", r->clock_err_ppm);
    MROW("I/Q offset", "%.1f dB", r->iq_offset_db < -150 ? -150 : r->iq_offset_db);
    MROW("SNR (MER)", "%.1f dB", r->mer_db);
    if (isnan(r->quad_err_deg)) { text(F_SMALL, mx, my, "Quad error", d, 0); text(F_SMALL, vx, my, "n/a (BPSK)", d, 2); my += 14; }
    else MROW("Quad error", "%.2f °", r->quad_err_deg);
    if (isnan(r->gain_imb_db)) { text(F_SMALL, mx, my, "Gain imbalance", d, 0); text(F_SMALL, vx, my, "n/a", d, 2); my += 14; }
    else MROW("Gain imbalance", "%.2f dB", r->gain_imb_db);
    MROW("Rho", "%.5f", r->rho);
    MROW("Symbols", "%d", r->nsym);
    MROW("Carrier", "%.7g Hz", r->fc_found);
    MROW("Analysis", "%.0f ms", v->vsa_ms);
#undef MROW
    /* the symbol table: the first decisions, as Siglent shows them */
    my += 4;
    text(F_SMALL, mx, my, "Symbols (index, hex)", d, 0);
    my += 14;
    int per = 12, lines = (y1 + gh - my - 4) / 16;
    for (int l = 0; l < lines && l * per < r->nsym; l++) {
        char ln[80];
        size_t L = (size_t)snprintf(ln, sizeof ln, "%3d ", l * per);
        for (int i = 0; i < per && l * per + i < r->nsym && L < sizeof ln - 3; i++)
            L += (size_t)snprintf(ln + L, sizeof ln - L, "%X", r->dec[l * per + i]);
        text(F_MONO, mx, my, ln, t, 0);
        my += 16;
    }
    (void)s;
}

/* ------------------------------------------------------------- the picture */
static const spec_acq_t *g_acq;
void sui_set_acq(const spec_acq_t *a);
void sui_set_acq(const spec_acq_t *a) { g_acq = a; }

void sui_render(const spec_view_t *v, const spec_set_t *s, uint16_t *out565)
{
    P = out565;
    W = v->w; H = v->h;
    graph_bg(0, 0, W, H);
    header(v, s, g_acq);
    if (s->app == APP_VSA) vsa_view(v, s);
    else if (s->app == APP_TG) { tg_view(v, s); table_bg(v); tg_table(v, s); }
    else if (s->app == APP_EMI) { emi_view(v, s); table_bg(v); emi_table(v); }
    else {
        if (s->span == 0 || s->view == VW_TIME) time_view(v, s);
        else if (s->view == VW_DENS) density_view(v, s);
        else if (s->view == VW_WF) waterfall_view(v, s);
        else spectrum_pane(v, s, v->gy, v->gh, 1);
        if (s->span > 0 && s->view != VW_TIME) freq_labels(v, s, v->gy + v->gh + 1);
        if (v->th) {
            table_bg(v);
            if (s->meas == MS_ACPR || s->meas == MS_CHP) acpr_table(v, s);
            else if (s->view == VW_PEAKS) peak_table(v, s);
            else marker_table(v, s);
        }
    }
    footer(v);
}
