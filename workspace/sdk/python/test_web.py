#!/usr/bin/env python3
"""Tests of dsomod_web.py's spectrum analyzer part against a small stand-in
for the scope's web server.

    python3 -I test_web.py          (make test-sdk in workspace/custom_fw)
"""
import contextlib
import http.server
import io
import json
import os
import struct
import sys
import threading
import urllib.parse

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import dsomod_web as dw  # noqa: E402

fails = 0
NAN = float("nan")


def ok(c, m):
    global fails
    if not c:
        fails += 1
    print(("ok   " if c else "FAIL ") + m)


def dspt(flags, unit, rows, ref=10.0):
    n = len(rows[0])
    h = struct.pack("<4sIIIdddffiiq", b"DSPT", 1, n, flags, 1e6, 5e6, 150e6, ref, 10.0, unit, 0, 1700000000)
    return h + b"".join(struct.pack("<%df" % n, *r) for r in rows)


class Fake(http.server.BaseHTTPRequestHandler):
    state = {"MODE": "0", "CENTER": "50000000", "UNIT": "0"}
    done = []

    def log_message(self, *a):
        pass

    def reply(self, code, body):
        self.send_response(code)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        if self.path == "/api/spec/trace":
            if self.state["MODE"] == "0":
                return self.reply(404, b"the analyzer is off")
            return self.reply(200, dspt(1 | 1 << 5 | 1 << 8, 0, [[-60, -20, NAN, -70], [0, 0, 0, 0]]))
        keys = [{"key": "MODE", "type": "n", "names": ["off", "ch1", "ch2", "both"]},
                {"key": "CENTER", "type": "d", "lo": 0, "hi": 1e9}, {"key": "UNIT", "type": "n", "names": dw.SPEC_UNITS}]
        self.reply(200, json.dumps({"feature": 1, "busy": 0, "settings": self.state, "keys": keys,
                                    "last": {"PEAK": "-20.0"}}).encode())

    def do_POST(self):
        f = dict(urllib.parse.parse_qsl(self.rfile.read(int(self.headers["Content-Length"])).decode()))
        if f["key"] == "do":
            self.done.append(f["value"])
        elif f["key"] not in self.state:
            return self.reply(400, b'{"ok":0,"error":"no such setting"}')
        else:
            self.state[f["key"]] = {"ch1": "1", "off": "0"}.get(f["value"], f["value"])
        self.reply(200, b'{"ok":1}')


t = dw.SpectrumTrace(dspt(1 | 1 << 2 | 1 << 10, 5, [[0.5, 0.25, 0.003, 0], [1, 1, 1, NAN]], 0.5))
ok(list(t.rows) == ["trace1", "trace3"] and t.unit == "Vrms" and t.ref == 0.5 and t.limit_failed and not t.stopped, "DSPT: header, rows and flags")
ok(t.freqs() == [1.5e6, 2.5e6, 3.5e6, 4.5e6] and t.rows["trace3"][3] is None, "DSPT: frequencies; a missing value is None")
ok(t.peak() == (1.5e6, 0.5) and t.peak(above=2e6) == (2.5e6, 0.25), "the highest point, also above a frequency")
b = io.StringIO()
t.to_csv(b)
ok(b.getvalue().splitlines()[:2] == ["frequency_hz,trace1_Vrms,trace3_Vrms", "1500000.000,0.5,1"] and b.getvalue().endswith("4500000.000,0,\n"), "CSV")
for bad in (b"", b"DSPT", b"x" * 80, dspt(3, 0, [[1, 2]])):
    try:
        dw.SpectrumTrace(bad)
        ok(False, "a broken answer is taken")
    except (ValueError, struct.error):
        pass

srv = http.server.HTTPServer(("127.0.0.1", 0), Fake)
threading.Thread(target=srv.serve_forever, daemon=True).start()
host = "127.0.0.1:%d" % srv.server_port
s = dw.Scope(host, "x")
try:
    s.spectrum_trace()
    ok(False, "404")
except dw.ScopeError as e:
    ok(e.status == 404, "no trace while it is off: ScopeError 404")
s.spectrum_set(MODE="ch1", CENTER=10.5e6)
s.spectrum_do("peak")
ok(Fake.state["MODE"] == "1" and Fake.state["CENTER"] == "10500000" and Fake.done == ["peak"], "settings and an action")
t = s.spectrum_trace()
ok(t.stopped and t.peak() == (2.5e6, -20.0) and list(t.rows) == ["trace1", "upper_limit"], "a trace over HTTP")
try:
    s.spectrum_set(NONSENSE=1)
    ok(False, "400")
except dw.ScopeError as e:
    ok(e.status == 400, "an unknown setting: ScopeError 400")
out = io.StringIO()
with contextlib.redirect_stdout(out):
    rc = dw.main([host, "--password", "x", "spectrum"]) + dw.main([host, "--password", "x", "spectrum", "set", "UNIT", "dBV"]) + \
        dw.main([host, "--password", "x", "spectrum", "trace"])
ok(rc == 0 and "MODE       ch1" in out.getvalue() and "PEAK=-20.0" in out.getvalue() and "peak -20 dBm at 2500000 Hz" in out.getvalue()
   and Fake.state["UNIT"] == "dBV", "the command line: " + out.getvalue().splitlines()[-1])
srv.shutdown()
print("%d failed" % fails if fails else "all passed")
sys.exit(1 if fails else 0)
