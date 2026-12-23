/* cam.c - a USB camera on the front port: finds it, loads its driver, takes
 * its pictures (docs/CAMERA.md).
 *
 * The driver is Linux's own uvcvideo, as modules next to the network kernel
 * (kernel/build_cam.sh). The scope's USB controller has room for packets of
 * 512 bytes only, most cameras send 1024: dsomod_usbfifo.ko joins two of its
 * buffers (cam_place()). Both are loaded while the camera screen is open and
 * go again with it.
 * On a PC (tests/cam/cam_host.c) the same code reads any /dev/video*. */
#include "cam.h"
#include "dsomod.h"
#include "mjpeg.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/videodev2.h>
#include <poll.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/klog.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/sysmacros.h>
#include <time.h>
#include <unistd.h>

#define USB_DEVS "/sys/bus/usb/devices"
#define V4L      "/sys/class/video4linux"

/* --------------------------------------------------------------- the log */
void cam_log(const char *fmt, ...)
{
    static int lines;
    FILE *f = fopen(CAM_LOG, lines++ ? "a" : "w");
    struct timespec t;
    va_list a;
    if (!f) return;
    clock_gettime(CLOCK_MONOTONIC, &t);
    fprintf(f, "[%ld.%03ld] ", (long)t.tv_sec, t.tv_nsec / 1000000);
    va_start(a, fmt);
    vfprintf(f, fmt, a);
    va_end(a);
    fputc('\n', f);
    fclose(f);
}

void cam_log_system(void)
{
    static char b[65536];
    int n = klogctl(3, b, sizeof b - 1);             /* SYSLOG_ACTION_READ_ALL */
    if (n <= 0) return;
    b[n] = 0;
    char *keep[60];
    int k = 0;
    for (char *l = strtok(b, "\n"); l; l = strtok(NULL, "\n")) {
        if (strstr(l, "SerialNumber")) continue;     /* (nobody needs to know) */
        if (strstr(l, "usb") || strstr(l, "musb") || strstr(l, "uvc") || strstr(l, "video") || strstr(l, "Unknown symbol") || strstr(l, "Oops") || strstr(l, "Unable to handle"))
            keep[k++ % 60] = l;
    }
    for (int i = k > 60 ? k - 60 : 0; i < k; i++) cam_log("kernel: %s", keep[i % 60]);
}

/* how the last thing at the port went, from the kernel's messages: 0 well, or
 * it is gone; 1 it did not answer; 2 the power of the port gave way */
int cam_usb_trouble(void)
{
    static char b[65536];
    int n = klogctl(3, b, sizeof b - 1), r = 0;
    if (n <= 0) return 0;
    b[n] = 0;
    for (char *l = strtok(b, "\n"); l; l = strtok(NULL, "\n")) {
        if (strstr(l, "USB disconnect") || (strstr(l, "usb ") && strstr(l, " new "))) r = 0;
        else if (strstr(l, "VBUS_ERROR") || strstr(l, "over-current")) r = 2;
        else if (!r && strstr(l, "usb ") && (strstr(l, "descriptor read") || strstr(l, "not accepting address") || strstr(l, "unable to enumerate") || strstr(l, "can't set config") || strstr(l, "can't read configurations"))) r = 1;
    }
    return r;
}
void cam_log_keep(void)
{
    static char b[24576];
    FILE *f = fopen(CAM_LOG, "r");
    if (!f) return;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, n > (long)sizeof b ? n - (long)sizeof b : 0, SEEK_SET);
    size_t m = fread(b, 1, sizeof b, f);
    fclose(f);
    f = fopen(CAM_LAST ".new", "w");
    if (!f) return;
    int bad = fwrite(b, 1, m, f) != m;
    bad |= fclose(f) != 0;
    if (bad || rename(CAM_LAST ".new", CAM_LAST)) unlink(CAM_LAST ".new");
}

/* ------------------------------------------------------- what is there */
static int attr(const char *dir, const char *dev, const char *name, char *b, size_t n)
{
    char p[384];
    snprintf(p, sizeof p, "%s/%s/%s", dir, dev, name);
    b[0] = 0;
    if (read_file(p, b, n) < 0) return -1;
    b[strcspn(b, "\r\n")] = 0;
    return 0;
}

