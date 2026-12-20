/* term_ui.c - dsomod term: a root shell on the scope's own screen, typed on a
 * USB keyboard. docs/TERMINAL.md
 *
 * Opened from the dsomod menu (Terminal) or with Ctrl+Alt+T on the
 * keyboard while the scope runs (usbkeys.c asks "dsomod watch" for it).
 * phoenix is stopped meanwhile, as with every own screen. The terminal is
 * vt.c, the shell pty.c, the layouts kbmap.c; here are the drawing, the
 * keyboards and the lines that scrolled away.
 *
 * usbkeys.c holds every USB keyboard for the front panel's keys. The file
 * USBKEYS_RAW with this process's number asks it to let them go; then this
 * screen takes them (EVIOCGRAB), so that neither phoenix's panel nor the
 * kernel's own console sees what is typed.
 */
#include "dsomod.h"
#include "ui.h"
#include "mouse.h"
#include "term.h"
#include "vt.h"
#include "kbmap.h"
#include "dtermfont.h"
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

#define TERM_CONF  CONF_DIR "/terminal.conf"      /* KEYBOARD=us, tr, ... */
#define BAR_H      30
#define HISTORY    500                            /* lines */
#define FRAME_MS   50                             /* while output keeps coming */

typedef struct {
    fb_t *fb;
    vt_t vt;
    kbmap_t kb;
    input_t in;
    conf_t cf;
    int x0, y0, pty;
    int back;                                     /* lines the view is scrolled back */
    int cx, cy;                                   /* where the cursor was drawn */
    int keyboards, bar_dirty;
    uint32_t bg, fg, hi, pal[16], palbg[16];
} term_t;

static volatile sig_atomic_t g_sig;
static void on_sig(int s) { g_sig = s; }

static long long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* ---------------------------------------------------------------- drawing */
static void colours(term_t *t)
{
    static const uint32_t P[16] = {
        0x1c222b, 0xe5534b, 0x57ab5a, 0xd9a62e, 0x539bf5, 0xb083f0, 0x39c5cf, 0xc0c8d2,
        0x768390, 0xff938a, 0x8ddb8c, 0xf2cc60, 0x96d0ff, 0xdcbdfb, 0x76e3ea, 0xffffff };
    t->bg = C_BG;
    t->fg = C_TEXT;
    t->hi = ui_mix(C_TEXT, ui_luma(C_BG) < 128 ? 0xffffff : 0x000000, 128);
    for (int i = 0; i < 16; i++) { t->palbg[i] = P[i]; t->pal[i] = ui_readable(P[i], t->bg); }
}

static const dtglyph_t *glyph(unsigned cp)
{
    if (cp > 0x20 && cp < 0x7f) return &DT_G[cp - 0x20];
    if (cp <= 0x20 || cp == 0xa0) return NULL;
    int lo = 0x7f - 0x20, hi = DT_N - 1;
    while (lo <= hi) {
        int m = (lo + hi) / 2;
        if (DT_G[m].cp == cp) return &DT_G[m];
        if (DT_G[m].cp < cp) lo = m + 1; else hi = m - 1;
    }
    return &DT_G[DT_N - 1];                       /* U+FFFD, the last one */
}

static void cell(term_t *t, int col, int row, const vtcell_t *c, int cursor)
{
    fb_t *f = t->fb;
    int px = t->x0 + col * DT_W, py = t->y0 + row * DT_H, at = c->at;
    uint32_t fg, bg;
    if (at & VA_BG) bg = c->bg < 16 ? t->palbg[c->bg] : vt_rgb(c->bg);
    else bg = t->bg;
    if (at & VA_FG) {
        int i = c->fg < 8 && (at & VA_BOLD) ? c->fg + 8 : c->fg;
        fg = i >= 16 ? vt_rgb(i) : at & VA_BG ? t->palbg[i] : t->pal[i];
    } else fg = at & VA_BOLD ? t->hi : t->fg;
    if (at & VA_REV) { uint32_t x = fg; fg = bg; bg = x; }
    if (at & VA_DIM) fg = ui_mix(fg, bg, 110);
    if (at & VA_HIDE) fg = bg;
    if (cursor == 1) { fg = t->bg; bg = C_TITLE; }
    fb_fill(f, px, py, DT_W, DT_H, bg);
    const dtglyph_t *g = glyph(c->ch);
    if (g && fg != bg) {
        const uint8_t *b = DT_B + g->off;
        int stride = (g->w + 1) / 2;
        for (int r = 0; r < g->h; r++, b += stride)
            for (int k = 0; k < g->w; k++) {
                unsigned a = k & 1 ? b[k >> 1] & 15u : b[k >> 1] >> 4;
                if (a) fb_blend(f, px + g->x + k, py + g->y + r, fg, a == 15 ? 256 : a * 17);
            }
    }
    if (at & VA_UL) fb_fill(f, px, py + DT_H - 2, DT_W, 1, fg);
    if (at & VA_STRIKE) fb_fill(f, px, py + DT_H / 2, DT_W, 1, fg);
    if (cursor == 2) {                            /* nobody can type: only its outline */
        fb_fill(f, px, py, DT_W, 1, C_TITLE); fb_fill(f, px, py + DT_H - 1, DT_W, 1, C_TITLE);
        fb_fill(f, px, py, 1, DT_H, C_TITLE); fb_fill(f, px + DT_W - 1, py, 1, DT_H, C_TITLE);
    }
}

