#!/usr/bin/env python3
"""dsomod's EMI pre-compliance detectors (src/dsomod/spec_emi.c) built with
the host's gcc and checked against tests/spectrum/reference/cispr.json (the
band table and the quasi-peak model's pulse response), against what
synthetic 8-bit records are known to contain, and against long simulations.

    python3 -I tests/spectrum/test_emi.py        (from workspace/custom_fw)

Pre-compliance only: this checks the model and its implementation, not
conformance with CISPR 16-1-1. Needs gcc and NumPy. Exit status 1 if
anything fails.
"""
import json
import math
import os
import subprocess
import sys
import tempfile

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import fixtures as fx  # noqa: E402

SRC = os.path.normpath(os.path.join(HERE, "..", "..", "src", "dsomod"))
REF = json.load(open(os.path.join(HERE, "reference", "cispr.json")))
FAILS = []
TMP = tempfile.mkdtemp(prefix="emitest")
BIN = os.path.join(TMP, "emi_host")

BANDS = {1: "A", 2: "B", 3: "C/D"}
RECT = 0x100                    # SEMI_QP_RECT
BJ = {b["band"]: b for b in REF["bands"]}
QPM = REF["qp_model"]["bands"]
# a typical record per band: sample rate, record length, a frequency in the band
TYPICAL = {1: (1e6, 40000, 50.1234e3), 2: (62.5e6, 40000, 1.2345e6), 3: (1e9, 40000, 123.4567e6)}
VDIV = 0.1
VPC = VDIV / fx.CODES_PER_DIV   # volts per code
TOL_STD = 2.0                   # "+-1.5 to +-2 dB elsewhere" (cispr.json): the upper end


def check(ok, what):
    print(("ok   " if ok else "FAIL ") + what)
    if not ok:
        FAILS.append(what)


def note(what):
    print("note " + what)


def build():
    srcs = [os.path.join(HERE, "emi_host.c")] + [os.path.join(SRC, f) for f in ("spec_emi.c", "sfft.c")]
    subprocess.run(["gcc", "-std=gnu11", "-O2", "-Wall", "-Wextra", "-Werror", "-I" + SRC, "-o", BIN] + srcs + ["-lm"],
                   check=True)


def run(*args):
    r = subprocess.run([BIN] + [str(a) for a in args], capture_output=True, text=True)
    if r.returncode:
        raise RuntimeError("emi_host %s: %d %s" % (" ".join(map(str, args)), r.returncode, r.stderr))
    return r.stdout


def put(name, arr, dtype):
    p = os.path.join(TMP, name)
    np.asarray(arr).astype(dtype).tofile(p)
    return p


def db(v):
    return 20 * np.log10(np.maximum(v, 1e-300))


def bimp(band):
    return BJ[BANDS[band]]["rbw_6db_hz"] * math.sqrt(math.pi) / (2 * math.sqrt(math.log(2)))


def plan(n, fs, bw6):
    v = run("plan", n, fs, bw6).split()
    return dict(ne=int(v[0]), dt=float(v[1]), t0=float(v[2]), D=int(v[3]), R=int(v[4]), G=int(v[5]), nd=int(v[6]),
                min_n=int(v[7]))


def envelope(x, fs, f, bw6):
    out = run("env", fs, VPC, f, bw6, put("x.i16", x, "<i2")).splitlines()
    n, dt, t0 = out[0].split()
    return np.array([float(v) for v in out[1:1 + int(n)]]), float(dt), float(t0), int(n)


def det_line(line):
    vals, why = line.split("|", 1)
    v = vals.split()
    return dict(peak=float(v[0]), qp=float(v[1]), cavg=float(v[2]), ok=int(v[3]), period=float(v[4]),
                record=float(v[5]), periods=int(v[6]), corr=float(v[7]), why=why.strip())


def scan(band, x, fs, f):
    out = run("scan", band, fs, VPC, f, put("x.i16", x, "<i2")).splitlines()
    ne, dt = out[0].split()
    return int(ne), float(dt), (det_line(out[1]) if int(ne) > 0 else None)


