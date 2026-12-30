/* ppace.c - nograb.so: an even rhythm for the wave area, and time left for
 * the menus (phoenix 20250418 only; docs/PERFORMANCE.md).
 *
 * What phoenix does: its acquisition thread (0x5d738, real-time priority)
 * captures and works out a frame and puts it into a queue of two; with the
 * queue full it looks again every 30 ms. Its drawing thread (0x31350) draws
 * what is in the queue, and when that is empty it copies the last frame to
 * the screen once more and sleeps 100 ms. So at a fast time base three
 * frames are drawn one right after the other, then the picture stands still
 * for a tenth of a second: about 30 frames a second on paper, 10 steps a
 * second for the eye. Each thread also sleeps with its own lock held, and a
 * knob has to wait for both locks (ui_acq_pause) before its change counts.
 *
 * Here (PACE=smooth, the default, fast or economy):
 *  - the drawing thread waits for the next frame itself, at most those 100
 *    ms, before it takes its lock: a frame is drawn when it is there, and
 *    the second copy of the last frame falls away;
 *  - the acquisition thread starts a capture when the last one has been
 *    taken from the queue, not sooner than the shortest interval after the
 *    start of the one before, and not so soon that phoenix (all its
 *    threads together) takes more than its share of the processor. It waits
 *    without its lock, and a pause or a new setting ends the wait at once;
 *  - with the queue full it looks again after 2 ms instead of 30;
 *  - the nap after a capture that gave no frame (0.1 or 0.6 s) ends when a
 *    setting is done: a knob step that cut a capture short showed only then.
 *
 *  - a stopped scope rests. phoenix works the same record out and draws it
 *    again and again, as often as the processor allows. Here that is done 4
 *    times a second, and at the usual rate for a second after a key, a knob,
 *    a setting or Stop; a new text on the screen (overlay.h) comes at once.
 *
 *  - while a capture runs or waits for its trigger, the acquisition thread
 *    asks the FPGA "is it there?" without a break: 200 times a capture and
 *    more, each time over SPI, with real-time priority, and nobody else gets
 *    the processor. Here it naps between two questions, an eighth of the
 *    time it has waited already, 0.5 to 2 ms (wait_ready()).
 *
 *              shortest interval    phoenix's share of the processor
 *   fast       10 ms                97 %
 *   smooth     17 ms (60 a second)  80 %
 *   economy    66 ms (15 a second)  40 %
 *   stock      as phoenix does it
 *
 * With a screen of dsomod's over the whole LCD (pspec_full(): the meter) it
 * is smooth whatever is chosen. phoenix draws nothing then, so in stock's
 * rhythm its drawing thread does nothing but sleep with the lock held, and
 * a setting that pauses it (CHANnel:DISPlay, OFFSet, TIMebase:SCALe) came
 * in between only by luck: 1 to 9 s each on a real scope, 0.2 s here.
 *
 * The price: a capture a scope does not make cannot show a rare glitch. At
 * a fast time base both make fewer captures when the processor is full;
 * stock takes what it can. Time bases whose capture takes longer than the
 * interval are not changed.
 *
 * How: util_thread_wait_if_pause_begain and
 * anolis_async_task_wait_if_pause_begain (libanolis) and usleep (libc) are
 * exported here and pass on (the question to the FPGA, 0xb6004, is replaced
 * by a jump); they act only for phoenix's two threads, and
 * usleep only for the two calls named below, by their return addresses. The
 * code around them is compared first (CHECK).
 *
 * /tmp/dsomod-pace.stats, every 5 s: captures a second, phoenix's CPU time
 * for each, the average and the longest time between two drawn frames.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/futex.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <time.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>
#include "theme.h"
#include "overlay.h"

#define HIDDEN __attribute__((visibility("hidden")))
void phook_report(const char *name, const char *state, const char *detail) HIDDEN;
void phook_report_at(const char *name, const char *state, const char *pre, uint32_t at, const char *post) HIDDEN;
void *phook_real_fn(const char *lib, const char *name) HIDDEN;
unsigned pgpio_transfers(void) HIDDEN;           /* pgpio.c: FPGA transfers so far */
int theme_pace(void) HIDDEN;                    /* ptheme.c: PACE= in theme.conf */
int pspec_full(void) HIDDEN;                    /* pspec.c: the whole LCD is dsomod's */
int pspec_still(void) HIDDEN;                   /* and it wants no records */
int proll_on(void) HIDDEN;                      /* proll.c: the receiver's stream runs */
unsigned povl_changes(void) HIDDEN;             /* povl.c: counts what is written into the overlay's panels */

