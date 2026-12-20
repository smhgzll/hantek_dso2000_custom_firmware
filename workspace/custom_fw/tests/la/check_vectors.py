#!/usr/bin/env python3
"""check_vectors.py - the logic analyzer's decoders against the test vectors.

  python3 -I tests/la/check_vectors.py [VECDIR]

Makes the vectors with gen_vectors.py (into a temporary folder, or VECDIR),
then decodes each one twice where a decoder exists:
  scope  src/dsomod/la_decode.c built for the PC with dec_host.c (cc):
         UART, I2C, SPI
  web    the web page's decoders in src/dsomod/web_index.html (node):
         UART, I2C, SPI, CAN, LIN, DMX512, 1-Wire, I2S, TDM, Manchester, PWM
and compares what they found with the vector's "expect": every item, in
order, with its values, its verdicts and its start time (within "tol_s").
Exit status: the number of failed checks.
"""
import json, os, shutil, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.normpath(os.path.join(HERE, '..', '..', 'src', 'dsomod'))
FAILS = 0


def say(*a):
    print(*a, flush=True)


# ---------------------------------------------------------------- normalizing
# each decoder's annotations -> items like the vector's "expect" (t in seconds)

def n_uart(ann, rate):
    return [dict(t=a['s'] / rate, type='byte', value=a['v'], ok=a['kind'] == 'data')
            for a in ann if a['kind'] in ('data', 'error')]


def n_i2c(ann, rate):
    out, first = [], False
    for a in ann:
        t = a['s'] / rate
        if a['kind'] in ('start', 'stop'):
            out.append(dict(t=t, type=a['kind']))
            first = a['kind'] == 'start'
        elif first:
            out.append(dict(t=t, type='addr', addr=a['v'] >> 1, read=bool(a['v'] & 1), ack=a['kind'] == 'addr'))
            first = False
        else:
            out.append(dict(t=t, type='byte', value=a['v'], ack=a['kind'] == 'data'))
    return out


def n_spi(ann, rate):
    return [dict(t=a['s'] / rate, type='byte', value=a['v']) for a in ann if a['kind'] == 'data']


def n_can(ann, rate):
    out, f = [], None
    for a in ann:
        t, x = a['s'] / rate, a['text']
        if x == 'SOF':
            f = dict(t=t, type='frame', data=[])
            out.append(f)
        elif f is None:
            continue
        elif a['kind'] == 'addr':
            f.update(id=a['v'], ext='EXT' in x, rtr='RTR' in x)
        elif x.startswith('DLC'):
            f['dlc'] = a['v']
        elif x.startswith('CRC'):
            f.update(crc=a['v'], crc_ok=a['kind'] != 'error')
        elif x in ('ACK', 'NAK'):
            f['ack'] = x == 'ACK'
        elif a['kind'] == 'data' and 'crc' not in f:
            f['data'].append(a['v'])
    return out


def n_lin(ann, rate):
    out, f = [], None
    for a in ann:
        t, x = a['s'] / rate, a['text']
        if x == 'BREAK':
            out.append(dict(t=t, type='break'))
            f = dict(t=t, type='frame', data=[])
        elif f is None:
            continue
        elif x.startswith('SYNC'):
            f['sync_ok'] = a['kind'] != 'error'
        elif x.startswith('ID'):
            f.update(id=a['v'], pid_ok=a['kind'] == 'addr')
        elif x.startswith('CHK'):
            f.update(checksum=a['v'], ok=not x.endswith('!'),
                     checksum_model='classic' if 'classic' in x else 'enhanced')
            out.append(f)
            f = None
        else:
            f['data'].append(a['v'])
    return out


def n_dmx(ann, rate):
    out, slot = [], 0
    for a in ann:
        t = a['s'] / rate
        if a['text'] == 'BREAK':
            out.append(dict(t=t, type='break'))
            slot = 0
        else:
            out.append(dict(t=t, type='slot', slot=slot, value=a['v']))
            slot += 1
    return out


def n_onewire(ann, rate):
    out, rom = [], None
    for i, a in enumerate(ann):
        t, x = a['s'] / rate, a['text']
        if x == 'RESET':
            out.append(dict(t=t, type='reset'))
            if i + 1 >= len(ann) or ann[i + 1]['text'] != 'PRESENCE':
                out.append(dict(t=t, type='no-presence'))
            rom = None
        elif x == 'PRESENCE':
            out.append(dict(t=t, type='presence'))
        else:
            out.append(dict(t=t, type='byte', value=a['v']))
            if x.endswith('Read ROM') or x.endswith('Match ROM'):
                rom = []
            elif rom is not None:
                rom.append(a['v'])
                if x.startswith('ROM CRC'):
                    out.append(dict(t=a['e'] / rate, type='rom', rom=rom, crc_ok=a['kind'] == 'stop'))
                    rom = None
    return out


def n_i2s(ann, rate):
    return [dict(t=a['s'] / rate, type='word', ch='R' if a['ch'] else 'L', value=a['v'] & 0xffff) for a in ann]


def n_tdm(ann, rate):
    return [dict(t=a['s'] / rate, type='word', slot=a['ch'], value=a['v'] & 0xff) for a in ann]


def n_manchester(ann, rate):
    return [dict(t=a['s'] / rate, type='byte', value=a['v']) for a in ann if a['kind'] == 'data']


def n_pwm(ann, rate):
    return [dict(t=a['s'] / rate, type='period', duty_pct=a['v'], period_s=(a['e'] - a['s']) / rate) for a in ann]


