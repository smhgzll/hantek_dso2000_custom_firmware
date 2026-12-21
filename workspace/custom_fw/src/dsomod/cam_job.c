/* cam_job.c - Utility > Apps > Camera: a USB microscope camera on the front
 * port, live on the whole LCD (docs/CAMERA.md).
 *
 * Like the logic analyzer's screen it runs in place of phoenix (the watcher
 * starts "dsomod cam screen"; phoenix comes back when it closes), so the
 * whole processor is there for the pictures: the driver (cam.c) gives the
 * newest one, mjpeg.c turns it into pixels in memory, and it goes to the LCD
 * in one piece. A picture with an error in it is not shown as long as whole
 * ones come too.
 *
 * With one USB port the camera often stands where the WiFi adapter was, so
 * nobody can look in over the network while it runs: what the driver and the
 * pictures did goes into a log (CAM_LOG), and a copy of it into the flash. */
#include "cam_app.h"
#include "dsomod.h"
#include "mjpeg.h"
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <math.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define CAM_CONF CONF_DIR "/cam.conf"
#define CAM_LOCK "/tmp/dsomod-cam.lock"
#define CAM_CMD  "/tmp/dsomod-cam.cmd"
#define CAM_JSON "/tmp/dsomod-cam.json"
#define CAM_WEB  "/tmp/dsomod-cam.web"            /* a web page looks: its time */
#define CAM_JPG  "/tmp/dsomod-cam.jpg"

static cam_view_t V;
static cam_t C = { .fd = -1 };
static input_t g_in;
static conf_t g_main;
static volatile sig_atomic_t g_stop;
static int g_dirty = 1;                           /* 1: cui_draw(); the picture has to be put back after it */
static int g_bar_dirty;
static int g_page;
enum { P_BRIGHT, P_CONTRAST, P_COLOR, P_N };      /* computed here, for every camera: many take these settings and do nothing */
static int S_turn, S_pic[P_N], S_mains;           /* cam.conf: 0 .. 100, 50 as the camera sent it; S_mains -1: as the camera has it */
static char S_cam[12];                            /* the camera whose S_pace is known: "vid:pid" */
static int S_pace;                                /* cam_pace() */
static uint8_t *g_pix;                            /* the window, in the LCD's format */
static uint8_t *g_jpg;                            /* the last whole picture */
static size_t g_jpg_n, g_jpg_room;
static double g_cx = 0.5, g_cy = 0.5;             /* what is in the middle, of the picture's size */
static int64_t g_bar_us, g_msg_us, g_list_us;     /* until when */

static int64_t now_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000000LL + t.tv_nsec / 1000;
}

static void on_sig(int s) { (void)s; g_stop = 1; }

