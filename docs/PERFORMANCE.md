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
| `Fast` | 10 ms | up to 97 % | the most pictures at even intervals; the web page and the network get little |
| `Smooth` (default) | 17 ms (33 ms until 0.14.0) | at most 80 % | each frame is drawn when it is ready, at even intervals |
| `Economy` | 66 ms | at most 40 % | half as many frames; more time for the web page, the Logger, WiFi |
| `Stock` | – | – | as phoenix does it |

In Fast, Smooth and Economy the waiting is done without a lock, and a key or a new setting ends
it at once. The price: fewer captures a second when the CPU is full, and a glitch that is
not captured cannot be seen. For hunting rare glitches take Stock, or better a trigger on
the glitch. Slow time bases, whose captures take longer than the interval, are not changed.

The same for a setting that cuts a capture short. phoenix's capturing thread then sleeps for
0.1 s, or 0.6 s when it was waiting for a trigger, although the setting is done a few
milliseconds later: a step of the time base knob could take 0.67 s to show. In all but
Stock the sleep ends with the setting (emulator: about 0.1 s for every step).

While the [LCR meter, the impedance graph, the part tester or the voltmeter](METER.md) covers the screen it is always Smooth. With Stock, phoenix's drawing thread
then only sleeps, with its lock held, and a setting took 1 to 9 s on a real scope instead of 0.2 s.

