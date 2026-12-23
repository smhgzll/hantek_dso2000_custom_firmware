/* pgen.c - nograb.so: the receiver's sound out of the signal generator
 * (docs/SDR.md, "Sound at GEN OUT"; phoenix 20250418 only).
 *
 * The receiver (sdr_job.c) sets the generator up through phoenix: a burst
 * that is started by hand, so that it waits. A thread here clears its wave
 * table, starts it, and then writes the sound into the table, a quarter at a
 * time, each right after it was played (gensnd.h). A quarter is 2 KB and takes
 * the FPGA's port for a third of a millisecond, 30 to 40 times a second: 1 %.
 *
 * Measured on a real DSO2D15 (its output seen by an open input beside it):
 * the table can be written while the output runs, one quarter after the other
 * with other transfers between them; a burst starts at the table's first
 * point; a start while one runs is not taken. So before it starts again the
 * old burst is brought to its end: at 50 million rounds a second it has none
 * left after two milliseconds, with nothing but zeros in the table.
 *
 * The rate is the FPGA's, and in Gapless the sound comes at the FPGA's pace
 * too, so it never runs dry. The place in the table goes by the processor's
 * clock, corrected by what the stream's reader sees of the FPGA's
 * (proll_clock()). An RTL-SDR stick's sound comes without a stream: then it
 * starts again now and then, in a quiet moment (again()).
 */
#define _GNU_SOURCE
#include <math.h>
#include <sched.h>
#include <stdint.h>
#include <string.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#include "spec_shm.h"
#include "gensnd.h"
#include "pbulk.h"

_Static_assert(sizeof(((spec_shm_t *)0)->gs_pcm) == GS_RING * 2 && sizeof(((spec_shm_t *)0)->gs_at) == GS_SEGS * 4, "gensnd.h's ring");

#define HIDDEN __attribute__((visibility("hidden")))
void phook_report(const char *name, const char *state, const char *detail) HIDDEN;
spec_shm_t *pspec_hold(void) HIDDEN;
void pspec_drop(void) HIDDEN;
int pdeep_on(void) HIDDEN;
int pdeep_pict(void) HIDDEN;
int pdeep_send(const uint8_t *b, unsigned n) HIDDEN;
uint32_t proll_clock(double *sec, int64_t *t) HIDDEN;

#define THREAD   0x1a998u               /* pthread_create@plt */
#define WRITE    0xbf6a8u               /* int (int reg, int value) */
#define REGS     0x9bffacu              /* uint16_t[]: each W register as written last */
#define HZ       (281474976710656.0 / 200e6)     /* the frequency word: 2^48 at the FPGA's 200 MHz */
#define ROUNDS   65536.0                /* of a burst, the most W 0x4f holds */

