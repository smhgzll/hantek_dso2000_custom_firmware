/* pcopy.c - nograb.so: only what changed in the wave area is copied
 * (libanolis 20250418; docs/PERFORMANCE.md).
 *
 * For every frame libanolis copies the whole background picture into the
 * frame (anolis_wave_plot_backgroud, 616 KB) and phoenix the whole frame to
 * the LCD (anolis_wave_plot_get_canvas_pixcels_rgb565, the same again): 12
 * of the 45 ms that a frame with two clean traces takes. Most of it is the
 * same picture as before.
 *
 * Here the frame is a map of tiles, 16 pixels wide and 8 rows high, with two
 * bits each:
 *
 *   d   the frame may differ from the background picture there. Set by
 *       everything that draws into it (pcopy_mark); the next frame puts the
 *       background back in these tiles only.
 *   c   the LCD may differ from the frame there: d, and the tiles that were
 *       put back. phoenix's copy takes these only.
 *
 * What draws into the frame: dsomod's own traces (pwave.c), the panels
 * (cursors, measurements, texts: libanolis's list) and the overlay (povl.c)
 * say where. libanolis's traces, the phosphor look, the spectrum's screen,
 * the lanes, the mouse pointer and the FFT's labels count as everything.
 *
 * What draws on the LCD: phoenix's menus and windows, and it leaves their
 * places out of its copy. So a tile that was not copied in a frame, because
 * something lay on it, has c set for the next one. A copy without a new
 * frame (the scope is stopped, a menu has closed) is always whole.
 *
 * Should something be drawn that nobody told us about, it does not stay: 4
 * of the 50 rows of tiles take turns in being copied whole, so every place
 * of the screen is fresh after 13 frames. A new background picture (another
 * grid, another theme) is seen in a sample of its pixels.
 *
 * /tmp/dsomod-copy.stats every 5 s. With the file /tmp/dsomod-copy-whole
 * everything is copied as before; with /tmp/dsomod-copy-check the frame and
 * the LCD are compared, pixel by pixel, after every copy (slow). Both are
 * looked for every 5 s. */
#include <stdint.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/syscall.h>
#include <unistd.h>
#include "pcopy.h"
#include "phwl.h"

#ifndef PCOPY_TEST
void *phook_real_fn(const char *lib, const char *name) HIDDEN;
void phook_report(const char *name, const char *state, const char *detail) HIDDEN;
int phook_in_phoenix(void) HIDDEN;
void pcover_counts(unsigned *measured, unsigned *taken) HIDDEN;        /* pcover.c: records measured, and with the values of the one before */
#endif
int povl_main(const void *plot) HIDDEN;         /* povl.c: not the zoom view's plot */

#define F_BACK   0x5ee4cu               /* anolis_wave_plot_backgroud */
#define F_FORE   0x5ee84u               /* anolis_wave_plot_foregroud: the panels' list */
#define F_COPY   0x5f608u               /* anolis_wave_plot_get_canvas_pixcels_rgb565 */

#define P_W      0x9c
#define P_H      0xa0
#ifndef PCOPY_TEST                      /* (the test has other places for them: a PC's pointers are longer) */
#define P_PIX    0xac                   /* uint16_t *: the frame */
#define P_BG     0xb0                   /* uint16_t *: the background picture */
#endif
#define P_PANELS 0x260
#define PN_SHOWN 0x20                   /* a panel: int shown, x, y; its picture (1 w, 2 h); the next one */
#define PN_X     0x24
#define PN_Y     0x28
#define PN_PIC   0x2c
#define PN_NEXT  0x34
#define LCD_W    800

#define TXB 4                           /* a tile: 16 pixels .. */
#define TYB 3                           /* .. by 8 rows */
#define MAXT 64                         /* tiles across and down */
#ifndef TURN
#define TURN 4                          /* rows of tiles copied whole in a frame, in turns */
#endif
#define STATS "/tmp/dsomod-copy.stats"

