/* hardware / system helpers */
#include "dsomod.h"
#include "phwl.h"
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <linux/i2c-dev.h>

int file_exists(const char *p) { struct stat st; return stat(p, &st) == 0; }

int read_file(const char *path, char *buf, size_t len)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0) { if (len) buf[0] = 0; return -1; }
    ssize_t n = read(fd, buf, len - 1);
    close(fd);
    buf[n > 0 ? n : 0] = 0;
    return n > 0 ? (int)n : -1;
}

void klog(const char *fmt, ...)
{
    char buf[256];
    va_list ap; va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof buf, fmt, ap); va_end(ap);
    /* one write(): dprintf() fails on /dev/kmsg (glibc's lseek(SEEK_CUR)
     * there gives EINVAL), so nothing ever reached the kernel log */
    char line[272];
    int fd = open("/dev/kmsg", O_WRONLY);
    (void)n;
    if (fd >= 0) {
        int l = snprintf(line, sizeof line, "dsomod: %s\n", buf);
        if (l > (int)sizeof line - 1) l = (int)sizeof line - 1;
        if (write(fd, line, (size_t)l) < 0) {}
        close(fd);
    }
}

/* Real Allwinner suniv (F1C100s/F1C200s) hardware?  Everything that pokes
 * SoC registers checks this, so the same binary is safe under QEMU. */
int hw_is_suniv(void)
{
    static int cached = -1;
    if (cached >= 0) return cached;
    char buf[4096];
    cached = 0;
    if (getenv("DSOMOD_FORCE_SIM")) return cached;
    if (read_file("/proc/device-tree/compatible", buf, sizeof buf) > 0) {
        /* entries are NUL separated */
        for (char *p = buf; p < buf + sizeof buf && *p; p += strlen(p) + 1)
            if (strstr(p, "allwinner,suniv")) cached = 1;
    }
    if (!cached && read_file("/proc/cpuinfo", buf, sizeof buf) > 0 && strstr(buf, "Allwinner suniv"))
        cached = 1;
    return cached;
}

/* read "Key=value" from /cache/system.inf */
int sysinf_get(const char *key, char *out, size_t len)
{
    char buf[2048];
    out[0] = 0;
    if (read_file("/cache/system.inf", buf, sizeof buf) < 0) return -1;
    for (char *l = strtok(buf, "\r\n"); l; l = strtok(NULL, "\r\n")) {
        while (*l == ' ' || *l == '\t') l++;
        size_t k = strlen(key);
        if (!strncmp(l, key, k) && l[k] == '=') { snprintf(out, len, "%s", l + k + 1); return 0; }
    }
    return -1;
}

/* phoenix takes the model from the same line: on a C model the Wave Gen
 * key says "Signal source not supported" (docs/COMPATIBILITY.md) */
int model_no_gen(char *model, size_t len)
{
    if (sysinf_get("Model", model, len) || !model[0]) { snprintf(model, len, "unknown model"); return 0; }
    return strstr(model, "2C") != NULL;
}

/* 24C02-style EEPROM on i2c-0 @0x50 (holds model/serial/calibration).
 * Layout seen on a DSO2D15: model at 0 ("DSO2D15"), serial number at 8,
 * the rest calibration. */
static int ee_open(const char *bus, int addr)
{
    int fd = open(bus, O_RDWR);
    if (fd < 0) { perror(bus); return -1; }
    if (ioctl(fd, I2C_SLAVE_FORCE, addr) < 0) { perror("I2C_SLAVE"); close(fd); return -1; }
    return fd;
}

/* len bytes from offset 0; -1 = no answer (also while a write cycle runs) */
static int ee_read(int fd, unsigned char *buf, int len)
{
    unsigned char off = 0;
    if (write(fd, &off, 1) != 1) return -1;
    int got = 0;
    while (got < len) {                      /* sequential read, 32-byte chunks */
        int n = read(fd, buf + got, (len - got) > 32 ? 32 : (len - got));
        if (n <= 0) return -1;
        got += n;
    }
    return got;
}

int eeprom_read(const char *bus, int addr, unsigned char *buf, int len)
{
    int fd = ee_open(bus, addr);
    if (fd < 0) return -1;
    int n = ee_read(fd, buf, len);
    if (n < 0) perror("i2c read");
    close(fd);
    return n;
}

int eeprom_dump(const char *bus, int addr, const char *out, int len)
{
    unsigned char buf[256];
    if (len > (int)sizeof buf) len = sizeof buf;
    int got = eeprom_read(bus, addr, buf, len);
    if (got < 0) return -1;
    FILE *f = strcmp(out, "-") ? fopen(out, "wb") : stdout;
    if (!f) { perror(out); return -1; }
    fwrite(buf, 1, got, f);
    if (f != stdout) fclose(f);
    return got;
}

/* the serial number field: printable, NUL-padded, at least 4 characters */
static int ee_serial_ok(const unsigned char *e)
{
    int n = 0;
    while (n < EE_SERIAL_LEN && e[EE_SERIAL_OFF + n] >= 0x21 && e[EE_SERIAL_OFF + n] <= 0x7e) n++;
    for (int i = n; i < EE_SERIAL_LEN; i++) if (e[EE_SERIAL_OFF + i] && e[EE_SERIAL_OFF + i] != 0xff) return 0;
    return n >= 4;
}

