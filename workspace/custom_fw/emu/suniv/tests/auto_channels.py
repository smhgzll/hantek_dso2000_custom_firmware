#!/usr/bin/env python3
"""Test: Auto finds a signal on a channel that is off (nograb.so,
src/dsomod/pauto.c; docs/TRIGGER.md, "Auto and channels that are off").

Needs a headless suniv emulator with the dsomod install. Run inside the
container, from custom_fw/emu:

  podman exec dsomod-suniv python3 suniv/tests/auto_channels.py
  (another instance: podman exec -e SUNIV_B=build/suniv3 dsomod-suniv3 ...)

The signal is the scope's own generator, with a cable to CH1, CH2 or none
(/machine/fpga gen-to); the emulator's test signals are switched off
meanwhile. For each pair of channels that are on, Auto (:AUToset, which runs
the same code as the key) must end with the channels and the trigger source
that are expected. Auto's Source stands on Only Display, as after every
start. The channels, the time base and the generator's switch are put
back. About a minute. Exit status: the number of failed checks.
"""
import os, sys, time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
import sunivctl as S   # noqa: E402

FPGA = '/machine/fpga'
PROPS = ('gen-to', 'sine-mv', 'square-mv')
KEEP = (':CHANnel1:DISPlay', ':CHANnel2:DISPlay', ':TIMebase:SCALe', ':DDS:SWITch', ':DDS:FREQ')
# signal on, CH1 and CH2 before, both after, the source (None: not looked at)
CASES = ((1, '00', '10', 1), (1, '10', '10', 1), (1, '11', '10', 1), (2, '10', '01', 2), (2, '00', '01', 2),
         (0, '00', '10', None), (0, '01', '01', None), (0, '10', '10', None), (0, '11', '10', None))
FAILS = []


def check(name, ok, detail=''):
    print('%s  %s%s' % ('PASS' if ok else 'FAIL', name, ('  (%s)' % detail) if detail else ''))
    sys.stdout.flush()
    if not ok:
        FAILS.append(name)


def prop(name, value=None):
    if value is None:
        return S.qmp('qom-get', path=FPGA, property=name).get('return')
    S.qmp('qom-set', path=FPGA, property=name, value=value)


def ask(c, qs):
    rc, out = c.sh('; '.join('dsomod scpi "%s?"' % q for q in qs), 60)
    return [l.strip() for l in out.strip().splitlines() if l.strip()][-len(qs):]


def tell(c, cmds):
    c.sh('; '.join('dsomod scpi "%s" > /dev/null' % x for x in cmds), 60)


def run(c):
    tell(c, (':DDS:TYPE SINE', ':DDS:FREQ 1000', ':DDS:AMP 1', ':DDS:OFFSet 0', ':DDS:SWITch ON', ':RUNning ON'))
    prop('sine-mv', 0)
    prop('square-mv', 0)
    for sig, before, after, src in CASES:
        prop('gen-to', sig)
        tell(c, [':CHANnel1:DISPlay ON', ':CHANnel2:DISPlay ON'] +
             [':CHANnel%d:DISPlay %s' % (i + 1, 'OFF' if before[i] == '0' else 'ON') for i in (0, 1)])
        time.sleep(0.5)
        was = ''.join(ask(c, KEEP[:2]))
        tell(c, (':AUToset',))
        last, same, t0 = None, 0, time.time()
        while same < 3 and time.time() - t0 < 30:
            time.sleep(0.7)
            now = ask(c, KEEP[:3] + (':TRIGger:EDGE:SOURce',))
            same = same + 1 if now == last else 0
            last = now
        name = 'signal on %s, on before: %s' % (('neither', 'CH1', 'CH2')[sig], {'00': 'none', '10': 'CH1', '01': 'CH2', '11': 'both'}[before])
        check(name, was == before and ''.join(last[:2]) == after and (src is None or last[3] == 'CHANnel%d' % src), '%s -> %s' % (was, ' '.join(last)))


def main():
    c = S.Console()
    p0 = {k: prop(k) for k in PROPS}
    s0 = ask(c, KEEP)
    try:
        run(c)
    finally:
        for k in PROPS:
            prop(k, p0[k])
        tell(c, ['%s %s' % (q, {'0': 'OFF', '1': 'ON'}.get(v, v) if q.endswith('DISPlay') else v) for q, v in zip(KEEP, s0)])
    print('%d check(s) failed' % len(FAILS) if FAILS else 'all checks passed')
    return len(FAILS)


if __name__ == '__main__':
    sys.exit(main())
