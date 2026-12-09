#!/usr/bin/env python3
"""Test vectors for the logic analyzer's protocol decoders.

Writes, into the directory given (default tests/la/vectors/):
  NAME.bin    raw samples, one byte a sample, D0 = bit 0 (as `dsomod la
              capture -o x.bin` writes them)
  NAME.json   how they were made and what a decoder must find in them:
              "rate"      samples a second
              "decoder"   the decoder and its channels, written as for
                          `dsomod la decode` (uart:CH:BAUD, i2c:SCL:SDA,
                          spi:CLK:MOSI:CS:MODE), the others alike
              "channels", "params"  the same, by name
              "expect"    what the signal holds, decoder-neutral (frames,
                          bytes, words, checksums and their verdicts), each
                          with "t", its start in seconds
              "tol_s"     how far a start time may be off
  index.json  the names

The signals are built here from the protocols' definitions (bit timing,
bit stuffing, CRCs and checksums computed independently of the decoders).
check_vectors.py runs the scope's decoders (la_decode.c: UART, I2C, SPI,
built for the PC) and the web page's (all but SWD, which has no decoder
yet) on them. Deterministic: run it again and the files are the same.

    python3 -I gen_vectors.py [OUTDIR]
"""
import json
import os
import sys


class Sig:
    """samples at a rate; each channel is a list of (time, level) steps"""

    def __init__(self, rate, idle=0xff):
        self.rate = rate
        self.steps = {c: [(0.0, (idle >> c) & 1)] for c in range(8)}
        self.end = 0.0

    def set(self, ch, t, level):
        self.steps[ch].append((t, level))
        self.end = max(self.end, t)

    def render(self, tail=0.0):
        n = int((self.end + tail) * self.rate) + 1
        out = bytearray(n)
        for ch, st in self.steps.items():
            st = sorted(st, key=lambda s: s[0])
            k, level = 0, st[0][1]
            for i in range(n):
                t = i / self.rate
                while k < len(st) and st[k][0] <= t + 1e-12:
                    level = st[k][1]
                    k += 1
                if level:
                    out[i] |= 1 << ch
        return bytes(out)


def write(outdir, name, sig, meta, tail):
    data = sig.render(tail)
    with open(os.path.join(outdir, name + '.bin'), 'wb') as f:
        f.write(data)
    meta = dict(meta)
    meta['name'] = name
    meta['file'] = name + '.bin'
    meta['rate'] = sig.rate
    meta['samples'] = len(data)
    with open(os.path.join(outdir, name + '.json'), 'w') as f:
        json.dump(meta, f, indent=1, sort_keys=True)
        f.write('\n')
    return name


# ------------------------------------------------------------------ UART-like
def uart_frame(sig, ch, t, byte, baud, stop_bits=1, data_bits=8):
    """8N1 (or 8N2), LSB first, idle high; returns the end time"""
    tb = 1.0 / baud
    sig.set(ch, t, 0)                                   # start bit
    for i in range(data_bits):
        sig.set(ch, t + (1 + i) * tb, (byte >> i) & 1)
    sig.set(ch, t + (1 + data_bits) * tb, 1)            # stop bit(s)
    return t + (1 + data_bits + stop_bits) * tb


# ------------------------------------------------------------------ UART, I2C, SPI
def gen_uart(outdir):
    rate, baud, ch = 1000000, 115200, 2
    tb = 1.0 / baud
    sig = Sig(rate)
    exp = []
    t = 200e-6                                              # idle first: a whole frame and more
    for v in b'Hi\r\n' + bytes([0x00, 0xff, 0x55]):
        exp.append(dict(t=t, type='byte', value=v, ok=True))
        t = uart_frame(sig, ch, t, v, baud) + tb
    # a framing error: the line stays low through the stop bit
    sig.set(ch, t, 0)
    for i in range(8):
        sig.set(ch, t + (1 + i) * tb, (0x41 >> i) & 1)
    sig.set(ch, t + 9 * tb, 0)
    sig.set(ch, t + 11 * tb, 1)
    exp.append(dict(t=t, type='byte', value=0x41, ok=False))
    t += 2e-3                                               # idle again, then in step
    exp.append(dict(t=t, type='byte', value=0x7e, ok=True))
    uart_frame(sig, ch, t, 0x7e, baud)
    return [write(outdir, 'uart_115200', sig, dict(
        protocol='uart', decoder='uart:%d:%d' % (ch, baud), channels=dict(rx=ch),
        params=dict(baud=baud), expect=exp, tol_s=2.0 / rate), 200e-6)]


