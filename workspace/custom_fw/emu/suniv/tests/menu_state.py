#!/usr/bin/env python3
"""Regression test: dsomod's choice items in phoenix's menus follow their
state files while the menu is shown (nograb.so, src/dsomod/menuext.c;
docs/NATIVE_UI_INTEGRATION.md, "When a setting changes elsewhere").

Needs a headless suniv emulator (suniv/run.sh --headless) whose NAND has the
dsomod install (60-dsomod, 70-network with /etc/dsomod/network.conf). Run
inside the container, from custom_fw/emu:

  podman exec dsomod-suniv python3 suniv/tests/menu_state.py
  (another instance: podman exec -e SUNIV_B=build/suniv3 dsomod-suniv3 ...)

What it does, through the emulated front panel, the console and the shim's
log (NATIVE_MENU_DEBUG=1 logs "state: ITEM = CHOICE" when an item shown
follows its file):
  1. Utility > System shown: the console runs dsomod-net (not the menu's command),
     Network then shows Off, and On again
  2. Measure shown: the console sets Log Every, the item follows
  3. the scope stopped: Network follows as in 1, and "dsomod toast" posts a
     message that the shim takes (it logs nothing for it, and the toast is
     shown for about a second only, too short for a QMP screenshot; a copy
     of /dev/fb0 made in the guest right after showed it)
Every setting is put back. Exit status: the number of failed checks.
A nograb.so from before the items followed their files fails the "follows"
checks: that is what this test is for. Keys are held HOLD ms;
under heavy host load phoenix may still lose one, so re-run a check that
failed only by timing before believing it.
"""
import os, re, sys, time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
import sunivctl as S   # noqa: E402

LOG = '/tmp/dsomod-menuext/log'
HOLD = int(os.environ.get('KEY_HOLD', '300'))   # ms, 0 = the panel's default
FAILS = []


def key(names):
    """front panel keys, each held HOLD ms (the panel's own 100 ms press is
    lost now and then by phoenix when the host is busy)"""
    if HOLD:
        names = ' '.join(t if t.startswith('wait') or ':' in t or '*' in t or t[-1] in '+-'
                         else '%s:%d' % (t, HOLD) for t in names.split())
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


def wait_for(c, cond, timeout):
    t0 = time.time()
    while time.time() - t0 < timeout:
        lg = log(c)
        if cond(lg):
            return lg
        time.sleep(0.5)
    return None


def builds(lg, name):
    return lg.count('menu file res/menu/%s' % name)


def restart_phoenix(c):
    sh(c, ': > %s 2>/dev/null; dsomod phoenix-restart' % LOG)
    t0 = time.time()
    while time.time() - t0 < 90:
        if 'item(s) loaded' in log(c) or 'left stock' in log(c):
            break
        time.sleep(2)
    time.sleep(25)                      # until phoenix reacts to keys


def open_menu(c, keys, name):
    """press `keys` until `name` is built again; the log after that build"""
    for _ in range(5):
        n0 = builds(log(c), name)
        key(keys)
        lg = log(c)
        if builds(lg, name) > n0:
            return lg[lg.rfind('menu file res/menu/%s' % name):]
        time.sleep(2)
    return None


def shown(tail, text):
    """the choice an item showed when its menu was built (bind_items log)"""
    m = re.search(r'^\s+%s = (.+)$' % re.escape(text), tail or '', re.M)
    return m.group(1).strip() if m else None


def follows(c, cmd, text, want, timeout=6):
    """run `cmd` on the console; True when the log says the item shown now
    shows `want` (it follows its state file within about a second)"""
    n0 = log(c).count('state: %s = %s' % (text, want))
    sh(c, cmd)
    return wait_for(c, lambda l: l.count('state: %s = %s' % (text, want)) > n0, timeout) is not None


def running(c):
    """True / False from :RUNning? (ON / OFF), None if phoenix did not answer"""
    a = sh(c, 'dsomod scpi :RUNning?').strip().upper().split()
    a = a[-1] if a else ''
    return True if a in ('ON', '1', 'RUN') else False if a in ('OFF', '0', 'STOP') else None


def conf(c, path, k):
    m = re.search(r'^%s=(\S*)' % k, sh(c, 'cat %s 2>/dev/null' % path), re.M)
    return m.group(1) if m else ''


