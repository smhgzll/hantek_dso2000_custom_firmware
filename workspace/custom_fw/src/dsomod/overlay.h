/* overlay.h - what dsomod draws into phoenix's wave area while phoenix runs.
 *
 * dsomod (ovl.c) writes this structure into a shared file; nograb.so in
 * phoenix (povl.c) maps it read-only and draws it into the wave plot after
 * phoenix has drawn the traces, every frame (anolis_wave_plot_foregroud).
 * Each panel has one writer. It sets seq odd while it changes the panel and
 * stamps alive; a panel whose writer stopped stamping for ttl seconds is no
 * longer drawn, so a dead writer leaves nothing on the screen.
 *
 * Positions and sizes of graph boxes are in 1/1000 of the wave area; points
 * and labels in 0..65535 of the graph's plotting area. Colours are 0xRRGGBB
 * as the panel shows them (the top byte: a role, see ovl_col below).
 */
#pragma once
#include <stdint.h>

#define OVL_PATH    "/tmp/dsomod-overlay"
#define OVL_MAGIC   0x314c564fu          /* "OVL1" */
#define OVL_PANELS  8
#define OVL_LINES   12
#define OVL_COLS    48
#define OVL_SERIES  4
#define OVL_PTS     400
#define OVL_LABELS  16

enum { OVL_P_MEAS, OVL_P_GRAPH, OVL_P_USER, OVL_P_HARM, OVL_P_ARB, OVL_P_SEG, OVL_P_EXT, OVL_P_PLUG }; /* panel numbers */
enum { OVL_TL, OVL_TR, OVL_BL, OVL_BR, OVL_TC };         /* text box corner (TC: top, centred) */
enum { OVL_BOX_NONE, OVL_BOX_DIM, OVL_BOX_SOLID };       /* box background */

/* style bits. With a theme's cards on (ui = cards), nograb.so draws the
 * panels in the theme's style (povlui.c): rounded boxes in the theme's
 * panel colours, anti-aliased text. Lines are set in a fixed-width face
 * (columns made with spaces stay aligned) unless OVL_ST_PROP is set. */
#define OVL_ST_TITLE 1u                  /* line 0 is the panel's title */
#define OVL_ST_PROP  2u                  /* the lines are prose: proportional face */

typedef struct {
    volatile uint32_t seq;               /* odd while the writer changes the panel */
    volatile uint32_t alive;             /* CLOCK_MONOTONIC seconds of its last stamp */
    uint16_t ttl;                        /* seconds */
    uint8_t  show, corner, box, nlines, nseries, nlabels;
    int16_t  x, y, w, h;                 /* graph box, 1/1000 of the wave area; w 0: text box at corner */
    uint32_t box_rgb, frame_rgb, grid_rgb;   /* box_rgb for OVL_BOX_SOLID; 0 = no frame/grid */
    uint8_t  grid_x, grid_y;             /* grid divisions of the plotting area (0 = none) */
    uint8_t  style, pad;                 /* OVL_ST_*: how a themed overlay sets the lines */
    struct { uint32_t rgb; char text[OVL_COLS]; } line[OVL_LINES];
    struct { uint32_t rgb; uint16_t n, pad; uint16_t x[OVL_PTS], y[OVL_PTS]; } series[OVL_SERIES];
    struct { uint16_t x, y; uint32_t rgb; char text[12]; } label[OVL_LABELS];
} ovl_panel_t;

typedef struct {
    uint32_t magic, size;                /* OVL_MAGIC, sizeof(ovl_t) */
    ovl_panel_t panel[OVL_PANELS];
} ovl_t;

/* the writer's side (dsomod, ovl.c) */
ovl_t       *ovl_map(void);              /* creates the file; NULL on error */
ovl_panel_t *ovl_begin(ovl_t *o, int k); /* seq odd: the panel is being changed */
void         ovl_end(ovl_t *o, int k);   /* stamp alive, seq even */
void         ovl_stamp(ovl_t *o, int k); /* still alive, unchanged */
void         ovl_hide(ovl_t *o, int k);
void         ovl_line(ovl_panel_t *p, int i, uint32_t rgb, const char *fmt, ...)
    __attribute__((format(printf, 4, 5)));

/* colours by role (ovl.c). A colour's top byte may name what it is for:
 * role + 1 (OVL_ROLE), the low 24 bits being the colour the overlay always
 * had. povl.c (THEME=stock, or no cards) ignores the top byte and draws
 * that colour; povlui.c draws the role in the colour the theme in use gives
 * it, so a panel follows a theme change while it stays on the screen. A
 * colour without a role (top byte 0) is drawn as it is. */
enum { OC_TEXT, OC_TEXT2, OC_DIM, OC_AXIS, OC_OK, OC_ERR, OC_WARN, OC_BOX, OC_FRAME, OC_GRID,
       OC_S1, OC_S2, OC_S3, OC_TITLE, OC_N };
#define OVL_ROLE(rgb) ((int)((rgb) >> 24) - 1)  /* -1: no role */
uint32_t     ovl_col(int role);                       /* the role, in its usual colour */
uint32_t     ovl_col_or(int role, uint32_t stock);    /* the role, stock as its colour */
