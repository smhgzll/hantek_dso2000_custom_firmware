/* dsomod on-screen menu: Overclock / Tools / System info */
#include "dsomod.h"
#include "ui.h"
#include "ptr.h"
#include "brand.h"
#include "term.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/sysinfo.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <linux/input.h>

/* palette and ui_t: ui.h. The screens follow the display theme in use
 * (uitheme.c): its colours, its corner radius, and anti-aliased Inter text
 * (fb.c). Positions are those of the 8x16 font's cells as before, so
 * la_ui.c's screen, which shares frame() and body_y(), still fits. */

/* layout helpers ---------------------------------------------------------*/
static int S(ui_t *u) { return u->fb.w >= 640 ? 2 : 1; }      /* text scale */
static int LH(ui_t *u) { return FONT_H * S(u) + 8; }          /* line height */
static int g_lh;                                               /* list(): its row height */

static int radius(int max)
{
    int r = ui_theme()->radius;
    return r > max ? max : r;
}

/* text where the 8x16 font's cell of this scale has its top left corner at
 * x, y; '\n' starts a new line. Returns the x after the last line. */
static int T(ui_t *u, int x, int y, const char *s, uint32_t c, int scale)
{
    int face = scale >= 2 ? DFACE_UI25 : DFACE_UI15;
    int base = scale >= 2 ? 24 : 13, step = scale >= 2 ? 28 : FONT_H;
    char line[256];
    int xe = x;
    for (;;) {
        size_t n = strcspn(s, "\n");
        snprintf(line, sizeof line, "%.*s", (int)n, s);
        xe = x + fb_atext(&u->fb, face, x, y + base, line, c);
        if (!s[n]) break;
        s += n + 1;
        y += step;
    }
    return xe;
}

