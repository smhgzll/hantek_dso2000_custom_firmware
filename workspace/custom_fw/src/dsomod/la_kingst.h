/* la_kingst.h - the Kingst LA1010 logic analyzer's protocol, the parts that
 * need no USB: model from the EEPROM bytes, the FPGA's register contents,
 * and the sample stream's layout. la.c talks to the device with them;
 * tests/la/kingst_test.c checks them on a PC.
 *
 * EXPERIMENTAL, not tried on a real analyzer. What is here are facts about
 * the device as libsigrok's kingst-la2016 driver documents them (sigrok
 * lists the LA1010 as untested there too); the code is our own.
 *
 * The device (USB 77a1:01a2, a Cypress FX2 in front of an FPGA):
 *   1. It comes up without firmware. Kingst's FX2 firmware
 *      (kingst-la-01a2.fw) goes into its RAM over vendor request 0xA0,
 *      like any FX2. It comes back with iProduct = 2.
 *   2. EEPROM bytes 8..15 (request 0xA2) name the model: a "magic" byte,
 *      kept twice, each with its complement.
 *   3. The FPGA file (kingst-<stem>-fpga.bitstream) goes to bulk endpoint
 *      0x02 after request 0x50 with its length, zero-padded to 4 KB; 0x50
 *      read back must give 0, then 0x10 (value 1) starts the FPGA.
 *   4. FPGA registers: request 0x20, wValue = register, through the FX2.
 *      Most are write-only and cannot be read back.
 *   5. The LA1010 has no sample memory: it streams. Bulk endpoint 0x86
 *      carries, for each 16 samples, one 16-bit word per enabled channel
 *      (bit k = sample k), the channels in rising order.
 * The files come with Kingst's software (KingstVIS); sigrok's
 * sigrok-fwextract-kingst-la2016 takes them out. dsomod cannot ship them.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef LA_KINGST_H
#define LA_KINGST_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define KINGST_VID          0x77a1
#define KINGST_PID          0x01a2
#define KINGST_IPRODUCT     2               /* Kingst's firmware runs */
#define KINGST_FW_FILE      "kingst-la-01a2.fw"
#define KINGST_EP_BITSTREAM 0x02
#define KINGST_EP_DATA      0x86
#define KINGST_PAD          4096            /* the FPGA file goes in 4 KB blocks */

/* vendor requests (the FX2 firmware's) */
#define KR_FPGA_ENABLE      0x10
#define KR_FPGA_SPI         0x20
#define KR_BULK_START       0x30
#define KR_BULK_RESET       0x38
#define KR_FPGA_INIT        0x50
#define KR_EEPROM           0xa2

/* FPGA registers */
#define KREG_RUN            0x00            /* read: state (u16), write: 3 run, 0 halt */
#define KREG_PWM_EN         0x02
#define KREG_CAPT_MODE      0x03            /* 1: stream to USB */
#define KREG_SAMPLING       0x10            /* 16 bytes, kingst_sampling() */
#define KREG_TRIGGER        0x20            /* 16 bytes, kingst_channels() */
#define KREG_THRESHOLD      0x68            /* 4 bytes, kingst_threshold() */
#define KRUN_HALT           0x00
#define KRUN_RUN            0x03

#define KINGST_THR_MIN      0.4             /* volts, as sigrok offers */
#define KINGST_THR_MAX      4.0
#define KINGST_THR_DEFAULT  1.4
#define KINGST_SAMPLES_MAX  10000000000ULL  /* "no limit" for the hardware */

typedef struct {
    uint8_t magic, magic2;                  /* magic2 0: any */
    const char *name, *stem;                /* stem: kingst-<stem>-fpga.bitstream */
    uint32_t max_rate, base_clock;          /* Hz; rate = base_clock / divider */
    int stream_only;                        /* no sample memory: the LA1010 */
} kingst_model_t;

/* sigrok's table, by EEPROM magic; dsomod drives only the stream_only ones */
static const kingst_model_t kingst_models[] = {
    { 0x02, 0x01, "LA2016", "la2016a1", 200000000, 200000000, 0 },
    { 0x02, 0x00, "LA2016", "la2016",   200000000, 200000000, 0 },
    { 0x03, 0x01, "LA1016", "la1016a1", 100000000, 100000000, 0 },
    { 0x03, 0x00, "LA1016", "la1016",   100000000, 100000000, 0 },
    { 0x04, 0x00, "LA1010", "la1010a0", 100000000, 800000000, 1 },
    { 0x05, 0x00, "LA5016", "la5016a1", 500000000, 800000000, 0 },
    { 0x06, 0x00, "LA5032", "la5032a0", 500000000, 800000000, 0 },
    { 0x07, 0x00, "LA1010", "la1010a1", 100000000, 800000000, 1 },
    { 0x08, 0x00, "LA2016", "la2016a1", 200000000, 200000000, 0 },
    { 0x09, 0x00, "LA1016", "la1016a1", 100000000, 100000000, 0 },
    { 0x0a, 0x00, "LA1010", "la1010a2", 100000000, 800000000, 1 },
    { 0x0b, 0x10, "LA2016", "la2016a2", 200000000, 200000000, 0 },
    { 0x0c, 0x10, "LA5016", "la5016a2", 500000000, 800000000, 0 },
    { 0x0c, 0x00, "LA5016", "la5016a2", 500000000, 800000000, 0 },
    { 0x41, 0x00, "LA5016", "la5016a1", 500000000, 800000000, 0 },
};

