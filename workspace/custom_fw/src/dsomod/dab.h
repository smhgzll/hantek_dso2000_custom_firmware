/* dab.h - digital radio (DAB, DAB+; EN 300 401, transmission mode I): the
 * pairs of one block to the list of its stations. Only the part that tells
 * what is there (the Fast Information Channel), no sound: docs/DAB.md says
 * why. Pure C without phoenix or dsomod: tests/dab runs it on a PC. The
 * samples go through integers only: the scope's CPU has no floating point
 * unit.
 *
 * A block is 1.536 MHz wide: 1536 carriers, 1 kHz apart. A frame lasts 96 ms:
 * 1.3 ms of silence, a symbol that is always the same (the phase reference),
 * three symbols with the list, 72 with the sound. So 6.3 ms of a record are
 * enough when they are the right ones.
 *
 * pairs (int16 I, Q; pdeep.c) -> 2.048 MSa/s with a filter for the block ->
 * the silence and the guard intervals tell where a frame starts and how far
 * off the frequency is -> four Fourier transforms -> the turn of each carrier
 * from symbol to symbol, two bits -> Viterbi -> blocks of 32 bytes with a
 * checksum -> the ensemble
 */
#pragma once
#include <stdint.h>
#include "sfft.h"

#define DAB_RATE  2048000                   /* pairs a second inside */
#define DAB_T     2048                      /* a symbol's useful part */
#define DAB_G     504                       /* its guard interval, in front: the useful part's end again */
#define DAB_L     (DAB_T + DAB_G)
#define DAB_NULL  2656                      /* the silence */
#define DAB_FRAME 196608                    /* 96 ms */
#define DAB_K     1536                      /* carriers */
#define DAB_NEED  (DAB_NULL + 4 * DAB_L)    /* the silence, the reference and the list: 6.3 ms */
#define DAB_FIBS  12                        /* blocks of the list a frame */
#define DAB_PTS   384                       /* points for the screen */

/* the blocks of Band III */
#define DAB_BLOCKS 38
extern const char DAB_NAME[DAB_BLOCKS][4];
double dab_freq(int block);                 /* its middle, Hz */

/* ------------------------------------------------------------ the ensemble */
#define DAB_MAXSRV  48
#define DAB_MAXCOMP 4
typedef struct {
    uint8_t known, fec_b, level;            /* known: FIG 0/1 came; level 1..5; fec_b 0: unequal protection, 1: EEP A, 2: EEP B */
    uint16_t start, size;                   /* capacity units */
    int kbps;
} dab_sub_t;
typedef struct {
    uint32_t sid;
    uint8_t data;                           /* a data service (32-bit identifier) */
    uint8_t named, nc;
    int8_t pty, lang;                       /* -1: not known */
    char name[16 * 3 + 1], shrt[16 * 3 + 1];/* UTF-8 */
    struct { uint8_t tmid, type, sub, ps; uint16_t scid; } c[DAB_MAXCOMP];     /* tmid 0: sound (type 63: DAB+, 0: DAB), 1: data, 3: packets */
} dab_srv_t;
typedef struct {
    int eid;                                /* 0: none yet */
    char name[16 * 3 + 1];
    int ecc, lto;                           /* extended country code, 0 not known; local time in half hours, 99 not known */
    int mjd, utc_s;                         /* the day (0: not known) and the second in it, when it was sent */
    int cif;                                /* the frame counter, 0..4999 */
    dab_sub_t sub[64];
    dab_srv_t srv[DAB_MAXSRV]; int nsrv;    /* in the order of their identifiers */
    int fibs, bad;                          /* blocks right and wrong so far */
    uint32_t changes;                       /* counts what became known */
} dab_ens_t;

