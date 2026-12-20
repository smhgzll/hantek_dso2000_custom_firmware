/* make test-term: the scope's Terminal screen (term_ui.c) with a made-up
 * 800 x 480 framebuffer, front panel and USB keyboard: types into a real
 * shell of this PC and looks at what the screen shows.
 *   screen_test OUTDIR    also writes the pictures there (PPM) */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <linux/input.h>

static int kbd_fd = -1, panel_fd = -1, grabs, refuse;
static int fake_ioctl(int fd, unsigned long req, void *arg)
{
    if (fd != kbd_fd && fd != panel_fd) return -1;
    if (_IOC_NR(req) == _IOC_NR(EVIOCGNAME(0))) { strcpy(arg, fd == panel_fd ? "afg3050_kbd" : "a keyboard"); return 0; }
    if (req == EVIOCGRAB) {
        if (arg && fd == kbd_fd && refuse > 0) { refuse--; errno = EBUSY; return -1; }   /* usbkeys still has it */
        grabs += arg ? 1 : 0;
        return 0;
    }
    if (_IOC_NR(req) == _IOC_NR(EVIOCGBIT(EV_KEY, 0))) { memset(arg, fd == kbd_fd ? 0xff : 0, KEY_MAX / 8); return 0; }
    return -1;
}
#include "../../src/dsomod/dsomod.h"
#undef CONF_DIR
#undef USBKEYS_DIR
#define CONF_DIR TEST_DIR                 /* terminal.conf, network.conf of the test */
#undef USBKEYS_RAW
#define USBKEYS_DIR TEST_DIR "/usbkeys"
#define USBKEYS_RAW USBKEYS_DIR "/raw"
#define ioctl(fd, req, arg) fake_ioctl(fd, req, (void *)(long)(arg))
#include "../../src/dsomod/term_ui.c"
#undef ioctl

static int bad;
static void ok(int c, const char *what) { printf("%s %s\n", c ? "ok  " : "FAIL", what); if (!c) bad++; }

void klog(const char *fmt, ...) { (void)fmt; }
void oom_adj(int v) { (void)v; }
void phoenix_stop(void) {}
void phoenix_start(void) {}
int phoenix_pid(void) { return 0; }

/* input.c's part, on two pipes */
int input_open(input_t *in, const conf_t *c)
{
    (void)c;
    memset(in, 0, sizeof *in);
    in->fds[0] = panel_fd; in->panel[0] = 1; in->n = 1;
    if (kbd_fd >= 0) { in->fds[1] = kbd_fd; in->n = 2; }
    return 0;
}
void input_close(input_t *in) { in->n = 0; }
int input_is_knob(const input_t *in, int code) { return in->last_panel && code >= PANEL_KNOB_FIRST && code <= PANEL_KNOB_LAST; }
int input_panel_action(input_t *in, int code) { (void)in; return code == 1 ? K_BACK : code == 46 ? K_UP : code == 45 ? K_DOWN : K_OTHER; }
int input_raw(input_t *in, int ms, int *type, int *code, int *value)
{
    (void)ms;
    for (int i = 0; i < in->n; i++) {
        struct input_event ev;
        if (read(in->fds[i], &ev, sizeof ev) != sizeof ev) continue;
        *type = ev.type; *code = ev.code; *value = ev.value;
        in->last_panel = in->panel[i];
        return 1;
    }
    return 0;
}

void input_mouse(input_t *in) { (void)in; }                    /* (tests/mouse) */
void input_spots(input_t *in) { (void)in; }
void input_spot(input_t *in, int x, int y, int w, int h, int id) { (void)in; (void)x; (void)y; (void)w; (void)h; (void)id; }
void input_spot_key(input_t *in, int x, int y, int w, int h, int key, int raw) { (void)in; (void)x; (void)y; (void)w; (void)h; (void)key; (void)raw; }
int input_mouse_there(const input_t *in) { (void)in; return 0; }

