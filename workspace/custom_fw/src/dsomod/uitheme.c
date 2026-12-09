/* uitheme.c - the active display theme's colours for what the dsomod
 * program draws itself: its own screens (ui.c, la_ui.c), the boot splash
 * (splash.c).
 *
 * The theme in use is THEME= in /etc/dsomod/theme.conf; its file is
 * /etc/dsomod/themes/ID.theme or /usr/share/dsomod/themes/ID.theme
 * (docs/THEME_SPECIFICATION.md). Only the colours and the corner radius are
 * read here. THEME=stock, a missing or unreadable file: dsomod's own dark
 * palette, as these screens looked before themes. A colour key the file
 * leaves out takes the stock palette's value. Colours are 0xRRGGBB as the
 * panel shows them, the same order as the theme file and fb.c's back buffer.
 *
 * Long-running writers (the logger, the Bode plot) call ui_theme() again
 * and again: theme.conf is looked at no more than every two seconds, and
 * the theme is read again when it changed.
 */
#include "dsomod.h"
#include "ui.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <sys/stat.h>

/* host tests (tests/gfx/) read a theme tree under this directory */
#ifndef UI_THEME_ROOT
#define UI_THEME_ROOT ""
#endif

/* dsomod's own palette (THEME=stock): the colours of these screens before
 * themes existed */
static const uint32_t STOCK[TC_N] = {
    [TC_BG] = 0x0b0f14, [TC_BG2] = 0x0b0f14, [TC_SCREEN] = 0x0b0f14,
    [TC_PANEL] = 0x141b24, [TC_PANEL_HI] = 0x222c38,
    [TC_FIELD] = 0xd8dee9, [TC_FIELD_TEXT] = 0x0b0f14,
    [TC_TEXT] = 0xd8dee9, [TC_TEXT_DIM] = 0x7b8794,
    [TC_GRID] = 0x39424e, [TC_AXIS] = 0x56616e,
    [TC_CH1] = 0xf2c230, [TC_CH2] = 0x39c5cf, [TC_MATH] = 0xff6ec7,
    [TC_RUN] = 0x3fb950, [TC_STOP] = 0xf85149, [TC_ACCENT] = 0x40c0ff,
};

static uitheme_t g_t;
static int g_loaded;
static time_t g_conf_mtime = -1;
static long g_checked;

static char *trim(char *s)
{
    while (isspace((unsigned char)*s)) s++;
    char *e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1])) *--e = 0;
    if (e - s >= 2 && *s == '"' && e[-1] == '"') { e[-1] = 0; s++; }
    return s;
}

static int valid_id(const char *s)
{
    int n = 0;
    for (; s[n]; n++)
        if (!((s[n] >= 'a' && s[n] <= 'z') || (s[n] >= '0' && s[n] <= '9') || s[n] == '-' || s[n] == '_'))
            return 0;
    return n > 0 && n < 32;
}

static int hex6(const char *v, uint32_t *out)
{
    if (*v == '#') v++;
    uint32_t c = 0;
    int n = 0;
    for (; isxdigit((unsigned char)v[n]); n++)
        c = c << 4 | (uint32_t)(isdigit((unsigned char)v[n]) ? v[n] - '0' : (tolower((unsigned char)v[n]) - 'a' + 10));
    if (n != 6 || v[n]) return -1;
    *out = c;
    return 0;
}

/* reads the theme file into t (colours over the stock palette) */
static void read_theme(uitheme_t *t, const char *id)
{
    char path[128];
    FILE *f = NULL;
    snprintf(path, sizeof path, UI_THEME_ROOT THEME_DIR_LOCAL "/%s.theme", id);
    if (!(f = fopen(path, "r"))) {
        snprintf(path, sizeof path, UI_THEME_ROOT THEME_DIR_STOCK "/%s.theme", id);
        f = fopen(path, "r");
    }
    if (!f) return;
    char line[160];
    int n = 0, any = 0;
    while (fgets(line, sizeof line, f) && n++ < 200) {
        char *s = trim(line);                 /* the comments as theme.c reads them */
        if (!*s || *s == '#') continue;
        char *eq = strchr(s, '=');
        if (!eq) continue;
        *eq = 0;
        char *k = trim(s), *v = trim(eq + 1);
        char *hash = strchr(v, '#');          /* a comment after the value ("#RRGGBB" stays) */
        if (hash && hash != v) { *hash = 0; v = trim(v); }
        if (!strcasecmp(k, "name")) { snprintf(t->name, sizeof t->name, "%s", v); continue; }
        if (!strcasecmp(k, "radius")) {
            int r = 0;
            if (sscanf(v, "%d", &r) == 1 && r >= 0 && r <= 16) t->radius = r;
            continue;
        }
        for (int i = 0; i < TC_N; i++) {
            uint32_t c;
            if (!strcasecmp(k, THEME_COLOR_KEYS[i]) && !hex6(v, &c)) { t->c[i] = c; t->set |= 1u << i; any = 1; }
        }
    }
    fclose(f);
    if (any) t->stock = 0;
}

