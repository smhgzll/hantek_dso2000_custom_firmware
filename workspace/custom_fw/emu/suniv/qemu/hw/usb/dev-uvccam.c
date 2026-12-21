/*
 * Virtual USB microscope camera (UVC 1.0, Motion-JPEG)
 *
 * For testing dsomod's Camera screen in the emulator (docs/CAMERA.md). To
 * the host it looks like the cheap cameras with a Jieli chip: high speed,
 * one format (Motion-JPEG, 640 x 480, 30 and 15 pictures a second), a
 * status endpoint (interrupt, 16 bytes) and the pictures on one
 * isochronous endpoint with 1024 bytes per packet as the only choice.
 *
 * The pictures come from a file: JPEGs one after the other, as "ffmpeg -c
 * copy -f mjpeg" writes them (property "file"). They are sent at the rate
 * that the host has asked for, in virtual time, each packet with a 12-byte
 * payload header (frame id, end of frame), at most one packet per
 * microframe. A microframe without an IN token loses nothing: the packet
 * waits, as in a device with a FIFO of its own. With drop=N every Nth packet
 * is lost, as when the host was too late and the device did not wait.
 *
 * With fifo=BYTES the camera does not wait, as real ones: it makes a
 * picture's bytes one after the other over 4/5 of the time until the next
 * one, whether the host asks or not, and has room for so many of them. What
 * does not fit is lost, so a host that asks too rarely gets broken pictures.
 * fps=N: so many pictures a second, whatever the host has asked for.
 *
 * "button" (qom-set, true): the button on the camera's cable; the status
 * endpoint reports it pressed and released.
 *
 * Use: -device usb-uvccam,file=PATH.mjpg[,drop=N][,fifo=BYTES][,fps=N][,maxpacket=BYTES]
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include "qemu/osdep.h"
#include "qapi/error.h"
#include "qapi/visitor.h"
#include "qemu/error-report.h"
#include "qemu/module.h"
#include "qemu/timer.h"
#include "hw/core/qdev-properties.h"
#include "hw/usb/usb.h"
#include "desc.h"
#include "qom/object.h"

#define TYPE_USB_UVCCAM "usb-uvccam"
OBJECT_DECLARE_SIMPLE_TYPE(USBUvcCamState, USB_UVCCAM)

#define EP_VIDEO   4
#define EP_STATUS  5
#define HDR        12
#define MAX_FRAMES 1000
#define CAM_W      640
#define CAM_H      480
#define FRAME_MAX  (CAM_W * CAM_H)

enum { STR_MANUFACTURER = 1, STR_PRODUCT };
static const USBDescStrings cam_strings = {
    [STR_MANUFACTURER] = "dsomod",
    [STR_PRODUCT]      = "Virtual microscope camera",
};

#define W16(v) (v) & 0xff, ((v) >> 8) & 0xff
#define W32(v) (v) & 0xff, ((v) >> 8) & 0xff, ((v) >> 16) & 0xff, ((v) >> 24) & 0xff

/* video control: header, camera terminal, processing unit, output terminal */
static uint8_t vc_header[] = { 13, 0x24, 0x01, W16(0x0100), W16(13 + 18 + 11 + 9), W32(48000000), 1, 1 };
static uint8_t vc_input[]  = { 18, 0x24, 0x02, 1, W16(0x0201), 0, 0, W16(0), W16(0), W16(0), 3, 0, 0, 0 };
static uint8_t vc_unit[]   = { 11, 0x24, 0x05, 2, 1, W16(0), 2, W16(0x000b), 0 };  /* brightness, contrast, saturation */
static uint8_t vc_output[] = { 9, 0x24, 0x03, 3, W16(0x0101), 0, 2, 0 };

/* video streaming: input header, format, frame, still image, colours */
#define VS_LEN (14 + 11 + 34 + 6)
static uint8_t vs_header[] = { 14, 0x24, 0x01, 1, W16(VS_LEN), USB_DIR_IN | EP_VIDEO, 0, 3, 0, 0, 0, 1, 0 };
static uint8_t vs_format[] = { 11, 0x24, 0x06, 1, 1, 0, 1, 0, 0, 0, 0 };
static uint8_t vs_frame[]  = { 34, 0x24, 0x07, 1, 0, W16(CAM_W), W16(CAM_H), W32(CAM_W * CAM_H * 8 * 15),
                               W32(CAM_W * CAM_H * 8 * 30), W32(FRAME_MAX), W32(333333), 2,
                               W32(333333), W32(666666) };
