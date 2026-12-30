/* pcover.c - nograb.so: nothing is worked out for a picture that nobody sees.
 *
 * The spectrum screen is copied over phoenix's whole wave area, and a Bode
 * plot or the curve tracer covers all of it but a thin margin. Until 0.11
 * phoenix went on underneath: the grid, the traces, the cursors, the
 * measurements and their texts, for every capture. Now one question is
 * asked once for each frame (pcover_frame, from the background hook, the
 * first one of a frame), and the hooks after it go by the answer:
 *
 *                          spectrum screen      Bode plot, curve tracer
 *   grid                   left out             drawn (the margin)
 *   traces                 left out             left out
 *   cursors, panels        left out             left out
 *   measurements, Math     left out, unless a program asks for them
 *
 * What stays: the captures themselves and phoenix's preparation of the
 * samples (the spectrum is made from them), and the one part of the trace
 * code that other functions of libanolis read later (pwave.c, stock_calc).
 *
 * Measurements: the acquisition thread calls meas_compute_channel (0x51830)
 * for each channel and then meas_compute_two_channel (0x53100); the drawing
 * thread sets the texts in dso_wave_plot_draw_measurements (0x66a20). Math
 * (0x5ef5c, acquisition thread) works out its trace point by point in
 * software floating point, more than everything else of a frame together.
 * All four jump here first (the second one to pmeas.c, which asks
 * pcover_idle() itself). Over SCPI, and so on the web page, in the Logger
 * and in MQTT, the values come from copies of the frames, and phoenix makes
 * those only while byte 0xea838 + 0x169 is set: with it set everything is
 * worked out as always (pscpi.c, #MEAS). The texts are drawn from the first
 * frames that have values again. Each function is compared whole (FNV-1a)
 * first; with another phoenix they run as they are.
 *
 * A screen that is seen: in Auto the texts take a new value ten times a second
 * at most (pcover_texts), and phoenix works out the values of every record,
 * 30 to 60 a second. pcover_record() says which records are measured: one
 * every 100 ms. The others get the values of the last one, so whoever reads a
 * frame finds values in it, as ever. Every record is measured after a change
 * of a setting, for the statistics, for SCPI (the byte above), in Normal,
 * Single, Scan and Roll, and when the scope is stopped.
 */
#include <stdint.h>
#include <string.h>
#include <time.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>
#include "pcover.h"

void phook_report(const char *name, const char *state, const char *detail) HIDDEN;
void phook_report_at(const char *name, const char *state, const char *pre, uint32_t at, const char *post) HIDDEN;
int phook_in_phoenix(void) HIDDEN;
int povl_main(const void *plot) HIDDEN;                 /* povl.c: not the zoom view's plot */
int pcopy_light_ms(void) HIDDEN;                       /* pcopy.c */
int povl_whole(void) HIDDEN;                            /* povl.c: a solid panel over the whole wave area */
int pspec_covers(const void *plot) HIDDEN;              /* pspec.c: a finished picture of this size */
int pmeas_has_two(void) HIDDEN;                         /* pmeas.c: M_TWO jumps there, and it asks pcover_idle() */

#define M_CHANNEL 0x51830u
#define M_TWO     0x53100u
#define M_DRAW    0x66a20u
#define M_MATH    0x5ef5cu
#define M_TAP     (0xea838u + 0x169)    /* uint8: somebody reads copies of the frames */
#define BACK_MS   250                   /* frames without values may still be on their way */

static const void *g_plot;              /* the frame being drawn */
static int g_now;
static int g_spoilt;
static volatile int g_hidden;           /* the main plot's last answer, for the other thread */
static volatile uint32_t g_hid_ms;      /* when it was last covered */

static uint32_t now_ms(void)
{
    struct timespec t;
    if (syscall(SYS_clock_gettime, CLOCK_MONOTONIC, &t)) return 0;
    return (uint32_t)t.tv_sec * 1000u + (uint32_t)(t.tv_nsec / 1000000);
}

HIDDEN int pcover(const void *plot) { return plot && plot == g_plot ? g_now : COVER_NONE; }

/* phoenix's FFT view (Math > FFT) writes its labels into the frame between the
 * background and the traces (ptheme.c, anolis_wave_plot_grid): the picture
 * that was in the frame has to be copied again */
