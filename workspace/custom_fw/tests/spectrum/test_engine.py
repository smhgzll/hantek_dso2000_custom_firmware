#!/usr/bin/env python3
"""dsomod's spectrum engine (src/dsomod/sfft.c, spec_dsp.c, spec_meas.c)
built with the host's gcc and checked against NumPy and SciPy, and against
what the synthetic signals in fixtures.py are known to contain.

    python3 -I tests/spectrum/test_engine.py        (from workspace/custom_fw)
    make test-spectrum

Needs gcc, NumPy and SciPy. Exit status 1 if anything fails.
"""
import os
import subprocess
import sys
import tempfile

import numpy as np
from scipy import signal

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import fixtures as fx  # noqa: E402

SRC = os.path.normpath(os.path.join(HERE, "..", "..", "src", "dsomod"))
FAILS = []
TMP = tempfile.mkdtemp(prefix="spectest")
BIN = os.path.join(TMP, "sfft_host")

SCIPY_WIN = {
    "rect": lambda n, p: signal.get_window("boxcar", n),
    "hann": lambda n, p: signal.get_window("hann", n),
    "hamming": lambda n, p: signal.get_window("hamming", n),
    "blackman": lambda n, p: signal.get_window("blackman", n),
    "bh4": lambda n, p: signal.get_window("blackmanharris", n),
    "flattop": lambda n, p: signal.get_window("flattop", n),
    "kaiser": lambda n, p: signal.get_window(("kaiser", p or 9.0), n),
    "gauss": lambda n, p: signal.get_window(("gaussian", n / (2 * (p or 2.5))), n),
    "bartlett": lambda n, p: signal.get_window("bartlett", n),
    "nuttall": lambda n, p: signal.get_window("nuttall", n),
    "tukey": lambda n, p: signal.get_window(("tukey", p or 0.5), n),
}
LOBE = {"rect": 2, "hann": 3, "hamming": 3, "blackman": 4, "bh4": 5, "flattop": 6, "kaiser": 4, "gauss": 4,
        "bartlett": 3, "nuttall": 5, "tukey": 3}


def check(ok, what):
    print(("ok   " if ok else "FAIL ") + what)
    if not ok:
        FAILS.append(what)


def build():
    srcs = [os.path.join(HERE, "sfft_host.c")] + [os.path.join(SRC, f) for f in ("sfft.c", "spec_dsp.c", "spec_meas.c")]
    subprocess.run(["gcc", "-O2", "-Wall", "-Wextra", "-Werror", "-I" + SRC, "-o", BIN] + srcs + ["-lm"], check=True)


def run(*args):
    r = subprocess.run([BIN] + [str(a) for a in args], capture_output=True, text=True)
    if r.returncode:
        raise RuntimeError("sfft_host %s: %d %s" % (" ".join(map(str, args)), r.returncode, r.stderr))
    return r.stdout


def put(name, arr, dtype):
    p = os.path.join(TMP, name)
    np.asarray(arr).astype(dtype).tofile(p)
    return p


def rows(text):
    return np.array([[float(v) for v in ln.split()] for ln in text.strip().splitlines()])


def db(v):
    return 10 * np.log10(np.maximum(v, 1e-300))


# ---------------------------------------------------------------- FFT
def test_rfft():
    rng = np.random.default_rng(10)
    worst = 0
    for lg in range(4, 17):
        n = 1 << lg
        for kind in ("int16", "codes", "tiny"):
            if kind == "int16":
                x = rng.integers(-32768, 32768, n)
            elif kind == "codes":
                x = np.round(100 * np.cos(2 * np.pi * 0.1234 * np.arange(n)) + rng.normal(0, 2, n))
            else:
                x = rng.integers(-2, 3, n)
            px = put("x.i16", x, "<i2")
            for wname in ("none", "bh4"):
                out = rows(run("rfft", n, wname, 0, px))
                X = out[:, 1] + 1j * out[:, 2]
                w = np.ones(n) if wname == "none" else np.minimum(np.round(SCIPY_WIN["bh4"](n, 0) * 32768) / 32768,
                                                                  32767 / 32768)
                ref = np.fft.rfft(x * w)
                err = np.max(np.abs(X - ref)) / max(np.max(np.abs(ref)), 1e-9)
                worst = max(worst, err)
    check(worst < 5e-7, "rfft 16..65536 points against numpy.fft.rfft (worst error %.2g of the peak)" % worst)


def test_cfft():
    rng = np.random.default_rng(11)
    worst = 0
    for lg in (4, 8, 12, 15):
        n = 1 << lg
        z = rng.integers(-2000, 2000, 2 * n)
        pz = put("z.i16", z, "<i2")
        out = rows(run("cfft", n, pz))
        Z = out[:, 1] + 1j * out[:, 2]
        ref = np.fft.fft(z[0::2] + 1j * z[1::2])
        worst = max(worst, np.max(np.abs(Z - ref)) / np.max(np.abs(ref)))
    check(worst < 2e-7, "complex FFT against numpy.fft.fft (worst %.2g)" % worst)