#define P_ACQ        (0x98d150u + 0x2dc)        /* util_thread *: the acquisition thread */
#define P_DRAW       (0xea838u + 0x40)          /* anolis_async_task *: the drawing thread */
#define P_QUEUE      (0x98d150u + 0x700)        /* frames: + 0x48 first, + 0x4a end, int16; + 0x4c full; room for two */
#define P_CMDS       (0xeadf8u + 0x1000)        /* int: the drawing thread's commands; above 0xff: none */
#define P_STOPPING   (0x98d150u + 0x8965)       /* uint8: the acquisition thread has to stop */
#define T_STATE      8                          /* util_thread: int, 2 = asked to pause */
#define LR_DRAW      0x31588u                   /* usleep(100000): no frame */
#define LR_FULL      0x5d770u                   /* usleep(30000): the queue is full */
#define LR_NONE      0x5d7b0u                   /* usleep(100000): no frame came of the capture */
#define LR_NONE2     0x5d7c4u                   /* usleep(500000): and phoenix waits for a trigger */
#define P_RUNNING    0x98d164u                  /* uint8: Run */
#define P_PENDING    (0x98d150u + 0x8967)       /* uint8: Stop waits for the record under way */
#define P_RESUMED    (0x98d150u + 0x8964)       /* uint8: a setting is done, the next capture starts afresh */

#define READY        0xb6004u                   /* int (void): bit 1 of R 0x0d, the record is there */
#define READ16       0xbf3f0u                   /* int (int register, uint16_t *) */

static const struct { uint32_t at, word; } CHECK[] = {
    /* the drawing thread: wait_if_pause_begain([0xea838 + 0x40]); if
     * (!empty(0xeadf8)) commands; ... ; reblit; usleep(100000) */
    { 0x313d0, 0xe5940040 }, { 0x313d4, 0xebff9fbd }, { 0x3158c, 0x000ea838 }, { 0x315a0, 0x000eadf8 },
    { 0x31584, 0xebffa485 }, { 0x31588, 0xeaffffc0 }, { 0x315b8, 0x000186a0 },
    /* the acquisition thread: wait_if_pause_begain([0x98d150 + 0x2dc]); ...;
     * while (!push(0x98d150 + 0x700, frame)) { if ([+ 0x8965]) ...; usleep(30000) } */
    { 0x5d748, 0xe59702dc }, { 0x5d74c, 0xebfef5c3 }, { 0x5d760, 0xe5d63965 }, { 0x5d76c, 0xebfef40b },
    { 0x5d778, 0xe2840c07 }, { 0x5d7c8, 0x0098d150 }, { 0x5d7cc, 0x00007530 },
    /* frame = 0: unlock; usleep(100000); if (!..) usleep(500000); from the top */
    { 0x5d7a8, 0xe59f0020 }, { 0x5d7ac, 0xebfef3fb }, { 0x5d7b8, 0x1affffe2 }, { 0x5d7bc, 0xe59f0010 },
    { 0x5d7c0, 0xebfef3f6 }, { 0x5d7c4, 0xeaffffdf }, { 0x5d7d0, 0x000186a0 }, { 0x5d7d4, 0x0007a120 },
};
static const struct { uint32_t at, n, fnv; } FN[] = {
    { 0x42494, 140, 0xebe501c5 },               /* the queue: put */
    { 0xa2040, 24, 0x1b2d37af },                /* commands: none? */
    { READY, 40, 0xc6058343 },                  /* is the record there? */
};

static const struct { int min_ms, share; } MODE[PC_N] = { { 17, 80 }, { 66, 40 }, { 0, 100 }, { 10, 97 } };

static volatile int g_on;                       /* the code is the known one */

static int64_t clock_us(int which)
{
    struct timespec t;
    if (syscall(SYS_clock_gettime, which, &t)) return 0;
    return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}

static void nap_us(long us)
{
    struct timespec t = { us / 1000000, us % 1000000 * 1000 };
    syscall(SYS_nanosleep, &t, 0);
}

