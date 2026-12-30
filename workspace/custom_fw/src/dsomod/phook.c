/* phook.c - phoenix hooks in nograb.so: trace / grid / background colours.
 *
 * Settings: /etc/dsomod/colors.conf (dsomod menu "Display colors" or
 * "dsomod colors"), read once when phoenix starts:
 *   CH1=RRGGBB  CH2=  MATH=   trace colour; phoenix also uses it for the
 *                             trigger level text and the side menus
 *   GRID=RRGGBB               graticule (phoenix's grid brightness still
 *                             scales it)
 *   BG=RRGGBB                 screen background behind the traces
 * A missing key keeps phoenix's own colour.
 *
 * How (phoenix 20250418 + its libanolis only; anything else is left alone):
 *  - phoenix gets channel colours from two copies of one function, 0x71d78
 *    (traces) and 0x71ef8 (label boxes, markers, menus): channel 0..8 ->
 *    palette[settings.colour_index[ch]]. After checking their code both are
 *    replaced by a jump to chn_color() below.
 *    Channels: 0 CH1, 1 CH2, 8 Math (2..7: other models' CH3/4, refs).
 *  - phoenix never sets the grid colour (libanolis default), so
 *    anolis_wave_plot_create() is wrapped to set it on every new plot.
 *  - anolis_wave_plot_backgroud() copies the plot's RGB565 background
 *    picture (black + grid) under the traces every frame; its black pixels
 *    are painted with BG whenever a new picture shows up.
 *  - the channel label boxes, position / trigger markers and menu items are
 *    pictures, drawn in the stock colour. phoenix loads them two ways: by
 *    file (anolis_picture_create_with_file("res/drawable/NAME.ico")) and from
 *    res_drawable.bin (all pictures back to back, mapped MAP_PRIVATE by
 *    anolis_mmap_create()). Both are recoloured in memory as they load:
 *    pixels near the stock hue take the new colour, same brightness.
 * Real libanolis functions are found in their DT_HASH symbol tables
 * (dlsym@GLIBC_2.34 from the build container would not load on glibc 2.23).
 *
 * Themes (ptheme.c, theme.h): the theme's colours come first and
 * colors.conf's win over them; the theme also restyles the wave area's
 * background picture, the skin and some pictures (docs/UI_ARCHITECTURE.md).
 *
 * povl.c (same .so): dsomod's overlay in the wave area (overlay.h).
 * pscpi.c (same .so): SCPI over a unix socket for "dsomod web".
 * menuext.c (same .so): dsomod items in phoenix's own menus.
 * ptrig.c (same .so): the edge trigger's level and band when the V/div changes.
 * plist.c (same .so): a list to choose from for menu items with 3 values or more.
 * pkey.c (same .so): no lost front panel keys; saves only the settings that
 * changed.
 * Safe mode (/tmp/dsomod-safe-mode, set by the dsomod watchdog after phoenix
 * died twice right after a restart): none of the above, only nograb.c.
 *
 * Boot report (phook_report): each hook writes one line, on or why not, to
 * /tmp/dsomod-report.hooks; "dsomod report" shows it (report.c,
 * docs/PHOENIX_HOOKS.md#check-list-and-boot-report).
 */
#define _GNU_SOURCE                    /* struct dl_phdr_info */
#include <stdint.h>
#include <stddef.h>
#include <elf.h>
#include <link.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#include <string.h>

#define COLORS_CONF  "/etc/dsomod/colors.conf"
#define SAFE_MODE_FILE "/tmp/dsomod-safe-mode"   /* dsomod.h, watchdog.c */
#define PHOENIX_EXE  "/dso/app/phoenix"
#define REPORT_FILE  "/tmp/dsomod-report.hooks"   /* report.c reads it */

/* ---- phoenix 20250418 */
#define SETTINGS     0x9976ccu         /* colour index of channel c: +36+c */
#define PALETTE      (0xcb1b4u + 52)   /* uint32 0xAARRGGBB */
/* The two copies of "channel -> 0xAARRGGBB" (traces / labels, markers) */
#define CHN_COLOR_FN  0x71d78u
#define CHN_COLOR_FN2 0x71ef8u
static const uint32_t chn_color_code[11] = {
    0xe59f201c, 0xe59f301c, 0xe0820000, 0xe5d02024, 0xe24dd008, 0xe0833102,
    0xe5930034, 0xe28dd008, 0xe12fff1e, SETTINGS, 0xcb1b4,
};
static const uint32_t chn_color_code2[18] = {
    0xe59f3038, 0xe59f2038, 0xe0830000, 0xe5d03024, 0xe24dd008, 0xe0821103,
    0xe7d22103, 0xe5d13001, 0xe5d1c002, 0xe1823403, 0xe5d10003, 0xe183380c,
    0xe3c334ff, 0xe1830c00, 0xe28dd008, 0xe12fff1e, SETTINGS, PALETTE,
};
/* ---- its libanolis: wave plot fields read by anolis_wave_plot_backgroud */
#define PLOT_BG_PIX  0xb0              /* uint16_t *: background picture */
#define PLOT_W       0x9c
#define PLOT_H       0xa0

