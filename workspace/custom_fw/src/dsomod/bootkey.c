/* bootkey.c - the boot key check and the boot menu (docs/RECOVERY.md)
 *
 *   dsomod bootkey          started in the background by dsomod-boot early
 *                           (S04dsomod-boot.sh) at every start; ends by itself
 *   dsomod bootkey menu     the boot menu now (stops phoenix); Utility >
 *                           System > Boot Menu
 *   dsomod safe [...]       = dsomod-boot safe [...]
 *   dsomod boot [...]       = dsomod-boot [...]
 *
 * No key can be read before phoenix runs /dso/etc/load_fpga_kb.sh: the
 * keypad is a part of the FPGA, and the same script switches the front USB
 * port to host mode. So this waits for the keypad's input device and then
 * watches, for BOOTKEY_WINDOW seconds:
 *   - the front panel key BOOTKEY (default 26, Help), held BOOTKEY_HOLD_MS
 *     (default 2000): the boot menu;
 *   - BOOTKEY_DEFAULTS (default 28, Default Setup), held as long: the boot
 *     menu, at "Factory defaults";
 *   - the same for BOOTKEY_USB (default 88, F12) on any USB keyboard;
 *   - a file "dsomod_safe" in the USB stick's root (until 30 s after the
 *     window): this start goes on in safe mode, with no boot menu.
 * It reads the key state with EVIOCGKEY, which works even while phoenix holds
 * the keypad with EVIOCGRAB (safe mode: no nograb.so), and grabs nothing.
 *
 * "Safe mode now": /tmp/dsomod-safeboot, dsomod's services stopped, phoenix
 * started again without LD_PRELOAD (hw.c phoenix_start reads the flag).
 */
#include "dsomod.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <linux/input.h>

#define BOOT_TOOL   "/usr/sbin/dsomod-boot"
#define STICK_SAFE  USB_ROOT "/dsomod_safe"
#define MAXKBD      8
#define NBITS(x)    (((x) + 8 * sizeof(long) - 1) / (8 * sizeof(long)))
#define BIT(a, b)   (((a)[(b) / (8 * sizeof(long))] >> ((b) % (8 * sizeof(long)))) & 1)

static long ms_now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000L + t.tv_nsec / 1000000;
}

static int run_tool(const char *a1, const char *a2);

static void boot_log(const char *msg)
{
    klog("bootkey: %s", msg);
    run_tool("note", msg);
}