static void ev(int fd, int code, int value)
{
    struct input_event e;
    memset(&e, 0, sizeof e);
    e.type = EV_KEY; e.code = (unsigned short)code; e.value = value;
    if (write(fd, &e, sizeof e) < 0) {}
}
static void tap(int fd, int code) { ev(fd, code, 1); ev(fd, code, 0); }
static void text(int fd, const char *s)           /* US layout, what these tests type */
{
    static const char *const R[] = { "`1234567890-=", "qwertyuiop[]", "asdfghjkl;'", "\\", "zxcvbnm,./" };
    static const char *const H[] = { "~!@#$%^&*()_+", "QWERTYUIOP{}", "ASDFGHJKL:\"", "|", "ZXCVBNM<>?" };
    static const int B[] = { 1, 16, 30, 43, 44 };
    for (; *s; s++) {
        if (*s == ' ') { tap(fd, KEY_SPACE); continue; }
        if (*s == '\n') { tap(fd, KEY_ENTER); continue; }
        for (int r = 0; r < 5; r++) for (int up = 0; up < 2; up++) {
            const char *p = strchr(up ? H[r] : R[r], *s);
            if (!p) continue;
            int i = (int)(p - (up ? H[r] : R[r])), code = r == 0 && i == 0 ? KEY_GRAVE : r == 0 ? B[0] + i : B[r] + i;
            if (up) ev(fd, KEY_LEFTSHIFT, 1);
            tap(fd, code);
            if (up) ev(fd, KEY_LEFTSHIFT, 0);
        }
    }
}

static const char *g_out;
static void picture(const ui_t *u, const char *name)
{
    if (!g_out) return;
    char p[400];
    snprintf(p, sizeof p, "%s/%s.ppm", g_out, name);
    FILE *f = fopen(p, "w");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", u->fb.w, u->fb.h);
    for (int i = 0; i < u->fb.w * u->fb.h; i++) {
        uint16_t c = ((uint16_t *)(void *)u->fb.mem)[i];       /* red and blue swapped, as the LCD is wired */
        unsigned char b[3] = { (unsigned char)((c & 31) << 3), (unsigned char)((c >> 5 & 63) << 2), (unsigned char)((c >> 11) << 3) };
        fwrite(b, 1, 3, f);
    }
    fclose(f);
}

/* runs the screen while a child process types; what: how it is left */
static ui_t g_u;
static void run(const char *name, int keyboard, void (*script)(int kbd, int panel))
{
    int k[2], p[2];
    if (pipe2(k, O_NONBLOCK) || pipe2(p, O_NONBLOCK)) exit(2);
    kbd_fd = keyboard ? k[0] : -1; panel_fd = p[0];
    pid_t c = fork();
    if (c == 0) { usleep(300000); script(k[1], p[1]); _exit(0); }
    alarm(20);
    term_screen(&g_u);
    alarm(0);
    waitpid(c, NULL, 0);
    picture(&g_u, name);
    close(k[0]); close(k[1]); close(p[0]); close(p[1]);
}

static int count(uint16_t want, int y0, int y1)
{
    int n = 0;
    for (int i = y0 * 800; i < y1 * 800; i++) n += ((uint16_t *)(void *)g_u.fb.mem)[i] == want;
    return n;
}
static int lit(int y0, int y1)                     /* pixels that are not the background */
{
    return (y1 - y0) * 800 - count(((uint16_t *)(void *)g_u.fb.mem)[479 * 800 + 799], y0, y1);
}

static void wait_ms(int ms) { usleep((useconds_t)ms * 1000); }
static void close_keys(int kbd) { ev(kbd, KEY_LEFTCTRL, 1); ev(kbd, KEY_LEFTALT, 1); tap(kbd, KEY_T); }

