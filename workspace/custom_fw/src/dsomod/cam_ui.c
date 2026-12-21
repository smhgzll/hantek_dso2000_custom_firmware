/* cam_ui.c - the camera's screen (cam_job.c, docs/CAMERA.md): the picture at
 * the left over the whole height, the soft keys at the right. The bar at the
 * top and the message at the bottom lie over the picture for some seconds.
 * Only drawing; tests/cam/ui_render.c makes pictures of it on a PC. */
#define MUI_SHORT
#include "cam_app.h"
#include "brand.h"
#include <stdio.h>
#include <string.h>

void cui_window(const cam_view_t *v, cam_win_t *w)
{
    int x, y, lw, lh;
    memset(w, 0, sizeof *w);
    w->hole_w = PW;
    if (v->state != CS_LIVE) return;
    w->y0 = v->bar ? BAR : 0;
    w->y1 = v->msg[0] ? PH - FOOT : PH;
    if (!mui_list_box(&v->m, &x, &y, &lw, &lh)) return;
    w->hole0 = y - 1;
    w->hole1 = y + lh + 6;
    w->hole_w = x - 1 - PX;
}

static void bar(const cam_view_t *v)
{
    char b[24];
    fb_vgrad(&g_fb, 0, 0, MX, BAR, ui_mix(K(TC_PANEL_HI), K(TC_PANEL), 60), K(TC_PANEL));
    fb_fill(&g_fb, 0, BAR - 1, MX, 1, K(TC_ACCENT));
    brand_mark_small(&g_fb, 12, (BAR - BRAND_MARK_SMALL_PX) / 2);
    int x = 20 + BRAND_MARK_SMALL_PX;
    x += text(DFACE_UI25, x, 28, "Camera", K(TC_TEXT)) + 12;
    if (v->usb.there) text(DFACE_UI15, x, 27, v->usb.name, dim());
    if (v->state != CS_LIVE) return;
    x = MX - 12;
    x -= pill(x, 9, v->frozen ? "FROZEN" : "LIVE", K(v->frozen ? TC_STOP : TC_RUN), 1) + 6;
    if (v->zoom > 1) { snprintf(b, sizeof b, "%dx", v->zoom); x -= pill(x, 9, b, K(TC_ACCENT), 1) + 6; }
    if (v->frozen || v->fps <= 0) return;
    snprintf(b, sizeof b, "%.*f/s", v->fps < 9.95 ? 1 : 0, v->fps);
    text_r(DFACE_UI15, x - 4, 27, b, dim());
}

static void foot(const cam_view_t *v)
{
    static const int KIND[4] = { TC_TEXT_DIM, TC_RUN, TC_CH1, TC_STOP };
    if (!v->msg[0]) return;
    int y = PH - FOOT;
    fb_fill(&g_fb, 0, y, MX, FOOT, K(TC_PANEL));
    fb_fill(&g_fb, 0, y, MX, 1, K(TC_GRID));
    fb_fill(&g_fb, 0, y + 1, 5, FOOT - 1, K(KIND[v->msg_kind & 3]));
    text(fb_atext_w(DFACE_UI18, v->msg) > CW ? DFACE_UI14 : DFACE_UI18, PX + 2, y + 23, v->msg, K(TC_TEXT));
}

/* what to do when there is no picture */
static void advice(const cam_view_t *v)
{
    char b[220];
    const char *head, *t[3] = { NULL, NULL, NULL };
    uint32_t c = ink(TC_ACCENT);
    background(BAR, 480 - BAR);
    card(CX, 60, CW, 250);
    if (v->driver < 0) {
        head = "No camera driver";
        c = ink(TC_STOP);
        t[0] = "The camera needs dsomod's network kernel and its modules (the dsomod package 0.15.0 or later, and the kernel package).";
    } else if (v->state == CS_START) {
        head = "Starting the camera\xe2\x80\xa6";
        t[0] = v->why[0] ? v->why : "This takes a few seconds.";
    } else if (v->state == CS_FAIL) {
        head = "The camera does not work";
        c = ink(TC_STOP);
        t[0] = v->why;
        t[1] = "Pull it out and plug it in again to try once more.";
        t[2] = "What happened is kept in " CAM_LAST ".";
    } else if (v->usb.other) {
        head = "No camera yet";
        snprintf(b, sizeof b, "The front USB port has something else in it: %s (%04x:%04x).", v->usb.name, v->usb.vid, v->usb.pid);
        t[0] = b;
        t[1] = "Take it out and plug in the camera. The network comes back when you plug its adapter in again.";
    } else if (v->why[0]) {
        head = "The camera does not answer";
        c = ink(TC_STOP);
        t[0] = v->why;
        t[1] = "If that does not help, plug it into a USB hub with its own power supply, and the hub into the scope.";
        t[2] = "What happened is kept in " CAM_LAST ".";
    } else {
        head = "Plug in the camera";
        t[0] = "Plug the USB camera into the front USB port. The picture comes by itself after a few seconds.";
        t[1] = "Any camera works that needs no driver of its own on a PC and has Motion-JPEG pictures.";
    }
    text(DFACE_UI25, CX + 22, 104, head, c);
    int y = 142;
    for (int i = 0; i < 3; i++) if (t[i]) y = text_wrap(DFACE_UI18, CX + 22, y, CW - 44, 25, 4, t[i], i ? dim() : K(TC_TEXT)) + 14;
}

void cui_bar(const cam_view_t *v)
{
    mui_begin();
    bar(v);
    fb_flush_part(&g_fb, 0, 0, MX, BAR);
}

void cui_draw(const cam_view_t *v)
{
    int x, y, w, h;
    mui_begin();
    if (v->state != CS_LIVE) {
        advice(v);
        bar(v);
        foot(v);
        menu(&v->m);
        fb_flush(&g_fb);
        return;
    }
    background(0, 480);                                      /* (what is under the picture does not reach the LCD) */
    if (v->bar) bar(v);
    foot(v);
    menu(&v->m);
    fb_flush_part(&g_fb, 0, 0, PX, 480);
    fb_flush_part(&g_fb, PX + PW, 0, 800 - PX - PW, 480);
    if (v->bar) fb_flush_part(&g_fb, PX, 0, PW, BAR);
    if (v->msg[0]) fb_flush_part(&g_fb, PX, PH - FOOT, PW, FOOT);
    if (mui_list_box(&v->m, &x, &y, &w, &h)) fb_flush_part(&g_fb, x - 1, y - 1, w + 6, h + 7);
}

void cui_spots(mouse_t *m, const cam_view_t *v)
{
    if (v->state == CS_LIVE) mouse_spot(m, PX, 0, PW, PH, MS_CAM_PIC);
    mui_menu_spots(m, &v->m);
}
