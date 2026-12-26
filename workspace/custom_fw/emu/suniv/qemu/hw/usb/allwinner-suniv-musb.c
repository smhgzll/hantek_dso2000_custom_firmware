/*
 * Allwinner suniv (F1C100s/F1C200s) USB OTG controller, host role
 *
 * A Mentor Graphics MUSB core with Allwinner's register layout (Linux:
 * drivers/usb/musb/sunxi.c) and the USB PHY control registers right behind
 * it (drivers/phy/allwinner/phy-sun4i-usb.c):
 *
 *   0x000-0x03c  endpoint FIFOs, one word each (ep * 4)
 *   0x040-0x057  POWER DEVCTL INDEX VEND0 INTRTX INTRRX INTRTXE INTRRXE
 *                INTRUSB INTRUSBE FRAME
 *   0x080-0x08f  endpoint registers of the endpoint selected by INDEX
 *                (TXMAXP CSR0/TXCSR RXMAXP RXCSR COUNT0/RXCOUNT, a 2-byte
 *                hole, TXTYPE TXINTERVAL RXTYPE RXINTERVAL)
 *   0x090-0x097  dynamic FIFO size/address (indexed)
 *   0x098-0x09f  multipoint function/hub address and port (indexed)
 *   0x0c0        CONFIGDATA (Linux hardcodes 0xde for suniv)
 *   0x400        PHY: ISCR (force ID / VBUS), PHYCTL (bit-banged PHY regs)
 *
 * The F1C200s has three endpoints besides endpoint 0 (seen on a real scope:
 * FIFO size and address of 4 and 5 read 0 after Linux wrote them); the
 * registers of the others read 0 and nothing is ever sent or received there.
 *
 * Interrupt status registers are write-1-to-clear (the sunxi glue writes the
 * value it read back). Only the host role is modelled: the controller is a
 * host while a session is on and the PHY forces ID low - what the scope's
 * "echo host > .../musb-hdrc.1.auto/mode" does. Peripheral (gadget) mode
 * just never sees a host.
 *
 * Transactions are PIO, one packet per TXPKTRDY/REQPKT as in the hardware;
 * a NAK is retried after a frame. Bulk OUT has the chip's NAK limit
 * (TXINTERVAL m: 2^(m-1) microframes or frames, 0 and 1: none): then NAKTIMEOUT
 * is set and the endpoint stands still until the bit is written 0. A NAK of a
 * bulk IN or a control packet is never reported as a timeout.
 * "busyout=N": after every N bulk OUT packets the device takes none for 40 ms,
 * as a WiFi adapter with full buffers does.
 * Interrupt/isochronous endpoints are polled once per RX/TXINTERVAL.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "qapi/error.h"
#include "qemu/log.h"
#include "qemu/main-loop.h"
#include "qemu/module.h"
#include "qemu/timer.h"
#include "hw/core/irq.h"
#include "hw/core/qdev-properties.h"
#include "hw/usb/allwinner-suniv-musb.h"
#include "migration/vmstate.h"

/* registers (sunxi offsets) */
#define R_POWER         0x40
#define R_DEVCTL        0x41
#define R_INDEX         0x42
#define R_VEND0         0x43
#define R_INTRTX        0x44
#define R_INTRRX        0x46
#define R_INTRTXE       0x48
#define R_INTRRXE       0x4a
#define R_INTRUSB       0x4c
#define R_INTRUSBE      0x50
#define R_FRAME         0x54
#define R_TXMAXP        0x80
#define R_TXCSR         0x82
#define R_RXMAXP        0x84
#define R_RXCSR         0x86
#define R_RXCOUNT       0x88
#define R_TXTYPE        0x8c
#define R_TXINTERVAL    0x8d
#define R_RXTYPE        0x8e
#define R_RXINTERVAL    0x8f
#define R_TXFIFOSZ      0x90
#define R_TXFIFOADD     0x92
#define R_RXFIFOSZ      0x94
#define R_RXFIFOADD     0x96
#define R_BUSCTL        0x98    /* ..0x9f */
#define R_CONFIGDATA    0xc0

#define POWER_SUSPENDM      0x02
#define POWER_RESUME        0x04
#define POWER_RESET         0x08
#define POWER_HSMODE        0x10
#define POWER_HSENAB        0x20

#define INTR_RESUME         0x02
#define INTR_CONNECT        0x10
#define INTR_DISCONNECT     0x20

#define DEVCTL_SESSION      0x01
#define DEVCTL_HR           0x02
#define DEVCTL_HM           0x04
#define DEVCTL_VBUS_VALID   0x18
#define DEVCTL_LSDEV        0x20
#define DEVCTL_FSDEV        0x40
#define DEVCTL_BDEVICE      0x80

#define CSR0_RXPKTRDY       0x0001
#define CSR0_TXPKTRDY       0x0002
#define CSR0_RXSTALL        0x0004
#define CSR0_SETUPPKT       0x0008
#define CSR0_ERROR          0x0010
#define CSR0_REQPKT         0x0020
#define CSR0_STATUSPKT      0x0040
#define CSR0_NAKTIMEOUT     0x0080
#define CSR0_FLUSHFIFO      0x0100
#define CSR0_DIS_PING       0x0800