def network_case(c, label):
    """Utility > System shown, Network switched by dsomod-net on the console
    (System is the last item of Utility's page 2)"""
    tail = open_menu(c, 'menu wait1500 display wait1500 utility wait2500 page wait1500 f5 wait2500', 'dmm_menu.xml')
    was = shown(tail, 'Network')
    if was not in ('On', 'Off'):
        check('%s: System shows Network' % label, False, (tail or 'System not built')[:160])
        return
    other, back = ('disable', 'Off') if was == 'On' else ('enable', 'On')
    ok = follows(c, 'dsomod-net %s >/dev/null 2>&1' % other, 'Network', back)
    check('%s: Network follows dsomod-net %s' % (label, other), ok,
          'ENABLED=%s' % conf(c, '/etc/dsomod/network.conf', 'ENABLED'))
    ok = follows(c, 'dsomod-net %s >/dev/null 2>&1' % ('enable' if was == 'On' else 'disable'),
                 'Network', was)
    check('%s: Network follows it back' % label, ok,
          'ENABLED=%s' % conf(c, '/etc/dsomod/network.conf', 'ENABLED'))


def run(c):
    restart_phoenix(c)
    lg = log(c)
    check('menu items loaded', 'item(s) loaded' in lg, lg.strip()[-160:])

    # 1. Utility, a change that does not go through the menu or menu_sync()
    has_net = 'ENABLED' in sh(c, 'cat /etc/dsomod/network.conf 2>/dev/null') and \
        'dsomod-net' in sh(c, 'ls /usr/sbin/dsomod-net 2>/dev/null')
    if has_net:
        network_case(c, 'running')
    else:
        print('SKIP  Network (70-network or its settings missing)')

    # 2. Measure: Log Every, set on the console
    tail = open_menu(c, 'menu wait1500 measure wait2500', 'measure_all_menu.xml')
    was = shown(tail, 'Log Every')
    if was:
        old = conf(c, '/etc/dsomod/logger.conf', 'EVERY') or '1'
        new = '5' if old != '5' else '10'
        ok = follows(c, 'dsomod native logger-every %s >/dev/null' % new, 'Log Every', new + ' s')
        check('Log Every follows the console', ok, '%s -> %s' % (was, new + ' s'))
        ok = follows(c, 'dsomod native logger-every %s >/dev/null' % old, 'Log Every', was)
        check('Log Every follows it back', ok, was)
    else:
        check('Measure shows Log Every', False, (tail or 'Measure not built')[:160])

    # 3. the scope stopped: phoenix draws no frames
    was_running = running(c)
    for _ in range(3):
        if running(c) is False:
            break
        key('run wait2500')
    stopped = running(c) is False
    check('scope stopped', stopped, ':RUNning? %s' % sh(c, 'dsomod scpi :RUNning?').strip())
    if stopped:
        if has_net:
            network_case(c, 'stopped')
        out = sh(c, 'dsomod toast "menu_state test" >/dev/null; echo rc=$?; ls /tmp/dsomod-toast 2>/dev/null')
        posted = 'rc=0' in out
        check('dsomod toast posts the message', posted, out.strip().splitlines()[-1] if out.strip() else '')
        t0 = time.time()
        while posted and time.time() - t0 < 6 and 'dsomod-toast' in sh(c, 'ls /tmp/dsomod-toast 2>/dev/null'):
            time.sleep(0.5)
        check('stopped: the message is taken (shown as a toast)', posted and
              'dsomod-toast' not in sh(c, 'ls /tmp/dsomod-toast 2>/dev/null'))
    for _ in range(3):                  # put the run state back
        if running(c) is not False or was_running is False:
            break
        key('run wait2500')
    key('menu wait1000')


def main():
    c = S.Console()
    S.login(c)
    conf_txt = sh(c, 'cat /etc/dsomod/dsomod.conf')
    added_debug = 'NATIVE_MENU_DEBUG=1' not in conf_txt
    if added_debug:
        sh(c, 'echo NATIVE_MENU_DEBUG=1 >> /etc/dsomod/dsomod.conf')
    try:
        run(c)
    finally:
        if added_debug:
            sh(c, 'sed -i "/^NATIVE_MENU_DEBUG=1$/d" /etc/dsomod/dsomod.conf')
            sh(c, 'dsomod phoenix-restart')
    print('%d check(s) failed' % len(FAILS) if FAILS else 'all checks passed')
    return len(FAILS)


if __name__ == '__main__':
    sys.exit(main())
