/*
 * Virtual Kingst LA1010 logic analyzer
 *
 * For testing "dsomod la" in the emulator. NOT made from a real LA1010:
 * it follows libsigrok's kingst-la2016 driver, read as a description of
 * the device (what it sends, what it expects back). A driver that works
 * here has read that description correctly, no more.
 *
 *   - first 77a1:01a2 without firmware (iProduct 0); vendor request 0xA0
 *     writes the FX2's RAM, CPUCS (0xE600) holds / releases the 8051.
 *     Released with any image in its RAM, it disconnects and comes back
 *     after 300 ms with iProduct 2: "firmware" runs. Kingst's firmware is
 *     not needed and not checked; the emulator's tests use made-up files.
 *   - EEPROM, request 0xA2: bytes 8..15 hold the model ("magic" property,
 *     default 0x0a: la1010a2) twice, each byte with its complement
 *   - FPGA file: request 0x50 with its length (u32), then bulk OUT 0x02:
 *     the file, zeros up to the next 4 KB. 0x50 read gives 0 when all of
 *     it came and the filling was zeros; 0x10 with value 1 then starts the
 *     FPGA. Registers read 0xff before that.
 *   - registers, request 0x20: run state (reads 0x85e1 halted, 0x85e2
 *     running), PWM enable, capture mode, sampling, channels, threshold
 *   - the stream: capture mode 1, 0x38 (reset), run = 3, 0x30 (start).
 *     Then bulk IN 0x86 gives, for each 16 samples, a 16-bit word for each
 *     enabled channel (bit k = sample k), the channels in rising order.
 *     D0..D7 carry dev-fx2la.c's test pattern, D8..D15 are low. Samples
 *     are made as fast as the host reads.
 *
 * Whatever a real device would not take (a start out of order, a wrong
 * length, a divider of 0) is refused and reported on QEMU's console.
 *
 * Use: -device usb-kingstla[,magic=0x07]
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "qemu/osdep.h"
#include "qapi/error.h"
#include "qemu/bswap.h"
#include "qemu/error-report.h"
#include "qemu/host-utils.h"
#include "qemu/module.h"
#include "qemu/timer.h"
#include "hw/core/qdev-properties.h"
#include "hw/usb/usb.h"
#include "migration/vmstate.h"
#include "desc.h"
#include "la-pattern.h"
#include "qom/object.h"

#define TYPE_USB_KINGSTLA "usb-kingstla"
OBJECT_DECLARE_SIMPLE_TYPE(USBKingstlaState, USB_KINGSTLA)

#define FX2_RAM_SIZE    0x4000
#define FX2_CPUCS       0xe600
#define PAD             4096
#define BASE_CLOCK      800000000u
#define RUN_HALTED      0x85e1
#define RUN_RUNNING     0x85e2

enum { REQ_ENABLE = 0x10, REQ_SPI = 0x20, REQ_START = 0x30, REQ_RESET = 0x38,
       REQ_INIT = 0x50, REQ_EEPROM = 0xa2 };
enum { REG_RUN = 0x00, REG_PWM_EN = 0x02, REG_MODE = 0x03, REG_SAMPLING = 0x10,
       REG_TRIGGER = 0x20, REG_THRESHOLD = 0x68 };

struct USBKingstlaState {
    USBDevice dev;
    uint8_t magic;                  /* property */

    uint32_t ram_bytes;             /* firmware bytes written */
    bool cpu_held;
    bool fw;                        /* Kingst's firmware "runs" */
    QEMUTimer *renum_off, *renum_on;

    uint32_t fpga_size, fpga_got;   /* announced, received (with the filling) */
    bool fpga_bad;                  /* the filling was not zeros, or too much came */
    bool fpga_on;

    uint8_t run, pwm_en, mode;
    uint8_t sampling[16], trigger[16], threshold[4];

    bool streaming;
    uint32_t rate;
    uint64_t n;                     /* next sample */
    uint8_t grp[32];                /* the current 16 samples of all channels */
    unsigned grp_len, grp_pos;
};

/* ------------------------------------------------------------ descriptors */

enum { STR_MANUFACTURER = 1, STR_PRODUCT };

static const USBDescStrings boot_strings = { [STR_MANUFACTURER] = NULL };
static const USBDescStrings fw_strings = {
    [STR_MANUFACTURER] = "emulated Kingst",
    [STR_PRODUCT]      = "emulated LA1010",
};

