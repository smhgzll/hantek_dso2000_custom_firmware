#!/usr/bin/env python3
"""Check a capture of the emulator's virtual FX2 analyzer (usb-fx2la,
suniv/qemu/hw/usb/dev-fx2la.c) against its test pattern.

  fx2la_check.py FILE [--rate HZ] [--first N]

FILE is a dsomod la capture: .sr (sigrok session: the zip, its metadata and
the samples are checked; the rate comes from the metadata) or raw (.bin,
needs --rate). Without a trigger, sample 0 of the file is pattern sample 0
(the start command); --first sets another start. With a trigger, the start
is found by search.

The pattern (as the model makes it, from the time since the start):
  D0 10 kHz, D1 1 kHz, D2 UART 115200 "dsomod fx2la\\r\\n", D3/D4 I2C
  SCL/SDA (100 kHz, 1 ms), D5..D7 SPI SCLK/MOSI/CS# (1 MHz, 500 us).
Exit status 0 when every sample matches.
"""
import configparser
import io
import sys
import zipfile

MSG = b'dsomod fx2la\r\n'


def uart_bit(t):
    pos = (t * 115200 // 10**9) % 200
    if pos >= len(MSG) * 10:
        return 1
    c, b = MSG[pos // 10], pos % 10
    return 0 if b == 0 else 1 if b == 9 else (c >> (b - 1)) & 1


def i2c(t):
    q = (t // 2500) % 400
    if q < 2:
        return 1, 1
    if q < 4:
        return 1, 0
    k, p = (q - 4) // 4, (q - 4) % 4
    if k < 27:
        byte, bit = k // 9, k % 9
        sda = 0 if bit == 8 else ([0xa0, 0x00, 0xa5][byte] >> (7 - bit)) & 1
        return int(p >= 2), sda
    if q < 114:
        return 0, 0
    if q < 116:
        return 1, 0
    return 1, 1


def spi(t):
    h = (t // 500) % 1000
    if h < 2 or h >= 38:
        return 0, 0, 1
    if 4 <= h < 36:
        k = (h - 4) // 2
        return (h - 4) % 2, ([0x9f, 0x5a][k // 8] >> (7 - k % 8)) & 1, 0
    return 0, 0, 0


def sample(n, rate):
    t = n * 10**9 // rate
    scl, sda = i2c(t)
    sck, mosi, cs = spi(t)
    return ((t // 50000) & 1) | (((t // 500000) & 1) << 1) | (uart_bit(t) << 2) | \
        (scl << 3) | (sda << 4) | (sck << 5) | (mosi << 6) | (cs << 7)


def parse_rate(s):
    v, _, unit = s.strip().partition(' ')
    return int(float(v) * {'Hz': 1, 'kHz': 10**3, 'MHz': 10**6, 'GHz': 10**9}[unit or 'Hz'])


def load_sr(path):
    with zipfile.ZipFile(path) as z:
        bad = z.testzip()
        if bad:
            sys.exit('%s: CRC error in %s' % (path, bad))
        names = z.namelist()
        if z.read('version') != b'2':
            sys.exit('version is not 2')
        meta = configparser.ConfigParser()
        meta.read_string(z.read('metadata').decode())
        dev = meta['device 1']
        if dev.get('capturefile') != 'logic-1' or dev.getint('total probes') != 8 or \
                dev.getint('unitsize') != 1:
            sys.exit('unexpected metadata: %s' % dict(dev))
        probes = [dev.get('probe%d' % i) for i in range(1, 9)]
        if probes != ['D%d' % i for i in range(8)]:
            sys.exit('unexpected probe names %s' % probes)
        print('%s: entries %s, samplerate %s' % (path, names, dev['samplerate']))
        return z.read('logic-1-1'), parse_rate(dev['samplerate'])


def main(a):
    if not a:
        sys.exit(__doc__)
    path, rate, first = a[0], None, None
    for i, x in enumerate(a):
        if x == '--rate':
            rate = int(float(a[i + 1]))
        if x == '--first':
            first = int(a[i + 1])
    if path.endswith('.sr'):
        data, rate = load_sr(path)
    else:
        data = open(path, 'rb').read()
        if not rate:
            sys.exit('raw file: give --rate')
    if first is None:
        first = 0
        if data[:64] != bytes(sample(first + i, rate) for i in range(min(64, len(data)))):
            # triggered capture: find where the file starts in the pattern.
            # 64 samples are 2.7 us at 24 MHz, often a stretch where nothing
            # changes, so a position must also match a longer stretch
            want = data[:64]
            longer = min(len(data), 1 << 16)
            for n in range(0, rate):
                if all(sample(n + i, rate) == want[i] for i in range(len(want))) and \
                        all(sample(n + i, rate) == data[i] for i in range(len(want), longer)):
                    first = n
                    break
            else:
                sys.exit('the start is not in the first second of the pattern')
    bad = [i for i in range(len(data)) if data[i] != sample(first + i, rate)]
    print('%d samples at %d Hz from pattern sample %d: %d differ%s' % (
        len(data), rate, first, len(bad), ', first at %d' % bad[0] if bad else ''))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
