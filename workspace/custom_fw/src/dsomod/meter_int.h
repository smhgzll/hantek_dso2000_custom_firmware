/* meter_int.h - what the files of the meter's job share: meter.c (the scope,
 * the LCR meter, the voltmeter, the keys), meter_sweep.c (the impedance
 * graph) and meter_part.c (the part tester). */
#pragma once
#include "meter.h"
#include "mpart.h"
#include "instr.h"
#include "spec_shm.h"
#include <stdio.h>

#define S         mt_S
#define V         mt_V
#define CAL       mt_CAL
#define g_restart mt_restart
#define g_dirty   mt_dirty
#define g_is      mt_is
#define g_want    mt_want
#define g_fr      mt_fr

extern meter_set_t S;
extern meter_view_t V;
extern mc_cal_t CAL[MC_NP];               /* one for each Probe setting (mcalc.h) */
#define CV(c) (CAL[mc_probe_n(V.probe[c])])   /* this channel's */
#define C     CV(1)                       /* the LCR meter's: both channels have the same */
extern volatile int g_restart;            /* a setting changed: the reading in progress is void */
extern int g_dirty;                       /* 1 the readings, 2 everything */
extern int mt_soon;                       /* with g_dirty 1: at once */

/* what phoenix has been told, and what it should be */
typedef struct { double tb, f, vpp, off; int s[2], ac, dc_gen, gen, lvl[2], full[2], settle; } acq_t;      /* lvl: the trigger levels, codes; full: without the 20 MHz limit; settle: us after a change, at least */
extern acq_t g_is, g_want;
extern spec_frame_t g_fr;                 /* the last record */
extern const int MT_RECS[3];              /* records a reading, by Speed */

/* say: how the reading stands, with each one anew. mt_answer: what a key did, which stays for three seconds */
void mt_say(int kind, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
void mt_answer(int kind, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
void mt_want_as_is(void);
void mt_apply(void);                      /* sends what differs of g_want */
int  mt_frame(int ms);                    /* the next record that belongs to the settings: 1 yes */
double mt_frame_rate(int *n);             /* samples a second, and how many there are */
int  mt_fit(int pk, int s, int top);      /* the V/div step for a channel whose largest sample is pk at step s */
/* CH1 does not have the generator's signal: says so. pp, volts: what is there instead, from its lowest to its highest
 * sample in codes and in volts, vpp: what the generator gives */
void mt_no_signal(double pp, double volts, double vpp);
void mt_say_again(void);                  /* no record fits: send every setting again */
int  mt_gone(void);                       /* a setting, a key or the end: the reading is void */
int  mt_beside(int (*fn)(void));          /* in a child, the job's heartbeat goes on */
void mt_last_write(int now);
void mt_list_close(void);

/* one ratio V2/V1 out of recs records at the wanted settings, at the place fi
 * of the calibration. range: choose V/div. LS_OK, LS_NOSIGNAL, LS_OVER;
 * LS_START: interrupted or no record */
typedef struct { cpx r, a1, a2; double noise, wild, pp, vp; int n; } ratio_t;      /* wild: what of CH2 is not this sine, as a share of CH1's; pp, vp: LS_NOSIGNAL, what CH1 has (mt_no_signal) */
#define MT_WILD 0.08                      /* more of CH2 than this is no noise */
int  mt_ratio(int fi, int recs, int range, int raw, ratio_t *o);
double mt_tb(double f);                   /* the time base that shows 6 to 15 periods */
int  mt_tb_fits(double t, double f);      /* 5 periods and more on the screen, 25 samples and more in each */
int  mt_step(double volts, int ch);       /* the V/div step for a channel that will have so many volts at the peak */

/* meter_sweep.c */
void sweep_again(void);                   /* from the start: the range or a setting changed */
void sweep_read(void);                    /* one point */
void sweep_range(double f0, double f1);
void sweep_zoom(int in);                /* about the cursor */
void sweep_zoom_at(double f, int in);    /* f stays where it is on the graph */
void sweep_cursor(int by);                /* by so many points; 0: the next resonance */
void sweep_at(double f);                  /* to the point there */
int  sweep_csv(void);
void sweep_last(FILE *f);

/* meter_part.c */
void part_again(void);
void part_read(void);
int  part_key(int code);                  /* 1: it was for the transistor's steps */
int  part_csv(void);
void part_last(FILE *f);
