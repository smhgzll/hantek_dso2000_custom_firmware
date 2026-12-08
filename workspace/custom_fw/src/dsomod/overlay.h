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
 * as the panel shows them.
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

typedef struct {
    volatile uint32_t seq;               /* odd while the writer changes the panel */
    volatile uint32_t alive;             /* CLOCK_MONOTONIC seconds of its last stamp */
    uint16_t ttl;                        /* seconds */
    uint8_t  show, corner, box, nlines, nseries, nlabels;
    int16_t  x, y, w, h;                 /* graph box, 1/1000 of the wave area; w 0: text box at corner */
    uint32_t box_rgb, frame_rgb, grid_rgb;   /* box_rgb for OVL_BOX_SOLID; 0 = no frame/grid */
    uint8_t  grid_x, grid_y, pad[2];     /* grid divisions of the plotting area (0 = none) */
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
