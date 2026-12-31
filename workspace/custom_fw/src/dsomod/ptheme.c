/* ptheme.c - nograb.so: dsomod display themes inside phoenix.
 *
 * Settings: /etc/dsomod/theme.conf (THEME= WAVE= GRID= PERF= ENGINE=),
 * written by "dsomod theme", the Display menu items and the web page. THEME
 * names a file NAME.theme in /etc/dsomod/themes or /usr/share/dsomod/themes
 * (docs/THEME_SPECIFICATION.md). The theme is read when phoenix starts;
 * WAVE, GRID, PERF and ENGINE are read again about once a second, so they
 * change live. Nothing here changes what phoenix measures, acquires or stores: only
 * colours and pixels of what it has already drawn.
 *
 * Where each part goes in (docs/UI_ARCHITECTURE.md):
 *  - trace / grid / background colours: phook.c (chn_color, set_grid_color)
 *    takes them from theme_color();
 *  - widget colours: libanolis builds its skin from res/skin/def_themes.xml
 *    with util_xml_parser_create() (menuext.c's hook); theme_skin() gives it
 *    a copy in /tmp/dsomod-theme with the theme's colours;
 *  - pictures (menu item backgrounds, state badges, the logo): phook.c's
 *    picture hooks call theme_picture() as they load;
 *  - wave area background and graticule: theme_bg(), from phook.c's
 *    anolis_wave_plot_backgroud() hook, redraws the plot's background
 *    picture (plot + 0xb0, RGB565) once each time libanolis makes a new one;
 *  - the FFT view's dB grid and labels: the grid colour hooks here
 *    (anolis_wave_plot_set_grid_color / _grid / _grid_color);
 *  - trace effects (soft, glow, phosphor) on libanolis's own traces
 *    (renderer stock): theme_fx(), from povl.c's anolis_wave_plot_foregroud()
 *    hook, before phoenix's cursors and panels;
 *  - with the dsomod renderer (ENGINE, the theme's engine key) the drawing
 *    itself is replaced: traces in pwave.c, text in ptext.c, cards, bars and
 *    badges in pui.c (shapes: pdraw.c). theme_wave_params() and theme_ui()
 *    give them the settings and colours; the logo is drawn here.
 * All of it is off in safe mode and when phook.c did not find phoenix
 * 20250418 (it only calls in here when it did).
 */
#define _GNU_SOURCE
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <fcntl.h>
#include <time.h>
#include <unistd.h>
#include <sys/syscall.h>
#include "theme.h"
#include "pdraw.h"
#include "pcover.h"
#include "pcopy.h"
#define DFONTS_IDS_ONLY
#include "dfonts.h"

#define HIDDEN __attribute__((visibility("hidden")))
uint32_t phook_fb(uint32_t rgb) HIDDEN;      /* panel colour -> framebuffer order */
void *phook_real_fn(const char *lib, const char *name) HIDDEN;
int phook_in_phoenix(void) HIDDEN;
void phook_report(const char *name, const char *state, const char *detail) HIDDEN;

#define PLOT_PIX 0xac                          /* uint16_t *: the frame */
#define PLOT_BG  0xb0                          /* uint16_t *: background picture */
#define PLOT_W   0x9c
#define PLOT_H   0xa0
#define SKIN_OUT_DIR "/tmp/dsomod-theme"
#define SKIN_OUT     SKIN_OUT_DIR "/def_themes.xml"

typedef struct {
    int on;                    /* a theme file other than stock was loaded */
    char name[32];
    uint32_t c[TC_N];          /* framebuffer order 0xRRGGBB */
    uint32_t set;              /* bit k: c[k] given */
    int grid, wave, palette, glow, decay, logo;
    int engine, width;         /* EN_*; line width, pixels * 256 */
    int ui, radius;            /* UI_*; card corner radius */
    int panels, icons;         /* PN_*, IC_* */
    int card_tint, scanlines;  /* 0..100 */
    uint32_t lanes[THEME_LANES];   /* lane_colors, framebuffer order */
    int nlanes, lane_h;        /* how many given; lane_height */
} theme_t;
static theme_t T;
static int g_grid = GS_STOCK, g_wave = WV_CLASSIC, g_perf = PF_BALANCED, g_engine = EN_STOCK;
static uint32_t g_gen = 1;     /* bumped when a live setting changes */
static uint32_t g_grid_ref = 0x808080;   /* the grid colour libanolis draws with */
static int g_white_grid;       /* phook.c set it to white for us */

/* ------------------------------------------------------------- helpers */
static long long now_us(void)
{
    struct timespec t;
    if (syscall(SYS_clock_gettime, CLOCK_MONOTONIC, &t)) return 0;
    return (long long)t.tv_sec * 1000000LL + t.tv_nsec / 1000;
}

static int read_file(const char *path, char *buf, int max)
{
    int fd = syscall(SYS_open, path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    int n = 0, r;
    while (n < max - 1 && (r = syscall(SYS_read, fd, buf + n, max - 1 - n)) > 0) n += r;
    syscall(SYS_close, fd);
    buf[n] = 0;
    return n;
}

static char *trim(char *s)
{
    while (*s == ' ' || *s == '\t') s++;
    char *e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '"')) *--e = 0;
    if (*s == '"') s++;
    return s;
}

static int pick(const char *v, const char *const *names, int n)
{
    for (int i = 0; i < n; i++) if (!strcasecmp(v, names[i])) return i;
    return -1;
}

static int hex6(const char *s, uint32_t *out)
{
    uint32_t v = 0;
    if (*s == '#') s++;
    for (int n = 0; n < 6; n++, s++) {
        int d = *s >= '0' && *s <= '9' ? *s - '0' : *s >= 'a' && *s <= 'f' ? *s - 'a' + 10 :
                *s >= 'A' && *s <= 'F' ? *s - 'A' + 10 : -1;
        if (d < 0) return -1;
        v = v << 4 | (uint32_t)d;
    }
    if (*s && *s != ' ' && *s != '\t' && *s != '#') return -1;
    *out = v;
    return 0;
}

static int valid_name(const char *s)
{
    int n = 0;
    for (; s[n]; n++)
        if (!((s[n] >= 'a' && s[n] <= 'z') || (s[n] >= '0' && s[n] <= '9') || s[n] == '-' || s[n] == '_'))
            return 0;
    return n > 0 && n < 32;
}

/* calls fn(key, value) for each "key = value" / "KEY=value" line */
static void each_kv(char *buf, void (*fn)(const char *, char *))
{
    for (char *l = buf; *l; ) {
        char *e = l;
        while (*e && *e != '\n') e++;
        char save = *e; *e = 0;
        char *eq = strchr(l, '=');
        char *k = trim(l);
        if (eq && *k && *k != '#') {
            *eq = 0;
            fn(trim(k), trim(eq + 1));
        }
        *e = save;
        l = *e ? e + 1 : e;
    }
}

