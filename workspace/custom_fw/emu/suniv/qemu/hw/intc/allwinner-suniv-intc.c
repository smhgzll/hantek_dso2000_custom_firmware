/*
 * Allwinner suniv (F1C100s/F1C200s) interrupt controller
 *
 * Register layout (F1C100s user manual, Linux irq-sun4i.c "suniv" variant):
 *   0x00 VECTOR     RO  base_addr + (number of the pending irq << 2)
 *   0x04 BASE_ADDR
 *   0x08 PROTECT
 *   0x0c NMI_CTRL
 *   0x10 PEND0..1   RO  level of the (enabled) sources
 *   0x20 EN0..1         0 = source can not raise the CPU irq
 *   0x30 MASK0..1       1 = masked
 *   0x40 RESP0..1
 *   0x50 FF0..1         fast forcing (software set)
 *   0x60 PRIO0..3
 *
 * The suniv variant has no FIQ select registers; all sources go to IRQ.
 * Peripheral interrupts are level sensitive, so PEND follows the input lines.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "hw/core/sysbus.h"
#include "hw/core/irq.h"
#include "migration/vmstate.h"
#include "hw/intc/allwinner-suniv-intc.h"
#include "qemu/log.h"
#include "qemu/module.h"

#define REG_VECTOR      0x00
#define REG_BASE_ADDR   0x04
#define REG_PROTECT     0x08
#define REG_NMI_CTRL    0x0c
#define REG_PEND        0x10
#define REG_EN          0x20
#define REG_MASK        0x30
#define REG_RESP        0x40
#define REG_FF          0x50
#define REG_PRIO        0x60

static uint32_t suniv_intc_pending(AwSunivIntcState *s, int bank)
{
    return s->line[bank] | s->force[bank];
}

static void suniv_intc_update(AwSunivIntcState *s)
{
    bool any = false;
    int bank;

    s->vector = s->base_addr;
    for (bank = 0; bank < AW_SUNIV_INTC_NR_BANK; bank++) {
        uint32_t active = suniv_intc_pending(s, bank) & s->enable[bank] &
                          ~s->mask[bank];
        if (active && !any) {
            s->vector = s->base_addr + ((bank * 32 + ctz32(active)) << 2);
        }
        any |= active != 0;
    }
    qemu_set_irq(s->parent_irq, any);
}

static void suniv_intc_set_irq(void *opaque, int irq, int level)
{
    AwSunivIntcState *s = opaque;

    s->line[irq / 32] = deposit32(s->line[irq / 32], irq % 32, 1, !!level);
    suniv_intc_update(s);
}

static uint64_t suniv_intc_read(void *opaque, hwaddr offset, unsigned size)
{
    AwSunivIntcState *s = opaque;
    unsigned bank = (offset & 0xf) / 4;

    switch (offset) {
    case REG_VECTOR:
        return s->vector;
    case REG_BASE_ADDR:
        return s->base_addr;
    case REG_PROTECT:
        return s->protect;
    case REG_NMI_CTRL:
        return s->nmi_ctrl;
    case REG_PEND ... REG_PEND + 8:
        return suniv_intc_pending(s, bank);
    case REG_EN ... REG_EN + 8:
        return s->enable[bank];
    case REG_MASK ... REG_MASK + 8:
        return s->mask[bank];
    case REG_RESP ... REG_RESP + 8:
        return s->resp[bank];
    case REG_FF ... REG_FF + 8:
        return s->force[bank];
    case REG_PRIO ... REG_PRIO + 0xc:
        return s->prio[bank];
    default:
        qemu_log_mask(LOG_GUEST_ERROR, "%s: bad offset 0x%" HWADDR_PRIx "\n",
                      __func__, offset);
        return 0;
    }
}

static void suniv_intc_write(void *opaque, hwaddr offset, uint64_t value,
                             unsigned size)
{
    AwSunivIntcState *s = opaque;
    unsigned bank = (offset & 0xf) / 4;

    switch (offset) {
    case REG_VECTOR:
        break;
    case REG_BASE_ADDR:
        s->base_addr = value & ~0x3;
        break;
    case REG_PROTECT:
        s->protect = value;
        break;
    case REG_NMI_CTRL:
        s->nmi_ctrl = value;
        break;
    case REG_PEND ... REG_PEND + 8:
        /* level sources: nothing to clear (Linux writes ~0 at init) */
        break;
    case REG_EN ... REG_EN + 8:
        s->enable[bank] = value;
        break;
    case REG_MASK ... REG_MASK + 8:
        s->mask[bank] = value;
        break;
    case REG_RESP ... REG_RESP + 8:
        s->resp[bank] = value;
        break;
    case REG_FF ... REG_FF + 8:
        s->force[bank] = value;
        break;
    case REG_PRIO ... REG_PRIO + 0xc:
        s->prio[bank] = value;
        break;
    default:
        qemu_log_mask(LOG_GUEST_ERROR, "%s: bad offset 0x%" HWADDR_PRIx "\n",
                      __func__, offset);
        return;
    }
    suniv_intc_update(s);
}

