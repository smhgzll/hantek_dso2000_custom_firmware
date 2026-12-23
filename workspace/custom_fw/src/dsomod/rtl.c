/* rtl.c - an RTL-SDR stick over Linux' usbfs (rtl.h, docs/RTLSDR.md).
 *
 * The register writes, their order, the filter and the list of sticks are
 * from rtl-sdr's librtlsdr.c, Copyright (C) 2012-2014 Steve Markgraf, Dimitri
 * Stolnikov and others, GPL-2.0-or-later; the tuner's part is its file
 * tuner_r82xx.c, unmodified (../rtlsdr). Without libusb: the few calls it is
 * used for are ioctls of the device's node.
 *
 * The stick sends its pairs by itself, 512 bytes a packet, and keeps next to
 * nothing: packets that are not asked for in time are lost, and nothing in
 * the stream says so. So a second's worth of transfers waits in the kernel,
 * and whoever reads compares the count with the clock. */
#define _GNU_SOURCE
#include "rtl.h"
#include "../rtlsdr/tuner_r82xx.h"
#include "../rtlsdr/rtlsdr_i2c.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/usbdevice_fs.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <time.h>
#include <unistd.h>

#define SYS_USB "/sys/bus/usb/devices"
#define XTAL 28800000.0
#define EP_IN 0x81
#define URB_N 16384                      /* bytes of a transfer: more needs memory in one piece that a full scope does not have */
#define URBS_MAX 96

static const uint16_t KNOWN[][2] = {     /* librtlsdr.c, known_devices[] */
    { 0x0bda, 0x2832 }, { 0x0bda, 0x2838 }, { 0x0413, 0x6680 }, { 0x0413, 0x6f0f }, { 0x0458, 0x707f }, { 0x0ccd, 0x00a9 }, { 0x0ccd, 0x00b3 },
    { 0x0ccd, 0x00b4 }, { 0x0ccd, 0x00b5 }, { 0x0ccd, 0x00b7 }, { 0x0ccd, 0x00b8 }, { 0x0ccd, 0x00b9 }, { 0x0ccd, 0x00c0 }, { 0x0ccd, 0x00c6 },
    { 0x0ccd, 0x00d3 }, { 0x0ccd, 0x00d7 }, { 0x0ccd, 0x00e0 }, { 0x1554, 0x5020 }, { 0x15f4, 0x0131 }, { 0x15f4, 0x0133 }, { 0x185b, 0x0620 },
    { 0x185b, 0x0650 }, { 0x185b, 0x0680 }, { 0x1b80, 0xd393 }, { 0x1b80, 0xd394 }, { 0x1b80, 0xd395 }, { 0x1b80, 0xd397 }, { 0x1b80, 0xd398 },
    { 0x1b80, 0xd39d }, { 0x1b80, 0xd3a4 }, { 0x1b80, 0xd3a8 }, { 0x1b80, 0xd3af }, { 0x1b80, 0xd3b0 }, { 0x1d19, 0x1101 }, { 0x1d19, 0x1102 },
    { 0x1d19, 0x1103 }, { 0x1d19, 0x1104 }, { 0x1f4d, 0xa803 }, { 0x1f4d, 0xb803 }, { 0x1f4d, 0xc803 }, { 0x1f4d, 0xd286 }, { 0x1f4d, 0xd803 },
};
const int rtl_gains[RTL_GAINS] = { 0, 9, 14, 27, 37, 77, 87, 125, 144, 157, 166, 197, 207, 229, 254, 280, 297, 328, 338, 364, 372, 386, 402, 421, 434, 439, 445, 480, 496 };

enum { DEMODB, USBB, SYSB, TUNB, ROMB, IRB, IICB };
enum { USB_SYSCTL = 0x2000, USB_EPA_CTL = 0x2148, USB_EPA_MAXPKT = 0x2158, DEMOD_CTL = 0x3000, GPO = 0x3001, GPOE = 0x3003, GPD = 0x3004, DEMOD_CTL_1 = 0x300b };

