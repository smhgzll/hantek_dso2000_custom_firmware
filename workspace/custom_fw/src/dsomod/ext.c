/* ext.c - an external module: an ESP32 or RP2040 board that adds readings
 * and I/O (experimental feature EXT, docs/EXT_MODULE.md). Optional: nothing
 * else in dsomod needs it, and it runs only when asked.
 *
 *   dsomod ext status            the link, and the module's HELLO? and CAPS?
 *   dsomod ext read              its readings (READ?), one per line
 *   dsomod ext ask COMMAND...    one command of the protocol, its answer
 *   dsomod ext devices           USB devices that can be a module
 *   dsomod ext show 0|1          the readings in the wave area, every second
 *                                (Utility > Ext Module)
 *   dsomod ext run [--bg]        that, in the foreground
 *
 * The protocol: one command line, one answer line (ext_proto.h of the
 * reference firmware, workspace/ext/). The link, EXT_LINK in dsomod.conf:
 *   usb (default)   the first USB device on the front port that is a USB
 *                   serial port of one of two kinds, driven from here through
 *                   usbfs (neither kernel has USB serial drivers):
 *                   CDC-ACM (RP2040, ESP32-S2/S3/C3 with native USB) or an
 *                   FTDI FT232 (and the emulator's usb-serial). Not CH340 or
 *                   CP210x: use Wi-Fi with those boards.
 *   tcp:HOST:PORT   the module on the network (an ESP32 on Wi-Fi)
 * Every command opens the link, sends, reads the answer line and closes it
 * again, under EXT_LINK_LOCK, so the web page, the console and the job take
 * turns and a module that is unplugged and plugged in again is found again.
 * Nothing is sent to a USB device that does not look like one of those
 * kinds, nor to an interface that a kernel driver holds.
 */
#include "dsomod.h"
#include "overlay.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <linux/usbdevice_fs.h>

#define SYS_USB        "/sys/bus/usb/devices"
#define EXT_TMP        "/tmp/dsomod-ext"
#define EXT_LOCK       "/tmp/dsomod-ext.lock"      /* the job */
#define EXT_LINK_LOCK  "/tmp/dsomod-ext.link"      /* one command at a time */
#define ANS_MAX        256
#define TIMEOUT_MS     2500                        /* FREQ? takes one second */

/* ------------------------------------------------------------- small */
static long long mono_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static long long wall_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static int sysattr(const char *dev, const char *attr, char *out, size_t n)
{
    char p[192];
    snprintf(p, sizeof p, SYS_USB "/%s/%s", dev, attr);
    int r = read_file(p, out, n);
    if (r < 0) { out[0] = 0; return -1; }
    while (r > 0 && (out[r - 1] == '\n' || out[r - 1] == ' ')) out[--r] = 0;
    return 0;
}

void ext_link(char *out, size_t n)
{
    conf_t c = {0};
    conf_load(&c, MAIN_CONF);
    snprintf(out, n, "%s", conf_get(&c, "EXT_LINK", "usb"));
}

/* ------------------------------------------------------------- USB */
enum { L_NONE, L_TCP, L_ACM, L_FTDI };

typedef struct {
    int kind, fd, comm, data;            /* interfaces: CDC comm and data; FTDI: data 0 */
    int busnum, devnum;
    unsigned ep_in, ep_out, maxp;
    char rx[ANS_MAX * 2];
    size_t nrx;
    char what[96];
} link_t;

static int is_ftdi(unsigned vid, unsigned pid)
{
    return vid == 0x0403 && (pid == 0x6001 || pid == 0x6010 || pid == 0x6011 || pid == 0x6014 || pid == 0x6015);
}

