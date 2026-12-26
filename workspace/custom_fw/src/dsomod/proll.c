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
 * A fast stream (dreq.wide; 8 to 10 MSa/s, where the ring is full after 8 to
 * 10 ms) goes another way: a third of the ring in one go (pbulk_lstart(): 12 of
 * the wire's 12.5 MB a second), ddcw.h instead of ddc.h, and the thread sleeps
 * while the next piece flies and there is nothing to mix. Each time it wakes up
 * the CPU empties its cache (it does so between any two programs), so the
 * pieces are as long as the memory allows.
 *
 * A stream with parts left out (dreq.run; 13 to 32 MSa/s) is faster than the
 * wire, for stations that others cover at 10 MSa/s: a run of half a millisecond
 * is read, then as much is left out as the FPGA writes in that time, and so on.
 * Every run is mixed as a stream of its own, and where it began is noted
 * (sq_run), so the receiver knows to the sample what is missing.
 *
 * With short holes (dreq.period; the kernel's module dsomod_ring) the same rates
 * are read in runs of about a thousand samples, ten thousand times a second: a
 * list of up to 64 reads goes to the module at once, and the port's interrupt
 * starts one after the other. Between two of them the signal goes unheard for
 * 60 us only, so short that the receiver can follow a station's phase through it
 * (fmh.c): nothing is missing in the sound. Each run becomes a handful of points
 * here (ddch.h).
 *
 * The TV (dreq.raw) wants the samples themselves, at 17 to 32 MSa/s with parts
 * left out: they go to the shared memory as they are, a ring of bytes.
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
#include "ddcw.h"
#include "ddch.h"
#include "fmh.h"
#include "pbulk.h"
#include "../../kernel/ring/dsomod_ring.h"

_Static_assert(sizeof(((spec_shm_t *)0)->wtab) == sizeof(((ddcw_t *)0)->tab), "ddcw.h's table");
_Static_assert(__builtin_offsetof(spec_shm_t, liq) % 8 == 0 && sizeof(((spec_shm_t *)0)->liq) == (size_t)SPEC_RING * 8, "the stream's ring");

#define HIDDEN __attribute__((visibility("hidden")))
void phook_report(const char *name, const char *state, const char *detail) HIDDEN;
spec_shm_t *pspec_hold(void) HIDDEN;
void pspec_drop(void) HIDDEN;
int pdeep_on(void) HIDDEN;
int pdeep_rearm(uint32_t div) HIDDEN;
int pdeep_regs(uint8_t reg, const uint16_t *v, int n) HIDDEN;
int pdeep_arm(int64_t *t) HIDDEN;

#define THREAD   0x1a998u               /* pthread_create@plt */
#define READ16   0xbf3f0u               /* int (int reg, uint16_t *) */
#define READ32   0xbf43cu               /* int (int reg, uint32_t *) */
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
/* R 0x0e is one late: what is read is where the writer was when the port was used last (seen on the scope: read three times 20 us
 * apart after a pause, the third said where it was at the second one's time, the first where it was before the pause). In a stream
 * that reads all the time that is the start of the piece before, 2.4 ms ago, and nobody noticed; after a pause it is anywhere.
 * So twice, and 512 bytes less, never more than what is there */
static uint32_t writer_now(void) { writer(); return (writer() + RING - 512) % RING; }

/* the FPGA's clock against the processor's, for the generator (pgen.c): how much the writer has written since the stream
 * began, from its place in the ring and the time that went by. t: when it was there */
static struct { volatile uint32_t seq; uint32_t ep; int64_t t; uint64_t n; double fs; } g_ck;
static void clock_new(double fs) { g_ck.seq++; __sync_synchronize(); g_ck.t = 0; g_ck.fs = fs; if (!++g_ck.ep) g_ck.ep = 1; __sync_synchronize(); g_ck.seq++; }
static void clock_at(uint32_t wp, int64_t t)
{
    uint64_t n = wp;
    if (g_ck.t) {
        uint64_t about = g_ck.n + (uint64_t)((double)(t - g_ck.t) * 1e-6 * g_ck.fs);
        int32_t off = (int32_t)((wp + RING - (uint32_t)(about % RING)) % RING);
        n = about + (uint64_t)(int64_t)(off > (int32_t)RING / 2 ? off - (int32_t)RING : off);
    }
    g_ck.seq++; __sync_synchronize();
    g_ck.n = n; g_ck.t = t;
    __sync_synchronize(); g_ck.seq++;
}
/* the stream's number and the seconds it has run at *t; 0: there is none, or it is being written just now */
HIDDEN uint32_t proll_clock(double *sec, int64_t *t);
uint32_t proll_clock(double *sec, int64_t *t)
{
    uint32_t q = g_ck.seq, ep = g_ck.ep;
    __sync_synchronize();
    *t = g_ck.t; *sec = g_ck.fs > 0 ? (double)g_ck.n / g_ck.fs : 0;
    __sync_synchronize();
    return (q & 1) || g_ck.seq != q || !*t || !g_ck.fs ? 0 : ep;
}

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

static union { uint8_t b[2][PIECE + 16]; uint32_t w[1]; } g_u __attribute__((aligned(32)));
#define g_buf g_u.b
static int32_t g_iq[2 * (PIECE / 2 + 8)];
static ddc_t g_dd;
static ddcb_t g_block;
static ddcw_t g_dw;
static int g_lo, g_hi, g_clip;
static int g_raw;                       /* dreq.raw: the samples themselves (raw_at()) */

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

static void fail_as(spec_shm_t *s, uint32_t id, int state, const char *why)
{
    s->sq_id = id;
    s->sq_state = state;
    phook_report("roll", "off", why);
}
static void fail(spec_shm_t *s, uint32_t id, const char *why) { fail_as(s, id, -1, why); }

/* bytes out of memory that the cache does not know, 32 at a time: one of them costs as much as all */
static __attribute__((naked, noinline)) void lines(void *to, const void *from, int n)
{
    __asm__ volatile("push {r4-r10, lr}\n1: ldm r1!, {r3-r10}\n subs r2, r2, #32\n stm r0!, {r3-r10}\n bgt 1b\n pop {r4-r10, pc}\n");
    (void)to; (void)from; (void)n;
}

/* dreq.raw: the samples themselves into liq[] as a ring of bytes, from place w on (n and w multiples of 32); returns the
 * place after them */
static uint32_t raw_at(spec_shm_t *s, const uint8_t *x, uint32_t n, uint32_t w)
{
    uint8_t *ring = (uint8_t *)(void *)&s->liq[0][0];
    const uint8_t *seen = ring + (w & (SPEC_RAW - 1));
    uint32_t look = n < 2048 ? n : 2048;
    while (n) {
        uint32_t at = w & (SPEC_RAW - 1), k = SPEC_RAW - at < n ? SPEC_RAW - at : n;
        lines(ring + at, x, (int)k);
        x += k; w += k; n -= k;
    }
    for (uint32_t j = 0; j < look && seen + j < ring + SPEC_RAW; j += 16) {    /* (of the first 2 KB one sample in 16) */
        int v = seen[j];
        if (v < g_lo) g_lo = v;
        if (v > g_hi) g_hi = v;
        if (v == 0 || v == 255) g_clip += 8;
    }
    __sync_synchronize();
    return w;
}

/* a long piece: n bytes, a multiple of 8, 2 KB of them at a time so that they stay in the small cache. The pairs go to
 * place w0 of the ring and on; returns the place after them */
#define GO 2048
static uint32_t mix_at(spec_shm_t *s, const uint8_t *x, uint32_t n, uint32_t w)
{
    if (g_raw) return raw_at(s, x, n, w);
    uint8_t *b = g_buf[0];
    int32_t *ring = (int32_t *)(void *)&s->liq[0][0];
    for (uint32_t i = 0; i < n; i += GO) {
        uint32_t m = n - i < GO ? n - i : GO;
        lines(b, x + i, (int)m);
        if (!i) for (uint32_t j = 0; j < m; j += 16) {   /* (of the first 2 KB of a piece one sample in 16) */
            int v = b[j];
            if (v < g_lo) g_lo = v;
            if (v > g_hi) g_hi = v;
            if (v == 0 || v == 255) g_clip += 8;
        }
        uint32_t at = w & (SPEC_RING - 1);
        int straight = at + GO / DDCW_M <= SPEC_RING;    /* right into the ring, except at its end */
        int k = ddcw_run(&g_dw, b, (int)m, straight ? ring + 2 * at : g_iq, GO / DDCW_M);
        if (straight) w += (uint32_t)k;
        else for (int j = 0; j < 2 * k; j += 2, w++) {
            int32_t *o = ring + 2 * (w & (SPEC_RING - 1));
            o[0] = g_iq[j]; o[1] = g_iq[j + 1];
        }
    }
    __sync_synchronize();
    return w;
}
static void mix_wide(spec_shm_t *s, const uint8_t *x, uint32_t n) { s->sq_w = mix_at(s, x, n, s->sq_w); }

static int wanted(spec_shm_t *s, uint32_t id)
{
    return s->dreq.seq == id && s->on && s->full == 2 && clk(CLOCK_MONOTONIC) - s->alive_us < SPEC_ALIVE_US && in_roll();
}

/* once a second: how it goes. 1 = it takes too much of the processor */
static struct { int64_t t, c; uint32_t fill; int hot; } g_sec;
static void second_start(void) { g_sec.t = clk(CLOCK_MONOTONIC); g_sec.c = clk(CLOCK_THREAD_CPUTIME_ID); g_sec.fill = 0; g_sec.hot = 0; g_lo = 255; g_hi = 0; g_clip = 0; }
static int second(spec_shm_t *s)
{
    int64_t t = clk(CLOCK_MONOTONIC);
    if (t - g_sec.t < 1000000) return 0;
    int64_t c = clk(CLOCK_THREAD_CPUTIME_ID);
    int cpu = (int)((c - g_sec.c) * 1000 / (t - g_sec.t));
    s->sq_cpu = cpu;
    s->sq_fill = (int32_t)((uint64_t)g_sec.fill * 1000 / RING);
    s->sq_lo = g_lo - 128; s->sq_hi = g_hi - 128; s->sq_clip = g_clip * 16;
    g_lo = 255; g_hi = 0; g_clip = 0; g_sec.fill = 0;
    g_sec.t = t; g_sec.c = c;
    g_sec.hot = cpu > 800 ? g_sec.hot + 1 : 0;
    return g_sec.hot > 1;
}

/* the writer came round to where this reads, or is about to: start again behind it */
static uint32_t lost(spec_shm_t *s, uint32_t wp)
{
    s->sq_over++;
    s->sq_gap = s->sq_w;
    return wp & ~31u;
}

/* what is there, a piece at a time; the next one flies while this one is mixed. While the first one flies there is
 * nothing to mix, so others get the processor. (Woken for every single piece, it waited for each of them: 45 % of a
 * real scope's processor at 1.55 MSa/s) */
static int slow_loop(spec_shm_t *s, uint32_t id, double fs)
{
    uint32_t rd = writer() & ~7u;
    int first = 1, nb = 0;
    while (wanted(s, id)) {
        uint32_t wp = writer(), lag = (wp + RING - rd) % RING;
        clock_at(wp, clk(CLOCK_MONOTONIC));
        if (lag > g_sec.fill) g_sec.fill = lag;
        if (lag > RING - 2 * PIECE) { rd = lost(s, wp); continue; }
        if (lag < BATCH) {
            long us = (long)((BATCH - lag) * 1e6 / fs);
            nap(us < 1000 ? 1000 : us > 20000 ? 20000 : us);
        } else {
            uint32_t fly = 0, got = 0;
            int fb = 0, gb = 0;
            while (lag >= PIECE || fly) {
                if (fly) { pbulk_finish(); got = fly; gb = fb; fly = 0; }
                if (lag >= PIECE) {
                    uint32_t n = PIECE;
                    if (n > RING - rd) n = RING - rd;
                    if (first) { pbulk_check(rd, g_buf[nb], n, 0); first = pbulk_unsure() && first < 8 ? first + 1 : 0; }       /* (read at once: mixed in the next round) */
                    else pbulk_start(rd, g_buf[nb], n, 0);
                    fly = n; fb = nb; nb ^= 1;
                    rd = (rd + n) % RING;
                    lag -= n;
                }
                if (got) { mix(s, g_buf[gb] + 16, got); got = 0; }
                else if (fly && pbulk_mhz() >= 100) nap(200);
            }
        }
        if (second(s)) return 1;
    }
    return 0;
}

/* what the job does not want, from place w up to b: not fetched, the port is phoenix's meanwhile. The clock says how far the
 * FPGA is, lag bytes past w at t0; so it does no harm when this sleeps too long, or waits for the port after it. On again one
 * piece before b, and later than that when it is late. Returns how many bytes were left out */
static uint32_t pass_over(spec_shm_t *s, uint32_t id, uint32_t w, uint32_t b, uint32_t n, uint32_t lag, int64_t t0, double fs, int *stop)
{
    const uint32_t want = b - w - n, room = 4096;        /* (never ahead of the writer: the clocks differ a little) */
    for (;;) {
        double on = lag + (double)(clk(CLOCK_MONOTONIC) - t0) * 1e-6 * fs;
        uint32_t k = on > room ? (uint32_t)(on - room) & ~31u : 0;
        int end = k >= want;
        if (end) k = on - want > RING / 2 ? (uint32_t)(on - RING / 4) & ~31u : want;
        spec_hole(s, w, k);
        if (second(s)) *stop = 1;
        if (end || *stop || s->sq_sb != b || !wanted(s, id)) return k;
        long us = (long)((want + room + 512 - on) * 1e6 / fs);
        nap(us < 60 ? 60 : us > 8000 ? 8000 : us);
    }
}

/* the fast stream, in pieces of `piece` bytes. The writer's place is a register, and the port is taken while a piece
 * flies, so it is asked for between two pieces, and not every time: it is known what the FPGA writes in a while.
 *
 * Whoever else in phoenix wants the port sleeps for its lock meanwhile and would find it taken again each time it
 * wakes up: the lock goes to who comes first, and that is this thread. (On a real scope phoenix's main thread stood
 * still for a minute, until the watchdog ended it.) So when somebody waits this one sleeps for a moment before it
 * takes the port again, unless the ring is half full.
 *
 * What the job says it will not look at (sq_sa, sq_sb: the fields that go by while it decodes one) is not fetched: the
 * places are counted on, and the processor is the job's.
 *
 * 0 = not wanted any more, 1 = too much of the processor, -1 = the port did not answer */
static int wide_loop(spec_shm_t *s, uint32_t id, double fs, uint32_t piece)
{
    const uint32_t a_ms = (uint32_t)(fs * 0.001024 * 0.999);     /* bytes written in 1024 us, rather too few */
    uint32_t rd = (g_raw ? writer_now() : writer()) & ~31u, fly = 0, got = 0, seen = rd;
    const uint8_t *x = NULL;
    int slot = 0, waits = 0, r = 0, behind = 0;          /* (behind: each sleep is longer than asked for, and the port idle meanwhile. So none until it has caught up) */
    int64_t end = 0, asked = 0, tl = clk(CLOCK_MONOTONIC);       /* when the piece on its way is there; when seen was read; the last look */
    double far = 0;                                      /* how far the writer is ahead by the clock: more than once round shows, too */
    while (wanted(s, id)) {
        int64_t t = clk(CLOCK_MONOTONIC);
        if (fly) {
            if (end - t > 40 && !behind) nap((long)(end - t));
            if (!(x = pbulk_lend(&waits))) return -1;
            got = fly; fly = 0;
            t = clk(CLOCK_MONOTONIC);
        }
        if (t - asked > 6000) { pbulk_clear(); seen = g_raw ? writer_now() : writer(); asked = t = clk(CLOCK_MONOTONIC); clock_at(seen, t); }
        uint32_t wp = seen + ((uint32_t)(t - asked) * a_ms >> 10), lag = (wp + RING - rd) % RING;
        if (lag > g_sec.fill) g_sec.fill = lag;
        far += (double)(t - tl) * 1e-6 * fs; tl = t;
        if (far - lag < RING / 2 && lag - far < RING / 2) far = lag;
        if (lag > RING - PIECE || far > RING - PIECE) {
            if (got) { mix_wide(s, x, got); got = 0; }           /* (it is from before the gap) */
            asked = 0;
            if (g_raw && far > RING - PIECE && s->sq_sa != s->sq_sb) {                 /* (the job knows what to do with a hole) */
                uint32_t k = (uint32_t)(far - RING / 4) & ~31u;
                spec_hole(s, s->sq_w, k);
                s->sq_cut++;
                rd = (rd + k) % RING; far -= k;
                continue;
            }
            rd = lost(s, g_raw ? writer_now() : writer()); lag = 0; far = 0;
        }
        behind = lag > RING / 8 * 5;
        uint32_t n = RING - rd < piece ? RING - rd : piece;
        if (lag >= n && g_raw) {
            uint32_t w = s->sq_w + got, b = s->sq_sb;
            __sync_synchronize();
            uint32_t a = s->sq_sa;
            if (b - a < 4u * SPEC_RAW && w - a < b - a && b - w >= 3 * n) {
                if (got) { mix_wide(s, x, got); got = 0; }
                uint32_t k = pass_over(s, id, w, b, n, lag, t, fs, &r);
                rd = (rd + k) % RING; far -= k;
                asked = 0;
                if (r) break;
                continue;
            }
        }
        if (lag >= n) {
            if (waits && lag < RING / 2 + n / 4) nap(50);
            waits = 0;
            if (pbulk_lstart(rd, n, slot, 0)) return -1;
            end = clk(CLOCK_MONOTONIC) + n * 5 / 61;     /* 12.2 bytes a us */
            fly = n; slot ^= 1;
            rd = (rd + n) % RING; far -= n;
        }
        if (got) { mix_wide(s, x, got); got = 0; }
        else if (!fly) { long us = (long)((n - lag) * 1e6 / fs); nap(us < 60 ? 60 : us); }
        if (second(s)) { r = 1; break; }
    }
    if (fly) pbulk_lend(&waits);
    return r;
}

/* faster than the wire: runs of `run` samples, each started at a multiple of `unit`, and as much left out between two as
 * the FPGA writes meanwhile. Places are counted from the stream's start, 64 bits. A run that the writer came too near to
 * is thrown away: only the part left out gets longer then.
 *
 * The runs do not follow each other in step but a few units earlier or later, by chance: what is left out can be told
 * from the rest then, for every tone (docs/SDR.md) */
static int skip_loop(spec_shm_t *s, uint32_t id, double fs, uint32_t piece, uint32_t run, uint32_t unit)
{
    const uint32_t a_ms = (uint32_t)(fs * 0.001024), pairs = g_raw ? run : run / (DDCW_M * (uint32_t)g_dw.d2);
    const uint32_t safe = RING - (uint32_t)(fs * 200e-6);        /* the writer may be so far ahead when a piece is started */
    const uint32_t back = RING / 5;                              /* a run begins about so far behind it */
    const uint32_t out = (uint32_t)(run * (fs / 12.2e6 - 1)) / unit, play = out / 3 > 4 ? 4 : out > 3 ? out / 3 : 1;
    struct { uint32_t n, u; int first, last, bad; } fly = { 0 }, got = { 0 };       /* a piece on its way, and the one to mix; n = 0: none */
    uint32_t base = writer() & ~31u, u = 0, left = 0, w = s->sq_w, r = 0, dice = 1;
    uint64_t wabs = 0, end = 0, at = 0;                  /* where the writer was at `asked`; the last run's end; the next piece */
    int slot = 0, waits = 0, first = 0, bad = 0, ret = 0;
    const uint8_t *x = NULL;
    int64_t done = 0, asked = clk(CLOCK_MONOTONIC);
    while (wanted(s, id)) {
        int64_t t = clk(CLOCK_MONOTONIC);
        if (fly.n) {
            if (done - t > 100) nap((long)(done - t - 60));      /* (it sleeps longer than asked for, and the port stands idle then) */
            if (!(x = pbulk_lend(&waits))) return -1;
            got = fly; fly.n = 0;
            t = clk(CLOCK_MONOTONIC);
        }
        if (t - asked > 6000) {                          /* (how often the writer went round is known from the clock) */
            pbulk_clear();
            uint32_t wp = writer();
            t = clk(CLOCK_MONOTONIC);
            clock_at(wp, t);
            uint64_t about = wabs + ((uint64_t)(t - asked) * a_ms >> 10);
            int32_t off = (int32_t)((wp + RING - (uint32_t)((about + base) % RING)) % RING);
            wabs = about + (uint64_t)(int64_t)(off > (int32_t)RING / 2 ? off - (int32_t)RING : off);
            asked = t;
        }
        uint64_t now = wabs + ((uint64_t)(t - asked) * a_ms >> 10);
        if (!left || bad) {                              /* a new run, not before the last one's end */
            uint32_t least = (uint32_t)((end + unit - 1) / unit);
            dice = dice * 1103515245u + 12345u;
            u = (uint32_t)((now > back ? now - back : 0) / unit) + (dice >> 16) % (2 * play + 1);
            u = u > least + play ? u - play : least;
            at = (uint64_t)u * unit;
            if (r > 8 && at > end + (uint64_t)(fs * 0.01)) s->sq_over++;       /* 10 ms and more: something held it up */
            left = run; first = 1; bad = 0;
        }
        uint32_t lag = now > at ? (uint32_t)(now - at) : 0;
        if (lag > g_sec.fill) g_sec.fill = lag > RING ? RING : lag;
        if (lag >= 4096) {
            uint32_t rd = (uint32_t)((base + at) % RING), n = RING - rd < left ? RING - rd : left;
            if (n > piece) n = piece;
            if (waits) nap(50);
            waits = 0;
            if (pbulk_lstart(rd, n, slot, 0)) return -1;
            t = clk(CLOCK_MONOTONIC);
            bad = wabs + ((uint64_t)(t - asked) * a_ms >> 10) - at > safe;     /* where the writer was when it began */
            done = t + n * 10 / 124;
            at += n; left -= n; slot ^= 1;
            fly.n = n; fly.u = u; fly.first = first; fly.last = !left; fly.bad = bad;
            first = 0;
            if (!left) end = at;
        }
        if (got.n) {
            if (got.first) { ddcw_again(&g_dw); w = s->sq_w; }
            if (!got.bad) w = mix_at(s, x, got.n, w);
            if (got.last && w - s->sq_w == pairs) {      /* (all of it came in time) */
                s->sq_run[r % SPEC_RUNS] = got.u;
                __sync_synchronize();
                s->sq_w = w; s->sq_nrun = ++r;
            }
            got.n = 0;
        } else if (!fly.n) nap(100);
        if (second(s)) { ret = 1; break; }
    }
    if (fly.n) pbulk_lend(&waits);
    return ret;
}

/* short holes: run k begins at sample k * period + 8, counted from the ring's start (8: a read begins 7 bytes early, and never
 * before the ring's own start). A list of them is on its way while the last one is mixed. The writer goes on meanwhile; the
 * reads are a little faster than it is, so a list begins as many samples behind it as it catches up. A list that the writer
 * came too near to is given up: its runs become zeros, the time goes on */
static ddch_t g_dh;
static int hole_loop(spec_shm_t *s, uint32_t id, double fs, uint32_t size, const spec_dreq_t *q)
{
    enum { LIST = 128, FIRST = 8 };                              /* (size - 32: lines() takes up to 31 bytes more than a run has) */
    /* a run as it should be, and one that is cut short at both ends: with those the reader catches up */
    struct shape { uint32_t skip, run, bytes, wire, list, ahead; } sh[2];
    const uint32_t period = (uint32_t)q->period, m = (uint32_t)g_dh.points, a_ms = (uint32_t)(fs * 0.001024), safe = RING - (uint32_t)(fs * 250e-6);
    for (int i = 0; i < 2; i++) {
        struct shape *h = &sh[i];
        h->skip = i ? (uint32_t)fmh_cut((int)m) : 0;
        h->run = (uint32_t)q->run - 2 * h->skip * (uint32_t)q->hop * DDCW_M;
        h->bytes = (h->run + RING_HEAD + 15) & ~15u;
        h->wire = (uint32_t)(fs * (h->bytes * 0.08e-6 + 3.8e-6));
        h->list = (size - 32) / h->bytes; if (h->list > LIST) h->list = LIST;
        h->ahead = h->run + 64 + (period > h->wire ? (period - h->wire) * h->list : 0);
    }
    const uint32_t behind = sh[0].ahead + (uint32_t)(fs * 500e-6);
    struct { uint32_t n, k, i; int bad; const struct shape *h; } fly = { 0 }, got = { 0 };      /* the list on its way; the one that is mixed, up to run i */
    uint32_t at[LIST], w = s->sq_w;
    int32_t *ring = (int32_t *)(void *)&s->liq[0][0], pt[2 * 64];
    int half = 0, waits = 0, ret = 0;
    const uint8_t *x = NULL;
    uint64_t wabs = writer();
    int64_t asked = clk(CLOCK_MONOTONIC);
    uint32_t k = (uint32_t)(wabs / period) + 1;                 /* the next run to read; k * period stays under 2^32 * period */
    while (wanted(s, id)) {
        if (fly.n && got.i == got.n) {
            if (!(x = pbulk_rend(&waits))) return -1;
            got = fly; fly.n = 0; half ^= 1;
        }
        int64_t t = clk(CLOCK_MONOTONIC), due = INT64_MAX;      /* due: when the next list can begin */
        if (!fly.n) {
            if (t - asked > 50000) {                            /* (the clock says how far it is until then) */
                pbulk_clear();
                uint32_t wp = writer();
                t = clk(CLOCK_MONOTONIC);
                clock_at(wp, t);
                uint64_t about = wabs + ((uint64_t)(t - asked) * a_ms >> 10);
                int32_t off = (int32_t)((wp + RING - (uint32_t)(about % RING)) % RING);
                wabs = about + (uint64_t)(int64_t)(off > (int32_t)RING / 2 ? off - (int32_t)RING : off);
                asked = t;
            }
            uint64_t now = wabs + ((uint64_t)(t - asked) * a_ms >> 10), from = (uint64_t)k * period + FIRST;
            uint32_t lag = now > from ? now - from > RING ? RING : (uint32_t)(now - from) : 0;
            if (lag > g_sec.fill) g_sec.fill = lag;
            if (lag > safe) {                                   /* held up: on with what comes next, behind what the last list had */
                if (got.i == got.n) {
                    uint32_t next = (uint32_t)(now / period) + 1, lost = next - k;
                    k = next;
                    s->sq_over++;
                    if (lost > 1000) { s->sq_gap = w; lost = 0; }       /* a tenth of a second: a gap */
                    for (uint32_t j = 0; j < lost * m; j++, w++) { int32_t *o = ring + 2 * (w & (SPEC_RING - 1)); o[0] = o[1] = 0; }
                    __sync_synchronize();
                    s->sq_w = w;
                    continue;
                }
            } else if (lag >= sh[0].ahead) {
                const struct shape *h = &sh[0];
                uint32_t list = h->list;
                if (lag > behind && sh[1].skip) {               /* (as many as have come in by the time they are read) */
                    h = &sh[1];
                    list = period > h->wire ? (lag - h->run - 64) / (period - h->wire) : h->list;
                    if (list > h->list) list = h->list;
                    s->sq_cut++;
                }
                if (waits) nap(50);
                waits = 0;
                for (uint32_t i = 0; i < list; i++) at[i] = (uint32_t)(((uint64_t)(k + i) * period) % RING) + FIRST - 7 + h->skip * (uint32_t)q->hop * DDCW_M;
                if (pbulk_rstart(at, (int)list, h->bytes, half)) return -1;
                t = clk(CLOCK_MONOTONIC);
                fly.n = list; fly.i = 0; fly.k = k; fly.h = h; fly.bad = wabs + ((uint64_t)(t - asked) * a_ms >> 10) > from + safe + (uint64_t)(fs * 100e-6);
                k += list;
            } else due = t + (int64_t)((sh[0].ahead - lag) * 1e6 / fs) + 1;
        }
        /* the list before this one, a few runs at a time while the port has nothing to do */
        while (got.i < got.n) {
            const uint32_t run = got.h->run, skip = got.h->skip;
            uint8_t *b = g_buf[0];
            if (!got.bad) {
                lines(b, x + RING_HEAD, (int)((run + 31) & ~31u));
                if (!(got.i & 7)) for (uint32_t j = 0; j < run; j += 16) {
                    int v = b[j];
                    if (v < g_lo) g_lo = v;
                    if (v > g_hi) g_hi = v;
                    if (v == 0 || v == 255) g_clip += 8;
                }
                ddch_run(&g_dh, b, got.k + got.i, (int)skip, pt + 2 * skip);
            }
            for (uint32_t j = 0; j < m; j++, w++) {
                int32_t *o = ring + 2 * (w & (SPEC_RING - 1));
                const int no = got.bad || j < skip || j >= m - skip;
                o[0] = no ? 0 : pt[2 * j]; o[1] = no ? 0 : pt[2 * j + 1];
            }
            x += got.h->bytes; got.i++;
            if (due != INT64_MAX && !(got.i & 1) && clk(CLOCK_MONOTONIC) >= due) break;
        }
        __sync_synchronize();
        s->sq_w = w;
        if (!fly.n && got.i == got.n) {
            long us = (long)(due - clk(CLOCK_MONOTONIC));
            if (us > 0) nap(us < 60 ? 60 : us > 5000 ? 5000 : us);
        }
        if (second(s)) { ret = 1; break; }
    }
    if (fly.n) pbulk_rend(&waits);
    return ret;
}

/* before it: the long pieces are compared with short ones, in the ring while it is written slowly; once is enough as
 * long as phoenix runs. 0 = they work, and the port stays open (pbulk_begin()). piece 0: the lists of short holes */
static int wide_ready(uint32_t piece)
{
    int ok = 0, tries = 0, lists = !piece;
    if (lists && !pbulk_ring_open()) return -1;
    pbulk_begin();
    if (lists ? !pbulk_ring_check(RING) : pbulk_long_known()) return 0;
    if (lists) piece = PIECE;
    for (int k = 0; k < 60 && !ok && tries < 6; k++) {
        /* 200 kSa/s: once round in 0.4 s. (Again each time: phoenix may arm roll mode itself, with the stream's rate) */
        if ((!k || tries) && pdeep_rearm(1250)) break;
        if (!k || tries) nap(3000);
        uint32_t w = writer();
        if (w < piece + 1000 || w > RING - 6000) { nap(20000); continue; }
        uint32_t at = (w - 500 - piece) & ~31u;          /* what was written last: the writer comes there in 0.4 s (it was the place 30 ms before it: too soon on a busy scope) */
        if (!tries || pbulk_unsure()) pbulk_check(at, g_buf[0], PIECE, 0);
        ok = lists ? !pbulk_ring_check(at) : !pbulk_long(at, 0);
        if (!ok) nap(tries * 10000);
        tries++;
    }
    if (!ok) pbulk_end();
    return ok ? 0 : -1;
}

static void stream(spec_shm_t *s)
{
    spec_dreq_t q = s->dreq;
    __sync_synchronize();
    int same = s->sq_id == q.seq;                       /* (again after phoenix left roll mode for a moment) */
    if (!q.seq || (q.seq & 1) || s->dreq.seq != q.seq || q.roll != 1 || (same && s->sq_state < 0)) return;
    int wide = q.wide, raw = q.raw != 0, holes = !raw && wide && q.period;
    if (holes ? wide < 1 || wide > DDCW_BLOCKS || q.div < 8 || q.div > 31 || !(q.fs > 0) || q.period < 256 || q.period > 8192 || q.period % 8 || RING % q.period ||
                q.run < 256 || q.run > 8 * DDCH_MAXN || q.run % 8 || q.run + RING_HEAD + 16 > q.period || q.half < 2 || q.half > DDCH_HALF || q.half & 1 || q.hop < 2 ||
                q.run / 8 < 2 * q.half || (q.run / 8 - 2 * q.half) / q.hop >= 64
              : (raw ? !wide : wide ? q.m != DDCW_M || q.d2 < 2 || q.d2 > DDCW_MAXD2 || wide < 1 || wide > DDCW_BLOCKS : q.m < 2 || q.m > DDC_MAXM || q.d2 < 1 || q.d2 > SPEC_LONG_D2) ||
        q.div < (wide && q.run ? 8 : 20) || q.div > 25000 || !(q.fs > 0) ||
        (q.run && (q.unit < 64 || q.unit % 32 || q.run < 4096 || q.run > (int)RING / 4 || q.run % q.unit || (!raw && q.unit % (DDCW_M * q.d2))))) {
        fail(s, q.seq, "the receiver asked for a stream that cannot be had");
        return;
    }
    if (!in_roll()) return;                              /* (the receiver switches phoenix to roll mode: soon) */
    uint32_t piece = wide && !holes ? pbulk_lprepare() : 0;
    if (wide && !holes && !piece) { fail_as(s, q.seq, -2, "no long pieces of the FPGA's ring: slower streams only"); return; }
    if (wide) prio(1);
    if (holes && wide_ready(0)) { pbulk_end(); prio(0); fail_as(s, q.seq, -3, "no lists of short reads (dsomod_ring.ko): FM radio with longer parts left out"); return; }
    if (wide && !holes && wide_ready(piece)) { prio(0); fail_as(s, q.seq, -2, "no long pieces of the FPGA's ring: slower streams only"); return; }
    g_raw = raw;
    if (raw) memset(&g_dw, 0, sizeof g_dw);
    else if (holes) ddch_start(&g_dh, s->wtab, wide, q.run, q.period, q.taps, q.half, q.hop);
    else if (wide) ddcw_start(&g_dw, s->wtab, wide, q.d2);
    else ddc_start(&g_dd, s->mix, q.step, q.m, q.d2);
    __sync_synchronize();
    if (s->dreq.seq != q.seq) { pbulk_end(); prio(0); return; }      /* (another request came meanwhile, perhaps with another table) */
    if (pdeep_rearm((uint32_t)q.div)) { pbulk_end(); prio(0); fail(s, q.seq, "the rate could not be written to the FPGA"); return; }
    nap(5000);
    double fs = 250e6 / q.div;
    if (!same || q.run) s->sq_w = s->sq_over = s->sq_cut = 0;
    if (!same) spec_holes_none(s);
    else s->sq_over++;
    s->sq_gap = s->sq_w;
    s->sq_fill = s->sq_cpu = 0;
    s->sq_nrun = 0;
    s->sq_state = 1;
    __sync_synchronize();
    s->sq_id = q.seq;
    phook_report("roll", "on", raw ? "the TV's samples, with short parts left out or without: roll mode, its ring read in long pieces"
                               : holes ? "the receiver's fast stream with short holes: roll mode, its ring read in lists of short runs"
                               : q.run ? "the receiver's fast stream with short parts left out: roll mode, its ring read in long pieces" : wide ? "the receiver's fast stream without gaps: roll mode, its ring read in long pieces as it is written"
                                    : "the receiver's stream without gaps: roll mode, its ring read as it is written");
    prio(1);
    g_streams = wide ? 2 : 1;
    if (!wide) pbulk_begin();
    second_start();
    clock_new(fs);
    int r = holes ? hole_loop(s, q.seq, fs, (uint32_t)pbulk_ring_open(), &q) : q.run ? skip_loop(s, q.seq, fs, piece, (uint32_t)q.run, (uint32_t)q.unit) : wide ? wide_loop(s, q.seq, fs, piece) : slow_loop(s, q.seq, fs);
    pbulk_end();
    clock_new(0);
    g_streams = 0;
    g_raw = 0;
    prio(0);
    if (r > 0) fail(s, q.seq, "the processor could not keep up: the stream stopped");
    else if (r < 0) fail_as(s, q.seq, holes ? -3 : -2, holes ? "a list of short reads did not come: FM radio with longer parts left out" : "a long piece did not come: slower streams only");
    else s->sq_state = 0;
}

/* ------------------------------------------------ short records at set times
 * (dreq.roll 2). What is wanted of a broadcast in time slices comes at known times and is short: 2.5 to 4 ms of every 24. So
 * phoenix stands still, and this starts the captures itself: long enough before, triggered at once (W 0x2f = 0x80), into the
 * long memory, where each begins at address 0. When it is ready it is read in long pieces and mixed down (ddcb.h). */
#define DEEP_BIT 0x100
static int still(void)
{
    const volatile uint16_t *r = (const volatile uint16_t *)(uintptr_t)REGS;
    return !*(const volatile uint8_t *)(uintptr_t)RUNNING && !(r[0x2c] >> 1 & 3) && (r[0] & DEEP_BIT);
}
static int cuts_wanted(spec_shm_t *s, uint32_t id)
{
    return s->dreq.seq == id && s->on && s->full == 2 && clk(CLOCK_MONOTONIC) - s->alive_us < SPEC_ALIVE_US && still();
}
static int ready(void) { uint16_t v = 0; ((int (*)(int, uint16_t *))READ16)(0x0d, &v); return v >> 1 & 1; }

static uint8_t g_cutb[256 + GO] __attribute__((aligned(32)));    /* a filter's length of the samples before, then new ones */
static int cut_take(spec_shm_t *s, uint32_t n, uint32_t piece, uint32_t *w)
{
    uint32_t rd = 0, fly = 0, got = 0, slot = 0;
    const uint8_t *x = NULL;
    int waits, p = 256;                                 /* the next pair's first sample in g_cutb */
    int64_t end = 0;
    uint32_t *ring = (uint32_t *)(void *)&s->liq[0][0];
    while (rd < n || fly) {
        if (fly) {
            int64_t t = clk(CLOCK_MONOTONIC);
            if (end - t > 60) nap((long)(end - t - 40));
            if (!(x = pbulk_lend(&waits))) return -1;
            got = fly; fly = 0;
        }
        if (rd < n) {
            uint32_t m = n - rd < piece ? n - rd : piece;
            if (pbulk_lstart(rd, m, (int)slot, 1)) return -1;
            end = clk(CLOCK_MONOTONIC) + m * 5 / 61;
            fly = m; slot ^= 1; rd += m;
        }
        for (uint32_t i = 0; i < got; i += GO) {
            uint32_t m = got - i < GO ? got - i : GO;
            uint8_t *b = g_cutb + 256;
            lines(b, x + i, (int)m);
            for (uint32_t j = 0; j < m; j += 32) { int v = b[j]; if (v < g_lo) g_lo = v; if (v > g_hi) g_hi = v; }
            uint32_t at = *w & (SPEC_CUTRING - 1), room = SPEC_CUTRING - at;
            int k = ddcb_run(&g_block, g_cutb, &p, (int)(256 + m), ring + at, room > GO ? GO : (int)room);
            *w += (uint32_t)k;
            if ((uint32_t)k == room) *w += (uint32_t)ddcb_run(&g_block, g_cutb, &p, (int)(256 + m), ring, GO);
            p -= (int)m;                                /* what is left goes in front of the next ones */
            for (int j = p & ~3; j < 256; j += 4) *(uint32_t *)(void *)(g_cutb + j) = *(const uint32_t *)(const void *)(g_cutb + m + j);
        }
        got = 0;
    }
    return 0;
}
static void regs48(uint8_t reg, uint64_t v) { uint16_t r[3] = { (uint16_t)v, (uint16_t)(v >> 16), (uint16_t)(v >> 32) }; pdeep_regs(reg, r, 3); }

static void cuts(spec_shm_t *s)
{
    spec_dreq_t q = s->dreq;
    __sync_synchronize();
    if (!q.seq || (q.seq & 1) || s->dreq.seq != q.seq || q.roll != 2 || s->sq_id == q.seq) return;
    if (s->block.dec < 4 || s->block.dec > DDCB_MAXD || s->block.taps < 8 || s->block.taps > DDCB_TAPS || s->block.taps & 7 || q.div < 2 || q.div > 250 || q.ncut < 1 || q.ncut > 4 || !(q.per > 1000) || q.len_us < 100 || q.len_us > 50000) {
        fail(s, q.seq, "short records were asked for that cannot be had");
        return;
    }
    if (!cuts_wanted(s, q.seq)) return;
    uint32_t piece = pbulk_lprepare();
    if (!piece) { fail(s, q.seq, "no long pieces of the FPGA's memory: no short records"); return; }
    g_block = s->block;
    double fs = 250e6 / q.div;
    uint32_t n = ((uint32_t)(q.len_us * 1e-6 * fs) + 127) & ~127u;
    const volatile uint16_t *shadow = (const volatile uint16_t *)(uintptr_t)REGS;
    uint16_t div[2] = { (uint16_t)q.div, 0 }, force = (uint16_t)((shadow[0x2f] & 0xff00) | 0x80);
    pdeep_regs(2, div, 2);
    regs48(0x0d, (uint64_t)(32 * 125e6 / fs));
    regs48(0x10, (uint64_t)((n + 64) * 125e6 / fs));
    pdeep_regs(0x2f, &force, 1);
    pbulk_begin();
    int bad = 0, first = 1, state = 0;
    uint8_t armw[4] = { 0xa8, 0x7f, (uint8_t)(shadow[0x7f] >> 8), (uint8_t)shadow[0x7f] };
    uint32_t w = 0, no = 0;
    s->cut_w = s->cut_lost = 0;
    s->sq_w = 0;
    prio(1);
    g_streams = 2;
    int64_t cpu0 = clk(CLOCK_THREAD_CPUTIME_ID), wall0 = clk(CLOCK_MONOTONIC);
    while (!bad && cuts_wanted(s, q.seq)) {
        double at = (double)(q.win_us + s->cut_shift) + q.per * (no / (uint32_t)q.ncut) + q.cut_us[no % (uint32_t)q.ncut];
        int64_t t = clk(CLOCK_MONOTONIC), due = (int64_t)at, t0, sure = 0;
        if (due < t + 60) { if (no && !first) s->cut_lost++; no++; continue; }
        s->cut_due = (uint32_t)due;
        while ((t = clk(CLOCK_MONOTONIC)) < due - 200) nap((long)(due - t > 200000 ? 200000 : due - t - 170));
        if (first ? pdeep_arm(&t0) : pbulk_write(armw, due, &t0, &sure)) { bad = 1; break; }
        if (sure > 15) { s->cut_lost++; no++; continue; }      /* something came in between (about 1 of 200): when it began is not known */
        nap(q.len_us);
        int k = 0;
        while (!ready() && ++k < 100) nap(60);
        if (k >= 100) { bad = 2; break; }
        if (first) {
            uint32_t end = 0, tr = 0;
            ((int (*)(int, uint32_t *))READ32)(0x1c, &end); ((int (*)(int, uint32_t *))READ32)(0x1a, &tr);
            s->tapdbg[0] = end; s->tapdbg[1] = tr; s->tapdbg[2] = n; s->tapdbg[3] = (uint32_t)k;
            if (pbulk_check(4096, g_buf[0], PIECE, 1) || pbulk_check(16384, g_buf[0], PIECE, 1)) { bad = 3; break; }
            if (!pbulk_long_known() && pbulk_long(8192, 1)) { bad = 4; break; }
            first = 0; no++;
            s->sq_state = 1; s->sq_id = q.seq; state = 1;
            continue;
        }
        g_lo = 255; g_hi = 0;
        uint32_t w0 = w, i = s->cut_w % SPEC_CUTS;
        if (cut_take(s, n, piece, &w)) { bad = 5; break; }
        s->cut[i].at = w0; s->cut[i].n = w - w0; s->cut[i].no = (int32_t)no; s->cut[i].lo = g_lo - 128; s->cut[i].hi = g_hi - 128;
        s->cut[i].late = (int32_t)(t0 - due); s->cut[i].t_us = t0;
        __sync_synchronize();
        s->sq_w = w; s->cut_w++;
        no++;
        t = clk(CLOCK_MONOTONIC);
        if (t - wall0 > 1000000) { int64_t c = clk(CLOCK_THREAD_CPUTIME_ID); s->sq_cpu = (int32_t)((c - cpu0) * 1000 / (t - wall0)); cpu0 = c; wall0 = t; }
    }
    pbulk_end();
    g_streams = 0;
    prio(0);
    /* phoenix's own numbers again, as it wrote them last */
    uint16_t r[6];
    for (int i = 0; i < 6; i++) r[i] = shadow[0x0d + i];
    pdeep_regs(0x0d, r, 6);
    r[0] = shadow[0x2f]; pdeep_regs(0x2f, r, 1);
    r[0] = shadow[2]; r[1] = shadow[3]; pdeep_regs(2, r, 2);
    static const char *const WHY[] = { "", "a capture could not be started", "a short record did not become ready", "short pieces of the long memory differ", "long pieces of the long memory differ", "a long piece did not come" };
    if (bad) fail(s, q.seq, WHY[bad]);
    else if (state) s->sq_state = 0;
}

static void *main_loop(void *u)
{
    for (;;) {
        nap(50000);
        if (!pdeep_on()) continue;
        spec_shm_t *s = pspec_hold();
        if (s && s->full == 2 && s->dreq.roll == 1) stream(s);
        else if (s && s->full == 2 && s->dreq.roll == 2) cuts(s);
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
