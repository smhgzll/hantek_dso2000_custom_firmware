/* pui.c - nograb.so: dsomod's presentation layer for phoenix's screen.
 *
 * pwave.c draws the traces and ptext.c the text; this draws what phoenix
 * shows around the wave area, in the theme's style (ui = cards):
 *   - the status bar's background and the acquisition state badge (TD,
 *     AUTO, STOP, ... pictures) and the H, D, T letters;
 *   - the channel and generator boxes along the bottom (ch1_on, ch2_off,
 *     gen_on, ... pictures) become rounded cards; their coupling (DCC)
 *     and waveform (sin_on, square_on, ...) pictures become text and
 *     dsomod's own icons; the values on them keep phoenix's strings;
 *   - phoenix's measurement and cursor readouts ("Freq=15.6KHz",
 *     "AY = 400mV") become small cards: caption and value;
 *   - the side menu (667,0 133x480): a gradient panel, its items
 *     (menu_item_*_bg pictures) rounded cards, a value item's box a pill,
 *     the focused item tinted with the accent, with a double border; the
 *     arrows (menu_id, sanjiao) and the knob sign (rotate) dsomod's own;
 *   - the channel, math and trigger level markers at the wave area's left
 *     edge (vb_* pictures): discs in the channel's colour;
 *   - the status bar: phoenix's layout file is served compacted
 *     (pui_layout()), so all of it stays visible beside an open side menu,
 *     where the logo was there is an overview of the record (the record
 *     bar, below) while the screen shows only a part of it, else dsomod's
 *     logo, and at its right end a clock;
 *   - dialogs, popups and toasts: cards (below).
 * It replaces libanolis's drawing calls as phoenix makes them (exported,
 * reached through the PLT, so nograb.so interposes them): what it draws is
 * part of phoenix's own frame (no flicker, no second buffer), and is drawn
 * only when phoenix repaints that widget. A picture it does not know is
 * drawn by libanolis as always.
 *
 * libanolis 20250418:
 *   anolis_canvas_draw_picture(cv, pic, const int src[4], x, y)
 *     src = { x, y, w, h } of the picture; pic = { 1, w, h, BGRA[w*h] }
 *   anolis_canvas_draw_rect(cv, const int rect[4], fill), the paint's colour
 *   canvas: +0 w, +4 h, +8 pixels (0xAARRGGBB), +44 clip list { x, y, w, h,
 *   next at +16 }
 * The pictures' names come from phook.c (the files and resources phoenix
 * loads them from). The layout (800 x 480 window, status bar 0,0 800x31,
 * bottom bar 0,431 800x49) is phoenix 20250418's.
 */
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/syscall.h>
#include <time.h>
#include "theme.h"
#include "phwl.h"
#include "pdraw.h"
#define DFONTS_IDS_ONLY
#include "dfonts.h"
#include "tfield.h"

void *phook_real_fn(const char *lib, const char *name) HIDDEN;
void phook_report(const char *name, const char *state, const char *detail) HIDDEN;
const char *phook_pic_identify(const void *pic) HIDDEN;
void theme_ui(ui_params_t *u) HIDDEN;
void theme_wave_params(wave_params_t *p) HIDDEN;
int phook_in_phoenix(void) HIDDEN;
int pnet_poll(void) HIDDEN;
int pnet_on(void) HIDDEN;
void pnet_draw(const surf_t *s, int x, int y, const ui_params_t *u) HIDDEN;
void pnet_usb(const surf_t *s, int x, int y, const ui_params_t *u) HIDDEN;
/* pdirt.c: only the changed places of the scope's screen */
int pdirt_paint(void *win, int main, void (*real)(void *)) HIDDEN;
int pdirt_update(void *win, int (*real)(void *, void *), void (*paint)(void *)) HIDDEN;
int pdirt_whole(const void *cv, int *c) HIDDEN;
int pdirt_cut(const void *cv, int *src, int *x, int *y) HIDDEN;

#define WIN_W 800
#define WIN_H 480
#define BAR_H 31            /* status bar */
#define GEN_X 425           /* the generator's box */
#define GEN_W 200
#define BOT_Y 431           /* bottom bar */
#define MENU_X 667          /* side menu: 667,0 133x480 */
#define MENU_W 133
#define USB_X 628           /* phoenix's USB stick sign (usb_conn) */
#define NET_X 648           /* the network sign (pnet.c), right of it */
#define NET_Y 448

#define N_OF(a) ((int)(sizeof a / sizeof a[0]))

static int rd_int(const void *p, int off) { int v; memcpy(&v, (const char *)p + off, sizeof v); return v; }
static void *rd_ptr(const void *p, int off) { void *v; memcpy(&v, (const char *)p + off, sizeof v); return v; }

static int is_window(void *cv)
{
    return rd_int(cv, 0) == WIN_W && rd_int(cv, 4) == WIN_H && rd_ptr(cv, 8);
}

/* the canvas's clip rectangles, cut to its size and to (rx, ry, rw, rh) */
static int surfs(void *cv, surf_t *s, int max, int rx, int ry, int rw, int rh)
{
    uint32_t *px = rd_ptr(cv, 8);
    int w = rd_int(cv, 0), h = rd_int(cv, 4), n = 0;
    if (!px || w <= 0 || h <= 0) return 0;
    const char *cl = (const char *)cv + 44;
    for (int i = 0; cl && i < 4 && n < max; i++) {
        int x0 = rd_int(cl, 0), y0 = rd_int(cl, 4);
        int x1 = x0 + rd_int(cl, 8), y1 = y0 + rd_int(cl, 12);
        if (x0 < rx) x0 = rx;
        if (y0 < ry) y0 = ry;
        if (x1 > rx + rw) x1 = rx + rw;
        if (y1 > ry + rh) y1 = ry + rh;
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        if (x1 > w) x1 = w;
        if (y1 > h) y1 = h;
        if (x1 > x0 && y1 > y0) {
            s[n].px = px; s[n].stride = w;
            s[n].x0 = x0; s[n].y0 = y0; s[n].x1 = x1; s[n].y1 = y1;
            n++;
        }
        cl = rd_ptr(cl, 16);
    }
    return n;
}

/* -------------------------------------------------------------- debug */
/* touch /tmp/dsomod-draw-debug and restart phoenix: /tmp/dsomod-draw.log
 * gets each distinct drawing call once (at most 600): function, canvas
 * size, first clip rectangle, the rectangle, the paint's colour */