static struct {
    const void *plot;
    uint16_t *pix, *bg;
    int w, h, rows;
    uint64_t line;                      /* a row's tiles */
    const void *fb;
    int src[4];                         /* the plot's place on the LCD */
    uint64_t d[MAXT], c[MAXT], done[MAXT];
    int fresh;                          /* a frame has begun; its copies are the first ones */
    int cur;                            /* the plot being drawn is this one */
    long tid;
    int turn, phase;
    uint32_t sig[8];
} T;
static volatile int g_lost = 1;         /* nothing is known about the LCD, or the frame */
static int g_state;                     /* 0 not looked at, 1 can be used, -1 cannot */
static int g_whole, g_check;            /* the two files */
static struct { long long t0; unsigned frames, whole, back, lcd, bad_back, bad_lcd, light; } ST;

/* Light frames. With the traces in a layer the rest of the wave area changes
 * only when a value, a cursor or a setting does, and no eye reads more than a
 * few values a second. So while records keep coming (Auto, running) a whole
 * frame is drawn every 100 ms, every 40 ms for a second after a key or a knob,
 * and at once after anything that was drawn into the frame outside of its
 * foreground (the FFT view, the analyzer's lanes) or onto the LCD. In Normal,
 * in Single, after Stop and in Scan and Roll every frame is a whole one: there
 * may be no other after it. */
#define LIGHT_MS   100
#define LIGHT_KEY  40
#define M_RUNNING  0x98d164u            /* u8 */
#define M_SWEEP    0x98cbd4u            /* int: 0 = Auto */
#define M_READMODE 0x98d158u            /* int: 0 = captures with a trigger, 1 roll, 2 scan */
int pcover(const void *plot) HIDDEN;    /* pcover.c */
int ppace_key_ms(void) HIDDEN;          /* ppace.c: ms since the last key, knob or setting */
static int g_light, g_fore, g_need = 1, g_nolight;
static long long g_whole_at;

static inline int rd_int(const void *p, int off) { int v; memcpy(&v, (const char *)p + off, sizeof v); return v; }
static inline void *rd_ptr(const void *p, int off) { void *v; memcpy(&v, (const char *)p + off, sizeof v); return v; }

static long long now_us(void)
{
    struct timespec t = { 0, 0 };
    syscall(SYS_clock_gettime, CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000000LL + t.tv_nsec / 1000;
}

HIDDEN uint32_t pcopy_sample(const uint16_t *p, int n, int k)
{
    uint32_t s = 2166136261u;
    for (int i = k * 53; i < n; i += 53 * 8) s = (s ^ p[i]) * 16777619u;
    return s ^ (uint32_t)n;
}

/* the tiles from column x0 to x1 - 1 */
static inline uint64_t across(int x0, int x1)
{
    int a = x0 >> TXB, n = ((x1 - 1) >> TXB) - a + 1;
    return (n >= 64 ? ~0ull : (1ull << n) - 1) << a;
}

static void all(void)
{
    for (int t = 0; t < T.rows; t++) T.d[t] = T.c[t] = T.line;
}

HIDDEN void pcopy_mark(int x, int y, int w, int h)
{
    if (!g_fore) g_need = 1;
    if (!T.cur) return;
    phwl_over(x, y, w, h);
    int x1 = x + w, y1 = y + h;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x1 > T.w) x1 = T.w;
    if (y1 > T.h) y1 = T.h;
    if (x >= x1 || y >= y1) return;
    uint64_t m = across(x, x1);
    for (int t = y >> TYB; t <= (y1 - 1) >> TYB; t++) { T.d[t] |= m; T.c[t] |= m; }
}

