/* pscpi.c - SCPI for "dsomod web", in nograb.so (phoenix 20250418 only).
 *
 * phoenix runs SCPI only for USB: when a PC is plugged into the device port
 * it switches the (only) USB controller to peripheral mode, opens
 * /dev/usb_tmc and starts a thread (0x8dbe4) that reads commands and feeds
 * them to its parser:
 *     lock(anolis_default_event_source())
 *     G->out = 0x80d68        G = *(0x9a6450 + 0x64); 0x80d68 writes the
 *                             answer to /dev/usb_tmc
 *     0xaaf7c(0x9a6488, buf, len)
 *     unlock
 * The parser is j123b567's scpi-parser: 0xaaf7c is SCPI_Input(), G is the
 * context's interface (ctx + 0x2c), G[1] its write callback. phoenix sets it
 * up (SCPI_Init in 0x94684) only when a PC is plugged in the first time
 * (flag 0x9ae430 + 0xbb0); before that G is NULL. This file then does the
 * same: flag = 1, call 0x94684 (only touches the USB fields, all 0 then).
 * With a WiFi dongle the controller is a host, so the USB path never runs.
 * This file does the same from its own thread for clients of the abstract
 * unix socket "@dsomod-scpi", with an output callback that sends the answer
 * to that client. The front panel lock ("remote") the USB thread sets is
 * left out: the panel keeps working. Only root clients are served
 * (SO_PEERCRED): dsomod's own commands are root, a plugin's program is not.
 *
 * Protocol: the client sends one command line ending in '\n'; the answer
 * comes back as chunks <u32 length, little endian><bytes>, ended by a chunk
 * of length 0. A client that gets no end chunk (connection closed) means
 * phoenix is not ready. A definite-length block in a command ("#<d><len>"
 * then len bytes, IEEE 488.2) is taken whole, newlines included; a command
 * is at most CMD_MAX bytes.
 *
 * DDS:ARB:DAC16:BIN (0x8c668) appends its block to a buffer of 8192 bytes
 * (offset at 0x9aa440 + 0x920, buffer at 0x9aad64) and, once the offset
 * reaches 8192, turns it into the current arb slot's 4096 samples. It does
 * not check the length: a block that goes past 8192 overwrites what follows
 * the buffer. Here a line that holds "DAC16:BIN" is refused (it does not
 * run, the answer is empty) when the block after it is longer than 8192,
 * when it is there twice, when no well-formed block follows it, or when
 * ACHECK did not match. Otherwise the offset is set back to 0 when the
 * block would not fit (a transfer left unfinished earlier). dsomod arb
 * sends all 8192 bytes in one block, so it always starts at 0. phoenix's
 * own USB path (/dev/usb_tmc) has no such check.
 *
 * "#CAPS" (not SCPI) answers what this file can do, one word each:
 * "blocks" (definite-length blocks are taken whole), "arb" (the
 * DAC16:BIN guard is on: phoenix's handler is the expected one) and "record"
 * (see "Records" below). An older
 * nograb.so passes "#CAPS" to phoenix, which answers nothing: dsomod arb
 * sends no block then.
 *
 * "#MEAS" (not SCPI) returns all automatic measurements at once, for the web
 * page's Measure panel. phoenix's own :MEASure:CHANnel<n>:ITEM? takes about
 * a second for each value, holding the event lock (the scope's screen and
 * keys stop meanwhile): it sets a flag (0xea838 + 0x169) that makes the
 * acquisition thread hand copies of its frames to a one-slot queue, sleeps
 * 600 ms, then polls the queue (0x9313c, non-blocking) every 50 ms until it
 * has a frame made after the request. A frame holds 32 doubles for each
 * channel at [frame + 0x204 + 4 * ch] (ch 0-3 = CH1-4, 4 = Math), in the
 * order of the ITEM? names; 0x544d0(item, value) converts to the unit the
 * query answers in; 0x5af1c frees the frame. "#MEAS" does the same without
 * the event lock (the queue has its own mutex and the acquisition thread does
 * not take the event lock - phoenix's own query waits for it while holding
 * it), and leaves the flag set while it is asked again within a few seconds,
 * so a frame is ready at once.
 * phoenix computes only the items whose bit is set in a 64-bit mask per
 * channel (0x98ce90 + 0x1d0 + 8 * ch); 0x541b8 sets one when an item is put
 * on the screen or asked for over SCPI, and the bits stay when the screen's
 * four slots move on. "#MEAS m1 m2 m3 m4 m5" (hex, optional) sets the bits
 * of the items the page shows in the same way (under the event lock, as
 * phoenix does); nothing else changes, the screen's measurements stay.
 * Answer: 1 byte status (0 = measurements off, 1 = values follow, 2 = no
 * frame yet / items just switched on), then 5 x (1 byte present, u32 mask,
 * 32 doubles), little endian. The mask has the items phoenix worked out for
 * that frame: each channel's 32 values are followed by a u32 of those bits
 * (meas_compute_channel 0x51830 clears it, it and 0x53100 set a bit for each
 * value; the screen's box, 0x54748, shows a value only with its bit). The
 * others are NaN. With values, the measurements on the screen
 * follow (the items ticked in Measure > Type, in their order; Statistics
 * shows the first): 1 byte count, then count x (1 byte channel, 1 byte
 * item). phoenix keeps them at 0x98ce90 + 0x40 (int count) and + 0x44
 * ({int ch, int item} each); 0x54228 adds or removes one there.
 *
 * Records: PRIVate:WAVeform:DATA:ALL? (0x93630) hands a record over in
 * packets, one for each call, and keeps its place in globals. With the
 * first packet it stops the acquisition; only the last one sets it going
 * again. A reader that goes away in between leaves the scope in STOP, with
 * the next reader in the middle of the old record. phoenix has the cleanup
 * (0x80bec, called by a timer after 5 s of silence), but for its USB
 * reader alone. The same is done here for the clients of this socket:
 *  - "#REC" (not SCPI) drops a record that is half read, at once; dsomod
 *    sends it before it starts a record and when it gives one up;
 *  - a record nobody asked about for REC_IDLE_MS is dropped (a network
 *    client that is gone, a command that was killed);
 *  - when the acquisition thread runs again while a record is half read (the
 *    Run key, a V/div knob, :RUNning ON) the next packet is not read along
 *    with it - that crashes phoenix - but a new record starts, at position
 *    0. (phoenix locks the front panel during USB reads for this reason.)
 *  - a setting that changes while a record is half read drops it first.
 *    phoenix thinks it is in STOP then: it would re-cut the old record for
 *    the new time base and never give the FPGA the new rate (the next
 *    captures keep the old one, 5 us/div with 25 kSa/s), or crash while it
 *    measures that cut. All its handlers of keys, menus and SCPI settings
 *    call 0x31d90 (pause) before they change anything, so that jumps to
 *    rec_pause(); :ACQuire commands do not, so run() looks for them. The
 *    acquisition thread takes the change out of a queue when it runs again,
 *    for a knob only at the key's release, and forgets it in "STOP": so a
 *    record does not start before that queue is empty (rec_settled), and
 *    when something was put into it during the read, phoenix is told at the
 *    end to apply all settings again (rec_apply).
 * The read itself (0x5a95c, also Save > waveform's and the CSV file's) first
 * waits for the FPGA's data ready bit, without a pause and without an end,
 * mostly with the event lock held. Stopped while it waits for a trigger, the
 * FPGA has no record (its memory is being written again) and never sets the
 * bit: the screen and the keys stay dead until phoenix is started again. So
 * 0x5a95c gets a jump to rec_read(), which waits REC_WAIT_MS for the trigger
 * and then says "0 samples", as phoenix's own function does for a place
 * after the record's end.
 *
 * Everything phoenix-specific is checked before use (PLT stubs it calls
 * through, the USB thread's call sequence and its addresses); with any other
 * phoenix nothing starts. Functions are called through phoenix's own PLT
 * (fixed addresses, non-PIE), so no symbol lookup in libpthread is needed.
 */
