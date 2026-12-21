/* meter_ui.c - the screens of the LCR meter, the impedance graph, the part
 * tester and the voltmeter (meter.c, docs/METER.md): the whole 800 x 480 LCD, in the colours of the display
 * theme in use. At the right the soft keys where phoenix's menus have them,
 * beside F1 to F5 and the page key. Only drawing: what is shown comes in
 * meter_view_t. tests/meter/ui_render.c makes pictures of it on a PC. */
#include "meter.h"
#include "brand.h"
#include "mfonts.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static fb_t g_fb;
static const uitheme_t *T;
static uint32_t K(int k) { return T->c[k]; }

/* mui.h: the receiver draws with them too */
#define card_bg    mui_card_bg
#define ink        mui_ink
#define dim        mui_dim
#define background mui_background
#define card       mui_card
#define text       mui_text
#define text_r     mui_text_r
#define text_c     mui_text_c
#define text_wrap  mui_text_wrap
#define pill       mui_pill
#define menu       mui_menu
#define mwidth     mui_mwidth
#define mtext      mui_mtext
fb_t *mui_fb(void) { return &g_fb; }
const uitheme_t *mui_theme(void) { return T; }
void mui_begin(void) { T = ui_theme(); }
uint32_t mui_k(int k) { return T->c[k]; }

int mui_open(void)
{
    T = ui_theme();
    if (g_fb.back) return 0;
    if (fb_open(&g_fb, "/dev/fb0")) return -1;
    if (g_fb.w < 800 || g_fb.h < 480) { fb_close(&g_fb); return -1; }
    return 0;
}

void mui_close(void) { if (g_fb.back) fb_close(&g_fb); }

/* the choices, as they are shown */
const double MT_LEVEL[MC_LEVELS] = { 0.2, 0.5, 1, 2, 5, 7 };
const char *const MT_FN[MF_N] = { "Auto", "C", "L", "R", "Z" };
const char *const MT_CIRC[MM_N] = { "Auto", "Series", "Parallel" };
const char *const MT_VF[VF_N] = { "DC", "AC", "DC+AC", "Off" };
const char *const MT_MODE[MT_N] = { "lcr", "volt", "sweep", "part" };
const char *const MT_TITLE[MT_N] = { "LCR Meter", "Voltmeter", "Impedance", "Part Tester" };
const char *const MT_SHOW[SH_N] = { "Z, Phase", "R, X", "C, ESR", "L, R" };
const double MT_FROM[MC_FROM] = { 20, 100, 1e3, 1e4, 1e5, 1e6 }, MT_TO[MC_TO] = { 1e3, 1e4, 1e5, 1e6, 1e7 };
const int MT_POINTS[4] = { 25, 49, 97, 193 };                /* (a multiple of 8, and one: the sweep halves its steps) */
const double MT_DRIVE[3] = { 2, 5, 7 };

/* ============================================================= names */
void mt_hz(double f, char *b, size_t n)
{
    if (f >= 999999.5) snprintf(b, n, "%.4g MHz", f / 1e6);
    else if (f >= 999.95) snprintf(b, n, "%.4g kHz", f / 1e3);
    else snprintf(b, n, "%.4g Hz", f);
}

void mt_ohm(double r, char *b, size_t n)
{
    if (r >= 1e6) snprintf(b, n, "%.5g M\xce\xa9", r / 1e6);
    else if (r >= 1e3) snprintf(b, n, "%.5g k\xce\xa9", r / 1e3);
    else snprintf(b, n, "%.5g \xce\xa9", r);
}

void mt_vdiv(int step, int probe, char *b, size_t n)
{
    double v = MC_VD[step] * probe;
    if (v < 0.9995) snprintf(b, n, "%.4g mV", v * 1e3);
    else snprintf(b, n, "%.4g V", v);
}

void mt_values(const mc_part_t *p, mt_val_t *a, mt_val_t *b)
{
    int s = p->par;
    switch (p->fn) {
    case MF_C: *a = (mt_val_t){ "", s ? "Capacitance, parallel" : "Capacitance, series", p->c, "F", -12, -3 };
               snprintf(a->name, sizeof a->name, s ? "Cp" : "Cs");
               *b = (mt_val_t){ "D", "Loss factor", p->d, "", 0, 0 }; break;
    case MF_L: *a = (mt_val_t){ "", s ? "Inductance, parallel" : "Inductance, series", p->l, "H", -9, 0 };
               snprintf(a->name, sizeof a->name, s ? "Lp" : "Ls");
               *b = (mt_val_t){ "Q", "Quality factor", p->q, "", 0, 0 }; break;
    case MF_R: *a = (mt_val_t){ "", s ? "Resistance, parallel" : "Resistance, series", p->r, "\xce\xa9", -3, 6 };
               snprintf(a->name, sizeof a->name, s ? "Rp" : "Rs");
               *b = (mt_val_t){ "X", "Reactance", p->xs, "\xce\xa9", -3, 6 }; break;
    default:   *a = (mt_val_t){ "Z", "Impedance", p->az, "\xce\xa9", -3, 6 };
               *b = (mt_val_t){ "Phase", "Phase angle", p->deg, "\xc2\xb0", 0, 0 };
    }
}

/* ================================================== the large figures */
static const mface_t *const MF[3] = { &MF_BIG, &MF_MID, &MF_SMALL };

static unsigned utf8(const char **ps)
{
    const unsigned char *p = (const unsigned char *)*ps;
    unsigned c = *p++;
    int more = c < 0x80 ? 0 : (c & 0xe0) == 0xc0 ? 1 : (c & 0xf0) == 0xe0 ? 2 : 0;
    if (more == 1) c &= 0x1f; else if (more) c &= 0x0f;
    while (more-- && (*p & 0xc0) == 0x80) c = c << 6 | (*p++ & 0x3f);
    *ps = (const char *)p;
    return c;
}

static const mglyph_t *mglyph(const mface_t *f, unsigned cp)
{
    int lo = 0, hi = f->n - 1;
    while (lo <= hi) {
        int m = (lo + hi) / 2;
        if (f->g[m].cp == cp) return &f->g[m];
        if (f->g[m].cp < cp) lo = m + 1; else hi = m - 1;
    }
    return &f->g[0];                     /* the space */
}

int mwidth(int face, const char *s)
{
    int w = 0;
    while (*s) w += mglyph(MF[face], utf8(&s))->adv;
    return w;
}

int mtext(int face, int x, int base, const char *s, uint32_t c)
{
    static const uint16_t A16[16] = { 0, 17, 34, 51, 68, 85, 102, 119, 137, 154, 171, 188, 205, 222, 239, 256 };
    const mface_t *f = MF[face];
    int x0 = x;
    while (*s) {
        const mglyph_t *g = mglyph(f, utf8(&s));
        const uint8_t *row = f->bits + g->off;
        for (int r = 0; r < g->h; r++, row += (g->w + 1) / 2)
            for (int k = 0; k < g->w; k++) {
                unsigned a = k & 1 ? row[k >> 1] & 15 : row[k >> 1] >> 4;
                if (a) fb_blend(&g_fb, x + g->x + k, base + g->y + r, c, A16[a]);
            }
        x += g->adv;
    }
    return x - x0;
}

/* ========================================================== the parts */
int text(int face, int x, int base, const char *s, uint32_t c) { return fb_atext(&g_fb, face, x, base, s, c); }
void text_r(int face, int xr, int base, const char *s, uint32_t c) { text(face, xr - fb_atext_w(face, s), base, s, c); }
void text_c(int face, int xm, int base, const char *s, uint32_t c) { text(face, xm - fb_atext_w(face, s) / 2, base, s, c); }

/* words on lines of at most w pixels; returns the next line's baseline */
int text_wrap(int face, int x, int base, int w, int dy, int lines, const char *s, uint32_t c)
{
    char b[128];
    while (*s && lines-- > 0) {
        int n = 0, cut = 0;
        while (s[n] && n < (int)sizeof b - 1) {
            b[n] = s[n]; b[n + 1] = 0;
            if (fb_atext_w(face, b) > w) break;
            n++;
            if (!s[n] || s[n] == ' ') cut = n;
        }
        if (!cut) cut = n ? n : 1;
        memcpy(b, s, (size_t)cut); b[cut] = 0;
        text(face, x, base, b, c);
        base += dy;
        s += cut;
        while (*s == ' ') s++;
    }
    return base;
}

void background(int y, int h) { fb_fill(&g_fb, 0, y, MX, h, ui_mix(K(TC_SCREEN), K(TC_BG2), 128)); }

void card(int x, int y, int w, int h)
{
    fb_rrect(&g_fb, x, y, w, h, T->radius, ui_mix(K(TC_PANEL), K(TC_PANEL_HI), 90), K(TC_PANEL), 256);
    fb_rrect_line(&g_fb, x, y, w, h, T->radius, K(TC_GRID), 150);
}
/* What stays the same from one drawing to the next, a card with its lines and
 * numbers, is kept and copied: drawing it again takes longer than the curve.
 * key: all of what it shows. plate() 1: it is on the screen again; else draw
 * it and call plate_keep() */
static struct { uint32_t *px; size_t len; int x, y, w, h; uint8_t key[512]; size_t n; } g_plate[2];
static int plate(int k, int x, int y, int w, int h, const void *key, size_t n)
{
    if (!g_plate[k].px || g_plate[k].n != n || g_plate[k].x != x || g_plate[k].y != y || g_plate[k].w != w || g_plate[k].h != h || memcmp(g_plate[k].key, key, n)) return 0;
    for (int j = 0; j < h; j++) memcpy(g_fb.back + (size_t)(y + j) * g_fb.w + x, g_plate[k].px + (size_t)j * w, (size_t)w * 4);
    return 1;
}
static void plate_keep(int k, int x, int y, int w, int h, const void *key, size_t n)
{
    size_t len = (size_t)w * h * 4;
    g_plate[k].n = 0;
    if (n > sizeof g_plate[k].key) return;
    if (g_plate[k].len < len) {
        free(g_plate[k].px);
        g_plate[k].px = malloc(len);
        g_plate[k].len = g_plate[k].px ? len : 0;
        if (!g_plate[k].px) return;
    }
    for (int j = 0; j < h; j++) memcpy(g_plate[k].px + (size_t)j * w, g_fb.back + (size_t)(y + j) * g_fb.w + x, (size_t)w * 4);
    memcpy(g_plate[k].key, key, n);
    g_plate[k].n = n; g_plate[k].x = x; g_plate[k].y = y; g_plate[k].w = w; g_plate[k].h = h;
}

uint32_t card_bg(void) { return ui_mix(K(TC_PANEL), K(TC_PANEL_HI), 45); }
uint32_t ink(int k) { return ui_readable(K(k), card_bg()); }
uint32_t dim(void) { return ui_mix(K(TC_TEXT_DIM), K(TC_TEXT), T->light ? 110 : 70); }

/* a small label with a filled ground; returns its width */
int pill(int x, int y, const char *s, uint32_t bg, int right)
{
    int w = fb_atext_w(DFACE_UI14, s) + 18;
    if (right) x -= w;
    fb_rrect(&g_fb, x, y, w, 22, 11, bg, bg, 256);
    text(DFACE_UI14, x + 9, y + 16, s, ui_luma(bg) > 130 ? 0x101418 : 0xffffff);
    return w;
}

static void chip(int x, int y, int w, const char *label, const char *value)
{
    card(x, y, w, 44);
    text(DFACE_UI12, x + 10, y + 15, label, dim());
    text(DFACE_UI18, x + 10, y + 36, value, K(TC_TEXT));
}

static void small(int x, int y, int w, const char *label, const char *num, const char *unit)
{
    card(x, y, w, 46);
    text(DFACE_UI12, x + 9, y + 15, label, dim());
    int n = text(DFACE_UI18, x + 9, y + 37, num, K(TC_TEXT));
    text(DFACE_UI14, x + 9 + n + 4, y + 37, unit, dim());
}

