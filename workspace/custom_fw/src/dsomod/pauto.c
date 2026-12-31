/* pauto.c - nograb.so: the channels where Auto looks for a signal, and the
 * trigger's source and the time base that it chooses with two signals (phoenix
 * 20250418 only; docs/TRIGGER.md, "Auto and channels that are off" and "Auto
 * with two signals").
 *
 * Auto's menu has a Source: All, or Only Display. phoenix starts with Only
 * Display and never saves it. With both channels off Auto then ended at once
 * and changed nothing; with a signal on the channel that is off it said "no
 * signal". Here the channels that are on come first, as ever. When none is
 * on, or none of them has a signal, Auto looks once more, at all of them.
 * Without a signal there either, the channels are on and off as they were
 * (none: CH1). Two calls inside Auto: where it makes the list of channels
 * (channels()), and where it judges what it found (judged()).
 *
 * phoenix's Auto counts each channel's frequency, then takes the first
 * channel with a wave for the trigger and the time base, whatever the other
 * one has. With 180 MHz on CH1 and 50 MHz on CH2, or a clock on CH1 and the
 * same clock divided by ten on CH2, the second one then runs across the
 * screen; and its height is measured in a record that may be shorter than
 * one of its periods, so its V/div is wrong as well.
 *
 * Here the slowest one is taken (tl_source in tlevel.h). Both choices go
 * through one function of phoenix, 0x7a49c: the time base for a frequency. Auto
 * calls it twice, once before it measures the heights and once at the end, there with
 * the channel in a register. It jumps to auto_base now, which hands other callers
 * (Auto Range) on as they are. At the end the channel belongs into Auto's frame as well:
 * Auto stores it at sp + 44 before the call and again after it, so
 * auto_base writes there and comes back one instruction later.
 *
 * Auto's counts are made with a narrow band, and a wave with two humps in a period counts
 * twice. So at the end, when both waves are on the screen, they are counted once more with
 * a wide one (again(), about 50 ms; tl_humps in tlevel.h).
 *
 * At its end a channel with a wave and without a measurement box gets one with its frequency (pmeas_auto()).
 */
#define _GNU_SOURCE
#include <stdint.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#include "tlevel.h"

#define HIDDEN __attribute__((visibility("hidden")))
void phook_report(const char *name, const char *state, const char *detail) HIDDEN;
void phook_report_at(const char *name, const char *state, const char *pre, uint32_t at, const char *post) HIDDEN;

#define F_BASE      0x7a49cu            /* int (uint64_t f): the time base step for f, Hz */
#define LR_HEIGHTS  0x7b56cu            /* Auto, before it measures the heights */
#define LR_END      0x7c24cu            /* Auto, the end: str r5, [sp, #44]; mov r2, #1; str r0, [sp, #48] */
#define FRAME_CH    11                  /* Auto's frame: int at sp + 44, the source */
#define A_CH        0x9a6160u           /* Auto's table, 96 bytes a channel: */
#define A_SIZE      0x58                /*   int64: the height */
#define A_FREQ      0x68                /*   uint64: Hz, its count of 10 ms times 100 */
#define A_FITS      0x70                /*   u8: the wave is large enough; + 1: it fits on the screen */
#define A_SIGNAL    0x72                /*   u8; + 1: its kind, 0 = DC */

#define A_STATE     0x9a6160u           /* int: Auto's step: 0 begins, 6 ends */
#define A_WAS       0x9a6350u           /* u8 for each channel: it was on when Auto was asked for */
#define A_SOURCE    0x9a6388u           /* u8: Source in Auto's menu: 1 All, 0 Only Display */
#define A_LIST      0x9a6390u           /* u8 for each channel: Auto looks at it */
#define F_CHANNELS  0x7ad94u            /* void (void): step 0: the list, and settings to begin with */
#define F_JUDGE     0x7a878u            /* void (void): which channels have a signal; none: step 6 */
#define F_CHN_ON    0x3f5ccu            /* int (int ch, int on) */
#define CALL_LIST   0x7b348u            /* Auto calls F_CHANNELS */
#define CALL_JUDGE1 0x7b3c8u            /* and F_JUDGE, in step 2 */
#define CALL_JUDGE2 0x7c77cu            /* in step 1 */
#define VENEER      0xc000u             /* a page under phoenix for the jumps */
int pla_call_hook(uint32_t site, uint32_t page, void *to) HIDDEN;      /* pla.c */
void pmeas_auto(unsigned chans) HIDDEN;                                 /* pmeas.c */

