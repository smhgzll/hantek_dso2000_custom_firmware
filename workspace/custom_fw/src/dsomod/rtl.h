/* rtl.h - an RTL-SDR stick (RTL2832U with an R820T, R820T2 or R828D tuner) at
 * a USB port: I/Q pairs of 8 bits, without gaps. docs/RTLSDR.md */
#pragma once
#include <stddef.h>
#include <stdint.h>

typedef struct rtl rtl_t;

#define RTL_LO 24e6                      /* the tuner's range, Hz */
#define RTL_HI 1766e6
#define RTL_GAINS 29

/* is one plugged in? 1 and its name (vid:pid and what it calls itself) */
int rtl_find(char *name, size_t n);
/* NULL: err says why */
rtl_t *rtl_open(char *err, size_t n);
void rtl_close(rtl_t *r);
const char *rtl_tuner(const rtl_t *r);

/* pairs a second: 225001 .. 300000 or 900001 .. 3200000; returns what it
 * really is, 0 if it cannot. bw: the tuner's filter, Hz, 0: as wide as the rate */
double rtl_rate(rtl_t *r, double fs, double bw);
/* the frequency in the middle of the pairs; 0 ok. ppm: the stick's crystal is so much too fast */
int rtl_freq(rtl_t *r, double f);
int rtl_ppm(rtl_t *r, int ppm);
/* did the tuner reach the last frequency? */
int rtl_locked(const rtl_t *r);
/* tenths of a dB (rtl_gains[]), -1: the tuner's own control */
extern const int rtl_gains[RTL_GAINS];
int rtl_gain(rtl_t *r, int tenths);

/* Each of these stops the stream for a moment, and it goes on by itself: the
 * samples of that time are missing (rtl.c, enter()).
 *
 * the stream. rtl_start() drops what is old; ms: how long the reader may be
 * away without a loss. rtl_read() does not wait: up to max bytes (I, Q, I, Q
 * .. , 127.5 is nothing), -1: the stick is gone. rtl_fd(): poll() it for POLLOUT */
int rtl_start(rtl_t *r, int ms);
void rtl_stop(rtl_t *r);
int rtl_read(rtl_t *r, uint8_t *b, int max);
/* from the next change of a setting on the reader is away for no more than ms (not more than at the start) */
void rtl_hold(rtl_t *r, int ms);
/* no samples until then: the processor is free */
void rtl_quiet(rtl_t *r);
int rtl_fd(const rtl_t *r);
/* bytes that came since rtl_start() (the caller compares them with the clock), transfers with an error, and blocks waiting */
typedef struct { uint64_t bytes; uint32_t bad; int waiting, room, block, last_err; unsigned cmds, again, failed; int ctl_err; } rtl_count_t;
void rtl_counts(rtl_t *r, rtl_count_t *c);      /* and the commands: all, those that had to be given again, those that failed for good, the last errno */
int rtl_poke(rtl_t *r, int n, int *done);