# ---------------------------------------------------------------- build, bands
def test_c99():
    """the scope's toolchain is an older ARM gcc with glibc 2.23: C99 + libm"""
    r = subprocess.run(["gcc", "-std=c99", "-pedantic", "-O2", "-Wall", "-Wextra", "-Werror", "-I" + SRC, "-c",
                        "-o", os.path.join(TMP, "spec_emi.o"), os.path.join(SRC, "spec_emi.c")],
                       capture_output=True, text=True)
    check(r.returncode == 0, "spec_emi.c compiles as C99 (-std=c99 -pedantic -Wall -Wextra -Werror) %s"
          % r.stderr.strip()[:200])


def test_bands():
    rows = {}
    for ln in run("bands").splitlines():
        v = ln.split()
        rows[int(v[0])] = v[1:]
    check(rows[0] == ["none"] and rows[4] == ["none"], "semi_band: unknown bands 0 and 4 give NULL")
    worst = 0
    for i, name in BANDS.items():
        b, r = BJ[name], rows[i]
        ok = r[0] == name
        want = [b["f_lo_hz"], b["f_hi_hz"], b["rbw_6db_hz"], b["qp_charge_ms"] * 1e-3, b["qp_discharge_ms"] * 1e-3,
                b["qp_meter_ms"] * 1e-3, b["qp_meter_ms"] * 1e-3]
        for got, w in zip(r[1:8], want):
            worst = max(worst, abs(float(got) - w) / w)
        ok = ok and abs(float(r[8]) - QPM[name]["impulse_bandwidth_hz"]) < 0.06
        check(ok, "band %s: name and impulse bandwidth %.1f Hz (cispr.json %.1f)" % (name, float(r[8]),
                                                                                QPM[name]["impulse_bandwidth_hz"]))
    check(worst < 1e-12, "band table = cispr.json (range, RBW, charge/discharge/meter; CISPR-average meter = the "
                         "QP meter, 160/160/100 ms)")


# ---------------------------------------------------------------- QP pulse response
def train(band, rep, area, dt, settle=6):
    """readings of a Gaussian-IF impulse train: semi_qp_run looped for
    settle * max(td, tm) (the reference's 6), semi_qp_run periodic,
    semi_qp_pulse"""
    v = run("train", band, rep, area, dt, settle).split()
    return [float(x) for x in v]


