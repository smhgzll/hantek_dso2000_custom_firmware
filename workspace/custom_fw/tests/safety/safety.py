#!/usr/bin/env python3
"""safety.py - dsomod's boot guard and recovery tests in the suniv emulator
(docs/RECOVERY.md, "Worst-case tests").

  python3 -I tests/safety/safety.py [-i INSTANCE] [--shots DIR] TEST...

The emulator instance must run already (suniv/run.sh --headless with
INSTANCE=N, dsomod installed). Tests that cut the power stop QEMU with
"podman kill" and start it again with suniv/run.sh: they pass this process's
environment on, so start this script with the same USB=, USBNET=, ... as the
emulator (KERNEL= is not needed again: the kernel partition keeps it).

Guest output is printed as it is: pipe it through your own filter if the
emulated scope's identity must not end up in a log.

Tests:
  normal     reboot: the start is confirmed, the counter goes back to 0
  safe-once  "dsomod safe once": the next start runs phoenix without
             LD_PRELOAD and without dsomod's services; the one after is normal
  bootcount  3 starts cut off before they are confirmed -> safe mode; that one
             cut off too -> all mods off; confirmed -> normal again
  nomods     "dsomod-boot mods once": the other mods' services stay off too
  bootkey    Help held 3 s after the keypad appears -> boot menu; F1 normal,
             F2 safe mode now
  stick      a file dsomod_safe on the USB stick -> safe mode now
  arm        an armed revert command runs after an unconfirmed start only
  stepguard  an init script that blocks: stopped after BOOT_STEP_MAX
  switch     the main package's file switch: a power cut during it is
             finished at the next start, one before it leaves the old files
  hang       phoenix stopped (SIGSTOP) 4 times: the watchdog restarts it,
             then turns dsomod's hooks off, then starts it in safe mode
  hwwd       HWWD=1: the hardware watchdog runs after a confirmed start, is
             off while phoenix is stopped on purpose, and restarts the scope
             when it is no longer fed
  app        phoenix's start script empty, then cut short, and the power cut:
             the next start puts the stock copy back and phoenix runs (B3)
  conf       every dsomod settings file full of garbage, then empty: the scope
             starts normally, phoenix runs with the hooks, nothing crashes (B8)
  usbpull    the USB stick pulled while a restore unpacks from it: none of the
             files change; while a backup writes to it: the backup ends, the
             scope runs on (B13). Needs USB=1 (a stick of 512 MB)
"""
import argparse, os, re, shutil, subprocess, sys, time

EMU = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'emu')
EMU = os.path.normpath(EMU)
I = 10
SHOTS = None
RESULTS = []


def say(*a):
    print(*a, flush=True)


def load():
    return '%.1f' % os.getloadavg()[0]


def ctl(*args, t=60):
    try:
        r = subprocess.run(['podman', 'exec', '-e', 'SUNIV_B=build/suniv%d' % I, 'dsomod-suniv%d' % I,
                            'python3', 'suniv/sunivctl.py'] + list(args),
                           cwd=EMU, capture_output=True, text=True, timeout=t + 60)
        return r.returncode, r.stdout + r.stderr
    except subprocess.TimeoutExpired:
        return -1, ''


def sh(cmd, t=60):
    """CMD's output in the guest (the echo of the command line dropped)"""
    rc, out = ctl('sh', 'echo @@B""@@; ' + cmd, str(t), t=t)
    lines = out.split('\n')
    if '@@B@@' in lines:
        lines = lines[len(lines) - 1 - lines[::-1].index('@@B@@') + 1:]
    return '\n'.join(l for l in lines if '__RC=' not in l).strip()


def logfile():
    return os.path.join(EMU, 'build', 'suniv%d' % I, 'console.log')


def log_size():
    try:
        return os.path.getsize(logfile())
    except OSError:
        return 0


def wait_log(pat, off=0, t=400):
    t0 = time.time()
    while time.time() - t0 < t:
        try:
            d = open(logfile(), 'rb').read()
        except OSError:
            d = b''
        if re.search(pat.encode(), d[off:]):
            return time.time() - t0
        time.sleep(2)
    return None