struct rtl {
    int fd, gone;
    char maker[32], product[32];
    int r828, v4, ppm, bad_ctl;
    double fs, f, bw, xtal, txtal;       /* xtal: the RTL2832's, with ppm; txtal: the tuner's, without */
    struct r82xx_config cfg;
    struct r82xx_priv tun;
    struct usbdevfs_urb *urb[URBS_MAX];
    int nurb, use, next, head, running;  /* how many there are, take part, will at the next start; the next to come back; on the way */
    int on, want, depth;                 /* the stream runs; it should; inside of so many enter() */
    int tries;
    unsigned cmds, again, failed; int ctl_err;
    struct usbdevfs_urb *have; int at;   /* one that is being read, from this byte on */
    rtl_count_t n;
};

/* ------------------------------------------------------------ the device */
static int attr(const char *dev, const char *name, char *out, size_t n)
{
    char p[160];
    snprintf(p, sizeof p, SYS_USB "/%s/%s", dev, name);
    int f = open(p, O_RDONLY | O_CLOEXEC);
    ssize_t k = f < 0 ? -1 : read(f, out, n - 1);
    if (f >= 0) close(f);
    if (k < 0) k = 0;
    while (k > 0 && (out[k - 1] == '\n' || out[k - 1] == ' ')) k--;
    out[k] = 0;
    return k ? 0 : -1;
}

/* its folder in sysfs; vid, pid */
static int device(char *dev, size_t n, uint16_t id[2])
{
    DIR *d = opendir(SYS_USB);
    struct dirent *e;
    int hit = 0;
    while (d && !hit && (e = readdir(d))) {
        char v[16], p[16];
        if (e->d_name[0] == '.' || strchr(e->d_name, ':') || attr(e->d_name, "idVendor", v, sizeof v) || attr(e->d_name, "idProduct", p, sizeof p)) continue;
        id[0] = (uint16_t)strtoul(v, NULL, 16); id[1] = (uint16_t)strtoul(p, NULL, 16);
        for (size_t i = 0; i < sizeof KNOWN / sizeof *KNOWN; i++) hit |= KNOWN[i][0] == id[0] && KNOWN[i][1] == id[1];
        if (hit) snprintf(dev, n, "%.*s", (int)n - 1, e->d_name);
    }
    if (d) closedir(d);
    return hit;
}

int rtl_find(char *name, size_t n)
{
    char dev[64], p[32];
    uint16_t id[2];
    if (!device(dev, sizeof dev, id)) return 0;
    attr(dev, "product", p, sizeof p);
    if (name) snprintf(name, n, "%04x:%04x %s", id[0], id[1], p);
    return 1;
}

static int node(const char *dev)
{
    char v[16], p[64];
    attr(dev, "busnum", v, sizeof v); int bus = atoi(v);
    attr(dev, "devnum", v, sizeof v); int num = atoi(v);
    snprintf(p, sizeof p, "/dev/bus/usb/%03d/%03d", bus, num);
    int fd = open(p, O_RDWR | O_CLOEXEC);
    if (fd >= 0 || errno != ENOENT) return fd;
    snprintf(p, sizeof p, "/tmp/dsomod-rtl.%d", (int)getpid());      /* (the scope's mdev does not make them) */
    unlink(p);
    if (mknod(p, S_IFCHR | 0600, makedev(189, (bus - 1) * 128 + num - 1))) return -1;
    fd = open(p, O_RDWR | O_CLOEXEC);
    unlink(p);
    return fd;
}

