/*
 * Hantek DSO2C10 / DSO2D10 / DSO2x15 oscilloscope (Allwinner F1C200s)
 *
 * Board: F1C200s with 64 MiB DRAM, 128 MiB SPI NAND on SPI0 CS0
 * (W25N01GV compatible), acquisition FPGA (Gowin GW2A-18) on SPI1 (CS1
 * configuration, CS0 run-time registers), keypad MCU and EEPROM on TWI0,
 * console on UART0, USB OTG. The FPGA model only takes the configuration
 * (CONF_DONE) so far; its run-time port logs traffic and reads zeros. The
 * EEPROM needs a dump (eeprom= machine property).
 *
 * Boot. Without -kernel the machine boots the way the scope does, from the
 * NAND image given with -drive if=mtd,format=raw,file=<128 MiB dump>.
 * Instead of running BROM, SPL and U-Boot it performs what the scope's
 * U-Boot (2020.07, compiled-in environment, no saved env) does:
 *
 *   bootcmd=spi_nand probe 0 40000000;
 *           spi_nand read 80500000 f00000 300000;
 *           spi_nand read 80c00000 d00000 5000;
 *           bootm 80500000 - 80c00000
 *   bootargs=earlyprintk console=ttyS0,115200 ubi.mtd=4
 *            ubi.fm_autoconvert=1 root=ubi0:rootfs rw rootfstype=ubifs
 *
 * i.e. only the first 3 MiB of the kernel partition are read and the
 * legacy uImage is verified exactly like bootm does (magic, header CRC,
 * data CRC over what was read, type checks). A kernel image that the real
 * U-Boot would refuse is refused here as well and the board stops, as the
 * scope would at the U-Boot prompt. This runs on every system reset, so a
 * kernel written to NAND by the guest is what boots after "reboot".
 * -append replaces bootargs.
 *
 * Before that, the boot logo, as the scope's U-Boot (2018.01 sunxi, the
 * builds of 2021 and 2023 alike) sets up its LCD in video_hw_init: a
 * framebuffer at the top of DRAM (800 x 480 RGB565, size rounded up to
 * 4 KiB), filled with black, then 768000 bytes read raw from NAND 0x200000
 * into it ("SPI-NAND: read logo") and shown on DEBE layer 0. The picture is
 * whatever the NAND image holds there; nothing of it is built in here. The
 * kernel's sun4i-drm clears the backend when it binds and shows its own
 * buffer from then on; until then the backend keeps reading that memory,
 * which the booting kernel is free to reuse, as on the scope.
 *
 * With -kernel the usual QEMU direct boot is used (DTB from -dtb).
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "qemu/error-report.h"
#include "qemu/units.h"
#include "qemu/bswap.h"
#include "hw/core/boards.h"
#include "hw/core/qdev-properties.h"
#include "hw/core/qdev-properties-system.h"
#include "hw/arm/allwinner-suniv.h"
#include "hw/arm/boot.h"
#include "hw/arm/machines-qom.h"
#include "hw/block/spi-nand.h"
#include "hw/misc/hantek-dso-fpga.h"
#include "hw/input/hantek-dso-kbd.h"
#include "hw/nvram/eeprom_at24c.h"
#include "hw/ssi/ssi.h"
#include "system/address-spaces.h"
#include "system/block-backend.h"
#include "system/blockdev.h"
#include "system/device_tree.h"
#include "system/reset.h"
#include "system/system.h"
#include <libfdt.h>
#include <zlib.h>

#define DSO_RAM_SIZE        (64 * MiB)

/* scope U-Boot environment */
#define DSO_KERNEL_PART     0x00f00000
#define DSO_KERNEL_READ     0x00300000
#define DSO_KERNEL_RAM      0x80500000
#define DSO_DTB_PART        0x00d00000
#define DSO_DTB_READ        0x00005000
#define DSO_DTB_RAM         0x80c00000
/* bootm relocates the FDT to the top of RAM, below U-Boot itself */
#define DSO_FDT_ADDR        0x83800000
#define DSO_KBD_I2C_ADDR    0x37
#define DSO_KBD_IRQ_PIN     (4 * 32 + 4)        /* PE4 */
#define DSO_FPGA_NCONFIG    (4 * 32 + 5)        /* PE5, gpio133 */
#define DSO_FPGA_CONF_DONE  (4 * 32 + 6)        /* PE6, gpio134 */
#define DSO_FPGA_PE7        (4 * 32 + 7)        /* PE7, gpio135 */
#define DSO_EEPROM_I2C_ADDR 0x50                /* 24C02: model/serial/calibration */
#define DSO_EEPROM_SIZE     256
#define DSO_RTC_I2C_ADDR    0x68                /* an added DS1307/DS3231 module */
#define DSO_BOOTARGS        "earlyprintk console=ttyS0,115200 ubi.mtd=4 " \
                            "ubi.fm_autoconvert=1 root=ubi0:rootfs rw "   \
                            "rootfstype=ubifs"

