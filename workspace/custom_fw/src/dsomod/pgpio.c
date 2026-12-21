/* pgpio.c - nograb.so: phoenix's two GPIO pins without the detours (phoenix
 * 20250418 only; docs/PERFORMANCE.md).
 *
 * What phoenix does: it drives the FPGA's chip select (GPIO 135, PE7)
 * through sysfs, and starts from nothing for each edge: open "export",
 * write, close; open "direction", write, close; open "value", write, close
 * (gpio_output, 0xc0658). That makes 18 system calls around every register
 * of the FPGA it reads or writes, 12 of them with a path to look up.
 * Five times a second it also reads the USB mode pin (GPIO 139, PE11) and
 * takes it out of sysfs again (gpio_input, 0xc0840). So the pin's directory
 * comes and goes ten times a second, and each time the kernel starts a
 * whole program, /sbin/mdev, to tell it.
 *
 * Here both functions are replaced: the pin is set up once, its value file
 * stays open, and an edge is one write, a look is one read. The order and
 * the levels on the pin are the same. If the file ever fails (a script has
 * taken the pin out of sysfs) the pin is set up again as phoenix does it.
 *
 * phoenix's detour was also a pause between two transfers. The FPGA takes
 * the registers themselves at any pace (it looks at the chip select for 130
 * ns), but some values go on from it to other chips over slow serial lines:
 * the relays' word (W 0x7a), the offset DACs (0x72-0x75), the ADC's full
 * scale (0x7b, 0x7c). phoenix mostly waits 5 ms after them, not always. So
 * after a write to W 0x40-0x7e or into the generator's wave table the next
 * transfer comes HOLD_US later at the earliest (inferred need, not
 * measured; these writes are rare, W 0x7f, the start of each capture, is
 * not one of them).
 * Both functions are compared whole (FNV-1a) first.
 */
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <linux/spi/spidev.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

#define HIDDEN __attribute__((visibility("hidden")))
void phook_report(const char *name, const char *state, const char *detail) HIDDEN;
void phook_report_at(const char *name, const char *state, const char *pre, uint32_t at, const char *post) HIDDEN;

int pbulk_pin(int level) HIDDEN;                 /* pbulk.c: the chip select by one write to its port */

#define G_OUT   0xc0658u                        /* int gpio_output(int pin, int level) */
#define G_IN    0xc0840u                        /* long gpio_input(int pin) */
#define PIN_CS  135                             /* phoenix leaves this one in sysfs, others not */
#define PIN_USB 139
#define GPIO    "/sys/class/gpio/"

#define HOLD_US 500
static unsigned g_edges;
static uint32_t g_held;                         /* when the last such write ended, us; 0: none */

static uint32_t now_us(void)
{
    struct timespec t;
    if (syscall(SYS_clock_gettime, CLOCK_MONOTONIC, &t)) return 1;
    return ((uint32_t)t.tv_sec * 1000000u + (uint32_t)(t.tv_nsec / 1000)) | 1;
}

HIDDEN unsigned pgpio_transfers(void) { return g_edges / 2; }

/* from nograb.c's ioctl, after a transfer (phoenix's SPI lock held) */
HIDDEN void pgpio_sent(const void *xfer)
{
    const struct spi_ioc_transfer *x = xfer;
    const uint8_t *tx = (const uint8_t *)(uintptr_t)x->tx_buf;
    if (tx && x->len >= 2 && (tx[0] == 0xa9 || (tx[0] == 0xa8 && tx[1] >= 0x40 && tx[1] < 0x7f))) g_held = now_us();
}

/* phoenix's register read is one transfer: A0, register << 2, then the answer.
 * Its first bits must be ready in the moment the address ends, and the FPGA is
 * now and then late: bits 7 and 6 of the low byte then read 0. Measured on a
 * real scope with the frequency counter (1000 in the register): 5 to 8 % of the
 * reads gave 808 or 936, at 25 and 12 MHz still 3 to 5 %. Sent as two transfers
 * of one message, the gap the driver leaves between them is enough: no wrong
 * read in 1000. 1 = two[] is to be sent instead. The block reads (A1..A7) have
 * 16 bytes before their data and need nothing. */
HIDDEN int pgpio_split(const void *xfer, struct spi_ioc_transfer two[2])
{
    const struct spi_ioc_transfer *x = xfer;
    const uint8_t *tx = (const uint8_t *)(uintptr_t)x->tx_buf;
    if (!tx || !x->rx_buf || x->len < 3 || x->len > 8 || tx[0] != 0xa0) return 0;
    two[0] = two[1] = *x;
    two[0].len = 2;
    two[1].tx_buf += 2;
    two[1].rx_buf += 2;
    two[1].len = x->len - 2;
    return 1;
}