#define KINGSTLA_IFACE(name, bulk) \
static const USBDescIface name = { \
    .bInterfaceNumber = 0, .bNumEndpoints = 2, \
    .bInterfaceClass = 0xff, .bInterfaceSubClass = 0xff, .bInterfaceProtocol = 0xff, \
    .eps = (USBDescEndpoint[]) { \
        { .bEndpointAddress = USB_DIR_OUT | 2, \
          .bmAttributes = USB_ENDPOINT_XFER_BULK, .wMaxPacketSize = bulk }, \
        { .bEndpointAddress = USB_DIR_IN | 6, \
          .bmAttributes = USB_ENDPOINT_XFER_BULK, .wMaxPacketSize = bulk }, \
    }, \
}
KINGSTLA_IFACE(iface_high, 512);
KINGSTLA_IFACE(iface_full, 64);

#define KINGSTLA_DEVICE(name, iface) \
static const USBDescDevice name = { \
    .bcdUSB = 0x0200, .bMaxPacketSize0 = 64, .bNumConfigurations = 1, \
    .bDeviceClass = 0xff, .bDeviceSubClass = 0xff, .bDeviceProtocol = 0xff, \
    .confs = (USBDescConfig[]) { { \
        .bNumInterfaces = 1, .bConfigurationValue = 1, \
        .bmAttributes = USB_CFG_ATT_ONE, .bMaxPower = 250, \
        .nif = 1, .ifs = &iface, \
    } }, \
}
KINGSTLA_DEVICE(dev_high, iface_high);
KINGSTLA_DEVICE(dev_full, iface_full);

static const USBDesc desc_boot = {
    .id = { .idVendor = 0x77a1, .idProduct = 0x01a2, .bcdDevice = 0x0000 },
    .full = &dev_full, .high = &dev_high, .str = boot_strings,
};
static const USBDesc desc_fw = {
    .id = { .idVendor = 0x77a1, .idProduct = 0x01a2, .bcdDevice = 0x0000,
            .iManufacturer = STR_MANUFACTURER, .iProduct = STR_PRODUCT },
    .full = &dev_full, .high = &dev_high, .str = fw_strings,
};

/* ---------------------------------------------------------- renumeration */

static void kingstla_renum_off(void *opaque)
{
    USBKingstlaState *s = opaque;
    USBDevice *dev = USB_DEVICE(s);

    if (dev->attached) {
        usb_device_detach(dev);
    }
    s->fw = true;
    dev->usb_desc = &desc_fw;
    usb_desc_init(dev);
    timer_mod(s->renum_on, qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) + 300);
}

static void kingstla_renum_on(void *opaque)
{
    USBKingstlaState *s = opaque;
    USBDevice *dev = USB_DEVICE(s);
    Error *err = NULL;

    if (!dev->attached) {
        usb_device_attach(dev, &err);
        if (err) {
            error_report_err(err);
            return;
        }
    }
    info_report("usb-kingstla: firmware (%u bytes) running", s->ram_bytes);
}

/* ------------------------------------------------------------------- FPGA */

static uint32_t kingstla_padded(const USBKingstlaState *s)
{
    return QEMU_ALIGN_UP(s->fpga_size, PAD);
}

static bool kingstla_file_ok(const USBKingstlaState *s)
{
    return s->fpga_size && s->fpga_got == kingstla_padded(s) && !s->fpga_bad;
}

static bool kingstla_start(USBKingstlaState *s)
{
    unsigned div = lduw_le_p(s->sampling + 13);
    uint64_t samples = ldl_le_p(s->sampling) | (uint64_t)s->sampling[4] << 32;
    uint32_t mask = ldl_le_p(s->trigger);

    if (!s->fpga_on || s->run != 3 || s->mode != 1 || !div || !samples || !(mask & 0xffff)) {
        error_report("usb-kingstla: start refused: FPGA %s, run %u, mode %u, divider %u, "
                     "samples %" PRIu64 ", channels %04x", s->fpga_on ? "on" : "off",
                     s->run, s->mode, div, samples, mask);
        return false;
    }
    s->rate = BASE_CLOCK / div;
    s->n = 0;
    s->grp_len = s->grp_pos = 0;
    s->streaming = true;
    info_report("usb-kingstla: start, %u samples/s (divider %u), channels %04x, trigger "
                "%08x, threshold %u/%u", s->rate, div, mask, ldl_le_p(s->trigger + 4),
                lduw_le_p(s->threshold), lduw_le_p(s->threshold + 2));
    return true;
}

