#!/usr/bin/env python3
"""Emulator test of the trigger additions (src/dsomod/trig.c, docs/TRIGGER.md):
pattern codes over phoenix's SCPI and the software-qualified capture (zone and
measurement tests), with the emulator's test signals (CH1 1 kHz sine 1.5 V,
CH2 square). Tested against the emulator's own FPGA model.

Run inside the emulator's container, from custom_fw/emu:
  podman exec -e SUNIV_B=build/suniv8 dsomod-suniv8 \\
      python3 /work/custom_fw/tests/instruments/trig_test.py
Exit status: failed checks. It leaves the trigger on Edge, Auto, running.
"""
import os
import re
import sys
import time

sys.path.insert(0, '/work/custom_fw/emu/suniv')
import sunivctl as S   # noqa: E402

FAILS = []


def check(name, ok, detail=''):
    print('%s  %s%s' % ('PASS' if ok else 'FAIL', name, ('  (%s)' % detail) if detail else ''))
    if not ok:
        FAILS.append(name)


def sh(c, cmd, timeout=60):
    rc, out = c.sh(cmd, timeout)
    return out


def scpi(c, cmd):
    """last line of the answer (phoenix prints debug lines on the console)"""
    out = sh(c, "dsomod scpi '%s'" % cmd).strip().splitlines()
    return out[-1].strip() if out else ''


def state(c, path):
    return dict(re.findall(r'^(\w+)=(.*)$', sh(c, 'cat %s 2>/dev/null' % path), re.M))


def setup(c):
    for cmd in (':TRIGger:MODE EDGE', ':TRIGger:EDGe:SOURce CHANnel1', ':TRIGger:EDGe:SLOPe RISing',
                ':TRIGger:EDGe:LEVel 0', ':TRIGger:SWEep AUTO', ':CHANnel1:SCALe 1', ':CHANnel1:OFFSet 0',
                ':ACQuire:POINts 4000', ':TIMebase:SCALe 2e-4', ':TIMebase:POSition 0',
                ':CURSor:MODE MANual', ':CURSor:MANual:SOURce CHANnel1', ':RUNning ON'):
        scpi(c, cmd)
    time.sleep(2)


def box(c, ax, bx, ay, by):
    """cursor positions in phoenix's pixels (X: 384 = the centre, 50 per division)"""
    for k, v in (('AX', ax), ('BX', bx), ('AY', ay), ('BY', by)):
        scpi(c, ':CURSor:MANual:%s %d' % (k, v))
    time.sleep(1)


def qualify(c, mode, secs):
    """dsomod trig qualify run MODE, stopped after secs: (rc, state)"""
    # busybox has no timeout(1): a sleeping subshell sends the TERM
    out = sh(c, 'dsomod trig qualify run %s & p=$!; (sleep %d; kill -TERM $p 2>/dev/null) & k=$!; '
                'wait $p; r=$?; kill $k 2>/dev/null; echo rc=$r' % (mode, secs), secs + 40)
    m = re.search(r'rc=(\d+)', out)
    return (int(m.group(1)) if m else -1), state(c, '/tmp/dsomod-qual.state'), out


def singles(out):
    """what ins_single said on stderr: lost answers, presses made again"""
    for line in re.findall(r'^Single: .*$', out, re.M):
        print('      ' + line)


