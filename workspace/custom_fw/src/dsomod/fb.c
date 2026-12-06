/* minimal linux framebuffer renderer: XRGB back buffer -> 16/24/32 bpp fb */
#include "dsomod.h"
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
void fb_flush(fb_t *fb)
{
    int sw = panel_rb_swap();
    int rs = sw ? 0 : 16, bs = sw ? 16 : 0;       /* where red / blue come from */
    for (int y = 0; y < fb->h; y++) {
        const uint32_t *s = fb->back + (size_t)y * fb->w;
        uint8_t *d = fb->mem + (size_t)y * fb->stride;
        switch (fb->bpp) {
        case 32:
            if (!sw) { memcpy(d, s, (size_t)fb->w * 4); break; }
            for (int x = 0; x < fb->w; x++) ((uint32_t *)d)[x] = rb_swap(s[x]);
            break;
        case 24:
            for (int x = 0; x < fb->w; x++) {
                d[3*x] = s[x] >> bs; d[3*x+1] = s[x] >> 8; d[3*x+2] = s[x] >> rs;
            }
            break;
        case 16: {
            uint16_t *d16 = (uint16_t *)d;
            for (int x = 0; x < fb->w; x++) {
                uint32_t c = sw ? rb_swap(s[x]) : s[x];
                d16[x] = ((c >> 8) & 0xF800) | ((c >> 5) & 0x07E0) | ((c >> 3) & 0x001F);
            }
            break; }
        }
    }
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
