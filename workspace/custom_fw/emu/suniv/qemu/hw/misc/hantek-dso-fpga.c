/*
 * Hantek DSO2C10/DSO2D10 acquisition FPGA (Gowin GW2A-18) on SPI1.
 *
 * Configuration port, SPI1 CS1 (spi-fpga-tn652.ko, run by cfg_fpga with
 * psram_board_test.fs.bin from load_fpga_kb.sh). Gowin SSPI commands, each
 * in its own chip-select frame, 1-byte dummy "clock" frames in between:
 *   0x11 READ ID (the next frame reads the 32-bit IDCODE)
 *   0x15 ENABLE CONFIG, 0x3B WRITE SRAM (following frames: the bitstream,
 *   20480 bytes each), 0x3A DISABLE CONFIG
 * The driver then waits up to 10 ms for CONF_DONE (PE6). Without it the
 * module logs "FPGA CONFIGURE timeout", keeps gpio135 (PE7) requested and
 * phoenix's sysfs accesses to that pin fail ("gpio_output:open ... error").
 * nCONFIG (PE5) low clears the configuration.
 *
 * Run-time port, SPI1 CS0 (/dev/spidev1.0, 50 MHz, one full-duplex
 * transfer per frame; phoenix also pulses PE7 low around each frame).
 * From phoenix's code (stripped; addresses of the 20250418 build):
 *   A8 rr hh ll        write register rr = hhll            (bf6a8)
 *   A0 rr<<2 x x ...   read: rx[2..3] = register rr, little endian;
 *                      longer reads continue with rr+1...  (bf3f0, bf43c)
 *   A4 00 00           command                              (bf3bc)
 *   A9 ...             bulk write, 2048-byte chunks        (bf2d4)
 *   A1 A2 A3 A5 A7 a2 a1 a0 p q   bulk read of acquisition memory at a
 *                      24-bit address, rx length n + 16    (bf240)
 * Known registers: the self test (9da60) writes 0x5a5a to 30 and expects
 * it back from 17; register 13 bit 11 = FPGA PLL locked, bit 6 = ADC PLL
 * locked, bit 1 = a capture is ready (b6004). Phoenix polls bit 1 about
 * every 0.6 s; once it is set it loops: reads 13, 14, 15, then one A1 bulk
 * read of 4000 samples per enabled channel at base + channel (CH1
 * 0x012080, CH2 0x012081 at 500 kSa/s), about 11 times a second.
 * Timing: 0x0f:0x0e:0x0d = pre-trigger time, 0x12:0x11:0x10 = post-trigger
 * time, both in 125 MHz clocks (48 bit); 3:2 = 250 MHz / rate with the
 * FPGA version (read 10) the model reports (FPGA_VERSION), 125 MHz / rate
 * - 1 with old versions; 0 at the fastest rates. Writing 0x7f starts the next capture (5c0e4,
 * 5c5ec, 5c6c0: once per capture). Register 0x2c bit 0 = auto trigger
 * (Trigger > Mode Auto; 0 for Normal and Single), bit 2 scan (YT at
 * >= 100 ms/div), bit 1 roll (Horizontal > Mode > ROLL): in both phoenix
 * polls 13 bits 7-10 (> 2 to start) and reads the new part of a
 * 0x14000-byte ring (CH1/CH2 interleaved) up to the write pointer in 14
 * (8-byte units). Its acquisition mode (0x9b96f8 + 48) is 2 for scan:
 * after 4000 samples it starts the next capture with 0x7f (5c594) and
 * the ring starts over; 1 for roll: it reads the ring endlessly (b9a44).
 * Edge trigger: 0x13/0x14 CH1 and 0x15/0x16 CH2 levels in ADC codes,
 * 0x1f source (bits 2-4) and slope (bits 5-6), 0x2f bit 7 Force Trig;
 * 13 bit 0 = triggered (phoenix's "TD" / "AUTO" label, 56994), bits 7-10
 * = 1 pre-trigger, 2 waiting for the trigger. Front end: 0x7a relays and
 * gain (both channels), 0x27/0x3e channel zero, 0x00 bits 2-3 channels on
 * (fpga_input, fpga_single).
 * Model: with "acquire" on (default, also settable at run time) captures
 * run on the virtual clock with an edge trigger on test signals (CH1
 * sine, CH2 square, 1 kHz or "freq-millihz") at the programmed rate; at
 * slow time bases the ring write pointer runs. The signals go through a
 * calibrated front end (volts/div, position, DC/AC/GND). Every memory
 * depth (4K .. 8M points) is modelled, with the deep memory and the
 * compressed views phoenix reads (see "Memory depth" below); samples are
 * computed from their time, nothing is stored, but a finished capture keeps
 * the front end, the rate and the signals it was taken with, so in STOP a
 * new V/div does not change what was captured. "noise-mlsb" adds the same
 * Gaussian noise to a sample each time it is read (0: none, so a signal
 * that fits the sample rate gives equal captures). There is no holdoff,
 * other trigger types or bandwidth limit.
 * With "gen-to" = 1 (run.sh's default) or 2, a cable goes from the D
 * models' signal generator to CH1 or CH2: while the generator's output is
 * on, that input sees it (frequency, amplitude, offset, wave) instead of
 * its test signal; the other input keeps its own.
 * With "dut-fc-hz" set (run.sh DUT_FC=), the inputs see the D models'
 * signal generator instead: CH1 its sine, CH2 the same through a
 * first-order RC low-pass with that corner frequency (gain 1/sqrt(1 +
 * (f/fc)^2), phase -atan(f/fc)), a device under test for a Bode plot.
 * The generator is part of this FPGA: 0x54:0x53:0x52 = phase increment,
 * f = inc * 200 MHz / 2^48; 0x57 = amplitude, "dds-lsb-per-vpp" per Vpp
 * (244 with the emulator's EEPROM: 1.5 Vpp -> 366); 0x50 bit 0 = output
 * off. 0x56 and bulk writes (0xA9) load the wave table (fpga_wt_finish):
 * a table that is not a sine (Square, Ramp, an ARB slot ...) is played
 * on CH1 and, filtered by the RC, on CH2; for a sine the model keeps its
 * analytic sine. 0x58 (32 bits) is the offset: 0x400000 in the middle and
 * "dds-lsb-per-v" per volt (about 1000000 as seen in the emulator), so a
 * calibrated zero shows as a few mV here. No trigger on CH2. AM, FM and
 * bursts (W 0x51, fpga_gen_mode) work with "gen-to", not with "dut-fc-hz".
 * With "dut-diode-ohm" set as well (run.sh DUT_DIODE=), CH2 sees instead
 * the voltage across a resistor of that many ohms, in series with a silicon
 * diode (Is 1e-14 A, n 1, Vt 25.85 mV; anode on the generator) between the
 * generator and ground: a device under test for the curve tracer.
 * With "lcr" set, a string, the inputs are in the LCR meter's circuit
 * (dsomod, docs/METER.md): the generator (50 ohms), CH1, a known resistor
 * and a part; CH2 between the two. See fpga_set_lcr for the words.
 * "chan-err" = 1 gives each channel errors of its own, so a calibration has
 * something to find (fpga_chan_gain).
 * R 0x04 and R 0x06, read as 32 bits, are CH1's and CH2's frequency
 * counters: edges in the gate of W 0x24/0x25 (8 ns cycles; phoenix 0xbf9a0).
 * phoenix gates 1 s for :MEASure:CHANnel<n>:FREQ? and the on-screen counter
 * (0xbfa10), so the value is Hz there, and 10 ms in Auto Set, which
 * multiplies by 100. R 0x20 and R 0x23, 48 bits, are the signals' periods in
 * 8 ns cycles (0xb7ce4: Auto Set below 20 counts, the DVM). The model gives
 * the test signal's when it is 10 codes high or more at the channel's V/div,
 * else 0 (fpga_counter_hz); "counter-off" = 1 makes them all read 0, as a
 * scope without them would.
 * R 0x08 and R 0x09 are CH1's and CH2's extremes, codes: the maximum in
 * the high byte, the minimum in the low one (phoenix 0xb79a8: Trigger >
 * 50%, Auto Set, the generator's self test): one period of the test signal
 * at the current front end (fpga_extremes); "poke" of the register wins.
 * Everything else reads 0 unless set with "poke". debug=1 logs every
 * frame (identical frames in a row folded into one line).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include <math.h>
#include <complex.h>
#include "qapi/error.h"
#include "qapi/visitor.h"
#include "qemu/bswap.h"
#include "qemu/log.h"
#include "qemu/module.h"
#include "qemu/timer.h"
#include "hw/core/irq.h"
#include "hw/core/qdev-properties.h"
#include "hw/misc/hantek-dso-fpga.h"
#include "hw/misc/dabgen.h"
#include "hw/misc/dabtab.h"

#define GW_READ_ID          0x11
#define GW_ENABLE_CONFIG    0x15
#define GW_WRITE_SRAM       0x3b
#define GW_DISABLE_CONFIG   0x3a
#define GW_SYNC             0xffffa5c3u     /* preamble end + sync word */
#define GW_MIN_BITSTREAM    500             /* the driver refuses less */

#define DPRINTF(s, lvl, fmt, ...) do {                              \
        if ((s)->debug >= (lvl)) {                                  \
            qemu_log("dso-fpga: " fmt "\n", ## __VA_ARGS__);         \
        }                                                           \
    } while (0)

/* ------------------------------------------------------------ config port */

static void fpga_cfg_set_done(HantekDsoFpgaCfgState *s, bool done)
{
    s->configured = done;
    qemu_set_irq(s->done, done);
}

static void fpga_cfg_clear(HantekDsoFpgaCfgState *s)
{
    s->enabled = s->writing = s->id_next = false;
    fpga_cfg_set_done(s, false);
}

static uint32_t fpga_cfg_transfer(SSIPeripheral *ss, uint32_t tx)
{
    HantekDsoFpgaCfgState *s = HANTEK_DSO_FPGA_CFG(ss);
    uint32_t pos = s->frame_pos++;
    uint8_t rx = 0xff;

    if (pos == 0) {
        s->cmd = tx;
    }
    if (s->writing) {
        s->bits_len++;
        s->sync = (s->sync << 8) | (tx & 0xff);
        if (s->sync == GW_SYNC) {
            s->sync_seen = true;
        }
    } else if (s->id_next && pos < 4) {
        rx = s->id[pos];                    /* frame after READ ID */
    } else if (s->cmd == GW_READ_ID && pos >= 4 && pos < 8) {
        rx = s->id[pos - 4];                /* READ ID + read in one frame */
    }
    return rx;
}

static void fpga_cfg_frame_end(HantekDsoFpgaCfgState *s)
{
    uint32_t len = s->frame_pos;

    if (len == 0) {
        return;
    }
    if (s->writing) {
        /* bitstream frames are 20480 bytes (and the rest); the commands
         * around them are 1-byte dummies and the 2-byte DISABLE CONFIG */
        if (len <= 4 && s->cmd == GW_DISABLE_CONFIG) {
            s->writing = s->enabled = false;
            fpga_cfg_set_done(s, s->sync_seen &&
                              s->bits_len >= GW_MIN_BITSTREAM);
            DPRINTF(s, 1, "config: %u bitstream bytes, sync %s -> %s",
                    s->bits_len, s->sync_seen ? "found" : "MISSING",
                    s->configured ? "CONF_DONE" : "not configured");
        }
        return;
    }
    if (s->id_next && len >= 4) {
        s->id_next = false;
        DPRINTF(s, 1, "config: IDCODE read");
        return;
    }
    switch (s->cmd) {
    case GW_READ_ID:
        s->id_next = len <= 4;
        break;
    case GW_ENABLE_CONFIG:
        if (len >= 2) {
            fpga_cfg_set_done(s, false);
            s->enabled = true;
            DPRINTF(s, 1, "config: enable");
        }
        break;
    case GW_WRITE_SRAM:
        if (s->enabled && len >= 2) {
            s->writing = true;
            s->bits_len = 0;
            s->sync = 0;
            s->sync_seen = false;
        }
        break;
    case GW_DISABLE_CONFIG:
        if (len >= 2) {
            s->enabled = false;
        }
        break;
    default:
        break;
    }
}

static int fpga_cfg_set_cs(SSIPeripheral *ss, bool level)
{
    HantekDsoFpgaCfgState *s = HANTEK_DSO_FPGA_CFG(ss);

    if (level) {                /* deselected: frame complete */
        fpga_cfg_frame_end(s);
    }
    s->frame_pos = 0;
    return 0;
}

static void fpga_cfg_nconfig(void *opaque, int n, int level)
{
    HantekDsoFpgaCfgState *s = opaque;

    if (s->nconfig && !level) {
        DPRINTF(s, 1, "config: nCONFIG pulse, configuration cleared");
        fpga_cfg_clear(s);
    }
    s->nconfig = level;
}

static void fpga_cfg_reset(DeviceState *dev)
{
    HantekDsoFpgaCfgState *s = HANTEK_DSO_FPGA_CFG(dev);

    s->nconfig = true;
    s->frame_pos = 0;
    s->bits_len = 0;
    fpga_cfg_clear(s);
}

static void fpga_cfg_realize(SSIPeripheral *ss, Error **errp)
{
    HantekDsoFpgaCfgState *s = HANTEK_DSO_FPGA_CFG(ss);

    stl_be_p(s->id, HANTEK_FPGA_IDCODE);
    qdev_init_gpio_out_named(DEVICE(ss), &s->done, "conf-done", 1);
    qdev_init_gpio_in_named(DEVICE(ss), fpga_cfg_nconfig, "nconfig", 1);
}

static const Property fpga_cfg_props[] = {
    DEFINE_PROP_UINT32("debug", HantekDsoFpgaCfgState, debug, 0),
};

static void fpga_cfg_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    SSIPeripheralClass *k = SSI_PERIPHERAL_CLASS(klass);

    k->realize = fpga_cfg_realize;
    k->transfer = fpga_cfg_transfer;
    k->set_cs = fpga_cfg_set_cs;
    k->cs_polarity = SSI_CS_LOW;
    device_class_set_legacy_reset(dc, fpga_cfg_reset);
    device_class_set_props(dc, fpga_cfg_props);
    dc->desc = "Hantek DSO FPGA configuration port (Gowin SSPI)";
    dc->user_creatable = false;
}

/* ---------------------------------------------------------- run-time port */

static uint8_t fpga_last[HANTEK_FPGA_LOG_BYTES];
static uint32_t fpga_last_len, fpga_repeat;

