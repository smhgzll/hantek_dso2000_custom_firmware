#!/usr/bin/env python3
"""Measure how well the D0-D7 lanes line up with CH2 in an emulator screenshot.

Emulator setup (docs/LOGIC_ANALYZER.md, "EXT sync"): the virtual analyzer
with ext=on (PA1 wired to the FPGA model's EXT input) and mirror=on (D1
carries the FPGA model's CH2 square), phoenix triggering on EXT falling in
Normal mode, `dsomod la lanes set sync ext` and `set mask 02` (only D1).
Then every CH2 edge on the screen should have a D1 edge in the same column.

    python3 -I ext_sync_measure.py SHOT.png TIME_PER_DIV_S [--px-div 50]

Finds CH2's edges (columns with a long vertical run of CH2's colour) and
D1's edges (columns with a vertical run of the lane colour) and prints,
for each CH2 edge inside the lane's data (from the first to the last
column the lane is drawn in), the nearest D1 edge and the difference in
pixels and in time. Colours are those of the emulator's default theme; --ch2 and --lane
take others (R,G,B, matched within 40 per component).
"""
import argparse
import sys

from PIL import Image


def near(p, c, tol=40):
    return all(abs(a - b) <= tol for a, b in zip(p, c))


def teal(p):
    """CH2's trace in the emulator's theme, anti-aliased parts included"""
    r, g, b = p
    return g >= 140 and g - r >= 60 and b >= 100


def runs(cols):
    """consecutive column numbers -> the middle of each run"""
    out, start, prev = [], None, None
    for x in cols:
        if start is None:
            start = prev = x
        elif x == prev + 1:
            prev = x
        else:
            out.append((start + prev) / 2)
            start = prev = x
    if start is not None:
        out.append((start + prev) / 2)
    return out


def edges(im, colour, y0, y1, min_run, count=False, match=None):
    """columns where the colour runs down at least min_run pixels (count:
    has at least min_run such pixels, for a trace that the lanes cross)"""
    w, _ = im.size
    px = im.load()
    cols = []
    for x in range(w):
        best = cur = 0
        for y in range(y0, y1):
            if (match or (lambda q: near(q, colour)))(px[x, y]):
                cur += 1
                best = cur if count else max(best, cur)
            elif not count:
                cur = 0
        if best >= min_run:
            cols.append(x)
    return runs(cols)


def span(im, colour, y0, y1, x0, x1):
    """first and last column with the colour (where the lane has data)"""
    px = im.load()
    cols = [x for x in range(x0, x1)
            if any(near(px[x, y], colour) for y in range(y0, y1))]
    return (cols[0], cols[-1]) if cols else (None, None)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('shot')
    ap.add_argument('tdiv', type=float, help='time base, seconds a division')
    ap.add_argument('--px-div', type=float, default=50)
    ap.add_argument('--ch2', default='teal', help="R,G,B, or teal (the default theme's CH2)")
    ap.add_argument('--lane', default='247,142,222')
    ap.add_argument('--plot', default='16,30,786,430', help='x0,y0,x1,y1 of the wave area')
    a = ap.parse_args()
    im = Image.open(a.shot).convert('RGB')
    x0, y0, x1, y1 = (int(v) for v in a.plot.split(','))
    ch2 = tuple(int(v) for v in a.ch2.split(',')) if a.ch2 != 'teal' else None
    lane = tuple(int(v) for v in a.lane.split(','))
    m2 = teal if a.ch2 == 'teal' else None
    e2 = [x for x in edges(im, ch2, y0, y1, 25, count=True, match=m2) if x0 <= x < x1]
    ed = [x for x in edges(im, lane, y0, y1, 8) if x0 + 24 <= x < x1]
    print('CH2 edges at x =', ' '.join('%g' % x for x in e2))
    print('D1 edges at x  =', ' '.join('%g' % x for x in ed))
    if not e2 or not ed:
        print('not enough edges')
        return 1
    l0, l1 = span(im, lane, y0, y1, x0 + 24, x1)
    print('D1 data from x = %d to %d' % (l0, l1))
    s = a.tdiv / a.px_div
    diffs = []
    for x in e2:
        if x < l0 + 2 or x > l1 - 2:
            print('CH2 %6.1f  outside the lane data' % x)
            continue
        d = min(ed, key=lambda e: abs(e - x)) - x
        diffs.append(d)
        print('CH2 %6.1f  D1 %+5.1f px  %+.3g s' % (x, d, d * s))
    if diffs:
        worst = max(abs(d) for d in diffs)
        print('%d edges, largest difference %.1f px = %.3g s (1 px = %.3g s)'
              % (len(diffs), worst, worst * s, s))
    return 0


sys.exit(main())