def test_pulse_response():
    print("     pulse response, dB relative to the reference rate (cispr.json model / this code: looped as "
          "the model, periodic steady state, semi_qp_pulse / recalled standard; rectifier model)")
    for band, name in BANDS.items():
        b, m = BJ[name], QPM[name]
        fs, n, f = TYPICAL[band]
        dt = plan(n, fs, b["rbw_6db_hz"])["dt"]          # the envelope spacing semi_envelope gives
        area, ref_rep = b["cal_pulse_area_vs"], b["cal_pulse_rep_hz"]
        keys = list(m["relative_pulse_response_db_model"])
        res, rect, long_ = {}, {}, {}
        for k in keys:
            rep = 0 if k == "isolated" else float(k)
            res[k] = train(band, rep, area, dt)
            rect[k] = train(band | RECT, rep, area, dt)
            long_[k] = train(band, rep, area, dt, settle=25)[0]
        r0, q0 = res["%g" % ref_rep], rect["%g" % ref_rep]
        worst = [0, 0, 0]
        worst_settled = 0
        out_std, out_rect = [], []
        for k in keys:
            mod = m["relative_pulse_response_db_model"][k]
            std = m["relative_pulse_response_db_recalled_standard"][k]
            rel = [-db(res[k][j] / r0[j]) for j in range(3)]
            rr = -db(rect[k][1] / q0[1])
            for j in range(3):
                worst[j] = max(worst[j], abs(rel[j] - mod))
            worst_settled = max(worst_settled, abs(db(long_[k] / res[k][1])))
            print("     %-4s %-9s model %6.2f  this %6.2f %6.2f %6.2f  standard %6.2f  rectifier %6.2f" %
                  (name, k, mod, rel[0], rel[1], rel[2], std, rr))
            # the linear model against the recalled table: within the tolerance where
            # cispr.json's model is; elsewhere off by the model's own amount
            mm = m["model_minus_recalled_db"][k]
            if abs(mm) <= TOL_STD:
                if abs(rel[1] - std) > TOL_STD:
                    out_std.append("%s %+.2f" % (k, rel[1] - std))
            elif abs((rel[1] - std) - mm) > 0.3:
                out_std.append("%s %+.2f (model %+.2f)" % (k, rel[1] - std, mm))
            if abs(rr - std) > TOL_STD:
                out_rect.append("%s %+.2f" % (k, rr - std))
        check(max(worst) <= 0.3, "QP pulse response band %s against cispr.json's model, within 0.3 dB (worst: looped "
                                 "%.2f, periodic %.2f, semi_qp_pulse %.2f)" % (name, worst[0], worst[1], worst[2]))
        check(worst_settled <= 0.02, "band %s: semi_qp_run looped for 25 x max(td, tm) = the periodic steady state "
                                     "within 0.02 dB (worst %.3f)" % (name, worst_settled))
        bad = [k for k in keys if abs(m["model_minus_recalled_db"][k]) > TOL_STD]
        check(not out_std, "band %s, linear (cispr.json) model against the recalled CISPR table: within +-%.1f dB "
                           "where the reference model is%s %s" % (name, TOL_STD, "" if not bad else
                                                                  ", as far off as it elsewhere (%s)" % ", ".join(bad),
                                                                  " ".join(out_std)))
        check(not out_rect, "band %s, rectifier model (SEMI_QP_RECT) against the recalled CISPR table: every rate "
                            "within +-%.1f dB (worst %+.2f) %s" %
              (name, TOL_STD, max((-db(rect[k][1] / q0[1]) - m["relative_pulse_response_db_recalled_standard"][k]
                                   for k in keys), key=abs), " ".join(out_rect)))
        # absolute: the calibration pulse against the sine it should equal (66 dBuV)
        cal = [db(v / 1e-6) for v in r0]
        calr = db(q0[1] / 1e-6)
        check(abs(cal[0] - m["calibration_pulse_reading_dbuv"]) <= 0.35,
              "band %s calibration pulse (%.3g Vs at %g Hz) reads %.2f dBuV looped as the model (model %.2f)" %
              (name, area, ref_rep, cal[0], m["calibration_pulse_reading_dbuv"]))
        check(abs(cal[1] - b["cal_sine_dbuv"]) <= 1.0 and abs(calr - b["cal_sine_dbuv"]) <= 1.0,
              "band %s calibration pulse = %.0f dBuV sine within 1 dB: linear %.2f, rectifier %.2f dBuV" %
              (name, b["cal_sine_dbuv"], cal[1], calr))
    note("cispr.json's model differs from the exact steady state in two ways (checked with a copy of "
         "mk_cispr_ref.py): band B is run for 6 x 160 ms only, not quite settled (+0.24 dB at 1 Hz, "
         "66.57 dBuV calibration when run 20 x), and band A moves each pulse's detector jump to the start of its "
         "+-4 / B_imp window (+0.32 dB on every rate; 65.81 dBuV with +-2 / B_imp, 65.65 exact)")


def test_pulse_overlap():
    """semi_qp_pulse where impulses overlap in the IF filter: in phase they
    sum to a steady envelope peak / (B_imp T)"""
    worst = 0
    for band in BANDS:
        bi = bimp(band)
        for flag in (0, RECT):
            for bt in (0.3, 0.49, 0.51, 0.7):
                v = float(run("pulse", band | flag, 1e-3, bi / bt))
                worst = max(worst, abs(db(v / (1e-3 / bt / math.sqrt(2)))))
    check(worst < 0.01, "semi_qp_pulse with overlapping impulses (B_imp T = 0.3 .. 0.7, both sides of the "
                        "shortcut at 0.5): a steady peak / (B_imp T) within %.4f dB" % worst)


