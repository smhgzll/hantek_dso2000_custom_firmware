/* minimal linux framebuffer renderer: XRGB back buffer -> 16/24/32 bpp fb,
 * with anti-aliased shapes and text (dfonts.h's Inter and JetBrains Mono
 * faces) for dsomod's own screens and the boot splash */
#include "dfonts.h"          /* the glyphs: first, before ui.h asks for the ids only */
#include "dsomod.h"
#include "ui.h"
#include "mouse.h"
#include "font8x16.h"
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <linux/fb.h>
#include <linux/kd.h>

int fb_open(fb_t *fb, const char *dev)
{
    struct fb_var_screeninfo v;
    struct fb_fix_screeninfo f;
    memset(fb, 0, sizeof *fb);
    fb->tty_fd = -1;
    fb->fd = open(dev, O_RDWR);
    if (fb->fd < 0) return -1;
    if (ioctl(fb->fd, FBIOGET_VSCREENINFO, &v) || ioctl(fb->fd, FBIOGET_FSCREENINFO, &f)) {
        close(fb->fd); return -1;
    }
    fb->w = v.xres; fb->h = v.yres; fb->bpp = v.bits_per_pixel;
    fb->stride = f.line_length;
    fb->len = (size_t)f.line_length * v.yres_virtual;
    fb->mem = mmap(NULL, fb->len, PROT_READ | PROT_WRITE, MAP_SHARED, fb->fd, 0);
    if (fb->mem == MAP_FAILED) { close(fb->fd); return -1; }
    /* draw on the first page */
    if (v.yoffset || v.xoffset) { v.xoffset = v.yoffset = 0; ioctl(fb->fd, FBIOPAN_DISPLAY, &v); }
    fb->back = calloc((size_t)fb->w * fb->h, 4);
    if (!fb->back) { munmap(fb->mem, fb->len); close(fb->fd); return -1; }
    /* keep fbcon (if any, e.g. in QEMU) from drawing over us */
    fb->tty_fd = open("/dev/tty0", O_RDWR);
    if (fb->tty_fd >= 0) ioctl(fb->tty_fd, KDSETMODE, KD_GRAPHICS);
    return 0;
}

void fb_close(fb_t *fb)
{
    if (fb->tty_fd >= 0) { ioctl(fb->tty_fd, KDSETMODE, KD_TEXT); close(fb->tty_fd); }
    if (fb->mem && fb->mem != MAP_FAILED) munmap(fb->mem, fb->len);
    if (fb->fd > 0) close(fb->fd);
    free(fb->back);
    memset(fb, 0, sizeof *fb);
}

/* back buffer = colours as the panel shows them; the panel swaps red and
 * blue (panel_rb_swap), so the framebuffer gets them swapped */
void fb_flush(fb_t *fb) { fb_flush_rows(fb, 0, fb->h); }

void fb_flush_rows(fb_t *fb, int y0, int h) { fb_flush_part(fb, 0, y0, fb->w, h); }