/* (also from the copy's own hook, when another plot may be the current one) */
HIDDEN void pcopy_mark_all(void) { g_need = 1; phwl_over_all(); if (T.plot) all(); }
/* our own traces, all over the frame: nothing that would lie on a layer (it may have them from the next frame on) */
HIDDEN void pcopy_mark_traces(void) { g_need = 1; if (T.plot) all(); }
HIDDEN void pcopy_lost(void) { g_lost = 1; }

/* The FFT view. phoenix draws it by a function of its own (wave_area_draw_fft): the
 * background, a graticule in dB and 17 labels straight into the frame, the channels'
 * traces, Math's trace, the panels. For a light frame it goes from the background to the traces
 * (fft_back(), below). The graticule and the labels stay in the frame, and Math's trace
 * goes into the layer after the channels' (pwave.c). g_view: 0 the other view, 1 the
 * FFT's, before the channels' traces, 2 the FFT's, before Math's; g_shown: 1, the
 * last whole frame was one of the FFT's.
 *
 * And the whole frames in between: the graticule and the labels are 25 ms of work, ten
 * times a second, and always the same. So the frame is kept as it is before the first
 * trace (616 KB, only once the FFT was looked at), and from then on that is the background
 * of this view. It is drawn anew when something that phoenix makes the labels from is
 * another (g_fkey), five times a second while keys and knobs are used (another grid,
 * another theme), and every 10 s whatever is known. */
#define FFT_KEYS 200                            /* ms */
#define FFT_LONG 10000
static int g_view, g_shown;
static uint16_t *g_fbg;                         /* the FFT view's background */
static size_t g_fsize;
static int g_fgood, g_fcall, g_fkeep;           /* it can be used; the FFT view asks for its background; it got this one */
static uint32_t g_fkey, g_fnow;                 /* what it was made from, and what is so now */
static long long g_fat;                         /* when */
static const uint16_t *g_from;                  /* the picture that the frame was put back from */
static int fft_kept(void)
{
    long long ms = (now_us() - g_fat) / 1000;
    int key = ppace_key_ms();
    return g_fgood && g_fbg && !g_nolight && g_fkey == g_fnow && ms < FFT_LONG && !(key >= 0 && key < 1000 && ms >= FFT_KEYS);
}
HIDDEN void pcopy_fft_keep(void)                /* before the first trace of a frame */
{
    if (g_view != 1 || g_light || g_fkeep || !T.cur || !T.plot) return;
    size_t n = (size_t)T.w * (size_t)T.h * 2;
    g_fgood = 0;
    if (g_fsize != n) { free(g_fbg); g_fbg = malloc(n); g_fsize = g_fbg ? n : 0; }
    if (!g_fbg) return;
    memcpy(g_fbg, T.pix, n);
    memset(T.d, 0, sizeof T.d);                 /* the frame is this picture now, all of it */
    g_from = g_fbg; g_fkey = g_fnow; g_fat = now_us(); g_fgood = 1;
}
HIDDEN int pcopy_fft(void) { return g_view; }
HIDDEN void pcopy_fft_next(void) { if (g_view == 1) g_view = 2; }
HIDDEN void pcopy_fft_grid(void) { if (T.plot) all(); }         /* it is drawn into the frame, all over it */
HIDDEN void pcopy_same_view(const void *plot) { if (g_light && !g_view != !g_shown) pcopy_whole(plot); }

HIDDEN void pcopy_mark_panels(const void *plot)
{
    if (!T.cur || plot != T.plot) return;
    const void *p = rd_ptr(plot, P_PANELS);
    for (int i = 0; p; p = rd_ptr(p, PN_NEXT)) {
        if (++i > 200) { all(); return; }
        const int *pic = rd_ptr(p, PN_PIC);
        if (rd_int(p, PN_SHOWN) && pic) pcopy_mark(rd_int(p, PN_X), rd_int(p, PN_Y), pic[1], pic[2]);
    }
}

/* rows of n bytes from s to d. Memory answers faster when several rows are
 * read before they are written (F1C200s: 5.0 ms instead of 6.1 for a frame) */