HIDDEN void pcover_spoil(const void *plot) { if (plot == g_plot) g_spoilt = 1; }
HIDDEN int pcover_spoilt(const void *plot) { return plot == g_plot && g_spoilt; }

HIDDEN int pcover_frame(const void *plot)
{
    g_plot = plot;
    g_now = COVER_NONE;
    g_spoilt = 0;
    if (!plot || !phook_in_phoenix() || !povl_main(plot)) return g_now;
    g_now = pspec_covers(plot) ? COVER_ALL : povl_whole() ? COVER_GRAPH : COVER_NONE;
    if (g_now) g_hid_ms = now_ms();
    g_hidden = g_now;
    return g_now;
}

HIDDEN int pcover_hidden(void) { return g_hidden; }

/* 1: the measurements of this capture have no reader */
HIDDEN int pcover_idle(void) { return g_hidden && !*(volatile uint8_t *)M_TAP; }

/* 1: no texts (nobody sees them, or the frame may have no values) */
HIDDEN int pcover_mute(void)
{
    if (g_hidden) return 1;
    uint32_t at = g_hid_ms;
    return at && now_ms() - at < BACK_MS;
}

/* The measurements' texts. phoenix writes them anew for each picture into a
 * picture of their own (plot + 0x898), 20 and more times a second, which no
 * eye can read. Here they are left as they are until the time of Display >
 * Readouts is over. Only while pictures keep coming (Auto, running): the last
 * one in Normal, in Single and after Stop has its own values, always. What is
 * shown (the list, the panel, statistics, the gate) counts at once.
 *
 * 0: write them, 1: no texts (as pcover_mute), 2: leave them */
int theme_readout(void) HIDDEN;                         /* ptheme.c */
#define M_RUNNING    0x98d164u          /* u8 */
#define M_SWEEP      0x98cbd4u          /* int: 0 = Auto */
#define M_LIST       0x54204u           /* void (int *item, int *channel, int i) */
#define M_STATS_ON   0x51720u           /* int (void) */
#define M_GATE_ON    0x55a00u           /* int (void) */
static int g_texts;                     /* the three functions are the known ones */

static int pcover_texts(const char *plot, int on, int all, int ch, int n, const void *data) __attribute__((used));
static int pcover_texts(const char *plot, int on, int all, int ch, int n, const void *data)
{
    static uint32_t at, what;
    if (pcover_mute()) { what = 0; return 1; }
    int ms = theme_readout(), least = pcopy_light_ms();
    if (ms < least) ms = least;                         /* the frame takes them no oftener (pcopy.c) */
    if (!on || !g_texts || !ms || !data || !*(const volatile uint8_t *)M_RUNNING || *(const volatile int *)M_SWEEP) { what = 0; return 0; }
    uint32_t h = 0x811c9dc5u, v[7] = { (uint32_t)(uintptr_t)plot, (uint32_t)all, (uint32_t)ch, (uint32_t)n, (uint32_t)*(const int *)(plot + 0x24),
                                       (uint32_t)((int (*)(void))M_STATS_ON)(), (uint32_t)((int (*)(void))M_GATE_ON)() };
    for (unsigned i = 0; i < 7; i++) h = (h ^ v[i]) * 0x01000193u;
    for (int i = 0; i < n && i < 16; i++) {
        int item = 0, c = 0;
        ((void (*)(int *, int *, int))M_LIST)(&item, &c, i);
        h = (h ^ (uint32_t)(item * 8 + c)) * 0x01000193u;
    }
    h |= 1;
    uint32_t now = now_ms();
    if (h == what && now - at < (uint32_t)ms && *(const int *)(plot + 0x880) == 1) return 2;
    what = h; at = now;
    return 0;
}

/* The values of a record: 32 doubles and a word with the bits of those that
 * were worked out, for each channel. All of this is the acquisition thread's. */
#define VALUES     0x108
#define EVERY_MS   100                  /* a record is measured */
#define SETTLE_MS  400                  /* all of them, after a change */
#define M_CHANNELS 0x98c9d8u            /* 32 bytes a channel, the first one: it is on (pmeas.c, P_CH) */
#define M_READMODE 0x98d158u            /* int: 0 = captures with a trigger */
#define M_TASK     0x98dd58u            /* int: Auto Set and the like */
static struct { uint32_t what, at, changed; int have[2]; uint32_t measured, taken; char v[2][VALUES]; } g_rec;
static int g_same;                      /* this record takes the values of the one before */

