#!/usr/bin/env python3
"""Log the scope's own measurements to CSV once a second (Ctrl+C stops).

    DSOMOD_PASSWORD=... python3 log_meas.py SCOPE out.csv [ITEM ...]
"""
import os
import sys
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
from dsomod_web import Scope  # noqa: E402

host, path = sys.argv[1], sys.argv[2]
items = sys.argv[3:] or ["FREQuency", "VPP", "RMS"]
s = Scope(host, os.environ["DSOMOD_PASSWORD"])
with open(path, "w") as f:
    f.write("time_s," + ",".join("CH1_" + i for i in items) + "\n")
    t0 = time.time()
    try:
        while True:
            v = s.measure(1, items)
            f.write("%.1f," % (time.time() - t0) + ",".join("" if v[i] is None else "%.6g" % v[i] for i in items) + "\n")
            f.flush()
            time.sleep(1)
    except KeyboardInterrupt:
        pass
