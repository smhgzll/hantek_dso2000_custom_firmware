/* mcalc.h - the arithmetic of the LCR meter and the voltmeter (meter.c),
 * without the scope: sines out of samples, the part's impedance, what the
 * calibration knows, the texts of the values. docs/METER.md; tests:
 * make test-meter (tests/meter/mcalc_test.c). */
#pragma once
#include <complex.h>
#include <stddef.h>
#include <stdint.h>

typedef double _Complex cpx;

#define MC_CODES   25.0                  /* ADC codes a division */
#define MC_NF      6                     /* test frequencies */
#define MC_FX      MC_NF                 /* and one more place: any frequency, filled in by mc_cal_at() */
#define MC_NS      12                    /* V/div steps, 2 mV to 10 V at the BNC */
#define MC_NR      4                     /* known resistors */
extern const double MC_F[MC_NF], MC_VD[MC_NS], MC_R0[MC_NR];

/* ------------------------------------------------------------ samples */
typedef struct {
    cpx    a;                            /* the sine at w: amplitude and phase, codes (peak) */
    double mean, resid;                  /* codes; resid: rms of all that is not the sine */
    int    lo, hi, n;                    /* extremes; samples used (whole periods) */
} mc_sine_t;
/* w: radians a sample. 0 ok, -1 less than 3 periods or too many */
int mc_sine(const int16_t *x, int n, double w, mc_sine_t *o);

typedef struct { double mean, ac; int lo, hi; } mc_volt_t;      /* codes; ac: rms around the mean */
void mc_volt(const int16_t *x, int n, mc_volt_t *o);

/* --------------------------------------------------------- calibration */
enum { MC_GND, MC_TOP };                 /* the part: between CH2 and ground, or between CH1 and CH2 */
typedef struct {
    /* the channels against each other: how each one shows a sine at each
     * V/div and frequency, against CH1 at its first step (1 = the same) */
    int match;                           /* 2: the steps by the generator's settings, 1: by links only */
    cpx m[2][MC_NS][MC_NF + 1];
    uint8_t mok[2][MC_NS];
    /* without a part, and with the leads shorted: [place][resistor][frequency] */
    uint8_t ok_o[2][MC_NR], ok_s[2][MC_NR];
    cpx yo[2][MC_NR][MC_NF + 1], zs[2][MC_NR][MC_NF + 1];
    double fx;                           /* the frequency of MC_FX */
    double r[MC_NR];                     /* the resistors as measured with a multimeter */
    uint8_t rok[MC_NR];
    /* voltmeter */
    uint8_t zok[2], gok[2];
    double zero[2][MC_NS], noise[2][MC_NS];   /* codes with the input at 0 V: mean, rms */
    double gain[2][MC_NS];               /* volts = shown volts * gain */
} mc_cal_t;
/* One for each Probe setting: the probes' dividers and inputs are in the
 * comparison, in Open and Short and in the gain. The resistors and the
 * voltmeter's zero do not depend on it and are the same in all */
#define MC_NP 4
extern const int MC_PROBE[MC_NP];        /* 1X 10X 100X 1000X */
int  mc_probe_n(int probe);              /* its place in MC_PROBE */
void mc_cal_init(mc_cal_t c[MC_NP]);
int  mc_cal_load(mc_cal_t c[MC_NP], const char *path);       /* 0 ok; nothing usable: as init */
int  mc_cal_save(const mc_cal_t c[MC_NP], const char *path);
void mc_cal_share(mc_cal_t c[MC_NP], int from);              /* what does not depend on the probe, from one to all */
/* Any frequency: what the calibration knows there goes to the place MC_FX, out
 * of its neighbours. Between them and beyond: the size in log f, a phase as
 * what makes one (a / f: the coupling, b f: a delay), leads as their C or L */
void mc_cal_at(mc_cal_t *c, double f);
double mc_freq(const mc_cal_t *c, int f);                    /* of a place */
/* V2/V1 as it is, from the two amplitudes (codes) at steps s1, s2 */
cpx  mc_ratio(const mc_cal_t *c, cpx a1, cpx a2, int s1, int s2, int f);
/* The channel comparison, both channels on the generator. k < MC_MS: both at
 * step k; after that CH1 one step higher, for the MC_LINKS highest steps.
 * q[k] is A2 vd2 / (A1 vd1) of pair k.
 * amp[s]: the sine CH1 shows at step s, as a share of what the generator was
 * told to give (its own settings are the ruler that links the V/div steps);
 * 0: not known, the links count instead. The converter is not quite
 * straight, so the sine is about as many codes high at every step */
