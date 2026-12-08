#!/usr/bin/env python3
"""mDNS test helper for the suniv guest (run in the container, cwd emu/; the
emulator started with USBNET=1).
  mdns.py fwd                  hostfwd udp 127.0.0.1:5354 -> guest :5353 (QMP/HMP)
  mdns.py q NAME TYPE [port]   legacy unicast mDNS query (TYPE A|PTR|SRV|TXT),
                               e.g. mdns.py q phoenix.local A
Avahi answers a query sent from a port other than 5353 directly to the sender
(RFC 6762 section 6.7), so slirp carries the answer back."""
import json, os, random, socket, struct, sys

B = os.environ.get('SUNIV_B', 'build/suniv')   # INSTANCE=2: build/suniv2


def hmp(cmd):
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    s.connect(os.path.join(B, 'qmp.sock'))
    f = s.makefile('rw')
    f.readline()
    for c in ({'execute': 'qmp_capabilities'},
              {'execute': 'human-monitor-command', 'arguments': {'command-line': cmd}}):
        f.write(json.dumps(c) + '\n')
        f.flush()
        while True:
            r = json.loads(f.readline())
            if 'return' in r or 'error' in r:
                break
    return r


T = {'A': 1, 'PTR': 12, 'TXT': 16, 'SRV': 33}
R = {v: k for k, v in T.items()}


def name_enc(n):
    return b''.join(bytes([len(x)]) + x.encode() for x in n.rstrip('.').split('.')) + b'\0'


def name_dec(p, o):
    out, jumped, end = [], False, o
    while True:
        l = p[o]
        if l == 0:
            o += 1
            break
        if l & 0xC0 == 0xC0:
            if not jumped:
                end = o + 2
            o = ((l & 0x3F) << 8) | p[o + 1]
            jumped = True
            continue
        out.append(p[o + 1:o + 1 + l].decode(errors='replace'))
        o += 1 + l
    return '.'.join(out), (end if jumped else o)


def query(name, typ, port=5354):
    qid = random.randint(1, 65535)
    pkt = struct.pack('>HHHHHH', qid, 0, 1, 0, 0, 0) + name_enc(name) + struct.pack('>HH', T[typ], 1)
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.settimeout(3)
    s.sendto(pkt, ('127.0.0.1', port))
    try:
        p, _ = s.recvfrom(4096)
    except socket.timeout:
        print('no answer')
        return 1
    rid, fl, qd, an, ns, ar = struct.unpack('>HHHHHH', p[:12])
    print(f'id {"ok" if rid == qid else "MISMATCH"} flags {fl:#06x} an {an} ar {ar}')
    o = 12
    for _ in range(qd):
        _, o = name_dec(p, o)
        o += 4
    for i in range(an + ns + ar):
        n, o = name_dec(p, o)
        t, c, ttl, rl = struct.unpack('>HHIH', p[o:o + 10])
        o += 10
        d = p[o:o + rl]
        if t == 1:
            v = socket.inet_ntoa(d)
        elif t == 12:
            v = name_dec(p, o)[0]
        elif t == 33:
            v = f'port {struct.unpack(">H", d[4:6])[0]} target {name_dec(p, o + 6)[0]}'
        else:
            v = repr(d[:40])
        print(f'  {"an" if i < an else "ar"} {n} {R.get(t, t)} ttl {ttl} {v}')
        o += rl
    return 0


a = sys.argv[1:]
if a[0] == 'fwd':
    print(hmp('hostfwd_add usbnet udp:127.0.0.1:5354-:5353'))
else:
    sys.exit(query(a[1], a[2], int(a[3]) if len(a) > 3 else 5354))
