/* pdeep.c - nograb.so: records for the spectrum analyzer straight from the
 * FPGA's memory (phoenix 20250418 only; docs/SPECTRUM_ARCHITECTURE.md, "Zoom").
 *
 * While the scope runs phoenix reads at most 4000 samples of a capture, and
 * with more than that on the screen a compressed picture of them. A spectrum
 * made of so few samples shows no more when one looks closer. The whole
 * capture, up to four million samples, is in the FPGA until the next one is
 * started. This reads as much of it as the analyzer asks for (spec_shm.h,
 * spec_dreq_t) and leaves there either the samples or, for a narrow span, the
 * band around its middle: mixed down and decimated on the way (ddc.h), so the
 * job gets 16384 pairs at most and no process ever holds the record.
 *
 * Where: phoenix's acquisition thread calls acq_build_display_frame (0x5d03c)
 * once a round, from one place (0x5d750). That call goes through record()
 * here. It is the thread that also starts captures and talks to the FPGA, so
 * nothing changes the memory while it is read; a capture that is complete
 * (R 0x0d bit 1) and was not read yet for the present request is read then,
 * also the one a stopped scope holds. The other threads go on: each transfer
 * takes phoenix's SPI lock for itself. The transfers go the fast way when that
 * gives the same data (pbulk.c): a piece at the start, two on the way and the
 * last one are read both ways.
 *
 * What the capture was made with (depth, rate, channels, V/div) is noted when
 * it is started (pla.c sees W 0x7f go out).
 *
 * The receiver (sdr_job.c) can ask for another sample rate than the ones phoenix
 * has (dreq.div). The FPGA divides 250 MHz by any whole number (W 0x02, 0x03).
 * The number is written just before a capture is started, in front of W 0x7f,
 * where it cannot come too early or too late; when nobody asks for one any
 * more, phoenix's own number goes there in the same way. phoenix does not know
 * of it: its shadow of the registers keeps what it wrote.
 *
 * The functions called and the place of the call are compared first (FNV-1a).
 */
#define _GNU_SOURCE
#include <stdint.h>
#include <pthread.h>
#include <time.h>
#include <sys/ioctl.h>
#include <linux/spi/spidev.h>
#include <sys/syscall.h>
#include <unistd.h>
#include "spec_shm.h"
#include "ddc.h"
#include "pbulk.h"

#define HIDDEN __attribute__((visibility("hidden")))
void phook_report(const char *name, const char *state, const char *detail) HIDDEN;
void phook_report_at(const char *name, const char *state, const char *pre, uint32_t at, const char *post) HIDDEN;
int pla_call_hook(uint32_t site, uint32_t page, void *to) HIDDEN;      /* pla.c */
uint32_t pla_arms(void) HIDDEN;
int64_t pla_armed_us(void) HIDDEN;
int64_t pla_timebase(void) HIDDEN;
void pstop_round(void) HIDDEN;                                         /* pstop.c */
void pkeep_round(void) HIDDEN;                                         /* pkeep.c */
void pzoom_round(void) HIDDEN;           /* pzoom.c */
void pmeas_round(void) HIDDEN;                                         /* pmeas.c */
int64_t ptrig_vdiv(int ch) HIDDEN;                                     /* ptrig.c */
spec_shm_t *pspec_hold(void) HIDDEN;                                   /* pspec.c */
void pspec_drop(void) HIDDEN;

