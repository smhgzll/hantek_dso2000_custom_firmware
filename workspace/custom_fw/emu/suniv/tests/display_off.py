#!/usr/bin/env python3
"""The scope's display switched off (docs/DISPLAY_OFF.md), with the front panel's
keys in the emulator:

  1. "dsomod display off", then a key: it is on again, and the key did nothing
  2. Display held for 2.5 s: off; the next key: on
  3. the same in the dsomod menu, where phoenix does not run (input.c)

  podman exec dsomod-suniv python3 suniv/tests/display_off.py
"""
import sys
import time

import native_menu as N                     # noqa: E402
from native_menu import check, key, log, sh


def status(c):
    out = sh(c, 'dsomod display status')
    return 'off' if 'off' in out.split() else 'on' if 'on' in out.split() else out


def main():
    c = N.S.Console()
    N.S.login(c)
    had = 'NATIVE_MENU_DEBUG=1' in sh(c, 'cat /etc/dsomod/dsomod.conf')
    if not had:                             # so that the log says when Utility is built
        sh(c, 'echo NATIVE_MENU_DEBUG=1 >> /etc/dsomod/dsomod.conf')
    try:
        N.restart_phoenix(c)
        run(c)
    finally:
        sh(c, 'dsomod display on')
        if not had:
            sh(c, 'sed -i "/^NATIVE_MENU_DEBUG=1$/d" /etc/dsomod/dsomod.conf')
            sh(c, 'dsomod phoenix-restart')
    print('%d check(s) failed' % len(N.FAILS) if N.FAILS else 'all checks passed')
    return len(N.FAILS)


def wait_on(c, timeout=15):
    """the display is on again: a busy PC emulates slowly, and a key pressed before the last one was read counts as
    the same press"""
    t0 = time.time()
    while time.time() - t0 < timeout:
        if status(c) == 'on':
            time.sleep(1)
            return True
        time.sleep(0.3)
    return False


def run(c):
    sh(c, 'dsomod display on')
    check('on at the start', status(c) == 'on')

    key('menu wait1500 display wait2000')      # another menu than Utility, so that its key builds it
    sh(c, 'dsomod display off')
    check('dsomod display off', status(c) == 'off')
    n = log(c).count('utility_menu.xml')
    key('utility wait2500')
    check('a key switches it on', wait_on(c))
    check('and does nothing else', log(c).count('utility_menu.xml') == n)
    time.sleep(1)
    key('utility wait2500')
    check('the next one is a key again', log(c).count('utility_menu.xml') > n)

    key('display:2500 wait500')
    check('Display held for 2.5 s', status(c) == 'off')
    key('multi+ wait500')
    check('a knob switches it on', wait_on(c))
    time.sleep(1)
    key('display wait1500')
    check('Display pressed shortly leaves it on', status(c) == 'on')
    key('menu wait1000')

    sh(c, 'touch /tmp/dsomod_menu_request')
    t0 = time.time()
    while time.time() - t0 < 30 and 'phoenix' in sh(c, 'pidof phoenix >/dev/null && echo phoenix'):
        time.sleep(1)
    time.sleep(4)
    key('display:2500 wait500')
    check('the dsomod menu: Display held', status(c) == 'off')
    key('menu wait500')                     # Back: it would leave the menu
    check('a key switches it on', wait_on(c))
    check('and the menu is still there', 'menu' in sh(c, 'ps w | grep "[d]somod menu"'))
    key('menu wait1000')
    t0 = time.time()
    while time.time() - t0 < 60 and 'yes' not in sh(c, 'pidof phoenix >/dev/null && echo yes'):
        time.sleep(2)
    check('phoenix runs again', 'yes' in sh(c, 'pidof phoenix >/dev/null && echo yes'))


if __name__ == '__main__':
    sys.exit(main())