def gen_i2c(outdir):
    rate, scl, sda = 4000000, 3, 4
    T = 10e-6                                               # 100 kHz
    sig = Sig(rate)
    exp = []
    t = 20e-6

    def start(t):
        sig.set(sda, t, 0)                                  # SDA falls while SCL is high
        sig.set(scl, t + T / 2, 0)
        exp.append(dict(t=t, type='start'))
        return t + T / 2

    def bit(t, v):                                          # t: SCL just went low
        sig.set(sda, t + T / 4, v)
        sig.set(scl, t + T / 2, 1)
        sig.set(scl, t + T, 0)
        return t + T

    def byte(t, v, ack, kind):
        t0 = t + T / 2                                      # the first rising SCL edge
        for i in range(8):
            t = bit(t, (v >> (7 - i)) & 1)
        t = bit(t, 0 if ack else 1)
        if kind == 'addr':
            exp.append(dict(t=t0, type='addr', addr=v >> 1, read=bool(v & 1), ack=ack))
        else:
            exp.append(dict(t=t0, type='byte', value=v, ack=ack))
        return t

    def stop(t):
        sig.set(sda, t + T / 4, 0)
        sig.set(scl, t + T / 2, 1)
        sig.set(sda, t + 3 * T / 4, 1)                      # SDA rises while SCL is high
        exp.append(dict(t=t + 3 * T / 4, type='stop'))
        return t + 2 * T

    for addr, rd, data in ((0x50, False, [(0x00, True), (0x10, True)]),
                           (0x50, True, [(0x42, True), (0x43, False)]),     # the master NAKs the last
                           (0x3c, False, [])):                               # nobody answers
        t = start(t)
        t = byte(t, addr << 1 | rd, addr != 0x3c, 'addr')
        for v, ack in data:
            t = byte(t, v, ack, 'byte')
        t = stop(t) + 3 * T
    return [write(outdir, 'i2c_100k', sig, dict(
        protocol='i2c', decoder='i2c:%d:%d' % (scl, sda), channels=dict(scl=scl, sda=sda),
        params={}, expect=exp, tol_s=2.0 / rate), 50e-6)]


def gen_spi(outdir):
    names = []
    rate, clk, mosi, cs = 4000000, 5, 6, 7
    T = 2e-6                                                # 500 kHz
    for mode in (0, 1, 2, 3):
        cpol, cpha = mode >> 1, mode & 1
        sig = Sig(rate, idle=0xff & ~((1 - cpol) << clk))
        exp = []
        t = 20e-6
        for word in ([0x9f, 0x00, 0x00], [0xa5, 0x5a], [0x01]):
            sig.set(cs, t, 0)
            t += T
            for v in word:
                for i in range(8):
                    b = (v >> (7 - i)) & 1
                    # CPHA 0: data before the first edge, read at it; CPHA 1: data at
                    # the first edge, read at the second
                    first, second = t + T / 2, t + T
                    if cpha == 0:
                        sig.set(mosi, t + T / 4, b)
                        read = first
                    else:
                        sig.set(mosi, first + T / 8, b)
                        read = second
                    sig.set(clk, first, 1 - cpol)
                    sig.set(clk, second, cpol)
                    if i == 0:
                        exp.append(dict(t=read, type='byte', value=v))
                    t += T
            t += T
            sig.set(cs, t, 1)
            sig.set(mosi, t, 1)
            t += 5 * T
        names.append(write(outdir, 'spi_mode%d' % mode, sig, dict(
            protocol='spi', decoder='spi:%d:%d:%d:%d' % (clk, mosi, cs, mode),
            channels=dict(clk=clk, mosi=mosi, cs=cs), params=dict(mode=mode),
            expect=exp, tol_s=2.0 / rate), 20e-6))
    return names