#define SITE      0x5d750u              /* acq_thread_main: bl acq_build_display_frame */
#define SITE_BL   0xebfffe39u
#define BUILD     0x5d03cu              /* void *acq_build_display_frame(void) */
#define VENEER    0xe000u               /* a page under phoenix for the jump, as pla.c's */
#define PICT_SITE 0xb5cf0u              /* acq_read_compressed: bl compress_step */
#define PICT      0xb5b74u              /* int (int ch, void *, void *): 0 = the FPGA still works, 1 = done now, 2 = was done */
#define PICT_STATE 0x9bf714u            /* u8[4]: 0 = to be started, 1 = started, 2 = done */
#define PICT_VENEER 0xd000u
#define BULK      0xbf238u              /* int fpga_bulk_read(0, address, buffer, bytes, kind, 0): data at buffer + 16 */
#define READ16    0xbf3f0u              /* int (int reg, uint16_t *) */
#define READ32    0xbf43cu              /* int (int reg, uint32_t *) */
#define COUNT     0xbfa10u              /* uint64_t (int ch): the counter */
#define GPIO_OUT  0xc0658u              /* int (int pin, int level): pgpio.c's when that is on */
#define PIN_CS    135
#define REGS      0x9bffacu             /* uint16_t[]: each W register as written last */
#define DEPTH     0x9b96f8u             /* int: the record's length, points */
#define RUNNING   0x98d164u             /* u8 */
#define SPECIAL   0x98dd58u             /* int: Auto Set, calibration, tests */
#define GATE_HZ   125e6                 /* W 0x24 counts the FPGA's clock */
#define SMALL     0x14000u              /* bytes of the memory for up to 40K points */
#define DEEP      0x800000u             /* and of the long one */
#define GUARD     16                    /* samples at the end that are left alone */
#define PIECE     PBULK_PIECE           /* bytes a transfer, as phoenix does */
#define SPI_LOCK  0x9c05d8u             /* phoenix's pthread_mutex_t around its transfers */

#define U8(a)  (*(const volatile uint8_t *)(uintptr_t)(a))
#define I32(a) (*(const volatile int32_t *)(uintptr_t)(a))

static int g_on;
static int g_pict;                      /* phoenix's wait for the FPGA's small picture goes through picture() */
HIDDEN int pdeep_pict(void); int pdeep_pict(void) { return g_pict; }
HIDDEN int pdeep_on(void); int pdeep_on(void) { return g_on; }   /* phoenix known: its functions may be called */
/* the captures started last: what with */
static struct arm { uint32_t no; int ok, deep, nch, chans, depth; double fs; int64_t tb, vdiv[2], us; } g_arm[2];
static volatile unsigned g_armed;

static int64_t now_us(void)
{
    struct timespec t;
    if (syscall(SYS_clock_gettime, CLOCK_MONOTONIC, &t)) return 0;
    return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}

static uint32_t g_div, g_div_now;        /* what W 0x02 and 0x03 have: built from the writes; as it was when a capture was started */
static int g_div_known;                  /* bit 0, 1: the halves seen */
static int g_div_bad;                    /* a write failed: nobody knows the rate until the next one went well */

static uint32_t div_phoenix(void)
{
    const volatile uint16_t *r = (const volatile uint16_t *)(uintptr_t)REGS;
    return r[2] | (uint32_t)r[3] << 16;
}

static int wreg(int fd, const struct spi_ioc_transfer *like, uint8_t reg, uint16_t v)
{
    int (*cs)(int, int) = (int (*)(int, int))GPIO_OUT;
    uint8_t b[4] = { 0xa8, reg, (uint8_t)(v >> 8), (uint8_t)v };
    struct spi_ioc_transfer t = *like;
    t.tx_buf = (uintptr_t)b; t.rx_buf = 0; t.len = 4;
    cs(PIN_CS, 0);
    long r = syscall(SYS_ioctl, fd, SPI_IOC_MESSAGE(1), &t);
    cs(PIN_CS, 1);
    return r < 0 ? -1 : 0;
}

/* phoenix's port, a transfer of its own as a pattern, and the word it arms
 * with: seen at its last arm. For the gapless stream (proll.c), which sets its
 * rate while phoenix stays in roll mode and arms no more */
static int g_fd = -1;
static struct spi_ioc_transfer g_like;
static uint16_t g_armw;

/* the receiver's rate (250 MHz / div) into W 0x02, 0x03, then the arm word
 * again: roll mode starts anew at that rate. 0 = done */
