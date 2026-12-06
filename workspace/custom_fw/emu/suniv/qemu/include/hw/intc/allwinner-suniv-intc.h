/*
 * Allwinner suniv (F1C100s/F1C200s) interrupt controller
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_INTC_ALLWINNER_SUNIV_INTC_H
#define HW_INTC_ALLWINNER_SUNIV_INTC_H

#include "hw/core/sysbus.h"
#include "qom/object.h"

#define TYPE_AW_SUNIV_INTC "allwinner-suniv-intc"
OBJECT_DECLARE_SIMPLE_TYPE(AwSunivIntcState, AW_SUNIV_INTC)

#define AW_SUNIV_INTC_NR_IRQ    64
#define AW_SUNIV_INTC_NR_BANK   2
/* Linux clears a third bank at init; keep room so those writes land */
#define AW_SUNIV_INTC_REG_BANKS 3

struct AwSunivIntcState {
    /*< private >*/
    SysBusDevice parent_obj;

    /*< public >*/
    MemoryRegion iomem;
    qemu_irq parent_irq;
    qemu_irq parent_fiq;

    uint32_t base_addr;
    uint32_t protect;
    uint32_t nmi_ctrl;
    uint32_t line[AW_SUNIV_INTC_REG_BANKS];    /* input line levels */
    uint32_t enable[AW_SUNIV_INTC_REG_BANKS];
    uint32_t mask[AW_SUNIV_INTC_REG_BANKS];
    uint32_t resp[AW_SUNIV_INTC_REG_BANKS];
    uint32_t force[AW_SUNIV_INTC_REG_BANKS];   /* fast forcing */
    uint32_t prio[4];
    uint32_t vector;
};

#endif
