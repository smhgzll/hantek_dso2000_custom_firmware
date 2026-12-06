#!/usr/bin/env python3
"""Write drivers/gpu/drm/logo.h: the boot logo Hantek's kernel copies into the
framebuffer when sun4i-drm starts (drm_fb_helper.c, "//zgt"); it stays on the
panel until phoenix draws.

The GPL tree's drm/logo.h is a blank 320x240 array while the fb is 800x480
RGB565 (768000 bytes), so the stock memcpy showed 614400 bytes of whatever
followed it as snow. Hantek's own kernel #156 carries the real logo; take it
from there (fixed offset, checked by md5). Without that image, fall back to
the GPL tree's 800x480 logo_hantek.h (an older version of the same logo).

  boot_logo.py <stock uImage> <fallback logo_hantek.h> <out logo.h>
"""
import hashlib, os, re, sys, zlib

SIZE = 800 * 480 * 2
STOCK_OFF = 0x6174cc          # in #156's decompressed Image
STOCK_MD5 = '12e606b6878af013e9f612e300aa4589'


def from_stock(path):
    try:
        u = open(path, 'rb').read()
    except OSError:
        return None
    z = u[64:]                                   # skip the uImage header
    i = z.find(b'\x1f\x8b\x08')
    if i < 0:
        return None
    try:
        k = zlib.decompressobj(31).decompress(z[i:], STOCK_OFF + SIZE)
    except zlib.error:
        return None
    logo = k[STOCK_OFF:STOCK_OFF + SIZE]
    return logo if hashlib.md5(logo).hexdigest() == STOCK_MD5 else None


def from_header(path):
    s = open(path).read().split('*/', 1)[1]      # first comment = header bytes
    b = bytes(int(x, 16) for x in re.findall(r'0[Xx]([0-9A-Fa-f]{2})', s))
    if len(b) < SIZE:
        sys.exit('%s: %d bytes, need %d' % (path, len(b), SIZE))
    return b[:SIZE]


def main(stock, fallback, out):
    logo, src = from_stock(stock), 'stock kernel #156'
    if logo is None:
        logo, src = from_header(fallback), os.path.basename(fallback)
        print('[kernel] boot logo: stock image not usable, using', src)
    lines = ['/* dsomod: 800x480 RGB565 boot logo from %s (boot_logo.py) */' % src,
             'const unsigned char uImage_logo[%d] = {' % SIZE]
    for o in range(0, SIZE, 16):
        lines.append(''.join('0x%02x,' % b for b in logo[o:o + 16]))
    lines.append('};')
    text = '\n'.join(lines) + '\n'
    try:
        if open(out).read() == text:
            return                               # unchanged: no rebuild
    except OSError:
        pass
    open(out, 'w').write(text)
    print('[kernel] boot logo <-', src)


if __name__ == '__main__':
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    main(*sys.argv[1:])
