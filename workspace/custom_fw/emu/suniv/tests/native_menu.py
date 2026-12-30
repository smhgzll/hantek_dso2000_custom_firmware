#!/usr/bin/env python3
"""Regression test: dsomod's items in phoenix's own side menus
(nograb.so, src/dsomod/menuext.c; docs/NATIVE_UI_INTEGRATION.md).

Needs a headless suniv emulator (suniv/run.sh --headless) whose NAND has the
dsomod install (60-dsomod; 70-network and the network kernel for the network
checks). Run inside the container, from custom_fw/emu:

  podman exec dsomod-suniv python3 suniv/tests/native_menu.py

What it does, through the emulated front panel only:
  1. restarts phoenix with NATIVE_MENU_DEBUG=1 and checks that the items were
     loaded and that Utility got its two, Apps and System
  2. presses each button of Utility > System except "dsomod Menu" (that one
     stops phoenix): the command must run (exit 0 in the log)
  3. Network Off/On: network.conf ENABLED must follow, and is put back
  4. phoenix's own Pass/Fail sub-menu must still open
  5. NATIVE_MENU=0: the Utility menu must stay stock
The Apps menu has its own test, apps_menu.py; all_menus.py goes through every other menu. Settings are put back at the end. Exit status: number of failed checks.
"""
import os, re, sys, time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
import sunivctl as S   # noqa: E402

PER_PAGE = 5            # side menu buttons F1..F5
LOG = '/tmp/dsomod-menuext/log'
HOST = 'dmm_menu.xml'   # menuext.c HOSTS[0]: what System is built in place of
FAILS = []


def key(names):
    S.qmp('qom-set', path='/machine/keypad', property='key', value=names)
    t0 = time.time()
    while S.qmp('qom-get', path='/machine/keypad', property='busy').get('return') \
            and time.time() - t0 < 60:
        time.sleep(0.2)


def check(name, ok, detail=''):
    print('%s  %s%s' % ('PASS' if ok else 'FAIL', name, ('  (%s)' % detail) if detail else ''))
    if not ok:
        FAILS.append(name)


def sh(c, cmd, timeout=60):
    rc, out = c.sh(cmd, timeout)
    return out


def log(c):
    return sh(c, 'cat %s 2>/dev/null' % LOG)


def restart_phoenix(c):
    sh(c, ': > %s 2>/dev/null; dsomod phoenix-restart' % LOG)
    # phoenix needs ~15 s before it takes keys; the shim logs when it loads
    t0 = time.time()
    while time.time() - t0 < 90:
        if 'item(s) loaded' in log(c) or 'left stock' in log(c):
            break
        time.sleep(2)
    time.sleep(25)                      # until phoenix reacts to keys


def menu_items(c, menu):
    """[(text, type)] of a menu's items, in load order"""
    out = sh(c, 'cat /usr/share/dsomod/menu.d/*.menu /etc/dsomod/menu.d/*.menu 2>/dev/null')
    items, cur = [], None
    for line in out.splitlines():
        line = line.strip()
        if line == 'item':
            if cur:
                items.append(cur)
            cur = {}
        elif cur is not None and '=' in line and not line.startswith('#'):
            k, v = line.split('=', 1)
            cur[k.strip()] = v.strip()
    if cur:
        items.append(cur)
    return [(i['text'], i.get('type', 'button')) for i in items
            if i.get('menu') == menu and 'feature' not in i]


def current_page(lg, built='utility_menu.xml'):
    """page shown after the last Utility (or System) build (the shim logs "page N" with
    NATIVE_MENU_DEBUG=1 after the page key and anolis_menu_turn_page_num;
    a fresh build starts on page 0)"""
    i = lg.rfind(built)
    pages = re.findall(r'^page (\d+)$', lg[i:] if i >= 0 else lg, re.M)
    return int(pages[-1]) if pages else 0


def open_utility(c):
    """Utility, built again (via Display). Keys pressed while a toast is
    shown may not rebuild it: phoenix then shows page 1 without the calls the
    shim logs, so a fresh "menu file" line is required."""
    for _ in range(3):
        n0 = log(c).count('utility_menu.xml')
        key('menu wait1500 display wait1500 utility wait2000')
        if log(c).count('utility_menu.xml') > n0:
            return True
        time.sleep(3)
    return False