/* U-Boot's LCD: video_hw_init + the logo read */
#define DSO_LCD_W           800
#define DSO_LCD_H           480
#define DSO_LOGO_PART       0x00200000          /* in mtd0 "boot" */
#define DSO_LOGO_SIZE       (DSO_LCD_W * DSO_LCD_H * 2)
#define DSO_FB_SIZE         ((DSO_LOGO_SIZE + 0xfff) & ~0xfff)
#define DSO_FB_ADDR         (AW_SUNIV_DRAM_BASE + DSO_RAM_SIZE - DSO_FB_SIZE)
#define DEBE_MODCTL         0x800
#define DEBE_BACKCOLOR      0x804
#define DEBE_DISSIZE        0x808
#define DEBE_LAYSIZE0       0x810
#define DEBE_LAYCOOR0       0x820
#define DEBE_LAYLINEWIDTH0  0x840
#define DEBE_LAYFB_L32ADD0  0x850
#define DEBE_LAYFB_H4ADD    0x860
#define DEBE_ATTCTL0_0      0x890
#define DEBE_ATTCTL1_0      0x8a0
#define DEBE_FMT_RGB565     5
#define TCON_GCTL           0x000
#define TCON0_CTL           0x040

#define IH_MAGIC            0x27051956
#define IH_OS_LINUX         5
#define IH_ARCH_ARM         2
#define IH_TYPE_KERNEL      2
#define IH_COMP_NONE        0

typedef struct HantekDsoBoot {
    AwSunivState *soc;
    DeviceState *nand;
    const char *cmdline;
} HantekDsoBoot;

static struct arm_boot_info hantek_dso_binfo = {
    .loader_start = AW_SUNIV_DRAM_BASE,
    .board_id = -1,
};

static void dso_write(hwaddr addr, const void *buf, hwaddr len)
{
    address_space_write(&address_space_memory, addr, MEMTXATTRS_UNSPECIFIED,
                        buf, len);
}

/* Park the CPU in a branch-to-self loop: the scope sits in U-Boot then. */
static void dso_boot_fail(CPUState *cs, const char *msg)
{
    static const uint32_t loop = 0xeafffffe;    /* b . */

    error_report("hantek-dso: U-Boot would stop here: %s", msg);
    dso_write(AW_SUNIV_SRAM_A_BASE, &loop, sizeof(loop));
    cpu_set_pc(cs, AW_SUNIV_SRAM_A_BASE);
}

static void dso_reg(hwaddr addr, uint32_t v)
{
    uint8_t le[4];

    stl_le_p(le, v);
    dso_write(addr, le, sizeof(le));
}

/* U-Boot's video_hw_init and logo read, see the top of the file: the
 * framebuffer's contents (from dso_nand_boot, with the rest of the U-Boot
 * step) */
static void dso_uboot_logo(HantekDsoBoot *b)
{
    g_autofree uint8_t *fb = g_malloc0(DSO_FB_SIZE);

    if (!spi_nand_read_data(b->nand, DSO_LOGO_PART, fb, DSO_LOGO_SIZE)) {
        error_report("hantek-dso: SPI-NAND: read logo: ERROR");
        memset(fb, 0, DSO_FB_SIZE);
    }
    dso_write(DSO_FB_ADDR, fb, DSO_FB_SIZE);
}