static void topbar(const char *title, const meter_set_t *s, const meter_view_t *v, const mc_cal_t *c)
{
    fb_vgrad(&g_fb, 0, 0, MX, 40, ui_mix(K(TC_PANEL_HI), K(TC_PANEL), 60), K(TC_PANEL));
    fb_fill(&g_fb, 0, 39, MX, 1, K(TC_ACCENT));
    brand_mark_small(&g_fb, 12, (40 - BRAND_MARK_SMALL_PX) / 2);
    text(DFACE_UI25, 20 + BRAND_MARK_SMALL_PX, 28, title, K(TC_TEXT));
    if (v->page != PG_MAIN) return;
    int x = MX - 12;
    int done = s->mode == MT_SWEEP && v->sw.state == SW_DONE && !v->hold;
    x -= pill(x, 9, done ? "DONE" : v->hold ? "HOLD" : "RUN", K(done ? TC_ACCENT : v->hold ? TC_STOP : TC_RUN), 1) + 6;
    int cal = s->mode != MT_VOLT ? c->match : c->zok[0] && c->zok[1] && v->gok[0] && v->gok[1];
    if (cal) x -= pill(x, 9, "CAL", K(TC_ACCENT), 1) + 6;
    if (s->mode == MT_LCR ? v->l.rel : s->mode == MT_VOLT && (v->v[0].rel || v->v[1].rel)) pill(x, 9, "REL", K(TC_MATH), 1);
}

/* the message at (x, y) in a box of w x h */
static void message(int x, int y, int w, int h, const meter_view_t *v)
{
    card(x, y, w, h);
    if (!v->msg[0]) return;
    uint32_t c = v->msg_kind == 1 ? K(TC_RUN) : v->msg_kind == 2 ? T->warn : v->msg_kind == 3 ? K(TC_STOP) : K(TC_ACCENT);
    fb_rrect(&g_fb, x + 10, y + 10, 4, h - 20, 2, c, c, 256);
    int one = fb_atext_w(DFACE_UI15, v->msg) <= w - 34 || h < 44;
    text_wrap(DFACE_UI15, x + 24, one ? y + h / 2 + 5 : y + h / 2 - 5, w - 34, 20, 2, v->msg, K(TC_TEXT));
}

/* ------------------------------------------------------ the drawings */
static void wire(int x0, int y0, int x1, int y1, uint32_t c, int w)
{
    int p[4] = { x0 * 16, y0 * 16, x1 * 16, y1 * 16 };
    fb_poly(&g_fb, p, 2, w, c, 256);
}
static void dot(int x, int y, uint32_t c) { fb_rrect(&g_fb, x - 4, y - 4, 9, 9, 4, c, c, 256); }

static void ground(int x, int y, uint32_t c)
{
    wire(x, y, x, y + 8, c, 32);
    wire(x - 9, y + 8, x + 9, y + 8, c, 32);
    wire(x - 6, y + 12, x + 6, y + 12, c, 28);
    wire(x - 3, y + 16, x + 3, y + 16, c, 24);
}

static void box(int x, int y, int w, const char *s, uint32_t c, int fill)
{
    uint32_t bg = card_bg();
    fb_rrect(&g_fb, x, y - 11, w, 22, 3, fill ? ui_mix(bg, c, 60) : bg, fill ? ui_mix(bg, c, 60) : bg, 256);
    fb_rrect_line(&g_fb, x, y - 11, w, 22, 3, c, 256);
    text_c(DFACE_UI14, x + w / 2, y + 5, s, ui_readable(c, bg));
}

/* Gen Out, the resistor and the part in a row; what: 0 a part, 1 open, 2 shorted */
static void circuit(int x, int y, int w, int place, const char *r, int what)
{
    uint32_t l = K(TC_TEXT), a = K(TC_ACCENT), bg = card_bg();
    int x0 = x + fb_atext_w(DFACE_UI14, "Gen") + 8, n1 = x0 + 22, bw = (w - (n1 - x) - 70) / 2, b1 = n1 + 14, n2 = b1 + bw + 12, b2 = n2 + 14, e = b2 + bw + 10;
    text(DFACE_UI14, x, y + 5, "Gen", ink(TC_TEXT));
    wire(x0, y, e, y, l, 32);
    ground(e, y, l);
    for (int k = 0; k < 2; k++) {
        int part = k != (place == MC_TOP ? 1 : 0), bx = k ? b2 : b1;
        if (!part) { box(bx, y, bw, r, l, 0); continue; }
        if (what == 0) box(bx, y, bw, "part", a, 1);
        else {
            fb_fill(&g_fb, bx, y - 12, bw, 24, bg);
            if (what == 1) {                                 /* two loose ends */
                wire(bx, y, bx + bw / 4, y, a, 32); wire(bx + bw * 3 / 4, y, bx + bw, y, a, 32);
                dot(bx + bw / 4, y, a); dot(bx + bw * 3 / 4, y, a);
            } else { wire(bx, y, bx + bw, y, a, 44); dot(bx + bw / 2, y, a); }
        }
    }
    dot(n1, y, K(TC_CH1)); dot(n2, y, K(TC_CH2));
    text_c(DFACE_UI12, n1, y - 10, "CH1", ink(TC_CH1));
    text_c(DFACE_UI12, n2, y - 10, "CH2", ink(TC_CH2));
}

/* ===================================================== the LCR meter */
static void digits(double v, int dig, int lo, int hi, char num[16], char *unit, size_t un, const char *u)
{
    char p[4];
    if (!isfinite(v) || fabs(v) > 9.9e12) { snprintf(num, 16, "\xe2\x80\x94"); snprintf(unit, un, "%s", u); return; }
    mc_fmt(v, dig, lo, hi, num, p);
    snprintf(unit, un, "%s%s", p, u);
}

static void ratio_text(double v, char *b, size_t n)          /* D and Q */
{
    double a = fabs(v);
    if (!isfinite(v) || a > 9999) snprintf(b, n, "\xe2\x80\x94");
    else snprintf(b, n, a < 1 ? "%.4f" : a < 10 ? "%.3f" : a < 100 ? "%.2f" : a < 1000 ? "%.1f" : "%.0f", v);
}

/* a loss too small to be told from none: below what */
static int below(double v, double lim, char *num, size_t n, char *u, size_t un, const char *unit)
{
    if (v >= lim) return 0;
    char b[16];
    if (*unit) { mc_fmt(lim, 2, -3, 6, b, u); snprintf(u + strlen(u), un - strlen(u), "%s", unit); }
    else { snprintf(b, sizeof b, lim < 0.1 ? "%.4f" : "%.2f", lim); u[0] = 0; }
    snprintf(num, n, "<%.14s", b);
    return 1;
}

static void second_card(int x, const char *name, const char *what, const char *num, const char *unit)
{
    card(x, 298, 318, 62);
    text(DFACE_UI25, x + 14, 328, name, ink(TC_ACCENT));
    text(DFACE_UI12, x + 14, 348, what, dim());
    int uw = *unit ? fb_atext_w(DFACE_UI25, unit) + 8 : 0;
    mtext(MID, x + 304 - uw - mwidth(MID, num), 346, num, K(TC_TEXT));
    if (uw) text_r(DFACE_UI25, x + 304, 346, unit, dim());
}

static void lcr_page(const meter_set_t *s, const meter_view_t *v, const mc_cal_t *c, int all)
{
    const lcr_view_t *l = &v->l;
    const mc_part_t *p = &l->p;
    char a[40], b[40], num[16], u[8];
    if (all) {
        static const char *const SP[3] = { "Fast", "Medium", "Slow" };
        topbar("LCR Meter", s, v, c);
        background(40, 56);
        int x = CX, w = 124;
        mt_hz(MC_F[s->freq], a, sizeof a); chip(x, 46, w, "FREQUENCY", a); x += w + 6;
        snprintf(a, sizeof a, "%g Vpp", MT_LEVEL[s->level]); chip(x, 46, w, "LEVEL", a); x += w + 6;
        mt_ohm(c->r[s->ri], a, sizeof a); chip(x, 46, w, "RESISTOR", a); x += w + 6;
        chip(x, 46, w, "CIRCUIT", MT_CIRC[s->circuit]); x += w + 6;
        chip(x, 46, CX + CW - x, "SPEED", SP[s->speed]);
    }
    background(94, 386);
    /* the value */
    mt_val_t m1, m2;
    int ok = l->st == LS_OK, dig = l->uv > 0.1 ? 3 : s->speed == 2 ? 5 : 4;
    card(CX, 96, CW, 196);
    if (ok) mt_values(p, &m1, &m2);
    else {
        mc_part_t none = { .fn = s->fn == MF_AUTO ? MF_Z : s->fn, .par = s->circuit == MM_PAR };
        mt_values(&none, &m1, &m2);
    }
    double shown = m1.v - (l->rel ? l->ref : 0);
    mtext(MID, CX + 18, 144, m1.name, ink(TC_ACCENT));
    int nw = mwidth(MID, m1.name);
    text(DFACE_UI15, CX + 18 + nw + 14, 130, m1.what, K(TC_TEXT));
    if (l->rel && ok) {
        digits(l->ref, dig, m1.lo, m1.hi, num, u, sizeof u, m1.unit);
        snprintf(a, sizeof a, "difference from %.15s %.7s", num, u);
    } else snprintf(a, sizeof a, "%s", s->fn == MF_AUTO ? (ok ? "found by itself" : l->st == LS_SMALL ? "too small" : l->st == LS_WIRING ? "no part reads like this" : "waiting for a part") : s->circuit == MM_AUTO ? "circuit chosen by itself" : "as set");
    text(DFACE_UI14, CX + 18 + nw + 14, 149, a, dim());
    if (ok) {
        if (l->uv < 0.0995) snprintf(a, sizeof a, "\xc2\xb1 %.1f %%", l->uv * 100); else if (l->uv < 1) snprintf(a, sizeof a, "\xc2\xb1 %.0f %%", l->uv * 100); else snprintf(a, sizeof a, "only a hint");
        text_r(DFACE_UI25, CX + CW - 18, 134, a, l->uv < 0.03 ? ink(TC_RUN) : l->uv < 0.1 ? ui_readable(T->warn, card_bg()) : ink(TC_STOP));
        text_r(DFACE_UI12, CX + CW - 18, 152, "estimated error", dim());
        digits(shown, dig, m1.lo, m1.hi, num, u, sizeof u, m1.unit);
        int xu = CX + CW - 130;
        mtext(BIG, xu - 12 - mwidth(BIG, num), 258, num, K(TC_TEXT));
        mtext(MID, xu, 258, u, ink(TC_ACCENT));
        if (l->rel && fabs(l->ref) > 0) { snprintf(a, sizeof a, "%+.2f %%", shown / fabs(l->ref) * 100); text_r(DFACE_UI18, CX + CW - 18, 282, a, ink(TC_MATH)); }
    } else {
        const char *t = l->st == LS_OVER ? "OL" : "\xe2\x80\x94 \xe2\x80\x94 \xe2\x80\x94";
        mtext(BIG, CX + CW / 2 - mwidth(BIG, t) / 2, 258, t, dim());
    }
    /* D or Q, and the loss resistance */
    if (!ok) strcpy(num, "\xe2\x80\x94"), u[0] = 0;
    else if (p->fn == MF_C && below(p->d, l->loss, num, sizeof num, u, sizeof u, "")) ;
    else if (p->fn == MF_L && !(p->q > 0 && p->q < 1 / l->loss)) { snprintf(num, sizeof num, ">%.0f", 1 / l->loss); u[0] = 0; }
    else if (p->fn == MF_C || p->fn == MF_L) { ratio_text(m2.v, num, sizeof num); u[0] = 0; }
    else if (p->fn == MF_Z) { snprintf(num, sizeof num, "%.2f", m2.v); strcpy(u, "\xc2\xb0"); }
    else digits(m2.v, 4, m2.lo, m2.hi, num, u, sizeof u, m2.unit);
    second_card(CX, m2.name, m2.what, num, u);
    int esr = !ok || p->fn == MF_C || p->fn == MF_L;
    if (!ok) strcpy(num, "\xe2\x80\x94"), u[0] = 0;
    else if (esr && below(p->rs, l->loss * p->az, num, sizeof num, u, sizeof u, "\xce\xa9")) ;
    else if (esr || p->fn == MF_Z) digits(p->rs, 4, -3, 6, num, u, sizeof u, "\xce\xa9");
    else { snprintf(num, sizeof num, "%.2f", p->deg); strcpy(u, "\xc2\xb0"); }
    second_card(CX + CW - 318, esr ? "ESR" : p->fn == MF_Z ? "Rs" : "Phase", esr ? "Loss, in series" : p->fn == MF_Z ? "Resistance, series" : "Phase angle", num, u);
    /* everything else */
    static const char *const N[6] = { "|Z|", "PHASE", "Rs", "Xs", "VOLTAGE", "CURRENT" };
    for (int k = 0; k < 6; k++) {
        double q = k == 0 ? p->az : k == 2 ? p->rs : k == 3 ? p->xs : k == 4 ? l->vx : l->ix;
        if (!ok) strcpy(num, "\xe2\x80\x94"), u[0] = 0;
        else if (k == 1) { snprintf(num, sizeof num, "%.2f", p->deg); strcpy(u, "\xc2\xb0"); }
        else if (k == 2 && esr && below(p->rs, l->loss * p->az, num, sizeof num, u, sizeof u, "\xce\xa9")) ;
        else digits(q, 4, k == 5 ? -6 : -3, k > 3 ? 0 : 6, num, u, sizeof u, k == 4 ? "V" : k == 5 ? "A" : "\xce\xa9");
        small(CX + k * 108, 366, k == 5 ? CW - 540 : 102, N[k], num, u);
    }
    /* the wiring, the message */
    card(CX, 418, 318, 56);
    mt_ohm(MC_R0[s->ri], b, sizeof b);
    circuit(CX + 12, 448, 286, s->place, b, 0);
    message(CX + CW - 318, 418, 318, 56, v);
}