void fb_flush_part(fb_t *fb, int x0, int y0, int w, int h)
{
    int sw = panel_rb_swap();
    int rs = sw ? 0 : 16, bs = sw ? 16 : 0;       /* where red / blue come from */
    if (y0 < 0) { h += y0; y0 = 0; }
    if (y0 + h > fb->h) h = fb->h - y0;
    if (x0 < 0) { w += x0; x0 = 0; }
    int x1 = x0 + w > fb->w ? fb->w : x0 + w;
    if (x1 <= x0) return;
    /* the mouse pointer stays on top, and can move between two blocks of lines */
    ptr_shm_t *ptr = mouse_shm();
    for (int y = y0; y < y0 + h; y++) {
        if (ptr && (y == y0 || !(y & 31))) { if (y != y0) mouse_unlock(ptr); mouse_lock(ptr); }
        const uint32_t *s = fb->back + (size_t)y * fb->w;
        uint8_t *d = fb->mem + (size_t)y * fb->stride;
        switch (fb->bpp) {
        case 32:
            if (!sw) { memcpy(d + (size_t)x0 * 4, s + x0, (size_t)(x1 - x0) * 4); break; }
            for (int x = x0; x < x1; x++) ((uint32_t *)d)[x] = rb_swap(s[x]);
            break;
        case 24:
            for (int x = x0; x < x1; x++) {
                d[3*x] = s[x] >> bs; d[3*x+1] = s[x] >> 8; d[3*x+2] = s[x] >> rs;
            }
            break;
        case 16: {
            /* ordered dithering (4 x 4 Bayer): gradients show no bands */
            static const uint8_t BAYER[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };
            uint16_t *d16 = (uint16_t *)d;
            for (int x = x0; x < x1; x++) {
                uint32_t c = sw ? rb_swap(s[x]) : s[x];
                unsigned t = BAYER[y & 3][x & 3];
                unsigned r = (c >> 16 & 255) + (t >> 1), g = (c >> 8 & 255) + (t >> 2), b = (c & 255) + (t >> 1);
                if (r > 255) r = 255;
                if (g > 255) g = 255;
                if (b > 255) b = 255;
                d16[x] = (uint16_t)((r << 8 & 0xF800) | (g << 3 & 0x07E0) | (b >> 3));
            }
            break; }
        }
        if (ptr && ptr->on && y >= ptr->y && y < ptr->y + PTR_H) ptr_over(ptr, fb->mem, y, y + 1);
    }
    if (ptr && h > 0) mouse_unlock(ptr);
}

/* pixels that are in the framebuffer's own format already, straight to the
 * LCD (not into the back buffer); all of it must lie inside */
void fb_put(fb_t *fb, int x, int y0, int w, int h, const void *px, int stride)
{
    int bytes = fb->bpp / 8;
    ptr_shm_t *ptr = mouse_shm();
    if (w <= 0 || h <= 0) return;
    for (int y = y0; y < y0 + h; y++) {
        if (ptr && (y == y0 || !(y & 31))) { if (y != y0) mouse_unlock(ptr); mouse_lock(ptr); }
        memcpy(fb->mem + (size_t)y * fb->stride + (size_t)x * bytes, (const uint8_t *)px + (size_t)(y - y0) * stride, (size_t)w * bytes);
        if (ptr && ptr->on && y >= ptr->y && y < ptr->y + PTR_H) ptr_over(ptr, fb->mem, y, y + 1);
    }
    if (ptr) mouse_unlock(ptr);
}

void fb_fill(fb_t *fb, int x, int y, int w, int h, uint32_t rgb)
{
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > fb->w) w = fb->w - x;
    if (y + h > fb->h) h = fb->h - y;
    for (int j = 0; j < h; j++) {
        uint32_t *p = fb->back + (size_t)(y + j) * fb->w + x;
        for (int i = 0; i < w; i++) p[i] = rgb;
    }
}

void fb_rect(fb_t *fb, int x, int y, int w, int h, uint32_t rgb)
{
    fb_fill(fb, x, y, w, 2, rgb); fb_fill(fb, x, y + h - 2, w, 2, rgb);
    fb_fill(fb, x, y, 2, h, rgb); fb_fill(fb, x + w - 2, y, 2, h, rgb);
}

int fb_text(fb_t *fb, int x, int y, const char *s, uint32_t rgb, int scale)
{
    int x0 = x;
    for (; *s; s++) {
        unsigned char ch = (unsigned char)*s;
        if (ch == '\n') { y += FONT_H * scale; x = x0; continue; }
        if (ch >= 128) ch = '?';
        const unsigned char *g = font_glyphs[ch];
        for (int r = 0; r < FONT_H; r++)
            for (int b = 0; b < FONT_W; b++)
                if (g[r] & (0x80 >> b))
                    fb_fill(fb, x + b * scale, y + r * scale, scale, scale, rgb);
        x += FONT_W * scale;
    }
    return x;
}

int fb_textf(fb_t *fb, int x, int y, uint32_t rgb, int scale, const char *fmt, ...)
{
    char buf[256];
    va_list ap; va_start(ap, fmt); vsnprintf(buf, sizeof buf, fmt, ap); va_end(ap);
    return fb_text(fb, x, y, buf, rgb, scale);
}

/* ============================================================ anti-aliased
 * Everything below works in integers (no FPU on the scope): positions in
 * 1/16 pixel, coverage and alpha 0..256. */

