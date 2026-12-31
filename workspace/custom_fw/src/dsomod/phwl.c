/* phwl.c - nograb.so: the traces in a layer of the display engine
 * (docs/DISPLAY_LAYERS.md).
 *
 * The F1C200s's display engine puts up to four pictures on top of each other
 * while it sends them to the LCD; phoenix uses one. Until 0.21 dsomod drew
 * the traces into phoenix's frame: for each frame the background came back
 * where the last traces had been, the new ones were mixed with it pixel by
 * pixel, and what had changed was copied to the LCD. Here the traces have a
 * picture of their own:
 *
 *   - a byte for each pixel, an entry of the engine's palette, which holds
 *     the colour and how transparent it is. The engine does the mixing, and
 *     nothing has to be read for it;
 *   - the grid, the cursors and the texts stay on the LCD as they are, and
 *     only what changes there is copied;
 *   - three or four such pictures take turns. One is shown by writing its
 *     address: no waiting, no copying, never half a trace on the screen;
 *   - phoenix's menus and windows lie on the LCD, under this layer. So a
 *     second and a third layer above it show those places of the LCD once
 *     more;
 *   - boxes and texts that phoenix or dsomod draws over the traces get a hole
 *     in the picture.
 *
 * The memory and the layers come from the kernel's own driver
 * (/dev/dri/card0): when phoenix ends, however it ends, the kernel takes the
 * layers away. It has no palette format, so the engine's registers are
 * written for that, after a comparison of what the kernel has put there. For
 * the kernel the trace's layer is a transparent one (its alpha is 0): should
 * it set the layers anew (the display switched off and on), nothing is seen
 * of them until the next frame writes its registers.
 *
 * Wherever something is not as expected, or is not known here (Zoom, XY, an
 * afterglow in rainbow colours, a picture over the whole wave area), the traces are drawn
 * into the frame as before, frame by frame. /tmp/dsomod-layer-off switches
 * the layers off for a comparison (looked for every 5 s).
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include "phwl.h"

/* ------------------------------------------------------------ the palette */
/* n channels share the entries 1..255 evenly, at most 84 each: two thirds of
 * them for the colour getting less transparent, the rest for the core */
/* n tiles side by side, rows rows of them: nothing */
static void wipe_run(uint8_t *d, int pitch, int n, int rows)
{
#ifdef __arm__
    __asm__ volatile(
        "mov r4, #0\n mov r5, #0\n mov r6, #0\n mov r7, #0\n"
        "1: mov ip, %3\n"
        "2: stmia %0!, {r4-r7}\n subs ip, ip, #1\n bne 2b\n"
        "add %0, %0, %2\n subs %1, %1, #1\n bne 1b\n"
        : "+r"(d), "+r"(rows) : "r"(pitch - 16 * n), "r"(n) : "r4", "r5", "r6", "r7", "ip", "cc", "memory");
#else
    for (; rows > 0; rows--, d += pitch) memset(d, 0, (size_t)n * 16);
#endif
}

/* the tiles that hold something, a run of them at a time */
void hwl_wipe(hwl_pic_t *p, int h)
{
    for (int r = 0; r < (h + 7) >> 3; r++) {
        const int rows = h - r * 8 < 8 ? h - r * 8 : 8;
        if (!p->mask[r]) continue;
        for (int half = 0; half < 2; half++) {
            uint32_t m = (uint32_t)(p->mask[r] >> 32 * half);
            uint8_t *d = p->px + r * 8 * p->pitch + half * 32 * 16;
            while (m) {
                const int a = __builtin_clz(m & -m) ^ 31;
                const uint32_t q = ~(m >> a);           /* (0: all 32) */
                const int n = q ? __builtin_clz(q & -q) ^ 31 : 32;
                wipe_run(d + a * 16, p->pitch, n, rows);
                m &= n >= 32 ? 0 : ~(((1u << n) - 1) << a);
            }
        }
        p->mask[r] = 0;
    }
}