/* the bulk endpoints of interface dir (e.g. "1-1:1.1") */
static int bulk_eps(const char *ifdir, unsigned *in, unsigned *out, unsigned *maxp)
{
    char p[192];
    snprintf(p, sizeof p, SYS_USB "/%s", ifdir);
    DIR *d = opendir(p);
    if (!d) return -1;
    struct dirent *e;
    *in = *out = 0;
    *maxp = 64;
    while ((e = readdir(d))) {
        if (strncmp(e->d_name, "ep_", 3)) continue;
        char sub[160], v[32];
        snprintf(sub, sizeof sub, "%.80s/%.60s", ifdir, e->d_name);
        if (sysattr(sub, "type", v, sizeof v) || strcmp(v, "Bulk")) continue;
        unsigned addr = (unsigned)strtoul(e->d_name + 3, NULL, 16);
        if (addr & 0x80) {
            *in = addr;
            if (!sysattr(sub, "wMaxPacketSize", v, sizeof v)) *maxp = (unsigned)strtoul(v, NULL, 16);
        } else *out = addr;
    }
    closedir(d);
    return *in && *out ? 0 : -1;
}

static int has_driver(const char *ifdir)
{
    char p[192];
    struct stat st;
    snprintf(p, sizeof p, SYS_USB "/%s/driver", ifdir);
    return lstat(p, &st) == 0;
}

/* a USB device that can be a module: 0 and l filled, else -1 */
static int usb_check(const char *dev, link_t *l)
{
    char v[64], ifd[96];
    if (sysattr(dev, "idVendor", v, sizeof v)) return -1;
    unsigned vid = (unsigned)strtoul(v, NULL, 16);
    sysattr(dev, "idProduct", v, sizeof v);
    unsigned pid = (unsigned)strtoul(v, NULL, 16);
    memset(l, 0, sizeof *l);
    l->fd = -1;
    sysattr(dev, "busnum", v, sizeof v); l->busnum = atoi(v);
    sysattr(dev, "devnum", v, sizeof v); l->devnum = atoi(v);
    if (is_ftdi(vid, pid)) {
        snprintf(ifd, sizeof ifd, "%.80s:1.0", dev);
        if (has_driver(ifd) || bulk_eps(ifd, &l->ep_in, &l->ep_out, &l->maxp)) return -1;
        l->kind = L_FTDI;
        snprintf(l->what, sizeof l->what, "usb %.24s FTDI %04x:%04x", dev, vid, pid);
        return 0;
    }
    /* CDC-ACM: a communication interface of subclass ACM, then its data
     * interface (class 0a) */
    for (int i = 0; i < 8; i++) {
        char cls[8], sub[8];
        snprintf(ifd, sizeof ifd, "%.80s:1.%d", dev, i);
        if (sysattr(ifd, "bInterfaceClass", cls, sizeof cls) || sysattr(ifd, "bInterfaceSubClass", sub, sizeof sub)) continue;
        /* (protocol ff is RNDIS, a network adapter) */
        if (strcmp(cls, "02") || strcmp(sub, "02") || (!sysattr(ifd, "bInterfaceProtocol", cls, sizeof cls) && !strcmp(cls, "ff"))) continue;
        for (int j = i + 1; j < 9; j++) {
            char dfd[96], dc[8];
            snprintf(dfd, sizeof dfd, "%.80s:1.%d", dev, j);
            if (sysattr(dfd, "bInterfaceClass", dc, sizeof dc) || strcmp(dc, "0a")) continue;
            if (has_driver(ifd) || has_driver(dfd) || bulk_eps(dfd, &l->ep_in, &l->ep_out, &l->maxp)) return -1;
            l->kind = L_ACM;
            l->comm = i;
            l->data = j;
            snprintf(l->what, sizeof l->what, "usb %.24s CDC-ACM %04x:%04x", dev, vid, pid);
            return 0;
        }
    }
    return -1;
}

