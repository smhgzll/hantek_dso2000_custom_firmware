/* rds.h - the radio texts of an FM station (RDS, IEC 62106): the 57 kHz part
 * of its signal to bits, groups, the station's name, the radio text. Works on
 * separate pieces of the signal: each finds its own clock and its own start
 * of a group, the texts grow over them. Pure C; tests/sdr runs it on a PC.
 * docs/SDR.md.
 */
#pragma once
#include <stddef.h>
#include <stdint.h>

#define RDS_BB 24000                        /* pairs of the 57 kHz band a piece, at most */

typedef struct {
    /* what is known of the station (rds_clear() forgets it) */
    int pi;                                 /* program identification, 0 none */
    int pty, tp, ta, ms;                    /* programme type 0..31, -1 not known; traffic; music */
    uint8_t ps[8], psok;                    /* the name, and which pairs of letters came */
    uint8_t psn[8], psnok;                  /* the one that is coming */
    uint8_t rt[64], rta;                    /* the radio text, its A/B flag (2: none yet) */
    uint16_t rtok;                          /* its fours that came (2B: twos, as a four when both are there) */
    uint8_t rtb[64];                        /* which letters */
    char name[8 * 3 + 1], text[64 * 3 + 1], clock[24];      /* UTF-8; "" none, "…" for what did not come yet */
    int groups, blocks, bad;                /* counted: whole groups, blocks, the wrong ones among them */
    /* the piece */
    double r1;
    uint32_t ph, dph;
    int dec, k, n;
    int32_t si, sq;
    int16_t i[RDS_BB], q[RDS_BB];
    int last, total;                        /* blocks right and looked at in the last piece */
} rds_t;

void rds_clear(rds_t *r);
void rds_start(rds_t *r, double r1);                        /* a new piece, r1 samples a second */
void rds_feed(void *r, const int16_t *x, int n);            /* its signal (sdr_mpx_t) */
int  rds_end(rds_t *r);                                     /* blocks that were right */
void rds_plain(const char *s, char *o, size_t n);           /* a UTF-8 text in plain letters */
size_t rds_letter(char *o, int c);                          /* one of EBU's letters in UTF-8 (1 to 3 bytes); DAB has the same ones */
const char *rds_pty(int pty);                               /* Europe's names; "" for none */
/* for the tests: bits (0, 1) as they came over the air, differential code undone */
int  rds_bits(rds_t *r, const uint8_t *b, int n);
uint32_t rds_word(uint16_t data, int block);                /* a 26-bit block: 0..3 A B C D, 4 C' */
