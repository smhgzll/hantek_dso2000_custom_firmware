/* ptext.c - nograb.so: dsomod's text renderer.
 *
 * phoenix and libanolis draw every string through
 * anolis_canvas_draw_string_ex() with one of four 1-bit bitmap fonts
 * (lan_english.so: line heights 14, 16, 18 and 20 pixels, picked by the
 * paint's font size). With dsomod's renderer on (engine = dsomod) this hook
 * draws the string itself, anti-aliased, with faces made from Inter
 * (dfonts.h, scripts/mkfont.py) that keep each stock font's line height and
 * baseline, so every label stays where phoenix put it.
 * anolis_canvas_get_extent() and anolis_canvas_get_char_extent() give the
 * new faces' widths, so text phoenix centres, right-aligns or breaks into
 * lines is laid out for them.
 *
 * Anything it cannot draw goes to libanolis unchanged: another font than
 * the default one, a character the faces do not have (other languages),
 * a line break.
 */
#define _GNU_SOURCE
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/syscall.h>
#include "theme.h"
#include "dfonts.h"

#define HIDDEN __attribute__((visibility("hidden")))
void *phook_real_fn(const char *lib, const char *name) HIDDEN;
void theme_wave_params(wave_params_t *p) HIDDEN;
int pui_text(void *cv, int x, int y, const char *s, int n, uint32_t *fg) HIDDEN;
int pui_short(const char *s, int n, char out[24]) HIDDEN;
int pui_field(void *cv, int *x, int y, const char *s, int n, char out[24]) HIDDEN;

/* libanolis 20250418's canvas */
#define CV_W     0
#define CV_H     4
#define CV_PIX   8           /* uint32_t *: 0xAARRGGBB, framebuffer order */
#define CV_SIZE  16          /* paint: font size */
#define CV_BG    20
#define CV_FG    24
#define CV_FONT  28
#define CV_CLIP  44          /* { x, y, w, h, next } */
#define CV_ONEBYTE_ARG  0x468   /* the draw-one-byte function's argument
                                 * (+0x464): NULL for libanolis's own one */

/* a wave plot's canvas draws its text (the FFT's dB and frequency labels)
 * through such a function straight into the plot's RGB565 frame */
#define P_FRAME  0xac
#define P_W      0x9c
#define P_H      0xa0
#define P_CANVAS 0xb4

#define MAXCP 160

static void *g_default_font;
static void *g_dot_fonts[8];          /* fonts phoenix made from lan_*.so */
static int g_ndot;

/* phoenix makes more fonts from the same lan_*.so bitmap tables (the
 * measurement and cursor texts): they are the same four faces */
typedef void *(*dac_t)(void *, void *, void *, void *);
void *anolis_font_dot_array_create(void *a, void *b, void *c, void *d)
{
    static dac_t real;
    if (!real) real = (dac_t)phook_real_fn("libanolis", "anolis_font_dot_array_create");
    void *f = real ? real(a, b, c, d) : NULL;
    if (f && g_ndot < 8) g_dot_fonts[g_ndot++] = f;
    return f;
}

/* touch /tmp/dsomod-text-debug and restart phoenix: /tmp/dsomod-text.log
 * gets each distinct string once (at most 300) */