static uint8_t vs_color[]  = { 6, 0x24, 0x0d, 1, 1, 4 };

struct USBUvcCamState {
    USBDevice dev;
    char *file;
    uint32_t drop, maxpacket, fifo, fps;
    int64_t t0;                     /* fifo: when the first picture began */
    int64_t nth;                    /* the picture now, counted from there; -1 none */

    uint8_t *data;
    size_t len;
    uint32_t at[MAX_FRAMES + 1];
    int nframes;

    USBDescEndpoint ep_video, ep_status;
    USBDescIface ifs[3];
    USBDescConfig conf;
    USBDescDevice high;
    USBDesc desc;
    USBDescOther other_vc[4], other_vs[4];

    uint8_t probe[34], commit[34];
    int16_t ctl[3];                 /* brightness, contrast, saturation */
    int frame;                      /* the picture being sent, -1: between two */
    size_t pos;
    uint8_t fid;
    int64_t next;                   /* virtual time of the next picture */
    uint64_t npkt, sent;
    bool streaming;
    uint8_t button[2]; int nbutton;
};

static const struct { int sel; int16_t min, max, def; } CTL[3] = {
    { 0x02, 0, 255, 128 }, { 0x03, 0, 255, 128 }, { 0x07, 0, 255, 128 },
};

static int64_t interval_ns(const uint8_t *p)
{
    uint32_t v = ldl_le_p(p + 4);
    return (v ? v : 333333) * 100LL;
}

static void probe_fill(USBUvcCamState *s, uint8_t *p)
{
    uint32_t iv = ldl_le_p(p + 4);
    stw_le_p(p, 0);
    p[2] = p[3] = 1;
    stl_le_p(p + 4, iv > 500000 ? 666666 : 333333);
    stl_le_p(p + 18, FRAME_MAX);
    stl_le_p(p + 22, s->maxpacket);
}

static void cam_control(USBDevice *dev, USBPacket *p, int request, int value, int index, int length, uint8_t *data)
{
    USBUvcCamState *s = USB_UVCCAM(dev);
    int ret = usb_desc_handle_control(dev, p, request, value, index, length, data);

    if (ret >= 0) {
        return;
    }
    int req = request & 0xff, sel = value >> 8, itf = index & 0xff, unit = index >> 8;
    bool in = request >> 8 == (USB_DIR_IN | USB_TYPE_CLASS | USB_RECIP_INTERFACE);

    if (itf == 1 && (sel == 1 || sel == 2)) {               /* probe, commit */
        uint8_t *b = sel == 1 ? s->probe : s->commit;
        int n = MIN(length, 26);
        if (!in && req == 0x01) {
            memcpy(b, data, n);
            probe_fill(s, b);
            return;
        }
        if (in && req == 0x85) { data[0] = 26; data[1] = 0; p->actual_length = MIN(length, 2); return; }
        if (in && req == 0x86) { data[0] = 3; p->actual_length = 1; return; }
        if (in && req >= 0x81 && req <= 0x87) {
            uint8_t t[34] = { 0 };
            if (req == 0x81) memcpy(t, b, sizeof t);
            probe_fill(s, t);
            memcpy(data, t, n);
            p->actual_length = n;
            return;
        }
    }
    if (itf == 0 && unit == 2) {
        for (int k = 0; k < 3; k++) {
            if (sel != CTL[k].sel) continue;
            int v = s->ctl[k];
            if (!in && req == 0x01 && length >= 2) { s->ctl[k] = lduw_le_p(data); return; }
            if (!in) break;
            switch (req) {
            case 0x82: v = CTL[k].min; break;
            case 0x83: v = CTL[k].max; break;
            case 0x84: v = 1; break;
            case 0x87: v = CTL[k].def; break;
            case 0x86: data[0] = 3; p->actual_length = 1; return;
            case 0x85: v = 2; break;
            }
            stw_le_p(data, v);
            p->actual_length = MIN(length, 2);
            return;
        }
    }
    p->status = USB_RET_STALL;
}

static int64_t cam_interval(USBUvcCamState *s)
{
    return s->fps ? NANOSECONDS_PER_SECOND / s->fps : interval_ns(s->commit);
}

