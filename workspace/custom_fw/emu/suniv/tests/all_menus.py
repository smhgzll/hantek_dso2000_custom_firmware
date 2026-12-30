#!/usr/bin/env python3
"""Regression test: every one of phoenix's side menus that dsomod adds items
to (nograb.so, src/dsomod/menuext.c). In 0.12.2 and 0.12.3 the items were
shown in most of them but did nothing, and native_menu.py, which opens
Utility only, did not see it.

Needs a headless suniv emulator with dsomod installed. Run inside the
container, from custom_fw/emu (instance N: -e SUNIV_B=build/sunivN ...-sunivN):

  podman exec dsomod-suniv python3 -u suniv/tests/all_menus.py

Through the front panel, with NATIVE_MENU_DEBUG=1:
  1. opens each menu (every Decode type, Math and its FFT menu as well): as many
     items as the *.menu files have for it, none of them inactive
  2. fails for a menu in the *.menu files that the test did not open
  3. presses Decode > Logic Analyzer: its screen must open, and phoenix must
     be back after MENU
Settings are put back at the end. Exit status: number of failed checks.
"""
import os, re, sys, time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sunivctl as S            # noqa: E402
import native_menu as N         # noqa: E402

# a list opened with F1 (types): V0 one step back, round to its last entry
LIST = 'f1 wait1000 %smulti.push wait2000'
WALK = ['acquire', 'display', 'measure', 'save', 'wavegen', 'utility', 'ch1', 'ch2']
TYPES = [('trigger', 'trig_', 'trig_decode_'), ('math', 'math_', None), ('decode', 'trig_decode_', None),
         ('save', 'sr_save_', None)]        # (its F1 first opens Save, then the list)
OWN = ('apps', 'system', 'spectrum', 'saver')     # dsomod's own menus: apps_menu.py, saver.py


def wanted(c):
    """{menu file: items without a feature switch}"""
    out, cur = {}, {}
    text = N.sh(c, 'cat /usr/share/dsomod/menu.d/*.menu /etc/dsomod/menu.d/*.menu 2>/dev/null')
    for line in text.splitlines() + ['item']:
        line = line.strip()
        if line == 'item':
            m = cur.get('menu')
            if m and m not in OWN:
                out[m] = out.get(m, 0) + ('feature' not in cur)
            cur = {}
        elif '=' in line and not line.startswith('#'):
            k, v = line.split('=', 1)
            cur[k.strip()] = v.strip()
    return out


def seen(lg):
    """{menu file: (dsomod's items, the lines of trouble)} of every build"""
    out = {}
    for part in lg.split('menu file ')[1:]:
        name = part.splitlines()[0].split('/')[-1].strip()
        m = re.search(r'\d+ items, (\d+) of dsomod', part)
        out[name] = (int(m.group(1)) if m else 0, [l for l in part.splitlines() if 'inactive' in l or 'planned' in l])
    return out


def screen_open(c):
    return 'OPEN' in N.sh(c, "for p in $(pidof dsomod); do tr '\\0' ' ' < /proc/$p/cmdline; echo; done | grep -q 'la screen' && echo OP''EN")


def run(c):
    N.restart_phoenix(c)
    want = wanted(c)
    N.key('menu wait1500')
    got = {}
    def press(k):
        N.sh(c, ': > %s' % N.LOG)
        N.key(k)
        time.sleep(1)
        got.update(seen(N.log(c)))

    for k in WALK:
        press(k + ' wait2000')
    for k, pre, but in TYPES:               # one menu file for each entry of the list
        press(k + ' wait2000')
        left = {m for m in want if m.startswith(pre) and not (but and m.startswith(but))}
        for i in range(max(3 * len(left), 7)):
            if not left - set(got):
                break
            press(LIST % ('multi+ wait700 ' * (1 + i % 3 // 2)))     # 1, 1, 2 steps: no short round
    for m in sorted(want):
        if m not in got:
            if want[m]:
                N.check(m, False, 'this test did not open it')
            else:
                print('SKIP  %s: only items with a feature switch' % m)
            continue
        k, bad = got[m]
        N.check('%s: %d item(s) work' % (m, want[m]), k >= want[m] and not bad, '; '.join(bad) or '%d found' % k)

    # the Decode menu shown last: its last page has the item
    opened = False
    for page in range(1, 4):
        for f in range(1, 6):
            N.sh(c, ': > %s' % N.LOG)
            if not opened and item_at(c, page, f) == 'Logic Analyzer':
                for again in range(3):      # (the emulated panel loses a key now and then)
                    N.key('menu wait1000 decode wait2000 ' + 'page wait1500 ' * page + 'f%d' % f)
                    t0 = time.time()
                    while time.time() - t0 < 25 and not opened:
                        time.sleep(1)
                        opened = screen_open(c)
                    if opened:
                        break
    N.check('Decode > Logic Analyzer opens its screen', opened)
    if opened:
        N.key('wait2000 menu')
        t0 = time.time()
        while time.time() - t0 < 60 and (screen_open(c) or not N.sh(c, 'pidof phoenix').strip()):
            time.sleep(2)
        N.check('phoenix is back after MENU', not screen_open(c) and bool(N.sh(c, 'pidof phoenix').strip()))
        time.sleep(25)


def item_at(c, page, f):
    """dsomod's item at button f of the page after `page` page keys, in the Decode menu's merged file"""
    name = N.sh(c, "ls -t /tmp/dsomod-menuext/ | grep trig_decode | head -1").strip().splitlines()[-1]
    texts = re.findall(r'^\s*<(?:item|sub_menu)\b[^>]*?text="([^"]*)"', re.sub(r'<!--.*?-->', '',
                       N.sh(c, 'cat /tmp/dsomod-menuext/%s' % name), flags=re.S), re.M)
    i = page * N.PER_PAGE + f - 1
    return texts[i] if i < len(texts) else None


def main():
    c = S.Console()
    S.login(c)
    conf = N.sh(c, 'cat /etc/dsomod/dsomod.conf')
    added = 'NATIVE_MENU_DEBUG=1' not in conf
    if added:
        N.sh(c, 'echo NATIVE_MENU_DEBUG=1 >> /etc/dsomod/dsomod.conf')
    try:
        run(c)
    finally:
        if added:
            N.sh(c, 'sed -i "/^NATIVE_MENU_DEBUG=1$/d" /etc/dsomod/dsomod.conf')
            N.sh(c, 'dsomod phoenix-restart')
    print('%d check(s) failed' % len(N.FAILS) if N.FAILS else 'all checks passed')
    return len(N.FAILS)


if __name__ == '__main__':
    sys.exit(main())