void cam_look(cam_usb_t *u)
{
    DIR *d = opendir(USB_DEVS);
    struct dirent *e;
    char b[64], port[32] = "", oth[32] = "";
    memset(u, 0, sizeof *u);
    while (d && (e = readdir(d))) {
        char *colon = strchr(e->d_name, ':');
        if (e->d_name[0] == '.' || !strncmp(e->d_name, "usb", 3) || strlen(e->d_name) >= sizeof port) continue;
        if (!colon) {
            if (attr(USB_DEVS, e->d_name, "bDeviceClass", b, sizeof b) || !strcmp(b, "09")) continue;
            snprintf(oth, sizeof oth, "%.31s", e->d_name);
            u->other = 1;
        } else if (!attr(USB_DEVS, e->d_name, "bInterfaceClass", b, sizeof b) && !strcmp(b, "0e")) {
            snprintf(port, sizeof port, "%.*s", (int)(colon - e->d_name), e->d_name);
            u->there = 1;
        }
    }
    if (d) closedir(d);
    const char *who = u->there ? port : u->other ? oth : NULL;
    if (!who) return;
    snprintf(u->port, sizeof u->port, "%.15s", who);
    if (!attr(USB_DEVS, who, "idVendor", b, sizeof b)) u->vid = (int)strtol(b, NULL, 16);
    if (!attr(USB_DEVS, who, "idProduct", b, sizeof b)) u->pid = (int)strtol(b, NULL, 16);
    if (!attr(USB_DEVS, who, "speed", b, sizeof b)) u->speed = atoi(b);
    attr(USB_DEVS, who, "product", b, sizeof b);
    snprintf(u->name, sizeof u->name, "%.47s", b[0] ? b : "USB camera");
}

/* ----------------------------------------------------------- the driver */
static int run(const char *cmd)
{
    char line[200];
    FILE *p = popen(cmd, "r");
    if (!p) return -1;
    while (fgets(line, sizeof line, p)) {
        line[strcspn(line, "\n")] = 0;
        cam_log("%s: %s", cmd, line);
    }
    int st = pclose(p);
    if (st) cam_log("%s: exit %d", cmd, st);
    return st;
}

int cam_driver(char *err, size_t el)
{
    if (!file_exists("/sys/module/uvcvideo") && run("modprobe uvcvideo nodrop=1 2>&1")) {
        snprintf(err, el, "no camera driver for this kernel");
        return -1;
    }
    return 0;
}

static int g_hub;                       /* dsomod_usbhub was taken out for the camera */

void cam_driver_off(void)
{
    static const char *const M[] = { "uvcvideo", "dsomod_usbfifo", "videobuf2_v4l2", "videobuf2_common", "videobuf2_vmalloc", "videobuf2_memops",
                                     "frame_vector", "v4l2_common", "videodev" };
    char c[64];
    for (size_t i = 0; i < sizeof M / sizeof M[0]; i++) {
        snprintf(c, sizeof c, "/sys/module/%s", M[i]);
        if (!file_exists(c)) continue;
        snprintf(c, sizeof c, "rmmod %s 2>&1", M[i]);
        run(c);
    }
    if (g_hub) { g_hub = 0; run("modprobe dsomod_usbhub 2>&1"); }
}

int cam_place(int k)
{
    static const char *const HOW[CAM_PLACES] = { "", "ep=2", "place=2", "place=1" };
    char c[96], b[16] = "";
    if (file_exists("/sys/module/dsomod_usbfifo") && run("rmmod dsomod_usbfifo 2>&1")) return -1;
    if (k < 0 || k >= CAM_PLACES) return -1;
    /* it has shared the same buffers out in its own way (kernel/hub); it comes back with cam_driver_off() */
    if (file_exists("/sys/module/dsomod_usbhub") && !run("rmmod dsomod_usbhub 2>&1")) g_hub = 1;
    snprintf(c, sizeof c, "modprobe dsomod_usbfifo %s 2>&1", HOW[k]);
    if (run(c)) return -1;
    read_file("/sys/module/dsomod_usbfifo/parameters/ep", b, sizeof b);
    cam_log("USB buffer %d (%s): endpoint %d", k, HOW[k][0] ? HOW[k] : "ep=0", atoi(b));
    return 0;
}

int cam_pace(int k)
{
    FILE *f = fopen("/sys/module/uvcvideo/parameters/sparse", "w");      /* (kernel/cam/uvcvideo-pace.patch) */
    if (!f) return -1;
    int bad = fprintf(f, "%d\n", k) < 0;
    return fclose(f) || bad ? -1 : 0;
}

