#!/usr/bin/env python3
"""Write a wave made of harmonics into an ARB slot (DSO2D models).

    DSOMOD_PASSWORD=... python3 arb_harmonics.py SCOPE SLOT [H2 H3 ...]

H2, H3, ...: the harmonics' amplitudes against the first (default 0 0.3 0 0.1).
"""
import math
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
from dsomod_web import ARB_N, Scope  # noqa: E402

host, slot = sys.argv[1], int(sys.argv[2])
amps = [1.0] + [float(a) for a in (sys.argv[3:] or ["0", "0.3", "0", "0.1"])]
v = [sum(a * math.sin(2 * math.pi * (k + 1) * i / ARB_N) for k, a in enumerate(amps)) for i in range(ARB_N)]
peak = max(abs(x) for x in v)
s = Scope(host, os.environ["DSOMOD_PASSWORD"])
print(s.arb_write(slot, [x / peak for x in v], name="harmonics " + " ".join(sys.argv[3:] or ["0", "0.3", "0", "0.1"])))