HIDDEN int pdeep_rearm(uint32_t div);
int pdeep_rearm(uint32_t div)
{
    if (!g_on || g_fd < 0 || div < 2) return -1;
    pthread_mutex_t *lock = (pthread_mutex_t *)(uintptr_t)SPI_LOCK;
    pthread_mutex_lock(lock);
    int bad = wreg(g_fd, &g_like, 2, (uint16_t)div) || wreg(g_fd, &g_like, 3, (uint16_t)(div >> 16));
    if (!bad) { g_div = div; g_div_known = 3; g_div_bad = 0; } else g_div_bad = 1;
    if (!bad) bad = wreg(g_fd, &g_like, 0x7f, g_armw);
    pthread_mutex_unlock(lock);
    return bad ? -1 : 0;
}

/* for short records at set times (proll.c): n registers from reg on; and a capture started, *t: when. 0 = done */
HIDDEN int pdeep_regs(uint8_t reg, const uint16_t *v, int n);
int pdeep_regs(uint8_t reg, const uint16_t *v, int n)
{
    if (!g_on || g_fd < 0) return -1;
    pthread_mutex_t *lock = (pthread_mutex_t *)(uintptr_t)SPI_LOCK;
    int bad = 0;
    pthread_mutex_lock(lock);
    for (int i = 0; i < n && !bad; i++) bad = wreg(g_fd, &g_like, (uint8_t)(reg + i), v[i]);
    if (reg == 2 && n == 2) { if (!bad) { g_div = v[0] | (uint32_t)v[1] << 16; g_div_known = 3; } g_div_bad = bad; }
    pthread_mutex_unlock(lock);
    return bad ? -1 : 0;
}
HIDDEN int pdeep_arm(int64_t *t);
int pdeep_arm(int64_t *t)
{
    if (!g_on || g_fd < 0) return -1;
    pthread_mutex_t *lock = (pthread_mutex_t *)(uintptr_t)SPI_LOCK;
    pthread_mutex_lock(lock);
    int bad = wreg(g_fd, &g_like, 0x7f, g_armw);
    *t = now_us();
    pthread_mutex_unlock(lock);
    return bad;
}

/* n bytes to the FPGA in one transfer, by the kernel. 0 = sent */
HIDDEN int pdeep_send(const uint8_t *b, unsigned n);
int pdeep_send(const uint8_t *b, unsigned n)
{
    if (!g_on || g_fd < 0) return -1;
    int (*cs)(int, int) = (int (*)(int, int))GPIO_OUT;
    pthread_mutex_t *lock = (pthread_mutex_t *)(uintptr_t)SPI_LOCK;
    struct spi_ioc_transfer t = g_like;
    t.tx_buf = (uintptr_t)b; t.rx_buf = 0; t.len = n;
    pthread_mutex_lock(lock);
    cs(PIN_CS, 1); cs(PIN_CS, 0);
    long r = syscall(SYS_ioctl, g_fd, SPI_IOC_MESSAGE(1), &t);
    cs(PIN_CS, 1);
    pthread_mutex_unlock(lock);
    return r < 0 ? -1 : 0;
}

/* from nograb.c's ioctl, before a transfer (phoenix's SPI lock held, the chip
 * select low) */
