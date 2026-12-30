/* theme.h - dsomod display themes: the keys of a .theme file, shared by
 * nograb.so (ptheme.c, applies them in phoenix) and dsomod (theme.c, the
 * "dsomod theme" command, the menu items and the web page).
 * Format and meaning: docs/THEME_SPECIFICATION.md. */
#pragma once
#include <stdint.h>

#define THEME_CONF      "/etc/dsomod/theme.conf"     /* THEME= WAVE= GRID= PERF= PACE= */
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

/* PACE= in theme.conf: how often captures are made and drawn (ppace.c) */
enum { PC_SMOOTH, PC_ECONOMY, PC_STOCK, PC_FAST, PC_N };
static const char *const THEME_PACES[PC_N] = { "smooth", "economy", "stock", "fast" };
/* READOUT=: the shortest time between two values of a measurement on the screen, ms (pcover.c); FPS=on: pictures a second in the corner (ppace.c) */
#define RO_N 5
static const char *const THEME_READOUTS[RO_N] = { "frame", "150", "300", "500", "1000" };
#define RO_DEFAULT 1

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
#define UI_STATS        "/tmp/dsomod-ui.stats"       /* pui.c: phoenix's window paints */
#define PACE_STATS      "/tmp/dsomod-pace.stats"     /* ppace.c: captures and drawn frames */

/* ui = cards | stock: who draws the screen around the wave area while the
 * dsomod engine is on. cards: pui.c (rounded channel and generator cards,
 * the status bar, state badges, measurement and cursor readouts as
 * caption + value); stock: phoenix's pictures (recoloured). A theme file
 * without the key uses cards. radius = 0 .. 16: the cards' corners. */
enum { UI_STOCK, UI_CARDS, UI_N };
static const char *const THEME_UIS[UI_N] = { "stock", "cards" };

/* panels = gradient | flat | soft | glass: how cards, menus and dialogs are
 * filled. gradient: light top to dark bottom, a border, a shadow under
 * dialogs; flat: one colour, faint borders, no shadow; soft: rounder,
 * borderless, the focus as a fill; glass: a bright top edge and border. */
enum { PN_GRADIENT, PN_FLAT, PN_SOFT, PN_GLASS, PN_N };
static const char *const THEME_PANELS[PN_N] = { "gradient", "flat", "soft", "glass" };

/* icons = mono | color: the H, D, T badges, the menu's knob sign, the
 * clock's dial in one accent colour, or each in its own theme colour */
enum { IC_MONO, IC_COLOR, IC_N };
static const char *const THEME_ICONS[IC_N] = { "mono", "color" };

/* card_tint = 0 .. 100: how much a measurement card takes its channel's
 * colour; scanlines = 0 .. 100: how much every other row of the wave
 * area's background is darkened (a tube's lines) */

/* what the presentation layer needs (ptheme.c -> pui.c) */
typedef struct {
    int on;              /* 1: pui.c draws */
    int radius;          /* corner radius, pixels */
    uint32_t c[TC_N];    /* the theme's colours (framebuffer order 0xRRGGBB) */
    int panels;          /* PN_* */
    int icons;           /* IC_* */
    int card_tint;       /* 0..100 */
} ui_params_t;

/* Logic lanes (D0-D7 of the logic analyzer) in the theme's look, for
 * whoever draws them: pla.c in phoenix's wave area (theme_lanes() in
 * nograb.so, colours in framebuffer order) and la_ui.c, dsomod's own
 * screen (theme_lanes_load() in theme.c, colours as the panel shows them).
 *   lane_colors = RRGGBB,RRGGBB,...   D0, D1, ... (up to 8; the rest repeat)
 *   lane_height = 0 .. 50             pixels a lane; 0: the drawer's own
 * Without lane_colors (keyed 0) trace[] holds the theme's colours (math,
 * ch2, run, accent, ch1, stop, text, text_dim); pla.c and la_ui.c then
 * keep their own. band[] are the backgrounds of even and odd lanes
 * (grid_style = lanes shades every other division row); with
 * grid_style = lanes, pitch and top give the bands in phoenix's wave area
 * (pixels; 0 when unknown). No drawer uses band[], pitch or top yet. */
#define THEME_LANES 8
typedef struct {
    int on;                       /* a theme is in use */
    int keyed;                    /* the theme has lane_colors */
    int height;                   /* lane_height, 0 = the drawer's own */
    int pitch, top;               /* the bands: height and first top, pixels */
    uint32_t trace[THEME_LANES];  /* D0..D7 */
    uint32_t band[2];             /* even, odd lane backgrounds */
    uint32_t label, guide;        /* lane names; guide lines */
} theme_lanes_t;

void theme_lanes_load(theme_lanes_t *l);     /* dsomod (theme.c) */
/* nograb.so (ptheme.c): void theme_lanes(theme_lanes_t *l), hidden */

/* "RRGGBB,RRGGBB,..." -> up to n colours (0xRRGGBB, as written); the
 * count read, -1 if malformed */
static inline int theme_parse_colors(const char *v, uint32_t *out, int n)
{
    int k = 0;
    while (*v) {
        while (*v == ' ' || *v == '#') v++;
        uint32_t c = 0;
        int d = 0;
        for (; d < 6; d++, v++) {
            char ch = *v;
            int x = ch >= '0' && ch <= '9' ? ch - '0' : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10 :
                    ch >= 'A' && ch <= 'F' ? ch - 'A' + 10 : -1;
            if (x < 0) return -1;
            c = c << 4 | (uint32_t)x;
        }
        if (k >= n) return -1;
        out[k++] = c;
        while (*v == ' ') v++;
        if (*v == ',') { v++; if (!*v) return -1; }
        else if (*v) return -1;
    }
    return k;
}

/* the lanes from a theme's colours c[] (bit k of set: c[k] given) and its
 * lane keys (lc[0..nlc-1], lane_height h), in whatever colour order c[]
 * and lc[] are in */
static inline void theme_lanes_fill(theme_lanes_t *l, const uint32_t *c, uint32_t set, const uint32_t *lc,
                                    int nlc, int h)
{
    static const int order[THEME_LANES] = { TC_MATH, TC_CH2, TC_RUN, TC_ACCENT, TC_CH1, TC_STOP, TC_TEXT,
                                            TC_TEXT_DIM };
    l->keyed = nlc > 0;
    l->height = h;
    for (int i = 0; i < THEME_LANES; i++)
        l->trace[i] = nlc > 0 ? lc[i % nlc] : c[order[i]];
    uint32_t bg = c[TC_BG], gr = set >> TC_GRID & 1 ? c[TC_GRID] : c[TC_PANEL];
    l->band[0] = bg;
    /* the lanes grid's odd rows: 40/256 of the grid colour over bg */
    uint32_t b = 0;
    for (int s = 0; s < 24; s += 8) {
        unsigned x = bg >> s & 255, y = gr >> s & 255;
        b |= (uint32_t)((x * 216 + y * 40) >> 8) << s;
    }
    l->band[1] = b;
    l->label = c[TC_TEXT_DIM];
    l->guide = gr;
}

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