static void say(int kind, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void say(int kind, const char *fmt, ...)
{
    va_list a;
    va_start(a, fmt);
    vsnprintf(V.msg, sizeof V.msg, fmt, a);
    va_end(a);
    V.msg_kind = kind;
    g_msg_us = now_us() + (kind > 1 ? 8000000 : 4000000);
    g_dirty = 1;
}

static void show_bar(void)
{
    g_bar_us = now_us() + 4000000;
    if (!V.bar) { V.bar = 1; g_dirty = 1; } else g_bar_dirty = 1;
}

/* ---------------------------------------------------------- the settings */
static const char *const PIC_KEY[P_N] = { "BRIGHTNESS", "CONTRAST", "COLOR" };

static void set_load(void)
{
    conf_t c = { 0 };
    long v;
    conf_load(&c, CAM_CONF);
    S_turn = conf_int(&c, "TURN", 0) != 0;
    for (int k = 0; k < P_N; k++) { v = conf_int(&c, PIC_KEY[k], 50); S_pic[k] = v < 0 || v > 100 ? 50 : (int)v; }
    v = conf_int(&c, "FLICKER", -1);
    S_mains = v < -1 || v > 2 ? -1 : (int)v;
    snprintf(S_cam, sizeof S_cam, "%.9s", conf_get(&c, "CAMERA", ""));
    v = conf_int(&c, "PACE", -1);
    if (v < 0 || v >= CAM_PACES) S_cam[0] = 0; else S_pace = (int)v;
}

static void set_save(void)
{
    conf_t c = { 0 }, was = { 0 };
    conf_load(&was, CAM_CONF);
    conf_set_int(&c, "TURN", S_turn);
    for (int k = 0; k < P_N; k++) conf_set_int(&c, PIC_KEY[k], S_pic[k]);
    conf_set_int(&c, "FLICKER", S_mains);
    if (S_cam[0]) { conf_set(&c, "CAMERA", S_cam); conf_set_int(&c, "PACE", S_pace); }
    int same = was.n == c.n;
    for (int i = 0; same && i < c.n; i++) same = !strcmp(conf_get(&was, c.kv[i].key, "?"), c.kv[i].val);
    if (!same) conf_save(&c, CAM_CONF, "# dsomod: the camera's screen (docs/CAMERA.md); 50: as the camera sent it; PACE: how much less often CAMERA is asked for packets\n");
}

/* ----------------------------------------------------------- the picture */
static void view_of(mj_view_t *v)
{
    int step = V.w >= 2 * PW ? 2 : 1, zoom = V.zoom;          /* a large picture has more to show closer up */
    while (step > 1 && zoom > 1) { step /= 2; zoom /= 2; }
    double hw = PW / 2.0 / zoom, hh = PH / 2.0 / zoom, w = (double)V.w / step, h = (double)V.h / step;
    memset(v, 0, sizeof *v);
    v->px = g_pix;
    v->bpp = mui_fb()->bpp == 16 ? 16 : 32;
    v->stride = PW * v->bpp / 8;
    v->swap = panel_rb_swap();
    v->w = PW; v->h = PH;
    v->step = step; v->zoom = zoom; v->turn = V.turn;
    v->bright = S_pic[P_BRIGHT] - 50; v->contrast = S_pic[P_CONTRAST] - 50; v->color = S_pic[P_COLOR] - 50;
    double cx = g_cx * w, cy = g_cy * h;
    if (w <= 2 * hw) cx = w / 2; else cx = cx < hw ? hw : cx > w - hw ? w - hw : cx;
    if (h <= 2 * hh) cy = h / 2; else cy = cy < hh ? hh : cy > h - hh ? h - hh : cy;
    g_cx = cx / w; g_cy = cy / h;
    v->x0 = (int)floor(cx - hw); v->y0 = (int)floor(cy - hh);
}

static void put_rows(int y0, int y1, int w)
{
    fb_t *f = mui_fb();
    int stride = PW * f->bpp / 8;
    if (y1 > y0) fb_put(f, PX, y0, w, y1 - y0, g_pix + (size_t)y0 * stride, stride);
}

static void put_picture(void)                     /* to the LCD, all that is not covered */
{
    cam_win_t w;
    cui_window(&V, &w);
    int a = w.hole0 > w.y0 ? w.hole0 : w.y0, b = w.hole1 < w.y1 ? w.hole1 : w.y1;
    if (w.hole1 <= w.hole0 || b <= a) { put_rows(w.y0, w.y1, PW); return; }
    put_rows(w.y0, a, PW);
    put_rows(a, b, w.hole_w);
    put_rows(b, w.y1, PW);
}

/* the last whole picture again, with another part, zoom or turn */
static void again(void)
{
    mj_view_t v;
    if (!g_jpg_n) return;
    view_of(&v);
    memset(g_pix, 0, (size_t)PH * v.stride);
    mj_decode(g_jpg, g_jpg_n, &v, NULL);
    put_picture();
}

/* what the pictures did, for the log: every five seconds */
static struct {
    int64_t t0;
    unsigned got0, passed0, flagged0, shown, broken;
    uint64_t bytes0;
    int64_t dec_us, put_us, dec_max;
    unsigned long long cpu[2];                    /* idle, all */
    unsigned long irq;
} G;
static unsigned g_shown, g_broken, g_run;         /* since the camera was opened; broken ones in a row */
static int64_t g_got_us;                          /* when the last one came */

static void machine(unsigned long long cpu[2], unsigned long *irq)
{
    static char b[4096];
    unsigned long long a[8] = { 0 };
    cpu[0] = cpu[1] = 0; *irq = 0;
    if (read_file("/proc/stat", b, sizeof b) >= 0 &&
        sscanf(b, "cpu %llu %llu %llu %llu %llu %llu %llu %llu", a, a + 1, a + 2, a + 3, a + 4, a + 5, a + 6, a + 7) >= 4) {
        cpu[0] = a[3] + a[4];
        for (int i = 0; i < 8; i++) cpu[1] += a[i];
    }
    if (read_file("/proc/interrupts", b, sizeof b) < 0) return;
    char *l = strstr(b, "musb");
    if (!l) return;
    while (l > b && l[-1] != '\n') l--;
    l = strchr(l, ':');
    if (l) *irq = strtoul(l + 1, NULL, 10);
}

static void stats(int now)
{
    int64_t t = now_us();
    double s = (double)(t - G.t0) * 1e-6;
    if (G.t0 && s < (now ? 1 : 5)) return;
    unsigned long long cpu[2];
    unsigned long irq;
    machine(cpu, &irq);
    if (G.t0) {
        unsigned got = C.got - G.got0;
        cam_log("%.1f s: %u pictures (%.1f/s), %u with an error of the driver's, %u passed over; %u shown, %u broken; %.1f KB each; "
                "decoding %.1f ms (most %.1f), to the LCD %.1f ms; processor idle %.0f %%, USB interrupts %.0f/s",
                s, got, got / s, C.flagged - G.flagged0, C.passed - G.passed0, G.shown, G.broken, got ? (double)(C.bytes - G.bytes0) / got / 1024 : 0.0,
                G.shown + G.broken ? (double)G.dec_us / (G.shown + G.broken) / 1000 : 0.0, (double)G.dec_max / 1000, G.shown ? (double)G.put_us / G.shown / 1000 : 0.0,
                cpu[1] > G.cpu[1] ? 100.0 * (double)(cpu[0] - G.cpu[0]) / (double)(cpu[1] - G.cpu[1]) : 0.0, (double)(irq - G.irq) / s);
    }
    memset(&G, 0, sizeof G);
    G.t0 = t;
    G.got0 = C.got; G.passed0 = C.passed; G.flagged0 = C.flagged; G.bytes0 = C.bytes;
    G.cpu[0] = cpu[0]; G.cpu[1] = cpu[1]; G.irq = irq;
}

static void keep(const uint8_t *d, size_t n)
{
    if (n > g_jpg_room) {
        uint8_t *q = realloc(g_jpg, n + 8192);
        if (!q) return;
        g_jpg = q;
        g_jpg_room = n + 8192;
    }
    memcpy(g_jpg, d, n);
    g_jpg_n = n;
}

static int web_looks(void)
{
    struct stat st;
    return !stat(CAM_WEB, &st) && llabs((long long)(time(NULL) - st.st_mtime)) < 5;
}

static void to_file(const char *path, const void *d, size_t n)
{
    char tmp[64];
    snprintf(tmp, sizeof tmp, "%s.new", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) return;
    int bad = fwrite(d, 1, n, f) != n;
    bad |= fclose(f) != 0;
    if (bad || rename(tmp, path)) unlink(tmp);
}

/* ------------------------------------------- how often the camera is asked
 * Each of its 8000 packets a second is an interrupt, full or empty, and those
 * take the time that the pictures need. How much less often a camera can be
 * asked depends on its own buffer, and nothing says how large that is. So a
 * camera that is seen for the first time is tried: as often as it says, then
 * half as often, and so on, a few seconds each, live all the while; the pace
 * with the most whole pictures stays, the most frequent one of those that are
 * about as good, and cam.conf remembers it. When too many break later (a
 * sharper picture has more bytes), one step back. */
static struct {
    int k, trying;                                /* the pace now */
    int64_t t0;                                   /* since when it is judged; 0: from the next picture on */
    unsigned whole, broken;
    double rate[CAM_PACES];
    uint32_t last;                                /* bits: broken ones */
} P;

static int pace_to(int k)
{
    stats(1);
    if (cam_pace(k)) return -1;
    P.k = k; P.t0 = 0; P.whole = P.broken = 0; P.last = 0;
    if (C.fd < 0) return 0;
    if (cam_restart(&C)) return -1;
    memset(&G, 0, sizeof G);
    stats(1);
    g_got_us = now_us();
    return 0;
}

static void pace_keep(int k)
{
    P.trying = 0;
    S_pace = k;
    snprintf(S_cam, sizeof S_cam, "%04x:%04x", V.usb.vid & 0xffff, V.usb.pid & 0xffff);
    set_save();
}

static void pace_first(void)                      /* before the camera starts */
{
    char id[12];
    snprintf(id, sizeof id, "%04x:%04x", V.usb.vid & 0xffff, V.usb.pid & 0xffff);
    int known = !strcmp(id, S_cam);
    memset(&P, 0, sizeof P);
    if (cam_pace(known ? S_pace : 0)) return;     /* a driver without it */
    P.k = known ? S_pace : 0;
    P.trying = !known;
}

static void pace_picture(int bad)
{
    if (!P.t0) P.t0 = now_us();
    else if (bad) P.broken++;
    else P.whole++;
    P.last = P.last << 1 | (uint32_t)bad;
    if (P.trying || !P.k || __builtin_popcount(P.last & 0xfffff) < 4) return;
    cam_log("too many broken pictures: the camera is asked %d times less often than it says from now on, not %d", 1 << (P.k - 1), 1 << P.k);
    if (!pace_to(P.k - 1)) pace_keep(P.k);
}

static void pace_look(int64_t t)                  /* while it is tried */
{
    if (!P.trying) return;
    if (V.frozen) { P.t0 = 0; P.whole = P.broken = 0; return; }
    int none = t - g_got_us > 1200000 && P.k, breaks = P.k && P.broken >= 4 && P.broken * 3 > P.whole;
    double s = P.t0 ? (double)(t - P.t0) * 1e-6 : 0;
    if (!none && !breaks && s < 2.5) return;
    P.rate[P.k] = none || breaks ? 0 : P.whole / s;
    cam_log("asked %d times less often than it says: %.1f whole pictures a second, %u broken%s", 1 << P.k, P.rate[P.k], P.broken, none ? "; none comes" : breaks ? "; too many" : "");
    if (!none && !breaks && P.k + 1 < CAM_PACES) {
        if (!P.k) say(1, "The best speed for this camera is being found\xe2\x80\xa6");
        if (!pace_to(P.k + 1)) return;
    }
    int best = 0;
    for (int k = 1; k < CAM_PACES; k++) if (P.rate[k] > P.rate[best]) best = k;
    for (int k = 0; k < best; k++) if (P.rate[k] > 0.95 * P.rate[best]) best = k;     /* as good, and it has room for pictures with more bytes */
    cam_log("the pace for this camera: %d times less often than it says", 1 << best);
    if (best != P.k && pace_to(best)) { P.trying = 0; return; }
    pace_keep(best);
}

static void picture(const uint8_t *d, size_t n)
{
    static int64_t shown[8];                      /* when the last ones came */
    static int64_t web_us;
    mj_view_t v;
    mj_info_t i;
    int w, h;
    if (mj_size(d, n, &w, &h)) { g_broken++; G.broken++; g_run++; pace_picture(1); return; }
    V.w = w; V.h = h;
    int64_t t0 = now_us();
    view_of(&v);
    int r = mj_decode(d, n, &v, &i);
    int64_t t1 = now_us();
    G.dec_us += t1 - t0;
    if (t1 - t0 > G.dec_max) G.dec_max = t1 - t0;
    /* a lost packet leaves a hole of about 1000 bytes: the picture ends too early, or some are left over */
    int bad = r || i.left > 8;
    pace_picture(bad);
    if (bad) {
        g_broken++; G.broken++;
        if (g_broken <= 5) cam_log("a broken picture: %zu bytes, %d of %d blocks, %d bytes left over", n, i.good, i.mcus, i.left);
        if (r < 0 || ++g_run < 15) return;        /* nothing else comes: better than none */
    } else { g_run = 0; keep(d, n); }
    if (g_dirty) return;                          /* it is put there after the drawing */
    put_picture();
    int64_t t2 = now_us();
    G.put_us += t2 - t1;
    G.shown++;
    if (!g_shown++) { cam_log("the first picture: %d x %d, %zu bytes", w, h, n); }
    memmove(shown, shown + 1, sizeof shown - sizeof shown[0]);
    shown[7] = t2;
    double f = shown[0] && t2 - shown[0] < 8000000 ? 7e6 / (double)(t2 - shown[0]) : 0;
    if (fabs(f - V.fps) > 0.3 && V.bar) g_bar_dirty = 1;
    V.fps = f;
    if (!bad && t2 - web_us > 400000 && web_looks()) { web_us = t2; to_file(CAM_JPG, d, n); }
}

/* ------------------------------------------------------------- the camera */
static int g_place, g_tries;
static int64_t g_open_us;
static int g_dead_vid, g_dead_pid;                /* this one failed; until it is pulled out */

static void inputs(void)                          /* again: the camera's button is an input device too */
{
    input_close(&g_in);
    if (input_open(&g_in, &g_main)) return;
    input_grab(&g_in, 1);
    input_mouse(&g_in);
    g_dirty = 1;
}

static void off(void)
{
    if (C.fd < 0) return;
    stats(1);
    cam_close(&C);
    V.fps = 0;
}

static int on(void)
{
    char node[40], err[140] = "";
    if (V.driver <= 0 && cam_driver(err, sizeof err)) { V.driver = -1; V.state = CS_NONE; cam_log("%s", err); g_dirty = 1; return -1; }
    V.driver = 1;
    V.state = CS_START;
    g_dirty = 1;
    for (int k = 0; k < 40 && cam_node(node, sizeof node); k++) { if (k == 39) { snprintf(V.why, sizeof V.why, "The driver does not know this camera."); return -1; } usleep(100000); }
    if (cam_place(g_place)) cam_log("no buffer for it (place %d)", g_place);
    pace_first();
    if (cam_open(&C, node, err, sizeof err)) {
        snprintf(V.why, sizeof V.why, "%c%s.", err[0] >= 'a' && err[0] <= 'z' ? err[0] - 32 : err[0], err + 1);
        return -1;
    }
    if (S_mains >= 0) cam_mains(&C, S_mains);
    g_shown = g_broken = g_run = 0;
    memset(&G, 0, sizeof G);
    stats(1);
    g_open_us = g_got_us = now_us();
    inputs();
    return 0;
}

static void failed(int quiet)                     /* the next buffer in the controller, else that is it */
{
    off();
    if (++g_tries < CAM_PLACES) {
        g_place = (g_place + 1) % CAM_PLACES;
        cam_log("no pictures: buffer %d next", g_place);
        if (quiet) snprintf(V.why, sizeof V.why, "It sends nothing yet. Another USB buffer is tried (%d of %d).", g_tries + 1, CAM_PLACES);
        V.state = CS_START;
    } else {
        if (quiet) snprintf(V.why, sizeof V.why, "It is there and has its driver, but it sends no picture, with any of the %d USB buffers.", CAM_PLACES);
        V.state = CS_FAIL;
        g_dead_vid = V.usb.vid; g_dead_pid = V.usb.pid;
        cam_log_system();
        cam_log_keep();
    }
    g_dirty = 1;
}

/* once every 0.7 s, or at once when the camera says it is gone */
static void look(int now)
{
    static int64_t at;
    static cam_usb_t was;
    int64_t t = now_us();
    if (!now && t - at < 700000) return;
    at = t;
    cam_look(&V.usb);
    if (memcmp(&was, &V.usb, sizeof was)) {
        if (V.usb.there || V.usb.other) cam_log("on the port: %s %04x:%04x, %d Mbit/s%s", V.usb.name, V.usb.vid, V.usb.pid, V.usb.speed, V.usb.there ? "" : " (not a camera)");
        else cam_log("on the port: nothing");
        was = V.usb;
        g_dirty = 1;
    }
    if (!V.usb.there) {
        static int64_t asked;                     /* it may be there and not answer: the kernel knows */
        static int told;
        if (V.usb.other || V.state != CS_NONE) told = 0;
        else if (t - asked > 2000000) {
            int k = cam_usb_trouble();
            asked = t;
            if (k != told) {
                static const char *const T[] = { "", "What was plugged in last does not answer. Pull it out and plug it in again.", "The port's power gave way: the camera takes more than the scope can give." };
                told = k;
                snprintf(V.why, sizeof V.why, "%s", T[k]);
                if (k) { cam_log("%s", T[k]); cam_log_system(); cam_log_keep(); }
                g_dirty = 1;
            }
        }
        if (V.state == CS_NONE) return;
        off();
        cam_log("the camera is gone: %u pictures shown, %u broken", g_shown, g_broken);
        cam_log_system();
        cam_log_keep();
        V.state = CS_NONE;
        V.why[0] = 0;
        V.frozen = 0;
        g_place = g_tries = g_dead_vid = g_dead_pid = 0;
        g_dirty = 1;
        return;
    }
    if (V.state == CS_FAIL && (V.usb.vid != g_dead_vid || V.usb.pid != g_dead_pid)) V.state = CS_NONE;
}

static void live(void)
{
    const uint8_t *d = NULL;
    size_t n = 0;
    int64_t t = now_us();
    if (V.frozen && V.state == CS_LIVE) { g_got_us = t; pace_look(t); return; }       /* none is taken, so the camera is asked for none */
    int r = cam_next(&C, 50, &d, &n);
    t = now_us();
    if (r < 0) { cam_log("the camera's pictures end: %s", strerror(errno)); off(); usleep(300000); look(1); if (V.usb.there) { V.state = CS_START; g_dirty = 1; } return; }
    if (r > 0) {
        g_got_us = t;
        if (V.state != CS_LIVE) {
            if (mj_size(d, n, &V.w, &V.h)) return;
            V.state = CS_LIVE;
            V.why[0] = 0;
            g_tries = 0;
            show_bar();
            g_dirty = 1;
        }
        picture(d, n);
    } else if (t - g_got_us > 1500000 && P.k && !P.trying) {      /* with the pace that was right before */
        cam_log("no picture for %.1f s: the camera is asked as often as it says", (double)(t - g_got_us) * 1e-6);
        S_cam[0] = 0;
        if (pace_to(0)) { failed(1); return; }
        P.trying = 1;
    } else if (t - g_got_us > 3000000) {
        cam_log("no picture for %.1f s", (double)(t - g_got_us) * 1e-6);
        failed(1);
        return;
    }
    pace_look(t);
    stats(0);
    static int64_t kept;                          /* once, after a while: the log is safe if the power goes */
    if (g_shown > 20 && t - g_open_us > 15000000 && kept != g_open_us) { kept = g_open_us; cam_log_system(); cam_log_keep(); }
}

/* --------------------------------------------------------------- the keys */
enum { A_NONE, A_LIVE, A_ZOOM, A_BRIGHT, A_CONTRAST, A_COLOR, A_MAINS, A_SAVE, A_CLOSE, A_TURN, A_USB };
static const uint8_t MENU[2][MENU_ITEMS] = { { A_LIVE, A_ZOOM, A_BRIGHT, A_SAVE, A_CLOSE }, { A_CONTRAST, A_COLOR, A_MAINS, A_TURN, A_USB } };
static const char *const LABEL[] = { "", "Picture", "Zoom", "Brightness", "Contrast", "Color", "Flicker", "Save", "Close", "Turn", "To USB" };

static int pic_of(int a) { return a == A_BRIGHT ? P_BRIGHT : a == A_CONTRAST ? P_CONTRAST : a == A_COLOR ? P_COLOR : -1; }

static int choices(int a, int *cur, char t[MENU_LIST][20])
{
    int n = 0, v;
    switch (a) {
    case A_LIVE: snprintf(t[0], 20, "Live"); snprintf(t[1], 20, "Frozen"); *cur = V.frozen; return 2;
    case A_ZOOM: for (n = 0; n < 3; n++) snprintf(t[n], 20, "%dx", 1 << n); *cur = V.zoom == 4 ? 2 : V.zoom - 1; return 3;
    case A_TURN: snprintf(t[0], 20, "Off"); snprintf(t[1], 20, "180\xc2\xb0"); *cur = V.turn; return 2;
    case A_MAINS: snprintf(t[0], 20, "Off"); snprintf(t[1], 20, "50 Hz"); snprintf(t[2], 20, "60 Hz"); *cur = (v = cam_mains_now(&C)) < 0 || v > 2 ? 0 : v; return 3;
    case A_BRIGHT: case A_CONTRAST: case A_COLOR:
        for (n = 0; n < 11; n++) snprintf(t[n], 20, "%d %%", n * 10);
        *cur = (S_pic[pic_of(a)] + 5) / 10;
        return 11;
    }
    return 0;
}

static void menu_fill(void)
{
    static char t[MENU_LIST][20];
    menu_t *m = &V.m;
    int cur = 0;
    snprintf(m->title, sizeof m->title, "Camera");
    snprintf(m->page, sizeof m->page, "%s", g_page ? "2/2" : "1/2");
    if (m->sel >= 0 && V.state != CS_LIVE) m->sel = -1;
    m->nlist = 0;
    for (int i = 0; i < MENU_ITEMS; i++) {
        int a = MENU[g_page][i], n;
        memset(&m->it[i], 0, sizeof m->it[i]);
        m->it[i].on = a == A_CLOSE || a == A_USB || (V.state == CS_LIVE && (a != A_MAINS || C.mains));
        snprintf(m->it[i].label, sizeof m->it[i].label, "%s", LABEL[a]);
        if (!m->it[i].on || !(n = choices(a, &cur, t))) continue;
        snprintf(m->it[i].value, sizeof m->it[i].value, "%s", t[cur]);
        if (m->sel != i) continue;
        m->nlist = n; m->cur = cur;
        memcpy(m->list, t, sizeof m->list);
    }
}

static void choose(int a, int k)
{
    switch (a) {
    case A_BRIGHT: case A_CONTRAST: case A_COLOR: S_pic[pic_of(a)] = k * 10; again(); break;
    case A_MAINS: S_mains = k; cam_mains(&C, k); break;
    case A_LIVE: V.frozen = k; V.fps = 0; break;
    case A_ZOOM: V.zoom = 1 << k; again(); break;
    case A_TURN: V.turn = S_turn = k; again(); break;
    }
    show_bar();
    g_dirty = 1;
}

static void list_close(void) { if (V.m.sel >= 0) { V.m.sel = -1; g_dirty = 1; } }

static void save(void)
{
    char m[120];
    if (V.state != CS_LIVE || !g_jpg_n) { say(2, "No picture to save yet"); return; }
    say(cam_save(g_jpg, g_jpg_n, m, sizeof m) ? 3 : 1, "%s", m);
    cam_log("%s", m);
}

static void act(int a)
{
    char m[120];
    if (a == A_SAVE) save();
    else if (a == A_CLOSE) g_stop = 1;
    else if (a == A_USB) say(cam_to_usb(m, sizeof m) ? 2 : 1, "%s", m);
}

static void zoom(int up)
{
    if (V.state != CS_LIVE || (up ? V.zoom >= 4 : V.zoom <= 1)) { show_bar(); return; }
    V.zoom = up ? V.zoom * 2 : V.zoom / 2;
    again();
    show_bar();
    g_dirty = 1;
}

static void pan(double dx, double dy)             /* in window sizes */
{
    if (V.state != CS_LIVE) return;
    int s = V.turn ? -1 : 1;
    double sx = V.w >= 2 * PW ? (double)V.w / 2 : V.w, sy = V.w >= 2 * PW ? (double)V.h / 2 : V.h;
    g_cx += s * dx * PW / V.zoom / sx;
    g_cy += s * dy * PH / V.zoom / sy;
    again();
}

/* the front panel's codes (web.c's KEYS); a USB keyboard comes as them too (usbkeys.c) */
static void key(int code)
{
    static char t[MENU_LIST][20];
    int cur = 0;
    if (code >= 2 && code <= 6) {
        int i = code - 2, a = MENU[g_page][i], n;
        menu_fill();
        if (!V.m.it[i].on) return;
        if (!(n = choices(a, &cur, t))) { list_close(); act(a); g_dirty = 1; return; }
        if (n == 2) { list_close(); choose(a, !cur); return; }
        if (V.m.sel == i) choose(a, (cur + 1) % n);           /* pressed again: the next one */
        V.m.sel = i;
        g_list_us = now_us() + 4000000;
        g_dirty = 1;
        return;
    }
    if ((code == 45 || code == 46) && V.m.sel >= 0) {
        int a = MENU[g_page][V.m.sel], n = choices(a, &cur, t), k = cur + (code == 45 ? 1 : -1);
        if (k >= 0 && k < n) choose(a, k);
        g_list_us = now_us() + 4000000;
        return;
    }
    switch (code) {
    case 1: if (V.m.sel >= 0) list_close(); else g_stop = 1; break;           /* Menu */
    case 7: g_page ^= 1; V.m.sel = -1; g_dirty = 1; break;
    case 9: save(); break;                                                    /* Save/Recall */
    case 33: if (V.m.sel >= 0) { list_close(); break; }                       /* V0 push, Run/Stop, Single */
        /* fall through */
    case 20: case 21: if (V.state == CS_LIVE) choose(A_LIVE, !V.frozen); break;
    case 45: case 46: zoom(code == 45); break;
    case 51: case 52: zoom(code == 51); break;                                /* the time base: clockwise is closer */
    case 36: if (V.zoom > 1) { V.zoom = 1; again(); } show_bar(); g_dirty = 1; break;
    case 41: case 42: pan(code == 41 ? 0.05 : -0.05, 0); break;               /* H-POS */
    case 37: case 38: case 39: case 40: pan(0, code & 1 ? -0.05 : 0.05); break;       /* V-POS */
    default: show_bar();
    }
}

static void click(void)
{
    static int x0, y0;
    static double c0, c1;
    int id = g_in.hit;
    if (g_in.ptype == PTR_WHEEL) {
        int up = g_in.pwheel > 0;
        if (id >= MS_KEY && id < MS_KEY + MENU_ITEMS && (pic_of(MENU[g_page][id - MS_KEY]) >= 0 || MENU[g_page][id - MS_KEY] == A_MAINS)) { if (V.m.sel != id - MS_KEY) key(2 + id - MS_KEY); key(up ? 46 : 45); }
        else if (V.m.sel >= 0) key(up ? 46 : 45);
        else if (id == MS_CAM_PIC) zoom(up);
        return;
    }
    if (id == MS_CAM_PIC) {
        if (g_in.ptype == PTR_DOWN && g_in.ptwice) { key(36); return; }
        if (g_in.ptype == PTR_DOWN) { x0 = g_in.px; y0 = g_in.py; c0 = g_cx; c1 = g_cy; show_bar(); return; }
        if (g_in.ptype != PTR_MOVE || V.zoom < 2) return;
        g_cx = c0; g_cy = c1;                     /* the picture follows the hand */
        pan((double)(x0 - g_in.px) / PW, (double)(y0 - g_in.py) / PH);
        return;
    }
    if (g_in.ptype != PTR_DOWN) return;
    if (id == MS_PAGE) key(7);
    else if (id == MS_OUT) list_close();
    else if (id >= MS_LIST && id < MS_LIST + MENU_LIST && V.m.sel >= 0) { choose(MENU[g_page][V.m.sel], id - MS_LIST); list_close(); }
    else if (id >= MS_KEY && V.m.sel == id - MS_KEY) list_close();
    else if (id >= MS_KEY && id < MS_KEY + MENU_ITEMS) key(2 + id - MS_KEY);
}

static void keys(int ms)
{
    int raw = 0, k;
    for (int n = 0; n < 24 && (k = input_wait(&g_in, n ? 0 : ms, &raw)) != K_NONE; n++) {
        if (k == K_PTR) click();
        else if (g_in.last_panel) key(raw);
        else if (raw == KEY_CAMERA) save();       /* the button on its cable */
        else if (k == K_BACK) key(1);             /* the mouse's right button; a keyboard that usbkeys leaves alone */
        else if (k == K_UP) key(46);
        else if (k == K_DOWN) key(45);
    }
}

/* ----------------------------------------------------------- the web page */
static const char *const TELL[] = { "freeze", "live", "save", "zoom1", "zoom2", "zoom4", "turn", "close" };
static void commands(void)
{
    static int64_t at, js;
    char b[256];
    int64_t t = now_us();
    if (t - at < 150000) return;
    at = t;
    if (file_exists(CAM_CMD) && !rename(CAM_CMD, CAM_CMD ".now")) {
        if (read_file(CAM_CMD ".now", b, sizeof b) > 0)
            for (char *w = strtok(b, " \n"); w; w = strtok(NULL, " \n")) {
                if (!strcmp(w, "close")) g_stop = 1;
                else if (!strcmp(w, "save")) save();
                else if (V.state != CS_LIVE) continue;
                else if (!strcmp(w, "freeze")) choose(A_LIVE, 1);
                else if (!strcmp(w, "live")) choose(A_LIVE, 0);
                else if (!strcmp(w, "turn")) choose(A_TURN, !V.turn);
                else if (!strncmp(w, "zoom", 4)) choose(A_ZOOM, w[4] == '4' ? 2 : w[4] == '2');
            }
        unlink(CAM_CMD ".now");
    }
    if (t - js < 1000000) return;
    js = t;
    static const char *const ST[] = { "none", "start", "live", "fail" };
    static char last[512];
    char j[512], name[48], msg[160];
    snprintf(name, sizeof name, "%.47s", V.usb.there ? V.usb.name : "");
    snprintf(msg, sizeof msg, "%.159s", V.state == CS_LIVE ? V.msg : V.why);
    for (char *q = name; *q; q++) if (*q == '"' || *q == '\\' || (unsigned char)*q < 32) *q = ' ';
    for (char *q = msg; *q; q++) if (*q == '"' || *q == '\\' || (unsigned char)*q < 32) *q = ' ';
    snprintf(j, sizeof j, "\"state\":\"%s\",\"name\":\"%s\",\"w\":%d,\"h\":%d,\"fps\":%.1f,\"frozen\":%d,\"zoom\":%d,\"turn\":%d,\"message\":\"%s\"",
             ST[V.state], name, V.w, V.h, V.fps, V.frozen, V.zoom, V.turn, msg);
    if (strcmp(j, last)) { snprintf(last, sizeof last, "%s", j); to_file(CAM_JSON, j, strlen(j)); }
}

/* -------------------------------------------------------------- the screen */
static int screen(void)
{
    const char *who = NULL;
    signal(SIGINT, on_sig);
    signal(SIGTERM, on_sig);
    signal(SIGHUP, SIG_IGN);
    int lk = open(CAM_LOCK, O_CREAT | O_RDWR | O_CLOEXEC, 0644);
    if (lk < 0 || flock(lk, LOCK_EX | LOCK_NB)) { fprintf(stderr, "the camera's screen is open already\n"); return 1; }
    char pid[16];
    int pn = snprintf(pid, sizeof pid, "%d\n", (int)getpid());
    if (ftruncate(lk, 0) || pwrite(lk, pid, (size_t)pn, 0) != pn) {}
    conf_load(&g_main, MAIN_CONF);
    set_load();
    V.zoom = 1;
    V.turn = S_turn;
    V.m.sel = -1;
    cam_log("dsomod " DSOMOD_VERSION ": the camera's screen opens");
    view_take(VIEW_CAM);
    if ((who = view_wait(VIEW_CAM, VIEW_WAIT_MS))) cam_log("%s is still closing", who);
    phoenix_stop();
    g_pix = calloc(PW * PH, 4);
    if (!g_pix || mui_open()) { fprintf(stderr, "camera: no screen\n"); phoenix_start(); return 1; }
    mui_status("Camera\xe2\x80\xa6");
    if (input_open(&g_in, &g_main)) { fprintf(stderr, "camera: no input devices\n"); mui_close(); phoenix_start(); return 1; }
    input_grab(&g_in, 1);
    input_mouse(&g_in);
    input_settle(&g_in, 3000);
    klog("camera screen opened");
    char err[100];
    V.driver = cam_driver(err, sizeof err) ? -1 : 1;          /* before the camera comes: it is there sooner then */
    cam_place(0);
    look(1);
    while (!g_stop) {
        int64_t t = now_us();
        if (V.msg[0] && t > g_msg_us) { V.msg[0] = 0; g_dirty = 1; }
        if (V.m.sel >= 0 && t > g_list_us) list_close();
        if (V.bar && t > g_bar_us && V.state == CS_LIVE && !input_mouse_there(&g_in)) { V.bar = 0; g_dirty = 1; }
        if (V.state != CS_LIVE) V.bar = 1;
        look(0);
        if (V.driver > 0 && V.usb.there && C.fd < 0 && V.state != CS_FAIL) {
            menu_fill();
            V.state = CS_START;
            cui_draw(&V);
            if (on()) { if (V.driver > 0) { cam_log("%s", V.why); failed(0); } }
        }
        if (g_dirty) {
            int live_now = V.state == CS_LIVE;
            menu_fill();
            input_spots(&g_in);
            if (g_in.mouse) cui_spots(g_in.mouse, &V);
            cui_draw(&V);
            g_dirty = g_bar_dirty = 0;
            if (live_now) put_picture();
        } else if (g_bar_dirty && V.bar) { cui_bar(&V); g_bar_dirty = 0; }
        if (C.fd >= 0) live();
        keys(C.fd >= 0 ? (V.frozen ? 20 : 0) : 100);
        commands();
    }
    off();
    cam_log("closed: %u pictures shown, %u broken", g_shown, g_broken);
    cam_log_system();
    cam_log_keep();
    set_save();
    mui_status("Back to the scope\xe2\x80\xa6");
    input_close(&g_in);
    cam_driver_off();
    mui_close();
    unlink(CAM_JSON); unlink(CAM_JPG); unlink(CAM_WEB); unlink(CAM_CMD);
    klog("camera screen closed");
    phoenix_start();
    if (ftruncate(lk, 0)) {}
    close(lk);
    return 0;
}

/* the screen in a process of its own: when it dies, phoenix comes back all the same */
static int guard(void)
{
    signal(SIGHUP, SIG_IGN);
    pid_t p = fork();
    if (p < 0) return 1;
    if (!p) _exit(screen());
    int st = 0;
    while (waitpid(p, &st, 0) < 0 && errno == EINTR) {}
    if (!WIFSIGNALED(st)) return WEXITSTATUS(st);
    cam_log("the camera's screen died of signal %d", WTERMSIG(st));
    cam_log_system();
    cam_log_keep();
    klog("camera screen: signal %d", WTERMSIG(st));
    cam_driver_off();
    phoenix_start();
    return 1;
}

static int job_pid(void)
{
    char b[16] = "";
    int fd = open(CAM_LOCK, O_RDWR | O_CLOEXEC);
    if (fd < 0) return 0;
    int busy = flock(fd, LOCK_EX | LOCK_NB) && errno == EWOULDBLOCK;
    ssize_t n = busy ? read(fd, b, sizeof b - 1) : 0;
    close(fd);
    return n > 0 ? atoi(b) : 0;
}

int cam_busy(void) { return job_pid() > 1; }
void cam_stop(void) { int p = job_pid(); if (p > 1) kill(p, SIGTERM); }

int cam_tell(const char *what, char *msg, size_t ml)
{
    for (size_t i = 0; i < sizeof TELL / sizeof TELL[0]; i++) {
        if (strcmp(what, TELL[i])) continue;
        if (!cam_busy()) { snprintf(msg, ml, "the camera's screen is not open"); return 1; }
        FILE *f = fopen(CAM_CMD, "a");
        if (!f) { snprintf(msg, ml, "%s", strerror(errno)); return 1; }
        fprintf(f, "%s\n", what);
        return fclose(f) != 0;
    }
    snprintf(msg, ml, "freeze, live, save, zoom1, zoom2, zoom4, turn or close");
    return 2;
}

static int saved_name(const char *n)
{
    return strlen(n) == 11 && !strncmp(n, "cam_", 4) && strspn(n + 4, "0123456789") == 3 && !strcmp(n + 7, ".jpg");
}

char *cam_json(void)
{
    char b[512] = "";
    size_t room = 1024 + CAM_KEEP * 40, n;
    char *o = malloc(room);
    if (!o) return NULL;
    int open_ = cam_busy();
    if (open_) {
        int fd = open(CAM_WEB, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
        if (fd >= 0) { if (write(fd, "1", 1)) {} close(fd); }
        read_file(CAM_JSON, b, sizeof b);
    }
    n = (size_t)snprintf(o, room, "{\"open\":%d%s%s,\"saved\":[", open_, b[0] ? "," : "", b);
    for (int k = 1, m = 0; k < 1000 && n < room - 60; k++) {
        char p[64];
        struct stat st;
        snprintf(p, sizeof p, CAM_DIR "/cam_%03d.jpg", k);
        if (stat(p, &st)) continue;
        n += (size_t)snprintf(o + n, room - n, "%s[\"cam_%03d.jpg\",%ld]", m++ ? "," : "", k, (long)st.st_size);
    }
    snprintf(o + n, room - n, "]}");
    return o;
}

uint8_t *cam_file(const char *name, size_t *n)
{
    char p[64];
    struct stat st;
    if (name && !saved_name(name)) return NULL;
    if (name) snprintf(p, sizeof p, CAM_DIR "/%s", name); else snprintf(p, sizeof p, CAM_JPG);
    int fd = open(p, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return NULL;
    uint8_t *d = !fstat(fd, &st) && st.st_size > 0 && st.st_size < 4 << 20 ? malloc((size_t)st.st_size) : NULL;
    ssize_t r = d ? read(fd, d, (size_t)st.st_size) : -1;
    close(fd);
    if (r <= 0) { free(d); return NULL; }
    *n = (size_t)r;
    return d;
}

int cmd_cam(int argc, char **argv)
{
    const char *c = argc > 1 ? argv[1] : "status";
    char m[120] = "";
    if (!strcmp(c, "screen")) return guard();
    if (!strcmp(c, "off")) {
        cam_stop();
        for (int i = 0; i < 200 && cam_busy(); i++) usleep(50000);
        puts(cam_busy() ? "Camera: did not stop" : "Camera: closed");
        return cam_busy();
    }
    if (!strcmp(c, "status")) {
        cam_usb_t u;
        char *j = cam_json();
        cam_look(&u);
        if (u.there || u.other) printf("%s: %s %04x:%04x, %d Mbit/s\n", u.there ? "Camera" : "Not a camera", u.name, u.vid, u.pid, u.speed);
        else puts("Nothing on the USB port");
        if (j) puts(j);
        free(j);
        return 0;
    }
    if (!strcmp(c, "log")) {
        FILE *f = fopen(file_exists(CAM_LOG) ? CAM_LOG : CAM_LAST, "r");
        if (!f) { puts("Camera: no log yet"); return 1; }
        for (int k; (k = fgetc(f)) != EOF;) putchar(k);
        fclose(f);
        return 0;
    }
    if (!strcmp(c, "do") && argc > 2) {
        int r = cam_tell(argv[2], m, sizeof m);
        if (r) printf("Camera: %s\n", m);
        return r;
    }
    fprintf(stderr, "usage: dsomod cam screen | off | status | log | do freeze|live|save|zoom1|zoom2|zoom4|turn|close\n");
    return 2;
}
