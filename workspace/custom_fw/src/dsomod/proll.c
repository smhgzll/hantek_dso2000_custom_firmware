/* proll.c - nograb.so: the receiver's stream without gaps (docs/SDR.md,
 * "Gapless"; phoenix 20250418 only).
 *
 * In roll mode the FPGA does not stop after a capture: it writes its small
 * memory (80 KB) as a ring for ever, and R 0x0e says where it is (in 8 bytes).
 * Its long memory is not written then (measured on a real DSO2D15: what was
 * read there was old and repeated itself). So the ring has to be read as fast
 * as it is written, with 41 ms of room at 2 MSa/s.
 *
 * A thread of its own does that. While it streams it runs at real-time
 * priority, reads what came by DMA (pbulk.c; the next piece flies while the
 * last one is mixed), mixes it down at once (ddc.h) and leaves the pairs in the
 * shared memory, all of liq[] as one ring of ddc.h's 32-bit pairs (spec_shm.h, sq_*), where the
 * receiver takes them. If the writer comes round to where it reads, the place
 * is given up and it starts again at the writer: a gap, counted (sq_over,
 * sq_gap).
 *
 * The rate is the receiver's (dreq.div): W 0x02 and 0x03, then phoenix's own
 * arm word again (pdeep_rearm), since phoenix arms roll mode only when it
 * starts it. phoenix goes on with roll mode for its own screen, which the
 * receiver covers meanwhile.
 *
 * It takes care of itself: more than 80 % of the processor for two seconds,
 * and it stops (sq_state -1, the reason in the hooks' report).
 */
#define _GNU_SOURCE
#include <sched.h>
#include <stdint.h>
#include <string.h>
#include <time.h>
#include <sys/syscall.h>
#include <unistd.h>
#include "spec_shm.h"
#include "ddc.h"
#include "pbulk.h"

_Static_assert(__builtin_offsetof(spec_shm_t, liq) % 8 == 0 && sizeof(((spec_shm_t *)0)->liq) == (size_t)SPEC_RING * 8, "the stream's ring");

#define HIDDEN __attribute__((visibility("hidden")))
void phook_report(const char *name, const char *state, const char *detail) HIDDEN;
spec_shm_t *pspec_hold(void) HIDDEN;
void pspec_drop(void) HIDDEN;
int pdeep_on(void) HIDDEN;
int pdeep_rearm(uint32_t div) HIDDEN;

#define THREAD   0x1a998u               /* pthread_create@plt */
#define READ16   0xbf3f0u               /* int (int reg, uint16_t *) */
#define REGS     0x9bffacu              /* uint16_t[]: each W register as written last */
#define RUNNING  0x98d164u              /* u8 */
#define RING     0x14000u               /* the small memory, bytes */
#define PIECE    PBULK_PIECE
#define BATCH    (4 * PIECE)            /* read in one go: a fifth of the ring, 10 ms at 1.6 MSa/s */

static int64_t clk(int c)
{
    struct timespec t;
    syscall(SYS_clock_gettime, c, &t);
    return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}
static void nap(long us) { struct timespec t = { us / 1000000, (us % 1000000) * 1000 }; syscall(SYS_nanosleep, &t, 0); }
static uint32_t writer(void) { uint16_t v = 0; ((int (*)(int, uint16_t *))READ16)(0x0e, &v); return ((uint32_t)v << 3) % RING; }
static int in_roll(void)
{
    return (((const volatile uint16_t *)(uintptr_t)REGS)[0x2c] >> 1 & 3) == 1 && *(const volatile uint8_t *)(uintptr_t)RUNNING;
}

static void prio(int rt)
{
    struct sched_param p = { .sched_priority = rt ? 10 : 0 };
    syscall(SYS_sched_setscheduler, (int)syscall(SYS_gettid), rt ? SCHED_FIFO : SCHED_OTHER, &p);
}

static volatile int g_streams;
HIDDEN int proll_on(void);
int proll_on(void) { return g_streams; }

static uint8_t g_buf[2][PIECE + 16] __attribute__((aligned(4)));
static int32_t g_iq[2 * (PIECE / 2 + 8)];
static ddc_t g_dd;
static int g_lo, g_hi, g_clip;

/* a piece as the FPGA wrote it: mixed down, into the ring */
static void mix(spec_shm_t *s, const uint8_t *x, uint32_t n)
{
    for (uint32_t j = 0; j < n; j += 16) {
        int v = x[j];
        if (v < g_lo) g_lo = v;
        if (v > g_hi) g_hi = v;
        if (v == 0 || v == 255) g_clip++;
    }
    int k = ddc_run(&g_dd, x, (int)n, g_iq, PIECE / 2 + 8);
    uint32_t w = s->sq_w;
    int32_t *ring = (int32_t *)(void *)&s->liq[0][0];
    for (int j = 0; j < 2 * k; j += 2, w++) {
        int32_t *o = ring + 2 * (w & (SPEC_RING - 1));
        o[0] = g_iq[j]; o[1] = g_iq[j + 1];
    }
    __sync_synchronize();
    s->sq_w = w;
}

static void fail(spec_shm_t *s, uint32_t id, const char *why)
{
    s->sq_id = id;
    s->sq_state = -1;
    phook_report("roll", "off", why);
}

