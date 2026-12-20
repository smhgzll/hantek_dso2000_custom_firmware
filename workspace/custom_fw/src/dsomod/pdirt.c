/* pdirt.c - nograb.so: only the places that changed are painted, not the
 * whole window (docs/PERFORMANCE.md).
 *
 * What libanolis does: a widget that changes puts its rectangle into the
 * window's dirty list. anolis_window_flush_dirty (0x317c0) then paints
 * every widget of the window into the window's picture, 800 x 480 pixels,
 * and copies one rectangle around all dirty ones to the screen. It hands
 * the dirty list to the canvas as its clip region first, but replaces it
 * with the whole window in the next call. phoenix marks the state badge
 * (68 x 23) and the clock (165 x 38) four times a second, changed or not:
 * 8 000 pixels, for which 384 000 were painted each time.
 *
 * Here, for the scope's screen (phoenix's main window, where that happens):
 *  - anolis_widget_paint is called once for each dirty rectangle, with the
 *    canvas clipped to it. anolis_widget_is_visible, which the paint asks
 *    for each widget, says no to those that are not near the rectangle (and
 *    have no child there), so nothing of them is drawn;
 *  - pictures are cut to the clip: libanolis draws them whole if any part
 *    of them is inside;
 *  - so are texts: libanolis leaves out a letter that reaches over the edge
 *    of the clip, and at the right and the lower edge all that follow it;
 *  - each rectangle is taken WIDER wider on both sides: some of phoenix's
 *    texts are wider than their widget ("500.00KSa/s" by 1 on each side);
 *  - anolis_window_update copies the same rectangles, not the one around
 *    all. A rectangle another thread has added meanwhile is painted too.
 * With many or large rectangles, other windows, or a window that is drawn
 * on afterwards (a "doodler"), everything is as libanolis does it.
 *
 * The code around (flush_dirty, widget_paint, window_update, the clip
 * region's setter) is compared first (FNV-1a).
 *
 * touch /tmp/dsomod-paint-check: after each such paint the whole window is
 * painted as well and the two pictures are compared;
 * /tmp/dsomod-paint-check.log gets a line for each paint (tests only).
 */
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>

#define HIDDEN __attribute__((visibility("hidden")))
void *phook_real_fn(const char *lib, const char *name) HIDDEN;
void phook_report(const char *name, const char *state, const char *detail) HIDDEN;

#define WIN_W   800
#define WIN_H   480
#define MAXR    8                       /* libanolis flushes at 8 rectangles */
#define MAXAREA (WIN_W * WIN_H / 2)     /* more than that: the whole window at once */
#define PAINT_N 1736u                   /* widget_paint and flush_dirty behind it */
#define PAINT_H 0xebcecdb5u
#define UPDATE_H 0x714023bbu
#define CLIP_H  0x4c858804u
#define WIDER   4                       /* a text reaches this far over its widget, left and right */
#define NEAR    14                      /* a card, its line and its shadow reach this far over a widget */

/* widget: + 0x14 next, + 0x1c child, + 0x3c its data: + 0xac dirty ones,
 * + 0xb0 their list { x, y, w, h, next }; canvas: + 0 w, + 4 h, + 8 pixels,
 * + 44 clip list, the same */
typedef struct node { int x, y, w, h; struct node *next; } node_t;
typedef void (*paint_t)(void *);
typedef int (*update_t)(void *, void *);

static struct {
    void *win, *cv;                     /* painted, not yet copied */
    int n;
    node_t r[MAXR];
} D;
static struct { void *volatile win; uintptr_t sp; const node_t *clip; } P;   /* being painted now */

static int (*g_setclip)(void *, const void *);
static void (*g_rect)(void *, int *);
static void *(*g_canvas)(void *);
static void *(*g_priv)(void *);
static int (*g_visible)(void *);
static int g_state;                     /* 0 not looked yet, 1 on, -1 off */

static void *at(const void *p, int off) { return *(void *const *)((const char *)p + off); }

static inline uint32_t fnv(const void *p, uint32_t n)
{
    uint32_t h = 2166136261u;
    for (uint32_t i = 0; i < n; i++) h = (h ^ ((const uint8_t *)p)[i]) * 16777619u;
    return h;
}

