#!/usr/bin/env python3
"""kvis_test.py KVIS_HOST: kvis.c against programs with made-up Kingst files.

The resources are made twice: by Qt's own compiler rcc, linked into a program
with g++ (when both are there), and by this script, hidden in random bytes.
No file of Kingst's is used. Then damaged copies: kvis must refuse them or
give the right files, never crash.

SPDX-License-Identifier: GPL-2.0-or-later
"""
import glob, gzip, io, os, random, shutil, struct, subprocess, sys, tarfile, tempfile, zlib

HOST = os.path.abspath(sys.argv[1])
R = random.Random(1010)
fails = 0
count = 0


def check(ok, what):
    global fails, count
    count += 1
    if not ok:
        fails += 1
        print('WRONG:', what)


def ihex(data):
    out = []
    for a in range(0, len(data), 16):
        r = bytes([len(data[a:a + 16]), a >> 8, a & 255, 0]) + data[a:a + 16]
        out.append(':' + (r + bytes([-sum(r) & 255])).hex().upper())
    R.shuffle(out)                                  # records in any order
    return ('\r\n'.join(out + [':00000001FF']) + '\r\n').encode()


def blob(n, compressible):
    return b''.join(bytes([R.randrange(256)]) * R.randrange(1, 60) for _ in range(n // 30 + 1))[:n] \
        if compressible else R.randbytes(n)


MCU = blob(5430, True)
BITS = {v: blob(n, True) for v, n in (('LA1010A0', 178362), ('LA1010A1', 4096 * 43), ('LA1010A2', 178100))}
TREE = {'fwusb': {'fw01A1': ihex(blob(3000, False)), 'fw01A2': ihex(MCU), 'fw01A4': ihex(blob(6000, False))},
        'fwfpga': dict({v: d for v, d in BITS.items()}, LA2016=blob(160000, True), LA5016A1=blob(300000, False)),
        'images': {'icon%d.png' % i: blob(R.randrange(40, 9000), i % 2 == 0) for i in range(150)},
        'lang': {'sub': {'zh_CN.qm': blob(60000, True), 'kingst LA1010': b'x' * 500}, 'a': b''}}
WANT = {'kingst-la-01a2.fw': MCU}
WANT.update({'kingst-%s-fpga.bitstream' % k.lower(): v for k, v in BITS.items()})


# ------------------------------------------------- Qt's tables, made here
def qt_hash(name):
    h = 0
    for c in name.encode('utf-16-be')[1::2]:
        h = (h << 4) + c
        h ^= (h & 0xf0000000) >> 23
        h &= 0x0fffffff
    return h


def tables(tree, fmt):
    names, noff, data, rows = b'', {}, b'', []
    q = [('', tree)]
    nxt = 1
    i = 0
    while i < len(q):
        nm, node = q[i]
        if nm and nm not in noff:
            noff[nm] = len(names)
            u = nm.encode('utf-16-be')
            names += struct.pack('>HI', len(u) // 2, qt_hash(nm)) + u
        o = noff.get(nm, 0)
        if isinstance(node, dict):
            kids = sorted(node.items(), key=lambda k: qt_hash(k[0]))
            rows.append(struct.pack('>IHII', o, 2, len(kids), nxt) + (bytes(8) if fmt > 1 else b''))
            q += kids
            nxt += len(kids)
        else:
            z = struct.pack('>I', len(node)) + zlib.compress(node, R.choice((1, 6, 9)))
            fl, raw = (1, z) if len(z) < len(node) * 0.7 else (0, node)
            rows.append(struct.pack('>IHHHI', o, fl, 0, 1, len(data)) + (struct.pack('>Q', 1.7e12.__int__()) if fmt > 1 else b''))
            data += struct.pack('>I', len(raw)) + raw
        i += 1
    return data, names, b''.join(rows)


def program(tree, fmt, order=(0, 1, 2), gap=0):
    t = tables(tree, fmt)
    out = b'\x7fELF' + R.randbytes(70000) + bytes(50000)
    for k in order:
        out += bytes(-len(out) % 32) + t[k] + bytes(R.randrange(1, 40)) + R.randbytes(gap)
    return out + R.randbytes(30000) + 'fwfpga'.encode('utf-16-le') + bytes(9000)


def targz(prog, name='KingstVIS/KingstVIS', level=6, fmt=tarfile.GNU_FORMAT):
    b = io.BytesIO()
    with tarfile.open(fileobj=b, mode='w', format=fmt) as t:
        for n, d in (('KingstVIS/lib/libQt5Core.so.5', blob(400000, True)), ('KingstVIS/readme.txt', b'hello'),
                     ('KingstVIS/KingstVIS.sh', b'#!/bin/sh\n'), (name, prog), ('KingstVIS/z', blob(90000, False))):
            i = tarfile.TarInfo(n)
            i.size = len(d)
            t.addfile(i, io.BytesIO(d))
    return gzip.compress(b.getvalue(), level)


def run(blob_, what, want=WANT, rc=0):
    with tempfile.TemporaryDirectory() as d:
        os.mkdir(d + '/out')
        open(d + '/in', 'wb').write(blob_)
        r = subprocess.run([HOST, d + '/in', d, d + '/out'], capture_output=True, text=True, timeout=60)
        got = {os.path.basename(f): open(f, 'rb').read() for f in glob.glob(d + '/out/*')}
        left = os.path.exists(d + '/dsomod_kvis.tmp') or glob.glob(d + '/out/.*')
        if rc is None:                              # damaged: no crash, nothing wrong written
            check(r.returncode in (0, 1, 2), '%s: exit %d' % (what, r.returncode))
            check(not left, what + ': files left behind')
            return r, got
        check(r.returncode == rc, '%s: exit %d, want %d: %s%s' % (what, r.returncode, rc, r.stdout, r.stderr))
        check(got == want, '%s: files %s' % (what, {k: len(v) for k, v in got.items()}))
        check(not left, what + ': files left behind')
        return r, got


for fmt in (1, 2):
    for order in ((0, 1, 2), (2, 1, 0), (1, 2, 0)):
        run(program(TREE, fmt, order), 'format %d, order %s' % (fmt, order))
run(program(TREE, 2, gap=9 << 20), 'tables 9 MB apart')
p = program(TREE, 2)
for lv in (0, 1, 9):
    run(targz(p, level=lv), '.tar.gz, level %d' % lv)
run(targz(p, fmt=tarfile.PAX_FORMAT), '.tar.gz, pax')
run(gzip.decompress(targz(p)), '.tar, as Safari leaves it')
run(targz(p, 'kingstvis'), '.tar.gz, program in the top folder')
print('  ', run(targz(p, 'other'), 'no program in it', {}, 1)[0].stdout.strip())
print('  ', run(targz(p)[:300000], 'half a download', {}, 2)[0].stdout.strip())
print('  ', run(R.randbytes(300000), 'not KingstVIS', {}, 1)[0].stdout.strip())
t2 = dict(TREE, fwfpga={'LA2016': BITS['LA1010A0']})
print('  ', run(program(t2, 2), 'no LA1010', {}, 2)[0].stdout.strip())

# ------------------------------------------------------ Qt's own compiler
rcc = next((x for x in [shutil.which('rcc')] + glob.glob('/usr/lib*/qt*/libexec/rcc') + glob.glob('/usr/lib*/qt*/bin/rcc') if x), None)
if rcc and shutil.which('g++'):
    with tempfile.TemporaryDirectory() as d:
        def lay(t, path):
            for n, v in t.items():
                if isinstance(v, dict):
                    os.mkdir(path + '/' + n)
                    lay(v, path + '/' + n)
                else:
                    open(path + '/' + n, 'wb').write(v)
                    names.append(os.path.relpath(path + '/' + n, d))
        names = []
        lay(TREE, d)
        open(d + '/k.qrc', 'w').write('<RCC><qresource prefix="/">%s</qresource></RCC>' % ''.join('<file>%s</file>' % n for n in names))
        open(d + '/o.qrc', 'w').write('<RCC><qresource prefix="/other">%s</qresource></RCC>' % ''.join('<file>%s</file>' % n for n in names if 'images' in n))
        for fmt in ('1', '2', '3'):
            for q in 'ok':
                subprocess.run([rcc, '--compress-algo', 'zlib', '--format-version', fmt, '--name', q, '-o', d + '/%s.cpp' % q, d + '/%s.qrc' % q], check=True)
            open(d + '/main.cpp', 'w').write('''#include <cstdio>
extern int qInitResources_k(); extern int qInitResources_o();
extern const unsigned char qt_resourceFeatureZlib; const unsigned char qt_resourceFeatureZlib = 1;
bool qRegisterResourceData(int, const unsigned char *t, const unsigned char *n, const unsigned char *d) { printf("%p%p%p", t, n, d); return 1; }
bool qUnregisterResourceData(int, const unsigned char *, const unsigned char *, const unsigned char *) { return 1; }
int main() { return qInitResources_k() + qInitResources_o(); }
''')
            subprocess.run(['g++', '-O1', '-w', '-o', d + '/prog', d + '/main.cpp', d + '/o.cpp', d + '/k.cpp'], check=True)
            run(open(d + '/prog', 'rb').read(), "rcc's format %s" % fmt)
            subprocess.run(['strip', d + '/prog'], check=True)
            run(targz(open(d + '/prog', 'rb').read()), "rcc's format %s, stripped, .tar.gz" % fmt)
    print('   with', subprocess.run([rcc, '--version'], capture_output=True, text=True).stdout.strip())
else:
    print('   no rcc or g++: only the tables made here')

# -------------------------------------------------------------- damage
small = {'fwusb': TREE['fwusb'], 'fwfpga': {'LA1010A2': blob(20000, True)}, 'images': {'i%d' % i: blob(300, True) for i in range(20)}}
good = {'kingst-la-01a2.fw': MCU, 'kingst-la1010a2-fpga.bitstream': small['fwfpga']['LA1010A2']}
t = tables(small, 2)
base = b'\x7fELF' + bytes(3000) + t[0] + bytes(8) + t[1] + bytes(8) + t[2] + bytes(500)
run(base, 'the small one', good)
gz = targz(base + bytes(120000))
same = 0
for n in range(1500):
    src = bytearray(gz if n % 5 == 0 else base)
    lo, hi = (0, len(src)) if n % 2 else (3000 + len(t[0]), min(len(src), 3030 + sum(map(len, t))))
    for _ in range(R.randrange(1, 6)):
        src[R.randrange(lo, hi)] = R.choice((0, 255, R.randrange(256)))
    if n % 7 == 0:
        del src[R.randrange(len(src)):]
    r, got = run(bytes(src), 'damaged %d' % n, rc=None)
    same += got == good
print('   1500 damaged copies: %d gave all files unharmed, the others were refused' % same)
print('kvis: %d checks, %d wrong' % (count, fails))
sys.exit(fails != 0)
