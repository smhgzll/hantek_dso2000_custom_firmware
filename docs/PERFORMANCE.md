# Drawing, CPU time and one screen at a time

What 0.12.0 changes so that the picture moves evenly and the one slow CPU (an ARM926
without a floating point unit) does nothing that nobody sees.

In the emulator, against 0.11.0 with the same theme and two measurements on the screen: 30
captures a second in place of 19, with less than half the CPU time for each (22 ms, was 50)
and 29 % of the CPU idle, which had none to spare. Without measurements the gain is small (18
ms, was 20 to 22). The spectrum analyzer shows 14 spectra a second in place of 2, the waterfall
11 in place of fewer than one. The tables and how they were measured: [BENCHMARKS.md](BENCHMARKS.md#0120-against-0110-emulator-2026-12-14).
Not measured on a real scope yet; `dsomod bench` gives the numbers there
([below](#measuring-it)).

## Even frames

phoenix captures in one thread and draws in another, with room for two frames between
them. Read from its code: the drawing thread draws what is waiting, and when nothing is, it
copies the last picture once more and sleeps for 100 ms. The capturing thread, when there
is no room, looks again every 30 ms. So at a fast time base three frames are drawn one
right after the other, and then the picture stands still for a tenth of a second: 30
frames a second on paper, 10 steps a second for the eye. That is the stutter, and it is
there without dsomod as well. Each thread also holds its lock while it sleeps, and a knob
has to wait for both.

**Display → Refresh** (page 3) chooses:

| Choice | Shortest time between two captures | phoenix's share of the CPU | |
|---|---|---|---|
| `Smooth` (default) | 17 ms (33 ms until 0.14.0) | at most 80 % | each frame is drawn when it is ready, at even intervals |
| `Economy` | 66 ms | at most 40 % | half as many frames; more time for the web page, the Logger, WiFi |
| `Stock` | – | – | as phoenix does it |

In Smooth and Economy the waiting is done without a lock, and a key or a new setting ends
it at once. The price: fewer captures a second when the CPU is full, and a glitch that is
not captured cannot be seen. For hunting rare glitches take Stock, or better a trigger on
the glitch. Slow time bases, whose captures take longer than the interval, are not changed.

The same for a setting that cuts a capture short. phoenix's capturing thread then sleeps for
0.1 s, or 0.6 s when it was waiting for a trigger, although the setting is done a few
milliseconds later: a step of the time base knob could take 0.67 s to show. In Smooth and
Economy the sleep ends with the setting (emulator: about 0.1 s for every step).

While the [LCR meter, the impedance graph, the part tester or the voltmeter](METER.md) covers the screen it is always Smooth. With Stock, phoenix's drawing thread
then only sleeps, with its lock held, and a setting took 1 to 9 s on a real scope instead of 0.2 s.

Since 0.15.0 the share of the processor sets the pace in Smooth, not a fixed 30 frames a
second: whatever makes a frame cheaper makes the picture quicker
([numbers](BENCHMARKS.md#0150-against-0140-emulator-2026-12-21)).

**Waiting costs little.** While a capture runs or waits for its trigger, phoenix's capturing
thread asks the FPGA for its status without a break, with real-time priority: 200 questions a
capture and more, and nobody else gets the processor. Since 0.15.0 it naps between two
questions, for an eighth of the time it has waited already, 0.1 to 2 ms, so a capture is seen
at most an eighth later than it could be (`wait_ready()`; Smooth and Economy). Without a
trigger the number of frames stays the same, about 8 a second: Auto gives the trigger 0.1 s each
time, that is phoenix's rule and stays.

`PACE=smooth|economy|stock` in `/etc/dsomod/theme.conf`, or `dsomod theme pace VALUE`.
Code: `ppace.c`.

## What phoenix wasted

Found by sampling the program counter in the emulator, and by reading the code that came up
most. All of them are in Hantek's software, with or without dsomod.

| What phoenix or its library does | What it costs | dsomod since 0.12.0 |
|---|---|---|
| **The FPGA's chip select goes through files.** For each edge of GPIO 135, `gpio_output` opens, writes and closes `export`, `direction` and `value` | 18 system calls around every transfer, 12 with a path to look up; about 14 transfers a capture | the pin is set up once, its file stays open, an edge is one write (`pgpio.c`) |
| **The USB mode pin comes and goes.** `gpio_input` reads GPIO 139 five times a second and takes it out of sysfs again | the kernel starts a whole program, `/sbin/mdev`, ten times a second to tell it | the pin stays, a look is one read (`pgpio.c`): 1 process a second in place of 11 |
| **Every repaint is the whole screen.** libanolis works out which parts changed, sets the clip to them, and then overwrites it with the whole window | 800 × 480 pixels with all their widgets for the clock and the network badge, four times a second | only the changed rectangles, and only the widgets that touch them (`pdirt.c`) |
| **Pictures are filled one pixel at a time**, with one call of `memcpy` for each; phoenix clears its 250 × 100 reference panel that way for every frame | about a quarter of phoenix's time outside the kernel (emulator) | eight pixels at a time (`pfast.c`) |
| **A trace's pixels are worked out in floating point, one by one.** Where there are more samples than pixels, libanolis draws a vertical line for each column (`0x5bb70`), and for a dot trace a dot for each sample (`0x5b3a0`): the height times the scale in double precision, then two counters compared as doubles for a block that is one pixel big. The processor has no floating point unit | about ten calls of the soft float library for each pixel; a band of 760 × 300 pixels takes 125 ms | since 0.15.0: 1.3 ms for the same band, the same pixels, in integers with a table of heights (`pcol.c`; both times with qemu-arm on a PC). Only without dsomod's own renderer, which never used these |
| **Every register of the FPGA takes the long way.** Two dozen transfers of 4 bytes for a capture, each through the kernel: three system calls, a second thread that does the transfer, an interrupt | about 1 ms of a capture (emulator, which does not model the wire's pauses) | since 0.15.0: the bytes are moved by hand, the chip select is one write to its port (`pbulk_short()`, `pbulk_pin()` in `pbulk.c`) |

The functions replaced are compared whole before, and with any other phoenix or libanolis
they stay as they are. Two checks are built in:

* **The FPGA gets its pause.** phoenix's detour through the files was also a pause between
  two transfers. The FPGA itself takes registers at any pace, but some values go on from
  there to the relays, the offset DACs and the ADC over slow serial lines. After such a
  write the next transfer waits for at least 0.5 ms (inferred need; to be watched on a real
  scope: ranges, offsets and relays must switch as before).
* **The partial paints can be compared with whole ones.** With the file
  `/tmp/dsomod-paint-check` there when phoenix starts, every partial paint is followed by a
  whole one, and what differs is written to `/tmp/dsomod-paint-check.log`. In the emulator
  about 840 partial paints through all menus differed in no pixel. `make test-gfx` does the
  same with made-up windows on the PC.

* **The drawing in integers was compared with the original.** `tests/gfx/pcol_arm.c` runs
  libanolis's own machine code next to dsomod's on random traces, scales, picture sizes and
  callbacks, and compares every pixel: no difference in 10 000 rounds, and three faults put in on
  purpose were found.
* **Every status of the FPGA is checked.** Two bits of the register phoenix asks for most are
  always 1. Before the first use the FPGA's version is read by the kernel and 32 times by hand,
  and the status 64 times; after that a status without those bits is asked for again, and when it is wrong a
  second time the kernel's way comes back for good. `/tmp/dsomod-fpga-noregs` switches back to it
  for a comparison.

libanolis does not cut a letter at the edge of the clip: it leaves it out, and at the right and the lower edge all that follow too. With the whole window as the clip that shows nowhere;
in a partial paint it took the 5 off `500.00KSa/s` in the stock look, a text 1 pixel wider on each side than its widget (until 0.13.0, after every start of phoenix). Since 0.14.0 a text at an edge is drawn whole,
what lies around the rectangle is put back (`pdirt_text()`), and each rectangle is 4 pixels wider on both sides.

`dsomod report` lists them as `gpio`, `repaint`, `fill`, `columns` and `fpga-regs`.

## A question takes milliseconds, not a tenth of a second

The web page, the spectrum analyzer, the Logger and `dsomod scpi` ask phoenix for settings
and readings, one at a time, and phoenix answers under its event lock. Its user interface
thread holds that lock nearly all the time: at the end of each turn it lets go and takes it
again at once, so a thread that waits wakes up too late, again and again. Measured in the
emulator, a question took 60 to 420 ms, and the spectrum screen stood still for a quarter of
its time while its nine questions were answered, every two seconds.

Since 0.12.0 dsomod's thread in phoenix has a real-time priority while it waits for the lock,
and only then, so it runs the moment the lock is free (`lock_ev` in `pscpi.c`). Twenty
questions took 20.5 s before and take 0.38 s now (emulator, with the start of the `dsomod scpi`
program each time). The spectrum analyzer also asks one thing every 0.22 s in place of nine in
a row.

## Nothing is worked out for a picture nobody sees

The spectrum analyzer draws over phoenix's whole wave area; the Bode plot and the curve
tracer over all of it but a narrow edge. Up to 0.11.0 phoenix went on underneath: it drew
the grid, the traces and the cursors and measured every capture, and then dsomod's picture
covered all that.

| Left out since 0.12.0 | Spectrum | Bode, Curve Tracer |
|---|---|---|
| grid and background | yes | no (the edge is seen) |
| traces, trace effects, cursors, texts | yes | yes |
| automatic measurements | yes, unless a program reads them | yes, unless a program reads them |
| Math and its FFT | yes, unless a program reads the frames | yes, unless a program reads the frames |
| the spectrum's own picture, when it has not changed | not copied again | – |

Math is the largest of these when it is on: phoenix works it out point by point in software
floating point, which is more than all the rest of a frame. With CH1 + CH2 left on, a capture
under the spectrum screen costs 6.5 ms of phoenix's CPU time, as without Math.

"A program" is SCPI, the web page's Measure tab, the Logger or MQTT: while one of them asks,
phoenix measures as always. What has to go on is the capture itself: the spectrum is made
from it. Code: `pcover.c`.

The dsomod menu, the Logic Analyzer, the Terminal and `dsomod top` on the screen stop
phoenix altogether, as before.

The spectrum analyzer's own pictures follow the same rule: rows for the waterfall are kept
only while the waterfall is shown (so it starts empty), and its colour table is worked out
when the reference level moves, not for every row of every picture. That table was half the
waterfall's time.

## One screen at a time

Two of dsomod's screens at once disturb each other: each wants its own time base, trigger
or generator setting, and the lower one works for nothing. Opening one now closes the
others:

| Opened | Closed |
|---|---|
| Spectrum, Bode Plot, Curve Tracer | all others, also the logic lanes |
| Harmonics, Segments | Spectrum, Bode Plot, Curve Tracer, and each other |
| D0–D7 lanes | Spectrum, Bode Plot, Curve Tracer |

The new screen starts when the old one has put back the settings it had changed (at most
12 s). The Logger and MQTT go on: they record and have no screen. Code: `views.c`.

## Measuring it

```
dsomod bench now 20          # 20 s of what the scope does now
cat /tmp/dsomod-pace.stats   # every 5 s: captures, CPU time for each, gaps between drawn frames
cat /tmp/dsomod-wave.stats   # the renderer's time for each frame
cat /tmp/dsomod-smooth.stats # the smoothing's time for each frame
```

`dsomod bench` prints `captures_s`, `cpu_ms_per_capture`, `gap_avg_ms` and `gap_max_ms`: the
last two are what the eye sees as even or as stutter. The numbers collected so far are in
[BENCHMARKS.md](BENCHMARKS.md).

**A CPU at 100 % is normal for this scope.** phoenix captures as fast as it can, so with the
stock software the CPU is always busy at fast time bases. What counts is how even the
picture is and how fast a knob answers.
