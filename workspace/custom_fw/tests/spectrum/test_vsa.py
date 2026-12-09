#!/usr/bin/env python3
"""dsomod's vector signal analysis (src/dsomod/spec_vsa.c) built with the
host's gcc and checked against digitally modulated signals made here with
NumPy: random symbols, RRC pulses, up-converted to a real carrier, known
impairments, then the scope's 8-bit quantizer (fixtures.adc).

    python3 -I tests/spectrum/test_vsa.py            (from workspace/custom_fw)
    python3 -I tests/spectrum/test_vsa.py bench      (adds the host bench)

Needs gcc and NumPy. Exit status 1 if anything fails.

Signal model (what the engine must recover):
    d_k   ideal points (rms 1, Gray indices as in spec_vsa.h), random
    d'_k  = g_I Re(d) e^(-j q/2) + j g_Q Im(d) e^(+j q/2)    I/Q imbalance
    e(t)  = a sum_k d'_k h((t - t_k) / T) + c                RRC h, origin offset c
    x(t)  = Re{e(t) e^(j (2 pi (fc + df) t + phi))} + noise
    t_k   = (k - SPAN + tau) T, T = 1 / (rsym (1 + ppm 1e-6))
h is the textbook RRC (its raised cosine peaks at 1), so the matched filter
returns a d'_k + c at the symbol instants and amp_v = a rms(d') vpc.

Noise: real white Gaussian of sigma codes per sample. After the DDC (unit
gain, e / 2) and the matched filter (noise bandwidth rsym) the symbol SNR
is a^2 fs / (4 sigma^2 rsym); the 8-bit rounding is the same with sigma^2 =
1/12, which gives the quantization bound used for the clean signals:
    EVM_q = 1 / sqrt(3 a^2 fs / rsym)
"""
import os
import subprocess
import sys
import tempfile

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import fixtures as fx  # noqa: E402

SRC = os.path.normpath(os.path.join(HERE, "..", "..", "src", "dsomod"))
FAILS = []
TMP = tempfile.mkdtemp(prefix="vsatest")
BIN = os.path.join(TMP, "vsa_host")
BIN_UB = os.path.join(TMP, "vsa_host_ub")
SPAN = 32                                      # RRC span of the generator, symbols each side
FMTS = ("BPSK", "QPSK", "8PSK", "16QAM")
ROT = {"BPSK": 2, "QPSK": 4, "8PSK": 8, "16QAM": 4}   # rotation symmetry


def check(ok, what):
    print(("ok   " if ok else "FAIL ") + what)
    if not ok:
        FAILS.append(what)


def build():
    srcs = [os.path.join(HERE, "vsa_host.c")] + [os.path.join(SRC, f) for f in ("spec_vsa.c", "sfft.c")]
    flags = ["gcc", "-O2", "-Wall", "-Wextra", "-Werror", "-I" + SRC]
    subprocess.run(flags + ["-o", BIN] + srcs + ["-lm"], check=True)
    # undefined behaviour (overflow, shifts, fixed-size array bounds) traps
    subprocess.run(flags + ["-fsanitize=undefined", "-fsanitize=bounds-strict", "-fsanitize-undefined-trap-on-error",
                            "-o", BIN_UB] + srcs + ["-lm"], check=True)


# ---------------------------------------------------------------- signals
def constellation(fmt):
    """the ideal points by Gray index, as spec_vsa.h lists them"""
    if fmt == "BPSK":
        return np.array([1, -1], complex)
    if fmt == "QPSK":
        k = np.arange(4)
        return (np.where(k & 1, -1, 1) + 1j * np.where(k & 2, -1, 1)) / np.sqrt(2)
    if fmt == "8PSK":
        c = np.zeros(8, complex)
        for k in range(8):
            c[k ^ (k >> 1)] = np.exp(1j * np.pi * k / 4)
        return c
    c = np.zeros(16, complex)
    for i in range(4):
        for q in range(4):
            c[((i ^ (i >> 1)) << 2) | (q ^ (q >> 1))] = ((2 * i - 3) + 1j * (2 * q - 3)) / np.sqrt(10)
    return c


def rrc(t, a):
    """root raised cosine, t in symbols (its raised cosine peaks at 1)"""
    t = np.asarray(t, float)
    h = np.empty_like(t)
    z = np.abs(t) < 1e-9
    s = np.abs(np.abs(4 * a * t) - 1) < 1e-9
    o = ~(z | s)
    h[z] = 1 - a + 4 * a / np.pi
    h[s] = a / np.sqrt(2) * ((1 + 2 / np.pi) * np.sin(np.pi / (4 * a)) + (1 - 2 / np.pi) * np.cos(np.pi / (4 * a)))
    to = t[o]
    h[o] = (np.sin(np.pi * to * (1 - a)) + 4 * a * to * np.cos(np.pi * to * (1 + a))) / (np.pi * to * (1 - (4 * a * to) ** 2))
    return h


