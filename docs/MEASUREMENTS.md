# Measurements, fast signals and aliasing

What the numbers under the wave are worth, what dsomod changes about them, and what the
scope can and cannot show above its nominal bandwidth.

> Where a number comes from a real scope, a DSO2D15, it says so. The others come from the emulator,
> whose FPGA model has an ideal 8-bit converter and no analog input stage. What is still to check on
> a real one is [at the end](#to-check-on-a-real-scope).

## Frequency, period, widths, duty, rise and fall

phoenix measures on the 4000 points it draws, not on the whole record, and it counts whole
points from the first to the third crossing of the middle. So the result moves in steps of
one sample: 5 % at 50 MHz and 1 GSa/s, 20 % at 200 MHz. That is why the readings of a fast
signal jump. In the emulator 201.3 MHz read 200 to 250 MHz and 449 MHz read 333 to 500 MHz.

With dsomod (`nograb.so`, always on) the crossings are placed between the samples, and a
steady signal's result is the mean over all periods on the screen. When the periods are not
equal (a data signal, a burst), it is the first one, as phoenix does. Since 0.12.1 periods count as equal when they
are within 20 % of each other, or when three quarters of them are: with 2.8 samples a period one period of a steady 180 MHz sine
can be 10 % off, and the first one alone read 165 to 198 MHz (worked out from records of a real scope).

| One channel, 10, 50 and 200 ns/div | phoenix alone | With dsomod |
|---|---|---|
| FREQ and PERIOD, 50 to 301 MHz | up to 25 % off | within 0.02 % |
| FREQ and PERIOD, 397 and 449 MHz | up to 26 % off | within 0.1 % |
| + DUTY of a sine, 50 to 151 MHz | | within 0.1 of 50 % |

At 2 ns/div only a few periods are on the screen, so the result is coarser there (449 MHz
read 469 MHz). SCPI, the web page, the Logger and MQTT get the same numbers: they ask phoenix.

RISE and FALL need a wave of 16 steps of the converter (0.64 divisions) since 0.12.1. phoenix looks for a crossing
that goes 4 steps past the 10 % and the 90 %, which a sine lower than 45 steps (1.8 divisions) does not have: no value, 0 over SCPI.
With so few steps the result is coarse: about 8 % rms at 20 steps (calculated, with noise).
An edge that turns round before its 90 % and goes back through the middle is left out when there are others. The tops of a fast wave with
noise differ, and such an edge was measured up to the next one: 7.5 ns for 1.8.
An edge shorter than two samples cannot be measured well: 180 MHz (1.64 ns) reads 1.7 to 2.0 ns, and 2.1 to 2.4 where its points lie 1 ns apart
(50 ns/div, or 100 ns/div with one channel).

VPP at 20 ns/div and faster reads up to 4 % high for a fast sine (3.12 V for 3 V at 100
MHz). phoenix draws sin(x)/x curves between the samples there, and their tops are above the
samples. dsomod does not change that.

## The counter against the frame

Since 0.12.1 one rule, for every signal and time base, says whether the FPGA's frequency counter
and the wave on the screen tell the same story (`mx_count_vs_frame` in `mexact.h`). The counter
compares every sample at the full rate with its own level and band (W 0x13 to 0x16); a frame has
some of those samples. dsomod counts the frame's crossings of the same level and band, as the FPGA
does (below L − h, then at L), and compares them with what the count means for the frame's time
(f × t crossings):

| Count against frame | What it means | What dsomod does |
|---|---|---|
| more than twice, and 3 crossings more | the counter counts noise on the edges, faster than the points | Sensitivity Auto widens that channel's band ([TRIGGER.md](TRIGGER.md#auto)) |
| within one crossing | they agree | FREQ and PERIOD may use the counter, below |
| anything else, or the signal has fewer than 16 points a period | the frame cannot say | nothing |

FREQ and PERIOD take the counter's value, when its counts are a clock's (the same two seconds in a
row) and the frame agrees with it, in two cases where the middle of the wave cannot say:

* fewer than three crossings of the middle on the screen, less than a period of a slow wave: phoenix
  shows `*****` there;
* crossings of the middle at least 1.5 times faster than the count: a small ripple or noise on a
  slower wave (a 10 MHz signal coupled into a 10 kHz sine), not its period. Slower ones are left to the
  rule for a second hump.

Measured on the real scope (2026-12-18, DSO2D15): CH2, the scope's generator, a 10 kHz sine of 3 Vpp
at 1 V/div, with CH1's 10 MHz square coupled into it; trigger CH2, Rising, 0 V, Sensitivity Auto:

| | Before | Since |
|---|---|---|
| 5 µs/div (0.7 of a period on the screen) | FREQ `*****`; the counter 10 kHz, 0, 196 kHz, 308 kHz | FREQ 10.00 kHz 30 of 30 s (band 12 → 25 codes) |
| 2 µs/div | `*****`; frames where the ripple crossed the middle read 0.65 to 8.9 MHz (1 or 2 of 20, measured while the fix was half done) | 25 of 25: 10.00 kHz (9.999 once, as the counter) |
| 5 and 20 µs/div | | 25 of 25 each: 10.00 kHz |
| CH2 at 1 MHz (5 and 1 µs/div), 100 kHz square; CH1's 10 MHz | | unchanged: right every second |

The ripple's own points: 2 codes rms, 5 at most, at 50 MSa/s; the counter needed more than 12 codes.

Not solved: at 50 ns/div the screen holds 0.7 µs of the 10 kHz sine. The frame then says nothing about
the counter, Auto cannot learn the band there, the counter counts the noise (about 410 kHz), and FREQ
shows what the ripple's crossings give, as phoenix does. A band learned at a slower time base for
the same V/div is kept.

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
* the wave has the counter's frequency as well as it can be read (within 0.3 % below 100 kHz, 1 to 5 % above, by the periods on
  the screen and the height), and the counts are a clock's (since 0.12.1).
  At 10 ns/div the screen holds seven periods of 50 MHz, so the last digits of FREQ moved from
  one reading to the next; the counter looks at a whole second.

