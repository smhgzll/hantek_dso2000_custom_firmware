#!/usr/bin/env python3
"""Regression test: dsomod's own side menus (Utility > Apps, Apps > Spectrum;
nograb.so, src/dsomod/menuext.c; docs/NATIVE_UI_INTEGRATION.md, "The Apps,
Spectrum and System menus"). System's items: native_menu.py.

Needs a headless suniv emulator (suniv/run.sh --headless) whose NAND has the
dsomod install (60-dsomod). Run inside the container, from custom_fw/emu:

  podman exec dsomod-suniv python3 suniv/tests/apps_menu.py
  (another instance: podman exec -e SUNIV_B=build/suniv3 dsomod-suniv3 ...)

What it does, through the emulated front panel and the shim's log only:
  1. restarts phoenix with NATIVE_MENU_DEBUG=1: phoenix's code and menu
     resources check out ("apps: on") and the Apps item binds in Utility
  2. Utility > Apps opens dsomod's menu, built in place of HOSTS[0], with
     every item bound and phoenix's Return last; Apps > Spectrum opens its
     own in place of HOSTS[1], and its Return goes back to Apps
  3. Quick Save runs its command; LCR Meter, Impedance, Part Tester and
     Voltmeter open their screens and MENU closes them; Log Every and Harmonics change their state
     files; Math's own Harmonics item then shows the same choice. The
     settings are put back.
  4. Return goes back to Utility, on the page the Apps item is on
  5. with Apps shown, the Utility key and the Measure key build their own
     menus (phoenix knows Apps is not Utility)
Logic Analyzer is not pressed (it stops phoenix), Bode Plot and
Logger are not switched (a sweep, a USB stick). Exit status: failed checks.
The emulated panel loses a key now and then; every step is checked in the
log and pressed again when nothing happened.
"""
import os, re, sys, time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
import sunivctl as S   # noqa: E402

PER_PAGE = 5            # side menu buttons F1..F5; F6 turns the page
LOG = '/tmp/dsomod-menuext/log'
RUN = '/tmp/dsomod-menuext'
HOST, HOST2 = 'dmm_menu.xml', 'recorder_wave_setting_menu.xml'   # menuext.c HOSTS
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


def all_bound(tail, items):
    """(ok, text): a menu of dsomod's own, every one of its `items` bound"""
    m = re.search(r"(\d+) items, (\d+) of dsomod's", tail)
    return (bool(m) and m.group(1) == m.group(2) == str(len(items)) and 'inactive' not in tail,
            m.group(0) if m else tail[:200])


def builds(lg, name):
    return lg.count('menu file res/menu/%s' % name)


def page_after(lg, marker):
    """page shown after the last `marker` line (a fresh build starts on 0)"""
    i = lg.rfind(marker)
    pages = re.findall(r'^page (\d+)$', lg[i:] if i >= 0 else lg, re.M)
    return int(pages[-1]) if pages else 0


def items_of(c, name):
    """texts of the <item>s of a menu file the shim wrote, in order"""
    xml = re.sub(r'<!--.*?-->', '', sh(c, 'cat %s/%s 2>/dev/null' % (RUN, name)), flags=re.S)
    return re.findall(r'<item\b[^>]*\btext="([^"]*)"', xml)


def restart_phoenix(c):
    sh(c, ': > %s 2>/dev/null; dsomod phoenix-restart' % LOG)
    t0 = time.time()
    while time.time() - t0 < 90:
        if 'item(s) loaded' in log(c) or 'left stock' in log(c):
            break
        time.sleep(2)
    time.sleep(25)                      # until phoenix reacts to keys


def open_utility(c):
    """Utility, built again (via Display)"""
    for _ in range(5):
        n0 = builds(log(c), 'utility_menu.xml')
        key('menu wait1500 display wait1500 utility wait2500')
        if builds(log(c), 'utility_menu.xml') > n0:
            return True
        time.sleep(2)
    return False


def goto_page(c, marker, target, npages):
    """page key until the menu built last (`marker`) shows page `target`"""
    for _ in range(2 * npages + 2):
        lg = log(c)
        if page_after(lg, marker) == target:
            return True
        n0 = len(re.findall(r'^page \d+$', lg, re.M))
        key('page wait1500')
        wait_for(c, lambda l: len(re.findall(r'^page \d+$', l, re.M)) > n0, 5)
    return page_after(log(c), marker) == target


def press_until(c, fkey, cond, tries=3, timeout=8):
    """press `fkey` until cond(log); returns the number of presses, 0 = never"""
    for i in range(1, tries + 1):
        key(fkey)
        if wait_for(c, cond, timeout):
            return i
    return 0


