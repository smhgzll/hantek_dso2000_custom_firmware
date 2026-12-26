#!/usr/bin/env python3
"""Regression test: the measurement logger with a USB stick (logger.c;
docs/LOGGER.md).
Needs a headless suniv emulator started with USB=1, whose NAND has the
dsomod install. Run inside the container, from custom_fw/emu:
  podman exec dsomod-suniv python3 suniv/tests/logger_usb.py
  (another instance: podman exec -e SUNIV_B=build/suniv3 dsomod-suniv3 ...)
What it does, through the console and the emulated USB port:
  1. CH1 Vpp on the screen (phoenix's :MEASure:CHANnel1:ITEM? VPP adds it),
     a row every second: a new dsomod_log_NNN.csv on the stick, its header
     names the measurement, the rows have a value per column and their
     seconds go up by about 1
  2. Logger off: the file holds the rows the logger counted
  3. CH2 Vpp added while it runs: it goes on in a new file with both columns
  4. rows every 60 s, the stick pulled: the logger stops within a few
     seconds with "USB stick removed" and the stick is unmounted; put back,
     it is mounted again
The test's files are removed from the stick and Log Every is put back; CH1
and CH2 Vpp stay on the screen. Exit status: the number of failed checks.
"""
import os, re, sys, time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
import sunivctl as S   # noqa: E402

FAILS = []
STATE = '/tmp/dsomod-logger.state'


def check(name, ok, detail=''):
    print('%s  %s%s' % ('PASS' if ok else 'FAIL', name, ('  (%s)' % detail) if detail else ''), flush=True)
    if not ok:
        FAILS.append(name)


def sh(c, cmd, timeout=60):
    rc, out = c.sh(cmd, timeout)
    return out.strip()


def state(c):
    st = {}
    for line in sh(c, 'cat %s 2>/dev/null' % STATE).split('\n'):
        k, _, v = line.partition('=')
        if k and not k.startswith('#'):
            st[k.strip()] = v.strip()
    return st


def wait_state(c, cond, timeout):
    t0 = time.time()
    while time.time() - t0 < timeout:
        st = state(c)
        if cond(st):
            return st
        time.sleep(1)
    return state(c)


def plug(on):
    try:
        with open(os.path.join(S.B, 'usbstick.port')) as f:
            port = f.read().strip() or '1'
    except OSError:
        port = '1'
    if on:
        return S.qmp('device_add', driver='usb-storage', drive='usbstick', id='usbstick0',
                     removable=True, port=port)
    return S.qmp('device_del', id='usbstick0')


def mounted(c):
    return 'yes' if ' /mnt/udisk ' in sh(c, 'cat /proc/mounts') else 'no'


def csv(c, name):
    lines = sh(c, 'cat /mnt/udisk/%s 2>/dev/null | tr -d "\\r"' % name).split('\n')
    # the console brings more than the file: the command's echo, wrapped, and what
    # phoenix writes there now and then ("trig_addr =0,end_addr =0, ...")
    lines = [l for l in lines if l and not l.startswith('trig_addr')]
    head = [i for i, l in enumerate(lines) if l.startswith('time,')]
    return lines[head[0]:] if head else []


def rows_ok(lines):
    """header + rows: each row has the header's number of fields, the seconds go up by about 1"""
    if len(lines) < 2:
        return False, 'no rows'
    n = len(lines[0].split(','))
    secs = []
    for l in lines[1:]:
        f = l.split(',')
        if len(f) != n:
            return False, 'a row with %d fields, the header has %d: %s' % (len(f), n, l)
        try:
            secs.append(float(f[1]))
        except ValueError:
            return False, 'seconds: %s' % f[1]
    d = [b - a for a, b in zip(secs, secs[1:])]
    if d and not all(0.5 <= x <= 3.0 for x in d):
        return False, 'steps %s' % d
    return True, '%d rows' % (len(lines) - 1)