#define NCHN 9
#define HIDDEN __attribute__((visibility("hidden")))
void theme_init(void) HIDDEN;
void pkey_init(void) HIDDEN;
int  theme_on(void) HIDDEN;
int  theme_color(int k, uint32_t *fb) HIDDEN;
void theme_override(int k, uint32_t fb) HIDDEN;
int  theme_wants_bg(void) HIDDEN;
void theme_grid_ref(uint32_t fb, int white) HIDDEN;
const char *theme_picture_name(int i) HIDDEN;
void theme_picture(const char *name, uint8_t *px, uint32_t w, uint32_t h) HIDDEN;
int  theme_bg(void *plot) HIDDEN;
void theme_tick(void) HIDDEN;
enum { TK_BG = 0, TK_GRID = 9, TK_CH1 = 11, TK_CH2 = 12, TK_MATH = 13 };   /* theme.h TC_* */
static uint32_t g_chn[NCHN];
static unsigned g_chn_set;             /* bit c: CHn colour configured */
static uint32_t g_grid, g_bg;
static int g_grid_set, g_bg_set;
static int g_phoenix;                  /* in phoenix, hooks on */
static int g_exe_phoenix;              /* in phoenix (also in safe mode) */

/* ------------------------------------------------------------ small libc */
static int s_eq(const char *a, const char *b)
{
    while (*a && *a == *b) a++, b++;
    return *a == *b;
}

static int s_has(const char *s, const char *sub)
{
    for (; *s; s++) {
        const char *a = s, *b = sub;
        while (*b && *a == *b) a++, b++;
        if (!*b) return 1;
    }
    return 0;
}

static int s_ends(const char *s, const char *tail)
{
    const char *a = s, *b = tail;
    while (*a) a++;
    while (*b) b++;
    while (b > tail && a > s && a[-1] == b[-1]) a--, b--;
    return b == tail && (a == s || a[-1] == '/');
}

static int hexval(const char *s, uint32_t *out)
{
    uint32_t v = 0; int n = 0;
    if (*s == '#') s++;
    for (; n < 6; n++, s++) {
        int d = *s >= '0' && *s <= '9' ? *s - '0' : *s >= 'a' && *s <= 'f' ? *s - 'a' + 10 :
                *s >= 'A' && *s <= 'F' ? *s - 'A' + 10 : -1;
        if (d < 0) return -1;
        v = v << 4 | (uint32_t)d;
    }
    *out = 0xff000000u | v;
    return 0;
}

static int read_small(const char *path, char *buf, int max)
{
    int fd = syscall(SYS_open, path, O_RDONLY);
    if (fd < 0) return -1;
    int n = syscall(SYS_read, fd, buf, max - 1);
    syscall(SYS_close, fd);
    if (n < 0) n = 0;
    buf[n] = 0;
    return n;
}

/* ------------------------------------------------------------ settings */
/* PANEL_RB_SWAP in dsomod.conf (default 1): colors.conf holds colours as the
 * panel shows them, and the panel swaps red and blue of the framebuffer */
static int panel_swap(void)
{
    static char buf[4096];
    if (read_small("/etc/dsomod/dsomod.conf", buf, sizeof buf) <= 0) return 1;
    int sw = 1;
    for (char *l = buf; *l; ) {
        char *e = l;
        while (*e && *e != '\n') e++;
        const char *k = "PANEL_RB_SWAP=", *a = l;
        while (*k && *a == *k) a++, k++;
        if (!*k) sw = *a != '0';
        l = *e ? e + 1 : e;
    }
    return sw;
}

/* a line of dsomod.conf is exactly this; the last KEY= line counts (pkey.c) */
HIDDEN int phook_conf_is(const char *line)
{
    static char buf[4096];
    if (read_small("/etc/dsomod/dsomod.conf", buf, sizeof buf) <= 0) return 0;
    int is = 0;
    for (char *l = buf; *l; ) {
        char *e = l;
        while (*e && *e != '\n') e++;
        char c = *e;
        *e = 0;
        int k = 0;
        while (line[k] && line[k] == l[k] && line[k] != '=') k++;
        if (line[k] == '=' && l[k] == '=') is = s_eq(line, l);
        *e = c;
        l = c ? e + 1 : e;
    }
    return is;
}

static uint32_t to_fb(uint32_t c, int sw)
{
    return sw ? (c & 0xff00ff00u) | (c >> 16 & 0xffu) | (c & 0xffu) << 16 : c;
}

static void load_colors(void)
{
    static char buf[1024];
    uint32_t t;                                /* the theme's first */
    if (theme_color(TK_CH1, &t))  { g_chn[0] = t | 0xff000000u; g_chn_set |= 1u << 0; }
    if (theme_color(TK_CH2, &t))  { g_chn[1] = t | 0xff000000u; g_chn_set |= 1u << 1; }
    if (theme_color(TK_MATH, &t)) { g_chn[8] = t | 0xff000000u; g_chn_set |= 1u << 8; }
    if (theme_color(TK_GRID, &t)) { g_grid = t | 0xff000000u; g_grid_set = 1; }
    if (theme_color(TK_BG, &t))   { g_bg = t | 0xff000000u; g_bg_set = 1; }
    if (read_small(COLORS_CONF, buf, sizeof buf) <= 0) return;
    int sw = panel_swap();
    for (char *l = buf; *l; ) {
        char *e = l;
        while (*e && *e != '\n') e++;
        char save = *e; *e = 0;
        char *eq = l;
        while (*eq && *eq != '=') eq++;
        if (*eq == '=' && *l != '#') {
            *eq = 0;
            char *k = l, *v = eq + 1;
            while (*v == ' ' || *v == '"') v++;
            uint32_t c;
            if (hexval(v, &c) == 0) {
                c = to_fb(c, sw);
                if (s_eq(k, "CH1"))       { g_chn[0] = c; g_chn_set |= 1u << 0; theme_override(TK_CH1, c & 0xffffff); }
                else if (s_eq(k, "CH2"))  { g_chn[1] = c; g_chn_set |= 1u << 1; theme_override(TK_CH2, c & 0xffffff); }
                else if (s_eq(k, "MATH")) { g_chn[8] = c; g_chn_set |= 1u << 8; theme_override(TK_MATH, c & 0xffffff); }
                else if (s_eq(k, "GRID")) { g_grid = c; g_grid_set = 1; theme_override(TK_GRID, c & 0xffffff); }
                else if (s_eq(k, "BG"))   { g_bg = c; g_bg_set = 1; theme_override(TK_BG, c & 0xffffff); }
            }
        }
        *e = save;
        l = *e ? e + 1 : e;
    }
}

