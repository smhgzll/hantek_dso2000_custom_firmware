# SPDX-License-Identifier: GPL-2.0-or-later
"""read_back.py DIR - the pictures save_test wrote, read by a decoder of its own (no imaging library needed)"""
import struct, sys, zlib, os
D = sys.argv[1]
bad = 0
def png(b):
    assert b[:8] == b'\x89PNG\r\n\x1a\n', 'signature'
    i, z, pal, hd, end = 8, b'', None, None, False
    while i < len(b):
        n, t = struct.unpack('>I4s', b[i:i + 8]); d = b[i + 8:i + 8 + n]
        assert struct.unpack('>I', b[i + 8 + n:i + 12 + n])[0] == zlib.crc32(t + d), 'crc of ' + t.decode()
        if t == b'IHDR': hd = struct.unpack('>IIBBBBB', d)
        elif t == b'PLTE': pal = d
        elif t == b'IDAT': z += d
        elif t == b'IEND': end = True
        i += 12 + n
    assert end and i == len(b), 'end'
    w, h, bits, ct = hd[:4]; r = zlib.decompress(z); bpp = 1 if ct == 3 else 3
    assert bits == 8 and len(r) == h * (w * bpp + 1), 'length'
    out, up = bytearray(), bytes(w * bpp)
    for y in range(h):
        f = r[y * (w * bpp + 1)]; l = r[y * (w * bpp + 1) + 1:(y + 1) * (w * bpp + 1)]
        if f == 2: l = bytes((a + c) & 255 for a, c in zip(l, up))
        else: assert f == 0, 'filter'
        up = l
        out += b''.join(pal[3 * v:3 * v + 3] for v in l) if ct == 3 else l
    return w, h, bytes(out), ct
def bmp(b):
    size, off, w, h, bits = struct.unpack('<I', b[2:6])[0], b[10], *struct.unpack('<ii', b[18:26]), b[28]
    row = (w * 3 + 3) & ~3
    assert b[:2] == b'BM' and size == len(b) == 54 + row * h and off == 54 and bits == 24, 'header'
    out = bytearray()
    for y in range(h - 1, -1, -1):
        l = b[54 + y * row:54 + y * row + w * 3]
        q = bytearray(l); q[0::3], q[2::3] = l[2::3], l[0::3]; out += q
    return w, h, bytes(out), 'bmp'
for k in range(6):
    want = open(f'{D}/t{k}.rgb', 'rb').read()
    for x, f in (('png', png), ('bmp', bmp)):
        p = f'{D}/t{k}.{x}'
        try:
            w, h, got, ct = f(open(p, 'rb').read())
            ok = got == want
        except Exception as e: ok, ct = False, repr(e)
        print('ok  ' if ok else 'FAIL', os.path.basename(p), {3: 'palette', 2: 'three bytes'}.get(ct, ct), os.path.getsize(p), 'bytes')
        bad += not ok
sys.exit(bad != 0)