static int queued(void)
{
    const volatile int16_t *q = (const volatile int16_t *)(uintptr_t)(P_QUEUE + 0x48);
    return q[2] == 1 || q[0] != q[1];
}
static int queue_full(void) { return *(const volatile int16_t *)(uintptr_t)(P_QUEUE + 0x4c) == 1; }
static int commands(void) { return *(const volatile int *)(uintptr_t)P_CMDS <= 0xff; }
static int asked_to_pause(const void *t) { return *(const volatile int *)((const char *)t + T_STATE) == 2; }

/* ------------------------------------------------------------ stats */
static struct { int64_t t0, gap_sum, gap_max, last; unsigned captures, frames, spi; int64_t cpu0; } ST;

static void stats(int64_t t, int64_t cpu, int mode)
{
    if (!ST.t0) { ST.t0 = t; ST.cpu0 = cpu; return; }
    if (t - ST.t0 < 5000000) return;
    long ms = (long)((t - ST.t0) / 1000), cms = (long)((cpu - ST.cpu0) / 1000);
    unsigned n = ST.captures, f = ST.frames;
    char b[240];
    int k = snprintf(b, sizeof b, "pace=%s captures_s=%ld.%ld cpu_ms_per_capture=%ld.%ld cpu=%ld frames_s=%ld.%ld gap_avg_ms=%ld gap_max_ms=%ld fpga_per_capture=%u\n",
                     THEME_PACES[mode], n * 1000L / ms, n * 10000L / ms % 10, n ? cms / (long)n : 0, n ? cms * 10 / (long)n % 10 : 0,
                     cms * 100 / ms, f * 1000L / ms, f * 10000L / ms % 10, f ? (long)(ST.gap_sum / f / 1000) : 0, (long)(ST.gap_max / 1000),
                     n ? (pgpio_transfers() - ST.spi) / n : 0);
    int fd = syscall(SYS_open, PACE_STATS ".tmp", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd >= 0) {
        syscall(SYS_write, fd, b, k);
        syscall(SYS_close, fd);
        syscall(SYS_rename, PACE_STATS ".tmp", PACE_STATS);
    }
    ST.spi = pgpio_transfers();
    ST.t0 = t; ST.cpu0 = cpu; ST.captures = ST.frames = 0; ST.gap_sum = ST.gap_max = 0;
}

/* Display > FPS: the pictures drawn a second, in the wave area's corner (povl.c, once a picture) */
int theme_fps(void) HIDDEN;                     /* ptheme.c */
HIDDEN const ovl_panel_t *ppace_note(void);
HIDDEN const ovl_panel_t *ppace_note(void)
{
    static ovl_panel_t p;
    static int64_t t0;
    static int n;
    if (!theme_fps()) { t0 = 0; return NULL; }
    int64_t t = clock_us(CLOCK_MONOTONIC);
    if (!t0 || t - t0 > 5000000) { t0 = t; n = 0; p.nlines = 0; }
    else if (n++, t - t0 >= 1000000) {
        p.corner = OVL_TR; p.box = OVL_BOX_DIM; p.style = OVL_ST_PROP; p.nlines = 1;
        p.line[0].rgb = (OC_TEXT2 + 1u) << 24 | 0xa9b4c2;
        snprintf(p.line[0].text, OVL_COLS, "%d fps", (int)((n * 1000000ll + (t - t0) / 2) / (t - t0)));
        t0 = t; n = 0;
    }
    return p.nlines ? &p : NULL;
}

static int pace_now(void) { return pspec_full() ? PC_SMOOTH : theme_pace(); }

/* ------------------------------------------------------------ the two threads */
void anolis_async_task_pause(void *task, int on);
static int g_frames;                            /* futex: counts what the acquisition thread has put into the queue */

/* ------------------------------------------- a picture for every step of a knob */
/* Every step of a position, scale or trigger knob ends the capture that runs, and the
 * next one starts with the new setting. Steps that come sooner than a capture and its
 * picture take let none of them end: the trace stands still while the knob turns and
 * jumps when it stops. So the next step waits (pkey.c, select()) until a picture made
 * after the last one is on the screen; what comes meanwhile is then one step of so
 * many clicks. It never waits longer than HOLD_MOST, nor when there are no pictures
 * (Normal without a trigger), nor behind dsomod's own screens. */