static int usb_find(link_t *l, int list)
{
    DIR *d = opendir(SYS_USB);
    if (!d) return -1;
    struct dirent *e;
    int n = 0;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.' || strchr(e->d_name, ':') || !strncmp(e->d_name, "usb", 3)) continue;
        link_t t;
        if (usb_check(e->d_name, &t)) continue;
        if (list) printf("%s\n", t.what);
        if (!n++ && l) *l = t;
        if (!list) break;
    }
    closedir(d);
    return n ? 0 : -1;
}

/* /dev/bus/usb/BBB/DDD, made in /tmp if mdev did not make it (as la.c) */
static int open_node(int bus, int dev)
{
    char p[64];
    snprintf(p, sizeof p, "/dev/bus/usb/%03d/%03d", bus, dev);
    int fd = open(p, O_RDWR | O_CLOEXEC);
    if (fd >= 0 || errno != ENOENT) return fd;
    mkdir(EXT_TMP, 0700);
    snprintf(p, sizeof p, EXT_TMP "/usbdev");
    unlink(p);
    if (mknod(p, S_IFCHR | 0600, makedev(189, (bus - 1) * 128 + dev - 1))) return -1;
    fd = open(p, O_RDWR | O_CLOEXEC);
    unlink(p);
    return fd;
}

static int ctrl(int fd, uint8_t rt, uint8_t req, uint16_t val, uint16_t idx, void *data, uint16_t len)
{
    struct usbdevfs_ctrltransfer c = {
        .bRequestType = rt, .bRequest = req, .wValue = val, .wIndex = idx,
        .wLength = len, .timeout = 1000, .data = data,
    };
    return ioctl(fd, USBDEVFS_CONTROL, &c);
}

static int usb_open(link_t *l, char *err, size_t el)
{
    l->fd = open_node(l->busnum, l->devnum);
    if (l->fd < 0) { snprintf(err, el, "cannot open the USB device (%s)", strerror(errno)); return -1; }
    unsigned ifc = (unsigned)l->data;
    if (ioctl(l->fd, USBDEVFS_CLAIMINTERFACE, &ifc)) {
        snprintf(err, el, "cannot claim the USB interface (%s)", strerror(errno));
        close(l->fd); l->fd = -1;
        return -1;
    }
    if (l->kind == L_ACM) {
        unsigned ci = (unsigned)l->comm;
        ioctl(l->fd, USBDEVFS_CLAIMINTERFACE, &ci);
        /* 115200 8N1, then DTR on and RTS off: an ESP32 with native USB
         * resets when RTS goes on without DTR */
        uint8_t lc[7] = { 0x00, 0xc2, 0x01, 0x00, 0, 0, 8 };
        ctrl(l->fd, 0x21, 0x20, 0, (uint16_t)l->comm, lc, sizeof lc);
        ctrl(l->fd, 0x21, 0x22, 0x0001, (uint16_t)l->comm, NULL, 0);
    } else {
        ctrl(l->fd, 0x40, 0, 0, 0, NULL, 0);            /* reset */
        ctrl(l->fd, 0x40, 1, 0x0101, 0, NULL, 0);       /* DTR on */
        ctrl(l->fd, 0x40, 2, 0, 0, NULL, 0);            /* no flow control */
        ctrl(l->fd, 0x40, 3, 26, 0, NULL, 0);           /* 3 MHz / 26: 115200 */
        ctrl(l->fd, 0x40, 4, 8, 0, NULL, 0);            /* 8N1 */
    }
    return 0;
}

static void usb_close(link_t *l)
{
    if (l->fd < 0) return;
    unsigned ifc = (unsigned)l->data;
    ioctl(l->fd, USBDEVFS_RELEASEINTERFACE, &ifc);
    if (l->kind == L_ACM) { unsigned ci = (unsigned)l->comm; ioctl(l->fd, USBDEVFS_RELEASEINTERFACE, &ci); }
    close(l->fd);
    l->fd = -1;
}