static void fpga_log_frame(HantekDsoFpgaState *s)
{
    uint32_t n = MIN(s->frame_len, HANTEK_FPGA_LOG_BYTES);
    GString *hex;

    if (s->frame_len == fpga_last_len && !memcmp(s->frame_tx, fpga_last, n)) {
        fpga_repeat++;
        return;
    }
    if (fpga_repeat) {
        qemu_log("dso-fpga:   (same frame %u more times)\n", fpga_repeat);
        fpga_repeat = 0;
    }
    hex = g_string_new(NULL);
    for (uint32_t i = 0; i < n; i++) {
        g_string_append_printf(hex, " %02x", s->frame_tx[i]);
    }
    if (s->frame_tx[0] == 0xa0 && s->frame_len >= 4) {
        g_string_append_printf(hex, " -> 0x%04x", s->rd_value);
    }
    qemu_log("dso-fpga: #%" PRIu64 " pe7=%d len %u tx%s%s @%" PRId64 "\n",
             s->frames, s->cs_aux, s->frame_len, hex->str,
             s->frame_len > n ? " ..." : "",    /* and the time, in us */
             qemu_clock_get_us(QEMU_CLOCK_VIRTUAL));
    g_string_free(hex, true);
    memcpy(fpga_last, s->frame_tx, n);
    fpga_last_len = s->frame_len;
}

#define FPGA_OP_READ        0xa0
#define FPGA_OP_WRITE       0xa8
#define FPGA_R_FREQ1        4       /* 32 bit: CH1 edges in the gate */
#define FPGA_R_FREQ2        6       /* 32 bit: CH2 edges in the gate */
#define FPGA_R_PERIOD1      0x20    /* 48 bit: CH1 period, 8 ns cycles */
#define FPGA_R_PERIOD2      0x23    /* 48 bit: CH2 period */
#define FPGA_W_GATE         0x24    /* 32 bit: the counters' gate, 8 ns cycles */
#define FPGA_R_MINMAX1      8       /* CH1 extremes: max << 8 | min, codes */
#define FPGA_R_MINMAX2      9       /* CH2 extremes */
#define FPGA_R_STATUS       13
#define FPGA_R_RING_WP      14      /* scan/roll: write pointer, 8 bytes */
#define FPGA_R_SCRATCH      17
#define FPGA_W_CHANNELS     0x00    /* bit 2 CH1 on, bit 3 CH2 on */
#define FPGA_W_DIV          0x02    /* .. 0x03: 125 MHz / rate - 1 */
#define FPGA_W_PRE          0x0d    /* .. 0x0f: pre-trigger, clocks */
#define FPGA_W_POST         0x10    /* .. 0x12: post-trigger, clocks */
#define FPGA_W_SCRATCH      30
#define FPGA_W_LEVEL        0x13    /* .. 0x16: CH1, CH2 trigger levels */
#define FPGA_W_TRIG         0x1f    /* bits 2-4 source, 5-6 slope */
#define FPGA_W_ZERO1        0x27    /* bits 4-15: CH1 zero, ADC code */
#define FPGA_W_MODE         0x2c    /* 1 = auto, 3 = roll, 5 = scan */
#define FPGA_W_FORCE        0x2f    /* bit 7: force a trigger */
#define FPGA_W_ZERO2        0x3e    /* bits 4-15: CH2 zero */
#define FPGA_W_AFE          0x7a    /* front end, CH1 low byte, CH2 high */
#define FPGA_W_RESTART      0x7f    /* start the next capture */
#define FPGA_MODE_AUTO      BIT(0)  /* trigger by itself after a while */
#define FPGA_MODE_ROLL      BIT(1)
#define FPGA_MODE_SCAN      BIT(2)
#define FPGA_FORCE          BIT(7)
#define FPGA_ST_TRIGGERED   BIT(0)  /* the capture had a real trigger */
#define FPGA_ST_DATA_READY  BIT(1)  /* a capture can be read */
#define FPGA_ST_ADC_PLL     BIT(6)
#define FPGA_ST_STATE       0x0780  /* bits 7-10; scan/roll need > 2 */
#define FPGA_ST_STATE_PRE   0x0080  /* 1: filling the pre-trigger part */
#define FPGA_ST_STATE_WAIT  0x0100  /* 2: waiting for the trigger */
#define FPGA_ST_STATE_RING  0x0180
#define FPGA_ST_FPGA_PLL    BIT(11)
#define FPGA_RING_BYTES     0x14000 /* CH1/CH2 bytes interleaved */
#define FPGA_CH1_ON         BIT(2)  /* in FPGA_W_CHANNELS */
#define FPGA_CH2_ON         BIT(3)
#define FPGA_DEEP           BIT(8)  /* in FPGA_W_CHANNELS: memory > 40K */
#define FPGA_W_DECIM        0x01    /* bits 13-15 all set: no decimation */
#define FPGA_W_COMP_WIN     0x7d    /* compressed views: window - 1 */
#define FPGA_W_COMP_GO      0x7e    /* after A5: start a compressed view */
#define FPGA_ST_COMP_DONE   BIT(5)  /* the compressed view is ready */
#define FPGA_R_VERSION      10
#define FPGA_VERSION        0x3209  /* see fpga_new_divider */
#define FPGA_DEEP_BYTES     0x800000 /* deep memory: 8 MiB ring */

/*
 * Memory depth (Acquire > Memory Depth 4K, 40K, 400K, 4M, 8M points; from
 * phoenix's dso_acq_control b61f8 and its "store_depth" log line). A
 * capture holds depth + 64 (more when compressed) + 16 samples.
 *  - Up to 40K the capture is in the 0x14000-byte ring that 14 points
 *    into (A1 reads; 40K x 2 channels still fit).
 *  - Above 40K, 0x00 bit 8 is set and the capture goes to an 8 MiB deep
 *    memory, a ring that wraps at 0x800000; read 28 (0x1c, 32 bit) is
 *    where the capture ended, read 26 (0x1a) where it triggered; raw reads
 *    are A2 at a 24-bit byte address (2 bytes a sample with both
 *    channels, 1 with one). The maximum rate falls to 250 MSa/s with one
 *    channel, 125 MSa/s with two.
 *  - When the screen's time range holds more than 4000 samples, phoenix
 *    shows a compressed view of 4000 points per channel: 0x7d =
 *    2 x (samples per point) - 1. Up to 40K it reads it with A7 at the
 *    ring address of the first sample; above, it sends A5 (no data) with
 *    the deep-memory start address + channel, writes 0x7e, polls 13 bit 5
 *    (c061c) and then reads A3 at address = channel (acq_read_compressed
 *    b5c54). Whole records (Quick Fetch, :WAVeform:DATA:ALL?) are read raw.
 * The model's compressed view: one (min, max) pair per 0x7d + 1 samples,
 * in the order they occur (the real FPGA's format is not known; a pair
 * per 2 x factor samples is what the register suggests).
 */

/*
 * Capture timing, in 125 MHz clocks: pre-trigger and post-trigger times.
 * At 4K memory a capture is 4080 samples, 2048 before the trigger and
 * 2032 after it with the trigger mid-screen; the horizontal position
 * moves time from one to the other (5 us/div, 0 / 3.7 us: 0x1400 + 0x13d8,
 * 0x1231 + 0x15a6 clocks), the sum stays. Deeper memories: see above.
 */
#define FPGA_CLOCK_NS       8
#define FPGA_CAPTURE        4080
#define FPGA_PRE_SAMPLES    2048
#define FPGA_POST_SAMPLES   (FPGA_CAPTURE - FPGA_PRE_SAMPLES)

static uint64_t fpga_wreg48(HantekDsoFpgaState *s, unsigned reg)
{
    return ((uint64_t)s->wreg[reg + 2] << 32) |
           ((uint64_t)s->wreg[reg + 1] << 16) | s->wreg[reg];
}

#define FPGA_R_DEEP_END     28      /* 0x1c, 32 bit: deep capture end */

static uint32_t fpga_rreg32(HantekDsoFpgaState *s, unsigned reg)
{
    return ((uint32_t)s->rreg[reg + 1] << 16 | s->rreg[reg]) & 0xffffff;
}

static int fpga_single(HantekDsoFpgaState *s);

/* phoenix's test for a "new" FPGA (b6640): it then writes 3:2 =
 * 250 MHz / rate, otherwise 125 MHz / rate - 1 (0 above 125 MSa/s). The
 * old form cannot hold phoenix's own rates (50 MSa/s -> 1 = 62.5 MSa/s),
 * so the real FPGAs must be new ones. The model reports FPGA_VERSION:
 * 0x3209, inferred from the name of the bitstream package that comes
 * with phoenix 20250418 (not read from a scope); "poke 10=0" brings the
 * old form back. */
static bool fpga_new_divider(HantekDsoFpgaState *s)
{
    uint16_t v = s->rreg[FPGA_R_VERSION];

    return (v & 0xf000) == 0xa000 ? (v & 0xff) > 0x12 : (v & 0x7fff) > 0x12;
}

/* sample period, seconds, from the rate registers phoenix writes
 * (dso_acq_control b61f8): the 3:2 divider when it is set; at 500 MSa/s
 * and up it is 0 and the rate is the maximum (b6090: 1 GSa/s with one
 * channel and 500 MSa/s with two up to 40K, 250 / 125 MSa/s with deep
 * memory; /4 with 3-4 channels) divided by 0x01's decimation code (bits
 * 13-15: 7 none, 0 /2, 1 /4, 2 /8, 3 /16) */
static double fpga_ts(HantekDsoFpgaState *s)
{
    uint32_t div = (s->wreg[FPGA_W_DIV + 1] << 16) | s->wreg[FPGA_W_DIV];
    bool deep = s->wreg[FPGA_W_CHANNELS] & FPGA_DEEP;
    double max = fpga_single(s) >= 0 ? (deep ? 250e6 : 1e9)
                                     : (deep ? 125e6 : 500e6);
    unsigned code = s->wreg[FPGA_W_DECIM] >> 13;

    if (div) {
        return fpga_new_divider(s) ? div * 4e-9 : (div + 1) * 8e-9;
    }
    if (!s->wreg[FPGA_W_DECIM] && !s->wreg[FPGA_W_CHANNELS]) {
        return 2e-6;                    /* nothing set up yet: 500 kSa/s */
    }
    return (code == 7 ? 1 : 2 << MIN(code, 3)) / max;
}

/* pre-/post-trigger time, seconds */
static double fpga_part(HantekDsoFpgaState *s, unsigned reg, unsigned dflt)
{
    uint64_t clocks = fpga_wreg48(s, reg);

    return clocks ? clocks * FPGA_CLOCK_NS * 1e-9 : dflt * fpga_ts(s);
}

static bool fpga_ring_mode(HantekDsoFpgaState *s)
{
    return s->acquire &&
        (s->wreg[FPGA_W_MODE] & (FPGA_MODE_ROLL | FPGA_MODE_SCAN));
}

/*
 * With one channel on, the memory holds only that channel, one byte a
 * sample (phoenix reads 4000 bytes from 14 * 8 - 4032; at fast time bases
 * the rate doubles to 1 GSa/s, which the capture timing already says).
 * Returns that channel, -1 with both on (CH1/CH2 bytes interleaved).
 */
static int fpga_single(HantekDsoFpgaState *s)
{
    switch (s->wreg[FPGA_W_CHANNELS] & (FPGA_CH1_ON | FPGA_CH2_ON)) {
    case FPGA_CH1_ON:
        return 0;
    case FPGA_CH2_ON:
        return 1;
    default:
        return -1;
    }
}

static unsigned fpga_bytes_per_sample(HantekDsoFpgaState *s)
{
    return fpga_single(s) < 0 ? 2 : 1;
}

/*
 * Slow time bases: the ring restarts at 0 when phoenix writes the mode
 * register or starts a capture (0x7f: scan mode does that every 4000
 * samples); samples per channel taken since then, at the programmed rate.
 */
static int64_t fpga_ring_samples(HantekDsoFpgaState *s)
{
    int64_t dt = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) - s->roll_t0;

    if ((s->wreg[FPGA_W_MODE] & (FPGA_MODE_SCAN | FPGA_MODE_AUTO)) == FPGA_MODE_SCAN &&
        isnan(s->trig_s)) {
        return 0;                       /* Normal: it waits for the trigger */
    }
    return MAX(dt, 0) * 1e-9 / fpga_ts(s);
}

/*
 * Analog front end, from what phoenix writes per channel (CH1 bits, CH2
 * the same 8 bits higher, except the x2.5 stage):
 *   0x7a bit 1     /50 attenuator (500 mV/div and up)
 *        bit 2     1 = DC, 0 = AC coupling
 *        bits 3-5  amplifier gain, 20 mV/div x 1, 2, 2.5, 0.5, 5, 0.25, 10;
 *                  7 = input grounded (GND coupling)
 *        bit 6     0 = an extra x2.5 (2 mV/div); CH2: bit 7
 *        bit 0     set with GND and per channel otherwise (BW 20M?), unused
 *   0x27 / 0x3e bits 4-15: the channel's zero as an ADC code, 128 +
 *                  position (25 codes a division, signed)
 * Phoenix takes 2 mV .. 10 V/div from its table at 0xdaa90 (bb990) and
 * also writes an offset DAC per channel (0x73 CH1, 0x72 CH2, c0174) and a
 * fine gain (0x40 CH1, 0x41 CH2; 0x7b/0x7c the same, 0x44/0x46 an offset
 * term), both from the unit's calibration (/dso/app/root/cali.dat). The
 * model takes the front end as calibrated: those registers are accepted
 * but not used, 0 V lands on the zero code and a division is 25 codes.
 * "Fine" volts/div is phoenix's own scaling, it writes nothing for it.
 */
#define AFE_ATTEN           BIT(1)
#define AFE_DC              BIT(2)
#define AFE_GAIN_SHIFT      3
#define AFE_GAIN_GND        7
#define AFE_NO_BOOST        BIT(6)  /* CH1; CH2 BIT(7) */
#define ADC_MID             128
#define ADC_PER_DIV         25

typedef HantekFpgaInput FpgaInput;
typedef HantekFpgaSource FpgaSource;

/*
 * "chan-err" = 1: what real channels do, invented numbers inside Hantek's
 * limits (3 %, 0.1 division, 500 ps): a gain error for each V/div step, an
 * offset, CH2 180 ps later than CH1, another corner of the AC coupling, and
 * a converter that is bent by a third of a code.
 */
static const double chan_gain[2][12] = {
    { 1.012, 1.018, 1.009, 1.021, 1.016, 1.011, 1.019, 1.023, 1.014, 1.010, 1.017, 1.013 },
    { 0.981, 0.976, 0.988, 0.979, 0.984, 0.990, 0.977, 0.982, 0.986, 0.975, 0.983, 0.980 },
};
static const double chan_zero[2] = { 1.4, -2.1 };       /* codes */
static const double chan_ac_hz[2] = { 6.0, 7.5 };
#define CHAN_DELAY2 180e-12