#define _GNU_SOURCE
#include <sched.h>
#include <stdint.h>
#include <stddef.h>
#include <time.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include <unistd.h>
#include "pcover.h"

/* ---- phoenix 20250418 */
#define P_EVSRC   0x191d4u   /* anolis_default_event_source@plt */
#define P_DETACH  0x192a0u   /* pthread_detach@plt */
#define P_UNLOCK  0x19c3cu   /* anolis_event_src_unlock@plt */
#define P_LOCK    0x1a428u   /* anolis_event_src_lock@plt */
#define P_THREAD  0x1a998u   /* pthread_create@plt */
#define SCPI_G    0x9a6450u  /* +0x64: output struct; its +4: answer callback */
#define SCPI_CTX  0x9a6488u  /* parser state */
#define SCPI_EXEC 0xaaf7cu   /* SCPI_Input(ctx, buf, len) */
#define SCPI_INIT 0x94684u   /* SCPI_Init(...) + interface->write = USB writer */
#define SCPI_INITED (0x9ae430u + 0xbb0)   /* uint8: 0x94684 has run */

static const struct { uint32_t at, word; } CHECK[] = {
    { 0x191d4, 0xe28fc600 }, { 0x191d8, 0xe28ccac6 }, { 0x191dc, 0xe5bcffb4 },
    { 0x192a0, 0xe28fc600 }, { 0x192a4, 0xe28ccac6 }, { 0x192a8, 0xe5bcff2c },
    { 0x19c3c, 0xe28fc600 }, { 0x19c40, 0xe28ccac6 }, { 0x19c44, 0xe5bcf8c4 },
    { 0x1a428, 0xe28fc600 }, { 0x1a42c, 0xe28ccac6 }, { 0x1a430, 0xe5bcf37c },
    { 0x1a998, 0xe28fc600 }, { 0x1a99c, 0xe28ccac5 }, { 0x1a9a0, 0xe5bcffdc },
    /* the USB thread: bl default_event_source ... lock; G->out = ...;
     * exec(ctx, buf, n); unlock - and the literals it loads G and ctx from */
    { 0x8dbf0, 0xebfe2d77 },
    { 0x8dc9c, 0xe1a00008 }, { 0x8dca0, 0xebfe31e0 }, { 0x8dca4, 0xe5953064 },
    { 0x8dca8, 0xe1a02004 }, { 0x8dcac, 0xe583a004 }, { 0x8dcb0, 0xe59f10e8 },
    { 0x8dcb4, 0xe59f00f4 }, { 0x8dcb8, 0xeb0074af }, { 0x8dcbc, 0xe1a00008 },
    { 0x8dcc0, 0xebfe2fdd },
    { 0x8dd94, SCPI_G }, { 0x8ddb0, SCPI_CTX },
    /* first USB connection: flag = 1; bl 0x94684 */
    { 0x94848, 0xe3a03001 }, { 0x9484c, 0xe5c43bb0 }, { 0x94850, 0xebffff8b },
    { 0x949b4, 0x009ae430 },
    /* 0x94684: ... bl SCPI_Init; G = [0x9a6450 + 0x64]; G->write = 0x80d68 */
    { 0x94684, 0xe59f3088 }, { 0x946fc, 0xeb005ab0 }, { 0x94700, 0xe5943064 },
    { 0x94704, 0xe59f2028 }, { 0x94708, 0xe5832004 }, { 0x9471c, SCPI_G },
    { 0x94714, 0x009ae430 }, { 0x94734, 0x00080d68 },
};

/* ---- phoenix 20250418: measurements (see "#MEAS" above) */
#define M_ENABLED 0x98ce90u            /* int: :MEASure:ENABle */
#define M_FLAG    (0xea838u + 0x169)   /* uint8: acquisition fills the SCPI frame queue */
#define M_POP     0x9313cu             /* frame *(void), non-blocking */
#define M_DRAIN   0x31d28u             /* empty the queue (pop + free) */
#define M_FREE    0x5af1cu             /* frame_free(frame) */
#define M_CONV    0x544d0u             /* double (int item, double raw) */
#define M_VALUES  0x204                /* frame: double *[5] */
#define M_DONE    0x100                /* after a channel's 32 values: uint32, the items worked out for this frame */
#define M_MASKS   (0x98ce90u + 0x1d0)  /* uint64 per channel: items computed */
#define M_CH      5
#define M_ITEMS   32
#define M_SLOTS   (0x98ce90u + 0x40)   /* int count, then {int ch, int item} each */
#define M_NSLOTS  32                   /* at most this many are passed on */
#define M_IDLE_MS 4000                 /* flag off when not asked for this long */

