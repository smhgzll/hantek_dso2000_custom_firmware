// SPDX-License-Identifier: GPL-2.0
/*
 * dsomod_ring - many short reads of the FPGA's memory in a row, without the
 * processor in between (docs/SDR.md, "Short holes")
 *
 * The receiver wants runs of about a thousand samples, ten thousand and more
 * of them a second, with parts left out between them. One read costs the wire
 * 2 us more than its bytes, but a program that starts each one by itself would
 * have to be there every 50 to 100 us. Here a list of reads is handed over at
 * once: one DMA transfer takes the bytes of all of them, and the interrupt at
 * the end of a read starts the next one with a few writes to registers.
 *
 * Who uses it has phoenix's lock on the port (nograb.so, pbulk.c), and the
 * port's clock is kept on through sysfs, as for pbulk.c's own reads. While no
 * list runs, the interrupt is the kernel's driver's (spi-sun6i.c) as before.
 * Nothing is written to the FPGA but addresses to read from.
 *
 * /dev/dsomod-ring: mmap() the buffers (two halves), ioctl RING_START with a
 * list, RING_WAIT for its end.
 */
#include <linux/dma-mapping.h>
#include <linux/fs.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/irq.h>
#include <linux/irqdesc.h>
#include <linux/ktime.h>
#include <linux/miscdevice.h>
#include <linux/mm.h>
#include <linux/module.h>
#include <linux/of_platform.h>
#include <linux/platform_device.h>
#include <linux/uaccess.h>
#include <linux/wait.h>
#include "dsomod_ring.h"

#define SPI1	0x01c06000
#define DMAC	0x01c02000
#define CCU	0x01c20000
#define PE_DAT	0x8a0
#define CS	BIT(7)
enum { GCR = 0x04, TCR = 0x08, IER = 0x10, ISR = 0x14, FCR = 0x18, FSR = 0x1c, CCR = 0x24, MBC = 0x30, MTC = 0x34, BCC = 0x38, TXD = 0x200, RXD = 0x300 };
#define TCR_XCH	BIT(31)
#define TCR_SDC	BIT(11)
#define TCR_DHB	BIT(8)
#define TCR_SS	(3u << 4 | BIT(7))
#define FCR_RST	(BIT(31) | BIT(15))
#define INT_TC	BIT(12)

static void __iomem *spi, *dma, *ccu;
static struct platform_device *pdev;
static int irq = -1;
static struct { void *v[2]; dma_addr_t at[2]; unsigned int size; } buf;
static DECLARE_WAIT_QUEUE_HEAD(done_wq);
static DEFINE_MUTEX(lock);

static struct {
	volatile int on;			/* a list runs */
	int err;
	unsigned int n, next, bytes;		/* reads, the next one, bytes of each on the wire */
	u32 tcr, was, ier, ccr, fcr, pe;
	u32 cmd[RING_MAX];
	ktime_t t0, t1;
	u32 late;				/* the longest time between two reads (us) */
} run;

static inline void kick(u32 cmd)
{
	writel_relaxed(run.pe | CS, ccu + PE_DAT);
	writel_relaxed(run.bytes, spi + MBC);			/* (it counts them down to 0) */
	writel_relaxed(4, spi + MTC);
	writel_relaxed(4, spi + BCC);
	writel_relaxed(cmd, spi + TXD);
	writel_relaxed(run.pe & ~CS, ccu + PE_DAT);
	writel_relaxed(run.tcr | TCR_XCH, spi + TCR);
}

static void close_port(void)
{
	writel_relaxed(0, spi + IER);
	writel_relaxed(0, dma + 0x100);
	writel_relaxed(run.pe | CS, ccu + PE_DAT);
	writel_relaxed(run.fcr | FCR_RST, spi + FCR);
	writel_relaxed(~0u, spi + ISR);
	writel_relaxed(run.ccr, spi + CCR);
	writel_relaxed(run.was, spi + TCR);
	writel_relaxed(run.ier, spi + IER);
}