/* bytes from the device into l->rx; 0 when none came within ms */
static int usb_read(link_t *l, int ms)
{
    uint8_t b[512];
    struct usbdevfs_bulktransfer t = { .ep = l->ep_in, .len = sizeof b, .timeout = (unsigned)(ms > 0 ? ms : 1), .data = b };
    int r = ioctl(l->fd, USBDEVFS_BULK, &t);
    if (r < 0) return errno == ETIMEDOUT ? 0 : -1;
    size_t got = 0;
    if (l->kind == L_FTDI) {                      /* 2 status bytes start each packet */
        unsigned mp = l->maxp ? l->maxp : 64;
        for (int p = 0; p < r; p += (int)mp) {
            int k = r - p < (int)mp ? r - p : (int)mp;
            for (int i = 2; i < k && l->nrx < sizeof l->rx - 1; i++) l->rx[l->nrx++] = (char)b[p + i], got++;
        }
    } else {
        for (int i = 0; i < r && l->nrx < sizeof l->rx - 1; i++) l->rx[l->nrx++] = (char)b[i], got++;
    }
    return (int)got;
}

static int usb_write(link_t *l, const char *s, size_t n)
{
    struct usbdevfs_bulktransfer t = { .ep = l->ep_out, .len = (unsigned)n, .timeout = 1000, .data = (void *)s };
    return ioctl(l->fd, USBDEVFS_BULK, &t) == (int)n ? 0 : -1;
}

/* ------------------------------------------------------------- TCP */
static int tcp_open(link_t *l, const char *spec, char *err, size_t el)
{
    char host[96], derr[96];
    const char *hp = spec + 4, *colon = strrchr(hp, ':');
    int port = colon ? atoi(colon + 1) : 0;
    if (!colon || colon == hp || (size_t)(colon - hp) >= sizeof host || port < 1 || port > 65535) {
        snprintf(err, el, "EXT_LINK: tcp:HOST:PORT");
        return -1;
    }
    memcpy(host, hp, (size_t)(colon - hp));
    host[colon - hp] = 0;
    struct sockaddr_in sa = { .sin_family = AF_INET, .sin_port = htons((uint16_t)port) };
    uint32_t a;
    if (!inet_aton(host, &sa.sin_addr)) {
        if (dns_lookup(host, &a, 1, derr, sizeof derr) < 1) { snprintf(err, el, "no address for %.40s: %.60s", host, derr); return -1; }
        sa.sin_addr.s_addr = a;
    }
    int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    int rc = fd < 0 ? -1 : connect(fd, (struct sockaddr *)&sa, sizeof sa);
    if (rc && errno == EINPROGRESS) {
        struct pollfd p = { .fd = fd, .events = POLLOUT };
        int e = 0;
        socklen_t sl = sizeof e;
        rc = poll(&p, 1, 2000) == 1 && !getsockopt(fd, SOL_SOCKET, SO_ERROR, &e, &sl) && !e ? 0 : -1;
        if (rc) errno = e ? e : ETIMEDOUT;
    }
    if (rc) { snprintf(err, el, "cannot reach %.70s (%s)", hp, strerror(errno)); if (fd >= 0) close(fd); return -1; }
    l->kind = L_TCP;
    l->fd = fd;
    snprintf(l->what, sizeof l->what, "tcp %.80s", hp);
    return 0;
}

static int tcp_read(link_t *l, int ms)
{
    struct pollfd p = { .fd = l->fd, .events = POLLIN };
    if (poll(&p, 1, ms) != 1) return 0;
    ssize_t r = recv(l->fd, l->rx + l->nrx, sizeof l->rx - 1 - l->nrx, 0);
    if (r <= 0) return -1;
    l->nrx += (size_t)r;
    return (int)r;
}

