#!/usr/bin/env python3
"""phoenix must live through messages that come while its menus are painted.

Presses System > Time Sync and System > Display Off in turn, each of which
shows a message, for a minute a round, and looks whether phoenix is still the
same process. With 0.18.0 it died in 3 of 3 rounds, after 13 to 120 s (with
the Stock theme: a NULL pointer in libanolis's text drawer at 0x23f44; the
reason is in src/dsomod/phook_ui.h).

  podman exec dsomod-suniv python3 -u suniv/tests/menu_stress.py [ROUNDS]

ROUNDS: 3 when not given. The emulator must be up, with phoenix running.
"""
import re
import sys
import time

import native_menu as N
from native_menu import key, sh

DEBUG = 'NATIVE_MENU_DEBUG=1'
CONF = '/etc/dsomod/dsomod.conf'


def pid(c):
    """phoenix's process number, '' while it is not running"""
    m = re.search(r'pid=(\d*)=', sh(c, 'echo "pid=$(pidof phoenix)="'))
    if not m:
        raise SystemExit('the console gave no answer to pidof')
    return m.group(1)


def one_round(c):
    """(items pressed, seconds until phoenix died or None)"""
    sh(c, 'rm -f /tmp/dsomod-safe-mode')
    N.restart_phoenix(c)
    first = pid(c)
    if not first:
        raise SystemExit('phoenix does not run')
    titles = [t for t, _ in N.menu_items(c, 'utility_menu.xml')]
    items = [t for t, _ in N.menu_items(c, 'system')]
    system = 3 + titles.index('System')         # phoenix's own three come first
    key('menu wait1500 display wait1500 utility wait2000')
    start, pressed = time.time(), 0
    while time.time() - start < 60:
        for what in ('Time Sync', 'Display Off'):
            N.press_system(c, 1 + items.index(what), len(items) + 1, system, 10)
            time.sleep(0.6)
            pressed += 1
            if what == 'Display Off':
                key('menu wait500')             # any key: the display is on again
            if pid(c) != first:
                return pressed, time.time() - start
    return pressed, None


def main():
    rounds = int(sys.argv[1]) if len(sys.argv) > 1 else 3
    c = N.S.Console()
    N.S.login(c)
    had = DEBUG in sh(c, 'cat ' + CONF)
    if not had:
        sh(c, 'echo %s >> %s' % (DEBUG, CONF))
    died = 0
    try:
        for r in range(rounds):
            n, t = one_round(c)
            died += t is not None
            print('round %d: %d items pressed, %s' % (
                r + 1, n, 'phoenix lived' if t is None else 'phoenix DIED after %.0f s' % t))
    finally:
        sh(c, 'dsomod display on')
        if not had:
            sh(c, 'sed -i "/^%s$/d" %s' % (DEBUG, CONF))
    print('FAIL' if died else 'all rounds passed')
    return 1 if died else 0


if __name__ == '__main__':
    sys.exit(main())