static int run_tool(const char *a1, const char *a2)
{
    pid_t p = fork();
    if (p == 0) {
        int fd = open("/dev/null", O_RDWR);
        if (fd >= 0) { dup2(fd, 0); dup2(fd, 1); dup2(fd, 2); }
        execl("/bin/sh", "sh", BOOT_TOOL, a1, a2, (char *)NULL);
        _exit(127);
    }
    int st = 0;
    if (p < 0 || waitpid(p, &st, 0) < 0) return -1;
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

/* ------------------------------------------------------------ devices */
static int key_down(int fd, int code)
{
    unsigned long st[NBITS(KEY_MAX + 1)];
    memset(st, 0, sizeof st);
    if (fd < 0 || code <= 0 || code > KEY_MAX) return 0;
    if (ioctl(fd, EVIOCGKEY(sizeof st), st) < 0) return 0;
    return BIT(st, code);
}

static void drain(int fd)
{
    struct input_event ev[16];
    while (fd >= 0 && read(fd, ev, sizeof ev) > 0) {}
}

/* the front panel (panel = 1) or the keyboards that have key `code` */
static int open_devices(int panel, int code, int *fds, char names[][16], int max)
{
    int n = 0;
    DIR *d = opendir("/dev/input");
    if (!d) return 0;
    struct dirent *e;
    while ((e = readdir(d)) && n < max) {
        if (strncmp(e->d_name, "event", 5)) continue;
        char p[300], name[64] = "";
        snprintf(p, sizeof p, "/dev/input/%.20s", e->d_name);
        int fd = open(p, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        ioctl(fd, EVIOCGNAME(sizeof name - 1), name);
        int is_panel = !strcmp(name, PANEL_NAME);
        unsigned long bits[NBITS(KEY_MAX + 1)];
        memset(bits, 0, sizeof bits);
        int has = code > 0 && ioctl(fd, EVIOCGBIT(EV_KEY, sizeof bits), bits) >= 0 && BIT(bits, code);
        if (panel ? is_panel : (!is_panel && has)) {
            if (names) snprintf(names[n], 16, "%.15s", e->d_name);
            fds[n++] = fd;
        } else close(fd);
    }
    closedir(d);
    return n;
}

/* ------------------------------------------------------------ safe mode now */
/* every other "dsomod" process (watch, usbkeys, web, scpi, jobs) */
static void stop_services(void)
{
    system("[ -x /usr/sbin/dsomod-net ] && /usr/sbin/dsomod-net stop >/dev/null 2>&1");
    for (int pass = 0; pass < 2; pass++) {
        DIR *d = opendir("/proc");
        if (!d) return;
        struct dirent *e;
        while ((e = readdir(d))) {
            int pid = atoi(e->d_name);
            if (pid <= 1 || pid == getpid()) continue;
            char p[64], comm[32];
            snprintf(p, sizeof p, "/proc/%d/comm", pid);
            if (read_file(p, comm, sizeof comm) < 0) continue;
            comm[strcspn(comm, "\n")] = 0;
            if (!strcmp(comm, "dsomod")) kill(pid, pass ? SIGKILL : SIGTERM);
        }
        closedir(d);
        if (!pass) usleep(800000);
    }
}

static void notice(const char *title, const char *l1, const char *l2, const char *l3, int ms);

void boot_safe_now(const char *why)
{
    if (!file_exists(SAFEBOOT_FILE)) {     /* already safe: phoenix is only started again */
        FILE *f = fopen(SAFEBOOT_FILE ".new", "w");
        if (f) { fprintf(f, "%s\n", why); fclose(f); rename(SAFEBOOT_FILE ".new", SAFEBOOT_FILE); }
        char m[160];
        snprintf(m, sizeof m, "safe mode now: %s", why);
        boot_log(m);
    }
    phoenix_stop();
    stop_services();
    /* scale 2: 47 characters a line */
    notice("SAFE MODE", why, "dsomod is off until the next start.",
           strstr(why, "stick") ? "Take out the stick, then switch off and on."
                                : "Normal start: switch the scope off and on.", 5000);
    phoenix_start();               /* no LD_PRELOAD: SAFEBOOT_FILE exists */
}

/* ------------------------------------------------------------ screen */
#define BM_BG    0x0b0f14
#define BM_TEXT  0xd8dee9
#define BM_DIM   0x7b8794
#define BM_TITLE 0xf2c230
#define BM_SEL   0x1f6feb
#define BM_WARN  0xf0883e

static void notice(const char *title, const char *l1, const char *l2, const char *l3, int ms)
{
    fb_t fb;
    if (fb_open(&fb, "/dev/fb0")) return;
    fb_fill(&fb, 0, 0, fb.w, fb.h, BM_BG);
    fb_text(&fb, 40, 60, title, BM_WARN, 3);
    if (l1) fb_text(&fb, 40, 150, l1, BM_TEXT, 2);
    if (l2) fb_text(&fb, 40, 200, l2, BM_TEXT, 2);
    if (l3) fb_text(&fb, 40, 250, l3, BM_DIM, 2);
    fb_flush(&fb);
    fb_close(&fb);
    if (ms > 0) usleep(ms * 1000);
}

static const char *const ITEMS[] = {
    "Normal start",
    "Safe mode (this start)",
    "Start without any mods",
    "Reset dsomod settings",
    "Reset scope UI settings",
    "Factory defaults",
};
enum { I_NORMAL, I_SAFE, I_NOMODS, I_DSOMOD, I_UI, I_FACTORY };
#define NITEMS ((int)(sizeof ITEMS / sizeof ITEMS[0]))
static const char *const HELP[] = {
    "phoenix with dsomod, as usual",
    "no dsomod in phoenix, no dsomod services",
    "restarts; USB console and reset daemon stay",
    "dsomod's settings only; WiFi and passwords stay",
    "phoenix's saved setup; calibration stays",
    "both of these; WiFi, passwords, time zone and calibration stay",
};

static void draw_menu(fb_t *fb, int sel, int idle, int left_s)
{
    fb_fill(fb, 0, 0, fb->w, fb->h, BM_BG);
    fb_text(fb, 32, 24, "dsomod boot menu", BM_TITLE, 3);
    for (int i = 0; i < NITEMS; i++) {
        int y = 88 + i * 55;
        if (i == sel) fb_fill(fb, 24, y - 6, fb->w - 48, 52, BM_SEL);
        fb_textf(fb, 40, y, i == sel ? 0xffffff : BM_TEXT, 2, "F%d  %s", i + 1, ITEMS[i]);
        const char *h = i == 0 && file_exists(SAFEBOOT_FILE) ? "restarts the scope without safe mode" : HELP[i];
        fb_text(fb, 104, y + 28, h, i == sel ? 0xffffff : BM_DIM, 1);
    }
    fb_textf(fb, 32, fb->h - 48, BM_DIM, 1,
             "F1-F6, or the V0 knob and push it (USB keyboard: F1-F6, arrows, Enter).");
    fb_textf(fb, 32, fb->h - 26, BM_DIM, 1,
             "No key for %d s: %s.", left_s, ITEMS[idle]);
    fb_flush(fb);
}

/* sel: where it begins, idle: the item that is taken when nobody is there.
 * Returns the item, or -1 if the screen could not be used (safe mode then) */
static int run_menu(int sel, int idle, int timeout_s)
{
    conf_t cf = {0};
    conf_load(&cf, MAIN_CONF);
    fb_t fb; input_t in;
    if (fb_open(&fb, "/dev/fb0")) return -1;
    if (input_open(&in, &cf)) { fb_close(&fb); return -1; }
    input_settle(&in, 15000);                 /* the boot key is still held */
    long end = ms_now() + timeout_s * 1000L;
    int choice = -1;
    while (choice < 0) {
        long left = end - ms_now();
        if (left <= 0) { choice = idle; break; }
        draw_menu(&fb, sel, idle, (int)(left / 1000) + 1);
        int raw = 0;
        int k = input_wait(&in, 1000, &raw);
        if (k == K_NONE) continue;
        end = ms_now() + timeout_s * 1000L;   /* someone is there: wait again */
        if (k == K_UP || k == K_LEFT) sel = (sel + NITEMS - 1) % NITEMS;
        else if (k == K_DOWN || k == K_RIGHT) sel = (sel + 1) % NITEMS;
        else if (k == K_OK) choice = sel;
        else if (k == K_OTHER && in.last_panel && raw >= 2 && raw < 2 + NITEMS) choice = raw - 2;
        else if (k == K_OTHER && !in.last_panel && raw >= KEY_F1 && raw < KEY_F1 + NITEMS) choice = raw - KEY_F1;
    }
    input_settle(&in, 3000);
    input_close(&in);
    fb_close(&fb);
    return choice;
}

static void do_reboot(void)
{
    sync();
    system("reboot");
    sleep(20);
    system("reboot -f");
}

static void boot_menu(int sel, int idle)
{
    boot_log("boot menu");
    phoenix_stop();
    int c = run_menu(sel, idle, 60);
    char m[96];
    snprintf(m, sizeof m, "boot menu: %s", c >= 0 ? ITEMS[c] : "no screen, safe mode");
    boot_log(m);
    switch (c) {
    case I_NORMAL:
        if (!file_exists(SAFEBOOT_FILE)) { phoenix_start(); break; }
        /* this start is a safe one (dsomod safe on, the boot counter, all
         * mods off): dsomod's services did not start, so restart normally */
        run_tool("safe", "off");
        run_tool("mods", "on");
        notice("Restarting", "The next start is a normal one.", NULL, NULL, 2000);
        do_reboot();
        break;
    case I_NOMODS:
        run_tool("mods", "once");
        notice("Restarting", "The next start runs without any mods.", NULL, NULL, 2000);
        do_reboot();
        break;
    case I_DSOMOD:
        run_tool("reset-settings", NULL);
        notice("Restarting", "dsomod's settings are back to the defaults.", NULL, NULL, 2000);
        do_reboot();
        break;
    case I_UI:
        run_tool("ui-reset", NULL);
        notice("Restarting", "phoenix's saved UI settings were removed.", NULL, NULL, 2000);
        do_reboot();
        break;
    case I_FACTORY:
        run_tool("factory", NULL);
        notice("Restarting", "The scope's and dsomod's settings", "are back to the defaults.", NULL, 2000);
        do_reboot();
        break;
    default:
        boot_safe_now("boot menu");
        break;
    }
}

/* ------------------------------------------------------------ the check */
static int bootkey_watch(void)
{
    conf_t cf = {0};
    conf_load(&cf, MAIN_CONF);
    int key = (int)conf_int(&cf, "BOOTKEY", 26);
    int dkey = (int)conf_int(&cf, "BOOTKEY_DEFAULTS", 28);
    int ukey = (int)conf_int(&cf, "BOOTKEY_USB", KEY_F12);
    long hold = conf_int(&cf, "BOOTKEY_HOLD_MS", 2000);
    long window = 1000L * conf_int(&cf, "BOOTKEY_WINDOW", 20);
    if (hold < 500) hold = 500;
    if (window < 5000) window = 5000;
    int panel = -1, kbd[MAXKBD], nkbd = 0;
    char kname[MAXKBD][16];
    long t_start = ms_now(), t0 = 0, held = 0, dheld = 0, last_scan = 0;
    for (;;) {
        long now = ms_now();
        if (now - last_scan >= (t0 ? 1000 : 500)) {
            last_scan = now;
            if (panel < 0 && open_devices(1, 0, &panel, NULL, 1) == 1) {
                t0 = now;
                klog("bootkey: keypad after %ld s; watching key %d / USB key %d for %ld s",
                     (now - t_start) / 1000, key, ukey, window / 1000);
            }
            if (t0 && ukey > 0 && now - t0 < window) {       /* keyboards come and go */
                for (int i = 0; i < nkbd; i++) close(kbd[i]);
                nkbd = open_devices(0, ukey, kbd, kname, MAXKBD);
            }
            /* the stick: mounted a few seconds after the keypad appears */
            if (!file_exists(SAFEBOOT_FILE) && file_exists(STICK_SAFE)) {
                boot_safe_now("dsomod_safe file on the USB stick");
                break;
            }
        }
        if (!t0 && now - t_start > 300000) { klog("bootkey: no keypad after 300 s"); break; }
        if (t0 && now - t0 > window + 30000) break;
        if (t0 && now - t0 < window) {
            drain(panel);
            int down = key > 0 && key_down(panel, key);
            for (int i = 0; i < nkbd && !down; i++) { drain(kbd[i]); down = key_down(kbd[i], ukey); }
            if (!down) held = 0;
            else if (!held) held = now;
            else if (now - held >= hold) {
                klog("bootkey: boot key held %ld ms", now - held);
                boot_menu(I_SAFE, I_SAFE);
                break;
            }
            if (dkey <= 0 || down || !key_down(panel, dkey)) dheld = 0;
            else if (!dheld) dheld = now;
            else if (now - dheld >= hold) {
                klog("bootkey: defaults key held %ld ms", now - dheld);
                boot_menu(I_FACTORY, I_NORMAL);
                break;
            }
        }
        usleep(100000);
    }
    if (panel >= 0) close(panel);
    for (int i = 0; i < nkbd; i++) close(kbd[i]);
    return 0;
}

static int exec_tool(int argc, char **argv, const char *first)
{
    char *a[16];
    int n = 0;
    a[n++] = "sh"; a[n++] = BOOT_TOOL;
    if (first) a[n++] = (char *)first;
    for (int i = 1; i < argc && n < 15; i++) a[n++] = argv[i];
    a[n] = NULL;
    execv("/bin/sh", a);
    perror(BOOT_TOOL);
    return 1;
}

int cmd_bootkey(int argc, char **argv)
{
    if (argc > 1 && !strcmp(argv[1], "menu")) { boot_menu(I_NORMAL, I_NORMAL); return 0; }
    if (argc > 1 && !strcmp(argv[1], "safe-now")) { boot_safe_now(argc > 2 ? argv[2] : "dsomod bootkey safe-now"); return 0; }
    signal(SIGHUP, SIG_IGN);
    return bootkey_watch();
}

int cmd_safe(int argc, char **argv) { return exec_tool(argc, argv, "safe"); }
int cmd_boot(int argc, char **argv) { return exec_tool(argc, argv, NULL); }
