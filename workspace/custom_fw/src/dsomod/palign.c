/* palign.c - the part of nograb.so that holds the trace still at the trigger
 * on fast time bases (docs/TRIGGER.md#between-the-samples).
 *
 * The FPGA starts a record at a whole sample. The signal crossed the trigger
 * level somewhere between two samples, each time somewhere else, so the
 * trace would jump by up to a sample (2 ns at 500 MSa/s: 10 pixels at
 * 10 ns/div). phoenix moves it back when it draws points between the samples
 * (less than 800 samples on the screen): it draws the 8 samples around the
 * trigger (R 0x00) the same way, looks for the point next to the level
 * (0x5655c) and starts the picture that many points later. Measured on a
 * DSO2D15 (2026-12-17, 50 MHz), where the trace still moved at the trigger:
 *  - 10 ns/div, 10 points a sample: 0.10 ns rms; good;
 *  - 50 ns/div, 2 points a sample: 0.55 ns, as if nothing was done. The 8
 *    samples are drawn with 2.5 points a sample there, the record with 2;
 *  - Acquire > Average: 0.46 ns. The records are averaged first, each one at
 *    its whole sample; then the average is moved by the place of the last
 *    record alone. It also takes the top off fast edges.
 *
 * Here:
 *  - libanolis's function that draws the points between the samples can start
 *    at any 1/400 of a sample; phoenix always gives it 0. It is called from
 *    here: for the 8 samples the place of the crossing is worked out
 *    (palign.h) and phoenix finds the level at the first point, so it moves
 *    nothing; for the channels the place is where the drawing starts;
 *  - phoenix's average (0x3d9b8) gets each record moved to its place first.
 *
 * Only for the edge trigger with its channel on. When the 8 samples do not
 * cross the level (no trigger, a level outside of the signal), and while a
 * task of phoenix's own runs (Auto Set, calibration), it is phoenix's way.
 *  - the weights themselves: libanolis's table draws a 50 MHz sine up to 3.3 %
 *    too high or too low between the samples. A better one takes its place
 *    (al_weights; nothing else uses it). It has 8 samples a point, which is too little
 *    above 150 MHz (10 % at 180 MHz), so the channels' points are drawn here, with 16.
 * The record in the memory is not touched.
 *
 * PLACE=stock in /etc/dsomod/trigger.conf: phoenix's way, for comparison.
 * ALIGN_STATS gets a line every 5 s: captures, how many were placed, the
 * last places in 1/400 of a sample.
 */
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <time.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>
#include "palign.h"

#define HIDDEN __attribute__((visibility("hidden")))
HIDDEN void *phook_real_fn(const char *lib, const char *name);
HIDDEN int phook_in_phoenix(void);
HIDDEN void phook_report(const char *name, const char *state, const char *detail);
HIDDEN void phook_report_at(const char *name, const char *state, const char *pre, uint32_t at, const char *post);

#define ALIGN_STATS "/tmp/dsomod-align.stats"

/* ---- phoenix 20250418 */
#define F_PLACE   0x5655cu             /* uint (level, level2, double points, int type, wave): the point next to the level */
#define F_AVERAGE 0x3d9b8u             /* void (int ch, void *ctx, short *in, short *out, int n) */
#define P_TASK    0x98dd58u            /* int: a task of phoenix's own runs */
#define P_BETWEEN 0x98dca8u            /* u8: points are drawn between the samples */
#define P_REC     0x98dcacu            /* what the channels are drawn with: */
#define P_TRIG    0x98dcc8u            /* what the 8 samples are drawn with: */
#define P_SAMPLES 0x995aa0u            /* int16[8]: R 0x00 */
#define P_CH      0x98c9d8u            /* + 32 ch: u8, on */
#define TRIG_BASE 0x98cbc8u            /* + 8 int type (0 = edge), + 16 u16 source, + 20 int level for each */
enum { W_KIND, W_STEP, W_FROM, W_FRAC, W_NSRC, W_TO, W_N, W_INTS };    /* both: int[7]; step and frac in 1/400 sample */

static const struct { uint32_t at, n, fnv; } FN[] = { { F_PLACE, 336, 0x7be0737d }, { F_AVERAGE, 588, 0x1e00eefa } };

typedef void (*draw_t)(void *, void *, const int *);
static al_w_t *g_l, *g_r;              /* libanolis's table of weights */
static al_w_t g_mine[2][AL_ONE], g_theirs[2][AL_ONE];
static al_wide_t g_wide[AL_ONE];
static volatile int g_on, g_stock;
static int g_at;                       /* the place of the capture that is drawn, 1/400 sample */
static int g_averaged;                 /* its records were moved already */
static int g_last = 4;                 /* the channel averaged last */
static volatile uint32_t g_caps, g_placed, g_avgs;
static volatile int g_seen[4];

