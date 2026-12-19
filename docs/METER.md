# LCR meter and voltmeter

**Utility → Apps → LCR Meter** measures capacitors, coils and resistors with the scope's own signal generator and one
resistor whose value you know. **Utility → Apps → Voltmeter** shows DC and AC voltages on both channels. Both take the
whole screen, look and work like a bench instrument, and have their own calibration.

Status (2026-12-20, version 0.13.0): tested in the emulator, on a PC and, for one evening, on one real DSO2D15. There the two channels were calibrated
and a 100 nF capacitor and a coil of about 24 µH measured ([what came out](#how-it-was-tested)). The accuracy table below comes
from the emulator, whose channels and generator were given errors on purpose.

The LCR meter needs the signal generator, so it is for the D models (DSO2D10, DSO2D15). The voltmeter works on all models.

Contents:

* [What you need](#what-you-need)
* [LCR meter](#lcr-meter): [the wiring](#the-wiring), [a first measurement](#a-first-measurement),
  [which resistor and frequency](#which-resistor-and-which-frequency), [the menu](#the-menu), [the readings](#the-readings)
* [Voltmeter](#voltmeter)
* [Calibration](#calibration): [channels](#channels), [resistors](#resistors), [open and short](#open-and-short),
  [zero](#zero), [gain](#gain)
* [How accurate it is](#how-accurate-it-is)
* [Messages](#messages)
* [Saving and the console](#saving-and-the-console)
* [How it works](#how-it-works), [How it was tested](#how-it-was-tested)

## What you need

| For | What |
|---|---|
| LCR meter | Three BNC cables with clips (one on **Gen Out**, one each on CH1 and CH2). Plain cables are better than 10X probes for most parts |
| | One resistor, better all four: **47 Ω, 1 kΩ, 10 kΩ, 100 kΩ**. Metal film, 1 % or better |
| | A multimeter, to measure those resistors once |
| Voltmeter | A probe or a cable on each channel you use. For the gain calibration a multimeter |

A metre of cable has about 100 pF. The meter measures that and takes it out ([Open](#open-and-short)), so cables do for small
capacitors too. 10X probes load the circuit less, but leave only a tenth of the signal; use them for voltages above 40 V. 1X probes are only
good up to about 6 MHz.

> **Before you connect anything**
>
> * Opening the LCR meter **switches Gen Out on** (2 Vpp at 1 kHz, or what you used last). Take Gen Out off any circuit that must not
>   get a signal. Closing the meter puts the generator back as it was. The voltmeter leaves the generator alone, except
>   for its Gain calibration.
> * **Discharge capacitors first.** A charged capacitor can damage Gen Out and the inputs.
> * Measure parts on their own, not in a powered circuit.
> * All BNC shields of the scope are connected to each other and to mains earth. Never clip a ground lead to a point that is
>   not at earth potential.
> * Never measure mains voltage with a plain cable or a 1X probe. Hantek allows 300 Vrms only with a 10X probe.

## LCR meter

### The wiring

The sine from Gen Out goes through the known resistor and the part, one after the other. CH1 sees the
generator's side, CH2 the point between the two.

```text
 Part: To GND (for most parts)                 Part: At CH1 (for large values)

 Gen Out ──┬──[ resistor ]──┬──[ part ]──┐     Gen Out ──┬──[ part ]──┬──[ resistor ]──┐
           │                │            │               │            │                │
          CH1              CH2          GND             CH1          CH2              GND
```

All grounds (the shields of the three cables) go to the same point, marked GND. The picture at the lower left of the screen shows the
wiring that the meter expects now.

### A first measurement

A 100 nF capacitor, as an example:

1. Build the circuit on the left with the 1 kΩ resistor and the capacitor.
2. Press **Utility**, then **Apps**, then **LCR Meter**. phoenix's screen goes away and the LCR meter comes up.
3. Check the first menu page: **Measure** `Auto`, **Frequency** `1 kHz`, **Resistor** `1 kΩ`, **Part** `To GND`.
   To change one, press its key: a list opens. Turn **V0** to the value and push it, or press the key again for the next value.
4. The large figure is the part's value: `Cp 99.87 nF`. Below it are the loss factor D and the ESR.
5. Press **MENU** to close the meter. The scope is as it was before.

The number at the upper right, `± 1.4 %`, is the meter's own estimate of how far off the value can be. Until you
[calibrate](#calibration) it is larger.

### Which resistor and which frequency

The reading is best when the part's impedance is about as large as the resistor. The meter says so when another resistor fits better
(`For a closer reading use the 10 kΩ resistor (and set Resistor)`). Change the resistor in the circuit **and** in the menu.

| Part | Frequency | Resistor | Part |
|---|---|---|---|
| C 5 pF – 200 pF | 100 kHz | 10 kΩ | **At CH1** |
| C 200 pF – 2 nF | 100 kHz | 1 kΩ | To GND |
| C 2 nF – 50 nF | 10 kHz | 1 kΩ | To GND |
| C 50 nF – 2 µF | 1 kHz | 1 kΩ | To GND |
| C above 2 µF, electrolytic | 120 Hz | 47 Ω | To GND |
| L 200 nH – 1 µH, after [Short](#open-and-short) | 1 MHz, Level 7 Vpp | 1 kΩ or 47 Ω | To GND |
| L 1 µH – 10 µH, after Short | 1 MHz | 1 kΩ or 47 Ω | To GND |
| L 10 µH – 500 µH | 100 kHz | 1 kΩ or 47 Ω | To GND |
| L 500 µH – 10 mH | 10 kHz | 1 kΩ | To GND |
| L 10 mH – 100 mH | 1 kHz | 1 kΩ | To GND |
| L above 100 mH | 100 Hz | 1 kΩ or 10 kΩ | To GND |
| R 1 Ω – 5 kΩ | 1 kHz | 47 Ω or 1 kΩ | To GND |
| R 5 kΩ – 20 kΩ | 1 kHz | 10 kΩ | To GND |
| R 20 kΩ – 500 kΩ | 1 kHz | 10 kΩ | **At CH1** |
| R above 500 kΩ | 1 kHz | 100 kΩ | **At CH1** |

One 1 kΩ resistor is enough for coils of every size, most capacitors and resistors up to some 10 kΩ. A 1 % metal film resistor of any wattage
does: it gets 6 mW at most (30 mW with 47 Ω). A wire-wound one or a potentiometer does not: the first is a coil itself, the second does not stay
where it was set.

The meter's estimate for a coil with 1 kΩ, Open, Short and the resistor's value typed in: 11 % at 100 nH, 5 % at 220 nH, 1.5 % at 1 µH, about 1 % above 5 µH.
That is arithmetic, not a measurement.

`To GND` is for parts that are smaller than the resistor or up to a few times larger. `At CH1` is for parts larger than the resistor, up
to about a hundred times.

### The menu

| Page | Key | Values | |
|---|---|---|---|
| 1 | Measure | Auto, C, L, R, Z | Auto looks at the phase: capacitor, coil or resistor |
| | Frequency | 100 Hz, 120 Hz, 1 kHz, 10 kHz, 100 kHz, 1 MHz | |
| | Level | 0.2, 0.5, 1, 2, 5, 7 Vpp | what Gen Out gives without a load (it has 50 Ω inside) |
| | Resistor | 47 Ω, 1 kΩ, 10 kΩ, 100 kΩ | the one in the circuit |
| | Part | To GND, At CH1 | which of the two pictures above |
| 2 | Circuit | Auto, Series, Parallel | whether the loss counts as a resistor in series with the part or across it. Auto: coils in series; capacitors in series below 1 kΩ, parallel above |
| | Speed | Fast, Medium, Slow | a reading is made from 1, 4 or 16 records. Slow is the steadiest |
| | Relative | Off, On | shows the difference from the reading at the moment it was switched on, and that in percent: good for sorting parts |
| | Probes | 1X, 10X, 100X, 1000X | the switch on both probes; a plain cable is 1X. When the meter opens it takes the setting of the CH1 and CH2 menus |
| | Save to USB | | appends the reading to `dsomod_meter.csv` on the USB stick |
| 3 | Calibrate | | [its own page](#calibration) |
| | Voltmeter | | switches to the voltmeter |
| | Close | | closes the meter |

Other keys, in both meters: **PAGE** (the key below the soft keys) next page, **RUN/STOP** holds the reading (`HOLD` at the top) and lets it go on,
**V0 push** Relative on and off, **MEASURE** switches between LCR meter and voltmeter, **SAVE** saves to the stick,
**MENU** closes.

### The readings

* **Large:** Cp or Cs (capacitance), Lp or Ls (inductance), Rp or Rs (resistance) or Z. `p` is parallel, `s` is series.
* **D** (loss factor) for capacitors, **Q** (quality) for coils: how close to ideal the part is. **ESR**: the loss as a resistance in
  series with the part.
* A sign in front means a limit: `D <0.0094` says the loss is smaller than this setup can tell from none. A good film
  capacitor always looks like this.
* The small row: the size of the impedance |Z|, its phase, its real part Rs and imaginary part Xs, and the rms voltage across and
  current through the part.

## Voltmeter

**Utility → Apps → Voltmeter.** Each channel has its own large figure, a bar, the other values and the minimum, maximum and mean
since the last reset.

| Page | Key | Values | |
|---|---|---|---|
| 1 | CH1, CH2 | DC, AC, DC+AC, Off | DC: the mean. AC: the true rms without the DC part. DC+AC: the rms of both together |
| | Range | Auto, 2 mV/div … 10 V/div | Auto finds the V/div for each channel |
| | Relative | Off, On | the difference from the voltage at that moment |
| | Reset Min/Max | | |
| 2 | CH1 Probe, CH2 Probe | 1X, 10X, 100X, 1000X | as the switch on the probe |
| | Speed | Fast, Medium, Slow | |
| | Save to USB | | |
| | Calibrate | | [its own page](#calibration) |
| 3 | LCR Meter | | D models only |
| | Close | | |

`CH1 − CH2` at the lower left is shown when both channels show the same kind of value (both DC, for example).

**OL** means the voltage is too high for the largest range (about ±40 V with a cable). Take it off, or use a 10X probe.

The inputs are always DC coupled in the voltmeter, so a channel can show a small AC voltage on a large DC one, but not as finely:
1 mV of ripple on 5 V is below what the scope's 8 bits can tell. Use phoenix's AC coupling for that.

## Calibration

It makes the meter better at what the scope leaves open: CH1 and CH2 differ by a few percent and by some hundred picoseconds, and
cables have capacitance and inductance. The meter measures that once, keeps it and takes it out of every reading.

**LCR Meter → page 3 → Calibrate**, or **Voltmeter → page 2 → Calibrate**. The page lists seven steps and shows which are done. Each one
opens a picture of the wiring and numbered instructions. **V0 push** or the first key starts and then saves, **MENU** or the last
key cancels; nothing changes until you save.

| Step | For | How long | When again |
|---|---|---|---|
| [Channels](#channels) | LCR meter, most important | one to two minutes | other cables or probes; the scope's own calibration was run |
| [Resistors](#resistors) | LCR meter | as long as you type | other resistors |
| [Open, Short](#open-and-short) | LCR meter, small and large values | 20 s each | other cables, another place for the part; for each resistor |
| [Zero](#zero) | voltmeter | half a minute | now and then; let the scope warm up for half an hour |
| [CH1 Gain, CH2 Gain](#gain) | voltmeter | a minute | once a year, or after the scope's own calibration |

The calibration of 1X and of 10X probes is kept apart. The page's title says `Calibrate with Probes 10X`, and changing Probes
brings back the one that was made for it. Resistors and Zero are the same for both.

It is the meter's own (`/etc/dsomod/meter.cal`). Hantek's calibration of the channels and the generator is neither changed
nor used up by it, and phoenix's normal screen does not profit from it.

### Channels

1. Take the resistor and the part away.
2. Put **CH1 and CH2 both on Gen Out**, with the cables you are going to measure with. A BNC T-piece is best; three clips on one wire do.
3. Press **Channels**, then **Start**.
4. The generator goes through nine V/div settings and six frequencies. The result is a table: how much more or less CH2 shows than CH1 at
   each V/div, and how many picoseconds later.
5. Press **Save**.

With 10X probes the generator's 7 Vpp are too small for the three largest V/div settings. They are then worked out from the 1X
calibration, if there is one, or marked `taken as 2 V`.

Save makes Open and Short `not done`: they were worked out with the old numbers.

### Resistors

The reading can be only as right as the resistor. Measure each one with a multimeter, then:

1. Press **Resistors**. The resistor that is set now comes first, with its value.
2. Turn **V0** to change the marked digit. **← Digit** and **Digit →** move the mark.
3. **Save**. Then **Next Resistor** for the next one, or **Back**.

Saving a resistor makes its Open and Short `not done`. Do them after this step.

### Open and Short

Open measures what is there without a part (the cables' capacitance, the scope's input), Short what the leads
have (resistance, inductance). They hold for the resistor and the wiring (`To GND`, `At CH1`) that are set.

1. Build the circuit with the resistor, with everything in its place but **without the part**. Press **Open**, **Start**, **Save**.
2. Connect the two leads for the part **to each other**. Press **Short**, **Start**, **Save**.

Do Open first. For `At CH1` the meter also wants one Open with the part `To GND` (with any resistor): it tells what CH2's input and cable
take. The steps on the screen say so when it is missing.

Without Open, `To GND`, a 100 pF capacitor shows about 200 pF: CH2's cable is measured with it. From 10 nF up that is 1 % or less.

### Zero

1. Take CH1 and CH2 off every circuit. Clip each tip to its own ground clip.
2. Press **Zero**, **Start**, **Save**.

### Gain

1. Do Channels and Zero first.
2. Press **CH1 Gain**. The generator gives a steady **3 V DC**. Put CH1 and a multimeter on Gen Out. (C models: use a
   battery or a supply with a steady voltage between 0.1 V and 40 V.)
3. Press **Start**. The screen shows what CH1 reads and asks what the multimeter shows. Set it with V0 and the Digit keys, then press
   **Go On**.
4. The generator goes from −3 V to 3 V in steps of 1 V at the V/div settings that fit. The other settings follow from the comparison of the
   channels. Press **Save**.
5. The same for **CH2 Gain**.

**Clear All** on the second page deletes everything above.

## How accurate it is

Expect about **1 to 1.5 %** for ordinary parts after Channels, Resistors, Open and Short, and **4 to 8 %** without any calibration. A bench LCR
meter is better (0.05 to 0.3 %); a component tester is about the same. The limits are the scope's 8 bits and how straight its
converter is, not the arithmetic.

In the emulator, calibrated, with 100 pF of cable on each channel, channels that are wrong by up to 4 % and a bent converter.
"Estimated" is what the screen shows at the upper right:

| Part | Frequency | Resistor, Part | Off by | Estimated |
|---|---|---|---|---|
| 4.7 pF | 100 kHz | 10 kΩ, At CH1 | −0.6 % | 7 % |
| 10 pF | 100 kHz | 10 kΩ, At CH1 | −1.2 % | 3.7 % |
| 100 pF | 100 kHz | 10 kΩ, At CH1 | −1.3 % | 1.9 % |
| 1 nF | 100 kHz | 1 kΩ, To GND | −0.4 % | 1.4 % |
| 10 nF | 10 kHz | 1 kΩ, To GND | −0.4 % | 1.4 % |
| 100 nF | 1 kHz | 1 kΩ, To GND | −0.4 % | 1.4 % |
| 1 µF | 1 kHz | 1 kΩ, To GND | +0.7 % | 1.4 % |
| 10 µF | 120 Hz | 47 Ω, To GND | −0.1 % | 1.8 % |
| 100 µF | 120 Hz | 47 Ω, To GND | +0.1 % | 1.4 % |
| 1000 µF | 120 Hz | 47 Ω, To GND | +0.2 % | 1.4 % |
| 1 µH | 1 MHz | 47 Ω, To GND | −0.5 % | 1.9 % |
| 10 µH | 1 MHz | 47 Ω, To GND | +0.2 % | 1.5 % |
| 100 µH | 100 kHz | 47 Ω, To GND | +0.2 % | 1.3 % |
| 1 mH | 10 kHz | 47 Ω, To GND | +0.3 % | 1.3 % |
| 10 mH | 10 kHz | 1 kΩ, To GND | −0.4 % | 1.5 % |
| 100 mH | 1 kHz | 1 kΩ, To GND | −0.4 % | 1.5 % |
| 1 Ω | 1 kHz | 47 Ω, To GND | +0.2 % | 1.4 % |
| 10 Ω | 1 kHz | 47 Ω, To GND | +0.8 % | 1.5 % |
| 100 Ω | 1 kHz | 1 kΩ, To GND | +0.2 % | 1.4 % |
| 1 kΩ | 1 kHz | 1 kΩ, To GND | −0.7 % | 2.1 % |
| 4.7 kΩ | 1 kHz | 10 kΩ, To GND | −1.0 % | 1.7 % |
| 47 kΩ | 1 kHz | 10 kΩ, At CH1 | +1.0 % | 1.5 % |
| 470 kΩ | 1 kHz | 10 kΩ, At CH1 | +0.2 % | 1.4 % |
| 1 MΩ | 1 kHz | 100 kΩ, At CH1 | +0.5 % | 1.4 % |
| 10 MΩ | 1 kHz | 100 kΩ, At CH1 | +0.8 % | 2.4 % |

With a resistor that fits badly the error grows, and the estimate with it: 47 kΩ with 1 kΩ To GND was 4 to 5 % off (estimated 24 %). Small
capacitors are better with 10 kΩ At CH1 than with 100 kΩ: 10 pF was 1.2 % off with the first and 4.4 % with the second.

The voltmeter, calibrated, both channels, true values from the emulated generator:

| On both channels | DC | AC | Frequency |
|---|---|---|---|
| 3.010 V DC | −0.3 %, −0.2 % | 0 | |
| 61.4 mV DC | −0.4 %, −0.3 % | 0 | |
| 50 Hz, 5 Vpp on 1 V DC | −0.4 %, −0.3 % | +0.1 %, +0.2 % | 50.0 Hz |
| 10 Hz, 3 Vpp on 1 V DC | 0.0 %, +0.2 % | −0.2 %, +0.1 % | 10.0 Hz |
| 7 kHz, 1 Vpp | within 0.4 mV | +0.1 %, +0.2 % | 7.00 kHz |
| 25 kHz, 1 Vpp on −1 V DC | +0.2 %, +0.2 % | −1.3 %, −1.4 % | 25.0 kHz |
| 100 kHz, 1 Vpp on 0.5 V DC | +0.7 %, +1.0 % | +0.1 %, +0.5 % | 100 kHz |
| 1 MHz, 2 Vpp | within 1 mV | +0.3 %, +0.4 % | 1.00 MHz |
| 1 MHz, 0.2 Vpp on 1 V DC | +0.1 %, +0.4 % | −2.1 %, −1.8 % | 1.00 MHz, CH2 once 500 kHz |
| 15 MHz, 2 Vpp | within 1 mV | +0.8 % | 15.0 MHz |

The first figure is CH1, the second CH2. The last line is without cables: with 100 pF on each channel the generator's 50 Ω really leave a
third less at 15 MHz, and the voltmeter shows that.

Not calibrated, the voltmeter is as good as the scope: Hantek gives 3 % and a tenth of a division.

What it cannot do:

* tell an ESR below about 1 % of the part's impedance. For the ESR of an electrolytic use 10 kHz or 100 kHz and 47 Ω.
* measure below about 3 pF, above about 10 MΩ or below about 0.1 Ω with any certainty.
* put a DC voltage on a capacitor. Ceramic capacitors lose capacitance with it.
* measure a coil's inductance at its working current.

## Messages

| On the screen | What to do |
|---|---|
| No signal on CH1: Gen Out goes to CH1 and to the resistor | Check the cable from Gen Out and CH1's clip |
| Too much signal on a channel: lower Level | Level, or the Probe setting does not match the probe |
| No part between the leads, or far more than 1 kΩ can measure | The part is not connected, or its impedance is much larger than the resistor: take a larger resistor, a higher frequency or `At CH1` |
| For a closer reading set Frequency to 100 kHz | The part is read much better there. Typical for a small coil at 1 kHz: what is seen is the resistance of its wire, and the error shown beside the inductance is large |
| For a closer reading use the 10 kΩ resistor (and set Resistor) | The reading is right within the error shown, another resistor gives a better one |
| Not calibrated: Calibrate on page 3 finds how CH1 and CH2 differ | [Channels](#channels) |
| Not calibrated with Probes 10X: Calibrate on page 3 | Channels was done with the other Probe setting |
| Do Open once with Part To GND: it measures CH2's input and cable | Needed for `At CH1`, see [Open and Short](#open-and-short) |
| Calibrate > Open and Short take the leads out of the reading | Matters below 10 nF and below 10 Ω |
| Far less than 100 kΩ can measure: use a smaller resistor (and set Resistor) | The part is nearly a short for this resistor |
| Check the wiring: CH1 and CH2 are swapped, or get another signal | The reading would be a part that gives power back, and no part does. CH1 goes to Gen Out, CH2 to where the resistor and the part meet; nothing else is connected to the two |
| CH1 and CH2 are swapped: CH1 goes to Gen Out, CH2 to the part | The same, found during Open. Exchange the two, then Again |
| As small as the leads: do Calibrate > Short (page 3), then measure again | The signal is good enough, but nobody knows how much of it is the leads. Typical for coils below 1 µH, at 1 MHz with Level 7 Vpp |
| No samples from the scope | phoenix does not deliver records. If it stays, close the meter and open it again |
| CH2 reads 10 % of CH1: are both on Gen Out, with equal probes? | One channel is not connected, or one probe is at 10X and the other at 1X |
| CH1 and CH2 need the same Probe setting | Probes on page 2 sets both |
| There is a part between the leads: take it out | Open was started with a part in the circuit |
| That is no short: connect the two leads to each other | Short was started without the leads connected |
| Less than this resistor can tell: taken as none | Not an error: the leads are so good that this resistor cannot see them |
| CH1: too high. Disconnect it, or use a 10X probe | More than the largest range |
| Save: no USB stick | Put a FAT32 stick in |
| The meter stopped with an error; the settings are back | The program died. The scope is as before; please report it |

Without a message: **a capacitor is shown as a coil, or a coil as a capacitor**. `Part` does not match the wiring. `To GND`: the
resistor is at Gen Out and the part at ground. `At CH1`: the part is at Gen Out and the resistor at ground.

## Saving and the console

**Save to USB** or the SAVE key appends one line to `dsomod_meter.csv` in the root of the stick: time, what was set, the value and everything on
the screen.

From SSH or the USB console:

```sh
dsomod meter lcr              # open the LCR meter (or: volt)
dsomod meter set freq 10k     # a setting, as in the menus
dsomod meter set              # ... the names: measure, freq, level, resistor, part, circuit, speed,
                              #     relative, probes, probe1, probe2, ch1, ch2, range, mode
dsomod meter status           # the last reading as KEY=VALUE
dsomod meter off              # close it
```

A wrong value prints the ones that are possible (`Meter: freq can be 100 Hz, 120 Hz, 1 kHz, ...`).

## How it works

Code: [`meter.c`](../workspace/custom_fw/src/dsomod/meter.c) (the job: settings, records, keys, calibration),
[`mcalc.c`](../workspace/custom_fw/src/dsomod/mcalc.c) (the arithmetic, no hardware),
[`meter_ui.c`](../workspace/custom_fw/src/dsomod/meter_ui.c) (the screens),
`mfonts.h` (the large figures; [FONTS.md](FONTS.md)).

**phoenix goes on as the driver.** The meter sets channels and generator with phoenix's own SCPI commands and gets the records from the hook
that feeds the spectrum analyzer. While the meter is open nothing of phoenix reaches the LCD and no key reaches phoenix
([PHOENIX_HOOKS.md](PHOENIX_HOOKS.md#a-full-screen-of-dsomods-own)). Opening it closes every other measuring screen of dsomod (Spectrum, Bode
Plot, Curve Tracer, Segments, Harmonics), and opening one of those closes the meter.

**The settings.** Every setting is read first, written to `/tmp/dsomod-meter.saved` and put back at the end. A second process waits for the job: if
the job dies, this one puts them back. phoenix stores its settings in flash on its own now and then; while the meter is open, the hook gives it
the user's settings to store, not the meter's.

**Is this record new?** Every record carries the time at which the FPGA was started for it. After a change of a setting, records
that were started less than 60 ms after it (200 ms after a change of the coupling) are dropped. That is faster and safer than counting records.

**Impedance.** Each record has 4064 samples of both channels at the same moments. A Hann-weighted DFT over whole periods gives
the two sines. From their ratio r = V2 / V1 and the resistor R:

* To GND: the part's admittance is (1 − r) / (r R), less that of Open; then less the impedance of Short.
* At CH1: the part's current flows through R and CH2's input together, so CH2's input and cable (from the Open to GND, less the
  part's own leads, which the Open at CH1 knows) are put beside R first.

An error e of r moves what is between the leads by e / |1 − r|. That is why a resistor near the part's impedance is best. Where the cable has
more capacitance than the part, the part gets all of that error. The estimate on the screen is made of this, with the noise of
the reading, the resistor's tolerance and what Open and Short leave.

The figure beside the reading is the error of what is shown. Z is known to a few percent, but where a coil's wire has ten times the ohms of its
inductance, the inductance is known ten times worse. From the part just read the meter also works out its error at the other frequencies, and names
the best one if it is clearly better.

**Swapped channels.** A part takes power and never gives any, so its resistance cannot be below 0. With CH1 and CH2 swapped, r is 1 / r
and the part reads −(Z + R): below 0 by at least R. A reading that is below 0 by more than its error is not shown. In the PC test that finds swapped
channels in 85 to 88 % of the cases with a part between a tenth and ten times the resistor, and never takes a right wiring for a wrong one.

**The channels against each other.** Both see the same signal at nine V/div settings and six frequencies. That gives the ratio at equal V/div
exactly. For different V/div the generator is the ruler: its converter is far straighter than the scope's. Its amplitude goes into the FPGA as
a whole number of steps, with the fraction cut off, so the meter asks for voltages that lie in the middle of a step
([GENCAL.md](GENCAL.md)). Below 30 steps of amplitude it adds DC offsets of a quarter step and averages, because a small sine on a 12-bit
converter is not quite a sine. In the PC test this makes the worst pair of different V/div settings go from 3.8 % to 0.8 %.

**Voltmeter.** The mean and the rms come from records at 10 ms/div, 25 kSa/s. A wave whose frequency is a multiple of the sample rate would look like DC there
(100 kHz and 1 MHz are), so a new reading that looks like DC is checked at 10 µs/div, and the time base is chosen so that neither the
frequency nor its double stands still. The frequency comes from the FPGA's counter; the digits of a slow wave come from the samples
([MEASUREMENTS.md](MEASUREMENTS.md)).

**The rhythm.** With phoenix's own rhythm (Display → Refresh → Stock) a covered screen leaves its drawing thread asleep with its lock held, and a setting
could take seconds. While the meter is open the rhythm is the one of Smooth, whatever is chosen ([PERFORMANCE.md](PERFORMANCE.md)).

**The flash.** Writing a file there can take seconds. The meter writes its settings after the scope's settings are back, and the calibration and the
CSV line in a process of their own, so the screen goes on.

**Load.** With the meter open in the emulator: about 30 % of the CPU and 3.5 MB of memory.

## How it was tested

* **On a PC** (`make test-meter`): the arithmetic, 261 checks on made-up circuits, with noise, 8 bits and channels that differ; the calibration
  file, whole and damaged; every screen in every theme as a picture.
* **In the emulator**, phoenix 20250418. QEMU's FPGA model got two properties ([emulator.md](emulator.md)): `lcr` puts the circuit above, with any
  R, L and C and with cables, between the generator and the channels, and `chan-err` gives each channel its own gain error at each V/div, an offset, a
  delay, a limited bandwidth and a bent converter, and the generator its 12 bits. Calibrated and measured with the keys and the screens
  like on the scope. The tables above are from there.
* All ways of closing it (MENU, Close, `dsomod meter off`, the job killed with `kill -9`): every setting of the scope equal before and
  after, the trigger levels of both channels too.
* The scope restarted right after closing the meter: the settings were the user's.
* Spectrum, Bode Plot, Harmonics and Segments opened from the meter and the other way round.
* A C model (the emulator told so): no LCR Meter in Apps, `dsomod meter lcr` refuses, the voltmeter and its calibration work.
* Wrong wiring: another signal on the inputs, and an Open that reads as with swapped channels.
* 10X probes: their own calibration, and the 1X one back after the change.

**On a real scope** (a DSO2D15, 2026-12-19), with nothing connected: both meters open, find their range, read the noise of the open inputs and say that
there is no signal from the generator; every setting is equal before and after. With Display → Refresh on Stock and phoenix's probes
at 10X the first version got no samples and needed 17 s to open and 9 s to close. Now a reading comes after 4 s (LCR) to 7 s (voltmeter, noise on the
input), and closing takes 1 s.

**Channels on that scope**, with two 10X probes on the generator's cable (2026-12-19): CH2 reads 0.9 to 2.1 % less than CH1, depending on the V/div, and
its signal comes 0.33 to 0.40 ns later. Two runs one after the other agree within 0.25 % and 0.04° at every V/div and frequency, most of them within
0.1 %. The first run stopped with `A channel is overdriven` at 20 mV/div, because short spikes from outside went off the screen; the sine's peak is now what
1/64 of the samples reach, and the noisy steps take more records. Gen Out gives 7.04 V when set to its maximum, 7 Vpp (measured with the same scope).

**The first part on that scope** (2026-12-19): a 100 nF capacitor, 1 kΩ, 10X probes, after Channels and Open (17.3 pF, the probe). It read 102.6 nF
± 1.9 % at 1 kHz, single readings within 0.1 % of that; a handheld LCR meter (FNIRSI ST2) had shown about 102 nF. At 100 Hz it read 103.3 nF, at 10 kHz
100.7 nF, at 100 kHz 99.8 nF. At 1 MHz the leads, without Short, were more than the part.

**Two coils there**, the same evening, without Short: a small one that a handheld LCR meter showed as about 24.4 µH read 25.4 µH ± 2.3 % at 100 kHz and
22.5 µH ± 2.0 % at 1 MHz, with 2.2 Ω of wire. At 1 kHz the meter first claimed 33.6 µH ± 4.8 %: that was the error of Z, which is nearly all wire there. It now
shows about ± 50 % and names the frequency to take. A 220 nH coil gave a clear signal at 1 MHz, but no value without Short.

Not done: more parts, a known voltage, or the other steps of the calibration on a real scope. The generator's real distortion, the probes and the noise on real cables are not in the
numbers above.
