/*
 * Hantek DSO2C10/DSO2D10 acquisition FPGA (Gowin GW2A-18) on SPI1:
 *   CS1  configuration port (Gowin SSPI: tn652 driver, cfg_fpga)
 *   CS0  run-time register port (phoenix through /dev/spidev1.0)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_MISC_HANTEK_DSO_FPGA_H
#define HW_MISC_HANTEK_DSO_FPGA_H

#include "hw/ssi/ssi.h"
#include "qom/object.h"

#define TYPE_HANTEK_DSO_FPGA_CFG "hantek-dso-fpga-cfg"
OBJECT_DECLARE_SIMPLE_TYPE(HantekDsoFpgaCfgState, HANTEK_DSO_FPGA_CFG)

#define TYPE_HANTEK_DSO_FPGA "hantek-dso-fpga"
OBJECT_DECLARE_SIMPLE_TYPE(HantekDsoFpgaState, HANTEK_DSO_FPGA)

#define HANTEK_FPGA_IDCODE      0x0000081b      /* GW2A(R)-18 */
#define HANTEK_FPGA_LOG_BYTES   48              /* bytes of a frame shown */

struct HantekDsoFpgaCfgState {
    SSIPeripheral parent_obj;

    qemu_irq done;              /* CONF_DONE -> PE6 */
    bool nconfig;               /* nCONFIG (RECONFIG_N) from PE5 */
    bool configured;
    bool enabled;               /* after 0x15 ENABLE CONFIG */
    bool writing;               /* after 0x3B WRITE SRAM: frames = bitstream */
    bool id_next;               /* last frame was 0x11 READ ID */
    uint8_t cmd;                /* first byte of the current frame */
    uint32_t frame_len, frame_pos;
    uint32_t bits_len;          /* bitstream bytes received */
    uint32_t sync;              /* last 4 bitstream bytes, looking for A5C3 */
    bool sync_seen;
    uint8_t id[4];
    uint32_t debug;
};

#define HANTEK_FPGA_REGS        256
#define HANTEK_FPGA_WT_BYTES    8192            /* generator table: 4096 codes */
#define HANTEK_FPGA_WT_LEN      4096            /* one period */
#define HANTEK_FPGA_EXT_EDGES   16              /* EXT input edges kept */

/* a channel's front end, from the registers phoenix writes */
typedef struct HantekFpgaInput {
    double zero;                    /* code at 0 V */
    double per_volt;                /* codes per volt, 0 when grounded */
    bool ac;                        /* DC level removed */
} HantekFpgaInput;

/* what is on a channel's input */
typedef struct HantekFpgaSource {
    enum { HANTEK_SIG_SINE, HANTEK_SIG_SQUARE, HANTEK_SIG_GEN, HANTEK_SIG_RC,
           HANTEK_SIG_DIODE, HANTEK_SIG_LCR, HANTEK_SIG_PART } kind;
    double hz;
    double amp;                     /* volts: half the peak to peak; the square's high level */
    double off;                     /* volts, the generator's offset */
    double ph;                      /* HANTEK_SIG_LCR: the sine's phase, radians */
    /* the generator's run mode (W 0x51 bits 0-2, fpga_gen_mode) */
    enum { HANTEK_GEN_PLAIN, HANTEK_GEN_AM, HANTEK_GEN_FM,
           HANTEK_GEN_BURST } mode;
    double mod_hz, mod_base, mod_dev;   /* the gain is base + dev * modulation */
    double t0, t1;                  /* the burst: from, to (seconds) */
} HantekFpgaSource;

struct HantekDsoFpgaState {
    SSIPeripheral parent_obj;