static int Tf(ui_t *u, int x, int y, uint32_t c, int scale, const char *fmt, ...) __attribute__((format(printf, 6, 7)));
static int Tf(ui_t *u, int x, int y, uint32_t c, int scale, const char *fmt, ...)
{
    char b[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    return T(u, x, y, b, c, scale);
}

/* a card: the theme's panel, rounded, a hairline border */
static void card(ui_t *u, int x, int y, int w, int h)
{
    const uitheme_t *t = ui_theme();
    fb_rrect(&u->fb, x, y, w, h, radius(12), ui_mix(t->c[TC_PANEL_HI], t->c[TC_PANEL], 150), t->c[TC_PANEL], 240);
    fb_rrect_line(&u->fb, x, y, w, h, radius(12), ui_mix(t->c[TC_PANEL_HI], t->c[TC_ACCENT], 50), 200);
}

static int footer_h(ui_t *u) { (void)u; return FONT_H + 12; }

/* with a mouse: an x at the top right, the same as the MENU key. The first
 * thing of a screen: it also forgets the spots of the one before */
int ui_close_box(ui_t *u, int on)
{
    fb_t *f = &u->fb;
    const uint32_t *c = ui_theme()->c;
    input_spots(&u->in);
    if (!on || !input_mouse_there(&u->in)) return 0;
    int th = FONT_H * S(u) + 16, n = 26, x = f->w - 12 - n, y = (th - n) / 2, m = x + n / 2, k = y + n / 2;
    fb_rrect(f, x, y, n, n, radius(8), c[TC_PANEL_HI], c[TC_PANEL], 256);
    fb_rrect_line(f, x, y, n, n, radius(8), ui_mix(c[TC_PANEL_HI], c[TC_ACCENT], 110), 256);
    int a[4] = { (m - 5) * 16, (k - 5) * 16, (m + 5) * 16, (k + 5) * 16 }, b[4] = { (m - 5) * 16, (k + 5) * 16, (m + 5) * 16, (k - 5) * 16 };
    uint32_t ink = ui_readable(c[TC_TEXT], c[TC_PANEL]);
    fb_poly(f, a, 2, 32, ink, 256);
    fb_poly(f, b, 2, 32, ink, 256);
    input_spot_key(&u->in, x - 8, 0, n + 20, th, K_BACK, 0);
    return 1;
}

static int g_busy;                                           /* log_draw(): a command is at work, nothing to close */
static void frame(ui_t *u, const char *title, const char *footer)
{
    fb_t *f = &u->fb;
    const uitheme_t *t = ui_theme();
    const uint32_t *c = t->c;
    int th = FONT_H * S(u) + 16;
    fb_vgrad(f, 0, 0, f->w, f->h, c[TC_BG], c[TC_BG2]);
    /* the title bar: as phoenix's status bar in the theme */
    fb_vgrad(f, 0, 0, f->w, th, ui_mix(c[TC_SCREEN], c[TC_PANEL_HI], 150), c[TC_SCREEN]);
    brand_mark_small(f, 11, (th - BRAND_MARK_SMALL_PX) / 2);
    int face = S(u) >= 2 ? DFACE_UI25 : DFACE_UI15;
    fb_atext(f, face, 46, th / 2 + (S(u) >= 2 ? 8 : 5), title, c[TC_TEXT]);
    char v[48]; snprintf(v, sizeof v, "dsomod %s%s", DSOMOD_VERSION, oc_hw_ok() ? "" : "  EMULATOR");
    int right = ui_close_box(u, footer != NULL && !g_busy) ? 52 : 14;
    fb_atext(f, DFACE_UI12, f->w - right - fb_atext_w(DFACE_UI12, v), th / 2 + 4, v, ui_readable(c[TC_TEXT_DIM], c[TC_SCREEN]));
    fb_fill(f, 0, th, f->w, 2, c[TC_ACCENT]);
    if (footer) {
        int fh = footer_h(u), fy = f->h - fh;
        fb_vgrad(f, 0, fy, f->w, fh, c[TC_SCREEN], ui_mix(c[TC_SCREEN], c[TC_PANEL_HI], 110));
        fb_fill(f, 0, fy, f->w, 1, ui_mix(c[TC_PANEL_HI], c[TC_ACCENT], 60));
        fb_atext(f, DFACE_UI15, 14, fy + fh / 2 + 5, footer, ui_readable(c[TC_TEXT_DIM], c[TC_SCREEN]));
    }
}

static int body_y(ui_t *u) { return FONT_H * S(u) + 30; }

/* footer hints: the scope's front panel has no arrow/OK/back keys, name its
 * knobs instead (PANEL_* defaults in input.c) */
static int has_panel(ui_t *u)
{
    for (int i = 0; i < u->in.n; i++) if (u->in.panel[i]) return 1;
    return 0;
}
#define HINT(u, pc, panel) (has_panel(u) ? (panel) : (pc))

/* generic list menu --------------------------------------------------------*/
typedef struct {
    const char *label;
    char value[40];        /* optional right-aligned value */
    uint32_t vcolor;
    int adjustable;        /* LEFT/RIGHT change value */
} item_t;

typedef void (*draw_fn)(ui_t *, void *);

/* returns: index selected with OK, -1 on BACK.
 * *adj receives -1/+1 when LEFT/RIGHT pressed on an adjustable item
 * (the item index is returned in that case too). */
static int list(ui_t *u, const char *title, item_t *it, int n, int *sel, int *adj,
                draw_fn extra, void *ctx, int list_w)
{
    if (adj) *adj = 0;
    for (;;) {
        frame(u, title, HINT(u, "UP/DOWN: select   LEFT/RIGHT: change   OK: enter   BACK: return",
                                "V0 knob: select   H-POS knob: change   V0 push: enter   MENU: back"));
        const uitheme_t *t = ui_theme();
        const uint32_t *c = t->c;
        fb_t *f = &u->fb;
        int y0 = body_y(u), lw = list_w ? list_w : f->w - 24;
        int avail = f->h - footer_h(u) - 8 - (y0 - 6);
        /* rows of LH (40 px on the LCD), closer when many; a window that
         * follows the selection when they do not fit */
        int lh = LH(u), shown = n;
        if (n * lh > avail) lh = avail / n;
        if (lh < 26) { lh = 26; shown = avail / lh; }
        g_lh = lh;
        int first = 0;
        if (shown < n) {
            first = *sel - shown / 2;
            if (first < 0) first = 0;
            if (first > n - shown) first = n - shown;
        }
        int big = S(u) >= 2 && lh >= 34;
        int lf = big ? DFACE_UI25 : DFACE_UI18, vf = big ? DFACE_UI18 : DFACE_UI15;
        for (int k = 0; k < shown; k++) {
            int i = first + k, y = y0 - 6 + k * lh, h = lh - 4;
            int selc = i == *sel;
            uint32_t text = c[TC_TEXT];
            if (selc) {
                fb_rrect(f, 8, y, lw, h, radius(10), ui_mix(c[TC_PANEL_HI], c[TC_ACCENT], 120),
                         ui_mix(c[TC_PANEL], c[TC_ACCENT], 90), 256);
                fb_rrect_line(f, 8, y, lw, h, radius(10), c[TC_ACCENT], 256);
                fb_rrect_line(f, 9, y + 1, lw - 2, h - 2, radius(10) - 1, ui_mix(c[TC_ACCENT], 0xffffff, 90), 90);
                fb_fill(f, 8 + 4, y + h / 4, 3, h / 2, c[TC_ACCENT]);
                text = ui_luma(ui_mix(c[TC_PANEL_HI], c[TC_ACCENT], 105)) > 150 ? c[TC_FIELD_TEXT] : (t->light ? c[TC_TEXT] : 0xffffff);
            } else {
                fb_rrect(f, 8, y, lw, h, radius(10), ui_mix(c[TC_PANEL_HI], c[TC_PANEL], 110), c[TC_PANEL], 200);
            }
            input_spot(&u->in, 8, y, lw, h, 1 + i);
            int base = y + h / 2 + (big ? 8 : 6);
            char lab[64];
            snprintf(lab, sizeof lab, "%s", it[i].label);
            int lab_max = lw - 40;
            if (it[i].value[0]) {
                /* the value at the right, in a pill; < > marks when it can change */
                int vw = fb_atext_w(vf, it[i].value), pw = vw + (it[i].adjustable ? 40 : 18);
                int ph = h - 10, px = 8 + lw - 8 - pw, py = y + 5;
                uint32_t vc = it[i].vcolor ? it[i].vcolor : C_CYAN;
                if (selc) vc = text;
                else vc = ui_readable(vc, c[TC_PANEL]);
                fb_rrect(f, px, py, pw, ph, ph / 2 > radius(10) ? radius(10) : ph / 2,
                         ui_mix(c[TC_BG], c[TC_PANEL], 80), ui_mix(c[TC_BG], c[TC_PANEL], 80), selc ? 110 : 200);
                int vx = px + (pw - vw) / 2;
                fb_atext(f, vf, vx, py + ph / 2 + (big ? 6 : 5), it[i].value, vc);
                if (it[i].adjustable) {
                    int my = (py + ph / 2) * 16, d = 64;
                    int l[6] = { (px + 14) * 16, my - d, (px + 10) * 16, my, (px + 14) * 16, my + d };
                    int r[6] = { (px + pw - 14) * 16, my - d, (px + pw - 10) * 16, my, (px + pw - 14) * 16, my + d };
                    fb_poly(f, l, 3, 28, vc, 220);
                    fb_poly(f, r, 3, 28, vc, 220);
                    input_spot(&u->in, px, y, pw / 2, h, 100 + i);
                    input_spot(&u->in, px + pw / 2, y, pw - pw / 2 + 8, h, 200 + i);
                }
                lab_max = px - 8 - 22;
            }
            /* a label that does not fit ends in an ellipsis */
            if (fb_atext_w(lf, lab) > lab_max) {
                int l = (int)strlen(lab);
                while (l > 1 && (fb_atext_w(lf, lab) + fb_atext_w(lf, "\xe2\x80\xa6") > lab_max || (lab[l - 1] & 0xc0) == 0x80)) lab[--l] = 0;
                snprintf(lab + l, sizeof lab - (size_t)l, "\xe2\x80\xa6");
            }
            fb_atext(f, lf, 22, base, lab, text);
        }
        if (shown < n) {                          /* more rows above / below */
            uint32_t mc = ui_readable(c[TC_TEXT_DIM], c[TC_BG]);
            int ax = 8 + lw / 2;
            if (first > 0) { int a[6] = { (ax - 8) * 16, (y0 - 2) * 16, ax * 16, (y0 - 8) * 16, (ax + 8) * 16, (y0 - 2) * 16 }; fb_poly(f, a, 3, 32, mc, 256); }
            if (first + shown < n) {
                int yb = y0 - 6 + shown * lh + 2;
                int a[6] = { (ax - 8) * 16, yb * 16, ax * 16, (yb + 6) * 16, (ax + 8) * 16, yb * 16 };
                fb_poly(f, a, 3, 32, mc, 256);
            }
        }
        if (extra) extra(u, ctx);
        fb_flush(&u->fb);

        int k = input_wait(&u->in, 1000, NULL);
        switch (k) {
        case K_UP:    *sel = (*sel + n - 1) % n; break;
        case K_DOWN:  *sel = (*sel + 1) % n; break;
        case K_LEFT:  case K_RIGHT:
            if (it[*sel].adjustable && adj) { *adj = k == K_LEFT ? -1 : 1; return *sel; }
            break;
        case K_OK:    return *sel;
        case K_BACK:  return -1;
        case K_PTR: {                             /* a row: chosen; its < or >: the value */
            int id = u->in.hit;
            if (u->in.ptype == PTR_WHEEL) { *sel = (*sel + n + (u->in.pwheel > 0 ? -1 : 1)) % n; break; }
            if (u->in.ptype != PTR_DOWN) break;
            if (id >= 100) {
                *sel = id % 100;
                if (adj) { *adj = id >= 200 ? 1 : -1; return *sel; }
            } else {
                int was = *sel;
                *sel = id - 1;
                if (*sel == was || !it[*sel].adjustable) return *sel;
            }
            break; }
        case K_NONE:  if (extra) return -2;   /* periodic refresh request */
                      break;
        }
    }
}

/* the space under a list's n rows (for the extra panels below it) */
static int below_list(ui_t *u, int n) { return body_y(u) - 6 + n * (g_lh ? g_lh : LH(u)) + 10; }

/* a dialog card in the middle of the screen: text lines, then two key
 * labels (what OK and BACK do) */
static void dialog(ui_t *u, const char *msg, uint32_t col, const char *ok, const char *back)
{
    fb_t *f = &u->fb;
    const uint32_t *c = ui_theme()->c;
    int nl = 1, w = 0;
    char b[512];
    snprintf(b, sizeof b, "%s", msg);
    for (char *l = b, *e; l; l = e ? e + 1 : NULL) {
        e = strchr(l, '\n');
        if (e) *e = 0;
        int lw = fb_atext_w(DFACE_UI25, l);
        if (lw > w) w = lw;
        if (e) { *e = '\n'; nl++; }
    }
    int cw = w + 64 < 420 ? 420 : w + 64, ch = nl * 30 + 92;
    if (cw > f->w - 40) cw = f->w - 40;
    int y0 = body_y(u), yb = f->h - footer_h(u);
    int cx = (f->w - cw) / 2, cy = y0 + (yb - y0 - ch) / 2;
    card(u, cx, cy, cw, ch);
    fb_fill(f, cx + 16, cy + 14, 4, nl * 30 - 6, col);
    int y = cy + 14;
    for (char *l = b, *e; l; l = e ? e + 1 : NULL, y += 30) {
        e = strchr(l, '\n');
        if (e) *e = 0;
        fb_atext(f, DFACE_UI25, cx + 32, y + 20, l, c[TC_TEXT]);
    }
    /* the keys */
    const char *lab[2] = { ok, back };
    int bx = cx + cw - 16;
    for (int i = 1; i >= 0; i--) {
        if (!lab[i]) continue;
        int bw = fb_atext_w(DFACE_UI15, lab[i]) + 28, bh = 30, by = cy + ch - bh - 14;
        bx -= bw;
        if (i == 0) fb_rrect(f, bx, by, bw, bh, radius(15), ui_mix(c[TC_ACCENT], 0xffffff, 30), c[TC_ACCENT], 256);
        else fb_rrect_line(f, bx, by, bw, bh, radius(15), ui_mix(c[TC_TEXT_DIM], c[TC_PANEL], 60), 256);
        input_spot_key(&u->in, bx, by - 6, bw, bh + 12, i ? K_BACK : K_OK, 0);
        uint32_t tc = i == 0 ? (ui_luma(c[TC_ACCENT]) > 150 ? c[TC_FIELD_TEXT] : 0xffffff) : c[TC_TEXT];
        fb_atext(f, DFACE_UI15, bx + 14, by + bh / 2 + 5, lab[i], tc);
        bx -= 10;
    }
}

static int confirm(ui_t *u, const char *title, const char *q)
{
    for (;;) {
        frame(u, title, HINT(u, "OK: yes      BACK: no", "V0 push: yes      MENU: no"));
        dialog(u, q, C_WARN, HINT(u, "OK: continue", "V0 push: continue"), HINT(u, "BACK: cancel", "MENU: cancel"));
        fb_flush(&u->fb);
        int k = input_wait(&u->in, -1, NULL);
        if (k == K_OK) return 1;
        if (k == K_BACK) return 0;
    }
}

/* for the other screens (ui.h) */
int  ui_scale(ui_t *u) { return S(u); }
int  ui_body_y(ui_t *u) { return body_y(u); }
void ui_frame(ui_t *u, const char *title, const char *footer) { frame(u, title, footer); }
int  ui_has_panel(ui_t *u) { return has_panel(u); }

/* run a shell command, streaming its output to a scrolling log -----------*/
#define LOG_LINES 64
static char g_log[LOG_LINES][128];
static int g_nlog;
static ui_t *g_ui;
static const char *g_title;

static void log_draw(ui_t *u, const char *title, const char *status, uint32_t sc)
{
    g_busy = !status;
    frame(u, title, status ? HINT(u, "OK / BACK: return", "V0 push / MENU: return")
                           : "working\xe2\x80\xa6 please wait, do not remove the USB drive");
    fb_t *f = &u->fb;
    g_busy = 0;
    if (status) input_spot_key(&u->in, 0, FONT_H * S(u) + 18, f->w, f->h, K_OK, 0);     /* a click anywhere */
    int lh = fb_face_line(DFACE_MONO15), y0 = body_y(u) - 8;
    int ch = f->h - footer_h(u) - 8 - y0;
    card(u, 8, y0, f->w - 16, ch);
    int rows = (ch - 16) / lh;
    /* long lines go on in the next row; the last lines that fit are shown */
    int maxc = (f->w - 40) / fb_atext_w(DFACE_MONO15, "0");
    if (maxc < 8) maxc = 8;
    int first = g_nlog, used = 0;
    while (first > 0 && first > g_nlog - LOG_LINES) {
        int n = ((int)strlen(g_log[(first - 1) % LOG_LINES]) + maxc - 1) / maxc;
        if (n < 1) n = 1;
        if (used + n > rows) break;
        used += n;
        first--;
    }
    int y = y0 + 8;
    for (int i = first; i < g_nlog; i++) {
        const char *l = g_log[i % LOG_LINES];
        uint32_t lc = l[0] == '$' && l[1] == ' ' ? C_TITLE : C_TEXT;
        size_t len = strlen(l), o = 0;
        do {
            char part[160];
            snprintf(part, sizeof part, "%.*s", maxc, l + o);
            fb_atext(f, DFACE_MONO15, 20, y + fb_face_base(DFACE_MONO15), part, lc);
            y += lh;
            o += (size_t)maxc;
        } while (o < len);
    }
    if (status) {                                 /* DONE / FAILED: a badge at the top right */
        int bw = fb_atext_w(DFACE_UI18, status) + 32, bh = 30, bx = f->w - 20 - bw, by = y0 + 10;
        fb_rrect(f, bx, by, bw, bh, radius(15), ui_mix(sc, 0xffffff, 40), sc, 256);
        fb_atext(f, DFACE_UI18, bx + 16, by + bh / 2 + 6, status, ui_luma(sc) > 150 ? 0x101010 : 0xffffff);
    }
    fb_flush(&u->fb);
}

static void log_add(const char *s)
{
    snprintf(g_log[g_nlog % LOG_LINES], sizeof g_log[0], "%s", s);
    g_nlog++;
    if (g_ui) log_draw(g_ui, g_title, NULL, 0);
}

static void log_begin(ui_t *u, const char *title) { g_ui = u; g_title = title; g_nlog = 0; log_draw(u, title, NULL, 0); }

static void log_end(ui_t *u, int ok)
{
    log_draw(u, g_title, ok ? "DONE" : "FAILED", ok ? C_OK : C_ERR);
    g_ui = NULL;
    for (;;) { int k = input_wait(&u->in, -1, NULL); if (k == K_OK || k == K_BACK) break; }
}

static int run_cmd(ui_t *u, const char *title, const char *cmd)
{
    log_begin(u, title);
    char line[256];
    snprintf(line, sizeof line, "$ %s", cmd); log_add(line);
    FILE *p = popen(cmd, "r");
    if (!p) { log_add(strerror(errno)); log_end(u, 0); return -1; }
    while (fgets(line, sizeof line, p)) { line[strcspn(line, "\r\n")] = 0; log_add(line); }
    int st = pclose(p);
    int ok = WIFEXITED(st) && WEXITSTATUS(st) == 0;
    log_end(u, ok);
    return ok ? 0 : -1;
}

/* ======================================================= OVERCLOCK screen */
static const int cpu_presets[] = { 16, 18, 20, 22, 24, 26, 27, 28, 29 };   /* 408..720 */
static const int ddr_presets[] = { 12, 13, 14, 15, 16 };                  /* 312..408 */

static int step_preset(const int *p, int n, int cur, int dir)
{
    int i;
    for (i = 0; i < n && p[i] < cur; i++) ;
    if (i < n && p[i] == cur) i += dir;
    else if (dir < 0) i--;
    if (i < 0) i = 0;
    if (i >= n) i = n - 1;
    return p[i];
}

typedef struct { conf_t oc; int cpu_n, ddr_n; } oc_ctx_t;

static void oc_panel(ui_t *u, void *vctx)
{
    oc_ctx_t *c = vctx;
    pll_t cpu = {0}, ddr = {0};
    oc_read(&cpu, &ddr);
    fb_t *f = &u->fb;
    int x = f->w / 2 + 20, y = body_y(u), w = f->w - x - 12, lh = FONT_H + 6;
    int en = conf_int(&c->oc, "ENABLED", 0), trial = conf_int(&c->oc, "TRIAL", 0);
    int bn = conf_int(&c->oc, "CPU_N", CPU_N_STOCK), bd = conf_int(&c->oc, "MEM_N", DDR_N_STOCK);
    const char *fs = conf_get(&c->oc, "FAILSAFE", "");
    card(u, x - 12, y - 10, w + 12, 13 * lh + 30);
    T(u, x, y, "Current clocks", C_TITLE, 1); y += FONT_H + 10;
    Tf(u, x, y, C_TEXT, 1, "CPU : %3d MHz  N=%d %s", pll_mhz(&cpu), cpu.n, cpu.locked ? "lock" : "UNLOCK"); y += lh;
    Tf(u, x, y, C_TEXT, 1, "DDR : %3d MHz  N=%d %s", pll_mhz(&ddr), ddr.n, ddr.locked ? "lock" : "UNLOCK"); y += lh;
    Tf(u, x, y, C_TEXT, 1, "Profile: %s", oc_profile_of(cpu.n, ddr.n)); y += lh;
    T(u, x, y, "stock: CPU 408, DDR 312", C_DIM, 1); y += lh + 6;
    T(u, x, y, "At boot", C_TITLE, 1); y += FONT_H + 10;
    if (en) {
        Tf(u, x, y, C_OK, 1, "%s: CPU %d / DDR %d MHz", oc_profile_of(bn, bd), 24 * (bn + 1), 24 * (bd + 1));
        y += lh;
        if (trial > 0) Tf(u, x, y, C_WARN, 1, "trial: %d of %d starts left", trial, OC_TRIAL_BOOTS);
        else T(u, x, y, "confirmed", C_OK, 1);
        y += lh;
        T(u, x, y, "back to stock if a start ends", C_DIM, 1); y += lh;
        Tf(u, x, y, C_DIM, 1, "within %ld s (crash, power-off)",
           trial > 0 ? conf_int(&c->oc, "TRIAL_SECS", 600) : conf_int(&c->oc, "STABLE_SECS", 120));
    } else T(u, x, y, "off (stock clocks)", C_DIM, 1);
    y += lh + 12;
    if (fs[0]) {                              /* the failsafe's reason, on two lines */
        char a[48], b[48];
        int cut = (int)strlen(fs) > 40 ? 40 : (int)strlen(fs);
        while (cut < (int)strlen(fs) && cut > 20 && fs[cut] != ' ') cut--;
        snprintf(a, sizeof a, "%.*s", cut, fs);
        snprintf(b, sizeof b, "%.44s", fs[cut] ? fs + cut + 1 : "");
        T(u, x, y, "Turned off by the failsafe:", C_WARN, 1); y += lh;
        T(u, x, y, a, C_DIM, 1); y += lh;
        T(u, x, y, b, C_DIM, 1); y += lh;
    } else if (!oc_hw_ok()) T(u, x, y, "EMULATOR: registers simulated", C_WARN, 1);
    else if (c->cpu_n > 26) T(u, x, y, ">648MHz: often unstable!", C_WARN, 1);
    else if (c->ddr_n > 13) T(u, x, y, "DDR OC: may crash when cold", C_WARN, 1);
}

static void screen_overclock(ui_t *u)
{
    oc_ctx_t c = {0};
    conf_load(&c.oc, OC_CONF);
    c.cpu_n = conf_int(&c.oc, "CPU_N", CPU_N_STOCK);
    c.ddr_n = conf_int(&c.oc, "MEM_N", DDR_N_STOCK);
    int sel = 0, adj;
    for (;;) {
        item_t it[] = {
            { "Profile"   , "", 0, 1 },
            { "CPU clock" , "", 0, 1 },
            { "DDR clock" , "", 0, 1 },
            { "Apply now (until power-off)" },
            { "Stability test (60 s)" },
            { "Save + enable at boot" },
            { "Disable at boot" },
            { "Restore stock clocks" },
            { "Back" },
        };
        snprintf(it[0].value, sizeof it[0].value, "%s", oc_profile_of(c.cpu_n, c.ddr_n));
        snprintf(it[1].value, sizeof it[1].value, "%d MHz", 24 * (c.cpu_n + 1));
        snprintf(it[2].value, sizeof it[2].value, "%d MHz", 24 * (c.ddr_n + 1));
        it[1].vcolor = c.cpu_n > 26 ? C_WARN : 0;
        it[2].vcolor = c.ddr_n > 13 ? C_WARN : 0;
        int r = list(u, "Overclock", it, 9, &sel, &adj, oc_panel, &c, u->fb.w / 2);
        if (r == -2) continue;
        if (r < 0 || r == 8) return;
        if (r == 0 && adj) {                 /* stock -> mild -> strong; custom: from the ends */
            int i;
            for (i = 0; i < OC_NPROFILES; i++)
                if (oc_profiles[i].cpu_n == c.cpu_n && oc_profiles[i].ddr_n == c.ddr_n) break;
            i = i < OC_NPROFILES ? i + adj : adj > 0 ? 0 : OC_NPROFILES - 1;
            if (i < 0) i = 0;
            if (i >= OC_NPROFILES) i = OC_NPROFILES - 1;
            c.cpu_n = oc_profiles[i].cpu_n; c.ddr_n = oc_profiles[i].ddr_n;
            continue;
        }
        if (r == 1 && adj) { c.cpu_n = step_preset(cpu_presets, 9, c.cpu_n, adj); continue; }
        if (r == 2 && adj) { c.ddr_n = step_preset(ddr_presets, 5, c.ddr_n, adj); continue; }
        if (r <= 2) continue;
        if (r == 3) {
            if (!confirm(u, "Overclock", "Apply these clocks now?\nIf the scope freezes, just\npower-cycle: nothing is saved.")) continue;
            log_begin(u, "Overclock: apply");
            int e = oc_set_cpu_n(c.cpu_n, log_add);
            if (!e) e = oc_set_ddr_n(c.ddr_n, log_add);
            log_end(u, !e);
        } else if (r == 4) {
            if (!confirm(u, "Overclock", "Test the clocks running now\nfor 60 s? An error puts the\nstock clocks back.")) continue;
            run_cmd(u, "Overclock: stability test", "/usr/bin/dsomod oc test 60 2>&1");
        } else if (r == 5) {
            int stock = c.cpu_n == CPU_N_STOCK && c.ddr_n == DDR_N_STOCK;
            char q[256], m[64];
            snprintf(q, sizeof q, "Use these clocks at every start?\n"
                     "The next %d starts are trials: a\nstability test, and a start that\n"
                     "ends within %ld minutes (crash or\npower-off) turns overclock off.",
                     OC_TRIAL_BOOTS, (conf_int(&c.oc, "TRIAL_SECS", 600) + 59) / 60);
            if (!stock && !confirm(u, "Overclock", q)) continue;
            log_begin(u, "Overclock: save");
            int e = oc_save_boot(&c.oc, c.cpu_n, c.ddr_n);
            log_add(e ? "write failed!" : stock ? "stock clocks: overclock off at boot" : "saved " OC_CONF);
            snprintf(m, sizeof m, "applied %ld s after each confirmed start", conf_int(&c.oc, "BOOT_DELAY", 30));
            if (!e && !stock) log_add(m);
            log_end(u, !e);
        } else if (r == 6) {
            conf_set_int(&c.oc, "ENABLED", 0);
            conf_set_int(&c.oc, "TRIAL", 0);
            conf_save(&c.oc, OC_CONF, "# dsomod overclock settings (dsomod menu > Overclock, dsomod oc)\n");
        } else if (r == 7) {
            log_begin(u, "Overclock: stock");
            int e = oc_set_ddr_n(DDR_N_STOCK, log_add);
            e |= oc_set_cpu_n(CPU_N_STOCK, log_add);
            c.cpu_n = CPU_N_STOCK; c.ddr_n = DDR_N_STOCK;
            log_end(u, !e);
        }
        conf_load(&c.oc, OC_CONF);           /* the test or the failsafe may have changed it */
    }
}

/* ============================================================ TOOLS screen */
#define RESTORE_READY "/tmp/dsomod_restore.ready"   /* restore.sh plan: items to apply */
static int usb_ok(void)
{
    char m[4096];
    return read_file("/proc/mounts", m, sizeof m) > 0 && strstr(m, " " USB_ROOT " ");
}

static void screen_colors(ui_t *u);

/* Back USB port: the serial console OR network next to USBTMC, never both
 * (USB endpoints; usbport.c). Each choice runs "dsomod usbport". */
/* something was changed that the scope reads at power-on only: leaving the menu
 * reboots then, see cmd_menu() */
static int g_need_reboot;

static void screen_usbport(ui_t *u)
{
    static const char *mode[] = { "console", "ecm", "rndis", "usbtmc" };
    int sel = 0;
    for (;;) {
        item_t it[] = {
            { "USBTMC + serial console" },
            { "USBTMC + network (ECM)" },
            { "USBTMC + network (RNDIS)" },
            { "USBTMC only" },
            { "Back" },
        };
        int con_inst = usbport_console_installed(), con = usbport_console_enabled();
        /* the network needs 70-network and the network kernel (TCP/IP) */
        const char *no_net = !file_exists("/usr/sbin/dsomod-net") ? "no 70-network" :
                             !file_exists("/proc/sys/net/ipv4") ? "no net kernel" : NULL;
        const char *net = usbport_net_mode();
        int cur = con ? 0 : !strcmp(net, "ecm") ? 1 : !strcmp(net, "rndis") ? 2 : 3;
        for (int i = 0; i < 4; i++) {
            if (i == 0 && !con_inst) { snprintf(it[i].value, sizeof it[i].value, "not installed"); it[i].vcolor = C_DIM; }
            else if ((i == 1 || i == 2) && no_net) { snprintf(it[i].value, sizeof it[i].value, "%s", no_net); it[i].vcolor = C_DIM; }
            else if (i == cur) { snprintf(it[i].value, sizeof it[i].value, "selected"); it[i].vcolor = C_OK; }
        }
        int r = list(u, "Back USB port", it, 5, &sel, NULL, NULL, NULL, 0);
        if (r < 0 || r == 4) return;
        if (r == cur || (r == 0 && !con_inst) || ((r == 1 || r == 2) && no_net)) continue;
        const char *q =
            r == 0 ? "Serial console on the back port.\nNetwork over the back port\nis turned off. Restart to apply." :
            r == 3 ? "USBTMC only on the back port.\nConsole and network over the\nback port off. Restart to apply." :
                     "Network over the back port.\nThe USB serial console is\nturned off. Restart to apply.";
        if (!confirm(u, "Back USB port", q)) continue;
        char cmd[96];
        snprintf(cmd, sizeof cmd, "/usr/bin/dsomod usbport %s 2>&1", mode[r]);
        run_cmd(u, "Back USB port", cmd);
        g_need_reboot = 1;                        /* set up at boot (usbport.c) */
    }
}

/* Features: those of features.c (phase 7, the spectrum analyzer), on or off here,
 * with "dsomod feature" or on the web page. phoenix starts again when the
 * dsomod menu closes and then shows or hides their menu items. */
static void feat_where(ui_t *u, void *ctx)
{
    int i = *(int *)ctx;
    if (i < 0 || i >= g_nfeatures) return;
    int y = below_list(u, g_nfeatures + 1) + 4;
    T(u, 20, y, g_features[i].where, C_DIM, 1);
    T(u, 20, y + 2 * FONT_H, "Tested in the emulator only (docs/EXPERIMENTAL.md).", C_DIM, 1);
}

static void screen_features(ui_t *u)
{
    int sel = 0;
    for (;;) {
        item_t it[16 + 1];
        int n = g_nfeatures < 16 ? g_nfeatures : 16;
        memset(it, 0, sizeof it);
        for (int i = 0; i < n; i++) {
            int on = feature_on(g_features[i].name);
            it[i].label = g_features[i].title;
            snprintf(it[i].value, sizeof it[i].value, on ? "On" : "Off");
            it[i].vcolor = on ? C_OK : C_DIM;
        }
        it[n].label = "Back";
        int r = list(u, "Features", it, n + 1, &sel, NULL, feat_where, &sel, 0);
        if (r == -2) continue;
        if (r < 0 || r == n) return;
        feature_set(g_features[r].name, !feature_on(g_features[r].name));
    }
}

/* Tools > Plugins (experimental feature PLUGINS, plugin.c, docs/PLUGINS.md):
 * turn a plugin on or off, remove it, or install a .tar from the USB stick's
 * top folder. Their menu items change when phoenix starts again, which it
 * does when the dsomod menu closes. */
#define PLUG_SHOWN 8

static void say(ui_t *u, const char *title, const char *msg)
{
    char b[512];
    size_t o = 0, ls = 0;                         /* lines of at most 600 px */
    for (const char *s = msg; *s && o + 2 < sizeof b; s++) {
        if (*s == ' ' && o > ls) {
            char w[512];
            size_t n = strcspn(s + 1, " \n");
            snprintf(w, sizeof w, "%.*s %.*s", (int)(o - ls), b + ls, (int)n, s + 1);
            if (fb_atext_w(DFACE_UI25, w) > 600) { b[o++] = '\n'; ls = o; continue; }
        }
        b[o++] = *s;
        if (*s == '\n') ls = o;
    }
    b[o] = 0;
    for (;;) {
        frame(u, title, HINT(u, "OK or BACK: return", "V0 push or MENU: return"));
        dialog(u, b, C_TITLE, HINT(u, "OK: return", "V0 push: return"), NULL);
        fb_flush(&u->fb);
        int k = input_wait(&u->in, -1, NULL);
        if (k == K_OK || k == K_BACK) return;
    }
}

typedef struct { plugin_info_t *p; int n, *sel; } plugctx_t;

static void plug_about(ui_t *u, void *ctx)
{
    plugctx_t *c = ctx;
    int y = below_list(u, c->n + 2) + 4;
    char t[160];
    if (*c->sel < c->n) {                        /* name, version, description: 2 lines of 94 */
        const plugin_info_t *p = &c->p[*c->sel];
        snprintf(t, sizeof t, "%s %s: %s", p->name, p->version, p->desc);
        char *cut = NULL;
        if (strlen(t) > 94) {
            for (char *s = t + 94; s > t && !cut; s--) if (*s == ' ') cut = s;
            if (cut) *cut = 0;
        }
        T(u, 20, y, t, C_DIM, 1);
        if (cut) T(u, 20, y + FONT_H + 2, cut + 1, C_DIM, 1);
        if (p->problem[0]) T(u, 20, y + 2 * (FONT_H + 2), p->problem, C_ERR, 1);
    } else if (*c->sel == c->n)
        T(u, 20, y, "A plugin's .tar file in the USB stick's top folder.", C_DIM, 1);
    T(u, 20, y + 4 * FONT_H, "Plugins run programs as root: install only plugins you trust (docs/PLUGINS.md).", C_DIM, 1);
}

static void screen_plugin_install(ui_t *u)
{
    if (!usb_ok()) { say(u, "Install a plugin", "Insert a USB stick with the plugin's .tar file in its top folder."); return; }
    char names[PLUG_SHOWN][64];
    int n = 0;
    DIR *d = opendir(USB_ROOT);
    struct dirent *e;
    while (d && n < PLUG_SHOWN && (e = readdir(d))) {
        size_t l = strlen(e->d_name);
        if (e->d_name[0] == '.' || l < 5 || l >= sizeof names[0] || strcasecmp(e->d_name + l - 4, ".tar")) continue;
        snprintf(names[n++], sizeof names[0], "%.63s", e->d_name);
    }
    if (d) closedir(d);
    if (!n) { say(u, "Install a plugin", "No .tar file in the USB stick's top folder."); return; }
    item_t it[PLUG_SHOWN + 1];
    memset(it, 0, sizeof it);
    for (int i = 0; i < n; i++) it[i].label = names[i];
    it[n].label = "Back";
    int sel = 0, r = list(u, "Install a plugin", it, n + 1, &sel, NULL, NULL, NULL, 0);
    if (r < 0 || r == n) return;
    char q[160], path[128], msg[256];
    snprintf(q, sizeof q, "Install %.40s?\nIts programs run as root:\ninstall only plugins you trust.", names[r]);
    if (!confirm(u, "Install a plugin", q)) return;
    snprintf(path, sizeof path, USB_ROOT "/%s", names[r]);
    plugin_install(path, 1, msg, sizeof msg);
    say(u, "Install a plugin", msg);
}

static void screen_plugins(ui_t *u)
{
    if (!feature_on("PLUGINS")) {
        say(u, "Plugins", "The experimental feature Plugins is off: turn it on in Tools > Features first.");
        return;
    }
    int sel = 0;
    for (;;) {
        plugin_info_t p[PLUG_SHOWN];
        int n = plugin_infos(p, PLUG_SHOWN);
        item_t it[PLUG_SHOWN + 2];
        memset(it, 0, sizeof it);
        for (int i = 0; i < n; i++) {
            it[i].label = p[i].title[0] ? p[i].title : p[i].name;
            snprintf(it[i].value, sizeof it[i].value, p[i].problem[0] ? "problem" : p[i].on ? "On" : "Off");
            it[i].vcolor = p[i].problem[0] ? C_ERR : p[i].on ? C_OK : C_DIM;
        }
        it[n].label = "Install from USB";
        it[n + 1].label = "Back";
        if (sel > n + 1) sel = n + 1;
        plugctx_t c = { p, n, &sel };
        int r = list(u, "Plugins", it, n + 2, &sel, NULL, plug_about, &c, 0);
        if (r == -2) continue;
        if (r < 0 || r == n + 1) return;
        if (r == n) { screen_plugin_install(u); continue; }
        item_t a[] = { { p[r].on ? "Turn off" : "Turn on" }, { "Remove" }, { "Back" } };
        int as = 0, k = list(u, it[r].label, a, 3, &as, NULL, NULL, NULL, 0);
        char msg[256], q[96];
        if (k == 0) {
            plugin_enable(p[r].name, !p[r].on, msg, sizeof msg);
            say(u, "Plugins", msg);
        } else if (k == 1) {
            snprintf(q, sizeof q, "Remove the plugin %s?", p[r].name);
            if (!confirm(u, "Plugins", q)) continue;
            plugin_remove(p[r].name, msg, sizeof msg);
            say(u, "Plugins", msg);
        }
    }
}

static void screen_tools(ui_t *u)
{
    int sel = 0;
    for (;;) {
        item_t it[] = {
            { "Full system backup -> USB" },
            { "Logs + system info -> USB" },
            { "Restore from USB backup" },
            { "Back USB port" },
            { "Reset scope UI settings" },
            { "Display colors" },
            { "Features" },
            { "Plugins" },
            { "Boot report" },
            { "Reboot" },
            { "Back" },
        };
        int usb = usb_ok();
        snprintf(it[0].value, sizeof it[0].value, usb ? "" : "no USB");
        snprintf(it[1].value, sizeof it[1].value, usb ? "" : "no USB");
        snprintf(it[2].value, sizeof it[2].value, usb ? "" : "no USB");
        it[0].vcolor = it[1].vcolor = it[2].vcolor = C_ERR;
        {
            const char *net = usbport_net_mode();
            snprintf(it[3].value, sizeof it[3].value, "%s", usbport_console_enabled() ? "console" :
                     !strcmp(net, "ecm") ? "net ECM" : !strcmp(net, "rndis") ? "net RNDIS" : "USBTMC");
            it[3].vcolor = C_CYAN;
        }
        {
            conf_t cc = {0}; int custom = 0;
            conf_load(&cc, COLORS_CONF);
            for (int s = 0; s < N_COLOR_SLOTS; s++) { uint32_t v; custom += colors_get(&cc, s, &v); }
            snprintf(it[5].value, sizeof it[5].value, custom ? "custom" : "stock");
            it[5].vcolor = custom ? C_CYAN : C_DIM;
        }

        {
            int on = 0;
            for (int i = 0; i < g_nfeatures; i++) on += feature_on(g_features[i].name);
            snprintf(it[6].value, sizeof it[6].value, on ? "%d on" : "off", on);
            it[6].vcolor = on ? C_CYAN : C_DIM;
        }

        if (feature_on("PLUGINS")) {
            plugin_info_t p[PLUG_SHOWN];
            int n = plugin_infos(p, PLUG_SHOWN), on = 0;
            for (int i = 0; i < n; i++) on += p[i].on;
            snprintf(it[7].value, sizeof it[7].value, "%d of %d on", on, n);
            it[7].vcolor = C_CYAN;
        } else {
            snprintf(it[7].value, sizeof it[7].value, "feature off");
            it[7].vcolor = C_DIM;
        }

        int r = list(u, "Tools", it, 11, &sel, NULL, NULL, NULL, 0);
        if (r < 0 || r == 10) return;
        switch (r) {
        case 0: case 1:
            if (!usb) { confirm(u, "Tools", "Insert a USB drive first."); break; }
            if (r == 0 && !confirm(u, "Backup", "Full backup needs ~250MB on the\nUSB drive and takes several\nminutes. Continue?")) break;
            run_cmd(u, r ? "Logs -> USB" : "Full backup -> USB",
                    r ? "sh " SHARE_DIR "/backup.sh logs 2>&1" : "sh " SHARE_DIR "/backup.sh full 2>&1");
            break;
        case 2:
            /* restore.sh plan changes nothing; when dsomod_restore.txt on the
             * stick lists items that can be restored, ask, then apply */
            if (!usb) { confirm(u, "Tools", "Insert a USB drive first."); break; }
            unlink(RESTORE_READY);
            run_cmd(u, "Restore: plan", "sh " SHARE_DIR "/restore.sh plan 2>&1; r=$?; [ $r = 10 ] && r=0; exit $r");
            {
                char want[128], q[256];
                if (read_file(RESTORE_READY, want, sizeof want) <= 0) break;
                want[strcspn(want, "\r\n")] = 0;
                snprintf(q, sizeof q, "Restore now:\n%.60s\nThe present state is saved\nto the USB drive first.", want);
                if (confirm(u, "Restore", q))
                    { run_cmd(u, "Restore", "sh " SHARE_DIR "/restore.sh apply 2>&1"); g_need_reboot = 1; }
            }
            break;
        case 3:
            screen_usbport(u);
            break;
        case 4:
            if (confirm(u, "Reset", "Delete saved scope settings\n(/data/setup/last.pho, aslf)?"))
                run_cmd(u, "Reset UI settings", "rm -rfv /data/setup/last.pho /dso/etc/aslf/* 2>&1; sync");
            break;
        case 5:
            screen_colors(u);
            break;
        case 6:
            screen_features(u);
            break;
        case 7:
            screen_plugins(u);
            break;
        case 8:                                   /* report.c: which hooks are on, and why not */
            run_cmd(u, "Boot report", "/usr/bin/dsomod report 2>&1");
            break;
        case 9:
            if (confirm(u, "Reboot", "Reboot the oscilloscope now?")) { sync(); system("reboot"); }
            break;
        }
    }
}

/* ========================================================== NETWORK screen */
#define NET_TOOL   "/usr/sbin/dsomod-net"
#define NET_STATUS "/tmp/dsomod-net/status"
#define NET_CONF   CONF_DIR "/network.conf"

/* ask dsomod-net for a fresh status file (it only rewrites it on demand) */
static void net_poke(void)
{
    int fd = open("/tmp/dsomod-net/want_status", O_WRONLY | O_CREAT, 0644);
    if (fd >= 0) close(fd);
    fd = open("/tmp/dsomod-net/tick", O_RDWR | O_NONBLOCK);   /* never blocks */
    if (fd >= 0) { if (write(fd, "x\n", 2) < 0) {} close(fd); }
}

static void net_panel(ui_t *u, void *vctx)
{
    (void)vctx;
    net_poke();
    conf_t st = {0}, nc = {0};
    int have_status = conf_load(&st, NET_STATUS) == 0;
    int have_conf = conf_load(&nc, NET_CONF) == 0;
    fb_t *f = &u->fb;
    int x = f->w / 2 + 20, y = body_y(u), w = f->w - x - 12, lh = FONT_H + 6;
    card(u, x - 12, y - 10, w + 12, 15 * lh + 20);
    T(u, x, y, "Status", C_TITLE, 1); y += FONT_H + 10;
    if (!file_exists(NET_TOOL)) {
        T(u, x, y, "70-network mod not installed", C_WARN, 1);
        return;
    }
    const char *s = have_status ? conf_get(&st, "STATE", "?") : "stopped";
    uint32_t sc = !strcmp(s, "connected") || !strcmp(s, "ap") || !strcmp(s, "wired") ? C_OK :
                  !strcmp(s, "connecting") || !strcmp(s, "waiting-device") ? C_WARN : C_DIM;
    #define NROW(k, c, ...) do { T(u, x, y, k, C_DIM, 1); Tf(u, x + 72, y, c, 1, __VA_ARGS__); y += lh; } while (0)
    NROW("State", sc, "%s", s);
    if (!strcmp(s, "no-kernel")) {
        T(u, x, y, "This kernel has no TCP/IP.", C_WARN, 1); y += lh;
        T(u, x, y, "Install the dsomod network", C_WARN, 1); y += lh;
        T(u, x, y, "kernel package first.", C_WARN, 1); y += lh;
    }
    if (!have_conf) {
        T(u, x, y, "No settings yet: put", C_TEXT, 1); y += lh;
        T(u, x, y, "dsomod_wifi.txt on a USB stick", C_CYAN, 1); y += lh;
        T(u, x, y, "and plug it into the front port.", C_TEXT, 1); y += lh;
        return;
    }
    const char *mode = conf_get(&nc, "MODE", "client");
    NROW("Mode", C_TEXT, "%s", !strcmp(mode, "ap") ? "access point" : "WiFi client");
    NROW("SSID", C_TEXT, "%.30s", conf_get(&nc, "SSID", "-"));
    if (have_status) {
        const char *ifc = conf_get(&st, "IFACE", "");
        NROW("Device", C_TEXT, "%s", ifc[0] ? ifc : "no dongle");
        NROW("IP", C_TEXT, "%s", conf_get(&st, "IP", "")[0] ? conf_get(&st, "IP", "") : "-");
        if (!strcmp(mode, "ap")) NROW("Clients", C_TEXT, "%s", conf_get(&st, "CLIENTS", "0"));
        else NROW("Signal", C_TEXT, "%s", conf_get(&st, "SIGNAL", "")[0] ? conf_get(&st, "SIGNAL", "") : "-");
        const char *eth = conf_get(&st, "ETH", "");
        if (eth[0]) NROW("Wired", C_TEXT, "%.30s", eth);
        const char *un = conf_get(&st, "USBNET", "");      /* "usb0 192.168.7.1" */
        if (un[0]) NROW("USB net", C_TEXT, "%.30s (back port)", un);
        else if ((un = conf_get(&st, "USBNET_OFF", ""))[0]) NROW("USB net", C_WARN, "off: %.30s", un);
        NROW("SSH", C_TEXT, "%s", conf_get(&st, "SSH", "off"));
        /* web page: address of WiFi, else of the first wired interface */
        if (!strcmp(conf_get(&st, "WEB", "off"), "on")) {
            char ip[40] = "";
            const char *a = conf_get(&st, "IP", "");
            if (!a[0] && (a = strchr(eth, ' '))) a++;
            if ((!a || !a[0]) && (a = strchr(conf_get(&st, "USBNET", ""), ' '))) a++;
            snprintf(ip, sizeof ip, "%s", a ? a : "");
            ip[strcspn(ip, "/ ")] = 0;
            const char *port = conf_get(&st, "WEB_PORT", "80");
            NROW("Web", C_CYAN, "http://%s%s%s/", ip[0] ? ip : "?", strcmp(port, "80") ? ":" : "",
                 strcmp(port, "80") ? port : "");
            char pw[40];
            web_password_get(pw, sizeof pw);
            if (!strcmp(pw, WEB_DEFAULT_PASSWORD))
                NROW("Login", C_ERR, "%s / %s: the web page asks for a new one", WEB_USER, pw);
            else NROW("Login", C_TEXT, "%s / %.24s", WEB_USER, pw);
            const char *sp = conf_get(&st, "SCPI_PORT", "0");
            if (strcmp(sp, "0")) NROW("SCPI", C_TEXT, "%s:%s (TCP)", ip[0] ? ip : "?", sp);
            if (!strcmp(conf_get(&st, "HTTPS", "off"), "on")) {
                const char *hp = conf_get(&st, "HTTPS_PORT", "443");
                NROW("HTTPS", C_CYAN, "https://%s%s%s/", ip[0] ? ip : "?", strcmp(hp, "443") ? ":" : "",
                     strcmp(hp, "443") ? hp : "");
                /* the first 11 of 32 bytes: compare with the browser's
                 * certificate view; the whole one is in the log */
                const char *fp = conf_get(&st, "HTTPS_SHA256", "");
                NROW("SHA-256", C_TEXT, "%.32s%s", fp[0] ? fp : "(not known yet)", strlen(fp) > 32 ? "..." : "");
            }
        } else NROW("Web", C_TEXT, "off");
    }
    const char *imp = have_status ? conf_get(&st, "IMPORT", "") : "";
    if (imp[0]) { y += 6; Tf(u, x, y, strncmp(imp, "OK", 2) ? C_ERR : C_DIM, 1, "%.44s", imp); }
}

static void screen_network(ui_t *u)
{
    int sel = 0;
    for (;;) {
        item_t it[] = {
            { "Network" },
            { "Web server" },
            { "Reconnect" },
            { "Import dsomod_wifi.txt" },
            { "Show log" },
            { "Back" },
        };
        conf_t nc = {0};
        int inst = file_exists(NET_TOOL), have = conf_load(&nc, NET_CONF) == 0;
        int en = have && conf_int(&nc, "ENABLED", 1);
        snprintf(it[0].value, sizeof it[0].value, !inst ? "-" : !have ? "not set up" : en ? "ON" : "OFF");
        it[0].vcolor = en ? C_OK : C_DIM;
        int web = have && conf_int(&nc, "WEB", 1);
        snprintf(it[1].value, sizeof it[1].value, !inst || !have ? "-" : web ? "ON" : "OFF");
        it[1].vcolor = web ? C_OK : C_DIM;
        int usb = usb_ok();
        if (!usb) { snprintf(it[3].value, sizeof it[3].value, "no USB"); it[3].vcolor = C_ERR; }

        int r = list(u, "Network", it, 6, &sel, NULL, net_panel, NULL, u->fb.w / 2);
        if (r == -2) continue;
        if (r < 0 || r == 5) return;
        if (!inst) { confirm(u, "Network", "Install the 70-network mod first."); continue; }
        switch (r) {
        case 0:
            if (!have) { confirm(u, "Network", "No settings yet. Put dsomod_wifi.txt\non a USB stick and use Import."); break; }
            system(en ? NET_TOOL " disable >/dev/null 2>&1" : NET_TOOL " enable >/dev/null 2>&1");
            break;
        case 1:                                       /* the page and SCPI over the network; SSH stays */
            if (!have) { confirm(u, "Network", "No settings yet. Put dsomod_wifi.txt\non a USB stick and use Import."); break; }
            system(web ? NET_TOOL " web 0 >/dev/null 2>&1" : NET_TOOL " web 1 >/dev/null 2>&1");
            break;
        case 2:
            system(NET_TOOL " reconnect >/dev/null 2>&1");
            break;
        case 3:
            if (!usb) { confirm(u, "Network", "Insert a USB drive with\ndsomod_wifi.txt first."); break; }
            run_cmd(u, "Import network settings", NET_TOOL " import 2>&1");
            break;
        case 4:
            run_cmd(u, "Network log", "tail -n 40 /tmp/dsomod-net/log 2>&1");
            break;
        }
    }
}

/* ===================================================== DISPLAY COLORS screen */
/* sin(deg) * 1000 (Bhaskara I), no libm */
static int isin(int deg)
{
    deg %= 360; if (deg < 0) deg += 360;
    int sg = 1; if (deg >= 180) { deg -= 180; sg = -1; }
    int t = deg * (180 - deg);
    return sg * 4000 * t / (40500 - t);
}

typedef struct { conf_t c; int dirty; } col_ctx_t;

static uint32_t col_of(col_ctx_t *x, int slot) { uint32_t v; colors_get(&x->c, slot, &v); return v; }

static void col_panel(ui_t *u, void *vctx)
{
    col_ctx_t *x = vctx;
    fb_t *f = &u->fb;
    int x0 = f->w / 2 + 20, y0 = body_y(u), pw = f->w - x0 - 12, ph = pw * 5 / 8;
    if (ph > f->h - y0 - 90) ph = f->h - y0 - 90;
    uint32_t c1 = col_of(x, 0), c2 = col_of(x, 1), cm = col_of(x, 2), cg = col_of(x, 3), cb = col_of(x, 4);
    card(u, x0 - 8, y0 - 8, pw + 16, ph + 16);
    fb_fill(f, x0, y0, pw, ph, cb);
    for (int i = 1; i < 8; i++)                       /* dotted graticule, 8 x 6 */
        for (int y = y0; y < y0 + ph; y += 3) fb_fill(f, x0 + pw * i / 8, y, 1, 1, cg);
    for (int i = 1; i < 6; i++)
        for (int xx = x0; xx < x0 + pw; xx += 3) fb_fill(f, xx, y0 + ph * i / 6, 1, 1, cg);
    int py1 = -1, py2 = -1, pym = -1;
    for (int i = 0; i < pw; i++) {
        int deg = i * 360 * 3 / pw;
        int y1 = y0 + ph * 2 / 9 - isin(deg) * ph / 9 / 1000;
        int y2 = y0 + ph * 13 / 18 + ((deg % 360) < 180 ? -ph / 12 : ph / 12);
        int ym = y0 + ph / 2 - isin(deg * 2) * ph / 14 / 1000;
        #define VSEG(prev, y, col) do { int a = prev < 0 ? y : prev, b = y; if (a > b) { int t = a; a = b; b = t; } \
                                        fb_fill(f, x0 + i, a, 1, b - a + 2, col); prev = y; } while (0)
        VSEG(py1, y1, c1); VSEG(py2, y2, c2); VSEG(pym, ym, cm);
    }
    int ly = y0 + ph + 10, lw = (pw - 16) / 3;            /* label boxes like phoenix's */
    const char *lab[3] = { "1 DC", "2 DC", "Math" };
    uint32_t lc[3] = { c1, c2, cm };
    for (int i = 0; i < 3; i++) {
        fb_rrect(f, x0 + i * (lw + 8), ly, lw, FONT_H + 8, radius(8), lc[i], lc[i], 256);
        T(u, x0 + i * (lw + 8) + 8, ly + 4, lab[i], 0x000000, 1);
    }
    T(u, x0, ly + FONT_H + 16, x->dirty ? "not saved yet" : "shown after leaving the menu",
            x->dirty ? C_WARN : C_DIM, 1);
}