/* ------------------------------------------------------------ registers */
static int ctl(rtl_t *r, int in, uint16_t val, uint16_t idx, void *b, int n)
{
    struct usbdevfs_ctrltransfer c = { .bRequestType = in ? 0xc0 : 0x40, .bRequest = 0, .wValue = val, .wIndex = idx, .wLength = (uint16_t)n, .timeout = 300, .data = b };
    int k;
    for (int i = 0; ; i++) {                                             /* (every one of them may be given twice) */
        r->cmds++;
        if ((k = ioctl(r->fd, USBDEVFS_CONTROL, &c)) >= 0) return k;
        if (errno == ENODEV || errno == ESHUTDOWN) { r->gone = 1; break; }
        r->ctl_err = errno;
        if (i >= r->tries) break;
        r->again++;
        usleep(1000);
    }
    r->bad_ctl++; r->failed++;
    return k;
}

/* On a real scope (2026-12-23) about every third command failed, with a stall or without an answer, while transfers for the
 * samples were on the way, and none without them; a PC's USB port does not mind. So a setting is changed with the stream
 * stopped: enter() stops it, leave() has it go on. The samples of that time are missing */
static int go(rtl_t *r);
static void hush(rtl_t *r)
{
    if (!r->on) return;
    r->on = 0;
    /* the last one first: otherwise the controller starts each of them, just to stop it */
    for (int i = r->use; !r->gone && i-- > 0; ) ioctl(r->fd, USBDEVFS_DISCARDURB, r->urb[(r->head + i) % r->use]);
    for (int k = 0; r->running > 0 && k < 800; ) {
        struct usbdevfs_urb *u;
        if (ioctl(r->fd, USBDEVFS_REAPURBNDELAY, &u) == 0) { r->running--; continue; }
        if (errno != EAGAIN) break;
        usleep(500); k++;
    }
    if (r->running > 0) r->gone = 1;                                     /* (never seen) */
    r->have = NULL;
}
static void enter(rtl_t *r) { if (!r->depth++) hush(r); }
static int leave(rtl_t *r) { return --r->depth || !r->want ? 0 : go(r); }
void rtl_quiet(rtl_t *r) { hush(r); }

static int wr(rtl_t *r, int block, uint16_t a, uint16_t v, int n)
{
    uint8_t b[2] = { (uint8_t)(n == 1 ? v : v >> 8), (uint8_t)v };
    return ctl(r, 0, a, (uint16_t)(block << 8 | 0x10), b, n) == n ? 0 : -1;
}

static uint8_t rd(rtl_t *r, int block, uint16_t a)
{
    uint8_t b = 0;
    ctl(r, 1, a, (uint16_t)(block << 8), &b, 1);
    return b;
}

static int dem(rtl_t *r, int page, uint16_t a, uint16_t v, int n)        /* the demodulator's */
{
    uint8_t b[2] = { (uint8_t)(n == 1 ? v : v >> 8), (uint8_t)v }, t[2];
    int k = ctl(r, 0, (uint16_t)(a << 8 | 0x20), (uint16_t)(0x10 | page), b, n);
    ctl(r, 1, 0x01 << 8 | 0x20, 0x0a, t, 1);
    return k == n ? 0 : -1;
}

static void repeater(rtl_t *r, int on) { dem(r, 1, 0x01, on ? 0x18 : 0x10, 1); }          /* the way to the tuner */

/* what tuner_r82xx.c calls */
int rtlsdr_i2c_write_fn(void *dev, uint8_t addr, uint8_t *b, int n) { return ctl(dev, 0, addr, IICB << 8 | 0x10, b, n); }
int rtlsdr_i2c_read_fn(void *dev, uint8_t addr, uint8_t *b, int n) { return ctl(dev, 1, addr, IICB << 8, b, n); }
uint32_t rtlsdr_get_tuner_clock(void *dev) { rtl_t *r = dev; return (uint32_t)(r->txtal * (1 + r->ppm * 1e-6)); }
int rtlsdr_check_dongle_model(void *dev, char *maker, char *product) { rtl_t *r = dev; return !strcmp(r->maker, maker) && !strcmp(r->product, product); }
int rtlsdr_set_bias_tee_gpio(void *dev, int gpio, int on)
{
    rtl_t *r = dev;
    uint8_t m = (uint8_t)(1 << gpio);
    wr(r, SYSB, GPD, rd(r, SYSB, GPD) & (uint8_t)~m, 1);
    wr(r, SYSB, GPOE, rd(r, SYSB, GPOE) | m, 1);
    uint8_t v = rd(r, SYSB, GPO);
    return wr(r, SYSB, GPO, on ? v | m : v & (uint8_t)~m, 1);
}