/* ====================================================== the voltmeter */
static void volt_text(double v, double vdiv, char num[16], char u[4]) { mc_fmt_volts(v, vdiv, num, u); }

static void volt_card(int ch, int y, const meter_set_t *s, const meter_view_t *v)
{
    const volt_view_t *q = &v->v[ch];
    int fn = s->vfn[ch], on = fn != VF_OFF;
    uint32_t cc = K(ch ? TC_CH2 : TC_CH1);
    double vd = MC_VD[q->step] * v->probe[ch], full = vd * 5.04, shown = q->v - (q->rel ? q->ref : 0);
    static const char *const WHAT[VF_N] = { "mean value", "rms, without the DC part", "rms, DC and AC together", "" };
    char num[16], u[4], a[40], b[16];
    card(CX, y, CW, 178);
    fb_rrect(&g_fb, CX + 1, y + 10, 5, 158, 2, cc, cc, on ? 256 : 90);
    pill(CX + 18, y + 12, ch ? "CH2" : "CH1", on ? cc : dim(), 0);
    if (!on) { mtext(MID, CX + 18, y + 104, "OFF", dim()); text(DFACE_UI15, CX + 18, y + 132, ch ? "CH2 or F2 turns it on" : "CH1 or F1 turns it on", dim()); return; }
    int x = CX + 74;
    x += mtext(SML, x, y + 32, MT_VF[fn], K(TC_TEXT)) + 12;
    if (q->rel) { volt_text(q->ref, vd, num, u); snprintf(a, sizeof a, "difference from %.15s %.3s", num, u); } else snprintf(a, sizeof a, "%s", WHAT[fn]);
    text(DFACE_UI14, x, y + 31, a, dim());
    mt_vdiv(q->step, v->probe[ch], b, sizeof b);
    snprintf(a, sizeof a, "%s   %.15s/div   %dX", s->range ? "Range" : "Auto range", b, v->probe[ch]);
    text_r(DFACE_UI14, CX + CW - 18, y + 28, a, dim());
    /* the value */
    int xu = CX + CW - 130;
    if (q->st == LS_OVER) { mtext(BIG, xu - 12 - mwidth(BIG, "OL"), y + 108, "OL", ink(TC_STOP)); }
    else if (q->st == LS_START || !q->n) { mtext(BIG, xu - 12 - mwidth(BIG, "\xe2\x80\x94 \xe2\x80\x94"), y + 108, "\xe2\x80\x94 \xe2\x80\x94", dim()); }
    else {
        volt_text(shown, vd, num, u);
        mtext(BIG, xu - 12 - mwidth(BIG, num), y + 108, num, K(TC_TEXT));
        mtext(MID, xu, y + 108, u, ui_readable(cc, card_bg()));
    }
    /* where the value lies in the range */
    int bx = CX + 18, bw = CW - 36, mid = bx + bw / 2, n = (int)(q->v / full * bw / 2);
    if (q->st != LS_OK) n = 0;
    if (n > bw / 2) n = bw / 2;
    if (n < -bw / 2) n = -bw / 2;
    fb_rrect(&g_fb, bx, y + 119, bw, 6, 3, K(TC_GRID), K(TC_GRID), 160);
    if (n > 0) fb_rrect(&g_fb, mid, y + 119, n, 6, 2, cc, cc, 256); else if (n < 0) fb_rrect(&g_fb, mid + n, y + 119, -n, 6, 2, cc, cc, 256);
    for (int k = 0; k <= 10; k++) fb_fill(&g_fb, bx + k * (bw - 1) / 10, y + 127, 1, k % 5 ? 3 : 6, dim());
    /* the rest */
    static const char *const N[6] = { "AC rms", "Vpp", "FREQUENCY", "MIN", "MAX", "MEAN" };
    for (int k = 0; k < 6; k++) {
        int fx = bx + k * (bw / 6);
        double w = k == 0 ? (fn == VF_AC ? q->dc : q->ac) : k == 1 ? q->vpp : k == 3 ? q->lo : k == 4 ? q->hi : q->n ? q->sum / q->n : 0;
        text(DFACE_UI12, fx, y + 148, k == 0 && fn == VF_AC ? "DC" : N[k], dim());
        if (k == 2) { if (q->hz > 0) mt_hz(q->hz, a, sizeof a); else strcpy(a, "\xe2\x80\x94"); }
        else if (!q->n || (k < 2 && q->st != LS_OK)) strcpy(a, "\xe2\x80\x94");
        else { volt_text(w, k > 2 ? MC_VD[q->mstep] * v->probe[ch] : vd, num, u); snprintf(a, sizeof a, "%.15s %.3s", num, u); }
        text(DFACE_UI15, fx, y + 168, a, K(TC_TEXT));
    }
}

static void volt_page(const meter_set_t *s, const meter_view_t *v, const mc_cal_t *c, int all)
{
    char num[16], u[4];
    if (all) topbar("Voltmeter", s, v, c);
    background(40, 440);
    volt_card(0, 46, s, v);
    volt_card(1, 230, s, v);
    card(CX, 414, 210, 60);
    text(DFACE_UI12, CX + 12, 431, "CH1 \xe2\x80\x93 CH2", dim());
    if (s->vfn[0] != VF_OFF && s->vfn[0] == s->vfn[1] && v->v[0].n && v->v[1].n && v->v[0].st == LS_OK && v->v[1].st == LS_OK) {
        double a = MC_VD[v->v[0].step] * v->probe[0], b = MC_VD[v->v[1].step] * v->probe[1];
        volt_text(v->v[0].v - v->v[1].v, a > b ? a : b, num, u);
        int w = mtext(SML, CX + 12, 462, num, K(TC_TEXT));
        mtext(SML, CX + 12 + w + 6, 462, u, dim());
    } else mtext(SML, CX + 12, 462, "\xe2\x80\x94", dim());
    message(CX + 216, 414, CW - 216, 60, v);
}

/* ================================================ the impedance graph */
/* where the lines of an axis go: decades, 1-2-5, or a few even steps,
 * whichever its range needs */
static int ticks(double a, double b, double *t, int max)
{
    int n = 0;
    if (!(b > a)) return 0;
    if (a > 0 && b / a > 3) {
        static const double M[] = { 1, 2, 5 };
        int all = b / a < 150;
        for (int e = (int)floor(log10(a)); n < max; e++) {
            if (pow(10, e) > b) break;
            for (int k = 0; k < (all ? 3 : 1) && n < max; k++) { double v = M[k] * pow(10, e); if (v >= a * 0.999 && v <= b * 1.001) t[n++] = v; }
        }
        return n;
    }
    double raw = (b - a) / 5, d = pow(10, floor(log10(raw))), st = raw / d < 1.5 ? d : raw / d < 3.5 ? 2 * d : raw / d < 7.5 ? 5 * d : 10 * d;
    for (double v = ceil(a / st - 1e-6) * st; v <= b + st * 1e-6 && n < max; v += st) t[n++] = fabs(v) < st * 1e-6 ? 0 : v;
    return n;
}

/* digits: as many as the step between two lines needs */
static void tick_text(double v, double st, const char *unit, char *b, size_t n)
{
    char num[16], p[4];
    int dig = 1;
    double m = fabs(v);
    while (dig < 7 && m > 0 && fabs(v / pow(10, floor(log10(m)) - dig + 1) - rint(v / pow(10, floor(log10(m)) - dig + 1))) > 1e-3 * st / m * pow(10, dig)) dig++;
    mc_fmt(v, dig, -15 + 3, 6, num, p);
    snprintf(b, n, "%s%s%s%s", num, *unit || p[0] ? " " : "", p, unit);
}

typedef struct { int x, y, w, h; double f0, f1, a[2], b[2]; int lin[2]; } plot_t;      /* axis k from a[k] to b[k] */
#define SW_PLOT .x = CX + 62, .y = 78, .w = CW - 62 - 58, .h = 250
static int res_y(const sweep_view_t *w, int i) { return w->nres == 1 ? 450 : w->nres == 2 ? 438 + 22 * i : 433 + 17 * i; }
double mui_plot_f(const sweep_view_t *w, int x)
{
    plot_t g = { SW_PLOT };
    double t = (double)(x - g.x) / g.w;
    return w->f0 * pow(w->f1 / w->f0, t < 0 ? 0 : t > 1 ? 1 : t);
}
static int px(const plot_t *g, double f) { return (int)(16 * (g->x + log(f / g->f0) / log(g->f1 / g->f0) * g->w)); }
static int py(const plot_t *g, int k, double v)
{
    double t = g->lin[k] ? (v - g->a[k]) / (g->b[k] - g->a[k]) : log(v / g->a[k]) / log(g->b[k] / g->a[k]);
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    return (int)(16 * (g->y + g->h - t * g->h));
}

/* the two curves' values at a point; 0: there is none */
static double sw_value(const mc_pt_t *p, int show, int k)
{
    double w = 2 * M_PI * p->f;
    if (show == SH_Z) return k ? atan2(p->im, p->re) * 180 / M_PI : hypot(p->re, p->im);
    if (show == SH_RX) return k ? fabs(p->im) : p->re;
    if (k) return p->re;
    return show == SH_C ? (p->im < 0 ? -1 / (w * p->im) : 0) : p->im > 0 ? p->im / w : 0;
}

static void axis_log(const sweep_view_t *w, int show, int mask, double *a, double *b)
{
    double lo = 1e30, hi = 0;
    for (int i = 0; i < w->n; i++) for (int k = 0; k < 2; k++) {
        if (!(mask >> k & 1) || w->p[i].unc < 0 || w->p[i].own > 2) continue;
        double v = sw_value(&w->p[i], show, k);
        if (!(v > 0) || !isfinite(v)) continue;
        if (v < lo) lo = v;
        if (v > hi) hi = v;
    }
    if (!(hi > 0)) { lo = 1; hi = 1000; }
    if (hi / lo < 2) { double m = sqrt(lo * hi); lo = m / 1.5; hi = m * 1.5; }
    if (hi / lo > 1e7) lo = hi / 1e7;
    static const double M[] = { 1, 2, 5, 10 };
    double d = pow(10, floor(log10(lo * 0.93))), e = pow(10, floor(log10(hi * 1.07)));
    *a = d; *b = 10 * e;
    for (int k = 0; k < 3; k++) if (M[k] * d <= lo * 0.93) *a = M[k] * d;
    for (int k = 3; k > 0; k--) if (M[k] * e >= hi * 1.07) *b = M[k] * e;
}

