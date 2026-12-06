/*
 * Allwinner suniv (F1C100s/F1C200s) clock control unit and port controller
 *
 * CCU: a register file. PLL control registers report LOCK (bit 28) as soon
 * as they are enabled (bit 31), which is what Linux' sunxi-ng and U-Boot poll
 * for. Reset values are the state U-Boot leaves behind on the scope, because
 * the machine starts Linux directly (see hw/arm/allwinner-suniv.c):
 *   PLL_CPU 408 MHz, PLL_PERIPH 600 MHz, PLL_VIDEO 297 MHz,
 *   CPU <- PLL_CPU, AHB = PLL_PERIPH / 3 = 200 MHz, APB = AHB / 2.
 *
 * PIO: register file with GPIO in/out lines for board models and
 *      external interrupts on ports D, E, F.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "hw/core/sysbus.h"
#include "hw/core/irq.h"
#include "migration/vmstate.h"
#include "hw/misc/allwinner-suniv-ccu.h"
#include "qemu/log.h"
#include "qemu/module.h"

/* ------------------------------------------------------------------ CCU */

#define CCU_PLL_ENABLE  BIT(31)
#define CCU_PLL_LOCK    BIT(28)

static const struct {
    uint16_t offset;
    uint32_t value;
} suniv_ccu_reset_values[] = {
    { 0x000, 0x80001000 },  /* PLL_CPU: N=17 -> 408 MHz */
    { 0x008, 0x00035514 },  /* PLL_AUDIO (off) */
    { 0x010, 0x81006207 },  /* PLL_VIDEO: integer, N=99 M=8 -> 297 MHz */
    { 0x018, 0x03006207 },  /* PLL_VE (off) */
    { 0x020, 0x80000c00 },  /* PLL_DDR */
    { 0x028, 0x80041800 },  /* PLL_PERIPH: N=25 -> 600 MHz */
    { 0x050, 0x00020000 },  /* CPU_CLK_SRC = PLL_CPU */
    { 0x054, 0x00003180 },  /* AHB = PERIPH/3, APB = AHB/2 */
    { 0x060, 0x00004000 },  /* BUS_GATING0: DRAM */
    { 0x068, 0x00100000 },  /* BUS_GATING2: UART0 */
    { 0x2c0, 0x00004000 },  /* BUS_SOFT_RST0: DRAM out of reset */
    { 0x2d0, 0x00100000 },  /* BUS_SOFT_RST2: UART0 out of reset */
};

static bool suniv_ccu_is_pll(hwaddr offset)
{
    return offset <= 0x028 && (offset & 0x7) == 0;
}

static uint64_t suniv_ccu_read(void *opaque, hwaddr offset, unsigned size)
{
    AwSunivCcuState *s = opaque;
    uint32_t val = s->regs[offset / 4];

    if (suniv_ccu_is_pll(offset) && (val & CCU_PLL_ENABLE)) {
        val |= CCU_PLL_LOCK;
    }
    return val;
}

static void suniv_ccu_write(void *opaque, hwaddr offset, uint64_t value,
                            unsigned size)
{
    AwSunivCcuState *s = opaque;

    if (suniv_ccu_is_pll(offset)) {
        value &= ~CCU_PLL_LOCK;
    }
    s->regs[offset / 4] = value;
}

static const MemoryRegionOps suniv_ccu_ops = {
    .read = suniv_ccu_read,
    .write = suniv_ccu_write,
    .valid.min_access_size = 4,
    .valid.max_access_size = 4,
    .impl.min_access_size = 4,
    .endianness = DEVICE_LITTLE_ENDIAN,
};

static void suniv_ccu_reset_hold(Object *obj, ResetType type)
{
    AwSunivCcuState *s = AW_SUNIV_CCU(obj);

    memset(s->regs, 0, sizeof(s->regs));
    for (size_t i = 0; i < ARRAY_SIZE(suniv_ccu_reset_values); i++) {
        s->regs[suniv_ccu_reset_values[i].offset / 4] =
            suniv_ccu_reset_values[i].value;
    }
}

static void suniv_ccu_init(Object *obj)
{
    AwSunivCcuState *s = AW_SUNIV_CCU(obj);

    memory_region_init_io(&s->iomem, obj, &suniv_ccu_ops, s,
                          TYPE_AW_SUNIV_CCU, AW_SUNIV_CCU_IOSIZE);
    sysbus_init_mmio(SYS_BUS_DEVICE(obj), &s->iomem);
}

