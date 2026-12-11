#!/usr/bin/env python3
"""dsomod_rate.py - is a record's sample rate real, or is every other sample made up?

    dsomod_rate.py dsomod_wave_001.bin          CH1 (or the only channel on)
    dsomod_rate.py --ch 2 FILE                  another channel
    dsomod_rate.py --max 400000 FILE            look at more samples (default 100000)

The file is a record saved by "dsomod wave" (docs/QUICK_FETCH.md). The question
comes from docs/FPGA_INTERFACE.md ("Which chip is which", "What the FPGA writes
into the ADC"): with one channel on, the FPGA asks the ADC, a dual 500 MSa/s
part (most likely a Mxtronics MXT2002, a copy of TI's ADC08D500), to
interleave its two converters for 1 GSa/s. If it does not interleave, a record
that says 1 GSa/s holds only 500 MSa/s of measured samples. Whatever fills the
places between them shows in the record:

* copies, or two samples taken at the same moment: within each pair the
  samples hardly differ, while from one pair to the next they do;
* samples computed from their neighbours (any fixed interpolation): one sample
  in two can be predicted from the samples around it to within the rounding
  of its value, the others only to within the ADC's noise.

Each sample measured on its own shows neither. Then the even/odd lines say how
well the two converters match: a sine is fitted to the whole record for its
frequency (IEEE 1057), then one to the even and one to the odd samples at that
frequency, and their difference is the odd samples' offset (counts), gain (%)
and timing (ps, late or early against halfway between the even ones), with
+- twice the standard error from the noise left over. From these come the
image at fs/2 - f and the tone at fs/2 the mismatch puts in a spectrum, in dBc
(power against the sine's). The +- leaves out rounding to whole counts: below
0.7 counts rms of noise, or with a sine locked to the sample clock (a simple
fraction of it, such as 25 MHz at 1 GSa/s), the output says so.

The record needs a fast signal for this: a sine whose period spans 10 to 100
samples (10 to 100 MHz at 1 GSa/s) a few divisions high, not clipped, at a
frequency that is not a round fraction of the sample rate (25.0137 MHz, not
25). Some noise helps, so a sensitive V/div is good. Two or three records at
different settings tell more than one.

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


def lsq(cols, y):
    """least squares y = sum(w_k * cols[k]); a column None is the constant 1"""
    k, m = len(cols), len(y)
    ata = [[0.0] * k for _ in range(k)]
    atb = [0.0] * k
    for r in range(k):
        for c in range(r, k):
            if cols[r] is None and cols[c] is None:
                v = float(m)
            elif cols[r] is None or cols[c] is None:
                v = float(sum(cols[c] if cols[r] is None else cols[r]))
            else:
                v = float(sum(map(operator.mul, cols[r], cols[c])))
            ata[r][c] = ata[c][r] = v
        atb[r] = float(sum(y)) if cols[r] is None else float(sum(map(operator.mul, cols[r], y)))
    return solve(ata, atb)


def crossings(x, mean, h):
    """the upward crossings of the mean, to a fraction of a sample, with hysteresis h"""
    t, state, below = [], None, None
    for i, v in enumerate(x):
        if v < mean:
            below = i
        s = 1 if v > mean + h else (-1 if v < mean - h else state)
        if state == -1 and s == 1 and below is not None:
            a, b = x[below], x[below + 1]
            t.append(below + (mean - a) / (b - a))
        state = s
    return t


def sine_fit(x):
    """a sine fitted to the whole record (IEEE 1057, four parameters), its
    frequency first estimated from the crossings. Returns (w, tau, cos, sin,
    rms left over) with w in radians per sample, or a reason string"""
    n = len(x)
    mean = sum(x) / n
    std = math.sqrt(sum((v - mean) ** 2 for v in x) / n)
    t = crossings(x, mean, max(1.0, std / 4))
    if len(t) < 10:
        return "too few periods in the record"
    d = sorted(t[k + 1] - t[k] for k in range(len(t) - 1))
    p0 = d[len(d) // 2]
    idx = [0]
    for k in range(1, len(t)):
        idx.append(idx[-1] + max(1, int(round((t[k] - t[k - 1]) / p0))))
    sol = lsq([idx, None], t)
    if not sol or sol[0] <= 2:
        return "no period found"
    w = 2 * math.pi / sol[0]
    nc = (n - 1) / 2.0
    tau = [i - nc for i in range(n)]
    taus = [v / n for v in tau]
    for _ in range(8):
        c = [math.cos(w * v) for v in tau]
        s = [math.sin(w * v) for v in tau]
        abc = lsq([c, s, None], x)
        if abc is None:
            return "the fit failed"
        a, b = abc[0], abc[1]
        g = [v * (b * ci - a * si) for v, ci, si in zip(taus, c, s)]
        sol = lsq([c, s, None, g], x)
        if sol is None:
            return "the fit failed"
        dw = sol[3] / n
        w += dw
        if abs(dw) * n < 1e-7:
            break
    c = [math.cos(w * v) for v in tau]
    s = [math.sin(w * v) for v in tau]
    abc = lsq([c, s, None], x)
    if abc is None:
        return "the fit failed"
    rms = math.sqrt(sum((v - abc[0] * ci - abc[1] * si - abc[2]) ** 2
                        for v, ci, si in zip(x, c, s)) / n)
    return w, tau, c, s, rms, std


def mismatch(x):
    """how the odd samples differ from the even ones, from a sine fitted to
    each half at the frequency of the whole record: offset, gain, timing, and
    the image and the fs/2 tone they make. Two interleaved converters that do
    not match show here. A dict; "why" says when there is no answer"""
    r = sine_fit(x)
    if isinstance(r, str):
        return {"why": r}
    w, tau, c, s, rms, std = r
    f = w / (2 * math.pi)
    out = {"f": f, "rms": rms}
    if rms > 0.5 * std:
        out["why"] = "the record is not a single sine"
        return out
    if abs(f - 0.25) < 0.02:
        out["why"] = "the sine is too near a quarter of the sample rate: its image falls on it"
        return out
    if f > 0.47:
        out["why"] = "the sine is too near half the sample rate"
        return out
    z, off, sig, m = [], [], [], []
    for p in (0, 1):
        cp, sp, yp = c[p::2], s[p::2], x[p::2]
        abc = lsq([cp, sp, None], yp)
        if abc is None:
            out["why"] = "the fit failed"
            return out
        a, b, k = abc
        z.append(complex(a, -b))
        off.append(k)
        sig.append(math.sqrt(sum((v - a * ci - b * si - k) ** 2
                                 for v, ci, si in zip(yp, cp, sp)) / len(yp)))
        m.append(len(yp))
    amp = [abs(v) for v in z]
    if min(amp) <= 0:
        out["why"] = "the fit failed"
        return out
    theta = math.atan2((z[1] / z[0]).imag, (z[1] / z[0]).real)
    se_amp = [sig[p] * math.sqrt(2.0 / m[p]) for p in (0, 1)]
    # a sine locked to the sample clock, f = k/q of the sample rate, puts each
    # half's samples on only a few points of its period, where rounding to
    # whole counts does not average out
    for q in range(1, 2001):
        if abs(f * q - round(f * q)) < 0.5 / len(x):
            out["locked"] = (int(round(f * q)), q, q // math.gcd(q, 2))
            break
    out.update({
        "noise": math.sqrt((sig[0] ** 2 + sig[1] ** 2) / 2),
        "amp": abs(z[0] + z[1]) / 2,
        "offset": off[1] - off[0],
        "se_offset": math.hypot(sig[0] / math.sqrt(m[0]), sig[1] / math.sqrt(m[1])),
        "gain": amp[1] / amp[0] - 1,
        "se_gain": math.hypot(se_amp[0] / amp[0], se_amp[1] / amp[1]),
        "skew": theta / w,
        "se_skew": math.hypot(se_amp[0] / amp[0], se_amp[1] / amp[1]) / w,
        "image": abs(z[0] - z[1]) / abs(z[0] + z[1]),
        # power against the sine's: a tone at fs/2, (-1)^n d/2, has the power
        # (d/2)^2, a sine of the same amplitude half that
        "tone": math.sqrt(2) * abs(off[1] - off[0]) / abs(z[0] + z[1]),
    })
    return out


def db(v):
    return "below -120" if v < 1e-6 else "%.1f" % (20 * math.log10(v))


NOISY = 0.7   # counts rms in each half, below which rounding can shift the results
LOCKED = 200  # points of the period seen by each half, below which a locked sine needs
LOCKED_NOISE = 1.0  # this much noise


def report_mismatch(mm, sr):
    """the lines main prints for mismatch()"""
    lines = []
    fs = ("%.6g MHz" % (mm["f"] * sr / 1e6)) if sr else (
        "%.6f of the sample rate" % mm["f"]) if "f" in mm else ""
    if "why" in mm:
        if fs:
            lines.append("sine:     " + fs)
        lines.append("even/odd: no answer: " + mm["why"])
        return lines
    lines.append("sine:     %s, %.2f counts, %.2f counts rms of noise left over in each half"
                 % (fs, mm["amp"], mm["noise"]))
    sk = mm["skew"]
    lines.append("even/odd: the odd samples against the even ones (+- twice the standard error):")
    lines.append("          offset %+.3f counts (+- %.3f)" % (mm["offset"], 2 * mm["se_offset"]))
    lines.append("          gain   %+.3f %% (+- %.3f %%)" % (100 * mm["gain"], 200 * mm["se_gain"]))
    if sr:
        lines.append("          timing %+.2f ps, %s by %.3f %% of a sample period (+- %.2f ps)"
                     % (sk / sr * 1e12, "late" if sk >= 0 else "early", 100 * abs(sk),
                        2 * mm["se_skew"] / sr * 1e12))
        lines.append("          image  %s dBc at %.6g MHz (fs/2 - f); tone %s dBc at %.6g MHz (fs/2)"
                     % (db(mm["image"]), (0.5 - mm["f"]) * sr / 1e6, db(mm["tone"]), sr / 2e6))
    else:
        lines.append("          timing %+.4f of a sample period (+- %.4f)" % (sk, 2 * mm["se_skew"]))
        lines.append("          image  %s dBc at fs/2 - f; tone %s dBc at fs/2"
                     % (db(mm["image"]), db(mm["tone"])))
    if mm["noise"] < NOISY:
        lines.append("          careful: little noise (%.2f counts rms), so rounding to whole "
                     "counts can move these beyond the +-; use a more sensitive V/div"
                     % mm["noise"])
    lk = mm.get("locked")
    if lk and lk[2] < LOCKED and mm["noise"] < LOCKED_NOISE:
        lines.append("          careful: the sine is locked to the sample clock (%d/%d of the "
                     "sample rate), so each half sees only %d points of its period and "
                     "rounding does not average out; move its frequency a little (0.1 %% "
                     "is plenty)" % (lk[0], lk[1], lk[2]))
    return lines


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
    r["signal_ok"] = not why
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
    if r["verdict"] in ("pairs", "computed"):
        print("even/odd: not shown: half the samples are not measured")
    elif r.get("signal_ok"):
        if len(ch) > 1:
            print("note:     with two channels on, the even and odd samples come from one "
                  "converter (inferred): the lines below are a reference")
        for line in report_mismatch(mismatch(x), sr):
            print(line)
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, ValueError) as e:
        print("dsomod_rate: %s" % e, file=sys.stderr)
        sys.exit(1)
