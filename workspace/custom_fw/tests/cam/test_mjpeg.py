#!/usr/bin/env python3
"""mjpeg.c (src/dsomod) against Pillow's decoder (libjpeg) on made-up pictures
of every kind a camera may send: colours at full, half and quarter
resolution, grey, restart marks, odd sizes, no Huffman tables. Then the
window: part of the picture, every 2nd pixel, 2 and 4 times as large, upside
down. Then damaged data. FILES: more JPEGs, or a camera's stream (.mjpg).

  python3 tests/cam/test_mjpeg.py BINARY [FILES]
"""
import io, os, subprocess, sys, tempfile
import numpy as np
from PIL import Image

BIN, FILES = sys.argv[1], sys.argv[2:]
TMP = tempfile.mkdtemp(prefix='mjpeg')
bad = 0


def check(name, ok, detail=''):
    global bad
    bad += not ok
    print('%s  %s%s' % ('PASS' if ok else 'FAIL', name, '  (%s)' % detail if detail else ''))


def dec(jpg, bpp=32, step=1, zoom=1, turn=0, x0=0, y0=0, w=None, h=None, look=(0, 0, 0)):
    p = os.path.join(TMP, 'a.jpg')
    open(p, 'wb').write(jpg)
    W, H = Image.open(io.BytesIO(jpg)).size if w is None else (w, h)
    r = subprocess.run([BIN, 'dec', p] + [str(v) for v in (bpp, step, zoom, turn, x0, y0, W, H) + tuple(look)], capture_output=True)
    info = r.stderr.decode().split('\n')
    if r.returncode:
        raise RuntimeError(info)
    a = np.frombuffer(r.stdout, np.uint32 if bpp == 32 else np.uint16).reshape(H, W)
    if bpp == 32:
        a = np.stack([a >> 16 & 255, a >> 8 & 255, a & 255], -1).astype(np.int32)
    else:
        a = np.stack([(a >> 11) * 255 // 31, (a >> 5 & 63) * 255 // 63, (a & 31) * 255 // 31], -1).astype(np.int32)
    return a, [int(x) for x in info[0].split()]


def psnr(a, b):
    e = np.mean((a.astype(float) - b) ** 2)
    return 99 if e == 0 else 10 * np.log10(255 ** 2 / e)


def ref(jpg):
    im = Image.open(io.BytesIO(jpg))
    im.draft('RGB', im.size)
    return np.asarray(im.convert('RGB')).astype(np.int32)


def picture(w, h, seed=1):
    rng = np.random.default_rng(seed)
    y, x = np.mgrid[0:h, 0:w]
    a = np.stack([128 + 100 * np.sin(x / 37 + y / 53), 128 + 90 * np.cos(x / 23), 128 + 110 * np.sin(y / 31)], -1)
    a[h // 4:h // 2, w // 4:w // 2] = (230, 30, 20)
    a[h // 2:, : w // 5] = (0, 0, 255)
    a[: h // 6, w // 2:] = 255
    a += rng.normal(0, 4, a.shape)
    return Image.fromarray(np.clip(a, 0, 255).astype(np.uint8))


def enc(im, **k):
    b = io.BytesIO()
    im.save(b, 'JPEG', **k)
    return b.getvalue()


def no_tables(j):
    out, i = j[:2], 2
    while j[i + 1] != 0xda:
        n = 2 + (j[i + 2] << 8 | j[i + 3])
        if j[i + 1] != 0xc4:
            out += j[i:i + n]
        i += n
    return out + j[i:]


for name, size, k in (('4:4:4', (640, 480), dict(quality=90, subsampling=0)), ('4:2:2', (640, 480), dict(quality=90, subsampling=1)),
                      ('4:2:0', (640, 480), dict(quality=90, subsampling=2)), ('4:2:0, quality 30', (640, 480), dict(quality=30, subsampling=2)),
                      ('4:2:0, quality 100', (320, 240), dict(quality=100, subsampling=2)),
                      ('4:2:0, 333 x 251', (333, 251), dict(quality=85, subsampling=2)), ('4:2:0, own tables', (640, 480), dict(quality=80, subsampling=2, optimize=True)),
                      ('4:2:2, restart marks', (640, 480), dict(quality=85, subsampling=1, restart_marker_blocks=7)),
                      ('4:2:0, a mark for each row', (640, 480), dict(quality=85, subsampling=2, restart_marker_rows=1))):
    j = enc(picture(*size), **k)
    a, info = dec(j)
    r = ref(j)
    half = k['subsampling']
    if half:                                 # libjpeg smooths the colours, mjpeg.c repeats them: brightness decides
        Y = lambda q: q @ np.array([.299, .587, .114])
        p = psnr(Y(a), Y(r))
    else:
        p = psnr(a, r)
    check(name, info[0] == 0 and info[4] == info[3] and p > (36 if half else 42), '%.1f dB' % p)

g = enc(picture(640, 480).convert('L'), quality=90)
a, info = dec(g)
check('grey', info[0] == 0 and psnr(a, ref(g)) > 42, '%.1f dB' % psnr(a, ref(g)))
j = enc(picture(640, 480), quality=80, subsampling=2)
n = no_tables(j)
a, info = dec(j)
b, info2 = dec(n)
check('without Huffman tables: the same picture', len(n) < len(j) and info2[0] == 0 and (a == b).all())
p = os.path.join(TMP, 'n.jpg')
open(p, 'wb').write(n)
t = subprocess.run([BIN, 'tables', p], capture_output=True).stdout
check('saved with tables: other programs can read it', (ref(t) == ref(j)).all())
c, _ = dec(j, bpp=16)
check('16 bits', psnr(c, a) > 32, '%.1f dB, mean %+.2f %+.2f %+.2f' % ((psnr(c, a),) + tuple((c - a).mean((0, 1)))))
check('16 bits: no colour cast', np.abs((c - a).mean((0, 1))).max() < 1.6)
b, _ = dec(j, turn=1)
check('upside down', (b == a[::-1, ::-1]).all())
b, i = dec(j, x0=101, y0=57, w=300, h=200)
check('a part of it', (b == a[57:257, 101:401]).all())
check('a part of it: nothing left over', i[5] <= 8, '%d bytes' % i[5])
b, _ = dec(j, step=2, w=320, h=240)
check('every 2nd pixel', (b == a[::2, ::2]).all())
b, _ = dec(j, zoom=2, x0=33, y0=21, w=640, h=480)
check('2 times as large', (b == a[21:261, 33:353].repeat(2, 0).repeat(2, 1)).all())
b, _ = dec(j, zoom=4, turn=1, x0=100, y0=100, w=640, h=480)
check('4 times, upside down', (b == a[100:220, 100:260].repeat(4, 0).repeat(4, 1)[::-1, ::-1]).all())
b, _ = dec(j, x0=-20, y0=-10, w=680, h=500)
check('a window larger than the picture', (b[10:490, 20:660] == a).all() and not b[:10].any() and not b[:, :20].any())
for bpp in (32, 16):
    s, _ = dec(j, bpp=bpp)
    t = '%d bits, ' % bpp
    # brightness: 25 steps are 64 of 256; contrast: 25 steps are twice, -50 a third, around 128
    b, _ = dec(j, bpp=bpp, look=(25, 0, 0))
    check(t + 'brighter', psnr(b, np.clip(s + 64, 0, 255)) > 32, '%.1f dB' % psnr(b, np.clip(s + 64, 0, 255)))
    b, _ = dec(j, bpp=bpp, look=(-25, 0, 0))
    check(t + 'darker', psnr(b, np.clip(s - 64, 0, 255)) > 32, '%.1f dB' % psnr(b, np.clip(s - 64, 0, 255)))
    b, _ = dec(j, bpp=bpp, look=(0, 25, 0))
    e = np.clip((a - 128) * 2 + 128, 0, 255)
    check(t + 'more contrast', psnr(b, e) > 28, '%.1f dB' % psnr(b, e))
    b, _ = dec(j, bpp=bpp, look=(0, -50, 0))
    e = (a - 128) / 3 + 128
    check(t + 'less contrast', psnr(b, e) > 32, '%.1f dB' % psnr(b, e))
    b, _ = dec(j, bpp=bpp, look=(0, 0, -50))
    check(t + 'no color: grey', np.abs(b - b.mean(-1, keepdims=True)).max() < (2 if bpp == 32 else 12), 'most %.1f' % np.abs(b - b.mean(-1, keepdims=True)).max())
    y = a @ np.array([0.299, 0.587, 0.114])
    check(t + 'grey: as bright', abs((b @ np.array([0.299, 0.587, 0.114]) - y).mean()) < 2)
    b, _ = dec(j, bpp=bpp, look=(0, 0, 50))
    e = np.clip(y[..., None] + 2 * (a - y[..., None]), 0, 255)
    check(t + 'twice the color', psnr(b, e) > 26, '%.1f dB' % psnr(b, e))
    b, _ = dec(j, bpp=bpp, look=(50, 50, 50))
    e = np.clip((y[..., None] + 2 * (a - y[..., None]) - 128) * 3 + 256, 0, 255)
    check(t + 'all three at once', psnr(b, e) > 24, '%.1f dB' % psnr(b, e))
_, info = dec(j[:len(j) // 2], w=640, h=480)
check('half of the data: it says so', info[0] == 1 and 0 < info[4] < info[3], 'good up to %d of %d' % (info[4], info[3]))
r = subprocess.run([BIN, 'fuzz', p, '4000'], capture_output=True)
check('4000 damaged pictures', r.returncode == 0, r.stdout.decode().strip())
b = io.BytesIO()
picture(64, 64).save(b, 'JPEG', progressive=True)
check('a progressive JPEG is refused', dec(b.getvalue())[1][0] == -1)

for f in FILES:
    d = open(f, 'rb').read()
    at = [i for i in range(len(d) - 2) if d[i] == 0xff and d[i + 1] == 0xd8 and d[i + 2] == 0xff]
    fr = [d[x:y] for x, y in zip(at, at[1:] + [len(d)])]
    whole = low = 0
    worst = 99
    for j in fr[::max(1, len(fr) // 30)]:
        try:
            r = ref(j)
        except OSError:
            continue
        a, info = dec(j)
        whole += info[0] == 0
        low += 1
        worst = min(worst, psnr(a @ np.array([.299, .587, .114]), r @ np.array([.299, .587, .114])))
    check('%s: %d of %d pictures whole' % (os.path.basename(f), whole, low), whole == low and worst > 36, 'worst %.1f dB' % worst)
print('%s' % ('all checks passed' if not bad else '%d FAILED' % bad))
sys.exit(bad > 0)
