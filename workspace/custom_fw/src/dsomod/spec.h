/* spec.h - dsomod's spectrum analyzer (the "dsomod spectrum" job and its
 * helpers): spec.c (commands, settings), spec_job.c (the job), spec_ui.c
 * (the screen), spec_io.c (files: CSV, JSON, SigMF, calibration, limit
 * lines), spec_tg.c (tracking generator), spec_scpi.c (:SPECtrum:
 * commands, the web page's JSON).
 * The engine underneath: sfft.h, spec_dsp.h, spec_meas.h, spec_emi.h,
 * spec_vsa.h (pure C, tested on a PC by tests/spectrum).
 * docs/SPECTRUM_ARCHITECTURE.md.
 */
#pragma once
#include "dsomod.h"
#include "sfft.h"
#include "spec_dsp.h"
#include "spec_meas.h"
#include "spec_emi.h"
#include "spec_vsa.h"
#include "spec_shm.h"

#define SPEC_STATE   "/tmp/dsomod-spec.state"   /* settings, KEY=VALUE (menu items read them) */
#define SPEC_CONF    CONF_DIR "/spectrum.conf"  /* the settings kept across reboots */
#define SPEC_LOCK    "/tmp/dsomod-spec.lock"
#define SPEC_LAST    "/tmp/dsomod-spec.last"    /* the job's last results (CLI, SCPI, web) */
#define SPEC_CMD     "/tmp/dsomod-spec.cmd"     /* one-shot actions for the job, a line each */
#define SPEC_MENU    "/tmp/dsomod-spec.menu"    /* choice lists the job makes */
#define SPEC_TRACE   "/tmp/dsomod-spec.trace"   /* the last traces, binary (web /api/spec/trace) */
#define SPEC_CAL_DIR CONF_DIR "/spectrum-cal"   /* calibration profiles (CSV) */
#define SPEC_LIMIT   CONF_DIR "/spectrum-limit.csv"
#define SPEC_SPURMAP CONF_DIR "/spectrum-spurs.csv"
#define SPEC_REFFILE CONF_DIR "/spectrum-ref.csv"
#define SPEC_TGNORM  CONF_DIR "/spectrum-tgnorm.csv"

#define SPEC_TRACES  4
#define SPEC_MARKERS 8
#define SPEC_NPTS    800                        /* display points at most (the graph's width) */
#define SPEC_WF_ROWS 256
#define SPEC_DENS_H  480                        /* density rows at most (the graph's height) */
#define SPEC_CODES_DIV 25.0                     /* ADC codes a vertical division */
#define SPEC_PX_DIV  50.0                       /* plot pixels a division (both ways: 25 codes x 2 px) */
#define SPEC_DIVS_H  15.4                       /* horizontal divisions across the 770-pixel plot */
#define SPEC_TG_MAX  401
#define SPEC_ALIASES 16                         /* and of those the sampling folded down */
#define SPEC_HARMS   64                         /* harmonics marked on the graph at most */
#define SPEC_EMI_SIG 12                         /* EMI signal table rows */
#define SPEC_VSA_MAXN 65536                     /* VSA: samples analysed at most */

