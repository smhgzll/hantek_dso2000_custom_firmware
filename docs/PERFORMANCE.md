# Drawing, CPU time and one screen at a time

What 0.12.0 changes so that the picture moves evenly and the one slow CPU (an ARM926
without a floating point unit) does nothing that nobody sees.

Status: built and read against phoenix's code; the parts that can run on a PC are tested
there. Not run in the emulator or on a real scope yet, so there are no measured figures
here. `dsomod bench` gives them ([below](#measuring-it)).

## Even frames

phoenix captures in one thread and draws in another, with room for two frames between
them. Read from its code: the drawing thread draws what is waiting, and when nothing is, it
copies the last picture once more and sleeps for 100 ms. The capturing thread, when there
is no room, looks again every 30 ms. So at a fast time base three frames are drawn one
right after the other, and then the picture stands still for a tenth of a second: 30
frames a second on paper, 10 steps a second for the eye. That is the stutter, and it is
there without dsomod as well. Each thread also holds its lock while it sleeps, and a knob
has to wait for both.

**Display → Refresh** (page 2) chooses:

| Choice | Shortest time between two captures | phoenix's share of the CPU | |
|---|---|---|---|
| `Smooth` (default) | 33 ms | at most 65 % | each frame is drawn when it is ready, at even intervals |
| `Economy` | 66 ms | at most 40 % | half as many frames; more time for the web page, the Logger, WiFi |
| `Stock` | – | – | as phoenix does it |

In Smooth and Economy the waiting is done without a lock, and a key or a new setting ends
it at once. The price: fewer captures a second when the CPU is full, and a glitch that is
not captured cannot be seen. For hunting rare glitches take Stock, or better a trigger on
the glitch. Slow time bases, whose captures take longer than the interval, are not changed.

`PACE=smooth|economy|stock` in `/etc/dsomod/theme.conf`, or `dsomod theme pace VALUE`.
Code: `ppace.c`.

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
| the spectrum's own picture, when it has not changed | not copied again | – |

"A program" is SCPI, the web page's Measure tab, the Logger or MQTT: while one of them asks,
phoenix measures as always. What has to go on is the capture itself: the spectrum is made
from it. Code: `pcover.c`.

The dsomod menu, the Logic Analyzer, the Terminal and `dsomod top` on the screen stop
phoenix altogether, as before.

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
