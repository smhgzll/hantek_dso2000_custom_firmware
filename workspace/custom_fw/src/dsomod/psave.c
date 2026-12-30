// SPDX-License-Identifier: GPL-2.0-or-later
/* psave.c - nograb.so: saving pictures and CSV files without the wait
 * (phoenix 20250418 only; docs/PHOENIX_HOOKS.md, "Saving").
 *
 * The Save to USB key (refresh_do_in_background, 0x3439c) stops the capture, copies
 * the screen, writes the picture with one fwrite for every pixel, draws the
 * whole wave area again for each of eleven steps of a progress bar, and starts
 * a shell three times for "sync". Here the screen is copied, and that is all
 * the capture has to wait for: a thread of its own turns the copy into the
 * file, waits until the USB stick has it, and then says so. The same for Save
 * in the Save menu (snapshot_and_sync, 0x41b5c). The file is a PNG, some 20 KB
 * in place of 1.1 MB (until now a program of its own, mods/20-bmp2png, looked
 * for BMP files on the stick and turned them into PNG); /etc/dsomod/save.conf,
 * PICTURE=bmp: a BMP, and that program leaves it alone.
 *
 * Save CSV (csv_helper_export_wave, 0x72558) asks for the channel's settings
 * and works out volts in floating point anew for every sample, up to 8 million
 * times. Here each voltage is worked out once for every code that occurs, and
 * the lines are put together in a large buffer. The voltages are the same to
 * the last digit. Two things differ: phoenix never counts the time on, every
 * line has that of the second sample; and its lines, not the header, end with
 * a comma, which spreadsheets and pandas take for one more column. A full or
 * removed stick is told; phoenix says "saved".
 */
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>
#include "savefmt.h"
#include "phook_ui.h"

#define HIDDEN __attribute__((visibility("hidden")))
void phook_report(const char *name, const char *state, const char *detail) HIDDEN;
void phook_report_at(const char *name, const char *state, const char *pre, uint32_t at, const char *post) HIDDEN;
void *phook_real_fn(const char *lib, const char *name) HIDDEN;
int phook_in_phoenix(void) HIDDEN;
void menuext_say(const char *msg) HIDDEN;

#define SAVE_CONF  "/etc/dsomod/save.conf"

#define KEY        0x3439cu             /* void (void): the Save to USB key */
#define SNAP       0x41b5cu             /* int (char *path): the Save button; its callers then show a message of their own */
#define CSV        0x72558u             /* int (const char *path, int codes a division) */
#define THREAD     0x1a998u             /* pthread_create@plt */
#define RES        0xc40e4u             /* R_t *(void): the names of texts, pictures ... */
#define R_NO_STICK 0x978u
#define R_SAVED    0xa1cu
#define R_FAILED   0xa20u
#define R_TEXT     0x20d8u              /* const char *(*)(int id): in the language of the scope */
#define DRAW_TASK  0xea878u             /* the task that draws the wave area */

/* for the CSV file */
#define RUNNING    0x56a7cu             /* int (void) */
#define CHN_ON     0x3f5a4u             /* int (int ch) */
#define PIECE      0x56e08u             /* int (int): samples read at a time */
#define DEPTH      0x56f14u             /* int (int now): samples of the record */
#define D_CREATE   0x4275cu             /* disp_data *(const char *on, int n): + 0x24: int16 samples, 4 bytes into each channel's */
#define D_FREE     0x427d4u
#define READ       0x5a95cu             /* int (disp_data *, unsigned from, int n): out of the FPGA's memory (its first 8 bytes: pscpi.c) */
#define OFFSET     0x3f86cu             /* int (int ch, int now): codes */
#define PROBE_IDX  0x4024cu             /* void (int *index, int ch, int now) */
#define PROBE      0x4026cu             /* void (uint32_t *factor, int ch, int index) */
#define VDIV       0x3fa3cu             /* void (int64_t *uV, int ch, int now) */
#define RATE       0x98dd40u            /* double: samples a second of the record */
#define WINDOW     0x20fe0u             /* void (int show, const char *): "Saving..." */
#define BAR        0x20e88u             /* int (int, int of): its bar, painted at once */
#define PAUSE      0x31d90u             /* void (void): the capture and the wave area wait (ui_acq_pause) ... */
#define RESUME     0x2f5d8u             /* ... and go on */

