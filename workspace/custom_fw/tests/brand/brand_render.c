/* brand_render.c - host test: the boot splash with dsomod's artwork
 * (splash.c, brand.c, brand_art.h) for each theme, through the same code
 * the scope runs, including fb_flush() into a 16 bpp framebuffer like the
 * scope's; the PPM files show what the panel gets. run.sh builds and runs
 * it; it needs only gcc.
 *
 *   brand_render OUTDIR THEME...
 *
 * For each theme: splash_THEME.ppm, splash-safe_THEME.ppm (the safe-mode
 * status lines), title_THEME.ppm (the small mark in a title bar), and
 * small_THEME.ppm (the splash on a 480 x 272 screen, which is too small
 * for the artwork). Fails if the artwork is not drawn. The theme tree is
 * UI_THEME_ROOT (given when compiling). */
#include "dsomod.h"
#include "ui.h"
#include "brand.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

int phoenix_pid(void) { return 0; }

static long now_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000L + t.tv_nsec / 1000;
}

static int fb_new(fb_t *fb, int w, int h)
{
    memset(fb, 0, sizeof *fb);
    fb->w = w; fb->h = h; fb->bpp = 16; fb->stride = w * 2;
    fb->len = (size_t)fb->stride * h;
    fb->back = calloc((size_t)w * h, 4);
    fb->mem = calloc(fb->len, 1);
    return fb->back && fb->mem ? 0 : -1;
}

static void fb_free(fb_t *fb) { free(fb->back); free(fb->mem); }

/* the 16 bpp framebuffer as the panel shows it (fb_flush swaps red and
 * blue when panel_rb_swap() says so; swap them back) */
static int write_ppm(const char *dir, const char *what, const char *theme, const fb_t *fb)
{
    char path[512];
    snprintf(path, sizeof path, "%s/%s_%s.ppm", dir, what, theme);
    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); return -1; }
    int sw = panel_rb_swap();
    fprintf(f, "P6\n%d %d\n255\n", fb->w, fb->h);
    for (int y = 0; y < fb->h; y++)
        for (int x = 0; x < fb->w; x++) {
            uint16_t v = ((const uint16_t *)(fb->mem + (size_t)y * fb->stride))[x];
            unsigned r = v >> 11, g = v >> 5 & 63, b = v & 31;
            unsigned char p[3] = { (r << 3 | r >> 2), (g << 2 | g >> 4), (b << 3 | b >> 2) };
            if (sw) { unsigned char t = p[0]; p[0] = p[2]; p[2] = t; }
            fwrite(p, 1, 3, f);
        }
    return fclose(f);
}

int main(int argc, char **argv)
{
    if (argc < 3) { fprintf(stderr, "usage: brand_render OUTDIR THEME...\n"); return 2; }
    char conf[256];
    int fail = 0;
    snprintf(conf, sizeof conf, "%s/etc/dsomod/theme.conf", UI_THEME_ROOT);
    for (int i = 2; i < argc; i++) {
        FILE *f = fopen(conf, "w");
        if (!f) { perror(conf); return 1; }
        fprintf(f, "THEME=%s\n", argv[i]);
        fclose(f);
        ui_theme_reload();
        const uitheme_t *t = ui_theme();
        fb_t fb;
        if (fb_new(&fb, 800, 480)) return 1;

        /* the artwork alone: drawn, and how many pixels it covers */
        fb_vgrad(&fb, 0, 0, fb.w, fb.h, t->c[TC_BG], t->c[TC_BG2]);
        uint32_t *bg = malloc((size_t)fb.w * fb.h * 4);
        if (!bg) return 1;
        memcpy(bg, fb.back, (size_t)fb.w * fb.h * 4);
        long a0 = now_us();
        int r = brand_splash_art(&fb);
        long art = now_us() - a0;
        int changed = 0;
        for (int k = 0; k < fb.w * fb.h; k++) changed += fb.back[k] != bg[k];
        free(bg);

        /* the splash as "splash boot" draws it, and in safe mode */
        long s0 = now_us();
        splash_draw(&fb, "Starting the oscilloscope\xe2\x80\xa6");
        long s1 = now_us();
        fb_flush(&fb);
        long s2 = now_us();
        if (write_ppm(argv[1], "splash", argv[i], &fb)) return 1;
        splash_draw(&fb, "SAFE MODE: phoenix stopped three times in a row after start (test text)\n"
                         "Power-cycle for a normal start, or: dsomod safe off");
        fb_flush(&fb);
        if (write_ppm(argv[1], "splash-safe", argv[i], &fb)) return 1;
        fb_free(&fb);

        /* the small mark in a title bar like ui.c's */
        if (fb_new(&fb, 360, 48)) return 1;
        fb_vgrad(&fb, 0, 0, fb.w, 32, ui_mix(t->c[TC_SCREEN], t->c[TC_PANEL_HI], 150), t->c[TC_SCREEN]);
        fb_vgrad(&fb, 0, 32, fb.w, 16, t->c[TC_BG], t->c[TC_BG2]);
        brand_mark_small(&fb, 10, 2);
        fb_atext(&fb, DFACE_UI15, 46, 21, "dsomod", t->c[TC_TEXT]);
        fb_fill(&fb, 0, 32, fb.w, 2, t->c[TC_ACCENT]);
        fb_flush(&fb);
        if (write_ppm(argv[1], "title", argv[i], &fb)) return 1;
        fb_free(&fb);

        /* a screen too small for the artwork */
        if (fb_new(&fb, 480, 272)) return 1;
        int rs = brand_splash_art(&fb);
        splash_draw(&fb, "Starting the oscilloscope\xe2\x80\xa6");
        fb_flush(&fb);
        if (write_ppm(argv[1], "small", argv[i], &fb)) return 1;
        fb_free(&fb);

        printf("%-14s art %d (%d px), small screen %d; on this PC: art %ld us, splash_draw %ld us, fb_flush %ld us\n",
               argv[i], r, changed, rs, art, s1 - s0, s2 - s1);
        if (r || changed < 15000 || rs != -1) fail = 1;
    }
    return fail;
}
