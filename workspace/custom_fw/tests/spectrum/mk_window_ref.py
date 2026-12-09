#!/usr/bin/env python3
"""mk_window_ref.py - reference figures of merit of the FFT windows used by the
dsomod spectrum analyzer, computed with NumPy/SciPy, for the engine's tests.

Writes reference/windows.json next to this script (or the path given as the
first argument). Run on the host:  python3 -I mk_window_ref.py

Conventions (the same as Harris 1978 and Heinzel et al. 2002):
* periodic ("DFT-even") windows of length N = 4096: scipy.signal.get_window(name, N),
  which is periodic by default (fftbins=True); figures are N-independent to the
  digits given (checked against N = 1024, the largest difference is in "n_check");
* the window is scaled to a peak of 1 before the coherent gain is computed;
* bins = fs / N;
* coherent gain CG = sum(w) / N (amplitude of a bin-centred sine, relative);
* ENBW = N * sum(w^2) / sum(w)^2 bins (Heinzel's NENBW);
* -3 dB width: full width where |W(f)|^2 = 1/2 of the peak (-3.0103 dB), and also at
  exactly -3.000 dB (the level Harris and Heinzel tabulate); -6 dB width at -6.0206 dB
  (half amplitude) and at -6.000 dB;
* scalloping loss: -20 log10 |W(0.5 bin)| / |W(0)| (positive = loss);
* emax: the largest deviation of the amplitude response from 0 dB inside +-0.5 bin
  (Heinzel's emax; differs in sign and size from the scalloping loss for flat tops);
* worst-case processing loss = scalloping loss + 10 log10(ENBW);
* highest side lobe: the largest |W| beyond the first minimum of the main lobe, from a
  128x zero-padded FFT, relative to the peak; first minimum = main-lobe half width;
* fall-off: least-squares slope of the largest side lobe in each octave between bins
  16 and 1024 (dB per octave). A window with a discontinuity at its edge ends at
  -6 dB/oct, a continuous one at -12 (or -18 with a continuous first derivative);
* highest_sidelobe_db_q15: the same with the coefficients rounded to Q15
  (round(w * 32767) / 32767), as a fixed-point engine stores them.

The window coefficients themselves are not written (they are one scipy call each);
the first 16 values of each window for N = 16 are, as a check of an implementation.
"""
import json
import os
import sys

import numpy as np
import scipy
from scipy import signal

N = 4096
N_CHECK = 1024
PAD = 128            # zero padding factor for the side-lobe search

L3 = 10 * np.log10(0.5)      # -3.0103 dB
L6 = 20 * np.log10(0.5)      # -6.0206 dB


def cosine_sum(n, coeffs):
    """periodic sum-of-cosines window: sum_k c_k cos(2 pi k j / n), j = 0..n-1,
    with the signs in coeffs (Heinzel's form, z = 2 pi j / n)"""
    z = 2 * np.pi * np.arange(n) / n
    return sum(c * np.cos(k * z) for k, c in enumerate(coeffs))


