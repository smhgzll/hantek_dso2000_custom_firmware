/*
 * SPI NAND flash (Winbond W25N01GV and compatibles)
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_BLOCK_SPI_NAND_H
#define HW_BLOCK_SPI_NAND_H

#include "hw/ssi/ssi.h"
#include "qom/object.h"

#define TYPE_SPI_NAND "spi-nand"
OBJECT_DECLARE_SIMPLE_TYPE(SpiNandState, SPI_NAND)

/*
 * Copy @len bytes of the data area (OOB excluded, pages back to back, i.e.
 * the layout of a plain "nand dump") starting at @offset into @buf.
 * Used by board code that emulates a boot loader reading the flash.
 * Returns false if the range is outside the device.
 */
bool spi_nand_read_data(DeviceState *dev, uint64_t offset, void *buf,
                        uint64_t len);

#endif
