#!/usr/bin/env python3
"""Synthetic test signals for dsomod's spectrum analyzer (the list in the
spectrum spec's section 28), with the facts a test needs to check an answer.

Every fixture returns (x, info): x in volts (float64), info a dict with at
least "fs" and what the signal is made of. adc() turns volts into the
scope's 8-bit codes (25 codes per division, 8 divisions on screen, the
converter's -128..127 range); arb() makes an AWG table for the emulator
tests (emu/suniv/tests/spectrum.py).

Nothing here is measured data: these are the references the engine is
tested against (tests/spectrum/test_engine.py).
"""
import numpy as np

CODES_PER_DIV = 25


def _t(n, fs, clock_ppm=0.0):
    return np.arange(n) / (fs * (1 + clock_ppm * 1e-6))


def adc(x, vdiv, offset_v=0.0, bits=8, interleave=None, rng=None, dither=0.0):
    """volts -> integer codes as the scope's ADC would give them: the code
    is (x + offset) / (vdiv / 25), rounded, clipped to the converter's
    range. interleave = (gain_err, offset_codes): every other sample has
    its gain off by gain_err (fraction) and offset_codes added (a 2-way
    time-interleaved ADC's mismatch)."""
    c = (np.asarray(x) + offset_v) / (vdiv / CODES_PER_DIV)
    if interleave:
        g, o = interleave
        c = c.copy()
        c[1::2] = c[1::2] * (1 + g) + o
    if dither and rng is not None:
        c = c + rng.uniform(-0.5, 0.5, len(c)) * dither
    lo, hi = -(1 << (bits - 1)), (1 << (bits - 1)) - 1
    return np.clip(np.round(c), lo, hi).astype(np.int16)


def single_sine(n=8192, fs=1e6, f=123.4e3, a=1.0, phase=0.3):
    t = _t(n, fs)
    return a * np.cos(2 * np.pi * f * t + phase), dict(fs=fs, tones=[(f, a)])


def multi_sine(n=8192, fs=1e6, tones=((50e3, 1.0), (150e3, 0.3), (310e3, 0.05)), seed=1):
    t = _t(n, fs)
    ph = np.random.default_rng(seed).uniform(0, 2 * np.pi, len(tones))
    x = sum(a * np.cos(2 * np.pi * f * t + p) for (f, a), p in zip(tones, ph))
    return x, dict(fs=fs, tones=list(tones))


def close_tones(n=16384, fs=1e6, f=200e3, sep_bins=3.0, a2_db=-40.0):
    """two tones sep_bins bins (of an n-point FFT) apart, the second a2_db
    below: the window decides whether both are seen"""
    f2 = f + sep_bins * fs / n
    a2 = 10 ** (a2_db / 20)
    t = _t(n, fs)
    return np.cos(2 * np.pi * f * t) + a2 * np.cos(2 * np.pi * f2 * t + 1.0), dict(fs=fs, tones=[(f, 1.0), (f2, a2)])


def square(n=16384, fs=1e6, f=10e3, a=1.0, nharm=None):
    """a square wave as its Fourier series (odd harmonics 4a / (pi k)), up
    to Nyquist (so nothing aliases): exact harmonic levels"""
    t = _t(n, fs)
    x = np.zeros(n)
    k = 1
    tones = []
    while k * f < fs / 2 and (nharm is None or k <= nharm):
        ak = 4 * a / (np.pi * k)
        x += ak * np.sin(2 * np.pi * k * f * t)
        tones.append((k * f, ak))
        k += 2
    return x, dict(fs=fs, tones=tones, f0=f)


def chirp(n=16384, fs=1e6, f0=50e3, f1=250e3, a=1.0):
    t = _t(n, fs)
    T = n / fs
    ph = 2 * np.pi * (f0 * t + (f1 - f0) / (2 * T) * t * t)
    return a * np.cos(ph), dict(fs=fs, band=(f0, f1))


def am(n=16384, fs=1e6, fc=200e3, fm=5e3, m=0.5, a=1.0):
    t = _t(n, fs)
    x = a * (1 + m * np.cos(2 * np.pi * fm * t)) * np.cos(2 * np.pi * fc * t)
    return x, dict(fs=fs, fc=fc, fm=fm, m=m, tones=[(fc, a), (fc - fm, a * m / 2), (fc + fm, a * m / 2)])


def fm(n=16384, fs=1e6, fc=200e3, fm_=5e3, beta=2.4048, a=1.0):
    """beta = 2.4048: the carrier's first Bessel null (J0 = 0)"""
    t = _t(n, fs)
    x = a * np.cos(2 * np.pi * fc * t + beta * np.sin(2 * np.pi * fm_ * t))
    return x, dict(fs=fs, fc=fc, fm=fm_, beta=beta)