static int fpga_step(double vdiv)
{
    static const double v[12] = { 2e-3, 5e-3, 10e-3, 20e-3, 50e-3, 100e-3,
                                  200e-3, 500e-3, 1, 2, 5, 10 };
    int k = 0;

    while (k < 11 && vdiv > v[k] * 1.3) {
        k++;
    }
    return k;
}

static double fpga_bend(HantekDsoFpgaState *s, double code)
{
    return s->chan_err ? code + 0.33 * sin((code - ADC_MID) / 17.0) : code;
}

static void fpga_input(HantekDsoFpgaState *s, unsigned ch, FpgaInput *in)
{
    static const double gain_div[8] = { 1, 2, 2.5, 0.5, 5, 0.25, 10, 0 };
    uint16_t afe = s->wreg[FPGA_W_AFE];
    unsigned bits = ch ? afe >> 8 : afe;
    uint16_t zero = s->wreg[ch ? FPGA_W_ZERO2 : FPGA_W_ZERO1];
    double vdiv = 0.020 * gain_div[(bits >> AFE_GAIN_SHIFT) & 7];

    if (bits & AFE_ATTEN) {
        vdiv *= 50;
    }
    if (!(afe & (ch ? AFE_NO_BOOST << 1 : AFE_NO_BOOST))) {
        vdiv /= 2.5;
    }
    /* before phoenix sets the channel up: mid-screen */
    in->zero = zero ? (int16_t)zero >> 4 : ADC_MID;
    in->per_volt = vdiv ? ADC_PER_DIV / vdiv : 0;
    in->ac = !(bits & AFE_DC);
    if (s->chan_err && vdiv) {
        in->per_volt *= chan_gain[ch & 1][fpga_step(vdiv)];
        in->zero += chan_zero[ch & 1];
    }
}

/*
 * Scan and roll: a sample keeps the zero it was taken with. The last moves
 * of a channel's zero, with the time of each and the code before it.
 */
#define ZERO_MOVES 32
static struct { double t; double was; } zero_move[2][ZERO_MOVES];
static unsigned zero_moves[2];

static void fpga_zero_moves(HantekDsoFpgaState *s, unsigned ch, uint16_t to)
{
    FpgaInput in;
    double now = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) * 1e-9;

    fpga_input(s, ch, &in);
    if (to != s->wreg[ch ? FPGA_W_ZERO2 : FPGA_W_ZERO1]) {
        zero_move[ch][zero_moves[ch] % ZERO_MOVES].t = now;
        zero_move[ch][zero_moves[ch]++ % ZERO_MOVES].was = in.zero;
    }
}

static double fpga_zero_then(unsigned ch, double t, double zero)
{
    for (unsigned i = 1; i <= ZERO_MOVES && i <= zero_moves[ch]; i++) {
        unsigned k = (zero_moves[ch] - i) % ZERO_MOVES;

        if (zero_move[ch][k].t <= t) {
            break;
        }
        zero = zero_move[ch][k].was;
    }
    return zero;
}

static uint8_t fpga_code(const FpgaInput *in, double volts)
{
    return CLAMP(lround(in->zero + in->per_volt * volts), 0, 255);
}

/* Gaussian noise for a sample, always the same for the same instant: the
 * samples are computed, not stored, and phoenix may read one twice */
static double fpga_noise(HantekDsoFpgaState *s, unsigned ch, double t)
{
    union { double d; uint64_t u; } x = { .d = t };
    uint64_t h = (x.u ^ (ch + 1)) * 0x9e3779b97f4a7c15ull;
    double u1, u2;

    if (!s->noise_mlsb) {
        return 0;
    }
    h = (h ^ (h >> 29)) * 0xbf58476d1ce4e5b9ull;
    h ^= h >> 32;
    u1 = ((h & 0xffffffff) + 1) / 4294967297.0;
    h = (h ^ (h >> 27)) * 0x94d049bb133111ebull;
    u2 = (h >> 32) / 4294967296.0;
    return s->noise_mlsb * 1e-3 * sqrt(-2 * log(u1)) * cos(2 * M_PI * u2);
}

/*
 * Test signals at the inputs: CH1 a sine of "sine-mv" amplitude, CH2 a
 * square from 0 V to "square-mv" (AC coupling: +- half of it), both at
 * "freq-millihz"; or the generator (fpga_source).
 */
static double fpga_phase(double hz, double t)
{
    double phase = fmod(t * hz, 1.0);

    return phase < 0 ? phase + 1 : phase;
}

/* the CH2 square's two levels, volts as the front end passes them */
static void fpga_square(const FpgaSource *src, const FpgaInput *in,
                        double *lo, double *hi)
{
    *lo = in->ac ? -src->amp / 2 : 0;
    *hi = in->ac ? src->amp / 2 : src->amp;
}

#define FPGA_W_DDS_CTRL     0x50    /* bit 0: generator output off */
#define FPGA_W_DDS_MODINC   0x4c    /* .. 0x4e: the modulation's, 48 bit */
#define FPGA_W_DDS_BURST    0x4f    /* periods in a burst, less one */
#define FPGA_W_DDS_MODE     0x51    /* bits 0-2, fpga_gen_mode; bit 6: burst now */
#define FPGA_W_DDS_INC      0x52    /* .. 0x54: phase increment, 48 bit */
#define FPGA_W_DDS_TABLE    0x56    /* 1 while the wave table is loaded */
#define FPGA_W_DDS_AMP      0x57
#define FPGA_W_DDS_OFF      0x58    /* 32 bit: the offset, from mid-scale up */
#define FPGA_W_DDS_DEV      0x5a    /* modulation: what the wave is multiplied by */
#define FPGA_W_DDS_BASE     0x5b    /* 32 bit: and what is added; 1 << 22 is one */
#define FPGA_DDS_ONE        4194304.0
#define FPGA_DDS_OFF_MID    0x400000
#define FPGA_OP_TABLE       0xa9

/*
 * The generator's wave table. phoenix writes 0x56 = 1, sends 8192 bytes in
 * 0xA9 frames ([A9, 1 in the first frame and 0 after, up to 2048 data
 * bytes]) and writes 0x56 = 0 (bc6ac, bc69c -> bf2d4, bc6b8): its wave
 * buffer at 0x9a00bc, one period of 4096 12-bit two's complement codes
 * (0 = 0 V, 2047 = +Amp/2, 2049 = -Amp/2: phoenix's Sine, Square and Ramp
 * as seen in its memory in the emulator; an ARB slot's unsigned sample u
 * becomes (u + 2048) mod 4096, 0x77cc8). The byte order is taken from the
 * data: the order in which every code is below 4096 (little endian).
 */
#define WT_N                HANTEK_FPGA_WT_LEN
#define WT_SINE_CODES       3.0     /* rms from a fitted sine: still a sine */

static void fpga_wt_finish(HantekDsoFpgaState *s)
{
    const uint8_t *b = s->wt_raw;
    bool le_ok = true, be_ok = true;
    double mean = 0, as = 0, ac = 0, res = 0;

    if (s->wt_pos < 2 * WT_N) {
        DPRINTF(s, 1, "wave table: only %u bytes, ignored", s->wt_pos);
        return;
    }
    for (unsigned i = 0; i < WT_N; i++) {
        le_ok &= (b[2 * i] | b[2 * i + 1] << 8) < 4096;
        be_ok &= (b[2 * i] << 8 | b[2 * i + 1]) < 4096;
    }
    s->wt_be = !le_ok && be_ok;
    for (unsigned i = 0; i < WT_N; i++) {
        unsigned code = s->wt_be ? b[2 * i] << 8 | b[2 * i + 1]
                                 : b[2 * i] | b[2 * i + 1] << 8;
        int v = (code & 0x800) ? (int)(code & 0xfff) - 4096 : (int)(code & 0x7ff);
        double w = CLAMP(v / 2047.0, -1.0, 1.0);

        s->wt[i] = w;
        mean += w;
    }
    mean /= WT_N;
    for (unsigned i = 0; i < WT_N; i++) {
        as += (s->wt[i] - mean) * sin(2 * M_PI * i / WT_N);
        ac += (s->wt[i] - mean) * cos(2 * M_PI * i / WT_N);
    }
    as *= 2.0 / WT_N;
    ac *= 2.0 / WT_N;
    for (unsigned i = 0; i < WT_N; i++) {
        double d = s->wt[i] - mean - as * sin(2 * M_PI * i / WT_N) -
                   ac * cos(2 * M_PI * i / WT_N);
        res += d * d;
    }
    s->wt_resid = sqrt(res / WT_N) * 2047;
    s->wt_mean = mean;
    for (unsigned i = 0; i < WT_N / 2; i++) {
        s->wt_car[i] = s->wt[i];
        s->wt_mod[i] = s->wt[i + WT_N / 2];
        s->wt_int[i + 1] = s->wt_int[i] + s->wt_mod[i] / (WT_N / 2);
    }
    s->wt_play = s->wt_resid > WT_SINE_CODES;
    s->wt_loads++;
    DPRINTF(s, 1, "wave table %u: %s, %.1f codes from a sine", s->wt_loads,
            s->wt_play ? "played" : "a sine", s->wt_resid);
}

static double fpga_wt_at(const float *w, double phase)
{
    double p = phase * WT_N, fl = floor(p);
    unsigned i = (unsigned)((int64_t)fl % WT_N);

    return w[i] + (w[(i + 1) % WT_N] - w[i]) * (p - fl);
}

/* one of the two half tables */
static double fpga_half_at(const float *w, double phase)
{
    double p = phase * (WT_N / 2), fl = floor(p);
    unsigned i = (unsigned)((int64_t)fl % (WT_N / 2));

    return w[i] + (w[(i + 1) % (WT_N / 2)] - w[i]) * (p - fl);
}

/* the wave of a modulated carrier or of a burst at time t, -1..1 */
static double fpga_gen_wave(HantekDsoFpgaState *s, const FpgaSource *src, double t)
{
    double p, g;

    switch (src->mode) {
    case HANTEK_GEN_AM:
        g = src->mod_base + src->mod_dev *
            fpga_half_at(s->wt_mod, fpga_phase(src->mod_hz, t));
        return g * fpga_half_at(s->wt_car, fpga_phase(src->hz, t));
    case HANTEK_GEN_FM:
        /* phase = f (base t + dev * the modulation's integral) */
        p = fpga_phase(src->hz * src->mod_base, t);
        if (src->mod_hz > 0) {
            double m = t * src->mod_hz, fl = floor(m);
            double q = (m - fl) * (WT_N / 2);
            unsigned i = MIN((unsigned)q, WT_N / 2 - 1);
            double mean = s->wt_int[WT_N / 2];

            p += src->hz * src->mod_dev / src->mod_hz *
                 (fl * mean + s->wt_int[i] +
                  (s->wt_int[i + 1] - s->wt_int[i]) * (q - i));
        }
        p = fmod(p, 1.0);
        return fpga_half_at(s->wt_car, p < 0 ? p + 1 : p);
    default:
        return fpga_wt_at(s->wt, t >= src->t0 && t < src->t1 ?
                                 fpga_phase(src->hz, t - src->t0) : 0);
    }
}

/* the burst or the gate that time t is in, or the last one before it */
static void fpga_gen_ext(HantekDsoFpgaState *s, FpgaSource *src, bool rising,
                         double len, double t)
{
    uint32_t n = MIN(s->ext_n, HANTEK_FPGA_EXT_EDGES);

    src->t0 = src->t1 = -1;
    for (uint32_t i = 0; i < n; i++) {
        double te = s->ext_ns[i] * 1e-9;

        if (s->ext_rising[i] == rising && te <= t && te > src->t0) {
            src->t0 = te;
        }
    }
    if (src->t0 < 0) {
        return;
    }
    src->t1 = src->t0 + len;
    for (uint32_t i = 0; isinf(len) && i < n; i++) {
        double te = s->ext_ns[i] * 1e-9;

        if (s->ext_rising[i] != rising && te > src->t0) {
            src->t1 = MIN(src->t1, te);     /* the end of the gate */
        }
    }
}

/*
 * The generator's run mode, W 0x51 bits 0-2 (phoenix: 0x75a48):
 *   5     continuous
 *   6, 7  AM, FM. The table is then two (0x77bbc): its first 2048 points are
 *         the carrier, the other 2048 the modulation, which runs at the
 *         frequency word of W 0x4c and is worth g = W 0x5b (32 bit) +
 *         W 0x5a * its sample. phoenix writes (0x75be8), with 1 << 22 as one:
 *           AM  g = 1 - depth / 2 + depth / 2 * m      (the carrier's gain)
 *           FM  g = 1 + deviation / frequency * m      (its phase step's)
 *         so the model takes it that g multiplies the one or the other.
 *   2, 3  a burst of W 0x4f + 1 periods at a rising, falling edge of EXT
 *   4     a burst when bit 6 is written
 *   1, 0  the wave runs while EXT is high, low
 * Between bursts the model's generator stays at the wave's first point.
 */
static void fpga_gen_mode(HantekDsoFpgaState *s, FpgaSource *src)
{
    unsigned m = s->wreg[FPGA_W_DDS_MODE] & 7;
    uint64_t inc = ((uint64_t)s->wreg[FPGA_W_DDS_MODINC + 2] << 32) |
                   ((uint64_t)s->wreg[FPGA_W_DDS_MODINC + 1] << 16) |
                   s->wreg[FPGA_W_DDS_MODINC];
    double len = src->hz > 0 ? (s->wreg[FPGA_W_DDS_BURST] + 1) / src->hz : 0;

    switch (m) {
    case 6:
    case 7:
        src->mode = m == 6 ? HANTEK_GEN_AM : HANTEK_GEN_FM;
        src->mod_hz = inc * 200e6 / 281474976710656.0;
        src->mod_base = ((uint32_t)s->wreg[FPGA_W_DDS_BASE + 1] << 16 |
                         s->wreg[FPGA_W_DDS_BASE]) / FPGA_DDS_ONE;
        src->mod_dev = s->wreg[FPGA_W_DDS_DEV] * 2047 / FPGA_DDS_ONE;
        break;
    case 4:
        src->mode = HANTEK_GEN_BURST;
        src->t0 = src->t1 = -1;
        if (!isnan(s->burst_s)) {
            src->t0 = s->burst_s;
            src->t1 = src->t0 + len;
        }
        break;
    case 2:
    case 3:
    case 0:
    case 1:
        src->mode = HANTEK_GEN_BURST;
        fpga_gen_ext(s, src, m == 2 || m == 1, m >= 2 ? len : INFINITY,
                     qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) * 1e-9);
        break;
    default:
        src->mode = HANTEK_GEN_PLAIN;
    }
}

/* the table through the RC low-pass at the generator's frequency: each
 * harmonic k times 1 / (1 + j k f / fc), the DC passes */
