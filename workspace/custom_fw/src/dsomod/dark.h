/* dark.h - the scope's display switched off, whatever is on it: phoenix, an
 * app of dsomod's, the dsomod menu (docs/DISPLAY_OFF.md). The LCD controller
 * and the light go off together; what draws goes on drawing, so the web page
 * shows the picture as before.
 *
 * Off: "dsomod display off", the web page, Utility > System > Display Off, or
 * the Display key held for two seconds. On again: any key, knob or mouse
 * button at the scope (that one press does nothing else), the web page, or
 * "dsomod display on". The keys of the web page's front panel do not switch it
 * on: they come with a mark in front. Nothing is stored: the flag is in /tmp.
 *
 * Used by nograb.so (phoenix's keys), input.c (the screens without phoenix),
 * usbkeys.c (USB keyboard and mouse), web.c. Header only: nograb.so and
 * dsomod have no other file in common. */
#ifndef DARK_H
#define DARK_H
#include <fcntl.h>
#include <linux/input.h>
#include <time.h>
#include <unistd.h>

#ifndef DARK_DIR
#define DARK_DIR   "/tmp"
#define DARK_BLANK "/sys/class/graphics/fb0/blank"
#endif
#define DARK_FLAG  DARK_DIR "/dsomod-dark"
#define DARK_WOKE  DARK_DIR "/dsomod-dark.woke"
#define DARK_MARK  0x64736f            /* the value of a SYN_CONFIG in front of a key that is not from the scope's front */
#define DARK_KEY   11                  /* Display (web.c, KEYS[]) */
#define DARK_HOLD  2000                /* ms */
#define DARK_SAME  300                 /* ms: more events of the press, or of the turn, that switched it on */

static inline int dark_on(void) { return !access(DARK_FLAG, F_OK); }

static inline int dark_put(const char *file, const void *b, size_t n, int flags)
{
    int fd = open(file, flags | O_WRONLY | O_CLOEXEC, 0644);
    if (fd < 0) return -1;
    int r = write(fd, b, n) == (ssize_t)n ? 0 : -1;
    close(fd);
    return r;
}

/* 0: done */
static inline int dark_set(int off)
{
    if (off) {
        if (dark_put(DARK_FLAG, "1", 1, O_CREAT | O_TRUNC)) return -1;
        if (!dark_put(DARK_BLANK, "4", 1, 0)) return 0;
        unlink(DARK_FLAG);
        return -1;
    }
    int r = dark_put(DARK_BLANK, "0", 1, 0);
    unlink(DARK_FLAG);
    return r;
}

/* something was pressed at the scope: 1 when that switched the display on, and is to do nothing else. Several programs
 * may see the same press (a USB keyboard's): the first one switches, the others find the time of it */
static inline int dark_wake(void)
{
    struct timespec t;
    long long ms, was;                  /* (no stat(): the scope's C library has none for nograb.so) */
    clock_gettime(CLOCK_MONOTONIC, &t);
    ms = t.tv_sec * 1000LL + t.tv_nsec / 1000000;
    if (dark_on()) {
        dark_set(0);
        dark_put(DARK_WOKE, &ms, sizeof ms, O_CREAT | O_TRUNC);
        return 1;
    }
    int fd = open(DARK_WOKE, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    if (read(fd, &was, sizeof was) != (ssize_t)sizeof was) was = ms - DARK_SAME;
    close(fd);
    return ms - was < DARK_SAME;
}

typedef struct { int marked, ate; long long down; } dark_t;    /* of one reader of the keys */

/* An event of an input device; panel: of the scope's front; knob: a knob's step. 1: it is not to be passed on */
static inline int dark_event(dark_t *d, int type, int code, int value, int panel, int knob, long long ms)
{
    if (type == EV_SYN) {
        if (code == SYN_CONFIG && value == DARK_MARK) { d->marked = 1; return 1; }
        if (code == SYN_REPORT) d->marked = 0;
        return 0;
    }
    if (type != EV_KEY && type != EV_REL) return 0;
    if (type == EV_KEY && d->ate == code + 1) {                /* the rest of the press that switched it on */
        if (value == 1) d->ate = 0;
        else { if (!value) d->ate = 0; return 1; }
    }
    if (!d->marked && (type == EV_REL || value == 1 || knob) && dark_wake()) {
        if (type == EV_KEY && !knob) d->ate = code + 1;
        return 1;
    }
    if (panel && type == EV_KEY && code == DARK_KEY) {
        if (value == 1) d->down = ms;
        else if (d->down && ms - d->down >= DARK_HOLD) { d->down = 0; if (!dark_on()) dark_set(1); }
        if (!value) d->down = 0;
    }
    return 0;
}
#endif