#define MC_MS      9                     /* compared: 2 mV to 1 V/div */
#define MC_LINKS   3
#define MC_PAIRS   (MC_MS + MC_LINKS)
void mc_pair(int k, int *s1, int *s2);
void mc_match(mc_cal_t *c, cpx q[MC_PAIRS][MC_NF], double amp[MC_MS][MC_NF]);
/* The generator's converter has 12 bits, its amplitude register cuts to whole
 * counts. a: phoenix's amplitude coefficient. The setting (Vpp) that surely
 * gives n counts of peak, n: the one closest below vpp */
double mc_gen_vpp(double vpp, double a, int *n);
#define MC_GEN_COUNT(a)  (3.5 / 2048 / (a))      /* volts a count */
/* CH2 against CH1 at step s: gain (1 = equal) and delay (s, CH2 later > 0) */
void mc_diff(const mc_cal_t *c, int s, double *gain, double *delay);

/* ------------------------------------------------------- the impedance */
/* r = V2/V1, place MC_GND or MC_TOP, ri: the resistor, f: the frequency,
 * probe: 1, 10 ...; raw: without the open and short corrections */
cpx  mc_z(const mc_cal_t *c, cpx r, int place, int ri, int f, double probe, int raw);
/* the share by which |Z| can be wrong (0.01 = 1 %), an estimate: the
 * channels' difference, the resistor, the noise of r, and what a hand or a
 * bent lead changes since Open and Short (or all of it without them). loss: the part of
 * it that can turn Z, rad: a smaller D cannot be told from none */
double mc_unc(const mc_cal_t *c, cpx r, double rnoise, int place, int ri, int f, int s1, int s2, double probe, double *loss);
/* the resistor whose "open", part to ground, tells CH2's input; -1: none */
int mc_open_gnd(const mc_cal_t *c, int ri);
/* The open (siemens) or shorted (ohms) leads as measured, err: how far each
 * may be off. A part below that is noise: the reactive one then follows from
 * the next higher frequency (the leads' capacitance or inductance is one
 * for all), the real one is taken as 0 */
void mc_leads(cpx v[MC_NF], const double err[MC_NF]);

/* the impedance graph: a point of it (unc < 0: not measured; own: the error of
 * the part with its leads, where unc counts leads nobody has measured as an
 * error), and what its curve goes through: the frequencies at which the part is neither coil nor
 * capacitor. par 0: the smallest |Z| (in series), 1: the largest */
typedef struct { float f, re, im, unc, own; } mc_pt_t;
typedef struct { double f, z, q; int par; } mc_res_t;
int mc_resonances(const mc_pt_t *p, int n, mc_res_t *o, int max);

enum { MF_AUTO, MF_C, MF_L, MF_R, MF_Z, MF_N };        /* what is shown */
enum { MM_AUTO, MM_SER, MM_PAR, MM_N };                /* equivalent circuit */
typedef struct {
    int fn, par;                         /* MF_C, MF_L, MF_R, MF_Z; 1: parallel */
    double c, l, r;                      /* of that circuit (r: series or parallel) */
    double rs, xs, az, deg, d, q;
} mc_part_t;
void mc_part(cpx z, double f, int fn, int mode, int was, mc_part_t *o);
double mc_shown_unc(const mc_part_t *p, double unc);     /* of the C, L or R shown; unc: of Z */
cpx mc_r_of(const mc_cal_t *c, cpx z, int place, int ri, int f, double probe);       /* mc_z the other way round */
/* the frequency at which a coil or a capacitor is read clearly better, or f;
 * the resistor with which any part is, or ri */
int mc_best_f(const mc_cal_t *c, const mc_part_t *p, int place, int ri, int f, double v1, double probe);
int mc_best_r(const mc_cal_t *c, const mc_part_t *p, int place, int ri, int f, double v1, double probe);
int mc_impossible(cpx z, double unc);    /* gives power back: no part does */

/* ------------------------------------------------------------- texts */
/* v with dig digits and a prefix: "99.87", "n". lo, hi: the prefixes'
 * exponents allowed (-12 ... 6) */
void mc_fmt(double v, int dig, int lo, int hi, char num[16], char pre[4]);
/* volts with the digits a range has: the last one is about 1/60 code */
void mc_fmt_volts(double v, double vdiv, char num[16], char unit[4]);