HIDDEN void pdeep_before(int fd, const void *xfer);
void pdeep_before(int fd, const void *xfer)
{
    const struct spi_ioc_transfer *x = xfer;
    const uint8_t *tx = (const uint8_t *)(uintptr_t)x->tx_buf;
    if (!g_on || !tx || x->len < 4 || tx[0] != 0xa8) return;
    if (tx[1] == 2 || tx[1] == 3) {
        int h = tx[1] == 3;
        uint32_t v = (uint32_t)tx[2] << 8 | tx[3];
        /* the receiver streams in roll mode, or is about to: its rate stays. phoenix writes its own there a second or so
         * after it went to roll mode, without a new start, and the FPGA takes it at once: at 1 ms/div 12.5 MSa/s, more than
         * can be read */
        spec_shm_t *s = pspec_hold();
        uint32_t d = s && s->full == 2 && s->dreq.roll && s->dreq.div >= 2 && s->dreq.div <= 25000 ? (uint32_t)s->dreq.div : 0;
        pspec_drop();
        if (d) {
            uint8_t *w = (uint8_t *)(uintptr_t)x->tx_buf;
            v = h ? d >> 16 : d & 0xffff;
            w[2] = (uint8_t)(v >> 8); w[3] = (uint8_t)v;
        }
        g_div = h ? (g_div & 0xffff) | v << 16 : (g_div & 0xffff0000u) | v;
        g_div_known |= 1 << h;
        return;
    }
    if (tx[1] != 0x7f) return;
    g_fd = fd; g_like = *x; g_like.tx_buf = g_like.rx_buf = 0; g_armw = (uint16_t)(tx[2] << 8 | tx[3]);
    uint32_t own = div_phoenix(), want = own;
    spec_shm_t *s = pspec_hold();
    if (s && s->full == 2 && own >= 2 && s->dreq.div >= 2 && s->dreq.div <= 25000) want = (uint32_t)s->dreq.div;
    pspec_drop();
    uint32_t has = g_div_known == 3 ? g_div : own;       /* (nothing seen yet: phoenix wrote it before this was there) */
    if (want != has || g_div_bad) {
        int (*cs)(int, int) = (int (*)(int, int))GPIO_OUT;
        cs(PIN_CS, 1);
        if (!wreg(fd, x, 2, (uint16_t)want) && !wreg(fd, x, 3, (uint16_t)(want >> 16))) { g_div = want; g_div_known = 3; g_div_bad = 0; }
        else g_div_bad = 1;
        cs(PIN_CS, 0);
        has = want;
    }
    g_div_now = has;
}

/* from pla.c, just after phoenix started a capture (its SPI lock held) */
HIDDEN void pdeep_armed(uint32_t arms);
void pdeep_armed(uint32_t arms)
{
    if (!g_on) return;
    const volatile uint16_t *r = (const volatile uint16_t *)(uintptr_t)REGS;
    struct arm *a = &g_arm[(g_armed + 1) & 1];
    uint32_t w0 = r[0], div = g_div_now;
    a->no = arms;
    a->deep = w0 >> 8 & 1;
    a->chans = w0 >> 2 & 3;
    a->nch = a->chans == 3 ? 2 : 1;
    a->fs = div ? 250e6 / div : 125e6 * (8 >> (w0 & 3)) / a->nch;
    a->depth = I32(DEPTH);
    a->tb = pla_timebase();
    for (int c = 0; c < 2; c++) a->vdiv[c] = ptrig_vdiv(c);
    a->us = now_us();
    /* not scan or roll: those go round in the small memory without an end */
    a->ok = !g_div_bad && a->chans && !(r[0x2c] >> 1 & 3) && a->depth > 0 && a->depth <= 8000000;
    __sync_synchronize();
    g_armed++;
}

/* n samples of channel c, the newest n of the capture that ended at address
 * end; 0 = done, -1 = nobody wants them any more, or the next capture began
 * meanwhile (a key or a command in another thread of phoenix starts one) */
static uint8_t g_rx[2][PIECE + 16] __attribute__((aligned(4)));
static ddc_t g_ddc;
static int32_t g_lb[PIECE + 8];          /* pairs of one transfer, on their way into 16 bits */

/* n pairs behind the k there are, in 16 bits. The shift starts at none and
 * grows with the largest value seen: those before are halved then */
static int narrow(int16_t *o, int k, const int32_t *b, int n, int *sh)
{
    if (n > SPEC_LONG - k) n = SPEC_LONG - k;
    int s = *sh;
    for (int j = 0; j < 2 * n; j++) {
        int32_t v = b[j] >> s;
        while (v > 23000 || v < -23000) {
            for (int16_t *p = o, *e = o + 2 * k + j; p < e; p++) *p >>= 1;
            s++; v >>= 1;
        }
        o[2 * k + j] = (int16_t)v;
    }
    *sh = s;
    return n;
}