static uint8_t probe(rtl_t *r, uint8_t addr)
{
    uint8_t reg = R82XX_CHECK_ADDR, v = 0;
    rtlsdr_i2c_write_fn(r, addr, &reg, 1);
    rtlsdr_i2c_read_fn(r, addr, &v, 1);
    return v;
}

static void baseband(rtl_t *r)           /* rtlsdr_init_baseband() */
{
    static const int FIR[16] = { -54, -36, -41, -40, -32, -14, 14, 53, 101, 156, 215, 273, 327, 372, 404, 421 };
    uint8_t f[20];
    wr(r, USBB, USB_SYSCTL, 0x09, 1); wr(r, USBB, USB_EPA_MAXPKT, 0x0002, 2); wr(r, USBB, USB_EPA_CTL, 0x1002, 2);
    wr(r, SYSB, DEMOD_CTL_1, 0x22, 1); wr(r, SYSB, DEMOD_CTL, 0xe8, 1);
    dem(r, 1, 0x01, 0x14, 1); dem(r, 1, 0x01, 0x10, 1);                  /* reset */
    dem(r, 1, 0x15, 0x00, 1); dem(r, 1, 0x16, 0x0000, 2);
    for (uint16_t i = 0; i < 6; i++) dem(r, 1, 0x16 + i, 0, 1);
    for (int i = 0; i < 8; i++) f[i] = (uint8_t)FIR[i];                  /* 8 numbers of 8 bits, 8 of 12 */
    for (int i = 0; i < 8; i += 2) { int a = FIR[8 + i], b = FIR[9 + i], k = 8 + i * 3 / 2; f[k] = (uint8_t)(a >> 4); f[k + 1] = (uint8_t)(a << 4 | (b >> 8 & 15)); f[k + 2] = (uint8_t)b; }
    for (uint16_t i = 0; i < 20; i++) dem(r, 1, 0x1c + i, f[i], 1);
    dem(r, 0, 0x19, 0x05, 1);                                            /* pairs, not television */
    dem(r, 1, 0x93, 0xf0, 1); dem(r, 1, 0x94, 0x0f, 1);
    dem(r, 1, 0x11, 0x00, 1); dem(r, 1, 0x04, 0x00, 1); dem(r, 0, 0x61, 0x60, 1); dem(r, 0, 0x06, 0x80, 1);
    dem(r, 1, 0xb1, 0x1b, 1); dem(r, 0, 0x0d, 0x83, 1);
}

static int if_freq(rtl_t *r, double f)
{
    int32_t v = -(int32_t)(uint32_t)(f * 4194304.0 / r->xtal);
    return dem(r, 1, 0x19, v >> 16 & 0x3f, 1) | dem(r, 1, 0x1a, v >> 8 & 0xff, 1) | dem(r, 1, 0x1b, v & 0xff, 1);
}

/* ------------------------------------------------------------- settings */
int rtl_freq(rtl_t *r, double f)
{
    if (!(f >= RTL_LO - 1e6 && f <= RTL_HI)) return -1;
    enter(r);
    repeater(r, 1);
    int k = r82xx_set_freq(&r->tun, (uint32_t)lrint(f));
    repeater(r, 0);
    r->f = k ? 0 : f;
    return leave(r) || k ? -1 : 0;
}

static int corr(rtl_t *r)
{
    int o = (int)(-r->ppm * 16777216.0 / 1e6);
    return dem(r, 1, 0x3f, o & 0xff, 1) | dem(r, 1, 0x3e, o >> 8 & 0x3f, 1);
}

