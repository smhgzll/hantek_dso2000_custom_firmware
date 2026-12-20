/* make test-mouse: the mouse pointer (docs/USB_INPUT.md) without a scope.
 * The daemon (ptrd.c), the programs' side (mouse.c) and phoenix's (pptr.c) run
 * in this one program on a framebuffer that is a file. Checked: whatever is
 * painted in whatever order, the pointer is on top and leaves nothing behind;
 * who gets a click; which key a place of phoenix's screen presses. */
#define _GNU_SOURCE
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <linux/fb.h>
#include <linux/input.h>

#define FW 800
#define FH 480
static int fake_ioctl(int fd, unsigned long req, void *arg)
{
    (void)fd;
    if (req == FBIOGET_VSCREENINFO) { struct fb_var_screeninfo *v = arg; memset(v, 0, sizeof *v); v->xres = FW; v->yres = FH; v->bits_per_pixel = 16; }
    if (req == FBIOGET_FSCREENINFO) { struct fb_fix_screeninfo *f = arg; memset(f, 0, sizeof *f); f->line_length = FW * 2; }
    return 0;
}

/* two of the three in this file, for what is static in them */
#include "../../src/dsomod/dsomod.h"
#include "../../src/dsomod/mouse.h"
#define ioctl(fd, req, arg) fake_ioctl(fd, req, arg)
#define g_fb d_fb
#include "../../src/dsomod/ptrd.c"
#undef ioctl
#undef g_fb
#define g_fb p_fb
#define SYS_mmap2 SYS_mmap                       /* (offset 0 only) */
#include "../../src/dsomod/pptr.c"
#undef g_fb

/* what the three want from the rest */
void klog(const char *fmt, ...) { (void)fmt; }
static const char *const KEY[] = { "menu", "f1", "f2", "f3", "f4", "f5", "page", "run", "ch1", "ch2", "wavegen", "horizontal", "trigger", "hpos.push", "multi.push",
                                   "multi+", "multi-", "ch1scale+", "ch1scale-", "tbase+", "tbase-", "level+", "level-", "hpos+", "hpos-", "ch2scale+", "ch2scale-" };
int panel_key_code(const char *n)
{
    for (int i = 0; i < (int)(sizeof KEY / sizeof *KEY); i++) if (!strcmp(n, KEY[i])) return i + 1;
    printf("FAIL  no key \"%s\"\n", n);
    exit(1);
}
int phook_in_phoenix(void) { return 1; }
int povl_api_ok(void) { return 1; }
int povl_main(const void *plot) { (void)plot; return 1; }
static int win[4][4], nwin, rows;
int pui_windows(int (*r)[4], int max, int *rw) { *rw = rows; int n = nwin < max ? nwin : max; memcpy(r, win, sizeof win[0] * (size_t)n); return n; }
int pui_cards(void) { return 0; }

static int bad;
static void ok(int c, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    printf(c ? "ok    " : "FAIL  ");
    vprintf(fmt, ap);
    printf("\n");
    va_end(ap);
    bad += !c;
}
static char said[200];
static void press(int code, int down) { snprintf(said + strlen(said), sizeof said - strlen(said), "%s%c ", KEY[code - 1], down ? '+' : '-'); }
static void step(int code) { snprintf(said + strlen(said), sizeof said - strlen(said), "%s ", KEY[code - 1]); }
static void to(int x, int y) { ptrd_place(x * 65535 / (FW - 1), y * 65535 / (FH - 1)); ptrd_sync(); }
static void key_is(int x, int y, const char *click, const char *up, const char *right)
{
    said[0] = 0;
    to(x, y);
    ptrd_button(PTR_LEFT, 1); ptrd_button(PTR_LEFT, 0);
    ok(!strcmp(said, click), "click at %d,%d: %s", x, y, said[0] ? said : "nothing");
    said[0] = 0;
    ptrd_wheel(1, 0);
    while (ptrd_timeout() >= 0 && said[0] == 0 && g_nq) ptrd_tick();
    ok(!strcmp(said, up), "wheel at %d,%d: %s", x, y, said[0] ? said : "nothing");
    said[0] = 0;
    ptrd_button(PTR_RIGHT, 1); ptrd_button(PTR_RIGHT, 0);
    ok(!strcmp(said, right), "right button at %d,%d: %s", x, y, said[0] ? said : "nothing");
}
static void turns(void)                          /* the daemon's loop */
{
    for (int i = 0; i < 4; i++) {
        struct pollfd pf[PTRD_FDS];
        int n = ptrd_polls(pf);
        poll(pf, (nfds_t)n, 5);
        ptrd_polled(pf, n);
    }
}