static inline uint32_t mix(uint32_t a, uint32_t b, unsigned t)
{
    uint32_t rb = ((a & 0xff00ff) * (256 - t) + (b & 0xff00ff) * t) >> 8 & 0xff00ff;
    uint32_t g = ((a & 0xff00) * (256 - t) + (b & 0xff00) * t) >> 8 & 0xff00;
    return rb | g;
}

void fb_blend(fb_t *fb, int x, int y, uint32_t c, unsigned a)
{
    if (!a || x < 0 || y < 0 || x >= fb->w || y >= fb->h) return;
    uint32_t *p = fb->back + (size_t)y * fb->w + x;
    *p = a >= 256 ? c : mix(*p, c, a);
}

void fb_vgrad(fb_t *fb, int x, int y, int w, int h, uint32_t top, uint32_t bot)
{
    for (int j = 0; j < h; j++) fb_fill(fb, x, y + j, w, 1, h > 1 ? mix(top, bot, (unsigned)(j * 256 / (h - 1))) : top);
}

static unsigned isqrt(uint32_t v)
{
    uint32_t r = 0, b = 1u << 30;
    while (b > v) b >>= 2;
    while (b) {
        if (v >= r + b) { v -= r + b; r = (r >> 1) + b; } else r >>= 1;
        b >>= 2;
    }
    return r;
}

/* distance (1/16 px) of pixel (i, j)'s centre from the corner circle's
 * centre, or -1 when the pixel is not in a corner of the w x h box */
static int corner_d(int i, int j, int w, int h, int r)
{
    int cx = i < r ? r : i >= w - r ? w - r : -1;
    int cy = j < r ? r : j >= h - r ? h - r : -1;
    if (cx < 0 || cy < 0) return -1;
    int dx = (i * 16 + 8) - cx * 16, dy = (j * 16 + 8) - cy * 16;
    return (int)isqrt((uint32_t)(dx * dx + dy * dy));
}

static int clamp_r(int r, int w, int h)
{
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    return r < 0 ? 0 : r;
}

void fb_rrect(fb_t *fb, int x, int y, int w, int h, int r, uint32_t top, uint32_t bot, unsigned alpha)
{
    if (w <= 0 || h <= 0) return;
    r = clamp_r(r, w, h);
    for (int j = 0; j < h; j++) {
        int yy = y + j;
        if (yy < 0 || yy >= fb->h) continue;
        uint32_t c = h > 1 ? mix(top, bot, (unsigned)(j * 256 / (h - 1))) : top;
        for (int i = 0; i < w; i++) {
            int d = j < r || j >= h - r ? corner_d(i, j, w, h, r) : -1;
            unsigned a = alpha;
            if (d >= 0) {
                int cov = r * 16 - d + 8;            /* 1/16 px inside the edge */
                if (cov <= 0) continue;
                if (cov < 16) a = alpha * (unsigned)cov >> 4;
            }
            fb_blend(fb, x + i, yy, c, a);
        }
    }
}

void fb_rrect_line(fb_t *fb, int x, int y, int w, int h, int r, uint32_t c, unsigned alpha)
{
    if (w <= 1 || h <= 1) return;
    r = clamp_r(r, w, h);
    for (int j = 0; j < h; j++) {
        if (j >= r && j < h - r && j && j != h - 1) {     /* only the sides */
            fb_blend(fb, x, y + j, c, alpha);
            fb_blend(fb, x + w - 1, y + j, c, alpha);
            continue;
        }
        for (int i = 0; i < w; i++) {
            int d = j < r || j >= h - r ? corner_d(i, j, w, h, r) : -1;
            if (d >= 0) {                            /* a corner: the ring at r - 1/2 */
                int off = d - (r * 16 - 8);
                if (off < 0) off = -off;
                if (off < 16) fb_blend(fb, x + i, y + j, c, alpha * (unsigned)(16 - off) >> 4);
            } else if (i == 0 || j == 0 || i == w - 1 || j == h - 1)
                fb_blend(fb, x + i, y + j, c, alpha);
        }
    }
}

/* a polyline: each pixel takes its largest coverage over all segments (no
 * dark seams where segments meet), then is blended once */