static int filter(rtl_t *r)
{
    repeater(r, 1);
    int k = r82xx_set_bandwidth(&r->tun, (int)(r->bw > 0 ? r->bw : r->fs), (uint32_t)r->fs);     /* and says where its middle is then */
    repeater(r, 0);
    return k < 0 ? -1 : if_freq(r, k);
}

double rtl_rate(rtl_t *r, double fs, double bw)
{
    if (!(fs > 225000 && fs <= 3200000) || (fs > 300000 && fs <= 900000)) return 0;
    uint32_t q = (uint32_t)(XTAL * 4194304.0 / fs) & 0x0ffffffc;
    r->fs = XTAL * 4194304.0 / (q | (q & 0x08000000) << 1);
    r->bw = bw;
    enter(r);
    int k = filter(r);
    k |= dem(r, 1, 0x9f, q >> 16, 2) | dem(r, 1, 0xa1, q & 0xffff, 2) | corr(r);
    k |= dem(r, 1, 0x01, 0x14, 1) | dem(r, 1, 0x01, 0x10, 1);
    if (r->f > 0) k |= rtl_freq(r, r->f);
    return leave(r) || k ? 0 : r->fs;
}

int rtl_locked(const rtl_t *r) { return r->tun.has_lock; }

int rtl_ppm(rtl_t *r, int ppm)
{
    r->ppm = ppm;
    r->xtal = XTAL * (1 + ppm * 1e-6);
    r->cfg.xtal = rtlsdr_get_tuner_clock(r);
    enter(r);
    int k = r->fs > 0 ? corr(r) | filter(r) : 0;
    if (r->f > 0) k |= rtl_freq(r, r->f);
    return leave(r) || k ? -1 : 0;
}

int rtl_gain(rtl_t *r, int tenths)
{
    enter(r);
    repeater(r, 1);
    int k = r82xx_set_gain(&r->tun, tenths >= 0, tenths < 0 ? 0 : tenths);
    repeater(r, 0);
    return leave(r) || k < 0 ? -1 : 0;
}

/* n commands, with the samples on the way as they are now and none given twice: how many failed (dsomod rtl test) */
int rtl_poke(rtl_t *r, int n, int *done)
{
    const int tries = r->tries;
    const unsigned f0 = r->failed;
    int slow = 0;
    uint8_t v = rd(r, SYSB, GPD);
    r->tries = 0;
    for (*done = 0; *done < n && slow < 5 && !r->gone; ++*done) {
        const unsigned f = r->failed;
        if (*done & 1) wr(r, SYSB, GPD, v, 1); else rd(r, SYSB, GPD);
        slow += r->failed != f && r->ctl_err == ETIMEDOUT;
    }
    r->tries = tries;
    return (int)(r->failed - f0);
}

const char *rtl_tuner(const rtl_t *r) { return r->v4 ? "R828D (Blog V4)" : r->r828 ? "R828D" : "R820T"; }

