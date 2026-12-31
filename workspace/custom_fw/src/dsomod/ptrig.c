/* ptrig.c - nograb.so: the edge trigger's level and band when the V/div
 * changes (phoenix 20250418 only; docs/TRIGGER.md#on-vdiv-dsomod).
 *
 * phoenix keeps the edge level as a code on the screen, 25 to a division
 * from the middle, the channel's offset included (the level marker's place,
 * -100..100). It writes it to the FPGA with a band of h codes on each side
 * (W 0x13/0x14 for CH1, 0x15/0x16 for CH2): trig_edge_set_level (0x46144)
 * takes h from a table by the source channel's V/div step (0xc9d3c) and
 * calls the writer 0xbe720(ch, level, h); it does nothing when the code
 * has not changed. On a V/div change (seen in the emulator):
 *   - the V/div knob (0x3fef0, event ch_vb): the screen's handler
 *     (sing_wnd_on_model_event, 0x2fb7c) keeps the level's value in volts,
 *     kept on the screen, and sets it with trig_edge_set_level. A level on
 *     the channel's zero line keeps its code, so its band stays that of
 *     the old step; a level that had to be kept on the screen has lost its
 *     value when the V/div steps back;
 *   - :CHANnel<n>:SCALe without fine steps (0x8f1d8 -> 0x40188, event
 *     ch_off_vb only), and setup and waveform loads: the level keeps its
 *     code, so its place on the screen, and the band stays as it was.
 *
 * Setting: VDIV= in /etc/dsomod/trigger.conf (Trigger > Edge > On V/div,
 * "dsomod trig vdiv"), read at each V/div change:
 *   band   (default) after phoenix has done the above, the band is written
 *          for the new step with phoenix's own table and writer;
 *   volts  the same, and on the knob the level asked for is remembered
 *          while only the V/div changes: where phoenix had to keep it on
 *          the screen, stepping back gives it back. It is set by running
 *          the screen's handler (0x2fb7c) once more with the marker
 *          (0xe8de4) at that level and the V/div it saved (0xea8f0) equal
 *          to the current one, so phoenix keeps it on the screen, sets it
 *          (band too) and redraws the marker and the readout itself; the
 *          handler ignores its first argument and does nothing unless the
 *          scope window is active, and then the marker is put back;
 *   stock  nothing.
 *
 * How: a listener in phoenix's verti model list (model_notify 0x41d68:
 * event nodes {name, listeners, next}, listeners {fn, ctx, next}, called
 * fn(ctx, event, arg)), added once from the GUI thread when phoenix first
 * draws; phoenix adds its own listeners at start only, so this one runs
 * after the screen's. Events:
 *   ch_vb_before  before every V/div change: the channel's V/div and level
 *   ch_vb         the V/div knob, and :CHANnel<n>:SCALe with fine steps
 *                 (0x40230)
 *   ch_off_vb     every other change (0x40188, 0x400e0, 0x3f980): setup and
 *                 waveform loads, :CHANnel<n>:SCALe, Auto Set, Auto Range,
 *                 calibration
 * Volts acts only on ch_vb, within 200 ms of the channel's ch_vb_before. A
 * waveform file sets its level before its V/div (0x5a5b0); nothing here
 * moves a level on ch_off_vb. Nothing is done while phoenix runs a special
 * task (Auto Set, self-calibration, the factory tests: 0x98dd58 not 0) or
 * Auto Range (0x9a62f9), which set the level themselves; when the trigger
 * type is not Edge (0x98cbd0); or when its source (0x98cbd8) is not the
 * channel that changed. Volts leaves an inverted channel's level to phoenix
 * (its level is the marker negated, 0x27724); the band is still written.
 * The channel is read from 0x98cb88, which every path sets before it
 * notifies (the event's argument is not set on all of them).
 *
 * Everything is checked first (CHECK below); with any other phoenix, or in
 * safe mode, nothing is added. Boot report line "trig_vdiv".
 *
 * Sensitivity (SENS= in trigger.conf, docs/TRIGGER.md#sensitivity): every
 * writer of the edge level goes through 0xbe6fc(ch, level, h), three words
 * that only turn the arguments for 0xbdcb8 (whose own first two go to
 * band_regs(), which keeps the level within the registers). Its first two become a jump to
 * band_write(), which halves or doubles h for the Edge type, outside Auto
 * Set and the other special tasks. With SENS=normal it passes h on, and so
 * with SENS=auto, where the 200 ms timer then widens the source's band past
 * the noise pmeas.c measures on its edge, and further while captures go
 * through the level on the other slope (palign.c counts them; tl_noisy in
 * tlevel.h).
 *
 * Auto Level (AUTOLEVEL=on, docs/TRIGGER.md#auto-level): in Auto sweep,
 * when nothing has triggered for a second and the FPGA's extremes of the
 * source channel (R 0x08, R 0x09, as phoenix's own 50% item reads) show a
 * signal the level misses, the level goes to its middle through
 * trig_edge_set_level, as :TRIGger:EDGe:LEVel would (tlevel.h decides).
 *
 * Both run from phoenix's 200 ms status timer, on its UI thread:
 * anolis_wnd_manager_get_key_event is called there and nowhere else, while
 * the scope's screen is shown. Boot report line "trig_level".
 */
#define _GNU_SOURCE
#include <stdint.h>
#include <string.h>
#include <fcntl.h>
#include <time.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include "tlevel.h"
#include "thold.h"

#define HIDDEN __attribute__((visibility("hidden")))
void phook_report(const char *name, const char *state, const char *detail) HIDDEN;
void *phook_real_fn(const char *lib, const char *name) HIDDEN;
void phook_report_at(const char *name, const char *state, const char *pre, uint32_t at, const char *post) HIDDEN;
int phook_conf_is(const char *line) HIDDEN;

#define TRIG_CONF   "/etc/dsomod/trigger.conf"

/* phoenix 20250418 */
#define VERTI_LIST  0x98cb84u   /* event node *: the verti model's events */
#define VERTI_CH    0x98cb88u   /* int: the channel the last event is about */
#define CH_BASE     0x98c9d8u   /* 32 bytes a channel: */
#define CH_ON       0           /*   u8 */
#define CH_VDIV     2           /*   u16 V/div index */
#define CH_OFFSET   20          /*   int offset, in level codes */
#define CH_INVERT   29          /*   u8 */
#define TRIG_BASE   0x98cbc8u
#define TRIG_TYPE   8           /* int: 0 = Edge */
#define TRIG_SRC    16          /* u16: 0 = CH1, 1 = CH2 */
#define TRIG_LEVEL  20          /* int per source: the edge level code */
#define TRIG_SLOPE  36          /* u16: 0 rising, 1 falling, 2 either */
#define SPECIAL     (0x98d150u + 0xc08)  /* int: Auto Set, calibration, tests */
#define AUTORANGE   (0x9a60c0u + 0x239)  /* u8 */
#define BAND_TABLE  0xc9d3cu    /* int[9]: h by V/div index, 7 above 8 */
#define F_WRITE     0xbe720u    /* int (int ch, int level, int h) */
#define F_VDIV      0x3fa3cu    /* void (int64_t *out, int ch, int 1) */
#define F_SCREEN    0x2fb7cu    /* the screen's model handler (ctx, event, int *ch) */
#define MARKER      0xe8de4u    /* int per channel: the level marker, plot 0xe8840 + 0x5a4 */
#define ZEROS       0xe8dc0u    /* int per channel: the place of its zero line, plot 0xe8840 + 0x580 */
#define SAVED_VDIV  0xea8f0u    /* int64 per channel: the V/div the screen saved at ch_vb_before */
#define F_LEVEL     0x46144u    /* int (int level): trig_edge_set_level */
#define F_BAND      0xbe6fcu    /* (int ch, int level, int h): replaced */
#define F_BANDW     0xbdcb8u    /* int (int ch, int level, int level, int h): the registers */
#define F_STATE     0x56994u    /* int (void): what the state badge shows; 1 AUTO, 2 TRIG'D, 3 and 4 waiting */
#define F_READ      0xbf3f0u    /* int (int reg, uint16_t *): an FPGA register */
#define W_COPY      0x9bffacu   /* uint16_t[]: what phoenix wrote to each FPGA register last */
#define RUNNING     0x98d164u   /* u8 */
#define SINGLE      0x98dcecu   /* u8 */
#define READ_MODE   0x98d158u   /* int: 0 captures with a trigger, 1 roll, 2 scan */
#define SWEEP       0x98cbd4u   /* int: 0 = Auto */
#define LEVEL_MAX   100         /* the marker's range, 4 divisions */
#define SNAP_US     200000      /* ch_vb within this of its ch_vb_before */