NORM = dict(uart=n_uart, i2c=n_i2c, spi=n_spi, can=n_can, lin=n_lin, dmx512=n_dmx, onewire=n_onewire,
            i2s=n_i2s, tdm=n_tdm, manchester=n_manchester, pwm=n_pwm)


def expected(m):
    """the vector's expect, in the items the normalizers give"""
    e = [dict(x) for x in m['expect']]
    if m['protocol'] == 'manchester':                       # the bits as bytes (8 at a time, MSB first)
        out = []
        for x in e:
            if x['type'] == 'bits':
                b = x['bits']
                tb = 1.0 / m['params']['bitrate']
                for k in range(0, len(b) - 7, 8):
                    out.append(dict(t=x['t'] + k * tb, type='byte',
                                    value=sum(v << (7 - i) for i, v in enumerate(b[k:k + 8]))))
        return out
    if m['protocol'] == 'onewire':                          # the bytes' times are checked, not these
        for x in e:
            if x['type'] in ('rom', 'no-presence'):
                del x['t']
    if m['protocol'] == 'can':                              # a bad CRC: the one on the wire differs
        for x in e:
            if not x['crc_ok']:
                del x['crc']
    if m['protocol'] == 'i2s':
        return [dict(x, value=x['value'] & 0xffff) for x in e]
    return e


def same(a, b, tol):
    """a (decoded) agrees with b (expected): every key of b, t within tol"""
    for k, v in b.items():
        if k == 't':
            if k not in a or abs(a['t'] - v) > tol:
                return 't %.6f, want %.6f' % (a.get('t', -1), v)
        elif k == 'duty_pct':
            if abs(a.get(k, -1) - v) > 0.5:
                return '%s %s, want %s' % (k, a.get(k), v)
        elif k == 'period_s':
            if abs(a.get(k, -1) - v) > 1e-3 * v + 2.0 / 1e6:
                return '%s %s, want %s' % (k, a.get(k), v)
        elif k in ('pid', 'rom', 'dlc') and k not in a:
            continue                                        # not shown by every decoder
        elif a.get(k) != v:
            return '%s %r, want %r' % (k, a.get(k), v)
    return None


def check(who, name, m, got):
    global FAILS
    want = expected(m)
    if isinstance(got, dict):
        say('  FAIL  %-6s %-18s refused: %s' % (who, name, got['error']))
        FAILS += 1
        return
    items = NORM[m['protocol']](got, m['rate'])
    if m['protocol'] == 'onewire':                          # compare the item kinds the vector lists
        kinds = {x['type'] for x in want}
        items = [x for x in items if x['type'] in kinds]
    bad = []
    for i, w in enumerate(want):
        if i >= len(items):
            bad.append('item %d (%s at %.6f s) missing' % (i, w['type'], w['t']))
            break
        r = same(items[i], w, m['tol_s'])
        if r:
            bad.append('item %d (%s): %s' % (i, w['type'], r))
    if len(items) > len(want):
        bad.append('%d more items than expected: %s' % (len(items) - len(want), items[len(want)]))
    if bad:
        FAILS += 1
        say('  FAIL  %-6s %-18s %s' % (who, name, '; '.join(bad[:3])))
    else:
        say('  ok    %-6s %-18s %d items' % (who, name, len(want)))


def main():
    vec = sys.argv[1] if len(sys.argv) > 1 else None
    tmp = tempfile.mkdtemp(prefix='la_vectors.')
    try:
        vec = vec or os.path.join(tmp, 'vectors')
        subprocess.run([sys.executable, '-I', os.path.join(HERE, 'gen_vectors.py'), vec], check=True,
                       stdout=subprocess.DEVNULL)
        names = json.load(open(os.path.join(vec, 'index.json')))
        meta = {n: json.load(open(os.path.join(vec, n + '.json'))) for n in names}
        exe = os.path.join(tmp, 'dec_host')
        subprocess.run(['cc', '-std=gnu11', '-O1', '-Wall', '-I', SRC, '-o', exe,
                        os.path.join(HERE, 'dec_host.c'), os.path.join(SRC, 'la_decode.c'), os.path.join(SRC, 'la_view.c')],
                       check=True)
        web = json.loads(subprocess.run(['node', os.path.join(HERE, 'web_dec.js'),
                                         os.path.join(SRC, 'web_index.html'), vec],
                                        check=True, capture_output=True, text=True).stdout)
        for n in names:
            m = meta[n]
            if m['protocol'] in ('uart', 'i2c', 'spi'):
                r = subprocess.run([exe, os.path.join(vec, m['file']), str(m['rate']), m['decoder']],
                                   capture_output=True, text=True)
                if r.returncode:
                    got = dict(error=r.stdout.strip() or r.stderr.strip())
                else:
                    got = []
                    for line in r.stdout.splitlines():
                        s, e, kind, v, text = line.split('\t')
                        got.append(dict(s=int(s), e=int(e), kind=kind, v=int(v), text=text))
                check('scope', n, m, got)
            if n in web:
                check('web', n, m, web[n])
            elif m['protocol'] not in ('uart', 'i2c', 'spi'):
                say('  --    %-6s %-18s no decoder for %s yet: not checked' % ('', n, m['protocol']))
    finally:
        shutil.rmtree(tmp)
    say('%d failed' % FAILS)
    return FAILS


if __name__ == '__main__':
    sys.exit(main())