static void s_shell(int kbd, int panel)
{
    (void)panel;
    text(kbd, "PS1='# '\nclear\necho \"a|b\" > " TEST_DIR "/typed; stty size > " TEST_DIR "/size\n"); wait_ms(200);
    text(kbd, "printf '\\033[1;31mred \\033[32mgreen \\033[44;37m on blue \\033[0m \\033[7mreverse\\033[0m \\033[4munderlined\\033[0m\\n'\n");
    text(kbd, "printf '\\033(0lqqqqwqqqqk\\nx ab x 12 x\\nmqqqqvqqqqj\\033(B  \\304\\237\\303\\274\\305\\237\\304\\261\\303\\266\\303\\247 \\304\\260\\n'\n");
    text(kbd, "ls -C --color=always /usr\n"); wait_ms(400);
    close_keys(kbd); wait_ms(300);
}
static void s_scroll(int kbd, int panel)
{
    text(kbd, "clear; seq 1 300\n"); wait_ms(500);
    for (int i = 0; i < 4; i++) { ev(panel, 46, 0); wait_ms(60); }     /* V0 knob: 12 lines back */
    wait_ms(200);
    tap(panel, 1); wait_ms(300);                                       /* Menu key */
}
static void s_exit(int kbd, int panel) { (void)panel; text(kbd, "exit\n"); wait_ms(500); }
static void s_nokbd(int kbd, int panel) { (void)kbd; wait_ms(300); tap(panel, 1); wait_ms(200); }
static void s_layout(int kbd, int panel)
{
    (void)panel;
    ev(kbd, KEY_LEFTCTRL, 1); ev(kbd, KEY_LEFTALT, 1); tap(kbd, KEY_K); ev(kbd, KEY_LEFTALT, 0); ev(kbd, KEY_LEFTCTRL, 0);
    text(kbd, "echo ");
    tap(kbd, KEY_I); tap(kbd, KEY_LEFTBRACE);                          /* ı ğ on the Turkish layout */
    ev(kbd, KEY_RIGHTALT, 1); tap(kbd, KEY_2); ev(kbd, KEY_RIGHTALT, 0);   /* AltGr+2: £, then > with AltGr+1 */
    ev(kbd, KEY_RIGHTALT, 1); tap(kbd, KEY_1); ev(kbd, KEY_RIGHTALT, 0);
    text(kbd, " typed2"); tap(kbd, KEY_ENTER); wait_ms(300);
    close_keys(kbd); wait_ms(200);
}
static void on_alarm(int s) { (void)s; printf("FAIL the screen did not close\n"); fflush(stdout); _exit(1); }

static int file_is(const char *name, const char *want)
{
    char p[300], b[200] = "";
    snprintf(p, sizeof p, "%s/%s", TEST_DIR, name);
    FILE *f = fopen(p, "r");
    if (f) { size_t n = fread(b, 1, sizeof b - 1, f); b[n] = 0; fclose(f); }
    if (strcmp(b, want)) printf("     %s: \"%s\"\n", name, b);
    return !strcmp(b, want);
}

int main(int argc, char **argv)
{
    g_out = argc > 1 ? argv[1] : NULL;
    signal(SIGALRM, on_alarm);
    setenv("HISTFILE", "", 1);
    mkdir(TEST_DIR, 0755); mkdir(USBKEYS_DIR, 0755);
    unlink(TERM_CONF); unlink(USBKEYS_RAW);              /* of an earlier run: its layout would type other letters */
    fb_t *f = &g_u.fb;
    memset(f, 0, sizeof *f);
    f->fd = f->tty_fd = -1; f->w = 800; f->h = 480; f->bpp = 16; f->stride = 1600; f->len = 800 * 480 * 2;
    f->mem = calloc(1, f->len); f->back = calloc(800 * 480, 4);

    refuse = 3;
    run("shell", 1, s_shell);
    ok(file_is("typed", "a|b\n"), "typed into the shell: letters, quotes, |, >, /");
    ok(file_is("size", "25 88\n"), "88 columns and 25 rows on the scope's LCD");
    ok(grabs >= 2, "takes the keyboard after usbkeys let it go");
    ok(access(USBKEYS_RAW, F_OK) != 0, "gives it back at the end");
    ok(lit(30, 480) > 5000, "there is text on the screen");
    run("scroll", 1, s_scroll);
    ok(lit(30, 480) > 2000, "scrolled back with the V0 knob, closed with the Menu key");
    run("exit", 1, s_exit);
    ok(1, "exit closes it");
    run("no-keyboard", 0, s_nokbd);
    ok(1, "without a keyboard the Menu key closes it");
    if (chdir(TEST_DIR)) {}
    setenv("HOME", TEST_DIR, 1);
    run("layout", 1, s_layout);
    conf_t c = {0};
    ok(!conf_load(&c, TERM_CONF) && !strcmp(conf_get(&c, "KEYBOARD", ""), "tr"), "Ctrl+Alt+K: the next layout, kept in terminal.conf");
    printf(bad ? "%d FAILED\n" : "all passed\n", bad);
    return bad != 0;
}