def make(fmt, n=40000, fs=25e6, fc=2e6, rsym=250e3, alpha=0.35, peak=100.0, seed=1, ppm=0.0, df=0.0, iq_db=None,
         gimb_db=0.0, quad_deg=0.0, snr_db=None, phi=0.7, tau=0.3, bits=8, a=None):
    """codes (int16) and the truth; peak: the largest |e(t)| in codes
    (the 8-bit range is -128 .. 127)"""
    rng = np.random.default_rng(seed)
    con = constellation(fmt)
    T = 1 / (rsym * (1 + ppm * 1e-6))
    ns = int(np.ceil(n / fs / T)) + 2 * SPAN + 2
    idx = rng.integers(0, len(con), ns)
    d = con[idx]
    gi, gq = 10 ** (gimb_db / 40), 10 ** (-gimb_db / 40)
    q = np.radians(quad_deg)
    dp = gi * d.real * np.exp(-0.5j * q) + 1j * gq * d.imag * np.exp(0.5j * q)
    rms_dp = np.sqrt(np.mean(np.abs(dp) ** 2))
    c = 0 if iq_db is None else 10 ** (iq_db / 20) * np.sqrt((gi * gi + gq * gq) / 2) * np.exp(0.4j)
    t = np.arange(n) / fs
    # symbol k at (k - SPAN + tau) T; the sum over the symbols within SPAN
    kn = np.floor(t / T + SPAN - tau).astype(int)
    off = np.arange(-SPAN, SPAN + 1)
    e = np.zeros(n, complex)
    for lo in range(0, n, 8192):
        K = kn[lo:lo + 8192, None] + off[None, :]
        K = np.clip(K, 0, ns - 1)
        tt = t[lo:lo + 8192, None] / T - (K - SPAN + tau)
        e[lo:lo + 8192] = np.sum(rrc(tt, alpha) * dp[K], axis=1)
    e += c
    if a is None:
        a = peak / np.max(np.abs(e))
    x = np.real(a * e * np.exp(1j * (2 * np.pi * (fc + df) * t + phi)))
    sigma = 0.0
    if snr_db is not None:
        sigma = a * np.sqrt(fs / (4 * rsym * 10 ** (snr_db / 10)))
        x = x + rng.normal(0, sigma, n)
    if bits == 8:
        codes = fx.adc(x, fx.CODES_PER_DIV)                        # 1 V/div -> 1 code = 1/25 V... any vdiv: scale 1
    else:
        codes = np.clip(np.round(x), -32768, 32767).astype(np.int16)
    evm_q = 1 / np.sqrt(3 * a * a * fs / rsym)
    # amp_v: the gain of the ideal constellation (rms 1), with the imbalance sqrt((gI^2 + gQ^2) / 2)
    return codes, dict(fmt=fmt, idx=idx, d=d, T=T, tau=tau, a=a, amp=a * np.sqrt((gi * gi + gq * gq) / 2), fc=fc + df,
                       rsym=1 / T, sigma=sigma, evm_q=evm_q, n=n, fs=fs, gimb_db=gimb_db, quad_deg=quad_deg,
                       clip=int(np.sum((codes == 127) | (codes == -128))))


# ---------------------------------------------------------------- running
def run(fmt, codes, fs, fc, rsym, alpha, max_sym=0, vpc=1.0, out=None, extra=(), binary=None, env=None):
    p = os.path.join(TMP, "x.i16")
    np.asarray(codes, "<i2").tofile(p)
    args = [binary or BIN, "run", fmt, repr(fs), repr(fc), repr(rsym), repr(alpha), str(max_sym), repr(vpc), p]
    if out:
        args.append(os.path.join(TMP, out))
        args += [str(v) for v in extra]
    r = subprocess.run(args, capture_output=True, text=True, env=env)
    if r.returncode:
        raise RuntimeError("vsa_host crashed (%d): %s" % (r.returncode, r.stderr.strip()))
    res = {"con": []}
    for ln in r.stdout.splitlines():
        k, _, v = ln.partition(" ")
        if k == "con":
            res["con"].append([float(u) for u in v.split()[1:]])
        elif k == "err":
            res[k] = v
        else:
            res[k] = float(v)
    if out and res["ret"] == 0:
        b = os.path.join(TMP, out)
        f = np.fromfile(b + ".sym", "<f4")
        res["sym"] = f[0::2] + 1j * f[1::2]
        res["dec"] = np.fromfile(b + ".dec", np.uint8)
        f = np.fromfile(b + ".eye", "<f4")
        res["eye"] = f[0::2] + 1j * f[1::2]
        f = np.fromfile(b + ".vec", "<f4")
        res["vec"] = f[0::2] + 1j * f[1::2]
    return res


