#!/usr/bin/env python3
"""dsomod_multi.py - several scopes with dsomod from one PC
(docs/EXPERIMENTAL.md#several-scopes).

Experimental (phase 7). Standard library only, with dsomod_web.py next to it.

    dsomod_multi.py HOST,HOST[,...] status
    dsomod_multi.py HOST,HOST[,...] same
    dsomod_multi.py HOST,HOST[,...] single [--timeout S] [--align CH] [-o PREFIX]
    dsomod_multi.py HOST,HOST[,...] read [--align CH] [-o PREFIX]

status  model, version, running, time base, memory, sample rate, trigger of each
same    the first scope's time base, memory depth, acquisition type, channel
        display, V/div, offset, coupling, trigger sweep, source and level
        onto the others (SCPI)
single  presses Single on every scope at once, waits until every one has
        stopped (triggered), then reads every record
read    reads every record as it is now
--align CH  a signal that reaches CH (1 or 2) of every scope (the same signal,
        split): each record's time offset against the first one's, from the
        cross-correlation of that channel. Without it the records are not
        put on one time axis.
-o PREFIX   PREFIX_N.csv per scope, PREFIX.json (what was found), and with
        --align PREFIX_all.csv: every channel on the first scope's time axis

The scopes have no shared clock or trigger. Pressing Single and reading are
only about as simultaneous as the network allows (tens of milliseconds). An
event is seen in both records only when both were waiting for it.

The password comes from --password, the DSOMOD_PASSWORD environment variable
or a prompt, the same for every scope; a scope that refuses it asks again.
"""
import argparse
import cmath
import getpass
import json
import math
import os
import sys
import threading
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from dsomod_web import Scope, ScopeError  # noqa: E402

__version__ = "0.9.0"

# settings that "same" copies (all read and written by dsomod's curve tracer too)
SAME = [":TIMebase:SCALe", ":ACQuire:POINts", ":ACQuire:TYPE",
        ":CHANnel1:DISPlay", ":CHANnel2:DISPlay", ":CHANnel1:SCALe", ":CHANnel2:SCALe",
        ":CHANnel1:OFFSet", ":CHANnel2:OFFSet", ":CHANnel1:COUPling", ":CHANnel2:COUPling",
        ":TRIGger:SWEep", ":TRIGger:EDGe:SOURce", ":TRIGger:EDGe:LEVel"]
STATUS = [":RUNning?", ":TIMebase:SCALe?", ":ACQuire:POINts?", ":TRIGger:SWEep?",
          ":TRIGger:EDGe:SOURce?", ":TRIGger:EDGe:LEVel?", ":TRIGger:STATus?"]


def parallel(fn, items):
    """fn(item) for every item at once: [(result, None) or (None, exception)]"""
    out = [None] * len(items)

    def run(i, it):
        try:
            out[i] = (fn(it), None)
        except Exception as e:                  # noqa: BLE001 (reported per scope)
            out[i] = (None, e)
    th = [threading.Thread(target=run, args=(i, it)) for i, it in enumerate(items)]
    for t in th:
        t.start()
    for t in th:
        t.join()
    return out


# ------------------------------------------------------------ alignment
def fft(a, inverse=False):
    """radix-2 FFT of a list of complex numbers (its length a power of 2)"""
    n = len(a)
    a = list(a)
    j = 0
    for i in range(1, n):
        bit = n >> 1
        while j & bit:
            j ^= bit
            bit >>= 1
        j |= bit
        if i < j:
            a[i], a[j] = a[j], a[i]
    size = 2
    sign = 1 if inverse else -1
    while size <= n:
        w = cmath.exp(sign * 2j * math.pi / size)
        half = size // 2
        tw = [w ** k for k in range(half)]
        for s in range(0, n, size):
            for k in range(half):
                u = a[s + k]
                v = a[s + k + half] * tw[k]
                a[s + k] = u + v
                a[s + k + half] = u - v
        size <<= 1
    if inverse:
        a = [x / n for x in a]
    return a