def test_cw_calibration():
    worst = 0
    for band, name in BANDS.items():
        b = BJ[name]
        fs, n, f = TYPICAL[band]
        dt = plan(n, fs, b["rbw_6db_hz"])["dt"]
        tmax = max(b["qp_discharge_ms"], b["qp_meter_ms"]) * 1e-3
        for flag in (0, RECT):
            # long enough for the critically damped meter: (1 + t/tm) e^(-t/tm) < 1e-6
            secs = 25 * tmax if dt > 1e-6 else 12 * tmax
            v = [float(x) for x in run("cw", band | flag, dt, 1e-3, secs).split()]
            worst = max(worst, max(abs(db(x / 1e-3)) for x in v))
    check(worst < 0.002, "steady sine of 1 mV rms reads 1 mV rms (QP looped and periodic, peak, QP and CAvg of "
                         "semi_detect; both QP models, all bands): worst %.4f dB" % worst)


# ---------------------------------------------------------------- envelope
def test_envelope_sine():
    for band, name in BANDS.items():
        fs, n, f = TYPICAL[band]
        bw6 = BJ[name]["rbw_6db_hz"]
        a = 3 * VDIV                                   # 75 codes peak
        x = fx.adc(a * np.cos(2 * np.pi * f * np.arange(n) / fs + 0.4), VDIV)
        env, dt, t0, ne = envelope(x, fs, f, bw6)
        p = plan(n, fs, bw6)
        err = abs(np.mean(env) - a) / VPC
        rip = (env.max() - env.min()) / VPC
        check(ne == p["ne"] > 0 and err < 0.1 and rip < 0.1,
              "band %s: a sine of %.0f codes (8-bit) at %.6g MHz, fs %g MSa/s: envelope %.6f V = sqrt(2) Vrms "
              "(%.4f code off, ripple %.4f code; %d values every %.3g us)" %
              (name, a / VPC, f / 1e6, fs / 1e6, np.mean(env), err, rip, ne, dt * 1e6))


def test_envelope_shape():
    band, name = 2, "B"
    fs, n, f = TYPICAL[band]
    bw6 = BJ[name]["rbw_6db_hz"]
    a = 3 * VDIV
    x = fx.adc(a * np.cos(2 * np.pi * f * np.arange(n) / fs + 0.4), VDIV)
    offs = [0, 0.125, 0.25, 0.375, 0.5, 0.625, 0.75, 1.0, 1.25, 1.5]
    meas = []
    for o in offs:
        for s in (1, -1):
            env = envelope(x, fs, f + s * o * bw6, bw6)[0]
            meas.append((s * o, db(np.mean(env) / a)))
    meas.sort()
    off = np.array([m[0] for m in meas])
    got = np.array([m[1] for m in meas])
    want = -20 * math.log10(math.e) * math.log(2) * (2 * off) ** 2
    e24 = np.max(np.abs(got - want)[np.abs(off) <= 1.0])
    e54 = np.max(np.abs(got - want)[np.abs(off) > 1.0])
    check(e24 < 0.1 and e54 < 0.5, "band B Gaussian IF response (tuned off the 8-bit sine by up to +-1.5 B6): "
                                   "worst %.3f dB to -24 dB, %.3f dB to -54 dB" % (e24, e54))
    # the 6 dB bandwidth from the measured points (interpolated in dB against offset^2)
    up = [(o, g) for o, g in meas if o >= 0]
    o6 = None
    for (o1, g1), (o2, g2) in zip(up, up[1:]):
        if g1 >= -6.0206 > g2:
            u1, u2 = o1 * o1, o2 * o2
            o6 = math.sqrt(u1 + (u2 - u1) * (-6.0206 - g1) / (g2 - g1))
    check(o6 is not None and abs(2 * o6 - 1) < 0.005, "band B: measured 6 dB bandwidth %.4f x 9 kHz" % (2 * (o6 or 0)))
    # far off: the Gaussian, then the DDC's stop band against aliases (fs / D away)
    p = plan(n, fs, bw6)
    fd = fs / p["D"]
    rej = {}
    for lbl, df in (("3 B6", 3 * bw6), ("5 B6", 5 * bw6), ("fs/D (alias)", fd), ("fs/D - 1 B6", fd - bw6),
                    ("2 fs/D", 2 * fd)):
        rej[lbl] = db(np.mean(envelope(x, fs, f + df, bw6)[0]) / a)
    check(max(rej.values()) < -70, "band B: a tone far off reads below -70 dB (8-bit sine): %s" %
          ", ".join("%s %.0f dB" % kv for kv in rej.items()))
    for band2, name2 in ((1, "A"), (3, "C/D")):
        fs2, n2, f2 = TYPICAL[band2]
        bw = BJ[name2]["rbw_6db_hz"]
        x2 = fx.adc(a * np.cos(2 * np.pi * f2 * np.arange(n2) / fs2 + 0.4), VDIV)
        g = [db(np.mean(envelope(x2, fs2, f2 + o * bw, bw)[0]) / a) for o in (0.5, -0.5, 1.0)]
        check(abs(g[0] + 6.0206) < 0.05 and abs(g[1] + 6.0206) < 0.05 and abs(g[2] + 24.08) < 0.15,
              "band %s: -6 dB at +-B6/2, -24 dB at B6 off (%.3f %.3f %.2f dB)" % (name2, g[0], g[1], g[2]))