/* Put a 256-byte image back into the EEPROM. Only an image of this scope's
 * own EEPROM is taken: its serial number field must equal the chip's. Only
 * the bytes that differ are written, one per write (any page size), and the
 * whole chip is read back afterwards. check = compare only.
 * 0 = done or already the same (check: may be written), 1 = refused,
 * nothing written, 2 = a write or the read-back failed */
int eeprom_write(const char *bus, int addr, const unsigned char *img, int len, int check)
{
    unsigned char cur[256], now[256];
    if (len != 256) { printf("EEPROM: refused, the image has %d bytes, not 256\n", len); return 1; }
    if (eeprom_read(bus, addr, cur, 256) != 256) { printf("EEPROM: refused, the chip cannot be read\n"); return 1; }
    if (!ee_serial_ok(cur)) { printf("EEPROM: refused, the chip has no readable serial number\n"); return 1; }
    if (!ee_serial_ok(img)) { printf("EEPROM: refused, the image has no readable serial number\n"); return 1; }
    if (memcmp(cur + EE_SERIAL_OFF, img + EE_SERIAL_OFF, EE_SERIAL_LEN)) {
        printf("EEPROM: refused, the image is from another scope (serial number differs)\n");
        return 1;
    }
    int diff = 0;
    for (int i = 0; i < 256; i++) diff += cur[i] != img[i];
    if (!diff) { printf("EEPROM: the same as the image, nothing to write\n"); return 0; }
    if (memcmp(cur, img, EE_SERIAL_OFF))
        printf("EEPROM: note: the model field differs\n");
    if (check) { printf("EEPROM: %d byte(s) differ from the image\n", diff); return 0; }

    klog("eeprom: writing %d byte(s)", diff);
    int fd = ee_open(bus, addr), rc = 0;
    if (fd < 0) return 1;
    for (int i = 0; i < 256 && !rc; i++) {
        if (cur[i] == img[i]) continue;
        unsigned char w[2] = { (unsigned char)i, img[i] };
        int t = 0;            /* the chip does not answer during its write cycle (~5 ms) */
        while (write(fd, w, 2) != 2)
            if (++t > 50) { printf("EEPROM: write at 0x%02x failed\n", i); rc = 2; break; }
            else usleep(1000);
    }
    int ok = 0;
    for (int t = 0; t < 50 && !ok; t++) {
        if (ee_read(fd, now, 256) == 256) ok = 1; else usleep(2000);
    }
    close(fd);
    if (!ok) { printf("EEPROM: read-back failed\n"); return 2; }
    for (int i = 0; i < 256; i++)
        if (now[i] != img[i]) { printf("EEPROM: read-back differs at 0x%02x\n", i); return 2; }
    if (rc) return rc;
    printf("EEPROM: %d byte(s) written and verified\n", diff);
    klog("eeprom: %d byte(s) written and verified", diff);
    return 0;
}

/* The message bus belongs to phoenix: its library runs "S30dbus start" itself,
 * some seconds after phoenix starts, and the script then writes the address to
 * /tmp/dbus_session_bus_address, where the USB stick scripts of mdev read it.
 * Started a second time while the first bus lives, dbus-daemon gives up and
 * the script writes an EMPTY address: phoenix then hears of no stick, neither
 * plugged nor unplugged, until the next reboot. So dsomod never starts the
 * bus; it only leaves none behind (the pid file too: one of a killed bus
 * stops the next one). */
#define BUS_STOP "[ -x /dso/etc/S30dbus ] && /dso/etc/S30dbus stop >/dev/null 2>&1; " \
                 "rm -f /var/run/messagebus.pid /tmp/dbus_session_bus_address; "

/* stop / start the stock scope application */
void phoenix_stop(void)
{
    klog("stopping phoenix");
    int fd = open(PHOENIX_STOPPED, O_WRONLY | O_CREAT, 0644);   /* the watchdog leaves it */
    if (fd >= 0) close(fd);
    system("killall -9 phoenix vga_test >/dev/null 2>&1; " BUS_STOP);
    unlink(HWL_FILE);                                           /* the kernel has taken its layers away */
    usleep(300000);
}

void oom_adj(int v)
{
    char b[16];
    int n = snprintf(b, sizeof b, "%d", v);
    int fd = open("/proc/self/oom_score_adj", O_WRONLY | O_CLOEXEC);
    if (fd >= 0) { if (write(fd, b, (size_t)n) != n) {} close(fd); }
}

void phoenix_start(void)
{
    klog("starting phoenix");
    unlink(PHOENIX_STOPPED);
    /* the shell first takes oom_score_adj 0, so phoenix and its bus do not
     * inherit the watcher's protection (OOM_WATCHER): phoenix is the first
     * to go when memory runs out, and the watcher starts it again.
     * BUS_STOP: after a phoenix that died by itself its bus still runs */
    system("echo 0 > /proc/self/oom_score_adj 2>/dev/null; " BUS_STOP
           "unset DBUS_SESSION_BUS_ADDRESS; "
           "export LD_LIBRARY_PATH=/dso/lib:$LD_LIBRARY_PATH; "
           "[ -f /usr/lib/dsomod/nograb.so ] && [ ! -f " SAFEBOOT_FILE " ] && "
           "export LD_PRELOAD=/usr/lib/dsomod/nograb.so; "
           "cd /dso/app && [ -x ./phoenix ] && (./phoenix >/dev/null 2>&1 &)");
}
