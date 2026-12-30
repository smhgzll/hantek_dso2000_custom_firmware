/* povl.c - nograb.so: dsomod's overlay in phoenix's wave area (overlay.h).
 *
 * phoenix draws a frame of the wave area as anolis_wave_plot_backgroud
 * (grid), anolis_wave_plot_waves (traces), anolis_wave_plot_foregroud
 * (cursors and other panels), all on the plot's canvas; the screen then
 * gets the canvas. This wraps anolis_wave_plot_foregroud and draws the
 * overlay's live panels onto the same canvas after it, so they are part of
 * phoenix's own frame (no flicker, phoenix's menus stay on top).
 *
 * Where: the plot's own canvas (plot + 0xb4) is 8 bits per pixel; the
 * frame that reaches the screen is a separate RGB565 buffer, plot + 0xac
 * (width plot + 0x9c, height + 0xa0, malloc'ed by anolis_wave_plot_create),
 * which phoenix then copies to the screen with
 * anolis_wave_plot_get_canvas_pixcels_rgb565, clipped by the menus. Before
 * the first use, the first two instructions of that function in libanolis
 * must be "push {r4-sl, lr}; ldr r7, [r0, #172]" (it reads plot + 0xac);
 * otherwise the overlay stays off. Nothing is drawn unless phook.c found
 * phoenix 20250418 (phook_in_phoenix), nor in safe mode. Only plots of at
 * least 400 x 200 pixels are drawn on, and not the zoom view's (povl_main).
 */
#include <stdint.h>
#include <fcntl.h>
#include <time.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>
#include "overlay.h"
#include "font8x16.h"
#include "pcover.h"
#include "pcopy.h"

void phook_report(const char *name, const char *state, const char *detail) HIDDEN;
void *phook_real_fn(const char *lib, const char *name) HIDDEN;
int phook_in_phoenix(void) HIDDEN;
uint16_t phook_rgb565(uint32_t rgb) HIDDEN;
/* povlui.c: a panel in the display theme's style (0: not drawn, draw it here) */
int povl_styled(uint16_t *pix, int w, int h, const ovl_panel_t *p) __attribute__((weak)) HIDDEN;

typedef int (*fg_t)(void *);

#define PLOT_PIX 0xac                   /* uint16_t *: the RGB565 frame */
#define PLOT_W   0x9c
#define PLOT_H   0xa0
static const uint32_t copy_code[2] = { 0xe92d47f0, 0xe59070ac };

static struct { fg_t fg; int ok; } A;

static const ovl_t *g_ovl;
static int g_nlog;