static void screen_colors(ui_t *u)
{
    static col_ctx_t x;
    memset(&x, 0, sizeof x);
    conf_load(&x.c, COLORS_CONF);
    int sel = 0, adj;
    for (;;) {
        item_t it[8] = {{0}};
        for (int s = 0; s < N_COLOR_SLOTS; s++) {
            uint32_t v; char b[16];
            int set = colors_get(&x.c, s, &v);
            it[s].label = COLOR_SLOTS[s].label;
            it[s].adjustable = 1;
            snprintf(it[s].value, sizeof it[s].value, "%s", colors_name(s, v, set, b, sizeof b));
            it[s].vcolor = !set ? C_DIM : strcmp(COLOR_SLOTS[s].key, "BG") ? v : C_TEXT;
        }
        it[5].label = "Save";
        it[6].label = "All to stock";
        it[7].label = "Back";
        int r = list(u, "Display colors", it, 8, &sel, &adj, col_panel, &x, u->fb.w / 2);
        if (r == -2) continue;
        if (r >= 0 && r < N_COLOR_SLOTS && adj) {
            const color_slot_t *cs = &COLOR_SLOTS[r];
            uint32_t v; int set = colors_get(&x.c, r, &v), idx = -1;
            if (set) for (int i = 0; i < cs->n; i++) if (cs->choices[i].rgb == v) idx = i;
            idx += adj;                               /* -1 = stock */
            if (idx < -1) idx = cs->n - 1;
            if (idx >= cs->n) idx = -1;
            char b[8] = "";
            if (idx >= 0) snprintf(b, sizeof b, "%06x", cs->choices[idx].rgb);
            conf_set(&x.c, cs->key, b);
            x.dirty = 1;
            continue;
        }
        if (r >= 0 && r < N_COLOR_SLOTS) continue;
        if (r == 6) {
            for (int s = 0; s < N_COLOR_SLOTS; s++) conf_set(&x.c, COLOR_SLOTS[s].key, "");
            x.dirty = 1;
            continue;
        }
        if (r == 5) {
            log_begin(u, "Display colors: save");
            int e = colors_save(&x.c);
            log_add(e ? "cannot write " COLORS_CONF : "saved " COLORS_CONF);
            if (!e) log_add("the scope shows them after you leave the menu");
            log_end(u, !e);
            if (!e) x.dirty = 0;
            continue;
        }
        /* Back */
        if (x.dirty && !confirm(u, "Display colors", "Leave without saving?")) continue;
        return;
    }
}