def press_item(c, number, nitems, times=1, built='utility_menu.xml'):
    """rebuild Utility, go to the page of item `number`, press its button;
    returns False if the page could not be confirmed. With built=HOST the
    menu shown now (System) is the one whose item is pressed"""
    if built != HOST and not open_utility(c):
        return False
    npages = (nitems + PER_PAGE - 1) // PER_PAGE
    target, slot = (number - 1) // PER_PAGE, (number - 1) % PER_PAGE + 1
    steps = (target - current_page(log(c), built)) % npages
    if steps:
        key(' '.join(['page wait1500'] * steps))
    if current_page(log(c), built) != target:
        return False
    key(' '.join(['f%d wait1500' % slot] * times))
    return True


def press_system(c, number, nsys, sys_pos, nutil):
    """Utility > System, then its item `number`"""
    for _ in range(3):
        n0 = log(c).count('system: open')
        if press_item(c, sys_pos, nutil) and \
                wait_for(c, lambda lg: lg.count('system: open') > n0 and HOST in lg[lg.rfind('system: open'):], 5):
            time.sleep(1)
            return press_item(c, number, nsys, built=HOST)
    return False


def wait_for(c, cond, timeout):
    t0 = time.time()
    while time.time() - t0 < timeout:
        if cond(log(c)):
            return True
        time.sleep(0.5)
    return False


def press_until_run(c, fkey, runs, tries):
    """press `fkey` until the log shows one more Network run (each run logs
    "/ Network = v: exit n"); a key the emulated panel drops leaves no line
    (seen twice in a row under host load), so more presses are allowed; 10 s
    each, so a slow run is not taken for a dropped key. Returns the number of
    presses."""
    for i in range(1, tries + 1):
        key(fkey)
        if wait_for(c, lambda lg: lg.count('/ Network =') > runs, 10):
            time.sleep(1)                   # the command ends before the log line
            return i
    return tries


def main():
    c = S.Console()
    S.login(c)
    conf = sh(c, 'cat /etc/dsomod/dsomod.conf')
    added_debug = 'NATIVE_MENU_DEBUG=1' not in conf
    if added_debug:
        sh(c, 'echo NATIVE_MENU_DEBUG=1 >> /etc/dsomod/dsomod.conf')
    sh(c, 'sed -i "/^NATIVE_MENU=0$/d" /etc/dsomod/dsomod.conf')
    try:
        run(c)
    finally:
        if added_debug:
            sh(c, 'sed -i "/^NATIVE_MENU_DEBUG=1$/d" /etc/dsomod/dsomod.conf')
            sh(c, 'dsomod phoenix-restart')
    print('%d check(s) failed' % len(FAILS) if FAILS else 'all checks passed')
    return len(FAILS)