void pui_watch(int box, const void *p, int n) __attribute__((visibility("hidden")));   /* pui.c */

static const struct { uint32_t at, word; } CHECK[] = {
    /* verti_get_listeners: return 0x98cb84 (the verti model's event list) */
    { 0x40490, 0xe59f0000 }, { 0x40494, 0xe12fff1e }, { 0x40498, 0x0098cb84 },
    /* model_notify: event nodes {name, listeners, next}, listeners {fn, ctx, next}, fn(ctx, event, arg) */
    { 0x41d68, 0xe92d4070 }, { 0x41d6c, 0xe5904000 }, { 0x41d70, 0xe3540000 }, { 0x41d74, 0x08bd8070 },
    { 0x41d78, 0xe1a05001 }, { 0x41d7c, 0xe1a06002 }, { 0x41d80, 0xea000002 }, { 0x41d84, 0xe5944008 },
    { 0x41d88, 0xe3540000 }, { 0x41d8c, 0x0a000010 }, { 0x41d90, 0xe5941000 }, { 0x41d94, 0xe1a00005 },
    { 0x41d98, 0xebff6304 }, { 0x41d9c, 0xe3500000 }, { 0x41da0, 0x1afffff7 }, { 0x41da4, 0xe5944004 },
    { 0x41da8, 0xe3540000 }, { 0x41dac, 0x08bd8070 }, { 0x41db0, 0xe5943000 }, { 0x41db4, 0xe5940004 },
    { 0x41db8, 0xe1a02006 }, { 0x41dbc, 0xe1a01005 }, { 0x41dc0, 0xe12fff33 }, { 0x41dc4, 0xe5944008 },
    { 0x41dc8, 0xe3540000 }, { 0x41dcc, 0x1afffff7 }, { 0x41dd0, 0xe8bd8070 }, { 0x41dd4, 0xe8bd8070 },
    /* trig_edge_set_level(level): h = table[V/div index] (7 above 8), 0xbe720(src, level, h), store, notify */
    { 0x46144, 0xe92d40f0 }, { 0x46148, 0xe59f4078 }, { 0x4614c, 0xe24dd00c }, { 0x46150, 0xe1d461b0 },
    { 0x46154, 0xe2867004 }, { 0x46158, 0xe0843107 }, { 0x4615c, 0xe5933004 }, { 0x46160, 0xe1530000 },
    { 0x46164, 0x03a06000 }, { 0x46168, 0x0a000013 }, { 0x4616c, 0xe3a02001 }, { 0x46170, 0xe1a01006 },
    { 0x46174, 0xe1a05000 }, { 0x46178, 0xe28d0004 }, { 0x4617c, 0xebffe61b }, { 0x46180, 0xe59d3004 },
    { 0x46184, 0xe1a00006 }, { 0x46188, 0xe3530008 }, { 0x4618c, 0x959f2038 }, { 0x46190, 0x83a02007 },
    { 0x46194, 0xe1a01005 }, { 0x46198, 0x97922103 }, { 0x4619c, 0xeb01e15f }, { 0x461a0, 0xe2506000 },
    { 0x461a4, 0xba000004 }, { 0x461a8, 0xe0842107 }, { 0x461ac, 0xe5a25004 }, { 0x461b0, 0xe59f1018 },
    { 0x461b4, 0xe59f0018 }, { 0x461b8, 0xebffeeea }, { 0x461bc, 0xe1a00006 }, { 0x461c0, 0xe28dd00c },
    { 0x461c4, 0xe8bd80f0 }, { 0x461c8, 0x0098cbc8 }, { 0x461cc, 0x000c9d3c }, { 0x461d0, 0x000c7458 },
    { 0x461d4, 0x0098ce38 },
    /* 0xbe720 -> 0xbe6fc -> 0xbdcb8(ch, level, level, h): W 0x13/0x14 or 0x15/0x16, then 0xbdc7c(ch) */
    { 0xbe6fc, 0xe1a03002 }, { 0xbe700, 0xe1a02001 }, { 0xbe704, 0xeafffd6b },
    { 0xbe720, 0xeafffff5 },
    { 0xbdcb8, 0xe92d4070 }, { 0xbdcbc, 0xe2814080 }, { 0xbdcc0, 0xe084c003 }, { 0xbdcc4, 0xe2822080 },
    { 0xbdcc8, 0xe1cccfcc }, { 0xbdccc, 0xe0633002 }, { 0xbdcd0, 0xe1c33fc3 }, { 0xbdcd4, 0xe35c00ff },
    { 0xbdcd8, 0xb1a0500c }, { 0xbdcdc, 0xa3a050ff }, { 0xbdce0, 0xe35300ff }, { 0xbdce4, 0xa3a030ff },
    { 0xbdce8, 0xe2506000 }, { 0xbdcec, 0x0a000005 }, { 0xbdcf0, 0xe3560001 }, { 0xbdcf4, 0x0a00000f },
    { 0xbdcf8, 0xe1a00006 }, { 0xbdcfc, 0xebffffde }, { 0xbdd00, 0xe3a00000 }, { 0xbdd04, 0xe8bd8070 },
    { 0xbdd08, 0xe1833402 }, { 0xbdd0c, 0xe1a01803 }, { 0xbdd10, 0xe1a01821 }, { 0xbdd14, 0xe3a00013 },
    { 0xbdd18, 0xeb000662 }, { 0xbdd1c, 0xe20410ff }, { 0xbdd20, 0xe1811405 }, { 0xbdd24, 0xe1a01801 },
    { 0xbdd28, 0xe1a01821 }, { 0xbdd2c, 0xe3a00014 }, { 0xbdd30, 0xeb00065c }, { 0xbdd34, 0xeaffffef },
    { 0xbdd38, 0xe1833402 }, { 0xbdd3c, 0xe1a01803 }, { 0xbdd40, 0xe1a01821 }, { 0xbdd44, 0xe3a00015 },
    { 0xbdd48, 0xeb000656 }, { 0xbdd4c, 0xe20410ff }, { 0xbdd50, 0xe1811405 }, { 0xbdd54, 0xe1a01801 },
    { 0xbdd58, 0xe1a01821 }, { 0xbdd5c, 0xe3a00016 }, { 0xbdd60, 0xeb000650 }, { 0xbdd64, 0xeaffffe3 },
    /* the band table, codes by V/div index 0..8 */
    { 0xc9d3c, 0x00000019 }, { 0xc9d40, 0x00000017 }, { 0xc9d44, 0x00000019 }, { 0xc9d48, 0x0000000f },
    { 0xc9d4c, 0x0000000f }, { 0xc9d50, 0x0000000f }, { 0xc9d54, 0x0000000f }, { 0xc9d58, 0x00000007 },
    { 0xc9d5c, 0x0000000f },
    /* verti_get_vdiv_index: u16 at 0x98c9d8 + 32 * ch + 2 */
    { 0x3f9f0, 0xe59f3014 }, { 0x3f9f4, 0xe3520000 }, { 0x3f9f8, 0xe0831281 }, { 0x3f9fc, 0x11d130b2 },
    { 0x3fa00, 0x01d138b2 }, { 0x3fa04, 0xe5803000 }, { 0x3fa08, 0xe12fff1e }, { 0x3fa0c, 0x0098c9d8 },
    /* 0x3fa3c(int64 *out, ch, 1): the channel's V/div value, fine steps included */
    { 0x3fa3c, 0xe3520000 }, { 0x3fa40, 0xe92d47f0 }, { 0x3fa44, 0xe59f30dc }, { 0x3fa48, 0x0a000006 },
    { 0x3fa4c, 0xe0831281 }, { 0x3fa50, 0xe5d1c010 }, { 0x3fa54, 0xe1d120b2 }, { 0x3fa58, 0xe35c0000 },
    { 0x3fa5c, 0x0a00000f }, { 0x3fa60, 0xe5914008 }, { 0x3fa64, 0xea000005 }, { 0x3fa68, 0xe083c281 },
    { 0x3fa6c, 0xe5dc2090 }, { 0x3fa70, 0xe3520000 }, { 0x3fa74, 0xe1dc28b2 }, { 0x3fa78, 0x0a000008 },
    { 0x3fa7c, 0xe59c4088 }, { 0x3fa80, 0xe0833102 }, { 0x3fa84, 0xe3520000 }, { 0x3fa88, 0xe5938104 },
    { 0x3fa8c, 0xe59f3094 }, { 0x3fa90, 0x1a000007 }, { 0x3fa94, 0xe5808000 }, { 0x3fa98, 0xe5802004 },
    { 0x3fa9c, 0xe8bd87f0 }, { 0x3faa0, 0xe0833102 }, { 0x3faa4, 0xe5932104 }, { 0x3faa8, 0xe3a03000 },
    { 0x3faac, 0xe880000c }, { 0x3fab0, 0xe8bd87f0 }, { 0x3fab4, 0xe0833102 }, { 0x3fab8, 0xe1a05000 },
    { 0x3fabc, 0xe5930100 }, { 0x3fac0, 0xeb02134e }, { 0x3fac4, 0xe1a06000 }, { 0x3fac8, 0xe1a07001 },
    { 0x3facc, 0xe1a00008 }, { 0x3fad0, 0xeb02134a }, { 0x3fad4, 0xe1a02006 }, { 0x3fad8, 0xe1a03007 },
    { 0x3fadc, 0xeb02129b }, { 0x3fae0, 0xe3a02000 }, { 0x3fae4, 0xe59f3040 }, { 0x3fae8, 0xeb02141f },
    { 0x3faec, 0xe1a08000 }, { 0x3faf0, 0xe1a00004 }, { 0x3faf4, 0xe1a09001 }, { 0x3faf8, 0xeb021349 },
    { 0x3fafc, 0xe1a02000 }, { 0x3fb00, 0xe1a03001 }, { 0x3fb04, 0xe1a00008 }, { 0x3fb08, 0xe1a01009 },
    { 0x3fb0c, 0xeb02137b }, { 0x3fb10, 0xe1a02006 }, { 0x3fb14, 0xe1a03007 }, { 0x3fb18, 0xeb02128d },
    { 0x3fb1c, 0xeb021741 }, { 0x3fb20, 0xe1c500f0 }, { 0x3fb24, 0xe8bd87f0 }, { 0x3fb28, 0x0098c9d8 },
    { 0x3fb2c, 0x40490000 },
    /* verti_get_offset(ch, 1): int at 0x98c9d8 + 32 * ch + 20 */
    { 0x3f86c, 0xe59f3010 }, { 0x3f870, 0xe3510000 }, { 0x3f874, 0xe0830280 }, { 0x3f878, 0x15900014 },
    { 0x3f87c, 0x05900094 }, { 0x3f880, 0xe12fff1e }, { 0x3f884, 0x0098c9d8 },
    /* verti_get_invert(ch): u8 at 0x98c9d8 + 32 * ch + 29 */
    { 0x40450, 0xe59f3008 }, { 0x40454, 0xe0830280 }, { 0x40458, 0xe5d0001d }, { 0x4045c, 0xe12fff1e },
    { 0x40460, 0x0098c9d8 },
    /* trig_get_type: int at 0x98cbc8 + 8 */
    { 0x45dc0, 0xe59f3004 }, { 0x45dc4, 0xe5930008 }, { 0x45dc8, 0xe12fff1e }, { 0x45dcc, 0x0098cbc8 },
    /* trigger source: u16 at 0x98cbc8 + 16; its edge level: int at 0x98cbc8 + 20 + 4 * source */
    { 0x46108, 0xe59f3004 }, { 0x4610c, 0xe1d301b0 }, { 0x46110, 0xe12fff1e }, { 0x46114, 0x0098cbc8 },
    { 0x46118, 0xe59f300c }, { 0x4611c, 0xe1d321b0 }, { 0x46120, 0xe0833102 }, { 0x46124, 0xe5930014 },
    { 0x46128, 0xe12fff1e }, { 0x4612c, 0x0098cbc8 },
    /* 0x5b558(task): g_acq_special_task = int at 0x98d150 + 0xc08 */
    { 0x5b558, 0xe59f3010 }, { 0x5b55c, 0xe92d4010 }, { 0x5b560, 0xe5830c08 }, { 0x5b564, 0xebfffead },
    { 0x5b568, 0xe3a00000 }, { 0x5b56c, 0xe8bd8010 }, { 0x5b570, 0x0098d150 },
    /* 0x7d860: Auto Range on = u8 at 0x9a60c0 + 0x239 */
    { 0x7d860, 0xe59f3004 }, { 0x7d864, 0xe5d30239 }, { 0x7d868, 0xe12fff1e }, { 0x7d86c, 0x009a60c0 },
    /* verti_set_vdiv_index: [0x98cb88] = ch; notify ch_vb_before; index = new; apply; notify ch_off_vb */
    { 0x401a4, 0xe1a02006 }, { 0x401a8, 0xe1a05001 }, { 0x401ac, 0xe5a201b0 }, { 0x401b0, 0xe1a04000 },
    { 0x401b4, 0xe59f106c }, { 0x401b8, 0xe2860f6b }, { 0x401bc, 0xeb0006e9 },
    { 0x401fc, 0xe1c750b2 }, { 0x40200, 0xeb01ee22 }, { 0x40204, 0xe2862e1b }, { 0x40208, 0xe59f101c },
    { 0x4020c, 0xe1a04000 }, { 0x40210, 0xe2860f6b }, { 0x40214, 0xeb0006d3 }, { 0x40218, 0xe1a00004 },
    { 0x4021c, 0xe28dd00c }, { 0x40220, 0xe8bd80f0 }, { 0x40224, 0x0098c9d8 }, { 0x40228, 0x000c72d0 },
    { 0x4022c, 0x000c72f8 },
    /* 0x40230 (from :CHANnel<n>:SCALe): notify ch_vb */
    { 0x40230, 0xe59f000c }, { 0x40234, 0xe59f100c }, { 0x40238, 0xe2802e1b }, { 0x4023c, 0xe2800f6b },
    { 0x40240, 0xea0006c8 }, { 0x40244, 0x0098c9d8 }, { 0x40248, 0x000c7440 },
    /* the V/div knob 0x3fef0: [0x98cb88] = ch; notify ch_vb_before; index = new; post; notify ch_vb */
    { 0x3fef0, 0xe92d4ff0 }, { 0x3fef4, 0xe59f41cc }, { 0x3fef8, 0xe1a0a280 }, { 0x3fefc, 0xe1a02004 },
    { 0x3ff00, 0xe084600a }, { 0x3ff04, 0xe5a201b0 }, { 0x3ff08, 0xe24dd01c }, { 0x3ff0c, 0xe1a08000 },
    { 0x3ff10, 0xe1a05001 }, { 0x3ff14, 0xe2840f6b }, { 0x3ff18, 0xe59f11ac }, { 0x3ff1c, 0xe596b014 },
    { 0x3ff20, 0xe1d690b2 }, { 0x3ff24, 0xeb00078f },
    { 0x3ff5c, 0xe1c6c0b2 }, { 0x3ff60, 0xe893000f }, { 0x3ff64, 0xeb005a11 }, { 0x3ff68, 0xe59f1160 },
    { 0x3ff6c, 0xe2840f6b }, { 0x3ff70, 0xe2842e1b }, { 0x3ff74, 0xeb00077b },
    { 0x400c8, 0x0098c9d8 }, { 0x400cc, 0x000c72d0 }, { 0x400d0, 0x000c7440 }, { 0x400d4, 0x000c9804 },
    { 0x400d8, 0x000c9858 }, { 0x400dc, 0x0098cb88 },
    /* the event names */
    { 0xc72d0, 0x765f6863 }, { 0xc72d4, 0x65625f62 }, { 0xc72d8, 0x65726f66 }, { 0xc72dc, 0x00000000 },
    { 0xc72f8, 0x6f5f6863 }, { 0xc72fc, 0x765f6666 }, { 0xc7300, 0x00000062 },
    { 0xc7440, 0x765f6863 }, { 0xc7444, 0x00000062 },
    /* the screen's handler 0x2fb7c(ctx unused, event, int *ch): the active activity, the scope window's name */
    { 0x2fb7c, 0xe92d43f0 }, { 0x2fb80, 0xe24dd03c }, { 0x2fb84, 0xe1a05001 }, { 0x2fb88, 0xe1a06002 },
    { 0x2fb8c, 0xebffa9fb }, { 0x2fb90, 0xebffaa54 }, { 0x2fb94, 0xe1a04000 }, { 0x2fb98, 0xeb025151 },
    { 0x2fb9c, 0xe3540000 }, { 0x2fba0, 0x0a00002a }, { 0x2fba4, 0xe59f1f70 }, { 0x2fba8, 0xe284000c },
    { 0x2fbac, 0xebffab7f }, { 0x2fbb0, 0xe3500000 }, { 0x2fbb4, 0x1a000025 }, { 0x2fbb8, 0xe59f1f60 },
    { 0x2fbbc, 0xe1a00005 },
    /* its ch_vb branch: strcmp(event, "ch_vb") -> 0x2fee0 */
    { 0x2fd1c, 0xe59f1e1c }, { 0x2fd20, 0xe1a00005 }, { 0x2fd24, 0xebffab21 }, { 0x2fd28, 0xe3500000 },
    { 0x2fd2c, 0x0a00006b },
    { 0x30b40, 0x000c7440 },
    /* ch = *arg; math redraw; ch == trigger source -> 0x30284; overlays (0x284b4), trig info (0x2b904) */
    { 0x2fee0, 0xe5966000 }, { 0x2fee4, 0xeb00bba6 }, { 0x2fee8, 0xe3500004 }, { 0x2feec, 0x0a000051 },
    { 0x2fef0, 0xe1a00004 }, { 0x2fef4, 0xebffe8b0 }, { 0x2fef8, 0xe1a00004 }, { 0x2fefc, 0xebffe8cf },
    { 0x2ff00, 0xe3560008 }, { 0x2ff04, 0x0a000050 }, { 0x2ff08, 0xeb006717 }, { 0x2ff0c, 0xe1560000 },
    { 0x2ff10, 0x0a0000db }, { 0x2ff14, 0xe59f5c14 }, { 0x2ff18, 0xe59f0c14 }, { 0x2ff1c, 0xebffe164 },
    { 0x2ff20, 0xe1a00004 }, { 0x2ff24, 0xebffee76 },
    /* marker = (marker - offset marker) * saved V/div / V/div + offset marker, kept in range; 0x27234; trig_apply_level_from_plot(0xe8840, ch) */
    { 0x30284, 0xeb0056cd }, { 0x30288, 0xe28d300c }, { 0x3028c, 0xe28d2008 }, { 0x30290, 0xe1a01006 },
    { 0x30294, 0xeb00645e }, { 0x30298, 0xe3a03000 }, { 0x3029c, 0xe28d0038 }, { 0x302a0, 0xe3a02000 },
    { 0x302a4, 0xe16021f0 }, { 0x302a8, 0xe1a01006 }, { 0x302ac, 0xe3a02001 }, { 0x302b0, 0xeb003de1 },
    { 0x302b4, 0xe59f3964 }, { 0x302b8, 0xe2862e41 }, { 0x302bc, 0xe0832182 }, { 0x302c0, 0xe1c203d8 },
    { 0x302c4, 0xe2865f5a }, { 0x302c8, 0xe0832106 }, { 0x302cc, 0xe5927588 }, { 0x302d0, 0xe0835105 },
    { 0x302d4, 0xeb02516c }, { 0x302d8, 0xe1a08000 }, { 0x302dc, 0xe1a09001 }, { 0x302e0, 0xe1cd02d8 },
    { 0x302e4, 0xeb025168 }, { 0x302e8, 0xe1a02000 }, { 0x302ec, 0xe1a03001 }, { 0x302f0, 0xe1a00008 },
    { 0x302f4, 0xe1a01009 }, { 0x302f8, 0xeb02521b }, { 0x302fc, 0xe1a08000 }, { 0x30300, 0xe595000c },
    { 0x30304, 0xe1a09001 }, { 0x30308, 0xe0670000 }, { 0x3030c, 0xeb025144 }, { 0x30310, 0xe1a02000 },
    { 0x30314, 0xe1a03001 }, { 0x30318, 0xe1a00008 }, { 0x3031c, 0xe1a01009 }, { 0x30320, 0xeb025176 },
    { 0x30324, 0xeb0252ea }, { 0x30328, 0xe3a02001 }, { 0x3032c, 0xe1a01006 }, { 0x30330, 0xe0803007 },
    { 0x30334, 0xe585300c }, { 0x30338, 0xe28d0010 }, { 0x3033c, 0xeb003dab }, { 0x30340, 0xe28d2018 },
    { 0x30344, 0xe28d1014 }, { 0x30348, 0xe59d0010 }, { 0x3034c, 0xeb020d74 }, { 0x30350, 0xe595200c },
    { 0x30354, 0xe59d3018 }, { 0x30358, 0xe1520003 }, { 0x3035c, 0xba000002 }, { 0x30360, 0xe59d3014 },
    { 0x30364, 0xe1520003 }, { 0x30368, 0xda000000 }, { 0x3036c, 0xe585300c }, { 0x30370, 0xe3a02000 },
    { 0x30374, 0xe1a01006 }, { 0x30378, 0xe1a00002 }, { 0x3037c, 0xebffdbac }, { 0x30380, 0xe1a01006 },
    { 0x30384, 0xe59f07a8 }, { 0x30388, 0xebffdce5 }, { 0x3038c, 0xeafffee0 }, { 0x30390, 0xe59f079c },
    /* their bases: 0xea838, plot 0xe8840, 0xe8838 (marker + 0x5ac + 4 * ch, saved V/div + 0x20b8 + 8 * ch) */
    { 0x30b30, 0x000ea838 }, { 0x30b34, 0x000e8840 },
    { 0x30c20, 0x000e8838 },
    /* trig_apply_level_from_plot(plot, ch): Edge level = marker (plot + 0x5a4 + 4 * ch), negated when inverted */
    { 0x27724, 0xe92d4070 }, { 0x27728, 0xe1a05001 }, { 0x2772c, 0xe1a04000 }, { 0x27730, 0xeb0079a2 },
    { 0x27734, 0xe1a06000 }, { 0x27738, 0xe1a00805 }, { 0x2773c, 0xe1a00820 }, { 0x27740, 0xeb006342 },
    { 0x27744, 0xe2463003 }, { 0x27748, 0xe3500000 }, { 0x2774c, 0x0a00000d }, { 0x27750, 0xe353000a },
    { 0x27754, 0x979ff103 }, { 0x27758, 0xea000058 }, { 0x2775c, 0x000277ec }, { 0x27760, 0x000278c0 },
    { 0x27764, 0x000277ec }, { 0x27768, 0x000278c0 }, { 0x2776c, 0x000278c0 }, { 0x27770, 0x000277ec },
    { 0x27774, 0x000278c0 }, { 0x27778, 0x000278c0 }, { 0x2777c, 0x000278c0 }, { 0x27780, 0x00027810 },
    { 0x27784, 0x00027844 }, { 0x27788, 0xe353000a }, { 0x2778c, 0x979ff103 }, { 0x27790, 0xea000052 },
    { 0x27794, 0x00027878 }, { 0x27798, 0x000278e0 }, { 0x2779c, 0x00027878 }, { 0x277a0, 0x000278e0 },
    { 0x277a4, 0x000278e0 }, { 0x277a8, 0x00027878 }, { 0x277ac, 0x000278e0 }, { 0x277b0, 0x000278e0 },
    { 0x277b4, 0x000278e0 }, { 0x277b8, 0x00027894 }, { 0x277bc, 0x000277c0 }, { 0x277c0, 0xeb008315 },
    { 0x277c4, 0xe0840100 }, { 0x277c8, 0xe59065a4 }, { 0x277cc, 0xeb00831e }, { 0x277d0, 0xe1a01005 },
    { 0x277d4, 0xe1a02006 }, { 0x277d8, 0xe0840100 }, { 0x277dc, 0xe59035a4 }, { 0x277e0, 0xe8bd4070 },
    { 0x277e4, 0xe3a0000d }, { 0x277e8, 0xea008788 }, { 0x277ec, 0xe0840105 }, { 0x277f0, 0xe59035c4 },
    { 0x277f4, 0xe59025b4 }, { 0x277f8, 0xe1a01005 }, { 0x277fc, 0xe1a00006 }, { 0x27800, 0xe2633000 },
    { 0x27804, 0xe2622000 }, { 0x27808, 0xe8bd4070 }, { 0x2780c, 0xea00877f }, { 0x27810, 0xeb0083d9 },
    { 0x27814, 0xe0840100 }, { 0x27818, 0xe59065a4 }, { 0x2781c, 0xeb0083e2 }, { 0x27820, 0xe1a01005 },
    { 0x27824, 0xe2666000 }, { 0x27828, 0xe1a02006 }, { 0x2782c, 0xe0840100 }, { 0x27830, 0xe59035a4 },
    { 0x27834, 0xe8bd4070 }, { 0x27838, 0xe3a0000c }, { 0x2783c, 0xe2633000 }, { 0x27840, 0xea008772 },
    { 0x27844, 0xeb0082f4 }, { 0x27848, 0xe0840100 }, { 0x2784c, 0xe59065a4 }, { 0x27850, 0xeb0082fd },
    { 0x27854, 0xe1a01005 }, { 0x27858, 0xe2666000 }, { 0x2785c, 0xe1a02006 }, { 0x27860, 0xe0840100 },
    { 0x27864, 0xe59035a4 }, { 0x27868, 0xe8bd4070 }, { 0x2786c, 0xe3a0000d }, { 0x27870, 0xe2633000 },
    { 0x27874, 0xea008765 }, { 0x27878, 0xe0844105 }, { 0x2787c, 0xe1a01005 }, { 0x27880, 0xe1a00006 },
    { 0x27884, 0xe59435c4 }, { 0x27888, 0xe59425b4 }, { 0x2788c, 0xe8bd4070 }, { 0x27890, 0xea00875e },
    { 0x27894, 0xeb0083b8 }, { 0x27898, 0xe0840100 }, { 0x2789c, 0xe59065a4 }, { 0x278a0, 0xeb0083c1 },
};