static void rows_copy(uint8_t *d, int dw, const uint8_t *s, int sw, int rows, int n)
{
    while (rows > 0) {
        int k = rows < 4 ? rows : 4;
        const uint8_t *q = s;
        for (int r = 0; r < k; r++, q += sw)
            for (const uint8_t *p = (const uint8_t *)((uintptr_t)q & ~31ul) + 28; p < q + n; p += 32)
                (void)*(const volatile uint32_t *)(const void *)p;
        for (int r = 0; r < k; r++, d += dw, s += sw) memcpy(d, s, (size_t)n);
        rows -= k;
    }
}

static int bits(uint64_t m) { return __builtin_popcount((uint32_t)m) + __builtin_popcount((uint32_t)(m >> 32)); }

/* the first run of tiles in m, taken out of it */
static inline int run(uint64_t *m, int *n)
{
    int a = __builtin_ctzll(*m);
    uint64_t r = ~(*m >> a);
    *n = r ? __builtin_ctzll(r) : 64;
    if (*n > 64 - a) *n = 64 - a;
    *m &= *n >= 64 ? 0 : ~(((1ull << *n) - 1) << a);
    return a;
}

static void stats(void)
{
    long long t = now_us();
    ST.frames++;
    if (!ST.t0) ST.t0 = t;
    if (t - ST.t0 < 5000000) return;
    unsigned tiles = (unsigned)(T.rows * bits(T.line)), f = ST.frames;
    char b[260];
    int n = snprintf(b, sizeof b, "frames=%u light=%u background_pct=%u lcd_pct=%u whole=%u bad_back=%u bad_lcd=%u%s\n",
                     f, ST.light, tiles ? ST.back / f * 100 / tiles : 0, tiles ? ST.lcd / f * 100 / tiles : 0, ST.whole,
                     ST.bad_back, ST.bad_lcd, g_whole ? " off" : g_check ? " checked" : "");
#ifndef PCOPY_TEST
    static unsigned was[2];
    unsigned now[2];
    pcover_counts(&now[0], &now[1]);
    n += snprintf(b + n, sizeof b - (size_t)n, "measured=%u taken=%u\n", now[0] - was[0], now[1] - was[1]);
    was[0] = now[0]; was[1] = now[1];
#endif
    int fd = syscall(SYS_open, STATS, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd >= 0) { syscall(SYS_write, fd, b, n); syscall(SYS_close, fd); }
    int whole = syscall(SYS_access, "/tmp/dsomod-copy-whole", F_OK) == 0;
    if (whole != g_whole) g_lost = 1;
    g_whole = whole;
    g_check = syscall(SYS_access, "/tmp/dsomod-copy-check", F_OK) == 0;
    g_nolight = syscall(SYS_access, "/tmp/dsomod-light-off", F_OK) == 0;
    unsigned bb = g_check ? ST.bad_back : 0, bl = g_check ? ST.bad_lcd : 0;     /* (they add up) */
    memset(&ST, 0, sizeof ST);
    ST.t0 = t; ST.bad_back = bb; ST.bad_lcd = bl;
}

static int light(const void *plot)
{
    long long t = now_us();
    int key = ppace_key_ms();
    if (g_state > 0 && !g_nolight && !g_need && !g_lost && !g_whole && plot && plot == T.plot && phook_in_phoenix() && povl_main(plot) && !pcover(plot) && phwl_ready() &&
        *(const volatile uint8_t *)(uintptr_t)M_RUNNING && !*(const volatile int *)(uintptr_t)M_SWEEP && !*(const volatile int *)(uintptr_t)M_READMODE &&
        rd_ptr(plot, P_PIX) == (void *)T.pix && rd_ptr(plot, P_BG) == (void *)T.bg && rd_int(plot, P_W) == T.w && rd_int(plot, P_H) == T.h &&
        t - g_whole_at < (key >= 0 && key < 1000 ? LIGHT_KEY : LIGHT_MS) * 1000LL) return 1;
    if (plot && povl_main(plot)) { g_whole_at = t; g_need = 0; }
    return 0;
}