#define FN(type, at) ((type)(uintptr_t)(at))

/* ----------------------------------------------------------------- pictures */
static int g_on;
static volatile int g_invert;           /* Save, Screen Invert */
static int g_mute;                      /* the next message of phoenix's is about a picture that is not saved yet */
static struct {
    volatile int busy;
    uint32_t *pic;                      /* libanolis's picture: references, width, height, pixels */
    int png, fd, told;
    uint32_t x;
    int64_t t0;
    char path[160];
    char done[64], failed[64];          /* phoenix's words */
} J;

static int64_t ms_now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

static void say(const char *a, const char *b)
{
    char m[256];
    snprintf(m, sizeof m, "%s %s", a, b);
    menuext_say(m);
    phook_ui(UI_MENUS);
}

static const char *name_of(const char *path)
{
    const char *s = strrchr(path, '/');
    return s ? s + 1 : path;
}

static int put_all(int fd, const uint8_t *b, uint32_t n)
{
    while (n) {
        ssize_t w = write(fd, b, n);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) return -1;
        b += w; n -= (uint32_t)w;
    }
    return 0;
}

static void slow(void)                  /* it takes a while: say what is going on, once */
{
    if (J.told || ms_now() - J.t0 < 400) return;
    J.told = 1;
    say("Saving", name_of(J.path));
}

static int to_job(void *arg, const void *p, uint32_t n)
{
    (void)arg;
    slow();
    return put_all(J.fd, p, n);
}

static int to_fd(void *arg, const void *p, uint32_t n) { return put_all(*(int *)arg, p, n); }

static const sf_zlib_t *zlib(void)      /* phoenix's; NULL: not there */
{
    static sf_zlib_t z;
    if (!z.init) {
        z.deflate = (int (*)(sf_z_t *, int))phook_real_fn("libz.so", "deflate");
        z.end = (int (*)(sf_z_t *))phook_real_fn("libz.so", "deflateEnd");
        z.crc = (unsigned long (*)(unsigned long, const uint8_t *, unsigned))phook_real_fn("libz.so", "crc32");
        if (z.deflate && z.end && z.crc) z.init = (int (*)(sf_z_t *, int, int, int, int, int, const char *, int))phook_real_fn("libz.so", "deflateInit2_");
    }
    return z.init ? &z : NULL;
}

static int write_picture(const uint32_t *pic, int png, uint32_t x, sf_sink_t put, void *arg)
{
    int w = (int)pic[1], h = (int)pic[2];
    if (w <= 0 || h <= 0 || w > 4096 || h > 4096) return -1;
    return png ? sf_png(pic + 3, w, h, x, zlib(), put, arg) : sf_bmp(pic + 3, w, h, x, put, arg);
}

static void unref(uint32_t *pic)
{
    void (*f)(void *) = (void (*)(void *))phook_real_fn("libanolis", "anolis_picture_unref");
    if (f) f(pic);
}

static void *saver(void *arg)
{
    (void)arg;
    setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), 5);
    J.fd = open(J.path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    int r = J.fd < 0 ? -1 : write_picture(J.pic, J.png, J.x, to_job, NULL);
    if (!r) { slow(); r = fsync(J.fd); }
    if (J.fd >= 0 && close(J.fd)) r = -1;
    if (r && J.fd >= 0) unlink(J.path);
    sync();
    say(r ? J.failed : J.done, name_of(J.path));
    free(J.pic);
    __sync_synchronize();
    J.busy = 0;
    return NULL;
}

static void text(char *b, size_t n, uint32_t which)
{
    const uint8_t *R = FN(const uint8_t *(*)(void), RES)();
    const char *s = (*(const char *(*const *)(uint32_t))(const void *)(R + R_TEXT))(*(const uint32_t *)(const void *)(R + which));
    snprintf(b, n, "%s", s ? s : "");
}

static int wants_png(void)
{
    char b[256];
    int fd = open(SAVE_CONF, O_RDONLY | O_CLOEXEC);
    ssize_t n = fd < 0 ? 0 : read(fd, b, sizeof b - 1);
    if (fd >= 0) close(fd);
    b[n > 0 ? n : 0] = 0;
    for (char *p = b; (p = strstr(p, "PICTURE=bmp")); p++) if (p == b || p[-1] == '\n') return 0;
    return 1;
}