int cam_node(char *path, size_t n)
{
    DIR *d = opendir(V4L);
    struct dirent *e;
    int best = -1;
    char b[32];
    while (d && (e = readdir(d))) {                  /* (a camera has a second one for its headers: index 1) */
        if (strncmp(e->d_name, "video", 5)) continue;
        if (attr(V4L, e->d_name, "index", b, sizeof b) || atoi(b)) continue;
        int k = atoi(e->d_name + 5);
        if (best < 0 || k < best) best = k;
    }
    if (d) closedir(d);
    if (best < 0) return -1;
    snprintf(path, n, "/dev/video%d", best);
    if (file_exists(path)) return 0;
    char dev[16];
    int ma, mi;
    snprintf(dev, sizeof dev, "video%d", best);
    if (attr(V4L, dev, "dev", b, sizeof b) || sscanf(b, "%d:%d", &ma, &mi) != 2) return -1;
    snprintf(path, n, "/tmp/dsomod-video");
    unlink(path);
    return mknod(path, S_IFCHR | 0600, makedev((unsigned)ma, (unsigned)mi));
}

/* ----------------------------------------------------------- the pictures */
static int xioctl(int fd, unsigned long rq, void *a)
{
    int r;
    while ((r = ioctl(fd, rq, a)) < 0 && errno == EINTR) {}
    return r;
}


static void size_of(cam_t *c, uint32_t fmt)          /* 640 wide, or the next one above, or the largest */
{
    struct v4l2_frmsizeenum s = { .pixel_format = fmt };
    int w = 640, h = 480, have = 0;
    for (; !xioctl(c->fd, VIDIOC_ENUM_FRAMESIZES, &s) && s.index < 64; s.index++) {
        int a = (int)s.discrete.width, b = (int)s.discrete.height;
        if (s.type != V4L2_FRMSIZE_TYPE_DISCRETE) break;
        int better = !have || (w < 640 ? a > w : a >= 640 && (a < w || (a == w && abs(b - 480) < abs(h - 480))));
        if (better) { w = a; h = b; have = 1; }
    }
    c->w = w;
    c->h = h;
}

int cam_open(cam_t *c, const char *node, char *err, size_t el)
{
    memset(c, 0, sizeof *c);
    c->held = -1;
    c->fd = open(node, O_RDWR | O_NONBLOCK | O_CLOEXEC);
    if (c->fd < 0) { snprintf(err, el, "%s: %s", node, strerror(errno)); return -1; }
    struct v4l2_fmtdesc fd = { .type = V4L2_BUF_TYPE_VIDEO_CAPTURE };
    uint32_t fmt = 0;
    for (; !xioctl(c->fd, VIDIOC_ENUM_FMT, &fd) && fd.index < 32; fd.index++)
        if (fd.pixelformat == V4L2_PIX_FMT_MJPEG || fd.pixelformat == V4L2_PIX_FMT_JPEG) { fmt = fd.pixelformat; break; }
    if (!fmt) { snprintf(err, el, "this camera has no Motion-JPEG pictures"); goto bad; }
    size_of(c, fmt);
    struct v4l2_format f = { .type = V4L2_BUF_TYPE_VIDEO_CAPTURE };
    f.fmt.pix.width = (uint32_t)c->w;
    f.fmt.pix.height = (uint32_t)c->h;
    f.fmt.pix.pixelformat = fmt;
    f.fmt.pix.field = V4L2_FIELD_ANY;
    if (xioctl(c->fd, VIDIOC_S_FMT, &f)) { snprintf(err, el, "the camera refuses %d x %d: %s", c->w, c->h, strerror(errno)); goto bad; }
    c->w = (int)f.fmt.pix.width;
    c->h = (int)f.fmt.pix.height;
    struct v4l2_streamparm p = { .type = V4L2_BUF_TYPE_VIDEO_CAPTURE };
    p.parm.capture.timeperframe.numerator = 1;       /* more than the scope can draw only costs its time */
    p.parm.capture.timeperframe.denominator = 15;
    if (!xioctl(c->fd, VIDIOC_S_PARM, &p) && p.parm.capture.timeperframe.numerator)
        c->rate = (double)p.parm.capture.timeperframe.denominator / p.parm.capture.timeperframe.numerator;
    struct v4l2_queryctrl q = { .id = V4L2_CID_POWER_LINE_FREQUENCY };
    c->mains = !xioctl(c->fd, VIDIOC_QUERYCTRL, &q) && !(q.flags & V4L2_CTRL_FLAG_DISABLED) && q.maximum > q.minimum;
    struct v4l2_requestbuffers r = { .count = CAM_BUFS, .type = V4L2_BUF_TYPE_VIDEO_CAPTURE, .memory = V4L2_MEMORY_MMAP };
    if (xioctl(c->fd, VIDIOC_REQBUFS, &r) || r.count < 2) { snprintf(err, el, "no memory for the camera's pictures: %s", strerror(errno)); goto bad; }
    for (uint32_t i = 0; i < r.count && i < CAM_BUFS; i++) {
        struct v4l2_buffer b = { .index = i, .type = V4L2_BUF_TYPE_VIDEO_CAPTURE, .memory = V4L2_MEMORY_MMAP };
        if (xioctl(c->fd, VIDIOC_QUERYBUF, &b)) { snprintf(err, el, "QUERYBUF: %s", strerror(errno)); goto bad; }
        c->b[i].n = b.length;
        c->b[i].p = mmap(NULL, b.length, PROT_READ | PROT_WRITE, MAP_SHARED, c->fd, (off_t)b.m.offset);
        if (c->b[i].p == MAP_FAILED) { c->b[i].p = NULL; snprintf(err, el, "no memory for the camera's pictures: %s", strerror(errno)); goto bad; }
        c->nbuf++;
        if (xioctl(c->fd, VIDIOC_QBUF, &b)) { snprintf(err, el, "QBUF: %s", strerror(errno)); goto bad; }
    }
    int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (xioctl(c->fd, VIDIOC_STREAMON, &type)) {
        snprintf(err, el, errno == ENOSPC || errno == EIO ? "the USB port has no room for this camera's packets (%s)" : "the camera does not start: %s", strerror(errno));
        goto bad;
    }
    cam_log("camera: %d x %d, %.0f pictures a second, %d buffers of %zu bytes", c->w, c->h, c->rate, c->nbuf, c->b[0].n);
    return 0;
bad:
    cam_log("camera: %s", err);
    cam_close(c);
    return -1;
}

