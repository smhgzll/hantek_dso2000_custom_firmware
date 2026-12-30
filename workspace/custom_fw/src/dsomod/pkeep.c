// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * pkeep.c - Roll and Scan keep the samples they have (nograb.so)
 *
 * From 100 ms/div on, and in Roll, a picture grows over seconds. phoenix
 * pauses the capture for every change, and when it goes on it throws all
 * samples away and starts anew (0x995ab4, "something changed"), also when
 * only a channel was moved up or down, or nothing changed at all. The
 * screen is empty then, for as long as the picture is wide.
 *
 * The FPGA went on meanwhile, and its ring holds 8 s at the fastest of these
 * rates. So:
 *
 *   pkeep_round()  at the start of a round of the acquisition thread:
 *                  "something changed", but no setting that the samples
 *                  depend on: the note is taken back, and the reader goes
 *                  on where it was
 *   zero()         a channel's new position goes to the FPGA: the samples
 *                  that are there (codes, with the old position in them)
 *                  are moved by the difference
 *   store()        new samples: those taken before that moment are moved
 *                  as well. A scan reads backwards at its trigger, up to a
 *                  whole picture: the changes are remembered that long
 *
 * And the gap in front of the place where a scan writes is 3 pixels wide
 * instead of 21.
 *
 * All of it runs in the acquisition thread. Not while a receiver of
 * dsomod's uses the ring (proll.c).
 */
#include <stdint.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#define HIDDEN __attribute__((visibility("hidden")))
void phook_report(const char *hook, const char *state, const char *text) HIDDEN;     /* phook.c */
void phook_report_at(const char *hook, const char *state, const char *before, uint32_t at, const char *after) HIDDEN;
int pla_call_hook(uint32_t site, uint32_t page, void *to) HIDDEN;      /* pla.c */
int pdeep_on(void) HIDDEN;
int proll_on(void) HIDDEN;

/* phoenix 20250418 */
#define CHANGED   0x995ab4u             /* u8: something changed: start anew */
#define RUNNING   0x98d164u             /* u8 */
#define READ_MODE 0x98d158u             /* int: 1 roll, 2 scan */
#define VERTI     0x98c9d8u             /* 4 channels, 0x20 bytes each */
#define VE_OFFSET 0x14u                 /* int, in codes: 25 a division */
#define VE_COUPL  0x18u                 /* int: 2 GND */
#define VE_INVERT 0x1du
#define HORIZ     0x98c81cu             /* time base, position (double), mode */
#define ZOOM_ON   0x98c9d0u
#define TRIGGER   0x98cbd0u             /* type, sweep, source; then the levels, which move with a channel */
#define ACQ_TYPE  0x98d154u             /* type; +8 memory depth, average */
#define RATE      0x98dd40u             /* double */

#ifndef PKEEP_TEST
#define ZERO_FN   0xbba90u              /* int (int ch, int vdiv, int offset, int on, int coupling) */
#define STORE_FN  0xb59bcu              /* int (buffer, const uint8_t *raw, int n, const void *info, int skip) */
#define REG16_FN  0xbf3f0u              /* (int reg, uint16_t *) */
#endif
#define ZERO_1    0x57504u              /* its calls: a new position, */
#define ZERO_2    0x57588u              /* invert */
#define ZERO_ALL  0x406d8u              /* and all settings are sent */
#define STORE_1   0xb9664u
#define STORE_2   0xb9730u
#define GAP       0x26fdcu              /* is this dot in the gap? */
#define PAGE      0x8000u               /* with ppace.c's */

/* the last read of the ring (dso_acq_fill_read_info_normal) */
#define R_WRITE   0x0e                  /* where the FPGA writes, in 8 bytes */
#define RD_HOW    0x9bf6fcu             /* u8: 0 or 4: places out of R 0x0e, in bytes */
#define RD_FROM   0x9bf700u             /* int: place of the first sample */
#define RD_SPLIT  0x9bf70au             /* u8: samples of a channel in 8 bytes */
#define RD_TO     0x9bf710u             /* int: place behind the last one */
#define RING      0x14000

