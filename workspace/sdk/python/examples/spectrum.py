#!/usr/bin/env python3
"""Read the record and print the strongest frequencies of CH1 (needs numpy).

    DSOMOD_PASSWORD=... python3 spectrum.py SCOPE [CHANNEL]
"""
import os
import sys

import numpy as np

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
from dsomod_web import Scope  # noqa: E402

host = sys.argv[1]
ch = int(sys.argv[2]) if len(sys.argv) > 2 else 1
s = Scope(host, os.environ["DSOMOD_PASSWORD"])
w = s.wave(max_points=10_000_000)             # every sample of the record
if w.decimated or ch not in w.codes:
    sys.exit("CH%d: no samples in the answer" % ch)
x = np.array(w.volts(ch))
win = np.hanning(len(x))
spec = np.abs(np.fft.rfft((x - x.mean()) * win)) / win.sum() * np.sqrt(2)   # V rms
f = np.fft.rfftfreq(len(x), 1 / w.fs)
print("CH%d: %d samples at %g Sa/s, %.4g V rms" % (ch, len(x), w.fs, np.sqrt(np.mean(x ** 2))))
top = []
for k in np.argsort(spec)[::-1]:
    if all(abs(k - j) > 3 for j in top):
        top.append(k)
    if len(top) == 5:
        break
for k in sorted(top):
    print("%12.6g Hz  %8.2f dBV" % (f[k], 20 * np.log10(max(spec[k], 1e-12))))