HIDDEN int pcopy_light(void) { return g_light; }
HIDDEN void pcopy_fore(int on) { g_fore = on; }
HIDDEN int pcopy_light_ms(void) { return g_state > 0 && !g_nolight && !g_need && phwl_ready() ? LIGHT_MS : 0; }
HIDDEN void pcopy_whole(const void *plot)
{
    if (!g_light || plot != T.plot) return;
    g_light = 0;
    g_whole_at = now_us();
    pcopy_back(plot);
}

HIDDEN void pcopy_frame(const void *plot)
{
    if (!g_light) g_shown = g_view != 0;
    g_view = 0;
    g_light = light(plot);
    T.cur = 0;
    phwl_frame(plot, g_light);
    if (g_state <= 0 || !plot || !povl_main(plot)) return;
    uint16_t *pix = rd_ptr(plot, P_PIX), *bg = rd_ptr(plot, P_BG);
    int w = rd_int(plot, P_W), h = rd_int(plot, P_H);
    if (!pix || !bg || w < 64 || h < 32 || w > MAXT << TXB || h > MAXT << TYB) { T.plot = NULL; return; }
    stats();
    if (g_whole) { T.plot = NULL; return; }
    if (plot != T.plot || pix != T.pix || bg != T.bg || w != T.w || h != T.h) {
        T.plot = plot; T.pix = pix; T.bg = bg; T.w = w; T.h = h;
        T.rows = (h + (1 << TYB) - 1) >> TYB;
        T.line = across(0, w);
        g_lost = 1;
        g_fgood = 0;
    }
    T.tid = syscall(SYS_gettid);
    T.cur = 1;
    T.fresh = 1;
    /* what the last frame did not bring to the LCD had something on it */
    for (int t = 0; t < T.rows; t++) { T.c[t] |= T.line & ~T.done[t]; T.done[t] = 0; }
    if (g_lost) { g_lost = 0; all(); ST.whole++; }
    if (g_light) { ST.light++; return; }
    /* a few rows in turn, whatever is known */
    for (int i = 0; i < TURN; i++) { T.d[T.turn] = T.c[T.turn] = T.line; if (++T.turn >= T.rows) T.turn = 0; }
}

HIDDEN int pcopy_back(const void *plot)
{
    if (!T.cur || plot != T.plot) return 0;
    int k = T.phase++ & 7, n = T.w * T.h;
    if (pcopy_sample(T.bg, n, k) != T.sig[k]) {
        for (k = 0; k < 8; k++) T.sig[k] = pcopy_sample(T.bg, n, k);
        all();
        g_fgood = 0;
    }
    const uint16_t *bg = T.bg;
    g_fkeep = 0;
    if ((g_fcall || g_view) && fft_kept()) { bg = g_fbg; g_fkeep = 1; }
    if (bg != g_from) { all(); g_from = bg; }
    const int st = T.w * 2;
    for (int t = 0; t < T.rows; t++) {
        uint64_t m = T.d[t];
        T.c[t] |= m;
        T.d[t] = 0;
        ST.back += (unsigned)bits(m);
        int y = t << TYB, rows = y + (1 << TYB) > T.h ? T.h - y : 1 << TYB;
        while (m) {
            int len, a = run(&m, &len), x = a << TXB, e = (a + len) << TXB;
            if (e > T.w) e = T.w;
            size_t at = (size_t)(y * T.w + x);
            rows_copy((uint8_t *)(T.pix + at), st, (const uint8_t *)(bg + at), st, rows, (e - x) * 2);
        }
    }
    if (g_check) for (int i = 0; i < n; i++) ST.bad_back += T.pix[i] != bg[i];
    return 1;
}

