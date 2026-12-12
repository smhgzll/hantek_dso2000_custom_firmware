/*
 * Allwinner sun6i-style SPI controller (A31, H3, suniv F1C100s)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_SSI_ALLWINNER_SUN6I_SPI_H
#define HW_SSI_ALLWINNER_SUN6I_SPI_H

#include "hw/ssi/ssi.h"
#include "hw/core/sysbus.h"
#include "qemu/fifo8.h"
#include "qom/object.h"

#define AW_SUN6I_SPI_IOSIZE     0x1000
#define AW_SUN6I_SPI_REGS_NUM   (0x100 / 4)
#define AW_SUN6I_SPI_CS_NR      4

#define TYPE_AW_SUN6I_SPI "allwinner-sun6i-spi"
OBJECT_DECLARE_SIMPLE_TYPE(AwSun6iSpiState, AW_SUN6I_SPI)

struct AwSun6iSpiState {
    /*< private >*/
    SysBusDevice parent_obj;

    /*< public >*/
    MemoryRegion iomem;
    SSIBus *bus;
    qemu_irq irq;
    qemu_irq cs_lines[AW_SUN6I_SPI_CS_NR];

    uint32_t regs[AW_SUN6I_SPI_REGS_NUM];
    Fifo8 rx_fifo;
    Fifo8 tx_fifo;
    uint32_t fifo_size;

    /* current burst */
    bool busy;
    uint32_t total;     /* bytes in the burst (MBC) */
    uint32_t tx_len;    /* bytes taken from the TX FIFO (MTC) */
    uint32_t done;      /* bytes shifted so far */
    uint8_t cs_level[AW_SUN6I_SPI_CS_NR];

    /* timed=on: bytes take their time on the wire */
    bool timed;
    uint32_t mod_clock_hz;
    QEMUTimer *timer;
    int64_t next_ns;    /* when the byte being shifted is complete */
    bool stalled;       /* a FIFO is empty/full, the clock stands still */
};

#endif
