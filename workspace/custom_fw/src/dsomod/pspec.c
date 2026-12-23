/* pspec.c - nograb.so: the spectrum analyzer's side inside phoenix
 * (spec_shm.h; docs/SPECTRUM_ARCHITECTURE.md).
 *
 * Three small jobs, all only while the dsomod spectrum job runs and asks
 * for them (its shared memory exists, on = 1, its heartbeat is fresh):
 *
 *  1. Tap: every frame phoenix draws (anolis_wave_plot_waves, via a weak
 *     call in pwave.c), the samples phoenix handed libanolis for CH1 and CH2 are
 *     copied into the shared ring with the numbers that place them: the
 *     segment's start and span (samples across the screen) and the dot
 *     space's centre and scale. Only a new acquisition (the samples
 *     changed) makes a new entry. Nothing is computed here.
 *  2. Picture: the spectrum screen the job finished is copied into the
 *     plot's RGB565 frame, so it is part of phoenix's frame (no flicker;
 *     phoenix's menus stay on top). What phoenix would draw under it is
 *     left out (pcover.c), and a picture that is in the frame already is
 *     not copied again.
 *  3. Keys: read() on the front panel's evdev fd (the fd phoenix grabs,
 *     nograb.c) drops the events the job asked for (keymask: knobs and a
 *     few keys) and queues them for the job; the rest reaches phoenix
 *     unchanged. When the job stops or its heartbeat is older than 3 s,
 *     every key goes to phoenix again.
 *
 * The main plot only (at least 400 x 200 pixels); phoenix 20250418 only
 * (phook_in_phoenix), and the frame pointer is used only after povl.c's
 * check of libanolis's copy function (povl_api_ok).
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <linux/input.h>
#include "dark.h"
#include "spec_shm.h"
#include "pcover.h"
#include "pcopy.h"

int povl_api_ok(void) HIDDEN;                    /* povl.c: libanolis is the known one */
int phook_in_phoenix(void) HIDDEN;
int povl_main(const void *plot) HIDDEN;          /* povl.c: not the zoom view's plot */
int pkey_waiting(int fd) HIDDEN;                                     /* pkey.c */
ssize_t pkey_give(int fd, void *buf, ssize_t r, size_t len) HIDDEN;
uint32_t pla_arms(void) __attribute__((weak)) HIDDEN;                /* pla.c */
int64_t pla_armed_us(void) __attribute__((weak)) HIDDEN;
int64_t pla_timebase(void) __attribute__((weak)) HIDDEN;
int64_t ptrig_vdiv(int ch) __attribute__((weak)) HIDDEN;             /* ptrig.c */
int ptrig_captures(void) __attribute__((weak)) HIDDEN;

/* libanolis 20250418: the wave plot (as pwave.c) */
#define P_DS_DEF    0x008
#define P_W         0x09c
#define P_H         0x0a0
#define P_PIX       0x0ac
#define P_WD        0x14c
#define P_DS        0x170
#define WD_FIRST    0x48
#define WD_FN       0x54
#define SG_DATA     0x04
#define SG_N        0x08
#define SG_START    0x10
#define SG_SPAN     0x18
#define SG_NEXT     0x48
#define DS_CY       0x04
#define DS_YS       0x10
#define DS_Y0       0x18
#define DS_Y1       0x1c
#define DS_X0       0x28
#define DS_X1       0x2c

#define SAME_US 200000                  /* equal records count as new ones this far apart */
#define TURN_US 700000                  /* in STOP: phoenix has scaled the record by then */

static spec_shm_t *g_s;
static int64_t g_retry;
static spec_shm_t *g_old;                       /* let go of, not unmapped yet */
static int64_t g_old_us;
static volatile int g_hold;                     /* pdeep.c works in it: not unmapped meanwhile */
static volatile int g_keyfd = -1;
static int g_keyfd_nb = -1;                     /* O_NONBLOCK of that fd; -1 unknown */
static uint32_t g_down[2];                      /* keys that phoenix saw go down */

static int64_t now_us(void)
{
    struct timespec t;
    if (syscall(SYS_clock_gettime, CLOCK_MONOTONIC, &t)) return 0;
    return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}