def main():
    c = S.Console()
    S.login(c)
    if mounted(c) != 'yes':
        check('a USB stick is mounted at /mnt/udisk (start the emulator with USB=1)', False)
        return 1
    sh(c, 'dsomod logger stop >/dev/null 2>&1')
    every = re.search(r'every (\d+) s', sh(c, 'dsomod logger status'))
    every = every.group(1) if every else '1'
    before = set(sh(c, 'ls /mnt/udisk').split())
    sh(c, "dsomod scpi ':MEASure:CHANnel1:ITEM? VPP'", 30)

    # 1. rows every second
    sh(c, 'dsomod logger every 1')
    out = sh(c, 'dsomod logger start')
    check('logger starts', 'Logger on' in out, out)
    st = wait_state(c, lambda s: int(s.get('ROWS', '0') or 0) >= 6, 30)
    f1 = st.get('FILE', '')
    check('rows are written', int(st.get('ROWS', '0') or 0) >= 6, 'ROWS=%s FILE=%s' % (st.get('ROWS'), f1))
    check('a new file on the stick', bool(re.match(r'dsomod_log_\d{3}\.csv$', f1)) and f1 not in before, f1)
    lines = csv(c, f1)
    check('its header names CH1 PKPk', bool(lines) and 'CH1 PKPk (V)' in lines[0], lines[0] if lines else '')
    ok, why = rows_ok(lines)
    check('each row has every column, a second apart', ok, why)

    # 2. off
    out = sh(c, 'dsomod logger stop')
    st = state(c)
    lines = csv(c, f1)
    check('logger stops', st.get('RUNNING') == '0' and 'Logger off' in out, out)
    check('the file holds the rows it counted', len(lines) - 1 == int(st.get('ROWS', '-1') or -1),
          '%d rows in the file, ROWS=%s' % (len(lines) - 1, st.get('ROWS')))

    # 3. another measurement while it runs: a new file
    sh(c, 'dsomod logger start')
    st = wait_state(c, lambda s: int(s.get('ROWS', '0') or 0) >= 3, 20)
    f2 = st.get('FILE', '')
    sh(c, "dsomod scpi ':MEASure:CHANnel2:ITEM? VPP'", 30)
    st = wait_state(c, lambda s: s.get('FILE', '') not in ('', f2) and int(s.get('ROWS', '0') or 0) >= 3, 30)
    f3 = st.get('FILE', '')
    lines = csv(c, f3)
    check('a new file when the measurements change', f3 not in ('', f2, f1), '%s -> %s' % (f2, f3))
    check('with both columns', bool(lines) and 'CH1 PKPk (V)' in lines[0] and 'CH2 PKPk (V)' in lines[0],
          lines[0] if lines else '')
    ok, why = rows_ok(lines)
    check('its rows are whole', ok, why)
    sh(c, 'dsomod logger stop')

    # 4. the stick pulled
    sh(c, 'dsomod logger every 60')
    sh(c, 'dsomod logger start')
    st = wait_state(c, lambda s: s.get('FILE', ''), 20)
    f4 = st.get('FILE', '')
    check('logger runs, a row every 60 s', st.get('RUNNING') == '1' and f4 != '', 'FILE=%s' % f4)
    plug(False)
    t0 = time.time()
    st = wait_state(c, lambda s: s.get('RUNNING') == '0', 15)
    dt = time.time() - t0
    check('stops when the stick is pulled', st.get('RUNNING') == '0' and 'USB stick removed' in st.get('ERROR', ''),
          '%.0f s, ERROR=%s' % (dt, st.get('ERROR')))
    m = 'yes'
    for _ in range(15):
        m = mounted(c)
        if m == 'no':
            break
        time.sleep(1)
    check('the stick is unmounted', m == 'no')
    plug(True)
    for _ in range(30):
        m = mounted(c)
        if m == 'yes':
            break
        time.sleep(1)
    check('put back, it is mounted again', m == 'yes')

    # clean up
    for f in (f1, f2, f3, f4):
        if f and f not in before:
            sh(c, 'rm -f /mnt/udisk/%s' % f)
    sh(c, 'dsomod logger every %s; sync' % every)
    print('%d failed' % len(FAILS))
    return len(FAILS)


if __name__ == '__main__':
    sys.exit(main())