static int64_t now_us(void)
{
    struct timespec t;
    syscall(SYS_clock_gettime, CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}
static void nap(long us) { struct timespec t = { us / 1000000, (us % 1000000) * 1000 }; syscall(SYS_nanosleep, &t, 0); }
static void wr(int reg, uint32_t v) { ((int (*)(int, int))WRITE)(reg, (int)(v & 0xffff)); }
static void prio(int rt)                 /* before the stream's reader: it has little to do, and that at its time */
{
    struct sched_param p = { .sched_priority = rt ? 11 : 0 };
    syscall(SYS_sched_setscheduler, (int)syscall(SYS_gettid), rt ? SCHED_FIFO : SCHED_OTHER, &p);
}

static gs_t G;
static volatile int g_busy;              /* the table is being written now and then: the FPGA cannot make its small picture of a long record (pdeep.c) */
HIDDEN int pgen_busy(void); int pgen_busy(void) { return g_busy; }
static uint8_t g_frame[2 + 2 * GS_Q] __attribute__((aligned(4)));
static int g_bad;                        /* quarters that could not be sent, in a row */

static void word(double hz)
{
    uint64_t w = (uint64_t)(hz * HZ + 0.5);
    wr(0x52, (uint32_t)w); wr(0x53, (uint32_t)(w >> 16)); wr(0x54, (uint32_t)(w >> 32));
}

/* the next quarter: the first of the table says so, the others follow it */
static void quarter(uint32_t k, const int16_t *x)
{
    g_frame[0] = 0xa9; g_frame[1] = !(k & 3);
    for (int i = 0; i < GS_Q; i++) { g_frame[2 + 2 * i] = (uint8_t)x[i]; g_frame[3 + 2 * i] = (uint8_t)(x[i] >> 8 & 15); }
    int r = pbulk_table(g_frame, sizeof g_frame);
    if (r > 0) r = pdeep_send(g_frame, sizeof g_frame);              /* the fast way is off: the kernel's */
    g_bad = r ? g_bad + 1 : 0;
}

static void silence(void)
{
    static const int16_t none[GS_Q];
    for (uint32_t k = 0; k < 4; k++) quarter(k, none);
    word(50e6);
    nap(3000);
}

static void input(const spec_shm_t *s, gs_in_t *in)
{
    *in = (gs_in_t){ s->gs_pcm, s->gs_w, s->gs_flush, s->gs_pre, s->gs_nseg, s->gs_at, s->gs_rate };
    __sync_synchronize();
}

static struct { uint32_t ep; double sec0, off; int64_t t0, t; } C;   /* the FPGA's clock: the stream it is from, its first look, how much faster it is */

/* the time since the last call, by the FPGA's clock as far as it is known */
static double passed(void)
{
    static double was;
    static uint32_t was_ep;
    static int64_t was_t;
    double sec;
    int64_t at, t = now_us();
    uint32_t ep = proll_clock(&sec, &at);
    double d = (double)(t - was_t) * 1e-6 * (1 + C.off);
    if (ep) {
        double here = sec + (double)(t - at) * 1e-6;
        if (ep != C.ep) { C.ep = ep; C.sec0 = sec; C.t0 = at; }
        else if (at - C.t0 > 5000000) {
            double q = (sec - C.sec0) / ((double)(at - C.t0) * 1e-6) - 1;
            if (fabs(q) < 1e-3) C.off = q;
        }
        if (ep == was_ep && fabs(here - was - d) < 0.05) d = here - was;
        was = here;
    }
    was_ep = ep; was_t = t;
    return d < 0 ? 0 : d;
}

static int wanted(const spec_shm_t *s, uint32_t id) { return s->gs_on == id && s->on && s->full == 2 && now_us() - s->alive_us < SPEC_ALIVE_US; }

/* phoenix answers the command and sets the generator later: its table first, then the burst by hand and the output. While the
 * receiver's stream runs that takes about two seconds (docs/FPGA_INTERFACE.md) */
#define WAIT_S   10
static int set_up(const spec_shm_t *s, uint32_t id)
{
    const volatile uint16_t *reg = (const volatile uint16_t *)(uintptr_t)REGS;
    int64_t t = now_us();
    while ((reg[0x51] & 7) != 4 || (reg[0x50] & 3)) {
        if (!wanted(s, id) || now_us() - t > WAIT_S * 1000000) return -1;
        nap(20000);
    }
    nap(50000);
    return 0;
}

/* does a stream tell the FPGA's clock now? (its reader may just be writing it) */
static int clocked(void)
{
    double sec;
    int64_t at;
    for (int i = 0; i < 5; i++) { if (proll_clock(&sec, &at)) return 1; nap(300); }
    return 0;
}

/* how long it can play until the clocks may be a quarter's third apart, s: not known, or from a stream some time ago */
static double again(void) { return C.ep ? 600 : 60; }

static int start(const spec_shm_t *s, int first)
{
    gs_in_t in;
    int16_t x[GS_Q];
    const volatile uint16_t *reg = (const volatile uint16_t *)(uintptr_t)REGS;
    uint16_t mode = reg[0x51] & 0xffbf;
    if ((mode & 7) != 4 || (reg[0x50] & 3)) return -1;
    prio(1);
    G.p += passed() * G.rate;
    gs_again(&G);                                                     /* (as far as it played) */
    wr(0x56, 1);
    silence();
    wr(0x4f, 0xffff);
    input(s, &in);
    double r = gs_rate_at(&in, G.rd);
    G.rate = r > 0 ? r : 32000;
    if (first) G.run = 0;
    G.wait = clocked() ? GS_WAIT : GS_FREE;
    word(G.rate / (4 * GS_Q));
    for (int i = 0; i < 4; i++) { uint32_t k = G.k; gs_fill(&G, &in, x); G.next = 0; quarter(k, x); }
    wr(0x51, mode | 0x40);
    passed();
    nap(60);
    wr(0x51, mode);
    return g_bad ? -1 : 0;
}

static void play(spec_shm_t *s)
{
    const uint32_t id = s->gs_on;
    gs_in_t in;
    int16_t x[GS_Q];
    if (!id || id == s->gs_done || !wanted(s, id)) return;
    memset(&G, 0, sizeof G);
    G.rd = s->gs_flush;
    g_bad = 0;
    g_busy = 1;
    int bad = set_up(s, id);
    uint32_t w = s->gs_w, pre = s->gs_pre;
    if (pre && w - G.rd > pre && (int32_t)(w - pre - G.rd) > 0) G.rd = w - pre;      /* (what came meanwhile would only make it later) */
    if (!bad) bad = start(s, 1);
    int64_t since = now_us();
    s->gs_state = bad ? -1 : 1;
    while (!bad && wanted(s, id)) {
        long us = gs_wait(&G);
        nap(us < 500 ? 500 : us > 30000 ? 30000 : us);
        G.p += passed() * G.rate;
        while (gs_due(&G)) {
            input(s, &in);
            uint32_t k = G.k;
            gs_fill(&G, &in, x);
            quarter(k, x);
            if (G.next > 0) {                                         /* (its samples are zeros now) */
                word(G.next / (4 * GS_Q));
                G.p += passed() * G.rate;
                G.rate = G.next;
            }
            G.p += passed() * G.rate;
        }
        s->gs_under = G.under; s->gs_late = G.late; s->gs_rd = G.rd;
        if (g_bad > 3) { bad = 1; break; }
        /* again from the table's start: before the burst is over, and where no stream tells the FPGA's clock now and then */
        double sec = (double)(now_us() - since) / 1e6;
        int still = !G.run && G.p >= (double)GS_Q * G.still;
        if (G.p > (ROUNDS - (still ? 6000 : 100)) * 4 * GS_Q || ((still ? sec > 90 && s->gs_w == G.rd : gs_quiet(&G, sec, again())) && !clocked())) {
            bad = start(s, 0);
            since = now_us();
        }
    }
    silence();
    wr(0x56, 0);
    prio(0);
    __sync_synchronize();
    g_busy = 0;
    s->gs_done = id;
    if (bad) phook_report("gen-sound", "off", g_bad ? "the FPGA's port did not take the generator's table" : "the generator is not set to a burst by hand");
    else phook_report("gen-sound", "on", "the receiver's sound out of the generator, written into its table while it plays");
    __sync_synchronize();
    s->gs_state = bad ? -1 : 0;
}

static void *main_loop(void *u)
{
    for (;;) {
        nap(100000);
        spec_shm_t *s = pspec_hold();
        if (s && s->full == 2 && s->gs_on) play(s);
        pspec_drop();
    }
    return u;
}

/* from phook.c's background hook, once, after proll_start() */
HIDDEN void pgen_start(void);
void pgen_start(void)
{
    static int started;
    unsigned long tid;
    if (started || !pdeep_on() || !pdeep_pict()) return;
    started = 1;
    if (((int (*)(unsigned long *, void *, void *(*)(void *), void *))THREAD)(&tid, NULL, main_loop, NULL)) phook_report("gen-sound", "off", "no thread for it");
}
