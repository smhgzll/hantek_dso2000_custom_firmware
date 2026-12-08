#!/usr/bin/env python3
"""Test of the network SCPI password (scpi.c) against a running scope or emulator.

    python3 scpi_auth_test.py HOST PORT PASSWORD [--lockout]

The scope must have that password set (dsomod scpi-password set PASSWORD).
Checks: a new connection is locked (a query gets no answer, :SYSTem:ERRor?
says -203), a wrong password is refused (-224) after about 1 s, the right one
unlocks (:SYSTem:PASSword:CENable:STATe? 1) and the query is answered,
:SYSTem:PASSword:CDISable locks again. --lockout also sends 5 wrong
passwords and checks that the address is then locked out (-203 "locked out")
even with the right password; it then waits for the 30 s to pass.
Uses :TIMebase:SCALe? as the protected query (no *IDN?: it holds the serial).
"""
import socket
import sys
import time


class Conn:
    def __init__(self, host, port):
        self.s = socket.create_connection((host, port), timeout=10)
        self.buf = b""

    def send(self, line):
        self.s.sendall(line.encode() + b"\n")

    def ask(self, line, timeout=3.0):
        self.send(line)
        self.s.settimeout(timeout)
        try:
            while b"\n" not in self.buf:
                d = self.s.recv(4096)
                if not d:
                    return None
                self.buf += d
        except socket.timeout:
            return None
        line, _, self.buf = self.buf.partition(b"\n")
        return line.decode(errors="replace")

    def close(self):
        self.s.close()


def main():
    host, port, pw = sys.argv[1], int(sys.argv[2]), sys.argv[3]
    lockout = "--lockout" in sys.argv
    fails = 0

    def check(name, cond, got=None):
        nonlocal fails
        print("%-44s %s%s" % (name, "ok" if cond else "FAIL", "" if cond or got is None else "  (got %r)" % got))
        if not cond:
            fails += 1

    c = Conn(host, port)
    a = c.ask(":SYSTem:PASSword:CENable:STATe?")
    check("new connection is locked (STATe? 0)", a == "0", a)
    a = c.ask(":TIMebase:SCALe?", timeout=2)
    check("query while locked: no answer", a is None, a)
    a = c.ask(":SYST:ERR?")
    check("error queue: -203 Command protected", a is not None and a.startswith("-203,"), a)
    a = c.ask(":SYST:ERR?")
    check("error queue then empty", a == '0,"No error"', a)
    t0 = time.time()
    c.send(':SYSTem:PASSword "wrong-%s"' % pw)
    a = c.ask(":SYST:ERR?")
    dt = time.time() - t0
    check("wrong password: -224", a is not None and a.startswith("-224,"), a)
    check("wrong password costs about 1 s (%.2f s)" % dt, dt >= 0.9)
    a = c.ask(":SYST:PASS:CEN:STAT?")
    check("still locked", a == "0", a)
    c.send(':SYSTem:PASSword "%s"' % pw.replace('"', '""'))
    a = c.ask(":SYSTem:PASSword:CENable:STATe?")
    check("right password: unlocked (STATe? 1)", a == "1", a)
    a = c.ask(":TIMebase:SCALe?", timeout=8)
    check("query answered after unlock", a is not None and len(a) > 0, a)
    c.send(":SYSTem:PASSword:CDISable")
    a = c.ask(":SYST:PASS:CEN:STAT?")
    check("CDISable locks again", a == "0", a)
    a = c.ask(":TIMebase:SCALe?", timeout=2)
    check("query after CDISable: no answer", a is None, a)
    c.send(":SYST:PASS:CEN '%s'" % pw.replace("'", "''"))
    a = c.ask(":SYST:PASS:CEN:STAT?")
    check("short form, single quotes: unlocked", a == "1", a)
    c.close()

    c = Conn(host, port)
    c.send(':SYST:PASS "%s" junk' % pw)
    a = c.ask(":SYST:ERR?")
    check("junk after the quoted password: -102", a is not None and a.startswith("-102,"), a)
    c.send(":SYST:PASS %s" % pw)
    a = c.ask(":SYST:PASS:CEN:STAT?")
    check("unquoted password: unlocked", a == "1", a)
    c.close()

    if lockout:
        c = Conn(host, port)
        for i in range(5):
            c.send(':SYST:PASS "wrong%d"' % i)
        a = c.ask(":SYST:PASS:CEN:STAT?", timeout=10)
        check("5 wrong passwords: still locked", a == "0", a)
        c.send(':SYST:PASS "%s"' % pw)
        a = c.ask(":SYST:PASS:CEN:STAT?")
        check("then the right one is not even checked", a == "0", a)
        errs = []
        for _ in range(8):
            e = c.ask(":SYST:ERR?")
            if not e or e.startswith("0,"):
                break
            errs.append(e)
        check("last error says locked out", bool(errs) and "locked out" in errs[-1], errs[-1:] or None)
        c.close()
        print("waiting 31 s for the lock-out to end")
        time.sleep(31)
        c = Conn(host, port)
        c.send(':SYST:PASS "%s"' % pw)
        a = c.ask(":SYST:PASS:CEN:STAT?")
        check("after 30 s the right password works again", a == "1", a)
        c.close()

    print("PASS" if not fails else "%d FAILED" % fails)
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