void hwl_palette(uint32_t pal[256], uint8_t from[256], hwl_lut_t *lut, int n, const uint16_t *col, const uint16_t *core)
{
    memset(pal, 0, 256 * sizeof *pal);
    memset(from, 0, 256);
    int each = n > 0 ? 255 / n : 0;
    if (each > 84) each = 84;
    for (int c = 0; c < n; c++) {
        int base = 1 + c * each, nk = core[c] != col[c] ? each / 3 : 0, na = each - nk;
        uint32_t p[2][3];
        for (int k = 0; k < 2; k++) {
            uint16_t v = k ? core[c] : col[c];
            uint32_t r = v >> 11, g = v >> 5 & 63, b = v & 31;
            p[k][0] = r << 3 | r >> 2; p[k][1] = g << 2 | g >> 4; p[k][2] = b << 3 | b >> 2;
        }
        for (int i = 0; i < na; i++) {
            pal[base + i] = (uint32_t)((i + 1) * 255 / na) << 24 | p[0][0] << 16 | p[0][1] << 8 | p[0][2];
            from[base + i] = (uint8_t)((i + 1) * 128 / na);
        }
        for (int i = 0; i < nk; i++) {
            uint32_t q = 0xff;
            for (int k = 0; k < 3; k++) q = q << 8 | (p[0][k] * (uint32_t)(nk - 1 - i) + p[1][k] * (uint32_t)(i + 1)) / (uint32_t)nk;
            pal[base + na + i] = q;
            from[base + na + i] = (uint8_t)(128 + (i + 1) * 127 / nk);
        }
        lut[c].to[0] = 0;
        for (int v = 1; v < 256; v++) {
            int i = v <= 128 ? (v * na + 64) / 128 : nk ? na + ((v - 128) * nk + 63) / 127 : na;
            lut[c].to[v] = (uint8_t)(i ? base + i - 1 : 0);
        }
    }
}

#ifndef PHWL_TEST
#include <drm/drm.h>
#include <drm/drm_mode.h>
#include <drm/drm_fourcc.h>

void *phook_real_fn(const char *lib, const char *name) HIDDEN;
void phook_report(const char *name, const char *state, const char *detail) HIDDEN;
int phook_in_phoenix(void) HIDDEN;
int povl_main(const void *plot) HIDDEN;         /* povl.c: not the zoom view's plot */
int pcover(const void *plot) HIDDEN;            /* pcover.c: something covers the whole wave area */

/* ------------------------------------------------------------ the engine */
#define DE_BASE    0x01e60000u
#define DE_LEN     0x2000u
#define DE_MODCTL  0x800                        /* bit 8 + l: layer l is on */
#define DE_SIZE(l)  (0x810 + 4 * (l))
#define DE_PLACE(l) (0x820 + 4 * (l))
#define DE_PITCH(l) (0x840 + 4 * (l))           /* in bits */
#define DE_ADDR(l)  (0x850 + 4 * (l))           /* in bits, from the start of the memory */
#define DE_ADDRH   0x860                        /* 4 more bits for each layer, 8 apart */
#define DE_LOAD    0x870                        /* bit 0: take the registers at the next picture; it goes when done */
#define DE_ATT0(l)  (0x890 + 4 * (l))
#define DE_ATT1(l)  (0x8a0 + 4 * (l))
#define A0_PALETTE (1u << 22)
#define A0_PIPE1   (1u << 15)
#define A0_PRIO(p) ((uint32_t)(p) << 10)
#define A1_8BPP    (3u << 8)
#define DE_PAL     0x1000
#define DRAM       0x80000000u
#define LCD_W      800
#define LCD_H      480

#define NPIC 4
static struct { hwl_pic_t p; uint32_t handle, fb, lo, hi; size_t len; } B[NPIC];
static int g_n;                                 /* pictures there are */
static int g_state;                             /* 0 not looked at, 1 can be used, -1 cannot */
static int g_fd = -1;
static volatile uint32_t *g_de;
static uint32_t g_lo0, g_hi0;                   /* the LCD's own picture */
static int g_lay[3];                            /* the engine's layers: the traces, two windows */
static struct { uint32_t id, fb; } g_plane[3];  /* the kernel's names of them, and what it has on them */
static uint32_t g_crtc;
static hwl_info_t *g_info;

static hwl_lut_t g_lut[HWL_MAXCH];
static uint8_t g_from[256];
static uint32_t g_pal[256];
static struct { int n; uint16_t col[HWL_MAXCH], core[HWL_MAXCH]; } g_cols;
static int g_newpal;

enum { F_NONE, F_NEW, F_DRAWN, F_SHOWN };
static int g_frame;                             /* where the frame is */
static int g_cur = -1, g_last = -1;             /* the picture being drawn, the one shown */
static uint32_t g_begun, g_num[NPIC];           /* the pictures begun so far; each one's own number */
static int g_on;                                /* the layer is on */
static int g_w, g_h, g_pitch;
static int g_hole[32][4], g_nhole;
static int g_blind;                             /* frames that go the old way: something was drawn over everything */
static int g_after;                             /* this frame's traces are drawn, here or in the frame */
static int g_off;
static int g_kept;                              /* the last frame's traces are in the picture g_last */
static int g_busy;                              /* a thread changes the registers */
static struct { long long t0; unsigned frames, layer, late; long long clear_us; } ST;

static long long now_us(void)
{
    struct timespec t = { 0, 0 };
    syscall(SYS_clock_gettime, CLOCK_MONOTONIC, &t);
    return (long long)t.tv_sec * 1000000LL + t.tv_nsec / 1000;
}

