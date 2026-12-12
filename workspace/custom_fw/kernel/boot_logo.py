#!/usr/bin/env python3
"""Write drivers/gpu/drm/logo.h: the boot logo Hantek's kernel copies into the
framebuffer when sun4i-drm starts (drm_fb_helper.c, "//zgt"); it stays on the
panel until phoenix draws.

The GPL tree's drm/logo.h is a blank 320x240 array while the fb is 800x480
RGB565 (768000 bytes), so the stock memcpy showed 614400 bytes of whatever
followed it as snow. Hantek's own kernel #156 carries the real logo; take it
from there (fixed offset, checked by md5). Without that image, fall back to
the GPL tree's 800x480 logo_hantek.h (an older version of the same logo).

With a PNG (800x480, 8 bits) as the fourth argument that picture is used
instead: build.sh gives dsomod's own (assets/brand) when LOGO=dsomod is set.

  boot_logo.py <stock uImage> <fallback logo_hantek.h> <out logo.h> [PNG]
"""
import hashlib, os, re, struct, sys, zlib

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


def from_png(path):
    """the picture as the panel wants it: RGB565 with red and blue swapped
    (dsomod's fb.c does the same), dithered 4x4 like fb_flush()"""
    d = open(path, 'rb').read()
    if d[:8] != b'\x89PNG\r\n\x1a\n':
        sys.exit('%s: not a PNG' % path)
    i, z, w = 8, b'', 0
    while i < len(d):
        n, t = struct.unpack('>I4s', d[i:i + 8])
        if t == b'IHDR':
            w, h, depth, ctype, _, _, lace = struct.unpack('>IIBBBBB', d[i + 8:i + 21])
        elif t == b'IDAT':
            z += d[i + 8:i + 8 + n]
        i += n + 12
    if (w, h, depth, lace) != (800, 480, 8, 0) or ctype not in (2, 6):
        sys.exit('%s: want 800x480, 8 bits per colour, RGB or RGBA, not interlaced' % path)
    k = 3 if ctype == 2 else 4
    raw, prev, out = zlib.decompress(z), bytearray(w * k), bytearray()
    bayer = (0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5)
    for y in range(h):
        f, row = raw[y * (w * k + 1)], bytearray(raw[y * (w * k + 1) + 1:(y + 1) * (w * k + 1)])
        for x in range(w * k):
            a = row[x - k] if x >= k else 0
            b, c = prev[x], prev[x - k] if x >= k else 0
            if f == 1:
                p = a
            elif f == 2:
                p = b
            elif f == 3:
                p = (a + b) >> 1
            elif f == 4:
                e = a + b - c
                p = min((abs(e - a), 0, a), (abs(e - b), 1, b), (abs(e - c), 2, c))[2]
            else:
                p = 0
            row[x] = (row[x] + p) & 255
        prev = row
        for x in range(w):
            t = bayer[(y & 3) * 4 + (x & 3)]
            r, g, b = (row[x * k + j] for j in range(3))
            r, g, b = min(255, r + (t >> 1)) >> 3, min(255, g + (t >> 2)) >> 2, min(255, b + (t >> 1)) >> 3
            out += struct.pack('<H', b << 11 | g << 5 | r)
    return bytes(out)


def main(stock, fallback, out, png=None):
    if png:
        logo, src = from_png(png), os.path.basename(png)
    else:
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
    if len(sys.argv) not in (4, 5):
        sys.exit(__doc__)
    main(*sys.argv[1:])