/* /tmp/dsomod-overlay.log: at most 20 lines, what the hook saw */
static void dlog(const char *a, long v1, long v2)
{
    if (g_nlog >= 20) return;
    char b[96];
    int n = 0;
    while (*a && n < 60) b[n++] = *a++;
    long v[2] = { v1, v2 };
    for (int k = 0; k < 2; k++) {
        b[n++] = ' ';
        unsigned long u = v[k] < 0 ? (unsigned long)-v[k] : (unsigned long)v[k];
        if (v[k] < 0) b[n++] = '-';
        char d[12]; int m = 0;
        do { d[m++] = (char)('0' + u % 10); u /= 10; } while (u && m < 11);
        while (m) b[n++] = d[--m];
    }
    b[n++] = '\n';
    int fd = syscall(SYS_open, "/tmp/dsomod-overlay.log", O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    if (fd < 0) return;
    syscall(SYS_write, fd, b, n);
    syscall(SYS_close, fd);
    g_nlog++;
}
static long g_retry, g_last_live;

static long now_s(void)
{
    struct timespec t;
    if (syscall(SYS_clock_gettime, CLOCK_MONOTONIC, &t)) return 0;
    return (long)t.tv_sec;
}

/* is plot + 0xac the frame that reaches the screen in this libanolis? */
static int api(void)
{
    if (A.ok) return A.ok > 0;
    const uint32_t *f = phook_real_fn("libanolis", "anolis_wave_plot_get_canvas_pixcels_rgb565");
    A.ok = f && f[0] == copy_code[0] && f[1] == copy_code[1] ? 1 : -1;
    if (A.ok > 0) phook_report("frame", "on", "overlay, theme effects, spectrum screen");
    else phook_report("frame", "stock", f ? "libanolis's canvas copy function differs" : "libanolis's canvas copy function missing");
    return A.ok > 0;
}

int povl_api_ok(void) HIDDEN;
int povl_api_ok(void) { return api(); }                 /* pspec.c */

/* the shared file, mapped once it exists; mapped again if it was made anew */
static const ovl_t *ovl(long now)
{
    if (g_ovl && now - g_last_live > 10) {       /* nothing live for a while */
        syscall(SYS_munmap, (void *)g_ovl, sizeof(ovl_t));
        g_ovl = 0;
    }
    if (g_ovl || now < g_retry) return g_ovl;
    g_retry = now + 2;
    int fd = syscall(SYS_open, OVL_PATH, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    long len = syscall(SYS_lseek, fd, 0, SEEK_END);
    void *p = len >= (long)sizeof(ovl_t)
            ? (void *)syscall(SYS_mmap2, 0, sizeof(ovl_t), PROT_READ, MAP_SHARED, fd, 0) : MAP_FAILED;
    syscall(SYS_close, fd);
    if (p == MAP_FAILED || (unsigned long)p >= (unsigned long)-4096) return 0;
    const ovl_t *o = p;
    if (o->magic != OVL_MAGIC || o->size != sizeof(ovl_t)) {
        syscall(SYS_munmap, p, sizeof(ovl_t));
        return 0;
    }
    g_last_live = now;
    return g_ovl = o;
}

/* ------------------------------------------------------------ drawing */
typedef struct { uint16_t *pix; int w, h; } surf_t;

static void dim(surf_t *s, int x, int y, int w, int h)
{
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > s->w) w = s->w - x;
    if (y + h > s->h) h = s->h - y;
    for (int j = 0; j < h; j++) {
        uint16_t *p = s->pix + (y + j) * s->w + x;
        for (int i = 0; i < w; i++) p[i] = (uint16_t)(p[i] >> 1 & 0x7bef);
    }
}

static void fill(surf_t *s, int x, int y, int w, int h, uint16_t c)
{
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > s->w) w = s->w - x;
    if (y + h > s->h) h = s->h - y;
    for (int j = 0; j < h; j++) {
        uint16_t *p = s->pix + (y + j) * s->w + x;
        for (int i = 0; i < w; i++) p[i] = c;
    }
}

static void pset(surf_t *s, int x, int y, uint16_t c)
{
    if (x >= 0 && y >= 0 && x < s->w && y < s->h) s->pix[y * s->w + x] = c;
}

static void line(surf_t *s, int x0, int y0, int x1, int y1, uint16_t c)
{
    int dx = x1 > x0 ? x1 - x0 : x0 - x1, sx = x0 < x1 ? 1 : -1;
    int dy = y1 > y0 ? y0 - y1 : y1 - y0, sy = y0 < y1 ? 1 : -1;
    int e = dx + dy;
    for (int n = 0; n < 4096; n++) {
        pset(s, x0, y0, c);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * e;
        if (e2 >= dy) { e += dy; x0 += sx; }
        if (e2 <= dx) { e += dx; y0 += sy; }
    }
}

static int text(surf_t *s, int x, int y, const char *t, int max, uint16_t c)
{
    int col = 0;
    for (int n = 0; n < max && t[n]; n++) {
        unsigned ch = (unsigned char)t[n];
        if ((ch & 0xc0) == 0x80) continue;       /* UTF-8: one '?' a character */
        if (ch >= 128) ch = '?';
        const unsigned char *g = font_glyphs[ch];
        for (int j = 0; j < FONT_H; j++)
            for (int i = 0; i < FONT_W; i++)
                if (g[j] >> (7 - i) & 1) pset(s, x + col * FONT_W + i, y + j, c);
        col++;
    }
    return col;
}

static int slen(const char *t, int max)
{
    int n = 0;
    while (n < max && t[n]) n++;
    return n;
}

int pspec_top(void) HIDDEN;                      /* pspec.c: below the spectrum's header */
const ovl_panel_t *pmeas_note(void) HIDDEN;      /* pmeas.c: a text box of nograb.so's own, or NULL */
const ovl_panel_t *psmooth_note(void) HIDDEN;    /* psmooth.c: another one */
const ovl_panel_t *ppace_note(void) HIDDEN;      /* ppace.c: pictures a second */
int pmeas_panel(void) HIDDEN;                    /* pmeas.c: phoenix's measurements at the bottom, -1 not known */

/* Where a text box goes: its corner, and from there down (a top corner) or
 * up (a bottom one) past the boxes that are already there, so two panels at
 * one corner, or a graph box in the way, do not cover each other. Both
 * painters ask here; overlay_draw starts the list again for each frame. */
