/*
 * Virtual FX2 logic analyzer (Cypress CY7C68013A with sigrok's fx2lafw)
 *
 * For testing "dsomod la" in the emulator. It behaves like the cheap
 * 8-channel analyzers ("Saleae Logic clones") as far as the host sees:
 *
 *   - without firmware it is a bare FX2 (VID:PID 04b4:8613, properties
 *     "vid", "pid"); vendor request 0xA0 writes its RAM, a write of 1 / 0
 *     to CPUCS (0xE600) holds / releases the 8051
 *   - when the 8051 is released with a RAM image that contains fx2lafw's
 *     USB strings ("sigrok", "fx2lafw" in UTF-16), the device disconnects
 *     and comes back after 300 ms with fx2lafw's descriptors: same VID:PID,
 *     manufacturer "sigrok", product "fx2lafw", one vendor interface with
 *     bulk endpoint 0x82 (512 bytes high speed, 64 full speed)
 *   - fx2lafw's vendor commands: 0xB0 firmware version (1.4), 0xB2 chip
 *     revision, 0xB1 start {flags, delay_h, delay_l}: sample clock 48 MHz
 *     (flags bit 6) or 30 MHz, divided by delay + 1; bit 5 = 16-bit
 *     samples. Samples then flow on 0x82 until the next start.
 *   - an image without those strings runs as "unknown firmware": the
 *     device stays as it is, as a real FX2 would with other firmware
 *
 * The samples are a fixed test pattern, a function of the time since the
 * start (sample index / sample rate), so that protocol decoders can be
 * checked at any sample rate:
 *
 *   D0  10 kHz square wave            D1  1 kHz square wave
 *   D2  UART 115200 8N1 "dsomod fx2la\r\n", every 200 bit times
 *   D3  I2C SCL, D4 I2C SDA: 100 kHz, every 1 ms: START, 0xA0 (address
 *       0x50, write), ACK, 0x00, ACK, 0xA5, ACK, STOP
 *   D5  SPI SCLK, D6 MOSI, D7 CS# (mode 0, 1 MHz), every 500 us: CS# low,
 *       0x9F 0x5A, CS# high
 *
 * fx2lafw's GPIF waveform ends when the FIFO (4 x 512 bytes) is full, and
 * the firmware then resets the FIFO: a host that stops reading, or reads
 * too slowly, stops the acquisition until the next start. The samples sent
 * up to there have no gap. The model does the same:
 *   - by default every sample reaches the host, however slowly it reads
 *     (the emulator is much slower than a real scope). The acquisition
 *     stops when a control request comes after the host has not read for
 *     as long as the FIFO takes to fill (2048 samples' time), as a real
 *     FX2 would have stopped by then (dsomod la begins every capture with
 *     the version request), or after 1 s without a read
 *   - with realtime=on the samples are made at the sample rate in QEMU's
 *     virtual time; a host more than 2 KB behind stops the acquisition
 *     (FIFO overflow), counted in the "overflows" property
 *
 * Sample n is taken at virtual time t0 + n / rate, t0 being the start
 * command. Two options tie the analyzer to the scope's FPGA model, for
 * the D0..D7 lanes' EXT sync (docs/LOGIC_ANALYZER.md):
 *   - ext=on: PA1 wired to the scope's EXT trigger input. fx2lafw drives
 *     PA1 low (its LED_OFF) just before it starts the acquisition and high
 *     again at the next tick of its 125 us timer; the model reports these
 *     two edges, at t0 and t0 + 125 us, to /machine/fpga ("ext-fall-ns",
 *     "ext-rise-ns"; ignored if the FPGA model has no such properties).
 *     The LED's blinking every 125 ms during long acquisitions, and the
 *     few microseconds of 8051 code between LED_OFF and the first sample,
 *     are not modelled.
 *   - mirror=on: D1 carries the FPGA model's CH2 square ("freq-millihz",
 *     high in the first half of each period of absolute virtual time), as
 *     if CH2's probe and D1 were on the same signal, instead of the 1 kHz
 *     square counted from the start.
 *
 * Use: -device usb-fx2la[,vid=0x0925,pid=0x3881][,realtime=on][,ext=on][,mirror=on]
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "qemu/osdep.h"
#include <math.h>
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
#include "qom/object.h"

#define TYPE_USB_FX2LA "usb-fx2la"
OBJECT_DECLARE_SIMPLE_TYPE(USBFx2laState, USB_FX2LA)

#define FX2_RAM_SIZE   0x4000      /* CY7C68013A: 16 KB program/data RAM */
#define FX2_CPUCS      0xe600
#define FX2_FIFO       2048        /* EP2: 4 x 512 bytes */
#define FX2_REVID      0x04        /* CY7C68013A rev. C/D */
#define IDLE_STOP_NS   (1000 * SCALE_MS)  /* no IN request this long: stop */

