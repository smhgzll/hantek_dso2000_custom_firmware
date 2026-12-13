/* fetch.c - dsomod fetch: the dsomod mark and a few lines about the scope, as
 * neofetch shows them on a PC (which needs bash; the scope has busybox's sh).
 * No serial number, address or network name: people share pictures of this. */
#include "dsomod.h"
#include "ui.h"
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/statvfs.h>
#include <sys/sysinfo.h>
#include <sys/utsname.h>
#include <linux/fb.h>

/* the mark's wave (docs/BRAND.md), 28 columns: a sine that becomes a square */
static const char *const MARK[] = {
    "                            ",
    "   ▄▄▄      ▄▄▄▄▄▄▄▄▄       ",
    "  █████     ██▀▀▀▀▀██       ",
    " ▄██ ███    ██     ██       ",
    " ██▀  ██    ██     ██       ",
    " ▀▀   ▀██  ▄██     ██       ",
    "       ██▄ ██      ██       ",
    "        ████▀      ██▄▄▄▄▄▄ ",
    "         ▀▀▀       ▀▀▀▀▀▀▀▀ ",
};
#define MARK_W 28
#define MARK_H (int)(sizeof MARK / sizeof *MARK)
static const int HUE[] = { 45, 81, 75, 111, 105, 141 };    /* the wave's cyan to violet, of the 256 colours */

static int g_colour;
static char g_info[16][96];
static int g_n;

static void info(const char *key, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void info(const char *key, const char *fmt, ...)
{
    char v[64];
    va_list ap;
    if (g_n >= (int)(sizeof g_info / sizeof *g_info)) return;
    va_start(ap, fmt);
    vsnprintf(v, sizeof v, fmt, ap);
    va_end(ap);
    snprintf(g_info[g_n++], sizeof g_info[0], "%s%s%s%s%s", g_colour ? "\033[1;36m" : "", key, g_colour ? "\033[0m" : "",
             key[0] ? ": " : "", v);
}

static void mark_line(int row)
{
    if (row >= MARK_H) { printf("%*s", MARK_W, ""); return; }
    const char *p = MARK[row];
    int hue = -1;
    for (int col = 0; *p; col++) {
        int len = (unsigned char)*p < 0x80 ? 1 : 3, h = HUE[col * (int)(sizeof HUE / sizeof *HUE) / MARK_W];
        if (g_colour && *p != ' ' && h != hue) printf("\033[38;5;%dm", hue = h);
        printf("%.*s", len, p);
        p += len;
    }
    if (g_colour) printf("\033[0m");
}

static long meminfo(const char *buf, const char *key)
{
    const char *p = strstr(buf, key);
    return p ? atol(p + strlen(key)) : -1;
}

int cmd_fetch(int argc, char **argv)
{
    g_colour = isatty(1) && !getenv("NO_COLOR");
    if (argc > 1 && !strcmp(argv[1], "--color")) g_colour = 1;
    char model[32] = "", buf[4096] = "";
    struct utsname un;
    struct sysinfo si;
    struct statvfs fs;
    sysinf_get("Model", model, sizeof model);
    if (!model[0]) snprintf(model, sizeof model, "oscilloscope");
    uname(&un);
    sysinfo(&si);

    info("", "%s%s%s", g_colour ? "\033[1;33m" : "", model, g_colour ? "\033[0m" : "");
    info("", "%.*s", (int)strlen(model), "--------------------------------");
    info("Firmware", "dsomod %s", DSOMOD_VERSION);
    info("Kernel", "%s %s", un.release, un.machine);
    long up = si.uptime;
    if (up >= 86400) info("Uptime", "%ldd %ldh %ldm", up / 86400, up / 3600 % 24, up / 60 % 60);
    else if (up >= 3600) info("Uptime", "%ldh %ldm", up / 3600, up / 60 % 60);
    else info("Uptime", "%ldm %lds", up / 60, up % 60);
    if (oc_hw_ok()) {
        pll_t c = { 0 }, d = { 0 };
        oc_read(&c, &d);
        info("CPU", "ARM926EJ-S, %d MHz", pll_mhz(&c));
    } else info("CPU", "%s", un.machine);
    if (read_file("/proc/meminfo", buf, sizeof buf) > 0) {
        long t = meminfo(buf, "MemTotal:"), a = meminfo(buf, "MemAvailable:");
        if (a < 0) a = meminfo(buf, "MemFree:");
        if (t > 0) info("Memory", "%ld of %ld MB in use", (t - a) / 1024, t / 1024);
    }
    if (!statvfs("/", &fs) && fs.f_blocks)
        info("Flash", "%ld of %ld MB in use", (long)((uint64_t)(fs.f_blocks - fs.f_bfree) * fs.f_frsize >> 20),
             (long)((uint64_t)fs.f_blocks * fs.f_frsize >> 20));
    int fd = open("/dev/fb0", O_RDONLY | O_CLOEXEC);
    struct fb_var_screeninfo v;
    if (fd >= 0 && !ioctl(fd, FBIOGET_VSCREENINFO, &v)) info("Display", "%u x %u, %u bits", v.xres, v.yres, v.bits_per_pixel);
    if (fd >= 0) close(fd);
    info("Theme", "%s", ui_theme()->name[0] ? ui_theme()->name : "stock");
    info("Shell", "%s", file_exists("/bin/busybox") ? "busybox sh" : "sh");
    info("Scope", "%s", phoenix_pid() ? "running" : "stopped");
    if (g_colour) {
        info("", " ");
        for (int b = 0; b < 2 && g_n < 16; b++) {
            char *o = g_info[g_n++];
            o[0] = 0;
            for (int i = 0; i < 8; i++) snprintf(o + strlen(o), sizeof g_info[0] - strlen(o), "\033[%dm   ", (b ? 100 : 40) + i);
            snprintf(o + strlen(o), sizeof g_info[0] - strlen(o), "\033[0m");
        }
    }
    putchar('\n');
    for (int i = 0; i < g_n || i < MARK_H; i++) {
        mark_line(i);
        printf("  %s\n", i < g_n ? g_info[i] : "");
    }
    putchar('\n');
    return 0;
}