#define TXCSR_TXPKTRDY      0x0001
#define TXCSR_FIFONOTEMPTY  0x0002
#define TXCSR_ERROR         0x0004
#define TXCSR_FLUSHFIFO     0x0008
#define TXCSR_RXSTALL       0x0020
#define TXCSR_CLRDATATOG    0x0040
#define TXCSR_NAKTIMEOUT    0x0080
#define TXCSR_DATATOGGLE    0x0100
#define TXCSR_WR_DATATOGGLE 0x0200
#define TXCSR_RW_BITS       0xfc00  /* AUTOSET ISO MODE DMAENAB FRCDATATOG DMAMODE */

#define RXCSR_RXPKTRDY      0x0001
#define RXCSR_ERROR         0x0004
#define RXCSR_DATAERROR     0x0008
#define RXCSR_FLUSHFIFO     0x0010
#define RXCSR_REQPKT        0x0020
#define RXCSR_RXSTALL       0x0040
#define RXCSR_CLRDATATOG    0x0080
#define RXCSR_DATATOGGLE    0x0200
#define RXCSR_WR_DATATOGGLE 0x0400
#define RXCSR_RW_BITS       0xf800  /* AUTOCLEAR AUTOREQ DMAENAB DISNYET DMAMODE */

/* PHY: ISCR force ID (bits 15:14) / VBUS (13:12), 2 = low, 3 = high */
#define ISCR_FORCE_ID(v)    (((v) >> 14) & 3)
#define ISCR_FORCE_VBUS(v)  (((v) >> 12) & 3)

#define EP0_PACKET          64

/* debug=1: transactions, connect, reset; debug=2: also NAKs and CSR0 writes */
#define DPRINTF_LVL(s, lvl, fmt, ...) do {                          \
        if ((s)->debug >= (lvl)) {                                  \
            qemu_log("suniv-musb: " fmt "\n", ## __VA_ARGS__);      \
        }                                                           \
    } while (0)
#define DPRINTF(s, fmt, ...) DPRINTF_LVL(s, 1, fmt, ## __VA_ARGS__)

static uint32_t musb_iscr(AwSunivMusbState *s)
{
    return ldl_le_p(s->phy);
}

/* A-device: the PHY forces ID low (Linux in host mode) */
static bool musb_id_low(AwSunivMusbState *s)
{
    return ISCR_FORCE_ID(musb_iscr(s)) == 2;
}

static bool musb_host_active(AwSunivMusbState *s)
{
    return (s->devctl & DEVCTL_SESSION) && musb_id_low(s);
}

static USBDevice *musb_port_dev(AwSunivMusbState *s)
{
    USBDevice *dev = s->port.dev;

    return dev && dev->attached ? dev : NULL;
}

static void musb_update_irq(AwSunivMusbState *s)
{
    qemu_set_irq(s->irq, (s->intrusb & s->intrusbe) ||
                         (s->intrtx & s->intrtxe) ||
                         (s->intrrx & s->intrrxe));
}

static uint8_t musb_devctl(AwSunivMusbState *s)
{
    uint8_t v = s->devctl & (DEVCTL_SESSION | DEVCTL_HR);

    if (musb_id_low(s)) {
        if (v & DEVCTL_SESSION) {
            USBDevice *dev = musb_port_dev(s);

            v |= DEVCTL_HM | DEVCTL_VBUS_VALID;     /* we drive VBUS */
            if (dev && s->connected) {
                v |= dev->speed == USB_SPEED_LOW ? DEVCTL_LSDEV : DEVCTL_FSDEV;
            }
        }
    } else {
        v |= DEVCTL_BDEVICE;
        if (ISCR_FORCE_VBUS(musb_iscr(s)) == 3) {
            v |= DEVCTL_VBUS_VALID;
        }
    }
    return v;
}

/* ---- transactions ---- */

static void musb_xfer_cancel(AwSunivMusbXfer *x)
{
    if (x->state == AW_MUSB_X_ASYNC && usb_packet_is_inflight(&x->p)) {
        usb_cancel_packet(&x->p);
    }
    timer_del(x->retry);
    x->state = AW_MUSB_X_IDLE;
    x->halted = false;
    x->nak_ns = 0;
}

static void musb_cancel_all(AwSunivMusbState *s)
{
    for (int i = 0; i < AW_MUSB_NUM_EP; i++) {
        musb_xfer_cancel(&s->ep[i].tx);
        musb_xfer_cancel(&s->ep[i].rx);
    }
}

static void musb_xfer_start(AwSunivMusbXfer *x)
{
    musb_xfer_cancel(x);
    x->state = AW_MUSB_X_START;
    qemu_bh_schedule(x->s->bh);
}

/* the time a device may refuse a bulk OUT packet; 0: for ever */
static int64_t musb_nak_limit_ns(AwSunivMusbXfer *x)
{
    USBDevice *dev;
    unsigned m = x->s->ep[x->ep].txinterval;

    if (x->rx || !x->ep || x->proto != USB_ENDPOINT_XFER_BULK || m < 2) {
        return 0;
    }
    dev = usb_find_device(&x->s->port, x->addr);
    return (dev && dev->speed == USB_SPEED_HIGH ? 125 * (int64_t)SCALE_US : SCALE_MS) <<
           (MIN(m, 16) - 1);
}