def decisions_ok(res, truth):
    """the decided points against the transmitted ones: symbol 0 is the
    transmitted symbol nearest t_first; the constellation's rotation is
    ambiguous (no sync word), so the best of its symmetric rotations.
    Returns (wrong, total, timing error of t_first in symbols, rotation:
    transmitted = decided e^(j rot))"""
    fmt = truth["fmt"]
    con = constellation(fmt)
    T, tau = truth["T"], truth["tau"]
    k0f = res["t_first"] / T + SPAN - tau
    k0 = int(round(k0f))
    got = con[res["dec"]]
    tx = truth["d"][k0:k0 + len(got)]
    best, theta = len(got) + 1, 0.0
    for r in range(ROT[fmt]):
        th = 2 * np.pi * r / ROT[fmt]
        wrong = int(np.sum(np.abs(got * np.exp(1j * th) - tx) > 1e-3))
        if wrong < best:
            best, theta = wrong, th
    return best, len(got), k0f - k0, theta


def imbalance(truth, theta):
    """gain imbalance (dB) and quadrature error (deg) as the engine must
    report them: in the frame of the constellation as it was decided.
    Transmitted d' = A d + B conj(d) with A + B = gI e^(-jq/2), A - B =
    gQ e^(jq/2); decided = transmitted e^(-j theta), so the fit finds
    A e^(j theta) and B e^(-j theta): a 90 degree ambiguity swaps I and Q
    (both signs flip), a 45 degree one (8PSK) mixes the two"""
    gi, gq = 10 ** (truth["gimb_db"] / 40), 10 ** (-truth["gimb_db"] / 40)
    q = np.radians(truth["quad_deg"])
    A = (gi * np.exp(-0.5j * q) + gq * np.exp(0.5j * q)) / 2
    B = (gi * np.exp(-0.5j * q) - gq * np.exp(0.5j * q)) / 2
    A, B = A * np.exp(1j * theta), B * np.exp(-1j * theta)
    g = 20 * np.log10(abs(A + B) / abs(A - B))
    qd = np.degrees(np.angle((A - B) / (A + B)))
    return g, qd


def lbl(truth, **kw):
    s = "%s fs %.4g fc %.4g rsym %.4g" % (truth["fmt"], truth["fs"], truth["fc"], truth["rsym"])
    for k, v in kw.items():
        s += " %s %s" % (k, v)
    return s


# ---------------------------------------------------------------- tests
def evm_bound(truth, floor=0.03):
    """the clean-signal EVM bound, %: 8-bit quantization (EVM_q) plus the
    engine's own floor (measured on 16-bit input below: < 0.03 %), with 30 %
    margin for the quantization noise not being exactly white"""
    return 1.3 * np.hypot(100 * truth["evm_q"], floor)


def test_clean():
    for fmt in FMTS:
        codes, tr = make(fmt, seed=11)
        res = run(fmt, codes, 25e6, 2e6, 250e3, 0.35, out="clean")
        if res["ret"]:
            check(False, "clean %s: %s" % (fmt, res["err"]))
            continue
        wrong, tot, dt, _ = decisions_ok(res, tr)
        bound = evm_bound(tr)
        check(res["evm_rms"] < bound and wrong == 0,
              "clean %s (8 bit, peak 100 codes, 100 Sa/sym): EVM %.3f %% < %.3f %% (EVM_q %.3f %%), MER %.1f dB, "
              "decisions %d/%d right" % (fmt, res["evm_rms"], bound, 100 * tr["evm_q"], res["mer"], tot - wrong, tot))
        ok = (abs(res["freq_err"]) < 1 and abs(res["clock_ppm"]) < 5 and res["iq_offset"] < -45 and res["rho"] > 0.9999
              and abs(dt) < 0.02 and abs(res["amp_v"] / tr["amp"] - 1) < 0.003)
        if fmt != "BPSK":
            ok = ok and abs(res["gain_imb"]) < 0.02 and abs(res["quad_err"]) < 0.1
        else:
            ok = ok and np.isnan(res["gain_imb"]) and np.isnan(res["quad_err"])
        check(ok, "clean %s: freq err %+.2f Hz, clock %+.2f ppm, I/Q offset %.1f dB, gain imb %s dB, quad %s deg, "
                  "rho %.6f, t_first %+.4f sym, amp %.3f (%.3f)"
              % (fmt, res["freq_err"], res["clock_ppm"], res["iq_offset"], "%.3f" % res["gain_imb"],
                 "%.3f" % res["quad_err"], res["rho"], dt, res["amp_v"], tr["amp"]))
        # the definitions, recomputed from the symbols and decisions
        m, r = res["sym"], constellation(fmt)[res["dec"]]
        e = m - r
        evm = 100 * np.sqrt(np.mean(np.abs(e) ** 2))
        mer = 10 * np.log10(np.sum(np.abs(r) ** 2) / np.sum(np.abs(e) ** 2))
        rho = np.abs(np.sum(m * np.conj(r))) ** 2 / (np.sum(np.abs(m) ** 2) * np.sum(np.abs(r) ** 2))
        mag = 100 * np.sqrt(np.mean((np.abs(m) - np.abs(r)) ** 2))
        ph = np.degrees(np.sqrt(np.mean(np.angle(m * np.conj(r)) ** 2)))
        pk = np.argmax(np.abs(e))
        check(abs(evm - res["evm_rms"]) < 1e-3 * evm + 1e-5 and abs(mer - res["mer"]) < 0.01
              and abs(rho - res["rho"]) < 1e-6 and abs(mag - res["mag_err"]) < 1e-3 * mag + 1e-5
              and abs(ph - res["phase_err"]) < 1e-3 * ph + 1e-5 and pk == res["evm_pk_sym"]
              and abs(100 * np.abs(e[pk]) - res["evm_pk"]) < 1e-3 * res["evm_pk"],
              "clean %s: EVM / MER / rho / mag / phase / peak match their definitions on the returned symbols" % fmt)


