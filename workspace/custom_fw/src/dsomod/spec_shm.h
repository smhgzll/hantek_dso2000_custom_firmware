/* spec_shm.h - the spectrum analyzer's shared memory between nograb.so
 * (pspec.c, inside phoenix) and the dsomod spectrum job (spec.c).
 * docs/SPECTRUM_ARCHITECTURE.md.
 *
 * /tmp/dsomod-spec.shm, made by the job, mapped by phoenix when it exists:
 *  - frames: phoenix's own samples of each channel, copied from the wave
 *    plot as phoenix hands them to libanolis for a frame (pspec.c, in
 *    anolis_wave_plot_foregroud), with the numbers that map them to volts
 *    and time; a ring the job reads;
 *  - the picture: the spectrum screen the job draws (RGB565, the plot's
 *    size, the frame buffer's colour order), two buffers; pspec.c copies the
 *    finished one into the plot's frame, so it is part of phoenix's own
 *    frame and phoenix's menus stay on top;
 *  - keys: the front panel events pspec.c takes away from phoenix while the
 *    spectrum mode has them (knobs and a few keys), for the job;
 *  - records: samples read straight from the FPGA's memory, as many as the
 *    job asks for, or a narrow band of them (pdeep.c, ddc.h): what phoenix
 *    itself reads while it runs are 4000 samples at most, and fewer real
 *    ones with a long memory.
 * Everything is a plain value or array: no pointers cross the processes.
 *
 * The LCR meter and the voltmeter (meter.c, docs/METER.md) and the receiver
 * (sdr_job.c, docs/SDR.md) use the same memory, with "full" set and no
 * picture: their screen is the whole LCD. They and the analyzer never run
 * together (views.c).
 */
#pragma once
#include <stdint.h>
#include "ddcb.h"

#define SPEC_SHM        "/tmp/dsomod-spec.shm"
#define SPEC_MAGIC      0x43455053u      /* "SPEC" */
#define SPEC_VERSION    17
#define SPEC_FRAMES     4                /* the ring */
#define SPEC_MAXPTS     16384            /* samples a channel a frame */
#define SPEC_IMG_W      800
#define SPEC_IMG_H      480
#define SPEC_HEAD_H 34                        /* the picture's two header lines (spec_ui.c, pspec_top) */
#define SPEC_KEYS       64
#define SPEC_IQ         (16384 + 8)           /* I/Q pairs a channel a record (ddc.h's first ones are left out) */
#define SPEC_LONG       (1 << 19)        /* 16-bit pairs of a long record (the receiver, sdr_job.c): 0.8 s of 600 kS/s */
#define SPEC_LONG_D2    1024             /* ddc.h's d2 for those, at most */
#define SPEC_RING       SPEC_LONG        /* pairs of the gapless stream: all of liq[] as one ring of ddc.h's int32 pairs */
#define SPEC_RUNS       2048             /* the last runs of a stream with parts left out (dreq.run) */
#define SPEC_HOLES      8
#define SPEC_RAW        (SPEC_RING * 8)  /* bytes of liq[] as one ring of the samples themselves (dreq.raw, the TV) */
#define SPEC_CUTS       64               /* the last short records of dreq.roll 2 */
#define SPEC_CUTRING    (1 << 19)        /* pairs of theirs that liq[] holds, a word each: 2 MB of it, more than a second */
#define SPEC_ALIVE_US   3000000          /* the job's heartbeat: older = not there */

typedef struct {
    volatile uint32_t seq;               /* odd while pspec.c writes it */
    uint32_t frame;                      /* frames written so far, this one's number */
    int64_t t_us;                        /* CLOCK_MONOTONIC when phoenix drew it */
    int32_t n[2];                        /* samples of CH1 / CH2 (0: none) */
    int32_t segs[2];                     /* segments joined (1 normally) */
    double start[2], span[2];            /* first segment: start, samples across the screen */
    int32_t cy[2];                       /* dot space: centre */
    double ys[2];                        /* pixels a dot */
    int32_t y0[2], y1[2], x0[2], x1[2];  /* dot space corners (pixels) */
    int32_t w, h;                        /* the plot */
    uint32_t hash[2];                    /* of the samples */
    int64_t tb_ps;                       /* phoenix's time base when it drew this: ps a division; 0 unknown */
    int64_t vdiv[2];                     /* phoenix's V/div in its own unit, probe included; 0 unknown */
    uint32_t arms;                       /* captures phoenix armed so far (pla.c) */
    uint32_t pad;
    int64_t armed_us;                    /* CLOCK_MONOTONIC when its capture was started (pla.c); 0 unknown */
    int16_t x[2][SPEC_MAXPTS];
} spec_frame_t;