static struct { int x, y, w, h; } g_put[OVL_PANELS + 3];
static int g_nput;

void povl_place(int corner, int w, int h, int bw, int bh, int *bx, int *by) HIDDEN;
void povl_place(int corner, int w, int h, int bw, int bh, int *bx, int *by)
{
    int low = corner == OVL_BL || corner == OVL_BR;
    int x = corner == OVL_TR || corner == OVL_BR ? w - bw - 6 : corner == OVL_TC ? (w - bw) / 2 : 6;
    /* (the bottom corners stay above phoenix's measurements: its row of
     * boxes, Statistics or a channel's table, as high as they are) */
    int panel = low ? pmeas_panel() : 0;
    int y0 = low ? h - bh - (panel + 5 > 30 ? panel + 5 : 30) : 6 + pspec_top();
    if (y0 < 6) y0 = 6 + pspec_top();                    /* a short plot: from the top */
    int y = y0;
    for (int pass = 0, hit = 1; hit && pass < OVL_PANELS; pass++) {
        hit = 0;
        for (int i = 0; i < g_nput; i++) {
            if (x >= g_put[i].x + g_put[i].w || g_put[i].x >= x + bw ||
                y >= g_put[i].y + g_put[i].h || g_put[i].y >= y + bh) continue;
            y = low ? g_put[i].y - bh - 4 : g_put[i].y + g_put[i].h + 4;
            hit = 1;
        }
    }
    if (y < 0 || y + bh > h) y = y0;                     /* no room: at its corner after all */
    if (g_nput < OVL_PANELS + 3) {
        g_put[g_nput].x = x; g_put[g_nput].y = y; g_put[g_nput].w = bw; g_put[g_nput].h = bh;
        g_nput++;
    }
    *bx = x; *by = y;
}

static void draw_panel(surf_t *s, const ovl_panel_t *p)
{
    int nl = p->nlines > OVL_LINES ? OVL_LINES : p->nlines;
    int bx, by, bw, bh;
    if (p->w > 0 && p->h > 0) {                          /* graph box */
        bx = p->x * s->w / 1000; by = p->y * s->h / 1000;
        bw = p->w * s->w / 1000; bh = p->h * s->h / 1000;
    } else {                                             /* text box at a corner */
        int cols = 0;
        for (int i = 0; i < nl; i++) { int l = slen(p->line[i].text, OVL_COLS); if (l > cols) cols = l; }
        if (!cols) return;
        bw = cols * FONT_W + 8; bh = nl * FONT_H + 6;
        povl_place(p->corner, s->w, s->h, bw, bh, &bx, &by);
    }
    if (bw < 8 || bh < 8) return;
    pcopy_mark(bx, by, bw, bh);
    if (p->box == OVL_BOX_DIM) dim(s, bx, by, bw, bh);
    else if (p->box == OVL_BOX_SOLID) fill(s, bx, by, bw, bh, phook_rgb565(p->box_rgb));
    if (p->frame_rgb) {
        uint16_t c = phook_rgb565(p->frame_rgb);
        line(s, bx, by, bx + bw - 1, by, c); line(s, bx, by + bh - 1, bx + bw - 1, by + bh - 1, c);
        line(s, bx, by, bx, by + bh - 1, c); line(s, bx + bw - 1, by, bx + bw - 1, by + bh - 1, c);
    }
    for (int i = 0; i < nl; i++)
        text(s, bx + 4, by + 3 + i * FONT_H, p->line[i].text, OVL_COLS, phook_rgb565(p->line[i].rgb));

    /* plotting area: below the text lines */
    int ax = bx + 4, ay = by + 3 + nl * FONT_H + 2, aw = bw - 8, ah = by + bh - 4 - ay;
    if (aw < 16 || ah < 16 || (!p->nseries && !p->nlabels && !p->grid_x && !p->grid_y)) return;
    if (p->grid_rgb) {
        uint16_t c = phook_rgb565(p->grid_rgb);
        for (int g = 0; g <= p->grid_x; g++) {
            int gx = ax + (p->grid_x ? g * (aw - 1) / p->grid_x : 0);
            for (int yy = ay; yy < ay + ah; yy += 3) pset(s, gx, yy, c);
        }
        for (int g = 0; g <= p->grid_y; g++) {
            int gy = ay + (p->grid_y ? g * (ah - 1) / p->grid_y : 0);
            for (int xx = ax; xx < ax + aw; xx += 3) pset(s, xx, gy, c);
        }
    }
    int ns = p->nseries > OVL_SERIES ? OVL_SERIES : p->nseries;
    for (int k = 0; k < ns; k++) {
        int n = p->series[k].n > OVL_PTS ? OVL_PTS : p->series[k].n;
        uint16_t c = phook_rgb565(p->series[k].rgb);
        int px = 0, py = 0;
        for (int i = 0; i < n; i++) {
            int x = ax + (int)((uint32_t)p->series[k].x[i] * (uint32_t)(aw - 1) / 65535u);
            int y = ay + (int)((uint32_t)p->series[k].y[i] * (uint32_t)(ah - 1) / 65535u);
            if (i) line(s, px, py, x, y, c); else pset(s, x, y, c);
            px = x; py = y;
        }
    }
    int nb = p->nlabels > OVL_LABELS ? OVL_LABELS : p->nlabels;
    for (int i = 0; i < nb; i++) {
        int l = slen(p->label[i].text, 12);
        int x = ax + (int)((uint32_t)p->label[i].x * (uint32_t)(aw - 1) / 65535u);
        int y = ay + (int)((uint32_t)p->label[i].y * (uint32_t)(ah - 1) / 65535u);
        if (x + l * FONT_W > ax + aw) x = ax + aw - l * FONT_W;
        if (y + FONT_H > ay + ah) y = ay + ah - FONT_H;
        text(s, x, y, p->label[i].text, 12, phook_rgb565(p->label[i].rgb));
    }
}