/* EEPROM bytes 8..15: magic, ~magic, magic2, ~magic2, then a second copy.
 * *magic: the byte found (0: none); NULL: not in the table */
static inline const kingst_model_t *kingst_model(const uint8_t e[8], uint8_t *magic)
{
    uint8_t m = 0, m2 = 0;
    if ((e[0] ^ e[1]) == 0xff && (e[2] ^ e[3]) == 0xff) m = e[0], m2 = e[2];
    else if ((e[4] ^ e[5]) == 0xff && (e[6] ^ e[7]) == 0xff) m = e[4], m2 = e[6];
    else if ((e[0] ^ e[1]) == 0xff) m = e[0];
    else if ((e[4] ^ e[5]) == 0xff) m = e[4];
    if (magic) *magic = m;
    if (!m) return NULL;
    for (size_t i = 0; i < sizeof kingst_models / sizeof kingst_models[0]; i++) {
        const kingst_model_t *k = &kingst_models[i];
        if (k->magic == m && (!k->magic2 || k->magic2 == m2)) return k;
    }
    return NULL;
}

/* the FPGA is configured already: 0x50 reads 0, the run state is 0 or
 * 0x85eX with the idle pattern, the PWM outputs are off */
static inline int kingst_fpga_ready(uint8_t init_rsp, uint16_t run, uint8_t pwm_en)
{
    if (init_rsp != 0) return 0;
    if (run && ((run & 3) != 1 || (run & ~0xfu) != 0x85e0)) return 0;
    return (pwm_en & 3) == 0;
}

/* divider for rate, 0: not possible */
static inline unsigned kingst_divider(const kingst_model_t *k, uint32_t rate)
{
    if (!rate || rate > k->max_rate || k->base_clock % rate) return 0;
    uint32_t d = k->base_clock / rate;
    return d >= 1 && d <= 65535 ? d : 0;
}

/* the input threshold: two PWM outputs (100 kHz) bias the inputs against
 * the FPGA pins' own threshold; duty values from the LA2016's schematic */
static inline void kingst_threshold(double v, uint8_t out[4])
{
    int r56, r79;
    if (v > KINGST_THR_MAX) v = KINGST_THR_MAX;
    if (v < -KINGST_THR_MAX) v = -KINGST_THR_MAX;
    if (v >= 2.9) r79 = 0, r56 = (int)(302 * v - 363);
    else if (v > -0.4) r79 = 0x00f2, r56 = (int)(302 * v + 121);
    else r79 = 0x02d7, r56 = (int)(302 * v + 1090);
    if (r56 < 10) r56 = 10;
    if (r56 > 1100) r56 = 1100;
    out[0] = (uint8_t)r56; out[1] = (uint8_t)(r56 >> 8);
    out[2] = (uint8_t)r79; out[3] = (uint8_t)(r79 >> 8);
}

/* KREG_SAMPLING: samples (40 bits), pre-trigger samples (40 bits),
 * pre-trigger memory / 256 (24 bits), divider (16 bits), 0 */
static inline void kingst_sampling(uint64_t samples, unsigned divider, uint8_t out[16])
{
    uint64_t pre_mem = 0x100;               /* no memory: the smallest value */
    for (int i = 0; i < 5; i++) out[i] = (uint8_t)(samples >> (8 * i));
    for (int i = 0; i < 5; i++) out[5 + i] = 0;
    for (int i = 0; i < 3; i++) out[10 + i] = (uint8_t)((pre_mem >> 8) >> (8 * i));
    out[13] = (uint8_t)divider; out[14] = (uint8_t)(divider >> 8);
    out[15] = 0;
}

/* KREG_TRIGGER: enabled channels, then trigger channels, level, high or
 * falling (u32 each). The LA1010 has no hardware trigger: all 0 */
static inline void kingst_channels(uint32_t mask, uint8_t out[16])
{
    memset(out, 0, 16);
    for (int i = 0; i < 4; i++) out[i] = (uint8_t)(mask >> (8 * i));
}

/* the stream with channels D0..D7 enabled -> one byte a sample (bit c = Dc):
 * each 16 bytes are 8 words, word c holding D c's 16 samples. A group may
 * be split between transfers; *part / *npart keep its first bytes. out
 * gets as many bytes as whole groups came (never more than in + 15) */
typedef struct { uint8_t part[16]; unsigned npart; } kingst_unpack_t;

static inline size_t kingst_unpack8(kingst_unpack_t *st, const uint8_t *in, size_t len, uint8_t *out)
{
    size_t o = 0;
    while (len) {
        size_t take = 16 - st->npart;
        if (take > len) take = len;
        memcpy(st->part + st->npart, in, take);
        st->npart += (unsigned)take;
        in += take;
        len -= take;
        if (st->npart < 16) break;
        st->npart = 0;
        uint16_t w[8];
        for (int c = 0; c < 8; c++) w[c] = (uint16_t)(st->part[2 * c] | st->part[2 * c + 1] << 8);
        for (int k = 0; k < 16; k++) {
            uint8_t s = 0;
            for (int c = 0; c < 8; c++) s |= (uint8_t)(((w[c] >> k) & 1) << c);
            out[o++] = s;
        }
    }
    return o;
}

#endif