static void fpga_wt_rc(HantekDsoFpgaState *s)
{
    static double c[WT_N], sn[WT_N];
    static bool init;
    double r = s->freq_mhz / 1000.0 / s->dut_fc_hz;

    if (s->wt_rc_loads == s->wt_loads && s->wt_rc_mhz == s->freq_mhz &&
        s->wt_rc_fc == s->dut_fc_hz) {
        return;
    }
    if (!init) {
        for (unsigned i = 0; i < WT_N; i++) {
            c[i] = cos(2 * M_PI * i / WT_N);
            sn[i] = sin(2 * M_PI * i / WT_N);
        }
        init = true;
    }
    for (unsigned i = 0; i < WT_N; i++) {
        s->wt_rc[i] = s->wt_mean;
    }
    for (unsigned k = 1; k < WT_N / 2; k++) {
        double re = 0, im = 0, hr, hi, d, yr, yi;

        for (unsigned i = 0; i < WT_N; i++) {
            unsigned m = (unsigned)((uint64_t)k * i % WT_N);

            re += (s->wt[i] - s->wt_mean) * c[m];
            im -= (s->wt[i] - s->wt_mean) * sn[m];
        }
        d = 1 + (k * r) * (k * r);
        hr = 1 / d;
        hi = -(double)k * r / d;          /* (k is unsigned) */
        yr = (re * hr - im * hi) * 2 / WT_N;
        yi = (re * hi + im * hr) * 2 / WT_N;
        for (unsigned i = 0; i < WT_N; i++) {
            unsigned m = (unsigned)((uint64_t)k * i % WT_N);

            s->wt_rc[i] += yr * c[m] - yi * sn[m];
        }
    }
    s->wt_rc_loads = s->wt_loads;
    s->wt_rc_mhz = s->freq_mhz;
    s->wt_rc_fc = s->dut_fc_hz;
}

/* dut-diode-ohm: v (the generator) across a silicon diode in series with r
 * ohms; returns the voltage across r. Newton on v = vd + r Is (e^(vd/Vt) - 1),
 * from vd = min(v, 0.9): convex and rising, so it converges (Vd stays below
 * 0.83 V up to 1 A) */
static double fpga_diode_vr(double v, double r)
{
    const double is = 1e-14, vt = 0.02585;
    double vd = MIN(v, 0.9);

    for (int k = 0; k < 80; k++) {
        double e = exp(vd / vt), f = vd + r * is * (e - 1) - v;
        double step = f / (1 + r * is * e / vt);

        vd -= step;
        if (fabs(step) < 1e-10) {
            break;
        }
    }
    return v - vd;
}

/* the sine (n: its peak) out of a 12 bit converter, off in the same counts:
 * what is left of it at its own frequency. Small ones come out a little
 * larger or smaller, depending on where between two counts they sit */
static double fpga_dac_sine(double n, double off)
{
    double sum = 0;

    for (int i = 0; i < 4096; i++) {
        double q = sin(2 * M_PI * (i + 0.5) / 4096);

        sum += floor(n * q + off) * q;
    }
    return sum / 2048;
}

/* the generator's registers: frequency, amplitude, offset; in dut-fc-hz
 * mode the test signal's frequency and amplitude follow it */
static void fpga_gen_update(HantekDsoFpgaState *s)
{
    uint64_t inc = ((uint64_t)s->wreg[FPGA_W_DDS_INC + 2] << 32) |
                   ((uint64_t)s->wreg[FPGA_W_DDS_INC + 1] << 16) |
                   s->wreg[FPGA_W_DDS_INC];
    uint32_t off = (uint32_t)s->wreg[FPGA_W_DDS_OFF + 1] << 16 |
                   s->wreg[FPGA_W_DDS_OFF];
    bool on = inc && !(s->wreg[FPGA_W_DDS_CTRL] & 1);

    s->gen_on = on;
    s->gen_hz = inc * 200e6 / 281474976710656.0;
    s->gen_amp = on && s->dds_lsb_per_vpp ?
                 0.5 * s->wreg[FPGA_W_DDS_AMP] / s->dds_lsb_per_vpp : 0;
    s->gen_off = on && off && s->dds_lsb_per_v ?
                 ((double)off - FPGA_DDS_OFF_MID) / s->dds_lsb_per_v : 0;
    if (s->chan_err && s->gen_amp > 0) {
        double n = s->wreg[FPGA_W_DDS_AMP];

        s->gen_amp *= fpga_dac_sine(n, off / 2048.0) / n;
    }
    if (s->dut_fc_hz) {
        s->freq_mhz = (uint64_t)(s->gen_hz * 1000 + 0.5);
        s->sine_mv = (uint32_t)(s->gen_amp * 1000 + 0.5);
    }
}

/*
 * The LCR meter's circuit (dsomod, docs/METER.md): the generator with its
 * 50 ohms, CH1, the known resistor, CH2, the part, ground (HANTEK_LCR_GND),
 * or the part and the resistor changed over (HANTEK_LCR_TOP). The part is
 * r + l + c in series, with rp and cp across it. An input is 1 M and 13 pF
 * (a 10X probe: 10 M, as much capacitance), and a cable's capacitance (cc).
 * h: what each one sees of the generator's open voltage.
 */
static void fpga_lcr(HantekDsoFpgaState *s, double w, double complex h[2])
{
    double complex yin = 1 / (s->lcr_probe * 1e6) +
                         I * w * (13e-12 + s->lcr_cc);
    double complex z = s->lcr_r + I * w * s->lcr_l, y, za, zb, v;

    if (s->lcr_mode == HANTEK_LCR_ZERO) {
        h[0] = h[1] = 0;
        return;
    }
    if (s->lcr_mode == HANTEK_LCR_BOTH) {
        h[0] = h[1] = 1 / (1 + 50 * 2 * yin);
        return;
    }
    if (s->lcr_c > 0) {
        z = w > 0 ? z + 1 / (I * w * s->lcr_c) : INFINITY;
    }
    y = (isfinite(creal(z)) ? 1 / z : 0) + I * w * s->lcr_cp +
        (s->lcr_rp > 0 ? 1 / s->lcr_rp : 0) + 1e-15;
    za = s->lcr_mode == HANTEK_LCR_TOP ? 1 / y : s->lcr_rk;
    zb = s->lcr_mode == HANTEK_LCR_TOP ? s->lcr_rk : 1 / y;
    zb = 1 / (1 / zb + yin);
    v = za + zb;                            /* what CH1's node drives */
    v = 1 / (1 / v + yin);
    h[0] = v / (v + 50);
    h[1] = h[0] * zb / (za + zb);
}

/*
 * A part that is not linear in the place of r, l and c ("lcr" with vf= vr=
 * hfe= vth=): the current into it at v volts. It has no capacitance.
 */
static double fpga_nl_amps(const HantekDsoFpgaState *s, double v)
{
    const double nvt = 1.5 * 0.02585;
    double i = 1e-9 * v, x;

    if (s->lcr_vf > 0) {
        i += 1e-3 * exp(MIN((v - s->lcr_vf) / nvt, 50));
    }
    if (s->lcr_vr > 0) {
        i -= 1e-3 * exp(MIN((-v - s->lcr_vr) / nvt, 50));
    }
    if (s->lcr_hfe) {                       /* below 0: a PNP */
        x = copysign(v, s->lcr_hfe) == v ? fabs(v) - 0.65 : 0;
        if (x > 0) {
            i += copysign((fabs(s->lcr_hfe) + 1) * x / s->lcr_rb, v);
        }
    }
    if (s->lcr_vth) {                       /* below 0: a P channel */
        x = copysign(v, s->lcr_vth) == v ? fabs(v) - fabs(s->lcr_vth) : 0;
        if (x > 0) {
            i += copysign(0.3 * x * x, v);
        }
    }
    return s->lcr_rp > 0 ? i + v / s->lcr_rp : i;
}

static bool fpga_nl(const HantekDsoFpgaState *s)
{
    return s->lcr_mode == HANTEK_LCR_GND &&
           (s->lcr_vf > 0 || s->lcr_vr > 0 || s->lcr_hfe || s->lcr_vth);
}

/* CH2 over one period of the generator (volts at the part), and its mean */
static double fpga_nl_at(HantekDsoFpgaState *s, double phase, double *mean)
{
    double key = s->gen_amp + 1e3 * s->gen_off + 1e6 * s->lcr_vf +
                 1e8 * s->lcr_vr + 1e10 * s->lcr_hfe + 1e14 * s->lcr_vth +
                 s->lcr_rk + s->lcr_rp;

    if (key != s->nl_key) {
        double sum = 0;

        for (int k = 0; k < NL_N; k++) {
            double g = s->gen_off + s->gen_amp * sin(2 * M_PI * k / NL_N);
            double lo = MIN(g, 0), hi = MAX(g, 0);

            for (int j = 0; j < 48; j++) {
                double m = (lo + hi) / 2;

                if ((g - m) / s->lcr_rk > fpga_nl_amps(s, m)) {
                    lo = m;
                } else {
                    hi = m;
                }
            }
            s->nl_wt[k] = (lo + hi) / 2;
            sum += s->nl_wt[k];
        }
        s->nl_mean = sum / NL_N;
        s->nl_key = key;
    }
    phase *= NL_N;
    *mean = s->nl_mean;
    int k = (int)phase;
    double f = phase - k;
    return s->nl_wt[k % NL_N] * (1 - f) + s->nl_wt[(k + 1) % NL_N] * f;
}

static void fpga_lcr_source(HantekDsoFpgaState *s, unsigned ch,
                            FpgaSource *src)
{
    double w = 2 * M_PI * s->gen_hz;
    double complex h[2], d[2];

    if (fpga_nl(s)) {                       /* (the generator without its 50 ohms) */
        src->kind = ch ? HANTEK_SIG_PART : HANTEK_SIG_GEN;
        src->hz = s->gen_hz;
        src->amp = s->gen_amp / s->lcr_probe;
        src->off = s->gen_off / s->lcr_probe;
        src->ph = 0;
        return;
    }
    fpga_lcr(s, 0, d);
    fpga_lcr(s, w, h);
    if (s->chan_err) {
        for (int k = 0; k < 2; k++) {
            FpgaInput in;

            fpga_input(s, k, &in);
            if (in.ac && s->gen_hz > 0) {
                h[k] /= 1 - I * chan_ac_hz[k] / s->gen_hz;
            }
        }
        h[1] *= cexp(-I * w * CHAN_DELAY2);
    }
    /* CH1 as the phase's zero: the edge trigger is worked out for it */
    src->kind = ch ? HANTEK_SIG_LCR : HANTEK_SIG_GEN;
    src->hz = s->gen_hz;
    src->amp = s->gen_amp * cabs(h[ch]) / s->lcr_probe;
    src->off = s->gen_off * creal(d[ch]) / s->lcr_probe;
    src->ph = ch && cabs(h[0]) > 0 ? carg(h[1] / h[0]) : 0;
}

/* what is on channel ch's input now */
static void fpga_source(HantekDsoFpgaState *s, unsigned ch, FpgaSource *src)
{
    *src = (FpgaSource) { .hz = s->freq_mhz / 1000.0, .amp = s->sine_mv * 1e-3 };
    if (s->lcr_mode) {
        fpga_lcr_source(s, ch & 1, src);
    } else if (s->dut_fc_hz) {
        src->kind = !ch ? HANTEK_SIG_GEN :
                    s->dut_diode_ohm ? HANTEK_SIG_DIODE : HANTEK_SIG_RC;
        src->off = s->gen_off;
    } else if (s->gen_to == ch + 1 && s->gen_on) {
        src->kind = HANTEK_SIG_GEN;
        src->hz = s->gen_hz;
        src->amp = s->gen_amp;
        src->off = s->gen_off;
        fpga_gen_mode(s, src);
    } else if (ch) {
        src->kind = HANTEK_SIG_SQUARE;
        src->amp = s->square_mv * 1e-3;
    } else {
        src->kind = HANTEK_SIG_SINE;
    }
}

/*
 * Radio stations at CH1, for the receiver (dsomod sdr): qom-set
 * /machine/fpga air "fm:103.6e6:8 am:1.008e6:5 usb:7.1e6:2" (kind, Hz, mV
 * peak), "" turns them off. fm: 440 Hz and 1 kHz, the 19 kHz pilot and RDS
 * (name "DSO n", a radio text); nfm: 1 kHz, 2.5 kHz deviation; am: 800 Hz,
 * 60 %; usb, lsb: 700 and 1900 Hz; cw: dots, 10 a second; pal: an analog TV
 * station (PAL B/G, HZ the picture's carrier, MILLIVOLTS at the sync tip) for
 * dsomod tv, the same as the TV's tests make (tests/tv/tvgen.h); dab: a DAB
 * block (HZ its middle, MILLIVOLTS rms) for dsomod dab, as its tests make it
 * (tests/dab/dabgen.h), one of three ensembles by turns.
 */
enum { AIR_FM, AIR_NFM, AIR_AM, AIR_USB, AIR_LSB, AIR_CW, AIR_PAL, AIR_DAB };
#define AIR_GROUPS 32
#define AIR_BITS   (AIR_GROUPS * 104)
static const char *const air_kinds[] = { "fm", "nfm", "am", "usb", "lsb", "cw", "pal", "dab" };

/*
 * The TV station: 75 % colour bars in the upper half, six grey steps and
 * gratings of 1 to 4 MHz below them, and a white square that crosses the
 * lowest part every 4 s; the sound 1 kHz at 30 kHz deviation, 5.5 MHz above
 * the picture's carrier and 14 dB under it. Negative modulation. What is high
 * in the picture's band (the colour, the gratings) goes in the upper side band
 * only, at twice the strength, as a station's filter leaves it.
 *
 * The video in volts (-0.3 sync, 0 blanking, 0.7 white), without the colour
 * (u sin + v cos of the subcarrier) and the gratings (ga sin gph).
 */
#define PAL_LINE 64e-6
#define PAL_FSC  4433618.75