def test_floor():
    """16-bit input (quantization negligible): what the engine itself adds"""
    worst = 0
    for fmt in FMTS:
        codes, tr = make(fmt, seed=12, peak=20000, bits=16)
        res = run(fmt, codes, 25e6, 2e6, 250e3, 0.35)
        worst = max(worst, res.get("evm_rms", 99))
    check(worst < 0.03, "engine floor (16-bit input, all formats): EVM %.4f %% < 0.03 %%" % worst)


def test_impairments():
    base = dict(fmt="QPSK", seed=21)
    cases = [
        ("carrier +2 kHz", dict(df=2e3), {"freq_err": (2e3, 1.0)}),
        ("carrier -2 kHz", dict(df=-2e3), {"freq_err": (-2e3, 1.0)}),
        ("clock +100 ppm", dict(ppm=100), {"clock_ppm": (100, 5)}),
        ("clock -100 ppm", dict(ppm=-100), {"clock_ppm": (-100, 5)}),
        ("clock +1000 ppm", dict(ppm=1000), {"clock_ppm": (1000, 5)}),
        ("clock -1000 ppm", dict(ppm=-1000), {"clock_ppm": (-1000, 5)}),
        ("I/Q offset -30 dB", dict(iq_db=-30), {"iq_offset": (-30, 0.2)}),
        ("gain imbalance 0.5 dB", dict(gimb_db=0.5), {"gain_imb": (0.5, 0.02)}),
        ("quadrature error 2 deg", dict(quad_deg=2), {"quad_err": (2, 0.1)}),
    ]
    for name, kw, want in cases:
        k = dict(base)
        k.update(kw)
        codes, tr = make(**k)
        res = run("QPSK", codes, 25e6, 2e6, 250e3, 0.35, out="imp")
        if res["ret"]:
            check(False, "QPSK %s: %s" % (name, res["err"]))
            continue
        wrong, tot, _, th = decisions_ok(res, tr)
        ok = wrong == 0 and res["evm_rms"] < evm_bound(tr)
        g, qd = imbalance(tr, th)
        if "gain_imb" in want:
            want["gain_imb"] = (g, want["gain_imb"][1])
        if "quad_err" in want:
            want["quad_err"] = (qd, want["quad_err"][1])
        msg = []
        for key, (val, tol) in want.items():
            ok = ok and abs(res[key] - val) < tol
            msg.append("%s %.3f (%.3f +- %g)" % (key, res[key], val, tol))
        check(ok, "QPSK %s: %s, EVM %.3f %%, decisions %d/%d" % (name, ", ".join(msg), res["evm_rms"], tot - wrong, tot))


