// SPDX-License-Identifier: GPL-2.0
/*
 * dsomod_usbhub - a USB hub at the scope's port, with room left for what is
 * plugged into it (docs/RTLSDR.md, "A hub at the scope's port")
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
 * And it lets all interrupt endpoints share one of the controller's. A
 * keyboard's receiver has two or three of them, a WiFi adapter one, and the
 * kernel wants an endpoint of the controller for each, for good. With both in
 * a hub nothing was left for the WiFi adapter's data: it had to share with the
 * radio stick, which never pauses, and the network was gone as soon as the
 * radio played (seen on a real DSO2D15, 2026-12-24). They have next to nothing
 * to say, so they take turns on endpoint 3 now, a few milliseconds each; 1 and
 * 2 are for data. The hardware asks a device in its turn as before; at the end
 * of a turn the request is taken back, and only when no packet came meanwhile
 * the next device has the endpoint. A slow device behind a fast hub is asked in
 * two steps that lie some tenths of a millisecond apart, and an answer that is
 * not fetched is gone (a key that seems to stay down). So a turn ends late in
 * the bus's frame of 1 ms, when both steps are over: the controller counts the
 * frames, and as its clock and the processor's come from the same crystal, the
 * place in the frame is known from one look on.
 *
 * And it keeps the sending endpoint alive. What the devices are sent goes out
 * over endpoint 1, where the kernel gives each 16 ms to take a packet, so that
 * the others get their turn. When the time is over and there is no other, it
 * means to go on with the same device, but musb_host_tx() writes a 1 to the bit
 * that says "time over", which only a 0 clears: the endpoint stands still for
 * good. A WiFi adapter that is sent much at once then receives, but sends no
 * more (on a DSO2D15 after seconds to a minute; TXCSR stayed at 0x0183). The
 * kernel writes its registers through a pointer, so that one write is put right
 * on its way.
 *
 * Nothing in the kernel is patched and nothing is written to the flash;
 * unloading it gives the hubs their transfers back, if there is room.
 *
 *   poll_ms=N   how often the sockets are asked (500)
 *   calm=0      leave the work item as it is
 *   share=0     leave the buffers as they are
 *   turns=0     an endpoint for each interrupt endpoint, as the kernel does it
 *   again=0     leave the sending endpoint as it is when the time is over
 */
#include <linux/delay.h>
#include <linux/hrtimer.h>
#include <linux/kallsyms.h>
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
static bool turns = true;
module_param(turns, bool, 0444);
static bool again = true;
module_param(again, bool, 0644);
static unsigned int waited;                   /* how often a device took longer than its time and was given more */
module_param(waited, uint, 0444);
static unsigned int sharing;                  /* how many interrupt endpoints share one now (to be read) */
module_param(sharing, uint, 0444);
static unsigned int passed;                   /* how often the turn went on */
module_param(passed, uint, 0444);
static unsigned int late;                     /* a packet came just as a turn ended: it was kept, the turn went on */
module_param(late, uint, 0444);
static unsigned int skewed;                   /* the timer came at a bad place in the frame: the turn ended a frame later */
module_param(skewed, uint, 0444);
static unsigned int looked;                   /* how often the place in the frame had to be looked for */
module_param(looked, uint, 0444);
static unsigned int hubs;                     /* how many it looks after (to be read) */
module_param(hubs, uint, 0444);
static unsigned int news;                     /* how often a socket had news */
module_param(news, uint, 0444);
static unsigned int unanswered;               /* questions a hub did not answer */
module_param(unanswered, uint, 0444);

#define MAX_HUBS 6

static struct device *dev;
static struct musb *musb;
static struct usb_port_status *answer;
static struct delayed_work work;
static bool ending, held;

static int is_musb(struct device *d, void *data)
{
	return !strncmp(dev_name(d), "musb-hdrc", 9) && d->driver && dev_get_drvdata(d);
}

/* ---- the sending endpoint ---- */

#define SEND_AGAIN (MUSB_TXCSR_H_WZC_BITS | MUSB_TXCSR_TXPKTRDY)

static void (*kernel_writew)(void __iomem *addr, unsigned offset, u16 data);

/* in place of the kernel's. musb_host_tx() writes just this value when the time
 * is over (and for a further packet: then the bit is not set); what goes to the
 * chip is what musb_bulk_nak_timeout() writes, which has it right */
