/* sdr_app.h - Utility > Apps > SDR: what the job (sdr_job.c) and its screen
 * (sdr_ui.c) share. docs/SDR.md */
#pragma once
#include "mui.h"
#include "sdr.h"
#include "rds.h"

/* the bands: the settings each one starts with */
typedef struct {
    const char *name;
    double lo, hi;                        /* Hz */
    double base, step;                    /* its channels are at base + k step */
    double start;                         /* where it starts the first time */
    int mode;
    double bw, span;
    int seg0, nseg;                       /* its parts in SB_SEG */
} sb_band_t;
typedef struct { const char *name; double lo, hi; int mode; } sb_seg_t;
enum { SB_FREE, SB_VLF, SB_LW, SB_MW, SB_SW, SB_HAM, SB_CB, SB_FM, SB_AIR, SB_SAT, SB_SEA, SB_N };
/* an RTL-SDR stick has a table of its own, as long; the same at SB_FREE, SB_FM (docs/RTLSDR.md) */
extern const sb_band_t *SB_BAND;
extern const sb_seg_t *SB_SEG;
void sb_use(int rtl);                     /* 0: CH1 or CH2 (as at the start), 1: the stick */

/* /etc/dsomod/sdr.conf, rtl.conf */
typedef struct {
    int band;
    double f[SB_N];                       /* the frequency of each band, kept */
    int mode;
    double bw, step, span;
    int how;                              /* SDR_AUTO .. */
    int deemph;                           /* 0 off, 1 50 us, 2 75 us */
    int squelch;                          /* dB over the noise; 0 off */
    int ch;                               /* the input: 0 CH1, 1 CH2 */
    int vdiv;                             /* 0 auto, else MC_VD's step + 1 */
    int listen;                           /* 0: the spectrum only */
    int gen;                              /* the sound at GEN OUT too: 0 off, else how strong (sdr_job.c, GENV) */
    int rf, ppm;                          /* the stick: its gain, 0 auto, else sdr_job.c, RFG; its crystal's error */
} sdr_set_t;

#define SV_TR 643                         /* points of the spectrum */
#define SV_CH 318                         /* of the channel's */
#define SV_SND 309                        /* columns of the sound */
#define SV_WFH 46                         /* rows of the waterfall; of the channel's, a piece */
#define SV_CWH 48
#define SV_ST 110                        /* (one FM station every 200 kHz makes 102) */
enum { SP_SETUP, SP_VIEW, SP_SCAN, SP_READ, SP_PLAN };
typedef struct {
    double f;                             /* tuned to */
    int rtl, gain;                        /* from an RTL-SDR stick: 1 it is there, -1 it is not; its gain now, tenths of a dB */
    int phase;                            /* what is being done */
    int at, of;                           /* samples read, of the piece being read */
    /* the spectrum: dBm, NAN where nothing is known */
    float tr[SV_TR];
    double t0, t1;                        /* from, to */
    float top, bot;                       /* the scale */
    double rbw;
    uint8_t wf[SV_WFH][SV_TR];            /* the newest row first */
    /* the last piece */
    uint32_t piece;                       /* pieces so far */
    int have;                             /* ch[] .. snd[] hold */
    float ch[SV_CH];                      /* the channel's spectrum, dB; from f - chw / 2 on */
    double chw;
    float ctop, cbot;
    uint8_t cwf[SV_CWH][SV_CH];           /* through the piece, its start at the top */
    int8_t lo[SV_SND], hi[SV_SND];        /* the sound */
    int slim;                             /* the processor is needed for the stream: only what has changed is drawn */
    int calm;                             /* a fast stream: no picture of the sound, and the rest seldom */
    int gap, joined, cpu;                 /* Gapless: streaming; the last piece follows the one before; the reader's per mille of the processor */
    uint32_t gaps;                        /* Gapless: gaps so far */
    int runs; double share;               /* Gapless with short parts left out (dreq.run); of the time that is received */
    int read_ms, wire_ms, ddc_ms, mhz, smp;   /* the last piece: reading it, of that on the wire and in the mixer, the wire's clock (0: phoenix's way), samples */
    double secs, rate;
    sdr_res_t r;
    double dbm, snr;                      /* in the channel */
    int lock;                             /* a station: 1 heard, 2 an FM pilot */
    int quiet;                            /* the squelch is shut */
    double fs, fold;                      /* how it was taken */
    rds_t rds;
    /* the stations of the band */
    sdr_st_t st[SV_ST];
    int nst;
    int web;                              /* a web page is listening */
    int gen;                              /* the generator plays the sound: 1, -1 it cannot */
    int rec;                              /* pieces go to the USB stick */
    double rec_s;                         /* seconds in it */
    int over;                             /* the input is too strong */
    menu_t m;
    char msg[96];
    int msg_kind;                         /* 0 a hint, 1 good, 2 a warning, 3 an error */
} sdr_view_t;

/* sdr_ui.c. what: SD_* */
enum { SD_STATE = 1, SD_ALL = 2, SD_PIECE = 4, SD_VIEW = 8 };      /* the bars at the top and the bottom; everything; what a new piece of sound changes; the spectrum */
void sui_draw(const sdr_set_t *s, const sdr_view_t *v, int what);
/* a click: mui.h's, and the spectrum (MS_PLOT), the channel (MS_RES), the cards: frequency, mode, bandwidth, step (MS_CARD + 0 ..) */
void sui_spots(mouse_t *m, const sdr_set_t *s, const sdr_view_t *v);
double sui_plot_f(const sdr_view_t *v, const sdr_set_t *s, int x);
void sui_freq(double f, char *b, size_t n, const char **unit);      /* "102.600", "MHz" */
void sui_hz(double f, char *b, size_t n);                           /* "12.5 kHz" */
extern const char *const SUI_MODE[SDR_MODES];
