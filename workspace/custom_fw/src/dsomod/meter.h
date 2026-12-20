/* meter.h - the LCR meter, the impedance graph, the part tester and the
 * voltmeter: what the job (meter.c, meter_sweep.c, meter_part.c) and its
 * screen (meter_ui.c) share. docs/METER.md */
#pragma once
#include "ui.h"
#include "mcalc.h"
#include "mpart.h"
#include "mouse.h"

enum { MT_LCR, MT_VOLT, MT_SWEEP, MT_PART, MT_N };
extern const char *const MT_MODE[MT_N], *const MT_TITLE[MT_N];      /* "sweep", "Impedance" */
enum { VF_DC, VF_AC, VF_ACDC, VF_OFF, VF_N };
#define MC_LEVELS 6
extern const double MT_LEVEL[MC_LEVELS];         /* Vpp of the generator, open */

/* the impedance graph: what it shows, its range, its points */
enum { SH_Z, SH_RX, SH_C, SH_L, SH_N };
#define MC_FROM 6
#define MC_TO   5
extern const char *const MT_SHOW[SH_N];
extern const double MT_FROM[MC_FROM], MT_TO[MC_TO];
extern const int MT_POINTS[4];
extern const double MT_DRIVE[3];                             /* Vpp of the part tester */

#define MT_HINT 0.8                      /* a point of the impedance graph with more error than this is only a hint */

/* /etc/dsomod/meter.conf */
typedef struct {
    int mode;
    int fn, freq, level, ri, place, circuit, speed;          /* the LCR meter */
    int vfn[2], range;                                       /* the voltmeter; range 0: auto, else step + 1 */
    int show, from, to, points, repeat;                      /* the impedance graph */
    int drive;                                               /* the part tester */
} meter_set_t;

enum { LS_START, LS_OK, LS_NOPART, LS_NOSIGNAL, LS_OVER,
       LS_SMALL,                                             /* far less than the resistor can measure */
       LS_WIRING };                                          /* no part does that: channels swapped, another signal */
typedef struct {
    int st;
    mc_part_t p;
    double f, vx, ix, unc, loss;                             /* volts and amperes at the part, rms; mc_unc()'s two */
    int best;                                                /* the resistor that fits better, -1: this one */
    double uv;                                               /* error of the C, L or R shown, a share; unc: of Z */
    int rel;
    double ref;                                              /* the relative value's reference */
} lcr_view_t;

typedef struct {
    int st, step;                                            /* LS_*; V/div step in use */
    double v, dc, ac, acdc, vpp, hz;                         /* volts; hz 0: none */
    double lo, hi, sum; unsigned n;                          /* min, max, mean since the reset */
    int rel;
    double ref;
    int mstep;                           /* lo, hi: the highest V/div step they were read at */
} volt_view_t;

/* the impedance graph */
#define SW_MAX 193
enum { SW_START, SW_RUN, SW_DONE, SW_NOSIGNAL, SW_OVER };
typedef struct {
    int state, n, done;                                      /* points of the graph, measured so far */
    mc_pt_t p[SW_MAX];                                       /* low to high; unc < 0: not yet */
    double f0, f1;                                           /* the range shown */
    int zoomed;
    int cur;                                                 /* the cursor's point */
    mc_res_t res[3];
    int nres;
    double secs;                                             /* what the sweep took */
} sweep_view_t;

/* the part tester */
enum { PS_START, PS_LIVE, PS_WORK, PS_NOSIGNAL, PS_OVER, PS_WIRING };
enum { TR_12, TR_13, TR_23, TR_GAIN, TR_GAIN2, TR_GATE, TR_GATE2, TR_DONE };     /* the transistor's steps */
typedef struct {
    int three;                                               /* Test: Transistor */
    int state;
    pt_curve_t c;                                            /* the curve on the screen */
    pt_look_t look;
    pt_two_t two;                                            /* two leads: what it is */
    int known;                                               /* two.kind holds */
    mc_part_t rlc;                                           /* R, C, L: the reading at f */
    double f, unc;
    double loss, loss_f, loss_lim;                           /* C, L: ohms in series with it, where they were read, the least that could be told */
    /* three leads */
    int step;                                                /* TR_* */
    pt_three_t tr;
    double hfe, ic, vth;                                     /* 0: not known */
    int guess;                                               /* emitter and collector are the drops' guess only */
} part_view_t;