In the first three cases the widths, duty cycles and edge times show no value (`***`, 0 over SCPI),
since they would describe a wave that does not exist.

After a change of the position, the V/div or the trigger's source, the counter needs up to five
seconds; until then FREQ is the wave's. After a change of the time base it starts anew as well. For those one or two seconds its old value goes on where
the wave is that value's fold; before that, 180 MHz read 70 MHz for a moment at 1 µs/div (250 MSa/s).

In the first two cases the picture itself is wrong, so a note comes up after about three seconds:

```
Not the real wave: CH1 has 449 MHz
500 MSa/s is too slow: use a faster time base
```

The second line says what helps: a faster time base, 4K or 40K memory (the deep memory takes
at most 250 MSa/s, 125 MSa/s with two channels), or switching one channel off. The note stays
after Stop, because the wave is still that one. Its text is also in `/tmp/dsomod-alias`, which
is empty when there is no note.

With **two channels on** a second note is possible (since 0.12.1), when the wave on the screen has more than 200 MHz:

```
CH1: 240 MHz, or 260 MHz
Two channels cannot tell: switch one off
```

Each channel then has 500 MSa/s, and so has its counter: 260 MHz gives the same samples as 240 MHz, so FREQ says 240 for both. With one channel
on the rate is 1 GSa/s, and FREQ says 260.

Next to half the sample rate few samples are left of each period, and edges between them get lost. From a quarter of the rate on
(125 MHz with two channels), and when the counter has no steady value, FREQ comes from how alike neighbouring samples are, and then from the
strongest line near that frequency (`mx_sine`, `mx_peak` in `mexact.h`). Where that finds no sine either, FREQ shows `*****`.

Limits:

* A single capture gets no note either, as it takes several frames. Run first, then Single.
* A counter that does not stand still (it differs by more than 1 % from second to second) is
  not used.
