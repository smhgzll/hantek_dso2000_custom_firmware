#!/usr/bin/env python3
"""Compare firmwares' speed in the emulator: nothing of dsomod is needed in
the guest, so the untouched stock firmware can be measured the same way.

Start the emulator with instruction-counted time and SPI transfers that take
their time, so that the results do not depend on the PC:

  QEMU_EXTRA='-icount shift=2 -global allwinner-sun6i-spi.timed=on' \\
      INSTANCE=n suniv/run.sh --headless

and run this inside the container (see suniv/sunivctl.py), SUNIV_B set:

  perf.py boot [READS]         from QEMU's start: the guest time when phoenix
                               has read READS captures (default 10). Run it
                               right after the start
  perf.py reset [measure]      Default Setup with the menu closed: do this before
                               every case, the panel keeps its last state.
                               measure: then all measurements on the screen
  perf.py run [SECONDS] [N]    N rounds (2) of SECONDS guest seconds (20):
                               captures read, CPU shares, memory. With WEB_PW
                               set (the web password; USBNET=1) and a page's
                               Live screen at work meanwhile. With SWEEP=1
                               the test signal's frequency moves all the time
                               (900 to 1100 Hz): otherwise every capture is the
                               same, and what skips repeated ones does no work
  perf.py keys [N]             N times (6) Utility, Acquire, Display, Save:
                               guest ms from the key press to the first change
                               in the menu's area of the LCD and to the last
  perf.py knob [N]             N time/div steps (8): to the first change in the
                               top bar

  perf.py prof [SAMPLES] [SO...]  where the CPU's time goes: SAMPLES (5000) looks at
                               the program counter, one a guest ms, by phoenix's
                               libraries. SO: copies of libraries with symbols
                               (nograb.so from make STRIP=true): their functions
                               by name. With KEYS set (names, one after the other,
                               300 guest ms apart) while these are pressed.
                               Shares only, each with an
                               error of about 1/sqrt(its samples)

All times are the guest's. What this does not model: the caches, the DRAM and
the LCD's share of its bandwidth. Compare results with each other; they are
not a real scope's numbers.
"""
import base64, bisect, gzip, json, os, re, socket, subprocess, sys, threading, time, urllib.request
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
import sunivctl

W, H = 800, 480
PPM = '/dev/shm/perf.ppm'


class Qmp:
    """one QMP connection kept open"""

    def __init__(self):
        s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        s.connect(os.path.join(sunivctl.B, 'qmp.sock'))
        self.f = s.makefile('rw')
        self.lock = threading.Lock()
        self.f.readline()
        self('qmp_capabilities')

    def __call__(self, cmd, **args):
        with self.lock:
            self.f.write(json.dumps({'execute': cmd, 'arguments': args}) + '\n')
            self.f.flush()
            while True:
                r = json.loads(self.f.readline())
                if 'error' in r:
                    sys.exit('%s: %s' % (cmd, r['error']['desc']))
                if 'return' in r:
                    return r['return']

    def counters(self):
        t = self('qom-get', path='/machine/fpga', property='counters')
        return {k: int(v) for k, v in re.findall(r'(\w+)=(\d+)', t)}

    def key(self, names):
        self('qom-set', path='/machine/keypad', property='key', value=names)

    def lcd(self, x0, y0, x1, y1):
        """rows of the LCD's area, bytes"""
        self('screendump', filename=PPM)
        d = open(PPM, 'rb').read()
        px = d[len(d) - W * H * 3:]
        return [px[(y * W + x0) * 3:(y * W + x1) * 3] for y in range(y0, y1)]


def guest_wait(q, seconds):
    end = q.counters()['t_ns'] + seconds * 1e9
    while q.counters()['t_ns'] < end:
        time.sleep(0.05)