/* phoenix draws in one thread and paints its windows in another */
static void lock(void)
{
    while (__sync_lock_test_and_set(&g_busy, 1)) {
        struct timespec ts = { 0, 200000 };
        syscall(SYS_nanosleep, &ts, NULL);
    }
}
static void unlock(void) { __sync_lock_release(&g_busy); }

static inline uint32_t rd(int r) { return g_de[r / 4]; }
static inline void wr(int r, uint32_t v) { g_de[r / 4] = v; }
static void load(void) { wr(DE_LOAD, rd(DE_LOAD) | 1); }

/* the bits of our layers in DE_MODCTL: 1 the traces, 2 and 4 the windows */
static uint32_t lay_bits(int which)
{
    uint32_t b = 0;
    for (int k = 0; k < 3; k++) if (which >> k & 1) b |= 0x100u << g_lay[k];
    return b;
}

static void addr(int l, uint32_t lo, uint32_t hi)
{
    wr(DE_ADDR(l), lo);
    wr(DE_ADDRH, (rd(DE_ADDRH) & ~(0xfu << 8 * l)) | hi << 8 * l);
}

static int fail(const char *why)
{
    phook_report("layers", "off", why);
    g_state = -1;
    if (g_fd >= 0) { syscall(SYS_close, g_fd); g_fd = -1; }     /* the kernel takes the layers away with it */
    return 0;
}

static void snap_hook(void);
static int plane(uint32_t id, uint32_t crtc, uint32_t fb, int x, int y, int w, int h)
{
    struct drm_mode_set_plane s = { .plane_id = id, .crtc_id = crtc, .fb_id = fb, .crtc_x = x, .crtc_y = y,
        .crtc_w = (uint32_t)w, .crtc_h = (uint32_t)h, .src_w = (uint32_t)w << 16, .src_h = (uint32_t)h << 16 };
    return ioctl(g_fd, DRM_IOCTL_MODE_SETPLANE, &s);
}

static uint32_t prop(uint32_t obj, const char *name)
{
    uint32_t id[32] = { 0 };
    uint64_t val[32];
    struct drm_mode_obj_get_properties g = { .props_ptr = (uintptr_t)id, .prop_values_ptr = (uintptr_t)val,
        .count_props = 32, .obj_id = obj, .obj_type = DRM_MODE_OBJECT_PLANE };
    if (ioctl(g_fd, DRM_IOCTL_MODE_OBJ_GETPROPERTIES, &g)) return 0;
    for (uint32_t i = 0; i < g.count_props && i < 32; i++) {
        struct drm_mode_get_property p = { .prop_id = id[i] };
        if (!ioctl(g_fd, DRM_IOCTL_MODE_GETPROPERTY, &p) && !strcmp(p.name, name)) return id[i];
    }
    return 0;
}

/* The pictures, w x h each, and the three layers. Half as many rows of two
 * bytes a pixel are what the kernel knows of a picture. The engine's address
 * of each is read back after the kernel has put it on the layer; all of them
 * are empty then. */