def ideal_envelope(x, fs, f, band, t):
    """the envelope a Gaussian IF filter (exact, continuous) gives at times t
    for the pulses in x (int16 codes): every nonzero sample is an impulse of
    area code * vpc / fs, mixed down by f"""
    bi = bimp(band)
    j = np.nonzero(x)[0]
    tj = j / fs
    w = x[j] * VPC / fs * np.exp(-2j * np.pi * f * tj)
    z = np.zeros(len(t), complex)
    for tt, ww in zip(tj, w):
        z += ww * bi * np.exp(-np.pi * (bi * (t - tt)) ** 2)
    return 2 * np.abs(z)


def test_envelope_impulses():
    band, name = 2, "B"
    fs, n, f = TYPICAL[band]
    bw6 = BJ[name]["rbw_6db_hz"]
    bi = bimp(band)
    p = plan(n, fs, bw6)
    # a train of 120-code impulses every 320 us, one in the middle of the valid part
    mid = p["t0"] + (p["ne"] - 1) / 2 * p["dt"]
    jm = int(round(mid * fs))
    x = np.zeros(n, np.int16)
    x[jm % 20000::20000] = 120
    env, dt, t0, ne = envelope(x, fs, 1.5e6, bw6)
    t = t0 + dt * np.arange(ne)
    A = 120 * VPC / fs
    ref = ideal_envelope(x, fs, 1.5e6, band, t)
    pk = env.max()
    shape = np.max(np.abs(env - ref)) / pk
    area = np.sum(env) * dt
    tpk = t[np.argmax(env)]
    check(abs(pk / (2 * A * bi) - 1) < 0.003 and shape < 0.003,
          "band B impulse (%.3g V s) in a 120-code train: envelope peak %.5g V = 2 A B_imp (%.4f), shape = "
          "2 A B_imp exp(-pi (B_imp t)^2) within %.2g of the peak" % (A, pk, pk / (2 * A * bi), shape))
    check(abs(area / (2 * A) - 1) < 0.003 and abs(pk / (2 * A) / bw6 / 1.0645 - 1) < 0.003 and
          abs(tpk - jm / fs) <= dt / 2,
          "band B impulse: area of the envelope = 2 A (%.4f), B_imp = peak / 2A = %.4f B6 (1.0645), at the "
          "impulse's time (%.2f us off)" % (area / (2 * A), pk / (2 * A) / bw6, (tpk - jm / fs) * 1e6))
    # overlapping impulses (80 us apart, tuned between two lines): the coherent sum
    x = np.zeros(n, np.int16)
    x[37::5000] = 120
    env, dt, t0, ne = envelope(x, fs, 1.00625e6, bw6)
    ref = ideal_envelope(x, fs, 1.00625e6, band, t0 + dt * np.arange(ne))
    err = np.max(np.abs(env - ref)) / ref.max()
    check(err < 0.005, "band B: 12.5 kHz impulse train tuned between two lines: the beat envelope = the exact "
                       "Gaussian-IF envelope within %.2g of its peak" % err)


