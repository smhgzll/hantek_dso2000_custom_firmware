/* pla.c - nograb.so: the logic analyzer's D0..D7 lanes in phoenix's wave
 * area, beside CH1 and CH2 (lanes.h; the captures: la_lanes.c).
 *
 * Where: phoenix draws each frame of the wave area into the plot's RGB565
 * frame (plot + 0xac) and copies it to the screen with
 * anolis_wave_plot_get_canvas_pixcels_rgb565(plot, fb, dst, src), once for
 * each part of the area that no menu covers. While the scope is stopped
 * phoenix makes no new frame; it copies the last one again about three
 * times a second (wave_area_reblit). This wraps that copy: the lanes are
 * drawn into the frame just before it reaches the screen, so they update
 * while the scope is stopped too, and phoenix's menus stay on top.
 *
 * A frame is drawn on once. pla.c keeps the rows it covers (the backing
 * store) and a few of the pixels it drew (probes): while the probes still
 * hold its pixels the frame is the one it drew on; when the analyzer's
 * lanes change in the meantime, the rows are put back and the lanes drawn
 * again. A new frame from phoenix has overwritten the probes.
 *
 * The lanes are drawn only for the time base they were captured for (the
 * file says which); the scope's time base and position come from phoenix
 * 20250418's own getters (horiz_get_timebase_value, horiz_get_position,
 * horiz_get_mode), each checked first by an FNV-1a hash of its bytes (code
 * and literal pool). With any other phoenix, or another libanolis copy
 * function, nothing is drawn; nor in safe mode, nor in XY mode, nor on
 * plots smaller than 400 x 300 (the zoom view's halves).
 */
#define _GNU_SOURCE
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <time.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <linux/spi/spidev.h>
#include "lanes.h"
#include "theme.h"
#include "pcopy.h"
#include "phwl.h"
#define DFONTS_IDS_ONLY
#include "dfonts.h"

#define HIDDEN __attribute__((visibility("hidden")))
void *phook_real_fn(const char *lib, const char *name) HIDDEN;
int phook_in_phoenix(void) HIDDEN;
int pspec_full(void) HIDDEN;
void pspec_part(int right) HIDDEN;
void pdeep_armed(uint32_t arms) HIDDEN;          /* pdeep.c */
void *pptr_copy(void *plot, const int *d, const int *s) HIDDEN;      /* pptr.c */
void pptr_copied(void *hold, void *plot, const int *d, const int *s) HIDDEN;
int povl_main(const void *plot) HIDDEN;          /* povl.c: not the zoom view's plot */
void phook_report(const char *name, const char *state, const char *detail) HIDDEN;
uint32_t phook_fb(uint32_t rgb) HIDDEN;
int theme_on(void) HIDDEN;
int theme_color(int k, uint32_t *fb) HIDDEN;
void theme_lanes(theme_lanes_t *l) HIDDEN;
int text_put(uint32_t *px, int stride, int x0, int y0, int x1, int y1, int face, const char *s,
             int x, int base, uint32_t fg) HIDDEN;

#define LOG_FILE  "/tmp/dsomod-lanes.log"

/* libanolis 20250418's wave plot (docs/UI_ARCHITECTURE.md) */
#define PLOT_MODE 0x00                  /* 0 YT, 1 XY */
#define PLOT_W    0x9c
#define PLOT_H    0xa0
#define PLOT_PIX  0xac                  /* uint16_t *: the RGB565 frame */
static const uint32_t copy_code[2] = { 0xe92d47f0, 0xe59070ac };   /* push {r4-sl, lr}; ldr r7, [r0, #172] */

/* phoenix 20250418: the horizontal settings' getters (code + literal pool) */
#define P_TB_FN    0x3e4c0u              /* int64 horiz_get_timebase_value(int main): ps a division */
#define P_TB_N     136u
#define P_TB_H     0x574166e1u
#define P_POS_FN   0x3e768u              /* void horiz_get_position(int64 *ps, int main) */
#define P_POS_N    40u
#define P_POS_H    0xf4315e4eu
#define P_MODE_FN  0x3eb68u              /* int horiz_get_mode(void) */
#define P_MODE_N   16u
#define P_MODE_H   0x0acc7a2au

typedef int (*copy_t)(void *, void *, void *, void *);
typedef int64_t (*tb_t)(int);
typedef void (*pos_t)(int64_t *, int);
typedef int (*mode_t_)(void);

static struct {
    copy_t copy;
    int ok;                             /* 1: draw; -1: not this libanolis / phoenix */
    tb_t tb;
    pos_t pos;
    mode_t_ mode;
} A;