static int wanted(spec_shm_t *s, uint32_t id)
{
    return s->dreq.seq == id && s->on && s->full == 2 && clk(CLOCK_MONOTONIC) - s->alive_us < SPEC_ALIVE_US && in_roll();
}

static void stream(spec_shm_t *s)
{
    spec_dreq_t q = s->dreq;
    __sync_synchronize();
    int same = s->sq_id == q.seq;                       /* (again after phoenix left roll mode for a moment) */
    if (!q.seq || (q.seq & 1) || s->dreq.seq != q.seq || !q.roll || (same && s->sq_state < 0)) return;
    if (q.m < 2 || q.m > DDC_MAXM || q.d2 < 1 || q.d2 > SPEC_LONG_D2 || q.div < 20 || q.div > 25000 || !(q.fs > 0)) {
        fail(s, q.seq, "the receiver asked for a stream that cannot be had");
        return;
    }
    if (!in_roll()) return;                              /* (the receiver switches phoenix to roll mode: soon) */
    if (pdeep_rearm((uint32_t)q.div)) { fail(s, q.seq, "the rate could not be written to the FPGA"); return; }
    nap(5000);
    double fs = 250e6 / q.div;
    ddc_start(&g_dd, s->mix, q.step, q.m, q.d2);
    if (!same) s->sq_w = s->sq_over = 0;
    else s->sq_over++;
    s->sq_gap = s->sq_w;
    s->sq_fill = s->sq_cpu = 0;
    s->sq_state = 1;
    __sync_synchronize();
    s->sq_id = q.seq;
    phook_report("roll", "on", "the receiver's stream without gaps: roll mode, its ring read as it is written");
    prio(1);
    g_streams = 1;
    pbulk_begin();
    uint32_t rd = writer() & ~7u, fill = 0;
    int first = 1, nb = 0, hot = 0;
    int64_t t0 = clk(CLOCK_MONOTONIC), c0 = clk(CLOCK_THREAD_CPUTIME_ID);
    g_lo = 255; g_hi = 0; g_clip = 0;
    while (wanted(s, q.seq)) {
        uint32_t wp = writer(), lag = (wp + RING - rd) % RING;
        if (lag > fill) fill = lag;
        if (lag > RING - 2 * PIECE) {                    /* the writer is about to come round: start again behind it */
            s->sq_over++;
            s->sq_gap = s->sq_w;
            rd = wp & ~7u;
            continue;
        }
        if (lag < BATCH) {
            long us = (long)((BATCH - lag) * 1e6 / fs);
            nap(us < 1000 ? 1000 : us > 20000 ? 20000 : us);
        } else {
            /* what is there, a piece at a time; the next one flies while this one is mixed. While the
             * first one flies there is nothing to mix, so others get the processor. (Woken for every
             * single piece, it waited for each of them: 45 % of a real scope's processor at 1.55 MSa/s) */
            uint32_t fly = 0, got = 0;
            int fb = 0, gb = 0;
            while (lag >= PIECE || fly) {
                if (fly) { pbulk_finish(); got = fly; gb = fb; fly = 0; }
                if (lag >= PIECE) {
                    uint32_t n = PIECE;
                    if (n > RING - rd) n = RING - rd;
                    if (first) { pbulk_check(rd, g_buf[nb], n, 0); first = 0; }       /* (read at once: mixed in the next round) */
                    else pbulk_start(rd, g_buf[nb], n, 0);
                    fly = n; fb = nb; nb ^= 1;
                    rd = (rd + n) % RING;
                    lag -= n;
                }
                if (got) { mix(s, g_buf[gb] + 16, got); got = 0; }
                else if (fly && pbulk_mhz() >= 100) nap(200);
            }
        }
        int64_t t = clk(CLOCK_MONOTONIC);
        if (t - t0 >= 1000000) {                         /* once a second: how it goes */
            int64_t c = clk(CLOCK_THREAD_CPUTIME_ID);
            int cpu = (int)((c - c0) * 1000 / (t - t0));
            s->sq_cpu = cpu;
            s->sq_fill = (int32_t)((uint64_t)fill * 1000 / RING);
            s->sq_lo = g_lo - 128; s->sq_hi = g_hi - 128; s->sq_clip = g_clip * 16;
            g_lo = 255; g_hi = 0; g_clip = 0; fill = 0;
            t0 = t; c0 = c;
            if (cpu > 800 && ++hot >= 2) { pbulk_end(); g_streams = 0; prio(0); fail(s, q.seq, "the processor could not keep up: the stream stopped"); return; }
            if (cpu <= 800) hot = 0;
        }
    }
    pbulk_end();
    g_streams = 0;
    prio(0);
    s->sq_state = 0;
}

static void *main_loop(void *u)
{
    for (;;) {
        nap(50000);
        if (!pdeep_on()) continue;
        spec_shm_t *s = pspec_hold();
        if (s && s->full == 2 && s->dreq.roll) stream(s);
        pspec_drop();
    }
    return u;
}

/* from phook.c's background hook, once, after pdeep_start() */
HIDDEN void proll_start(void);
void proll_start(void)
{
    static int started;
    unsigned long tid;
    if (started || !pdeep_on()) return;
    started = 1;
    if (((int (*)(unsigned long *, void *, void *(*)(void *), void *))THREAD)(&tid, NULL, main_loop, NULL))
        phook_report("roll", "off", "no thread for the stream");
}