static void our_writew(void __iomem *addr, unsigned offset, u16 data)
{
	if (offset == MUSB_TXCSR && data == SEND_AGAIN && again) {
		u16 csr = musb_readw(addr, offset);

		if (csr & MUSB_TXCSR_H_NAKTIMEOUT) {
			data = (csr | MUSB_TXCSR_H_WZC_BITS) & ~MUSB_TXCSR_H_NAKTIMEOUT;
			waited++;
		}
	}
	kernel_writew(addr, offset, data);
}

static void send_right(bool on)
{
	unsigned long flags;

	spin_lock_irqsave(&musb->lock, flags);
	if (on) {
		kernel_writew = musb_writew;
		musb_writew = our_writew;
	} else if (musb_writew == our_writew) {
		musb_writew = kernel_writew;
	}
	spin_unlock_irqrestore(&musb->lock, flags);
	if (!on)
		msleep(20);                   /* one may still be in our_writew() */
}

/* The endpoints that sunxi.c lists and the chip lacks: their size registers
 * stay 0 whatever is written. They stay out of the choice when this is
 * unloaded: nothing ever comes on them (a USB stick waited there for good). */
static void endpoints(void)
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

		if (!h->max_packet_sz_tx && !h->max_packet_sz_rx)
			continue;
		musb_writeb(musb->mregs, MUSB_INDEX, i);
		if (musb_readb(musb->mregs, MUSB_RXFIFOSZ) || h == musb->bulk_ep || h->in_qh || h->out_qh)
			continue;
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

static bool is_new(void)
{
	int i;

	for (i = 2; i < 4; i++)
		if (i >= musb->nr_endpoints || musb->endpoints[i].max_packet_sz_tx != LAYOUT[i].tx ||
		    musb->endpoints[i].max_packet_sz_rx != LAYOUT[i].rx)
			return false;
	return true;
}

/* on: the new layout; 0: the kernel's. Only while endpoint 2 and 3 are free
 * and have the sizes this knows (dsomod_usbfifo may have been here) */
