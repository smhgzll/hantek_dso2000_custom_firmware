#!/usr/bin/env python3
"""check_screens.py - the numbers on dsomod's screens against the truth.

The emulator's FPGA model puts signals of known frequency and height on the
inputs (emu/suniv/README.md: CH1 a sine, CH2 a square, or the generator
through an RC low-pass or a diode), samples them the way the real FPGA does
(8 bits, 25 codes a division, the decimation of the rate registers) and
phoenix shows them. This program sets a signal, opens a screen and compares
what the screen says with what was put in.

    python3 suniv/check_screens.py INSTANCE [PART ...]      (in emu/)

PART: meas fast spectrum fastspec peaks harmonics square generator bode curve
segments record
(default: all; the logger has its own, tests/logger_usb.py). It needs a
running emulator with dsomod, and changes its settings (V/div, time base, the
generator; features stay). It proves the arithmetic and the use of
the scope's scale and rate, not the analog input of a real scope.
"""
import json
import math
import os
import re
import subprocess
import sys
import time

EMU = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
bad = []
count = 0


class Emu:
    """an emulator instance through sunivctl.py in its container"""

    def __init__(self, inst):
        self.name = "dsomod-suniv" + ("" if inst == "1" else inst)
        self.b = "build/suniv" + ("" if inst == "1" else inst)
        self.ssh = os.environ.get("CHECK_SSH", "").split()     # a faster way in: "ssh -p N -i KEY root@127.0.0.1"

    def ctl(self, *a, timeout=150):
        r = subprocess.run(["podman", "exec", "-e", "SUNIV_B=" + self.b, self.name, "python3", "suniv/sunivctl.py", *a],
                           cwd=EMU, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=timeout)
        return r.stdout.decode("utf-8", "replace")

    def sh(self, cmd, timeout=120):
        if self.ssh:
            r = subprocess.run(self.ssh + [cmd], stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=timeout)
            return r.stdout.decode("utf-8", "replace")
        return self.ctl("sh", cmd, str(timeout), timeout=timeout + 30)

    def signal(self, **kw):
        for k, v in kw.items():
            self.ctl("qom", "/machine/fpga", k.replace("_", "-"), str(v))

    def scpi(self, *cmds):
        """SCPI through dsomod; the answers of the queries"""
        out = self.sh("dsomod scpi " + " ".join("'%s'" % c for c in cmds))
        return [x.strip() for x in out.splitlines() if x.strip()]

    def keys(self, path):
        """a KEY=VALUE file of the guest"""
        return dict(x.split("=", 1) for x in self.sh("cat " + path).replace("\r", "").splitlines() if "=" in x)

    def spec(self, *kv, wait=4.0):
        self.sh("dsomod spectrum set " + " ".join(str(x) for x in kv) + " >/dev/null")
        time.sleep(wait)


def check(name, got, want, tol, unit="", rel=True):
    """got against want: tol relative (or absolute with rel=False)"""
    global count
    count += 1
    ok = got is not None and math.isfinite(got) and abs(got - want) <= (abs(want) * tol if rel else tol)
    d = "" if got is None else "  %+.2f %%" % (100 * (got / want - 1)) if rel and want else "  %+.3g" % (got - want)
    print("%s %-58s %12s %s  want %.6g%s" % ("ok  " if ok else "BAD ", name, "-" if got is None else "%.6g" % got, unit, want, d))
    if not ok:
        bad.append(name)
    sys.stdout.flush()
    return ok


def true(name, ok, what=""):
    global count
    count += 1
    print("%s %-58s %s" % ("ok  " if ok else "BAD ", name, what))
    if not ok:
        bad.append(name)
    sys.stdout.flush()


def num(s):
    try:
        return float(s)
    except (TypeError, ValueError):
        return None


# frequency, time base, V/div, sine amplitude (mV)
SINES = [(1e3, 5e-4, 0.5, 1500), (4e6, 2e-7, 0.5, 1500), (1e3, 5e-3, 0.5, 1500), (50, 1e-2, 0.5, 1500), (1e5, 5e-6, 0.5, 1500), (1e6, 5e-7, 0.5, 1500),
         (4e6, 1e-7, 0.5, 1500), (1e4, 1e-4, 5, 15000), (1e4, 1e-4, 0.02, 60), (1e4, 1e-4, 0.002, 5)]