# ------------------------------------------------------------------ CAN
def can_crc15(bits):
    crc = 0
    for b in bits:
        nxt = b ^ ((crc >> 14) & 1)
        crc = (crc << 1) & 0x7fff
        if nxt:
            crc ^= 0x4599
    return crc


def can_bits(ident, ext, rtr, data):
    """the frame's bits from SOF to the end of the CRC, before stuffing"""
    b = [0]                                              # SOF
    if not ext:
        b += [(ident >> (10 - i)) & 1 for i in range(11)]
        b += [1 if rtr else 0, 0, 0]                     # RTR, IDE, r0
    else:
        a, bb = ident >> 18, ident & 0x3ffff
        b += [(a >> (10 - i)) & 1 for i in range(11)]
        b += [1, 1]                                      # SRR, IDE
        b += [(bb >> (17 - i)) & 1 for i in range(18)]
        b += [1 if rtr else 0, 0, 0]                     # RTR, r1, r0
    dlc = len(data)
    b += [(dlc >> (3 - i)) & 1 for i in range(4)]
    if not rtr:
        for byte in data:
            b += [(byte >> (7 - i)) & 1 for i in range(8)]
    crc = can_crc15(b)
    b += [(crc >> (14 - i)) & 1 for i in range(15)]
    return b, crc


def can_stuff(bits):
    out, run, last = [], 0, None
    for b in bits:
        out.append(b)
        run = run + 1 if b == last else 1
        last = b
        if run == 5:
            out.append(1 - b)
            last, run = 1 - b, 1
    return out


def can_frame(sig, ch, t, bitrate, ident, ext=False, rtr=False, data=(), ack=True,
              corrupt_crc=False):
    raw, crc = can_bits(ident, ext, rtr, list(data))
    if corrupt_crc:
        raw[-1] ^= 1                                     # a wrong CRC bit (stuffed as sent)
    wire = can_stuff(raw) + [1, 0 if ack else 1, 1] + [1] * 7
    tb = 1.0 / bitrate
    for i, b in enumerate(wire):
        sig.set(ch, t + i * tb, b)
    return t + (len(wire) + 3) * tb, crc


def gen_can(outdir):
    names = []
    rate, br, ch = 4000000, 500000, 0
    sig = Sig(rate)
    t = 20e-6
    exp = []
    frames = [
        dict(ident=0x123, data=[0x11, 0x22, 0x33]),
        dict(ident=0x7ff, data=[0xff, 0xff, 0xff, 0xff, 0x00, 0x00, 0x00, 0x00]),   # long runs: stuffing
        dict(ident=0x000, data=[]),
        dict(ident=0x555, rtr=True, data=[0, 0]),                                    # RTR, DLC 2
        dict(ident=0x1abcdef0 & 0x1fffffff, ext=True, data=[0xde, 0xad]),
        dict(ident=0x6bc, data=[0x42], ack=False),
        dict(ident=0x321, data=[0x01, 0x02], corrupt_crc=True),
    ]
    for f in frames:
        ext, rtr, ack = f.get('ext', False), f.get('rtr', False), f.get('ack', True)
        data = f['data']
        t0 = t
        t, crc = can_frame(sig, ch, t, br, f['ident'], ext, rtr, data, ack, f.get('corrupt_crc', False))
        ok = not f.get('corrupt_crc', False)
        exp.append(dict(t=t0, type='frame', id=f['ident'], ext=ext, rtr=rtr, dlc=len(data),
                        data=[] if rtr else data, crc=crc, crc_ok=ok, ack=ack))
        t += 30e-6
    names.append(write(outdir, 'can_500k', sig, dict(
        protocol='can', decoder='can:0:500000', channels=dict(rx=ch),
        params=dict(bitrate=br), expect=exp, tol_s=2.0 / br), 20e-6))
    return names


