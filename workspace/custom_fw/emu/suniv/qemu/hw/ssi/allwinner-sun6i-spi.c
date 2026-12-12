/*
 * Allwinner sun6i-style SPI controller (A31, H3, suniv F1C100s)
 *
 * Modelled after the register description in the H3/F1C100s manuals and
 * the way Linux spi-sun6i.c drives it:
 *   - the driver loads the TX FIFO, sets MBC (burst length), MTC (bytes
 *     coming from the TX FIFO) and BCC, then sets TCR.XCH;
 *   - the first MTC bytes come from the TX FIFO, the rest are dummy bytes;
 *   - with TCR.DHB set, bytes clocked in while transmitting are discarded;
 *   - completion raises ISR.TC, FIFO levels raise RX_RDY / TX_ERQ.
 * A burst is shifted instantly by default; it only stalls while the TX FIFO
 * is empty (more data to send) or the RX FIFO is full (guest must drain it).
 * With the property timed=on each byte takes its 8 clocks of the rate the
 * guest set in CCR (from mod-clock-hz), for benchmarks.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "qemu/osdep.h"
#include "hw/core/irq.h"
#include "hw/core/qdev-properties.h"
#include "hw/ssi/allwinner-sun6i-spi.h"
#include "migration/vmstate.h"
#include "qemu/timer.h"
#include "qemu/log.h"
#include "qemu/module.h"
#include "qapi/error.h"

#define REG_GCR     0x04    /* global control */
#define REG_TCR     0x08    /* transfer control */
#define REG_IER     0x10    /* interrupt enable */
#define REG_ISR     0x14    /* interrupt status, write 1 to clear */
#define REG_FCR     0x18    /* FIFO control */
#define REG_FSR     0x1c    /* FIFO status */
#define REG_WCR     0x20
#define REG_CCR     0x24
#define REG_MBC     0x30
#define REG_MTC     0x34
#define REG_BCC     0x38
#define REG_TXD     0x200
#define REG_RXD     0x300

#define GCR_EN          BIT(0)
#define GCR_MASTER      BIT(1)
#define GCR_TP          BIT(7)
#define GCR_SRST        BIT(31)

#define TCR_SPOL        BIT(2)
#define TCR_SS_SEL_SHIFT 4
#define TCR_SS_SEL_MASK (3 << TCR_SS_SEL_SHIFT)
#define TCR_SS_OWNER    BIT(6)  /* 1: CS driven by SS_LEVEL (manual) */
#define TCR_SS_LEVEL    BIT(7)
#define TCR_DHB         BIT(8)
#define TCR_XCH         BIT(31)

#define INT_RX_RDY      BIT(0)
#define INT_RX_EMP      BIT(1)
#define INT_RX_FULL     BIT(2)
#define INT_TX_ERQ      BIT(4)
#define INT_TX_EMP      BIT(5)
#define INT_TX_FULL     BIT(6)
#define INT_RX_OVF      BIT(8)
#define INT_TX_OVF      BIT(10)
#define INT_TC          BIT(12)
#define INT_LEVEL_BITS  (INT_RX_RDY | INT_RX_EMP | INT_RX_FULL | \
                         INT_TX_ERQ | INT_TX_EMP | INT_TX_FULL)

#define FCR_RX_TRIG_MASK 0xff
#define FCR_RF_RST      BIT(15)
#define FCR_TX_TRIG_SHIFT 16
#define FCR_TX_TRIG_MASK (0xff << FCR_TX_TRIG_SHIFT)
#define FCR_TF_RST      BIT(31)

#define CCR_DRS         BIT(12) /* 1: mod clock / (2 * (CDR2 + 1)) */
#define CCR_CDR1_SHIFT  8       /* else mod clock / 2^CDR1 */

#define CNT_MASK        0xffffff

#define REG(s, off)     ((s)->regs[(off) / 4])

static void sun6i_spi_update_cs(AwSun6iSpiState *s)
{
    uint32_t tcr = REG(s, REG_TCR);
    unsigned sel = (tcr & TCR_SS_SEL_MASK) >> TCR_SS_SEL_SHIFT;
    /* SPOL set means chip select is active low (the usual case) */
    uint8_t active = (tcr & TCR_SPOL) ? 0 : 1;

    for (unsigned i = 0; i < AW_SUN6I_SPI_CS_NR; i++) {
        uint8_t level = !active;

        if (i == sel) {
            if (tcr & TCR_SS_OWNER) {
                level = !!(tcr & TCR_SS_LEVEL);
            } else if (s->busy) {
                level = active;
            }
        }
        if (level != s->cs_level[i]) {
            s->cs_level[i] = level;
            qemu_set_irq(s->cs_lines[i], level);
        }
    }
}