#define HOLD_LEAST  40                          /* ms */
#define HOLD_MOST   300
#define HOLD_QUIET  400                         /* no picture for so long: nothing to wait for */
static volatile int g_drawn;                    /* the number of the last frame on the screen, counted as g_frames */
static volatile int g_drawn_at, g_gap;          /* ms: when that was; the usual time between two, smoothed */
static int g_hold, g_hold_no, g_hold_at, g_hold_ms;
static int g_move;                              /* 1: the hooks below are in place */

static int now_ms(void) { return (int)(uint32_t)(clock_us(CLOCK_MONOTONIC) / 1000); }

/* the UI thread has carried out a step */
HIDDEN void ppace_step(void);
HIDDEN void ppace_step(void)
{
    int t = now_ms(), most = g_gap * 3 / 2;
    g_hold = 0;
    if (!g_move || pspec_full() || proll_on() || theme_pace() == PC_STOCK || t - g_drawn_at > HOLD_QUIET) return;
    if (*(const volatile uint8_t *)(uintptr_t)P_STOPPING) return;        /* phoenix moves the old record itself, below */
    g_hold_ms = most < HOLD_LEAST ? HOLD_LEAST : most > HOLD_MOST ? HOLD_MOST : most;
    g_hold_no = g_frames;
    g_hold_at = t;
    g_hold = 1;
}

/* While a position knob turns, phoenix (key up, 0x31e70) keeps the capture stopped,
 * draws the last record again at its new place after every step, and goes on when the
 * knob has rested for 200 to 400 ms (0x2f690, in its status timer): what is on the
 * screen is an old record for as long as somebody turns. With a capture and its picture
 * done in less than MOVE_GAP it can go on at once, as phoenix itself does after a step
 * of a scale knob: the next record is there sooner than the old one would be drawn
 * again. A slower one, Average (it would start afresh with every step), roll and scan,
 * a stopped scope and one that waits for a trigger stay with the old record. */
#define P_TURNING    0x9812dcu                  /* int: a position knob turned, the capture stands still */
#define P_READ_MODE  0x98d158u                  /* int: 0 normal, 1 roll, 2 scan */
#define P_ACQ_TYPE   0x98d154u                  /* int: 1 average */
#define MOVE_REDRAW  0x31c20u                   /* void (window): the last record once more */
#define MOVE_GO_ON   0x5abdcu                   /* void (void): acq_thread_resume() */
#define MOVE_V       0x320d8u                   /* the two calls of MOVE_REDRAW: vertical, */
#define MOVE_H       0x32318u                   /* horizontal */
#define MOVE_PAGE    0x8000u
#define ACCEL        0x27ba8u                   /* unsigned (unsigned steps): pkey_accel() */
#define MOVE_GAP     130                        /* ms */
int pla_call_hook(uint32_t site, uint32_t page, void *to) HIDDEN;      /* pla.c */
int pkeep_on(void) HIDDEN;                                             /* pkeep.c: Roll and Scan keep their samples */
unsigned pkey_accel(unsigned steps) HIDDEN;     /* pkey.c */

static void knob_moved(void *window) __attribute__((noinline));
static void knob_moved(void *window)
{
    int mode = *(const volatile int *)(uintptr_t)P_READ_MODE, up_down = (uint32_t)(uintptr_t)__builtin_return_address(0) == MOVE_V + 4;
    if (*(const volatile uint8_t *)(uintptr_t)P_RUNNING && (mode == 0 || (pkeep_on() && (mode == 1 || up_down))) &&
        *(const volatile int *)(uintptr_t)P_ACQ_TYPE != 1 && theme_pace() != PC_STOCK && !pspec_full() && !proll_on() &&
        g_gap && g_gap < MOVE_GAP && now_ms() - g_drawn_at < HOLD_QUIET) {
        *(volatile int *)(uintptr_t)P_TURNING = 0;
        ((void (*)(void))(uintptr_t)MOVE_GO_ON)();
        anolis_async_task_pause(*(void *const volatile *)(uintptr_t)P_DRAW, 0);
        return;
    }
    ((void (*)(void *))(uintptr_t)MOVE_REDRAW)(window);
}

/* 1: the next step has to wait */
HIDDEN int ppace_hold(void);
HIDDEN int ppace_hold(void)
{
    if (g_hold && g_drawn - g_hold_no > 0) g_hold = 0;
    if (g_hold && now_ms() - g_hold_at > g_hold_ms) {
        g_hold = 0;                             /* slower than it was (the trigger is lost: Auto waits 0.1 s): */
        if (g_gap < HOLD_MOST) g_gap *= 2;      /* the next step waits longer */
    }
    return g_hold;
}

