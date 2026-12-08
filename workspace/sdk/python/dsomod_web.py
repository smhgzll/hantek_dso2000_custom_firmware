#!/usr/bin/env python3
"""dsomod_web.py - the dsomod web API from Python (docs/WEB_API.md).

A Hantek DSO2000 with dsomod and the network kernel answers HTTP on port 80.
This module talks to it with the standard library only (Python 3.8+):

    from dsomod_web import Scope
    s = Scope("192.168.1.50", password="...")
    w = s.wave()                        # the record in the scope's memory
    print(w.fs, len(w.volts(1)))
    s.screenshot("screen.png")
    print(s.scpi(":TIMebase:SCALe?"))
    print(s.measure(1, ["FREQuency", "VPP"]))
    s.arb_write(2, [math.sin(2 * math.pi * i / 4096) for i in range(4096)], name="sine")

As a command line tool:

    dsomod_web.py HOST wave [--csv FILE] [--pts N] [--raw FILE]
    dsomod_web.py HOST screenshot FILE.png
    dsomod_web.py HOST scpi COMMAND...
    dsomod_web.py HOST meas [-c 1|2] ITEM...
    dsomod_web.py HOST key NAME [-n N]
    dsomod_web.py HOST arb status | read N FILE.csv | write N FILE.csv [--name NAME]

The password comes from --password, the DSOMOD_PASSWORD environment variable
or a prompt. The user is "admin" (the scope's Network screen shows the
password). Every read of a record pauses the scope's acquisition for a
moment; the scope keeps reads at least 0.5 s apart.
"""
import argparse
import base64
import getpass
import json
import os
import struct
import sys
import time
import urllib.error
import urllib.parse
import urllib.request
import zlib

__version__ = "0.8.0"

COUNTS_PER_DIV = 25
ARB_N = 4096
ARB_FULL = 2047

# phoenix's measurement items, in the order of its :MEASure:CHANnel<n>:ITEM?
# names; the bit of an item in /api/meas is its index here
MEAS_ITEMS = ["FREQuency", "PERIod", "VAVG", "VMAX", "VMIN", "VPP", "VTOP", "VMID", "VBASE", "VAMP",
              "RMS", "OVERshoot", "PREShoot", "PERIodRMS", "PERIodMEAN", "RTIMe", "FTIMe", "PPULses",
              "NPULses", "PDUTy", "NDUTy", "FRR", "FFF", "FOVshoot", "RPREshoot", "BWIDth", "FRF",
              "FFR", "LRR", "LRF", "LFR", "LFF"]

# the front panel's keys (POST /api/key); knobs turn with "+" and "-"
KEYS = ["menu", "f1", "f2", "f3", "f4", "f5", "page", "trigger", "save", "acquire", "display",
        "horizontal", "decode", "utility", "ch1", "ch2", "math", "measure", "auto", "single", "run",
        "force", "wavegen", "cursor", "key25", "help", "usb", "default",
        "ch1pos.push", "ch2pos.push", "hpos.push", "level.push", "multi.push", "ch1scale.push",
        "ch2scale.push", "tbase.push", "ch1pos+", "ch1pos-", "ch2pos+", "ch2pos-", "hpos+", "hpos-",
        "level+", "level-", "multi+", "multi-", "ch1scale+", "ch1scale-", "ch2scale+", "ch2scale-",
        "tbase+", "tbase-"]


class ScopeError(Exception):
    """The scope answered with an error (status is the HTTP status)."""

    def __init__(self, status, message):
        super().__init__("%s: %s" % (status, message))
        self.status = status
        self.message = message