static const MemoryRegionOps suniv_intc_ops = {
    .read = suniv_intc_read,
    .write = suniv_intc_write,
    .valid.min_access_size = 4,
    .valid.max_access_size = 4,
    .endianness = DEVICE_LITTLE_ENDIAN,
};

static const VMStateDescription vmstate_suniv_intc = {
    .name = TYPE_AW_SUNIV_INTC,
    .version_id = 1,
    .minimum_version_id = 1,
    .fields = (const VMStateField[]) {
        VMSTATE_UINT32(base_addr, AwSunivIntcState),
        VMSTATE_UINT32(protect, AwSunivIntcState),
        VMSTATE_UINT32(nmi_ctrl, AwSunivIntcState),
        VMSTATE_UINT32_ARRAY(line, AwSunivIntcState, AW_SUNIV_INTC_REG_BANKS),
        VMSTATE_UINT32_ARRAY(enable, AwSunivIntcState,
                             AW_SUNIV_INTC_REG_BANKS),
        VMSTATE_UINT32_ARRAY(mask, AwSunivIntcState, AW_SUNIV_INTC_REG_BANKS),
        VMSTATE_UINT32_ARRAY(resp, AwSunivIntcState, AW_SUNIV_INTC_REG_BANKS),
        VMSTATE_UINT32_ARRAY(force, AwSunivIntcState,
                             AW_SUNIV_INTC_REG_BANKS),
        VMSTATE_UINT32_ARRAY(prio, AwSunivIntcState, 4),
        VMSTATE_UINT32(vector, AwSunivIntcState),
        VMSTATE_END_OF_LIST()
    }
};

static void suniv_intc_init(Object *obj)
{
    AwSunivIntcState *s = AW_SUNIV_INTC(obj);
    SysBusDevice *sbd = SYS_BUS_DEVICE(obj);

    qdev_init_gpio_in(DEVICE(obj), suniv_intc_set_irq, AW_SUNIV_INTC_NR_IRQ);
    sysbus_init_irq(sbd, &s->parent_irq);
    sysbus_init_irq(sbd, &s->parent_fiq);
    memory_region_init_io(&s->iomem, obj, &suniv_intc_ops, s,
                          TYPE_AW_SUNIV_INTC, 0x400);
    sysbus_init_mmio(sbd, &s->iomem);
}

static void suniv_intc_reset_hold(Object *obj, ResetType type)
{
    AwSunivIntcState *s = AW_SUNIV_INTC(obj);

    s->base_addr = 0;
    s->protect = 0;
    s->nmi_ctrl = 0;
    memset(s->enable, 0, sizeof(s->enable));
    memset(s->mask, 0, sizeof(s->mask));
    memset(s->resp, 0, sizeof(s->resp));
    memset(s->force, 0, sizeof(s->force));
    memset(s->prio, 0, sizeof(s->prio));
    s->vector = 0;
    /* input line levels belong to the sources and survive a reset */
}

static void suniv_intc_reset_exit(Object *obj, ResetType type)
{
    suniv_intc_update(AW_SUNIV_INTC(obj));
}

static void suniv_intc_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    ResettableClass *rc = RESETTABLE_CLASS(klass);

    rc->phases.hold = suniv_intc_reset_hold;
    rc->phases.exit = suniv_intc_reset_exit;
    dc->desc = "Allwinner suniv interrupt controller";
    dc->vmsd = &vmstate_suniv_intc;
}

static const TypeInfo suniv_intc_info = {
    .name = TYPE_AW_SUNIV_INTC,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(AwSunivIntcState),
    .instance_init = suniv_intc_init,
    .class_init = suniv_intc_class_init,
};

static void suniv_intc_register_types(void)
{
    type_register_static(&suniv_intc_info);
}

type_init(suniv_intc_register_types)