/* digits that tell a point's frequency from the next one's, and one more */
static int f_digits(const sweep_view_t *w, double f, int least, int most)
{
    double step = pow(w->f1 / w->f0, 1.0 / (w->n - 1)) - 1;
    int d = (int)ceil(-log10(step)) + 1 + (f / pow(10, floor(log10(f))) < 2);
    return d < least ? least : d > most ? most : d;
}

static void sweep_page(const meter_set_t *s, const meter_view_t *v, const mc_cal_t *c, int all)
{
    const sweep_view_t *w = &v->sw;
    static int xy[2 * SW_MAX];
    char a[40], num[16], u[8];
    uint32_t col[2] = { K(TC_CH1), K(TC_CH2) }, grid = ui_mix(card_bg(), K(TC_GRID), 170);
    if (all) topbar("Impedance", s, v, c);
    if (all) background(40, 440);
    if (!w->done) {                                          /* what to connect */
        card(CX, 46, CW, 312);
        text_c(DFACE_UI25, CX + CW / 2, 92, w->state == SW_NOSIGNAL ? v->other ? "Another signal on CH1" : "No signal on CH1" : "Impedance over frequency", K(TC_TEXT));
        mt_ohm(MC_R0[s->ri], a, sizeof a);
        circuit(CX + 60, 160, CW - 120, s->place, a, 0);
        text_c(DFACE_UI15, CX + CW / 2, 236, "Gen Out to CH1 and to the resistor; CH2 between the resistor and the part;", dim());
        text_c(DFACE_UI15, CX + CW / 2, 258, "the part to ground. The same circuit as the LCR meter's.", dim());
        text_c(DFACE_UI15, CX + CW / 2, 292, "Capacitors: where they stop being one. Coils: their own resonance.", dim());
        text_c(DFACE_UI15, CX + CW / 2, 314, "Crystals, resonators, speakers, filters: every peak and dip.", dim());
    } else {
        plot_t g = { SW_PLOT, .f0 = w->f0, .f1 = w->f1 };
        static const char *const UNIT[SH_N][2] = { { "\xce\xa9", "\xc2\xb0" }, { "\xce\xa9", "\xce\xa9" }, { "F", "\xce\xa9" }, { "H", "\xce\xa9" } };
        static const char *const NAME[SH_N][2] = { { "|Z|", "Phase" }, { "R", "|X|" }, { "C", "ESR" }, { "L", "R" } };
        double t[16];
        int n, one = s->show == SH_RX;                       /* both curves on the left axis */
        axis_log(w, s->show, one ? 3 : 1, &g.a[0], &g.b[0]);
        if (s->show == SH_Z) { g.a[1] = -100; g.b[1] = 100; g.lin[1] = 1; }
        else if (one) { g.a[1] = g.a[0]; g.b[1] = g.b[0]; }
        else axis_log(w, s->show, 2, &g.a[1], &g.b[1]);
        /* the lines and their numbers */
        struct { const void *theme; plot_t g; int show; } key;
        memset(&key, 0, sizeof key);
        key.theme = T; key.g = g; key.show = s->show;
        int kept = plate(0, CX, 46, CW, 312, &key, sizeof key), wide = 0, last = -999;
        if (!kept) card(CX, 46, CW, 312);
        n = kept ? 0 : ticks(g.f0, g.f1, t, 16);
        for (int i = 0; i < n; i++) {
            int x = px(&g, t[i]) / 16;
            fb_fill(&g_fb, x, g.y, 1, g.h, grid);
            tick_text(t[i], n > 1 ? t[1] - t[0] : t[i], "Hz", a, sizeof a);
            wide = fb_atext_w(DFACE_UI12, a) / 2;
            if (x - wide < last + 8 || x + wide > CX + CW - 4) continue;
            text_c(DFACE_UI12, x, g.y + g.h + 17, a, dim());
            last = x + wide;
        }
        for (int k = 0; k < (kept ? 0 : one ? 1 : 2); k++) {
            if (k && s->show == SH_Z) { n = 5; for (int i = 0; i < 5; i++) t[i] = -90 + 45 * i; }
            else n = ticks(g.a[k], g.b[k], t, 16);
            for (int i = 0; i < n; i++) {
                int y = py(&g, k, t[i]) / 16;
                if (!k) fb_fill(&g_fb, g.x, y, g.w, 1, grid);
                if (k && s->show == SH_Z) snprintf(a, sizeof a, "%g\xc2\xb0", t[i]); else tick_text(t[i], t[i], UNIT[s->show][k], a, sizeof a);
                if (!k) text_r(DFACE_UI12, g.x - 6, y + 4, a, one ? dim() : ink(TC_CH1)); else text(DFACE_UI12, g.x + g.w + 6, y + 4, a, ink(TC_CH2));
            }
        }
        if (!kept) {
            fb_rrect_line(&g_fb, g.x, g.y, g.w + 1, g.h + 1, 0, K(TC_GRID), 256);
            int x = g.x + 2;                                 /* the legend */
            for (int k = 0; k < 2; k++) {
                fb_rrect(&g_fb, x, 60, 18, 5, 2, col[k], col[k], 256);
                x += 24 + text(DFACE_UI14, x + 24, 67, NAME[s->show][k], K(TC_TEXT)) + 20;
            }
            if (w->zoomed) text_r(DFACE_UI14, g.x + g.w, 67, "zoomed", ink(TC_ACCENT));
            plate_keep(0, CX, 46, CW, 312, &key, sizeof key);
        }
        /* resonances */
        for (int i = 0; i < w->nres; i++) {
            if (w->res[i].f < w->f0 || w->res[i].f > w->f1) continue;
            int x = px(&g, w->res[i].f) / 16;
            for (int y = g.y + 1; y < g.y + g.h; y += 7) fb_fill(&g_fb, x, y, 1, 4, K(TC_MATH));
        }
        /* the curves; where a reading is only a hint there is a gap. Faint is
         * what may be the leads' and not the part's (no Short yet), and what is
         * smaller than the error of the whole: the ESR of a capacitor at low
         * frequencies */
        for (int k = 1; k >= 0; k--) {
            int m = 0, dots = w->done <= 60, pale = 0;
            for (int i = 0; i <= w->n; i++) {
                const mc_pt_t *p = &w->p[i];
                if (i < w->n && p->unc < 0) continue;        /* (not measured yet: the line goes past it) */
                double val = i < w->n ? sw_value(p, s->show, k) : 0;
                int ok = i < w->n && p->own < MT_HINT && (g.lin[k] || val > 0);
                int faint = ok && (p->unc >= MT_HINT || (s->show != SH_Z && fabs(k == (s->show == SH_RX) ? p->im : p->re) < p->unc * hypot(p->re, p->im)));
                int x = ok ? px(&g, p->f) : 0, y = ok ? py(&g, k, val) : 0;
                if (m && ok && faint && !pale) {             /* (pale from the last good point on) */
                    if (m > 1) fb_poly(&g_fb, xy, m, 34, col[k], 256);
                    xy[0] = xy[2 * m - 2]; xy[1] = xy[2 * m - 1]; m = 1;
                }
                if (!m) pale = faint; else if (faint) pale = 1;
                if (ok) {
                    xy[2 * m] = x; xy[2 * m + 1] = y; m++;
                    if (dots) fb_rrect(&g_fb, x / 16 - 2, y / 16 - 2, 5, 5, 2, col[k], col[k], faint ? 100 : 256);
                }
                if (!ok || (pale && !faint)) {               /* a gap, the end, or good again from here on */
                    if (m > 1) fb_poly(&g_fb, xy, m, 34, col[k], pale ? 100 : 256);
                    if (ok) { xy[0] = x; xy[1] = y; m = 1; } else m = 0;
                    pale = 0;
                }
            }
        }
        /* the cursor */
        int cx = px(&g, w->p[w->cur].f) / 16;
        fb_fill(&g_fb, cx, g.y, 1, g.h, K(TC_TEXT));
        if (w->p[w->cur].unc >= 0 && w->p[w->cur].own < 5) for (int k = 0; k < 2; k++) {
            double val = sw_value(&w->p[w->cur], s->show, k);
            if (g.lin[k] || val > 0) { int y = py(&g, k, val) / 16; fb_rrect(&g_fb, cx - 5, y - 5, 11, 11, 5, K(TC_TEXT), K(TC_TEXT), 256); fb_rrect(&g_fb, cx - 3, y - 3, 7, 7, 3, col[k], col[k], 256); }
        }
    }
    /* what the cursor is on */
    const mc_pt_t *p = &w->p[w->cur];
    int there = w->done && p->unc >= 0, ok = there && p->own < 5;        /* (more: no signal at all) */
    double om = 2 * M_PI * p->f;
    for (int k = 0; k < 6; k++) {
        const char *name = k == 0 ? "CURSOR" : k == 1 ? "|Z|" : k == 2 ? "PHASE" : k == 3 ? "R" : k == 4 ? "X" : ok && p->im > 0 ? "L" : "C";
        strcpy(num, "\xe2\x80\x94"); u[0] = 0;
        if (k == 0 && w->done) digits(p->f, f_digits(w, p->f, 5, 8), 0, 6, num, u, sizeof u, "Hz");
        else if (ok && k == 2) { snprintf(num, sizeof num, "%.1f", atan2(p->im, p->re) * 180 / M_PI); strcpy(u, "\xc2\xb0"); }
        else if (ok && k == 5) { if (fabs(p->im) > p->own * hypot(p->re, p->im)) digits(p->im > 0 ? p->im / om : -1 / (om * p->im), 4, p->im > 0 ? -9 : -12, 0, num, u, sizeof u, p->im > 0 ? "H" : "F"); }
        else if (ok && k) for (int d = 4; d > 2; d--) {      /* (a minus sign and "m\xce\xa9" leave room for three) */
            digits(k == 1 ? hypot(p->re, p->im) : k == 3 ? p->re : p->im, d, -3, 6, num, u, sizeof u, "\xce\xa9");
            if (fb_atext_w(DFACE_UI18, num) + fb_atext_w(DFACE_UI14, u) + 4 < 80) break;
        }
        small(k ? CX + 38 + k * 102 : CX, 364, k ? 96 - (k == 5 ? 1 : 0) : 134, name, num, u);
    }
    /* the resonances in words, the message */
    card(CX, 416, 318, 58);
    if (!w->nres) {
        text(DFACE_UI14, CX + 14, 438, w->state == SW_DONE ? "No resonance in this range" : "Resonances are listed here", dim());
        if (there) {
            if (p->unc < MT_HINT) snprintf(a, sizeof a, "Estimated error at the cursor: %.1f %%", p->unc * 100);
            else snprintf(a, sizeof a, p->own < MT_HINT ? "At the cursor: the part with its leads" : "At the cursor only a hint");
            text(DFACE_UI14, CX + 14, 460, a, dim());
        }
    }
    for (int i = 0; i < w->nres; i++) {
        const mc_res_t *r = &w->res[i];
        int y = res_y(w, i), f = w->nres == 3 ? DFACE_UI14 : DFACE_UI15;
        text(f, CX + 14, y, r->par ? "Parallel" : "Series", ink(TC_MATH));
        digits(r->f, f_digits(w, r->f, 4, 7), 0, 6, num, u, sizeof u, "Hz"); snprintf(a, sizeof a, "%s %s", num, u); text(f, CX + 80, y, a, K(TC_TEXT));
        digits(r->z, 3, -3, 6, num, u, sizeof u, "\xce\xa9"); snprintf(a, sizeof a, "%s %s", num, u); text(f, CX + 187, y, a, K(TC_TEXT));
        if (r->q >= 1e4) snprintf(a, sizeof a, r->q > 1e6 ? "Q \xe2\x80\x94" : "Q %.0fk", r->q / 1e3); else snprintf(a, sizeof a, r->q < 10 ? "Q %.1f" : "Q %.0f", r->q);
        text(f, CX + 258, y, a, K(TC_TEXT));
    }
    message(CX + CW - 318, 416, 318, 58, v);
}