enum { SM_OFF, SM_CH1, SM_CH2, SM_BOTH };
enum { APP_SPEC, APP_TG, APP_EMI, APP_VSA, APP_N };
enum { TM_OFF, TM_WRITE, TM_MAXH, TM_MINH, TM_AVG, TM_VIEW, TM_N };
enum { VW_SPEC, VW_WF, VW_DENS, VW_TIME, VW_PEAKS, VW_MKRS, VW_N };
enum { MS_OFF, MS_CHP, MS_OBW, MS_XDB, MS_ACPR, MS_HARM, MS_NOISE, MS_IMD, MS_PN, MS_SPUR, MS_N };
enum { PR_FAST, PR_BAL, PR_HIRES, PR_N };
enum { MK_OFF, MK_NORMAL, MK_DELTA, MK_FIXED, MK_NOISE, MK_BAND, MK_N };
enum { TR_FREE, TR_POWER, TR_MASK, TR_PEAK, TR_N };
enum { SRC_LIVE, SRC_RECORD, SRC_FILE, SRC_SYNTH, SRC_N };
enum { HL_OFF, HL_NUMBERS, HL_INFO, HL_N };     /* the harmonics' labels */
enum { LA_NONE, LA_FREEZE, LA_SAVE, LA_N };
enum { EMI_OFF, EMI_A, EMI_B, EMI_C, EMI_N };   /* CISPR bands A 9-150 kHz, B 0.15-30 MHz, C 30-300 MHz */
enum { EL_OFF, EL_CLASSB, EL_CLASSA, EL_FILE, EL_N };   /* EMI limit line presets */
enum { PAL_RAINBOW, PAL_WARM, PAL_COOL, PAL_THERMAL, PAL_VIRIDIS, PAL_GRAY, PAL_THEME, PAL_N };
enum { TGM_RATIO, TGM_CH2, TGM_N };             /* TG: CH2/CH1, or CH2 against the generator's level */

extern const char *const SPEC_MODE_NAMES[4], *const SPEC_APP_NAMES[APP_N], *const SPEC_TM_NAMES[TM_N],
    *const SPEC_VW_NAMES[VW_N], *const SPEC_MS_NAMES[MS_N], *const SPEC_PR_NAMES[PR_N],
    *const SPEC_MK_NAMES[MK_N], *const SPEC_TR_NAMES[TR_N], *const SPEC_SRC_NAMES[SRC_N],
    *const SPEC_EMI_NAMES[EMI_N], *const SPEC_EL_NAMES[EL_N], *const SPEC_PAL_NAMES[PAL_N],
    *const SPEC_TGM_NAMES[TGM_N], *const SPEC_HL_NAMES[HL_N];

/* the settings: every one is a KEY=VALUE line of SPEC_STATE (spec.c's
 * table names them), so menu items, SCPI and the web page set them alike */
typedef struct {
    int mode, app, ext, win, fftn, det, avg, unit, view, meas, profile, src, dc;
    int trig, limit, limact, cal, mkr, autoacq, mktable;
    int trace[SPEC_TRACES];
    int mk_mode[SPEC_MARKERS], mk_ref[SPEC_MARKERS], mk_trace[SPEC_MARKERS];
    double mk_f[SPEC_MARKERS];
    int mk_track;
    int detail;             /* 1: records from the FPGA's memory, as long as the span wants them (pdeep.c) */
    int harm;               /* the harmonics on the graph: HL_* */
    double center, span, rbw, vbw, rref, ref, dbdiv, offset, trig_lvl;
    double chbw, acsp, acbw, obwpct, xdb, thresh, excursion;
    /* density (Rigol's names): persistence, infinite, palette, highest and
     * lowest density hue (% of spectra), curve non-linearity (0..100, 50 linear) */
    double d_pers_ms;
    int d_inf, palette, d_hi, d_lo, d_nl;
    /* waterfall: rows a spectrum, paused, the row looked at (0 newest) */
    int wf_rows, wf_pause, wf_sel;
    /* tracking generator */
    double tgstart, tgstop, tgamp;
    int tgpts, tglog, tgmode, tgnorm, tgcont;
    /* EMI */
    int emi, emilim;
    double emimargin;
    /* VSA */
    int vfmt, vlen;
    double vrate, valpha, vfc;
    char calname[32];
    char file[64];          /* the file source: a name on the USB stick (no path) */
} spec_set_t;

