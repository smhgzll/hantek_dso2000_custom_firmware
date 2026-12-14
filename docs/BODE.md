# Bode plot

**Wave Gen → Bode Plot** measures the frequency response of a circuit with the scope's own
signal generator. It sweeps the generator over a frequency range and draws gain (dB) and
phase (degrees) of CH2 against CH1 in the wave area.

Status: **tested in the suniv emulator with phoenix 20250418, against a modelled RC
low-pass. Not yet tested on a real scope.** It needs the signal generator, so it is for
the D models (DSO2D10, DSO2D15) only. The C models have no Wave Gen menu, so the items do
not appear there, and `dsomod bode` refuses at once ("the DSO2C10 has no signal
generator"; [COMPATIBILITY.md](COMPATIBILITY.md#features-by-model)).

Code: [`bode.c`](../workspace/custom_fw/src/dsomod/bode.c). It reads the record the same
way Quick Fetch does ([QUICK_FETCH.md](QUICK_FETCH.md), `wave.c`) and draws through the
overlay ([PHOENIX_HOOKS.md](PHOENIX_HOOKS.md#the-overlay-povlc)).

## Wiring

```text
 Gen Out ──┬──────────── circuit input
           │             circuit output ── CH2
           └── CH1
```

* CH1 sees the generator's output, as it reaches the circuit. Use a BNC T-piece, or probe
  the circuit's input.
* CH2 sees the circuit's output.
* Set each channel's probe factor (Channel → Probe) to the probe you use. The sweep reads
  it with `:CHANnel<n>:PROBe?`.
* Modulation and burst are switched off for the sweep and back on after it.
* The generator's amplitude, offset and impedance (Wave Gen) stay as you set them. The
  sweep only changes the waveform (to Sine) and the frequency.

## Use

1. **Wave Gen → Bode Range** (page 3, the last item) picks the frequencies: `100-100k` (the default),
   `10-10k`, `1k-1M` or `10-1M`. Each range has 10 points per decade.
2. **Wave Gen → Bode Plot** (page 2): `On`. The sweep starts in the background. The plot
   grows point by point. The second line of the plot says which point is being measured
   (`9/31  630.957 Hz ...`), and then its gain and phase.
3. When the sweep is done, the line turns green and gives the number of points and the
   file (`31 points, dsomod_bode_005.csv`). The plot stays until you turn the item off.
4. **Bode Plot**: `Off` takes the plot away. During a sweep, `Off` cancels it. The
   scope's settings are put back, and the plot goes away.

A press on an item with several choices opens its list: turn V0, push it to take one
([NATIVE_UI_INTEGRATION.md](NATIVE_UI_INTEGRATION.md#lists)). For
`Bode Plot` itself, Off or On, the first press selects it and the next one changes it.

While a side menu is open, it covers the right edge of the plot. That edge holds the
phase labels.

The plot fills the wave area, on a dark box over phoenix's traces; with a display theme, on
a rounded card in the theme's colours ([OWN_SCREENS.md](OWN_SCREENS.md#the-overlays-panels)).
The first line says what is plotted (`Bode CH2/CH1  100-100k Hz   gain dB   phase deg`).
The left axis (blue; with a theme, its CH2 colour) is the gain in dB; the right axis
(orange; with a theme, its Math colour) is the phase in degrees.
The vertical lines are decades (1k, 10k). Both axes share the 5 rows of the grid. The
gain step is 5, 10, 20, 40 or 80 dB, and the phase step 15, 30, 45, 90, 180 or 360°,
whichever is the smallest that holds all points.

## What the sweep does

**Before the first point**, it reads every setting it is going to change (table below).
Then it sets the scope up for the sweep: Run, Normal acquisition, 4000 points, both
channels on with offset 0, Auto trigger on a CH1 edge at the generator's offset, and the
generator on, sine.

**For each frequency f:**

1. The generator is set to f. The time base is the 1-2-5 step at which the screen
   (14 divisions) holds at least 3 periods.
2. It waits for two fresh records and reads one. If a channel is clipped, or its signal is
   less than 2 or more than 7 divisions high, its V/div is changed, and the next record is
   read. That happens up to 6 times. V/div stays between 2 mV × probe and 10 V × probe.
3. CH1's own frequency is measured from its crossings of its mean. A record is used only
   if that is within 5% of f. (At 50 points per decade the limit is 1.9%: less than half a
   step.) In the emulator, a record read right after a frequency change could still hold
   the old frequency.
4. The DFT of each channel at f, with a Hann window, gives amplitude and phase. The gain
   is 20 log₁₀(|CH2| / |CH1|), and the phase is the phase of CH2 minus the phase of CH1.
   The phase is unwrapped against the previous point, so a phase that goes past −180° goes
   on to −200° instead of jumping to +160°.

A frequency gives no point when CH1 has no signal on it, or when, after 6 records, CH1 is
still not at f. Frequencies that would need a time base slower than 50 ms/div (below about
4.3 Hz) are skipped: phoenix switches to scan mode at 100 ms/div. The ranges in the menu
start at 10 Hz.

**After the last point**, or after a cancel, every setting in the table is set back to
what it was.

| Setting | During the sweep |
|---|---|
| `:RUNning` | ON |
| `:ACQuire:TYPE`, `:ACQuire:POINts` | NORMal, 4000 |
| `:CHANnel1/2:DISPlay` | ON |
| `:CHANnel1/2:SCALe` | as the signal needs |
| `:CHANnel1/2:OFFSet` | 0 |
| `:TIMebase:SCALe` | as the frequency needs |
| `:TRIGger:SWEep`, `:TRIGger:EDGe:SOURce` | AUTO, CHANnel1 |
| `:TRIGger:EDGe:LEVel` | the generator's offset (`:DDS:OFFSet?`) |
| `:DDS:TYPE`, `:DDS:SWITch` | SINE, ON |
| `:DDS:FREQ` | each point's frequency |

The trigger level matters. In the emulator, with the level above the signal, phoenix gave
no record for 10 s and more at 20 and 50 ms/div. With the level on the signal, a record
came in 1 to 3 s.

Do not change the scope's settings during a sweep. The sweep sets them again at the next
point, and at the end it puts back what was there before it started.

If phoenix stops during a sweep (the dsomod menu or the logic analyzer screen is opened),
the sweep ends with an error, and the settings cannot be put back: phoenix is not there
to take them. The scope then keeps the sweep's last settings. This case was not tried.

## The file

With a USB stick in when the sweep starts, the points go to `dsomod_bode_001.csv`,
`dsomod_bode_002.csv` and so on, at the top of the stick. Without a stick, there is only
the plot.

```text
frequency (Hz),gain (dB),phase (deg),CH1 (Vpp),CH2 (Vpp)
100,-0.039,-5.71,1.498,1.491
158.489,-0.090,-9.01,1.497,1.482
```

`CH1 (Vpp)` and `CH2 (Vpp)` are twice the amplitude of the sine at f in each channel,
from the DFT. Harmonics and noise are not in them. Lines end in CR LF.

## Settings and console

`/etc/dsomod/bode.conf`: `RANGE` (0–3, what Bode Range shows), `PPD` (points per decade,
default 10).

```text
dsomod bode start     sweep in the background (what Bode Plot On does)
dsomod bode stop      cancel the sweep and wait until the settings are back, or take the plot away
dsomod bode status    off / sweeping / plot shown, the range, the points and the file
dsomod bode range N   0: 100 Hz-100 kHz  1: 10 Hz-10 kHz  2: 1 kHz-1 MHz  3: 10 Hz-1 MHz
dsomod bode run [-f F1] [-t F2] [-n PPD]
                      sweep in the foreground: F1 to F2 Hz (1 Hz to 25 MHz), 1 to 50
                      points per decade; each point is printed (tab-separated)
```

`/tmp/dsomod-bode.state` (`SHOWN`, `RUNNING`, `PID`, `POINTS`, `FILE`, `ERROR`) is what the
Bode Plot item shows. `/tmp/dsomod-bode.lock` keeps a second sweep from starting.

**Bode Plot Off does not wait.** The menu's command runs on phoenix's UI thread, and no
SCPI call gets through while it runs ([NATIVE_UI_INTEGRATION.md](NATIVE_UI_INTEGRATION.md#what-the-command-must-do)).
A sweep cannot put the settings back before the command has ended. So `Off` only tells
the sweep to stop and returns. The sweep then puts the settings back (about 3 s in the
emulator) and takes the plot away. `dsomod bode stop` on the console waits for it.

## Tested in the emulator

The emulator can put a first-order RC low-pass between the generator and CH2
(`DUT_FC=<Hz>`, see [emulator.md](emulator.md)). CH1 then sees the generator's sine and
CH2 the low-pass's output. With `DUT_FC=1000`, generator 1.5 Vpp:

| f (Hz) | gain measured (dB) | expected | phase measured (°) | expected |
|---|---|---|---|---|
| 10 | −0.004 | −0.000 | −0.57 | −0.57 |
| 100 | −0.039 | −0.043 | −5.71 | −5.71 |
| 631 | −1.435 | −1.455 | −32.26 | −32.25 |
| 1000 | −3.007 | −3.010 | −44.94 | −45.00 |
| 3981 | −12.248 | −12.266 | −75.89 | −75.90 |
| 10000 | −20.038 | −20.043 | −84.26 | −84.29 |
| 100000 | −40.006 | −40.000 | −89.46 | −89.43 |
| 1000000 | −60.061 | −60.000 | −89.92 | −89.94 |

At 1 MHz, CH2 had 1.5 mVpp at 2 mV/div.

These checks also passed in the emulator:

* the 100 Hz–100 kHz range from the menu: 31 points in 76 s;
* 10–100 Hz: 6 points in 31 s;
* Bode Range from the menu, and the item's default when there is no `bode.conf`;
* Bode Plot Off during a sweep: the menu command returned at once, the sweep stopped, and
  the settings came back;
* nine settings changed before a sweep (Stop, CH2 off, AVERage, 0.5 V/div, CH1 offset,
  1 ms/div, Normal trigger, square wave at 5 kHz) were all put back afterwards.

The emulator's channels are ideal, and its generator is exact. The emulator cannot tell:

* how long the real generator needs to settle after a frequency change;
* how far apart the real CH1 and CH2 are in delay and gain at high frequencies. Both add
  directly to the phase and the gain;
* how a real circuit's load changes the generator's output. That change is why CH1 has to
  see the circuit's input, and not the generator alone.