/* ==================================================== the part tester */
static void tri(int x0, int y0, int x1, int y1, int x2, int y2, uint32_t c)
{
    int p[8] = { x0 * 16, y0 * 16, x1 * 16, y1 * 16, x2 * 16, y2 * 16, x0 * 16, y0 * 16 };
    fb_poly(&g_fb, p, 4, 36, c, 256);
}

/* a diode at x, current to the right (or to the left); cut: 0 a bar, 1 a Schottky's, 2 a zener's */
static void dio_sym(int x, int y, int right, int cut, int led, uint32_t c)
{
    int s = right ? 1 : -1, b = x + 11 * s;
    tri(x - 11 * s, y - 12, x - 11 * s, y + 12, b, y, c);
    wire(b, y - 12, b, y + 12, c, 40);
    if (cut) { wire(b, y - 12, b + 5 * s, y - 12 - (cut == 2 ? 4 : 0), c, 34); wire(b, y + 12, b - 5 * s, y + 12 + (cut == 2 ? 4 : 0), c, 34); }
    if (led) for (int k = 0; k < 2; k++) { int x0 = x - 4 + 10 * k, y0 = y - 17; wire(x0, y0, x0 + 8, y0 - 9, c, 26); wire(x0 + 8, y0 - 9, x0 + 3, y0 - 8, c, 24); wire(x0 + 8, y0 - 9, x0 + 7, y0 - 4, c, 24); }
}

/* the part between the lead (left) and ground (right) */
static void symbol(const pt_two_t *t, int x, int y, int w)
{
    uint32_t c = ink(TC_ACCENT), l = K(TC_TEXT);
    int m = x + w / 2, half = 24;
    dot(x, y, K(TC_CH2));
    text(DFACE_UI12, x - 8, y - 12, "lead", ink(TC_CH2));
    text_r(DFACE_UI12, x + w + 10, y - 12, "ground", dim());
    ground(x + w, y, l);
    switch (t->kind) {
    case PK_NOTHING: wire(x, y, m - 24, y, l, 32); wire(m + 24, y, x + w, y, l, 32); dot(m - 24, y, c); dot(m + 24, y, c); return;
    case PK_SHORT: wire(x, y, x + w, y, l, 32); wire(m - 24, y, m + 24, y, c, 52); return;
    case PK_R: wire(x, y, m - 26, y, l, 32); wire(m + 26, y, x + w, y, l, 32); fb_rrect_line(&g_fb, m - 26, y - 9, 53, 19, 2, c, 256); fb_rrect_line(&g_fb, m - 25, y - 8, 51, 17, 2, c, 256); return;
    case PK_C: wire(x, y, m - 5, y, l, 32); wire(m + 5, y, x + w, y, l, 32); wire(m - 5, y - 17, m - 5, y + 17, c, 50); wire(m + 5, y - 17, m + 5, y + 17, c, 50); return;
    case PK_L: {
        wire(x, y, m - 32, y, l, 32); wire(m + 32, y, x + w, y, l, 32);
        int p[2 * 33];
        for (int k = 0; k < 4; k++) {
            for (int i = 0; i <= 12; i++) { double q = M_PI * i / 12; p[2 * i] = (int)(16 * (m - 24 + 16 * k - 8 * cos(q))); p[2 * i + 1] = (int)(16 * (y - 11 * sin(q))); }
            fb_poly(&g_fb, p, 13, 40, c, 256);
        }
        return; }
    case PK_PAIR: case PK_TVS:
        wire(x, y, m - 34, y, l, 32); wire(m + 34, y, x + w, y, l, 32);
        wire(m - 34, y - 15, m - 34, y + 15, l, 32); wire(m + 34, y - 15, m + 34, y + 15, l, 32);
        wire(m - 34, y - 15, m + 34, y - 15, l, 32); wire(m - 34, y + 15, m + 34, y + 15, l, 32);
        dio_sym(m, y - 15, 1, 0, 0, c); dio_sym(m, y + 15, 0, 0, 0, c);
        return;
    }
    wire(x, y, m - half + 12, y, l, 32); wire(m + half - 12, y, x + w, y, l, 32);
    dio_sym(m, y, !t->dir, t->kind == PK_ZENER ? 2 : t->kind == PK_DIODE && t->vf < 0.42 ? 1 : 0, t->kind == PK_LED, c);
}

/* three pins of a package seen from its flat side. name: what each one is, or what goes on it */
static void package(int x, int y, const char *const name[3], const uint32_t col[3], const char *const under[3])
{
    uint32_t l = K(TC_TEXT), body = ui_mix(card_bg(), K(TC_TEXT), 60);
    fb_rrect(&g_fb, x - 88, y, 176, 40, 8, body, body, 256);
    fb_rrect_line(&g_fb, x - 88, y, 176, 40, 8, l, 256);
    for (int k = 0; k < 3; k++) {
        int px_ = x + (k - 1) * 60;
        char n[4] = { (char)('1' + k), 0 };
        text_c(DFACE_UI18, px_, y + 27, n, ui_readable(K(TC_TEXT), body));
        wire(px_, y + 40, px_, y + 72, col[k], 48);
        if (name[k]) text_c(DFACE_UI18, px_, y + 91, name[k], ui_readable(col[k], card_bg()));
        if (under && under[k]) text_c(DFACE_UI12, px_, y + 106, under[k], dim());
    }
}

static void iv_graph(int x, int y, int w, int h, const pt_curve_t *c, double r, double vpk, const char *why)
{
    static int xy[2 * (PT_N + 1)];
    uint32_t grid = ui_mix(card_bg(), K(TC_GRID), 170);
    double vm = vpk > 2.6 ? 4 : vpk > 1.3 ? 2 : 1, im = vm / r, t[16];
    char a[24];
    struct { const void *theme; double vm, im; } key = { T, vm, im };
    int kept = plate(0, x, y, w, h, &key, sizeof key);
    if (!kept) card(x, y, w, h);
    int gx = x + 48, gy = y + 14, gw = w - 62, gh = h - 50, mx = gx + gw / 2, my = gy + gh / 2;
    int n = kept ? 0 : ticks(-vm, vm, t, 16);
    for (int i = 0; i < n; i++) {
        int p = mx + (int)lrint(t[i] / vm * gw / 2);
        fb_fill(&g_fb, p, gy, 1, gh, t[i] == 0 ? K(TC_GRID) : grid);
        snprintf(a, sizeof a, "%g", t[i]);
        text_c(DFACE_UI12, p, gy + gh + 15, a, dim());
    }
    n = kept ? 0 : ticks(-im * 1e3, im * 1e3, t, 16);
    for (int i = 0; i < n; i++) {
        int p = my - (int)lrint(t[i] / (im * 1e3) * gh / 2);
        fb_fill(&g_fb, gx, p, gw, 1, t[i] == 0 ? K(TC_GRID) : grid);
        snprintf(a, sizeof a, "%g", t[i]);
        text_r(DFACE_UI12, gx - 6, p + 4, a, dim());
    }
    if (!kept) {
        fb_rrect_line(&g_fb, gx, gy, gw + 1, gh + 1, 0, K(TC_GRID), 256);
        text_c(DFACE_UI12, gx + gw / 2, y + h - 3, "volts at the part", dim());
        text(DFACE_UI12, gx + 6, gy + 14, "mA", dim());
        plate_keep(0, x, y, w, h, &key, sizeof key);
    }
    if (!c->n) { text_c(DFACE_UI18, mx, my - 12, why, K(TC_TEXT)); return; }
    for (int b = 0; b <= PT_N; b++) {
        double v = c->v[b % PT_N] / vm, i = c->i[b % PT_N] / im;
        if (v > 1) v = 1;
        if (v < -1) v = -1;
        if (i > 1) i = 1;
        if (i < -1) i = -1;
        xy[2 * b] = (int)(16 * (mx + v * gw / 2)); xy[2 * b + 1] = (int)(16 * (my - i * gh / 2));
    }
    fb_poly(&g_fb, xy, PT_N + 1, 90, K(TC_CH1), 60);
    fb_poly(&g_fb, xy, PT_N + 1, 40, K(TC_CH1), 256);
}

/* one value under another: its name at the left, the number at the right */
static void value(int x, int y, int w, const char *name, const char *num, const char *unit, int face)
{
    text(DFACE_UI14, x, y, name, dim());
    int uw = *unit ? (face == MID ? mwidth(SML, unit) : fb_atext_w(DFACE_UI15, unit)) + 6 : 0;
    if (face == MID) { mtext(MID, x + w - uw - mwidth(MID, num), y, num, K(TC_TEXT)); if (uw) mtext(SML, x + w - uw + 6, y, unit, ink(TC_ACCENT)); }
    else { text_r(DFACE_UI18, x + w - uw, y, num, K(TC_TEXT)); if (uw) text(DFACE_UI15, x + w - uw + 6, y, unit, dim()); }
}

static void volts_at(char *b, size_t n, const char *what, double i)
{
    char num[16], p[4];
    mc_fmt(i, 2, -6, 0, num, p);
    snprintf(b, n, "%s at %s %sA", what, num, p);
}

static void two_card(const part_view_t *p, int other, int x, int y, int w)
{
    const pt_two_t *t = &p->two;
    char a[48], num[16], u[8];
    if (!p->known) {
        text_wrap(DFACE_UI25, x + 16, y + 38, w - 30, 30, 2, p->state == PS_WORK ? "Measuring\xe2\x80\xa6" : p->state == PS_NOSIGNAL ? other ? "Another signal on CH1" : "No signal on CH1" : p->state == PS_OVER ? "Too much signal" : p->state == PS_WIRING ? "Check the wiring" : "Looking\xe2\x80\xa6", K(TC_TEXT));
        return;
    }
    int yy = text_wrap(DFACE_UI25, x + 16, y + 38, w - 30, 28, 2, t->what, K(TC_TEXT));
    symbol(t, x + 34, y + 126, w - 78);
    yy = y + 206;
    if (t->kind == PK_R || t->kind == PK_C || t->kind == PK_L) {
        const mc_part_t *q = &p->rlc;
        double val = t->kind == PK_R ? q->r : t->kind == PK_C ? q->c : q->l;
        digits(val, p->unc > 0.1 ? 3 : 4, t->kind == PK_C ? -12 : t->kind == PK_L ? -9 : -3, t->kind == PK_R ? 6 : 0, num, u, sizeof u, t->kind == PK_R ? "\xce\xa9" : t->kind == PK_C ? "F" : "H");
        value(x + 16, yy, w - 32, t->kind == PK_R ? "R" : t->kind == PK_C ? "C" : "L", num, u, MID);
        if (t->kind != PK_R) {
            if (!below(p->loss, p->loss_lim, num, sizeof num, u, sizeof u, "\xce\xa9")) digits(p->loss, 3, -3, 6, num, u, sizeof u, "\xce\xa9");
            char f[16];
            mt_hz(p->loss_f, f, sizeof f);
            snprintf(a, sizeof a, "%s at %s", t->kind == PK_C ? "ESR" : "Wire and loss", f);
            value(x + 16, yy + 30, w - 32, a, num, u, SML);
        }
        mt_hz(p->f, u, sizeof u);
        snprintf(a, sizeof a, "Read at"); mt_hz(p->f, num, sizeof num);
        value(x + 16, yy + 56, w - 32, a, num, "", SML);
        snprintf(num, sizeof num, p->unc < 0.0995 ? "%.1f" : "%.0f", p->unc * 100);
        value(x + 16, yy + 82, w - 32, "Estimated error", num, "%", SML);
        return;
    }
    if (t->kind >= PK_DIODE) {
        snprintf(num, sizeof num, t->vf < 0.9995 ? "%.0f" : "%.3f", t->vf < 0.9995 ? t->vf * 1e3 : t->vf);
        volts_at(a, sizeof a, "Vf", t->iff);
        value(x + 16, yy, w - 32, a, num, t->vf < 0.9995 ? "mV" : "V", MID);
        yy += 30;
        if (t->vz > 0) {
            snprintf(num, sizeof num, "%.3f", t->vz);
            volts_at(a, sizeof a, t->kind == PK_ZENER ? "Vz" : "The other way", t->iz);
            value(x + 16, yy, w - 32, a, num, "V", SML); yy += 26;
        }
        if (t->vf01 > 0) { snprintf(num, sizeof num, "%.3f", t->vf01); value(x + 16, yy, w - 32, "Vf at 0.1 mA", num, "V", SML); yy += 26; }
        if (t->kind <= PK_ZENER) { value(x + 16, yy, w - 32, "Anode on", t->dir ? "ground" : "the lead", "", SML); yy += 24; }
    }
    if (t->note) text_wrap(DFACE_UI14, x + 16, yy + 2, w - 30, 17, 2, t->note, dim());
}