static void musb_xfer_done(AwSunivMusbXfer *x)
{
    AwSunivMusbState *s = x->s;
    AwSunivMusbEp *ep = &s->ep[x->ep];
    int status = x->p.status;
    uint32_t actual = MIN(x->p.actual_length, sizeof(x->buf));

    DPRINTF_LVL(s, status == USB_RET_NAK ? 2 : 1,
            "ep%d %s addr %d ep%d len %u -> status %d actual %u",
            x->ep, x->pid == USB_TOKEN_SETUP ? "SETUP" :
            x->pid == USB_TOKEN_IN ? "IN" : "OUT",
            x->addr, x->target, x->len, status, actual);

    if (status == USB_RET_NAK) {
        int64_t now = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL), limit = musb_nak_limit_ns(x);

        if (!x->nak_ns) {
            x->nak_ns = now;
        }
        if (limit && now - x->nak_ns >= limit) {
            x->state = AW_MUSB_X_IDLE;
            x->halted = true;
            ep->txcsr |= TXCSR_NAKTIMEOUT;
            s->intrtx |= 1 << x->ep;
            DPRINTF_LVL(s, 1, "ep%d OUT: NAK timeout", x->ep);
            musb_update_irq(s);
            return;
        }
        /* bulk/control: try again next frame; periodic: next interval */
        x->state = AW_MUSB_X_RETRY;
        timer_mod(x->retry, x->period ? x->next_ns :
                  qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + SCALE_MS);
        return;
    }
    x->state = AW_MUSB_X_IDLE;

    if (x->ep == 0) {
        uint16_t c = ep->txcsr;

        if (status == USB_RET_SUCCESS) {
            if (x->pid == USB_TOKEN_IN) {
                memcpy(ep->rxfifo, x->buf, actual);
                ep->rxfifo_len = actual;
                ep->rxfifo_pos = 0;
                c |= CSR0_RXPKTRDY;
                c &= ~(CSR0_REQPKT | CSR0_STATUSPKT);
            } else {
                c &= ~(CSR0_TXPKTRDY | CSR0_SETUPPKT | CSR0_STATUSPKT);
            }
        } else {
            c |= status == USB_RET_STALL ? CSR0_RXSTALL : CSR0_ERROR;
            c &= ~(CSR0_TXPKTRDY | CSR0_REQPKT);
        }
        ep->txcsr = c;
        s->intrtx |= 1;
    } else if (!x->rx) {
        if (status == USB_RET_SUCCESS) {
            if (s->busyout && x->proto == USB_ENDPOINT_XFER_BULK && ++s->busy_n >= s->busyout) {
                s->busy_n = 0;
                s->busy_until = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + 40 * SCALE_MS;
            }
            ep->tx_toggle = !ep->tx_toggle;
        } else {
            ep->txcsr |= status == USB_RET_STALL ? TXCSR_RXSTALL : TXCSR_ERROR;
        }
        ep->txcsr &= ~TXCSR_TXPKTRDY;
        s->intrtx |= 1 << x->ep;
    } else {
        if (status == USB_RET_SUCCESS) {
            memcpy(ep->rxfifo, x->buf, actual);
            ep->rxfifo_len = actual;
            ep->rxfifo_pos = 0;
            ep->rxcsr |= RXCSR_RXPKTRDY;
            ep->rx_toggle = !ep->rx_toggle;
        } else {
            ep->rxcsr |= status == USB_RET_STALL ? RXCSR_RXSTALL : RXCSR_ERROR;
        }
        ep->rxcsr &= ~RXCSR_REQPKT;
        s->intrrx |= 1 << x->ep;
    }
    musb_update_irq(s);
}

/*
 * Interrupt and isochronous endpoints are polled once per interval
 * (RXINTERVAL/TXINTERVAL, what Linux's musb_host programs from bInterval):
 * full/low speed interrupt in frames, otherwise 2^(n-1) microframes. A
 * device that always has data (usb-net's CDC notification endpoint never
 * NAKs) would otherwise complete every request at once and the driver's
 * resubmissions turn into an interrupt storm.
 */
static int64_t musb_period_ns(AwSunivMusbXfer *x, USBDevice *dev)
{
    AwSunivMusbEp *ep = &x->s->ep[x->ep];
    unsigned iv = MAX(x->rx ? ep->rxinterval : ep->txinterval, 1);

    switch (x->proto) {
    case USB_ENDPOINT_XFER_INT:
        if (dev->speed != USB_SPEED_HIGH) {
            return iv * SCALE_MS;
        }
        /* fall through */
    case USB_ENDPOINT_XFER_ISOC:
        return (125 * SCALE_US) << (MIN(iv, 16) - 1);
    default:
        return 0;
    }
}

static void musb_xfer_issue(AwSunivMusbXfer *x)
{
    AwSunivMusbState *s = x->s;
    USBDevice *dev = NULL;
    USBEndpoint *uep;
    int64_t now;

    if (s->connected && musb_host_active(s)) {
        dev = usb_find_device(&s->port, x->addr);
    }
    if (!dev || (x->target && x->pid == USB_TOKEN_SETUP)) {
        x->p.status = USB_RET_NODEV;
        x->p.actual_length = 0;
        musb_xfer_done(x);
        return;
    }
    x->period = musb_period_ns(x, dev);
    if (x->period) {
        now = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL);
        if (now < x->next_ns) {             /* wait for the next interval */
            x->state = AW_MUSB_X_RETRY;
            timer_mod(x->retry, x->next_ns);
            return;
        }
        x->next_ns = now + x->period;
    }
    if (!x->rx && x->ep && x->proto == USB_ENDPOINT_XFER_BULK &&
        qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) < s->busy_until) {
        x->p.status = USB_RET_NAK;
        x->p.actual_length = 0;
        musb_xfer_done(x);
        return;
    }
    uep = usb_ep_get(dev, x->pid == USB_TOKEN_SETUP ? USB_TOKEN_OUT : x->pid,
                     x->target);
    usb_packet_setup(&x->p, x->pid, uep, 0, ++s->packet_id, false, false);
    usb_packet_addbuf(&x->p, x->buf, x->len);
    x->state = AW_MUSB_X_ASYNC;
    usb_handle_packet(dev, &x->p);
    if (x->p.status != USB_RET_ASYNC) {
        musb_xfer_done(x);
    }
}

