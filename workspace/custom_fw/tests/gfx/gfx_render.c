/* gfx_render.c - host test: draws dsomod's own pictures (the boot splash,
 * the menu screens) for each theme into PPM files, with the same code the
 * scope runs (fb.c, uitheme.c, splash.c, ui.c's drawing). run.sh builds and
 * runs it; it needs only gcc.
 *
 *   gfx_render OUTDIR WHAT THEME...      WHAT: splash, splash-safe
 * The theme tree is UI_THEME_ROOT (given when compiling): its
 * etc/dsomod/theme.conf is written for each theme. */
#include "dsomod.h"
#include "ui.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

int phoenix_pid(void) { return 0; }

static int write_ppm(const char *path, const fb_t *fb)
{
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    fprintf(f, "P6\n%d %d\n255\n", fb->w, fb->h);
    for (int i = 0; i < fb->w * fb->h; i++) {
        uint32_t c = fb->back[i];
        unsigned char p[3] = { c >> 16 & 255, c >> 8 & 255, c & 255 };
        fwrite(p, 1, 3, f);
    }
    return fclose(f);
}

int main(int argc, char **argv)
{
    if (argc < 4) { fprintf(stderr, "usage: gfx_render OUTDIR splash THEME...\n"); return 2; }
    char conf[256], out[512];
    snprintf(conf, sizeof conf, "%s/etc/dsomod/theme.conf", UI_THEME_ROOT);
    for (int i = 3; i < argc; i++) {
        FILE *f = fopen(conf, "w");
        if (!f) { perror(conf); return 1; }
        fprintf(f, "THEME=%s\n", argv[i]);
        fclose(f);
        ui_theme_reload();
        fb_t fb;
        memset(&fb, 0, sizeof fb);
        fb.w = 800; fb.h = 480;
        fb.back = calloc((size_t)fb.w * fb.h, 4);
        if (!strcmp(argv[2], "splash")) splash_draw(&fb, "Starting the oscilloscope\xe2\x80\xa6");
        if (!strcmp(argv[2], "splash-safe"))     /* what "splash boot" shows in safe mode */
            splash_draw(&fb, "SAFE MODE: phoenix stopped three times in a row after start (test text)\n"
                             "Power-cycle for a normal start, or: dsomod safe off");
        snprintf(out, sizeof out, "%s/%s_%s.ppm", argv[1], argv[2], argv[i]);
        if (write_ppm(out, &fb)) { perror(out); return 1; }
        printf("%s (%s)\n", out, ui_theme()->name);
        free(fb.back);
    }
    return 0;
}