/* ... and the display registers. A reset handler of its own, registered
 * once the machine is complete: reset handlers run in the order they were
 * registered, and this one must come after the display's own reset, which
 * clears its registers. */
static void dso_uboot_lcd(void *opaque)
{
    uint64_t dma = DSO_FB_ADDR - AW_SUNIV_DRAM_BASE;  /* DE bus: DRAM at 0 */

    /* backend: layer 0, RGB565, the whole panel; addresses in bits */
    dso_reg(AW_SUNIV_DEBE_BASE + DEBE_DISSIZE,
            (DSO_LCD_H - 1) << 16 | (DSO_LCD_W - 1));
    dso_reg(AW_SUNIV_DEBE_BASE + DEBE_LAYSIZE0,
            (DSO_LCD_H - 1) << 16 | (DSO_LCD_W - 1));
    dso_reg(AW_SUNIV_DEBE_BASE + DEBE_LAYCOOR0, 0);
    dso_reg(AW_SUNIV_DEBE_BASE + DEBE_LAYLINEWIDTH0, DSO_LCD_W * 16);
    dso_reg(AW_SUNIV_DEBE_BASE + DEBE_LAYFB_L32ADD0, (uint32_t)(dma << 3));
    dso_reg(AW_SUNIV_DEBE_BASE + DEBE_LAYFB_H4ADD, (uint32_t)(dma >> 29) & 0xf);
    dso_reg(AW_SUNIV_DEBE_BASE + DEBE_ATTCTL0_0, 0);
    dso_reg(AW_SUNIV_DEBE_BASE + DEBE_ATTCTL1_0, DEBE_FMT_RGB565 << 8);
    dso_reg(AW_SUNIV_DEBE_BASE + DEBE_BACKCOLOR, 0);
    dso_reg(AW_SUNIV_DEBE_BASE + DEBE_MODCTL, BIT(0) | BIT(8));
    /* timing controller on, no interrupts enabled */
    dso_reg(AW_SUNIV_TCON_BASE + TCON0_CTL, BIT(31));
    dso_reg(AW_SUNIV_TCON_BASE + TCON_GCTL, BIT(31));
}

static void dso_uboot_lcd_register(Notifier *n, void *data)
{
    qemu_register_reset(dso_uboot_lcd, NULL);
}

static Notifier dso_uboot_lcd_notifier = {
    .notify = dso_uboot_lcd_register,
};