static void musb_retry_cb(void *opaque)
{
    AwSunivMusbXfer *x = opaque;

    if (x->state == AW_MUSB_X_RETRY) {
        musb_xfer_issue(x);
    }
}

static void musb_bh(void *opaque)
{
    AwSunivMusbState *s = opaque;

    for (int i = 0; i < AW_MUSB_NUM_EP; i++) {
        if (s->ep[i].tx.state == AW_MUSB_X_START) {
            musb_xfer_issue(&s->ep[i].tx);
        }
        if (s->ep[i].rx.state == AW_MUSB_X_START) {
            musb_xfer_issue(&s->ep[i].rx);
        }
    }
}

/* ep0: SETUP / OUT from the FIFO, IN of up to one ep0 packet */
static void musb_ep0_start(AwSunivMusbState *s, uint16_t csr)
{
    AwSunivMusbEp *ep = &s->ep[0];
    AwSunivMusbXfer *x = &ep->tx;

    x->addr = ep->busctl[0] & 0x7f;
    x->target = 0;
    x->proto = USB_ENDPOINT_XFER_CONTROL;
    if (csr & CSR0_TXPKTRDY) {
        x->pid = (csr & CSR0_SETUPPKT) ? USB_TOKEN_SETUP : USB_TOKEN_OUT;
        x->len = (csr & CSR0_STATUSPKT) ? 0 : ep->txfifo_len;
        memcpy(x->buf, ep->txfifo, x->len);
        ep->txfifo_len = 0;
    } else {
        x->pid = USB_TOKEN_IN;
        x->len = EP0_PACKET;
    }
    musb_xfer_start(x);
}

static void musb_tx_start(AwSunivMusbState *s, int n)
{
    AwSunivMusbEp *ep = &s->ep[n];
    AwSunivMusbXfer *x = &ep->tx;

    x->addr = ep->busctl[0] & 0x7f;
    x->target = ep->txtype & 0xf;
    x->proto = (ep->txtype >> 4) & 3;
    x->pid = USB_TOKEN_OUT;
    x->len = ep->txfifo_len;
    memcpy(x->buf, ep->txfifo, x->len);
    ep->txfifo_len = 0;
    musb_xfer_start(x);
}

static void musb_rx_start(AwSunivMusbState *s, int n)
{
    AwSunivMusbEp *ep = &s->ep[n];
    AwSunivMusbXfer *x = &ep->rx;
    uint32_t maxp = ep->rxmaxp & 0x7ff;
    uint32_t mult = ((ep->rxmaxp >> 11) & 0x1f) + 1;

    x->addr = ep->busctl[4] & 0x7f;
    x->target = ep->rxtype & 0xf;
    x->proto = (ep->rxtype >> 4) & 3;
    x->pid = USB_TOKEN_IN;
    x->len = MIN(maxp ? maxp * mult : 512, AW_MUSB_FIFO_MAX);
    if (x->proto == USB_ENDPOINT_XFER_ISOC) {   /* no more than the endpoint's FIFO holds (RXFIFOSZ) */
        x->len = MIN(x->len, 8u << (ep->rxfifosz & 0xf));
    }
    musb_xfer_start(x);
}

/* ---- connection state ---- */

static void musb_check_connect(AwSunivMusbState *s)
{
    bool want = musb_host_active(s) && musb_port_dev(s);

    if (want && !s->connected) {
        DPRINTF(s, "CONNECT (speed %d)", musb_port_dev(s)->speed);
        s->connected = true;
        s->intrusb |= INTR_CONNECT;
        musb_update_irq(s);
    } else if (!want && s->connected) {
        DPRINTF(s, "DISCONNECT");
        s->connected = false;
        musb_cancel_all(s);
        s->power &= ~POWER_HSMODE;
        if (musb_host_active(s)) {
            s->intrusb |= INTR_DISCONNECT;
            musb_update_irq(s);
        }
    }
}

static void musb_connect_cb(void *opaque)
{
    musb_check_connect(opaque);
}

/* VBUS rise and attach debounce take a few ms on the real thing */
static void musb_connect_later(AwSunivMusbState *s)
{
    timer_mod(s->connect_timer,
              qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + 10 * SCALE_MS);
}

static void musb_attach(USBPort *port)
{
    musb_connect_later(port->opaque);
}

static void musb_detach(USBPort *port)
{
    AwSunivMusbState *s = port->opaque;

    /* port->dev is still set here: drop the connection by hand */
    musb_cancel_all(s);
    s->power &= ~POWER_HSMODE;
    if (s->connected) {
        DPRINTF(s, "DISCONNECT (unplug)");
        s->connected = false;
        if (musb_host_active(s)) {
            s->intrusb |= INTR_DISCONNECT;
            musb_update_irq(s);
        }
    }
}

