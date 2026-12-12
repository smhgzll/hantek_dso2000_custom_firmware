#!/usr/bin/env python3
"""Test: dsomod cal check (src/dsomod/calcheck.c; docs/CALIBRATION.md) on
the emulator's test signals, whose levels are known exactly: the model's
front end is ideal (suniv/README.md), so every step must come out within
0.5 %, and what the check is told wrong must show as wrong.

Needs a headless suniv emulator with the dsomod install. Run inside the
container, from custom_fw/emu:

  podman exec dsomod-suniv python3 suniv/tests/cal_check.py
  (another instance: podman exec -e SUNIV_B=build/suniv3 dsomod-suniv3 ...)

The signals are set through QMP (/machine/fpga sine-mv, square-mv,
freq-millihz) and put back at the end:
  - CH1 sine 3 Vpp, told 3 Vpp: the 500 mV and 1 V steps, rc 0
  - CH1 sine 10 mVpp: the 2 mV and 5 mV steps
  - CH2 square 0..2 V at 1.013 kHz as a 1 V "DC" (its mean; the emulator has
    no DC source, and at 1 kHz the model's square is high for 13 of 25
    samples at 10 ms/div): the 500 mV and 1 V steps
  - told 1.1 V instead: about -9 %, "beyond the limit", rc 1
  - CH1 3 Vpp told 1 Vpp: the 200 mV step clips, rc 1
  - CH2 at 0 V, told 0: all 12 steps, offset within 0.02 div
  - CH2 off: the CH1 check still runs and says "CH2 off"
  - killed while it runs (a 12-step 0 V check): rc 2, "cancelled"
  - a wrong channel: rc 2
After every run phoenix's settings (scale, coupling, time base, trigger)
must be as they were. CSV files the runs leave on the emulated stick are
moved to /tmp. Exit status: the number of failed checks.
"""
import os, re, sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
import sunivctl as S   # noqa: E402

FPGA = '/machine/fpga'
PROPS = ('gen-to', 'sine-mv', 'square-mv', 'freq-millihz')
SETTINGS = (':CHANnel1:SCALe', ':CHANnel2:SCALe', ':CHANnel1:COUPling', ':CHANnel2:COUPling',
            ':CHANnel1:DISPlay', ':CHANnel2:DISPlay', ':TIMebase:SCALe', ':TRIGger:SWEep',
            ':TRIGger:EDGe:SOURce', ':TRIGger:EDGe:LEVel', ':ACQuire:POINts', ':RUNning')
ROW = re.compile(r'^  (\d+ m?V)\s+(\S+)\s+(-?[\d.]+ [mu]?V)\s+([+-][\d.]+) (%|div)(.*)$', re.M)
FAILS = []


def check(name, ok, detail=''):
    print('%s  %s%s' % ('PASS' if ok else 'FAIL', name, ('  (%s)' % detail) if detail else ''))
    sys.stdout.flush()
    if not ok:
        FAILS.append(name)


def sh(c, cmd, timeout=60):
    rc, out = c.sh(cmd, timeout)
    return out


def prop(name, value=None):
    if value is None:
        return S.qmp('qom-get', path=FPGA, property=name).get('return')
    S.qmp('qom-set', path=FPGA, property=name, value=value)


def settings(c):
    out = sh(c, '; '.join('dsomod scpi "%s?"' % q for q in SETTINGS), 120)
    # the answers are the last len(SETTINGS) lines (the echo of the long
    # command line comes first)
    lines = [l.strip() for l in out.strip().splitlines() if l.strip()]
    return lines[-len(SETTINGS):]


def csv_files(c):
    """the check's CSV files on the stick (ls colours its output on the console)"""
    out = sh(c, 'for f in /mnt/udisk/dsomod_calcheck_*.csv; do [ -e "$f" ] && echo "F:$f"; done')
    return set(re.findall(r'^F:(/mnt/udisk/dsomod_calcheck_\d+\.csv)\s*$', out, re.M))


def run(c, args, timeout=600):
    out = sh(c, 'dsomod cal check %s 2>&1; echo rc=$?' % args, timeout)
    m = re.search(r'^rc=(\d+)\s*$', out, re.M)
    rows = [(r[0], r[2], float(r[3]), r[4], r[5].strip()) for r in ROW.findall(out)]
    return (int(m.group(1)) if m else -1), rows, out