#define CMD_GET_FW_VERSION      0xb0
#define CMD_START               0xb1
#define CMD_GET_REVID_VERSION   0xb2
#define START_FLAGS_WIDE        (1 << 5)
#define START_FLAGS_CLK_48MHZ   (1 << 6)

enum { STR_MANUFACTURER = 1, STR_PRODUCT };

static const USBDescStrings fx2lafw_strings = {
    [STR_MANUFACTURER] = "sigrok",
    [STR_PRODUCT]      = "fx2lafw",
};

/* a bare FX2 has no strings (QEMU reads the table for any index asked for) */
static const USBDescStrings fx2_boot_strings;

/* bare FX2: one vendor interface, no endpoints of interest */
static const USBDescIface fx2_boot_iface = {
    .bInterfaceNumber   = 0,
    .bNumEndpoints      = 0,
    .bInterfaceClass    = 0xff,
    .bInterfaceSubClass = 0xff,
    .bInterfaceProtocol = 0xff,
};

static const USBDescDevice fx2_boot_high = {
    .bcdUSB = 0x0200, .bMaxPacketSize0 = 64, .bNumConfigurations = 1,
    .bDeviceClass = 0xff, .bDeviceSubClass = 0xff, .bDeviceProtocol = 0xff,
    .confs = (USBDescConfig[]) { {
        .bNumInterfaces = 1, .bConfigurationValue = 1,
        .bmAttributes = USB_CFG_ATT_ONE, .bMaxPower = 50,
        .nif = 1, .ifs = &fx2_boot_iface,
    } },
};

static const USBDescDevice fx2_boot_full = {
    .bcdUSB = 0x0200, .bMaxPacketSize0 = 64, .bNumConfigurations = 1,
    .bDeviceClass = 0xff, .bDeviceSubClass = 0xff, .bDeviceProtocol = 0xff,
    .confs = (USBDescConfig[]) { {
        .bNumInterfaces = 1, .bConfigurationValue = 1,
        .bmAttributes = USB_CFG_ATT_ONE, .bMaxPower = 50,
        .nif = 1, .ifs = &fx2_boot_iface,
    } },
};

/* fx2lafw (include/dscr.inc): interface 0, bulk IN 0x82 */
static const USBDescIface lafw_iface_high = {
    .bInterfaceNumber = 0, .bNumEndpoints = 1,
    .bInterfaceClass = 0xff, .bInterfaceSubClass = 0xff, .bInterfaceProtocol = 0xff,
    .eps = (USBDescEndpoint[]) { {
        .bEndpointAddress = USB_DIR_IN | 2,
        .bmAttributes = USB_ENDPOINT_XFER_BULK,
        .wMaxPacketSize = 512,
    } },
};

static const USBDescIface lafw_iface_full = {
    .bInterfaceNumber = 0, .bNumEndpoints = 1,
    .bInterfaceClass = 0xff, .bInterfaceSubClass = 0xff, .bInterfaceProtocol = 0xff,
    .eps = (USBDescEndpoint[]) { {
        .bEndpointAddress = USB_DIR_IN | 2,
        .bmAttributes = USB_ENDPOINT_XFER_BULK,
        .wMaxPacketSize = 64,
    } },
};