static void musb_child_detach(USBPort *port, USBDevice *child)
{
}

static void musb_wakeup(USBPort *port)
{
    AwSunivMusbState *s = port->opaque;

    if (s->power & POWER_SUSPENDM) {
        s->intrusb |= INTR_RESUME;
        musb_update_irq(s);
    }
}

static void musb_complete(USBPort *port, USBPacket *p)
{
    AwSunivMusbXfer *x = container_of(p, AwSunivMusbXfer, p);

    if (x->state == AW_MUSB_X_ASYNC) {
        musb_xfer_done(x);
    }
}

static USBPortOps musb_port_ops = {
    .attach = musb_attach,
    .detach = musb_detach,
    .child_detach = musb_child_detach,
    .wakeup = musb_wakeup,
    .complete = musb_complete,
};

static USBBusOps musb_bus_ops = {
};

/* ---- register writes with side effects ---- */

static void musb_power_write(AwSunivMusbState *s, uint8_t v)
{
    uint8_t old = s->power;
    USBDevice *dev = musb_port_dev(s);

    s->power = (v & ~POWER_HSMODE) | (old & POWER_HSMODE);
    if ((v & POWER_RESET) && !(old & POWER_RESET)) {
        DPRINTF(s, "bus reset");
        musb_cancel_all(s);
        s->power &= ~POWER_HSMODE;
        if (dev && s->connected) {
            usb_device_reset(dev);
        }
    } else if (!(v & POWER_RESET) && (old & POWER_RESET)) {
        if (dev && s->connected && dev->speed == USB_SPEED_HIGH &&
            (v & POWER_HSENAB)) {
            s->power |= POWER_HSMODE;
        }
    }
}

static void musb_csr0_write(AwSunivMusbState *s, uint16_t v)
{
    AwSunivMusbEp *ep = &s->ep[0];
    uint16_t c = ep->txcsr;

    DPRINTF_LVL(s, 2, "CSR0 <- %04x (was %04x)", v, c);
    if (v & CSR0_FLUSHFIFO) {
        musb_xfer_cancel(&ep->tx);
        ep->txfifo_len = 0;
        ep->rxfifo_len = ep->rxfifo_pos = 0;
        ep->txcsr = c & ~(CSR0_TXPKTRDY | CSR0_RXPKTRDY | CSR0_REQPKT);
        return;
    }
    if (!(v & CSR0_RXPKTRDY) && (c & CSR0_RXPKTRDY)) {
        c &= ~CSR0_RXPKTRDY;
        ep->rxfifo_len = ep->rxfifo_pos = 0;
    }
    c &= ~(~v & (CSR0_RXSTALL | CSR0_NAKTIMEOUT | CSR0_ERROR));
    c = (c & ~(CSR0_SETUPPKT | CSR0_STATUSPKT | CSR0_DIS_PING)) |
        (v & (CSR0_SETUPPKT | CSR0_STATUSPKT | CSR0_DIS_PING));

    if ((v & CSR0_TXPKTRDY) && !(c & CSR0_TXPKTRDY)) {
        c |= CSR0_TXPKTRDY;
        ep->txcsr = c;
        musb_ep0_start(s, c);
        return;
    }
    if ((v & CSR0_REQPKT) && !(c & CSR0_REQPKT)) {
        c |= CSR0_REQPKT;
        ep->txcsr = c;
        musb_ep0_start(s, c);
        return;
    }
    if (!(v & CSR0_REQPKT) && (c & CSR0_REQPKT)) {
        c &= ~CSR0_REQPKT;
        musb_xfer_cancel(&ep->tx);
    }
    ep->txcsr = c;
}

static void musb_txcsr_write(AwSunivMusbState *s, int n, uint16_t v)
{
    AwSunivMusbEp *ep = &s->ep[n];
    uint16_t c = ep->txcsr;

    if (v & TXCSR_FLUSHFIFO) {
        musb_xfer_cancel(&ep->tx);
        ep->txfifo_len = 0;
        c &= ~TXCSR_TXPKTRDY;
        v &= ~TXCSR_TXPKTRDY;           /* flush wins over a new packet */
    }
    if (v & TXCSR_CLRDATATOG) {
        ep->tx_toggle = false;
    }
    if (v & TXCSR_WR_DATATOGGLE) {
        ep->tx_toggle = !!(v & TXCSR_DATATOGGLE);
    }
    c &= ~(~v & (TXCSR_NAKTIMEOUT | TXCSR_RXSTALL | TXCSR_ERROR));
    c = (c & ~TXCSR_RW_BITS) | (v & TXCSR_RW_BITS);
    if ((v & TXCSR_TXPKTRDY) && !(c & TXCSR_TXPKTRDY)) {
        c |= TXCSR_TXPKTRDY;
        ep->txcsr = c;
        musb_tx_start(s, n);
        return;
    }
    ep->txcsr = c;
    if (ep->tx.halted && !(c & TXCSR_NAKTIMEOUT)) {
        musb_xfer_start(&ep->tx);       /* the same packet again */
    }
}