static void dso_nand_boot(void *opaque)
{
    HantekDsoBoot *b = opaque;
    ARMCPU *cpu = &b->soc->cpu;
    CPUState *cs = CPU(cpu);
    g_autofree uint8_t *kbuf = g_malloc(DSO_KERNEL_READ);
    g_autofree uint8_t *dbuf = g_malloc(DSO_DTB_READ);
    g_autofree uint8_t *fdt = NULL;
    uint32_t magic, hcrc, size, load, ep, dcrc, fdt_size;
    uint8_t os, arch, type, comp;
    char name[33];
    uint8_t hdr[64];

    cpu_reset(cs);

    /* board init: the LCD and its logo come up before bootcmd runs */
    dso_uboot_logo(b);

    /* spi_nand read ... (no bad block handling, like the scope's U-Boot) */
    if (!spi_nand_read_data(b->nand, DSO_KERNEL_PART, kbuf, DSO_KERNEL_READ) ||
        !spi_nand_read_data(b->nand, DSO_DTB_PART, dbuf, DSO_DTB_READ)) {
        dso_boot_fail(cs, "spi_nand read failed");
        return;
    }
    dso_write(DSO_KERNEL_RAM, kbuf, DSO_KERNEL_READ);
    dso_write(DSO_DTB_RAM, dbuf, DSO_DTB_READ);

    /* bootm 80500000: legacy image checks */
    memcpy(hdr, kbuf, sizeof(hdr));
    magic = ldl_be_p(hdr + 0);
    hcrc = ldl_be_p(hdr + 4);
    size = ldl_be_p(hdr + 12);
    load = ldl_be_p(hdr + 16);
    ep = ldl_be_p(hdr + 20);
    dcrc = ldl_be_p(hdr + 24);
    os = hdr[28];
    arch = hdr[29];
    type = hdr[30];
    comp = hdr[31];
    memcpy(name, hdr + 32, 32);
    name[32] = 0;

    if (magic != IH_MAGIC) {
        dso_boot_fail(cs, "Wrong Image Format for bootm command "
                      "(no uImage at NAND 0xf00000)");
        return;
    }
    memset(hdr + 4, 0, 4);
    if (crc32(0, hdr, sizeof(hdr)) != hcrc) {
        dso_boot_fail(cs, "Bad Header Checksum");
        return;
    }
    info_report("hantek-dso: ## Booting kernel from Legacy Image at %08x: "
                "'%s', %u bytes, load %08x, entry %08x",
                DSO_KERNEL_RAM, name, size, load, ep);
    if (size > DSO_KERNEL_READ - sizeof(hdr)) {
        dso_boot_fail(cs, "Bad Data CRC (image is larger than the 3 MiB "
                      "U-Boot reads from the kernel partition)");
        return;
    }
    if (crc32(0, kbuf + sizeof(hdr), size) != dcrc) {
        dso_boot_fail(cs, "Bad Data CRC");
        return;
    }
    if (os != IH_OS_LINUX || arch != IH_ARCH_ARM || type != IH_TYPE_KERNEL) {
        dso_boot_fail(cs, "Wrong Image Type for bootm command");
        return;
    }
    if (comp != IH_COMP_NONE) {
        dso_boot_fail(cs, "compressed legacy images are not emulated");
        return;
    }
    if (load < AW_SUNIV_DRAM_BASE ||
        load + size > AW_SUNIV_DRAM_BASE + DSO_RAM_SIZE) {
        dso_boot_fail(cs, "kernel load address outside DRAM");
        return;
    }
    dso_write(load, kbuf + sizeof(hdr), size);

    /* FDT at 80c00000, 0x5000 bytes were read */
    if (fdt_check_header(dbuf) != 0) {
        dso_boot_fail(cs, "no valid FDT in the dtb partition");
        return;
    }
    fdt_size = fdt_totalsize(dbuf);
    if (fdt_size > DSO_DTB_READ) {
        dso_boot_fail(cs, "FDT larger than the 0x5000 bytes U-Boot reads");
        return;
    }
    fdt_size += 4 * KiB;
    fdt = g_malloc0(fdt_size);
    if (fdt_open_into(dbuf, fdt, fdt_size) != 0 ||
        qemu_fdt_setprop_string(fdt, "/chosen", "bootargs", b->cmdline) < 0) {
        dso_boot_fail(cs, "FDT fixup failed");
        return;
    }
    fdt_pack(fdt);
    dso_write(DSO_FDT_ADDR, fdt, fdt_totalsize(fdt));

    /* Linux ARM boot protocol */
    cpu->env.regs[0] = 0;
    cpu->env.regs[1] = 0xffffffff;
    cpu->env.regs[2] = DSO_FDT_ADDR;
    cpu_set_pc(cs, ep);
}

static char *dso_eeprom_path;          /* -M hantek-dso2c10,eeprom=<file> */

static char *hantek_dso_get_eeprom(Object *obj, Error **errp)
{
    return g_strdup(dso_eeprom_path);
}

static void hantek_dso_set_eeprom(Object *obj, const char *value, Error **errp)
{
    g_free(dso_eeprom_path);
    dso_eeprom_path = g_strdup(value);
}

static bool dso_rtc;                   /* -M hantek-dso2c10,rtc=on */

static bool hantek_dso_get_rtc(Object *obj, Error **errp)
{
    return dso_rtc;
}

static void hantek_dso_set_rtc(Object *obj, bool value, Error **errp)
{
    dso_rtc = value;
}