/* ------------------------------------------------------------ a stopped scope rests */
#define REST_US     250000                      /* between two pictures of the same record */
#define AWAKE_MS    1000                        /* the usual rate, after the last thing that happened */
static volatile int g_awake;                    /* ms: when that was */
static volatile unsigned g_texts;               /* the overlay's state, as the drawing thread saw it last */

HIDDEN void ppace_awake(void);                  /* a key, a knob (pkey.c), a setting (below) */
static volatile int g_key;                      /* the same, and nothing else sets it */
HIDDEN void ppace_awake(void) { g_awake = g_key = now_ms(); }
HIDDEN int ppace_key_ms(void);
HIDDEN int ppace_key_ms(void) { return (int)((unsigned)(now_ms() - g_key) & 0x7fffffffu); }

static int resting(int mode)
{
    int t = now_ms();
    if (mode == PC_STOCK || *(const volatile uint8_t *)(uintptr_t)P_RUNNING || *(const volatile uint8_t *)(uintptr_t)P_PENDING ||
        pspec_full() || proll_on()) g_awake = t;
    return (unsigned)(t - g_awake) > AWAKE_MS;
}

/* before a capture; the thread has no lock */
static void before_capture(const void *t, int mode)
{
    if (queued()) {                             /* a new frame: the drawing thread need not wait for its next look */
        __sync_fetch_and_add(&g_frames, 1);
        syscall(SYS_futex, &g_frames, FUTEX_WAKE | FUTEX_PRIVATE_FLAG, 1, 0, 0, 0);
    }
    static int64_t start, cpu, avg;             /* of the capture before; its CPU time, smoothed */
    int64_t now = clock_us(CLOCK_MONOTONIC), c = clock_us(CLOCK_PROCESS_CPUTIME_ID);
    stats(now, c, mode);
    if (mode != PC_STOCK && !asked_to_pause(t)) {
        int64_t used = c - cpu;
        if (used >= 0 && used < 1000000) avg = avg ? (avg * 3 + used) / 4 : used;
        int64_t gap = avg * 100 / MODE[mode].share, least = MODE[mode].min_ms * 1000;
        if (gap < least) gap = least;
        int64_t most = 150000;                  /* never slower than about 7 a second by this */
        if (gap > most) gap = most;
        int wide = proll_on() > 1 || pspec_still();
        if (wide || proll_on()) gap = most = wide ? 2000000 : 300000;     /* the receiver streams in roll mode and covers the screen: nobody sees these, and
                                                 * each of them holds up the reader of the FPGA's ring. The radio with a USB
                                                 * stick wants the processor */
        long look = wide ? 25000 : 5000;        /* (each look empties the processor's cache) */
        int64_t usual = gap;
        unsigned texts = g_texts;
        int rest = resting(mode);
        if (rest) { gap = most = REST_US; look = 10000; }
        for (int64_t t1 = now; now - t1 < most; now = clock_us(CLOCK_MONOTONIC)) {
            if (rest && (!resting(mode) || g_texts != texts)) { rest = 0; gap = usual; look = 5000; }
            int64_t left = start + gap - now;
            if (asked_to_pause(t)) { ppace_awake(); break; }    /* a new setting: the capture after it starts at once */
            if (left <= 0) { if (!queued()) break; left = 2000; }
            nap_us(left > look ? look : left < 500 ? 500 : (long)left);
        }
    }
    start = now;
    cpu = c;
    ST.captures++;
}

/* before the drawing thread looks for a frame; it has no lock. Stock: only
 * the stats, to compare */
