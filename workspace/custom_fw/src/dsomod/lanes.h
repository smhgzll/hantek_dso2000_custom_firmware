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
 * writer says "aligned" (and how well), the lanes only share the screen's
 * time scale: the analyzer's own trigger sits where phoenix's trigger is,
 * and pla.c says on the screen that they are not time-aligned.
 */
#pragma once
#include <stdint.h>

#define LANES_PATH    "/tmp/dsomod-lanes"
#define LANES_MAGIC   0x324e414cu          /* "LAN2" */
#define LANES_COLS    1024                 /* wider plots are not drawn on */
#define LANES_ANN     96                   /* decoded items shown */
#define LANES_REF_E   64                   /* reference channel edges (alignment) */
#define LANES_PX_DIV  50                   /* phoenix: pixels a division (770 = 15.4 div) */

enum { LN_INFO, LN_WARN, LN_ERR, LN_OK };            /* status colours */
enum { LN_UNALIGNED, LN_ALIGNED, LN_ESTIMATED };      /* how the lanes sit against CH1/CH2 */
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
    int32_t pad[3];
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
    int32_t align_ns;                    /* LN_ALIGNED / LN_ESTIMATED: uncertainty, ns */
    int16_t bus;                         /* 1: a row for the decoded bytes under the lanes */
    int16_t pad;
    char status[80];                     /* e.g. "1 MSa/s, not time-aligned with CH1/CH2" */
    uint8_t hi[LANES_COLS], lo[LANES_COLS];
    lanes_ann_t ann[LANES_ANN];
} lanes_la_t;

typedef struct {
    uint32_t magic, size;                /* LANES_MAGIC, sizeof(lanes_t) */
    lanes_scope_t scope;
    lanes_la_t la;
} lanes_t;