static void musb_rxcsr_write(AwSunivMusbState *s, int n, uint16_t v)
{
    AwSunivMusbEp *ep = &s->ep[n];
    uint16_t c = ep->rxcsr;

    if (v & RXCSR_FLUSHFIFO) {
        ep->rxfifo_len = ep->rxfifo_pos = 0;
        c &= ~RXCSR_RXPKTRDY;
    }
    if (v & RXCSR_CLRDATATOG) {
        ep->rx_toggle = false;
    }
    if (v & RXCSR_WR_DATATOGGLE) {
        ep->rx_toggle = !!(v & RXCSR_DATATOGGLE);
    }
    if (!(v & RXCSR_RXPKTRDY) && (c & RXCSR_RXPKTRDY)) {
        c &= ~RXCSR_RXPKTRDY;
        ep->rxfifo_len = ep->rxfifo_pos = 0;
    }
    c &= ~(~v & (RXCSR_RXSTALL | RXCSR_ERROR | RXCSR_DATAERROR));
    c = (c & ~RXCSR_RW_BITS) | (v & RXCSR_RW_BITS);

    if (v & RXCSR_REQPKT) {
        if (!(c & RXCSR_REQPKT)) {
            c |= RXCSR_REQPKT;
            ep->rxcsr = c;
            if (!(c & RXCSR_RXPKTRDY)) {
                musb_rx_start(s, n);
            }
            return;
        }
    } else if (c & RXCSR_REQPKT) {
        c &= ~RXCSR_REQPKT;
        musb_xfer_cancel(&ep->rx);
    }
    ep->rxcsr = c;
}

/* ---- register file ---- */

static AwSunivMusbEp *musb_cur_ep(AwSunivMusbState *s)
{
    return (s->index & 0xf) <= s->eps ? &s->ep[s->index & 0xf] : NULL;
}

static bool musb_reg16(hwaddr off)
{
    switch (off) {
    case R_INTRTX: case R_INTRRX: case R_INTRTXE: case R_INTRRXE:
    case R_FRAME: case R_TXMAXP: case R_TXCSR: case R_RXMAXP: case R_RXCSR:
    case R_RXCOUNT: case R_TXFIFOADD: case R_RXFIFOADD:
        return true;
    }
    return false;
}

static uint16_t musb_read16(AwSunivMusbState *s, hwaddr off)
{
    AwSunivMusbEp *ep = musb_cur_ep(s);
    int n = s->index & 0xf;

    switch (off) {
    case R_INTRTX:
        return s->intrtx;
    case R_INTRRX:
        return s->intrrx;
    case R_INTRTXE:
        return s->intrtxe;
    case R_INTRRXE:
        return s->intrrxe;
    case R_FRAME:
        return (qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL)) & 0x7ff;
    }
    if (!ep) {
        return 0;
    }
    switch (off) {
    case R_TXMAXP:
        return ep->txmaxp;
    case R_TXCSR:
        if (n == 0) {
            return ep->txcsr;
        }
        return ep->txcsr |
               ((ep->txcsr & TXCSR_TXPKTRDY) ? TXCSR_FIFONOTEMPTY : 0) |
               (ep->tx_toggle ? TXCSR_DATATOGGLE : 0);
    case R_RXMAXP:
        return ep->rxmaxp;
    case R_RXCSR:
        return ep->rxcsr | (ep->rx_toggle ? RXCSR_DATATOGGLE : 0);
    case R_RXCOUNT:
        if (n == 0) {
            return (ep->txcsr & CSR0_RXPKTRDY) ? ep->rxfifo_len : 0;
        }
        return (ep->rxcsr & RXCSR_RXPKTRDY) ? ep->rxfifo_len : 0;
    case R_TXFIFOADD:
        return ep->txfifoadd;
    case R_RXFIFOADD:
        return ep->rxfifoadd;
    }
    return 0;
}

static uint8_t musb_read8(AwSunivMusbState *s, hwaddr off)
{
    AwSunivMusbEp *ep = musb_cur_ep(s);

    if (musb_reg16(off & ~1)) {
        return musb_read16(s, off & ~1) >> ((off & 1) * 8);
    }
    switch (off) {
    case R_POWER:
        return s->power;
    case R_DEVCTL:
        return musb_devctl(s);
    case R_INDEX:
        return s->index;
    case R_VEND0:
        return s->vend0;
    case R_INTRUSB:
        return s->intrusb;
    case R_INTRUSBE:
        return s->intrusbe;
    case R_CONFIGDATA:
        return 0xde;            /* what Linux assumes for suniv */
    }
    if (!ep) {
        return 0;
    }
    switch (off) {
    case R_TXTYPE:
        return ep->txtype;
    case R_TXINTERVAL:
        return ep->txinterval;
    case R_RXTYPE:
        return ep->rxtype;
    case R_RXINTERVAL:
        return ep->rxinterval;
    case R_TXFIFOSZ:
        return ep->txfifosz;
    case R_RXFIFOSZ:
        return ep->rxfifosz;
    }
    if (off >= R_BUSCTL && off < R_BUSCTL + 8) {
        return ep->busctl[off - R_BUSCTL];
    }
    return 0;
}