void spec_defaults(spec_set_t *s);
int  spec_load(spec_set_t *s, const char *path);     /* 0 ok (missing keys keep their value) */
int  spec_save(const spec_set_t *s, const char *path);
int  spec_set_key(spec_set_t *s, const char *key, const char *val);   /* 0 ok, -1 unknown, -2 bad value */
int  spec_get_key(const spec_set_t *s, const char *key, char *out, size_t n);
int  spec_keys(const char ***names);                  /* the keys, for the web page */
int  spec_key_desc(int i, char *out, size_t n);       /* "KEY type range|names" */
/* key i: name, type (i int, d number, n name list, s text), range or names */
int  spec_key_meta(int i, const char **key, char *type, double *lo, double *hi, const char *const **names, int *nn);

/* the acquisition behind a spectrum: what pspec.c's frame or the record was */
typedef struct {
    int ok;
    double fs;              /* sample rate of the samples used, Sa/s */
    double fs_acq;          /* phoenix's sample rate (:ACQuire:SRATe?) */
    double tdiv;            /* s/div */
    int depth;              /* memory depth, points; 0 unknown */
    int decim;              /* a band of the record: its decimation; 1: the samples themselves */
    double read_ms;         /* what reading it out of the FPGA took; 0: phoenix's samples */
    double vdiv[2], probe[2], vpc[2];   /* V/div (with the probe), volts a sample unit */
    int on[2];
    int n;                  /* samples a channel */
    int decimated;          /* the screen's samples are fewer than the record's */
    int interp;             /* phoenix drew more points than it took samples (50 ns/div and faster) */
    int clipped[2];
    int running;
    int64_t t_us;           /* when */
    uint32_t frame, missed; /* tap frame number; frames not analysed since the last */
    double frame_ms;        /* time between captures, measured (smoothed) */
    double rec_s;           /* signal time in one capture: n / fs */
    double duty;            /* rec_s / frame time: the share of time the analyzer sees */
    char model[24];
    double bw_nominal;      /* 100e6 / 150e6; 0 unknown */
    int has_gen;
} spec_acq_t;

/* one channel's analysis */
typedef struct {
    int on;
    float *P;               /* bins: V^2 per bin, calibration applied */
    float *Praw;            /* bins before the calibration */
    float *Pavg;            /* power average for the measurements */
    float *Mavg;            /* EMI: average of the magnitude (V), CISPR-average-like */
    float *Pmax;            /* EMI: peak hold (V^2) */
    int nbins, navg, nemi;
    spd_info_t info;
    double f0, df;          /* of bin 0 */
} spec_chan_t;

/* the tracking generator's sweep (spec_tg.c) */
typedef struct {
    int n, done, running, sweeps, passes, fails_last;
    double f[SPEC_TG_MAX], g_db[SPEC_TG_MAX], ph[SPEC_TG_MAX];
    uint8_t ok[SPEC_TG_MAX], fail[SPEC_TG_MAX];
    double norm[SPEC_TG_MAX];
    int norm_n;             /* points of the stored thru sweep (0 none) */
    double norm_f0, norm_f1;
    double il_db, max_db, f_max, bw3_lo, bw3_hi;   /* results */
    char msg[96];
    /* the sweep's state (spec_tg.c) */
    int phase, idx, tries, nsaved, nfresh, stale;
    int64_t t_set;
    double tdiv, vdiv[2];
    char saved[16][40];
} spec_tg_t;

/* an EMI signal: a peak of the peak-hold trace */
typedef struct {
    double f, peak, qp, cavg;       /* V rms equivalent */
    int qp_ok, trace;
    double lim_qp, lim_avg;         /* limits at f in dBuV (NAN: none) */
    char why[48];
} spec_emisig_t;

