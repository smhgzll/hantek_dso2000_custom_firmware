/* render.c - host test: the screen savers (saver_draw.c) as pictures.
 *
 *   render OUTDIR        writes OUTDIR/NAME.ppm for each picture
 *   render time          how long a frame takes here, and how much of the screen moves
 *
 * run by "make test-saver". After each picture that grew out of small changes
 * the whole screen is drawn anew and compared: what moves must leave nothing
 * behind. */
#include "saver.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* the weather is made up here */
char *https_get(const char *h, const char *p, char *e, size_t n) { (void)h; (void)p; (void)e; (void)n; return NULL; }

static fb_t F;
static int g_bad;

static void ppm(const char *dir, const char *name)
{
    char p[256];
    int sw = panel_rb_swap();                       /* the panel's red and blue change places */
    snprintf(p, sizeof p, "%s/%s.ppm", dir, name);
    FILE *f = fopen(p, "wb");
    if (!f) { perror(p); exit(1); }
    fprintf(f, "P6 %d %d 255\n", F.w, F.h);
    for (int i = 0; i < F.w * F.h; i++) { uint32_t c = ((uint32_t *)F.mem)[i]; int hi = (int)(c >> 16 & 255), lo = (int)(c & 255); fputc(sw ? lo : hi, f); fputc((int)(c >> 8 & 255), f); fputc(sw ? hi : lo, f); }
    fclose(f);
}

static sv_now_t at(int y, int mo, int d, int wd, int h, int m, int s)
{
    sv_now_t n = { .clock = 1, .year = y, .mon = mo, .day = d, .wd = wd, .h = h, .m = m, .s = s };
    return n;
}
static void weather(sv_now_t *n, int code, int temp)
{
    static const int C[5] = { 0, 61, 2, 73, 95 };
    n->wx = 1;
    weather_t *w = &n->w;
    memset(w, 0, sizeof *w);
    snprintf(w->city, sizeof w->city, "London");
    w->temp = temp; w->feels = temp - 21; w->hum = 76; w->wind = 14; w->code = code; w->rise = 485; w->set = 953; w->n = 5; w->at = 1;
    for (int i = 0; i < 5; i++) { w->day[i].wd = (n->wd + i) % 7; w->day[i].code = i ? C[i] : code; w->day[i].hi = temp + 23 - 9 * i; w->day[i].lo = temp - 38 - 11 * i; }
}

static uint32_t g_seed = 7;
/* one saver from a moment on, for a while, then its picture */
static void shot(const char *dir, const char *name, int face, sv_now_t n, int ms0, int ms)
{
    memset(F.mem, 0x55, 800 * 480 * 4);
    n.ms = ms0;
    if (sv_open(&F, face, &n, g_seed)) { printf("%s: cannot open\n", name); g_bad = 1; return; }
    int64_t t = n.s * 1000 + ms0, t0 = t;
    int frames = 0;
    while (t < t0 + ms) {
        int w = sv_frame(&n, t - t0);
        if (w < 1) { printf("%s: a pause of %d ms\n", name, w); g_bad = 1; w = 1; }
        t += w; frames++;
        int64_t x = t;
        n.ms = (int)(x % 1000); n.s = (int)(x / 1000 % 60);
        if (x / 60000 > (t - w) / 60000) { if (++n.m > 59) { n.m = 0; n.h = (n.h + 1) % 24; } }
    }
    sv_frame(&n, t - t0);
    if (dir) ppm(dir, name);
    /* all of what was drawn has gone to the LCD */
    int sw = panel_rb_swap(), miss = 0;
    for (int i = 0; i < 800 * 480; i++) {
        uint32_t c = F.back[i] & 0xffffff, m = ((uint32_t *)F.mem)[i] & 0xffffff;
        if (sw) c = (c & 0xff00) | (c >> 16) | (c & 255) << 16;
        miss += c != m;
    }
    if (miss) { printf("%s: %d points of the picture did not go to the LCD\n", name, miss); g_bad = 1; }
    /* a clock that has run for a while looks as one that was opened just now */
    if (face == SV_DIAL || (face == SV_FLIP && n.ms > 600)) {
        uint32_t *a = malloc(800 * 480 * 4);
        memcpy(a, F.back, 800 * 480 * 4);
        sv_close();
        if (sv_open(&F, face, &n, g_seed)) g_bad = 1;
        sv_frame(&n, 0);
        int d = 0;
        for (int i = 0; i < 800 * 480; i++) d += (a[i] & 0xffffff) != (F.back[i] & 0xffffff);
        if (d) { printf("%s: %d points differ from a clock just opened\n", name, d); g_bad = 1; }
        free(a);
    }
    sv_close();
    printf("  %-18s %4d frames\n", name, frames);
}