/* a name out of a SCPI command has no end of its own: phoenix copies its
 * characters into memory it never cleared ("o.csvsv"). It ends with its suffix */
static const char *cut(char *b, size_t n, const char *path, const char *suffix)
{
    snprintf(b, n, "%s", path);
    for (char *p = b; *p; p++) if (!strncasecmp(p, suffix, 4)) { p[4] = 0; return b; }
    return NULL;
}

static uint32_t *screen(void)           /* a copy of what the display shows */
{
    typedef struct { uint32_t a[2]; int (*w)(void *), (*h)(void *), (*snap)(void *, int, int, void *); } disp_t;
    disp_t *d = NULL;
    void *(*display)(void) = (void *(*)(void))phook_real_fn("libanolis", "anolis_default_display");
    uint32_t *(*create)(int, int, uint32_t) = (uint32_t *(*)(int, int, uint32_t))phook_real_fn("libanolis", "anolis_picture_create");
    if (display) d = display();
    if (!d || !d->w || !d->h || !d->snap || !create) return NULL;
    uint32_t *p = create(d->w(d), d->h(d), 0);
    if (p && d->snap(d, 0, 0, p) < 0) { free(p); p = NULL; }
    return p;
}

/* path: .bmp, changed to .png when that is the choice; 0: on its way */
static int start(char *path)
{
    if (J.busy) { say("Still saving", name_of(J.path)); return 0; }
    J.busy = 1;
    J.t0 = ms_now();
    size_t n = strlen(path);
    J.png = n > 4 && !strcmp(path + n - 4, ".bmp") && wants_png() && zlib();
    if (J.png) memcpy(path + n - 4, ".png", 4);
    snprintf(J.path, sizeof J.path, "%s", path);
    J.x = g_invert ? 0xffffff : 0;
    J.told = 0;
    text(J.done, sizeof J.done, R_SAVED);
    text(J.failed, sizeof J.failed, R_FAILED);
    unsigned long tid;
    J.pic = screen();
    if (J.pic && !FN(int (*)(unsigned long *, void *, void *(*)(void *), void *), THREAD)(&tid, NULL, saver, NULL)) {
        void (*detach)(unsigned long) = (void (*)(unsigned long))phook_real_fn("libpthread", "pthread_detach");
        if (detach) detach(tid);
        return 0;
    }
    if (J.pic) unref(J.pic);
    J.busy = 0;
    return -1;
}

static void key(void) __attribute__((used, noinline));
static void key(void)
{
    int (*stick)(void) = (int (*)(void))phook_real_fn("libanolis", "anolis_is_udisk_mounted");
    char m[64], path[160];
    if (!stick || !stick()) { text(m, sizeof m, R_NO_STICK); menuext_say(m); phook_ui(UI_MENUS); return; }
    void *(*rtc)(void) = (void *(*)(void))phook_real_fn("libanolis", "get_anolis_rtc_time");
    void (*rget)(void *, int *) = (void (*)(void *, int *))phook_real_fn("libanolis", "anolis_rtc_time_get");
    void (*pause)(void *, int) = (void (*)(void *, int))phook_real_fn("libanolis", "anolis_async_task_pause");
    int t[16] = { 0 };                  /* seconds, minutes, hours, day, month ... */
    if (rtc && rget) rget(rtc(), t);
    snprintf(path, sizeof path, "/mnt/udisk/dso_%02d_%02d_%02d_%02d_%02d.bmp", t[4], t[3], t[2], t[1], t[0]);
    void *task = *(void *const volatile *)(uintptr_t)DRAW_TASK;
    if (pause && task) pause(task, 1);  /* no half drawn frame in it; the capture itself goes on */
    int r = start(path);
    if (pause && task) pause(task, 0);
    if (r) { text(m, sizeof m, R_FAILED); menuext_say(m); phook_ui(UI_MENUS); }
}

static int snap(char *path) __attribute__((used, noinline));
static int snap(char *path)
{
    int r = start(path);
    g_mute = !r;
    return r;
}

