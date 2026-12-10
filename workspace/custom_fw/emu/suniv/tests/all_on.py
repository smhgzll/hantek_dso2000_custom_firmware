#!/usr/bin/env python3
"""Compatibility test: phoenix's own functions with every dsomod feature on
at the same time (docs/COMPATIBILITY.md, "Everything on at once").

Needs a headless suniv emulator with the dsomod install. Run inside the
container, from custom_fw/emu:

  podman exec dsomod-suniv python3 suniv/tests/all_on.py
  (another instance: podman exec -e SUNIV_B=build/suniv3 dsomod-suniv3 ...)

What it does:
  1. turns on every experimental feature (dsomod feature), Renderer dsomod,
     and restarts phoenix so that all their menu items are built
  2. starts what runs beside phoenix: the spectrum analyzer (CH1), Math >
     Harmonics (CH1), an overlay text, the logger when a USB stick is in
  3. checks, with all of that running:
     - phoenix runs with nograb.so, no hook is "stock", the items loaded
     - each of phoenix's menu keys builds a menu (NATIVE_MENU_DEBUG=1 logs
       the menu files phoenix builds)
     - Time/Div changes the spectrum's span while it is shown, and phoenix's
       timebase once it is off (and back); Run/Stop stops and runs again;
       SCPI answers
     - the spectrum job and Harmonics still run
     - phoenix was not restarted, no OOM kill and no segfault in the
       kernel log, memory left (MemAvailable)
  4. prints `dsomod bench now 20` (phoenix's CPU time and memory)
Then everything is put back: the feature, theme and main settings files
(checked with md5), the jobs stopped, phoenix restarted. Exit status: the
number of failed checks.
"""
import os, re, sys, time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
import sunivctl as S   # noqa: E402

FILES = ('/etc/dsomod/features.conf', '/etc/dsomod/theme.conf', '/etc/dsomod/dsomod.conf')
KEEP = '.all-on-test'
LOG = '/tmp/dsomod-menuext/log'
REPORT = '/tmp/dsomod-report.hooks'
HOLD = int(os.environ.get('KEY_HOLD', '300'))   # ms, as menu_state.py
MENU_KEYS = ('trigger', 'save', 'acquire', 'display', 'horizontal', 'decode', 'utility', 'math',
             'measure', 'cursor', 'ch1', 'ch2')
FAILS = []


def key(names):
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
    sys.stdout.flush()
    if not ok:
        FAILS.append(name)


def sh(c, cmd, timeout=60):
    rc, out = c.sh(cmd, timeout)
    return out


def md5(c, path):
    m = re.search(r'\b([0-9a-f]{32})\b', sh(c, 'md5sum %s 2>/dev/null' % path))
    return m.group(1) if m else ''


def last_line(out):
    lines = [l for l in out.strip().splitlines() if l.strip()]
    return lines[-1].strip()[:150] if lines else ''


def num(out):
    m = re.findall(r'(?<![\w.])([-+]?\d+(?:\.\d+)?(?:[eE][-+]?\d+)?)\s*$', out.strip(), re.M)
    return float(m[-1]) if m else None


def scpi(c, q):
    return num(sh(c, "dsomod scpi '%s'" % q))


def running(c):
    a = sh(c, 'dsomod scpi :RUNning?').strip().upper().split()
    a = a[-1] if a else ''
    return True if a in ('ON', '1', 'RUN') else False if a in ('OFF', '0', 'STOP') else None


def phoenix_pid(c):
    p = re.findall(r'^\s*(\d+)\s*$', sh(c, 'pidof phoenix'), re.M)
    return p[-1] if p else ''


def restart_phoenix(c):
    sh(c, ': > %s 2>/dev/null; dsomod phoenix-restart' % LOG)
    t0 = time.time()
    while time.time() - t0 < 90:
        lg = sh(c, 'cat %s 2>/dev/null' % LOG)
        if 'item(s) loaded' in lg or 'left stock' in lg:
            break
        time.sleep(2)
    time.sleep(25)                      # until phoenix reacts to keys


def kernel_bad(c):
    return int(num(sh(c, "dmesg | grep -c -i -E 'out of memory|oom-kill|segfault|unhandled'")) or 0)