static int rd_int(const void *p, int off) { int v; memcpy(&v, (const char *)p + off, sizeof v); return v; }
static void *rd_ptr(const void *p, int off) { void *v; memcpy(&v, (const char *)p + off, sizeof v); return v; }
static double rd_dbl(const void *p, int off) { double d; memcpy(&d, (const char *)p + off, sizeof d); return d; }

/* the shared memory, mapped once the job made it; let go when the job ended
 * (on = 0) or has been silent for 10 s: the next one makes a new file.
 * phoenix's UI, drawing and acquisition threads all ask: one at a time
 * looks after the map, another one takes what is there */
static spec_shm_t *shm_tend(int64_t now);
static spec_shm_t *shm(int64_t now)
{
    static volatile int busy;
    if (__sync_lock_test_and_set(&busy, 1)) return g_s;
    spec_shm_t *s = shm_tend(now);
    __sync_lock_release(&busy);
    return s;
}

static spec_shm_t *shm_tend(int64_t now)
{
    if (g_hold > 0 && g_s) return g_s;
    if (g_s && (now - g_s->alive_us > 10000000 || (!g_s->on && now - g_s->alive_us > 300000))) {
        /* unmapped a moment later: read() in another thread may be in it */
        if (g_old) syscall(SYS_munmap, (void *)g_old, sizeof(spec_shm_t));
        g_old = g_s; g_old_us = now;
        g_s = 0;
        g_retry = now;
    }
    if (g_old && !g_hold && now - g_old_us > 1000000) {
        syscall(SYS_munmap, (void *)g_old, sizeof(spec_shm_t));
        g_old = 0;
    }
    if (g_s || now < g_retry) return g_s;
    g_retry = now + 500000;
    int fd = syscall(SYS_open, SPEC_SHM, O_RDWR | O_CLOEXEC);
    if (fd < 0) return 0;
    long len = syscall(SYS_lseek, fd, 0, SEEK_END);
    void *p = len >= (long)sizeof(spec_shm_t)
            ? (void *)syscall(SYS_mmap2, 0, sizeof(spec_shm_t), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0) : MAP_FAILED;
    syscall(SYS_close, fd);
    if (p == MAP_FAILED || (unsigned long)p >= (unsigned long)-4096) return 0;
    spec_shm_t *s = p;
    if (s->magic != SPEC_MAGIC || s->size != sizeof(spec_shm_t) || s->version != SPEC_VERSION ||
        now - s->alive_us > 10000000) {
        syscall(SYS_munmap, p, sizeof(spec_shm_t));
        return 0;
    }
    return g_s = s;
}

static int live(const spec_shm_t *s, int64_t now)
{
    return s && s->on && now - s->alive_us < SPEC_ALIVE_US;
}

/* for pdeep.c, which reads for up to a second: the memory while the analyzer
 * or the receiver runs (not for the meter), kept until pspec_drop() */
HIDDEN spec_shm_t *pspec_hold(void);
HIDDEN void pspec_drop(void);
spec_shm_t *pspec_hold(void)
{
    int64_t now = now_us();
    shm(now);                                            /* lets go of an old one, finds a new one */
    __sync_add_and_fetch(&g_hold, 1);
    spec_shm_t *s = g_s;
    return live(s, now) && s->full != 1 ? s : 0;
}
void pspec_drop(void) { __sync_sub_and_fetch(&g_hold, 1); }

