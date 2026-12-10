#!/usr/bin/env python3
"""golden.py - one flash image with the current dsomod, installed as a user
installs it, to start every emulator instance from.

  python3 -I suniv/golden.py make [--pkgs DIR] [-i N]
  python3 -I suniv/golden.py use N [N ...]

make  boots a fresh copy of the stock dump as instance N (default 12, so it
      does not touch the instances in use), installs the network kernel
      package and then the main package from DIR (default ../out) through
      Utility > Update (suniv/tools/upkrun.py), waits for a confirmed start,
      and keeps the flash as build/golden/nand.bin, with build/golden/INFO.
use   build/sunivN/nand.bin <- build/golden/nand.bin, for each N; an old
      image is kept as nand.bin.prev. The instance must be stopped.

Run it on the PC from emu/ (Pillow and mtools, as upkrun.py). The image keeps
the default EEPROM of the machine; an instance started with EEPROM=1 uses its
own build/sunivN/eeprom.bin. Its model is DSO2D15, as suniv/README.md says (the
D models' generator for the Bode plot, Arb and the curve tracer); the dump's
own /cache/system.inf stays as /cache/system.inf.dso2c10.
"""
import argparse, glob, hashlib, os, shutil, subprocess, sys, time

EMU = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
sys.path.insert(0, os.path.join(EMU, 'suniv', 'tools'))
import upkrun  # noqa: E402

GOLD = os.path.join(EMU, 'build', 'golden')


def say(*a):
    print(*a, flush=True)


def running(name):
    r = subprocess.run(['podman', 'ps', '--format', '{{.Names}}'], capture_output=True, text=True)
    return name in r.stdout.split()


def sh(e, cmd, t=60):
    """CMD's output in the guest, without the echoed command line"""
    rc, out = e.ctl('sh', 'echo @@B""@@; ' + cmd, str(t), t=t)
    lines = out.split('\n')
    if '@@B@@' in lines:
        lines = lines[len(lines) - lines[::-1].index('@@B@@'):]
    return '\n'.join(l for l in lines if '__RC=' not in l).strip()


def md5(p):
    h = hashlib.md5()
    with open(p, 'rb') as f:
        for b in iter(lambda: f.read(1 << 20), b''):
            h.update(b)
    return h.hexdigest()


def install(e, upk, done, t=900):
    """UPK through the Update menu; True when DONE and the next start were seen"""
    off = e.log_size()
    r = subprocess.run([sys.executable, '-I', os.path.join(EMU, 'suniv', 'tools', 'upkrun.py'),
                        '-i', e.b.replace('build/suniv', '') or '1', upk], cwd=EMU)
    if r.returncode:
        return False
    if done and not e.wait_log(done, off, t):
        say('golden: no "%s"' % done)
        return False
    if not e.wait_log(r'(?s)Booting Linux.*init_calibration_result', off, t):
        say('golden: the scope did not start again after %s' % os.path.basename(upk))
        return False
    return True