def test_envelope_short():
    band, name = 2, "B"
    bw6 = BJ[name]["rbw_6db_hz"]
    fs = 62.5e6
    x = fx.adc(0.3 * np.cos(2 * np.pi * 1.2345e6 * np.arange(40000) / fs), VDIV)
    p = plan(40000, fs, bw6)
    mn = p["min_n"]
    step = p["D"] * p["R"]                   # input samples per envelope value
    got = [envelope(x[:k], fs, 1.2345e6, bw6)[3] for k in (16384, mn - 1, mn, mn + step - 1, mn + step)]
    check(got == [0, 0, 1, 1, 2], "band B at 62.5 MSa/s: 16384 samples give no envelope, %d samples (%.0f us) "
                                  "the first value, one less none, %d more the second (%s)" %
          (mn, mn / fs * 1e6, step, got))


# ---------------------------------------------------------------- detectors on records
def test_detect_cw():
    for band, name in BANDS.items():
        fs, n, f = TYPICAL[band]
        a = 3 * VDIV
        x = fx.adc(a * np.cos(2 * np.pi * f * np.arange(n) / fs + 1.1), VDIV)
        for flag in (0, RECT):
            ne, dt, d = scan(band | flag, x, fs, f)
            vr = a / math.sqrt(2)
            err = max(abs(db(d[k] / vr)) for k in ("peak", "qp", "cavg"))
            check(d["ok"] == 1 and d["periods"] == 0 and err < 0.01,
                  "band %s%s CW record (%d samples at %g MSa/s): qp_ok, steady; peak = QP = CAvg = Vrms within "
                  "%.4f dB" % (name, " rect" if flag else "", n, fs / 1e6, err))


def train_record(n, fs, rep, f, width=1, codes=120, start=37):
    """impulses of `width` samples of `codes` every fs / rep samples"""
    N = int(round(fs / rep))
    assert abs(N - fs / rep) < 1e-6
    x = np.zeros(n, np.int16)
    for k in range(width):
        x[start + k::N] = codes
    return x


def ideal_detectors(band, x, fs, f, rep, flag=0, m=128):
    """peak, QP (semi_qp_run on many periods of the exact envelope) and
    CAvg of the exact Gaussian-IF envelope of the periodic train in x"""
    T = 1 / rep
    N = int(round(fs * T))
    j = np.nonzero(x[:N])[0]
    K = int(math.ceil(4 / (bimp(band) * T))) + 1     # neighbours that reach into the middle period
    one = np.zeros((2 * K + 1) * N, np.int16)
    for k in range(2 * K + 1):
        one[j + k * N] = x[j]
    t = K * T + (np.arange(m) + 0.5) * T / m
    env = ideal_envelope(one, fs, f, band, t)
    b = BJ[BANDS[band]]
    loops = int(math.ceil(25 * max(b["qp_discharge_ms"], b["qp_meter_ms"]) * 1e-3 / T))
    qp = float(run("qprun", band | flag, T / m, loops, put("e.f32", env, "<f4")))
    return env.max() / math.sqrt(2), qp, env.mean() / math.sqrt(2)