static void sun6i_spi_update_irq(AwSun6iSpiState *s)
{
    uint32_t fcr = REG(s, REG_FCR);
    uint32_t rx_trig = MAX(fcr & FCR_RX_TRIG_MASK, 1);
    uint32_t tx_trig = (fcr & FCR_TX_TRIG_MASK) >> FCR_TX_TRIG_SHIFT;
    uint32_t rx = fifo8_num_used(&s->rx_fifo);
    uint32_t tx = fifo8_num_used(&s->tx_fifo);
    uint32_t level = 0;

    if (rx >= rx_trig) {
        level |= INT_RX_RDY;
    }
    if (rx == 0) {
        level |= INT_RX_EMP;
    }
    if (fifo8_is_full(&s->rx_fifo)) {
        level |= INT_RX_FULL;
    }
    if (tx <= tx_trig) {
        level |= INT_TX_ERQ;
    }
    if (tx == 0) {
        level |= INT_TX_EMP;
    }
    if (fifo8_is_full(&s->tx_fifo)) {
        level |= INT_TX_FULL;
    }
    REG(s, REG_ISR) |= level;
    qemu_set_irq(s->irq, !!(REG(s, REG_ISR) & REG(s, REG_IER)));
}

static int64_t sun6i_spi_byte_ns(AwSun6iSpiState *s)
{
    uint32_t ccr = REG(s, REG_CCR);
    uint32_t div = ccr & CCR_DRS ? 2 * ((ccr & 0xff) + 1) :
                                   1u << ((ccr >> CCR_CDR1_SHIFT) & 0xf);

    return MAX(8 * (int64_t)div * NANOSECONDS_PER_SECOND / s->mod_clock_hz, 1);
}

/* timed=on: wake up when a FIFO reaches its trigger level or the burst ends */
static void sun6i_spi_plan(AwSun6iSpiState *s)
{
    uint32_t fcr = REG(s, REG_FCR);
    uint32_t rx_trig = MAX(fcr & FCR_RX_TRIG_MASK, 1);
    uint32_t tx_trig = (fcr & FCR_TX_TRIG_MASK) >> FCR_TX_TRIG_SHIFT;
    uint32_t rx = fifo8_num_used(&s->rx_fifo);
    uint32_t tx = fifo8_num_used(&s->tx_fifo);
    uint32_t n = s->total - s->done;

    if (rx < rx_trig) {
        n = MIN(n, rx_trig - rx);
    } else {
        n = MIN(n, MAX(s->fifo_size - rx, 1));
    }
    if (s->done < s->tx_len && tx > 0) {
        n = MIN(n, tx > tx_trig ? tx - tx_trig : tx);
    }
    timer_mod(s->timer, s->next_ns + (int64_t)(MAX(n, 1) - 1) *
                        sun6i_spi_byte_ns(s));
}

/* Shift as much of the current burst as the FIFOs (and the time) allow. */
static void sun6i_spi_pump(AwSun6iSpiState *s)
{
    bool discard_tx_phase = REG(s, REG_TCR) & TCR_DHB;
    int64_t now = s->timed ? qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) : 0;
    int64_t byte_ns = s->timed ? sun6i_spi_byte_ns(s) : 0;

    while (s->busy) {
        bool tx_phase, keep_rx;
        uint8_t tx, rx;

        if (s->done >= s->total) {
            s->busy = false;
            REG(s, REG_TCR) &= ~TCR_XCH;
            REG(s, REG_ISR) |= INT_TC;
            sun6i_spi_update_cs(s);
            break;
        }
        tx_phase = s->done < s->tx_len;
        keep_rx = !(tx_phase && discard_tx_phase);
        if (tx_phase && fifo8_is_empty(&s->tx_fifo)) {
            s->stalled = true;
            break;          /* wait for the guest to refill */
        }
        if (keep_rx && fifo8_is_full(&s->rx_fifo)) {
            s->stalled = true;
            break;          /* wait for the guest to drain */
        }
        if (s->timed) {
            if (s->stalled) {
                s->next_ns = MAX(s->next_ns, now + byte_ns);
            }
            s->stalled = false;
            if (now < s->next_ns) {
                sun6i_spi_plan(s);
                break;      /* this byte is still being shifted */
            }
            s->next_ns += byte_ns;
        }
        tx = tx_phase ? fifo8_pop(&s->tx_fifo) : 0x00;
        rx = ssi_transfer(s->bus, tx);
        if (keep_rx) {
            fifo8_push(&s->rx_fifo, rx);
        }
        s->done++;
    }
    sun6i_spi_update_irq(s);
}

static void sun6i_spi_timer(void *opaque)
{
    sun6i_spi_pump(opaque);
}