def fsk(n=16384, fs=1e6, f_mark=180e3, f_space=220e3, baud=2e3, seed=2, a=1.0):
    bits = np.random.default_rng(seed).integers(0, 2, int(np.ceil(n / fs * baud)) + 1)
    t = _t(n, fs)
    sym = (t * baud).astype(int)
    f = np.where(bits[sym] == 1, f_mark, f_space)
    ph = 2 * np.pi * np.cumsum(f) / fs
    return a * np.cos(ph), dict(fs=fs, tones=[(f_mark, a), (f_space, a)], baud=baud, bits=bits)


def qpsk(n=16384, fs=1e6, fc=200e3, baud=10e3, seed=3, a=1.0):
    """rectangular pulses: the spectrum is a sinc^2 around fc with nulls
    at fc +- k baud"""
    rng = np.random.default_rng(seed)
    ns = int(np.ceil(n / fs * baud)) + 1
    sym = (2 * rng.integers(0, 2, ns) - 1) + 1j * (2 * rng.integers(0, 2, ns) - 1)
    t = _t(n, fs)
    s = sym[(t * baud).astype(int)] / np.sqrt(2)
    x = a * np.real(s * np.exp(2j * np.pi * fc * t))
    return x, dict(fs=fs, fc=fc, baud=baud, symbols=sym)


def noise(n=16384, fs=1e6, sigma=0.1, seed=4):
    """white Gaussian noise: the one-sided density is sigma^2 / (fs / 2)"""
    x = np.random.default_rng(seed).normal(0, sigma, n)
    return x, dict(fs=fs, sigma=sigma, psd=sigma ** 2 / (fs / 2))


def band_noise(n=65536, fs=1e6, f_lo=100e3, f_hi=200e3, sigma=0.1, seed=5):
    """noise with a brick-wall band (made in the frequency domain): the
    occupied bandwidth is f_hi - f_lo"""
    rng = np.random.default_rng(seed)
    X = np.fft.rfft(rng.normal(0, 1, n))
    f = np.fft.rfftfreq(n, 1 / fs)
    X[(f < f_lo) | (f > f_hi)] = 0
    x = np.fft.irfft(X, n)
    x *= sigma / np.std(x)
    return x, dict(fs=fs, band=(f_lo, f_hi), sigma=sigma)


def strong_weak(n=16384, fs=1e6, f1=100e3, f2=260e3, weak_db=-70.0, a=1.0):
    t = _t(n, fs)
    a2 = a * 10 ** (weak_db / 20)
    return a * np.cos(2 * np.pi * f1 * t) + a2 * np.cos(2 * np.pi * f2 * t), dict(fs=fs, tones=[(f1, a), (f2, a2)])


def burst(n=16384, fs=1e6, fc=200e3, t_on=2e-3, period=5e-3, start=1e-3, a=1.0):
    """an RF pulse train: on for t_on every period, from start"""
    t = _t(n, fs)
    gate = ((t - start) % period < t_on) & (t >= start)
    return a * gate * np.cos(2 * np.pi * fc * t), dict(fs=fs, fc=fc, t_on=t_on, period=period, start=start, gate=gate)


def hopping(n=32768, fs=1e6, freqs=(100e3, 250e3, 150e3, 300e3), dwell=None, a=1.0):
    dwell = dwell or n // len(freqs)
    f = np.repeat(np.asarray(freqs, float), dwell)[:n]
    if len(f) < n:
        f = np.concatenate([f, np.full(n - len(f), freqs[-1])])
    ph = 2 * np.pi * np.cumsum(f) / fs
    return a * np.cos(ph), dict(fs=fs, freqs=list(freqs), dwell=dwell)


def alias_tone(n=8192, fs=1e9, f_true=700e6, a=1.0):
    """a tone above Nyquist, sampled at fs: it shows at |f_true - k fs|"""
    t = _t(n, fs)
    fa = abs(f_true - round(f_true / fs) * fs)
    return a * np.cos(2 * np.pi * f_true * t), dict(fs=fs, f_true=f_true, f_seen=fa)


def clipped(n=8192, fs=1e6, f=50e3, overdrive=1.6, vdiv=0.1):
    """a sine overdriving the 8-bit range: adc() clips it"""
    full = 127 * vdiv / CODES_PER_DIV
    t = _t(n, fs)
    return overdrive * full * np.cos(2 * np.pi * f * t), dict(fs=fs, f=f, vdiv=vdiv, overdrive=overdrive)