/* dst: a part of the LCD (x, y, w, h); src: the whole plot's place on it */
HIDDEN int pcopy_screen(const void *plot, void *fb, const int *dst, const int *src)
{
    if (g_state > 0 && plot && src) phwl_show(plot, src);
    if (g_state <= 0 || plot != T.plot || !plot || !fb || !dst || !src) return 0;
    /* another thread's copy (a window was closed): whole, of a frame that may
     * be half drawn */
    if (syscall(SYS_gettid) != T.tid) { g_lost = 1; return 0; }
    int x0 = dst[0] - src[0], y0 = dst[1] - src[1], x1 = x0 + dst[2], y1 = y0 + dst[3];
    if (src[2] != T.w || x0 < 0 || y0 < 0 || x1 > T.w || y1 > T.h || x0 >= x1 || y0 >= y1 ||
        dst[0] < 0 || dst[0] + dst[2] > LCD_W || dst[1] < 0) { g_lost = 1; return 0; }
    if (fb != T.fb || memcmp(src, T.src, sizeof T.src)) {
        T.fb = fb; memcpy(T.src, src, sizeof T.src);
        for (int t = 0; t < T.rows; t++) T.c[t] = T.line;
    }
    /* the tiles that this part has whole */
    int in0 = (x0 + (1 << TXB) - 1) >> TXB, in1 = x1 == T.w ? (T.w - 1) >> TXB : (x1 >> TXB) - 1;
    uint64_t want = across(x0, x1), whole = in0 <= in1 ? across(in0 << TXB, (in1 + 1) << TXB) : 0;
    int again = !T.fresh;
    for (int t = y0 >> TYB; t <= (y1 - 1) >> TYB && !again; t++) again = (T.done[t] & want & whole) != 0;
    if (again) T.fresh = 0;                 /* the same frame once more: whole, like the other parts of it */
    uint8_t *lcd = fb;
    for (int t = y0 >> TYB; t <= (y1 - 1) >> TYB; t++) {
        int ya = t << TYB, yb = ya + (1 << TYB);
        if (yb > T.h) yb = T.h;
        int full = ya >= y0 && yb <= y1;
        if (ya < y0) ya = y0;
        if (yb > y1) yb = y1;
        uint64_t m = again ? want : T.c[t] & want;
        ST.lcd += (unsigned)bits(m);
        while (m) {
            int len, a = run(&m, &len), x = a << TXB, e = (a + len) << TXB;
            if (x < x0) x = x0;
            if (e > x1) e = x1;
            rows_copy(lcd + ((ya + src[1]) * LCD_W + x + src[0]) * 2, LCD_W * 2,
                      (const uint8_t *)(T.pix + ya * T.w + x), T.w * 2, yb - ya, (e - x) * 2);
        }
        if (full) { T.done[t] |= whole; T.c[t] &= ~whole; }
    }
    if (g_check)
        for (int y = y0; y < y1; y++) {
            const uint16_t *a = T.pix + y * T.w, *b = (const uint16_t *)fb + (y + src[1]) * LCD_W + src[0];
            for (int x = x0; x < x1; x++) ST.bad_lcd += a[x] != b[x];
        }
    return 1;
}

#ifndef PCOPY_TEST
static uint32_t fnv1a(const uint8_t *p, uint32_t n)
{
    uint32_t h = 2166136261u;
    while (n--) h = (h ^ *p++) * 16777619u;
    return h;
}

#define FFT_VIEW   0x2bdacu             /* wave_area_draw_fft */
#define FFT_BACK   0x2bdc0u             /*   its call of anolis_wave_plot_backgroud */
#define FFT_PAGE   0x8000u              /* with ppace.c's */
#define FFT_SPAN   0x2bc78u             /* what it calls for the span .. */
#define FFT_LABEL  0x60428u             /* .. and for a label: fft_db_label_value */
#define FFT_CENTRE 0x996dc0u           /* g_fft_center_freq */
int pla_call_hook(uint32_t site, uint32_t page, void *to) HIDDEN;      /* pla.c */
int anolis_wave_plot_backgroud(void *plot);     /* phook.c's */
void pcopy_fft_back(void) HIDDEN;