/* a panel that stands for a whole screen (a Bode plot, the curve tracer) */
static int whole_panel(const ovl_panel_t *p) { return p->w >= 900 && p->h >= 900; }

static int alive(const ovl_panel_t *p, long now)
{
    return p->show && !(p->seq & 1) && (long)(now - p->alive) <= (long)p->ttl;
}

/* pcover.c: one of them is shown and hides what is under it */
int povl_whole(void) HIDDEN;
int povl_whole(void)
{
    long now = now_s();
    const ovl_t *o = ovl(now);
    if (!o || !api()) return 0;
    for (int k = 0; k < OVL_PANELS; k++)
        if (whole_panel(&o->panel[k]) && o->panel[k].box == OVL_BOX_SOLID && alive(&o->panel[k], now)) return 1;
    return 0;
}

/* ppace.c, in the drawing thread: another number when a panel has changed since */
unsigned povl_changes(void) HIDDEN;
unsigned povl_changes(void)
{
    const ovl_t *o = g_ovl;
    unsigned n = 0;
    for (int k = 0; o && k < OVL_PANELS; k++) n += (o->panel[k].seq >> 1) + o->panel[k].show * 0x10000u;
    return n;
}

static int g_marks;                     /* something of ours was drawn on the last frame */

static void overlay_draw(void *plot)
{
    long now = now_s();
    g_marks = 0;
    const ovl_t *o = ovl(now);
    const ovl_panel_t *note = pmeas_note(), *note2 = psmooth_note(), *note3 = ppace_note();
    if (!(o || note || note2 || note3) || !api()) { static int once; if (!once++) dlog(o ? "libanolis does not match: overlay off" : "no overlay file yet", 0, 0); return; }
    int live = 0;
    for (int k = 0; o && k < OVL_PANELS; k++) {
        if (alive(&o->panel[k], now)) live |= 1 << k;
    }
    if (live) g_last_live = now;
    else if (!note && !note2 && !note3) return;
    surf_t s = { *(uint16_t **)((char *)plot + PLOT_PIX),
                 *(int *)((char *)plot + PLOT_W), *(int *)((char *)plot + PLOT_H) };
    static int lw, lh;
    if (s.w != lw || s.h != lh) { dlog(s.pix ? "plot size" : "plot without pixels", s.w, s.h); lw = s.w; lh = s.h; }
    if (!s.pix || s.w < 400 || s.h < 200 || s.w > 2048 || s.h > 2048) return;
    g_marks = 1;
    /* a graph over the whole wave area (Bode, the curve tracer) has it for
     * itself: the text boxes are back when it closes. The other graph boxes
     * take their place first, the text boxes go around them. */
    int whole = 0;
    g_nput = 0;
    for (int k = 0; live && k < OVL_PANELS; k++) {
        const ovl_panel_t *p = &o->panel[k];
        if (!(live >> k & 1) || p->w <= 0 || p->h <= 0) continue;
        if (whole_panel(p)) { whole = 1; continue; }
        g_put[g_nput].x = p->x * s.w / 1000; g_put[g_nput].y = p->y * s.h / 1000;
        g_put[g_nput].w = p->w * s.w / 1000; g_put[g_nput].h = p->h * s.h / 1000;
        g_nput++;
    }
    if (note && !whole && !(povl_styled && povl_styled(s.pix, s.w, s.h, note))) draw_panel(&s, note);
    if (note2 && !whole && !(povl_styled && povl_styled(s.pix, s.w, s.h, note2))) draw_panel(&s, note2);
    if (note3 && !whole && !(povl_styled && povl_styled(s.pix, s.w, s.h, note3))) draw_panel(&s, note3);
    for (int k = 0; k < OVL_PANELS; k++)
        if (live >> k & 1) {
            if (whole && (o->panel[k].w <= 0 || o->panel[k].h <= 0)) continue;
            uint32_t seq = o->panel[k].seq;
            if (!(seq & 1) && !(povl_styled && povl_styled(s.pix, s.w, s.h, &o->panel[k])))
                draw_panel(&s, &o->panel[k]);
        }
}