    bool cs_aux;                /* PE7 (gpio135), driven by phoenix */
    uint32_t frame_len;
    uint8_t frame_tx[HANTEK_FPGA_LOG_BYTES];
    uint64_t frames;
    uint32_t n_arms;            /* captures started (W 0x7f), for benchmarks */
    uint32_t n_caps;            /* finished captures phoenix read data of */
    uint32_t n_beeps;     /* frames A4 00 00: the buzzer */
    uint64_t n_bytes;           /* sample bytes read */
    bool cap_read;              /* the last capture is counted in n_caps */
    uint16_t wreg[HANTEK_FPGA_REGS];    /* written with 0xA8 */
    uint16_t rreg[HANTEK_FPGA_REGS];    /* read with 0xA0 */
    bool acquire;                       /* report captures as ready */
    uint64_t freq_mhz;                  /* test signal, millihertz */
    uint32_t sine_mv;                   /* CH1 sine amplitude, mV */
    uint32_t square_mv;                 /* CH2 square high level, mV */
    uint32_t dut_fc_hz;                 /* != 0: CH1 = generator, CH2 = RC low-pass */
    uint32_t dut_diode_ohm;             /* != 0 (with dut_fc_hz): CH2 = a resistor's
                                         * voltage, in series with a diode (curve tracer) */
    /* "lcr": a part in the LCR meter's circuit (fpga_lcr) */
    enum { HANTEK_LCR_OFF, HANTEK_LCR_BOTH, HANTEK_LCR_ZERO, HANTEK_LCR_GND,
           HANTEK_LCR_TOP } lcr_mode;
    double lcr_rk, lcr_r, lcr_l, lcr_c, lcr_rp, lcr_cp, lcr_probe, lcr_cc;
    double lcr_vf, lcr_vr, lcr_hfe, lcr_rb, lcr_vth;        /* a part that is not linear */
#define NL_N 512
    double nl_wt[NL_N], nl_mean, nl_key;                    /* CH2 over a period of it */
    uint32_t chan_err;                  /* "chan-err": 1 = the channels are not perfect */
    uint32_t dds_lsb_per_vpp;           /* generator amplitude register per Vpp */
    uint32_t dds_lsb_per_v;             /* generator offset register per volt */
    uint32_t gen_to;                    /* "gen-to": 1, 2: a cable from the generator to CH1, CH2 */
    bool gen_on;                        /* the generator now: its output, Hz, V, V */
    double gen_hz, gen_amp, gen_off;
    double burst_s;                     /* the last burst by hand (W 0x51 bit 6), NAN: none */
    double mod_at;                      /* trigger search on a modulated signal: done up to */
    uint32_t noise_mlsb;                /* "noise-mlsb": ADC noise, rms, 1/1000 code */
    struct { int kind; double hz, v; } air[16];     /* "air": radio stations at CH1 */
    unsigned air_n;
    uint8_t *air_rds;                   /* an FM station's RDS, differentially coded */
    uint16_t rd_value;                  /* first register of the read */
    uint32_t rd_wide;                   /* R 0x04/0x06: the 32-bit counter read */
    uint32_t counter_off;               /* "counter-off": R 0x04/0x06 read 0 */
    int64_t roll_t0;                    /* slow time bases: ring restart */
    /* normal time bases: the capture in progress, see fpga_capture_poll */
    int64_t arm_ns;                     /* 0x7f written */
    double trig_s;                      /* trigger instant, NAN: waiting */
    bool trig_real;                     /* trigger, not auto or force */
    bool cap_done;
    double data_trig_s;                 /* the last finished capture */
    double data_ts;                     /* its sample period, and the front end */
    HantekFpgaInput data_in[2];         /* and the signals it was taken with */
    HantekFpgaSource data_src[2];
    bool data_trig_real;
    int32_t data_trig_addr;             /* its trigger sample's address */
    uint32_t data_bps;                  /* its bytes per sample: 2, 1 */
    int32_t data_trig_deep;             /* the same in deep memory */
    int64_t data_post;                  /* its samples after the trigger */
    /* compressed views (A7; A5 + 0x7e + A3), see fpga_comp_byte */
    uint32_t comp_start[2];             /* A5 address per channel */
    bool comp_done;                     /* 13 bit 5 */
    int64_t comp_pair_k;                /* the (min, max) pair in comp_pair */
    uint8_t comp_pair[2];
    uint8_t comp_lo, comp_hi;           /* the codes over one period */
    /* the generator's wave table (0x56 = 1, 0xA9 frames, 0x56 = 0) */
    bool wt_loading;
    uint32_t wt_pos;                    /* bytes received */
    uint32_t wt_loads;                  /* tables taken */
    uint8_t wt_raw[HANTEK_FPGA_WT_BYTES];
    bool wt_play;                       /* not a sine: CH1 plays it */
    bool wt_be;                         /* its codes are big endian */
    double wt_resid;                    /* rms difference from a sine, codes */
    float wt[HANTEK_FPGA_WT_LEN];       /* one period, -1..1 */
    float wt_mean;
    float wt_car[HANTEK_FPGA_WT_LEN / 2];   /* the same 4096 points as two tables, */
    float wt_mod[HANTEK_FPGA_WT_LEN / 2];   /* carrier and modulation, */
    double wt_int[HANTEK_FPGA_WT_LEN / 2 + 1];  /* and the modulation's integral */
    float wt_rc[HANTEK_FPGA_WT_LEN];    /* the same through the RC low-pass */
    uint64_t wt_rc_mhz;                 /* what wt_rc is for */
    uint32_t wt_rc_fc, wt_rc_loads;
    /* the EXT trigger input: edges another device reported (usb-fx2la
     * ext=on: the analyzer's PA1), QEMU virtual time, the last ones */
    int64_t ext_ns[HANTEK_FPGA_EXT_EDGES];
    bool ext_rising[HANTEK_FPGA_EXT_EDGES];
    uint32_t ext_n;                     /* edges so far; slot ext_n % EXT_EDGES */
    uint32_t debug;
};

#endif
