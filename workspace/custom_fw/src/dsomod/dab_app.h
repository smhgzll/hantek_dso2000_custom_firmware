/* dab_app.h - between the DAB screen's job (dab_job.c) and its drawing
 * (dab_ui.c; tests/dab/ui_render.c draws it on a PC). docs/DAB.md */
#pragma once
#include "dab.h"
#include "mui.h"

#define DV_SPEC 600                         /* the picture of Band III: columns */
#define DV_F0   173.9e6                     /* from here */
#define DV_F1   240.3e6                     /* to here */
#define DV_ROWS 9                           /* stations that are on the screen at a time */

enum { DB_NEW, DB_NONE, DB_WEAK, DB_SIGNAL, DB_LIST, DB_DONE };     /* a block: not looked at; nothing; too weak; to be read; some of its list; all of it */
typedef struct {
    uint8_t state;
    float cn;                               /* measured, dB; -99 not yet */
    float level;                            /* over the quietest place of the band, dB */
    float seen[DAB_DIVS + 1];               /* measured with a divider (dab_plan()) */
    int lists, reads, vain;                 /* lists that came out right; records read; in a row without one */
    int frames, since;                      /* lists that were looked at; reads when its turn began */
    int still;                              /* lists in a row that brought nothing new */
    int looks;                              /* that showed something faint */
    uint8_t none[96];                       /* milliseconds of the 96 of a frame at which no list begins */
    int64_t frame_us, last_us;              /* when a list was sent, CLOCK_MONOTONIC as the records count it, 0 not known; when it was read last */
    double offset;                          /* Hz */
    dab_ens_t *e;                           /* once a list was read */
    int npt; int8_t pt[2 * DAB_PTS];        /* the carriers' turns in the last frame, for the picture */
} dab_blk_t;

enum { DP_SETUP, DP_LOOK, DP_READ, DP_IDLE, DP_PLAY };
typedef struct {
    int phase;
    dab_blk_t b[DAB_BLOCKS];
    int sel, now;                           /* the block that is shown; the one that is looked at or read, -1 none */
    int top, cur;                           /* the first station on the screen; the one that is chosen */
    int play, quality; uint32_t psid;       /* a station of block now: 1 is looked for, 2 plays; % of its packets that come right, -1 not known yet; which one */
    int input;                              /* 0 CH1, 1 CH2 */
    int over;                               /* the input is too strong */
    float spec[DV_SPEC], hi, lo;            /* Band III, dB; NAN: nothing; the picture's top and bottom */
    int have;                               /* it is there */
    double fs;                              /* the rate it was read at */
    int screen;                             /* DN_*: what the scope's screen shows */
    char pname[49]; float pcn; int kbps;    /* the station that plays: its name, signal and bit rate */
    char msg[112];
    int kind;                               /* of the message: 0 a hint, 1 good, 2 a warning, 3 an error */
    menu_t m;
} dab_view_t;

void dui_draw(const dab_view_t *v);         /* all of it */
void dui_top(const dab_view_t *v);          /* only the line at the top */
/* While a station plays: what is drawn is data on the display's lines, and that disturbs the reception (docs/DAB.md) */
enum { DN_FULL, DN_NAME };                  /* all of it; black with the station's name */
void dui_name(const dab_view_t *v, int all);        /* the second one; all: not only its line with the signal */
enum { DS_BLOCK = 100, DS_LIST = 150, DS_ROW = 160 };       /* the mouse: + block; the stations, + their row */
void dui_spots(mouse_t *m, const dab_view_t *v);
int  dui_rows(const dab_ens_t *e);          /* stations of an ensemble */
