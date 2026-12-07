/* dsomod on-screen UI: what other screens (la_ui.c) share with ui.c */
#pragma once
#include "dsomod.h"

/* palette (scope-like dark theme) */
#define C_BG     0x0b0f14
#define C_PANEL  0x141b24
#define C_TITLE  0xf2c230   /* CH1 yellow */
#define C_TEXT   0xd8dee9
#define C_DIM    0x7b8794
#define C_SEL_BG 0x1f6feb
#define C_SEL_FG 0xffffff
#define C_OK     0x3fb950
#define C_WARN   0xf0883e
#define C_ERR    0xf85149
#define C_CYAN   0x39c5cf   /* CH2 cyan */

typedef struct { fb_t fb; input_t in; conf_t cf; } ui_t;

int  ui_scale(ui_t *u);                                   /* text scale: 2 on the 800x480 LCD */
int  ui_body_y(ui_t *u);                                  /* first line below the title */
void ui_frame(ui_t *u, const char *title, const char *footer);
int  ui_has_panel(ui_t *u);                               /* the scope's own front panel */