static uint32_t hash_words(uint32_t h, uint32_t at, uint32_t n)
{
    for (uint32_t i = 0; i < n; i += 4) h = (h ^ *(const volatile uint32_t *)(uintptr_t)(at + i)) * 0x01000193u;
    return h;
}

/* from pmeas.c: a record is in its frame, and phoenix is about to measure it.
 * settings: what the values depend on besides phoenix's own list */
HIDDEN void pcover_record(uint32_t settings, int special);
void pcover_record(uint32_t settings, int special)
{
    int ms = theme_readout(), least = pcopy_light_ms();
    uint32_t now = now_ms();
    g_same = 0;
    if (ms < least) ms = least;
    if (!g_texts || !ms || special || !pmeas_has_two() || !*(const volatile uint8_t *)M_RUNNING || *(const volatile int *)M_SWEEP ||
        *(const volatile int *)M_READMODE || *(const volatile int *)M_TASK || *(const volatile uint8_t *)M_TAP ||
        ((int (*)(void))M_STATS_ON)()) { g_rec.what = 0; return; }
    /* the measurements' settings up to the statistics' places, then the masks and the gate */
    uint32_t h = hash_words(hash_words(settings, 0x98ce90u, 0xd0), 0x98d060u, 0x28) | 1;
    if (h != g_rec.what) { g_rec.what = h; g_rec.changed = now; g_rec.have[0] = g_rec.have[1] = 0; }
    int due = now - g_rec.changed < SETTLE_MS || now - g_rec.at >= EVERY_MS;
    for (int i = 0; i < 2; i++) if (*(const volatile uint8_t *)(M_CHANNELS + 32u * (unsigned)i) && !g_rec.have[i]) due = 1;
    if (due) { g_rec.at = now; g_rec.measured++; }
    else { g_same = 1; g_rec.taken++; }
}

HIDDEN int pcover_same(void);
int pcover_same(void) { return g_same; }
HIDDEN void pcover_counts(unsigned *measured, unsigned *taken);
void pcover_counts(unsigned *measured, unsigned *taken) { *measured = g_rec.measured; *taken = g_rec.taken; }

/* the values as they are now (pmeas.c, two(), adds those between two channels) */
HIDDEN void pcover_keep(int ch, const char *values);
void pcover_keep(int ch, const char *values)
{
    if (ch < 0 || ch > 1 || !values || g_same) return;
    memcpy(g_rec.v[ch], values, VALUES);
    g_rec.have[ch] = 1;
}

/* meas_compute_channel; the 64-bit arguments are a mask and three doubles */
void pcover_stock_channel(int, const int16_t *, unsigned, unsigned, uint64_t, uint64_t, uint64_t, uint64_t, int, char *) HIDDEN;
static void channel(int ch, const int16_t *s, unsigned n, unsigned from, uint64_t mask, uint64_t rate, uint64_t scale, uint64_t one, int off, char *values)
{
    if (pcover_idle()) return;
    if (g_same && ch >= 0 && ch < 2 && g_rec.have[ch]) { memcpy(values, g_rec.v[ch], VALUES); return; }
    pcover_stock_channel(ch, s, n, from, mask, rate, scale, one, off, values);
    pcover_keep(ch, values);
}

/* The jumps land here. Arguments and return address stay as they came; the
 * two instructions the jump took are done here, then phoenix goes on at the
 * third one (its literals: r10 from 0x525f8, r6 from 0x53c28). */