def interleave_errors(n=8192, fs=1e9, f=110e6, a=1.0, gain_err=0.02, offset_codes=1.0):
    """use with adc(..., interleave=(gain_err, offset_codes)): a 2-way
    mismatch makes an image at fs/2 - f and a tone at fs/2"""
    t = _t(n, fs)
    return a * np.cos(2 * np.pi * f * t), dict(fs=fs, f=f, image=fs / 2 - f, gain_err=gain_err,
                                                 offset_codes=offset_codes)


def clock_error(n=65536, fs=1e6, f=100e3, ppm=50.0, a=1.0):
    """the sampler runs ppm fast: a true f reads f / (1 + ppm 1e-6) when
    the nominal fs is assumed"""
    t = _t(n, fs, clock_ppm=ppm)
    return a * np.cos(2 * np.pi * f * t), dict(fs=fs, f=f, ppm=ppm, f_seen=f / (1 + ppm * 1e-6))


def tilt(n=16384, fs=1e6, freqs=(50e3, 100e3, 200e3, 400e3), slope_db_per_oct=-3.0, a=1.0):
    """tones whose level falls slope dB per octave: a frequency-dependent
    attenuation (a cable, the scope's front end) to calibrate out"""
    t = _t(n, fs)
    tones = []
    x = np.zeros(n)
    for f in freqs:
        g = 10 ** (slope_db_per_oct * np.log2(f / freqs[0]) / 20)
        x += a * g * np.cos(2 * np.pi * f * t + f * 1e-5)
        tones.append((f, a * g))
    return x, dict(fs=fs, tones=tones, slope=slope_db_per_oct)


def filter_response(fs=1e6, f0=100e3, q=5.0, freqs=None):
    """a second-order band-pass's magnitude at freqs: what a tracking
    generator sweep through it should find"""
    freqs = np.asarray(freqs if freqs is not None else np.geomspace(10e3, 450e3, 40))
    s = 1j * freqs / f0
    h = (s / q) / (s * s + s / q + 1)
    return freqs, np.abs(h), dict(fs=fs, f0=f0, q=q, bw3=f0 / q)


def imd(n=16384, fs=1e6, f1=100e3, f2=110e3, a=0.5, a3=0.05, a2=0.02):
    """two tones through y = x + a2 x^2 + a3 x^3: IM3 at 2f1 - f2 and
    2f2 - f1 with amplitude 3/4 a3 a^3, IM2 at f2 - f1 and f1 + f2 with
    a2 a^2"""
    t = _t(n, fs)
    x = a * np.cos(2 * np.pi * f1 * t) + a * np.cos(2 * np.pi * f2 * t + 0.7)
    y = x + a2 * x ** 2 + a3 * x ** 3
    im3 = 0.75 * a3 * a ** 3
    im2 = a2 * a * a
    # the tones themselves grow by the cubic term: a + a3 (3/4 a^3 + 3/2 a^3)
    tone = a + a3 * (0.75 + 1.5) * a ** 3
    return y, dict(fs=fs, f1=f1, f2=f2, im3=im3, im2=im2, tone=tone)


def phase_noise_tone(n=65536, fs=1e6, fc=100e3, a=1.0, noise_psd=1e-9, seed=6):
    """a carrier plus white additive noise of one-sided density noise_psd
    (V^2/Hz): L(f) = noise_psd / (a^2 / 2), half of it AM and half PM"""
    rng = np.random.default_rng(seed)
    sigma = np.sqrt(noise_psd * fs / 2)
    t = _t(n, fs)
    return a * np.cos(2 * np.pi * fc * t) + rng.normal(0, sigma, n), dict(
        fs=fs, fc=fc, L=10 * np.log10(noise_psd / (a * a / 2)))


ALL = {
    "single_sine": single_sine, "multi_sine": multi_sine, "close_tones": close_tones, "square": square,
    "chirp": chirp, "am": am, "fm": fm, "fsk": fsk, "qpsk": qpsk, "noise": noise, "band_noise": band_noise,
    "strong_weak": strong_weak, "burst": burst, "hopping": hopping, "alias_tone": alias_tone,
    "clipped": clipped, "interleave_errors": interleave_errors, "clock_error": clock_error, "tilt": tilt,
    "imd": imd, "phase_noise_tone": phase_noise_tone,
}


def arb(x, points=4096):
    """an AWG table (-1..1, `points` long) of one period of x's first
    `points` samples, for the generator's ARB slots"""
    y = np.asarray(x[:points], float)
    m = np.max(np.abs(y)) or 1.0
    return y / m
