// SPDX-License-Identifier: GPL-2.0
/*
 * dsomod_usbfifo - room for a USB camera's packets in the scope's USB
 * controller (docs/CAMERA.md)
 *
 * sunxi.c believes that this chip's MUSB has five endpoints and gives each a
 * buffer of 512 bytes per direction. It has three: the size registers of 4 and
 * 5 stay 0 whatever is written (read on a real DSO2D15, 2026-12-21). Many USB 2.0 cameras send their pictures only in isochronous
 * packets of 1024 bytes, and musb_schedule() then finds no endpoint ("int
 * hwep alloc failed"). This module joins the two buffers of one endpoint that
 * nothing uses (send and receive lie next to each other) to one of 1024 bytes
 * for receiving. Unloading it puts the buffers back; nothing is written to
 * the flash, and no other endpoint changes.
 *
 *   ep=N     this endpoint; 0: the first free one of 3, 2, 4, 5 that exists
 *   place=1  behind all the other buffers instead (needs more than 4 KB of
 *            buffer memory in the controller)
 *   place=2  where endpoint 1's buffers are, if no bulk transfer needs them
 *   show=1   nothing but the registers into the kernel log
 *
 * While it is loaded, the kernel does not choose endpoints that do not exist.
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
static int show;                              /* only tell the kernel log what is there */
module_param(show, int, 0444);

#define NEED 1024

static struct device *dev;
static struct musb *musb;
static u16 old_txadd, old_rxadd, old_txmax, old_rxmax;
static u8 old_txsz, old_rxsz;
static bool old_txdb, old_rxdb;
static struct { u16 tx, rx; bool is; } none[MUSB_C_NUM_EPS];

static int is_musb(struct device *d, void *data)
{
	return !strncmp(dev_name(d), "musb-hdrc", 9) && d->driver && dev_get_drvdata(d);
}

/* the chip has it: its size register keeps what the driver wrote (INDEX is changed) */
static bool is_there(int n)
{
	musb_writeb(musb->mregs, MUSB_INDEX, n);
	return musb_readb(musb->mregs, MUSB_RXFIFOSZ);
}

static bool is_free(int n)
{
	struct musb_hw_ep *h = &musb->endpoints[n];

	return n > 1 && n < musb->nr_endpoints && h != musb->bulk_ep && !h->in_qh && !h->out_qh &&
	       !h->is_shared_fifo && h->max_packet_sz_rx && is_there(n);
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
	idx = musb_readb(base, MUSB_INDEX);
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
	if (err && !show)
		goto out;
	err = 0;

	for (i = 1; i < musb->nr_endpoints; i++) {     /* where the last buffer ends */
		if (!is_there(i))
			continue;
		at = musb_readw(base, MUSB_RXFIFOADD) * 8 + musb->endpoints[i].max_packet_sz_rx;
		end = max(end, at);
		at = musb_readw(base, MUSB_TXFIFOADD) * 8 + musb->endpoints[i].max_packet_sz_tx;
		end = max(end, at);
	}
	if (show) {
		pr_info("dsomod_usbfifo: %d endpoints, ram_bits %d, dyn_fifo %d, bulk on %d\n", musb->nr_endpoints, musb->config->ram_bits, musb->dyn_fifo, musb->bulk_ep ? musb->bulk_ep->epnum : -1);
		for (i = 0; i < musb->nr_endpoints; i++) {
			h = &musb->endpoints[i];
			musb_writeb(base, MUSB_INDEX, i);
			pr_info("dsomod_usbfifo: %d: tx %u at %04x size %02x%s%s, rx %u at %04x size %02x%s%s, shared %d, index reads %d\n", i,
				h->max_packet_sz_tx, musb_readw(base, MUSB_TXFIFOADD), musb_readb(base, MUSB_TXFIFOSZ), h->out_qh ? " used" : "", h->tx_double_buffered ? " double" : "",
				h->max_packet_sz_rx, musb_readw(base, MUSB_RXFIFOADD), musb_readb(base, MUSB_RXFIFOSZ), h->in_qh ? " used" : "", h->rx_double_buffered ? " double" : "",
				h->is_shared_fifo, musb_readb(base, MUSB_INDEX));
		}
		err = -ECANCELED;
		goto out;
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

	if (place == 2) {
		musb_writeb(base, MUSB_INDEX, 1);
		at = min(musb_readw(base, MUSB_TXFIFOADD), musb_readw(base, MUSB_RXFIFOADD)) * 8;
		if (musb->endpoints[1].max_packet_sz_tx + musb->endpoints[1].max_packet_sz_rx < NEED)
			err = -ENOSPC;
		else if (!list_empty(&musb->in_bulk) || !list_empty(&musb->out_bulk))
			err = -EBUSY;
		musb_writeb(base, MUSB_INDEX, ep);
	} else if (place) {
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
		h->max_packet_sz_tx = 0;               /* musb_schedule() leaves it alone */
		i = musb_readb(base, MUSB_RXFIFOSZ);
		pr_info("dsomod_usbfifo: endpoint %d receives %d bytes at %u (size %02x, at %04x; before %u at %u; all end at %u)\n",
			ep, NEED, at, i, musb_readw(base, MUSB_RXFIFOADD), old_rxmax, old_rxadd * 8, end);
		for (i = 2; i < musb->nr_endpoints; i++) {
			h = &musb->endpoints[i];
			if (is_there(i) || h->in_qh || h->out_qh || h == musb->bulk_ep)
				continue;
			none[i].tx = h->max_packet_sz_tx;
			none[i].rx = h->max_packet_sz_rx;
			none[i].is = true;
			h->max_packet_sz_tx = h->max_packet_sz_rx = 0;
			pr_info("dsomod_usbfifo: this chip has no endpoint %d\n", i);
		}
	}
out:
	musb_writeb(base, MUSB_INDEX, idx);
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
	int i;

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
	for (i = 0; i < MUSB_C_NUM_EPS; i++) {
		if (!none[i].is)
			continue;
		musb->endpoints[i].max_packet_sz_tx = none[i].tx;
		musb->endpoints[i].max_packet_sz_rx = none[i].rx;
	}
	spin_unlock_irqrestore(&musb->lock, flags);
	pm_runtime_put(musb->controller);
	put_device(dev);
	pr_info("dsomod_usbfifo: endpoint %d is as before\n", ep);
}

module_init(usbfifo_init);
module_exit(usbfifo_exit);
MODULE_LICENSE("GPL v2");
MODULE_DESCRIPTION("A 1024-byte receive buffer in the MUSB controller, for USB cameras");