/* ------------------------------------------------------------ tap */
static void tap(spec_shm_t *s, const uint8_t *pb, int w, int h, int64_t now)
{
    static uint32_t last[2], l_arms;
    static int64_t l_tb, l_vd[2], l_us;
    static int64_t turn_us;                              /* a V/div or the time base changed then */
    static uint32_t turn_arms;
    uint32_t hs[2] = { 0, 0 };
    const char *first[2] = { 0, 0 };
    uint32_t dbg = 0;
    for (int c = 0; c < 2; c++) {
        void *wd = rd_ptr(pb, P_WD + 4 * c);
        if (wd) dbg |= 1u << (8 * c);
        if (wd && rd_ptr(wd, WD_FN)) dbg |= 2u << (8 * c);
        if (!wd || rd_ptr(wd, WD_FN)) continue;          /* none, or drawn by a callback */
        first[c] = rd_ptr(wd, WD_FIRST);
        if (first[c]) { dbg |= 4u << (8 * c); s->tapdbg[1 + c] = (uint32_t)rd_int(first[c], SG_N); }
        uint32_t x = 2166136261u;
        int k = 0;
        for (const char *sg = first[c]; sg && k < 16; sg = rd_ptr(sg, SG_NEXT), k++) {
            const int16_t *d = rd_ptr(sg, SG_DATA);
            int n = rd_int(sg, SG_N);
            if (!d || n <= 0) continue;
            x = (x ^ (uint32_t)n) * 16777619u;
            for (int i = 0; i < n; i += 1) x = (x ^ (uint16_t)d[i]) * 16777619u;
        }
        hs[c] = first[c] ? x : 0;
    }
    s->tapdbg[0] = dbg;
    int64_t tb = pla_timebase ? pla_timebase() : 0, vd[2];
    for (int c = 0; c < 2; c++) vd[c] = ptrig_vdiv ? ptrig_vdiv(c) : 0;
    uint32_t arms = pla_arms ? pla_arms() : 0;
    int scale = tb != l_tb || vd[0] != l_vd[0] || vd[1] != l_vd[1];
    int same = hs[0] == last[0] && hs[1] == last[1];
    if (scale) {
        turn_us = now; turn_arms = arms;
        l_tb = tb; l_vd[0] = vd[0]; l_vd[1] = vd[1];
    }
    if (turn_us) {
        /* after a turn of V/div phoenix draws the old samples once or twice
         * with the new scale: wait for the capture armed after the turn
         * (the one in progress is armed[turn_arms], read before the next
         * arm); in STOP, scan and roll for samples phoenix worked out anew */
        if (ptrig_captures && ptrig_captures()) { if (arms - turn_arms < 2) return; }
        else if (same && now - turn_us < TURN_US) return;
        turn_us = 0;
    } else if (same && (arms == l_arms || now - l_us < SAME_US))
        /* the same acquisition again: no capture since, or one just now (a
         * still signal gives equal records: those count, a few a second) */
        return;
    last[0] = hs[0]; last[1] = hs[1];
    l_arms = arms; l_us = now;
    uint32_t idx = s->frame_w;
    spec_frame_t *f = &s->fr[idx % SPEC_FRAMES];
    f->seq++;                                            /* odd: being written */
    __sync_synchronize();
    f->frame = idx;
    f->t_us = now;
    f->w = w; f->h = h;
    f->tb_ps = tb; f->vdiv[0] = vd[0]; f->vdiv[1] = vd[1]; f->arms = arms; f->armed_us = pla_armed_us ? pla_armed_us() : 0;
    for (int c = 0; c < 2; c++) {
        f->n[c] = 0; f->segs[c] = 0; f->hash[c] = hs[c];
        if (!first[c]) continue;
        const void *ds = rd_ptr(pb, P_DS + 4 * c);
        if (!ds) ds = pb + P_DS_DEF;
        f->cy[c] = rd_int(ds, DS_CY);
        f->ys[c] = rd_dbl(ds, DS_YS);
        f->y0[c] = rd_int(ds, DS_Y0); f->y1[c] = rd_int(ds, DS_Y1);
        f->x0[c] = rd_int(ds, DS_X0); f->x1[c] = rd_int(ds, DS_X1);
        f->start[c] = rd_dbl(first[c], SG_START);
        f->span[c] = rd_dbl(first[c], SG_SPAN);
        int n = 0, k = 0;
        for (const char *sg = first[c]; sg && k < 16; sg = rd_ptr(sg, SG_NEXT), k++) {
            const int16_t *d = rd_ptr(sg, SG_DATA);
            int m = rd_int(sg, SG_N);
            if (!d || m <= 0) continue;
            if (m > SPEC_MAXPTS - n) m = SPEC_MAXPTS - n;
            memcpy(f->x[c] + n, d, (size_t)m * 2);
            n += m;
            f->segs[c]++;
        }
        f->n[c] = n;
    }
    __sync_synchronize();
    f->seq++;
    s->frame_w = idx + 1;
}

/* from pwave.c's anolis_wave_plot_waves, before libanolis draws the
 * traces: the wave data is attached to the plot only then (by the
 * foreground call its segment lists are empty) */