static void musb_write16(AwSunivMusbState *s, hwaddr off, uint16_t v)
{
    AwSunivMusbEp *ep = musb_cur_ep(s);
    int n = s->index & 0xf;

    switch (off) {
    case R_INTRTX:
        s->intrtx &= ~v;
        musb_update_irq(s);
        return;
    case R_INTRRX:
        s->intrrx &= ~v;
        musb_update_irq(s);
        return;
    case R_INTRTXE:
        s->intrtxe = v;
        musb_update_irq(s);
        return;
    case R_INTRRXE:
        s->intrrxe = v;
        musb_update_irq(s);
        return;
    case R_FRAME:
        return;
    }
    if (!ep) {
        return;
    }
    switch (off) {
    case R_TXMAXP:
        ep->txmaxp = v;
        break;
    case R_TXCSR:
        if (n == 0) {
            musb_csr0_write(s, v);
        } else {
            musb_txcsr_write(s, n, v);
        }
        break;
    case R_RXMAXP:
        ep->rxmaxp = v;
        break;
    case R_RXCSR:
        if (n) {
            musb_rxcsr_write(s, n, v);
        }
        break;
    case R_TXFIFOADD:
        ep->txfifoadd = v;
        break;
    case R_RXFIFOADD:
        ep->rxfifoadd = v;
        break;
    }
}

static void musb_write8(AwSunivMusbState *s, hwaddr off, uint8_t v)
{
    AwSunivMusbEp *ep = musb_cur_ep(s);

    switch (off) {
    case R_POWER:
        musb_power_write(s, v);
        return;
    case R_DEVCTL:
        DPRINTF(s, "DEVCTL <- %02x", v);
        s->devctl = v & (DEVCTL_SESSION | DEVCTL_HR);
        if (musb_host_active(s)) {
            musb_connect_later(s);
        } else {
            musb_check_connect(s);
        }
        return;
    case R_INDEX:
        s->index = v;
        return;
    case R_VEND0:
        s->vend0 = v;
        return;
    case R_INTRUSB:
        s->intrusb &= ~v;
        musb_update_irq(s);
        return;
    case R_INTRUSBE:
        s->intrusbe = v;
        musb_update_irq(s);
        return;
    }
    if (!ep) {
        return;
    }
    switch (off) {
    case R_TXTYPE:
        ep->txtype = v;
        return;
    case R_TXINTERVAL:
        ep->txinterval = v;
        return;
    case R_RXTYPE:
        ep->rxtype = v;
        return;
    case R_RXINTERVAL:
        ep->rxinterval = v;
        return;
    case R_TXFIFOSZ:
        ep->txfifosz = v;
        return;
    case R_RXFIFOSZ:
        ep->rxfifosz = v;
        return;
    }
    if (off >= R_BUSCTL && off < R_BUSCTL + 8) {
        ep->busctl[off - R_BUSCTL] = v;
    }
}

static uint64_t musb_read(void *opaque, hwaddr off, unsigned size)
{
    AwSunivMusbState *s = opaque;
    uint64_t v = 0;

    if (off < 0x40) {                   /* RX FIFO of endpoint off / 4 */
        int n = off >> 2;

        if (n <= s->eps) {
            AwSunivMusbEp *ep = &s->ep[n];

            for (unsigned i = 0; i < size; i++) {
                if (ep->rxfifo_pos < ep->rxfifo_len) {
                    v |= (uint64_t)ep->rxfifo[ep->rxfifo_pos++] << (8 * i);
                }
            }
        }
        return v;
    }
    for (unsigned i = 0; i < size; i++) {
        v |= (uint64_t)musb_read8(s, off + i) << (8 * i);
    }
    return v;
}

static void musb_write(void *opaque, hwaddr off, uint64_t v, unsigned size)
{
    AwSunivMusbState *s = opaque;

    if (off < 0x40) {                   /* TX FIFO of endpoint off / 4 */
        int n = off >> 2;

        if (n <= s->eps) {
            AwSunivMusbEp *ep = &s->ep[n];

            for (unsigned i = 0; i < size; i++) {
                if (ep->txfifo_len < AW_MUSB_FIFO_MAX) {
                    ep->txfifo[ep->txfifo_len++] = v >> (8 * i);
                }
            }
        }
        return;
    }
    while (size) {
        if (musb_reg16(off & ~1)) {
            if (!(off & 1) && size >= 2) {
                musb_write16(s, off, v);
                off += 2;
                v >>= 16;
                size -= 2;
                continue;
            }
            /* byte write into a 16-bit register: merge */
            uint16_t cur = musb_read16(s, off & ~1);

            cur = (off & 1) ? (cur & 0x00ff) | ((v & 0xff) << 8)
                            : (cur & 0xff00) | (v & 0xff);
            musb_write16(s, off & ~1, cur);
        } else {
            musb_write8(s, off, v);
        }
        off++;
        v >>= 8;
        size--;
    }
}

static const MemoryRegionOps musb_ops = {
    .read = musb_read,
    .write = musb_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid = { .min_access_size = 1, .max_access_size = 4 },
    .impl = { .min_access_size = 1, .max_access_size = 4 },
};

static uint64_t musb_phy_read(void *opaque, hwaddr off, unsigned size)
{
    AwSunivMusbState *s = opaque;
    uint64_t v = 0;

    for (unsigned i = 0; i < size; i++) {
        if (off + i < sizeof(s->phy)) {
            v |= (uint64_t)s->phy[off + i] << (8 * i);
        }
    }
    return v;
}

static void musb_phy_write(void *opaque, hwaddr off, uint64_t v, unsigned size)
{
    AwSunivMusbState *s = opaque;
    uint32_t old = musb_iscr(s);

    for (unsigned i = 0; i < size; i++) {
        if (off + i < sizeof(s->phy)) {
            s->phy[off + i] = v >> (8 * i);
        }
    }
    if (musb_iscr(s) != old) {
        DPRINTF(s, "ISCR <- %08x", musb_iscr(s));
        if (musb_host_active(s)) {
            musb_connect_later(s);
        } else {
            musb_check_connect(s);
        }
    }
}

