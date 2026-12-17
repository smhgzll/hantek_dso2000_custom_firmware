# Measurements, fast signals and aliasing

What the numbers under the wave are worth, what dsomod changes about them, and what the
scope can and cannot show above its nominal bandwidth.

> Nothing on this page was measured on a real scope. The numbers come from the emulator,
> whose FPGA model has an ideal 8-bit converter and no analog input stage. What to check on
> a real one is [at the end](#to-check-on-a-real-scope).

## Frequency, period, widths, duty, rise and fall

phoenix measures on the 4000 points it draws, not on the whole record, and it counts whole
points from the first to the third crossing of the middle. So the result moves in steps of
one sample: 5 % at 50 MHz and 1 GSa/s, 20 % at 200 MHz. That is why the readings of a fast
signal jump. In the emulator 201.3 MHz read 200 to 250 MHz and 449 MHz read 333 to 500 MHz.

With dsomod (`nograb.so`, always on) the crossings are placed between the samples, and a
steady signal's result is the mean over all periods on the screen. When the periods are not
equal (a data signal, a burst), it is the first one, as phoenix does.

| One channel, 10, 50 and 200 ns/div | phoenix alone | With dsomod |
|---|---|---|
| FREQ and PERIOD, 50 to 301 MHz | up to 25 % off | within 0.02 % |
| FREQ and PERIOD, 397 and 449 MHz | up to 26 % off | within 0.1 % |
| + DUTY of a sine, 50 to 151 MHz | | within 0.1 of 50 % |

At 2 ns/div only a few periods are on the screen, so the result is coarser there (449 MHz
read 469 MHz). SCPI, the web page, the Logger and MQTT get the same numbers: they ask phoenix.

VPP at 20 ns/div and faster reads up to 4 % high for a fast sine (3.12 V for 3 V at 100
MHz). phoenix draws sin(x)/x curves between the samples there, and their tops are above the
samples. dsomod does not change that.

## When the points cannot show the signal

Two cases gave a wrong frequency without a word:

* **Aliasing.** When the sample rate is less than twice the signal's frequency, the samples
  make a clean wave of a lower frequency that does not exist. 449 MHz at 500 ns/div (500
  MSa/s) looks like 51 MHz, and 10.007 MHz at 50 µs/div with 4K memory like 7.1 kHz.
* **A long record.** When the screen holds more than 4000 samples (40K memory or more), the
  FPGA sends phoenix pairs of minimum and maximum. Every signal faster than the pairs then
  reads as half the rate of the points: 2.5 MHz at 50 µs/div, whether it is 3.3 or 40 MHz.

The FPGA also has a frequency counter for each channel, which does not depend on the time
base. dsomod reads it once a second and compares. FREQ and PERIOD are the counter's when:

* the counted signal is too fast for the sample rate, and the wave on the screen has the very
  frequency that it would fold to;
* the counted signal is too fast, and the counts agree within 20 ppm for three seconds (since
  0.12.1). Such a count comes from a clock, not from noise, so the wave need not look like
  anything: 50.000 MHz at 25 MSa/s is caught at the same place each time and draws a line.
  Only a clean wave of another frequency on the screen speaks against it;
* a long record has less than 8 points a period and the counter disagrees;
* the wave has the counter's frequency within 1 %, and the counts are a clock's (since 0.12.1).
  At 10 ns/div the screen holds seven periods of 50 MHz, so the last digits of FREQ moved from
  one reading to the next; the counter looks at a whole second.

In the first three cases the widths, duty cycles and edge times show no value (`***`, 0 over SCPI),
since they would describe a wave that does not exist.

After a change of the position, the V/div or the trigger's source, the counter needs up to five
seconds; until then FREQ is the wave's.

In the first two cases the picture itself is wrong, so a note comes up after about three seconds:

```
Not the real wave: CH1 has 449 MHz
500 MSa/s is too slow: use a faster time base
```

The second line says what helps: a faster time base, 4K or 40K memory (the deep memory takes
at most 250 MSa/s, 125 MSa/s with two channels), or switching one channel off. The note stays
after Stop, because the wave is still that one. Its text is also in `/tmp/dsomod-alias`, which
is empty when there is no note.

Limits:

* A single capture gets no note either, as it takes several frames. Run first, then Single.
* A counter that does not stand still (it differs by more than 1 % from second to second) is
  not used.
* A counter counts where the signal crosses a level: the trigger level for the trigger's source, and the
  middle of the wave for the other channel. With the trigger level outside the signal the
  source's counter stands at 0, and FREQ is the wave's, right or not.

### What was wrong on a real scope

In 0.12.0 all of this worked only in the emulator. On a DSO2D15 (2026-12-17) the counters need two
things that Hantek's software does only now and then
([STOCK_ISSUES.md](STOCK_ISSUES.md#the-frequency-counter-of-the-other-channel)): they stand at 0 until
a gate time is written, and the channel that is not the trigger's source is counted at an old level.
dsomod 0.12.1 does both. With 50 MHz on both channels, FREQ was then right on both at all 20
time bases from 2 ns to 5 ms/div; before, 10 µs/div and slower gave values such as 10.85 kHz.
Positions from −3 to 0 divisions, 50 to 500 mV/div, Invert, the sources CH1, CH2 and EXT, and the types Edge and
Pulse made no difference.

## Top, base, overshoot

Since 0.12.1. VTOP and VBASE are the levels where a wave rests between its edges; VAMP, VMID, the
10 % and 90 % of RISE and FALL, the 50 % of the widths, and overshoot and preshoot are counted from them.

phoenix takes the fifth highest and the fifth lowest point of the screen for them (code). Five points of
ringing are enough to make VTOP the same as VMAX. A square wave of 75 steps of the converter with 20 % overshoot then has
an amplitude of 104 instead of 75 and no overshoot (calculated). RISE and FALL go from 10 to 90 % of VMIN to VMAX.

dsomod looks where the points are. When 62 % of those in the upper 40 % of the wave lie close together, their middle is
VTOP; the same below for VBASE. A square wave has 75 % and more there, also with noise or ringing. A
sine, a triangle, or a square wave near the bandwidth limit has no flat part: there top and base
stay phoenix's, next to VMAX and VMIN.

| Item | What it is | phoenix |
|---|---|---|
| OVERSHOOT | above VTOP, after a rising edge | against levels taken again from a piece of the wave around one edge: 0 to 19 % from one reading to the next for a steady 50 MHz signal, now 0 to 0.2 % (real scope) |
| PRESHOOT | below VBASE, before a rising edge | the same |
| FOV | below VBASE, after a falling edge, as in Hantek's manual | shows what is before the falling edge |
| FPRE (`RPREshoot` over SCPI) | above VTOP, before a falling edge | shows what is after the falling edge |

All four are in percent of VAMP and the mean over the pulses on the screen. The first half of a pulse counts for the edge
before it, the second half for the edge after it.

Tried on a real scope (2026-12-17) with its own generator on both channels, probes at 10X, channels at 1X and
100 mV/div, where one step of the converter is 4 mV, 2 % of these waves:

| Wave | Item | True | CH1 | CH2 |
|---|---|---|---|---|
| drawn in the Arb editor, 1 kHz | VAMP | 180 mV | 188 | 180 |
| | OVERSHOOT, PRESHOOT | 25 %, 5 % | 26.2, 5.0 | 27.4, 5.2 |
| | FOV, FPRE | 15 %, 10 % | 18.1, 8.5 | 17.8, 9.3 |
| sine, 1 kHz | VAMP | 200 mV | 212 | 204 |
| | PERIODRMS | 70.7 mV | 72.5 | 69.9 |
| | RISE | 295 µs | 297 | 292 |
| sine, 1 MHz | RISE | 295 ns | 300 | 294 |
| ramp, 1 kHz | RISE | 400 µs | 392 | 395 |
| square, 1 kHz | VAMP | 200 mV | 204 | 196 |
| | PERIODRMS | 100 mV | 102.7 | 99.0 |

CH1 reads about 4 % more than CH2 for every wave: that is the gain of the channel and its probe together. With a 1 MHz
square wave the delays between the channels (FRR, FFF) were 0 to 2 ns, and 498 to 502 ns from a rising to a falling edge.

## Above 200 MHz

What the converter side can do (from the firmware, and tried in the emulator):

* 1 GSa/s needs **one channel on** and 4K or 40K memory. Up to about 450 MHz then has more
  than two samples a period. With two channels it is 500 MSa/s, good to about 220 MHz.
* At 1 GSa/s, FREQ, PERIOD and VPP, the spectrum analyzer in Extended mode and
  Math → Harmonics were right at every frequency tried from 50 to 449 MHz.

What limits a real scope is the analog input in front of the converter. A
[published test](STOCK_ISSUES.md#sources) saw about half the amplitude at 200 MHz and the
−3 dB point near 100 MHz, with a 250 MHz sine still drawn and counted. So above 100 MHz:

* **Frequency and period** can be trusted as long as the wave is a few divisions high.
* **Amplitude** reads low: by about 30 % at 100 MHz and 50 % at 200 MHz on that unit. dsomod
  does not correct it, because the curve of your scope is unknown. `dsomod cal resp`
  measures it with a generator ([CALIBRATION.md](CALIBRATION.md)).
* **Shape** is lost: a 200 MHz square wave has its next harmonic at 600 MHz, so it looks like
  a sine on any scope of this class.

A low reading is not a low voltage: the probe and the input still see all of it.

## When nothing is measured

* A second press of the **Measure** key, while its menu is open, switches all measurements off:
  that is Hantek's design. A message says so since 0.12.1; the key shows them again.
* A box or the table shows `*****` next to a good signal after a command over SCPI:
  [STOCK_ISSUES.md](STOCK_ISSUES.md#a-measurement-shows--over-scpi), fixed in 0.12.1.
* A signal that is gone from the trace is gone for the measurements too: see the note in the
  corner ([SMOOTHING.md](SMOOTHING.md#a-filter-that-takes-the-signal-away)).

## To check on a real scope

See [HARDWARE_TEST_PLAN.md](HARDWARE_TEST_PLAN.md): a sine of known frequency at 100, 150, 200
and 250 MHz on one channel, FREQ against the generator, then the same at a slow time base for
the note.

## How it works

`pmeas.c` in `nograb.so`, with `mexact.h` (the arithmetic, tested on the PC by `make
test-meas`). Which phoenix functions it changes and what it checks first:
[PHOENIX_HOOKS.md](PHOENIX_HOOKS.md#time-measurements-and-the-counter-pmeasc). `dsomod report`
shows `meas_exact` and `alias_note`; with another phoenix version both are `stock` and phoenix
measures as it always did. The numbers above are from `emu/suniv/check_screens.py`, parts
`fast` and `fastspec`.
