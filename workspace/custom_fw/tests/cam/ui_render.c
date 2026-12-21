/* ui_render.c - host test: the camera's screen (cam_ui.c) as pictures, in one
 * theme, with a made-up picture where the camera's goes.
 *
 *   ui_render OUTDIR     writes OUTDIR/NAME.ppm for each screen
 *
 * run by "make test-cam" (the theme: $UI_THEME_ROOT at build time). */
#include "cam_app.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void ppm(const char *dir, const char *name)
{
    char p[256];
    snprintf(p, sizeof p, "%s/%s.ppm", dir, name);
    FILE *f = fopen(p, "wb");
    if (!f) { perror(p); exit(1); }
    fb_t *b = mui_fb();
    fprintf(f, "P6 %d %d 255\n", b->w, b->h);
    for (int i = 0; i < b->w * b->h; i++) { uint32_t c = b->back[i]; fputc((int)(c >> 16 & 255), f); fputc((int)(c >> 8 & 255), f); fputc((int)(c & 255), f); }
    fclose(f);
}

static void keys(menu_t *m, const char *page, const char *const t[5][2])
{
    memset(m, 0, sizeof *m);
    m->sel = -1;
    snprintf(m->title, sizeof m->title, "Camera"); snprintf(m->page, sizeof m->page, "%s", page);
    for (int i = 0; i < 5; i++) {
        if (!t[i][0]) continue;
        m->it[i].on = 1; m->it[i].action = !t[i][1][0];
        snprintf(m->it[i].label, 20, "%s", t[i][0]); snprintf(m->it[i].value, 20, "%s", t[i][1]);
    }
}

/* the camera's part of the screen: what cui_window() says nothing covers */
static void picture(const cam_view_t *v)
{
    cam_win_t w;
    fb_t *b = mui_fb();
    cui_window(v, &w);
    for (int y = w.y0; y < w.y1; y++) {
        int e = y >= w.hole0 && y < w.hole1 ? w.hole_w : PW;
        for (int x = 0; x < e; x++)
            b->back[y * b->w + PX + x] = ((x / 32 + y / 32) & 1) ? (uint32_t)(0x305030 + ((x >> 3) << 16)) : (uint32_t)(0x208040 + (y >> 3));
    }
}

int main(int argc, char **argv)
{
    static cam_view_t v;
    static const char *const P1[5][2] = { { "Picture", "Live" }, { "Zoom", "1x" }, { "Brightness", "50 %" }, { "Save", "" }, { "Close", "" } };
    static const char *const P2[5][2] = { { "Contrast", "50 %" }, { "Color", "50 %" }, { "Flicker", "50 Hz" }, { "Turn", "Off" }, { "To USB", "" } };
    if (argc < 2) return 1;
    const char *d = argv[1];
    fb_t *b = mui_fb();
    b->w = 800; b->h = 480; b->bpp = 32; b->stride = 3200;
    b->back = calloc(800 * 480, 4); b->mem = calloc(800 * 480, 4);
    mui_open();

    v.state = CS_NONE; v.zoom = 1; keys(&v.m, "1/2", P1);
    cui_draw(&v); ppm(d, "10-none");
    v.usb.other = 1; snprintf(v.usb.name, sizeof v.usb.name, "USB WiFi adapter 0bda:8179");
    cui_draw(&v); ppm(d, "11-other");
    memset(&v.usb, 0, sizeof v.usb);
    snprintf(v.why, sizeof v.why, "What was plugged in last does not answer. Pull it out and plug it in again.");
    cui_draw(&v); ppm(d, "15-noanswer");
    v.usb.there = 1; snprintf(v.usb.name, sizeof v.usb.name, "DV15 USB");
    v.state = CS_START; snprintf(v.why, sizeof v.why, "Loading the camera's driver");
    cui_draw(&v); ppm(d, "12-start");
    v.state = CS_FAIL; snprintf(v.why, sizeof v.why, "It is there and has its driver, but it sends no picture, with any of the 4 USB buffers.");
    cui_draw(&v); ppm(d, "13-fail");
    v.driver = -1; snprintf(v.why, sizeof v.why, "This kernel has no driver for cameras");
    cui_draw(&v); ppm(d, "14-nodriver");

    v.driver = 1; v.state = CS_LIVE; v.why[0] = 0; v.w = 640; v.h = 480; v.fps = 12.4; v.bar = 1;
    cui_draw(&v); picture(&v); ppm(d, "20-live-bar");
    v.bar = 0; cui_draw(&v); picture(&v); ppm(d, "21-live");
    v.bar = 1; v.frozen = 1; v.zoom = 2; keys(&v.m, "1/2", P1); snprintf(v.m.it[0].value, 20, "Frozen"); snprintf(v.m.it[1].value, 20, "2x");
    snprintf(v.msg, sizeof v.msg, "Saved in the scope: cam_012.jpg (12 of 40)"); v.msg_kind = 1;
    cui_draw(&v); picture(&v); ppm(d, "22-frozen-saved");
    v.frozen = 0; v.zoom = 1; v.bar = 0; snprintf(v.msg, sizeof v.msg, "Not saved: the scope's memory is nearly full"); v.msg_kind = 3;
    keys(&v.m, "2/2", P2); cui_draw(&v); picture(&v); ppm(d, "23-error");
    v.msg[0] = 0; v.m.sel = 2; v.m.nlist = 3; v.m.cur = 1;
    snprintf(v.m.list[0], 20, "Off"); snprintf(v.m.list[1], 20, "50 Hz"); snprintf(v.m.list[2], 20, "60 Hz");
    cui_draw(&v); picture(&v); ppm(d, "24-list");
    v.m.nlist = 11; v.m.sel = 0; v.m.cur = 5;
    for (int i = 0; i < 11; i++) snprintf(v.m.list[i], 20, "%d %%", i * 10);
    v.bar = 1; cui_draw(&v); picture(&v); ppm(d, "25-list-long");
    return 0;
}