/* the same for Sensitivity and Auto Level */
static const struct { uint32_t at, word; } LCHECK[] = {
    /* acq_get_display_state: running, single, roll, sweep, time base, the FPGA's status bits */
    { 0x56994, 0xe92d4030 }, { 0x56998, 0xe59f40d8 }, { 0x5699c, 0xe24dd00c }, { 0x569a0, 0xe5d40014 },
    { 0x569a4, 0xe3500000 }, { 0x569a8, 0x0a000003 }, { 0x569ac, 0xe5d43b9c }, { 0x569b0, 0xe3530000 },
    { 0x569b4, 0x0a000002 }, { 0x569b8, 0xe3a00004 }, { 0x569bc, 0xe28dd00c }, { 0x569c0, 0xe8bd8030 },
    { 0x569c4, 0xe5943008 }, { 0x569c8, 0xe3530001 }, { 0x569cc, 0x03a00005 }, { 0x569d0, 0x0afffff9 },
    { 0x569d4, 0xebffbd82 }, { 0x569d8, 0xe3a01001 }, { 0x569dc, 0xe1a05000 }, { 0x569e0, 0xe28d0004 },
    { 0x569e4, 0xebff9e57 }, { 0x569e8, 0xe3550000 }, { 0x569ec, 0x1a000008 }, { 0x569f0, 0xe2844902 },
    { 0x569f4, 0xe5d43968 }, { 0x569f8, 0xe3530000 }, { 0x569fc, 0x1a00000a }, { 0x56a00, 0xe59d3004 },
    { 0x56a04, 0xe3530014 }, { 0x56a08, 0x8a000009 }, { 0x56a0c, 0xe3a00001 }, { 0x56a10, 0xeaffffe9 },
    { 0x56a14, 0xeb017d62 }, { 0x56a18, 0xe3500000 }, { 0x56a1c, 0x1affffe5 }, { 0x56a20, 0xe59d3004 },
    { 0x56a24, 0xe3530014 }, { 0x56a28, 0x8a000006 }, { 0x56a2c, 0xe3a00002 }, { 0x56a30, 0xeaffffe1 },
    { 0x56a34, 0xeb017d4e }, { 0x56a38, 0xe3500000 }, { 0x56a3c, 0x0a000006 }, { 0x56a40, 0xe3a00003 },
    { 0x56a44, 0xeaffffdc }, { 0x56a48, 0xeb017d49 }, { 0x56a4c, 0xe3500000 }, { 0x56a50, 0x1afffffa },
    { 0x56a54, 0xeb017d3d }, { 0x56a58, 0xeafffff3 }, { 0x56a5c, 0xeb017d50 }, { 0x56a60, 0xe3500000 },
    { 0x56a64, 0x1affffd3 }, { 0x56a68, 0xeb017d38 }, { 0x56a6c, 0xe3500000 }, { 0x56a70, 0x1affffed },
    { 0x56a74, 0xeaffffe4 }, { 0x56a78, 0x0098d150 },
    /* trig_get_sweep: 0x98cbc8 + 12 */
    { 0x45fe4, 0xe59f3004 }, { 0x45fe8, 0xe593000c }, { 0x45fec, 0xe12fff1e }, { 0x45ff0, 0x0098cbc8 },
    /* verti_get_chn_on: u8 at 0x98c9d8 + 32 * ch */
    { 0x3f5a4, 0xe59f3004 }, { 0x3f5a8, 0xe7d30280 }, { 0x3f5ac, 0xe12fff1e }, { 0x3f5b0, 0x0098c9d8 },
    /* fpga_read_reg16(reg, uint16_t *) */
    { 0xbf3f0, 0xe92d4030 }, { 0xbf3f4, 0xe3a02004 }, { 0xbf3f8, 0xe24dd00c }, { 0xbf3fc, 0xe1a0c100 },
    { 0xbf400, 0xe3a04000 }, { 0xbf404, 0xe1a05001 }, { 0xbf408, 0xe3e0305f }, { 0xbf40c, 0xe08d1002 },
    { 0xbf410, 0xe1a0000d }, { 0xbf414, 0xe58d4000 }, { 0xbf418, 0xe58d4004 }, { 0xbf41c, 0xe5cd3000 },
    { 0xbf420, 0xe5cdc001 }, { 0xbf424, 0xeb001045 }, { 0xbf428, 0xe1dd30b6 }, { 0xbf42c, 0xe1a00004 },
    { 0xbf430, 0xe1c530b0 }, { 0xbf434, 0xe28dd00c }, { 0xbf438, 0xe8bd8030 },
};

