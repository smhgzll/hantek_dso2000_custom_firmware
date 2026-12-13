/* make test-term: usbkeys.c's keys with Ctrl and Alt, the Terminal's shortcut
 * and the hand-over of the keyboards, with pipes for the devices. */
#define _GNU_SOURCE
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/inotify.h>
#include <linux/input.h>
static int grab = -1;
static int fake_ioctl(int fd, unsigned long req, long arg) { (void)fd; if (req == EVIOCGRAB) grab = arg != 0; return 0; }
#include "../../src/dsomod/dsomod.h"
#undef TERM_REQUEST
#undef USBKEYS_DIR
#undef USBKEYS_RAW
#define TERM_REQUEST TEST_DIR "/term_request"
#define USBKEYS_DIR TEST_DIR
#define USBKEYS_RAW TEST_DIR "/raw"
#define ioctl(fd, req, arg) fake_ioctl(fd, req, (long)(arg))
#include "../../src/dsomod/usbkeys.c"
#undef ioctl

void klog(const char *fmt, ...) { (void)fmt; }
int conf_load(conf_t *c, const char *p) { (void)c; (void)p; return -1; }
long conf_int(const conf_t *c, const char *k, long d) { (void)c; (void)k; return d; }
int read_file(const char *path, char *buf, size_t len)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0) return -1;
    ssize_t n = read(fd, buf, len - 1);
    close(fd);
    buf[n > 0 ? n : 0] = 0;
    return (int)n;
}
/* "f1" -> 2, "auto" -> 20, ...: only that they differ counts here */
int panel_key_code(const char *n)
{
    static const char *const N[] = { "menu", "f1", "trigger", "auto", "run", "multi-", "multi+", "multi.push" };
    static const int C[] = { 1, 2, 10, 20, 21, 46, 45, 33 };
    for (int i = 0; i < 8; i++) if (!strcmp(N[i], n)) return C[i];
    return 60;
}

static int bad, rd;
static char *sent(void)                            /* what the panel got: "20+ 20-" */
{
    static char s[400];
    struct input_event ev[2];
    s[0] = 0;
    while (read(rd, ev, sizeof ev) == (ssize_t)sizeof ev)
        snprintf(s + strlen(s), sizeof s - strlen(s), "%s%d%c", s[0] ? " " : "", ev[0].code, ev[0].value ? '+' : '-');
    return s;
}
static void ok(int c, const char *what) { printf("%s %s\n", c ? "ok  " : "FAIL", what); if (!c) bad++; }
static void is(const char *want, const char *what)
{
    char *s = sent();
    int c = !strcmp(s, want);
    printf("%s %s: \"%s\"\n", c ? "ok  " : "FAIL", what, s);
    if (!c) bad++;
}
static void key(int code, int v) { struct input_event e; memset(&e, 0, sizeof e); e.type = EV_KEY; e.code = (unsigned short)code; e.value = v; handle(&e); }
static void raw(int pid)
{
    char b[16];
    int fd = open(USBKEYS_RAW, O_WRONLY | O_CREAT | O_TRUNC, 0644), n = snprintf(b, sizeof b, "%d\n", pid);
    if (write(fd, b, (size_t)n) < 0) {}
    close(fd);
}

int main(void)
{
    int p[2], k[2];
    if (pipe2(p, O_NONBLOCK) || pipe2(k, O_NONBLOCK)) return 2;
    rd = p[0]; g_panel = p[1];
    g_dev[0].fd = k[0]; g_ndev = 1;
    unlink(TERM_REQUEST); unlink(USBKEYS_RAW);
    map_load();
    key(KEY_A, 1); key(KEY_A, 2); key(KEY_A, 0); is("20+ 20-", "a: Auto, held as long as the key");
    key(KEY_UP, 1); usleep(130000); key(KEY_UP, 2); key(KEY_UP, 0); is("46+ 46- 46+ 46-", "Up: the knob, and it repeats");
    key(KEY_LEFTCTRL, 1); key(KEY_A, 1); key(KEY_A, 0); is("", "Ctrl+A: nothing");
    key(KEY_LEFTALT, 1); key(KEY_T, 1); key(KEY_T, 0); is("", "Ctrl+Alt+T: no Trigger key");
    ok(!access(TERM_REQUEST, F_OK), "Ctrl+Alt+T asks for the Terminal");
    key(KEY_LEFTALT, 0); key(KEY_LEFTCTRL, 0); unlink(TERM_REQUEST);
    key(KEY_T, 1); key(KEY_T, 0); is("10+ 10-", "t alone: Trigger");
    ok(access(TERM_REQUEST, F_OK), "t alone asks for nothing");
    key(KEY_R, 1); key(KEY_LEFTCTRL, 1); key(KEY_R, 0); key(KEY_LEFTCTRL, 0); is("21+ 21-", "Ctrl pressed while a key is down: its release still comes");
    key(KEY_ENTER, 1); sent();
    raw(getpid()); raw_check(); is("33-", "the Terminal opens: no button stays down");
    ok(g_raw == getpid() && grab == 0, "the keyboards are let go");
    struct input_event e = { 0 };
    if (write(k[1], &e, sizeof e) < 0) {}
    unlink(USBKEYS_RAW); raw_check(); ok(g_raw == 0 && grab == 1, "and taken again");
    ok(read(k[0], &e, sizeof e) < 0, "what was typed in between is dropped");
    raw(getpid()); raw_check(); raw(999999999); raw_check(); ok(g_raw == 0 && grab == 1, "a Terminal that ended without cleaning up");
    grab = -1; raw(0); raw_check(); ok(g_raw == 0 && grab == -1, "a file without a process: nothing");
    unlink(USBKEYS_RAW);
    key(KEY_A, 1); sent(); drop(0); is("20-", "a keyboard that is pulled out: its button does not stay down");
    printf(bad ? "%d FAILED\n" : "all passed\n", bad);
    return bad != 0;
}
