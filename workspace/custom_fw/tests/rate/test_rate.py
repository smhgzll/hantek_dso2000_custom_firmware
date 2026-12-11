#!/usr/bin/env python3
"""workspace/tools/dsomod_rate.py against synthetic records whose answer is
known: samples measured at the stated rate, and records at half that rate
filled out with copies, with pairs taken at the same moment, and with
samples computed by linear and by windowed-sinc interpolation. Also the
cases it must not answer: a slow, a clipped and a tiny signal.

    python3 -I tests/rate/test_rate.py        (from workspace/custom_fw)

Standard library only. Exit status 1 if anything fails.
"""
import math
import os
import random
import struct
import subprocess
import sys
import tempfile
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
TOOLS = os.path.normpath(os.path.join(HERE, "..", "..", "..", "tools"))
sys.path.insert(0, TOOLS)
import dsomod_rate  # noqa: E402

FS = 1e9
N = 60000
fails = 0
checks = 0


def check(name, ok, detail=""):
    global fails, checks
    checks += 1
    if not ok:
        fails += 1
    print("%s %s%s" % ("ok  " if ok else "FAIL", name, (": " + detail) if detail else ""))


def q(v):
    return max(-128, min(127, int(round(v))))


def sine(rng, n, fs, f, amp, noise, t0=0.0, off=0.0):
    ph = rng.uniform(0, 2 * math.pi)
    return [amp * math.sin(2 * math.pi * f * (t0 + i / fs) + ph) + off + rng.gauss(0, noise)
            for i in range(n)]


def measured(rng, f, amp, noise):
    return [q(v) for v in sine(rng, N, FS, f, amp, noise)]