def run(c):
    feats = re.findall(r'^([A-Z][A-Z0-9_]+)\s+(?:on|off)\b', sh(c, 'dsomod feature'), re.M)
    check('features listed', len(feats) >= 5, ' '.join(feats))
    for f in feats:
        sh(c, 'dsomod feature on %s >/dev/null 2>&1' % f)
    on = re.findall(r'^([A-Z][A-Z0-9_]+)\s+on\b', sh(c, 'dsomod feature'), re.M)
    check('every feature on', sorted(on) == sorted(feats), ' '.join(sorted(set(feats) - set(on))))
    sh(c, 'dsomod theme engine dsomod >/dev/null; grep -q "^NATIVE_MENU_DEBUG=1$" /etc/dsomod/dsomod.conf'
          ' || echo NATIVE_MENU_DEBUG=1 >> /etc/dsomod/dsomod.conf')
    restart_phoenix(c)
    lg = sh(c, 'cat %s 2>/dev/null' % LOG)
    m = re.search(r'(\d+) item\(s\) loaded', lg)
    check('dsomod items loaded', m is not None, m.group(0) if m else last_line(lg))

    out = sh(c, 'dsomod spectrum on; dsomod spectrum status | head -1')
    check('spectrum analyzer on', 'job running' in out, last_line(out))
    out = sh(c, 'dsomod harmonics ch1; sleep 2; dsomod harmonics status | head -1')
    check('Harmonics on', 'harmonics: CH1' in out, last_line(out))
    sh(c, 'dsomod overlay text "all_on test" >/dev/null 2>&1')
    stick = 'udisk' in sh(c, 'grep udisk /proc/mounts')
    if stick:
        out = sh(c, 'dsomod logger start; sleep 3; dsomod logger status | head -1')
        check('logger on', 'logger: on' in out, last_line(out))
    else:
        print('SKIP  logger (no USB stick)')
    time.sleep(15)

    pid0, bad0 = phoenix_pid(c), kernel_bad(c)
    maps = sh(c, 'grep -c nograb /proc/%s/maps' % pid0) if pid0 else ''
    check('phoenix runs with nograb.so', bool(pid0) and re.search(r'^[1-9]', maps.strip(), re.M) is not None,
          'pid %s' % (pid0 or '-'))
    rep = sh(c, 'cat %s 2>/dev/null' % REPORT)
    stock = [l.split('\t')[0] for l in rep.splitlines() if l.count('\t') >= 2 and l.split('\t')[1] == 'stock']
    check('no hook left stock', not stock, ', '.join(stock[:6]))

    for k in MENU_KEYS:
        sh(c, ': > %s' % LOG)
        built = ''
        for _ in range(1 if k in ('ch1', 'ch2') else 3):   # a second CH press turns it off
            key('%s wait2500' % k)
            m = re.findall(r'menu file res/menu/(\S+)', sh(c, 'cat %s 2>/dev/null' % LOG))
            if m:
                built = m[-1]
                break
        check('%s key builds a menu' % k, bool(built), built or 'nothing built')
        key('menu wait1500')

    # the knobs: while the spectrum is shown it takes them (Time/Div = span,
    # docs/SPECTRUM_ARCHITECTURE.md); with it off they are phoenix's again.
    # A step is tried up to three times: the emulated panel loses one now
    # and then under load, as native_menu.py's presses
    def knob(q, step, back, label):
        v0 = num(sh(c, q))
        if v0 is None:
            check(label, False, 'no value from %s' % q)
            return
        v1, n1 = v0, 0
        while v1 == v0 and n1 < 3:
            key('%s wait2500' % step)
            v1, n1 = num(sh(c, q)), n1 + 1
        check(label, v1 is not None and v1 != v0, '%g -> %s, %d step(s)' % (v0, v1, n1))
        v2, n2 = v1, 0
        while v2 != v0 and v1 != v0 and n2 < 3:
            key('%s wait2500' % back)
            v2, n2 = num(sh(c, q)), n2 + 1
        check(label + ', and back', v2 == v0, '%s, %d step(s)' % (v2, n2))
        return v0, v2

    knob('dsomod spectrum get SPAN', 'tbase+', 'tbase-', 'spectrum shown: Time/Div changes its span')
    out = sh(c, 'dsomod spectrum status | head -1')
    check('spectrum job still runs', 'job running' in out, last_line(out))
    sh(c, 'dsomod spectrum off >/dev/null; sleep 5')
    r = knob("dsomod scpi ':TIMebase:SCALe?'", 'tbase+', 'tbase-', 'spectrum off: Time/Div changes the timebase')
    if r and r[1] != r[0]:              # never leave the scope on another timebase
        sh(c, "dsomod scpi ':TIMebase:SCALe %g'" % r[0])
    out = sh(c, 'dsomod spectrum on >/dev/null; sleep 8; dsomod spectrum status | head -1')
    check('spectrum on again', 'job running' in out, last_line(out))
    was = running(c)
    if was:
        key('run wait3000')
        check('Run/Stop stops', running(c) is False)
        key('run wait3000')
        check('Run/Stop runs again', running(c) is True)
    else:
        print('SKIP  Run/Stop (the scope was not running: %s)' % was)

    out = sh(c, 'dsomod harmonics status | head -1')
    check('Harmonics still on', 'harmonics: CH1' in out, last_line(out))
    pid1 = phoenix_pid(c)
    check('phoenix not restarted', pid1 == pid0, '%s -> %s' % (pid0, pid1))
    bad1 = kernel_bad(c)
    check('no OOM kill or segfault in the kernel log', bad1 == bad0, '%d -> %d lines' % (bad0, bad1))
    avail = num(sh(c, "sed -n 's/^MemAvailable: *\\([0-9]*\\).*/\\1/p' /proc/meminfo"))
    check('memory left', avail is not None and avail > 4096, 'MemAvailable %s KB' % avail)

    out = sh(c, 'dsomod bench now 20 | grep run=', 120)
    m = re.search(r'run=now (.*)', out)
    print('INFO  ' + (m.group(1).strip() if m else last_line(out)))


def main():
    c = S.Console()
    S.login(c)
    sums = {f: md5(c, f) for f in FILES}
    for f in FILES:
        sh(c, 'cp %s %s%s' % (f, f, KEEP))
    if any(md5(c, f + KEEP) != sums[f] for f in FILES):
        print('FAIL  cannot keep copies of the settings files')
        return 1
    sh(c, 'sync')
    try:
        run(c)
    finally:
        sh(c, 'dsomod logger stop; dsomod harmonics off; dsomod spectrum off; dsomod overlay clear',
           60)
        sh(c, 'sleep 3')
        for f in FILES:
            sh(c, 'cp %s%s %s' % (f, KEEP, f))
        back = all(md5(c, f) == sums[f] for f in FILES)
        check('settings files put back', back)
        if back:                        # the copies go to /tmp, gone at the next start
            sh(c, 'mv %s /tmp/; sync' % ' '.join(f + KEEP for f in FILES))
        sh(c, 'dsomod phoenix-restart')
    print('%d check(s) failed' % len(FAILS) if FAILS else 'all checks passed')
    return len(FAILS)


if __name__ == '__main__':
    sys.exit(main())
