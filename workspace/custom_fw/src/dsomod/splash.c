/* splash.c - dsomod's boot splash.
 *
 *   dsomod splash boot     draw it (S05dsomod-splash.sh at boot), unless
 *                          SPLASH=0 in dsomod.conf or phoenix already runs;
 *                          in safe mode (/tmp/dsomod-safeboot) the status
 *                          line says so. alarm(5): it never holds up rcS.
 *   dsomod splash show     draw it now (phoenix must be stopped)
 *   dsomod splash on|off   SPLASH=1|0 in /etc/dsomod/dsomod.conf
 *   dsomod splash [status] on or off
 *
 * The splash is drawn once into the framebuffer and the program exits: it
 * holds nothing, so phoenix simply draws over it when it starts. At boot it
 * runs in the background from S05, seconds before /etc/init.d/S31local.sh
 * starts phoenix; should phoenix be up by the time the picture is ready, it
 * is not shown, so the two never draw at the same time.
 *
 * The picture: dsomod's mark and wordmark (brand.c, brand_art.h; made from
 * the SVG artwork by scripts/brand/mkbrand.py, docs/BRAND.md) in the
 * active theme's colours (uitheme.c), the tagline with the version, and
 * the status at the bottom. fb_flush() dithers it for the RGB565 screen.
 * Docs: docs/SPLASH.md.
 */
#include "dsomod.h"
#include "ui.h"
#include "brand.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define SPLASH_KEY "SPLASH"
#define SAFEBOOT_FLAG "/tmp/dsomod-safeboot"    /* safe mode, made by S04dsomod-boot.sh: its reason */

static long now_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000L + t.tv_nsec / 1000;
}

/* SPLASH=1|0 in dsomod.conf; every other line stays as it is */
static int set_key(int on)
{
    FILE *f = fopen(MAIN_CONF, "r");
    char tmp[128], line[512];
    snprintf(tmp, sizeof tmp, "%s.tmp", MAIN_CONF);
    FILE *o = fopen(tmp, "w");
    if (!o) { if (f) fclose(f); return -1; }
    int done = 0;
    while (f && fgets(line, sizeof line, f)) {
        const char *s = line;
        while (*s == ' ' || *s == '\t') s++;
        if (!strncmp(s, SPLASH_KEY "=", sizeof SPLASH_KEY)) {
            if (!done) fprintf(o, SPLASH_KEY "=%d\n", on);
            done = 1;
            continue;
        }
        fputs(line, o);
    }
    if (f) fclose(f);
    if (!done) fprintf(o, "\n# boot splash (dsomod splash on|off; docs/SPLASH.md)\n" SPLASH_KEY "=%d\n", on);
    if (fclose(o) || rename(tmp, MAIN_CONF)) { unlink(tmp); return -1; }
    sync();
    return 0;
}

static int splash_on(void)
{
    conf_t c = {0};
    conf_load(&c, MAIN_CONF);
    return conf_int(&c, SPLASH_KEY, 1) != 0;
}

/* cut s (UTF-8, a buffer of sz bytes) until it is at most w pixels wide in
 * UI15, ending in an ellipsis */
static void fit(char *s, size_t sz, int w)
{
    if (fb_atext_w(DFACE_UI15, s) <= w) return;
    char t[160];
    int n = (int)strlen(s), m = (int)(sz < sizeof t ? sz : sizeof t) - 4;
    while (n > 0) {
        do n--; while (n > 0 && ((unsigned char)s[n] & 0xc0) == 0x80);
        snprintf(t, sizeof t, "%.*s\xe2\x80\xa6", n < m ? n : m, s);
        if (fb_atext_w(DFACE_UI15, t) <= w) break;
    }
    memcpy(s, n > 0 ? t : "", n > 0 ? strlen(t) + 1 : 1);
}

