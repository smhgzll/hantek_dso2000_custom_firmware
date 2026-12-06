# gdb script: log phoenix's FPGA accesses on the hantek-dso2c10 emulator.
#
#   GDB=1234 suniv/run.sh --headless
#   gdb -batch -x suniv/fpga-trace.py      (FT_SECONDS=60 FT_OUT=build/suniv/fpga-trace.log)
#
# Breakpoints sit on the register helpers of phoenix 20250418 (stripped; the
# addresses were found by hand, see the FPGA notes in suniv/README.md). QEMU
# checks breakpoints by virtual address in every process, so each hit first
# checks that phoenix's code is mapped there. Each line: time, helper,
# arguments, return address (caller).
import os
import signal
import struct
import threading
import time

import gdb

PORT = os.environ.get('FT_PORT', '1234')
OUT = os.environ.get('FT_OUT', 'build/suniv/fpga-trace.log')
SECONDS = float(os.environ.get('FT_SECONDS', '60'))

# address: (name, first instruction word, formatter)
HELPERS = {
    0xbf3f0: ('rd16', 0xe92d4030, lambda r: 'reg %d' % r['r0']),
    0xbf43c: ('rd32', 0xe92d4030, lambda r: 'reg %d' % r['r0']),
    0xbf4a4: ('rd64', 0xe92d40f0, lambda r: 'reg %d' % r['r0']),
    0xbf6a8: ('wr16', 0xe59f3044, lambda r: 'reg 0x%02x = 0x%04x' % (r['r0'], r['r1'] & 0xffff)),
    0xbf6f8: ('wr32', 0xe92d41f0, lambda r: 'reg 0x%02x = 0x%08x' % (r['r0'], r['r1'])),
    0xbf238: ('bulk_rd', 0xe92d4030,
              lambda r: 'p0 %d addr 0x%06x len %d mode %d p5 %d'
              % (r['r0'] & 0xff, r['r1'], r['r3'], r['s0'], r['s1'] & 0xff)),
    0xbf2d4: ('bulk_wr', 0xe92d4ff0, lambda r: 'r0 %d len %d' % (r['r0'], r['r2'])),
    0xbf3bc: ('cmd_a4', 0xe52de004, lambda r: ''),
}

inf = None
log = open(OUT, 'w')
t0 = time.time()
counts = {}


def u32(addr):
    return struct.unpack('<I', bytes(inf.read_memory(addr, 4)))[0]


class Probe(gdb.Breakpoint):
    def __init__(self, addr, name, word, fmt):
        super().__init__('*0x%x' % addr, internal=True)
        self.addr, self.name, self.word, self.fmt = addr, name, word, fmt

    def stop(self):
        try:
            if u32(self.addr) != self.word:
                return False                    # another process
            fr = gdb.selected_frame()
            r = {n: int(fr.read_register(n)) & 0xffffffff
                 for n in ('r0', 'r1', 'r2', 'r3', 'lr', 'sp')}
            r['s0'] = u32(r['sp'])
            r['s1'] = u32(r['sp'] + 4)
            # the one-register getters (b5f50, b6004 ...) start with
            # push {lr}; sub sp, #12: their caller is at [sp + 12]
            r['s3'] = u32(r['sp'] + 12)
            counts[self.name] = counts.get(self.name, 0) + 1
            via = ' via 0x%x' % r['s3'] if self.name == 'rd16' else ''
            log.write('%8.3f %-7s %-40s from 0x%x%s\n'
                      % (time.time() - t0, self.name, self.fmt(r), r['lr'], via))
        except gdb.error as e:
            log.write('error %s\n' % e)
        return False


gdb.execute('set pagination off')
gdb.execute('set confirm off')
gdb.execute('set architecture arm')
gdb.execute('target remote 127.0.0.1:%s' % PORT)
inf = gdb.selected_inferior()
probes = [Probe(a, n, w, f) for a, (n, w, f) in HELPERS.items()]


def stopper():
    time.sleep(SECONDS)
    os.kill(os.getpid(), signal.SIGINT)     # like Ctrl-C: stops the target


# Always detach: QEMU drops the breakpoints only on a detach packet. If gdb
# went away without one they stay armed and the VM stops in "debug" state
# at the next hit (fix: gdb -batch -ex 'target remote :1234' -ex detach).
# The SIGINT can arrive while a stop() callback runs and then surfaces as a
# KeyboardInterrupt, not a gdb.error.
threading.Thread(target=stopper, daemon=True).start()
try:
    gdb.execute('continue')
except (gdb.error, KeyboardInterrupt):
    pass
finally:
    log.write('# %s\n' % ', '.join('%s %d' % kv for kv in sorted(counts.items())))
    log.close()
    for bp in probes:
        try:
            bp.delete()
        except (gdb.error, KeyboardInterrupt):
            pass
    gdb.execute('detach')