/* ======================================================= SYSTEM INFO screen */
static void screen_info(ui_t *u)
{
    for (;;) {
        char model[32], serial[32], pcb[48], ver[64] = "", buf[4096];
        sysinf_get("Model", model, sizeof model);
        sysinf_get("Serial", serial, sizeof serial);
        sysinf_get("Pcb", pcb, sizeof pcb);
        read_file(CONF_DIR "/version", ver, sizeof ver); ver[strcspn(ver, "\n")] = 0;
        struct utsname un; uname(&un);
        struct sysinfo si; sysinfo(&si);
        pll_t c = {0}, d = {0}; oc_read(&c, &d);

        frame(u, "System info", HINT(u, "BACK: return", "MENU: return"));
        int y = body_y(u), lh = FONT_H + 6, x = 20;
        #define ROW(k, ...) do { T(u, x, y, k, C_DIM, 1); Tf(u, x + 150, y, C_TEXT, 1, __VA_ARGS__); y += lh; } while (0)
        ROW("Model",    "%s", model[0] ? model : "?");
        ROW("Serial",   "%s", serial[0] ? serial : "?");
        ROW("PCB",      "%s", pcb[0] ? pcb : "?");
        ROW("Firmware", "%s", ver[0] ? ver : "(dsomod not installed)");
        ROW("Kernel",   "%s %s", un.release, un.machine);
        ROW("Uptime",   "%ldh %02ldm %02lds", si.uptime / 3600, si.uptime / 60 % 60, si.uptime % 60);
        ROW("Memory",   "%lu KB free / %lu KB", si.freeram * si.mem_unit / 1024, si.totalram * si.mem_unit / 1024);
        ROW("CPU",      "%d MHz (PLL N=%d)%s", pll_mhz(&c), c.n, oc_hw_ok() ? "" : " simulated");
        ROW("DDR",      "%d MHz (PLL N=%d)", pll_mhz(&d), d.n);
        ROW("USB drive","%s", usb_ok() ? "mounted at " USB_ROOT : "not present");
        if (read_file("/proc/cpuinfo", buf, sizeof buf) > 0) {
            char *m = strstr(buf, "model name"); if (!m) m = strstr(buf, "Processor");
            if (m) { m = strchr(m, ':'); if (m) { m += 2; m[strcspn(m, "\n")] = 0; ROW("Core", "%s", m); } }
        }
        fb_flush(&u->fb);
        int k = input_wait(&u->in, 1000, NULL);
        if (k == K_BACK || k == K_OK) return;
    }
}