def test_detect_train():
    cases = [  # band, rep, tuned f, pulse width (samples), what
        (2, 12.5e3, 1.00625e6, 4, "64 ns pulses at 12.5 kHz, tuned between two lines"),
        (1, 250.0, 50.125e3, 1, "1 us pulses at 250 Hz, between two lines"),
        (3, 200e3, 100.1e6, 3, "3 ns pulses at 200 kHz, between two lines"),
    ]
    for band, rep, f, width, what in cases:
        name = BANDS[band]
        fs, n, _ = TYPICAL[band]
        x = train_record(n, fs, rep, f, width)
        for flag in (0, RECT):
            ne, dt, d = scan(band | flag, x, fs, f)
            pk, qp, cav = ideal_detectors(band, x, fs, f, rep, flag)
            perr = abs(d["period"] * rep - 1)
            check(d["ok"] == 1 and perr < 0.005 and d["periods"] >= 2 and d["cavg"] < d["qp"] < d["peak"],
                  "band %s%s %s: period %.4g us found (%d whole periods in %.0f us, r %.4f), qp_ok, "
                  "CAvg < QP < peak" % (name, " rect" if flag else "", what, d["period"] * 1e6, d["periods"],
                                        d["record"] * 1e6, d["corr"]))
            e = [db(d["peak"] / pk), db(d["qp"] / qp), db(d["cavg"] / cav)]
            check(abs(e[0]) < 0.1 and abs(e[1]) < 0.2 and abs(e[2]) < 0.1,
                  "band %s%s: from the record peak %.2f, QP %.2f, CAvg %.2f dBuV; the exact envelope run for "
                  "seconds (semi_qp_run) differs by %+.3f %+.3f %+.3f dB" %
                  (name, " rect" if flag else "", db(d["peak"] / 1e-6), db(d["qp"] / 1e-6), db(d["cavg"] / 1e-6),
                   e[0], e[1], e[2]))
    # tuned on a line, the same train's envelope is steady
    fs, n, _ = TYPICAL[2]
    x = train_record(n, fs, 12.5e3, 1.0e6, 4)
    ne, dt, d = scan(2, x, fs, 1.0e6)
    check(d["ok"] == 1 and d["periods"] == 0 and abs(db(d["qp"] / d["peak"])) < 0.2,
          "band B: the same train tuned on its 80th line reads as steady (CW-like): QP %.2f dB under peak"
          % -db(d["qp"] / d["peak"]))


def test_detect_nonrepetitive():
    fs, n, f = TYPICAL[2]
    # one impulse
    x = np.zeros(n, np.int16)
    x[20000:20004] = 120
    ne, dt, d = scan(2, x, fs, 1.5e6)
    pk = ideal_envelope(x, fs, 1.5e6, 2, np.array([20001.5 / fs]))[0] / math.sqrt(2)
    check(d["ok"] == 0 and d["why"] and abs(db(d["peak"] / pk)) < 0.1,
          "band B single impulse: qp_ok = 0 (\"%s\"), peak still right (%+.3f dB)" % (d["why"], db(d["peak"] / pk)))
    # slow trains: the record's peak and a rate known otherwise give the QP (semi_qp_pulse)
    j = np.nonzero(x)[0]
    area = abs(np.sum(x[j] * VPC / fs * np.exp(-2j * np.pi * 1.5e6 * j / fs)))
    dt2 = plan(n, fs, BJ["B"]["rbw_6db_hz"])["dt"]
    worst = 0
    for rep in (100.0, 10.0, 1.0, 0.0):
        est = float(run("pulse", 2, d["peak"] * math.sqrt(2), rep))
        ref = train(2, rep, area, dt2)[1]
        worst = max(worst, abs(db(est / ref)))
    check(worst < 0.05, "band B: the single impulse's peak from the record + a known rate (100, 10, 1 Hz, isolated) "
                        "-> semi_qp_pulse = the train's QP (semi_qp_run) within %.3f dB" % worst)
    # an RF burst switching on in the record
    t = np.arange(n) / fs
    x = fx.adc(0.3 * np.cos(2 * np.pi * f * t) * (t > 0.4e-3), VDIV)
    ne, dt, d = scan(2, x, fs, f)
    check(d["ok"] == 0 and d["why"], "band B RF burst switching on at 0.4 ms: qp_ok = 0 (r %.2f)" % d["corr"])
    # noise
    bad = []
    rs = []
    for seed in range(12):
        x = fx.adc(np.random.default_rng(seed).normal(0, 0.05, n), VDIV)
        ne, dt, d = scan(2, x, fs, 2.3456e6 + seed * 1e5)
        rs.append(d["corr"])
        if d["ok"]:
            bad.append(seed)
    check(not bad, "band B noise records (12 seeds): qp_ok = 0 for every one (largest r %.2f) %s" % (max(rs), bad))
    # too short to judge, and bad arguments
    env = np.array([1.0, 0.2, 1.0, 0.2, 1.0], np.float32)
    d = det_line(run("detect", 2, 1e-5, put("e.f32", env, "<f4")))
    d0 = run("detect", 0, 1e-5, put("e.f32", env, "<f4"))
    check(d["ok"] == 0 and "short" in d["why"] and d0.startswith("error -1"),
          "semi_detect: 5 unsteady values: qp_ok = 0 (\"%s\"); band 0: -1" % d["why"])