static void ddlog(const char *fn, void *cv, int x, int y, int w, int h, int a, const char *nm)
{
    static int on = -1, n;
    static uint32_t seen[600];
    if (on < 0) on = syscall(SYS_access, "/tmp/dsomod-draw-debug", 0) == 0;
    if (!on || n >= 600 || !cv) return;
    uint32_t v = 2166136261u;
    const int key[] = { x, y, w, h, a, rd_int(cv, 0), rd_int(cv, 4), rd_int(cv, 24) };
    for (int i = 0; fn[i]; i++) v = (v ^ (unsigned char)fn[i]) * 16777619u;
    for (int i = 0; i < 8; i++) v = (v ^ (uint32_t)key[i]) * 16777619u;
    for (int i = 0; nm && nm[i]; i++) v = (v ^ (unsigned char)nm[i]) * 16777619u;
    for (int i = 0; i < n; i++) if (seen[i] == v) return;
    seen[n++] = v;
    char b[200];
    int l = 0;
    const char *parts[] = { fn, " cv=", NULL };
    for (int i = 0; parts[i]; i++) for (const char *p = parts[i]; *p && l < 60; ) b[l++] = *p++;
    int nums[] = { rd_int(cv, 0), rd_int(cv, 4), rd_int(cv, 44), rd_int(cv, 48), rd_int(cv, 52), rd_int(cv, 56),
                   x, y, w, h, a };
    const char *sep[] = { "x", " clip=", ",", ",", ",", " r=", ",", ",", ",", " a=", " fg=" };
    for (int i = 0; i < 11; i++) {
        int v2 = nums[i], neg = v2 < 0;
        char t[12]; int tl = 0;
        unsigned u2 = neg ? 0u - (unsigned)v2 : (unsigned)v2;
        do { t[tl++] = (char)('0' + u2 % 10); u2 /= 10; } while (u2);
        if (neg) t[tl++] = '-';
        while (tl) b[l++] = t[--tl];
        for (const char *p = sep[i]; *p; ) b[l++] = *p++;
    }
    uint32_t fg = (uint32_t)rd_int(cv, 24);
    for (int s = 28; s >= 0; s -= 4) b[l++] = "0123456789abcdef"[fg >> s & 15];
    if (nm) { b[l++] = ' '; for (int i = 0; nm[i] && l < 190; i++) b[l++] = nm[i]; }
    b[l++] = '\n';
    int fd = (int)syscall(SYS_open, "/tmp/dsomod-draw.log", O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    if (fd < 0) return;
    syscall(SYS_write, fd, b, l);
    syscall(SYS_close, fd);
}

/* ------------------------------------------------------------- cards */
enum { K_CH, K_GEN, K_READOUT, K_MENU, K_VALUE };
typedef struct { void *cv; int x, y, w, h, kind, on; uint32_t col; char label[4]; } card_t;
#define MAXCARD 24
static card_t g_card[MAXCARD];
static unsigned g_ncard;

static card_t *card_put(void *cv, int x, int y, int w, int h)
{
    for (int i = 0; i < MAXCARD; i++)
        if (g_card[i].cv == cv && g_card[i].x == x && g_card[i].y == y) return &g_card[i];
    card_t *c = &g_card[g_ncard++ % MAXCARD];
    memset(c, 0, sizeof *c);
    c->cv = cv; c->x = x; c->y = y; c->w = w; c->h = h;
    return c;
}

static const card_t *card_at(void *cv, int x, int y)
{
    for (int i = 0; i < MAXCARD; i++) {
        const card_t *c = &g_card[i];
        if (c->cv == cv && x >= c->x && x < c->x + c->w && y >= c->y && y < c->y + c->h) return c;
    }
    return NULL;
}

/* ------------------------------------------------------ panels style */
/* theme.h panels = gradient | flat | soft | glass, on a fill (top, bottom),
 * a border's alpha and a corner radius */
static void pn_fill(const ui_params_t *u, uint32_t *top, uint32_t *bot)
{
    if (u->panels == PN_FLAT) *top = *bot = pd_mix(*top, *bot, 128);
    else if (u->panels == PN_SOFT) *top = pd_mix(*top, *bot, 80);
    else if (u->panels == PN_GLASS) *top = pd_mix(*top, u->c[TC_TEXT], 30);
}

static unsigned pn_line(const ui_params_t *u, unsigned a)
{
    if (u->panels == PN_FLAT) return a * 2 / 5;
    if (u->panels == PN_SOFT) return a / 4;
    if (u->panels == PN_GLASS) return a + (256 - a) / 3;
    return a;
}

static int pn_radius(const ui_params_t *u, int r)
{
    return u->panels == PN_SOFT ? (r + 4 > 16 ? 16 : r + 4) : r;
}

/* glass: a light edge along a panel's top */
static void pn_edge(const surf_t *s, const ui_params_t *u, int x, int y, int w, int r)
{
    if (u->panels == PN_GLASS && w > 2 * r + 2)
        pd_rrect(s, x + r, y + 1, w - 2 * r, 1, 0, u->c[TC_TEXT], u->c[TC_TEXT], 70);
}

/* how dark a shadow may be: less on a light theme */
static unsigned shadow_alpha(const ui_params_t *u, unsigned a)
{
    uint32_t c = u->c[TC_SCREEN];
    unsigned l = ((c >> 16 & 255) * 3 + (c >> 8 & 255) * 6 + (c & 255)) / 10;
    if (u->panels == PN_FLAT) return 0;
    return l > 140 ? a * 2 / 5 : a;
}

/* icons = color: the badges and signs each in a theme colour */
static uint32_t icon_col(const ui_params_t *u, char which)
{
    if (u->icons != IC_COLOR) return u->c[TC_ACCENT];
    switch (which) {
    case 'D': return u->c[TC_MATH];
    case 'T': return u->c[TC_RUN];
    case 'W': return u->c[TC_CH2];
    case 'k': return u->c[TC_MATH];      /* the knob sign, the clock's dial */
    default:  return u->c[TC_ACCENT];
    }
}

/* ------------------------------------------------------------ the bars */
static void status_bg(const surf_t *s, const ui_params_t *u)
{
    uint32_t top = pd_mix(u->c[TC_SCREEN], u->c[TC_PANEL], 200), bot = u->c[TC_SCREEN];
    if (u->panels == PN_FLAT) top = bot = pd_mix(top, bot, 128);
    pd_rrect(s, 0, 0, WIN_W, BAR_H, 0, top, bot, 256);
    pd_rrect(s, 0, BAR_H - 1, WIN_W, 1, 0, u->c[TC_ACCENT], u->c[TC_ACCENT], 60);
}

static void bottom_bg(const surf_t *s, const ui_params_t *u)
{
    pd_rrect(s, 0, BOT_Y, WIN_W, WIN_H - BOT_Y, 0, u->c[TC_SCREEN], u->c[TC_SCREEN], 256);
    pd_rrect(s, 0, BOT_Y, WIN_W, 1, 0, u->c[TC_PANEL_HI], u->c[TC_PANEL_HI], 110);
    pnet_draw(s, NET_X, NET_Y, u);
}

/* what is under a widget at (x, y): the bars' background */
static void under(const surf_t *s, int y, const ui_params_t *u)
{
    if (y < BAR_H) status_bg(s, u);
    else if (y >= BOT_Y) bottom_bg(s, u);
}

/* the side menu's panel: a gradient, a hairline on its left, a line under
 * the title */
static void menu_bg(const surf_t *s, const ui_params_t *u)
{
    uint32_t a = u->c[TC_ACCENT];
    uint32_t top = pd_mix(u->c[TC_PANEL], u->c[TC_SCREEN], 60), bot = pd_mix(u->c[TC_PANEL], u->c[TC_SCREEN], 150);
    if (u->panels == PN_FLAT) top = bot = pd_mix(top, bot, 128);
    pd_rrect(s, MENU_X, 0, MENU_W, WIN_H, 0, top, bot, 256);
    pd_rrect(s, MENU_X, 0, 1, WIN_H, 0, a, a, 70);
    pd_rrect(s, MENU_X + 12, 33, MENU_W - 24, 1, 0, a, a, 110);
}

/* a menu item (picture 125 x 72): a card; with a value (K_VALUE) a pill at
 * 6,34 113x28, where phoenix writes the value; focused (on): accent */
static void menu_card(const surf_t *s, const card_t *c, const ui_params_t *u)
{
    menu_bg(s, u);
    uint32_t a = u->c[TC_ACCENT];
    int r = pn_radius(u, u->radius), x = c->x + 2, y = c->y + 1, w = c->w - 4, h = c->h - 2;
    int soft = u->panels == PN_SOFT;
    uint32_t top = pd_mix(u->c[TC_PANEL], u->c[TC_PANEL_HI], 170), bot = pd_mix(u->c[TC_PANEL], u->c[TC_PANEL_HI], 70);
    pn_fill(u, &top, &bot);
    if (c->on) { top = pd_mix(top, a, soft ? 120 : 70); bot = pd_mix(bot, a, soft ? 80 : 40); }
    pd_rrect(s, x, y, w, h, r, top, bot, 256);
    pd_rrect_line(s, x, y, w, h, r, c->on ? a : u->c[TC_PANEL_HI], c->on ? (soft ? 150 : 230) : pn_line(u, 150));
    if (c->on && !soft) pd_rrect_line(s, x + 1, y + 1, w - 2, h - 2, r > 1 ? r - 1 : 0, a, 140);
    pn_edge(s, u, x, y, w, r);
    if (c->kind != K_VALUE) return;
    int pr = r >= 6 ? 14 : r + 2;
    if (u->panels == PN_FLAT) pr = r;
    uint32_t f = u->c[TC_FIELD];
    uint32_t ft = c->on ? pd_mix(u->c[TC_PANEL_HI], a, 170) : f;
    uint32_t fb = c->on ? pd_mix(u->c[TC_PANEL], a, 140) : pd_mix(f, u->c[TC_PANEL_HI], 60);
    pd_rrect(s, c->x + 6, c->y + 34, 113, 28, pr, ft, fb, 256);
    pd_rrect_line(s, c->x + 6, c->y + 34, 113, 28, pr, c->on ? a : u->c[TC_PANEL_HI], c->on ? 200 : pn_line(u, 200));
}

/* ------------------------------------------------------- card drawing */
static void card_bg(const surf_t *s, const card_t *c, const ui_params_t *u)
{
    under(s, c->y, u);
    int r = pn_radius(u, u->radius);
    unsigned tint = (unsigned)u->card_tint * 256 / 100;
    uint32_t top = pd_mix(u->c[TC_PANEL], u->c[TC_PANEL_HI], 150), bot = u->c[TC_PANEL];
    pn_fill(u, &top, &bot);
    if (c->on && c->kind != K_READOUT) { top = pd_mix(top, c->col, 26 + tint * 50 / 256); bot = pd_mix(bot, c->col, tint * 24 / 256); }
    pd_rrect(s, c->x, c->y, c->w, c->h, r, top, bot, 256);
    pd_rrect_line(s, c->x, c->y, c->w, c->h, r, c->on ? c->col : u->c[TC_TEXT_DIM], pn_line(u, c->on ? 170 : 80));
    pn_edge(s, u, c->x, c->y, c->w, r);
    if (c->kind == K_READOUT || !c->label[0]) return;
    /* the channel's tab: a disc with its number */
    int d = 20, tx = c->x + 5, ty = c->y + (c->h - d) / 2;
    uint32_t tc = c->on ? c->col : pd_mix(u->c[TC_PANEL], u->c[TC_TEXT_DIM], 150);
    pd_rrect(s, tx, ty, d, d, d / 2, tc, tc, 256);
    int lw = pd_text_w(DFACE_UI14, c->label);
    pd_text(s, DFACE_UI14, c->label, tx + (d - lw + 1) / 2, ty + 15, c->on ? u->c[TC_SCREEN] : u->c[TC_PANEL]);
}

/* --------------------------------------------- dialogs, popups, toasts */
/* libanolis paints a dialog (help, busy/saving popups, toasts, message and
 * item popups) as a window of its own on the same 800 x 480 picture, with
 * the canvas clipped to the window: its background is a draw_rect of
 * exactly the clip rectangle in the widget's colour, then (by widget
 * attributes) a rounded fill and a border of the same size, children's
 * fills, pictures and text. The scope screen and the side menu are painted
 * with other clips (all of the window; 667,0 133x480). So a fill of
 * exactly a clip that is neither of those is a dialog's background: it
 * becomes a card (shadow, gradient, border), and the dialog's own borders
 * are left out. Fills inside it in phoenix's panel colours repaint the card
 * there (a title row gets a tinted band), a rounded border inside it is a
 * track (the progress bar), the progress steps (progress_div) are accent
 * segments. Text keeps phoenix's places; phoenix's fixed bright colours on
 * it (the toast's 0xf5f5f5, the busy popup's green) become the text colour.
 * The dialog's window covers the wave area under it (phoenix clips the
 * wave copy by other windows), so the card's rounded corners show the wave
 * area's background colour at that row. */
#define WAVE_Y 30
#define WAVE_H 401
#define MAXDLG 4
typedef struct { int x, y, w, h, band; } dlg_t;
static dlg_t g_dlg[MAXDLG];
static unsigned g_ndlg;

static void clip_now(void *cv, int *c)
{
    c[0] = rd_int(cv, 44); c[1] = rd_int(cv, 48); c[2] = rd_int(cv, 52); c[3] = rd_int(cv, 56);
}

/* the window being painted, as its clip shows it (pdirt.c clips the scope's
 * screen to its changed places) */
static void clip0(void *cv, int *c) { if (!pdirt_whole(cv, c)) clip_now(cv, c); }

/* a window's clip that is not the scope screen or the side menu */
static int dlg_clip(const int *c)
{
    if (c[2] <= 0 || c[3] <= 0 || (c[0] == 0 && c[1] == 0 && c[2] >= WIN_W && c[3] >= WIN_H)) return 0;
    return !(c[0] >= MENU_X - 1 && c[1] == 0 && c[3] == WIN_H);
}

static dlg_t *dlg_find(const int *c)
{
    for (int i = 0; i < MAXDLG; i++)
        if (g_dlg[i].w && g_dlg[i].x == c[0] && g_dlg[i].y == c[1] && g_dlg[i].w == c[2] && g_dlg[i].h == c[3])
            return &g_dlg[i];
    return NULL;
}

static dlg_t *dlg_add(const int *c)
{
    dlg_t *d = dlg_find(c);
    if (d) return d;
    d = &g_dlg[g_ndlg++ % MAXDLG];
    d->x = c[0]; d->y = c[1]; d->w = c[2]; d->h = c[3]; d->band = 0;
    return d;
}

/* what the wave area or the bars show at row y */
static uint32_t backdrop(int y, const ui_params_t *u)
{
    if (y < WAVE_Y || y >= WAVE_Y + WAVE_H) return u->c[TC_SCREEN];
    return pd_mix(u->c[TC_BG], u->c[TC_BG2], (unsigned)((y - WAVE_Y) * 256 / WAVE_H));
}

static int dlg_radius(const dlg_t *d, const ui_params_t *u)
{
    int r = pn_radius(u, u->radius);
    r = r > 12 ? 12 : r;
    return r > d->h / 3 ? d->h / 3 : r;
}

static void dlg_card(const surf_t *s, const dlg_t *d, const ui_params_t *u)
{
    int x = d->x, y = d->y, w = d->w - 1, h = d->h - 2, r = dlg_radius(d, u);
    uint32_t a = u->c[TC_ACCENT], hi = u->c[TC_PANEL_HI];
    pd_rrect(s, d->x, d->y, d->w, d->h, 0, backdrop(d->y, u), backdrop(d->y + d->h - 1, u), 256);
    unsigned sh = shadow_alpha(u, 110);
    if (sh) pd_rrect(s, x + 1, y + 2, w, h, r + 1, 0, 0, sh);                   /* shadow */
    uint32_t top = pd_mix(u->c[TC_PANEL], hi, 120), bot = pd_mix(u->c[TC_PANEL], u->c[TC_SCREEN], 70);
    pn_fill(u, &top, &bot);
    pd_rrect(s, x, y, w, h, r, top, bot, 256);
    if (d->band > 0) {                                                          /* title row */
        surf_t t = *s;
        if (t.y1 > y + d->band) t.y1 = y + d->band;
        pd_rrect(&t, x, y, w, d->band + r + 1, r, pd_mix(top, a, 70), pd_mix(top, a, 36), 256);
        pd_rrect(s, x + 1, y + d->band, w - 2, 1, 0, a, a, 120);
    }
    if (u->panels != PN_FLAT) pd_rrect(s, x + r, y + 1, w - 2 * r, 1, 0, hi, hi, 140);   /* top light */
    pn_edge(s, u, x, y, w, r);
    pd_rrect_line(s, x, y, w, h, r, pd_mix(hi, a, 120), pn_line(u, 220));
}

/* draw_rect on the window inside a dialog: 1 when done here */
static int dlg_rect(void *cv, const int *r, int fill, const ui_params_t *u)
{
    int c[4];
    clip0(cv, c);
    if (!dlg_clip(c)) return 0;
    surf_t s[4];
    dlg_t *d = dlg_find(c);
    if (fill && r[0] == c[0] && r[1] == c[1] && r[2] == c[2] && r[3] == c[3]) {
        d = dlg_add(c);                               /* the dialog's background */
        int n = surfs(cv, s, 4, c[0], c[1], c[2], c[3]);
        for (int k = 0; k < n; k++) dlg_card(&s[k], d, u);
        return 1;
    }
    if (!d) return 0;
    if (!fill) return r[0] == d->x + 1 && r[1] == d->y + 1 && r[2] == d->w - 2 && r[3] == d->h - 2;
    /* a child's fill in phoenix's panel colours: the card again there */
    uint32_t f = (uint32_t)rd_int(cv, 24) & 0xffffff;
    if (f != u->c[TC_PANEL] && f != u->c[TC_SCREEN] && f != u->c[TC_TEXT_DIM] && f != u->c[TC_FIELD_TEXT] &&
        f != u->c[TC_BG])
        return 0;
    if (r[1] <= d->y + 2 && r[3] >= 18 && r[3] <= 44 && r[2] >= d->w / 2) d->band = r[1] + r[3] - d->y;
    int n = surfs(cv, s, 4, d->band && r[1] <= d->y + 2 ? d->x : r[0], r[1],
                  d->band && r[1] <= d->y + 2 ? d->w : r[2], r[3]);
    for (int k = 0; k < n; k++) dlg_card(&s[k], d, u);
    return 1;
}

/* the rounded fills and borders libanolis adds to a widget: the dialog's
 * own ones are left out (the card has them); a row across the top is the
 * title band; any other one inside it is a sunken track (a list, a
 * progress bar, a scroll bar's groove). A fill comes before the border of
 * the same widget, so a border repeats the fill only when there was none */
static int g_rfill[4];

static int dlg_round(void *cv, int x, int y, int w, int h, int border)
{
    ui_params_t u;
    theme_ui(&u);
    if (!u.on || !cv || !is_window(cv)) return 0;
    int c[4];
    clip0(cv, c);
    dlg_t *d = dlg_clip(c) ? dlg_find(c) : NULL;
    if (!d) return 0;
    if (x == d->x && y == d->y && w == d->w && h == d->h) return 1;
    int title = y <= d->y + 2 && h >= 18 && h <= 44 && w >= d->w / 2;
    int same = g_rfill[0] == x && g_rfill[1] == y && g_rfill[2] == w && g_rfill[3] == h;
    surf_t s[4];
    int n;
    if (!border) {
        g_rfill[0] = x; g_rfill[1] = y; g_rfill[2] = w; g_rfill[3] = h;
        if (title) {
            d->band = y + h - d->y;
            n = surfs(cv, s, 4, d->x, y, d->w, h);
            for (int k = 0; k < n; k++) dlg_card(&s[k], d, &u);
            return 1;
        }
    } else if (title && same) {
        return 1;                                   /* the band has its line */
    }
    if (w < 8 || h < 8) return 0;
    int m = w < h ? w : h, rr = m / 2 > 6 ? 6 : m / 2;
    uint32_t tr = pd_mix(u.c[TC_SCREEN], u.c[TC_PANEL], 90);
    n = surfs(cv, s, 4, x, y, w, h);
    for (int k = 0; k < n; k++) {
        if (!border || !same) pd_rrect(&s[k], x, y, w, h, rr, pd_mix(tr, u.c[TC_SCREEN], 120), tr, 256);
        if (border) pd_rrect_line(&s[k], x, y, w, h, rr, u.c[TC_PANEL_HI], 220);
    }
    return 1;
}

/* the marked row of a list: phoenix and libanolis paint it as a bar in a
 * fixed purple, pixel by pixel, and then round its corners with four black
 * quarters (2 = top left, 3 = bottom left, 1 = top right, 4 = bottom right;
 * x, y the arc's centre, 5 its radius). Here the quarters are left out and
 * with the last one the card comes back with the theme's accent bar on it.
 * 1 when done here */
#define BAR_FB 0xfe01b6u                              /* the purple, framebuffer order */
static int dlg_bar(void *cv, int x, int y, int r, int corner)
{
    static struct { void *cv; int x0, y0, x1, y1; } b;
    if (corner == 2) {
        b.cv = NULL;
        ui_params_t u;
        theme_ui(&u);
        if (!u.on || !cv || !is_window(cv) || r != 5 || x < 5 || y < 5 || x >= WIN_W || y >= WIN_H) return 0;
        int c[4];
        clip0(cv, c);
        if (!dlg_clip(c) || !dlg_find(c) || (((uint32_t *)rd_ptr(cv, 8))[y * WIN_W + x] & 0xffffff) != BAR_FB) return 0;
        b.cv = cv; b.x0 = x - r; b.y0 = y - r;
        return 1;
    }
    if (!b.cv || cv != b.cv || r != 5) return 0;
    if (corner == 3) b.y1 = y + r + 1;
    if (corner == 1) b.x1 = x + r + 1;
    if (corner != 4) return 1;
    b.cv = NULL;
    ui_params_t u;
    theme_ui(&u);
    int c[4];
    clip0(cv, c);
    dlg_t *d = dlg_find(c);
    if (!d) return 1;
    surf_t s[4];
    int n = surfs(cv, s, 4, b.x0, b.y0, b.x1 - b.x0, b.y1 - b.y0), rr = dlg_radius(d, &u);
    if (rr > 6) rr = 6;
    for (int k = 0; k < n; k++) {
        dlg_card(&s[k], d, &u);
        pd_rrect(&s[k], b.x0, b.y0, b.x1 - b.x0, b.y1 - b.y0, rr, u.c[TC_ACCENT], u.c[TC_ACCENT], 120);
        pd_rrect_line(&s[k], b.x0, b.y0, b.x1 - b.x0, b.y1 - b.y0, rr, u.c[TC_ACCENT], 230);
    }
    return 1;
}

typedef void (*qarc_t)(void *, int, int, int, int);
void anolis_canvas_draw_90d_arc_fill(void *cv, int x, int y, int r, int corner)
{
    static qarc_t real;
    if (!real) real = (qarc_t)phook_real_fn("libanolis", "anolis_canvas_draw_90d_arc_fill");
    if (!dlg_bar(cv, x, y, r, corner) && real) real(cv, x, y, r, corner);
}

/* the delay and channel offset popup: phoenix draws it on its own 100 x 28
 * panel of the wave plot (an outline 150 x 28 in grey, then a fill 149 x 27
 * in near black, then the text at 5,5); the panel is composited onto the
 * wave area with straight alpha, so the pill here really is rounded and a
 * little translucent. Its width follows the text (pui_text). */
static void *g_pop_cv;
static int g_pop_skip;

static void pop_draw(void *cv, int w, const ui_params_t *u)
{
    uint32_t *px = rd_ptr(cv, 8);
    if (!px) return;
    memset(px, 0, 100 * 28 * sizeof *px);
    surf_t s = { px, 100, 0, 0, 100, 28 };
    int r = u->radius > 9 ? 9 : u->radius;
    if (w > 100) w = 100;
    pd_rrect(&s, 0, 0, w, 27, r, pd_mix(u->c[TC_PANEL], u->c[TC_PANEL_HI], 150), u->c[TC_PANEL], 232);
    pd_rrect_line(&s, 0, 0, w, 27, r, u->c[TC_ACCENT], 210);
}

static int pop_rrect(void *cv, const int *r, int fill)
{
    if (rd_int(cv, 0) != 100 || rd_int(cv, 4) != 28) return 0;
    ui_params_t u;
    theme_ui(&u);
    if (!u.on) return 0;
    if (!fill && r[0] == 0 && r[1] == 0 && r[2] == 150 && r[3] == 28) {
        pop_draw(cv, 100, &u);
        g_pop_cv = cv; g_pop_skip = 1;
        return 1;
    }
    if (fill && g_pop_skip && cv == g_pop_cv && r[0] == 1 && r[1] == 1 && r[2] == 149 && r[3] == 27) {
        g_pop_skip = 0;
        return 1;
    }
    return 0;
}

/* ------------------------------------------------------------ icons */
/* 1/16 pixel points in a 39 x 17 box */
static const int16_t IC_SINE[] = {
    64, 136, 85, 115, 105, 96, 126, 79, 147, 67, 167, 59, 188, 56, 209, 59, 229, 67, 250, 79, 271, 96,
    291, 115, 312, 136, 333, 157, 353, 176, 374, 193, 395, 205, 415, 213, 436, 216, 457, 213, 477, 205,
    498, 193, 519, 176, 539, 157, 560, 136,
};
static const int16_t IC_SQUARE[] = {
    64, 208, 64, 64, 192, 64, 192, 208, 320, 208, 320, 64, 448, 64, 448, 208, 560, 208,
};
static const int16_t IC_RAMP[] = { 64, 208, 288, 64, 288, 208, 512, 64, 512, 208 };
static const int16_t IC_ARB[] = {
    64, 144, 128, 64, 192, 176, 240, 112, 304, 192, 368, 80, 432, 144, 496, 96, 560, 160,
};
static const int16_t IC_DC[] = { 64, 136, 560, 136 };
static const int16_t IC_EXP[] = { 64, 208, 160, 195, 256, 176, 352, 154, 448, 122, 512, 93, 560, 64 };

static const struct { const char *name; const int16_t *pts; int n; } ICONS[] = {
    { "sin_on", IC_SINE, sizeof IC_SINE / 4 }, { "square_on", IC_SQUARE, sizeof IC_SQUARE / 4 },
    { "ramp_on", IC_RAMP, sizeof IC_RAMP / 4 }, { "rab_on", IC_ARB, sizeof IC_ARB / 4 },
    { "DC6", IC_DC, sizeof IC_DC / 4 }, { "EXP5", IC_EXP, sizeof IC_EXP / 4 },
};

/* ------------------------------------------------------- the status bar */
/* phoenix 20250418's layout of the scope's screen (res/layout/
 * ia_sing_wnd_layout.xml) puts a 129 pixel logo at the left of the status
 * bar and its values up to x 765, under the side menu when that is open.
 * With the theme's cards, phoenix reads a copy instead where the logo's box
 * is 118 pixels (the record bar) and the values sit closer, ending at 654:
 * texts are centred in their boxes, and each box still holds phoenix's
 * longest string (the sample rate's without needless zeros: pui_short).
 * Only xpos and width change; nothing else in the file. */
#define LAYOUT_OUT "/tmp/dsomod-theme/ia_sing_wnd_layout.xml"
static const struct { const char *id; int x, w; } LAYOUT[] = {
    { "iv_sing_wnd_hantek", 6, 118 }, { "iv_sing_wnd_acq_status", 130, 68 },
    { "iv_sing_wnd_time_base", 204, 20 }, { "tv_sing_wnd_time_base", 226, 54 },
    { "tv_sing_wnd_sample_rate", 284, 102 }, { "tv_sing_wnd_store_depth", 390, 56 },
    { "iv_sing_wnd_delay", 452, 20 }, { "tv_sing_wnd_trigtime", 474, 82 },
    { "iv_sing_wnd_trig_value", 560, 20 }, { "iv_sing_wnd_trig_info", 584, 70 },
};
#define DELAY_FROM 420      /* a time at x >= this in the status bar is D */

/* attr="N" in the element whose id is id: N becomes v; 0 if not there */
static int set_attr(char *b, int cap, const char *id, const char *attr, int v)
{
    char key[64], val[16];
    int kl = 0, vl = 0;
    for (const char *p = "id=\"@+id/"; *p && kl < 60; ) key[kl++] = *p++;
    for (const char *p = id; *p && kl < 60; ) key[kl++] = *p++;
    if (kl >= 60) return 0;
    key[kl++] = '"'; key[kl] = 0;
    char *e = strstr(b, key);
    if (!e || strstr(e + 1, key)) return 0;           /* exactly once */
    char *end = strchr(e, '>');
    size_t al = strlen(attr);
    char *a = e;
    while ((a = strstr(a + 1, attr)) && end && a < end && !(a[al] == '=' && a[al + 1] == '"')) ;
    if (!a || !end || a > end) return 0;
    char *q0 = a + al + 2, *q1 = strchr(q0, '"');
    if (!q1 || q1 > end) return 0;
    if (v < 0 || v > 9999) return 0;
    char t[8]; int tl = 0;
    do { t[tl++] = (char)('0' + v % 10); v /= 10; } while (v);
    while (tl) val[vl++] = t[--tl];
    int len = (int)strlen(b), d = vl - (int)(q1 - q0);
    if (len + d >= cap) return 0;
    memmove(q1 + d, q1, (size_t)(len - (q1 - b)) + 1);
    memcpy(q0, val, (size_t)vl);
    return 1;
}

/* attr="N" in the element whose id is id -> N; -1 if not there */
static int get_attr(const char *b, const char *id, const char *attr)
{
    char key[64];
    int kl = 0;
    for (const char *p = "id=\"@+id/"; *p && kl < 60; ) key[kl++] = *p++;
    for (const char *p = id; *p && kl < 60; ) key[kl++] = *p++;
    if (kl >= 60) return -1;
    key[kl++] = '"'; key[kl] = 0;
    const char *e = strstr(b, key);
    if (!e || strstr(e + 1, key)) return -1;           /* exactly once */
    const char *end = strchr(e, '>'), *a = e;
    size_t al = strlen(attr);
    while ((a = strstr(a + 1, attr)) && end && a < end && !(a[al] == '=' && a[al + 1] == '"')) ;
    if (!a || !end || a > end) return -1;
    int v = 0, nd = 0;
    for (const char *q = a + al + 2; *q >= '0' && *q <= '9' && nd < 5; q++, nd++) v = v * 10 + (*q - '0');
    return nd && a[al + 2 + nd] == '"' ? v : -1;
}

/* util_xml_parser_create (through ptheme.c's theme_skin()): the scope
 * screen's layout -> the compact copy, while the theme's cards are on when
 * phoenix starts; NULL keeps phoenix's own */
static int g_layout;                                   /* 1 compact, -1 phoenix's */
static int g_stock[N_OF(LAYOUT)][4], g_stock_ok;      /* phoenix's x y w h of the ten */
/* after a renderer switch: the scope screen's updates left in which the
 * whole window is invalidated again (see full_copy), and whether phoenix has
 * since begun a new paint of it (its status bar background, drawn first) */
static int g_repaint, g_repainted, g_repaint_on;
static int g_repaints;                  /* the last switch's invalidates (theme stats) */

HIDDEN int pui_repaints(void) { return g_repaints; }

HIDDEN const char *pui_layout(const char *path)
{
    static const char tail[] = "layout/ia_sing_wnd_layout.xml";
#define made g_layout
    size_t pl = path ? strlen(path) : 0, tl = sizeof tail - 1;
    if (pl < tl || strcmp(path + pl - tl, tail) || !phook_in_phoenix()) return NULL;
    if (made) return made > 0 ? LAYOUT_OUT : NULL;
    made = -1;
    static char b[12288];
    int fd = (int)syscall(SYS_open, path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return NULL;
    int n = (int)syscall(SYS_read, fd, b, sizeof b / 2);
    syscall(SYS_close, fd);
    if (n <= 0 || n >= (int)sizeof b / 2) return NULL;
    b[n] = 0;
    /* phoenix's own places, to move the ten back and forth later */
    g_stock_ok = 1;
    for (int i = 0; i < N_OF(LAYOUT); i++) {
        static const char *const at[4] = { "xpos", "ypos", "width", "height" };
        for (int k = 0; k < 4; k++)
            if ((g_stock[i][k] = get_attr(b, LAYOUT[i].id, at[k])) < 0) g_stock_ok = 0;
    }
    ui_params_t u;
    theme_ui(&u);
    if (!u.on) return NULL;
    for (int i = 0; i < N_OF(LAYOUT); i++)
        if (!set_attr(b, sizeof b, LAYOUT[i].id, "xpos", LAYOUT[i].x) ||
            !set_attr(b, sizeof b, LAYOUT[i].id, "width", LAYOUT[i].w)) return NULL;
    syscall(SYS_mkdir, "/tmp/dsomod-theme", 0755);
    fd = (int)syscall(SYS_open, LAYOUT_OUT ".tmp", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return NULL;
    int len = (int)strlen(b), w = (int)syscall(SYS_write, fd, b, len);
    syscall(SYS_close, fd);
    if (w != len || syscall(SYS_rename, LAYOUT_OUT ".tmp", LAYOUT_OUT)) return NULL;
    made = 1;
    return LAYOUT_OUT;
#undef made
}

/* Display > Renderer switched while phoenix runs: the ten move to the
 * other layout in place (anolis_widget_move_resize), so the status bar
 * follows without a restart. They are found among the scope window's
 * children by the box each has now (x and y exact; width and height within
 * 1, as anolis_widget_move_resize makes them even): the first child at +0x1c, the next at
 * +0x14 (libanolis 20250418; its anolis_widget_last_child walks the same
 * fields, and its code is checked first). Each must be found exactly once,
 * or nothing moves and the layout stays until phoenix restarts. */
#define LASTCHILD_N 0x78
#define LASTCHILD_H 0xb956231eu
typedef void (*wmove_t)(void *, int, int, int, int);

static void lay_rect(int i, int compact, int r[4])
{
    r[0] = compact ? LAYOUT[i].x : g_stock[i][0];
    r[1] = g_stock[i][1];
    r[2] = compact ? LAYOUT[i].w : g_stock[i][2];
    r[3] = g_stock[i][3];
}

/* 1 when libanolis is the build whose widget and window fields this file
 * reads (anolis_widget_last_child's code as a fingerprint) */
static int anolis_known(void)
{
    static int known;
    if (!known) {
        const uint8_t *lc = phook_real_fn("libanolis", "anolis_widget_last_child");
        uint32_t h = 2166136261u;
        for (int i = 0; lc && i < LASTCHILD_N; i++) h = (h ^ lc[i]) * 16777619u;
        known = lc && h == LASTCHILD_H ? 1 : -1;
    }
    return known > 0;
}

/* libanolis's flush_dirty paints the window, hands the bound of its dirty
 * rectangles (window data +0xb0) to anolis_window_update, which copies that
 * part of the canvas to the screen, and only then empties the list: a
 * rectangle invalidated inside that call is thrown away. 1 when this call
 * copies the whole window because the list holds our whole-window rectangle,
 * so the switched screen has reached the LCD. */
static int full_copy(void *win, const void *arg)
{
    const int *a = arg;
    if (!a || a[0] > 0 || a[1] > 0 || a[0] + a[2] < WIN_W || a[1] + a[3] < WIN_H) return 0;
    const char *wd = *(const char * const *)((const char *)win + 0x3c);
    const int *d = wd ? *(const int * const *)(wd + 0xb0) : NULL;
    for (int k = 0; d && k < 64; k++, d = *(const int * const *)(d + 4))
        if (d[0] == 0 && d[1] == 0 && d[2] == WIN_W && d[3] == WIN_H) return 1;
    return 0;
}

/* 1 when the ten were moved */
static int layout_switch(void *win, int compact, int (*rect)(void *, int *))
{
    static int state;                       /* 0 not checked, 1 can move, -1 cannot */
    static wmove_t mv;
    if (!win || !g_layout || !rect || (compact ? g_layout > 0 : g_layout < 0)) return 0;
    if (!state) {
        mv = (wmove_t)phook_real_fn("libanolis", "anolis_widget_move_resize");
        state = g_stock_ok && mv && anolis_known() ? 1 : -1;
        phook_report("layout_switch", state > 0 ? "on" : "stock",
                     state > 0 ? "the status bar follows Display > Renderer" :
                     !g_stock_ok ? "phoenix's layout file not read" : "libanolis's widget code differs");
    }
    if (state < 0) return 0;
    void *w[N_OF(LAYOUT)] = { 0 };
    int n = 0;
    void *c = *(void **)((char *)win + 0x1c);
    for (int k = 0; c && k < 64; k++, c = *(void **)((char *)c + 0x14)) {
        int r[4] = { 0, 0, 0, 0 };
        rect(c, r);
        for (int i = 0; i < N_OF(LAYOUT); i++) {
            int e[4];
            lay_rect(i, g_layout > 0, e);
            if (r[0] == e[0] && r[1] == e[1] && r[2] >= e[2] - 1 && r[2] <= e[2] + 1 &&
                r[3] >= e[3] - 1 && r[3] <= e[3] + 1) {
                if (w[i]) { state = -1; phook_report("layout_switch", "stock", "two widgets in one place"); return 0; }
                w[i] = c;
                n++;
            }
        }
    }
    if (n != N_OF(LAYOUT)) {
        state = -1;
        phook_report("layout_switch", "stock", "the status bar's widgets were not all found");
        return 0;
    }
    for (int i = 0; i < N_OF(LAYOUT); i++) {
        int e[4];
        lay_rect(i, compact, e);
        mv(w[i], e[0], e[1], e[2], e[3]);
    }
    g_layout = compact ? 1 : -1;
    return 1;
}

/* ------------------------------------------------------- the record bar */
/* An overview of the record, as bench scopes show one: the record as a
 * track, the part the screen shows as a bracket, the trigger as a mark.
 * Everything comes from what phoenix writes in the status bar: H (time a
 * division; the wave area is 770 pixels at 50 a division, 15.4 divisions),
 * D (the screen's centre from the trigger), the sample rate and the record
 * length (points), and the state badge. While the scope runs, the record is
 * centred on the screen (the FPGA's pre- and post-trigger times move with D,
 * their sum stays: emu/suniv/README.md), so record = points / rate around D.
 * When it stops, that record is kept, and changing H or D then moves the
 * bracket over it. In roll mode the screen is the record. */
#define DIVS_HALF 7.7
static struct {
    double tb, sr, pts, delay;          /* from the texts; 0 = not seen yet */
    int stopped, roll;
    double rec_t, rec_c;                /* the record: length, centre (s from the trigger) */
    int rec_ok;
    int bx, by, bw, bh;                 /* the box last drawn in (the logo's) */
    uint32_t drawn, want;               /* geometry signatures */
} RB = { .bx = 6, .by = 2, .bw = 118, .bh = 26 };

/* "-1.2us", "5.00MSa/s", "4Kpt": the value in base units and what follows */
static int si_value(const char *s, int n, double *out, const char **unit)
{
    if (n < 0) n = (int)strlen(s);
    int i = 0, digits = 0, neg = 0;
    double v = 0, f = 0.1, m = 1;
    while (i < n && s[i] == ' ') i++;
    if (i < n && (s[i] == '-' || s[i] == '+')) neg = s[i++] == '-';
    while (i < n && s[i] >= '0' && s[i] <= '9') { v = v * 10 + (s[i++] - '0'); digits++; }
    if (i < n && s[i] == '.')
        for (i++; i < n && s[i] >= '0' && s[i] <= '9'; i++, f /= 10) { v += (s[i] - '0') * f; digits++; }
    if (!digits) return 0;
    if (i + 1 < n && (unsigned char)s[i] == 0xc2 && (unsigned char)s[i + 1] == 0xb5) { m = 1e-6; i += 2; }
    else if (i < n) switch (s[i]) {
        case 'n': m = 1e-9; i++; break;
        case 'u': m = 1e-6; i++; break;
        case 'm': m = 1e-3; i++; break;
        case 'k': case 'K': m = 1e3; i++; break;
        case 'M': m = 1e6; i++; break;
        case 'G': m = 1e9; i++; break;
    }
    *out = (neg ? -v : v) * m;
    *unit = s + i;
    return 1;
}

static void rec_update(void)
{
    if (RB.roll && RB.tb > 0) { RB.rec_t = 2 * DIVS_HALF * RB.tb; RB.rec_c = RB.delay; RB.rec_ok = 1; }
    else if ((!RB.stopped || !RB.rec_ok) && RB.sr > 0 && RB.pts > 0) {
        RB.rec_t = RB.pts / RB.sr; RB.rec_c = RB.delay; RB.rec_ok = 1;
    }
}

/* the bar's pixels in a box bw wide: record [r0, r1], screen [w0, w1],
 * trigger t (-1 left of the box, bw right of it); 0 if not known */
typedef struct { int r0, r1, w0, w1, t; } rgeo_t;
static int rec_geo(int bw, rgeo_t *g)
{
    if (!RB.rec_ok || !(RB.tb > 0) || !(RB.rec_t > 0)) return 0;
    double ws = RB.delay - DIVS_HALF * RB.tb, we = RB.delay + DIVS_HALF * RB.tb;
    double rs = RB.rec_c - RB.rec_t / 2, re = RB.rec_c + RB.rec_t / 2;
    double lo = rs < ws ? rs : ws, hi = re > we ? re : we;
    if (!(hi > lo)) return 0;
    double k = (bw - 8) / (hi - lo);
    g->r0 = 4 + (int)((rs - lo) * k + 0.5); g->r1 = 4 + (int)((re - lo) * k + 0.5);
    g->w0 = 4 + (int)((ws - lo) * k + 0.5); g->w1 = 4 + (int)((we - lo) * k + 0.5);
    double t = (0 - lo) * k;
    g->t = t < -0.5 ? -1 : t > bw - 8 + 0.5 ? bw : 4 + (int)(t + 0.5);
    if (g->w1 - g->w0 < 3) { int c = (g->w0 + g->w1) / 2; g->w0 = c - 1; g->w1 = c + 2; }
    return 1;
}

/* the whole record is on the screen (or nothing is known yet): the bar
 * would say nothing, the box shows the logo */
static int rec_whole(int bw, const rgeo_t *g)
{
    return g->w0 <= 4 + 3 && g->w1 >= bw - 4 - 3 && (g->r1 - g->r0) * 10 >= (bw - 8) * 8;
}

static uint32_t rec_sig(void)
{
    rgeo_t g;
    if (!rec_geo(RB.bw, &g) || rec_whole(RB.bw, &g)) return 1;
    return (uint32_t)(g.r0 * 7 + g.r1 * 131 + g.w0 * 1031 + g.w1 * 8191 + (g.t + 2) * 65521) ^ (uint32_t)RB.stopped << 31;
}

/* a text phoenix writes in the status bar (pui_text) */
static void rec_text(int x, const char *s, int n)
{
    double v;
    const char *un;
    if (!si_value(s, n, &v, &un)) return;
    if (!strncmp(un, "Sa/s", 4)) RB.sr = v;
    else if (!strncmp(un, "pt", 2)) RB.pts = v;
    else if (un[0] == 's' && (n < 0 ? !un[1] : un + 1 == s + n)) { if (x >= DELAY_FROM) RB.delay = v; else RB.tb = v; }
    else return;
    rec_update();
    RB.want = rec_sig();
}

/* the state badge's picture (pui_picture) */
static void rec_state(const char *nm)
{
    int st = !strcmp(nm, "stop"), ro = !strcmp(nm, "roll");
    if (st == RB.stopped && ro == RB.roll) return;
    RB.stopped = st; RB.roll = ro;
    rec_update();
    RB.want = rec_sig();
}

/* the bar in the logo's box (x, y, w, h) */
static void rec_draw(const surf_t *s, int x, int y, int w, int h, const ui_params_t *u)
{
    status_bg(s, u);
    rgeo_t g;
    int cy = y + h / 2;
    int known = rec_geo(w, &g);
    if ((!known || rec_whole(w, &g)) && theme_logo(s, x, y + (h - 16) / 2)) return;
    uint32_t tr = pd_mix(u->c[TC_PANEL_HI], u->c[TC_TEXT_DIM], 90), tc = u->c[TC_TEXT], ac = u->c[TC_ACCENT];
    pd_rrect_line(s, x + 4, cy - 3, w - 8, 7, 3, tr, 110);             /* the whole time span */
    if (!known) return;
    pd_rrect(s, x + g.r0, cy - 3, g.r1 - g.r0, 7, 3, tr, tr, 230);       /* the record */
    pd_rrect(s, x + g.w0, cy - 7, g.w1 - g.w0, 15, 3, tc, tc, 45);      /* the screen */
    pd_rrect_line(s, x + g.w0, cy - 7, g.w1 - g.w0, 15, 3, tc, 235);
    if (g.t >= 0 && g.t < w) {                                          /* the trigger */
        for (int i = 0; i < 4; i++) pd_rrect(s, x + g.t - 3 + i, y + 1 + i, 7 - 2 * i, 1, 0, ac, ac, 256);
        pd_rrect(s, x + g.t, y + 5, 1, h - 7, 0, ac, ac, 200);
    } else {                                                            /* off the bar: an arrow */
        int ex = g.t < 0 ? x + 1 : x + w - 2, d = g.t < 0 ? 1 : -1;
        for (int i = 0; i < 4; i++) pd_rrect(s, ex + d * i, cy - 3 + i, 1, 7 - 2 * i, 0, ac, ac, 256);
    }
}

/* ------------------------------------------------------------ the clock */
/* HH:MM in the status bar's free right end (the compact layout ends at 654;
 * an open side menu covers it). The system clock holds local time (dsomod
 * ntp sets it with TIMEZONE, as phoenix's file names expect), so it is
 * shown as it is; before 2024 it is clearly not set: --:--. Drawn with the
 * status bar's background (draw_rect); clock_poll() invalidates the box
 * when the minute changes. */
#define CLK_X 690
#define CLK_W 96
#define CLK_UNSET 1704067200LL                  /* 2024-01-01 */
static char g_clk_shown[6];

static void clock_text(char *t)
{
    struct timespec ts = { 0, 0 };
    syscall(SYS_clock_gettime, CLOCK_REALTIME, &ts);
    if ((long long)ts.tv_sec < CLK_UNSET) { memcpy(t, "--:--", 6); return; }
    unsigned d = (unsigned)((long long)ts.tv_sec % 86400), h = d / 3600, m = d / 60 % 60;
    t[0] = (char)('0' + h / 10); t[1] = (char)('0' + h % 10); t[2] = ':';
    t[3] = (char)('0' + m / 10); t[4] = (char)('0' + m % 10); t[5] = 0;
}

/* a 13 x 13 dial's hands at 3:00, 1/16 pixels */
static const int16_t IC_HANDS[] = { 104, 44, 104, 104, 148, 104 };

static void clock_draw(const surf_t *s, const ui_params_t *u)
{
    char t[6];
    clock_text(t);
    int unset = t[0] == '-', tw = pd_text_w(DFACE_UI18, t);
    if (tw < 0) return;
    int tx = CLK_X + CLK_W - 2 - tw, ix = tx - 19, iy = 10;
    /* shown, if its place is in what is painted now: the state badge is painted
     * alone four times a second (pdirt.c), with the whole bar behind it */
    if (s->x0 <= tx && s->x1 >= tx + tw && s->y0 <= iy && s->y1 >= 24) memcpy(g_clk_shown, t, 6);
    uint32_t ic = unset ? u->c[TC_TEXT_DIM] : icon_col(u, 'k');
    pd_rrect_line(s, ix, iy, 13, 13, 6, ic, 240);
    pd_poly(s, IC_HANDS, N_OF(IC_HANDS) / 2, ix, iy, 22, ic, 240);
    pd_text(s, DFACE_UI18, t, tx, 22, unset ? u->c[TC_TEXT_DIM] : u->c[TC_TEXT]);
}

/* ------------------------------------------------------------ pictures */
static const struct { const char *name; int kind, col, on; const char *label; } CARDS[] = {
    { "ch1_on", K_CH, TC_CH1, 1, "1" }, { "ch1_off", K_CH, TC_CH1, 0, "1" },
    { "ch2_on", K_CH, TC_CH2, 1, "2" }, { "ch2_off", K_CH, TC_CH2, 0, "2" },
    { "gen_on", K_GEN, TC_MATH, 1, "G" }, { "gen_off", K_GEN, TC_MATH, 0, "G" },
    { "burst_on", K_GEN, TC_MATH, 1, "G" }, { "burst_off", K_GEN, TC_MATH, 0, "G" },
};
static const struct { const char *name; const char *text; int col; } STATES[] = {
    { "TD", "TRIG'D", TC_RUN }, { "au", "AUTO", TC_RUN }, { "nomal", "NORMAL", TC_RUN },
    { "roll", "ROLL", TC_RUN }, { "sigle", "SINGLE", TC_RUN }, { "ready", "READY", TC_ACCENT },
    { "arm", "ARM", TC_ACCENT }, { "arm1", "ARM", TC_ACCENT }, { "stop", "STOP", TC_STOP },
};
static const struct { const char *name; const char *text; } COUPLINGS[] = { { "DCC", "DC" }, { "AC", "AC" }, { "GND", "GND" }, { "BW", "BW" } };

static const struct { const char *name; int kind, on; } MENU_ITEMS[] = {
    { "menu_item_normal_bg", K_MENU, 0 }, { "menu_item_focus_bg", K_MENU, 1 },
    { "menu_item_radio_normal_bg", K_VALUE, 0 }, { "menu_item_radio_focus_bg", K_VALUE, 1 },
};
/* 9 x 12 arrows, 16 x 16 knob sign (a ring with a pointer), 1/16 pixels */
static const int16_t IC_NEXT[] = { 40, 32, 104, 96, 40, 160 };
static const int16_t IC_BACK[] = { 104, 32, 40, 96, 104, 160 };
static const int16_t IC_KNOB[] = { 128, 128, 182, 74 };
/* level markers at the wave area's left edge. phoenix has a trigger marker for each source, in the
 * channel's colour; ch: the channel it belongs to, + 1 */
static const struct { const char *prefix; int col, ch, trig; const char *label; } MARKERS[] = {
    { "vb_ch1", TC_CH1, 1, 0, "1" }, { "vb_ch2", TC_CH2, 2, 0, "2" }, { "vb_math", TC_MATH, 0, 0, "M" },
    { "vb_trig1", TC_CH1, 1, 1, "T" }, { "vb_trig2", TC_CH2, 2, 1, "T" }, { "vb_trig", TC_ACCENT, 0, 1, "T" },
};
#define CH_IS_ON(ch) (*(const volatile uint8_t *)(uintptr_t)(0x98c9d8u + 32u * (unsigned)(ch)))

/* A channel is a filled disc, the trigger's level a ring in the colour of its source. Where the ring would
 * lie on a channel's disc (chy: that disc's middle, else NO_Y; k: the channel's MARKERS entry), which hid the
 * channel's number, one mark covers both, each part in its own colour: "2T" when they are close, else 2 and
 * T one above the other, each at its own height */
#define NO_Y (-1000)
#define DIST(a, b) ((a) > (b) ? (a) - (b) : (b) - (a))
static void marker(const surf_t *s, int i, int x, int cy, int pw, int chy, int k, const ui_params_t *u)
{
    uint32_t col = u->c[MARKERS[i].col], dark = u->c[TC_SCREEN];
    int d = pw - 2, tw = pd_text_w(DFACE_UI12, MARKERS[i].label);
    if (chy != NO_Y) {
        uint32_t chc = u->c[MARKERS[k].col];
        const char *chl = MARKERS[k].label;
        int dy = DIST(cy, chy), top = (cy < chy ? cy : chy) - d / 2, h = d + dy, cw = pd_text_w(DFACE_UI12, chl);
        surf_t t = *s;                                  /* the trigger's part */
        if (dy < 10) {
            int half = pw / 2, ty = top + h / 2 + 5;
            pd_rrect(s, x, top, pw, h, 3, chc, chc, 256);
            if (t.x0 < x + half) t.x0 = x + half;
            if (t.x1 > t.x0) pd_rrect(&t, x, top, pw, h, 3, col, col, 256);
            pd_text(s, DFACE_UI12, chl, x + (half - cw + 1) / 2, ty, dark);
            pd_text(s, DFACE_UI12, "T", x + half + (pw - half - tw + 1) / 2, ty, dark);
        } else {
            int ys = (cy + chy + 1) / 2;
            pd_rrect(s, x, top, d, h, d / 2, chc, chc, 256);
            if (cy < chy && t.y1 > ys) t.y1 = ys;
            if (cy > chy && t.y0 < ys) t.y0 = ys;
            if (t.y1 > t.y0) pd_rrect(&t, x, top, d, h, d / 2, col, col, 256);
            pd_rrect(s, x + d - 1, cy - 1, pw - d + 1, 2, 0, col, col, 256);
            pd_text(s, DFACE_UI12, chl, x + (d - cw + 1) / 2, chy + 5, dark);
            pd_text(s, DFACE_UI12, "T", x + (d - tw + 1) / 2, cy + 5, dark);
        }
        return;
    }
    pd_rrect(s, x, cy - d / 2, d, d, d / 2, MARKERS[i].trig ? dark : col, MARKERS[i].trig ? dark : col, 256);
    if (MARKERS[i].trig) pd_rrect_line(s, x, cy - d / 2, d, d, d / 2, col, 256);
    pd_rrect(s, x + d - 1, cy - 1, pw - d + 1, 2, 0, col, col, 256);
    pd_text(s, DFACE_UI12, MARKERS[i].label, x + (d - tw + 1) / 2, cy + 5, MARKERS[i].trig ? col : dark);
}


static int pui_picture(void *cv, const char *nm, int pw, int ph, int x, int y, const int *src,
                       const ui_params_t *u)
{
    surf_t s[4];
    int n, win = is_window(cv);
    if (win && !strcmp(nm, "progress_div") && pw <= 16 && ph <= 24) {
        /* a progress step in a busy popup: an accent segment */
        uint32_t a = u->c[TC_ACCENT];
        n = surfs(cv, s, 4, x + src[0], y + src[1], src[2], src[3]);
        for (int k = 0; k < n; k++)
            pd_rrect(&s[k], x, y, pw, ph, 3, pd_mix(a, u->c[TC_TEXT], 70), pd_mix(a, u->c[TC_PANEL], 40), 256);
        return 1;
    }
    if (win && !strcmp(nm, "scroll_bar_verti") && pw > 8 && pw <= 20) {
        /* a dialog's scroll bar thumb: phoenix stretches the picture with
         * 1-row pieces; each piece gets its part of one rounded bar */
        int cl[4];
        clip0(cv, cl);
        if (dlg_clip(cl) && dlg_find(cl)) {
            uint32_t t = pd_mix(u->c[TC_PANEL_HI], u->c[TC_ACCENT], 140);
            n = surfs(cv, s, 4, x + src[0], y + src[1], src[2], src[3]);
            for (int k = 0; k < n; k++) pd_rrect(&s[k], x + 3, y, pw - 6, ph, (pw - 6) / 2, t, t, 256);
            return 1;
        }
    }
    if (win) {
        for (int i = 0; i < N_OF(CARDS); i++)
            if (!strcmp(nm, CARDS[i].name)) {
                card_t *c = card_put(cv, x, y, pw, ph);
                c->kind = CARDS[i].kind; c->on = CARDS[i].on; c->col = u->c[CARDS[i].col];
                memcpy(c->label, CARDS[i].label, 2);
                n = surfs(cv, s, 4, x + src[0], y + src[1], src[2], src[3]);
                for (int k = 0; k < n; k++) card_bg(&s[k], c, u);
                return 1;
            }
        if (pw == 125 && ph == 72 && x >= MENU_X - 4)
            for (int i = 0; i < N_OF(MENU_ITEMS); i++)
                if (!strcmp(nm, MENU_ITEMS[i].name)) {
                    card_t *c = card_put(cv, x, y, pw, ph);
                    c->kind = MENU_ITEMS[i].kind; c->on = MENU_ITEMS[i].on; c->col = u->c[TC_ACCENT];
                    n = surfs(cv, s, 4, x + src[0], y + src[1], src[2], src[3]);
                    for (int k = 0; k < n; k++) menu_card(&s[k], c, u);
                    return 1;
                }
        if (x < 15 && pw <= 17 && ph <= 19 && !strncmp(nm, "vb_", 3))
            for (int i = 0; i < N_OF(MARKERS); i++)
                if (!strncmp(nm, MARKERS[i].prefix, strlen(MARKERS[i].prefix))) {
                    /* phoenix clears the strip before it draws the markers, the channels' first */
                    static int at[2] = { NO_Y, NO_Y };
                    int cy = y + ph / 2, ch = MARKERS[i].ch - 1, chy = NO_Y, on = 0;
                    if (ch >= 0 && !MARKERS[i].trig) at[ch] = cy;
                    else if (MARKERS[i].trig)           /* the nearest channel, its own first */
                        for (int j = 0; j < 2; j++) {
                            int c = ch == 1 ? 1 - j : j;
                            if (CH_IS_ON(c) && DIST(cy, at[c]) <= pw - 2 && (chy == NO_Y || DIST(cy, at[c]) < DIST(cy, chy)))
                                chy = at[c], on = c;
                        }
                    if (chy == NO_Y) n = surfs(cv, s, 4, x + src[0], y + src[1], src[2], src[3]);
                    else n = surfs(cv, s, 4, x, (cy < chy ? cy : chy) - ph / 2, pw, ph + DIST(cy, chy));
                    for (int k = 0; k < n; k++) marker(&s[k], i, x, cy, pw, chy, on, u);
                    return 1;
                }
        const card_t *c = card_at(cv, x + pw / 2, y + ph / 2);
        if (c && (c->kind == K_MENU || c->kind == K_VALUE)) {
            const int16_t *pts = NULL, *head = NULL;
            int np = 0;
            if (!strcmp(nm, "menu_id") && pw == 9 && ph == 12) { pts = IC_NEXT; np = N_OF(IC_NEXT) / 2; }
            else if (!strcmp(nm, "sanjiao") && pw == 9 && ph == 12) { pts = IC_BACK; np = N_OF(IC_BACK) / 2; }
            else if (!strcmp(nm, "rotate") && pw == 16 && ph == 16) { pts = IC_KNOB; np = N_OF(IC_KNOB) / 2; head = IC_KNOB; }
            if (!pts) return 0;
            uint32_t col = c->on ? u->c[TC_TEXT] : head ? icon_col(u, 'k') : u->c[TC_TEXT_DIM];
            n = surfs(cv, s, 4, x + src[0], y + src[1], src[2], src[3]);
            for (int k = 0; k < n; k++) {
                menu_card(&s[k], c, u);
                if (head) pd_rrect_line(&s[k], x + 2, y + 2, 13, 13, 6, col, 256);
                pd_poly(&s[k], pts, np, x, y, head ? 28 : 24, col, 256);
            }
            return 1;
        }
        if (c) {
            for (int i = 0; i < N_OF(COUPLINGS); i++)
                if (!strcmp(nm, COUPLINGS[i].name)) {
                    n = surfs(cv, s, 4, x + src[0], y + src[1], src[2], src[3]);
                    uint32_t tc = c->on ? c->col : u->c[TC_TEXT_DIM];
                    for (int k = 0; k < n; k++) {
                        card_bg(&s[k], c, u);
                        pd_text(&s[k], DFACE_UI14, COUPLINGS[i].text, x + 3, y + ph / 2 + 6, tc);
                    }
                    return 1;
                }
            for (int i = 0; i < N_OF(ICONS); i++)
                if (!strcmp(nm, ICONS[i].name) && pw == 39 && ph == 17) {
                    n = surfs(cv, s, 4, x + src[0], y + src[1], src[2], src[3]);
                    uint32_t tc = c->on ? c->col : u->c[TC_TEXT_DIM];
                    for (int k = 0; k < n; k++) {
                        card_bg(&s[k], c, u);
                        pd_poly(&s[k], ICONS[i].pts, ICONS[i].n, x, y, 26, tc, 256);
                    }
                    return 1;
                }
        }
        if (y < BAR_H && (!strcmp(nm, "logo") || !strcmp(nm, "logo_ODM"))) {
            RB.bx = x + src[0]; RB.by = y + src[1]; RB.bw = src[2]; RB.bh = src[3];
            n = surfs(cv, s, 4, RB.bx, RB.by, RB.bw, RB.bh);
            for (int k = 0; k < n; k++) rec_draw(&s[k], RB.bx, RB.by, RB.bw, RB.bh, u);
            /* not "drawn" yet: phoenix may copy only a part of the box to the
             * screen (x >= 15, the wave's columns); pui_frame() asks for all of it */
            RB.want = rec_sig();
            return 1;
        }
        if (y < BAR_H) {
            for (int i = 0; i < N_OF(STATES); i++)
                if (!strcmp(nm, STATES[i].name)) {
                    rec_state(nm);
                    uint32_t col = u->c[STATES[i].col];
                    n = surfs(cv, s, 4, x + src[0], y + src[1], src[2], src[3]);
                    for (int k = 0; k < n; k++) {
                        status_bg(&s[k], u);
                        pd_rrect(&s[k], x, y + 1, pw, ph - 2, (ph - 2) / 2, col, col, 52);
                        pd_rrect_line(&s[k], x, y + 1, pw, ph - 2, (ph - 2) / 2, col, 210);
                        pd_rrect(&s[k], x + 8, y + ph / 2 - 3, 6, 6, 3, col, col, 256);
                        int tw = pd_text_w(DFACE_UI12, STATES[i].text);
                        int tx = x + 17 + (pw - 21 - tw) / 2;
                        pd_text(&s[k], DFACE_UI12, STATES[i].text, tx, y + ph / 2 + 5, col);
                    }
                    return 1;
                }
            if ((nm[0] == 'H' || nm[0] == 'D' || nm[0] == 'T' || nm[0] == 'W') && !nm[1]) {
                uint32_t col = icon_col(u, nm[0]);
                n = surfs(cv, s, 4, x + src[0], y + src[1], src[2], src[3]);
                for (int k = 0; k < n; k++) {
                    status_bg(&s[k], u);
                    pd_rrect(&s[k], x + 1, y + 1, pw - 2, ph - 2, 6, col, col, 256);
                    int tw = pd_text_w(DFACE_UI14, nm);
                    pd_text(&s[k], DFACE_UI14, nm, x + (pw - tw + 1) / 2, y + ph / 2 + 6, u->c[TC_SCREEN]);
                }
                return 1;
            }
        }
        return 0;
    }
    /* the cursor readouts' boxes */
    if (!strcmp(nm, "background") && pw >= 60 && ph >= 14 && ph <= 40) {
        card_t *c = card_put(cv, x, y, pw, ph);
        c->kind = K_READOUT; c->on = 1; c->col = u->c[TC_PANEL_HI];
        n = surfs(cv, s, 4, x + src[0], y + src[1], src[2], src[3]);
        for (int k = 0; k < n; k++) card_bg(&s[k], c, u);
        return 1;
    }
    return 0;
}

/* phoenix's USB stick sign (27 x 27 at 630,446): while the network sign is
 * on, a smaller USB sign and the network sign side by side in its place */
static int usb_and_net(void *cv, const char *nm, int x, int y, const int *src, const ui_params_t *u)
{
    if (strcmp(nm, "usb_conn") || !pnet_on() || !is_window(cv) || y < BOT_Y || x < USB_X - 4 || x > NET_X)
        return 0;
    surf_t s[4];
    int n = surfs(cv, s, 4, x + src[0], y + src[1], src[2], src[3]);
    for (int k = 0; k < n; k++) {
        if (u->on) bottom_bg(&s[k], u);
        pnet_usb(&s[k], USB_X, NET_Y - 3, u);
        pnet_draw(&s[k], NET_X, NET_Y, u);
    }
    return 1;
}

typedef int (*dp_t)(void *, void *, const int *, int, int);
int anolis_canvas_draw_picture(void *cv, void *pic, const int *src, int x, int y)
{
    static dp_t real;
    if (!real) real = (dp_t)phook_real_fn("libanolis", "anolis_canvas_draw_picture");
    if (cv && pic && src) {
        ui_params_t u;
        theme_ui(&u);
        const uint32_t *p = pic;
        const char *nm;
        if (p[0] == 1) ddlog("pic", cv, x - src[0], y - src[1], (int)p[1], (int)p[2], src[2] << 16 | src[3],
                             phook_pic_identify(pic));
        if (p[0] == 1 && phook_in_phoenix() && pnet_on() && (nm = phook_pic_identify(pic)) &&
            usb_and_net(cv, nm, x - src[0], y - src[1], src, &u))
            return 0;
        if (u.on && p[0] == 1 && (nm = phook_pic_identify(pic)) &&
            pui_picture(cv, nm, (int)p[1], (int)p[2], x - src[0], y - src[1], src, &u))
            return 0;
    }
    int part[4];
    if (cv && src) {                          /* only the part that is painted now (pdirt.c) */
        memcpy(part, src, sizeof part);
        if (!pdirt_cut(cv, part, &x, &y)) return 0;
        src = part;
    }
    return real ? real(cv, pic, src, x, y) : -1;
}

typedef int (*dr_t)(void *, const int *, int);
int anolis_canvas_draw_rect(void *cv, const int *r, int fill)
{
    static dr_t real;
    if (!real) real = (dr_t)phook_real_fn("libanolis", "anolis_canvas_draw_rect");
    if (cv && r) ddlog("rect", cv, r[0], r[1], r[2], r[3], fill, NULL);
    /* (with the side menu open phoenix draws it only up to the menu) */
    if (g_repaint > 0 && !g_repainted && cv && r && fill && r[0] <= 0 && r[1] <= 0 &&
        r[0] + r[2] >= MENU_X && r[1] + r[3] >= BAR_H - 1 && r[3] <= BAR_H && is_window(cv)) {
        ui_params_t u;
        int c[4];
        theme_ui(&u);
        clip_now(cv, c);
        if (u.on == g_repaint_on && c[0] <= 0 && c[1] <= 0 && c[0] + c[2] >= MENU_X && c[1] + c[3] >= BAR_H - 1)
            g_repainted = 1;
    }
    if (cv && r && is_window(cv)) {
        ui_params_t u;
        theme_ui(&u);
        if (u.on && dlg_rect(cv, r, fill, &u)) return 0;
    }
    if (cv && r && fill && is_window(cv)) {
        ui_params_t u;
        theme_ui(&u);
        int in_bar = r[1] >= 0 && r[1] + r[3] <= BAR_H, in_bottom = r[1] >= BOT_Y && r[1] + r[3] <= WIN_H;
        /* the side menu's panel colour, inside the menu */
        int in_menu = r[0] >= MENU_X && r[0] + r[2] <= WIN_W &&
                      (rd_int(cv, 24) & 0xffffff) == (int)(u.c[TC_PANEL] & 0xffffff);
        if (u.on && in_menu) {
            surf_t s[4];
            int n = surfs(cv, s, 4, r[0], r[1], r[2], r[3]);
            for (int k = 0; k < n; k++) {
                menu_bg(&s[k], &u);
                const card_t *c = card_at(cv, r[0] + r[2] / 2, r[1] + r[3] / 2);
                if (c && (c->kind == K_MENU || c->kind == K_VALUE) && r[2] < MENU_W) menu_card(&s[k], c, &u);
            }
            return 0;
        }
        if (u.on && (in_bar || in_bottom)) {
            surf_t s[4];
            int n = surfs(cv, s, 4, r[0], r[1], r[2], r[3]);
            for (int k = 0; k < n; k++) {
                if (in_bar) {
                    status_bg(&s[k], &u);
                    if (g_layout > 0 && r[0] + r[2] > CLK_X) clock_draw(&s[k], &u);
                } else {
                    bottom_bg(&s[k], &u);
                }
                /* a card's own background (a value repainted on it) */
                const card_t *c = card_at(cv, r[0] + r[2] / 2, r[1] + r[3] / 2);
                if (c) card_bg(&s[k], c, &u);
            }
            return 0;
        }
        /* phoenix's own look: its bar, then the network sign on it */
        if (!u.on && in_bottom && phook_in_phoenix() && r[0] + r[2] > NET_X) {
            int ret = real ? real(cv, r, fill) : -1;
            surf_t s[4];
            int n = surfs(cv, s, 4, r[0], r[1], r[2], r[3]);
            for (int k = 0; k < n; k++) pnet_draw(&s[k], NET_X, NET_Y, &u);
            return ret;
        }
    }
    return real ? real(cv, r, fill) : -1;
}

/* ------------------------------------------------- other shape calls */
typedef int (*drr_t)(void *, const int *, int);
int anolis_canvas_draw_round_rect(void *cv, const int *r, int fill)
{
    static drr_t real;
    if (!real) real = (drr_t)phook_real_fn("libanolis", "anolis_canvas_draw_round_rect");
    if (cv && r) ddlog("rrect", cv, r[0], r[1], r[2], r[3], fill, NULL);
    if (cv && r && pop_rrect(cv, r, fill)) return 0;
    return real ? real(cv, r, fill) : -1;
}

typedef int (*drrx_t)(void *, const int *, int, int);
int anolis_canvas_draw_round_rect_ex(void *cv, const int *r, int a, int b)
{
    static drrx_t real;
    if (!real) real = (drrx_t)phook_real_fn("libanolis", "anolis_canvas_draw_round_rect_ex");
    if (cv && r) ddlog("rrectx", cv, r[0], r[1], r[2], r[3], a << 8 | b, NULL);
    return real ? real(cv, r, a, b) : -1;
}

typedef void (*abf_t)(void *, int, unsigned, int, int, int, int);
void anolis_canvas_draw_arc_border_fill(void *cv, int rad, unsigned corners, int x, int y, int w, int h)
{
    static abf_t real;
    if (!real) real = (abf_t)phook_real_fn("libanolis", "anolis_canvas_draw_arc_border_fill");
    ddlog("abfill", cv, x, y, w, h, rad << 8 | (int)corners, NULL);
    if (dlg_round(cv, x, y, w, h, 0)) return;
    if (real) real(cv, rad, corners, x, y, w, h);
}

void anolis_canvas_draw_arc_border_fill2(void *cv, int rad, unsigned corners, int x, int y, int w, int h)
{
    static abf_t real;
    if (!real) real = (abf_t)phook_real_fn("libanolis", "anolis_canvas_draw_arc_border_fill2");
    ddlog("abfill2", cv, x, y, w, h, rad << 8 | (int)corners, NULL);
    if (dlg_round(cv, x, y, w, h, 0)) return;
    if (real) real(cv, rad, corners, x, y, w, h);
}

typedef int (*ab_t)(void *, int, unsigned, int, int, int, int);
int anolis_canvas_draw_arc_border(void *cv, int rad, unsigned corners, int x, int y, int w, int h)
{
    static ab_t real;
    if (!real) real = (ab_t)phook_real_fn("libanolis", "anolis_canvas_draw_arc_border");
    ddlog("aborder", cv, x, y, w, h, rad << 8 | (int)corners, NULL);
    if (dlg_round(cv, x, y, w, h, 1)) return 0;
    return real ? real(cv, rad, corners, x, y, w, h) : -1;
}

typedef int (*dbi_t)(void *, void *, int, const int *);
int anolis_canvas_draw_bg_image(void *cv, void *pic, int mode, const int *r)
{
    static dbi_t real;
    if (!real) real = (dbi_t)phook_real_fn("libanolis", "anolis_canvas_draw_bg_image");
    if (cv && r && pic) {
        const uint32_t *p = pic;
        ddlog("bgimg", cv, r[0], r[1], r[2], r[3], mode << 24 | (int)(p[1] << 12 | p[2]),
              p[0] == 1 ? phook_pic_identify(pic) : NULL);
    }
    return real ? real(cv, pic, mode, r) : -1;
}

typedef int (*dlin_t)(void *, const int *);
int anolis_canvas_draw_linear(void *cv, const int *r)
{
    static dlin_t real;
    if (!real) real = (dlin_t)phook_real_fn("libanolis", "anolis_canvas_draw_linear");
    if (cv && r) ddlog("linear", cv, r[0], r[1], r[2], r[3], 0, NULL);
    return real ? real(cv, r) : -1;
}

/* ------------------------------------------------------------ text */
/* "Freq=15.62KHz", "AY    = 400mV" -> name, value */
static int split(const char *s, int n, char *name, int nmax, char *val, int vmax)
{
    int len = 0;
    while ((n < 0 || len < n) && s[len]) len++;
    int eq = -1;
    for (int i = 0; i < len && i < 24; i++) if (s[i] == '=') { eq = i; break; }
    if (eq <= 0) return 0;
    int a = 0, b = eq;
    while (b > a && s[b - 1] == ' ') b--;
    if (b - a <= 0 || b - a >= nmax) return 0;
    for (int i = a; i < b; i++) {
        char ch = s[i];
        name[i - a] = ch >= 'a' && ch <= 'z' ? (char)(ch - 32) : ch;
    }
    name[b - a] = 0;
    int c = eq + 1;
    while (c < len && s[c] == ' ') c++;
    if (len - c <= 0 || len - c >= vmax) return 0;
    memcpy(val, s + c, (size_t)(len - c));
    val[len - c] = 0;
    return 1;
}

/* from ptext.c: "125.00MSa/s" -> "125MSa/s", "62.50MSa/s" -> "62.5MSa/s": in
 * the theme's face the zeros would reach into the time base and the memory
 * depth beside it. The new length, or 0: s stays as it is */
HIDDEN int pui_short(const char *s, int n, char out[24])
{
    if (n < 0) n = (int)strlen(s);
    if (n < 7 || n > 23 || strncmp(s + n - 4, "Sa/s", 4)) return 0;
    int d = 0;
    while (d < n && s[d] != '.') d++;
    int e = d + 1;
    while (e < n && s[e] >= '0' && s[e] <= '9') e++;
    int k = e;                                         /* the digits kept: s[0..k) */
    if (d >= n || e == d + 1) return 0;
    while (k > d + 1 && s[k - 1] == '0') k--;
    if (k == d + 1) k = d;
    ui_params_t u;
    if (k == e || (theme_ui(&u), !u.on)) return 0;
    memcpy(out, s, (size_t)k);
    memcpy(out + k, s + e, (size_t)(n - e));
    out[k + n - e] = 0;
    return k + n - e;
}

/* ---- values that stay in their place (tfield.h) */
static tf_mem_t *mem_of(int x, int y, const char *name)
{
    static tf_mem_t t[48];
    static unsigned n;
    unsigned k = 2166136261u;
    for (const char *q = name; *q; q++) k = (k ^ (unsigned char)*q) * 16777619u;
    k = (k ^ (unsigned)(x & 0xffff)) * 16777619u;
    k = (k ^ (unsigned)(y & 0xffff)) * 16777619u;
    for (int i = 0; i < N_OF(t); i++) if (t[i].key == k) return &t[i];
    tf_mem_t *m = &t[n++ % N_OF(t)];
    memset(m, 0, sizeof *m);
    m->key = k;
    return m;
}

static long now_s(void)
{
    struct timespec t = { 0, 0 };
    syscall(SYS_clock_gettime, CLOCK_MONOTONIC, &t);
    return t.tv_sec;
}

/* from ptext.c, for the texts phoenix writes: one that changes (status bar,
 * the generator's box) ends at the right edge of its place; in the statistics of the
 * measurements the numbers of a column end at one place, the unit after it. The new
 * string's length and *x, or 0 = as it is */
HIDDEN int pui_field(void *cv, int *x, int y, const char *s, int n, char out[24])
{
    if (n < 0) n = (int)strlen(s);
    int num = n > 20 ? 0 : tf_num(s, n), left = 0, right = 0, hold = 0;
    if (!num || num == n) return 0;
    ui_params_t u;
    theme_ui(&u);
    if (!u.on) return 0;
    int sz = rd_int(cv, 16), face = sz == 15 ? DFACE_UI15 : sz > 14 ? (sz >= 25 ? DFACE_UI25 : DFACE_UI18) : DFACE_UI14;
    if (!is_window(cv)) {
        /* the statistics: seven columns in the 770 pixels of the wave area, 30 a line;
         * the DVM's box, 200 x 120, with the frequency at the bottom */
        int dvm = rd_int(cv, 0) == 200 && rd_int(cv, 4) == 120 && *x == 60 && y == 98;
        if (!dvm && (rd_int(cv, 0) != 770 || *x < 112 || (*x - 2) % 110 || y < 32 || (y - 2) % 30)) return 0;
        char v[24];
        memcpy(v, s, (size_t)n);
        v[n] = 0;
        num = tf_steady(mem_of(*x, y, "stat"), v, num, out, 24, now_s());
        n = (int)strlen(out);
        memcpy(v, out, (size_t)num);
        v[num] = 0;
        int w = pd_text_w(face, v);
        if (w < 0) return 0;
        if (w < (dvm ? 72 : 62)) *x += (dvm ? 72 : 62) - w;
        return n;
    }
    if (y < BAR_H) {
        static const struct { short at, hold; } F[] = { { 3, 0 }, { 4, 0 }, { 7, 1 }, { 9, 1 } };   /* LAYOUT[]: H, rate, D, T */
        if (g_layout <= 0) return 0;
        for (int i = 0; i < N_OF(F); i++)
            if (*x >= LAYOUT[F[i].at].x - 4 && *x < LAYOUT[F[i].at].x + LAYOUT[F[i].at].w) {
                left = LAYOUT[F[i].at].x;
                right = left + LAYOUT[F[i].at].w - 2;
                hold = F[i].hold;
            }
    } else {
        const card_t *c = card_at(cv, *x, y + 6);
        if (!c || c->kind != K_GEN) return 0;
        int at = *x - c->x;
        left = c->x + (at > 50 ? 100 : 36);
        right = at > 50 ? c->x + 182 : c->x + 108;          /* frequency and offset; amplitude */
    }
    if (!right) return 0;
    char v[24];
    memcpy(v, s, (size_t)n);
    v[n] = 0;
    if (hold) tf_steady(mem_of(right, 0, "bar"), v, num, out, 24, now_s());
    else memcpy(out, v, (size_t)n + 1);
    int w = pd_text_w(face, out);
    if (w < 0) return 0;
    *x = right - w > left ? right - w : left;
    return (int)strlen(out);
}

/* from ptext.c, for each string it draws: 0 as it is, 1 with *fg changed,
 * 2 drawn here */
HIDDEN int pui_text(void *cv, int x, int y, const char *s, int n, uint32_t *fg)
{
    ui_params_t u;
    theme_ui(&u);
    if (!u.on) return 0;
    if (cv == g_pop_cv && rd_int(cv, 0) == 100 && rd_int(cv, 4) == 28 && s) {
        /* the delay popup's text: the pill as wide as it */
        char t[40];
        int l = 0;
        while (l < 39 && (n < 0 || l < n) && s[l]) { t[l] = s[l]; l++; }
        t[l] = 0;
        int sz = rd_int(cv, 16);
        int tw = pd_text_w(sz == 15 ? DFACE_UI15 : sz > 14 ? (sz >= 25 ? DFACE_UI25 : DFACE_UI18) : DFACE_UI14, t);
        if (tw > 0) pop_draw(cv, x + tw + 7, &u);
        return 0;
    }
    const card_t *c = card_at(cv, x, y + 6);
    if (is_window(cv)) {
        int cl[4];
        clip0(cv, cl);
        if (dlg_clip(cl) && dlg_find(cl)) {
            /* phoenix's fixed bright colours in a dialog: the text colour */
            uint32_t f = *fg & 0xffffff;
            if (f == 0xf5f5f5 || f == 0xffffff || f == u.c[TC_CH1] || f == u.c[TC_CH2] || f == u.c[TC_FIELD]) {
                *fg = u.c[TC_TEXT] | 0xff000000u;
                return 1;
            }
            return 0;
        }
        if (y < BAR_H && s) rec_text(x, s, n);
        if (!c) return 0;
        if (c->kind == K_MENU || c->kind == K_VALUE) {
            /* a focused item's label: the text colour on the accent tint */
            if (!c->on || (c->kind == K_VALUE && y + 6 >= c->y + 34)) return 0;
            *fg = u.c[TC_TEXT] | 0xff000000u;
            return 1;
        }
        uint32_t col = !c->on ? u.c[TC_TEXT_DIM] : c->kind == K_CH ? c->col : u.c[TC_TEXT];
        *fg = col | 0xff000000u;
        return 1;
    }
    char name[24], val[48], num[48];
    if (!split(s, n, name, sizeof name, val, sizeof val)) return 0;
    uint32_t vc = c ? u.c[TC_TEXT] : *fg & 0xffffff;
    /* the number ends at a fixed place, the unit stands after it */
    static int uw;
    if (!uw) uw = pd_text_w(DFACE_UI15, "MHz");
    int nl = tf_num(val, (int)strlen(val)), right = c ? c->x + c->w - 8 : x + 162;
    if (nl) nl = tf_steady(mem_of(x, y, name), val, nl, num, sizeof num, now_s());
    else memcpy(num, val, sizeof num);
    memcpy(val, num, sizeof val);
    if (nl) num[nl] = 0;
    int cw = pd_text_w(DFACE_UI12, name), vw = pd_text_w(DFACE_UI15, val);
    if (cw < 0 || vw < 0) return 0;
    int vx = nl ? right - uw - pd_text_w(DFACE_UI15, num) : right - vw;
    if (vx + vw > right) vx = right - vw;
    if (vx < x + cw + 6) vx = x + cw + 6;
    surf_t ss[4];
    int k = surfs(cv, ss, 4, 0, 0, 4096, 4096);
    int r = pn_radius(&u, u.radius);
    r = r > 10 ? 10 : r;
    unsigned tint = (unsigned)u.card_tint * 256 / 100;
    for (int i = 0; i < k; i++) {
        if (!c) {                             /* a measurement: its own card */
            int w = cw + vw + 20;
            if (w < 176) w = 176;
            uint32_t top = pd_mix(u.c[TC_PANEL], u.c[TC_PANEL_HI], 150), bot = u.c[TC_PANEL];
            pn_fill(&u, &top, &bot);
            /* card_tint: the card takes its channel's colour */
            top = pd_mix(top, vc, tint * 80 / 256);
            bot = pd_mix(bot, vc, tint * 40 / 256);
            pd_rrect(&ss[i], x - 6, y - 1, w, 21, r, top, bot, 256);
            pd_rrect_line(&ss[i], x - 6, y - 1, w, 21, r, vc, pn_line(&u, 120 + tint / 2));
            pn_edge(&ss[i], &u, x - 6, y - 1, w, r);
        }
        pd_text(&ss[i], DFACE_UI12, name, x, y + 14, u.c[TC_TEXT_DIM]);
        pd_text(&ss[i], DFACE_UI15, val, vx, y + 14, vc);
    }
    return 2;
}

/* ------------------------------------------------------ live switches */
/* Display > Renderer changes the engine while phoenix runs: phoenix only
 * repaints the widgets that change, so after a switch each window is
 * invalidated whole once, or the screen would mix both looks. */
typedef int (*wupd_t)(void *, void *);
typedef int (*winv_t)(void *, const int *);
typedef int (*wrect_t)(void *, int *);
static winv_t g_inv;
static void *g_main_win;

/* Boxes that phoenix does not paint again for a change over SCPI or from the web
 * page: the generator's (it asks its draw task for that under a wrong number, pscpi.c
 * gen_box()) and the trigger level in the status bar (the marker moves, the text
 * stays). Each has the places in phoenix's memory that its text is made of. */
static struct {
    int x, y, w, h;
    struct { const unsigned char *p; int n; } part[4];
    int parts;
    unsigned was;
} g_watch[2] = { { GEN_X, BOT_Y + 1, GEN_W, WIN_H - BOT_Y - 1, { { 0 } }, 0, 0 },
                 { 582, 0, 74, BAR_H - 1, { { 0 } }, 0, 0 } };

/* box 0: the generator's, 1: the trigger level's */
HIDDEN void pui_watch(int box, const void *p, int n)
{
    if (g_watch[box].parts >= 4) return;
    g_watch[box].part[g_watch[box].parts].p = p;
    g_watch[box].part[g_watch[box].parts].n = n;
    g_watch[box].parts++;
}

static void watch_poll(void)
{
    static unsigned at;
    if (!g_main_win || !g_inv || ++at & 3) return;
    for (int b = 0; b < 2; b++) {
        unsigned k = 2166136261u;
        for (int i = 0; i < g_watch[b].parts; i++)
            for (int j = 0; j < g_watch[b].part[i].n; j++) k = (k ^ g_watch[b].part[i].p[j]) * 16777619u;
        if (k == g_watch[b].was) continue;
        g_watch[b].was = k;
        int a[4] = { g_watch[b].x, g_watch[b].y, g_watch[b].w, g_watch[b].h };
        if (b && g_layout <= 0) { a[0] = 668; a[2] = 118; }    /* Hantek's own look has it further right */
        g_inv(g_main_win, a);
    }
}

int pspec_full(void) HIDDEN;                  /* pspec.c */
int plist_rows(void *menu, void *top) HIDDEN; /* plist.c */
void *pptr_update(void) HIDDEN;               /* pptr.c */
void pptr_updated(void *hold) HIDDEN;

/* The meter had the LCD and has given it back: every window that is open now
 * (the scope's screen, a side menu, a dialog) is painted whole. phoenix
 * itself only paints what changes, so the menu's place stayed empty.
 * libanolis's window manager knows them: get_top gives how many there are,
 * get_window the i-th */
static int windows(void **win, int (*r)[4], int max)
{
    static void *(*mgr)(void);
    static int (*top)(void *);
    static void *(*get)(void *, int);
    static wrect_t rect;
    if (!rect) {
        mgr = (void *(*)(void))phook_real_fn("libanolis", "anolis_default_wnd_manager");
        top = (int (*)(void *))phook_real_fn("libanolis", "anolis_wnd_manager_get_top");
        get = (void *(*)(void *, int))phook_real_fn("libanolis", "anolis_wnd_manager_get_window");
        rect = (wrect_t)phook_real_fn("libanolis", "anolis_widget_rect");
    }
    void *m = mgr && top && get && rect && anolis_known() ? mgr() : NULL;
    int n = m ? top(m) : 0, k = 0;
    for (int i = 0; i < n && i < 16 && k < max; i++) {
        void *w = get(m, i);
        if (!w) continue;
        r[k][0] = r[k][1] = r[k][2] = r[k][3] = 0;
        rect(w, r[k]);
        if (r[k][2] <= 0 || r[k][3] <= 0) continue;
        if (win) win[k] = w;
        k++;
    }
    return k;
}

static void full_end(void)
{
    static int was;
    if (pspec_full()) { was = 1; return; }
    if (!was || !g_inv) return;
    was = 0;
    void *w[16];
    int r[16][4], n = windows(w, r, 16);
    /* (a window's picture is as large as the screen: r is its place in it) */
    for (int i = 0; i < n; i++) g_inv(w[i], r[i]);
}

/* for the mouse pointer (pptr.c): where phoenix's windows are. The scope's
 * screen is the first one; then those that are over it, the topmost one last
 * (the rule of libanolis's own anolis_window_rect_clip_by_other) */
HIDDEN int pui_windows(int (*r)[4], int max, int *rows);
int pui_windows(int (*r)[4], int max, int *rows)         /* rows: the values of the list on top, 0: there is none */
{
    static int (*vis)(void *);
    static unsigned (*zorder)(void *);
    if (!vis) vis = (int (*)(void *))phook_real_fn("libanolis", "anolis_widget_is_visible");
    if (!zorder) zorder = (unsigned (*)(void *))phook_real_fn("libanolis", "anolis_widget_get_zorder");
    void *w[16];
    int q[16][4], n = g_main_win && vis && zorder && max > 0 ? windows(w, q, 16) : 0, k = 0;
    unsigned z[16];
    void *menu = NULL, *top = NULL;
    *rows = 0;
    for (int i = 0; i < n; i++) {
        unsigned o = zorder(w[i]);
        int j = k;
        if (w[i] != g_main_win && (o <= zorder(g_main_win) || !vis(w[i]))) continue;
        if (k == max) break;
        for (k++; j > 0 && z[j - 1] > o; j--) { z[j] = z[j - 1]; memcpy(r[j], r[j - 1], sizeof r[j]); }
        z[j] = o;
        memcpy(r[j], q[i], sizeof r[j]);
        if (j == k - 1) top = w[i];
        if (q[i][0] == MENU_X && q[i][3] == WIN_H) menu = w[i];
    }
    if (menu) *rows = plist_rows(menu, top);
    return k;
}
HIDDEN int pui_cards(void);
int pui_cards(void) { return g_layout > 0; }

/* every frame (ptheme.c's theme_tick, in the windows' thread: phook_ui.h):
 * the record bar again when what it shows changed */
HIDDEN void pui_frame(void)
{
    watch_poll();
    full_end();
    if (RB.want == RB.drawn || !g_main_win || !g_inv) return;
    RB.drawn = RB.want;
    int a[4] = { RB.bx, RB.by, RB.bw, RB.bh };
    g_inv(g_main_win, a);
}

/* from ptheme.c's theme_tick (about once a second while phoenix draws the wave
 * area; in the windows' thread: phook_ui.h): the network sign's state; when it changes
 * its two places are invalidated, so phoenix repaints them. phoenix calls
 * anolis_window_update only when something on the window changes. */
/* the clock's box again when its text changed (pui_tick while phoenix
 * draws frames, anolis_window_update while it is stopped) */
static void clock_poll(void)
{
    if (g_layout <= 0 || !g_main_win || !g_inv || !g_clk_shown[0]) return;
    ui_params_t u;
    theme_ui(&u);
    if (!u.on) return;
    char t[6];
    clock_text(t);
    if (!memcmp(t, g_clk_shown, 6)) return;
    /* clock_draw notes what it drew; asked again if that did not happen */
    static char asked[6];
    static long at;
    struct timespec now = { 0, 0 };
    syscall(SYS_clock_gettime, CLOCK_MONOTONIC, &now);
    if (!memcmp(t, asked, 6) && now.tv_sec - at < 2) return;
    memcpy(asked, t, 6);
    at = now.tv_sec;
    int a[4] = { CLK_X, 0, CLK_W, BAR_H - 1 };
    g_inv(g_main_win, a);
}

HIDDEN void pui_tick(void)
{
    clock_poll();
    if (!pnet_poll() || !g_main_win || !g_inv) return;
    int a[4] = { USB_X, BOT_Y + 1, MENU_X - USB_X, WIN_H - BOT_Y - 1 };
    g_inv(g_main_win, a);
}
static void (*g_paint)(void *);              /* libanolis's anolis_widget_paint */
int anolis_window_update(void *win, void *arg)
{
    static wupd_t real;
    static winv_t inv;
    static wrect_t rect;
    static struct { void *win; int sig; } seen[8];
    static unsigned nseen;
    if (!real) {
        real = (wupd_t)phook_real_fn("libanolis", "anolis_window_update");
        inv = (winv_t)phook_real_fn("libanolis", "anolis_window_invalidate");
        rect = (wrect_t)phook_real_fn("libanolis", "anolis_widget_rect");
        g_inv = inv;
    }
    if (win && rect && !g_main_win && phook_in_phoenix()) {
        int r[4] = { 0, 0, 0, 0 };
        rect(win, r);
        if (r[2] == WIN_W && r[3] == WIN_H) g_main_win = win;   /* the scope's screen */
    }
    /* the meter has the LCD: nothing of phoenix reaches it. Afterwards every
     * window is painted whole, as after a change of the renderer (sig) */
    static unsigned full_gen;
    static int was_full;
    if (phook_in_phoenix() && pspec_full()) { was_full = 1; phwl_off(); return 0; }
    if (was_full) { was_full = 0; full_gen++; }
    if (win && win == g_main_win) clock_poll();
    static volatile int in_inv;               /* the thread inside our invalidate */
    if (in_inv && in_inv == (int)syscall(SYS_gettid)) {
        /* more than 7 dirty rectangles: libanolis flushes inside it */
        if (win == g_main_win && g_repaint > 0 && g_repainted && anolis_known() && full_copy(win, arg)) g_repaint = 0;
        void *ptr = pptr_update();
        int r = real ? real(win, arg) : -1;
        pptr_updated(ptr);
        phwl_windows();
        return r;
    }
    if (win && inv && rect) {
        ui_params_t u;
        wave_params_t wp;
        theme_ui(&u);
        theme_wave_params(&wp);
        int sig = (int)(full_gen << 2) | u.on << 1 | wp.engine, i = 0, again = 0;
        if (win == g_main_win) {
            /* the scope's screen has its own entry: the toasts and menus
             * that come and go would push it out of the ring below */
            static int main_sig = -1;
            int fresh = 0;
            if (layout_switch(win, u.on, rect) || (main_sig >= 0 && main_sig != sig)) {
                /* again until a flush copies all of it (full_copy); with
                 * another libanolis once, as before */
                g_repaint = anolis_known() ? 50 : 1;
                g_repaints = 0;
                g_repainted = 0;
                g_repaint_on = u.on;
                fresh = 1;
            }
            main_sig = sig;
            if (g_repaint > 0) {
                if (!fresh && g_repainted && anolis_known() && full_copy(win, arg)) {
                    g_repaint = 0;
                } else {
                    g_repaint--;
                    g_repaints++;
                    again = 1;
                }
            }
        } else {
            while (i < 8 && seen[i].win != win) i++;
            if (i == 8) {                     /* a new window: as it is */
                i = (int)(nseen++ & 7);
                seen[i].win = win;
                seen[i].sig = sig;
            } else if (seen[i].sig != sig) {
                again = 1;
                seen[i].sig = sig;
            }
        }
        if (again) {
            int r[4] = { 0, 0, 0, 0 };
            rect(win, r);
            if (r[2] > 0 && r[3] > 0) {
                r[0] = r[1] = 0;              /* the window's own coordinates */
                in_inv = (int)syscall(SYS_gettid);
                inv(win, r);
                in_inv = 0;
            }
        }
    }
    void *ptr = pptr_update();                /* the mouse pointer (pptr.c) */
    int part = real && g_paint ? pdirt_update(win, real, g_paint) : 0;
    if (part == 2 && win == g_main_win && g_repainted) g_repaint = 0;
    int r = part ? 0 : real ? real(win, arg) : -1;
    pptr_updated(ptr);
    phwl_windows();                           /* the windows over the traces' layer (phwl.c) */
    return r;
}

/* ------------------------------------------------- what a paint costs */
/* anolis_window_flush_dirty paints a window through anolis_widget_paint,
 * which paints the widget, its children and its next siblings. The
 * outermost call is a whole paint: phoenix's drawing with dsomod's hooks
 * inside it, without the copy to the LCD. Its time goes to UI_STATS every
 * 5 s, for both renderers (dsomod bench).
 * (Hooking flush_dirty itself sees nothing: libanolis calls it directly.) */
typedef void (*wpaint_t)(void *);
static struct { int n; long long sum, max, t_first; } PS;

static long long mono_us(void)
{
    struct timespec t;
    if (syscall(SYS_clock_gettime, CLOCK_MONOTONIC, &t)) return 0;
    return t.tv_sec * 1000000LL + t.tv_nsec / 1000;
}

static void paint_stats(long long t)
{
    if (!PS.t_first) { PS.t_first = t; return; }
    if (t - PS.t_first < 5000000) return;
    ui_params_t u;
    wave_params_t wp;
    theme_ui(&u);
    theme_wave_params(&wp);
    char b[160];
    int n = snprintf(b, sizeof b, "paints=%d secs=%lld paint_avg_us=%lld paint_max_us=%lld cards=%d traces=%s\n",
                     PS.n, (t - PS.t_first + 500000) / 1000000, PS.n ? PS.sum / PS.n : 0, PS.max, u.on,
                     wp.engine ? "dsomod" : "stock");
    int fd = syscall(SYS_open, UI_STATS ".tmp", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd >= 0) {
        syscall(SYS_write, fd, b, n);
        syscall(SYS_close, fd);
        syscall(SYS_rename, UI_STATS ".tmp", UI_STATS);
    }
    PS.n = 0;
    PS.sum = PS.max = 0;
    PS.t_first = t;
}

void anolis_widget_paint(void *w)
{
    static wpaint_t real;
    static int depth;                       /* the children's paints are part of it */
    if (!real) g_paint = real = (wpaint_t)phook_real_fn("libanolis", "anolis_widget_paint");
    if (!real) return;
    if (depth) { real(w); return; }
    depth = 1;
    long long t0 = mono_us();
    if (!pdirt_paint(w, w == g_main_win && phook_in_phoenix(), real)) real(w);
    long long t1 = mono_us();
    depth = 0;
    PS.n++;
    PS.sum += t1 - t0;
    if (t1 - t0 > PS.max) PS.max = t1 - t0;
    paint_stats(t1);
}