static void bar(term_t *t)
{
    fb_t *f = t->fb;
    char s[160];
    fb_fill(f, 0, 0, f->w, BAR_H, C_PANEL);
    int x = 12 + fb_atext(f, DFACE_UI18, 12, 21, "Terminal", C_TITLE) + 24;
    uint32_t c = C_DIM;
    if (t->back) {
        snprintf(s, sizeof s, "%d of %d lines back   Shift+Page Down, V0 knob or any key: down again", t->back, t->vt.hlen);
        c = C_CYAN;
    } else if (!t->keyboards) {
        snprintf(s, sizeof s, "No USB keyboard: plug one into the front USB port.   Menu key: back to the scope");
        c = C_WARN;
    } else
        snprintf(s, sizeof s, "Keyboard: %s (Ctrl+Alt+K: next)   Shift+Page Up: scroll   exit or Menu key: back",
                 kb_layout_name(t->kb.layout));
    fb_atext(f, DFACE_UI15, x, 20, s, c);
    input_spots(&t->in);
    if (input_mouse_there(&t->in)) {              /* the same as the Menu key */
        int m = f->w - 18, k = BAR_H / 2;
        fb_fill(f, m - 18, 0, 36, BAR_H, C_PANEL);
        int a[4] = { (m - 5) * 16, (k - 5) * 16, (m + 5) * 16, (k + 5) * 16 }, b[4] = { (m - 5) * 16, (k + 5) * 16, (m + 5) * 16, (k - 5) * 16 };
        fb_poly(f, a, 2, 32, C_TEXT, 256);
        fb_poly(f, b, 2, 32, C_TEXT, 256);
        input_spot(&t->in, m - 18, 0, 36, BAR_H, 1);
    }
    fb_flush_rows(f, 0, BAR_H);
    t->bar_dirty = 0;
}

static void draw(term_t *t)
{
    vt_t *v = &t->vt;
    if (t->bar_dirty) bar(t);
    int show = v->show && !t->back;
    int cx = show ? v->x : -1, cy = show ? v->y : -1;
    if (t->cy >= 0 && t->cy < v->h && (t->cy != cy || t->cx != cx)) v->dirty[t->cy] = 1;
    if (cy >= 0) v->dirty[cy] = 1;
    int first = -1, last = -1;
    for (int y = 0; y < v->h; y++) {
        if (!v->dirty[y]) continue;
        const vtcell_t *row = vt_row(v, y - t->back);
        static const vtcell_t none;
        for (int x = 0; x < v->w; x++)
            cell(t, x, y, row ? row + x : &none, y == cy && x == cx ? (t->keyboards ? 1 : 2) : 0);
        v->dirty[y] = 0;
        if (first < 0) first = y;
        last = y;
    }
    t->cx = cx; t->cy = cy;
    if (first >= 0) fb_flush_rows(t->fb, t->y0 + first * DT_H, (last - first + 1) * DT_H);
}

static void scroll_view(term_t *t, int n)         /* > 0: back in time */
{
    int b = t->back + n;
    if (b > t->vt.hlen) b = t->vt.hlen;
    if (b < 0 || t->vt.alt) b = 0;
    if (b == t->back) return;
    t->back = b;
    t->bar_dirty = 1;
    vt_dirty_all(&t->vt);
}

