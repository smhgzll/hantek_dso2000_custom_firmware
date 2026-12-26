/*
 * Allwinner suniv (F1C100s/F1C200s) USB OTG: Mentor MUSB core in the sunxi
 * register layout, host role, plus the USB PHY control block behind it.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#ifndef HW_USB_ALLWINNER_SUNIV_MUSB_H
#define HW_USB_ALLWINNER_SUNIV_MUSB_H

#include "hw/core/sysbus.h"
#include "hw/usb/usb.h"
#include "qom/object.h"

#define TYPE_AW_SUNIV_MUSB "allwinner-suniv-musb"
OBJECT_DECLARE_SIMPLE_TYPE(AwSunivMusbState, AW_SUNIV_MUSB)

#define AW_MUSB_IOSIZE      0x400
#define AW_MUSB_PHY_IOSIZE  0x400
#define AW_MUSB_NUM_EP      6           /* ep0 + 5 (Linux: SUNXI_MUSB_MAX_EP_NUM) */
#define AW_MUSB_FIFO_MAX    1024        /* bytes per direction and endpoint */

typedef enum {
    AW_MUSB_X_IDLE,
    AW_MUSB_X_START,        /* waiting for the bottom half */
    AW_MUSB_X_RETRY,        /* device NAKed, retry timer armed */
    AW_MUSB_X_ASYNC,        /* the device holds the packet */
} AwMusbXferState;

/* one USB transaction slot (hardware endpoint + direction) */
typedef struct AwSunivMusbXfer {
    AwSunivMusbState *s;
    USBPacket p;
    QEMUTimer *retry;
    AwMusbXferState state;
    uint8_t ep;             /* hardware endpoint */
    bool rx;                /* RX (IN) side of a non-control endpoint */
    int pid;                /* USB_TOKEN_* */
    uint8_t addr;           /* device address */
    uint8_t target;         /* device endpoint number */
    uint8_t proto;          /* USB_ENDPOINT_XFER_* */
    int64_t period;         /* interrupt/iso polling interval (ns), else 0 */
    int64_t next_ns;        /* earliest time of the next periodic transaction */
    int64_t nak_ns;         /* when the device first refused this packet, else 0 */
    bool halted;            /* TX: NAK timeout, until its bit is cleared */
    uint32_t len;
    uint8_t buf[AW_MUSB_FIFO_MAX];
} AwSunivMusbXfer;

typedef struct AwSunivMusbEp {
    uint16_t txmaxp, txcsr;         /* ep0: txcsr is CSR0 */
    uint16_t rxmaxp, rxcsr;
    uint8_t txtype, txinterval;     /* ep0: TYPE0, NAKLIMIT0 */
    uint8_t rxtype, rxinterval;
    uint8_t txfifosz, rxfifosz;
    uint16_t txfifoadd, rxfifoadd;
    uint8_t busctl[8];              /* TX/RX function + hub address/port */
    bool tx_toggle, rx_toggle;
    uint8_t txfifo[AW_MUSB_FIFO_MAX];
    uint32_t txfifo_len;
    uint8_t rxfifo[AW_MUSB_FIFO_MAX];
    uint32_t rxfifo_len, rxfifo_pos;
    AwSunivMusbXfer tx;             /* ep0: every control token */
    AwSunivMusbXfer rx;
} AwSunivMusbEp;

struct AwSunivMusbState {
    SysBusDevice parent_obj;

    MemoryRegion iomem;
    MemoryRegion phy_iomem;
    qemu_irq irq;
    QEMUBH *bh;
    QEMUTimer *connect_timer;
    USBBus bus;
    USBPort port;

    uint8_t power, devctl, index, vend0;
    uint16_t intrtx, intrrx, intrtxe, intrrxe;
    uint8_t intrusb, intrusbe;
    bool connected;                 /* CONNECT reported to the driver */
    uint8_t phy[0x10];              /* ISCR, PHYCTL, PHYBIST, PHYTUNE */
    uint64_t packet_id;
    uint32_t debug;
    uint32_t eps;                   /* endpoints besides 0, at most AW_MUSB_NUM_EP - 1 */
    uint32_t busyout;       /* property: after so many bulk OUT packets the device is busy */
    uint32_t busy_n;
    int64_t busy_until;

    AwSunivMusbEp ep[AW_MUSB_NUM_EP];
};

#endif