static bool lay_out(bool on)
{
	unsigned long flags;
	bool ok = true, done = false, there = false;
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
	if (on && !ok && !was[2].rx)          /* they stayed when a copy of this was unloaded with devices at work */
		there = is_new();
	if (ok && (on || was[2].rx)) {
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
	return done || there;
}

/* ---- one endpoint for all interrupt endpoints ---- */

#define POOL_EP 3
static LIST_HEAD(pool);                       /* of musb_qh, the first one has the endpoint; musb->lock */
static struct musb_hw_ep *pool_ep;            /* set: in use */
static u16 pool_size;
static struct hrtimer pool_timer;
static const struct hc_driver *old_driver;
static struct hc_driver new_driver;
static void (*start_urb)(struct musb *musb, int is_in, struct musb_qh *qh);

/* A high speed device (the WiFi adapter, whose driver waits for each answer)
 * gets the most of the time; a slower one is asked once a frame (1 ms) */
static int turn_of(struct musb_qh *qh)
{
	return qh && qh->dev->speed == USB_SPEED_HIGH ? 8 : 2;
}

static u8 interval_of(struct usb_device *d, const struct usb_endpoint_descriptor *e)
{
	return d->speed == USB_SPEED_HIGH ? clamp_t(u8, e->bInterval, 1, 4) : 1;
}

/* ---- the place in the frame */
#define FRAME_NS 1000000
#define END_NS    800000                      /* where a turn should end */
#define EARLY_NS  700000                      /* and where it still may */
#define LATE_NS   960000
static ktime_t frame_at;                      /* when frame frame_n began; musb->lock */
static unsigned int frame_n;
static bool frame_ok;

static void find_frame(void)
{
	ktime_t t0 = ktime_get(), a = t0, b;
	unsigned int was_n = musb_readw(musb->mregs, MUSB_FRAME) & 0x7ff, n;
	unsigned long flags;

	looked++;
	while (ktime_to_ns(ktime_sub(a, t0)) < 4 * FRAME_NS) {
		b = ktime_get();
		n = musb_readw(musb->mregs, MUSB_FRAME) & 0x7ff;
		if (n != was_n && ktime_to_ns(ktime_sub(b, a)) < 20000) {
			spin_lock_irqsave(&musb->lock, flags);
			frame_at = b;
			frame_n = n;
			frame_ok = true;
			spin_unlock_irqrestore(&musb->lock, flags);
			return;
		}
		was_n = n;
		a = b;
	}
}

/* (with musb->lock) nanoseconds since the frame began, or -1: not known. The
 * controller's own count has to agree: it begins anew when the port is reset. */
static int in_frame(void)
{
	s64 d;
	int n, pos;

	if (!frame_ok)
		return -1;
	d = ktime_to_ns(ktime_sub(ktime_get(), frame_at));
	n = div_s64(d, FRAME_NS);
	pos = d - (s64)n * FRAME_NS;
	frame_at = ktime_add_ns(frame_at, (s64)n * FRAME_NS);
	frame_n = (frame_n + n) & 0x7ff;
	if (pos > 50000 && pos < 950000 && (musb_readw(musb->mregs, MUSB_FRAME) & 0x7ff) != frame_n)
		frame_ok = false;
	return frame_ok ? pos : -1;
}

/* (with musb->lock) when the turn that begins now ends */
static ktime_t end_of(int ms)
{
	int pos = in_frame();

	return pos < 0 ? ktime_add_ms(ktime_get(), ms + 1) : ktime_add_ns(frame_at, (s64)ms * FRAME_NS + END_NS);
}

#define RX_NEWS (MUSB_RXCSR_RXPKTRDY | MUSB_RXCSR_H_RXSTALL | MUSB_RXCSR_H_ERROR)

/* (with musb->lock) takes the request back; false: a packet is there, and its
 * interrupt comes as soon as the lock is given back */
static bool pool_stop(struct musb_hw_ep *h, struct musb_qh *qh, bool sure)
{
	void __iomem *regs = h->regs;
	int i, n = qh->dev->speed == USB_SPEED_HIGH ? 6 : sure ? 4 : 40;
	u16 csr;

	musb_ep_select(musb->mregs, h->epnum);
	csr = musb_readw(regs, MUSB_RXCSR);
	if (csr & RX_NEWS)
		return false;
	musb_writew(regs, MUSB_RXCSR, (csr | MUSB_RXCSR_H_WZC_BITS) & ~MUSB_RXCSR_H_REQPKT);
	for (i = 0; i < n; i++) {             /* one that is under way */
		udelay(5);
		csr = musb_readw(regs, MUSB_RXCSR);
		if (csr & RX_NEWS)
			return false;
	}
	usb_settoggle(qh->dev, qh->epnum, 0, csr & MUSB_RXCSR_H_DATATOGGLE ? 1 : 0);
	return true;
}

static enum hrtimer_restart pool_turn(struct hrtimer *t)
{
	enum hrtimer_restart again = HRTIMER_NORESTART;
	static int waited;
	unsigned long flags;
	struct musb_qh *qh;
	int pos, ms = 0;
	u8 idx;

	spin_lock_irqsave(&musb->lock, flags);
	if (!pool_ep || list_empty(&pool))
		goto out;
	qh = pool_ep->in_qh;
	pos = in_frame();
	if (qh && pos >= 0 && (pos < EARLY_NS || pos > LATE_NS) && !list_is_singular(&pool) && waited < 4) {
		waited++;
		skewed++;
		hrtimer_set_expires(t, ktime_add_ns(frame_at, (pos < EARLY_NS ? 0 : FRAME_NS) + END_NS));
		again = HRTIMER_RESTART;
		goto out;
	}
	idx = musb_readb(musb->mregs, MUSB_INDEX);
	if (!qh) {
		start_urb(musb, 1, first_qh(&pool));
	} else if (!list_is_singular(&pool)) {
		if (qh->is_ready && pool_stop(pool_ep, qh, pos >= EARLY_NS && pos <= LATE_NS)) {
			list_move_tail(&qh->ring, &pool);
			pool_ep->rx_reinit = 1;
			start_urb(musb, 1, first_qh(&pool));
			passed++;
		} else {
			late++;
			ms = 1;               /* a mouse that never rests must not keep the others waiting */
		}
	}
	waited = 0;
	musb_writeb(musb->mregs, MUSB_INDEX, idx);
	if (!list_is_singular(&pool)) {
		hrtimer_set_expires(t, end_of(ms ? ms : turn_of(pool_ep->in_qh)));
		again = HRTIMER_RESTART;
	}
out:
	spin_unlock_irqrestore(&musb->lock, flags);
	return again;
}

/* (with musb->lock) */
static void pool_go(void)
{
	if (!list_empty(&pool) && !list_is_singular(&pool) && !hrtimer_active(&pool_timer))
		hrtimer_start(&pool_timer, end_of(turn_of(pool_ep->in_qh)), HRTIMER_MODE_ABS);
}

/* in place of musb_urb_enqueue(), which does the rest: it wants an endpoint
 * for each new qh */
static int pool_enqueue(struct usb_hcd *hcd, struct urb *urb, gfp_t mem_flags)
{
	struct usb_host_endpoint *hep = urb->ep;
	struct usb_device *d = urb->dev, *parent = d->parent;
	struct musb_qh *qh;
	unsigned long flags;
	u8 idx;
	int ret;

	if (!usb_endpoint_is_int_in(&hep->desc) || usb_endpoint_maxp(&hep->desc) > LAYOUT[POOL_EP].rx ||
	    usb_endpoint_maxp_mult(&hep->desc) > 1 || hep->hcpriv || !READ_ONCE(pool_ep))
		return old_driver->urb_enqueue(hcd, urb, mem_flags);
	if (!is_host_active(musb) || !musb->is_active)
		return -ENODEV;
	qh = kzalloc(sizeof(*qh), mem_flags);
	if (!qh)
		return -ENOMEM;
	qh->hep = hep;
	qh->dev = d;
	qh->is_ready = 1;
	qh->mux = 1;
	qh->hb_mult = 1;
	qh->maxpacket = usb_endpoint_maxp(&hep->desc);
	qh->type = USB_ENDPOINT_XFER_BULK;    /* for the driver: one of several on a list */
	qh->epnum = usb_endpoint_num(&hep->desc);
	qh->addr_reg = usb_pipedevice(urb->pipe);
	qh->type_reg = (USB_ENDPOINT_XFER_INT << 4) | qh->epnum |      /* for the hardware: what it is */
		(d->speed == USB_SPEED_LOW ? 0xc0 : d->speed == USB_SPEED_FULL ? 0x80 : 0x40);
	qh->intv_reg = interval_of(d, &hep->desc);
	if (musb->is_multipoint && parent != hcd->self.root_hub) {
		qh->h_addr_reg = parent->devnum;
		if (d->tt) {
			qh->h_port_reg = d->ttport;
			if (d->tt->hub)
				qh->h_addr_reg = d->tt->hub->devnum;
			if (d->tt->multi)
				qh->h_addr_reg |= 0x80;
		}
	}
	spin_lock_irqsave(&musb->lock, flags);
	ret = usb_hcd_link_urb_to_ep(hcd, urb);
	if (ret || hep->hcpriv || !pool_ep) {
		kfree(qh);
		if (!ret && hep->hcpriv) {
			urb->hcpriv = hep->hcpriv;
		} else if (!ret) {            /* just being unloaded */
			usb_hcd_unlink_urb_from_ep(hcd, urb);
			ret = -EAGAIN;
		}
		goto out;
	}
	qh->hw_ep = pool_ep;
	hep->hcpriv = qh;
	urb->hcpriv = qh;
	list_add_tail(&qh->ring, &pool);
	if (!pool_ep->in_qh) {
		idx = musb_readb(musb->mregs, MUSB_INDEX);
		pool_ep->rx_reinit = 1;
		start_urb(musb, 1, first_qh(&pool));
		musb_writeb(musb->mregs, MUSB_INDEX, idx);
	}
	pool_go();
out:
	spin_unlock_irqrestore(&musb->lock, flags);
	return ret;
}

/* An interrupt endpoint that has one of the controller's for itself goes into
 * the pool; its driver does not notice. false: not now */
static bool pool_take(struct musb_hw_ep *h)
{
	struct musb_qh *qh = h->in_qh;

	if (!qh)
		return true;
	if (qh->type != USB_ENDPOINT_XFER_INT || !qh->is_ready || qh->maxpacket > LAYOUT[POOL_EP].rx || !pool_stop(h, qh, false))
		return false;
	h->in_qh = NULL;
	h->rx_reinit = 1;
	qh->type = USB_ENDPOINT_XFER_BULK;
	qh->mux = 1;
	qh->intv_reg = interval_of(qh->dev, &qh->hep->desc);
	qh->hw_ep = &musb->endpoints[POOL_EP];
	list_add_tail(&qh->ring, &pool);
	return true;
}

/* as soon as no data goes over the endpoint */
static void pool_open(void)
{
	struct musb_hw_ep *h = &musb->endpoints[POOL_EP];
	unsigned long flags;
	u8 idx;

	if (!start_urb)
		start_urb = (void *)kallsyms_lookup_name("musb_start_urb");
	if (!start_urb) {
		turns = false;
		return;
	}
	spin_lock_irqsave(&musb->lock, flags);
	idx = musb_readb(musb->mregs, MUSB_INDEX);
	if (h != musb->bulk_ep && !h->is_shared_fifo && pool_take(h)) {
		pool_size = h->max_packet_sz_rx;
		h->max_packet_sz_rx = 0;      /* the kernel gives it to nobody */
		pool_ep = h;
		old_driver = musb->hcd->driver;
		new_driver = *old_driver;
		new_driver.urb_enqueue = pool_enqueue;
		musb->hcd->driver = &new_driver;
		if (!list_empty(&pool))
			start_urb(musb, 1, first_qh(&pool));
	}
	musb_writeb(musb->mregs, MUSB_INDEX, idx);
	spin_unlock_irqrestore(&musb->lock, flags);
	if (pool_ep)
		pr_info("dsomod_usbhub: interrupt endpoints take turns on endpoint %d\n", POOL_EP);
}

/* every poll_ms */
static void pool_look(void)
{
	unsigned long flags;
	struct musb_qh *qh;
	unsigned int n = 0;
	u8 idx;
	int i;

	spin_lock_irqsave(&musb->lock, flags);
	idx = musb_readb(musb->mregs, MUSB_INDEX);
	for (i = 2; i < musb->nr_endpoints; i++)  /* one from before, maybe on an endpoint that does not exist */
		if (i != POOL_EP && musb->endpoints[i].in_qh && musb->endpoints[i].in_qh->type == USB_ENDPOINT_XFER_INT)
			pool_take(&musb->endpoints[i]);
	if (!pool_ep->in_qh && !list_empty(&pool)) {
		pool_ep->rx_reinit = 1;
		start_urb(musb, 1, first_qh(&pool));
	}
	musb_writeb(musb->mregs, MUSB_INDEX, idx);
	pool_go();
	list_for_each_entry(qh, &pool, ring)
		n++;
	spin_unlock_irqrestore(&musb->lock, flags);
	sharing = n;
	if (n > 1 && !frame_ok)
		find_frame();
}

/* Their drivers hear of an error of the line, and ask again: the kernel's way,
 * an endpoint for each as long as there are any */
static void pool_close(void)
{
	unsigned long flags;
	struct musb_qh *qh;
	struct urb *urb;
	int i;

	if (!pool_ep)
		return;
	spin_lock_irqsave(&musb->lock, flags);
	musb->hcd->driver = old_driver;
	for (i = 0; i < 10 && pool_ep->in_qh && !pool_stop(pool_ep, pool_ep->in_qh, false); i++) {
		spin_unlock_irqrestore(&musb->lock, flags);
		msleep(20);
		spin_lock_irqsave(&musb->lock, flags);
	}
	pool_ep->in_qh = NULL;
	pool_ep->rx_reinit = 1;
	pool_ep->max_packet_sz_rx = pool_size;
	pool_ep = NULL;
	while (!list_empty(&pool)) {
		struct usb_host_endpoint *hep;

		qh = first_qh(&pool);
		hep = qh->hep;
		list_del(&qh->ring);
		hep->hcpriv = NULL;
		kfree(qh);
		while (!hep->hcpriv && !list_empty(&hep->urb_list)) {
			urb = list_first_entry(&hep->urb_list, struct urb, urb_list);
			usb_hcd_unlink_urb_from_ep(musb->hcd, urb);
			spin_unlock(&musb->lock);
			usb_hcd_giveback_urb(musb->hcd, urb, -EPROTO);
			spin_lock(&musb->lock);
		}
	}
	spin_unlock_irqrestore(&musb->lock, flags);
	hrtimer_cancel(&pool_timer);
	msleep(20);                           /* one may still be in pool_enqueue() */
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
	endpoints();                          /* (one may have been in use when this was loaded) */
	usb_for_each_dev(&l, collect);
	hubs = l.n;
	for (i = 0; i < l.n; i++) {
		look(l.d[i]);
		usb_put_dev(l.d[i]);
	}
	if (share && !shared)
		shared = lay_out(true);
	if (turns && shared && !pool_ep)
		pool_open();
	if (pool_ep)
		pool_look();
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
	hrtimer_init(&pool_timer, CLOCK_MONOTONIC, HRTIMER_MODE_ABS);
	pool_timer.function = pool_turn;
	INIT_DELAYED_WORK(&work, turn);
	send_right(true);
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
	pool_close();
	if (shared && !lay_out(false))
		pr_info("dsomod_usbhub: the buffers stay within 2 KB: they are in use\n");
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
	send_right(false);
	kfree(answer);
	put_device(dev);
}

module_init(usbhub_init);
module_exit(usbhub_exit);
MODULE_LICENSE("GPL v2");
MODULE_DESCRIPTION("USB hubs without a receive endpoint of their own, for the scope's MUSB controller");