static int put(const char *path, const char *s)
{
    int fd = syscall(SYS_open, path, O_WRONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    int n = (int)strlen(s), r = syscall(SYS_write, fd, s, n);
    syscall(SYS_close, fd);
    return r == n ? 0 : -1;
}

/* the pin into sysfs, its direction set; the open value file */
static int set_up(int pin, int out)
{
    char no[12], path[48];
    snprintf(no, sizeof no, "%d", pin);
    put(GPIO "export", no);                     /* fails when it is there already */
    snprintf(path, sizeof path, GPIO "gpio%d/direction", pin);
    if (put(path, out ? "out" : "in")) return -1;
    snprintf(path, sizeof path, GPIO "gpio%d/value", pin);
    return syscall(SYS_open, path, (out ? O_WRONLY : O_RDONLY) | O_CLOEXEC);
}

static void drop(int pin)
{
    char no[12];
    snprintf(no, sizeof no, "%d", pin);
    put(GPIO "unexport", no);
}

/* instead of gpio_output; phoenix calls it with its SPI lock held */
static int gpio_out(int pin, int level)
{
    static int cs = -1;
    int fd = pin == PIN_CS ? cs : -1, r = -1;
    if (pin == PIN_CS && !level && g_held) {
        while (now_us() - g_held < HOLD_US) { }  /* short: the clock itself takes its time */
        g_held = 0;
    }
    if (pin == PIN_CS && fd >= 0 && pbulk_pin(level)) { g_edges++; return 0; }
    for (int i = 0; i < 2 && r != 1; i++) {
        if (fd < 0) fd = set_up(pin, 1);
        if (fd < 0) break;
        r = syscall(SYS_write, fd, level ? "1" : "0", 1);
        if (r != 1) { syscall(SYS_close, fd); fd = -1; }
    }
    if (pin == PIN_CS) { cs = fd; g_edges++; return r == 1 ? 0 : -1; }
    if (fd >= 0) syscall(SYS_close, fd);
    drop(pin);
    return r == 1 ? 0 : -1;
}

/* instead of gpio_input; phoenix calls it from its 200 ms timer only */
static long gpio_in(int pin)
{
    static int usb = -1;
    int fd = pin == PIN_USB ? usb : -1, r = -1;
    char b[8];
    for (int i = 0; i < 2 && r <= 0; i++) {
        if (fd < 0) fd = set_up(pin, 0);
        if (fd < 0) break;
        r = syscall(SYS_lseek, fd, 0, SEEK_SET) < 0 ? -1 : syscall(SYS_read, fd, b, sizeof b);
        if (r <= 0) { syscall(SYS_close, fd); fd = -1; }
    }
    if (pin == PIN_USB) usb = fd;
    else { if (fd >= 0) syscall(SYS_close, fd); drop(pin); }
    return r > 0 ? b[0] == '1' : -1;
}

static uint32_t fnv1a(uint32_t at, uint32_t n)
{
    const volatile uint8_t *p = (const volatile uint8_t *)(uintptr_t)at;
    uint32_t h = 0x811c9dc5u;
    for (uint32_t i = 0; i < n; i++) h = (h ^ p[i]) * 0x01000193u;
    return h;
}

/* The first two words of a function become a jump (as in pcover.c). The
 * acquisition thread calls gpio_output all the time, so its jump is written
 * with phoenix's SPI lock held: nobody is inside then. */
#define SPI_LOCK 0x9c05d8u                      /* pthread_mutex_t */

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

/* from phook.c's background hook, once (phoenix 20250418, not in safe mode) */
HIDDEN void pgpio_start(void)
{
    static int started;
    if (started) return;
    started = 1;
    static const struct { uint32_t at, n, fnv; } FN[] = { { G_OUT, 432, 0x1abea5e6 }, { G_IN, 416, 0x1ea80287 } };
    for (unsigned i = 0; i < sizeof FN / sizeof FN[0]; i++)
        if (fnv1a(FN[i].at, FN[i].n) != FN[i].fnv) {
            phook_report_at("gpio", "stock", "the function at ", FN[i].at, " differs: phoenix's own way to the pins");
            return;
        }
    pthread_mutex_t *lock = (pthread_mutex_t *)(uintptr_t)SPI_LOCK;
    pthread_mutex_lock(lock);
    int bad = jump(G_OUT, (void *)gpio_out);
    pthread_mutex_unlock(lock);
    if (!bad) bad = jump(G_IN, (void *)gpio_in);
    if (bad) phook_report("gpio", "stock", "no write access to the code pages");
    else phook_report("gpio", "on", "the FPGA's chip select and the USB pin without 18 file operations each time");
}
