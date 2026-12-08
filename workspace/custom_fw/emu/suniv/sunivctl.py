#!/usr/bin/env python3
"""Drive a headless hantek-dso2c10 emulator (suniv/run.sh --headless) through
its unix sockets in build/suniv/. Run it inside the container so the paths
QEMU sees match:

  podman exec dsomod-suniv python3 suniv/sunivctl.py <command> ...

  wait REGEX [TIMEOUT]      wait until the console log matches (e.g. 'login:')
  login                     log in on ttyS0 as root (stock rootfs: no password)
  sh 'CMD' [TIMEOUT]        run CMD in the root shell, print output, exit with its rc
  push LOCAL GUEST          copy a file into the guest over the console, in
                            verified 256 KB parts (resent if corrupted)
                            (busybox uudecode, begin-base64), md5 checked
  pull GUEST LOCAL          copy a file out of the guest (busybox uuencode -m),
                            md5 checked; slow (console), for files up to a few MB
  stopapp                   stop phoenix + dbus like the UPK installers do
  key 'NAMES'               front panel: keys/encoders (see suniv/README.md), e.g.
                            key 'utility multi+*3 multi.push'; returns when sent
  leds                      front panel LED byte last written by the scope
  usb-unplug / usb-plug     pull the USB stick (run.sh USB=...) / put it back
  qom PATH PROP [VALUE]     qom-get / qom-set, e.g. qom /machine/fpga status 0x842
  screenshot OUT.png        LCD contents via QMP screendump
  quit                      stop QEMU
"""
import base64, hashlib, json, os, re, socket, struct, sys, threading, time, zlib

B = os.environ.get('SUNIV_B', 'build/suniv')   # INSTANCE=2: build/suniv2


class Console:
    """serial console socket; a reader thread collects everything"""

    def __init__(self):
        self.s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.s.connect(os.path.join(B, 'console.sock'))
        self.buf = bytearray()
        self.lock = threading.Lock()
        threading.Thread(target=self._rd, daemon=True).start()

    def _rd(self):
        while True:
            d = self.s.recv(65536)
            if not d:
                return
            with self.lock:
                self.buf.extend(d)

    def mark(self):
        with self.lock:
            return len(self.buf)

    def send(self, txt):
        self.s.sendall(txt.encode('latin1'))

    def wait(self, pattern, timeout=60, start=0):
        t0 = time.time()
        while time.time() - t0 < timeout:
            with self.lock:
                m = re.search(pattern.encode(), bytes(self.buf[start:]))
            if m:
                return m
            time.sleep(0.1)
        with self.lock:
            tail = bytes(self.buf[-300:]).decode('latin1')
        sys.exit('timeout waiting for %r; last output:\n%s' % (pattern, tail))

    def sh(self, cmd, timeout=120):
        """run cmd, return (rc, output); the marker is only expanded in the
        command's output, never in the echoed command line"""
        start = self.mark()
        self.send('%s; echo "__RC=$?__"\n' % cmd)
        m = self.wait(r'__RC=(\d+)__', timeout, start)
        with self.lock:
            out = bytes(self.buf[start:start + m.start()]).decode('latin1')
        out = out.replace('\r', '').split('\n', 1)[-1]   # drop the echoed command
        return int(m.group(1)), out


def login(c, timeout=150):
    start = c.mark()
    c.send('\n')
    m = c.wait(r'login:|# ', timeout, start)
    if m.group(0) == b'login:':
        start = c.mark()
        c.send('root\n')
        c.wait(r'# ', 20, start)


def guest_md5(c, path):
    rc, out = c.sh('md5sum %s' % path, 60)
    m = re.search(r'([0-9a-f]{32})\s+' + re.escape(path), out)
    return m.group(1) if m else ''


def push_part(c, data, guest, chunk=2048, pause=0.03):
    """one uudecode run; the console has no flow control, so the data is paced
    and the result md5 checked. A lost line leaves uudecode waiting: ^D/^C
    end it, the md5 then fails and the caller retries."""
    b64 = base64.b64encode(data).decode()
    body = ('begin-base64 644 f\n' +
            '\n'.join(b64[i:i + 76] for i in range(0, len(b64), 76)) + '\n====\n')
    c.send('stty -echo; uudecode -o %s; stty echo\n' % guest)
    time.sleep(0.5)
    for i in range(0, len(body), chunk):
        c.send(body[i:i + chunk])
        time.sleep(pause)
    start = c.mark()
    c.send('echo "__UU=$?__"\n')
    t0 = time.time()
    while time.time() - t0 < 30:
        with c.lock:
            if re.search(rb'__UU=\d+__', bytes(c.buf[start:])):
                break
        time.sleep(0.2)
    else:                               # uudecode still reading: unstick it
        c.send('\x04')
        time.sleep(1)
        c.send('\x03\nstty echo\n')
        time.sleep(1)
    return guest_md5(c, guest) == hashlib.md5(data).hexdigest()


def pull(c, guest, local, tries=3):
    """uuencode -m in the guest, decoded here; retried if the md5 differs"""
    want = guest_md5(c, guest)
    if not want:
        print('%s: not found' % guest)
        return False
    t0 = time.time()
    for t in range(tries):
        rc, out = c.sh('uuencode -m %s f' % guest, 600)
        m = re.search(r'begin-base64 \d+ f\n(.*?)\n====', out, re.S)
        try:
            data = base64.b64decode(m.group(1).replace('\n', '')) if m and rc == 0 else None
        except ValueError:
            data = None
        if data is not None and hashlib.md5(data).hexdigest() == want:
            with open(local, 'wb') as f:
                f.write(data)
            print('%s: %d bytes in %.0fs, md5 OK' % (local, len(data), time.time() - t0))
            return True
        print('%s: transfer %d corrupted, again' % (guest, t + 1))
    return False


