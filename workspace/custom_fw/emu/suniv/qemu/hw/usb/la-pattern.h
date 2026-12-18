/*
 * The virtual logic analyzers' test pattern (dev-fx2la.c, dev-kingstla.c):
 * the lines' levels at time t_ns after the start. dev-fx2la.c describes
 * them, suniv/tools/fx2la_check.py checks a capture against them.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#ifndef HW_USB_LA_PATTERN_H
#define HW_USB_LA_PATTERN_H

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

/* all eight lines */
static uint8_t la_pattern(uint64_t t_ns)
{
    int scl, sda, sck, mosi, cs;
    i2c_lines(t_ns, &scl, &sda);
    spi_lines(t_ns, &sck, &mosi, &cs);
    return ((t_ns / 50000) & 1) | (((t_ns / 500000) & 1) << 1) | (uart_bit(t_ns) << 2) |
           (scl << 3) | (sda << 4) | (sck << 5) | (mosi << 6) | (cs << 7);
}

#endif