static const USBDescDevice lafw_high = {
    .bcdUSB = 0x0200, .bMaxPacketSize0 = 64, .bNumConfigurations = 1,
    .bDeviceClass = 0xff, .bDeviceSubClass = 0xff, .bDeviceProtocol = 0xff,
    .confs = (USBDescConfig[]) { {
        .bNumInterfaces = 1, .bConfigurationValue = 1,
        .bmAttributes = USB_CFG_ATT_ONE, .bMaxPower = 50,
        .nif = 1, .ifs = &lafw_iface_high,
    } },
};

static const USBDescDevice lafw_full = {
    .bcdUSB = 0x0200, .bMaxPacketSize0 = 64, .bNumConfigurations = 1,
    .bDeviceClass = 0xff, .bDeviceSubClass = 0xff, .bDeviceProtocol = 0xff,
    .confs = (USBDescConfig[]) { {
        .bNumInterfaces = 1, .bConfigurationValue = 1,
        .bmAttributes = USB_CFG_ATT_ONE, .bMaxPower = 50,
        .nif = 1, .ifs = &lafw_iface_full,
    } },
};

struct USBFx2laState {
    USBDevice dev;
    /* properties */
    uint16_t vid, pid;
    bool realtime;
    bool ext, mirror;
    uint64_t overflows;

    USBDesc desc_boot, desc_lafw;   /* per device: VID:PID from the properties */
    uint8_t ram[FX2_RAM_SIZE];
    bool cpu_held;
    bool lafw;                      /* fx2lafw runs (after renumeration) */
    QEMUTimer *renum_off, *renum_on;

    /* acquisition */
    bool running;
    bool wide;
    uint64_t rate;                  /* samples per second */
    uint64_t n;                     /* next sample */
    int64_t t0;                     /* virtual time of the start (realtime) */
    int64_t last_in;                /* virtual time of the host's last IN request */
    int64_t fifo_ns;                /* FIFO fill time at this rate */
    uint8_t hi_pending;             /* 16-bit mode: high byte of a sample due */
    double mirror_hz;               /* mirror=on: the FPGA model's signal frequency */
};

/* ------------------------------------------------------------ test pattern */

static int uart_bit(uint64_t t_ns)
{
    static const char msg[] = "dsomod fx2la\r\n";
    const unsigned nchar = sizeof(msg) - 1;
    uint64_t pos = muldiv64(t_ns, 115200, NANOSECONDS_PER_SECOND) % 200;
    if (pos >= nchar * 10) {
        return 1;                               /* idle */
    }
    unsigned c = (unsigned char)msg[pos / 10], b = pos % 10;
    return b == 0 ? 0 : b == 9 ? 1 : (c >> (b - 1)) & 1;
}

/* I2C, 100 kHz: quarter bit periods of 2.5 us, a transaction every 1 ms */
static void i2c_lines(uint64_t t_ns, int *scl, int *sda)
{
    static const uint8_t bytes[3] = { 0xa0, 0x00, 0xa5 };
    unsigned q = (t_ns / 2500) % 400;
    *scl = 1;
    *sda = 1;
    if (q < 2) {
        return;                                 /* idle */
    }
    if (q < 4) {
        *sda = 0;                               /* START: SDA falls, SCL high */
        return;
    }
    unsigned k = (q - 4) / 4, p = (q - 4) % 4;
    if (k < 27) {                               /* 3 x (8 bits + ACK) */
        unsigned byte = k / 9, bit = k % 9;
        *sda = bit == 8 ? 0 : (bytes[byte] >> (7 - bit)) & 1;
        *scl = p >= 2;
        return;
    }
    if (q < 114) {                              /* SCL low, SDA low */
        *scl = 0;
        *sda = 0;
    } else if (q < 116) {                       /* SCL high, SDA low */
        *sda = 0;
    }                                           /* then STOP: SDA rises */
}

