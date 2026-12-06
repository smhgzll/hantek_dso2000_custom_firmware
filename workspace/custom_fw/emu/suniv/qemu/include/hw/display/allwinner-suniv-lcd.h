/*
 * Allwinner suniv display: display engine backend (DEBE) + LCD timing
 * controller (TCON)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_DISPLAY_ALLWINNER_SUNIV_LCD_H
#define HW_DISPLAY_ALLWINNER_SUNIV_LCD_H

#include "hw/core/sysbus.h"
#include "qom/object.h"

#define AW_SUNIV_TCON_IOSIZE    0x1000
#define AW_SUNIV_DEBE_IOSIZE    0x10000

#define TYPE_AW_SUNIV_LCD "allwinner-suniv-lcd"
OBJECT_DECLARE_SIMPLE_TYPE(AwSunivLcdState, AW_SUNIV_LCD)

struct AwSunivLcdState {
    SysBusDevice parent_obj;

    MemoryRegion tcon_iomem;
    MemoryRegion debe_iomem;
    qemu_irq irq;
    QEMUTimer *vblank_timer;
    QemuConsole *con;

    uint32_t tcon[AW_SUNIV_TCON_IOSIZE / 4];
    uint32_t debe[AW_SUNIV_DEBE_IOSIZE / 4];
    uint32_t width;
    uint32_t height;
    uint64_t dram_base;     /* CPU address of DRAM offset 0 on the DE bus */
    bool rb_swap;           /* panel wired with red and blue swapped (board) */
};

#endif