void fb_poly(fb_t *fb, const int *xy, int n, int width_q4, uint32_t c, unsigned alpha)
{
    if (n < 1 || width_q4 <= 0) return;
    int hw = width_q4 / 2;
    int x0 = xy[0], x1 = xy[0], y0 = xy[1], y1 = xy[1];
    for (int k = 1; k < n; k++) {
        if (xy[2 * k] < x0) x0 = xy[2 * k];
        if (xy[2 * k] > x1) x1 = xy[2 * k];
        if (xy[2 * k + 1] < y0) y0 = xy[2 * k + 1];
        if (xy[2 * k + 1] > y1) y1 = xy[2 * k + 1];
    }
    int bx = (x0 - hw) / 16 - 1, by = (y0 - hw) / 16 - 1;
    int bw = (x1 + hw) / 16 + 2 - bx, bh = (y1 + hw) / 16 + 2 - by;
    if (bx < 0) { bw += bx; bx = 0; }
    if (by < 0) { bh += by; by = 0; }
    if (bx + bw > fb->w) bw = fb->w - bx;
    if (by + bh > fb->h) bh = fb->h - by;
    if (bw <= 0 || bh <= 0) return;
    uint16_t *m = calloc((size_t)bw * bh, sizeof *m);
    if (!m) return;
    for (int k = 0; k < (n > 1 ? n - 1 : 1); k++) {
        int ax = xy[2 * k], ay = xy[2 * k + 1];
        int ex = n > 1 ? xy[2 * k + 2] : ax, ey = n > 1 ? xy[2 * k + 3] : ay;
        int sx0 = ((ax < ex ? ax : ex) - hw) / 16 - 1 - bx, sx1 = ((ax > ex ? ax : ex) + hw) / 16 + 1 - bx;
        int sy0 = ((ay < ey ? ay : ey) - hw) / 16 - 1 - by, sy1 = ((ay > ey ? ay : ey) + hw) / 16 + 1 - by;
        if (sx0 < 0) sx0 = 0;
        if (sy0 < 0) sy0 = 0;
        if (sx1 >= bw) sx1 = bw - 1;
        if (sy1 >= bh) sy1 = bh - 1;
        int64_t vx = ex - ax, vy = ey - ay, l2 = vx * vx + vy * vy;
        for (int j = sy0; j <= sy1; j++)
            for (int i = sx0; i <= sx1; i++) {
                int64_t px = (int64_t)(bx + i) * 16 + 8, py = (int64_t)(by + j) * 16 + 8;
                int64_t wx = px - ax, wy = py - ay, t = wx * vx + wy * vy, d2;
                if (l2 == 0 || t <= 0) d2 = wx * wx + wy * wy;
                else if (t >= l2) d2 = (px - ex) * (px - ex) + (py - ey) * (py - ey);
                else { int64_t cr = wx * vy - wy * vx; d2 = cr * cr / l2; }
                if (d2 > (int64_t)(hw + 16) * (hw + 16)) continue;
                int cov = (hw + 8 - (int)isqrt((uint32_t)d2)) * 16;     /* 0..256 */
                if (cov <= 0) continue;
                if (cov > 256) cov = 256;
                uint16_t *q = &m[(size_t)j * bw + i];
                if (*q < cov) *q = (uint16_t)cov;
            }
    }
    for (int j = 0; j < bh; j++)
        for (int i = 0; i < bw; i++)
            if (m[(size_t)j * bw + i]) fb_blend(fb, bx + i, by + j, c, alpha * m[(size_t)j * bw + i] >> 8);
    free(m);
}

/* ------------------------------------------------------------------ text */
static const dface_t *face_of(int f) { return DF_FACES[f >= 0 && f < DF_N ? f : DFACE_UI15]; }

static const dglyph_t *glyph_of(const dface_t *f, unsigned cp)
{
    if (cp >= 0x20 && cp < 0x7f) return &f->g[cp - 0x20];
    int lo = 0x7f - 0x20, hi = f->n - 1;
    while (lo <= hi) {
        int m = (lo + hi) / 2;
        if (f->g[m].cp == cp) return &f->g[m];
        if (f->g[m].cp < cp) lo = m + 1; else hi = m - 1;
    }
    return &f->g['?' - 0x20];
}

