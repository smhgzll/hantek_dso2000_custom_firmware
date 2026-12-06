/*
 * SPI NAND flash (Winbond W25N01GV and compatibles)
 *
 * Single-lane command set as used by Linux (drivers/mtd/nand/spi) and
 * U-Boot:
 *   FFh reset            9Fh read ID (dummy byte, then MFR, DEV, DEV2)
 *   0Fh/05h get feature  1Fh/01h set feature
 *   06h/04h write enable/disable
 *   13h page data read (24-bit row address) -> cache
 *   03h/0Bh/3Bh/6Bh read from cache (16-bit column, 1 dummy byte)
 *   02h/32h program load (cache reset to FFh), 84h/34h random program load
 *   10h program execute (24-bit row)       D8h block erase (24-bit row)
 *
 * Feature registers: A0h protection (power-on: all blocks locked),
 * B0h configuration (ECC on, buffer mode), C0h status (BUSY never set:
 * operations complete instantly).
 *
 * Backing store: the data area only, pages back to back (the layout of a
 * raw NAND dump without OOB). OOB bytes live in RAM, erased (FFh) at start,
 * so every block reads as good. Programming ANDs into the array like real
 * NAND, erase sets a block to FFh; both are written through to the drive.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "hw/core/qdev-properties.h"
#include "hw/core/qdev-properties-system.h"
#include "hw/block/block.h"
#include "hw/block/spi-nand.h"
#include "system/block-backend.h"
#include "qemu/log.h"
#include "qemu/module.h"
#include "qemu/units.h"

#define REG_PROT        0xa0
#define REG_CFG         0xb0
#define REG_STATUS      0xc0

#define ST_BUSY         BIT(0)
#define ST_WEL          BIT(1)
#define ST_E_FAIL       BIT(2)
#define ST_P_FAIL       BIT(3)

#define PROT_BP_MASK    0x7c    /* BP3..0 + TB */

enum {
    S_IDLE,         /* deselected or command finished: ignore bytes */
    S_CMD,          /* waiting for the opcode */
    S_ARGS,         /* collecting address / dummy bytes */
    S_OUT_ID,
    S_OUT_FEATURE,
    S_OUT_CACHE,
    S_IN_CACHE,
};

struct SpiNandState {
    SSIPeripheral parent_obj;

    BlockBackend *blk;
    uint32_t jedec_id;
    uint32_t page_size;
    uint32_t oob_size;
    uint32_t pages_per_block;
    uint32_t blocks;

    uint64_t data_size;
    uint32_t npages;
    uint8_t *data;
    uint8_t *oob;
    uint8_t *cache;

    uint8_t reg_prot;
    uint8_t reg_cfg;
    uint8_t reg_status;

    int state;
    uint8_t cmd;
    uint8_t args[4];
    uint32_t nargs;
    uint32_t need;
    uint32_t col;
    uint32_t out_pos;
    uint8_t feature;
};

static uint32_t spi_nand_row(SpiNandState *s)
{
    uint32_t row = (s->args[0] << 16) | (s->args[1] << 8) | s->args[2];
    return row & (s->npages - 1);
}

static uint32_t spi_nand_column(SpiNandState *s)
{
    /* upper bits of the 16-bit column are plane / wrap bits */
    return ((s->args[0] << 8) | s->args[1]) & 0xfff;
}

static uint8_t *spi_nand_feature_ptr(SpiNandState *s, uint8_t reg)
{
    switch (reg & 0xf0) {
    case REG_PROT:
        return &s->reg_prot;
    case REG_CFG:
        return &s->reg_cfg;
    case REG_STATUS:
        return &s->reg_status;
    default:
        return NULL;
    }
}

static void spi_nand_flush(SpiNandState *s, uint64_t off, uint64_t len)
{
    if (s->blk && blk_pwrite(s->blk, off, len, s->data + off, 0) < 0) {
        qemu_log_mask(LOG_GUEST_ERROR, "spi-nand: write to backing file "
                      "failed at 0x%" PRIx64 "\n", off);
    }
}

static bool spi_nand_write_allowed(SpiNandState *s, uint8_t fail_bit)
{
    if (!(s->reg_status & ST_WEL) || (s->reg_prot & PROT_BP_MASK)) {
        s->reg_status |= fail_bit;
        return false;
    }
    s->reg_status &= ~fail_bit;
    return true;
}

static void spi_nand_page_read(SpiNandState *s)
{
    uint32_t page = spi_nand_row(s);

    memcpy(s->cache, s->data + (uint64_t)page * s->page_size, s->page_size);
    memcpy(s->cache + s->page_size, s->oob + (uint64_t)page * s->oob_size,
           s->oob_size);
    s->reg_status &= ~(ST_BUSY | 0x30);     /* no ECC errors */
}

