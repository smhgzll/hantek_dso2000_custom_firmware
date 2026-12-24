/* saver_draw.c - the pictures of the screen savers (docs/SCREENSAVER.md).
 *
 * Every face is drawn once and kept: the background (bg), the background with
 * what moves seldom (mid) and, where something passes behind the letters, the
 * letters as a layer of their own (fg). A frame puts back only the places
 * where something moved, draws that and sends just those places to the LCD:
 * tiles of 8 x 8 pixels that were marked. So the snow costs a few percent of
 * the processor, though the picture is a large one. No photographs, no
 * pictures from elsewhere: all of it is drawn here, with vg.c.
 *
 * Only drawing; tests/saver/render.c makes pictures of it on a PC. */
#include "saver.h"
#include "vg.h"
#include "ui.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define W 800
#define H 480
#define TW (W / 8)
#define TH (H / 8)
#define EMSP "  "
#define WX_FROM "Open-Meteo.com"                    /* its licence, CC BY 4.0, wants the name shown */
#define DEG "\xc2\xb0"
#define DOT " \xc2\xb7 "

const char *const SV_ID[SV_N + 1] = { "flip", "dial", "weather", "winter", "scope", "mix" };
const char *const SV_NAME[SV_N + 1] = { "Flip Clock", "Metal Dial", "Weather", "Winter", "Scope Clock", "Mix" };
static const char *const DAY[7] = { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday" };
static const char *const MON[12] = { "January", "February", "March", "April", "May", "June", "July", "August", "September",
                                     "October", "November", "December" };

static fb_t *F;
static int g_face = -1;
static uint32_t *bg, *mid, *fg;
static uint8_t g_dirty[TH][TW], g_fgt[TH][TW];
static sv_now_t N;                                  /* what the picture shows */
static uint32_t g_seed;
int sv_pixels;

static int rnd(int n) { return (int)(vg_rand(&g_seed) % (uint32_t)n); }
static int clampi(int v, int a, int b) { return v < a ? a : v > b ? b : v; }

/* ================================================================ tiles */
static void mark(int x, int y, int w, int h)
{
    int x0 = clampi(x, 0, W) >> 3, x1 = (clampi(x + w, 0, W) + 7) >> 3;
    int y0 = clampi(y, 0, H) >> 3, y1 = (clampi(y + h, 0, H) + 7) >> 3;
    if (x1 <= x0) return;
    for (int j = y0; j < y1; j++) memset(&g_dirty[j][x0], 1, (size_t)(x1 - x0));
}
static int any_mark(void) { return memchr(g_dirty, 1, sizeof g_dirty) != NULL; }

/* the marked places as they are without what moves */
static void restore(const uint32_t *from)
{
    for (int j = 0; j < TH; j++)
        for (int i = 0; i < TW; i++) {
            if (!g_dirty[j][i]) continue;
            int k = i;
            while (k < TW && g_dirty[j][k]) k++;
            for (int y = j * 8; y < j * 8 + 8; y++) memcpy(F->back + (long)y * W + i * 8, from + (long)y * W + i * 8, (size_t)(k - i) * 32);
            i = k;
        }
}

static uint32_t *g_hint;                            /* the line at the bottom: a layer */
static int g_hint_on;
#define HX 130
#define HY 446
#define HW 540
#define HH 30

static void over(int x, int y, int w, const uint32_t *l)
{
    uint32_t *d = F->back + (long)y * W + x;
    for (int i = 0; i < w; i++) {
        uint32_t t = l[i];
        if (!t) continue;
        d[i] = t >> 24 == 255 ? t & 0xffffff : vg_over(d[i], t);
    }
}

/* the letters over it, and all of that to the LCD */
static void show(void)
{
    sv_pixels = 0;
    for (int j = 0; j < TH; j++)
        for (int i = 0; i < TW; i++) {
            if (!g_dirty[j][i]) continue;
            int k = i;
            for (; k < TW && g_dirty[j][k]; k++)
                if (fg && g_fgt[j][k])
                    for (int y = j * 8; y < j * 8 + 8; y++) over(k * 8, y, 8, fg + (long)y * W + k * 8);
            if (g_hint_on && j * 8 + 8 > HY && j * 8 < HY + HH && i * 8 < HX + HW && k * 8 > HX)
                for (int y = j * 8; y < j * 8 + 8; y++) {
                    int a = i * 8 < HX ? HX : i * 8, b = k * 8 > HX + HW ? HX + HW : k * 8;
                    if (y >= HY && y < HY + HH) over(a, y, b - a, g_hint + (long)(y - HY) * HW + a - HX);
                }
            fb_flush_part(F, i * 8, j * 8, (k - i) * 8, 8);
            sv_pixels += (k - i) * 64;
            i = k;
        }
    memset(g_dirty, 0, sizeof g_dirty);
}

/* where the layer of letters has something */
static void fg_tiles(void)
{
    for (int j = 0; j < TH; j++)
        for (int i = 0; i < TW; i++) {
            uint32_t any = 0;
            for (int y = j * 8; y < j * 8 + 8; y++) for (int x = i * 8; x < i * 8 + 8; x++) any |= fg[(long)y * W + x];
            g_fgt[j][i] = any != 0;
        }
}

void sv_hint(const char *t)
{
    if (!g_hint && !(g_hint = malloc(HW * HH * 4))) return;
    if (!t) { if (g_hint_on) mark(HX, HY, HW, HH); g_hint_on = 0; return; }
    vg_t v;
    memset(g_hint, 0, HW * HH * 4);
    vg_on(&v, g_hint, HW, HH, VG_LAYER);
    int w = vg_text_w(VF_MEDIUM, V(15), t) + V(36);
    vg_new(); vg_rrect(V(HW / 2) - w / 2, 0, w, V(HH), V(15)); vg_fill(&v, vg_solid(0x000000, 170));
    vg_text_c(&v, VF_MEDIUM, V(15), V(HW / 2), V(20.5), t, 0xffffff, 235);
    g_hint_on = 1;
    mark(HX, HY, HW, HH);
}

/* ============================================================ the pieces */
static uint32_t lum(uint32_t c, int f)              /* f: 256 = as it is */
{
    int r = (int)(c >> 16 & 255) * f >> 8, g = (int)(c >> 8 & 255) * f >> 8, b = (int)(c & 255) * f >> 8;
    return (uint32_t)(r > 255 ? 255 : r) << 16 | (uint32_t)(g > 255 ? 255 : g) << 8 | (uint32_t)(b > 255 ? 255 : b);
}
static uint32_t shift(uint32_t c, int d)
{
    return (uint32_t)clampi((int)(c >> 16 & 255) + d, 0, 255) << 16 | (uint32_t)clampi((int)(c >> 8 & 255) + d, 0, 255) << 8 |
           (uint32_t)clampi((int)(c & 255) + d, 0, 255);
}

/* a light that fades out all around */
static void glow(vg_t *v, int cx, int cy, int rx, int ry, uint32_t c, int a)
{
    const vg_stop_t s[4] = { { 0, c, 256 }, { 70, c, 140 }, { 150, c, 44 }, { 256, c, 0 } };
    vg_new(); vg_ellipse(cx, cy, rx, ry);
    vg_fill(v, vg_radial(cx, cy, rx, ry, s, 4, a));
}

/* metal, brushed from left to right: streaks over what is there */
static void brushed(uint32_t *px, int w, int h, int stride, int much)
{
    for (int y = 0; y < h; y++) {
        int row = rnd(2 * much + 1) - much, s = 0;
        uint32_t *p = px + (long)y * stride;
        for (int x = 0; x < w; x++) {
            s += ((rnd(2 * much + 1) - much) * 16 - s) >> 3;
            uint32_t a = p[x] & 0xff000000u;
            if (stride == w && !a && px != bg) continue;       /* (a layer: nothing there) */
            p[x] = a | shift(p[x] & 0xffffff, (row + (s >> 2)) / 2);
        }
    }
}

static void screw(vg_t *v, int cx, int cy, int r, int turn)
{
    const vg_stop_t rim[2] = { { 0, 0x0a0b0c, 256 }, { 256, 0x5e646b, 256 } }, top[2] = { { 0, 0xa9b0b7, 256 }, { 256, 0x4c5157, 256 } };
    vg_new(); vg_ellipse(cx, cy, r + V(1.6), r + V(1.6)); vg_fill(v, vg_linear(cx, cy - r, cx, cy + r, rim, 2, 256));
    vg_new(); vg_ellipse(cx, cy, r, r); vg_fill(v, vg_linear(cx - r, cy - r, cx + r, cy + r, top, 2, 256));
    int dx = (int)((int64_t)vg_cos(turn * 64) * r * 5 / 7 >> 16), dy = (int)((int64_t)vg_sin(turn * 64) * r * 5 / 7 >> 16);
    vg_new(); vg_rod(cx - dx, cy - dy, cx + dx, cy + dy, V(1.8), V(1.8)); vg_fill(v, vg_solid(0x1c1e21, 256));
}

/* the clock's figures */
static int hour_of(const sv_now_t *n) { return n->h12 ? (n->h % 12 ? n->h % 12 : 12) : n->h; }
static void hhmm(const sv_now_t *n, char *b, size_t len)
{
    if (!n->clock) snprintf(b, len, "--:--");
    else snprintf(b, len, n->h12 ? "%d:%02d" : "%02d:%02d", hour_of(n) % 100, n->m % 100);
}
static int degrees(const sv_now_t *n, int t10)      /* rounded, in the unit of the settings */
{
    int v = n->fahr ? t10 * 9 / 5 + 320 : t10;
    return v >= 0 ? (v + 5) / 10 : -((-v + 5) / 10);
}
static void temp_text(const sv_now_t *n, int t10, char *b, size_t len, const char *unit)
{
    int d = degrees(n, t10);
    snprintf(b, len, "%s%d" DEG "%s", d < 0 ? "\xe2\x88\x92" : "", abs(d) % 1000, unit);
}
static const char *tunit(const sv_now_t *n) { return n->fahr ? "F" : "C"; }

/* days until the 1st of January; year's length by the rule */
static int days_left(const sv_now_t *n)
{
    static const int BEFORE[12] = { 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334 };
    int leap = (n->year % 4 == 0 && n->year % 100) || n->year % 400 == 0;
    return 365 + leap - (BEFORE[(n->mon + 11) % 12] + (leap && n->mon > 2) + n->day) + 1;
}

/* the moon's age, 0 .. 255 of its round (0 new, 128 full): from the new moon of 2000-01-06 18:14 */
static int moon_age(const sv_now_t *n)
{
    int y = n->year, m = n->mon, a = (14 - m) / 12, yy = y + 4800 - a, mm = m + 12 * a - 3;
    long jd = n->day + (153L * mm + 2) / 5 + 365L * yy + yy / 4 - yy / 100 + yy / 400 - 32045;
    long hours = (jd - 2451550L) * 24 + n->h - 6;            /* since 2000-01-06 18 h */
    long round = 708734;                                      /* 29.530589 days in 1/1000 h */
    long long r = ((long long)hours * 1000) % round;
    if (r < 0) r += round;
    return (int)(r * 256 / round);
}

static void moon(vg_t *v, int cx, int cy, int r, int age)
{
    glow(v, cx, cy, r * 4, r * 4, 0xbcd0ff, 70);
    vg_new(); vg_ellipse(cx, cy, r, r); vg_fill(v, vg_solid(0x2a3450, 150));
    /* the lit side: half of the circle and half an ellipse */
    int c = vg_cos(age * 360 * 64 / 256), lit_right = age < 128;
    int e = (int)((int64_t)r * c >> 16);                      /* > 0: a crescent */
    int k = (int)((int64_t)r * 36195 >> 16), ke = (int)((int64_t)e * 36195 >> 16), sgn = lit_right ? 1 : -1;
    if (age > 4 && age < 252) {
        vg_new();
        vg_move(cx, cy - r);
        vg_cubic(cx + sgn * k, cy - r, cx + sgn * r, cy - k, cx + sgn * r, cy);
        vg_cubic(cx + sgn * r, cy + k, cx + sgn * k, cy + r, cx, cy + r);
        vg_cubic(cx + sgn * ke, cy + r, cx + sgn * e, cy + k, cx + sgn * e, cy);
        vg_cubic(cx + sgn * e, cy - k, cx + sgn * ke, cy - r, cx, cy - r);
        vg_close();
        const vg_stop_t s[3] = { { 0, 0xffffff, 256 }, { 160, 0xf4f1e4, 256 }, { 256, 0xcfd0cc, 256 } };
        vg_fill(v, vg_radial(cx - r / 4, cy - r / 4, r * 3 / 2, r * 3 / 2, s, 3, 256));
        static const int8_t SEA[5][3] = { { -30, -25, 24 }, { 22, -34, 15 }, { 26, 12, 20 }, { -14, 30, 16 }, { -48, 14, 11 } };
        for (int i = 0; i < 5; i++) {
            int x = SEA[i][0] * r / 100, q = SEA[i][2] * r / 100;
            if (e > 0 ? sgn * x - q < e : sgn * x - q < e) continue;         /* (only where it is lit) */
            vg_new(); vg_ellipse(cx + x, cy + SEA[i][1] * r / 100, q, q); vg_fill(v, vg_solid(0xb9bcc0, 110));
        }
    }
}

static void stars(vg_t *v, int n, int y1, int a)
{
    for (int i = 0; i < n; i++) {
        int x = rnd(W << 8), y = rnd(y1 << 8), r = V(0.55) + rnd(V(0.75)), b = a * (90 + rnd(166)) >> 8;
        static const uint32_t C[4] = { 0xffffff, 0xcfe0ff, 0xfff0d0, 0xffffff };
        uint32_t c = C[rnd(4)];
        b = b * (y1 * 256 - y / 2) / (y1 * 256);
        vg_new(); vg_ellipse(x, y, r, r); vg_fill(v, vg_solid(c, b));
        if (r > V(1.15)) glow(v, x, y, V(6), V(6), c, b / 3);
    }
}

/* the ground: a wavy line from left to right, everything below it filled */
static void hill(vg_t *v, int base, int up, int wave, int phase, const vg_paint_t *p)
{
    vg_new();
    vg_move(V(-4), V(H + 4));
    for (int x = -4; x <= W + 8; x += 8) {
        int a = (x * 360 * 64 / wave) + phase * 64;
        int y = V(base) - (int)((int64_t)vg_sin(a) * V(up) >> 16) - (int)((int64_t)vg_sin(a * 5 / 2 + 1700) * V(up) / 4 >> 16);
        vg_line(V(x), y);
    }
    vg_line(V(W + 8), V(H + 4));
    vg_close();
    vg_fill(v, p);
}
static int hill_y(int base, int up, int wave, int phase, int x)
{
    int a = (x * 360 * 64 / wave) + phase * 64;
    return (V(base) - (int)((int64_t)vg_sin(a) * V(up) >> 16) - (int)((int64_t)vg_sin(a * 5 / 2 + 1700) * V(up) / 4 >> 16)) >> 8;
}

/* ================================================================== snow
 * and rain: what falls */
#define DROPS 200
typedef struct { int x, y, vx, vy, k, sway, px, py; } drop_t;     /* 1/16 pixel, per 50 ms; px, py: where it was drawn */
static drop_t D[DROPS];
static int Dn, D_rain;
#define FLAKES 6                                    /* sizes */
#define FM 13                                       /* a flake's picture: FM x FM, at 4 x 4 places between the pixels */
static uint8_t (*g_flake)[4][4][FM * FM];

static int flakes_make(void)
{
    if (g_flake) return 0;
    if (!(g_flake = malloc(FLAKES * sizeof *g_flake))) return -1;
    static const int R[FLAKES] = { V(0.8), V(1.15), V(1.6), V(2.2), V(3.0), V(4.2) };
    for (int k = 0; k < FLAKES; k++)
        for (int j = 0; j < 4; j++) for (int i = 0; i < 4; i++) {
            uint8_t a[FM * FM], b[FM * FM];
            int c = FM / 2 * 256 + 128, soft = k > 3 ? 5 : 6;
            vg_new(); vg_ellipse(c + (i - 2) * 64 + 32, c + (j - 2) * 64 + 32, R[k], R[k]); vg_mask(a, FM, FM);
            vg_new(); vg_ellipse(c + (i - 2) * 64 + 32, c + (j - 2) * 64 + 32, R[k] * soft / 8, R[k] * soft / 8); vg_mask(b, FM, FM);
            for (int q = 0; q < FM * FM; q++) g_flake[k][j][i][q] = (uint8_t)((a[q] + b[q]) / 2);     /* a soft edge */
        }
    return 0;
}

static void drop_new(drop_t *d, int anywhere)
{
    d->x = rnd(W * 16 + 1600) - 800;
    d->y = anywhere ? rnd(H * 16) : -rnd(500) - 100;
    if (D_rain) {
        d->k = rnd(3);
        d->vy = 300 + d->k * 70 + rnd(50);
        d->vx = -d->vy / 7;
    } else {
        int q = rnd(100);
        d->k = q < 28 ? 0 : q < 52 ? 1 : q < 72 ? 2 : q < 87 ? 3 : q < 96 ? 4 : 5;
        d->vy = 9 + d->k * 6 + rnd(7);
        d->vx = rnd(5) - 2;
    }
    d->sway = rnd(360);
    d->px = -1000;
}

static int falls(int n, int rain)
{
    if (!rain && flakes_make()) return -1;
    Dn = n > DROPS ? DROPS : n;
    D_rain = rain;
    for (int i = 0; i < Dn; i++) drop_new(&D[i], 1);
    return 0;
}

/* steps of 50 ms since the last frame: the snow is as fast when the processor cannot draw 20 frames a second */
static int64_t g_fall_ms;
static int fall_steps(int64_t ms)
{
    int k = (int)((ms - g_fall_ms + 25) / 50);
    if (k < 0 || k > 8 || !g_fall_ms) k = 1;
    g_fall_ms = ms;
    return k;
}

static void falls_step(int wind, int k)             /* where they were and where they are now is marked */
{
    int r = FM / 2 + 1;
    for (int i = 0; i < Dn; i++) {
        drop_t *d = &D[i];
        if (D_rain) mark(d->px - 4, d->py, 6, 22); else mark(d->px - r, d->py - r, 2 * r, 2 * r);
        for (int q = 0; q < k; q++) {
            d->x += d->vx + wind * (d->k + 2) / 4;
            if (!D_rain) { d->sway = (d->sway + 3 + (i & 3)) % 360; d->x += vg_sin(d->sway * 64) * (d->k + 2) >> 17; }
            d->y += d->vy;
        }
        if (d->y > (H + 12) * 16) drop_new(d, 0);
        if (d->x < -900) d->x += W * 16 + 1700;
        if (d->x > W * 16 + 900) d->x -= W * 16 + 1700;
        d->px = d->x >> 4; d->py = d->y >> 4;
        if (D_rain) mark(d->px - 4, d->py, 6, 22); else mark(d->px - r, d->py - r, 2 * r, 2 * r);
    }
}

static void falls_draw(uint32_t c, int a)
{
    for (int i = 0; i < Dn; i++) {
        const drop_t *d = &D[i];
        if (D_rain) {
            /* a streak: 1 pixel wide, leaning, fading towards its upper end */
            int n = 13 + d->k * 4;
            for (int j = 0; j < n; j++) {
                int y = d->py + j, x = ((d->x << 4) - j * 256 / 7 + 0) >> 8;
                if (y < 0 || y >= H || x < 0 || x + 1 >= W) continue;
                int f = ((d->x << 4) - j * 256 / 7) & 255, al = a * (60 + d->k * 50) * (j + 3) / (n * 256);
                uint32_t *p = F->back + (long)y * W + x;
                p[0] = vg_mix_fast(p[0], c, (unsigned)(al * (256 - f) >> 8));
                p[1] = vg_mix_fast(p[1], c, (unsigned)(al * f >> 8));
            }
            continue;
        }
        const uint8_t *m = g_flake[d->k][(d->y & 15) >> 2][(d->x & 15) >> 2];
        int r = d->k < 2 ? 2 : d->k < 4 ? 4 : 6, x0 = d->px - FM / 2, y0 = d->py - FM / 2;
        int al = a * (d->k == 5 ? 150 : 170 + d->k * 20) >> 8;
        for (int j = FM / 2 - r; j <= FM / 2 + r; j++) {
            int y = y0 + j;
            if (y < 0 || y >= H) continue;
            for (int k = FM / 2 - r; k <= FM / 2 + r; k++) {
                int q = m[j * FM + k], x = x0 + k;
                if (!q || x < 0 || x >= W) continue;
                uint32_t *p = F->back + (long)y * W + x;
                *p = vg_mix_fast(*p, c, (unsigned)(q * al) >> 8);
            }
        }
    }
}

/* =========================================================== 1 the flaps */
#define FC 4                                        /* the large ones */
#define FS 14                                       /* the small ones below */
#define FT (FC + FS)
#define CW1 164
#define CH1 236
#define CW2 41
#define CH2 60
#define FLIP_MS 430
typedef struct { int x, y, w, h; char c, to; int64_t t0; int drawn; } flap_t;    /* t0 > 0: it is falling */
static flap_t P[FT];
static struct { int big; char c; uint32_t used; uint32_t *px; } A[40];              /* the cards that were drawn */
static uint32_t A_tick;

/* a card with a figure on it: metal, the slit in the middle */
static void card_art(uint32_t *px, int w, int h, char c)
{
    vg_t v;
    int big = w > 100, r = big ? V(13) : V(5);
    memset(px, 0, (size_t)w * h * 4);
    vg_on(&v, px, w, h, VG_LAYER);
    const vg_stop_t body[6] = { { 0, 0x6b727a, 256 }, { 10, 0x565c64, 256 }, { 127, 0x363a40, 256 }, { 129, 0x2b2e33, 256 },
                                { 236, 0x474c53, 256 }, { 256, 0x3a3e44, 256 } };
    vg_new(); vg_rrect(0, 0, V(w), V(h), r); vg_fill(&v, vg_linear(0, 0, 0, V(h), body, 6, 256));
    brushed(px, w, h, w, big ? 9 : 6);
    v.layer = VG_ATOP;
    /* a gleam that runs across */
    const vg_stop_t g[3] = { { 0, 0xffffff, 0 }, { 128, 0xffffff, 26 }, { 256, 0xffffff, 0 } };
    vg_new(); vg_rect(0, 0, V(w), V(h)); vg_fill(&v, vg_linear(V(w * 0.1), 0, V(w * 0.9), V(h * 0.55), g, 3, 256));
    /* light on the edges */
    vg_new(); vg_rect(r, 0, V(w) - 2 * r, V(1)); vg_fill(&v, vg_solid(0xffffff, 90));
    vg_new(); vg_rect(r, V(h - 1), V(w) - 2 * r, V(1)); vg_fill(&v, vg_solid(0x000000, 120));
    char t[2] = { c, 0 };
    if (c != ' ') {
        const char *s = c == '*' ? DEG : c == '-' ? "\xe2\x88\x92" : t;
        int size = big ? V(222) : V(48), base = V(h / 2) + vg_cap(VF_BOLD, size) / 2 - (c == '-' ? size / 15 : 0);
        int x = (V(w) - vg_text_w(VF_BOLD, size, s)) / 2;
        const vg_stop_t ink[4] = { { 0, 0xfffdf6, 256 }, { 126, 0xe9e5da, 256 }, { 130, 0xd4d0c5, 256 }, { 256, 0xf3efe4, 256 } };
        vg_new(); vg_letters(VF_BOLD, size, x, base + (big ? V(3) : V(1)), s); vg_fill(&v, vg_solid(0x000000, 120));
        vg_new(); vg_letters(VF_BOLD, size, x, base, s); vg_fill(&v, vg_linear(0, V(h * 0.14), 0, V(h * 0.86), ink, 4, 256));
    }
    /* the slit, and the shadow under the upper half */
    int m = V(h / 2), t1 = big ? V(3) : V(1.5);
    const vg_stop_t sh[2] = { { 0, 0x000000, 110 }, { 256, 0x000000, 0 } };
    vg_new(); vg_rect(0, m, V(w), V(h / 14)); vg_fill(&v, vg_linear(0, m, 0, m + V(h / 14), sh, 2, 256));
    vg_new(); vg_rect(0, m - t1 / 2, V(w), t1); vg_fill(&v, vg_solid(0x08090a, 256));
    vg_new(); vg_rect(0, m + t1 / 2, V(w), V(1)); vg_fill(&v, vg_solid(0xffffff, big ? 46 : 30));
}

static const uint32_t *art(int big, char c)
{
    int n = (int)(sizeof A / sizeof A[0]), old = -1;
    for (int i = 0; i < n; i++) if (A[i].px && A[i].big == big && A[i].c == c) { A[i].used = ++A_tick; return A[i].px; }
    int have = 0;
    for (int i = 0; i < n; i++) have += A[i].px && A[i].big == big;
    if (have < (big ? 10 : 30)) for (int i = 0; i < n && old < 0; i++) if (!A[i].px) old = i;
    if (old < 0) for (int i = 0; i < n; i++) if (A[i].px && A[i].big == big && (old < 0 || A[i].used < A[old].used)) old = i;
    if (old < 0) return NULL;
    if (!A[old].px && !(A[old].px = malloc((size_t)(big ? CW1 * CH1 : CW2 * CH2) * 4))) return NULL;
    A[old].big = big; A[old].c = c; A[old].used = ++A_tick;
    card_art(A[old].px, big ? CW1 : CW2, big ? CH1 : CH2, c);
    return A[old].px;
}

/* rows y0 .. y1 of a card onto the picture, dark: 256 = as it is */
static void card_rows(uint32_t *to, const flap_t *f, const uint32_t *px, int y0, int y1, int shade0, int shade1)
{
    for (int y = y0; y < y1; y++) {
        uint32_t *d = to + (long)(f->y + y) * W + f->x;
        const uint32_t *s = px + (long)y * f->w;
        int k = shade0 + (shade1 - shade0) * (y - y0) / (y1 - y0);
        for (int x = 0; x < f->w; x++) {
            uint32_t t = s[x];
            if (!(t >> 24)) continue;
            if (k < 256) t = (t & 0xff000000u) | (((t & 0xff00ff) * (unsigned)k) >> 8 & 0xff00ff) | (((t & 0xff00) * (unsigned)k) >> 8 & 0xff00);
            d[x] = t >> 24 == 255 ? t & 0xffffff : vg_over(d[x], t);
        }
    }
}

/* the leaf that falls: its far edge comes towards the eye and looks wider */
static void leaf(const flap_t *f, const uint32_t *px, int up, int c, int s)
{
    int half = f->h / 2, n = half * c >> 16, light = 256 - (s * (up ? 120 : 84) >> 16);
    if (n < 1) n = 1;
    for (int j = 0; j < n; j++) {
        int far = j * 256 / n;                              /* 0 at the hinge */
        int y = up ? f->y + half - 1 - j : f->y + half + j;
        const uint32_t *q = px + (long)(up ? half - 1 - j * half / n : half + j * half / n) * f->w;
        int more = (int)(((int64_t)s * f->w * far / 256 * 5 / 100) >> 16), w = f->w + 2 * more, k = light + (up ? 0 : far * (256 - light) / 512);
        uint32_t *d = F->back + (long)y * W + f->x - more;
        int step = (f->w << 12) / w, u = step / 2;
        for (int x = 0; x < w; x++, u += step) {
            uint32_t t = q[u >> 12];
            if (!(t >> 24)) continue;
            t = (t & 0xff000000u) | (((t & 0xff00ff) * (unsigned)k) >> 8 & 0xff00ff) | (((t & 0xff00) * (unsigned)k) >> 8 & 0xff00);
            d[x] = t >> 24 == 255 ? t & 0xffffff : vg_over(d[x], t);
        }
    }
    /* its edge catches the light */
    int e = up ? f->y + half - n : f->y + half + n - 1, more = (int)(((int64_t)s * f->w * 5 / 100) >> 16);
    uint32_t *d = F->back + (long)e * W + f->x - more;
    for (int x = f->w > 100 ? 8 : 3; x < f->w + 2 * more - (f->w > 100 ? 8 : 3); x++) d[x] = vg_mix_fast(d[x], 0xffffff, (unsigned)(20 + (s >> 10)));
}

static void flap_want(char *b)                      /* FT characters */
{
    char t[16];
    int h = hour_of(&N);
    memset(b, ' ', FT);
    if (N.clock) { b[0] = h > 9 ? (char)('0' + h / 10) : N.h12 ? ' ' : '0'; b[1] = (char)('0' + h % 10); b[2] = (char)('0' + N.m / 10); b[3] = (char)('0' + N.m % 10); }
    else memset(b, '-', 4);
    if (N.clock) {
        for (int i = 0; i < 3; i++) { b[4 + i] = (char)(DAY[N.wd][i] & ~32); b[9 + i] = (char)(MON[N.mon - 1][i] & ~32); }
        b[7] = N.day > 9 ? (char)('0' + N.day / 10) : ' '; b[8] = (char)('0' + N.day % 10);
        b[16] = (char)('0' + N.s / 10); b[17] = (char)('0' + N.s % 10);
    }
    if (N.wx) {                                     /* "  8*", " -5*", "-12*", " 85*" */
        snprintf(t, sizeof t, "%3d*", clampi(degrees(&N, N.w.temp), -99, 999));
        memcpy(b + 12, t, 4);
    } else if (N.clock) { snprintf(t, sizeof t, "%4d", N.year % 10000); memcpy(b + 12, t, 4); }
}

static void flip_text(uint32_t *px)                 /* the plate under the small ones */
{
    vg_t v;
    char a[96], t[16];
    vg_on(&v, px, W, H, VG_FLAT);
    a[0] = 0;
    if (N.note[0]) snprintf(a, sizeof a, "%s", N.note);
    else if (N.wx) {
        temp_text(&N, N.w.feels, t, sizeof t, "");
        snprintf(a, sizeof a, "%.30s" DOT "%s" DOT "feels %s" DOT WX_FROM, N.w.city, wx_kind(N.w.code).text, t);
    }
    if (a[0]) {                                     /* engraved */
        vg_text_c(&v, VF_MEDIUM, V(17), V(400), V(434), a, 0xffffff, 40);
        vg_text_c(&v, VF_MEDIUM, V(17), V(400), V(433), a, 0x9aa3ac, 256);
    }
    if (N.h12 && N.clock) vg_text_c(&v, VF_BOLD, V(17), V(400), V(268), N.h < 12 ? "AM" : "PM", 0xb9a067, 256);
}

static int flip_open(void)
{
    vg_t v;
    const vg_stop_t s[3] = { { 0, 0x3a3f45, 256 }, { 90, 0x2a2e33, 256 }, { 256, 0x17191c, 256 } };
    vg_on(&v, bg, W, H, VG_FLAT);
    vg_new(); vg_rect(0, 0, V(W), V(H)); vg_fill(&v, vg_linear(0, 0, 0, V(H), s, 3, 256));
    brushed(bg, W, H, W, 8);
    const vg_stop_t dark[2] = { { 0, 0x000000, 0 }, { 256, 0x000000, 150 } };
    vg_new(); vg_rect(0, 0, V(W), V(H)); vg_fill(&v, vg_radial(V(400), V(210), V(640), V(420), dark, 2, 256));
    /* the windows the cards sit in */
    static const int16_t WIN[7][4] = { { 28, 28, 362, 260 }, { 410, 28, 362, 260 }, { 32, 330, 138, 74 }, { 182, 330, 94, 74 }, { 288, 330, 138, 74 },
                                       { 438, 330, 182, 74 }, { 674, 330, 94, 74 } };
    for (int i = 0; i < 7; i++) {
        int x = V(WIN[i][0]), y = V(WIN[i][1]), w = V(WIN[i][2]), h = V(WIN[i][3]), r = i < 2 ? V(20) : V(10);
        const vg_stop_t rim[2] = { { 0, 0x050607, 256 }, { 256, 0x6d747c, 256 } }, in[3] = { { 0, 0x040405, 256 }, { 60, 0x0c0d0f, 256 }, { 256, 0x121417, 256 } };
        vg_new(); vg_rrect(x - V(1.5), y - V(1.5), w + V(3), h + V(3), r + V(1.5)); vg_fill(&v, vg_linear(0, y, 0, y + h, rim, 2, 256));
        vg_new(); vg_rrect(x, y, w, h, r); vg_fill(&v, vg_linear(0, y, 0, y + h, in, 3, 256));
    }
    /* the hinges at both sides of the large cards */
    for (int i = 0; i < 2; i++) for (int k = 0; k < 2; k++) {
        int x = (i ? 410 : 28) + (k ? 356 : 0);
        const vg_stop_t pin[4] = { { 0, 0x2a2d31, 256 }, { 70, 0xc4cbd2, 256 }, { 130, 0x8b9299, 256 }, { 256, 0x202327, 256 } };
        vg_new(); vg_rrect(V(x), V(146), V(6), V(24), V(2)); vg_fill(&v, vg_linear(0, V(146), 0, V(170), pin, 4, 256));
    }
    screw(&v, V(14), V(14), V(5.5), 20); screw(&v, V(786), V(14), V(5.5), 75); screw(&v, V(14), V(466), V(5.5), 130); screw(&v, V(786), V(466), V(5.5), 50);
    /* the colon: two brass studs */
    for (int i = 0; i < 2; i++) {
        int y = V(118 + i * 80);
        const vg_stop_t b[3] = { { 0, 0xfff0c0, 256 }, { 90, 0xd8b566, 256 }, { 256, 0x6d5320, 256 } };
        vg_new(); vg_ellipse(V(400), y + V(1.5), V(7.5), V(7.5)); vg_fill(&v, vg_solid(0x000000, 130));
        vg_new(); vg_ellipse(V(400), y, V(6.6), V(6.6)); vg_fill(&v, vg_radial(V(398), y - V(2.4), V(10), V(10), b, 3, 256));
    }
    static const int16_t X1[FC] = { 40, 214, 422, 596 };
    static const int16_t X2[FS] = { 38, 82, 126, 188, 232, 294, 338, 382, 444, 488, 532, 576, 680, 724 };
    char want[FT];
    flap_want(want);
    memcpy(mid, bg, W * H * 4);
    flip_text(mid);
    for (int i = 0; i < FT; i++) {
        flap_t *f = &P[i];
        *f = i < FC ? (flap_t){ X1[i], 40, CW1, CH1, want[i], want[i], 0, 0 } : (flap_t){ X2[i - FC], 337, CW2, CH2, want[i], want[i], 0, 0 };
        const uint32_t *px = art(i < FC, f->c);
        if (!px) return -1;
        card_rows(mid, f, px, 0, f->h, 256, 256);
    }
    return 0;
}

static int flip_frame(int64_t ms, const sv_now_t *was)
{
    char want[FT];
    int busy = 0;
    flap_want(want);
    if (was->m != N.m || was->wx != N.wx || was->w.at != N.w.at || strcmp(was->note, N.note)) {
        for (int y = 415; y < 460; y++) memcpy(mid + (long)y * W, bg + (long)y * W, W * 4);
        for (int y = 250; y < 275; y++) memcpy(mid + (long)y * W + 391, bg + (long)y * W + 391, 18 * 4);
        flip_text(mid);
        mark(0, 415, W, 45); mark(391, 250, 18, 25);
    }
    for (int i = 0; i < FT; i++) {
        flap_t *f = &P[i];
        if (!f->t0 && want[i] != f->c) { f->to = want[i]; f->t0 = ms + (i < FC ? (FC - 1 - i) * 45 : rnd(60)); }
        if (f->t0 && ms - f->t0 >= FLIP_MS) {        /* it lies */
            const uint32_t *px = art(i < FC, f->to);
            f->c = f->to; f->t0 = 0;
            for (int y = f->y; y < f->y + f->h; y++) memcpy(mid + (long)y * W + f->x, bg + (long)y * W + f->x, (size_t)f->w * 4);
            if (px) card_rows(mid, f, px, 0, f->h, 256, 256);
            mark(f->x - 9, f->y, f->w + 18, f->h);
        }
        if (f->t0 && ms >= f->t0) mark(f->x - 9, f->y, f->w + 18, f->h);
        busy |= f->t0 != 0;
    }
    restore(mid);
    for (int i = 0; i < FT; i++) {
        flap_t *f = &P[i];
        if (!f->t0 || ms < f->t0) continue;
        const uint32_t *b = art(i < FC, f->to), *a = art(i < FC, f->c);
        if (!a || !b) continue;
        /* it falls faster and faster, and springs back a little */
        int t = (int)(ms - f->t0) * 1024 / FLIP_MS, deg;
        if (t < 800) deg = (int)((int64_t)t * t * 180 * 64 / (800 * 800));
        else deg = 180 * 64 - (vg_sin((t - 800) * 180 * 64 / 224) * 11 >> 10);
        int c = vg_cos(deg), s = vg_sin(deg), half = f->h / 2;
        card_rows(F->back, f, b, 0, half, 256 - (c > 0 ? c * 100 >> 16 : 0), 256 - (c > 0 ? c * 170 >> 16 : 0));      /* the new one, still in the shade */
        card_rows(F->back, f, a, half, f->h, 256 - (s * 150 >> 16), 256 - (s * 70 >> 16));
        if (c >= 0) leaf(f, a, 1, c, s); else leaf(f, b, 0, -c, s);
    }
    return busy ? 40 : 0;
}

/* ============================================================ 2 the dial */
#define DX 246
#define DY 240
static int g_hand[3][2];                            /* where the hands' ends were drawn */
static int g_min64;

static int atan64(int y, int x)                     /* 0 .. 360 * 64, good to a fifth of a degree */
{
    if (!x && !y) return 0;
    int ax = abs(x), ay = abs(y), lo = ax < ay ? ax : ay, hi = ax < ay ? ay : ax;
    int q = lo * 256 / hi, a = (q * (45 * 64 + ((256 - q) * 1000 >> 8))) >> 8;
    if (ay > ax) a = 90 * 64 - a;
    if (x < 0) a = 180 * 64 - a;
    return y < 0 ? 360 * 64 - a : a;
}

static void ray(int deg64, int r0, int r1, int *x0, int *y0, int *x1, int *y1)      /* radii in V(); 0 degrees: up */
{
    int s = vg_sin(deg64), c = vg_cos(deg64);
    *x0 = V(DX) + (int)((int64_t)s * r0 >> 16); *y0 = V(DY) - (int)((int64_t)c * r0 >> 16);
    *x1 = V(DX) + (int)((int64_t)s * r1 >> 16); *y1 = V(DY) - (int)((int64_t)c * r1 >> 16);
}

/* a bar along a ray, one side of it in the light; w0, w1: half its width at both ends */
static void facet(vg_t *v, int deg64, int r0, int r1, int w0, int w1, uint32_t light, uint32_t dark)
{
    int x0, y0, x1, y1, s = vg_sin(deg64), c = vg_cos(deg64);
    ray(deg64, r0, r1, &x0, &y0, &x1, &y1);
    for (int side = -1; side <= 1; side += 2) {
        int ax = (int)((int64_t)c * w0 * side >> 16), ay = (int)((int64_t)s * w0 * side >> 16);
        int bx = (int)((int64_t)c * w1 * side >> 16), by = (int)((int64_t)s * w1 * side >> 16);
        int xy[8] = { x0, y0, x1, y1, x1 + bx, y1 + by, x0 + ax, y0 + ay };
        /* which side the light falls on: it comes from the upper left */
        int l = -side * (c + s) > 0;
        vg_new(); vg_poly(xy, 4); vg_fill(v, vg_solid(l ? light : dark, 256));
    }
}

static void hand(vg_t *v, int deg64, int len, int tail, int wide, int shadow)
{
    int x0, y0, x1, y1, s = vg_sin(deg64), c = vg_cos(deg64);
    ray(deg64, -tail, len, &x0, &y0, &x1, &y1);
    int mx = V(DX) + (int)((int64_t)s * (len / 7) >> 16), my = V(DY) - (int)((int64_t)c * (len / 7) >> 16);
    int wx = (int)((int64_t)c * wide >> 16), wy = (int)((int64_t)s * wide >> 16);
    if (shadow) {
        int o = V(4), q[8] = { x0 + o, y0 + o + V(2), mx - wx + o, my - wy + o + V(2), x1 + o, y1 + o + V(2), mx + wx + o, my + wy + o + V(2) };
        vg_new(); vg_poly(q, 4); vg_fill(v, vg_solid(0x000000, 100));
        return;
    }
    for (int side = -1; side <= 1; side += 2) {
        int q[6] = { x0, y0, x1, y1, mx + side * wx, my + side * wy };
        int l = -side * (c + s) > 0;
        vg_new(); vg_poly(q, 3); vg_fill(v, vg_solid(l ? 0xf4f6f8 : 0x8e979f, 256));
    }
}

static void dial_side(uint32_t *px)                 /* the text at the right */
{
    vg_t v;
    char a[64], b[64];
    vg_on(&v, px, W, H, VG_FLAT);
    int x = V(520);
    if (!N.clock) { vg_text(&v, VF_LIGHT, V(34), x, V(200), "Clock not set", 0xe8ecf0, 256); return; }
    vg_text(&v, VF_LIGHT, V(46), x, V(118), DAY[N.wd], 0xf2f5f8, 256);
    snprintf(a, sizeof a, "%d %s %d", N.day, MON[N.mon - 1], N.year);
    vg_text(&v, VF_MEDIUM, V(22), x, V(154), a, 0x9fb0c2, 256);
    vg_new(); vg_rect(x, V(184), V(236), V(1)); vg_fill(&v, vg_solid(0xffffff, 40));
    if (N.wx) {
        temp_text(&N, N.w.temp, a, sizeof a, "");
        vg_text(&v, VF_LIGHT, V(92), x - V(4), V(274), a, 0xffffff, 256);
        int w = vg_text_w(VF_LIGHT, V(92), a);
        vg_text(&v, VF_LIGHT, V(34), x - V(4) + w, V(234), tunit(&N), 0x9fb0c2, 256);
        vg_text(&v, VF_MEDIUM, V(24), x, V(316), wx_kind(N.w.code).text, 0xf2f5f8, 256);
        snprintf(a, sizeof a, "%.40s", N.w.city);
        vg_text(&v, VF_MEDIUM, V(19), x, V(346), a, 0x9fb0c2, 256);
        if (N.w.n) {
            temp_text(&N, N.w.day[0].hi, a, 16, ""); temp_text(&N, N.w.day[0].lo, b, 16, "");
            char t[96];
            snprintf(t, sizeof t, "%.15s / %.15s" DOT "%d %%", a, b, N.w.hum);
            vg_text(&v, VF_MEDIUM, V(19), x, V(376), t, 0x9fb0c2, 256);
        }
        vg_text(&v, VF_MEDIUM, V(12), x, V(452), WX_FROM, 0x9fb0c2, 150);
    } else if (N.note[0]) {
        const char *cut = strstr(N.note, ": ");
        snprintf(a, sizeof a, "%.*s", cut ? (int)(cut - N.note + 1) : 60, N.note);
        vg_text(&v, VF_MEDIUM, V(17), x, V(222), a, 0x9fb0c2, 256);
        if (cut) vg_text(&v, VF_MEDIUM, V(17), x, V(246), cut + 2, 0x9fb0c2, 256);
    }
}

static void dial_date(uint32_t *px)                 /* the window at 3 o'clock, with the day */
{
    vg_t v;
    char t[8];
    vg_on(&v, px, W, H, VG_FLAT);
    const vg_stop_t rim[2] = { { 0, 0x6e7780, 256 }, { 256, 0xffffff, 256 } }, pap[2] = { { 0, 0xc9ccd0, 256 }, { 90, 0xfafafa, 256 } };
    vg_new(); vg_rrect(V(DX + 116), V(DY - 16), V(44), V(32), V(4)); vg_fill(&v, vg_linear(0, V(DY - 16), 0, V(DY + 16), rim, 2, 256));
    vg_new(); vg_rrect(V(DX + 119), V(DY - 13), V(38), V(26), V(2)); vg_fill(&v, vg_linear(0, V(DY - 13), 0, V(DY + 13), pap, 2, 256));
    snprintf(t, sizeof t, "%d", N.clock ? N.day % 100 : 0);
    vg_text_c(&v, VF_BOLD, V(23), V(DX + 138), V(DY + 8.4), t, 0x14181d, 256);
}

static void dial_hands(int first)                   /* hour and minute: into mid */
{
    vg_t v;
    int sec = N.h * 3600 + N.m * 60 + N.s / 5 * 5, h = (int)((int64_t)(sec % 43200) * 360 * 64 / 43200), m = (sec % 3600) * 360 * 64 / 3600;
    if (!first && g_min64 == m) return;
    for (int y = DY - 190; y < DY + 192; y++) memcpy(mid + (long)y * W + DX - 190, bg + (long)y * W + DX - 190, 384 * 4);
    vg_on(&v, mid, W, H, VG_FLAT);
    if (N.clock) {
        for (int k = 0; k < 2; k++) {
            hand(&v, h, V(112), V(26), V(8.5), !k);
            hand(&v, m, V(164), V(30), V(6.2), !k);
            if (!k) for (int j = 0; j < 2; j++) {    /* where they were, where they are */
                for (int q = 0; q < 2; q++) {
                    int a = j ? (q ? m : h) : g_hand[q][0], len = q ? 172 : 120;
                    if (first && !j) continue;
                    for (int r = -36; r <= len; r += 8) mark(DX + (int)((int64_t)vg_sin(a) * r >> 16) - 14, DY - (int)((int64_t)vg_cos(a) * r >> 16) - 14, 30, 34);
                }
            }
        }
        g_hand[0][0] = h; g_hand[1][0] = m;
    }
    g_min64 = m;
}

static int dial_open(void)
{
    vg_t v;
    vg_on(&v, bg, W, H, VG_FLAT);
    const vg_stop_t back[3] = { { 0, 0x2b3440, 256 }, { 130, 0x171d25, 256 }, { 256, 0x0a0d12, 256 } };
    vg_new(); vg_rect(0, 0, V(W), V(H)); vg_fill(&v, vg_radial(V(DX + 60), V(150), V(620), V(460), back, 3, 256));
    glow(&v, V(DX + 8), V(DY + 22), V(262), V(258), 0x000000, 256);
    /* the case: polished rings */
    const vg_stop_t c1[5] = { { 0, 0xf6f8fa, 256 }, { 70, 0x9ca5ad, 256 }, { 130, 0x4c545c, 256 }, { 190, 0xaab3bb, 256 }, { 256, 0x3b4249, 256 } };
    const vg_stop_t c2[4] = { { 0, 0x343a40, 256 }, { 120, 0x8f989f, 256 }, { 200, 0xe9edf0, 256 }, { 256, 0x9aa2a9, 256 } };
    vg_new(); vg_ellipse(V(DX), V(DY), V(226), V(226)); vg_fill(&v, vg_linear(V(DX - 170), V(DY - 170), V(DX + 170), V(DY + 170), c1, 5, 256));
    vg_new(); vg_ellipse(V(DX), V(DY), V(211), V(211)); vg_fill(&v, vg_linear(V(DX - 150), V(DY - 150), V(DX + 150), V(DY + 150), c2, 4, 256));
    vg_new(); vg_ellipse(V(DX), V(DY), V(204), V(204)); vg_fill(&v, vg_solid(0x05080c, 256));
    /* the dial: blue steel, brushed outwards from the middle */
    static int8_t streak[2048];
    int s0 = 0;
    for (int i = 0; i < 2048; i++) { s0 += (rnd(65) - 32 - s0) / 2; streak[i] = (int8_t)s0; }
    for (int y = -202; y <= 202; y++) for (int x = -202; x <= 202; x++) {
        int r2 = x * x + y * y;
        if (r2 > 202 * 202) continue;
        int a = atan64(y, x), r = vg_isqrt((uint64_t)r2);
        int c = vg_cos(2 * (a - 52 * 64)), c4 = (int)((int64_t)c * c >> 16);                  /* two rays of light across it */
        if (c < 0) c4 = c4 / 5;
        int l = 60 + (c4 * 150 >> 16) + streak[a * 2048 / (360 * 64) & 2047] * (30 + r / 4) / 80;
        l = l * (256 - r * r / 420) >> 8;
        uint32_t *p = bg + (long)(DY + y) * W + DX + x;
        uint32_t col = vg_mix(0x05122b, 0x2f6fbf, clampi(l, 0, 256));
        if (l > 150) col = vg_mix(col, 0xcfe6ff, (l - 150) / 2);
        *p = r2 > 200 * 200 ? vg_mix(col, *p, 128) : col;
    }
    const vg_stop_t rim[3] = { { 0, 0, 0 }, { 225, 0, 0 }, { 256, 0, 150 } };
    vg_new(); vg_ellipse(V(DX), V(DY), V(203), V(203)); vg_fill(&v, vg_radial(V(DX), V(DY + 4), V(204), V(204), rim, 3, 256));
    /* minutes and hours */
    for (int i = 0; i < 60; i++) {
        int x0, y0, x1, y1;
        if (i % 5) { ray(i * 6 * 64, V(188), V(195), &x0, &y0, &x1, &y1); vg_new(); vg_rod(x0, y0, x1, y1, V(1.6), V(1.6)); vg_fill(&v, vg_solid(0xdfe8f2, 190)); continue; }
        if (i == 15) continue;                       /* (the day's window) */
        int in = i % 15 ? 158 : 150, w = i % 15 ? V(3.6) : V(5);
        ray(i * 6 * 64, V(in), V(194), &x0, &y0, &x1, &y1);
        vg_new(); vg_rod(x0 + V(2), y0 + V(3), x1 + V(2), y1 + V(3), 2 * w, 2 * w); vg_fill(&v, vg_solid(0x000000, 90));
        if (!i) { facet(&v, -2 * 64 - 20, V(in), V(194), w, w, 0xffffff, 0x8a949d); facet(&v, 2 * 64 + 20, V(in), V(194), w, w, 0xffffff, 0x8a949d); }
        else facet(&v, i * 6 * 64, V(in), V(194), w, w, 0xffffff, 0x8a949d);
    }
    vg_text_c(&v, VF_MEDIUM, V(21), V(DX), V(DY - 84), "dsomod", 0xe6eef7, 256);
    dial_date(bg);
    vg_t s; vg_on(&s, bg, W, H, VG_FLAT);
    memcpy(mid, bg, W * H * 4);
    dial_side(mid);
    dial_hands(1);
    g_hand[2][0] = -1;
    return 0;
}

static int dial_frame(int64_t ms, const sv_now_t *was)
{
    vg_t v;
    (void)ms;
    if (was->day != N.day) { dial_date(bg); g_min64 = -1; mark(DX + 110, DY - 20, 56, 40); }
    if (was->day != N.day || was->wx != N.wx || was->w.at != N.w.at || strcmp(was->note, N.note)) {
        for (int y = 0; y < H; y++) memcpy(mid + (long)y * W + 480, bg + (long)y * W + 480, 320 * 4);
        dial_side(mid);
        mark(480, 0, 320, H);
    }
    dial_hands(0);                                  /* a step every five seconds */
    int a = (N.s * 1000 + N.ms / 200 * 200) * 6 * 64 / 1000;                                /* five steps a second */
    if (!N.clock) return 0;
    if (a == g_hand[2][0] && g_min64 == g_hand[1][0]) { if (!any_mark()) return 200 - N.ms % 200; }
    for (int j = 0; j < 2; j++) {
        int q = j ? a : g_hand[2][0];
        if (q < 0) continue;
        for (int r = -52; r <= 188; r += 5) mark(DX + (int)((int64_t)vg_sin(q) * r >> 16) - 9, DY - (int)((int64_t)vg_cos(q) * r >> 16) - 9, 21, 24);
    }
    g_hand[2][0] = a;
    restore(mid);
    vg_on(&v, F->back, W, H, VG_FLAT);
    int x0, y0, x1, y1, xb, yb;
    for (int k = 0; k < 2; k++) {
        int o = k ? 0 : V(4), p = k ? 0 : V(6);
        ray(a, V(-44), V(182), &x0, &y0, &x1, &y1);
        vg_new(); vg_rod(x0 + o, y0 + p, x1 + o, y1 + p, V(3.4), V(1.5));
        ray(a, V(-46), V(-22), &x0, &y0, &xb, &yb);
        vg_rod(x0 + o, y0 + p, xb + o, yb + p, V(8), V(6));
        vg_ellipse(V(DX) + o, V(DY) + p, V(7), V(7));
        vg_fill(&v, vg_solid(k ? 0xf0452c : 0x000000, k ? 256 : 80));
    }
    const vg_stop_t cap[2] = { { 0, 0xffffff, 256 }, { 256, 0x747d85, 256 } };
    vg_new(); vg_ellipse(V(DX), V(DY), V(3.6), V(3.6)); vg_fill(&v, vg_radial(V(DX - 1), V(DY - 1), V(5), V(5), cap, 2, 256));
    return 200 - N.ms % 200;
}

/* ========================================================= 3 the weather */
#define CLOUDS 6
#define CLW 330
#define CLH 150
static struct { uint32_t *px; int x16, y, v16, k; } CL[CLOUDS];       /* k: which picture */
static uint32_t *g_cloud[3];
static int g_ncl, g_bolt;
static int64_t g_cloud_ms, g_bolt_ms;

/* a cloud: heaps on a flat floor, lighter where the light falls on them */
static void cloud_art(uint32_t *px, uint32_t top, uint32_t low, uint32_t light, int a)
{
    vg_t v;
    int cx[9], cy[9], r[9], n = 6 + rnd(3), base = CLH - 14;
    memset(px, 0, CLW * CLH * 4);
    vg_on(&v, px, CLW, CLH, VG_LAYER);
    vg_new();
    for (int i = 0; i < n; i++) {
        int f = i * 256 / (n - 1), bell = 256 - (f - 128) * (f - 128) / 90;
        cx[i] = 46 + f * (CLW - 92) / 256 + rnd(13) - 6;
        r[i] = 20 + bell * 32 / 256 + rnd(9);
        cy[i] = base - r[i] * 3 / 4 - bell * 22 / 256 - rnd(6);
        vg_ellipse(V(cx[i]), V(cy[i]), V(r[i]), V(r[i]));
    }
    vg_rrect(V(14), V(base - 34), V(CLW - 28), V(34), V(17));
    vg_poly((int[]){ V(cx[0]), V(cy[0]), V(cx[n - 1]), V(cy[n - 1]), V(cx[n - 1]), V(base - 8), V(cx[0]), V(base - 8) }, 4);
    const vg_stop_t s[3] = { { 0, top, 256 }, { 130, vg_mix(top, low, 110), 256 }, { 256, low, 256 } };
    vg_fill(&v, vg_linear(0, V(18), 0, V(base), s, 3, a));
    v.layer = VG_ATOP;
    for (int i = 0; i < n; i++) {
        const vg_stop_t h[3] = { { 0, light, 190 }, { 150, light, 80 }, { 256, light, 0 } };
        vg_new(); vg_ellipse(V(cx[i]), V(cy[i]), V(r[i] + 6), V(r[i] + 6));
        vg_fill(&v, vg_radial(V(cx[i] - r[i] / 3), V(cy[i] - r[i] / 2), V(r[i] + 4), V(r[i] + 4), h, 3, 256));
        const vg_stop_t d[3] = { { 0, low, 0 }, { 190, low, 0 }, { 256, low, 60 } };
        vg_new(); vg_ellipse(V(cx[i]), V(cy[i]), V(r[i]), V(r[i]));
        vg_fill(&v, vg_radial(V(cx[i] - 4), V(cy[i] - 8), V(r[i] + 6), V(r[i] + 6), d, 3, 256));
    }
}

static void cloud_put(int i)
{
    int x0 = CL[i].x16 >> 4;
    for (int y = 0; y < CLH; y++) {
        int yy = CL[i].y + y;
        if (yy < 0 || yy >= H) continue;
        uint32_t *d = mid + (long)yy * W + x0;
        const uint32_t *s = CL[i].px + (long)y * CLW;
        int a = x0 < 0 ? -x0 : 0, b = x0 + CLW > W ? W - x0 : CLW;
        for (int x = a; x < b; x++) { uint32_t t = s[x]; if (t) d[x] = t >> 24 == 255 ? t & 0xffffff : vg_over(d[x], t); }
    }
}

/* part of the day: 0 night, 1 twilight, 2 day, and how much of the next one (0 .. 256) */
static int day_part(int *sun)                       /* 0 night .. 256 day; *sun: where it stands, 0 .. 256, or -1 */
{
    int rise = N.wx && N.w.rise >= 0 ? N.w.rise : 7 * 60, set = N.wx && N.w.set >= 0 ? N.w.set : 19 * 60, t = N.h * 60 + N.m;
    *sun = t >= rise && t <= set && set > rise ? (t - rise) * 256 / (set - rise) : -1;
    if (t < rise - 35 || t > set + 35) return 0;
    if (t < rise + 35) return (t - rise + 35) * 256 / 70;
    if (t > set - 35) return (set + 35 - t) * 256 / 70;
    return 256;
}

static void mini(vg_t *v, int cx, int cy, int code)      /* a small picture of the weather, 44 x 36 around cx, cy */
{
    wx_kind_t k = wx_kind(code);
    if (k.clouds < 3 && !k.rain && !k.snow && !k.fog) {
        int x = cx + (k.clouds ? V(6) : 0), y = cy - (k.clouds ? V(5) : 0), r = k.clouds ? V(8.5) : V(10);
        vg_new(); vg_ellipse(x, y, r, r);
        for (int i = 0; i < 8; i++) {
            int s = vg_sin(i * 45 * 64), c = vg_cos(i * 45 * 64), a = r + V(3), b = r + V(6.5);
            vg_rod(x + (int)((int64_t)s * a >> 16), y + (int)((int64_t)c * a >> 16), x + (int)((int64_t)s * b >> 16), y + (int)((int64_t)c * b >> 16), V(2), V(2));
        }
        vg_fill(v, vg_solid(0xffd257, 256));
        if (!k.clouds) return;
    }
    int y = cy + (k.rain || k.snow || k.storm ? V(-4) : V(3));
    vg_new();
    vg_ellipse(cx - V(8), y - V(1), V(7), V(7)); vg_ellipse(cx + V(1), y - V(6), V(9.5), V(9.5)); vg_ellipse(cx + V(10), y, V(6.5), V(6.5));
    vg_rrect(cx - V(15), y - V(2), V(31.5), V(9), V(4.5));
    vg_fill(v, vg_solid(k.clouds > 2 || k.rain || k.storm ? 0xd3dbe4 : 0xffffff, 256));
    vg_new();
    if (k.storm) {
        static const int B[12] = { V(3), V(6), V(-4), V(16), V(1), V(16), V(-2), V(25), V(7), V(13), V(2), V(13) };
        int q[12];
        for (int i = 0; i < 6; i++) { q[2 * i] = cx + B[2 * i]; q[2 * i + 1] = y + B[2 * i + 1]; }
        vg_poly(q, 6); vg_fill(v, vg_solid(0xffd257, 256));
    } else if (k.snow) {
        for (int i = 0; i < 3; i++) { vg_ellipse(cx + V(-9 + i * 9), y + V(i & 1 ? 18 : 13), V(2.2), V(2.2)); }
        vg_fill(v, vg_solid(0xffffff, 256));
    } else if (k.rain) {
        for (int i = 0; i < 3; i++) vg_rod(cx + V(-8 + i * 9), y + V(11), cx + V(-11 + i * 9), y + V(19), V(2.4), V(2.4));
        vg_fill(v, vg_solid(0x7cc4ff, 256));
    } else if (k.fog) {
        for (int i = 0; i < 2; i++) vg_rod(cx - V(12), y + V(12 + i * 6), cx + V(12), y + V(12 + i * 6), V(2.4), V(2.4));
        vg_fill(v, vg_solid(0xd3dbe4, 230));
    }
}

/* letters with a soft shadow, readable on any sky */
static void ltext(vg_t *v, int face, int size, int x, int base, const char *s, uint32_t c, int a)
{
    vg_new(); vg_letters(face, size, x + V(1), base + V(2), s); vg_fill(v, vg_solid(0x04101e, 70));
    vg_new(); vg_letters(face, size, x, base + V(1), s); vg_fill(v, vg_solid(0x04101e, 50));
    vg_text(v, face, size, x, base, s, c, a);
}

static void weather_fg(void)
{
    vg_t v;
    char a[96], b[24], c[24];
    memset(fg, 0, W * H * 4);
    vg_on(&v, fg, W, H, VG_LAYER);
    hhmm(&N, a, sizeof a);
    int x = V(36), w = vg_text_w(VF_LIGHT, V(168), a);
    ltext(&v, VF_LIGHT, V(168), x - V(6), V(158), a, 0xffffff, 256);
    if (N.h12 && N.clock) ltext(&v, VF_LIGHT, V(40), x + w, V(158), N.h < 12 ? "am" : "pm", 0xffffff, 220);
    if (N.clock) {
        snprintf(a, sizeof a, "%s, %d %s", DAY[N.wd], N.day, MON[N.mon - 1]);
        ltext(&v, VF_MEDIUM, V(26), x, V(200), a, 0xffffff, 235);
    }
    if (!N.wx) {
        if (N.note[0]) ltext(&v, VF_MEDIUM, V(18), x, V(446), N.note, 0xffffff, 220);
        fg_tiles();
        return;
    }
    temp_text(&N, N.w.temp, a, sizeof a, "");
    ltext(&v, VF_LIGHT, V(96), x - V(3), V(308), a, 0xffffff, 256);
    w = vg_text_w(VF_LIGHT, V(96), a);
    int tx = x + w + V(14);
    ltext(&v, VF_MEDIUM, V(25), tx, V(266), wx_kind(N.w.code).text, 0xffffff, 256);
    temp_text(&N, N.w.feels, b, sizeof b, "");
    snprintf(a, sizeof a, "%.40s", N.w.city);
    ltext(&v, VF_MEDIUM, V(19), tx, V(292), a, 0xffffff, 220);
    /* the days */
    int n = N.w.n, bx = 30, bw = 740, by = 344, bh = 112;
    if (n > 0) {
        vg_new(); vg_rrect(V(bx), V(by), V(bw), V(bh), V(18)); vg_fill(&v, vg_solid(0x0a1a30, 104));
        int cw = bw / (n + 1);
        for (int i = 0; i < n; i++) {
            int cx = V(bx + cw * i + cw / 2);
            char d[4] = { DAY[N.w.day[i].wd % 7][0], DAY[N.w.day[i].wd % 7][1], DAY[N.w.day[i].wd % 7][2], 0 };
            vg_text_c(&v, VF_MEDIUM, V(17), cx, V(by + 26), i ? d : "Today", 0xffffff, i ? 200 : 256);
            mini(&v, cx, V(by + 55), N.w.day[i].code);
            temp_text(&N, N.w.day[i].hi, b, sizeof b, ""); temp_text(&N, N.w.day[i].lo, c, sizeof c, "");
            int wb = vg_text_w(VF_MEDIUM, V(18), b), wc = vg_text_w(VF_MEDIUM, V(18), c), s = cx - (wb + wc + V(9)) / 2;
            vg_text(&v, VF_MEDIUM, V(18), s, V(by + 99), b, 0xffffff, 256);
            vg_text(&v, VF_MEDIUM, V(18), s + wb + V(9), V(by + 99), c, 0xffffff, 150);
            if (i) { vg_new(); vg_rect(V(bx + cw * i), V(by + 20), V(1), V(bh - 40)); vg_fill(&v, vg_solid(0xffffff, 34)); }
        }
        int cx = V(bx + cw * n + cw / 2);
        vg_new(); vg_rect(V(bx + cw * n), V(by + 20), V(1), V(bh - 40)); vg_fill(&v, vg_solid(0xffffff, 34));
        temp_text(&N, N.w.feels, b, sizeof b, "");
        snprintf(a, sizeof a, "Feels %s", b); vg_text_c(&v, VF_MEDIUM, V(16), cx, V(by + 30), a, 0xffffff, 225);
        snprintf(a, sizeof a, "Humidity %d %%", N.w.hum); vg_text_c(&v, VF_MEDIUM, V(16), cx, V(by + 53), a, 0xffffff, 225);
        if (N.fahr) snprintf(a, sizeof a, "Wind %d mph", (N.w.wind * 621 + 500) / 1000); else snprintf(a, sizeof a, "Wind %d km/h", N.w.wind);
        vg_text_c(&v, VF_MEDIUM, V(16), cx, V(by + 76), a, 0xffffff, 225);
        vg_text_c(&v, VF_MEDIUM, V(12), cx, V(by + 99), WX_FROM, 0xffffff, 130);
    }
    fg_tiles();
}

static uint32_t g_light;                            /* what the clouds take from the sky */
static void weather_bg(void)
{
    vg_t v;
    int sun, d = day_part(&sun);
    wx_kind_t k = N.wx ? wx_kind(N.w.code) : (wx_kind_t){ 1, 0, 0, 0, 0, "" };
    int grey = k.storm ? 235 : k.rain > 1 || k.snow > 1 ? 210 : k.rain || k.snow || k.fog ? 190 : k.clouds > 2 ? 165 : 0;
    /* night, twilight, day: the top, the middle, the horizon */
    static const uint32_t SKY[3][3] = { { 0x050a1f, 0x10224a, 0x2b4a78 }, { 0x1d2f63, 0x9a5f86, 0xffa562 }, { 0x1763b8, 0x4f9fe2, 0xbfe3f7 } };
    static const uint32_t DULL[3][3] = { { 0x0a0f1a, 0x18202e, 0x28323f }, { 0x2f3547, 0x5c5a6c, 0x94827f }, { 0x4f6275, 0x7d8fa0, 0xb6c1ca } };
    uint32_t c[3];
    for (int i = 0; i < 3; i++) {
        uint32_t a = d < 128 ? vg_mix(SKY[0][i], SKY[1][i], d * 2) : vg_mix(SKY[1][i], SKY[2][i], (d - 128) * 2);
        uint32_t b = d < 128 ? vg_mix(DULL[0][i], DULL[1][i], d * 2) : vg_mix(DULL[1][i], DULL[2][i], (d - 128) * 2);
        c[i] = vg_mix(a, b, grey);
        if (k.storm) c[i] = lum(c[i], 170);
    }
    vg_on(&v, bg, W, H, VG_FLAT);
    const vg_stop_t s[3] = { { 0, c[0], 256 }, { 140, c[1], 256 }, { 256, c[2], 256 } };
    vg_new(); vg_rect(0, 0, V(W), V(H)); vg_fill(&v, vg_linear(0, 0, 0, V(410), s, 3, 256));
    if (d < 120 && grey < 100) stars(&v, 150, 330, (120 - d) * 256 / 120);
    if (sun >= 0 && !(k.clouds > 2) && !k.fog) {
        int x = V(470) + sun * V(1), y = V(330) - (int)((int64_t)vg_sin(sun * 180 * 64 / 256) * V(236) >> 16), low = d < 256;
        uint32_t w = vg_mix(0xffb05a, 0xfff2c8, d);
        glow(&v, x, y, V(300), V(300), w, low ? 170 : 130);
        glow(&v, x, y, V(110), V(110), w, 220);
        const vg_stop_t q[3] = { { 0, 0xffffff, 256 }, { 150, vg_mix(0xffd9a0, 0xfffbe6, d), 256 }, { 256, w, 256 } };
        vg_new(); vg_ellipse(x, y, V(34), V(34)); vg_fill(&v, vg_radial(x, y, V(36), V(36), q, 3, 256));
    } else if (sun < 0 && !(k.clouds > 2) && !k.fog) moon(&v, V(664), V(96), V(36), moon_age(&N));
    /* the land */
    int white = k.snow;
    uint32_t far = white ? 0xdde8f2 : 0x5f8f86, near = white ? 0xf6fafd : 0x2f6b4a, night = 0x0a1424;
    int dark = 60 + d * 196 / 256;
    uint32_t f1 = vg_mix(vg_mix(night, far, dark), c[2], 110), f2 = vg_mix(night, vg_mix(far, near, 128), dark * 230 / 256), f3 = vg_mix(night, near, dark * 215 / 256);
    if (grey) { f2 = vg_mix(f2, c[1], grey / 4); f3 = vg_mix(f3, c[1], grey / 5); }
    const vg_stop_t h1[2] = { { 0, f1, 256 }, { 256, vg_mix(f1, c[2], 90), 256 } }, h2[2] = { { 0, lum(f2, 276), 256 }, { 256, lum(f2, 200), 256 } },
                    h3[2] = { { 0, lum(f3, 280), 256 }, { 256, lum(f3, 150), 256 } };
    hill(&v, 338, 26, 620, 200, vg_linear(0, V(305), 0, V(400), h1, 2, 256));
    hill(&v, 368, 20, 480, 20, vg_linear(0, V(340), 0, V(430), h2, 2, 256));
    hill(&v, 408, 18, 860, 120, vg_linear(0, V(385), 0, V(480), h3, 2, 256));
    if (k.fog) for (int i = 0; i < 7; i++) {
        const vg_stop_t m[3] = { { 0, vg_mix(c[2], 0xffffff, 60), 190 }, { 120, vg_mix(c[2], 0xffffff, 60), 110 }, { 256, c[2], 0 } };
        int x = V(80 + i * 113), y = V(236 + (i * 53) % 150);
        vg_new(); vg_ellipse(x, y, V(330), V(46)); vg_fill(&v, vg_radial(x, y, V(330), V(46), m, 3, 220));
    }
    g_light = d < 128 ? vg_mix(0x66789c, 0xffd3b0, d * 2) : vg_mix(0xffd3b0, 0xffffff, (d - 128) * 2);
    if (grey) g_light = vg_mix(g_light, lum(c[2], 290), grey);
    if (k.storm) g_light = lum(g_light, 190);
    for (int i = 0; i < 3; i++) cloud_art(g_cloud[i], vg_mix(g_light, c[1], 40), vg_mix(lum(g_light, 180), c[1], 110), g_light, k.clouds > 2 || k.rain ? 236 : 246);
}

static void weather_what(void)                      /* clouds and what falls, for the present weather */
{
    wx_kind_t k = N.wx ? wx_kind(N.w.code) : (wx_kind_t){ 1, 0, 0, 0, 0, "" };
    static const int16_t PL[CLOUDS][3] = { { 560, 64, 5 }, { 250, 8, 4 }, { 380, 150, 6 }, { 20, 40, 3 }, { 660, 176, 7 }, { 480, -22, 4 } };     /* x, y, speed */
    g_ncl = k.fog ? 0 : k.clouds > 2 || k.rain || k.snow || k.storm ? 6 : k.clouds == 2 ? 3 : k.clouds == 1 ? 1 : 0;
    for (int i = 0; i < g_ncl; i++) {
        CL[i].px = g_cloud[i % 3]; CL[i].k = i % 3; CL[i].x16 = PL[i][0] * 16; CL[i].y = PL[i][1]; CL[i].v16 = PL[i][2];
    }
    int n = k.snow ? 50 + 45 * k.snow : k.rain ? 40 + 45 * k.rain : 0;
    if (n) falls(n, !k.snow); else Dn = 0;
}

static void clouds_all(int x, int y, int w, int h)      /* mid = bg and the clouds, in this place */
{
    for (int j = clampi(y, 0, H); j < clampi(y + h, 0, H); j++)
        memcpy(mid + (long)j * W + x, bg + (long)j * W + x, (size_t)w * 4);
}

static int weather_open(void)
{
    for (int i = 0; i < 3; i++) if (!g_cloud[i] && !(g_cloud[i] = malloc(CLW * CLH * 4))) return -1;
    weather_bg();
    weather_what();
    clouds_all(0, 0, W, H);
    for (int i = 0; i < g_ncl; i++) cloud_put(i);
    weather_fg();
    g_cloud_ms = 0; g_bolt = 0; g_bolt_ms = 0;
    return 0;
}

static void bolt(void)
{
    vg_t v;
    int x = V(420 + rnd(320)), y = V(120), w = V(5);
    vg_on(&v, mid, W, H, VG_FLAT);
    glow(&v, x, V(170), V(330), V(210), 0xcfd8ff, 150);
    vg_new();
    while (y < V(352)) {
        int nx = x + V(rnd(43) - 21), ny = y + V(20 + rnd(20));
        vg_rod(x, y, nx, ny, w, w * 7 / 8);
        if (!rnd(4)) { int bx = nx + V(rnd(2) ? 34 : -34), by = ny + V(34); vg_rod(nx, ny, bx, by, w / 2, V(0.6)); }
        x = nx; y = ny; w = w * 7 / 8 + 40;
    }
    vg_fill(&v, vg_solid(0xffffff, 250));
    mark(0, 0, W, H);
}

static int weather_frame(int64_t ms, const sv_now_t *was)
{
    int s0, s1, d1 = day_part(&s1);
    sv_now_t n = N; N = *was; int d0 = day_part(&s0); N = n;
    int fresh = was->wx != N.wx || was->w.at != N.w.at;
    if (fresh || ((d1 != d0 || s1 != s0) && was->m != N.m && N.m % 5 == 0)) {
        weather_bg();
        if (fresh) weather_what();
        clouds_all(0, 0, W, H);
        for (int i = 0; i < g_ncl; i++) cloud_put(i);
        mark(0, 0, W, H);
    }
    if (fresh || was->m != N.m || was->day != N.day || was->clock != N.clock || strcmp(was->note, N.note)) { weather_fg(); mark(0, 0, W, H); }
    int storm = N.wx && wx_kind(N.w.code).storm;
    if (g_bolt && ms - g_bolt_ms > 130) { g_bolt = 0; g_cloud_ms = 0; mark(0, 0, W, H); clouds_all(0, 0, W, H); for (int i = 0; i < g_ncl; i++) cloud_put(i); }
    if (storm && !g_bolt && ms - g_bolt_ms > 4000 && !rnd(60)) { g_bolt = 1; g_bolt_ms = ms; bolt(); }
    if (g_ncl && !g_bolt && ms - g_cloud_ms >= 400) {      /* the clouds: slowly */
        int moved = 0;
        for (int i = 0; i < g_ncl; i++) {
            int x = CL[i].x16 >> 4;
            CL[i].x16 += CL[i].v16;
            if (CL[i].x16 >> 4 != x) moved |= 1 << i;
        }
        if (moved && g_cloud_ms) {
            for (int i = 0; i < g_ncl; i++) if (CL[i].x16 >> 4 > W) CL[i].x16 = -CLW * 16;
            int y0 = H, y1 = 0;
            for (int i = 0; i < g_ncl; i++) { if (CL[i].y < y0) y0 = CL[i].y; if (CL[i].y + CLH > y1) y1 = CL[i].y + CLH; }
            clouds_all(0, y0, W, y1 - y0);
            for (int i = 0; i < g_ncl; i++) cloud_put(i);
            for (int i = 0; i < g_ncl; i++) mark((CL[i].x16 >> 4) - 2, CL[i].y, CLW + 4, CLH);
        }
        g_cloud_ms = ms;
    }
    if (Dn) falls_step(D_rain ? 0 : 4, fall_steps(ms));
    restore(mid);
    if (Dn) falls_draw(D_rain ? 0xe4f1ff : 0xffffff, 256);
    return Dn ? 50 : 200;
}

/* ============================================================== 4 winter */
#define TREEX 584
#define TREEY 432
#define LIGHTS 64
static struct { int16_t x, y; uint8_t c; } LT[LIGHTS];
static int g_phase, g_nl;
static int64_t g_blink_ms;

/* a fir with snow on it; lit: how strong its colours are, 0 .. 256 (far ones fade into the sky) */
static void fir(vg_t *v, int cx, int base, int h, uint32_t dark, uint32_t light, uint32_t snow, int tiers)
{
    int w = h * 29 / 64;
    vg_new(); vg_rrect(V(cx) - V(h) / 32, V(base) - V(h) / 9, V(h) / 16, V(h) / 9 + V(1), V(1)); vg_fill(v, vg_solid(vg_mix(dark, 0x2a1a10, 150), 256));
    for (int t = tiers - 1; t >= 0; t--) {
        /* every tier: a point at the top, a skirt of scallops below */
        int top = V(base - h) + V(h) * t * 25 / (tiers * 32), bot = V(base - h) + V(h) * (t + 1) * 7 / (tiers * 8) + V(h) / 24;
        int half = V(w) / 2 * (t + 2) / (tiers + 1), n = 5 + t / 2;
        for (int pass = 0; pass < 2; pass++) {
            vg_new();
            vg_move(V(cx), top);
            int ex = V(cx) + half, d = bot - top;
            vg_quad(V(cx) + half / 5, top + d * 5 / 9, ex, bot - d / 12);
            if (!pass) {
                for (int i = 0; i < n; i++) {
                    int x1 = V(cx) + half - (2 * half) * (i + 1) / n, sag = d / 11;
                    int y1 = bot - d / 12 + (i + 1 == n ? 0 : (int)((int64_t)vg_sin((i + 1) * 180 * 64 / n) * (d / 9) >> 16));
                    vg_quad((ex + x1) / 2, (y1 > bot - d / 12 ? y1 : bot - d / 12) + sag, x1, y1);
                    ex = x1;
                }
            } else {                                /* the snow: a cap that hangs over in drops */
                int q = d * 9 / 16, hx = half * 9 / 16;
                vg_new(); vg_move(V(cx), top - V(1));
                vg_quad(V(cx) + half / 5, top + d * 4 / 9, V(cx) + hx, top + q);
                for (int i = 0; i < 4; i++) {
                    int xa = V(cx) + hx - 2 * hx * i / 4, xb = V(cx) + hx - 2 * hx * (i + 1) / 4, y = top + q;
                    vg_quad((xa + xb) / 2, y + ((i & 1) ? d / 3 : d / 6), xb, y - (i < 3 ? d / 9 : 0));
                }
            }
            vg_quad(V(cx) - half / 5, top + d * (pass ? 4 : 5) / 9, V(cx), top - (pass ? V(1) : 0));
            vg_close();
            if (!pass) {
                const vg_stop_t s[3] = { { 0, light, 256 }, { 128, vg_mix(light, dark, 140), 256 }, { 256, dark, 256 } };
                vg_fill(v, vg_linear(V(cx) - half, top, V(cx) + half / 2, bot, s, 3, 256));
            } else {
                const vg_stop_t s[2] = { { 0, snow, 256 }, { 256, vg_mix(snow, dark, 90), 256 } };
                vg_fill(v, vg_linear(V(cx) - half, top, V(cx) + half, bot, s, 2, 236));
            }
        }
    }
}

static void star5(vg_t *v, int cx, int cy, int r, const vg_paint_t *p)
{
    int q[20];
    for (int i = 0; i < 10; i++) {
        int a = i * 36 * 64, k = i & 1 ? r * 42 / 100 : r;
        q[2 * i] = cx + (int)((int64_t)vg_sin(a) * k >> 16);
        q[2 * i + 1] = cy - (int)((int64_t)vg_cos(a) * k >> 16);
    }
    vg_new(); vg_poly(q, 10); vg_fill(v, p);
}

static void ball(vg_t *v, int cx, int cy, int r, uint32_t c, int a)
{
    const vg_stop_t s[4] = { { 0, vg_mix(c, 0xffffff, 200), 256 }, { 60, vg_mix(c, 0xffffff, 60), 256 }, { 150, c, 256 }, { 256, lum(c, 110), 256 } };
    vg_new(); vg_ellipse(cx, cy, r, r); vg_fill(v, vg_radial(cx - r * 3 / 8, cy - r * 3 / 8, r * 3 / 2, r * 3 / 2, s, 4, a));
}

static void snowman(vg_t *v, int x, int y)          /* its foot */
{
    static const uint32_t SN[3] = { 0xffffff, 0xdce8f6, 0x8fa8cc };
    glow(v, V(x + 26), V(y + 2), V(100), V(16), 0x0a1c3c, 150);
    static const int16_t B[3][3] = { { 0, -46, 50 }, { 0, -118, 37 }, { 0, -172, 27 } };
    for (int k = 0; k < 2; k++) for (int side = -1; side <= 1; side += 2) {              /* the arms */
        int ax = V(x + side * 32), ay = V(y - 128), bx = V(x + side * 78), by = V(y - 158 + (side < 0 ? 14 : 0));
        vg_new(); vg_rod(ax, ay, bx, by, V(5), V(3.4)); vg_rod(bx - V(side * 12), by + V(8), bx + V(side * 2), by - V(14), V(3), V(2)); vg_rod(bx - V(side * 14), by + V(9), bx + V(side * 9), by + V(6), V(3), V(2));
        vg_fill(v, vg_solid(k ? 0x6b4a30 : 0x3b2616, 256));
    }
    for (int i = 0; i < 3; i++) {
        int cx = V(x + B[i][0]), cy = V(y + B[i][1]), r = V(B[i][2]);
        const vg_stop_t s[4] = { { 0, SN[0], 256 }, { 110, SN[1], 256 }, { 190, 0xb7cbe6, 256 }, { 256, SN[2], 256 } };
        vg_new(); vg_ellipse(cx, cy, r, i ? r : r * 15 / 16); vg_fill(v, vg_radial(cx + r / 3, cy - r * 3 / 8, r * 3 / 2, r * 3 / 2, s, 4, 256));
        if (i < 2) { const vg_stop_t q[2] = { { 0, 0x5c78a4, 110 }, { 256, 0x5c78a4, 0 } }; vg_new(); vg_ellipse(cx, cy - r * 7 / 8, r * 3 / 4, r / 4); vg_fill(v, vg_radial(cx, cy - r * 7 / 8, r * 3 / 4, r / 4, q, 2, 256)); }
    }
    /* the hat */
    const vg_stop_t hat[3] = { { 0, 0x1a1c22, 256 }, { 170, 0x3c414c, 256 }, { 256, 0x20232a, 256 } };
    vg_new(); vg_rrect(V(x - 19), V(y - 236), V(38), V(46), V(4)); vg_fill(v, vg_linear(V(x - 19), 0, V(x + 19), 0, hat, 3, 256));
    vg_new(); vg_rect(V(x - 19), V(y - 204), V(38), V(9)); vg_fill(v, vg_solid(0xc8302c, 256));
    vg_new(); vg_ellipse(V(x), V(y - 193), V(33), V(6)); vg_fill(v, vg_linear(V(x - 33), 0, V(x + 33), 0, hat, 3, 256));
    vg_new(); vg_ellipse(V(x - 2), V(y - 236), V(18), V(4.5)); vg_ellipse(V(x - 24), V(y - 196), V(9), V(3)); vg_fill(v, vg_solid(0xffffff, 235));
    /* the face */
    vg_new(); vg_ellipse(V(x - 5), V(y - 178), V(3.1), V(3.6)); vg_ellipse(V(x + 13), V(y - 178), V(3.1), V(3.6)); vg_fill(v, vg_solid(0x14161a, 256));
    vg_new(); vg_ellipse(V(x - 4), V(y - 179.4), V(1), V(1)); vg_ellipse(V(x + 14), V(y - 179.4), V(1), V(1)); vg_fill(v, vg_solid(0xffffff, 256));
    static const int16_t SM[6][2] = { { -9, -161 }, { -4, -157 }, { 2, -155 }, { 8, -155 }, { 14, -157 }, { 18, -161 } };
    vg_new();
    for (int i = 0; i < 6; i++) vg_ellipse(V(x + SM[i][0]), V(y + SM[i][1]), V(1.7), V(1.7));
    vg_fill(v, vg_solid(0x22252b, 256));
    const vg_stop_t car[2] = { { 0, 0xffa43c, 256 }, { 256, 0xd8600f, 256 } };
    int nose[8] = { V(x + 1), V(y - 174), V(x + 34), V(y - 166), V(x + 34), V(y - 165), V(x + 2), V(y - 165) };
    vg_new(); vg_poly(nose, 4); vg_ellipse(V(x + 2), V(y - 169.5), V(3.5), V(4.6)); vg_fill(v, vg_linear(0, V(y - 175), 0, V(y - 164), car, 2, 256));
    /* the scarf and the buttons */
    const vg_stop_t sc[3] = { { 0, 0xe8483f, 256 }, { 150, 0xc8302c, 256 }, { 256, 0x8c1c1f, 256 } };
    int tail[8] = { V(x + 10), V(y - 146), V(x + 26), V(y - 148), V(x + 33), V(y - 98), V(x + 15), V(y - 95) };
    vg_new(); vg_poly(tail, 4); vg_fill(v, vg_linear(V(x + 10), 0, V(x + 33), 0, sc, 3, 256));
    vg_new(); vg_rrect(V(x - 28), V(y - 153), V(56), V(14), V(7)); vg_fill(v, vg_linear(0, V(y - 154), 0, V(y - 138), sc, 3, 256));
    vg_new(); for (int i = 0; i < 3; i++) vg_rect(V(x + 13 + i * 2), V(y - 130 + i * 12), V(18), V(3)); vg_fill(v, vg_solid(0xf6e9d2, 220));
    for (int i = 0; i < 3; i++) ball(v, V(x + 3), V(y - 126 + i * 17), V(3.3), 0x2b2f37, 256);
}

static void house(vg_t *v, int x, int y)            /* the lower left corner */
{
    glow(v, V(x + 56), V(y - 24), V(150), V(84), 0xffb14a, 74);
    const vg_stop_t w[2] = { { 0, 0x6e4630, 256 }, { 256, 0x3f2618, 256 } };
    vg_new(); vg_rect(V(x), V(y - 54), V(112), V(56)); vg_fill(v, vg_linear(0, V(y - 54), 0, V(y), w, 2, 256));
    vg_new(); for (int i = 1; i < 6; i++) vg_rect(V(x), V(y - 54 + i * 9), V(112), V(1)); vg_fill(v, vg_solid(0x24140c, 130));
    vg_new(); vg_rect(V(x + 78), V(y - 112), V(15), V(38)); vg_fill(v, vg_solid(0x5b3a2b, 256));
    int roof[8] = { V(x - 13), V(y - 50), V(x + 20), V(y - 98), V(x + 92), V(y - 98), V(x + 125), V(y - 50) };
    const vg_stop_t rs[2] = { { 0, 0xffffff, 256 }, { 256, 0xb4c8e4, 256 } };
    vg_new(); vg_poly(roof, 4); vg_rrect(V(x - 16), V(y - 56), V(144), V(11), V(5.5)); vg_rrect(V(x + 75), V(y - 116), V(21), V(8), V(4)); vg_fill(v, vg_linear(0, V(y - 100), 0, V(y - 44), rs, 2, 256));
    for (int i = 0; i < 2; i++) {                   /* the windows */
        int wx = V(x + 14 + i * 62), wy = V(y - 38);
        glow(v, wx + V(12), wy + V(11), V(34), V(30), 0xffc860, 160);
        const vg_stop_t l[2] = { { 0, 0xfff3bd, 256 }, { 256, 0xffb347, 256 } };
        vg_new(); vg_rrect(wx, wy, V(24), V(22), V(2)); vg_fill(v, vg_linear(0, wy, 0, wy + V(22), l, 2, 256));
        vg_new(); vg_rect(wx + V(11), wy, V(2), V(22)); vg_rect(wx, wy + V(10), V(24), V(2)); vg_fill(v, vg_solid(0x4a2c1a, 256));
        vg_new(); vg_rrect(wx - V(2), wy + V(21), V(28), V(4), V(2)); vg_fill(v, vg_solid(0xf2f7fd, 256));
    }
    const vg_stop_t dr[2] = { { 0, 0x8c2a22, 256 }, { 256, 0x5a1813, 256 } };
    vg_new(); vg_rrect(V(x + 46), V(y - 38), V(20), V(40), V(3)); vg_fill(v, vg_linear(0, V(y - 38), 0, V(y), dr, 2, 256));
    vg_new(); vg_ellipse(V(x + 56), V(y - 28), V(5), V(5)); vg_hole(V(x + 56), V(y - 28), V(2.6), V(2.6)); vg_fill(v, vg_solid(0x2f8a4c, 256));
}

static void gift(vg_t *v, int x, int y, int w, int h, uint32_t c, uint32_t band)
{
    const vg_stop_t s[2] = { { 0, vg_mix(c, 0xffffff, 40), 256 }, { 256, lum(c, 150), 256 } };
    vg_new(); vg_rrect(V(x), V(y - h), V(w), V(h), V(2)); vg_fill(v, vg_linear(V(x), V(y - h), V(x + w), V(y), s, 2, 256));
    vg_new(); vg_rect(V(x + w / 2 - 3), V(y - h), V(6), V(h)); vg_rect(V(x), V(y - h * 5 / 8), V(w), V(5)); vg_fill(v, vg_solid(band, 256));
    vg_new(); vg_ellipse(V(x + w / 2 - 6), V(y - h - 4), V(7), V(4.5)); vg_ellipse(V(x + w / 2 + 6), V(y - h - 4), V(7), V(4.5)); vg_ellipse(V(x + w / 2), V(y - h - 2), V(3), V(3)); vg_fill(v, vg_solid(band, 256));
}

static const uint32_t LC[4] = { 0xff4a3d, 0xffd34a, 0x49d8ff, 0x62f07a };

#define LY0 (TREEY - 372)                           /* where they and the star shine */
#define LH  384
static void lights(void)                            /* the tree's lights as they are now, into mid */
{
    vg_t v;
    for (int y = LY0; y < LY0 + LH; y++) memcpy(mid + (long)y * W + TREEX - 120, bg + (long)y * W + TREEX - 120, 240 * 4);
    vg_on(&v, mid, W, H, VG_FLAT);
    for (int i = 0; i < g_nl; i++) {
        int on = (LT[i].c + g_phase) % 4 != 0;
        uint32_t c = LC[LT[i].c];
        if (on) glow(&v, V(LT[i].x), V(LT[i].y), V(13), V(13), c, 190);
        vg_new(); vg_ellipse(V(LT[i].x), V(LT[i].y), V(2.9), V(2.9)); vg_fill(&v, vg_solid(on ? vg_mix(c, 0xffffff, 130) : lum(c, 120), 256));
    }
    int s = g_phase & 1;
    glow(&v, V(TREEX), V(TREEY - 306), V(s ? 62 : 52), V(s ? 62 : 52), 0xffe27a, 200);
    const vg_stop_t g[2] = { { 0, 0xfffbe0, 256 }, { 256, 0xffc22e, 256 } };
    star5(&v, V(TREEX), V(TREEY - 306), V(17), vg_radial(V(TREEX), V(TREEY - 308), V(18), V(18), g, 2, 256));
}

/* fireworks, in the first ten minutes of a year */
#define SPARKS 150
static struct { int x, y, vx, vy, life; uint32_t c; } SP[SPARKS];
static int g_burst;
static int new_year(const sv_now_t *n) { return n->clock && n->mon == 1 && n->day == 1 && !n->h && n->m < 10; }

static void sparks_step(int draw)
{
    if (!draw) {
        if (--g_burst <= 0) {
            int cx = 440 + rnd(300), cy = 46 + rnd(110), n = 50;         /* beside the clock */
            uint32_t c = LC[rnd(4)];
            for (int i = 0; i < SPARKS && n; i++) if (SP[i].life <= 0) {
                int a = rnd(360) * 64, q = 30 + rnd(46);
                SP[i].x = cx * 16; SP[i].y = cy * 16; SP[i].vx = vg_sin(a) * q >> 16; SP[i].vy = vg_cos(a) * q >> 16; SP[i].life = 26 + rnd(14); SP[i].c = vg_mix(c, 0xffffff, rnd(120));
                n--;
            }
            g_burst = 14 + rnd(16);
        }
        for (int i = 0; i < SPARKS; i++) if (SP[i].life > 0) {
            mark((SP[i].x >> 4) - 6, (SP[i].y >> 4) - 6, 13, 13);
            SP[i].x += SP[i].vx; SP[i].y += SP[i].vy; SP[i].vx = SP[i].vx * 15 / 16; SP[i].vy = SP[i].vy * 15 / 16 + 1; SP[i].life--;
            mark((SP[i].x >> 4) - 6, (SP[i].y >> 4) - 6, 13, 13);
        }
        return;
    }
    vg_t v;
    vg_on(&v, F->back, W, H, VG_FLAT);
    for (int i = 0; i < SPARKS; i++) if (SP[i].life > 0) {
        int a = SP[i].life > 12 ? 256 : SP[i].life * 21;
        glow(&v, SP[i].x * 16, SP[i].y * 16, V(5.5), V(5.5), SP[i].c, a);
    }
}

static void winter_fg(void)
{
    vg_t v;
    char a[96], b[24];
    memset(fg, 0, W * H * 4);
    vg_on(&v, fg, W, H, VG_LAYER);
    hhmm(&N, a, sizeof a);
    int x = V(34), w = vg_text_w(VF_LIGHT, V(136), a);
    ltext(&v, VF_LIGHT, V(136), x - V(5), V(126), a, 0xffffff, 256);
    if (N.h12 && N.clock) ltext(&v, VF_LIGHT, V(34), x + w, V(126), N.h < 12 ? "am" : "pm", 0xffffff, 220);
    if (N.clock) {
        int n = snprintf(a, sizeof a, "%s, %d %s", DAY[N.wd], N.day, MON[N.mon - 1]);
        if (N.wx) { temp_text(&N, N.w.temp, b, sizeof b, tunit(&N)); snprintf(a + n, sizeof a - (size_t)n, EMSP EMSP "%s", b); }
        ltext(&v, VF_MEDIUM, V(23), x, V(162), a, 0xffffff, 235);
        int left = days_left(&N);
        a[0] = 0;
        if (N.mon == 1 && N.day <= 7) snprintf(a, sizeof a, "Happy New Year %d", N.year);
        else if (left == 1) snprintf(a, sizeof a, "%02d:%02d:%02d until %d", 23 - N.h, 59 - N.m, 59 - N.s, N.year + 1);
        else if (left <= 31) snprintf(a, sizeof a, "%d days until %d", left, N.year + 1);
        if (a[0]) ltext(&v, VF_MEDIUM, V(23), x, V(194), a, 0xffd98a, 256);
    }
    fg_tiles();
}

static int winter_open(void)
{
    vg_t v;
    vg_on(&v, bg, W, H, VG_FLAT);
    const vg_stop_t s[4] = { { 0, 0x050b26, 256 }, { 110, 0x12265a, 256 }, { 200, 0x35518f, 256 }, { 256, 0x7f8fc0, 256 } };
    vg_new(); vg_rect(0, 0, V(W), V(H)); vg_fill(&v, vg_linear(0, 0, 0, V(372), s, 4, 256));
    stars(&v, 170, 300, 256);
    moon(&v, V(728), V(70), V(29), N.clock ? moon_age(&N) : 128);
    /* mountains with snow on them */
    for (int k = 0; k < 2; k++) {
        static const int16_t PK[2][7][2] = { { { -60, 330 }, { 60, 214 }, { 150, 276 }, { 268, 196 }, { 400, 300 }, { 520, 222 }, { 640, 304 } },
                                             { { 300, 330 }, { 420, 262 }, { 520, 306 }, { 640, 236 }, { 760, 290 }, { 860, 226 }, { 980, 330 } } };
        const vg_stop_t m[2] = { { 0, k ? 0x5a70a8 : 0x6f83b8, 256 }, { 256, k ? 0x3a4f86 : 0x5d72a8, 256 } };
        vg_new(); vg_move(V(PK[k][0][0]), V(400));
        for (int i = 0; i < 7; i++) vg_line(V(PK[k][i][0]), V(PK[k][i][1]));
        vg_line(V(PK[k][6][0]), V(400)); vg_close(); vg_fill(&v, vg_linear(0, V(200), 0, V(350), m, 2, 256));
        for (int i = 1; i < 6; i += 2) {
            int px = PK[k][i][0], py = PK[k][i][1], lx = PK[k][i - 1][0], ly = PK[k][i - 1][1], rx = PK[k][i + 1][0], ry = PK[k][i + 1][1];
            int q[14] = { V(px), V(py), V(px + (rx - px) * 0.42), V(py + (ry - py) * 0.42), V(px + (rx - px) * 0.24), V(py + (ry - py) * 0.34), V(px + (rx - px) * 0.10), V(py + (ry - py) * 0.52),
                          V(px + (lx - px) * 0.10), V(py + (ly - py) * 0.36), V(px + (lx - px) * 0.22), V(py + (ly - py) * 0.52), V(px + (lx - px) * 0.42), V(py + (ly - py) * 0.42) };
            const vg_stop_t w[2] = { { 0, 0xf3f7ff, 256 }, { 256, 0xa9bce4, 256 } };
            vg_new(); vg_poly(q, 7); vg_fill(&v, vg_linear(V(px - 30), 0, V(px + 40), 0, w, 2, 235));
        }
    }
    const vg_stop_t g1[2] = { { 0, 0x93a9d8, 256 }, { 256, 0x7089bf, 256 } }, g2[2] = { { 0, 0xc7d7f0, 256 }, { 256, 0x8ba4d3, 256 } }, g3[2] = { { 0, 0xf1f6fe, 256 }, { 256, 0xa6bce2, 256 } };
    hill(&v, 330, 14, 560, 40, vg_linear(0, V(310), 0, V(380), g1, 2, 256));
    for (int i = 0; i < 26; i++) {                  /* the wood far away */
        int x = i * 32 + rnd(18) - 8, h = 34 + rnd(26);
        fir(&v, x, hill_y(330, 14, 560, 40, x) + 9, h, 0x39508a, 0x4d659f, 0xa9bde2, 3);
    }
    hill(&v, 366, 17, 700, 250, vg_linear(0, V(345), 0, V(430), g2, 2, 256));
    static const int16_t FR[8][2] = { { 398, 96 }, { 452, 128 }, { 716, 150 }, { 770, 112 }, { 350, 74 }, { 18, 104 }, { 676, 92 }, { 196, 82 } };
    for (int i = 7; i >= 0; i--) fir(&v, FR[i][0], hill_y(366, 17, 700, 250, FR[i][0]) + 12, FR[i][1], 0x12315a, 0x2a5a86, 0xe6effb, 4);
    house(&v, 56, 384);
    hill(&v, 424, 16, 930, 330, vg_linear(0, V(400), 0, V(480), g3, 2, 256));
    /* the big tree */
    glow(&v, V(TREEX), V(TREEY + 4), V(250), V(60), 0xffc46a, 130);
    glow(&v, V(TREEX + 20), V(TREEY + 6), V(130), V(18), 0x0a1c3c, 150);
    fir(&v, TREEX, TREEY, 300, 0x0a3324, 0x2f8a57, 0xf4f9ff, 6);
    g_nl = 0;
    for (int t = 0; t < 6; t++) {                   /* garlands from side to side, with lights and balls on them */
        int y = TREEY - 252 + t * 40, half = 15 + t * 10, n = 4 + t * 3 / 2 + 1;
        vg_new();
        int lx = 0, ly = 0;
        for (int i = 0; i <= 16; i++) {
            int x = V(TREEX - half) + V(half) * 2 * i / 16, q = V(y) + (int)((int64_t)vg_sin(i * 180 * 64 / 16) * V(11 + t) >> 16) + V(i * (t & 1 ? -6 : 6) / 16);
            if (i) vg_rod(lx, ly, x, q, V(1.6), V(1.6));
            lx = x; ly = q;
        }
        vg_fill(&v, vg_solid(0xe8c25a, 190));
        for (int i = 0; i < n && g_nl < LIGHTS; i++) {
            int p = (2 * i + 1) * 256 / (2 * n);
            LT[g_nl].x = (int16_t)(TREEX - half + half * 2 * p / 256);
            LT[g_nl].y = (int16_t)(y + (vg_sin(p * 180 * 64 / 256) * (11 + t) >> 16) + p * (t & 1 ? -6 : 6) / 256);
            LT[g_nl].c = (uint8_t)((i + t) % 4); g_nl++;
        }
        for (int i = 0; i < 2 + t / 2; i++) {
            static const uint32_t BC[4] = { 0xd8322c, 0xe6b32e, 0x3f7fe0, 0xc9d2dc };
            int p = (i + 1) * 256 / (3 + t / 2), x = TREEX - half + half * 2 * p / 256, q = y + (vg_sin(p * 180 * 64 / 256) * (11 + t) >> 16) + 13;
            ball(&v, V(x), V(q), V(5.6 + t * 0.35), BC[(i * 3 + t) % 4], 256);
        }
    }
    gift(&v, TREEX - 92, TREEY + 14, 44, 32, 0xc02f2a, 0xf3d36b); gift(&v, TREEX - 44, TREEY + 20, 34, 24, 0x2c6fc4, 0xf2f5f8);
    gift(&v, TREEX + 34, TREEY + 17, 48, 36, 0x2f8a4c, 0xe23b34); gift(&v, TREEX + 88, TREEY + 12, 28, 22, 0xe0b23a, 0xb0282a);
    snowman(&v, 322, 450);
    memcpy(mid, bg, W * H * 4);
    g_phase = 0; g_blink_ms = 0;
    lights();
    winter_fg();
    memset(SP, 0, sizeof SP); g_burst = 0;
    return falls(150, 0);
}

static int winter_frame(int64_t ms, const sv_now_t *was)
{
    int last = N.clock && days_left(&N) == 1;
    if (was->m != N.m || was->clock != N.clock || was->day != N.day || was->wx != N.wx || was->w.at != N.w.at || (last && was->s != N.s)) {
        winter_fg();
        if (last && was->m == N.m) mark(30, 168, 330, 36); else mark(0, 0, 480, 208);
    }
    if (ms - g_blink_ms >= 900) {
        if (g_blink_ms) { g_phase = (g_phase + 1) & 3; lights(); mark(TREEX - 120, LY0, 240, LH); }
        g_blink_ms = ms;
    }
    int fire = new_year(&N);
    int gust = vg_sin((int)(ms / 40 % (360 * 64)));
    int k = fall_steps(ms);
    if (fire) for (int i = 0; i < k; i++) sparks_step(0);
    falls_step(gust * 7 >> 16, k);
    restore(mid);
    if (fire) sparks_step(1);
    falls_draw(0xffffff, 256);
    return 50;
}

/* ======================================================== 5 the scope's clock */
#define PX 226
#define PY 240
#define PR 196
#define QX 604
#define QY 170
#define QR 118
static const uint32_t PH_HI = 0xdcffe6, PH = 0x4dff88, PH_LO = 0x12b34a;
static int g_was_s[4];                              /* the second hand's last places: they glow on */
static int g_liss, g_s64;

/* a trace of the beam: the path that was made, by a width of ... */
static void beam_rods(const int *xy, int n, int w)      /* n points, joined */
{
    vg_new();
    for (int i = 0; i + 1 < n; i++) vg_rod(xy[2 * i], xy[2 * i + 1], xy[2 * i + 2], xy[2 * i + 3], w, w);
}
static void beam(vg_t *v, const int *xy, int n, int a)
{
    beam_rods(xy, n, V(11)); vg_fill(v, vg_solid(PH_LO, a * 34 >> 8));
    beam_rods(xy, n, V(6)); vg_fill(v, vg_solid(PH, a * 70 >> 8));
    beam_rods(xy, n, V(2.4)); vg_fill(v, vg_solid(vg_mix(PH, PH_HI, a / 2 + 40), a));
}
static void beam_text(vg_t *v, int face, int size, int x, int base, const char *s, int a)
{
    for (int i = 0; i < 4; i++) {
        static const int8_t O[4][2] = { { -2, 0 }, { 2, 0 }, { 0, -2 }, { 0, 2 } };
        vg_text(v, face, size, x + V(O[i][0]), base + V(O[i][1]), s, PH_LO, a * 40 >> 8);
    }
    vg_text(v, face, size, x, base, s, vg_mix(PH, PH_HI, 60), a);
}
static void needle(vg_t *v, int deg64, int r0, int r1, int a)
{
    int s = vg_sin(deg64), c = vg_cos(deg64);
    int q[4] = { V(PX) + (int)((int64_t)s * V(r0) >> 16), V(PY) - (int)((int64_t)c * V(r0) >> 16), V(PX) + (int)((int64_t)s * V(r1) >> 16), V(PY) - (int)((int64_t)c * V(r1) >> 16) };
    beam(v, q, 2, a);
}

static void scope_text(void)                        /* the figures at the right, into mid */
{
    vg_t v;
    char a[80], b[24];
    for (int y = 312; y < H; y++) memcpy(mid + (long)y * W + 440, bg + (long)y * W + 440, 360 * 4);
    vg_on(&v, mid, W, H, VG_FLAT);
    if (!N.clock) { beam_text(&v, VF_MEDIUM, V(24), V(470), V(370), "The clock is not set", 256); return; }
    hhmm(&N, a, sizeof a);
    int w = vg_text_w(VF_LIGHT, V(74), a), x = V(QX) - w / 2;
    beam_text(&v, VF_LIGHT, V(74), x, V(372), a, 256);
    if (N.h12) beam_text(&v, VF_LIGHT, V(24), x + w + V(4), V(372), N.h < 12 ? "am" : "pm", 200);
    snprintf(a, sizeof a, "%.3s %d %.3s %d", DAY[N.wd], N.day, MON[N.mon - 1], N.year);
    beam_text(&v, VF_MEDIUM, V(20), V(QX) - vg_text_w(VF_MEDIUM, V(20), a) / 2, V(406), a, 210);
    a[0] = 0;
    if (N.wx) { temp_text(&N, N.w.temp, b, sizeof b, tunit(&N)); snprintf(a, sizeof a, "%.12s" EMSP "%s", b, wx_kind(N.w.code).text); }
    if (!a[0]) return;
    beam_text(&v, VF_MEDIUM, V(20), V(QX) - vg_text_w(VF_MEDIUM, V(20), a) / 2, V(436), a, 210);
    vg_text_c(&v, VF_MEDIUM, V(12), V(QX), V(460), WX_FROM, 0x6fd06a, 150);
}

static void scope_hands(int first)                  /* hour and minute, into mid */
{
    vg_t v;
    int sec = N.h * 3600 + N.m * 60 + N.s;
    for (int y = PY - 160; y < PY + 161; y++) memcpy(mid + (long)y * W + PX - 160, bg + (long)y * W + PX - 160, 321 * 4);
    vg_on(&v, mid, W, H, VG_FLAT);
    if (N.clock) {
        needle(&v, (int)((int64_t)(sec % 43200) * 360 * 64 / 43200), 0, 92, 256);
        needle(&v, (sec % 3600) * 360 * 64 / 3600, 0, 140, 256);
    }
    if (!first) mark(PX - 160, PY - 160, 321, 321);
}

static int scope_open(void)
{
    vg_t v;
    vg_on(&v, bg, W, H, VG_FLAT);
    const vg_stop_t s[3] = { { 0, 0x0a2214, 256 }, { 150, 0x06140c, 256 }, { 256, 0x020604, 256 } };
    vg_new(); vg_rect(0, 0, V(W), V(H)); vg_fill(&v, vg_radial(V(400), V(240), V(560), V(380), s, 3, 256));
    vg_new();                                        /* the graticule */
    for (int i = 1; i < 12; i++) vg_rect(V(400 + (i - 6) * 66) - V(0.5), 0, V(1), V(H));
    for (int i = 0; i < 8; i++) vg_rect(0, V(240 + (i - 4) * 66 + 33) - V(0.5), V(W), V(1));
    vg_fill(&v, vg_solid(0x2c8a55, 58));
    vg_new();
    for (int i = -30; i <= 30; i++) vg_rect(V(400) + i * V(13.2) - V(0.5), V(236), V(1), V(8));
    for (int i = -18; i <= 18; i++) vg_rect(V(396), V(240) + i * V(13.2) - V(0.5), V(8), V(1));
    vg_fill(&v, vg_solid(0x2c8a55, 90));
    /* the face */
    int q[2 * 97];
    for (int i = 0; i <= 96; i++) { q[2 * i] = V(PX) + (int)((int64_t)vg_sin(i * 240) * V(PR) >> 16); q[2 * i + 1] = V(PY) - (int)((int64_t)vg_cos(i * 240) * V(PR) >> 16); }
    beam(&v, q, 97, 230);
    for (int i = 0; i < 60; i++) needle(&v, i * 6 * 64, i % 5 ? PR - 9 : PR - 20, PR - 4, i % 5 ? 120 : 256);
    static const char *const NUM[12] = { "12", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11" };
    for (int i = 0; i < 12; i++) {
        int x = V(PX) + (int)((int64_t)vg_sin(i * 30 * 64) * V(PR - 38) >> 16), y = V(PY) - (int)((int64_t)vg_cos(i * 30 * 64) * V(PR - 38) >> 16);
        beam_text(&v, VF_LIGHT, V(26), x - vg_text_w(VF_LIGHT, V(26), NUM[i]) / 2, y + V(9.4), NUM[i], 220);
    }
    memcpy(mid, bg, W * H * 4);
    scope_hands(1);
    scope_text();
    for (int i = 0; i < 4; i++) g_was_s[i] = -1;
    g_liss = 0; g_s64 = -1;
    return 0;
}

static int scope_frame(int64_t ms, const sv_now_t *was)
{
    vg_t v;
    (void)ms;
    if (was->m != N.m || was->clock != N.clock || was->day != N.day || was->wx != N.wx || was->w.at != N.w.at) { scope_hands(0); scope_text(); mark(440, 312, 360, H - 312); }
    vg_on(&v, F->back, W, H, VG_FLAT);
    if (N.s != g_s64) { for (int i = 3; i > 0; i--) g_was_s[i] = g_was_s[i - 1]; g_was_s[0] = N.clock ? N.s : -1; g_s64 = N.s; }
    for (int i = 0; i < 4; i++) {
        if (g_was_s[i] < 0) continue;
        int a = g_was_s[i] * 6 * 64;
        for (int r = -28; r <= PR - 24; r += 6) mark(PX + (int)((int64_t)vg_sin(a) * r >> 16) - 8, PY - (int)((int64_t)vg_cos(a) * r >> 16) - 8, 17, 17);
    }
    /* the figure at the right: 3 to 2, turning slowly */
    mark(QX - QR - 6, QY - QR - 6, 2 * QR + 12, 2 * QR + 12);
    restore(mid);
    for (int i = 3; i >= 0; i--) {
        if (g_was_s[i] < 0) continue;
        int a = i ? (200 >> i) - (N.ms * (100 >> i) / 1000) : 256;
        needle(&v, g_was_s[i] * 6 * 64, i ? 30 : -26, PR - 26, a);
    }
    g_liss = (g_liss + 40) % (360 * 64);
    static const uint8_t DOT5[25] = { 0, 14, 26, 14, 0, 14, 60, 110, 60, 14, 26, 110, 200, 110, 26, 14, 60, 110, 60, 14, 0, 14, 26, 14, 0 };
    for (int i = 0; i < 1500; i++) {
        int t = i * 360 * 64 / 1500, x = QX + (vg_sin(3 * t + g_liss) * QR >> 16), y = QY + (vg_sin(2 * t) * QR >> 16);
        uint32_t *d = F->back + (long)(y - 2) * W + x - 2;
        for (int j = 0; j < 5; j++, d += W) for (int k = 0; k < 5; k++) d[k] = vg_mix_fast(d[k], 0x86ffae, DOT5[j * 5 + k] * 5u >> 3);
    }
    return 100;
}

/* ================================================================ outside */
static const struct { int (*open)(void); int (*frame)(int64_t, const sv_now_t *); int layer; } FACE[SV_N] = {
    { flip_open, flip_frame, 0 }, { dial_open, dial_frame, 0 }, { weather_open, weather_frame, 1 },
    { winter_open, winter_frame, 1 }, { scope_open, scope_frame, 0 },
};

static void drop_all(void)
{
    for (int i = 0; i < (int)(sizeof A / sizeof A[0]); i++) { free(A[i].px); A[i].px = NULL; }
    for (int i = 0; i < 3; i++) { free(g_cloud[i]); g_cloud[i] = NULL; }
    free(fg); fg = NULL;
    Dn = 0;
}

void sv_close(void)
{
    drop_all();
    free(bg); free(mid); free(g_flake); free(g_hint);
    bg = mid = g_hint = NULL; g_flake = NULL; g_hint_on = 0; g_face = -1;
}

int sv_open(fb_t *fb, int face, const sv_now_t *now, uint32_t seed)
{
    if (face < 0 || face >= SV_N || fb->w != W || fb->h != H) return -1;
    drop_all();
    F = fb; N = *now; g_seed = seed ? seed : 1;
    if (!bg) bg = malloc(W * H * 4);
    if (!mid) mid = malloc(W * H * 4);
    if (FACE[face].layer) fg = calloc(W * H, 4);
    if (!bg || !mid || (FACE[face].layer && !fg)) { sv_close(); return -1; }
    memset(bg, 0, W * H * 4);
    if (FACE[face].open()) { sv_close(); return -1; }
    g_face = face; g_fall_ms = 0;
    mark(0, 0, W, H);
    return 0;
}

int sv_frame(const sv_now_t *now, int64_t ms)
{
    if (g_face < 0) return 1000;
    sv_now_t was = N;
    N = *now;
    int any = 0, next = FACE[g_face].frame(ms, &was);
    if (g_face == SV_FLIP || !N.clock) {
        any = any_mark();
        if (any && g_face != SV_FLIP) restore(mid);
        if (!next) next = N.ms < 1000 ? 1004 - N.ms : 20;
        if (!N.clock && next > 500) next = 500;
        if (!any) { sv_pixels = 0; return next; }
    }
    show();
    return next;
}