/* ------------------------------------------- real function lookup */
struct sym_req { const char *lib, *name; void *addr; };

static int sym_cb(struct dl_phdr_info *info, size_t size, void *data)
{
    struct sym_req *r = data;
    (void)size;
    if (!info->dlpi_name || !s_has(info->dlpi_name, r->lib)) return 0;
    ElfW(Addr) base = info->dlpi_addr;
    const ElfW(Dyn) *dyn = NULL;
    for (int i = 0; i < info->dlpi_phnum; i++)
        if (info->dlpi_phdr[i].p_type == PT_DYNAMIC)
            dyn = (const void *)(base + info->dlpi_phdr[i].p_vaddr);
    if (!dyn) return 0;
    const ElfW(Sym) *sym = NULL; const char *str = NULL; const uint32_t *hash = NULL;
    for (; dyn->d_tag != DT_NULL; dyn++) {
        ElfW(Addr) p = dyn->d_un.d_ptr;
        if (p < base) p += base;               /* ld.so may or may not relocate these */
        if (dyn->d_tag == DT_SYMTAB) sym = (const void *)p;
        else if (dyn->d_tag == DT_STRTAB) str = (const void *)p;
        else if (dyn->d_tag == DT_HASH) hash = (const void *)p;
    }
    if (!sym || !str || !hash) return 0;
    for (uint32_t i = 0; i < hash[1]; i++)      /* nchain = number of symbols */
        if (sym[i].st_shndx != SHN_UNDEF && sym[i].st_value &&
            (ELF32_ST_TYPE(sym[i].st_info) == STT_FUNC || ELF32_ST_TYPE(sym[i].st_info) == STT_OBJECT) && s_eq(str + sym[i].st_name, r->name)) {
            r->addr = (void *)(base + sym[i].st_value);
            return 1;
        }
    return 0;
}

static void *real_fn(const char *lib, const char *name)
{
    struct sym_req r = { lib, name, NULL };
    dl_iterate_phdr(sym_cb, &r);
    return r.addr;
}

/* for menuext.c (same .so) */
__attribute__((visibility("hidden"))) void *phook_real_fn(const char *lib, const char *name)
{
    return real_fn(lib, name);
}
__attribute__((visibility("hidden"))) int phook_in_phoenix(void) { return g_phoenix; }

/* for ptheme.c: a colour as the panel shows it -> framebuffer order */
__attribute__((visibility("hidden"))) uint32_t phook_fb(uint32_t rgb)
{
    static int sw = -1;
    if (sw < 0) sw = panel_swap();
    return to_fb(rgb, sw) & 0xffffffu;
}

/* for povl.c: a colour as the panel shows it -> the framebuffer's RGB565 */
__attribute__((visibility("hidden"))) uint16_t phook_rgb565(uint32_t rgb)
{
    static int sw = -1;
    if (sw < 0) sw = panel_swap();
    uint32_t c = to_fb(rgb, sw);
    return (uint16_t)((c >> 8 & 0xf800) | (c >> 5 & 0x07e0) | (c >> 3 & 0x001f));
}

/* ------------------------------------------------------- boot report */
/* one line "NAME\tSTATE\tDETAIL\n" (STATE: on, off, stock, safe), appended in
 * one write; the file is started again by each phoenix run (report_start) */
static void report_write(int flags, const char *name, const char *state, const char *detail)
{
    char b[256];
    const char *f[3] = { name, state, detail ? detail : "" };
    int n = 0;
    for (int k = 0; k < 3; k++) {
        for (const char *s = f[k]; *s && n < (int)sizeof b - 4; s++)
            b[n++] = *s == '\t' || *s == '\n' ? ' ' : *s;
        b[n++] = k < 2 ? '\t' : '\n';
    }
    int fd = syscall(SYS_open, REPORT_FILE, O_WRONLY | O_CREAT | O_CLOEXEC | flags, 0644);
    if (fd < 0) return;
    syscall(SYS_write, fd, b, n);
    syscall(SYS_close, fd);
}

__attribute__((visibility("hidden"))) void phook_report(const char *name, const char *state, const char *detail)
{
    if (g_exe_phoenix) report_write(O_APPEND, name, state, detail);
}

/* the same with a word "PRE0xADDRPOST" (shim parts without stdio) */
__attribute__((visibility("hidden"))) void phook_report_at(const char *name, const char *state,
                                                           const char *pre, uint32_t at, const char *post)
{
    char d[160];
    int n = 0;
    while (*pre && n < 100) d[n++] = *pre++;
    d[n++] = '0'; d[n++] = 'x';
    int sh = 28;
    while (sh > 0 && !(at >> sh & 0xf)) sh -= 4;
    for (; sh >= 0; sh -= 4) d[n++] = "0123456789abcdef"[at >> sh & 0xf];
    while (*post && n < (int)sizeof d - 1) d[n++] = *post++;
    d[n] = 0;
    phook_report(name, state, d);
}

