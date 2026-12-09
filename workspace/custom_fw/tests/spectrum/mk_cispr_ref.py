#!/usr/bin/env python3
"""mk_cispr_ref.py - CISPR 16-1-1 measuring-receiver parameters for the dsomod spectrum
analyzer's experimental EMI detectors, and the pulse response of a simple quasi-peak
model built from them, as test references.

Writes reference/cispr.json next to this script (or the path given as the first
argument). Run on the host:  python3 -I mk_cispr_ref.py

The standard itself (IEC CISPR 16-1-1) is not freely available, and its text was not
read for this file. The band table comes from the public sources named per value in
the JSON ("sources"); values that only one or no fetched source confirms are marked.
dsomod's EMI mode is experimental pre-compliance, not a CISPR 16-1-1 receiver.

The quasi-peak model (section "qp_model" of the JSON):
* IF filter: Gaussian with the band's 6 dB bandwidth B6, amplitude response
  exp(-ln2 (2 f / B6)^2); its impulse bandwidth is B_imp = 1.0645 B6. An impulse of
  area A (V s) gives an envelope 2 A B_imp exp(-pi (B_imp t)^2); a sine of V rms gives
  sqrt(2) V.
* Detector: a diode charging C through Rc, C discharged through Rd. Rd C = discharge
  time constant; (Rc || Rd) C = charge time constant (both as the standard defines
  them: 63 % rise with a sine applied, fall to 37 % after it is removed).
* Meter: critically damped, H(s) = 1 / (1 + s T_m)^2, T_m the mechanical time constant.
* Calibrated so that a steady sine of V rms reads V rms. A pulse train reads the
  largest meter output in its steady state; an isolated pulse the largest after it.
This is what an implementation on FFT/DDC envelopes would do; its pulse response is
the check that the time constants are applied right.
"""
import json
import math
import os
import sys

import numpy as np
import scipy
from scipy import signal

SRC = {
    "spike": "Signal Hound, Spike software user manual, EMC pre-compliance / quasi-peak "
             "detector section: https://signalhound.com/sigdownloads/Spike/docs/html/index.html "
             "(charge 45/1/1 ms and discharge 500/160/550 ms for 9-150 kHz / 150 kHz-30 MHz / "
             "30 MHz-1 GHz; 'critically damped meter with a time constant of 160 ms' for "
             "9 kHz-30 MHz and 550 ms for 30 MHz-1 GHz; 'conforms to the CISPR 16.1 and ANSI "
             "C63.2 standards')",
    "wikipedia": "Wikipedia, 'Quasi-peak detector': https://en.wikipedia.org/wiki/Quasi-peak_detector "
                 "(0.15-30 MHz: attack 1 ms, decay 160 ms, IF 9 kHz; 30-1000 MHz: attack 1 ms, "
                 "decay 550 ms, IF 120 kHz; marked 'citation needed' there)",
    "rs_fpc": "Rohde & Schwarz FPC user manual 1178.4130.02 v13, receiver application: CISPR "
              "bandwidth auto: < 150 kHz 200 Hz, 150 kHz-30 MHz 9 kHz, 30 MHz-1 GHz 120 kHz, "
              "> 1 GHz 1 MHz (6 dB bandwidths): https://scdn.rohde-schwarz.com/ur/pws/dl_downloads/"
              "pdm/cl_manuals/user_manual/1178_4130_01/FPC_UserManual_en_13.pdf",
    "datasheets": "Rigol RSA3000/RSA5000 and Siglent SSA3000X Plus data sheets: EMI filters "
                  "200 Hz, 9 kHz, 120 kHz, 1 MHz (-6 dB), CISPR 16-1-1 detectors (quasi-peak, "
                  "CISPR average, RMS average). https://www.rigol.com/dam/global/downloads/brochures/"
                  "en/data-sheet/spectrum-analyzers/RSA5000_DataSheet_EN.pdf, "
                  "https://siglentna.com/download/15114/",
    "recalled": "CISPR 16-1-1 values as commonly quoted, not confirmed from a source fetched for "
                "this file: check against the standard before relying on them",
    "cal_pulse_note": "Calibration pulses (recalled): an impulse train of the given area (EMF) at the "
                      "given rate reads the same as an unmodulated sine of 66 dB(uV) EMF. 60 dB(uV) is "
                      "also seen quoted for bands B and C/D; the Gaussian-filter model below reads "
                      "66.3 and 65.9 dB(uV) for those pulses (and 66.0 in band A), which fits 66 and not "
                      "60. Check against the standard.",
}