# name -> (description, how it is made, parameter dict, function n -> w)
WINDOWS = {
    "rect": ("Rectangular (uniform, boxcar)", "scipy.signal.get_window('boxcar', N)", {},
             lambda n: signal.get_window("boxcar", n)),
    "hann": ("Hann (Hanning, cos^2): 0.5 - 0.5 cos z", "scipy.signal.get_window('hann', N)", {},
             lambda n: signal.get_window("hann", n)),
    "hamming": ("Hamming: 0.54 - 0.46 cos z", "scipy.signal.get_window('hamming', N)", {},
                lambda n: signal.get_window("hamming", n)),
    "blackman": ("Blackman (conventional): 0.42 - 0.5 cos z + 0.08 cos 2z",
                 "scipy.signal.get_window('blackman', N)", {},
                 lambda n: signal.get_window("blackman", n)),
    "bh4": ("Blackman-Harris, minimum 4-term (-92 dB): 0.35875 - 0.48829 cos z + 0.14128 cos 2z "
            "- 0.01168 cos 3z (Harris 1978; Heinzel's BH92; the window of dsp.c and the web page)",
            "scipy.signal.get_window('blackmanharris', N)", {},
            lambda n: signal.get_window("blackmanharris", n)),
    "flattop": ("Flat top, 5-term, coefficients 0.21557895, 0.41663158, 0.277263158, "
                "0.083578947, 0.006947368 (D'Antona and Ferrero 2006; the same as MATLAB's "
                "flattopwin and scipy's 'flattop'; the web page's flat top). Not the SRS or HFT "
                "window: those are under 'variants'",
                "scipy.signal.get_window('flattop', N)", {},
                lambda n: signal.get_window("flattop", n)),
    "kaiser": ("Kaiser(-Bessel), beta = 9.0 (alpha = beta / pi = 2.865 in Harris' and "
               "Heinzel's notation); the default of the engine's tests",
               "scipy.signal.get_window(('kaiser', 9.0), N)", {"beta": 9.0, "alpha": 9.0 / np.pi},
               lambda n: signal.get_window(("kaiser", 9.0), n)),
    "gauss": ("Gaussian, alpha = 2.5 (Harris): w = exp(-0.5 (alpha j' / (N/2))^2), i.e. "
              "sigma = N / (2 alpha) = 0.2 N samples",
              "scipy.signal.get_window(('gaussian', N / 5), N)", {"alpha": 2.5, "sigma_samples": "N/5"},
              lambda n: signal.get_window(("gaussian", n / 5.0), n)),
    "bartlett": ("Bartlett (triangle, Fejer), zero at the ends: 1 - |j - N/2| / (N/2)",
                 "scipy.signal.get_window('bartlett', N)", {},
                 lambda n: signal.get_window("bartlett", n)),
    "nuttall": ("Nuttall 4-term, minimum side lobes ('Nuttall4c' in Heinzel 2002; Nuttall 1981): "
                "0.3635819 - 0.4891775 cos z + 0.1365995 cos 2z - 0.0106411 cos 3z",
                "scipy.signal.get_window('nuttall', N)", {},
                lambda n: signal.get_window("nuttall", n)),
    "tukey": ("Tukey (tapered cosine), alpha = 0.5: the outer alpha/2 of each side is a "
              "half Hann, the middle flat (alpha 0 = rectangular, 1 = Hann)",
              "scipy.signal.get_window(('tukey', 0.5), N)", {"alpha": 0.5},
              lambda n: signal.get_window(("tukey", 0.5), n)),
}
PI = np.pi
VARIANTS = {
    "blackman_exact": ("Exact Blackman: (7938 - 9240 cos z + 1430 cos 2z) / 18608", "cosine sum", {},
                       lambda n: cosine_sum(n, [7938 / 18608, -9240 / 18608, 1430 / 18608])),
    "kaiser_a2": ("Kaiser, alpha = 2.0 (beta = 2 pi = 6.2832), as in Harris' and Heinzel's tables",
                  "scipy.signal.get_window(('kaiser', 2*pi), N)", {"beta": 2 * PI, "alpha": 2.0},
                  lambda n: signal.get_window(("kaiser", 2 * PI), n)),
    "kaiser_a3": ("Kaiser, alpha = 3.0 (beta = 3 pi = 9.4248): Heinzel's 'Kaiser3'",
                  "scipy.signal.get_window(('kaiser', 3*pi), N)", {"beta": 3 * PI, "alpha": 3.0},
                  lambda n: signal.get_window(("kaiser", 3 * PI), n)),
    "kaiser_a4": ("Kaiser, alpha = 4.0 (beta = 4 pi = 12.566): Heinzel's 'Kaiser4'",
                  "scipy.signal.get_window(('kaiser', 4*pi), N)", {"beta": 4 * PI, "alpha": 4.0},
                  lambda n: signal.get_window(("kaiser", 4 * PI), n)),
    "gauss_a3": ("Gaussian, alpha = 3.0 (sigma = N/6)", "scipy.signal.get_window(('gaussian', N/6), N)",
                 {"alpha": 3.0, "sigma_samples": "N/6"},
                 lambda n: signal.get_window(("gaussian", n / 6.0), n)),
    "gauss_a3p5": ("Gaussian, alpha = 3.5 (sigma = N/7)", "scipy.signal.get_window(('gaussian', N/7), N)",
                   {"alpha": 3.5, "sigma_samples": "N/7"},
                   lambda n: signal.get_window(("gaussian", n / 7.0), n)),
    "tukey_0p25": ("Tukey, alpha = 0.25", "scipy.signal.get_window(('tukey', 0.25), N)", {"alpha": 0.25},
                   lambda n: signal.get_window(("tukey", 0.25), n)),
    "tukey_0p75": ("Tukey, alpha = 0.75", "scipy.signal.get_window(('tukey', 0.75), N)", {"alpha": 0.75},
                   lambda n: signal.get_window(("tukey", 0.75), n)),
    "hft95": ("HFT95 flat top (Heinzel 2002, eq. 166): 1 - 1.9383379 cos z + 1.3045202 cos 2z "
              "- 0.4028270 cos 3z + 0.0350665 cos 4z; close to the HP/Agilent 35670A flat top",
              "cosine sum", {},
              lambda n: cosine_sum(n, [1, -1.9383379, 1.3045202, -0.4028270, 0.0350665])),
    "hft90d": ("HFT90D flat top (Heinzel 2002, eq. 170): 1 - 1.942604 cos z + 1.340318 cos 2z "
               "- 0.440811 cos 3z + 0.043097 cos 4z (side lobes fall as f^-3)",
               "cosine sum", {},
               lambda n: cosine_sum(n, [1, -1.942604, 1.340318, -0.440811, 0.043097])),
    "ftsrs": ("Stanford Research SR785 flat top (Heinzel's 'FTSRS', eq. 155): 1 - 1.93 cos z "
              "+ 1.29 cos 2z - 0.388 cos 3z + 0.028 cos 4z",
              "cosine sum", {},
              lambda n: cosine_sum(n, [1, -1.93, 1.29, -0.388, 0.028])),
}