/* the first line: this phoenix's pid, so the reader knows whose report it is */
static void report_start(int safe)
{
    char d[80] = "pid ";
    int n = 4;
    unsigned long pid = (unsigned long)syscall(SYS_getpid);
    char t[12]; int m = 0;
    do { t[m++] = (char)('0' + pid % 10); pid /= 10; } while (pid && m < 11);
    while (m) d[n++] = t[--m];
    const char *tail = safe ? ", safe mode: only the keypad fixes" : "";
    while (*tail && n < (int)sizeof d - 1) d[n++] = *tail++;
    d[n] = 0;
    report_write(O_TRUNC, "shim", safe ? "safe" : "on", d);
}

/* --------------------------------------------- phoenix channel colours */
static uint32_t chn_color(unsigned chn) __attribute__((used, noinline));
static uint32_t chn_color(unsigned chn)
{
    if (chn < NCHN && (g_chn_set >> chn & 1)) return g_chn[chn];
    uint8_t idx = *(volatile uint8_t *)(SETTINGS + 36 + chn);   /* phoenix's own code */
    return *(volatile uint32_t *)(PALETTE + idx * 4u);
}

static int code_is(uint32_t at, const uint32_t *code, int n)
{
    const volatile uint32_t *p = (const volatile uint32_t *)at;
    for (int i = 0; i < n; i++) if (p[i] != code[i]) return 0;
    return 1;
}

HIDDEN int phook_code_is(uint32_t at, const uint32_t *code, int n)   /* pkey.c */
{
    return code_is(at, code, n);
}

/* both functions sit in one page: check both, then jump both to chn_color */
static void patch_chn_color(void)
{
    if (!code_is(CHN_COLOR_FN, chn_color_code, 11) ||
        !code_is(CHN_COLOR_FN2, chn_color_code2, 18)) {              /* other phoenix */
        phook_report("chn_colors", "stock", "code at 0x71d78 / 0x71ef8 differs");
        return;
    }
    uintptr_t pg = CHN_COLOR_FN & ~0xfffu;
    if ((CHN_COLOR_FN2 & ~0xfffu) != pg ||
        syscall(SYS_mprotect, pg, 0x1000, PROT_READ | PROT_WRITE | PROT_EXEC)) {
        phook_report("chn_colors", "stock", "no write access to the code page");
        return;
    }
    const uint32_t fns[2] = { CHN_COLOR_FN, CHN_COLOR_FN2 };
    for (int i = 0; i < 2; i++) {
        volatile uint32_t *p = (volatile uint32_t *)fns[i];
        p[1] = (uint32_t)(uintptr_t)chn_color;
        p[0] = 0xe51ff004;                     /* ldr pc, [pc, #-4] */
    }
    syscall(SYS_mprotect, pg, 0x1000, PROT_READ | PROT_EXEC);
    for (int i = 0; i < 2; i++)
        syscall(0x0f0002, fns[i], fns[i] + 8, 0);   /* __ARM_NR_cacheflush */
    phook_report("chn_colors", "on", "0x71d78 and 0x71ef8 jump to dsomod's colours");
}

/* ----------------------------------------------- channel pictures */
#define RES_DIR "/dso/app/res/drawable/"
static const struct { const char *name; uint8_t chn; } ICONS[] = {
    { "ch1_item", 0 }, { "ch1_on", 0 }, { "vb_ch1_dn", 0 }, { "vb_ch1_no", 0 },
    { "vb_ch1_up", 0 }, { "vb_trig1_dn", 0 }, { "vb_trig1_no", 0 }, { "vb_trig1_up", 0 },
    { "ch2_item", 1 }, { "ch2_on", 1 }, { "vb_ch2_dn", 1 }, { "vb_ch2_no", 1 },
    { "vb_ch2_up", 1 }, { "vb_trig2_dn", 1 }, { "vb_trig2_no", 1 }, { "vb_trig2_up", 1 },
    { "chn2_btn_check_on_pressed", 1 },
    { "vb_math_dn", 8 }, { "vb_math_no", 8 }, { "vb_math_up", 8 },
    { "math_btn_check_on_pressed", 8 },
};
#define N_ICONS ((int)(sizeof ICONS / sizeof ICONS[0]))

/* hues in framebuffer terms (the panel swaps red and blue): CH1 pictures are
 * 0x00ffff in memory and yellow on the panel */
static int stock_hue(unsigned chn) { return chn == 0 ? 180 : chn == 1 ? 120 : 300; }

/* hue in degrees, -1 for grey / dark pixels */
static int hue_of(int r, int g, int b)
{
    int mx = r > g ? (r > b ? r : b) : (g > b ? g : b);
    int mn = r < g ? (r < b ? r : b) : (g < b ? g : b);
    if (mx < 60 || (mx - mn) * 100 < 45 * mx) return -1;
    int d = mx - mn, h;
    if (mx == r) h = 60 * (g - b) / d;
    else if (mx == g) h = 120 + 60 * (b - r) / d;
    else h = 240 + 60 * (r - g) / d;
    return (h + 360) % 360;
}