BANDS = [
    {"band": "A", "f_lo_hz": 9e3, "f_hi_hz": 150e3, "rbw_6db_hz": 200.0,
     "qp_charge_ms": 45.0, "qp_discharge_ms": 500.0, "qp_meter_ms": 160.0,
     "cal_pulse_area_vs": 13.5e-6, "cal_pulse_rep_hz": 25.0, "cal_sine_dbuv": 66.0,
     "sources": {"range": "rs_fpc", "rbw_6db_hz": "rs_fpc, datasheets",
                 "qp_charge_ms": "spike", "qp_discharge_ms": "spike", "qp_meter_ms": "spike",
                 "cal_pulse": "recalled, see cal_pulse_note"}},
    {"band": "B", "f_lo_hz": 150e3, "f_hi_hz": 30e6, "rbw_6db_hz": 9e3,
     "qp_charge_ms": 1.0, "qp_discharge_ms": 160.0, "qp_meter_ms": 160.0,
     "cal_pulse_area_vs": 0.316e-6, "cal_pulse_rep_hz": 100.0, "cal_sine_dbuv": 66.0,
     "sources": {"range": "rs_fpc, wikipedia", "rbw_6db_hz": "rs_fpc, datasheets, wikipedia",
                 "qp_charge_ms": "spike, wikipedia", "qp_discharge_ms": "spike, wikipedia",
                 "qp_meter_ms": "spike", "cal_pulse": "recalled, see cal_pulse_note"}},
    {"band": "C/D", "f_lo_hz": 30e6, "f_hi_hz": 1000e6, "rbw_6db_hz": 120e3,
     "qp_charge_ms": 1.0, "qp_discharge_ms": 550.0, "qp_meter_ms": 100.0,
     "cal_pulse_area_vs": 0.044e-6, "cal_pulse_rep_hz": 100.0, "cal_sine_dbuv": 66.0,
     "sources": {"range": "rs_fpc, wikipedia (band C 30-300 MHz, band D 300-1000 MHz: recalled)",
                 "rbw_6db_hz": "rs_fpc, datasheets, wikipedia",
                 "qp_charge_ms": "spike, wikipedia", "qp_discharge_ms": "spike, wikipedia",
                 "qp_meter_ms": "recalled: 100 ms. Spike's manual says 550 ms for 30 MHz-1 GHz "
                                "(the discharge value); the pulse-response check below fits "
                                "100 ms and not 550 ms",
                 "cal_pulse": "recalled, see cal_pulse_note"}},
    {"band": "E", "f_lo_hz": 1e9, "f_hi_hz": 18e9, "rbw_6db_hz": 1e6,
     "qp_charge_ms": None, "qp_discharge_ms": None, "qp_meter_ms": None,
     "sources": {"range": "rs_fpc (> 1 GHz)", "rbw_6db_hz": "rs_fpc, datasheets",
                 "qp": "no quasi-peak above 1 GHz (peak, CISPR average and RMS average only): recalled"}},
]

# CISPR 16-1-1 pulse response of quasi-peak receivers, dB relative to the reference
# repetition rate (recalled, not checked against the standard: see SRC["recalled"]).
PULSE_RESPONSE_RECALLED = {
    "A": {"100": -4.0, "60": -3.0, "25": 0.0, "10": 4.0, "5": 7.5, "2": 13.0, "1": 17.0, "isolated": 19.0},
    "B": {"1000": -4.5, "100": 0.0, "20": 6.5, "10": 10.0, "2": 20.5, "1": 22.5, "isolated": 23.5},
    "C/D": {"1000": -8.0, "100": 0.0, "20": 9.0, "10": 14.0, "2": 26.0, "1": 28.5, "isolated": 31.5},
}
TOLERANCE_DB = "about +-1 dB at the reference rate and +-1.5 to +-2 dB elsewhere (recalled)"


def qp_reading(band, area, rep_hz, meter_ms=None):
    """QP model reading (V rms equivalent) of a train of impulses of `area` V s at rep_hz
    (rep_hz None = one isolated pulse), or of a steady sine when area is a ('sine', Vrms)"""
    b6 = band["rbw_6db_hz"]
    bimp = b6 * math.sqrt(math.pi) / (2 * math.sqrt(math.log(2)))
    tc = band["qp_charge_ms"] * 1e-3
    td = band["qp_discharge_ms"] * 1e-3
    tm = (meter_ms if meter_ms is not None else band["qp_meter_ms"]) * 1e-3
    t1 = 1.0 / (1.0 / tc - 1.0 / td)          # Rc C
    gain = (t1 + td) / td                     # (Rc + Rd) / Rd: CW calibration
    # steady sine: detector settles at e Rd/(Rc+Rd), the meter passes DC
    if isinstance(area, tuple):
        return area[1]
    # time grid for the meter: coarse; the detector is integrated finely around each pulse
    dtc = min(tc, tm) / 40.0
    t_end = (6 * max(td, tm) + 3.0 / rep_hz) if rep_hz else (4 * max(td, tm) + 0.1)
    n = int(t_end / dtc) + 1
    v = np.zeros(n)
    w = 4.0 / bimp                            # pulse envelope half width considered
    dtf = 1.0 / (bimp * 60.0)
    nf = int(2 * w / dtf) + 1
    tf = -w + dtf * np.arange(nf)
    env = 2 * area * bimp * np.exp(-math.pi * (bimp * tf) ** 2)
    pulses = np.arange(0.05, t_end - 0.01, 1.0 / rep_hz) if rep_hz else np.array([0.05])
    V, t_last, k = 0.0, 0.0, 0
    decay_f = math.exp(-dtf / td)
    for tp in pulses:
        # coarse samples before this pulse window: analytic decay
        t0 = tp - w
        while k < n and k * dtc < t0:
            v[k] = V * math.exp(-(k * dtc - t_last) / td)
            k += 1
        V *= math.exp(-(t0 - t_last) / td)
        t_last = t0
        for e in env:                          # fine integration through the pulse
            if e > V:
                V += (e - V) * (1 - math.exp(-dtf / t1))
            V *= decay_f
        t_last = t0 + nf * dtf
    while k < n:
        v[k] = V * math.exp(-(k * dtc - t_last) / td)
        k += 1
    # critically damped meter: two first-order sections with time constant tm
    a = math.exp(-dtc / tm)
    y = signal.lfilter([1 - a], [1, -a], v)
    y = signal.lfilter([1 - a], [1, -a], y)
    if rep_hz:
        last = y[int((t_end - 2.0 / rep_hz) / dtc):]
        peak = last.max()
    else:
        peak = y.max()
    return peak * gain / math.sqrt(2)