def snapshot(c):
    """/proc's CPU times and memory; every line is marked, as phoenix prints
    to the same console"""
    for _ in range(5):
        c.sh('cat /proc/uptime /proc/stat /proc/[0-9]*/stat /proc/meminfo > /tmp/perf.1 2>/dev/null; '
             'P=$(pidof phoenix); cat /proc/$P/status >> /tmp/perf.1', 60)
        _, out = c.sh("sed 's/^/@@/' /tmp/perf.1; wc -l < /tmp/perf.1 | sed 's/^ */##/'", 120)
        lines = re.findall(r'^@@(.*)$', out, re.M)
        n = re.search(r'##(\d+)', out)
        if n and int(n.group(1)) == len(lines):
            break
    else:
        sys.exit('the console garbled /proc five times')
    r = {'proc': {}, 'mem': {}}
    for ln in lines:
        m = re.match(r'(\d+) \((.*)\) \S ((?:-?\d+ ?)+)', ln)
        if m:
            v = m.group(3).split()
            r['proc'][(int(m.group(1)), m.group(2))] = (int(v[10]), int(v[11]))
        elif ln.startswith('cpu '):
            r['cpu'] = [int(x) for x in ln.split()[1:]]
        elif ln.startswith('ctxt') or ln.startswith('intr'):
            r[ln[:4]] = int(ln.split()[1])
        else:
            m = re.match(r'(\w+):\s+(\d+)', ln)
            if m:
                r['mem'][m.group(1)] = int(m.group(2))
    return r


class Web(threading.Thread):
    """/api/screen as the page's Live screen asks for it (web_index.html
    screenLoop): the next request 120 ms after the last one, at least 40 ms
    after its answer, in guest time"""

    def __init__(self, q, pw):
        super().__init__(daemon=True)
        self.q, self.n, self.same, self.size, self.err = q, 0, 0, 0, 0
        self.auth = 'Basic ' + base64.b64encode(('admin:' + pw).encode()).decode()

    def ms(self):
        return self.q.counters()['t_ns'] / 1e6

    def run(self):
        last = '0'
        while True:
            t0 = self.ms()
            r = urllib.request.Request('http://127.0.0.1:2280/api/screen?h=' + last, headers={
                'Authorization': self.auth, 'Accept-Encoding': 'gzip'})
            try:
                with urllib.request.urlopen(r, timeout=120) as f:
                    d = f.read()
                    if f.status == 204:
                        self.same += 1
                    else:
                        self.n += 1
                        self.size += len(d)
                        if f.headers.get('Content-Encoding') == 'gzip':
                            d = gzip.decompress(d)
                        last = '%08x' % int.from_bytes(d[4:8], 'little')
            except OSError as e:
                self.err += 1
                print('web: %s' % e)
                time.sleep(2)
            end = max(self.ms() + 40, t0 + 120)
            while self.ms() < end:
                time.sleep(0.005)


def sweep(q):
    f = 0
    q('qom-set', path='/machine/fpga', property='gen-to', value=0)     # CH1: the test sine
    while True:
        f = (f + 7919) % 200000
        q('qom-set', path='/machine/fpga', property='freq-millihz', value=900000 + f)
        time.sleep(0.01)