static void three_card(const meter_set_t *s, const part_view_t *p, int x, int y, int w)
{
    const pt_three_t *t = &p->tr;
    uint32_t lead = K(TC_CH2), gnd = dim(), none = ui_mix(card_bg(), K(TC_TEXT), 110), acc = ink(TC_ACCENT);
    const char *name[3] = { NULL, NULL, NULL }, *under[3] = { NULL, NULL, NULL };
    uint32_t col[3] = { none, none, none };
    char a[80], num[16], pin[3][4] = { "1", "2", "3" };
    int mx = x + w / 2;
    if (p->step <= TR_23) {
        static const int A[3] = { 0, 0, 1 }, B[3] = { 1, 2, 2 };
        snprintf(a, sizeof a, "Pins: step %d of 3", (p->step + 1) & 3);
        text(DFACE_UI25, x + 16, y + 36, a, K(TC_TEXT));
        name[A[p->step]] = "lead"; col[A[p->step]] = lead;
        name[B[p->step]] = "gnd"; col[B[p->step]] = gnd;
        package(mx, y + 56, name, col, NULL);
        snprintf(a, sizeof a, "Lead (CH2) on pin %s, ground on pin %s. Pin %s stays free.", pin[A[p->step]], pin[B[p->step]], pin[3 - A[p->step] - B[p->step]]);
        int yy = text_wrap(DFACE_UI15, x + 16, y + 190, w - 30, 20, 3, a, K(TC_TEXT));
        text_wrap(DFACE_UI14, x + 16, yy + 6, w - 30, 18, 3, p->step ? "Then push V0" : "Flat side towards you, pins down: pin 1 is at the left. Then push V0", dim());
        return;
    }
    if (p->step == TR_GAIN || p->step == TR_GAIN2) {
        text(DFACE_UI25, x + 16, y + 36, p->step == TR_GAIN ? "Gain" : "Gain, turned round", K(TC_TEXT));
        name[t->c] = "lead"; col[t->c] = lead; name[t->e] = "gnd"; col[t->e] = gnd; name[t->b] = "100k"; col[t->b] = acc;
        package(mx, y + 56, name, col, NULL);
        snprintf(a, sizeof a, "100 k\xce\xa9 between pins %s and %s.", pin[t->b < t->c ? t->b : t->c], pin[t->b < t->c ? t->c : t->b]);
        int yy = text_wrap(DFACE_UI15, x + 16, y + 186, w - 30, 20, 2, a, K(TC_TEXT));
        snprintf(a, sizeof a, "Lead (CH2) on pin %s, ground on pin %s.", pin[t->c], pin[t->e]);
        yy = text_wrap(DFACE_UI15, x + 16, yy, w - 30, 20, 2, a, K(TC_TEXT));
        text_wrap(DFACE_UI14, x + 16, yy + 6, w - 30, 18, 3, p->step == TR_GAIN ? "Then push V0. Without the resistor: push twice" : "Little gain that way: collector and emitter may be the other way round. Then push V0", dim());
        return;
    }
    if (p->step == TR_GATE || p->step == TR_GATE2) {
        int d = p->step == TR_GATE ? t->c : t->e, src = p->step == TR_GATE ? t->e : t->c;
        int hi = p->step == TR_GATE ? d : src;                /* an N channel's drain, a P channel's source is above */
        text(DFACE_UI25, x + 16, y + 36, p->step == TR_GATE ? "MOSFET: threshold" : "As a P channel", K(TC_TEXT));
        name[hi] = "lead"; col[hi] = lead; name[3 - hi - t->b] = "gnd"; col[3 - hi - t->b] = gnd;
        name[t->b] = d == hi ? "lead" : "gnd"; col[t->b] = d == hi ? lead : gnd;
        package(mx, y + 56, name, col, NULL);
        snprintf(a, sizeof a, "Pins %s and %s together on %s,", pin[t->b < d ? t->b : d], pin[t->b < d ? d : t->b], d == hi ? "the lead" : "ground");
        int yy = text_wrap(DFACE_UI15, x + 16, y + 186, w - 30, 20, 2, a, K(TC_TEXT));
        snprintf(a, sizeof a, "pin %s on %s.", pin[src], d == hi ? "ground" : "the lead");
        yy = text_wrap(DFACE_UI15, x + 16, yy, w - 30, 20, 2, a, K(TC_TEXT));
        text(DFACE_UI14, x + 16, yy + 6, "Then push V0", dim());
        return;
    }
    /* what it is */
    static const char *const TITLE[P3_N] = { "Nothing found", "NPN transistor", "PNP transistor", "MOSFET", "JFET, N channel", "JFET, P channel", "Two diodes", "Two diodes in a row",
                                             "Diode", "Potentiometer", "Short circuit", "MOSFET, charged", "Not a part it knows" };
    const char *ti = TITLE[t->kind];
    if (t->kind == P3_MOS) ti = p->vth > 0 ? "MOSFET, N channel" : p->vth < 0 ? "MOSFET, P channel" : "MOSFET";
    text(DFACE_UI25, x + 16, y + 36, ti, K(TC_TEXT));
    int bjt = t->kind == P3_NPN || t->kind == P3_PNP, mos = t->kind == P3_MOS, jf = t->kind == P3_JFET_N || t->kind == P3_JFET_P;
    if (bjt) { name[t->b] = "B"; name[t->c] = "C"; name[t->e] = "E"; under[t->b] = "base"; under[t->c] = "collector"; under[t->e] = "emitter"; }
    if (mos) { name[t->b] = "G"; name[t->c] = "D"; name[t->e] = "S"; under[t->b] = "gate"; under[t->c] = "drain"; under[t->e] = "source"; }
    if (jf) { name[t->b] = "G"; under[t->b] = "gate"; for (int k = 0; k < 3; k++) if (k != t->b) name[k] = "D/S"; }
    if (t->kind == P3_POT) { name[t->b] = "W"; under[t->b] = "wiper"; }
    if (t->kind == P3_CHAIN) { name[t->e] = "A"; name[t->c] = "K"; name[t->b] = "mid"; }
    if (t->kind == P3_DUAL) { name[t->b] = "com"; under[t->b] = "common"; }
    for (int k = 0; k < 3; k++) if (name[k]) col[k] = k == t->b ? acc : K(TC_TEXT);
    package(mx, y + 50, name, col, under);
    int yy = y + 212;
    if (bjt) {
        if (p->hfe > 0) { snprintf(num, sizeof num, p->hfe < 9.95 ? "%.1f" : "%.0f", p->hfe); volts_at(a, sizeof a, "Gain (hFE)", p->ic); value(x + 16, yy, w - 32, a, num, "", MID); }
        else value(x + 16, yy, w - 32, "Gain (hFE)", "not measured", "", SML);
        snprintf(num, sizeof num, "%.0f", t->v[0] * 1e3); value(x + 16, yy + 28, w - 32, "Base to emitter", num, "mV", SML);
        snprintf(num, sizeof num, "%.0f", t->v[1] * 1e3); value(x + 16, yy + 54, w - 32, "Base to collector", num, "mV", SML);
        text_wrap(DFACE_UI14, x + 16, yy + 78, w - 30, 17, 2, t->damper ? "With a diode from emitter to collector" : p->guess ? "C and E are a guess, and two diodes look the same" : p->hfe < 20 ? "Little gain: old, broken, or a power type" : "", dim());
    } else if (mos) {
        if (p->vth != 0) { snprintf(num, sizeof num, "%.2f", p->vth); value(x + 16, yy, w - 32, "Vgs(th)", num, "V", MID); }
        else value(x + 16, yy, w - 32, "Vgs at 0.25 mA", "> 3", "V", SML);
        snprintf(num, sizeof num, "%.0f", t->v[0] * 1e3); value(x + 16, yy + 28, w - 32, "Body diode", num, "mV", SML);
        text_wrap(DFACE_UI14, x + 16, yy + 54, w - 30, 17, 3, p->vth != 0 ? "Read at 0.25 mA, with the gate on the drain" : "Pins as of an N channel; of a P channel D and S change places", dim());
    } else if (jf || t->kind == P3_POT) {
        char u[8];
        digits(t->ohm, 3, -3, 6, num, u, sizeof u, "\xce\xa9");
        value(x + 16, yy, w - 32, jf ? "Channel, gate free" : "End to end", num, u, MID);
        if (jf) { snprintf(num, sizeof num, "%.0f", t->v[0] * 1e3); value(x + 16, yy + 28, w - 32, "Gate diode", num, "mV", SML); }
    } else if (t->kind == P3_DUAL || t->kind == P3_CHAIN) {
        for (int k = 0; k < 2; k++) { snprintf(num, sizeof num, "%.0f", t->v[k] * 1e3); value(x + 16, yy + 26 * k, w - 32, k ? "The other one" : "One diode", num, "mV", SML); }
    } else text_wrap(DFACE_UI15, x + 16, yy, w - 30, 20, 4, t->kind == P3_CHARGED ? "Its gate holds a charge and keeps it on. Touch all three pins together, then test again." : t->kind == P3_NOTHING ? "Are the pins connected? A MOSFET has a diode, a transistor two." : t->kind == P3_SHORT ? "All three pins are connected with each other: broken." : "Test its pins two at a time with Test: Part.", dim());
    (void)s;
}

static void part_page(const meter_set_t *s, const meter_view_t *v, const mc_cal_t *c, int all)
{
    const part_view_t *p = &v->pt;
    char a[40];
    if (all) { topbar("Part Tester", s, v, c); background(40, 440); }
    iv_graph(CX, 46, 340, 364, &p->c, c->r[s->ri], MT_DRIVE[s->drive] / 2, p->state == PS_NOSIGNAL ? v->other ? "Another signal on CH1" : "No signal on CH1" : p->state == PS_OVER ? "Too much signal" : p->state == PS_WIRING ? "Check the wiring" : "Waiting\xe2\x80\xa6");
    /* (everything two_card() and three_card() look at) */
    struct { const void *theme; int three, state, known, step, guess, other; pt_two_t two; mc_part_t rlc; pt_three_t tr; double f, unc, loss, hfe, ic, vth; } key;
    memset(&key, 0, sizeof key);
    key.theme = T; key.three = p->three; key.state = p->state; key.known = p->known; key.step = p->step; key.guess = p->guess; key.other = v->other;
    key.two = p->two; key.rlc = p->rlc; key.tr = p->tr; key.f = p->f; key.unc = p->unc; key.loss = p->loss; key.hfe = p->hfe; key.ic = p->ic; key.vth = p->vth;
    if (!plate(1, CX + 346, 46, CW - 346, 364, &key, sizeof key)) {
        card(CX + 346, 46, CW - 346, 364);
        if (p->three) three_card(s, p, CX + 346, 46, CW - 346); else two_card(p, v->other, CX + 346, 46, CW - 346);
        plate_keep(1, CX + 346, 46, CW - 346, 364, &key, sizeof key);
    }
    if (all) {
        card(CX, 416, 318, 58);
        mt_ohm(MC_R0[s->ri], a, sizeof a);
        circuit(CX + 12, 448, 286, MC_GND, a, 0);
    }
    message(CX + CW - 318, 416, 318, 58, v);
}

