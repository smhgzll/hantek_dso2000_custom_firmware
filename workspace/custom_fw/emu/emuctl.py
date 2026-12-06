#!/usr/bin/env python3
"""Drive a headless emulator (run.sh --headless) through its unix sockets.

  emuctl.py login                     wait until the root shell on ttyAMA1 answers
  emuctl.py sh 'command' [timeout]    run a shell command, print its output
  emuctl.py screenshot out.png        save the framebuffer (QMP screendump)
  emuctl.py key up down ret esc ...   press keys (QEMU qcodes)
  emuctl.py wait 'regex' [timeout]    wait for text on the serial console
"""
import json, os, re, socket, struct, sys, time, zlib

B = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'build')


def connect(name):
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    s.connect(os.path.join(B, name))
    return s


class Serial:
    def __init__(self):
        self.s = connect('serial.sock')
        self.s.settimeout(0.2)
        self.buf = ''

    def read(self, t=0.5):
        end = time.time() + t
        while time.time() < end:
            try:
                d = self.s.recv(4096)
                if d:
                    self.buf += d.decode('latin-1')
            except socket.timeout:
                pass
        return self.buf

    def send(self, txt):
        self.s.sendall(txt.encode())

    def wait(self, pattern, timeout=60):
        end = time.time() + timeout
        rx = re.compile(pattern)
        while time.time() < end:
            self.read(0.3)
            m = rx.search(self.buf)
            if m:
                return m
        raise TimeoutError(f'timeout waiting for {pattern!r}; tail:\n{self.buf[-800:]}')


def qmp(cmd, **args):
    s = connect('qmp.sock')
    f = s.makefile('rw')
    json.loads(f.readline())
    for c in ({'execute': 'qmp_capabilities'}, {'execute': cmd, 'arguments': args}):
        f.write(json.dumps(c) + '\n'); f.flush()
        while True:
            r = json.loads(f.readline())
            if 'return' in r or 'error' in r:
                break
    s.close()
    if 'error' in r:
        raise RuntimeError(r['error'])
    return r['return']


def ppm_to_png(ppm, png):
    data = open(ppm, 'rb').read()
    parts = data.split(b'\n', 3)          # P6, w h, maxval, pixels
    w, h = map(int, parts[1].split())
    px = parts[3]
    raw = b''.join(b'\0' + px[y * w * 3:(y + 1) * w * 3] for y in range(h))
    def chunk(t, d):
        return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d) & 0xffffffff)
    open(png, 'wb').write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0))
                          + chunk(b'IDAT', zlib.compress(raw, 6)) + chunk(b'IEND', b''))


def main(a):
    if not a:
        print(__doc__); return 2
    cmd = a[0]
    if cmd == 'login':                       # ttyAMA1 runs a root shell directly
        s = Serial(); end = time.time() + (float(a[1]) if len(a) > 1 else 180)
        while time.time() < end:
            s.send('\n'); s.read(2)
            if re.search(r'[#$] ?$', s.buf.rstrip('\r\n ') + ' ') or '# ' in s.buf:
                print('shell ready'); return 0
        raise TimeoutError('no shell prompt on ttyAMA1')
    elif cmd == 'sh':
        s = Serial(); s.read(0.3); s.buf = ''
        tag = f'__done_{int(time.time()*1000)}__'
        s.send(f'{a[1]}; echo {tag[:-2]}"__"$?\n')
        m = s.wait(re.escape(tag[:-2]) + r'__(\d+)', float(a[2]) if len(a) > 2 else 120)
        out = s.buf[:m.start()]
        lines = out.split('\n')[1:]             # drop the echoed command
        print('\n'.join(l.rstrip('\r') for l in lines).rstrip())
        return int(m.group(1))
    elif cmd == 'wait':
        s = Serial(); print(s.wait(a[1], float(a[2]) if len(a) > 2 else 60).group(0))
    elif cmd == 'screenshot':
        ppm = os.path.join(B, 'screen.ppm')
        qmp('screendump', filename='build/screen.ppm')   # relative to emu/ (host or container qemu)
        ppm_to_png(ppm, a[1]); print(a[1])
    elif cmd == 'key':
        for k in a[1:]:
            qmp('send-key', keys=[{'type': 'qcode', 'data': k}], **{'hold-time': 80})
            time.sleep(0.25)
    else:
        print(__doc__); return 2
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
