/* dsomod usbkeys: USB keyboards and mice work the front panel.
 *
 * phoenix reads only the front panel's input device. This daemon takes every
 * other keyboard or mouse (EVIOCGRAB: nobody else sees its events) and writes
 * the matching panel key into the panel's device, as the web page does. So a
 * key works in phoenix, in the dsomod menu (through its PANEL_* map) and for
 * the Menu-hold hotkey: holding Esc 3 s opens the dsomod menu.
 *
 * Default map (docs/USB_INPUT.md), the emulator's VNC keys where they exist:
 * Esc/Backspace Menu, F1-F5 the side keys, F6 next page, letters for the
 * menus (t v q d h o u 1 2 m e a s r f w c p, / help), Space Run/Stop, Up/Down
 * and Enter the V0 knob, Left/Right and Home/End the horizontal position,
 * Insert/Delete the trigger level, Page Up/Down the time base, [ ] , . - = ; '
 * the channel knobs. Not mapped: x (Default Setup in the emulator).
 * Mouse: wheel = V0 knob, left button = V0 push, right button = Menu.
 * /etc/dsomod/usbkeys.conf adds or changes keys: "CODE NAME" per line, CODE a
 * Linux key code (dsomod keytest shows it with USB_KEYS=0), NAME a panel key
 * as on the web page (f1, ch1, multi+, ...) or "none".
 *
 * Ctrl+Alt+T asks for the Terminal (dsomod term, through dsomod watch). Other
 * keys do nothing while Ctrl or Alt is down. While the Terminal is open it
 * has the keyboards: USBKEYS_RAW names its process, all of them are let go
 * here and taken again when the file or the process is gone.
 *
 * Devices come and go: /dev/input is watched with inotify, so the daemon
 * sleeps while nothing happens. USB_KEYS=0 in dsomod.conf turns it off.
 */
#include "dsomod.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/inotify.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <linux/input.h>

#define USBKEYS_CONF CONF_DIR "/usbkeys.conf"
#define MAX_DEV 8
#define NBITS(x) (((x) + 8 * sizeof(long) - 1) / (8 * sizeof(long)))
#define TEST_BIT(b, a) ((a[(b) / (8 * sizeof(long))] >> ((b) % (8 * sizeof(long)))) & 1)

static const struct { int key; const char *name; } DEF_MAP[] = {
    { KEY_ESC, "menu" }, { KEY_BACKSPACE, "menu" },
    { KEY_F1, "f1" }, { KEY_F2, "f2" }, { KEY_F3, "f3" }, { KEY_F4, "f4" }, { KEY_F5, "f5" },
    { KEY_F6, "page" },
    { KEY_T, "trigger" }, { KEY_V, "save" }, { KEY_Q, "acquire" }, { KEY_D, "display" },
    { KEY_H, "horizontal" }, { KEY_O, "decode" }, { KEY_U, "utility" },
    { KEY_1, "ch1" }, { KEY_2, "ch2" }, { KEY_M, "math" }, { KEY_E, "measure" },
    { KEY_A, "auto" }, { KEY_S, "single" }, { KEY_R, "run" }, { KEY_SPACE, "run" },
    { KEY_F, "force" }, { KEY_W, "wavegen" }, { KEY_C, "cursor" }, { KEY_SLASH, "help" },
    { KEY_P, "usb" }, { KEY_SYSRQ, "usb" },
    { KEY_5, "level.push" }, { KEY_ENTER, "multi.push" }, { KEY_KPENTER, "multi.push" },
    { KEY_UP, "multi-" }, { KEY_DOWN, "multi+" },
    { KEY_LEFT, "hpos-" }, { KEY_RIGHT, "hpos+" }, { KEY_HOME, "hpos-" }, { KEY_END, "hpos+" },
    { KEY_DELETE, "level-" }, { KEY_INSERT, "level+" },
    { KEY_LEFTBRACE, "ch1pos-" }, { KEY_RIGHTBRACE, "ch1pos+" },
    { KEY_COMMA, "ch2pos-" }, { KEY_DOT, "ch2pos+" },
    { KEY_MINUS, "ch1scale-" }, { KEY_EQUAL, "ch1scale+" },
    { KEY_SEMICOLON, "ch2scale-" }, { KEY_APOSTROPHE, "ch2scale+" },
    { KEY_PAGEUP, "tbase-" }, { KEY_PAGEDOWN, "tbase+" },
};
static int g_debug;
static long long g_last_knob;          /* ms: phoenix drops steps < ~100 ms apart */

