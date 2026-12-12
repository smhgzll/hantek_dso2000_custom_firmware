/*
 * Allwinner suniv family SoC (F1C100s / F1C200s, ARM926EJ-S)
 *
 * Memory map and interrupt numbers follow the F1C100s user manual and the
 * device tree of the Hantek DSO2x1x scopes (dtb partition of their NAND).
 *
 * Implemented: CPU, SRAM, BROM area, interrupt controller, CCU, PIO,
 * timers (A10 compatible), watchdog (sun6i compatible, does the system
 * reset), SPI0/SPI1 (sun6i compatible), TWI0, UART0..2 (16550 with
 * 32-bit register stride, like the DesignWare APB UART), display
 * backend + TCON (framebuffer on the QEMU console, vblank interrupt).
 * Everything else is mapped as "unimplemented" so that probes read 0 and
 * accesses are logged with -d unimp.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "qemu/module.h"
#include "qemu/units.h"
#include "hw/core/qdev.h"
#include "hw/core/qdev-properties.h"
#include "hw/core/sysbus.h"
#include "hw/char/serial-mm.h"
#include "hw/misc/unimp.h"
#include "system/system.h"
#include "system/address-spaces.h"
#include "hw/arm/allwinner-suniv.h"
#include "target/arm/cpu-qom.h"
#include "target/arm/cpu.h"
#include "qapi/error.h"
#include "qapi/visitor.h"
#include "qemu/timer.h"

static const struct {
    const char *name;
    hwaddr base;
    hwaddr size;
} suniv_unimplemented[] = {
    { "sysctrl",    0x01c00000, 0x1000 },
    { "dramc",      0x01c01000, 0x1000 },
    { "dma",        0x01c02000, 0x1000 },
    { "tve",        0x01c0a000, 0x1000 },
    { "tvd",        0x01c0b000, 0x1000 },
    { "ve",         0x01c0e000, 0x1000 },
    { "mmc0",       0x01c0f000, 0x1000 },
    { "mmc1",       0x01c10000, 0x1000 },
    { "pwm",        0x01c21000, 0x400 },
    { "owa",        0x01c21400, 0x400 },
    { "rsb",        0x01c21800, 0x400 },
    { "daudio",     0x01c22000, 0x400 },
    { "cir",        0x01c22c00, 0x400 },
    { "keyadc",     0x01c23400, 0x400 },
    { "codec",      0x01c23c00, 0x400 },
    { "tp",         0x01c24800, 0x400 },
    { "twi1",       0x01c27400, 0x400 },
    { "twi2",       0x01c27800, 0x400 },
    { "csi",        0x01cb0000, 0x1000 },
    { "defe",       0x01e00000, 0x20000 },
    { "deinterlace", 0x01e70000, 0x10000 },
};

/*
 * A profiler for benchmarks (suniv/tools/perf.py prof): with "pc-sample-us"
 * set, the program counter is noted every so many guest microseconds;
 * "pc-samples" gives what was noted (pc:mode in hex) and empties the list.
 */
static void suniv_pc_note(CPUState *cpu, run_on_cpu_data data)
{
    AwSunivState *s = data.host_ptr;
    CPUARMState *env = &ARM_CPU(cpu)->env;

    if (s->pc_n < AW_SUNIV_PC_SAMPLES) {
        s->pc_buf[s->pc_n][0] = env->regs[15];
        s->pc_buf[s->pc_n++][1] = cpsr_read(env) & CPSR_M;
    }
}

static void suniv_pc_tick(void *opaque)
{
    AwSunivState *s = opaque;

    async_run_on_cpu(CPU(&s->cpu), suniv_pc_note, RUN_ON_CPU_HOST_PTR(s));
    timer_mod(s->pc_timer, qemu_clock_get_us(QEMU_CLOCK_VIRTUAL) + s->pc_us);
}

static void suniv_set_pc_us(Object *obj, Visitor *v, const char *name,
                            void *opaque, Error **errp)
{
    AwSunivState *s = AW_SUNIV(obj);
    uint32_t us;

    if (!visit_type_uint32(v, name, &us, errp)) {
        return;
    }
    s->pc_us = us;
    s->pc_n = 0;
    if (us) {
        timer_mod(s->pc_timer, qemu_clock_get_us(QEMU_CLOCK_VIRTUAL) + us);
    } else {
        timer_del(s->pc_timer);
    }
}

