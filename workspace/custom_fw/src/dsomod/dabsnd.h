/* dabsnd.h - the sound of a DAB+ station out of short records (docs/DAB.md,
 * "The sound"; EN 300 401 mode I, TS 102 563): pairs in, AAC units out. Pure C
 * without phoenix or dsomod: tests/dab runs it on a PC. What is done for each
 * carrier goes through integers only.
 *
 * A station has a part of a symbol or two in each of a frame's four parts
 * (24 ms). Only those symbols are recorded, with the one before the first: what
 * a carrier says is its turn from symbol to symbol. The records are 2.5 million
 * pairs a second, so the useful part of a symbol, 1 ms, is 2500 pairs and its
 * carriers are the bins of a Fourier transform of that length.
 *
 * The antenna is a wire, and the block hardly stands out of the noise (3 dB).
 * So the turn from one symbol to the next is not taken from the two of them
 * alone: what the way from the station does to each carrier (d->h) is learnt
 * over a second and followed after that, and with it how noisy each carrier is.
 * That is worth 2 dB. The guard interval, a copy of the symbol's end, is added
 * to that end: another 0.3 dB.
 *
 * dabs_open(), dabs_station(), dabs_learn() with the reference symbol of some
 * frames until it says that this is enough, then dabs_cut() with each record in
 * turn. */
#pragma once
#include <stdint.h>
#include "dab.h"

#define DABS_FS    2500000                  /* pairs a second */
#define DABS_N     2500                     /* a symbol's useful part */
#define DABS_MAXCU 288                      /* capacity units of a station, at most: 384 kbit/s */
#define DABS_SYMS  8                        /* symbols of a record, at most */
#define DABS_LEARN 8                        /* reference symbols to learn from */

typedef struct {                            /* an AAC unit's surroundings, from its superframe */
    uint8_t rate48, sbr, stereo, ps, mps;   /* the sound's rate 48 or 32 kHz; how it is coded */
    uint8_t n, of;                          /* which one, of how many in the superframe */
} dabs_au_t;

typedef struct {
    /* the station */
    int start, kbps, level, fec_b, ncu;     /* as in dab_sub_t */
    int first, count;                       /* its symbols in a part, from the part's first one */
    int mirror;
    double fc;                              /* the block's middle in the pairs, Hz (the station's own offset is in it) */
    /* time: a frame's start is at epoch + its number * per, in the clock of t_us */
    double epoch, per;
    int learnt;                             /* reference symbols so far */
    uint32_t rot[256];                      /* a turn, and how much larger the pairs are taken */
    double was[DABS_LEARN][2];              /* their frames, and the epoch each spoke for */
    int64_t gr, gi;                         /* the guard intervals' ends times the symbols' ends: how far off fc is */
    /* each carrier: what the way does to it and its power, 8 more bits than y; both as they are used: 2 conj(h) / noise, and h's angle */
    int32_t h[DAB_K][2]; uint32_t p[DAB_K];
    int16_t g[DAB_K][2] __attribute__((aligned(4))); uint16_t ha[DAB_K]; uint8_t rel[DAB_K];
    int16_t y[DABS_SYMS][2 * DAB_K] __attribute__((aligned(4)));        /* a record's symbols */
    int16_t bit[DAB_K];                     /* which bit of a symbol's first half each carrier has */
    uint8_t ref[DAB_K];
    uint32_t w[DABS_N];
    int8_t bits[DABS_SYMS * 2 * DAB_K];
    /* the last 16 parts, the station's bits only */
    int no, nparts;                         /* the last part's number; so many in a row */
    int8_t *ti;                             /* 16 frames of the station as soft bits, each filled part by part */
    uint32_t (*dec)[2];
    uint8_t *fr; int nfr, sync;             /* the last five frames; how many; superframes in a row */
    /* how it goes */
    uint32_t cs, cn_;                       /* the signal and the noise of the carriers so far */
    double cn, slip;                        /* dB; what the last record's time was off, us */
    float mean; int clicks, clicked;        /* a symbol's strength; symbols with a click in them; one in the last record */
    float calm; int noisy, syms;            /* a symbol's noise over its signal; symbols with half as much again or more; all */
    int records, short_, supers, badsupers, units, badunits, fixed;       /* fixed: bytes that Reed-Solomon put right */
    void (*unit)(void *who, const dabs_au_t *a, const uint8_t *b, int n);  /* a right one, or b NULL: one is missing */
    void *who;
} dabs_t;

void dabs_open(dabs_t *d);
void dabs_shut(dabs_t *d);
/* 0 ok, -1: not a station whose sound can be decoded here (its protection or size), -2: no memory. off, mirror: as dab_piece()'s; offset: what that found.
 * epoch, per: set them after it */
int  dabs_silence(const uint32_t *ring, uint32_t at, uint32_t mask, int n);      /* the pair where the silence before a frame starts, -1: none in these n */
int  dabs_station(dabs_t *d, const dab_sub_t *s, double off, int mirror, double offset);
/* a record's pairs: at from ring[at & mask] on (I below, Q above), n of them, started at t_us. The one with a frame's reference symbol: */
int  dabs_learn(dabs_t *d, const uint32_t *ring, uint32_t at, uint32_t mask, int n, int frame, int64_t t_us);     /* 1: enough learnt */
/* and those with the station's symbols: no = 4 * frame + part. 0: used, -1: they are not in it */
int  dabs_cut(dabs_t *d, const uint32_t *ring, uint32_t at, uint32_t mask, int n, int no, int64_t t_us);
/* where a record has to begin and how long it is, us: from the frame's start; part -1: the reference symbol */
void dabs_where(const dabs_t *d, int part, double *from, double *len);
/* for the tests */
void dabs_fft(uint32_t *a);                 /* DABS_N pairs, re + 65536 im; bin k / 32 comes to a[dabs_bin(k)] */
int  dabs_bin(int k);
int  dabs_rs(uint8_t *c, int step);         /* RS(120, 110) of c[0], c[step] ...: bytes put right, -1 too many */