/* ======================================================= calibration */
static void cal_row(int y, const char *name, const char *what, int state, const char *res)
{
    card(CX, y, CW, 50);
    uint32_t c = state == 2 ? K(TC_RUN) : state ? T->warn : dim();
    fb_rrect_line(&g_fb, CX + 14, y + 15, 20, 20, 10, c, 256);
    if (state == 2) {
        int p[6] = { (CX + 19) * 16, (y + 25) * 16, (CX + 23) * 16, (y + 29) * 16, (CX + 30) * 16, (y + 20) * 16 };
        fb_poly(&g_fb, p, 3, 36, c, 256);
    } else if (state) fb_rrect(&g_fb, CX + 20, y + 21, 8, 8, 4, c, c, 256);
    text(DFACE_UI18, CX + 48, y + 22, name, K(TC_TEXT));
    text(DFACE_UI14, CX + 48, y + 41, what, dim());
    text_r(DFACE_UI15, CX + CW - 16, y + 31, res, state == 2 ? ink(TC_RUN) : dim());
}

static void cal_page(const meter_set_t *s, const meter_view_t *v, const mc_cal_t *c)
{
    char a[40], b[24], r[48];
    if (v->probe[1] > 1) snprintf(a, sizeof a, "Calibrate with Probes %dX", v->probe[1]);
    topbar(v->probe[1] > 1 ? a : "Calibrate", s, v, c);
    background(40, 440);
    int y = 46;
    if (v->has_gen) {
        double g = 1, d = 0;
        if (c->match) { mc_diff(c, 6, &g, &d); snprintf(r, sizeof r, "CH2 %+.1f %%, %+.0f ps", (g - 1) * 100, d * 1e12); } else strcpy(r, "not done");
        cal_row(y, "Channels", "How CH2 differs from CH1: size and time. Both on Gen Out", c->match ? 2 : 0, r); y += 55;
        int n = 0;
        for (int k = 0; k < MC_NR; k++) n += c->rok[k];
        snprintf(r, sizeof r, "%d of %d set", n, MC_NR);
        cal_row(y, "Resistors", "Type in what a multimeter shows for each known resistor", n == MC_NR ? 2 : n ? 1 : 0, r); y += 55;
        mt_ohm(MC_R0[s->ri], b, sizeof b);
        snprintf(a, sizeof a, "For %.20s, part %s", b, s->place == MC_TOP ? "at CH1" : "to GND");
        for (int k = 0; k < 2; k++) {
            int ok = k ? c->ok_s[s->place][s->ri] : c->ok_o[s->place][s->ri];
            char t[96];
            snprintf(t, sizeof t, "%s: %s", a, k ? "the two leads touch each other" : "nothing between the two leads");
            cal_row(y, k ? "Short" : "Open", t, ok ? 2 : 0, ok ? "done" : "not done"); y += 55;
        }
    }
    cal_row(y, "Zero", "Voltmeter: each probe tip on its own ground clip", c->zok[0] && c->zok[1] ? 2 : 0, c->zok[0] && c->zok[1] ? "done" : "not done"); y += 55;
    for (int k = 0; k < 2; k++, y += 55)
        cal_row(y, k ? "CH2 Gain" : "CH1 Gain", "Voltmeter: a DC voltage that a multimeter measures too", v->gok[k] ? 2 : 0, v->gok[k] ? "done" : "not done");
    if (v->msg[0] && y < 440) message(CX, y, CW, 474 - y, v);
}

static const char *const WZ_TITLE[WZ_N] = { "Channel Differences", "Open", "Short", "Resistor Values", "Voltmeter Zero", "Voltmeter Gain", "Clear All" };

static void leads(int x, int y, const char *name, uint32_t c) { box(x, y, 64, name, c, 1); wire(x + 64, y, x + 150, y, c, 32); }

static void wiz_drawing(const meter_set_t *s, const meter_view_t *v, int y)
{
    uint32_t l = K(TC_TEXT), a = K(TC_ACCENT);
    int x = CX + 24;
    char r[24];
    card(CX, y, CW, 116);
    switch (v->w.kind) {
    case WZ_CHANNELS:
        box(x + 30, y + 58, 84, "Gen Out", a, 1);
        wire(x + 114, y + 58, x + 260, y + 58, l, 32);
        wire(x + 260, y + 30, x + 260, y + 86, l, 32);
        wire(x + 260, y + 30, x + 420, y + 30, K(TC_CH1), 32); wire(x + 260, y + 86, x + 420, y + 86, K(TC_CH2), 32);
        dot(x + 260, y + 58, l);
        box(x + 420, y + 30, 64, "CH1", K(TC_CH1), 1); box(x + 420, y + 86, 64, "CH2", K(TC_CH2), 1);
        text(DFACE_UI14, x + 280, y + 63, "the same cables, grounds connected", dim());
        break;
    case WZ_OPEN: case WZ_SHORT:
        mt_ohm(MC_R0[s->ri], r, sizeof r);
        circuit(x + 20, y + 58, 550, s->place, r, v->w.kind == WZ_OPEN ? 1 : 2);
        break;
    case WZ_ZERO:
        for (int c = 0; c < 2; c++) {
            int yy = y + 22 + c * 48;
            uint32_t k = K(c ? TC_CH2 : TC_CH1);
            leads(x + 120, yy, c ? "CH2" : "CH1", k);
            wire(x + 270, yy, x + 340, yy, k, 32); dot(x + 340, yy, l);
            wire(x + 340, yy, x + 340, yy + 12, l, 32); ground(x + 340, yy + 8, l);
            text(DFACE_UI14, x + 366, yy + 5, "tip on its ground clip", dim());
        }
        break;
    case WZ_GAIN: {
        uint32_t k = K(v->w.ch ? TC_CH2 : TC_CH1);
        box(x + 20, y + 40, 130, v->has_gen ? "Gen Out: 3 V DC" : "DC voltage", a, 1);
        wire(x + 150, y + 40, x + 440, y + 40, l, 32);
        box(x + 440, y + 40, 64, v->w.ch ? "CH2" : "CH1", k, 1);
        dot(x + 290, y + 40, l);
        wire(x + 290, y + 40, x + 290, y + 66, l, 32);
        box(x + 235, y + 77, 110, "multimeter", l, 0);
        text(DFACE_UI14, x + 360, y + 82, "all grounds connected", dim());
        break; }
    case WZ_RES:
        mt_ohm(MC_R0[v->w.ch], r, sizeof r);
        wire(x + 190, y + 58, x + 410, y + 58, l, 32);
        box(x + 250, y + 58, 100, r, a, 1);
        dot(x + 190, y + 58, l); dot(x + 410, y + 58, l);
        text_c(DFACE_UI14, x + 300, y + 96, "multimeter on both ends, the resistor alone", dim());
        break;
    default:
        text_c(DFACE_UI18, CX + CW / 2, y + 64, "The meter's own calibration is deleted", K(TC_TEXT));
    }
}

static void steps(const char *const *t, int y)
{
    char n[12];
    for (int k = 0; t[k]; k++) {
        snprintf(n, sizeof n, "%d", k + 1);
        fb_rrect(&g_fb, CX + 16, y - 15, 20, 20, 10, K(TC_ACCENT), K(TC_ACCENT), 256);
        text_c(DFACE_UI14, CX + 26, y, n, ui_luma(K(TC_ACCENT)) > 130 ? 0x101418 : 0xffffff);
        y = text_wrap(DFACE_UI18, CX + 48, y, CW - 66, 21, 2, t[k], K(TC_TEXT)) + 9;
    }
}

static void key_line(const char *a, const char *b)
{
    card(CX, 436, CW, 38);
    int x = CX + 14;
    x += pill(x, 444, "V0 push", K(TC_RUN), 0) + 8;
    x += text(DFACE_UI15, x, 460, a, K(TC_TEXT)) + 28;
    x += pill(x, 444, "MENU", K(TC_STOP), 0) + 8;
    text(DFACE_UI15, x, 460, b, K(TC_TEXT));
}

/* the number with the digit the knob turns underlined */
static void edit_number(double v, double step, const char *unit, int y)
{
    char b[24];
    int dec = step < 0.00999 ? 3 : step < 0.0999 ? 2 : step < 0.999 ? 1 : 0;
    if (!strcmp(unit, "V")) dec = 3; else if (dec < 2) dec = v < 1000 ? 2 : v < 10000 ? 1 : 0;
    snprintf(b, sizeof b, "%.*f", dec, v);
    int w = mwidth(BIG, b), uw = mwidth(MID, unit), x = CX + CW / 2 - (w + 14 + uw) / 2;
    mtext(BIG, x, y, b, K(TC_TEXT));
    mtext(MID, x + w + 14, y, unit, ink(TC_ACCENT));
    int n = (int)strlen(b), place = (int)lrint(log10(step)), dot_at = dec ? n - dec - 1 : n;
    int i = place >= 0 ? dot_at - 1 - place : dot_at - place;
    if (i >= 0 && i < n && b[i] != '-') {
        char t[24];
        memcpy(t, b, (size_t)i); t[i] = 0;
        int x0 = x + mwidth(BIG, t);
        t[0] = b[i]; t[1] = 0;
        fb_rrect(&g_fb, x0 + 5, y + 9, mwidth(BIG, t) - 10, 5, 2, K(TC_ACCENT), K(TC_ACCENT), 256);
    }
}