/* SPI mode 0, 1 MHz: half periods of 500 ns, a transfer every 500 us */
static void spi_lines(uint64_t t_ns, int *sck, int *mosi, int *cs)
{
    static const uint8_t bytes[2] = { 0x9f, 0x5a };
    unsigned h = (t_ns / 500) % 1000;
    *sck = 0;
    *mosi = 0;
    *cs = 1;
    if (h < 2 || h >= 38) {
        return;
    }
    *cs = 0;
    if (h >= 4 && h < 36) {
        unsigned k = (h - 4) / 2;
        *mosi = (bytes[k / 8] >> (7 - k % 8)) & 1;
        *sck = (h - 4) % 2;
    }
}

static uint8_t fx2la_sample(USBFx2laState *s, uint64_t n)
{
    uint64_t t = muldiv64(n, NANOSECONDS_PER_SECOND, s->rate);
    int scl, sda, sck, mosi, cs, d1 = (t / 500000) & 1;
    i2c_lines(t, &scl, &sda);
    spi_lines(t, &sck, &mosi, &cs);
    if (s->mirror && s->mirror_hz > 0) {
        /* absolute virtual time, sample n exactly (t is rounded to ns) */
        double abs_s = s->t0 * 1e-9 + (double)n / s->rate;
        double ph = fmod(abs_s * s->mirror_hz, 1.0);
        d1 = ph < 0.5;
    }
    return ((t / 50000) & 1) | (d1 << 1) | (uart_bit(t) << 2) |
           (scl << 3) | (sda << 4) | (sck << 5) | (mosi << 6) | (cs << 7);
}

/* ext=on, mirror=on: the scope's FPGA model, if this machine has one */
static Object *fx2la_fpga(void)
{
    return object_resolve_path("/machine/fpga", NULL);
}

static void fx2la_ext_edge(const char *prop, int64_t t_ns)
{
    Object *fpga = fx2la_fpga();

    if (fpga && object_property_find(fpga, prop)) {
        object_property_set_int(fpga, prop, t_ns, NULL);
    }
}

/* ---------------------------------------------------------- renumeration */

static bool image_is_fx2lafw(const uint8_t *ram)
{
    static const uint8_t sigrok[] = { 's', 0, 'i', 0, 'g', 0, 'r', 0, 'o', 0, 'k', 0 };
    static const uint8_t lafw[] = { 'f', 0, 'x', 0, '2', 0, 'l', 0, 'a', 0, 'f', 0, 'w', 0 };
    return memmem(ram, FX2_RAM_SIZE, sigrok, sizeof sigrok) &&
           memmem(ram, FX2_RAM_SIZE, lafw, sizeof lafw);
}

static void fx2la_renum_off(void *opaque)
{
    USBFx2laState *s = opaque;
    USBDevice *dev = USB_DEVICE(s);

    if (dev->attached) {
        usb_device_detach(dev);
    }
    s->lafw = true;
    s->running = false;
    dev->usb_desc = &s->desc_lafw;
    usb_desc_init(dev);
    timer_mod(s->renum_on, qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) + 300);
}

static void fx2la_renum_on(void *opaque)
{
    USBFx2laState *s = opaque;
    USBDevice *dev = USB_DEVICE(s);
    Error *err = NULL;

    if (!dev->attached) {
        usb_device_attach(dev, &err);
        if (err) {
            error_report_err(err);
            return;
        }
    }
    info_report("usb-fx2la: fx2lafw running, %04x:%04x sigrok fx2lafw", s->vid, s->pid);
}

/* ---------------------------------------------------------------- control */

static void fx2la_start(USBFx2laState *s, const uint8_t *d)
{
    uint64_t clk = (d[0] & START_FLAGS_CLK_48MHZ) ? 48000000 : 30000000;
    unsigned delay = (d[1] << 8) | d[2];

    s->rate = clk / (delay + 1);
    s->wide = d[0] & START_FLAGS_WIDE;
    s->n = 0;
    s->hi_pending = 0;
    s->t0 = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    s->last_in = s->t0;
    s->fifo_ns = muldiv64(FX2_FIFO, NANOSECONDS_PER_SECOND, s->rate);
    s->running = true;
    if (s->ext) {
        fx2la_ext_edge("ext-fall-ns", s->t0);           /* LED_OFF, then the start */
        fx2la_ext_edge("ext-rise-ns", s->t0 + 125000);  /* the next timer tick */
    }
    s->mirror_hz = 0;
    if (s->mirror) {
        Object *fpga = fx2la_fpga();

        if (fpga && object_property_find(fpga, "freq-millihz")) {
            s->mirror_hz = object_property_get_uint(fpga, "freq-millihz", NULL) / 1000.0;
        }
    }
    info_report("usb-fx2la: start, %" PRIu64 " samples/s, %d bit%s%s%s", s->rate,
                s->wide ? 16 : 8, s->realtime ? ", realtime" : "",
                s->ext ? ", PA1 to EXT" : "", s->mirror_hz > 0 ? ", D1 = CH2" : "");
}