static void dlog(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void dlog(const char *fmt, ...)
{
    static int on = -1, n;
    if (on < 0) on = syscall(SYS_access, "/tmp/dsomod-text-debug", 0) == 0;
    if (!on || n >= 300) return;
    char b[240];
    va_list ap;
    va_start(ap, fmt);
    int l = vsnprintf(b, sizeof b - 1, fmt, ap);
    va_end(ap);
    if (l < 0) return;
    if (l > (int)sizeof b - 2) l = sizeof b - 2;
    b[l++] = '\n';
    int fd = syscall(SYS_open, "/tmp/dsomod-text.log", O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    if (fd < 0) return;
    syscall(SYS_write, fd, b, l);
    syscall(SYS_close, fd);
    n++;
}

static int seen_once(const char *s, int x, int y)
{
    static uint32_t h[512]; static int n;
    uint32_t v = 2166136261u;
    for (int i = 0; s[i] && i < 40; i++) v = (v ^ (unsigned char)s[i]) * 16777619u;
    v ^= (uint32_t)x * 31u ^ (uint32_t)y * 1009u;
    for (int i = 0; i < n; i++) if (h[i] == v) return 0;
    if (n < 512) h[n++] = v;
    return 1;
}

static int text_on(void)
{
    wave_params_t wp;
    theme_wave_params(&wp);
    return wp.engine;
}

static int rd_int(const void *p, int off) { int v; memcpy(&v, (const char *)p + off, sizeof v); return v; }
static void *rd_ptr(const void *p, int off) { void *v; memcpy(&v, (const char *)p + off, sizeof v); return v; }

/* lan_english.so's dot_array_size_to_index(): the stock font of a size */
HIDDEN const dface_t *text_face(int size)
{
    if (size == 15) return DF_FACES[DFACE_UI15];
    if (size > 14 && size <= 16) return DF_FACES[DFACE_UI18];
    if (size > 16 && size < 25) return DF_FACES[DFACE_UI18];
    if (size >= 25) return DF_FACES[DFACE_UI25];
    return DF_FACES[DFACE_UI14];
}

HIDDEN const dglyph_t *text_glyph(const dface_t *f, unsigned cp)
{
    if (cp >= 0x20 && cp < 0x7f) return &f->g[cp - 0x20];
    int lo = 0x7f - 0x20, hi = f->n - 1;
    while (lo <= hi) {
        int m = (lo + hi) / 2;
        if (f->g[m].cp == cp) return &f->g[m];
        if (f->g[m].cp < cp) lo = m + 1; else hi = m - 1;
    }
    return NULL;
}

/* UTF-8 -> code points; 0 if any of them is not in the face or is a line
 * break (then libanolis draws it) */
static int decode(const dface_t *f, const char *s, int n, uint16_t *cp, int max)
{
    const unsigned char *p = (const unsigned char *)s;
    int k = 0;
    for (int i = 0; (n < 0 || i < n) && p[i]; ) {
        unsigned c = p[i], v;
        int len = c < 0x80 ? 1 : (c & 0xe0) == 0xc0 ? 2 : (c & 0xf0) == 0xe0 ? 3 : 0;
        if (!len || (n >= 0 && i + len > n)) return -1;
        v = len == 1 ? c : len == 2 ? c & 0x1f : c & 0x0f;
        for (int j = 1; j < len; j++) {
            if ((p[i + j] & 0xc0) != 0x80) return -1;
            v = v << 6 | (p[i + j] & 0x3f);
        }
        if (v == '\n' || v == '\r' || !text_glyph(f, v) || k >= max) return -1;
        cp[k++] = (uint16_t)v;
        i += len;
    }
    return k;
}

static int width_of(const dface_t *f, const uint16_t *cp, int n)
{
    int w = 0;
    for (int i = 0; i < n; i++) w += text_glyph(f, cp[i])->adv;
    return w;
}

static inline uint32_t blend32(uint32_t d, uint32_t s, unsigned a)   /* a 0..256 */
{
    unsigned sa = s >> 24;
    a = a * (sa + 1) >> 8;
    if (!a) return d;
    unsigned da = d >> 24;
    if (!da) return (s & 0xffffff) | (uint32_t)(a > 255 ? 255 : a) << 24;
    if (a >= 256) return s | 0xff000000u;
    uint32_t rb = ((d & 0xff00ff) * (256 - a) + (s & 0xff00ff) * a) >> 8 & 0xff00ff;
    uint32_t g = ((d & 0xff00) * (256 - a) + (s & 0xff00) * a) >> 8 & 0xff00;
    unsigned na = da + ((255 - da) * a >> 8);
    return rb | g | (uint32_t)(na > 255 ? 255 : na) << 24;
}

/* coverage 0..15 -> 0..256 */
static const uint16_t A16[16] = { 0, 17, 34, 51, 68, 85, 102, 119, 137, 154, 171, 188, 205, 222, 239, 256 };

static inline uint16_t blend565(uint16_t d, uint16_t s, unsigned a)  /* a 0..256 */
{
    if (a >= 256) return s;
    a = (a + 4) >> 3;                 /* 0..32: the spread fields have 5 spare bits */
    uint32_t dd = (d | (uint32_t)d << 16) & 0x07e0f81fu, ss = (s | (uint32_t)s << 16) & 0x07e0f81fu;
    uint32_t m = (dd * (32 - a) + ss * a) >> 5 & 0x07e0f81fu;
    return (uint16_t)(m | m >> 16);
}

/* 0xAARRGGBB -> the frame's RGB565, as libanolis converts it */
static inline uint16_t to565(uint32_t c)
{
    return (uint16_t)((c >> 8 & 0xf800) | (c >> 5 & 0x07e0) | (c >> 3 & 0x001f));
}

/* draw code points at the pen (x, baseline) into a 32-bit picture (px) or
 * an RGB565 frame (px16), inside the clip rectangle */
static void text_draw(uint32_t *px, uint16_t *px16, int stride, int x0c, int y0c, int x1c, int y1c,
                      const dface_t *f, const uint16_t *cp, int n, int x, int base, uint32_t fg)
{
    unsigned sa = (fg >> 24) + 1;
    uint16_t fg16 = to565(fg);
    for (int i = 0; i < n; i++) {
        const dglyph_t *g = text_glyph(f, cp[i]);
        int gx = x + g->x, gy = base + g->y, rb = (g->w + 1) / 2;
        const uint8_t *bits = f->bits + g->off;
        for (int r = 0; r < g->h; r++) {
            int y = gy + r;
            if (y < y0c || y >= y1c) continue;
            const uint8_t *row = bits + r * rb;
            for (int c = 0; c < g->w; c++) {
                int xx = gx + c;
                if (xx < x0c || xx >= x1c) continue;
                unsigned q = c & 1 ? row[c >> 1] & 15 : row[c >> 1] >> 4;
                if (!q) continue;
                if (px) px[y * stride + xx] = blend32(px[y * stride + xx], fg, A16[q]);
                else px16[y * stride + xx] = blend565(px16[y * stride + xx], fg16, A16[q] * sa >> 8);
            }
        }
        x += g->adv;
    }
}

/* the wave plot whose canvas cv is, when cv sends its text to the plot's
 * frame; NULL for an ordinary canvas */
static void *plot_of(void *cv)
{
    void *p = rd_ptr(cv, CV_ONEBYTE_ARG);
    return p && rd_ptr(p, P_CANVAS) == cv && rd_ptr(p, P_FRAME) ? p : NULL;
}

static int mine(void *cv)
{
    if (!cv || !text_on()) return 0;
    if (!g_default_font) {
        void *(*df)(void) = (void *(*)(void))phook_real_fn("libanolis", "anolis_default_font");
        g_default_font = df ? df() : NULL;
        if (!g_default_font) return 0;
    }
    void *f = rd_ptr(cv, CV_FONT);
    int known = f == g_default_font;
    for (int i = 0; !known && i < g_ndot; i++) known = f == g_dot_fonts[i];
    if (!known || !rd_ptr(cv, CV_PIX) || rd_int(cv, CV_W) <= 0 || rd_int(cv, CV_H) <= 0) return 0;
    /* a draw-one-byte function this file does not know: libanolis draws */
    return !rd_ptr(cv, CV_ONEBYTE_ARG) || plot_of(cv);
}

typedef int (*dsx_t)(void *, int, int, const char *, int, int);
int pdirt_painting(const void *cv) HIDDEN;
int pdirt_text(void *cv, const int *b, void (*draw)(void *), void *arg) HIDDEN;      /* pdirt.c */
typedef struct { dsx_t real; void *cv; int x, y; const char *s; int n, flag, r; } str_t;
static void str_draw(void *arg) { str_t *a = arg; a->r = a->real(a->cv, a->x, a->y, a->s, a->n, a->flag); }

/* libanolis draws the text: whole, also where only a part of the window is painted */
static int str_real(dsx_t real, void *cv, int x, int y, const char *s, int n, int flag)
{
    static int (*ext)(void *, const char *, int);
    static unsigned (*high)(void *);
    if (!real) return -1;
    if (!ext) ext = (int (*)(void *, const char *, int))phook_real_fn("libanolis", "anolis_canvas_get_extent");
    if (!high) high = (unsigned (*)(void *))phook_real_fn("libanolis", "anolis_canvas_font_height");
    str_t a = { real, cv, x, y, s, n, flag, 0 };
    if (cv && s && ext && high && pdirt_painting(cv)) {
        int h = (int)high(cv), b[4] = { x - 4, y - h / 2, ext(cv, s, n) + 16, 2 * h + 8 };
        if (pdirt_text(cv, b, str_draw, &a)) return a.r;
    }
    str_draw(&a);
    return a.r;
}

int anolis_canvas_draw_string_ex(void *cv, int x, int y, const char *s, int n, int flag)
{
    static dsx_t real;
    if (!real) real = (dsx_t)phook_real_fn("libanolis", "anolis_canvas_draw_string_ex");
    uint16_t cp[MAXCP];
    int k, n0 = n;
    const char *s0 = s;
    char sh[24], fl[24];
    const dface_t *f;
    /* a line break at the end draws nothing (phoenix ends some measurement
     * strings, "Freq=*****", with one): drawn without it */
    int m = s && mine(cv);
    if (m) {
        int l = n < 0 ? (int)strlen(s) : n, t = l;
        while (t > 0 && (s[t - 1] == '\n' || s[t - 1] == '\r')) t--;
        if (t < l) n = t;
        if ((t = pui_short(s, n, sh)) > 0) { s = sh; n = t; }
        if ((t = pui_field(cv, &x, y, s, n, fl)) > 0) { s = fl; n = t; }
    }
    int ok = m && (f = text_face(rd_int(cv, CV_SIZE))) && (k = decode(f, s, n, cp, MAXCP)) >= 0;
    if (s && cv && seen_once(s, x, y)) {
        const int *c = cv;
        dlog("%s '%.30s' xy=%d,%d n=%d size=%d fg=%08x wh=%dx%d clip=%d,%d,%d,%d plot=%p",
             ok ? "MINE" : "real", s, x, y, n, c[4], (unsigned)c[6], c[0], c[1], c[11], c[12], c[13], c[14],
             plot_of(cv));
    }
    if (!ok) return str_real(real, cv, x, y, s0, n0, flag);
    if (!k) return 0;
    int w = rd_int(cv, CV_W), h = rd_int(cv, CV_H);
    uint32_t *px = rd_ptr(cv, CV_PIX);
    uint16_t *px16 = NULL;
    uint32_t fg = (uint32_t)rd_int(cv, CV_FG);
    void *plot = plot_of(cv);
    /* the presentation layer (pui.c) may restyle it or draw it itself */
    if (!plot && pui_text(cv, x, y, s, n, &fg) == 2) return 0;
    if (plot) {                       /* into the plot's frame, as libanolis does */
        px = NULL;
        px16 = rd_ptr(plot, P_FRAME);
        if (rd_int(plot, P_W) < w) w = rd_int(plot, P_W);
        if (rd_int(plot, P_H) < h) h = rd_int(plot, P_H);
    }
    /* the canvas's clip rectangles (libanolis keeps one or two) */
    const char *cl = (const char *)cv + CV_CLIP;
    for (int i = 0; cl && i < 4; i++) {
        int x0 = rd_int(cl, 0), y0 = rd_int(cl, 4);           /* x, y, w, h */
        int x1 = x0 + rd_int(cl, 8), y1 = y0 + rd_int(cl, 12);
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        if (x1 > w) x1 = w;
        if (y1 > h) y1 = h;
        if (x1 > x0 && y1 > y0)
            text_draw(px, px16, plot ? rd_int(plot, P_W) : w, x0, y0, x1, y1, f, cp, k, x, y + f->base, fg);
        cl = rd_ptr(cl, 16);
    }
    return 0;
}

/* for pdraw.c: UTF-8 text with face DF_FACES[face] into a 32-bit picture
 * (px NULL: only measure); its width, -1 if the face lacks a character */
HIDDEN int text_put(uint32_t *px, int stride, int x0, int y0, int x1, int y1, int face, const char *s,
                    int x, int base, uint32_t fg)
{
    if (face < 0 || face >= DF_N || !s) return -1;
    const dface_t *f = DF_FACES[face];
    uint16_t cp[MAXCP];
    int k = decode(f, s, -1, cp, MAXCP);
    if (k < 0) return -1;
    if (px && x1 > x0 && y1 > y0) text_draw(px, NULL, stride, x0, y0, x1, y1, f, cp, k, x, base, fg);
    return width_of(f, cp, k);
}

typedef int (*ext_t)(void *, const char *, int);
int anolis_canvas_get_extent(void *cv, const char *s, int n)
{
    static ext_t real;
    if (!real) real = (ext_t)phook_real_fn("libanolis", "anolis_canvas_get_extent");
    uint16_t cp[MAXCP];
    char sh[24];
    int k, t;
    const dface_t *f;
    if (!s || !mine(cv) || !(f = text_face(rd_int(cv, CV_SIZE)))) return real ? real(cv, s, n) : 0;
    const char *sd = (t = pui_short(s, n, sh)) > 0 ? sh : s;       /* as it is drawn */
    if ((k = decode(f, sd, t > 0 ? t : n, cp, MAXCP)) < 0) return real ? real(cv, s, n) : 0;
    return width_of(f, cp, k);
}

/* one character's width: libanolis's line breaking (text views, the
 * toast and message dialogs: calc_str_drawable_range) adds these up, so
 * they must be the widths of the face this file draws with, or a toast
 * that fits on one line wraps at the stock font's wider widths */
typedef int (*cext_t)(void *, int);
int anolis_canvas_get_char_extent(void *cv, int code)
{
    static cext_t real;
    if (!real) real = (cext_t)phook_real_fn("libanolis", "anolis_canvas_get_char_extent");
    const dface_t *f;
    const dglyph_t *g;
    if (code > 0 && code != '\n' && code != '\r' && mine(cv) && (f = text_face(rd_int(cv, CV_SIZE))) &&
        (g = text_glyph(f, (unsigned)code)))
        return g->adv;
    return real ? real(cv, code) : 0;
}
