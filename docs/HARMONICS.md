# Harmonics and THD

**Math → Harmonics** measures the distortion of a periodic signal on CH1 or CH2: THD, THD+N,
and the level of each harmonic from the 2nd to the 10th. The result is shown live in a box
at the top left of the wave area, and is updated every 2 to 3 seconds.

Status: **tested in the suniv emulator with phoenix 20250418, on the emulator's ideal test
signals. Not yet tested on a real scope.** It needs no signal generator, so it works on
both C and D models.

Code: [`harm.c`](../workspace/custom_fw/src/dsomod/harm.c) (the job, the box, the
commands) and [`dsp.c`](../workspace/custom_fw/src/dsomod/dsp.c) (the analysis). It reads
the record the same way Quick Fetch does ([QUICK_FETCH.md](QUICK_FETCH.md), `wave.c`) and
draws through the overlay ([PHOENIX_HOOKS.md](PHOENIX_HOOKS.md#the-overlay-povlc)).

phoenix's own FFT (Math → Operator FFT) shows the spectrum. It gives no THD and no table of
harmonics, so dsomod adds only that.

## Use

1. Put the signal on CH1 or CH2. Make it 4 to 7 divisions tall, and not clipped: the ADC
   has 8 bits, and a small signal has a high noise floor.
2. Choose a time base at which the record holds at least 6 periods. 20 to 100 periods are
   best. The record is longer than the screen: at 4K memory it covers 16 divisions.
3. **Math → Harmonics**: `CH1` or `CH2`. The item is on page 2 of the Math menu (operators
   + − × ÷) and on page 3 of the FFT menu (operator FFT). Both show the same setting, and
   either can turn it off.
4. **Harmonics**: `Off` takes the box away.

A press on an item with several choices opens its list: turn V0, push it to take one
([NATIVE_UI_INTEGRATION.md](NATIVE_UI_INTEGRATION.md#lists)).

The Math channel does not need to be on. Harmonics works from the channel's record, not
from the Math trace.

## The box

With the emulator's test signals (CH1 a 1 kHz sine of 1.5 V amplitude, CH2 a 1 kHz square
from 0 to 2 V), 1 ms/div, 4K memory:

```text
CH1 harmonics  f0 1.0000 kHz  1.059 Vrms
THD 0.373 %  -48.6 dB   THD+N 1.11 %
H2   <-64   H3  -55.9   H4   <-64 dBc
H5  -53.2   H6   <-64   H7  -53.4
H8   <-64   H9  -57.1   H10  <-64
16 periods, 4000 points, noise -70 dBc
```

```text
CH2 harmonics  f0 1.0000 kHz  0.9003 Vrms
THD 42.9 %  -7.4 dB   THD+N 48.3 %
H2   <-37   H3   -9.5   H4   <-37 dBc
H5  -14.0   H6   <-37   H7  -16.9
H8   <-37   H9  -19.1   H10  <-37
16 periods, 4000 points, noise -43 dBc
```

| Line | What it is |
|---|---|
| 1 | the channel, the fundamental frequency f0, and the RMS voltage of the fundamental alone (probe factor and V/div included) |
| 2 | THD in % and in dB, THD+N in %. `THD < x %` when the harmonics are lost in the noise |
| 3–5 | each harmonic in dB below the fundamental (dBc). `<-64` means it is within 6 dB of the noise floor, which is −70 dBc here: it is not measured, only known to be smaller than −64 dBc |
| 6 | periods in the record, points, and the noise floor of one harmonic; or a warning (below) |

With a display theme, the box is a rounded card in the theme's colours, the first line in
Inter and the columns in JetBrains Mono, so they stay aligned
([OWN_SCREENS.md](OWN_SCREENS.md#the-overlays-panels)).

The square wave shows the numbers to expect from theory: the odd harmonics of a square
wave are 1/3, 1/5, 1/7, 1/9 of the fundamental (−9.54, −13.98, −16.90, −19.08 dBc), the
even ones are zero, and its THD up to the 9th harmonic is 42.9 %.

The sine is ideal in the emulator, yet its odd harmonics are at −53 to −57 dBc. That is
the 8-bit ADC itself: rounding a sine to 8 bits makes odd harmonics at about that level.
An exact DFT of an ideal sine rounded the same way gives the same values. A THD below
about 0.5 % cannot be measured with a signal 6 divisions tall.

## What it measures

Every 2 s (3 s after an error), the job:

1. asks phoenix for the memory depth (`:ACQuire:POINts?`). Above 40K points it reads
   nothing and says so;
2. reads the record with `PRIVate:WAVeform:DATA:ALL?`, as Quick Fetch does;
3. analyses the samples of the chosen channel.

The analysis ([`dsp.c`](../workspace/custom_fw/src/dsomod/dsp.c)):

* **f0** comes from the crossings of the signal's mean, with hysteresis. It is then
  refined three times from the phase difference of the fundamental between the first and
  second halves of the record. An error in f0 would leak the fundamental into the
  harmonics' bins. On synthetic records (below), f0 came out within 1.2·10⁻⁵ of the
  true value.
* **Each harmonic** k·f0 (k = 2 … 10, only below 0.45 × the sample rate) is measured with
  a DFT at exactly k·f0, not at the nearest FFT bin, with a 4-term Blackman-Harris window
  (side lobes about −92 dB). The window's main lobe is ±4 bins wide, so harmonics need at
  least 4 periods between them. The record needs 6.
* **THD** = √(A₂² + … + A₁₀²) / A₁, the harmonics measured over the fundamental (THD-F).
* **THD+N** = everything in the record that is not the fundamental or DC, over the
  fundamental: the fitted fundamental is taken off the samples one by one, and the rms of
  the rest (window-weighted) is divided by the fundamental's. It includes the harmonics,
  noise, and harmonics above the 10th. (Until 0.9.0 it was the difference of two large
  numbers, which was wrong by up to a factor of 2 under 1 %, or 0.)
* **The noise floor** is what is left when the fundamental and the harmonics are taken
  away, as it shows in one harmonic's DFT with this window. A harmonic less than twice the
  floor (6 dB) is shown as `<` the floor + 6 dB.

The scope's CPU has no FPU. The DFTs are done in integers (a Q15 sine table, a 32-bit
phase accumulator, 64-bit sums); doubles are used only once per DFT. How long an analysis
takes on a real scope has not been measured.

## Messages

| Message | Cause, what to do |
|---|---|
| `CHn is off` | the channel is not shown; turn it on |
| `signal under 0.64 div: use a smaller V/div` | less than 16 ADC codes peak-to-peak |
| `no periodic signal` | no stable crossings, or the fundamental is too small |
| `x periods in the record, needs 6: turn the time base slower` | too few periods for the window |
| `clipped: wrong values, larger V/div` | samples at the ADC's limits; clipping adds harmonics that are not in the signal |
| `H6+ over fs/2 (6.2500 kHz): faster time base` | harmonics 6 and up are above half the sample rate and are not measured. Worse, they fold back onto the ones that are: a square wave at 20 ms/div shows H2 and H4 at −24 dBc. Use a faster time base |
| `memory 400K: too long, use 4K or 40K` | records of more than 40K points are not read (Acquire → Memory Depth) |
| `phoenix does not answer` | phoenix's SCPI hook does not answer (busy, or stopped) |

## Side effects

* **The status label flickers STOP.** phoenix pauses its acquisition while it hands over a
  record, and its status label shows STOP meanwhile. In the emulator the label showed
  STOP in 4 of 12 screenshots with a reading every second, and in 2 of 20 with a reading
  every 2 s, which is what the job does now. `:RUNning?` stays ON.
* **phoenix's UI waits while a record is handed over.** The SCPI hook holds phoenix's
  event lock during each SCPI call, as phoenix's own USB SCPI thread does, so key presses
  are handled after the call. A 4K record of two channels takes 2 calls of 4000 samples.
  That is why records of more than 40K points are not read.

## Limits

* **Not tested on a real scope.** The emulator's signals are ideal: no noise, no ADC
  non-linearity, no front-end distortion. A real scope adds its own harmonics. With an
  8-bit ADC, expect a floor around −50 dBc at best.
* **Only 4K memory was tested.** When Harmonics was tested, the emulator's FPGA model made
  4K captures only. It gives every memory depth since 0.9.0 ([emulator.md](emulator.md)),
  but Harmonics was not tested again with deeper records. 40K is allowed, but untested.
* **Older emulator builds froze phoenix's UI** after the memory depth was changed
  400K → 4K → 40K and a record was read. It came from the emulator's FPGA model and was
  not seen any more once the model was fixed. See
  [KNOWN_ISSUES.md](KNOWN_ISSUES.md#quick-fetch).
* At slow time bases the record's sample rate is low. Whether a real scope filters before
  it lowers the rate is not known; the emulator does not, and there harmonics above half
  the sample rate fold back (see `H6+ over fs/2` above).
* The fundamental must be the strongest periodic component, and the signal must be
  periodic. Pulses with a small duty cycle, or noise-like signals, give wrong or no
  results.
* f0 is measured from the record, not from phoenix's frequency counter.

## Console

```text
dsomod harmonics ch1 | ch2   show the box for CH1 / CH2 (what the menu item does)
dsomod harmonics off         take it away
dsomod harmonics status      on or off, and the last result
dsomod harmonics run [-c 1|2] [-n COUNT]
                             in the foreground: each result on stdout, COUNT times
                             (default: until Ctrl-C); refused while the box is on
```

Files:

| Path | What |
|---|---|
| `/tmp/dsomod-harm.state` | `SOURCE` (0 off, 1 CH1, 2 CH2): what the menu item shows. Only the commands write it |
| `/tmp/dsomod-harm.last` | the last result: `F0`, `THD`, `THDN`, `FLOOR_DBC`, `KMAX`, `H2`… (dBc, `<` when under the floor), the box's lines, `PID` of the job |
| `/tmp/dsomod-harm.lock` | keeps a second job from starting |

The menu's command only writes `SOURCE` and signals the job. It must not use SCPI
([NATIVE_UI_INTEGRATION.md](NATIVE_UI_INTEGRATION.md#what-the-command-must-do)). The job
reads `SOURCE` every round, switches the channel, or takes the box away and ends. If the
job dies, the box goes away by itself after 30 s.

## Tested in the emulator

2026-12-08, suniv emulator, phoenix 20250418, 4K memory:

* CH1 (sine) and CH2 (square) at 1 ms/div: the values in [The box](#the-box). CH1:
  1.059 Vrms (1.5 V/√2 = 1.061). CH2: 0.9003 Vrms (4/π/√2 = 0.9003); H3, H5, H7, H9
  within 0.1 dB of theory.
* Math → Harmonics from the menu: CH1, then CH2; the box changed channel. From the FFT
  menu (page 3): the item showed CH2, and Off took the box away and ended the job.
* Each message in the table above was produced by its cause, except `no periodic signal`
  and `phoenix does not answer`: CH2 off; CH1 at 10 V/div (0.3 div); CH1 at 0.2 V/div
  (clipped); 1.6 periods at 100 µs/div; `H6+ over fs/2` at 20 ms/div; `memory 400K` at
  400K.
* On the host (`dsp.c` built for x86), synthetic 8-bit records: a sine with H2, H3, H5
  at −40, −50, −60 dBc, at frequencies between DFT bins, 6 to 205 periods, 4000 and 40000
  samples. Each harmonic came out within 0.5 dB, f0 within 1.2·10⁻⁵. With noise added, a
  harmonic under the noise was marked `<`. 4 periods and a 12-code signal were refused.
* `make test-harm` repeats this on the host with 1500 checks of f0, the level, each
  harmonic and THD+N against a computation in floating point. In the emulator,
  `check_screens.py harmonics` compares the box with the signal put in: the level within
  0.2 %, THD+N what 8 bits give (about 0.6 % at 3 Vpp and 500 mV/div), and a square's
  harmonics within 0.15 dB of 1/n.
