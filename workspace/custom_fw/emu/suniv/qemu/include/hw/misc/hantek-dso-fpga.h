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

struct HantekDsoFpgaState {
    SSIPeripheral parent_obj;

    bool cs_aux;                /* PE7 (gpio135), driven by phoenix */
    uint32_t frame_len;
    uint8_t frame_tx[HANTEK_FPGA_LOG_BYTES];
    uint64_t frames;
    uint16_t wreg[HANTEK_FPGA_REGS];    /* written with 0xA8 */
    uint16_t rreg[HANTEK_FPGA_REGS];    /* read with 0xA0 */
    bool acquire;                       /* report captures as ready */
    uint32_t freq_mhz;                  /* test signal, millihertz */
    uint32_t sine_mv;                   /* CH1 sine amplitude, mV */
    uint32_t square_mv;                 /* CH2 square high level, mV */
    uint32_t dut_fc_hz;                 /* != 0: CH1 = generator, CH2 = RC low-pass */
    uint32_t dds_lsb_per_vpp;           /* generator amplitude register per Vpp */
    uint16_t rd_value;                  /* first register of the read */
    int64_t roll_t0;                    /* slow time bases: ring restart */
    /* normal time bases: the capture in progress, see fpga_capture_poll */
    int64_t arm_ns;                     /* 0x7f written */
    double trig_s;                      /* trigger instant, NAN: waiting */
    bool trig_real;                     /* trigger, not auto or force */
    bool cap_done;
    double data_trig_s;                 /* the last finished capture */
    bool data_trig_real;
    int32_t data_trig_addr;             /* its trigger sample's address */
    uint32_t data_bps;                  /* its bytes per sample: 2, 1 */
    uint32_t debug;
};

#endif
