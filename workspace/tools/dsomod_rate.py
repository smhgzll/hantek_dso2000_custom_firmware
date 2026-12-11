#!/usr/bin/env python3
"""dsomod_rate.py - is a record's sample rate real, or is every other sample made up?

    dsomod_rate.py dsomod_wave_001.bin          CH1 (or the only channel on)
    dsomod_rate.py --ch 2 FILE                  another channel
    dsomod_rate.py --max 400000 FILE            look at more samples (default 100000)

The file is a record saved by "dsomod wave" (docs/QUICK_FETCH.md). The question
comes from docs/FPGA_INTERFACE.md ("Which chip is which", "What the FPGA writes
into the ADC"): with one channel on, the FPGA asks the ADC, a dual 500 MSa/s
part, to interleave its two converters for 1 GSa/s, but the ADC sits in the
package of a part that cannot. If it does not interleave, a record that says
1 GSa/s holds only 500 MSa/s of measured samples. Whatever fills the places
between them shows in the record:

* copies, or two samples taken at the same moment: within each pair the
  samples hardly differ, while from one pair to the next they do;
* samples computed from their neighbours (any fixed interpolation): one sample
  in two can be predicted from the samples around it to within the rounding
  of its value, the others only to within the ADC's noise.

Each sample measured on its own shows neither. The record needs a fast signal
for this: a sine whose period spans 10 to 100 samples (10 to 100 MHz at
1 GSa/s) a few divisions high, not clipped. Some noise helps, so a sensitive
V/div is good. Two or three records at different settings tell more than one.

Python 3, standard library only.
"""
import argparse
import math
import operator
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from dsomod_wave import HDR, channels, parse_header  # noqa: E402

# neighbours of the other phase used on each side (offsets 1, 3, ... 2n-1); each
# is tried and the best kept, since many taps on a clean sine also fit noise
TAPS = (1, 2, 4, 8)
BIG = 0.75  # a residual beyond this is more than the rounding of a computed value


def solve(a, b):
    """solve a x = b (small, dense) by Gaussian elimination with pivoting"""
    n = len(b)
    m = [row[:] + [b[i]] for i, row in enumerate(a)]
    for c in range(n):
        p = max(range(c, n), key=lambda r: abs(m[r][c]))
        if abs(m[p][c]) < 1e-12:
            return None
        m[c], m[p] = m[p], m[c]
        for r in range(n):
            if r != c:
                f = m[r][c] / m[c][c]
                if f:
                    for k in range(c, n + 1):
                        m[r][k] -= f * m[c][k]
    return [m[i][n] / m[i][i] for i in range(n)]


def predict(x, phase):
    """least-squares prediction of the samples at index = phase (mod 2) from
    n neighbours of the other phase on each side, for each n in TAPS; the best
    is kept: fewest residuals beyond BIG counts, then the lowest rms. Returns
    (rms, residuals beyond BIG, samples predicted, n) or None"""
    lo = 2 * max(TAPS)
    start = lo + ((phase - lo) % 2)
    stop = len(x) - lo
    if stop <= start:
        return None
    y = x[start:stop:2]
    m = len(y)
    offs = [o for k in range(max(TAPS)) for o in (-(2 * k + 1), 2 * k + 1)]
    cols = [x[start + o:start + o + 2 * m:2] for o in offs]
    # the normal equations of the largest set, once; the smaller sets use the
    # first 2n columns and the constant
    nv = len(offs)
    ata = [[0.0] * (nv + 1) for _ in range(nv + 1)]
    atb = [0.0] * (nv + 1)
    for r in range(nv):
        for c in range(r, nv):
            ata[r][c] = ata[c][r] = float(sum(map(operator.mul, cols[r], cols[c])))
        ata[r][nv] = ata[nv][r] = float(sum(cols[r]))
        atb[r] = float(sum(map(operator.mul, cols[r], y)))
    ata[nv][nv] = float(m)
    atb[nv] = float(sum(y))
    best = None
    for n in TAPS:
        use = list(range(2 * n)) + [nv]
        w = solve([[ata[r][c] for c in use] for r in use], [atb[r] for r in use])
        if w is None:
            continue
        pred = [w[-1]] * m
        for k in range(2 * n):
            wk = w[k]
            pred = [p + wk * v for p, v in zip(pred, cols[k])]
        res = [v - p for v, p in zip(y, pred)]
        big = sum(1 for e in res if e > BIG or e < -BIG)
        rms = math.sqrt(sum(e * e for e in res) / m)
        if best is None or (big, rms) < (best[1], best[0]):
            best = (rms, big, m, n)
    return best