/* ------------------------------------------------------------ pixels */
#define PX 15                                    /* phoenix's wave area on the LCD */
#define PY 31
#define PW 770
#define PH 400
static uint16_t lcd[FW * FH], frame[PW * PH], was[PW * PH];       /* what the LCD should show without the pointer; the plot's frame */
static unsigned seed = 1;
static int rnd(int n) { seed = seed * 1103515245u + 12345; return (int)((seed >> 16) % (unsigned)n); }

static int compare(const uint16_t *fb, int on)   /* pixels that are wrong */
{
    int n = 0;
    for (int y = 0; y < FH; y++) for (int x = 0; x < FW; x++) {
        int i = x - P->x, j = y - P->y, k = on && i >= 0 && i < PTR_W && j >= 0 && j < PTR_H ? ptr_shape(i, j) : 0;
        n += fb[y * FW + x] != (k ? P->col[k - 1] : lcd[y * FW + x]);
    }
    return n;
}

static void pixels(void)
{
    int fd = open(PTR_FB, O_RDWR);
    uint16_t *fb = mmap(NULL, sizeof lcd, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    static uint8_t plot[0x100];
    uint16_t *pix = frame;
    *(int *)(void *)(plot + PLOT_W) = PW; *(int *)(void *)(plot + PLOT_H) = PH;
    memcpy(plot + PLOT_PIX, &pix, sizeof pix);
    for (int i = 0; i < FW * FH; i++) lcd[i] = fb[i] = (uint16_t)rnd(65536);
    for (int i = 0; i < PW * PH; i++) frame[i] = (uint16_t)rnd(65536);
    int wrong = 0, changed = 0, gone = 0, copies = 0, n = 4000;
    for (int t = 0; t < n; t++) {
        int what = rnd(10);
        if (what < 4) to(rnd(FW), rnd(FH));
        else if (what == 4) { if (rnd(8)) to(P->x + rnd(7) - 3, P->y + rnd(7) - 3); else hide(); }
        else if (what < 8) {                     /* phoenix copies a part of the wave area, or two */
            if (rnd(2)) for (int i = 0; i < 2000; i++) frame[rnd(PW * PH)] = (uint16_t)rnd(65536);
            int cut = rnd(3) ? PW : 200 + rnd(400), s[4] = { PX, PY, PW, PH };
            for (int part = 0; part < 2; part++) {
                int d[4] = { part ? PX + cut : PX, part ? PY + 60 : PY, part ? PW - cut : cut, part ? 200 : PH };
                if (d[2] <= 0) continue;
                memcpy(was, frame, sizeof was);
                void *h = pptr_copy(plot, d, s);
                for (int y = 0; y < d[3]; y++)   /* anolis_wave_plot_get_canvas_pixcels_rgb565 */
                    memcpy(fb + (d[1] + y) * FW + d[0], frame + (d[1] + y - s[1]) * s[2] + d[0] - s[0], (size_t)d[2] * 2);
                if (P->on) {                     /* never on the LCD without it */
                    int i = 5, j = 10;
                    if (P->x + i >= d[0] && P->x + i < d[0] + d[2] && P->y + j >= d[1] && P->y + j < d[1] + d[3]) { copies++; gone += fb[(P->y + j) * FW + P->x + i] != P->col[1]; }
                }
                pptr_copied(h, plot, d, s);
                changed += memcmp(was, frame, sizeof was) != 0;
                for (int y = 0; y < d[3]; y++) memcpy(lcd + (d[1] + y) * FW + d[0], frame + (d[1] + y - PY) * PW + d[0] - PX, (size_t)d[2] * 2);
            }
        } else if (what == 8) {                  /* phoenix paints a window */
            int w = 1 + rnd(300), h = 1 + rnd(200), x = rnd(FW - w), y = rnd(FH - h);
            void *p = pptr_update(), *q = rnd(2) ? pptr_update() : NULL;
            for (int j = y; j < y + h; j++) for (int i = x; i < x + w; i++) lcd[j * FW + i] = fb[j * FW + i] = (uint16_t)rnd(65536);
            pptr_updated(q);
            pptr_updated(p);
        } else {                                 /* a screen of dsomod, line by line (fb.c) */
            int y0 = rnd(FH), h = rnd(FH - y0);
            ptr_shm_t *m = mouse_shm();
            if (!m) { ok(0, "mouse.c finds the shared memory"); return; }
            mouse_lock(m);
            for (int y = y0; y < y0 + h; y++) {
                for (int i = 0; i < FW; i++) lcd[y * FW + i] = fb[y * FW + i] = (uint16_t)rnd(65536);
                ptr_over(m, (uint8_t *)fb, y, y + 1);
            }
            mouse_unlock(m);
        }
        if (P->lock) { ok(0, "the lock is open after step %d", t); return; }
        wrong += compare(fb, P->on) != 0;
    }
    ok(!wrong, "%d movements and paintings in any order: %d with a wrong pixel", n, wrong);
    ok(!changed, "phoenix's frame is as before after each copy");
    ok(copies > 100 && !gone, "%d copies over the pointer: it was never off the LCD", copies);
    hide();
    ok(!compare(fb, 0), "taken away, it leaves nothing behind");
    munmap(fb, sizeof lcd);
    close(fd);
}

/* input.c: a device that is pulled out (here a pipe without its writer) is
 * told by poll() at once and for ever; the wait must end all the same, and the
 * other devices' keys must come */
int conf_codes(const conf_t *c, const char *key, const char *def, int *out, int max) { (void)c; (void)key; (void)def; (void)out; (void)max; return 0; }

static void pulled_out(void)
{
    input_t in;
    int p[3][2], t, c, v;
    memset(&in, 0, sizeof in);
    for (int i = 0; i < 3; i++) {
        if (pipe(p[i])) { ok(0, "pipe"); return; }
        fcntl(p[i][0], F_SETFL, O_NONBLOCK);
        in.fds[in.n] = p[i][0]; in.panel[in.n++] = i == 1;
    }
    struct input_event e = { .type = EV_KEY, .code = 30, .value = 1 };
    alarm(20);                                   /* (without the cure it never comes back) */
    ok(write(p[0][1], &e, sizeof e) == (ssize_t)sizeof e, "a key");
    close(p[0][1]);
    ok(input_raw(&in, 50, &t, &c, &v) && c == 30, "the last key of a keyboard that is pulled out");
    ok(!input_raw(&in, 50, &t, &c, &v) && in.n == 2, "then it is gone, and a wait ends");
    ok(!input_raw(&in, 0, &t, &c, &v), "also one that only looks");
    e.code = 31;
    ok(write(p[1][1], &e, sizeof e) == (ssize_t)sizeof e, "a key");
    ok(input_raw(&in, 50, &t, &c, &v) && c == 31 && in.last_panel, "the front panel is still known as the front panel");
    close(p[1][1]); close(p[2][1]);
    ok(!input_raw(&in, 50, &t, &c, &v) && !in.n && !input_raw(&in, 50, &t, &c, &v), "all of them gone");
    alarm(0);
}

int main(void)
{
    mkdir(PTR_DIR, 0755);
    int fd = open(PTR_FB, O_RDWR | O_CREAT | O_TRUNC, 0644);
    if (fd < 0 || ftruncate(fd, sizeof lcd)) { perror(PTR_FB); return 1; }
    close(fd);
    ptrd_init(0, press, step);
    ok(!pptr_update(), "no mouse: phoenix's side does nothing");
    ptrd_mice(1);
    to(400, 240);
    ok(P->on && P->x == 400 && P->y == 240, "the pointer is at %d,%d", P->x, P->y);
    while (!pptr_update()) usleep(200000);       /* (it looks once a second) */
    pptr_updated(g_p);
    pixels();

    /* movement */
    to(400, 240);
    ptrd_move(1, 0); ptrd_sync(); ptrd_move(1, 0); ptrd_sync(); ptrd_move(1, 0); ptrd_sync(); ptrd_move(1, 0); ptrd_sync();
    ok(P->x > 401 && P->x < 405, "four counts, one by one: %d pixels", P->x - 400);
    ptrd_move(-5000, 9000); ptrd_sync();
    ok(P->x == 0 && P->y == FH - 1, "it stops at the edge: %d,%d", P->x, P->y);

    /* phoenix's keys */
    nwin = 1; win[0][2] = FW; win[0][3] = FH;
    int s[4] = { PX, PY, PW, PH }, d[4] = { PX, PY, PW, PH };
    static uint8_t plot[0x100];
    uint16_t *pix = frame;
    *(int *)(void *)(plot + PLOT_W) = PW; *(int *)(void *)(plot + PLOT_H) = PH;
    memcpy(plot + PLOT_PIX, &pix, sizeof pix);
    pptr_copied(pptr_copy(plot, d, s), plot, d, s);
    ok(P->plot[0] == PX && P->plot[1] == PY && P->plot[2] == PW && P->plot[3] == PH && P->nwin == 1, "where the wave area is");
    key_is(400, 240, "multi.push+ multi.push- ", "multi+ ", "menu+ menu- ");
    key_is(200, 15, "run+ run- ", "", "menu+ menu- ");
    key_is(300, 15, "horizontal+ horizontal- ", "tbase+ ", "menu+ menu- ");
    key_is(600, 15, "hpos.push+ hpos.push- ", "hpos+ ", "menu+ menu- ");
    key_is(700, 15, "trigger+ trigger- ", "level+ ", "menu+ menu- ");
    key_is(100, 455, "ch1+ ch1- ", "ch1scale+ ", "menu+ menu- ");
    key_is(300, 455, "ch2+ ch2- ", "ch2scale+ ", "menu+ menu- ");
    key_is(500, 455, "wavegen+ wavegen- ", "", "menu+ menu- ");
    nwin = 2; win[1][0] = 667; win[1][1] = 0; win[1][2] = 133; win[1][3] = 480;       /* a side menu */
    pptr_copied(pptr_copy(plot, d, s), plot, d, s);
    static const int Y[] = { 75, 158, 241, 324, 407, 467 };
    static const char *const K[] = { "f1+ f1- ", "f2+ f2- ", "f3+ f3- ", "f4+ f4- ", "f5+ f5- ", "page+ page- " };
    for (int i = 0; i < 6; i++) key_is(730, Y[i], K[i], "multi+ ", "menu+ menu- ");

    nwin = 3; rows = 5; win[2][0] = 487; win[2][1] = 100; win[2][2] = 180; win[2][3] = 5 * 25 + 28;       /* its open list */
    pptr_copied(pptr_copy(plot, d, s), plot, d, s);
    said[0] = 0;
    to(500, 100 + 25 * 3 + 12);
    ptrd_button(PTR_LEFT, 1); ptrd_button(PTR_LEFT, 0);
    ptrd_tick();                                 /* the knob's step: phoenix takes the value */
    int got = pptr_pick();
    ptrd_tick();
    ok(got == 2 && pptr_pick() == -1 && !g_nq && !strcmp(said, "multi+ multi.push+ multi.push- "), "a click on the third value of an open list: %s", said);
    said[0] = 0;
    to(500, 100 + 10);
    ptrd_button(PTR_LEFT, 1); ptrd_button(PTR_LEFT, 0);
    ok(pptr_pick() == -1 && !said[0], "its empty first line: nothing");
    to(730, 75);
    ptrd_button(PTR_LEFT, 1); ptrd_button(PTR_LEFT, 0);
    ok(!strcmp(said, "f1+ f1- "), "the menu beside it: %s", said);
    nwin = 2; rows = 0;
    pptr_copied(pptr_copy(plot, d, s), plot, d, s);

    /* programs: the newest one first */
    mouse_t a, b;
    ptr_ev_t e;
    int id, twice;
    ok(!mouse_open(&a, 0, 0, 800, 480, 0), "a program with the whole LCD");
    turns();
    mouse_spot(&a, 100, 100, 50, 20, 7);
    said[0] = 0;
    to(110, 110);
    ptrd_button(PTR_LEFT, 1);
    ok(mouse_read(&a, &e, &id, &twice) && e.type == PTR_DOWN && id == 7 && e.x == 110 && e.y == 110 && !twice, "gets the click in its spot");
    to(300, 300); to(310, 305);
    ok(mouse_read(&a, &e, &id, &twice) && e.type == PTR_MOVE && id == 7 && e.x == 310 && e.y == 305, "a drag belongs to the spot where it began; only the last place");
    ptrd_button(PTR_LEFT, 0);
    ok(mouse_read(&a, &e, &id, &twice) && e.type == PTR_UP && id == 7, "and its end too");
    to(110, 110);
    ptrd_button(PTR_LEFT, 1); ptrd_button(PTR_LEFT, 0); ptrd_button(PTR_LEFT, 1); ptrd_button(PTR_LEFT, 0);
    int two = 0;
    while (mouse_read(&a, &e, &id, &twice)) two += twice;
    ok(two == 1, "a double click");
    ok(!said[0], "and phoenix got no key: %s", said);
    ok(!mouse_open(&b, 0, 0, 0, 0, PTR_PLOT | PTR_NORIGHT), "a second one, in the wave area");
    turns();
    to(200, 200);
    ptrd_wheel(-2, 0);
    ok(mouse_read(&b, &e, &id, &twice) && e.type == PTR_WHEEL && e.wheel == -2 && e.x == 200 - PX && e.y == 200 - PY && !mouse_read(&a, &e, &id, &twice), "the newer one gets the wheel, from its own corner");
    ptrd_button(PTR_RIGHT, 1); ptrd_button(PTR_RIGHT, 0);
    ok(!mouse_read(&b, &e, &id, &twice) && !mouse_read(&a, &e, &id, &twice) && !strcmp(said, "menu+ menu- "), "but the right button stays the Menu key");
    to(730, 200);
    ptrd_wheel(1, 0);
    ok(!mouse_read(&b, &e, &id, &twice) && mouse_read(&a, &e, &id, &twice), "a menu over the wave area is not the wave area");
    mouse_close(&b);
    turns();
    to(200, 200);
    ptrd_wheel(1, 0);
    ok(mouse_read(&a, &e, &id, &twice) && e.type == PTR_WHEEL, "gone, the older one gets it");
    mouse_close(&a);
    turns();
    said[0] = 0;
    ptrd_button(PTR_LEFT, 1);
    ptrd_mice(0);
    ok(!strcmp(said, "multi.push+ multi.push- ") && !P->on, "the mouse pulled out with a button down: the key goes up, no pointer");
    pulled_out();
    printf(bad ? "%d FAILED\n" : "all passed\n", bad);
    return bad != 0;
}
