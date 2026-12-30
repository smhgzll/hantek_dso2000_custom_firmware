// SPDX-License-Identifier: GPL-2.0-or-later
/* pstop.c - nograb.so: Run/Stop holds the record that is on the screen
 * (phoenix 20250418 only; docs/FIXES.md, "Stop").
 *
 * In Normal and Single the FPGA waits for a trigger. phoenix's Stop
 * (acq_stop_internal, 0x5b2a4) tells it nothing: the function that should,
 * 0xb5f4c, is empty. So the FPGA goes on waiting, and phoenix, which works
 * the stopped picture out anew several times a second (acq_rewindow_stopped_
 * frame, 0x587cc), asks it "was there a trigger?" each time. With the next
 * event, seconds or hours after Stop, the answer is yes, and the record that
 * was stopped is replaced by one more.
 *
 * Here that question is asked once, in the first round after Stop:
 *  - a trigger or a complete record was there: phoenix goes on as ever and
 *    reads it, that is the last one before Stop;
 *  - neither: whatever the FPGA catches later is not looked at until the
 *    next Run. phoenix keeps the samples it has (4000 a channel; the long
 *    record behind them is gone anyway, the waiting FPGA writes over it).
 *
 * In Auto phoenix waits for the record under way before it stops: not touched.
 *
 * From 100 ms/div on (scan) it waits in Normal as well, but for "a record is
 * complete", which without a trigger never comes: Stop did nothing, and every
 * other key was dead with it, until the next trigger. Here such a Stop is
 * carried out at once when the FPGA is not in a record (pstop_round).
 *
 * phoenix has a copy of the settings (V/div, time base, points a second) that
 * the record on the screen was taken with. In Normal the measurements and the
 * picture go by it. It is made anew when a record is complete, but not in the
 * branch for 100 ms/div and slower, where it stayed as it was when Normal was
 * chosen or the scope came from 50 ms/div or faster: 5 Hz at 200 ms/div read
 * 500 kHz after 2 us/div. scanned() makes it there as well, in phoenix's own
 * way (its "trig_m" event).
 *
 * Two places: the call of acq_rewindow_stopped_frame for a stopped scope
 * (0x5c360), and fpga_get_trig_status (0xb5f50), whose answer is changed for
 * the call inside that function only (0x59f7c).
 *
 * Persistence (Display > Persist): at Stop phoenix clears the earlier traces,
 * in its pause before the setting (0x31d90; pscpi.c has the jump there), and
 * switches persistence off until the next Run. pstop_stopping() and
 * pstop_held() tell pwave.c, which keeps them.
 */
#include <stdint.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

#define HIDDEN __attribute__((visibility("hidden")))
void phook_report(const char *name, const char *state, const char *detail) HIDDEN;
void phook_report_at(const char *name, const char *state, const char *pre, uint32_t at, const char *post) HIDDEN;
int pla_call_hook(uint32_t site, uint32_t page, void *to) HIDDEN;      /* pla.c */

void pzoom_stopped(void *frame) HIDDEN; /* pzoom.c */

#define SITE      0x5c360u              /* acq_state_machine_step, not running: bl acq_rewindow_stopped_frame */
#define VENEER    0xc000u               /* a page under phoenix for the jump */
#define REWINDOW  0x587ccu              /* int (frame *, int old): old = 1: out of the samples phoenix has; < 0: no frame */
#define TRIGGERED 0xb5f50u              /* int (void): bit 0 of R 0x0d */
#define LR_ASKED  0x59f80u              /* its call inside REWINDOW, Normal and stopped */
#define READ16    0xbf3f0u              /* int (int reg, uint16_t *) */
#define RUNNING   0x98d164u             /* u8 */
#define SWEEP     0x98cbd4u             /* int: 0 Auto, 1 Normal, 2 Single */
#define READ_MODE 0x98d158u             /* int: 0 captures with a trigger, 1 roll, 2 scan */
#define PENDING   0x995ab7u             /* u8: Stop was asked for, and waits for the record under way */
#define STOP_ACQ  0x5b2a4u              /* void (void): stops, and tells the screen; the state machine calls it from this thread too */

#define SCANNED   0x5c398u              /* acq_state_machine_step, a scan's record is complete: bl SET_MODE */
#define SET_MODE  0xb51e8u              /* void (buffer *, int read mode) */
#define LISTENERS 0x49ce4u              /* void *(void): who wants to know of the trigger */
#define NOTIFY    0x41d68u              /* void (void *, const char *, void *) */

#define PERSIST   0x9976ecu             /* int: Display > Persist: 0 off, -1 infinite, or ms */
#define KEY_STOP  0x33670u              /* after bl 0x31d90: the Run/Stop key, running */
#define CMD_STOP  0x5b3f4u              /* the same in :RUNning OFF */

#define U8(a)  (*(const volatile uint8_t *)(uintptr_t)(a))
#define I32(a) (*(const volatile int32_t *)(uintptr_t)(a))

static int g_on;
static int g_ran, g_sweep;              /* it ran in the last round, and how (Single is taken back at Stop) */
static volatile int g_hold;             /* stopped while the FPGA waited: its next record is not ours */

static int g_keep;                      /* phoenix's code around its persistence is as expected */
static volatile int g_stopping;

