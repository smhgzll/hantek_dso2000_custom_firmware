# LCR meter and voltmeter, step by step

[← Back to the README](../../README.md) · [Warnings](../../README.md#-warnings-and-risks-read-this-first) · unofficial, AI-generated firmware

**You need**

- three BNC cables with clips: one on **Gen Out**, one on CH1, one on CH2. 10X probes work on CH1 and CH2 too, if both are at 10X;
- one **1 kΩ** resistor, metal film, 1 %, any wattage, with leads or SMD. It is enough for coils of every size, for capacitors from about 200 pF to 2 µF
  and for resistors up to 5 kΩ. For the rest also 47 Ω, 10 kΩ and 100 kΩ. No potentiometer and no wire-wound resistor;
- a multimeter, to measure the resistor once.

> Opening the LCR Meter **switches Gen Out on**. Take Gen Out off any circuit that must not get a signal. Discharge capacitors
> before you connect them.

## Calibrate once (about five minutes)

1. Press **Utility**, then **Apps**, then **LCR Meter**. With 10X probes: press **PAGE** once, set **Probes** to `10X`, and set the
   switch on both probes to 10X too. The calibration of cables and that of 10X probes are kept apart.
2. Press **PAGE** until **Calibrate** is in the menu (page 3), then press **Calibrate**. A page with seven lines comes up; each says `done` or `not done`.
3. **Channels.** Connect CH1 **and** CH2 to Gen Out with the cables you are going to use, all grounds together. Press **Channels**, then
   **Start**. After one to two minutes a table shows how CH2 differs from CH1. Press **Save**.
4. **Resistors.** Measure your resistor with the multimeter. Press **Resistors**; `1 kΩ` is shown first. Turn **V0** to change the marked digit,
   **← Digit** and **Digit →** move the mark. Press **Save**, then **Back**.
5. Now build the circuit: Gen Out and CH1 on one end of the resistor; CH2 and one lead for the part on the other end; the other lead
   for the part on ground.

   ```text
   Gen Out ──┬──[ 1 kΩ ]──┬── lead   (part comes here)   lead ── GND
            CH1          CH2
   ```

   Built with clips it looks like this: the resistor in the middle, the green capacitor is the part.

   ![The LCR meter's circuit on the bench: cables with clips, one resistor and a green capacitor](../../gallery/dso2d15-lcr-wiring.jpeg)

6. **Open.** Leave the two leads apart. Press **Open**, **Start**, and after 20 s **Save**.
7. **Short.** Clip the two leads onto each other. Press **Short**, **Start**, **Save**.
8. Press **Back**.

If the screen says `It did not work`, the line under it tells why, for example `No signal on CH1: is it on Gen Out, is the Probe setting right?` Press
**Again** after you have corrected it. Nothing is stored before you press Save.

## Measure a part

1. Put the part between the two leads. For a 100 nF capacitor leave everything as it is (1 kHz, 1 kΩ, `To GND`).
2. Read the large figure, for example `Cp 99.87 nF`, and at the upper right how far off it can be, `± 1.4 %`.
3. Another kind of part? First menu page: **Frequency**, and **Resistor** if you change the resistor in the circuit.

   | Part | Frequency | Resistor |
   |---|---|---|
   | capacitor below 2 nF | 100 kHz | 1 kΩ |
   | capacitor 2 nF – 50 nF | 10 kHz | 1 kΩ |
   | capacitor 50 nF – 2 µF | 1 kHz | 1 kΩ |
   | electrolytic | 120 Hz | 47 Ω |
   | coil 200 nH – 10 µH (do **Short** first) | 1 MHz, **Level** 7 Vpp | 1 kΩ |
   | coil 10 µH – 500 µH | 100 kHz | 1 kΩ |
   | coil 500 µH – 10 mH | 10 kHz | 1 kΩ |
   | coil 10 mH – 100 mH | 1 kHz | 1 kΩ |
   | resistor up to 5 kΩ | 1 kHz | 1 kΩ |

   For small capacitors and large resistors there is a second way to connect the part, `At CH1`:
   [METER.md](../METER.md#which-resistor-and-which-frequency).
4. A message in orange says what to do. The usual ones (all of them: [METER.md](../METER.md#messages)):

   | On the screen | Do this |
   |---|---|
   | `For a closer reading set Frequency to 100 kHz` | Page 1, **Frequency**. Until then the value is right only within the error shown |
   | `For a closer reading use the 47 Ω resistor (and set Resistor)` | Change the resistor in the circuit **and** in the menu. Only to get a closer reading |
   | `No signal on CH1: Gen Out goes to CH1 and to the resistor` | Look at the clip of Gen Out and of CH1 |
   | `CH1 has another signal. Only Gen Out and the resistor belong there` | CH1 is still on another circuit. Take it off and put it on Gen Out |
   | `Check the wiring: CH1 and CH2 are swapped, or get another signal` | CH1 belongs to Gen Out, CH2 to where the resistor and the part meet |
   | `As small as the leads: do Calibrate > Short (page 3), then measure again` | Do step 7 above. Usual for coils below 1 µH |
5. **RUN/STOP** holds the reading. Pushing **V0** switches Relative on: the difference from this part, also in percent. **SAVE** writes a line to
   `dsomod_meter.csv` on the USB stick.
6. **MENU** closes the meter. Every setting of the scope is as it was, and Gen Out too.

## Voltmeter

1. **Utility → Apps → Voltmeter.** If your probes are at 10X, press **PAGE** and set **CH1 Probe** and **CH2 Probe** to `10X`.
2. Connect CH1 and its ground. The large figure is the DC voltage; the **CH1** key changes it to AC or DC+AC.
3. `OL` means too high: take it off, or use a 10X probe. Never measure mains voltage with a cable or a 1X probe.
4. For a closer reading: **PAGE**, **Calibrate**, then **Zero** (each tip on its own ground clip) and **CH1 Gain**, **CH2 Gain** (the scope gives 3 V DC
   on Gen Out and you type in what the multimeter shows). [All steps](../METER.md#zero).