static bool kingstla_reg_write(USBKingstlaState *s, int reg, const uint8_t *d, int len)
{
    switch (reg) {
    case REG_RUN:
        if (len != 1 || (d[0] != 0 && d[0] != 3)) {
            break;
        }
        s->run = d[0];
        if (!s->run) {
            if (s->streaming) {
                info_report("usb-kingstla: stop after %" PRIu64 " samples", s->n);
            }
            s->streaming = false;
        }
        return true;
    case REG_PWM_EN:
        s->pwm_en = d[0];
        return len == 1;
    case REG_MODE:
        s->mode = d[0];
        return len == 1;
    case REG_SAMPLING:
        if (len != 16) {
            break;
        }
        memcpy(s->sampling, d, 16);
        return true;
    case REG_TRIGGER:
        if (len != 16) {
            break;
        }
        memcpy(s->trigger, d, 16);
        return true;
    case REG_THRESHOLD:
        if (len != 4) {
            break;
        }
        memcpy(s->threshold, d, 4);
        return true;
    }
    error_report("usb-kingstla: register 0x%02x: write of %d bytes refused", reg, len);
    return false;
}

static void kingstla_eeprom(const USBKingstlaState *s, int addr, int length, uint8_t *data)
{
    for (int i = 0; i < length; i++) {
        int a = addr + i;
        data[i] = 0xff;
        if (a >= 8 && a < 16) {
            uint8_t v = (a & 2) ? 0 : s->magic;
            data[i] = (a & 1) ? (uint8_t)~v : v;
        }
    }
}

/* ---------------------------------------------------------------- control */

static void kingstla_handle_control(USBDevice *dev, USBPacket *p, int request,
                                    int value, int index, int length, uint8_t *data)
{
    USBKingstlaState *s = USB_KINGSTLA(dev);
    int ret = usb_desc_handle_control(dev, p, request, value, index, length, data);

    if (ret >= 0) {
        return;
    }
    if (request == (VendorDeviceOutRequest | 0xa0)) {       /* the chip itself */
        if (value == FX2_CPUCS && length >= 1) {
            bool hold = data[0] & 1;
            if (s->cpu_held && !hold && s->ram_bytes) {
                timer_mod(s->renum_off, qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) + 20);
            }
            if (hold) {
                s->ram_bytes = 0;
            }
            s->cpu_held = hold;
        } else if (s->cpu_held && value + length <= FX2_RAM_SIZE) {
            s->ram_bytes += length;
        } else {
            p->status = USB_RET_STALL;
        }
        return;
    }
    if (!s->fw) {
        p->status = USB_RET_STALL;
        return;
    }
    switch (request) {
    case VendorDeviceRequest | REQ_EEPROM:
        kingstla_eeprom(s, value, length, data);
        p->actual_length = length;
        return;
    case VendorDeviceOutRequest | REQ_INIT:
        if (length != 4) {
            break;
        }
        s->fpga_size = ldl_le_p(data);
        s->fpga_got = 0;
        s->fpga_bad = false;
        s->fpga_on = false;
        s->streaming = false;
        return;
    case VendorDeviceRequest | REQ_INIT:
        if (length < 1) {
            break;
        }
        data[0] = kingstla_file_ok(s) ? 0 : 0xff;
        if (s->fpga_size && data[0]) {
            error_report("usb-kingstla: FPGA file: %u bytes announced, %u of %u came%s",
                         s->fpga_size, s->fpga_got, kingstla_padded(s),
                         s->fpga_bad ? ", filling not zero" : "");
        }
        p->actual_length = 1;
        return;
    case VendorDeviceOutRequest | REQ_ENABLE:
        if (value == 1 && kingstla_file_ok(s)) {
            if (!s->fpga_on) {
                info_report("usb-kingstla: FPGA file (%u bytes) started", s->fpga_size);
            }
            s->fpga_on = true;
        }
        return;
    case VendorDeviceRequest | REQ_SPI:
        memset(data, 0xff, length);
        if (s->fpga_on) {
            memset(data, 0, length);
            if (value == REG_RUN && length >= 2) {
                stw_le_p(data, s->streaming ? RUN_RUNNING : RUN_HALTED);
            } else if (value == REG_PWM_EN && length >= 1) {
                data[0] = s->pwm_en;
            }
        }
        p->actual_length = length;
        return;
    case VendorDeviceOutRequest | REQ_SPI:
        if (s->fpga_on && length >= 1 && kingstla_reg_write(s, value, data, length)) {
            return;
        }
        break;
    case VendorDeviceOutRequest | REQ_RESET:
        s->streaming = false;
        return;
    case VendorDeviceOutRequest | REQ_START:
        if (kingstla_start(s)) {
            return;
        }
        break;
    }
    p->status = USB_RET_STALL;
}

