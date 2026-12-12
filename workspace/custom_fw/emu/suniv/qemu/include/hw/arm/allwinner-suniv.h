/*
 * Allwinner suniv family SoC (F1C100s / F1C200s, ARM926EJ-S)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_ARM_ALLWINNER_SUNIV_H
#define HW_ARM_ALLWINNER_SUNIV_H

#include "qemu/units.h"
#include "hw/intc/allwinner-suniv-intc.h"
#include "hw/misc/allwinner-suniv-ccu.h"
#include "hw/ssi/allwinner-sun6i-spi.h"
#include "hw/timer/allwinner-a10-pit.h"
#include "hw/watchdog/allwinner-wdt.h"
#include "hw/i2c/allwinner-i2c.h"
#include "hw/display/allwinner-suniv-lcd.h"
#include "hw/usb/allwinner-suniv-musb.h"
#include "target/arm/cpu.h"
#include "qom/object.h"

#define AW_SUNIV_SRAM_A_BASE    0x00000000
#define AW_SUNIV_SRAM_A_SIZE    (40 * KiB)
#define AW_SUNIV_SRAM_D_BASE    0x00010000
#define AW_SUNIV_SRAM_D_SIZE    (4 * KiB)
#define AW_SUNIV_SPI0_BASE      0x01c05000
#define AW_SUNIV_SPI1_BASE      0x01c06000
#define AW_SUNIV_TCON_BASE      0x01c0c000
#define AW_SUNIV_USB_BASE       0x01c13000
#define AW_SUNIV_USBPHY_BASE    0x01c13400
#define AW_SUNIV_CCU_BASE       0x01c20000
#define AW_SUNIV_INTC_BASE      0x01c20400
#define AW_SUNIV_PIO_BASE       0x01c20800
#define AW_SUNIV_TIMER_BASE     0x01c20c00
#define AW_SUNIV_WDT_BASE       0x01c20ca0
#define AW_SUNIV_UART0_BASE     0x01c25000
#define AW_SUNIV_TWI0_BASE      0x01c27000
#define AW_SUNIV_DEBE_BASE      0x01e60000
#define AW_SUNIV_DRAM_BASE      0x80000000
#define AW_SUNIV_BROM_BASE      0xffff0000
#define AW_SUNIV_BROM_SIZE      (32 * KiB)

/* interrupt numbers (F1C100s manual, matches the scope's device tree) */
#define AW_SUNIV_IRQ_UART0      1
#define AW_SUNIV_IRQ_UART1      2
#define AW_SUNIV_IRQ_UART2      3
#define AW_SUNIV_IRQ_TWI0       7
#define AW_SUNIV_IRQ_SPI0       10
#define AW_SUNIV_IRQ_SPI1       11
#define AW_SUNIV_IRQ_TIMER0     13
#define AW_SUNIV_IRQ_USB        26
#define AW_SUNIV_IRQ_TCON       29
#define AW_SUNIV_IRQ_DEBE       31
#define AW_SUNIV_IRQ_PIOD       38      /* PIOE 39, PIOF 40 */

#define AW_SUNIV_NUM_UARTS      3
#define AW_SUNIV_NUM_SPI        2

#define TYPE_AW_SUNIV "allwinner-suniv"
OBJECT_DECLARE_SIMPLE_TYPE(AwSunivState, AW_SUNIV)

#define AW_SUNIV_PC_SAMPLES 4096

struct AwSunivState {
    /*< private >*/
    DeviceState parent_obj;

    /*< public >*/
    ARMCPU cpu;
    AwSunivIntcState intc;
    AwSunivCcuState ccu;
    AwSunivPioState pio;
    AwA10PITState timer;
    AwWdtState wdt;
    AwSun6iSpiState spi[AW_SUNIV_NUM_SPI];
    AWI2CState twi0;
    AwSunivLcdState lcd;
    AwSunivMusbState usb;
    MemoryRegion sram_a;
    MemoryRegion sram_d;
    MemoryRegion brom;

    /* "pc-sample-us": look at the program counter every so many guest us */
    QEMUTimer *pc_timer;
    uint32_t pc_us;
    uint32_t pc_n;
    uint32_t pc_buf[AW_SUNIV_PC_SAMPLES][2];    /* pc, cpsr's mode */
};

#endif
