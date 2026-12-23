/* rtlrx.h - what the receiver (sdr_job.c) does with an RTL-SDR stick (rtl.h):
 * the spectrum of a whole band, hop by hop, and one channel's pairs without a
 * gap. docs/RTLSDR.md. tests/sdr/rtl_live.c runs it on a PC with a stick. */
#pragma once
#include <stddef.h>
#include <stdint.h>

#define RX_FS    960000.0                 /* pairs a second. Slower ones let the neighbours in: the stick's own filter is poor */
#define RX_N     256                      /* the map's bins are RX_DF wide */
#define RX_DF    (RX_FS / RX_N)
#define RX_HOP   200                      /* bins of a hop that are used: +-375 kHz, there it is flat to 0.5 dB */
#define RX_WIDE  (RX_HOP * RX_DF)
#define RX_MOST  26e6                     /* a map is not wider than this */

int  rx_open(char *err, size_t n);        /* 0 ok, else err says why */
void rx_close(void);
int  rx_is(void);
int rx_locked(void);                     /* did the tuner reach the frequency it was given? */
const char *rx_tuner(void);
void rx_set(int gain, int ppm);           /* tenths of a dB, -1 automatic */
int  rx_gain(void);                       /* the one that is set now, tenths of a dB */

/* A power of 1 is a sine that fills the converter, with the gain taken out:
 * the level at the stick's socket, on a scale of its own.
 * rx_sweep(): from lo to hi (at most RX_MOST), rx_step() does a hop, 60 ms:
 * how many are left, 0 = the map is there, -1 = the stick is gone */
int  rx_sweep(double lo, double hi);
int  rx_step(void);
const float *rx_map(double *f0, int *n);  /* power a bin; NULL: none */
int  rx_covers(double lo, double hi);     /* the map does */
void rx_forget(void);

/* one channel: lo is the frequency in the middle of the pairs, m = 4 (an FM
 * station, and nothing beside it), 12 or 24 the factor. rx_pairs(): what came since the last call, at most max pairs,
 * -1: the stick is gone; *lost: some of the signal is missing before them
 * (2: a few ms, for a change of the gain).
 * rx_full(): the pairs' size for a sine that fills the converter */
int  rx_listen(double lo, int m);
int  rx_pairs(int16_t *iq, int max, int *lost);
double rx_full(void);
int  rx_waiting(void);                    /* the stream runs (rx_listen()) */
double rx_middle(void);
/* the spectrum of what came last: n points from lo to hi, power a bin (of the
 * width that it returns; 0: nothing new), NAN outside of +-375 kHz. What the map
 * has there is renewed too; n = 0: only that */
double rx_live(double lo, double hi, int n, float *out);
void rx_trouble(unsigned *cmds, unsigned *again, unsigned *failed, int *err);      /* commands to the stick, those given again, those that failed, errno */
int  rx_over(void);                       /* the converter is overdriven, and the gain cannot help it */