def test_combined():
    for fmt in ("QPSK", "16QAM", "8PSK"):
        codes, tr = make(fmt, seed=31, df=2e3, ppm=1000, iq_db=-30, gimb_db=0.5, quad_deg=2)
        res = run(fmt, codes, 25e6, 2e6, 250e3, 0.35, out="comb")
        if res["ret"]:
            check(False, "%s all impairments: %s" % (fmt, res["err"]))
            continue
        wrong, tot, dt, th = decisions_ok(res, tr)
        g, qd = imbalance(tr, th)
        ok = (wrong == 0 and abs(res["freq_err"] - 2e3) < 1 and abs(res["clock_ppm"] - 1000) < 5
              and abs(res["iq_offset"] + 30) < 0.2 and abs(res["gain_imb"] - g) < 0.02
              and abs(res["quad_err"] - qd) < 0.1 and res["evm_rms"] < evm_bound(tr) and abs(dt) < 0.02
              and abs(res["amp_v"] / tr["amp"] - 1) < 0.003)
        check(ok, "%s +2 kHz, +1000 ppm, -30 dB offset, 0.5 dB, 2 deg together: %+.2f Hz %+.1f ppm %.2f dB, "
                  "gain imb %.3f (%.3f) dB, quad %.3f (%.3f) deg, EVM %.3f %%, decisions %d/%d (rotation %d deg)"
              % (fmt, res["freq_err"], res["clock_ppm"], res["iq_offset"], res["gain_imb"], g, res["quad_err"], qd,
                 res["evm_rms"], tot - wrong, tot, round(np.degrees(th))))


def test_noise():
    """AWGN at a known symbol SNR: EVM ~ 1 / sqrt(SNR) and MER ~ SNR (the
    quantization adds 1 / SNR_q). Statistical spread with ~1970 symbols:
    the mean of |e|^2 has a relative std 1 / sqrt(N) = 2.3 % (EVM 1.1 %;
    over seeds we saw up to 2 %), so EVM to within 6 % and MER to within
    0.5 dB"""
    for fmt, snr in (("QPSK", 20), ("QPSK", 30), ("16QAM", 25), ("8PSK", 25), ("BPSK", 15)):
        fs, rsym = 10e6, 500e3
        codes, tr = make(fmt, fs=fs, rsym=rsym, fc=2e6, seed=41 + snr, snr_db=snr, peak=70)
        res = run(fmt, codes, fs, 2e6, rsym, 0.35, out="awgn")
        if res["ret"]:
            check(False, "%s SNR %d dB: %s" % (fmt, snr, res["err"]))
            continue
        inv = 10 ** (-snr / 10) + tr["evm_q"] ** 2
        evm_x = 100 * np.sqrt(inv)
        mer_x = -10 * np.log10(inv)
        if fmt == "16QAM":                     # MER uses sum |r|^2 of the symbols sent (mean ~1, not exactly)
            r = constellation(fmt)[res["dec"]]
            mer_x += 10 * np.log10(np.mean(np.abs(r) ** 2))
        wrong, tot, _, _ = decisions_ok(res, tr)
        check(abs(res["evm_rms"] / evm_x - 1) < 0.06 and abs(res["mer"] - mer_x) < 0.5 and wrong == 0
              and tr["clip"] == 0,
              "%s AWGN SNR %d dB: EVM %.3f %% (%.3f), MER %.2f dB (%.2f), %d symbols, decisions %d/%d"
              % (fmt, snr, res["evm_rms"], evm_x, res["mer"], mer_x, tot, tot - wrong, tot))


def test_low_snr():
    """the acquisition at low SNR: locks, and the decision errors are what
    the symbol error rate allows (QPSK 10 dB ~ 0.16 %, 8PSK 15 dB ~ 0.2 %,
    16QAM 17 dB ~ 0.2 %: at most 1 % here)"""
    for fmt, snr in (("QPSK", 10), ("BPSK", 8), ("8PSK", 15), ("16QAM", 17)):
        fs, rsym = 10e6, 500e3
        codes, tr = make(fmt, fs=fs, rsym=rsym, fc=2e6, seed=101, snr_db=snr, peak=45, df=700, ppm=-80)
        res = run(fmt, codes, fs, 2e6, rsym, 0.35, out="lsnr")
        if res["ret"]:
            check(False, "%s SNR %d dB: %s" % (fmt, snr, res["err"]))
            continue
        evm_x = 100 * np.sqrt(10 ** (-snr / 10) + tr["evm_q"] ** 2)
        wrong, tot, _, _ = decisions_ok(res, tr)
        check(wrong <= 0.01 * tot and abs(res["evm_rms"] / evm_x - 1) < 0.1 and abs(res["freq_err"] - 700) < 10
              and abs(res["clock_ppm"] + 80) < 20,
              "%s at SNR %d dB, +700 Hz, -80 ppm: EVM %.2f %% (%.2f), %+.1f Hz, %+.1f ppm, %d of %d decisions wrong"
              % (fmt, snr, res["evm_rms"], evm_x, res["freq_err"], res["clock_ppm"], wrong, tot))