def run(c):
    # -- pattern codes
    scpi(c, ':TRIGger:MODE PATTern')
    t0 = time.time()
    out = sh(c, 'dsomod trig menu-pattern 1 F')
    took = time.time() - t0
    check('menu-pattern answers at once (no SCPI in the menu command)', 'Pattern CH1: F' in out and took < 5,
          '%.1f s' % took)
    time.sleep(3)
    check('phoenix took CH1 F', scpi(c, ':TRIGger:PATTern:PATTern?').startswith('F,'),
          scpi(c, ':TRIGger:PATTern:PATTern?'))
    sh(c, 'dsomod trig pattern 2 D')
    check('dsomod trig pattern 2 D', scpi(c, ':TRIGger:PATTern:PATTern?') == 'F,D',
          scpi(c, ':TRIGger:PATTern:PATTern?'))
    st = state(c, '/tmp/dsomod-pattern.state')
    check('pattern state file', st.get('PAT1') == 'F' and st.get('PAT2') == 'D', str(st))
    sh(c, 'dsomod trig pattern 1 H; dsomod trig pattern 2 H')

    # -- zone tests: CH1's sine rises through 0 V at the trigger (the centre)
    setup(c)
    box(c, 384, 409, 174, 184)          # 0 .. +100 us right of the centre, 0.3 .. 0.5 V: the sine goes there
    cur = [scpi(c, ':CURSor:MANual:%sValue?' % k) for k in ('AX', 'BX', 'AY', 'BY')]
    print('      cursors AX BX AY BY: %s' % ' '.join(cur))
    rc, st, out = qualify(c, 'zin', 60)
    singles(out)
    check('zone in, box on the trace: found at the first try', rc == 0 and st.get('FOUND') == '1' and st.get('TRIES') == '1',
          st.get('MSG', ''))
    check('the scope stays stopped on it', scpi(c, ':RUNning?') == 'OFF')
    check('the sweep goes back', scpi(c, ':TRIGger:SWEep?').upper().startswith('AUTO'), scpi(c, ':TRIGger:SWEep?'))
    scpi(c, ':RUNning ON')
    rc, st, out = qualify(c, 'zout', 25)
    check('zone out, box on the trace: never (stopped)', st.get('FOUND') == '0' and int(st.get('TRIES', '0')) >= 2,
          '%s tries, %s' % (st.get('TRIES'), st.get('MSG', '')))
    singles(out)
    check('it runs again after a stop', scpi(c, ':RUNning?') == 'ON')
    box(c, 359, 384, 174, 184)          # -100 .. 0 us: the sine is below 0 V there
    rc, st, out = qualify(c, 'zout', 60)
    singles(out)
    check('zone out, box beside the trace: found at the first try', st.get('FOUND') == '1' and st.get('TRIES') == '1',
          st.get('MSG', ''))
    scpi(c, ':RUNning ON')
    rc, st, out = qualify(c, 'zin', 25)
    singles(out)
    check('zone in, box beside the trace: never (stopped)', st.get('FOUND') == '0' and int(st.get('TRIES', '0')) >= 2,
          '%s tries, %s' % (st.get('TRIES'), st.get('MSG', '')))
    tries = [int(x) for x in re.findall(r'^(\d+)\t', out, re.M)]
    ms = [int(x) for x in re.findall(r'^\d+\t(\d+) ms', out, re.M)]
    if len(ms) > 1:
        gaps = [b - a for a, b in zip(ms, ms[1:])]
        print('      zone: %d tries, %d..%d ms between captures' % (len(tries), min(gaps), max(gaps)))

    # -- measurement test: the sine's amplitude changes while it runs
    scpi(c, ':RUNning ON')
    sh(c, '(dsomod trig qualify run m5 > /tmp/qm.txt 2>&1 &)')
    time.sleep(10)
    st = state(c, '/tmp/dsomod-qual.state')
    check('meas 5%: ideal signals, nothing found yet', st.get('FOUND') == '0' and int(st.get('TRIES', '0')) >= 2,
          '%s tries' % st.get('TRIES'))
    S.qmp('qom-set', path='/machine/fpga', property='sine-mv', value=1000)
    for _ in range(60):
        time.sleep(1)
        st = state(c, '/tmp/dsomod-qual.state')
        if st.get('FOUND') == '1' or 'PID' in st and not sh(c, 'kill -0 %s 2>/dev/null && echo alive' % st['PID']).count('alive'):
            break
    time.sleep(1)
    st = state(c, '/tmp/dsomod-qual.state')     # the job may have ended after the read above
    S.qmp('qom-set', path='/machine/fpga', property='sine-mv', value=1500)
    check('meas 5%: found after the amplitude changed', st.get('FOUND') == '1', st.get('MSG', ''))
    print('      %s' % sh(c, 'cat /tmp/qm.txt | tail -1; rm -f /tmp/qm.txt').strip().splitlines()[-1:])
    scpi(c, ':RUNning ON')


def main():
    c = S.Console()
    S.login(c)
    S.qmp('qom-set', path='/machine/fpga', property='gen-to', value=0)    # CH1: the test sine, not the generator
    try:
        run(c)
    finally:
        sh(c, 'dsomod trig qualify off; dsomod scpi ":TRIGger:MODE EDGE"; dsomod scpi ":RUNning ON"')
    print('%d check(s) failed' % len(FAILS) if FAILS else 'all checks passed')
    return len(FAILS)


if __name__ == '__main__':
    sys.exit(main())