static double fpga_pal_video(double t, double *u, double *v, double *ga, double *gph)
{
    static const double bar[8][3] = { { .75, .75, .75 }, { .75, .75, 0 }, { 0, .75, .75 }, { 0, .75, 0 },
                                      { .75, 0, .75 }, { .75, 0, 0 }, { 0, 0, .75 }, { 0, 0, 0 } };
    static const double grating[4] = { 1e6, 2e6, 3e6, 4e6 };
    double nl = floor(t / PAL_LINE), tau = t - nl * PAL_LINE, h = PAL_LINE / 2;
    long n = (long)nl;
    int line = (int)(n % 625) + 1, sw = (n & 1) ? -1 : 1;
    int k1 = (line - 1) * 2 + (tau >= h);                 /* half lines since line 1 */
    double ht = tau >= h ? tau - h : tau, cu = 0, cv = 0, y = 0;
    bool eq = (k1 >= 1245 && k1 <= 1249) || (k1 >= 5 && k1 <= 9) || (k1 >= 620 && k1 <= 624) || (k1 >= 630 && k1 <= 634);
    bool br = (k1 >= 0 && k1 <= 4) || (k1 >= 625 && k1 <= 629);
    bool vb = (line >= 311 && line <= 318) || line >= 623 || line <= 6;

    *u = *v = *ga = *gph = 0;
    if (eq) {
        return ht < 2.35e-6 ? -0.3 : 0;
    }
    if (br) {
        return ht < 27.3e-6 ? -0.3 : 0;
    }
    if (tau < 4.7e-6) {
        return -0.3;
    }
    if (tau >= 5.6e-6 && tau < 7.85e-6 && !vb) {          /* the burst */
        cu = -0.15 / sqrt(2);
        cv = 0.15 / sqrt(2);
    }
    if (((line >= 23 && line <= 310) || (line >= 336 && line <= 623)) && tau >= 10.5e-6 && tau < 62.5e-6) {
        int row = line <= 310 ? 2 * (line - 23) : 2 * (line - 336) + 1;
        double x = (tau - 10.5e-6) / 52e-6, r, g, b;

        if (row < 288) {
            int k = (int)(x * 8);

            r = bar[k][0];
            g = bar[k][1];
            b = bar[k][2];
        } else if (row < 384) {
            if (x < 0.5) {
                int k = (int)(x * 12);

                r = g = b = k / 5.0 > 1 ? 1 : k / 5.0;
            } else {
                r = g = b = 0.5;
                *ga = 0.4 * 0.7;
                *gph = 2 * M_PI * grating[(int)((x - 0.5) * 8)] * (tau - 10.5e-6);
            }
        } else {
            double pos = fmod(floor(n / 625.0) / 100.0, 1.0);
            bool in = x >= pos && x < pos + 0.09 && row >= 440 && row < 520;

            r = g = b = in ? 1 : 0.1;
        }
        y = 0.299 * r + 0.587 * g + 0.114 * b;
        cu = 0.493 * (b - y) * 0.7;
        cv = 0.877 * (r - y) * 0.7;
        y *= 0.7;
    }
    *u = cu;
    *v = sw * cv;
    return y;
}

/* the station with its picture's carrier at f: 1 at the sync tip */
static double fpga_pal(double f, double t)
{
    double u, v, ga, gph, y = fpga_pal_video(t, &u, &v, &ga, &gph), env = 1 - 0.875 * (y + 0.3);
    double ph = 2 * M_PI * fpga_phase(f, t), pc = 2 * M_PI * fpga_phase(f + PAL_FSC, t);
    double fm = 2 * M_PI * fpga_phase(f + 5.5e6, t) - 30 * cos(2 * M_PI * 1e3 * t);
    double r = env * cos(ph) - 0.875 * (u * sin(pc) + v * cos(pc));

    if (ga != 0) {
        r -= 0.875 * ga * sin(ph + gph);
    }
    return r + 0.2 * cos(fm);
}

static uint32_t fpga_rds_word(uint16_t data, uint16_t offset)
{
    uint32_t v = (uint32_t)data << 10;

    for (int i = 25; i >= 10; i--) {
        if (v >> i & 1) {
            v ^= 0x5b9u << (i - 10);
        }
    }
    return (uint32_t)data << 10 | ((v & 0x3ff) ^ offset);
}

static void fpga_air_rds(HantekDsoFpgaState *s, unsigned k, uint8_t *bit)
{
    static const uint16_t off[4] = { 0x0fc, 0x198, 0x168, 0x1b4 };
    char ps[9], rt[65];
    unsigned n = 0, was = 0;

    snprintf(ps, sizeof(ps), "DSO %-4u", k + 1);
    memset(rt, ' ', sizeof(rt));
    rt[snprintf(rt, sizeof(rt), "Station %u of the emulator at %.1f MHz", (k + 1) % 100,
                fmod(s->air[k].hz / 1e6, 1000))] = 0x0d;
    for (unsigned g = 0; g < AIR_GROUPS; g++) {
        unsigned q = g / 2;
        uint16_t w[4] = { 0x3401 + k };

        if (g & 1) {
            w[1] = 2 << 12 | 10 << 5 | (q & 15);
            w[2] = (uint8_t)rt[4 * (q & 15)] << 8 | (uint8_t)rt[4 * (q & 15) + 1];
            w[3] = (uint8_t)rt[4 * (q & 15) + 2] << 8 | (uint8_t)rt[4 * (q & 15) + 3];
        } else {
            w[1] = 1 << 10 | 10 << 5 | 1 << 3 | (q & 3);
            w[2] = 0xe0e0;
            w[3] = (uint8_t)ps[2 * (q & 3)] << 8 | (uint8_t)ps[2 * (q & 3) + 1];
        }
        for (unsigned b = 0; b < 4; b++) {
            uint32_t v = fpga_rds_word(w[b], off[b]);

            for (int i = 25; i >= 0; i--) {
                was ^= v >> i & 1;
                bit[n++] = was;
            }
        }
    }
}

/*
 * The DAB blocks: made once, four frames that repeat. All of them have their
 * silence at the same moment, as those of one network do.
 */
static const dg_srv_t dab_srv[3][8] = {
    { { 0x1201, "Radio One", 1, 0, 72, 96, 1, 10, 9 },
      { 0x1202, "Jazz & More", 2, 72, 66, 88, 1, 24, 9 },
      { 0x1203, "Talk 24", 3, 138, 48, 64, 1, 3, 8 },
      { 0x1204, "Klassik", 4, 186, 96, 128, 0, 14, 8 },
      { 0x1205, "Turku FM", 5, 282, 54, 72, 1, 25, 41 },
      { 0x1206, "Sport", 6, 336, 36, 48, 1, 4, 9 },
      { 0x1207, "Oldies", 7, 372, 66, 88, 1, 27, 9 },
      { 0x1208, "News Now", 8, 438, 48, 64, 1, 1, 9 } },
    { { 0x2201, "Rock Hour", 1, 0, 72, 96, 1, 11, 9 },
      { 0x2202, "Kids Radio", 2, 72, 48, 64, 1, 20, 9 },
      { 0x2203, "Harbour FM", 3, 120, 54, 72, 1, 0, 9 } },
    { { 0x3201, "Folk", 1, 0, 60, 80, 1, 28, 9 },
      { 0x3202, "Science", 2, 60, 36, 48, 1, 8, 9 },
      { 0x3203, "Travel", 3, 96, 36, 48, 1, 22, 9 },
      { 0x3204, "Drama", 4, 132, 36, 48, 1, 6, 9 },
      { 0x3205, "Weather", 5, 168, 24, 32, 1, 16, 9 } },
};
static const dg_ens_t dab_ens[3] = {
    { 0x1234, "Test Ensemble", 8, dab_srv[0] },
    { 0x2234, "Second Mux", 3, dab_srv[1] },
    { 0x3234, "Third Mux", 5, dab_srv[2] },
};
static float complex *dab_z[3];

static double fpga_dab(unsigned k, double f, double t)
{
    float complex z = dg_at(dab_z[k % 3], t);
    double p = 2 * M_PI * fpga_phase(f, t);

    return M_SQRT2 * (crealf(z) * cos(p) - cimagf(z) * sin(p));
}

static double fpga_air(HantekDsoFpgaState *s, double t)
{
    double v = 0;

    for (unsigned k = 0; k < s->air_n; k++) {
        double f = s->air[k].hz, a = s->air[k].v, w = 2 * M_PI * t;

        switch (s->air[k].kind) {
        case AIR_FM: {
            double b = fmod(t * 1187.5, AIR_BITS), u = b - floor(b);
            double rds = (s->air_rds[k * AIR_BITS + (unsigned)b] ? -1 : 1) * sin(2 * M_PI * u);
            double tone = k & 1 ? 1000 : 440;
            double ph = -30e3 / tone * cos(w * tone) - 6.75e3 / 19e3 * cos(w * 19e3) -
                        3.5e3 / 57e3 * rds * cos(w * 57e3);

            v += a * cos(2 * M_PI * fpga_phase(f, t) + ph);
            break;
        }
        case AIR_NFM:
            v += a * cos(2 * M_PI * fpga_phase(f, t) - 2.5 * cos(w * 1000));
            break;
        case AIR_AM:
            v += a / 1.6 * (1 + 0.6 * sin(w * 800)) * cos(2 * M_PI * fpga_phase(f, t));
            break;
        case AIR_USB:
        case AIR_LSB: {
            double d = s->air[k].kind == AIR_USB ? 1 : -1;

            v += a / 2 * (cos(2 * M_PI * fpga_phase(f + d * 700, t)) +
                          cos(2 * M_PI * fpga_phase(f + d * 1900, t)));
            break;
        }
        case AIR_CW:
            v += fmod(t, 0.1) < 0.05 ? a * cos(2 * M_PI * fpga_phase(f, t)) : 0;
            break;
        case AIR_PAL:
            v += a * fpga_pal(f, t);
            break;
        case AIR_DAB:
            v += a * fpga_dab(k, f, t);
            break;
        }
    }
    return v;
}

static void fpga_set_air(Object *obj, const char *str, Error **errp)
{
    HantekDsoFpgaState *s = HANTEK_DSO_FPGA(obj);
    g_auto(GStrv) w = g_strsplit(str, " ", 0);
    unsigned n = 0;

    s->air_n = 0;
    for (int i = 0; w[i] && n < ARRAY_SIZE(s->air); i++) {
        g_auto(GStrv) q = g_strsplit(w[i], ":", 3);
        int kind = -1;

        for (int k = 0; q[0] && k < ARRAY_SIZE(air_kinds); k++) {
            if (!strcmp(q[0], air_kinds[k])) {
                kind = k;
            }
        }
        if (!w[i][0]) {
            continue;
        }
        if (kind < 0 || !q[1] || !q[2]) {
            error_setg(errp, "air: fm|nfm|am|usb|lsb|cw|pal|dab:HZ:MILLIVOLTS ...");
            return;
        }
        if (kind == AIR_DAB && !dab_z[n % 3]) {
            dab_z[n % 3] = dg_make(&dab_ens[n % 3], dab_tab, n + 1);
        }
        s->air[n].kind = kind;
        s->air[n].hz = g_ascii_strtod(q[1], NULL);
        s->air[n++].v = g_ascii_strtod(q[2], NULL) * 1e-3;
    }
    g_free(s->air_rds);
    s->air_rds = g_malloc0(ARRAY_SIZE(s->air) * AIR_BITS);
    for (unsigned k = 0; k < n; k++) {
        fpga_air_rds(s, k, s->air_rds + k * AIR_BITS);
    }
    s->air_n = n;
}

static char *fpga_get_air(Object *obj, Error **errp)
{
    HantekDsoFpgaState *s = HANTEK_DSO_FPGA(obj);
    GString *o = g_string_new(NULL);

    for (unsigned k = 0; k < s->air_n; k++) {
        g_string_append_printf(o, "%s%s:%.0f:%g", k ? " " : "", air_kinds[s->air[k].kind],
                               s->air[k].hz, s->air[k].v * 1e3);
    }
    return g_string_free(o, false);
}

/* the signal at time t behind the coupling, volts */
static double fpga_volts(HantekDsoFpgaState *s, const FpgaSource *src,
                         const FpgaInput *in, double t)
{
    double phase = fpga_phase(src->hz, t), off = in->ac ? 0 : src->off;
    double mean = in->ac ? s->wt_mean : 0, lo, hi, r;

    if (src->mode != HANTEK_GEN_PLAIN) {
        return src->amp * fpga_gen_wave(s, src, t) + off;
    }
    switch (src->kind) {
    case HANTEK_SIG_SQUARE:
        fpga_square(src, in, &lo, &hi);
        return phase < 0.5 ? hi : lo;
    case HANTEK_SIG_GEN:
        return src->amp * (s->wt_play ? fpga_wt_at(s->wt, phase) - mean
                                      : sin(2 * M_PI * phase)) + off;
    case HANTEK_SIG_RC:
        if (s->wt_play) {
            fpga_wt_rc(s);
            return src->amp * (fpga_wt_at(s->wt_rc, phase) - mean) + off;
        }
        r = s->dut_fc_hz ? src->hz / s->dut_fc_hz : 0;
        return src->amp / sqrt(1 + r * r) * sin(2 * M_PI * phase - atan(r)) + off;
    case HANTEK_SIG_LCR:                    /* (a sine; another wave: its offset only) */
        return (s->wt_play ? 0 : src->amp * sin(2 * M_PI * phase + src->ph)) + off;
    case HANTEK_SIG_PART:
        r = fpga_nl_at(s, phase, &mean);
        return (in->ac ? r - mean : r) / s->lcr_probe;
    case HANTEK_SIG_DIODE:
        return fpga_diode_vr(src->amp * (s->wt_play ? fpga_wt_at(s->wt, phase)
                                                    : sin(2 * M_PI * phase)) +
                             src->off, MAX(s->dut_diode_ohm, 1));
    default:
        return src->amp * sin(2 * M_PI * phase);
    }
}

/* a sample taken at time t: now (scan, roll, the extremes), or of the last
 * finished capture, with the front end and signal it was taken with */
static uint8_t fpga_signal(HantekDsoFpgaState *s, unsigned ch, double t,
                           bool capture)
{
    FpgaInput in;
    FpgaSource src;

    if (capture && s->data_ts) {
        in = s->data_in[ch & 1];
        src = s->data_src[ch & 1];
    } else {
        fpga_input(s, ch, &in);
        fpga_source(s, ch, &src);
        if (!capture) {
            in.zero = fpga_zero_then(ch & 1, t, in.zero);
        }
    }
    return CLAMP(lround(fpga_bend(s, in.zero +
                                     in.per_volt * (fpga_volts(s, &src, &in, t) +
                                                    (s->air_n && !(ch & 1) ? fpga_air(s, t) : 0))) +
                        fpga_noise(s, ch, t)), 0, 255);
}

/* the edge trigger (below) on the wave table: the first place in a
 * period where it fires, found by stepping through two periods of codes */
static double fpga_wt_edge(HantekDsoFpgaState *s, const FpgaSource *src,
                           const FpgaInput *in, bool rising, int arm, int fire)
{
    double mean = in->ac ? s->wt_mean : 0, off = in->ac ? 0 : src->off;
    bool armed = false;

    for (unsigned j = 0; j < 2 * WT_N; j++) {
        int c = fpga_code(in, src->amp * (s->wt[j % WT_N] - mean) + off);

        if (rising ? c < arm : c > arm) {
            armed = true;
        } else if (armed && (rising ? c >= fire : c <= fire)) {
            if (j >= WT_N) {
                return (double)(j - WT_N) / WT_N;
            }
            armed = false;
        }
    }
    return -1;
}

