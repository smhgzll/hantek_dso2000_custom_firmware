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

SCPI straight over TCP port 5025 (no HTTP, no web password):

    from dsomod_web import ScpiSocket
    with ScpiSocket("192.168.1.50") as t:   # password="..." when one is set
        print(t.query(":TIMebase:SCALe?"))

As a command line tool:

    dsomod_web.py HOST wave [--csv FILE] [--pts N] [--raw FILE]
    dsomod_web.py HOST screenshot FILE.png
    dsomod_web.py HOST scpi COMMAND...
    dsomod_web.py HOST meas [-c 1|2] ITEM...
    dsomod_web.py HOST key NAME [-n N]
    dsomod_web.py HOST arb status | read N FILE.csv | write N FILE.csv [--name NAME]
    dsomod_web.py HOST la [capture -r 1M -n 100k -t 0r -o FILE.sr|.bin]
    dsomod_web.py HOST spectrum [set KEY VALUE ... | do ACTION | trace [FILE.csv]]

HTTPS (when the scope has it on, docs/WEB_API.md#https): give the host as
"https://192.168.1.50" and the certificate's SHA-256 fingerprint (dsomod web
--cert on the scope, or the scope's Info) as fingerprint=..., or --fingerprint /
DSOMOD_FINGERPRINT on the command line. The connection is then refused unless the
scope shows exactly that certificate. Without a fingerprint the certificate must
pass the normal checks (a CA your system trusts, or cafile=).

    dsomod_web.py https://HOST fingerprint     # what the scope shows (compare it!)

The password comes from --password, the DSOMOD_PASSWORD environment variable
or a prompt. The user is "admin" (the scope's Network screen shows the
password). Every read of a record pauses the scope's acquisition for a
moment; the scope keeps reads at least 0.5 s apart.
"""
import argparse
import base64
import getpass
import hashlib
import http.client
import json
import os
import socket
import ssl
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


SPEC_UNITS = ["dBm", "dBV", "dBmV", "dBuV", "dBFS", "Vrms", "W"]
SPEC_APPS = ["spectrum", "tg", "emi", "vsa"]


class SpectrumTrace:
    """The spectrum analyzer's traces, as GET /api/spec/trace answers them ("DSPT").

    f_lo, f_hi   the range shown (Hz); f_max: up to where the levels are specified
                 (the scope's bandwidth)
    unit         "dBm", "dBV", ... (SPEC_UNITS); ref: the top of the graph, db_div
    rows         {name: [level, ...]}: "trace1".."trace4" that are on, "reference",
                 "upper_limit", "lower_limit"; None where there is no value
    time         when the scope computed it (s since 1970, the scope's clock)
    stopped, synthetic, limit_failed   flags
    """

    ROWS = ("trace1", "trace2", "trace3", "trace4", "reference", "upper_limit", "lower_limit")

    def __init__(self, data):
        if len(data) < 64 or data[:4] != b"DSPT":
            raise ValueError("not a DSPT answer")
        (_, self.version, self.n, flags, self.f_lo, self.f_hi, self.f_max, self.ref, self.db_div,
         unit, app, self.time) = struct.unpack_from("<4sIIIdddffiiq", data, 0)
        self.unit = SPEC_UNITS[unit]
        self.app = SPEC_APPS[app]
        self.extended, self.stopped, self.synthetic, self.limit_failed = (bool(flags >> b & 1) for b in (7, 8, 9, 10))
        self.rows = {}
        p = 64
        for b, name in enumerate(self.ROWS):
            if flags >> b & 1:
                self.rows[name] = [None if x != x else x for x in struct.unpack_from("<%df" % self.n, data, p)]
                p += 4 * self.n

    def freqs(self):
        """The frequency of each point (Hz): the middle of its slice of the range."""
        step = (self.f_hi - self.f_lo) / self.n
        return [self.f_lo + (i + 0.5) * step for i in range(self.n)]

    def peak(self, row="trace1", above=0.0):
        """(frequency, level) of the highest point of a row, above a frequency."""
        best = max(((v, f) for f, v in zip(self.freqs(), self.rows[row]) if v is not None and f >= above),
                   default=None)
        return None if best is None else (best[1], best[0])

    def to_csv(self, path_or_file):
        """frequency_hz and the level of each row that is on."""
        f = open(path_or_file, "w") if isinstance(path_or_file, str) else path_or_file
        try:
            f.write("frequency_hz," + ",".join("%s_%s" % (k, self.unit) for k in self.rows) + "\n")
            for row in zip(self.freqs(), *self.rows.values()):
                f.write("%.3f," % row[0] + ",".join("" if v is None else "%.7g" % v for v in row[1:]) + "\n")
        finally:
            if f is not path_or_file:
                f.close()


def la_rate_text(hz):
    """20000 -> "20 kHz", the way sigrok writes sample rates."""
    hz = int(hz)
    if hz % 1000000 == 0:
        return "%d MHz" % (hz // 1000000)
    if hz % 1000 == 0:
        return "%d kHz" % (hz // 1000)
    return "%d Hz" % hz


def parse_count(text):
    """"1M", "500k", "24000000" -> int (k and M are 1e3 and 1e6)."""
    t = str(text).strip()
    m = {"k": 1000, "K": 1000, "M": 1000000}.get(t[-1:], 1)
    return int(round(float(t[:-1] if m > 1 else t) * m))


class Logic:
    """A logic analyzer capture, as POST /api/la answers it ("DSOL").

    n          samples (each a byte: bit c is Dc)
    rate       samples per second
    trig       the trigger's sample, or None without a trigger
    triggered  the trigger came; partial: the analyzer stopped early (note says why)
    high_speed the analyzer is on a high-speed (480 Mbit/s) link
    read_rate  samples per second the scope read
    runs       [(value, length), ...] as the scope sent them
    device, ms the analyzer, and the time the scope took (ms)
    """

    HDR = 32

    def __init__(self, data, device="", ms=0, note=""):
        if len(data) < self.HDR or data[:4] != b"DSOL":
            raise ValueError("not a DSOL answer")
        (_, ver, hl, self.n, self.rate, trig, flags, nruns, self.read_rate) = \
            struct.unpack_from("<4sHHIIIIII", data, 0)
        self.version = ver
        self.trig = None if trig == 0xFFFFFFFF else trig
        self.triggered = bool(flags & 1)
        self.high_speed = bool(flags & 2)
        self.partial = bool(flags & 4)
        self.device, self.ms, self.note = device, ms, note
        runs, p, total = [], hl, 0
        for _ in range(nruns):
            if p >= len(data):
                raise ValueError("the DSOL answer ended early")
            v = data[p]
            p += 1
            ln = sh = 0
            while True:
                if p >= len(data) or sh > 28:
                    raise ValueError("the DSOL answer ended early")
                b = data[p]
                p += 1
                ln |= (b & 0x7F) << sh
                sh += 7
                if not b & 0x80:
                    break
            runs.append((v, ln))
            total += ln
        if total != self.n:
            raise ValueError("the DSOL answer holds %d of %d samples" % (total, self.n))
        if p != len(data):
            raise ValueError("the DSOL answer has %d bytes after its runs" % (len(data) - p))
        self.runs = runs
        self._raw = None

    @property
    def raw(self):
        """The samples as bytes, one a sample, D0 = bit 0."""
        if self._raw is None:
            self._raw = b"".join(bytes((v,)) * ln for v, ln in self.runs)
        return self._raw

    def time(self, i):
        """Seconds of sample i from the trigger (from the first sample without one)."""
        return (i - (self.trig or 0)) / self.rate

    def edges(self, ch):
        """(level of the first sample, [samples where Dch changes])."""
        out, at, last = [], 0, None
        for v, ln in self.runs:
            b = v >> ch & 1
            if last is not None and b != last:
                out.append(at)
            last, at = b, at + ln
        return (self.runs[0][0] >> ch & 1 if self.runs else 0), out

    def save_bin(self, path):
        with open(path, "wb") as f:
            f.write(self.raw)

    def save_sr(self, path):
        """A sigrok session file (PulseView, sigrok-cli), as the scope writes it."""
        import zipfile
        meta = ("[global]\nsigrok version=0.5.2\n\n[device 1]\ncapturefile=logic-1\n"
                "total probes=8\nsamplerate=%s\ntotal analog=0\n" % la_rate_text(self.rate) +
                "".join("probe%d=D%d\n" % (c + 1, c) for c in range(8)) + "unitsize=1\n")
        with zipfile.ZipFile(path, "w", zipfile.ZIP_STORED) as z:
            z.writestr("version", "2")
            z.writestr("metadata", meta)
            z.writestr("logic-1-1", self.raw)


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


class ScpiSocket:
    """Raw SCPI over TCP (port 5025), as on LAN instruments: one command per
    line, every answer one line. This does not use the web server's HTTP
    API and needs no web password, only the SCPI password when one is set
    (docs/SECURITY.md#scpi-over-tcp-password): "dsomod scpi-password",
    Utility > System > SCPI Lock; with the "Web Login" setting it is the web
    page's password. Without the right password every command is refused
    (-203) and queries get no answer. A wrong password costs about 1 s;
    5 wrong ones lock the address out for 30 s or longer.

        with ScpiSocket("192.168.1.50", password="...") as s:
            print(s.query(":TIMebase:SCALe?"))
    """

    def __init__(self, host, port=5025, password=None, timeout=10):
        self.sock = socket.create_connection((host, port), timeout=timeout)
        self.file = self.sock.makefile("rb")
        if password is not None:
            self.write(':SYSTem:PASSword "%s"' % password.replace('"', '""'))
            if self.query(":SYSTem:PASSword:CENable:STATe?") != "1":
                err = self.query(":SYSTem:ERRor?")
                self.close()
                raise ScopeError(403, "SCPI password refused (%s)" % err)

    def write(self, cmd):
        """Send one command line (no answer is read)."""
        self.sock.sendall(cmd.encode() + b"\n")

    def query(self, cmd):
        """Send one query and return its answer line."""
        self.write(cmd)
        line = self.file.readline()
        if not line:
            raise ScopeError(0, "connection closed")
        return line.decode(errors="replace").rstrip("\r\n")

    def locked(self):
        """True while the connection still needs the password."""
        return self.query(":SYSTem:PASSword:CENable:STATe?") != "1"

    def close(self):
        try:
            self.file.close()
            self.sock.close()
        except OSError:
            pass

    def __enter__(self):
        return self

    def __exit__(self, *a):
        self.close()


class _NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        return None


def norm_fingerprint(fp):
    """'AB:CD:...' or 'abcd...' (SHA-256, 64 hex digits) -> 'abcd...'"""
    h = "".join(c for c in fp.lower() if c in "0123456789abcdef")
    if len(h) != 64 or len(fp.replace(":", "").replace(" ", "")) != 64:
        raise ValueError("a SHA-256 fingerprint has 64 hex digits (AB:CD:... as the scope shows it)")
    return h


def fmt_fingerprint(h):
    return ":".join(h[i:i + 2] for i in range(0, 64, 2)).upper()


class _PinnedConnection(http.client.HTTPSConnection):
    """An HTTPS connection that takes the server's certificate only when its
    SHA-256 is the pinned one (the CA and name checks are replaced by that
    comparison, which is stricter for one known scope)."""
    pin = None

    def connect(self):
        super().connect()
        der = self.sock.getpeercert(binary_form=True)
        got = hashlib.sha256(der or b"").hexdigest()
        if got != self.pin:
            self.sock.close()
            raise ScopeError(0, "the scope's certificate is not the pinned one: it has SHA-256 %s"
                             % fmt_fingerprint(got))


class _PinnedHandler(urllib.request.HTTPSHandler):
    def __init__(self, pin):
        ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
        ctx.check_hostname = False
        ctx.verify_mode = ssl.CERT_NONE        # instead: the fingerprint in _PinnedConnection
        super().__init__(context=ctx)
        self._ctx, self._pin = ctx, pin

    def https_open(self, req):
        pin = self._pin

        def conn(host, **kw):
            c = _PinnedConnection(host, **kw)
            c.pin = pin
            return c
        return self.do_open(conn, req, context=self._ctx)


def fingerprint(host, port=443, timeout=10):
    """The SHA-256 of the certificate a server shows, 'AB:CD:...'. Not a check:
    compare it with the one the scope itself shows before you pin it."""
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT)
    ctx.check_hostname = False
    ctx.verify_mode = ssl.CERT_NONE
    with socket.create_connection((host, port), timeout=timeout) as raw:
        with ctx.wrap_socket(raw) as t:
            return fmt_fingerprint(hashlib.sha256(t.getpeercert(binary_form=True)).hexdigest())


class Scope:
    """One scope. host: name or address, with ":port" when not 80; "https://..."
    for HTTPS. fingerprint: the SHA-256 of the scope's certificate ("AB:CD:...",
    from dsomod web --cert): only that certificate is taken. cafile: trust the
    certificates in this file instead of the system's CAs (when no fingerprint)."""

    def __init__(self, host, password, user="admin", timeout=30, fingerprint=None, cafile=None):
        self.base = host if host.startswith("http") else "http://" + host
        self.base = self.base.rstrip("/")
        self.timeout = timeout
        tok = base64.b64encode(("%s:%s" % (user, password)).encode()).decode()
        self._auth = "Basic " + tok
        if fingerprint and not self.base.startswith("https://"):
            raise ValueError("a fingerprint needs an https:// host")
        if fingerprint:
            handler = _PinnedHandler(norm_fingerprint(fingerprint))
        else:
            handler = urllib.request.HTTPSHandler(context=ssl.create_default_context(cafile=cafile))
        self._open = urllib.request.build_opener(handler, _NoRedirect).open

    # -------------------------------------------------------------- HTTP
    def _req(self, method, path, body=None, ctype=None, timeout=None):
        h = {"Authorization": self._auth}
        if method == "POST":
            h["X-DSO"] = "1"
            h["Content-Type"] = ctype or "application/x-www-form-urlencoded"
        if isinstance(body, str):
            body = body.encode()
        r = urllib.request.Request(self.base + path, data=body, headers=h, method=method)
        try:
            with self._open(r, timeout=timeout or self.timeout) as a:
                data = a.read()
                cl = a.headers.get("Content-Length")
                if cl is not None and len(data) != int(cl):
                    raise ScopeError(a.status, "the answer ended early")
                return a.status, a.headers, data
        except urllib.error.HTTPError as e:
            if e.code in (301, 308) and e.headers.get("Location", "").startswith("https://"):
                raise ScopeError(e.code, "the scope answers on HTTPS only: use %s (with its fingerprint)"
                                 % e.headers["Location"].split("/api")[0]) from None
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

    # ------------------------------------------------------ logic analyzer
    def la_status(self):
        """The analyzers on the scope's USB ports, the sample rates, the
        largest capture and whether one is running."""
        return json.loads(self.get("/api/la"))

    def la_capture(self, rate=1000000, n=1000000, trig="", pre=10, wait=10):
        """One capture: rate (Sa/s, one of la_status()["rates"]), n samples,
        trig such as "0r" or "2f,3=1" (r rise, f fall, e edge, =0 / =1
        level; all must hold), pre (% before the trigger), wait (s for the
        trigger, 1..60). Returns a Logic. ScopeError 504: no trigger in time,
        409: the analyzer is in use, 503: no analyzer or a USB error."""
        form = {"rate": int(rate), "n": int(n), "trig": trig, "pre": int(pre), "wait": int(wait)}
        t = max(self.timeout, wait + 30 + n / rate)
        st, h, data = self._req("POST", "/api/la", urllib.parse.urlencode(form), timeout=t)
        return Logic(data, h.get("X-LA-Device", ""), int(h.get("X-LA-Ms") or 0), h.get("X-LA-Note", ""))


    # --------------------------------------------------- spectrum analyzer
    def spectrum_status(self):
        """The spectrum analyzer: "feature" and "busy" (1: on, running),
        "settings" {KEY: text}, "keys" (each setting's type, range or names) and
        "last", the newest results (STATUS, PEAK, RBW, MK1 "Hz,level", ...)."""
        return json.loads(self.get("/api/spec"))

    def spectrum_set(self, **settings):
        """Settings by their names, such as spectrum_set(MODE="ch1", CENTER=10e6,
        SPAN=1e6, UNIT="dBuV"). MODE turns the analyzer on and off: while it is on
        the scope's screen shows it. docs/SPECTRUM_SCPI.md lists the keys."""
        for k, v in settings.items():
            if isinstance(v, bool):
                v = int(v)
            self.post("/api/spec", {"key": k, "value": "%.10g" % v if isinstance(v, float) else v})

    def spectrum_do(self, action):
        """An action: "peak", "next", "mkr-center", "autorange", "freeze",
        "clear", "tg-start", "vsa", ... (docs/SPECTRUM_SCPI.md)."""
        self.post("/api/spec", {"key": "do", "value": action})

    def spectrum_trace(self):
        """The traces on the analyzer's screen (SpectrumTrace). ScopeError 404:
        the analyzer is off or has not finished its first picture."""
        return SpectrumTrace(self.get("/api/spec/trace"))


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
    p.add_argument("--fingerprint", help="HTTPS: the SHA-256 of the scope's certificate "
                   "(default: $DSOMOD_FINGERPRINT)")
    sub = p.add_subparsers(dest="cmd", required=True)
    sub.add_parser("fingerprint", help="show the SHA-256 of the certificate the scope shows (HTTPS)")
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
    la = sub.add_parser("la", help="the USB logic analyzer on the scope")
    la.add_argument("what", nargs="?", default="status", choices=("status", "capture"))
    la.add_argument("-r", "--rate", default="1M", help="samples per second (default 1M)")
    la.add_argument("-n", "--samples", default="1M", help="default 1M; k and M suffixes")
    la.add_argument("-t", "--trigger", default="", help="such as 0r or 2f,3=1")
    la.add_argument("-p", "--pre", type=int, default=10, help="%% before the trigger (default 10)")
    la.add_argument("-w", "--wait", type=int, default=10, help="s to wait for the trigger (default 10)")
    la.add_argument("-o", "--out", help=".sr (sigrok session) or raw bytes")
    y = sub.add_parser("spectrum", help="the scope's spectrum analyzer")
    y.add_argument("what", nargs="?", default="status", choices=("status", "set", "do", "trace"))
    y.add_argument("arg", nargs="*", help="set: KEY VALUE ...; do: ACTION; trace: FILE.csv")
    o = p.parse_args(argv)
    if o.cmd == "fingerprint":
        u = urllib.parse.urlsplit(o.host if "://" in o.host else "https://" + o.host)
        print(fingerprint(u.hostname, u.port or 443))
        return 0
    pw = o.password or os.environ.get("DSOMOD_PASSWORD") or getpass.getpass("dsomod password: ")
    sc = Scope(o.host, pw, fingerprint=o.fingerprint or os.environ.get("DSOMOD_FINGERPRINT") or None)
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
        elif o.cmd == "la":
            if o.what == "status":
                st = sc.la_status()
                for d in st["devices"]:
                    print("%s %s on %s, %d Mbit/s, %s" % (d["name"], d["id"], d["port"], d["speed"],
                          ("Kingst's firmware" if d.get("kingst") else "fx2lafw") + (" loaded" if d["fw"] else " not loaded yet")))
                if not st["devices"]:
                    print("no analyzer")
                print("rates: " + ", ".join(la_rate_text(r) for r in st["rates"]))
                print("at most %d samples%s" % (st["max"], "; a capture is running" if st["busy"] else ""))
            else:
                c = sc.la_capture(parse_count(o.rate), parse_count(o.samples), o.trigger, o.pre, o.wait)
                if o.out:
                    (c.save_sr if o.out.endswith(".sr") else c.save_bin)(o.out)
                print("%d samples at %s from %s in %d ms%s%s%s" % (
                      c.n, la_rate_text(c.rate), c.device, c.ms,
                      ", trigger at sample %d" % c.trig if c.trig is not None else "",
                      "; " + c.note if c.partial else "", "; " + o.out if o.out else ""))
                for ch in range(8):
                    lv, e = c.edges(ch)
                    print("D%d: starts %d, %d edges" % (ch, lv, len(e)))
        elif o.cmd == "spectrum":
            if o.what == "set":
                if not o.arg or len(o.arg) % 2:
                    p.error("spectrum set KEY VALUE ...")
                for i in range(0, len(o.arg), 2):
                    sc.spectrum_set(**{o.arg[i]: o.arg[i + 1]})
            elif o.what == "do":
                sc.spectrum_do(" ".join(o.arg) or p.error("spectrum do ACTION"))
            elif o.what == "trace":
                t = sc.spectrum_trace()
                if o.arg:
                    t.to_csv(o.arg[0])
                pk = t.peak() if "trace1" in t.rows else None
                print("%d points, %.9g to %.9g Hz, %s%s%s" % (t.n, t.f_lo, t.f_hi, ", ".join(t.rows),
                      "; peak %.4g %s at %.7g Hz" % (pk[1], t.unit, pk[0]) if pk else "",
                      "; " + o.arg[0] if o.arg else ""))
            else:
                st = sc.spectrum_status()
                if not st["feature"]:
                    print("the SPECTRUM feature is off")
                for k in st["keys"]:
                    v = st["settings"].get(k["key"], "")
                    if "names" in k and v.isdigit() and int(v) < len(k["names"]):
                        v = k["names"][int(v)]
                    print("%-10s %s" % (k["key"], v))
                for k, v in st["last"].items():
                    print("%s=%s" % (k, v))
    except ScopeError as e:
        print("dsomod_web: " + str(e), file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