def win_metrics(w, pad=64):
    """bandwidths, scalloping and the highest side lobe of a float window
    from a zero-padded FFT (pad points per bin), refined near the edges"""
    n = len(w)
    W = np.abs(np.fft.rfft(w, n * pad))
    W /= W[0]
    f = np.arange(len(W)) / pad
    i0 = np.argmax(W < 0.1)                    # past the top (a flat top rises a little first)
    first_min = i0 + np.argmax(np.diff(W[i0:]) > 0)   # the main lobe's first null
    side = 20 * np.log10(np.max(W[first_min:first_min + 40 * pad]))
    def width(level):
        i = np.argmax(W < level)
        x0, x1, y0, y1 = f[i - 1], f[i], W[i - 1], W[i]
        return 2 * (x0 + (level - y0) * (x1 - x0) / (y1 - y0))
    return dict(bw3=width(10 ** (-3 / 20)), bw6=width(0.5), scallop=-20 * np.log10(W[pad // 2]), sidelobe=side,
                null=f[first_min])


def test_windows():
    for name, mk in SCIPY_WIN.items():
        for n in (64, 1000, 4096):
            out = run("win", name, n, 0).strip().splitlines()
            meta = {ln.split()[0]: float(ln.split()[1]) for ln in out[:8]}
            coef = np.array([int(v) for v in out[8:]]) / 32768
            ref = mk(n, 0)
            err = np.max(np.abs(coef - np.minimum(ref, 32767 / 32768)))
            ok = err <= 0.6 / 32768
            enbw_ref = n * np.sum(ref ** 2) / np.sum(ref) ** 2
            ok_e = abs(meta["enbw"] - enbw_ref) / enbw_ref < 2e-4
            ok_cg = abs(meta["cg"] - np.mean(ref)) < 1e-4
            if n == 4096:
                m = win_metrics(ref)
                ok_m = (abs(meta["bw3"] - m["bw3"]) / m["bw3"] < 0.01 and abs(meta["bw6"] - m["bw6"]) / m["bw6"] < 0.01
                        and abs(meta["scallop"] - m["scallop"]) < 0.03
                        # Q15 coefficients lift side lobes below -90 dB a little
                        and abs(meta["sidelobe"] - m["sidelobe"]) < (2.0 if m["sidelobe"] < -90 else 0.6))
                check(ok_m, "window %-8s bandwidths/scalloping/side lobe vs SciPy at 4096: bw3 %.4f (%.4f) bw6 %.4f (%.4f) "
                      "scallop %.3f (%.3f) dB side lobe %.2f (%.2f) dB" % (name, meta["bw3"], m["bw3"], meta["bw6"], m["bw6"],
                                                                          meta["scallop"], m["scallop"], meta["sidelobe"], m["sidelobe"]))
            check(ok and ok_e and ok_cg, "window %-8s n=%d coefficients (err %.2g LSB) ENBW %.5f (%.5f) CG %.5f"
                  % (name, n, err * 32768, meta["enbw"], enbw_ref, meta["cg"]))


def test_levels():
    m = {ln.split()[0]: float(ln.split()[1]) for ln in run("levels").splitlines()}
    check(m["log2"] < 3e-5 and m["db"] < 0.0025 and m["exp2rel"] < 2e-5,
          "log2 / dB / exp2 tables (worst %.2g, %.2g dB, %.2g relative)" % (m["log2"], m["db"], m["exp2rel"]))


def ref_detect(p, k0, k1, npts, det):
    per = (k1 - k0) / npts
    out = []
    for c in range(npts):
        a = k0 + c * per
        b = a + per
        if per <= 1:
            kc = int(np.clip(np.floor((a + b) / 2 + 0.5), 0, len(p) - 1))
            out.append(p[kc])
            continue
        ia, ib = int(np.ceil(a)), int(np.ceil(b)) - 1
        ib = max(ib, ia)
        ia, ib = max(ia, 0), min(ib, len(p) - 1)
        seg = p[ia:ib + 1].astype(np.float64)
        if det == "sample":
            out.append(p[(ia + ib) // 2])
        elif det == "pos":
            out.append(seg.max())
        elif det == "neg":
            out.append(seg.min())
        elif det == "normal":
            imx = ia + int(np.argmax(seg))
            noise = len(seg) > 2 and imx != ia and imx != ib
            out.append(seg.min() if noise and (c & 1) else seg.max())
        elif det == "rms":
            out.append(seg.mean())
        elif det == "avg":
            out.append(np.mean(np.sqrt(seg)) ** 2)
        elif det == "log":
            out.append(2 ** np.mean(np.log2(seg)))
    return np.array(out)


def test_detectors():
    rng = np.random.default_rng(12)
    p = (rng.exponential(1e-6, 4097) + 1e-12).astype(np.float32)
    p[1000] = 1e-2
    pp = put("p.f32", p, "<f4")
    for det in ("sample", "pos", "neg", "normal", "rms", "avg", "log"):
        worst = 0
        for (k0, k1, npts) in ((0, 4096, 700), (100.5, 2900.25, 650), (1000, 1100, 700), (0, 4096, 4096)):
            got = np.array([float(v) for v in run("detect", det, npts, k0, k1, pp).split()])
            ref = ref_detect(p, k0, k1, npts, det)
            worst = max(worst, np.max(np.abs(got - ref) / np.maximum(ref, 1e-30)))
        check(worst < 1e-5, "detector %-6s against a NumPy model (worst %.2g)" % (det, worst))
    # the detectors on one signal: a tone and noise, one column covering many bins
    got = {d: float(run("detect", d, 1, 990, 1010, pp)) for d in ("pos", "neg", "rms", "sample")}
    check(got["pos"] == p[1000] and got["neg"] <= got["rms"] <= got["pos"],
          "detectors on a tone in noise: pos = the tone, neg <= rms <= pos")


def test_curve():
    rng = np.random.default_rng(31)
    p = (rng.exponential(1e-6, 513) + 1e-12).astype(np.float32)
    pp = put("p.f32", p, "<f4")
    got = np.array([float(v) for v in run("detect", "curve", 1001, 99.95, 200.05, pp).split()])
    k = 99.95 + (np.arange(1001) + 0.5) * 100.1 / 1001
    ref = np.exp(np.interp(k, np.arange(513), np.log(p)))
    on = np.abs(k - np.round(k)) < 1e-6
    check(np.max(np.abs(got / ref - 1)) < 1e-4 and on.sum() > 90 and np.max(np.abs(got[on] / p[np.round(k[on]).astype(int)] - 1)) < 1e-4,
          "the curve between few bins: straight in dB, through every bin")
    got = np.array([float(v) for v in run("detect", "curve", 100, -10, 10, pp).split()])
    check(not got[:40].any() and got[60:].all(), "and nothing outside the measured bins")


def test_single_bins():
    rng = np.random.default_rng(13)
    n = 4096
    x = np.round(1000 * np.cos(2 * np.pi * 0.0912 * np.arange(n) + 0.4) + rng.normal(0, 30, n))
    px = put("x.i16", x, "<i2")
    worst = 0
    for k in (0, 1, 0.3, 17, 373.4, 1000.25, 2047, 2047.7, 2048, 3001):
        re, im = map(float, run("goertzel", n, k, px).split())
        ref = np.sum(x * np.exp(-2j * np.pi * k * np.arange(n) / n))
        worst = max(worst, abs(re + 1j * im - ref) / np.max(np.abs(np.fft.fft(x))))
    check(worst < 3e-7, "Goertzel (fractional bins too, next to DC and Nyquist) against the DFT sum (worst %.2g)" % worst)
    worst = 0
    w = np.minimum(np.round(SCIPY_WIN["bh4"](n, 0) * 32768) / 32768, 32767 / 32768)
    for fr in (0.01, 0.0912, 0.25, 0.4999):
        re, im = map(float, run("dftat", n, fr, "bh4", px).split())
        ref = np.sum(x * w * np.exp(-2j * np.pi * fr * np.arange(n)))
        worst = max(worst, abs(re + 1j * im - ref) / np.sum(np.abs(x * w)))
    check(worst < 2e-4, "DFT at any frequency (sine table) against the exact sum (worst %.2g of sum|x|)" % worst)


def test_ddc():
    n = 20000
    rng = np.random.default_rng(14)
    x = np.round(3000 * np.cos(2 * np.pi * 0.21 * np.arange(n)) + 500 * np.cos(2 * np.pi * 0.05 * np.arange(n))
                 + rng.normal(0, 20, n))
    px = put("x.i16", x, "<i2")
    D, taps, cut = 8, 257, 0.45 / 8
    out = run("ddc", D, taps, cut, 0.2, px).splitlines()
    L = int(out[0].split()[1])
    iq = rows("\n".join(out[1:]))
    z = iq[:, 0] + 1j * iq[:, 1]
    # reference: float mix and the same filter design, float taps
    t = np.arange(L) - (L - 1) / 2
    h = 2 * cut * np.sinc(2 * cut * t) * (0.42 - 0.5 * np.cos(2 * np.pi * np.arange(L) / (L - 1))
                                          + 0.08 * np.cos(4 * np.pi * np.arange(L) / (L - 1)))
    h /= h.sum()
    m = x * np.exp(-2j * np.pi * 0.2 * np.arange(n))
    ref = np.array([np.sum(m[k * D:k * D + L] * h) for k in range(len(z))])
    err = np.max(np.abs(z - ref)) / 1500
    check(err < 2e-3, "DDC (mix, FIR, decimate by 8) against a float model (worst %.2g of the tone)" % err)
    check(abs(np.mean(np.abs(z[10:])) - 1500) < 3, "DDC: a tone of amplitude 3000 at +0.01 fs gives |iq| = 1500 (%.1f)"
          % np.mean(np.abs(z[10:])))


# ---------------------------------------------------------------- spectra
def spd(x, n, seg, win, fs, vpc=1.0, ovl=50, maxseg=1, dc=0, param=0):
    px = put("x.i16", x, "<i2")
    out = run("spd", n, seg, win, param, fs, vpc, ovl, maxseg, dc, px).splitlines()
    info = [float(v) for v in out[0].split()[1:]]
    return np.array([float(v) for v in out[1:]]), dict(segs=int(info[0]), clipped=int(info[1]), bins=int(info[2]),
                                                       df=info[3], f0=info[4], enbw=info[5], rbw=info[6])


def test_welch():
    rng = np.random.default_rng(15)
    fs = 1e6
    x = np.round(500 * np.cos(2 * np.pi * 123e3 * np.arange(65536) / fs) + rng.normal(0, 40, 65536))
    for (n, seg, win, ovl, maxseg, dc) in ((4096, 4096, "hann", 50, 1, 0), (4096, 4096, "bh4", 50, 31, 0),
                                           (8192, 4096, "flattop", 0, 8, 0), (2048, 2048, "kaiser", 75, 100, 0),
                                           (1024, 1024, "hann", 50, 20, 1)):
        P, info = spd(x, n, seg, win, fs, vpc=0.01, ovl=ovl, maxseg=maxseg, dc=dc)
        w = SCIPY_WIN[win](seg, 0)
        w = np.minimum(np.round(w * 32768) / 32768, 32767 / 32768)
        hop = seg - seg * ovl // 100
        nseg = min(maxseg, 1 + (len(x) - seg) // hop)
        xs = x[:(nseg - 1) * hop + seg] * 0.01
        f, ref = signal.welch(xs, fs, window=w, nperseg=seg, noverlap=seg - hop, nfft=n,
                              detrend="constant" if dc == 1 else False, scaling="spectrum")
        sel = slice(3, None) if dc else slice(None)
        err = np.max(np.abs(P[sel] - ref[sel])) / np.max(ref)
        rel_noise = np.median(np.abs(P[sel] - ref[sel]) / ref[sel])
        check(err < 1e-5 and rel_noise < 1e-3 and info["segs"] == nseg,
              "Welch %s N=%d seg=%d overlap %d%% %d segments%s vs scipy.signal.welch (err %.2g of the peak, median "
              "rel %.2g)" % (win, n, seg, ovl, nseg, " mean removed" if dc else "", err, rel_noise))
        enbw = seg * np.sum(w ** 2) / np.sum(w) ** 2
        check(abs(info["rbw"] - fs * np.sum(w ** 2) / np.sum(w) ** 2) < 1e-6 * fs and abs(info["enbw"] - enbw * n / seg) < 1e-6,
              "Welch %s: RBW = ENBW fs / seg (%.2f Hz), bins of fs / N" % (win, info["rbw"]))


def test_amplitude():
    """the spectrum's scale: a sine of amplitude A at any frequency reads
    A^2 / 2 (flat top: within its 0.01 dB scalloping), noise integrates to
    its variance"""
    fs = 1e6
    n = 8192
    worst = 0
    for f in (100e3, 100e3 + fs / n / 2, 123456.7, 250e3 + fs / n / 3):
        x, _ = fx.single_sine(n, fs, f, 1.0)
        c = np.round(x * 1000)
        P, info = spd(c, n, n, "flattop", fs, vpc=1e-3)
        worst = max(worst, abs(db(P.max()) - db(0.5)))
    check(worst < 0.03, "flat top: a 1 V sine reads 0.5 V^2 (-3.01 dBV) at any frequency (worst %.3f dB)" % worst)
    x, inf = fx.noise(65536, fs, 0.1)
    P, info = spd(np.round(x * 1000), 4096, 4096, "hann", fs, vpc=1e-3, ovl=50, maxseg=31)
    psd = np.mean(P[10:-10]) / (info["enbw"] * info["df"])
    check(abs(db(psd / inf["psd"])) < 0.3, "noise: the density reads sigma^2 / (fs / 2) (%.3g vs %.3g V^2/Hz)"
          % (psd, inf["psd"]))
    tot = np.sum(P) / info["enbw"]
    check(abs(db(tot / 0.01)) < 0.2, "noise: the sum of the bins / ENBW is the variance (%.4f vs 0.01 V^2)" % tot)


def test_zero_padding():
    fs = 1e6
    x, _ = fx.single_sine(4096, fs, 410.5 * fs / 4096)
    P1, i1 = spd(np.round(x * 1000), 4096, 4096, "hann", fs, vpc=1e-3)
    P4, i4 = spd(np.round(x * 1000), 16384, 4096, "hann", fs, vpc=1e-3)
    check(abs(i1["rbw"] - i4["rbw"]) < 1e-9 and abs(i4["df"] * 4 - i1["df"]) < 1e-9,
          "zero padding 4096 -> 16384: bins 4x finer, RBW unchanged (%.1f Hz)" % i4["rbw"])
    check(abs(db(P4.max()) - db(0.5)) < abs(db(P1.max()) - db(0.5)),
          "zero padding: less scalloping on an off-bin tone (%.2f dB vs %.2f dB)" % (db(P4.max() / 0.5), db(P1.max() / 0.5)))


def test_zoom():
    fs = 1e6
    n = 65536
    f = 200e3 + 37.3
    rng = np.random.default_rng(16)
    x = np.round(800 * np.cos(2 * np.pi * f * np.arange(n) / fs) + rng.normal(0, 20, n))
    px = put("x.i16", x, "<i2")
    D = 16
    out = run("zoom", 2048, 2048, "flattop", fs, 1e-3, D, 64 * D + 1, 0.45 / D, 200e3, 4, px).splitlines()
    info = [float(v) for v in out[0].split()[1:]]
    valid = float(out[1].split()[1])
    P = np.array([float(v) for v in out[2:]])
    df, f0 = info[3], info[4]
    k = np.argmax(P)
    check(abs(f0 + k * df - f) <= df, "zoom FFT x16: the tone at %.1f Hz found at %.1f Hz (bins %.2f Hz)"
          % (f, f0 + k * df, df))
    check(abs(db(P[k]) - db(0.32)) < 0.05, "zoom FFT: a 0.8 V tone reads 0.32 V^2 (%.3f dB off)" % (db(P[k]) - db(0.32)))
    lo, hi = int(len(P) * (1 - valid) / 2), int(len(P) * (1 + valid) / 2)
    m = np.ones(len(P), bool)
    m[k - 8:k + 9] = False
    m[:lo] = m[hi:] = False
    psd = np.mean(P[m]) / (info[5] * df)
    check(abs(db(psd / (0.02 ** 2 / (fs / 2)))) < 0.5, "zoom FFT: the noise density is right (%.3g vs %.3g V^2/Hz)"
          % (psd, 0.02 ** 2 / (fs / 2)))
    check(0.75 < valid < 0.85, "zoom FFT: the usable inner part is %.0f %% of the span" % (valid * 100))


def test_stft():
    fs = 1e6
    x, inf = fx.hopping(32768, fs)
    px = put("x.i16", np.round(x * 1000), "<i2")
    out = run("stft", 1024, "hann", 1024, fs, px).splitlines()
    r = int(out[0].split()[1])
    R = np.array([float(v) for v in out[1:]]).reshape(r, 513)
    f, t, S = signal.stft(np.round(x * 1000), fs, window=np.minimum(np.round(signal.get_window("hann", 1024) * 32768) / 32768,
                          32767 / 32768), nperseg=1024, noverlap=0, boundary=None, padded=False, detrend=False)
    peaks = f[np.argmax(R, axis=1)]
    exp = np.repeat(inf["freqs"], inf["dwell"] // 1024)[:r]
    check(np.all(np.abs(peaks - exp) <= 1e3), "STFT rows: the peak follows a frequency-hopping signal (%d rows)" % r)
    ref = np.abs(S.T) ** 2
    ref = ref / ref.max()
    got = R / R.max()
    check(np.max(np.abs(got - ref)) < 1e-5, "STFT against scipy.signal.stft (worst %.2g)" % np.max(np.abs(got - ref)))


def test_zerospan():
    fs = 1e6
    x, inf = fx.burst(16384, fs, 200e3, t_on=2e-3, period=5e-3, start=1e-3, a=0.5)
    px = put("x.i16", np.round(x * 1000), "<i2")
    out = run("zspan", fs, 1e-3, 200e3, 10e3, px).splitlines()
    dt, k = float(out[0].split()[1]), int(out[0].split()[2])
    env = np.array([float(v) for v in out[1:]])
    L = int(11.0 / (10e3 / 2 / fs)) | 1
    t = np.arange(k) * dt + (L - 1) / 2 / fs           # the filter's delay
    gate = (((t - 1e-3) % 5e-3) < 2e-3) & (t >= 1e-3)
    edge = np.zeros(k, bool)
    for e in (1e-3, 3e-3, 6e-3, 8e-3, 11e-3, 13e-3, 16e-3):
        edge |= np.abs(t - e) < 2.5e-4
    on = env[gate & ~edge]
    off = env[~gate & ~edge]
    check(abs(db(np.mean(on)) - db(0.125)) < 0.1 and np.max(off) < 0.125 * 1e-3,
          "zero span at 200 kHz, RBW 10 kHz: a 0.5 V burst reads 0.125 V^2 when on (%.3f dB), < -30 dB off"
          % (db(np.mean(on)) - db(0.125)))
    duty = np.mean(env[(t > 1e-3) & (t < 16e-3)] > 0.125 / 2)
    check(abs(duty - 0.4) < 0.03, "zero span: the burst's duty cycle 40 %% (%.1f %%)" % (duty * 100))


def test_counter():
    fs = 1e6
    x, inf = fx.clock_error(65536, fs, 100e3, ppm=50)
    c = np.round(x * 100)
    f, unc = map(float, run("counter", fs, 100e3, put("x.i16", c, "<i2")).split())
    check(abs(f - inf["f_seen"]) < max(5 * unc, 0.02), "counter: a 100 kHz tone with the clock 50 ppm fast reads %.4f Hz "
          "(expected %.4f, +-%.4f)" % (f, inf["f_seen"], unc))
    check(abs(f - 100e3) > 4, "counter: the 50 ppm clock error (5 Hz) is visible (%.2f Hz)" % (f - 100e3))


# ---------------------------------------------------------------- measurements
def meas(P, info, func, *args, lobe=5, avg=1, fmin=0.0, fmax=None):
    pp = put("P.f32", P, "<f4")
    fmax = fmax if fmax is not None else info["f0"] + (len(P) - 1) * info["df"]
    out = run("meas", pp, info["f0"], info["df"], info["enbw"], lobe, avg, fmin, fmax, func, *args)
    return out


def test_measurements():
    fs = 1e6
    # channel power of a tone and of band noise
    x, _ = fx.single_sine(16384, fs, 123.4e3, 0.7)
    P, info = spd(np.round(x * 150), 8192, 8192, "bh4", fs, vpc=1 / 150)
    chp = [float(v) for v in meas(P, info, "chp", 123.4e3, 5e3).split()]
    check(abs(db(chp[0] / 0.245)) < 0.02, "channel power over a 0.7 V tone: 0.245 V^2 (%.4f dB off)" % db(chp[0] / 0.245))
    x, inf = fx.band_noise(65536, fs, 100e3, 200e3, 0.1)
    P, info = spd(np.round(x * 300), 4096, 4096, "hann", fs, vpc=1 / 300, maxseg=31)
    chp = [float(v) for v in meas(P, info, "chp", 150e3, 120e3, lobe=3).split()]
    check(abs(db(chp[0] / 0.01)) < 0.3, "channel power of band noise (sigma 0.1 V): 0.01 V^2 (%.3f dB off)" % db(chp[0] / 0.01))
    check(abs(chp[1] - chp[0] / 120e3) < 1e-12, "channel power density = power / bandwidth")
    # band power against a NumPy sum with the same edge rule
    fa, fb = 101234.0, 187654.0
    got = float(meas(P, info, "band", fa, fb, lobe=3))
    ba, bb = fa / info["df"], fb / info["df"]
    ref = sum(P[k] * max(0, min(k + 0.5, bb) - max(k - 0.5, ba)) for k in range(int(ba) - 1, int(bb) + 2)) / info["enbw"]
    check(abs(got / ref - 1) < 1e-6, "band power with fractional edge bins = a NumPy sum")
    # occupied bandwidth
    o = [float(v) for v in meas(P, info, "obw", 0, 500e3, 99, lobe=3).split()]
    check(abs(o[2] - 99e3) < 3e3 and abs(o[3] - 150e3) < 2e3, "OBW 99 %% of 100..200 kHz band noise: %.1f kHz around %.1f kHz"
          % (o[2] / 1e3, o[3] / 1e3))
    # x dB bandwidth of a tone: the window's own (zero padded x8 to resolve the lobe)
    x, _ = fx.single_sine(8192, fs, 100e3 + 0.1 * fs / 8192, 1.0)
    for win, xdb, key in (("hann", 3, "bw3"), ("bh4", 6, "bw6")):
        P, info = spd(np.round(x * 500), 65536, 8192, win, fs, vpc=1 / 500)
        m = win_metrics(SCIPY_WIN[win](8192, 0))
        r = meas(P, info, "xdb", 100e3, xdb, lobe=40).split()
        bw = (float(r[1]) - float(r[0])) / (fs / 8192)
        check(abs(bw / m[key] - 1) < 0.02, "%d dB bandwidth of a tone with %s: %.3f bins of the capture (window: %.3f)"
              % (xdb, win, bw, m[key]))
    # peaks: threshold and excursion
    x, inf = fx.multi_sine(16384, fs)
    rng = np.random.default_rng(17)
    P, info = spd(np.round(x * 100 + rng.normal(0, 1, 16384)), 8192, 8192, "bh4", fs, vpc=0.01)
    pk = rows(meas(P, info, "peaks", 1e3, 499e3, 1e-6, 6, 10))
    want = sorted(inf["tones"], key=lambda t: -t[1])
    ok = len(pk) == 3 and all(abs(pk[i, 0] - want[i][0]) < info["df"] / 4 and abs(db(pk[i, 1] / (want[i][1] ** 2 / 2))) < 0.9
                              for i in range(3))
    check(ok, "peak search: 3 tones above -60 dBV, sorted, frequency within 1/4 bin, level within the scalloping")
    nx = rows(meas(P, info, "next", 50e3, 1, 1e-6, 6))
    check(abs(nx[0, 0] - 150e3) < info["df"], "next peak right of 50 kHz: 150 kHz (%.1f)" % nx[0, 0])
    nx = rows(meas(P, info, "next", 310e3, -1, 1e-6, 6))
    check(abs(nx[0, 0] - 150e3) < info["df"], "next peak left of 310 kHz: 150 kHz (%.1f)" % nx[0, 0])
    # ACPR: a centre channel and adjacent ones of known power
    f = np.fft.rfftfreq(65536, 1 / fs)
    X = np.fft.rfft(rng.normal(0, 1, 65536))
    shape = np.zeros_like(f)
    shape[(f > 190e3) & (f < 210e3)] = 1.0
    shape[(f > 165e3) & (f < 185e3)] = 0.1          # -20 dB lower adjacent
    shape[(f > 215e3) & (f < 235e3)] = 0.01         # -40 dB upper adjacent
    y = np.fft.irfft(X * shape, 65536)
    y *= 0.2 / np.std(y)
    P, info = spd(np.round(y * 400), 4096, 4096, "hann", fs, vpc=1 / 400, maxseg=31)
    a = [float(v) for v in meas(P, info, "acpr", 200e3, 20e3, 25e3, 20e3, lobe=3).split()]
    check(abs(db(a[1] / a[0]) + 20) < 0.5 and abs(db(a[2] / a[0]) + 40) < 1.0,
          "ACPR: lower adjacent %.2f dBc (-20), upper %.2f dBc (-40)" % (db(a[1] / a[0]), db(a[2] / a[0])))
    # harmonics of a square wave
    x, inf = fx.square(16384, fs, 10e3, 1.0)
    P, info = spd(np.round(x * 90), 16384, 16384, "bh4", fs, vpc=1 / 90)
    out = meas(P, info, "harm", 0, 20, fmax=120e3).splitlines()
    thd, thdn, nv = out[0].split()
    H = rows("\n".join(out[1:]))
    rel3 = db(H[2, 2] / H[0, 2])
    check(abs(rel3 - db(1 / 9)) < 0.1 and H[1, 2] < H[0, 2] * 1e-4, "harmonics of a square wave: H3 %.2f dBc (-9.54: amplitude "
          "1/3), H2 below -40 dBc" % rel3)
    ref_thd = sum((1 / k) ** 2 for k in range(3, 12, 2))
    check(abs(float(thd) / ref_thd - 1) < 0.03 and int(nv) == 10 and H[11, 3] == 0,
          "harmonics up to the valid range (120 kHz): THD %.4f (odd harmonics 3..11: %.4f), H12 and up not measured"
          % (float(thd), ref_thd))
    # noise: SNR, SINAD, ENOB, SFDR
    n = 65536
    a = 0.5
    sigma = 0.005
    x = a * np.cos(2 * np.pi * 101.3e3 * np.arange(n) / fs) + rng.normal(0, sigma, n)
    P, info = spd(np.round(x * 4000), 8192, 8192, "bh4", fs, vpc=1 / 4000, maxseg=15)
    r = [float(v) for v in meas(P, info, "noise", 0, avg=15).split()]
    snr_ref = db(a * a / 2 / sigma ** 2)
    check(abs(r[4] - snr_ref) < 0.4, "SNR of a sine in white noise: %.2f dB (%.2f)" % (r[4], snr_ref))
    check(abs(db(r[10] / (sigma ** 2 / (fs / 2)))) < 0.6, "noise floor density (median based): %.3g V^2/Hz (%.3g)"
          % (r[10], sigma ** 2 / (fs / 2)))
    full = 127.0
    x = full * np.cos(2 * np.pi * 101.3e3 * np.arange(n) / fs + 0.1)
    c = np.round(x + rng.uniform(-0.5, 0.5, n) * 0)
    P, info = spd(c, 8192, 8192, "bh4", fs, vpc=1, maxseg=15)
    r = [float(v) for v in meas(P, info, "noise", 0, avg=15).split()]
    check(7.6 < r[9] < 8.1, "ENOB of a full-scale sine rounded to 8 bits: %.2f bits (SINAD %.1f dB)" % (r[9], r[5]))
    # IMD
    y, inf = fx.imd(16384, fs)
    P, info = spd(np.round(y * 20000), 16384, 16384, "bh4", fs, vpc=1 / 20000)
    r = [float(v) for v in meas(P, info, "imd", 0, 0).split()]
    im3 = db(inf["im3"] ** 2 / inf["tone"] ** 2)
    im2 = db(inf["im2"] ** 2 / inf["tone"] ** 2)
    check(abs(r[0] - 100e3) < 5 and abs(r[4] - 90e3) < 5 and abs(r[10] - im3) < 0.2,
          "IMD3 of two tones through a cubic: %.2f dBc (%.2f) at 90 / 120 kHz" % (r[10], im3))
    check(abs(r[11] - im2) < 0.2, "IMD2: %.2f dBc (%.2f)" % (r[11], im2))
    oip3 = db(inf["tone"] ** 2 / 2) + (db(inf["tone"] ** 2 / 2) - db(inf["im3"] ** 2 / 2)) / 2
    check(abs(db(r[12]) - oip3) < 0.2, "OIP3 (output intercept from the tone and IM3): %.2f dBV (%.2f)" % (db(r[12]), oip3))
    # phase noise (additive white noise: L = density / carrier power)
    x, inf = fx.phase_noise_tone(65536, fs, 100e3, 1.0, 1e-9)
    P, info = spd(np.round(x * 20000), 8192, 8192, "bh4", fs, vpc=1 / 20000, maxseg=15)
    r = [float(v) for v in meas(P, info, "pn", 100e3, 1e3, 10e3, 100e3, 50, avg=15).split()]
    check(all(abs(v - inf["L"]) < 1.0 for v in r[:3]) and np.isnan(r[3]),
          "phase noise L(1k, 10k, 100k) %s dBc/Hz (%.1f); inside the carrier's lobe: none"
          % (", ".join("%.1f" % v for v in r[:3]), inf["L"]))


# ---------------------------------------------------------------- long records (ddc.h, pdeep.c)
def deep(codes, seg, n, fs, vpc, m, d2, step, dc=1, win="bh4"):
    px = put("x.u8", np.clip(np.round(codes), -128, 127) + 128, "u1")
    out = run("deep", seg, n, win, fs, vpc, dc, m, d2, step, px).splitlines()
    i = [float(v) for v in out[0].split()[1:]]
    return np.array([float(v) for v in out[1:]]), dict(df=i[3], f0=i[4], enbw=i[5], rbw=i[6], fs=i[7])


def test_deep():
    rng = np.random.default_rng(20)
    # level, frequency and noise for small and large factors, carrier anywhere
    for fs, m, d2, fc, off in ((1e6, 2, 1, 200e3, 777.0), (250e6, 8, 1, 10e6, -12.3e3), (250e6, 7, 9, 60.1e6, 3e3),
                               (125e6, 8, 32, 40e6, 1234.5)):
        D = m * d2
        n = (8192 + 3) * D + 8
        step = round(fc / fs * 4096)
        mid = step * fs / 4096
        f = mid + off
        t = np.arange(n) / fs
        x = 50 * np.cos(2 * np.pi * f * t + 1) + rng.normal(0, 1.0, n)
        P, i = deep(x, 8192, 16384, fs, 0.04, m, d2, step)
        k = int(np.argmax(P))
        want = (50 * 0.04) ** 2 / 2
        check(abs(i["f0"] + k * i["df"] - f) <= i["df"] and abs(db(P[k] / want)) < 0.25,
              "a long record / %d at %.4g MHz: a tone %.4g Hz off the middle at %.4g Hz, %.3f dB off"
              % (D, fc / 1e6, off, i["f0"] + k * i["df"] - mid, db(P[k] / want)))
        mask = np.zeros(len(P), bool)
        mask[int(0.45 * len(P)):int(0.55 * len(P))] = True        # (all that is ever shown)
        mask[max(0, k - 12):k + 13] = False
        psd = np.mean(P[mask]) / (i["enbw"] * i["df"])
        ref = (1 + 1 / 12) * 0.04 ** 2 / (fs / 2)
        check(abs(db(psd / ref)) < 0.6, "  the noise density is right: %.3g V^2/Hz (%.3g)" % (psd, ref))
    # the detail: two tones 400 Hz apart at 10 MHz, 4000 samples and a long record
    fs = 250e6
    D = 128
    n = (8192 + 3) * D + 8
    t = np.arange(n) / fs
    x = 40 * np.cos(2 * np.pi * 10e6 * t) + 40 * np.cos(2 * np.pi * 10.0012e6 * t) + rng.normal(0, 0.7, n)
    step = round(10e6 / fs * 4096)
    P, i = deep(x, 8192, 16384, fs, 1, 8, 16, step)
    fr = i["f0"] + np.arange(len(P)) * i["df"]
    v = [P[np.argmin(abs(fr - f))] for f in (10e6, 10.0006e6, 10.0012e6)]
    check(db(v[0] / v[1]) > 20 and db(v[2] / v[1]) > 20, "two tones 1.2 kHz apart at 10 MHz: %.0f dB between them (RBW %.0f Hz; "
          "4000 samples: %.0f kHz)" % (db(v[0] / v[1]), i["rbw"], 2.0 * fs / 4000 / 1e3))
    # what folds into the shown part (1 / 12 of the band) from everywhere else
    for m, d2 in ((8, 1), (8, 16), (5, 7)):
        D = m * d2
        n = (4096 + 3) * D + 8
        t = np.arange(n) / fs
        worst = -300.0
        for a in range(1, min(D, 6)):
            f = 20e6 + a * fs / D + fs / D / 30
            if f > fs / 2 - 1e5:
                continue
            st = round(20e6 / fs * 4096)
            P, i = deep(100 * np.cos(2 * np.pi * f * t) + rng.normal(0, 0.6, n), 4096, 4096, fs, 1, m, d2, st)
            c = len(P) // 2
            q = len(P) // 24
            worst = max(worst, db(np.max(P[c - q:c + q]) / 5000))
        check(worst < -70, "what folds into the shown part of a record / %d: %.0f dBc" % (D, worst))
    # an offset and a band that holds 0 Hz
    fs = 1e6
    n = (8192 + 3) * 64 + 8
    t = np.arange(n) / fs
    P, i = deep(30 + 20 * np.cos(2 * np.pi * 1000 * t) + rng.normal(0, 1, n), 8192, 16384, fs, 1, 8, 8, 2)
    fr = i["f0"] + np.arange(len(P)) * i["df"]
    dc, sig = P[np.argmin(abs(fr))], np.max(P[abs(fr - 1000) < 20])
    check(abs(db(sig / 200)) < 0.3 and db(dc / sig) < -40, "a band around 0 Hz: the offset is %.0f dB under the 1 kHz tone" % db(dc / sig))


def plan(flo, fhi, t, nch=1, nread=1, depth=4000000, tdiv=1e-3, fixed=0):
    o = run("plan", flo, fhi, t, nch, nread, depth, tdiv, fixed).split()
    if o[0] == "none":
        return None
    return dict(zip(("depth", "tdiv", "fs", "n", "m", "d2", "step", "seg", "t"), (float(v) for v in o)))


def test_plan():
    bad, seen = [], 0
    for nch in (1, 2):
        for fc in (2e3, 50e3, 1e6, 7.3e6, 10e6, 48e6, 100e6, 140e6):
            for span in (1e2, 1e3, 1e4, 1e5, 1e6, 1e7, 1e8):
                lo, hi = max(0, fc - span / 2), fc + span / 2
                t = min(600 / span, 0.8)
                for start in ((4000, 1e-6), (4000000, 1e-3), (40000, 5e-3)):
                    r = plan(lo, hi, t, nch, 1, *start)
                    seen += 1
                    if r is None:
                        if hi < 240e6 / nch:
                            bad.append((nch, fc, span, "none"))
                        continue
                    D = r["m"] * r["d2"]
                    if r["n"] > r["depth"] or r["fs"] < 2.05 * hi or r["n"] > 4e6 or D > 256:
                        bad.append((nch, fc, span, r))
                    if D > 1 and (hi - lo) * 12 > r["fs"] / D * 1.001:
                        bad.append((nch, fc, span, "band", r))
                    if D > 1 and (r["n"] - 8) / D < r["seg"] + 3:
                        bad.append((nch, fc, span, "pairs", r))
                    # the time asked for, or as much as any record of that rate holds
                    most = min(t, 4e6 / (250e6 / nch)) if 2.05 * hi <= 250e6 / nch else min(t, 40000 / (1e9 / nch))
                    if r["t"] < 0.5 * most and D < 256:
                        bad.append((nch, fc, span, "short", r, most))
                    # once there, it stays
                    r2 = plan(lo, hi, t, nch, 1, int(r["depth"]), r["tdiv"])
                    if (r2["depth"], r2["tdiv"]) != (r["depth"], r["tdiv"]):
                        bad.append((nch, fc, span, "moves", r, r2))
    for b in bad[:8]:
        print("    ", b)
    check(not bad, "the record for a range: %d cases hold the band, are long enough and stay put" % seen)
    a, b = plan(0, 125e6, 600 / 125e6), plan(9.99e6, 10.01e6, 600 / 20e3)
    check(a["m"] == 1 and b["t"] > 500 * a["t"], "a span of 125 MHz sees %.3g ms of the signal, one of 20 kHz %.3g ms (%d samples)"
          % (a["t"] * 1e3, b["t"] * 1e3, b["n"]))


# ---------------------------------------------------------------- the fundamental
def test_fundamental():
    rng = np.random.default_rng(21)
    fs, n = 250e6, 8192
    t = np.arange(n) / fs

    def wave(f, amps, noise=0.6, extra=()):
        x = rng.normal(0, noise, n)
        for h, a in enumerate(amps, 1):
            x += a * np.cos(2 * np.pi * f * h * t + rng.uniform(0, 6.28))
        for fe, a in extra:
            x += a * np.cos(2 * np.pi * fe * t + rng.uniform(0, 6.28))
        return np.clip(np.round(x), -128, 127)

    def fund(x, hint=0, lobe=9, pad=2):
        P, info = spd(x, n * pad, n, "bh4", fs)
        o = meas(P, info, "fund", hint, lobe=lobe, fmax=124e6).split()
        return (int(o[0]), float(o[1]) if int(o[0]) else 0.0)

    cases = {
        "a sine": [50],
        "the second harmonic 10 dB higher": [15, 48, 3],
        "the third the highest": [12, 5, 60, 4, 20],
        "a square wave": [60, 0, 20, 0, 12, 0, 8.6, 0, 6.7],
        "narrow pulses": [10, 10, 9.8, 9.5, 9, 8.5, 8, 7.4, 6.8, 6, 5.5, 5],
        "a triangle": [60, 0, 6.7, 0, 2.4],
        "a rectified sine": [30, 6, 2.6, 1.4, 0.9],
        "a weak fundamental (-20 dB)": [5, 50, 3.6, 10],
    }
    for name, amps in cases.items():
        worst, wrong = 0.0, 0
        for _ in range(24):
            f = rng.uniform(1.5e6, 11e6)
            k, got = fund(wave(f, amps))
            worst = max(worst, abs(got - f))
            wrong += abs(got - f) > 8e3
        check(not wrong, "the fundamental of %s: 24 frequencies, at most %.0f Hz off (a bin is %.1f kHz)" % (name, worst, fs / n / 1e3))
    # what leaks from inside a generator, at parts of its frequency, is not the signal (a
    # real one: 100 MHz with 25, 50 and 75 MHz 37 to 57 dB below it)
    for name, amps, k in (("a quarter of it, -36 dB", [0.8, 0.5, 0.1, 50], 4), ("a half of it, -30 dB", [1.6, 50, 0.8, 10], 2), ("a third, -28 dB", [2, 1.5, 50], 3)):
        wrong = []
        for cnt in (0, 1):
            for _ in range(12):
                f = rng.uniform(5e6, 25e6)
                P, info = spd(wave(f, amps), 2 * n, n, "bh4", fs)
                o = meas(P, info, "fund", 0, fs, 600e6, cnt * k * f, lobe=9, fmax=124e6).split()
                if not int(o[0]) or abs(float(o[1]) - k * f) > 8e3:
                    wrong.append("%.4g for %.4g" % (float(o[1]) / 1e6 if int(o[0]) else 0, k * f / 1e6))
        check(not wrong, "a generator that leaks %s: the signal, with the counter and without (%s)" % (name, ", ".join(wrong[:3]) or "24 of 24"))
    # square waves and pulses all the way up, close together: a harmonic every 10 to 60 bins
    wrong = []
    for duty in (0.5, 0.3, 0.1):
        for _ in range(24):
            f = rng.uniform(0.7e6, 4e6)
            x = np.where((f * t + rng.uniform()) % 1 < duty, 55.0, -55.0)[:4000] + rng.normal(0, 0.6, 4000)
            P, info = spd(np.clip(np.round(x), -128, 127), 4096, 4000, "bh4", fs)
            o = meas(P, info, "fund", 0, lobe=5, fmax=124e6).split()
            if not int(o[0]) or abs(float(o[1]) - f) > 25e3:
                wrong.append("%g: %.4g MHz for %.4g" % (duty, float(o[1]) / 1e6 if int(o[0]) else 0, f / 1e6))
    check(not wrong, "rectangles with every harmonic up to 125 MHz, 4000 samples: 72 of them (%s)" % (", ".join(wrong[:4]) or "all right"))
    ok = 0
    for _ in range(24):
        f = rng.uniform(3e6, 9e6)
        ok += abs(fund(wave(f, [50, 20, 10, 6], extra=((f / 2, 0.3),)))[1] - f) < 8e3
    check(ok == 24, "a spur at half the frequency does not take its place (%d of 24)" % ok)
    ok = 0
    for _ in range(24):
        f = rng.uniform(3e6, 9e6)
        ok += abs(fund(wave(f, [50, 20, 10], extra=((rng.uniform(20e6, 60e6), 3), (rng.uniform(60e6, 110e6), 2))))[1] - f) < 8e3
    check(ok == 24, "nor do two others somewhere (%d of 24)" % ok)
    # a generator's steps: 1 MHz out of 4.096 MHz samples, images at 4.096 k +- 1
    n2, fs2 = 16384, 500e6
    t2 = np.arange(n2) / fs2
    x = 50 * np.sin(2 * np.pi * 1e6 * np.floor(t2 * 4.096e6) / 4.096e6) + rng.normal(0, 0.6, n2)
    P, info = spd(np.clip(np.round(x), -128, 127), n2, n2, "bh4", fs2)
    o = meas(P, info, "fund", 0, lobe=5, fmax=150e6).split()
    check(int(o[0]) and abs(float(o[1]) - 1e6) < 5e3, "images close to its multiples do not move it: %.6g MHz of 1" % (float(o[1]) / 1e6))
    # 125 MSa/s of a 7.3 MHz square wave: its harmonics above 62.5 MHz folded down, each recognised
    fs3, n3, f = 125e6, 16384, 7.3e6
    t3 = np.arange(n3) / fs3
    x = sum(60 * 4 / np.pi / k * np.sin(2 * np.pi * k * f * t3 + 0.3 * k) / np.sqrt(1 + (k * f / 150e6) ** 4) for k in range(1, 40, 2))
    P, info = spd(np.clip(np.round(x + rng.normal(0, 0.6, n3)), -128, 127), n3, n3, "bh4", fs3)
    o = [l.split() for l in meas(P, info, "alias", f, 50, fs3, 300e6, 0, 62.5e6, lobe=5, fmax=62.5e6).splitlines()]
    got = {int(l[0]): float(l[1]) for l in o}
    want = {k: abs((k * f + fs3 / 2) % fs3 - fs3 / 2) for k in range(9, 42, 2)}
    check(len(got) >= 12 and all(k in want and abs(v - want[k]) < 4e3 for k, v in got.items()),
          "harmonics above half the rate found where they fold to: %s" % " ".join(map(str, got)))
    # the same for the search: folded harmonics lie on multiples of a part of f
    # where f and the rate have one (10 MHz at 125 MSa/s: every 5 MHz)
    n4, wrong, runs = 8192, [], {}
    shapes = {"square": lambda k: 1 / k if k % 2 else 0, "sawtooth": lambda k: 1 / k, "pulses": lambda k: np.sinc(0.12 * k)}
    cases4 = [(125e6, f) for f in (10e6, 20e6, 15e6, 5e6, 25e6, 30e6, 7.5e6, 12e6, 8.123e6, 21.7e6)] + [(250e6, f) for f in (20e6, 30e6, 50e6, 10e6, 37.1e6)] \
        + [(500e6, f) for f in (30e6, 70e6, 41.3e6, 8.75e6, 10e6, 3.3e6)] \
        + [(25e6, f) for f in (10e6, 7.5e6, 5e6, 8.75e6, 6.25e6, 11e6, 9.37e6)] + [(50e6, f) for f in (10e6, 15e6, 17.5e6, 20e6, 16.1e6)] \
        + [(5e6, f) for f in (2e6, 1e6, 1.5e6, 1.875e6)] + [(1.25e6, f) for f in (120e3, 33e3, 400e3)]
    for name, amp in shapes.items():
        for fs4, f in cases4:
            t4 = np.arange(n4) / fs4
            x = sum(60 * amp(k) * np.sin(2 * np.pi * k * f * t4 + 0.3 * k) / np.sqrt(1 + (k * f / 150e6) ** 4) for k in range(1, int(min(600e6 / f, 400)) + 1))
            x *= 110 / np.abs(x).max()                       # (cut off it would have harmonics without end)
            P, info = spd(np.round(x + rng.normal(0, 0.6, n4)), n4, n4, "bh4", fs4)
            other = abs((3 * f + fs4 / 2) % fs4 - fs4 / 2)        # where the third one folds to
            # (at low rates, and with pulses as strong as the first one, the same samples
            # can be another frequency's: only the counter tells)
            for said, last, cnt in (("counter", 0, f), ("wrong before", other if 3 * f > fs4 / 2 and other > fs4 / 50 else 0, f), ("", 0, 0)):
                if not cnt and (fs4 < 25e6 or (name == "pulses" and fs4 < 125e6)): continue
                runs[said] = runs.get(said, 0) + 1
                o = meas(P, info, "fund", last, fs4, 600e6, cnt, lobe=5, fmax=min(fs4 / 2, 150e6)).split()
                if not int(o[0]) or abs(float(o[1]) - f) > 2 * fs4 / n4:
                    wrong.append("%s %.4g at %.3g MSa/s (%s): %.4g" % (name, f / 1e6, fs4 / 1e6, said, float(o[1]) / 1e6 if int(o[0]) else 0))
    for l in wrong[:24]:
        print("    ", l)
    for said, text in (("counter", "harmonics folded onto parts of the frequency do not take its place, with the counter's help"),
                       ("wrong before", "also when the answer before was one of them"), ("", "nor without the counter")):
        bad = sum("(%s)" % said in l for l in wrong)
        check(not bad, "%s (%d of %d wrong)" % (text, bad, runs[said]))
    f = 30e6
    k, got = fund(wave(1e6, [], extra=((f, 60), (f - 1e6, 15), (f + 1e6, 15))))
    check(abs(got - f) < 8e3, "a carrier with two sidebands: the carrier (%.4g MHz)" % (got / 1e6))
    k, got = fund(np.clip(np.round(rng.normal(0, 8, n)), -128, 127))
    check(k == 0, "noise alone: none")
    # the harmonics, numbered and found or not
    f = 4.7e6
    P, info = spd(wave(f, [20, 50, 0, 12, 0, 0, 6, 0, 0, 3]), 2 * n, n, "bh4", fs)
    H = rows("\n".join(meas(P, info, "harm", 0, 20, lobe=9, fmax=124e6).splitlines()[1:]))
    got = [int(h[0]) for h in H if h[4]]
    check(got == [1, 2, 4, 7, 10] and abs(db(H[1, 2] / H[0, 2]) - db(6.25)) < 0.3,
          "its harmonics: %s (there are 1, 2, 4, 7, 10), H2 %+.1f dBc" % (got, db(H[1, 2] / H[0, 2])))


def test_peak_interpolation():
    """a tone anywhere between two bins: its frequency and its level, with
    each window's own correction of the parabola"""
    fs, seg = 1e6, 4096
    for win in ("rect", "hann", "hamming", "blackman", "bh4", "flattop", "kaiser", "gauss", "nuttall"):
        for pad in (1, 2, 4):
            worst = {True: (0, 0), False: (0, 0)}
            for d in (-0.45, -0.3, -0.1, 0.0, 0.2, 0.4, 0.49):
                f = (500 + d) * fs / seg
                x = np.round(8000 * np.cos(2 * np.pi * f * np.arange(seg) / fs + 0.7))
                P, info = spd(x, seg * pad, seg, win, fs, vpc=1 / 8000)
                for ip in (False, True):
                    os.environ.pop("SFFT_IP", None)
                    if ip:
                        os.environ["SFFT_IP"] = "%s %d 0 %d" % (win, seg, pad)
                    pk = [float(v) for v in meas(P, info, "max", f - 3 * fs / seg, f + 3 * fs / seg, 1).split()]
                    worst[ip] = (max(worst[ip][0], abs(pk[0] - f) * seg / fs), max(worst[ip][1], abs(db(pk[1] / 0.5))))
            os.environ.pop("SFFT_IP", None)
            check(worst[True][0] < 0.004 and worst[True][1] < 0.01, "peak between bins, %s x%d: off by %.4f bins, %.4f dB "
                  "(the parabola alone: %.4f bins, %.4f dB)" % (win, pad, *worst[True], *worst[False]))


def test_peak_short_record():
    """785 of 4096 points (100 ns/div): the flat top's ripple and 8 bits'
    noise must not move the peak"""
    fs, seg, n = 5e8, 785, 4096
    rng = np.random.default_rng(5)
    worst = [0, 0]
    for f in np.linspace(4e6, 9e6, 40):
        x = np.round(75 * np.cos(2 * np.pi * f * np.arange(seg) / fs + rng.uniform(0, 6.28)) + rng.normal(0, 0.3, seg))
        P, info = spd(x, n, seg, "flattop", fs, vpc=1 / 75)
        os.environ["SFFT_IP"] = "flattop %d 0 %.9g" % (seg, n / seg)
        pk = [float(v) for v in meas(P, info, "max", f - 3e6, f + 3e6, 1).split()]
        os.environ.pop("SFFT_IP", None)
        worst = [max(worst[0], abs(pk[0] - f) * seg / fs), max(worst[1], abs(db(pk[1] / 0.5)))]
    check(worst[0] < 0.02 and worst[1] < 0.05, "peak of a short 8-bit record, flat top x5.2: off by %.4f window bins, %.4f dB" % tuple(worst))


def test_alias():
    """a tone above Nyquist seen at two sample rates; the in-band signal,
    a harmonic and an interleaving image beside it"""
    fa = os.path.join(TMP, "a.txt")
    fb = os.path.join(TMP, "b.txt")
    fs_a, fs_b = 1e9, 0.8e9
    # at 1 GSa/s: 50 MHz signal, its 2nd harmonic, a 700 MHz input (shows at 300), the image at 450
    with open(fa, "w") as f:
        f.write("50e6 1e-2\n100e6 1e-4\n300e6 1e-3\n450e6 1e-6\n")
    # at 800 MSa/s: 50, 100, 700 -> 100?  fold(700, 800) = 100: collides with the harmonic; use levels
    with open(fb, "w") as f:
        f.write("50e6 1e-2\n100e6 1e-4\n100.0e6 1e-3\n350e6 1e-6\n")
    out = [ln.split() for ln in run("classify", fs_a, fs_b, 1e5, 1.5e9, 150e6, fa, fb).splitlines()]
    cls = {float(o[0]): o for o in out}
    check(cls[50e6][1] == "signal", "alias check: 50 MHz at both rates: signal")
    check(cls[100e6][1] == "harmonic" and cls[100e6][4] == "2", "alias check: 100 MHz = 2 x 50 MHz: harmonic")
    check(cls[300e6][1] == "alias" and abs(float(cls[300e6][3]) - 700e6) < 1e6,
          "alias check: 300 MHz at 1 GSa/s and 100 MHz at 800 MSa/s: an alias of 700 MHz")
    check(cls[450e6][1] == "interleave", "alias check: 450 MHz = fs/2 - 50 MHz, 40 dB down: interleaving image")
    check(int(cls[300e6][2]) & 4, "alias check: 300 MHz is above the nominal 150 MHz: flagged extended")
    # the fixtures: what the ADC model makes
    x, inf = fx.interleave_errors(8192, 1e9, 110e6, 0.5)
    c = fx.adc(x, 0.1, interleave=(inf["gain_err"], inf["offset_codes"]))
    P, info = spd(c, 8192, 8192, "bh4", 1e9, vpc=0.1 / 25)
    k = int(round(inf["image"] / info["df"]))
    check(db(P[k - 3:k + 4].max() / P.max()) > -60, "ADC model: a 2 %% interleaving gain error makes an image at fs/2 - f "
          "(%.1f dBc)" % db(P[k - 3:k + 4].max() / P.max()))
    x, inf = fx.clipped()
    c = fx.adc(x, inf["vdiv"])
    P, info = spd(c, 8192, 8192, "bh4", inf["fs"], vpc=inf["vdiv"] / 25)
    check(info["clipped"] > 1000, "ADC model: an overdriven sine is clipped (%d samples counted)" % info["clipped"])
    x, inf = fx.alias_tone(8192, 1e9, 700e6)
    P, info = spd(fx.adc(x * 0.3, 0.1), 8192, 8192, "bh4", 1e9, vpc=0.1 / 25)
    check(abs(np.argmax(P) * info["df"] - 300e6) < 2 * info["df"], "a 700 MHz tone sampled at 1 GSa/s shows at 300 MHz")


def test_fixtures():
    """every fixture through the engine: what each must show"""
    fs = 1e6
    x, inf = fx.close_tones(16384, fs, 200e3, 6.0, -40)
    x1, _ = fx.single_sine(16384, fs, 200e3, 1.0, 0.0)
    for win, seen in (("rect", False), ("bh4", True)):
        P, info = spd(np.round(x * 3000), 16384, 16384, win, fs, vpc=1 / 3000)
        P1, _ = spd(np.round(x1 * 3000), 16384, 16384, win, fs, vpc=1 / 3000)
        k2 = int(round(inf["tones"][1][0] / info["df"]))
        rise = db(P[k2 - 1:k2 + 2].max() / P1[k2 - 1:k2 + 2].max())
        check((rise > 3) == seen, "close tones 6 bins apart, -40 dB: %s %s the weak one (+%.1f dB where it is)"
              % (win, "shows" if seen else "hides", rise))
    x, inf = fx.chirp(16384, fs)
    P, info = spd(np.round(x * 1000), 4096, 4096, "hann", fs, vpc=1e-3, maxseg=7)
    o = [float(v) for v in meas(P, info, "obw", 0, 500e3, 99, lobe=3).split()]
    c = np.cumsum(P)
    lo = (np.searchsorted(c, c[-1] * 0.005) - 0.5) * info["df"]
    hi = (np.searchsorted(c, c[-1] * 0.995) - 0.5) * info["df"]
    check(abs(o[0] - lo) < info["df"] and abs(o[1] - hi) < info["df"] and abs(o[0] - 50e3) < 15e3 and abs(o[1] - 250e3) < 15e3,
          "chirp 50..250 kHz: the 99 %% band %.1f..%.1f kHz (NumPy %.1f..%.1f; Welch's windows weigh the sweep's ends less)"
          % (o[0] / 1e3, o[1] / 1e3, lo / 1e3, hi / 1e3))
    x, inf = fx.am(16384, fs)
    P, info = spd(np.round(x * 1000), 16384, 16384, "flattop", fs, vpc=1e-3)
    pk = rows(meas(P, info, "peaks", 1e3, 499e3, 1e-4, 6, 5, lobe=6))
    sb = db(pk[1, 1] / pk[0, 1])
    check(abs(sb - db((inf["m"] / 2) ** 2)) < 0.1, "AM m = 0.5: sidebands %.2f dBc (%.2f)" % (sb, db((inf["m"] / 2) ** 2)))
    x, inf = fx.fm(16384, fs)
    P, info = spd(np.round(x * 10000), 16384, 16384, "flattop", fs, vpc=1e-4)
    k = int(round(inf["fc"] / info["df"]))
    from scipy.special import jv
    c = db(P[k - 1:k + 2].max() / 0.5)
    s1 = db(P[int(round((inf["fc"] + inf["fm"]) / info["df"])) - 1:][:3].max() / 0.5)
    check(c < -40 and abs(s1 - db(jv(1, inf["beta"]) ** 2)) < 0.05, "FM at the first Bessel null: carrier %.1f dBc, first "
          "sideband %.2f dB (%.2f)" % (c, s1, db(jv(1, inf["beta"]) ** 2)))
    x, inf = fx.fsk(16384, fs)
    P, info = spd(np.round(x * 1000), 16384, 16384, "bh4", fs, vpc=1e-3)
    pk = rows(meas(P, info, "peaks", 1e3, 499e3, 1e-3, 10, 2))
    check(all(np.any(np.abs(pk[:, 0] - f) < 2e3) for f in (180e3, 220e3)), "FSK: two peaks at the mark and space "
          "frequencies (%.1f, %.1f kHz)" % tuple(sorted(pk[:, 0] / 1e3)))
    x, inf = fx.qpsk(65536, fs)
    P, info = spd(np.round(x * 1000), 4096, 4096, "hann", fs, vpc=1e-3, maxseg=31)
    k0 = int(round(inf["fc"] / info["df"]))
    kn = int(round((inf["fc"] + inf["baud"]) / info["df"]))
    check(db(P[kn - 1:kn + 2].min() / P[k0]) < -20, "QPSK (rectangular pulses): the first null at fc + baud (%.1f dB)"
          % db(P[kn - 1:kn + 2].min() / P[k0]))
    x, inf = fx.strong_weak(16384, fs)
    P, info = spd(fx.adc(x * 0.39, 0.4), 16384, 16384, "bh4", fs, vpc=0.4 / 25)
    k2 = int(round(inf["tones"][1][0] / info["df"]))
    check(db(P[k2 - 2:k2 + 3].max() / P.max()) < -60, "strong + weak (-70 dB) through 8 bits: the weak tone is below the "
          "quantization noise of one capture (%.1f dBc in its bin)" % db(P[k2 - 2:k2 + 3].max() / P.max()))
    x, inf = fx.tilt()
    P, info = spd(np.round(x * 1000), 16384, 16384, "flattop", fs, vpc=1e-3)
    lv = [db(P[int(round(f / info["df"])) - 2:int(round(f / info["df"])) + 3].max()) for f, _ in inf["tones"]]
    check(all(abs((lv[i + 1] - lv[i]) + 3.0) < 0.05 for i in range(3)), "frequency-dependent attenuation: -3 dB per octave "
          "seen (%s)" % ", ".join("%.2f" % (lv[i + 1] - lv[i]) for i in range(3)))
    f, h, inf = fx.filter_response(freqs=[80e3, 90e3, 100e3, 110e3, 120e3])
    lo, hi = fx.filter_response(freqs=[100e3 * (np.sqrt(1 + 1 / 100) - 0.1), 100e3 * (np.sqrt(1 + 1 / 100) + 0.1)])[1]
    check(np.argmax(h) == 2 and abs(h[2] - 1) < 1e-9 and abs(lo - 0.5 ** 0.5) < 1e-6 and abs(hi - 0.5 ** 0.5) < 1e-6,
          "filter response fixture: a band-pass with |H(f0)| = 1 and -3 dB points f0 / Q apart")


def test_quantile():
    bad = int(run("quantile"))
    check(bad == 0, "median and 10 %% point without sorting: the same as with sorting, 3000 lists (%d differ)" % bad)
    worst = float(run("droop"))
    check(worst < 0.002, "what the decimator takes from a band's edges is given back within 0.002 dB (%.5f dB)" % worst)


def main():
    build()
    for t in (test_rfft, test_cfft, test_windows, test_levels, test_detectors, test_curve, test_single_bins, test_ddc, test_welch,
              test_amplitude, test_zero_padding, test_zoom, test_stft, test_zerospan, test_counter, test_measurements,
              test_deep, test_plan, test_fundamental, test_quantile,
              test_peak_interpolation, test_peak_short_record, test_alias, test_fixtures):
        try:
            t()
        except Exception as e:  # a crash is a failure, the rest still runs
            check(False, "%s raised %r" % (t.__name__, e))
    print("%d failed" % len(FAILS) if FAILS else "all passed")
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
