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
 *    spectrum mode has them (knobs and a few keys), for the job.
 * Everything is a plain value or array: no pointers cross the processes.
 *
 * The LCR meter and the voltmeter (meter.c, docs/METER.md) use the same
 * memory for the same three things, with "full" set and no picture: their
 * screen is the whole LCD. They and the analyzer never run together
 * (views.c).
 */
#pragma once
#include <stdint.h>

#define SPEC_SHM        "/tmp/dsomod-spec.shm"
#define SPEC_MAGIC      0x43455053u      /* "SPEC" */
#define SPEC_VERSION    4
#define SPEC_FRAMES     4                /* the ring */
#define SPEC_MAXPTS     16384            /* samples a channel a frame */
#define SPEC_IMG_W      800
#define SPEC_IMG_H      480
#define SPEC_HEAD_H 34                        /* the picture's two header lines (spec_ui.c, pspec_top) */
#define SPEC_KEYS       64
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
                                          * phoenix paints nothing there, and gets no key */
    uint32_t pad[3];
    spec_key_t keys[SPEC_KEYS];
    spec_frame_t fr[SPEC_FRAMES];
    uint16_t img[2][SPEC_IMG_W * SPEC_IMG_H];
} spec_shm_t;