/* ------------------------------------------------------------------- data */

/* the next 16 samples: one word for each enabled channel */
static void kingstla_group(USBKingstlaState *s)
{
    uint32_t mask = ldl_le_p(s->trigger);
    uint16_t word[16] = { 0 };

    for (int k = 0; k < 16; k++) {
        uint8_t v = la_pattern(muldiv64(s->n + k, NANOSECONDS_PER_SECOND, s->rate));
        for (int c = 0; c < 8; c++) {
            word[c] |= ((v >> c) & 1) << k;
        }
    }
    s->n += 16;
    s->grp_len = s->grp_pos = 0;
    for (int c = 0; c < 16; c++) {
        if (mask & (1u << c)) {
            stw_le_p(s->grp + s->grp_len, word[c]);
            s->grp_len += 2;
        }
    }
}

static void kingstla_handle_data(USBDevice *dev, USBPacket *p)
{
    USBKingstlaState *s = USB_KINGSTLA(dev);
    uint8_t buf[4096];
    size_t left = p->iov.size;

    if (s->fw && p->pid == USB_TOKEN_OUT && p->ep->nr == 2 && s->fpga_size && !s->fpga_on) {
        while (left) {
            size_t len = MIN(left, sizeof buf);
            usb_packet_copy(p, buf, len);
            for (size_t i = 0; i < len; i++, s->fpga_got++) {
                if (s->fpga_got >= kingstla_padded(s) || (s->fpga_got >= s->fpga_size && buf[i])) {
                    s->fpga_bad = true;
                }
            }
            left -= len;
        }
        return;
    }
    if (!s->fw || p->pid != USB_TOKEN_IN || p->ep->nr != 6) {
        p->status = USB_RET_STALL;
        return;
    }
    if (!s->streaming) {
        p->status = USB_RET_NAK;
        return;
    }
    while (left) {
        size_t len = MIN(left, sizeof buf);
        for (size_t i = 0; i < len; i++) {
            if (s->grp_pos == s->grp_len) {
                kingstla_group(s);
            }
            buf[i] = s->grp[s->grp_pos++];
        }
        usb_packet_copy(p, buf, len);
        left -= len;
    }
}

static void kingstla_handle_reset(USBDevice *dev)
{
    /* a bus reset resets neither the 8051 nor the FPGA */
    USB_KINGSTLA(dev)->streaming = false;
}

/* -------------------------------------------------------------- lifecycle */

static void kingstla_realize(USBDevice *dev, Error **errp)
{
    USBKingstlaState *s = USB_KINGSTLA(dev);

    dev->usb_desc = &desc_boot;
    usb_desc_init(dev);
    s->renum_off = timer_new_ms(QEMU_CLOCK_VIRTUAL, kingstla_renum_off, s);
    s->renum_on = timer_new_ms(QEMU_CLOCK_VIRTUAL, kingstla_renum_on, s);
}

static void kingstla_unrealize(USBDevice *dev)
{
    USBKingstlaState *s = USB_KINGSTLA(dev);

    timer_free(s->renum_off);
    timer_free(s->renum_on);
}

static const Property kingstla_properties[] = {
    DEFINE_PROP_UINT8("magic", USBKingstlaState, magic, 0x0a),
};

static const VMStateDescription vmstate_usb_kingstla = {
    .name = TYPE_USB_KINGSTLA,
    .unmigratable = 1,
};

static void kingstla_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    USBDeviceClass *uc = USB_DEVICE_CLASS(klass);

    uc->product_desc   = "Virtual Kingst LA1010 logic analyzer";
    uc->realize        = kingstla_realize;
    uc->handle_attach  = usb_desc_attach;
    uc->unrealize      = kingstla_unrealize;
    uc->handle_reset   = kingstla_handle_reset;
    uc->handle_control = kingstla_handle_control;
    uc->handle_data    = kingstla_handle_data;
    dc->desc = "Virtual Kingst LA1010 logic analyzer for dsomod la";
    dc->vmsd = &vmstate_usb_kingstla;
    device_class_set_props(dc, kingstla_properties);
    set_bit(DEVICE_CATEGORY_MISC, dc->categories);
}

static const TypeInfo kingstla_info = {
    .name          = TYPE_USB_KINGSTLA,
    .parent        = TYPE_USB_DEVICE,
    .instance_size = sizeof(USBKingstlaState),
    .class_init    = kingstla_class_init,
};

static void kingstla_register_types(void)
{
    type_register_static(&kingstla_info);
}

type_init(kingstla_register_types)
