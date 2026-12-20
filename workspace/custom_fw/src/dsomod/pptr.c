/* pptr.c - nograb.so: the mouse pointer over phoenix (ptr.h;
 * docs/USB_INPUT.md, "Mouse").
 *
 * dsomod usbkeys draws the pointer into the framebuffer. phoenix writes there
 * too, from two places of libanolis, and would paint over it about 20 times a
 * second. So while a mouse is plugged in:
 *
 *  - the wave area (pla.c's copy hook): the pointer is put into the plot's
 *    frame just before the copy and taken out just after it. The LCD never
 *    shows a frame without it, so it does not flicker;
 *  - a window (pui.c's update hook: menus, the bars, messages): the pointer
 *    is put on top again after the copy.
 *
 * The lock in the shared memory keeps usbkeys from moving the pointer in the
 * middle of a copy. usbkeys also learns here where the wave area is and which
 * windows phoenix has open: the place of a click decides what it does.
 *
 * Without a mouse this costs a look at the clock and at a number.
 */
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdint.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include "ptr.h"

#define HIDDEN __attribute__((visibility("hidden")))
int phook_in_phoenix(void) HIDDEN;
int povl_api_ok(void) HIDDEN;                    /* povl.c: libanolis is the known one */
int povl_main(const void *plot) HIDDEN;          /* povl.c: not the zoom view's plot */
int pui_windows(int (*r)[4], int max, int *rows) HIDDEN;      /* pui.c */
int pui_cards(void) HIDDEN;

/* libanolis 20250418's wave plot (pla.c) */
#define PLOT_W    0x9c
#define PLOT_H    0xa0
#define PLOT_PIX  0xac
#define WAIT_MS   120                            /* the lock's holder is gone after this long */

static ptr_shm_t *g_p;
static uint8_t *g_fb;
static int g_depth;                              /* libanolis calls the update hook inside itself */
static uint16_t g_was[PTR_W * PTR_H];            /* the plot's pixels under the pointer */
static int g_put;

static long now_s(void)
{
    struct timespec t;
    return syscall(SYS_clock_gettime, CLOCK_MONOTONIC, &t) ? 0 : (long)t.tv_sec;
}

static void *map(const char *path, size_t n)
{
    int fd = (int)syscall(SYS_open, path, O_RDWR | O_CLOEXEC);
    if (fd < 0) return NULL;
    void *m = syscall(SYS_lseek, fd, 0, SEEK_END) >= (long)n || !strcmp(path, PTR_FB)      /* (a device has no length) */
            ? (void *)syscall(SYS_mmap2, 0, n, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0) : MAP_FAILED;
    syscall(SYS_close, fd);
    return m == MAP_FAILED ? NULL : m;
}

/* The shared memory while a mouse is there. Looked at once a second: usbkeys
 * started again makes a new file */
static ptr_shm_t *there(void)
{
    static long at;
    long t = now_s();
    if (t != at && phook_in_phoenix()) {
        at = t;
        if (!g_p || syscall(SYS_kill, g_p->pid, 0)) {
            ptr_shm_t *q = map(PTR_SHM, sizeof *q);
            if (q && (q->magic != PTR_MAGIC || q->size != sizeof *q || syscall(SYS_kill, q->pid, 0))) {
                syscall(SYS_munmap, q, sizeof *q);
                q = NULL;
            }
            g_p = q;         /* (the old one stays mapped: another thread may be in it) */
        }
    }
    ptr_shm_t *p = g_p;
    return p && p->mice > 0 && p->bytes > 0 ? p : NULL;
}

static void take(ptr_shm_t *p)
{
    int me = (int)syscall(SYS_gettid);
    if (p->lock == me) { g_depth++; return; }
    for (int i = 0; !__sync_bool_compare_and_swap(&p->lock, 0, me); i++) {
        if (i > WAIT_MS) { p->lock = me; break; }
        struct timespec t = { 0, 1000000 };
        syscall(SYS_nanosleep, &t, NULL);
    }
    g_depth = 1;
    if (!g_fb && p->stride > 0) g_fb = map(PTR_FB, (size_t)p->stride * (size_t)p->h);
}