static char *suniv_get_pcs(Object *obj, Error **errp)
{
    AwSunivState *s = AW_SUNIV(obj);
    GString *str = g_string_new(NULL);

    for (uint32_t i = 0; i < s->pc_n; i++) {
        g_string_append_printf(str, "%x:%x ", s->pc_buf[i][0], s->pc_buf[i][1]);
    }
    s->pc_n = 0;
    return g_string_free(str, false);
}

static void aw_suniv_init(Object *obj)
{
    AwSunivState *s = AW_SUNIV(obj);

    s->pc_timer = timer_new_us(QEMU_CLOCK_VIRTUAL, suniv_pc_tick, s);
    object_property_add(obj, "pc-sample-us", "uint32", NULL, suniv_set_pc_us,
                        NULL, NULL);
    object_property_add_str(obj, "pc-samples", suniv_get_pcs, NULL);

    object_initialize_child(obj, "cpu", &s->cpu, ARM_CPU_TYPE_NAME("arm926"));
    object_initialize_child(obj, "intc", &s->intc, TYPE_AW_SUNIV_INTC);
    object_initialize_child(obj, "ccu", &s->ccu, TYPE_AW_SUNIV_CCU);
    object_initialize_child(obj, "pio", &s->pio, TYPE_AW_SUNIV_PIO);
    object_initialize_child(obj, "timer", &s->timer, TYPE_AW_A10_PIT);
    object_initialize_child(obj, "wdt", &s->wdt, TYPE_AW_WDT_SUN6I);
    for (int i = 0; i < AW_SUNIV_NUM_SPI; i++) {
        object_initialize_child(obj, "spi[*]", &s->spi[i], TYPE_AW_SUN6I_SPI);
    }
    object_initialize_child(obj, "twi0", &s->twi0, TYPE_AW_I2C_SUN6I);
    object_initialize_child(obj, "lcd", &s->lcd, TYPE_AW_SUNIV_LCD);
    object_initialize_child(obj, "usb", &s->usb, TYPE_AW_SUNIV_MUSB);
}

