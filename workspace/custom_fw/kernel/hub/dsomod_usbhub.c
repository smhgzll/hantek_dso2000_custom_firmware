// SPDX-License-Identifier: GPL-2.0
/*
 * dsomod_usbhub - a USB hub at the scope's port, with room left for what is
 * plugged into it (docs/USB_HUB.md)
 *
 * The scope's USB controller (MUSB) can receive on three endpoints besides
 * the one for commands. sunxi.c believes in five, and the kernel gives each
 * interrupt endpoint of each device one of them for good. A hub takes one
 * only to say "something was plugged in or out", many hubs with seven sockets
 * are two hubs in one box and take two, and a WiFi adapter that needs two
 * then gets the numbers 4 and 5, which this chip does not have: it never
 * hears an answer ("ath9k_htc: Target is unresponsive").
 *
 * This module
 *  - takes the endpoints that do not exist out of the choice,
 *  - stops the transfer each hub waits for news with, which gives its
 *    endpoint back, and asks the hubs' sockets itself, every poll_ms. When a
 *    socket has news, the hub driver is told in the way it always is, and
 *    does the rest,
 *  - takes a needless job off the processor: at every interrupt of the
 *    controller, thousands a second while a radio stick sends, the driver
 *    starts a work item that looks whether something was plugged in at the
 *    port. That was a tenth of the processor. It is done every poll_ms now.
 *
 * And it shares the controller's buffer memory out again. sunxi.c lays ten
 * buffers of 512 bytes one behind the other, 5 KB. The chip seems to have
 * 2 KB: what lies beyond begins at 0 again. Then the last 64 bytes of a full
 * packet on endpoint 2 are written over the buffer of the commands, and
 * endpoint 3 receives into the buffer of endpoint 1. Seen on a real DSO2D15
 * (2026-12-23): with a radio stick's samples on endpoint 2, commands to it
 * failed, up to one in three; with them on endpoint 1 no command failed, but
 * the WiFi adapter's messages on 3 came garbled now and then. The new layout
 * has two buffers of 512 bytes for receiving, one for sending, which all
 * share, and small ones for interrupt endpoints. It is made as soon as
 * nothing uses endpoint 2 and 3.
 *
 * Nothing in the kernel is patched and nothing is written to the flash;
 * unloading it gives the hubs their transfers back, if there is room.
 *
 *   poll_ms=N   how often the sockets are asked (500)
 *   calm=0      leave the work item as it is
 *   share=0     leave the buffers as they are
 */
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/slab.h>
#include <linux/usb.h>
#include <linux/usb/hcd.h>
#include <linux/usb/ch11.h>
#include <linux/workqueue.h>
#include "musb_core.h"
#include "musb_host.h"
#include "hub.h"

static unsigned int poll_ms = 500;
module_param(poll_ms, uint, 0644);
static bool calm = true;
module_param(calm, bool, 0444);
static bool share = true;
module_param(share, bool, 0444);
static bool shared;                           /* the buffers are the new ones (to be read) */
module_param(shared, bool, 0444);
static unsigned int hubs;                     /* how many it looks after (to be read) */
module_param(hubs, uint, 0444);
static unsigned int news;                     /* how often a socket had news */
module_param(news, uint, 0444);
static unsigned int unanswered;               /* questions a hub did not answer */
module_param(unanswered, uint, 0444);

#define MAX_HUBS 6

static struct device *dev;
static struct musb *musb;
static struct { u16 tx, rx; bool is; } none[MUSB_C_NUM_EPS];
static struct usb_port_status *answer;
static struct delayed_work work;
static bool ending, held;

static int is_musb(struct device *d, void *data)
{
	return !strncmp(dev_name(d), "musb-hdrc", 9) && d->driver && dev_get_drvdata(d);
}

/* the endpoints that sunxi.c lists and the chip lacks: their size registers
 * stay 0 whatever is written */
static void endpoints(bool out)
{
	unsigned long flags;
	unsigned int found = 0;
	u8 idx;
	int i;

	pm_runtime_get_sync(musb->controller);
	spin_lock_irqsave(&musb->lock, flags);
	idx = musb_readb(musb->mregs, MUSB_INDEX);
	for (i = 2; i < musb->nr_endpoints; i++) {
		struct musb_hw_ep *h = &musb->endpoints[i];

		if (!out) {
			if (none[i].is) {
				h->max_packet_sz_tx = none[i].tx;
				h->max_packet_sz_rx = none[i].rx;
			}
			continue;
		}
		if (none[i].is)
			continue;
		musb_writeb(musb->mregs, MUSB_INDEX, i);
		if (musb_readb(musb->mregs, MUSB_RXFIFOSZ) || h == musb->bulk_ep || h->in_qh || h->out_qh)
			continue;
		none[i].tx = h->max_packet_sz_tx;
		none[i].rx = h->max_packet_sz_rx;
		none[i].is = true;
		found |= 1U << i;
		h->max_packet_sz_tx = h->max_packet_sz_rx = 0;
	}
	musb_writeb(musb->mregs, MUSB_INDEX, idx);
	spin_unlock_irqrestore(&musb->lock, flags);
	pm_runtime_put(musb->controller);
	for (i = 2; found >> i; i++)
		if (found >> i & 1)
			pr_info("dsomod_usbhub: this chip has no endpoint %d\n", i);
}