def test_auto_fc():
    for fmt, df in (("QPSK", 2e3), ("16QAM", -3e3), ("8PSK", 0), ("BPSK", 1e3)):
        codes, tr = make(fmt, seed=51, df=df)
        res = run(fmt, codes, 25e6, 0, 250e3, 0.35, out="auto")
        if res["ret"]:
            check(False, "auto carrier %s: %s" % (fmt, res["err"]))
            continue
        wrong, tot, _, _ = decisions_ok(res, tr)
        check(abs(res["fc_found"] - tr["fc"]) < 1 and res["freq_err"] == 0 and wrong == 0
              and res["evm_rms"] < evm_bound(tr),
              "auto carrier (fc = 0) %s at %.0f Hz: found %.2f Hz, EVM %.3f %%, decisions %d/%d"
              % (fmt, tr["fc"], res["fc_found"], res["evm_rms"], tot - wrong, tot))


def test_rates():
    """sample rates against symbol rates: the DDC's decimation from 1 (and
    the 2x upsampled matched filter below 8 Sa/sym) to 62; roll-offs"""
    cases = [
        # fmt, n, fs, fc, rsym, alpha
        ("QPSK", 40000, 25e6, 6e6, 5e6, 0.35),          # 5 Sa/sym: D 1, y at 2x
        ("16QAM", 40000, 25e6, 5e6, 2e6, 0.35),         # 12.5 Sa/sym: D 1
        ("QPSK", 40000, 125e6, 2e6, 250e3, 0.35),       # 500 Sa/sym: D 62, ~80 symbols
        ("8PSK", 40000, 12.5e6, 1e6, 100e3, 0.2),
        ("QPSK", 40000, 25e6, 3e6, 1e6, 0.1),
        ("QPSK", 40000, 25e6, 3e6, 1e6, 1.0),
        ("16QAM", 16384, 25e6, 2e6, 250e3, 0.5),        # a live-screen record
        ("BPSK", 40000, 1e6, 100e3, 10e3, 0.35),        # 10 kBd
        ("QPSK", 40000, 1e9, 10e6, 2e6, 0.35),          # 1 GSa/s
    ]
    for fmt, n, fs, fc, rsym, al in cases:
        codes, tr = make(fmt, n=n, fs=fs, fc=fc, rsym=rsym, alpha=al, seed=61, df=fc * 1e-3 / 2, ppm=50)
        res = run(fmt, codes, fs, fc, rsym, al, out="rate")
        if res["ret"]:
            check(False, "%s: %s" % (lbl(tr, alpha=al, n=n), res["err"]))
            continue
        wrong, tot, dt, _ = decisions_ok(res, tr)
        bound = evm_bound(tr, floor=0.05 if al < 0.2 else 0.03)
        check(wrong == 0 and res["evm_rms"] < bound and abs(res["freq_err"] - fc * 1e-3 / 2) < max(1, 1e-6 * rsym)
              and abs(res["clock_ppm"] - 50) < max(5, 2e5 / tot ** 1.5) and abs(dt) < 0.03,
              "%s alpha %.2f n %d (%.1f Sa/sym, D %d, %d symbols): EVM %.3f %% < %.3f, freq err %+.1f Hz, clock %+.1f ppm "
              "(+50), decisions %d/%d" % (tr["fmt"], al, n, fs / rsym, res["decim"], tot, res["evm_rms"], bound,
                                         res["freq_err"], res["clock_ppm"], tot - wrong, tot))


def test_carrier_hard():
    """offsets that are large against the symbol rate, short 8PSK records
    (the M-th power line of the symbols repeats every rsym / 8: the band's
    centre and the oversampled line pick the alias), short 16QAM records
    (the symbol phase from the moduli) and small roll-offs (a weak clock
    line)"""
    cases = [
        ("8PSK", 40000, 1e6, 100e3, 10e3, 0.35, 2e3, 0),      # +2 kHz on 10 kBd: 20 % of the symbol rate
        ("QPSK", 40000, 1e6, 100e3, 10e3, 0.35, -2.5e3, 0),
        ("16QAM", 40000, 1e6, 100e3, 10e3, 0.35, 1.5e3, 0),
    ] + [("8PSK", 40000, 125e6, 2e6, 250e3, a, 2e3, s) for a in (0.2, 0.35) for s in range(4)] + [
        ("16QAM", 40000, 125e6, 2e6, 250e3, 0.2, -1e3, s) for s in range(4)] + [     # 37 symbols
        ("QPSK", 40000, 25e6, 2e6, 250e3, 0.05, 500, 0),                            # smallest roll-off
        ("16QAM", 40000, 25e6, 2e6, 250e3, 0.1, 500, 0)] + [
        # D 1, 65536-point record FFT: the oversampled line from a part of the record
        ("8PSK", 40000, 25e6, 6e6, 3.125e6, 0.2, 4.7e5, s) for s in range(2)] + [
        ("QPSK", 40000, 25e6, 6e6, 3.125e6, 0.35, -6e5, 0)]
    for fmt, n, fs, fc, rsym, al, df, seed in cases:
        codes, tr = make(fmt, n=n, fs=fs, fc=fc, rsym=rsym, alpha=al, seed=90 + seed, df=df)
        res = run(fmt, codes, fs, fc, rsym, al, out="hard")
        if res["ret"]:
            check(False, "%s: %s" % (lbl(tr, alpha=al), res["err"]))
            continue
        wrong, tot, _, _ = decisions_ok(res, tr)
        # alpha 0.05: the generator's pulse (+-32 symbols) and the engine's edge skip (<= 40 symbols) cut its long tails
        floor = 0.3 if al < 0.1 else 0.05 if al < 0.2 else 0.03
        check(wrong == 0 and abs(res["freq_err"] - df) < 1 and res["evm_rms"] < evm_bound(tr, floor),
              "%s %.0f Bd, carrier %+.0f Hz (%.0f %% of the symbol rate), alpha %.2f, %d symbols: found %+.2f Hz, "
              "EVM %.3f %%, decisions %d/%d" % (fmt, rsym, df, 100 * df / rsym, al, tot, res["freq_err"],
                                                res["evm_rms"], tot - wrong, tot))