#ifndef PDIRT_KNOWN                     /* (tests/gfx/pdirt_test.c brings its own libanolis) */
#define PDIRT_KNOWN(paint, upd) \
    (fnv((const void *)(paint), PAINT_N) == PAINT_H && fnv(upd, 404) == UPDATE_H && fnv((const void *)g_setclip, 256) == CLIP_H)
#endif

static void look(paint_t paint)
{
    void *upd = phook_real_fn("libanolis", "anolis_window_update");
    g_setclip = (int (*)(void *, const void *))phook_real_fn("libanolis", "anolis_canvas_set_clip_region");
    g_rect = (void (*)(void *, int *))phook_real_fn("libanolis", "anolis_widget_rect");
    g_canvas = (void *(*)(void *))phook_real_fn("libanolis", "anolis_widget_canvas");
    g_priv = (void *(*)(void *))phook_real_fn("libanolis", "anolis_widget_priv_data");
    if (!g_visible) g_visible = (int (*)(void *))phook_real_fn("libanolis", "anolis_widget_is_visible");
    int ok = upd && g_setclip && g_rect && g_canvas && g_priv && g_visible && PDIRT_KNOWN(paint, upd);
    g_state = ok ? 1 : -1;
    phook_report("repaint", ok ? "on" : "stock",
                 ok ? "only the changed places of the screen are painted" : "libanolis's paint code differs: the whole window each time");
}

static int hits(const node_t *c, const int *r)
{
    return r[0] - NEAR < c->x + c->w && r[0] + r[2] + NEAR > c->x && r[1] - NEAR < c->y + c->h && r[1] + r[3] + NEAR > c->y;
}

/* w or anything in it is near the rectangle */
static int wanted(void *w, const node_t *c, int deep)
{
    int r[4] = { 0, 0, 0, 0 };
    g_rect(w, r);
    if (hits(c, r)) return 1;
    void *k = at(w, 0x1c);
    for (int i = 0; k && i < 256 && deep < 8; i++, k = at(k, 0x14)) if (wanted(k, c, deep + 1)) return 1;
    return 0;
}

int anolis_widget_is_visible(void *w)
{
    if (!g_visible) g_visible = (int (*)(void *))phook_real_fn("libanolis", "anolis_widget_is_visible");
    int v = g_visible ? g_visible(w) : 0;
    if (!v || !P.win || w == P.win) return v;
    uintptr_t sp = (uintptr_t)__builtin_frame_address(0);
    if (sp > P.sp || P.sp - sp > 0x20000) return v;                   /* another thread */
    return wanted(w, P.clip, 0) ? v : 0;
}

static void paint_one(void *win, paint_t real, const node_t *r)
{
    node_t c = *r;
    c.next = NULL;
    g_setclip(D.cv, &c);
    P.clip = &c;
    P.sp = (uintptr_t)__builtin_frame_address(0);
    P.win = win;
    real(win);
    P.win = NULL;
}

/* with room for its text, cut to the window; 0: nothing left */
static int in_window(node_t *a)
{
    if (a->w <= 0 || a->h <= 0) return 0;
    a->x -= WIDER;
    a->w += 2 * WIDER;
    if (a->x < 0) { a->w += a->x; a->x = 0; }
    if (a->y < 0) { a->h += a->y; a->y = 0; }
    if (a->x + a->w > WIN_W) a->w = WIN_W - a->x;
    if (a->y + a->h > WIN_H) a->h = WIN_H - a->y;
    return a->w > 0 && a->h > 0;
}

/* the dirty list into D.r, rectangles that touch made one; 0: too much */
static int collect(const node_t *l)
{
    int n = 0, area = 0;
    for (int i = 0; l; l = l->next, i++) {
        node_t a = *l;
        if (i >= MAXR) return 0;
        if (!in_window(&a)) continue;
        for (int k = 0; k < n; k++) {
            node_t *b = &D.r[k];
            if (a.x > b->x + b->w || b->x > a.x + a.w || a.y > b->y + b->h || b->y > a.y + a.h) continue;
            int x1 = a.x + a.w > b->x + b->w ? a.x + a.w : b->x + b->w, y1 = a.y + a.h > b->y + b->h ? a.y + a.h : b->y + b->h;
            if (b->x < a.x) a.x = b->x;
            if (b->y < a.y) a.y = b->y;
            a.w = x1 - a.x;
            a.h = y1 - a.y;
            D.r[k] = D.r[--n];
            k = -1;                                    /* it may touch others now */
        }
        D.r[n++] = a;
    }
    for (int k = 0; k < n; k++) area += D.r[k].w * D.r[k].h;
    return area <= MAXAREA ? n : 0;
}