class Wave:
    """A record, or a window of it, as GET /api/wave answers it ("DSOW").

    n        samples per channel in the whole record
    a        first sample of the window; count: samples in the window
    m        points per channel in this answer
    decimated  True: each point is a (min, max) pair of count / m samples
    fs       sample rate (Sa/s); tdiv: time base (s/div)
    vdiv     V/div of CH1, CH2 (probe factor included); offset: their
             offsets in ADC codes
    codes    {1: [...], 2: [...]} ADC codes (signed, 25 per division) of the
             channels that are on; pairs (min, max) when decimated
    """

    HDR = 64

    def __init__(self, data):
        if len(data) < self.HDR or data[:4] != b"DSOW":
            raise ValueError("not a DSOW answer")
        (_, ver, hl, self.n, self.a, self.count, self.m, flags, self.fs, self.tdiv,
         v1, v2, o1, o2, mask) = struct.unpack_from("<4sHHIIIIIddffhhB", data, 0)
        self.version = ver
        self.decimated = bool(flags & 1)
        self.vdiv = (v1, v2)
        self.offset = (o1, o2)
        self.mask = mask
        self.codes = {}
        p = hl
        k = 2 * self.m if self.decimated else self.m
        for ch in (1, 2):
            if mask >> (ch - 1) & 1:
                raw = struct.unpack_from("<%db" % k, data, p)
                p += k
                self.codes[ch] = list(zip(raw[0::2], raw[1::2])) if self.decimated else list(raw)
        if p != len(data):
            raise ValueError("DSOW answer is %d bytes, expected %d" % (len(data), p))

    @property
    def channels(self):
        return sorted(self.codes)

    def volts(self, ch):
        """CH ch in volts: a list of floats, or of (min, max) when decimated."""
        k = self.vdiv[ch - 1] / COUNTS_PER_DIV
        o = self.offset[ch - 1]
        if self.decimated:
            return [((lo - o) * k, (hi - o) * k) for lo, hi in self.codes[ch]]
        return [(c - o) * k for c in self.codes[ch]]

    def times(self):
        """Seconds from the record's first sample (the middle of each point
        when decimated); not relative to the trigger."""
        if self.decimated:
            step = self.count / self.m
            return [(self.a + (j + 0.5) * step) / self.fs for j in range(self.m)]
        return [(self.a + i) / self.fs for i in range(self.m)]

    def to_csv(self, path_or_file):
        """time_s and the volts of each channel (min and max when decimated)."""
        f = open(path_or_file, "w") if isinstance(path_or_file, str) else path_or_file
        try:
            head = ["time_s"]
            cols = [self.times()]
            for ch in self.channels:
                v = self.volts(ch)
                if self.decimated:
                    head += ["CH%d_min_V" % ch, "CH%d_max_V" % ch]
                    cols += [[x[0] for x in v], [x[1] for x in v]]
                else:
                    head.append("CH%d_V" % ch)
                    cols.append(v)
            f.write(",".join(head) + "\n")
            for row in zip(*cols):
                f.write(",".join("%.9g" % x for x in row) + "\n")
        finally:
            if f is not path_or_file:
                f.close()


