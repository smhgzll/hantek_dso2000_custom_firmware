/* evdev input: all /dev/input/event* devices, keys mapped through config */
#include "dsomod.h"
#include "mouse.h"
#include "dark.h"
#include <dirent.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <linux/input.h>

static const char *act_key[7] = { NULL, "KEY_UP", "KEY_DOWN", "KEY_LEFT", "KEY_RIGHT", "KEY_OK", "KEY_BACK" };
static const char *act_def[7] = { NULL, "103", "108", "105", "106", "28,96", "1,14" };
/* front panel (fpga_i2c_kb.ko): codes are the driver's, not PC key codes.
 * V0 knob ccw/cw = up/down, horizontal position knob ccw/cw = left/right,
 * V0 push = OK, Menu (menu off) key = back. Found in the hantek-dso2c10
 * emulator with phoenix's own help screens, see emu/suniv/README.md. */
static const char *act_pkey[7] = { NULL, "PANEL_UP", "PANEL_DOWN", "PANEL_LEFT", "PANEL_RIGHT", "PANEL_OK", "PANEL_BACK" };
static const char *act_pdef[7] = { NULL, "46", "45", "42", "41", "33", "1" };

int input_open(input_t *in, const conf_t *c)
{
    memset(in, 0, sizeof *in);
    for (int a = 1; a < 7; a++) {
        in->nmap[a] = conf_codes(c, act_key[a], act_def[a], in->map[a], 8);
        in->npmap[a] = conf_codes(c, act_pkey[a], act_pdef[a], in->pmap[a], 8);
    }
    DIR *d = opendir("/dev/input");
    if (!d) return -1;
    struct dirent *e;
    while ((e = readdir(d)) && in->n < 16) {
        if (strncmp(e->d_name, "event", 5)) continue;
        char p[300]; snprintf(p, sizeof p, "/dev/input/%s", e->d_name);
        int fd = open(p, O_RDONLY | O_NONBLOCK);
        if (fd < 0) continue;
        char name[64] = "";
        ioctl(fd, EVIOCGNAME(sizeof name - 1), name);
        in->panel[in->n] = !strcmp(name, PANEL_NAME);
        in->fds[in->n++] = fd;
    }
    closedir(d);
    return in->n ? 0 : -1;
}

void input_close(input_t *in)
{
    input_grab(in, 0);
    for (int i = 0; i < in->n; i++) close(in->fds[i]);
    in->n = 0;
    if (in->mouse) { mouse_close(in->mouse); free(in->mouse); in->mouse = NULL; }
}

#define REP_FIRST_MS 450
#define REP_MS       130

static long long now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000LL + t.tv_nsec / 1000000;
}

/* ------------------------------------------------------------ the mouse */
#define SPOT_KEY 0x10000                 /* an id: a key, K_* << 8 and the raw code */

void input_mouse(input_t *in)
{
    if (in->mouse || !(in->mouse = malloc(sizeof *in->mouse))) return;
    if (mouse_open(in->mouse, 0, 0, 32000, 32000, 0)) { free(in->mouse); in->mouse = NULL; }
}
void input_spots(input_t *in) { if (in->mouse) mouse_clear(in->mouse); }
void input_spot(input_t *in, int x, int y, int w, int h, int id) { if (in->mouse) mouse_spot(in->mouse, x, y, w, h, id); }
void input_spot_key(input_t *in, int x, int y, int w, int h, int key, int raw)
{
    input_spot(in, x, y, w, h, SPOT_KEY | key << 8 | raw);
}
int input_mouse_there(const input_t *in) { return in->mouse && mouse_there(); }

static int read_mouse(input_t *in)
{
    ptr_ev_t e;
    if (!in->mouse || !mouse_read(in->mouse, &e, &in->hit, &in->ptwice)) return 0;
    in->ptype = e.type; in->pbtn = e.btn; in->px = e.x; in->py = e.y; in->pwheel = e.wheel;
    in->last_panel = 0;
    return 1;
}

