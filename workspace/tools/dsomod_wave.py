#!/usr/bin/env python3
"""dsomod_wave.py - turn a record saved by "dsomod wave" into CSV.

    dsomod_wave.py dsomod_wave_001.bin > rec.csv     time (s) and volts per channel
    dsomod_wave.py --raw FILE                        ADC counts instead of volts
    dsomod_wave.py --info FILE                       only the record's settings

    ssh admin@SCOPE dsomod wave - > rec.bin          fetch over the network

The file is phoenix's answer to PRIVate:WAVeform:DATA:ALL?: the first 128-byte
header, then the samples (signed bytes) in 2000-byte blocks that take turns
between the enabled channels (CH1, CH2, CH1, ...). The layout is described in
docs/QUICK_FETCH.md. Volts = (sample - channel offset) / 25 * V/div, with the
V/div of the header (the probe factor is already in it). That formula, the
offsets and the block order were checked in the emulator against phoenix's
own Vmax/Vmin measurements, not yet on a real scope.

The time column counts from the first sample (1 / sample rate per sample); it
is not relative to the trigger.

Python 3, standard library only.
"""
import argparse
import struct
import sys

HDR = 128
BLOCK = 2000
COUNTS_PER_DIV = 25


def num(b, default=None):
    """an ASCII number field; NULs and blanks mean "not set" """
    t = b.replace(b"\0", b"").strip()
    try:
        return float(t)
    except ValueError:
        return default


def parse_header(h):
    if len(h) < HDR or h[:2] != b"#9":
        raise ValueError("not a dsomod wave file (no '#9' header)")
    info = {
        "packet": int(num(h[2:11], 0)),
        "total": int(num(h[11:20], 0)),
        "position": int(num(h[20:29], 0)),
        "running": chr(h[29]),
        "trigger": chr(h[30]),
        # the manual calls bytes 31..46 "channel offsets"; this firmware puts
        # the time base (ps, uint32) at 31, then 4 bytes not understood, then
        # the offsets of CH1..CH4 in ADC counts (int16) at 39, 41, 43, 45
        "timebase_s": float("%g" % (struct.unpack_from("<I", h, 31)[0] * 1e-12)),
        "unknown_35": h[35:39].hex(),
        "offset": list(struct.unpack_from("<4h", h, 39)),
        "vdiv": [num(h[47 + 7 * i:54 + 7 * i]) for i in range(4)],
        "enabled": [h[75 + i:76 + i] == b"1" for i in range(4)],
        "srate": num(h[79:88]),
        "multiple": num(h[88:94]),
        "trigger_time": num(h[94:103]),
        "start_time": num(h[103:112]),
    }
    return info


def channels(info, data):
    """de-interleave the 2000-byte blocks -> {channel number: [counts]}"""
    on = [i + 1 for i in range(4) if info["enabled"][i]]
    if not on:
        raise ValueError("no channel is enabled in the header")
    out = {c: bytearray() for c in on}
    for k in range(0, len(data), BLOCK):
        out[on[(k // BLOCK) % len(on)]] += data[k:k + BLOCK]
    return {c: [v - 256 if v > 127 else v for v in b] for c, b in out.items()}


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("file", help='a file written by "dsomod wave" ("-" = stdin)')
    ap.add_argument("--raw", action="store_true", help="ADC counts instead of volts")
    ap.add_argument("--info", action="store_true", help="print the settings only")
    a = ap.parse_args()
    raw = sys.stdin.buffer.read() if a.file == "-" else open(a.file, "rb").read()
    info = parse_header(raw[:HDR])
    data = raw[HDR:HDR + info["total"]]
    if a.info or len(data) < info["total"]:
        for k, v in info.items():
            print("%-13s %s" % (k, v), file=sys.stdout if a.info else sys.stderr)
        if len(data) < info["total"]:
            print("file has %d of %d sample bytes" % (len(data), info["total"]), file=sys.stderr)
        if a.info:
            return 0
    ch = channels(info, data)
    names = sorted(ch)
    dt = 1.0 / info["srate"] if info["srate"] else None
    print(",".join(["t_s" if dt else "n"] + ["CH%d%s" % (c, "" if a.raw else "_V") for c in names]))
    n = min(len(v) for v in ch.values())
    scale = {c: (info["vdiv"][c - 1] or 0) / COUNTS_PER_DIV for c in names}
    w = sys.stdout.write
    for i in range(n):
        row = ["%.9g" % (i * dt) if dt else str(i)]
        for c in names:
            v = ch[c][i]
            row.append(str(v) if a.raw else "%.5g" % ((v - info["offset"][c - 1]) * scale[c]))
        w(",".join(row) + "\n")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, ValueError) as e:
        print("dsomod_wave: %s" % e, file=sys.stderr)
        sys.exit(1)