static void fx2la_handle_control(USBDevice *dev, USBPacket *p, int request,
                                 int value, int index, int length, uint8_t *data)
{
    USBFx2laState *s = USB_FX2LA(dev);
    int ret = usb_desc_handle_control(dev, p, request, value, index, length, data);

    if (ret >= 0) {
        return;
    }
    if (s->running &&
        qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) - s->last_in > s->fifo_ns) {
        s->running = false;     /* the FIFO filled since the last read */
    }
    switch (request) {
    case VendorDeviceOutRequest | 0xa0:         /* firmware load (the chip itself) */
        if (value == FX2_CPUCS && length >= 1) {
            bool hold = data[0] & 1;
            if (s->cpu_held && !hold) {
                if (image_is_fx2lafw(s->ram)) {
                    timer_mod(s->renum_off, qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) + 20);
                } else {
                    info_report("usb-fx2la: 8051 started with unknown firmware");
                }
            }
            s->cpu_held = hold;
        } else if (value + length <= FX2_RAM_SIZE) {
            memcpy(s->ram + value, data, length);
        }
        return;
    case VendorDeviceRequest | CMD_GET_FW_VERSION:
        if (s->lafw && length >= 2) {
            data[0] = 1;
            data[1] = 4;
            p->actual_length = 2;
            return;
        }
        break;
    case VendorDeviceRequest | CMD_GET_REVID_VERSION:
        if (s->lafw && length >= 1) {
            data[0] = FX2_REVID;
            p->actual_length = 1;
            return;
        }
        break;
    case VendorDeviceOutRequest | CMD_START:
        if (s->lafw && length >= 3) {
            fx2la_start(s, data);
            return;
        }
        break;
    }
    p->status = USB_RET_STALL;
}

/* ------------------------------------------------------------------- data */

static void fx2la_handle_data(USBDevice *dev, USBPacket *p)
{
    USBFx2laState *s = USB_FX2LA(dev);
    uint8_t buf[4096];
    size_t len = MIN(p->iov.size, sizeof buf);

    if (p->pid != USB_TOKEN_IN || p->ep->nr != 2 || !s->lafw) {
        p->status = USB_RET_STALL;
        return;
    }
    if (!s->running || s->rate == 0) {
        p->status = USB_RET_NAK;
        return;
    }
    int64_t now = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
    if (now - s->last_in > IDLE_STOP_NS) {
        /* the host stopped reading: the FIFO filled up, the GPIF stopped */
        s->running = false;
        p->status = USB_RET_NAK;
        return;
    }
    s->last_in = now;
    if (s->realtime) {
        /* bytes the FX2 has sampled by now */
        int bps = s->wide ? 2 : 1;
        uint64_t made = muldiv64(now - s->t0, s->rate, NANOSECONDS_PER_SECOND);
        if (made > s->n + FX2_FIFO / bps) {
            s->overflows++;
            s->running = false;
            info_report("usb-fx2la: FIFO overflow after %" PRIu64 " samples, "
                        "acquisition stopped", s->n);
            p->status = USB_RET_NAK;
            return;
        }
        uint64_t avail = (made - s->n) * bps;
        if (avail < 512 && avail < len) {
            p->status = USB_RET_NAK;            /* the FX2 sends whole packets */
            return;
        }
        len = MIN(len, avail);
    }
    for (size_t i = 0; i < len; i++) {
        if (s->wide && s->hi_pending) {
            buf[i] = 0;                         /* D8..D15: not connected */
            s->hi_pending = 0;
            continue;
        }
        buf[i] = fx2la_sample(s, s->n++);
        s->hi_pending = s->wide;
    }
    usb_packet_copy(p, buf, len);
}