def setup(e, f, tdiv, vdiv, mv, ch2=1.0):
    e.signal(freq_millihz=int(f * 1000), sine_mv=mv, dut_fc_hz=0, square_mv=2000, gen_to=0)
    e.scpi(":RUNning ON", ":TRIGger:SWEep AUTO", ":TRIGger:EDGe:LEVel 0", ":CHANnel1:COUPling DC", ":CHANnel2:COUPling DC", ":CHANnel1:SCALe %g" % vdiv,
           ":CHANnel2:SCALe %g" % ch2, ":CHANnel1:OFFSet 0", ":CHANnel2:OFFSet 0", ":TIMebase:SCALe %g" % tdiv)
    time.sleep(3 + 30 * tdiv)


def label(f, tdiv, vdiv):
    si = lambda v, u: next("%g %s%s" % (v / k, p, u) for k, p in ((1e6, "M"), (1e3, "k"), (1, ""), (1e-3, "m"), (1e-6, "u"), (1e-9, "n")) if v >= k * 0.999)
    return "%s, %s/div, %s/div" % (si(f, "Hz"), si(tdiv, "s"), si(vdiv, "V"))


def part_meas(e):
    """phoenix's own measurements: the model and the scale are what we think"""
    for f, t, v, mv in SINES:
        setup(e, f, t, v, mv)
        a = e.scpi(":MEASure:CHANnel1:ITEM? VPP", ":MEASure:CHANnel1:ITEM? FREQuency")
        check("phoenix VPP, " + label(f, t, v), num(a[0]), 2 * mv / 1000, 0.02, "V")
        check("phoenix FREQ, " + label(f, t, v), num(a[1]), f, 0.01, "Hz")


# MHz; what the scope's front end lets through above 200 MHz is for a real one
FAST = [50.3, 99.7, 151, 201.3, 249, 301, 397, 449]