/*
 * Edge trigger, from what phoenix writes: per channel two registers,
 * (level, level - h) and (level + h, level), h = 7 codes of hysteresis,
 * in ADC codes, so after the front end. Rising: the signal goes below
 * level - h, then reaches level; falling: above level + h, then down to
 * level. Returns the phase of the test signal where the trigger fires,
 * or -1 if it never does.
 */
static double fpga_edge_phase(HantekDsoFpgaState *s, unsigned ch,
                              bool rising, int arm, int fire)
{
    double vlo, vhi, c0, ac, x;
    FpgaInput in;
    FpgaSource src;
    int lo, hi;

    fpga_input(s, ch, &in);
    fpga_source(s, ch, &src);
    if (src.kind == HANTEK_SIG_RC || src.kind == HANTEK_SIG_DIODE ||
        src.kind == HANTEK_SIG_LCR || src.kind == HANTEK_SIG_PART) {
        return -1;                  /* (no trigger on the device's output) */
    }
    if (src.kind == HANTEK_SIG_GEN && s->wt_play) {
        return fpga_wt_edge(s, &src, &in, rising, arm, fire);
    }
    if (src.kind == HANTEK_SIG_SQUARE) {
        fpga_square(&src, &in, &vlo, &vhi);
    } else {
        vlo = (in.ac ? 0 : src.off) - src.amp;
        vhi = (in.ac ? 0 : src.off) + src.amp;
    }
    lo = fpga_code(&in, vlo);
    hi = fpga_code(&in, vhi);
    if (rising ? !(lo < arm && hi >= fire) : !(hi > arm && lo <= fire)) {
        return -1;                  /* also grounded: lo == hi */
    }
    if (src.kind == HANTEK_SIG_SQUARE) {
        return rising ? 0 : 0.5;
    }
    /* sample = round(c0 + ac sin): the first one >= / <= fire */
    c0 = in.zero + in.per_volt * (in.ac ? 0 : src.off);
    ac = in.per_volt * src.amp;
    if (rising) {
        x = CLAMP((fire - 0.5 - c0) / ac, -1.0, 1.0);
        return fmod(asin(x) / (2 * M_PI) + 1, 1.0);
    }
    x = CLAMP((fire + 0.5 - c0) / ac, -1.0, 1.0);
    return 0.5 - asin(x) / (2 * M_PI);
}

/*
 * The edge trigger on a modulated wave or on a burst: no closed form, so the
 * samples are stepped through, from where the last look ended (a capture's
 * status is read again and again) up to now. Each look is limited: of a long
 * time only the end is searched, as if an edge before it had been missed.
 */
#define FPGA_MOD_STEPS      40000

static double fpga_mod_trigger(HantekDsoFpgaState *s, unsigned ch,
                               const FpgaSource *src, double t, unsigned slope)
{
    double now = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) * 1e-9;
    double f = src->hz * (src->mode == HANTEK_GEN_FM ?
                          src->mod_base + src->mod_dev : 1);
    double step = MAX(1 / (64 * f), fpga_ts(s)), from = MAX(t, s->mod_at);
    uint16_t up = s->wreg[FPGA_W_LEVEL + 2 * ch];
    uint16_t down = s->wreg[FPGA_W_LEVEL + 2 * ch + 1];
    bool armed_up = false, armed_down = false;
    FpgaInput in;

    if (src->mode == HANTEK_GEN_BURST) {
        if (src->t1 <= t || src->t0 > now) {
            return INFINITY;                /* none since the capture began */
        }
        /* a burst stays to be found however late this look is */
        from = MAX(t, src->t0 - 2 * step);
        now = MIN(now, src->t1);
        now = MIN(now, from + FPGA_MOD_STEPS * step);
    }
    from = MAX(from, now - FPGA_MOD_STEPS * step);
    fpga_input(s, ch, &in);
    for (double x = from; x <= now; x += step) {
        int c = fpga_code(&in, fpga_volts(s, src, &in, x));

        if (slope != 1) {
            if (c < (up & 0xff)) {
                armed_up = true;
            } else if (armed_up && c >= up >> 8) {
                return x;
            }
        }
        if (slope != 0) {
            if (c > down >> 8) {
                armed_down = true;
            } else if (armed_down && c <= (down & 0xff)) {
                return x;
            }
        }
    }
    s->mod_at = now - 2 / f;        /* (armed again within a period) */
    return INFINITY;
}

/* EXT (source 2): the first reported edge at or after t that the slope
 * takes (0 rising, 1 falling, 2 either). The input has no level. */
static double fpga_next_ext(HantekDsoFpgaState *s, double t, unsigned slope)
{
    uint32_t n = MIN(s->ext_n, HANTEK_FPGA_EXT_EDGES);
    double best = INFINITY;

    for (uint32_t i = 0; i < n; i++) {
        double te = s->ext_ns[i] * 1e-9;

        if ((slope == 2 || slope == !s->ext_rising[i]) && te >= t) {
            best = MIN(best, te);
        }
    }
    return best;
}

/* first trigger at or after t (seconds), INFINITY if there is none */
static double fpga_next_trigger(HantekDsoFpgaState *s, double t)
{
    unsigned src = (s->wreg[FPGA_W_TRIG] >> 2) & 7;
    unsigned slope = (s->wreg[FPGA_W_TRIG] >> 5) & 3;   /* 2 = either */
    double f, best = INFINITY;
    uint16_t up, down;
    FpgaSource sig;

    if (src == 2) {
        return fpga_next_ext(s, t, slope);
    }
    if (src > 1) {
        return INFINITY;            /* only CH1 and CH2 have a signal */
    }
    fpga_source(s, src, &sig);
    f = sig.hz;
    if (f <= 0) {
        return INFINITY;
    }
    if (sig.mode != HANTEK_GEN_PLAIN) {
        return fpga_mod_trigger(s, src, &sig, t, slope);
    }
    up = s->wreg[FPGA_W_LEVEL + 2 * src];
    down = s->wreg[FPGA_W_LEVEL + 2 * src + 1];
    for (unsigned falling = 0; falling < 2; falling++) {
        double ph;

        if (slope != 2 && slope != falling) {
            continue;
        }
        ph = falling ? fpga_edge_phase(s, src, false, down >> 8, down & 0xff)
                     : fpga_edge_phase(s, src, true, up & 0xff, up >> 8);
        if (ph >= 0) {
            best = MIN(best, (ceil(t * f - ph) + ph) / f);
        }
    }
    return best;
}

/*
 * Captures at normal time bases. 0x7f arms: the pre-trigger part fills
 * (state 1), then the FPGA waits for the trigger (state 2). In auto mode
 * (0x2c bit 0) it triggers by itself after FPGA_AUTO_NS, a force (0x2f
 * bit 7) triggers at once. Once the post-trigger part is in, data ready
 * is set and bit 0 tells whether the trigger was real. Bulk reads then
 * show the signal around that trigger instant. Evaluated lazily, when
 * phoenix reads the status.
 */
#define FPGA_AUTO_NS        (100 * SCALE_MS)

static double fpga_now(void)
{
    return qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) * 1e-9;
}

static double fpga_pre_end(HantekDsoFpgaState *s)
{
    return s->arm_ns * 1e-9 + fpga_part(s, FPGA_W_PRE, FPGA_PRE_SAMPLES);
}

/* the trigger lands on a sample */
static void fpga_set_trigger(HantekDsoFpgaState *s, double t, bool real)
{
    double ts = fpga_ts(s);

    s->trig_s = ceil(t / ts) * ts;
    s->trig_real = real;
}

static void fpga_capture_poll(HantekDsoFpgaState *s)
{
    double now = fpga_now(), pre_end = fpga_pre_end(s), post;

    if (s->cap_done || now < pre_end) {
        return;
    }
    if (isnan(s->trig_s)) {
        double t = fpga_next_trigger(s, pre_end);
        double t_auto = s->wreg[FPGA_W_MODE] & FPGA_MODE_AUTO ?
                        pre_end + FPGA_AUTO_NS * 1e-9 : INFINITY;

        if (t <= now && t <= t_auto) {
            fpga_set_trigger(s, t, true);
        } else if (t_auto <= now) {
            fpga_set_trigger(s, t_auto, false);
        } else {
            return;
        }
    }
    post = fpga_part(s, FPGA_W_POST, FPGA_POST_SAMPLES);
    if (now >= s->trig_s + post) {
        /* the capture stops at 14 (8-byte units), "post" after the
         * trigger; CH1/CH2 bytes interleaved, or one channel */
        unsigned bps = fpga_bytes_per_sample(s);
        int64_t back = bps * lround(post / fpga_ts(s));

        s->cap_done = true;
        s->data_bps = bps;
        s->data_post = back / bps;
        s->data_trig_s = s->trig_s;
        s->data_trig_real = s->trig_real;
        s->data_ts = fpga_ts(s);
        for (unsigned ch = 0; ch < 2; ch++) {
            fpga_input(s, ch, &s->data_in[ch]);
            fpga_source(s, ch, &s->data_src[ch]);
        }
        s->data_trig_addr = ((int64_t)s->rreg[FPGA_R_RING_WP] * 8 - back) %
                            FPGA_RING_BYTES;
        s->data_trig_addr += s->data_trig_addr < 0 ? FPGA_RING_BYTES : 0;
        /* deep memory: the capture ends at 28 (0 unless poked) */
        s->data_trig_deep = ((int64_t)fpga_rreg32(s, FPGA_R_DEEP_END) - back) %
                            FPGA_DEEP_BYTES;
        s->data_trig_deep += s->data_trig_deep < 0 ? FPGA_DEEP_BYTES : 0;
    }
}

static void fpga_arm(HantekDsoFpgaState *s)
{
    fpga_gen_update(s);
    s->arm_ns = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    s->trig_s = NAN;
    s->mod_at = 0;
    s->cap_done = false;
    s->cap_read = false;
    s->n_arms++;
}

static void fpga_force(HantekDsoFpgaState *s)
{
    if (!s->cap_done && isnan(s->trig_s)) {
        fpga_set_trigger(s, MAX(fpga_now(), fpga_pre_end(s)), false);
    }
}

/*
 * What R 0x04/0x06 and R 0x20/0x23 count, in Hz. The model's signals are
 * steady, so it is their frequency, when the signal is at least 10 codes
 * high at the channel's V/div; 0 otherwise.
 * CH2 is the square, or in dut-fc-hz mode the RC's output (the diode
 * load's output is taken as the generator's amplitude).
 */
static double fpga_counter_hz(HantekDsoFpgaState *s, unsigned ch)
{
    FpgaInput in;
    FpgaSource src;
    double vpp;

    if (s->counter_off) {
        return 0;
    }
    fpga_input(s, ch, &in);
    fpga_source(s, ch, &src);
    vpp = src.kind == HANTEK_SIG_SQUARE ? src.amp : 2 * src.amp;
    if (src.kind == HANTEK_SIG_RC) {
        vpp /= hypot(1, src.hz / s->dut_fc_hz);
    }
    return in.per_volt * vpp < 10 ? 0 : src.hz;
}

/* R 0x04, R 0x06: whole periods in the gate (1 s before phoenix sets one) */
static uint32_t fpga_counter(HantekDsoFpgaState *s, unsigned ch)
{
    uint32_t gate = (uint32_t)s->wreg[FPGA_W_GATE + 1] << 16 |
                    s->wreg[FPGA_W_GATE];

    return (uint32_t)(fpga_counter_hz(s, ch) *
                      (gate ? gate : 125000000) / 125e6 + 1e-6);
}

/* R 0x20, R 0x23: the period in 8 ns cycles */
static uint64_t fpga_period(HantekDsoFpgaState *s, unsigned ch)
{
    double f = fpga_counter_hz(s, ch);

    return f > 0 ? (uint64_t)llround(125e6 / f) : 0;
}

/* the k-th of n moments that see all of a source's wave: over a period, a
 * modulated one's over a period of the modulation */
static double fpga_span_at(const FpgaSource *src, unsigned k, unsigned n)
{
    double x = (double)k / n;

    if (src->hz <= 0) {
        return 0;
    }
    if (src->mode == HANTEK_GEN_AM && src->mod_hz > 0) {
        double p = floor(x * src->hz / src->mod_hz);

        return (p + fmod(k * 0.618034, 1.0)) / src->hz;
    }
    return (src->mode == HANTEK_GEN_BURST && src->t0 > 0 ? src->t0 : 0) +
           x / src->hz;
}

/* R 0x08, R 0x09: the highest and lowest code over one period */
static uint16_t fpga_extremes(HantekDsoFpgaState *s, unsigned ch)
{
    unsigned lo = 255, hi = 0;
    FpgaSource src;

    fpga_source(s, ch, &src);
    for (int i = 0; i < 256; i++) {
        unsigned c = fpga_signal(s, ch, fpga_span_at(&src, i, 256), false);

        lo = MIN(lo, c);
        hi = MAX(hi, c);
    }
    return hi << 8 | lo;
}

/*
 * Scan in Normal: the FPGA fills the pre-trigger part and waits for the
 * trigger as ever (states 1 and 2), and the sweep that phoenix draws starts
 * with the trigger. Ready when the part after it is in. Inferred from what
 * phoenix does with the state (0x5b574, mode 2); not looked at on a real
 * scope. False while it waits.
 */
static bool fpga_scan_poll(HantekDsoFpgaState *s)
{
    if ((s->wreg[FPGA_W_MODE] & (FPGA_MODE_SCAN | FPGA_MODE_AUTO)) != FPGA_MODE_SCAN) {
        return true;
    }
    if (isnan(s->trig_s)) {
        double t = fpga_next_trigger(s, fpga_pre_end(s));

        if (t > fpga_now()) {
            return false;
        }
        fpga_set_trigger(s, t, true);
        s->roll_t0 = (t - fpga_part(s, FPGA_W_PRE, 0)) * 1e9;
    }
    return true;
}

