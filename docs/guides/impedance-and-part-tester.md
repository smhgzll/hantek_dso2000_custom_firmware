# Impedance graph and part tester, step by step

[← Back to the README](../../README.md) · [Warnings](../../README.md#-warnings-and-risks-read-this-first) · unofficial, AI-generated firmware

Both use the circuit and the calibration of the LCR meter. If you have not calibrated yet, do
[that](lcr-meter.md#calibrate-once-about-five-minutes) first: without it the curves are a few percent off and small parts are hidden by the leads.

> Both **switch Gen Out on**, the part tester with 7 Vpp. Take Gen Out off any circuit that must not get a signal. **Discharge capacitors before you connect them**: hold a
> resistor of some 100 Ω across their leads for a few seconds.

The circuit, with one 1 kΩ resistor:

```text
Gen Out ──┬──[ 1 kΩ ]──┬── lead   (part comes here)   lead ── GND
         CH1          CH2
```

## Impedance graph

1. Put the part between the two leads, for example a 100 nF capacitor.
2. Press **Utility**, then **Apps**, then **Impedance**. With 10X probes: press **PAGE** until **Probes** is in the menu (page 3), set it to `10X`, and the switch on both probes too.
   Go back to page 1 with **PAGE**.
3. It starts by itself. The line at the lower right counts: `Measuring 100 Hz to 1 MHz: 12 of 49`. After about a minute the top says `DONE`.
4. For another range press **From** or **To**, turn **V0** to the frequency, and wait a moment: the list closes and it starts again. From 20 Hz to 10 MHz is possible.
5. Turn **V0**: the cursor moves along the curve, and the six small boxes show the values there. Push **V0**: it jumps to the next resonance.
   The resonances are listed at the lower left, for example `Series 1.452 MHz 85.3 mΩ Q 14`.
6. **Zoom In** measures the part around the cursor again, more closely. **Zoom Out** goes back. The time base knob does the same; a push of it brings back the whole range.
7. **Show** changes what is drawn, without measuring again: `Z, Phase`, `R, X`, `C, ESR` for capacitors, `L, R` for coils.
8. **SAVE** writes `dsomod_impedance_001.csv` to the USB stick. **MENU** closes the graph, and the scope is as it was before.

| On the screen | What it means, what to do |
|---|---|
| `No signal on CH1: Gen Out goes to CH1 and to the resistor` | Look at the clips of Gen Out and CH1 |
| `Another signal on CH1` and `CH1 has another signal. Only Gen Out and the resistor belong there` | CH1 is still on another circuit. Take it off and put it on Gen Out |
| `Too much signal on a channel: lower Level` | Page 2, **Level**; or the Probes setting does not match the switch on the probes |
| `Done. Calibrate > Open and Short take the leads out of the curve` | It is finished. Open and Short are not calibrated yet; they matter for very small and very large values |
| `Not calibrated (Probes 10X): Calibrate on page 4` | Do Channels, [step 3 of the calibration](lcr-meter.md#calibrate-once-about-five-minutes) |
| `CH2 has more than the generator's sine: another signal, or a diode or the like` | Not a capacitor, coil or resistor, or CH2's clip is off. Try the Part Tester |
| `No resonance in this range` | You pushed V0 and there is none. Not an error |
| `The faint part has the leads in it: Calibrate > Open and Short take them out` | It is finished. Where the curve is faint it shows the part together with its leads |
| A part of a curve is faint, or missing | Faint: the leads are in it, or the value is smaller than the error. Missing: only noise there. Try a higher **Level** or a smaller resistor |

## Part tester: parts with two leads

1. Leave the two leads apart. Press **Utility**, **Apps**, **Part Tester**. With 10X probes set **Probes** on page 1 to `10X`.
2. It says `Nothing connected` and, at the lower right, `Put a part between the two leads. Put capacitors in empty`. Empty means discharged.
3. Put the part in, any way round. `Looking…` is shown, then the name, the symbol and the values: `Resistor 4.70 kΩ`, `Capacitor 102.6 nF, ESR at 100 kHz 400 mΩ`,
   `Silicon diode, Vf at 1.0 mA 661 mV, Anode on the lead`.
   `The lead` is the side of CH2, `ground` the other one.
4. Take it out, put the next one in. There is nothing to press.
5. **RUN/STOP** holds the screen, **SAVE** writes `dsomod_part_001.csv` with the result and the curve, **MENU** closes.

| On the screen | What it means, what to do |
|---|---|
| `Nothing connected` although a part is in | A clip is off; or it has more than about 100 kΩ or less than a few picofarads: use the LCR meter |
| `Another signal on CH1` | CH1 is still on another circuit. Take it off and put it on Gen Out |
| `Check the wiring` and `CH2 gets another signal. It goes between the resistor and the part` | CH2 does not see the generator's signal. Look at its clip and at the ground |
| `For a closer reading: LCR Meter on page 2, with the 100 kΩ resistor` | The part is far from 1 kΩ, so the error is large. The value is right within the error shown |
| `Resistor: the part tester is made for 1 kΩ` | Put 1 kΩ into the circuit and set **Resistor** to `1 kΩ` |
| `Calibrate > Zero takes the last 20 mV or so out of the volts` | Only a tip for diodes: [Zero](../METER.md#zero) |
| `Silicon diode` for a zener | More than about 3 V: there are no more than 3.5 V here |

## Part tester: transistors

1. Press **Test** on page 1: it changes from `Part` to `Transistor`. Hold the transistor with its flat side towards you and the pins down; pin 1 is at the left.
2. `Pins: step 1 of 3`: lead (CH2) on pin 1, ground on pin 2, pin 3 free. **Push V0.**
3. `Pins: step 2 of 3`: lead on pin 1, ground on pin 3. Push V0.
4. `Pins: step 3 of 3`: lead on pin 2, ground on pin 3. Push V0.
5. An NPN or PNP transistor: `Gain`. The screen names two pins: put a **100 kΩ resistor** between them, and the leads as it says. Push V0. If it then says `Gain, turned round`, change the leads once more as shown and
   push V0. Without a 100 kΩ resistor push V0 twice: you get the type and the base, but collector and emitter are a guess.
6. A MOSFET: `MOSFET: threshold`. Connect the two pins that the screen names, put the leads as it says, and push V0. It may ask for a second way round, `As a P channel`.
7. The result shows the name of each pin: `C B E` or `G D S`, with the gain or the threshold. Push V0 for the next transistor. **MENU** goes back to step 1, and from step 1 it closes the tester.

| On the screen | What it means, what to do |
|---|---|
| `No current: is the 100 kΩ in? V0 push again goes on without it` | The resistor or a lead is not where it belongs |
| `MOSFET, charged` | Its gate keeps it switched on. Touch all three pins together with a finger and start again |
| `MOSFET` with `Vgs at 0.25 mA > 3 V` | Normal for many power MOSFETs: they open at 3 to 4 V, more than there is here. The pins are right for an N channel |
| `Two diodes` for a transistor | No gain either way round: broken, or it is a double diode |
| `Nothing found` | No current between any two pins: a clip was off, or it is broken |
| `Not a part it knows` | A triac, regulator, IGBT or the like. Test its pins two at a time with **Test** `Part` |

Everything else, with how it works and what it cannot tell: [METER.md](../METER.md#impedance-graph).
