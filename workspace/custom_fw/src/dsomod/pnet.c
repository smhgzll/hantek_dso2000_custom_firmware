/* pnet.c - nograb.so: the network sign on phoenix's screen.
 *
 * When the scope is on a network, a small sign sits in the bottom bar next
 * to the USB stick's sign (left of the side menu, so it is seen with the
 * menu open too): Wi-Fi with the signal's strength (also for the scope's own
 * access point), Wi-Fi still connecting (dim), or a wired/USB network. A
 * green dot means there is a default route (a way out of the local
 * network); without one the sign is dimmed. Nothing here sends anything on
 * the network.
 *
 * The state comes from what the network service (70-network, dsomod-net)
 * already writes, /tmp/dsomod-net/status (STATE, SIGNAL, IP, ETH), and from
 * /proc/net/route; both are read at most every 2 s, from phoenix's own
 * theme_tick (about once a second). When the state changes, pui.c
 * invalidates the place so phoenix repaints it. Without the network service nothing is shown.
 */
#define _GNU_SOURCE
#include <stdint.h>
#include <string.h>
#include <fcntl.h>
#include <time.h>
#include <unistd.h>
#include <sys/syscall.h>
#include "theme.h"
#include "pdraw.h"
#define DFONTS_IDS_ONLY
#include "dfonts.h"

#define NET_STATUS "/tmp/dsomod-net/status"

enum { NK_NONE, NK_WIFI, NK_AP, NK_WIFI_WAIT, NK_WIRED };
static struct { int kind, bars, online; char ip[20]; } N, shown;
static long long g_next;