static void sun6i_spi_start(AwSun6iSpiState *s)
{
    s->total = REG(s, REG_MBC) & CNT_MASK;
    s->tx_len = MIN(REG(s, REG_MTC) & CNT_MASK, s->total);
    s->done = 0;
    s->busy = true;
    s->stalled = false;
    if (s->timed) {
        s->next_ns = qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) +
                     sun6i_spi_byte_ns(s);
    }
    sun6i_spi_update_cs(s);
    sun6i_spi_pump(s);
}

static void sun6i_spi_soft_reset(AwSun6iSpiState *s)
{
    fifo8_reset(&s->rx_fifo);
    fifo8_reset(&s->tx_fifo);
    s->busy = false;
    REG(s, REG_TCR) &= ~TCR_XCH;
}

static uint64_t sun6i_spi_read(void *opaque, hwaddr offset, unsigned size)
{
    AwSun6iSpiState *s = opaque;
    uint64_t val = 0;

    if (offset >= REG_RXD && offset < REG_RXD + 4) {
        for (unsigned i = 0; i < size; i++) {
            uint8_t b = 0;
            if (fifo8_is_empty(&s->rx_fifo)) {
                REG(s, REG_ISR) |= BIT(9);      /* RX underrun */
            } else {
                b = fifo8_pop(&s->rx_fifo);
            }
            val |= (uint64_t)b << (8 * i);
        }
        sun6i_spi_pump(s);
        return val;
    }
    if (offset >= AW_SUN6I_SPI_REGS_NUM * 4) {
        qemu_log_mask(LOG_UNIMP, "%s: unimplemented offset 0x%" HWADDR_PRIx
                      "\n", __func__, offset);
        return 0;
    }

    switch (offset & ~3) {
    case REG_FSR:
        if (s->timed) {
            sun6i_spi_pump(s);
        }
        val = MIN(fifo8_num_used(&s->rx_fifo), 0xff) |
              (MIN(fifo8_num_used(&s->tx_fifo), 0xff) << 16);
        break;
    default:
        val = REG(s, offset & ~3);
        break;
    }
    return extract64(val, (offset & 3) * 8, size * 8);
}

static void sun6i_spi_write(void *opaque, hwaddr offset, uint64_t value,
                            unsigned size)
{
    AwSun6iSpiState *s = opaque;
    uint32_t old;

    if (offset >= REG_TXD && offset < REG_TXD + 4) {
        for (unsigned i = 0; i < size; i++) {
            if (fifo8_is_full(&s->tx_fifo)) {
                REG(s, REG_ISR) |= INT_TX_OVF;
            } else {
                fifo8_push(&s->tx_fifo, value >> (8 * i));
            }
        }
        sun6i_spi_pump(s);
        return;
    }
    if (offset >= AW_SUN6I_SPI_REGS_NUM * 4) {
        qemu_log_mask(LOG_UNIMP, "%s: unimplemented offset 0x%" HWADDR_PRIx
                      "\n", __func__, offset);
        return;
    }
    if (size != 4) {
        /* sub-word register writes: merge into the 32-bit register */
        uint32_t cur = REG(s, offset & ~3);
        value = deposit32(cur, (offset & 3) * 8, size * 8, value);
        offset &= ~3;
    }

    old = REG(s, offset);
    switch (offset) {
    case REG_GCR:
        if (value & GCR_SRST) {
            sun6i_spi_soft_reset(s);
            value &= ~GCR_SRST;
        }
        REG(s, offset) = value;
        break;
    case REG_TCR:
        REG(s, offset) = value & ~TCR_XCH;
        if (s->busy) {
            REG(s, offset) |= TCR_XCH;
        }
        sun6i_spi_update_cs(s);
        if ((value & TCR_XCH) && !(old & TCR_XCH) && !s->busy) {
            REG(s, offset) |= TCR_XCH;
            sun6i_spi_start(s);
            return;
        }
        break;
    case REG_ISR:
        REG(s, offset) &= ~(uint32_t)value;
        break;
    case REG_FCR:
        if (value & FCR_RF_RST) {
            fifo8_reset(&s->rx_fifo);
        }
        if (value & FCR_TF_RST) {
            fifo8_reset(&s->tx_fifo);
        }
        REG(s, offset) = value & ~(FCR_RF_RST | FCR_TF_RST);
        break;
    case REG_FSR:
        break;
    default:
        REG(s, offset) = value;
        break;
    }
    sun6i_spi_pump(s);
}

static const MemoryRegionOps sun6i_spi_ops = {
    .read = sun6i_spi_read,
    .write = sun6i_spi_write,
    .valid.min_access_size = 1,
    .valid.max_access_size = 4,
    .endianness = DEVICE_LITTLE_ENDIAN,
};

