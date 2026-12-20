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
 * Nothing is taken on trust: pbulk_check() reads a piece both ways and
 * compares it. When they differ the wire is made slower (33, then 25 MHz),
 * and when that does not help phoenix's own way stays for good. The file
 * /tmp/dsomod-fpga-stock keeps this off (to measure one against the other).
 */
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>
#include "pbulk.h"

#define HIDDEN __attribute__((visibility("hidden")))
void phook_report(const char *name, const char *state, const char *detail) HIDDEN;

#define BULK      0xbf238u              /* phoenix: int (0, address, buffer, bytes, kind, 0): data at buffer + 16 */
#define GPIO_OUT  0xc0658u              /* phoenix: int (int pin, int level); pgpio.c's when that is on */
#define SPI_LOCK  0x9c05d8u             /* phoenix: pthread_mutex_t */
#define PIN_CS    135
#define SPI1      0x01c06000u
#define POWER     "/sys/devices/platform/soc/1c06000.spi/power/control"
#define STOCK     "/tmp/dsomod-fpga-stock"

/* the controller's registers, words from its base (spi-sun6i.c) */
enum { GCR = 0x04 / 4, TCR = 0x08 / 4, IER = 0x10 / 4, ISR = 0x14 / 4, FCR = 0x18 / 4, FSR = 0x1c / 4,
       CCR = 0x24 / 4, MBC = 0x30 / 4, MTC = 0x34 / 4, BCC = 0x38 / 4, TXD = 0x200 / 4, RXD = 0x300 / 4 };
#define TCR_SS    (3u << 4 | 1u << 7)   /* which select line of its own, and that line's level: 0, low */
#define TCR_DHB   (1u << 8)             /* answers to what is sent are not kept */
#define TCR_XCH   (1u << 31)
#define FCR_RESET (1u << 31 | 1u << 15)
#define CCR_DRS   (1u << 12)            /* the divider is the low byte: clock / (2 (n + 1)) */
#define FIFO      64
#define HEAD      16

static volatile uint32_t *g_r;
static int g_off, g_slow, g_ready;      /* not usable; steps slower than the kernel's clock; this record's port is open */
static uint32_t g_ccr;
static uint8_t g_rx[PBULK_PIECE] __attribute__((aligned(4)));
static const uint8_t SLOWER[] = { 0, 1, 2 };                /* 50, 33, 25 MHz when the kernel takes 50 */

static int put(const char *path, const char *s)
{
    int fd = syscall(SYS_open, path, O_WRONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    int n = (int)strlen(s), r = syscall(SYS_write, fd, s, n);
    syscall(SYS_close, fd);
    return r == n ? 0 : -1;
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

/* n bytes from at on into to (aligned to 4), as BULK does it; kind 0 or 1 */
static int fast(uint32_t at, uint8_t *to, unsigned n, int deep)
{
    uint8_t head[HEAD] = { deep ? 0xa2 : 0xa1, (uint8_t)(at >> 16), (uint8_t)(at >> 8), (uint8_t)at };
    pthread_mutex_t *lock = (pthread_mutex_t *)(uintptr_t)SPI_LOCK;
    int (*cs)(int, int) = (int (*)(int, int))GPIO_OUT;
    volatile uint32_t *r = g_r;
    pthread_mutex_lock(lock);
    uint32_t was = r[TCR] & ~TCR_XCH, tcr = was & ~(TCR_SS | TCR_DHB), ccr = r[CCR];
    r[IER] = 0;
    r[ISR] = ~0u;
    r[FCR] = r[FCR] | FCR_RESET;
    r[CCR] = g_ccr + SLOWER[g_slow];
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

/* phoenix's way; the data is at buf + 16 */
static void stock(uint32_t at, uint8_t *buf, unsigned n, int deep)
{
    ((int (*)(int, uint32_t, void *, int, int, int))BULK)(0, at, buf, (int)n, deep, 0);
}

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
    g_ready = 1;                                        /* the first piece is compared: the kernel's clock is read then */
    g_ccr = 0;
}

/* after it */
HIDDEN void pbulk_end(void)
{
    if (g_ready) put(POWER, "auto");
    g_ready = 0;
}

/* one piece, PBULK_PIECE bytes at most; the data comes to buf + 16 */
HIDDEN void pbulk_read(uint32_t at, uint8_t *buf, unsigned n, int deep)
{
    if (g_ready && g_ccr && n <= PBULK_PIECE) {
        if (!fast(at, buf + HEAD, n, deep)) return;
        off("the port did not answer: the kernel's way");
        put(POWER, "auto");
        g_ready = 0;
    }
    stock(at, buf, n, deep);
}

/* one piece both ways, phoenix's data comes to buf + 16. -1 = what was read
 * since the last check is not to be trusted: the record has to be read again */
HIDDEN int pbulk_check(uint32_t at, uint8_t *buf, unsigned n, int deep)
{
    stock(at, buf, n, deep);
    if (!g_ready || n > PBULK_PIECE) return 0;
    int first = !g_ccr;
    if (first) {
        /* what the kernel has just set */
        uint32_t c = g_r[CCR];
        if ((g_r[GCR] & 3) != 3 || !(c & CCR_DRS) || (c & 0xff) > 15) { off("the port is set in an unknown way: the kernel's way"); goto shut; }
        g_ccr = c;
    }
    for (; g_slow < (int)sizeof SLOWER; g_slow++) {
        for (int i = 0; i < 2; i++) {
            if (fast(at, g_rx, n, deep)) { off("the port did not answer: the kernel's way"); goto shut; }
            if (!memcmp(g_rx, buf + HEAD, n)) {
                static int said;
                if (said != g_slow + 1) phook_report("fpga-read", "on", g_slow == 0 ? "long records at 50 MHz, without the kernel's stops" :
                                                     g_slow == 1 ? "long records at 33 MHz, without the kernel's stops" : "long records at 25 MHz, without the kernel's stops");
                said = g_slow + 1;
                return 0;
            }
            stock(at, buf, n, deep);                    /* once more: which of them was it? */
        }
        if (!first) { if (++g_slow >= (int)sizeof SLOWER) off("other data than the kernel's: the kernel's way"); goto shut; }
    }
    off("other data than the kernel's: the kernel's way");
shut:
    put(POWER, "auto");
    g_ready = 0;
    return first ? 0 : -1;
}

/* MHz of the wire for this record, 0: phoenix's way */
HIDDEN int pbulk_mhz(void)
{
    return g_ready && g_ccr ? (int)(100u / ((g_ccr & 0xff) + SLOWER[g_slow] + 1)) : 0;
}
