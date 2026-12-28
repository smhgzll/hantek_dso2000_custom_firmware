/*
 * Virtual Sipeed SLogic8 U2 (Combo 8) logic analyzer
 *
 * For testing "dsomod la" in the emulator. It was written from Sipeed's
 * description of the protocol (slogic-protocol.md in its SLogic repository),
 * not from a real analyzer:
 *
 *   - 359f:3000 (property "pid": 0x0300 with older firmware), one vendor
 *     interface with bulk endpoint 0x81, no firmware to load
 *   - vendor request 0xB1 {rate in MHz (16 bits), channels, pattern} starts
 *     the samples; refused with a rate or a number of channels that the real
 *     one does not have. A new start begins again at sample 0.
 *   - 8 channels: a byte is a sample, bit 0 = D0. No header, no stop: the
 *     samples go on until the host has not read for 100 ms (realtime: 1 s).
 *
 * The lines carry the test pattern of dev-fx2la.c (la-pattern.h), a function
 * of the time since the start.
 *
 *   - by default every sample reaches the host, however slowly it reads
 *     (the emulator is much slower than a real scope)
 *   - with realtime=on the samples are made at the sample rate in QEMU's
 *     virtual time, and what does not fit into the buffer ("fifo" bytes) is
 *     lost without a word, as on the real one. The "lost" property counts
 *     these samples since the last start, "lost-at" is the first one.
 *   - with deaf=N the first N starts are ignored, "starts" counts them all
 *
 * Use: -device usb-slogicla[,pid=0x0300][,realtime=on][,fifo=16384][,deaf=1]
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "qemu/osdep.h"
#include "qapi/error.h"
#include "qapi/visitor.h"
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

#define TYPE_USB_SLOGICLA "usb-slogicla"
OBJECT_DECLARE_SIMPLE_TYPE(USBSlogiclaState, USB_SLOGICLA)

#define CMD_START      0xb1
#define IDLE_STOP_MS   100      /* no IN request this long: stop */
#define IDLE_STOP_RT   1000     /* the same with realtime=on: a late host is to lose samples */

enum { STR_MANUFACTURER = 1, STR_PRODUCT };

static const USBDescStrings slogicla_strings = {
    [STR_MANUFACTURER] = "emulated Sipeed",
    [STR_PRODUCT]      = "SLogic8 U2",
};

#define SLOGICLA_IFACE(name, bulk) \
static const USBDescIface name = { \
    .bInterfaceNumber = 0, .bNumEndpoints = 1, \
    .bInterfaceClass = 0xff, .bInterfaceSubClass = 0xff, .bInterfaceProtocol = 0xff, \
    .eps = (USBDescEndpoint[]) { { \
        .bEndpointAddress = USB_DIR_IN | 1, \
        .bmAttributes = USB_ENDPOINT_XFER_BULK, \
        .wMaxPacketSize = bulk, \
    } }, \
}
SLOGICLA_IFACE(iface_high, 512);
SLOGICLA_IFACE(iface_full, 64);

#define SLOGICLA_DEVICE(name, iface) \
static const USBDescDevice name = { \
    .bcdUSB = 0x0200, .bMaxPacketSize0 = 64, .bNumConfigurations = 1, \
    .bDeviceClass = 0, .bDeviceSubClass = 0, .bDeviceProtocol = 0, \
    .confs = (USBDescConfig[]) { { \
        .bNumInterfaces = 1, .bConfigurationValue = 1, \
        .bmAttributes = USB_CFG_ATT_ONE, .bMaxPower = 50, \
        .nif = 1, .ifs = &iface, \
    } }, \
}
SLOGICLA_DEVICE(dev_high, iface_high);
SLOGICLA_DEVICE(dev_full, iface_full);

struct USBSlogiclaState {
    USBDevice dev;
    /* properties */
    uint16_t pid;
    bool realtime;
    uint32_t fifo;
    uint32_t deaf;
    uint64_t lost, lost_at, starts;

    USBDesc desc;               /* per device: the PID from the property */
    bool running;
    uint64_t rate;              /* samples per second */
    uint64_t n;                 /* next sample */
    int64_t t0;                 /* virtual time of the start */
    int64_t last_in;            /* virtual time of the host's last IN request */
};

/* the rates with 8, 4 and 2 channels, MHz */
static bool slogicla_can(unsigned mhz, unsigned channels)
{
    static const uint8_t rates[] = { 1, 2, 4, 5, 8, 10, 16, 20, 32, 40, 80, 160 };
    unsigned max = channels == 8 ? 40 : channels == 4 ? 80 : channels == 2 ? 160 : 0;

    for (size_t i = 0; i < sizeof rates; i++) {
        if (rates[i] == mhz) {
            return mhz <= max;
        }
    }
    return false;
}