static int tcp_write(link_t *l, const char *s, size_t n)
{
    size_t o = 0;
    long long end = mono_ms() + 1000;
    while (o < n) {
        ssize_t w = send(l->fd, s + o, n - o, MSG_NOSIGNAL);
        if (w > 0) { o += (size_t)w; continue; }
        if (w < 0 && errno != EAGAIN) return -1;
        struct pollfd p = { .fd = l->fd, .events = POLLOUT };
        if (mono_ms() > end || poll(&p, 1, 200) < 0) return -1;
    }
    return 0;
}

/* ------------------------------------------------------------- link */
static int link_open(link_t *l, char *err, size_t el)
{
    char spec[96];
    ext_link(spec, sizeof spec);
    memset(l, 0, sizeof *l);
    l->fd = -1;
    if (!strncmp(spec, "tcp:", 4)) return tcp_open(l, spec, err, el);
    if (strcmp(spec, "usb")) { snprintf(err, el, "EXT_LINK: usb or tcp:HOST:PORT, not %.40s", spec); return -1; }
    if (usb_find(l, 0)) { snprintf(err, el, "no module on USB (CDC-ACM or FTDI)"); return -1; }
    return usb_open(l, err, el);
}

static void link_close(link_t *l)
{
    if (l->kind == L_TCP) { if (l->fd >= 0) close(l->fd); l->fd = -1; }
    else usb_close(l);
}

static int link_read(link_t *l, int ms) { return l->kind == L_TCP ? tcp_read(l, ms) : usb_read(l, ms); }
static int link_write(link_t *l, const char *s, size_t n) { return l->kind == L_TCP ? tcp_write(l, s, n) : usb_write(l, s, n); }