def analyse(x):
    """the numbers and a verdict for one channel's counts"""
    n = len(x)
    r = {"n": n}
    mean = sum(x) / n
    r["std"] = math.sqrt(sum((v - mean) ** 2 for v in x) / n)
    lo, hi = min(x), max(x)
    r["clipped"] = sum(1 for v in x if v >= 127 or v <= -128) / n
    # crossings of the mean with a little hysteresis -> samples per period
    h = max(1.0, r["std"] / 4)
    state, cross = None, 0
    for v in x:
        s = 1 if v > mean + h else (-1 if v < mean - h else state)
        if state is not None and s != state:
            cross += 1
        state = s
    r["period"] = 2.0 * n / cross if cross else float("inf")
    d = [abs(x[i + 1] - x[i]) for i in range(n - 1)]
    de = sum(d[0::2]) / len(d[0::2])
    do = sum(d[1::2]) / len(d[1::2])
    r["step_even"], r["step_odd"] = de, do
    # how much of the local slope each step carries: the step x[i+1] - x[i]
    # against the slope from the samples around it, (x[i+2] - x[i-1]) / 3,
    # which share no sample (and so no noise) with it. Measured samples: the
    # same for both kinds of step. Copies or two samples of one moment: none
    # within a pair. A regression, so it sees this under heavy noise too.
    beta = []
    for p in (0, 1):
        sdg = sgg = 0
        for i in range(p + 2, n - 2, 2):
            g = x[i + 2] - x[i - 1]
            sdg += (x[i + 1] - x[i]) * g
            sgg += g * g
        beta.append(max(0.0, 3.0 * sdg / sgg) if sgg else 0.0)
    r["slope"] = beta
    r["pair_ratio"] = min(beta) / max(beta) if max(beta) else 1.0
    eq = [sum(1 for v in d[p::2] if v == 0) / len(d[p::2]) for p in (0, 1)]
    r["equal"] = max(eq)
    p0, p1 = predict(x, 0), predict(x, 1)
    r["pred"] = (p0, p1)

    why = []
    if r["clipped"] > 0.01:
        why.append("%.1f %% of the samples are at the end of the range: lower the amplitude"
                   % (100 * r["clipped"]))
    if r["std"] < 2:
        why.append("the signal is too small (%.1f counts rms): a few divisions are needed"
                   % r["std"])
    if r["period"] > 200:
        why.append("the signal is too slow (about %.0f samples per period): use one with "
                   "10 to 100" % r["period"])
    if hi - lo < 8:
        why.append("the record spans only %d counts" % (hi - lo))
    if why:
        r["verdict"] = "unclear"
        r["why"] = why
        return r
    if p0 is None or p1 is None:
        r["verdict"] = "unclear"
        r["why"] = ["the prediction could not be solved (a constant or periodic record?)"]
        return r
    # a computed sample is its neighbours' weighted sum rounded to a count, so
    # once the weights are found it is predicted to within half a count; a
    # measured one carries its own noise, which no neighbour knows
    big_lo, big_hi = sorted((p0[1], p1[1]))
    rows = min(p0[2], p1[2])
    few, many = max(2, rows // 5000), max(30, rows // 500)
    if r["pair_ratio"] < 0.5:
        r["verdict"] = "pairs"
    elif big_lo <= few and big_hi >= many:
        r["verdict"] = "computed"
    elif big_lo >= many and big_lo >= 0.5 * big_hi and r["pair_ratio"] > 0.8:
        r["verdict"] = "measured"
    else:
        r["verdict"] = "unclear"
        if big_hi < many:
            r["why"] = ["too little noise to tell: use a more sensitive V/div (the signal "
                        "smaller on screen is fine)"]
        else:
            r["why"] = ["the two tests do not agree; try a faster signal or a more "
                        "sensitive V/div"]
    return r


VERDICTS = {
    "pairs": "the samples come in pairs that hardly differ: copies, or two samples taken "
             "at the same moment. The record holds half its stated rate of measured samples.",
    "computed": "one sample in two is computed from its neighbours. The record holds half "
                "its stated rate of measured samples.",
    "measured": "every sample looks measured on its own: the stated rate looks real.",
    "unclear": "no answer from this record.",
}


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("file", help='a file written by "dsomod wave" ("-" = stdin)')
    ap.add_argument("--ch", type=int, help="the channel (default: CH1, or the only one on)")
    ap.add_argument("--max", type=int, default=100000, help="samples to look at")
    a = ap.parse_args()
    raw = sys.stdin.buffer.read() if a.file == "-" else open(a.file, "rb").read()
    info = parse_header(raw[:HDR])
    data = raw[HDR:HDR + info["total"]]
    ch = channels(info, data)
    c = a.ch or (1 if 1 in ch else min(ch))
    if c not in ch:
        raise ValueError("CH%d is not on in this record (on: %s)"
                         % (c, ", ".join("CH%d" % k for k in sorted(ch))))
    x = ch[c][:a.max]
    if len(x) < 1000:
        raise ValueError("CH%d has only %d samples; 1000 or more are needed" % (c, len(x)))
    sr = info["srate"]
    print("record:   CH%d, %d samples looked at, %s Sa/s stated, channels on: %s"
          % (c, len(x), "%.4g" % sr if sr else "?", ", ".join("CH%d" % k for k in sorted(ch))))
    if len(ch) > 1:
        print("note:     with two channels on the stated rate is already the ADC's own; "
              "turn CH2 off to test 1 GSa/s")
    r = analyse(x)
    print("signal:   %.1f counts rms, about %.1f samples per period, %.2f %% clipped"
          % (r["std"], r["period"], 100 * r["clipped"]))
    print("steps:    %.2f counts from even to odd samples, %.2f from odd to even "
          "(equal neighbours %.1f %%)" % (r["step_even"], r["step_odd"], 100 * r["equal"]))
    print("slope:    the steps carry %.2f and %.2f of the local slope (ratio %.2f)"
          % (r["slope"][0], r["slope"][1], r["pair_ratio"]))
    for p, res in enumerate(r["pred"]):
        if res:
            print("predict:  %s samples from the others: %.2f counts rms, %d of %d off by "
                  "more than %.2f (%d each side)"
                  % ("even" if p == 0 else "odd ", res[0], res[1], res[2], BIG, res[3]))
    print("verdict:  " + VERDICTS[r["verdict"]])
    for w in r.get("why", []):
        print("          " + w)
    if r["verdict"] in ("pairs", "computed") and sr:
        print("          measured rate: about %.4g Sa/s" % (sr / 2))
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, ValueError) as e:
        print("dsomod_rate: %s" % e, file=sys.stderr)
        sys.exit(1)