static const struct { uint32_t at, word; } MCHECK[] = {
    /* 0x33930(on): strb r0, [0xea838 + 0x169] */
    { 0x33930, 0xe59f3004 }, { 0x33934, 0xe5c30169 }, { 0x3393c, 0x000ea838 },
    /* 0x543c4: return [0x98ce90] (ITEM? answers an error when 0) */
    { 0x543c4, 0xe59f3004 }, { 0x543c8, 0xe5930000 }, { 0x543d0, 0x0098ce90 },
    /* pop: 0x42618(queue 0xea9a8, {0, 200 ms}) - absolute time, so no wait */
    { 0x9313c, 0xe59f3020 }, { 0x93150, 0xebfe7af1 }, { 0x93158, 0xebfebd2e },
    { 0x93164, 0x0bebc200 }, { 0x31d1c, 0xe59f0000 }, { 0x31d24, 0x000ea9a8 },
    /* drain: while (!empty(q)) free(pop(q)) */
    { 0x31d28, 0xe92d4010 }, { 0x31d30, 0xeb004217 }, { 0x31d34, 0xeb00a478 }, { 0x31d50, 0x000ea9a8 },
    /* 0x541b8(item, ch): mask[ch] |= 1 << item, mask[ch] = [0x98ce90 + (ch + 58) * 8];
     * 0x54228 clears it the same way */
    { 0x541c0, 0xe59fe038 }, { 0x541d8, 0xe283303a }, { 0x541e0, 0xe1a03183 },
    { 0x541e8, 0xe18e40d3 }, { 0x541f8, 0xe18e00f3 }, { 0x54200, 0x0098ce90 },
    { 0x542a8, 0xe18620f1 }, { 0x542b8, 0x0098ce90 },
    /* 0x54228(item, ch): for (i < [base + 0x40]) if ([+0x48 + 8i] == item &&
     * [+0x44 + 8i] == ch) remove ... else add */
    { 0x54230, 0xe596e040 }, { 0x54254, 0xe593c048 }, { 0x54264, 0xe593c044 },
    /* frame free */
    { 0x5af1c, 0xe3500000 }, { 0x5af2c, 0xe59001ac }, { 0x5af34, 0xe5d53203 }, { 0x5af40, 0xe2854c02 },
    /* unit conversion: by the type byte of each item */
    { 0x544d0, 0xe350001f }, { 0x544e4, 0xe1d0c1d4 }, { 0x54538, 0x000ca27c },
    /* the ITEM? handler: 0x33930(1); usleep; ... value = [[frame + 0x204 + 4*ch] + 8*item]
     * (item 0 and 31 shown); 0x33930(0); free(frame); conv(item, value) */
    { 0x931bc, 0xebfe81db }, { 0x931c4, 0xebfe1d75 }, { 0x93300, 0xe0848108 },
    { 0x93304, 0xe5983204 }, { 0x93308, 0xe1c38fd8 }, { 0x93324, 0xebfe8181 },
    { 0x9332c, 0xebff1efa }, { 0x9334c, 0xebff045f }, { 0x93388, 0xe0848108 },
    { 0x9338c, 0xe5983204 }, { 0x93390, 0xe1c380d0 },
};

/* ITEM? with a name that phoenix does not know (RISE for RTIMe) answered with the frequency: its search ends
 * with item 0, as if FREQuency had been asked for. The branch at the end of the names goes to the answer for
 * "measurements off" now, which is 0 */
#define I_END   0x932c0u               /* beq 0x931b4: no name fits */
#define I_WAS   0x0affffbbu
#define I_NOW   0x0a000007u            /* beq 0x932e4: answer 0 */
static const struct { uint32_t at, word; } ICHECK[] = {
    { 0x932b4, 0xe5b40004 }, { 0x932bc, 0xe3500000 }, { I_END, I_WAS }, { 0x932e0, 0xeaffffb4 },
    { 0x932e4, 0xe1a00007 }, { 0x932e8, 0xe3a02000 }, { 0x932ec, 0xe3a03000 }, { 0x932f0, 0xeb00618b },
    { 0x932f4, 0xe3a00001 }, { 0x932f8, 0xe28dd0d4 },
};
int pla_patch(uint32_t at, uint32_t word) HIDDEN;                      /* pla.c */

/* ---- phoenix 20250418: DDS:ARB:DAC16:BIN (see above) */
#define A_OFFSET  (0x9aa440u + 0x920)  /* int: bytes received so far */
#define A_BUF     8192
static const struct { uint32_t at, word; } ACHECK[] = {
    /* the table entry: "DDS:ARB:DAC16:BIN" -> 0x8c668 */
    { 0xce37c, 0x000ce3d4 }, { 0xce380, 0x0008c668 },
    /* r6 = 0x9aa440; r4 = 0x9aad64; r5 = [r6 + 0x920]; memcpy(r4 + r5, block, n);
     * [r6 + 0x920] = r5 + n; if ([r6 + 0x920] >= 8192) convert, [+0x920] = 0 */
    { 0x8c668, 0xe92d40f0 }, { 0x8c66c, 0xe59f6098 }, { 0x8c684, 0xe59f4084 },
    { 0x8c68c, 0xe5965920 }, { 0x8c69c, 0xebfe3803 }, { 0x8c6ac, 0xe5865920 },
    { 0x8c6b4, 0xe596e920 }, { 0x8c6b8, 0xe35e0a02 }, { 0x8c6f8, 0xe5823920 },
    { 0x8c70c, 0x009aa440 }, { 0x8c710, 0x009aad64 }, { 0x8c718, 0x009acd62 },
};

