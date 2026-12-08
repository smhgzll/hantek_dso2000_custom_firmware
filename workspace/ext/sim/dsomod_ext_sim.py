#!/usr/bin/env python3
"""dsomod_ext_sim.py - a simulated dsomod external module (docs/EXT_MODULE.md),
for testing dsomod without an ESP32 or RP2040. Standard library only.

    dsomod_ext_sim.py --listen [HOST:]PORT     a module on the network: dsomod's
                                               EXT_LINK=tcp:HOST:PORT
    dsomod_ext_sim.py --connect HOST:PORT      connect to a socket, e.g. QEMU's
                                               usb-serial chardev (the emulator's
                                               EXTSERIAL=PORT: an FTDI adapter)
    dsomod_ext_sim.py --test [FILE]            the protocol vectors (../protocol_v1.txt)

It answers like the reference firmware (firmware/dsomod_ext): pins 0..7 are
looped back (GPIO? n answers what GPIO n,v set, FREQ? n the frequency PWM n
set, after one second as on the board). READ? gives a temperature, a battery
voltage and an ADC value that change slowly, and how many commands it has
answered.
"""
import argparse
import math
import os
import re
import socket
import sys
import threading
import time

VERSION = "0.9.0"
NPINS = 8
LINE_MAX = 200


class Module:
    def __init__(self, board="sim", fast=False):
        self.board = board
        self.out = [0] * NPINS
        self.pwm = [0] * NPINS
        self.count = 0
        self.t0 = time.time()
        self.fast = fast                       # FREQ? without the one-second wait
        self.lock = threading.Lock()

    @staticmethod
    def _args(s, k, last_float=False):
        s = s.strip()
        if not s:
            return []
        parts = [p.strip() for p in s.split(",")]
        if len(parts) > k or any(p == "" for p in parts):
            return None
        try:
            vals = [int(p) for p in parts[:-1]]
            vals.append(float(parts[-1]) if last_float and len(parts) == k else int(parts[-1]))
        except ValueError:
            return None
        return vals

    def handle(self, line):
        with self.lock:
            self.count += 1
            return self._handle(line)

    def _handle(self, line):
        line = line.rstrip("\r ")
        if len(line) > LINE_MAX:
            return "ERR line too long"
        word, _, rest = line.partition(" ")
        pins = "pins 0..%d" % (NPINS - 1)
        ok_pin = lambda p: 0 <= p < NPINS        # noqa: E731
        if word == "HELLO?":
            return "DSOMOD-EXT 1 %s %s" % (self.board, VERSION)
        if word == "CAPS?":
            return "READ,GPIO,PWM,FREQ,PULSE"
        if word == "READ?":
            t = time.time() - self.t0
            r = [("temp", 23.0 + 0.5 * math.sin(t / 30), "C", 1), ("vbat", 3.70 + 0.01 * math.sin(t / 7), "V", 3),
                 ("adc0", 1650 + 20 * math.sin(t), "mV", 0), ("count", self.count, "", 0)]
            return ";".join("%s=%.*f%s" % (n, d, v, " " + u if u else "") for n, v, u, d in r)
        if word == "GPIO":
            a = self._args(rest, 2)
            if not a or len(a) != 2 or not ok_pin(a[0]) or a[1] not in (0, 1):
                return "ERR GPIO pin,0|1 (%s)" % pins
            self.out[a[0]] = a[1]
            return "OK"
        if word == "GPIO?":
            a = self._args(rest, 1)
            if not a or len(a) != 1 or not ok_pin(a[0]):
                return "ERR GPIO? pin (%s)" % pins
            return str(self.out[a[0]])
        if word == "PWM":
            a = self._args(rest, 3, last_float=True)
            if not a or len(a) != 3 or not ok_pin(a[0]) or not 0 <= a[1] <= 40000000 or not 0 <= a[2] <= 100:
                return "ERR PWM pin,hz,duty (hz 0..40000000, duty 0..100)"
            self.pwm[a[0]] = a[1]
            return "OK"
        if word == "FREQ?":
            a = self._args(rest, 1)
            if not a or len(a) != 1 or not ok_pin(a[0]):
                return "ERR FREQ? pin (%s)" % pins
            if not self.fast:
                time.sleep(1.0)
            return str(self.pwm[a[0]])
        if word == "PULSE":
            a = self._args(rest, 2)
            if not a or len(a) != 2 or not ok_pin(a[0]) or not 1 <= a[1] <= 1000000:
                return "ERR PULSE pin,us (us 1..1000000)"
            return "OK"
        return "ERR unknown command"


def serve(conn, mod, name):
    """answer every line that comes on conn until it closes"""
    buf = b""
    try:
        while True:
            d = conn.recv(4096)
            if not d:
                return
            buf += d
            while b"\n" in buf:
                ln, buf = buf.split(b"\n", 1)
                cmd = ln.decode("ascii", "replace")
                ans = mod.handle(cmd)
                print("%s: %s -> %s" % (name, cmd.strip(), ans), flush=True)
                conn.sendall(ans.encode("ascii") + b"\r\n")
            if len(buf) > 4 * LINE_MAX:
                buf = b""
    except OSError:
        return
    finally:
        conn.close()


def run_test(path, mod):
    bad = n = 0
    for ln in open(path):
        ln = ln.rstrip("\n")
        if not ln or ln.startswith("#") or " | " not in ln:
            continue
        cmd, want = ln.split(" | ", 1)
        got = mod.handle(cmd)
        good = re.fullmatch(want, got) is not None
        n += 1
        bad += not good
        print("%s %-20s -> %s" % ("ok  " if good else "FAIL", cmd, got))
    print("%d of %d FAILED" % (bad, n) if bad else "all %d passed" % n)
    return 1 if bad else 0


def main():
    p = argparse.ArgumentParser(description="a simulated dsomod external module")
    g = p.add_mutually_exclusive_group(required=True)
    g.add_argument("--listen", metavar="[HOST:]PORT")
    g.add_argument("--connect", metavar="HOST:PORT")
    g.add_argument("--test", nargs="?", const=os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "protocol_v1.txt"))
    p.add_argument("--board", default="sim")
    a = p.parse_args()
    if a.test:
        return run_test(a.test, Module(a.board, fast=True))
    mod = Module(a.board)
    if a.connect:
        host, port = a.connect.rsplit(":", 1)
        while True:
            try:
                c = socket.create_connection((host, int(port)), timeout=5)
            except OSError as e:
                print("connect %s: %s; again in 2 s" % (a.connect, e), flush=True)
                time.sleep(2)
                continue
            c.settimeout(None)
            print("connected to %s" % a.connect, flush=True)
            serve(c, mod, "serial")
            print("closed; again in 2 s", flush=True)
            time.sleep(2)
    host, _, port = a.listen.rpartition(":")
    s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind((host or "0.0.0.0", int(port)))
    s.listen(4)
    print("listening on %s:%s" % (host or "0.0.0.0", port), flush=True)
    while True:
        c, addr = s.accept()
        threading.Thread(target=serve, args=(c, mod, "%s:%d" % addr), daemon=True).start()


if __name__ == "__main__":
    sys.exit(main())
