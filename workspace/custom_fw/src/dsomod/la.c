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
 * The analyzer cannot pause. If the scope reads more slowly than the sample
 * rate, the FX2's FIFO (2 KB) fills, and fx2lafw's GPIF waveform then ends
 * the acquisition and resets the FIFO: no more samples come, and the ones
 * before have no gap. dsomod la notices the silence and says that the
 * rate was too high. (The same stop ends the stream after each capture, so
 * the next one starts clean.) How fast the scope's USB host can read has
 * not been measured on a real scope yet.
 */
#include "dsomod.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <time.h>
#include <unistd.h>
#include <linux/usbdevice_fs.h>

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
#define LA_URBS_MAX   16
#define LA_URB_MAX    16384

static const struct {
    uint16_t vid, pid;
    const char *fw, *name;
} models[] = {
    { 0x0925, 0x3881, "fx2lafw-saleae-logic.fw",   "Saleae Logic or clone" },
    { 0x04b4, 0x8613, "fx2lafw-cypress-fx2.fw",    "Cypress FX2 board" },
    { 0x1d50, 0x608c, "fx2lafw-sigrok-fx2-8ch.fw", "sigrok FX2 LA (8ch)" },
    { 0x08a9, 0x0014, "fx2lafw-cwav-usbeeax.fw",   "USBee AX or clone" },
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
    d->lafw = !strcmp(man, "sigrok") && !strncmp(prod, "fx2lafw", 7);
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

static int ctrl(int fd, uint8_t rt, uint8_t req, uint16_t val, void *data, uint16_t len)
{
    struct usbdevfs_ctrltransfer c = {
        .bRequestType = rt, .bRequest = req, .wValue = val, .wIndex = 0,
        .wLength = len, .timeout = 1000, .data = data,
    };
    return ioctl(fd, USBDEVFS_CONTROL, &c);
}

static double now_s(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

/* load fx2lafw and wait for the analyzer to come back with it */
static int load_firmware(la_dev_t *d, char *err, size_t el)
{
    char path[128];
    snprintf(path, sizeof path, FW_DIR "/%s", d->fw);
    FILE *f = fopen(path, "rb");
    if (!f) { snprintf(err, el, "no firmware %s", path); return -1; }
    static uint8_t img[16384];
    size_t len = fread(img, 1, sizeof img, f);
    fclose(f);
    if (len == 0) { snprintf(err, el, "empty firmware %s", path); return -1; }

    int fd = open_node(d);
    if (fd < 0) { snprintf(err, el, "cannot open the USB device: %s", strerror(errno)); return -1; }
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
    snprintf(err, el, "the analyzer did not come back with fx2lafw");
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

/* reverse buf[a..b) */
static void rev(uint8_t *p, size_t a, size_t b)
{
    while (a + 1 < b) { uint8_t x = p[a]; p[a++] = p[--b]; p[b] = x; }
}

static volatile sig_atomic_t la_stop;
static void on_sig(int s) { (void)s; la_stop = 1; }

int la_capture(const la_cfg_t *cfg, uint8_t *buf, la_res_t *res,
               int (*progress)(void *ctx, int phase, uint64_t got), void *ctx,
               char *err, size_t el)
{
    la_dev_t devs[4];
    uint8_t cmd[3];
    memset(res, 0, sizeof *res);
    if (rate_cmd(cfg->rate, cmd)) { snprintf(err, el, "sample rate %u not possible", (unsigned)cfg->rate); return -1; }
    if (la_find(devs, 4) < 1) { snprintf(err, el, "no FX2 logic analyzer on the USB port"); return -1; }
    la_dev_t *d = &devs[0];
    if (!d->lafw) {
        if (progress && progress(ctx, LA_PH_FIRMWARE, 0)) { snprintf(err, el, "cancelled"); return -1; }
        if (load_firmware(d, err, el)) return -1;
    }
    snprintf(res->dev, sizeof res->dev, "%s %04x:%04x on %s", d->name, d->vid, d->pid, d->port);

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
    uint8_t ver[2] = {0}, revid = 0;
    if (ctrl(fd, 0xc0, CMD_GET_FW_VERSION, 0, ver, 2) != 2 || ver[0] != 1) {
        snprintf(err, el, "unexpected firmware version %u.%u (want fx2lafw 1.x)", ver[0], ver[1]);
        ioctl(fd, USBDEVFS_RELEASEINTERFACE, &ifc);
        close(fd);
        return -1;
    }
    ctrl(fd, 0xc0, CMD_GET_REVID_VERSION, 0, &revid, 1);
    res->fw_major = ver[0]; res->fw_minor = ver[1]; res->revid = revid;
    res->high_speed = d->speed >= 480;

    /* about 10 ms of samples per transfer, 512-byte multiples (libsigrok) */
    size_t usz = (cfg->rate / 100 + 511) & ~(size_t)511;
    if (usz < 512) usz = 512;
    if (usz > LA_URB_MAX) usz = LA_URB_MAX;
    int nurb = (int)((cfg->rate / 2) / usz);
    if (nurb < 4) nurb = 4;
    if (nurb > LA_URBS_MAX) nurb = LA_URBS_MAX;
    struct usbdevfs_urb urb[LA_URBS_MAX];
    uint8_t *mem = malloc(usz * (size_t)nurb);
    int inflight = 0, rc = -1;
    if (!mem) { snprintf(err, el, "out of memory"); goto out; }
    memset(urb, 0, sizeof urb);
    for (int i = 0; i < nurb; i++) {
        urb[i].type = USBDEVFS_URB_TYPE_BULK;
        urb[i].endpoint = LA_EP_IN;
        urb[i].buffer = mem + usz * (size_t)i;
        urb[i].buffer_length = (int)usz;
        if (ioctl(fd, USBDEVFS_SUBMITURB, &urb[i])) {
            snprintf(err, el, "USB transfer refused: %s", strerror(errno));
            goto stop;
        }
        inflight++;
    }
    if (ctrl(fd, 0x40, CMD_START, 0, cmd, 3) != 3) {
        snprintf(err, el, "start command failed: %s", strerror(errno));
        goto stop;
    }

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
    double stall = 4.0 * (double)usz / cfg->rate;
    if (stall < 1.0) stall = 1.0;
    uint64_t bytes = 0;
    la_stop = 0;

    while (have < n) {
        struct pollfd pf = { .fd = fd, .events = POLLOUT };
        if (poll(&pf, 1, 200) < 0 && errno != EINTR) { snprintf(err, el, "poll: %s", strerror(errno)); goto stop; }
        double now = now_s();
        if (la_stop) { snprintf(err, el, "cancelled"); goto stop; }
        if (now >= tnext) {
            tnext = now + 0.25;
            if (progress && progress(ctx, triggered ? LA_PH_CAPTURE : LA_PH_WAIT, triggered ? have : seen)) {
                snprintf(err, el, "cancelled");
                goto stop;
            }
        }
        if (!triggered && cfg->auto_ms > 0 && (now - t0) * 1000 > cfg->auto_ms) force = 1;
        if (!triggered && cfg->timeout_s > 0 && now - t0 > cfg->timeout_s) {
            snprintf(err, el, "no trigger within %d s", cfg->timeout_s);
            rc = 1;
            goto stop;
        }
        if (bytes == 0 && now - t0 > 3.0) {
            snprintf(err, el, "no samples from the analyzer within 3 s (at a high rate the "
                     "scope may read too slowly and the analyzer stops: try a lower rate)");
            goto stop;
        }
        if (bytes && now - tlast > stall) {
            res->n = (uint32_t)have;
            res->stopped = 1;
            snprintf(err, el, "the analyzer stopped after %llu samples: the scope read too "
                     "slowly (FIFO overflow). Choose a lower sample rate",
                     (unsigned long long)(bytes));
            goto stop;
        }
        /* at most one round of transfers per pass: with samples always
         * waiting, the checks above must still run (timeout, Ctrl-C) */
        struct usbdevfs_urb *u;
        for (int k = 0; k < nurb && have < n && ioctl(fd, USBDEVFS_REAPURBNDELAY, &u) == 0; k++) {
            inflight--;
            if (u->status) {
                snprintf(err, el, "USB transfer error %d (%s)", u->status, strerror(-u->status));
                goto stop;
            }
            const uint8_t *p = u->buffer;
            size_t len = (size_t)u->actual_length;
            if (len && !tfirst) tfirst = now;
            if (len) tlast = now;
            bytes += len;
            for (size_t i = 0; i < len && have < n; i++) {
                uint8_t s = p[i];
                if (!triggered) {
                    /* armed once the samples before the trigger are there */
                    if (!first && seen >= pre && (force || trig_hit(t, prev, s))) {
                        triggered = 1;
                        res->forced = !trig_hit(t, prev, s);
                        /* oldest pre-trigger sample first */
                        if (seen > pre) { rev(buf, 0, ring); rev(buf, ring, pre); rev(buf, 0, pre); }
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
                    continue;
                }
                buf[have++] = s;
            }
            if (have < n) {
                if (ioctl(fd, USBDEVFS_SUBMITURB, u)) {
                    snprintf(err, el, "USB transfer refused: %s", strerror(errno));
                    goto stop;
                }
                inflight++;
            }
        }
    }
    rc = 0;
    res->n = (uint32_t)have;
    res->secs_read = tlast > tfirst ? tlast - tfirst : 0;
    res->bytes_read = bytes;
    /* bytes that arrived after the first transfer, over the time they took */
    if (res->secs_read > 0.05 && bytes > usz)
        res->read_rate = (double)(bytes - usz) / res->secs_read;
stop:
    for (int i = 0; i < nurb && inflight > 0; i++) ioctl(fd, USBDEVFS_DISCARDURB, &urb[i]);
    while (inflight > 0) {
        struct usbdevfs_urb *u;
        if (ioctl(fd, USBDEVFS_REAPURB, &u)) break;
        inflight--;
    }
    free(mem);
out:
    ioctl(fd, USBDEVFS_RELEASEINTERFACE, &ifc);
    close(fd);
    return rc;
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
            fwrite(e[i].data, 1, e[i].len, f) != e[i].len) return -1;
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
    int bad = fn ? fn(f, buf, r, rate) : (fwrite(buf, 1, r->n, f) != r->n ? -1 : 0);
    if (fflush(f) || fsync(fileno(f))) bad = -1;
    if (fclose(f)) bad = -1;
    if (bad || rename(tmp, path)) {
        snprintf(err, el, "writing %s failed", path);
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

static int list(void)
{
    la_dev_t d[8];
    int n = la_find(d, 8);
    if (!n) { puts("No FX2 logic analyzer on the USB port"); return 1; }
    for (int i = 0; i < n; i++)
        printf("%s: %s, %04x:%04x, %s, %s\n", d[i].port, d[i].name, d[i].vid, d[i].pid,
               d[i].speed >= 480 ? "high speed" : "full speed (too slow for most rates)",
               d[i].lafw ? "fx2lafw loaded" : "no firmware yet (loaded at the first capture)");
    return 0;
}

static int cli_progress(void *ctx, int phase, uint64_t got)
{
    (void)ctx; (void)got;
    if (phase == LA_PH_FIRMWARE) fprintf(stderr, "loading fx2lafw...\n");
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
    if (!strcmp(argv[1], "decode")) return cmd_la_decode(argc - 1, argv + 1);
    if (!strcmp(argv[1], "screen")) return la_screen();
    if (!strcmp(argv[1], "lanes")) return cmd_la_lanes(argc - 1, argv + 1);
    if (strcmp(argv[1], "capture")) {
        fprintf(stderr, "usage: dsomod la [list] | la screen | la capture [-r RATE] [-n SAMPLES] [-t TRIGGER] [-p PRE%%]\n"
                        "                 [-w SECONDS] [-o FILE.sr|.vcd|.csv|.bin|-] [--usb] [-q]\n"
                        "       dsomod la lanes 0|1|status|set KEY VALUE\n"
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
    int rc = la_capture(&c, buf, &r, quiet ? NULL : cli_progress, NULL, err, sizeof err);
    if (rc) {
        printf("Capture failed: %s\n", err);
        free(buf);
        return 1;
    }
    klog("la: %u samples at %u Hz", (unsigned)r.n, (unsigned)c.rate);
    if (out && !strcmp(out, "-")) {
        size_t w = fwrite(buf, 1, r.n, stdout);
        free(buf);
        return w == r.n ? 0 : 1;
    }
    if (path[0] && la_save(path, buf, &r, c.rate, err, sizeof err)) {
        printf("Save failed: %s\n", err);
        free(buf);
        return 1;
    }
    if (!quiet) {
        char tt[64];
        la_trigger_text(&c.trig, tt, sizeof tt);
        printf("%s, fx2lafw %u.%u, %s\n", r.dev, r.fw_major, r.fw_minor, r.high_speed ? "high speed" : "full speed");
        printf("%u samples at %u Hz (%.6f s), trigger %s", (unsigned)r.n, (unsigned)c.rate,
               (double)r.n / c.rate, tt);
        if (r.triggered) printf(" at sample %u", (unsigned)r.trig);
        printf("\n");
        if (r.read_rate > 0) printf("read %.0f samples/s\n", r.read_rate);
        uint32_t ed[8];
        la_activity(buf, r.n, ed);
        for (int i = 0; i < 8; i++)
            printf("D%d: %u edges%s", i, (unsigned)ed[i], i == 3 || i == 7 ? "\n" : ", ");
        if (path[0]) printf("saved %s\n", path);
    }
    free(buf);
    return 0;
}
