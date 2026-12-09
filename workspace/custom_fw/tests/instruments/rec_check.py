#!/usr/bin/env python3
"""Check a phoenix record (Quick Save / GET /api/wave?fmt=raw file) taken in the
suniv emulator with its test signals (CH1 sine, CH2 square, same frequency):
length, sample rate, the frequency seen in the samples, and continuity.

    rec_check.py FILE [EXPECTED_HZ]

Prints one line per channel; exit status 1 when the CH1 frequency is more than
1 % away from EXPECTED_HZ (default 1000) or the record has jumps."""
import sys


def parse(path):
    d = open(path, 'rb').read()
    if d[:2] != b'#9':
        raise SystemExit('not a phoenix record')
    total = int(d[11:20])
    fs = float(d[79:88])
    on = [d[75 + i:76 + i] == b'1' for i in range(4)]
    data = d[128:128 + total]
    chans = [i for i in range(2) if on[i]]
    out = {c: bytearray() for c in chans}
    k = 0
    for i in range(0, len(data), 2000):
        out[chans[k % len(chans)]] += data[i:i + 2000]
        k += 1
    return fs, {c: [b - 256 if b > 127 else b for b in v] for c, v in out.items()}


def crossings(x):
    mid = (max(x) + min(x)) / 2
    up = [i for i in range(1, len(x)) if x[i - 1] < mid <= x[i]]
    return up


def main():
    fs, ch = parse(sys.argv[1])
    want = float(sys.argv[2]) if len(sys.argv) > 2 else 1000.0
    bad = 0
    for c, x in sorted(ch.items()):
        up = crossings(x)
        f = (len(up) - 1) / ((up[-1] - up[0]) / fs) if len(up) > 2 else 0
        # continuity: largest step relative to the signal's range
        jump = max(abs(x[i] - x[i - 1]) for i in range(1, len(x)))
        span = max(x) - min(x)
        print('CH%d: %d samples at %.6g Sa/s (%.6g s), min %d max %d, %d rising '
              'crossings, f = %.5g Hz, largest step %d codes' %
              (c + 1, len(x), fs, len(x) / fs, min(x), max(x), len(up), f, jump))
        if c == 0:
            if len(up) > 2 and abs(f / want - 1) > 0.01:
                bad = 1
            # a sine sampled at >= 20 points a period steps < 1/3 of its range
            if fs / want >= 20 and jump > span / 3 + 1:
                bad = 1
    sys.exit(bad)


main()
