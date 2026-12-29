/* dsomod la: USB logic analyzers with the Cypress FX2 (CY7C68013A) on the
 * scope's front USB port, with sigrok's open fx2lafw firmware.
 *
 *   dsomod la                       list the analyzers that are plugged in
 *   dsomod la screen                the analyzer on the LCD (la_ui.c; phoenix's
 *                                   Decode menu opens it)
 *   dsomod la capture [options]     capture D0..D7
 *       -r RATE      samples per second: 20k .. 24M (default 1M)
 *       -n SAMPLES   how many (default 1M; k and M suffixes)
 *       -t TRIGGER   e.g. "0r" (D0 rising), "2f,3=1" (D2 falling while D3
 *                    is high); per channel: r rise, f fall, e either edge,
 *                    0 / 1 level. Several conditions must all hold.
 *       -p PERCENT   samples before the trigger (default 10)
 *       -w SECONDS   wait this long for the trigger (default 10, 0 = forever)
 *       -o FILE      .sr (sigrok/PulseView), .vcd, .csv or raw .bin; "-" =
 *                    raw samples to stdout
 *       --usb        dsomod_la_NNN.sr on the USB stick
 *       -q           no summary
 *   dsomod la speed [-n SAMPLES] [-s SECONDS]   the highest rate that loses nothing
 *   dsomod la settings | la set KEY VALUE       how the analyzer is read (la.conf)
 *   dsomod la decode FILE ...       UART, I2C, SPI (la_decode.c)
 *   dsomod la lanes 0|1|status|set  D0..D7 in phoenix's wave area (la_lanes.c)
 *     Exit status 0, 1 error (also: no trigger, read too slowly), 2 usage.
 *
 * How: the analyzers have no firmware of their own. A bare FX2 (04b4:8613)
 * or a "Saleae Logic" clone (0925:3881) gets fx2lafw over vendor request
 * 0xA0 (the FX2's built-in loader), then disconnects and comes back as
 * "sigrok fx2lafw". Its commands (as in libsigrok's fx2lafw driver): 0xB0
 * version, 0xB2 chip revision, 0xB1 start {flags, delay}; the samples then
 * stream on bulk endpoint 0x82 until the next start. Everything goes
 * through Linux usbfs (/dev/bus/usb), no libusb.
 *
 * Two others stream the same bytes and are EXPERIMENTAL: the Kingst LA1010
 * (la_kingst.h) and the Sipeed SLogic8 U2 (la_slogic.h; works on a user's scope;
 * needs no firmware file).
 *
 * The analyzer cannot pause. If the scope reads more slowly than the sample
 * rate, the FX2's FIFO (2 KB) fills, and fx2lafw's GPIF waveform then ends
 * the acquisition and resets the FIFO: no more samples come, and the ones
 * before have no gap. dsomod la notices the silence and says that the
 * rate was too high. (The same stop ends the stream after each capture, so
 * the next one starts clean.) On a user's DSO2D15 with 0.20.0 an FX2 and an
 * SLogic8 U2 worked up to 2 MHz. What keeps the reading going while the scope is
 * busy: la_read.h.
 *
 * Kingst LA1010 (77a1:01a2), EXPERIMENTAL, not tried on a real one: Kingst's
 * FX2 firmware and FPGA file, which the user copies from a USB stick
 * (la_kingst_import into /etc/dsomod/kingst), then D0..D7 streamed on 0x86
 * and turned into the same one byte a sample (la_kingst.h).
 */
#include "dsomod.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <time.h>
#include <unistd.h>
#include <linux/usbdevice_fs.h>
#include "kvis.h"
#include "la_kingst.h"
#include "la_read.h"
#include "la_slogic.h"

#define SYS_USB       "/sys/bus/usb/devices"
#define FW_DIR        SHARE_DIR "/fx2lafw"
#define LA_TMP        "/tmp/dsomod-la"
#define FX2_CPUCS     0xe600
#define CMD_GET_FW_VERSION    0xb0
#define CMD_START             0xb1
#define CMD_GET_REVID_VERSION 0xb2
#define START_CLK_48MHZ       (1 << 6)
#define MAX_SAMPLE_DELAY      (6 * 256)
#define LA_EP_IN      0x82
#define KINGST_DIR    CONF_DIR "/kingst"

static const struct {
    uint16_t vid, pid;
    const char *fw, *name;
    int kind;
} models[] = {
    { 0x0925, 0x3881, "fx2lafw-saleae-logic.fw",   "Saleae Logic or clone", LA_FX2 },
    { 0x04b4, 0x8613, "fx2lafw-cypress-fx2.fw",    "Cypress FX2 board", LA_FX2 },
    { 0x1d50, 0x608c, "fx2lafw-sigrok-fx2-8ch.fw", "sigrok FX2 LA (8ch)", LA_FX2 },
    { 0x08a9, 0x0014, "fx2lafw-cwav-usbeeax.fw",   "USBee AX or clone", LA_FX2 },
    { KINGST_VID, KINGST_PID, KINGST_FW_FILE,      "Kingst LA (experimental)", LA_KINGST },
    { SLOGIC_VID, SLOGIC_PID, "",                  "Sipeed SLogic8 U2 (experimental)", LA_SLOGIC },
    { SLOGIC_VID, SLOGIC_PID_OLD, "",              "Sipeed SLogic Combo 8 (experimental)", LA_SLOGIC },
};

const uint32_t la_rates[] = {
    20000, 25000, 50000, 100000, 200000, 250000, 500000, 1000000, 2000000,
    3000000, 4000000, 6000000, 8000000, 12000000, 16000000, 24000000,
};
const int la_nrates = sizeof la_rates / sizeof la_rates[0];

static int sysattr(const char *dev, const char *attr, char *out, size_t n)
{
    char p[160];
    snprintf(p, sizeof p, SYS_USB "/%s/%s", dev, attr);
    int r = read_file(p, out, n);
    if (r < 0) { out[0] = 0; return -1; }
    while (r > 0 && (out[r - 1] == '\n' || out[r - 1] == ' ')) out[--r] = 0;
    return 0;
}

static int model_of(uint16_t vid, uint16_t pid)
{
    for (size_t i = 0; i < sizeof models / sizeof models[0]; i++)
        if (models[i].vid == vid && models[i].pid == pid) return (int)i;
    return -1;
}

/* the device descriptor's iProduct index (Kingst's firmware: 2), -1 unknown */
static int iproduct_of(const char *dev)
{
    char p[160];
    uint8_t b[18];
    snprintf(p, sizeof p, SYS_USB "/%s/descriptors", dev);
    int f = open(p, O_RDONLY | O_CLOEXEC);
    if (f < 0) return -1;
    ssize_t r = read(f, b, sizeof b);
    close(f);
    return r == (ssize_t)sizeof b ? b[15] : -1;
}

static int read_dev(const char *name, la_dev_t *d)
{
    char v[64];
    memset(d, 0, sizeof *d);
    if (sysattr(name, "idVendor", v, sizeof v)) return -1;
    d->vid = (uint16_t)strtoul(v, NULL, 16);
    if (sysattr(name, "idProduct", v, sizeof v)) return -1;
    d->pid = (uint16_t)strtoul(v, NULL, 16);
    int m = model_of(d->vid, d->pid);
    if (m < 0) return -1;
    snprintf(d->port, sizeof d->port, "%s", name);
    sysattr(name, "busnum", v, sizeof v); d->busnum = atoi(v);
    sysattr(name, "devnum", v, sizeof v); d->devnum = atoi(v);
    sysattr(name, "speed", v, sizeof v);  d->speed = atoi(v);
    char man[32], prod[32];
    sysattr(name, "manufacturer", man, sizeof man);
    sysattr(name, "product", prod, sizeof prod);
    d->kind = models[m].kind;
    d->lafw = d->kind == LA_SLOGIC ? 1                         /* its own, always there */
            : d->kind == LA_KINGST ? iproduct_of(name) == KINGST_IPRODUCT
                        : !strcmp(man, "sigrok") && !strncmp(prod, "fx2lafw", 7);
    d->name = models[m].name;
    d->fw = models[m].fw;
    return 0;
}

int la_find(la_dev_t *list, int max)
{
    DIR *dir = opendir(SYS_USB);
    struct dirent *e;
    int n = 0;
    if (!dir) return 0;
    while ((e = readdir(dir)) && n < max) {
        if (e->d_name[0] == '.' || strchr(e->d_name, ':') || !strncmp(e->d_name, "usb", 3)) continue;
        if (read_dev(e->d_name, &list[n]) == 0) n++;
    }
    closedir(dir);
    return n;
}

const char *la_hint(void)
{
    DIR *dir = opendir(SYS_USB);
    struct dirent *e;
    const char *h = NULL;
    char v[16];
    if (!dir) return NULL;
    while (!h && (e = readdir(dir))) {
        if (e->d_name[0] == '.' || strchr(e->d_name, ':')) continue;
        if (sysattr(e->d_name, "idVendor", v, sizeof v) || strtoul(v, NULL, 16) != SLOGIC_VID) continue;
        if (sysattr(e->d_name, "idProduct", v, sizeof v) == 0) h = slogic_hint((uint16_t)strtoul(v, NULL, 16));
    }
    closedir(dir);
    return h;
}

/* /dev/bus/usb/BBB/DDD, made in /tmp if mdev did not make it */
static int open_node(const la_dev_t *d)
{
    char p[64];
    snprintf(p, sizeof p, "/dev/bus/usb/%03d/%03d", d->busnum, d->devnum);
    int fd = open(p, O_RDWR | O_CLOEXEC);
    if (fd >= 0 || errno != ENOENT) return fd;
    mkdir(LA_TMP, 0700);
    snprintf(p, sizeof p, LA_TMP "/usbdev");
    unlink(p);
    if (mknod(p, S_IFCHR | 0600, makedev(189, (d->busnum - 1) * 128 + d->devnum - 1))) return -1;
    fd = open(p, O_RDWR | O_CLOEXEC);
    unlink(p);
    return fd;
}