static const VMStateDescription vmstate_suniv_ccu = {
    .name = TYPE_AW_SUNIV_CCU,
    .version_id = 1,
    .minimum_version_id = 1,
    .fields = (const VMStateField[]) {
        VMSTATE_UINT32_ARRAY(regs, AwSunivCcuState, AW_SUNIV_CCU_REGS_NUM),
        VMSTATE_END_OF_LIST()
    }
};

static void suniv_ccu_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    ResettableClass *rc = RESETTABLE_CLASS(klass);

    rc->phases.hold = suniv_ccu_reset_hold;
    dc->desc = "Allwinner suniv clock control unit";
    dc->vmsd = &vmstate_suniv_ccu;
}

/* ------------------------------------------------------------------ PIO */

#define PIO_BANK_SIZE   0x24
#define PIO_DATA        0x10

/* external interrupts: banks of 0x20 from 0x200 for ports D, E, F */
#define PIO_EINT_BASE       0x200
#define PIO_EINT_SIZE       0x20
#define PIO_EINT_FIRST_PORT 3
#define PIO_EINT_CFG        0x00        /* 4 regs, 4 bits per pin */
#define PIO_EINT_CTL        0x10
#define PIO_EINT_STA        0x14        /* write 1 to clear */
#define PIO_FUNC_EINT       6

enum { EINT_RISING, EINT_FALLING, EINT_HIGH, EINT_LOW, EINT_BOTH };

#define EINT_REG(e, r)  ((PIO_EINT_BASE + (e) * PIO_EINT_SIZE + (r)) / 4)

static unsigned suniv_pio_func(AwSunivPioState *s, int port, int pin)
{
    uint32_t cfg = s->regs[(port * PIO_BANK_SIZE) / 4 + pin / 8];

    return (cfg >> ((pin % 8) * 4)) & 7;
}

static void suniv_pio_eint_update(AwSunivPioState *s, int e)
{
    qemu_set_irq(s->eint[e],
                 !!(s->regs[EINT_REG(e, PIO_EINT_STA)] &
                    s->regs[EINT_REG(e, PIO_EINT_CTL)]));
}

/* latch an interrupt for pin of eint bank e if its mode matches the change */
static void suniv_pio_eint_check(AwSunivPioState *s, int e, int pin,
                                 bool old, bool level)
{
    unsigned mode = (s->regs[EINT_REG(e, PIO_EINT_CFG + (pin / 8) * 4)] >>
                     ((pin % 8) * 4)) & 0xf;
    bool hit;

    if (suniv_pio_func(s, e + PIO_EINT_FIRST_PORT, pin) != PIO_FUNC_EINT) {
        return;
    }
    switch (mode) {
    case EINT_RISING:
        hit = !old && level;
        break;
    case EINT_FALLING:
        hit = old && !level;
        break;
    case EINT_HIGH:
        hit = level;
        break;
    case EINT_LOW:
        hit = !level;
        break;
    case EINT_BOTH:
        hit = old != level;
        break;
    default:
        hit = false;
        break;
    }
    if (hit) {
        s->regs[EINT_REG(e, PIO_EINT_STA)] |= BIT(pin);
        suniv_pio_eint_update(s, e);
    }
}

static int suniv_pio_data_bank(hwaddr offset)
{
    if (offset < AW_SUNIV_PIO_BANKS * PIO_BANK_SIZE &&
        offset % PIO_BANK_SIZE == PIO_DATA) {
        return offset / PIO_BANK_SIZE;
    }
    return -1;
}

static uint64_t suniv_pio_read(void *opaque, hwaddr offset, unsigned size)
{
    AwSunivPioState *s = opaque;
    uint32_t val = s->regs[offset / 4];
    int bank = suniv_pio_data_bank(offset);

    if (bank >= 0) {
        val = (val & ~s->input_valid[bank]) |
              (s->input[bank] & s->input_valid[bank]);
    }
    return val;
}

static void suniv_pio_write(void *opaque, hwaddr offset, uint64_t value,
                            unsigned size)
{
    AwSunivPioState *s = opaque;
    int bank = suniv_pio_data_bank(offset);
    uint32_t old = s->regs[offset / 4];

    if (offset >= PIO_EINT_BASE &&
        offset < PIO_EINT_BASE + AW_SUNIV_PIO_EINT_BANKS * PIO_EINT_SIZE) {
        int e = (offset - PIO_EINT_BASE) / PIO_EINT_SIZE;
        unsigned r = (offset - PIO_EINT_BASE) % PIO_EINT_SIZE;

        if (r == PIO_EINT_STA) {
            uint32_t cleared = old & (uint32_t)value;

            s->regs[offset / 4] = old & ~(uint32_t)value;
            /* a level interrupt stays pending while the level is there */
            for (int pin = 0; cleared; pin++, cleared >>= 1) {
                if (cleared & 1) {
                    bool lv = (s->input[e + PIO_EINT_FIRST_PORT] >> pin) & 1;
                    suniv_pio_eint_check(s, e, pin, lv, lv);
                }
            }
        } else {
            s->regs[offset / 4] = value;
        }
        suniv_pio_eint_update(s, e);
        return;
    }
    s->regs[offset / 4] = value;
    if (bank >= 0) {
        uint32_t changed = old ^ (uint32_t)value;
        for (int pin = 0; changed; pin++, changed >>= 1) {
            if (changed & 1) {
                qemu_set_irq(s->out[bank * 32 + pin], (value >> pin) & 1);
            }
        }
    }
}