/* the screen's model: what spec_ui.c draws */
typedef struct {
    int w, h;                           /* picture */
    int gx, gy, gw, gh;                 /* graph */
    int vis_w;                          /* the columns of it no menu covers; 0 not known */
    int tx, ty, tw, th;                 /* the table under the graph (th 0: none) */
    double f_lo, f_hi;                  /* the graph's frequency range (Hz) */
    double fmax_ok;                     /* above: extended (unverified) */
    double fmax_avail;                  /* fs / 2 */
    int npts;                           /* points across the graph (= gw) */
    float tr[SPEC_TRACES][SPEC_NPTS];   /* V^2 */
    int tr_on[SPEC_TRACES], tr_ch[SPEC_TRACES];
    float ref_tr[SPEC_NPTS];            /* stored reference trace (V^2, 0 none) */
    int ref_on;
    float lim_hi[SPEC_NPTS], lim_lo[SPEC_NPTS];   /* limit lines, V^2 (0: none) */
    int lim_on, lim_fail, lim_fails, lim_tests;
    int lim_n;                          /* the limit table's points (shown for the TG) */
    double lim_pf[8], lim_pa[8];
    /* waterfall: rows of display points in 0.5 dB steps above the row's own
     * base level (display unit), newest at wf_head */
    uint8_t *wf;
    float wf_base[SPEC_WF_ROWS];
    int64_t wf_t[SPEC_WF_ROWS];         /* the capture's time (us, monotonic) */
    uint8_t wf_gap[SPEC_WF_ROWS];       /* captures were missed before this row */
    int wf_n, wf_head, wf_npts;
    /* density: hits per graph pixel, Q8.8 (256 a hit), decayed with the
     * persistence; dens_ns: spectra counted, decayed alike */
    uint32_t *dens;
    int dens_w, dens_h;
    double dens_ns, dens_pmax, dens_pmin;
    /* time trace (zero span or the time view) */
    float time[SPEC_NPTS];
    int time_n;
    double time_span;
    /* text */
    char status[160], info[2][160], meas[10][72], warn[112];
    int nmeas;
    uint32_t meas_rgb[10];
    struct { double f, v; int on, mode, ref, valid; char txt[64]; } mk[SPEC_MARKERS];
    char peaks[8][64];
    int npeaks;
    /* the signal (its fundamental; 0 none) and its harmonics in view */
    double rbw;                         /* of the spectrum behind trace 1, Hz */
    double fund, fund_v2;
    int nharm;
    struct { int h; double f, v2; } harm[SPEC_HARMS];
    /* harmonics above half the sample rate, at the places the sampling put them: f there, ft really */
    int nalias;
    struct { int h; double f, ft, v2; } alias[SPEC_ALIASES];
    int clip, ext_on, stopped, rendered, synthetic;
    double fps;
    /* measurement overlays (bands drawn on the graph) */
    int nband;
    struct { double lo, hi; int kind; char label[16]; } band[7];   /* kind 0 main, 1 adjacent, 2 OBW */
    /* ACPR / channel power table */
    int acpr_ok, chp_ok;
    double acpr_main, acpr_lo[3], acpr_hi[3], chp_power, chp_psd;
    /* tracking generator, EMI, VSA */
    spec_tg_t *tg;
    int nemi;
    spec_emisig_t emi[SPEC_EMI_SIG];
    float emi_avg[SPEC_NPTS];           /* the CISPR-average-like trace (V^2) */
    float emi_lim_qp[SPEC_NPTS], emi_lim_avg[SPEC_NPTS];   /* V^2, 0 none */
    int emi_sel;
    svsa_res_t vsa;
    int vsa_ok, vsa_sync;
    char vsa_why[96];
    double vsa_ms;
} spec_view_t;

/* spec_ui.c */
int  sui_init(int w, int h);
void sui_free(void);
void sui_theme(void);                   /* re-read the theme's colours */
void sui_layout(spec_view_t *v, const spec_set_t *s, int w, int h);
void sui_render(const spec_view_t *v, const spec_set_t *s, uint16_t *out565);
double sui_wf_level(const spec_set_t *s, double v2);   /* the waterfall's level: always dB, 10 log10 V^2 for volts and watts */
double sui_wf_top(const spec_set_t *s);                /* and the reference in it */
double sui_level(const spec_set_t *s, double v2);   /* V^2 -> the display unit (+offset) */
double sui_v2(const spec_set_t *s, double level);   /* the display unit -> V^2 */
uint32_t sui_color(int which);          /* the theme's colour (TC_*), 0xRRGGBB as the panel shows it */
void sui_set_fs2(double v2_fs);         /* V^2 of a full-scale sine (dBFS) */
void sui_set_acq(const spec_acq_t *a);  /* the acquisition the header describes */
/* density colour of p (0..1 of the spectra) with the settings: 0 none */
int  sui_dens_index(const spec_set_t *s, double p, double pmin, double pmax);

