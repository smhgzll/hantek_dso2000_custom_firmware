/* hardware / system helpers */
#include "dsomod.h"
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
    int fd = open("/dev/kmsg", O_WRONLY);
    if (fd >= 0) { dprintf(fd, "dsomod: %s\n", buf); close(fd); }
    (void)n;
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

/* 24C02-style EEPROM on i2c-0 @0x50 (holds model/serial/calibration) */
int eeprom_dump(const char *bus, int addr, const char *out, int len)
{
    unsigned char buf[256];
    if (len > (int)sizeof buf) len = sizeof buf;
    int fd = open(bus, O_RDWR);
    if (fd < 0) { perror(bus); return -1; }
    if (ioctl(fd, I2C_SLAVE_FORCE, addr) < 0) { perror("I2C_SLAVE"); close(fd); return -1; }
    unsigned char off = 0;
    if (write(fd, &off, 1) != 1) { perror("i2c write"); close(fd); return -1; }
    int got = 0;
    while (got < len) {                      /* sequential read, 32-byte chunks */
        int n = read(fd, buf + got, (len - got) > 32 ? 32 : (len - got));
        if (n <= 0) { perror("i2c read"); close(fd); return -1; }
        got += n;
    }
    close(fd);
    FILE *f = strcmp(out, "-") ? fopen(out, "wb") : stdout;
    if (!f) { perror(out); return -1; }
    fwrite(buf, 1, got, f);
    if (f != stdout) fclose(f);
    return got;
}

/* stop / start the stock scope application */
void phoenix_stop(void)
{
    klog("stopping phoenix");
    int fd = open(PHOENIX_STOPPED, O_WRONLY | O_CREAT, 0644);   /* the watchdog leaves it */
    if (fd >= 0) close(fd);
    system("killall -9 phoenix vga_test >/dev/null 2>&1; "
           "[ -x /dso/etc/S30dbus ] && /dso/etc/S30dbus stop >/dev/null 2>&1");
    usleep(300000);
}

void phoenix_start(void)
{
    klog("starting phoenix");
    unlink(PHOENIX_STOPPED);
    system("[ -x /dso/etc/S30dbus ] && /dso/etc/S30dbus start >/dev/null 2>&1; "
           "[ -f /tmp/dbus_session_bus_address ] && "
           "export DBUS_SESSION_BUS_ADDRESS=$(cat /tmp/dbus_session_bus_address); "
           "export LD_LIBRARY_PATH=/dso/lib:$LD_LIBRARY_PATH; "
           "[ -f /usr/lib/dsomod/nograb.so ] && export LD_PRELOAD=/usr/lib/dsomod/nograb.so; "
           "cd /dso/app && [ -x ./phoenix ] && (./phoenix >/dev/null 2>&1 &)");
}