/* next UTF-8 code point (a broken sequence: one '?') */
static unsigned next_cp(const char **ps)
{
    const unsigned char *p = (const unsigned char *)*ps;
    unsigned c = *p++, v;
    int len = c < 0x80 ? 0 : (c & 0xe0) == 0xc0 ? 1 : (c & 0xf0) == 0xe0 ? 2 : -1;
    if (len < 0) { *ps = (const char *)p; return '?'; }
    v = len == 0 ? c : len == 1 ? c & 0x1f : c & 0x0f;
    for (int i = 0; i < len; i++, p++) {
        if ((*p & 0xc0) != 0x80) { *ps = (const char *)p; return '?'; }
        v = v << 6 | (*p & 0x3f);
    }
    *ps = (const char *)p;
    return v;
}

static const uint16_t A16[16] = { 0, 17, 34, 51, 68, 85, 102, 119, 137, 154, 171, 188, 205, 222, 239, 256 };

static unsigned gcov(const dface_t *f, const dglyph_t *g, int c, int r)
{
    if (c < 0 || r < 0 || c >= g->w || r >= g->h) return 0;
    const uint8_t *row = f->bits + g->off + (size_t)r * ((g->w + 1) / 2);
    return A16[c & 1 ? row[c >> 1] & 15 : row[c >> 1] >> 4];
}

int fb_face_line(int face) { return face_of(face)->line; }
int fb_face_base(int face) { return face_of(face)->base; }

int fb_atext_w(int face, const char *s)
{
    const dface_t *f = face_of(face);
    int w = 0;
    while (s && *s) w += glyph_of(f, next_cp(&s))->adv;
    return w;
}

int fb_atext(fb_t *fb, int face, int x, int base, const char *s, uint32_t c)
{
    const dface_t *f = face_of(face);
    int x0 = x;
    while (s && *s) {
        const dglyph_t *g = glyph_of(f, next_cp(&s));
        for (int r = 0; r < g->h; r++)
            for (int k = 0; k < g->w; k++) {
                unsigned a = gcov(f, g, k, r);
                if (a) fb_blend(fb, x + g->x + k, base + g->y + r, c, a);
            }
        x += g->adv;
    }
    return x - x0;
}

int fb_atext_big_w(int face, int k, const char *s) { return fb_atext_w(face, s) * k; }

/* k times as large: the coverage sampled bilinearly, then sharpened (the
 * edge's slope k times as steep as the stretched one, so the large letters
 * are as crisp as the small ones) */
int fb_atext_big(fb_t *fb, int face, int k, int x, int base, const char *s, uint32_t c)
{
    if (k <= 1) return fb_atext(fb, face, x, base, s, c);
    const dface_t *f = face_of(face);
    int x0 = x;
    while (s && *s) {
        const dglyph_t *g = glyph_of(f, next_cp(&s));
        int gx = x + g->x * k, gy = base + g->y * k;
        for (int ty = -k; ty < (g->h + 1) * k; ty++)
            for (int tx = -k; tx < (g->w + 1) * k; tx++) {
                /* source position of the target pixel's centre, 1/256 px */
                int u = ((2 * tx + 1) * 256) / (2 * k) - 128, v = ((2 * ty + 1) * 256) / (2 * k) - 128;
                int c0 = u >> 8, r0 = v >> 8;
                unsigned fu = (unsigned)(u & 255), fv = (unsigned)(v & 255);
                unsigned a = (gcov(f, g, c0, r0) * (256 - fu) + gcov(f, g, c0 + 1, r0) * fu) * (256 - fv)
                           + (gcov(f, g, c0, r0 + 1) * (256 - fu) + gcov(f, g, c0 + 1, r0 + 1) * fu) * fv;
                int av = (int)(a >> 16);                         /* 0..256 */
                av = (av - 128) * k + 128;
                if (av <= 0) continue;
                if (av > 256) av = 256;
                fb_blend(fb, gx + tx, gy + ty, c, (unsigned)av);
            }
        x += g->adv * k;
    }
    return x - x0;
}