def open_apps(c, apps_pos, nutil):
    """Utility, the Apps item's page, its button; True when Apps was built"""
    if not open_utility(c):
        return False
    if not goto_page(c, 'utility_menu.xml', (apps_pos - 1) // PER_PAGE, (nutil + PER_PAGE - 1) // PER_PAGE):
        return False
    n0 = log(c).count('apps: open')
    fkey = 'f%d wait3000' % ((apps_pos - 1) % PER_PAGE + 1)
    return press_until(c, fkey, lambda l: l.count('apps: open') > n0 and
                       builds(l[l.rfind('apps: open'):], HOST) > 0) > 0


def apps_item(c, apps, text):
    """go to the page of Apps item `text`; returns its F key"""
    n = apps.index(text) + 1
    npages = (len(apps) + PER_PAGE - 1) // PER_PAGE
    if not goto_page(c, 'menu file res/menu/' + HOST, (n - 1) // PER_PAGE, npages):
        return None
    return 'f%d wait1500' % ((n - 1) % PER_PAGE + 1)


def state(c, path, k):
    m = re.search(r'^%s=(\S*)' % k, sh(c, 'cat %s 2>/dev/null' % path), re.M)
    return m.group(1) if m else ''


def meter_opens(c, apps_pos, nutil, apps, text, mode):
    """Apps > one of the meters: its screen opens, measures, and MENU closes
    it with phoenix's settings back. (All but the Voltmeter have the
    generator's output on while they are open.)"""
    if not open_apps(c, apps_pos, nutil):
        check('Apps opens again', False)
        return
    status = lambda: sh(c, 'dsomod meter status')
    key(apps_item(c, apps, text) or 'wait1')
    t0, st = time.time(), ''
    while time.time() - t0 < 40:
        st = status()
        if 'OPEN=1' in st and 'MODE=%s' % mode in st:
            break
        time.sleep(1)
    ok = 'OPEN=1' in st and 'MODE=%s' % mode in st
    check('%s opens its screen' % text, ok, ' '.join(st.split())[:120])
    if not ok:
        return
    time.sleep(5)
    key('menu wait1500')
    t0 = time.time()
    while time.time() - t0 < 30 and ('OPEN=1' in status() or 'yes' in sh(c, 'test -e /tmp/dsomod-lent && echo yes')):
        time.sleep(1)
    st, lent = status(), 'yes' in sh(c, 'test -e /tmp/dsomod-lent && echo yes')
    check('MENU closes %s, the settings are back' % text, 'OPEN=0' in st and not lent,
          '%.0f s%s%s' % (time.time() - t0, ', settings still lent' if lent else '', '' if 'OPEN=0' in st else ', ' + ' '.join(st.split())[:60]))
    time.sleep(4)


def choose_once(c, apps_pos, nutil, apps, text):
    """Apps > `text`, an item with a list: the next value taken (F key, V0 one
    step on, V0 pushed); True when its command ran"""
    if not open_apps(c, apps_pos, nutil):
        return False
    fkey = apps_item(c, apps, text)
    if not fkey:
        return False
    runs = log(c).count('apps / %s =' % text)
    ran = lambda l: l.count('apps / %s =' % text) > runs
    # the list alone changes nothing: any other key closes it
    key(fkey + ' multi+ wait600 menu wait1200')
    if ran(log(c)):
        check('%s: a closed list changes nothing' % text, False)
    if not open_apps(c, apps_pos, nutil):
        return False
    fkey = apps_item(c, apps, text)
    return bool(fkey) and press_until(c, fkey + ' multi- wait600 multi.push wait1500', ran, tries=2) > 0


def run(c):
    restart_phoenix(c)
    lg = log(c)
    if not open_utility(c):
        check('Utility opens', False)
        return
    lg = log(c)
    check('phoenix and libanolis as expected', 'apps: on' in lg,
          ([l for l in lg.splitlines() if l.startswith('apps:')] or ['no apps line'])[0])
    util = items_of(c, 'utility_menu.xml')
    m = re.search(r'menu file \S*utility_menu.xml\n\s+(\d+) items, (\d+) of dsomod\'s', lg)
    check('Utility menu extended', bool(m) and m.group(1) == str(len(util)) and m.group(2) != '0'
          and 'inactive' not in lg, m.group(0).strip() if m else lg[-300:])
    if 'Apps' not in util:
        check('Apps item in Utility', False, ', '.join(util))
        return
    apps_pos, nutil = util.index('Apps') + 1, len(util)
    print('      Apps is Utility item %d of %d (page %d)' % (apps_pos, nutil, (apps_pos - 1) // PER_PAGE + 1))

    # 2. open
    ok = open_apps(c, apps_pos, nutil)
    lg = log(c)
    check('Apps opens', ok, lg.strip().splitlines()[-1] if lg.strip() else '')
    if not ok:
        return
    apps = items_of(c, 'apps_menu.xml')
    tail = lg[lg.rfind('menu file res/menu/' + HOST):]
    check('all Apps items bound', *all_bound(tail, apps))
    check('Return is the last item', apps and apps[-1] == '@string/ret', ', '.join(apps))
    print('      Apps: ' + ', '.join(apps))

    if 'Spectrum' in apps:
        fkey = apps_item(c, apps, 'Spectrum')
        n = press_until(c, fkey, lambda l: 'spectrum: open' in l and
                        builds(l[l.rfind('spectrum: open'):], HOST2) > 0) if fkey else 0
        lg = log(c)
        spec = items_of(c, 'spectrum_menu.xml')
        tail = lg[lg.rfind('menu file res/menu/' + HOST2):]
        ok, what = all_bound(tail, spec)
        check('Spectrum opens from Apps, all items bound', n > 0 and ok, what)
        print('      Spectrum: ' + ', '.join(spec))
        npages = (len(spec) + PER_PAGE - 1) // PER_PAGE
        ok = goto_page(c, 'menu file res/menu/' + HOST2, npages - 1, npages)
        fkey = 'f%d wait2000' % ((len(spec) - 1) % PER_PAGE + 1)
        n = press_until(c, fkey, lambda l: 'spectrum: return to apps' in l and
                        builds(l[l.rfind('spectrum: return'):], HOST) > 0) if ok else 0
        check('its Return goes back to Apps', n > 0, log(c).strip().splitlines()[-1])

    # 3. a button and two choices
    if 'Quick Save' in apps:
        fkey = apps_item(c, apps, 'Quick Save')
        runs = log(c).count('apps / Quick Save:')
        n = press_until(c, fkey, lambda l: l.count('apps / Quick Save:') > runs) if fkey else 0
        lg = log(c)
        line = [l for l in lg.splitlines() if l.startswith('apps / Quick Save:')]
        check('Quick Save runs its command', n > 0, line[-1] if line else '')
        time.sleep(6)                   # until its toast is gone (2.5 to 5 s)

    for text, mode in (('LCR Meter', 'lcr'), ('Impedance', 'sweep'), ('Part Tester', 'part'), ('Voltmeter', 'volt')):
        if text in apps:
            meter_opens(c, apps_pos, nutil, apps, text, mode)

    if 'Log Every' in apps:
        was = state(c, '/etc/dsomod/logger.conf', 'EVERY') or '1'
        ran = choose_once(c, apps_pos, nutil, apps, 'Log Every')
        now = state(c, '/etc/dsomod/logger.conf', 'EVERY') or '1'
        check('Log Every changes its setting', ran and now != was, '%s -> %s' % (was, now))
        sh(c, 'dsomod native logger-every %s' % was)
        time.sleep(4)

    if 'Harmonics' in apps:
        sh(c, 'dsomod native harmonics 0')
        ran = choose_once(c, apps_pos, nutil, apps, 'Harmonics')
        src = state(c, '/tmp/dsomod-harm.state', 'SOURCE')
        check('Harmonics switches on', ran and src == '1', 'SOURCE=%s' % src)
        time.sleep(4)
        n0 = builds(log(c), 'math_menu.xml') + builds(log(c), 'math_fft_menu.xml')
        for _ in range(3):
            key('menu wait1500 math wait2500')
            lg = log(c)
            if builds(lg, 'math_menu.xml') + builds(lg, 'math_fft_menu.xml') > n0:
                break
        i = max(lg.rfind('menu file res/menu/math_menu.xml'), lg.rfind('menu file res/menu/math_fft_menu.xml'))
        shown = re.search(r'^\s+Harmonics = (\S+)$', lg[i:], re.M) if i >= 0 else None
        check("Math's Harmonics shows the same choice", bool(shown) and shown.group(1) == 'CH1',
              shown.group(0).strip() if shown else 'Math menu not built')
        sh(c, 'dsomod native harmonics 0')
        time.sleep(4)

    # 4. Return
    if open_apps(c, apps_pos, nutil):
        fkey = apps_item(c, apps, '@string/ret')
        n0 = log(c).count('apps: return')
        n = press_until(c, fkey, lambda l: l.count('apps: return') > n0 and
                        builds(l[l.rfind('apps: return'):], 'utility_menu.xml') > 0) if fkey else 0
        lg = log(c)
        check('Return builds Utility', n > 0, lg.strip().splitlines()[-1])
        want = (apps_pos - 1) // PER_PAGE
        got = page_after(lg, 'apps: return')
        check("Return shows Utility's page with Apps", n > 0 and got == want, 'page %d, want %d' % (got, want))
    else:
        check('Apps opens again', False)

    # 5. phoenix's own keys while Apps is shown
    for name, fname in (('utility', 'utility_menu.xml'), ('measure', 'measure_all_menu.xml')):
        if not open_apps(c, apps_pos, nutil):
            check('Apps opens again', False)
            continue
        n0 = builds(log(c), fname)
        n = press_until(c, '%s wait2500' % name, lambda l: builds(l, fname) > n0)
        check('%s key from Apps builds %s' % (name, fname), n > 0, log(c).strip().splitlines()[-1])
    key('menu wait1000')


def main():
    c = S.Console()
    S.login(c)
    conf = sh(c, 'cat /etc/dsomod/dsomod.conf')
    added_debug = 'NATIVE_MENU_DEBUG=1' not in conf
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