/* what the graticule and the labels are made from: the view's places and steps, the FFT's
 * centre and span, and two labels as phoenix writes them (offset, scale, unit) */
static uint32_t fft_key(const int *v)
{
    typedef int (*span_t)(int);
    typedef void (*label_t)(int, char *, int);
    static const uint8_t AT[] = { 8, 9, 0x10, 0x12, 0x16, 0x1a, 0x1b };
    struct { int v[sizeof AT], span; uint64_t centre; char lo[36], hi[36]; } k;
    memset(&k, 0, sizeof k);
    for (unsigned i = 0; i < sizeof AT; i++) k.v[i] = v[AT[i]];
    k.span = ((span_t)(uintptr_t)FFT_SPAN)(8);
    memcpy(&k.centre, (const void *)(uintptr_t)FFT_CENTRE, sizeof k.centre);
    ((label_t)(uintptr_t)FFT_LABEL)(0, k.lo, 0);
    ((label_t)(uintptr_t)FFT_LABEL)(0, k.hi, 100);
    return fnv1a((const uint8_t *)&k, sizeof k);
}

/* 1: go on with the traces. v: the wave area (wave_area_draw_fft's first argument) */
__attribute__((used)) static int fft_back(void *plot, const int *v)
{
    int mine = plot && povl_main(plot);
    g_fkeep = 0;
    if (mine) { g_fnow = fft_key(v); g_fcall = 1; }
    anolis_wave_plot_backgroud(plot);
    if (mine) { g_view = 1; pcopy_same_view(plot); }
    g_fcall = 0;
    return mine && (g_light || g_fkeep);
}
#ifdef __arm__
/* r4 (its first argument), fp (the second) and the stack are as the code at 0x2c070 has them */
__asm__(
    ".text\n.arm\n.align 2\n.hidden pcopy_fft_back\n.global pcopy_fft_back\n.type pcopy_fft_back, %function\npcopy_fft_back:\n"
    "    push {r4, lr}\n    mov r1, r4\n    bl fft_back\n    cmp r0, #0\n    pop {r4, lr}\n    bxeq lr\n    ldr pc, 1f\n"
    "1:  .word 0x2c070\n");
#endif

HIDDEN void pcopy_start(void)
{
    if (g_state || !phook_in_phoenix()) return;
    static const struct { uint32_t at, n, fnv; } FN[] = {
        { F_BACK, 56, 0xd23acdff }, { F_FORE, 600, 0xaf915cc6 }, { F_COPY, 128, 0x7721a409 },
    };
    const uint8_t *lib = phook_real_fn("libanolis", "anolis_wave_plot_backgroud");
    g_state = lib && !((uintptr_t)(lib - F_BACK) & 0xfff) ? 1 : -1;
    for (unsigned i = 0; i < 3 && g_state > 0; i++)
        if (fnv1a(lib - F_BACK + FN[i].at, FN[i].n) != FN[i].fnv) g_state = -1;
    phook_report("tiles", g_state > 0 ? "on" : "stock", g_state > 0 ? "only the changed parts of the wave area are copied" :
                 "libanolis's copying code differs: every frame is copied whole");
    if (g_state > 0) {
        int ok = fnv1a((const uint8_t *)(uintptr_t)FFT_VIEW, 768) == 0xc93e441e && !pla_call_hook(FFT_BACK, FFT_PAGE, (void *)pcopy_fft_back);
        phook_report("fft_view", ok ? "on" : "stock", ok ? "the FFT's graticule and labels are not drawn for every picture" : "another function draws the FFT's view");
    }
}
#endif