/* instead of the port's own interrupt while a list runs */
static void ring_flow(struct irq_desc *desc)
{
	int i;
	if (!run.on) { handle_fasteoi_irq(desc); return; }
	writel_relaxed(INT_TC, spi + ISR);
	for (i = 0; (readl_relaxed(spi + TCR) & TCR_XCH) && i < 100; i++) ;
	if (run.next < run.n) { kick(run.cmd[run.next++]); return; }
	for (i = 0; (readl_relaxed(dma + 0x100) >> 31) && i < 2000; i++) ;	/* the last few bytes: under a microsecond */
	run.err = i == 2000 ? -EIO : 0;
	close_port();
	run.t1 = ktime_get();
	run.on = 0;
	wake_up(&done_wq);
}

static long start(unsigned long arg)
{
	static struct ring_list l;			/* (under the lock) */
	unsigned int i, total;
	if (copy_from_user(&l, (void __user *)arg, offsetof(struct ring_list, at))) return -EFAULT;
	if (run.on) return -EBUSY;
	if (!l.n || l.n > RING_MAX || copy_from_user(l.at, (void __user *)(arg + offsetof(struct ring_list, at)), l.n * sizeof(l.at[0])) || l.half > 1 || l.bytes < 32 || l.bytes % 16) return -EINVAL;
	total = l.n * l.bytes;
	if (total > buf.size || total >= 0x20000) return -EINVAL;
	run.pe = readl_relaxed(ccu + PE_DAT);
	run.was = readl_relaxed(spi + TCR) & ~TCR_XCH;
	if (!(run.pe & CS) || (readl_relaxed(spi + TCR) & TCR_XCH) || (readl_relaxed(dma + 0x100) >> 31)) return -EBUSY;	/* somebody is at the port */
	if ((readl_relaxed(spi + GCR) & 3) != 3) return -ENODEV;	/* no clock */
	for (i = 0; i < l.n; i++) {
		u32 a = l.at[i];
		if (a >= RING_BYTES) return -EINVAL;
		run.cmd[i] = 0xa1 | (a >> 16 & 255) << 8 | (a >> 8 & 255) << 16 | (a & 255) << 24;
	}
	run.ier = readl_relaxed(spi + IER);
	run.ccr = readl_relaxed(spi + CCR);
	run.fcr = readl_relaxed(spi + FCR) & ~FCR_RST;
	run.tcr = (run.was & ~(TCR_SS | TCR_DHB)) | TCR_SDC;
	run.n = l.n; run.next = 1; run.err = -ETIMEDOUT; run.bytes = l.bytes;
	writel_relaxed(0, spi + IER);
	writel_relaxed(~0u, spi + ISR);
	writel_relaxed((run.fcr & ~0x1ffu) | BIT(8) | 16 | FCR_RST, spi + FCR);
	writel_relaxed(run.ccr & ~0xffu, spi + CCR);		/* 100 MHz: the divider 0 */
	writel_relaxed(run.tcr, spi + TCR);
	writel_relaxed(3, dma + 4);
	writel_relaxed(SPI1 + RXD, dma + 0x104);
	writel_relaxed(buf.at[l.half], dma + 0x108);
	writel_relaxed(total, dma + 0x10c);
	writel_relaxed(BIT(31) | 5u | BIT(5) | BIT(7) | 2u << 8 | 0x11u << 16 | BIT(23) | 2u << 24, dma + 0x100);
	run.t0 = ktime_get();
	run.on = 1;
	writel_relaxed(INT_TC, spi + IER);
	kick(run.cmd[0]);
	return 0;
}

static long finish(void)
{
	long r;
	if (!run.n) return -EINVAL;
	r = wait_event_timeout(done_wq, !run.on, msecs_to_jiffies(60));
	if (!r && run.on) {
		unsigned long f;
		local_irq_save(f);
		pr_info("dsomod_ring: stuck at read %u of %u: ISR %08x TCR %08x MBC %x DMA %08x\n", run.next, run.n,
			readl(spi + ISR), readl(spi + TCR), readl(spi + MBC), readl(dma + 0x100));
		run.on = 0;
		{	/* a transfer that never ends blocks the port for everybody: it starts afresh */
			int i; u32 g = readl(spi + GCR);
			writel(g | BIT(31), spi + GCR);
			for (i = 0; (readl(spi + GCR) & BIT(31)) && i < 10000; i++) ;
			writel(g, spi + GCR);
		}
		close_port();
		local_irq_restore(f);
		run.n = 0;
		return -ETIMEDOUT;
	}
	return run.err ? run.err : (long)ktime_us_delta(run.t1, run.t0);
}