/* ---- phoenix 20250418: PRIVate:WAVeform:DATA:ALL? (see "Records" above) */
#define R_NEW     0xe1610u             /* int: 1 = the next call starts a record */
#define R_LOAD    (R_NEW + 4)          /* uint8: 1 = the next call reads from the memory */
#define R_WASRUN  (SCPI_G + 0x20)      /* int: 1 = the acquisition ran when the record started */
#define R_PART    (SCPI_G + 0x24)      /* uint16 x 2, then int x 2: the place in the record */
#define R_DATA    (SCPI_G + 0x30)      /* ptr: the samples read last */
#define R_FRAME   (SCPI_G + 0x34)      /* ptr: the frame of a roll mode record */
#define R_MODE    (0x9ae430u + 0x968)  /* int: the horizontal mode it started in, 2 = roll */
#define R_RUNNING (0x98d150u + 0x14)   /* uint8: the Run state; the handler sets it 0 meanwhile */
#define R_STARTED (0x98d150u + 0x15)   /* uint8: the same, but left alone by the handler */
#define R_FREE    0x427d4u             /* free the samples */
#define R_TAP     0x33930u             /* (on): the frame queue, as M_FLAG */
#define R_BADGE   0x2baf0u             /* (run): the state, its badge and the key lights */
#define R_RESUME  0x2f5d8u             /* the acquisition goes on, as the Run key does it */
#define R_TASK    (0x98d150u + 0x2dc)  /* ptr: the acquisition thread */
#define R_AWAKE   0x19fccu             /* util_thread_is_running@plt: & ~2 = it is not paused */
#define R_THREAD  0x5abdcu             /* only its thread goes on (the scope was in STOP) */
#define REC_IDLE_MS 5000               /* as phoenix for USB */
#define R_READ    0x5a95cu             /* int (buffer, int from, int samples): samples read */
#define R_REG     0xbf3f0u             /* int (int reg, uint16_t *): an FPGA register */
#define R_STATUS  0x0d                 /* bit 1 data ready, bits 7-10 = 2: waits for a trigger */
#define R_PAUSE    0x31d90u            /* void (void): the acquisition stands still, before a setting changes */
#define R_PAUSE_G  0xe8838u            /* its literal */
#define R_QUEUE    0x995bd0u           /* what the acquisition thread has to do: changed settings */
#define R_QEMPTY   0xa2040u            /* int (queue) */
#define R_QPUT     (R_QUEUE + 0x1008)  /* int: where the next entry goes */
#define R_POST     0x567b0u            /* void (int what, 0, 0, 0): into the queue; 5 = apply all settings */
#define REC_WAIT_MS 1500               /* for a trigger */
#define REC_LONG_MS 30000              /* for a capture that is under way */
static const struct { uint32_t at, word; } RCHECK[] = {
    /* the handler: if ([0xe1610] == 1) start a record; its tables */
    { 0x93630, 0xe59f3b2c }, { 0x93634, 0xe92d4ff0 }, { 0x93638, 0xe5933000 },
    { 0x93640, 0xe3530001 }, { 0x93648, 0x0a000170 }, { 0x94164, 0x000e1610 },
    { 0x94168, 0x009ae430 }, { 0x9416c, 0x009a6450 },
    /* the start: [0xe1610] = 0; [0x9ae430 + 0x968] = horiz_get_mode() */
    { 0x93c10, 0xe59f354c }, { 0x93c24, 0xe5837000 }, { 0x93c2c, 0xebfeabcd },
    { 0x93c44, 0xe5850968 }, { 0x93cd8, 0xebff0b71 }, { 0x93cfc, 0xebfe5f7b },
    { 0x93d04, 0xe5843020 },
    /* phoenix's cleanup: if ([G + 0x20] == 1) { badge(1); resume }; [0xe1610]
     * = 1; byte [0xe1614] = 1; [G + 0x24] ... [G + 0x2c] = 0; free([G + 0x30]);
     * in roll mode tap(0), frame_free([G + 0x34]) */
    { 0x80c04, 0xe5940020 }, { 0x80c10, 0xe5940030 }, { 0x80c24, 0xe5832000 },
    { 0x80c28, 0xe5c32004 }, { 0x80c2c, 0xe1c452b4 }, { 0x80c30, 0xe1c452b6 },
    { 0x80c34, 0xe5845028 }, { 0x80c38, 0xe584502c }, { 0x80c44, 0xebff06e2 },
    { 0x80c48, 0xe5865030 }, { 0x80cb0, 0xebfeab8e }, { 0x80cb4, 0xebfeba47 },
    { 0x80cc0, 0xebfecb1a }, { 0x80cc4, 0xe5940034 }, { 0x80cd4, 0xebff6890 },
    { 0x80cdc, 0xe5843034 }, { 0x80ce4, 0x009a6450 }, { 0x80ce8, 0x000e1610 },
    /* running? ; started? ; free ; badge ; resume ; thread */
    { 0x56a7c, 0xe59f3004 }, { 0x56a80, 0xe5d30014 }, { 0x56a88, 0x0098d150 },
    { 0x56aa4, 0xe59f3004 }, { 0x56aa8, 0xe5d30015 }, { 0x56ab0, 0x0098d150 },
    { 0x427d4, 0xe3500000 }, { 0x427dc, 0xe92d41f0 }, { 0x427e4, 0xe2805003 },
    { 0x2baf0, 0xe92d41f0 }, { 0x2baf8, 0xe1a05000 }, { 0x2bafc, 0xeb026178 },
    { 0x2f5d8, 0xe92d4010 }, { 0x2f5dc, 0xeb00ad7e }, { 0x2f5f0, 0xeaffacbb },
    { 0x5abdc, 0xe92d4010 }, { 0x5abe0, 0xe59f4028 },
    { 0x5abe8, 0xebfefcf7 }, { 0x5abec, 0xe3d02002 }, { 0x5ac10, 0x0098d150 },
    { 0x19fcc, 0xe28fc600 }, { 0x19fd0, 0xe28ccac6 }, { 0x19fd4, 0xe5bcf664 }, { 0x5abe4, 0xe59402dc }, { 0x5ac0c, 0xeafefaed },
    { 0x33930, 0xe59f3004 }, { 0x3393c, 0x000ea838 }, { 0x5af1c, 0xe3500000 },
    /* the read: its first instructions, its wait; register 0x0d */
    { 0x5a95c, 0xe92d4ff0 }, { 0x5a960, 0xe24ddc7d }, { 0x5a964, 0xe1a08001 },
    { 0x5a968, 0xe24dd0a4 }, { 0x5aac8, 0xeb016d4d }, { 0x5aacc, 0xe3500000 },
    { 0x5aad0, 0x0affffca }, { 0xb6010, 0xe3a0000d }, { 0xb6014, 0xeb0024f5 },
    { 0xb601c, 0xe1a000a0 }, { 0xbf3f0, 0xe92d4030 }, { 0xbf3f4, 0xe3a02004 },
    /* the pause: push {r4, lr}; r4 = 0xe8838; pause the two threads */
    { R_PAUSE, 0xe92d4010 }, { 0x31d94, 0xe59f4030 }, { 0x31d98, 0xe3a01001 },
    { 0x31da4, 0xebffa2ce }, { 0x31da8, 0xeb00abbe }, { 0x31dcc, R_PAUSE_G },
    /* the queue: "if (empty(0x995bd0)) return" in the thread; empty() */
    { 0x57384, 0xe59f0240 }, { 0x57388, 0xeb012b2c }, { 0x575cc, R_QUEUE },
    { 0xa2040, 0xe2800a01 }, { 0xa2044, 0xe5900000 }, { 0xa2048, 0xe35000ff },
    { 0xa204c, 0xd3a00000 }, { 0xa2050, 0xc3a00001 }, { 0xa2054, 0xe12fff1e },
    { 0xa1f6c, 0xe2804a01 }, { 0xa2000, 0xe594e008 }, { 0xa200c, 0xe28ee001 },
    { 0xa2010, 0xe584e008 }, { 0x567b0, 0xe52de004 }, { 0x567bc, 0xe88c000f },
    { 0x567dc, 0xe59f0008 }, { 0x567e0, 0xeb012ddf }, { 0x567ec, R_QUEUE },
    { 0x5781c, 0xe3a02005 }, { 0x57834, 0xeb0129ca },
};

typedef void *(*pop_fn)(void);
typedef void (*free_fn)(void *);
typedef void (*drain_fn)(void);
typedef void (*arg_fn)(int);
typedef double (*conv_fn)(int, double);

typedef void *(*evsrc_fn)(void);
typedef void (*init_fn)(void);
typedef int (*lock_fn)(void *);
typedef int (*exec_fn)(void *, const char *, int);
typedef int (*thread_fn)(unsigned long *, const void *, void *(*)(void *), void *);
typedef int (*detach_fn)(unsigned long);

#define SOCK_NAME "dsomod-scpi"
#define CMD_MAX   16384

/* The event lock. phoenix's GUI thread holds it nearly all the time: at the
 * end of each turn of its loop it lets go and takes it again at once, so a
 * thread that waits wakes up too late, again and again (60 to 210 ms for a
 * question in the emulator). With a real-time priority while it waits, and
 * only then, this thread runs the moment the lock is free. */
