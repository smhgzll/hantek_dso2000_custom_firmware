#!/usr/bin/env python3
"""vt_compare.py TERM_TEST [RUNS]: vt.c against tmux's terminal.

Random mixes of the sequences programs use go to both; the screens and the
cursor have to be the same. Needs tmux on the PC; without it the check is
skipped. Only what both define the same way is used."""
import os, random, shutil, subprocess, sys, tempfile, time

W, H = 40, 12
def seq(r):
    s = one(r)
    # at the end of a full line terminals differ in what a control character
    # does before the next letter wraps: go there only with letters and CR LF
    return s if s[0] not in "\n\b\t\x1b" else "\x1b[1C" + s

def one(r):
    n = lambda hi: r.randint(1, hi)
    k = r.random()
    if k < .30: return "".join(r.choice("abcdefghijklmnopqrstuvwxyz ğüşıöç€─") for _ in range(n(14)))
    if k < .36: return "x" * n(60)
    if k < .50: return "\r\n" * n(3)
    if k < .54: return "\r"
    if k < .57: return "\n"
    if k < .60: return "\b" * n(3)
    if k < .73: return "\x1b[%d;%dH" % (n(H), n(W))
    if k < .79: return "\x1b[%d%s" % (n(6), r.choice("ABCDG"))
    if k < .82: return "\x1b[%dd" % n(H)
    if k < .87: return "\x1b[%s%s" % (r.choice(["", "0", "1", "2"]), r.choice("JK"))
    if k < .90: return "\x1b[%d%s" % (n(4), r.choice("@PX"))
    if k < .91: return "\x1b[r" + "\x1b[%d%s\r" % (n(4), r.choice("LM"))     # tmux leaves the column, xterm does not
    if k < .92:                                # inside a region; outside one xterm does nothing, tmux something
        a = n(H - 3); return "\x1b[%d;%dr\x1b[%d;3H\x1b[%d%s\r\x1b[r" % (a, a + 2, r.randint(a, a + 2), n(4), r.choice("LM"))
    if k < .94: return "\x1b[%d%s" % (n(3), r.choice("ST"))
    if k < .95: return "\x1bM"
    if k < .96:
        a = n(H - 2); return "\x1b[%d;%dr" % (a, r.randint(a + 1, H))
    if k < .965: return "\x1b[r"
    if k < .98: return r.choice(["\x1b7", "\x1b8"])
    if k < .99: return r.choice(["\x1b[?1049h", "\x1b[?1049l"])
    return "\x1b[%sm" % r.choice(["", "1", "31", "44", "38;5;99", "7"])

def program(r):
    """many of them; the alternate screen in and out in turn, and not together
    with save / restore cursor (tmux has one place for both screens, xterm two)"""
    alt, drop, out = False, r.choice(["\x1b7\x1b8", "\x1b[?1049h\x1b[?1049l"]), []
    for _ in range(r.choice([5, 20, 80, 300])):
        t = seq(r)
        if t[4:] and t[4:] in drop: continue
        if t.endswith("1049h") or t.endswith("1049l"):
            if alt == t.endswith("h"): continue
            alt = not alt
        out.append(t)
    if alt and r.random() < .5: out.append("\x1b[?1049l")
    return "".join(out)

def ours(exe, f):
    out = subprocess.run([exe, "grid", str(W), str(H)], stdin=open(f, "rb"), capture_output=True, check=True).stdout.decode()
    l = out.split("\n")[:H + 1]
    return l[:H], tuple(map(int, l[H].split()[1:]))

def main():
    exe, runs = os.path.abspath(sys.argv[1]), int(sys.argv[2]) if len(sys.argv) > 2 else 60
    if not shutil.which("tmux"):
        print("skipped: no tmux on this PC"); return 0
    bad = 0
    with tempfile.TemporaryDirectory() as d:
        sock, f = os.path.join(d, "s"), os.path.join(d, "in")
        env = dict(os.environ, LC_ALL="C.UTF-8"); env.pop("TMUX", None)
        def tmux(*a):
            return subprocess.run(["tmux", "-S", sock, "-f", "/dev/null", "-u", *a], capture_output=True, env=env, check=True).stdout.decode()
        for seed in range(runs):
            r = random.Random(seed)
            s = program(r)
            s += "\x1b[1C"                      # leaves the "waits at the line's end" state, which the two report differently
            open(f, "wb").write(s.encode())
            tmux("new-session", "-d", "-x", str(W), "-y", str(H), "-s", "t%d" % seed,
                 "stty raw -echo; cat '%s'; touch '%s.%d'; sleep 60" % (f, f, seed))
            tmux("set", "-g", "status", "off")
            tmux("resize-window", "-t", "t%d" % seed, "-x", str(W), "-y", str(H)) if seed == 0 else None
            for _ in range(200):
                if os.path.exists("%s.%d" % (f, seed)): break
                time.sleep(.01)
            time.sleep(.05)
            t = "t%d" % seed
            size = tmux("display", "-p", "-t", t, "#{pane_width} #{pane_height}").split()
            grid = [l.rstrip() for l in tmux("capture-pane", "-p", "-t", t).split("\n")[:H]]
            cur = tuple(map(int, tmux("display", "-p", "-t", t, "#{cursor_x} #{cursor_y}").split()))
            g, c = ours(exe, f)
            g = [l.rstrip() for l in g]; grid += [""] * (H - len(grid))
            if size != [str(W), str(H)]: print("seed %d: tmux's window is %s" % (seed, size)); bad += 1
            elif g != grid or c != cur:
                bad += 1
                print("seed %d differs: cursor %s, tmux %s" % (seed, c, cur))
                if bad < 4:
                    for y in range(H):
                        print("  %-42s %s %s" % ("|" + g[y] + "|", "  " if g[y] == grid[y] else "!=", "|" + grid[y] + "|"))
                    if len(s) < 400: print(repr(s))
            tmux("kill-session", "-t", t) if seed < runs - 1 else tmux("kill-server")
    print("%d of %d random screens as tmux shows them" % (runs - bad, runs))
    return bad != 0
sys.exit(main())