rtl_t *rtl_open(char *err, size_t n)
{
    char dev[64];
    uint16_t id[2];
    unsigned ifc = 0;
    if (!device(dev, sizeof dev, id)) { snprintf(err, n, "No RTL-SDR stick at the USB port"); return NULL; }
    rtl_t *r = calloc(1, sizeof *r);
    if (!r) { snprintf(err, n, "Not enough memory"); return NULL; }
    attr(dev, "manufacturer", r->maker, sizeof r->maker);
    attr(dev, "product", r->product, sizeof r->product);
    if ((r->fd = node(dev)) < 0) { snprintf(err, n, "The RTL-SDR stick cannot be opened (%s)", strerror(errno)); free(r); return NULL; }
    if (ioctl(r->fd, USBDEVFS_CLAIMINTERFACE, &ifc)) {                   /* (a PC's kernel takes it for a television receiver) */
        struct usbdevfs_ioctl dc = { .ifno = 0, .ioctl_code = USBDEVFS_DISCONNECT, .data = NULL };
        struct usbdevfs_getdriver by = { .interface = 0 };
        const int used = !ioctl(r->fd, USBDEVFS_GETDRIVER, &by) && !strcmp(by.driver, "usbfs");      /* by a program: it is not taken away from that */
        if (!used) ioctl(r->fd, USBDEVFS_IOCTL, &dc);
        if (used || ioctl(r->fd, USBDEVFS_CLAIMINTERFACE, &ifc)) { snprintf(err, n, "Another program uses the RTL-SDR stick"); close(r->fd); free(r); return NULL; }
    }
    r->xtal = r->txtal = XTAL;
    r->tries = 2;
    if (wr(r, USBB, USB_SYSCTL, 0x09, 1)) { ioctl(r->fd, USBDEVFS_RESET, NULL); ioctl(r->fd, USBDEVFS_CLAIMINTERFACE, &ifc); }
    r->bad_ctl = 0;
    baseband(r);
    if (r->gone || r->bad_ctl > 8) { snprintf(err, n, "The RTL-SDR stick does not answer"); rtl_close(r); return NULL; }
    repeater(r, 1);
    uint8_t a = R820T_I2C_ADDR;
    if (probe(r, a) != R82XX_CHECK_VAL) {
        a = R828D_I2C_ADDR; r->r828 = 1;
        if (probe(r, a) != R82XX_CHECK_VAL) {
            repeater(r, 0);
            snprintf(err, n, "This stick has a tuner that dsomod does not know (R820T, R820T2 and R828D work)");
            rtl_close(r);
            return NULL;
        }
        r->v4 = rtlsdr_check_dongle_model(r, "RTLSDRBlog", "Blog V4");
        if (!r->v4) r->txtal = R828D_XTAL_FREQ;
    }
    r->cfg.i2c_addr = a; r->cfg.xtal = rtlsdr_get_tuner_clock(r); r->cfg.rafael_chip = r->r828 ? CHIP_R828D : CHIP_R820T; r->cfg.max_i2c_msg_len = 8;
    r->tun.cfg = &r->cfg; r->tun.rtl_dev = r;
    dem(r, 1, 0xb1, 0x1a, 1);                                            /* the tuner gives an intermediate frequency, at one input */
    dem(r, 0, 0x08, 0x4d, 1);
    if_freq(r, R82XX_IF_FREQ);
    dem(r, 1, 0x15, 0x01, 1);
    int k = r82xx_init(&r->tun);
    repeater(r, 0);
    if (k < 0) { snprintf(err, n, "The stick's tuner does not start"); rtl_close(r); return NULL; }
    return r;
}

void rtl_close(rtl_t *r)
{
    unsigned ifc = 0;
    if (!r) return;
    rtl_stop(r);
    if (!r->gone) {
        if (r->tun.cfg) { repeater(r, 1); r82xx_standby(&r->tun); repeater(r, 0); }
        wr(r, SYSB, DEMOD_CTL, 0x20, 1);
        ioctl(r->fd, USBDEVFS_RELEASEINTERFACE, &ifc);
        struct usbdevfs_ioctl cn = { .ifno = 0, .ioctl_code = USBDEVFS_CONNECT, .data = NULL };     /* a PC's driver has it back */
        ioctl(r->fd, USBDEVFS_IOCTL, &cn);
    }
    close(r->fd);
    free(r);
}

/* ----------------------------------------------------------- the stream */
static int go(rtl_t *r)
{
    unsigned ep = EP_IN;
    int k = wr(r, USBB, USB_EPA_CTL, 0x1002, 2) | wr(r, USBB, USB_EPA_CTL, 0x0000, 2);     /* what it holds is dropped */
    ioctl(r->fd, USBDEVFS_CLEAR_HALT, &ep);
    r->use = r->next;
    r->head = r->running = 0;
    r->on = 1;
    while (r->running < r->use) {
        struct usbdevfs_urb *u = r->urb[r->running];
        u->actual_length = 0; u->status = 0;
        if (ioctl(r->fd, USBDEVFS_SUBMITURB, u)) { r->n.last_err = errno; if (errno == ENODEV) r->gone = 1; r->use = r->running; break; }
        r->running++;
    }
    if (!k && r->running >= 4) return 0;
    if (r->use) hush(r); else r->on = 0;
    return -1;
}