/* one command, its answer line. 0: answered (ans may be "ERR ..."), -1: err */
int ext_ask(const char *cmd, char *ans, size_t an, char *err, size_t el)
{
    ans[0] = 0;
    size_t cl = strlen(cmd);
    if (!cl || cl > 200) { snprintf(err, el, "a command of 1 to 200 characters"); return -1; }
    for (size_t i = 0; i < cl; i++)
        if (cmd[i] < 32 || cmd[i] > 126) { snprintf(err, el, "printable ASCII only"); return -1; }
    int lk = open(EXT_LINK_LOCK, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (lk >= 0) while (flock(lk, LOCK_EX) && errno == EINTR) {}
    link_t l;
    int rc = link_open(&l, err, el);
    if (!rc) {
        /* what is left from before (a late answer) goes */
        while (link_read(&l, 30) > 0 && l.nrx < sizeof l.rx / 2) {}
        l.nrx = 0;
        char line[210];
        int n = snprintf(line, sizeof line, "%s\n", cmd);
        if (link_write(&l, line, (size_t)n)) { snprintf(err, el, "cannot send to the module (%s)", l.what); rc = -1; }
        long long end = mono_ms() + TIMEOUT_MS;
        char *nl = NULL;
        while (!rc && !(nl = memchr(l.rx, '\n', l.nrx))) {
            int left = (int)(end - mono_ms());
            if (left <= 0) { snprintf(err, el, "no answer from the module (%s)", l.what); rc = -1; break; }
            if (link_read(&l, left < 200 ? left : 200) < 0) { snprintf(err, el, "the link closed (%s)", l.what); rc = -1; }
        }
        if (!rc) {
            size_t k = (size_t)(nl - l.rx);
            while (k && (l.rx[k - 1] == '\r' || l.rx[k - 1] == ' ')) k--;
            if (k >= an) k = an - 1;
            memcpy(ans, l.rx, k);
            ans[k] = 0;
        }
        link_close(&l);
    }
    if (lk >= 0) close(lk);
    return rc;
}

/* ------------------------------------------------------------- readings */
typedef ext_reading_t reading_t;

/* "name=value unit;..." -> r[]; how many */
int ext_parse(const char *s, ext_reading_t *r, int max)
{
    int n = 0;
    while (*s && n < max) {
        const char *end = strchr(s, ';'), *eq = strchr(s, '=');
        if (!end) end = s + strlen(s);
        if (eq && eq < end) {
            reading_t *x = &r[n];
            memset(x, 0, sizeof *x);
            size_t nl = (size_t)(eq - s);
            snprintf(x->name, sizeof x->name, "%.*s", (int)(nl < 15 ? nl : 15), s);
            const char *v = eq + 1, *sp = memchr(v, ' ', (size_t)(end - v));
            size_t vl = (size_t)((sp ? sp : end) - v);
            snprintf(x->value, sizeof x->value, "%.*s", (int)(vl < 23 ? vl : 23), v);
            if (sp) snprintf(x->unit, sizeof x->unit, "%.*s", (int)((size_t)(end - sp - 1) < 11 ? (size_t)(end - sp - 1) : 11), sp + 1);
            n++;
        }
        s = *end ? end + 1 : end;
    }
    return n;
}

/* ------------------------------------------------------------- the job */
typedef struct { int shown, pid; char hello[96], error[96]; } estate_t;

static void state_write(const estate_t *s)
{
    char tmp[64];
    snprintf(tmp, sizeof tmp, "%s.%d", EXT_STATE, (int)getpid());
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    fprintf(f, "# dsomod external module (ext.c)\nSHOWN=%d\nPID=%d\nHELLO=%s\nERROR=%s\n", s->shown, s->pid, s->hello, s->error);
    if (fclose(f) || rename(tmp, EXT_STATE)) unlink(tmp);
}

static void state_read(estate_t *s)
{
    memset(s, 0, sizeof *s);
    conf_t c = {0};
    if (conf_load(&c, EXT_STATE)) return;
    s->shown = (int)conf_int(&c, "SHOWN", 0);
    s->pid = (int)conf_int(&c, "PID", 0);
    snprintf(s->hello, sizeof s->hello, "%s", conf_get(&c, "HELLO", ""));
    snprintf(s->error, sizeof s->error, "%s", conf_get(&c, "ERROR", ""));
}

static int ext_alive(void)
{
    int fd = open(EXT_LOCK, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (fd < 0) return 0;
    int busy = flock(fd, LOCK_EX | LOCK_NB) && errno == EWOULDBLOCK;
    close(fd);
    return busy;
}
int ext_busy(void) { return ext_alive(); }

static volatile sig_atomic_t g_stop;
static void on_stop(int s) { (void)s; g_stop = 1; }

static void nap_ms(long ms)
{
    long long end = mono_ms() + ms;
    while (!g_stop && mono_ms() < end) {
        struct timespec t = { 0, 50 * 1000000L };
        nanosleep(&t, NULL);
    }
}

static void show(ovl_t *o, const char *title, const reading_t *r, int n, const char *err)
{
    if (!o) return;
    ovl_panel_t *p = ovl_begin(o, OVL_P_EXT);
    uint32_t seq = p->seq;
    memset(p, 0, sizeof *p);
    p->seq = seq;
    ovl_line(p, 0, 0x88c0d0, "%.40s", title);
    if (err) ovl_line(p, 1, 0xff5a5a, "%.46s", err);
    else for (int i = 0; i < n && i + 1 < OVL_LINES; i++)
        ovl_line(p, i + 1, 0xe5e9f0, "%-12.12s %10.23s %.11s", r[i].name, r[i].value, r[i].unit);
    p->corner = OVL_TL; p->box = OVL_BOX_DIM; p->ttl = 5; p->show = 1;
    ovl_end(o, OVL_P_EXT);
}

/* "DSOMOD-EXT 1 board version" -> "Ext: board version" */
static void title_of(const char *hello, char *out, size_t n)
{
    int v = 0;
    char b[40] = "", ver[24] = "";
    if (sscanf(hello, "DSOMOD-EXT %d %39s %23s", &v, b, ver) >= 2) snprintf(out, n, "Ext: %.30s %.20s", b, ver);
    else snprintf(out, n, "Ext");
}

static int job(int bg)
{
    int lk = open(EXT_LOCK, O_RDWR | O_CREAT | O_CLOEXEC, 0644);
    if (lk < 0 || flock(lk, LOCK_EX | LOCK_NB)) {
        if (!bg) fprintf(stderr, "ext: the readings are shown already; dsomod ext show 0 first\n");
        return 1;
    }
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_stop;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);
    ovl_t *o = ovl_map();
    estate_t st = { .shown = 1, .pid = (int)getpid() };
    state_write(&st);
    char title[64] = "Ext", ans[ANS_MAX], err[128];
    int hello = 0;
    while (!g_stop) {
        err[0] = 0;
        if (!hello) {
            if (!ext_ask("HELLO?", ans, sizeof ans, err, sizeof err) && !strncmp(ans, "DSOMOD-EXT ", 11)) {
                hello = 1;
                snprintf(st.hello, sizeof st.hello, "%.95s", ans);
                st.error[0] = 0;
                title_of(ans, title, sizeof title);
                state_write(&st);
            } else {
                if (!err[0] || !strncmp(ans, "ERR", 3)) snprintf(err, sizeof err, "not a dsomod module: %.60s", ans);
                snprintf(st.error, sizeof st.error, "%.95s", err);
                state_write(&st);
                show(o, "Ext", NULL, 0, err);
                if (!bg) fprintf(stderr, "ext: %s\n", err);
                nap_ms(2000);
                continue;
            }
        }
        if (ext_ask("READ?", ans, sizeof ans, err, sizeof err) || !strncmp(ans, "ERR", 3)) {
            if (!strncmp(ans, "ERR", 3)) snprintf(err, sizeof err, "%.100s", ans);
            hello = 0;                           /* plugged out: ask again who it is */
            snprintf(st.error, sizeof st.error, "%.95s", err);
            state_write(&st);
            show(o, title, NULL, 0, err);
            if (!bg) fprintf(stderr, "ext: %s\n", err);
            nap_ms(2000);
            continue;
        }
        char line[ANS_MAX + 32];
        int k = snprintf(line, sizeof line, "%lld\n%s\n", wall_ms(), ans);
        char tmp[64];
        snprintf(tmp, sizeof tmp, EXT_READ ".%d", (int)getpid());
        FILE *f = fopen(tmp, "w");
        if (f) {
            int ok = fwrite(line, 1, (size_t)k, f) == (size_t)k;
            if (fclose(f) || !ok || rename(tmp, EXT_READ)) unlink(tmp);
        }
        if (st.error[0]) { st.error[0] = 0; state_write(&st); }
        reading_t r[8];
        int n = ext_parse(ans, r, 8);
        show(o, title, r, n, NULL);
        if (!bg) { printf("%s\n", ans); fflush(stdout); }
        nap_ms(1000);
    }
    if (o) ovl_hide(o, OVL_P_EXT);
    st.shown = 0;
    st.pid = 0;
    state_write(&st);
    menu_sync();
    close(lk);
    return 0;
}

/* ------------------------------------------------------------- commands */
static int start(void)
{
    estate_t was;
    state_read(&was);
    for (int i = 0; i < 70 && !was.shown && ext_alive(); i++) {   /* a job that is stopping */
        struct timespec t = { 0, 50 * 1000000L };
        nanosleep(&t, NULL);
    }
    if (ext_alive()) { puts("Ext Module: shown already"); return 0; }
    char self[256] = "/usr/bin/dsomod";
    ssize_t k = readlink("/proc/self/exe", self, sizeof self - 1);
    if (k > 0) self[k] = 0;
    estate_t s = { .shown = 1 };
    state_write(&s);
    fflush(stdout);
    pid_t p = fork();
    if (p < 0) { s.shown = 0; state_write(&s); puts("Ext Module: cannot start"); return 1; }
    if (p == 0) {
        setsid();
        if (fork() == 0) {
            int nul = open("/dev/null", O_RDWR);
            if (nul >= 0) { dup2(nul, 0); dup2(nul, 1); dup2(nul, 2); if (nul > 2) close(nul); }
            execl(self, "dsomod", "ext", "run", "--bg", (char *)NULL);
            _exit(127);
        }
        _exit(0);
    }
    waitpid(p, NULL, 0);
    menu_sync();                                /* (when the web page or the console turned it on) */
    char spec[96];
    ext_link(spec, sizeof spec);
    printf("Ext Module: readings every second (%s)\n", spec);
    return 0;
}

static int stop(int wait)
{
    estate_t s;
    state_read(&s);
    if (ext_alive() && s.pid > 1) kill(s.pid, SIGTERM);
    s.shown = 0;
    state_write(&s);
    if (wait) for (int i = 0; i < 100 && ext_alive(); i++) { struct timespec t = { 0, 50 * 1000000L }; nanosleep(&t, NULL); }
    else { ovl_t *o = ovl_map(); if (o) ovl_hide(o, OVL_P_EXT); }
    menu_sync();
    puts("Ext Module: off");
    return 0;
}

int ext_switch(const char *v)
{
    if (v && !strcmp(v, "0")) return stop(0);
    if (v && !strcmp(v, "1")) return start();
    puts("usage: dsomod native ext 0|1");
    return 2;
}

static void usage(void)
{
    fprintf(stderr, "usage: dsomod ext status | read | ask COMMAND... | devices | show 0|1 | run [--bg]\n");
}

int cmd_ext(int argc, char **argv)
{
    const char *c = argc > 1 ? argv[1] : "status";
    char ans[ANS_MAX], err[160];
    if (!strcmp(c, "devices")) {
        if (usb_find(NULL, 1)) puts("no USB device that can be a module (CDC-ACM or FTDI)");
        return 0;
    }
    if (!strcmp(c, "status")) {
        char spec[96];
        ext_link(spec, sizeof spec);
        estate_t s;
        state_read(&s);
        printf("link: %s%s\n", spec, ext_alive() ? " (readings shown)" : "");
        if (ext_ask("HELLO?", ans, sizeof ans, err, sizeof err)) { printf("module: %s\n", err); return 1; }
        printf("module: %s\n", ans);
        if (!ext_ask("CAPS?", ans, sizeof ans, err, sizeof err)) printf("can: %s\n", ans);
        return strncmp(ans, "ERR", 3) ? 0 : 1;
    }
    if (!strcmp(c, "read")) {
        if (ext_ask("READ?", ans, sizeof ans, err, sizeof err)) { fprintf(stderr, "ext: %s\n", err); return 1; }
        if (!strncmp(ans, "ERR", 3)) { fprintf(stderr, "ext: %s\n", ans); return 1; }
        reading_t r[8];
        int n = ext_parse(ans, r, 8);
        for (int i = 0; i < n; i++) printf("%-12s %s %s\n", r[i].name, r[i].value, r[i].unit);
        return 0;
    }
    if (!strcmp(c, "ask")) {
        if (argc < 3) { usage(); return 2; }
        char cmd[210] = "";
        for (int i = 2; i < argc; i++) {
            size_t l = strlen(cmd);
            snprintf(cmd + l, sizeof cmd - l, "%s%s", i > 2 ? " " : "", argv[i]);
        }
        if (ext_ask(cmd, ans, sizeof ans, err, sizeof err)) { fprintf(stderr, "ext: %s\n", err); return 1; }
        puts(ans);
        return strncmp(ans, "ERR", 3) ? 0 : 1;
    }
    if (!strcmp(c, "show")) return ext_switch(argc > 2 ? argv[2] : NULL);
    if (!strcmp(c, "run")) return job(argc > 2 && !strcmp(argv[2], "--bg"));
    usage();
    return 2;
}
