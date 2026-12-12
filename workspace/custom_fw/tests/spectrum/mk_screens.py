#!/usr/bin/env python3
"""SigMF files with known contents, to look at the EMI and VSA screens:
  python3 -I tests/spectrum/mk_screens.py OUT_DIR
Copy them to the USB stick's root and use Apps > Spectrum > Source > File (FILE=name.sigmf-meta).
Prints what each file holds, to compare with the screen. Needs NumPy."""
import json, os, sys
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import test_vsa as tv


def sigmf(out, name, codes, fs, vpc, note):
    codes = np.clip(np.round(codes), -128, 127).astype(np.int8)
    codes.tofile(os.path.join(out, name + ".sigmf-data"))
    meta = {"global": {"core:datatype": "ri8", "core:sample_rate": fs, "core:num_channels": 1,
                       "core:version": "1.0.0", "core:description": note, "dsomod:volts_per_unit": vpc},
            "captures": [{"core:sample_start": 0}], "annotations": []}
    with open(os.path.join(out, name + ".sigmf-meta"), "w") as f:
        json.dump(meta, f)


def vsa(out):
    """40000 samples at 25 MSa/s, 250 kBd (400 symbols), carrier 2 MHz, alpha 0.35"""
    for fmt, snr in (("bpsk", 25), ("qpsk", 25), ("8psk", 30), ("16qam", 32)):
        codes, _ = tv.make(fmt.upper(), snr_db=snr, peak=100.0, seed=7)
        sigmf(out, "vsa_" + fmt, codes, 25e6, 0.04, "%s 250 kBd at 2 MHz, RRC 0.35, SNR %d dB" % (fmt, snr))
        print("vsa_%-6s 250 kBd, carrier 2 MHz, alpha 0.35, SNR %d dB: EVM about %.2f %%" % (fmt, snr, 100 * 10 ** (-snr / 20)))


def emi(out):
    """band B, 40000 samples at 62.5 MSa/s, 10 mV/div"""
    fs, n, vpc = 62.5e6, 40000, 0.01 / 25
    t = np.arange(n) / fs
    rng = np.random.default_rng(11)
    rms = lambda dbuv: 1e-6 * 10 ** (dbuv / 20)
    cw = [(0.4e6, 62.0), (2.2e6, 50.0), (17.0e6, 64.0)]          # over the average limit, under, over both
    x = sum(rms(d) * np.sqrt(2) * np.cos(2 * np.pi * f * t + p) for (f, d), p in zip(cw, (0.2, 1.1, 2.0)))
    # 8 MHz keyed at 100 kHz, 3 us on: 64 repetitions; 25 MHz keyed at 6.25 kHz: 4 repetitions
    x += rms(66) * np.sqrt(2) * np.cos(2 * np.pi * 8e6 * t) * ((t * 100e3) % 1 < 0.3)
    x += rms(66) * np.sqrt(2) * np.cos(2 * np.pi * 25e6 * t) * ((t * 6.25e3) % 1 < 0.5)
    x += rng.normal(0, 0.15e-3, n)
    sigmf(out, "emi_b", x / vpc, fs, vpc, "band B: CW 0.4/2.2/17 MHz, 8 MHz keyed at 100 kHz, 25 MHz keyed at 6.25 kHz")
    for f, d in cw:
        print("emi_b  CW %.1f MHz %.0f dBuV: peak = QP = average" % (f / 1e6, d))
    print("emi_b  8 MHz, 66 dBuV, 30 %% on at 100 kHz: lines 100 kHz apart, the carrier's at %.1f dBuV" % (66 + 20 * np.log10(0.3)))
    print("emi_b  25 MHz, 66 dBuV, 50 % on at 6.25 kHz: 4 repetitions, so no QP")


if __name__ == "__main__":
    d = sys.argv[1]
    os.makedirs(d, exist_ok=True)
    vsa(d)
    emi(d)