def _decimate(v, f):
    if f <= 1:
        return list(v)
    return [sum(v[i:i + f]) / f for i in range(0, len(v) - f + 1, f)]


def _corr_at(x, y, d):
    """sum of x[i + d] * y[i] over the overlap, and the overlap's energies"""
    i0, i1 = max(0, -d), min(len(y), len(x) - d)
    if i1 - i0 < 8:
        return 0.0, 0.0, 0.0
    s = sxx = syy = 0.0
    for i in range(i0, i1):
        a, b = x[i + d], y[i]
        s += a * b
        sxx += a * a
        syy += b * b
    return s, sxx, syy


def xcorr_lag(x, y, coarse_max=8192):
    """d (samples, with a fraction) such that y[i] ~ x[i + d], and the
    correlation coefficient there. Coarse on a decimated copy with the FFT,
    then refined at full rate around it, then a parabola through the peak.
    The coarse peak is the largest sum, which favours a large overlap: with a
    signal that repeats, the repeat nearest to no offset wins."""
    mx, my = sum(x) / len(x), sum(y) / len(y)
    x = [v - mx for v in x]
    y = [v - my for v in y]
    f = max(1, math.ceil(max(len(x), len(y)) / coarse_max))
    xd, yd = _decimate(x, f), _decimate(y, f)
    n = 1
    while n < len(xd) + len(yd):
        n <<= 1
    X = fft([complex(v) for v in xd] + [0j] * (n - len(xd)))
    Y = fft([complex(v) for v in yd] + [0j] * (n - len(yd)))
    r = fft([a * b.conjugate() for a, b in zip(X, Y)], inverse=True)
    best, bd = None, 0
    lim_hi, lim_lo = len(xd) - 8, -(len(yd) - 8)
    for k in range(n):
        d = k if k < n // 2 else k - n
        if d < lim_lo or d > lim_hi:
            continue
        # normalise by the overlap, so a small overlap at the edge does not win
        ov = min(len(xd), d + len(yd)) - max(0, d)
        if ov < max(8, min(len(xd), len(yd)) // 4):
            continue
        v = r[k].real
        if best is None or v > best:
            best, bd = v, d
    if best is None:
        return None, 0.0
    # refine at full rate on the stretch of at most 32768 samples of y with
    # the most energy (where the shared signal does something)
    c = bd * f
    seg = 32768
    if len(y) > seg:
        e = [0.0]
        for v in y:
            e.append(e[-1] + v * v)
        a0 = max(range(0, len(y) - seg + 1, seg // 8), key=lambda a: e[a + seg] - e[a])
        ys, base = y[a0:a0 + seg], a0
    else:
        ys, base = y, 0
    vals = {}
    for d in range(c - f - 1, c + f + 2):
        s, sxx, syy = _corr_at(x, ys, d + base)
        vals[d] = s / math.sqrt(sxx * syy) if sxx > 0 and syy > 0 else -1.0
    d0 = max(vals, key=vals.get)
    frac = 0.0
    if d0 - 1 in vals and d0 + 1 in vals:
        a, b, cc = vals[d0 - 1], vals[d0], vals[d0 + 1]
        den = a - 2 * b + cc
        if den < 0:
            frac = max(-0.5, min(0.5, 0.5 * (a - cc) / den))
    return d0 + frac, vals[d0]


def interp(v, pos):
    """v at a fractional index, None outside"""
    if pos < 0 or pos > len(v) - 1:
        return None
    i = int(pos)
    if i >= len(v) - 1:
        return v[-1]
    t = pos - i
    return v[i] * (1 - t) + v[i + 1] * t


# ------------------------------------------------------------ scopes
class Multi:
    def __init__(self, hosts, password, scopes=None):
        self.hosts = hosts
        self.scopes = scopes or []
        for h in hosts if scopes is None else []:
            s = Scope(h, password)
            try:
                s.status()
            except ScopeError as e:
                if e.status != 401 or not sys.stdin.isatty():
                    raise
                s = Scope(h, getpass.getpass("password for %s: " % h))
                s.status()
            self.scopes.append(s)

    def each(self, fn):
        """fn(index, scope) on every scope at once; raises on the first error"""
        res = parallel(lambda i: fn(i, self.scopes[i]), list(range(len(self.scopes))))
        for i, (_, e) in enumerate(res):
            if e:
                raise RuntimeError("%s: %s" % (self.hosts[i], e))
        return [r for r, _ in res]


def status_of(s):
    st = s.status()                              # (has the serial: not printed)
    a = s.scpi_batch(STATUS)
    return {"model": st.get("model"), "version": st.get("version"),
            "running": a[0], "timebase": a[1], "points": a[2], "sweep": a[3],
            "trigger_source": a[4], "trigger_level": a[5], "trigger_state": a[6]}


def cmd_status(m):
    for h, r in zip(m.hosts, m.each(lambda i, s: status_of(s))):
        print("%s: %s" % (h, json.dumps(r)))
    return 0


def cmd_same(m):
    src = m.scopes[0].scpi_batch([c + "?" for c in SAME])
    cmds = ["%s %s" % (c, v) for c, v in zip(SAME, src) if v not in (None, "")]
    if len(cmds) < len(SAME):
        print("%s: no answer to %d settings" % (m.hosts[0], len(SAME) - len(cmds)))
    others = list(range(1, len(m.scopes)))

    def put(i):
        s = m.scopes[i]
        s.scpi_batch(cmds)
        time.sleep(1.0)
        got = s.scpi_batch([c.split(" ")[0] + "?" for c in cmds])
        return [c for c, g in zip(cmds, got) if not same_value(c.split(" ", 1)[1], g)]
    for i, (bad, e) in zip(others, parallel(put, others)):
        if e:
            print("%s: %s" % (m.hosts[i], e))
        elif bad:
            print("%s: did not take: %s" % (m.hosts[i], "; ".join(bad)))
        else:
            print("%s: as %s (%d settings)" % (m.hosts[i], m.hosts[0], len(cmds)))
    return 0


def same_value(a, b):
    if b is None:
        return False
    try:
        return math.isclose(float(a), float(b), rel_tol=1e-3, abs_tol=1e-9)
    except ValueError:
        return a.strip().upper() == b.strip().upper()


def arm_all(m, timeout, poll=0.2):
    """Single on every scope at once; wait until every one has stopped: seen
    running and then stopped, or stopped 1.5 s after the press (a trigger that
    came at once; until then a stopped scope may not have taken the key yet)"""
    t0 = time.time()
    pressed = m.each(lambda i, s: (s.key("single"), time.time())[1])
    left = set(range(len(m.scopes)))
    seen, stopped = set(), {}
    while left and time.time() - t0 < timeout:
        time.sleep(poll)
        res = parallel(lambda i: m.scopes[i].scpi(":RUNning?").strip(), sorted(left))
        for i, (a, e) in zip(sorted(left), res):
            if e is not None:
                continue
            if a.upper().startswith("ON"):
                seen.add(i)
            elif i in seen or time.time() - pressed[i] > 1.5:
                stopped[i] = time.time()
                left.discard(i)
    return pressed, stopped, sorted(left)


def read_all(m):
    def rd(i, s):
        t = time.time()
        w = s.wave(pts=65536, max_points=10 ** 8)
        return w, t, time.time()
    return m.each(rd)


def write_csv(path, header, rows):
    with open(path, "w") as f:
        f.write(",".join(header) + "\n")
        for r in rows:
            f.write(",".join("" if v is None else ("%.9g" % v) for v in r) + "\n")


def report(m, waves, args, extra):
    info = {"tool": "dsomod_multi " + __version__, "scopes": []}
    info.update(extra)
    for i, (w, t0, t1) in enumerate(waves):
        info["scopes"].append({"host": m.hosts[i], "samples": w.n, "fs": w.fs, "channels": w.channels,
                               "read_start": round(t0, 3), "read_ms": round((t1 - t0) * 1000)})
    offs = [0.0] + [None] * (len(waves) - 1)
    if args.align:
        ch = args.align
        ref = waves[0][0]
        if ch not in ref.channels:
            raise SystemExit("--align %d: CH%d is off on %s" % (ch, ch, m.hosts[0]))
        x = ref.volts(ch)
        for i in range(1, len(waves)):
            w = waves[i][0]
            sc = info["scopes"][i]
            if ch not in w.channels:
                sc["align"] = "CH%d off" % ch
                continue
            y = w.volts(ch)
            if abs(w.fs - ref.fs) > 1e-6 * ref.fs:
                # put y on the first scope's sample rate first
                k = w.fs / ref.fs
                y = [interp(y, j * k) for j in range(int((len(y) - 1) / k) + 1)]
            d, rho = xcorr_lag(x, y)
            if d is None:
                sc["align"] = "no overlap"
                continue
            offs[i] = d / ref.fs
            sc["offset_s"] = offs[i]
            sc["correlation"] = round(rho, 4)
            if rho < 0.5:
                sc["align"] = "weak: the CH%d signals do not look alike" % ch
        info["align_channel"] = ch
    print(json.dumps(info, indent=1))
    if args.o:
        for i, (w, _, _) in enumerate(waves):
            w.to_csv("%s_%d.csv" % (args.o, i + 1))
        if args.align:
            ref = waves[0][0]
            t = ref.times()
            head = ["time_s"]
            cols = []
            for i, (w, _, _) in enumerate(waves):
                if offs[i] is None:
                    continue
                for c in w.channels:
                    head.append("s%d_CH%d" % (i + 1, c))
                    cols.append((w.volts(c), w.fs, offs[i]))
            t0 = ref.a / ref.fs                  # (whole records: 0)
            rows = []
            for tt in t:
                rows.append([tt] + [interp(v, (tt - off - t0) * fs) for v, fs, off in cols])
            write_csv(args.o + "_all.csv", head, rows)
        with open(args.o + ".json", "w") as f:
            json.dump(info, f, indent=1)
    return 0


def main(argv=None):
    p = argparse.ArgumentParser(description="several scopes with dsomod (experimental)")
    p.add_argument("hosts", help="HOST,HOST[,...] (host or host:port)")
    p.add_argument("cmd", choices=["status", "same", "single", "read"])
    p.add_argument("--password")
    p.add_argument("--timeout", type=float, default=10.0, help="single: seconds to wait for the triggers")
    p.add_argument("--align", type=int, choices=[1, 2], help="the channel with the shared signal")
    p.add_argument("-o", metavar="PREFIX", help="write PREFIX_N.csv, PREFIX.json (and PREFIX_all.csv)")
    args = p.parse_args(argv)
    hosts = [h for h in args.hosts.split(",") if h]
    if len(hosts) < 2:
        p.error("at least two scopes")
    pw = args.password or os.environ.get("DSOMOD_PASSWORD") or getpass.getpass("password: ")
    return run(args, Multi(hosts, pw))


def run(args, m):
    if args.cmd == "status":
        return cmd_status(m)
    if args.cmd == "same":
        return cmd_same(m)
    extra = {}
    if args.cmd == "single":
        pressed, stopped, left = arm_all(m, args.timeout)
        t0 = min(pressed)
        extra["single_pressed_ms"] = [round((t - t0) * 1000) for t in pressed]
        extra["stopped_after_ms"] = [round((stopped[i] - pressed[i]) * 1000) if i in stopped else None for i in range(len(pressed))]
        if left:
            print("no trigger within %g s on: %s" % (args.timeout, ", ".join(m.hosts[i] for i in left)), file=sys.stderr)
            return 1
    return report(m, read_all(m), args, extra)


if __name__ == "__main__":
    sys.exit(main())