/* ================================================================ main menu */
static volatile sig_atomic_t g_quit;
static void on_sig(int s) { (void)s; g_quit = 1; }

int cmd_menu(int argc, char **argv)
{
    int no_stop = 0;
    for (int i = 1; i < argc; i++) if (!strcmp(argv[i], "--no-stop")) no_stop = 1;
    static ui_t u;
    conf_load(&u.cf, MAIN_CONF);
    if (!no_stop) phoenix_stop();
    if (fb_open(&u.fb, getenv("DSOMOD_FB") ? getenv("DSOMOD_FB") : "/dev/fb0")) {
        perror("fb0"); if (!no_stop) phoenix_start(); return 1;
    }
    if (input_open(&u.in, &u.cf)) {
        fprintf(stderr, "no input devices\n"); fb_close(&u.fb); if (!no_stop) phoenix_start(); return 1;
    }
    input_grab(&u.in, 1);
    input_mouse(&u.in);
    signal(SIGINT, on_sig); signal(SIGTERM, on_sig);
    frame(&u, "dsomod", NULL);
    T(&u, 20, body_y(&u), "release the key...", C_DIM, S(&u));
    fb_flush(&u.fb);
    input_settle(&u.in, 15000);
    klog("menu opened");

    int sel = 0;
    /* EXIT_ACTION: auto (also anything else), reboot, restart (never a reboot) */
    const char *exit_action = conf_get(&u.cf, "EXIT_ACTION", "auto");
    int always = !strcmp(exit_action, "reboot"), never = !strcmp(exit_action, "restart");
    while (!g_quit) {
        int boot = always || (g_need_reboot && !never);
        item_t it[] = {
            { "Tools" }, { "Network" }, { "Terminal" }, { "System info" }, { "Overclock" }, { "Exit" },
        };
        snprintf(it[2].value, sizeof it[2].value, term_keyboard() ? "" : "needs a USB keyboard");
        snprintf(it[5].value, sizeof it[5].value, no_stop ? "" : boot ? "reboot" : "to the scope");
        it[2].vcolor = it[5].vcolor = C_DIM;
        int r = list(&u, "dsomod", it, 6, &sel, NULL, NULL, NULL, 0);
        if (r == 0) screen_tools(&u);
        else if (r == 1) screen_network(&u);
        else if (r == 2) {                       /* a shell; it reads the keyboards itself */
            input_close(&u.in);
            term_screen(&u);
            input_open(&u.in, &u.cf);
            input_grab(&u.in, 1);
            input_mouse(&u.in);
            input_settle(&u.in, 3000);
        }
        else if (r == 3) screen_info(&u);
        else if (r == 4) screen_overclock(&u);   /* not the first row: the one risky entry */
        else if (r == 5 || r == -1) break;
    }
    int boot = always || (g_need_reboot && !never);
    splash_draw(&u.fb, no_stop ? "" : !boot ? "Starting the oscilloscope\xe2\x80\xa6" : "Restarting\xe2\x80\xa6");
    fb_flush(&u.fb);
    input_close(&u.in);
    fb_close(&u.fb);
    klog("menu closed");
    if (!no_stop) {
        if (!boot) phoenix_start();
        else { sync(); system("reboot"); }
    }
    return 0;
}