void dab_clear(dab_ens_t *e);
int  dab_fib(dab_ens_t *e, const uint8_t b[32]);         /* 1: its checksum is right, and it was taken in */
int  dab_crc(const uint8_t *b, int n);                   /* the checksum of n bytes, as it is sent */
/* of a service's first sound: kbit/s (0 not known), "DAB+" or "DAB", "EEP 3-A"; NULL for data */
const dab_sub_t *dab_sound(const dab_ens_t *e, const dab_srv_t *s, const char **codec, char prot[8]);
int  dab_named(const dab_ens_t *e, int *sounds);         /* services with a name; how many have sound */
void dab_time(const dab_ens_t *e, char *b, size_t n);    /* "2026-12-23 14:05", local when the ensemble says how; "" */
const char *dab_lang(int lang);
int  dab_cu(const dab_ens_t *e);                         /* capacity units in use, of 864 */

/* -------------------------------------------------------------- the signal */
typedef struct {
    int n;                                  /* pairs at DAB_RATE */
    double guard;                           /* how alike the guard intervals and the symbols' ends are, 0..1: a block is there from about 0.1 on */
    double cn;                              /* dB over the noise, from it */
    double both;                            /* the same out of what both halves of the record have in common: a harmonic of FM has little */
    int frames;                             /* starts of a frame that were looked at */
    int at;                                 /* the last one's reference symbol, pairs from the start; -1 none */
    double offset;                          /* the signal's frequency less the expected one, Hz */
    double sync;                            /* how clearly the reference symbol was found, 1 not at all, over 2 surely */
    int fibs, good;                         /* blocks of the list, and the right ones */
    int npt; int8_t pt[2 * DAB_PTS];        /* turns from symbol to symbol, 0 dB = 64 */
} dab_res_t;

typedef struct {
    int max, ok;
    int16_t *z;                             /* the block at DAB_RATE, pairs; max of them */
    sfft_t fft;
    int32_t w[2 * DAB_T];
    int16_t x[4][2 * DAB_T];
    int8_t soft[3 * 2 * DAB_K];
    int16_t car[DAB_K];                     /* the carriers in the order of the bits */
    uint8_t ref[DAB_T];                     /* the reference symbol, quarter turns; 4: no carrier */
    uint64_t dec[4 + 774];
    void (*tick)(void);                     /* called now and then (the job's keys), or NULL */
} dab_t;

int  dab_open(dab_t *d, int max);           /* 0 ok, -1 no memory; max: pairs of the longest record, at DAB_RATE */
void dab_shut(dab_t *d);
/* n pairs at fs, the block's middle at off Hz in them; mirror: the band is
 * turned round (an odd fold). Whatever whole frame starts are in them go into
 * e. Returns the number of right blocks */
int  dab_piece(dab_t *d, const int16_t *iq, int n, double fs, double off, int mirror, dab_res_t *r, dab_ens_t *e);
/* ---------------------------------------------------------------- the rate
 * Nothing in the scope keeps what lies outside the block away from the
 * converter: at 250 MSa/s all of Band III is there once and nothing falls onto
 * it but noise, though 8 million samples last 32 ms, and the list comes every
 * 96. A lower rate lasts longer, and more falls onto the block. So all of them
 * are weighed: 250 MSa/s by 1 .. DAB_DIVS */
#define DAB_DIVS 16
typedef struct {
    int depth, div, own;                    /* points; 250 MSa/s by div, own: which is what phoenix takes itself with depth and tdiv */
    double tdiv;
    int n, m, d2, mirror;                   /* n: samples; ddc.h's factors */
    uint32_t step;
    double fs, off;                         /* off: where the block's middle is in the pairs, Hz */
    double cn, has;                         /* expected: dB; the chance that a record has the list */
} dab_plan_t;
/* p: a survey, power in bins of df from 0 Hz; seen: what was measured with a
 * divider (dB; under -90: nothing yet); look: seconds, only so much of the
 * record, at 250 MSa/s; else 0. per: seconds that a sample takes to be read.
 * -1: the block cannot be received */
int dab_plan(const float *p, int nbins, double df, double fc, const float seen[DAB_DIVS + 1], double look, double per, dab_plan_t *r);
/* for the tests */
void dab_viterbi(dab_t *d, const int8_t *soft, uint8_t out[96]);      /* 2304 soft bits (> 0: a 0) to 768 bits, the scrambling undone */
void dab_tables(int16_t car[DAB_K], uint8_t ref[DAB_T]);
