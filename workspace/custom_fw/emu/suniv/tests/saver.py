#!/usr/bin/env python3
"""The screen savers (docs/SCREENSAVER.md), with the front panel's keys in the
emulator:

  1. when one may come: a signal (also one that is far too fast for the time
     base, and with no measurement on the screen), a channel that is on, a trigger that is waited
     for, another screen of dsomod, the display off
  2. it comes by itself a minute after the last key, and not before
  3. V0 changes it; a key, a knob and "dsomod saver off" close it, the key does
     nothing else, and no setting of the scope is another one afterwards
  4. another screen of dsomod closes it; when its process is killed phoenix has
     its screen back
  5. Utility > System > Screen Saver: its items, Show Now

  podman exec dsomod-suniv python3 -u suniv/tests/saver.py

About five minutes. Needs no network: the weather is switched off for the test.
"""
import re
import sys
import time

import native_menu as N                     # noqa: E402
from native_menu import check, key, log, sh

CONF = '/etc/dsomod/saver.conf'
ASK = ['CHANnel%d:%s' % (c, q) for c in (1, 2) for q in ('DISPlay', 'SCALe', 'OFFSet', 'COUPling')] + \
      ['TIMebase:SCALe', 'TIMebase:POSition', 'TRIGger:SWEep', 'ACQuire:TYPE']


def is_open(c):
    return '"open":1' in sh(c, 'dsomod saver status')


def wait_open(c, want, timeout):
    t0 = time.time()
    while time.time() - t0 < timeout:
        if is_open(c) == want:
            return round(time.time() - t0, 1)
        time.sleep(0.5)
    return None


def face(c):
    m = re.search(r'"saver":"(\w+)"', sh(c, 'dsomod saver status'))
    return m.group(1) if m else '?'


def why(c):
    """what "dsomod saver auto" says; it is closed again if it came"""
    sh(c, ': > /tmp/dsomod-saver.log; { dsomod saver auto > /dev/null 2>&1 & }; sleep 1')
    t0 = time.time()
    while time.time() - t0 < 12:
        m = re.search(r'^auto: ([^\r\n]+)', sh(c, 'cat /tmp/dsomod-saver.log'), re.M)
        if m:
            break
        time.sleep(0.5)
    else:
        return '(no answer)'
    if m.group(1) == 'it comes':
        wait_open(c, True, 15)
        sh(c, 'dsomod saver off')
        time.sleep(1.5)
    return m.group(1).strip()


def scpi(c, *cmds):
    for s in cmds:
        sh(c, "dsomod scpi '%s'" % s)
    time.sleep(1)


def settings(c):
    return re.findall(r'^=(.*?)\r?$', sh(c, 'for q in %s; do echo "=$(dsomod scpi ":$q?")"; done' % ' '.join(ASK)), re.M)


def main():
    c = N.S.Console()
    N.S.login(c)
    had = 'NATIVE_MENU_DEBUG=1' in sh(c, 'cat /etc/dsomod/dsomod.conf')
    sh(c, 'cp %s /tmp/saver.conf.was 2>/dev/null; touch /tmp/dsomod-saver.debug' % CONF)
    probe = []
    if not had:
        sh(c, 'echo NATIVE_MENU_DEBUG=1 >> /etc/dsomod/dsomod.conf')
    try:
        for k, v in (('after', '0'), ('weather', 'off'), ('saver', 'flip'), ('when', 'signal')):
            sh(c, 'dsomod saver set %s %s' % (k, v))
        N.restart_phoenix(c)
        # on a loaded computer phoenix takes a while until it answers; a setting sent before that is lost
        for _ in range(40):
            if re.search(r'^=[01]\r?$', sh(c, 'echo "=$(dsomod scpi ":CHANnel2:DISPlay?" 2>/dev/null)"'), re.M):
                break
            time.sleep(1.5)
        probe = re.findall(r'^=(.*?)\r?$', sh(c, 'echo "=$(dsomod scpi ":CHANnel1:PROBe?")"'), re.M)
        run(c)
    finally:
        sh(c, 'dsomod saver off; dsomod display on; [ -e /tmp/saver.conf.was ] && mv /tmp/saver.conf.was %s; true' % CONF)
        scpi(c, ':CHANnel1:DISPlay ON', ':CHANnel1:PROBe %s' % (probe or ['1'])[0], ':CHANnel1:SCALe 1', ':TRIGger:SWEep AUTO')
        if not had:
            sh(c, 'sed -i "/^NATIVE_MENU_DEBUG=1$/d" /etc/dsomod/dsomod.conf')
            sh(c, 'dsomod phoenix-restart')
    print('%d check(s) failed' % len(N.FAILS) if N.FAILS else 'all checks passed')
    return len(N.FAILS)