static void sun6i_spi_reset_hold(Object *obj, ResetType type)
{
    AwSun6iSpiState *s = AW_SUN6I_SPI(obj);

    memset(s->regs, 0, sizeof(s->regs));
    REG(s, REG_GCR) = 0x80;
    REG(s, REG_TCR) = 0x87;
    REG(s, REG_ISR) = INT_RX_EMP | INT_TX_ERQ | INT_TX_EMP;
    REG(s, REG_FCR) = 0x00400001;
    REG(s, REG_CCR) = 0x2;
    fifo8_reset(&s->rx_fifo);
    fifo8_reset(&s->tx_fifo);
    s->busy = false;
    s->total = s->tx_len = s->done = 0;
}

static void sun6i_spi_reset_exit(Object *obj, ResetType type)
{
    AwSun6iSpiState *s = AW_SUN6I_SPI(obj);

    for (unsigned i = 0; i < AW_SUN6I_SPI_CS_NR; i++) {
        s->cs_level[i] = 1;
        qemu_set_irq(s->cs_lines[i], 1);
    }
    sun6i_spi_update_irq(s);
}

static void sun6i_spi_realize(DeviceState *dev, Error **errp)
{
    AwSun6iSpiState *s = AW_SUN6I_SPI(dev);
    SysBusDevice *sbd = SYS_BUS_DEVICE(dev);

    if (s->fifo_size == 0 || s->fifo_size > 0x7f) {
        error_setg(errp, "fifo-size must be 1..127");
        return;
    }
    memory_region_init_io(&s->iomem, OBJECT(s), &sun6i_spi_ops, s,
                          TYPE_AW_SUN6I_SPI, AW_SUN6I_SPI_IOSIZE);
    sysbus_init_mmio(sbd, &s->iomem);
    sysbus_init_irq(sbd, &s->irq);
    for (unsigned i = 0; i < AW_SUN6I_SPI_CS_NR; i++) {
        sysbus_init_irq(sbd, &s->cs_lines[i]);
    }
    s->bus = ssi_create_bus(dev, "spi");
    fifo8_create(&s->rx_fifo, s->fifo_size);
    fifo8_create(&s->tx_fifo, s->fifo_size);
    s->timer = timer_new_ns(QEMU_CLOCK_VIRTUAL, sun6i_spi_timer, s);
    s->mod_clock_hz = MAX(s->mod_clock_hz, 1);
}

static const Property sun6i_spi_properties[] = {
    /* 64 on H3 and suniv ("allwinner,sun8i-h3-spi"), 128 on A31 */
    DEFINE_PROP_UINT32("fifo-size", AwSun6iSpiState, fifo_size, 64),
    DEFINE_PROP_BOOL("timed", AwSun6iSpiState, timed, false),
    /* suniv has no SPI module clock: the AHB gate, 200 MHz */
    DEFINE_PROP_UINT32("mod-clock-hz", AwSun6iSpiState, mod_clock_hz,
                       200000000),
};

static const VMStateDescription vmstate_sun6i_spi = {
    .name = TYPE_AW_SUN6I_SPI,
    .version_id = 1,
    .minimum_version_id = 1,
    .fields = (const VMStateField[]) {
        VMSTATE_UINT32_ARRAY(regs, AwSun6iSpiState, AW_SUN6I_SPI_REGS_NUM),
        VMSTATE_FIFO8(rx_fifo, AwSun6iSpiState),
        VMSTATE_FIFO8(tx_fifo, AwSun6iSpiState),
        VMSTATE_BOOL(busy, AwSun6iSpiState),
        VMSTATE_UINT32(total, AwSun6iSpiState),
        VMSTATE_UINT32(tx_len, AwSun6iSpiState),
        VMSTATE_UINT32(done, AwSun6iSpiState),
        VMSTATE_UINT8_ARRAY(cs_level, AwSun6iSpiState, AW_SUN6I_SPI_CS_NR),
        VMSTATE_END_OF_LIST()
    }
};

static void sun6i_spi_class_init(ObjectClass *klass, const void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);
    ResettableClass *rc = RESETTABLE_CLASS(klass);

    rc->phases.hold = sun6i_spi_reset_hold;
    rc->phases.exit = sun6i_spi_reset_exit;
    dc->realize = sun6i_spi_realize;
    dc->vmsd = &vmstate_sun6i_spi;
    dc->desc = "Allwinner sun6i SPI controller";
    device_class_set_props(dc, sun6i_spi_properties);
}

static const TypeInfo sun6i_spi_info = {
    .name = TYPE_AW_SUN6I_SPI,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(AwSun6iSpiState),
    .class_init = sun6i_spi_class_init,
};

static void sun6i_spi_register_types(void)
{
    type_register_static(&sun6i_spi_info);
}

type_init(sun6i_spi_register_types)