* A counter counts where the signal crosses a level: the trigger level for the trigger's source, and the
  middle of the wave for the other channel. With the trigger level outside the signal the
  source's counter stands at 0, and FREQ is the wave's, right or not. Noise or another signal on a slow
  edge makes a counter count too much (a 1 kHz sine with ±0.3 V on it: 495 to 522 kHz); the box then
  shows the wave's frequency, but `:MEASure:CHANnel<n>:FREQ?` reads the counter. Trigger → Sensitivity
  → Auto widens both counters' bands past that noise ([TRIGGER.md](TRIGGER.md#auto)).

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

CH1 reads about 4 % more than CH2 for every wave: that is the gain of the channel and its probe together.

The same generator at higher frequencies, a sine of 2 Vpp on both channels (the middle of five readings; the true RISE of a sine is 0.295
periods). Its voltage falls with the frequency ([KNOWN_ISSUES.md](KNOWN_ISSUES.md#what-the-hardware-does)), so at 100 mV/div
the wave is only 16 steps high at 25 MHz:

| Frequency | FREQ, CH1 and CH2 | RISE: true | CH1 | CH2 | + DUTY |
|---|---|---|---|---|---|
| 2 MHz | 2.000 MHz | 148 ns | 153 | 150 | 50.0, 50.1 % |
| 5 MHz | 5.000 MHz | 59 ns | 62 | 60 | 50.1, 50.0 % |
| 10 MHz | 10.00 MHz | 29.5 ns | 32.2 | 30.2 | 50.4, 50.3 % |
| 20 MHz | 20.00 MHz | 14.8 ns | 17.4 | 15.8 | 50.4, 50.6 % |
| 25 MHz | 25.00 MHz | 11.8 ns | 15.3 or none | 12.2 | 50.0, 49.5 % |

After a change of the frequency FREQ is the wave's for about three seconds, within 1 % at these time bases, and then the counter's.

## Delays between the channels

FRR is the time from a rising edge of the channel to a rising edge of the other one, FFF the same for falling edges, FRF from a
rising to a falling edge, FFR from a falling to a rising one. The four with an L (to the last edge on the screen) are as before,
but between the samples.

phoenix subtracts the places of the first crossing of each channel, in whole points (code). Which edge is the first one depends on where the
screen begins: two identical 20 MHz signals read −2 ns in one frame and 48 ns in the next (real scope). Since 0.12.1:

* When both waves have one frequency and run already where the screen begins, the delay is the one to the **nearest** edge, and the mean of all
  of them: from 0.45 periods before to 0.55 after it for FRR and FFF, from 0.25 before to 0.75 after it for FRF and FFR.
* Otherwise (a single pulse, two bursts, two frequencies) it goes from the first edge to the first edge, as phoenix.
* phoenix works out the delays of Measure → Source and gives the other channel the same with the sign turned round. For FRF and FFR that is
  wrong: from CH2's rising to CH1's falling edge is not the reverse of CH1's rising to CH2's falling. Now each is worked out.
* When the wave on the screen is not the signal's ([below](#when-the-points-cannot-show-the-signal)) there is no delay.

One signal on both channels, a real scope, 14 readings each (the middle one, and all of them):

| Signal | FRR | FFF | FRF | FFR |
|---|---|---|---|---|
| sine, 1 MHz | 0.3 ns (−9 to 5) | −4.7 (−8 to 2) | 501 (495 to 503) | 496 (490 to 505) |
| sine, 20 MHz | 0.2 ns (−1.2 to 0.6) | 0.4 (−0.5 to 1.2) | 25.2 (24.1 to 26.0) | 25.4 (23.4 to 26.4) |

## The DVM's frequency

The DVM box shows the counter above 2000 Hz. Below, phoenix takes the length of the last single period, in steps of 8 ns (code). Noise on the slow edge of a
1 kHz sine or ramp made that 985 to 1002 Hz (real scope). Since 0.12.1 it is the mean of the last 48 periods read, about two
seconds, without the ones that are more than 3 % from the middle one: 1.000 to 1.001 kHz, 299.9 to 300.3 Hz, 1.899 to
1.901 kHz. A new frequency shows after three readings.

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

### 180 MHz on a real scope

A 180 MHz sine from an outside source on both channels of a DSO2D15 (2026-12-17), about 1.8 divisions high, DC coupling, both
channels on (500 MSa/s, 2.8 samples a period). The readings went up and down between these values:

| 2 ns/div | Before | Now |
|---|---|---|
| FREQ, CH1 | 172 to 189 MHz | 180.00 |
| FREQ, CH2 | 170 to 188 MHz | 179.99 |
| `:MEASure:CHANnel1:FREQ?` (the trigger's source) | 109.1 to 179.8 MHz | 180.0007 |
| RISE, FALL | 1.5 to 7.6 ns | 1.7 to 2.05 (true: 1.64) |
| + DUTY | 44 to 54 % | 48 to 53 |
| FRR, FFF | 0.56, 0.58 ns | 0.57, 0.60 |

FREQ is right on both channels at 2, 5, 10, 20, 50, 100 and 500 ns/div, 1, 5 and 10 µs/div and 1 ms/div, with CH2 as the trigger's source, and with CH1
alone (1 GSa/s, and 125 MSa/s at 2 µs/div). Auto finds the signal and triggers on it. Average changes neither the height nor the frequency. CH2's counter is 50 ppm
low whatever its band is, probably from the short disturbances in [TRIGGER.md](TRIGGER.md#what-is-left-the-scopes-clock) (inferred).

A second signal, 175.0245 MHz at 2 V/div and 10X (2026-12-17), where CH1 is 12 converter steps high and CH2 7, showed what was left:

* **The band after switching on.** The scope starts with phoenix's band, which is wider than so small a wave. The counter of the trigger's source
  then said 350 Hz, and by that count the band was not made smaller. Now a steady wave of 15 MHz or more on the screen is enough.
* **The band after another time base.** phoenix writes its own band again with some of them (seen from 50 ns to 20 µs/div), with the same result. The
  fast signal is now remembered for 5 s.
* **Edges lost between the samples.** At 100 ns/div FREQ of CH2 jumped between 29 and 172 MHz. When the periods on the screen are not alike
  and the counter knows the signal, the box shows the counter's frequency; without a counter it shows `*****`.

Now both boxes say 175.02 and the counters 175.0251 MHz at 50 and 100 ns/div, 20 µs/div and 1 ms/div. After a change of CH2's
position its box can show `*****` for about a second.

### Two different signals on a real scope

180 MHz on CH1 and 50 MHz on CH2 (2026-12-17), from two outputs of the same source, 2 V/div. Nothing of one channel gets into the measurements of the other: CH1's values
are the same with CH2 set to GND. But CH1's *signal* has the other one on it: 190 mV at 50 MHz and 215 mV at 150 MHz beside 530 mV at 180 MHz. That does not change with
CH2's V/div (200 mV to 5 V), with CH2 at GND or switched off, so it gets in before the scope's inputs are switched: at the source or between the probes.

Such a wave has no two periods alike, and the counter of CH1 misses the low ones (160 MHz). What was wrong, and what is there now:

| CH1 | Before | Now |
|---|---|---|
| FREQ at 10 ns to 500 ns/div | 179.7 to 180.7 MHz | 179.6 to 180.3 |
| FREQ at 2 µs/div (125 MSa/s), 1 ms/div | 54.14, 0.0006 to 0.02 MHz | `*****` |
| RISE | up to 7.9 ns (33 once) | 1.8 to 2.6, or `*****` |
| + DUTY | 14 to 81 % | `*****` |
| The counter over the time bases | 96 to 171 MHz | 160 to 172 |

* A signal that the counter sees, but not steadily, is folded in a slower record all the same. Its frequency is not known then.
* RISE and FALL first take only the edges that go straight from one level to the other. The old rule also took one that turned round half way, so the next period ended it.
* The trigger band is set for the highest frequency of the last seconds. A wide band makes the count lower, and a lower count made the band wider.

CH2 read 50.000 MHz at every time base, with either channel as the trigger's source.

Later the same day CH1's 180 MHz came weaker, and at 200 and 500 mV/div it was only as high as the 50 MHz on it (about 0.17 V each;
at 2 V/div 0.30 V to 0.18). How high 180 MHz is depends on the V/div there: it is above the 150 MHz that the scope is made for.
Such a wave has no frequency that its edges could say. FREQ showed 47 to 100 MHz in more than half of 43 readings with CH1 alone, and the counter 106 to 130 MHz.
Periods that differ are no longer enough for a value from 15 MHz on, and a value that is more than 10 % off the counter's is none: `*****` in all
readings now. 50 MHz on CH2 did not change.

A wave with a second hump in each period goes through its middle twice, and its edges do not say how long a period is. 50 MHz with 100 MHz on it
(2026-12-18, CH2 alone) had periods of about 7 and 13 ns by its edges, in turn. The counter looks at the trigger's level and can know better. So when the
periods are not alike, the wave is compared with itself one period of the counter later. When it is the same then, and not after a half or a third of it, FREQ and PERIOD are
the counter's: 50.00 MHz. Widths and + DUTY stay `*****` for fast waves.

#### When the trigger's level goes through the hump

Then the counter counts the hump too: twice a period, or nearly, as it misses some when the level is near the hump's top. On 2026-12-18,
with 100 MHz on CH1 and 50 MHz on CH2 (with the 100 MHz on it), CH2 at 2 V/div and its trigger level at 1.2 V, FREQ showed 100.00 MHz
for CH2, and 99.7 to 100.3 MHz when the counter's count was not steady and the edges were used.

Now the wave is compared with itself one count later. With 5 points a period (100 MHz at 500 MSa/s) a straight line between two
samples is up to a fifth of the height off, so a windowed sinc of 12 samples gives the points between them (`mx_apart` in
`mexact.h`). When the wave is far from itself one count later (half of its mean distance from its middle or more) and alike after two
and four counts (a fifth or less), it was counted twice a period; after three and six, three times. In the record above it was 1.50 of
that distance from itself after one count, 0.04 after two and 0.07 after four. Its period is then taken from the crossings of a level
that it goes through the same way in every period (the middle, then nearer its top or its base), over the part that is measured, and
the counter's half is kept when the two agree within 1.5 in 10,000. Edges that look steady are checked too: with few points a period
4.6 and 5.4 points apart are within the fifth that `mexact.h` allows.

The part that is measured is the screen's: at 10 ns/div 140 ns, 7 periods of 50 MHz, so that period is good to some 0.5 %. CH2 read
49.73 to 50.19 MHz at 1.2 and 0.4 V, now and then `*****`, and 50.00 MHz at 5 V/div and at the level that Auto chooses, which stays
clear of the hump. Over a whole record of 4000 points (400 periods) the crossings gave 49.9995 to 50.0048 MHz.

Not longer than four counts: the scope's sampling clock moves by about a quarter of a ns at 1.48 MHz
([KNOWN_ISSUES.md](KNOWN_ISSUES.md#what-the-hardware-does)), and the record was 0.14 of the distance from itself after 80 ns, 0.38
after 320 ns and 0.13 after 640 ns. Simulated (`tests/meas/mexact_test.c`, and 60,000 more made-up waves): sines of 2.5 to 8 points a
period are never divided, waves with a hump of twice or three times their frequency always; a second signal that is not in step is
not taken for a hump when its frequency is 4 % or more away from a half (or two thirds) of the counted one. Nearer than that it can be.
Below 2.5 points a count (above 0.4 of the sample rate) nothing is divided.

### 260 MHz on a real scope

From the same source and probes (2026-12-17); in the record it is 0.06 to 0.11 V high on CH1 and 0.04 to 0.07 V on CH2 (amplitude), 5 to 16 converter steps.

| | FREQ before | FREQ now | Counter |
|---|---|---|---|
| CH1 alone, 1 GSa/s, 100 to 500 mV/div | not measured | 259.95 to 259.99 MHz | 259.95 to 259.99 |
| Both on, CH1, 100 to 500 mV/div | 242 to 246 | 239.5 to 240.7, and the note | 216 to 231 |
| Both on, CH2, 100 and 200 mV/div | 119 to 304 | `*****` | 205 to 215 |

The counters of two channels stay below 240 MHz: next to half the sample rate the samples of a wave grow and shrink, and the small ones do not get through the band.

### 300 MHz on a real scope

From the same source (an Si5351, whose data sheet ends at 200 MHz) through the same probes (2026-12-17) 300 MHz is too small to be measured. In the records, where its place
is known, it has an amplitude of 30 mV on CH1 at 200 mV/div, 18 at 100, 10 at 50 and 11 at 20 mV/div, and about half of that on CH2; at 175 MHz it was about 0.55 V. So it is never more than 4 to 5 converter steps high from 50 mV/div up, and
the probes pick up FM stations of about 5 mV each besides. At 2 V/div FREQ shows `*****`. At the sensitive steps there is no steady trigger, the counters count the mixture
(0.02 to 107 MHz), and FREQ showed chance values around 100 MHz and now and then 300. (Not tried again since FREQ shows `*****` for such waves.) Firmware cannot change that. With one channel on (1 GSa/s)
the spectrum of the record has its line at 300.00 MHz; with two on it is folded to 200 MHz. How much of the loss is the source, the probes or the scope was not measured.

## Auto and the boxes

Hantek's Auto never touches the measurement boxes. With one box, FREQ of CH1, and a signal on CH2 as well, Auto showed both waves and still
only CH1's frequency. After 0.21.0 a channel on which Auto has found a wave, and that has no box at all, gets a **FREQ** box
(`nograb.so` `pmeas.c`).

* The boxes that are there stay, in their order. With four of them nothing is added: there is no room for a fifth.
* Nothing is added while the measurements are off, or while the table of all measurements is shown.
* A box that is not wanted goes as always: **Measure** → **Delete**.

Seen on a real scope with 100 Hz on CH1 and 97.5 MHz on CH2: `100.00 Hz` and `97.50 MHz` next to each other. The other cases are in
`emu/suniv/tests/auto_channels.py`.

**Over SCPI** every `:MEASure:CHANnel<n>:ITEM? NAME` also puts a box for that item on the screen, and with four of them the oldest goes (phoenix's
design). A name that phoenix does not know (`RISE` for `RTIMe`) was answered with the frequency; after 0.21.0 the answer is 0.

## When nothing is measured

* A second press of the **Measure** key, while its menu is open, switches all measurements off:
  that is Hantek's design. A message says so since 0.12.1; the key shows them again.
* A box or the table shows `*****` next to a good signal after a command over SCPI:
  [STOCK_ISSUES.md](STOCK_ISSUES.md#a-measurement-shows--over-scpi), fixed in 0.12.1.
* A signal that is gone from the trace is gone for the measurements too: see the note in the
  corner ([SMOOTHING.md](SMOOTHING.md#a-filter-that-takes-the-signal-away)).

## Statistics: the digits the values hold

**Measure → Statistics** shows Cur, Avg, Max, Min, Rmse and Count of each box. phoenix
writes every number with two decimals at most and drops the zeros at the end, in the unit
it picks (the steps of 1000 that put the number between 1 and 1000). A steady 10 kHz is
`10KHz` in every column, whether the values agree to a hertz or to a kilohertz, and the
mean of a thousand values has no more digits than one value.

Since 0.12.2 each number goes on down to its own uncertainty, worked out from the values'
spread that phoenix keeps for the box anyway (Rmse, Max and Min):

| Column | Uncertainty |
|---|---|
| Cur, Max, Min | one value: Rmse, or half of Max − Min when that is larger |
| Avg | the mean of Count values: Rmse / √Count |
| Rmse | itself, to about Rmse / √(2 Count) |

Half the range is there for values that come in steps, like the counter's 1 Hz: values that
jump between 999 and 1001 Hz have an Rmse below 1 Hz, but a single one is only good to 1 Hz.

The last digit shown is the place of the uncertainty's first digit. A column never shows
fewer digits than phoenix: where the uncertainty is 0.01 of the unit or more, or there is no
spread (the same value every time), or there is one value, the text is phoenix's own. An
Rmse or a range below a billionth of the value counts as no spread: phoenix's running sums
leave a rounding rest like that in Rmse when every value is the same. At most 6
significant digits for times and frequencies (they come from the crystal's clock), and 4 for
volts and percents: they come from the 8-bit ADC's codes, averaged, and the gain is good to
a few percent (Hantek's specification), so the 4th digit says how steady a voltage is, not
how right. The same rule holds for every item and every unit; nothing is tuned per
frequency.

Example (computed on a PC, `make test-meas`): 10 kHz from the counter, steady to ±0.3 Hz,
is `10.0000KHz` in Cur; 10 kHz that wanders by ±30 Hz is `10KHz` in Cur, and after 10000
values Avg is `10.0000KHz` (±0.3 Hz). 3.22 V ± 20 mV stays `3.22V` in Cur and becomes
`3.220V` in Avg after 10000 values.

In the emulator (2026-12-19, CH2's 1 kHz test square, Freq and PK-Pk boxes): with a
steady signal every column is phoenix's text in both rows (`2.96V`, `1KHz`, Rmse `0uV` and
`0.00Hz`). With the frequency stepped between 999, 1000 and 1001 Hz for 18 seconds (1774
values, Rmse 0.39 Hz), Freq read Cur `999Hz`, Avg `999.996Hz`, Max `1.001KHz`, Min
`999Hz`, Rmse `392.14mHz` (phoenix's: its uncertainty is 7 mHz); with two decimals, phoenix's own
text for Max would be `1KHz`. Not yet seen on a scope.

How: phoenix's drawing of the measurements (0x66a20) asks `meas_stats_get(box, column)`
(0x517bc) for each number and hands it at once to `meas_format_stat_value(item, number,
text)` (0x54544). Both jump to `pmeas.c` (FNV-1a of each checked first, with the table of
units at 0xca290): the first remembers which box and column the number is, the second works
out the decimals (`mx_stat_u2` and `mx_stat_decimals` in `mexact.h`) and writes the text with phoenix's own
`format_value_by_unit_kind` (0x42ef4), so units and spelling stay phoenix's. `dsomod
report` shows `stat_digits on`.

## Against phoenix without dsomod

To see that dsomod's changes did not move any measurement, the same start-up setup was measured by
phoenix alone and with dsomod (2026-12-18, DSO2D15, 0.12.1 with Sensitivity Auto and Align
Independent on). CH1: a 10 MHz square at 2 V/div; CH2: the scope's generator, a 1 kHz sine of
3 Vpp at 500 mV/div; trigger CH2; 200 µs/div. phoenix was started without `nograb.so` through
`/tmp/dsomod-safeboot`, then with it. The numbers are phoenix's own statistics, read from its memory
(the boxes at `0x98cf60`: the sum, the last value, the most, the least, the count), over 270 to
720 frames each:

| Box | phoenix alone: mean (least to most) | with dsomod |
|---|---|---|
| CH2 Pk-Pk | 3.226 V (3.16 to 3.34) | 3.220 to 3.227 V (3.16 to 3.34) |
| CH2 Vmax | 1.620 to 1.622 V (1.48 to 1.74) | 1.619 to 1.621 V (1.50 to 1.80) |
| CH2 Freq | 996.4 to 1000.0 Hz (982.7 to 1016.3) | 999.97 Hz (993.9 to 1006.3) |
| CH1 Freq | 168 kHz (460 Hz to 312.5 kHz) | 9.99978 MHz in every frame |

The voltages are the same: the calibration, the gains and the offsets are used as phoenix uses them.
CH1's 10 MHz at 1.25 MSa/s is folded in the record, and phoenix alone counts the folded wave;
dsomod takes the FPGA's counter there ([above](#when-the-points-cannot-show-the-signal)). CH2's
frequency spreads less with dsomod.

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