static uint16_t fpga_read_reg(HantekDsoFpgaState *s, unsigned reg)
{
    uint16_t v;

    reg %= HANTEK_FPGA_REGS;
    v = s->rreg[reg];
    switch (reg) {
    case FPGA_R_SCRATCH:
        return s->wreg[FPGA_W_SCRATCH];
    case FPGA_R_STATUS:
        /* acquire=off: the "status" value as it is (nothing ever ready) */
        if (!s->acquire) {
            return v;
        }
        v = (v & ~FPGA_ST_COMP_DONE) | (s->comp_done ? FPGA_ST_COMP_DONE : 0);
        if (fpga_ring_mode(s)) {
            if (!fpga_scan_poll(s)) {
                return (v & ~(FPGA_ST_STATE | FPGA_ST_DATA_READY | FPGA_ST_TRIGGERED)) |
                       (fpga_now() < fpga_pre_end(s) ? FPGA_ST_STATE_PRE : FPGA_ST_STATE_WAIT);
            }
            if (!isnan(s->trig_s) && !(s->wreg[FPGA_W_MODE] & FPGA_MODE_AUTO)) {
                bool all = fpga_now() >= s->trig_s + fpga_part(s, FPGA_W_POST, FPGA_POST_SAMPLES);

                return (v & ~(FPGA_ST_STATE | FPGA_ST_DATA_READY)) | FPGA_ST_STATE_RING |
                       FPGA_ST_TRIGGERED | (all ? FPGA_ST_DATA_READY : 0);
            }
            /* scan/roll: data ready, running (no trigger) */
            return (v & ~FPGA_ST_STATE) | FPGA_ST_DATA_READY |
                   FPGA_ST_STATE_RING;
        }
        v &= ~(FPGA_ST_STATE | FPGA_ST_DATA_READY | FPGA_ST_TRIGGERED);
        fpga_capture_poll(s);
        if (s->cap_done) {
            v |= FPGA_ST_DATA_READY;
        } else {
            v |= fpga_now() < fpga_pre_end(s) ? FPGA_ST_STATE_PRE
                                               : FPGA_ST_STATE_WAIT;
        }
        if (s->data_trig_real) {
            v |= FPGA_ST_TRIGGERED;
        }
        return v;
    case FPGA_R_PERIOD1 ... FPGA_R_PERIOD1 + 2:
        return v ? v : fpga_period(s, 0) >> (16 * (reg - FPGA_R_PERIOD1));
    case FPGA_R_PERIOD2 ... FPGA_R_PERIOD2 + 2:
        return v ? v : fpga_period(s, 1) >> (16 * (reg - FPGA_R_PERIOD2));
    case FPGA_R_MINMAX1:
    case FPGA_R_MINMAX2:
        return v || !s->acquire ? v : fpga_extremes(s, reg - FPGA_R_MINMAX1);
    case FPGA_R_RING_WP:
        if (fpga_ring_mode(s)) {
            /* 2 bytes (CH1, CH2) or 1 per sample, in 8-byte units */
            return (fpga_ring_samples(s) * fpga_bytes_per_sample(s) / 8) %
                   (FPGA_RING_BYTES / 8);
        }
        return v;
    default:
        return v;
    }
}

/*
 * Bulk reads of the acquisition memory (A1 A2 A3 A5 A7, see above): the
 * data starts at byte 16 of the frame, test signals, one 8-bit ADC code
 * per byte. With both channels on the memory holds CH1 and CH2 bytes
 * interleaved: phoenix reads a channel at base + channel (run: CH1
 * 0x012080 CH2 0x012081; stop: base & 3 == 2; scan and roll: ring
 * positions), so the address parity picks the channel and address / 2 is
 * the sample. With one channel on, address = sample (fpga_single). The
 * sample period comes from the rate registers (fpga_ts), so the signals
 * keep their frequency at every time base and depth (fpga_signal). A capture ends at 14 (always 0 here) and its
 * trigger sample lies the post-trigger time before that; the other
 * samples are timed from the trigger instant. At slow time bases a ring
 * position is turned back into the time it was taken at, so the signal
 * continues across reads, ring wraps and restarts.
 */
#define FPGA_BULK_DATA      16

#define FPGA_OP_RD_RING     0xa1    /* raw, the 0x14000-byte ring */
#define FPGA_OP_RD_DEEP     0xa2    /* raw, deep memory */
#define FPGA_OP_RD_COMP     0xa3    /* compressed view of deep memory */
#define FPGA_OP_COMP_START  0xa5    /* (no data) start address of the view */
#define FPGA_OP_RD_RCOMP    0xa7    /* compressed view of the ring */
#define FPGA_COMP_PROBES    32      /* points tried in a window < a period */

static bool fpga_is_bulk_read(uint8_t op)
{
    return op == FPGA_OP_RD_RING || op == FPGA_OP_RD_DEEP ||
           op == FPGA_OP_RD_COMP || op == FPGA_OP_COMP_START ||
           op == FPGA_OP_RD_RCOMP;
}

/*
 * The time at which sample n of a memory (ring_bytes long) was taken, from
 * the last capture's trigger sample at byte address trig: the ring holds
 * the ring samples up to the end of the capture, data_post samples after
 * the trigger (the capture was taken with data_bps; a channel switched on
 * since then reads the same instants)
 */
static double fpga_sample_time(HantekDsoFpgaState *s, int64_t ring_bytes,
                               int64_t trig, int64_t n)
{
    int64_t ring = ring_bytes / s->data_bps, post = s->data_post;

    n = post - ((post - (n - trig / s->data_bps)) % ring + ring) % ring;
    return s->data_trig_s + n * (s->data_ts ? s->data_ts : fpga_ts(s));
}

/* the channel a byte address belongs to */
static unsigned fpga_addr_channel(HantekDsoFpgaState *s, uint32_t addr)
{
    int single = fpga_single(s);

    return single < 0 ? addr & 1 : single;
}

/* raw reads: A1 (ring; scan and roll: ring positions) and A2 (deep) */
static uint8_t fpga_sample(HantekDsoFpgaState *s, uint8_t op, uint32_t addr,
                           uint32_t i)
{
    unsigned bps = fpga_bytes_per_sample(s);
    bool deep = op == FPGA_OP_RD_DEEP;
    int64_t bytes = deep ? FPGA_DEEP_BYTES : FPGA_RING_BYTES;
    int64_t ring = bytes / bps;                             /* samples */
    int64_t n = (addr / bps + i) % ring;
    unsigned ch = fpga_addr_channel(s, addr);
    bool ring_mode = !deep && fpga_ring_mode(s);
    double t;

    if (ring_mode) {
        int64_t w = fpga_ring_samples(s);

        n = w - (w % ring + ring - n) % ring;   /* since the restart */
        t = s->roll_t0 * 1e-9 + n * fpga_ts(s);
    } else {
        t = fpga_sample_time(s, bytes, deep ? s->data_trig_deep
                                            : s->data_trig_addr, n);
    }
    return fpga_signal(s, ch, t, !ring_mode);
}

/* a compressed read starts: the signal's codes over one period (a window
 * at least that long holds them all) */
static void fpga_comp_begin(HantekDsoFpgaState *s, unsigned ch)
{
    FpgaSource now;
    const FpgaSource *src = &now;

    fpga_source(s, ch & 1, &now);
    if (s->data_ts) {
        src = &s->data_src[ch & 1];
    }
    s->comp_pair_k = -1;
    s->comp_lo = 255;
    s->comp_hi = 0;
    for (unsigned j = 0; src->hz > 0 && j < 1024; j++) {
        uint8_t c = fpga_signal(s, ch, fpga_span_at(src, j, 1024), true);

        s->comp_lo = MIN(s->comp_lo, c);
        s->comp_hi = MAX(s->comp_hi, c);
    }
}

/* byte i of a compressed view: (min, max) of each window of 0x7d + 1
 * samples from sample "start" on, in the order they come */
static uint8_t fpga_comp_byte(HantekDsoFpgaState *s, uint8_t op,
                              uint32_t start, unsigned ch, uint32_t i)
{
    bool deep = op == FPGA_OP_RD_COMP;
    int64_t bytes = deep ? FPGA_DEEP_BYTES : FPGA_RING_BYTES;
    int64_t trig = deep ? s->data_trig_deep : s->data_trig_addr;
    unsigned bps = fpga_bytes_per_sample(s);
    uint32_t w = (uint32_t)s->wreg[FPGA_W_COMP_WIN] + 1;
    int64_t k = i / 2, n0 = start / bps + k * w;
    double f = s->data_ts ? s->data_src[ch & 1].hz : s->freq_mhz / 1000.0;
    double ts = s->data_ts ? s->data_ts : fpga_ts(s);

    if (s->data_ts && s->data_src[ch & 1].mode != HANTEK_GEN_PLAIN) {
        f = 0;                  /* a modulated wave's windows all differ */
    }
    if (k != s->comp_pair_k) {
        uint8_t lo = 255, hi = 0;
        int64_t ilo = 0, ihi = 0;

        if (f > 0 && w * ts >= 1 / f) {
            lo = s->comp_lo;
            hi = s->comp_hi;
        } else {
            unsigned np = MIN(w, FPGA_COMP_PROBES);

            for (unsigned j = 0; j < np; j++) {
                int64_t n = n0 + (np > 1 ? (int64_t)j * (w - 1) / (np - 1) : 0);
                uint8_t c = fpga_signal(s, ch,
                                        fpga_sample_time(s, bytes, trig, n),
                                        true);

                if (c < lo) {
                    lo = c;
                    ilo = j;
                }
                if (c > hi) {
                    hi = c;
                    ihi = j;
                }
            }
        }
        s->comp_pair[0] = ilo <= ihi ? lo : hi;
        s->comp_pair[1] = ilo <= ihi ? hi : lo;
        s->comp_pair_k = k;
    }
    return s->comp_pair[i & 1];
}

/* one data byte of a bulk read (byte i after the 16-byte header) */
static uint8_t fpga_bulk_byte(HantekDsoFpgaState *s, uint8_t op,
                              uint32_t addr, uint32_t i)
{
    unsigned ch;

    switch (op) {
    case FPGA_OP_RD_RING:
    case FPGA_OP_RD_DEEP:
        return fpga_sample(s, op, addr, i);
    case FPGA_OP_RD_RCOMP:
        ch = fpga_addr_channel(s, addr);
        if (i == 0) {
            fpga_comp_begin(s, ch);
        }
        return fpga_comp_byte(s, op, addr, ch, i);
    case FPGA_OP_RD_COMP:
        if (addr > 1) {
            return ADC_MID;                     /* no CH3/CH4 */
        }
        if (i == 0) {
            fpga_comp_begin(s, addr);
        }
        return fpga_comp_byte(s, op, s->comp_start[addr], addr, i);
    default:
        return 0;
    }
}

static uint32_t fpga_transfer(SSIPeripheral *ss, uint32_t tx)
{
    HantekDsoFpgaState *s = HANTEK_DSO_FPGA(ss);
    uint32_t pos = s->frame_len++;
    const uint8_t *f = s->frame_tx;
    uint8_t rx = 0;

    if (pos < HANTEK_FPGA_LOG_BYTES) {
        s->frame_tx[pos] = tx;
    }
    if (pos >= 2 && f[0] == FPGA_OP_READ &&
        ((f[1] >> 2) == FPGA_R_FREQ1 || (f[1] >> 2) == FPGA_R_FREQ2)) {
        /* one 32-bit value, low byte first, not two registers */
        if (pos == 2) {
            s->rd_wide = fpga_counter(s, (f[1] >> 2) == FPGA_R_FREQ2);
            s->rd_value = s->rd_wide;       /* for the debug log */
        }
        rx = pos - 2 < 4 ? s->rd_wide >> (8 * (pos - 2)) : 0;
    } else if (pos >= 2 && f[0] == FPGA_OP_READ) {
        uint16_t v = fpga_read_reg(s, (f[1] >> 2) + (pos - 2) / 2);
        rx = (pos & 1) ? v >> 8 : v;
        if (pos == 2) {
            s->rd_value = v;                /* for the debug log */
        }
    } else if (pos >= 2 && f[0] == FPGA_OP_TABLE && s->wt_loading) {
        if (pos == 2 && f[1] == 1) {
            s->wt_pos = 0;                  /* the first frame of a table */
        }
        if (s->wt_pos < HANTEK_FPGA_WT_BYTES) {
            s->wt_raw[s->wt_pos++] = tx;
        }
    } else if (pos >= FPGA_BULK_DATA && fpga_is_bulk_read(f[0])) {
        rx = fpga_bulk_byte(s, f[0], (f[1] << 16) | (f[2] << 8) | f[3],
                            pos - FPGA_BULK_DATA);
    }
    return rx;
}

static void fpga_frame_end(HantekDsoFpgaState *s)
{
    const uint8_t *f = s->frame_tx;

    if (fpga_is_bulk_read(f[0]) && s->frame_len > FPGA_BULK_DATA) {
        s->n_bytes += s->frame_len - FPGA_BULK_DATA;
        if (s->cap_done && !s->cap_read) {
            s->cap_read = true;
            s->n_caps++;
        }
    }
    if (f[0] == FPGA_OP_COMP_START && s->frame_len >= 4) {
        uint32_t addr = (f[1] << 16) | (f[2] << 8) | f[3];

        s->comp_start[fpga_addr_channel(s, addr) & 1] = addr;
        s->comp_done = false;
    }
    if (f[0] == FPGA_OP_WRITE && s->frame_len >= 4 && f[1] == FPGA_W_COMP_GO) {
        s->comp_done = true;            /* the model's view is ready at once */
    }
    if (f[0] == FPGA_OP_WRITE && s->frame_len >= 4) {
        /* 0x4c..0x5c: all of the generator's but 0x4f and the table's */
        bool gen = f[1] >= FPGA_W_DDS_MODINC && f[1] <= FPGA_W_DDS_BASE + 1 &&
                   f[1] != FPGA_W_DDS_TABLE;
        bool burst = f[1] == FPGA_W_DDS_MODE && (f[3] & 0x40) &&
                     !(s->wreg[FPGA_W_DDS_MODE] & 0x40);

        /* a capture that ended before this write keeps what it was taken
         * with (it is only looked at here and at a status read) */
        if (s->acquire && !fpga_ring_mode(s) &&
            (gen || f[1] == FPGA_W_AFE || f[1] == FPGA_W_ZERO1 ||
             f[1] == FPGA_W_ZERO2 || f[1] == FPGA_W_DIV ||
             f[1] == FPGA_W_DIV + 1 || f[1] == FPGA_W_DECIM ||
             f[1] == FPGA_W_CHANNELS)) {
            fpga_capture_poll(s);
        }
        if (f[1] == FPGA_W_ZERO1 || f[1] == FPGA_W_ZERO2) {
            fpga_zero_moves(s, f[1] == FPGA_W_ZERO2, (f[2] << 8) | f[3]);
        }
        s->wreg[f[1]] = (f[2] << 8) | f[3];
        if (gen) {
            fpga_gen_update(s);
        }
        if (burst) {
            s->burst_s = fpga_now();
        }
        if (f[1] == FPGA_W_DDS_TABLE && (f[3] & 1)) {
            s->wt_loading = true;
            s->wt_pos = 0;
        } else if (f[1] == FPGA_W_DDS_TABLE && s->wt_loading) {
            s->wt_loading = false;
            fpga_wt_finish(s);
        }
        if (f[1] == FPGA_W_MODE || f[1] == FPGA_W_RESTART) {
            s->roll_t0 = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
        }
        if (f[1] == FPGA_W_RESTART) {
            fpga_arm(s);
        } else if (f[1] == FPGA_W_FORCE && (f[3] & FPGA_FORCE)) {
            fpga_force(s);
        }
    }
}