static void fx2la_handle_reset(USBDevice *dev)
{
    USBFx2laState *s = USB_FX2LA(dev);

    /* a bus reset does not reset the 8051: fx2lafw keeps running */
    s->running = false;
}

/* -------------------------------------------------------------- lifecycle */

static void fx2la_get_overflows(Object *obj, Visitor *v, const char *name,
                                void *opaque, Error **errp)
{
    USBFx2laState *s = USB_FX2LA(obj);
    visit_type_uint64(v, name, &s->overflows, errp);
}

static void fx2la_realize(USBDevice *dev, Error **errp)
{
    USBFx2laState *s = USB_FX2LA(dev);

    s->desc_boot = (USBDesc) {
        .id = { .idVendor = s->vid, .idProduct = s->pid, .bcdDevice = 0xa001 },
        .full = &fx2_boot_full, .high = &fx2_boot_high, .str = fx2_boot_strings,
    };
    s->desc_lafw = (USBDesc) {
        .id = { .idVendor = s->vid, .idProduct = s->pid, .bcdDevice = 0x0100,
                .iManufacturer = STR_MANUFACTURER, .iProduct = STR_PRODUCT },
        .full = &lafw_full, .high = &lafw_high, .str = fx2lafw_strings,
    };
    dev->usb_desc = &s->desc_boot;
    usb_desc_init(dev);
    s->renum_off = timer_new_ms(QEMU_CLOCK_VIRTUAL, fx2la_renum_off, s);
    s->renum_on = timer_new_ms(QEMU_CLOCK_VIRTUAL, fx2la_renum_on, s);
    object_property_add(OBJECT(dev), "overflows", "uint64", fx2la_get_overflows, NULL, NULL, NULL);
}

static void fx2la_unrealize(USBDevice *dev)
{
    USBFx2laState *s = USB_FX2LA(dev);

    timer_free(s->renum_off);
    timer_free(s->renum_on);
}

static const Property fx2la_properties[] = {
    DEFINE_PROP_UINT16("vid", USBFx2laState, vid, 0x04b4),
    DEFINE_PROP_UINT16("pid", USBFx2laState, pid, 0x8613),
    DEFINE_PROP_BOOL("realtime", USBFx2laState, realtime, false),
    DEFINE_PROP_BOOL("ext", USBFx2laState, ext, false),
    DEFINE_PROP_BOOL("mirror", USBFx2laState, mirror, false),
};

static const VMStateDescription vmstate_usb_fx2la = {
    .name = TYPE_USB_FX2LA,
    .unmigratable = 1,
};

static void fx2la_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    USBDeviceClass *uc = USB_DEVICE_CLASS(klass);

    uc->product_desc   = "Virtual FX2 logic analyzer (fx2lafw)";
    uc->realize        = fx2la_realize;
    uc->handle_attach  = usb_desc_attach;   /* high- or full-speed descriptors */
    uc->unrealize      = fx2la_unrealize;
    uc->handle_reset   = fx2la_handle_reset;
    uc->handle_control = fx2la_handle_control;
    uc->handle_data    = fx2la_handle_data;
    dc->desc = "Virtual FX2 logic analyzer for dsomod la";
    dc->vmsd = &vmstate_usb_fx2la;
    device_class_set_props(dc, fx2la_properties);
    set_bit(DEVICE_CATEGORY_MISC, dc->categories);
}

static const TypeInfo fx2la_info = {
    .name          = TYPE_USB_FX2LA,
    .parent        = TYPE_USB_DEVICE,
    .instance_size = sizeof(USBFx2laState),
    .class_init    = fx2la_class_init,
};

static void fx2la_register_types(void)
{
    type_register_static(&fx2la_info);
}

type_init(fx2la_register_types)