static void before_frame(const void *task, int mode)
{
    const void *t = *(const void *const *)((const char *)task + 0x1c);
    int64_t t0 = clock_us(CLOCK_MONOTONIC), now = t0;
    static int taken;                           /* the last time round there was a frame: it is on the screen now */
    if (taken) { g_drawn = *(volatile int *)&g_frames - queued(); g_drawn_at = (int)(uint32_t)(t0 / 1000); taken = 0; }
    int rest;
    while (mode != PC_STOCK && now - t0 < ((rest = resting(mode)) ? REST_US + 100000 : 100000)) {
        int n = *(volatile int *)&g_frames;
        if (rest) g_texts = povl_changes();     /* (only here: this thread also unmaps the overlay) */
        if (queued() || commands() || (t && asked_to_pause(t))) break;
        struct timespec look = { 0, proll_on() > 1 || pspec_still() ? 25000000 : rest ? 10000000 : 5000000 };  /* a frame ends the wait at once, the others are looked for */
        syscall(SYS_futex, &g_frames, FUTEX_WAIT | FUTEX_PRIVATE_FLAG, n, &look, 0, 0);
        now = clock_us(CLOCK_MONOTONIC);
    }
    if (queued()) {
        int64_t d = now - ST.last;
        if (ST.last && d < 2000000) {
            ST.frames++; ST.gap_sum += d; if (d > ST.gap_max) ST.gap_max = d;
            g_gap = g_gap ? (g_gap * 3 + (int)(d / 1000)) / 4 : (int)(d / 1000);
        }
        ST.last = now;
        taken = 1;
    }
}

/* ------------------------------------------------------------ waiting for a record */
static volatile pthread_t g_acq;                /* the acquisition thread */

/* instead of phoenix's question. In the acquisition thread a "no" comes after
 * a nap and a second look, so phoenix's loop around it turns at that pace;
 * its own limits (Auto's time, stop, a new setting) are looked at every time.
 * Also in Stock: through the kernel each question put this thread to sleep for
 * a moment, and that was all the time the drawing thread had. By hand
 * (pbulk_short()) a question takes no nap of its own: without one here a real
 * scope drew 18 frames a second in place of 25 */
static int wait_ready(void)
{
    static int64_t since, last;                 /* the first "no" of this capture; the latest one, 0: none */
    static int coarse;                          /* a kernel whose naps are far longer: no naps */
    int (*read16)(int, uint16_t *) = (int (*)(int, uint16_t *))READ16;
    uint16_t v = 0;
    int mine = g_on && !coarse && pthread_equal(g_acq, pthread_self());
    int64_t now = mine ? clock_us(CLOCK_MONOTONIC) : 0;
    if (!mine || !last || now - last > 500) {   /* (otherwise the last answer is a moment old) */
        read16(0x0d, &v);
        if (!mine || v & 2) { if (mine) last = 0; return v >> 1 & 1; }
        if (!last || now - last > 20000) since = now;
    }
    long us = (long)((now - since) / 8);
    us = us < 500 ? 500 : us > 2000 ? 2000 : us;
    int still = pspec_still();
    if (still) us = 20000;                      /* (nobody waits for this record) */
    nap_us(us);
    last = clock_us(CLOCK_MONOTONIC);
    static int slow;
    if (last - now > us + 6000 && !still) { if (++slow > 20) coarse = 1; } else slow = 0;
    v = 0;
    read16(0x0d, &v);
    if (v & 2) last = 0;
    return v >> 1 & 1;
}

static int jump(uint32_t at, void *to)
{
    uintptr_t pg = at & ~0xfffu, len = (at + 8 - pg + 0xfff) & ~0xfffu;
    if (syscall(SYS_mprotect, pg, len, PROT_READ | PROT_WRITE | PROT_EXEC)) return -1;
    volatile uint32_t *f = (volatile uint32_t *)(uintptr_t)at;
    f[1] = (uint32_t)(uintptr_t)to;
    f[0] = 0xe51ff004;                          /* ldr pc, [pc, #-4] */
    syscall(SYS_mprotect, pg, len, PROT_READ | PROT_EXEC);
    syscall(0x0f0002, pg, pg + len, 0);         /* __ARM_NR_cacheflush */
    return 0;
}

/* ------------------------------------------------------------ the hooks */
typedef void (*wait_t)(void *);

void util_thread_wait_if_pause_begain(void *t)
{
    static wait_t real;
    if (!real) real = (wait_t)phook_real_fn("libanolis", "util_thread_wait_if_pause_begain");
    if (g_on && t && t == *(void *const volatile *)(uintptr_t)P_ACQ) { g_acq = pthread_self(); before_capture(t, pace_now()); }
    if (real) real(t);
}

void anolis_async_task_wait_if_pause_begain(void *task)
{
    static wait_t real;
    if (!real) real = (wait_t)phook_real_fn("libanolis", "anolis_async_task_wait_if_pause_begain");
    if (g_on && task && task == *(void *const volatile *)(uintptr_t)P_DRAW) before_frame(task, pace_now());
    if (real) real(task);
}

