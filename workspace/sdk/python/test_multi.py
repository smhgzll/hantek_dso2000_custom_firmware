#!/usr/bin/env python3
"""Tests of dsomod_multi.py without a scope: the FFT, the alignment, and a whole
"single --align" run against two simulated scopes.

    python3 -I test_multi.py          (make test-sdk in workspace/custom_fw)
"""
import argparse
import json
import math
import os
import random
import struct
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import dsomod_multi as dm  # noqa: E402
from dsomod_web import Wave  # noqa: E402

fails = 0


def ok(c, m):
    global fails
    if not c:
        fails += 1
    print(("ok   " if c else "FAIL ") + m)


def event(t):
    """a signal that does not repeat: a decaying 50 kHz burst at 1 ms and a
    slower bump at 2.5 ms"""
    v = 0.0
    if t > 1e-3:
        v += math.exp(-(t - 1e-3) / 2e-4) * math.sin(2 * math.pi * 5e4 * (t - 1e-3))
    v += 0.6 * math.exp(-((t - 2.5e-3) / 3e-4) ** 2)
    return v


# FFT against a DFT
x = [complex(math.sin(i * 0.37) + 0.3 * (i % 5), 0) for i in range(64)]
X = dm.fft(x)
err = max(abs(X[k] - sum(x[i] * complex(math.cos(2 * math.pi * k * i / 64), -math.sin(2 * math.pi * k * i / 64)) for i in range(64)))
          for k in range(64))
back = dm.fft(X, inverse=True)
ok(err < 1e-9 and max(abs(a - b) for a, b in zip(back, x)) < 1e-12, "fft = dft, error %.1e; inverse" % err)

# lags: y[i] ~ x[i + d]
random.seed(1)
fs = 1e6
for d, n in [(123.4, 4000), (-57.25, 4000), (0.0, 4000), (1234.6, 100000)]:
    xs = [event(i / fs) + 0.02 * random.gauss(0, 1) for i in range(n)]
    ys = [event((i + d) / fs) + 0.02 * random.gauss(0, 1) for i in range(n)]
    got, rho = dm.xcorr_lag(xs, ys)
    ok(got is not None and abs(got - d) < 0.15 and rho > 0.9, "lag %g of %d samples: %.3f, correlation %.3f" % (d, n, got, rho))
xs = [random.gauss(0, 1) for _ in range(3000)]
ys = [random.gauss(0, 1) for _ in range(3000)]
got, rho = dm.xcorr_lag(xs, ys)
ok(rho < 0.2, "two unrelated noises: correlation %.3f" % rho)
ok(dm.interp([0, 10, 20], 1.5) == 15 and dm.interp([0, 10], 2) is None and dm.interp([0, 10], -0.1) is None, "interp")


# ---- a whole run against two simulated scopes
def dsow(codes1, codes2, fs, vdiv=0.2):
    n = len(codes1)
    h = struct.pack("<4sHHIIIIIddffhhB", b"DSOW", 1, 64, n, 0, n, n, 0, fs, 1e-4, vdiv, vdiv, 0, 0, 3)
    h += b"\0" * (64 - len(h))
    return h + struct.pack("<%db" % n, *codes1) + struct.pack("<%db" % n, *codes2)


class FakeScope:
    """CH1 its own signal, CH2 the shared one, seen `delay` s late; RUNning?
    answers ON twice after Single, then OFF"""
    def __init__(self, delay, own, fs=1e6, n=4000):
        self.delay, self.own, self.fs, self.n = delay, own, fs, n
        self.polls, self.keys, self.cmds = 0, [], []

    def status(self):
        return {"model": "DSO2D15", "version": "0.9.0", "serial": "not printed"}

    def key(self, name, n=1, hold_ms=0):
        self.keys.append(name)
        self.polls = 0

    def scpi(self, cmd):
        self.polls += 1
        return "ON" if self.polls <= 2 else "OFF"

    def scpi_batch(self, cmds):
        self.cmds += cmds
        return ["1" for _ in cmds]

    def wave(self, pts=2000, a=None, b=None, max_points=None):
        c = lambda v: max(-128, min(127, round(v / 0.2 * 25)))  # noqa: E731
        c1 = [c(self.own(i / self.fs)) for i in range(self.n)]
        c2 = [c(event(i / self.fs - self.delay) * 1.0) for i in range(self.n)]
        return Wave(dsow(c1, c2, self.fs))


a = FakeScope(0.0, lambda t: 0.5 * math.sin(2 * math.pi * 1e3 * t))
b = FakeScope(-37.5e-6, lambda t: 0.5 * math.sin(2 * math.pi * 1e3 * t + 1.0))
m = dm.Multi(["a", "b"], "", scopes=[a, b])
tmp = tempfile.mkdtemp()
pre = os.path.join(tmp, "run")
out = sys.stdout
sys.stdout = open(os.devnull, "w")
try:
    rc = dm.run(argparse.Namespace(cmd="single", timeout=5.0, align=2, o=pre), m)
finally:
    sys.stdout.close()
    sys.stdout = out
info = json.load(open(pre + ".json"))
off = info["scopes"][1].get("offset_s")
ok(rc == 0 and a.keys == ["single"] and b.keys == ["single"] and off is not None and abs(off - 37.5e-6) < 0.3e-6 and
   info["scopes"][1]["correlation"] > 0.95 and info["stopped_after_ms"][0] is not None,
   "single --align 2 on two simulated scopes: offset %s s (37.5e-6), correlation %s" % (off, info["scopes"][1].get("correlation")))
rows = [ln.strip().split(",") for ln in open(pre + "_all.csv")]
head, rows = rows[0], rows[1:]
# on the first scope's axis, b's CH2 (event seen 37.5 us early) must match a's CH2
i = head.index("s1_CH2")
j = head.index("s2_CH2")
diffs = sorted(abs(float(r[i]) - float(r[j])) for r in rows if r[j] != "")
# (the largest difference is where the burst starts: a kink between two samples)
ok(head == ["time_s", "s1_CH1", "s1_CH2", "s2_CH1", "s2_CH2"] and len(rows) == 4000 and len(diffs) > 3900 and diffs[-1] < 0.1 and diffs[len(diffs) // 2] < 0.01,
   "PREFIX_all.csv: %d rows, the shared channel lines up: median difference %.4f V, largest %.3f V" % (len(rows), diffs[len(diffs) // 2], diffs[-1]))
ok(os.path.exists(pre + "_1.csv") and os.path.exists(pre + "_2.csv"), "PREFIX_1.csv, PREFIX_2.csv")

c = FakeScope(0, lambda t: 0)
d = FakeScope(0, lambda t: 0)
sys.stdout = open(os.devnull, "w")
try:
    dm.run(argparse.Namespace(cmd="same", timeout=5.0, align=None, o=None), dm.Multi(["c", "d"], "", scopes=[c, d]))
finally:
    sys.stdout.close()
    sys.stdout = out
ok(c.cmds == [q + "?" for q in dm.SAME] and d.cmds[:len(dm.SAME)] == [q + " 1" for q in dm.SAME], "same: read from the first, set on the others")

print(("%d FAILED" % fails) if fails else "all passed")
sys.exit(1 if fails else 0)