/* the buffer of samples: mode, 4 channels on, then 4 x 4000 int16 */
#define B_DATA    8
#define B_SIZE    0x7d08
#define B_NEXT    0x7d10
#define B_FULL    0x7d18
#define NCH       4
#define DEPTH     4000

#define U8(a)  (*(volatile uint8_t *)(uintptr_t)(a))
#define I32(a) (*(volatile int32_t *)(uintptr_t)(a))

typedef int (*zero_t)(int, int, int, int, int);
typedef int (*store_t)(void *, const uint8_t *, int, const uint8_t *, int);

static int g_on;
static uint32_t g_key;                  /* of the settings the samples were taken with */
static int g_kept;                      /* in this round the note was taken back */
static uint8_t *g_buf;                  /* phoenix's buffer, once seen */
static int g_code[NCH];                 /* the position the FPGA has */
static struct { int64_t from, at; int ch, by, done; } g_ev[64];       /* positions changed, for as long as samples from before can come */
static int g_nev;
static int g_next = -1;                 /* the place behind the samples that are there */

#ifdef PKEEP_TEST
static int64_t us(void);
#else
static int64_t us(void)
{
    struct timespec t;
    syscall(SYS_clock_gettime, CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}
#endif

static uint32_t mix(uint32_t h, uint32_t at, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) h = (h ^ U8(at + i)) * 0x01000193u;
    return h;
}

HIDDEN int pkeep_on(void);
int pkeep_on(void) { return g_on; }

/* everything the samples depend on, the channels' positions aside */
static uint32_t key(void)
{
    uint32_t h = 0x811c9dc5u;
    for (uint32_t c = 0; c < NCH; c++) {
        h = mix(h, VERTI + c * 0x20, VE_OFFSET);
        h = mix(h, VERTI + c * 0x20 + VE_COUPL, 6);
    }
    h = mix(mix(mix(h, HORIZ, 4), HORIZ + 12, 4), ZOOM_ON, 1);
    h = mix(mix(h, ACQ_TYPE, 12), RATE, 8);
    if (I32(READ_MODE) == 2) h = mix(mix(h, HORIZ + 4, 8), TRIGGER, 12);        /* a scan has a trigger */
    return h;
}

/* pdeep.c, in every round of the acquisition thread, before it does anything */
HIDDEN void pkeep_round(void);
void pkeep_round(void)
{
    g_kept = 0;
    if (!g_on || !U8(RUNNING) || !I32(READ_MODE) || proll_on()) {
        g_key = 0; g_nev = 0;
        return;
    }
    uint32_t k = key();
    if (k == g_key) {
        if (U8(CHANGED) == 1) { U8(CHANGED) = 0; g_kept = 1; }
        return;
    }
    g_key = k; g_nev = 0; g_next = -1;          /* everything starts anew, with the positions that are set */
    for (uint32_t c = 0; c < NCH; c++) {
        int o = I32(VERTI + c * 0x20 + VE_OFFSET);
        g_code[c] = I32(VERTI + c * 0x20 + VE_COUPL) != 2 && U8(VERTI + c * 0x20 + VE_INVERT) ? -o : o;
    }
}

/* move n samples of a channel from place i on */
static void move(int ch, int i, int n, int by)
{
    int size = *(const int *)(g_buf + B_SIZE);
    if (size < 1 || size > DEPTH) return;
    int16_t *d = (int16_t *)(g_buf + B_DATA) + ch * DEPTH;
    for (; n > 0; n--, i++) d[i % size] += by;
}