static void give(ptr_shm_t *p)
{
    if (--g_depth > 0) return;
    g_depth = 0;
    __sync_synchronize();
    if (p->lock == (int)syscall(SYS_gettid)) p->lock = 0;
}

/* ------------------------------------------------------- the wave area */
/* d: the part of the LCD that is copied; s: where the whole plot is on it.
 * Every pixel of the pointer inside d, and its place X, Y in the frame */
#define EACH(p, d, s, w, h)                                                              \
    for (int j = 0, k_, X, Y; j < PTR_H; j++)                                            \
        for (int i = 0; i < PTR_W; i++)                                                  \
            if ((k_ = ptr_shape(i, j)) != 0 && (X = (p)->x + i) >= (d)[0] && X < (d)[0] + (d)[2] && \
                (Y = (p)->y + j) >= (d)[1] && Y < (d)[1] + (d)[3] &&                     \
                (X -= (s)[0]) >= 0 && X < (w) && (Y -= (s)[1]) >= 0 && Y < (h))

/* before the copy; the result goes to pptr_copied() */
HIDDEN void *pptr_copy(void *plot, const int *d, const int *s)
{
    ptr_shm_t *p = there();
    if (!p || !plot || !d || !s || !povl_api_ok()) return NULL;
    const uint8_t *o = plot;
    int w = *(const int *)(const void *)(o + PLOT_W), h = *(const int *)(const void *)(o + PLOT_H);
    uint16_t *pix = *(uint16_t *const *)(const void *)(o + PLOT_PIX);
    take(p);
    if (povl_main(plot) && w >= 400 && h >= 200) { p->plot[0] = s[0]; p->plot[1] = s[1]; p->plot[2] = w; p->plot[3] = h; }
    int r[PTR_WINS][4], rows = 0, n = pui_windows(r, PTR_WINS, &rows);
    p->nwin = 0;
    for (int i = 0; i < n; i++) for (int k = 0; k < 4; k++) p->win[i][k] = r[i][k];
    __sync_synchronize();
    p->nwin = n;
    p->rows = rows;
    p->cards = pui_cards();
    g_put = p->on && p->bytes == 2 && pix && s[2] == w;       /* (the copy takes s[2] for the frame's width) */
    if (g_put)
        EACH(p, d, s, w, h) {
            uint16_t *q = &pix[Y * w + X];
            g_was[j * PTR_W + i] = *q;
            p->under[j * PTR_W + i] = *q;
            *q = (uint16_t)p->col[k_ - 1];
        }
    return p;
}

HIDDEN void pptr_copied(void *hold, void *plot, const int *d, const int *s)
{
    ptr_shm_t *p = hold;
    if (!p) return;
    const uint8_t *o = plot;
    int w = *(const int *)(const void *)(o + PLOT_W), h = *(const int *)(const void *)(o + PLOT_H);
    uint16_t *pix = *(uint16_t *const *)(const void *)(o + PLOT_PIX);
    if (g_put) EACH(p, d, s, w, h) { (void)k_; pix[Y * w + X] = g_was[j * PTR_W + i]; }
    g_put = 0;
    give(p);
}

/* the value that was clicked in an open list (plist.c); it is taken once */
HIDDEN int pptr_pick(void);
int pptr_pick(void)
{
    ptr_shm_t *p = there();
    return p ? __sync_lock_test_and_set(&p->pick, 0) - 1 : -1;
}

/* ------------------------------------------------------- the windows */
HIDDEN void *pptr_update(void)
{
    ptr_shm_t *p = there();
    if (!p) return NULL;
    take(p);
    return p;
}

HIDDEN void pptr_updated(void *hold)
{
    ptr_shm_t *p = hold;
    if (!p) return;
    if (g_fb && p->on) ptr_over(p, g_fb, 0, p->h);
    give(p);
}