Since 0.15.0 the share of the processor sets the pace in Smooth, not a fixed 30 frames a
second: whatever makes a frame cheaper makes the picture quicker
([numbers from a real scope](BENCHMARKS.md#0150-against-0140-a-real-scope-2026-12-21)).

**Which one is the quickest?** `Fast`. On a real scope it made 41 captures a second where Stock made 34 and Smooth 37 (1 kHz, one channel; 46, 43 and 37 at 10 MHz), because
Stock's drawing thread sleeps for 0.1 s whenever it finds no frame. Up to 0.21.0 it was `Stock`: with nothing to hold it back it
took 25 frames a second on a real DSO2D15 where Smooth took 21 and Economy 9 (two channels, 2 ns/div). It takes over 90 % of
the processor for that; Smooth leaves a fifth for the menus, the web page and the rest, and its frames come at even intervals.

**Waiting costs little.** While a capture runs or waits for its trigger, phoenix's capturing
thread asks the FPGA for its status without a break, with real-time priority: 200 questions a
capture and more, and nobody else gets the processor. Since 0.15.0 it naps between two
questions, for an eighth of the time it has waited already, 0.5 to 2 ms (`wait_ready()`, with all
choices). `Stock` needs it most: each question through the kernel had put the thread to sleep for a moment, and that was all the time the
drawing thread got. With the registers moved by hand and no nap a real scope drew 18 frames a second in Stock, with it 25. Without a
trigger the number of frames stays the same, about 8 a second: Auto gives the trigger 0.1 s each
time, that is phoenix's rule and stays. phoenix takes 30 % of the processor meanwhile, before it was 78 % (emulator).

`PACE=fast|smooth|economy|stock` in `/etc/dsomod/theme.conf`, or `dsomod theme pace VALUE`.
Code: `ppace.c`.

### A position knob no longer stops the capture

With the first step of a position knob phoenix stops the capture. It draws the last record at its new place for every step, and only the timer that runs every 200 ms starts the capture
again when the knob has rested for more than 200 ms. So the wave on the screen is an old one as long as one turns.

Now the capture goes on. After a step, the next one waits until a picture that was made after it is on the screen; the steps that come meanwhile are counted together.
The wait is at most one and a half times the usual time between two pictures, 40 to 300 ms. Without it a fast knob would send a new setting before the last capture is complete, and none ever would be.
The knobs feel as before: phoenix's rule for fast turning (more than two steps at once count more) gets the steps of 40 ms at a time, whatever the wait was.

In Roll and Scan (from 100 ms/div on) it goes on as well, and the samples that are there move with the channel ([PHOENIX_HOOKS.md](PHOENIX_HOOKS.md#roll-and-scan-keep-their-samples-pkeepc)).

It stays phoenix's way for the horizontal position in Scan, with Average, while a picture otherwise takes longer than 0.13 s, and with `Refresh` = `Stock`. The level knob and V0 never wait.

Emulator, 200 µs/div, one step every 40 ms for 6 s:

| | phoenix | dsomod |
|---|---|---|
| vertical position: captures a second | 0 | 30.5 |
| horizontal position: captures a second | 0 | 25.1 |
| pictures of a new record a second, vertical / horizontal | 0 | 23.7 / 15.5 |
| the trace is drawn at a new place, times a second | 25 | 12 |

On a real scope (2026-12-30, `Smooth`, the vertical position turned from the web page, about 9 steps a second) 19 captures a second went on, of 26 with the knob at rest. Code: `ppace.c` (`knob_moved()`, `ppace_hold()`), `pkey.c`.

### A stopped scope rests

After Stop, phoenix works the same record out and draws it again and again, as fast as the processor allows: 30 times a second with
`Refresh` = `Stock` in the emulator, for 56 % of the processor. The even rhythm of `Smooth` made it 39, for 77 %.

Now a stopped picture is drawn four times a second. For one second after a key, a step of a knob, a change of a setting (also over SCPI or from the web page) or Stop itself it is
drawn at the usual rate, and the first picture with the change comes at once. A new text of dsomod's on the wave area does not wait either. With **Display → FPS** on, about 4 is
therefore right while the scope is stopped. The time that is left goes to the web page, the network and saving.

| Emulator, two channels, stopped | captures drawn a second | phoenix's share of the processor |
|---|---|---|
| Smooth, before, Auto | 39 | 77 % |
| Smooth, before, Normal | 56 | 61 % |
| now, both | 4 | 15 % |

Eleven kinds of changes on a resting picture (knobs, SCPI, brightness, Math, a channel off and on) were on the screen in the first screenshot, taken right after the change, exactly as 2.5 s later.
It stays phoenix's way with `Refresh` = `Stock`. On a real scope with `Smooth`, one channel, phoenix's share went from 81 % to 27 %. Code: `ppace.c` (`resting()`).

## Readouts and FPS

**Display → Readouts** (page 3): the shortest time between two values of a measurement at the bottom of the screen. A value that changes with every picture cannot be read, and each
text that changes is drawn, scaled and copied. The default is 0.15 s; `Every Picture` is what phoenix does. The time holds only while pictures keep coming in Auto: after Stop,
in Normal and Single, and when the list, the gate or Statistics change, the last value is shown at once. 
**Not every capture is measured.** While the scope runs in Auto, one capture every 0.1 s is, and all of them for 0.4 s after a change of the settings; the others keep the
values of the one before. Measuring took 3 ms of each capture on a real scope. Every capture is measured with Statistics on, while something asks for values over SCPI (the Logger and the web page do),
in Normal and Single, in Roll and Scan, stopped, and during Auto. So `Every Picture` means up to 10 values a second. `measured=` and `taken=` in `/tmp/dsomod-copy.stats` count both.

In the emulator, with a noisy average, a text changed 7.6 times a second with `Every Picture`, 3.6 with 0.15 s, and once with 1 s. `dsomod theme readout frame|150|300|500|1000`.

**Display → FPS** (page 3): the pictures drawn in the last second, in the corner of the wave area. `dsomod theme fps on|off`. `/tmp/dsomod-pace.stats` has more numbers.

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
| **Every register of the FPGA takes the long way.** Two dozen transfers of 4 bytes for a capture, each through the kernel: three system calls, a second thread that does the transfer, an interrupt | 3.7 ms of a capture on a real scope | since 0.15.0: the bytes are moved by hand, the chip select is one write to its port (`pbulk_short()`, `pbulk_pin()` in `pbulk.c`) |
| **The wave area is copied twice for every frame**: the whole background picture into the frame, then the whole frame to the screen, 616 KB each | 12 ms of a capture on a real scope; most of it is the same picture as before | since 0.15.0: only the tiles of 16 × 8 pixels that changed ([below](#only-what-changed-is-copied-pcopyc)) |
| **A step of the time base waits for inputs that do not change**: 5 ms after the gain and 5 ms after the offset DAC, for both channels | 20 ms in every step (code) | after 0.21.0: it waits only after a real change (`pinput.c`, [PHOENIX_HOOKS.md](PHOENIX_HOOKS.md#the-inputs-waits-pinputc)) |

The functions replaced are compared whole before, and with any other phoenix or libanolis
they stay as they are. Two checks are built in:

* **The FPGA gets its pause.** phoenix's detour through the files was also a pause between
  two transfers. The FPGA itself takes registers at any pace, but some values go on from
  there to the relays, the offset DACs and the ADC over slow serial lines. After such a
  write the next transfer waits for at least 0.5 ms (inferred need). On a real DSO2D15 (2026-12-21) four ranges from 0.5 to 5 V/div
  and an offset of 2 V on both channels gave the same readings by hand as through the kernel, within what they scatter anyway.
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

`dsomod report` lists them as `gpio`, `repaint`, `fill`, `columns`, `fpga-regs`, `tiles` and `layers`.

### The traces in the display engine's layer (`phwl.c`)

The hardware mixes the traces over the grid; nothing is read back or copied for them. How, when not, and what is checked: [DISPLAY_LAYERS.md](DISPLAY_LAYERS.md). On a real scope: 56 to 58 pictures a second instead of 33 ([numbers](BENCHMARKS.md#pictures-a-second-final-state-after-0210-a-real-scope-2026-12-31)).

### Only what changed is copied (`pcopy.c`)

The wave area is a map of tiles, 16 × 8 pixels each, with two marks: "the frame may differ from the background here" and "the screen may
differ from the frame here". Everything that draws into the frame says where: dsomod's traces, the panels with cursors, measurements and
texts, dsomod's overlay. The next frame puts the background back only there, and only those tiles go to the screen. What cannot say where
(libanolis's own traces, the phosphor look, the lanes D0–D7, the mouse pointer, the FFT's labels, a screen of dsomod's own) counts as everything.

phoenix's menus and windows lie on the screen itself, and phoenix leaves their places out of its copy; a tile that was not copied because something lay on it stays marked.

**Should something be drawn that nobody told about, it does not stay:** 4 of the 50 rows of tiles take turns in being copied whole, so every place is fresh after 13 frames.

How it is checked:

* `make test-gfx`: 6000 steps of made-up traces, panels, menus and new backgrounds; frame and screen are always as after whole copies, with 28 % of the tiles copied. Six faults put in on purpose were found.
* With the file `/tmp/dsomod-copy-check` frame and screen are compared pixel by pixel after each copy; the count is in `/tmp/dsomod-copy.stats` (`bad_back`, `bad_lcd`). No pixel differed, in the emulator (measurements, cursors, menus, Zoom, XY, FFT, dots, Persist, the spectrum screen, other themes) and in three scenes on a real DSO2D15.
* `/tmp/dsomod-copy-whole` switches back to whole copies for a comparison. dsomod looks for both files every 5 s.

On the real scope with a sine of about 100 MHz on both channels at 2 ns/div, 38 to 40 % of the tiles were copied: a capture took 36.3 to 37.0 ms of processor time in place of 43.8 to 44.0.

### dsomod's own traces: small pieces, once each (`pwave.c`)

dsomod's anti-aliased traces were drawn in three passes over the whole picture: the glow, the line, its bright core. Each pass went over up to 616 KB, about 40 times what the
processor's data cache holds (16 KB), and waited for the memory again. Since 0.15.0 all three are done for a piece of 16 columns and 128 rows before the next piece begins, and
where a line covers 16 columns for 40 rows or more, the pixels are written in blocks. `make test-gfx` compares it with the three plain passes on 6000 random traces.

What the memory of a real scope does (DSO2D15, measured on it with small programs, 2026-12-21), for whoever wants to make more of this quicker:

| | |
|---|---|
| Reading and writing back a pixel, up to 128 rows one below the other | 38 to 50 ns |
| The same with 256 rows | 180 ns |
| The same with 400 rows, the height of the wave area | 430 ns |
| A picture of 640 KB: reading it, writing it, copying it | 3.6 ms, 1.5 ms, 6.0 to 6.2 ms |

So the price is reading memory that is not in the cache, and drawing column by column over the whole height is the dearest way. The emulator has no caches and shows nothing of this.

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