/* ======================================================= keytest / watcher */
int cmd_keytest(int argc, char **argv)
{
    int secs = 30, stop = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--stop")) stop = 1;
        else secs = atoi(argv[i]);
    }
    if (stop) phoenix_stop();
    conf_t cf = {0}; input_t in;
    if (input_open(&in, &cf)) { fprintf(stderr, "no /dev/input/event*\n"); return 1; }
    /* phoenix (libanolis) takes the keypad with EVIOCGRAB after its first key
     * event; from then on nobody else sees key events */
    for (int i = 0; i < in.n; i++) {
        if (ioctl(in.fds[i], EVIOCGRAB, 1) == 0) ioctl(in.fds[i], EVIOCGRAB, 0);
        else if (errno == EBUSY)
            printf("WARNING: another program (phoenix) holds %s input device %d - "
                   "no events will show; run 'dsomod keytest --stop'\n",
                   in.panel[i] ? "the front panel" : "an", i);
    }
    printf("Press keys / turn knobs on the scope (%ds)... (codes for %s)\n", secs, MAIN_CONF);
    fflush(stdout);
    time_t end = time(NULL) + secs;
    while (time(NULL) < end) {
        int t, c, v;
        if (input_raw(&in, 500, &t, &c, &v))
            printf("%s code=%d (0x%x) value=%d%s\n", t == EV_KEY ? "KEY" : "REL", c, c, v,
                   !in.last_panel ? "" :
                   input_is_knob(&in, c) ? "  [front panel knob: PANEL_*]" : "  [front panel: PANEL_*]"),
            fflush(stdout);
    }
    input_close(&in);
    if (stop) phoenix_start();
    return 0;
}