/* one colour (A R G B): within 30 degrees of the hue, channel colour rgb */
static uint32_t recolor1(uint32_t v, uint32_t rgb, int hue)
{
    unsigned r = v >> 16 & 255, g = v >> 8 & 255, b = v & 255;
    int h = hue_of((int)r, (int)g, (int)b);
    if (h < 0) return v;
    int dh = h > hue ? h - hue : hue - h;
    if (dh > 180) dh = 360 - dh;
    if (dh > 30) return v;
    unsigned k = r > g ? (r > b ? r : b) : (g > b ? g : b);
    return (v & 0xff000000) | (rgb >> 16 & 255) * k / 255 << 16 | (rgb >> 8 & 255) * k / 255 << 8 |
           (rgb & 255) * k / 255;
}

/* BGRA pixels within 30 degrees of channel chn's stock hue take its colour.
 * phoenix loads some of these pictures for every frame, and they have few
 * colours: each is worked out once, then looked up */
static void recolor(uint8_t *px, uint32_t n, unsigned chn)
{
    uint32_t rgb = g_chn[chn];
    int hue = stock_hue(chn);
    struct { uint32_t from, to; } seen[64];
    for (int i = 0; i < 64; i++) seen[i].from = seen[i].to = 0;     /* alpha 0: no colour */
    uint32_t last = 0, out = 0, *p = (uint32_t *)(void *)px;
    for (; n--; p++) {
        uint32_t v = *p;
        if (v == last) { *p = out; continue; }
        if (!(v >> 24)) continue;
        unsigned k = (v ^ v >> 7 ^ v >> 14) & 63;
        if (seen[k].from != v) { seen[k].from = v; seen[k].to = recolor1(v, rgb, hue); }
        last = v; out = seen[k].to;
        *p = out;
    }
}

/* channel of a picture name ("NAME" or ".../NAME.ico"), -1 if not ours */
static int icon_chn(const char *path)
{
    const char *n = path;
    for (const char *p = path; *p; p++) if (*p == '/') n = p + 1;
    for (int i = 0; i < N_ICONS; i++) {
        const char *a = n, *b = ICONS[i].name;
        while (*b && *a == *b) a++, b++;
        if (!*b && (!*a || s_eq(a, ".ico"))) return ICONS[i].chn;
    }
    return -1;
}

static uint32_t rd32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

static int open_pic(const char *name)
{
    char path[96], *d = path;
    for (const char *s = RES_DIR; *s; ) *d++ = *s++;
    for (const char *s = name; *s && d < path + 88; ) *d++ = *s++;
    for (const char *s = ".ico"; *s; ) *d++ = *s++;
    *d = 0;
    return syscall(SYS_open, path, O_RDONLY);
}

/* is the picture at p (sz bytes) the file res/drawable/NAME.ico? */
static int same_as_file(const char *name, const uint8_t *p, uint32_t sz)
{
    static uint8_t buf[4096];
    int fd = open_pic(name), same = fd >= 0;
    for (uint32_t at = 0; same && at < sz; ) {
        int n = syscall(SYS_read, fd, buf, sz - at < sizeof buf ? sz - at : sizeof buf);
        if (n <= 0) { same = 0; break; }
        for (int k = 0; k < n; k++) if (buf[k] != p[at + k]) { same = 0; break; }
        at += (uint32_t)n;
    }
    if (fd >= 0) syscall(SYS_close, fd);
    return same;
}

/* res_drawable.bin: w, h, BGRA[w*h], next picture, ... in no useful order:
 * each wanted picture is found by its size, then by its bytes against the
 * file of the same name in res/drawable */
static void res_remember(const uint32_t *d, const char *name);

#define MAX_CAND (N_ICONS + 64)
static void recolor_bin(uint8_t *base, uint32_t len)
{
    struct { const char *name; int chn; uint32_t w, h; } c[MAX_CAND];
    int nc = 0;
    for (int i = 0; i < N_ICONS; i++)
        if (g_chn_set >> ICONS[i].chn & 1) { c[nc].name = ICONS[i].name; c[nc++].chn = ICONS[i].chn; }
    const char *tn;
    for (int i = 0; nc < MAX_CAND && (tn = theme_picture_name(i)); i++) { c[nc].name = tn; c[nc++].chn = -1; }
    for (int i = 0; i < nc; i++) {
        uint8_t h[8];
        int fd = open_pic(c[i].name);
        c[i].w = c[i].h = 0;
        if (fd >= 0 && syscall(SYS_read, fd, h, 8) == 8) { c[i].w = rd32(h); c[i].h = rd32(h + 4); }
        if (fd >= 0) syscall(SYS_close, fd);
    }
    if (!nc || syscall(SYS_mprotect, base, len, PROT_READ | PROT_WRITE)) return;   /* MAP_PRIVATE */
    for (uint32_t o = 0; o + 8 <= len; ) {
        uint32_t w = rd32(base + o), h = rd32(base + o + 4);
        uint64_t sz = 8 + 4ull * w * h;
        if (!w || !h || o + sz > len) break;
        for (int i = 0; i < nc; i++)
            if (c[i].w == w && c[i].h == h && same_as_file(c[i].name, base + o, (uint32_t)sz)) {
                if (c[i].chn >= 0) recolor(base + o + 8, w * h, (unsigned)c[i].chn);
                else theme_picture(c[i].name, base + o + 8, w, h);
                res_remember((const uint32_t *)(base + o), c[i].name);
                break;
            }
        o += (uint32_t)sz;
    }
    syscall(SYS_mprotect, base, len, PROT_READ);
}

