// SPDX-License-Identifier: GPL-2.0
/*
 * dsomod_usbfifo - room for a USB camera's packets in the scope's USB
 * controller (docs/CAMERA.md)
 *
 * sunxi.c gives each of the MUSB's five endpoints a buffer of 512 bytes per
 * direction. Many USB 2.0 cameras send their pictures only in isochronous
 * packets of 1024 bytes, and musb_schedule() then finds no endpoint ("int
 * hwep alloc failed"). This module joins the two buffers of one endpoint that
 * nothing uses (send and receive lie next to each other) to one of 1024 bytes
 * for receiving. Unloading it puts the buffers back; nothing is written to
 * the flash, and no other endpoint changes.
 *
 *   ep=N     this endpoint (2 to 5); 0: the first free one of 3, 2, 4, 5
 *   place=1  behind all the other buffers instead (needs 8 KB of buffer
 *            memory in the controller; the endpoint then keeps its send buffer)
 *
 * Afterwards /sys/module/dsomod_usbfifo/parameters/ep says which one it is.
 */
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/usb.h>
#include "musb_core.h"
#include "musb_host.h"

static int ep;
module_param(ep, int, 0444);
static int place;
module_param(place, int, 0444);

#define NEED 1024

static struct device *dev;
static struct musb *musb;
static u16 old_txadd, old_rxadd, old_txmax, old_rxmax;
static u8 old_txsz, old_rxsz;
static bool old_txdb, old_rxdb;

static int is_musb(struct device *d, void *data)
{
	return !strncmp(dev_name(d), "musb-hdrc", 9) && d->driver && dev_get_drvdata(d);
}

static bool is_free(int n)
{
	struct musb_hw_ep *h = &musb->endpoints[n];

	return n > 1 && n < musb->nr_endpoints && h != musb->bulk_ep && !h->in_qh && !h->out_qh &&
	       !h->is_shared_fifo && h->max_packet_sz_rx;
}

static int __init usbfifo_init(void)
{
	static const u8 order[] = { 3, 2, 4, 5 };
	void __iomem *base;
	struct musb_hw_ep *h;
	unsigned long flags;
	u32 at, end = 0;
	u8 idx;
	int i, err = 0;

	dev = bus_find_device(&platform_bus_type, NULL, NULL, is_musb);
	if (!dev)
		return -ENODEV;
	musb = dev_get_drvdata(dev);
	base = musb->mregs;

	pm_runtime_get_sync(musb->controller);
	spin_lock_irqsave(&musb->lock, flags);
	if (!ep) {
		for (i = 0; i < ARRAY_SIZE(order) && !ep; i++)
			if (is_free(order[i]))
				ep = order[i];
		if (!ep)
			err = -EBUSY;
	} else if (ep < 2 || ep >= musb->nr_endpoints)
		err = -EINVAL;
	else if (!is_free(ep))
		err = -EBUSY;
	if (err)
		goto out;

	idx = musb_readb(base, MUSB_INDEX);
	for (i = 1; i < musb->nr_endpoints; i++) {     /* where the last buffer ends */
		musb_writeb(base, MUSB_INDEX, i);
		at = musb_readw(base, MUSB_RXFIFOADD) * 8 + musb->endpoints[i].max_packet_sz_rx;
		end = max(end, at);
		at = musb_readw(base, MUSB_TXFIFOADD) * 8 + musb->endpoints[i].max_packet_sz_tx;
		end = max(end, at);
	}
	h = &musb->endpoints[ep];
	musb_writeb(base, MUSB_INDEX, ep);
	old_txadd = musb_readw(base, MUSB_TXFIFOADD);
	old_rxadd = musb_readw(base, MUSB_RXFIFOADD);
	old_txsz = musb_readb(base, MUSB_TXFIFOSZ);
	old_rxsz = musb_readb(base, MUSB_RXFIFOSZ);
	old_txmax = h->max_packet_sz_tx;
	old_rxmax = h->max_packet_sz_rx;
	old_txdb = h->tx_double_buffered;
	old_rxdb = h->rx_double_buffered;

	if (place) {
		at = ALIGN(end, 8);
		if (at + NEED > 1 << (musb->config->ram_bits + 2))
			err = -ENOSPC;
	} else {
		at = min(old_txadd, old_rxadd) * 8;
		if (abs(old_rxadd - old_txadd) * 8 != old_txmax || old_txmax + old_rxmax < NEED)
			err = -ENOSPC;
	}
	if (!err) {
		musb_writeb(base, MUSB_RXFIFOSZ, ffs(NEED) - 1 - 3);
		musb_writew(base, MUSB_RXFIFOADD, at >> 3);
		h->rx_double_buffered = false;
		h->max_packet_sz_rx = NEED;
		if (!place)
			h->max_packet_sz_tx = 0;       /* musb_schedule() leaves it alone */
		i = musb_readb(base, MUSB_RXFIFOSZ);
		pr_info("dsomod_usbfifo: endpoint %d receives %d bytes at %u (size %02x, at %04x; before %u at %u; all end at %u)\n",
			ep, NEED, at, i, musb_readw(base, MUSB_RXFIFOADD), old_rxmax, old_rxadd * 8, end);
	}
	musb_writeb(base, MUSB_INDEX, idx);
out:
	spin_unlock_irqrestore(&musb->lock, flags);
	pm_runtime_put(musb->controller);
	if (err) {
		pr_info("dsomod_usbfifo: endpoint %d: error %d\n", ep, err);
		put_device(dev);
	}
	return err;
}

static void __exit usbfifo_exit(void)
{
	struct musb_hw_ep *h = &musb->endpoints[ep];
	void __iomem *base = musb->mregs;
	unsigned long flags;
	u8 idx;

	pm_runtime_get_sync(musb->controller);
	spin_lock_irqsave(&musb->lock, flags);
	idx = musb_readb(base, MUSB_INDEX);
	musb_writeb(base, MUSB_INDEX, ep);
	musb_writeb(base, MUSB_RXFIFOSZ, old_rxsz);
	musb_writew(base, MUSB_RXFIFOADD, old_rxadd);
	musb_writeb(base, MUSB_TXFIFOSZ, old_txsz);
	musb_writew(base, MUSB_TXFIFOADD, old_txadd);
	musb_writeb(base, MUSB_INDEX, idx);
	h->max_packet_sz_rx = old_rxmax;
	h->max_packet_sz_tx = old_txmax;
	h->rx_double_buffered = old_rxdb;
	h->tx_double_buffered = old_txdb;
	spin_unlock_irqrestore(&musb->lock, flags);
	pm_runtime_put(musb->controller);
	put_device(dev);
	pr_info("dsomod_usbfifo: endpoint %d is as before\n", ep);
}

module_init(usbfifo_init);
module_exit(usbfifo_exit);
MODULE_LICENSE("GPL v2");
MODULE_DESCRIPTION("A 1024-byte receive buffer in the MUSB controller, for USB cameras");