def half(rng, f, amp, noise):
    """the samples of a 500 MSa/s converter, quantized"""
    return [q(v) for v in sine(rng, N // 2 + 8, FS / 2, f, amp, noise)]


def copies(rng, f, amp, noise):
    out = []
    for v in half(rng, f, amp, noise):
        out += [v, v]
    return out[:N]


def same_moment(rng, f, amp, noise):
    """two converters on one input, one clock: two independent noisy samples of
    the same instant, the second with its own offset and gain"""
    ph = rng.uniform(0, 2 * math.pi)
    out = []
    for i in range(N // 2):
        s = amp * math.sin(2 * math.pi * f * i / (FS / 2) + ph)
        out += [q(s + rng.gauss(0, noise)), q(1.02 * s + 0.7 + rng.gauss(0, noise))]
    return out


def linear(rng, f, amp, noise):
    h = half(rng, f, amp, noise)
    out = []
    for i in range(len(h) - 1):
        out += [h[i], q((h[i] + h[i + 1]) / 2)]
    return out[:N]


def sinc(rng, f, amp, noise, side=4):
    """2x up-sampling with a windowed sinc of 2 * side taps (a half-band filter)"""
    h = half(rng, f, amp, noise)
    taps = []
    for k in range(side):
        t = k + 0.5
        w = 0.5 + 0.5 * math.cos(math.pi * t / (side + 0.5))
        taps.append(math.sin(math.pi * t) / (math.pi * t) * w)
    g = 0.5 / sum(taps)
    taps = [g * t for t in taps]
    out = []
    for i in range(side, len(h) - side):
        mid = sum(taps[k] * (h[i - k] + h[i + 1 + k]) for k in range(side))
        out += [h[i], q(mid)]
    return out[:N]


def sinc16(rng, f, amp, noise):
    return sinc(rng, f, amp, noise, 8)


def verdict(x):
    return dsomod_rate.analyse(x)


# 1. the verdict for each kind of record, at three frequencies and two noise levels
CASES = [("measured", measured, "measured"), ("copies", copies, "pairs"),
         ("same moment", same_moment, "pairs"), ("linear", linear, "computed"),
         ("windowed sinc", sinc, "computed"), ("16-tap sinc", sinc16, "computed")]
for f in (10e6, 37e6, 90e6):
    for noise in (0.35, 1.5):
        for name, gen, want in CASES:
            rng = random.Random(zlib.crc32(("%s %g %g" % (name, f, noise)).encode()))
            r = verdict(gen(rng, f, 60, noise))
            p0, p1 = r["pred"]
            check("%s, %.0f MHz, noise %.2f -> %s" % (name, f / 1e6, noise, want),
                  r["verdict"] == want,
                  "got %s (pair ratio %.2f, predict %.2f/%.2f rms, %d/%d big)"
                  % (r["verdict"], r["pair_ratio"], p0[0], p1[0], p0[1], p1[1]))

# 1b. a small signal under heavy noise: the step from sample to sample is
# smaller than the noise, yet pairs must still show as pairs
for name, gen, want in (CASES[0], CASES[2], CASES[3]):
    for f in (13e6, 29e6):
        rng = random.Random(zlib.crc32(("heavy %s %g" % (name, f)).encode()))
        r = verdict(gen(rng, f, 20, 3.0))
        check("%s, %.0f MHz, 20 counts under noise 3 -> %s" % (name, f / 1e6, want),
              r["verdict"] == want, "got %s (slope ratio %.2f)" % (r["verdict"], r["pair_ratio"]))

# 2. the phase does not matter: the same records shifted by one sample
for name, gen, want in CASES[1:]:
    rng = random.Random(7)
    r = verdict(gen(rng, 37e6, 60, 0.35)[1:])
    check("%s, shifted by one sample -> %s" % (name, want), r["verdict"] == want, r["verdict"])

# 3. records it must not answer
rng = random.Random(6)
r = verdict(measured(rng, 37e6, 60, 0.0))
check("a measured record with no noise at all is not called computed",
      r["verdict"] in ("measured", "unclear"), "%s %s" % (r["verdict"], r.get("why")))
rng = random.Random(3)
r = verdict(measured(rng, 1e6, 60, 0.35))
check("1 MHz at 1 GSa/s is too slow", r["verdict"] == "unclear" and
      any("too slow" in w for w in r.get("why", [])), str(r.get("why")))
rng = random.Random(4)
r = verdict(measured(rng, 37e6, 200, 0.35))
check("a clipped sine is refused", r["verdict"] == "unclear" and
      any("end of the range" in w for w in r.get("why", [])), str(r.get("why")))
rng = random.Random(5)
r = verdict(measured(rng, 37e6, 1.0, 0.2))
check("a tiny signal is refused", r["verdict"] == "unclear" and
      any("too small" in w for w in r.get("why", [])), str(r.get("why")))


# 4. the command line, on files in dsomod wave's format
def header(total, srate, on="1000"):
    h = bytearray(128)
    h[0:2] = b"#9"
    h[2:11] = b"%09d" % (total + 128)
    h[11:20] = b"%09d" % total
    h[20:29] = b"%09d" % 0
    h[29:31] = b"10"
    struct.pack_into("<Q", h, 31, 200000)
    struct.pack_into("<4h", h, 39, 0, 0, 0, 0)
    h[47:75] = b"1.0e-01" * 4
    h[75:79] = on.encode()
    h[79:88] = (b"%.3e" % srate)[:9]
    h[88:94] = b"%06d" % 1
    return bytes(h)


def run(path, *args):
    p = subprocess.run([sys.executable, "-I", os.path.join(TOOLS, "dsomod_rate.py")] +
                       list(args) + [path], capture_output=True, text=True)
    return p.returncode, p.stdout + p.stderr


with tempfile.TemporaryDirectory() as d:
    rng = random.Random(11)
    x = linear(rng, 37e6, 60, 0.35)
    f1 = os.path.join(d, "one.bin")
    with open(f1, "wb") as fh:
        fh.write(header(len(x), 1e9) + bytes(v & 0xff for v in x))
    rc, out = run(f1)
    check("command line: one channel, computed", rc == 0 and "computed from its neighbours"
          in out and "about 5e+08 Sa/s" in out and "of the local slope" in out, out.strip().replace("\n", " | "))

    # two channels on: 2000-byte blocks taking turns, CH2 a measured sine
    rng = random.Random(12)
    a = measured(rng, 37e6, 60, 0.35)[:40000]
    b = measured(rng, 21e6, 40, 0.35)[:40000]
    data = bytearray()
    for k in range(0, 40000, 2000):
        data += bytes(v & 0xff for v in a[k:k + 2000]) + bytes(v & 0xff for v in b[k:k + 2000])
    f2 = os.path.join(d, "two.bin")
    with open(f2, "wb") as fh:
        fh.write(header(len(data), 5e8, "1100") + bytes(data))
    rc, out = run(f2, "--ch", "2")
    check("command line: two channels, CH2, measured, with the note",
          rc == 0 and "CH2," in out and "turn CH2 off" in out and "looks measured" in out,
          out.strip().replace("\n", " | "))
    rc, out = run(f2, "--ch", "3")
    check("command line: a channel that is off is an error",
          rc == 1 and "CH3 is not on" in out, out.strip())
    f3 = os.path.join(d, "bad.bin")
    with open(f3, "wb") as fh:
        fh.write(b"not a record" * 20)
    rc, out = run(f3)
    check("command line: not a record is an error", rc == 1 and "#9" in out, out.strip())

print("%d checks, %d failed" % (checks, fails))
sys.exit(1 if fails else 0)