/* what the job wants from the FPGA's memory (pdeep.c). Written whole between
 * two changes of seq (odd: being written); every new seq is a new request */
typedef struct {
    volatile uint32_t seq;               /* 0: none */
    int32_t chans;                       /* bit 0 CH1, bit 1 CH2 */
    int32_t n;                           /* samples a channel, the newest ones; fewer when the record is shorter */
    int32_t m, d2;                       /* ddc.h's factors; m = 1: no band, the samples themselves */
    uint32_t step;                       /* the band's middle, in fs / 4096 */
    double fs;                           /* m and step are meant for this sample rate; another one: samples */
    int32_t lng;                         /* 1: the pairs go to liq[], 16 bits each, SPEC_LONG at most; one channel */
    int32_t div;                         /* the captures at 250 MSa/s / div instead of the rate phoenix chose, 2 at least; 0: phoenix's */
    int32_t roll;                        /* 2: see per, below. 1: no records, a stream without gaps: phoenix in roll mode, its ring read as the
                                          * FPGA writes it (proll.c); ddc.h's pairs go to liq[] as one ring (sq_* below) */
    int32_t wide;                        /* with roll: a fast stream, read in long pieces and mixed by ddcw.h (m = 8, d2) with
                                          * this many blocks of wtab[]; 0: ddc.h */
    int32_t run, unit;                   /* with wide: faster than the wire, so only runs of this many samples are read, and what is
                                          * between them is left out. Every run starts at a multiple of unit samples; 0: all of it */
    int32_t raw;                         /* with wide: no mixer, the samples themselves go to liq[] as one ring of SPEC_RAW bytes, and
                                          * sq_w counts bytes (the TV, tv_job.c); m, d2 and wtab[] do not count */
    int32_t period, hop, half;           /* with wide and run: short holes (ddch.h): a run of `run` samples every `period` of them, `hop` pairs
                                          * from point to point, and the filter's first half; only the points go to liq[], those of a run that was
                                          * not read in time as zeros. m, d2 and unit do not count. 0: not so */
    int16_t taps[16];
    int32_t per_us, len_us;              /* of a record only what comes round every per_us: len_us of it, once from win_us on (CLOCK_MONOTONIC,
                                          * counted as armed_us is); a record that does not have it whole is not read. n does not count then;
                                          * per_us 0: not so (the DAB list, dab_job.c) */
    int64_t win_us;
    double per;                          /* with roll 2: short records at set times (cuts() in proll.c), mixed by block, ncut of them every per us: the first
                                          * at win_us (CLOCK_MONOTONIC), each cut_us[] after the round's start; len_us long. phoenix is stopped then */
    int32_t ncut, cut_us[4];
} spec_dreq_t;

/* a record, in answer to the request */
typedef struct {
    volatile uint32_t seq;               /* odd while pdeep.c writes it */
    uint32_t id;                         /* the request's seq */
    uint32_t arms;                       /* the capture (pla.c's count) */
    int32_t chans, n, nraw, niq;         /* channels, samples used, samples in raw, pairs in iq */
    int32_t m, d2;
    uint32_t step;
    int32_t depth;                       /* points the whole record has */
    int32_t running;                     /* 0: the record a stopped scope holds */
    int32_t lo[2], hi[2], clipped[2];    /* of the n samples: lowest, highest code, how many at the ends */
    double fs;                           /* Sa/s, from the registers of that capture */
    int64_t tb_ps, vdiv[2];              /* as in spec_frame_t, when it was armed */
    int64_t t_us, armed_us;              /* read, and started */
    int32_t skip;                        /* samples between the last one that was read and the record's end (dreq.per_us) */
    int32_t read_us;                     /* what reading took */
    int32_t wire_us, mhz;                /* of it on the wire; the wire's clock, 0: phoenix's own way (pbulk.c) */
    int32_t ddc_us;                      /* of it in the mixer (ddc.h) */
    uint32_t cnt[2];                     /* the FPGA's counters: Hz, 0 nothing */
    int32_t nlq, lsh;                    /* a long record: pairs in this half of liq[], 0 none; they are ddc.h's >> lsh, the largest 11500 .. 23000 */
    int16_t raw[2][SPEC_MAXPTS];         /* codes around 0, 25 a division: the last nraw of the n */
    int32_t iq[2][2 * SPEC_IQ];
} spec_deep_t;