static void spi_nand_program_execute(SpiNandState *s)
{
    uint32_t page = spi_nand_row(s);
    uint64_t off = (uint64_t)page * s->page_size;

    if (spi_nand_write_allowed(s, ST_P_FAIL)) {
        uint8_t *d = s->data + off;
        uint8_t *o = s->oob + (uint64_t)page * s->oob_size;

        for (uint32_t i = 0; i < s->page_size; i++) {
            d[i] &= s->cache[i];
        }
        for (uint32_t i = 0; i < s->oob_size; i++) {
            o[i] &= s->cache[s->page_size + i];
        }
        spi_nand_flush(s, off, s->page_size);
    }
    s->reg_status &= ~ST_WEL;
}

static void spi_nand_block_erase(SpiNandState *s)
{
    uint32_t block = spi_nand_row(s) / s->pages_per_block;
    uint64_t off = (uint64_t)block * s->pages_per_block * s->page_size;

    if (spi_nand_write_allowed(s, ST_E_FAIL)) {
        memset(s->data + off, 0xff, (uint64_t)s->pages_per_block *
               s->page_size);
        memset(s->oob + (uint64_t)block * s->pages_per_block * s->oob_size,
               0xff, (uint64_t)s->pages_per_block * s->oob_size);
        spi_nand_flush(s, off, (uint64_t)s->pages_per_block * s->page_size);
    }
    s->reg_status &= ~ST_WEL;
}

static void spi_nand_begin(SpiNandState *s, uint8_t cmd)
{
    s->cmd = cmd;
    s->nargs = 0;
    s->need = 0;
    s->state = S_IDLE;

    switch (cmd) {
    case 0xff:                          /* reset */
        s->reg_status = 0;
        break;
    case 0x9f:                          /* read ID */
        s->out_pos = 0;
        s->state = S_OUT_ID;
        break;
    case 0x0f: case 0x05:               /* get feature */
    case 0xc2:                          /* die select (stacked parts) */
        s->need = 1;
        break;
    case 0x1f: case 0x01:               /* set feature */
        s->need = 2;
        break;
    case 0x06:
        s->reg_status |= ST_WEL;
        break;
    case 0x04:
        s->reg_status &= ~ST_WEL;
        break;
    case 0x13: case 0x10: case 0xd8:    /* page read, program exec, erase */
        s->need = 3;
        break;
    case 0x03: case 0x0b: case 0x3b: case 0x6b: /* read from cache */
        s->need = 3;
        break;
    case 0x02: case 0x32: case 0x84: case 0x34: /* program load */
        s->need = 2;
        break;
    default:
        qemu_log_mask(LOG_UNIMP, "spi-nand: unsupported command 0x%02x\n",
                      cmd);
        break;
    }
    if (s->need) {
        s->state = S_ARGS;
    }
}

static void spi_nand_args_done(SpiNandState *s)
{
    uint8_t *reg;

    s->state = S_IDLE;
    switch (s->cmd) {
    case 0x0f: case 0x05:
        s->feature = s->args[0];
        s->state = S_OUT_FEATURE;
        break;
    case 0x1f: case 0x01:
        reg = spi_nand_feature_ptr(s, s->args[0]);
        if (reg && reg != &s->reg_status) {
            *reg = s->args[1];
        }
        break;
    case 0x13:
        spi_nand_page_read(s);
        break;
    case 0x10:
        spi_nand_program_execute(s);
        break;
    case 0xd8:
        spi_nand_block_erase(s);
        break;
    case 0x03: case 0x0b: case 0x3b: case 0x6b:
        s->col = spi_nand_column(s);
        s->state = S_OUT_CACHE;
        break;
    case 0x02: case 0x32:
        memset(s->cache, 0xff, s->page_size + s->oob_size);
        /* fall through */
    case 0x84: case 0x34:
        s->col = spi_nand_column(s);
        s->state = S_IN_CACHE;
        break;
    default:
        break;
    }
}