def push(c, local, guest, part=256 * 1024, tries=4):
    """copy in parts of `part` bytes, each verified (and resent if a console
    overrun corrupted it), then join them in the guest"""
    data = open(local, 'rb').read()
    t0 = time.time()
    parts = [data[i:i + part] for i in range(0, len(data), part)] or [b'']
    names = []
    for n, p in enumerate(parts):
        name = guest if len(parts) == 1 else '%s.part%03d' % (guest, n)
        for t in range(tries):
            if push_part(c, p, name):
                break
            print('%s: part %d/%d corrupted, resending' % (guest, n + 1, len(parts)))
        else:
            print('%s: part %d failed %d times' % (guest, n + 1, tries))
            return False
        names.append(name)
    if len(parts) > 1:
        c.sh('cat %s > %s && rm -f %s' % (' '.join(names), guest, ' '.join(names)), 120)
    ok = guest_md5(c, guest) == hashlib.md5(data).hexdigest()
    print('%s: %d bytes in %.0fs (%d part(s)), md5 %s' % (
        guest, len(data), time.time() - t0, len(parts), 'OK' if ok else 'MISMATCH'))
    return ok


def qmp(cmd, **args):
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    s.connect(os.path.join(B, 'qmp.sock'))
    f = s.makefile('rw')

    def call(c, a=None):
        f.write(json.dumps({'execute': c, 'arguments': a} if a else {'execute': c}) + '\n')
        f.flush()
        while True:
            r = json.loads(f.readline())
            if 'return' in r or 'error' in r:
                return r
    f.readline()
    call('qmp_capabilities')
    return call(cmd, args)


def ppm_to_png(ppm, png):
    d = open(ppm, 'rb').read()
    m = re.match(rb'P6\s+(\d+)\s+(\d+)\s+(\d+)\s', d)
    w, h = int(m.group(1)), int(m.group(2))
    px = d[m.end():]
    raw = b''.join(b'\0' + px[y * w * 3:(y + 1) * w * 3] for y in range(h))

    def chunk(t, b):
        return struct.pack('>I', len(b)) + t + b + struct.pack('>I', zlib.crc32(t + b))
    open(png, 'wb').write(b'\x89PNG\r\n\x1a\n' +
                          chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) +
                          chunk(b'IDAT', zlib.compress(raw, 6)) + chunk(b'IEND', b''))


def main(a):
    if not a:
        sys.exit(__doc__)
    cmd = a[0]
    if cmd == 'wait':
        t0, tmo = time.time(), float(a[2]) if len(a) > 2 else 150
        while time.time() - t0 < tmo:
            if re.search(a[1].encode(), open(os.path.join(B, 'console.log'), 'rb').read()):
                return 0
            time.sleep(1)
        sys.exit('timeout waiting for %r' % a[1])
    if cmd == 'screenshot':
        ppm = os.path.abspath(a[1]) + '.ppm'
        r = qmp('screendump', filename=ppm)
        if 'error' in r:
            sys.exit(r['error']['desc'])
        ppm_to_png(ppm, a[1])
        os.unlink(ppm)
        return 0
    if cmd == 'quit':
        qmp('quit')
        return 0
    if cmd == 'key':
        r = qmp('qom-set', path='/machine/keypad', property='key', value=' '.join(a[1:]))
        if 'error' in r:
            sys.exit(r['error']['desc'])
        t0 = time.time()                 # wait until the driver has read it all
        while qmp('qom-get', path='/machine/keypad', property='busy').get('return') \
                and time.time() - t0 < 120:
            time.sleep(0.2)
        return 0
    if cmd == 'qom' and len(a) in (3, 4):
        if len(a) == 3:
            r = qmp('qom-get', path=a[1], property=a[2])
        else:
            v = a[3]
            try:
                v = int(v, 0)
            except ValueError:
                v = {'true': True, 'false': False}.get(v, v)
            r = qmp('qom-set', path=a[1], property=a[2], value=v)
        if 'error' in r:
            sys.exit(r['error']['desc'])
        val = r.get('return')
        print(hex(val) if isinstance(val, int) and not isinstance(val, bool) else val)
        return 0
    if cmd in ('usb-unplug', 'usb-plug'):
        try:
            with open(os.path.join(B, 'usbstick.port')) as f:
                port = f.read().strip() or '1'
        except OSError:
            port = '1'
        r = qmp('device_del', id='usbstick0') if cmd == 'usb-unplug' else \
            qmp('device_add', driver='usb-storage', drive='usbstick',
                id='usbstick0', removable=True, port=port)
        if 'error' in r:
            hint = " (start the emulator with USB=1 or USB=<img>)" \
                if 'usbstick' in r['error']['desc'] else ''
            sys.exit(r['error']['desc'] + hint)
        return 0
    if cmd == 'leds':
        r = qmp('qom-get', path='/machine/keypad', property='leds')
        print('0x%02x' % r['return'])
        return 0
    c = Console()
    login(c)
    if cmd == 'login':
        return 0
    if cmd == 'sh':
        rc, out = c.sh(a[1], float(a[2]) if len(a) > 2 else 120)
        sys.stdout.write(out)
        return rc
    if cmd == 'push':
        return 0 if push(c, a[1], a[2]) else 1
    if cmd == 'pull':
        return 0 if pull(c, a[1], a[2]) else 1
    if cmd == 'stopapp':
        rc, out = c.sh('touch /tmp/kill_my_daemons /tmp/dsomod_phoenix_stopped; '
                       '/dso/etc/S30dbus stop >/dev/null 2>&1; '
                       'pidof phoenix dbus-daemon vga_test | xargs kill -9 2>/dev/null; sleep 1; true')
        return rc
    sys.exit(__doc__)


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