static void lock_ev(void *ev)
{
    struct sched_param rt = { .sched_priority = 1 }, no = { .sched_priority = 0 };
    int up = !syscall(SYS_sched_setscheduler, 0, SCHED_FIFO, &rt);
    ((lock_fn)P_LOCK)(ev);
    if (up) syscall(SYS_sched_setscheduler, 0, SCHED_OTHER, &no);
}

static int g_cfd = -1;                 /* client of the command being run */
static int g_meas_ok;                  /* MCHECK matched */
static int g_arb_ok;                   /* ACHECK matched */
static int g_rec_ok;                   /* RCHECK matched */
static int g_rec;                      /* a record asked for here is half read */
static long long g_rec_at;             /* its last packet, ms */
static int g_meas_on;                  /* we set M_FLAG */
static long long g_meas_at;            /* last "#MEAS", ms */

static int send_all(int fd, const void *p, int n)
{
    const char *b = p;
    while (n > 0) {
        int k = syscall(SYS_sendto, fd, b, n, MSG_NOSIGNAL, NULL, 0);
        if (k <= 0) return -1;
        b += k; n -= k;
    }
    return 0;
}

static int send_chunk(int fd, const void *p, int n)
{
    uint8_t h[4] = { (uint8_t)n, (uint8_t)(n >> 8), (uint8_t)(n >> 16), (uint8_t)(n >> 24) };
    return send_all(fd, h, 4) || (n && send_all(fd, p, n)) ? -1 : 0;
}

/* phoenix's answer callback: (self, buf, len), 0 = written */
static int scpi_out(void *self, const char *buf, int len) __attribute__((used, noinline));
static int scpi_out(void *self, const char *buf, int len)
{
    (void)self;
    if (g_cfd >= 0 && buf && len > 0 && send_chunk(g_cfd, buf, len)) g_cfd = -1;
    return 0;
}

/* A line with "DAC16:BIN" anywhere in it (any case; the bytes are searched,
 * not parsed: a quoted string or a command after ';' cannot hide it): the
 * length of the block that follows it; -1: no such text; A_BUF + 1 (refuse):
 * it is there twice, or not followed by a well-formed "#<d><len>" block. */
static int arb_block(const char *cmd, int n)
{
    static const char H[] = "DAC16:BIN";
    int h = -1;
    for (int k = 0; k + 9 <= n; k++) {
        int j = 0;
        while (j < 9 && (cmd[k + j] & ~32) == (H[j] & ~32)) j++;
        if (j < 9) continue;
        if (h >= 0) return A_BUF + 1;
        h = k;
    }
    if (h < 0) return -1;
    int i = h + 9;
    while (i < n && (cmd[i] == ' ' || cmd[i] == '\t')) i++;
    if (i + 2 > n || cmd[i] != '#' || cmd[i + 1] < '1' || cmd[i + 1] > '9') return A_BUF + 1;
    int d = cmd[i + 1] - '0', len = 0;
    for (int k = 0; k < d; k++) {
        char c = i + 2 + k < n ? cmd[i + 2 + k] : 0;
        if (c < '0' || c > '9') return A_BUF + 1;
        len = len * 10 + (c - '0');
        if (len > A_BUF) return A_BUF + 1;
    }
    return len;
}

/* "...DATA:ALL?" is in the line (any case) */
static int rec_query(const char *cmd, int n)
{
    static const char H[] = "DATA:ALL?";
    for (int k = 0; k + 9 <= n; k++) {
        int j = 0;
        while (j < 9 && (cmd[k + j] & ~32) == (H[j] & ~32)) j++;
        if (j == 9) return 1;
    }
    return 0;
}

static void nap(int ms);