/* The work item cannot be started while it is marked as waiting, so it stays
 * marked, and turn() calls what it does. As a gadget (the USB console) the
 * driver keeps its own way. */
static void hold(void)
{
	int i;

	for (i = 0; i < 20 && !held; i++) {
		cancel_delayed_work_sync(&musb->irq_work);
		held = !test_and_set_bit(WORK_STRUCT_PENDING_BIT, work_data_bits(&musb->irq_work.work));
	}
}

static void let_go(void)
{
	if (!held)
		return;
	held = false;
	clear_bit(WORK_STRUCT_PENDING_BIT, work_data_bits(&musb->irq_work.work));
	schedule_delayed_work(&musb->irq_work, 0);
}

/* endpoint 0 has the first 64 bytes, endpoint 1 the 1024 after them, as before */
static const struct { u16 tx_at, tx, rx_at, rx; } LAYOUT[4] = {
	[2] = { 1856, 64, 1088, 512 },
	[3] = { 1920, 64, 1600, 256 },
};
static struct { u16 tx_at, tx, rx_at, rx; bool tx_double, rx_double; } was[4];

static void buffers(int n, u16 tx_at, u16 tx, u16 rx_at, u16 rx)
{
	void __iomem *base = musb->mregs;

	musb_writeb(base, MUSB_INDEX, n);
	musb_writeb(base, MUSB_TXFIFOSZ, ffs(tx) - 1 - 3);
	musb_writew(base, MUSB_TXFIFOADD, tx_at >> 3);
	musb_writeb(base, MUSB_RXFIFOSZ, ffs(rx) - 1 - 3);
	musb_writew(base, MUSB_RXFIFOADD, rx_at >> 3);
	musb->endpoints[n].max_packet_sz_tx = tx;
	musb->endpoints[n].max_packet_sz_rx = rx;
}

/* on: the new layout; 0: the kernel's. Only while endpoint 2 and 3 are free
 * and have the sizes this knows (dsomod_usbfifo may have been here) */
static bool lay_out(bool on)
{
	unsigned long flags;
	bool ok = true, done = false;
	u8 idx;
	int i;

	pm_runtime_get_sync(musb->controller);
	spin_lock_irqsave(&musb->lock, flags);
	for (i = 2; i < 4; i++) {
		struct musb_hw_ep *h = &musb->endpoints[i];

		if (i >= musb->nr_endpoints || h->in_qh || h->out_qh || h == musb->bulk_ep || h->is_shared_fifo)
			ok = false;
		else if (h->max_packet_sz_tx != (on ? 512 : LAYOUT[i].tx) || h->max_packet_sz_rx != (on ? 512 : LAYOUT[i].rx))
			ok = false;
	}
	if (ok) {
		idx = musb_readb(musb->mregs, MUSB_INDEX);
		for (i = 2; i < 4; i++) {
			struct musb_hw_ep *h = &musb->endpoints[i];

			if (on) {
				musb_writeb(musb->mregs, MUSB_INDEX, i);
				was[i].tx_at = musb_readw(musb->mregs, MUSB_TXFIFOADD) << 3;
				was[i].rx_at = musb_readw(musb->mregs, MUSB_RXFIFOADD) << 3;
				was[i].tx = h->max_packet_sz_tx;
				was[i].rx = h->max_packet_sz_rx;
				was[i].tx_double = h->tx_double_buffered;
				was[i].rx_double = h->rx_double_buffered;
				buffers(i, LAYOUT[i].tx_at, LAYOUT[i].tx, LAYOUT[i].rx_at, LAYOUT[i].rx);
				h->tx_double_buffered = h->rx_double_buffered = false;
			} else {
				buffers(i, was[i].tx_at, was[i].tx, was[i].rx_at, was[i].rx);
				h->tx_double_buffered = was[i].tx_double;
				h->rx_double_buffered = was[i].rx_double;
			}
		}
		musb_writeb(musb->mregs, MUSB_INDEX, idx);
		done = true;
	}
	spin_unlock_irqrestore(&musb->lock, flags);
	pm_runtime_put(musb->controller);
	if (done)
		pr_info("dsomod_usbhub: the controller's buffers are %s\n", on ? "within 2 KB" : "as before");
	return done;
}

struct list {
	int n;
	struct usb_device *d[MAX_HUBS];
};

/* Only takes note of them: a device cannot go while the kernel's list is at
 * it, so nothing in here may wait for a lock. */
static int collect(struct usb_device *d, void *data)
{
	struct list *l = data;

	if (d->parent && d->descriptor.bDeviceClass == USB_CLASS_HUB && l->n < MAX_HUBS && bus_to_hcd(d->bus) == musb->hcd)
		l->d[l->n++] = usb_get_dev(d);
	return 0;
}