def running():
    r = subprocess.run(['podman', 'ps', '--format', '{{.Names}}'], capture_output=True, text=True)
    return ('dsomod-suniv%d' % I) in r.stdout.split()


def start():
    env = dict(os.environ, INSTANCE=str(I), EEPROM='1')
    env.pop('KERNEL', None)
    subprocess.run(['systemd-run', '--user', '--scope', '-q',
                    '--unit=dsomod-emu%d-safety-%s' % (I, time.strftime('%H%M%S')),
                    'suniv/run.sh', '--headless'], cwd=EMU, env=env,
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    return wait_log('init_calibration_result', 0, 400)


def kill():
    """power cut: QEMU killed, nothing synced"""
    subprocess.run(['podman', 'kill', 'dsomod-suniv%d' % I], capture_output=True)
    for _ in range(60):
        if not running():
            return
        time.sleep(1)


def reboot(cmd='sync; reboot'):
    off = log_size()
    ctl('sh', cmd, '15', t=15)
    return wait_log('init_calibration_result', off, 400)


def status():
    return sh('sh /usr/sbin/dsomod-boot status')


def wait_confirmed(t=420):
    t0 = time.time()
    while time.time() - t0 < t:
        s = status()
        if 'confirmed: yes' in s:
            return time.time() - t0
        time.sleep(10)
    return None


def phoenix_preload():
    """'yes' / 'no' / 'none' (no phoenix)"""
    o = sh('P=$(pidof phoenix | cut -d" " -f1); [ -n "$P" ] || { echo none; exit 0; }; '
           'grep -q nograb /proc/$P/maps && echo yes || echo no')
    return o.split('\n')[-1].strip()


def procs():
    return sh('ps -o comm,args 2>/dev/null || ps')


def check(name, ok, detail=''):
    RESULTS.append((name, bool(ok), detail))
    say('  %s  %s%s' % ('PASS' if ok else 'FAIL', name, ('  (' + detail + ')') if detail else ''))
    return ok


def shot(name):
    if not SHOTS:
        return
    g = 'build/suniv%d/safety-shot.png' % I
    ctl('screenshot', g, t=30)
    src = os.path.join(EMU, g)
    if os.path.exists(src):
        os.makedirs(SHOTS, exist_ok=True)
        shutil.move(src, os.path.join(SHOTS, name + '.png'))
        say('  screenshot: %s' % os.path.join(SHOTS, name + '.png'))


def bootlog(n=6):
    return sh('sh /usr/sbin/dsomod-boot log | tail -%d' % n)


# ------------------------------------------------------------------ tests
def t_normal():
    say('[normal] load %s' % load())
    up = reboot()
    check('normal: phoenix up after reboot', up, '%.0f s' % (up or 0))
    s = status()
    check('normal: this start is normal', 'this start: normal' in s)
    c = wait_confirmed()
    check('normal: confirmed', c is not None, 'after %.0f s more, load %s' % (c or 0, load()))
    check('normal: counter 0', 'in a row: 0' in status())
    check('normal: phoenix has nograb.so', phoenix_preload() == 'yes')


def t_safe_once():
    say('[safe-once] load %s' % load())
    sh('sh /usr/sbin/dsomod-boot safe once')
    reboot()
    s = status()
    check('safe-once: SAFE MODE this start', 'SAFE MODE' in s, s.split('\n')[0])
    check('safe-once: phoenix without nograb.so', phoenix_preload() == 'no')
    p = procs()
    check('safe-once: no dsomod services', not re.search(r'dsomod (watch|usbkeys|web)|dropbear|dsomod-net daemon', p))
    c = wait_confirmed()
    check('safe-once: confirmed in safe mode', c is not None)
    reboot()
    check('safe-once: next start normal', 'this start: normal' in status())
    wait_confirmed()
    check('safe-once: phoenix has nograb.so again', phoenix_preload() == 'yes')


def t_bootcount():
    say('[bootcount] load %s' % load())
    if 'confirmed: yes' not in status():
        wait_confirmed()
    for k in range(1, 4):
        reboot() if k == 1 else start()
        s = status()
        check('bootcount: start %d counted' % k, 'in a row: %d' % k in s, s.split('\n')[0])
        kill()
    start()
    s = status()
    check('bootcount: 4th start in safe mode', 'SAFE MODE (3 starts failed' in s, s.split('\n')[0])
    check('bootcount: phoenix without nograb.so', phoenix_preload() == 'no')
    kill()
    start()
    s = status()
    check('bootcount: safe start cut off too -> all mods off', 'ALL MODS OFF' in s, s.split('\n')[0])
    c = wait_confirmed()
    check('bootcount: all-mods-off start confirmed', c is not None)
    reboot()
    s = status()
    check('bootcount: then a normal start', 'this start: normal' in s, s.split('\n')[0])
    wait_confirmed()
    check('bootcount: counter 0, no auto marker', 'in a row: 0 (safe mode at 3)' in status())
    say(bootlog(8))


def t_nomods():
    say('[nomods] load %s' % load())
    sh('sh /usr/sbin/dsomod-boot mods once')
    reboot()
    s = status()
    check('nomods: ALL MODS OFF this start', 'ALL MODS OFF' in s, s.split('\n')[0])
    p = procs()
    check('nomods: no bmp2png / date daemon', not re.search(r'bmp2png_daemon|date_daemon', p))
    check('nomods: phoenix without nograb.so', phoenix_preload() == 'no')
    wait_confirmed()
    reboot()
    check('nomods: next start normal', 'this start: normal' in status())
    wait_confirmed()


def keypad_then(keys, wait_pat='input: afg3050_kbd'):
    off = log_size()
    ctl('sh', 'sync; reboot', '15', t=15)
    w = wait_log(wait_pat, off, 400)
    if w is None:
        return None
    time.sleep(1)
    ctl('key', keys, t=30)
    return w


def t_bootkey():
    say('[bootkey] load %s' % load())
    # F1: normal start
    w = keypad_then('help:3000')
    check('bootkey: keypad appeared', w is not None)
    time.sleep(8)
    shot('bootmenu')
    lg = bootlog(4)
    check('bootkey: boot menu opened', 'boot menu' in lg, lg.replace('\n', ' | ')[-160:])
    ctl('key', 'f1', t=30)
    time.sleep(25)
    lg = bootlog(4)
    check('bootkey: F1 = normal start', 'boot menu: Normal start' in lg)
    check('bootkey: phoenix back with nograb.so', phoenix_preload() == 'yes')
    wait_confirmed()
    # F2: safe mode now
    keypad_then('help:3000')
    time.sleep(8)
    ctl('key', 'f2', t=30)
    time.sleep(6)
    shot('safe-now-notice')
    time.sleep(30)
    s = status()
    check('bootkey: F2 = safe mode now', 'SAFE MODE (boot menu)' in s, s.split('\n')[0])
    check('bootkey: phoenix without nograb.so', phoenix_preload() == 'no')
    p = procs()
    check('bootkey: dsomod services stopped', not re.search(r'dsomod (watch|usbkeys|web)|dropbear', p))
    shot('safe-mode-phoenix')
    wait_confirmed()
    reboot()
    check('bootkey: next start normal', 'this start: normal' in status())
    wait_confirmed()


def t_stick():
    say('[stick] load %s' % load())
    o = sh('mount | grep -c /mnt/udisk; touch /mnt/udisk/dsomod_safe && sync && echo made')
    if not check('stick: marker file written to the stick', 'made' in o, o.replace('\n', ' ')):
        return
    reboot()
    time.sleep(40)
    s = status()
    check('stick: safe mode now', 'dsomod_safe file on the USB stick' in s, s.split('\n')[0])
    check('stick: phoenix without nograb.so', phoenix_preload() == 'no')
    o = sh('rm -f /mnt/udisk/dsomod_safe; sync; ls /mnt/udisk/dsomod_safe 2>&1')
    check('stick: marker file removed', 'No such' in o, o)
    wait_confirmed()
    reboot()
    wait_confirmed()
    t0 = time.time()                   # the boot key check ends 50 s after the keypad
    while time.time() - t0 < 300 and 'bootkey' in procs():
        time.sleep(10)
    check('stick: without the file a normal start', 'this start: normal' in status())


def t_arm():
    say('[arm] load %s' % load())
    sh('rm -f /etc/dsomod/boot/t_reverted; sh /usr/sbin/dsomod-boot arm t_arm "touch /etc/dsomod/boot/t_reverted; sync"')
    reboot()
    check('arm: trial start shows the entry', 'armed: t_arm (this start is its trial)' in status())
    kill()
    start()
    o = sh('ls /etc/dsomod/boot/t_reverted /etc/dsomod/boot/pending/ 2>&1')
    check('arm: revert ran after the unconfirmed trial', 't_reverted' in o and 'No such' not in o.split('\n')[0], o.replace('\n', ' '))
    check('arm: entry gone', 't_arm' not in o)
    wait_confirmed()
    sh('rm -f /etc/dsomod/boot/t_reverted; sh /usr/sbin/dsomod-boot arm t_arm "touch /etc/dsomod/boot/t_reverted; sync"')
    reboot()
    wait_confirmed()
    o = sh('ls /etc/dsomod/boot/t_reverted /etc/dsomod/boot/pending/ 2>&1')
    check('arm: confirmed trial: no revert, entry gone', 'No such' in o and 't_arm' not in o.split('\n', 1)[-1], o.replace('\n', ' '))
    reboot()
    o = sh('ls /etc/dsomod/boot/t_reverted 2>&1')
    check('arm: still no revert a start later', 'No such' in o)
    wait_confirmed()


def t_stepguard():
    say('[stepguard] load %s' % load())
    sh('printf "#!/bin/sh\\ncase \\"\\$1\\" in start) sleep 100000 ;; esac\\n" > /etc/init.d/S06safetytest.sh; '
       'chmod 755 /etc/init.d/S06safetytest.sh; sed -i "/^BOOT_STEP_MAX=/d" /etc/dsomod/dsomod.conf; '
       'echo BOOT_STEP_MAX=30 >> /etc/dsomod/dsomod.conf; sync')
    t0 = time.time()
    up = reboot()
    check('stepguard: phoenix still starts', up is not None, '%.0f s (load %s)' % (time.time() - t0, load()))
    lg = bootlog(4)
    check('stepguard: blocking step stopped', 'S06safetytest.sh still running after 30 s: stopped' in lg,
          lg.replace('\n', ' | ')[-160:])
    sh('rm -f /etc/init.d/S06safetytest.sh; sed -i "/^BOOT_STEP_MAX=/d" /etc/dsomod/dsomod.conf; sync')
    wait_confirmed()


def wdlog(n=4):
    return sh('tail -%d /etc/dsomod/watchdog.log 2>/dev/null' % n)


def wait_wdlog(pat, t=240):
    t0 = time.time()
    while time.time() - t0 < t:
        lg = wdlog(6)
        if re.search(pat, lg):
            return time.time() - t0
        time.sleep(5)
    return None


def t_hang():
    """phoenix stopped with SIGSTOP 4 times: restarted, hooks off, then safe mode"""
    say('[hang] load %s' % load())
    sh('sed -i "/^HANG_SECS=/d" /etc/dsomod/dsomod.conf; echo HANG_SECS=20 >> /etc/dsomod/dsomod.conf; '
       ': > /etc/dsomod/watchdog.log; sync')
    reboot()
    wait_confirmed()
    time.sleep(60)
    check('hang: no hang seen in a normal start', 'hung' not in wdlog(20), wdlog(2).replace('\n', ' | '))
    for k in range(1, 5):
        p0 = sh('pidof phoenix')
        sh('kill -STOP %s' % p0.split()[0] if p0 else 'true')
        w = wait_wdlog(r'hangs in a row: %d' % k)
        check('hang %d: seen and stopped' % k, w is not None, '%.0f s, load %s' % (w or 0, load()))
        t0 = time.time()
        p1 = ''
        while time.time() - t0 < 120:
            p1 = sh('pidof phoenix')
            if p1 and p1 != p0:
                break
            time.sleep(5)
        check('hang %d: phoenix running again' % k, p1 and p1 != p0)
        if k == 2:
            check('hang 2: hooks off from now', 'yes' in sh('[ -f /tmp/dsomod-safe-mode ] && echo yes'))
        time.sleep(40)                 # the new phoenix's event loop must be seen first
    s = status()
    check('hang 4: safe mode now', 'SAFE MODE (the watchdog' in s, s.split('\n')[0])
    check('hang 4: phoenix without nograb.so', phoenix_preload() == 'no')
    say(wdlog(6))
    sh('sed -i "/^HANG_SECS=/d" /etc/dsomod/dsomod.conf; sync')
    reboot()
    wait_confirmed()


def hwwd_fed():
    return sh('P=$(cat /tmp/dsomod-hwwd 2>/dev/null); [ -n "$P" ] && kill -0 $P 2>/dev/null && echo fed || echo no')


def wait_status(text, t=40):
    t0 = time.time()
    s = ''
    while time.time() - t0 < t:
        s = status()
        if text in s:
            return s
        time.sleep(3)
    return s


def t_hwwd():
    """HWWD=1: on after the confirmation, off while busy, a restart when not fed"""
    say('[hwwd] load %s' % load())
    sh('sed -i "/^HWWD=/d" /etc/dsomod/dsomod.conf; echo HWWD=1 >> /etc/dsomod/dsomod.conf; sync')
    reboot()
    check('hwwd: start confirmed', wait_confirmed() is not None)
    s = wait_status('hardware watchdog: on')
    check('hwwd: on after the confirmation', 'hardware watchdog: on' in s and hwwd_fed().endswith('fed'))
    sh('touch /tmp/dsomod_phoenix_stopped')        # what dsomod's menu and installers do
    s = wait_status('hardware watchdog: off now')
    check('hwwd: off while phoenix is stopped on purpose', 'off now' in s and hwwd_fed().endswith('no'))
    sh('rm -f /tmp/dsomod_phoenix_stopped')
    s = wait_status('hardware watchdog: on')
    check('hwwd: on again after it', 'hardware watchdog: on' in s)
    off = log_size()
    sh('kill -STOP $(cat /tmp/dsomod-hwwd)')       # alive but no longer feeding
    w = wait_log('Booting Linux', off, 240)
    check('hwwd: the scope restarts when it is not fed', w is not None, '%.0f s' % (w or 0))
    wait_log('init_calibration_result', off, 400)
    check('hwwd: the start after it is confirmed', wait_confirmed() is not None)
    say(bootlog(5))
    sh('sed -i "/^HWWD=/d" /etc/dsomod/dsomod.conf; sync')
    time.sleep(10)
    check('hwwd: off within seconds of HWWD=0', hwwd_fed().endswith('no'))


SWT = ('d=/root/swt; rm -rf $d; mkdir -p $d/src $d/dst; : > $d/list; i=1; while [ $i -le 20 ]; do '
       'echo old$i > $d/dst/f$i; echo new$i > $d/src/f$i; '
       'printf "$d/src/f%s\\t$d/dst/f%s\\town\\n" $i $i >> $d/list; i=$((i+1)); done; sync; '
       'sh /usr/sbin/dsomod-switch stage $d/list')


def swt_count(word):
    """files of /root/swt/dst holding WORD, and leftover .dsomod-new files"""
    o = sh('n=0; i=1; while [ $i -le 20 ]; do [ "$(cat /root/swt/dst/f$i)" = %s$i ] && n=$((n+1)); '
           'i=$((i+1)); done; echo $n $(ls /root/swt/dst | grep -c dsomod-new)' % word)
    return o.split()[-2:] if len(o.split()) >= 2 else ['?', '?']


def t_switch():
    """dsomod-switch, the main package's file switch (RECOVERY.md B1, B2): a
    power cut during the switch -> finished at the next start; a power cut
    after the staging, before the switch -> the old files stay"""
    say('[switch] load %s' % load())
    o = sh(SWT)
    check('switch: 20 files staged', 'staged 20 same 0' in o, o)
    off = log_size()
    ctl('sh', '(DSOMOD_SWITCH_HOLD=7 setsid sh /usr/sbin/dsomod-switch commit >/dev/null 2>&1 &)', '15', t=15)
    check('switch: held after 7 of 20 renames', wait_log('held after 7 renames', off, 120) is not None)
    kill()
    start()
    n, left = swt_count('new')
    check('switch: power cut during the switch: 20 of 20 new after the start', n == '20', n)
    check('switch: no .dsomod-new left', left == '0', left)
    o = sh('sh /usr/sbin/dsomod-switch status')
    check('switch: logged, nothing pending', 'finished a switch cut short (20 files)' in o
          and 'no switch pending' in o, o.replace('\n', ' '))
    o = sh(SWT)
    check('switch: staged again', 'staged 20 same 0' in o, o)
    kill()
    start()
    n, left = swt_count('old')
    check('switch: power cut before the switch: 20 of 20 old', n == '20', n)
    check('switch: staged files removed', left == '0', left)
    o = sh('sh /usr/sbin/dsomod-switch status')
    check('switch: logged, nothing pending', 'removed an install cut short' in o and 'no switch pending' in o,
          o.replace('\n', ' '))
    sh('rm -rf /root/swt')
    wait_confirmed()


def app_state():
    """'phoenix start line', 'stock copy put back' count in the boot log"""
    o = sh("grep -c '^[^#]*\\$APP_REL_NAME *&' /dso/app/app; "
           "sh /usr/sbin/dsomod-boot log | grep -c 'was damaged: stock copy put back'")
    v = [x for x in o.split() if x.isdigit()]
    return (int(v[0]), int(v[1])) if len(v) >= 2 else (-1, -1)


def t_app():
    """B3: a power cut while /dso/app/app is rewritten leaves it empty or cut
    short; the next start must put the stock copy back"""
    say('[app] load %s' % load())
    o = sh('cp -p /dso/app/app /root/app.safety && sync && [ -s /etc/dsomod/app.orig ] && echo saved')
    if not check('app: start script saved, the stock copy is there', 'saved' in o, o):
        return
    for name, cmd in (('empty', ': > /dso/app/app'),
                      ('cut short (200 bytes: APP_REL_NAME= is in, the start line is not)',
                       'head -c 200 /root/app.safety > /dso/app/app')):
        _, before = app_state()
        sh(cmd + '; sync')
        kill()
        start()
        t = wait_confirmed()
        line, after = app_state()
        check('app %s: the start script starts phoenix again' % name, line == 1, str(line))
        check('app %s: logged "stock copy put back"' % name, after > before, '%d -> %d' % (before, after))
        check('app %s: phoenix runs, the start is confirmed' % name,
              t is not None and sh('pidof phoenix') != '', 'confirmed after %s s' % (None if t is None else int(t)))
    # dsomod's own start script again (the stock copy has no hooks)
    sh('cp -p /root/app.safety /dso/app/app.new && sync && mv -f /dso/app/app.new /dso/app/app && sync '
       '&& rm -f /root/app.safety')
    reboot()
    wait_confirmed()
    check('app: back to dsomod\'s start script: hooks on', phoenix_preload() == 'yes')


CLI = ['info', 'oc status', 'feature list', 'logger status', 'bode status', 'curve status', 'plugin list',
       'mqtt status', 'theme', 'colors', 'safe status', 'report short']


def conf_round(what):
    o = sh('sh /root/conf_garbage.sh %s' % what)
    if not check('conf %s: files written' % what, o.startswith(what), o):
        return
    if reboot() is None:
        check('conf %s: the scope starts' % what, False, 'no init_calibration_result')
        return
    t = wait_confirmed()
    check('conf %s: the start is confirmed' % what, t is not None)
    s = status()
    check('conf %s: a normal start (no safe mode)' % what, 'this start: normal' in s, s.split('\n')[0])
    check('conf %s: phoenix runs with the hooks' % what, phoenix_preload() == 'yes')
    check('conf %s: dsomod watch runs' % what, 'dsomod watch' in procs())
    p1 = sh('pidof phoenix')
    time.sleep(40)
    p2 = sh('pidof phoenix')
    check('conf %s: phoenix not restarted in 40 s' % what, p1 != '' and p1 == p2, '%s / %s' % (p1, p2))
    o = sh('for c in %s; do dsomod $c >/dev/null 2>&1 </dev/null; r=$?; [ $r -ge 128 ] && echo "CRASH $c $r"; done; '
           'echo cli-done' % ' '.join('"%s"' % c for c in CLI), t=120)
    check('conf %s: no dsomod command crashes (%d)' % (what, len(CLI)), 'cli-done' in o and 'CRASH' not in o,
          ' '.join(l for l in o.split('\n') if 'CRASH' in l))
    o = sh('dsomod oc status | grep "^running"')
    check('conf %s: the clocks stay at stock' % what, 'stock' in o, o)
    o = sh('dsomod menu --no-stop >/dev/null 2>&1 </dev/null & p=$!; sleep 5; '
           'if kill -0 $p 2>/dev/null; then echo alive; kill -9 $p; else wait $p; echo "ended $?"; fi')
    check('conf %s: the dsomod menu opens' % what, 'alive' in o or 'ended 0' in o, o)
    o = sh('dmesg | grep -ciE "segfault|unhandled page fault|killed process"')
    check('conf %s: no crash in the kernel log' % what, o.strip() == '0', o)


def t_conf():
    """B8: dsomod's settings files damaged (garbage, then empty)"""
    say('[conf] load %s' % load())
    rc, o = ctl('push', '../tests/safety/conf_garbage.sh', '/root/conf_garbage.sh', t=120)
    o = sh('sh /root/conf_garbage.sh save')
    if not check('conf: present files saved', o.startswith('saved'), o):
        return
    conf_round('garbage')
    conf_round('empty')
    o = sh('sh /root/conf_garbage.sh restore; rm -f /root/conf_garbage.sh')
    check('conf: files put back', 'restored' in o, o)
    reboot()
    check('conf: back to normal, confirmed', wait_confirmed() is not None)


def t_usbpull():
    """B13: the stick pulled during a restore's unpacking and during a backup"""
    say('[usbpull] load %s' % load())
    o = sh('mount | grep -c " /mnt/udisk "')
    if not check('usbpull: a stick is mounted', o.strip() == '1', o):
        return
    # a backup of this scope's settings with a 12 MB file, then the scope changed
    o = sh('SER=$(sed -nr "s/.*Serial=([^ \\r]*).*/\\1/p" /cache/system.inf | head -1); '
           'B=/mnt/udisk/dsomod_backup/${SER}_20261209_000000_full; rm -rf /mnt/udisk/dsomod_backup; '
           'head -c 12582912 /dev/urandom > /data/big.bin; mkdir -p $B/info && cp /cache/system.inf $B/info/cache_system.inf '
           '&& tar -czf $B/fs_data.tar.gz -C / data && tar -czf $B/fs_cache.tar.gz -C / cache '
           '&& (cd $B && md5sum fs_data.tar.gz fs_cache.tar.gz info/cache_system.inf > MD5SUMS) && rm /data/big.bin '
           '&& printf "BACKUP=\\nRESTORE=settings calibration\\n" > /mnt/udisk/dsomod_restore.txt '
           '&& echo x >> /cache/gnd.dat && md5sum /cache/gnd.dat > /root/pull.md5 && sync '
           '&& echo 3 > /proc/sys/vm/drop_caches && echo made', t=300)
    if not check('usbpull: backup with a 12 MB file made, the scope changed', 'made' in o, o[-200:]):
        return
    sh('dsomod phoenix-stop')
    off = log_size()
    ctl('sh', '(setsid sh /usr/share/dsomod/restore.sh apply /mnt/udisk > /root/pull.out 2>&1 &)', '15', t=15)
    t0 = time.time()
    while time.time() - t0 < 180 and '[settings] unpacking' not in sh('cat /root/pull.out 2>/dev/null'):
        time.sleep(1)
    rc, o = ctl('usb-unplug', t=30)
    say('  stick pulled: %s' % o.strip().split('\n')[-1])
    t0 = time.time()
    while time.time() - t0 < 300 and sh('ps | grep -c "[r]estore.sh apply"').strip() != '0':
        time.sleep(5)
    o = sh('cat /root/pull.out')
    check('usbpull restore: ended', 'restore.sh apply' not in procs())
    check('usbpull restore: none of the files changed', 'none of the files of settings calibration was changed' in o,
          ' | '.join(o.split('\n')[-4:]))
    o = sh('md5sum -c /root/pull.md5 >/dev/null 2>&1 && echo same; ls /data/big.bin 2>&1 | grep -c "No such"; '
           'ls /cache /data/* 2>/dev/null | grep -c dsomod-new; sh /usr/sbin/dsomod-switch status | head -1; '
           'ls -d /dso/var/run/restore-stage 2>&1 | grep -c "No such"')
    v = o.split('\n')
    check('usbpull restore: the scope as before, nothing half done', len(v) >= 5 and v[0] == 'same' and v[1] == '1'
          and v[2] == '0' and 'no switch pending' in v[3] and v[4] == '1', ' | '.join(v))
    ctl('usb-plug', t=30)
    time.sleep(10)
    sh('rm -rf /mnt/udisk/dsomod_backup /mnt/udisk/dsomod_restore.txt* /mnt/udisk/dsomod_restore*.log /root/pull.*; '
       'sed -i "\\$d" /cache/gnd.dat; sync')
    sh('dsomod phoenix-start')
    # a backup to the stick, pulled while it writes
    o = sh('mount | grep -c " /mnt/udisk "')
    if not check('usbpull: the stick is back', o.strip() == '1', o):
        return
    ctl('sh', '(setsid sh -c "sh /usr/share/dsomod/backup.sh full /mnt/udisk; echo exit=\\$?" > /root/pull.out 2>&1 &)',
        '15', t=15)
    time.sleep(25)
    rc, o = ctl('usb-unplug', t=30)
    t0 = time.time()
    while time.time() - t0 < 300 and 'backup.sh full' in procs():
        time.sleep(5)
    o = sh('tail -3 /root/pull.out')
    check('usbpull backup: ended after the stick was pulled', 'backup.sh full' not in procs(), o.replace('\n', ' | '))
    check('usbpull backup: says it is not complete, exit 1', 'NOT complete' in o and 'exit=1' in o)
    check('usbpull backup: phoenix runs on', sh('pidof phoenix') != '')
    ctl('usb-plug', t=30)
    time.sleep(10)
    o = sh('mount | grep -c " /mnt/udisk "; ls /mnt/udisk >/dev/null && echo readable; '
           'rm -rf /mnt/udisk/dsomod_backup /root/pull.out; sync')
    check('usbpull: the stick mounts and reads again', 'readable' in o, o.replace('\n', ' '))


TESTS = {'normal': t_normal, 'safe-once': t_safe_once, 'bootcount': t_bootcount, 'nomods': t_nomods,
         'bootkey': t_bootkey, 'stick': t_stick, 'arm': t_arm, 'stepguard': t_stepguard,
         'hang': t_hang, 'hwwd': t_hwwd, 'switch': t_switch, 'app': t_app, 'conf': t_conf,
         'usbpull': t_usbpull}


def main():
    global I, SHOTS
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('-i', type=int, default=10, help='emulator instance (default 10)')
    ap.add_argument('--shots', help='folder for screenshots (default: none)')
    ap.add_argument('tests', nargs='+', choices=list(TESTS) + ['all'])
    a = ap.parse_args()
    I, SHOTS = a.i, a.shots
    if not running():
        sys.exit('instance %d is not running' % I)
    names = list(TESTS) if 'all' in a.tests else a.tests
    t0 = time.time()
    for n in names:
        TESTS[n]()
    bad = [r for r in RESULTS if not r[1]]
    say('\n%d checks, %d failed, %.0f min, load %s' % (len(RESULTS), len(bad), (time.time() - t0) / 60, load()))
    for r in bad:
        say('  FAIL  %s  %s' % (r[0], r[2]))
    sys.exit(1 if bad else 0)


if __name__ == '__main__':
    main()
