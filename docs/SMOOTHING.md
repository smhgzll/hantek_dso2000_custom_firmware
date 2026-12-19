# Smoothing a channel's trace

Since 0.12.0 the **CH1** and **CH2** menus have three more items, on page 2. They take the
noise and the spikes out of one channel's trace.

| Item | Choices | What it does |
|---|---|---|
| `Smooth` | Off, Low-pass, Peaks, Edges | which filter |
| `Level` | 1 to 5 | how strong it is (2 when never set) |
| `Spikes` | Off, Low, Medium, High | takes out spikes of 1, up to 2 or up to 3 samples; works alone or with `Smooth` |

While one of them is on, the bottom left corner of the wave area says so, with the
bandwidth that is left: `CH1 Low-pass 3: up to 29 MHz`. A smoothed trace should not be
taken for the bare signal. The note stands above phoenix's measurements, as high as they
are: the row of boxes, **Statistics** or one channel's table (**All Measure**). Until
0.12.1 it covered the lower rows of the table and of the statistics.

Status: the arithmetic is tested on a PC (`make test-smooth`). In the emulator, with about 2
codes of noise on a 1 kHz sine of 3 V: PKPK read 3.52 V as captured, 3.08 V with Low-pass 3
and 3.04 V with Low-pass 5; a square wave kept its edges with Edges. Low-pass 2 on one
channel took 2 ms a frame, Low-pass 5 and Edges 5 together on two channels 12 ms. On a real
scope (DSO2D15, 2026-12-17) it runs; its speed there has not been measured.

## Which one to take

| You want | Take |
|---|---|
| a calm trace of a slow signal, the least noise | **Low-pass** |
| a calm trace with peaks of the right height (pulses, spectra of a sweep) | **Peaks** |
| calm flat parts with edges as steep as they were (logic, PWM) | **Edges** |
| no single spikes, everything else untouched | **Spikes** alone |

* **Low-pass** is what other makers call *ERES* or *enhanced resolution*: a weighted mean of
  the neighbours, close to a Gaussian curve. It has the least noise for its width and does
  not overshoot, but it makes edges slower. The scope's own *HR* (Acquire → Acq Mode) is
  the same idea inside the FPGA, for both channels at once and without a level.
* **Peaks** is the *Savitzky-Golay* filter: a parabola is fitted to the points around each
  one. Peaks keep their height and width better, at the price of more noise left and 8 to
  9.5 % overshoot beside a square edge.
* **Edges** is a *bilateral* filter: the mean of only those neighbours that differ from the
  point by less than the noise explains. How much noise there is, is measured on the trace
  itself. Flat parts get calm, a steep edge stays as it is. Small detail of the size of the
  noise disappears with it.
* **Spikes** is a *Hampel* filter: a point that lies much further from the median of its
  neighbours than the noise explains is replaced by that median. All other points keep
  their exact value.

All four look equally far to both sides, so nothing moves in time.

## How much

In samples, so a faster sample rate gives more bandwidth. *Noise left* is for white noise;
*bandwidth* is where a sine has lost 3 dB. Both are checked by the test.

| Level | Low-pass: noise left | bandwidth at 1 GSa/s | Peaks: noise left | bandwidth at 1 GSa/s | Edges: noise left on flat parts |
|---|---|---|---|---|---|
| 1 | 52 % | 130 MHz | 58 % | 160 MHz | 68 % |
| 2 | 33 % | 53 MHz | 42 % | 83 MHz | 56 % |
| 3 | 25 % | 29 MHz | 33 % | 51 MHz | 45 % |
| 4 | 17 % | 14 MHz | 26 % | 32 MHz | 39 % |
| 5 | 12 % | 7 MHz | 21 % | 21 MHz | 34 % |

At 500 MSa/s (both channels on) the bandwidths are half of that, at 1 MSa/s a thousandth.
The line on the screen has the number for the present sample rate.

How long Low-pass makes a square edge (10 to 90 %): 2.7, 6.5, 12, 25 and 49 samples.

## What sees the smoothed trace, and what does not

