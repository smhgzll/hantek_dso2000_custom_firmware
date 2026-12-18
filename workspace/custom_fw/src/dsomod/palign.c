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
 *
 * ALIGN=independent (Trigger > Edge > Align): the channel that is not the
 * source is drawn from its own crossing of its own level, next to the
 * trigger (strig.h; docs/TRIGGER_ENGINE.md#independent-trigger-software-for-each-channel):
 *  - with points between the samples here, by where its drawing starts;
 *  - otherwise pwave.c moves its segments on the screen (palign_view);
 *  - Average moves each of its records to its own crossing (al_move).
 * Its samples stay as they were. The delays between the channels are put
 * right by the known move (palign_moved), or have no value with Average.
 * Where the trigger is in the record: the screen's centre is the record's
 * place of the horizontal position (pui.c's record bar); ALIGN_STATS says how
 * far from there the source's own crossing is ("geo"), so that this can be
 * checked on a real scope.
 */
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>
#include "palign.h"
#include "strig.h"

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
#define P_DELAY   0x98c820u            /* int64: the horizontal position, ps: the screen's centre from the trigger */
#define P_RATE    0x98dd40u            /* double x 3: the sample rate; points a second of a frame; of one in sweep 1 */
#define P_SWEEP   0x98cbd4u            /* int */
#define P_ACQ     0x98d154u            /* int: 0 normal, 1 average, 2 peak detect, 3 high resolution */
#define P_ZOOM    0x98c9d0u            /* int */
#define P_SLOPE   0x98cbecu            /* u16: 0 rising, 1 falling, 2 either */
#define W_COPY    0x9bffacu            /* u16 for each W register as written; 0x13 + 2 ch: level << 8 | level - band */
#define CH_INVERT 29                   /* P_CH + 32 ch + 29: u8, the channel's codes are the FPGA's, negated */
#define SPAN      4096                 /* samples to each side looked at for a crossing */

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
static volatile int g_way;             /* ALIGN: 0 hardware, 1 independent */
static struct { int k; } g_seq;        /* the channels of this frame so far */
static int64_t g_moved_by[4];          /* how far each channel's points were moved in this frame, 1/400 sample */
static int g_step;                     /* their step, 1/400 sample a point */
static volatile uint32_t g_moved, g_off, g_none, g_vmoved, g_vnone, g_amoved, g_veto;
static volatile uint32_t g_tfound, g_tlost;    /* the trigger's 8 samples in the source's record, or not */
static int64_t g_toff;                 /* where the trigger is in the source's record less where the
                                        * screen's geometry puts it, 1/400 sample ... */
static uint64_t g_tkey;                /* ... with these settings */
static int64_t g_atrig = -1;           /* Average: where the trigger is in the records, 1/400 sample ... */
static int g_alen;                     /* ... that are this long */
static volatile uint32_t g_afound, g_alost;
static volatile int g_rec[4];          /* the other channel's last: its window, record, where it was placed (samples) */
static volatile int g_valid;           /* the last record's samples that hold the capture (valid()) */
static volatile uint32_t g_up, g_down, g_across;    /* the source at the trigger, each frame: up, down, neither */
static volatile uint32_t g_ups, g_downs;            /* the same, never reset: for ptrig.c's Auto sensitivity */
static struct { int64_t sum, sq; int max; uint32_t n; } g_geo, g_vgeo;    /* the source's crossing from where it should be */
static struct { int64_t sum, sq; int lo, hi; uint32_t n; } g_drawn[2];     /* each channel's drawn crossing from the trigger, 1/100 point */

static uint8_t u8(uint32_t at) { return *(const volatile uint8_t *)(uintptr_t)at; }
static int i32(uint32_t at) { return *(const volatile int *)(uintptr_t)at; }
static unsigned u16(uint32_t at) { return *(const volatile uint16_t *)(uintptr_t)at; }

/* the independent trigger is at work for channel ch: Edge, the source CH1 or CH2 and on,
 * ch the other one and on, no task of phoenix's, not peak detect (its points are pairs) */
static int indep(int ch)
{
    unsigned src = u16(TRIG_BASE + 16);
    return g_on && g_way == 1 && i32(P_TASK) == 0 && i32(TRIG_BASE + 8) == 0 && src < 2 && ch >= 0 && ch < 2 &&
           ch != (int)src && u8(P_CH + 32 * src) && u8(P_CH + 32 * ch) && i32(P_ACQ) != 2;
}

/* channel ch's own edge, in its record's codes, as if it were the source: the level and the band
 * phoenix keeps in the FPGA for it (W 0x13 / 0x15), the slope. A level that its signal does not
 * cross goes to the signal's middle. The noise widens the band and places slow edges */
static void own(int ch, st_cfg_t *c, int fine)
{
    unsigned r = u16(W_COPY + 2u * (0x13u + 2u * (unsigned)ch)), slope = u16(P_SLOPE);
    int level = (int)(r >> 8) - 128, band = (int)(r >> 8) - (int)(r & 255);
    if (band < 1 || band > 60) band = 4;
    if (slope > 2) slope = 0;
    if (u8(P_CH + 32u * (unsigned)ch + CH_INVERT)) {
        level = -level;
        slope = slope == ST_RISE ? ST_FALL : slope == ST_FALL ? ST_RISE : slope;
    }
    *c = (st_cfg_t){ level, band, (int)slope, 0, 1, 1, fine ? g_mine[0] : 0, fine ? g_mine[1] : 0 };
}

/* the crossing of x[0..len) nearest to t (1/400 sample), looked for within SPAN samples */
static int crossing(int ch, const int16_t *x, int len, int64_t t, int fine, st_hit_t *h)
{
    int64_t c = t / AL_ONE;
    int lo = c - SPAN < 0 ? 0 : c - SPAN > len ? len : (int)(c - SPAN), hi = c + SPAN > len ? len : c + SPAN < 0 ? 0 : (int)(c + SPAN);
    if (hi - lo < 16) return 0;
    st_env_t e;
    st_cfg_t cf;
    st_env(x + lo, hi - lo, &e);
    own(ch, &cf, fine);
    return st_find(x, len, &cf, &e, t, SPAN, h);
}

static void geo(int64_t d, int view)
{
    if (d > 1000 * AL_ONE || d < -1000 * AL_ONE) d = d > 0 ? 1000 * AL_ONE : -1000 * AL_ONE;
    if (view) { g_vgeo.sum += d; g_vgeo.sq += d * d; if ((d < 0 ? -d : d) > g_vgeo.max) g_vgeo.max = (int)(d < 0 ? -d : d); g_vgeo.n++; }
    else { g_geo.sum += d; g_geo.sq += d * d; if ((d < 0 ? -d : d) > g_geo.max) g_geo.max = (int)(d < 0 ? -d : d); g_geo.n++; }
}

/* the channels come in their order, those of the frame that are on; ch, or -1. The trigger's
 * points come before them (they start the count again), and the frame after them (palign_frame).
 * (Not by the time between them: phoenix's own thread may wait more than a frame's time between
 * two channels, seen on a DSO2D15 about once in 600 frames.) A frame that is drawn again while
 * Normal waits has no trigger's points, and its end may not come: past the last channel the
 * count goes round. between() tells the two apart by their records where it can */
static int next_channel(void)
{
    int on = 0;
    for (int ch = 0; ch < 4; ch++) on += u8(P_CH + 32u * (unsigned)ch) != 0;
    if (g_seq.k >= on) g_seq.k = 0;
    if (g_seq.k == 0) memset(g_moved_by, 0, sizeof g_moved_by);
    for (int ch = 0, k = 0; ch < 4; ch++)
        if (u8(P_CH + 32u * (unsigned)ch) && k++ == g_seq.k) {
            g_seq.k++;
            return ch;
        }
    g_seq.k++;
    return -1;
}

/* where the 8 samples the FPGA gives of its trigger (R 0x00) start in x: the place nearest to
 * sample c, within w samples of it; -1: they are not in it, or they are all the same (nothing to
 * tell by). On a DSO2D15 they were in the source's record in each capture (the trigger between
 * their 4th and 5th), and never in the other channel's */
static int64_t find_trigger(const int16_t *x, int len, int64_t c, int w)
{
    const int16_t *s = (const int16_t *)(uintptr_t)P_SAMPLES;
    int i, flat = 1;
    for (i = 1; i < 8; i++)
        if (s[i] != s[0]) flat = 0;
    if (flat || !x) return -1;
    for (int j = 0; j <= 2 * w; j++) {
        int64_t k = c + (j & 1 ? -(int64_t)(j + 1) / 2 : (int64_t)j / 2);
        if (k < 0 || k + 8 > len) continue;
        if (x[k] != s[0] && x[k] != -s[0]) continue;
        for (i = 0; i < 8 && x[k + i] == s[i]; i++) ;
        if (i == 8) return k;
        for (i = 0; i < 8 && x[k + i] == -s[i]; i++) ;   /* (an inverted source) */
        if (i == 8) return k;
    }
    return -1;
}

/* points between the samples: channel ch drawn from its own crossing. q: what it is drawn
 * with (after the trigger's place); x, len: its record. ch: CH1 or CH2 by their order, -1 not
 * known. Returns the channel it was */
static int between(int ch, int *q, const int16_t *x, int len)
{
    unsigned src = u16(TRIG_BASE + 16);
    int raw = i32(P_ACQ) == 0;
    int64_t d;
    double rate;
    memcpy(&d, (const void *)(uintptr_t)P_DELAY, 8);
    memcpy(&rate, (const void *)(uintptr_t)P_RATE, 8);
    if (!(rate > 0) || q[W_STEP] <= 0 || q[W_N] <= 0 || !x || len < 32) return ch;
    int64_t from = (int64_t)q[W_FROM] * AL_ONE + q[W_FRAC];
    /* the trigger by the screen's geometry: its centre less the horizontal position. Where it is in
     * the record: the source's crossing next to its 8 samples. The two differ on a DSO2D15 by the
     * horizontal position's part of 8 ns (0 to 3 samples at 500 MSa/s); phoenix draws the source
     * and its marker at the second. With the trigger off the screen it is not in the record. The source comes first (CH1) or last (CH2): this
     * capture's, or the last one with the same settings */
    int64_t t = from + (int64_t)q[W_N] * q[W_STEP] / 2 - (int64_t)((double)d * 1e-12 * rate * AL_ONE);
    uint64_t key = (uint64_t)d ^ ((uint64_t)(int64_t)rate << 16) ^ ((uint64_t)(unsigned)q[W_STEP] << 40) ^
                   (uint64_t)(unsigned)q[W_N] ^ ((uint64_t)(unsigned)len << 24);
    int64_t r = t + (g_tkey == key ? g_toff : 0), k = -1;
    st_hit_t h;
    /* a record with the trigger's 8 samples is the source's. (Not the other way round: in a frame
     * that Auto makes without a trigger they are the last trigger's, in neither record. Not with
     * Average or High Res: their records are not the samples of one capture) */
    if (raw && (k = find_trigger(x, len, r / AL_ONE - 3, 8)) >= 0 && ch != (int)src) {
        g_veto++;
        ch = (int)src;
    }
    if (ch < 0 || ch > 1) return ch;
    if (ch == (int)src) {
        if (k < 0) k = find_trigger(x, len, r / AL_ONE - 3, len);
        int64_t at;
        if (k >= 0) at = (k + 3) * AL_ONE + AL_ONE / 2;           /* between the 4th and the 5th */
        else if (i32(P_ACQ) == 1 && g_alen <= len && g_atrig >= 0) at = g_atrig;
        /* (an average: where they were in its records, which are the first samples of this one: on a
         * DSO2D15 at 50 ns/div 864 of 4064) */
        else {
            g_tlost++;
            g_toff = 0;
            g_tkey = key;
            return ch;
        }
        if (crossing(ch, x, len, at, 1, &h) && h.at - at < 3 * AL_ONE && at - h.at < 3 * AL_ONE) at = h.at;
        g_tfound++;
        g_toff = at - t;
        g_tkey = key;
        geo(g_toff, 0);
        return ch;
    }
    /* a trigger off the screen (on a DSO2D15 at 50 ns/div past about ±420 ns; its samples are then
     * not in the record at all): at the screen's centre */
    int64_t w1 = from + (int64_t)q[W_N] * q[W_STEP];
    if (r < from || r > w1) r = from + (w1 - from) / 2;
    g_rec[0] = (int)(from / AL_ONE); g_rec[1] = (int)(w1 / AL_ONE); g_rec[2] = len; g_rec[3] = (int)(r / AL_ONE);
    if (!crossing(ch, x, len, r, 1, &h)) { g_none++; return ch; }
    int64_t s = h.at - r, nf = from + s, end = nf + (int64_t)q[W_N] * q[W_STEP];
    if (nf < (int64_t)AL_SIDE * AL_ONE || end > (int64_t)(len - AL_SIDE) * AL_ONE) { g_off++; return ch; }
    q[W_FROM] = (int)(nf / AL_ONE);
    q[W_FRAC] = (int)(nf % AL_ONE);
    g_moved_by[ch] = s;
    g_step = q[W_STEP];
    g_moved++;
    return ch;
}

/* how many of a channel's record's samples hold the capture (len: its buffer). phoenix reads the
 * first 864 (0x360) of the 4064 when the screen shows fewer than 800 samples, else those on the
 * screen and 64 (acq_state_machine_step 0x5b574; acq_rewindow_stopped_frame 0x587cc the same), and draws
 * from their middle: from (n - shown) / 2 - 8, shown + 16 samples. So they are 2 from + that many,
 * as phoenix gave them (p). The rest of the buffer was 0 on a DSO2D15. Looked at past them, a
 * channel whose level its signal did not cross (after its coupling went to GND and back) had its
 * middle worked out with those 0s and its "edge" where they start, 430 samples away: half of its
 * trace was drawn from the 0s. (For the independent trigger only: phoenix's own drawing is left
 * as it was) */
static int valid(const int *p, int len)
{
    int64_t v = 2 * (int64_t)p[W_FROM] + p[W_NSRC];
    return p[W_FROM] >= 0 && p[W_NSRC] > 0 && v > 4 * AL_SIDE && v < len ? (int)v : len;
}

static int ours(void)
{
    unsigned src = *(const volatile uint16_t *)(uintptr_t)(TRIG_BASE + 16);
    return g_on && !g_stock && i32(P_TASK) == 0 && i32(TRIG_BASE + 8) == 0 && src < 2 && u8(P_CH + 32 * src);
}

static int level(void)
{
    return i32(TRIG_BASE + 20 + 4 * *(const volatile uint16_t *)(uintptr_t)(TRIG_BASE + 16));
}

/* where channel ch is drawn: the crossing of its points y[0..n) through their middle on the slope set,
 * nearest the trigger's place on the screen (tp, 1/100 point), from it. What the screen shows, frame
 * by frame, without a screenshot: both channels with Hardware, and with Independent the moved one */
static void drawn(int ch, const int16_t *y, int n, int64_t tp)
{
    if (ch < 0 || ch > 1 || !y || n < 16 || tp < 0 || tp > (int64_t)n * 100) return;
    int lo = y[0], hi = y[0], fall = u16(P_SLOPE) == 1;
    for (int i = 1; i < n; i++) { if (y[i] < lo) lo = y[i]; if (y[i] > hi) hi = y[i]; }
    if (hi - lo < 8) return;
    int64_t best = -1, m2 = lo + hi;                  /* the middle, doubled */
    for (int i = 1; i < n; i++) {
        int64_t a = 2 * y[i - 1] - m2, b = 2 * y[i] - m2;
        if (fall ? !(a > 0 && b <= 0) : !(a < 0 && b >= 0)) continue;
        int64_t at = (int64_t)(i - 1) * 100 + (a * 100) / (a - b);
        if (best < 0 || (at > tp ? at - tp : tp - at) < (best > tp ? best - tp : tp - best)) best = at;
    }
    if (best < 0) return;
    int d = (int)(best - tp);
    if (!g_drawn[ch].n || d < g_drawn[ch].lo) g_drawn[ch].lo = d;
    if (!g_drawn[ch].n || d > g_drawn[ch].hi) g_drawn[ch].hi = d;
    g_drawn[ch].sum += d;
    g_drawn[ch].sq += (int64_t)d * d;
    g_drawn[ch].n++;
}

/* phoenix and no one else calls this: the acquisition thread */
void anolis_wave_data_interpolate(void *dst, void *src, const int *p)
{
    static draw_t real;
    if (!real) real = (draw_t)phook_real_fn("libanolis", "anolis_wave_data_interpolate");
    if (!real) return;
    uintptr_t at = (uintptr_t)p;
    if (g_on && at == P_REC && (!g_stock || g_way)) {
        int q[W_INTS], f, kind = p[W_KIND], ch = next_channel();
        memcpy(q, p, sizeof q);
        if (g_at && ours()) {
            for (f = q[W_FRAC] + g_at; f < 0; f += AL_ONE) q[W_FROM]--;
            for (; f >= AL_ONE; f -= AL_ONE) q[W_FROM]++;
            q[W_FRAC] = f;
            if (q[W_FROM] < 3) memcpy(q, p, sizeof q);
        }
        const int16_t *x = *(const int16_t *const *)((const char *)src + 4);
        int len = *(const int *)((const char *)src + 8), n = *(const int *)((const char *)dst + 8) - q[W_TO];
        if (ch < 2 && *(const int *)src == 2 && (indep(0) || indep(1))) ch = between(ch, q, x, g_valid = valid(p, len));
        int mine = !g_stock && kind == 2 && *(const int *)src == 2 && x && len > 2 * AL_SIDE && q[W_FROM] >= 0 && q[W_FRAC] >= 0 && q[W_STEP] > 0 && q[W_TO] >= 0;
        if (n > q[W_N]) n = q[W_N];
        if (mine) q[W_KIND] = 0;               /* (the nearest samples: only for what else it writes) */
        real(dst, src, q);
        int16_t *y = *(int16_t *const *)((const char *)dst + 4);
        if (mine && y) al_draw(y + q[W_TO], n, x, len, q[W_FROM] * AL_ONE + q[W_FRAC], q[W_STEP], g_wide);
        if (y && p[W_STEP] > 0 && n > 0) {
            int64_t dps;
            double rate;
            memcpy(&dps, (const void *)(uintptr_t)P_DELAY, 8);
            memcpy(&rate, (const void *)(uintptr_t)P_RATE, 8);
            drawn(ch, y + q[W_TO], n, (int64_t)p[W_N] * 50 - (int64_t)((double)dps * 1e-12 * rate * AL_ONE * 100 / p[W_STEP]));
        }
        return;
    }
    real(dst, src, p);
    if (!g_on || at != P_TRIG) return;
    g_seq.k = 0;                               /* the channels come after it */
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
    if (indep(!ch) && ch == (int)u16(TRIG_BASE + 16) && in && n >= 32) {
        /* the source, before it is moved: where its trigger is (its 8 samples), for the other
         * channel. It comes first (CH1) or last (CH2): this capture's, or the last one's */
        int64_t k = find_trigger(in, n, g_alen == n && g_atrig >= 0 ? g_atrig / AL_ONE - 3 : n / 2, n);
        if (k >= 0) {
            int64_t at = (k + 3) * AL_ONE + AL_ONE / 2;
            st_hit_t h;
            if (crossing(ch, in, n, at, 1, &h) && h.at - at < 3 * AL_ONE && at - h.at < 3 * AL_ONE) at = h.at;
            g_atrig = at;
            g_alen = n;
            g_afound++;
        } else g_alost++;
    }
    if (indep(ch) && in && n >= 32 && n <= AL_MAX) {
        /* the independent trigger: this record to its own crossing, next to where the trigger is in
         * it: from the source's 8 samples, or else the record's middle less the horizontal position */
        int64_t d;
        double rate;
        st_hit_t h;
        memcpy(&d, (const void *)(uintptr_t)P_DELAY, 8);
        memcpy(&rate, (const void *)(uintptr_t)P_RATE, 8);
        /* (not with the source's part of a sample: its records are moved by it to one place, which
         * is as far from this one in each capture) */
        int64_t t = g_alen == n && g_atrig >= 0 ? g_atrig : (int64_t)n * AL_ONE / 2 - (int64_t)((double)d * 1e-12 * rate * AL_ONE);
        if (rate > 0 && crossing(ch, in, n, t, 1, &h) && h.at - t > -(int64_t)n * AL_ONE / 2 && h.at - t < (int64_t)n * AL_ONE / 2) {
            al_move(in, n, (int)(h.at - t), g_wide);
            g_amoved++;
            g_avgs++;
            palign_average_rest(ch, ctx, in, out, n);
            return;
        }
    }
    if (g_averaged) { al_shift(in, n, f, g_wide); g_avgs++; }
    palign_average_rest(ch, ctx, in, out, n);
}

/* pwave.c, with each segment of a channel on its way to the screen when there are no
 * points between the samples: 1 and how far to move it (samples) for the independent trigger.
 * d, n: its points; start: the point at its left edge; span: points across it. *valid: how many
 * of them hold the capture: those on the screen and as many to each side as to its left (on a
 * DSO2D15 at 200 us/div 75 + 3850 + 75 = 4000 of 4064, the rest 0, as with points between the
 * samples: valid()). A channel moved to the right showed those 0s as a flat line at 0 V */
HIDDEN int palign_view(int ch, const int16_t *d, int n, double start, double span, double *move, int *valid);
HIDDEN int palign_view(int ch, const int16_t *d, int n, double start, double span, double *move, int *valid)
{
    double v = 2 * start + span;
    if (v > 4 * AL_SIDE && v < n) n = (int)(v + 0.5);
    *valid = n;
    if (!g_on || g_way != 1 || ch < 0 || ch > 1 || u8(P_BETWEEN) || i32(P_ZOOM) || !d || n < 32 || !(span > 1)) return 0;
    if (!indep(ch) && !indep(!ch)) return 0;
    int64_t dps;
    double pts;
    memcpy(&dps, (const void *)(uintptr_t)P_DELAY, 8);
    memcpy(&pts, (const char *)(uintptr_t)P_RATE + (i32(P_SWEEP) == 1 ? 16 : 8), 8);
    double t = start + span / 2 - (double)dps * 1e-12 * pts;
    if (!(pts > 0) || !(t > 0) || !(t < n)) return 0;
    int64_t ref = (int64_t)(t * AL_ONE);
    st_hit_t h;
    /* (a straight line between the points: they may be every so many samples) */
    if (!crossing(ch, d, n, ref, 0, &h)) { if (indep(ch)) g_vnone++; return 0; }
    if (!indep(ch)) { geo(h.at - ref, 1); return 0; }
    *move = (double)(h.at - ref) / AL_ONE;
    g_vmoved++;
    return 1;
}

/* pmeas.c, for each frame and channel: its points on the screen (points: a second). For the edge
 * trigger's source, which way they go through the level where the trigger is on the screen (its
 * centre less the horizontal position): the mean of n / 100 points before it (4 to 64, an even number:
 * min/max pairs count whole) and of as many after; fewer are too short a time for a slow edge with
 * noise on it (a 1 MHz sine at 200 ns/div moved 4 codes in 4 points, with 15 codes of another
 * signal's steps on it, measured). A capture
 * that triggered on the other slope (half a period off with a sine) counts as down with Rising; a
 * frame of Auto's without a trigger as either (docs/TRIGGER_ENGINE.md#jitter-wrong-triggers-and-traces-that-jump-by-half-a-period) */
HIDDEN void palign_slope(int ch, const int16_t *s, int n, double points);
HIDDEN void palign_slope(int ch, const int16_t *s, int n, double points)
{
    if (!g_on || !s || n < 64 || !(points > 0) || i32(TRIG_BASE + 8) != 0 || ch != (int)u16(TRIG_BASE + 16)) return;
    int64_t dps;
    memcpy(&dps, (const void *)(uintptr_t)P_DELAY, 8);
    double x = n / 2.0 - (double)dps * 1e-12 * points;
    int w = n / 100 < 4 ? 4 : n / 100 > 64 ? 64 : n / 100 & ~1;
    if (!(x > w + 1 && x < n - w - 2)) return;
    int c = (int)(x + 0.5), l = level();
    int64_t a = 0, b = 0;
    for (int k = 1; k <= w; k++) { a += s[c - k]; b += s[c + k]; }
    if (a < (int64_t)w * l && b >= (int64_t)w * l) g_up++, g_ups++;
    else if (a > (int64_t)w * l && b <= (int64_t)w * l) g_down++, g_downs++;
    else g_across++;
}

/* pmeas.c, for the delays between the channels of this frame: how far channel ch was moved,
 * in its points (0: not at all); 0 = the time between the two is not known any more (Average) */
HIDDEN int palign_moved(int ch, double *points);
HIDDEN int palign_moved(int ch, double *points)
{
    *points = 0;
    if (ch < 0 || ch > 3 || (!indep(0) && !indep(1))) return 1;
    if (i32(P_ACQ) == 1) return 0;
    if (u8(P_BETWEEN) && g_step > 0) *points = (double)g_moved_by[ch] / g_step;
    return 1;
}

/* pmeas.c, once a frame after its points are there: the next one's channels count from the first.
 * (Whether a frame's traces were the points drawn for it cannot be told here: while Normal waits
 * or the scope is stopped, phoenix draws the kept capture again into another frame) */
HIDDEN void palign_frame(const char *frame);
HIDDEN void palign_frame(const char *frame)
{
    (void)frame;
    g_seq.k = 0;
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

static void geo_text(char *b, size_t n, const char *name, const void *gp)
{
    const struct { int64_t sum, sq; int max; uint32_t n; } *g = gp;
    if (!g->n) { snprintf(b, n, " %s=none", name); return; }
    int64_t mean = g->sum / (int64_t)g->n, var = g->sq / (int64_t)g->n - mean * mean;
    int rms = 0;
    while ((int64_t)(rms + 1) * (rms + 1) <= var && rms < 400000) rms++;
    snprintf(b, n, " %s=%d,%d,%d", name, (int)mean, rms, g->max);
}

HIDDEN void ptrig_auto(int *need, int *h, int *learn);    /* ptrig.c: the Auto sensitivity's need, its band, what it learned */

/* for ptrig.c: the captures that went through the level up and down so far */
HIDDEN void palign_slopes(unsigned *up, unsigned *down);
HIDDEN void palign_slopes(unsigned *up, unsigned *down) { *up = g_ups; *down = g_downs; }

/* once a second, from ptrig.c's timer. way: ALIGN, 0 hardware, 1 independent */
HIDDEN void palign_set(int stock, int way);
HIDDEN void palign_set(int stock, int way)
{
    static int n;
    if (g_on && stock != g_stock) weights(stock);
    g_stock = stock;
    g_way = way;
    if (!g_on || ++n % 5 || !(g_caps | g_avgs | g_moved | g_off | g_none | g_vmoved | g_vnone | g_geo.n | g_vgeo.n | g_up | g_down | g_across)) return;
    char b[600], gs[48], vs[48], ds[96];
    int need, band, learn;
    ptrig_auto(&need, &band, &learn);
    geo_text(gs, sizeof gs, "geo", &g_geo);
    geo_text(vs, sizeof vs, "vgeo", &g_vgeo);
    {
        int l = 0;
        ds[0] = 0;
        for (int c = 0; c < 2; c++) {
            uint32_t k = g_drawn[c].n;
            double mean = k ? (double)g_drawn[c].sum / k : 0, var = k ? (double)g_drawn[c].sq / k - mean * mean : 0;
            int sd = 0;
            if (var > 1e8) var = 1e8;
            while (var > 0 && (double)(sd + 1) * (sd + 1) <= var) sd++;
            l += snprintf(ds + l, sizeof ds - (size_t)l, "%sch%d:%u,%d,%d,%d,%d", c ? ";" : " drawn=", c + 1, (unsigned)k,
                          (int)mean, sd, k ? g_drawn[c].lo : 0, k ? g_drawn[c].hi : 0);
            if (l >= (int)sizeof ds) break;
        }
    }
    int l = snprintf(b, sizeof b, "way=%s captures=%u placed=%u averaged=%u at=%d,%d,%d,%d align=%s moved=%u off=%u none=%u "
                     "view=%u,%u avg_moved=%u veto=%u trig=%u,%u avg_trig=%u,%u,%d,%d rec=%d,%d,%d,%d valid=%d slope=%u,%u,%u auto=%d,%d,%d%s%s%s\n", stock ? "stock" : "fine",
                     (unsigned)g_caps, (unsigned)g_placed, (unsigned)g_avgs, g_seen[0], g_seen[1], g_seen[2], g_seen[3],
                     way ? "independent" : "hardware", (unsigned)g_moved, (unsigned)g_off, (unsigned)g_none,
                     (unsigned)g_vmoved, (unsigned)g_vnone, (unsigned)g_amoved, (unsigned)g_veto, (unsigned)g_tfound, (unsigned)g_tlost, (unsigned)g_afound, (unsigned)g_alost, (int)(g_atrig / AL_ONE), g_alen, g_rec[0], g_rec[1], g_rec[2], g_rec[3], g_valid,
                     (unsigned)g_up, (unsigned)g_down, (unsigned)g_across, need, band, learn, gs, vs, ds);
    if (l < 0 || l >= (int)sizeof b) l = (int)sizeof b - 1;
    g_caps = g_placed = g_avgs = 0;
    g_moved = g_off = g_none = g_vmoved = g_vnone = g_amoved = 0;
    g_tfound = g_tlost = g_afound = g_alost = 0;
    g_up = g_down = g_across = 0;
    memset(&g_geo, 0, sizeof g_geo);
    memset(&g_vgeo, 0, sizeof g_vgeo);
    memset(g_drawn, 0, sizeof g_drawn);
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
