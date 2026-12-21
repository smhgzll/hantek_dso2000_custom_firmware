/* nograb.so - LD_PRELOADed into phoenix by the 60-dsomod mod.
 *
 * phoenix's GUI library (libanolis) takes the front panel input device with
 * EVIOCGRAB after its first key event. From then on the kernel delivers key
 * events to phoenix only, so "dsomod watch" can never see the menu hotkey.
 * This turns EVIOCGRAB into a successful no-op; every other ioctl goes to the
 * kernel unchanged. phoenix still gets all events (evdev is multi-reader),
 * except the few the spectrum mode takes while it runs (pspec.c, which
 * learns the front panel's fd here). pkey.c gives them one key at a time. phoenix's FPGA transfers
 * (SPI_IOC_MESSAGE) are passed on to pla.c after they ran: the D0-D7 lanes'
 * EXT sync counts phoenix arming the next capture.
 *
 * Built against old symbols only (syscall@GLIBC_2.4): the scope has glibc 2.23.
 */
#include <stdarg.h>
#include <unistd.h>
#include <sys/syscall.h>
#include <linux/input.h>
#include <linux/spi/spidev.h>

void pspec_keyfd(int fd) __attribute__((visibility("hidden")));   /* pspec.c */
void pla_spi(const void *xfer) __attribute__((visibility("hidden")));  /* pla.c */
void pgpio_sent(const void *xfer) __attribute__((visibility("hidden")));   /* pgpio.c */
void pdeep_before(int fd, const void *xfer) __attribute__((visibility("hidden")));    /* pdeep.c */
int pbulk_ioctl(int fd, const void *xfer) __attribute__((visibility("hidden")));     /* pbulk.c */
int pbulk_short(int fd, const void *xfer) __attribute__((visibility("hidden")));     /* pbulk.c */
int pgpio_split(const void *xfer, struct spi_ioc_transfer two[2]) __attribute__((visibility("hidden")));

int ioctl(int fd, unsigned long req, ...)
{
    va_list ap;
    va_start(ap, req);
    void *arg = va_arg(ap, void *);
    va_end(ap);
    if (req == EVIOCGNAME(128)) pspec_keyfd(fd);   /* libanolis asks this of the front panel only */
    if (req == EVIOCGRAB) {
        pspec_keyfd(fd);               /* the front panel: the spectrum mode's keys */
        return 0;
    }
    if (req == SPI_IOC_MESSAGE(1) && arg) pdeep_before(fd, arg);
    if (req == SPI_IOC_MESSAGE(1) && arg && (pbulk_ioctl(fd, arg) || pbulk_short(fd, arg))) {   /* a block read by DMA, a register by hand */
        pgpio_sent(arg); pla_spi(arg);
        return (int)((const struct spi_ioc_transfer *)arg)->len;
    }
    struct spi_ioc_transfer two[2];
    long r;
    if (req == SPI_IOC_MESSAGE(1) && arg && pgpio_split(arg, two))   /* an FPGA register read */
        r = syscall(SYS_ioctl, fd, SPI_IOC_MESSAGE(2), two);
    else
        r = syscall(SYS_ioctl, fd, req, arg);
    if (req == SPI_IOC_MESSAGE(1) && r >= 0) { pgpio_sent(arg); pla_spi(arg); }
    return r;
}
