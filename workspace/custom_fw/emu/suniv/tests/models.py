#!/usr/bin/env python3
"""Compatibility test: dsomod on each of the four models, as phoenix sees
them: the Model= line of /cache/system.inf (docs/COMPATIBILITY.md,
"Features by model"). The emulator has one board for all four; what
differs is what phoenix and dsomod do with the name.

Needs a headless suniv emulator with the dsomod install. Run inside the
container, from custom_fw/emu:

  podman exec dsomod-suniv python3 suniv/tests/models.py
  (another instance: podman exec -e SUNIV_B=build/suniv3 dsomod-suniv3 ...)

For DSO2C10, DSO2C15, DSO2D10 and DSO2D15 in turn: Model= is set and
phoenix restarted, then
  - phoenix runs with nograb.so, no hook in the boot report is "stock",
    and dsomod's items are loaded into phoenix's menus
  - the package check (dsomod preflight) takes the model
  - the Wave Gen key: phoenix builds its generator menu on the D models
    only (NATIVE_MENU_DEBUG=1 logs the menu files it builds)
  - Utility > Apps has Bode Plot on the D models only ("needs = generator")
  - Bode, the curve tracer and an Arb slot write are refused at once on
    the C models ("no signal generator"); on the D models Bode and the
    curve tracer start and are stopped again (the Arb write is not tried:
    it would replace a slot)
  - gencal says "no signal generator" on the C models only
Then /cache/system.inf and /etc/dsomod/dsomod.conf are put back as they
were (checked with md5) and phoenix restarted. Exit status: the number of
failed checks.
"""
import os, re, sys, time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
import sunivctl as S   # noqa: E402

MODELS = ('DSO2C10', 'DSO2C15', 'DSO2D10', 'DSO2D15')
INF = '/cache/system.inf'
INF_KEEP = '/cache/system.inf.models-test'
CONF = '/etc/dsomod/dsomod.conf'
CONF_KEEP = '/etc/dsomod/dsomod.conf.models-test'
LOG = '/tmp/dsomod-menuext/log'
REPORT = '/tmp/dsomod-report.hooks'
HOLD = int(os.environ.get('KEY_HOLD', '300'))   # ms, as menu_state.py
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


def model_now(c):
    m = re.search(r'\bDSO2[CD]1[05]\b', sh(c, "sed -n 's/^[[:space:]]*Model=//p' %s" % INF))
    return m.group(0) if m else ''


def last_line(out):
    lines = [l for l in out.strip().splitlines() if l.strip()]
    return lines[-1].strip()[:150] if lines else ''


def restart_phoenix(c):
    sh(c, ': > %s 2>/dev/null; dsomod phoenix-restart' % LOG)
    t0 = time.time()
    while time.time() - t0 < 90:
        lg = sh(c, 'cat %s 2>/dev/null' % LOG)
        if 'item(s) loaded' in lg or 'left stock' in lg:
            break
        time.sleep(2)
    time.sleep(25)                      # until phoenix reacts to keys