/* -------------------------------------------------- wrappers */
typedef void *(*plot_create_t)(void *, void *);
typedef int (*plot_bg_t)(void *);
typedef int (*plot_set_grid_color_t)(void *, uint32_t);

void *anolis_wave_plot_create(void *a, void *b)
{
    static plot_create_t real;
    if (!real) real = (plot_create_t)real_fn("libanolis", "anolis_wave_plot_create");
    if (!real) return NULL;
    void *plot = real(a, b);
    /* with a theme or a grid style, ptheme.c draws the graticule itself in
     * its own colour: libanolis then draws it white, so its grey levels give
     * phoenix's graticule brightness */
    int white = g_phoenix && theme_wants_bg();
    if (plot && g_phoenix && (g_grid_set || white)) {
        plot_set_grid_color_t set = (plot_set_grid_color_t)
            real_fn("libanolis", "anolis_wave_plot_set_grid_color");
        if (set) set(plot, white ? 0xffffffffu : g_grid);
    }
    if (g_phoenix) theme_grid_ref(white ? 0xffffffu : g_grid_set ? g_grid & 0xffffffu : 0x808080u, white);
    return plot;
}

void pscpi_start(void) __attribute__((visibility("hidden")));
void ptrig_start(void) __attribute__((visibility("hidden")));
void pmeas_start(void) __attribute__((visibility("hidden")));
void ppace_start(void) __attribute__((visibility("hidden")));
void pauto_start(void) HIDDEN;
void palign_start(void) HIDDEN;
void pmeas_tick(void) HIDDEN;
void pgpio_start(void) HIDDEN;
void pdeep_start(void) HIDDEN;
void pstop_start(void) HIDDEN;
void pkeep_start(void) HIDDEN;
void pinput_start(void) HIDDEN;
void psafe_start(void) HIDDEN;
int pstop_on(void) HIDDEN;
void pzoom_start(int stop) HIDDEN;
void psave_start(void) HIDDEN;
void pcrash_init(void) HIDDEN;
void proll_start(void) HIDDEN;
void pgen_start(void) HIDDEN;
void pcol_start(void) HIDDEN;
#include "pcover.h"
#include "pcopy.h"
void psmooth_tick(const void *plot) HIDDEN;
void pmath_start(int cover) HIDDEN;
void pmath_tick(void) HIDDEN;
int pcover_jumps(void) HIDDEN;
#include "phook_ui.h"
void menuext_tick(void) __attribute__((visibility("hidden")));

/* phook_ui.h: work for the thread of phoenix's windows */
static volatile unsigned g_ui_due;
static volatile int g_ui_runs;

HIDDEN int phook_ui(unsigned what)
{
    if (!g_ui_runs) return 0;
    __sync_fetch_and_or(&g_ui_due, what);
    return 1;
}

/* libanolis's event loop calls this in every round (10 ms), with the event
 * lock held, between two events: nothing is being painted then */
void util_timer_manager_run(void)
{
    static void (*real)(void);
    if (!real) real = (void (*)(void))real_fn("libanolis", "util_timer_manager_run");
    if (real) real();
    if (!g_exe_phoenix) return;
    g_ui_runs = 1;
    if (!g_ui_due) return;
    unsigned due = __sync_fetch_and_and(&g_ui_due, 0);
    if (due & UI_MENUS) menuext_ui();
    if (due & UI_FRAME) pui_frame();
    if (due & UI_SECOND) pui_tick();
}

int anolis_wave_plot_backgroud(void *plot)
{
    static plot_bg_t real;
    if (!real) real = (plot_bg_t)real_fn("libanolis", "anolis_wave_plot_backgroud");
    if (g_phoenix) pscpi_start();              /* SCPI for dsomod web (pscpi.c), once */
    if (g_phoenix) ptrig_start();              /* the trigger level on V/div steps (ptrig.c), once */
    if (g_phoenix) pmeas_start();              /* time measurements between the samples (pmeas.c), once */
    if (g_phoenix) palign_start();             /* the trace still at the trigger (palign.c), once */
    if (g_phoenix) pgpio_start();              /* the FPGA's and the USB pin, the short way (pgpio.c), once */
    if (g_phoenix) pdeep_start();              /* whole records for the spectrum (pdeep.c), once */
    if (g_phoenix) pstop_start();              /* Stop holds the record (pstop.c), once */
    if (g_phoenix) pzoom_start(pstop_on());    /* Zoom of a stopped record out of the memory (pzoom.c), once */
    if (g_phoenix) psave_start();              /* pictures and CSV files without the wait (psave.c), once */
    if (g_phoenix) psafe_start();              /* a calibration given up, a damaged setup file (psafe.c), once */
    if (g_phoenix) proll_start();              /* the receiver's stream without gaps (proll.c), once */
    if (g_phoenix) pgen_start();               /* its sound out of the generator (pgen.c), once */
    if (g_phoenix) pcol_start();               /* the traces' pixels in integers (pcol.c), once */
    if (g_phoenix) pcover_start();             /* no work for covered pictures (pcover.c), once */
    if (g_phoenix) { pmath_start(pcover_jumps()); pmath_tick(); }      /* Math and the FFT in integers (pmath.c) */
    if (g_phoenix) pcopy_start();              /* only what changed is copied (pcopy.c), once */
    if (g_phoenix) ppace_start();              /* even frames (ppace.c), once */
    if (g_phoenix) pkeep_start();              /* Roll and Scan keep their samples (pkeep.c), once */
    if (g_phoenix) pinput_start();             /* no waits for inputs that did not change (pinput.c), once */
    if (g_phoenix) pauto_start();              /* Auto with two signals (pauto.c), once */
    if (g_exe_phoenix) menuext_tick();         /* the watchdog's message (menuext.c) */
    if (g_phoenix) pmeas_tick();               /* the measurement boxes have their values (pmeas.c) */
    if (plot && g_phoenix) theme_tick();       /* theme.conf's live settings */
    int cover = pcover_frame(plot);
    pcopy_frame(plot);
    if (pcopy_light()) { psmooth_tick(plot); return 0; }       /* the background is in the frame (pcopy.c) */
    if (g_phoenix) psmooth_tick(plot);         /* the channels' smoothing (psmooth.c) */
    if (cover == COVER_ALL) return 0;          /* the spectrum screen takes every pixel */
    if (plot && g_phoenix && !theme_bg(plot) && g_bg_set) {
        uint16_t *pix = *(uint16_t **)((char *)plot + PLOT_BG_PIX);
        int w = *(int *)((char *)plot + PLOT_W), h = *(int *)((char *)plot + PLOT_H);
        uint16_t bg = (uint16_t)((g_bg >> 8 & 0xf800) | (g_bg >> 5 & 0x07e0) | (g_bg >> 3 & 0x001f));
        /* The picture holds the grid too; libanolis redraws it on black
         * when the grid changes. A sparse look for black pixels finds a new
         * picture; then all of its black pixels are painted. */
        if (pix && bg && w > 0 && h > 0 && w <= 2048 && h <= 2048) {
            int n = w * h, black = 0;
            for (int i = 0; i < n && !black; i += 61) black = !pix[i];
            if (black) for (int i = 0; i < n; i++) if (!pix[i]) pix[i] = bg;
        }
    }
    if (pcopy_back(plot)) return 0;
    return real ? real(plot) : -1;
}