static long long now_ms(void)
{
    struct timespec t;
    if (syscall(SYS_clock_gettime, CLOCK_MONOTONIC, &t)) return 0;
    return (long long)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static int read_small(const char *path, char *buf, int n)
{
    int fd = (int)syscall(SYS_open, path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    int k = (int)syscall(SYS_read, fd, buf, n - 1);
    syscall(SYS_close, fd);
    if (k < 0) k = 0;
    buf[k] = 0;
    return k;
}

/* the value of KEY= at the start of a line, copied up to the line's end */
static int value(const char *s, const char *key, char *out, int n)
{
    size_t kl = strlen(key);
    for (const char *p = s; p && *p; p = strchr(p, '\n') ? strchr(p, '\n') + 1 : NULL) {
        if (strncmp(p, key, kl)) continue;
        p += kl;
        int i = 0;
        while (p[i] && p[i] != '\n' && i < n - 1) { out[i] = p[i]; i++; }
        out[i] = 0;
        return 1;
    }
    out[0] = 0;
    return 0;
}

static void copy_ip(char *dst, const char *src)
{
    int i = 0;
    while (i < 19 && ((src[i] >= '0' && src[i] <= '9') || src[i] == '.')) { dst[i] = src[i]; i++; }
    dst[i] = 0;
}

/* a default route: a line of /proc/net/route whose destination is 0 */
static int default_route(void)
{
    char b[1024];
    if (read_small("/proc/net/route", b, sizeof b) <= 0) return 0;
    for (const char *p = strchr(b, '\n'); p && p[1]; p = strchr(p + 1, '\n')) {
        const char *q = p + 1;
        while (*q && *q != '\t' && *q != '\n') q++;
        if (*q == '\t' && !strncmp(q + 1, "00000000", 8)) return 1;
    }
    return 0;
}

HIDDEN void pnet_parse(const char *st, int route)
{
    char v[48];
    memset(&N, 0, sizeof N);
    value(st, "STATE=", v, sizeof v);
    if (!strcmp(v, "connected")) {
        N.kind = NK_WIFI;
        char sig[24];
        value(st, "SIGNAL=", sig, sizeof sig);       /* "-55 dBm" */
        int dbm = 0, neg = sig[0] == '-';
        for (const char *p = sig + neg; *p >= '0' && *p <= '9'; p++) dbm = dbm * 10 + (*p - '0');
        if (neg) dbm = -dbm;
        N.bars = !sig[0] ? 3 : dbm >= -60 ? 3 : dbm >= -70 ? 2 : 1;
        value(st, "IP=", v, sizeof v);
        copy_ip(N.ip, v);
    } else if (!strcmp(v, "ap")) {
        N.kind = NK_AP; N.bars = 3;
        value(st, "IP=", v, sizeof v);
        copy_ip(N.ip, v);
    } else if (!strcmp(v, "connecting")) {
        N.kind = NK_WIFI_WAIT;
    } else if (!strcmp(v, "wired")) {
        N.kind = NK_WIRED;
        value(st, "ETH=", v, sizeof v);              /* "usb0 10.0.2.15" */
        const char *sp = strchr(v, ' ');
        if (sp) copy_ip(N.ip, sp + 1);
    }
    N.online = N.kind != NK_NONE && N.kind != NK_WIFI_WAIT && route;
}

/* 1 when what is shown should change */
HIDDEN int pnet_poll(void)
{
    long long t = now_ms();
    if (t < g_next) return 0;
    g_next = t + 2000;
    char st[1024];
    if (read_small(NET_STATUS, st, sizeof st) < 0) st[0] = 0;
    pnet_parse(st, default_route());
    if (!memcmp(&N, &shown, sizeof N)) return 0;
    shown = N;
    return 1;
}

HIDDEN int pnet_on(void) { return shown.kind != NK_NONE; }

/* ------------------------------------------------------------ drawing */
/* 24 x 20 box, 1/16 pixels: Wi-Fi arcs around (12, 17) */
static const int16_t ARC1[] = { 243, 221, 228, 210, 211, 202, 192, 200, 173, 202, 156, 210, 141, 221 };
static const int16_t ARC2[] = { 294, 170, 264, 147, 229, 133, 192, 128, 155, 133, 120, 147, 90, 170 };
static const int16_t ARC3[] = { 345, 119, 300, 85, 248, 63, 192, 56, 136, 63, 84, 85, 39, 119 };
/* a wired network: a box above, two below, joined */
static const int16_t WIRE[] = { 192, 104, 192, 184, 64, 184, 64, 224, 64, 184, 320, 184, 320, 224 };

static void scaled(int16_t *out, const int16_t *in, int n2, int num, int den)
{
    for (int i = 0; i < n2; i++) out[i] = (int16_t)(in[i] * num / den);
}

/* the sign in a 24 x 20 box at (x, y), scaled by num/den */
static void sign(const surf_t *s, int x, int y, int num, int den, const ui_params_t *u)
{
    uint32_t c = shown.online ? u->c[TC_TEXT] : u->c[TC_TEXT_DIM];
    int16_t t[32];
    int w = 32 * num / den;                          /* line width, 1/16 px */
    if (shown.kind == NK_WIRED) {
        int bw = 8 * num / den, bh = 6 * num / den;
        pd_rrect(s, x + (24 * num / den - bw) / 2, y + 1, bw, bh, 1, c, c, 256);
        pd_rrect(s, x + 1 * num / den, y + 14 * num / den, bw - 1, bh - 1, 1, c, c, 256);
        pd_rrect(s, x + 16 * num / den, y + 14 * num / den, bw - 1, bh - 1, 1, c, c, 256);
        scaled(t, WIRE, 14, num, den);
        pd_poly(s, t, 7, x, y, w, c, 256);
    } else {
        static const int16_t *const arcs[3] = { ARC1, ARC2, ARC3 };
        for (int i = 0; i < 3; i++) {
            scaled(t, arcs[i], 14, num, den);
            int lit = shown.kind != NK_WIFI_WAIT && i < shown.bars;
            pd_poly(s, t, 7, x, y, w, c, lit ? 256 : 70);
        }
        int d = 4 * num / den;
        pd_rrect(s, x + 12 * num / den - d / 2, y + 17 * num / den - d / 2, d, d, d / 2, c, c, 256);
    }
    if (shown.online) {
        int d = 6 * num / den;
        pd_rrect(s, x + 24 * num / den - d, y, d, d, d / 2, u->c[TC_RUN], u->c[TC_RUN], 256);
    }
}

/* the sign, 18 x 15, at (x, y): next to the USB stick's sign in the bottom
 * bar (pui.c) */
HIDDEN void pnet_draw(const surf_t *s, int x, int y, const ui_params_t *u)
{
    if (pnet_on()) sign(s, x, y, 3, 4, u);
}

/* the USB stick's sign, 16 x 20, drawn small beside the network sign */
HIDDEN void pnet_usb(const surf_t *s, int x, int y, const ui_params_t *u)
{
    uint32_t c = u->c[TC_TEXT];
    pd_rrect_line(s, x + 4, y, 8, 6, 1, c, 256);            /* the plug */
    pd_rrect(s, x + 6, y + 2, 1, 2, 0, c, c, 256);
    pd_rrect(s, x + 9, y + 2, 1, 2, 0, c, c, 256);
    pd_rrect(s, x + 2, y + 6, 12, 14, 3, c, c, 256);        /* the body */
}