# ------------------------------------------------------------------ 1-Wire
def ow_crc8(data):
    crc = 0
    for byte in data:
        for _ in range(8):
            mix = (crc ^ byte) & 1
            crc >>= 1
            if mix:
                crc ^= 0x8c
            byte >>= 1
    return crc


def gen_onewire(outdir):
    rate, ch = 1000000, 1
    sig = Sig(rate)
    exp = []
    t = 50e-6

    def reset(t, presence=True):
        sig.set(ch, t, 0)
        sig.set(ch, t + 480e-6, 1)
        exp.append(dict(t=t, type='reset'))
        if presence:
            sig.set(ch, t + 480e-6 + 30e-6, 0)              # the device answers
            sig.set(ch, t + 480e-6 + 30e-6 + 120e-6, 1)
            exp.append(dict(t=t + 510e-6, type='presence'))
        return t + 960e-6

    def byte_out(t, v):
        t0 = t
        for i in range(8):
            bit = (v >> i) & 1
            sig.set(ch, t, 0)
            sig.set(ch, t + (6e-6 if bit else 60e-6), 1)
            t += 70e-6
        exp.append(dict(t=t0, type='byte', value=v))
        return t

    t = reset(t)
    t = byte_out(t, 0x33)                                   # READ ROM
    rom = [0x28, 0xff, 0x4c, 0x1a, 0x62, 0x16, 0x03]
    rom.append(ow_crc8(rom))
    for v in rom:
        t = byte_out(t, v)
    exp.append(dict(t=t, type='rom', rom=rom, crc_ok=True))
    t += 200e-6
    t = reset(t)
    t = byte_out(t, 0xcc)                                   # SKIP ROM
    t = byte_out(t, 0x44)                                   # CONVERT T
    t += 200e-6
    t = reset(t, presence=False)
    exp.append(dict(t=t - 960e-6 + 480e-6, type='no-presence'))
    return [write(outdir, 'onewire', sig, dict(
        protocol='onewire', decoder='1wire:1', channels=dict(dq=ch), params={},
        expect=exp, tol_s=10e-6), 100e-6)]