/* returns { int fd; void *addr; uint32_t len; } of a MAP_PRIVATE mapping */
typedef uint32_t *(*mmap_create_t)(const char *, unsigned, unsigned);
uint32_t *anolis_mmap_create(const char *path, unsigned off, unsigned len)
{
    static mmap_create_t real;
    if (!real) real = (mmap_create_t)real_fn("libanolis", "anolis_mmap_create");
    if (!real) return NULL;
    uint32_t *m = real(path, off, len);
    if (m && g_phoenix && (g_chn_set || theme_on()) && !off && path && s_ends(path, "res_drawable.bin") &&
        m[1] && m[1] != (uint32_t)(uintptr_t)MAP_FAILED && !(m[1] & 0xfff))
        recolor_bin((uint8_t *)(uintptr_t)m[1], m[2]);
    return m;
}

/* the names of the pictures phoenix loaded from files (res/drawable/NAME.ico),
 * so the presentation layer (pui.c) knows which icon is drawn where */
#define PIC_NAMES 512
static struct { const void *pic; char name[28]; } g_pic_names[PIC_NAMES];
static int g_npic;

static void name_pic(const void *pic, const char *nm)
{
    int i = 0;
    while (i < g_npic && g_pic_names[i].pic != pic) i++;
    if (i == g_npic) {
        if (g_npic == PIC_NAMES) return;
        g_npic++;
    }
    g_pic_names[i].pic = pic;
    int n = 0;
    for (; nm[n] && n < 27; n++) g_pic_names[i].name[n] = nm[n];
    g_pic_names[i].name[n] = 0;
}

__attribute__((visibility("hidden"))) const char *phook_pic_name(const void *pic)
{
    for (int i = 0; pic && i < g_npic; i++) if (g_pic_names[i].pic == pic) return g_pic_names[i].name;
    return NULL;
}

/* returns { int type; uint32_t w, h; BGRA pixels[w*h]; } */
typedef uint32_t *(*pic_create_t)(const char *);
uint32_t *anolis_picture_create_with_file(const char *path)
{
    static pic_create_t real;
    if (!real) real = (pic_create_t)real_fn("libanolis", "anolis_picture_create_with_file");
    if (!real) return NULL;
    uint32_t *pic = real(path);
    int c = pic && g_phoenix && g_chn_set && path ? icon_chn(path) : -1;
    if (c >= 0 && (g_chn_set >> c & 1) && pic[1] <= 2048 && pic[2] <= 2048)
        recolor((uint8_t *)(pic + 3), pic[1] * pic[2], (unsigned)c);
    if (pic && g_phoenix && path) {
        char nm[48];                           /* ".../NAME.ico" -> NAME */
        const char *b = path;
        for (const char *p = path; *p; p++) if (*p == '/') b = p + 1;
        int n = 0;
        while (b[n] && b[n] != '.' && n < 47) { nm[n] = b[n]; n++; }
        nm[n] = 0;
        name_pic(pic, nm);
        if (theme_on() && pic[1] <= 2048 && pic[2] <= 2048) theme_picture(nm, (uint8_t *)(pic + 3), pic[1], pic[2]);
    }
    return pic;
}

/* a resource key -> its name: the key is a string (the picture's name);
 * it is copied through process_vm_readv, so a key that is not a readable
 * string gives 0 */