static long long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static int g_map[KEY_MAX + 1];        /* Linux key code -> panel code (0: none) */
static int g_panel = -1;
static struct { int fd; char path[32]; } g_dev[MAX_DEV];
static int g_ndev;
static uint8_t g_down[KEY_MAX + 1];   /* buttons pressed on the panel by a key that is still down */
static unsigned g_mod;                /* Ctrl and Alt keys that are down */
static int g_raw;                     /* the process that has the keyboards (USBKEYS_RAW), 0: they are ours */

static void map_load(void)
{
    memset(g_map, 0, sizeof g_map);
    for (size_t i = 0; i < sizeof DEF_MAP / sizeof DEF_MAP[0]; i++)
        g_map[DEF_MAP[i].key] = panel_key_code(DEF_MAP[i].name);
    FILE *f = fopen(USBKEYS_CONF, "r");
    if (!f) return;
    char line[128];
    while (fgets(line, sizeof line, f)) {
        int code; char name[32];
        if (line[0] == '#' || sscanf(line, "%d %31s", &code, name) != 2) continue;
        if (code <= 0 || code > KEY_MAX) continue;
        int p = strcmp(name, "none") ? panel_key_code(name) : 0;
        if (p >= 0) g_map[code] = p;
    }
    fclose(f);
}

static int panel_open(void)
{
    if (g_panel >= 0) return g_panel;
    DIR *d = opendir("/dev/input");
    struct dirent *e;
    while (d && (e = readdir(d))) {
        if (strncmp(e->d_name, "event", 5)) continue;
        char p[300], name[64] = "";
        snprintf(p, sizeof p, "/dev/input/%s", e->d_name);
        int fd = open(p, O_WRONLY | O_CLOEXEC);
        if (fd < 0) continue;
        ioctl(fd, EVIOCGNAME(sizeof name - 1), name);
        if (!strcmp(name, PANEL_NAME)) { g_panel = fd; break; }
        close(fd);
    }
    if (d) closedir(d);
    return g_panel;
}

static void panel_send(int code, int value)
{
    if (panel_open() < 0) return;
    struct input_event ev[2];
    memset(ev, 0, sizeof ev);
    ev[0].type = EV_KEY; ev[0].code = code; ev[0].value = value;
    ev[1].type = EV_SYN; ev[1].code = SYN_REPORT;
    if (write(g_panel, ev, sizeof ev) < 0) { close(g_panel); g_panel = -1; }
}

/* one detent, as the web page sends it; wait = 0: drop it when it comes too
 * soon after the last one (key repeat), else wait for its turn (wheel) */
static void knob_step(int code, int wait)
{
    long long d = now_ms() - g_last_knob;
    if (d < 120) {
        if (!wait) return;
        usleep((useconds_t)(120 - d) * 1000);
    }
    panel_send(code, 1);
    usleep(20000);
    panel_send(code, 0);
    g_last_knob = now_ms();
}

/* a keyboard (letters or Enter) or a mouse (wheel or buttons), not the panel */
static int wanted(int fd)
{
    char name[64] = "";
    ioctl(fd, EVIOCGNAME(sizeof name - 1), name);
    if (!strcmp(name, PANEL_NAME)) return 0;
    unsigned long key[NBITS(KEY_MAX + 1)] = { 0 }, rel[NBITS(REL_MAX + 1)] = { 0 };
    ioctl(fd, EVIOCGBIT(EV_KEY, sizeof key), key);
    ioctl(fd, EVIOCGBIT(EV_REL, sizeof rel), rel);
    int kbd = TEST_BIT(KEY_A, key) || TEST_BIT(KEY_ENTER, key);
    int mouse = TEST_BIT(REL_WHEEL, rel) || TEST_BIT(BTN_LEFT, key);
    return kbd || mouse;
}

