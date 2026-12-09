/* lanes.h - the logic analyzer's D0..D7 lanes in phoenix's wave area.
 *
 * Two sides share one file, /tmp/dsomod-lanes (made by the writer):
 *  - dsomod la lanes (la_lanes.c), a background process that captures with
 *    the FX2 analyzer again and again, writes the "la" part: per column of
 *    the wave area which levels each channel had (hi: bit c = Dc was 1
 *    somewhere in the column, lo: Dc was 0 somewhere), the decoded bytes,
 *    and a status line;
 *  - nograb.so in phoenix (pla.c) draws the lanes into the wave area's
 *    RGB565 frame, and writes the "scope" part: phoenix's time base,
 *    horizontal position and plot size, which the writer needs to map its
 *    samples to the screen's columns.
 * Each part has one writer, which sets its seq odd while it changes the
 * part and stamps alive (CLOCK_MONOTONIC seconds); the reader copies the
 * part and uses the copy only when seq was even and the same before and
 * after. Lanes whose writer stopped stamping for ttl seconds are not drawn.
 *
 * The analyzer and the scope have no common clock or trigger. Unless the
 * writer says "aligned", the lanes only share the screen's time scale: the
 * analyzer's own trigger sits where phoenix's trigger is, and the status
 * line says that they are not time-aligned. "Aligned" (EXT sync): the
 * analyzer's PA1 is wired to the scope's EXT trigger input, the capture's
 * first sample is phoenix's trigger, and the lanes belong to one capture
 * of phoenix's: the one read before phoenix armed the FPGA for the arms-th
 * time (scope.arms, counted from phoenix's SPI writes to the FPGA's
 * register 0x7f). pla.c draws their data only on frames built from that
 * capture: it tags each frame phoenix queues for the wave area with the
 * arm that followed the capture read for it, and takes the tag when the
 * draw task takes the frame (with another phoenix: the arm count at the
 * time the frame is drawn).
 */
#pragma once
#include <stdint.h>

#define LANES_PATH    "/tmp/dsomod-lanes"
#define LANES_MAGIC   0x334e414cu          /* "LAN3" */
#define LANES_COLS    1024                 /* wider plots are not drawn on */
#define LANES_ANN     96                   /* decoded items shown */
#define LANES_PX_DIV  50                   /* phoenix: pixels a division (770 = 15.4 div) */

enum { LN_INFO, LN_WARN, LN_ERR, LN_OK };            /* status colours */
enum { LN_UNALIGNED, LN_ALIGNED };                  /* how the lanes sit against CH1/CH2 */
enum { LN_POS_BOTTOM, LN_POS_TOP };

typedef struct {
    int16_t x0, x1;                      /* columns */
    uint8_t row, kind;                   /* row: channel; kind: LA_ANN_* (dsomod.h) */
    char text[10];
} lanes_ann_t;

/* phoenix's side, written by pla.c whenever it draws a frame */
typedef struct {
    volatile uint32_t seq;
    volatile uint32_t alive;
    uint32_t frames;                     /* new wave frames seen (not reblits) */
    int32_t ok;                          /* 1: phoenix 20250418's horizontal getters found */
    int64_t tb_ps;                       /* time a division, ps */
    int64_t pos_ps;                      /* horizontal position: screen centre from the trigger, ps */
    int32_t hmode;                       /* phoenix's horizontal mode word */
    int32_t plot_w, plot_h;
    int32_t px_div;                      /* pixels a division */
    int32_t xy;                          /* the plot is in XY mode */
    volatile uint32_t arms;              /* phoenix armed the FPGA's next capture (0x7f) */
    int32_t pad[2];
} lanes_scope_t;

/* the analyzer's side, written by la_lanes.c */
typedef struct {
    volatile uint32_t seq;
    volatile uint32_t alive;
    uint16_t ttl;                        /* seconds */
    uint8_t show;                        /* 0: draw nothing */
    uint8_t mask;                        /* channels shown: bit c = Dc */
    uint8_t align;                       /* LN_UNALIGNED, ... */
    uint8_t lane_h;                      /* pixels a lane */
    uint8_t place;                       /* LN_POS_* */
    uint8_t status_kind;                 /* LN_* */
    int16_t ncol;                        /* columns the data was made for (plot_w) */
    int16_t x0, x1;                      /* columns with samples: x0 <= x < x1 */
    int16_t trig_x;                      /* the analyzer's trigger, -1: none on the screen */
    int16_t nann;
    uint32_t rate, nsamp;                /* the capture shown */
    uint32_t capture;                    /* captures so far */
    int64_t tb_ps, pos_ps;               /* the time base the columns were made for */
    int32_t align_ns;                    /* LN_ALIGNED: the offset applied (set ext_offset), ns */
    int16_t bus;                         /* 1: a row for the decoded bytes under the lanes */
    int16_t pad;
    uint32_t arms;                       /* LN_ALIGNED: for frames of the capture read before this arm */
    char status[80];                     /* e.g. "1 MSa/s, not time-aligned with CH1/CH2" */
    uint8_t hi[LANES_COLS], lo[LANES_COLS];
    lanes_ann_t ann[LANES_ANN];
} lanes_la_t;

typedef struct {
    uint32_t magic, size;                /* LANES_MAGIC, sizeof(lanes_t) */
    lanes_scope_t scope;
    lanes_la_t la;
} lanes_t;
