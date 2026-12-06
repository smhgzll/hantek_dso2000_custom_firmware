/*
 * Allwinner suniv (F1C100s/F1C200s) clock control unit and port controller
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_MISC_ALLWINNER_SUNIV_CCU_H
#define HW_MISC_ALLWINNER_SUNIV_CCU_H

#include "hw/core/sysbus.h"
#include "qom/object.h"

#define AW_SUNIV_CCU_IOSIZE     0x400
#define AW_SUNIV_CCU_REGS_NUM   (AW_SUNIV_CCU_IOSIZE / 4)

#define TYPE_AW_SUNIV_CCU "allwinner-suniv-ccu"
OBJECT_DECLARE_SIMPLE_TYPE(AwSunivCcuState, AW_SUNIV_CCU)

struct AwSunivCcuState {
    SysBusDevice parent_obj;
    MemoryRegion iomem;
    uint32_t regs[AW_SUNIV_CCU_REGS_NUM];
};

/*
 * Port controller (PIO): 6 banks (A..F) of 0x24 bytes plus external
 * interrupt registers from 0x200. Registers read back what was written;
 * the DATA register of a bank additionally reflects input pins that a
 * board model drives through the "in" GPIO lines (32 per bank).
 * Ports D, E and F can interrupt (pin function 6): one sysbus irq each.
 */
#define AW_SUNIV_PIO_IOSIZE     0x400
#define AW_SUNIV_PIO_REGS_NUM   (AW_SUNIV_PIO_IOSIZE / 4)
#define AW_SUNIV_PIO_BANKS      6
#define AW_SUNIV_PIO_EINT_BANKS 3       /* PD, PE, PF */

#define TYPE_AW_SUNIV_PIO "allwinner-suniv-pio"
OBJECT_DECLARE_SIMPLE_TYPE(AwSunivPioState, AW_SUNIV_PIO)

struct AwSunivPioState {
    SysBusDevice parent_obj;
    MemoryRegion iomem;
    uint32_t regs[AW_SUNIV_PIO_REGS_NUM];
    uint32_t input[AW_SUNIV_PIO_BANKS];     /* externally driven levels */
    uint32_t input_valid[AW_SUNIV_PIO_BANKS];
    qemu_irq out[AW_SUNIV_PIO_BANKS * 32];  /* output level of each pin */
    qemu_irq eint[AW_SUNIV_PIO_EINT_BANKS];
};

#endif
