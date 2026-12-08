#!/usr/bin/env python3
"""USB keyboard and mouse for the suniv guest, through QMP (run in the
container, cwd emu/; the emulator started with USB=1 USBNET=1, so that the
hub exists; QEMU built with CONFIG_USB_HID, see apply-overlay.sh):
  usbinput.py add            usb-kbd on hub port 1.3, usb-mouse on 1.4
  usbinput.py del            unplug both
  usbinput.py key QCODE [ms] press and release (ms held, default 80), e.g. esc, f6, u
  usbinput.py wheel up|down [n]
  usbinput.py click left|right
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


a = sys.argv[1:]
if a[0] == 'add':
    print(qmp([('device_add', {'driver': 'usb-kbd', 'id': 'ukbd', 'port': '1.3'}),
               ('device_add', {'driver': 'usb-mouse', 'id': 'umouse', 'port': '1.4'})]))
elif a[0] == 'del':
    print(qmp([('device_del', {'id': 'ukbd'}), ('device_del', {'id': 'umouse'})]))
elif a[0] == 'key':
    k = {'type': 'qcode', 'data': a[1]}
    ev('ukbd', [{'type': 'key', 'data': {'down': True, 'key': k}}])
    time.sleep((int(a[2]) if len(a) > 2 else 80) / 1000)
    print(ev('ukbd', [{'type': 'key', 'data': {'down': False, 'key': k}}]))
elif a[0] == 'wheel':
    for _ in range(int(a[2]) if len(a) > 2 else 1):
        b = 'wheel-' + a[1]
        ev('umouse', [{'type': 'btn', 'data': {'down': True, 'button': b}}])
        ev('umouse', [{'type': 'btn', 'data': {'down': False, 'button': b}}])
        time.sleep(0.3)
    print('ok')
elif a[0] == 'net-off':
    print(qmp([('device_del', {'id': 'usbnet0'})]))
elif a[0] == 'net-on':
    print(qmp([('device_add', {'driver': 'usb-net', 'netdev': 'usbnet', 'id': 'usbnet0', 'port': '1.2'})]))
elif a[0] == 'click':
    ev('umouse', [{'type': 'btn', 'data': {'down': True, 'button': a[1]}}])
    time.sleep(0.08)
    print(ev('umouse', [{'type': 'btn', 'data': {'down': False, 'button': a[1]}}]))