static void scan(void)
{
    DIR *d = opendir("/dev/input");
    struct dirent *e;
    while (d && (e = readdir(d)) && g_ndev < MAX_DEV) {
        if (strncmp(e->d_name, "event", 5)) continue;
        char p[32];
        snprintf(p, sizeof p, "/dev/input/%.20s", e->d_name);
        int known = 0;
        for (int i = 0; i < g_ndev; i++) if (!strcmp(g_dev[i].path, p)) known = 1;
        if (known) continue;
        int fd = open(p, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        if (!wanted(fd)) { close(fd); continue; }
        char name[64] = "";
        ioctl(fd, EVIOCGNAME(sizeof name - 1), name);
        int grab = g_raw ? 0 : ioctl(fd, EVIOCGRAB, 1);
        if (g_debug) fprintf(stderr, "usbkeys: %s (%s) grab %d\n", p, name, grab);
        klog("usbkeys: %s (%s)%s", p, name, grab ? " (could not grab it)" : "");
        g_dev[g_ndev].fd = fd;
        snprintf(g_dev[g_ndev].path, sizeof g_dev[g_ndev].path, "%s", p);
        g_ndev++;
    }
    if (d) closedir(d);
}

/* no panel button stays down because its key's release is not seen here */
static void release_all(void)
{
    for (int c = 0; c <= KEY_MAX; c++)
        if (g_down[c]) { g_down[c] = 0; panel_send(g_map[c], 0); }
    g_mod = 0;
}

static void raw_check(void)
{
    char b[16] = "";
    int pid = read_file(USBKEYS_RAW, b, sizeof b) > 0 ? atoi(b) : 0;
    if (pid > 0 && kill(pid, 0)) pid = 0;        /* it ended without cleaning up */
    if (pid < 0 || pid == g_raw) return;
    if (!pid != !g_raw) {
        struct input_event ev[16];
        if (pid) release_all();
        for (int i = 0; i < g_ndev; i++) {
            int r = ioctl(g_dev[i].fd, EVIOCGRAB, pid ? 0 : 1);
            if (g_debug) fprintf(stderr, "usbkeys: %s %s %d\n", g_dev[i].path, pid ? "let go" : "taken", r);
            while (!pid && read(g_dev[i].fd, ev, sizeof ev) > 0) {}
        }
    }
    g_raw = pid;
}

static void drop(int i)
{
    release_all();
    close(g_dev[i].fd);
    g_dev[i] = g_dev[--g_ndev];
}

static void handle(const struct input_event *ev)
{
    if (g_debug && ev->type != EV_SYN && ev->type != EV_MSC)
        fprintf(stderr, "usbkeys: type %d code %d value %d\n", ev->type, ev->code, ev->value);
    if (ev->type == EV_KEY && ev->code <= KEY_MAX) {
        int code = ev->code, p;
        if (code == BTN_LEFT) p = panel_key_code("multi.push");
        else if (code == BTN_RIGHT) p = panel_key_code("menu");
        else {
            static const struct { int code; unsigned bit; } MOD[] = {
                { KEY_LEFTCTRL, 1 }, { KEY_RIGHTCTRL, 2 }, { KEY_LEFTALT, 4 }, { KEY_RIGHTALT, 8 } };
            for (int i = 0; i < 4; i++)
                if (code == MOD[i].code) { if (ev->value) g_mod |= MOD[i].bit; else g_mod &= ~MOD[i].bit; }
            if (code == KEY_T && ev->value == 1 && (g_mod & 3) && (g_mod & 12)) {
                int fd = open(TERM_REQUEST, O_WRONLY | O_CREAT | O_CLOEXEC, 0644);
                if (fd >= 0) close(fd);
                return;
            }
            p = g_map[code];
        }
        if (p <= 0) return;
        if (g_mod && ev->value && code < BTN_MISC) return;    /* Ctrl+A is not A */
        if (p >= PANEL_KNOB_FIRST) {                    /* knobs: press and repeat */
            if (ev->value == 1 || ev->value == 2) knob_step(p, ev->value == 1);
        } else if (ev->value == 1 || (ev->value == 0 && g_down[code])) {
            g_down[code] = (uint8_t)ev->value;
            panel_send(p, ev->value);                   /* buttons: hold as long as the key */
        }
    } else if (ev->type == EV_REL && (ev->code == REL_WHEEL || ev->code == REL_HWHEEL)) {
        int v = ev->value, n = v < 0 ? -v : v;
        const char *k = ev->code == REL_WHEEL ? (v > 0 ? "multi-" : "multi+") : (v > 0 ? "hpos+" : "hpos-");
        int p = panel_key_code(k);
        for (int i = 0; i < n && i < 8; i++) knob_step(p, 1);
    }
}

int cmd_usbkeys(int argc, char **argv)
{
    conf_t c;
    memset(&c, 0, sizeof c);
    conf_load(&c, MAIN_CONF);
    if (!conf_int(&c, "USB_KEYS", 1)) return 0;
    g_debug = getenv("USBKEYS_DEBUG") != NULL;
    map_load();
    int in = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    /* at boot this starts before the first input device exists, and with it the
     * directory: without it there is nothing to watch, and a keyboard plugged in
     * later would never be seen */
    mkdir("/dev/input", 0755);
    int seen = in >= 0 && inotify_add_watch(in, "/dev/input", IN_CREATE | IN_DELETE | IN_ATTRIB) >= 0;
    mkdir(USBKEYS_DIR, 0755);
    int raw = in >= 0 ? inotify_add_watch(in, USBKEYS_DIR, IN_MOVED_TO | IN_DELETE) : -1;
    raw_check();
    scan();
    for (;;) {
        struct pollfd pf[MAX_DEV + 1];
        int n = 0;
        for (int i = 0; i < g_ndev; i++) { pf[n].fd = g_dev[i].fd; pf[n].events = POLLIN; pf[n].revents = 0; n++; }
        pf[n].fd = in; pf[n].events = POLLIN; pf[n].revents = 0;
        /* nothing to watch: look again every 5 s; a Terminal that was killed
         * leaves its file: look whether it still runs */
        if (poll(pf, n + 1, g_raw ? 1000 : seen ? -1 : 5000) < 0 && errno != EINTR) return 1;
        int dev = !seen;
        if (pf[n].revents & POLLIN) {
            char buf[1024] __attribute__((aligned(__alignof__(struct inotify_event))));
            ssize_t k;
            while ((k = read(in, buf, sizeof buf)) > 0)
                for (ssize_t o = 0; o + (ssize_t)sizeof(struct inotify_event) <= k; ) {
                    const struct inotify_event *e = (const void *)(buf + o);
                    if (e->wd != raw) dev = 1;
                    o += (ssize_t)(sizeof *e + e->len);
                }
        }
        raw_check();
        if (dev) {
            usleep(200000);                              /* let mdev set the node up */
            scan();
        }
        for (int i = n - 1; i >= 0; i--) {
            if (!pf[i].revents) continue;
            struct input_event ev[16];
            ssize_t r = read(g_dev[i].fd, ev, sizeof ev);
            if (r < 0 && errno == EAGAIN) continue;
            if (r <= 0 || (pf[i].revents & (POLLERR | POLLHUP))) {
                klog("usbkeys: %s removed", g_dev[i].path);
                drop(i);
                continue;
            }
            for (size_t k = 0; k < (size_t)r / sizeof ev[0] && !g_raw; k++) handle(&ev[k]);
        }
    }
}