def dbuv(v):
    return 20 * math.log10(v / 1e-6)


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                                              "reference", "cispr.json")
    model = {}
    for band in BANDS[:3]:
        name = band["band"]
        ref_rep = band["cal_pulse_rep_hz"]
        area = band["cal_pulse_area_vs"]
        r_ref = qp_reading(band, area, ref_rep)
        rel = {}
        for key in PULSE_RESPONSE_RECALLED[name]:
            rep = None if key == "isolated" else float(key)
            r = qp_reading(band, area, rep)
            rel[key] = round(-20 * math.log10(r / r_ref), 2)   # equivalent level: + = pulse must rise
        alt = None
        if name == "C/D":
            # the same with the 550 ms meter constant some sources give
            band550 = dict(band)
            r550 = qp_reading(band550, area, ref_rep, meter_ms=550.0)
            alt = {}
            for key in PULSE_RESPONSE_RECALLED[name]:
                rep = None if key == "isolated" else float(key)
                alt[key] = round(-20 * math.log10(qp_reading(band550, area, rep, meter_ms=550.0) / r550), 2)
        model[name] = {
            "impulse_bandwidth_hz": round(band["rbw_6db_hz"] * math.sqrt(math.pi) / (2 * math.sqrt(math.log(2))), 1),
            "calibration_pulse_reading_dbuv": round(dbuv(r_ref), 2),
            "calibration_sine_dbuv": band["cal_sine_dbuv"],
            "calibration_error_db": round(dbuv(r_ref) - band["cal_sine_dbuv"], 2),
            "relative_pulse_response_db_model": rel,
            "relative_pulse_response_db_recalled_standard": PULSE_RESPONSE_RECALLED[name],
            "model_minus_recalled_db": {k: round(rel[k] - v, 2) for k, v in PULSE_RESPONSE_RECALLED[name].items()},
        }
        if alt:
            model[name]["relative_pulse_response_db_model_meter_550ms"] = alt
    doc = {
        "generator": "workspace/custom_fw/tests/spectrum/mk_cispr_ref.py",
        "numpy": np.__version__,
        "scipy": scipy.__version__,
        "note": "Experimental pre-compliance reference only. The standard's text was not read; "
                "see 'sources' for where each value comes from. Not for certification.",
        "sources": SRC,
        "bands": BANDS,
        "detectors": {
            "peak": "largest envelope value in the dwell time",
            "quasi_peak": "charge/discharge detector + critically damped meter (qp_model)",
            "cispr_average": "linear (voltage) average of the envelope, read through a meter with the "
                             "band's meter time constant (160 ms A/B, 100 ms C/D): recalled",
            "rms_average": "RMS-average detector of CISPR 16-1-1 (rms then a meter): named in the Rigol "
                           "data sheet; its corner frequencies were not checked and are not given here",
        },
        "pulse_response_definition": "relative equivalent level in dB: how much the pulse amplitude "
                                     "must change, at each repetition rate, to give the same reading "
                                     "as at the reference rate (25 Hz band A, 100 Hz bands B, C/D); "
                                     "the form of the standard's pulse-response table",
        "pulse_response_tolerance": TOLERANCE_DB,
        "qp_model": {"description": __doc__.split("The quasi-peak model", 1)[1].split("This is what")[0].strip(),
                     "bands": model},
    }
    os.makedirs(os.path.dirname(out), exist_ok=True)
    with open(out, "w") as fh:
        json.dump(doc, fh, indent=1)
        fh.write("\n")
    for name, m in model.items():
        print(name, "cal error", m["calibration_error_db"], "dB")
        print("   model   ", m["relative_pulse_response_db_model"])
        print("   recalled", m["relative_pulse_response_db_recalled_standard"])
        if "relative_pulse_response_db_model_meter_550ms" in m:
            print("   meter550", m["relative_pulse_response_db_model_meter_550ms"])
    print("wrote", out)


if __name__ == "__main__":
    main()
