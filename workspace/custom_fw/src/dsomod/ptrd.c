/* ptrd.c - dsomod usbkeys: the mouse pointer (ptr.h; docs/USB_INPUT.md).
 *
 * Draws it into the framebuffer, hides it after a while without a movement,
 * and sends clicks and the wheel to the program the place belongs to. Where
 * there is none, phoenix is on the LCD: the place decides which key of the
 * front panel is pressed (keys_at).
 */
#define _GNU_SOURCE                    /* accept4 */
#include "dsomod.h"
#include "ptrd.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <linux/fb.h>

#define HIDE_MS   8000                 /* no movement this long: it goes away */
#define NCLIENT   (PTRD_FDS - 1)
#define MENU_X    667                  /* phoenix's side menu (pui.c) */
#define TOP_H     31                   /* its status bar, and where the bottom one starts */
#define BOT_Y     431

static ptr_shm_t *P;
static uint8_t *g_fb;
static int g_debug, g_listen = -1;
static void (*g_press)(int, int), (*g_step)(int);
static struct { int fd; ptr_part_t part; int have; } C[NCLIENT];
static int g_nc;
static int g_x = 400, g_y = 240;       /* where the tip is */
static int g_rx, g_ry;                 /* 1/256 pixels left over */
static int g_dx, g_dy, g_moved;        /* this report so far */
static int g_btn;                      /* buttons that are down */
static int g_grab = -1;                /* the client (its fd) that has the drag */
static int g_held;                     /* the panel key a button holds down */
static long long g_last;               /* the last movement */
static int g_q[24], g_nq;              /* knob steps that wait for their turn; below 0: a key to press */

static long long now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000LL + t.tv_nsec / 1000000;
}

/* ------------------------------------------------------------ pixels */
static void lock(void)
{
    int me = getpid();
    for (int i = 0; !__sync_bool_compare_and_swap(&P->lock, 0, me); i++) {
        if (i > 300) { P->lock = me; return; }           /* its holder is gone */
        usleep(1000);
    }
}
static void unlock(void) { __sync_synchronize(); P->lock = 0; }

