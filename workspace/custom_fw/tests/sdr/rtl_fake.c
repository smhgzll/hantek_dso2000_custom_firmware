/* rtl_fake.c - the RTL-SDR driver (rtl.c, rtlrx.c) against a made-up stick at a made-up USB port that behaves like the
 * scope's (docs/RTLSDR.md): while transfers for samples are on the way a command fails, as was seen on a real one. rtl.c is
 * built in here with its ioctl() and open() led to this file. */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/usbdevice_fs.h>
#include <math.h>
#include <poll.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <time.h>
#include <unistd.h>

static int fake_ioctl(int fd, unsigned long q, ...);
static int fake_open(const char *p, int fl, ...);
static DIR *fake_opendir(const char *p);
static struct dirent *fake_readdir(DIR *d);
static int fake_closedir(DIR *d);
#define ioctl fake_ioctl
#define open fake_open
#define opendir fake_opendir
#define readdir fake_readdir
#define closedir fake_closedir
#include "rtl.c"
#include "rtlrx.c"
#undef ioctl
#undef open
#undef opendir
#undef readdir
#undef closedir

static struct {
    struct usbdevfs_urb *q[200], *done[200];
    int nq, nd, most, starts;            /* starts: times that a transfer became the first one */
    int cmds, during, fail_quiet, claimed_by_other, taken, plugged, halted;
    double t;                            /* when the last block was full */
    double rate;
    uint8_t reg[256], at;
    unsigned seed;
} F = { .plugged = 1, .rate = 1.92e6, .seed = 1 };
static double clk(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec + t.tv_nsec * 1e-9; }

static void run(void)                    /* what came until now */
{
    double t = clk();
    while (F.nq && t - F.t >= URB_N / F.rate) {
        struct usbdevfs_urb *u = F.q[0];
        for (int i = 0; i < URB_N; i++) { F.seed = F.seed * 1103515245u + 12345u; ((uint8_t *)u->buffer)[i] = (uint8_t)(120 + (F.seed >> 16 & 15)); }
        u->actual_length = URB_N; u->status = 0;
        F.done[F.nd++] = u;
        memmove(F.q, F.q + 1, (size_t)--F.nq * sizeof *F.q);
        if (F.nq) F.starts++;
        F.t += URB_N / F.rate;
    }
    if (!F.nq) F.t = t;
}
static int fake_ioctl(int fd, unsigned long q, ...)
{
    va_list a;
    va_start(a, q); void *p = va_arg(a, void *); va_end(a);
    (void)fd;
    if (!F.plugged) { errno = ENODEV; return -1; }
    run();
    if (q == USBDEVFS_CONTROL) {
        struct usbdevfs_ctrltransfer *c = p;
        F.cmds++;
        if (F.nq) { F.during++; errno = EPIPE; return -1; }              /* as the scope's port, but every time */
        if (F.fail_quiet > 0) { F.fail_quiet--; errno = ETIMEDOUT; return -1; }
        if (c->bRequestType == 0xc0) {
            memset(c->data, 0, c->wLength);
            if (c->wIndex == IICB << 8) for (int i = 0; i < c->wLength; i++) ((uint8_t *)c->data)[i] = i + F.at == 0 ? 0x69 : 0x02;       /* the R820T, locked */
        } else if (c->wIndex == (IICB << 8 | 0x10) && c->wLength) F.at = c->wLength == 1 ? *(uint8_t *)c->data : 0;
        return c->wLength;
    }
    if (q == USBDEVFS_SUBMITURB) { F.q[F.nq++] = p; if (F.nq == 1) { F.t = clk(); F.starts++; } if (F.nq > F.most) F.most = F.nq; return 0; }
    if (q == USBDEVFS_DISCARDURB) {
        for (int i = 0; i < F.nq; i++) if (F.q[i] == p) {
            F.q[i]->status = -ENOENT; F.done[F.nd++] = F.q[i];
            memmove(F.q + i, F.q + i + 1, (size_t)(--F.nq - i) * sizeof *F.q);
            if (!i && F.nq) F.starts++;
            return 0;
        }
        errno = EINVAL; return -1;
    }
    if (q == USBDEVFS_REAPURBNDELAY) {
        if (!F.nd) { errno = EAGAIN; return -1; }
        *(struct usbdevfs_urb **)p = F.done[0];
        memmove(F.done, F.done + 1, (size_t)--F.nd * sizeof *F.done);
        return 0;
    }
    if (q == USBDEVFS_CLAIMINTERFACE) { if (F.claimed_by_other) { errno = EBUSY; return -1; } return 0; }
    if (q == USBDEVFS_GETDRIVER) { strcpy(((struct usbdevfs_getdriver *)p)->driver, F.claimed_by_other == 1 ? "usbfs" : "dvb_usb_rtl28xxu"); return 0; }
    if (q == USBDEVFS_IOCTL) { if (((struct usbdevfs_ioctl *)p)->ioctl_code == USBDEVFS_DISCONNECT) { F.taken++; F.claimed_by_other = 0; } return 0; }
    if (q == USBDEVFS_CLEAR_HALT) { if (F.nq) F.during++; F.halted++; return 0; }
    return 0;
}
static int fake_open(const char *p, int fl, ...)
{
    static const char *const V[][2] = { { "/idVendor", "0bda\n" }, { "/idProduct", "2838\n" }, { "/product", "made up\n" }, { "/busnum", "1\n" }, { "/devnum", "7\n" } };
    (void)fl;
    if (!strncmp(p, "/dev/bus/usb/", 13)) return open("/dev/null", O_RDWR);
    for (unsigned i = 0; i < 5; i++) if (strlen(p) > strlen(V[i][0]) && !strcmp(p + strlen(p) - strlen(V[i][0]), V[i][0])) {
        int f[2];
        if (pipe(f)) return -1;
        if (write(f[1], V[i][1], strlen(V[i][1])) < 0) return -1;
        close(f[1]);
        return f[0];
    }
    errno = ENOENT;
    return -1;
}
static int g_ent;
static DIR *fake_opendir(const char *p) { (void)p; g_ent = 0; return (DIR *)&g_ent; }
static struct dirent *fake_readdir(DIR *d) { static struct dirent e; (void)d; strcpy(e.d_name, "1-1"); return g_ent++ || !F.plugged ? NULL : &e; }
static int fake_closedir(DIR *d) { (void)d; return 0; }