# Published figures. Harris 1978, Table I (Proc. IEEE 66(1), p. 55): highest side lobe dB,
# fall-off dB/oct, coherent gain, ENBW bins, 3.0 dB BW bins, scalloping loss dB,
# worst-case processing loss dB, 6.0 dB BW bins. Heinzel, Ruediger, Schilling 2002, Table 2
# and Table 4: PSLL dB, SLDR (f^-n), NENBW bins, 3 dB BW bins, emax (flatness) dB.
HARRIS = {
    "rect": [-13, -6, 1.00, 1.00, 0.89, 3.92, 3.92, 1.21],
    "bartlett": [-27, -12, 0.50, 1.33, 1.28, 1.82, 3.07, 1.78],
    "hann": [-32, -18, 0.50, 1.50, 1.44, 1.42, 3.18, 2.00],
    "hamming": [-43, -6, 0.54, 1.36, 1.30, 1.78, 3.10, 1.81],
    "blackman": [-58, -18, 0.42, 1.73, 1.68, 1.10, 3.47, 2.35],
    "blackman_exact": [-51, -6, 0.46, 1.57, 1.52, 1.33, 3.29, 2.13],
    "bh4": [-92, -6, 0.36, 2.00, 1.90, 0.83, 3.85, 2.72],
    "gauss": [-42, -6, 0.51, 1.39, 1.33, 1.69, 3.14, 1.86],
    "gauss_a3": [-55, -6, 0.43, 1.64, 1.55, 1.25, 3.40, 2.18],
    "gauss_a3p5": [-69, -6, 0.37, 1.90, 1.79, 0.94, 3.73, 2.52],
    "kaiser_a2": [-46, -6, 0.49, 1.50, 1.43, 1.46, 3.20, 1.99],
    "kaiser_a3": [-69, -6, 0.40, 1.80, 1.71, 1.02, 3.56, 2.39],
    "tukey": [-15, -18, 0.75, 1.22, 1.15, 2.24, 3.11, 1.57],
    "tukey_0p25": [-14, -18, 0.88, 1.10, 1.01, 2.96, 3.39, 1.38],
    "tukey_0p75": [-19, -18, 0.63, 1.36, 1.31, 1.73, 3.07, 1.80],
}
HARRIS_KEYS = ["highest_sidelobe_db", "falloff_db_per_octave", "coherent_gain", "enbw_bins",
               "bw_3db_bins", "scalloping_loss_db", "worst_case_processing_loss_db", "bw_6db_bins"]
HEINZEL = {
    "rect": [-13.3, 1, 1.0000, 0.8845, -3.9224],
    "bartlett": [-26.5, 2, 1.3333, 1.2736, -1.8242],
    "hann": [-31.5, 3, 1.5000, 1.4382, -1.4236],
    "hamming": [-42.7, 1, 1.3628, 1.3008, -1.7514],
    "bh4": [-92.0, 1, 2.0044, 1.8962, -0.8256],
    "nuttall": [-98.1, 1, 1.9761, 1.8687, -0.8506],
    "kaiser_a2": [-45.9, 1, 1.4963, 1.4270, -1.4527],
    "kaiser_a3": [-69.6, 1, 1.7952, 1.7025, -1.0226],
    "kaiser_a4": [-94.4, 1, 2.0533, 1.9417, -0.7877],
    "hft95": [-95.0, 1, 3.8112, 3.7590, +0.0044],
    "hft90d": [-90.2, 3, 3.8832, 3.8320, -0.0039],
    "ftsrs": [-76.6, 3, 3.7702, 3.7274, -0.0156],
}
HEINZEL_KEYS = ["highest_sidelobe_db", "sldr_f_power", "enbw_bins", "bw_3db_bins_at_3p00", "emax_db"]