static void wiz_page(const meter_set_t *s, const meter_view_t *v, const mc_cal_t *c)
{
    const wiz_t *w = &v->w;
    char t[80], r[24];
    if (w->kind == WZ_GAIN) snprintf(t, sizeof t, "CH%d Gain", w->ch + 1); else snprintf(t, sizeof t, "%s", WZ_TITLE[w->kind]);
    topbar(t, s, v, c);
    background(40, 440);
    if (w->state == WS_DONE) {
        card(CX, 46, CW, 382);
        for (int k = 0; k < w->nline; k++) {
            char b[72], *p = b;
            snprintf(b, sizeof b, "%s", w->line[k]);
            int y = 78 + k * 31 + (k ? 6 : 0);
            if (k && strchr(b, '\t')) fb_fill(&g_fb, CX + 16, y + 9, CW - 32, 1, ui_mix(card_bg(), K(TC_GRID), 140));
            for (int col = 0; p && col < 3; col++) {
                char *e = strchr(p, '\t');
                if (e) *e = 0;
                text(k ? DFACE_UI18 : DFACE_UI14, CX + 20 + col * 190, y, p, k ? K(TC_TEXT) : dim());
                p = e ? e + 1 : NULL;
            }
        }
        key_line("save", "discard");
        return;
    }
    wiz_drawing(s, v, 46);
    card(CX, 168, CW, 260);
    if (w->state == WS_EDIT) {
        if (w->kind == WZ_RES) {
            mt_ohm(MC_R0[w->ch], r, sizeof r);
            snprintf(t, sizeof t, "The %s resistor, as your multimeter shows it", r);
        } else snprintf(t, sizeof t, "What does the multimeter show now? CH%d reads this:", w->ch + 1);
        text_c(DFACE_UI18, CX + CW / 2, 200, t, K(TC_TEXT));
        edit_number(w->val, w->step, w->kind == WZ_RES ? "\xce\xa9" : "V", 310);
        text_c(DFACE_UI15, CX + CW / 2, 360, "V0 turns the marked digit, F1 and F2 move the mark", dim());
        if (w->kind == WZ_RES) {
            text_c(DFACE_UI15, CX + CW / 2, 384, c->rok[w->ch] ? "This one is set" : "This one is not set yet", dim());
        }
        if (v->msg[0] && v->msg_kind > 1) text_c(DFACE_UI15, CX + CW / 2, 414, v->msg, ui_readable(T->warn, card_bg()));
        else if (v->msg[0]) text_c(DFACE_UI15, CX + CW / 2, 414, v->msg, ink(TC_RUN));
        key_line(w->kind == WZ_RES ? "save" : "go on", w->kind == WZ_RES ? "back" : "cancel");
        return;
    }
    if (w->state == WS_RUN) {
        int bw = CW - 80, n = w->total > 0 ? w->done * bw / w->total : 0;
        if (w->kind == WZ_GAIN && w->total == 1) n = 0;
        text_c(DFACE_UI25, CX + CW / 2, 252, "Measuring\xe2\x80\xa6", K(TC_TEXT));
        fb_rrect(&g_fb, CX + 40, 282, bw, 14, 7, K(TC_GRID), K(TC_GRID), 200);
        if (n > 8) fb_rrect(&g_fb, CX + 40, 282, n, 14, 7, K(TC_ACCENT), K(TC_ACCENT), 256);
        text_c(DFACE_UI18, CX + CW / 2, 328, w->now, dim());
        card(CX, 436, CW, 38);
        int x = CX + 14;
        x += pill(x, 444, "MENU", K(TC_STOP), 0) + 8;
        text(DFACE_UI15, x, 460, "cancel", K(TC_TEXT));
        return;
    }
    if (w->state == WS_FAIL) {
        text_c(DFACE_UI25, CX + CW / 2, 236, "It did not work", ink(TC_STOP));
        text_wrap(DFACE_UI18, CX + 40, 280, CW - 80, 24, 4, w->line[0], K(TC_TEXT));
        key_line("back to the steps", "cancel");
        return;
    }
    static const char *const T_CH[] = { "Take the resistor and the part away.", "Put CH1 and CH2 on Gen Out, both with the cables you measure with.",
                                        "Set Probes in the menu as the switch on the probes; a plain cable is 1X.", "Start. It takes one to two minutes.", NULL };
    static const char *const T_O[] = { "Build the circuit with this resistor, without a part.", "Leave the two leads where the part comes, not touching.", "Start. It takes about 20 seconds.", NULL };
    static const char *const T_O1[] = { "Do Open once with Part To GND, with any resistor: it measures CH2's input.", "Build the circuit with this resistor, without a part.", "Leave the two leads where the part comes, not touching.", "Start. It takes about 20 seconds.", NULL };
    static const char *const T_S[] = { "Do Open first.", "Clip the two leads for the part onto each other.", "Start. It takes about 20 seconds.", NULL };
    static const char *const T_Z[] = { "Take CH1 and CH2 off every circuit.", "Put each tip on its own ground clip. A cable: centre to shield.", "Start. It takes about half a minute.", NULL };
    static const char *const T_G[] = { "Do Channels and Zero first.", "Put this channel and a multimeter on Gen Out (3 V DC comes out).", "Start, then type in what the multimeter shows.", NULL };
    static const char *const T_G0[] = { "Do Zero first.", "Put this channel and a multimeter on a steady DC voltage: a battery, a supply.", "Start, then type in what the multimeter shows.", NULL };
    static const char *const T_C[] = { "Channels, Resistors, Open, Short, Zero and Gain are forgotten.", "The scope's own calibration is not touched.", NULL };
    const char *const *tt = w->kind == WZ_CHANNELS ? T_CH : w->kind == WZ_OPEN ? (s->place == MC_TOP && mc_open_gnd(c, s->ri) < 0 ? T_O1 : T_O) : w->kind == WZ_SHORT ? T_S : w->kind == WZ_ZERO ? T_Z
                          : w->kind == WZ_GAIN ? (v->has_gen ? T_G : T_G0) : T_C;
    steps(tt, 204);
    key_line(w->kind == WZ_CLEAR ? "delete" : "start", "cancel");
}

/* ======================================================= the soft keys */
static const int KEY_Y[MENU_ITEMS] = { 39, 122, 205, 288, 371 };
#define LIST_W 150
#define LIST_X (MX - LIST_W - 4)
static int list_y(const menu_t *m)                           /* where the open list starts */
{
    int h = m->nlist * 30 + 12, y = KEY_Y[m->sel] + 36 - h / 2;
    return y < 44 ? 44 : y + h > 474 ? 474 - h : y;
}

int mui_list_box(const menu_t *m, int *x, int *y, int *w, int *h)
{
    if (m->sel < 0 || !m->nlist) return 0;
    *x = LIST_X; *y = list_y(m); *w = LIST_W; *h = m->nlist * 30 + 12;
    return 1;
}

void menu(const menu_t *m)
{
    fb_vgrad(&g_fb, MX, 0, 800 - MX, 480, ui_mix(K(TC_PANEL), K(TC_PANEL_HI), 60), K(TC_PANEL));
    fb_fill(&g_fb, MX, 0, 1, 480, K(TC_GRID));
    text_c(DFACE_UI15, MX + 67, 25, m->title, ink(TC_ACCENT));
    for (int i = 0; i < MENU_ITEMS; i++) {
        int x = MX + 7, w = 800 - MX - 13, y = KEY_Y[i], sel = i == m->sel;
        if (!m->it[i].on) continue;
        fb_rrect(&g_fb, x, y, w, 72, T->radius, ui_mix(K(TC_PANEL_HI), K(TC_TEXT), 14), K(TC_PANEL_HI), 256);
        fb_rrect_line(&g_fb, x, y, w, 72, T->radius, K(sel ? TC_ACCENT : TC_GRID), 256);
        uint32_t bg = K(TC_PANEL_HI);
        if (!m->it[i].value[0]) { text_c(fb_atext_w(DFACE_UI18, m->it[i].label) > w - 14 ? DFACE_UI15 : DFACE_UI18, x + w / 2, y + 42, m->it[i].label, ui_readable(K(TC_TEXT), bg)); continue; }
        text_c(DFACE_UI14, x + w / 2, y + 24, m->it[i].label, ui_readable(ui_mix(K(TC_TEXT_DIM), K(TC_TEXT), 120), bg));
        if (m->it[i].action) { text_c(DFACE_UI15, x + w / 2, y + 52, m->it[i].value, ui_readable(K(strncmp(m->it[i].value, "done", 4) ? TC_TEXT_DIM : TC_RUN), bg)); continue; }
        fb_rrect(&g_fb, x + 8, y + 34, w - 16, 28, 4, K(TC_FIELD), K(TC_FIELD), 256);
        text_c(fb_atext_w(DFACE_UI18, m->it[i].value) > w - 24 ? DFACE_UI15 : DFACE_UI18, x + w / 2, y + 54, m->it[i].value, K(TC_FIELD_TEXT));
    }
    text_c(DFACE_UI14, MX + 67, 467, m->page, ink(TC_TEXT));
    if (m->sel < 0 || !m->nlist) return;
    /* the open list, beside its key */
    int h = m->nlist * 30 + 12, w = LIST_W, x = LIST_X, y = list_y(m);
    fb_rrect(&g_fb, x + 4, y + 5, w, h, T->radius, 0, 0, 90);
    fb_rrect(&g_fb, x, y, w, h, T->radius, K(TC_PANEL_HI), K(TC_PANEL), 256);
    fb_rrect_line(&g_fb, x, y, w, h, T->radius, K(TC_ACCENT), 256);
    for (int k = 0; k < m->nlist; k++) {
        int yy = y + 6 + k * 30;
        if (k == m->cur) fb_rrect(&g_fb, x + 6, yy, w - 12, 30, 4, K(TC_FIELD), K(TC_FIELD), 256);
        text(DFACE_UI18, x + 16, yy + 21, m->list[k], k == m->cur ? K(TC_FIELD_TEXT) : K(TC_TEXT));
    }
}

/* ================================================================ all */
void mui_draw(const meter_set_t *s, const meter_view_t *v, const mc_cal_t *c, int all)
{
    static int was_list;
    if (!g_fb.back) return;
    T = ui_theme();
    if (v->m.sel >= 0 || was_list || v->page != PG_MAIN) all = 1;
    was_list = v->m.sel >= 0;
    if (v->page == PG_WIZ) wiz_page(s, v, c);
    else if (v->page == PG_CAL) cal_page(s, v, c);
    else if (s->mode == MT_LCR) lcr_page(s, v, c, all);
    else if (s->mode == MT_SWEEP) sweep_page(s, v, c, all);
    else if (s->mode == MT_PART) part_page(s, v, c, all);
    else volt_page(s, v, c, all);
    if (all) { menu(&v->m); fb_flush(&g_fb); }
    else if (s->mode == MT_LCR) fb_flush_rows(&g_fb, 94, 386);
    else fb_flush_rows(&g_fb, 40, 440);
}

/* what a click finds: MS_*, named in the order they lie over each other */
void mui_spots(mouse_t *m, const meter_set_t *s, const meter_view_t *v)
{
    const menu_t *q = &v->m;
    mouse_clear(m);
    if (v->page == PG_WIZ) {
        int run = v->w.state == WS_RUN;                      /* (its only key is MENU, at the left) */
        if (!run) mouse_spot(m, CX, 436, CW / 2 - 60, 38, MS_PUSH);
        mouse_spot(m, run ? CX : CX + CW / 2 - 60, 436, CW / 2 + 60, 38, MS_MENU);
    } else if (v->page == PG_MAIN && s->mode == MT_PART && v->pt.three) mouse_spot(m, 0, 40, MX, 440, MS_PUSH);
    else if (v->page == PG_MAIN && s->mode == MT_SWEEP && v->sw.done) {
        plot_t g = { SW_PLOT };
        mouse_spot(m, g.x - 12, g.y - 8, g.w + 24, g.h + 16, MS_PLOT);
        for (int i = 0; i < v->sw.nres; i++) mouse_spot(m, CX, res_y(&v->sw, i) - 14, 318, 18, MS_RES + i);
    }
    if (v->page == PG_CAL) for (int i = v->has_gen ? 0 : 4; i < 7; i++) mouse_spot(m, CX, 46 + 55 * (v->has_gen ? i : i - 4), CW, 50, MS_CAL + i);
    else if (v->page == PG_MAIN && s->mode == MT_LCR) {
        mouse_spot(m, CX, 96, CW, 196, MS_CARD);
        for (int i = 0; i < 5; i++) mouse_spot(m, CX + 130 * i, 46, i < 4 ? 124 : CW - 520, 44, MS_CARD + 1 + i);
    } else if (v->page == PG_MAIN && s->mode == MT_VOLT) for (int i = 0; i < 2; i++) mouse_spot(m, CX, i ? 230 : 46, CW, 178, MS_CARD + i);
    mui_menu_spots(m, q);
}

void mui_menu_spots(mouse_t *m, const menu_t *q)
{
    for (int i = 0; i < MENU_ITEMS; i++) if (q->it[i].on) mouse_spot(m, MX, KEY_Y[i] - 3, 800 - MX, 78, MS_KEY + i);
    if (q->page[0]) mouse_spot(m, MX, 446, 800 - MX, 34, MS_PAGE);
    if (q->sel < 0 || !q->nlist) return;
    mouse_spot(m, 0, 0, MX, 480, MS_OUT);
    for (int k = 0; k < q->nlist; k++) mouse_spot(m, LIST_X, list_y(q) + 6 + k * 30, LIST_W, 30, MS_LIST + k);
}

void mui_status(const char *s)
{
    if (!g_fb.back) return;
    T = ui_theme();
    fb_fill(&g_fb, 0, 0, g_fb.w, g_fb.h, ui_mix(K(TC_SCREEN), K(TC_BG2), 128));
    int w = fb_atext_w(DFACE_UI25, s) + 60;
    card(400 - w / 2, 205, w, 70);
    text_c(DFACE_UI25, 400, 248, s, K(TC_TEXT));
    fb_flush(&g_fb);
}