def run(q, c, secs, rounds):
    web = None
    if os.environ.get('SWEEP'):
        threading.Thread(target=sweep, args=(q,), daemon=True).start()
    if os.environ.get('WEB_PW'):
        web = Web(q, os.environ['WEB_PW'])
        web.start()
        guest_wait(q, 3)
    for n in range(rounds):
        w0 = (web.n, web.same, web.size) if web else None
        a = snapshot(c)
        ca = q.counters()
        guest_wait(q, secs)
        cb = q.counters()
        b = snapshot(c)
        dt = (cb['t_ns'] - ca['t_ns']) / 1e9
        tot = sum(b['cpu']) - sum(a['cpu'])
        caps = cb['read'] - ca['read']
        d = [y - x for x, y in zip(a['cpu'], b['cpu'])]
        own, others = [0, 0], {}
        for k, (u, s) in b['proc'].items():
            u0, s0 = a['proc'].get(k, (0, 0))
            if k[1] == 'phoenix':
                own = [own[0] + u - u0, own[1] + s - s0]
            elif (u - u0) + (s - s0) > 0:
                others[k[1]] = others.get(k[1], 0) + (u - u0) + (s - s0)
        pc = lambda v: 100.0 * v / max(tot, 1)
        m = b['mem']
        print('round %d: %.1f s  captures_s=%.2f kb_s=%.0f  phoenix=%.1f%% (user %.1f sys %.1f) '
              'idle=%.1f%%  cpu_ms_per_capture=%.1f' % (
                  n + 1, dt, caps / dt, (cb['bytes'] - ca['bytes']) / dt / 1024,
                  pc(sum(own)), pc(own[0]), pc(own[1]), pc(d[3] + d[4]),
                  1000 * dt * sum(own) / max(tot, 1) / max(caps, 1)))
        if web:
            print('  web: %.2f frames/s, %.2f unchanged/s, %.0f KB/s, %d errors' % (
                (web.n - w0[0]) / dt, (web.same - w0[1]) / dt,
                (web.size - w0[2]) / 1024 / dt, web.err))
        print('  others: ' + (', '.join('%s %.2f%%' % (k, pc(v)) for k, v in
                              sorted(others.items(), key=lambda x: -x[1])[:8]) or 'none'))
        print('  MemAvailable=%d KB MemFree=%d KB phoenix VmRSS=%d KB VmData=%d KB, %d processes' % (
            m.get('MemAvailable', 0), m.get('MemFree', 0), m.get('VmRSS', 0), m.get('VmData', 0),
            len([k for k in b['proc'] if b['proc'][k] is not None])))


def latency(q, names, area, settle, limit_ms=3000):
    """press a key with the guest stopped, then step the guest and look"""
    q('stop')
    last = q.lcd(*area)
    moving = [bytearray(len(r)) for r in last]
    for _ in range(6):                  # what moves there without a key
        q('cont')
        time.sleep(0.03)
        q('stop')
        now = q.lcd(*area)
        for y, r in enumerate(now):
            if r != last[y]:
                for i, (p, o) in enumerate(zip(r, last[y])):
                    if p != o:
                        moving[y][i] = 1
        last = now

    def diff(p, o):
        return sum(1 for y, r in enumerate(p) if r != o[y]
                   for i, v in enumerate(r) if v != o[y][i] and not moving[y][i])
    t0 = q.counters()['t_ns']
    q.key(names)
    before, prev, first, end = last, last, None, None
    while True:
        q('cont')
        time.sleep(0.004)
        q('stop')
        t = (q.counters()['t_ns'] - t0) / 1e6
        now = q.lcd(*area)
        if diff(now, prev) > 30:
            end = t
            if first is None and diff(now, before) > 30:
                first = t
        prev = now
        if t > limit_ms or (end is not None and t > end + settle):
            break
    q('cont')
    return first, end