static int fb_map(void)
{
    static int failed;
    if (g_fb) return 0;
    if (!P || failed) return -1;
    struct fb_var_screeninfo v;
    struct fb_fix_screeninfo f;
    int fd = open(PTR_FB, O_RDWR | O_CLOEXEC);
    if (fd < 0) return -1;
    if (ioctl(fd, FBIOGET_VSCREENINFO, &v) || ioctl(fd, FBIOGET_FSCREENINFO, &f)) { close(fd); return -1; }
    void *m = mmap(NULL, (size_t)f.line_length * v.yres, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (m == MAP_FAILED) { failed = 1; return -1; }
    P->w = (int)v.xres; P->h = (int)v.yres; P->bytes = (int)v.bits_per_pixel / 8; P->stride = (int)f.line_length;
    /* greys (the LCD's red and blue are swapped on some units), and not the
     * ones that screens are drawn with: ptr_over() tells by the colour
     * whether a pixel was painted */
    P->col[0] = P->bytes == 2 ? 0x1082u : 0x111214u;
    P->col[1] = P->bytes == 2 ? 0xf7beu : 0xf6f7f5u;
    g_fb = m;
    return 0;
}

/* takes it off the LCD; the lock is ours */
static void off(void)
{
    if (!P->on) return;
    int b = P->bytes;
    for (int j = 0; j < PTR_H; j++)
        for (int i = 0; i < PTR_W; i++) {
            int k = ptr_shape(i, j), x = P->x + i, y = P->y + j;
            if (!k || x < 0 || x >= P->w || y < 0 || y >= P->h) continue;
            uint8_t *d = g_fb + (long)y * P->stride + x * b;
            if (ptr_get(d, b) == P->col[k - 1]) ptr_put(d, b, P->under[j * PTR_W + i]);   /* else: painted just now */
        }
    P->on = 0;
}

static void put(int x, int y)
{
    if (fb_map()) return;
    int b = P->bytes;
    lock();
    off();
    for (int j = 0; j < PTR_H; j++)
        for (int i = 0; i < PTR_W; i++) {
            int k = ptr_shape(i, j);
            if (!k || x + i >= P->w || y + j >= P->h) continue;
            uint8_t *d = g_fb + (long)(y + j) * P->stride + (x + i) * b;
            P->under[j * PTR_W + i] = ptr_get(d, b);
            ptr_put(d, b, P->col[k - 1]);
        }
    P->x = x; P->y = y;
    __sync_synchronize();
    P->on = 1;
    unlock();
}

static void hide(void)
{
    if (!P || !g_fb || !P->on) return;
    lock();
    off();
    unlock();
}

/* ------------------------------------------------------------ phoenix's keys */
typedef struct { int16_t x0, y0, x1, y1; const char *click, *up, *down; } spot_t;
/* the status bar as phoenix has it, and with a theme's cards (pui.c, LAYOUT) */
static const spot_t BAR[2][4] = {
    { { 160, 0, 238, TOP_H, "run", NULL, NULL }, { 244, 0, 340, TOP_H, "horizontal", "tbase+", "tbase-" },
      { 548, 0, 660, TOP_H, "hpos.push", "hpos+", "hpos-" }, { 664, 0, 760, TOP_H, "trigger", "level+", "level-" } },
    { { 128, 0, 200, TOP_H, "run", NULL, NULL }, { 202, 0, 282, TOP_H, "horizontal", "tbase+", "tbase-" },
      { 450, 0, 556, TOP_H, "hpos.push", "hpos+", "hpos-" }, { 558, 0, 656, TOP_H, "trigger", "level+", "level-" } } };
static const spot_t FOOT[] = {
    { 0, BOT_Y, 217, 480, "ch1", "ch1scale+", "ch1scale-" }, { 217, BOT_Y, 422, 480, "ch2", "ch2scale+", "ch2scale-" },
    { 422, BOT_Y, 626, 480, "wavegen", NULL, NULL } };

static int in_win(int i, int x, int y)
{
    const volatile int32_t *w = P->win[i];
    return x >= w[0] && y >= w[1] && x < w[0] + w[2] && y < w[1] + w[3];
}

/* a window of phoenix over its main one at x, y: its number, or 0 */
static int over_main(int x, int y)
{
    int n = P ? P->nwin : 0;
    for (int i = (n > PTR_WINS ? PTR_WINS : n) - 1; i > 0; i--) if (in_win(i, x, y)) return i;
    return 0;
}

static int keys_at(int x, int y, spot_t *s)
{
    static const spot_t V0 = { 0, 0, 0, 0, "multi.push", "multi+", "multi-" };   /* clockwise: up a list, a larger value */
    int w = over_main(x, y);
    *s = V0;
    if (w && P->win[w][0] >= MENU_X - 8) {               /* the side menu: its five keys, the page */
        static const char *const F[5] = { "f1", "f2", "f3", "f4", "f5" };
        int i = (y - 36) / 83;
        s->click = y < 36 ? NULL : y >= 450 ? "page" : i < 5 ? F[i] : NULL;
        return 1;
    }
    if (w) return 1;                                     /* a list or a message: the V0 knob */
    const spot_t *b = BAR[P && P->cards ? 1 : 0];
    for (int i = 0; i < 4; i++) if (y < TOP_H && x >= b[i].x0 && x < b[i].x1) { *s = b[i]; return 1; }
    for (int i = 0; i < 3; i++) if (y >= BOT_Y && x >= FOOT[i].x0 && x < FOOT[i].x1) { *s = FOOT[i]; return 1; }
    return 1;
}

static void turn(const char *knob, int n)
{
    int c = knob ? panel_key_code(knob) : 0;
    for (; c > 0 && n > 0 && g_nq < (int)(sizeof g_q / sizeof *g_q); n--) g_q[g_nq++] = c;
}

/* a value of an open list: the knob's next step goes there (plist.c), and
 * its press takes it */
static int in_list(int x, int y)
{
    int w = over_main(x, y), n = P ? P->rows : 0;
    if (!n || w != P->nwin - 1) return 0;
    int i = (y - P->win[w][1]) / PTR_ROW;
    if (i < 1 || i > n || g_nq) return 1;
    P->pick = i;
    turn("multi+", 1);
    g_q[g_nq++] = -panel_key_code("multi.push");
    return 1;
}

/* ------------------------------------------------------------ the programs */
static int part_at(int k, int x, int y, int *ox, int *oy)
{
    const ptr_part_t *q = &C[k].part;
    *ox = q->x; *oy = q->y;
    int w = q->w, h = q->h;
    if (q->flags & PTR_PLOT) {
        *ox = P->plot[0]; *oy = P->plot[1]; w = P->plot[2]; h = P->plot[3];
        if (over_main(x, y)) return 0;
    }
    return C[k].have && x >= *ox && y >= *oy && x < *ox + w && y < *oy + h;
}

static int client_of(int x, int y, int btn)
{
    int ox, oy;
    for (int k = g_nc - 1; k >= 0; k--)
        if (part_at(k, x, y, &ox, &oy)) return btn == PTR_RIGHT && (C[k].part.flags & PTR_NORIGHT) ? -1 : k;
    return -1;
}

int ptrd_screen(void)
{
    for (int k = 0; k < g_nc; k++) if (C[k].have && !(C[k].part.flags & PTR_PLOT)) return 1;
    return 0;
}

static void tell(int k, int type, int btn, int wheel, int hwheel)
{
    int ox, oy;
    part_at(k, g_x, g_y, &ox, &oy);
    ptr_ev_t e = { .type = (uint8_t)type, .btn = (uint8_t)btn, .wheel = (int8_t)wheel, .hwheel = (int8_t)hwheel,
                   .x = (int16_t)(g_x - ox), .y = (int16_t)(g_y - oy) };
    if (send(C[k].fd, &e, sizeof e, MSG_DONTWAIT | MSG_NOSIGNAL) < 0 && g_debug) fprintf(stderr, "ptr: %s\n", strerror(errno));
}

static void drop(int k)
{
    if (g_grab == C[k].fd) g_grab = -1;
    close(C[k].fd);
    for (g_nc--; k < g_nc; k++) C[k] = C[k + 1];
}

/* ------------------------------------------------------------ from the mice */
void ptrd_move(int dx, int dy) { g_dx += dx; g_dy += dy; }
void ptrd_place(int x, int y)
{
    int w = P && P->w ? P->w : 800, h = P && P->h ? P->h : 480;
    if (x >= 0) g_x = (x * (w - 1) + 32767) / 65535;
    if (y >= 0) g_y = (y * (h - 1) + 32767) / 65535;
    g_moved = 1;
}

/* slow movements are exact, quick ones go further */
void ptrd_sync(void)
{
    int w = P && P->w ? P->w : 800, h = P && P->h ? P->h : 480;
    if (g_dx || g_dy) {
        int m = abs(g_dx) + abs(g_dy), gain = m < 4 ? 190 : m < 12 ? 256 : m < 30 ? 384 : 512;
        g_rx += g_dx * gain; g_ry += g_dy * gain;
        int sx = g_rx / 256, sy = g_ry / 256;
        g_rx -= sx * 256; g_ry -= sy * 256;
        g_x += sx; g_y += sy;
        g_dx = g_dy = 0;
        g_moved = 1;
    }
    if (!g_moved) return;
    g_moved = 0;
    if (g_x < 0) g_x = 0;
    if (g_y < 0) g_y = 0;
    if (g_x > w - 1) g_x = w - 1;
    if (g_y > h - 1) g_y = h - 1;
    g_last = now_ms();
    if (!P) return;
    put(g_x, g_y);
    if (g_btn && g_grab >= 0)
        for (int k = 0; k < g_nc; k++) if (C[k].fd == g_grab) tell(k, PTR_MOVE, g_btn, 0, 0);
}

void ptrd_button(int btn, int down)
{
    ptrd_sync();
    g_last = now_ms();
    if (down) g_btn |= btn; else g_btn &= ~btn;
    if (P && !P->on) put(g_x, g_y);
    if (g_debug) fprintf(stderr, "ptr: button %d %d at %d,%d\n", btn, down, g_x, g_y);
    if (!down) {
        if (g_held && btn != PTR_MID) { g_press(g_held, 0); g_held = 0; }
        for (int k = 0; k < g_nc; k++) if (C[k].fd == g_grab) tell(k, PTR_UP, btn, 0, 0);
        if (!g_btn) g_grab = -1;
        return;
    }
    int k = client_of(g_x, g_y, btn);
    if (k >= 0) { g_grab = C[k].fd; tell(k, PTR_DOWN, btn, 0, 0); return; }
    if (g_held || btn == PTR_MID) return;
    if (btn == PTR_LEFT && in_list(g_x, g_y)) return;
    spot_t s;
    keys_at(g_x, g_y, &s);
    const char *n = btn == PTR_RIGHT ? "menu" : s.click;
    int c = n ? panel_key_code(n) : 0;
    if (c > 0) { g_held = c; g_press(c, 1); }
}

void ptrd_wheel(int wheel, int hwheel)
{
    ptrd_sync();
    g_last = now_ms();
    int k = client_of(g_x, g_y, 0);
    if (k >= 0) { tell(k, PTR_WHEEL, g_btn, wheel, hwheel); return; }
    spot_t s;
    keys_at(g_x, g_y, &s);
    if (wheel) turn(wheel > 0 ? s.up : s.down, abs(wheel));
    if (hwheel) turn(hwheel > 0 ? "hpos+" : "hpos-", abs(hwheel));
}

void ptrd_mice(int n)
{
    if (P) P->mice = n;
    if (n) return;
    g_btn = 0; g_grab = -1;
    if (g_held) { g_press(g_held, 0); g_held = 0; }
    hide();
}

/* ------------------------------------------------------------ the loop */
int ptrd_polls(struct pollfd *pf)
{
    int n = 0;
    if (g_listen < 0) return 0;
    pf[n].fd = g_listen; pf[n].events = g_nc < NCLIENT ? POLLIN : 0; pf[n++].revents = 0;
    for (int k = 0; k < g_nc; k++) { pf[n].fd = C[k].fd; pf[n].events = POLLIN; pf[n++].revents = 0; }
    return n;
}

void ptrd_polled(const struct pollfd *pf, int n)
{
    for (int i = n - 1; i > 0; i--) {
        if (!pf[i].revents) continue;
        for (int k = 0; k < g_nc; k++) {
            if (C[k].fd != pf[i].fd) continue;
            ptr_part_t q;
            ssize_t r = recv(C[k].fd, &q, sizeof q, MSG_DONTWAIT);
            if (r == (ssize_t)sizeof q) { C[k].part = q; C[k].have = 1; }
            else if (r >= 0 || (errno != EAGAIN && errno != EINTR)) drop(k);
            break;
        }
    }
    if (n && pf[0].revents && g_nc < NCLIENT) {
        int fd = accept4(g_listen, NULL, NULL, SOCK_NONBLOCK | SOCK_CLOEXEC);
        if (fd >= 0) { C[g_nc].fd = fd; C[g_nc].have = 0; g_nc++; }
    }
}

int ptrd_timeout(void)
{
    long long t = -1, n = now_ms();
    if (g_nq) t = 10;
    if (P && P->on) { long long d = g_last + HIDE_MS - n; if (d < 0) d = 0; if (t < 0 || d < t) t = d; }
    return (int)t;
}

void ptrd_tick(void)
{
    if (g_nq) {
        if (g_q[0] > 0) g_step(g_q[0]);                  /* (waits until phoenix takes the next one) */
        else { usleep(120000); if (P) P->pick = 0; g_press(-g_q[0], 1); g_press(-g_q[0], 0); }
        memmove(g_q, g_q + 1, sizeof *g_q * (size_t)--g_nq);
    }
    if (P && P->on && !g_btn && now_ms() - g_last >= HIDE_MS) hide();
}

void ptrd_init(int debug, void (*press)(int, int), void (*step)(int))
{
    g_debug = debug; g_press = press; g_step = step;
    int fd = open(PTR_SHM ".new", O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd >= 0 && !ftruncate(fd, sizeof *P)) {
        void *m = mmap(NULL, sizeof *P, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        if (m != MAP_FAILED) {
            P = m;
            P->size = sizeof *P;
            P->pid = (int32_t)getpid();
            P->magic = PTR_MAGIC;
            rename(PTR_SHM ".new", PTR_SHM);
        }
    }
    if (fd >= 0) close(fd);
    if (!P) { klog("usbkeys: no memory for the pointer: %s", strerror(errno)); return; }
    struct sockaddr_un a = { .sun_family = AF_UNIX };
    snprintf(a.sun_path, sizeof a.sun_path, "%s", PTR_SOCK);
    unlink(PTR_SOCK);
    g_listen = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (g_listen >= 0 && (bind(g_listen, (struct sockaddr *)&a, sizeof a) || chmod(PTR_SOCK, 0600) || listen(g_listen, 4))) {
        close(g_listen);
        g_listen = -1;
    }
}