static int key_name(const void *key, char nm[28])
{
    if (!key) return 0;
    for (int at = 0; at < 27; at += 9) {
        struct iovec l = { nm + at, 9 }, r = { (char *)key + at, 9 };
        if (at + 9 > 27) l.iov_len = r.iov_len = 27 - at;
        if (syscall(SYS_process_vm_readv, (int)syscall(SYS_getpid), &l, 1, &r, 1, 0) != (long)l.iov_len) return 0;
        for (int i = at; i < at + (int)l.iov_len; i++) {
            if (!nm[i]) return i > 0;
            if (nm[i] <= ' ' || nm[i] >= 127) return 0;
        }
    }
    return 0;
}

/* pictures from res_drawable.bin (status badges, widget backgrounds) */
typedef void *(*pic_res_t)(const void *);
void *anolis_picture_create_with_res(const void *key)
{
    static pic_res_t real;
    if (!real) real = (pic_res_t)real_fn("libanolis", "anolis_picture_create_with_res");
    if (!real) return NULL;
    void *pic = real(key);
    char nm[28];
    if (pic && g_phoenix && key_name(key, nm)) name_pic(pic, nm);
    return pic;
}

/* The window builder copies some of them itself (the H, D, T letters):
 * remember where each named drawable is ({ w, h, BGRA[w * h] } in the
 * mapped res_drawable.bin), so phook_pic_identify() can find such a copy
 * by its pixels. */
#define RES_SEEN 256
static struct { const uint32_t *d; char name[28]; } g_res[RES_SEEN];
static int g_nres;

typedef const uint32_t *(*get_drawable_t)(void *, const void *);
const uint32_t *anolis_res_default_get_drawable(void *res, const void *key)
{
    static get_drawable_t real;
    if (!real) real = (get_drawable_t)real_fn("libanolis", "anolis_res_default_get_drawable");
    if (!real) return NULL;
    const uint32_t *d = real(res, key);
    char nm[28];
    if (d && g_phoenix && key_name(key, nm)) res_remember(d, nm);
    return d;
}

static void res_remember(const uint32_t *d, const char *name)
{
    int i = 0;
    while (i < g_nres && g_res[i].d != d) i++;
    if (i < g_nres || g_nres == RES_SEEN) return;
    g_res[g_nres].d = d;
    int n = 0;
    for (; name[n] && n < 27; n++) g_res[g_nres].name[n] = name[n];
    g_res[g_nres].name[n] = 0;
    g_nres++;
}

/* the name of a picture: one phoenix loaded by name, or a copy of a
 * drawable seen above (compared once; "" when unknown) */
__attribute__((visibility("hidden"))) const char *phook_pic_identify(const void *pic)
{
    static const void *unknown[64];          /* compared already, no match */
    static unsigned nunknown;
    const char *nm = phook_pic_name(pic);
    if (nm || !pic) return nm;
    for (int i = 0; i < 64; i++) if (unknown[i] == pic) return NULL;
    const uint32_t *p = pic;
    if (p[0] == 1 && p[1] <= 256 && p[2] <= 256)
        for (int i = 0; i < g_nres; i++) {
            const uint32_t *d = g_res[i].d;
            if (d[0] == p[1] && d[1] == p[2] && !memcmp(d + 2, p + 3, (size_t)d[0] * d[1] * 4)) {
                name_pic(pic, g_res[i].name);
                return g_res[i].name;
            }
        }
    unknown[nunknown++ & 63] = pic;
    return NULL;
}

/* ------------------------------------------------------------ init */
/* phoenix prints what is left of its makers' tests (a line for each step of a
 * cursor, for one). After a boot that goes to the serial console, 0.09 ms a
 * character, and phoenix waits for it when the console's buffer is full. dsomod
 * restarts phoenix without it, and so it is after a boot now. What goes to
 * stderr (glibc's last words) stays, and so does a phoenix started by hand in a
 * terminal, and safe mode. */
static void quiet(void)
{
    char to[32];
    int n = syscall(SYS_readlink, "/proc/self/fd/1", to, sizeof to - 1);
    to[n > 0 ? n : 0] = 0;
    if (!s_eq(to, "/dev/console")) { phook_report("console", "off", "phoenix's output does not go to the console"); return; }
    int fd = syscall(SYS_open, "/dev/null", O_WRONLY | O_CLOEXEC);
    int ok = fd >= 0 && syscall(SYS_dup2, fd, 1) == 1;
    if (fd >= 0) syscall(SYS_close, fd);
    phook_report("console", ok ? "on" : "failed", ok ? "phoenix's test output is kept off the serial console" : "no /dev/null");
}

__attribute__((constructor)) static void phook_init(void)
{
    char exe[64];
    int n = syscall(SYS_readlink, "/proc/self/exe", exe, sizeof exe - 1);
    if (n <= 0) return;
    exe[n] = 0;
    if (!s_eq(exe, PHOENIX_EXE)) return;       /* children of phoenix inherit LD_PRELOAD */
    g_exe_phoenix = 1;
    /* safe mode: the dsomod watchdog saw phoenix die right after starting it,
     * twice; only the keypad fixes (nograb.c, pkey.c) stay */
    pcrash_init();                             /* pcrash.c: a record of a crash */
    int safe = syscall(SYS_access, SAFE_MODE_FILE, 0) == 0;
    report_start(safe);
    if (safe) return;
    g_phoenix = 1;
    quiet();
    theme_init();                              /* ptheme.c: theme.conf, the theme file */
    pkey_init();                               /* pkey.c: the settings saved after a key */
    load_colors();
    if (g_chn_set) patch_chn_color();
    else phook_report("chn_colors", "off", "no channel colour in the theme or colors.conf");
}