static int ctrlx(int fd, uint8_t rt, uint8_t req, uint16_t val, uint16_t idx, void *data, uint16_t len)
{
    struct usbdevfs_ctrltransfer c = {
        .bRequestType = rt, .bRequest = req, .wValue = val, .wIndex = idx,
        .wLength = len, .timeout = 1000, .data = data,
    };
    return ioctl(fd, USBDEVFS_CONTROL, &c);
}

static int ctrl(int fd, uint8_t rt, uint8_t req, uint16_t val, void *data, uint16_t len)
{
    return ctrlx(fd, rt, req, val, 0, data, len);
}

static double now_s(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

/* ------------------------------------------------------- Kingst's files */

/* the user's copies of Kingst's files: /etc/dsomod/kingst, filled from a USB
 * stick (its root or a folder "kingst") by la_kingst_import: out of
 * Kingst's program KingstVIS (kvis.c), or files taken out of it on a PC. The
 * scope has one USB port, so the stick is gone once the analyzer is in. */
static int kingst_wanted(const char *f)
{
    static const char tail[] = "-fpga.bitstream";
    size_t n = strlen(f), t = sizeof tail - 1;
    if (!strcmp(f, KINGST_FW_FILE)) return 1;
    return !strncmp(f, "kingst-la1010", 13) && n > 13 + t && !strcmp(f + n - t, tail);
}

static int copy_in(const char *from, const char *dir, const char *name, char *why, size_t wn)
{
    char to[PATH_MAX], tmp[PATH_MAX];
    struct stat a, b;
    if (stat(from, &a) || !S_ISREG(a.st_mode)) return -1;
    if (a.st_size < 64 || a.st_size > (4 << 20)) { snprintf(why, wn, "%s: %lld bytes, not a Kingst file", name, (long long)a.st_size); return -1; }
    snprintf(to, sizeof to, "%s/%s", dir, name);
    if (!stat(to, &b) && b.st_size == a.st_size) {
        /* the same size: the same file unless its bytes differ */
        FILE *x = fopen(from, "rb"), *y = fopen(to, "rb");
        int same = x && y;
        while (same) {
            uint8_t p[4096], q[4096];
            size_t m = fread(p, 1, sizeof p, x), k = fread(q, 1, sizeof q, y);
            if (m != k || memcmp(p, q, m)) same = 0;
            if (m < sizeof p) break;
        }
        if (x) fclose(x);
        if (y) fclose(y);
        if (same) return 0;
    }
    snprintf(tmp, sizeof tmp, "%s/.%s.new", dir, name);
    FILE *in = fopen(from, "rb"), *out = in ? fopen(tmp, "wb") : NULL;
    int bad = !in || !out;
    while (!bad) {
        uint8_t buf[8192];
        size_t m = fread(buf, 1, sizeof buf, in);
        if (m && fwrite(buf, 1, m, out) != m) bad = 1;
        if (m < sizeof buf) { bad |= ferror(in); break; }
    }
    if (in) fclose(in);
    if (out && fclose(out)) bad = 1;
    if (bad || rename(tmp, to)) { unlink(tmp); snprintf(why, wn, "%s: cannot copy (%s)", name, strerror(errno)); return -1; }
    return 1;
}

/* what is still missing: the firmware, or an FPGA file for every LA1010
 * version (which one this analyzer is shows only when it is plugged in) */
int la_kingst_missing(void)
{
    DIR *d = opendir(KINGST_DIR);
    struct dirent *e;
    int fw = 0, fpga = 0;
    while (d && (e = readdir(d))) {
        if (!strcmp(e->d_name, KINGST_FW_FILE)) fw = 1;
        else if (kingst_wanted(e->d_name)) fpga = 1;
    }
    if (d) closedir(d);
    return !fw || !fpga;
}

/* one thing on the stick: one of Kingst's files ready made, or KingstVIS
 * (the download, the program, or the folder it unpacks to) */
static int import_one(const char *dir, const char *name, int vis, la_tell_t tell, void *ctx, int *seen, char *why, size_t wn)
{
    char lower[NAME_MAX + 1], p[PATH_MAX];
    struct stat st;
    size_t i = 0;
    for (; name[i] && i < sizeof lower - 1; i++) lower[i] = (char)tolower((unsigned char)name[i]);
    lower[i] = 0;
    if (!vis) {
        if (!kingst_wanted(lower)) return 0;
        snprintf(p, sizeof p, "%s/%s", dir, name);
        ++*seen;
        mkdir(KINGST_DIR, 0755);
        int r = copy_in(p, KINGST_DIR, lower, why, wn);
        if (r > 0) klog("la: Kingst file %s copied from the USB stick", lower);
        return r > 0 ? r : 0;
    }
    if (!strstr(lower, "kingstvis") && !strstr(lower, "vis_linux")) return 0;
    snprintf(p, sizeof p, "%s/%s", dir, name);
    if (stat(p, &st)) return 0;
    if (S_ISDIR(st.st_mode)) {
        size_t l = strlen(p);
        snprintf(p + l, sizeof p - l, "/KingstVIS");
        if (stat(p, &st) || !S_ISREG(st.st_mode)) return 0;
    } else if (!S_ISREG(st.st_mode)) return 0;
    char m[160];
    ++*seen;
    mkdir(KINGST_DIR, 0755);
    int r = kvis_extract(p, USB_ROOT, KINGST_DIR, tell, ctx, m, sizeof m);
    if (r > 0) { klog("la: %d Kingst files taken out of %s", r, name); return r; }
    klog("la: %s: %s", name, m);
    snprintf(why, wn, "%s: %s", name, m);
    return 0;
}

int la_kingst_import(la_tell_t tell, void *ctx, char *msg, size_t n)
{
    static const char *const from[] = { USB_ROOT, USB_ROOT "/kingst", USB_ROOT "/Kingst" };
    char m[4096] = "", why[NAME_MAX + 200] = "";
    int got[2] = { 0, 0 }, seen = 0;
    msg[0] = 0;
    if (read_file("/proc/mounts", m, sizeof m) < 0 || !strstr(m, " " USB_ROOT " ")) return 0;
    /* the ready-made files first; KingstVIS only for what is still missing */
    for (int vis = 0; vis < 2; vis++)
        for (size_t k = 0; k < sizeof from / sizeof from[0]; k++) {
            DIR *d = opendir(from[k]);
            struct dirent *e;
            while (d && (e = readdir(d)) && !(vis && !la_kingst_missing()))
                got[vis] += import_one(from[k], e->d_name, vis, tell, ctx, &seen, why, sizeof why);
            if (d) closedir(d);
        }
    int all = got[0] + got[1];
    if (all) sync();
    if (got[1]) snprintf(msg, n, "The LA1010's files are taken out of KingstVIS");
    else if (all) snprintf(msg, n, "%d Kingst file%s copied from the USB stick", all, all == 1 ? "" : "s");
    else if (why[0]) snprintf(msg, n, "%s", why);
    else if (seen) snprintf(msg, n, "The Kingst files on the USB stick are copied already");
    return all;
}

/* path of one of Kingst's files; from the stick (behind a hub) as well, once */
static int kingst_file(const char *name, char *path, size_t n)
{
    static int tried;
    char msg[160];
    snprintf(path, n, KINGST_DIR "/%s", name);
    if (file_exists(path)) return 0;
    if (!tried++) la_kingst_import(NULL, NULL, msg, sizeof msg);
    return file_exists(path) ? 0 : -1;
}

/* load fx2lafw (or Kingst's firmware) and wait for the analyzer to come
 * back with it */
static int load_firmware(la_dev_t *d, char *err, size_t el)
{
    char path[PATH_MAX];
    if (d->kind == LA_KINGST) {
        if (kingst_file(d->fw, path, sizeof path)) {
            snprintf(err, el, "no %s: put KingstVIS for Linux (Kingst's download) on a USB stick and open Decode > "
                     "Logic Analyzer with it", d->fw);
            return -1;
        }
    } else snprintf(path, sizeof path, FW_DIR "/%s", d->fw);
    FILE *f = fopen(path, "rb");
    if (!f) { snprintf(err, el, "no firmware %s", path); return -1; }
    static uint8_t img[16384];
    size_t len = fread(img, 1, sizeof img, f);
    int more = fgetc(f) != EOF;
    fclose(f);
    if (len == 0) { snprintf(err, el, "empty firmware %s", path); return -1; }
    if (more) { snprintf(err, el, "firmware %s is larger than the FX2's 16 KB", path); return -1; }

    int fd = open_node(d);
    if (fd < 0) { snprintf(err, el, "cannot open the USB device: %s", strerror(errno)); return -1; }
    if (d->kind == LA_KINGST) {
        int cfg = 1;                          /* as libsigrok's FX2 loader */
        ioctl(fd, USBDEVFS_SETCONFIGURATION, &cfg);
    }
    uint8_t one = 1, zero = 0;
    int bad = ctrl(fd, 0x40, 0xa0, FX2_CPUCS, &one, 1) != 1;
    for (size_t off = 0; !bad && off < len; off += 4096) {
        uint16_t n = (uint16_t)(len - off < 4096 ? len - off : 4096);
        bad = ctrl(fd, 0x40, 0xa0, (uint16_t)off, img + off, n) != n;
    }
    if (!bad) bad = ctrl(fd, 0x40, 0xa0, FX2_CPUCS, &zero, 1) != 1;
    int e = errno;
    close(fd);
    if (bad) { snprintf(err, el, "firmware upload failed: %s", strerror(e)); return -1; }

    /* the FX2 disconnects and comes back on the same port, with a new address */
    int old = d->devnum;
    char port[sizeof d->port];
    snprintf(port, sizeof port, "%s", d->port);
    double t0 = now_s();
    while (now_s() - t0 < 6.0) {
        usleep(100000);
        la_dev_t n;
        if (read_dev(port, &n) == 0 && n.devnum != old && n.lafw) {
            *d = n;
            usleep(100000);           /* let mdev make the node */
            return 0;
        }
    }
    snprintf(err, el, d->kind == LA_KINGST ? "the analyzer did not come back with Kingst's firmware"
                                : "the analyzer did not come back with fx2lafw");
    return -1;
}

/* sample clock: 48 MHz or 30 MHz, divided by delay + 1 (as libsigrok) */
static int rate_cmd(uint32_t rate, uint8_t cmd[3])
{
    int delay = 0;
    cmd[0] = 0;
    if (rate == 0 || rate > 24000000) return -1;
    if (48000000u % rate == 0) {
        cmd[0] = START_CLK_48MHZ;
        delay = (int)(48000000u / rate) - 1;
        if (delay > MAX_SAMPLE_DELAY) delay = 0;
    }
    if (delay == 0 && 30000000u % rate == 0) {
        cmd[0] = 0;
        delay = (int)(30000000u / rate) - 1;
    }
    if (delay <= 0 || delay > MAX_SAMPLE_DELAY) return -1;
    cmd[1] = (uint8_t)(delay >> 8);
    cmd[2] = (uint8_t)delay;
    return 0;
}

int la_rate_ok(uint32_t rate) { uint8_t c[3]; return rate_cmd(rate, c) == 0; }

/* the LA1010's clock is 800 MHz: rates that divide it (all LA1010 versions) */
static const kingst_model_t *la1010(void)
{
    for (size_t i = 0; i < sizeof kingst_models / sizeof kingst_models[0]; i++)
        if (kingst_models[i].stream_only) return &kingst_models[i];
    return NULL;
}

int la_rate_fits(int kind, uint32_t rate)
{
    if (!la_rate_ok(rate)) return 0;
    if (kind == LA_SLOGIC) return slogic_rate_fits(rate);
    return kind != LA_KINGST || kingst_divider(la1010(), rate) != 0;
}

int la_plugged(void)
{
    la_dev_t d;
    return la_find(&d, 1) == 1 ? d.kind : -1;
}

/* --------------------------------------------------------- SLogic device */

static int slogic_run(int fd, uint32_t wire)
{
    uint8_t cmd[4];
    slogic_start_cmd(wire, cmd);
    return ctrl(fd, 0x40, SLOGIC_CMD_START, 0, cmd, sizeof cmd) == sizeof cmd ? 0 : -1;
}

/* its stop: read until nothing comes (at most 0.3 s) */
static int slogic_drain(int fd)
{
    uint8_t b[4096];                         /* (4 ms at the lowest rate, so 20 ms without an answer are an end) */
    double t0 = now_s();
    while (now_s() - t0 < 0.3) {
        struct usbdevfs_bulktransfer t = { .ep = SLOGIC_EP_DATA, .len = sizeof b, .timeout = 20, .data = b };
        if (ioctl(fd, USBDEVFS_BULK, &t) <= 0) return 0;
    }
    return 1;
}

/* --------------------------------------------------------- Kingst device */

static double kingst_volts(void)
{
    conf_t c = {0};
    conf_load(&c, LA_CONF);
    long mv = conf_int(&c, "KINGST_THRESHOLD_MV", (long)(KINGST_THR_DEFAULT * 1000));
    double v = mv / 1000.0;
    return v < KINGST_THR_MIN ? KINGST_THR_MIN : v > KINGST_THR_MAX ? KINGST_THR_MAX : v;
}

static int kreg_w(int fd, uint8_t reg, uint16_t idx, const void *data, uint16_t len)
{
    return ctrlx(fd, 0x40, KR_FPGA_SPI, reg, idx, (void *)data, len) == len ? 0 : -1;
}

static int kreg_r(int fd, uint8_t reg, void *data, uint16_t len)
{
    return ctrlx(fd, 0xc0, KR_FPGA_SPI, reg, 0, data, len) == len ? 0 : -1;
}

/* the FPGA file over bulk 0x02: its length first, then 4 KB blocks */
static int kingst_bitstream(int fd, const char *path, char *err, size_t el)
{
    FILE *f = fopen(path, "rb");
    if (!f) { snprintf(err, el, "cannot read %s", path); return -1; }
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (size < 1024 || size > (4 << 20)) { fclose(f); snprintf(err, el, "%s: %ld bytes, not an FPGA file", path, size); return -1; }
    uint8_t len[4] = { (uint8_t)size, (uint8_t)(size >> 8), (uint8_t)(size >> 16), (uint8_t)(size >> 24) };
    if (ctrlx(fd, 0x40, KR_FPGA_INIT, 0, 0, len, 4) != 4) {
        fclose(f);
        snprintf(err, el, "the analyzer refused the FPGA file: %s", strerror(errno));
        return -1;
    }
    static uint8_t blk[KINGST_PAD];
    for (long pos = 0; pos < size; pos += KINGST_PAD) {
        long n = size - pos < KINGST_PAD ? size - pos : KINGST_PAD;
        if (fread(blk, 1, (size_t)n, f) != (size_t)n) { fclose(f); snprintf(err, el, "cannot read %s", path); return -1; }
        /* the file's last block, then zeros in a transfer of their own */
        for (int pad = 0; pad < 2 && n; pad++) {
            struct usbdevfs_bulktransfer t = { .ep = KINGST_EP_BITSTREAM, .len = (unsigned)n, .timeout = 1000, .data = blk };
            if (ioctl(fd, USBDEVFS_BULK, &t) != (int)n) {
                fclose(f);
                snprintf(err, el, "FPGA file not sent at byte %ld: %s", pos, strerror(errno));
                return -1;
            }
            n = KINGST_PAD - n;
            memset(blk, 0, sizeof blk);
        }
    }
    fclose(f);
    return 0;
}

/* the analyzer's model, its FPGA running, the rate, the registers set for a
 * stream of D0..D7; *rate becomes the rate used. 0 ok */
static int kingst_prepare(int fd, la_dev_t *d, uint32_t *rate, la_res_t *res,
                          int (*progress)(void *ctx, int phase, uint64_t got), void *ctx,
                          char *err, size_t el)
{
    /* which LA: the "magic" in the EEPROM */
    uint8_t e[8], magic = 0;
    if (ctrlx(fd, 0xc0, KR_EEPROM, 0x08, 0, e, 8) != 8) {
        snprintf(err, el, "cannot read the Kingst analyzer's EEPROM: %s", strerror(errno));
        return -1;
    }
    const kingst_model_t *k = kingst_model(e, &magic);
    if (!k) { snprintf(err, el, "unknown Kingst model (type byte 0x%02x)", magic); return -1; }
    if (!k->stream_only) {
        snprintf(err, el, "Kingst %s: dsomod drives only the LA1010 so far (experimental)", k->name);
        return -1;
    }
    snprintf(res->dev, sizeof res->dev, "Kingst %s (%s) %04x:%04x on %s", k->name, k->stem, d->vid, d->pid, d->port);

    /* the FPGA: configured already (this or an earlier capture), else its file */
    static int ready_bus = -1, ready_dev = -1;
    uint8_t init = 0xff, run[2] = { 0xff, 0xff }, pwm = 0xff;
    int up = ctrlx(fd, 0xc0, KR_FPGA_INIT, 0, 0, &init, 1) == 1 && !kreg_r(fd, KREG_RUN, run, 2) &&
             !kreg_r(fd, KREG_PWM_EN, &pwm, 1) && kingst_fpga_ready(init, (uint16_t)(run[0] | run[1] << 8), pwm);
    if (!up || ready_bus != d->busnum || ready_dev != d->devnum) {
        if (!up) {
            char name[64], path[PATH_MAX];
            snprintf(name, sizeof name, "kingst-%s-fpga.bitstream", k->stem);
            if (kingst_file(name, path, sizeof path)) {
                snprintf(err, el, "no %s: put KingstVIS for Linux (Kingst's download) on a USB stick and open Decode > "
                         "Logic Analyzer with it", name);
                return -1;
            }
            if (progress && progress(ctx, LA_PH_FIRMWARE, 0)) { snprintf(err, el, "cancelled"); return -1; }
            if (kingst_bitstream(fd, path, err, el)) return -1;
            klog("la: %s sent to the Kingst %s", name, k->name);
        }
        /* start the FPGA (also when it was configured before: as libsigrok) */
        uint8_t r = 0xff;
        if (ctrlx(fd, 0xc0, KR_FPGA_INIT, 0, 0, &r, 1) != 1 || r) {
            snprintf(err, el, "the FPGA did not take its file (answer 0x%02x)", r);
            return -1;
        }
        usleep(30000);
        if (ctrlx(fd, 0x40, KR_FPGA_ENABLE, 1, 0, NULL, 0) != 0) {
            snprintf(err, el, "cannot start the FPGA: %s", strerror(errno));
            return -1;
        }
        usleep(40000);
        if (!kreg_r(fd, KREG_RUN, run, 2) && ((run[0] | run[1] << 8) & 0xfff0) != 0x85e0)
            klog("la: Kingst run state 0x%04x, expected 0x85eX", run[0] | run[1] << 8);
        ready_bus = d->busnum;
        ready_dev = d->devnum;
    }

    /* the rate: exact on the 800 MHz clock, else the next lower one of ours */
    unsigned div = kingst_divider(k, *rate);
    if (!div) {
        uint32_t want = *rate;
        *rate = 0;
        for (int i = la_nrates - 1; i >= 0 && !*rate; i--)
            if (la_rates[i] <= want && kingst_divider(k, la_rates[i])) *rate = la_rates[i];
        div = *rate ? kingst_divider(k, *rate) : 0;
        if (!div) { snprintf(err, el, "sample rate %u not possible on the Kingst %s", (unsigned)want, k->name); return -1; }
    }

    /* a stream of D0..D7, the threshold, no hardware trigger */
    uint8_t thr[4], ch[16], smp[16], mode = 1;
    kingst_threshold(kingst_volts(), thr);
    kingst_channels(0xff, ch);
    kingst_sampling(KINGST_SAMPLES_MAX, div, smp);
    if (kreg_w(fd, KREG_RUN, 0, (uint8_t[]){ KRUN_HALT }, 1) || kreg_w(fd, KREG_THRESHOLD, 0, thr, 4) ||
        kreg_w(fd, KREG_CAPT_MODE, 0, &mode, 1) || kreg_w(fd, KREG_TRIGGER, 16, ch, 16) ||
        kreg_w(fd, KREG_SAMPLING, 0, smp, 16)) {
        snprintf(err, el, "cannot set up the Kingst analyzer: %s", strerror(errno));
        return -1;
    }
    return 0;
}

static int kingst_run(int fd, int on)
{
    uint8_t m = on ? KRUN_RUN : KRUN_HALT;
    if (kreg_w(fd, KREG_RUN, 0, &m, 1)) return -1;
    return on ? (ctrlx(fd, 0x40, KR_BULK_START, 0, 0, NULL, 0) == 0 ? 0 : -1) : 0;
}

/* "2r,3=1" or "2r3=1" ... -> masks */
int la_parse_trigger(const char *s, la_trig_t *t)
{
    memset(t, 0, sizeof *t);
    while (s && *s) {
        if (*s == ',' || *s == ' ') { s++; continue; }
        if (*s == 'D' || *s == 'd') s++;
        if (*s < '0' || *s > '7') return -1;
        uint8_t b = (uint8_t)(1u << (*s++ - '0'));
        if (*s == '=' || *s == ':') s++;
        switch (*s++) {
        case '0': t->lvl_mask |= b; break;
        case '1': t->lvl_mask |= b; t->lvl_val |= b; break;
        case 'r': case 'R': t->rise |= b; break;
        case 'f': case 'F': t->fall |= b; break;
        case 'e': case 'E': t->edge |= b; break;
        default: return -1;
        }
    }
    return 0;
}

void la_trigger_text(const la_trig_t *t, char *out, size_t n)
{
    size_t o = 0;
    out[0] = 0;
    for (int c = 0; c < 8 && o + 6 < n; c++) {
        uint8_t b = (uint8_t)(1u << c);
        char k = t->rise & b ? 'r' : t->fall & b ? 'f' : t->edge & b ? 'e' :
                 t->lvl_mask & b ? (t->lvl_val & b ? '1' : '0') : 0;
        if (k) o += (size_t)snprintf(out + o, n - o, "%sD%d%s%c", o ? "," : "", c,
                                     k == '0' || k == '1' ? "=" : "", k);
    }
    if (!o) snprintf(out, n, "none");
}

static int trig_none(const la_trig_t *t)
{
    return !(t->lvl_mask | t->rise | t->fall | t->edge);
}

static inline int trig_hit(const la_trig_t *t, uint8_t prev, uint8_t s)
{
    uint8_t ch = prev ^ s;
    return ((s ^ t->lvl_val) & t->lvl_mask) == 0 &&
           (ch & s & t->rise) == t->rise &&
           (ch & (uint8_t)~s & t->fall) == t->fall &&
           (ch & t->edge) == t->edge;
}

static volatile sig_atomic_t la_stop;
static void on_sig(int s) { (void)s; la_stop = 1; }

/* la.conf's keys for the reading: everybody can turn them ("dsomod la set") */
static const struct { const char *key; size_t at; int def, lo, hi; const char *what; } OPT[] = {
    { "RESERVE_MS", offsetof(la_opt_t, reserve_ms), 0, 0, 1000, "how long the scope may be busy before samples are lost, in ms; 0: as much as fits, 1000 at most" },
    { "PREPARE", offsetof(la_opt_t, prepare), 1, 0, 1, "1: take the memory for the samples before the capture; 0: while it runs (0.20.0 and older)" },
    { "KEEP_FREE_MB", offsetof(la_opt_t, keep_mb), 10, 6, 40, "the memory that the largest Buffer leaves free, in MB" },
    { "AGAIN", offsetof(la_opt_t, again), 0, 0, 5, "without a trigger: start again up to this many times when samples were lost" },
    { "PRIORITY", offsetof(la_opt_t, priority), 1, 0, 1, "1: read the analyzer before the scope's other programs run" },
    { "SLOGIC_GAPS", offsetof(la_opt_t, gaps), 0, 0, 1, "SLogic8 U2: 1: go on when samples are missing; the times after a hole are then wrong" },
};
#define NOPT ((int)(sizeof OPT / sizeof OPT[0]))

void la_options(la_opt_t *o)
{
    conf_t c = {0};
    conf_load(&c, LA_CONF);
    for (int i = 0; i < NOPT; i++) {
        long v = conf_int(&c, OPT[i].key, OPT[i].def);
        *(int *)((char *)o + OPT[i].at) = v < OPT[i].lo || v > OPT[i].hi ? OPT[i].def : (int)v;
    }
}

/* Every page of the samples' memory is touched once, before the analyzer
 * starts. The scope has 55 MB in all: a large buffer makes the kernel throw
 * out what other programs left behind, and that must not happen while the
 * analyzer sends. 0, or progress's no */
static int take_memory(uint8_t *buf, size_t n, int (*progress)(void *, int, uint64_t), void *ctx)
{
    double t = now_s() + 0.25;
    for (size_t i = 0; i < n; i += 4096) {
        ((volatile uint8_t *)buf)[i] = 0;
        if (i & 0xfffff) continue;                           /* every MB */
        if (la_stop) return 1;
        if (progress && now_s() > t) { t = now_s() + 0.25; if (progress(ctx, LA_PH_MEMORY, i)) return 1; }
    }
    return 0;
}

int la_capture(const la_cfg_t *cfg, uint8_t *buf, la_res_t *res,
               int (*progress)(void *ctx, int phase, uint64_t got), void *ctx,
               char *err, size_t el)
{
    la_dev_t devs[4];
    uint8_t cmd[3];
    uint32_t rate = cfg->rate;
    memset(res, 0, sizeof *res);
    if (la_find(devs, 4) < 1) {
        const char *h = la_hint();
        snprintf(err, el, "%s", h ? h : "no logic analyzer (FX2, Kingst LA1010, SLogic8 U2) on the USB port");
        return -1;
    }
    la_dev_t *d = &devs[0];
    const int kingst = d->kind == LA_KINGST, slogic = d->kind == LA_SLOGIC;
    if (!kingst && rate_cmd(rate, cmd)) { snprintf(err, el, "sample rate %u not possible", (unsigned)rate); return -1; }
    if (!d->lafw) {
        if (progress && progress(ctx, LA_PH_FIRMWARE, 0)) { snprintf(err, el, "cancelled"); return -1; }
        if (load_firmware(d, err, el)) return -1;
    }
    snprintf(res->dev, sizeof res->dev, "%s %04x:%04x on %s", d->name, d->vid, d->pid, d->port);
    la_opt_t opt;
    la_options(&opt);
    la_stop = 0;
    if (opt.prepare && !cfg->low && take_memory(buf, cfg->samples, progress, ctx)) { snprintf(err, el, "cancelled"); return -1; }

    int fd = open_node(d);
    if (fd < 0) { snprintf(err, el, "cannot open the analyzer: %s", strerror(errno)); return -1; }
    unsigned ifc = 0;
    if (ioctl(fd, USBDEVFS_CLAIMINTERFACE, &ifc)) {
        struct usbdevfs_ioctl dc = { .ifno = 0, .ioctl_code = USBDEVFS_DISCONNECT, .data = NULL };
        ioctl(fd, USBDEVFS_IOCTL, &dc);
        if (ioctl(fd, USBDEVFS_CLAIMINTERFACE, &ifc)) {
            snprintf(err, el, "the analyzer is in use: %s", strerror(errno));
            close(fd);
            return -1;
        }
    }
    const int prio = getpriority(PRIO_PROCESS, 0), first_in_line = opt.priority && !cfg->low && prio > -8;
    if (first_in_line) setpriority(PRIO_PROCESS, 0, -8);     /* (as the radio) */
    int inflight = 0, rc = -1, nurb = 0, nidle = 0, most = 0;
    size_t turn = 0;                     /* the samples before the trigger went round: the oldest is there */
    struct usbdevfs_urb *idle[LA_URBS_MAX];  /* transfers the kernel had no memory for just now */
    uint8_t *mem = NULL, *conv = NULL;
    struct usbdevfs_urb urb[LA_URBS_MAX];
    kingst_unpack_t ku;
    memset(&ku, 0, sizeof ku);
    uint32_t wire = rate;                /* samples/s on the USB cable */
    unsigned div = 1, skip = 0;          /* SLogic below 1 MHz: one of div is kept */
    int before = 0;                      /* SLogic: the stream of the capture before still runs */
    slogic_gap_t gap = { 0 };
    size_t whole = 0;                    /* samples kept that surely have no gap */
    const int gaps_ok = opt.gaps;
    res->high_speed = d->speed >= 480;
    if (kingst) {
        if (kingst_prepare(fd, d, &rate, res, progress, ctx, err, el)) goto out;
        wire = rate;
    } else if (slogic) {
        rate = slogic_rate(rate, &wire, &div);
        before = slogic_drain(fd);       /* of a capture that was cut short */
    } else {
        uint8_t ver[2] = {0}, revid = 0;
        if (ctrl(fd, 0xc0, CMD_GET_FW_VERSION, 0, ver, 2) != 2 || ver[0] != 1) {
            snprintf(err, el, "unexpected firmware version %u.%u (want fx2lafw 1.x)", ver[0], ver[1]);
            goto out;
        }
        ctrl(fd, 0xc0, CMD_GET_REVID_VERSION, 0, &revid, 1);
        res->fw_major = ver[0]; res->fw_minor = ver[1]; res->revid = revid;
    }
    res->rate = rate;

    /* (the Kingst's stream of 8 channels is one byte a sample too) */
    const la_plan_t plan = la_plan(wire, opt.reserve_ms);
    const size_t usz = plan.size;
    nurb = cfg->low && plan.n > 16 ? 16 : plan.n;
    mem = malloc(usz * (size_t)nurb);
    if (kingst || div > 1) conv = malloc(usz + 16);
    if (!mem || ((kingst || div > 1) && !conv)) { snprintf(err, el, "out of memory"); goto stop; }
    if (kingst && ctrlx(fd, 0x40, KR_BULK_RESET, 0, 0, NULL, 0) != 0) {
        snprintf(err, el, "the Kingst analyzer refused a reset: %s", strerror(errno));
        goto stop;
    }
    memset(urb, 0, sizeof urb);
    /* A start command behind the transfers is carried out only when the old stream has filled them all, up to a second
     * of samples that are not of this capture: so it goes first then */
    if (before && slogic_run(fd, wire)) {
        snprintf(err, el, "start command failed: %s", strerror(errno));
        nurb = 0;
        goto stop;
    }
    for (int i = 0; i < nurb; i++) {
        urb[i].type = USBDEVFS_URB_TYPE_BULK;
        urb[i].endpoint = kingst ? KINGST_EP_DATA : slogic ? SLOGIC_EP_DATA : LA_EP_IN;
        urb[i].buffer = mem + usz * (size_t)i;
        urb[i].buffer_length = (int)usz;
        if (ioctl(fd, USBDEVFS_SUBMITURB, &urb[i])) {
            if (errno == ENOMEM && i >= LA_URBS_MIN) { nurb = i; break; }    /* a smaller reserve, then */
            snprintf(err, el, "USB transfer refused: %s", strerror(errno));
            goto stop;
        }
        inflight++;
    }
    res->held_ms = la_plan_ms(plan, nurb, wire);
    if (kingst ? kingst_run(fd, 1) != 0 : slogic ? !before && slogic_run(fd, wire) != 0 : ctrl(fd, 0x40, CMD_START, 0, cmd, 3) != 3) {
        snprintf(err, el, "start command failed: %s", strerror(errno));
        goto stop;
    }
    /* what lies in the analyzer's own memory may still be of the stream before: these transfers do not count */
    int mixed = before ? 2 : 0;

    const la_trig_t *t = &cfg->trig;
    int trig = !trig_none(t);
    size_t n = cfg->samples, pre = !trig ? 0 : cfg->pre_samples ? cfg->pre_samples :
                                   n * (size_t)cfg->pre_pct / 100;
    if (trig && pre >= n) pre = n - 1;
    int force = 0;                   /* auto: no trigger in auto_ms, the next sample is it */
    size_t have = 0, ring = 0;       /* ring: pre-trigger samples seen (modulo pre) */
    uint64_t seen = 0;
    int triggered = !trig, first = 1;
    uint8_t prev = 0;
    double t0 = now_s(), tfirst = 0, tlast = 0, tnext = t0;
    /* no transfer for this long after the samples started: the FIFO ran
     * over and fx2lafw stopped (4 transfers' time, at least 1 s) */
    double stall = 4.0 * (double)usz / wire;
    if (stall < 1.0) stall = 1.0;
    uint64_t bytes = 0;
    int again = slogic;              /* no samples: the start is sent once more */
    const int gapcheck = slogic && !gaps_ok;
    double settle = 0;               /* > 0: a full capture, but was it whole? until then */
    int open = 0;                    /* the last look left that open */
    int all = 0;                     /* the last round took all transfers */

    while (have < n || settle > 0) {
        struct pollfd pf = { .fd = fd, .events = POLLOUT };
        if (poll(&pf, 1, 200) < 0 && errno != EINTR) { snprintf(err, el, "poll: %s", strerror(errno)); goto stop; }
        double now = now_s();
        if (la_stop) { snprintf(err, el, "cancelled"); goto stop; }
        if (now >= tnext) {
            tnext = now + 0.25;
            int p = progress ? progress(ctx, triggered ? LA_PH_CAPTURE : LA_PH_WAIT, triggered ? have : seen) : 0;
            if (p == LA_ENOUGH && triggered && have > pre + 1) break;
            if (p) { snprintf(err, el, "cancelled"); goto stop; }
        }
        if (!triggered && cfg->auto_ms > 0 && (now - t0) * 1000 > cfg->auto_ms) force = 1;
        if (!triggered && cfg->timeout_s > 0 && now - t0 > cfg->timeout_s) {
            snprintf(err, el, "no trigger within %d s", cfg->timeout_s);
            rc = 1;
            goto stop;
        }
        /* at most one round of transfers per pass: with samples always
         * waiting, the checks above must still run (timeout, Ctrl-C) */
        struct usbdevfs_urb *u;
        uint64_t was = bytes;
        const size_t had = have;
        double treap = now;          /* when the last transfer was taken */
        double late = (now - t0) * wire - (double)was;       /* the most samples that were due and not taken, in this round */
        int k;
        for (k = 0; k < nurb && (have < n || gapcheck) && ioctl(fd, USBDEVFS_REAPURBNDELAY, &u) == 0; k++) {
            inflight--;
            if (gapcheck) {
                treap = now_s();
                const double due = (treap - t0) * wire - (double)bytes;
                if (due > late) late = due;
            }
            if (u->status) {
                snprintf(err, el, "USB transfer error %d (%s)", u->status, strerror(-u->status));
                goto stop;
            }
            const uint8_t *p = u->buffer;
            size_t len = (size_t)u->actual_length;
            if (len && !tfirst) tfirst = now;
            if (len) tlast = now;
            bytes += len;
            if (mixed) mixed--, len = 0;
            if (kingst) { len = kingst_unpack8(&ku, p, len, conv); p = conv; }
            else if (div > 1) { len = slogic_keep(div, &skip, p, len, conv); p = conv; }
            size_t i = 0;
            for (; i < len && !triggered; i++) {
                uint8_t s = p[i];
                /* armed once the samples before the trigger are there */
                if (!first && seen >= pre && (force || trig_hit(t, prev, s))) {
                    triggered = 1;
                    res->forced = !trig_hit(t, prev, s);
                    if (seen > pre) turn = ring;             /* put in order at the end: that takes too long now */
                    have = pre;
                    res->trig = (uint32_t)pre;
                    res->triggered = 1;
                    buf[have++] = s;
                } else if (pre) {
                    buf[ring] = s;
                    if (++ring == pre) ring = 0;
                }
                first = 0;
                prev = s;
                seen++;
            }
            if (i < len && have < n) {
                size_t m = len - i < n - have ? len - i : n - have;
                memcpy(buf + have, p + i, m);
                have += m;
            }
            if (have < n || gapcheck) idle[nidle++] = u;     /* handed in again */
            while (nidle && !ioctl(fd, USBDEVFS_SUBMITURB, idle[nidle - 1])) { nidle--; inflight++; }
            if (nidle && (errno != ENOMEM || inflight < 2)) {
                snprintf(err, el, "USB transfer refused: %s", strerror(errno));
                goto stop;
            }
        }
        if (k > most) most = k;
        /* nothing there. Only now: after a pause of the scope the samples of that time are waiting */
        if (bytes == was) {
            if (again && bytes == 0 && now - t0 > 1.0) {
                again = 0;
                slogic_run(fd, wire);
                t0 = now;
            }
            if (bytes == 0 && now - t0 > 3.0) {
                snprintf(err, el, slogic ? "no samples from the analyzer within 3 s: take it out, put it in "
                         "again and see that its light is blue" :
                         "no samples from the analyzer within 3 s (at a high rate the "
                         "scope may read too slowly and the analyzer stops: try a lower rate)");
                goto stop;
            }
            if (bytes && now - tlast > stall) {
                res->n = (uint32_t)have;
                res->stopped = 1;
                snprintf(err, el, "the analyzer stopped after %llu samples: the scope read too "
                         "slowly (FIFO overflow). Choose a lower sample rate",
                         (unsigned long long)(bytes / div));
                goto stop;
            }
        }
        /* SLogic: are there as many samples as time went by? A round that did not end by itself
         * may have left finished transfers behind */
        double miss = 0;
        const int full = gapcheck && k == nurb && slogic_full(&gap, late, wire, (double)usz, nurb), sure = !open;
        if (gapcheck && bytes > was) {
            double wait = k == nurb ? slogic_waiting(treap - now, wire, (double)usz, nurb) : 0;
            int g = slogic_gap(&gap, treap - t0, wire, (double)bytes, wait, (double)usz, &miss);
            if (g == SLG_WHOLE) whole = triggered ? have : 0;
            open = g == SLG_OPEN;
            /* full, but was it whole? Read on until that is settled, for half a second at most */
            const double watch = t0 + SLOGIC_WATCH_S;
            if (g != SLG_OPEN && treap >= watch) settle = 0;
            else if (have >= n && settle <= 0) settle = (treap > watch ? treap : watch) + 0.5;
        }
        if (settle > 0 && now > settle) {
            settle = 0;
            if (open) miss = slogic_missing(&gap, 2);
        }
        if (miss > 0) {
            char at[40] = "";
            if (whole) snprintf(at, sizeof at, " after the first %lu", (unsigned long)whole);
            res->n = (uint32_t)whole;
            res->stopped = res->gap = 1;
            snprintf(err, el, "about %.0f ms of samples are missing%s: the scope read too slowly. "
                     "Choose a lower sample rate", miss * 1000 / wire, at);
            goto stop;
        }
        /* The hole is behind the transfers of this round; when the last round was
         * a full one as well, they may have run out during that one already */
        if (full && have < n) {
            res->n = !triggered ? 0 : (uint32_t)(!sure ? whole : all ? had : have);
            res->stopped = res->gap = 1;
            snprintf(err, el, "samples are missing after the first %lu: the scope was busy until there was no room left "
                     "for them. Choose a lower sample rate", (unsigned long)res->n);
            goto stop;
        }
        all = k == nurb;
    }
    rc = 0;
    res->n = (uint32_t)have;
    res->secs_read = tlast > tfirst ? tlast - tfirst : 0;
    res->bytes_read = bytes;
    /* bytes that arrived after the first transfer, over the time they took */
    if (res->secs_read > 0.05 && bytes > usz)
        res->read_rate = (double)(bytes - usz) / div / res->secs_read;
stop:
    if (first_in_line) setpriority(PRIO_PROCESS, 0, prio);
    res->used_ms = la_plan_ms(la_plan(wire, opt.reserve_ms), most, wire);
    res->late = nurb && most >= nurb - 1;
    if (kingst) kingst_run(fd, 0);
    for (int i = 0; i < nurb && inflight > 0; i++) ioctl(fd, USBDEVFS_DISCARDURB, &urb[i]);
    while (inflight > 0) {
        struct usbdevfs_urb *u;
        if (ioctl(fd, USBDEVFS_REAPURB, &u)) break;
        inflight--;
    }
    if (slogic) slogic_drain(fd);
    free(mem);
    free(conv);
    if (res->triggered && turn) la_turn(buf, res->trig, turn);
out:
    if (first_in_line) setpriority(PRIO_PROCESS, 0, prio);
    ioctl(fd, USBDEVFS_RELEASEINTERFACE, &ifc);
    close(fd);
    return rc;
}

int la_capture_again(const la_cfg_t *cfg, uint8_t *buf, la_res_t *res,
                     int (*progress)(void *ctx, int phase, uint64_t got), void *ctx, char *err, size_t el)
{
    la_opt_t o;
    la_options(&o);
    if (!trig_none(&cfg->trig)) o.again = 0;                 /* what the trigger caught does not come again */
    for (int i = 0; ; i++) {
        int rc = la_capture(cfg, buf, res, progress, ctx, err, el);
        res->tries = i + 1;
        if (rc >= 0 || !res->stopped || i >= o.again) return rc;
        klog("la: samples lost at %u Hz, once more", (unsigned)res->rate);
    }
}

int la_speed(uint8_t *buf, uint32_t room, double secs, la_speed_t *s, void (*tell)(void *ctx, uint32_t rate, double secs),
             int (*progress)(void *ctx, int phase, uint64_t got), void *ctx, char *err, size_t el)
{
    memset(s, 0, sizeof *s);
    la_dev_t d;
    if (la_find(&d, 1) < 1) { const char *h = la_hint(); snprintf(err, el, "%s", h ? h : "no logic analyzer on the USB port"); return -1; }
    int from = 0, up = 0;
    for (int i = 0; i < la_nrates; i++) if (la_rates[i] <= (d.speed >= 480 ? 8000000u : 1000000u)) from = i;
    /* down from a rate that is most likely too high, until one holds; when the
     * first one does already, up from there */
    for (int i = from; i >= 0 && i < la_nrates; i += up ? 1 : -1) {
        if (!la_rate_fits(d.kind, la_rates[i])) continue;
        la_cfg_t c = { .rate = la_rates[i] };
        double n = secs * la_rates[i];
        c.samples = n > room ? room : n < 1000 ? 1000 : (uint32_t)n;
        la_res_t r;
        if (tell) tell(ctx, c.rate, (double)c.samples / c.rate);
        int rc = la_capture(&c, buf, &r, progress, ctx, err, el);
        if (rc && !r.stopped && !strstr(err, "no samples from the analyzer")) return -1;     /* cancelled, or taken out */
        s->tested++;
        klog("la speed: %u Hz %s, %.0f of %.0f ms used", (unsigned)c.rate, rc ? "lost samples" : "whole", r.used_ms, r.held_ms);
        if (!rc) {
            s->ok = c.rate; s->secs = (double)r.n / c.rate; s->used = r.used_ms; s->held = r.held_ms;
            if (!s->bad && !up) up = 1;
            if (!up) return 0;
        } else {
            s->bad = c.rate;
            if (up) return 0;
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ files */

static void rate_text(uint32_t r, char *out, size_t n)
{
    if (r % 1000000 == 0) snprintf(out, n, "%u MHz", (unsigned)(r / 1000000));
    else if (r % 1000 == 0) snprintf(out, n, "%u kHz", (unsigned)(r / 1000));
    else snprintf(out, n, "%u Hz", (unsigned)r);
}

static void put16(uint8_t *p, unsigned v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) { put16(p, v & 0xffff); put16(p + 2, v >> 16); }

int (*la_save_tell)(int percent);

/* in pieces: a long capture takes the stick a while */
static int put_data(FILE *f, const uint8_t *p, uint32_t n)
{
    for (uint32_t at = 0; at < n; ) {
        uint32_t k = n - at > 1u << 19 ? 1u << 19 : n - at;
        if (la_save_tell && n > 1u << 20 && la_save_tell((int)(100.0 * at / n))) { errno = EINTR; return -1; }
        if (fwrite(p + at, 1, k, f) != k) return -1;
        at += k;
        if (n > 1u << 20 && (fflush(f) || fsync(fileno(f)))) return -1;   /* (the percentage is the stick's, not the cache's) */
    }
    return 0;
}

/* sigrok session: a zip (stored, not compressed) with version, metadata
 * and logic-1-1, as libsigrok's srzip output writes it */
static int save_sr(FILE *f, const uint8_t *buf, const la_res_t *r, uint32_t rate)
{
    char meta[512], rt[24];
    rate_text(rate, rt, sizeof rt);
    int ml = snprintf(meta, sizeof meta,
        "[global]\nsigrok version=0.5.2\n\n[device 1]\ncapturefile=logic-1\n"
        "total probes=8\nsamplerate=%s\ntotal analog=0\n"
        "probe1=D0\nprobe2=D1\nprobe3=D2\nprobe4=D3\nprobe5=D4\nprobe6=D5\nprobe7=D6\nprobe8=D7\n"
        "unitsize=1\n", rt);
    struct { const char *name; const uint8_t *data; uint32_t len; uint32_t crc, off; } e[3] = {
        { "version", (const uint8_t *)"2", 1, 0, 0 },
        { "metadata", (const uint8_t *)meta, (uint32_t)ml, 0, 0 },
        { "logic-1-1", buf, r->n, 0, 0 },
    };
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    unsigned dtime = (unsigned)((tm.tm_hour << 11) | (tm.tm_min << 5) | (tm.tm_sec / 2));
    unsigned ddate = (unsigned)(((tm.tm_year - 80) << 9) | ((tm.tm_mon + 1) << 5) | tm.tm_mday);
    uint32_t off = 0;
    for (int i = 0; i < 3; i++) {
        uint8_t h[30] = {0};
        size_t nl = strlen(e[i].name);
        e[i].crc = zcrc32(0, e[i].data, e[i].len);
        e[i].off = off;
        put32(h, 0x04034b50); put16(h + 4, 10); put16(h + 10, dtime); put16(h + 12, ddate);
        put32(h + 14, e[i].crc); put32(h + 18, e[i].len); put32(h + 22, e[i].len); put16(h + 26, (unsigned)nl);
        if (fwrite(h, 1, 30, f) != 30 || fwrite(e[i].name, 1, nl, f) != nl ||
            put_data(f, e[i].data, e[i].len)) return -1;
        off += 30 + (uint32_t)nl + e[i].len;
    }
    uint32_t cd = off, cdl = 0;
    for (int i = 0; i < 3; i++) {
        uint8_t h[46] = {0};
        size_t nl = strlen(e[i].name);
        put32(h, 0x02014b50); put16(h + 4, 0x031e); put16(h + 6, 10); put16(h + 12, dtime); put16(h + 14, ddate);
        put32(h + 16, e[i].crc); put32(h + 20, e[i].len); put32(h + 24, e[i].len); put16(h + 28, (unsigned)nl);
        put32(h + 38, 0100644u << 16); put32(h + 42, e[i].off);
        if (fwrite(h, 1, 46, f) != 46 || fwrite(e[i].name, 1, nl, f) != nl) return -1;
        cdl += 46 + (uint32_t)nl;
    }
    uint8_t z[22] = {0};
    put32(z, 0x06054b50); put16(z + 8, 3); put16(z + 10, 3); put32(z + 12, cdl); put32(z + 16, cd);
    return fwrite(z, 1, 22, f) == 22 ? 0 : -1;
}

static int save_vcd(FILE *f, const uint8_t *buf, const la_res_t *r, uint32_t rate)
{
    /* 1 ns steps when the sample period is a whole number of them */
    int ns = 1000000000u % rate == 0;
    double step = ns ? 1e9 / rate : 1e12 / rate;
    fprintf(f, "$version dsomod la %s $end\n$timescale 1 %s $end\n$scope module logic $end\n",
            DSOMOD_VERSION, ns ? "ns" : "ps");
    for (int c = 0; c < 8; c++) fprintf(f, "$var wire 1 %c D%d $end\n", '!' + c, c);
    fprintf(f, "$upscope $end\n$enddefinitions $end\n");
    uint8_t prev = 0;
    for (uint32_t i = 0; i < r->n; i++) {
        uint8_t s = buf[i], ch = i ? (uint8_t)(s ^ prev) : 0xff;
        if (!ch) continue;
        fprintf(f, "#%.0f\n", (double)i * step);
        for (int c = 0; c < 8; c++)
            if (ch & (1u << c)) fprintf(f, "%d%c\n", (s >> c) & 1, '!' + c);
        prev = s;
    }
    fprintf(f, "#%.0f\n", (double)r->n * step);
    return ferror(f) ? -1 : 0;
}

static int save_csv(FILE *f, const uint8_t *buf, const la_res_t *r, uint32_t rate)
{
    fprintf(f, "time_s,D0,D1,D2,D3,D4,D5,D6,D7\n");
    for (uint32_t i = 0; i < r->n; i++) {
        uint8_t s = buf[i];
        fprintf(f, "%.9f,%d,%d,%d,%d,%d,%d,%d,%d\n", ((double)i - r->trig) / rate,
                s & 1, s >> 1 & 1, s >> 2 & 1, s >> 3 & 1, s >> 4 & 1, s >> 5 & 1, s >> 6 & 1, s >> 7 & 1);
    }
    return ferror(f) ? -1 : 0;
}

int la_save(const char *path, const uint8_t *buf, const la_res_t *r, uint32_t rate, char *err, size_t el)
{
    const char *x = strrchr(path, '.');
    int (*fn)(FILE *, const uint8_t *, const la_res_t *, uint32_t) =
        !x || !strcmp(x, ".sr") ? save_sr : !strcmp(x, ".vcd") ? save_vcd :
        !strcmp(x, ".csv") ? save_csv : NULL;
    char tmp[PATH_MAX];
    snprintf(tmp, sizeof tmp, "%s.part", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) { snprintf(err, el, "%s: %s", tmp, strerror(errno)); return -1; }
    errno = 0;
    int bad = fn ? fn(f, buf, r, rate) : (fwrite(buf, 1, r->n, f) != r->n ? -1 : 0);
    if (!bad && (fflush(f) || fsync(fileno(f)))) bad = -1;
    int why = bad ? errno : 0;
    if (fclose(f) && !bad) { bad = -1; why = errno; }
    if (bad || rename(tmp, path)) {
        if (!bad) why = errno;
        if (why == EINTR) snprintf(err, el, "not saved: stopped");
        else snprintf(err, el, "writing %s failed%s%s", path, why ? ": " : "", why ? strerror(why) : "");
        unlink(tmp);
        return -1;
    }
    return 0;
}

/* next free name on the stick */
int la_usb_name(char *path, size_t n)
{
    char m[4096];
    if (read_file("/proc/mounts", m, sizeof m) < 0 || !strstr(m, " " USB_ROOT " ")) return -1;
    for (int i = 1; i < 1000; i++) {
        snprintf(path, n, USB_ROOT "/dsomod_la_%03d.sr", i);
        if (!file_exists(path)) return 0;
    }
    return -1;
}

/* edges per channel */
void la_activity(const uint8_t *buf, uint32_t n, uint32_t edges[8])
{
    memset(edges, 0, 8 * sizeof edges[0]);
    for (uint32_t i = 1; i < n; i++) {
        uint8_t ch = buf[i] ^ buf[i - 1];
        if (!ch) continue;
        for (int c = 0; c < 8; c++) edges[c] += ch >> c & 1;
    }
}

/* ------------------------------------------------------------------ command */

static int parse_count(const char *s, uint32_t *out)
{
    char *e;
    double v = strtod(s, &e);
    if (e == s || v <= 0) return -1;
    if (*e == 'k' || *e == 'K') { v *= 1e3; e++; }
    else if (*e == 'M' || *e == 'm') { v *= 1e6; e++; }
    if (!strcmp(e, "Hz") || !strcmp(e, "hz") || !strcmp(e, "S") || !*e) {
        if (v > 4e9) return -1;
        *out = (uint32_t)(v + 0.5);
        return 0;
    }
    return -1;
}

static long mem_available_kb(void)
{
    char b[2048];
    if (read_file("/proc/meminfo", b, sizeof b) < 0) return -1;
    char *p = strstr(b, "MemAvailable:");
    if (!p) p = strstr(b, "MemFree:");
    return p ? strtol(strchr(p, ':') + 1, NULL, 10) : -1;
}

int la_max_samples(void)
{
    long kb = mem_available_kb();
    long max = kb > 0 ? (kb - 8192) * 1024 / 2 : 4L << 20;   /* half of what is free */
    if (max > LA_MAX_SAMPLES) max = LA_MAX_SAMPLES;
    if (max < 65536) max = 65536;
    return (int)max;
}

uint32_t la_room(uint32_t held)
{
    long kb = mem_available_kb();
    la_opt_t o;
    la_options(&o);
    long max = (kb > 0 ? (kb - o.keep_mb * 1024L) * 1024 : 4L << 20) + (long)held;
    max -= max / 64;                                         /* the summary and the decoder's places (la_view.c) */
    if (max > LA_MAX_SAMPLES) max = LA_MAX_SAMPLES;
    return max < 65536 ? 65536 : (uint32_t)max;
}

/* Kingst's files in /etc/dsomod/kingst, one line */
static void kingst_files(void)
{
    DIR *d = opendir(KINGST_DIR);
    struct dirent *e;
    int n = 0;
    printf("Kingst files in " KINGST_DIR ":");
    while (d && (e = readdir(d)))
        if (e->d_name[0] != '.' && kingst_wanted(e->d_name)) { printf(" %s", e->d_name); n++; }
    if (d) closedir(d);
    printf("%s\n", n ? "" : " none (KingstVIS for Linux on a USB stick, then: dsomod la kingst)");
}

static int list(void)
{
    la_dev_t d[8];
    int n = la_find(d, 8);
    if (!n) {
        const char *h = la_hint();
        puts(h ? h : "No logic analyzer (FX2, Kingst LA1010, SLogic8 U2) on the USB port");
        return 1;
    }
    for (int i = 0; i < n; i++) {
        printf("%s: %s, %04x:%04x, %s, %s\n", d[i].port, d[i].name, d[i].vid, d[i].pid,
               d[i].speed >= 480 ? "high speed" : "full speed (too slow for most rates)",
               d[i].kind == LA_SLOGIC ? "ready" :
               d[i].lafw ? (d[i].kind == LA_KINGST ? "Kingst's firmware loaded" : "fx2lafw loaded")
                         : "no firmware yet (loaded at the first capture)");
        if (d[i].kind == LA_KINGST) kingst_files();
    }
    return 0;
}

static int cli_progress(void *ctx, int phase, uint64_t got)
{
    (void)ctx; (void)got;
    if (phase == LA_PH_FIRMWARE) fprintf(stderr, "loading the analyzer's firmware...\n");
    return 0;
}

/* what the reading was like: the user can see whether a setting would help */
static void say_reserve(const la_res_t *r)
{
    if (r->held_ms <= 0) return;
    printf("reserve: %.0f ms, at most %.0f ms used\n", r->held_ms, r->used_ms);
    if (!r->stopped) return;
    puts(r->late ? "The scope was busy for longer than the reserve lasts. Try fewer samples, a lower rate, or AGAIN (dsomod la settings)"
                 : "The reserve was not used up: the USB port itself was too slow. \"dsomod la speed\" finds a rate that works");
}

static void cli_tell(void *ctx, const char *what, int percent)
{
    (void)ctx;
    static const char *last;
    if (what != last) fprintf(stderr, "%s...\n", last = what);
    (void)percent;
}

/* dsomod la kingst [threshold VOLTS]: copy Kingst's files from the stick,
 * show them, set the input threshold */
static int cmd_kingst(int argc, char **argv)
{
    if (argc >= 3 && !strcmp(argv[1], "threshold")) {
        double v = atof(argv[2]);
        if (v < KINGST_THR_MIN || v > KINGST_THR_MAX) {
            fprintf(stderr, "threshold: %.1f .. %.1f V\n", KINGST_THR_MIN, KINGST_THR_MAX);
            return 2;
        }
        conf_t c = {0};
        conf_load(&c, LA_CONF);
        conf_set_int(&c, "KINGST_THRESHOLD_MV", (long)(v * 1000 + 0.5));
        if (conf_save(&c, LA_CONF, "# dsomod la screen settings (Decode > Logic Analyzer)\n")) {
            perror(LA_CONF);
            return 1;
        }
        printf("Kingst input threshold %.2f V (from the next capture)\n", v);
        return 0;
    }
    if (argc >= 2) {
        fprintf(stderr, "usage: dsomod la kingst [threshold VOLTS]\n");
        return 2;
    }
    char msg[200];
    la_kingst_import(cli_tell, NULL, msg, sizeof msg);
    if (msg[0]) puts(msg);
    kingst_files();
    printf("Input threshold %.2f V (dsomod la kingst threshold VOLTS)\n", kingst_volts());
    return 0;
}

/* one user of the analyzer at a time: held until exit (the fd stays open)
 * or until la_unlock(). The D0..D7 lanes (la_lanes.c) hold it most of the
 * time; they step aside when asked (lanes_yield). */
static int la_lock_fd = -1, la_lock_yielded;

int la_lock(void)
{
    if (la_lock_fd >= 0) return la_lock_fd;
    int f = open(LA_TMP ".lock", O_CREAT | O_RDWR | O_CLOEXEC, 0600);
    if (f < 0) return -1;
    if (lockf(f, F_TLOCK, 0)) {
        if (lanes_yield(f)) { close(f); return -1; }
        la_lock_yielded = 1;
    }
    return la_lock_fd = f;
}

/* the web's capture is done: free the analyzer before the answer goes out,
 * so that a client asking again at once does not find it still held */
void la_unlock(void)
{
    if (la_lock_fd >= 0) { close(la_lock_fd); la_lock_fd = -1; }
    if (la_lock_yielded) { la_lock_yielded = 0; lanes_resume(); }
}

/* dsomod la settings; dsomod la set KEY VALUE|default */
static int cmd_settings(int argc, char **argv)
{
    conf_t c = {0};
    conf_load(&c, LA_CONF);
    if (argc >= 3) {
        int k = 0;
        while (k < NOPT && strcasecmp(argv[1], OPT[k].key)) k++;
        char *e = NULL;
        long v = k < NOPT && !strcmp(argv[2], "default") ? OPT[k].def : strtol(argv[2], &e, 10);
        if (k == NOPT) { fprintf(stderr, "no such setting: %s (dsomod la settings shows them)\n", argv[1]); return 2; }
        if ((e && (e == argv[2] || *e)) || v < OPT[k].lo || v > OPT[k].hi) {
            fprintf(stderr, "%s: %d .. %d, or default (%d)\n", OPT[k].key, OPT[k].lo, OPT[k].hi, OPT[k].def);
            return 2;
        }
        conf_set_int(&c, OPT[k].key, v);
        if (conf_save(&c, LA_CONF, "# dsomod la screen settings (Decode > Logic Analyzer)\n")) { perror(LA_CONF); return 1; }
        printf("%s = %ld, from the next capture\n", OPT[k].key, v);
        return 0;
    }
    la_opt_t o;
    la_options(&o);
    printf("How the analyzer is read (dsomod la set KEY VALUE; default: as it was):\n");
    for (int i = 0; i < NOPT; i++)
        printf("%-13s %4d  (default %d, %d .. %d)\n              %s\n", OPT[i].key, *(int *)((char *)&o + OPT[i].at),
               OPT[i].def, OPT[i].lo, OPT[i].hi, OPT[i].what);
    return 0;
}

static void speed_tell(void *ctx, uint32_t rate, double secs)
{
    (void)ctx;
    printf("%u Hz, %.1f s ...\n", (unsigned)rate, secs);
    fflush(stdout);
}

/* dsomod la speed [-n SAMPLES] [-s SECONDS] */
static int cmd_speed(int argc, char **argv)
{
    uint32_t n = (uint32_t)la_max_samples(), want = 0;
    double secs = 10;
    for (int i = 1; i < argc; i++) {
        if (i + 1 < argc && !strcmp(argv[i], "-n") && !parse_count(argv[i + 1], &want)) i++;
        else if (i + 1 < argc && !strcmp(argv[i], "-s") && (secs = atof(argv[i + 1])) >= 0.5 && secs <= 600) i++;
        else { fprintf(stderr, "usage: dsomod la speed [-n SAMPLES] [-s SECONDS 0.5..600]\n"); return 2; }
    }
    if (want) { if (want < 1000 || want > n) { fprintf(stderr, "sample count: 1000 .. %u (free memory)\n", (unsigned)n); return 2; } n = want; }
    if (la_lock() < 0) { puts("Another capture is running (or the Logic Analyzer screen is open)"); return 1; }
    uint8_t *buf = malloc(n);
    if (!buf) { puts("Out of memory"); return 1; }
    struct sigaction sa = { .sa_handler = on_sig };
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    la_speed_t s;
    char err[160] = "";
    int rc = la_speed(buf, n, secs, &s, speed_tell, NULL, NULL, err, sizeof err);
    free(buf);
    if (rc) { printf("Stopped: %s\n", err); return 1; }
    if (!s.ok) { printf("Samples were lost at every rate\n"); return 1; }
    printf("%u Hz: nothing lost in %.1f s, %.0f of %.0f ms reserve used\n", (unsigned)s.ok, s.secs, s.used, s.held);
    if (s.bad) printf("%u Hz: samples lost\n", (unsigned)s.bad);
    if (s.used > s.held / 2) printf("That was close: one rate lower is safer\n");
    return 0;
}

/* someone holds the analyzer (a capture, the screen; not the lanes, which
 * step aside); for web.c's status */
int la_busy(void)
{
    int f = open(LA_TMP ".lock", O_CREAT | O_RDWR | O_CLOEXEC, 0600);
    if (f < 0) return 0;
    int busy = lockf(f, F_TEST, 0) != 0;
    close(f);
    return busy && !(lanes_running() && !lanes_paused());
}

int cmd_la(int argc, char **argv)
{
    /* main() passes argv from the command name: argv[0] == "la" */
    if (argc < 2 || !strcmp(argv[1], "list")) return list();
    if (!strcmp(argv[1], "kingst")) return cmd_kingst(argc - 1, argv + 1);
    if (!strcmp(argv[1], "decode")) return cmd_la_decode(argc - 1, argv + 1);
    if (!strcmp(argv[1], "screen")) return la_screen();
    if (!strcmp(argv[1], "lanes")) return cmd_la_lanes(argc - 1, argv + 1);
    if (!strcmp(argv[1], "speed")) return cmd_speed(argc - 1, argv + 1);
    if (!strcmp(argv[1], "settings") || (!strcmp(argv[1], "set") && argc == 4)) return cmd_settings(argc - 1, argv + 1);
    if (strcmp(argv[1], "capture")) {
        fprintf(stderr, "usage: dsomod la [list] | la screen | la capture [-r RATE] [-n SAMPLES] [-t TRIGGER] [-p PRE%%]\n"
                        "                 [-w SECONDS] [-o FILE.sr|.vcd|.csv|.bin|-] [--usb] [-q]\n"
                        "       dsomod la speed [-n SAMPLES] [-s SECONDS]   the highest rate that loses nothing\n"
                        "       dsomod la settings | la set KEY VALUE       how the analyzer is read\n"
                        "       dsomod la lanes 0|1|status|set KEY VALUE\n"
                        "       dsomod la kingst [threshold VOLTS]   (Kingst LA1010, experimental)\n"
                        "       dsomod la decode FILE [-r RATE] uart:CH[:BAUD] | i2c:SCL:SDA | spi:CLK:MOSI[:CS[:MODE]]\n");
        return 2;
    }
    la_cfg_t c = { .rate = 1000000, .samples = 1000000, .pre_pct = 10, .timeout_s = 10 };
    const char *out = NULL;
    int quiet = 0, usb = 0;
    for (int i = 2; i < argc; i++) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(a, "-q")) { quiet = 1; continue; }
        if (!strcmp(a, "--usb")) { usb = 1; continue; }
        if (!v) { fprintf(stderr, "%s needs a value\n", a); return 2; }
        i++;
        if (!strcmp(a, "-r")) { if (parse_count(v, &c.rate) || !la_rate_ok(c.rate)) { fprintf(stderr, "rate %s: 20k..24M, a divisor of 48 MHz or 30 MHz\n", v); return 2; } }
        else if (!strcmp(a, "-n")) { if (parse_count(v, &c.samples)) { fprintf(stderr, "bad sample count %s\n", v); return 2; } }
        else if (!strcmp(a, "-t")) { if (la_parse_trigger(v, &c.trig)) { fprintf(stderr, "bad trigger %s (e.g. 0r, 2f,3=1)\n", v); return 2; } }
        else if (!strcmp(a, "-p")) { c.pre_pct = atoi(v); if (c.pre_pct < 0 || c.pre_pct > 90) { fprintf(stderr, "-p: 0..90\n"); return 2; } }
        else if (!strcmp(a, "-w")) c.timeout_s = atoi(v);
        else if (!strcmp(a, "-o")) out = v;
        else { fprintf(stderr, "unknown option %s\n", a); return 2; }
    }
    int max = la_max_samples();
    if (c.samples < 16 || c.samples > (uint32_t)max) {
        fprintf(stderr, "sample count: 16 .. %d (free memory)\n", max);
        return 2;
    }
    char path[PATH_MAX] = "", err[160] = "";
    if (usb && la_usb_name(path, sizeof path)) { puts("No USB stick (or no free file name on it)"); return 1; }
    if (out && strcmp(out, "-")) snprintf(path, sizeof path, "%s", out);

    if (la_lock() < 0) { puts("Another capture is running (or the Logic Analyzer screen is open)"); return 1; }
    uint8_t *buf = malloc(c.samples);
    if (!buf) { puts("Out of memory"); return 1; }
    struct sigaction sa = { .sa_handler = on_sig };
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    la_res_t r;
    int rc = la_capture_again(&c, buf, &r, quiet ? NULL : cli_progress, NULL, err, sizeof err);
    if (rc) {
        printf("Capture failed: %s\n", err);
        if (r.tries > 1) printf("(tried %d times)\n", r.tries);
        say_reserve(&r);
        /* what came before the analyzer stopped or samples went missing is good */
        char e2[160];
        if (r.stopped && r.n > 1000 && path[0]) {
            if (la_save(path, buf, &r, r.rate, e2, sizeof e2)) printf("Save failed: %s\n", e2);
            else printf("The %u samples before that are saved in %s\n", (unsigned)r.n, path);
        }
        free(buf);
        return 1;
    }
    klog("la: %u samples at %u Hz", (unsigned)r.n, (unsigned)r.rate);
    if (out && !strcmp(out, "-")) {
        size_t w = fwrite(buf, 1, r.n, stdout);
        free(buf);
        return w == r.n ? 0 : 1;
    }
    if (path[0] && la_save(path, buf, &r, r.rate, err, sizeof err)) {
        printf("Save failed: %s\n", err);
        free(buf);
        return 1;
    }
    if (!quiet) {
        char tt[64];
        la_trigger_text(&c.trig, tt, sizeof tt);
        if (r.fw_major) printf("%s, fx2lafw %u.%u, %s\n", r.dev, r.fw_major, r.fw_minor, r.high_speed ? "high speed" : "full speed");
        else printf("%s, %s\n", r.dev, r.high_speed ? "high speed" : "full speed");
        if (r.rate != c.rate) printf("%u Hz is not possible on this analyzer: %u Hz\n", (unsigned)c.rate, (unsigned)r.rate);
        printf("%u samples at %u Hz (%.6f s), trigger %s", (unsigned)r.n, (unsigned)r.rate,
               (double)r.n / r.rate, tt);
        if (r.triggered) printf(" at sample %u", (unsigned)r.trig);
        printf("\n");
        if (r.read_rate > 0) printf("read %.0f samples/s\n", r.read_rate);
        say_reserve(&r);
        if (r.tries > 1) printf("whole at try %d\n", r.tries);
        uint32_t ed[8];
        la_activity(buf, r.n, ed);
        for (int i = 0; i < 8; i++)
            printf("D%d: %u edges%s", i, (unsigned)ed[i], i == 3 || i == 7 ? "\n" : ", ");
        if (path[0]) printf("saved %s\n", path);
    }
    free(buf);
    return 0;
}
