#!/usr/bin/env python3
"""USB keyboard and mouse for the suniv guest, through QMP (run in the
container, cwd emu/; the emulator started with USB=1 USBNET=1, so that the
hub exists; QEMU built with CONFIG_USB_HID, see apply-overlay.sh):
  usbinput.py add            usb-kbd on hub port 1.3, usb-mouse on 1.4
  usbinput.py del            unplug both
  usbinput.py key QCODE [ms] press and release (ms held, default 80), e.g. esc, f6, u
  usbinput.py wheel up|down [n]
  usbinput.py click [left|right]
  usbinput.py mouse|tablet   only a usb-mouse, or a usb-tablet (it says where the pointer is), on 1.4
  usbinput.py move DX DY     counts of the mouse
  usbinput.py to X Y         the tablet's place, in pixels of the LCD
  usbinput.py down|up left|right
  usbinput.py do 'STEP;STEP' several of the above in one go, and 'wait MS'
  usbinput.py net-off|net-on unplug / plug the USB network adapter (hub port 1.2):
                             the controller has too few endpoints for stick,
                             adapter, keyboard and mouse together
"""
import json, os, socket, sys, time

B = os.environ.get('SUNIV_B', 'build/suniv')   # INSTANCE=2: build/suniv2


def qmp(calls):
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    s.connect(os.path.join(B, 'qmp.sock'))
    f = s.makefile('rw')
    f.readline()
    out = []
    for c, a in [('qmp_capabilities', None)] + calls:
        f.write(json.dumps({'execute': c, 'arguments': a} if a else {'execute': c}) + '\n')
        f.flush()
        while True:
            r = json.loads(f.readline())
            if 'return' in r or 'error' in r:
                out.append(r)
                break
    return out[1:]


def ev(dev, events):
    # no 'device': QEMU 11 crashes ("qemu-fixed-text-console.device not
    # found") when it is given on the headless suniv machine; the usb-kbd and
    # usb-mouse are the only handlers, so the events reach them anyway
    return qmp([('input-send-event', {'events': events})])


def btn(name, down):
    return ev('umouse', [{'type': 'btn', 'data': {'down': down, 'button': name}}])


def step(a):
    if a[0] == 'add':
        return qmp([('device_add', {'driver': 'usb-kbd', 'id': 'ukbd', 'port': '1.3'}),
                    ('device_add', {'driver': 'usb-mouse', 'id': 'umouse', 'port': '1.4'})])
    if a[0] in ('mouse', 'tablet'):
        return qmp([('device_add', {'driver': 'usb-' + a[0], 'id': 'umouse', 'port': '1.4'})])
    if a[0] == 'del':
        return qmp([('device_del', {'id': 'ukbd'}), ('device_del', {'id': 'umouse'})])
    if a[0] == 'key':
        k = {'type': 'qcode', 'data': a[1]}
        ev('ukbd', [{'type': 'key', 'data': {'down': True, 'key': k}}])
        time.sleep((int(a[2]) if len(a) > 2 else 80) / 1000)
        return ev('ukbd', [{'type': 'key', 'data': {'down': False, 'key': k}}])
    if a[0] == 'wheel':
        for _ in range(int(a[2]) if len(a) > 2 else 1):
            btn('wheel-' + a[1], True)
            btn('wheel-' + a[1], False)
            time.sleep(0.3)
        return 'ok'
    if a[0] == 'net-off':
        return qmp([('device_del', {'id': 'usbnet0'})])
    if a[0] == 'net-on':
        return qmp([('device_add', {'driver': 'usb-net', 'netdev': 'usbnet', 'id': 'usbnet0', 'port': '1.2'})])
    if a[0] == 'click':
        b = a[1] if len(a) > 1 else 'left'
        btn(b, True)
        time.sleep(0.08)
        return btn(b, False)
    if a[0] in ('down', 'up'):
        return btn(a[1], a[0] == 'down')
    if a[0] == 'move':
        return ev('umouse', [{'type': 'rel', 'data': {'axis': c, 'value': int(v)}} for c, v in zip('xy', a[1:])])
    if a[0] == 'to':
        return ev('umouse', [{'type': 'abs', 'data': {'axis': c, 'value': round((int(v) + 0.5) * 32767 / n)}}
                             for c, v, n in zip('xy', a[1:], (800, 480))])
    if a[0] == 'wait':
        time.sleep(int(a[1]) / 1000)
        return 'ok'
    sys.exit('unknown: ' + a[0])


a = sys.argv[1:]
for st in [x.split() for x in a[1].split(';') if x.strip()] if a[0] == 'do' else [a]:
    r = step(st)
print(r)