void splash_draw(fb_t *fb, const char *status)
{
    const uitheme_t *t = ui_theme();
    const uint32_t *c = t->c;
    int W = fb->w, H = fb->h;
    fb_vgrad(fb, 0, 0, W, H, c[TC_BG], c[TC_BG2]);

    char v[64];
    snprintf(v, sizeof v, "custom firmware for DSO2000  \xc2\xb7  %s", DSOMOD_VERSION);
    uint32_t dim = ui_readable(c[TC_TEXT_DIM], c[TC_BG]);
    if (!brand_splash_art(fb)) {
        /* the tagline under the wordmark, where the artwork leaves room */
        int wx, tb;
        brand_art_geometry(&wx, NULL, &tb, NULL, NULL);
        fb_atext(fb, DFACE_UI15, (W - 800) / 2 + wx + 3, (H - 480) / 2 + tb, v, dim);
    } else {
        /* a screen smaller than the artwork: the small mark and the word */
        int s = BRAND_MARK_SMALL_PX, ww = fb_atext_w(DFACE_UI28, "dsomod");
        int x = (W - s - 10 - ww) / 2, y = H / 2 - s - 10;
        brand_mark_small(fb, x, y);
        fb_atext(fb, DFACE_UI28, x + s + 10, y + s - 3, "dsomod", c[TC_TEXT]);
        fb_atext(fb, DFACE_UI15, (W - fb_atext_w(DFACE_UI15, v)) / 2, y + s + 30, v, dim);
    }

    /* the status: one or two lines ('\n'), each centred and cut to fit */
    if (status && *status) {
        char l[2][160];
        int n = 0;
        for (const char *p = status; *p && n < 2; n++) {
            size_t k = strcspn(p, "\n");
            snprintf(l[n], sizeof l[n], "%.*s", (int)(k < sizeof l[n] ? k : sizeof l[n] - 1), p);
            p += k + (p[k] == '\n');
        }
        for (int i = 0; i < n; i++) {
            fit(l[i], sizeof l[i], W - 40);
            int sw = fb_atext_w(DFACE_UI15, l[i]);
            uint32_t col = i == 0 && !strncmp(status, "SAFE MODE", 9) ? ui_readable(t->warn, c[TC_BG2])
                                                                      : ui_readable(c[TC_TEXT_DIM], c[TC_BG2]);
            fb_atext(fb, DFACE_UI15, (W - sw) / 2, H - 36 - (n - 1 - i) * 22, l[i], col);
        }
    }
}

/* draw once and leave: nothing is held open */
static int draw_once(const char *status, int quiet)
{
    long t0 = now_us();
    fb_t fb;
    memset(&fb, 0, sizeof fb);
    if (fb_open(&fb, getenv("DSOMOD_FB") ? getenv("DSOMOD_FB") : "/dev/fb0")) {
        if (!quiet) fprintf(stderr, "splash: no framebuffer: %s\n", strerror(errno));
        return 1;
    }
    splash_draw(&fb, status);
    /* at boot: phoenix may have come up while this drew; its screen wins */
    if (quiet && phoenix_pid()) { fb_close(&fb); return 0; }
    fb_flush(&fb);
    fb_close(&fb);          /* the picture stays in the framebuffer */
    printf("dsomod-splash: drawn in %ld ms (theme %s)\n", (now_us() - t0 + 500) / 1000, ui_theme()->id);
    return 0;
}

int cmd_splash(int argc, char **argv)
{
    const char *sub = argc > 1 ? argv[1] : "status";
    if (!strcmp(sub, "status")) { puts(splash_on() ? "on" : "off"); return 0; }
    if (!strcmp(sub, "on") || !strcmp(sub, "off")) {
        if (set_key(!strcmp(sub, "on"))) { fprintf(stderr, "splash: cannot write %s\n", MAIN_CONF); return 1; }
        printf("boot splash %s\n", sub);
        return 0;
    }
    if (!strcmp(sub, "boot")) {
        alarm(5);                       /* never hold up rcS: SIGALRM ends it */
        if (!splash_on() || phoenix_pid()) return 0;
        /* safe mode (S04dsomod-boot.sh): its reason, the first line of the flag file */
        char why[128] = "", st[256];
        FILE *f = fopen(SAFEBOOT_FLAG, "r");
        if (f) {
            if (!fgets(why, sizeof why, f)) why[0] = 0;
            fclose(f);
            why[strcspn(why, "\r\n")] = 0;
            snprintf(st, sizeof st, "SAFE MODE: %.60s\nPower-cycle for a normal start, or: dsomod safe off", why);
            return draw_once(st, 1);
        }
        return draw_once("Starting the oscilloscope\xe2\x80\xa6", 1);
    }
    if (!strcmp(sub, "show")) {
        if (phoenix_pid()) { fprintf(stderr, "splash: phoenix is running (dsomod phoenix-stop first)\n"); return 1; }
        return draw_once(argc > 2 ? argv[2] : "Starting the oscilloscope\xe2\x80\xa6", 0);
    }
    fprintf(stderr, "usage: dsomod splash [status] | on | off | boot | show [TEXT]\n");
    return 2;
}
