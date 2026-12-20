/* dsomod on-screen UI: what other screens (la_ui.c, splash.c) share with ui.c */
#pragma once
#include "dsomod.h"
#include "theme.h"
#define DFONTS_IDS_ONLY            /* the face numbers only; fb.c holds the glyphs */
#include "dfonts.h"

/* ------------------------------------------------ the theme (uitheme.c) */
typedef struct {
    char id[32], name[40];
    int stock;               /* 1: THEME=stock (or no theme): dsomod's own dark palette */
    int light;               /* a light background (Daylight) */
    int radius;              /* the theme's corner radius, pixels */
    uint32_t set;            /* bit k: colour k came from the theme file */
    uint32_t c[TC_N];        /* theme.h's colours, 0xRRGGBB as the panel shows them */
    uint32_t warn;           /* derived: between stop and CH1 */
} uitheme_t;
const uitheme_t *ui_theme(void);                 /* the theme in use (read again when theme.conf changes) */
void     ui_theme_reload(void);                  /* read it again at the next ui_theme() */
uint32_t ui_mix(uint32_t a, uint32_t b, unsigned t);   /* t 0..256: a .. b */
int      ui_luma(uint32_t c);                    /* 0..255 */
uint32_t ui_readable(uint32_t c, uint32_t bg);   /* c, moved towards the text colour until it reads on bg */

/* palette of the dsomod screens, from the theme in use */
enum { UC_BG, UC_PANEL, UC_TITLE, UC_TEXT, UC_DIM, UC_SEL_BG, UC_SEL_FG, UC_OK, UC_WARN, UC_ERR, UC_CYAN, UC_N };
uint32_t ui_c(int k);
#define C_BG     ui_c(UC_BG)
#define C_PANEL  ui_c(UC_PANEL)
#define C_TITLE  ui_c(UC_TITLE)    /* headings: the theme's accent */
#define C_TEXT   ui_c(UC_TEXT)
#define C_DIM    ui_c(UC_DIM)
#define C_SEL_BG ui_c(UC_SEL_BG)   /* a selected row (la_ui.c) */
#define C_SEL_FG ui_c(UC_SEL_FG)
#define C_OK     ui_c(UC_OK)
#define C_WARN   ui_c(UC_WARN)
#define C_ERR    ui_c(UC_ERR)
#define C_CYAN   ui_c(UC_CYAN)     /* values: the theme's CH2 colour */

/* ------------------------------------- anti-aliased drawing (fb.c) on the
 * back buffer; colours as the panel shows them, alpha 0..256 */
void fb_blend(fb_t *fb, int x, int y, uint32_t c, unsigned a);
void fb_vgrad(fb_t *fb, int x, int y, int w, int h, uint32_t top, uint32_t bot);
void fb_rrect(fb_t *fb, int x, int y, int w, int h, int r, uint32_t top, uint32_t bot, unsigned alpha);
void fb_rrect_line(fb_t *fb, int x, int y, int w, int h, int r, uint32_t c, unsigned alpha);
/* a polyline through n points (x, y pairs in 1/16 pixel), width in 1/16 pixel */
void fb_poly(fb_t *fb, const int *xy, int n, int width_q4, uint32_t c, unsigned alpha);
/* text in a dfonts.h face (DFACE_*), pen at x, baseline at base; returns
 * its width. Characters the face lacks are drawn as '?'. */
int  fb_atext(fb_t *fb, int face, int x, int base, const char *s, uint32_t c);
int  fb_atext_w(int face, const char *s);
int  fb_atext_big(fb_t *fb, int face, int k, int x, int base, const char *s, uint32_t c);  /* k times as large */
int  fb_atext_big_w(int face, int k, const char *s);
int  fb_face_line(int face);
int  fb_face_base(int face);

/* ------------------------------------------------------ ui.c's screens */
typedef struct { fb_t fb; input_t in; conf_t cf; } ui_t;

int  ui_scale(ui_t *u);                                   /* text scale: 2 on the 800x480 LCD */
int  ui_body_y(ui_t *u);                                  /* first line below the title */
void ui_frame(ui_t *u, const char *title, const char *footer);
int  ui_close_box(ui_t *u, int on);                       /* what ui_frame() does with the mouse: 1 = an x is at the top right */
int  ui_has_panel(ui_t *u);                               /* the scope's own front panel */

/* splash.c */
void splash_draw(fb_t *fb, const char *status);           /* the dsomod splash into the back buffer */
