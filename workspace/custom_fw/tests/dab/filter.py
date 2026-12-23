#!/usr/bin/env python3
"""filter.py: where the six numbers of ddcb.h's filter come from, and what it does.

The filter is a sum of cosines over 2.8 pairs' worth of samples. Least squares
over the frequency: 1 in the block (up to 0.31 of the pair rate), 0 where
something falls onto it, 300 times as strict from the second pair rate on (the
FM stations are there) as at the first one. Needs numpy.
"""
import numpy as np

LEN, TERMS, EDGE = 2.8, 5, 0.31


def basis(t):
    return np.array([np.cos(2 * np.pi * k * t / LEN) for k in range(TERMS + 1)])


def design(far=300.0, flat=0.02):
    t = (np.arange(-LEN / 2 * 100, LEN / 2 * 100) + 0.5) / 100
    b = basis(t)
    resp = lambda f: b @ np.cos(2 * np.pi * np.outer(t, f)) / 100
    r = resp(np.linspace(0, EDGE, 40))
    a, y = flat * r @ r.T / 40, flat * r.sum(1) / 40
    for k in range(1, 11):
        r = resp(np.linspace(k - EDGE, k + EDGE, 60))
        a += (1.0 if k == 1 else far) * r @ r.T / 60
    c = np.linalg.solve(a, y)
    return c / abs(c).max()


def show(c, dec):
    n = np.arange(int(round(LEN * dec)))
    h = c @ basis((n - (len(n) - 1) / 2) / dec)
    h = np.round(h / abs(h).max() * 32767)
    f = np.linspace(0, dec / 2, 8000)
    db = 20 * np.log10(abs(np.exp(-2j * np.pi * np.outer(f / dec, n)) @ h) / h.sum() + 1e-9)
    down = ["%d: %.0f" % (k, db[(f > k - EDGE) & (f < k + EDGE)].max()) for k in range(1, min(6, dec // 2))]
    print("%3d samples a pair, %3d long: the block's edge %.1f dB; what is k pair rates away, dB: %s"
          % (dec, len(n), db[np.searchsorted(f, 0.307)], ", ".join(down)))


if __name__ == "__main__":
    c = np.round(design(), 6)
    print("static const double A[6] = { %s };" % ", ".join("%g" % v for v in c))
    for d in (10, 20, 25, 50):
        show(c, d)