static void check(void *win, paint_t real, const node_t *whole)
{
    static int on = -1, lines;
    if (on < 0) on = syscall(SYS_access, "/tmp/dsomod-paint-check", 0) == 0;
    if (!on) return;
    uint32_t *px = at(D.cv, 8), *was = malloc(WIN_W * WIN_H * 4);
    if (!was) return;
    memcpy(was, px, WIN_W * WIN_H * 4);
    g_setclip(D.cv, whole);
    real(win);
    int in = 0, out = 0, at_in = -1, at_out = -1;
    for (int i = 0; i < WIN_W * WIN_H; i++) {
        if (!((was[i] ^ px[i]) & 0xffffff)) continue;
        int x = i % WIN_W, y = i / WIN_W, inside = 0;
        for (int k = 0; k < D.n; k++)
            inside |= x >= D.r[k].x && x < D.r[k].x + D.r[k].w && y >= D.r[k].y && y < D.r[k].y + D.r[k].h;
        if (inside) { in++; if (at_in < 0) at_in = i; } else { out++; if (at_out < 0) at_out = i; }
    }
    if (in) memcpy(px, was, WIN_W * WIN_H * 4);        /* what would be copied without the check */
    free(was);
    char b[400];
    int n = snprintf(b, sizeof b, "in=%d (%d,%d) out=%d (%d,%d):", in, at_in % WIN_W, at_in / WIN_W, out, at_out % WIN_W, at_out / WIN_W);
    for (int k = 0; k < D.n; k++) n += snprintf(b + n, sizeof b - n, " %d,%d %dx%d", D.r[k].x, D.r[k].y, D.r[k].w, D.r[k].h);
    b[n++] = '\n';
    if (lines++ > 5000) return;
    int fd = syscall(SYS_open, "/tmp/dsomod-paint-check.log", O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    if (fd >= 0) { syscall(SYS_write, fd, b, n); syscall(SYS_close, fd); }
}

/* from pui.c's anolis_widget_paint, the outermost call: 1 when painted here.
 * main: phoenix's main window */
HIDDEN int pdirt_paint(void *win, int main, paint_t real)
{
    if (!win || !main) return 0;               /* (a child, when pdirt_update paints) */
    D.win = NULL;
    D.n = 0;
    if (g_state < 0) return 0;
    if (!g_state) look(real);
    if (g_state < 0) return 0;
    const char *wd = at(win, 0x3c);
    if (!wd || *(const int *)(wd + 0xac) <= 0 || !at(wd, 0xb0)) return 0;      /* not from flush_dirty */
    const char *priv = g_priv(win);
    if (!priv || at(priv, 0x38)) return 0;
    D.cv = g_canvas(win);
    if (!D.cv || ((const int *)D.cv)[0] != WIN_W || ((const int *)D.cv)[1] != WIN_H || !at(D.cv, 8)) return 0;
    if (!(D.n = collect(at(wd, 0xb0)))) return 0;
    node_t whole = { 0, 0, WIN_W, WIN_H, NULL };
    for (int i = 0; i < D.n; i++) paint_one(win, real, &D.r[i]);
    check(win, real, &whole);
    g_setclip(D.cv, &whole);
    D.win = win;
    return 1;
}

static int covered(const node_t *a)
{
    for (int k = 0; k < D.n; k++)
        if (a->x >= D.r[k].x && a->y >= D.r[k].y && a->x + a->w <= D.r[k].x + D.r[k].w && a->y + a->h <= D.r[k].y + D.r[k].h) return 1;
    return 0;
}

/* from pui.c's anolis_window_update: 1 when the rectangles painted above
 * are copied here, instead of the one around them; 2 when one of them was
 * the whole window */
HIDDEN int pdirt_update(void *win, update_t real, paint_t paint)
{
    if (!D.win || win != D.win) return 0;
    D.win = NULL;
    const node_t *l = at(at(win, 0x3c), 0xb0);
    node_t whole = { 0, 0, WIN_W, WIN_H, NULL };
    for (int i = 0; l && i < 32; i++, l = l->next) {   /* added while it was painted */
        node_t a = *l;
        if (!in_window(&a) || covered(&a)) continue;
        if (D.n == MAXR) {                             /* no room: all of it */
            g_setclip(D.cv, &whole);
            paint(win);
            real(win, &whole);
            return 2;
        }
        D.r[D.n] = a;
        paint_one(win, paint, &D.r[D.n++]);
        g_setclip(D.cv, &whole);
    }
    int all = 0;
    for (int k = 0; k < D.n; k++) {
        real(win, &D.r[k]);
        all |= D.r[k].x <= 0 && D.r[k].y <= 0 && D.r[k].x + D.r[k].w >= WIN_W && D.r[k].y + D.r[k].h >= WIN_H;
    }
    return all ? 2 : 1;
}

/* for pui.c, which knows phoenix's windows by their clip: 1 and the whole
 * window while a part of the main window is painted */
HIDDEN int pdirt_whole(const void *cv, int *c)
{
    if (!P.win || cv != D.cv) return 0;
    c[0] = c[1] = 0;
    c[2] = WIN_W;
    c[3] = WIN_H;
    return 1;
}

/* before libanolis draws a part of a picture (src: x, y, w, h) at x, y: the
 * part inside the clip; 0: none */
HIDDEN int pdirt_cut(const void *cv, int *src, int *x, int *y)
{
    if (!P.win || cv != D.cv) return 1;
    const node_t *c = P.clip;
    int d;
    if ((d = c->x - *x) > 0) { src[0] += d; src[2] -= d; *x += d; }
    if ((d = c->y - *y) > 0) { src[1] += d; src[3] -= d; *y += d; }
    if ((d = *x + src[2] - (c->x + c->w)) > 0) src[2] -= d;
    if ((d = *y + src[3] - (c->y + c->h)) > 0) src[3] -= d;
    return src[2] > 0 && src[3] > 0;
}

HIDDEN int pdirt_painting(const void *cv) { return P.win && cv == D.cv; }

/* a text of libanolis's own drawing, somewhere inside b (x, y, w, h): 1 when
 * it was drawn here. One that the clip would cut is drawn whole; then what
 * was around the clip is put back (drawn twice, its soft edges would grow) */
HIDDEN int pdirt_text(void *cv, const int *b, void (*draw)(void *), void *arg)
{
    if (!P.win || cv != D.cv) return 0;
    uintptr_t sp = (uintptr_t)__builtin_frame_address(0);
    if (sp > P.sp || P.sp - sp > 0x20000) return 0;                   /* another thread */
    node_t c = *P.clip;
    int x0 = b[0] < 0 ? 0 : b[0], y0 = b[1] < 0 ? 0 : b[1];
    int x1 = b[0] + b[2] > WIN_W ? WIN_W : b[0] + b[2], y1 = b[1] + b[3] > WIN_H ? WIN_H : b[1] + b[3];
    int cx1 = c.x + c.w, cy1 = c.y + c.h;
    if (x1 <= x0 || y1 <= y0 || x1 <= c.x || x0 >= cx1 || y1 <= c.y || y0 >= cy1) return 1;
    if (x0 >= c.x && x1 <= cx1 && y0 >= c.y && y1 <= cy1) return 0;
    uint32_t *px = at(D.cv, 8);
    size_t w = (size_t)(x1 - x0);
    uint32_t *was = malloc(w * (size_t)(y1 - y0) * 4);
    if (!was) return 0;
    for (int y = y0; y < y1; y++) memcpy(was + (size_t)(y - y0) * w, px + y * WIN_W + x0, w * 4);
    node_t all = { x0, y0, x1 - x0, y1 - y0, NULL };
    g_setclip(D.cv, &all);
    draw(arg);
    c.next = NULL;
    g_setclip(D.cv, &c);
    for (int y = y0; y < y1; y++) {
        const uint32_t *o = was + (size_t)(y - y0) * w;
        uint32_t *n = px + y * WIN_W;
        int l = y < c.y || y >= cy1 ? x1 : c.x;        /* up to l and from r on as it was */
        if (l > x1) l = x1;
        if (l > x0) memcpy(n + x0, o, (size_t)(l - x0) * 4);
        int r = cx1 < x0 ? x0 : cx1;
        if (l < x1 && r < x1) memcpy(n + r, o + (r - x0), (size_t)(x1 - r) * 4);
    }
    free(was);
    return 1;
}