#define F_READ      0xbf3f0u            /* int (int reg, uint16_t *): an FPGA register; 8, 9: a channel's lowest and highest code */
#define F_WRITE     0xbf6a8u            /* int (int reg, int value) */
#define F_GATE      0xbf9a0u            /* int (uint32_t ms, int 0): the counters' gate, and they start anew */
#define F_COUNT     0xbfa10u            /* uint64_t (int ch): the counts of the last gate */
#define P_REGS      0x9bffacu           /* uint16_t[]: what was written to each FPGA register last */
#define GATE_MS     10

static const struct { uint32_t at, n, fnv; } FN[] = {
    { F_BASE, 616, 0x4d33f0ad },        /* the time base for a frequency */
    { 0x7afc8, 10392, 0xf48ee89a },     /* Auto */
    { F_CHANNELS, 552, 0x042e140d }, { F_JUDGE, 612, 0x706ca20f },
    { F_COUNT, 156, 0x5b70f84b }, { F_GATE, 60, 0xaa8ec765 }, { F_WRITE, 76, 0xae655917 },
};

static volatile unsigned g_runs;
HIDDEN unsigned pauto_runs(void) { return g_runs; }

int auto_rest(uint32_t lo, uint32_t hi) HIDDEN;
int auto_pick(uint32_t lo, uint32_t hi, uint32_t lr, int *frame) __attribute__((used)) HIDDEN;
void auto_base(void) HIDDEN;
/* 0x7a49c jumps to auto_base. auto_rest: its two words that were replaced, and on */
__asm__(".text\n.arm\n.align 2\n.hidden auto_rest\n.global auto_rest\n"
        "auto_rest:\n push {r4, r5, r6, r7, r8, r9, sl, fp, lr}\n sub sp, sp, #44\n ldr pc, 1f\n1: .word 0x7a4a4\n"
        ".hidden auto_base\n.global auto_base\n"
        "auto_base:\n mov r3, sp\n mov r2, lr\n push {r4, lr}\n bl auto_pick\n pop {r4, lr}\n"
        " ldr r1, 2f\n cmp lr, r1\n addeq lr, lr, #4\n bx lr\n2: .word 0x7c24c\n");

static int g_again;                     /* the channels that are on have no signal: Auto begins once more, with all */
static int g_all;                       /* it looks at all, though Source says Only Display */

static void channels(void) __attribute__((used, noinline));
static void channels(void)
{
    volatile uint8_t *src = (volatile uint8_t *)(uintptr_t)A_SOURCE;
    const volatile uint8_t *was = (const volatile uint8_t *)(uintptr_t)A_WAS;
    uint8_t set = *src;
    g_all = !set && (g_again || (!was[0] && !was[1]));
    g_again = 0;
    if (g_all) *src = 1;
    ((void (*)(void))F_CHANNELS)();
    *src = set;                         /* only that function asks for it */
}

static void judged(void) __attribute__((used, noinline));
static void judged(void)
{
    volatile int32_t *step = (volatile int32_t *)(uintptr_t)A_STATE;
    volatile uint8_t *list = (volatile uint8_t *)(uintptr_t)A_LIST;
    const volatile uint8_t *was = (const volatile uint8_t *)(uintptr_t)A_WAS;
    ((void (*)(void))F_JUDGE)();
    if (*step != 6 || *(const volatile uint8_t *)(uintptr_t)A_SOURCE) return;
    if (!g_all) {
        if (was[0] && was[1]) return;
        g_again = 1;
        *step = 0;
    } else if (was[0] || was[1]) {
        for (int c = 0; c < 2; c++) {
            if (was[c]) continue;
            ((int (*)(int, int))F_CHN_ON)(c, 0);
            list[c] = 0;
        }
    }
}

static void nap_ms(int ms)
{
    struct timespec t = { 0, ms * 1000000L };
    syscall(SYS_nanosleep, &t, 0);
}

static int limit(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }

/* Both waves once more, each with a level in its middle and a band of a quarter of its height, or as much
 * as the samples of one so fast reach. The registers are as before afterwards: phoenix writes
 * a level only when it is another one than the last. Auto sets the gate right after this */