void pcover_two(void) HIDDEN;
void pcover_draw(void) HIDDEN;
void pcover_math(void) HIDDEN;          /* 0 = done; below 0 would be "no frame" */
/* pmath.c works it out, or calls phoenix's function past the jump, which is this */
int pcover_stock_math(int16_t *, uint32_t *, const int16_t *, const int16_t *, const char *) HIDDEN;
__asm__(
    ".text\n.arm\n.align 2\n"
    ".hidden pcover_stock_channel\n.global pcover_stock_channel\n.type pcover_stock_channel, %function\npcover_stock_channel:\n"
    "    push {r4-r11, lr}\n    ldr r10, 1f\n    ldr r10, [r10]\n    ldr pc, 2f\n"
    "1:  .word 0x525f8\n2:  .word 0x51838\n"
    ".hidden pcover_two\n.global pcover_two\n.type pcover_two, %function\npcover_two:\n"
    "    push {r0-r3, r12, lr}\n    bl pcover_idle\n    cmp r0, #0\n    pop {r0-r3, r12, lr}\n    bxne lr\n"
    "    push {r4-r11, lr}\n    ldr r6, 3f\n    ldr r6, [r6]\n    ldr pc, 4f\n"
    "3:  .word 0x53c28\n4:  .word 0x53108\n"
    ".hidden pcover_draw\n.global pcover_draw\n.type pcover_draw, %function\npcover_draw:\n"
    "    push {r0-r3, r12, lr}\n    ldr r12, [sp, #24]\n    ldr lr, [sp, #28]\n    push {r12, lr}\n"      /* its fifth and sixth argument */
    "    bl pcover_texts\n    add sp, sp, #8\n    cmp r0, #1\n    pop {r0-r3, r12, lr}\n"
    "    bxhi lr\n"
    "    moveq r1, #0\n"                /* its argument "on": no texts, the panels are taken away */
    "    push {r4-r11, lr}\n    cmp r1, #0\n    ldr pc, 5f\n"
    "5:  .word 0x66a28\n"
    ".hidden pcover_math\n.global pcover_math\n.type pcover_math, %function\npcover_math:\n"
    "    push {r0-r3, r12, lr}\n    bl pcover_idle\n    cmp r0, #0\n    bne 8f\n"
    "    pop {r0-r3, r12, lr}\n    b pmath_run\n"        /* the same arguments, and its return value is phoenix's */
    "8:  pop {r0-r3, r12, lr}\n    mov r0, #0\n    bx lr\n"
    ".hidden pcover_stock_math\n.global pcover_stock_math\n.type pcover_stock_math, %function\npcover_stock_math:\n"
    "    ldr r12, 6f\n    ldr r12, [r12]\n    ldrb r12, [r12, #8]\n    ldr pc, 7f\n"
    "6:  .word 0x5fbc0\n7:  .word 0x5ef64\n");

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
    f[0] = 0xe51ff004;                         /* ldr pc, [pc, #-4] */
    syscall(SYS_mprotect, pg, len, PROT_READ | PROT_EXEC);
    syscall(0x0f0002, pg, pg + len, 0);        /* __ARM_NR_cacheflush */
    return 0;
}

static const struct { uint32_t at, n, fnv; void (*to)(void); } FN[] = {
    { M_CHANNEL, 6096, 0x7f209c2d, (void (*)(void))channel },
    { M_TWO,     2812, 0x87434ed0, pcover_two },
    { M_DRAW,    1624, 0x3797459a, pcover_draw },
    { M_MATH,    3156, 0x01a5c06d, pcover_math },
};

/* from phook.c's background hook, once. The acquisition thread may be in one
 * of these functions meanwhile: past its first two instructions it goes on
 * as before (as pmeas.c) */
static int g_jumps;
HIDDEN int pcover_jumps(void);
int pcover_jumps(void) { return g_jumps; }

HIDDEN void pcover_start(void)
{
    static int started;
    if (started) return;
    started = 1;
    for (unsigned i = 0; i < sizeof FN / sizeof FN[0]; i++)
        if (!(FN[i].at == M_TWO && pmeas_has_two()) && fnv1a(FN[i].at, FN[i].n) != FN[i].fnv) {
            phook_report_at("cover", "partly", "the function at ", FN[i].at,
                            " differs: measurements go on under the spectrum screen");
            return;
        }
    for (unsigned i = 0; i < sizeof FN / sizeof FN[0]; i++)
        if (!(FN[i].at == M_TWO && pmeas_has_two()) && jump(FN[i].at, (void *)FN[i].to)) {
            phook_report("cover", "partly", "no write access to the code pages: measurements go on under the spectrum screen");
            return;
        }
    static const struct { uint32_t at, n, fnv; } T[] = { { M_STATS_ON, 20, 0xdaf0a108 }, { M_LIST, 32, 0x81fd1c81 }, { M_GATE_ON, 12, 0x8ae05a42 } };
    int known = 1;
    for (unsigned i = 0; i < sizeof T / sizeof T[0]; i++) known &= fnv1a(T[i].at, T[i].n) == T[i].fnv;
    g_texts = known;
    g_jumps = 1;
    phook_report("cover", "on", "no grid, traces, texts, Math or measurements under a screen that covers them");
}