def test_traces():
    codes, tr = make("16QAM", seed=71)
    res = run("16QAM", codes, 25e6, 2e6, 250e3, 0.35, out="tr")
    S = int(res["sps_eye"])
    ok = (S == 8 and res["eye_n"] == min(256, res["nsym"]) and len(res["eye"]) == res["eye_n"] * (2 * S + 1)
          and res["vec_n"] == min(512, res["nsym"]) * S and len(res["vec"]) == res["vec_n"]
          and len(res["sym"]) == res["nsym"] and len(res["dec"]) == res["nsym"] and res["ncon"] == 16)
    eye = res["eye"].reshape(-1, 2 * S + 1)
    ne, nv = int(res["eye_n"]), int(res["vec_n"]) // S
    mid = np.max(np.abs(eye[:, S] - res["sym"][:ne]))
    vs = np.max(np.abs(res["vec"][::S] - res["sym"][:nv]))
    # a trace point a symbol later is the next symbol
    nxt = np.max(np.abs(eye[:-1, 2 * S] - res["sym"][1:ne]))
    con = np.array(res["con"])
    rms_con = np.sqrt(np.mean(con[:, 0] ** 2 + con[:, 1] ** 2))
    rms = np.sqrt(np.mean(np.abs(res["sym"]) ** 2))
    check(ok and mid < 1e-4 and vs < 1e-4 and nxt < 1e-4,
          "eye %d x %d points, vector %d points (8 a symbol); trace points at the symbol instants = the symbols "
          "(%.1g, %.1g, %.1g)" % (ne, 2 * S + 1, res["vec_n"], mid, vs, nxt))
    check(abs(rms_con - 1) < 1e-6 and abs(rms - 1) < 0.02 and np.allclose(con[:, 0] + 1j * con[:, 1],
                                                                           constellation("16QAM"), atol=1e-6),
          "16QAM constellation rms %.6f, symbols rms %.4f (the points sent: %.4f)"
          % (rms_con, rms, np.sqrt(np.mean(np.abs(constellation("16QAM")[res["dec"]]) ** 2))))
    res = run("QPSK", *make("QPSK", seed=72)[:1], 25e6, 2e6, 250e3, 0.35, max_sym=100, out="tr2", extra=(4, 10, 20))
    check(res["nsym"] == 100 and res["eye_n"] == 10 and len(res["eye"]) == 10 * 9 and res["vec_n"] == 80
          and len(res["vec"]) == 80, "max_sym 100, sps_eye 4, eye_max 10, vec_max 20: %d symbols, %d eye points, "
                                     "%d vector points" % (res["nsym"], len(res["eye"]), len(res["vec"])))
    res = run("QPSK", *make("QPSK", seed=72)[:1], 25e6, 2e6, 250e3, 0.35, out="tr3", extra=(8, -1, -1))
    check(res["eye_n"] == res["nsym"] and res["vec_n"] == 8 * res["nsym"],
          "eye_max / vec_max < 0: every symbol (%d eye traces, %d vector points)" % (res["eye_n"], res["vec_n"]))