static long now_ms(void)
{
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000L + ts.tv_nsec / 1000000;
}

/* number of /dev/input/event* nodes: the front panel driver is loaded by
 * phoenix's start script long after S97dsomod, USB keyboards come and go */
static int count_event_devs(void)
{
    DIR *d = opendir("/dev/input");
    if (!d) return 0;
    int n = 0; struct dirent *e;
    while ((e = readdir(d))) if (!strncmp(e->d_name, "event", 5)) n++;
    closedir(d);
    return n;
}

int cmd_watch(int argc, char **argv)
{
    (void)argc; (void)argv;
    conf_t cf = {0};
    conf_load(&cf, MAIN_CONF);
    int hot = conf_int(&cf, "HOTKEY", 0);
    long hold = conf_int(&cf, "HOTKEY_HOLD_MS", 3000);
    int usb_trig = conf_int(&cf, "USB_TRIGGER", 1);
    char self[256] = "/usr/bin/dsomod";
    ssize_t n = readlink("/proc/self/exe", self, sizeof self - 1); if (n > 0) self[n] = 0;
    klog("watcher started (hotkey=%d hold=%ldms usb_trigger=%d)", hot, hold, usb_trig);
    oom_adj(OOM_WATCHER);               /* the last to go when memory runs out */
    wd_init(&cf);                       /* phoenix watchdog (watchdog.c) */
    long last_wd = 0;
    int see = 0;                        /* the keys are looked at although there is no hotkey */

    for (;;) {
        saver_watch(1);                 /* (after a screen of ours the time starts again) */
        input_t in; int ndev = count_event_devs();
        int have_in = !input_open(&in, &cf), opened = in.n;
        long down = 0, last_usb = 0, last_scan = now_ms();
        int launch = 0;
        while (!launch) {
            int t, c, v;
            if ((hot | see) && now_ms() - last_scan > 2000) {
                last_scan = now_ms();
                int nd = count_event_devs();
                if (nd != ndev || in.n != opened) {     /* devices appeared / went away (or one for another: input_raw()) */
                    if (have_in) input_close(&in);
                    have_in = !input_open(&in, &cf);
                    opened = in.n;
                    ndev = nd; down = 0;
                    klog("watcher: %d input device(s)", have_in ? in.n : 0);
                }
            }
            int pressed = 0;
            if (have_in && (hot | see) && input_raw(&in, 250, &t, &c, &v)) {
                pressed = 1;
                if (hot && t == EV_KEY && c == hot) down = v ? (down ? down : now_ms()) : 0;
            } else if (!have_in || !(hot | see)) usleep(250000);
            see = saver_watch(pressed);         /* the screen saver's idle time (saver.c) */
            long now = now_ms();
            if (now - last_wd >= 2000) {
                last_wd = now;
                wd_poll();
                static int usb_was = -1, ph_was = -1;   /* plugins' usb-in, usb-out, phoenix-start */
                int um = usb_mounted(), ph = phoenix_pid();
                if (usb_was >= 0 && um != usb_was) plugin_event(um ? "usb-in" : "usb-out", USB_ROOT);
                if (ph_was >= 0 && ph && ph != ph_was) plugin_event("phoenix-start", NULL);
                usb_was = um;
                ph_was = ph;
            }
            if (down && now - down >= hold) { launch = 1; klog("hotkey held"); }
            if (file_exists(MENU_REQUEST)) {  /* phoenix's System > dsomod (native.c) */
                unlink(MENU_REQUEST);
                launch = 1; klog("menu asked for from phoenix");
            }
            if (file_exists(LA_REQUEST)) {    /* phoenix's Decode > Logic Analyzer */
                unlink(LA_REQUEST);
                launch = 2; klog("logic analyzer asked for from phoenix");
            }
            if (file_exists(CAM_REQUEST)) {   /* phoenix's Utility > Apps > Camera */
                unlink(CAM_REQUEST);
                launch = 4; klog("camera asked for from phoenix");
            }
            if (file_exists(BOOT_REQUEST)) {  /* phoenix's Utility > System > Boot Menu */
                unlink(BOOT_REQUEST);
                launch = 5; klog("boot menu asked for from phoenix");
            }
            if (file_exists(TERM_REQUEST)) {  /* Ctrl+Alt+T on a USB keyboard (usbkeys.c) */
                launch = 3; klog("terminal asked for from the keyboard");
            }
            if (usb_trig && now - last_usb > 2000) {
                last_usb = now;
                if (file_exists(USB_ROOT "/dsomod_menu")) {
                    /* rename so a drive left plugged in doesn't reopen it every boot */
                    rename(USB_ROOT "/dsomod_menu", USB_ROOT "/dsomod_menu.used");
                    sync();
                    launch = 1; klog("USB trigger file found");
                }
            }
        }
        if (have_in) input_close(&in);
        pid_t p = fork();
        if (p == 0) {
            oom_adj(0);                 /* the menu and the screen as any program */
            if (launch == 2) execl(self, "dsomod", "la", "screen", (char *)NULL);
            else if (launch == 4) execl(self, "dsomod", "cam", "screen", (char *)NULL);
            else if (launch == 5) execl(self, "dsomod", "bootkey", "menu", (char *)NULL);
            else if (launch == 3) execl(self, "dsomod", "term", (char *)NULL);
            else execl(self, "dsomod", "menu", (char *)NULL);
            _exit(127);
        }
        if (p > 0) waitpid(p, NULL, 0);
        unlink(TERM_REQUEST);           /* also one pressed while that screen was open */
    }
    return 0;
}

/* ============================================ showlog: stdin -> screen log
 * Used by the UPK installers so the user sees progress after phoenix is
 * stopped.  Never fails: without a framebuffer it just copies stdin. */
int cmd_showlog(int argc, char **argv)
{
    static ui_t u;
    const char *title = argc > 1 ? argv[1] : "dsomod";
    char line[256];
    int have_fb = !fb_open(&u.fb, getenv("DSOMOD_FB") ? getenv("DSOMOD_FB") : "/dev/fb0");
    if (have_fb) log_begin(&u, title);
    while (fgets(line, sizeof line, stdin)) {
        fputs(line, stdout); fflush(stdout);
        line[strcspn(line, "\r\n")] = 0;
        if (have_fb) log_add(line);
    }
    if (have_fb) {
        int ok = !(argc > 2 && !strcmp(argv[2], "--failed"));
        log_draw(&u, title, ok ? "DONE" : "FAILED", ok ? C_OK : C_ERR);
        g_ui = NULL;
        fb_close(&u.fb);
    }
    return 0;
}