/* phoenix calls these three in libanolis by name */
void anolis_make_toast(const char *msg);
void anolis_make_toast(const char *msg)
{
    static void (*real)(const char *);
    if (!real) real = (void (*)(const char *))phook_real_fn("libanolis", "anolis_make_toast");
    if (g_mute) { g_mute = 0; return; }
    if (real) real(msg);
}

void anolis_picture_set_pixels_invert_enable(int on);
void anolis_picture_set_pixels_invert_enable(int on)
{
    static void (*real)(int);
    if (!real) real = (void (*)(int))phook_real_fn("libanolis", "anolis_picture_set_pixels_invert_enable");
    g_invert = on != 0;
    if (real) real(on);
}

/* SCPI, and the picture a program on the PC asks for: written before it
 * returns, as ever, and a PNG when the name says so */
int anolis_picture_save_as_bmp(uint32_t *pic, const char *path);
int anolis_picture_save_as_bmp(uint32_t *pic, const char *path)
{
    static int (*real)(uint32_t *, const char *);
    if (!real) real = (int (*)(uint32_t *, const char *))phook_real_fn("libanolis", "anolis_picture_save_as_bmp");
    if (!g_on || !pic || !path) return real ? real(pic, path) : -1;
    char name[300];
    int png = cut(name, sizeof name, path, ".png") != NULL && zlib();
    if (png || cut(name, sizeof name, path, ".bmp")) path = name;
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return -1;
    int r = write_picture(pic, png, g_invert ? 0xffffff : 0, to_fd, &fd);
    if (!r) r = fsync(fd);
    if (close(fd)) r = -1;
    return r;
}

/* --------------------------------------------------------------------- CSV
 * Out of the menu this runs in the thread of the windows, with the capture
 * stopped by the caller. SCPI calls it from a thread of its own and stops
 * nothing: there no window is shown (phoenix does, and draws the wave area for
 * every step while its own thread draws there as well; the two meet in
 * libanolis sooner or later, and phoenix is gone), and the capture waits. */
static int g_window;

static void step(int k) { if (g_window) FN(int (*)(int, int), BAR)(k, 10); }

static int csv(const char *path, int div) __attribute__((used, noinline));
static int csv(const char *path, int div)
{
    enum { CH = 4, BUF = 65536 };
    char name[300];
    if (cut(name, sizeof name, path, ".csv")) path = name;
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0) return -1;
    int menu = syscall(SYS_gettid) == syscall(SYS_getpid);
    if (menu) FN(void (*)(int, const char *), WINDOW)(1, "Saving...");
    else FN(void (*)(void), PAUSE)();
    g_window = menu;
    step(2);

    char on[12] = { 0 };
    int now = FN(int (*)(void), RUNNING)() & 0xff, nch = 0, r = -1;
    for (int c = 0; c < CH; c++) on[c] = (char)FN(int (*)(int), CHN_ON)(c);
    int piece = FN(int (*)(int), PIECE)(0), all = FN(int (*)(int), DEPTH)(now) / piece;
    uint8_t *d = FN(uint8_t *(*)(const char *, int), D_CREATE)(on, piece);
    char *b = malloc(BUF);
    sf_volts_t *v[CH] = { 0 };
    const int16_t *raw[CH];
    if (!d || !b) goto end;
    int n = snprintf(b, BUF, "Time [s],");
    for (int c = 0; c < CH; c++) {
        if (!on[c]) continue;
        if (!(v[nch] = calloc(1, sizeof *v[0]))) goto end;
        int idx = 0; uint32_t probe = 1; int64_t uv = 0;
        FN(void (*)(int *, int, int), PROBE_IDX)(&idx, c, now);
        FN(void (*)(uint32_t *, int, int), PROBE)(&probe, c, idx);
        FN(void (*)(int64_t *, int, int), VDIV)(&uv, c, now);
        v[nch]->off = FN(int (*)(int, int), OFFSET)(c, now);
        v[nch]->div = div;
        v[nch]->scale = uv * probe;
        raw[nch++] = *(const int16_t *const *)(const void *)(*(const uint8_t *const *)(const void *)(d + 0x24 + 4 * c) + 4);
        n += snprintf(b + n, (size_t)(BUF - n), "CH%d [V],", c + 1);
    }
    b[n - 1] = '\n';
    sf_time_t t;
    sf_time_start(&t, *(const volatile double *)(uintptr_t)RATE);
    step(5);
    for (int i = 0, shown = 5; i < all; i++) {
        if (FN(int (*)(void *, unsigned, int), READ)(d, 32u + (unsigned)i * (unsigned)piece, piece) != piece) goto end;
        for (int k = 0; k < piece; k++) {
            n += sf_line(b + n, &t, v, raw, nch, k);
            if (n > BUF - 256) { if (put_all(fd, (const uint8_t *)b, (uint32_t)n)) goto end; n = 0; }
        }
        if (5 + 3 * (i + 1) / all > shown) step(shown = 5 + 3 * (i + 1) / all);
    }
    r = put_all(fd, (const uint8_t *)b, (uint32_t)n) || fsync(fd) ? -1 : 0;
