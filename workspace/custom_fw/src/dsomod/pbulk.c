/* pbulk.c - nograb.so: the FPGA's memory read at the pace of its wire (for
 * pdeep.c, the long records; docs/SPECTRUM_ARCHITECTURE.md, "Faster records").
 *
 * The wire runs at 50 MHz, 0.16 us a byte. Through the kernel a byte takes
 * about 1 us on a real scope: its driver (spi-sun6i.c) takes each byte out of
 * the 64 byte FIFO by itself and stops for an interrupt every 48. Here the
 * same transfer is done by hand: bursts of 64 bytes, taken out of the FIFO
 * four at a time, without interrupts. A burst never holds more than the FIFO
 * does, so nothing can run over, whoever else gets the processor meanwhile.
 *
 * The bytes on the wire are the same as with phoenix's function: the chip
 * select, A1/A2 with the address, the data from byte 16 on. phoenix's SPI
 * lock is held for each piece, so nobody else uses the port in between. The
 * controller's clock stays on through sysfs (power/control) while a record is
 * read; the kernel keeps the clock registers for itself, they have bits of
 * other devices in them.
 *
 * Faster still: the wire at 100 MHz, the controller's next step, and the
 * bytes taken out of its FIFO by the DMA controller, which the scope's kernel
 * does not use. The processor is free meanwhile: pbulk_start() starts a
 * piece, pbulk_finish() waits for it, and in between the caller works on the
 * piece before. At 100 MHz the controller takes each bit half a cycle later
 * (TCR bit 11), and the first byte of a read is wrong: the read begins 8
 * bytes early, and those are dropped (one of them comes with the command, so
 * that the piece begins at a whole word). The DMA writes into one page of
 * memory, locked and never shared with a child process; its place is looked
 * up before every record, and mlocked pages are kept out of the kernel's
 * compaction (/proc/sys/vm/compact_unevictable_allowed = 0), so that it
 * cannot move. Measured on a real DSO2D15: 0 wrong bytes in 16 MB, 0.5 ms
 * for 4000 bytes instead of 1.3.
 *
 * Without a pause: between two pieces the wire waits 30 us for the command and
 * whatever else there is to do. pbulk_lstart() reads a third, a quarter or a
 * fifth of the small memory in one go, 12 MB a second with everything
 * (measured there too: 16352 bytes in 1.31 ms), into pages that lie in a row;
 * such pages are looked for among a few hundred that the kernel gives. That is
 * for the receiver's fast stream (proll.c), which takes the bytes out of those
 * pages itself.
 *
 * phoenix's own block reads (the screen, zoom, saving, SCPI) go by DMA too,
 * at the kernel's clock: pbulk_ioctl() takes them where nograb.c hooks ioctl().
 * The first 8 and then every 64th are also read by the kernel and compared.
 *
 * The registers, two dozen for every capture and hundreds while phoenix waits
 * for one, take the same short way: pbulk_short() moves the 4 to 8 bytes by
 * hand and pbulk_pin() the chip select with one write to its port. Through the
 * kernel each of them costs three system calls, a second thread that does the
 * transfer and an interrupt. A read of a register keeps the pause between
 * address and answer (pgpio.c, pgpio_split()). Bits 6 and 11 of the status, R
 * 0x0d, are always 1, and that is the register phoenix asks for most: each
 * answer is checked by them, and with a wrong one the kernel's way comes back.
 *
 * Nothing is taken on trust: pbulk_check() reads a piece both ways and
 * compares it. When they differ the next slower way is taken (the processor
 * at 50, 33, then 25 MHz), and when that does not help phoenix's own way
 * stays for good. A way is only blamed when the kernel's own way read the same
 * twice around it: in a ring that is being written all of them differ, which
 * says nothing about any (pbulk_unsure()). The file /tmp/dsomod-fpga-stock keeps this off (to measure
 * one against the other), /tmp/dsomod-fpga-nodma the DMA,
 * /tmp/dsomod-fpga-noregs the registers.
 */
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <stdint.h>
#include <string.h>
#include <sys/mman.h>
#include <linux/spi/spidev.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#include "../../kernel/ring/dsomod_ring.h"
#include "pbulk.h"

#define HIDDEN __attribute__((visibility("hidden")))
void phook_report(const char *name, const char *state, const char *detail) HIDDEN;
int proll_on(void) HIDDEN;                                             /* proll.c: 2 = a fast stream runs */
int pdeep_on(void) HIDDEN;                                             /* pdeep.c: phoenix checked */

#define BULK      0xbf238u              /* phoenix: int (0, address, buffer, bytes, kind, 0): data at buffer + 16 */
#define GPIO_OUT  0xc0658u              /* phoenix: int (int pin, int level); pgpio.c's when that is on */
#define SPI_LOCK  0x9c05d8u             /* phoenix: pthread_mutex_t */
#define PIN_CS    135
#define SPI1      0x01c06000u
#define POWER     "/sys/devices/platform/soc/1c06000.spi/power/control"
#define STOCK     "/tmp/dsomod-fpga-stock"
#define NODMA     "/tmp/dsomod-fpga-nodma"
#define NOREGS    "/tmp/dsomod-fpga-noregs"
#define COMPACT   "/proc/sys/vm/compact_unevictable_allowed"
#define DMA       0x01c02000u
#define CCU       0x01c20000u           /* (and the pins, at + 0x800) */
#define PE_CFG0   (0x890u / 4)          /* what the pins PE0..7 are, 4 bits each: 1 output */
#define PE_DAT    (0x8a0u / 4)

/* the controller's registers, words from its base (spi-sun6i.c) */
enum { GCR = 0x04 / 4, TCR = 0x08 / 4, IER = 0x10 / 4, ISR = 0x14 / 4, FCR = 0x18 / 4, FSR = 0x1c / 4,
       CCR = 0x24 / 4, MBC = 0x30 / 4, MTC = 0x34 / 4, BCC = 0x38 / 4, TXD = 0x200 / 4, RXD = 0x300 / 4 };
#define TCR_SS    (3u << 4 | 1u << 7)   /* which select line of its own, and that line's level: 0, low */
#define TCR_DHB   (1u << 8)             /* answers to what is sent are not kept */
#define TCR_XCH   (1u << 31)
#define TCR_SDC   (1u << 11)            /* bits taken half a cycle later */
#define FCR_RESET (1u << 31 | 1u << 15)
#define CCR_DRS   (1u << 12)            /* the divider is the low byte: clock / (2 (n + 1)) */
#define FIFO      64
#define HEAD      16
#define LEAD      8                     /* bytes read before the piece at 100 MHz */
#define SKIP      LEAD                  /* and where the piece begins in what came: one of the 8 is taken with the command, and the
                                         * bytes at 100 MHz are one late */

static volatile uint32_t *g_r;
static int g_off, g_slow, g_ready;      /* not usable; the way (WAYS); this record's port is open */
static uint32_t g_ccr;
static uint8_t g_rx[PBULK_PIECE] __attribute__((aligned(4)));
/* the ways, fastest first: by DMA at twice the kernel's clock, then by the
 * processor at its clock and slower: 100, 50, 33, 25 MHz when the kernel takes 50 */
