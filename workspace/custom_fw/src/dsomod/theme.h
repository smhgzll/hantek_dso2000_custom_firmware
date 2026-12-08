/* theme.h - dsomod display themes: the keys of a .theme file, shared by
 * nograb.so (ptheme.c, applies them in phoenix) and dsomod (theme.c, the
 * "dsomod theme" command, the menu items and the web page).
 * Format and meaning: docs/THEME_SPECIFICATION.md. */
#pragma once
#include <stdint.h>

#define THEME_CONF      "/etc/dsomod/theme.conf"     /* THEME= WAVE= GRID= PERF= */
#define THEME_DIR_LOCAL "/etc/dsomod/themes"         /* custom and imported themes */
#define THEME_DIR_STOCK "/usr/share/dsomod/themes"   /* the themes of the 60-dsomod mod */
#define THEME_STATS     "/tmp/dsomod-theme.stats"    /* nograb.so's timings */
#define THEME_STOCK     "stock"                      /* the theme that changes nothing */

/* colours: "key = RRGGBB" (or #RRGGBB), as the panel shows them */
enum {
    TC_BG,          /* wave area background (top) */
    TC_BG2,         /* wave area background (bottom): a vertical gradient */
    TC_SCREEN,      /* the screen around the wave area (bars, window) */
    TC_PANEL,       /* menus, dialogs: dark end */
    TC_PANEL_HI,    /* menus, dialogs: light end (item backgrounds) */
    TC_FIELD,       /* value boxes and focused items */
    TC_FIELD_TEXT,  /* text on value boxes */
    TC_TEXT,        /* text on panels and bars */
    TC_TEXT_DIM,    /* disabled text */
    TC_GRID,        /* graticule */
    TC_AXIS,        /* the centre lines of the graticule */
    TC_CH1, TC_CH2, TC_MATH,
    TC_RUN,         /* the acquisition state badge while running */
    TC_STOP,        /* the state badge when stopped */
    TC_ACCENT,      /* H, D, T badges, focus marks */
    TC_N
};
static const char *const THEME_COLOR_KEYS[TC_N] = {
    "bg", "bg2", "screen", "panel", "panel_hi", "field", "field_text", "text",
    "text_dim", "grid", "axis", "ch1", "ch2", "math", "run", "stop", "accent",
};

/* grid_style = ... (GRID= in theme.conf overrides it; "theme" = the theme's) */
enum { GS_STOCK, GS_SOLID, GS_DOTTED, GS_FINE, GS_MINIMAL, GS_AXES, GS_CRT, GS_LANES, GS_HIDDEN, GS_N };
static const char *const THEME_GRID_STYLES[GS_N] = {
    "stock", "solid", "dotted", "fine", "minimal", "axes", "crt", "lanes", "hidden",
};

/* wave = ... (WAVE= in theme.conf overrides it) */
enum { WV_CLASSIC, WV_SOFT, WV_GLOW, WV_PHOSPHOR, WV_N };
static const char *const THEME_WAVES[WV_N] = { "classic", "soft", "glow", "phosphor" };

/* palette = ... : the colours of the phosphor's intensity grades */
enum { PL_MONO, PL_THERMAL, PL_RAINBOW, PL_N };
static const char *const THEME_PALETTES[PL_N] = { "mono", "thermal", "rainbow" };

/* PERF= in theme.conf: how much drawing time the effects may take */
enum { PF_PERFORMANCE, PF_BALANCED, PF_QUALITY, PF_N };
static const char *const THEME_PERFS[PF_N] = { "performance", "balanced", "quality" };

/* logo = dsomod | stock */
enum { LG_DSOMOD, LG_STOCK, LG_N };
static const char *const THEME_LOGOS[LG_N] = { "dsomod", "stock" };

/* engine = dsomod | stock (ENGINE= in theme.conf overrides it): who draws
 * the traces. dsomod: pwave.c's renderer (anti-aliased, line width, glow,
 * graded persistence); stock: libanolis's own 1-pixel drawing. A theme file
 * without the key uses dsomod; the stock theme uses stock. */
enum { EN_STOCK, EN_DSOMOD, EN_N };
static const char *const THEME_ENGINES[EN_N] = { "stock", "dsomod" };

#define WAVE_STATS      "/tmp/dsomod-wave.stats"     /* pwave.c's timings */

/* ui = cards | stock: who draws the screen around the wave area while the
 * dsomod engine is on. cards: pui.c (rounded channel and generator cards,
 * the status bar, state badges, measurement and cursor readouts as
 * caption + value); stock: phoenix's pictures (recoloured). A theme file
 * without the key uses cards. radius = 0 .. 16: the cards' corners. */
enum { UI_STOCK, UI_CARDS, UI_N };
static const char *const THEME_UIS[UI_N] = { "stock", "cards" };

/* what the presentation layer needs (ptheme.c -> pui.c) */
typedef struct {
    int on;              /* 1: pui.c draws */
    int radius;          /* corner radius, pixels */
    uint32_t c[TC_N];    /* the theme's colours (framebuffer order 0xRRGGBB) */
} ui_params_t;

/* line_width = 0.5 .. 4.0 (pixels), decay = 1 .. 200 (tenths of a second
 * a phosphor trace takes to fade, without phoenix's Persist) */
#define THEME_WIDTH_MIN 128          /* pixels * 256 */
#define THEME_WIDTH_MAX 1024

/* what the trace renderer needs (ptheme.c -> pwave.c) */
typedef struct {
    int engine;          /* 1: pwave.c draws the traces */
    int style;           /* WV_* */
    int width_q8;        /* line width, pixels * 256 */
    int glow;            /* 0..100 */
    int palette;         /* PL_* */
    long decay_ms;       /* phosphor fade time */
    int perf;            /* PF_* */
} wave_params_t;