def one(c, model):
    d = 'D' in model[4]
    sh(c, 'sed -i "s/^\\(\\s*Model=\\).*/\\1%s/" %s; sync' % (model, INF))
    now = model_now(c)
    check('%s: Model= set' % model, now == model, now or 'not read')
    if now != model:
        return
    restart_phoenix(c)
    pid = sh(c, 'pidof phoenix').strip().split()
    maps = sh(c, 'grep -c nograb /proc/%s/maps' % pid[-1]) if pid else ''
    check('%s: phoenix runs with nograb.so' % model, bool(pid) and re.search(r'^[1-9]', maps.strip(), re.M) is not None,
          'pid %s' % (pid[-1] if pid else '-'))
    rep = sh(c, 'cat %s 2>/dev/null' % REPORT)
    stock = [l.split('\t')[0] for l in rep.splitlines() if l.count('\t') >= 2 and l.split('\t')[1] == 'stock']
    check('%s: no hook left stock' % model, not stock, ', '.join(stock[:6]) or
          '%d hook lines' % sum(1 for l in rep.splitlines() if l.count('\t') >= 2))
    lg = sh(c, 'cat %s 2>/dev/null' % LOG)
    check('%s: dsomod items loaded' % model, 'item(s) loaded' in lg, last_line(lg))

    out = sh(c, 'dsomod preflight --model-optional; echo rc=$?')
    check('%s: the package check takes it' % model, 'rc=0' in out and 'model %s' % model in out, last_line(out))

    # phoenix's own: the Wave Gen key builds the generator menu on D models
    sh(c, ': > %s' % LOG)
    built = False
    for _ in range(3):
        key('wavegen wait2500')
        if 'menu file res/menu/dds_menu.xml' in sh(c, 'cat %s 2>/dev/null' % LOG):
            built = True
            break
        if not d:
            break
    check('%s: Wave Gen %s' % (model, 'builds the generator menu' if d else 'builds no generator menu'),
          built == d, 'dds_menu.xml built' if built else 'not built')
    key('menu wait1500')
    if d and built:
        key('menu wait1500')

    # dsomod's own menu: the generator's items are not there on C models
    lg = ''
    for _ in range(3):
        sh(c, ': > %s' % LOG)
        key('utility wait2500 page wait2500 f4 wait2500')
        lg = sh(c, 'cat %s 2>/dev/null' % LOG)
        if 'apps: open' in lg and 'Harmonics = ' in lg:
            break
        key('menu wait1500')
    check('%s: Apps %s Bode Plot' % (model, 'has' if d else 'does not have'),
          'Harmonics = ' in lg and ('Bode Plot = ' in lg) == d, last_line(lg))
    key('menu wait1500')

    no_gen = 'no signal generator'
    out = sh(c, 'dsomod bode start; echo rc=$?')
    if d:
        ok = no_gen not in out and 'Bode: sweep' in out
        check('%s: Bode starts' % model, ok, last_line(out.replace('rc=0', '')))
        sh(c, 'dsomod bode stop >/dev/null 2>&1; sleep 3')
    else:
        check('%s: Bode refused' % model, no_gen in out and 'rc=1' in out, last_line(out.replace('rc=1', '')))
    out = sh(c, 'dsomod curve start; echo rc=$?')
    if d:
        check('%s: curve tracer starts' % model, no_gen not in out and 'rc=0' in out, last_line(out))
        sh(c, 'dsomod curve stop >/dev/null 2>&1; sleep 3')
    else:
        check('%s: curve tracer refused' % model, no_gen in out and 'rc=1' in out, last_line(out))
    if not d:
        out = sh(c, 'dsomod arb write 1 gauss -q; echo rc=$?')
        check('%s: Arb write refused' % model, no_gen in out and 'rc=0' not in out, last_line(out))
    out = sh(c, 'dsomod gencal short 2>&1')
    check('%s: gencal %s' % (model, 'sees a generator' if d else 'says no generator'),
          (no_gen in out) != d, last_line(out))


def main():
    c = S.Console()
    S.login(c)
    inf0, conf0 = md5(c, INF), md5(c, CONF)
    if not inf0 or not model_now(c):
        print('FAIL  %s has no Model= line this test knows' % INF)
        return 1
    print('model now: %s' % model_now(c))
    sh(c, 'cp %s %s; cp %s %s; sync' % (INF, INF_KEEP, CONF, CONF_KEEP))
    if md5(c, INF_KEEP) != inf0 or md5(c, CONF_KEEP) != conf0:
        print('FAIL  cannot keep a copy of %s and %s' % (INF, CONF))
        return 1
    if 'NATIVE_MENU_DEBUG=1' not in sh(c, 'cat %s' % CONF):
        sh(c, 'echo NATIVE_MENU_DEBUG=1 >> %s' % CONF)
    try:
        for m in MODELS:
            one(c, m)
    finally:
        sh(c, 'cp %s %s; cp %s %s; sync' % (INF_KEEP, INF, CONF_KEEP, CONF))
        back = md5(c, INF) == inf0 and md5(c, CONF) == conf0
        check('system.inf and dsomod.conf put back', back)
        if back:                        # the copies go to /tmp, gone at the next start
            sh(c, 'mv %s %s /tmp/; sync' % (INF_KEEP, CONF_KEEP))
        sh(c, 'dsomod phoenix-restart')
    print('%d check(s) failed' % len(FAILS) if FAILS else 'all checks passed')
    return len(FAILS)


if __name__ == '__main__':
    sys.exit(main())