def run(c):
    # 1. the rules
    sh(c, 'dsomod saver set after 60')
    scpi(c, ':CHANnel2:DISPlay OFF', ':CHANnel1:DISPlay ON', ':CHANnel1:PROBe 1', ':CHANnel1:SCALe 1', ':TRIGger:SWEep AUTO', ':RUN')
    # it judges by the measurements, which Default Setup switches off, and at a fast time base only the trigger's place is seen
    meas = 'ON' in sh(c, 'dsomod scpi ":MEASure:ENABle?"')
    scpi(c, ':MEASure:ENABle ON', ':TIMebase:POSition 0')
    # and a signal that is not flat at 500 ns/div: the generator, which is on CH1 here. Off, CH1 has the emulator's own 1 kHz
    dds = re.findall(r'^=(.*?)\r?$', sh(c, 'for q in SWITch FREQ AMP; do echo "=$(dsomod scpi ":DDS:$q?")"; done'), re.M)
    scpi(c, ':DDS:FREQ 10000000', ':DDS:AMP 3', ':DDS:SWITch ON')
    time.sleep(2)
    w = why(c)
    check('No Signal: not with a signal', w == 'CH1 has a signal', w)
    # too slow a time base for the signal: each record is nearly flat, at another height
    was = sh(c, 'dsomod scpi ":TIMebase:SCALe?"')
    was = (re.findall(r'(\d\.\d+e[-+]\d+)', was) or ['5e-4'])[-1]
    for s in ('5e-7', '5e-4', '5e-3'):
        scpi(c, ':TIMebase:SCALe ' + s)
        time.sleep(1)
        w = why(c)
        check('No Signal: not with a signal at %s s/div' % s, w == 'CH1 has a signal', w)
    scpi(c, ':TIMebase:SCALe ' + was)
    scpi(c, ':CHANnel1:SCALe 10')
    time.sleep(2)
    w = why(c)
    check('No Signal: comes with less than half a division', w == 'it comes', w)
    if not meas:
        scpi(c, ':MEASure:ENABle OFF')
    if len(dds) == 3:
        scpi(c, ':DDS:FREQ ' + dds[1], ':DDS:AMP ' + dds[2], ':DDS:SWITch ' + dds[0])
    sh(c, 'dsomod saver set when channels')
    w = why(c)
    check('Channels Off: not while one is on', w == 'a channel is on', w)
    scpi(c, ':CHANnel1:DISPlay OFF')
    w = why(c)
    check('Channels Off: comes when both are off', w == 'it comes', w)
    sh(c, 'dsomod saver set when always')
    scpi(c, ':CHANnel1:DISPlay ON', ':CHANnel1:SCALe 1', ':TRIGger:SWEep NORMal')
    w = why(c)
    check('Always: not while it waits for a trigger', w == 'it waits for a trigger', w)
    scpi(c, ':TRIGger:SWEep AUTO')
    sh(c, 'dsomod display off')
    w = why(c)
    check('Always: not while the display is off', w == 'the display is off', w)
    sh(c, 'dsomod display on')
    w = why(c)
    check('Always: comes with a signal', w == 'it comes', w)

    # 2. by itself
    before = settings(c)
    check('the settings can be read', len(before) == len(ASK) and all(before), str(before))
    sh(c, 'dsomod saver set after 1')
    time.sleep(6)                           # the watcher reads the setting every 5 s
    key('menu wait300')
    t = wait_open(c, True, 100)
    check('comes by itself after a minute', t is not None and 50 <= t <= 85, '%s s' % t)

    # a key while the first picture is drawn, which takes a second or more: the saver does not come
    sh(c, 'dsomod saver off')
    time.sleep(1)
    key('menu wait300')
    t0 = time.time()
    while time.time() - t0 < 100 and 'yes' not in sh(c, '[ -s /tmp/dsomod-saver.lock ] && echo yes', 5):
        time.sleep(0.1)
    key('menu wait100')
    late = is_open(c)
    time.sleep(8)
    check('a key while it gets ready: it does not come', not is_open(c), 'it was on already: no check' if late else '')
    # and one while it looks whether there is a signal, before that
    sh(c, 'dsomod saver set when signal')
    was = re.findall(r'^=(.*?)\r?$', sh(c, 'for q in CHANnel1:DISPlay CHANnel1:SCALe MEASure:ENABle; do echo "=$(dsomod scpi ":$q?")"; done'), re.M)
    scpi(c, ':CHANnel1:DISPlay ON', ':CHANnel1:SCALe 10', ':MEASure:ENABle ON')
    sh(c, 'rm -f /tmp/dsomod-saver.key')
    key('menu wait300')
    t0 = time.time()
    while time.time() - t0 < 100 and 'yes' not in sh(c, 'ps w | grep -q "saver aut[o]" && echo yes', 5):
        time.sleep(0.1)
    key('menu wait100')
    late = is_open(c)
    time.sleep(8)
    noted = 'yes' in sh(c, '[ -s /tmp/dsomod-saver.key ] && echo yes', 5)
    check('a key while it looks for a signal: it does not come', noted and not is_open(c), 'it was on already: no check' if late else 'noted %s' % noted)
    if len(was) == 3:
        scpi(c, ':MEASure:ENABle ' + was[2], ':CHANnel1:SCALe ' + was[1], ':CHANnel1:DISPlay ' + was[0])
    sh(c, 'dsomod saver set when always')
    sh(c, 'dsomod saver show')
    wait_open(c, True, 15)

    # 3. V0, keys, a knob
    sh(c, 'dsomod saver set after 0')
    time.sleep(2)
    key('multi+ wait500')
    time.sleep(8)
    check('V0: the next one', is_open(c) and face(c) == 'dial', face(c))
    key('multi- wait500')
    time.sleep(8)
    check('V0 back: the one before', is_open(c) and face(c) == 'flip', face(c))
    n = log(c).count('utility_menu.xml')
    key('utility wait500')
    check('a key closes it', wait_open(c, False, 6) is not None)
    time.sleep(2)
    check('and does nothing else', log(c).count('utility_menu.xml') == n)
    check('phoenix runs', sh(c, 'pidof phoenix').strip() != '')
    for way, does in (('a knob', lambda: key('ch1scale+ wait500')), ('dsomod saver off', lambda: sh(c, 'dsomod saver off')),
                      ('the spectrum', lambda: sh(c, 'dsomod spectrum on'))):
        sh(c, 'dsomod saver show')
        if wait_open(c, True, 15) is None:
            check('%s closes it' % way, False, 'it did not open')
            continue
        time.sleep(6)
        does()
        check('%s closes it' % way, wait_open(c, False, 8) is not None)
        time.sleep(2)
    sh(c, 'dsomod saver set after 60')
    w = why(c)
    sh(c, 'dsomod saver set after 0')
    check('not over another screen of dsomod', 'pectrum' in w, w)
    sh(c, 'dsomod spectrum off')
    time.sleep(3)

    # 4. its process dies
    sh(c, 'dsomod saver show')
    wait_open(c, True, 15)
    time.sleep(5)
    sh(c, 'kill -9 $(cat /tmp/dsomod-saver.lock)')
    time.sleep(3)
    check('killed: the shared memory is gone', 'gone' in sh(c, '[ -e /tmp/dsomod-spec.shm ] || echo gone'))
    n = log(c).count('utility_menu.xml')
    key('menu wait1500 display wait1500 utility wait2500')
    check('killed: phoenix has its keys', log(c).count('utility_menu.xml') > n)
    after = settings(c)
    check('the settings are the same as before', after == before, ' '.join('%s:%s->%s' % x for x in zip(ASK, before, after) if x[1] != x[2]))

    # 5. the menu
    util, items = N.menu_items(c, 'utility_menu.xml'), N.menu_items(c, 'system')
    mine = N.menu_items(c, 'saver')
    m = re.search(r'menu file \S*utility_menu.xml\n\s+(\d+) items', log(c))
    names, own = [t for t, _ in items], [t for t, _ in mine]
    if not m or 'Screen Saver' not in names:
        check('Utility > System has Screen Saver', False, ', '.join(names))
        return
    pos = 3 + [t for t, _ in util].index('System')
    n = log(c).count('saver: open')
    ok = N.press_system(c, 1 + names.index('Screen Saver'), len(items) + 1, pos, int(m.group(1)))
    check('Utility > System > Screen Saver opens', ok and N.wait_for(c, lambda lg: lg.count('saver: open') > n, 5))
    time.sleep(1)
    key('f1 wait1000 multi+ wait300 multi.push wait2000')      # a list: V0 turns through it, V0 pushed takes it
    conf = re.findall(r'^AFTER=(\d+)', sh(c, 'grep ^AFTER= %s' % CONF), re.M)
    check('Start After: another time out of the list', conf and conf[0] in ('1', '2', '5', '10', '15', '30', '60'), str(conf))
    sh(c, 'dsomod saver set after 0')
    time.sleep(6)
    key('f%d wait1000' % (1 + own.index('Show Now')))
    check('Show Now', wait_open(c, True, 15) is not None)
    time.sleep(5)
    key('menu wait500')
    check('a key closes it', wait_open(c, False, 6) is not None)


if __name__ == '__main__':
    sys.exit(main())