static long long mono_ms(void)
{
    struct timespec ts;
    syscall(SYS_clock_gettime, CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* phoenix's read after the two instructions that the jump took */
int rec_read_rest(void *buf, int from, int n) __attribute__((visibility("hidden")));
__asm__(".text\n.arm\n.align 2\n.hidden rec_read_rest\n.global rec_read_rest\n"
        ".type rec_read_rest, %function\nrec_read_rest:\n"
        "    push {r4-r11, lr}\n    sub sp, sp, #32000\n    ldr pc, 1f\n1:  .word 0x5a964\n");

/* in place of 0x5a95c: no wait for a record that cannot come */
static int rec_read(void *buf, int from, int n)
{
    static long long none_at;                  /* a read that ended in vain, its end */
    long long t0 = mono_ms(), wait = 0;
    int again = none_at && t0 - none_at < 1000;
    for (;;) {
        uint16_t st = 0;
        ((int (*)(int, uint16_t *))R_REG)(R_STATUS, &st);
        if (st & 2) break;
        long long now = mono_ms();
        if ((st >> 7 & 15) != 2) wait = 0;     /* it fills, or takes the rest */
        else if (!wait) wait = now;
        /* (a record is read in many pieces: the next ones do not wait again) */
        if ((wait && (again || now - wait > REC_WAIT_MS)) || now - t0 > REC_LONG_MS) {
            none_at = now;
            return 0;
        }
        nap(2);
    }
    none_at = 0;
    return rec_read_rest(buf, from, n);
}

/* phoenix's pause after the two instructions that the jump took */
void rec_pause_rest(void) __attribute__((visibility("hidden")));
__asm__(".text\n.arm\n.align 2\n.hidden rec_pause_rest\n.global rec_pause_rest\n"
        ".type rec_pause_rest, %function\nrec_pause_rest:\n"
        "    push {r4, lr}\n    ldr r4, 1f\n    ldr pc, 2f\n1:  .word 0xe8838\n2:  .word 0x31d98\n");

void pstop_pausing(uint32_t from) __attribute__((visibility("hidden")));
static void rec_drop(void);
static int g_ui_tid, g_run_tid;                /* the GUI thread; the one in run(), 0 = none, or it reads a record */

/* in place of 0x31d90: something is about to change. The two threads that
 * hold the event lock here; others (the draw task) only pause. */
static void rec_pause(void)
{
    if (g_rec && !*(volatile int *)R_NEW && *(volatile int *)R_MODE != 2) {
        int tid = syscall(SYS_gettid);
        if (tid == g_run_tid || (tid == g_ui_tid && tid)) rec_drop();
    }
    pstop_pausing((uint32_t)(uintptr_t)__builtin_return_address(0));       /* pstop.c: is it Stop? Then persistence stays */
    rec_pause_rest();
    pstop_pausing(0);
}

static int jump(uint32_t at, void *to)
{
    uintptr_t pg = at & ~0xfffu;
    if (syscall(SYS_mprotect, pg, 0x1000, PROT_READ | PROT_WRITE | PROT_EXEC)) return -1;
    volatile uint32_t *f = (volatile uint32_t *)(uintptr_t)at;
    f[1] = (uint32_t)(uintptr_t)to;
    f[0] = 0xe51ff004;                         /* ldr pc, [pc, #-4] */
    syscall(SYS_mprotect, pg, 0x1000, PROT_READ | PROT_EXEC);
    syscall(0x0f0002, at, at + 8, 0);          /* __ARM_NR_cacheflush */
    return 0;
}

static int rec_jump(void)
{
    g_ui_tid = syscall(SYS_gettid);
    return jump(R_READ, (void *)rec_read) || jump(R_PAUSE, (void *)rec_pause);
}

/* ":ACQuire:..." without a question mark: a setting */
static int acq_setting(const char *cmd, int n)
{
    int k = 0;
    while (k < n && (cmd[k] == ' ' || cmd[k] == ':')) k++;
    if (n - k < 4 || (cmd[k] & ~32) != 'A' || (cmd[k + 1] & ~32) != 'C' || (cmd[k + 2] & ~32) != 'Q') return 0;
    for (; k < n; k++) if (cmd[k] == '?') return 0;
    return 1;
}

static int g_rec_put;                  /* R_QPUT when the record started, -1: the queue was not empty */

/* the record has ended: did a setting change meanwhile? */
static void rec_apply(void)
{
    if (*(volatile int *)R_QPUT == g_rec_put || !*(volatile uint8_t *)R_RUNNING) return;
    ((void (*)(int, int, int, int))R_POST)(5, 0, 0, 0);
}

/* drop the record that is half read (event lock held) and set the
 * acquisition going again as the last packet would */
static void rec_drop(void)
{
    g_rec = 0;
    if (*(volatile int *)R_NEW) return;
    int roll = *(volatile int *)R_MODE == 2;
    void *volatile *data = (void *volatile *)R_DATA, *volatile *frame = (void *volatile *)R_FRAME;
    void *d = *data, *f = *frame;
    *data = NULL;
    *frame = NULL;
    ((volatile uint16_t *)R_PART)[0] = 0;
    ((volatile uint16_t *)R_PART)[1] = 0;
    ((volatile int *)R_PART)[1] = 0;
    ((volatile int *)R_PART)[2] = 0;
    *(volatile uint8_t *)R_LOAD = 1;
    *(volatile int *)R_NEW = 1;
    if (d) ((free_fn)R_FREE)(d);
    if (roll) {                                /* (it did not stop the acquisition) */
        if (!g_meas_on) ((arg_fn)R_TAP)(0);
        if (f) ((free_fn)M_FREE)(f);
    } else if (!*(volatile uint8_t *)R_RUNNING) {          /* (else the Run key was pressed) */
        if (*(volatile int *)R_WASRUN == 1 && *(volatile uint8_t *)R_STARTED) {
            ((arg_fn)R_BADGE)(1);
            rec_apply();
            ((drain_fn)R_RESUME)();
        } else {
            ((drain_fn)R_THREAD)();
        }
    }
}

/* the same, from outside run() */
static void rec_end(void)
{
    void *ev = g_rec ? ((evsrc_fn)P_EVSRC)() : NULL;
    if (!ev) return;
    lock_ev(ev);
    rec_drop();
    ((lock_fn)P_UNLOCK)(ev);
}

/* before a record starts (event lock held): let the acquisition take what has
 * changed. 1 s at most; phoenix's other threads go on meanwhile. */
static void rec_settled(void *ev)
{
    for (int i = 0; i < 100 && *(volatile int *)R_NEW && !((int (*)(uint32_t))R_QEMPTY)(R_QUEUE); i++) {
        ((lock_fn)P_UNLOCK)(ev);
        nap(10);
        lock_ev(ev);
    }
    if (*(volatile int *)R_NEW) g_rec_put = ((int (*)(uint32_t))R_QEMPTY)(R_QUEUE) ? *(volatile int *)R_QPUT : -1;
}

/* one command (NUL-terminated, ends in '\n'); 0 = ran, -1 = phoenix not ready */
static int run(int cfd, const char *cmd, int n)
{
    int arb = arb_block(cmd, n);
    if (arb > A_BUF || (arb >= 0 && !g_arb_ok)) return 0;   /* could overflow phoenix's buffer */
    void *ev = ((evsrc_fn)P_EVSRC)();
    if (!ev) return -1;
    lock_ev(ev);
    if (g_rec_ok && rec_query(cmd, n)) rec_settled(ev);
    if (arb >= 0) {
        volatile int *off = (volatile int *)A_OFFSET;
        if (*off < 0 || *off > A_BUF || *off + arb > A_BUF) *off = 0;   /* left over */
    }
    if (!*(void *volatile *)(SCPI_G + 0x64) && !*(volatile uint8_t *)SCPI_INITED) {
        *(volatile uint8_t *)SCPI_INITED = 1;            /* what phoenix does for USB */
        ((init_fn)SCPI_INIT)();
    }
    void *volatile *out = *(void *volatile *volatile *)(SCPI_G + 0x64);
    if (!out) { ((lock_fn)P_UNLOCK)(ev); return -1; }
    void *old = out[1];
    out[1] = (void *)scpi_out;
    g_cfd = cfd;
    int fresh = 0, before = 0;
    if (g_rec_ok) {
        if (g_rec && *(volatile int *)R_MODE != 2 && rec_query(cmd, n) &&
            (((detach_fn)R_AWAKE)(*(volatile unsigned long *)R_TASK) & ~2)) rec_drop();
        if (g_rec && *(volatile int *)R_MODE != 2 && acq_setting(cmd, n)) rec_drop();
        fresh = *(volatile int *)R_NEW;
        before = *(volatile int *)R_PART;      /* counts the packets */
    }
    g_run_tid = rec_query(cmd, n) ? 0 : syscall(SYS_gettid);   /* (the read pauses too, for itself) */
    ((exec_fn)SCPI_EXEC)((void *)SCPI_CTX, cmd, n);
    g_run_tid = 0;
    if (g_rec_ok) {
        int half = !*(volatile int *)R_NEW;
        if (!half && rec_query(cmd, n) && *(void *volatile *)R_DATA) {
            /* it ended without samples: phoenix forgets the buffer and, had
             * the scope been running, the acquisition */
            *(volatile int *)R_NEW = 0;
            rec_drop();
        }
        else if (!half && rec_query(cmd, n)) rec_apply();
        if (!half) g_rec = 0;
        else if (fresh || *(volatile int *)R_PART != before) { g_rec = 1; g_rec_at = mono_ms(); }
    }
    g_cfd = -1;
    out[1] = old;
    ((lock_fn)P_UNLOCK)(ev);
    return 0;
}

static void meas_off(void)
{
    if (!g_meas_on) return;
    *(volatile uint8_t *)M_FLAG = 0;
    ((drain_fn)M_DRAIN)();
    g_meas_on = 0;
}

/* "#MEAS m1 m2 ...": the item masks wanted per channel, hex */
static void meas_want(const char *p, uint32_t *want)
{
    for (int ch = 0; ch < M_CH; ch++) {
        while (*p == ' ') p++;
        uint32_t v = 0;
        int any = 0;
        for (;; p++) {
            int d = *p >= '0' && *p <= '9' ? *p - '0' : (*p | 32) >= 'a' && (*p | 32) <= 'f' ? (*p | 32) - 'a' + 10 : -1;
            if (d < 0) break;
            v = v << 4 | (uint32_t)d; any = 1;
        }
        want[ch] = any ? v : 0;
    }
}

static int meas(int c, const char *args)
{
    static uint8_t out[1 + M_CH * (1 + 4 + 8 * M_ITEMS) + 1 + 2 * M_NSLOTS];
    uint32_t want[M_CH], mask[M_CH];
    int n = 1, changed = 0;
    out[0] = 0;
    meas_want(args, want);
    if (g_meas_ok && *(volatile int *)M_ENABLED) {
        volatile uint32_t *mk = (volatile uint32_t *)M_MASKS;      /* low words: items 0-31 */
        for (int ch = 0; ch < M_CH; ch++) if ((mk[2 * ch] & want[ch]) != want[ch]) changed = 1;
        if (changed) {
            void *ev = ((evsrc_fn)P_EVSRC)();
            if (ev) {
                lock_ev(ev);
                for (int ch = 0; ch < M_CH; ch++) mk[2 * ch] |= want[ch];
                ((lock_fn)P_UNLOCK)(ev);
            }
        }
        for (int ch = 0; ch < M_CH; ch++) mask[ch] = mk[2 * ch];
        /* under a covering screen nothing was measured until now (pcover.c): the
         * capture that is on its way may come without values */
        if (pcover_hidden() && !*(volatile uint8_t *)M_FLAG) changed = 1;
        *(volatile uint8_t *)M_FLAG = 1;
        g_meas_on = 1;
        g_meas_at = mono_ms();
        /* what is queued may be old: take a frame made after this request */
        void *f = ((pop_fn)M_POP)(), *g = NULL;
        for (int i = 0; i < 16 && !changed && !(g = ((pop_fn)M_POP)()); i++) nap(50);
        if (g) { if (f) ((free_fn)M_FREE)(f); f = g; }
        out[0] = 2;
        if (f && !changed) {                      /* (else made before the new bits: next time) */
            out[0] = 1;
            for (int ch = 0; ch < M_CH; ch++) {
                const double *v = *(const double *const *)((const char *)f + M_VALUES + 4 * ch);
                /* only what phoenix worked out for this frame (the bits after the 32 values,
                 * which the screen's boxes check too); the rest has no value */
                uint32_t ok = v ? mask[ch] & *(const uint32_t *)((const char *)v + M_DONE) : 0;
                out[n++] = v != NULL;
                for (int k = 0; k < 4; k++) out[n++] = (uint8_t)(ok >> (8 * k));
                for (int i = 0; i < M_ITEMS; i++) {
                    union { double d; uint8_t b[8]; } u;
                    u.d = ok >> i & 1 ? ((conv_fn)M_CONV)(i, v[i]) : __builtin_nan("");
                    for (int k = 0; k < 8; k++) out[n++] = u.b[k];
                }
            }
            const volatile int *sl = (const volatile int *)M_SLOTS;
            int cnt = sl[0], at = n++, m = 0;
            for (int i = 0; i < cnt && i < M_NSLOTS; i++) {
                int ch = sl[1 + 2 * i], item = sl[2 + 2 * i];
                if (ch < 0 || ch >= M_CH || item < 0 || item >= M_ITEMS) continue;
                out[n++] = (uint8_t)ch; out[n++] = (uint8_t)item; m++;
            }
            out[at] = (uint8_t)m;
        }
        if (f) ((free_fn)M_FREE)(f);
    }
    return send_chunk(c, out, n);
}

/* where the command at buf[0..have) ends: the index of its '\n', have if it
 * is not complete yet, -1 if it is longer than CMD_MAX. A definite-length
 * block "#<d><len>" is skipped whole. */
static int line_end(const char *buf, int have)
{
    int e = 0;
    while (e < have && buf[e] != '\n') {
        if (buf[e] == '#' && e + 1 < have && buf[e + 1] >= '1' && buf[e + 1] <= '9') {
            int d = buf[e + 1] - '0', len = 0, k;
            if (e + 2 + d > have) return e + 2 + d > CMD_MAX ? -1 : have;
            for (k = 0; k < d && buf[e + 2 + k] >= '0' && buf[e + 2 + k] <= '9'; k++) {
                len = len * 10 + (buf[e + 2 + k] - '0');
                if (len > CMD_MAX) return -1;
            }
            if (k == d) {                                /* a block: skip its bytes */
                e += 2 + d + len;
                if (e > CMD_MAX) return -1;
                if (e >= have) return have;
                continue;
            }
        }
        e++;
    }
    return e < CMD_MAX ? e : -1;
}

static void serve(int c)
{
    static char buf[CMD_MAX + 1], cmd[CMD_MAX + 2];
    struct timeval tv = { 120, 0 };
    syscall(SYS_setsockopt, c, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    int have = 0;
    for (;;) {
        int k = syscall(SYS_recvfrom, c, buf + have, CMD_MAX - have, 0, NULL, NULL);
        if (k <= 0) return;
        have += k;
        for (;;) {
            int e = line_end(buf, have);
            if (e < 0) return;                           /* too long: drop the client */
            if (e == have && have < CMD_MAX) break;          /* line not complete yet */
            int len = e < have ? e + 1 : have;
            if (len < 1 || len > CMD_MAX) return;
            for (int i = 0; i < len; i++) cmd[i] = buf[i];
            if (cmd[len - 1] != '\n') cmd[len++] = '\n';
            cmd[len] = 0;
            int used = e < have ? e + 1 : have;
            for (int i = used; i < have; i++) buf[i - used] = buf[i];
            have -= used;
            if (cmd[0] == '#' && cmd[1] == 'M' && cmd[2] == 'E' && cmd[3] == 'A' && cmd[4] == 'S' &&
                (cmd[5] == '\n' || cmd[5] == ' ')) {
                if (meas(c, cmd + 5)) return;
            } else if (cmd[0] == '#' && cmd[1] == 'C' && cmd[2] == 'A' && cmd[3] == 'P' && cmd[4] == 'S' &&
                       cmd[5] == '\n') {
                if (send_chunk(c, "blocks", 6) || (g_arb_ok && send_chunk(c, " arb", 4)) ||
                    (g_rec_ok && send_chunk(c, " record", 7)) || send_chunk(c, "\n", 1)) return;
            } else if (cmd[0] == '#' && cmd[1] == 'R' && cmd[2] == 'E' && cmd[3] == 'C' && cmd[4] == '\n') {
                rec_end();
            } else if (run(c, cmd, len)) return;             /* not ready: no end chunk */
            if (send_chunk(c, NULL, 0)) return;
            if (!have) break;
        }
    }
}

static void nap(int ms)
{
    struct timespec ts = { ms / 1000, (ms % 1000) * 1000000L };
    syscall(SYS_nanosleep, &ts, NULL);
}

static void *scpi_main(void *arg)
{
    (void)arg;
    for (;;) {
        int ls = syscall(SYS_socket, AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        struct sockaddr_un a;
        char *p = (char *)&a;
        for (size_t i = 0; i < sizeof a; i++) p[i] = 0;
        a.sun_family = AF_UNIX;
        int n = 0;
        for (const char *s = SOCK_NAME; *s; s++) a.sun_path[1 + n++] = *s;   /* abstract */
        socklen_t al = (socklen_t)(offsetof(struct sockaddr_un, sun_path) + 1 + n);
        if (ls < 0 || syscall(SYS_bind, ls, &a, al) || syscall(SYS_listen, ls, 16)) {
            if (ls >= 0) syscall(SYS_close, ls);
            nap(2000);                 /* an old phoenix still holds the name */
            continue;
        }
        struct timeval tv = { 1, 0 };      /* accept() returns each second: measurements idle? */
        syscall(SYS_setsockopt, ls, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        for (;;) {
            if (g_meas_on && mono_ms() - g_meas_at > M_IDLE_MS) meas_off();
            if (g_rec && mono_ms() - g_rec_at > REC_IDLE_MS) rec_end();
            int c = syscall(SYS_accept, ls, NULL, NULL);
            if (c < 0) { nap(20); continue; }          /* timeout, or an error: no busy loop */
            /* root only: the socket is reached without the network, so it
             * must not let a plugin (its own uid) past the SCPI password */
            struct ucred cr;
            socklen_t cl = sizeof cr;
            if (syscall(SYS_getsockopt, c, SOL_SOCKET, SO_PEERCRED, &cr, &cl) || cr.uid != 0) {
                syscall(SYS_close, c);
                continue;
            }
            serve(c);
            syscall(SYS_close, c);
        }
    }
    return NULL;
}

/* called by phook.c from the GUI thread once phoenix draws (libpthread and
 * phoenix are initialised by then) */
void phook_report(const char *name, const char *state, const char *detail) __attribute__((visibility("hidden")));
void phook_report_at(const char *name, const char *state, const char *pre, uint32_t at, const char *post) __attribute__((visibility("hidden")));

/* The generator's box in the status bar does not follow the generator: when its
 * frequency, amplitude, offset or output changes, phoenix's listener 0x776c8 asks
 * the draw task for a repaint of box 10, but the function that picks the box
 * (0x2709c) knows 0 and 1 (the channels), 4 (the trigger) and 5 (the generator);
 * 10 is the number the box's own paint function uses. So a change made from SCPI,
 * the web page or "CH1 to Arb" kept the old text until something else painted the
 * box. Sending 5 is no cure: the draw task then paints the box while the screen's
 * own thread may paint it too, and they share the text size (seen: a value in the large
 * face). pui.c looks at the settings instead and has the box painted as the rest. */
#define F_GENEV     0x776c8u    /* dds_helper_on_model_event, 476 bytes */
#define GENSET      0x997b98u   /* the generator's settings, 184 bytes */
void pui_watch(int box, const void *p, int n) __attribute__((visibility("hidden")));

static void gen_box(void)
{
    uint32_t h = 2166136261u;
    for (uint32_t i = 0; i < 476; i++) h = (h ^ ((const uint8_t *)F_GENEV)[i]) * 16777619u;
    if (h != 0x6d699740u) {
        phook_report("gen_box", "stock", "phoenix's generator listener differs: the box may show old values");
        return;
    }
    pui_watch(0, (const void *)GENSET, 184);
    phook_report("gen_box", "on", "the generator's box follows every change");
}

__attribute__((visibility("hidden"))) void pscpi_start(void)
{
    static int started;
    if (started) return;
    started = 1;
    gen_box();
    for (size_t i = 0; i < sizeof CHECK / sizeof CHECK[0]; i++)
        if (*(const volatile uint32_t *)CHECK[i].at != CHECK[i].word) {             /* other phoenix */
            phook_report_at("scpi", "stock", "code word at ", CHECK[i].at, " differs: no SCPI socket");
            phook_report("meas", "stock", "no SCPI socket");
            phook_report("arb", "stock", "no SCPI socket");
            phook_report("record", "stock", "no SCPI socket");
            return;
        }
    phook_report("scpi", "on", "abstract unix socket @" SOCK_NAME);
    g_meas_ok = 1;
    for (size_t i = 0; i < sizeof MCHECK / sizeof MCHECK[0]; i++)
        if (*(const volatile uint32_t *)MCHECK[i].at != MCHECK[i].word) {
            if (g_meas_ok) phook_report_at("meas", "stock", "code word at ", MCHECK[i].at, " differs: #MEAS answers \"off\"");
            g_meas_ok = 0;
        }
    if (g_meas_ok) phook_report("meas", "on", "#MEAS: all measurements at once");
    int names = 1;
    for (size_t i = 0; i < sizeof ICHECK / sizeof ICHECK[0]; i++) names &= *(const volatile uint32_t *)ICHECK[i].at == ICHECK[i].word;
    if (names && !pla_patch(I_END, I_NOW)) phook_report("scpi_items", "on", "ITEM? with an unknown name answers 0, not the frequency");
    else phook_report("scpi_items", "stock", "ITEM? with an unknown name answers the frequency");
    g_arb_ok = 1;
    for (size_t i = 0; i < sizeof ACHECK / sizeof ACHECK[0]; i++)
        if (*(const volatile uint32_t *)ACHECK[i].at != ACHECK[i].word) {
            if (g_arb_ok) phook_report_at("arb", "stock", "code word at ", ACHECK[i].at, " differs: DAC16:BIN blocks refused");
            g_arb_ok = 0;
        }
    if (g_arb_ok) phook_report("arb", "on", "DAC16:BIN with the length guard");
    g_rec_ok = 1;
    for (size_t i = 0; i < sizeof RCHECK / sizeof RCHECK[0]; i++)
        if (*(const volatile uint32_t *)RCHECK[i].at != RCHECK[i].word) {
            if (g_rec_ok) phook_report_at("record", "stock", "code word at ", RCHECK[i].at, " differs: a half-read record stays");
            g_rec_ok = 0;
        }
    if (g_rec_ok) phook_report("record", "on", rec_jump() ? "a half-read record is dropped; no write access to the code page: a read may wait for ever"
                                                          : "a half-read record is dropped, a read without a record ends");
    unsigned long tid;
    if (((thread_fn)P_THREAD)(&tid, NULL, scpi_main, NULL) == 0) ((detach_fn)P_DETACH)(tid);
}