/* what a mouse event is in input_wait(): K_*, or -1 for nothing */
static int mouse_key(input_t *in, int *raw)
{
    int key = in->hit & SPOT_KEY ? in->hit >> 8 & 0xff : 0, code = in->hit & 0xff;
    if (in->ptype == PTR_UP && in->held_by) { in->held = in->held_by = 0; return -1; }
    if (in->ptype == PTR_WHEEL) {
        if (!key && in->hit) return K_PTR;
        in->steps = -in->pwheel;         /* (further ones: input_wait) */
        return -1;
    }
    if (in->pbtn == PTR_RIGHT) return in->ptype == PTR_DOWN ? K_BACK : -1;
    if (!in->hit || (in->pbtn & PTR_MID)) return -1;
    if (!key) return K_PTR;
    if (in->ptype != PTR_DOWN) return -1;
    if (raw) *raw = code;
    if (key == K_OTHER) {
        in->last_panel = 1;
        if (in->rep_hi && code >= in->rep_lo && code <= in->rep_hi) { in->held = code; in->held_by = 1; in->reps = 0; in->held_ms = now_ms() + REP_FIRST_MS; }
    }
    return key;
}

void input_grab(input_t *in, int on)
{
    for (int i = 0; i < in->n; i++) ioctl(in->fds[i], EVIOCGRAB, on ? 1 : 0);
}

static int map_code(input_t *in, int code, int panel)
{
    for (int a = 1; a < 7; a++) {
        int n = panel ? in->npmap[a] : in->nmap[a];
        for (int i = 0; i < n; i++)
            if ((panel ? in->pmap[a][i] : in->map[a][i]) == code) return a;
    }
    return K_OTHER;
}

int input_panel_action(input_t *in, int code) { return map_code(in, code, 1); }

int input_is_knob(const input_t *in, int code)
{
    return in->last_panel && code >= PANEL_KNOB_FIRST && code <= PANEL_KNOB_LAST;
}

/* A device that was pulled out: poll() says so at once and for ever, so with
 * its descriptor in the list no wait would ever end. */
static void drop_dev(input_t *in, int i)
{
    close(in->fds[i]);
    in->n--;
    for (; i < in->n; i++) { in->fds[i] = in->fds[i + 1]; in->panel[i] = in->panel[i + 1]; }
}

/* raw event: returns 1 and fills type/code/value, 0 on timeout */
int input_raw(input_t *in, int timeout_ms, int *type, int *code, int *value)
{
    struct pollfd pf[17];
    for (;;) {
        if (read_mouse(in)) { *type = IN_PTR; *code = in->hit; *value = in->ptype; return 1; }
        int n = in->n;
        for (int i = 0; i < n; i++) { pf[i].fd = in->fds[i]; pf[i].events = POLLIN; }
        if (in->mouse && in->mouse->fd > 0) { pf[n].fd = in->mouse->fd; pf[n++].events = POLLIN; }
        for (int i = 0; i < in->n; i++) {
            struct input_event ev;
            while (read(in->fds[i], &ev, sizeof ev) == sizeof ev) {
                static dark_t dark;
                int knob = in->panel[i] && ev.code >= PANEL_KNOB_FIRST && ev.code <= PANEL_KNOB_LAST;
                if (dark_event(&dark, ev.type, ev.code, ev.value, in->panel[i], knob, now_ms())) continue;
                if (ev.type != EV_KEY && ev.type != EV_REL) continue;
                *type = ev.type; *code = ev.code; *value = ev.value;
                in->last_panel = in->panel[i];
                return 1;
            }
        }
        if (poll(pf, (nfds_t)n, timeout_ms) <= 0) return 0;
        for (int i = in->n - 1; i >= 0; i--)
            if (pf[i].revents & (POLLERR | POLLHUP | POLLNVAL)) drop_dev(in, i);
        timeout_ms = 0;          /* data is ready: loop once more to read it */
    }
}

