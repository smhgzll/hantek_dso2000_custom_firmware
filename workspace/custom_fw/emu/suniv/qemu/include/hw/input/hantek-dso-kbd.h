/*
 * Hantek DSO2x1x front panel controller (MSP430 on I2C, address 0x37)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_INPUT_HANTEK_DSO_KBD_H
#define HW_INPUT_HANTEK_DSO_KBD_H

#include "hw/i2c/i2c.h"
#include "qom/object.h"

#define TYPE_HANTEK_DSO_KBD "hantek-dso-kbd"
OBJECT_DECLARE_SIMPLE_TYPE(HantekDsoKbdState, HANTEK_DSO_KBD)

#define DSO_KBD_FIFO    256     /* key codes waiting for the driver */
#define DSO_KBD_QUEUE   512     /* timed codes from the "key" property */
#define DSO_KBD_READ    128     /* bytes the driver reads per interrupt */
#define DSO_KBD_KEYS    36

struct HantekDsoKbdState {
    I2CSlave parent_obj;

    qemu_irq irq;
    QEMUTimer *timer;
    struct QemuInputHandlerState *hs;

    uint8_t fifo[DSO_KBD_FIFO];
    uint32_t fifo_head, fifo_count;

    uint8_t q_code[DSO_KBD_QUEUE];
    int64_t q_when[DSO_KBD_QUEUE];
    uint32_t q_head, q_count;
    int64_t q_free;             /* when the scripted sequence ends */

    uint8_t rd[DSO_KBD_READ];
    uint32_t rd_pos;
    uint8_t wr[8];
    uint32_t wr_len;
    bool sending;
    bool did_recv;

    uint8_t leds;
    bool held[DSO_KBD_KEYS];
    char *last;
};

#endif