# ------------------------------------------------------------------ I2S / TDM
def gen_i2s(outdir):
    names = []
    rate = 8000000
    bclk_hz = 1000000                                       # 1 MHz bit clock
    # I2S: 16-bit words in 16-bit slots, WS low = left, data one clock late
    for fmt in ('i2s', 'lj'):
        sig = Sig(rate, idle=0x00)
        ck, ws, sd = 2, 3, 4
        tb = 1.0 / bclk_hz
        words = [(0x1234, 0xabcd), (0x8001, 0x7ffe), (0x0000, 0xffff)]
        exp = []
        delay = 1 if fmt == 'i2s' else 0
        # [ws, sd] per clock: 16 clocks a word, WS changes with the word; with the
        # delay the data come one clock later (the last LSB on one more clock)
        vals = [v for pair in words for v in pair]
        bits = [[(c // 16) % 2, 0] for c in range(16 * len(vals) + delay)]
        for j, v in enumerate(vals):
            for i in range(16):
                bits[16 * j + i + delay][1] = (v >> (15 - i)) & 1
        # left-justified: WS high = left (the common convention)
        if fmt == 'lj':
            for b in bits:
                b[0] ^= 1
        t = 10e-6
        # four clocks of the right word before: a decoder starts at a WS edge
        for i in range(4):
            ts = t - (4 - i) * tb
            sig.set(ck, ts, 0)
            sig.set(ws, ts, 1 if fmt == 'i2s' else 0)
            sig.set(ck, ts + tb / 2, 1)
        for i, (w, d) in enumerate(bits):
            ts = t + i * tb
            sig.set(ck, ts, 0)
            sig.set(ws, ts, w)
            sig.set(sd, ts, d)
            sig.set(ck, ts + tb / 2, 1)                     # data read at the rising edge
        sig.set(ck, t + len(bits) * tb, 0)
        for k, (left, right) in enumerate(words):
            tl = t + (2 * k * 16 + delay) * tb
            exp.append(dict(t=tl, type='word', ch='L', value=left))
            exp.append(dict(t=tl + 16 * tb, type='word', ch='R', value=right))
        dec = 'i2s:%d:%d:%d:16:%s' % (ck, ws, sd, fmt)
        names.append(write(outdir, 'i2s_' + fmt, sig, dict(
            protocol='i2s', decoder=dec, channels=dict(bclk=ck, ws=ws, sd=sd),
            params=dict(bits=16, format=fmt), expect=exp, tol_s=2 * tb), 10e-6))
    # TDM: 4 slots of 8 bits, a one-clock frame sync pulse, data one clock late
    sig = Sig(rate, idle=0x00)
    ck, fs, sd = 2, 3, 4
    tb = 1.0 / bclk_hz
    frames = [[0x11, 0x22, 0x33, 0x44], [0xa5, 0x5a, 0xff, 0x00]]
    exp = []
    t = 10e-6
    nb = len(frames) * 32 + 1
    sd_bits = [0] * nb
    fs_bits = [0] * nb
    for k, fr in enumerate(frames):
        fs_bits[k * 32] = 1
        for s, v in enumerate(fr):
            for i in range(8):
                sd_bits[k * 32 + s * 8 + i + 1] = (v >> (7 - i)) & 1
            exp.append(dict(t=t + (k * 32 + s * 8 + 1) * tb, type='word', slot=s, value=v))
    for i in range(4):                                      # clocks before: a frame sync edge to start on
        ts = t - (4 - i) * tb
        sig.set(ck, ts, 0)
        sig.set(ck, ts + tb / 2, 1)
    for i in range(nb):
        ts = t + i * tb
        sig.set(ck, ts, 0)
        sig.set(fs, ts, fs_bits[i])
        sig.set(sd, ts, sd_bits[i])
        sig.set(ck, ts + tb / 2, 1)
    sig.set(ck, t + nb * tb, 0)
    names.append(write(outdir, 'tdm4x8', sig, dict(
        protocol='tdm', decoder='tdm:%d:%d:%d:8:4' % (ck, fs, sd), channels=dict(bclk=ck, fs=fs, sd=sd),
        params=dict(bits=8, slots=4, delay=1), expect=exp, tol_s=2 * tb), 10e-6))
    return names


# ------------------------------------------------------------------ Manchester
def gen_manchester(outdir):
    names = []
    rate, br, ch = 2000000, 100000, 5
    tb = 1.0 / br
    payload = [0xa5, 0x3c, 0x00, 0xff]
    for conv in ('ieee', 'thomas'):
        sig = Sig(rate, idle=0x00)
        bits = [0, 1] * 4                                   # a preamble with changes
        for byte in payload:
            bits += [(byte >> (7 - i)) & 1 for i in range(8)]
        t = 20e-6
        for i, b in enumerate(bits):
            # IEEE 802.3: 1 = low then high (rising in the middle), 0 = high then low
            first = (1 - b) if conv == 'ieee' else b
            sig.set(ch, t + i * tb, first)
            sig.set(ch, t + i * tb + tb / 2, 1 - first)
        sig.set(ch, t + len(bits) * tb, 0)
        exp = []
        t_pay = t + 8 * tb
        exp.append(dict(t=t, type='bits', bits=bits))
        for k, v in enumerate(payload):
            exp.append(dict(t=t_pay + 8 * k * tb, type='byte', value=v))
        names.append(write(outdir, 'manchester_' + conv, sig, dict(
            protocol='manchester', decoder='manchester:%d:%d:%s' % (ch, br, conv),
            channels=dict(data=ch), params=dict(bitrate=br, convention=conv, msb_first=True),
            expect=exp, tol_s=tb), 50e-6))
    return names


# ------------------------------------------------------------------ LIN
def lin_pid(ident):
    p0 = (ident ^ (ident >> 1) ^ (ident >> 2) ^ (ident >> 4)) & 1
    p1 = 1 ^ (((ident >> 1) ^ (ident >> 3) ^ (ident >> 4) ^ (ident >> 5)) & 1)
    return ident | (p0 << 6) | (p1 << 7)


def lin_checksum(data, pid=None):
    s = pid if pid is not None else 0
    for d in data:
        s += d
        if s > 255:
            s -= 255
    return (~s) & 0xff


def gen_lin(outdir):
    rate, baud, ch = 500000, 19200, 6
    tb = 1.0 / baud
    sig = Sig(rate)
    exp = []
    t = 100e-6
    msgs = [(0x10, [0x01, 0x02, 0x03, 0x04], True), (0x3c, [0x80, 0x7f], False),
            (0x22, [0x55], True)]
    for ident, data, enhanced in msgs:
        t0 = t
        sig.set(ch, t, 0)                                   # break: 13 bit times
        sig.set(ch, t + 13 * tb, 1)
        t += 14 * tb                                        # break delimiter
        exp.append(dict(t=t0, type='break'))
        t = uart_frame(sig, ch, t, 0x55, baud)
        pid = lin_pid(ident)
        t = uart_frame(sig, ch, t, pid, baud)
        for d in data:
            t = uart_frame(sig, ch, t, d, baud)
        cs = lin_checksum(data, pid if enhanced else None)
        t = uart_frame(sig, ch, t, cs, baud)
        exp.append(dict(t=t0, type='frame', id=ident, pid=pid, data=data, checksum=cs,
                        checksum_model='enhanced' if enhanced else 'classic', ok=True))
        t += 2e-3
    return [write(outdir, 'lin_19200', sig, dict(
        protocol='lin', decoder='lin:%d:%d' % (ch, baud), channels=dict(rx=ch),
        params=dict(baud=baud), expect=exp, tol_s=2 * tb), 1e-3)]


# ------------------------------------------------------------------ DMX512
def gen_dmx(outdir):
    rate, ch = 2000000, 7
    baud = 250000
    sig = Sig(rate)
    exp = []
    t = 20e-6
    sig.set(ch, t, 0)                                       # break 100 us
    sig.set(ch, t + 100e-6, 1)                              # mark after break 12 us
    exp.append(dict(t=t, type='break'))
    t += 112e-6
    slots = [0x00, 0xff, 0x80, 0x01, 0x10]                  # start code, then 4 slots
    for i, v in enumerate(slots):
        exp.append(dict(t=t, type='slot', slot=i, value=v))
        t = uart_frame(sig, ch, t, v, baud, stop_bits=2)
    return [write(outdir, 'dmx512', sig, dict(
        protocol='dmx512', decoder='dmx:%d' % ch, channels=dict(data=ch), params={},
        expect=exp, tol_s=8e-6), 100e-6)]


# ------------------------------------------------------------------ PWM
def gen_pwm(outdir):
    rate, ch = 1000000, 0
    sig = Sig(rate, idle=0x00)
    exp = []
    t = 10e-6
    period = 1e-3
    for duty in (25.0, 50.0, 75.0, 10.0, 90.0):
        sig.set(ch, t, 1)
        sig.set(ch, t + period * duty / 100, 0)
        exp.append(dict(t=t, type='period', period_s=period, duty_pct=duty))
        t += period
    sig.set(ch, t, 1)                                       # the last period's end
    sig.set(ch, t + 100e-6, 0)
    return [write(outdir, 'pwm_1k', sig, dict(
        protocol='pwm', decoder='pwm:%d' % ch, channels=dict(data=ch), params={},
        expect=exp, tol_s=2e-6), 200e-6)]


# ------------------------------------------------------------------ SWD
def gen_swd(outdir):
    rate, clk_hz = 8000000, 500000
    ck, io = 3, 4
    tb = 1.0 / clk_hz
    sig = Sig(rate, idle=0x10)                              # SWCLK low, SWDIO high
    exp = []
    seq = []                                                # SWDIO level per clock

    def parity(v, n):
        p = 0
        for i in range(n):
            p ^= (v >> i) & 1
        return p

    seq += [1] * 52                                         # line reset
    seq += [0, 0]                                           # idle
    marks = []

    def xfer(apndp, rnw, addr, ack, data):
        a2, a3 = (addr >> 2) & 1, (addr >> 3) & 1
        p = (apndp + rnw + a2 + a3) & 1
        marks.append(len(seq))
        req = [1, apndp, rnw, a2, a3, p, 0, 1]
        seq.extend(req)
        seq.append(1)                                       # turnaround
        seq.extend([(ack >> i) & 1 for i in range(3)])      # ACK, LSB first
        if ack != 1:
            seq.append(1)
            return
        if rnw:
            seq.extend([(data >> i) & 1 for i in range(32)])
            seq.append(parity(data, 32))
            seq.append(1)                                   # turnaround
        else:
            seq.append(1)                                   # turnaround
            seq.extend([(data >> i) & 1 for i in range(32)])
            seq.append(parity(data, 32))
        seq.extend([0, 0])                                  # idle

    xfer(0, 1, 0x0, 1, 0x2ba01477)                          # read DP IDCODE
    xfer(0, 0, 0x8, 1, 0x000000f0)                          # write DP SELECT
    xfer(1, 1, 0xc, 1, 0x12345678)                          # read AP 0xC
    xfer(1, 1, 0x4, 2, 0)                                   # WAIT
    t = 10e-6
    for i, v in enumerate(seq):
        ts = t + i * tb
        sig.set(io, ts, v)                                  # changes while SWCLK is low
        sig.set(ck, ts + tb / 4, 1)                         # read at the rising edge
        sig.set(ck, ts + 3 * tb / 4, 0)
    sig.set(io, t + len(seq) * tb, 1)
    exp += [dict(t=t, type='line-reset'),
            dict(t=t + marks[0] * tb, type='transfer', ap=False, read=True, addr=0, ack='OK', data=0x2ba01477, parity_ok=True),
            dict(t=t + marks[1] * tb, type='transfer', ap=False, read=False, addr=8, ack='OK', data=0xf0, parity_ok=True),
            dict(t=t + marks[2] * tb, type='transfer', ap=True, read=True, addr=0xc, ack='OK', data=0x12345678, parity_ok=True),
            dict(t=t + marks[3] * tb, type='transfer', ap=True, read=True, addr=4, ack='WAIT')]
    return [write(outdir, 'swd', sig, dict(
        protocol='swd', decoder='swd:%d:%d' % (ck, io), channels=dict(swclk=ck, swdio=io), params={},
        expect=exp, tol_s=2 * tb), 20e-6)]


def main():
    outdir = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)), 'vectors')
    os.makedirs(outdir, exist_ok=True)
    names = []
    for g in (gen_uart, gen_i2c, gen_spi, gen_can, gen_onewire, gen_i2s, gen_manchester, gen_lin, gen_dmx, gen_pwm, gen_swd):
        names += g(outdir)
    with open(os.path.join(outdir, 'index.json'), 'w') as f:
        json.dump(sorted(names), f, indent=1)
        f.write('\n')
    print('%d vectors in %s' % (len(names), outdir))


if __name__ == '__main__':
    main()