def part_fast(e):
    """fast signals with one channel on (1 GSa/s), and the note about a too
    slow sample rate: there when it must be, and not otherwise"""
    items = [":MEASure:CHANnel1:ITEM? " + x for x in ("VPP", "FREQuency", "PERiod", "PDUTy")]
    alias = lambda: e.sh("cat /tmp/dsomod-alias 2>/dev/null").strip().replace("\n", "; ")
    for mhz in FAST:
        f = mhz * 1e6
        for t in (1e-8, 5e-8, 2e-7):
            setup(e, f, t, 0.5, 1500)
            e.scpi(":CHANnel2:DISPlay OFF")
            time.sleep(2)
            a = [num(x) for x in e.scpi(*items)] + [None] * 4
            at = label(f, t, 0.5)
            check("phoenix VPP, " + at, a[0], 3, 0.06, "V")
            check("phoenix FREQ, " + at, a[1], f, 0.01, "Hz")
            check("phoenix PERIOD, " + at, a[2], 1 / f, 0.01, "s")
            if f < 2e8:
                check("phoenix + DUTY, " + at, a[3], 50, 2, "%", rel=False)
        true("no note about the rate, " + at, alias() == "", alias())
    def note(what, f, t, has, on2, mv=1500, wait=6):
        setup(e, f, t, 0.5, mv)
        e.scpi(":CHANnel2:DISPlay " + ("ON" if on2 else "OFF"))
        time.sleep(wait)
        n = alias()
        true("note: %s, %s" % (what, label(f, t, 0.5)), has in n if has else n == "", n or "none")
    note("over half the rate", 449e6, 5e-7, "449 MHz; 500 MSa/s is too slow: use a faster", False)
    note("over half the rate", 301e6, 5e-7, "301 MHz; 500 MSa/s", False)
    note("under half the rate", 239e6, 5e-7, "", False)
    note("two channels", 301e6, 5e-8, "301 MHz; 500 MSa/s is too slow: switch one channel off", True)
    note("the same, one channel", 301e6, 5e-8, "", False)
    note("a slow time base", 10.0071e6, 5e-5, "CH1 has 10 MHz; 5 MSa/s", False)
    note("a slow time base", 1.7003e6, 1e-4, "CH1 has 1.70 MHz; 2.50 MSa/s", False)
    note("the same signal, faster", 1.7003e6, 1e-5, "", False)
    note("a slow time base", 10.0071e6, 5e-5, "10 MHz", False)
    e.scpi(":TRIGger:SWEep NORMal")
    time.sleep(6)
    true("note: in Normal sweep too", "10 MHz" in alias(), alias())
    e.scpi(":RUNning OFF")
    time.sleep(3)
    true("note: still there after Stop", "10 MHz" in alias(), alias())
    # 40K points and more: the screen gets a min/max summary of the record
    for pts in (4000, 40000, 400000):
        setup(e, 1e5, 5e-5, 0.5, 1500)
        e.scpi(":CHANnel2:DISPlay OFF", ":ACQuire:POINts %d" % pts)
        time.sleep(6)
        for f in (1.003e5, 9.1e5, 1.73e6, 3.3e6, 10.0071e6, 40.1e6):
            e.signal(freq_millihz=int(f * 1000))
            time.sleep(4)
            a = [num(x) for x in e.scpi(*items)] + [None] * 4
            at = "%dK points, %s" % (pts // 1000, label(f, 5e-5, 0.5))
            check("phoenix FREQ, " + at, a[1], f, 0.01, "Hz")
            check("phoenix PERIOD, " + at, a[2], 1 / f, 0.01, "s")
            true("phoenix + DUTY is 50 % or has no value, " + at, a[3] is not None and (abs(a[3] - 50) < 2 or a[3] == 0), str(a[3]))
    # the deep memory takes 250 MSa/s at most, 125 with two channels
    note("400K points", 240.13e6, 2e-7, "240 MHz; 250 MSa/s is too slow: choose 4K or 40K memory", False)
    check("phoenix FREQ, 400K points, " + label(240.13e6, 2e-7, 0.5), num((e.scpi(items[1]) or [None])[-1]), 240.13e6, 0.01, "Hz")
    note("400K points, two channels", 101.3e6, 2e-7, "101 MHz; 125 MSa/s is too slow: choose 4K", True)
    e.scpi(":ACQuire:POINts 4000")
    time.sleep(3)
    note("the same, 4K points", 240.13e6, 2e-7, "", False)
    note("no signal", 10.0071e6, 5e-5, "", False, mv=0)
    e.signal(noise_mlsb=6000)
    note("noise, no signal", 10.0071e6, 5e-5, "", False, mv=0, wait=12)
    e.signal(noise_mlsb=0)
    setup(e, 1e3, 5e-4, 0.5, 1500)
    e.scpi(":CHANnel2:DISPlay ON")


def part_spectrum(e):
    e.sh("dsomod spectrum set MODE ch1 SCREEN spectrum MEAS off AUTOACQ 0 UNIT Vrms WIN flattop RBW 0 EXT 0 TRACE1 write MK1_MODE normal MK1_TRACE 1 MKR 1 >/dev/null")
    time.sleep(4)
    for f, t, v, mv in SINES:
        setup(e, f, t, v, mv)
        e.spec("CENTER", f * 2.5, "SPAN", f * 5, wait=4 + 40 * t)
        e.sh("dsomod spectrum do peak")
        time.sleep(2.5 + 20 * t)
        r = e.keys("/tmp/dsomod-spec.last")
        mk = r.get("MK1", "").split(",")
        check("spectrum marker level, " + label(f, t, v), num(mk[-1]), mv / 1000 / math.sqrt(2), 0.01, "Vrms")
        rbw = num(r.get("RBW")) or 0
        check("spectrum marker frequency, " + label(f, t, v), num(mk[0]), f, max(0.05 * rbw, 0.0002 * f), "Hz", rel=False)
        duty = num(r.get("DUTY"))
        true("spectrum duty cycle is 0..100 %, " + label(f, t, v), duty is not None and 0 <= duty <= 1.0001, str(r.get("DUTY")))
    e.sh("dsomod spectrum set MODE off WIN bh4 AUTOACQ 1 UNIT dBm >/dev/null")


def harm(e, ch):
    e.sh("dsomod harmonics off >/dev/null; dsomod harmonics ch%d >/dev/null" % ch)
    for _ in range(12):
        time.sleep(2)
        r = e.keys("/tmp/dsomod-harm.last")
        if r.get("OK") == "1" and r.get("SOURCE") == str(ch):
            time.sleep(3)
            return e.keys("/tmp/dsomod-harm.last")
    print("     harmonics says: %s; %s; %s" % (r.get("LINE1"), " ".join(e.scpi(":RUNning?", ":ACQuire:SRATe?", ":TIMebase:SCALe?")), e.sh("ls -l /tmp/dsomod-harm.last; date; ps | grep -c '[h]armonics'").strip().replace("\n", "; ")))
    return {}


def part_harmonics(e):
    for f, t, v, mv in SINES:
        setup(e, f, t, v, mv)
        r = harm(e, 1)
        check("harmonics f0, " + label(f, t, v), num(r.get("F0")), f, 0.002, "Hz")
        m = re.search(r"([\d.]+) ([mu]?)Vrms", r.get("LINE0", ""))
        lv = float(m.group(1)) * {"": 1, "m": 1e-3, "u": 1e-6}[m.group(2)] if m else None
        check("harmonics level, " + label(f, t, v), lv, mv / 1000 / math.sqrt(2), 0.01, "Vrms")
        # 8 bits: 0.29 code rms of noise under 25 * mv / vdiv codes of amplitude
        q = 0.29 / (25 * mv / 1000 / v / math.sqrt(2))
        thdn = num(r.get("THDN"))
        true("harmonics THD+N is the 8 bits' noise, " + label(f, t, v), thdn is not None and 0.3 * q < thdn < 3 * q, "%s, the ADC's steps give %.4f" % (r.get("THDN"), q))
    e.sh("dsomod harmonics off >/dev/null")


def part_square(e):
    """CH2's square: odd harmonics at 1/n"""
    setup(e, 1e3, 5e-4, 0.5, 1500, ch2=0.5)
    r = harm(e, 2)
    for n in (3, 5, 7, 9):
        check("square, harmonics H%d" % n, num(r.get("H%d" % n)), -20 * math.log10(n), 0.15, "dBc", rel=False)
    check("square, THD to H10", num(r.get("THD")), math.sqrt(sum(1 / n ** 2 for n in (3, 5, 7, 9))), 0.01)
    e.sh("dsomod harmonics off >/dev/null")
    e.sh("dsomod spectrum set MODE ch2 SCREEN spectrum AUTOACQ 0 UNIT Vrms CENTER 10000 SPAN 20000 WIN flattop MEAS harmonics MK1_MODE normal >/dev/null")
    time.sleep(7)
    e.sh("dsomod spectrum do peak")
    time.sleep(4)
    r = e.keys("/tmp/dsomod-spec.last")
    check("square, spectrum fundamental", num(r.get("MK1", "").split(",")[-1]), 2 * 2 / math.pi / math.sqrt(2), 0.01, "Vrms")
    for n in (3, 5, 7):
        check("square, spectrum H%d" % n, num(r.get("H%d" % n)), -20 * math.log10(n), 0.15, "dBc", rel=False)
    e.sh("dsomod spectrum set MEAS chp CENTER 1000 CHBW 1000 SPAN 4000 >/dev/null")
    time.sleep(5)
    r = e.keys("/tmp/dsomod-spec.last")
    check("square, channel power of the fundamental", num(r.get("CHP")), 2 * 2 / math.pi / math.sqrt(2), 0.02, "Vrms")
    e.sh("dsomod spectrum set MODE off MEAS off WIN bh4 AUTOACQ 1 UNIT dBm >/dev/null")


def lines(e, want, tol, name):
    """the spectrum's peak table against {Hz: dB under the first line}"""
    time.sleep(8)
    e.sh("dsomod spectrum do peak")
    time.sleep(3)
    got = {}
    for k, v in e.keys("/tmp/dsomod-spec.last").items():
        m = re.match(r"([\d.]+) (k?)Hz\t(-?[\d.]+) dBV", v)
        if re.match(r"PK\d+$", k) and m:
            got[float(m.group(1)) * (1e3 if m.group(2) else 1)] = float(m.group(3))
    for f, db in want.items():
        near = [(abs(g - f), l) for g, l in got.items() if abs(g - f) < 100]
        check("%s, the line at %g Hz" % (name, f), min(near)[1] if near else None, db, tol, "dBV", rel=False)


def part_generator(e):
    """the D models' generator on CH1 (gen-to): each wave's height, mean, rms
    and frequency, then AM, FM and a burst by hand (W 0x4c..0x5c)"""
    # rms / half the height of the wave (no offset)
    waves = [("SINE", 1 / math.sqrt(2)), ("SQUAre", 1), ("RAMP", 1 / math.sqrt(3)), ("DC", None)]
    setup(e, 1e3, 5e-4, 1, 1500)
    e.signal(gen_to=1)
    e.scpi(":DDS:WAVE:MODE OFF", ":DDS:BURSt:SWITch OFF", ":DDS:DUTY 50", ":DDS:FREQ 1000", ":DDS:AMP 3", ":DDS:OFFSet 0.5", ":DDS:SWITch ON")
    for w, k in waves:
        e.scpi(":DDS:TYPE " + w, ":TRIGger:EDGe:LEVel 0.5")
        time.sleep(3)
        a = [num(x) for x in e.scpi(*(":MEASure:CHANnel1:ITEM? " + i for i in ("VPP", "VAVG", "RMS", "FREQuency")))] + [None] * 4
        check("generator %s, mean (the offset)" % w, a[1], 0.5, 0.05, "V", rel=False)
        if k:
            check("generator %s, height" % w, a[0], 3, 0.03, "V")
            check("generator %s, rms" % w, a[2], math.hypot(0.5, 1.5 * k), 0.02, "V")
            check("generator %s, frequency" % w, a[3], 1e3, 0.01, "Hz")
    e.scpi(":DDS:TYPE SQUAre", ":DDS:DUTY 20")
    time.sleep(3)
    check("generator SQUAre, duty", num((e.scpi(":MEASure:CHANnel1:ITEM? PDUTy") or [None])[-1]), 20, 1, "%", rel=False)

    # modulation, on the spectrum: carrier 10 kHz, 1.5 V high
    e.scpi(":DDS:DUTY 50", ":DDS:TYPE SINE", ":DDS:OFFSet 0", ":DDS:FREQ 10000", ":CHANnel1:SCALe 0.5", ":TRIGger:EDGe:LEVel 0", ":TIMebase:SCALe 0.002",
           ":DDS:MODE:TYPE AM", ":DDS:MODE:WAVE:TYPE SINE", ":DDS:MODE:FREQ 1000", ":DDS:MODE:DEPThordeviation 50", ":DDS:WAVE:MODE ON")
    e.sh("dsomod spectrum set MODE ch1 SCREEN peaks AUTOACQ 0 UNIT dBV CENTER 10000 SPAN 10000 WIN flattop MEAS off THRESH -60 MK1_MODE normal >/dev/null")
    dbv = lambda v: 20 * math.log10(1.5 * v / math.sqrt(2))
    # the depth is taken off the top: 1 - m/2 at rest, m/4 each side
    lines(e, {10000: dbv(0.75), 9000: dbv(0.125), 11000: dbv(0.125)}, 0.15, "AM 50 %")
    e.scpi(":DDS:MODE:TYPE FM", ":DDS:MODE:WAVE:TYPE SINE", ":DDS:MODE:FREQ 1000", ":DDS:MODE:DEPThordeviation 1000")
    # Bessel functions of beta = 1
    lines(e, {10000: dbv(0.7652), 9000: dbv(0.4401), 11000: dbv(0.4401), 8000: dbv(0.1149), 12000: dbv(0.1149)}, 0.25, "FM, deviation 1 kHz")
    e.sh("dsomod spectrum set MODE off SCREEN spectrum MODE off WIN bh4 AUTOACQ 1 UNIT dBm THRESH -80 >/dev/null")

    # the web page's sweep: FM with a triangle, 500 Hz to 5 kHz in 10 ms.
    # One period of it (20 ms) has 2.75 kHz * 20 ms = 55 periods
    e.scpi(":CHANnel2:DISPlay OFF", ":DDS:FREQ 2750", ":DDS:MODE:WAVE:TYPE RAMP", ":DDS:MODE:FREQ 50", ":DDS:MODE:DEPThordeviation 2250")
    time.sleep(4)
    e.sh("dsomod wave /tmp/check.bin >/dev/null")
    v = [int(x) for x in e.sh("od -An -v -td1 -j128 /tmp/check.bin").split()]         # 32 ms at 125 kSa/s
    ups = [i / 125 for i in range(1, len(v)) if v[i - 1] < 0 <= v[i]]                   # ms
    gaps = [b - a for a, b in zip(ups, ups[1:])]
    # (at the turn, 500 T + 450 kHz/s T^2 / 4 = 1 when it falls in the middle: 1.5 ms, less beside it)
    check("sweep: the slowest period", max(gaps, default=0), 1.35, 0.2, "ms", rel=False)
    check("sweep: the fastest period", min(gaps, default=0), 0.2, 0.012, "ms", rel=False)
    check("sweep: periods in one sweep up and down", sum(1 for x in ups if ups[0] <= x < ups[0] + 20), 55, 1.01, rel=False)

    # a burst: single trigger, five periods of 1 kHz by hand
    e.scpi(":DDS:WAVE:MODE OFF", ":DDS:FREQ 1000", ":TIMebase:SCALe 0.001", ":DDS:BURSt:TYPE N_CYCLE", ":DDS:BURSt:CNT 5", ":DDS:BURSt:SRC MANU",
           ":DDS:BURSt:SWITch ON", ":TRIGger:SWEep SINGle", ":TRIGger:EDGe:LEVel 0.5", ":CHANnel2:DISPlay OFF")
    time.sleep(3)
    e.scpi(":DDS:BURSt:TRIGger")
    time.sleep(3)
    e.sh("dsomod wave /tmp/check.bin >/dev/null")
    up, armed = 0, True
    for x in e.sh("od -An -v -td1 -j128 /tmp/check.bin").split():
        if armed and int(x) > 35:               # 25 codes a division, 75 high
            up, armed = up + 1, False
        elif int(x) < -35:
            armed = True
    check("burst of 5 by hand: periods in the record", up, 5, 0, rel=False)
    e.scpi(":DDS:BURSt:SWITch OFF", ":TRIGger:SWEep AUTO", ":RUNning ON", ":TRIGger:EDGe:LEVel 0", ":CHANnel2:DISPlay ON")
    e.signal(gen_to=0)


def part_bode(e):
    """the generator through a 5 kHz RC low-pass; it was modulated before"""
    e.signal(dut_fc_hz=5000)
    e.scpi(":DDS:MODE:TYPE AM", ":DDS:WAVE:MODE ON")
    out = e.sh("dsomod bode run -f 500 -t 50000 -n 5", timeout=400)
    e.signal(dut_fc_hz=0)
    true("bode: the modulation is on again after it", (e.scpi(":DDS:WAVE:MODE?") or [""])[-1] == "ON")
    e.scpi(":DDS:WAVE:MODE OFF")
    pts = [tuple(float(x) for x in m.groups()) for m in re.finditer(r"^([\d.eE+]+)\t(-?[\d.]+)\t(-?[\d.]+)\t", out, re.M)]
    true("bode: points", len(pts) >= 9, "%d" % len(pts))
    if not pts:
        print(out[:800])
    for f, g, p in pts:
        x = f / 5000
        check("bode gain at %g Hz" % f, g, -10 * math.log10(1 + x * x), 0.15, "dB", rel=False)
        check("bode phase at %g Hz" % f, p, -math.degrees(math.atan(x)), 1.5, "deg", rel=False)


def part_fastspec(e):
    """the spectrum in Extended mode (0 to half the rate) and the harmonics
    screen with one channel at 1 GSa/s, above the models' 150 MHz"""
    e.sh("dsomod spectrum set MODE ch1 SCREEN spectrum MEAS off AUTOACQ 0 UNIT Vrms WIN flattop RBW 0 EXT 1 TRACE1 write MK1_MODE normal MK1_TRACE 1 MKR 1 >/dev/null")
    time.sleep(4)
    for mhz in FAST:
        f = mhz * 1e6
        setup(e, f, 5e-8, 0.5, 1500)
        e.scpi(":CHANnel2:DISPlay OFF")
        e.spec("CENTER", 250e6, "SPAN", 500e6, wait=5)
        e.sh("dsomod spectrum do peak")
        time.sleep(2.5)
        r = e.keys("/tmp/dsomod-spec.last")
        mk = r.get("MK1", "").split(",")
        rbw = num(r.get("RBW")) or 0
        check("spectrum marker level, " + label(f, 5e-8, 0.5), num(mk[-1]), 1.5 / math.sqrt(2), 0.01, "Vrms")
        check("spectrum marker frequency, " + label(f, 5e-8, 0.5), num(mk[0]), f, max(0.05 * rbw, 0.0002 * f), "Hz", rel=False)
    e.sh("dsomod spectrum set MODE off WIN bh4 EXT 0 AUTOACQ 1 UNIT dBm >/dev/null")
    for mhz in FAST:
        f = mhz * 1e6
        setup(e, f, 5e-8, 0.5, 1500)
        e.scpi(":CHANnel2:DISPlay OFF")
        r = harm(e, 1)
        check("harmonics f0, " + label(f, 5e-8, 0.5), num(r.get("F0")), f, 0.002, "Hz")
        m = re.search(r"([\d.]+) ([mu]?)Vrms", r.get("LINE0", ""))
        lv = float(m.group(1)) * {"": 1, "m": 1e-3, "u": 1e-6}[m.group(2)] if m else None
        check("harmonics level, " + label(f, 5e-8, 0.5), lv, 1.5 / math.sqrt(2), 0.01, "Vrms")
    e.sh("dsomod harmonics off >/dev/null")
    e.scpi(":CHANnel2:DISPlay ON")


def part_peaks(e):
    """the peak table: a square's lines, 1/n each, at the right places; and
    with phoenix's Zoom on, whose second plot has another time base"""
    for zoom in ("OFF", "ON"):
        setup(e, 1e3, 5e-4, 0.5, 1500, ch2=0.5)
        e.scpi(":TIMebase:WINDow:ENABle " + zoom)
        e.sh("dsomod spectrum set MODE ch2 SCREEN peaks AUTOACQ 0 UNIT dBV CENTER 10000 SPAN 20000 WIN flattop MEAS off THRESH -60 MK1_MODE normal >/dev/null")
        time.sleep(7)
        e.sh("dsomod spectrum do peak")
        time.sleep(3)
        r = e.keys("/tmp/dsomod-spec.last")
        check("peaks, the marker's search, Zoom " + zoom, num(r.get("PEAK_F")), 1e3, 2, "Hz", rel=False)
        for n in range(1, 6):
            f = r.get("PK%d" % n, "").split("\t")
            k = 2 * n - 1
            m = re.match(r"([\d.]+) (k?)Hz", f[0])
            check("peaks, line %d's frequency, Zoom %s" % (n, zoom), float(m.group(1)) * (1e3 if m.group(2) else 1) if m else None, k * 1e3, 5, "Hz", rel=False)
            check("peaks, line %d's height, Zoom %s" % (n, zoom), num(f[2].split()[0]) if len(f) > 2 else None, -20 * math.log10(k), 0.15, "dBc", rel=False)
    e.scpi(":TIMebase:WINDow:ENABle OFF")
    e.sh("dsomod spectrum set MODE off SCREEN spectrum MODE off WIN bh4 AUTOACQ 1 UNIT dBm THRESH -80 >/dev/null")


def part_curve(e):
    """a silicon diode (Is 1e-14 A, n 1, Vt 25.85 mV: the model's) and 1 kohm"""
    e.signal(dut_fc_hz=1000000, dut_diode_ohm=1000)
    e.scpi(":RUNning ON", ":DDS:AMP 3", ":DDS:OFFSet 0", ":CHANnel1:SCALe 0.5", ":CHANnel2:SCALe 0.5")
    e.sh("dsomod curve run -r 1000 -n 1 -o /tmp/check.csv", timeout=180)
    rows = [x.split(",") for x in e.sh("cat /tmp/check.csv").split() if re.match(r"-?[\d.]", x)]
    e.signal(dut_fc_hz=0, dut_diode_ohm=0)
    pts = [(num(v), num(i), h) for v, i, h in rows if len((v, i, h)) == 3]
    true("curve: points", len(pts) > 100, "%d" % len(pts))
    if not pts:
        return
    for h in ("rising", "falling"):
        fwd = [(v, i) for v, i, x in pts if x == h and i > 5e-5]
        true("curve: forward points, " + h, len(fwd) >= 3, "%d" % len(fwd))
        # the voltage the diode has at that current, against the one read: the
        # two channels' steps are 20 mV each at 500 mV/div
        worst = max((abs(v - 0.02585 * math.log(i / 1e-14 + 1)) for v, i in fwd), default=None)
        check("curve: the diode's voltage, worst point, " + h, worst, 0, 0.02, "V", rel=False)
    back = max(abs(i) for v, i, _ in pts if v < 0.3)
    true("curve: no current backwards", back <= 2e-5, "%g A" % back)


def part_segments(e):
    """four triggered records: the signal's extremes and the times"""
    setup(e, 1e3, 5e-4, 0.5, 1500)
    e.sh("dsomod segments run 4", timeout=180)
    rows = [x.split(",") for x in e.sh("cat /tmp/dsomod-seg/index").split() if x.count(",") >= 4]
    check("segments: captured", len(rows), 4, 0, rel=False)
    for r in rows:
        check("segment %s: CH1's height" % r[0], num(r[4]) - num(r[3]), 3.0, 0.02, "V")
    t = [int(r[1]) for r in rows]
    true("segments: one after the other", all(100 < b - a < 20000 for a, b in zip(t, t[1:])), " ".join("%d ms" % (b - a) for a, b in zip(t, t[1:])))
    out = e.sh("dsomod segments jitter 1")
    m = re.search(r"spread: ([\d.]+) samples", out)
    true("segments: the trigger point stays within a sample", bool(m) and float(m.group(1)) <= 1.05, m.group(0) if m else out[:100])


def part_record(e):
    """a record read that ends half way: phoenix goes on, none is in STOP"""
    setup(e, 1e3, 5e-4, 0.5, 1500)
    e.sh("dsomod harmonics off >/dev/null; dsomod spectrum set MODE off >/dev/null")
    e.scpi(":ACQuire:POINts 400000")
    time.sleep(5)
    pid = e.sh("pidof phoenix").strip()
    run = lambda: (e.scpi(":RUNning?") or ["?"])[-1]
    job = "(dsomod wave /dev/null >/dev/null 2>&1 & echo $! > /tmp/check.pid); sleep 4; "
    for name, cmd, wait in (("told to stop", "kill $(cat /tmp/check.pid)", 1), ("killed", "kill -9 $(cat /tmp/check.pid)", 8)):
        e.sh(job + cmd)
        time.sleep(wait)
        true("record read %s: the scope runs" % name, run() == "ON")
    # a setting that changes in the middle: the scope runs on, with it (phoenix
    # alone kept the old sample rate, or crashed)
    def rate(what):
        e.sh("kill $(cat /tmp/check.pid) 2>/dev/null")
        time.sleep(2)
        a = e.scpi(":RUNning?", ":ACQuire:POINts?", ":TIMebase:SCALe?", ":CHANnel2:DISPlay?", ":ACQuire:SRATe?") + [None] * 5
        pts, tb, got, two = num(a[1]), num(a[2]), num(a[4]), str(a[3]) in ("1", "ON")
        want = min(pts / 16 / tb, (2.5e8 if pts > 40000 else 1e9) / (2 if two else 1)) if pts and tb else 0
        true("%s during a record read: the scope runs" % what, a[0] == "ON", "%s points, %s s/div" % (a[1], a[2]))
        check("%s during a record read: the sample rate" % what, got, want, 0.05, "Sa/s")
    for c in (":CHANnel1:SCALe 1", ":TIMebase:SCALe 0.001", ":RUNning ON", ":TIMebase:SCALe 0.01", ":TIMebase:SCALe 0.0001",
              ":CHANnel2:DISPlay OFF", ":CHANnel2:DISPlay ON", ":ACQuire:POINts 4000000", ":ACQuire:POINts 400000"):
        e.sh(job + "dsomod scpi '%s'" % c)
        time.sleep(4)
        rate(c)
    for k in ("tbase+", "tbase-*3", "tbase+*2 wait300 tbase-", "tbase-", "tbase+*3 wait150 tbase-*2", "tbase- wait700 tbase+", "ch1scale+", "ch1scale-", "hpos+*3", "acquire", "utility"):
        e.sh(job)
        e.ctl("key", k)
        time.sleep(4)
        rate("the keys %s" % k)
    e.scpi(":ACQuire:POINts 4000")
    time.sleep(3)
    # normal trigger, a level the signal never reaches, then Stop: no record,
    # and phoenix must say so instead of waiting for one for ever
    e.scpi(":TRIGger:SWEep NORMal", ":TRIGger:EDGe:LEVel 1.9")
    time.sleep(1)
    e.scpi(":RUNning OFF")
    out = e.sh("dsomod wave /dev/null 2>&1; echo rc=$?")
    true("stopped while it waits for a trigger: no record", "rc=1" in out and "no record" in out, out.strip().replace("\n", " ")[:60])
    true("phoenix answers after that", run() == "OFF")
    e.scpi(":TRIGger:SWEep AUTO", ":TRIGger:EDGe:LEVel 0", ":RUNning ON")
    time.sleep(2)
    out = e.sh("dsomod wave /dev/null 2>&1; echo rc=$?")
    true("a whole record after that", "rc=0" in out, out.strip().replace("\n", " ")[:60])
    true("phoenix is the same process", e.sh("pidof phoenix").strip() == pid, pid)


PARTS = [("meas", part_meas), ("fast", part_fast), ("spectrum", part_spectrum), ("fastspec", part_fastspec),
         ("peaks", part_peaks), ("harmonics", part_harmonics), ("square", part_square),
         ("generator", part_generator), ("bode", part_bode), ("curve", part_curve), ("segments", part_segments), ("record", part_record)]


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    e = Emu(sys.argv[1])
    want = sys.argv[2:] or [n for n, _ in PARTS]
    for n, fn in PARTS:
        if n in want:
            print("== " + n)
            e.scpi(":RUNning ON", ":ACQuire:POINts 4000", ":ACQuire:TYPE NORMal", ":DDS:WAVE:MODE OFF", ":DDS:BURSt:SWITch OFF", ":CHANnel1:DISPlay ON", ":CHANnel2:DISPlay ON")
            fn(e)
    print("%d checks, %d wrong%s" % (count, len(bad), ": " + "; ".join(bad) if bad else ""))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