/* /tmp/dsomod-theme/log: at most 40 lines of what happened */
static void tlog(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void tlog(const char *fmt, ...)
{
    static int n;
    if (n >= 120) return;
    n++;
    char b[160];
    va_list ap;
    va_start(ap, fmt);
    int l = vsnprintf(b, sizeof b - 1, fmt, ap);
    va_end(ap);
    if (l < 0) return;
    if (l > (int)sizeof b - 2) l = sizeof b - 2;
    b[l++] = '\n';
    syscall(SYS_mkdir, SKIN_OUT_DIR, 0755);
    int fd = syscall(SYS_open, SKIN_OUT_DIR "/log", O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    if (fd < 0) return;
    syscall(SYS_write, fd, b, l);
    syscall(SYS_close, fd);
}

/* ------------------------------------------------------------ RGB565 */
static inline uint16_t to565(uint32_t c)
{
    return (uint16_t)((c >> 8 & 0xf800) | (c >> 5 & 0x07e0) | (c >> 3 & 0x001f));
}

static inline uint16_t mix565(uint16_t a, uint16_t b, unsigned t)   /* t 0..256 */
{
    uint32_t ra = a >> 11, ga = a >> 5 & 63, ba = a & 31;
    uint32_t rb = b >> 11, gb = b >> 5 & 63, bb = b & 31;
    uint32_t r = ra + (((int)(rb - ra) * (int)t) >> 8);
    uint32_t g = ga + (((int)(gb - ga) * (int)t) >> 8);
    uint32_t bl = ba + (((int)(bb - ba) * (int)t) >> 8);
    return (uint16_t)(r << 11 | g << 5 | bl);
}

static uint32_t mix888(uint32_t a, uint32_t b, unsigned t)            /* t 0..256 */
{
    uint32_t o = 0;
    for (int s = 0; s < 24; s += 8) {
        int ca = a >> s & 255, cb = b >> s & 255;
        o |= (uint32_t)(ca + ((cb - ca) * (int)t >> 8)) << s;
    }
    return o;
}

static inline unsigned lum565(uint16_t v)          /* 0..255, the largest channel */
{
    unsigned r = (v >> 11) << 3, g = (v >> 5 & 63) << 2, b = (v & 31) << 3;
    unsigned m = r > g ? r : g;
    return m > b ? m : b;
}

/* ------------------------------------------------------------- loading */
static void theme_kv(const char *k, char *v)
{
    for (int i = 0; i < TC_N; i++)
        if (!strcasecmp(k, THEME_COLOR_KEYS[i])) {
            uint32_t c;
            if (!hex6(v, &c)) { T.c[i] = phook_fb(c); T.set |= 1u << i; }
            return;
        }
    int n;
    if (!strcasecmp(k, "name")) snprintf(T.name, sizeof T.name, "%s", v);
    else if (!strcasecmp(k, "grid_style")) { if ((n = pick(v, THEME_GRID_STYLES, GS_N)) >= 0) T.grid = n; }
    else if (!strcasecmp(k, "wave")) { if ((n = pick(v, THEME_WAVES, WV_N)) >= 0) T.wave = n; }
    else if (!strcasecmp(k, "palette")) { if ((n = pick(v, THEME_PALETTES, PL_N)) >= 0) T.palette = n; }
    else if (!strcasecmp(k, "logo")) { if ((n = pick(v, THEME_LOGOS, LG_N)) >= 0) T.logo = n; }
    else if (!strcasecmp(k, "glow")) { n = atoi(v); T.glow = n < 0 ? 0 : n > 100 ? 100 : n; }
    else if (!strcasecmp(k, "decay")) { n = atoi(v); T.decay = n < 1 ? 1 : n > 200 ? 200 : n; }
    else if (!strcasecmp(k, "engine")) { if ((n = pick(v, THEME_ENGINES, EN_N)) >= 0) T.engine = n; }
    else if (!strcasecmp(k, "ui")) { if ((n = pick(v, THEME_UIS, UI_N)) >= 0) T.ui = n; }
    else if (!strcasecmp(k, "radius")) { n = atoi(v); T.radius = n < 0 ? 0 : n > 16 ? 16 : n; }
    else if (!strcasecmp(k, "panels")) { if ((n = pick(v, THEME_PANELS, PN_N)) >= 0) T.panels = n; }
    else if (!strcasecmp(k, "icons")) { if ((n = pick(v, THEME_ICONS, IC_N)) >= 0) T.icons = n; }
    else if (!strcasecmp(k, "card_tint")) { n = atoi(v); T.card_tint = n < 0 ? 0 : n > 100 ? 100 : n; }
    else if (!strcasecmp(k, "scanlines")) { n = atoi(v); T.scanlines = n < 0 ? 0 : n > 100 ? 100 : n; }
    else if (!strcasecmp(k, "lane_height")) { n = atoi(v); T.lane_h = n < 0 ? 0 : n > 50 ? 50 : n; }
    else if (!strcasecmp(k, "lane_colors")) {
        uint32_t lc[THEME_LANES];
        if ((n = theme_parse_colors(v, lc, THEME_LANES)) > 0) {
            for (int i = 0; i < n; i++) T.lanes[i] = phook_fb(lc[i]);
            T.nlanes = n;
        }
    }
    else if (!strcasecmp(k, "line_width")) {
        /* "1.6": pixels with one or two decimals */
        int ip = atoi(v), fp = 0;
        const char *d = strchr(v, '.');
        if (d && d[1] >= '0' && d[1] <= '9') { fp = (d[1] - '0') * 10; if (d[2] >= '0' && d[2] <= '9') fp += d[2] - '0'; }
        n = ip * 256 + fp * 256 / 100;
        T.width = n < THEME_WIDTH_MIN ? THEME_WIDTH_MIN : n > THEME_WIDTH_MAX ? THEME_WIDTH_MAX : n;
    }
}

static char g_conf_theme[32];
static int g_conf_wave = -1, g_conf_grid = -1, g_conf_perf = -1, g_conf_engine = -1, g_conf_pace = -1;
static volatile int g_pace = PC_SMOOTH;
HIDDEN int theme_pace(void) { return g_pace; }    /* ppace.c */
static int g_conf_readout, g_conf_fps;
static volatile int g_readout, g_fps;
HIDDEN int theme_readout(void);
int theme_readout(void) { return g_readout; }           /* pcover.c: ms, 0 = every picture */
HIDDEN int theme_fps(void);
int theme_fps(void) { return g_fps; }                   /* ppace.c */

static void conf_kv(const char *k, char *v)
{
    if (!strcmp(k, "THEME")) snprintf(g_conf_theme, sizeof g_conf_theme, "%s", v);
    else if (!strcmp(k, "WAVE")) g_conf_wave = pick(v, THEME_WAVES, WV_N);
    else if (!strcmp(k, "GRID")) g_conf_grid = pick(v, THEME_GRID_STYLES, GS_N);
    else if (!strcmp(k, "PERF")) g_conf_perf = pick(v, THEME_PERFS, PF_N);
    else if (!strcmp(k, "ENGINE")) g_conf_engine = pick(v, THEME_ENGINES, EN_N);
    else if (!strcmp(k, "PACE")) g_conf_pace = pick(v, THEME_PACES, PC_N);
    else if (!strcmp(k, "READOUT")) g_conf_readout = pick(v, THEME_READOUTS, RO_N);
    else if (!strcmp(k, "FPS")) g_conf_fps = !strcmp(v, "on");
}

static char g_conf_last[512];

/* theme.conf -> live settings; 1 if they changed */
static int read_conf(void)
{
    char buf[512];
    if (read_file(THEME_CONF, buf, sizeof buf) < 0) buf[0] = 0;
    if (!strcmp(buf, g_conf_last)) return 0;
    memcpy(g_conf_last, buf, sizeof buf);
    g_conf_theme[0] = 0;
    g_conf_wave = g_conf_grid = g_conf_perf = g_conf_engine = g_conf_pace = g_conf_readout = -1;
    g_conf_fps = 0;
    each_kv(buf, conf_kv);
    g_readout = atoi(THEME_READOUTS[g_conf_readout >= 0 ? g_conf_readout : RO_DEFAULT]);
    g_fps = g_conf_fps;
    g_pace = g_conf_pace >= 0 ? g_conf_pace : PC_SMOOTH;
    int grid = g_conf_grid >= 0 ? g_conf_grid : T.on ? T.grid : GS_STOCK;
    int wave = g_conf_wave >= 0 ? g_conf_wave : T.on ? T.wave : WV_CLASSIC;
    int perf = g_conf_perf >= 0 ? g_conf_perf : PF_BALANCED;
    int engine = g_conf_engine >= 0 ? g_conf_engine : T.on ? T.engine : EN_STOCK;
    if (grid == g_grid && wave == g_wave && perf == g_perf && engine == g_engine) return 0;
    g_grid = grid; g_wave = wave; g_perf = perf; g_engine = engine;
    g_gen++;
    return 1;
}

HIDDEN void theme_init(void)
{
    syscall(SYS_unlink, SKIN_OUT_DIR "/log");
    memset(&T, 0, sizeof T);
    T.glow = 55; T.decay = 24; T.grid = GS_STOCK; T.wave = WV_CLASSIC;
    T.engine = EN_DSOMOD; T.width = 384;
    T.ui = UI_CARDS; T.radius = 8;
    read_conf();
    const char *nm = g_conf_theme;
    if (valid_name(nm) && strcmp(nm, THEME_STOCK)) {
        static char buf[4096];
        char path[96];
        snprintf(path, sizeof path, THEME_DIR_LOCAL "/%s.theme", nm);
        int n = read_file(path, buf, sizeof buf);
        if (n < 0) {
            snprintf(path, sizeof path, THEME_DIR_STOCK "/%s.theme", nm);
            n = read_file(path, buf, sizeof buf);
        }
        if (n > 0) {
            each_kv(buf, theme_kv);
            T.on = 1;
            if (!T.name[0]) snprintf(T.name, sizeof T.name, "%s", nm);
        }
        tlog("theme %s: %s, colours %05x", nm, n > 0 ? path : "no file", (unsigned)T.set);
        char d[80];
        snprintf(d, sizeof d, n > 0 ? "%s" : "%s: no theme file, stock look", nm);
        phook_report("theme", n > 0 ? "on" : "off", d);
    } else phook_report("theme", "off", "stock look");
    g_conf_last[0] = 1;                         /* make read_conf apply the theme's defaults */
    g_grid = -1;
    read_conf();
}

HIDDEN int theme_on(void) { return T.on; }

/* the trace renderer's settings (pwave.c, each frame) */
HIDDEN void theme_wave_params(wave_params_t *p)
{
    p->engine = g_engine == EN_DSOMOD;
    p->style = g_wave;
    p->width_q8 = T.width ? T.width : 384;
    p->glow = T.on ? T.glow : 55;
    p->palette = T.on ? T.palette : PL_MONO;
    p->decay_ms = (long)(T.on ? T.decay : 24) * 100;
    p->perf = g_perf;
}

/* the presentation layer's settings (pui.c, when phoenix repaints a
 * widget); colours the theme leaves out get Neon Lab's */
HIDDEN void theme_ui(ui_params_t *u)
{
    static const uint32_t def[TC_N] = {
        0x0B1020, 0x0F1830, 0x080C18, 0x19243B, 0x2A3A5C, 0xD8E6F5, 0x0B1020, 0xD8E6F5,
        0x7C8DA8, 0x293950, 0x3E5478, 0xFFE363, 0x38E5FF, 0xFF70CC, 0x48EFA1, 0xFF5C7A, 0x9B8CFF,
    };
    u->on = T.on && g_engine == EN_DSOMOD && T.ui == UI_CARDS;
    u->radius = T.radius;
    for (int k = 0; k < TC_N; k++) u->c[k] = T.set >> k & 1 ? T.c[k] : phook_fb(def[k]);
    u->panels = T.panels;
    u->icons = T.icons;
    u->card_tint = T.card_tint;
}

/* the logic lanes' look (theme.h; pla.c), framebuffer order */
static void lane_bands(int *pitch, int *top);
HIDDEN void theme_lanes(theme_lanes_t *l)
{
    ui_params_t u;
    theme_ui(&u);
    memset(l, 0, sizeof *l);
    l->on = T.on;
    theme_lanes_fill(l, u.c, T.set, T.lanes, T.nlanes, T.lane_h);
    if (T.on && g_grid == GS_LANES) lane_bands(&l->pitch, &l->top);
}

/* a theme colour (or a colors.conf one) in framebuffer order; 0 if neither
 * sets it */
HIDDEN int theme_color(int k, uint32_t *fb)
{
    if (k < 0 || k >= TC_N || !(T.set >> k & 1)) return 0;
    *fb = T.c[k];
    return 1;
}

/* colors.conf (phook.c) wins over the theme: CH1 CH2 MATH GRID BG */
HIDDEN void theme_override(int k, uint32_t fb)
{
    if (k < 0 || k >= TC_N) return;
    T.c[k] = fb;
    T.set |= 1u << k;
    if (k == TC_BG) T.set &= ~(1u << TC_BG2);   /* a plain background then */
}

/* does the wave area background picture need redrawing by us? phook.c then
 * sets libanolis's grid colour to white, so the picture's grey levels say how
 * bright phoenix wants the graticule (Display > Graticule) */
HIDDEN int theme_wants_bg(void) { return T.on || g_grid != GS_STOCK; }
HIDDEN void theme_grid_ref(uint32_t fb, int white) { g_grid_ref = fb; g_white_grid = white; }

/* ----------------------------------------------------------- the skin */
/* stock colour (as in the file) -> theme colour key, -1 = keep */
static int skin_map(int fg, uint32_t v)
{
    if (!fg) switch (v) {
        case 0x000000: return TC_SCREEN;
        case 0x202020: case 0x232323: return TC_PANEL;
        case 0x4b4e53: case 0x999999: return TC_PANEL_HI;
        case 0xffffff: return TC_FIELD;
        case 0xffff00: return TC_ACCENT;
    } else switch (v) {
        case 0xffffff: return TC_TEXT;
        case 0x000000: case 0x262626: return TC_FIELD_TEXT;
        case 0x7f7f7f: case 0x6d6d6d: case 0x808080: return TC_TEXT_DIM;
        case 0x0000ff: case 0x2095bb: return TC_ACCENT;
    }
    return -1;
}

/* res/skin/def_themes.xml -> a copy with the theme's colours, or NULL;
 * the scope screen's layout -> pui.c's compact copy */
const char *pui_layout(const char *path) HIDDEN;
HIDDEN const char *theme_skin(const char *path)
{
    const char *lay = pui_layout(path);
    if (lay) return lay;
    static int made;                           /* 1 made, -1 failed */
    size_t pl = path ? strlen(path) : 0;
    if (!T.on || pl < 19 || strcmp(path + pl - 19, "skin/def_themes.xml")) return NULL;
    if (made) return made > 0 ? SKIN_OUT : NULL;
    made = -1;
    static char src[32768];
    int n = read_file(path, src, sizeof src);
    if (n <= 0 || n >= (int)sizeof src - 1) return NULL;
    syscall(SYS_mkdir, SKIN_OUT_DIR, 0755);
    FILE *f = fopen(SKIN_OUT_DIR "/.def_themes.tmp", "we");
    if (!f) return NULL;
    for (const char *s = src; *s; ) {
        const char *q = strstr(s, "Color=\"");
        if (!q) { fputs(s, f); break; }
        int fg = q - s >= 2 && q[-2] == 'F' && q[-1] == 'g';
        int bg = q - s >= 2 && q[-2] == 'B' && q[-1] == 'g';
        int border = q - s >= 6 && !strncmp(q - 6, "Border", 6);
        fwrite(s, 1, (size_t)(q - s) + 7, f);
        s = q + 7;
        char *end;
        unsigned long v = strtoul(s, &end, 10);
        if (*end != '"' || end == s) continue;
        int k = border ? TC_SCREEN : (fg || bg) ? skin_map(fg, (uint32_t)v) : -1;
        if (border && v) k = -1;
        if (k >= 0 && (T.set >> k & 1)) {
            /* the file holds panel colours: libanolis swaps red and blue as
             * it reads them (seen with DSOMOD theme debug) */
            fprintf(f, "%lu", (unsigned long)phook_fb(T.c[k]));
            s = end;
        }
    }
    if (fclose(f) || rename(SKIN_OUT_DIR "/.def_themes.tmp", SKIN_OUT)) return NULL;
    made = 1;
    return SKIN_OUT;
}

/* ------------------------------------------------------------- pictures */
enum { R_PANEL = 1, R_RUN, R_STOP, R_ACCENT, R_LOGO, R_TEXT };
static const struct { const char *name; uint8_t rule; } PICS[] = {
    { "menu_item_focus_bg", R_PANEL }, { "menu_item_normal_bg", R_PANEL },
    { "menu_item_radio_focus_bg", R_PANEL }, { "menu_item_radio_normal_bg", R_PANEL },
    { "menu_child_button_bg", R_PANEL }, { "menu_choose_button_bg", R_PANEL },
    { "menuitem_background_focus", R_PANEL }, { "item_background_pressed", R_PANEL },
    { "item_bg_normal", R_PANEL }, { "item_bg_forbid", R_PANEL },
    { "title_bar_normal_bg", R_PANEL }, { "dialog_bg", R_PANEL }, { "dialog_title_bg", R_PANEL },
    { "background", R_PANEL }, { "ch1_off", R_PANEL }, { "ch2_off", R_PANEL },
    { "gen_off", R_PANEL }, { "burst_off", R_PANEL }, { "toggle_btn_off", R_PANEL },
    { "file_sel_active", R_PANEL }, { "file_sel_focus", R_PANEL },
    { "au", R_RUN }, { "nomal", R_RUN }, { "sigle", R_RUN }, { "ready", R_RUN },
    { "roll", R_RUN }, { "arm", R_RUN }, { "arm1", R_RUN }, { "TD", R_RUN },
    { "stop", R_STOP },
    { "H", R_ACCENT }, { "D", R_ACCENT }, { "T", R_ACCENT }, { "W", R_ACCENT },
    /* the trigger's marks on the wave area: position (and off-screen arrows),
     * level arrow; the cursors' marks in the text colour (theme_marks()) */
    { "time_arrow", R_ACCENT }, { "time_arrow_left", R_ACCENT }, { "time_arrow_right", R_ACCENT },
    { "trig_arrow", R_ACCENT },
    { "voltage1", R_TEXT }, { "voltage2", R_TEXT }, { "time1", R_TEXT }, { "time2", R_TEXT },
    { "logo", R_LOGO }, { "logo_ODM", R_LOGO },
};
#define N_PICS ((int)(sizeof PICS / sizeof PICS[0]))

/* names phook.c looks for in res_drawable.bin */
HIDDEN const char *theme_picture_name(int i)
{
    return T.on && i >= 0 && i < N_PICS ? PICS[i].name : NULL;
}

static int rule_of(const char *name)
{
    for (int i = 0; i < N_PICS; i++) if (!strcmp(PICS[i].name, name)) return PICS[i].rule;
    return 0;
}

/* grey level 0..255 -> panel (0), panel_hi (102, the stock item grey), field (255) */
static uint32_t ramp(unsigned l)
{
    uint32_t a = T.set >> TC_PANEL & 1 ? T.c[TC_PANEL] : 0x202020;
    uint32_t b = T.set >> TC_PANEL_HI & 1 ? T.c[TC_PANEL_HI] : 0x666666;
    uint32_t c = T.set >> TC_FIELD & 1 ? T.c[TC_FIELD] : 0xffffff;
    return l <= 102 ? mix888(a, b, l * 256 / 102) : mix888(b, c, (l - 102) * 256 / 153);
}

/* the dsomod logo: the mark's trace (docs/BRAND.md: a sine that turns into
 * a square wave, from CH2's colour to the accent) and "dsomod" in ptext.c's
 * Inter, "mod" in the accent as in the wordmark; 16 high, its corner at x0, y0 */
HIDDEN int theme_logo(const surf_t *s, int x0, int y0)
{
    if (T.logo != LG_DSOMOD) return 0;
    uint32_t tc = T.set >> TC_TEXT & 1 ? T.c[TC_TEXT] : phook_fb(0xe0e0e0);
    uint32_t ac = T.set >> TC_ACCENT & 1 ? T.c[TC_ACCENT] : phook_fb(0x40c0ff);
    uint32_t c2 = T.set >> TC_CH2 & 1 ? T.c[TC_CH2] : ac;
    int x = x0 + 4;
    /* 22 px wide, 11 high, 2.25 px lines (1/16 pixels), in four pieces that
     * share their end points: the colour changes along it */
    static const int16_t trace[] = { 0, 104, 13, 60, 27, 28, 40, 16, 53, 28, 67, 60, 80, 104, 94, 148, 107, 180,
        120, 192, 134, 180, 147, 148, 160, 104, 160, 16, 264, 16, 264, 192, 352, 192 };
    static const uint8_t from[5] = { 0, 4, 9, 14, 16 };
    for (int k = 0; k < 4; k++)
        pd_poly(s, trace + 2 * from[k], from[k + 1] - from[k] + 1, x, y0 + 2, 36, mix888(c2, ac, (unsigned)k * 85), 256);
    int dw = pd_text(s, DFACE_UI18, "dso", x + 28, y0 + 13, tc);
    pd_text(s, DFACE_UI18, "mod", x + 28 + dw, y0 + 13, ac);
    return 1;
}

/* the same as phoenix's logo picture, w x h */
static void draw_logo(uint8_t *px, uint32_t w, uint32_t h)
{
    memset(px, 0, (size_t)w * h * 4);
    if (w < 64 || h < 18) return;
    /* the bar's colour under it: behind a picture's clear pixels libanolis
     * paints the widget's own colour with red and blue exchanged */
    if (T.set >> TC_SCREEN & 1)
        for (uint32_t i = 0; i < w * h; i++) ((uint32_t *)(void *)px)[i] = 0xff000000u | T.c[TC_SCREEN];
    surf_t s = { (uint32_t *)(void *)px, (int)w, 0, 0, (int)w, (int)h };
    theme_logo(&s, 0, (int)(h - 16) / 2);
}

/* one colour of a picture (A R G B) as the rule paints it */
static uint32_t repaint(uint32_t v, int rule, int key)
{
    unsigned r = v >> 16 & 255, g = v >> 8 & 255, b = v & 255;
    unsigned mx = r > g ? (r > b ? r : b) : (g > b ? g : b);
    unsigned mn = r < g ? (r < b ? r : b) : (g < b ? g : b);
    int grey = mx < 40 || (mx - mn) * 100 < 30 * mx;
    uint32_t c = v;
    if (rule == R_PANEL && grey) c = ramp((r * 77 + g * 151 + b * 28) >> 8);
    else if (!grey && T.set >> key & 1) c = mix888(0, T.c[key], mx + 1);     /* same brightness, theme hue */
    return (v & 0xff000000) | (c & 0xffffff);
}

/* a picture as it loads (BGRA, framebuffer order); name without .ico */
HIDDEN void theme_picture(const char *name, uint8_t *px, uint32_t w, uint32_t h)
{
    if (!T.on || !name || w > 2048 || h > 2048) return;
    int rule = rule_of(name);
    if (!rule) return;
    if (rule == R_LOGO) { if (T.logo == LG_DSOMOD) draw_logo(px, w, h); return; }
    int key = rule == R_RUN ? TC_RUN : rule == R_STOP ? TC_STOP : rule == R_TEXT ? TC_TEXT : TC_ACCENT;
    if (rule != R_PANEL && !(T.set >> key & 1)) return;
    /* phoenix loads a menu's pictures again each time it opens, and they have
     * few colours: each colour is worked out once, then looked up */
    struct { uint32_t from, to; } seen[64];
    memset(seen, 0, sizeof seen);                      /* alpha 0: no colour */
    uint32_t last = 0, out = 0, *p = (uint32_t *)(void *)px;
    for (uint32_t n = w * h; n--; p++) {
        uint32_t v = *p;
        if (v == last) { *p = out; continue; }
        if (!(v >> 24)) continue;
        unsigned k = (v ^ v >> 7 ^ v >> 14) & 63;
        if (seen[k].from != v) { seen[k].from = v; seen[k].to = repaint(v, rule, rule == R_PANEL ? TC_ACCENT : key); }
        last = v; out = seen[k].to;
        *p = out;
    }
}

/* ------------------------------------------------- the background picture */
#define MAXPLOT 4
#define MAXLINES 48
typedef struct {
    void *plot;
    uint16_t *pix;             /* plot + 0xb0 */
    int w, h;
    uint8_t *mask;             /* graticule brightness per pixel, 0 = background */
    uint32_t sig[8];           /* samples of the picture as we left it (pcopy.c) */
    int phase;                 /* the one to look at next */
    uint32_t gen;              /* settings it was drawn with */
    short row[MAXLINES], col[MAXLINES];
    int nrow, ncol, crow, ccol;
    /* effects (main plot only) */
    uint8_t *inten, *chan;
    uint32_t *list;
    uint32_t used;
} pstate_t;
static pstate_t PS[MAXPLOT];
static uint32_t g_used;
static long long g_restyle_us;

/* phoenix makes a new plot for each Zoom: the entry that was used the
 * longest ago is given up for it */
static pstate_t *state_of(void *plot, uint16_t *pix, int w, int h)
{
    pstate_t *free_s = NULL;
    g_used++;
    for (int i = 0; i < MAXPLOT; i++) {
        if (PS[i].plot == plot) {
            if (PS[i].pix != pix || PS[i].w != w || PS[i].h != h) {   /* resized: start over */
                free(PS[i].mask); free(PS[i].inten); free(PS[i].chan); free(PS[i].list);
                memset(&PS[i], 0, sizeof PS[i]);
                PS[i].plot = plot;
            }
            PS[i].pix = pix; PS[i].w = w; PS[i].h = h;
            PS[i].used = g_used;
            return &PS[i];
        }
        if (!free_s || (free_s->plot && (!PS[i].plot || g_used - PS[i].used > g_used - free_s->used))) free_s = &PS[i];
    }
    free(free_s->mask); free(free_s->inten); free(free_s->chan); free(free_s->list);
    memset(free_s, 0, sizeof *free_s);
    free_s->plot = plot; free_s->pix = pix; free_s->w = w; free_s->h = h; free_s->used = g_used;
    return free_s;
}

/* libanolis's picture -> mask; finds the graticule's full lines */
static void capture(pstate_t *s)
{
    int w = s->w, h = s->h, n = w * h;
    if (!s->mask && !(s->mask = malloc((size_t)n))) return;
    unsigned ref = lum565(to565(g_grid_ref));
    if (ref < 16) ref = 255;
    for (int i = 0; i < n; i++) {
        unsigned l = lum565(s->pix[i]) * 255 / ref;
        s->mask[i] = (uint8_t)(l > 255 ? 255 : l);
    }
    /* rows / columns lit over at least a sixth of their length: lines
     * (phoenix's dotted grid included); ticks and dots are shorter */
    s->nrow = s->ncol = 0;
    for (int y = 0; y < h && s->nrow < MAXLINES; y++) {
        int c = 0;
        for (int x = 0; x < w; x++) c += s->mask[y * w + x] != 0;
        if (c >= w / 6 && !(s->nrow && s->row[s->nrow - 1] == y - 1)) s->row[s->nrow++] = (short)y;
    }
    for (int x = 0; x < w && s->ncol < MAXLINES; x++) {
        int c = 0;
        for (int y = 0; y < h; y++) c += s->mask[y * w + x] != 0;
        if (c >= h / 6 && !(s->ncol && s->col[s->ncol - 1] == x - 1)) s->col[s->ncol++] = (short)x;
    }
    s->crow = s->ccol = -1;
    for (int i = 0, best = 1 << 30; i < s->nrow; i++) {
        int d = s->row[i] - h / 2; d = d < 0 ? -d : d;
        if (d < best) { best = d; s->crow = s->row[i]; }
    }
    for (int i = 0, best = 1 << 30; i < s->ncol; i++) {
        int d = s->col[i] - w / 2; d = d < 0 ? -d : d;
        if (d < best) { best = d; s->ccol = s->col[i]; }
    }
    int lit = 0;
    for (int i = 0; i < n; i++) lit += s->mask[i] != 0;
    tlog("capture plot %p %dx%d: %d px lit, %d rows %d cols, centre %d,%d, ref %06x, first px %04x",
         s->plot, w, h, lit, s->nrow, s->ncol, s->ccol, s->crow, (unsigned)g_grid_ref, s->pix[0]);
}

static int near_line(const short *v, int n, int p, int tol)
{
    for (int i = 0; i < n; i++) { int d = v[i] - p; if (d <= tol && d >= -tol) return 1; }
    return 0;
}

/* sub-division positions (fifths of a division) as a bit per pixel */
static void fifths(const short *v, int n, uint8_t *out, int len)
{
    memset(out, 0, (size_t)len);
    for (int i = 0; i + 1 < n; i++)
        for (int k = 1; k < 5; k++) {
            int p = v[i] + (v[i + 1] - v[i]) * k / 5;
            if (p >= 0 && p < len) out[p] = 1;
        }
}

/* a graticule pixel of brightness a (0..255, phoenix's Display > Graticule)
 * over background b: with a theme, phoenix's 60 % (its default) shows the
 * theme's colour g, more goes towards gl (lighter); without one, plain */
static inline uint16_t grid_px(uint16_t b, uint16_t g, uint16_t gl, unsigned a)
{
    if (!T.on) return mix565(b, g, a + 1);
    unsigned k = a * 256 / 153;
    return k <= 256 ? mix565(b, g, k) : mix565(g, gl, k - 256 > 256 ? 256 : k - 256);
}

static void render(pstate_t *s)
{
    long long t0 = now_us();
    int w = s->w, h = s->h, st = g_grid;
    uint32_t bg = T.set >> TC_BG & 1 ? T.c[TC_BG] : 0;
    uint32_t bg2 = T.set >> TC_BG2 & 1 ? T.c[TC_BG2] : bg;
    uint32_t gc = T.set >> TC_GRID & 1 ? T.c[TC_GRID] : g_white_grid ? 0x808080 : g_grid_ref;
    uint32_t ac = T.set >> TC_AXIS & 1 ? T.c[TC_AXIS] : gc;
    if (st == GS_STOCK) st = GS_SOLID;
    uint16_t g565 = to565(gc), a565 = to565(ac);
    uint16_t gl565 = to565(mix888(gc, 0xffffff, 110)), al565 = to565(mix888(ac, 0xffffff, 110));
    static uint8_t frow[2048], fcol[2048];
    int fine = st == GS_FINE || st == GS_MINIMAL || st == GS_AXES || st == GS_CRT;
    unsigned scan = T.on ? (unsigned)T.scanlines * 128 / 100 : 0;   /* up to half dark */
    if (fine) { fifths(s->row, s->nrow, frow, h); fifths(s->col, s->ncol, fcol, w); }
    int r0 = s->nrow ? s->row[0] : -1, r1 = s->nrow ? s->row[s->nrow - 1] : -1;
    int c0 = s->ncol ? s->col[0] : -1, c1 = s->ncol ? s->col[s->ncol - 1] : -1;
    for (int y = 0; y < h; y++) {
        uint32_t rb = mix888(bg, bg2, (unsigned)(y * 256 / (h > 1 ? h - 1 : 1)));
        int lane = 0;
        if (st == GS_LANES) for (int i = 0; i < s->nrow && s->row[i] <= y; i++) lane = i & 1;
        uint16_t brow = to565(lane ? mix888(rb, gc, 40) : rb);
        int on_crow = y == s->crow, edge_row = y == r0 || y == r1;
        uint8_t *m = s->mask + y * w;
        uint16_t *o = s->pix + y * w;
        for (int x = 0; x < w; x++) {
            unsigned a = m[x];
            uint16_t b = brow;
            if (st == GS_CRT) {                 /* darker towards the corners */
                int dx = 2 * x - w, dy = 2 * y - h;
                unsigned d = (unsigned)((dx < 0 ? -dx : dx) * 128 / w + (dy < 0 ? -dy : dy) * 128 / h);
                b = mix565(brow, 0, d > 256 ? 120 : d * 120 / 256);
                a = a * 3 / 4;
            }
            int on_ccol = x == s->ccol;
            if (a) switch (st) {
                case GS_DOTTED: {
                    int hz = (x > 0 && m[x - 1]) || (x + 1 < w && m[x + 1]);
                    int vt = (y > 0 && m[x - w]) || (y + 1 < h && m[x + w]);
                    if (hz && vt) break;
                    if ((hz && x % 4) || (vt && y % 4)) a = 0;
                    break;
                }
                case GS_MINIMAL:
                    if (!on_crow && !on_ccol && !edge_row && x != c0 && x != c1) a = 0;
                    break;
                case GS_AXES:
                    if (!on_crow && !on_ccol) a = 0;
                    break;
                case GS_HIDDEN:
                    a = 0;
                    break;
            }
            /* extra marks: sub-division dots (fine), ticks on the axes */
            if (!a && s->nrow > 2 && s->ncol > 2) {
                if (st == GS_FINE && ((frow[y] && fcol[x]) || (frow[y] && !(x & 1) && near_line(s->col, s->ncol, x, 0)) ||
                                      (fcol[x] && !(y & 1) && near_line(s->row, s->nrow, y, 0))))
                    a = 90;
                else if ((st == GS_MINIMAL || st == GS_AXES || st == GS_CRT) &&
                         ((fcol[x] && s->crow >= 0 && y >= s->crow - 3 && y <= s->crow + 3) ||
                          (frow[y] && s->ccol >= 0 && x >= s->ccol - 3 && x <= s->ccol + 3)))
                    a = 200;
            }
            o[x] = !a ? b : on_crow || on_ccol ? grid_px(b, a565, al565, a) : grid_px(b, g565, gl565, a);
        }
        if (scan && (y & 1))                    /* a tube's lines */
            for (int x = 0; x < w; x++) o[x] = mix565(o[x], 0, scan);
    }
    for (int k = 0; k < 8; k++) s->sig[k] = pcopy_sample(s->pix, w * h, k);
    s->gen = g_gen;
    g_restyle_us = now_us() - t0;
}

/* grid_style = lanes: the bands are the graticule's rows (the largest
 * plot's, phoenix's wave area) */
static void lane_bands(int *pitch, int *top)
{
    const pstate_t *b = NULL;
    for (int i = 0; i < MAXPLOT; i++)
        if (PS[i].plot && PS[i].nrow > 2 && (!b || PS[i].w * PS[i].h > b->w * b->h)) b = &PS[i];
    *pitch = *top = 0;
    if (!b) return;
    *pitch = (b->row[b->nrow - 1] - b->row[0]) / (b->nrow - 1);
    *top = b->row[0];
}

static long long g_tick_next;

/* called by phook.c's backgroud hook every frame */
#include "phook_ui.h"
int pui_repaints(void) HIDDEN;

HIDDEN void theme_tick(void)
{
    if (!phook_ui(UI_FRAME)) pui_frame();       /* pui.c: the record bar */
    long long t = now_us();
    if (t < g_tick_next) return;
    g_tick_next = t + 1000000;
    read_conf();
    if (!phook_ui(UI_SECOND)) pui_tick();       /* pui.c: the network sign */
}

/* the plot's background picture, before libanolis copies it into the frame */
HIDDEN int theme_bg(void *plot)
{
    uint16_t *pix = *(uint16_t **)((char *)plot + PLOT_BG);
    int w = *(int *)((char *)plot + PLOT_W), h = *(int *)((char *)plot + PLOT_H);
    if (!pix || w <= 0 || h <= 0 || w > 2048 || h > 2048) return 0;
    pstate_t *s = state_of(plot, pix, w, h);
    if (!s) return 0;
    int want = theme_wants_bg();
    if (!want && !s->mask) return 0;               /* never touched: phoenix's own */
    int k = s->phase++ & 7;                        /* (one of the 8 in a frame: a new picture shows in each) */
    if (pcopy_sample(pix, w * h, k) != s->sig[k]) capture(s);                 /* libanolis drew a new one */
    else if (s->gen == g_gen) return 1;
    if (!s->mask) return 0;
    render(s);
    if (!want) { free(s->mask); s->mask = NULL; memset(s->sig, 0, sizeof s->sig); }   /* back to stock: let go */
    return 1;
}

/* --------------------------------------------------------- trace effects */
#define MAXLIST 65536
static struct { long long frames, sum_us, max_us, last_write, t_first; int list, over; } ST;
static uint16_t g_lut[256];
static int g_lut_pal = -1;

static void build_lut(int pal)
{
    /* thermal: black, blue, cyan, green, yellow, red, white;
     * rainbow: violet, blue, cyan, green, yellow, orange, red */
    static const uint32_t TH[] = { 0x000000, 0x1040ff, 0x00e0ff, 0x20ff40, 0xffff20, 0xff3010, 0xffffff };
    static const uint32_t RB[] = { 0x8020ff, 0x2050ff, 0x00d0ff, 0x20ff60, 0xffef20, 0xff8a10, 0xff2020 };
    const uint32_t *k = pal == PL_RAINBOW ? RB : TH;
    for (int i = 0; i < 256; i++) {
        int seg = i * 6 / 256, f = (i * 6 % 256);
        g_lut[i] = to565(phook_fb(mix888(k[seg], k[seg + 1], (unsigned)f)));
    }
    g_lut_pal = pal;
}

static void write_stats(long long t)
{
    if (t - ST.last_write < 5000000) return;
    char b[256];
    long long fps10 = ST.frames && t > ST.t_first ? ST.frames * 10000000LL / (t - ST.t_first) : 0;
    int n = snprintf(b, sizeof b,
        "theme=%s wave=%s grid=%s perf=%s frames=%lld fps=%lld.%lld fx_avg_us=%lld fx_max_us=%lld "
        "trace_px=%d over=%d restyle_us=%lld repaints=%d\n",
        T.on ? T.name : THEME_STOCK, THEME_WAVES[g_wave], THEME_GRID_STYLES[g_grid < 0 ? 0 : g_grid],
        THEME_PERFS[g_perf], ST.frames, fps10 / 10, fps10 % 10,
        ST.frames ? ST.sum_us / ST.frames : 0, ST.max_us, ST.list, ST.over, g_restyle_us, pui_repaints());
    int fd = syscall(SYS_open, THEME_STATS ".tmp", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd >= 0) {
        syscall(SYS_write, fd, b, n);
        syscall(SYS_close, fd);
        syscall(SYS_rename, THEME_STATS ".tmp", THEME_STATS);
    }
    ST.last_write = t;
    ST.frames = ST.sum_us = ST.max_us = 0;
    ST.t_first = t;
    ST.over = 0;
}

static int chan_of(uint16_t v, const uint16_t *cc)
{
    static uint16_t last = 0; static int lastc = 3;
    if (v == last) return lastc;
    int best = 3, bd = 1 << 30;
    unsigned r = v >> 11, g = v >> 5 & 63, b = v & 31, m = lum565(v) + 1;
    for (int k = 0; k < 3; k++) {
        unsigned R = cc[k] >> 11, G = cc[k] >> 5 & 63, B = cc[k] & 31, M = lum565(cc[k]) + 1;
        /* compare hues: scale both to the same brightness */
        int dr = (int)(r * 8 * M / m) - (int)(R * 8), dg = (int)(g * 4 * M / m) - (int)(G * 4),
            db = (int)(b * 8 * M / m) - (int)(B * 8);
        int d = dr * dr + dg * dg + db * db;
        if (d < bd) { bd = d; best = k; }
    }
    last = v; lastc = best;
    return best;
}

/* ------------------------------------------- cursor and trigger lines */
/* phoenix makes its cursor lines and trigger level lines once, as pictures
 * from anolis_picture_draw_dotted_line(_with_interval) (white dashes), and
 * paints the cursors' dashes white again whenever it moves them, before the
 * wave plot draws its panels. Those pictures are remembered here and their
 * dashes get the theme's colours just before the panels are drawn
 * (theme_marks()): the cursors its text colour, the trigger lines its accent
 * (as the T badge and the trigger's level marker). A libanolis picture: 1, w,
 * h, then w x h 0xAARRGGBB in framebuffer order. */
#define MAXDOT 24
static uint32_t *g_dot[MAXDOT];
static int g_ndot;

static void *dot_keep(void *pic)
{
    if (!pic || !T.on || !phook_in_phoenix()) return pic;
    for (int i = 0; i < g_ndot; i++) if (g_dot[i] == pic) return pic;
    if (g_ndot < MAXDOT) g_dot[g_ndot++] = pic;
    if (syscall(SYS_access, "/tmp/dsomod-theme-debug", 0) == 0)
        tlog("dotted %dx%d #%d", (int)((uint32_t *)pic)[1], (int)((uint32_t *)pic)[2], g_ndot);
    return pic;
}

typedef void *(*dotl_t)(int, int, uint32_t);
typedef void *(*doti_t)(int, int, uint32_t, int);
void *anolis_picture_draw_dotted_line(int w, int h, uint32_t c)
{
    static dotl_t real;
    if (!real) real = (dotl_t)phook_real_fn("libanolis", "anolis_picture_draw_dotted_line");
    return real ? dot_keep(real(w, h, c)) : NULL;
}

void *anolis_picture_draw_dotted_line_with_interval(int w, int h, uint32_t c, int iv)
{
    static doti_t real;
    if (!real) real = (doti_t)phook_real_fn("libanolis", "anolis_picture_draw_dotted_line_with_interval");
    return real ? dot_keep(real(w, h, c, iv)) : NULL;
}

/* the lines of this plot (pw x ph): a cursor line spans it exactly; a
 * trigger level line is about as wide (phoenix 20250418: 771 on a 770 plot) */
static void theme_marks(int pw, int ph)
{
    uint32_t tc = T.set >> TC_TEXT & 1 ? T.c[TC_TEXT] : 0xffffff;
    uint32_t ac = T.set >> TC_ACCENT & 1 ? T.c[TC_ACCENT] : tc;
    for (int i = 0; i < g_ndot; i++) {
        uint32_t *d = g_dot[i];
        int w = (int)d[1], h = (int)d[2];
        uint32_t c;
        if ((h == 1 && w == pw) || (w == 1 && h == ph)) c = tc;
        else if (h == 1 && w >= pw - 32 && w <= pw + 32) c = ac;
        else continue;
        for (uint32_t *p = d + 3, *e = p + w * h; p < e; p++)
            if (*p & 0xffffffu) *p = (*p & 0xff000000u) | c;
    }
}

/* the frame (plot + 0xac) holds the background picture and phoenix's traces
 * now; cursors and panels come after this */
int wave_engine_drew(void) HIDDEN;
HIDDEN void theme_fx(void *plot)
{
    if (T.on && g_ndot) theme_marks(*(int *)((char *)plot + PLOT_W), *(int *)((char *)plot + PLOT_H));
    uint16_t *fr = *(uint16_t **)((char *)plot + PLOT_PIX);
    uint16_t *pic = *(uint16_t **)((char *)plot + PLOT_BG);
    int w = *(int *)((char *)plot + PLOT_W), h = *(int *)((char *)plot + PLOT_H);
    if (!fr || !pic || w < 400 || h < 200 || w > 2048 || h > 2048 || (w & 1)) return;
    pstate_t *s = state_of(plot, pic, w, h);
    if (!s) return;
    if (g_wave == WV_CLASSIC || wave_engine_drew()) {
        if (s->list) { free(s->list); free(s->inten); free(s->chan); s->list = NULL; s->inten = s->chan = NULL; }
        return;
    }
    long long t0 = now_us();
    if (!ST.t_first) ST.t_first = t0;
    int n = w * h;
    if (!s->list && !(s->list = malloc(MAXLIST * sizeof *s->list))) return;
    /* 1. trace pixels: where the frame differs from the background picture
     *    (2 pixels of border left out, so neighbours need no bounds checks) */
    int nl = 0, over = 0;
    for (int y = 2; y < h - 2; y++) {
        const uint32_t *a = (const uint32_t *)(fr + y * w), *b = (const uint32_t *)(pic + y * w);
        int words = w / 2;
        for (int k = 1; k < words - 1; k++) {
            if (a[k] == b[k]) continue;
            int i = y * w + 2 * k;
            if (fr[i] != pic[i]) { if (nl < MAXLIST) s->list[nl++] = (uint32_t)i; else over = 1; }
            if (fr[i + 1] != pic[i + 1]) { if (nl < MAXLIST) s->list[nl++] = (uint32_t)i + 1; else over = 1; }
        }
    }
    ST.list = nl; ST.over |= over;
    if (g_wave == WV_SOFT || g_wave == WV_GLOW) {
        /* rings of neighbours, nearest first; a pixel takes the first trace
         * colour that reaches it */
        static const int R1[8][2] = { {-1,0},{1,0},{0,-1},{0,1},{-1,-1},{1,-1},{-1,1},{1,1} };
        static const int R2[16][2] = { {-2,0},{2,0},{0,-2},{0,2},{-2,-1},{-2,1},{2,-1},{2,1},
                                       {-1,-2},{1,-2},{-1,2},{1,2},{-2,-2},{2,-2},{-2,2},{2,2} };
        unsigned g = (unsigned)(T.on ? T.glow : 55);
        unsigned a1 = g_wave == WV_SOFT ? 70 : 40 + g * 150 / 100;
        unsigned a2 = 15 + g * 70 / 100;
        int n1 = g_wave == WV_SOFT || g_perf == PF_PERFORMANCE ? 4 : 8;
        int n2 = g_wave == WV_SOFT ? 0 : g_perf == PF_PERFORMANCE ? 0 : g_perf == PF_BALANCED ? 4 : 16;
        for (int ring = 0; ring < 2; ring++) {
            int cnt = ring ? n2 : n1;
            unsigned al = ring ? a2 : a1;
            const int (*off)[2] = ring ? R2 : R1;
            for (int k = 0; k < nl; k++) {
                int i = (int)s->list[k];
                uint16_t c = fr[i];
                for (int d = 0; d < cnt; d++) {
                    int j = i + off[d][1] * w + off[d][0];
                    if (fr[j] == pic[j]) fr[j] = mix565(pic[j], c, al);
                }
            }
        }
    } else if (g_wave == WV_PHOSPHOR) {
        if (!s->inten) {
            s->inten = calloc((size_t)n, 1);
            s->chan = calloc((size_t)n, 1);
            if (!s->inten || !s->chan) { free(s->inten); free(s->chan); s->inten = s->chan = NULL; return; }
        }
        int pal = T.on ? T.palette : PL_MONO;
        if (pal != PL_MONO && g_lut_pal != pal) build_lut(pal);
        uint16_t cc[3];
        uint32_t c3[3] = { 0xffff00, 0x00ff00, 0xff00ff };
        for (int k = 0; k < 3; k++) {
            uint32_t fb;
            cc[k] = theme_color(k == 0 ? TC_CH1 : k == 1 ? TC_CH2 : TC_MATH, &fb) ? to565(fb) : to565(phook_fb(c3[k]));
        }
        int decay = T.on ? T.decay : 24;
        int sh = decay <= 0 ? 0 : decay < 6 ? 2 : decay < 12 ? 3 : decay < 24 ? 4 : decay < 48 ? 5 : 6;
        /* hits: the intensity moves towards 255 (decay 0: never falls) */
        for (int k = 0; k < nl; k++) {
            int i = (int)s->list[k];
            unsigned v = s->inten[i];
            v += (255 - v) >> (sh ? sh : 3);
            if (v < 64) v = 64;
            s->inten[i] = (uint8_t)v;
            s->chan[i] = (uint8_t)chan_of(fr[i], cc);
        }
        /* every lit pixel: falls towards 0 when not hit now; drawn over the
         * background in its grade's colour */
        uint32_t *iw = (uint32_t *)s->inten;
        for (int q = 0; q < n / 4; q++) {
            if (!iw[q]) continue;
            for (int i = 4 * q; i < 4 * q + 4; i++) {
                unsigned v = s->inten[i];
                if (!v) continue;
                int hit = fr[i] != pic[i];
                if (!hit && sh) { v -= (v >> sh) ? (v >> sh) : 1; s->inten[i] = (uint8_t)v; if (!v) continue; }
                if (pal == PL_MONO) {
                    if (!hit) {
                        unsigned ch = s->chan[i];
                        fr[i] = mix565(pic[i], ch < 3 ? cc[ch] : 0xffff, v * 200 / 255);
                    }
                } else {
                    fr[i] = hit ? g_lut[v] : mix565(pic[i], g_lut[v], v < 128 ? v * 2 : 256);
                }
            }
        }
    }
    long long dt = now_us() - t0;
    ST.frames++; ST.sum_us += dt;
    if (dt > ST.max_us) ST.max_us = dt;
    write_stats(t0);
}

/* ------------------------------------------------ widget and paint colours */
/* phoenix and libanolis set text and fill colours through these (0xAARRGGBB,
 * framebuffer order); with a theme, phoenix's fixed colours are swapped for
 * the theme's. Only exact stock values are swapped. */
typedef int (*setc_t)(void *, uint32_t);
static struct { setc_t pfg, pbg, wtext, wbg; } R;

static void seen(const char *fn, uint32_t c)
{
    static struct { const char *fn; uint32_t c; } s[96];
    static int n;
    static int dbg = -1;                     /* touch /tmp/dsomod-theme-debug, restart phoenix */
    if (dbg < 0) dbg = syscall(SYS_access, "/tmp/dsomod-theme-debug", 0) == 0;
    if (!dbg) return;
    for (int i = 0; i < n; i++) if (s[i].fn == fn && s[i].c == c) return;
    if (n < 96) { s[n].fn = fn; s[n].c = c; n++; tlog("%s %08x", fn, (unsigned)c); }
}

/* phoenix 20250418's fixed colours (framebuffer order, as passed; found
 * with /tmp/dsomod-theme-debug) -> theme colours */
static uint32_t remap(int fg, uint32_t c)
{
    if (!T.on) return c;
    uint32_t a = c & 0xff000000u, v = c & 0xffffffu;
    int k = -1;
    if (fg) switch (v) {
        case 0xffffff: case 0xe1ffff: case 0xe1da1d: k = TC_TEXT; break;   /* text, menu labels */
        case 0x000000: case 0x232323: k = TC_FIELD_TEXT; break;          /* text on value boxes */
        case 0x696969: k = TC_TEXT_DIM; break;                            /* disabled */
        case 0xe100b7: k = TC_ACCENT; break;                              /* the chosen menu label */
        case 0x00ffff: k = TC_CH1; break;                                 /* CH1 measurements (yellow) */
        case 0x00ff00: k = TC_CH2; break;                                 /* CH2 measurements (green) */
    } else switch (v) {
        case 0x000000: k = TC_SCREEN; break;
        case 0x232323: case 0x202020: k = TC_PANEL; break;
    }
    return k >= 0 && (T.set >> k & 1) ? a | T.c[k] : c;
}

/* phoenix's persistence (Display > Persist): earlier traces in their
 * channel's colour at a low brightness (libanolis: level 20 of 100). With a
 * theme that is a mix towards the background instead, which also works on a
 * light background. */
typedef uint16_t (*pcol_t)(void *, int, int);
uint16_t anolis_get_wave_plot_persistence_color_by_chn(void *plot, int level, int chn)
{
    static pcol_t real;
    if (!real) real = (pcol_t)phook_real_fn("libanolis", "anolis_get_wave_plot_persistence_color_by_chn");
    int k = chn == 0 ? TC_CH1 : chn == 1 ? TC_CH2 : chn == 8 ? TC_MATH : -1;
    if (!T.on || k < 0 || !(T.set >> k & 1) || level < 0 || level > 100)
        return real ? real(plot, level, chn) : 0;
    uint32_t bg = T.set >> TC_BG & 1 ? T.c[TC_BG] : 0;
    return to565(mix888(bg, T.c[k], (unsigned)(level * 256 / 100 + 40 > 256 ? 256 : level * 256 / 100 + 40)));
}

/* phoenix's FFT view (Math > FFT) puts a dB graticule over the time one:
 * it sets the plot's grid colour to a fixed blue, has libanolis draw the
 * grid with it (anolis_wave_plot_grid: plain pixels, the colour's hue at
 * the graticule brightness given in the grid settings' first word), writes
 * the dB and frequency labels in anolis_wave_plot_grid_color(), then puts
 * the old colour back. With a theme the lines are the theme's grid colour
 * tinted towards its math (FFT trace) colour, at the brightness the time
 * graticule has, and the labels its dim text tinted the same way. */
#define FFT_BLUE 0xffff0000u               /* framebuffer order, as phoenix passes it */
typedef void (*gset_t)(void *, uint32_t);
typedef uint32_t (*gget_t)(void *);
typedef void (*gdraw_t)(void *, int *, void *);
static void *g_fft_plot;                    /* the plot phoenix is drawing an FFT grid on */
static gset_t g_gset;

static uint32_t fft_tint(int k, uint32_t fallback)
{
    uint32_t c = T.set >> k & 1 ? T.c[k] : fallback;
    return T.set >> TC_MATH & 1 ? mix888(c, T.c[TC_MATH], 80) : c;
}

void anolis_wave_plot_set_grid_color(void *plot, uint32_t c)
{
    if (!g_gset) g_gset = (gset_t)phook_real_fn("libanolis", "anolis_wave_plot_set_grid_color");
    if (!g_gset) return;
    if (c == FFT_BLUE && T.on && phook_in_phoenix()) g_fft_plot = plot;
    else if (plot == g_fft_plot) g_fft_plot = NULL;
    g_gset(plot, c);
}

void anolis_wave_plot_grid(void *plot, int *gs, void *b)
{
    static gdraw_t real;
    if (!real) real = (gdraw_t)phook_real_fn("libanolis", "anolis_wave_plot_grid");
    if (!real) return;
    pcopy_whole(plot);
    if (pcopy_fft()) pcopy_fft_grid(); else pcopy_mark_all();   /* the FFT view: labels straight into the frame */
    if (pcover(plot) == COVER_ALL) { pcover_spoil(plot); return; }   /* nobody would see it; the labels follow */
    if (!T.on || plot != g_fft_plot || !gs || !g_gset || gs[0] < 0 || gs[0] > 100) { real(plot, gs, b); return; }
    /* the time graticule's rule (render()): phoenix's 60 % shows the colour,
     * less fades into the background, more goes lighter */
    uint32_t bg = T.set >> TC_BG & 1 ? T.c[TC_BG] : 0;
    uint32_t c = fft_tint(TC_GRID, phook_fb(0x808080));
    unsigned k = (unsigned)gs[0] * 255 / 100 * 256 / 153;
    c = k <= 256 ? mix888(bg, c, k) : mix888(c, mix888(c, 0xffffff, 110), k - 256 > 256 ? 256 : k - 256);
    unsigned v = c & 255;
    if ((c >> 8 & 255) > v) v = c >> 8 & 255;
    if ((c >> 16 & 255) > v) v = c >> 16 & 255;
    int keep = gs[0];
    g_gset(plot, 0xff000000u | c);          /* the hue; libanolis sets the brightness */
    gs[0] = (int)((v * 100 + 254) / 255);
    real(plot, gs, b);
    gs[0] = keep;
}

uint32_t anolis_wave_plot_grid_color(void *plot)
{
    static gget_t real;
    if (!real) real = (gget_t)phook_real_fn("libanolis", "anolis_wave_plot_grid_color");
    if (T.on && plot && plot == g_fft_plot)
        return 0xff000000u | fft_tint(T.set >> TC_TEXT_DIM & 1 ? TC_TEXT_DIM : TC_TEXT, phook_fb(0xa0a0a0));
    return real ? real(plot) : 0;
}

int anolis_paint_set_fg_color(void *p, uint32_t c)
{
    if (!R.pfg) R.pfg = (setc_t)phook_real_fn("libanolis", "anolis_paint_set_fg_color");
    seen("paint_fg", c);
    return R.pfg ? R.pfg(p, remap(1, c)) : 0;
}

int anolis_paint_set_bg_color(void *p, uint32_t c)
{
    if (!R.pbg) R.pbg = (setc_t)phook_real_fn("libanolis", "anolis_paint_set_bg_color");
    seen("paint_bg", c);
    return R.pbg ? R.pbg(p, remap(0, c)) : 0;
}

int anolis_widget_set_text_color(void *w, uint32_t c)
{
    if (!R.wtext) R.wtext = (setc_t)phook_real_fn("libanolis", "anolis_widget_set_text_color");
    seen("widget_text", c);
    return R.wtext ? R.wtext(w, remap(1, c)) : 0;
}

int anolis_widget_set_bg_color(void *w, uint32_t c)
{
    if (!R.wbg) R.wbg = (setc_t)phook_real_fn("libanolis", "anolis_widget_set_bg_color");
    seen("widget_bg", c);
    return R.wbg ? R.wbg(w, remap(0, c)) : 0;
}