static const struct { int dma, add; const char *say; } WAYS[] = {
    { 1, -1, "long records at 100 MHz by DMA, without the kernel's stops" },
    { 0, 0, "long records at 50 MHz, without the kernel's stops" },
    { 0, 1, "long records at 33 MHz, without the kernel's stops" },
    { 0, 2, "long records at 25 MHz, without the kernel's stops" },
};
#define NWAYS ((int)(sizeof WAYS / sizeof WAYS[0]))

/* the DMA: two pages, by their place in memory and seen without the cache */
static volatile uint32_t *g_dma, *g_ccu;
static int g_dma_ok;                    /* 1 usable, -1 not */
static int g_hold;                      /* the DMA kept off by NODMA for now */
static uint8_t *g_pg;
static uint32_t g_phys[2];
static volatile uint8_t *g_pv[2];
static int g_io;                        /* phoenix's block reads by DMA: 1 on, -1 off for good */
static int g_reg;                       /* its registers by hand: 1 on, 2 being tried, -1 off for good */
static int g_raw;                       /* set: this read goes to the kernel (to compare) */
static unsigned g_io_n;
static struct { int on, slot; uint8_t *to; unsigned n; uint32_t at; int deep; uint32_t was, ccr, fcr; } g_fly;

static int put(const char *path, const char *s)
{
    int fd = syscall(SYS_open, path, O_WRONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    int n = (int)strlen(s), r = syscall(SYS_write, fd, s, n);
    syscall(SYS_close, fd);
    return r == n ? 0 : -1;
}

/* the port's clock may stop between two transfers again */
static void power_down(void) { if (g_io <= 0 && g_reg <= 0) put(POWER, "auto"); }

static void *map(uint32_t at)
{
    int fd = syscall(SYS_open, "/dev/mem", O_RDWR | O_SYNC | O_CLOEXEC);
    if (fd < 0) return 0;
    long m = syscall(SYS_mmap2, 0, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, fd, at >> 12);
    syscall(SYS_close, fd);
    return m < 0 && m > -4096 ? 0 : (void *)m;
}

static int64_t now_us(void)
{
    struct timespec t;
    if (syscall(SYS_clock_gettime, CLOCK_MONOTONIC, &t)) return 0;
    return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}

/* where the page at p is in memory, 0: not known */
static uint32_t phys_of(const void *p)
{
    int fd = syscall(SYS_open, "/proc/self/pagemap", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    uint64_t e = 0;
    long r = syscall(SYS_pread64, fd, &e, 8, 0, (long)(((uintptr_t)p >> 12) * 8), 0L);
    syscall(SYS_close, fd);
    if (r != 8 || !(e >> 63) || (e >> 62 & 1)) return 0;
    uint64_t a = (e & ((1ull << 55) - 1)) << 12;
    return a >= 0x80000000u && a < 0x84000000u ? (uint32_t)a : 0;   /* the 64 MB of RAM */
}

static uint8_t pattern(int slot, int i) { return (uint8_t)(i * 7 + (i >> 8) * 31 + slot * 101 + 5); }

/* once: the pages, and the DMA controller's clock. 0 = usable */
static int dma_setup(void)
{
    if (g_dma_ok) return g_dma_ok > 0 ? 0 : -1;
    g_dma_ok = -1;
    if (put(COMPACT, "0")) return -1;
    long m = syscall(SYS_mmap2, 0, 8192, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (m < 0 && m > -4096) return -1;
    g_pg = (uint8_t *)m;
    if (syscall(SYS_madvise, g_pg, 8192, MADV_DONTFORK) || syscall(SYS_mlock, g_pg, 8192)) return -1;
    for (int k = 0; k < 2; k++) for (int i = 0; i < 4096; i++) g_pg[k * 4096 + i] = pattern(k, i);
    syscall(0xf0002, g_pg, g_pg + 8192, 0);              /* cacheflush: the pattern into memory */
    for (int k = 0; k < 2; k++) {
        g_phys[k] = phys_of(g_pg + k * 4096);
        if (!g_phys[k] || !(g_pv[k] = map(g_phys[k]))) return -1;
        for (int i = 0; i < 4096; i++) if (g_pv[k][i] != pattern(k, i)) return -1;
    }
    if (!(g_dma = map(DMA)) || !(g_ccu = map(CCU))) return -1;
    g_ccu[0x2c0 / 4] |= 1u << 6;                          /* the DMA out of reset, its clock on */
    g_ccu[0x060 / 4] |= 1u << 6;
    g_dma[0x100 / 4] = 0;
    g_dma_ok = 1;
    return 0;
}

static void off(const char *why)
{
    g_off = 1;
    phook_report("fpga-read", "stock", why);
}

/* len bytes, 64 at most, the first tx of them from out, the rest nothing;
 * the answer goes to in (NULL: nowhere). -1 = the port does not move */
static int burst(uint32_t tcr, const uint8_t *out, unsigned tx, uint8_t *in, unsigned len)
{
    volatile uint32_t *r = g_r;
    r[MBC] = len; r[MTC] = tx; r[BCC] = tx;
    for (unsigned i = 0; i < tx; i++) *(volatile uint8_t *)&r[TXD] = out[i];
    r[TCR] = tcr | TCR_XCH;
    unsigned got = 0, idle = 0;
    while (got < len) {
        unsigned f = r[FSR] & 0x7f;
        if (f < 4 && f < len - got) {
            if (++idle > 200000) return -1;             /* tens of ms; a burst takes 0.01 */
            continue;
        }
        idle = 0;
        for (; f >= 4 && len - got >= 4; f -= 4, got += 4) {
            uint32_t v = r[RXD];
            if (in) *(uint32_t *)(void *)(in + got) = v;
        }
        for (; f && len - got < 4 && got < len; f--, got++) {
            uint8_t v = *(volatile uint8_t *)&r[RXD];
            if (in) in[got] = v;
        }
    }
    for (idle = 0; r[TCR] & TCR_XCH; idle++) if (idle > 200000) return -1;
    return 0;
}

static uint32_t clock_of(int way) { return g_ccr + (uint32_t)WAYS[way].add; }

/* phoenix's SPI lock. The reader of a stream has real-time priority, but who has the lock may have lost the processor in
 * the middle of its few words to the FPGA to a program that computes, for some ms: longer than the FPGA's small memory
 * lasts. So it is lent the priority until it gives the lock back */
HIDDEN int64_t pbulk_waited;            /* for the lock, the longest wait since it was set to 0 (us) */
static void port_take(void)
{
    pthread_mutex_t *lock = (pthread_mutex_t *)(uintptr_t)SPI_LOCK;
    if (!*(volatile int *)(uintptr_t)SPI_LOCK) { pthread_mutex_lock(lock); return; }      /* (glibc's 0: free) */
    int me = proll_on() > 1, who = me ? *(volatile int *)(uintptr_t)(SPI_LOCK + 8) : 0;      /* (glibc: the owner's thread number) */
    int64_t t = me ? now_us() : 0;
    struct sched_param p = { .sched_priority = 9 }, q = { .sched_priority = 0 };
    if (who > 0 && syscall(SYS_sched_getscheduler, who) == SCHED_OTHER) syscall(SYS_sched_setscheduler, who, SCHED_FIFO, &p); else who = 0;
    pthread_mutex_lock(lock);
    if (who) syscall(SYS_sched_setscheduler, who, SCHED_OTHER, &q);
    if (me && (t = now_us() - t) > pbulk_waited) pbulk_waited = t;
}

/* before phoenix's own functions are used in such a stream */
HIDDEN void pbulk_clear(void)
{
    port_take();
    pthread_mutex_unlock((pthread_mutex_t *)(uintptr_t)SPI_LOCK);
}

/* n bytes from at on into to (aligned to 4), as BULK does it; kind 0 or 1;
 * by the processor, the clock of the way given (one that is not by DMA) */
static int fast_at(uint32_t at, uint8_t *to, unsigned n, int deep, int way)
{
    uint8_t head[HEAD] = { deep ? 0xa2 : 0xa1, (uint8_t)(at >> 16), (uint8_t)(at >> 8), (uint8_t)at };
    pthread_mutex_t *lock = (pthread_mutex_t *)(uintptr_t)SPI_LOCK;
    int (*cs)(int, int) = (int (*)(int, int))GPIO_OUT;
    volatile uint32_t *r = g_r;
    port_take();
    uint32_t was = r[TCR] & ~TCR_XCH, tcr = was & ~(TCR_SS | TCR_DHB), ccr = r[CCR];
    r[IER] = 0;
    r[ISR] = ~0u;
    r[FCR] = r[FCR] | FCR_RESET;
    r[CCR] = clock_of(way);
    cs(PIN_CS, 0);
    r[TCR] = tcr;
    int bad = burst(tcr, head, HEAD, NULL, HEAD);
    for (unsigned i = 0; i < n && !bad; i += FIFO) bad = burst(tcr, NULL, 0, to + i, n - i < FIFO ? n - i : FIFO);
    r[TCR] = was;
    cs(PIN_CS, 1);
    if (bad) r[FCR] = r[FCR] | FCR_RESET;
    r[ISR] = ~0u;
    r[CCR] = ccr;
    pthread_mutex_unlock(lock);
    return bad;
}

/* a register of the FPGA, 4 bytes, without the kernel: it is there a few us after the call, and not some hundred now and then.
 * At the kernel's clock. After a pbulk_check(). Sent at due (CLOCK_MONOTONIC, soon), and with the lock held before; *t: when it was. 0 = done */
HIDDEN int pbulk_write(const uint8_t b[4], int64_t due, int64_t *t, int64_t *sure)
{
    if (!g_ready || !g_ccr) return -1;
    int (*cs)(int, int) = (int (*)(int, int))GPIO_OUT;
    volatile uint32_t *r = g_r;
    port_take();
    uint32_t was = r[TCR] & ~TCR_XCH, tcr = was & ~(TCR_SS | TCR_DHB), ccr = r[CCR];
    r[IER] = 0;
    r[ISR] = ~0u;
    r[FCR] = r[FCR] | FCR_RESET;
    r[CCR] = g_ccr;
    cs(PIN_CS, 0);
    r[TCR] = tcr;
    int64_t was_us;
    while ((was_us = now_us()) < due) ;
    int bad = burst(tcr, b, 4, NULL, 4);
    *t = now_us();
    *sure = *t - was_us;
    r[TCR] = was;
    cs(PIN_CS, 1);
    if (bad) r[FCR] = r[FCR] | FCR_RESET;
    r[ISR] = ~0u;
    r[CCR] = ccr;
    pthread_mutex_unlock((pthread_mutex_t *)(uintptr_t)SPI_LOCK);
    return bad;
}

/* a piece by DMA: started here with phoenix's SPI lock taken, finished by
 * dma_end(), which gives the lock back. -1 = not started (nothing held) */
static int dma_begin(uint32_t at, uint8_t *to, unsigned n, int deep, int slot, uint32_t phys, unsigned room)
{
    uint32_t ring = deep ? 0x800000u : 0x14000u;
    /* (a long piece begins where it is wanted, and its first bytes are read once more: pbulk_lstart()) */
    unsigned lead = to ? LEAD : 0, len = (n + lead + 15) & ~15u;
    if (at < lead || at >= ring || len > room) return -1;
    uint8_t head[HEAD] = { deep ? 0xa2 : 0xa1, (uint8_t)((at - lead) >> 16), (uint8_t)((at - lead) >> 8), (uint8_t)(at - lead) };
    int (*cs)(int, int) = (int (*)(int, int))GPIO_OUT;
    volatile uint32_t *r = g_r, *d = g_dma + 0x100 / 4;
    port_take();
    uint32_t was = r[TCR] & ~TCR_XCH, tcr = was & ~(TCR_SS | TCR_DHB), ccr = r[CCR], fcr = r[FCR] & ~FCR_RESET;
    r[IER] = 0;
    r[ISR] = ~0u;
    r[FCR] = fcr | FCR_RESET;
    r[CCR] = g_ccr;                                       /* the command at the kernel's clock */
    cs(PIN_CS, 0);
    r[TCR] = tcr;
    int bad = burst(tcr, head, HEAD, NULL, HEAD + 1);
    if (!bad) {
        r[CCR] = clock_of(0);
        tcr |= TCR_SDC;
        r[TCR] = tcr;
        r[FCR] = (fcr & ~0x1ffu) | 1u << 8 | 16;          /* a request to the DMA for each 16 bytes */
        g_dma[1] = 3;                                     /* channel 0's old flags away */
        d[1] = SPI1 + 0x300; d[2] = phys; d[3] = len;
        /* load; from SPI1's FIFO (5), one address, bursts of 4, 32 bits; to memory (0x11), counting up, bursts of 4, 32 bits */
        d[0] = 1u << 31 | 5u | 1u << 5 | 1u << 7 | 2u << 8 | 0x11u << 16 | 1u << 23 | 2u << 24;
        r[MBC] = len; r[MTC] = 0; r[BCC] = 0;
        r[TCR] = tcr | TCR_XCH;
    }
    g_fly.on = 1; g_fly.slot = slot; g_fly.to = to; g_fly.n = n; g_fly.at = at; g_fly.deep = deep;
    g_fly.was = was; g_fly.ccr = ccr; g_fly.fcr = fcr;
    return bad ? 1 : 0;                                   /* 1: started badly, dma_end() tidies up */
}

/* 0 = the piece is at to; -1 = the port or the DMA did not finish */
static int dma_end(int bad)
{
    volatile uint32_t *r = g_r, *d = g_dma + 0x100 / 4;
    int (*cs)(int, int) = (int (*)(int, int))GPIO_OUT;
    if (!bad) {
        int64_t t0 = now_us();
        int late = 0;                                     /* (another program may have had the processor all the while, and the transfer is long done: looked at once more) */
        for (unsigned i = 0; (d[0] >> 31) || (r[TCR] & TCR_XCH); i++)
            if ((i & 63) == 63 && now_us() - t0 > 30000) { if (late++) { bad = -1; break; } t0 = now_us(); }     /* 4000 bytes take 0.35 ms */
    }
    d[0] = 0;
    if (bad) {
        /* the transfer is still going: its bytes are taken by hand, or the port starts afresh */
        int64_t t0 = now_us();
        while ((r[TCR] & TCR_XCH) && now_us() - t0 < 50000)
            for (unsigned f = r[FSR] & 0x7f; f; f--) (void)*(volatile uint8_t *)&r[RXD];
        if (r[TCR] & TCR_XCH) {
            uint32_t gcr = r[GCR];
            r[GCR] = gcr | 1u << 31;
            for (int i = 0; (r[GCR] & 1u << 31) && i < 100000; i++) ;
            r[GCR] = gcr;
        }
    }
    r[TCR] = g_fly.was;
    cs(PIN_CS, 1);
    r[FCR] = g_fly.fcr | FCR_RESET;
    r[ISR] = ~0u;
    r[CCR] = g_fly.ccr;
    /* out of the page before the lock goes: phoenix's own reads use page 0 (io_dma) */
    if (!bad && g_fly.to) memcpy(g_fly.to, (const uint8_t *)g_pv[g_fly.slot] + SKIP, g_fly.n);
    pthread_mutex_unlock((pthread_mutex_t *)(uintptr_t)SPI_LOCK);
    g_fly.on = 0;
    return bad ? -1 : 0;
}

/* n bytes from at into to by the current way; -1 = the port did not answer */
static int fast(uint32_t at, uint8_t *to, unsigned n, int deep)
{
    if (WAYS[g_slow].dma) {
        int b = dma_begin(at, to, n, deep, 0, g_phys[0], 4096);
        if (b >= 0) return dma_end(b);
        return fast_at(at, to, n, deep, 1);               /* too near the start of the memory: the kernel's clock */
    }
    return fast_at(at, to, n, deep, g_slow);
}

/* phoenix's way; the data is at buf + 16 */
static void stock(uint32_t at, uint8_t *buf, unsigned n, int deep)
{
    g_raw = 1;
    ((int (*)(int, uint32_t, void *, int, int, int))BULK)(0, at, buf, (int)n, deep, 0);
    g_raw = 0;
}

void pbulk_finish(void) HIDDEN;

/* before a record */
HIDDEN void pbulk_begin(void)
{
    g_ready = 0;
    if (g_off || !syscall(SYS_access, STOCK, 0)) return;
    if (!g_r) {
        int fd = syscall(SYS_open, "/dev/mem", O_RDWR | O_SYNC | O_CLOEXEC);
        if (fd < 0) { off("no /dev/mem: the kernel's way"); return; }
        long m = syscall(SYS_mmap2, 0, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, fd, SPI1 >> 12);
        syscall(SYS_close, fd);
        if (m < 0 && m > -4096) { off("the port cannot be mapped: the kernel's way"); return; }
        g_r = (volatile uint32_t *)m;
    }
    if (put(POWER, "on")) { off("the port's clock cannot be kept on: the kernel's way"); return; }
    if (!syscall(SYS_access, NODMA, 0)) { if (g_slow == 0) { g_slow = 1; g_hold = 1; } }
    else if (g_hold) { g_hold = 0; if (g_slow == 1 && g_dma_ok >= 0) g_slow = 0; }
    if (WAYS[g_slow].dma) {
        if (dma_setup()) g_slow = 1;
        else if (phys_of(g_pg) != g_phys[0] || phys_of(g_pg + 4096) != g_phys[1]) {
            g_dma_ok = -1; g_slow = 1;                    /* the pages moved: never again */
            phook_report("fpga-dma", "off", "the pages of the DMA moved");
        }
    }
    g_ready = 1;                                        /* the first piece is compared: the kernel's clock is read then */
    g_ccr = 0;
}

/* after it */
HIDDEN void pbulk_end(void)
{
    pbulk_finish();
    if (g_ready) power_down();
    g_ready = 0;
}

/* one piece, PBULK_PIECE bytes at most; the data comes to buf + 16 */
HIDDEN void pbulk_read(uint32_t at, uint8_t *buf, unsigned n, int deep)
{
    if (g_ready && g_ccr && n <= PBULK_PIECE) {
        if (!fast(at, buf + HEAD, n, deep)) return;
        if (WAYS[g_slow].dma) { g_slow = 1; phook_report("fpga-dma", "off", "the DMA did not finish: the processor reads"); stock(at, buf, n, deep); return; }
        off("the port did not answer: the kernel's way");
        power_down();
        g_ready = 0;
    }
    stock(at, buf, n, deep);
}

static uint32_t mark(const uint8_t *b, unsigned n)
{
    uint32_t h = 2166136261u;
    for (unsigned i = 0; i < n; i++) h = (h ^ b[i]) * 16777619u;
    return h;
}

/* one piece both ways, phoenix's data comes to buf + 16. -1 = what was read
 * since the last check is not to be trusted: the record has to be read again */
HIDDEN int pbulk_check(uint32_t at, uint8_t *buf, unsigned n, int deep)
{
    stock(at, buf, n, deep);
    if (!g_ready || n > PBULK_PIECE) return 0;
    static int moved;                                   /* so many times in a row the memory changed meanwhile */
    int first = !g_ccr;
    if (first) {
        /* what the kernel has just set */
        uint32_t c = g_r[CCR];
        if ((g_r[GCR] & 3) != 3 || !(c & CCR_DRS) || (c & 0xff) > 15) { off("the port is set in an unknown way: the kernel's way"); goto shut; }
        g_ccr = c;
        if (WAYS[g_slow].dma && (c & 0xff) != 1) g_slow = 1;   /* 100 MHz only where the kernel takes 50 */
    }
    for (; g_slow < NWAYS; g_slow++) {
        for (int i = 0; i < 2; i++) {
            if (fast(at, g_rx, n, deep)) {
                if (WAYS[g_slow].dma) { phook_report("fpga-dma", "off", "the DMA did not finish: the processor reads"); break; }
                off("the port did not answer: the kernel's way"); goto shut;
            }
            if (!memcmp(g_rx, buf + HEAD, n)) {
                static int said;
                if (said != g_slow + 1) phook_report("fpga-read", "on", WAYS[g_slow].say);
                said = g_slow + 1;
                if (!first) moved = 0;
                return 0;
            }
            uint32_t was = mark(buf + HEAD, n);         /* once more: which of them was it? */
            stock(at, buf, n, deep);
            if (mark(buf + HEAD, n) != was) {           /* neither: it is being written there */
                if (first) { g_ccr = 0; return 0; }     /* the next piece is compared again (pbulk_unsure()), and read as phoenix does until then */
                power_down();
                g_ready = 0;
                return ++moved > 3 ? 0 : -1;            /* (a record that changes again and again: that is how it is) */
            }
        }
        if (!first) { if (++g_slow >= NWAYS) off("other data than the kernel's: the kernel's way"); goto shut; }
    }
    off("other data than the kernel's: the kernel's way");
shut:
    power_down();
    g_ready = 0;
    return first ? 0 : -1;
}

/* 1: the first comparison said nothing, as something was written there meanwhile: pbulk_check() has to be called again,
 * for another place */
HIDDEN int pbulk_unsure(void) { return g_ready && !g_ccr; }

/* MHz of the wire for this record, 0: phoenix's way */
HIDDEN int pbulk_mhz(void)
{
    return g_ready && g_ccr ? (int)(100u / ((clock_of(g_slow) & 0xff) + 1)) : 0;
}

/* a piece without waiting for it: by DMA it goes on while the caller works,
 * the other ways read it here. pbulk_finish() must come before anything else
 * of this file. The data comes to buf + 16 */
HIDDEN void pbulk_start(uint32_t at, uint8_t *buf, unsigned n, int deep)
{
    static int slot;
    if (g_ready && g_ccr && n <= PBULK_PIECE && WAYS[g_slow].dma) {
        slot ^= 1;
        int b = dma_begin(at, buf + HEAD, n, deep, slot, g_phys[slot], 4096);
        if (b == 0) return;
        if (b > 0 && !dma_end(b)) return;
    }
    if (!g_fly.on) pbulk_read(at, buf, n, deep);
}

/* waits for the piece of pbulk_start() */
HIDDEN void pbulk_finish(void)
{
    if (!g_fly.on) return;
    uint32_t at = g_fly.at; uint8_t *to = g_fly.to; unsigned n = g_fly.n; int deep = g_fly.deep;
    if (!dma_end(0)) return;
    g_slow = 1;
    phook_report("fpga-dma", "off", "the DMA did not finish: the processor reads");
    if (to) stock(at, to - HEAD, n, deep);
}

/* --------------------------------------------- long pieces of the small memory */
#define LLOOK  512                      /* pages to look among */
#define LMAX   7                        /* in a row, at most */
static struct { int ok, tries, bad, known, pages; unsigned n; uint32_t phys[2]; volatile uint8_t *pv[2]; uint32_t first[2]; } g_l;

/* two times so many pages in a row, by their places in memory (their order in
 * ours does not matter: they are only seen through /dev/mem). 0 = there */
static int long_pages(int run)
{
    static uint32_t at[LLOOK];
    static int8_t use[LLOOK];
    long m = syscall(SYS_mmap2, 0, LLOOK * 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (m < 0 && m > -4096) return -1;
    uint8_t *p = (uint8_t *)m;
    int got = 0, own[2][LMAX];
    syscall(SYS_madvise, p, LLOOK * 4096, MADV_DONTFORK);
    for (int i = 0; i < LLOOK; i++) { p[i * 4096] = 1; use[i] = 0; at[i] = phys_of(p + i * 4096); }
    for (int i = 0; i < LLOOK && got < 2; i++) {
        int k = 0;
        for (; at[i] && k < run; k++) {
            int j = 0;
            while (j < LLOOK && (use[j] || at[j] != at[i] + 4096u * (unsigned)k)) j++;
            if (j == LLOOK) break;
            own[got][k] = j;
        }
        if (k < run) continue;
        for (k = 0; k < run; k++) use[own[got][k]] = 1;
        got++;
    }
    int bad = got < 2;
    for (int g = 0; g < 2 && !bad; g++) {
        for (int k = 0; k < run; k++) {
            uint8_t *q = p + own[g][k] * 4096;
            if (syscall(SYS_mlock, q, 4096)) bad = 1;
            for (int i = 0; i < 4096; i++) q[i] = pattern(2 + g * LMAX + k, i);
            syscall(0xf0002, q, q + 4096, 0);
        }
        g_l.phys[g] = at[own[g][0]];
        int fd = syscall(SYS_open, "/dev/mem", O_RDWR | O_SYNC | O_CLOEXEC);
        long v = fd < 0 ? -1 : syscall(SYS_mmap2, 0, run * 4096, PROT_READ | PROT_WRITE, MAP_SHARED, fd, g_l.phys[g] >> 12);
        if (fd >= 0) syscall(SYS_close, fd);
        if (v < 0 && v > -4096) { bad = 1; break; }
        g_l.pv[g] = (volatile uint8_t *)v;
        for (int k = 0; k < run; k++) for (int i = 0; i < 4096; i++) if (g_l.pv[g][k * 4096 + i] != pattern(2 + g * LMAX + k, i)) bad = 1;
        for (int k = 0; k < run; k++) if (phys_of(p + own[g][k] * 4096) != g_l.phys[g] + 4096u * (unsigned)k) bad = 1;
        if (bad) syscall(SYS_munmap, v, run * 4096);
    }
    for (int i = 0; i < LLOOK; i++) if (bad || !use[i]) syscall(SYS_munmap, p + i * 4096, 4096);
    return bad ? -1 : 0;
}

/* the pages for long pieces, once: as many in a row as there are, which makes
 * 3, 4 or 5 pieces of the small memory. The kernel is asked to move its pages
 * together first (without that there were hardly two in a row on a real scope
 * after some hours). Takes a while: not from a real-time thread. The bytes of
 * a piece, 0: none */
HIDDEN unsigned pbulk_lprepare(void)
{
    static const struct { int pages; unsigned n; } L[] = { { 7, 27328 }, { 5, 20480 }, { 4, 16384 } };
    if (g_l.ok < 0) return 0;
    if (g_l.ok) return g_l.n;
    if (g_l.tries >= 4 || dma_setup()) return 0;
    put("/proc/sys/vm/compact_memory", "1");
    for (unsigned i = 0; i < sizeof L / sizeof L[0]; i++)
        if (!long_pages(L[i].pages)) { g_l.ok = 1; g_l.pages = L[i].pages; g_l.n = L[i].n; return g_l.n; }
    if (++g_l.tries >= 4) phook_report("fpga-long", "off", "no pages in a row");
    return 0;
}

/* a long piece of the small memory (deep: of the long one): starts it (phoenix's SPI lock is held
 * until pbulk_lend()); at and n multiples of 16, slot 0 or 1. -1: not started */
HIDDEN int pbulk_lstart(uint32_t at, unsigned n, int slot, int deep)
{
    if (!g_ready || !g_ccr || g_l.ok <= 0 || !WAYS[g_slow].dma) return -1;
    if (fast_at(at, (uint8_t *)g_l.first, 8, deep, 1)) return -1;      /* the two that come wrong at 100 MHz, and six more */
    int b = dma_begin(at, NULL, n, deep, slot, g_l.phys[slot], (unsigned)g_l.pages * 4096);
    if (b > 0) dma_end(b);
    return b ? -1 : 0;
}

/* waits for it; where its bytes are (in memory that the cache does not know:
 * take them out 32 at a time), NULL: it did not finish. *waits: somebody else
 * wants the port */
HIDDEN const uint8_t *pbulk_lend(int *waits)
{
    int slot = g_fly.slot;
    *waits = 0;
    if (!g_fly.on) return NULL;
    *waits = *(const volatile int *)(uintptr_t)SPI_LOCK > 1;        /* (glibc's lock: 2 = taken, and others sleep for it) */
    if (dma_end(0)) { g_slow = 1; phook_report("fpga-dma", "off", "the DMA did not finish: the processor reads"); return NULL; }
    for (int i = 0; i < 2; i++) ((volatile uint32_t *)g_l.pv[slot])[i] = g_l.first[i];
    return (const uint8_t *)g_l.pv[slot];
}

/* 0 = long pieces work: two of them are the same as in short ones, at the
 * start of the small memory and at another place, at. Nothing may be written
 * to both for the next 20 ms. After pbulk_lprepare(), pbulk_begin() and a
 * pbulk_check() */
HIDDEN int pbulk_long(uint32_t at, int deep)
{
    if (!g_ready || !g_ccr || !WAYS[g_slow].dma || g_l.ok <= 0) return -1;
    for (int slot = 0, w; slot < 2; slot++, at = 0) {
        const uint8_t *x = pbulk_lstart(at, g_l.n, slot, deep) ? NULL : pbulk_lend(&w);
        int same = x != NULL;
        for (unsigned i = 0; i < g_l.n && same; i += PBULK_PIECE) {
            unsigned n = g_l.n - i < PBULK_PIECE ? g_l.n - i : PBULK_PIECE;
            if (fast(at + i, g_rx, n, deep) || memcmp(g_rx, x + i, n)) same = 0;
        }
        if (!same) {
            if (++g_l.bad >= 40) { g_l.ok = -1; phook_report("fpga-long", "off", "a long piece differs from short ones"); }
            return -1;
        }
    }
    g_l.bad = 0;                         /* (now and then phoenix starts the ring anew in the middle of it: only many in a row mean something) */
    g_l.known = 1 + g_slow;
    phook_report("fpga-long", "on", g_l.pages == 7 ? "the receiver's fast stream: a third of the ring at a time"
                                  : g_l.pages == 5 ? "the receiver's fast stream: a quarter of the ring at a time" : "the receiver's fast stream: a fifth of the ring at a time");
    return 0;
}

/* 1: they were found to work since phoenix started, the same way as now */
HIDDEN int pbulk_long_known(void) { return g_ready && g_ccr && WAYS[g_slow].dma && g_l.ok > 0 && g_l.known == 1 + g_slow; }

/* ------------------------------------------------ many short reads in a row
 * by dsomod_ring.ko (kernel/ring): a list of them, chained by the port's
 * interrupt, with one DMA transfer for all. The lock is held while one runs */
static struct { int fd, ok; unsigned size; const uint8_t *buf; struct ring_list l; } g_ring = { .fd = -1 };

/* the bytes of a list, at most; 0: the module is not there, or it did not work */
HIDDEN int pbulk_ring_open(void)
{
    if (g_ring.ok < 0) return 0;
    if (g_ring.fd >= 0) return (int)g_ring.size;
    struct ring_info i;
    int fd = syscall(SYS_open, "/dev/dsomod-ring", O_RDWR | O_CLOEXEC);
    if (fd < 0) return 0;                                /* (it may be loaded later) */
    if (syscall(SYS_ioctl, fd, RING_INFO, &i) < 0 || i.version != RING_VERSION || i.size < 16384) { syscall(SYS_close, fd); g_ring.ok = -1; return 0; }
    long m = syscall(SYS_mmap2, 0, 2 * i.size, PROT_READ, MAP_SHARED, fd, 0);
    if (m < 0 && m > -4096) { syscall(SYS_close, fd); g_ring.ok = -1; return 0; }
    g_ring.fd = fd; g_ring.size = i.size; g_ring.buf = (const uint8_t *)m;
    return (int)i.size;
}

/* n reads of `bytes` on the wire (a multiple of 16) into one half of its buffers; what is wanted begins RING_HEAD bytes into
 * each of them when the read begins 7 bytes before it. 0: they are on their way, until pbulk_rend() */
HIDDEN int pbulk_rstart(const uint32_t *at, int n, unsigned bytes, int half)
{
    if (!g_ready || g_ring.fd < 0 || n < 1 || n > RING_MAX) return -1;
    g_ring.l.n = (uint32_t)n; g_ring.l.bytes = bytes; g_ring.l.half = (uint32_t)half;
    for (int i = 0; i < n; i++) g_ring.l.at[i] = at[i];
    port_take();
    if (syscall(SYS_ioctl, g_ring.fd, RING_START, &g_ring.l) >= 0) return 0;
    pthread_mutex_unlock((pthread_mutex_t *)(uintptr_t)SPI_LOCK);
    return -1;
}

/* waits for them; where they are (memory that the cache does not know), NULL: the port did not finish. *waits: as in pbulk_lend() */
HIDDEN const uint8_t *pbulk_rend(int *waits)
{
    long r = syscall(SYS_ioctl, g_ring.fd, RING_WAIT, 0);
    *waits = *(const volatile int *)(uintptr_t)SPI_LOCK > 1;
    pthread_mutex_unlock((pthread_mutex_t *)(uintptr_t)SPI_LOCK);
    return r < 0 ? NULL : g_ring.buf + g_ring.l.half * g_ring.size;
}

/* 0: lists give the same bytes as short reads by themselves: PBULK_PIECE of them from at on, where nothing may be written for the next
 * 20 ms, in runs of three lengths and in both halves. After pbulk_begin(); once is enough as long as phoenix runs */
HIDDEN int pbulk_ring_check(uint32_t at)
{
    static int bad;
    if (g_ring.ok) return g_ring.ok > 0 ? 0 : -1;
    if (!g_ready || !g_ccr || !pbulk_ring_open()) return -1;
    int same = !fast(at, g_rx, PBULK_PIECE, 0);
    for (int k = 0; k < 6 && same; k++) {
        static const unsigned LEN[3] = { 288, 656, 1312 };
        unsigned len = LEN[k / 2], n = (PBULK_PIECE - 8) / len, w;
        uint32_t from[16];
        for (unsigned i = 0; i < n; i++) from[i] = at + 8 + (n - 1 - i) * len - 7;       /* (backwards: each has its own address) */
        const uint8_t *x = pbulk_rstart(from, (int)n, len, k & 1) ? NULL : pbulk_rend((int *)&w);
        if (!x) same = 0;
        for (unsigned i = 0; i < n && same; i++) same = !memcmp(x + i * len + RING_HEAD, g_rx + from[i] + 7 - at, len - RING_HEAD - 8);
    }
    if (same) { g_ring.ok = 1; phook_report("fpga-lists", "on", "FM radio: thousands of short reads a second in a row (dsomod_ring.ko)"); return 0; }
    if (++bad >= 40) { g_ring.ok = -1; phook_report("fpga-lists", "off", "a list of short reads differs from single ones"); }
    return -1;
}

/* ------------------------------------------------ phoenix's own block reads */
static void io_off(const char *why)
{
    g_io = -1;
    power_down();
    phook_report("fpga-io", "off", why);
}

/* one read as phoenix asked for it, its chip select already low and its lock
 * held: the 16 bytes of the command by the processor, the rest by DMA, all at
 * the kernel's clock. 0 = done */
static int io_dma(const uint8_t *tx, uint8_t *rx, unsigned n)
{
    volatile uint32_t *r = g_r, *d = g_dma + 0x100 / 4;
    uint32_t was = r[TCR] & ~TCR_XCH, tcr = was & ~(TCR_SS | TCR_DHB), fcr = r[FCR] & ~FCR_RESET;
    unsigned len = (n + 15) & ~15u;
    r[IER] = 0;
    r[ISR] = ~0u;
    r[FCR] = fcr | FCR_RESET;
    r[TCR] = tcr;
    int bad = burst(tcr, tx, HEAD, rx, HEAD);
    if (!bad) {
        r[FCR] = (fcr & ~0x1ffu) | 1u << 8 | 16;
        g_dma[1] = 3;
        d[1] = SPI1 + 0x300; d[2] = g_phys[0]; d[3] = len;
        d[0] = 1u << 31 | 5u | 1u << 5 | 1u << 7 | 2u << 8 | 0x11u << 16 | 1u << 23 | 2u << 24;
        r[MBC] = len; r[MTC] = 0; r[BCC] = 0;
        r[TCR] = tcr | TCR_XCH;
        int64_t t0 = now_us();
        int late = 0;                                     /* (another program may have had the processor all the while, and the transfer is long done: looked at once more) */
        for (unsigned i = 0; (d[0] >> 31) || (r[TCR] & TCR_XCH); i++) {
            if ((i & 63) == 63 && now_us() - t0 > 30000) { if (late++) { bad = -1; break; } t0 = now_us(); }   /* 0.7 ms; giving the processor away meanwhile made phoenix slower */
        }
    }
    d[0] = 0;
    if (bad) {
        int64_t t0 = now_us();
        while ((r[TCR] & TCR_XCH) && now_us() - t0 < 50000)
            for (unsigned f = r[FSR] & 0x7f; f; f--) (void)*(volatile uint8_t *)&r[RXD];
        if (r[TCR] & TCR_XCH) {
            uint32_t gcr = r[GCR];
            r[GCR] = gcr | 1u << 31;
            for (int i = 0; (r[GCR] & 1u << 31) && i < 100000; i++) ;
            r[GCR] = gcr;
        }
    }
    r[TCR] = was;
    r[FCR] = fcr | FCR_RESET;
    r[ISR] = ~0u;
    if (bad) return -1;
    memcpy(rx + HEAD, (const uint8_t *)g_pv[0], n);
    return 0;
}

/* from nograb.c's ioctl(): 1 = this transfer was done here */
HIDDEN int pbulk_ioctl(int fd, const void *xfer)
{
    const struct spi_ioc_transfer *x = xfer;
    if (g_io < 0 || g_raw || g_fly.on || !pdeep_on() || !x->rx_buf || !x->tx_buf || x->len < 64 + HEAD || x->len > 4096 + HEAD) return 0;
    const uint8_t *tx = (const uint8_t *)(uintptr_t)x->tx_buf;
    if (tx[0] != 0xa1 && tx[0] != 0xa2 && tx[0] != 0xa3 && tx[0] != 0xa7) return 0;
    static unsigned calls; static int held;
    if (!(calls++ & 255)) held = !syscall(SYS_access, STOCK, 0) || !syscall(SYS_access, NODMA, 0);   /* looked at now and then */
    if (held) return 0;
    if (!g_io) {
        if (!g_r) g_r = map(SPI1);
        if (!g_r || dma_setup() || put(POWER, "on")) { io_off("no DMA: the kernel reads"); return 0; }
        g_io = 1;
    }
    uint32_t c = g_r[CCR];
    if ((g_r[GCR] & 3) != 3 || !(c & CCR_DRS)) return 0;        /* not as the kernel left it for phoenix */
    uint8_t *rx = (uint8_t *)(uintptr_t)x->rx_buf;
    unsigned n = x->len - HEAD;
    int check = g_io_n < 8 || (g_io_n & 63) == 0;
    g_io_n++;
    if (io_dma(tx, rx, n)) { io_off("the DMA did not finish: the kernel reads"); return 0; }
    if (check) {
        static uint8_t k1[4096 + HEAD], k2[4096 + HEAD];
        int (*cs)(int, int) = (int (*)(int, int))GPIO_OUT;
        struct spi_ioc_transfer y = *x;
        cs(PIN_CS, 1); cs(PIN_CS, 0);
        y.rx_buf = (uintptr_t)k1;
        if (syscall(SYS_ioctl, fd, SPI_IOC_MESSAGE(1), &y) < 0) return 1;
        if (memcmp(k1 + HEAD, rx + HEAD, n)) {
            cs(PIN_CS, 1); cs(PIN_CS, 0);
            y.rx_buf = (uintptr_t)k2;
            if (syscall(SYS_ioctl, fd, SPI_IOC_MESSAGE(1), &y) >= 0 && !memcmp(k1 + HEAD, k2 + HEAD, n)) {
                memcpy(rx, k1, x->len);
                io_off("other data than the kernel's: the kernel reads");
                return 1;
            }
        }
        static int said;
        if (!said) { said = 1; phook_report("fpga-io", "on", "phoenix's own block reads by DMA, checked against the kernel's"); }
    }
    return 1;
}

/* ------------------------------------------------ phoenix's registers */
#define STATUS      0x0d
#define STATUS_ONES 0x0840              /* bits 11 and 6 are always 1 */
#define VERSION     0x0a

static void reg_off(const char *why)
{
    g_reg = -1;
    power_down();
    phook_report("fpga-regs", "off", why);
}

/* about a microsecond: the FPGA looks at the chip select for 0.13 us, and an
 * answer is ready a little after the address */
static void moment(void) { for (int i = 0; i < 8; i++) (void)g_ccu[PE_DAT]; }

/* from pgpio.c with phoenix's SPI lock held: 1 = the chip select is at level.
 * Nothing else writes port E while the scope runs: PE5 only starts the FPGA */
HIDDEN int pbulk_pin(int level)
{
    if (g_reg <= 0 || (g_ccu[PE_CFG0] >> 28 & 7) != 1) return 0;
    uint32_t v = g_ccu[PE_DAT];
    g_ccu[PE_DAT] = level ? v | 1u << 7 : v & ~(1u << 7);
    moment();
    return 1;
}

/* 2 to 8 bytes, the chip select already low; the answer to rx (NULL: none) */
static int reg_xfer(const uint8_t *tx, uint8_t *rx, unsigned n)
{
    volatile uint32_t *r = g_r;
    uint8_t b[8] __attribute__((aligned(4)));
    uint32_t was = r[TCR] & ~TCR_XCH, tcr = was & ~(TCR_SS | TCR_DHB);
    unsigned first = rx && n > 2 ? 2 : n;               /* pgpio_split(): the pause before the answer */
    r[IER] = 0;
    r[ISR] = ~0u;
    r[FCR] = r[FCR] | FCR_RESET;
    r[TCR] = tcr;
    int bad = burst(tcr, tx, first, b, first);
    if (rx) memcpy(rx, b, first);
    if (!bad && first < n) {
        moment();
        bad = burst(tcr, tx + first, n - first, b, n - first);
        memcpy(rx + first, b, n - first);
    }
    r[TCR] = was;
    if (bad) r[FCR] = r[FCR] | FCR_RESET;
    r[ISR] = ~0u;
    return bad;
}

static unsigned reg_ask(int no, int *bad)
{
    int (*cs)(int, int) = (int (*)(int, int))GPIO_OUT;
    uint8_t tx[4] = { 0xa0, (uint8_t)(no << 2), 0, 0 }, rx[4] = { 0, 0, 0, 0 };
    cs(PIN_CS, 1); cs(PIN_CS, 0);
    if (reg_xfer(tx, rx, 4)) *bad = 1;
    return rx[2] | (unsigned)rx[3] << 8;
}

/* the FPGA's version from the kernel, then 32 times by hand, and the status
 * 64 times: 0 = all as expected. The chip select is low before and after */
static int reg_try(int fd)
{
    int (*cs)(int, int) = (int (*)(int, int))GPIO_OUT;
    uint8_t tx[4] = { 0xa0, VERSION << 2, 0, 0 }, rx[4] = { 0, 0, 0, 0 };
    struct spi_ioc_transfer x = { .tx_buf = (uintptr_t)tx, .rx_buf = (uintptr_t)rx, .len = 4, .speed_hz = 50000000, .bits_per_word = 8 };
    if (syscall(SYS_ioctl, fd, SPI_IOC_MESSAGE(1), &x) < 0) return -1;
    unsigned want = rx[2] | (unsigned)rx[3] << 8;
    int bad = 0;
    for (int i = 0; i < 32 && !bad; i++) if (reg_ask(VERSION, &bad) != want) bad = 1;
    for (int i = 0; i < 64 && !bad; i++) if ((reg_ask(STATUS, &bad) & STATUS_ONES) != STATUS_ONES) bad = 1;
    cs(PIN_CS, 1); cs(PIN_CS, 0);
    return bad ? -1 : 0;
}

/* n bytes to the FPGA in one transfer, the generator's table (pgen.c), at the kernel's clock and filled up by hand: 2050 in
 * 0.33 ms. 0 = sent, 1 = this way is not open, -1 = it did not get all of them */
HIDDEN int pbulk_table(const uint8_t *b, unsigned n)
{
    volatile uint32_t *r = g_r;
    int (*cs)(int, int) = (int (*)(int, int))GPIO_OUT;
    if (g_reg != 1 || !r) return 1;
    port_take();
    if ((r[GCR] & 3) != 3 || !(r[CCR] & CCR_DRS)) { pthread_mutex_unlock((pthread_mutex_t *)(uintptr_t)SPI_LOCK); return 1; }
    uint32_t was = r[TCR] & ~TCR_XCH, tcr = (was & ~TCR_SS) | TCR_DHB;
    unsigned k = 0;
    cs(PIN_CS, 1); cs(PIN_CS, 0);
    r[IER] = 0;
    r[ISR] = ~0u;
    r[FCR] = r[FCR] | FCR_RESET;
    r[TCR] = tcr;
    r[MBC] = n; r[MTC] = n; r[BCC] = n;
    while (k < n && k < FIFO) *(volatile uint8_t *)&r[TXD] = b[k++];
    r[TCR] = tcr | TCR_XCH;
    for (unsigned i = 0; (r[TCR] & TCR_XCH) && i < 400000; i++) for (unsigned f = r[FSR] >> 16 & 0x7f; f < FIFO && k < n; f++) *(volatile uint8_t *)&r[TXD] = b[k++];
    int bad = k < n || (r[TCR] & TCR_XCH);
    r[TCR] = was;
    cs(PIN_CS, 1);
    r[FCR] = r[FCR] | FCR_RESET;
    r[ISR] = ~0u;
    pthread_mutex_unlock((pthread_mutex_t *)(uintptr_t)SPI_LOCK);
    return bad ? -1 : 0;
}

/* from nograb.c's ioctl(): 1 = this read or write of a register was done here */
HIDDEN int pbulk_short(int fd, const void *xfer)
{
    const struct spi_ioc_transfer *x = xfer;
    if (g_reg < 0 || g_raw || g_fly.on || !pdeep_on() || !x->tx_buf || x->len < 3 || x->len > 8) return 0;
    const uint8_t *tx = (const uint8_t *)(uintptr_t)x->tx_buf;
    uint8_t *rx = (uint8_t *)(uintptr_t)x->rx_buf;
    if (tx[0] != (rx ? 0xa0 : 0xa8)) return 0;
    static unsigned calls; static int held;
    if (!(calls++ & 4095)) held = !syscall(SYS_access, STOCK, 0) || !syscall(SYS_access, NOREGS, 0);
    if (held) return 0;
    if (!g_reg) {
        if (!g_r) g_r = map(SPI1);
        if (!g_ccu) g_ccu = map(CCU);
        if (!g_r || !g_ccu || put(POWER, "on")) { reg_off("the port cannot be used: the kernel's way"); return 0; }
        g_reg = 2;
        return 0;                                       /* this one sets the kernel's clock */
    }
    if ((g_r[GCR] & 3) != 3 || !(g_r[CCR] & CCR_DRS)) return 0;
    if (g_reg == 2) {
        if (reg_try(fd)) { reg_off("another answer than the kernel's: the kernel's way"); return 0; }
        g_reg = 1;
        phook_report("fpga-regs", "on", "phoenix's registers without the kernel, each status checked");
    }
    if (reg_xfer(tx, rx, x->len)) { reg_off("the port did not answer: the kernel's way"); return 0; }
    if (rx && tx[1] == STATUS << 2 && x->len == 4 && ((rx[2] | (unsigned)rx[3] << 8) & STATUS_ONES) != STATUS_ONES) {
        int bad = 0;
        unsigned v = reg_ask(STATUS, &bad);
        if (bad || (v & STATUS_ONES) != STATUS_ONES) {
            ((int (*)(int, int))GPIO_OUT)(PIN_CS, 1);
            ((int (*)(int, int))GPIO_OUT)(PIN_CS, 0);
            reg_off("a wrong status: the kernel's way");
            return 0;
        }
        rx[2] = (uint8_t)v; rx[3] = (uint8_t)(v >> 8);
    }
    return 1;
}