static int channel(spec_shm_t *s, spec_deep_t *d, const struct arm *a, int c, uint32_t end, uint32_t want, int lng)
{
    uint32_t ring = a->deep ? DEEP : SMALL, bps = (uint32_t)a->nch, n = (uint32_t)d->n;
    uint32_t at = (end + ring - (n + GUARD) * bps) % ring & ~7u, i = 0, raw0 = n - (uint32_t)d->nraw, add = a->nch == 2 ? (uint32_t)c : 0;
    int lo = 255, hi = 0, clip = 0, k = 0, st = n > 600000 ? 16 : n > 60000 ? 4 : 1, sh = 0;
    int16_t *lo16 = s->liq[d - s->deep];
    uint32_t look = 0;                   /* the next piece to be read both ways */
    /* two pieces at a time: the next one comes (by DMA) while this one is worked on */
    uint32_t fly = 0, got = 0, w = 0;    /* bytes of the piece on its way, of the one to work on; samples worked on */
    int nb = 0, fb = 0, gb = 0;
    if (d->m > 1) ddc_start(&g_ddc, s->mix, d->step, d->m, d->d2);
    while (w < n) {
        if (s->dreq.seq != want || !s->on || pla_arms() != a->no) { pbulk_finish(); return -1; }
        int64_t t = now_us();
        if (fly) { pbulk_finish(); got = fly; gb = fb; fly = 0; }
        if (i < n) {
            uint32_t m = n - i;
            if (m > PIECE) m = PIECE;
            if (m > (ring - at) / bps) m = (ring - at) / bps;
            if (i >= look || (i + m >= n && n > 60000)) {
                if (pbulk_check(at + add, g_rx[nb], m, a->deep)) return -1;
                look = n > 60000 ? i + n / 3 : n;
            } else pbulk_start(at + add, g_rx[nb], m, a->deep);
            fly = m; fb = nb; nb ^= 1;
            i += m;
            at += m * bps;
            if (at >= ring) at -= ring;
        }
        d->wire_us += (int32_t)(now_us() - t);
        if (!got) continue;
        uint32_t m = got;
        const uint8_t *x = g_rx[gb] + 16;
        for (uint32_t j = 0; j < m; j += (uint32_t)st) {
            int v = x[j];
            if (v < lo) lo = v;
            if (v > hi) hi = v;
            if (v == 0 || v == 255) clip++;
        }
        if (w + m > raw0) {
            int16_t *o = d->raw[c];
            uint32_t j = w < raw0 ? raw0 - w : 0;
            for (o += w + j - raw0; j < m; j++) *o++ = (int16_t)(x[j] - 128);
        }
        int64_t t2 = now_us();
        if (lng) k += narrow(lo16, k, g_lb, ddc_run(&g_ddc, x, (int)m, g_lb, PIECE / 2), &sh);
        else if (d->m > 1) k += ddc_run(&g_ddc, x, (int)m, d->iq[c] + 2 * k, SPEC_IQ - k);
        d->ddc_us += (int32_t)(now_us() - t2);
        w += m;
        got = 0;
        s->deep_at = (int32_t)w;
    }
    d->lo[c] = lo - 128; d->hi[c] = hi - 128; d->clipped[c] = clip * st;
    if (lng) { d->nlq = k; d->lsh = sh; } else d->niq = k;
    return pla_arms() != a->no ? -1 : 0;
}

