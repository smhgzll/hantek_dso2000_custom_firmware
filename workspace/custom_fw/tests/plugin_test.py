#!/usr/bin/env python3
"""The example plugins (workspace/plugins) on the host: their manifests, the
shell scripts' syntax, pulse's on-scope measure against a known pulse train,
hello's SCPI answers, and each web.js run in node with a stand-in
dsomod.register(). The scope runs the scripts with busybox sh and awk; this
runs them with the host's, so it checks the logic, not busybox.

    python3 -I tests/plugin_test.py ../plugins
"""
import json
import os
import re
import subprocess
import sys
import tempfile

FAILS = []


def check(ok, what):
    print(("ok   " if ok else "FAIL ") + what)
    if not ok:
        FAILS.append(what)


def manifest(d):
    m = {}
    with open(os.path.join(d, "plugin.conf")) as f:
        for ln in f:
            ln = ln.strip()
            if ln and not ln.startswith("#") and "=" in ln:
                k, v = ln.split("=", 1)
                m[k.strip()] = v.strip()
    return m


def scripts(d):
    for rel in ("event", "scpi", "measure"):
        p = os.path.join(d, rel)
        if os.path.isfile(p):
            yield p
    b = os.path.join(d, "bin")
    if os.path.isdir(b):
        for n in sorted(os.listdir(b)):
            yield os.path.join(b, n)


def run(argv, env=None, stdin=None):
    e = dict(os.environ, LC_ALL="C")
    e.update(env or {})
    return subprocess.run(argv, env=e, input=stdin, capture_output=True, text=True, timeout=30)


def readings(out):
    """'name=value unit;...' lines, as dsomod parses them -> {name: (value, unit)}"""
    r = {}
    for ln in out.splitlines():
        for part in ln.split(";"):
            if "=" in part:
                k, v = part.split("=", 1)
                val, _, unit = v.partition(" ")
                r[k] = (val, unit)
    return r


def test_pulse_measure(d):
    fs, f0, duty, n = 1e6, 1000.0, 0.25, 20000
    with tempfile.TemporaryDirectory() as t:
        csv = os.path.join(t, "record.csv")
        with open(csv, "w") as f:
            f.write("t,CH1,CH2\n")
            for i in range(n):
                ph = (i * f0 / fs) % 1.0
                v = 3.3 if ph < duty else 0.0
                f.write("%.9g,%.6g,%.6g\n" % (i / fs, v + 0.01 * ((i * 7) % 3 - 1), 0.0))
        p = run(["sh", os.path.join(d, "measure")],
                {"DSOMOD_CSV": csv, "DSOMOD_FS": "%g" % fs, "DSOMOD_ROWS": str(n), "DSOMOD_CHANNELS": "CH1,CH2"})
    check(p.returncode == 0, "pulse measure runs (" + p.stderr.strip()[:80] + ")")
    r = readings(p.stdout)
    print("     " + p.stdout.strip().replace("\n", " | "))
    check(r.get("pulses", ("",))[0] == "19", "pulse measure: 19 pulses (the record starts high)")
    fq = r.get("freq")
    check(fq is not None and abs(float(fq[0]) - 1.0) < 0.01 and fq[1] == "kHz", "pulse measure: 1 kHz")
    du = r.get("duty")
    check(du is not None and abs(float(du[0]) - 25.0) < 0.2, "pulse measure: 25 % duty")
    w = r.get("width")
    check(w is not None and abs(float(w[0]) - 250) < 2 and w[1] == "us", "pulse measure: 250 us wide")
    check("CH1 Vpp" in r, "pulse measure: the first channel's Vpp")
    with tempfile.TemporaryDirectory() as t:
        csv = os.path.join(t, "record.csv")
        with open(csv, "w") as f:
            f.write("t,CH2\n" + "".join("%g,1.5\n" % (i / fs) for i in range(100)))
        p = run(["sh", os.path.join(d, "measure")], {"DSOMOD_CSV": csv, "DSOMOD_FS": "1e6", "DSOMOD_CHANNELS": "CH2"})
    check(readings(p.stdout).get("pulses", ("",))[0] == "none", "pulse measure: a flat line has no pulses")


def test_hello_scpi(d):
    s = os.path.join(d, "scpi")
    check(run(["sh", s, "GREET? Ann"]).stdout.strip() == "Hello, Ann", "hello scpi: GREET? Ann")
    check(run(["sh", s, "gree?"]).stdout.strip() == "Hello, world", "hello scpi: gree? (short form, lower case)")
    check(run(["sh", s, "NOPE?"]).stdout.startswith("ERR"), "hello scpi: an unknown command gives ERR")
    # events go to its data folder ($DSOMOD_PLUGIN_DATA), the last 100 of them
    with tempfile.TemporaryDirectory() as data:
        env = {"DSOMOD_PLUGIN_DATA": data}
        check(run(["sh", s, "EVENTS?"], env).stdout.strip() == "0", "hello scpi: EVENTS? 0 before any event")
        for i in range(103):
            run(["sh", os.path.join(d, "event"), "usb-in" if i < 102 else "saved", "/mnt/udisk/x.csv"], env)
        check(run(["sh", s, "EVENTS?"], env).stdout.strip() == "100", "hello event: keeps the last 100 events")
        check(run(["sh", s, "LAST?"], env).stdout.strip().endswith("saved /mnt/udisk/x.csv"), "hello scpi: LAST? the last event")
        m = run(["sh", os.path.join(d, "bin", "hello")], env).stdout.strip()
        check(m.startswith("Hello from a plugin. Events seen: 100 (last:"), "hello menu command: " + m[:60])
        check(sorted(os.listdir(data)) == ["events"], "hello: only its events file in the data folder")