/* phoenix's nap when a capture gave no frame: nothing triggered, or a
 * setting cut the capture short. In the second case the setting is done a
 * few ms later, and the nap (0.1 s, often 0.6 s) held up the new trace, the
 * new time base on the screen and the next step of the knob. Here it ends
 * with the setting. (25 ms, for the first nap of the two: should the flag
 * ever stay up, no spinning.) */
static void nap_no_frame(useconds_t us)
{
    static int64_t woken;
    int64_t now = clock_us(CLOCK_MONOTONIC), end = now + us;
    while (now < end) {
        nap_us(end - now > 4000 ? 4000 : (long)(end - now));
        now = clock_us(CLOCK_MONOTONIC);
        if (*(const volatile uint8_t *)(uintptr_t)P_RESUMED == 1 && (us > 100000 || now - woken > 25000)) { woken = now; return; }
    }
}

int usleep(useconds_t us)
{
    uint32_t lr = (uint32_t)(uintptr_t)__builtin_return_address(0);
    if (g_on && (lr == LR_NONE || lr == LR_NONE2) && pace_now() != PC_STOCK) { nap_no_frame(us); return 0; }
    if (g_on && (lr == LR_DRAW || lr == LR_FULL) && pace_now() != PC_STOCK) {
        if (lr == LR_DRAW) return 0;            /* before_frame() has waited */
        /* A screen of dsomod's covers all and wants nothing from the FPGA (the
         * radio with a USB stick): phoenix has a record that nobody will draw,
         * and only looks again and again whether it may go on. That took a
         * tenth of the processor; ten times a second is enough. */
        if (pspec_still()) { for (int i = 0; i < 10 && queue_full() && !*(const volatile uint8_t *)(uintptr_t)P_STOPPING; i++) nap_us(10000); return 0; }
        for (unsigned i = 0; i < us / 2000 && queue_full() && !*(const volatile uint8_t *)(uintptr_t)P_STOPPING; i++) nap_us(2000);
        return 0;
    }
    struct timespec t = { us / 1000000, (long)(us % 1000000) * 1000 };
    return nanosleep(&t, 0);                    /* (libc's, which a thread can be cancelled in) */
}

/* ------------------------------------------- refreshes asked for while paused */
/* phoenix's SCPI commands (so also the web page) pause the drawing task, change a
 * setting and let the task go on. What the change asks to be refreshed goes through
 * the same task (anolis_async_task_publish_progress), and libanolis drops it without
 * a word while the task is paused. After :CHANnel<n>:OFFSet the channel's zero marker
 * and the trigger marker at the left edge stayed at the old place in this way until
 * something else refreshed them. Here the dropped one is remembered and asked for
 * when the task goes on. The numbers are phoenix's (0x2b93c): 5 one box, 3 the
 * markers, 6 both, 9 everything. */
#define T_PAUSED 0x20u                          /* int in the task: paused */
static int g_keep;                              /* the code is the known one */
static volatile int g_lost;                     /* 6 or 9: dropped while paused */
typedef void (*task_int_t)(void *, int);

static task_int_t real_publish(void)
{
    static task_int_t real;
    if (!real) real = (task_int_t)phook_real_fn("libanolis", "anolis_async_task_publish_progress");
    return real;
}

static task_int_t real_pause(void)
{
    static task_int_t real;
    if (!real) real = (task_int_t)phook_real_fn("libanolis", "anolis_async_task_pause");
    return real;
}

void anolis_async_task_publish_progress(void *task, int n)
{
    if (g_keep && task && task == *(void *const volatile *)(uintptr_t)P_DRAW &&
        *(const volatile int *)((const char *)task + T_PAUSED) && (n == 3 || n == 5 || n == 6 || n == 9)) {
        int want = n == 9 ? 9 : 6;
        if (g_lost < want) g_lost = want;
        /* the task went on between the look and the note: ask now */
        if (*(const volatile int *)((const char *)task + T_PAUSED)) return;
        n = __sync_lock_test_and_set(&g_lost, 0);
        if (!n) return;
    }
    if (real_publish()) real_publish()(task, n);
}