static void record(spec_shm_t *s)
{
    static uint32_t last_arm, last_req;
    struct arm a = g_arm[g_armed & 1];
    spec_dreq_t q = s->dreq;
    __sync_synchronize();
    if (!q.seq || (q.seq & 1) || s->dreq.seq != q.seq || s->deep_w != s->deep_r || q.roll) return;     /* (roll: proll.c streams) */
    if (!a.ok || a.no != pla_arms() || (a.no == last_arm && q.seq == last_req) || I32(SPECIAL)) return;
    int chans = q.chans & a.chans;
    if (!chans) return;
    uint16_t r = 0;
    ((int (*)(int, uint16_t *))READ16)(0x0d, &r);
    if (!(r & 2)) return;
    int64_t t0 = now_us();
    uint32_t end = 0;
    int n = q.n, skip = 0;
    if (q.per_us > 0) {                  /* a piece of it: is it in this record? */
        double us = a.fs * 1e-6;
        int64_t to = q.win_us - a.us;
        to = to >= 0 ? to % q.per_us : q.per_us - 1 - (-to - 1) % q.per_us;      /* from the record's start to the next one's */
        n = q.len_us > 0 && q.len_us < 1000000 ? (int)(q.len_us * us) & ~7 : 0;
        skip = to < 1000000 ? a.depth - 16 - (int)((double)to * us) - n : -1;
        if (n < 64 || skip < 0) { last_arm = a.no; last_req = q.seq; return; }
    }
    if (a.deep) { ((int (*)(int, uint32_t *))READ32)(0x1c, &end); end &= DEEP - 1; }
    else { uint16_t e = 0; ((int (*)(int, uint16_t *))READ16)(0x0e, &e); end = (uint32_t)e << 3; if (end >= SMALL) end -= SMALL; }
    if (skip) { uint32_t ring = a.deep ? DEEP : SMALL; end = (end + ring - (uint32_t)skip * (uint32_t)a.nch % ring) % ring; }
    spec_deep_t *d = &s->deep[s->deep_w & 1];
    d->seq |= 1;
    __sync_synchronize();
    int band = q.m > 1 && q.m <= DDC_MAXM && q.d2 >= 1 && q.d2 <= (q.lng ? SPEC_LONG_D2 : DDC_MAXD2) && q.fs > 0 && a.fs > q.fs * 0.999 && a.fs < q.fs * 1.001;
    d->m = band ? q.m : 1;
    d->d2 = band ? q.d2 : 1;
    d->step = band ? q.step : 0;
    if (n > a.depth) n = a.depth;
    if (!band && n > SPEC_MAXPTS) n = SPEC_MAXPTS;
    if (n < 64) n = 64;
    n &= ~7;
    d->n = n;
    d->nraw = band && n > 8192 ? 8192 : n;
    d->niq = d->nlq = d->lsh = d->wire_us = d->ddc_us = 0;
    pbulk_begin();
    int lng = band && q.lng, gone = 0;
    for (int c = 0; c < 2; c++) {
        d->lo[c] = d->hi[c] = d->clipped[c] = 0;
        if ((chans >> c & 1) && !gone) gone = channel(s, d, &a, c, end, q.seq, lng);
    }
    s->deep_at = 0;
    d->mhz = pbulk_mhz();
    pbulk_end();
    if (gone) return;                    /* (seq stays odd: nothing in it) */
    uint32_t gate = ((const volatile uint16_t *)(uintptr_t)REGS)[0x24] | (uint32_t)((const volatile uint16_t *)(uintptr_t)REGS)[0x25] << 16;
    for (int c = 0; c < 2; c++) {
        double f = gate && (a.chans >> c & 1) ? (double)((uint64_t (*)(int))COUNT)(c) * (GATE_HZ / gate) : 0;
        d->cnt[c] = f > 0 && f < 1e9 ? (uint32_t)(f + 0.5) : 0;
        d->vdiv[c] = a.vdiv[c];
    }
    d->id = q.seq; d->arms = a.no; d->chans = chans;
    d->depth = a.depth;
    d->running = U8(RUNNING) != 0;
    d->fs = a.fs; d->tb_ps = a.tb; d->armed_us = a.us; d->skip = skip;
    d->t_us = now_us();
    d->read_us = (int32_t)(d->t_us - t0);
    __sync_synchronize();
    d->seq++;
    last_arm = a.no; last_req = q.seq;
    __sync_synchronize();
    s->deep_w++;
}