/* spec_io.c */
int  sio_usb_name(const char *stem, const char *ext, char *path, size_t n);
int  sio_save_csv(const char *path, const spec_set_t *s, const spec_acq_t *a, const spec_chan_t *c, int ch);
int  sio_save_json(const char *path, const spec_set_t *s, const spec_acq_t *a, const spec_view_t *v);
int  sio_save_sigmf(const char *stem, const spec_acq_t *a, const int16_t *x, int n, int ch, double vpc,
                    char *err, size_t el);
int  sio_save_trace(const char *path, const spec_set_t *s, const spec_view_t *v);
int  sio_load_trace(const char *path, float *tr, int max);   /* a stored reference trace */
int  sio_load_limit(const char *path, double *f, double *hi, double *lo, int max);
int  sio_save_tg(const char *path, const spec_tg_t *t);
int  sio_load_tgnorm(const char *path, spec_tg_t *t);
typedef struct {                         /* a calibration profile's table */
    int n;
    double f[64], corr_db[64], unc_db[64];
    double max_gain_db;                  /* corrections stop growing here */
    char name[32], date[24];
} spec_cal_t;
int  sio_load_cal(const char *name, spec_cal_t *c, char *err, size_t el);
int  sio_save_cal(const char *name, const spec_cal_t *c);
double sio_cal_db(const spec_cal_t *c, double f, double *unc);   /* correction (dB) at f */
int  sio_load_spurs(const char *path, double *f, int max);
int  sio_load_file(const char *path, int16_t **x, int *n, double *fs, double *vpc, char *err, size_t el);
/* EMI limit preset lines (dBuV against Hz, log-f interpolation) */
double sio_emi_limit(int preset, int qp, double f);

/* spec_tg.c: the tracking generator (a step each call; the job's loop) */
int  stg_available(const spec_acq_t *a, char *why, size_t n);
int  stg_start(spec_tg_t *t, const spec_set_t *s, spec_acq_t *a, char *err, size_t el);
/* one step of the sweep; x1, x2: the newest capture (fresh = 1 when it is
 * new since the last call); 1 while sweeping */
int  stg_step(spec_tg_t *t, const spec_set_t *s, spec_acq_t *a, const int16_t *x1, const int16_t *x2, int n, int fresh);
void stg_stop(spec_tg_t *t, spec_acq_t *a);
int  stg_normalize(spec_tg_t *t);         /* the last sweep becomes the thru reference */
void stg_results(spec_tg_t *t, const spec_set_t *s, const double *lim_f, const double *lim_hi,
                 const double *lim_lo, int nlim);

/* spec_scpi.c: ":SPECtrum:..." -> 1 and an answer (malloc'd, may be NULL);
 * 0: not a spectrum command */
int  spec_scpi(const char *cmd, size_t len, char **ans, size_t *an);
int  spec_busy(void);                    /* the job runs */
void spec_close(void);                   /* views.c */
int  spec_tg_busy(void);                 /* its tracking generator owns the generator */
int  spec_switch(const char *v);         /* Math > Spectrum */
int  cmd_spectrum(int argc, char **argv);
char *spec_json(void);                   /* GET /api/spec: settings and results, malloc'd */
int  spec_post(const char *key, const char *val, char *msg, size_t ml);   /* POST /api/spec */
int  spec_state_set(const char *key, const char *val, char *msg, size_t ml);
void spec_kick(void);                    /* the job reads the state and the commands again */
int  spec_cmd(const char *line);         /* append an action for the job */