typedef int (*write_fn)(int ch, int level, int h);
typedef void (*vdiv_fn)(int64_t *out, int ch, int which);
typedef int (*screen_fn)(void *ctx, const char *event, void *arg);

struct lnode { void *fn; void *ctx; struct lnode *next; };
struct enode { const char *name; struct lnode *first; struct enode *next; };

enum { M_STOCK, M_BAND, M_VOLTS };

static struct lnode g_node[3];
static struct { int on, ch, level; int64_t vdiv; long long t; } g_snap; /* ch_vb_before */
static struct { int on, ch, code, off; int64_t prod; } g_mem;         /* volts asked for */

#define U8(a)  (*(volatile uint8_t *)(uintptr_t)(a))
#define U16(a) (*(volatile uint16_t *)(uintptr_t)(a))
#define I32(a) (*(volatile int32_t *)(uintptr_t)(a))

static long long now_us(void)
{
    struct timespec t;
    if (syscall(SYS_clock_gettime, CLOCK_MONOTONIC, &t)) return 0;
    return (long long)t.tv_sec * 1000000LL + t.tv_nsec / 1000;
}

/* KEY= in trigger.conf: the number of the choice its value starts with, else
 * dflt */
static int conf_choice(const char *key, const char *const *val, int nval, int dflt)
{
    char b[512];
    int fd = syscall(SYS_open, TRIG_CONF, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return dflt;
    int n = syscall(SYS_read, fd, b, sizeof b - 1);
    syscall(SYS_close, fd);
    if (n <= 0) return dflt;
    b[n] = 0;
    size_t kl = strlen(key);
    for (char *l = b; *l; ) {
        while (*l == ' ' || *l == '\t') l++;
        if (!strncmp(l, key, kl)) {
            char *v = l + kl;
            while (*v == ' ' || *v == '\t') v++;
            if (*v == '=') {
                v++;
                while (*v == ' ' || *v == '\t' || *v == '"') v++;
                for (int i = 0; i < nval; i++) if (!strncmp(v, val[i], strlen(val[i]))) return i;
                return dflt;
            }
        }
        while (*l && *l != '\n') l++;
        if (*l) l++;
    }
    return dflt;
}

/* On V/div; band when the file or the key is missing */
static int conf_mode(void)
{
    static const char *const V[] = { "stock", "band", "volts" };     /* M_... */
    return conf_choice("VDIV", V, 3, M_BAND);
}

static int64_t vdiv_of(int ch)
{
    int64_t v = 0;
    ((vdiv_fn)F_VDIV)(&v, ch, 1);
    return v;
}

/* for pspec.c: a channel's V/div in phoenix's unit; 0 until CHECK passed */
static int g_code_ok;
HIDDEN int64_t ptrig_vdiv(int ch);
HIDDEN int ptrig_captures(void);
/* 1: phoenix runs and takes whole captures (no scan, no roll) */
int ptrig_captures(void)
{
    return g_code_ok && U8(RUNNING) && I32(READ_MODE) == 0;
}
int64_t ptrig_vdiv(int ch)
{
    return g_code_ok && (ch == 0 || ch == 1) ? vdiv_of(ch) : 0;
}

/* a / b rounded to the nearest, b > 0 */
static int64_t div_round(int64_t a, int64_t b)
{
    return a >= 0 ? (a + b / 2) / b : -((-a + b / 2) / b);
}

static int on_verti(void *ctx, const char *ev, void *arg)
{
    (void)ctx; (void)arg;
    if (!ev) return 0;
    int ch = I32(VERTI_CH);
    if (ch < 0 || ch > 1) return 0;
    int busy = I32(SPECIAL) != 0 || U8(AUTORANGE) != 0;
    if (!strcmp(ev, "ch_vb_before")) {
        g_snap.on = 0;
        if (busy) return 0;
        g_snap.vdiv = vdiv_of(ch);
        g_snap.level = I32(TRIG_BASE + TRIG_LEVEL + 4u * (uint32_t)ch);
        g_snap.ch = ch;
        g_snap.t = now_us();
        g_snap.on = g_snap.vdiv > 0;
        return 0;
    }
    int user = !strcmp(ev, "ch_vb");
    if (!user && strcmp(ev, "ch_off_vb")) return 0;
    if (busy || I32(TRIG_BASE + TRIG_TYPE) != 0) return 0;
    int src = U16(TRIG_BASE + TRIG_SRC);
    if (src != ch) return 0;
    int mode = conf_mode();
    if (mode == M_STOCK) return 0;
    uint32_t chb = CH_BASE + 32u * (uint32_t)ch;
    unsigned idx = U16(chb + CH_VDIV);
    int h = idx <= 8 ? I32(BAND_TABLE + 4u * idx) : 7;
    int level = I32(TRIG_BASE + TRIG_LEVEL + 4u * (uint32_t)src);   /* phoenix's, after its handler */
    if (mode == M_VOLTS && user && g_snap.on && g_snap.ch == ch &&
        now_us() - g_snap.t < SNAP_US && !U8(chb + CH_INVERT)) {
        int64_t old = g_snap.vdiv, nv = vdiv_of(ch);
        g_snap.on = 0;
        if (nv > 0 && nv != old) {
            int off = I32(chb + CH_OFFSET);
            /* the level in volts, as code x V/div: the one asked for while
             * only the V/div changed, else the one before this step */
            int64_t prod = g_mem.on && g_mem.ch == ch && g_mem.code == g_snap.level && g_mem.off == off
                         ? g_mem.prod : (int64_t)(g_snap.level - off) * old;
            int64_t q = div_round(prod, nv);
            if (q > 4 * LEVEL_MAX) q = 4 * LEVEL_MAX;
            if (q < -4 * LEVEL_MAX) q = -4 * LEVEL_MAX;
            int nl = off + (int)q;
            if (nl > LEVEL_MAX) nl = LEVEL_MAX;
            if (nl < -LEVEL_MAX) nl = -LEVEL_MAX;
            g_mem.on = 1; g_mem.ch = ch; g_mem.code = nl; g_mem.off = off; g_mem.prod = prod;
            volatile int32_t *mk = (volatile int32_t *)(uintptr_t)(MARKER + 4u * (uint32_t)ch);
            volatile int64_t *sv = (volatile int64_t *)(uintptr_t)(SAVED_VDIV + 8u * (uint32_t)ch);
            if (nl != level && *mk == level) {
                /* phoenix's screen handler again, with the marker at the
                 * level asked for and the saved V/div the current one (a
                 * ratio of 1): it keeps the marker on the screen, sets the
                 * level from it (band too) and redraws the marker and the
                 * readout, as for its own knob step. Its level event alone
                 * would not redraw them while a key is handled. */
                int64_t sv_old = *sv;
                *sv = nv;
                *mk = nl;
                ((screen_fn)F_SCREEN)(NULL, "ch_vb", (void *)(uintptr_t)VERTI_CH);
                *sv = sv_old;
                int set = I32(TRIG_BASE + TRIG_LEVEL + 4u * (uint32_t)src);
                if (set == level) {                /* not taken: the scope window was not active */
                    if (*mk == nl) *mk = level;
                    g_mem.on = 0;
                } else g_mem.code = set;           /* what phoenix kept on the screen */
                return 0;
            }
        }
    }
    ((write_fn)F_WRITE)(ch, level, h);             /* the band for this step */
    return 0;
}

/* ------------------------------------------ Sensitivity, Auto Level */
static volatile int g_sens;                         /* SENS_... */
static int g_auto, g_on;                            /* Auto Level; the hook is in */
static struct { volatile int h; } g_band[2];        /* the band last written, 0: not seen */

HIDDEN void palign_set(int stock, int way);         /* palign.c: where the trace is placed; the independent trigger */

static int busy_now(void) { return I32(SPECIAL) != 0 || U8(AUTORANGE) != 0; }

/* phoenix's band for a channel's V/div step */
static int band_table(int ch)
{
    unsigned idx = U16(CH_BASE + 32u * (uint32_t)ch + CH_VDIV);
    return idx <= 8 ? I32(BAND_TABLE + 4u * idx) : 7;
}

/* what 0xbdcb8 jumps to. It limits the ends of the band to the registers' 8 bits, but not the level: over
 * SCPI one far outside the screen (20 V at 2 V/div) wrapped round into the signal and the scope triggered
 * there. Both levels are limited here, for all trigger types, then on with its two words that were replaced */
#define F_BANDW2    (F_BANDW + 8)
void band_regs(void) HIDDEN;
__asm__(".text\n.arm\n.align 2\n.hidden band_regs\n.global band_regs\n"
        "band_regs:\n cmp r1, #127\n movgt r1, #127\n cmn r1, #128\n mvnlt r1, #127\n"
        " cmp r2, #127\n movgt r2, #127\n cmn r2, #128\n mvnlt r2, #127\n"
        " push {r4, r5, r6, lr}\n add r4, r1, #128\n ldr pc, 1f\n1: .word 0xbdcc0\n");

/* what 0xbe6fc jumps to: any thread of phoenix */
static int band_write(int ch, int level, int h) __attribute__((used, noinline));
static int band_write(int ch, int level, int h)
{
    if (ch == 0 || ch == 1) {
        if (I32(TRIG_BASE + TRIG_TYPE) == 0 && !busy_now()) h = tl_band(h, g_sens);
        g_band[ch].h = h;
    }
    return ((int (*)(int, int, int, int))F_BANDW)(ch, level, level, h);
}

int pmeas_env(int ch, int *lo, int *hi) HIDDEN;     /* pmeas.c: the wave's extremes, 0..255 */
double pmeas_count(int ch) HIDDEN;                  /* the counter, Hz */
void pmeas_noise_watch(int ch) HIDDEN;              /* pmeas.c: measure the band the noise asks for on this channel, -1 none */
int pmeas_noise(int ch) HIDDEN;                     /* that band for the last second, -1: not known */
double pmeas_noise_hz(int ch) HIDDEN;               /* its frames' own frequency, Hz; 0: not known */
int pmeas_noise_fast(int ch) HIDDEN;                /* its clock was too fast for the frames: they show it folded */
double pmeas_counter(int ch) HIDDEN;                /* the counter's last second, Hz */
int pmeas_counter_sure(int ch) HIDDEN;              /* and it is a clock's: a signal too fast for the frames, not noise */
int pmeas_counter_over(int ch) HIDDEN;              /* it counted more than the frames can have: noise on the edges (mexact.h) */
void palign_slopes(unsigned *up, unsigned *down) HIDDEN;    /* palign.c: captures through the level up, down, so far */

static struct { volatile int need, h, learn; } g_noisy = { -1, 0, 0 };     /* for palign.c's stats */
HIDDEN void ptrig_auto(int *need, int *h, int *learn);
HIDDEN void ptrig_auto(int *need, int *h, int *learn) { *need = g_noisy.need; *h = g_noisy.h; *learn = g_noisy.learn; }

/* the band the Auto sensitivity wrote goes back to phoenix's */
static void give_back(tl_noise_t *n, int ch)
{
    unsigned r = U16(W_COPY + 2u * (uint32_t)(0x13 + 2 * ch));
    int level = (int)(r >> 8);
    if (n->h && level - (int)(r & 255) == n->h) band_write(ch, level - 128, band_table(ch));
    *n = (tl_noise_t){ 0 };
}

/* Normal sensitivity: less than phoenix's band for a fast signal, whose samples do not
 * reach it, and 15 codes where phoenix has 7 for a slow one that is large enough (tlevel.h).
 * Auto: the same for a fast signal, else past the noise on the edge while that is known */
static void widen(int src)
{
    static tl_wide_t W[2];
    static tl_hold_t fast[2];
    static tl_noise_t N[2];
    static int last = -1;
    static unsigned was_up, was_down;
    unsigned up, down, slope = U16(TRIG_BASE + TRIG_SLOPE);
    palign_slopes(&up, &down);
    int ups = (int)(up - was_up), downs = (int)(down - was_down);
    was_up = up;
    was_down = down;
    if (last != src || U8(CH_BASE + 32u * (uint32_t)src + CH_INVERT) || slope > 1 || pmeas_noise_fast(src)) ups = downs = 0;
    if (last != src && last >= 0) give_back(&N[last], last);
    if (last != src) N[src].settle = 10;
    last = src;
    if (g_sens != SENS_AUTO) give_back(&N[src], src);
    g_noisy.need = g_sens == SENS_AUTO ? pmeas_noise(src) : -1;
    g_noisy.h = N[src].h;
    g_noisy.learn = N[src].learn;
    if (!U8(RUNNING) || U8(SINGLE) || I32(READ_MODE) != 0) return;
    unsigned r = U16(W_COPY + 2u * (uint32_t)(0x13 + 2 * src));      /* the level, the level less the band */
    int level = (int)(r >> 8), lo = 1, hi = 0;
    pmeas_env(src, &lo, &hi);
    int now = level - (int)(r & 255), table = band_table(src), h = tl_hold(&fast[src], table, now, level, lo, hi, pmeas_count(src));
    int trig = ((int (*)(void))F_STATE)() == 2;
    if (fast[src].on) W[src] = (tl_wide_t){ 0 }, N[src] = (tl_noise_t){ 0 };
    else if (!h && g_sens == SENS_AUTO) {
        W[src] = (tl_wide_t){ 0 };
        double hz = pmeas_noise_hz(src);
        h = tl_noisy(&N[src], table, now, U16(CH_BASE + 32u * (uint32_t)src + CH_VDIV), level, lo, hi, g_noisy.need,
                     slope ? downs : ups, slope ? ups : downs,
                     (hz > 0 && pmeas_counter(src) > 1.02 * hz + 2 && !pmeas_counter_sure(src)) || pmeas_counter_over(src), trig);
    } else if (!h) h = tl_wide(&W[src], table, now, level, lo, hi, trig);
    if (h) band_write(src, level - 128, h);
}

void pmeas_codes(int ch, int frames) HIDDEN;        /* pmeas.c: count the codes of so many frames */
const int32_t *pmeas_codes_done(void) HIDDEN;       /* + 128; NULL: not all there yet */
unsigned pauto_runs(void) HIDDEN;                   /* pauto.c: how often Auto came to its end. (This timer does not run meanwhile) */

/* Auto has put the level into the middle of the wave: is it clear of humps there (tl_clear)? Four
 * frames are looked at, the first after 0.6 s: Auto's own are over then. Any change of a setting ends it */
static void after_auto(void)
{
    static struct { unsigned runs; int ran, wait, src, level, key; } a;
    if (pauto_runs() != a.runs) { a.runs = pauto_runs(); a.ran = 1; a.wait = 0; }
    if (!a.ran || (!a.wait && I32(SPECIAL) == 2)) return;
    int src = U16(TRIG_BASE + TRIG_SRC);
    uint32_t chb = CH_BASE + 32u * (uint32_t)(src & 1);
    int level = I32(TRIG_BASE + TRIG_LEVEL + 4u * (uint32_t)(src & 1)), key = U16(chb + CH_VDIV) * 4096 + I32(chb + CH_OFFSET);
    if (!a.wait++) { a.src = src; a.level = level; a.key = key; }
    if (busy_now() || src > 1 || src != a.src || level != a.level || key != a.key || I32(TRIG_BASE + TRIG_TYPE) != 0 ||
        !U8(RUNNING) || U8(chb + CH_INVERT) || a.wait > 25) { a.ran = 0; return; }
    if (a.wait == 4) pmeas_codes(src, 4);
    if (a.wait < 5 || !pmeas_codes_done()) return;
    a.ran = 0;
    int l = tl_clear(pmeas_codes_done(), level);
    if (l != NO_LEVEL && l >= -LEVEL_MAX && l <= LEVEL_MAX) ((int (*)(int))F_LEVEL)(l);
}

/* every 200 ms on phoenix's UI thread, with the scope's screen shown */
static void tick(void)
{
    static tl_auto_t A;
    static int was;                                 /* a band other than phoenix's was asked for */
    static unsigned n;
    if (n++ % 5 == 0) {                             /* once a second */
        static const char *const S[] = { "normal", "high", "low", "auto" };  /* SENS_... */
        static const char *const O[] = { "off", "on" };
        static const char *const P[] = { "fine", "stock" };
        static const char *const A[] = { "hardware", "independent" };
        g_sens = conf_choice("SENS", S, 4, SENS_AUTO);
        g_auto = conf_choice("AUTOLEVEL", O, 2, 0);
        palign_set(conf_choice("PLACE", P, 2, 0), conf_choice("ALIGN", A, 2, 0));
    }
    after_auto();
    int src = U16(TRIG_BASE + TRIG_SRC), plain = g_sens == SENS_NORMAL || g_sens == SENS_AUTO;   /* phoenix's band, or more */
    pmeas_noise_watch(g_sens == SENS_AUTO && src < 2 ? src : -1);
    if (I32(TRIG_BASE + TRIG_TYPE) != 0 || src > 1 || busy_now()) { A.wait = 0; A.seen = 0; return; }
    if (plain && !was) widen(src);
    if (plain && !was && !g_auto) return;
    uint32_t chb = CH_BASE + 32u * (uint32_t)src;
    int level = I32(TRIG_BASE + TRIG_LEVEL + 4u * (uint32_t)src), h = band_table(src);
    if (!plain || was) {
        /* the choice changed, or a band came from elsewhere (phoenix's start,
         * Auto Set): write it again */
        int want = tl_band(h, g_sens);
        if (g_band[src].h != want) ((write_fn)F_WRITE)(src, level, h);
        was = !plain;
    }
    if (!g_auto) { A.seen = A.have = 0; return; }
    if (!U8(RUNNING) || U8(SINGLE) || I32(READ_MODE) != 0 || I32(SWEEP) != 0 ||
        !U8(chb + CH_ON) || U8(chb + CH_INVERT)) { A.wait = 0; A.have = 0; return; }
    int state = ((int (*)(void))F_STATE)();
    uint16_t r = 0;
    ((int (*)(int, uint16_t *))F_READ)(8 + src, &r);
    int nl = tl_step(&A, state == 1 ? 0 : state == 2 ? 1 : 2, level, g_band[src].h ? g_band[src].h : h,
                     (r & 255) - 128, (r >> 8) - 128);
    if (nl != NO_LEVEL) ((int (*)(int))F_LEVEL)(nl);
}

int plist_holds(const void *tv) HIDDEN;             /* plist.c */

/* libanolis's: the last key and its time. phoenix asks for it in its 200 ms
 * status timer only */
int anolis_wnd_manager_get_key_event(int *key, void *tv)
{
    static int (*real)(int *, void *);
    if (!real) real = (int (*)(int *, void *))phook_real_fn("libanolis", "anolis_wnd_manager_get_key_event");
    if (g_on) tick();
    int r = real ? real(key, tv) : 0;
    if (real && key && tv && *key > 0 && plist_holds(tv)) *key = 0;    /* "no key": the open list stays */
    return r;
}

/* Sensitivity and Auto Level; CHECK is right already */
static void level_start(void)
{
    for (size_t i = 0; i < sizeof LCHECK / sizeof LCHECK[0]; i++)
        if (*(const volatile uint32_t *)(uintptr_t)LCHECK[i].at != LCHECK[i].word) {
            phook_report_at("trig_level", "stock", "code word at ", LCHECK[i].at, " differs: phoenix's own bands");
            return;
        }
    uintptr_t pg = F_BANDW & ~0xfffu;                /* two pages, one after the other */
    if (syscall(SYS_mprotect, pg, 0x2000, PROT_READ | PROT_WRITE | PROT_EXEC)) {
        phook_report("trig_level", "stock", "no write access to the code page");
        return;
    }
    volatile uint32_t *f = (volatile uint32_t *)F_BAND;
    f[1] = (uint32_t)(uintptr_t)band_write;
    f[0] = 0xe51ff004;                              /* ldr pc, [pc, #-4] */
    f = (volatile uint32_t *)F_BANDW;
    f[1] = (uint32_t)(uintptr_t)band_regs;
    f[0] = 0xe51ff004;
    syscall(SYS_mprotect, pg, 0x2000, PROT_READ | PROT_EXEC);
    syscall(0x0f0002, F_BAND, F_BAND + 8, 0);       /* __ARM_NR_cacheflush */
    syscall(0x0f0002, F_BANDW, F_BANDW2, 0);
    g_on = 1;
    phook_report("trig_level", "on", "0xbe6fc jumps to dsomod's band, 0xbdcb8 limits the level; Auto Level in the 200 ms timer");
}

/* ---- the holdoff. phoenix writes its count to the FPGA (W 0x0a: 125 MHz counts, less one)
 * from picoseconds times the clock in 64-bit integers; past 147.6 ms that wraps round, and 1 s
 * became 115 ms, 5 s 130 ms (read back on a DSO2D15: docs/TRIGGER_ENGINE.md#holdoff). Its
 * function jumps to one that divides first (thold.h); HOLDOFF_FIX=0 in dsomod.conf leaves it */
#define F_HOLDOFF   0xbdbfcu    /* int (int64_t ps): W 0x0a; replaced */
#define F_CLOCK     0xc32acu    /* unsigned (int): the holdoff's clock, Hz */
#define F_WRITE32   0xbf6f8u    /* int (int reg, uint32_t value): fpga_write_reg32 */
#define G_HOLDOFF   0x98ce30u   /* int64_t: the holdoff set, ps */
static const uint32_t HCODE[21] = {     /* 0xbdbfc as phoenix 20250418 has it */
    0xe92d4070, 0xe1a05000, 0xe3a00000, 0xe1a04001, 0xeb0015a6, 0xe0832590, 0xe0213490, 0xe1a00002,
    0xeb001b1a, 0xe3a024a2, 0xe59f3024, 0xeb001bcf, 0xe3a02000, 0xe59f301c, 0xeb001a45, 0xeb001cbc,
    0xe1a01000, 0xe3a0000a, 0xeb0006ab, 0xe3a00000, 0xe8bd8070 };

static int holdoff_write(int64_t ps)
{
    uint32_t clock = ((uint32_t (*)(int))F_CLOCK)(0);
    ((int (*)(int, uint32_t))F_WRITE32)(10, st_hold_count(ps, clock));
    return 0;
}

static void holdoff_start(void)
{
    if (phook_conf_is("HOLDOFF_FIX=0")) {
        phook_report("holdoff", "stock", "HOLDOFF_FIX=0: phoenix's count, wrong past 147.6 ms");
        return;
    }
    for (int i = 0; i < 21; i++)
        if (((const volatile uint32_t *)(uintptr_t)F_HOLDOFF)[i] != HCODE[i]) {
            phook_report_at("holdoff", "stock", "code word at ", F_HOLDOFF + 4u * (unsigned)i, " differs: phoenix's own count");
            return;
        }
    if (((uint32_t (*)(int))F_CLOCK)(0) != 125000000u) {
        phook_report("holdoff", "stock", "the holdoff's clock is not 125 MHz: phoenix's own count");
        return;
    }
    uintptr_t pg = F_HOLDOFF & ~0xfffu;
    if (syscall(SYS_mprotect, pg, 0x1000, PROT_READ | PROT_WRITE | PROT_EXEC)) {
        phook_report("holdoff", "stock", "no write access to the code page");
        return;
    }
    volatile uint32_t *f = (volatile uint32_t *)F_HOLDOFF;
    f[1] = (uint32_t)(uintptr_t)holdoff_write;
    f[0] = 0xe51ff004;                              /* ldr pc, [pc, #-4] */
    syscall(SYS_mprotect, pg, 0x1000, PROT_READ | PROT_EXEC);
    syscall(0x0f0002, F_HOLDOFF, F_HOLDOFF + 8, 0); /* __ARM_NR_cacheflush */
    int64_t ps;
    memcpy(&ps, (const void *)(uintptr_t)G_HOLDOFF, 8);
    holdoff_write(ps);                              /* the one set now, put right */
    phook_report("holdoff", "on", "0xbdbfc jumps to dsomod's count: right up to 34 s");
}

/* called by phook.c from the GUI thread once phoenix draws */
HIDDEN void ptrig_start(void)
{
    static int started;
    if (started) return;
    started = 1;
    holdoff_start();
    for (size_t i = 0; i < sizeof CHECK / sizeof CHECK[0]; i++)
        if (*(const volatile uint32_t *)(uintptr_t)CHECK[i].at != CHECK[i].word) {
            phook_report_at("trig_vdiv", "stock", "code word at ", CHECK[i].at, " differs: phoenix's own V/div steps");
            return;
        }
    g_code_ok = 1;
    /* what the level's text in the status bar is made of (pui.c): markers, zero lines, channels, source */
    pui_watch(1, (const void *)(uintptr_t)MARKER, 8);
    pui_watch(1, (const void *)(uintptr_t)ZEROS, 8);
    pui_watch(1, (const void *)(uintptr_t)CH_BASE, 64);
    pui_watch(1, (const void *)(uintptr_t)(TRIG_BASE + TRIG_SRC), 2);
    static const char *const EV[3] = { "ch_vb_before", "ch_vb", "ch_off_vb" };
    struct lnode *last[3];
    for (int k = 0; k < 3; k++) {
        struct enode *e = *(struct enode *volatile *)(uintptr_t)VERTI_LIST;
        while (e && !(e->name && !strcmp(e->name, EV[k]))) e = e->next;
        struct lnode *l = e ? e->first : NULL;
        if (!l) {                       /* phoenix's own listeners are there from its start */
            phook_report("trig_vdiv", "stock", "phoenix's V/div events not found");
            return;
        }
        while (l->next) l = l->next;
        last[k] = l;
    }
    for (int k = 0; k < 3; k++) {
        g_node[k].fn = (void *)on_verti;
        g_node[k].ctx = NULL;
        g_node[k].next = NULL;
        __sync_synchronize();
        last[k]->next = &g_node[k];     /* one store: phoenix sees it or not */
    }
    const char *m[] = { "stock: nothing", "band follows the V/div step", "band, and the level asked for comes back" };
    char d[96] = "V/div listener; now ";
    strncat(d, m[conf_mode()], sizeof d - strlen(d) - 1);
    phook_report("trig_vdiv", "on", d);
    level_start();
}