static void *build(void) __attribute__((used, noinline));
static void *build(void)
{
    pstop_round();                      /* pstop.c: does it run, and in which mode? */
    pkeep_round();                      /* pkeep.c: Roll and Scan go on after a change that the samples do not depend on */
    pzoom_round();                      /* pzoom.c: running again: the stopped record is gone */
    pmeas_round();                      /* pmeas.c: statistics switched on: from the beginning */
    spec_shm_t *s = pspec_hold();
    if (s) {
        s->deep_ok = 2;
        record(s);
    }
    pspec_drop();
    return ((void *(*)(void))BUILD)();
}

/* A record too long for the screen is made small by the FPGA itself: phoenix starts that and waits for R 0x0d bit 5, for 8M
 * points 65 ms - and for ever when it never comes: it does not start it again, takes no more records and no more commands.
 * The generator's table (A9) going to the FPGA in between ends it so, and pgen.c sends a quarter of one every 27 ms.
 *
 * While the receiver has the screen nobody sees that picture, so it is left out: that is also 65 ms more for the records.
 * And whatever else ended one: after five seconds it is started again. Not sooner: on a stopped scope 8M points take a second and more,
 * and one that is started again and again never ends; as long as it goes on, what is read of the record is not the record */
HIDDEN int pgen_busy(void);                                            /* pgen.c */
static int picture(int ch, void *a, void *b) __attribute__((used, noinline));
static int picture(int ch, void *a, void *b)
{
    static int64_t since[4];
    volatile uint8_t *st = (volatile uint8_t *)(uintptr_t)PICT_STATE + (ch & 3);
    spec_shm_t *s = pspec_hold();
    int out = (s && s->full == 2) || pgen_busy();
    pspec_drop();
    if (out && *st < 2) { *st = 2; return 1; }
    if (!*st) since[ch & 3] = now_us();
    int r = ((int (*)(int, void *, void *))PICT)(ch, a, b);
    if (!r && *st == 1 && now_us() - since[ch & 3] > 5000000) *st = 0;
    return r;
}

static uint32_t fnv1a(uint32_t at, uint32_t n)
{
    const volatile uint8_t *p = (const volatile uint8_t *)(uintptr_t)at;
    uint32_t h = 0x811c9dc5u;
    for (uint32_t i = 0; i < n; i++) h = (h ^ p[i]) * 0x01000193u;
    return h;
}

/* from phook.c's background hook, once (phoenix 20250418, not in safe mode) */
HIDDEN void pdeep_start(void);
void pdeep_start(void)
{
    static int started;
    if (started) return;
    started = 1;
    static const struct { uint32_t at, n, fnv; } FN[] = {
        { 0x5d738u, 56, 0x20a3ef76 }, { BULK, 156, 0xbb305d99 }, { READ16, 76, 0x29bba7bf }, { READ32, 104, 0x61088396 }, { COUNT, 156, 0x5b70f84b },
    };
    for (unsigned i = 0; i < sizeof FN / sizeof FN[0]; i++)
        if (fnv1a(FN[i].at, FN[i].n) != FN[i].fnv) {
            phook_report_at("deep", "stock", "the code at ", FN[i].at, " differs: the spectrum takes phoenix's samples");
            return;
        }
    if (pla_call_hook(SITE, VENEER, (void *)build)) {
        phook_report("deep", "stock", "no page for the jump: the spectrum takes phoenix's samples");
        return;
    }
    g_on = 1;
    phook_report("deep", "on", "whole records from the FPGA for the spectrum");
    if (fnv1a(PICT, 212) != 0x19e12266 || fnv1a(PICT_SITE - 16, 44) != 0x26c44359 || pla_call_hook(PICT_SITE, PICT_VENEER, (void *)picture))
        phook_report("picture", "stock", "the FPGA's small picture of a long record: phoenix waits for it as ever");
    else { g_pict = 1; phook_report("picture", "on", "the FPGA's small picture of a long record: not made while the receiver has the screen, started again when it does not end"); }
}