static const MemoryRegionOps musb_phy_ops = {
    .read = musb_phy_read,
    .write = musb_phy_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid = { .min_access_size = 1, .max_access_size = 4 },
    .impl = { .min_access_size = 1, .max_access_size = 4 },
};

/* ---- device ---- */

static void musb_reset_hold(Object *obj, ResetType type)
{
    AwSunivMusbState *s = AW_SUNIV_MUSB(obj);

    musb_cancel_all(s);
    timer_del(s->connect_timer);
    s->power = POWER_HSENAB;
    s->devctl = 0;
    s->index = 0;
    s->vend0 = 0;
    s->intrtx = s->intrrx = 0;
    s->intrtxe = 0x3f;
    s->intrrxe = 0x3e;
    s->intrusb = 0;
    s->intrusbe = 0x06;
    s->connected = false;
    memset(s->phy, 0, sizeof(s->phy));
    for (int i = 0; i < AW_MUSB_NUM_EP; i++) {
        AwSunivMusbEp *ep = &s->ep[i];

        ep->txmaxp = ep->txcsr = ep->rxmaxp = ep->rxcsr = 0;
        ep->txtype = ep->txinterval = ep->rxtype = ep->rxinterval = 0;
        ep->txfifosz = ep->rxfifosz = 0;
        ep->txfifoadd = ep->rxfifoadd = 0;
        memset(ep->busctl, 0, sizeof(ep->busctl));
        ep->tx_toggle = ep->rx_toggle = false;
        ep->txfifo_len = ep->rxfifo_len = ep->rxfifo_pos = 0;
    }
}

static void musb_reset_exit(Object *obj, ResetType type)
{
    musb_update_irq(AW_SUNIV_MUSB(obj));
}

static void musb_init_xfer(AwSunivMusbState *s, AwSunivMusbXfer *x,
                           int n, bool rx)
{
    x->s = s;
    x->ep = n;
    x->rx = rx;
    x->state = AW_MUSB_X_IDLE;
    usb_packet_init(&x->p);
    x->retry = timer_new_ns(QEMU_CLOCK_VIRTUAL, musb_retry_cb, x);
}

static void musb_realize(DeviceState *dev, Error **errp)
{
    AwSunivMusbState *s = AW_SUNIV_MUSB(dev);
    SysBusDevice *sbd = SYS_BUS_DEVICE(dev);

    if (s->eps >= AW_MUSB_NUM_EP) {
        error_setg(errp, "eps: at most %d", AW_MUSB_NUM_EP - 1);
        return;
    }

    memory_region_init_io(&s->iomem, OBJECT(s), &musb_ops, s,
                          TYPE_AW_SUNIV_MUSB, AW_MUSB_IOSIZE);
    memory_region_init_io(&s->phy_iomem, OBJECT(s), &musb_phy_ops, s,
                          TYPE_AW_SUNIV_MUSB "-phy", AW_MUSB_PHY_IOSIZE);
    sysbus_init_mmio(sbd, &s->iomem);
    sysbus_init_mmio(sbd, &s->phy_iomem);
    sysbus_init_irq(sbd, &s->irq);

    s->bh = qemu_bh_new_guarded(musb_bh, s, &dev->mem_reentrancy_guard);
    s->connect_timer = timer_new_ns(QEMU_CLOCK_VIRTUAL, musb_connect_cb, s);
    for (int i = 0; i < AW_MUSB_NUM_EP; i++) {
        musb_init_xfer(s, &s->ep[i].tx, i, false);
        musb_init_xfer(s, &s->ep[i].rx, i, true);
    }

    usb_bus_new(&s->bus, sizeof(s->bus), &musb_bus_ops, dev);
    usb_register_port(&s->bus, &s->port, s, 0, &musb_port_ops,
                      USB_SPEED_MASK_LOW | USB_SPEED_MASK_FULL |
                      USB_SPEED_MASK_HIGH);
}

static const Property musb_properties[] = {
    DEFINE_PROP_UINT32("debug", AwSunivMusbState, debug, 0),
    /* endpoints besides 0. The chip has 3; Linux believes 5 (sunxi.c) */
    DEFINE_PROP_UINT32("eps", AwSunivMusbState, eps, 3),
    /* 0: the devices take each packet at once */
    DEFINE_PROP_UINT32("busyout", AwSunivMusbState, busyout, 0),
};

static const VMStateDescription musb_vmstate = {
    .name = TYPE_AW_SUNIV_MUSB,
    .unmigratable = 1,
};

static void musb_class_init(ObjectClass *oc, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(oc);
    ResettableClass *rc = RESETTABLE_CLASS(oc);

    dc->realize = musb_realize;
    rc->phases.hold = musb_reset_hold;
    rc->phases.exit = musb_reset_exit;
    device_class_set_props(dc, musb_properties);
    dc->vmsd = &musb_vmstate;
    set_bit(DEVICE_CATEGORY_USB, dc->categories);
}

static const TypeInfo musb_info = {
    .name = TYPE_AW_SUNIV_MUSB,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(AwSunivMusbState),
    .class_init = musb_class_init,
};

static void musb_register_types(void)
{
    type_register_static(&musb_info);
}

type_init(musb_register_types)