static int g_nlog;
static void plog(const char *fmt, long a, long b)
{
    if (g_nlog >= 20) return;
    char line[128];
    int n = snprintf(line, sizeof line, fmt, a, b);
    if (n <= 0) return;
    if (n > (int)sizeof line - 2) n = (int)sizeof line - 2;
    line[n++] = '\n';
    int fd = syscall(SYS_open, LOG_FILE, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    if (fd < 0) return;
    syscall(SYS_write, fd, line, n);
    syscall(SYS_close, fd);
    g_nlog++;
}

static uint32_t fnv1a(uint32_t at, uint32_t n)
{
    const volatile uint8_t *p = (const volatile uint8_t *)(uintptr_t)at;
    uint32_t h = 0x811c9dc5u;
    for (uint32_t i = 0; i < n; i++) h = (h ^ p[i]) * 0x01000193u;
    return h;
}

static int api(void)
{
    if (A.ok) return A.ok > 0;
    A.ok = -1;
    const uint32_t *f = phook_real_fn("libanolis", "anolis_wave_plot_get_canvas_pixcels_rgb565");
    if (!f || f[0] != copy_code[0] || f[1] != copy_code[1]) {
        plog("libanolis copy function differs: lanes off", 0, 0);
        phook_report("lanes", "stock", "libanolis's canvas copy function differs");
        return 0;
    }
    if (fnv1a(P_TB_FN, P_TB_N) != P_TB_H || fnv1a(P_POS_FN, P_POS_N) != P_POS_H ||
        fnv1a(P_MODE_FN, P_MODE_N) != P_MODE_H) {
        plog("not phoenix 20250418's horizontal getters: lanes off", 0, 0);
        phook_report("lanes", "stock", "phoenix's horizontal getters differ (FNV-1a)");
        return 0;
    }
    A.tb = (tb_t)(uintptr_t)P_TB_FN;
    A.pos = (pos_t)(uintptr_t)P_POS_FN;
    A.mode = (mode_t_)(uintptr_t)P_MODE_FN;
    A.ok = 1;
    plog("lanes hook ready", 0, 0);
    phook_report("lanes", "on", "ready for logic lanes in the wave area");
    return 1;
}

/* for pspec.c: captures armed so far, and the time base (ps a division; 0
 * when this is not the phoenix the getters are known for) */
HIDDEN uint32_t pla_arms(void);
HIDDEN int64_t pla_timebase(void);
int64_t pla_timebase(void)
{
    return api() ? A.tb(1) : 0;
}

static long now_s(void)
{
    struct timespec t;
    if (syscall(SYS_clock_gettime, CLOCK_MONOTONIC, &t)) return 0;
    return (long)t.tv_sec;
}

/* ------------------------------------------------------------ the file */
static lanes_t *g_map;
static long g_retry;

/* nograb.c's ioctl passes phoenix's FPGA transfers here, from phoenix's
 * acquisition thread: count its writes to register 0x7f (A8 7F hi lo),
 * which arm the next capture (docs/FPGA_INTERFACE.md), and note its reads
 * of a capture's samples (A1): the capture read while g_arms was n is the
 * one the n+1-th arm follows. EXT sync pairs an analyzer capture with the
 * scope capture read before the next arm. */
static volatile uint32_t g_arms, g_read_tag;
static int64_t g_arm_us[16];                             /* when the last ones were */
void pla_spi(const void *xfer) HIDDEN;
void pla_spi(const void *xfer)
{
    const struct spi_ioc_transfer *t = xfer;
    if (!t || t->len < 2 || !t->tx_buf || !phook_in_phoenix()) return;
    const uint8_t *tx = (const uint8_t *)(uintptr_t)t->tx_buf;
    if (tx[0] == 0xa1) { g_read_tag = g_arms + 1; return; }
    if (tx[0] != 0xa8 || tx[1] != 0x7f) return;
    struct timespec now;
    syscall(SYS_clock_gettime, CLOCK_MONOTONIC, &now);
    g_arm_us[(g_arms + 1) % 16] = (int64_t)now.tv_sec * 1000000 + now.tv_nsec / 1000;
    uint32_t a = __sync_add_and_fetch(&g_arms, 1);
    pdeep_armed(a);
    lanes_t *l = g_map;
    if (l) l->scope.arms = a;
}

/* Which capture a frame of the wave area shows. phoenix's acquisition
 * thread reads a capture (A1), arms the FPGA (W 0x7f) and pushes the frame
 * it built into its frame queue; the wave area's draw task pops the frame
 * and draws it, later, maybe after the next capture has been read and the
 * FPGA armed again. So the arm count when a frame reaches the screen does
 * not say which capture it shows; the tag given at the push does.
 * The two calls (acquisition thread: frame_queue_push; draw task:
 * frame_queue_pop_timed) are BLs into phoenix 20250418's code; each is
 * pointed at a veneer in a page mapped below phoenix (0xf000, inside a
 * BL's reach of 32 MB), which jumps to q_push / q_pop here, and those call
 * phoenix's functions. Each call site, with the words around it, is
 * checked first; with any other phoenix, or when the page cannot be
 * mapped there, frames take the arm count as before. */
#define Q_PUSH_SITE 0x5d77cu            /* acq_thread_main: bl frame_queue_push */
#define Q_PUSH_FN   0x42494u            /* int frame_queue_push(queue, frame) */
#define Q_POP_SITE  0x31448u            /* sing_wnd_draw_task: bl frame_queue_pop_timed */
#define Q_POP_FN    0x42618u            /* frame frame_queue_pop_timed(queue, timespec *) */
#define Q_VENEER    0xf000u
#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif
static const uint32_t q_push_ctx[4] = { 0xe1a01005, 0xe2840c07, 0xebff9344, 0xe3500000 };  /* from site - 8 */
static const uint32_t q_pop_ctx[4]  = { 0xe1a0100d, 0xe1a00006, 0xeb004472, 0xe1a0b000 };

#define NTAG 16
static struct { volatile uintptr_t f; volatile uint32_t tag; } g_tag[NTAG];
static unsigned g_tagn;
static volatile uint32_t g_shown_tag;   /* the frame the draw task popped last */
static int g_q;                         /* 1: tagging; -1: not here */

static void tag_put(uintptr_t f, uint32_t tag)
{
    for (int i = 0; i < NTAG; i++) if (g_tag[i].f == f) { g_tag[i].tag = tag; return; }
    unsigned k = g_tagn++ % NTAG;
    g_tag[k].f = 0;
    __sync_synchronize();
    g_tag[k].tag = tag;
    __sync_synchronize();
    g_tag[k].f = f;
}

static int tag_get(uintptr_t f, uint32_t *tag)
{
    for (int i = 0; i < NTAG; i++) {
        if (g_tag[i].f != f) continue;
        uint32_t t = g_tag[i].tag;
        __sync_synchronize();
        if (g_tag[i].f == f) { *tag = t; return 1; }
    }
    return 0;
}

typedef int (*qpush_t)(void *, uintptr_t);
typedef uintptr_t (*qpop_t)(void *, void *);
static int q_push(void *q, uintptr_t frame) __attribute__((used, noinline));
static int q_push(void *q, uintptr_t frame)
{
    if (frame) tag_put(frame, g_read_tag);      /* before the draw task can pop it */
    return ((qpush_t)Q_PUSH_FN)(q, frame);
}

static uintptr_t q_pop(void *q, void *ts) __attribute__((used, noinline));
static uintptr_t q_pop(void *q, void *ts)
{
    uintptr_t f = ((qpop_t)Q_POP_FN)(q, ts);
    uint32_t t;
    if (f && tag_get(f, &t)) g_shown_tag = t;
    return f;
}

uint32_t pla_arms(void) { return g_arms; }

/* for pspec.c, while phoenix draws a frame: when the capture it shows was
 * started (CLOCK_MONOTONIC, us; 0 unknown). The capture tagged n was read
 * before the n-th arm, so the one before that started it */
HIDDEN int64_t pla_armed_us(void);
int64_t pla_armed_us(void)
{
    uint32_t a = g_arms, n = g_q > 0 ? g_shown_tag - 1 : a - 2;
    return a - n < 15 ? g_arm_us[n % 16] : 0;
}

static int code_is(uint32_t at, const uint32_t *code, int n)
{
    const volatile uint32_t *p = (const volatile uint32_t *)(uintptr_t)at;
    for (int i = 0; i < n; i++) if (p[i] != code[i]) return 0;
    return 1;
}

static uint32_t bl_to(uint32_t site, uint32_t to)
{
    return 0xeb000000u | ((uint32_t)((int32_t)(to - site - 8) >> 2) & 0xffffffu);
}

static int patch_word(uint32_t at, uint32_t v)
{
    uintptr_t pg = at & ~0xfffu;
    if (syscall(SYS_mprotect, pg, 0x1000, PROT_READ | PROT_WRITE | PROT_EXEC)) return -1;
    *(volatile uint32_t *)(uintptr_t)at = v;
    syscall(SYS_mprotect, pg, 0x1000, PROT_READ | PROT_EXEC);
    syscall(0x0f0002, at, at + 4, 0);           /* __ARM_NR_cacheflush */
    return 0;
}

HIDDEN int pla_patch(uint32_t at, uint32_t word);
int pla_patch(uint32_t at, uint32_t word) { return patch_word(at, word); }

/* for pdeep.c: the BL at site goes to fn, by way of a jump in a page of its
 * own under phoenix. 0 = done */
HIDDEN int pla_call_hook(uint32_t site, uint32_t page, void *fn);
int pla_call_hook(uint32_t site, uint32_t page, void *fn)
{
    void *m = (void *)syscall(SYS_mmap2, page, 0x1000, PROT_READ | PROT_WRITE,
                              MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if ((uintptr_t)m != page) {
        if ((unsigned long)m < (unsigned long)-4096) { syscall(SYS_munmap, m, 0x1000); return -1; }
        volatile uint32_t *is = (volatile uint32_t *)(uintptr_t)page;
        if (errno != EEXIST || is[0] != 0xe51ff004) return -1;
        unsigned i = 0;                                        /* our page: the same function again, or the next free place */
        while (i < 1022 && is[i] == 0xe51ff004 && is[i + 1] != (uint32_t)(uintptr_t)fn) i += 2;
        if (i >= 1022) return -1;
        if (is[i] != 0xe51ff004) {
            if (is[i] || syscall(SYS_mprotect, page, 0x1000, PROT_READ | PROT_WRITE | PROT_EXEC)) return -1;
            is[i + 1] = (uint32_t)(uintptr_t)fn; is[i] = 0xe51ff004;
            syscall(SYS_mprotect, page, 0x1000, PROT_READ | PROT_EXEC);
            syscall(0x0f0002, page + 4 * i, page + 4 * i + 8, 0);
        }
        return patch_word(site, bl_to(site, page + 4 * i));
    }
    volatile uint32_t *v = m;
    v[0] = 0xe51ff004; v[1] = (uint32_t)(uintptr_t)fn;
    syscall(SYS_mprotect, page, 0x1000, PROT_READ | PROT_EXEC);
    syscall(0x0f0002, page, page + 8, 0);
    return patch_word(site, bl_to(site, page));
}

static void queue_hooks(void)
{
    if (g_q) return;
    g_q = -1;
    if (!code_is(Q_PUSH_SITE - 8, q_push_ctx, 4) || !code_is(Q_POP_SITE - 8, q_pop_ctx, 4)) {
        plog("frame queue calls differ: EXT sync uses the arm count", 0, 0);
        phook_report("extsync", "stock", "frame queue calls differ: EXT sync counts arms");
        return;
    }
    void *m = (void *)syscall(SYS_mmap2, Q_VENEER, 0x1000, PROT_READ | PROT_WRITE,
                              MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if ((uintptr_t)m != Q_VENEER) {
        if ((unsigned long)m < (unsigned long)-4096) syscall(SYS_munmap, m, 0x1000);
        plog("no page at 0x%lx for the frame queue veneers: EXT sync uses the arm count", Q_VENEER, 0);
        phook_report("extsync", "stock", "no page for the frame queue veneers: EXT sync counts arms");
        return;
    }
    volatile uint32_t *v = m;
    v[0] = 0xe51ff004; v[1] = (uint32_t)(uintptr_t)q_push;    /* ldr pc, [pc, #-4] */
    v[2] = 0xe51ff004; v[3] = (uint32_t)(uintptr_t)q_pop;
    syscall(SYS_mprotect, Q_VENEER, 0x1000, PROT_READ | PROT_EXEC);
    syscall(0x0f0002, Q_VENEER, Q_VENEER + 16, 0);
    g_shown_tag = g_arms;
    if (patch_word(Q_PUSH_SITE, bl_to(Q_PUSH_SITE, Q_VENEER))) {
        plog("frame queue push: no write", 0, 0);
        phook_report("extsync", "stock", "frame queue push: no write: EXT sync counts arms");
        return;
    }
    if (patch_word(Q_POP_SITE, bl_to(Q_POP_SITE, Q_VENEER + 8))) {
        patch_word(Q_PUSH_SITE, q_push_ctx[2]);
        plog("frame queue pop: no write", 0, 0);
        phook_report("extsync", "stock", "frame queue pop: no write: EXT sync counts arms");
        return;
    }
    g_q = 1;
    plog("frame queue tagged", 0, 0);
    phook_report("extsync", "on", "frames tagged in phoenix's frame queue");
}

static lanes_t *lanes_map(long now)
{
    if (g_map || now < g_retry) return g_map;
    g_retry = now + 2;
    int fd = syscall(SYS_open, LANES_PATH, O_RDWR | O_CLOEXEC);
    if (fd < 0) return 0;
    long len = syscall(SYS_lseek, fd, 0, SEEK_END);
    void *p = len >= (long)sizeof(lanes_t)
            ? (void *)syscall(SYS_mmap2, 0, sizeof(lanes_t), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0) : MAP_FAILED;
    syscall(SYS_close, fd);
    if (p == MAP_FAILED || (unsigned long)p >= (unsigned long)-4096) return 0;
    lanes_t *l = p;
    if (l->magic != LANES_MAGIC || l->size != sizeof(lanes_t)) {
        syscall(SYS_munmap, p, sizeof(lanes_t));
        plog("lanes file of another version", 0, 0);
        g_retry = now + 10;
        return 0;
    }
    plog("lanes file mapped", 0, 0);
    return g_map = l;
}

/* the analyzer's part, as a consistent copy; 0 if the writer is busy */
static lanes_la_t g_la;
static int la_copy(const lanes_t *l)
{
    for (int tries = 0; tries < 3; tries++) {
        uint32_t s = l->la.seq;
        if (s & 1) continue;
        __sync_synchronize();
        memcpy(&g_la, (const void *)&l->la, sizeof g_la);
        __sync_synchronize();
        if (l->la.seq == s) return 1;
    }
    return 0;
}

static void scope_publish(lanes_t *l, int w, int h, int xy, int newframe, long now)
{
    int64_t pos __attribute__((aligned(8))) = 0;
    int64_t tb = A.tb(1);
    A.pos(&pos, 1);
    int mode = A.mode();
    lanes_scope_t *s = &l->scope;
    if (s->tb_ps == tb && s->pos_ps == pos && s->hmode == mode && s->plot_w == w && s->plot_h == h &&
        s->xy == xy && s->ok == 1 && !newframe && (long)s->alive == now) return;
    s->seq++;
    __sync_synchronize();
    s->tb_ps = tb; s->pos_ps = pos; s->hmode = mode;
    s->plot_w = w; s->plot_h = h; s->px_div = LANES_PX_DIV; s->xy = xy;
    s->ok = 1;
    if (newframe) s->frames++;
    s->arms = g_arms;
    s->alive = (uint32_t)now;
    __sync_synchronize();
    s->seq++;
}

/* ------------------------------------------------------------ drawing */
typedef struct { uint16_t *pix; int w, h; } surf16_t;

static inline uint16_t to565(uint32_t c)          /* framebuffer order 0xRRGGBB */
{
    return (uint16_t)((c >> 8 & 0xf800) | (c >> 5 & 0x07e0) | (c >> 3 & 0x001f));
}

static inline uint16_t blend(uint16_t d, uint16_t s, unsigned a)    /* a 0..256 */
{
    if (a >= 256) return s;
    a = (a + 4) >> 3;
    uint32_t dd = (d | (uint32_t)d << 16) & 0x07e0f81fu, ss = (s | (uint32_t)s << 16) & 0x07e0f81fu;
    uint32_t m = (dd * (32 - a) + ss * a) >> 5 & 0x07e0f81fu;
    return (uint16_t)(m | m >> 16);
}

/* probes: some of the pixels drawn, to know the frame again */
#define NPROBE 48
static struct { uint32_t off; uint16_t v; } g_probe[NPROBE];
static int g_nprobe;
static unsigned g_pcount;

static inline void put(const surf16_t *s, int x, int y, uint16_t c, unsigned a)
{
    if (x < 0 || y < 0 || x >= s->w || y >= s->h) return;
    uint32_t o = (uint32_t)y * (uint32_t)s->w + (uint32_t)x;
    uint16_t v = blend(s->pix[o], c, a);
    s->pix[o] = v;
    if (++g_pcount % 29 == 0) {                /* spread over what is drawn */
        int k = g_nprobe < NPROBE ? g_nprobe++ : (int)((g_pcount / 29) % NPROBE);
        g_probe[k].off = o; g_probe[k].v = v;
    }
}

static void fillr(const surf16_t *s, int x, int y, int w, int h, uint16_t c, unsigned a)
{
    for (int j = y; j < y + h; j++)
        for (int i = x; i < x + w; i++) put(s, i, j, c, a);
}

static void vline(const surf16_t *s, int x, int y0, int y1, uint16_t c, unsigned a)
{
    if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
    for (int y = y0; y <= y1; y++) put(s, x, y, c, a);
}

/* text in a dsomod face, through ptext.c's text_put into a coverage
 * picture (white on black), then blended into the frame in colour c */
static uint32_t g_tx[24 * 640];
static int text16(const surf16_t *s, int face, const char *t, int x, int base, uint16_t c, int maxw)
{
    int w = text_put(NULL, 0, 0, 0, 0, 0, face, t, 0, 16, 0);
    if (w <= 0) return 0;
    if (w > 640) w = 640;
    if (maxw > 0 && w > maxw) w = maxw;
    memset(g_tx, 0, sizeof(uint32_t) * 24 * (size_t)w);
    text_put(g_tx, w, 0, 0, w, 24, face, t, 0, 16, 0xffffffffu);
    for (int j = 0; j < 24; j++) {
        int y = base - 16 + j;
        if (y < 0 || y >= s->h) continue;
        for (int i = 0; i < w; i++) {
            unsigned a = g_tx[j * w + i] >> 8 & 0xff;
            if (a) put(s, x + i, y, c, a + (a >> 7));
        }
    }
    return w;
}

static int textw(int face, const char *t)
{
    int w = text_put(NULL, 0, 0, 0, 0, 0, face, t, 0, 16, 0);
    return w > 0 ? w : 0;
}

/* the lanes' colours: a theme's lane_colors (one per lane) and lane_height
 * when it has them (theme.h, theme_lanes()); otherwise one colour for every
 * lane, the theme's least like CH1's and CH2's (stock: phoenix-like
 * defaults) */
typedef struct { uint16_t trace, label, guide, accent, warn, err, ok, box, boxtxt, addr; uint16_t lane[8]; int lane_h; } style_t;

static uint16_t tcol(int k, uint32_t stock)
{
    uint32_t fb;
    if (theme_on() && theme_color(k, &fb)) return to565(fb);
    return to565(phook_fb(stock));
}

/* the theme colour least like CH1's and CH2's, so lanes and traces differ */
static uint16_t distinct(void)
{
    static const int cand[] = { TC_RUN, TC_MATH, TC_ACCENT, TC_TEXT };
    static const uint32_t stock[] = { 0x3ce05a, 0xc070ff, 0xffa040, 0xf0f0f0 };
    uint32_t c1 = 0xffe363, c2 = 0x38e5ff, fb;
    if (theme_on() && theme_color(TC_CH1, &fb)) c1 = fb; else c1 = phook_fb(c1);
    if (theme_on() && theme_color(TC_CH2, &fb)) c2 = fb; else c2 = phook_fb(c2);
    uint32_t best = 0;
    long bd = -1;
    for (int i = 0; i < 4; i++) {
        uint32_t c = theme_on() && theme_color(cand[i], &fb) ? fb : phook_fb(stock[i]);
        long d = 1L << 30;
        for (int k = 0; k < 2; k++) {
            uint32_t o = k ? c2 : c1;
            long dr = (long)(c >> 16 & 255) - (long)(o >> 16 & 255), dg = (long)(c >> 8 & 255) - (long)(o >> 8 & 255),
                 db = (long)(c & 255) - (long)(o & 255), e = dr * dr * 3 + dg * dg * 4 + db * db * 2;
            if (e < d) d = e;
        }
        if (d > bd + bd / 8) { bd = d; best = c; }   /* ties: the earlier (run) */
    }
    return to565(best);
}

static void style(style_t *st)
{
    theme_lanes_t tl;
    theme_lanes(&tl);
    st->trace  = distinct();
    for (int i = 0; i < 8; i++) st->lane[i] = tl.on && tl.keyed ? to565(tl.trace[i]) : st->trace;
    st->lane_h = tl.on ? tl.height : 0;
    st->label  = tcol(TC_TEXT_DIM, 0xa8a8a8);
    st->guide  = tcol(TC_GRID, 0x505050);
    st->accent = tcol(TC_ACCENT, 0xffa040);
    st->warn   = tcol(TC_ACCENT, 0xffa040);
    st->err    = tcol(TC_STOP, 0xff5050);
    st->ok     = tcol(TC_RUN, 0x3ce05a);
    st->box    = tcol(TC_PANEL_HI, 0x30405a);
    st->boxtxt = tcol(TC_TEXT, 0xf0f0f0);
    st->addr   = tcol(TC_MATH, 0xc070ff);
}

/* the block the lanes take: rows y0..y1 */
typedef struct { int n, lane_h, bus, y_status, y_lanes, y_bus, y0, y1; } geo_t;

#define BOTTOM_GAP 32                   /* phoenix's row of measurements */
#define LABEL_W    24
#define STATUS_H   15
#define BUS_H      16

static void geometry(const lanes_la_t *L, int h, int theme_h, geo_t *g)
{
    int n = 0;
    for (int c = 0; c < 8; c++) n += L->mask >> c & 1;
    int lh = theme_h > 0 ? theme_h : L->lane_h;      /* a theme's lane_height wins */
    lh = lh < 12 ? 12 : lh > 50 ? 50 : lh;
    g->n = n; g->lane_h = lh; g->bus = L->bus ? BUS_H : 0;
    int body = n * lh + g->bus;
    if (L->place == LN_POS_TOP) {
        g->y_status = 4;
        g->y_lanes = g->y_status + STATUS_H;
    } else {
        g->y_lanes = h - BOTTOM_GAP - body;
        g->y_status = g->y_lanes - STATUS_H;
    }
    g->y_bus = g->y_lanes + n * lh;
    g->y0 = g->y_status;
    g->y1 = g->y_lanes + body;
    if (g->y0 < 0) g->y0 = 0;
    if (g->y1 > h) g->y1 = h;
}

/* the data fits this plot and time base; EXT-synced data also belongs
 * to the frame on the screen (lanes.h) */
static int ok_data(const lanes_la_t *L, int w, int64_t tb, int64_t pos, uint32_t arms)
{
    return L->ncol == w && L->tb_ps == tb && L->pos_ps == pos && L->x0 >= 0 && L->x1 <= w &&
           L->x0 < L->x1 && w <= LANES_COLS && (L->align != LN_ALIGNED || L->arms == arms);
}

static void draw(const surf16_t *s, const lanes_la_t *L, const geo_t *g, int data, const style_t *stp)
{
    style_t st = *stp;
    int w = s->w;
    /* the status line: what the lanes are, and how they relate to CH1/CH2 */
    uint16_t sc = L->status_kind == LN_ERR ? st.err : L->status_kind == LN_WARN ? st.warn :
                  L->status_kind == LN_OK ? st.ok : st.label;
    char status[sizeof L->status];
    memcpy(status, L->status, sizeof status);
    status[sizeof status - 1] = 0;
    text16(s, DFACE_UI12, status, LABEL_W, g->y_status + 11, sc, w - LABEL_W - 140);

    int row = 0;
    for (int c = 0; c < 8; c++) {
        if (!(L->mask >> c & 1)) continue;
        int ry = g->y_lanes + row * g->lane_h, yh = ry + 3, yl = ry + g->lane_h - 4;
        char lab[4] = { 'D', (char)('0' + c), 0, 0 };
        text16(s, DFACE_UI12, lab, 3, (yh + yl) / 2 + 5, st.label, 0);
        if (data) {
            int x0 = L->x0 > LABEL_W ? L->x0 : LABEL_W, prev = -1;
            for (int x = x0; x < L->x1; x++) {
                int hi = L->hi[x] >> c & 1, lo = L->lo[x] >> c & 1;
                int lv = hi && lo ? 2 : hi ? 1 : lo ? 0 : -1;
                if (lv < 0) { prev = -1; continue; }
                if (lv == 2 || (prev >= 0 && prev != lv)) vline(s, x, yh, yl, st.lane[c], 256);
                else put(s, x, lv ? yh : yl, st.lane[c], 256);
                if (lv == 1) put(s, x, yh + 1, st.lane[c], 96);     /* a little weight on the highs */
                prev = lv == 2 ? -1 : lv;
            }
        } else {
            for (int x = LABEL_W; x < w; x += 4) put(s, x, (yh + yl) / 2, st.guide, 160);
        }
        row++;
    }
    if (!data) return;
    /* the decoded bytes, in a row of their own */
    if (g->bus) {
        int by = g->y_bus + 1, bh = BUS_H - 2;
        for (int i = 0; i < L->nann && i < LANES_ANN; i++) {
            const lanes_ann_t *a = &L->ann[i];
            int xa = a->x0 < LABEL_W ? LABEL_W : a->x0, xb = a->x1 > w - 1 ? w - 1 : a->x1;
            if (xb < xa) continue;
            int mark = a->kind == 2 || a->kind == 3;              /* LA_ANN_START, LA_ANN_STOP */
            uint16_t bc = a->kind == 4 ? st.err : a->kind == 1 ? st.addr : st.box;
            char t[sizeof a->text + 1];
            memcpy(t, a->text, sizeof a->text);
            t[sizeof a->text] = 0;
            if (mark) {
                vline(s, xa, by, by + bh - 1, st.accent, 256);
                text16(s, DFACE_UI12, t, xa + 2, by + 11, st.accent, 12);
                continue;
            }
            if (xb - xa >= 3) xb--;
            fillr(s, xa, by, xb - xa + 1, bh, bc, 150);
            int tw = textw(DFACE_UI12, t);
            if (tw && xb - xa + 1 >= tw + 2) text16(s, DFACE_UI12, t, (xa + xb + 1 - tw) / 2, by + 11, st.boxtxt, 0);
        }
    }
    /* the analyzer's trigger: a mark over the lanes and a dashed line */
    if (L->trig_x >= LABEL_W && L->trig_x < w) {
        int x = L->trig_x, y = g->y_status + 3;
        for (int k = 0; k < 6; k++) for (int i = -k; i <= k; i++) put(s, x + i, y + 6 - k, st.accent, 256);
        for (int yy = g->y_lanes; yy < g->y1; yy += 4) vline(s, x, yy, yy + 1, st.accent, 170);
    }
}

/* ------------------------------------------------------------ per plot */
static struct {
    void *plot;
    int drawn;                          /* the frame holds our lanes */
    uint32_t arms;                      /* g_arms when phoenix drew this frame */
    uint32_t gen;                       /* the lanes data drawn */
    int y0, y1, w;                      /* rows saved */
    uint16_t *back;
    size_t back_n;
} P;

static int probes_ok(const surf16_t *s)
{
    if (!g_nprobe) return 0;
    uint32_t lim = (uint32_t)s->w * (uint32_t)s->h;
    for (int i = 0; i < g_nprobe; i++)
        if (g_probe[i].off >= lim || s->pix[g_probe[i].off] != g_probe[i].v) return 0;
    return 1;
}

static void restore(const surf16_t *s)
{
    if (P.back && P.w == s->w && P.y1 <= s->h)
        memcpy(s->pix + P.y0 * s->w, P.back, (size_t)(P.y1 - P.y0) * (size_t)s->w * 2);
    P.drawn = 0;
    pcopy_mark(0, P.y0, P.w, P.y1 - P.y0);
}

static int save(const surf16_t *s, int y0, int y1)
{
    size_t n = (size_t)(y1 - y0) * (size_t)s->w;
    if (n > P.back_n) {
        if (P.back) syscall(SYS_munmap, P.back, P.back_n * 2);
        void *m = (void *)syscall(SYS_mmap2, 0, n * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (m == MAP_FAILED || (unsigned long)m >= (unsigned long)-4096) { P.back = 0; P.back_n = 0; return -1; }
        P.back = m; P.back_n = n;
    }
    memcpy(P.back, s->pix + y0 * s->w, n * 2);
    pcopy_mark(0, y0, s->w, y1 - y0);
    P.y0 = y0; P.y1 = y1; P.w = s->w;
    return 0;
}

static void lanes_frame(void *plot)
{
    long now = now_s();
    lanes_t *l = lanes_map(now);
    if (!l) return;
    surf16_t s = { *(uint16_t **)((char *)plot + PLOT_PIX), *(int *)((char *)plot + PLOT_W),
                   *(int *)((char *)plot + PLOT_H) };
    if (!s.pix || s.w < 400 || s.h < 300 || s.w > LANES_COLS || s.h > 2048) return;
    if (plot != P.plot) { P.plot = plot; P.drawn = 0; g_nprobe = 0; plog("wave plot %ld x %ld", s.w, s.h); }
    int xy = *(int *)((char *)plot + PLOT_MODE) != 0;
    int intact = P.drawn && probes_ok(&s);
    if (!intact) { P.drawn = 0; P.arms = g_q > 0 ? g_shown_tag : g_arms; }    /* the capture it shows */
    scope_publish(l, s.w, s.h, xy, !intact, now);

    int have = la_copy(l);
    const lanes_la_t *L = &g_la;
    int want = have && L->show && !xy && (long)(now - L->alive) <= (long)(L->ttl ? L->ttl : 5) && L->mask;
    if (want && !g_q) queue_hooks();            /* only while lanes are shown */
    int64_t tb = l->scope.tb_ps, pos = l->scope.pos_ps;
    uint32_t gen = L->seq ^ (L->capture << 1) ^ (uint32_t)tb ^ (uint32_t)(tb >> 32) ^ (uint32_t)pos * 3u ^
                   P.arms * 0x9e3779b9u;
    if (intact) {
        if (want && gen == P.gen) return;          /* already on this frame */
        restore(&s);
    }
    if (!want) return;
    geo_t g;
    style_t st;
    style(&st);
    geometry(L, s.h, st.lane_h, &g);
    if (g.y1 <= g.y0 || save(&s, g.y0, g.y1)) return;
    g_nprobe = 0; g_pcount = 0;
    draw(&s, L, &g, ok_data(L, s.w, tb, pos, P.arms), &st);
    /* what the probed pixels hold now (later drawing may have covered one) */
    for (int i = 0; i < g_nprobe; i++) g_probe[i].v = s.pix[g_probe[i].off];
    P.drawn = g_nprobe > 0;
    P.gen = gen;
}

int anolis_wave_plot_get_canvas_pixcels_rgb565(void *plot, void *fb, void *dst, void *src)
{
    if (!A.copy) A.copy = (copy_t)phook_real_fn("libanolis", "anolis_wave_plot_get_canvas_pixcels_rgb565");
    if (pspec_full()) { pcopy_lost(); phwl_off(); return 0; }   /* the meter has the LCD (pspec.c) */
    if (plot && phook_in_phoenix() && api() && povl_main(plot)) {
        const int *d = dst, *s = src;           /* x, y, w, h on the LCD; the plot's place on it */
        if (d && s) pspec_part(d[0] + d[2] - s[0]);
        lanes_frame(plot);
    }
    void *ptr = pptr_copy(plot, dst, src);      /* the mouse pointer (pptr.c) */
    int r = 0;
    if (ptr) pcopy_lost();                      /* (it is on the LCD and not in the frame) */
    if (ptr || !pcopy_screen(plot, fb, dst, src)) r = A.copy ? A.copy(plot, fb, dst, src) : -1;   /* (pcopy.c) */
    pptr_copied(ptr, plot, dst, src);
    return r;
}