HIDDEN void pspec_waves(void *plot)
{
    if (!plot || !phook_in_phoenix() || !povl_main(plot)) return;
    int64_t now = now_us();
    spec_shm_t *s = shm(now);
    if (!live(s, now)) return;
    const uint8_t *pb = plot;
    int w = rd_int(pb, P_W), h = rd_int(pb, P_H);
    if (w < 400 || h < 200 || w > SPEC_IMG_W || h > SPEC_IMG_H) return;
    if (s->full != 2) tap(s, pb, w, h, now);
}

/* 1: the meter has the whole LCD (spec_shm.h: full). phoenix goes on - it
 * runs the channels and the generator for the meter - but what it paints
 * stays away from the screen: the two places that copy to it ask here
 * (pui.c, pla.c) */
HIDDEN int pspec_full(void)
{
    int64_t now = now_us();
    spec_shm_t *s = shm(now);
    return live(s, now) && s->full;
}

/* for ppace.c: such a screen that never asked for a record of the FPGA's
 * memory nor looks at phoenix's samples (the radio with a USB stick) */
HIDDEN int pspec_still(void)
{
    int64_t now = now_us();
    spec_shm_t *s = shm(now);
    return live(s, now) && s->full == 2 && !s->dreq.seq;
}

/* for psmooth.c: the analyzer is taking samples, picture or not */
HIDDEN int pspec_live(void)
{
    int64_t now = now_us();
    return live(shm(now), now);
}

/* from pcover.c, before phoenix draws a frame of the main plot: 1 = the
 * spectrum screen takes every pixel of it */
HIDDEN int pspec_covers(const void *plot)
{
    int64_t now = now_us();
    spec_shm_t *s = shm(now);
    if (!live(s, now)) return 0;
    if (s->full) return 1;
    if (!povl_api_ok()) return 0;
    int w = rd_int(plot, P_W), h = rd_int(plot, P_H), r = s->img_ready;
    if (!rd_ptr(plot, P_PIX) || w < 400 || h < 200 || w > SPEC_IMG_W || h > SPEC_IMG_H) return 0;
    return (r == 0 || r == 1) && s->img_w == w && s->img_h == h;
}

/* from pla.c, for each part of the plot phoenix copies to the screen (those
 * no menu covers): where it ends */
static int g_right;
HIDDEN void pspec_part(int right) { if (right > g_right) g_right = right; }

/* from povl.c's anolis_wave_plot_foregroud, after phoenix drew the frame.
 * again: something was drawn over the last picture */
HIDDEN void pspec_frame(void *plot, int again)
{
    static uint32_t in_frame;                           /* img_seq of the picture in the frame */
    static const void *in_pix;
    static int in_ok;                                   /* it is still there: nothing else was drawn since */
    int kept = in_ok && !again && pcover(plot) == COVER_ALL && !pcover_spoilt(plot);
    in_ok = 0;
    if (!plot || !phook_in_phoenix()) return;
    int64_t now = now_us();
    spec_shm_t *s = shm(now);
    if (!live(s, now)) return;
    const uint8_t *pb = plot;
    int w = rd_int(pb, P_W), h = rd_int(pb, P_H);
    uint16_t *pix = rd_ptr(pb, P_PIX);
    if (!pix || w < 400 || h < 200 || w > SPEC_IMG_W || h > SPEC_IMG_H) return;
    s->plot_w = w; s->plot_h = h;
    if (g_right > 0) s->vis_w = g_right < w ? g_right : w;
    g_right = 0;
    s->drawn++;
    s->drawn_us = now;
    s->keypad_fd = g_keyfd;
    uint32_t seq = s->img_seq;
    __sync_synchronize();
    int r = s->img_ready;
    if ((r == 0 || r == 1) && s->img_w == w && s->img_h == h) {
        in_ok = 1;
        if (kept && seq == in_frame && pix == in_pix) return;
        in_frame = seq; in_pix = pix;
        s->reading = r + 1;
        __sync_synchronize();
        memcpy(pix, s->img[r], (size_t)w * h * 2);
        pcopy_mark_all();
        __sync_synchronize();
        s->reading = 0;
        s->shown++;
    }
}

/* from povl.c and povlui.c: where the overlay's boxes at the top begin;
 * below the header while the spectrum is shown */