static long mono_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long)ts.tv_sec;
}

static void load(void)
{
    uitheme_t t;
    memset(&t, 0, sizeof t);
    memcpy(t.c, STOCK, sizeof t.c);
    t.stock = 1;
    t.radius = 6;
    snprintf(t.id, sizeof t.id, "stock");
    snprintf(t.name, sizeof t.name, "Stock Classic");
    conf_t c = {0};
    if (!conf_load(&c, UI_THEME_ROOT THEME_CONF)) {
        const char *id = conf_get(&c, "THEME", "stock");
        if (valid_id(id) && strcmp(id, THEME_STOCK)) {
            snprintf(t.id, sizeof t.id, "%s", id);
            snprintf(t.name, sizeof t.name, "%s", id);
            t.radius = 8;
            read_theme(&t, id);
            if (t.stock) t.radius = 6;          /* no colours read: dsomod's palette */
        }
    }
    /* derived: a warning colour between the theme's stop and CH1 colours
     * (orange in the dark themes, dark orange in Daylight) */
    t.warn = t.stock ? 0xf0883e : ui_mix(t.c[TC_STOP], t.c[TC_CH1], 128);
    t.light = ui_luma(t.c[TC_BG]) > 140;
    g_t = t;
    g_loaded = 1;
}

const uitheme_t *ui_theme(void)
{
    long now = mono_s();
    if (!g_loaded || now - g_checked >= 2) {
        g_checked = now;
        struct stat st;
        time_t m = stat(UI_THEME_ROOT THEME_CONF, &st) ? 0 : st.st_mtime;
        if (!g_loaded || m != g_conf_mtime) { g_conf_mtime = m; load(); }
    }
    return &g_t;
}

void ui_theme_reload(void) { g_loaded = 0; }

uint32_t ui_mix(uint32_t a, uint32_t b, unsigned t)
{
    if (t > 256) t = 256;
    uint32_t rb = ((a & 0xff00ff) * (256 - t) + (b & 0xff00ff) * t) >> 8 & 0xff00ff;
    uint32_t g = ((a & 0xff00) * (256 - t) + (b & 0xff00) * t) >> 8 & 0xff00;
    return rb | g;
}

int ui_luma(uint32_t c)
{
    return (int)((c >> 16 & 255) * 77 + (c >> 8 & 255) * 151 + (c & 255) * 28) >> 8;
}

/* a colour for text on bg: c itself, or moved towards the theme's text
 * colour until the two differ enough in brightness to be read */
uint32_t ui_readable(uint32_t c, uint32_t bg)
{
    const uitheme_t *t = ui_theme();
    int lb = ui_luma(bg);
    for (unsigned k = 0; k <= 256; k += 64) {
        uint32_t m = ui_mix(c, t->c[TC_TEXT], k);
        int d = ui_luma(m) - lb;
        if (d < 0) d = -d;
        if (d >= 90) return m;
    }
    return t->c[TC_TEXT];
}

/* the dsomod screens' palette (ui.h C_*) */
uint32_t ui_c(int k)
{
    const uitheme_t *t = ui_theme();
    const uint32_t *c = t->c;
    if (t->stock) {                     /* as before themes */
        static const uint32_t OLD[UC_N] = {
            [UC_BG] = 0x0b0f14, [UC_PANEL] = 0x141b24, [UC_TITLE] = 0xf2c230, [UC_TEXT] = 0xd8dee9,
            [UC_DIM] = 0x7b8794, [UC_SEL_BG] = 0x1f6feb, [UC_SEL_FG] = 0xffffff, [UC_OK] = 0x3fb950,
            [UC_WARN] = 0xf0883e, [UC_ERR] = 0xf85149, [UC_CYAN] = 0x39c5cf,
        };
        return k >= 0 && k < UC_N ? OLD[k] : 0xd8dee9;
    }
    uint32_t panel = c[TC_PANEL];
    switch (k) {
    case UC_BG:     return c[TC_BG];
    case UC_PANEL:  return panel;
    case UC_TITLE:  return ui_readable(c[TC_ACCENT], panel);
    case UC_TEXT:   return c[TC_TEXT];
    case UC_DIM:    return ui_readable(c[TC_TEXT_DIM], panel);
    case UC_SEL_BG: return ui_mix(c[TC_PANEL_HI], c[TC_ACCENT], 120);
    case UC_SEL_FG: return ui_luma(ui_mix(c[TC_PANEL_HI], c[TC_ACCENT], 120)) > 150 ? c[TC_FIELD_TEXT] : 0xffffff;
    case UC_OK:     return ui_readable(c[TC_RUN], panel);
    case UC_WARN:   return ui_readable(t->warn, panel);
    case UC_ERR:    return ui_readable(c[TC_STOP], panel);
    case UC_CYAN:   return ui_readable(c[TC_CH2], panel);
    }
    return c[TC_TEXT];
}