static int zero(int ch, int vdiv, int offset, int on, int coupling) __attribute__((used, noinline));
static int zero(int ch, int vdiv, int offset, int on, int coupling)
{
    int64_t from = us();
    int r = ((zero_t)ZERO_FN)(ch, vdiv, offset, on, coupling);
    if (ch < 0 || ch >= NCH) return r;
    int by = offset - g_code[ch];
    g_code[ch] = offset;
    if ((uint32_t)(uintptr_t)__builtin_return_address(0) == ZERO_ALL + 4) {     /* the FPGA is set up anew */
        if (g_kept) U8(CHANGED) = 1;
        g_kept = 0; g_nev = 0;
        return r;
    }
    if (!g_key || !by) return r;
    if (!g_buf) { U8(CHANGED) = 1; return r; }
    if (coupling != 2 && U8(VERTI + ch * 0x20u + VE_INVERT)) by = -by;
    move(ch, 0, *(const int *)(g_buf + B_FULL) ? *(const int *)(g_buf + B_SIZE) : *(const int *)(g_buf + B_NEXT), by);
    if (g_nev == (int)(sizeof g_ev / sizeof g_ev[0])) {
        for (int i = 1; i < g_nev; i++) g_ev[i - 1] = g_ev[i];
        g_nev--;
    }
    g_ev[g_nev].from = from; g_ev[g_nev].at = us(); g_ev[g_nev].ch = ch; g_ev[g_nev].done = 0; g_ev[g_nev++].by = by;
    return r;
}

/* How many of a channel's n new samples, from place first on, were taken
 * before its position changed by `by`? The clock says from lo to est, that is
 * how long it took to send it, and the ring's counter goes 8 bytes at a time.
 * So look for the step itself there, and up to LAG samples around it, but not
 * behind end, where a later change was. on: the samples go on where the last
 * ones ended. -1: the step is not in yet, all n are old ones. */
#define LAG 12
static int before(int ch, int first, int n, int lo, int est, int end, int by, int on)
{
    int size = *(const int *)(g_buf + B_SIZE), best = 0, at = est;
    if (size < 1 || size > DEPTH) return 0;
    const int16_t *d = (const int16_t *)(g_buf + B_DATA) + ch * DEPTH;
    int a = by < 0 ? -by : by;
    for (int j = lo - LAG; j <= est + LAG; j++) {
        if (j < !on || j >= n || j > end) continue;
        int s = d[(first + j) % size] - d[(first + j + size - 1) % size], t = s - by, score;
        if (s < 0) s = -s;
        if (t < 0) t = -t;
        /* the sample before the first is in the new place already: no step there means that all n are new ones */
        score = j ? s - t : s * 2 <= a ? a : 0;
        if (score > 0 && score >= best) { best = score; at = j; }
    }
    if (best * 2 > a) return at;
    if (at > end) at = end;
    if (at + LAG >= n) return -1;
    return at < 0 ? 0 : at;
}

/* samples that the FPGA has written since the ones just read */
static int newer(void)
{
    uint16_t w = 0;
    int split = U8(RD_SPLIT), how = U8(RD_HOW);
    if ((how && how != 4) || split < 1 || split > 8) return 0;
    ((int (*)(int, uint16_t *))REG16_FN)(R_WRITE, &w);
    int far = w * 8 - I32(RD_TO);
    if (far < 0) far += RING;
    return far < 0 || far > RING / 2 ? 0 : far * split / 8;
}