static int fpga_set_cs(SSIPeripheral *ss, bool level)
{
    HantekDsoFpgaState *s = HANTEK_DSO_FPGA(ss);

    if (level && s->frame_len) {
        s->frames++;
        s->n_beeps += s->frame_tx[0] == 0xa4;
        fpga_frame_end(s);
        if (s->debug) {
            fpga_log_frame(s);
        }
    }
    s->frame_len = 0;
    return 0;
}

static void fpga_cs_aux(void *opaque, int n, int level)
{
    HantekDsoFpgaState *s = opaque;

    if (s->debug >= 2 && s->cs_aux != !!level) {
        qemu_log("dso-fpga: pe7 -> %d\n", !!level);
    }
    s->cs_aux = level;
}

static void fpga_reset(DeviceState *dev)
{
    HantekDsoFpgaState *s = HANTEK_DSO_FPGA(dev);

    memset(s->wreg, 0, sizeof(s->wreg));
    memset(s->rreg, 0, sizeof(s->rreg));
    s->rreg[FPGA_R_STATUS] = FPGA_ST_ADC_PLL | FPGA_ST_FPGA_PLL;
    s->rreg[FPGA_R_VERSION] = FPGA_VERSION;
    s->frame_len = 0;
    s->arm_ns = 0;
    s->trig_s = s->data_trig_s = 0;
    s->trig_real = s->data_trig_real = false;
    s->data_trig_addr = FPGA_RING_BYTES - 2 * FPGA_POST_SAMPLES;
    s->data_trig_deep = FPGA_DEEP_BYTES - 2 * FPGA_POST_SAMPLES;
    s->comp_done = false;
    s->comp_start[0] = s->comp_start[1] = 0;
    s->data_bps = 2;
    s->data_ts = 0;                     /* no capture yet */
    s->gen_on = false;
    s->gen_hz = s->gen_amp = s->gen_off = 0;
    s->burst_s = NAN;
    s->mod_at = 0;
    s->data_post = FPGA_POST_SAMPLES;
    s->cap_done = true;                 /* until phoenix arms */
    s->wt_loading = s->wt_play = false;
    s->wt_pos = s->wt_loads = s->wt_rc_loads = 0;
}

static void fpga_realize(SSIPeripheral *ss, Error **errp)
{
    qdev_init_gpio_in_named(DEVICE(ss), fpga_cs_aux, "pe7", 1);
}

/* "poke": "REG=VALUE" sets a register phoenix reads (0xA0), for experiments */
static void fpga_set_poke(Object *obj, const char *str, Error **errp)
{
    HantekDsoFpgaState *s = HANTEK_DSO_FPGA(obj);
    char *end;
    unsigned long reg, val;

    reg = strtoul(str, &end, 0);
    if (*end != '=' || reg >= HANTEK_FPGA_REGS) {
        error_setg(errp, "poke: expected REG=VALUE, REG < %d",
                   HANTEK_FPGA_REGS);
        return;
    }
    val = strtoul(end + 1, &end, 0);
    if (*end || val > 0xffff) {
        error_setg(errp, "poke: VALUE must be 0..0xffff");
        return;
    }
    s->rreg[reg] = val;
}

static char *fpga_get_poke(Object *obj, Error **errp)
{
    HantekDsoFpgaState *s = HANTEK_DSO_FPGA(obj);
    GString *str = g_string_new(NULL);

    /* what phoenix would read now (computed registers included) */
    for (unsigned i = 0; i < HANTEK_FPGA_REGS; i++) {
        uint16_t rd = fpga_read_reg(s, i);

        if (rd || s->wreg[i]) {
            g_string_append_printf(str, "%s0x%02x: rd 0x%04x wr 0x%04x",
                                   str->len ? ", " : "", i, rd, s->wreg[i]);
        }
    }
    return g_string_free(str, false);
}

/* "wave": the last wave table phoenix loaded, for tests */
static char *fpga_get_wave(Object *obj, Error **errp)
{
    HantekDsoFpgaState *s = HANTEK_DSO_FPGA(obj);
    float mn = 1, mx = -1;

    if (!s->wt_loads) {
        return g_strdup("no table loaded");
    }
    for (unsigned i = 0; i < WT_N; i++) {
        mn = MIN(mn, s->wt[i]);
        mx = MAX(mx, s->wt[i]);
    }
    return g_strdup_printf("table %u (%s endian): %s, %.1f codes rms from a "
                           "sine, min %.4f max %.4f mean %.4f, "
                           "[0] %.4f [1024] %.4f [2048] %.4f [3072] %.4f",
                           s->wt_loads, s->wt_be ? "big" : "little",
                           s->wt_play ? "played" : "a sine (analytic sine kept)",
                           s->wt_resid, mn, mx, s->wt_mean, s->wt[0],
                           s->wt[1024], s->wt[2048], s->wt[3072]);
}

/*
 * "lcr": the LCR meter's circuit. First what is connected: "off", "both"
 * (both channels on the generator), "zero" (both inputs shorted), "gnd" (the
 * part from CH2 to ground) or "top" (from CH1 to CH2); then, with values:
 * rk= the known resistor, r= l= c= in series, rp= cp= across them, probe=
 * 1 or 10, cc= the capacitance of the cable on each channel. Not given: rk
 * 1000, r 0, l 0, c none, rp none, cp 2 pF, probe 1, cc 0.
 * "gnd c=1e-30" is an open circuit, "gnd r=0.02" a short one.
 * "gnd" with one of these has a part that is not linear, for the part tester:
 * vf= a diode to ground (its volts at 1 mA), vr= one the other way round (or
 * a zener's volts), hfe= a transistor's collector with rb= (100000) to its
 * base (below 0: PNP), vth= a MOSFET with its gate on its drain (below 0: P
 * channel), and rp= across it.
 */
static void fpga_set_lcr(Object *obj, const char *str, Error **errp)
{
    HantekDsoFpgaState *s = HANTEK_DSO_FPGA(obj);
    static const char *const modes[] = { "off", "both", "zero", "gnd", "top" };
    g_auto(GStrv) w = g_strsplit(str, " ", 0);
    int mode = -1;

    for (int k = 0; w[0] && k < ARRAY_SIZE(modes); k++) {
        if (!strcmp(w[0], modes[k])) {
            mode = k;
        }
    }
    if (mode < 0) {
        error_setg(errp, "lcr: off, both, zero, gnd or top, then NAME=VALUE");
        return;
    }
    s->lcr_rk = 1000;
    s->lcr_r = s->lcr_l = s->lcr_c = s->lcr_rp = 0;
    s->lcr_cp = 2e-12;
    s->lcr_probe = 1;
    s->lcr_cc = 0;
    s->lcr_vf = s->lcr_vr = s->lcr_hfe = s->lcr_vth = 0;
    s->lcr_rb = 1e5;
    for (int k = 1; w[k]; k++) {
        struct { const char *name; double *v; } n[] = {
            { "rk", &s->lcr_rk }, { "r", &s->lcr_r }, { "l", &s->lcr_l },
            { "c", &s->lcr_c }, { "rp", &s->lcr_rp }, { "cp", &s->lcr_cp },
            { "probe", &s->lcr_probe }, { "cc", &s->lcr_cc },
            { "vf", &s->lcr_vf }, { "vr", &s->lcr_vr },
            { "hfe", &s->lcr_hfe }, { "rb", &s->lcr_rb },
            { "vth", &s->lcr_vth },
        };
        char *eq = strchr(w[k], '=');

        for (int j = 0; eq && j < ARRAY_SIZE(n); j++) {
            if (strlen(n[j].name) == eq - w[k] &&
                !strncmp(w[k], n[j].name, eq - w[k])) {
                *n[j].v = g_ascii_strtod(eq + 1, NULL);
            }
        }
    }
    s->lcr_mode = mode;
}

static char *fpga_get_lcr(Object *obj, Error **errp)
{
    HantekDsoFpgaState *s = HANTEK_DSO_FPGA(obj);

    return g_strdup_printf("mode=%d rk=%g r=%g l=%g c=%g rp=%g cp=%g probe=%g cc=%g; "
                           "generator %s %g Hz %g V peak, offset %g V",
                           s->lcr_mode, s->lcr_rk, s->lcr_r, s->lcr_l, s->lcr_c,
                           s->lcr_rp, s->lcr_cp, s->lcr_probe, s->lcr_cc,
                           s->gen_on ? "on" : "off", s->gen_hz, s->gen_amp,
                           s->gen_off);
}

/* "counters", for benchmarks: read twice, the difference over t_ns is a rate
 * in the guest's own time (also with -icount) */
static char *fpga_get_counters(Object *obj, Error **errp)
{
    HantekDsoFpgaState *s = HANTEK_DSO_FPGA(obj);

    return g_strdup_printf("t_ns=%" PRId64 " started=%u read=%u bytes=%" PRIu64
                           " frames=%" PRIu64 " beeps=%u",
                           qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL),
                           s->n_arms, s->n_caps, s->n_bytes, s->frames, s->n_beeps);
}

static bool fpga_get_acquire(Object *obj, Error **errp)
{
    return HANTEK_DSO_FPGA(obj)->acquire;
}

static void fpga_set_acquire(Object *obj, bool on, Error **errp)
{
    HANTEK_DSO_FPGA(obj)->acquire = on;
}

/* "ext-fall-ns", "ext-rise-ns" (write only): an edge at the EXT trigger
 * input at this QEMU virtual time (ns), from usb-fx2la ext=on */
static void fpga_set_ext_edge(Object *obj, Visitor *v, const char *name,
                              void *opaque, Error **errp)
{
    HantekDsoFpgaState *s = HANTEK_DSO_FPGA(obj);
    int64_t t;
    uint32_t i;

    if (!visit_type_int(v, name, &t, errp)) {
        return;
    }
    i = s->ext_n++ % HANTEK_FPGA_EXT_EDGES;
    s->ext_ns[i] = t;
    s->ext_rising[i] = opaque != NULL;
}

static void fpga_instance_init(Object *obj)
{
    HantekDsoFpgaState *s = HANTEK_DSO_FPGA(obj);

    /* acquire: also at run time (qom-set), so not a qdev property */
    s->acquire = true;
    object_property_add_bool(obj, "acquire", fpga_get_acquire,
                             fpga_set_acquire);
    /* test signal frequency in mHz, e.g. 700 at slow time bases */
    s->freq_mhz = 1000 * 1000;
    object_property_add_uint64_ptr(obj, "freq-millihz", &s->freq_mhz,
                                   OBJ_PROP_FLAG_READWRITE);
    /* test signal levels at the inputs, mV */
    s->sine_mv = 1500;
    object_property_add_uint32_ptr(obj, "sine-mv", &s->sine_mv,
                                   OBJ_PROP_FLAG_READWRITE);
    s->square_mv = 2000;
    object_property_add_uint32_ptr(obj, "square-mv", &s->square_mv,
                                   OBJ_PROP_FLAG_READWRITE);
    object_property_add_uint32_ptr(obj, "counter-off", &s->counter_off,
                                   OBJ_PROP_FLAG_READWRITE);
    /* the property "debug", but while it runs: 1 logs the frames of a moment */
    object_property_add_uint32_ptr(obj, "log", &s->debug,
                                   OBJ_PROP_FLAG_READWRITE);
    /* a device under test on the generator (see the top of this file) */
    object_property_add_uint32_ptr(obj, "dut-fc-hz", &s->dut_fc_hz,
                                   OBJ_PROP_FLAG_READWRITE);
    object_property_add_uint32_ptr(obj, "dut-diode-ohm", &s->dut_diode_ohm,
                                   OBJ_PROP_FLAG_READWRITE);
    s->dds_lsb_per_vpp = 244;
    object_property_add_uint32_ptr(obj, "dds-lsb-per-vpp", &s->dds_lsb_per_vpp,
                                   OBJ_PROP_FLAG_READWRITE);
    s->dds_lsb_per_v = 1000000;
    object_property_add_uint32_ptr(obj, "dds-lsb-per-v", &s->dds_lsb_per_v,
                                   OBJ_PROP_FLAG_READWRITE);
    /* a cable from the generator to an input: 0 none, 1 CH1, 2 CH2 */
    object_property_add_uint32_ptr(obj, "gen-to", &s->gen_to,
                                   OBJ_PROP_FLAG_READWRITE);
    object_property_add_uint32_ptr(obj, "noise-mlsb", &s->noise_mlsb,
                                   OBJ_PROP_FLAG_READWRITE);

    /* for experiments: qom-set /machine/fpga status 0x... */
    object_property_add_uint16_ptr(obj, "status", &s->rreg[FPGA_R_STATUS],
                                   OBJ_PROP_FLAG_READWRITE);
    object_property_add_str(obj, "poke", fpga_get_poke, fpga_set_poke);
    object_property_add_str(obj, "wave", fpga_get_wave, NULL);
    object_property_add_str(obj, "lcr", fpga_get_lcr, fpga_set_lcr);
    object_property_add_str(obj, "air", fpga_get_air, fpga_set_air);
    object_property_add_uint32_ptr(obj, "chan-err", &s->chan_err,
                                   OBJ_PROP_FLAG_READWRITE);
    object_property_add_str(obj, "counters", fpga_get_counters, NULL);
    object_property_add(obj, "ext-fall-ns", "int", NULL, fpga_set_ext_edge,
                        NULL, NULL);
    object_property_add(obj, "ext-rise-ns", "int", NULL, fpga_set_ext_edge,
                        NULL, (void *)1);
}

static const Property fpga_props[] = {
    DEFINE_PROP_UINT32("debug", HantekDsoFpgaState, debug, 0),
};

static void fpga_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    SSIPeripheralClass *k = SSI_PERIPHERAL_CLASS(klass);

    k->realize = fpga_realize;
    k->transfer = fpga_transfer;
    k->set_cs = fpga_set_cs;
    k->cs_polarity = SSI_CS_LOW;
    device_class_set_legacy_reset(dc, fpga_reset);
    device_class_set_props(dc, fpga_props);
    dc->desc = "Hantek DSO acquisition FPGA, run-time port";
    dc->user_creatable = false;
}

static const TypeInfo hantek_dso_fpga_types[] = {
    {
        .name          = TYPE_HANTEK_DSO_FPGA_CFG,
        .parent        = TYPE_SSI_PERIPHERAL,
        .instance_size = sizeof(HantekDsoFpgaCfgState),
        .class_init    = fpga_cfg_class_init,
    }, {
        .name          = TYPE_HANTEK_DSO_FPGA,
        .parent        = TYPE_SSI_PERIPHERAL,
        .instance_size = sizeof(HantekDsoFpgaState),
        .instance_init = fpga_instance_init,
        .class_init    = fpga_class_init,
    },
};

DEFINE_TYPES(hantek_dso_fpga_types)