void theme_fx(void *plot) HIDDEN;
void pspec_frame(void *plot, int again) HIDDEN;

/* phoenix has two plots while its Zoom is on, each half as high: the wave
 * area and, below it, the zoomed part, with another time base. dsomod's
 * panels, the spectrum (its samples and its screen) and the decoder lanes
 * belong to the first, g_wave_main_plot [0xe8838 + 0x14]. */
static int main_known(void)
{
    static const struct { uint32_t at, word; } C[] = {      /* wave_area_reblit draws it */
        { 0x27450, 0xe59f5198 }, { 0x274c4, 0xe5950014 }, { 0x274c8, 0xebffc8df }, { 0x275f0, 0x000e8838 },
    };
    for (size_t i = 0; i < sizeof C / sizeof C[0]; i++)
        if (*(const volatile uint32_t *)C[i].at != C[i].word) return 0;
    return 1;
}

int povl_main(const void *plot) HIDDEN;
int povl_main(const void *plot)
{
    static int ok = -1;
    if (ok < 0) ok = phook_in_phoenix() && main_known();
    return !ok || *(void *const volatile *)(0xe8838 + 0x14) == plot;
}

/* phoenix's box with the delay, at the top right: shown whenever the delay
 * changes, taken away by a timer that only its keys start (the function at
 * 0x27b10, called with g_wave_main [0xe8840], clears these two). After a change
 * over SCPI, from a computer or by a screen of dsomod that puts the scope's
 * settings back, it stayed until the next turn of that knob. Here it goes
 * after 8 s */
static void delay_box(void)
{
    static int known = -1;
    static long since;
    volatile int32_t *on = (volatile int32_t *)(0xe8840 + 0x904), *arrow = (volatile int32_t *)(0xe8840 + 0x4f0);
    if (known < 0) {
        const volatile uint32_t *c = (const volatile uint32_t *)0x27b20;     /* mov r3, #0; str r3, [r4, #0x4f0]; str r3, [r4, #0x904] */
        known = main_known() && c[0] == 0xe3a03000 && c[1] == 0xe58434f0 && c[2] == 0xe5843904;
    }
    if (!known || !*on) { since = 0; return; }
    long now = now_s();
    if (!since) since = now;
    else if (now > since + 8) { *on = *arrow = 0; since = 0; }
}

int anolis_wave_plot_foregroud(void *plot)
{
    if (!A.fg) A.fg = (fg_t)phook_real_fn("libanolis", "anolis_wave_plot_foregroud");
    int r = 0;
    if (pcopy_light()) return 0;        /* what is drawn here is there already (pcopy.c) */
    pcopy_fore(1);
    if (phook_in_phoenix() && povl_main(plot)) delay_box();
    if (!pcover(plot)) {                /* (pcover.c: no effects, cursors and texts under a screen that covers them) */
        if (plot && phook_in_phoenix() && api()) theme_fx(plot);   /* ptheme.c: soft, glow, phosphor */
        pcopy_mark_panels(plot);
        r = A.fg ? A.fg(plot) : -1;
    }
    static int once;
    if (!once++) dlog(phook_in_phoenix() ? "foregroud hook active" : "foregroud hook off (not phoenix 20250418)", 0, 0);
    if (plot && phook_in_phoenix() && api() && povl_main(plot)) pspec_frame(plot, g_marks);   /* pspec.c: the spectrum screen */
    if (plot && phook_in_phoenix() && povl_main(plot)) overlay_draw(plot);
    pcopy_fore(0);
    return r;
}