| Smoothed | As captured |
|---|---|
| the trace, also with persistence | the record: Quick Save, the web page's Analyzer, SCPI `:DATA:ALL?` |
| the automatic measurements: on the screen, over SCPI, in the Logger and MQTT | Math and FFT |
| Pass/Fail: the mask test comes after the smoothing (read from the code) | the serial decoders and the trigger: they work in the FPGA |
| | the spectrum analyzer, the Bode plot, the curve tracer: while one of them is on the screen, smoothing rests |
| | Auto Set (the smoothing [comes back by itself](#after-auto)) and the self-calibration |

So Vpp no longer counts the noise, and a rise time is the one of the smoothed edge: with
Low-pass it is too long when the edge is near the figures above. Use Edges, a lower level
or Off to measure fast edges.

## A filter that takes the signal away

A filter set for one signal can remove the next one. Low-pass 3 lets 15 MHz through at
500 MSa/s: a signal of 50 MHz becomes a flat line without a frequency. This happened on the
first real scope with 0.12.0. Since 0.12.1 the line in the corner then ends with
**cuts the signal**, in the warning colour. It appears when the trace looked like a signal before the filter
(not like noise) and less than a third of its power (58 % of its height) is left, for several frames in a row. Until
0.12.5 it was half of the power; a ringing square wave of 20 MHz under 29 MHz lost that much with its ringing alone, which is
what the filter is for.

### After Auto

The **Auto** key, and `:AUToset` over SCPI, find and lock the bare signal. Since 0.12.5 your Smooth, Level and Spikes
stay as you set them, and they come on again by themselves:

1. While Auto works, nothing is smoothed.
2. Then dsomod tries each channel's settings on copies of the next ten captures. The picture stays as it was captured
   meanwhile. At 30 captures a second that is a third of a second. Slow time bases take longer, because only new
   captures count: at 500 ms/div, where one takes 8 s, about 20 seconds.
3. If the signal is still there behind the filter, the smoothing comes on. There is no message; the line in the corner
   is back.
4. If a setting would hide the signal (less than a fifth of its height would be left, about one division of what Auto
   shows), only that setting is **paused**, and only on that channel. A message says so: `Auto: CH1 Smooth paused: would hide the signal`. The line in the corner
   keeps saying it:

| The line in the corner | Meaning |
|---|---|
| `CH1 Low-pass 3 paused: would hide the signal` | CH1 is shown as captured |
| `CH1 no spikes, Low-pass 3 paused` | Spikes works, Smooth does not |
| `CH1 Low-pass 1: up to 130 MHz, Spikes paused` | Smooth works, Spikes does not |
| `CH1 smoothing paused: would hide the signal` | neither of the two |

An example from a real scope, a square wave of 20 MHz with much ringing on CH1, 1 GSa/s:

| Smooth | After Auto |
|---|---|
| Low-pass 3 (up to 29 MHz) | on: a calm 20 MHz wave without the ringing |
| Low-pass 4 (up to 14 MHz) | on, the wave is less than half as high; the corner says `cuts the signal` |
| Low-pass 5 (up to 7 MHz) | a twentieth would be left, a flat line: `paused`, and you see the wave as it was captured |

A paused setting keeps its value in the menu and in `smooth.conf`. It comes back

* by itself, as soon as the signal on that channel is one that the filter leaves (30 % of the height or more, in ten captures
  in a row). A signal has to be there: pulling the probe off changes nothing;
* with the next **Auto**, if it fits the signal then;
* with **Cancel** in the AutoScale menu, which brings back everything from before Auto. If the menu has gone from the
  screen, the first press only shows it again;
* when you change Smooth, Level or Spikes of that channel: your choice counts, even if it cuts the signal (the line in the
  corner then says so);
* after the scope is switched off and on.

Only Auto pauses a setting. If the signal changes later, the smoothing stays on, and the line in the corner says when it
cuts the signal.

From 0.12.1 to 0.12.4, Auto set Smooth and Spikes of both channels to Off, whatever the signal was. 0.12.5 paused a filter
that took half of the signal's power, which was too strict: in the example above all three levels were paused.

Tried in the emulator (2026-12-19): 1, 2 and 5 Hz, 10 kHz, 20 MHz and 50 MHz on both channels; 1 kHz on CH1 with 20.3 MHz on
CH2, where only CH2's is paused; from 50 to 12 MHz without Auto, where both come back; Cancel; `:AUToset`; a setting changed
while another one is paused. On a real scope (DSO2D15, the same day): the table above, a 500 kHz square wave with Low-pass 3
and Spikes Low, both on again after Auto, also with CH2 on and nothing connected to it, and Cancel.

## Things to know

* **Slow time bases with 40K memory or more:** phoenix draws the lowest and the highest
  sample of each piece of the record. Both are smoothed on their own. The band between them
  stays, because that is what the signal does there. With 4K memory the line gets thin.
* **After Stop**, a new choice shows with the next capture, or when the stopped trace is
  moved.
* The settings are kept in `/etc/dsomod/smooth.conf` and come back after a restart.
* CH1 and CH2 have their own settings; changing one channel's does not touch the other's.
* Averaging (Acquire → Acq Mode → Average) is still the best way to see a *repeating*
  signal in noise: it costs no bandwidth. Smoothing also works on a single shot.

```
dsomod smooth                      # both channels' settings
dsomod smooth 1 low 3              # off, low, peak or edge, and the level
dsomod smooth 2 spikes medium      # off, low, medium, high
```

## How it works

`nograb.so` already stands at the function phoenix calls once for each captured frame,
after the points are in it and before they are measured (`0xb82b0`,
[PHOENIX_HOOKS.md](PHOENIX_HOOKS.md#time-measurements-and-the-counter-pmeasc)).
`psmooth.c` changes the points there, in place; phoenix takes new memory for every frame,
so nothing is smoothed twice.

* Fast time bases show several points for each sample, drawn between the samples. There the
  filter takes every n-th point, so that its neighbours are one sample apart.
* In scan mode (slow time bases, Auto) the new points run over the old picture. The two
  parts are smoothed apart, so nothing smears across the moving edge.
* phoenix's points are whole codes, 25 to a division or about two pixels. The result is
  finer: the part below one code (1/64) is kept beside the frame, and dsomod's renderer
  draws with it. The stock renderer and the measurements use whole codes.
* Everything is integer arithmetic (the CPU has no floating point unit). The running sums
  cost the same at every level, except for Edges, whose cost grows with the level.
* After Auto, phoenix's file `/tmp/autoset_setup.tmp` (the settings before Auto, kept for Cancel) is new, and gone after
  Cancel. The settings are tried on captures that differ from the one that was there when Auto ended: phoenix sends the
  same capture again and again until the next one is complete, so frames do not count.
* `/tmp/dsomod-smooth.stats` has the time it takes, every 5 s, and what is paused (`paused=CH1,CH2`: 1 Smooth, 2 Spikes,
  3 both).

Code: `smooth.h` (the filters), `psmooth.c` (inside phoenix), `smooth.c` (the command).