static void measure(void)
{
    static const int WX[] = { 0, 2, 3, 65, 75, 95 };
    for (int j = 0; j < SV_N + 5; j++) {
        int f = j < SV_WEATHER ? j : j < SV_WEATHER + 6 ? SV_WEATHER : j - 5;
        sv_now_t n = at(2026, 12, 24, 4, 16, 28, 0);
        weather(&n, f == SV_WEATHER ? WX[j - SV_WEATHER] : 3, 40);
        struct timespec a, b;
        clock_gettime(CLOCK_MONOTONIC, &a);
        if (sv_open(&F, f, &n, g_seed)) continue;
        clock_gettime(CLOCK_MONOTONIC, &b);
        double open = (b.tv_sec - a.tv_sec) * 1e3 + (b.tv_nsec - a.tv_nsec) / 1e6;
        long px = 0;
        int k = 0, most = 0;
        for (int64_t t = 0; t < 58000; k++) {
            int w = sv_frame(&n, t);
            if (k) { px += sv_pixels; if (sv_pixels > most) most = sv_pixels; }
            t += w; n.s = (int)(t / 1000); n.ms = (int)(t % 1000);
        }
        clock_gettime(CLOCK_MONOTONIC, &a);
        printf("%-8s %2d opened in %6.1f ms, %5.1f frames/s, %7.0f points/s (most %6d), %6.2f ms a second\n", SV_ID[f], n.w.code, open, k / 58.0, px / 58.0, most,
               ((a.tv_sec - b.tv_sec) * 1e3 + (a.tv_nsec - b.tv_nsec) / 1e6) / 58);
        sv_close();
    }
}

int main(int argc, char **argv)
{
    if (argc < 2) return 2;
    F.w = 800; F.h = 480; F.bpp = 32; F.stride = 3200; F.fd = -1;
    F.back = calloc(800 * 480, 4); F.mem = calloc(800 * 480, 4);
    const char *d = argv[1];
    if (!strcmp(d, "time")) { measure(); return 0; }
    sv_now_t n = at(2026, 12, 24, 4, 16, 28, 40), w;
    shot(d, "flip", SV_FLIP, n, 0, 3000);
    w = n; w.s = 59; weather(&w, 2, 118);
    shot(d, "flip-early", SV_FLIP, w, 700, 420);
    shot(d, "flip-late", SV_FLIP, w, 700, 620);
    w.h12 = 1; shot(d, "flip-12", SV_FLIP, w, 0, 300);
    shot(d, "dial", SV_DIAL, n, 0, 3000);
    w = at(2026, 12, 24, 4, 10, 9, 36); weather(&w, 3, 74); shot(d, "dial-10", SV_DIAL, w, 0, 1000);
    w = n; w.h = 12; weather(&w, 0, 238); shot(d, "wx-clear", SV_WEATHER, w, 0, 3000);
    weather(&w, 2, 184); shot(d, "wx-partly", SV_WEATHER, w, 0, 3000);
    weather(&w, 65, 97); shot(d, "wx-rain", SV_WEATHER, w, 0, 3000);
    weather(&w, 95, 201); shot(d, "wx-storm", SV_WEATHER, w, 0, 3000);
    weather(&w, 75, -34); shot(d, "wx-snow", SV_WEATHER, w, 0, 3000);
    weather(&w, 45, 41); shot(d, "wx-fog", SV_WEATHER, w, 0, 3000);
    w = n; w.h = 23; weather(&w, 1, 62); w.fahr = 1; shot(d, "wx-night", SV_WEATHER, w, 0, 3000);
    w = n; snprintf(w.note, sizeof w.note, "No city is set: web page, Info tab, Screen saver"); shot(d, "wx-none", SV_WEATHER, w, 0, 2000);
    shot(d, "winter", SV_WINTER, n, 0, 12000);
    w = at(2026, 12, 31, 4, 23, 59, 30); shot(d, "winter-eve", SV_WINTER, w, 0, 9000);
    w = at(2027, 1, 1, 5, 0, 3, 0); shot(d, "winter-new", SV_WINTER, w, 0, 9000);
    shot(d, "scope", SV_SCOPE, n, 0, 3000);
    w = n; w.clock = 0; shot(d, "flip-noclock", SV_FLIP, w, 0, 1000);
    shot(d, "dial-noclock", SV_DIAL, w, 0, 1000);
    shot(d, "scope-noclock", SV_SCOPE, w, 0, 1000);
    return g_bad;
}
