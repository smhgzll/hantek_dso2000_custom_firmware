/* spec_emi.h - EMI pre-compliance detectors for dsomod's spectrum analyzer:
 * the CISPR band table, the IF envelope through a Gaussian filter of the
 * band's 6 dB bandwidth, and the peak, quasi-peak (QP) and CISPR-average
 * detectors on that envelope. Pure C (no phoenix or dsomod dependencies):
 * tests/spectrum/test_emi.py runs it on a PC.
 *
 * PRE-COMPLIANCE ONLY. This is not a CISPR 16-1-1 measuring receiver and
 * its readings are not compliance measurements. The band table and the QP
 * model follow tests/spectrum/reference/cispr.json, whose values come from
 * public sources and recalled figures (the standard's text was not read).
 * The scope's 8-bit converter limits the dynamic range, and one record
 * (at most 40000 samples: 0.16 to 0.64 ms in band B) is far shorter than
 * the detectors' time constants (1 to 550 ms): the QP and average readings
 * of a record assume the record repeats (see semi_detect).
 *
 * The QP model (cispr.json "qp_model"): a Gaussian IF filter of 6 dB
 * bandwidth B6 (impulse bandwidth B_imp = 1.0645 B6), a diode detector
 * charging C through Rc and discharged through Rd with (Rc || Rd) C = the
 * charge time constant and Rd C = the discharge time constant, and a
 * critically damped meter 1 / (1 + s Tm)^2. Calibrated so that a steady
 * sine of V rms reads V rms. That model's pulse response is close to the
 * commonly quoted CISPR table at high repetition rates but reads isolated
 * and slow pulses 2 to 4 dB low in bands B and C/D (cispr.json,
 * "model_minus_recalled_db"). SEMI_QP_RECT selects the same detector with
 * the diode rectifying the IF carrier (charging current averaged over a
 * carrier cycle, Rc set by the charge time constant's definition): its
 * pulse response is within +-2 dB of that table at every rate in all
 * three bands (worst +1.86 dB, band C/D at 1 Hz) and its calibration
 * pulses read 65.4 / 66.1 / 66.2 dB(uV) for 66 (test_emi.py prints both
 * models).
 *
 * Units: seconds, Hz, volts. Envelopes are peak volts (a sine of V rms
 * gives sqrt(2) V); readings are rms-equivalent volts (a sine of V rms
 * reads V on all three detectors).
 */
#pragma once
#include <stdint.h>
#include "sfft.h"

enum { SEMI_A = 1, SEMI_B, SEMI_C };   /* CISPR bands A, B, C/D (the analyzer's EMI_A .. EMI_C) */
/* or'ed into the band of semi_detect, semi_qp_run and semi_qp_pulse: the
 * QP detector as a rectifier on the IF carrier instead of cispr.json's
 * linear envelope detector (see above) */
#define SEMI_QP_RECT 0x100

typedef struct {
    const char *name;      /* "A", "B", "C/D" */
    double f_lo, f_hi;     /* the band, Hz */
    double rbw6;           /* IF bandwidth at -6 dB, Hz */
    double tc_charge;      /* QP detector charge time constant, s */
    double tc_discharge;   /* QP detector discharge time constant, s */
    double tm_meter;       /* QP meter (critically damped) time constant, s */
    double tm_avg;         /* CISPR-average meter time constant, s */
} semi_band_t;

/* NULL for an unknown band (flags such as SEMI_QP_RECT are ignored) */
const semi_band_t *semi_band(int band);

/* impulse bandwidth of the Gaussian filter of 6 dB bandwidth bw6:
 * sqrt(pi) / (2 sqrt(ln 2)) bw6 = 1.0645 bw6 */
double semi_bimp(double bw6);

/* ------------------------------------------------------------ envelope */
/* The Gaussian's taps are cut at +-SEMI_GAUSS_K / B_imp (there the impulse
 * response is exp(-pi K^2) = -61 dB of its peak; the cut adds less than
 * 2e-4 of the peak to the frequency response). The filter needs
 * 2 K / B_imp = 2.82 / B6 of record and the DDC's low-pass a little more
 * (about 0.03 / B6): 2.85 / B6 for the first envelope value, 315 us in
 * band B (19713 samples at 62.5 MSa/s), 14.2 ms in band A, 23.6 us in
 * band C/D. */
#define SEMI_GAUSS_K 1.5

typedef struct {
    int n;                 /* record length planned for */
    double fs, bw6;
    int D;                 /* the DDC's decimation: its output rate fs / D is 256 to 512 bw6
                              (D = 1 below 512 bw6) */
    int R;                 /* the Gaussian runs at every R-th DDC output: the envelope's rate
                              fs / (D R) is 32 to 64 bw6 (R = 1 below 64 bw6) */
    int G;                 /* Gaussian taps (odd) at fs / D */
    int nd;                /* DDC outputs per record */
    int ne;                /* envelope values per record (0: the record is too short) */
    double dt;             /* envelope spacing, s (D R / fs) */
    double t0;             /* time of env[0] after x[0], s (the filters' delays) */
    sddc_t ddc;
    int32_t *g;            /* G Gaussian taps, Q30, sum 2^30 */
    int16_t *xs;           /* the record scaled up to fill int16 */
    int32_t *iq;           /* nd complex DDC outputs */
} semi_env_t;