static void aw_suniv_realize(DeviceState *dev, Error **errp)
{
    AwSunivState *s = AW_SUNIV(dev);
    SysBusDevice *sbd;

    /* The BROM lives at 0xffff0000 and the core starts there (VINITHI) */
    object_property_set_bool(OBJECT(&s->cpu), "reset-hivecs", true,
                             &error_abort);
    if (!qdev_realize(DEVICE(&s->cpu), NULL, errp)) {
        return;
    }

    /* Interrupt controller */
    sbd = SYS_BUS_DEVICE(&s->intc);
    if (!sysbus_realize(sbd, errp)) {
        return;
    }
    sysbus_mmio_map(sbd, 0, AW_SUNIV_INTC_BASE);
    sysbus_connect_irq(sbd, 0, qdev_get_gpio_in(DEVICE(&s->cpu), ARM_CPU_IRQ));
    sysbus_connect_irq(sbd, 1, qdev_get_gpio_in(DEVICE(&s->cpu), ARM_CPU_FIQ));
    qdev_pass_gpios(DEVICE(&s->intc), dev, NULL);

    /* Internal memories */
    memory_region_init_ram(&s->sram_a, OBJECT(dev), "suniv.sram-a",
                           AW_SUNIV_SRAM_A_SIZE, &error_fatal);
    memory_region_add_subregion(get_system_memory(), AW_SUNIV_SRAM_A_BASE,
                                &s->sram_a);
    memory_region_init_ram(&s->sram_d, OBJECT(dev), "suniv.sram-d",
                           AW_SUNIV_SRAM_D_SIZE, &error_fatal);
    memory_region_add_subregion(get_system_memory(), AW_SUNIV_SRAM_D_BASE,
                                &s->sram_d);
    memory_region_init_rom(&s->brom, OBJECT(dev), "suniv.brom",
                           AW_SUNIV_BROM_SIZE, &error_fatal);
    memory_region_add_subregion(get_system_memory(), AW_SUNIV_BROM_BASE,
                                &s->brom);

    for (size_t i = 0; i < ARRAY_SIZE(suniv_unimplemented); i++) {
        create_unimplemented_device(suniv_unimplemented[i].name,
                                    suniv_unimplemented[i].base,
                                    suniv_unimplemented[i].size);
    }

    /* Clock control unit, port controller */
    if (!sysbus_realize(SYS_BUS_DEVICE(&s->ccu), errp)) {
        return;
    }
    sysbus_mmio_map(SYS_BUS_DEVICE(&s->ccu), 0, AW_SUNIV_CCU_BASE);
    if (!sysbus_realize(SYS_BUS_DEVICE(&s->pio), errp)) {
        return;
    }
    sysbus_mmio_map(SYS_BUS_DEVICE(&s->pio), 0, AW_SUNIV_PIO_BASE);
    for (int i = 0; i < AW_SUNIV_PIO_EINT_BANKS; i++) {
        sysbus_connect_irq(SYS_BUS_DEVICE(&s->pio), i,
                           qdev_get_gpio_in(dev, AW_SUNIV_IRQ_PIOD + i));
    }

    /* Timers: clock source 0 = LOSC 32768 Hz, 1 = OSC24M */
    qdev_prop_set_uint32(DEVICE(&s->timer), "clk0-freq", 32768);
    qdev_prop_set_uint32(DEVICE(&s->timer), "clk1-freq", 24000000);
    sbd = SYS_BUS_DEVICE(&s->timer);
    if (!sysbus_realize(sbd, errp)) {
        return;
    }
    sysbus_mmio_map(sbd, 0, AW_SUNIV_TIMER_BASE);
    for (int i = 0; i < 3; i++) {
        sysbus_connect_irq(sbd, i,
                           qdev_get_gpio_in(dev, AW_SUNIV_IRQ_TIMER0 + i));
    }

    /* Watchdog sits inside the timer block, map it on top */
    if (!sysbus_realize(SYS_BUS_DEVICE(&s->wdt), errp)) {
        return;
    }
    sysbus_mmio_map_overlap(SYS_BUS_DEVICE(&s->wdt), 0, AW_SUNIV_WDT_BASE, 1);

    /* SPI */
    for (int i = 0; i < AW_SUNIV_NUM_SPI; i++) {
        sbd = SYS_BUS_DEVICE(&s->spi[i]);
        if (!sysbus_realize(sbd, errp)) {
            return;
        }
        sysbus_mmio_map(sbd, 0, i ? AW_SUNIV_SPI1_BASE : AW_SUNIV_SPI0_BASE);
        sysbus_connect_irq(sbd, 0, qdev_get_gpio_in(dev, i ? AW_SUNIV_IRQ_SPI1
                                                         : AW_SUNIV_IRQ_SPI0));
    }

    /* TWI0 */
    sbd = SYS_BUS_DEVICE(&s->twi0);
    if (!sysbus_realize(sbd, errp)) {
        return;
    }
    sysbus_mmio_map(sbd, 0, AW_SUNIV_TWI0_BASE);
    sysbus_connect_irq(sbd, 0, qdev_get_gpio_in(dev, AW_SUNIV_IRQ_TWI0));

    /* Display: TCON (timing, vblank irq) + DEBE (layers) */
    sbd = SYS_BUS_DEVICE(&s->lcd);
    if (!sysbus_realize(sbd, errp)) {
        return;
    }
    sysbus_mmio_map(sbd, 0, AW_SUNIV_TCON_BASE);
    sysbus_mmio_map(sbd, 1, AW_SUNIV_DEBE_BASE);
    sysbus_connect_irq(sbd, 0, qdev_get_gpio_in(dev, AW_SUNIV_IRQ_TCON));

    /* USB OTG (MUSB, host role) + its PHY control registers */
    sbd = SYS_BUS_DEVICE(&s->usb);
    if (!sysbus_realize(sbd, errp)) {
        return;
    }
    sysbus_mmio_map(sbd, 0, AW_SUNIV_USB_BASE);
    sysbus_mmio_map(sbd, 1, AW_SUNIV_USBPHY_BASE);
    sysbus_connect_irq(sbd, 0, qdev_get_gpio_in(dev, AW_SUNIV_IRQ_USB));

    /* UARTs: 16550 compatible, registers on a 4-byte stride */
    for (int i = 0; i < AW_SUNIV_NUM_UARTS; i++) {
        serial_mm_init(get_system_memory(), AW_SUNIV_UART0_BASE + i * 0x400,
                       2, qdev_get_gpio_in(dev, AW_SUNIV_IRQ_UART0 + i),
                       115200, serial_hd(i), DEVICE_LITTLE_ENDIAN);
    }
}

static void aw_suniv_class_init(ObjectClass *oc, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(oc);

    dc->realize = aw_suniv_realize;
    /* Reason: uses serial_hd() in realize */
    dc->user_creatable = false;
}

static const TypeInfo aw_suniv_type_info = {
    .name = TYPE_AW_SUNIV,
    .parent = TYPE_DEVICE,
    .instance_size = sizeof(AwSunivState),
    .instance_init = aw_suniv_init,
    .class_init = aw_suniv_class_init,
};

static void aw_suniv_register_types(void)
{
    type_register_static(&aw_suniv_type_info);
}

type_init(aw_suniv_register_types)