static int blocks(const rtl_t *r, int ms) { int n = (int)ceil(r->fs * 2 * ms / 1000 / URB_N) + 1; return n < 4 ? 4 : n > URBS_MAX ? URBS_MAX : n; }

void rtl_hold(rtl_t *r, int ms) { int n = blocks(r, ms); r->next = n < r->nurb ? n : r->nurb; }

int rtl_start(rtl_t *r, int ms)
{
    rtl_stop(r);
    const int n = blocks(r, ms);
    memset(&r->n, 0, sizeof r->n);
    for (r->nurb = 0; r->nurb < n; r->nurb++) {
        struct usbdevfs_urb *u = calloc(1, sizeof *u);
        if (!u || !(u->buffer = malloc(URB_N))) { free(u); break; }
        u->type = USBDEVFS_URB_TYPE_BULK; u->endpoint = EP_IN; u->buffer_length = URB_N;
        r->urb[r->nurb] = u;
    }
    r->next = r->nurb;
    r->want = 1;
    if (!go(r)) return 0;
    rtl_stop(r);
    return -1;
}

void rtl_stop(rtl_t *r)
{
    r->want = 0;
    if (!r->nurb) return;
    hush(r);
    if (!r->gone) wr(r, USBB, USB_EPA_CTL, 0x1002, 2);
    for (int i = 0; i < r->nurb; i++) { free(r->urb[i]->buffer); free(r->urb[i]); }      /* (the kernel writes to them only when they are asked for) */
    r->nurb = r->use = r->next = r->running = 0;
}

int rtl_read(rtl_t *r, uint8_t *b, int max)
{
    int got = 0;
    if (r->gone) return -1;
    if (!r->on) return 0;
    while (got < max) {
        if (!r->have) {
            struct usbdevfs_urb *u;
            if (ioctl(r->fd, USBDEVFS_REAPURBNDELAY, &u)) {
                if (errno == ENODEV) r->gone = 1;
                break;
            }
            r->running--;
            for (int i = 0; i < r->use; i++) if (r->urb[(r->head + i) % r->use] == u) { r->head = (r->head + i + 1) % r->use; break; }      /* (the first one) */
            r->at = 0;
            r->have = u;
            if (u->status) { r->n.bad++; r->n.last_err = -u->status; if (u->status == -ENODEV || u->status == -ESHUTDOWN) r->gone = 1; }
        }
        int n = r->have->actual_length - r->at;
        if (n > max - got) n = max - got;
        if (n > 0) { memcpy(b + got, (uint8_t *)r->have->buffer + r->at, (size_t)n); got += n; r->at += n; r->n.bytes += (unsigned)n; }
        if (r->at < r->have->actual_length) break;
        struct usbdevfs_urb *u = r->have;
        r->have = NULL;
        u->actual_length = 0; u->status = 0;
        if (r->gone) break;
        if (ioctl(r->fd, USBDEVFS_SUBMITURB, u) == 0) r->running++; else { r->n.last_err = errno; if (errno == ENODEV) r->gone = 1; }
    }
    return got || !(r->gone || !r->running) ? got : -1;
}

int rtl_fd(const rtl_t *r) { return r->fd; }
void rtl_counts(rtl_t *r, rtl_count_t *c) { *c = r->n; c->waiting = r->running; c->room = r->use; c->block = URB_N; c->cmds = r->cmds; c->again = r->again; c->failed = r->failed; c->ctl_err = r->ctl_err; }