/* fifo: up to max bytes of what the camera has made by now; *eof: the picture's last ones */
static size_t cam_live(USBUvcCamState *s, uint8_t *b, size_t max, int64_t now, bool *eof)
{
    int64_t iv = cam_interval(s), k = now < s->t0 ? -1 : (now - s->t0) / iv;
    size_t made, len, n;

    if (k < 0) return 0;
    if (k != s->nth) {              /* what was left of the one before is gone */
        s->nth = k;
        s->fid = k & 1;
        s->frame = k % s->nframes;
        s->pos = 0;
    }
    len = s->at[s->frame + 1] - s->at[s->frame];
    made = MIN(len, (size_t)((double)(now - s->t0 - k * iv) * (double)len / ((double)iv * 0.8)));
    if (s->pos >= len) return 0;
    if (made - s->pos > s->fifo) { s->pos = made - s->fifo; }
    n = MIN(made - s->pos, max);
    memcpy(b, s->data + s->at[s->frame] + s->pos, n);
    s->pos += n;
    *eof = s->pos == len;
    return n;
}

static void cam_data(USBDevice *dev, USBPacket *p)
{
    USBUvcCamState *s = USB_UVCCAM(dev);
    uint8_t b[1024];
    int64_t now = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);

    if (p->pid == USB_TOKEN_IN && p->ep->nr == EP_STATUS) {
        if (!s->nbutton) { p->status = USB_RET_NAK; return; }
        uint8_t st[4] = { 0x02, 1, 0x00, s->button[0] };    /* video streaming, interface 1, button */
        s->button[0] = s->button[1];
        s->nbutton--;
        usb_packet_copy(p, st, MIN(p->iov.size, 4));
        return;
    }
    if (p->pid != USB_TOKEN_IN || p->ep->nr != EP_VIDEO) { p->status = USB_RET_STALL; return; }
    if (!s->streaming) return;                              /* an empty packet */
    size_t max = MIN(p->iov.size, s->maxpacket), n = 0;
    if (s->fifo) {
        bool eof = false;
        if (max < HDR) return;
        n = cam_live(s, b + HDR, max - HDR, now, &eof);
        b[0] = HDR;
        b[1] = 0x80 | s->fid | (eof ? 0x02 : 0);
        memset(b + 2, 0, HDR - 2);
        usb_packet_copy(p, b, HDR + n);
        return;
    }
    if (s->frame < 0 && now >= s->next) {
        int64_t iv = cam_interval(s);
        s->frame = s->sent++ % s->nframes;
        s->pos = s->at[s->frame];
        s->fid ^= 1;
        s->next = now - s->next > 4 * iv ? now + iv : s->next + iv;
    }
    b[0] = HDR;
    b[1] = 0x80 | s->fid;
    memset(b + 2, 0, HDR - 2);
    if (max < HDR) return;
    if (s->frame >= 0) {
        size_t end = s->at[s->frame + 1];
        n = MIN(end - s->pos, max - HDR);
        memcpy(b + HDR, s->data + s->pos, n);
        s->pos += n;
        if (s->pos == end) { b[1] |= 0x02; s->frame = -1; }
        if (s->drop && ++s->npkt % s->drop == 0) return;    /* lost: empty */
    }
    usb_packet_copy(p, b, HDR + n);
}

static void cam_alt(USBDevice *dev, int interface, int old, int value)
{
    USBUvcCamState *s = USB_UVCCAM(dev);
    if (interface != 1) return;
    s->streaming = value == 1;
    s->frame = -1;
    s->next = s->t0 = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + 100 * SCALE_MS;
    s->nth = -1;
    info_report("usb-uvccam: %s", s->streaming ? "streaming" : "stopped");
}

static void cam_reset(USBDevice *dev)
{
    USBUvcCamState *s = USB_UVCCAM(dev);
    s->streaming = false;
    s->frame = -1;
}

static void cam_button_set(Object *obj, bool v, Error **errp)
{
    USBUvcCamState *s = USB_UVCCAM(obj);
    if (v) { s->button[0] = 1; s->button[1] = 0; s->nbutton = 2; }
}
static bool cam_button_get(Object *obj, Error **errp) { return USB_UVCCAM(obj)->nbutton > 0; }