void cam_close(cam_t *c)
{
    int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (c->fd < 0) return;
    xioctl(c->fd, VIDIOC_STREAMOFF, &type);
    for (int i = 0; i < c->nbuf; i++) if (c->b[i].p) munmap(c->b[i].p, c->b[i].n);
    close(c->fd);
    c->fd = -1;
    c->nbuf = 0;
    c->held = -1;
}

static void give_back(cam_t *c, int i)
{
    struct v4l2_buffer b = { .index = (uint32_t)i, .type = V4L2_BUF_TYPE_VIDEO_CAPTURE, .memory = V4L2_MEMORY_MMAP };
    xioctl(c->fd, VIDIOC_QBUF, &b);
}

int cam_next(cam_t *c, int ms, const uint8_t **d, size_t *n)
{
    struct pollfd p = { .fd = c->fd, .events = POLLIN };
    if (c->held >= 0) { give_back(c, c->held); c->held = -1; }
    if (poll(&p, 1, ms) <= 0) return 0;
    if (p.revents & (POLLERR | POLLHUP | POLLNVAL)) return -1;
    for (;;) {
        struct v4l2_buffer b = { .type = V4L2_BUF_TYPE_VIDEO_CAPTURE, .memory = V4L2_MEMORY_MMAP };
        if (xioctl(c->fd, VIDIOC_DQBUF, &b)) {
            if (errno == EAGAIN) break;
            if (errno == EIO) continue;
            return -1;
        }
        if (b.flags & V4L2_BUF_FLAG_ERROR) c->flagged++;
        c->got++;
        c->bytes += b.bytesused;
        if (b.bytesused < 100) { give_back(c, (int)b.index); continue; }
        if (c->held >= 0) { give_back(c, c->held); c->passed++; }
        c->held = (int)b.index;
        *d = c->b[b.index].p;
        *n = b.bytesused;
    }
    return c->held >= 0;
}

int cam_restart(cam_t *c)
{
    int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    xioctl(c->fd, VIDIOC_STREAMOFF, &type);          /* (every buffer comes back) */
    c->held = -1;
    for (int i = 0; i < c->nbuf; i++) give_back(c, i);
    if (!xioctl(c->fd, VIDIOC_STREAMON, &type)) return 0;
    cam_log("the pictures do not start again: %s", strerror(errno));
    return -1;
}

