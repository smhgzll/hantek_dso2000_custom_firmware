# LCR meter, impedance graph, part tester and voltmeter

Four instruments in **Utility → Apps**. Each takes the whole screen and works like a bench instrument.

| In Apps | What it does | Needs |
|---|---|---|
| **LCR Meter** | One value of one part, as closely as this scope can: a capacitor, coil or resistor at one frequency | Gen Out, a known resistor |
| **Impedance** | The same part over a range of frequencies, as a graph: resonances of coils, capacitors, crystals, filters | Gen Out, a known resistor |
| **Part Tester** | Says what is between the leads: resistor, capacitor, coil, diode, LED, zener. Finds the pins and the gain of a transistor | Gen Out, a 1 kΩ resistor |
| **Voltmeter** | DC and AC voltages on both channels | probes |

The first three use **the same circuit and the same calibration**. Build it once, and **MEASURE** takes you from one to the next.

Status (2026-12-20, version 0.14.0):

* The **LCR meter** and the **voltmeter** were tested in the emulator, on a PC and, for one evening, on one real DSO2D15. There the two channels were
  calibrated and a 100 nF capacitor and a coil of about 24 µH measured ([what came out](#how-it-was-tested)).
* The **impedance graph** and the **part tester** are new in 0.14.0 and have run **only in the emulator and on a PC so far, not on a real scope**.
* The accuracy table below comes from the emulator, whose channels and generator were given errors on purpose.

All but the voltmeter need the signal generator, so they are for the D models (DSO2D10, DSO2D15). The voltmeter works on all models.

Contents:

* [What you need](#what-you-need)
* [LCR meter](#lcr-meter): [the wiring](#the-wiring), [a first measurement](#a-first-measurement),
  [which resistor and frequency](#which-resistor-and-which-frequency), [the menu](#the-menu), [the readings](#the-readings)
* [Impedance graph](#impedance-graph): [a first graph](#a-first-graph), [reading it](#reading-it), [its menu](#its-menu),
  [how long it takes](#how-long-it-takes)
* [Part tester](#part-tester): [two leads](#parts-with-two-leads), [transistors](#transistors), [what it cannot tell](#what-it-cannot-tell)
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
| LCR meter, Impedance, Part Tester | Three BNC cables with clips (one on **Gen Out**, one each on CH1 and CH2). Plain cables are better than 10X probes for most parts |
| | One resistor of **1 kΩ**. Better all four: **47 Ω, 1 kΩ, 10 kΩ, 100 kΩ**. Metal film, 1 % or better |
| | For the gain of transistors: one more resistor of **100 kΩ** |
| | A multimeter, to measure those resistors once |
| Voltmeter | A probe or a cable on each channel you use. For the gain calibration a multimeter |

A metre of cable has about 100 pF. The meter measures that and takes it out ([Open](#open-and-short)), so cables do for small
capacitors too. 10X probes load the circuit less, but leave only a tenth of the signal; use them for voltages above 40 V. 1X probes are only
good up to about 6 MHz.

> **Before you connect anything**
>
> * Opening the LCR meter, Impedance or Part Tester **switches Gen Out on** (2 Vpp at 1 kHz, or what you used last; the part tester takes 7 Vpp). Take Gen Out off any circuit that must not
>   get a signal. Closing the meter puts the generator back as it was. The voltmeter leaves the generator alone, except
>   for its Gain calibration.
> * **Discharge capacitors first**, above all electrolytics: hold a resistor of some 100 Ω across the leads for a few seconds. A charged
>   capacitor can damage Gen Out and the inputs.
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
| | Impedance, Part Tester, Voltmeter | | switches to that one |
| | Close | | closes the meter |

Other keys, in all four: **PAGE** (the key below the soft keys) next page, **RUN/STOP** holds the reading (`HOLD` at the top) and lets it go on,
**MEASURE** goes to the next one (LCR Meter, Impedance, Part Tester, Voltmeter, and round again), **SAVE** saves to the stick,
**MENU** closes. In the LCR meter and the voltmeter a push of **V0** switches Relative on and off.

### With a mouse

Since 0.14.0 a [USB mouse](USB_INPUT.md#mouse) has a pointer in all four screens.

| Click | Does |
|---|---|
| a soft key, an entry of its list, the page number | the same as the key. Beside an open list: closes it |
| LCR meter: a box with a setting, the large reading | opens the list of that setting (the reading: Measure) |
| voltmeter: a channel's reading | opens the list of that channel |
| Calibrate: a line | opens that step |
| in a step of Calibrate: the line at the bottom | `V0 push` or `MENU`, the half that was clicked |
| impedance graph | the cursor goes to that frequency; with the button held it follows the pointer. Twice: the whole range |
| a resonance under the graph | the cursor goes to it |
| part tester, transistor: anywhere on the page | V0 push: the next step |
| the right button | MENU |

The wheel turns the V0 knob. Over a soft key or a box it opens the list and goes through it; over the impedance graph it zooms by three, and the frequency under the pointer stays where it is.

### The readings

* **Large:** Cp or Cs (capacitance), Lp or Ls (inductance), Rp or Rs (resistance) or Z. `p` is parallel, `s` is series.
* **D** (loss factor) for capacitors, **Q** (quality) for coils: how close to ideal the part is. **ESR**: the loss as a resistance in
  series with the part.
* A sign in front means a limit: `D <0.0094` says the loss is smaller than this setup can tell from none. A good film
  capacitor always looks like this.
* The small row: the size of the impedance |Z|, its phase, its real part Rs and imaginary part Xs, and the rms voltage across and
  current through the part.

## Impedance graph

**Utility → Apps → Impedance.** The generator goes through a range of frequencies, and the graph shows what the part is at each of them. An LCR
meter tells one point of this curve. The curve tells what the part really is: where a capacitor turns into a coil, where a
coil stops being one, which frequency a crystal or a resonant circuit has.

The circuit is the [LCR meter's](#the-wiring), with the same choice of resistor and place.

### A first graph

A 100 nF capacitor with ordinary leads, as an example:

1. Build the circuit `To GND` with 1 kΩ and the capacitor, as for the LCR meter.
2. Press **Utility**, **Apps**, **Impedance**. The measurement starts by itself, from 100 Hz to 1 MHz.
   Press **To** and turn **V0** to `10 MHz`: it starts again with the new range.
3. The lower right tells how far it is: `Measuring 100 Hz to 10 MHz: 12 of 49`. The first points are spread over the whole range, the later ones fill the
   gaps, so the shape is there early. At the end `DONE` appears at the top. The curve of |Z| (yellow in the stock theme, left scale) falls with the frequency, as a capacitor's does, turns at the bottom and rises
   again. The other one (Phase, right scale) goes from −90° to +90° there.
4. The lowest point is the resonance of the capacitor with its own leads. The card at the lower left lists it:
   `Series 1.452 MHz 85.3 mΩ Q 14`. Above this frequency the capacitor is a coil.
5. Turn **V0** to move the cursor, from point to point. Turned quickly it goes three points a step. **Push V0** to jump to the next resonance.
6. Press **Zoom In** to measure a third of the range around the cursor again, with the same number of points. **Zoom Out** goes back.
7. **MENU** closes it. The scope is as it was before.

### Reading it

* The row of small boxes belongs to the cursor: its frequency, |Z|, the phase, the real part R, the imaginary part X, and the C or L that would have this
  X. Where the error is larger than the value, the box shows `—`.
* **Show** chooses the two curves:

  | Show | Left scale | Right scale | For |
  |---|---|---|---|
  | Z, Phase | size of the impedance | phase, −90° to 90° | everything |
  | R, X | real part and size of the imaginary part, one scale | | losses, matching |
  | C, ESR | capacitance | resistance in series | capacitors |
  | L, R | inductance | resistance in series | coils |

* **Resonances** (up to three) are marked with dashed lines and listed with their frequency, the impedance there and the quality Q. `Series`: |Z| has a minimum. `Parallel`:
  |Z| has a maximum.
* A part of a curve is **faint** for one of two reasons:
  * The leads may have made it. Without [Open and Short](#open-and-short) the meter does not know what the leads do, and at the small end they count for as much as
    the part. The curve is right there, but it is the curve of the part with its leads. With the cursor on it the card says `At the cursor: the part with its leads`.
  * It is smaller than the error of the whole. The ESR of a capacitor at low frequencies is one: 80 mΩ beside 16 kΩ.
* A **gap** in a curve means noise: the reading itself is only a hint (`At the cursor only a hint`), and where there is no signal at all the boxes show `—`.
  A higher Level or a smaller resistor helps.

A **crystal**: set From and To so that its frequency is inside, then zoom in two or three times on the place where the curve has a kink. The
two resonances are close together (`Series` first, `Parallel` just above it). The closer the points, the longer the meter waits at each,
because a crystal needs time to swing in.

### Its menu

| Page | Key | Values | |
|---|---|---|---|
| 1 | Show | Z, Phase; R, X; C, ESR; L, R | see above. Nothing is measured again |
| | From | 20 Hz, 100 Hz, 1 kHz, 10 kHz, 100 kHz, 1 MHz | the ends of the range. If they do not fit each other, the other one moves |
| | To | 1 kHz, 10 kHz, 100 kHz, 1 MHz, 10 MHz | |
| | Zoom In, Zoom Out | | a third of the range around the cursor, and back |
| 2 | Points | 25, 49, 97, 193 | |
| | Speed, Level, Resistor, Part | as in the [LCR meter](#the-menu) | |
| 3 | Again | | measures the same range once more |
| | Repeat | Off, On | On: starts again whenever it is done |
| | Probes | 1X, 10X, 100X, 1000X | |
| | Save to USB | | `dsomod_impedance_001.csv`, the next one `_002`, and so on |
| 4 | Calibrate, LCR Meter, Part Tester, Voltmeter, Close | | |

Other keys: the **time base knob** zooms like the two menu keys, and a **push** of it goes back to the whole range; the **horizontal position knob** moves the
cursor like V0; **RUN/STOP** stops on the way and lets it go on, and when it is done it starts again.

### How long it takes

In the emulator, which is about as fast as the scope: 11 to 17 s for 25 points with Speed `Fast`, 33 to 57 s for 49 points with `Medium`. Low
frequencies take the longest: a period of 20 Hz is 50 ms.

The accuracy is the [LCR meter's](#how-accurate-it-is) up to 1 MHz. Between 1 and 10 MHz the calibration is carried on beyond the frequencies it was made
at, and the estimated error grows with the distance. **10X probes are better than plain cables above 1 MHz.**

Measured in the emulator, with a circuit whose true values are known:

| Circuit | True | Shown |
|---|---|---|
| Resonant circuit | 1.308 MHz, Q 502 | 1.307 MHz, Q 510 |
| Capacitor with 500 mΩ ESR | 500 mΩ | 503 to 508 mΩ |

## Part tester

**Utility → Apps → Part Tester.** Put a part between the two leads and the screen says what it is. The generator's slow sine (100 Hz,
±3.5 V, at most 3.3 mA) goes through 1 kΩ into the part, and the graph shows its current over its voltage. What bends the curve is a diode of some
kind; what does not is read like in the LCR meter, at the frequency that suits it.

The wiring is the one for `To GND`, always with **1 kΩ**:

```text
 Gen Out ──┬──[ 1 kΩ ]──┬── lead
           │            │         the part comes here
          CH1          CH2   ┌─── ground lead
                            GND
```

### Parts with two leads

1. Build the circuit, without a part.
2. Press **Utility**, **Apps**, **Part Tester**. It says `Nothing connected`.
3. Put a part between the two leads. Do not put in charged capacitors. After one to eight seconds its name, its symbol and its values are there.
4. Take it out and put in the next one. There is nothing to press: the tester notices the change by itself (`Something changed: looking…`).

| It says | What you see | Good to know |
|---|---|---|
| Resistor | R | about 0.3 Ω to 100 kΩ |
| Capacitor | C, and the ESR at the frequency beside it (100 kHz for large ones) | a few picofarads to about 1000 µF. An electrolytic with an ESR of several ohms at 100 kHz is worn out |
| Coil | L, and the resistance of the wire with its losses | about 1 µH to 1 H |
| Silicon diode | Vf at 1 mA and at 0.1 mA, and on which side the anode is | 0.5 to 0.8 V |
| Schottky or germanium diode | the same | Vf below 0.42 V |
| LED, red … LED, blue, white or bright green | the same | the colour is guessed from the voltage; the colours overlap |
| Infrared LED | the same | two silicon diodes in a row look the same |
| Zener diode | Vz, Vf, and the side of the anode | only up to about 3 V. One of 5.1 V is shown as a silicon diode: there are no more than 3.5 V here |
| Two diodes, crossed | both voltages | protection diodes, back-to-back diodes |
| Two-way: TVS, two zeners, or two LEDs | both voltages | two-colour LEDs with two legs |
| Short circuit | | below about 0.3 Ω |
| Nothing connected | | or more than about 100 kΩ, or less than a few picofarads |

`Anode on: the lead` means the side of CH2. `Anode on: ground` means the side of the ground lead.

`Estimated error` is the one of the LCR meter. The part tester keeps the 1 kΩ whatever the part is, so far away from it the error grows: 47 kΩ is read to about
25 %. The line at the bottom then says which resistor reads it closely in the LCR meter.

### Transistors

Press **Test** until it says **Transistor**. The tester has one lead and one ground, so it asks you to move them: three steps for the pins and one for the
gain. The picture shows where each lead goes. Hold the flat side of the transistor towards you with the pins down; pin 1 is at the left. Any other
numbering is fine, as long as you keep to it.

1. **Step 1 of 3**: lead on pin 1, ground on pin 2, pin 3 free. Wait for the curve, then **push V0**.
2. **Step 2 of 3**: lead on pin 1, ground on pin 3. Push V0.
3. **Step 3 of 3**: lead on pin 2, ground on pin 3. Push V0. Now it knows what it is and which pin is the base or the gate.
4. For an NPN or PNP transistor: **Gain**. Put the 100 kΩ resistor between the two pins that the screen names, and the two leads as it says. Push V0.
   If the gain is small, it asks for the same once more with collector and emitter exchanged (`Gain, turned round`) and takes the better way round: so it tells the
   collector from the emitter.
   No 100 kΩ at hand? Push V0 twice without it. The type and the base are right then, collector and emitter are a guess, and the screen says so.
5. For a MOSFET: **threshold**. Connect the two pins that the screen names to each other and put the leads as it says. Push V0. If nothing flows it asks for the same
   as a P channel.
6. The result: the type, the name under each pin, and the gain or the threshold. **Push V0** for the next transistor.

**MENU** goes back to step 1; on step 1 it closes the tester.

| It says | What you see |
|---|---|
| NPN transistor, PNP transistor | C, B, E; the gain (hFE) and at which collector current; the two base voltages. `With a diode from emitter to collector`: a power transistor with a diode inside |
| MOSFET, N channel; MOSFET, P channel | G, D, S; the threshold `Vgs(th)`, read at 0.25 mA; the diode between source and drain |
| MOSFET | the same, but it does not open below 3 V. Most power MOSFETs that are not for logic levels need 3 to 4 V |
| MOSFET, charged | its gate holds a charge and keeps it on. Touch all three pins together with a finger and test again |
| JFET, N channel; JFET, P channel | the gate and the resistance of the channel. Drain and source are alike |
| Two diodes; Two diodes in a row | the common pin, or anode, middle and cathode: a double diode. A transistor without any gain looks like one |
| Potentiometer | the wiper and the resistance from end to end |
| Short circuit, Nothing found, Not a part it knows | broken, not connected, or something with more inside |

The gain is the one at about 2 to 3 mA. A power transistor has less there than in its data sheet.

Its menu: page 1 **Test** (Part, Transistor), **Level** (2, 5, 7 Vpp: with 2 Vpp a part gets no more than 1 V and 1 mA, but LEDs and zeners are not recognised),
**Resistor** (leave it at 1 kΩ), **Probes**, **Save to USB** (`dsomod_part_001.csv`: the result and the curve); page 2 **Calibrate**,
**LCR Meter**, **Impedance**, **Voltmeter**, **Close**.

### What it cannot tell

* Zeners above about 3 V, TVS diodes above about 3 V, and whether a diode holds its reverse voltage. 3.5 V is all there is.
* Triacs, thyristors, IGBTs, voltage regulators and integrated circuits. They come out as something else or as `Not a part it knows`.
* Parts in a circuit. Everything beside the part is measured with it.
* Resistors above about 100 kΩ: use the LCR meter with 10 kΩ or 100 kΩ, `At CH1`.

Without [Zero](#zero) the voltages of diodes can be about 20 mV off. Without [Channels](#channels) the tester tells the kinds apart, but small and large
values are poor.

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
| 3 | LCR Meter, Impedance, Part Tester | | D models only |
| | Close | | |

`CH1 − CH2` at the lower left is shown when both channels show the same kind of value (both DC, for example).

**OL** means the voltage is too high for the largest range (about ±40 V with a cable). Take it off, or use a 10X probe.

The inputs are always DC coupled in the voltmeter, so a channel can show a small AC voltage on a large DC one, but not as finely:
1 mV of ripple on 5 V is below what the scope's 8 bits can tell. Use phoenix's AC coupling for that.

**Fast signals** are read up to the scope's own bandwidth. One case reads too low: a wave above a few MHz that is small on the screen, less than about
0.4 of a division (a whole division at 2, 5 and 10 mV/div). There the channels' 20 MHz limit is on, to keep the noise out. That is a wave of less than about 2 mV (20 mV with a 10X probe), or a small one on a
large DC voltage. For the last, use phoenix's AC coupling and its own measurements.

## Calibration

It makes the meter better at what the scope leaves open: CH1 and CH2 differ by a few percent and by some hundred picoseconds, and
cables have capacitance and inductance. The meter measures that once, keeps it and takes it out of every reading.

**LCR Meter → page 3 → Calibrate**. The other three have the same key on their last page (the voltmeter on page 2), and it is the same calibration.
The page lists seven steps and shows which are done. Each one
opens a picture of the wiring and numbered instructions. **V0 push** or the first key starts and then saves, **MENU** or the last
key cancels; nothing changes until you save.

| Step | For | How long | When again |
|---|---|---|---|
| [Channels](#channels) | LCR meter, Impedance and Part Tester, most important | one to two minutes | other cables or probes; the scope's own calibration was run |
| [Resistors](#resistors) | the same three | as long as you type | other resistors |
| [Open, Short](#open-and-short) | the same three, small and large values | 20 s each | other cables, another place for the part; for each resistor |
| [Zero](#zero) | voltmeter, and the volts of diodes in the Part Tester | half a minute | now and then; let the scope warm up for half an hour |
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
| CH1 has another signal. Only Gen Out and the resistor belong there | CH1 sees a signal, but not the generator's: it is still connected to a circuit. Take it off and put it on Gen Out. In Calibrate it is `CH1 has another signal: only Gen Out and the resistor belong there` |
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
| CH2 has more than this sine: another signal, or a diode or the like (Part Tester) | What comes back at CH2 is not the generator's sine alone. A diode or transistor: use the Part Tester. Else CH2 sees another signal: check its clip and the ground |
| Measuring 100 Hz to 10 MHz: 12 of 49 | Impedance: how far it is |
| The faint part has the leads in it: Calibrate > Open and Short take them out | Impedance: finished. The faint part shows the part together with its leads ([Reading it](#reading-it)) |
| Done. Calibrate > Open and Short take the leads out of the curve | Impedance: finished. The two steps matter at the ends of the scale |
| No resonance in this range | Impedance: V0 was pushed, but there is nothing to jump to |
| Zoom: this is as close as it goes; Zoom: this is the whole range. From and To set it | Impedance: the two ends of the zoom |
| Resistor: the part tester is made for 1 kΩ | Put 1 kΩ into the circuit and set Resistor to it |
| Put a part between the two leads. Put capacitors in empty | Part Tester: it is ready. Empty means discharged |
| CH2 gets another signal. It goes between the resistor and the part | Part Tester, with `Check the wiring` in large letters. The samples on CH2 do not repeat with the generator |
| Too much signal on a channel: Probes do not fit, or another signal | Part Tester: the Probes setting and the switch on the probes differ, or the part is in a live circuit |
| No current: is the 100 kΩ in? V0 push again goes on without it | Part Tester, Gain: the resistor is missing or a lead is off |
| No current anywhere: not connected, or broken | Part Tester: all three pairs of pins are open |
| Touch all three pins together with a finger, then start again | Part Tester: a MOSFET that is still switched on |
| Meter: the scope does not say its probe setting | The meter did not open, because phoenix was too busy to answer. Open it again |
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

**Save to USB** or the SAVE key writes to the root of the stick:

| From | File | What is in it |
|---|---|---|
| LCR meter, voltmeter | `dsomod_meter.csv` | one more line at each press: time, what was set, the value and everything on the screen |
| Impedance | `dsomod_impedance_001.csv`, `_002` … | one line per frequency: the size of Z, phase, R, X, C or L, the estimated error, and the error of the part with its leads |
| Part tester | `dsomod_part_001.csv`, `_002` … | the result, then the curve: volts and amperes |

From SSH or the USB console:

```sh
dsomod meter lcr              # open the LCR meter (or: sweep = Impedance, part = Part Tester, volt)
dsomod meter set freq 10k     # a setting, as in the menus
dsomod meter set              # ... the names: mode, measure, freq, level, resistor, part, circuit, speed,
                              #     relative, probes, probe1, probe2, ch1, ch2, range,
                              #     show, from, to, points, repeat (Impedance), test, drive (Part Tester)
dsomod meter do again         # a key: save, again, zoom-in, zoom-out
dsomod meter status           # the last reading as KEY=VALUE
dsomod meter off              # close it
```

A wrong value prints the ones that are possible (`Meter: freq can be 100 Hz, 120 Hz, 1 kHz, ...`).

## How it works

Code: [`meter.c`](../workspace/custom_fw/src/dsomod/meter.c) (the job: settings, records, keys, calibration),
[`meter_sweep.c`](../workspace/custom_fw/src/dsomod/meter_sweep.c) (Impedance),
[`meter_part.c`](../workspace/custom_fw/src/dsomod/meter_part.c) (Part Tester),
[`mcalc.c`](../workspace/custom_fw/src/dsomod/mcalc.c) and [`mpart.c`](../workspace/custom_fw/src/dsomod/mpart.c) (the arithmetic, no hardware),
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

**The impedance graph.** Each point is one LCR reading. phoenix needs about a second to change the time base and 0.4 s to change a V/div, so the sweep
avoids both: it keeps a time base as long as 5 to 160 periods fit into a record, goes up and then down again in turns instead of jumping back, and works out
from the neighbouring points which V/div the next one needs. The wait after a change of the frequency is 0.8 divided by the distance to the next point in
hertz (2 s at most), because what is narrower than the distance cannot be seen anyway, and what is as narrow needs that long to settle. Resonances are
where the phase goes through 0; the frequency is worked out between the points and Q from how fast the phase turns there. Above 1 MHz the channel differences go on as
they were at 1 MHz, and the estimated error gets 0.3 % for each MHz.

**The part tester.** Many periods of the 100 Hz sine are folded onto one, which gives the curve without its noise. It is called linear when current and voltage
follow one ellipse. What does not is measured again, one direction at a time, with the V/div that fits that direction; Vf is taken from the curve at 1 mA and 0.1 mA. What is linear is read with
the LCR meter's arithmetic at the one or two frequencies that suit it, large capacitors at 100 kHz as well for the ESR. When the curve changes, the reading starts again. If the samples at CH2 do not
repeat with the generator (more than 8 % of CH1 is left over), it is another signal and no part.

For three pins it collects which pair conducts in which direction, and with what voltage. Two diodes from one pin are an NPN, two towards one pin a PNP, one
diode a MOSFET, a resistance with two diodes from the third pin to its ends a JFET. Collector and emitter cannot be told apart that way. The gain can tell them: with 100 kΩ
from collector to base the collector current is nearly all gain times base current, and turned round a transistor has hardly any.

**Voltmeter.** The mean and the rms come from records at 10 ms/div, 25 kSa/s. A wave whose frequency is a multiple of the sample rate would look like DC there
(100 kHz and 1 MHz are), so a new reading that looks like DC is checked at 10 µs/div, and the time base is chosen so that neither the
frequency nor its double stands still. The frequency comes from the FPGA's counter; the digits of a slow wave come from the samples
([MEASUREMENTS.md](MEASUREMENTS.md)).

The channels' 20 MHz limit is a gentle slope: a 100 MHz signal of 1.6 V came through it as 0.31 V. So each channel has it only while its wave, in the last record, is less than 10 of the converter's 256 codes high
(25 at 2, 5 and 10 mV/div, where noise alone can be 10). It goes by the height and not by the frequency, because the counter does not answer every time.

**The rhythm.** With phoenix's own rhythm (Display → Refresh → Stock) a covered screen leaves its drawing thread asleep with its lock held, and a setting
could take seconds. While the meter is open the rhythm is the one of Smooth, whatever is chosen ([PERFORMANCE.md](PERFORMANCE.md)).

**The flash.** Writing a file there can take seconds. The meter writes its settings after the scope's settings are back, and the calibration and the
CSV line in a process of their own, so the screen goes on.

**Load.** With the meter open in the emulator: about 30 % of the CPU and 3.5 MB of memory.

## How it was tested

* **On a PC** (`make test-meter`): the arithmetic, 510 checks on made-up circuits, with noise, 8 bits and channels that differ; the calibration
  file, whole and damaged; the part tester, 4291 checks on made-up curves of every kind of part it knows; every screen in every theme as a picture.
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
* **Impedance, in the emulator:** a capacitor, a coil, a resonant circuit and a crystal, each against what was set; zoom, cursor, all four views, Repeat, RUN/STOP, saving.
* **Part tester, in the emulator:** 1, 2.2, 4.7 and 10 Ω, 4.7 and 47 kΩ, 22 pF, 10 and 100 nF, 1 and 470 µF, 1 and 100 µH, 10 mH, a short, nothing, two LEDs, a silicon and a Schottky diode, zeners of 2.7 and 5.1 V,
  crossed diodes, another signal on CH2: all named right in 1 to 8 s (the 5.1 V zener as a silicon diode, with the note about it). Transistors: NPN (gain 201 of 200, the other way round 305 of 300),
  PNP (157 of 150), an NPN with a diode inside (29 of 30), an N and a P channel MOSFET (2.13 V of 2.1, −2.44 V of −2.4), without the 100 kΩ, and with nothing connected.
* Both with 1X and 10X probes, with Display → Refresh on Stock and with the longest memory depth; closed and opened again at once, six times.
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

**0.14.0 there** (2026-12-20), Gen Out with nothing on it and a 100 MHz signal from another generator on CH1. All four meters open and close; every setting, Gen Out and the calibration file are the same after it. LCR
Meter and Part Tester had their first result after 3.5 and 5.5 s, the voltmeter after 7. Two faults showed there that the emulator does not have, because it does not model the 20 MHz limit and had no other signal at CH1:
the voltmeter read 0.31 V AC, and the other three said `No signal on CH1`. With both corrected the voltmeter shows 1.58 to 1.69 V AC, 4.8 Vpp and 100.000 MHz; the spectrum analyzer gives 1.59 V for the same signal.

* **The mouse, in the emulator:** the keys, lists, boxes, the lines and steps of Calibrate, zoom and cursor on the graph, the steps of the transistor test.

Not done: a part in the impedance graph or the part tester on a real scope, and the mouse there; more parts, a known voltage, or the other steps of the calibration there. The generator's real distortion, the probes and the noise on real cables are not in the
numbers above.