static void hantek_dso_init(MachineState *machine)
{
    AwSunivState *soc;
    DriveInfo *di;
    DeviceState *nand, *kbd, *fpga, *fpga_cfg;
    SSIBus *spi0, *spi1;

    if (machine->firmware) {
        error_report("hantek-dso: -bios is not supported");
        exit(1);
    }
    if (machine->ram_size != DSO_RAM_SIZE) {
        error_report("hantek-dso: the scope has 64 MiB of RAM (-m 64)");
        exit(1);
    }

    soc = AW_SUNIV(object_new(TYPE_AW_SUNIV));
    object_property_add_child(OBJECT(machine), "soc", OBJECT(soc));
    object_unref(OBJECT(soc));
    /* The scope's LCD has red and blue swapped: phoenix's CH1 is yellow on
     * the real panel and 0x00ffff in the framebuffer. Show the panel. */
    object_property_set_bool(OBJECT(&soc->lcd), "rb-swap", true, &error_fatal);
    qdev_realize(DEVICE(soc), NULL, &error_fatal);

    memory_region_add_subregion(get_system_memory(), AW_SUNIV_DRAM_BASE,
                                machine->ram);

    /* SPI NAND on SPI0 CS0 */
    spi0 = (SSIBus *)qdev_get_child_bus(DEVICE(&soc->spi[0]), "spi");
    nand = qdev_new(TYPE_SPI_NAND);
    di = drive_get(IF_MTD, 0, 0);
    if (di) {
        qdev_prop_set_drive_err(nand, "drive", blk_by_legacy_dinfo(di),
                                &error_fatal);
    }
    qdev_prop_set_uint8(nand, "cs", 0);
    ssi_realize_and_unref(nand, spi0, &error_fatal);
    sysbus_connect_irq(SYS_BUS_DEVICE(&soc->spi[0]), 1,
                       qdev_get_gpio_in_named(nand, SSI_GPIO_CS, 0));

    /*
     * Acquisition FPGA on SPI1: run-time port on CS0 (/dev/spidev1.0),
     * configuration port on CS1 (tn652 driver), CONF_DONE on PE6.
     */
    spi1 = (SSIBus *)qdev_get_child_bus(DEVICE(&soc->spi[1]), "spi");
    fpga = qdev_new(TYPE_HANTEK_DSO_FPGA);
    object_property_add_child(OBJECT(machine), "fpga", OBJECT(fpga));
    qdev_prop_set_uint8(fpga, "cs", 0);
    ssi_realize_and_unref(fpga, spi1, &error_fatal);
    sysbus_connect_irq(SYS_BUS_DEVICE(&soc->spi[1]), 1,
                       qdev_get_gpio_in_named(fpga, SSI_GPIO_CS, 0));
    fpga_cfg = qdev_new(TYPE_HANTEK_DSO_FPGA_CFG);
    object_property_add_child(OBJECT(machine), "fpga-cfg", OBJECT(fpga_cfg));
    qdev_prop_set_uint8(fpga_cfg, "cs", 1);
    ssi_realize_and_unref(fpga_cfg, spi1, &error_fatal);
    sysbus_connect_irq(SYS_BUS_DEVICE(&soc->spi[1]), 2,
                       qdev_get_gpio_in_named(fpga_cfg, SSI_GPIO_CS, 0));
    qdev_connect_gpio_out_named(fpga_cfg, "conf-done", 0,
                                qdev_get_gpio_in_named(DEVICE(&soc->pio), "in",
                                                       DSO_FPGA_CONF_DONE));
    qdev_connect_gpio_out_named(DEVICE(&soc->pio), "out", DSO_FPGA_NCONFIG,
                                qdev_get_gpio_in_named(fpga_cfg, "nconfig", 0));
    qdev_connect_gpio_out_named(DEVICE(&soc->pio), "out", DSO_FPGA_PE7,
                                qdev_get_gpio_in_named(fpga, "pe7", 0));

    /*
     * Front panel MSP430 on TWI0, interrupt on PE4 (rising edge).
     * Scripted keys: qom-set /machine/keypad key "<names>"
     */
    kbd = DEVICE(i2c_slave_new(TYPE_HANTEK_DSO_KBD, DSO_KBD_I2C_ADDR));
    object_property_add_child(OBJECT(machine), "keypad", OBJECT(kbd));
    i2c_slave_realize_and_unref(I2C_SLAVE(kbd), soc->twi0.bus, &error_fatal);
    qdev_connect_gpio_out_named(kbd, "irq", 0,
                                qdev_get_gpio_in_named(DEVICE(&soc->pio), "in",
                                                       DSO_KBD_IRQ_PIN));

    /*
     * 24C02 EEPROM on TWI0, read by phoenix/dsomod through /dev/i2c-0. Only
     * with real contents (-M hantek-dso2c10,eeprom=<file>, run.sh EEPROM=);
     * without it nothing answers at 0x50, as before - a blank EEPROM would
     * feed phoenix bogus calibration data. Not a -drive: the block layer
     * rounds a 256-byte file up to 512 and at24c-eeprom then refuses it.
     * Guest writes last until QEMU exits.
     */
    if (dso_eeprom_path) {
        gchar *ee_data;
        gsize ee_len;
        GError *gerr = NULL;

        if (!g_file_get_contents(dso_eeprom_path, &ee_data, &ee_len, &gerr)) {
            error_report("hantek-dso: eeprom: %s", gerr->message);
            exit(1);
        }
        if (ee_len != DSO_EEPROM_SIZE) {
            error_report("hantek-dso: eeprom: %s is %zu bytes, a 24C02 has %d",
                         dso_eeprom_path, (size_t)ee_len, DSO_EEPROM_SIZE);
            exit(1);
        }
        /* ee_data stays allocated: the EEPROM copies it at realize */
        at24c_eeprom_init_rom(soc->twi0.bus, DSO_EEPROM_I2C_ADDR,
                              DSO_EEPROM_SIZE, (uint8_t *)ee_data, ee_len);
    }

    /*
     * An RTC module someone could add to the scope (not part of it): QEMU's
     * DS1338, which keeps its time as a DS1307 does. It starts with the PC's
     * time in UTC.
     */
    if (dso_rtc) {
        i2c_slave_create_simple(soc->twi0.bus, "ds1338", DSO_RTC_I2C_ADDR);
    }

    if (machine->kernel_filename) {
        hantek_dso_binfo.ram_size = machine->ram_size;
        arm_load_kernel(&soc->cpu, machine, &hantek_dso_binfo);
        return;
    }
    if (!di) {
        error_report("hantek-dso: give a NAND image with "
                     "-drive if=mtd,format=raw,file=... or a -kernel");
        exit(1);
    }

    HantekDsoBoot *boot = g_new0(HantekDsoBoot, 1);
    boot->soc = soc;
    boot->nand = nand;
    boot->cmdline = (machine->kernel_cmdline && machine->kernel_cmdline[0])
                    ? machine->kernel_cmdline : DSO_BOOTARGS;
    qemu_register_reset(dso_nand_boot, boot);
    qemu_add_machine_init_done_notifier(&dso_uboot_lcd_notifier);
}