void cam_mains(cam_t *c, int v)
{
    struct v4l2_control a = { .id = V4L2_CID_POWER_LINE_FREQUENCY, .value = v };
    if (c->mains && xioctl(c->fd, VIDIOC_S_CTRL, &a)) cam_log("the lamps' flicker (%d): %s", v, strerror(errno));
}

int cam_mains_now(const cam_t *c)
{
    struct v4l2_control a = { .id = V4L2_CID_POWER_LINE_FREQUENCY };
    return !c->mains || xioctl(c->fd, VIDIOC_G_CTRL, &a) ? -1 : a.value;
}

/* --------------------------------------------------------------- saving */
static int write_all(const char *path, const uint8_t *d, size_t n, char *msg, size_t ml)
{
    char tmp[160];
    size_t len, at;
    const uint8_t *t = mj_tables(d, n, &len, &at);   /* for programs that insist on them */
    snprintf(tmp, sizeof tmp, "%s.new", path);
    FILE *f = fopen(tmp, "wb");
    int bad = !f;
    if (f) {
        if (at) bad = fwrite(d, 1, at, f) != at || fwrite(t, 1, len, f) != len;
        bad |= fwrite(d + at, 1, n - at, f) != n - at;
        bad |= fflush(f) || fsync(fileno(f));
        bad |= fclose(f) != 0;
    }
    if (bad || rename(tmp, path)) { snprintf(msg, ml, "Not saved: %s", strerror(errno)); unlink(tmp); return -1; }
    return 0;
}

int cam_save(const uint8_t *d, size_t n, char *msg, size_t ml)
{
    char p[128];
    if (usb_mounted()) {
        for (int k = 1; k < 1000; k++) {
            snprintf(p, sizeof p, USB_ROOT "/dsomod_cam_%03d.jpg", k);
            if (file_exists(p)) continue;
            if (write_all(p, d, n, msg, ml)) return -1;
            snprintf(msg, ml, "Saved on the USB stick: %s", p + sizeof USB_ROOT);
            return 0;
        }
        snprintf(msg, ml, "Not saved: 999 pictures are on the USB stick");
        return -1;
    }
    struct statvfs s;
    mkdir(CAM_DIR, 0755);
    if (!statvfs(CAM_DIR, &s) && (uint64_t)s.f_bavail * s.f_frsize < 4u << 20) { snprintf(msg, ml, "Not saved: the scope's memory is nearly full"); return -1; }
    int free_k = 0, have = 0;
    for (int k = 1; k <= 999; k++) {
        snprintf(p, sizeof p, CAM_DIR "/cam_%03d.jpg", k);
        if (file_exists(p)) { have++; free_k = 0; } else if (!free_k) free_k = k;     /* after the last one */
    }
    if (have >= CAM_KEEP || !free_k) { snprintf(msg, ml, "Not saved: %d pictures are in the scope. Copy them to a USB stick (To USB)", have); return -1; }
    snprintf(p, sizeof p, CAM_DIR "/cam_%03d.jpg", free_k);
    if (write_all(p, d, n, msg, ml)) return -1;
    snprintf(msg, ml, "Saved in the scope: cam_%03d.jpg (%d of %d)", free_k, have + 1, CAM_KEEP);
    return 0;
}

int cam_to_usb(char *msg, size_t ml)
{
    static uint8_t b[1 << 20];
    int done = 0;
    if (!usb_mounted()) { snprintf(msg, ml, "Plug in a USB stick first"); return -1; }
    DIR *d = opendir(CAM_DIR);
    struct dirent *e;
    char from[320], m[96];
    while (d && (e = readdir(d))) {
        size_t l = strlen(e->d_name);
        if (strncmp(e->d_name, "cam_", 4) || l < 5 || strcmp(e->d_name + l - 4, ".jpg")) continue;
        snprintf(from, sizeof from, CAM_DIR "/%s", e->d_name);
        FILE *f = fopen(from, "rb");
        size_t n = f ? fread(b, 1, sizeof b, f) : 0;
        if (f) fclose(f);
        if (n < 100 || cam_save(b, n, m, sizeof m)) { closedir(d); snprintf(msg, ml, "%d copied, then: %s", done, n < 100 ? "a picture cannot be read" : m); return -1; }
        unlink(from);                                /* it is on the stick, written through */
        done++;
    }
    if (d) closedir(d);
    snprintf(msg, ml, done ? "%d pictures moved to the USB stick" : "No pictures in the scope", done);
    return 0;
}