end:
    if (close(fd)) r = -1;
    sync();
    if (r) unlink(path);
    if (d) FN(void (*)(void *), D_FREE)(d);
    for (int c = 0; c < CH; c++) free(v[c]);
    free(b);
    if (!r) step(10);
    g_window = 0;
    if (menu) FN(void (*)(int, const char *), WINDOW)(0, "Saving...");
    else FN(void (*)(void), RESUME)();
    return r;
}

/* ------------------------------------------------------------------- start */
static uint32_t fnv1a(uint32_t at, uint32_t n)
{
    const volatile uint8_t *p = (const volatile uint8_t *)(uintptr_t)at;
    uint32_t h = 0x811c9dc5u;
    for (uint32_t i = 0; i < n; i++) h = (h ^ p[i]) * 0x01000193u;
    return h;
}

static int jump(uint32_t at, void *to)
{
    uintptr_t pg = at & ~0xfffu, len = (at + 8 - pg + 0xfff) & ~0xfffu;
    if (syscall(SYS_mprotect, pg, len, PROT_READ | PROT_WRITE | PROT_EXEC)) return -1;
    volatile uint32_t *f = (volatile uint32_t *)(uintptr_t)at;
    f[1] = (uint32_t)(uintptr_t)to;
    f[0] = 0xe51ff004;                          /* ldr pc, [pc, #-4] */
    syscall(SYS_mprotect, pg, len, PROT_READ | PROT_EXEC);
    syscall(0x0f0002, pg, pg + len, 0);         /* __ARM_NR_cacheflush */
    return 0;
}

HIDDEN void psave_start(void);
void psave_start(void)                          /* from phook.c's background hook, once */
{
    static int started;
    if (started) return;
    started = 1;
    static const struct { uint32_t at, n, fnv; } F[] = {
        { KEY, 736, 0x92e94196 }, { SNAP, 48, 0xb84cb7d2 }, { CSV, 1156, 0x6a9611ab }, { READ + 8, 548, 0x68e6ed40 },
        { D_CREATE, 120, 0x3b46823a }, { D_FREE, 88, 0x41b8f4ec }, { VDIV, 236, 0x7468f46b }, { WINDOW, 208, 0xde4163e8 },
        { BAR, 164, 0xc7f9aeda }, { PAUSE + 8, 52, 0x5f5911c2 }, { RESUME, 28, 0x079d7ae5 }, { RES, 544, 0xa552a56a },
        { CHN_ON, 12, 0x04160efe }, { PIECE, 16, 0xa27eceef }, { DEPTH, 44, 0x0e9d9125 }, { OFFSET, 24, 0x4163f3fb },
        { PROBE_IDX, 28, 0xd16ee702 }, { PROBE, 20, 0x137b1ff8 }, { 0x57cc0u, 16, 0xaed52845 },
    };
    for (unsigned i = 0; i < sizeof F / sizeof F[0]; i++)
        if (fnv1a(F[i].at, F[i].n) != F[i].fnv) { phook_report_at("save", "stock", "other code at ", F[i].at, ""); return; }
    g_on = 1;
    if (jump(KEY, (void *)key) || jump(SNAP, (void *)snap) || jump(CSV, (void *)csv)) {
        phook_report("save", "partly", "no write access to the code pages");
        return;
    }
    phook_report("save", "on", "pictures are written while the capture goes on, CSV files with whole numbers");
}
