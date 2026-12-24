#!/usr/bin/env python3
"""upkrun.py - install a .upk in a running emulator as a user does: the file
alone on the emulated USB stick, started from Utility > Update > Update
Firmware, each step checked on a screenshot.

  python3 -I suniv/tools/upkrun.py [-i N] FILE.upk [--wait PATTERN] [--time S]

Run it on the PC from emu/, not in the container: it needs Pillow and mtools
(mdir, mdel, mcopy). The emulator must run with USB=1: the stick image is
build/usb.img (INSTANCE=N: build/usbN.img), a bare FAT file system or one
with a partition table. The stick is unplugged while the file is copied.

The scope must show the stock look ("dsomod theme set stock"): the steps are
recognised by its colours.

Exit status 0 when phoenix started the update (it lists the package's files
on the console, or the package's own script writes there) and, with --wait, PATTERN (a regular expression) appeared on
the console within --time seconds (default 900).
"""
import argparse, os, re, shutil, subprocess, sys, time
from PIL import Image

EMU = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))


class Emu:
    def __init__(self, inst):
        sfx = '' if inst == 1 else str(inst)
        self.b = 'build/suniv' + sfx
        self.name = 'dsomod-suniv' + sfx
        self.img = os.path.join(EMU, 'build', 'usb%s.img' % sfx)

    def ctl(self, *args, t=60):
        r = subprocess.run(['podman', 'exec', '-e', 'SUNIV_B=' + self.b, self.name,
                            'python3', 'suniv/sunivctl.py'] + list(args),
                           cwd=EMU, capture_output=True, text=True, timeout=t + 60)
        return r.returncode, r.stdout + r.stderr

    def key(self, k):
        self.ctl('key', k, t=120)

    def shot(self):
        self.ctl('screenshot', self.b + '/upkrun.png')
        p = os.path.join(EMU, self.b, 'upkrun.png')
        im = Image.open(p).convert('RGB')
        os.remove(p)
        return im

    def log(self):
        return os.path.join(EMU, self.b, 'console.log')

    def log_size(self):
        try:
            return os.path.getsize(self.log())
        except OSError:
            return 0

    def wait_log(self, pat, off, t):
        t0 = time.time()
        while time.time() - t0 < t:
            with open(self.log(), 'rb') as f:
                f.seek(off)
                if re.search(pat.encode(), f.read()):
                    return True
            time.sleep(2)
        return False


def fat_offset(img):
    """the FAT file system's offset in the stick image"""
    with open(img, 'rb') as f:
        s = f.read(512)
    if s[0] in (0xeb, 0xe9):
        return 0
    return int.from_bytes(s[454:458], 'little') * 512


def put_file(e, upk):
    """the stick holds UPK as its only .upk; returns the number of folders in
    its top folder (the file list shows them before the files)"""
    m = '%s@@%d' % (e.img, fat_offset(e.img))
    e.ctl('usb-unplug')
    time.sleep(3)
    try:
        d = subprocess.run(['mdir', '-b', '-i', m, '::/'], capture_output=True, text=True).stdout
        for f in d.split('\n'):
            if f.lower().endswith('.upk'):
                subprocess.run(['mdel', '-i', m, f], check=True)
        subprocess.run(['mcopy', '-o', '-i', m, upk, '::/'], check=True)
        d = subprocess.run(['mdir', '-i', m, '::/'], capture_output=True, text=True).stdout
    finally:
        e.ctl('usb-plug')
    time.sleep(8)
    return d.count('<DIR>')


ROWS = [131, 162, 192, 222, 252, 282, 312]          # "..", then the entries


def state(im):
    """(the file list is open, the selected row, 'Start update' shown, a sub folder is open)"""
    title = im.getpixel((550, 100))
    is_list = title[2] > 200 and title[0] < 80 and title[1] < 80   # blue title bar
    sel = None
    for i, y in enumerate(ROWS):
        r, g, b = im.getpixel((153, y))
        if g > 140 and r < 90 and b < 120:                          # green: selected
            sel = i
    start = any(p[2] > 200 and p[1] > 200 and p[0] < 80
                for p in (im.getpixel((x, y)) for x in range(675, 790) for y in range(236, 254)))
    sub = any(p[0] > 200 and p[1] > 200 and p[2] > 200
              for p in (im.getpixel((x, y)) for x in range(262, 420) for y in range(92, 109)))
    return is_list, sel, start, sub


def start_update(e, ndirs):
    want = 1 + ndirs                                  # the row of the first file
    e.key('menu wait800 menu wait800')
    for f in ('f5', 'f3', 'f5', 'f3'):                # Update: 5th since dsomod 0.12.2, else 3rd
        e.key('utility wait2500 %s wait2500 f1 wait4000' % f)
        if state(e.shot())[0]:
            break
        e.key('menu wait800 menu wait800')
    else:
        return 'the file list did not open (or a theme is on: this script knows the stock colours)'
    for _ in range(16):
        lst, sel, start, sub = state(e.shot())
        if not lst:
            return 'the file list closed'
        if sel is None:
            return 'no selected row'
        if sub:
            e.key('multi.push wait3000' if sel == 0 else 'multi+ wait1500')
            continue
        if sel == want:
            break
        e.key('multi- wait1500' if sel < want else 'multi+ wait1500')
    else:
        return 'could not select row %d' % want
    e.key('multi.push wait3000')
    for _ in range(3):
        if state(e.shot())[2]:
            break
        e.key('f3 wait2500')
    else:
        return "no 'Start update' after the file was selected"
    # phoenix hides the side menu after a while, and then the first F3 only
    # shows it again; the update has started when phoenix lists the package. A
    # short list stays in phoenix's output buffer: then the script's first line
    # tells it (dsomod's packages write to the kernel log)
    for k in ('f3', 'f3 wait1200 f3', 'f3 wait1200 f3'):
        off = e.log_size()
        e.key(k)
        if e.wait_log(r'package/|\] dsomod-(?!boot)[a-z]+: ', off, 150):   # (60 s is too short on a busy PC)
            return None
    return 'the update did not start'


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('-i', type=int, default=int(os.environ.get('INSTANCE', '1')), help='emulator instance')
    ap.add_argument('upk')
    ap.add_argument('--wait', help='a console line to wait for after the start')
    ap.add_argument('--time', type=int, default=900)
    a = ap.parse_args()
    e = Emu(a.i)
    if not os.path.isfile(e.img):
        print('no stick image %s (start the emulator with USB=1)' % e.img)
        return 1
    if shutil.which('mcopy') is None:
        print('mtools is missing')
        return 1
    nd = put_file(e, os.path.realpath(a.upk))
    off = e.log_size()
    err = start_update(e, nd)
    if err:
        print('upkrun: %s' % err)
        return 1
    print('upkrun: %s started' % os.path.basename(a.upk))
    if a.wait:
        if not e.wait_log(a.wait, off, a.time):
            print('upkrun: no "%s" within %d s' % (a.wait, a.time))
            return 1
        print('upkrun: seen "%s"' % a.wait)
    return 0


if __name__ == '__main__':
    sys.exit(main())