HIDDEN void pstop_pausing(uint32_t from);
void pstop_pausing(uint32_t from) { g_stopping = g_keep && (from == KEY_STOP || from == CMD_STOP); }     /* pscpi.c, around phoenix's pause */
HIDDEN int pstop_stopping(void);
int pstop_stopping(void) { return g_stopping; }
HIDDEN int pstop_held(void);
int pstop_held(void) { return g_keep && !U8(RUNNING) && I32(PERSIST) != 0; }

static int waits(unsigned v)            /* no record under way: bit 1 complete; bits 7-10: 1 filling, 2 waiting, more: triggered */
{
    return !(v & 2) && (v >> 7 & 15) <= 2;
}

static unsigned status(void)
{
    uint16_t v = 0;
    ((int (*)(int, uint16_t *))READ16)(0x0d, &v);
    return v;
}

/* pdeep.c, in every round of the acquisition thread, before it does anything */
HIDDEN void pstop_round(void);
void pstop_round(void)
{
    if (!U8(RUNNING)) return;
    g_ran = 1; g_sweep = I32(SWEEP); g_hold = 0;
    if (g_on && U8(PENDING) && g_sweep == 1 && I32(READ_MODE) == 2 && waits(status())) {
        *(volatile uint8_t *)(uintptr_t)PENDING = 0;
        ((void (*)(void))STOP_ACQ)();
    }
}

static int stopped(void *frame, int old) __attribute__((used, noinline));
static int stopped(void *frame, int old)
{
    if (g_ran) {
        g_ran = 0;
        g_hold = g_sweep != 0 && waits(status());
    }
    /* (Single given up, and Auto again: no frame, as phoenix has it until the trigger comes) */
    if (g_hold && I32(SWEEP) != 1) return -1;
    if (!g_hold) pzoom_stopped(frame);
    return ((int (*)(void *, int))REWINDOW)(frame, old);
}

static int triggered(void) __attribute__((used, noinline));
static int triggered(void)
{
    if (g_hold && (uint32_t)(uintptr_t)__builtin_return_address(0) == LR_ASKED) return 0;
    return (int)(status() & 1);
}

/* a complete record from 100 ms/div on: in Normal the settings' copy is made now, as phoenix does it below that */
static void scanned(void *buf, int mode) __attribute__((used, noinline));
static void scanned(void *buf, int mode)
{
    ((void (*)(void *, int))SET_MODE)(buf, mode);
    int sweep = I32(SWEEP);
    if (sweep == 1 && U8(RUNNING))
        ((void (*)(void *, const char *, void *))NOTIFY)(((void *(*)(void))LISTENERS)(), "trig_m", &sweep);
}

static uint32_t fnv1a(uint32_t at, uint32_t n)
{
    const volatile uint8_t *p = (const volatile uint8_t *)(uintptr_t)at;
    uint32_t h = 0x811c9dc5u;
    for (uint32_t i = 0; i < n; i++) h = (h ^ p[i]) * 0x01000193u;
    return h;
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

/* from phook.c's background hook, once, after pdeep_start() */
HIDDEN void pstop_start(void);
HIDDEN int pstop_on(void);
int pstop_on(void) { return g_on; }
int pdeep_on(void) HIDDEN;
void pstop_start(void)
{
    static int started;
    if (started) return;
    started = 1;
    static const struct { uint32_t at, n, fnv; } FN[] = {
        { TRIGGERED, 36, 0x9a841670 }, { SITE - 16, 24, 0x7b3cf65a }, { LR_ASKED - 4, 16, 0x119b1c1c },
        { REWINDOW, 68, 0x37714fa0 }, { 0x59afcu, 24, 0xbe543b43 }, { 0x45fe4u, 16, 0x4b50ca23 }, { READ16, 76, 0x29bba7bf },
        { STOP_ACQ, 84, 0x7ef9734b }, { 0x5c578u, 24, 0x1f4060f3 }, { 0x56c20u, 104, 0x7b44a10c },
        { SCANNED - 8, 36, 0x97499f6d }, { NOTIFY, 112, 0xd3496734 }, { LISTENERS, 8, 0xa58b0a46 },
    };
    for (unsigned i = 0; i < sizeof FN / sizeof FN[0]; i++)
        if (fnv1a(FN[i].at, FN[i].n) != FN[i].fnv) {
            phook_report_at("stop", "stock", "the code at ", FN[i].at, " differs: in Normal a trigger after Stop changes the picture");
            return;
        }
    g_keep = fnv1a(KEY_STOP - 4, 20) == 0x39825f63 && fnv1a(CMD_STOP - 4, 16) == 0x069506d4 && fnv1a(0x71cf4u, 16) == 0xd270a785;
    if (!pdeep_on() || jump(TRIGGERED, (void *)triggered) || pla_call_hook(SITE, VENEER, (void *)stopped) ||
        pla_call_hook(SCANNED, VENEER, (void *)scanned)) {
        phook_report("stop", "stock", "no room for the jump: in Normal a trigger after Stop changes the picture");
        return;
    }
    g_on = 1;
    phook_report("stop", "on", "a trigger after Stop does not change the stopped picture; from 100 ms/div on Normal stops at once and measures with its own time base");
}