static int g_bad;
static void ok(int yes, const char *what) { printf("%s  %s\n", yes ? "ok  " : "FAIL", what); g_bad += !yes; }

int main(void)
{
    char err[96] = "";
    static int16_t iq[2 * 200000];
    int lost, n, k;
    unsigned c, a, f; int e;

    ok(!rx_open(err, sizeof err), "opens");
    if (*err) puts(err);
    ok(!F.during, "no command while samples are on the way");
    ok(rx_sweep(87.5e6, 108e6) > 20, "a sweep begins");
    F.most = 0;
    while ((k = rx_step()) > 0) {}
    ok(!k && rx_map(&(double){ 0 }, &n), "and gives a map");
    ok(F.most <= 14, "with few transfers");
    F.starts = 0;
    ok(!rx_listen(94e6, RD_FM) && F.nq == 96, "a channel, with all of them");
    ok(F.starts <= 3, "stopping and starting begins no transfer in vain");
    double t = clk(); int got = 0, holes = 0;
    while (clk() - t < 1.5) { n = rx_pairs(iq, 200000, &lost); if (n < 0) break; got += n; holes += lost; usleep(15000); }
    ok(n >= 0 && fabs(got / (240000 * 1.5) - 1) < 0.03 && !holes, "1.5 s come whole");
    usleep(900000);                      /* (the transfers hold 0.8 s) */
    for (k = holes = 0; k < 40; k++) { n = rx_pairs(iq, 9000, &lost); holes += lost == 1; usleep(1000); }
    ok(holes >= 1, "a reader that is too slow is told so");
    rx_listen(94e6, RD_FM);
    t = clk(); holes = 0;
    while (clk() - t < 3) { n = rx_pairs(iq, 9000, &lost); if (n < 0) break; holes += lost == 1; usleep(60000); }
    ok(holes >= 2, "also one that was never through with all");
    rx_listen(94e6, RD_FM);
    t = clk(); while (clk() - t < 0.3) { rx_pairs(iq, 200000, &lost); usleep(15000); }
    rx_set(207, 0);
    n = rx_pairs(iq, 200000, &lost);
    ok(n >= 0 && lost == 2 && rx_gain() == 207, "another gain: a pause that is known");
    t = clk(); holes = 0;
    while (clk() - t < 0.8) { n = rx_pairs(iq, 200000, &lost); if (n < 0) break; holes += lost; usleep(15000); }
    ok(n >= 0 && !holes, "and none after it");
    rx_trouble(&c, &a, &f, &e);
    ok(!F.during && !a && !f && c > 300, "still no command while samples are on the way");
    F.fail_quiet = 2;
    ok(!rx_listen(95e6, 3), "a command that fails twice is given again");
    F.fail_quiet = 3;
    ok(!rx_listen(95e6, 12) || !rx_is(), "one that goes on failing does not hang");
    if (!rx_is()) rx_open(err, sizeof err);
    rx_listen(98e6, 3);
    F.plugged = 0;
    usleep(50000);
    ok(rx_pairs(iq, 200000, &lost) < 0 && !rx_is(), "pulled out");
    F.nq = F.nd = 0;
    ok(rx_open(err, sizeof err) && strstr(err, "No RTL-SDR stick"), "and gone");
    F.plugged = 1; F.claimed_by_other = 1; F.taken = 0;
    ok(rx_open(err, sizeof err) && strstr(err, "Another program") && !F.taken, "it is not taken away from another program");
    F.claimed_by_other = 2;
    ok(!rx_open(err, sizeof err) && F.taken == 1, "but from a PC's television driver");
    rx_close();
    ok(!F.nq, "closed, nothing on the way");
    printf("%s\n", g_bad ? "rtl_fake: FAILED" : "rtl_fake: all ok");
    return g_bad != 0;
}