def test_failures():
    q, _ = make("QPSK", seed=81)
    rng = np.random.default_rng(82)
    noise = fx.adc(rng.normal(0, 30, 40000), fx.CODES_PER_DIV)
    tone = fx.adc(100 * np.cos(2 * np.pi * 2e6 / 25e6 * np.arange(40000)), fx.CODES_PER_DIV)
    cases = [
        ("too few samples", "QPSK", q[:100], 25e6, 2e6, 250e3, 0.35),
        ("symbol rate above fs / 4", "QPSK", q, 25e6, 8e6, 7e6, 0.35),
        ("fewer than 20 symbols", "QPSK", q[:2600], 25e6, 2e6, 250e3, 0.35),
        ("noise only, fc = 0", "QPSK", noise, 25e6, 0, 250e3, 0.35),
        ("noise only, fc given", "QPSK", noise, 25e6, 2e6, 250e3, 0.35),
        ("unmodulated carrier", "QPSK", tone, 25e6, 2e6, 250e3, 0.35),
        ("unmodulated carrier, fc = 0", "QPSK", tone, 25e6, 0, 250e3, 0.35),
        ("all zero", "QPSK", np.zeros(40000), 25e6, 2e6, 250e3, 0.35),
        ("unknown format", "7", q, 25e6, 2e6, 250e3, 0.35),
        ("roll-off 0", "QPSK", q, 25e6, 2e6, 250e3, 0.0),
        ("carrier above fs / 2", "QPSK", q, 25e6, 13e6, 250e3, 0.35),
        ("band over DC", "QPSK", q, 25e6, 100e3, 250e3, 0.35),
        ("negative sample rate", "QPSK", q, -25e6, 2e6, 250e3, 0.35),
        ("wrong symbol rate (x 1.5)", "QPSK", q, 25e6, 2e6, 375e3, 0.35),
    ]
    for fmt in FMTS:
        for L in (40000, 16384, 4000):
            cases.append(("noise only, %s, %d samples" % (fmt, L), fmt, fx.adc(rng.normal(0, 30, L), fx.CODES_PER_DIV),
                          25e6, 2e6, 250e3, 0.35))
    for name, fmt, x, fs, fc, rsym, al in cases:
        good, info = True, ""
        for b, env in ((BIN, None), (BIN_UB, None), (BIN_UB, dict(os.environ, VSA_GUARD="lo"))):
            try:
                res = run(fmt, x, fs, fc, rsym, al, binary=b, env=env)
                g = res["ret"] == -1 and len(res.get("err", "")) > 3
                info = res.get("err", "") if g else "returned %d" % res["ret"]
            except RuntimeError as e:
                g, info = False, str(e)
            good = good and g
            if not g:
                break
        check(good, "fails cleanly: %s -> %s" % (name, info))


def test_guarded():
    """normal runs with the samples against an inaccessible page on either
    side and undefined behaviour trapping: no read outside the record"""
    ok, n = True, 0
    for fmt, kw in (("QPSK", {}), ("16QAM", dict(n=16384)), ("8PSK", dict(fs=25e6, rsym=5e6, fc=6e6)),
                    ("BPSK", dict(fc=0))):
        fc = kw.pop("fc", 2e6)
        codes, tr = make(fmt, fc=fc or 2e6, **kw)
        for env in (None, dict(os.environ, VSA_GUARD="lo")):
            try:
                res = run(fmt, codes, tr["fs"], fc, kw.get("rsym", 250e3), 0.35, binary=BIN_UB, env=env)
                ok = ok and res["ret"] == 0
                n += 1
            except RuntimeError as e:
                ok = False
                print("     ", e)
    check(ok, "%d runs with guard pages before / after the record and UB traps: no crash" % n)


def test_bytes():
    out = []
    worst = 0
    for n in (16384, 40000):
        for fs, rsym, fc in ((25e6, 250e3, 2e6), (25e6, 3.125e6, 6e6), (25e6, 5e6, 6e6), (125e6, 250e3, 2e6)):
            b = int(subprocess.run([BIN, "bytes", "QPSK", repr(fs), repr(fc), repr(rsym), "0.35", "0", str(n)],
                                   capture_output=True, text=True, check=True).stdout)
            out.append("%d @ %.3g Sa/sym: %.0f KB" % (n, fs / rsym, b / 1024))
            worst = max(worst, b)
    check(0 < worst < 4 << 20, "svsa_bytes below 4 MB: " + ", ".join(out))


def bench():
    for args in ((), ("25e6", "3.125e6", "6e6")):
        r = subprocess.run([BIN, "bench"] + list(args), capture_output=True, text=True, check=True)
        for ln in r.stdout.strip().splitlines():
            print("bench " + ln)


def main():
    build()
    tests = [test_clean, test_floor, test_impairments, test_combined, test_noise, test_low_snr, test_auto_fc, test_rates,
             test_carrier_hard, test_traces,
             test_failures, test_guarded, test_bytes]
    for t in tests:
        try:
            t()
        except Exception as e:  # a crash is a failure, the rest still runs
            check(False, "%s raised %r" % (t.__name__, e))
    if "bench" in sys.argv[1:]:
        bench()
    print("%d failed" % len(FAILS) if FAILS else "all passed")
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