def rle_to_rgb(data):
    """/api/screen's answer -> (width, height, RGB bytes)."""
    w, h, _hash = struct.unpack_from("<HHI", data, 0)
    out = bytearray(w * h * 3)
    o = 0
    for p in range(8, len(data) - 3, 4):
        n, c = struct.unpack_from("<HH", data, p)
        rgb = bytes((((c >> 11) & 31) * 255 // 31, ((c >> 5) & 63) * 255 // 63, (c & 31) * 255 // 31))
        out[o:o + 3 * n] = rgb * n
        o += 3 * n
    if o != len(out):
        raise ValueError("screen answer: %d pixels, expected %d" % (o // 3, w * h))
    return w, h, bytes(out)


def png_bytes(w, h, rgb):
    """RGB bytes -> a PNG file's bytes."""
    def chunk(t, d):
        return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xffffffff)
    raw = b"".join(b"\0" + rgb[y * w * 3:(y + 1) * w * 3] for y in range(h))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))


def arb_bytes(values, clip=True):
    """4096 values, -1..1 = -Amp/2..+Amp/2 -> a slot's 8192 bytes (u16 LE,
    2048 = 0 V). Other lengths are resampled as arb.c does."""
    v = list(values)
    if len(v) != ARB_N:
        v = arb_resample(v)
    out = bytearray()
    for x in v:
        if x != x:
            x = 0.0
        if x > 1 or x < -1:
            if not clip:
                raise ValueError("value %g outside -1..1" % x)
            x = max(-1.0, min(1.0, x))
        out += struct.pack("<H", int(round(x * ARB_FULL)) + 2048)
    return bytes(out)


def arb_values(data):
    """A slot's 8192 bytes -> 4096 values, -1..1."""
    return [(u - 2048) / ARB_FULL for u in struct.unpack("<%dH" % ARB_N, data[:2 * ARB_N])]


def arb_resample(a):
    """n values of one period -> 4096: linear between them (periodic) when
    fewer, the average of each stretch when more."""
    n = len(a)
    if n < 2:
        raise ValueError("a wave needs at least 2 values")
    out = []
    for i in range(ARB_N):
        if n <= ARB_N:
            pos = i * n / ARB_N
            j = int(pos)
            f = pos - j
            out.append(a[j % n] * (1 - f) + a[(j + 1) % n] * f)
        else:
            lo = i * n // ARB_N
            hi = max(lo + 1, (i + 1) * n // ARB_N)
            out.append(sum(a[lo:hi]) / (hi - lo))
    return out


class Scope:
    """One scope. host: name or address, with ":port" when not 80."""

    def __init__(self, host, password, user="admin", timeout=30):
        self.base = host if host.startswith("http") else "http://" + host
        self.base = self.base.rstrip("/")
        self.timeout = timeout
        tok = base64.b64encode(("%s:%s" % (user, password)).encode()).decode()
        self._auth = "Basic " + tok

    # -------------------------------------------------------------- HTTP
    def _req(self, method, path, body=None, ctype=None):
        h = {"Authorization": self._auth}
        if method == "POST":
            h["X-DSO"] = "1"
            h["Content-Type"] = ctype or "application/x-www-form-urlencoded"
        if isinstance(body, str):
            body = body.encode()
        r = urllib.request.Request(self.base + path, data=body, headers=h, method=method)
        try:
            with urllib.request.urlopen(r, timeout=self.timeout) as a:
                data = a.read()
                cl = a.headers.get("Content-Length")
                if cl is not None and len(data) != int(cl):
                    raise ScopeError(a.status, "the answer ended early")
                return a.status, a.headers, data
        except urllib.error.HTTPError as e:
            raise ScopeError(e.code, e.read().decode("utf-8", "replace").strip() or e.reason) from None

    def get(self, path):
        return self._req("GET", path)[2]

    def post(self, path, form=None, text=None):
        if form is not None:
            body, ct = urllib.parse.urlencode(form), None
        else:
            body, ct = text or "", "text/plain"
        return self._req("POST", path, body, ct)[2]

    # ------------------------------------------------------------ status
    def status(self):
        """dsomod's status: model, version, network, phoenix and SCPI state.
        It holds the scope's serial number as well."""
        return json.loads(self.get("/api/status"))

    # -------------------------------------------------------------- SCPI
    def scpi(self, cmd):
        """One SCPI command, through phoenix's own parser; the answer as text
        ("" for a command without one). Factory commands are refused."""
        return self.post("/api/scpi", {"c": cmd}).decode("latin1").strip()

    def scpi_batch(self, cmds):
        """Several commands in one request: a list of answers (None: none)."""
        return json.loads(self.post("/api/scpi/batch", text="\n".join(cmds)))["a"]

    def measure(self, ch, items):
        """phoenix's automatic measurements for CH ch (1, 2), all at once:
        {item: value or None}. Items: MEAS_ITEMS names. They are switched on
        in phoenix if needed; the first call may answer state 2 (no values
        yet): it is tried again a few times."""
        bits = 0
        for it in items:
            bits |= 1 << MEAS_ITEMS.index(it)
        m = ["0", "0"]
        m[ch - 1] = "%x" % bits
        for _ in range(10):
            j = json.loads(self.get("/api/meas?m=" + ",".join(m)))
            if j["state"] == 1:
                vals = j["ch"][ch - 1] or [None] * len(MEAS_ITEMS)
                return {it: vals[MEAS_ITEMS.index(it)] for it in items}
            if j["state"] in (0, -1):
                raise ScopeError(j["state"], "measurements are off" if j["state"] == 0
                                 else "this phoenix has no fast measurements")
            time.sleep(0.5)
        raise ScopeError(2, "no measurement values yet")

    def key(self, name, n=1, hold_ms=0):
        """Press a front panel key (KEYS) n times, or hold it for hold_ms."""
        if name not in KEYS:
            raise ValueError("unknown key %r" % name)
        f = {"k": name, "n": str(n)}
        if hold_ms:
            f["hold"] = str(hold_ms)
        self.post("/api/key", f)

    # ------------------------------------------------------------ screen
    def screenshot(self, path=None):
        """The screen as PNG bytes; written to path if given."""
        w, h, rgb = rle_to_rgb(self.get("/api/screen"))
        png = png_bytes(w, h, rgb)
        if path:
            with open(path, "wb") as f:
                f.write(png)
        return png

    # ------------------------------------------------------------ record
    def wave(self, pts=2000, a=None, b=None, max_points=None):
        """The record in the scope's memory (Wave). Whole when the window
        [a, b) has at most max_points samples (default 2 * pts), else pts
        min/max pairs."""
        q = {"pts": pts}
        if a is not None:
            q["a"] = a
        if b is not None:
            q["b"] = b
        if max_points is not None:
            q["max"] = max_points
        return Wave(self.get("/api/wave?" + urllib.parse.urlencode(q)))

    def wave_raw(self, path=None):
        """phoenix's own record file (the Quick Fetch file: a 128-byte header,
        then the samples; workspace/tools/dsomod_wave.py reads it)."""
        data = self.get("/api/wave?fmt=raw")
        if path:
            with open(path, "wb") as f:
                f.write(data)
        return data

    # --------------------------------------------------------------- arb
    def arb_status(self):
        """The ARB1..ARB4 slots, Arb Slot's value and the built-in shapes."""
        return json.loads(self.get("/api/arb"))

    def arb_read(self, slot):
        """ARBslot's 4096 values, -1..1."""
        return arb_values(self.get("/api/arb?slot=%d" % slot))

    def arb_shape(self, key):
        """A built-in shape (arb_status()["shapes"]), made by the scope."""
        return arb_values(self.get("/api/arb?shape=" + urllib.parse.quote(key)))

    def arb_formula(self, expr, raw=False):
        """A formula of x (0..1 is one period), made by the scope; scaled to
        the full range unless raw."""
        q = "expr=" + urllib.parse.quote(expr) + ("&raw=1" if raw else "")
        return arb_values(self.get("/api/arb?" + q))

    def arb_write(self, slot, values, name=""):
        """values (one period, -1..1; not 4096 long: resampled) into ARBslot.
        The generator's Wave becomes ARBslot. Returns the scope's message."""
        d = base64.urlsafe_b64encode(arb_bytes(values)).decode().rstrip("=")
        body = "slot=%d&name=%s&d=%s" % (slot, urllib.parse.quote(name), d)
        return json.loads(self._req("POST", "/api/arb", body)[2])["msg"]


# ------------------------------------------------------------------ CLI
def _csv_values(path):
    import re
    num = re.compile(r"[-+]?(?:\d+\.?\d*|\.\d+)(?:[eE][-+]?\d+)?")
    out = []
    with open(path) as f:
        for line in f:
            m = num.findall(line)
            if m:
                out.append(float(m[-1]))
    return out


def main(argv=None):
    p = argparse.ArgumentParser(description="The dsomod web API (docs/WEB_API.md).")
    p.add_argument("host")
    p.add_argument("--password", help="default: $DSOMOD_PASSWORD or a prompt")
    sub = p.add_subparsers(dest="cmd", required=True)
    w = sub.add_parser("wave", help="read the record")
    w.add_argument("--csv", help="write it as CSV (default: a summary)")
    w.add_argument("--pts", type=int, default=2000)
    w.add_argument("--max", type=int, help="whole up to this many samples (default 2 * pts)")
    w.add_argument("--raw", help="save phoenix's own record file instead")
    s = sub.add_parser("screenshot", help="save the screen as PNG")
    s.add_argument("file")
    c = sub.add_parser("scpi", help="run SCPI commands")
    c.add_argument("command", nargs="+")
    m = sub.add_parser("meas", help="automatic measurements")
    m.add_argument("-c", type=int, default=1, choices=(1, 2))
    m.add_argument("item", nargs="+", choices=MEAS_ITEMS, metavar="ITEM")
    k = sub.add_parser("key", help="press a front panel key")
    k.add_argument("name", choices=KEYS, metavar="NAME")
    k.add_argument("-n", type=int, default=1)
    a = sub.add_parser("arb", help="the generator's arbitrary waveforms")
    a.add_argument("what", choices=("status", "read", "write"))
    a.add_argument("slot", nargs="?", type=int, choices=(1, 2, 3, 4))
    a.add_argument("file", nargs="?")
    a.add_argument("--name", default="")
    o = p.parse_args(argv)
    pw = o.password or os.environ.get("DSOMOD_PASSWORD") or getpass.getpass("dsomod password: ")
    sc = Scope(o.host, pw)
    try:
        if o.cmd == "wave":
            if o.raw:
                print("%s: %d bytes" % (o.raw, len(sc.wave_raw(o.raw))))
                return 0
            wv = sc.wave(o.pts, max_points=o.max)
            if o.csv:
                wv.to_csv(o.csv)
            print("%d samples per channel, %g Sa/s, %g s/div; %d %s points; channels %s" %
                  (wv.n, wv.fs, wv.tdiv, wv.m, "min/max" if wv.decimated else "sample",
                   ", ".join("CH%d (%g V/div)" % (ch, wv.vdiv[ch - 1]) for ch in wv.channels) or "none"))
        elif o.cmd == "screenshot":
            sc.screenshot(o.file)
            print(o.file)
        elif o.cmd == "scpi":
            for cmd in o.command:
                ans = sc.scpi(cmd)
                if ans:
                    print(ans)
        elif o.cmd == "meas":
            for it, v in sc.measure(o.c, o.item).items():
                print("%-11s %s" % (it, "-" if v is None else "%.6g" % v))
        elif o.cmd == "key":
            sc.key(o.name, o.n)
        elif o.cmd == "arb":
            if o.what == "status":
                st = sc.arb_status()
                for i, sl in enumerate(st["slots"]):
                    print("ARB%d: %s" % (i + 1, sl["desc"]))
                print("shapes: " + ", ".join(x["key"] for x in st["shapes"]))
            elif not o.slot or not o.file:
                p.error("arb read|write N FILE")
            elif o.what == "read":
                with open(o.file, "w") as f:
                    f.write("".join("%.5f\n" % x for x in sc.arb_read(o.slot)))
                print(o.file)
            else:
                print(sc.arb_write(o.slot, _csv_values(o.file), o.name or os.path.basename(o.file)))
    except ScopeError as e:
        print("dsomod_web: " + str(e), file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