def run(c):
    restart_phoenix(c)
    util, items = menu_items(c, 'utility_menu.xml'), menu_items(c, 'system')
    lg = log(c)
    m = re.search(r'(\d+) item\(s\) loaded', lg)
    check('items loaded', m and int(m.group(1)) >= len(items) > 0, m.group(0) if m else lg[-200:])
    names = [t for t, _ in util]
    check('Utility gets a page or less', 'System' in names and len(names) <= 2, ', '.join(names))
    if 'System' not in names:
        return

    key('menu wait1500 display wait1500 utility wait2000')
    lg = log(c)
    m = re.search(r'menu file \S*utility_menu.xml\n\s+(\d+) items, (\d+) of dsomod', lg)
    check('Utility menu extended', bool(m) and 'inactive' not in lg, m.group(0).strip() if m else lg[-300:])
    if not m:
        return
    nitems, first = int(m.group(1)), 3          # "after = 2": behind phoenix's second item
    check('8 of phoenix\'s and 2 of dsomod\'s', (nitems, m.group(2)) == (10, '2'), m.group(0).splitlines()[-1].strip())

    sys_pos, nsys = first + names.index('System'), len(items) + 1      # + Return
    for n, (text, typ) in enumerate(items, 1):
        if text in ('dsomod Menu', 'Boot Menu') or typ != 'button':
            continue                        # these stop phoenix
        before = log(c).count('/ %s:' % text)
        if not press_system(c, n, nsys, sys_pos, nitems):
            check('button "%s": page found' % text, False)
            continue
        time.sleep(1)
        lg = log(c)
        # Adapter Report writes to the USB stick; without one it says so and ends with 1
        rc = 1 if text == 'Adapter Report' and 'yes' not in sh(c, "grep -q ' /mnt/udisk ' /proc/mounts && echo yes") else 0
        ok = lg.count('/ %s: exit %d' % (text, rc)) > 0 and lg.count('/ %s:' % text) > before
        check('button "%s" runs its command' % text, ok, lg.strip().splitlines()[-1])
        if text == 'Display Off':           # dark.h: the next key switches it on and does nothing else
            check('the display is off', 'off' in sh(c, 'dsomod display status').split())
            key('menu wait1000')
            check('a key switches it on', 'on' in sh(c, 'dsomod display status').split())
        time.sleep(6)                       # until its toast is gone (2.5 to 5 s)

    names = [t for t, _ in items]
    has_conf = 'ENABLED' in sh(c, 'cat /etc/dsomod/network.conf 2>/dev/null')
    if 'Network' in names and has_conf:
        n = 1 + names.index('Network')
        fkey = 'f%d wait500' % ((n - 1) % PER_PAGE + 1)
        def enabled():
            # the line only: the console's echo of a wrapped command line can
            # end up in the output
            m = re.search(r'^ENABLED=[01]$', sh(c, 'grep ^ENABLED= /etc/dsomod/network.conf'), re.M)
            return m.group(0) if m else 'ENABLED=1'
        was = enabled()
        # a press on a choice that is not selected only selects it (as with
        # phoenix's own); the next press changes it
        runs = log(c).count('/ Network =')
        if not press_system(c, n, nsys, sys_pos, nitems):
            check('Network choice: page found', False)
            return
        if wait_for(c, lambda lg: lg.count('/ Network =') > runs, 3):
            presses = 1                             # it was selected already
            time.sleep(1)
        else:
            presses = 1 + press_until_run(c, fkey, runs, 3)
        now = enabled()
        check('Network choice switches the setting', now != was,
              '%s -> %s, %d press(es)' % (was, now, presses))
        presses = press_until_run(c, fkey, log(c).count('/ Network ='), 3)  # still selected
        back = enabled()
        check('Network choice switches back', back == was, '%s, %d press(es)' % (back, presses))
        if back != was:                              # put the setting back
            sh(c, 'dsomod native network %s' % was.split('=')[1])
    else:
        print('SKIP  Network choice (70-network or its settings missing)')

    # phoenix's own sub-menu (its item 4, behind Apps and System) through dsomod's dispatcher
    time.sleep(8)                           # until Network's toast is gone: it takes the next key
    sh(c, "dsomod scpi ':TIMebase:SCALe 0.0005'")       # phoenix greys Pass/Fail out at 100 ms/div and slower
    time.sleep(2)
    sh(c, ': > %s' % LOG)
    press_item(c, 4 + len(util), nitems)
    time.sleep(1)
    check('phoenix Pass/Fail sub-menu still opens', 'pass_fail_menu.xml' in log(c), log(c).strip()[-120:])
    key('menu wait1000')

    # kill switch
    sh(c, 'echo NATIVE_MENU=0 >> /etc/dsomod/dsomod.conf')
    restart_phoenix(c)
    key('menu wait1500 display wait1500 utility wait2000')
    lg = log(c)
    check('NATIVE_MENU=0 leaves the menus stock', 'left stock' in lg and "of dsomod's" not in lg,
          lg.strip()[-120:])
    sh(c, 'sed -i "/^NATIVE_MENU=0$/d" /etc/dsomod/dsomod.conf')
    restart_phoenix(c)


if __name__ == '__main__':
    sys.exit(main())