static void again(double hz[2])
{
    int was[4], on[2] = { 0, 0 };
    uint64_t n[2][2] = { { 0 } };
    for (int i = 0; i < 4; i++) was[i] = ((const volatile uint16_t *)(uintptr_t)P_REGS)[0x13 + i];
    for (int c = 0; c < 2; c++) {
        uint16_t r = 0;
        ((int (*)(int, uint16_t *))F_READ)(8 + c, &r);
        int lo = r & 255, hi = r >> 8, l = (lo + hi) / 2, h = (hi - lo) / 4, most = tl_fast((hi - lo) / 2, hz[c]);
        if (!(hz[c] > 0) || hi - lo < 24) continue;
        if (h > most) h = most;
        ((int (*)(int, int))F_WRITE)(0x13 + 2 * c, limit(l - h) | l << 8);
        ((int (*)(int, int))F_WRITE)(0x14 + 2 * c, l | limit(l + h) << 8);
        on[c] = 1;
    }
    if (!on[0] && !on[1]) return;
    ((int (*)(uint32_t, int))F_GATE)(GATE_MS, 0);
    for (int k = 0; k < 2; k++) {
        nap_ms(k ? 12 : 30);                            /* the first gate may have begun before the band was there */
        for (int c = 0; c < 2; c++) if (on[c]) n[c][k] = ((uint64_t (*)(int))F_COUNT)(c);
    }
    for (int c = 0; c < 2; c++) {
        double a = (double)n[c][0], b = (double)n[c][1];
        if (on[c] && a < 1e9 && a - b <= 2 + b * 0.001 && b - a <= 2 + b * 0.001) hz[c] = tl_humps(hz[c], b * 1000 / GATE_MS, 1000.0 / GATE_MS);
    }
    for (int i = 0; i < 4; i++)
        if (on[i / 2]) ((int (*)(int, int))F_WRITE)(0x13 + i, was[i]);
}

/* Auto or Auto Range asks for a time base; frame: the caller's stack */
int auto_pick(uint32_t lo, uint32_t hi, uint32_t lr, int *frame)
{
    double hz[2], size[2];
    if (lr != LR_HEIGHTS && lr != LR_END) return auto_rest(lo, hi);
    for (int c = 0; c < 2; c++) {
        const volatile uint8_t *p = (const volatile uint8_t *)(uintptr_t)(A_CH + 96u * (uint32_t)c);
        int wave = p[A_SIGNAL] && p[A_SIGNAL + 1];
        hz[c] = wave ? (double)*(const volatile uint64_t *)(p + A_FREQ) : 0;
        /* at first only the rough V/div are known: both count, for a record that holds both */
        size[c] = !wave ? 0 : lr == LR_HEIGHTS ? 1 : p[A_FITS] && p[A_FITS + 1] ? (double)*(const volatile int64_t *)(p + A_SIZE) : 0;
    }
    if (lr == LR_END) { again(hz); g_runs++; pmeas_auto((unsigned)(hz[0] > 0) | (unsigned)(hz[1] > 0) << 1); }
    int s = tl_source(hz, size);
    if (s >= 0) { lo = (uint32_t)(hz[s] + 0.5); hi = 0; }           /* (Auto takes none above 250 MHz) */
    if (s >= 0 && lr == LR_END) frame[FRAME_CH] = s;        /* (else as Auto stored it before the call) */
    return auto_rest(lo, hi);
}

/* from phook.c's background hook, once (phoenix 20250418, not in safe mode) */
HIDDEN void pauto_start(void)
{
    static int started;
    if (started) return;
    started = 1;
    for (unsigned i = 0; i < sizeof FN / sizeof FN[0]; i++) {
        const volatile uint8_t *p = (const volatile uint8_t *)(uintptr_t)FN[i].at;
        uint32_t h = 0x811c9dc5u;
        for (uint32_t k = 0; k < FN[i].n; k++) h = (h ^ p[k]) * 0x01000193u;
        if (h != FN[i].fnv) {
            phook_report_at("auto", "stock", "the function at ", FN[i].at, " differs: Auto takes the first channel's signal");
            return;
        }
    }
    uintptr_t pg = F_BASE & ~0xfffu;
    if (syscall(SYS_mprotect, pg, 0x1000, PROT_READ | PROT_WRITE | PROT_EXEC)) {
        phook_report("auto", "stock", "no write access to the code page");
        return;
    }
    volatile uint32_t *f = (volatile uint32_t *)(uintptr_t)F_BASE;
    f[1] = (uint32_t)(uintptr_t)auto_base;
    f[0] = 0xe51ff004;                                      /* ldr pc, [pc, #-4] */
    syscall(SYS_mprotect, pg, 0x1000, PROT_READ | PROT_EXEC);
    syscall(0x0f0002, F_BASE, F_BASE + 8, 0);               /* __ARM_NR_cacheflush */
    int all = !pla_call_hook(CALL_LIST, VENEER, (void *)channels) && !pla_call_hook(CALL_JUDGE1, VENEER, (void *)judged) &&
              !pla_call_hook(CALL_JUDGE2, VENEER, (void *)judged);
    phook_report("auto", "on", all ? "Auto also looks at channels that are off; it triggers on the slowest of two signals" :
                                     "Auto triggers on the slowest of two signals");
}