static void suniv_pio_set_input(void *opaque, int n, int level)
{
    AwSunivPioState *s = opaque;
    int bank = n / 32, pin = n % 32;
    bool old = (s->input[bank] >> pin) & 1;

    s->input_valid[bank] |= BIT(pin);
    s->input[bank] = deposit32(s->input[bank], pin, 1, !!level);
    if (bank >= PIO_EINT_FIRST_PORT &&
        bank < PIO_EINT_FIRST_PORT + AW_SUNIV_PIO_EINT_BANKS) {
        suniv_pio_eint_check(s, bank - PIO_EINT_FIRST_PORT, pin, old, !!level);
    }
}

static const MemoryRegionOps suniv_pio_ops = {
    .read = suniv_pio_read,
    .write = suniv_pio_write,
    .valid.min_access_size = 4,
    .valid.max_access_size = 4,
    .impl.min_access_size = 4,
    .endianness = DEVICE_LITTLE_ENDIAN,
};

static void suniv_pio_reset_hold(Object *obj, ResetType type)
{
    AwSunivPioState *s = AW_SUNIV_PIO(obj);

    memset(s->regs, 0, sizeof(s->regs));
    /* pin function default: disabled (0x7) for every pin */
    for (int bank = 0; bank < AW_SUNIV_PIO_BANKS; bank++) {
        for (int r = 0; r < 4; r++) {
            s->regs[(bank * PIO_BANK_SIZE) / 4 + r] = 0x77777777;
        }
    }
}

static void suniv_pio_init(Object *obj)
{
    AwSunivPioState *s = AW_SUNIV_PIO(obj);
    DeviceState *dev = DEVICE(obj);

    memory_region_init_io(&s->iomem, obj, &suniv_pio_ops, s,
                          TYPE_AW_SUNIV_PIO, AW_SUNIV_PIO_IOSIZE);
    sysbus_init_mmio(SYS_BUS_DEVICE(obj), &s->iomem);
    qdev_init_gpio_out_named(dev, s->out, "out", AW_SUNIV_PIO_BANKS * 32);
    qdev_init_gpio_in_named(dev, suniv_pio_set_input, "in",
                            AW_SUNIV_PIO_BANKS * 32);
    for (int e = 0; e < AW_SUNIV_PIO_EINT_BANKS; e++) {
        sysbus_init_irq(SYS_BUS_DEVICE(obj), &s->eint[e]);
    }
}

static const VMStateDescription vmstate_suniv_pio = {
    .name = TYPE_AW_SUNIV_PIO,
    .version_id = 1,
    .minimum_version_id = 1,
    .fields = (const VMStateField[]) {
        VMSTATE_UINT32_ARRAY(regs, AwSunivPioState, AW_SUNIV_PIO_REGS_NUM),
        VMSTATE_UINT32_ARRAY(input, AwSunivPioState, AW_SUNIV_PIO_BANKS),
        VMSTATE_UINT32_ARRAY(input_valid, AwSunivPioState,
                             AW_SUNIV_PIO_BANKS),
        VMSTATE_END_OF_LIST()
    }
};

static void suniv_pio_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    ResettableClass *rc = RESETTABLE_CLASS(klass);

    rc->phases.hold = suniv_pio_reset_hold;
    dc->desc = "Allwinner suniv port controller";
    dc->vmsd = &vmstate_suniv_pio;
}

static const TypeInfo suniv_ccu_types[] = {
    {
        .name = TYPE_AW_SUNIV_CCU,
        .parent = TYPE_SYS_BUS_DEVICE,
        .instance_size = sizeof(AwSunivCcuState),
        .instance_init = suniv_ccu_init,
        .class_init = suniv_ccu_class_init,
    }, {
        .name = TYPE_AW_SUNIV_PIO,
        .parent = TYPE_SYS_BUS_DEVICE,
        .instance_size = sizeof(AwSunivPioState),
        .instance_init = suniv_pio_init,
        .class_init = suniv_pio_class_init,
    },
};

DEFINE_TYPES(suniv_ccu_types)