/* (with the device's lock) */
static struct usb_hub *hub_of(struct usb_device *d)
{
	struct usb_hub *h;

	if (d->state != USB_STATE_CONFIGURED || !d->actconfig || !d->maxchild)
		return NULL;
	h = usb_get_intfdata(d->actconfig->interface[0]);
	if (!h || h->hdev != d || !h->urb || h->disconnected || h->quiescing)
		return NULL;
	return h;
}

/* the hub driver's own way to hear of news, without its transfer */
static void tell(struct usb_hub *h, unsigned long bits)
{
	unsigned long flags;
	int i, n = min_t(int, h->hdev->maxchild / 8 + 1, sizeof(*h->buffer));

	spin_lock_irqsave(&h->irq_urb_lock, flags);
	h->quiescing = 1;                     /* hub_irq() then does not start it again; */
	spin_unlock_irqrestore(&h->irq_urb_lock, flags);
	for (i = 0; i < n; i++)
		(*h->buffer)[i] = bits >> (8 * i);
	h->urb->actual_length = n;
	h->urb->status = 0;
	h->urb->complete(h->urb);
	spin_lock_irqsave(&h->irq_urb_lock, flags);
	h->quiescing = 0;                     /* hub_event() waits for the device's lock, so it never sees that */
	spin_unlock_irqrestore(&h->irq_urb_lock, flags);
}

static void look(struct usb_device *d)
{
	struct usb_hub *h;
	unsigned long bits = 0;
	int p, r;

	if (!usb_trylock_device(d))
		return;                       /* the hub driver is at work there */
	h = hub_of(d);
	if (!h)
		goto out;
	usb_disable_autosuspend(d);           /* a hub that sleeps would call through its parent's transfer */
	del_timer_sync(&h->irq_urb_retry);
	usb_kill_urb(h->urb);
	for (p = 1; p <= d->maxchild; p++) {
		r = usb_control_msg(d, usb_rcvctrlpipe(d, 0), USB_REQ_GET_STATUS, USB_DIR_IN | USB_RT_PORT, 0, p, answer, 4, 300);
		if (r != 4) {
			unanswered++;
			break;                /* it is asked again next time */
		}
		if (le16_to_cpu(answer->wPortChange))
			bits |= 1UL << p;
	}
	if (bits) {
		news++;
		tell(h, bits);
	}
out:
	usb_unlock_device(d);
}

static void turn(struct work_struct *w)
{
	struct list l = { 0 };
	int i;

	if (calm && is_host_active(musb))
		hold();
	else
		let_go();
	if (held)
		musb->irq_work.work.func(&musb->irq_work.work);
	endpoints(true);                      /* (one may have been in use when this was loaded) */
	usb_for_each_dev(&l, collect);
	hubs = l.n;
	for (i = 0; i < l.n; i++) {
		look(l.d[i]);
		usb_put_dev(l.d[i]);
	}
	if (share && !shared)
		shared = lay_out(true);
	if (!ending)
		schedule_delayed_work(&work, msecs_to_jiffies(clamp(poll_ms, 50u, 10000u)));
}

static int __init usbhub_init(void)
{
	dev = bus_find_device(&platform_bus_type, NULL, NULL, is_musb);
	if (!dev)
		return -ENODEV;
	musb = dev_get_drvdata(dev);
	if (!musb->hcd) {
		put_device(dev);
		return -ENODEV;
	}
	answer = kmalloc(sizeof(*answer), GFP_KERNEL);
	if (!answer) {
		put_device(dev);
		return -ENOMEM;
	}
	INIT_DELAYED_WORK(&work, turn);
	schedule_delayed_work(&work, 0);
	return 0;
}

static void __exit usbhub_exit(void)
{
	struct list l = { 0 };
	int i;

	ending = true;
	cancel_delayed_work_sync(&work);
	let_go();
	if (shared && !lay_out(false))
		pr_info("dsomod_usbhub: the buffers stay within 2 KB: they are in use\n");
	endpoints(false);
	usb_for_each_dev(&l, collect);
	for (i = 0; i < l.n; i++) {
		struct usb_hub *h;

		usb_lock_device(l.d[i]);
		h = hub_of(l.d[i]);
		if (h) {
			int r = usb_submit_urb(h->urb, GFP_KERNEL);

			if (r)
				pr_info("dsomod_usbhub: no room for hub %s: what is plugged in later is not seen (%d)\n", dev_name(&l.d[i]->dev), r);
			usb_enable_autosuspend(l.d[i]);
		}
		usb_unlock_device(l.d[i]);
		usb_put_dev(l.d[i]);
	}
	kfree(answer);
	put_device(dev);
}

module_init(usbhub_init);
module_exit(usbhub_exit);
MODULE_LICENSE("GPL v2");
MODULE_DESCRIPTION("USB hubs without a receive endpoint of their own, for the scope's MUSB controller");