def test_record_table():
    """what band B can do with the scope's records"""
    bw6 = BJ["B"]["rbw_6db_hz"]
    print("     band B (RBW 9 kHz, B_imp 9.58 kHz) with one record:")
    print("       samples  MSa/s  record   needed   env values  valid    QP from the record")
    ok = True
    for n in (16384, 40000):
        for fs in (62.5e6, 125e6, 250e6):
            p = plan(n, fs, bw6)
            x = fx.adc(0.3 * np.cos(2 * np.pi * 1.2345e6 * np.arange(n) / fs), VDIV)
            ne = envelope(x, fs, 1.2345e6, bw6)[3]
            ok = ok and ne == p["ne"]
            valid = p["ne"] * p["dt"]
            if p["ne"] == 0:
                can = "none: the record is shorter than the filter"
            elif p["ne"] < 8:
                can = "CW only (a steady envelope; too few values for a period)"
            else:
                can = "CW; repetition >= %.1f kHz (2 periods); slower: semi_qp_pulse" % (2 / valid / 1e3)
            print("       %6d  %6.1f  %5.0f us %5.0f us %4d x %.2f us %4.0f us  %s" %
                  (n, fs / 1e6, n / fs * 1e6, p["min_n"] / fs * 1e6, p["ne"], p["dt"] * 1e6, valid * 1e6, can))
    check(ok, "band B record table: semi_envelope returns what semi_env_plan predicts (0 where too short)")
    for band, name in ((1, "A"), (3, "C/D")):
        fs, n, f = TYPICAL[band]
        p = plan(n, fs, BJ[name]["rbw_6db_hz"])
        print("     band %s at %g MSa/s: needs %d samples (%.3g ms); %d samples give %d values (%.3g ms), "
              "QP for repetition >= %.3g kHz" % (name, fs / 1e6, p["min_n"], p["min_n"] / fs * 1e3, n, p["ne"],
                                                 p["ne"] * p["dt"] * 1e3, 2 / (p["ne"] * p["dt"]) / 1e3))


def test_cost():
    """counts for the CPU estimate on the scope (see the report): band B,
    40000 samples at 62.5 MSa/s"""
    v = run("bench", 2, 62.5e6, 40000, 1.2345e6, 20).split()
    t_init, t_env, t_det = (float(a) for a in v[:3])
    taps, gmac, ne, L, G, D = (int(a) for a in v[3:9])
    print("     band B, 40000 samples at 62.5 MSa/s: D %d, DDC %d taps, Gaussian %d taps; %d DDC tap steps, %d "
          "Gaussian pair products, %d envelope values; on this PC: init %.2f ms, envelope %.3f ms, detect %.3f ms"
          % (D, L, G, taps, gmac, ne, t_init * 1e3, t_env * 1e3, t_det * 1e3))
    check(ne == plan(40000, 62.5e6, 9e3)["ne"], "band B cost counts (bench)")


def main():
    build()
    for t in (test_c99, test_bands, test_pulse_response, test_pulse_overlap, test_cw_calibration, test_envelope_sine,
              test_envelope_shape, test_envelope_impulses, test_envelope_short, test_detect_cw, test_detect_train,
              test_detect_nonrepetitive, test_record_table, test_cost):
        try:
            t()
        except Exception as e:  # a crash is a failure, the rest still runs
            check(False, "%s raised %r" % (t.__name__, e))
    print("%d failed" % len(FAILS) if FAILS else "all passed")
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