static void slogicla_handle_control(USBDevice *dev, USBPacket *p, int request,
                                    int value, int index, int length, uint8_t *data)
{
    USBSlogiclaState *s = USB_SLOGICLA(dev);
    int ret = usb_desc_handle_control(dev, p, request, value, index, length, data);

    if (ret >= 0) {
        return;
    }
    if (request == (VendorDeviceOutRequest | CMD_START) && length == 4 && !value && !index) {
        unsigned mhz = lduw_le_p(data);

        /* only what dsomod uses: 8 channels, the inputs */
        if (slogicla_can(mhz, data[2]) && data[2] == 8 && data[3] == 0) {
            s->starts++;
            if (s->deaf) {
                s->deaf--;
                info_report("usb-slogicla: this start is ignored (deaf)");
                return;
            }
            s->rate = mhz * 1000000ULL;
            s->n = 0;
            s->lost = s->lost_at = 0;
            s->t0 = s->last_in = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
            s->running = true;
            info_report("usb-slogicla: start, %u MHz, %u channels%s", mhz, data[2],
                        s->realtime ? ", realtime" : "");
            return;
        }
        error_report("usb-slogicla: start refused: %u MHz, %u channels, pattern %u",
                     mhz, data[2], data[3]);
    } else {
        error_report("usb-slogicla: request 0x%04x (value %d, index %d, %d bytes) refused",
                     request, value, index, length);
    }
    p->status = USB_RET_STALL;
}

static void slogicla_handle_data(USBDevice *dev, USBPacket *p)
{
    USBSlogiclaState *s = USB_SLOGICLA(dev);
    uint8_t buf[4096];
    size_t left = p->iov.size;
    int64_t now = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);

    if (p->pid != USB_TOKEN_IN || p->ep->nr != 1) {
        p->status = USB_RET_STALL;
        return;
    }
    if (s->running && now - s->last_in > (s->realtime ? IDLE_STOP_RT : IDLE_STOP_MS) * SCALE_MS) {
        s->running = false;
    }
    if (!s->running) {
        p->status = USB_RET_NAK;
        return;
    }
    if (s->realtime) {
        uint64_t made = muldiv64(now - s->t0, s->rate, NANOSECONDS_PER_SECOND);

        if (made > s->n + s->fifo) {            /* no room: the oldest ones are gone */
            if (!s->lost) {
                s->lost_at = s->n;
            }
            s->lost += made - s->fifo - s->n;
            s->n = made - s->fifo;
        }
        if (made - s->n < MIN(left, 512)) {
            p->status = USB_RET_NAK;            /* whole packets only */
            return;
        }
        left = MIN(left, made - s->n);
    }
    s->last_in = now;
    while (left) {
        size_t len = MIN(left, sizeof buf);

        for (size_t i = 0; i < len; i++) {
            buf[i] = la_pattern(muldiv64(s->n++, NANOSECONDS_PER_SECOND, s->rate));
        }
        usb_packet_copy(p, buf, len);
        left -= len;
    }
}

static void slogicla_handle_reset(USBDevice *dev)
{
    USB_SLOGICLA(dev)->running = false;
}

static void slogicla_realize(USBDevice *dev, Error **errp)
{
    USBSlogiclaState *s = USB_SLOGICLA(dev);

    s->desc = (USBDesc) {
        .id = { .idVendor = 0x359f, .idProduct = s->pid, .bcdDevice = 0x0100,
                .iManufacturer = STR_MANUFACTURER, .iProduct = STR_PRODUCT },
        .full = &dev_full, .high = &dev_high, .str = slogicla_strings,
    };
    dev->usb_desc = &s->desc;
    usb_desc_init(dev);
}

static void slogicla_init(Object *obj)
{
    USBSlogiclaState *s = USB_SLOGICLA(obj);

    object_property_add_uint64_ptr(obj, "lost", &s->lost, OBJ_PROP_FLAG_READWRITE);
    object_property_add_uint64_ptr(obj, "lost-at", &s->lost_at, OBJ_PROP_FLAG_READ);
    object_property_add_uint64_ptr(obj, "starts", &s->starts, OBJ_PROP_FLAG_READ);
}

static const Property slogicla_properties[] = {
    DEFINE_PROP_UINT16("pid", USBSlogiclaState, pid, 0x3000),
    DEFINE_PROP_BOOL("realtime", USBSlogiclaState, realtime, false),
    DEFINE_PROP_UINT32("fifo", USBSlogiclaState, fifo, 16384),
    DEFINE_PROP_UINT32("deaf", USBSlogiclaState, deaf, 0),
};

static const VMStateDescription vmstate_usb_slogicla = {
    .name = TYPE_USB_SLOGICLA,
    .unmigratable = 1,
};

static void slogicla_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    USBDeviceClass *uc = USB_DEVICE_CLASS(klass);

    uc->product_desc   = "Virtual Sipeed SLogic8 U2 logic analyzer";
    uc->realize        = slogicla_realize;
    uc->handle_attach  = usb_desc_attach;
    uc->handle_reset   = slogicla_handle_reset;
    uc->handle_control = slogicla_handle_control;
    uc->handle_data    = slogicla_handle_data;
    dc->desc = "Virtual Sipeed SLogic8 U2 for dsomod la";
    dc->vmsd = &vmstate_usb_slogicla;
    device_class_set_props(dc, slogicla_properties);
    set_bit(DEVICE_CATEGORY_MISC, dc->categories);
}

static const TypeInfo slogicla_info = {
    .name          = TYPE_USB_SLOGICLA,
    .parent        = TYPE_USB_DEVICE,
    .instance_size = sizeof(USBSlogiclaState),
    .instance_init = slogicla_init,
    .class_init    = slogicla_class_init,
};

static void slogicla_register_types(void)
{
    type_register_static(&slogicla_info);
}

type_init(slogicla_register_types)