HIDDEN int pspec_top(void)
{
    int64_t now = now_us();
    spec_shm_t *s = shm(now);
    return live(s, now) && (s->img_ready == 0 || s->img_ready == 1) ? SPEC_HEAD_H : 0;
}

/* ------------------------------------------------------------ keys */
HIDDEN void pspec_keyfd(int fd)                         /* nograb.c: the fd phoenix grabs */
{
    if (fd != g_keyfd) g_keyfd_nb = -1;
    g_keyfd = fd;
}

/* the job's events out of what read() got; returns the bytes left. A key
 * that phoenix saw go down comes up there as well (the one that opened the
 * meter): it would go on repeating it */
static ssize_t take_keys(spec_shm_t *s, struct input_event *ev, ssize_t r, int64_t now)
{
    int n = (int)(r / (ssize_t)sizeof *ev), j = 0;
    for (int i = 0; i < n; i++) {
        unsigned c = ev[i].code;
        int his = ev[i].type == EV_KEY && c < 64 && !ev[i].value && (g_down[c >> 5] >> (c & 31) & 1);
        if (his) g_down[c >> 5] &= ~(1u << (c & 31));
        if (!his && ev[i].type == EV_KEY && c > 0 && c < 64 && (s->keymask[c >> 5] >> (c & 31) & 1)) {
            uint32_t k = s->key_w;
            if (k - s->key_r < SPEC_KEYS) {
                spec_key_t *q = &s->keys[k % SPEC_KEYS];
                q->code = (int32_t)c;
                q->value = ev[i].value;
                q->t_us = now;
                __sync_synchronize();
                s->key_w = k + 1;
            }
            continue;
        }
        if (j != i) ev[j] = ev[i];
        j++;
    }
    return (ssize_t)j * (ssize_t)sizeof *ev + (r % (ssize_t)sizeof *ev);
}

/* the keys phoenix has seen go down */
static void note_keys(const struct input_event *ev, ssize_t r)
{
    for (int i = 0, n = (int)(r / (ssize_t)sizeof *ev); i < n; i++) {
        unsigned c = ev[i].code;
        if (ev[i].type != EV_KEY || c >= 64) continue;
        if (ev[i].value) g_down[c >> 5] |= 1u << (c & 31); else g_down[c >> 5] &= ~(1u << (c & 31));
    }
}

/* the display that is switched off (dark.h): the key that switches it on is for nobody, and phoenix sees no marks */
static ssize_t dark_keys(struct input_event *ev, ssize_t r, int64_t now)
{
    static dark_t d;
    int n = (int)(r / (ssize_t)sizeof *ev), j = 0;
    for (int i = 0; i < n; i++) {
        int c = ev[i].code;
        if (dark_event(&d, ev[i].type, c, ev[i].value, 1, c >= 0x25 && c <= 0x34, now / 1000)) continue;
        if (j != i) ev[j] = ev[i];
        j++;
    }
    return (ssize_t)j * (ssize_t)sizeof *ev;
}

/* phoenix reads its front panel one key at a time (pkey.c) */
ssize_t read(int fd, void *buf, size_t len)
{
    if (fd == g_keyfd && pkey_waiting(fd)) return pkey_give(fd, buf, 0, len);
    for (;;) {
        ssize_t r = syscall(SYS_read, fd, buf, len);
        if (fd != g_keyfd || r < (ssize_t)sizeof(struct input_event)) return r;
        int64_t now = now_us();
        spec_shm_t *s = g_s;
        r = dark_keys(buf, r, now);
        if (r > 0) {
            if (!s || !live(s, now) || !s->keys_on) { note_keys(buf, r); return pkey_give(fd, buf, r, len); }
            ssize_t left = take_keys(s, buf, r, now);
            if (left > 0) { note_keys(buf, left); return pkey_give(fd, buf, left, len); }
        }
        /* everything was the job's: a blocking fd waits for the next event,
         * a non-blocking one says "nothing yet" */
        if (g_keyfd_nb < 0) {
            long fl = syscall(SYS_fcntl, fd, F_GETFL);
            g_keyfd_nb = fl >= 0 && (fl & O_NONBLOCK);
        }
        if (g_keyfd_nb) { errno = EAGAIN; return -1; }
    }
}