def last(out):
    lines = [l for l in out.strip().splitlines() if l.strip()]
    return lines[-2] if len(lines) > 1 else out.strip()[-120:]


def gain_case(c, name, args, steps, s0):
    rc, rows, out = run(c, args)
    ok = rc == 0 and [r[0] for r in rows] == steps and all(abs(r[2]) < 0.5 and r[3] == '%' for r in rows)
    check(name, ok, '; '.join('%s %+.2f %%' % (r[0], r[2]) for r in rows) or last(out))
    check(name + ': settings put back', settings(c) == s0)


def main():
    c = S.Console()
    S.login(c)
    p0 = {k: prop(k) for k in PROPS}
    if any(v is None for v in p0.values()):
        print('FAIL  the FPGA model does not answer QMP (%s)' % p0)
        return 1
    s0 = settings(c)
    if len(s0) != len(SETTINGS) or not all(s0):
        print('FAIL  phoenix does not answer SCPI: %s' % s0)
        return 1
    csv0 = csv_files(c)
    try:
        prop('gen-to', 0)                           # the test signals, not the generator
        prop('freq-millihz', 1000000)
        prop('sine-mv', 1500)
        gain_case(c, 'CH1 sine 3 Vpp', '1 3 sine', ['500 mV', '1 V'], s0)
        prop('sine-mv', 5)
        gain_case(c, 'CH1 sine 10 mVpp', '1 10m sine', ['2 mV', '5 mV'], s0)
        prop('sine-mv', 1500)

        prop('square-mv', 2000)
        prop('freq-millihz', 1013000)
        gain_case(c, 'CH2 1 V (a square\'s mean)', '2 1', ['500 mV', '1 V'], s0)
        rc, rows, out = run(c, '2 1.1 --limit 5')
        check('a wrong reference is reported', rc == 1 and len(rows) == 2 and
              all(-10 < r[2] < -8 and 'beyond the limit' in r[4] for r in rows),
              '; '.join('%s %+.2f %%' % (r[0], r[2]) for r in rows) or last(out))
        prop('freq-millihz', 1000000)

        rc, rows, out = run(c, '1 1 sine')
        check('a clipped step is reported', rc == 1 and any('CLIPPED' in r[4] for r in rows), last(out))

        prop('square-mv', 0)
        rc, rows, out = run(c, '2 0', 900)
        check('0 V: 12 steps, offsets within 0.02 div', rc == 0 and len(rows) == 12 and
              all(r[3] == 'div' and abs(r[2]) <= 0.02 for r in rows), '%d rows, %s' % (len(rows), last(out)))
        check('0 V: settings put back', settings(c) == s0)
        prop('square-mv', p0['square-mv'])

        sh(c, 'dsomod scpi ":CHANnel2:DISPlay OFF"')
        rc, rows, out = run(c, '1 3 sine')
        check('CH2 off: the check runs and says so', rc == 0 and 'CH2 off' in out and len(rows) == 2, last(out))
        sh(c, 'dsomod scpi ":CHANnel2:DISPlay %s"' % s0[SETTINGS.index(':CHANnel2:DISPlay')])

        out = sh(c, 'dsomod cal check 1 0 > /tmp/cc.log 2>&1 & p=$!; sleep 12; kill $p; '
                    'wait $p; echo rc=$?; cat /tmp/cc.log', 120)
        m = re.search(r'^rc=(\d+)\s*$', out, re.M)
        check('killed: rc 2, cancelled', bool(m) and m.group(1) == '2' and 'cancelled' in out, last(out))
        check('killed: settings put back', settings(c) == s0)

        rc, rows, out = run(c, '3 1')
        check('a wrong channel is refused', rc == 2 and 'usage' in out, last(out))
    finally:
        for k in PROPS:
            prop(k, p0[k])
        check('FPGA test signals put back', {k: prop(k) for k in PROPS} == p0)
        new = csv_files(c) - csv0
        if new:
            sh(c, 'mv %s /tmp/; sync' % ' '.join(sorted(new)))
        print('%d CSV file(s) from the runs moved to /tmp' % len(new))
    print('%d check(s) failed' % len(FAILS) if FAILS else 'all checks passed')
    return len(FAILS)


if __name__ == '__main__':
    sys.exit(main())