def make(a):
    pk = os.path.realpath(a.pkgs)
    knet = os.path.join(pk, 'dso3kb_dsomod_kernel_net.upk')
    main = [p for p in glob.glob(os.path.join(pk, 'dso3kb_dsomod_[0-9]*.upk'))]
    if not os.path.isfile(knet) or len(main) != 1:
        say('golden: %s needs dso3kb_dsomod_kernel_net.upk and one main package (found %d)' % (pk, len(main)))
        return 1
    main = main[0]
    e = upkrun.Emu(a.i)
    if running(e.name):
        say('golden: %s runs already; stop it or choose another -i' % e.name)
        return 1
    subprocess.run(['sh', os.path.join(EMU, '..', 'tests', 'safety', 'mkstick.sh'), e.img, '256'],
                   check=True, stdout=subprocess.DEVNULL)
    env = dict(os.environ, INSTANCE=str(a.i), USB='1', FRESH='1')
    for k in ('KERNEL', 'EEPROM', 'NAND', 'USBNET', 'FX2LA', 'QEMU_BIN', 'QEMU_EXTRA', 'APPEND'):
        env.pop(k, None)
    say('golden: instance %d, a fresh stock image' % a.i)
    subprocess.run(['suniv/run.sh', '--headless'], cwd=EMU, env=env, check=True,
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    if not e.wait_log('init_calibration_result', 0, 600):
        say('golden: the stock image did not start')
        return 1
    time.sleep(20)
    say('golden: the network kernel package')
    if not install(e, knet, None):
        return 1
    if 'ipv4' not in sh(e, 'ls /proc/sys/net'):
        say('golden: the network kernel is not running')
        return 1
    time.sleep(20)
    say('golden: %s' % os.path.basename(main))
    if not install(e, main, 'dsomod-install: Done'):
        return 1
    t0 = time.time()
    while time.time() - t0 < 600:
        if 'confirmed: yes' in sh(e, 'sh /usr/sbin/dsomod-boot status'):
            break
        time.sleep(10)
    else:
        say('golden: the start after the install was not confirmed')
        return 1
    sh(e, '[ -f /cache/system.inf.dso2c10 ] || cp /cache/system.inf /cache/system.inf.dso2c10; '
          'sed -i "s/^\\(\\s*Model=\\).*/\\1DSO2D15/" /cache/system.inf; sync')
    model = sh(e, "sed -n 's/^[[:space:]]*Model=//p' /cache/system.inf | tr -d '\\r'").split('\n')[0]
    if model != 'DSO2D15':
        say('golden: the model is %r, not DSO2D15' % model)
        return 1
    ver = sh(e, 'dsomod version').split('\n')[0]
    hooks = sh(e, 'P=$(pidof phoenix | cut -d" " -f1); grep -q nograb /proc/$P/maps && echo on || echo off')
    say('golden: %s, hooks %s' % (ver, hooks))
    sh(e, 'sync; sync')
    e.ctl('quit', t=30)
    for _ in range(60):
        if not running(e.name):
            break
        time.sleep(1)
    os.makedirs(GOLD, exist_ok=True)
    shutil.copyfile(os.path.join(EMU, e.b, 'nand.bin'), os.path.join(GOLD, 'nand.bin.new'))
    os.replace(os.path.join(GOLD, 'nand.bin.new'), os.path.join(GOLD, 'nand.bin'))
    with open(os.path.join(GOLD, 'INFO'), 'w') as f:
        f.write('made %s on instance %d\n' % (time.strftime('%Y-%m-%d %H:%M'), a.i))
        f.write('dsomod: %s (hooks %s), model %s\n' % (ver, hooks, model))
        for p in (knet, main):
            f.write('%s  %s\n' % (md5(p), os.path.basename(p)))
    say('golden: build/golden/nand.bin')
    return 0


def use(a):
    src = os.path.join(GOLD, 'nand.bin')
    if not os.path.isfile(src):
        say('golden: no build/golden/nand.bin yet (golden.py make)')
        return 1
    rc = 0
    for n in a.n:
        e = upkrun.Emu(n)
        if running(e.name):
            say('golden: %s runs; not changed' % e.name)
            rc = 1
            continue
        d = os.path.join(EMU, e.b)
        os.makedirs(d, exist_ok=True)
        dst = os.path.join(d, 'nand.bin')
        if os.path.exists(dst):
            os.replace(dst, dst + '.prev')
        shutil.copyfile(src, dst + '.new')
        os.replace(dst + '.new', dst)
        say('golden: %s/nand.bin%s' % (e.b, ' (the old one: nand.bin.prev)' if os.path.exists(dst + '.prev') else ''))
    return rc


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    sp = ap.add_subparsers(dest='cmd', required=True)
    m = sp.add_parser('make')
    m.add_argument('--pkgs', default=os.path.join(EMU, '..', 'out'))
    m.add_argument('-i', type=int, default=12)
    u = sp.add_parser('use')
    u.add_argument('n', type=int, nargs='+')
    a = ap.parse_args()
    return make(a) if a.cmd == 'make' else use(a)


if __name__ == '__main__':
    sys.exit(main())