static int store(uint8_t *buf, const uint8_t *raw, int n, const uint8_t *info, int skip) __attribute__((used, noinline));
static int store(uint8_t *buf, const uint8_t *raw, int n, const uint8_t *info, int skip)
{
    int first = *(const int *)(buf + B_NEXT), on = I32(RD_FROM) == g_next;
    int r = ((store_t)STORE_FN)(buf, raw, n, info, skip);
    g_buf = buf;
    if (n > 0) g_next = I32(RD_TO);
    if (g_nev && n > 0) {
        double rate;
        __builtin_memcpy(&rate, (const void *)(uintptr_t)RATE, sizeof rate);
        int a_second = rate > 0 && rate < 1e6 ? (int)rate : 0, left = 0, more = newer(), end[NCH] = { n, n, n, n };
        int64_t t = us();
        for (int i = g_nev - 1; i >= 0; i--) {  /* the last one first: its part has the earlier ones in it */
            int64_t since = (t - g_ev[i].at) * a_second / 1000000 - more;       /* samples from there to the end of these */
            if (since > n + LAG) g_ev[i].done = 1;      /* long before these */
            if (since > DEPTH + LAG) g_ev[i].ch = -1;   /* and before all that can still come */
            if (g_ev[i].ch < 0 || (g_ev[i].done && (on || since > n + LAG))) continue;
            int est = n - (int)since, k = since < -LAG ? -1 :
                before(g_ev[i].ch, first, n, est - (int)((g_ev[i].at - g_ev[i].from) * a_second / 1000000), est, end[g_ev[i].ch], g_ev[i].by, on);
            if (k >= 0) end[g_ev[i].ch] = k;
            move(g_ev[i].ch, first, k < 0 ? n : k, g_ev[i].by);
            g_ev[i].done = k >= 0;
        }
        for (int i = 0; i < g_nev; i++) if (g_ev[i].ch >= 0) g_ev[left++] = g_ev[i];
        g_nev = left;
    }
    return r;
}

#ifndef PKEEP_TEST
static uint32_t fnv1a(uint32_t at, uint32_t n) { return mix(0x811c9dc5u, at, n); }

static int patch(uint32_t at, uint32_t word)
{
    uint32_t pg = at & ~0xfffu;
    if (syscall(SYS_mprotect, pg, 0x1000, PROT_READ | PROT_WRITE | PROT_EXEC)) return -1;
    *(volatile uint32_t *)(uintptr_t)at = word;
    syscall(SYS_mprotect, pg, 0x1000, PROT_READ | PROT_EXEC);
    syscall(0x0f0002, at, at + 4, 0);           /* __ARM_NR_cacheflush */
    return 0;
}

/* from phook.c's background hook, once, after pdeep_start() */
HIDDEN void pkeep_start(void);
void pkeep_start(void)
{
    static int started;
    if (started) return;
    started = 1;
    static const struct { uint32_t at, n, fnv; } FN[] = {
        { 0x5b574u, 40, 0x3bb08e38 }, { 0x5b6c0u, 76, 0xdca54e04 }, { ZERO_1 - 4, 12, 0xc450eaff }, { ZERO_2 - 4, 12, 0x67f6defe }, { 0x40670u, 116, 0x09b72705 },
        { ZERO_FN, 76, 0x4c169865 }, { STORE_FN, 40, 0x8fd791fd }, { STORE_1 - 32, 40, 0x479d48f1 }, { STORE_2 - 28, 40, 0xbe736243 },
        { GAP, 44, 0x45e64ac2 },
    };
    for (unsigned i = 0; i < sizeof FN / sizeof FN[0]; i++)
        if (fnv1a(FN[i].at, FN[i].n) != FN[i].fnv) {
            phook_report_at("keep", "stock", "the code at ", FN[i].at, " differs: Roll and Scan start anew after each change");
            return;
        }
    if (!pdeep_on() || pla_call_hook(STORE_1, PAGE, (void *)store) || pla_call_hook(STORE_2, PAGE, (void *)store) ||
        pla_call_hook(ZERO_1, PAGE, (void *)zero) || pla_call_hook(ZERO_2, PAGE, (void *)zero) || pla_call_hook(ZERO_ALL, PAGE, (void *)zero)) {
        phook_report("keep", "stock", "no room for the jump: Roll and Scan start anew after each change");
        return;
    }
    patch(GAP + 0x10, 0xe2800002);              /* add r0, r0, #2 */
    g_on = 1;
    phook_report("keep", "on", "Roll and Scan keep their samples when nothing but a position changed");
}
#endif