static uint8_t u8(uint32_t at) { return *(const volatile uint8_t *)(uintptr_t)at; }
static int i32(uint32_t at) { return *(const volatile int *)(uintptr_t)at; }

static int ours(void)
{
    unsigned src = *(const volatile uint16_t *)(uintptr_t)(TRIG_BASE + 16);
    return g_on && !g_stock && i32(P_TASK) == 0 && i32(TRIG_BASE + 8) == 0 && src < 2 && u8(P_CH + 32 * src);
}

static int level(void)
{
    return i32(TRIG_BASE + 20 + 4 * *(const volatile uint16_t *)(uintptr_t)(TRIG_BASE + 16));
}

/* phoenix and no one else calls this: the acquisition thread */
void anolis_wave_data_interpolate(void *dst, void *src, const int *p)
{
    static draw_t real;
    if (!real) real = (draw_t)phook_real_fn("libanolis", "anolis_wave_data_interpolate");
    if (!real) return;
    uintptr_t at = (uintptr_t)p;
    if (g_on && !g_stock && at == P_REC) {
        int q[W_INTS], f, kind = p[W_KIND];
        memcpy(q, p, sizeof q);
        if (g_at && ours()) {
            for (f = q[W_FRAC] + g_at; f < 0; f += AL_ONE) q[W_FROM]--;
            for (; f >= AL_ONE; f -= AL_ONE) q[W_FROM]++;
            q[W_FRAC] = f;
            if (q[W_FROM] < 3) memcpy(q, p, sizeof q);
        }
        const int16_t *x = *(const int16_t *const *)((const char *)src + 4);
        int len = *(const int *)((const char *)src + 8), n = *(const int *)((const char *)dst + 8) - q[W_TO];
        int mine = kind == 2 && *(const int *)src == 2 && x && len > 2 * AL_SIDE && q[W_FROM] >= 0 && q[W_FRAC] >= 0 && q[W_STEP] > 0 && q[W_TO] >= 0;
        if (n > q[W_N]) n = q[W_N];
        if (mine) q[W_KIND] = 0;               /* (the nearest samples: only for what else it writes) */
        real(dst, src, q);
        int16_t *y = *(int16_t *const *)((const char *)dst + 4);
        if (mine && y) al_draw(y + q[W_TO], n, x, len, q[W_FROM] * AL_ONE + q[W_FRAC], q[W_STEP], g_wide);
        return;
    }
    real(dst, src, p);
    if (!g_on || at != P_TRIG) return;
    int was = g_averaged;
    g_at = g_averaged = 0;
    const int16_t *s = *(const int16_t *const *)((const char *)src + 4);
    int16_t *d = *(int16_t *const *)((const char *)dst + 4);
    if (!ours() || !s || !d) return;
    int f = was ? 0 : al_place(s, level(), g_l, g_r);
    g_caps++;
    if (f == AL_NONE) return;
    g_at = f;
    d[0] = (int16_t)level();                   /* phoenix finds it at once and moves nothing */
    if (was) return;
    g_seen[g_placed++ & 3] = f;
}

/* 0x3d9b8 after the two instructions that the jump took */
HIDDEN void palign_average_rest(int ch, void *ctx, int16_t *in, int16_t *out, int n);
__asm__(".text\n.arm\n.align 2\n.hidden palign_average_rest\n.global palign_average_rest\n"
        ".type palign_average_rest, %function\npalign_average_rest:\n"
        "    ldr r0, [r1]\n    push {r4-r11, lr}\n    ldr pc, 1f\n1:  .word 0x3d9c0\n");

/* one channel's new record on its way into the average. All channels of a
 * capture have the same place; they come in their order */
static void average(int ch, void *ctx, int16_t *in, int16_t *out, int n)
{
    static int f;
    if (ch <= g_last) {                        /* a new capture */
        f = AL_NONE;
        if (u8(P_BETWEEN) && ours()) f = al_place((const int16_t *)(uintptr_t)P_SAMPLES, level(), g_l, g_r);
        if (f != AL_NONE) g_seen[g_placed++ & 3] = f;
    }
    g_last = ch;
    g_averaged = f != AL_NONE;
    if (g_averaged) { al_shift(in, n, f, g_wide); g_avgs++; }
    palign_average_rest(ch, ctx, in, out, n);
}