/* what the middle of the screen shows */
enum { PG_MAIN, PG_CAL, PG_WIZ };
enum { WZ_CHANNELS, WZ_OPEN, WZ_SHORT, WZ_RES, WZ_ZERO, WZ_GAIN, WZ_CLEAR, WZ_N };
enum { WS_ASK, WS_RUN, WS_DONE, WS_FAIL, WS_EDIT };
#define WZ_LINES 11
typedef struct {
    int kind, state, ch;                                     /* WZ_*, WS_*; ch: the channel of WZ_GAIN, the resistor of WZ_RES */
    int done, total;                                         /* progress */
    char now[64];
    char line[WZ_LINES][72];                                 /* the result or the reason */
    int nline;
    double val, step;                                        /* WS_EDIT: the number and the digit the knob turns */
} wiz_t;

#define MENU_ITEMS 5
typedef struct {
    char title[20], page[8];
    struct { char label[20], value[20]; int on, action; } it[MENU_ITEMS];
    int sel;                                                 /* its list is open, -1: none */
    int nlist, cur;
    char list[13][20];
} menu_t;

typedef struct {
    int page;
    int hold, busy, has_gen, probe[2];
    int other;                                               /* nothing of the generator on CH1, but another signal */
    uint8_t gok[2];                                          /* Gain is done with this channel's Probe setting */
    lcr_view_t l;
    volt_view_t v[2];
    sweep_view_t sw;
    part_view_t pt;
    char file[96];                                           /* the CSV file being written */
    wiz_t w;
    menu_t m;
    char msg[96];
    int msg_kind;                                            /* 0 a hint, 1 good, 2 a warning, 3 an error */
} meter_view_t;

/* meter_ui.c. all: everything, else only the readings and the messages */
int  mui_open(void);
void mui_close(void);
void mui_draw(const meter_set_t *s, const meter_view_t *v, const mc_cal_t *c, int all);
void mui_status(const char *text);                           /* a line in the middle: starting, closing */
fb_t *mui_fb(void);
/* the places a mouse finds in what was drawn: the soft keys, the page, an
 * entry of the open list, beside the list, V0 push, MENU, the impedance
 * graph, a resonance, a card of the screen (the LCR meter's reading and
 * settings, a channel of the voltmeter), a line of Calibrate */
enum { MS_KEY = 1, MS_PAGE = 10, MS_OUT, MS_PUSH, MS_MENU, MS_PLOT, MS_RES = 20, MS_LIST = 30, MS_CARD = 50, MS_CAL = 60 };
void mui_spots(mouse_t *m, const meter_set_t *s, const meter_view_t *v);
double mui_plot_f(const sweep_view_t *w, int x);             /* the frequency at this place of the graph */

/* names the job and the screen use (meter_ui.c) */
void mt_hz(double f, char *b, size_t n);                     /* "1 kHz" */
void mt_ohm(double r, char *b, size_t n);                    /* "1 kΩ" */
void mt_vdiv(int step, int probe, char *b, size_t n);        /* "20 mV" */
extern const char *const MT_FN[MF_N], *const MT_CIRC[MM_N], *const MT_VF[VF_N];
/* the two values of a measurement: "Cs", 9.98e-8, "F" and "D", 0.012, "" */
typedef struct { char name[8]; const char *what; double v; const char *unit; int lo, hi; } mt_val_t;
void mt_values(const mc_part_t *p, mt_val_t *a, mt_val_t *b);