static int setup(int w, int h)
{
    g_state = -1;
    if ((h & 1) || w > LCD_W || h > LCD_H) return fail("the wave area has another size");
    g_fd = (int)syscall(SYS_open, "/dev/dri/card0", O_RDWR | O_CLOEXEC);
    if (g_fd < 0) return fail("no /dev/dri/card0");
    int mem = (int)syscall(SYS_open, "/dev/mem", O_RDWR | O_SYNC | O_CLOEXEC);
    if (mem < 0) return fail("no /dev/mem");
    void *m = mmap(NULL, DE_LEN, PROT_READ | PROT_WRITE, MAP_SHARED, mem, DE_BASE);
    syscall(SYS_close, mem);
    if (m == MAP_FAILED) return fail("the display engine's registers cannot be reached");
    g_de = m;

    struct drm_set_client_cap cap = { DRM_CLIENT_CAP_UNIVERSAL_PLANES, 1 };
    if (ioctl(g_fd, DRM_IOCTL_SET_CLIENT_CAP, &cap) || ioctl(g_fd, DRM_IOCTL_SET_MASTER, 0))
        return fail("another program has the display driver");
    uint32_t crtc[4] = { 0 }, id[16] = { 0 };
    struct drm_mode_card_res r = { .crtc_id_ptr = (uintptr_t)crtc, .count_crtcs = 4 };
    struct drm_mode_get_plane_res pr = { .plane_id_ptr = (uintptr_t)id, .count_planes = 16 };
    if (ioctl(g_fd, DRM_IOCTL_MODE_GETRESOURCES, &r) || ioctl(g_fd, DRM_IOCTL_MODE_GETPLANERESOURCES, &pr) || !crtc[0] || pr.count_planes != 4)
        return fail("the display driver has other layers");
    for (int i = 1; i < 4; i++) {
        struct drm_mode_get_plane p = { .plane_id = id[i] };
        if (ioctl(g_fd, DRM_IOCTL_MODE_GETPLANE, &p) || p.fb_id) return fail("a layer is in use");
    }
    /* a layer the kernel knows nothing of was left by a program that died */
    if (rd(DE_MODCTL) & 0xe00) { wr(DE_MODCTL, rd(DE_MODCTL) & ~0xe00u); load(); }
    if (!(rd(DE_MODCTL) & 0x100) || (rd(DE_ATT1(0)) & 0xf00) != 0x500 ||
        rd(DE_SIZE(0)) != ((LCD_H - 1u) << 16 | (LCD_W - 1u)) || rd(DE_PITCH(0)) != LCD_W * 16u)
        return fail("the LCD's picture is not where it is expected");
    g_lo0 = rd(DE_ADDR(0)); g_hi0 = rd(DE_ADDRH) & 15;

    uint32_t alpha = prop(id[1], "alpha");
    struct drm_mode_obj_set_property sp = { .value = 0, .prop_id = alpha, .obj_id = id[1], .obj_type = DRM_MODE_OBJECT_PLANE };
    if (!alpha || ioctl(g_fd, DRM_IOCTL_MODE_OBJ_SETPROPERTY, &sp)) return fail("the driver has no transparent layers");
    g_pitch = (w + 15) & ~15;
    uint32_t opaque = 0;
    for (int i = 0; i < NPIC; i++) {
        struct drm_mode_create_dumb c = { .width = (uint32_t)g_pitch, .height = (uint32_t)h / 2, .bpp = 16 };
        if (ioctl(g_fd, DRM_IOCTL_MODE_CREATE_DUMB, &c)) break;
        struct drm_mode_map_dumb md = { .handle = c.handle };
        struct drm_mode_fb_cmd2 f = { .width = (uint32_t)g_pitch, .height = (uint32_t)h / 2, .pixel_format = DRM_FORMAT_ARGB4444,
            .handles = { c.handle }, .pitches = { c.pitch } };
        void *px = MAP_FAILED;
        if (c.pitch == (uint32_t)g_pitch * 2 && !ioctl(g_fd, DRM_IOCTL_MODE_MAP_DUMB, &md))
            px = mmap64(NULL, c.size, PROT_READ | PROT_WRITE, MAP_SHARED, g_fd, (off64_t)md.offset);
        if (px == MAP_FAILED || ioctl(g_fd, DRM_IOCTL_MODE_ADDFB2, &f)) return fail("no memory for the layer's pictures");
        memset(px, 0, c.size);
        if (!i) {
            struct drm_mode_fb_cmd2 o = f;
            o.pixel_format = DRM_FORMAT_RGB565;
            if (ioctl(g_fd, DRM_IOCTL_MODE_ADDFB2, &o)) return fail("no picture for the windows' layers");
            opaque = o.fb_id;
        }
        if (plane(id[1], crtc[0], f.fb_id, 0, 0, w, h / 2)) return fail("the driver does not take the layer");
        uint32_t on = rd(DE_MODCTL) >> 8 & 0xe;
        int l = on == 2 ? 1 : on == 4 ? 2 : on == 8 ? 3 : 0;
        if (!l || (g_n && l != g_lay[0]) || rd(DE_PITCH(l)) != (uint32_t)g_pitch * 16 || (rd(DE_ATT1(l)) & 0xf00) != 0xc00 ||
            rd(DE_SIZE(l)) != ((h / 2 - 1u) << 16 | (w - 1u)))
            return fail("the engine's registers are not as the driver should have set them");
        g_lay[0] = l;
        B[i].lo = rd(DE_ADDR(l)); B[i].hi = rd(DE_ADDRH) >> 8 * l & 15;
        B[i].handle = c.handle; B[i].fb = f.fb_id; B[i].len = c.size;
        B[i].p.px = px; B[i].p.pitch = g_pitch;
        for (int k = 0; k < i; k++) if (B[k].lo == B[i].lo && B[k].hi == B[i].hi) return fail("two pictures at one address");
        g_n = i + 1;
    }
    if (g_n < 3) return fail("no memory for the layer's pictures");
    g_crtc = crtc[0];
    for (int k = 0; k < 3; k++) { g_plane[k].id = id[1 + k]; g_plane[k].fb = k ? opaque : B[g_n - 1].fb; }
    /* the windows' layers: for the kernel a pixel in the corner; off until needed */
    for (int k = 1; k < 3; k++) {
        uint32_t was = rd(DE_MODCTL);
        if (plane(id[1 + k], crtc[0], opaque, 0, 0, 2, 2)) return fail("the driver does not take a second layer");
        uint32_t on = (rd(DE_MODCTL) & ~was) >> 8;
        g_lay[k] = on == 2 ? 1 : on == 4 ? 2 : on == 8 ? 3 : 0;
        if (!g_lay[k]) return fail("the engine's registers are not as the driver should have set them");
    }
    /* (off only now: with each layer the driver sets all of them once more) */
    wr(DE_MODCTL, rd(DE_MODCTL) & ~lay_bits(7));
    load();
    ioctl(g_fd, DRM_IOCTL_DROP_MASTER, 0);      /* the framebuffer's own calls (display off) need it free */

    int fd = (int)syscall(SYS_open, HWL_FILE, O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd >= 0) {
        if (!ftruncate(fd, sizeof *g_info)) {
            g_info = mmap(NULL, sizeof *g_info, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
            if (g_info == MAP_FAILED) g_info = NULL;
        }
        syscall(SYS_close, fd);
    }
    g_w = w; g_h = h;
    snap_hook();
    if (g_info) { g_info->pid = (uint32_t)syscall(SYS_getpid); g_info->magic = HWL_MAGIC; }
    g_state = 1;
    phook_report("layers", "on", g_n == NPIC ? "the traces have a layer of the display engine, 4 pictures" :
                 "the traces have a layer of the display engine, 3 pictures");
    return 1;
}

/* ------------------------------------------------------------ a frame */
static void wipe(hwl_pic_t *p)
{
    long long t = now_us();
    hwl_wipe(p, g_h);
    ST.clear_us += now_us() - t;
}

static void info(void)
{
    if (!g_info) return;
    g_info->on = (uint32_t)g_on;
    if (g_last < 0) return;
    g_info->phys = DRAM + (B[g_last].lo >> 3 | B[g_last].hi << 29);
    g_info->mine = g_num[g_last];
    g_info->pics = (uint32_t)g_n;
    memcpy(g_info->mask, B[g_last].p.mask, sizeof g_info->mask);
}

static void layer_off(void)
{
    uint32_t m = rd(DE_MODCTL);
    if (m & lay_bits(7)) {                      /* (also after the driver has set them anew: display off and on) */
        wr(DE_MODCTL, m & ~lay_bits(7));
        load();
    }
    if (!g_on) return;
    g_on = 0;
    info();
}

static void stats(void)
{
    long long t = now_us();
    ST.frames++;
    if (!ST.t0) ST.t0 = t;
    if (t - ST.t0 < 5000000) return;
    char b[200];
    int n = snprintf(b, sizeof b, "frames=%u layer=%u waited=%u clear_avg_us=%lld pictures=%d state=%d%s\n", ST.frames, ST.layer, ST.late,
                     ST.layer ? ST.clear_us / ST.layer : 0, g_n, g_state, g_off ? " off" : g_blind ? " covered" : "");
    int fd = (int)syscall(SYS_open, "/tmp/dsomod-layer.stats", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd >= 0) { syscall(SYS_write, fd, b, n); syscall(SYS_close, fd); }
    memset(&ST, 0, sizeof ST);
    ST.t0 = t;
    g_off = syscall(SYS_access, "/tmp/dsomod-layer-off", F_OK) == 0;
}

HIDDEN int phwl_ready(void) { return g_state > 0 && g_on && g_kept && g_frame == F_SHOWN && !g_off && !g_blind; }

/* light: the boxes over the traces are those of the frame before */
HIDDEN void phwl_frame(const void *plot, int light)
{
    if (!plot || !phook_in_phoenix()) return;
    if (!povl_main(plot)) { if (g_frame == F_NEW || g_frame == F_DRAWN) g_frame = F_NONE; g_blind = 2; return; }   /* the zoom view */
    g_frame = F_NEW;
    if (!light) g_nhole = 0;
    g_after = 0;
    if (g_blind) g_blind--;
    stats();
}

HIDDEN hwl_pic_t *phwl_begin(const void *plot, int w, int h, int n, const uint16_t *col, const uint16_t *core)
{
    if (g_state < 0 || g_off || g_blind || g_frame != F_NEW || !povl_main(plot) || pcover(plot) || n < 1 || n > HWL_MAXCH) return NULL;
    if (!g_state && !setup(w, h)) return NULL;
    if (w != g_w || h != g_h) return NULL;
    if (n != g_cols.n || memcmp(col, g_cols.col, (size_t)n * 2) || memcmp(core, g_cols.core, (size_t)n * 2)) {
        g_cols.n = n;
        memcpy(g_cols.col, col, (size_t)n * 2);
        memcpy(g_cols.core, core, (size_t)n * 2);
        hwl_palette(g_pal, g_from, g_lut, n, col, core);
        g_newpal = 1;
    }
    /* not the one on the screen, nor the one before it: the engine may still be reading that */
    g_cur = (g_last + 1) % g_n;
    g_num[g_cur] = ++g_begun;
    if (g_info) *(volatile uint32_t *)&g_info->begun = g_begun;         /* before anything is changed */
    wipe(&B[g_cur].p);
    ST.layer++;
    return &B[g_cur].p;
}

HIDDEN hwl_pic_t *phwl_more(const void *plot) { return g_frame == F_DRAWN && !g_blind && povl_main(plot) ? &B[g_cur].p : NULL; }

HIDDEN const hwl_lut_t *phwl_lut(int k) { return &g_lut[k]; }
HIDDEN const uint8_t *phwl_from(void) { return g_from; }
HIDDEN void phwl_drawn(int layer) { g_after = 1; if (layer) g_frame = F_DRAWN; }

static void hole(hwl_pic_t *p, const int *q)
{
    int x0 = q[0] < 0 ? 0 : q[0], y0 = q[1] < 0 ? 0 : q[1], x1 = q[0] + q[2], y1 = q[1] + q[3];
    if (x1 > g_w) x1 = g_w;
    if (y1 > g_h) y1 = g_h;
    if (x0 >= x1) return;
    int a = x0 >> 4, n = ((x1 - 1) >> 4) - a + 1;
    uint64_t m = (n >= 64 ? ~0ull : (1ull << n) - 1) << a;
    for (int y = y0; y < y1; y++) {
        if (!(p->mask[y >> 3] & m)) { y |= 7; continue; }
        memset(p->px + y * p->pitch + x0, 0, (size_t)(x1 - x0));
    }
}

HIDDEN void phwl_over(int x, int y, int w, int h)
{
    if (w <= 6 || h <= 6) return;               /* (a cursor's line: the trace goes over it) */
    if (g_frame == F_SHOWN && g_kept) {         /* onto a frame that is there already (the analyzer's lanes) */
        int q[4] = { x, y, w, h };
        lock();
        hole(&B[g_last].p, q);
        unlock();
        return;
    }
    if (g_frame != F_DRAWN) return;
    if (g_nhole == 32) { g_blind = 3; return; }
    int *q = g_hole[g_nhole++];
    q[0] = x; q[1] = y; q[2] = w; q[3] = h;
}

/* Before the traces: the whole frame is copied anyway, a layer would only be more work */
HIDDEN void phwl_over_all(void) { if (g_after) g_blind = 3; else if (g_blind < 2) g_blind = 2; }

/* ------------------------------------------------------------ the windows above */
typedef void *(*wm_t)(void);
typedef int (*wtop_t)(void *);
typedef void *(*wget_t)(void *, int);
typedef unsigned (*wint_t_)(void *);
typedef void (*wrect_t)(void *, int *);
static struct { wm_t wm; wtop_t top; wget_t get; wint_t_ z, seen; wrect_t rect; int ok; } W;
static int g_place[2];                          /* the wave area's place on the LCD */
static int g_win[2][4], g_nwin = -1;

static void cut(int *q)                         /* the part over the layer */
{
    int x1 = q[0] + q[2], y1 = q[1] + q[3];
    if (q[0] < g_place[0]) q[0] = g_place[0];
    if (q[1] < g_place[1]) q[1] = g_place[1];
    if (x1 > g_place[0] + g_w) x1 = g_place[0] + g_w;
    if (y1 > g_place[1] + g_h) y1 = g_place[1] + g_h;
    q[2] = x1 - q[0]; q[3] = y1 - q[1];
}

static void around(int *a, const int *b)        /* a: the rectangle around both */
{
    int x1 = a[0] + a[2], y1 = a[1] + a[3];
    if (b[0] + b[2] > x1) x1 = b[0] + b[2];
    if (b[1] + b[3] > y1) y1 = b[1] + b[3];
    if (b[0] < a[0]) a[0] = b[0];
    if (b[1] < a[1]) a[1] = b[1];
    a[2] = x1 - a[0]; a[3] = y1 - a[1];
}

static int extra(const int *a, const int *b)    /* pixels more than the two have */
{
    int q[4];
    memcpy(q, a, sizeof q);
    around(q, b);
    return q[2] * q[3] - a[2] * a[3] - b[2] * b[3];
}

static void windows(void)
{
    if (!g_on) return;
    if (!W.ok) {
        W.wm = (wm_t)phook_real_fn("libanolis", "anolis_default_wnd_manager");
        W.top = (wtop_t)phook_real_fn("libanolis", "anolis_wnd_manager_get_top");
        W.get = (wget_t)phook_real_fn("libanolis", "anolis_wnd_manager_get_window");
        W.z = (wint_t_)phook_real_fn("libanolis", "anolis_widget_get_zorder");
        W.seen = (wint_t_)phook_real_fn("libanolis", "anolis_widget_is_visible");
        W.rect = (wrect_t)phook_real_fn("libanolis", "anolis_widget_rect");
        W.ok = W.wm && W.top && W.get && W.z && W.seen && W.rect ? 1 : -1;
    }
    int q[8][4], n = 0;
    void *wm = W.ok > 0 ? W.wm() : NULL;
    int top = wm ? W.top(wm) : 0;
    /* what libanolis leaves out of its own copy of the wave area
     * (anolis_window_rect_clip_by_other): the visible windows with a greater
     * depth than the scope's own screen, the lowest one of the LCD's size */
    struct { int r[4]; unsigned z; } v[32];
    int nv = 0;
    unsigned z0 = ~0u;
    for (int i = 0; i < top && i < 32; i++) {
        void *w = W.get(wm, i);
        if (!w || !W.seen(w)) continue;
        memset(v[nv].r, 0, sizeof v[nv].r);
        W.rect(w, v[nv].r);
        v[nv].z = W.z(w);
        if (v[nv].r[2] >= LCD_W && v[nv].r[3] >= LCD_H && v[nv].z < z0) z0 = v[nv].z;
        nv++;
    }
    for (int i = 0; i < nv; i++) {
        int *r = v[i].r;
        if (v[i].z <= z0) continue;
        cut(r);
        if (r[2] <= 0 || r[3] <= 0) continue;
        if (n == 8) { around(q[7], r); continue; }
        memcpy(q[n++], r, sizeof q[0]);
    }
    while (n > 2) {                             /* two layers: the pair that wastes least becomes one */
        int bi = 0, bj = 1, best = extra(q[0], q[1]);
        for (int i = 0; i < n; i++)
            for (int j = i + 1; j < n; j++) { int e = extra(q[i], q[j]); if (e < best) { best = e; bi = i; bj = j; } }
        around(q[bi], q[bj]);
        memmove(q[bj], q[bj + 1], (size_t)(n - bj - 1) * sizeof q[0]);
        n--;
    }
    uint32_t on = 0;
    int same = n == g_nwin && !memcmp(q, g_win, (size_t)n * sizeof q[0]);
    for (int k = 0; k < n; k++) {
        on |= 0x100u << g_lay[1 + k];
        same = same && rd(DE_SIZE(g_lay[1 + k])) == ((uint32_t)(q[k][3] - 1) << 16 | (uint32_t)(q[k][2] - 1));
    }
    if (same && (rd(DE_MODCTL) & lay_bits(6)) == on) return;    /* (the driver may have set them anew) */
    for (int k = 0; k < n; k++) {
        int l = g_lay[1 + k];
        uint64_t at = ((uint64_t)g_hi0 << 32 | g_lo0) + (uint64_t)(q[k][1] * LCD_W + q[k][0]) * 16;
        addr(l, (uint32_t)at, (uint32_t)(at >> 32));
        wr(DE_PITCH(l), LCD_W * 16);
        wr(DE_SIZE(l), (uint32_t)(q[k][3] - 1) << 16 | (uint32_t)(q[k][2] - 1));
        wr(DE_PLACE(l), (uint32_t)q[k][1] << 16 | (uint32_t)q[k][0]);
        wr(DE_ATT1(l), rd(DE_ATT1(0)));
        wr(DE_ATT0(l), A0_PIPE1 | A0_PRIO(2 + k));
    }
    wr(DE_MODCTL, (rd(DE_MODCTL) & ~lay_bits(6)) | on);
    load();
    memcpy(g_win, q, sizeof g_win);
    g_nwin = n;
    if (g_info) { memcpy(g_info->win, q, sizeof g_info->win); g_info->nwin = n; }
}

HIDDEN void phwl_windows(void)
{
    if (!g_on) return;
    lock();
    windows();
    unlock();
}

HIDDEN void phwl_off(void)
{
    if (!g_on) return;
    lock();
    layer_off();
    g_nwin = -1;
    unlock();
}

/* Display off and on (FBIOBLANK), and whatever else makes the framebuffer's
 * driver set its own picture anew, takes the layers off their planes. The
 * registers alone would bring them back, but then nobody would take them away
 * when phoenix dies: the kernel has to know of them again. */
static void replane(void)
{
    int master = 0;
    for (int k = 0; k < 3; k++) {
        struct drm_mode_get_plane p = { .plane_id = g_plane[k].id };
        if (ioctl(g_fd, DRM_IOCTL_MODE_GETPLANE, &p) || p.fb_id) continue;
        if (!master && ioctl(g_fd, DRM_IOCTL_SET_MASTER, 0)) return;
        master = 1;
        plane(g_plane[k].id, g_crtc, g_plane[k].fb, 0, 0, k ? 2 : g_w, k ? 2 : g_h / 2);
    }
    if (master) ioctl(g_fd, DRM_IOCTL_DROP_MASTER, 0);
}

/* picture k on the screen */
static void put(int k)
{
    const int l = g_lay[0];
    if (!g_on || !(rd(DE_MODCTL) & lay_bits(1))) { replane(); g_nwin = -1; }
    /* faster than the LCD: the picture before this one has not been taken yet */
    for (int i = 0; g_on && (rd(DE_LOAD) & 1) && i < 20; i++) {
        struct timespec ts = { 0, 1000000 };
        syscall(SYS_nanosleep, &ts, NULL);
        ST.late++;
    }
    if (g_newpal) {
        for (int i = 0; i < 256; i++) wr(DE_PAL + 4 * i, g_pal[i]);
        if (g_info) memcpy(g_info->pal, g_pal, sizeof g_pal);
        g_newpal = 0;
    }
    addr(l, B[k].lo, B[k].hi);
    wr(DE_PITCH(l), (uint32_t)g_pitch * 8);
    wr(DE_SIZE(l), (uint32_t)(g_h - 1) << 16 | (uint32_t)(g_w - 1));
    wr(DE_PLACE(l), (uint32_t)g_place[1] << 16 | (uint32_t)g_place[0]);
    wr(DE_ATT1(l), A1_8BPP);
    wr(DE_ATT0(l), A0_PALETTE | A0_PIPE1 | A0_PRIO(1));
    if (!g_on) g_nwin = -1;
    g_on = 1;
    g_last = k;
    windows();
    wr(DE_MODCTL, rd(DE_MODCTL) | 0x100u << l);
    load();
    if (g_info) { g_info->x = g_place[0]; g_info->y = g_place[1]; g_info->w = g_w; g_info->h = g_h; g_info->pitch = g_pitch; }
    info();
}

/* the frame goes to the LCD (place: x, y, w, h of the wave area on it) */
HIDDEN void phwl_show(const void *plot, const int *place)
{
    if (g_state <= 0 || !povl_main(plot)) return;
    lock();
    if (g_place[0] != place[0] || g_place[1] != place[1]) { g_place[0] = place[0]; g_place[1] = place[1]; g_nwin = -1; }
    if (g_frame == F_DRAWN) {
        for (int i = 0; i < g_nhole; i++) hole(&B[g_cur].p, g_hole[i]);
        put(g_cur);
        g_kept = 1;
    } else if (g_frame != F_SHOWN) {            /* without traces, or they are in the frame */
        layer_off();
        g_nwin = -1;
        g_kept = 0;
    } else if (g_kept && !g_on) put(g_last);    /* the same frame once more, after another screen */
    else windows();
    g_frame = F_SHOWN;
    unlock();
}

/* The layer onto a copy of the LCD: libanolis's own function for a picture of
 * the screen (Save, SCPI) reads the LCD's memory through the display's
 * structure; it gets one that points to such a copy. */
static void onto(uint16_t *lcd)
{
    const hwl_pic_t *p = &B[g_last].p;
    static uint32_t row[LCD_W / 4];
    for (int y = 0; y < g_h; y++) {
        if (!p->mask[y >> 3]) continue;
        memcpy(row, p->px + y * p->pitch, (size_t)g_w);
        int ly = y + g_place[1];
        for (int k = 0; k < g_nwin; k++)
            if (ly >= g_win[k][1] && ly < g_win[k][1] + g_win[k][3]) memset((uint8_t *)row + g_win[k][0] - g_place[0], 0, (size_t)g_win[k][2]);
        hwl_row(lcd + ly * LCD_W + g_place[0], (const uint8_t *)row, g_w, g_pal);
    }
}

typedef int (*snap_t)(void *, int, int, void *);
#define DISP_WORDS 22
static snap_t g_snap;
static int snap(void *disp, int x, int y, void *pic)
{
    uint32_t d[DISP_WORDS];
    memcpy(d, disp, sizeof d);
    uint16_t *c = NULL;
    if (g_on && d[0x40 / 4] == LCD_W && d[0x44 / 4] == LCD_H && d[0x3c / 4] == 16 && d[0x48 / 4] && (c = malloc(LCD_W * LCD_H * 2))) {
        memcpy(c, (const void *)(uintptr_t)d[0x48 / 4], LCD_W * LCD_H * 2);
        lock();
        if (g_on && g_last >= 0) onto(c);
        unlock();
        d[0x48 / 4] = (uint32_t)(uintptr_t)c;
    }
    int r = g_snap(c ? (void *)d : disp, x, y, pic);
    free(c);
    return r;
}

static void snap_hook(void)
{
    void *(*display)(void) = (void *(*)(void))phook_real_fn("libanolis", "anolis_default_display");
    uint32_t *d = display ? display() : NULL;
    if (!d || !d[4] || g_snap) return;
    g_snap = (snap_t)(uintptr_t)d[4];
    d[4] = (uint32_t)(uintptr_t)snap;
}
#endif