void anolis_async_task_pause(void *task, int on)
{
    ppace_awake();                              /* a setting changes */
    if (real_pause()) real_pause()(task, on);
    if (on || !g_keep || !task || task != *(void *const volatile *)(uintptr_t)P_DRAW) return;
    int n = __sync_lock_test_and_set(&g_lost, 0);
    if (n && real_publish()) real_publish()(task, n);
}

static void keep_start(void)
{
    static const struct { uint32_t at, word; } K[] = {
        { 0x2b968, 0xe3540003 }, { 0x2b978, 0xe3540005 }, { 0x2b980, 0xe3540006 }, { 0x2b988, 0xe3540009 }, /* the refresh's numbers */
    };
    for (unsigned i = 0; i < sizeof K / sizeof K[0]; i++)
        if (*(const volatile uint32_t *)(uintptr_t)K[i].at != K[i].word) {
            phook_report_at("refresh", "stock", "code word at ", K[i].at, " differs: markers may stay behind after SCPI commands");
            return;
        }
    /* ldr r2, [r0, #32] and str r1, [r0, #32]: the pause flag's place */
    if (!real_publish() || !real_pause() || *(const volatile uint32_t *)(uintptr_t)real_publish() != 0xe5902020u ||
        ((const volatile uint32_t *)(uintptr_t)real_pause())[1] != 0xe5801020u) {
        phook_report("refresh", "stock", "libanolis differs: markers may stay behind after SCPI commands");
        return;
    }
    g_keep = 1;
    phook_report("refresh", "on", "markers and boxes follow SCPI commands");
}

static void move_start(void);
static uint32_t fnv1a(uint32_t at, uint32_t n)
{
    const volatile uint8_t *p = (const volatile uint8_t *)(uintptr_t)at;
    uint32_t h = 0x811c9dc5u;
    for (uint32_t i = 0; i < n; i++) h = (h ^ p[i]) * 0x01000193u;
    return h;
}

/* from phook.c's background hook, once (phoenix 20250418, not in safe mode) */
HIDDEN void ppace_start(void)
{
    static int started;
    if (started) return;
    started = 1;
    keep_start();
    uint32_t bad = 0;
    for (unsigned i = 0; i < sizeof CHECK / sizeof CHECK[0] && !bad; i++)
        if (*(const volatile uint32_t *)(uintptr_t)CHECK[i].at != CHECK[i].word) bad = CHECK[i].at;
    for (unsigned i = 0; i < sizeof FN / sizeof FN[0] && !bad; i++)
        if (fnv1a(FN[i].at, FN[i].n) != FN[i].fnv) bad = FN[i].at;
    if (bad) { phook_report_at("pace", "stock", "the code at ", bad, " differs: phoenix's own rhythm"); return; }
    if (!phook_real_fn("libanolis", "util_thread_wait_if_pause_begain") ||
        !phook_real_fn("libanolis", "anolis_async_task_wait_if_pause_begain")) {
        phook_report("pace", "stock", "libanolis has no thread pause functions");
        return;
    }
    g_on = 1;
    jump(READY, (void *)wait_ready);            /* (fails: phoenix asks without a break, as before) */
    phook_report("pace", "on", "even frames, time left for the menus (Display > Refresh)");
    move_start();
}

static void move_start(void)
{
    static const struct { uint32_t at, n, fnv; } C[] = {
        { 0x320bc, 72, 0x4f400e61 }, { 0x322fc, 68, 0x91a201f4 }, { MOVE_REDRAW, 44, 0x76e35c82 },
        { 0x2f690, 172, 0xd18870d4 }, { MOVE_GO_ON, 52, 0x5a384df5 }, { ACCEL, 56, 0xfa81bd01 },
    };
    for (unsigned i = 0; i < sizeof C / sizeof C[0]; i++)
        if (fnv1a(C[i].at, C[i].n) != C[i].fnv) {
            phook_report_at("move", "stock", "code at ", C[i].at, " differs: the trace stands still while a position knob turns");
            return;
        }
    if (jump(ACCEL, (void *)pkey_accel) || pla_call_hook(MOVE_V, MOVE_PAGE, (void *)knob_moved) || pla_call_hook(MOVE_H, MOVE_PAGE, (void *)knob_moved)) {
        phook_report("move", "stock", "no page at 0x8000: the trace stands still while a position knob turns");
        return;
    }
    g_move = 1;
    phook_report("move", "on", "captures go on while a position knob turns");
}