static void cam_realize(USBDevice *dev, Error **errp)
{
    USBUvcCamState *s = USB_UVCCAM(dev);
    gsize n = 0;
    GError *e = NULL;

    if (!s->file || !g_file_get_contents(s->file, (char **)&s->data, &n, &e)) {
        error_setg(errp, "usb-uvccam: file: %s", e ? e->message : "not given");
        g_clear_error(&e);
        return;
    }
    s->len = n;
    for (size_t i = 0; i + 3 < n && s->nframes < MAX_FRAMES; i++) {
        if (s->data[i] == 0xff && s->data[i + 1] == 0xd8 && s->data[i + 2] == 0xff) s->at[s->nframes++] = i;
    }
    if (!s->nframes) { error_setg(errp, "usb-uvccam: no JPEG in the file"); return; }
    s->at[s->nframes] = n;

    s->ep_status = (USBDescEndpoint) { .bEndpointAddress = USB_DIR_IN | EP_STATUS,
        .bmAttributes = USB_ENDPOINT_XFER_INT, .wMaxPacketSize = 16, .bInterval = 4 };
    s->ep_video = (USBDescEndpoint) { .bEndpointAddress = USB_DIR_IN | EP_VIDEO,
        .bmAttributes = USB_ENDPOINT_XFER_ISOC | 4, .wMaxPacketSize = s->maxpacket, .bInterval = 1 };
    s->other_vc[0].data = vc_header; s->other_vc[1].data = vc_input;
    s->other_vc[2].data = vc_unit;   s->other_vc[3].data = vc_output;
    s->other_vs[0].data = vs_header; s->other_vs[1].data = vs_format;
    s->other_vs[2].data = vs_frame;  s->other_vs[3].data = vs_color;
    s->ifs[0] = (USBDescIface) { .bInterfaceNumber = 0, .bNumEndpoints = 1, .bInterfaceClass = 14,
        .bInterfaceSubClass = 1, .ndesc = 4, .descs = s->other_vc, .eps = &s->ep_status };
    s->ifs[1] = (USBDescIface) { .bInterfaceNumber = 1, .bInterfaceClass = 14, .bInterfaceSubClass = 2,
        .ndesc = 4, .descs = s->other_vs };
    s->ifs[2] = (USBDescIface) { .bInterfaceNumber = 1, .bAlternateSetting = 1, .bNumEndpoints = 1,
        .bInterfaceClass = 14, .bInterfaceSubClass = 2, .eps = &s->ep_video };
    s->conf = (USBDescConfig) { .bNumInterfaces = 2, .bConfigurationValue = 1, .bmAttributes = USB_CFG_ATT_ONE,
        .bMaxPower = 250, .nif = 3, .ifs = s->ifs };
    s->high = (USBDescDevice) { .bcdUSB = 0x0200, .bDeviceClass = 0xef, .bDeviceSubClass = 2, .bDeviceProtocol = 1,
        .bMaxPacketSize0 = 64, .bNumConfigurations = 1, .confs = &s->conf };
    s->desc = (USBDesc) { .id = { .idVendor = 0x1d6b, .idProduct = 0x0102, .bcdDevice = 0x0100,
        .iManufacturer = STR_MANUFACTURER, .iProduct = STR_PRODUCT }, .high = &s->high, .full = &s->high, .str = cam_strings };
    dev->usb_desc = &s->desc;
    usb_desc_init(dev);
    for (int k = 0; k < 3; k++) s->ctl[k] = CTL[k].def;
    s->frame = -1;
    info_report("usb-uvccam: %d pictures", s->nframes);
}

static void cam_unrealize(USBDevice *dev)
{
    USBUvcCamState *s = USB_UVCCAM(dev);
    g_free(s->data);
}

static const Property cam_properties[] = {
    DEFINE_PROP_STRING("file", USBUvcCamState, file),
    DEFINE_PROP_UINT32("drop", USBUvcCamState, drop, 0),
    DEFINE_PROP_UINT32("fifo", USBUvcCamState, fifo, 0),
    DEFINE_PROP_UINT32("fps", USBUvcCamState, fps, 0),
    DEFINE_PROP_UINT32("maxpacket", USBUvcCamState, maxpacket, 1024),
};

static void cam_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    USBDeviceClass *uc = USB_DEVICE_CLASS(klass);

    uc->realize = cam_realize;
    uc->unrealize = cam_unrealize;
    uc->product_desc = "Virtual microscope camera";
    uc->handle_reset = cam_reset;
    uc->handle_control = cam_control;
    uc->handle_data = cam_data;
    uc->set_interface = cam_alt;
    uc->handle_attach = usb_desc_attach;
    device_class_set_props(dc, cam_properties);
    object_class_property_add_bool(klass, "button", cam_button_get, cam_button_set);
    set_bit(DEVICE_CATEGORY_MISC, dc->categories);
}

static const TypeInfo cam_info = {
    .name = TYPE_USB_UVCCAM,
    .parent = TYPE_USB_DEVICE,
    .instance_size = sizeof(USBUvcCamState),
    .class_init = cam_class_init,
};

static void cam_register(void) { type_register_static(&cam_info); }
type_init(cam_register)