WEB_RUNNER = r"""
const fs = require("fs");
let spec = null;
globalThis.dsomod = { register(s) { spec = s; return []; }, scpi: async () => "", toast() {} };
globalThis.document = { currentScript: null };
new Function(fs.readFileSync(process.argv[2], "utf8"))();
const out = { measures: [], decoders: [], processors: [], card: !!(spec && spec.card) };
const fs0 = 1e6, x = new Float64Array(20000);
for (let i = 0; i < x.length; i++) x[i] = ((i * 1000 / fs0) % 1) < 0.25 ? 3.3 : 0;
for (const m of (spec && spec.measures) || []) out.measures.push([m.name, m.fn(Float64Array.from(x), fs0)]);
for (const d of (spec && spec.decoders) || []) { const r = d.fn(Float64Array.from(x), fs0); out.decoders.push([d.name, r.length, r[0], r[r.length - 1]]); }
for (const p of (spec && spec.processors) || []) {
  const y = p.fn(Float64Array.from([0, 0, 9, 0, 0, 1, 1, 1]), fs0, 3);
  out.processors.push([p.name, p.args, Array.from(y)]);
}
console.log(JSON.stringify(out));
"""


def test_web(d, name):
    w = os.path.join(d, "www", "web.js")
    if not os.path.isfile(w):
        return
    p = run(["node", "--check", w])
    check(p.returncode == 0, name + " web.js: node --check " + p.stderr.strip()[:120])
    with tempfile.TemporaryDirectory() as t:
        r = os.path.join(t, "run.js")
        with open(r, "w") as f:
            f.write(WEB_RUNNER)
        p = run(["node", r, w])
    check(p.returncode == 0, name + " web.js runs with a stand-in dsomod (" + p.stderr.strip()[:120] + ")")
    if p.returncode:
        return
    o = json.loads(p.stdout)
    print("     " + p.stdout.strip()[:300])
    if name == "hello":
        check(o["card"], "hello web.js: a card")
    if name == "pulse":
        m = dict(o["measures"])
        check(m.get("Pulses") == 19, "pulse web.js: 19 pulses (the record starts high)")
        check(abs(m.get("Pulse freq", 0) - 1000) < 1, "pulse web.js: 1 kHz")
        check(abs(m.get("Duty", 0) - 25) < 0.1, "pulse web.js: 25 % duty")
        check(abs(m.get("Pulse width", 0) - 250e-6) < 1e-6, "pulse web.js: 250 us wide")
        dec = o["decoders"][0]
        check(dec[1] == 19 and dec[2]["a"] == 1000 and dec[2]["b"] == 1250, "pulse web.js: the decoder marks 19 pulses, the first at 1000..1250")
        check(dec[3]["text"] == "#19 250 us", "pulse web.js: the last mark is #19 250 us")
        pr = o["processors"][0]
        check(pr[0] == "median" and pr[1] == 2 and pr[2] == [0, 0, 0, 0, 0, 1, 1, 1], "pulse web.js: median(x, 3) drops a spike")


def main():
    root = sys.argv[1] if len(sys.argv) > 1 else "../plugins"
    names = sorted(n for n in os.listdir(root) if os.path.isfile(os.path.join(root, n, "plugin.conf")))
    check(len(names) >= 2, "example plugins found: " + ", ".join(names))
    for n in names:
        d = os.path.join(root, n)
        m = manifest(d)
        check(m.get("NAME") == n and re.fullmatch(r"[a-z0-9_-]{1,24}", n) is not None, n + ": NAME is the folder's name")
        check(re.fullmatch(r"\d+\.\d+\.\d+", m.get("VERSION", "")) is not None, n + ": VERSION is N.N.N")
        for s in scripts(d):
            rel = os.path.relpath(s, d)
            with open(s) as f:
                first = f.readline()
            check(first.startswith("#!/bin/sh"), n + "/" + rel + ": #!/bin/sh")
            check(os.access(s, os.X_OK), n + "/" + rel + ": executable in the repo")
            p = run(["sh", "-n", s])
            check(p.returncode == 0, n + "/" + rel + ": sh -n " + p.stderr.strip()[:80])
        test_web(d, n)
    if "pulse" in names:
        test_pulse_measure(os.path.join(root, "pulse"))
    if "hello" in names:
        test_hello_scpi(os.path.join(root, "hello"))
    print("%d failed" % len(FAILS) if FAILS else "all passed")
    return 1 if FAILS else 0


if __name__ == "__main__":
    sys.exit(main())