static int is_down(const input_t *in, int code)
{
    for (int i = 0; i < in->n; i++) {
        unsigned char keys[KEY_MAX / 8 + 1] = { 0 };
        if (ioctl(in->fds[i], EVIOCGKEY(sizeof keys), keys) >= 0 && (keys[code / 8] >> (code % 8) & 1)) return 1;
    }
    return 0;
}

/* The next action. A panel key in rep_lo .. rep_hi that is held comes again
 * and again. It is counted here and not left to the kernel, whose repeats
 * would queue up while a screen is being drawn and go on after the release. */
int input_wait(input_t *in, int timeout_ms, int *raw)
{
    int t, c, v;
    for (;;) {
        if (in->steps) {                        /* the wheel as the V0 knob, a step at a time */
            int up = in->steps < 0;
            in->steps += up ? 1 : -1;
            return up ? K_UP : K_DOWN;
        }
        int wait = timeout_ms, rep = 0;
        if (in->held) {
            long long d = in->held_ms - now_ms();
            if (d < 0) d = 0;
            if (timeout_ms < 0 || d <= timeout_ms) { wait = (int)d; rep = 1; }
        }
        if (!input_raw(in, wait, &t, &c, &v)) {
            if (!rep) return K_NONE;
            if (!in->held_by && !is_down(in, in->held)) { in->held = 0; continue; }      /* (its release was lost) */
            in->held_ms = now_ms() + REP_MS;
            in->reps++;
            in->last_panel = 1;
            if (raw) *raw = in->held;
            return map_code(in, in->held, 1);
        }
        if (t == IN_PTR) {
            int k = mouse_key(in, raw);
            if (k >= 0) return k;
            continue;
        }
        if (t == EV_KEY && in->last_panel && in->rep_hi && c >= in->rep_lo && c <= in->rep_hi) {
            if (v == 2) continue;
            in->held = v == 1 ? c : 0;
            in->reps = in->held_by = 0;
            in->held_ms = now_ms() + REP_FIRST_MS;
        } else if (t == EV_KEY && v == 1) in->held = 0;
        /* panel encoders report each detent as a lone EV_KEY value 0; a
         * detent written by "dsomod web" also has a value 1 first (the input
         * core drops a release of a key that is not down): count only the 0 */
        int knob = t == EV_KEY && input_is_knob(in, c);
        if (t == EV_KEY && (knob ? v == 0 : (v == 1 || v == 2))) {
            if (raw) *raw = c;
            return map_code(in, c, in->last_panel);
        }
        if (t == EV_REL && v) {             /* rotary encoders */
            if (raw) *raw = 0x1000 | c;
            return v > 0 ? K_DOWN : K_UP;
        }
    }
}

/* Wait until no key is held on any device (the hotkey that opened the menu is
 * usually still down), then drop what is queued: a held key's autorepeat
 * must not act in the menu - on the panel the hotkey (Menu) is also BACK,
 * and BACK in the main menu leaves it (reboot). */
void input_settle(input_t *in, int max_ms)
{
    for (int waited = 0; waited < max_ms; waited += 50) {
        int held = 0;
        for (int i = 0; i < in->n && !held; i++) {
            unsigned char keys[KEY_MAX / 8 + 1];
            memset(keys, 0, sizeof keys);
            if (ioctl(in->fds[i], EVIOCGKEY(sizeof keys), keys) >= 0)
                for (size_t b = 0; b < sizeof keys; b++)
                    if (keys[b]) { held = 1; break; }
        }
        if (!held) break;
        usleep(50000);
    }
    struct input_event ev;
    for (int i = 0; i < in->n; i++)
        while (read(in->fds[i], &ev, sizeof ev) == sizeof ev) {}
    while (read_mouse(in)) {}
}