/* the plan without memory: envelope values a record of n samples gives
 * (0: too short for bw6), their spacing *dt and the time of the first *t0
 * (either pointer may be NULL); -1 for bad arguments (fs < 4 bw6
 * included) */
int  semi_env_plan(int n, double fs, double bw6, double *dt, double *t0);
/* the shortest record (samples) that gives one envelope value; -1 bad args */
int  semi_env_min_n(double fs, double bw6);

/* a reusable envelope context for records of n samples at fs: the DDC's
 * and the Gaussian's taps (about 2000 sines and exponentials in double:
 * some 10 ms on the scope) are made once per scan, not per frequency. RAM:
 * 2 n bytes for the scaled record, 8 n / D for the DDC's output, 4 G for
 * the taps (about 100 KB for 40000 samples). 0 ok (e->ne may be 0: too
 * short), -1 bad arguments or no memory */
int  semi_env_init(semi_env_t *e, int n, double fs, double bw6);
/* the envelope around f (Hz) of the record x (e->n samples, vpc volts per
 * unit) into env (at most max values); returns how many */
int  semi_env_run(semi_env_t *e, const int16_t *x, double vpc, double f, float *env, int max);
void semi_env_free(semi_env_t *e);

/* the IF envelope around f: a Gaussian filter of 6 dB bandwidth bw6 (the
 * CISPR filter shape), fixed-point mix + decimation over the record, then
 * the Gaussian filter on the decimated values; env in volts (a sine of
 * V rms at f gives sqrt(2) V), *dt its sample interval; only the samples
 * where the filter is fully inside the record; returns how many (0: the
 * record is too short for bw6, -1: bad arguments or no memory). One-shot
 * semi_env_init + semi_env_run + semi_env_free. */
int  semi_envelope(const int16_t *x, int n, double fs, double vpc, double f, double bw6,
                   float *env, int max, double *dt);

/* ------------------------------------------------------------ detectors */
#define SEMI_STEADY_DB  1.0    /* an envelope within this of its peak is steady (CW) */
#define SEMI_PERIOD_R   0.9    /* autocorrelation needed to call the envelope repetitive */

typedef struct {
    double peak, qp, cavg;      /* volts rms-equivalent (a sine of V rms reads V rms on all three) */
    int qp_ok;                  /* the QP value is meaningful (see below) */
    double period_s;            /* the envelope's repetition period found in the record, 0 none */
    double record_s;            /* the envelope's valid length */
    char why[80];               /* why qp_ok = 0 */
    /* additions */
    int periods;                /* whole periods the loop was cut to (0: steady, or none found) */
    double corr;                /* the autocorrelation at the period found (0 none) */
} semi_det_t;

/* the detectors on an envelope (semi_envelope's): peak = the largest value;
 * QP = the charge/discharge detector and meter run on the envelope
 * repeated end to end until the meter is steady; CAvg = the linear
 * average of the envelope through the meter (tm_avg), on the same loop.
 * The record is treated as one period of a repetitive signal. That is only
 * valid (qp_ok = 1) when the envelope is steady (within SEMI_STEADY_DB of
 * its peak: CW) or when the record holds at least two whole periods of its
 * repetition (found by autocorrelation, SEMI_PERIOD_R); the loop is then
 * cut to whole periods. Otherwise (a single burst, noise, modulation
 * slower than half the record) qp_ok = 0, why says so, and qp and cavg
 * are what the record would read if it repeated end to end. The steady
 * state is solved directly (no simulated seconds): a few thousand detector
 * steps per record. Returns 0, -1 for bad arguments. */
int  semi_detect(const float *env, int n, double dt, int band, semi_det_t *d);

/* the QP detector + meter alone on an envelope that already spans enough
 * time (for the tests and for long recordings): env is run loops times end
 * to end from rest; returns the reading (V rms equivalent): the largest
 * meter output in the last loop (over the whole run when loops = 1).
 * loops = 0: env is one period of a repetitive signal and the periodic
 * steady state is solved directly (as semi_detect does). Double precision
 * states: about 10 soft-float operations per sample on the scope. */
double semi_qp_run(const float *env, int n, double dt, int band, int loops);

/* the same model for a CISPR-style impulse train that no record can hold:
 * impulses whose IF envelope, each alone, peaks at peak (volts, as
 * semi_envelope's: 2 A B_imp for an impulse of area A; the envelope is
 * peak exp(-pi (B_imp t)^2)) repeated at rep_hz (0: one isolated
 * impulse); returns the QP reading (V rms equivalent). Where impulses
 * overlap in the IF filter they add in phase (tuned to a line of the
 * train). For a pre-compliance estimate when the repetition rate is known
 * (from successive captures or from the user): the peak of one impulse in
 * a record and the rate give the QP a receiver would show. At most about
 * 20000 soft-float steps. */
double semi_qp_pulse(double peak, double rep_hz, int band);