def amp_db(w, f):
    """|W(f)| / |W(0)| in dB at f bins (array), by direct summation (exact DTFT)"""
    n = len(w)
    j = np.arange(n)
    f = np.atleast_1d(np.asarray(f, dtype=float))
    out = np.empty_like(f)
    w0 = abs(w.sum())
    for i, fi in enumerate(f):
        out[i] = 20 * np.log10(abs(np.dot(w, np.exp(-2j * np.pi * fi * j / n))) / w0)
    return out


def width_at(w, level_db, hi):
    """full width (bins) where the response first falls to level_db; bisection on (0, hi)"""
    lo, h = 0.0, hi
    if amp_db(w, h)[0] > level_db:
        return None
    for _ in range(60):
        m = 0.5 * (lo + h)
        if amp_db(w, m)[0] > level_db:
            lo = m
        else:
            h = m
    return 2 * 0.5 * (lo + h)


def sidelobes(w):
    """(highest side lobe dB, where (bins), first minimum (bins), fall-off dB/oct) from a
    zero-padded FFT"""
    n = len(w)
    m = n * PAD
    W = np.abs(np.fft.rfft(w, m))
    W = W / W[0]
    db = 20 * np.log10(np.maximum(W, 1e-300))
    f = np.arange(len(W)) / PAD
    # first local minimum of the main lobe
    d = np.diff(W)
    # first local minimum after the main lobe has fallen below -10 dB (flat tops ripple
    # upwards near 0 bins, so the first rise is not the end of the main lobe)
    i0 = int(np.argmax((d > 0) & (db[:-1] < -10)))
    k = int(np.argmax(db[i0:])) + i0
    # largest side lobe per octave 16..1024 bins
    oct_f, oct_db = [], []
    lo = 16
    while lo * 2 <= min(1024, n // 2):
        sel = (f >= lo) & (f < 2 * lo)
        oct_f.append(np.log2(lo))
        oct_db.append(db[sel].max())
        lo *= 2
    slope = float(np.polyfit(oct_f, oct_db, 1)[0]) if len(oct_f) >= 2 else None
    return float(db[k]), float(f[k]), float(f[i0]), slope


def figures(w):
    w = np.asarray(w, dtype=float)
    w = w / w.max()
    n = len(w)
    s1, s2 = w.sum(), (w * w).sum()
    cg = s1 / n
    enbw = n * s2 / s1 ** 2
    psl, psl_at, first_min, slope = sidelobes(w)
    hi = max(first_min, 1.0)
    sc = -amp_db(w, 0.5)[0]
    grid = amp_db(w, np.linspace(0, 0.5, 51))
    emax = float(grid[np.argmax(np.abs(grid))])
    wq = np.round(w * 32767) / 32767
    psl_q = sidelobes(wq)[0]
    return {
        "coherent_gain": cg,
        "coherent_gain_db": 20 * np.log10(cg),
        "power_gain": s2 / n,
        "enbw_bins": enbw,
        "enbw_db": 10 * np.log10(enbw),
        "bw_3db_bins": width_at(w, L3, hi),
        "bw_3db_bins_at_3p00": width_at(w, -3.0, hi),
        "bw_6db_bins": width_at(w, L6, hi),
        "bw_6db_bins_at_6p00": width_at(w, -6.0, hi),
        "scalloping_loss_db": sc,
        "emax_db": emax,
        "worst_case_processing_loss_db": sc + 10 * np.log10(enbw),
        "highest_sidelobe_db": psl,
        "highest_sidelobe_at_bins": psl_at,
        "mainlobe_half_width_bins": first_min,
        "falloff_db_per_octave": slope,
        "highest_sidelobe_db_q15": psl_q,
    }


def rounded(d, nd=4):
    out = {}
    for k, v in d.items():
        out[k] = round(float(v), nd) if isinstance(v, (float, np.floating)) else v
    return out


HARRIS_MAP = {"bw_3db_bins": "bw_3db_bins_at_3p00", "bw_6db_bins": "bw_6db_bins_at_6p00"}


def compare(name, fig):
    """computed minus published, for the figures each source lists"""
    res = {}
    fig = dict(fig)
    fig["sldr_f_power"] = (-fig["falloff_db_per_octave"] / 6.0206) if fig["falloff_db_per_octave"] else None
    for src, table, keys, kmap in (("harris1978", HARRIS, HARRIS_KEYS, HARRIS_MAP),
                                   ("heinzel2002", HEINZEL, HEINZEL_KEYS, {})):
        if name not in table:
            continue
        pub = dict(zip(keys, table[name]))
        diff = {}
        for k, v in pub.items():
            c = fig.get(kmap.get(k, k))
            diff[k] = None if c is None else round(float(c) - v, 4)
        res[src] = {"published": pub, "computed_minus_published": diff}
    return res


def entry(name, spec):
    desc, how, params, fn = spec
    fig = figures(fn(N))
    figc = figures(fn(N_CHECK))
    worst = max(abs(fig[k] - figc[k]) for k in ("coherent_gain", "enbw_bins", "bw_3db_bins",
                                                "scalloping_loss_db"))
    e = {"definition": desc, "made_with": how, "parameters": rounded(params, 6)}
    e.update(rounded(fig))
    e["n_check"] = {"n": N_CHECK, "largest_difference_in_cg_enbw_bw3_scallop": float(f"{worst:.2e}")}
    e["w_n16_peak_normalized"] = [round(float(v), 9) for v in (fn(16) / fn(16).max())]
    e.update(compare(name, fig))
    return e


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                                              "reference", "windows.json")
    doc = {
        "generator": "workspace/custom_fw/tests/spectrum/mk_window_ref.py",
        "numpy": np.__version__,
        "scipy": scipy.__version__,
        "n": N,
        "conventions": " ".join(("Conventions" + __doc__.split("Conventions", 1)[1]
                                 .split("The window coefficients")[0]).split()),
        "formulas": {
            "rbw_hz": "ENBW_bins * fs / N  (the noise-equivalent RBW of an FFT analyzer)",
            "bin_spacing_hz": "fs / N_fft (zero padding makes it smaller without changing the RBW)",
            "sine_amplitude_from_bin": "A_peak = 2 |X[k]| / (N * CG) for a sine centred on bin k "
                                       "(one-sided; X the FFT of the windowed record, w peak 1)",
            "power_spectrum_vrms2": "PS[k] = 2 |X[k]|^2 / S1^2, S1 = sum(w)  (Heinzel eq. 23)",
            "power_spectral_density_v2_per_hz": "PSD[k] = 2 |X[k]|^2 / (fs * S2), S2 = sum(w^2)  (Heinzel eq. 24)",
            "noise_bandwidth_hz": "ENBW_Hz = fs * S2 / S1^2",
        },
        "sources": {
            "harris1978": "F. J. Harris, 'On the use of windows for harmonic analysis with the discrete "
                          "Fourier transform', Proc. IEEE 66(1), 1978, Table I (p. 55). Values read from a "
                          "scan; its 'exact Blackman' line (-51 dB) is a known misprint: the exact Blackman "
                          "window's highest side lobe is about -68 dB (see computed value)",
            "heinzel2002": "G. Heinzel, A. Ruediger, R. Schilling, 'Spectrum and spectral density estimation "
                           "by the Discrete Fourier transform (DFT), including a comprehensive list of window "
                           "functions and some new flat-top windows', Max-Planck-Institut fuer "
                           "Gravitationsphysik, 2002, Tables 2 and 4. https://pure.mpg.de/rest/items/"
                           "item_152164_1/component/file_152163/content",
        },
        "windows": {k: entry(k, v) for k, v in WINDOWS.items()},
        "variants": {k: entry(k, v) for k, v in VARIANTS.items()},
    }
    os.makedirs(os.path.dirname(out), exist_ok=True)
    with open(out, "w") as fh:
        json.dump(doc, fh, indent=1)
        fh.write("\n")
    # short table on stdout
    print(f"{'window':16s} {'CG':>6s} {'ENBW':>7s} {'3dB':>7s} {'6dB':>7s} {'scal':>7s} {'PSLL':>7s} "
          f"{'falloff':>7s} {'PSLLq15':>7s}")
    for grp in ("windows", "variants"):
        for k, e in doc[grp].items():
            print(f"{k:16s} {e['coherent_gain']:6.4f} {e['enbw_bins']:7.4f} {e['bw_3db_bins']:7.4f} "
                  f"{e['bw_6db_bins']:7.4f} {e['scalloping_loss_db']:7.4f} {e['highest_sidelobe_db']:7.2f} "
                  f"{(e['falloff_db_per_octave'] or 0):7.2f} {e['highest_sidelobe_db_q15']:7.2f}")
    print("wrote", out)


if __name__ == "__main__":
    main()
