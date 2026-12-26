/* cvbs.h - composite video (CVBS) out of the FPGA's raw samples: the other
 * source of Utility > Apps > TV (docs/TV.md, "Video in"). cvbs.c is the
 * arithmetic alone, without the scope, so that it runs on a PC as well
 * (tests/tv/cv_host.c).
 *
 * Made for what old computers and game consoles send, which is often not
 * quite a television's signal: any number of lines a field (312, 262, 311,
 * 263 ... without interlace, or 312.5 and 262.5 with it), a line that is not
 * exactly 64 us long, a vertical sync with or without pulses in it. Nothing
 * of that is set: it is measured. The colour (PAL, NTSC, SECAM) is told from
 * the back porch of the lines. */
#pragma once
#include <stdint.h>
#include "tv.h"

enum { CV_AUTO, CV_PAL, CV_NTSC, CV_SECAM, CV_MONO };    /* the setting, and what was found (CV_AUTO: not known yet) */

#define CV_HIST 12                       /* vertical syncs remembered, to find how many lines lie between two */

typedef struct {
    uint32_t runs, lines, drawn, colour; /* pieces taken; lines in them; put into the frame; with colour */
    uint32_t hsync, vsync, lost;         /* line syncs, vertical syncs; pieces without lines in them */
    float sync, white, burst, noise;     /* codes: sync depth; the brightest above blanking; the burst's amplitude; the back porch's spread */
    float blank;                         /* the blanking level, codes 0 .. 255 */
} cv_stats_t;

typedef struct {
    /* set before cv_init(), or later */
    int sys;                             /* CV_AUTO, or what it is to be taken for */
    int swap;                            /* 1: red and blue change places in the pixels (the panel's order) */
    int bright, contrast, sat, tint;     /* -100 .. 100, 0 as sent; tint: NTSC only, 100 is 45 degrees */
    uint16_t (*pix)[TV_W];               /* the frame, the caller's (tv_t's): TV_H rows, `rows` of them in use */
    uint32_t *age;                       /* TV_H: the field when each row was written, + 1 */
    uint8_t *dirty;                      /* TV_H */
    /* what it knows */
    double fs, us, P;                    /* samples a second, a microsecond, a line (0: not known) */
    int lh;                              /* half lines a field: 625 and 525 with interlace, 624, 524 ... without; 0: not known */
    int vlock;                           /* 1: where the fields begin is known; 2: no vertical sync, the lines go somewhere */
    double v0;                           /* absolute sample where a vertical sync began */
    double vh[CV_HIST]; int nvh;         /* the last ones, newest first */
    int vbad, hbad;                      /* vertical syncs in a row that do not fit; pieces in a row without lines */
    int rows;                            /* 576, 486 with interlace, 288, 243 without; 0: nothing to show yet */
    uint32_t geom;                       /* counted up when rows changes: everything is to be drawn again */
    uint32_t field;                      /* fields so far, by the clock */
    float tip, blk;                      /* levels, codes; tip < 0: not known */
    float peak;                          /* the brightest lately, codes above blanking */
    float pkw;                           /* ... of the lines drawn since pkat, pkn of them looked at */
    int pkn;
    double pkat;
    int csys;                            /* CV_PAL, CV_NTSC, CV_SECAM, CV_MONO; CV_AUTO: not known yet */
    int cwant, ccount;                   /* what the last pieces looked like, and how many in a row */
    double fsc, dfsc;                    /* the subcarrier: nominal, and measured against it (Hz) */
    double sref; int sref_sw;            /* absolute start of a line, and which kind it is (PAL: V's sign; SECAM: 1 Db, -1 Dr) */
    double cprev;                        /* absolute start of the line whose chroma is in ch[] */
    /* worked out from fs and fsc */
    int D;                               /* the filters' step, samples (about 0.1 us) */
    int W;                               /* the chroma's window, samples */
    int c0, c1, c2;                      /* luminance: a notch on the subcarrier, 5 taps D apart, Q8 */
    float hp;                            /* the chroma's high-pass on the subcarrier */
    uint32_t dpsi;                       /* the subcarrier's step a sample, Q32 */
    uint32_t add[TV_W / 2];              /* what a line's colour adds, for two pixels (cvbs.c) */
    uint32_t ch[TV_W / 2];               /* the last line's chroma: sums (PAL, its V the other way round); what Db and then Dr added (SECAM). (Right behind add[]) */
    cv_stats_t st;
} cv_t;

void cv_init(cv_t *c, double fs);
/* n samples in one piece (x 4-aligned, at least three lines), the first of them sample abs0 of the stream. Returns how
 * many are done with: a stream without gaps goes on from there (a multiple of 8; the lines cut by the end come again) */
int cv_run(cv_t *c, const uint8_t *x, int n, uint64_t abs0);
/* a stream without gaps that comes faster than it is decoded: where to go on, being at sample `at` (after a field that
 * began in [from, at)) with everything before `end` there: at itself inside a field, else the start of the newest field, and with
 * interlace of the newest one of the other kind, so that both come in turn */
uint64_t cv_next(const cv_t *c, uint64_t at, uint64_t end);
uint64_t cv_end(const cv_t *c, uint64_t at);   /* where the picture that sample lies in or before is over (a line of room with it); 0: not known */
/* what comes next does not follow on from what was there (samples lost, a recording from its start again): the fields'
 * place is looked for again, the rest stays known */
void cv_break(cv_t *c);
/* "PAL", "NTSC", ... of csys; what the picture's timing is called: "625 lines", "312 lines", ... */
const char *cv_sys_name(int sys);
/* lines a field (312, 262.5), fields a second, lines a second as measured; 0: not known */
double cv_lines(const cv_t *c);
double cv_field_hz(const cv_t *c);
double cv_line_hz(const cv_t *c);