static void hantek_dso_machine_init(MachineClass *mc)
{
    static const char * const valid_cpu_types[] = {
        ARM_CPU_TYPE_NAME("arm926"),
        NULL
    };

    mc->desc = "Hantek DSO2C10/DSO2D10 oscilloscope (Allwinner F1C200s)";
    mc->init = hantek_dso_init;
    mc->default_cpu_type = ARM_CPU_TYPE_NAME("arm926");
    mc->valid_cpu_types = valid_cpu_types;
    mc->default_ram_size = DSO_RAM_SIZE;
    mc->default_ram_id = "hantek-dso.ram";
    mc->block_default_type = IF_MTD;
    mc->ignore_memory_transaction_failures = true;

    object_class_property_add_bool(OBJECT_CLASS(mc), "rtc",
                                   hantek_dso_get_rtc, hantek_dso_set_rtc);
    object_class_property_set_description(OBJECT_CLASS(mc), "rtc",
        "an added RTC module (DS1338) on TWI0 at 0x68");
    object_class_property_add_str(OBJECT_CLASS(mc), "eeprom",
                                  hantek_dso_get_eeprom, hantek_dso_set_eeprom);
    object_class_property_set_description(OBJECT_CLASS(mc), "eeprom",
        "256-byte 24C02 image for TWI0 0x50 (model/serial/calibration)");
}

DEFINE_MACHINE_ARM("hantek-dso2c10", hantek_dso_machine_init)
