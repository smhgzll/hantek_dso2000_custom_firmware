/* mpart.h - the part tester's arithmetic (meter_part.c): the current through
 * a part against its voltage, and what kind of part does that. No SCPI, no
 * screen. docs/METER.md, "Part Tester"; tests: make test-meter
 * (tests/meter/mpart_test.c). */
#pragma once
#include "mcalc.h"

/* ---------------------------------------------------------- the curve */
#define PT_N 128                         /* points of one period of the generator's sine */
typedef struct {
    int n;                               /* records in it */
    double s1[PT_N], s2[PT_N];           /* sums of volts */
    int k[PT_N];
    double v1;                           /* the generator's peak, sum */
    double wild;                         /* CH2: how far the samples of one place in the period are apart: volts^2, sum */
} pt_acc_t;
typedef struct {
    int n;                               /* PT_N, 0: none */
    float v[PT_N], i[PT_N];              /* at the part: volts, amperes; from the sine's rising zero on */
    double v1;                           /* the generator's side: peak volts (without its offset) */
    double r;                            /* the known resistor */
    double nv, ni;                       /* noise of one point, rms */
    double wild;                         /* CH2 does not repeat with the generator: volts rms */
} pt_curve_t;
/* a record of both channels (codes) into the sums: k volts a code, z codes at
 * 0 V. w: radians a sample. 0 ok */
int  pt_fold(pt_acc_t *a, const int16_t *x1, const int16_t *x2, int n, double w, const double k[2], const double z[2]);
/* r: the known resistor, rin: CH2's input resistance */
void pt_curve(const pt_acc_t *a, double r, double rin, pt_curve_t *c);

typedef struct {
    int linear;                          /* a resistor, capacitor or coil (or nothing): the current is a sine too */
    int on[2];                           /* not linear: it conducts with the lead above ground [0], below [1] */
    double z, deg;                       /* linear: volts / amperes */
    double dz;                           /* what noise makes of z, ohms */
    double imax[2];                      /* amperes, both > 0 */
    double bent;                         /* how far from a sine: share */
} pt_look_t;
void pt_look(const pt_curve_t *c, pt_look_t *o);
/* the volts at a current. dir 0: the lead above ground, 1: below. i: amperes
 * wanted (0: 1 mA, or what there is); returns volts > 0, *at: the current it
 * was read at; 0: it does not conduct that much */
double pt_drop(const pt_curve_t *c, int dir, double i, double *at);

/* ------------------------------------------------- a part of two leads */
enum { PK_NOTHING, PK_SHORT, PK_R, PK_C, PK_L, PK_DIODE, PK_LED, PK_ZENER, PK_PAIR, PK_TVS, PK_N };
typedef struct {
    int kind;
    int dir;                             /* diodes: 0 the anode is on the lead (CH2), 1 on ground */
    double vf, iff;                      /* forward volts at that current */
    double vf01;                         /* and at 0.1 mA; 0: not known */
    double vz, iz;                       /* PK_ZENER, PK_PAIR, PK_TVS: the other way round */
    const char *what;                    /* "Silicon diode" */
    const char *note;                    /* NULL or a line */
} pt_two_t;
/* out of the forward and the backward drops (volts at amperes, 0: does not conduct) */
void pt_diode(const double v[2], const double i[2], const double v01[2], pt_two_t *o);
/* R, C or L: which of the readings at MC_F[0 .. MC_NF - 1] (st 0: none there)
 * says best what it is; -1: nothing there */
int  pt_rlc(const mc_part_t p[MC_NF], const double unc[MC_NF], const uint8_t st[MC_NF]);
/* the frequency to read next, or -1: that is enough. look: the curve at
 * 100 Hz, r: the known resistor, st: what a reading gave, best: for which
 * frequency mc_best_f() says that the part is read best, -1: not known yet */
enum { PR_NONE, PR_OK, PR_OPEN, PR_SHORT, PR_USELESS };
int  pt_next(const pt_look_t *look, double r, const mc_part_t p[MC_NF], const double unc[MC_NF], const uint8_t st[MC_NF], int best);

/* ----------------------------------------------- a part of three leads */
enum { P3_NOTHING, P3_NPN, P3_PNP, P3_MOS, P3_JFET_N, P3_JFET_P, P3_DUAL, P3_CHAIN, P3_DIODE, P3_POT, P3_SHORT, P3_CHARGED, P3_OTHER, P3_N };
typedef struct {
    double d[3][3];                      /* volts from pin a to pin b at about 1 mA; 0: does not conduct */
    double r[3][3];                      /* linear between a and b: ohms; 0: open or not linear */
} pt_net_t;
/* a curve measured with pin a on the lead and pin b on ground. open: more
 * ohms than this are none: two channels that differ look like many */
void pt_net_put(pt_net_t *t, int a, int b, const pt_curve_t *c, double open);
typedef struct {
    int kind;
    int b, c, e;                         /* pins 0..2: base, collector, emitter (c, e: a first guess);
                                          * MOS: gate, drain, source as N channel; JFET: gate, -, -;
                                          * P3_DIODE, P3_CHAIN: -, cathode, anode; P3_POT: the wiper is b */
    int damper;                          /* a diode across collector and emitter as well. Which of NPN and PNP
                                          * it is cannot be seen then: pt_other() makes the other one of it */
    double v[2];                         /* drops: b-e, b-c; MOS: the body diode */
    double ohm;                          /* P3_POT: end to end; JFET: the channel */
} pt_three_t;
void pt_three(const pt_net_t *t, pt_three_t *o);
void pt_other(pt_three_t *o);
/* collector on the lead, emitter on ground, rb between collector and base:
 * the gain at *ic; 0: it does not conduct */
double pt_hfe(const pt_curve_t *c, int pnp, double vbe, double rb, double *ic);