/* -------------------------------------------------------------- keyboards */
static int is_keyboard(int fd)                    /* letters and Enter; not the front panel */
{
    unsigned char k[KEY_MAX / 8 + 1];
    char name[64] = "";
    memset(k, 0, sizeof k);
    ioctl(fd, EVIOCGNAME(sizeof name - 1), name);
    if (!strcmp(name, PANEL_NAME) || ioctl(fd, EVIOCGBIT(EV_KEY, sizeof k), k) < 0) return 0;
    return (k[KEY_A / 8] >> KEY_A % 8 & 1) && (k[KEY_ENTER / 8] >> KEY_ENTER % 8 & 1);
}

int term_keyboard(void)
{
    DIR *d = opendir("/dev/input");
    struct dirent *e;
    int found = 0;
    while (d && !found && (e = readdir(d))) {
        if (strncmp(e->d_name, "event", 5)) continue;
        char p[300];
        snprintf(p, sizeof p, "/dev/input/%s", e->d_name);
        int fd = open(p, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        found = is_keyboard(fd);
        close(fd);
    }
    if (d) closedir(d);
    return found;
}

/* usbkeys.c lets the keyboards go while this file names a live process */
static void raw_ask(int on)
{
    if (!on) { unlink(USBKEYS_RAW); return; }
    char b[16];
    int n = snprintf(b, sizeof b, "%d\n", (int)getpid());
    mkdir(USBKEYS_DIR, 0755);
    int fd = open(USBKEYS_RAW ".new", O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return;
    int ok = write(fd, b, (size_t)n) == n;
    close(fd);
    if (ok) rename(USBKEYS_RAW ".new", USBKEYS_RAW);
}

static void leds(term_t *t)                       /* Caps Lock and Num Lock lamps */
{
    struct input_event ev[3];
    memset(ev, 0, sizeof ev);
    ev[0].type = ev[1].type = EV_LED;
    ev[0].code = LED_CAPSL; ev[0].value = t->kb.caps;
    ev[1].code = LED_NUML;  ev[1].value = t->kb.num;
    ev[2].type = EV_SYN; ev[2].code = SYN_REPORT;
    for (int i = 0; i < t->in.n; i++) {
        if (t->in.panel[i] || !is_keyboard(t->in.fds[i])) continue;
        char p[40];
        snprintf(p, sizeof p, "/proc/self/fd/%d", t->in.fds[i]);   /* the same device, to write */
        int fd = open(p, O_WRONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        if (write(fd, ev, sizeof ev) < 0) {}
        close(fd);
    }
}

static void inputs(term_t *t)                     /* open what is there now */
{
    if (t->in.n) input_close(&t->in);
    input_open(&t->in, &t->cf);
    input_mouse(&t->in);
    if (t->in.mouse)                              /* (usbkeys keeps a mouse for the pointer) */
        for (int i = 0; i < t->in.n; i++) {
            if (t->in.panel[i] || is_keyboard(t->in.fds[i])) continue;
            close(t->in.fds[i]);
            t->in.n--;
            t->in.fds[i] = t->in.fds[t->in.n]; t->in.panel[i] = t->in.panel[t->in.n];
            i--;
        }
    t->bar_dirty = 1;
    int k = 0;
    for (int i = 0; i < t->in.n; i++) k += is_keyboard(t->in.fds[i]);
    if (k != t->keyboards) { t->keyboards = k; t->bar_dirty = 1; if (t->vt.h) t->vt.dirty[t->vt.y] = 1; }
    t->kb.mod = 0;
    memset(t->kb.down, 0, sizeof t->kb.down);
}

static int grab_all(term_t *t)                    /* 1: all of them are ours */
{
    int ok = 1;
    for (int i = 0; i < t->in.n; i++)
        if (ioctl(t->in.fds[i], EVIOCGRAB, 1) < 0 && errno == EBUSY) ok = 0;
    return ok;
}

static int layout_start(void)                     /* terminal.conf, else the WiFi country's */
{
    static const struct { const char *cc, *id; } CC[] = {
        { "TR", "tr" }, { "DE", "de" }, { "AT", "de" }, { "FR", "fr" }, { "GB", "uk" } };
    conf_t c = {0}, n = {0};
    if (!conf_load(&c, TERM_CONF)) {
        int l = kb_layout_find(conf_get(&c, "KEYBOARD", ""));
        if (l >= 0) return l;
    }
    if (!conf_load(&n, CONF_DIR "/network.conf"))
        for (size_t i = 0; i < sizeof CC / sizeof *CC; i++)
            if (!strcmp(conf_get(&n, "COUNTRY", ""), CC[i].cc)) return kb_layout_find(CC[i].id);
    return 0;
}

static void layout_next(term_t *t)
{
    conf_t c = {0};
    t->kb.layout = (t->kb.layout + 1) % kb_layouts;
    conf_load(&c, TERM_CONF);
    conf_set(&c, "KEYBOARD", kb_layout_id(t->kb.layout));
    conf_save(&c, TERM_CONF, "# dsomod term: the keyboard's layout (Ctrl+Alt+K in the Terminal): us, tr, de, fr, uk\n");
    t->bar_dirty = 1;
}

/* what is typed; a program that does not read loses it after the pty's 4 KB */
static void type(term_t *t, const char *s, int n)
{
    if (n > 0 && write(t->pty, s, (size_t)n) < 0) {}
}

/* 1: leave */
static int event(term_t *t, int type_, int code, int value)
{
    if (type_ == IN_PTR) {
        if (value == PTR_WHEEL) scroll_view(t, 3 * t->in.pwheel);
        return value == PTR_DOWN && code == 1 && t->in.pbtn == PTR_LEFT;
    }
    if (t->in.last_panel) {
        int knob = input_is_knob(&t->in, code), a = input_panel_action(&t->in, code);
        if (type_ != EV_KEY) return 0;
        if (a == K_BACK) return value == 1;
        if (knob && value == 0 && a == K_UP) scroll_view(t, 3);
        if (knob && value == 0 && a == K_DOWN) scroll_view(t, -3);
        return 0;
    }
    if (type_ == EV_REL) {
        if (code == REL_WHEEL) scroll_view(t, 3 * value);
        return 0;
    }
    char out[KB_OUT];
    int act, caps = t->kb.caps, num = t->kb.num;
    int n = kb_key(&t->kb, code, value, t->vt.appkeys, out, &act);
    if (caps != t->kb.caps || num != t->kb.num) leds(t);
    switch (act) {
    case KB_BACK: scroll_view(t, t->vt.h - 1); break;
    case KB_FORWARD: scroll_view(t, 1 - t->vt.h); break;
    case KB_LAYOUT: layout_next(t); break;
    case KB_CLOSE: return 1;
    }
    if (n) { scroll_view(t, -t->back); type(t, out, n); }
    return 0;
}

/* ------------------------------------------------------------- the screen */
void term_screen(ui_t *u)
{
    static term_t T;
    term_t *t = &T;
    memset(t, 0, sizeof *t);
    t->fb = &u->fb;
    t->cf = u->cf;
    t->pty = -1; t->cy = -1;
    g_sig = 0;
    struct sigaction sa, old[3];
    static const int SIGS[3] = { SIGINT, SIGTERM, SIGHUP };
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_sig;
    for (int i = 0; i < 3; i++) sigaction(SIGS[i], &sa, &old[i]);

    int w = (u->fb.w - 4) / DT_W, h = (u->fb.h - BAR_H) / DT_H;
    char err[160] = "";
    pid_t pid = 0;
    if (vt_init(&t->vt, w, h, HISTORY)) snprintf(err, sizeof err, "not enough memory");
    else t->pty = pty_spawn(t->vt.w, t->vt.h, "screen", &pid, err, sizeof err);
    t->x0 = (u->fb.w - t->vt.w * DT_W) / 2;
    t->y0 = BAR_H + (u->fb.h - BAR_H - t->vt.h * DT_H) / 2;
    colours(t);
    kb_init(&t->kb, layout_start());
    fb_fill(t->fb, 0, 0, u->fb.w, u->fb.h, t->bg);
    fb_flush(t->fb);
    t->bar_dirty = 1;
    if (t->vt.h) vt_dirty_all(&t->vt);
    klog("terminal opened%s%s", err[0] ? ": " : "", err);

    raw_ask(1);
    t->keyboards = -1;
    inputs(t);
    int grabbed = grab_all(t);
    if (grabbed) leds(t);
    int ino = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (ino >= 0) inotify_add_watch(ino, "/dev/input", IN_CREATE | IN_DELETE);
    if (t->pty >= 0) fcntl(t->pty, F_SETFL, O_NONBLOCK);
    if (err[0] && t->vt.h) {
        char m[256];
        int n = snprintf(m, sizeof m, "No shell: %s\r\n\r\nMenu key or Ctrl+Alt+T: back.\r\n", err);
        vt_write(&t->vt, m, (size_t)n);
    }

    long long drawn = 0, rescan = 0;
    int leave = !t->vt.h, pending = 1;
    while (!leave && !g_sig) {
        struct pollfd pf[19];
        int n = 0;
        pf[n].fd = t->pty; pf[n].events = POLLIN; pf[n++].revents = 0;
        pf[n].fd = ino; pf[n].events = POLLIN; pf[n++].revents = 0;
        for (int i = 0; i < t->in.n; i++) { pf[n].fd = t->in.fds[i]; pf[n].events = POLLIN; pf[n++].revents = 0; }
        if (t->in.mouse && t->in.mouse->fd > 0) { pf[n].fd = t->in.mouse->fd; pf[n].events = POLLIN; pf[n++].revents = 0; }
        long long now = now_ms();
        int wait = !grabbed ? 50 : rescan ? (int)(rescan > now ? rescan - now : 0) : 1000;
        if (pending) wait = 0;                    /* something to draw: only look whether more comes */
        int r = poll(pf, (nfds_t)n, wait);
        if (r < 0 && errno != EINTR) break;
        if (r < 0) continue;
        int more = 0;
        if (pf[0].revents) {
            static char b[8192];
            uint32_t was = t->vt.htotal;
            for (int k = 0; k < 4; k++) {
                ssize_t g = read(t->pty, b, sizeof b);
                if (g > 0) { vt_write(&t->vt, b, (size_t)g); pending = more = 1; continue; }
                if (g == 0 || (errno != EAGAIN && errno != EINTR)) leave = 1;   /* the shell ended */
                break;
            }
            if (t->vt.nrep) { type(t, t->vt.rep, t->vt.nrep); t->vt.nrep = 0; }
            if (t->back) {                        /* the view stays on its lines */
                int b2 = t->back + (int)(t->vt.htotal - was);
                t->back = b2 > t->vt.hlen ? t->vt.hlen : b2;
                t->bar_dirty = 1;
                if (t->vt.alt) t->back = 0;
                vt_dirty_all(&t->vt);
            }
        }
        if (pf[1].revents) {                      /* a keyboard came or went */
            char b[1024];
            while (read(ino, b, sizeof b) > 0) {}
            rescan = now_ms() + 300;              /* let mdev set the node up */
        }
        int ty, c, v;
        while (!leave && t->in.n && input_raw(&t->in, 0, &ty, &c, &v)) {
            pending = 1;
            if (event(t, ty, c, v)) leave = 1;
        }
        now = now_ms();
        if (rescan && now >= rescan) { rescan = 0; inputs(t); grabbed = 0; pending = 1; }
        if (!grabbed && (grabbed = grab_all(t))) leds(t);
        if (pending && (!more || now - drawn >= FRAME_MS)) {
            draw(t);
            drawn = now_ms();
            pending = 0;
        }
    }
    input_close(&t->in);                          /* first: usbkeys takes them when the file goes */
    raw_ask(0);
    if (ino >= 0) close(ino);
    if (pid > 0) pty_end(t->pty, pid);
    vt_free(&t->vt);
    for (int i = 0; i < 3; i++) sigaction(SIGS[i], &old[i], NULL);
    klog("terminal closed");
    if (g_sig) raise(g_sig);                      /* whoever opened this screen has to know */
}

int cmd_term(int argc, char **argv)
{
    int no_stop = argc > 1 && !strcmp(argv[1], "--no-stop");
    if (argc > 1 && !no_stop) {
        fprintf(stderr, "usage: dsomod term [--no-stop]   a shell on the scope's screen, with a USB keyboard\n");
        return 2;
    }
    static ui_t u;
    conf_load(&u.cf, MAIN_CONF);
    signal(SIGINT, on_sig);
    signal(SIGTERM, on_sig);
    if (!no_stop) phoenix_stop();
    if (fb_open(&u.fb, getenv("DSOMOD_FB") ? getenv("DSOMOD_FB") : "/dev/fb0")) {
        perror("fb0");
        if (!no_stop) phoenix_start();
        return 1;
    }
    term_screen(&u);
    splash_draw(&u.fb, no_stop ? "" : "Starting the oscilloscope\xe2\x80\xa6");
    fb_flush(&u.fb);
    fb_close(&u.fb);
    if (!no_stop) phoenix_start();
    return 0;
}