def prof(q, c, samples, so):
    _, out = c.sh("sed 's/^/@@/' /proc/$(pidof phoenix)/maps", 60)
    maps = [(int(a, 16), int(b, 16), int(off, 16), os.path.basename(f) or 'heap, stack')
            for a, b, off, f in re.findall(
                r'^@@([0-9a-f]+)-([0-9a-f]+) r.x. ([0-9a-f]+) \S+ \d+ *(.*)$', out, re.M)]
    syms = {}
    for f in so:
        got = []
        for opt in ([], ['-D']):
            got += [(int(x[0], 16), x[2]) for x in (ln.split() for ln in subprocess.run(
                        ['arm-linux-gnueabi-nm', '-n'] + opt + [f], capture_output=True,
                        text=True).stdout.splitlines())
                    if len(x) == 3 and x[1] in 'tTwW' and x[2][0] != '$']
        syms[os.path.basename(f)] = sorted(set(got))
    libs, funcs = {}, {}
    got = []
    q('qom-set', path='/machine/soc', property='pc-sample-us', value=1009)
    keys, i = os.environ.get('KEYS', '').split(), 0
    while len(got) < samples:
        if keys:
            q.key(keys[i % len(keys)])
            i += 1
            guest_wait(q, 0.3)
        else:
            time.sleep(0.5)
        got += q('qom-get', path='/machine/soc', property='pc-samples').split()
    q('qom-set', path='/machine/soc', property='pc-sample-us', value=0)
    samples = len(got)
    for g in got:
        pc, mode = (int(x, 16) for x in g.split(':'))
        name = 'kernel (idle included)' if pc >= 0xc0000000 or mode != 16 else 'other programs'
        for a, b, off, f in maps:
            if mode == 16 and a <= pc < b:
                name = f
                if syms.get(f):
                    i = bisect.bisect_right(syms[f], (pc - a + off, '~')) - 1
                    s = '%-24s %s' % (syms[f][i][1] if i >= 0 else '?', f)
                    funcs[s] = funcs.get(s, 0) + 1
        libs[name] = libs.get(name, 0) + 1
    for d in (libs, funcs):
        for k, v in sorted(d.items(), key=lambda x: -x[1])[:24]:
            print('%5.1f %%  %s' % (100.0 * v / samples, k))
        print()


def stats(v):
    v = sorted(x for x in v if x is not None)
    if not v:
        return 'no change seen'
    return 'median %.0f ms (%.0f to %.0f, n=%d)' % (v[len(v) // 2], v[0], v[-1], len(v))


def main(a):
    if not a or a[0] not in ('boot', 'reset', 'run', 'keys', 'knob', 'prof'):
        sys.exit(__doc__)
    q = Qmp()
    if a[0] == 'boot':
        want = int(a[1]) if len(a) > 1 else 10
        while True:
            c = q.counters()
            if c['read'] >= want:
                break
            time.sleep(0.01)
        print('boot: %d captures read %.2f s after power-on' % (c['read'], c['t_ns'] / 1e9))
        return 0
    if a[0] == 'reset':
        more = ' measure wait1000 menu wait1000' if a[1:] == ['measure'] else ''
        q.key('default wait2000 menu wait1000' + more)
        guest_wait(q, 8)
        return 0
    if a[0] == 'run':
        c = sunivctl.Console()
        sunivctl.login(c)
        run(q, c, float(a[1]) if len(a) > 1 else 20, int(a[2]) if len(a) > 2 else 2)
        return 0
    if a[0] == 'prof':
        c = sunivctl.Console()
        sunivctl.login(c)
        prof(q, c, int(a[1]) if len(a) > 1 else 5000, a[2:])
        return 0
    if a[0] == 'keys':
        n = int(a[1]) if len(a) > 1 else 6
        res = {}
        for _ in range(n):
            for k in ('utility', 'acquire', 'display', 'save'):
                f, e = latency(q, k, (690, 32, 800, 430), 600)
                res.setdefault(k, []).append((f, e))
                guest_wait(q, 0.5)
        allf = [x[0] for v in res.values() for x in v]
        alle = [x[1] for v in res.values() for x in v]
        for k, v in res.items():
            print('%-8s first %s; done %s' % (k, stats([x[0] for x in v]), stats([x[1] for x in v])))
        print('all      first %s; done %s' % (stats(allf), stats(alle)))
        q.key('menu')
        return 0
    n = int(a[1]) if len(a) > 1 else 8
    v = []
    for i in range(n):
        v.append(latency(q, 'tbase-' if i % 2 == 0 else 'tbase+', (236, 0, 530, 30), 400)[0])
        guest_wait(q, 0.5)
    print('time/div first %s' % stats(v))
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