typedef struct {
    int32_t code, value;                 /* evdev EV_KEY code (front panel numbering) and value */
    int64_t t_us;
} spec_key_t;

typedef struct {
    uint32_t magic, size, version;
    /* the job */
    volatile int32_t on;                 /* 1: tap, picture and keys wanted */
    volatile int32_t keys_on;            /* 1: take the remapped keys from phoenix */
    volatile int64_t alive_us;           /* the job's CLOCK_MONOTONIC heartbeat */
    volatile uint32_t keymask[2];        /* codes 1..63: bit set = taken from phoenix */
    volatile int32_t img_ready;          /* 0/1: the finished picture; -1: none */
    volatile uint32_t img_seq;           /* pictures finished so far */
    int32_t img_w, img_h;                /* the pictures' size (= the plot's) */
    volatile int32_t want_redraw;        /* the job has a new picture while phoenix may be idle */
    /* pspec.c */
    volatile int32_t reading;            /* picture being copied + 1, 0 none */
    volatile uint32_t frame_w;           /* frames written (the ring index = frame_w % SPEC_FRAMES) */
    volatile uint32_t drawn;             /* plot frames phoenix drew since phoenix started */
    volatile int64_t drawn_us;           /* when the last one was drawn */
    volatile uint32_t shown;             /* pictures copied into phoenix's frame */
    volatile uint32_t key_w;             /* keys written (ring index = key_w % SPEC_KEYS) */
    volatile uint32_t key_r;             /* keys read by the job */
    volatile int32_t keypad_fd;          /* the front panel's fd in phoenix (diagnostics) */
    volatile int32_t plot_w, plot_h;     /* the main plot's size */
    volatile uint32_t tapdbg[4];         /* the tap's last look (diagnostics): per channel bit 0 wave data,
                                          * 1 a draw callback, 2 a first segment; [1] [2] segment samples */
    volatile int32_t full;               /* the job: 1 = it draws on the whole LCD itself (the meter, meter.c):
                                          * phoenix paints nothing there, and gets no key. 2 (the receiver, sdr_job.c): and it
                                          * wants records from the FPGA's memory, not phoenix's samples */
    /* records from the FPGA's memory */
    volatile uint32_t deep_w;            /* pdeep.c: records written; the next goes to deep[deep_w & 1] */
    volatile uint32_t deep_r;            /* the job: records taken. pdeep.c writes when both are equal, so the
                                          * job works on one half while the other is filled */
    volatile int32_t deep_ok;            /* pdeep.c: 1 = it is there, 2 = and dreq.div works */
    spec_dreq_t dreq;
    volatile int32_t vis_w;              /* pspec.c: the plot's columns no menu covers, from the left; 0 not known */
    volatile int32_t deep_at;            /* pdeep.c: samples of the record read so far, while it reads; 0 else */
    /* the gapless stream (proll.c), while dreq.roll: written by proll.c, the job keeps its own place */
    volatile uint32_t sq_id;             /* the request it answers (dreq.seq); 0: none yet */
    volatile uint32_t sq_w;              /* pairs written so far; the next goes to pair sq_w % SPEC_RING of liq[] taken as int32_t[][2] */
    volatile uint32_t sq_gap;            /* sq_w where the last gap was: the ring overran, or the stream began */
    volatile uint32_t sq_over;           /* gaps so far */
    volatile uint32_t sq_cut;            /* short holes: lists of runs that were cut short to catch up; raw: holes that nobody asked for */
    volatile int32_t sq_state;           /* 1 running, 0 not, -1 it could not (the reason in the hooks' report), -2: and a fast one never can */
    volatile int32_t sq_cpu;             /* per mille of the processor the reader takes (diagnostics) */
    volatile int32_t sq_fill;            /* the FPGA's ring: the fullest it got in the last second, per mille */
    volatile int32_t sq_lo, sq_hi, sq_clip;      /* the last second's samples: lowest, highest code (around 0), how many at the ends */
    /* a stream of the samples themselves without dreq.run: what is not wanted need not be fetched. The job: nothing from place sq_sa
     * up to sq_sb (as sq_w counts; the same: all of it. sq_sb is set to the old sq_sa first, and last to the new end). proll.c: the last
     * holes, the newest is number sq_hn, at sq_ha[sq_hn % SPEC_HOLES] up to sq_hb[]: the ring has older samples there. While something is
     * not wanted, what could not be fetched in time is such a hole, too, and not a gap: the places count on */
    volatile uint32_t sq_sa, sq_sb, sq_hn, sq_ha[SPEC_HOLES], sq_hb[SPEC_HOLES];
    volatile uint32_t sq_nrun;           /* dreq.run: runs written; each has as many pairs, one after the other in the ring */
    volatile uint32_t sq_run[SPEC_RUNS]; /* where run r started, in units since the stream did: sq_run[r % SPEC_RUNS] */
    /* short records at set times (dreq.roll 2): ddcb.h's pairs in liq[] as a ring of words, SPEC_CUTRING of them */
    volatile int32_t cut_shift;          /* the job: so many us later than dreq says (it follows the station) */
    volatile uint32_t cut_due;          /* the start of the one that is taken or waited for (CLOCK_MONOTONIC, us, the lower half): the web server sends between them */
    volatile uint32_t cut_w, cut_lost;   /* records written; left out, because the one before took too long */
    struct { uint32_t at, n; int32_t no, lo, hi, late; int64_t t_us; } cut[SPEC_CUTS];     /* its first pair in the ring, how many; which one it is, counted from win_us; when it was started */
    spec_key_t keys[SPEC_KEYS];
    spec_frame_t fr[SPEC_FRAMES];
    uint16_t img[2][SPEC_IMG_W * SPEC_IMG_H];
    spec_deep_t deep[2];
    int16_t mix[2 * 4096];               /* the job: ddc.h's mixer table */
    ddcb_t block;                        /* the job: the filter for dreq.roll 2 */
    int32_t wtab[640];                   /* the job: ddcw.h's, for dreq.wide */
    int16_t liq[2][2 * SPEC_LONG];       /* long records, beside deep[0] and deep[1] (memory only once they are used) */
    /* the receiver's sound for the generator (pgen.c, gensnd.h) */
    volatile uint32_t gs_on;             /* the job: phoenix's generator waits as a burst by hand, play; another number each time. 0: no */
    volatile uint32_t gs_done;           /* pgen.c: the one it ended */
    volatile int32_t gs_state;           /* pgen.c: 1 plays, 0 not, -1 it could not (the reason in the hooks' report) */
    volatile uint32_t gs_w;              /* the job: samples written so far; the next goes to gs_pcm[gs_w % its size] */
    volatile uint32_t gs_flush;          /* the job: all before this one is not wanted any more */
    volatile uint32_t gs_pre;            /* the job: so many are kept back before it begins (Gapless) */
    volatile uint32_t gs_nseg;           /* the job: rates so far; from sample gs_at[i % 8] on gs_rate[i % 8] mHz */
    volatile uint32_t gs_at[8], gs_rate[8];
    volatile uint32_t gs_rd, gs_under, gs_late;      /* pgen.c: samples taken; how often it ran dry; quarters written too late */
    int16_t gs_pcm[1 << 17];
} spec_shm_t;

/* proll.c: k bytes from place a on are not there; the same a again: the hole grew */
static inline void spec_hole(spec_shm_t *s, uint32_t a, uint32_t k)
{
    uint32_t n = s->sq_hn, i = n % SPEC_HOLES;
    if (s->sq_ha[i] == s->sq_hb[i] || (a != s->sq_ha[i] && a != s->sq_hb[i])) {
        i = ++n % SPEC_HOLES;
        s->sq_hb[i] = a;
        __sync_synchronize();
        s->sq_ha[i] = a;
    }
    s->sq_hb[i] = a + k;                         /* (before the places count on: what is not there is never taken for something) */
    s->sq_hn = n;
    __sync_synchronize();
    s->sq_w = a + k;
}
static inline void spec_holes_none(spec_shm_t *s)
{
    s->sq_sb = s->sq_sa = 0;
    for (int i = 0; i < SPEC_HOLES; i++) s->sq_ha[i] = s->sq_hb[i] = 0;
}