static uint32_t spi_nand_transfer(SSIPeripheral *ss, uint32_t tx)
{
    SpiNandState *s = SPI_NAND(ss);
    uint8_t byte = tx;
    uint8_t *reg;

    switch (s->state) {
    case S_CMD:
        spi_nand_begin(s, byte);
        return 0xff;
    case S_ARGS:
        s->args[s->nargs++] = byte;
        if (s->nargs >= s->need) {
            spi_nand_args_done(s);
        }
        return 0xff;
    case S_OUT_ID: {
        uint32_t i = s->out_pos++;
        if (i >= 1 && i <= 3) {
            return (s->jedec_id >> (8 * (3 - i))) & 0xff;
        }
        return 0x00;
    }
    case S_OUT_FEATURE:
        reg = spi_nand_feature_ptr(s, s->feature);
        return reg ? *reg : 0x00;
    case S_OUT_CACHE:
        if (s->col < s->page_size + s->oob_size) {
            return s->cache[s->col++];
        }
        return 0xff;
    case S_IN_CACHE:
        if (s->col < s->page_size + s->oob_size) {
            s->cache[s->col++] = byte;
        }
        return 0xff;
    default:
        return 0xff;
    }
}

static int spi_nand_set_cs(SSIPeripheral *ss, bool level)
{
    SpiNandState *s = SPI_NAND(ss);

    /* active low: a low level starts a new command */
    s->state = level ? S_IDLE : S_CMD;
    return 0;
}

bool spi_nand_read_data(DeviceState *dev, uint64_t offset, void *buf,
                        uint64_t len)
{
    SpiNandState *s = SPI_NAND(dev);

    if (offset > s->data_size || len > s->data_size - offset) {
        return false;
    }
    memcpy(buf, s->data + offset, len);
    return true;
}

static void spi_nand_realize(SSIPeripheral *ss, Error **errp)
{
    SpiNandState *s = SPI_NAND(ss);

    if (!is_power_of_2(s->page_size) || !is_power_of_2(s->pages_per_block) ||
        !is_power_of_2(s->blocks)) {
        error_setg(errp, "spi-nand: geometry must be powers of two");
        return;
    }
    s->npages = s->blocks * s->pages_per_block;
    s->data_size = (uint64_t)s->npages * s->page_size;

    if (s->blk) {
        uint64_t perm = BLK_PERM_CONSISTENT_READ |
                        (blk_supports_write_perm(s->blk) ? BLK_PERM_WRITE : 0);
        if (blk_set_perm(s->blk, perm, BLK_PERM_ALL, errp) < 0) {
            return;
        }
        s->data = blk_blockalign(s->blk, s->data_size);
        if (!blk_check_size_and_read_all(s->blk, DEVICE(s), s->data,
                                         s->data_size, errp)) {
            return;
        }
    } else {
        s->data = blk_blockalign(NULL, s->data_size);
        memset(s->data, 0xff, s->data_size);
    }
    s->oob = g_malloc((uint64_t)s->npages * s->oob_size);
    memset(s->oob, 0xff, (uint64_t)s->npages * s->oob_size);
    s->cache = g_malloc(s->page_size + s->oob_size);
    memset(s->cache, 0xff, s->page_size + s->oob_size);
}

static void spi_nand_reset(DeviceState *dev)
{
    SpiNandState *s = SPI_NAND(dev);

    s->reg_prot = PROT_BP_MASK;     /* power-on: everything locked */
    s->reg_cfg = 0x18;              /* ECC enabled, buffer read mode */
    s->reg_status = 0;
    s->state = S_IDLE;
}

static const Property spi_nand_properties[] = {
    DEFINE_PROP_DRIVE("drive", SpiNandState, blk),
    DEFINE_PROP_UINT32("jedec-id", SpiNandState, jedec_id, 0xefaa21),
    DEFINE_PROP_UINT32("page-size", SpiNandState, page_size, 2048),
    DEFINE_PROP_UINT32("oob-size", SpiNandState, oob_size, 64),
    DEFINE_PROP_UINT32("pages-per-block", SpiNandState, pages_per_block, 64),
    DEFINE_PROP_UINT32("blocks", SpiNandState, blocks, 1024),
};

static void spi_nand_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    SSIPeripheralClass *k = SSI_PERIPHERAL_CLASS(klass);

    k->realize = spi_nand_realize;
    k->transfer = spi_nand_transfer;
    k->set_cs = spi_nand_set_cs;
    k->cs_polarity = SSI_CS_LOW;
    device_class_set_legacy_reset(dc, spi_nand_reset);
    device_class_set_props(dc, spi_nand_properties);
    dc->desc = "SPI NAND flash (W25N01GV)";
}

static const TypeInfo spi_nand_info = {
    .name = TYPE_SPI_NAND,
    .parent = TYPE_SSI_PERIPHERAL,
    .instance_size = sizeof(SpiNandState),
    .class_init = spi_nand_class_init,
};

static void spi_nand_register_types(void)
{
    type_register_static(&spi_nand_info);
}

type_init(spi_nand_register_types)