static long ring_ioctl(struct file *f, unsigned int cmd, unsigned long arg)
{
	long r;
	if (cmd == RING_INFO) {
		struct ring_info i = { .version = RING_VERSION, .size = buf.size, .phys = { buf.at[0], buf.at[1] } };
		return copy_to_user((void __user *)arg, &i, sizeof(i)) ? -EFAULT : 0;
	}
	mutex_lock(&lock);
	r = cmd == RING_START ? start(arg) : cmd == RING_WAIT ? finish() : -ENOTTY;
	mutex_unlock(&lock);
	return r;
}

static int ring_mmap(struct file *f, struct vm_area_struct *v)
{
	unsigned long len = v->vm_end - v->vm_start;
	int k;
	if (v->vm_pgoff || len > 2 * buf.size) return -EINVAL;
	v->vm_page_prot = pgprot_writecombine(v->vm_page_prot);
	for (k = 0; k < 2 && len; k++) {
		unsigned long m = min_t(unsigned long, len, buf.size);
		int r = remap_pfn_range(v, v->vm_start + k * buf.size, buf.at[k] >> PAGE_SHIFT, m, v->vm_page_prot);
		if (r) return r;
		len -= m;
	}
	return 0;
}

static int ring_release(struct inode *i, struct file *f)
{
	mutex_lock(&lock);
	if (run.on) finish();
	mutex_unlock(&lock);
	return 0;
}

static const struct file_operations fops = { .owner = THIS_MODULE, .unlocked_ioctl = ring_ioctl, .mmap = ring_mmap, .release = ring_release };
static struct miscdevice misc = { .minor = MISC_DYNAMIC_MINOR, .name = "dsomod-ring", .fops = &fops, .mode = 0600 };

static int is_spi1(struct device *d, void *u) { return !strcmp(dev_name(d), "1c06000.spi"); }

static void unmap_all(void)
{
	int k;
	for (k = 0; k < 2; k++) if (buf.v[k]) dma_free_coherent(&pdev->dev, buf.size, buf.v[k], buf.at[k]);
	if (spi) iounmap(spi);
	if (dma) iounmap(dma);
	if (ccu) iounmap(ccu);
	if (pdev) put_device(&pdev->dev);
}

static int __init ring_init(void)
{
	static const unsigned int S[] = { 65536, 49152, 32768, 24576, 16384 };
	struct device *d = bus_find_device(&platform_bus_type, NULL, NULL, is_spi1);
	unsigned int i;
	int r;
	if (!d) return -ENODEV;
	pdev = to_platform_device(d);
	irq = platform_get_irq(pdev, 0);
	spi = ioremap(SPI1, 0x400); dma = ioremap(DMAC, 0x200); ccu = ioremap(CCU, 0xc00);
	r = -ENOMEM;
	if (irq < 0 || !spi || !dma || !ccu) goto bad;
	for (i = 0; i < ARRAY_SIZE(S) && !buf.v[1]; i++) {
		buf.size = S[i];
		buf.v[0] = dma_alloc_coherent(&pdev->dev, S[i], &buf.at[0], GFP_KERNEL | __GFP_NOWARN);
		if (buf.v[0]) buf.v[1] = dma_alloc_coherent(&pdev->dev, S[i], &buf.at[1], GFP_KERNEL | __GFP_NOWARN);
		if (buf.v[0] && !buf.v[1]) { dma_free_coherent(&pdev->dev, S[i], buf.v[0], buf.at[0]); buf.v[0] = NULL; }
	}
	if (!buf.v[1]) goto bad;
	r = misc_register(&misc);
	if (r) goto bad;
	writel(readl(ccu + 0x2c0) | BIT(6), ccu + 0x2c0);	/* the DMA out of reset, its clock on */
	writel(readl(ccu + 0x060) | BIT(6), ccu + 0x060);
	irq_set_handler(irq, ring_flow);
	pr_info("dsomod_ring: two buffers of %u bytes, irq %d\n", buf.size, irq);
	return 0;
bad:
	unmap_all();
	return r;
}

static void __exit ring_exit(void)
{
	misc_deregister(&misc);
	irq_set_handler(irq, handle_fasteoi_irq);
	unmap_all();
}
module_init(ring_init);
module_exit(ring_exit);
MODULE_LICENSE("GPL v2");
MODULE_DESCRIPTION("dsomod: lists of short reads of the FPGA's memory");