static uint32_t fnv1a(uint32_t at, uint32_t n)
{
    const volatile uint8_t *p = (const volatile uint8_t *)(uintptr_t)at;
    uint32_t h = 0x811c9dc5u;
    for (uint32_t i = 0; i < n; i++) h = (h ^ p[i]) * 0x01000193u;
    return h;
}

/* its pages are read-only; a frame that is drawn at this moment may have
 * some weights of both */
static int weights(int stock)
{
    uintptr_t a = (uintptr_t)g_l < (uintptr_t)g_r ? (uintptr_t)g_l : (uintptr_t)g_r;
    uintptr_t b = (uintptr_t)g_l < (uintptr_t)g_r ? (uintptr_t)g_r : (uintptr_t)g_l;
    uintptr_t p = a & ~0xfffu, n = ((b + sizeof g_mine[0] + 0xfffu) & ~0xfffu) - p;
    if (n > 0x10000 || syscall(SYS_mprotect, p, n, PROT_READ | PROT_WRITE | PROT_EXEC)) return 0;
    memcpy(g_l, (stock ? g_theirs : g_mine)[0], sizeof g_mine[0]);
    memcpy(g_r, (stock ? g_theirs : g_mine)[1], sizeof g_mine[1]);
    syscall(SYS_mprotect, p, n, PROT_READ | PROT_EXEC);
    return 1;
}

/* once a second, from ptrig.c's timer */
HIDDEN void palign_set(int stock);
HIDDEN void palign_set(int stock)
{
    static int n;
    if (g_on && stock != g_stock) weights(stock);
    g_stock = stock;
    if (!g_on || ++n % 5 || !(g_caps | g_avgs)) return;
    char b[160];
    int l = snprintf(b, sizeof b, "way=%s captures=%u placed=%u averaged=%u at=%d,%d,%d,%d\n", stock ? "stock" : "fine",
                     (unsigned)g_caps, (unsigned)g_placed, (unsigned)g_avgs, g_seen[0], g_seen[1], g_seen[2], g_seen[3]);
    g_caps = g_placed = g_avgs = 0;
    int fd = syscall(SYS_open, ALIGN_STATS, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return;
    syscall(SYS_write, fd, b, l);
    syscall(SYS_close, fd);
}

/* called by phook.c from the GUI thread once phoenix draws */
HIDDEN void palign_start(void);
HIDDEN void palign_start(void)
{
    static int started;
    if (started) return;
    started = 1;
    for (unsigned i = 0; i < sizeof FN / sizeof FN[0]; i++)
        if (fnv1a(FN[i].at, FN[i].n) != FN[i].fnv) {
            phook_report_at("place", "stock", "the function at ", FN[i].at, " differs: the trace is placed phoenix's way");
            return;
        }
    g_l = (al_w_t *)phook_real_fn("libanolis", "Sa_l");
    g_r = (al_w_t *)phook_real_fn("libanolis", "Sa_r");
    if (!g_l || !g_r || g_l[0][0] != 65536 || g_r[0][0] != 0 || g_l[200][0] != 40121 || g_r[200][0] != 43267) {
        phook_report("place", "stock", "libanolis's weights for the points between the samples were not found");
        return;
    }
    memcpy(g_theirs[0], g_l, sizeof g_theirs[0]);
    memcpy(g_theirs[1], g_r, sizeof g_theirs[1]);
    al_weights(g_mine[0], g_mine[1]);
    al_wide_weights(g_wide);
    if (!weights(0)) {
        phook_report("place", "stock", "no write access to libanolis's weights");
        return;
    }
    uintptr_t pg = F_AVERAGE & ~0xfffu;
    if (syscall(SYS_mprotect, pg, 0x1000, PROT_READ | PROT_WRITE | PROT_EXEC)) {
        weights(1);
        phook_report("place", "stock", "no write access to the code page");
        return;
    }
    volatile uint32_t *f = (volatile uint32_t *)F_AVERAGE;
    f[1] = (uint32_t)(uintptr_t)average;
    f[0] = 0xe51ff004;                         /* ldr pc, [pc, #-4] */
    syscall(SYS_mprotect, pg, 0x1000, PROT_READ | PROT_EXEC);
    syscall(0x0f0002, F_AVERAGE, F_AVERAGE + 8, 0);    /* __ARM_NR_cacheflush */
    __sync_synchronize();
    g_on = 1;
    phook_report("place", "on", "the trigger's place between the samples; Average takes each record at its place");
}
