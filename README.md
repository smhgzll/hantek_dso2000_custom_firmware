# dsomod

> [!CAUTION]
> **This is AI-generated firmware.** The code, the tests and the documentation on this branch
> (`slop_firmware`) were written by an AI, Anthropic's Claude, at the owner's request; only the
> third-party parts listed under [Credits](#credits) were not. Assume that no person has
> checked it line by line, and read the [warnings](#-warnings-and-risks-read-this-first) before you put it on a scope.
>
> **You only want the network firmware** (WiFi, SSH and the web page)? Go to the
> [`main` branch](https://github.com/smhgzll/hantek_dso2000_custom_firmware/tree/main) and its
> [release 0.1.0](https://github.com/smhgzll/hantek_dso2000_custom_firmware/releases/tag/v0.1.0). It is also
> written with AI, but much smaller, and it was tested on a real scope. This branch adds
> everything else below.

Custom firmware add-on for **Hantek DSO2000 series** oscilloscopes: DSO2C10, DSO2C15,
DSO2D10 and DSO2D15 (firmware family `dso3kb`). It installs through the scope's own
**Update** menu and keeps Hantek's interface and menus. It adds:

- **Instruments:** a radio receiver (SDR) for FM with station names, AM, side band and Morse code, an LCR meter, an impedance graph, a part tester (diodes, LEDs, transistors) and a voltmeter with
  their own calibration, a spectrum analyzer (with waterfall, tracking generator and EMI pre-scan), Bode plot, harmonics, a logic analyzer on a cheap USB module, a measurement
  logger, arbitrary waveforms, and the picture of a USB microscope camera.
- **A better scope:** exact frequency and time measurements for fast signals, a warning when
  the sample rate is too slow, fixes for the trigger level and lost keys, a watchdog,
  display themes.
- **Network** (with a USB WiFi or Ethernet adapter): a web page that looks and works like the
  front panel, SCPI over the network, SSH, the clock from the internet.
- **Service:** full backup and restore, flash and calibration checks, a safe mode.

It also [fixes problems of Hantek's software](#fixes-for-hanteks-software) that owners have
reported for years, and documents [what is inside the scope](#what-is-inside-the-scope): the FPGA, the
ADC without a marking, and how the software talks to them.

Everything is where you would look for it, and most of it is also in one place:
**Utility → Apps** for the instruments and **Utility → System** for the scope itself.

> [!IMPORTANT]
> **Early stage.** Version 0.14.0 is a [pre-release](https://github.com/smhgzll/hantek_dso2000_custom_firmware/releases/tag/v0.14.0).
> New in it: an **impedance graph**, a **part tester**, a **spectrum** that shows more the closer you zoom in, and **long captures with keys to go through
> them** on the logic analyzer. It runs on one real scope, a DSO2D15, since 2026-12-20; **there the spectrum was tried, and the meters without a part**, the rest of it in the emulator. 0.13.0 (LCR meter and voltmeter) measured its first parts on that scope on
> 2026-12-19; most of the figures for its accuracy are still from the emulator. Of what came before, 0.12.1's fixes were made and
> measured on that same scope, 0.12.5 and 0.12.6 (the Auto key keeps the smoothing) were tried on it for a short time, and
> one owner of a Kingst LA1010 reports that its driver (0.12.3) works: a capture at 4 MHz with I2C decoded, with 0.12.6. Much of the rest (the instruments, the network
> extras) has run in an emulator only. **If you have 0.12.2 or 0.12.3, update:** most of dsomod's menu items do nothing in those two.
> Expect bugs, and use it only if you are prepared to recover your scope yourself.

**Unofficial project.** It is not made, endorsed or supported by Hantek. Hantek and the
model names are trademarks of their owners.

## ⚠ Warnings and risks: read this first

- **You can brick your scope.** These packages change the scope's internal flash. You use
  them at your own risk, and doing so will probably void your warranty.
- **Make a full backup first** with `dso3kb_dsomod_backup.upk`, and copy it to your PC. The
  backup contains your serial number and calibration data. Keep it private and don't
  upload it anywhere.
- **The network kernel package is the most dangerous step.** It rewrites the kernel
  partition. If the scope does not boot afterwards, recovery needs FEL mode and a PC.
  - Newer units (2023+ production, GigaDevice GD5F1GQ5 NAND, U-Boot from 2023) are a
    special risk. The community FEL / platform-tools images do not know their flash chip,
    so FEL recovery will **probably not work** on them.
  - Use only the kernel package from this project. It carries the driver for these chips.
  - Never flash an older kernel onto such a unit.
- **Do not cut the power** while an update is running.
- **Overclocking: stay within the safe limits.** Keep the CPU at **648 MHz or lower** and
  the RAM at **stock**. Higher settings often freeze the scope, and RAM errors can silently
  corrupt data that the scope writes to flash, such as its calibration. See
  [Overclocking: safe limits](#overclocking-safe-limits). Set overclock back to stock
  before you install any update.
- **Network security is basic.** Use the network features only on a network you trust.
  Details: [docs/SECURITY.md](docs/SECURITY.md).
  - The web UI is plain HTTP with a password. Until you set one (`WEB_PASSWORD=` in
    `dsomod_wifi.txt`, or on the web page), the page asks for one before anything else,
    and whoever opens it first can choose it.
  - The `admin` SSH account has root rights. It takes no password until one is set.
  - SCPI on TCP port 5025 has no password, like most LAN instruments, until you set one
    (**Utility → System → SCPI Lock**).
- **USB power:** the current limit of the front USB port is unknown. A WiFi dongle draws
  about 250–300 mA while transmitting.
- **Official firmware 20250418 is required.** The install package applies it for you.
  Some features patch the scope application in memory, and they turn themselves off on
  any other firmware version.
- **Testing so far:**
  - **Real hardware:** one DSO2D15 (2024 production, GD5F1GQ5 NAND). With version 0.1.0:
    the main package, the network kernel, WiFi and the web UI. With **0.11.0**, since
    2026-12-13: it installs and runs, and WiFi, the web page, its Terminal, a display theme
    and the spectrum analyzer's spectrum were seen working. How exact the analyzer is
    there has not been checked. **0.12.0** runs there too: its first hour, on 2026-12-17, with a 50 MHz signal, brought up
    the faults that **0.12.1** fixes. 0.12.1 was made on that scope on 2026-12-17 and 18, with 10 to 300 MHz from an
    Si5351 generator and the scope's own generator: each fix was installed there and measured
    ([What is new in 0.12.1](#what-is-new-in-0121)). **0.12.5** and **0.12.6** were put on it on 2026-12-19, also over the network: they start,
    the menus of CH1 and CH2 work, and Auto keeps the smoothing. **0.13.0** followed the same day, over the network too: both
    meters open and close with every setting as before, the channels were calibrated, and a capacitor and a coil were measured
    ([What is new in 0.13.0](#what-is-new-in-0130-lcr-meter-and-voltmeter)). **0.14.0** was put on it on 2026-12-20: all
    settings stayed, the spectrum was tried with a 100 MHz signal, and the meters open and close. The other changes since 0.12.2, and everything
    else, have run in the emulator only. If you try it on a scope, begin with the
    [short first run](docs/HARDWARE_TEST_PLAN.md#the-short-first-run), and turn V/div through all its steps: 0.12.0
    talks to the front end with shorter pauses
    ([what to look at](docs/HARDWARE_TEST_PLAN.md#113-the-quicker-drawing-smoothing-and-the-500-mhz-range-from-0120)).
  - **WiFi adapter:** only the TP-Link TL-WN722N v1 has been tested.
  - **Emulator:** every package was also run in a QEMU model of the scope, on real flash
    dumps.
  - **Other models** use the same firmware and should work, but nobody has confirmed them
    yet.

## What is new in 0.15.0: SDR, a radio receiver

**Utility → Apps → SDR** turns the scope into a radio receiver. Put a metre of wire into CH1, and it finds the stations, shows the strongest one in the middle of the spectrum and makes sound out of it, which you hear on the scope's web page.
Made after a wish of this scope's owner: the spectrum analyzer's picture, with the signal kept in the middle and demodulated.

* **Eleven bands from 5 kHz to 250 MHz:** FM radio, long, medium and shortwave, amateur radio, CB, air band, weather satellites, ships, very low frequencies, and **Free** for everything else.
* **All the usual modes:** FM radio, narrow FM, AM, upper and lower side band, and Morse code, with bandwidth, step and squelch.
* **Station name and radio text (RDS)** of FM stations, with the kind of programme and the station's clock.
* **Finds the stations by itself:** a list for each band; **Auto** goes to the strongest one, the trigger level knob to the next one.
* **The sound on the web page**, tab **SDR**: Play, volume, tuning with a click into the spectrum, and a WAV file of what you heard. Or **Save Sound** on the scope: every piece goes to the USB stick.
* **The sound comes in pieces** of up to 0.8 s with some seconds between them. On a real DSO2D15 a new piece comes every 2 to 3 s: the wire between the scope's chips is too slow for all of the FM band at once ([why](docs/SDR.md#why-there-are-gaps)). There is **no DAB+** and
  nothing above 250 MHz ([what it cannot do](docs/SDR.md#what-it-can-receive)).
* **Without gaps:** with **Pieces → Gapless** the sound goes on without a break ([step by step](#5-sound-without-gaps)): AM, side band, Morse code and narrow FM, and most FM radio stations: with a plain wire 22 of a full band's stations. The strongest are clean, weaker ones have noise, and part of the sound is filled in by the web page ([what to expect](#fm-radio-without-gaps)).

**Tested** on a real DSO2D15 with about a metre of wire: FM stations with their names, and the sound on the web page. All six modes on a PC and in the emulator, with made-up stations. Gapless ran on the real scope with 22 FM stations for 14 seconds each and with three of them for one to one and a half minutes, without a gap; the sound was judged mostly by numbers (its signal-to-noise ratio, the pieces the web page gets).

**The oscilloscope itself moves faster too.** Measured on a real DSO2D15, both channels on:

| | Before | 0.15.0 |
|---|---|---|
| nothing at the inputs, 10 ns/div | 21 pictures a second | 33 |
| a fast sine on both channels, 2 ns/div | 18 | 25 |
| the whole screen filled by the traces, 1 µs/div | 5 | 15 |

That is with **Display → Refresh → Stock** (page 3 of the Display menu), the quickest choice now. **Smooth**, the default, stops at 80 % of the processor, so the menus and the web page keep some time: about 21 pictures a second in the second row.
[All numbers](docs/BENCHMARKS.md#0150-against-0140-a-real-scope-2026-12-21) and [what was changed](docs/PERFORMANCE.md#what-phoenix-wasted).

How to use it: [SDR, step by step](#sdr-step-by-step). Everything else: [docs/SDR.md](docs/SDR.md).

**Also new: Camera.** **Utility → Apps → Camera** shows a USB microscope camera on the scope's screen: live, frozen, 2 or 4 times as large, saved as a file. It works in the emulator with the recorded pictures of a real camera. On a real DSO2D15 that camera ran for three minutes with 5 to 7.5 pictures a second and no broken one; since then the driver has been made to work less for each picture, which has not been measured on the scope yet. Saving was not tried there yet.
It needs the network kernel, and a camera that sends Motion-JPEG. [Camera, step by step](#camera-step-by-step).

## What is new in 0.14.0: impedance graph, part tester, spectrum zoom

Tested on a PC and in the emulator. On a real scope, a DSO2D15 (2026-12-20), it starts and keeps all settings, the spectrum was tried with a 100 MHz signal, and the impedance graph and the part tester open and close; **no part has been measured with those two there yet, and long captures
and the mouse have not been tried on a real scope**. How to use it: [impedance graph and part tester, step by step](#impedance-graph-and-part-tester-step-by-step) and
[spectrum zoom, step by step](#spectrum-zoom-and-harmonics-step-by-step).

### Impedance graph

**Utility → Apps → Impedance** (D models). The same circuit as the LCR meter's: Gen Out, one known resistor, the part. Instead of one value at one frequency it
draws the part's impedance from 20 Hz to 10 MHz.

* **What it is good for:** where a capacitor stops being one, the resonance of a coil, the two resonances of a crystal, the frequency and quality of a resonant circuit.
* **Four views** of the same measurement: Z and phase, R and X, C and ESR, L and R.
* **It finds the resonances** and lists up to three, with frequency, impedance and Q. A push of **V0** jumps to the next one.
* **Zoom In** measures a third of the range around the cursor again, with as many points as before.
* **SAVE** writes the curve to the USB stick as a CSV file.

### Part tester

**Utility → Apps → Part Tester** (D models). Put a part between the two leads; after one to eight seconds its name, symbol and values are on the screen, beside its
voltage-current curve. Nothing to press, also not for the next part.

* **Two leads:** resistor, capacitor (with ESR), coil, silicon and Schottky diode, LED (with a guess at the colour), zener up to about 3 V, crossed diodes, short, nothing.
* **Three leads:** it asks you to move the two leads three times, and then shows which pin is which of an NPN, PNP, MOSFET or JFET. With a 100 kΩ resistor it also measures
  the gain of a transistor, and it reads the threshold of a MOSFET below 3 V.
* **Wrong wiring** and signals from elsewhere are named, not taken for a part.

### Spectrum: closer means more detail

Zooming in used to stretch the same picture. Now the analyzer takes a longer record from the FPGA's memory the narrower the span is, up to 4 million points,
so signals that were one hump come apart, as you know it from an SDR receiver.

| Span | Smallest distance that can be told apart (RBW), before | now |
|---|---|---|
| 20 MHz | 125 kHz | 15.3 kHz |
| 10 kHz | 125 kHz | 127 Hz |
| 500 Hz | 125 kHz | 24 Hz |

Measured in the emulator with a 10 MHz tone. A fine picture takes longer, because the record must be long. On a real scope with a 100 MHz signal: 3 to 4 pictures a second down to a span of 1 MHz, 1 a second at 100 kHz, one every 2 s
at 10 kHz.

* **The scale fits by itself.** After **Auto**, and when the analyzer opens, the peak is near the top and the noise low on the screen. Turn a **V/div** or a **vertical position** knob, and your own scale stays until the next Auto.

* **It follows your signal, not its 2nd harmonic.** Some signals have a harmonic that is higher than the signal itself. The analyzer now looks for the frequency that explains
  all the peaks, and keeps that one in view when you zoom.
* **The harmonics are numbered in order**, H1, H2, H3 …, each with its frequency and level above the peak. Where there is no room, a list at the top right has them.
  Harmonics above half the sample rate appear at a wrong, lower place; those get their number in brackets.
* New keys in the Spectrum menu: **Auto** (the signal in the middle; again: the signal with its harmonics), **Harmonics** (Off, Numbers, Full), **Zoom** (Detail, Screen).

### Logic analyzer: long captures, and keys to go through them

Asked for by a follower who uses it with a Kingst LA1010: *would it be possible to define a buffer size for capture and use buttons to scroll through the timeline?*
Step by step: [a long capture on the logic analyzer](#a-long-capture-on-the-logic-analyzer-step-by-step).

* **Buffer** is the old Samples setting with more to choose from: 10k to 20M samples, and **max**, which takes as much as the scope has room for (about 30 million in the emulator; that is
  half a minute at 1 MHz). Behind it is the time that it covers.
* **The five keys beside the screen move through the capture:** F1 **Back**, F2 **Forward** (hold: it goes on by itself), F3 **Previous**, F4 **Next** (jump over the quiet stretches to
  where something changes), F5 **Trigger**.
* **A bar under the traces** shows the whole capture: where something happens, where the trigger is, and which part you are looking at.
* **F6** hides the settings, so that the traces have the whole width. Pushing **T/DIV** shows all of the capture, and pushing it again goes back to where you were.
* **RUN/STOP ends a long capture early** and keeps what has come so far.
* **Every byte is decoded.** It used to stop at 20,000 for one capture; in the emulator a capture of 30.6 million samples gave 493,504.
* Capturing again keeps the zoom and the place, so the same part of the signal stays in view.

### A mouse, with a pointer on the screen

Plug a USB mouse into the front port and move it: a pointer appears on the scope's screen. Until now a mouse could only turn the V0 knob with its wheel.
Step by step: [the mouse](#the-mouse-step-by-step).

* **Everywhere the same three rules:** the left button does what you point at, the right button is the **MENU** key, the wheel turns the knob that belongs to the place.
* **Logic analyzer:** the wheel zooms where you point, dragging moves the traces, a click in the bar at the bottom goes to that place, settings are changed with a click on their `<` and `>`.
* **Meters and graphs:** click a setting, a value in its list, or a place on the impedance graph; the wheel zooms there.
* **Spectrum:** a click puts the marker on the nearest peak, the wheel zooms around the pointer.
* **On the normal screen too:** the side menu and its lists, the boxes at the top and at the bottom.

### Also fixed

* **A USB stick is seen again after a dsomod screen.** After the dsomod menu, the logic analyzer, the Terminal or a change of theme the scope did not notice a stick that was plugged in then: no stick sign at the bottom
  right, and **Update** and **Save to USB** did nothing until the scope was switched off and on. Older versions still have this: **switch the scope off and on, with the stick plugged in, before you install an update on them.**
* **A USB keyboard or mouse can be pulled out at any time.** With the dsomod menu or the logic analyzer open, the screen stood still after that until the next key, and the scope was slower.
* **One step of the wheel is one line.** In a list of the scope that was open, a knob step from the web page or from a USB keyboard or mouse went two lines, and the Down key went up.
* **The sample rate at the top is complete again.** In the stock look its first digit was missing after switching on, for example `00.00KSa/s` for `500.00KSa/s`.
* **The box with the trigger's delay goes away again.** It stayed on the screen when the delay had been changed by SCPI or by one of dsomod's screens.
* **A late answer is no longer taken for a 1X probe.** The LCR meter, the voltmeter, the Bode plot, the curve tracer and the calibration checks ask the scope for its Probe setting when they start. Without an
  answer in time they went on as if it were 1X, with every voltage ten times off, or with no samples at all. Now they ask again, and say so if there is no answer.

Full list: [CHANGELOG](CHANGELOG.md#0140-2026-12-20-pre-release-impedance-graph-part-tester-spectrum-zoom).

## What is new in 0.13.0: LCR meter and voltmeter

Two new items under **Utility → Apps**. Both fill the whole screen, like a bench instrument, and close any other measuring screen.

### LCR Meter

For the D models, because it uses the signal generator. It measures capacitors, coils and resistors. All it needs besides three cables is
**one 1 kΩ resistor** (1 %, metal film, any wattage): that one is enough for coils of every size and for most capacitors.

* **One large figure, and it finds out what the part is:** Cp, Ls, Rs and so on, with D or Q, ESR, |Z|, phase, voltage and current.
* **100 Hz to 1 MHz**, 0.2 to 7 Vpp, four resistors from 47 Ω to 100 kΩ. The wiring is drawn on the screen.
* **It says how far off the value can be.** The figure beside the value is worked out for this very reading.
* **It says what would be better.** A small coil at 1 kHz shows a large error and `For a closer reading set Frequency to 1 MHz`;
  with the wrong resistor it names the right one.
* **It does not show a number that cannot be right.** CH1 and CH2 swapped, another signal on the inputs, nothing connected, or a
  coil so small that the leads hide it: the screen says what is wrong and what to do.
* **RUN/STOP** holds a reading, **V0** compares other parts with this one, also in percent, **SAVE** writes a line to the USB stick.

### Voltmeter

For all models. It shows DC, AC or both together for CH1 and CH2, with frequency, minimum, maximum, mean and the difference between the
channels, and finds the range by itself.

### Their own calibration

**Calibrate** (page 3 of the LCR Meter, page 2 of the Voltmeter) takes the scope's own errors out: how CH2 differs from CH1 at each V/div
and frequency, what the cables add, the true value of your resistors, the zero and the gain. Each step says what to connect. Cables and
10X probes have their own sets. Hantek's calibration is not touched.

### How well it measures

| Where | What | Result |
|---|---|---|
| real DSO2D15, 10X probes | a 100 nF capacitor, at 1 kHz | 102.6 nF ± 1.9 %; a handheld LCR meter: about 102 nF |
| | a coil that a handheld LCR meter showed as about 24.4 µH | 25.4 µH ± 2.3 % at 100 kHz, 22.5 µH ± 2.0 % at 1 MHz |
| | a 220 nH coil | no value yet: it needs the Short step first, and the screen says so |
| | CH2 against CH1 | 0.9 to 2.1 % less and 0.33 to 0.40 ns later, taken out since; two runs agreed within 0.25 % |
| emulator, calibrated | 25 parts: 4.7 pF to 1000 µF, 1 µH to 100 mH, 1 Ω to 10 MΩ | all within 1.5 % |
| | voltages from DC to 15 MHz | mostly within 1 %, at worst 2.1 % |

Not done on a real scope yet: a known voltage, and the calibration steps Short, Resistors, Zero and Gain.

### Also fixed

Switching the scope off during a Bode plot or a curve trace no longer leaves the plot's settings (generator on, other V/div) for the next
start.

**Pictures:** [gallery](#lcr-meter-and-voltmeter). **How to use it:** [step by step](#lcr-meter-and-voltmeter-step-by-step) below. Everything else, with every message:
[METER.md](docs/METER.md). Full list: [CHANGELOG](CHANGELOG.md#0130-2026-12-20-pre-release-lcr-meter-and-voltmeter).

## What is new in 0.12.6 and 0.12.5: Auto keeps your smoothing

From the same GitHub issue as 0.12.2 and 0.12.3: pressing **Auto** set **Smooth** and **Spikes** of both channels to Off,
since 0.12.1. The reason was good, the way was not: a low-pass left on for a slow signal turns a fast one into a flat
line. Now Auto works in two steps:

1. It finds and locks the signal with the filters out of the way.
2. The filters come on again by themselves, with the settings you made.

Only a filter that would leave a flat line stays out of the way. A message then says
`Auto: CH1 Smooth paused: would hide the signal`, and the line in the lower left corner of the wave area keeps saying it. The
menu still shows your setting. The filter comes back by itself when the signal fits it again, or at once when you change the
setting.

**0.12.5 did this too strictly, 0.12.6 corrects it.** 0.12.5 took the ringing of a square wave for the signal: with 20 MHz on a
real scope, Low-pass 3 was paused after every Auto, although it lets 29 MHz through. What happens now, seen on that scope
(20 MHz with much ringing, CH1 only):

| Smooth | After Auto |
|---|---|
| Low-pass 3 (up to 29 MHz) | on: a calm 20 MHz wave |
| Low-pass 4 (up to 14 MHz) | on: the wave is lower, and the corner warns `cuts the signal` |
| Low-pass 5 (up to 7 MHz) | paused: a flat line would be left |

CH1 and CH2 are judged apart, and their settings do not touch each other. Tried in the emulator with signals from 1 Hz to 50 MHz,
and on a real DSO2D15 with 500 kHz and 20 MHz. Details: [SMOOTHING.md](docs/SMOOTHING.md#after-auto). Full list:
[CHANGELOG](CHANGELOG.md#0126-2026-12-19-pre-release-auto-no-longer-pauses-a-filter-that-fits).

## What is new in 0.12.4

**Menu items that did nothing work again.** In 0.12.2 and 0.12.3, most of what dsomod adds to phoenix's menus was
shown but did not react: Smooth, Spikes and Level in CH1 and CH2, Auto Level, Sensitivity, Align and Qualify in
Trigger, Logic Analyzer and D0-D7 in Decode, Theme and the others in Display, Bode Plot and the Arb items in Wave
Gen, Logger in Measure, Harmonics in Math. Only Utility, with Apps and System, and Quick Save worked. The cause was
a wrong count of phoenix's own menu items, made in 0.12.2. If you have one of these two versions, please update.

**The Kingst LA1010 is set up on the scope alone.** No script and no Linux PC any more. In short (every button and
message is in [Kingst LA1010, step by step](#kingst-la1010-step-by-step)):

1. Download **KingstVIS for Linux** from [Kingst](http://www.qdkingst.com/en/download) on any computer and copy that
   one file, without unpacking it, to a USB stick.
2. Put the stick in the scope and open **Decode → Logic Analyzer**. dsomod takes the two files the analyzer needs
   out of it and shows how far it is.
3. When it says so, swap the stick for the LA1010 and press **RUN**. This is needed only once.

The setup was tried with Kingst's real download (KingstVIS 3.6.6), but in the emulator and with a virtual analyzer:
when this was written, nobody had used the driver with a real LA1010; since then
[one owner has](docs/LOGIC_ANALYZER.md#kingst-la1010-experimental), and it works. Details, messages and how to report:
[LOGIC_ANALYZER.md](docs/LOGIC_ANALYZER.md#kingst-la1010-experimental). Full list:
[CHANGELOG](CHANGELOG.md#0124-2026-12-19-pre-release-menu-items-work-again-la1010-setup-on-the-scope).

## What is new in 0.12.3: Kingst LA1010 (experimental)

The fourth request from the same GitHub issue: the **Kingst LA1010**, a 16-channel USB logic analyzer. dsomod
0.12.3 reads eight of its channels, D0–D7, on the scope's front USB port, everywhere the cheap FX2 analyzers
already work: **Decode → Logic Analyzer** (trigger, UART, I2C and SPI decoding, `.sr` files for PulseView), the
lanes beside CH1 and CH2, and the web page's Logic tab. One old fault went with it: closing the Logic Analyzer
screen no longer resets the lanes' settings.

**When it was published it had never been connected to a real LA1010** (with 0.12.6 [one owner has done that](docs/LOGIC_ANALYZER.md#kingst-la1010-experimental), and it works).
The driver follows what sigrok's open `kingst-la2016` driver documents about the device, and sigrok itself lists the LA1010 as untested. It was tested only against a virtual
LA1010 in the emulator, written from the same source: 1.35 million samples there had no error, which shows that
dsomod follows that description, not that the description is right.

The analyzer needs two files of Kingst's, once; [0.12.4](#what-is-new-in-0124) gets them without a PC tool.

What to expect: rates from 20 kHz to 16 MHz, not the 100 MHz on the box, because the LA1010 has no memory and the
scope's USB port has to keep up; how fast that is on a real scope is not known, so start with 1 MHz. Triggering is
in software. The steps in detail, the limits, and how to report what you find:
[LOGIC_ANALYZER.md](docs/LOGIC_ANALYZER.md#kingst-la1010-experimental).

## What is new in 0.12.2: follower requests

A user of a first-revision DSO2D15 wrote in a GitHub issue after using 0.10 to 0.12, with a photo of the
smoothing note written over the measurement table. 0.12.2 does three of their four requests; everything
in 0.12.1 stays as it was. Tried in the emulator only (2026-12-19), installed as a package over 0.12.0,
with screenshots; not yet on a scope.
Full list: [CHANGELOG](CHANGELOG.md#0122-2026-12-19-pre-release-follower-requests).

### Notes no longer cover the measurements

The notes in the lower corners of the wave area (the smoothing note such as `CH1 Low-pass 4: up to 18 kHz`,
a plugin's measure lines) kept 30 pixels above the bottom. That cleared the row of measurement boxes, but
**Statistics** and **All Measure** are taller, and the note was drawn over their rows. Now the notes stand
above whatever phoenix shows there, as high as it is:

| phoenix shows | Height | Where the note goes |
|---|---|---|
| the row of boxes | 25 px | above the boxes, as before |
| **Statistics** | 30 px for the heading and each box | above the heading row |
| **All Measure** (one channel's table) | 200 px | above the table |

The height is worked out from phoenix's own state, by the same rule as phoenix's drawing, not from a list
of cases: whatever phoenix shows, the note follows. In the emulator all three were checked with the
smoothing note on.

### Statistics with the digits the values hold

**Measure → Statistics** wrote every number with two decimals at most and dropped the zeros at the end, so
a steady 10 kHz was `10KHz` in every column, and the mean of a thousand values had no more digits than one
value. The spectrum analyzer shows 6 digits because it measures far longer; the statistics now do the same
with what they have: each number goes on down to its own uncertainty, from the spread phoenix already keeps
for the box.

| Column | Its uncertainty |
|---|---|
| Cur, Max, Min (one value) | Rmse, or half of Max − Min when that is larger |
| Avg (the mean of Count values) | Rmse / √Count |
| Rmse | Rmse / √(2 Count) |

- The last digit shown is the first digit of the uncertainty. So the more values Avg has, the more digits it
  shows, and a value that wanders shows only what it holds.
- Never fewer digits than phoenix: no spread (the same value every time), one value, or an uncertainty of
  0.01 of the unit or more give phoenix's own text.
- At most 6 significant digits for times and frequencies, which come from a crystal clock, and 4 for volts
  and percents: the 8-bit ADC's gain is good to a few percent, so a 4th digit says how steady a voltage is,
  not how right.
- One rule for every item and unit; nothing is set per frequency. The units and spelling are phoenix's
  own, written by phoenix's own routine.

In the emulator, with the frequency stepped between 999, 1000 and 1001 Hz (1774 values), Freq read
Avg `999.996Hz` and Max `1.001KHz` (phoenix alone writes Max as `1KHz`), while Cur stayed `999Hz`:
one value is only good to 1 Hz. With a steady signal every column stayed phoenix's text. Details:
[MEASUREMENTS.md](docs/MEASUREMENTS.md#statistics-the-digits-the-values-hold).

### Utility: Apps and System on page 1

**Utility** page 1 is now **Language, Sound, Apps, System, Update**; page 2 is **Pass/Fail, System Info,
Calibrate, FrontPanel Selftest, Legal Information**. Until 0.12.1 Apps and System were the last two items
of page 2. phoenix tells its own items apart by number, so moving ours in front of its items would have
renumbered them; dsomod gives phoenix's items their stock numbers back, and in the emulator each of them
still did its own job (Update asked for the stick, Calibrate opened its prompt, Sound switched).
Menu files have a new key for this, `after = N`
([NATIVE_UI_INTEGRATION.md](docs/NATIVE_UI_INTEGRATION.md#adding-an-item)).

### The fourth request

Support for the Kingst LA1010 logic analyzer was not in 0.12.2. It came with
[0.12.3](#what-is-new-in-0123-kingst-la1010-experimental), as an experiment.

## What is new in 0.12.1

0.12.1 is the first version made on a real scope. The owner of a DSO2D15 connected it to the network,
fed it known signals (an Si5351 generator from 10 to 300 MHz, the scope's own generator, both probes on
one pin, then swapped) and reported what looked wrong; each fix was installed on that scope and measured
there, mostly from the scope's own numbers over SCPI and its memory, not from screenshots. The numbers
below are from that scope. Full list: [CHANGELOG](CHANGELOG.md#0121-2026-12-18-pre-release).

### Two signals that are not in step: Align Independent

**Trigger → Edge → Align → Independent.** With two unrelated signals (CH1 10 MHz, CH2 7 MHz) only the
trigger's source stands still on a normal scope; the other runs across the screen. In this mode the other
channel is drawn from its own edge next to the trigger, found in software between the samples, with its own
level, the slope set and a band from its noise. With **Average** each record is moved to its own edge before
it is added.

- The samples are not changed, only where they are drawn. The delays between the channels (FRR, FFF, …) are
  worked out where the edges really were, so they read as in the normal mode (−58.9 to +56.4 ns against
  −58.8 to +56.5 ns); with Average they have no value.
- The screen says it once: "Independent: the time between channels is not real". **Hardware**, the default,
  is Hantek's own way.
- Measured: CH2's edge moved 0.12 px from shot to shot (29 px in Hardware) at 50 ns/div, 0.00 px at 10 ns/div,
  0.02 to 0.06 px at 200 ns/div and 1 µs/div, and at most 0.13 px with Average 16, other horizontal positions,
  Normal with a 1 s holdoff and Single. A 7 MHz sine, a 2 MHz pulse and a 1 MHz triangle from the generator, and 1 kHz and
  10 kHz at 200 and 20 µs/div next to CH1's 10 MHz, stood still too.
- Behind it, a trigger in software (`strig.h`): rising, falling or either edge, hysteresis, glitch rejection,
  slow edges placed by a line through up to 64 samples, the place between samples by a line or a sinc.
  Analysis, limits and tests: [docs/TRIGGER_ENGINE.md](docs/TRIGGER_ENGINE.md).

### The trigger

- **Holdoff works past 147.6 ms.** Hantek's software multiplies picoseconds by 125 MHz in 64-bit integers,
  which wraps round there: 1 s became 115 ms and 5 s 130 ms on the scope, so a long holdoff did almost
  nothing, as owners reported. dsomod writes the right count, up to 34 s: 1 s now gives 1.0 captures a
  second and 5 s 0.22 in Normal (6.5 before). Auto still captures without a trigger, as it should
  ([docs/TRIGGER_ENGINE.md](docs/TRIGGER_ENGINE.md#holdoff)).
- **Trigger → Sensitivity → Auto**: the band around the level grows as wide as the noise on the edge needs,
  learned from the records and from what the trigger and the counter did, at most 0.8 of the signal past the
  level. A 1 kHz sine with ±0.3 V of a 10 MHz square on it was half a period off in 10 to 16 of 21 to 27
  captures, the "180° jumps" owners report; with Auto in none. The channel that is not the source gets the
  same for its frequency counter ([docs/TRIGGER.md](docs/TRIGGER.md#auto)).
- **The trace stands still at the trigger.** Each record is placed by where the signal crosses the level between
  two samples: a 50 MHz edge moved by 0.43 ns rms at 50 ns/div and 0.48 with Average, now by 0.01 ns or less
  ([docs/TRIGGER.md](docs/TRIGGER.md#horizontal-jitter)).
- **Auto locks with two different signals**: the slowest signal becomes the source and decides the time base,
  and the level goes where a wave has no second hump
  ([docs/TRIGGER.md](docs/TRIGGER.md#auto-with-two-signals-dsomod)).
- The trigger level's marker is a ring with T in its source's colour; over a channel's marker one mark shows
  both, `2T` (it was always yellow and hid CH2's number).

### Measurements

- **One rule for the frequency counter and the screen.** The FPGA's counter compares every sample at the full
  rate; the screen has some of them. dsomod counts the screen's crossings of the counter's own level and band
  and compares: when the counter counts far more, it counts noise and Sensitivity Auto widens its band; when
  they agree, FREQ and PERIOD may show the counter where the screen alone cannot say (less than a period on
  the screen, or a ripple on a slower wave). A 10 kHz sine with another signal coupled in read `*****` at
  5 µs/div (the counter 0 to 308 kHz); now 10.00 kHz every second at 2, 5 and 20 µs/div
  ([docs/MEASUREMENTS.md](docs/MEASUREMENTS.md#the-counter-against-the-frame)).
- **The frequency is right at every time base, on both channels.** Hantek's software starts the counters only
  for the DVM or Auto, so 50 MHz read 10.85 kHz at 10 µs/div; both counters now run all the time.
- **Near and above 200 MHz**: 180 MHz reads 180.00 MHz at every time base (170 to 189 before, the trigger's
  counter 109 MHz), RISE 1.7 to 2.05 ns. Above 200 MHz with both channels on, a note says what the scope cannot
  tell ("240 MHz, or 260 MHz"); 250 MHz is the limit with two channels.
- **A wave with a second hump** (50 MHz with 100 MHz on it) no longer reads 100 MHz; mixed waves read right or
  `*****`, never a chance value.
- **VTOP, VBASE, VAMP, OVERSHOOT** are right for waves with overshoot; **RISE and FALL** from 0.64 divisions
  on (1.8 before); **channel delays** no longer jump by a period; **the DVM's frequency** is a two-second mean.
- **Wrong values from the FPGA are gone**: about one register read in fifteen lost its first bits (1000 read
  as 808); none in 1000 reads now ([docs/STOCK_ISSUES.md](docs/STOCK_ISSUES.md#wrong-values-from-the-fpga)).
- **Numbers stand still**: a changing value keeps its decimals, unit and place, on the screen and on the web page.
- The web page, the Logger and MQTT no longer show 0 for a measurement Hantek's software did not work out.

### Look and the rest

- **Display theme Amber Phosphor** (Display → Theme → Amber/Green): an old bench scope on graphite, CH1 in
  orange amber, CH2 in phosphor green, tuned on the scope's own panel
  ([docs/THEME_SPECIFICATION.md](docs/THEME_SPECIFICATION.md)).
- WiFi gets its address back after the adapter was gone for a second; the generator's box, the trigger level
  and the markers follow changes over SCPI and from the web page; the clock in the status bar runs again.

### Found about the hardware

- The generator's output falls with the frequency: 62 % at 10 MHz, 30 % at 25 MHz.
- The sampling clock wanders by ±0.26 ns at about 1.48 MHz; CH2 passes half of what CH1 does at 150 MHz
  ([docs/KNOWN_ISSUES.md](docs/KNOWN_ISSUES.md#what-the-hardware-does)).
- Each channel shows an edge about 1 ns later at 5 V/div than at 2 V/div; at the same V/div the two channels
  are within 1 ns of each other, with both probes on one pin ([docs/TRIGGER_ENGINE.md](docs/TRIGGER_ENGINE.md#on-the-real-scope)).

### Not done yet

- **Alternate trigger** (the source changing from capture to capture): not built; it needs a test on the scope
  first ([docs/TRIGGER_ENGINE.md](docs/TRIGGER_ENGINE.md#alternate-trigger)).
- Two slow independent sources were not tried (the test bench has one generator for low frequencies).
- At 50 ns/div the screen holds 0.7 µs of a 10 kHz sine: there FREQ of that channel is what Hantek's
  software makes of the ripple on it.
- The package was not installed as a package on the real scope; its files were, one by one.

## What is new in 0.12.0

New since 0.11.0, tested in the emulator only:

- **A smoother and quicker picture.** With two measurements on the screen 30 captures a second
  in place of 19 and more than a quarter of the CPU free, where nothing was left. Frames come at
  even intervals, and nothing is drawn or worked out under a screen that covers it
  ([docs/PERFORMANCE.md](docs/PERFORMANCE.md), [the numbers](docs/BENCHMARKS.md#0120-against-0110-emulator-2026-12-14)).
- **Less noise in a trace.** CH1 and CH2 menus, page 2: a low-pass, a filter that keeps peaks, one
  that keeps edges, each in five levels, and a spike remover. The screen says which bandwidth
  is left ([docs/SMOOTHING.md](docs/SMOOTHING.md)).
- **Spectrum analyzer up to 500 MHz** from the scope's menu (Apps → Spectrum → `Range`), and six
  to seven times as many spectra a second. Above the scope's bandwidth the levels read low
  ([docs/SPECTRUM_ARCHITECTURE.md](docs/SPECTRUM_ARCHITECTURE.md#native-and-extended)).
- **Lists in the menus.** An item with three values or more opens a list: turn V0, push it to choose.
- **One screen at a time**: opening a dsomod screen closes the one that would disturb it.
- **Web page:** arrows beside the knobs, clicks only, and new pictures for the screens.

## What is new since 0.1.0

The release before 0.11.0 was 0.1.0, the network firmware. The versions in between were never
released on their own. The full list is in the [CHANGELOG](CHANGELOG.md). **Nearly all of it was
tested in the emulator only.**

| Area | New |
|---|---|
| **Menus** | the instruments are under **Utility → Apps**, the scope itself under **Utility → System**. C models do not show items that need the signal generator. Leaving the dsomod menu goes back to the scope without a reboot |
| **Instruments** | spectrum analyzer, Bode plot, harmonics, logic analyzer, measurement logger, arbitrary waveforms |
| **Measurements** | frequency, period, widths, duty cycle and edge times are exact for fast signals: within 0.1 % from 50 to 449 MHz, where Hantek's software is up to 26 % off. A note says when the sample rate is too slow. Amplitude above the bandwidth still reads low, as on any scope ([docs/MEASUREMENTS.md](docs/MEASUREMENTS.md)) |
| **Trigger** | the trigger keeps working after a V/div change; **Auto Level** finds a signal the level misses; **Sensitivity** for small or noisy signals ([docs/TRIGGER.md](docs/TRIGGER.md)) |
| **Freezes and keys** | a freeze and two crashes of Hantek's software while a record is read are fixed, and no key press is lost any more. A watchdog restarts the scope application when it crashes or hangs |
| **Look** | display themes, and a boot splash and dsomod menu in the same style; `Stock` keeps Hantek's look |
| **Web page** | the scope's front panel with working knobs and keys, **Screens** with every function one click away, and tabs for the record, the spectrum, arbitrary waveforms and the logic analyzer; a generator sweep; a Python SDK |
| **Network** | the clock from the internet with a time zone, `.local` name, more WiFi and Ethernet drivers, optional HTTPS, a list of addresses that may connect, a password for SCPI. The web page wants a password of your own |
| **Terminal** | a root shell on the scope's screen (Ctrl+Alt+T on a USB keyboard) and on the web page, with a list of what runs (`dsomod top`); the web server can be turned off from the scope's menus ([docs/TERMINAL.md](docs/TERMINAL.md)) |
| **Safety** | a safe mode and a boot menu, an install that survives a power cut, a check of the model and the free space before anything is written, and packages to restore from a backup, calibrate the generator and fix the USB port |
| **Off by default** | audio analyzer, offline SDR, curve tracer, segmented memory, analog TV, external module, MQTT, plugins ([docs/EXPERIMENTAL.md](docs/EXPERIMENTAL.md)) |

## Gallery

### On a real scope

| | |
|---|---|
| ![Front of a DSO2D15 with the spectrum analyzer on its screen](gallery/dso2d15-spectrum.jpeg) | ![A DSO2D15 above a workbench, its probe on a Si5351 signal generator](gallery/dso2d15-spectrum-bench.jpeg) |
| DSO2D15 with 0.11.0: the spectrum analyzer from 0 to 150 MHz, a WiFi dongle in the front port | The same scope at work, measuring a Si5351 signal generator |
| ![DSO2D15 with a WiFi dongle in the front USB port](gallery/dso2d15-wifi-dongle.jpeg) | ![The web page of version 0.1.0 in a browser](gallery/web-ui-live-screen.jpeg) |
| DSO2D15 on WiFi, with a USB dongle in the front port | The web page of 0.1.0, as on the `main` branch; the present one is [below](#the-web-page) |

### LCR meter and voltmeter

New in 0.13.0. The first four are screenshots of a **real DSO2D15** (theme Amber Phosphor, 10X probes, one 1 kΩ resistor), taken on 2026-12-19.
The last two are from the [emulator](#qemu-emulator) (theme Ocean Blue).

| | | |
|---|---|---|
| ![LCR Meter showing 102.6 nF with an estimated error of 1.9 percent](gallery/scope-lcr-capacitor.png) | ![LCR Meter showing 25.36 µH at 100 kHz with an estimated error of 2.3 percent](gallery/scope-lcr-coil.png) | ![LCR Meter showing 34.8 µH at 1 kHz with an estimated error of 49 percent and an advice](gallery/scope-lcr-advice.png) |
| Real scope: a 100 nF capacitor at 1 kHz. A handheld LCR meter showed about 102 nF | Real scope: a small coil at 100 kHz. The handheld meter showed about 24.4 µH | Real scope: the same coil at 1 kHz, where it is nearly all wire. The error shown is ± 49 %, and the meter asks for 1 MHz |
| ![Table of how CH2 differs from CH1 at each V/div](gallery/scope-lcr-calibration.png) | ![LCR Meter with the message to check the wiring](gallery/scope-lcr-wiring.png) | ![Voltmeter with 1.467 V on CH1 and 1.471 V on CH2](gallery/scope-voltmeter.png) |
| Real scope: calibration, how CH2 differs from CH1 at each V/div | Emulator: the inputs get another signal. The meter asks to check the wiring and shows no value | Emulator: the voltmeter on DC+AC, a 3 Vpp sine on 1 V DC |

### On the scope's screen

Screenshots from the [emulator](#qemu-emulator) with version 0.11.0 and test signals, in the theme
Ocean Blue. They show what the screens look like, not what a real scope measures.

| | | |
|---|---|---|
| ![The Apps side menu beside two waveforms](gallery/scope-apps-menu.png) | ![Spectrum of a square wave with a peak table](gallery/scope-spectrum-peaks.png) | ![Spectrum with three markers](gallery/scope-spectrum-markers.png) |
| **Utility → Apps**: the instruments in one menu | Spectrum with the peak table (10 MHz square wave) | Markers, one of them relative to the first |
| ![Spectrum above a waterfall](gallery/scope-spectrum-waterfall.png) | ![Density display of a drifting tone](gallery/scope-spectrum-density.png) | ![Tracking generator curve of a low-pass filter](gallery/scope-spectrum-tracking-generator.png) |
| Waterfall: a tone that moves up and down | Density: how often each level occurs | Tracking generator: a low-pass filter (D models) |
| ![EMI pre-scan with limit lines and a peak table](gallery/scope-spectrum-emi.png) | ![Constellation, vector, eye and spectrum of a QPSK signal](gallery/scope-spectrum-vsa.png) | ![Bode plot with gain and phase](gallery/scope-bode.png) |
| EMI pre-scan with limit lines; the line at the bottom warns of a clipped input | VSA: a QPSK signal, computed on a PC and loaded from a file | Bode plot: gain and phase of a low-pass filter (D models) |
| ![Harmonics table over a square wave](gallery/scope-harmonics.png) | ![Waveforms with the line of the running logger](gallery/scope-logger.png) | ![Eight digital channels with UART decoding](gallery/scope-logic-analyzer.png) |
| Harmonics: THD and H2 to H10 of a square wave | Logger: a row to the USB stick every second | Logic analyzer: 8 channels, UART decoded |
| ![Output of dsomod fetch in the terminal](gallery/scope-terminal-fetch.png) | ![Output of dsomod top in the terminal](gallery/scope-terminal-top.png) | ![First page of the dsomod menu](gallery/scope-dsomod-menu.png) |
| Terminal on the scope: `dsomod fetch` | `dsomod top`: what runs, with processor time and memory | The dsomod menu |
| ![Network page of the dsomod menu](gallery/scope-dsomod-network.png) | ![Overclock page of the dsomod menu](gallery/scope-dsomod-overclock.png) |  |
| dsomod menu → Network, with example settings | dsomod menu → Overclock: read [the limits](#overclocking-safe-limits) first |  |

The side menus that are new, or have new items:

![Eight side menus: Utility, Apps, Spectrum, three pages of System, Display and Trigger](gallery/scope-menus.png)

The themes, all with the same two signals. From the top left: Stock (Hantek's look), Ocean Blue,
Neon Lab; Candy Scope, Spectrum HD, Retro CRT; Amber Classic, Daylight, Stacked Lanes.

![Nine pictures of the same waveforms, one for each theme](gallery/scope-themes.png)

### The web page

In a desktop browser, from the same emulator.

| | |
|---|---|
| ![Web page with the front panel of the scope](gallery/web-front-panel.png) | ![Web page with spectrum and waterfall](gallery/web-spectrum.png) |
| **Scope**: the front panel with working keys and knobs; below it every screen, one click away | **Spectrum**: the scope's spectrum analyzer with a waterfall |
| ![Web page with a record, its values and its FFT](gallery/web-analyzer.png) | ![Web page with logic channels and a decoded list](gallery/web-logic.png) |
| **Analyzer**: the record, its values and its FFT | **Logic**: capture, UART and I2C decoded |
| ![Web page with a chart of the frequency over time](gallery/web-logger.png) | ![Web page with the arbitrary waveform editor](gallery/web-arb.png) |
| **Logger**: measurements over time | **Arb**: make a waveform and write it to the generator (D models) |
| ![Web page with the SCPI console](gallery/web-scpi.png) | ![Web page with a root shell](gallery/web-terminal.png) |
| **SCPI** console with a list of commands | **Terminal**: a root shell in the browser |

## Features

### In the scope's own menus

New features go into phoenix's own side menus, so the scope keeps Hantek's interface
(phoenix is the name of Hantek's scope application). **Tested in the emulator only, not yet
on a real scope**, unless it says otherwise in
[docs/IMPLEMENTATION_STATUS.md](docs/IMPLEMENTATION_STATUS.md).

| Where | What |
|---|---|
| **Utility → Apps** | the instruments in one menu: Spectrum, Logic Analyzer, LCR Meter, Impedance, Part Tester, Voltmeter, SDR, Camera, Bode Plot, Harmonics, Logger, Quick Save |
| **Apps → SDR** | a radio receiver from 5 kHz to 250 MHz: FM radio with station names and texts, narrow FM, AM, USB, LSB, CW; the sound in pieces on the web page or the USB stick ([docs/SDR.md](docs/SDR.md)) |
| **Apps → Camera** | a USB microscope camera on the front port, live on the LCD: freeze, zoom, turn, save ([docs/CAMERA.md](docs/CAMERA.md)) |
| **Apps → LCR Meter** | capacitors, coils and resistors through a resistor you know, with the estimated error of each reading and its own calibration (D models, [docs/METER.md](docs/METER.md)) |
| **Apps → Impedance** | a part's impedance from 20 Hz to 10 MHz as a graph, with its resonances and their Q (D models, [docs/METER.md](docs/METER.md#impedance-graph)) |
| **Apps → Part Tester** | names the part between the leads: resistor, capacitor with ESR, coil, diode, LED, zener; pins, gain and threshold of a transistor (D models, [docs/METER.md](docs/METER.md#part-tester)) |
| **Apps → Voltmeter** | DC, AC and DC+AC volts of both channels in large figures, with min, max, mean and frequency ([docs/METER.md](docs/METER.md#voltmeter)) |
| **Apps → Spectrum**, **Math → Spectrum** | [spectrum analyzer](docs/SPECTRUM_ARCHITECTURE.md) that shows more the closer you zoom in, with the harmonics numbered: spectrum, waterfall, density, peak and marker tables, channel power, OBW, ACPR; a tracking generator (D models), an EMI pre-scan (not a compliance measurement), VSA |
| **Wave Gen → Bode Plot** | sweeps the generator and plots a circuit's gain and phase, CH2 against CH1 (D models, [docs/BODE.md](docs/BODE.md)) |
| **Math → Harmonics** | THD, THD+N and the harmonics 2 to 10 of a channel ([docs/HARMONICS.md](docs/HARMONICS.md)) |
| **Decode → Logic Analyzer** | 8 digital channels from a cheap USB logic analyzer (Cypress FX2, "Saleae Logic" clones; Kingst LA1010, experimental) on the front port: UART, I2C and SPI decoding, `.sr` files for PulseView ([docs/LOGIC_ANALYZER.md](docs/LOGIC_ANALYZER.md)) |
| **Measure → Logger** | the measurements on the screen to a CSV file on the USB stick, a row every 1 to 60 s ([docs/LOGGER.md](docs/LOGGER.md)) |
| **Measure** | FREQ, PERIOD and the other time measurements are exact for fast signals too (phoenix alone is up to 25 % off at 200 MHz); a note says when the sample rate is too slow to show the real wave ([docs/MEASUREMENTS.md](docs/MEASUREMENTS.md)) |
| **Wave Gen → Arb Shape, CH1 to Arb, USB to Arb** | fill ARB1 to ARB4 from the scope: 12 shapes, one period of CH1, or a CSV file (D models, [docs/AWG.md](docs/AWG.md)) |
| **Trigger → On V/div, Auto Level, Sensitivity** | the level stays right when the V/div changes, finds a signal it misses, and can be finer or calmer ([docs/TRIGGER.md](docs/TRIGGER.md)) |
| **Save/Recall → Quick Save** | the whole record to the USB stick, for a PC to turn into CSV ([docs/QUICK_FETCH.md](docs/QUICK_FETCH.md)) |
| **Display → Theme, Wave Look, Grid Style** | display themes and how traces are drawn; `Stock` is Hantek's look ([docs/THEME_SPECIFICATION.md](docs/THEME_SPECIFICATION.md)) |
| **Utility → System** | the dsomod menu (below), Network on or off, the web server on or off, address, clock and time zone ([docs/CLOCK.md](docs/CLOCK.md)), USB devices, the flash's health, calibration checks ([docs/CALIBRATION.md](docs/CALIBRATION.md), [docs/GENCAL.md](docs/GENCAL.md)), a report of what dsomod changed in phoenix ([docs/PHOENIX_HOOKS.md](docs/PHOENIX_HOOKS.md#check-list-and-boot-report)) |

Without any setting:

- A **watchdog** starts the scope application again if it crashes or hangs, and a **safe
  mode** starts the scope without dsomod when a start failed several times
  ([docs/RECOVERY.md](docs/RECOVERY.md)).
- A **USB keyboard or mouse** on the front port works the front panel: F1–F5 for the side
  keys, letters for the menus, arrows for the knobs; since 0.14.0 the mouse has a pointer on the
  screen ([step by step](#the-mouse-step-by-step), [docs/USB_INPUT.md](docs/USB_INPUT.md)).
- A **Terminal**, a root shell on the scope's screen: Ctrl+Alt+T on a USB keyboard, or the dsomod
  menu → Terminal; also a tab on the web page. `dsomod top` shows what runs on the scope
  ([docs/TERMINAL.md](docs/TERMINAL.md)).

**Experiments** are off until you turn them on in the dsomod menu → Tools → Features or on
the web page ([docs/EXPERIMENTAL.md](docs/EXPERIMENTAL.md)): an audio analyzer, an offline
SDR receiver and analog TV decoder on the web page, a curve tracer with the generator,
segmented memory, an ESP32 or RP2040 module on USB or Wi-Fi, an MQTT client, and plugins
that add menu items, SCPI commands, measurements and web page parts
([docs/PLUGINS.md](docs/PLUGINS.md)).

What is done and what is planned: [docs/IMPLEMENTATION_STATUS.md](docs/IMPLEMENTATION_STATUS.md),
[docs/ROADMAP.md](docs/ROADMAP.md).

### dsomod menu (on the scope)

A full-screen menu for settings. To open it, do one of these:
- hold the **MENU** key for 3 seconds;
- choose **Utility → System → dsomod Menu**;
- plug in a USB stick that has an empty file named `dsomod_menu` in its root.

The scope application stops while it is open. Leaving it starts the application again (about
10 seconds); the scope reboots only when you changed something that needs it.

| Control | Action |
|---|---|
| V0 knob | select |
| H-position knob | change a value |
| V0 push | enter |
| MENU | back |

The menu has these pages:
- **Tools**
  - full system backup to USB, and restore from one;
  - logs and system info to USB;
  - back USB port: USBTMC with the serial console, with network (ECM or RNDIS), or alone;
  - reset the scope's UI settings;
  - display colours (CH1, CH2, Math, grid, background);
  - features on or off, and the plugins (on, off, remove, install from USB);
  - boot report: how the last starts went;
  - reboot.
- **Network**: status (SSID, IP, signal, SSH, web address and password), on/off,
  reconnect, import settings, the log.
- **System info**: shows the serial number, so mind that before you share a photo of it.
- **Overclock**: the profiles stock, mild and strong, or CPU from 408 MHz (stock) up to
  720 MHz and DDR PLL from 312 MHz (stock) up to 408 MHz; a stability test. Read
  [the safe limits](#overclocking-safe-limits) first.

### Overclocking: safe limits

> [!WARNING]
> The limits below come from community reports on the EEVblog forum (DavidAlfa and other
> owners). They are not guarantees: every chip is different.
>
> | | Stock | Safe limit | Risky |
> |---|---|---|---|
> | **CPU** | 408 MHz | **648 MHz** | 672–720 MHz: often freezes |
> | **RAM** (DDR PLL) | 312 MHz | **stock**; at most 336 MHz | 360 MHz and up: crashes, mostly from a cold start |
>
> The RAM clock is half the DDR PLL value: 156 MHz stock, 168 MHz at 336.

- **The gain is small.** Sampling runs in the FPGA, so overclocking only makes the menus
  and the screen respond faster.
- **RAM errors are the dangerous ones.** A CPU that is too fast usually just freezes.
  RAM errors can corrupt data silently, and the scope may write that data to flash.
- **Go up one step at a time.** Use the scope for a while at each step, because a freeze
  can come minutes later. Test RAM changes from a cold start, for example in the morning.
- **Profiles.** **Profile** in the menu sets both clocks at once. None of them changes the
  RAM clock: a RAM step stays your own choice.

  | Profile | CPU | RAM (DDR PLL) | Why |
  |---|---|---|---|
  | stock | 408 MHz | 312 MHz | Hantek's clocks |
  | mild | 552 MHz | 312 MHz | 4 steps (96 MHz) under the safe limit |
  | strong | 648 MHz | 312 MHz | the safe limit from the table above |

  Any other setting shows as `custom`.
- **Use the menu's options to test:**
  - **Apply now** applies the setting until the next power-off.
  - **Stability test (60 s)** checks the clocks that run now: integer work with known
    answers, and RAM patterns written and read back. An error puts the stock clocks back
    at once. A pass only means no error was seen in that minute, not that the clock is
    stable.
  - **Save + enable at boot** applies it 30 s after every start.
- **Trial starts.** After **Save + enable at boot**, the next 3 starts are trials. In each,
  the overclock waits until the [boot counter](docs/RECOVERY.md#the-boot-counter) has
  confirmed the start (phoenix up and stable), then runs the stability test in the
  background. It turns overclocking off if:
  - the test finds an error (the stock clocks come back at once);
  - the start ends within 10 minutes, by a crash or a power-off.

  So keep the scope on for at least 10 minutes in each of the 3 trial starts. After them,
  the setting is confirmed and only the first 2 minutes of a start are watched.
- **Menu warnings:** CPU steps above 648 MHz are shown in yellow, and RAM steps above
  336 MHz show a warning. When the failsafe turned overclocking off, the Overclock page
  says why.
- **The failsafe cannot catch everything.** Once a setting is confirmed, a crash within
  120 s of applying it still turns overclocking off at the next start; a later freeze
  is not caught.
- **To skip overclock at boot**, put an empty `DISABLE_OC` file on a USB stick.
- **From the command line:** `dsomod oc status`, `dsomod oc profile [NAME [boot]]`,
  `dsomod oc test [SECONDS]`, `dsomod oc stock`. The timings (`BOOT_DELAY`,
  `STABLE_SECS`, `TRIAL_SECS`, `TEST_SECS`, `CONFIRM_WAIT`) are in
  `/etc/dsomod/oc.conf`.
- **Tested in the emulator only.** The emulator models the clock registers (not a faster
  CPU), so the profiles, the trial starts, the failsafe (a start cut short, a failed test)
  and the menu were checked there. Whether a profile runs on your scope is not known until
  you try it.

### Network (needs the network kernel)

The stock kernel has no TCP/IP, so networking needs `dso3kb_dsomod_kernel_net.upk`.

- **Tested WiFi adapter:** TP-Link **TL-WN722N v1** (Atheros AR9271). This is the only
  adapter tested so far. Versions v2 and v3 of the TL-WN722N use a Realtek chip and do
  not work.
- **More WiFi drivers** (no adapter tried yet): Ralink RT5370, Realtek
  RTL8188CUS/RTL8192CU/RTL8192EU/RTL8723AU/RTL8723BU (`rtl8xxxu`), MediaTek MT7601U.
- **USB Ethernet:** drivers for ASIX, AX88179, Realtek r8152 and CDC Ethernet adapters are
  included. So far they are tested only in the emulator, not with a real adapter.
- **Settings** are read from a `dsomod_wifi.txt` file on a USB stick: WPA2, DHCP or a static
  IP. The scope can also create its own access point (`MODE=ap`).
- **SSH:** `ssh admin@<ip>`. Root can log in with a key only.
- **Web UI** at `http://<ip>/`:
  - the scope's front panel, with its keys and knobs where they are on the scope (‹ and ›
    turn a knob, its middle pushes it); the menu buttons on the live screen can be clicked as well;
  - **Screens**: every screen and function in one place, one click each, with a search:
    the spectrum screens, the instruments, the scope's own views (FFT, X-Y, zoom,
    decoders) and every item dsomod or a plugin adds to the menus;
  - Run/Stop, Single and AutoSet;
  - settings panel (channels, timebase, trigger, acquisition);
  - signal generator panel (D models) with modulation, bursts and, unlike Hantek's own
    menus, a frequency sweep;
  - live measurements;
  - SCPI console;
  - full-screen view for a monitor or TV (`http://<ip>/?view`);
  - screenshots, the colour editor and the dsomod menu;
  - **Analyzer**: the record in the browser, zoom to single samples, cursors,
    FFT with a waterfall, virtual channels (`CH1*CH2`, `integ(CH1)`, ...), CSV and a
    report ([docs/WEB_ANALYZER.md](docs/WEB_ANALYZER.md));
  - **Spectrum**: the scope's own spectrum analyzer: settings, markers, waterfall, results
    ([docs/SPECTRUM_ARCHITECTURE.md](docs/SPECTRUM_ARCHITECTURE.md#the-web-pages-spectrum-tab));
  - **Arb** (D models): draw or edit the generator's arbitrary waveforms and write
    them to ARB1–ARB4 ([docs/AWG.md](docs/AWG.md#web-editor));
  - **Logic**: capture with the USB logic analyzer, decode UART, I2C and SPI in the
    browser, save `.sr` for PulseView ([docs/LOGIC_ANALYZER.md](docs/LOGIC_ANALYZER.md#web-page)).
- **Web API and Python SDK**: everything the page does, from scripts; the record
  as one binary answer ([docs/WEB_API.md](docs/WEB_API.md),
  [workspace/sdk/python](workspace/sdk/python/README.md)).
- **SCPI over the network:** raw socket on TCP port 5025 (VISA
  `TCPIP::<ip>::5025::SOCKET`). It takes the same commands as SCPI over USB.
- **Time from NTP** and **mDNS**: the clock is set from the internet, and kept by
  an RTC module if you add one ([docs/CLOCK.md](docs/CLOCK.md)); the scope answers to
  `http://<hostname>.local/` and announces its web page, SSH and SCPI.
- **Network over the back USB port** (`USB_NET=ecm` or `rndis`, not tested with a
  PC yet): a cable to a PC is enough for the web page, SSH and SCPI. The USB serial
  console and this network do not fit on the port together, so turning one on turns the
  other off (dsomod menu → Tools → Back USB port).

### Bundled community mods

These mods are by DavidAlfa (EEVblog forum). They are adapted here: the bmp2png and date
daemons were rewritten so that they don't start processes while idle.

- **USB serial console:** a root shell on the rear USB port (CDC-ACM).
- **bmp2png:** converts the screenshots on the USB stick to PNG.
- **Date daemon:** keeps the date, because the scope has no clock battery.

Two more are available but off by default:
- **Factory-reset daemon:** three quick power cycles reset the UI settings.
- **Small English font:** it needs a font file from an older Hantek firmware, which is
  not included here.

### QEMU emulator

`workspace/custom_fw/emu/suniv/` contains a QEMU model of the scope: Allwinner F1C200s,
LCD, keypad, SPI NAND, USB host, and the acquisition FPGA with test signals. It boots the
scope's own kernel and flash dump unchanged, so you can try every package before it
touches real hardware.

## Fixes for Hantek's software

Owners and reviewers have reported many problems with the stock software since 2021, most of
them in the EEVblog threads. We compared the reports with the present version, 20250418, where that
is possible without a scope, and fixed what can be fixed from outside. The full list, with the sources and what is still open, is in
[docs/STOCK_ISSUES.md](docs/STOCK_ISSUES.md). **Most fixes were tested in the emulator only**; those of
0.12.1 (the trigger and the measurements below) on a real DSO2D15.
They work in memory and leave Hantek's program files as they are
([docs/PHOENIX_HOOKS.md](docs/PHOENIX_HOOKS.md)); only the packages named below write to the
flash, each just what it says.

### Reported by owners and reviewers

| Problem | What dsomod does |
|---|---|
| Trigger holdoff has no effect on how often the scope captures | past 147.6 ms Hantek's arithmetic wraps round (1 s became 115 ms); dsomod writes the right count, up to 34 s ([docs/TRIGGER_ENGINE.md](docs/TRIGGER_ENGINE.md#holdoff)) |
| A sine jumps by half a period (180°), or two signals of different frequency cannot both stand still | **Sensitivity → Auto** sets the trigger band past the noise; **Align → Independent** draws the second channel from its own edge ([docs/TRIGGER_ENGINE.md](docs/TRIGGER_ENGINE.md)) |
| The trigger loses the signal after a V/div change, or does not lock at small V/div | **Trigger → On V/div** sets the trigger's noise band for the new step, or keeps the level in volts; **Auto Level** and **Sensitivity** help with the rest ([docs/TRIGGER.md](docs/TRIGGER.md#on-vdiv-dsomod)) |
| A fast signal looks wrong at a slow time base, without a word | a note on the screen says so, and FREQ and PERIOD show the real values ([docs/MEASUREMENTS.md](docs/MEASUREMENTS.md#when-the-points-cannot-show-the-signal)) |
| The time base knob reacts slowly | Hantek's software drops knob steps while it is busy; now every step counts ([docs/PHOENIX_HOOKS.md](docs/PHOENIX_HOOKS.md#lost-keys-and-the-settings-save-pkeyc)) |
| Freezes and random crashes | the watchdog starts the scope application again after a crash, or after a hang of one minute. This does not remove the cause ([docs/RECOVERY.md](docs/RECOVERY.md#the-watchdogs)) |
| A USB stick is not seen until you press Update | the `usbfix` package removes only the file behind it; the known fix also deletes your saved waveforms ([docs/COMMUNITY_MODS.md](docs/COMMUNITY_MODS.md#dsomods-usb-fix-dso3kb_dsomod_usbfixupk-090)) |
| Stuck at the boot logo after a settings problem | a reset of the saved settings from a USB stick, and a safe mode ([Uninstall and recovery](#uninstall-and-recovery)) |
| Model, serial number or calibration lost after a FEL recovery | the `restore` package puts them back from your own backup ([docs/RESTORE.md](docs/RESTORE.md)) |
| Wrong generator amplitude | the `gencal` package measures your scope again; it never uses another scope's values ([docs/GENCAL.md](docs/GENCAL.md)) |
| Saving a long record as CSV seems to hang | **Quick Save** writes the record as it is, and a PC makes the CSV ([docs/QUICK_FETCH.md](docs/QUICK_FETCH.md)) |
| The scope forgets the time | time from the network, or from an RTC module if you add one ([docs/CLOCK.md](docs/CLOCK.md)) |
| The generator's frequency can only be set with the knob | type it on the web page |
| The colours of CH1 and CH2 are hard to tell apart | your own colours, and themes ([docs/THEME_SPECIFICATION.md](docs/THEME_SPECIFICATION.md#colours)) |

### Found while building dsomod

| Problem | What dsomod does |
|---|---|
| FREQ and PERIOD of fast signals are up to 26 % off (50 to 449 MHz) | within 0.1 % ([docs/MEASUREMENTS.md](docs/MEASUREMENTS.md)) |
| The frequency counters do not run unless the DVM or Auto started them, and one in fifteen FPGA reads loses its first bits | both counters run all the time, and the reads are made in two parts (real DSO2D15) |
| A key does nothing when it is pressed a few seconds after the last one: the screen stands still while all settings are written to the flash | no key is lost, and only settings that changed are written, which also saves the flash ([docs/PHOENIX_HOOKS.md](docs/PHOENIX_HOOKS.md#lost-keys-and-the-settings-save-pkeyc)) |
| Normal trigger, Stop before the next trigger, then save the waveform: screen and keys are dead | the save ends without samples, and the scope goes on |
| Reading a record over SCPI and stopping half way: the scope stays in STOP, or crashes at the next Run | the rest of the record is dropped, and the scope goes on |
| A setting changed while a record is read: a wrong sample rate afterwards, or a crash | the change is made at once and the read is given up |
| An arbitrary waveform that is too long overwrites the software's memory | refused, when it comes over the network or from dsomod; not over Hantek's own USB path ([docs/AWG.md](docs/AWG.md#how-it-works)) |
| Newer scopes have a flash chip that the kernel source Hantek published does not know, so a kernel built from it does not start there | the network kernel carries the driver, and a package without it cannot be built ([docs/kernel.md](docs/kernel.md#patches)) |

**Gone by itself:** some old reports no longer happen in 20250418 in the emulator, such as the freeze
when both channels are off. **Not fixed:** decoding still uses a record of 4K points only, and some reports
could not be checked without a scope. The trace's jitter by a sample is fixed in 0.12.1.

## What is inside the scope

Two of the large chips say little about themselves: one has its marking ground off, the other
carries a name that leads nowhere, `LEMONTREE 2090`. This is what we worked out from
Hantek's own files, from a published teardown and owners' board photos, from a
[schematic](https://github.com/pecostm32/Hantek_DSO2000) that another owner traced, and from the FPGA's
bitstream, decoded with [Project Apicula](https://github.com/YosysHQ/apicula).

| Part | What it is | How sure |
|---|---|---|
| **Processor** | Allwinner F1C200s: one ARM926 core at 408 MHz, 64 MB of RAM in the package, no graphics unit. It runs Linux and Hantek's application and drives the screen | certain |
| **`LEMONTREE 2090`** | the FPGA: a Gowin GW2AR-18 with 64 Mbit of memory in the package. It takes the samples and does the trigger and the generator | the family is certain (the chip ID in the bitstream); the exact type is very likely |
| **The chip without a marking** | the ADC: most likely a Mxtronics MXT2002, a copy of TI's ADC08D500 with two 8-bit converters of 500 MSa/s | likely: pins, supply and outputs fit, the FPGA programs it like an ADC08D500, and no TI part fits all of that. Nobody has read the marking |
| **Generator** (D models) | a DAC902E, 12 bits, 165 MSa/s, fed by the FPGA | from a teardown; the bitstream agrees |
| **Flash** | 128 MB SPI NAND: W25N01GV, on newer scopes GD5F1GQ5 | certain |

What follows from it:

- **1 GSa/s with one channel** comes from both converters taking turns on the same input. The
  FPGA asks the ADC for it whenever only one channel is on. Whether the two match
  well is not measured yet; [`dsomod_rate.py`](workspace/tools/dsomod_rate.py) tells it from a saved record.
- **The gain calibration is a setting of the ADC**, its full-scale range, and not a
  calculation in software.
- **There is no secret custom chip** as far as we can see: the FPGA loads its design from a file on the
  flash at every start. dsomod never changes that design. It is not in this repository, only in
  Hantek's official update, which the main package carries unchanged.
- **Overclocking does not make the scope sample faster**, because the FPGA does the sampling.

We have not measured the FPGA or the ADC on a real board. The pages below say where each fact
comes from.

| Document | What is in it |
|---|---|
| [FPGA_INTERFACE.md](docs/FPGA_INTERFACE.md) | [which chip is which](docs/FPGA_INTERFACE.md#which-chip-is-which-inferred), with all the evidence; every register the software uses; the bitstream; what the FPGA writes into the ADC |
| [STOCK_ISSUES.md](docs/STOCK_ISSUES.md#hardware-notes) | notes on the board, and the list of reported problems |
| [ACQUISITION.md](docs/ACQUISITION.md) | memory depth, sample rate, the dead time between captures |
| [TRIGGER.md](docs/TRIGGER.md) | how the trigger works, and what the hardware cannot do |
| [CALIBRATION.md](docs/CALIBRATION.md), [GENCAL.md](docs/GENCAL.md) | where the calibration of the channels and of the generator is kept |
| [PHOENIX_HOOKS.md](docs/PHOENIX_HOOKS.md) | Hantek's application from inside: every place dsomod hooks into |
| [RECOVERY.md](docs/RECOVERY.md#how-the-scope-starts) | how the scope starts, and the layout of the flash |
| [upk-format.md](docs/upk-format.md) | the format of Hantek's update files |

## Packages

| File | What it does |
|---|---|
| `dso3kb_dsomod_backup.upk` | Changes nothing. Writes a full backup to `USB:/dsomod_backup/<serial>_<date>_full/`: raw flash partitions, file systems, EEPROM and MD5 sums. Needs at least 256 MB free and takes a few minutes. |
| `dso3kb_dsomod_<version>.upk` | Main package, for the first installation and for updates. Installs the official firmware 20250418 and the mods, then reboots. Files that are already the same are not written; a power cut leaves the old or the new version, never a mix. The log goes to `USB:/dsomod_install.log`. |
| `dso3kb_dsomod_kernel_net.upk` | Optional. Writes the network kernel, which WiFi, Ethernet and the web page need; read the warnings first. |
| `dso3kb_dsomod_kernel_fw.upk` | Optional. The network kernel plus a packet filter (`FIREWALL=1`) and the RTL8188EU WiFi driver, with its own modules. Tested in the emulator only. See [docs/kernel.md](docs/kernel.md#the-firewall-kernel). |
| `dso3kb_dsomod_kernel_stock.upk` | Writes the original kernel back. |
| `dso3kb_dsomod_uninstall.upk` | Removes all mods. The official firmware and the kernel stay. |
| `dso3kb_dsomod_restore.upk` | Puts parts of a full backup back: settings, model and serial number (`system.inf`), calibration, EEPROM, `/dso`, the root file system, the device tree, the kernel (never the boot loader). The first run only checks and writes a plan to the stick; it restores only what you then list in `dsomod_restore.txt`, after saving the present state. See [docs/RESTORE.md](docs/RESTORE.md). |
| `dso3kb_dsomod_gencal.upk` | Signal generator calibration (DSO2D models), step by step through `dsomod_gencal.txt`. Saves the present calibration first. See [docs/GENCAL.md](docs/GENCAL.md). |
| `dso3kb_dsomod_usbfix.upk` | For a USB port that does not see a stick until you press Update: removes only phoenix's factory-mode file `Square_cusp.tmp`, after saving it to the stick; `ACTION=undo` puts it back. Saved data stays. Tested in the emulator only. See [docs/COMMUNITY_MODS.md](docs/COMMUNITY_MODS.md#dsomods-usb-fix-dso3kb_dsomod_usbfixupk-090). |

## Installation

Download the packages from [release 0.14.0](https://github.com/smhgzll/hantek_dso2000_custom_firmware/releases/tag/v0.14.0).
(0.1.0 on the same page is the small network firmware of the `main` branch.) The release has
every package in the table above except the firewall kernel. You can also
[build them yourself](#building-from-source).

### What to install

| Your scope | Install, in this order |
|---|---|
| Hantek's firmware, you do not need a network | 1. backup, 2. main package |
| Hantek's firmware, you want WiFi, Ethernet or the web page | 1. backup, 2. main package, 3. network kernel, 4. the network settings file |
| dsomod is already on it | 1. backup, 2. the new main package. The kernel stays as it is: [Updating](#updating-an-older-dsomod) |

You can install the network kernel at any time later. Install the main package first: you
then know that dsomod works on your scope before you take the riskier step. The kernel alone
gives no network either, because the drivers and the network settings are in the main
package.

### How to install a package

You need a USB stick formatted as FAT32, with at least 256 MB free for the backup. The scope has one front USB port,
so take a WiFi adapter out while you install.

1. If you downloaded the packages, check them: put `SHA256SUMS` next to them and run
   `sha256sum -c --ignore-missing SHA256SUMS`. Every line must end in `OK`.
2. Copy the `.upk` file to the top folder of the stick. Keep its name as it is: spaces or other special characters
   in a file or folder name (a browser's ` (1)` on a second download counts) make the updater stop with error -3.
3. Plug the stick into the front USB port.
4. On the scope, press **Utility**, then the button next to **Update** (the third one; the fifth since dsomod
   0.12.2), then the button next to **Update Firmware**. A list opens with the folders and the `.upk` files on the
   stick; other files are not shown. **If Update does nothing when you press it**, the scope has not noticed the stick (there is no small
   stick sign at the bottom right): switch the scope off and on with the stick plugged in. dsomod up to 0.13.0 needs that after its menu or
   the logic analyzer has been open. If the list stays empty, the scope does not see the stick: is it FAT32, is the file
   in the top folder?
5. Turn the **V0** knob until your file is marked green, and press the knob. The scope asks
   `Please press F3 to update or press F5 to cancel`.
6. Press **Start update** (F3, the third button). `Updating...` with a percentage appears. It can stand still for
   more than a minute (in the emulator at 11 %). Then a dsomod screen lists the steps of the install.
7. Wait until the scope reboots by itself and shows its normal screen. Until then, do not switch it off and leave
   the stick in. In the emulator all this took about five minutes.

A package checks the scope's model and the free space first. When something is wrong it says so, changes nothing and
reboots.

### First installation

1. **Backup.** Install `dso3kb_dsomod_backup.upk`. The scope shows the progress on screen
   and reboots when it is done. Copy the backup to your PC and check it as described in
   [Backups](#backups). Do not continue until you have a good copy.
2. **Main package.** Install `dso3kb_dsomod_<version>.upk`. It takes a few minutes. The log is
   on the stick afterwards, as `dsomod_install.log`.
3. **Try it.** Do the [short first run](docs/HARDWARE_TEST_PLAN.md#the-short-first-run): nine
   steps, about half an hour. It also shows you the way back, before you need it.
4. **Network kernel** (optional, needed for WiFi and Ethernet). Read the
   [warnings](#-warnings-and-risks-read-this-first) again, then install
   `dso3kb_dsomod_kernel_net.upk` with the stick left in. This package:
   - refuses to run without a USB stick;
   - saves your current kernel to `USB:/dsomod_backup/kernel/` and to the scope;
   - reads back and checks what it wrote;
   - writes the old kernel back if anything fails.

   If the screen says **CRITICAL - DO NOT POWER OFF**, leave the scope on and install the
   package again. Copy the saved kernel from `USB:/dsomod_backup/kernel/` to your PC too.
5. **Network settings.** Create `dsomod_wifi.txt` in the top folder of the stick:
   ```
   SSID=MyNetwork
   PASSWORD=my-wifi-password
   IP=dhcp
   WEB_PASSWORD=choose-a-password
   ```
   `WEB_PASSWORD` is the login of the web page and of SSH user `admin`: 6 to 63 printable
   ASCII characters, not `admin`. Without it, the web page asks for one on the first
   visit.
   [The example file](workspace/custom_fw/mods/70-network/rootfs/usr/share/dsomod-net/dsomod_wifi.txt.example)
   lists all the options: static IP, country, SSH, time zone, ports and access-point mode.

   Plug the stick in. Within a few seconds the scope stores the settings, deletes the
   passwords from the stick and renames the file:
   - to `dsomod_wifi.txt.applied` if it worked;
   - to `dsomod_wifi.txt.failed` if something is wrong, with the reason on the first line.

   For root login with a key, put an `authorized_keys` file next to it. Use an ECDSA or
   RSA key; ed25519 is not supported.
6. **Connect.** Take the stick out and plug in the TP-Link dongle, or a USB Ethernet adapter
   (untested on real hardware). With a hub both fit. **Utility → System → Net Info** shows the
   IP address. Then:
   - in a browser: `http://<ip>/`, user `admin`
   - SSH: `ssh admin@<ip>`
   - SCPI: TCP port 5025

### Updating an older dsomod

Install the new main package over the old one. You do not need to uninstall anything.

1. **Overclocking back to stock**, if you use it: dsomod menu → Overclock → Restore stock
   clocks.
2. **Make a new backup**, with the new `dso3kb_dsomod_backup.upk`. Keep the old one too: it
   holds the state before dsomod.
3. **Install `dso3kb_dsomod_<version>.upk`.** Your settings stay: WiFi, passwords, colours,
   the features you turned on.
4. **Check it.** The dsomod menu shows the new version at the top right. **Utility → System →
   Hook Report** should say that none is stock.

- **The network kernel needs no update.** It is built from the same
  configuration and patches as in 0.1.0. One exception: if the boot picture is full of noise, the
  scope has the very first network kernel (`uname -v` shows `#6`); the kernel package of this release
  (`#7`) draws a clean one. On the DSO2D15 it was replaced over the network on 2026-12-18 and the
  scope came back with its network and dsomod.
- **From 0.1.0 or 0.2.0:** if you still use `admin`/`admin`, the web page asks for a new
  password on the next visit, and SSH takes no password until you have set it.
- **From 0.12.2 or 0.12.3:** update. In those two most of dsomod's items in phoenix's menus do nothing.
- **From 0.10.0:** update. In 0.10.0 USB keyboards and mice do nothing after a normal start.
- **Tested in the emulator:** 0.13.0 to 0.14.0, 0.12.6 to 0.13.0, 0.12.5 to 0.12.6, 0.12.4 to 0.12.5, 0.12.3 to 0.12.4, 0.12.2 to 0.12.3, 0.12.0 to 0.12.2, 0.11.0 to 0.12.0, 0.9.0 to 0.10.0, 0.10.0 over itself, 0.10.0 to
  0.11.0, uninstall, and 0.11.0 on the stock firmware with the network kernel. The last three ran
  on a copy of a real DSO2D15's flash, and its calibration files stayed the same to the byte. Not
  tested yet: straight from 0.1.0. On a real scope 0.11.0 was installed once, on a DSO2D15, and 0.12.0
  later; 0.12.1's files went onto that scope one by one over the network, not as a package.

### First steps

- **See what is new:** press **Utility** and open **Apps** (page 1 since 0.12.2; page 2 before). Spectrum is the
  first item; **Return** takes you back.
- **Set the time zone:** **Utility → System → Zone East** (Europe, Africa, Asia) or **Zone
  West** (the Americas). With a network the clock then sets itself.
- **See how the scope is:** **Utility → System → Flash Health**, **Cal Info** and, on the last
  page, **Hook Report**, which says in one line whether all of dsomod works with your
  scope's firmware.
- **Change the look:** **Display → Theme**; `Stock` is Hantek's own.
- **Something is wrong?** If the scope application hangs, the watchdog starts it again
  within about a minute. To start the scope once without dsomod, switch it on with a USB
  stick in the front port that has an empty file named `dsomod_safe` in its root, or hold
  **Help** for 3 s when the scope screen appears and choose safe mode
  ([docs/RECOVERY.md](docs/RECOVERY.md#safe-mode-and-the-boot-menu)).

### LCR meter and voltmeter, step by step

**You need**

- three BNC cables with clips: one on **Gen Out**, one on CH1, one on CH2. 10X probes work on CH1 and CH2 too, if both are at 10X;
- one **1 kΩ** resistor, metal film, 1 %, any wattage, with leads or SMD. It is enough for coils of every size, for capacitors from about 200 pF to 2 µF
  and for resistors up to 5 kΩ. For the rest also 47 Ω, 10 kΩ and 100 kΩ. No potentiometer and no wire-wound resistor;
- a multimeter, to measure the resistor once.

> Opening the LCR Meter **switches Gen Out on**. Take Gen Out off any circuit that must not get a signal. Discharge capacitors
> before you connect them.

#### Calibrate once (about five minutes)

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
6. **Open.** Leave the two leads apart. Press **Open**, **Start**, and after 20 s **Save**.
7. **Short.** Clip the two leads onto each other. Press **Short**, **Start**, **Save**.
8. Press **Back**.

If the screen says `It did not work`, the line under it tells why, for example `No signal on CH1: is it on Gen Out, is the Probe setting right?` Press
**Again** after you have corrected it. Nothing is stored before you press Save.

#### Measure a part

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
   [METER.md](docs/METER.md#which-resistor-and-which-frequency).
4. A message in orange says what to do. The usual ones (all of them: [METER.md](docs/METER.md#messages)):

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

#### Voltmeter

1. **Utility → Apps → Voltmeter.** If your probes are at 10X, press **PAGE** and set **CH1 Probe** and **CH2 Probe** to `10X`.
2. Connect CH1 and its ground. The large figure is the DC voltage; the **CH1** key changes it to AC or DC+AC.
3. `OL` means too high: take it off, or use a 10X probe. Never measure mains voltage with a cable or a 1X probe.
4. For a closer reading: **PAGE**, **Calibrate**, then **Zero** (each tip on its own ground clip) and **CH1 Gain**, **CH2 Gain** (the scope gives 3 V DC
   on Gen Out and you type in what the multimeter shows). [All steps](docs/METER.md#zero).

### Impedance graph and part tester, step by step

Both use the circuit and the calibration of the LCR meter. If you have not calibrated yet, do
[that](#calibrate-once-about-five-minutes) first: without it the curves are a few percent off and small parts are hidden by the leads.

> Both **switch Gen Out on**, the part tester with 7 Vpp. Take Gen Out off any circuit that must not get a signal. **Discharge capacitors before you connect them**: hold a
> resistor of some 100 Ω across their leads for a few seconds.

The circuit, with one 1 kΩ resistor:

```text
Gen Out ──┬──[ 1 kΩ ]──┬── lead   (part comes here)   lead ── GND
         CH1          CH2
```

#### Impedance graph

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
| `Not calibrated (Probes 10X): Calibrate on page 4` | Do Channels, [step 3 of the calibration](#calibrate-once-about-five-minutes) |
| `CH2 has more than the generator's sine: another signal, or a diode or the like` | Not a capacitor, coil or resistor, or CH2's clip is off. Try the Part Tester |
| `No resonance in this range` | You pushed V0 and there is none. Not an error |
| `The faint part has the leads in it: Calibrate > Open and Short take them out` | It is finished. Where the curve is faint it shows the part together with its leads |
| A part of a curve is faint, or missing | Faint: the leads are in it, or the value is smaller than the error. Missing: only noise there. Try a higher **Level** or a smaller resistor |

#### Part tester: parts with two leads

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
| `Calibrate > Zero takes the last 20 mV or so out of the volts` | Only a tip for diodes: [Zero](docs/METER.md#zero) |
| `Silicon diode` for a zener | More than about 3 V: there are no more than 3.5 V here |

#### Part tester: transistors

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

Everything else, with how it works and what it cannot tell: [METER.md](docs/METER.md#impedance-graph).

### SDR, step by step

Since 0.15.0. FM radio was tried on a real DSO2D15, the other modes in the emulator with made-up stations. Gapless has run on both.

**You need** one or two metres of wire, and for the sound the scope's [web page](#first-installation) (WiFi or Ethernet). Without a network you can still see the stations, read their names and save the sound to a USB stick.

> Never connect an antenna outside during a thunderstorm, and never a transmitter. What you may listen to depends on your country: broadcasts and radio amateurs are for everybody, ships, planes and the police often are not.

#### 1. Connect the wire

1. Put the bare end of the wire into the middle contact of the **CH1** socket, or clip a probe to it. For FM radio 75 cm is enough.
2. With a probe: set its switch to **1X**, press **CH1** and set **Probe** to `1X` as well.
3. Hang the wire near a window, away from the PC, LED lamps and power supplies.

#### 2. Open the receiver

1. Press **Utility**, then the button next to **Apps**. Press the page button under the menu, until the top shows page 2, then press the button next to **SDR**.
2. `Starting…` appears, then the receiver's screen. At the top right it says **INPUT** (it sets V/div and looks at everything there is), **SCAN** (it looks for stations) and then **LISTENING**.
3. It starts with **FM Radio** and goes to the strongest station. If you were in another band last time, press **F1** (**Band**) until **FM Radio** is marked.
4. The green line at the bottom shows how far the next piece has been read. After the first one you see the sound at the bottom right and the station's strength at the top.
5. Wait for a few pieces: the station's name appears at the top right and its text under the frequency. `…` stands for a part that has not come yet.

#### 3. Hear it

1. On your PC or phone, open the scope's web page and click **SDR** at the top.
2. Click **Play**. The scope's screen shows **WEB** at the top. Each piece plays when it is there, then it is quiet until the next one.
3. **Fill the gaps** repeats the last piece until the next one comes. **Volume** is beside it.
4. **.wav** saves everything that was played since Play as one file.

You can also open the receiver from here, with **Open the SDR on the scope**.

#### 4. Go to another station

| On the scope | On the web page | What happens |
|---|---|---|
| **Auto** | **Strongest** | to the strongest station of the band |
| **trigger level** knob | **Next**, **Previous**, or click a station under the spectrum | to the next station of the list |
| **V0** knob | click into the spectrum | one step up or down; to that place |
| **horizontal position** knob | type a frequency into the large number, then Enter | a tenth of a step; exactly there |
| **time base** knob | the mouse wheel over the spectrum | shows more or less of the band |
| **F1** Band, **F2** Part, **F3** Mode | the lists at the right | another band, another kind of station |
| **Run/Stop** | **Listen** | the sound off: the spectrum and the waterfall run live |

Bands to try: **Medium Wave** after dark with as much wire as you have, **Shortwave** part `49 m` in the evening and `25 m` or `19 m` by day, **Air Band** near an airport, with **Squelch** (page 2) at `6 dB`.

#### 5. Sound without gaps

1. Press **F1** (**Band**) until, for example, **FM Radio** or **Medium Wave** is marked, then **Auto** for the strongest station.
2. Press the page button under the menu once: the top shows page 2. Press **F3** (**Pieces**) until **Gapless** is marked, then leave the buttons alone: the list closes by itself.
3. The spectrum is drawn once more, and after about two seconds `gapless` stands above the sound at the bottom right. On FM radio it can take up to ten seconds longer: the receiver listens first, tries up to four rates and keeps the cleanest. There the place at the bottom right has no picture of the sound but says how it goes, for example `48 % received, the web page fills in the rest` and `no gaps so far`.
4. On the web page click **Play**. (After an update of dsomod load the page again first, with **F5**.) The first sound comes after 1.5 seconds, then it goes on without a break. You can also choose **Pieces → Gapless** there.
5. The upper spectrum stands still meanwhile; that is right. To go back, choose **Auto** in **Pieces**.

If the line at the bottom says `In pieces: this station needs a tuned antenna for Gapless`, other FM stations cover this one, and the sound goes on in pieces. Move the wire, or try a stronger station: with a plain wire 22 stations of a full band worked and eight did not. For the others: [FM radio without gaps](#fm-radio-without-gaps).

If it **ticks** or hisses, the station is too weak for the place of the wire: move the wire, or stand elsewhere. Look at **SNR**: from 10 dB on there are no ticks. If high tones and an "s" sound **rough** although it does not tick, that comes from the part of the sound that is not received ([why](docs/SDR.md#fm-radio-with-parts-left-out)); a stronger signal lets the receiver take more of it.

`gapless, 2 gaps` means that something was lost twice, each time about a hundredth of a second. If a second station or a whistle can be heard that is not there with **Clean**, choose **Clean** again: that place on the band cannot be had without gaps ([why](docs/SDR.md#which-rate)).

##### FM radio without gaps

With a plain wire the stations of a full band cover each other. The receiver goes to a higher rate then, where they do not, but the scope's wire cannot carry all of that: between a third and three quarters of the sound arrive, and the web page works out the rest. A strong station sounds good that way, a weak one has noise and ticks.

A ring of copper that is tuned to one station keeps the others out, so that all of the sound can be taken. By calculation nearly every station works with it. It was **not built yet**, so it may need some patience.

You need: 35 cm of copper wire 2 to 3 mm thick, 10 cm of thin wire, a trimmer capacitor of 3 to 20 pF, a soldering iron.

1. Bend a ring of about 10 cm across from bare or enamelled copper wire of 2 to 3 mm. Leave a gap of 1 cm between its ends.
2. Solder a small **trimmer capacitor of 3 to 20 pF** across the gap (one with air between its plates is best). Short, thick joints: every bit of resistance makes the ring less sharp.
3. Bend a second ring of about 2 cm from thin wire. Its two ends go to the probe (switch on **1X**): one to the tip, one to the ground clip. The two rings must not touch.
4. Hang the small ring inside the large one, at its edge. Closer gives more signal but makes the filter less sharp.
5. Connect the probe to **CH1**. Open **SDR**, band **FM Radio**, tune to the station and leave **Pieces** on **Auto** for now.
6. Turn the trimmer slowly, with a plastic or wooden tool (metal and your hand detune it), until the **dBm** number at the top is highest.
7. Page 2 → **F3** (**Pieces**) → **Gapless**. The scope measures the input again and starts if the station stands out. If not, the line at the bottom says how much it has, for example `now +2 dB, 4 needed`. Turn the trimmer a little further, move the small ring away, and choose **Gapless** once more. It also tries by itself about every 30 seconds.
8. For another station turn the trimmer again.

([Why it is like that, and other ways](docs/SDR.md#fm-radio-without-gaps))

#### 6. Keep the sound without a network

Plug a FAT32 stick into the front port and press **Save**: a red **REC** appears at the top, and every piece from now on goes into a file like `dsomod_102.600MHz_001.wav`. Press **Save** again: `Saved to dsomod_…`.

#### 7. Close it

Press **Menu**, or **Close** on page 3. The scope has all its settings back.

#### If something does not work

| What you see | What it means and what to do |
|---|---|
| **SDR** is not in Apps | It is on page 2. If it is not there either, the scope has an older version: the dsomod menu shows the version at the top right |
| `No station found in this band` | Nothing stands out from the noise. A longer wire, nearer to the window; medium wave only after dark. Or tune by hand with V0 |
| `Only noise here. …` | No station at this frequency. Press **Auto** |
| `The input is too strong: …` | A transmitter is very near, or **Range** (page 3) is fixed and too small. Set Range to `Auto`, shorten the wire |
| `Waiting for the first piece of sound…` for more than half a minute | Press **Run/Stop** twice. If that does not help, close the receiver and open it again |
| `In pieces: this station needs a tuned antenna for Gapless (now … dB, 4 needed)` | You are on FM radio, and other stations cover this one. It goes on in pieces. What helps: [FM radio without gaps](#fm-radio-without-gaps) |
| `Gapless stopped: …` or `Gapless did not start: …` | The receiver goes on in pieces. Close other web pages of the scope and choose **Gapless** again; if it does not start, restart the scope |
| The station is loud but noisy | **Pieces** (page 2) to `Clean`: shorter pieces, less of the other stations in them |
| No name on an FM station | The name needs a station about 13 dB over the noise (tried on a PC), the sound much less. Some small stations send none |
| The voice on an amateur band is too high or too low | Turn the **horizontal position** knob until it sounds right. If it never does, change **Mode** from `LSB` to `USB` or back |
| The web page plays nothing, but counts pieces | The volume of the page, the browser or the PC; click **Stop** and **Play** once more |
| `Save Sound: no USB stick` | The stick is not in, or the WiFi dongle is in its place: the front port needs a hub for both |

### Camera, step by step

Since 0.15.0. Tested in the emulator and with one camera on a real DSO2D15, where it shows 5 to 7.5 pictures a second.

**You need** a USB microscope or webcam that works on a PC without a driver of its own, and dsomod's **network kernel** (`dso3kb_dsomod_kernel_net.upk`). The camera takes the place of the WiFi adapter in the front port: the scope's USB chip does not manage both at once, not even on a USB hub.

#### 1. Open it

1. Press **Utility**, then the button next to **Apps**. Press the page button under the menu until you see **Camera**, then press the button next to it.
2. The oscilloscope stops and the camera's screen opens. With the WiFi adapter still in the port it says **No camera yet**, else **Plug in the camera**.
3. Take the WiFi adapter out, if there is one, and plug the camera in. **Starting the camera…** appears, and after two or three seconds the picture.
4. The first time with a camera, the line at the bottom says `The best speed for this camera is being found…`. Leave it alone for about ten seconds: the scope tries how it gets the most pictures, and remembers it.
5. Turn the focus ring of the camera slowly until the picture is sharp. Its lamp wheel makes it brighter.

#### 2. Look

| Key | What it does |
|---|---|
| **F1** Picture, or **Run/Stop** | stops the picture (`Frozen`) and lets it run again (`Live`) |
| **F2** Zoom, or the **time base** knob | 1x, 2x, 4x |
| **horizontal** and **vertical position** knobs | move the part you see, when it is zoomed |
| **F3** Brightness, then **V0** | brighter or darker; 50 % is the picture as the camera sent it |
| page button | page 2: Contrast, Color (0 % is black and white), Flicker (against stripes from lamps), Turn (upside down), To USB |

#### 3. Save a picture

Brightness, Contrast and Color change only what you see on the scope. The file is the picture as the camera sent it.

1. Press **F4** (**Save**), the scope's **Save** key, or the button on the camera's cable. The line at the bottom says `Saved in the scope: cam_001.jpg (1 of 40)`, or `Saved on the USB stick: …` if there is one.
2. To get the pictures onto a stick: pull the camera out, plug the stick in, press the page button and then **To USB**. It says `3 pictures moved to the USB stick`.
3. Or put the WiFi adapter back, open the scope's web page, click **Camera**, and click the picture in the list at the right.

#### 4. Close it

Press **F5** (**Close**) or **Menu**. The oscilloscope comes back. Put the WiFi adapter back in: after some seconds the web page is there again.

#### If something does not work

| What you see | What it means and what to do |
|---|---|
| **Camera** is not in Apps | Look at the other page of the menu. If it is not there either, the scope has an older version: the dsomod menu shows the version at the top right |
| `No camera driver` | The scope runs Hantek's kernel: install `dso3kb_dsomod_kernel_net.upk` ([read this first](#-warnings-and-risks-read-this-first)) |
| `Plug in the camera`, but it is in | The scope does not see it. Pull it out and plug it in again, and try it on a PC. No light in its lamps: no power |
| `The camera does not answer`, `The port's power gave way` | A bad contact, or it takes more power than the port has. Use a USB hub with its own power supply |
| `It sends nothing yet. Another USB buffer is tried (2 of 4).` | Wait: it tries four ways, 3 seconds each |
| `The camera does not work` | None of the four worked. The scope keeps a log: put the WiFi adapter back, and `dsomod cam log` over SSH shows it. Please send it with an [issue](https://github.com/smhgzll/hantek_dso2000_custom_firmware/issues) |
| `This camera has no Motion-JPEG pictures.` | It sends only uncompressed pictures. Another camera |
| The picture is too bright, too dark or grey | Set **Brightness**, **Contrast** and **Color** back to 50 %, then use the lamp wheel |
| The picture is blurred | The focus ring; a microscope is sharp at one distance only |
| Dark stripes wander over it | Page 2, **Flicker**: `50 Hz` in Europe, `60 Hz` in America |

Everything else, with how it works: [docs/CAMERA.md](docs/CAMERA.md).

### Spectrum zoom and harmonics, step by step

1. Connect the signal to CH1 and press **Utility**, **Apps**, **Spectrum**. Set **Screen** to `Spectrum` if it is off.
2. Press **Auto** in its menu: the signal goes to the middle of the picture. Press it again to see the signal together with its harmonics, from 0 Hz on.
3. Turn the **time base knob** to zoom in. The picture is first made from a short record and then gets finer, because a long record takes longer. The line at the top shows the span, the RBW
   (the smallest distance that can be told apart) and how long reading took.
4. The view stays on your signal. To look at another place, turn the **horizontal position knob**: from then on the analyzer keeps the place you have chosen. **Auto** gives it back to the signal.
5. **Harmonics** (page 2) sets what is written over the peaks: `Off`, `Numbers` (H1, H2, H3 …) or `Full` (with frequency and level). A number in brackets, `(H13)`, is a harmonic above half
   the sample rate. It is not really at that frequency. `(H2/3)` means that two of them lie on each other there.
6. **The scale** (dBmV, dBV … per division) fits itself after **Auto** and when the analyzer opens: the peak near the top, the noise low on the screen. To set it yourself, turn the **V/div knob** for the dB per division and the
   **vertical position knob** to move the picture up and down. **Auto** fits it again.
7. **Zoom** (page 3) set to `Screen` gives the old behaviour back: quick, but no finer when you zoom in. `Detail` is the normal setting.

How fast the picture comes depends on the span. On a real DSO2D15 with a 100 MHz signal: 3 to 4 times a second down to a span of 1 MHz, once a second at 100 kHz, every 2 s at 10 kHz and less. `dsomod spectrum set PROFILE fast` in the Terminal or over SSH
makes it read half as much and show half the detail; `PROFILE balanced` is the normal setting.

If zooming shows nothing new: the signal has nothing more to show at that place, **RBW** (page 1) is not on `Auto`, or **Zoom** is on `Screen`.

### Kingst LA1010, step by step

This sets up the [Kingst LA1010](docs/LOGIC_ANALYZER.md#kingst-la1010-experimental), a USB logic analyzer, on the
scope's front USB port. Steps 1 to 3 are needed only once. The driver is **experimental**: these steps were gone
through in the emulator with Kingst's real download and a virtual analyzer. One owner of a real LA1010 has used the driver so far, with 0.12.6: a capture at 4 MHz
with a trigger, and I2C decoded.

**You need**

- a scope with **dsomod 0.12.4 or newer**. In 0.12.2 and 0.12.3 the menu item used below does nothing. The version
  is at the top right of the dsomod menu and of the Logic Analyzer screen;
- the LA1010 and its USB cable;
- a USB stick formatted as FAT32, with 100 MB free (256 MB if you make the backup of step 1 as well). If Windows
  offers only exFAT, take a stick of 32 GB or less;
- any computer with internet, to download one file. It can run Windows, macOS or Linux; nothing is installed on it.

The scope has one front USB port, so the stick and the analyzer take turns. Behind a USB hub both fit, and you can
skip the swapping.

#### Step 1: install dsomod 0.12.4 or newer

If it is not on the scope yet: make a [backup](#first-installation), copy `dso3kb_dsomod_0.14.0.upk` to the stick
and install it as described in [How to install a package](#how-to-install-a-package). The network kernel is not
needed for the analyzer.

#### Step 2: copy Kingst's program to the stick

The LA1010 forgets its firmware whenever it loses power, so the scope has to send it each time. That firmware
belongs to Kingst and cannot be part of dsomod, but it is inside Kingst's own program, KingstVIS, and the scope can
take it out of there.

1. Open [Kingst's download page](http://www.qdkingst.com/en/download) and click **for Linux**. Take the Linux one
   even if your computer runs Windows or macOS: the scope reads this one only.
2. You get one file of about 29 MB, for example `KingstVIS_v3.6.6.tar.gz`. **Do not open, unpack or install it.**
   (Safari on a Mac may turn it into `KingstVIS_v3.6.6.tar` by itself. That works too.)
3. Copy the file to the stick, not into a folder. Leave `KingstVIS` in its name.
4. Eject the stick on the computer.

#### Step 3: let the scope take the files out

1. Switch the scope on and wait until it shows its normal screen. Plug the stick into the front USB port. A small
   stick symbol appears at the bottom right of the screen.
2. Press **Decode**. The Decode menu opens at the right edge of the screen. The type at the top (UART, LIN, CAN,
   SPI, IIC) does not matter.
3. Go to the menu's second page: the bottom of the menu then shows `2/2` or `2/3`. Press the button next to **Logic
   Analyzer**.
4. The scope's normal screen closes and the Logic Analyzer screen opens. It finds the file by itself. At the lower
   left you see:

   ```
   KingstVIS on the USB stick: unpacking KingstVIS, 35 %. Leave the stick in
   ```

5. Wait for this line in green. It took half a minute in the emulator; the time on a real scope is not known.

   ```
   The LA1010's files are taken out of KingstVIS. Now plug in the Kingst analyzer
   ```

The files are now stored in the scope. They stay there when you switch it off and when you update dsomod; only
uninstalling dsomod removes them. You can delete the KingstVIS file from the stick.

They take about 0.6 MB of the scope's memory (with KingstVIS 3.6.6). The 29 MB download is not unpacked into the
scope: only the 6 MB program in it is written to the USB stick for a moment, and deleted again.

#### Step 4: connect the analyzer

1. Leave the Logic Analyzer screen open. Take the stick out and plug the LA1010 into the same port. Within a few
   seconds the screen shows `Kingst LA (experimental)`. `no firmware yet` behind it is normal: the firmware is sent
   with the first capture.
2. Connect the analyzer's **GND** to the ground of your circuit first, then its inputs **0 to 7** to the signals.
   They are D0 to D7 on the scope; inputs 8 to 15 are not read. Look up in Kingst's manual which voltages the inputs
   take.

#### Step 5: the first capture

1. Turn the **V0** knob to select a line on the left and the **horizontal position** knob to change it. For a first
   try:

   | Line | Set it to |
   |---|---|
   | Rate | `1 MHz` |
   | Buffer (Samples before 0.14.0) | `100k`, which is 100 ms at 1 MHz |
   | Trigger | `none` |
   | Decode | `off`, or the protocol on your wires. Below it you then choose the channels and, for UART, the baud rate |

2. Press **RUN/STOP**. The first capture takes a few seconds longer. Then the screen says `Captured` and draws D0 to
   D7, with the decoded bytes under their channel.
3. Look around: the **time base** knob zooms, the **trigger level** knob moves the view, and since 0.14.0 the keys **F1** to **F5** beside the screen do too
   ([a long capture, step by step](#a-long-capture-on-the-logic-analyzer-step-by-step)).
4. To keep the capture, leave it on the screen, put the stick back in, select **Save to USB** and press the V0 knob.
   The scope writes `dsomod_la_001.sr`, which [PulseView](https://sigrok.org/wiki/PulseView) opens on a PC.
5. **MENU** closes the screen, and the normal oscilloscope starts again.

No circuit at hand? Connect input 0 to the scope's probe compensation output and GND to the ground next to it: D0
should show a steady square wave. If it stays flat, its voltage may not cross the analyzer's threshold of 1.4 V.

From now on only steps 4 and 5 are needed. To see the lanes next to CH1 and CH2 on the normal screen, switch on
**Decode → D0-D7** instead of opening the Logic Analyzer screen.

#### If something does not work

| What you see | What to do |
|---|---|
| Nothing happens when you press Logic Analyzer | The scope has dsomod 0.12.2 or 0.12.3. Update (step 1) |
| There is no Logic Analyzer in the Decode menu | dsomod is not installed, or you are on the menu's first page |
| The screen opens, but says nothing about KingstVIS | The stick or the file was not found: is `KingstVIS` in the file's name, is it outside of folders, is the stick FAT32? Take the stick out and plug it in again |
| `unpacking it needs … MB free on the stick` | Delete something from the stick, or use another one |
| `the download is damaged or not complete` | Download the file again |
| `there is no program KingstVIS in it`, `there are no analyzer files in it` | It is not the Linux version. Click **for Linux** on Kingst's page |
| `its list of files is not understood`, `its files are not where its list says`, `it has no files for the LA1010` | dsomod cannot read this version of KingstVIS. 3.6.6 is known to work. Please report which version you have |
| `Needs Kingst's own files, once` | The analyzer is plugged in, but step 3 has not been done |
| `No logic analyzer on the front USB port` | The scope does not see the LA1010. Try another cable, and a USB hub with its own power supply |
| `dsomod drives only the LA1010 so far` | It is another Kingst model, such as an LA1016 or LA2016. Those do not work |
| `the FPGA did not take its file`, or another error after RUN | Unplug the analyzer, plug it in again and press RUN. If it fails again, please report the text |
| `the analyzer stopped after … samples` or a signal that looks wrong | Set a lower Rate |

Please report how it went, also when everything works: only one owner has told so far. What to write down is in
[Trying it and reporting](docs/LOGIC_ANALYZER.md#trying-it-and-reporting). Everything else about the screen, the
trigger and the decoders is in [LOGIC_ANALYZER.md](docs/LOGIC_ANALYZER.md).

### A long capture on the logic analyzer, step by step

Since 0.14.0, with every analyzer that dsomod knows (the cheap FX2 ones and the Kingst LA1010). Tried in the emulator with virtual analyzers.

#### 1. Choose how much to record

1. Open **Decode → Logic Analyzer** (second page of the Decode menu), with the analyzer plugged in.
2. Turn **V0** to **Rate** and the **horizontal position** knob to the sample rate: about ten times the fastest clock on your wires, for example `4 MHz` for I2C at 400 kHz. A lower rate makes
   the recording longer, a higher one shows finer detail.
3. Turn **V0** to **Buffer** and the **horizontal position** knob to a size. The time it covers stands behind it:

   | Buffer at 4 MHz | Time |
   |---|---|
   | `100k` | 25 ms |
   | `1M` | 250 ms |
   | `10M` | 2.5 s |
   | `max` | as much as fits into the scope's free memory, for example `max 30M, 7.5 s` |

   Sizes that do not fit at the moment are left out.
4. With a trigger, **Pre-trigger** says how much of the buffer comes before it. `10%` of a buffer of 10 s is one second.

#### 2. Capture

Press **RUN/STOP**. At the lower left you see what is going on:

| Message | Meaning |
|---|---|
| `Samples before the trigger: 45 %, 11 s left` | The part before the trigger fills up first. A trigger that comes now does not count yet |
| `Waiting for the trigger, 3.2 s so far` | Everything is ready, the edge you chose has not come. **MENU** cancels |
| `Capturing: 56 %, 28 s left` | It is recording. **RUN/STOP** ends it here and keeps what there is; **MENU** throws it away |
| `Decoding: 30 %` | The bytes are read out of a long capture. **MENU** stops it, and the part that is done stays |
| `Captured` | Ready |
| `The analyzer stopped after 1.2 s: the scope read too slowly` | What came before that is on the screen. For longer captures choose a lower Rate |

A new capture takes the memory of the old one if there is not enough for both.

#### 3. Go through it

At first the whole capture is in view. Turn the **time base** knob (T/DIV) to the right to zoom in. Then the five keys beside the screen are lit:

| Key | Does |
|---|---|
| **F1** Back, **F2** Forward | half a screen to the left or right. Hold the key and it goes on, after a while faster |
| **F3** Previous, **F4** Next | the last change before what is in view, the first one after it. Quiet stretches are jumped over. With a decoder only its own wires count, so F4 goes from one I2C message to the next |
| **F5** Trigger | the trigger in the middle of the screen. Without a trigger it is called Start and goes to the beginning |
| **F6** (beside the F keys) | hides the settings on the left, so that the traces have the whole width; again: shows them |
| push **T/DIV** | the whole capture; again: back to where you were |
| turn **LEVEL** | a tenth of a screen. With the settings hidden, **V0** and the **horizontal position** knob do the same |

The **bar under the traces** is the whole capture from the beginning to the end: a thick piece is where something changes, a thin line is quiet, the orange mark is the trigger, and the
frame is what you see above it.

Zoomed out, there is no room for the bytes. A green band shows where there are any, with `zoom in to read`.

#### 4. The same place again

Press **RUN/STOP** again: the zoom stays, and so does the distance from the trigger. So you can change something in your circuit and look at the same message again. To see
everything, push **T/DIV**.

#### 5. Keep it

Put the stick in, turn **V0** to **Save to USB** and push it. A long capture is a large file (one byte for each sample: 10M samples are 10 MB) and takes a while; the percentage is shown, and **MENU**
stops it. [PulseView](https://sigrok.org/wiki/PulseView) opens the file on a PC.

### The mouse, step by step

Since 0.14.0. Tried in the emulator with virtual mice, **not yet on a real scope**.

#### 1. Plug it in

1. Any ordinary USB mouse should do, with a cable or with a USB receiver. Plug it into the **front** USB port. Nothing needs to be installed or switched on.
2. If the port is taken (USB stick, logic analyzer, WiFi or network adapter), use a **USB hub**, if you can one with its own power supply, and plug both into it.
3. Move the mouse. A white arrow appears. It goes away 8 seconds after the last movement, so that it does not cover the signal; moving the mouse brings it back.

#### 2. On the normal screen

| Point at | Left click | Wheel |
|---|---|---|
| one of the five keys of the side menu | presses it | – |
| a value in a list that is open | chooses it and closes the list | moves the mark up and down |
| the page number under the keys, such as `1/2` | next page | – |
| the green **TD**, **AUTO** or red **STOP** box at the top | RUN/STOP | – |
| **H** at the top, the time base | opens its menu | changes the time base |
| **D** at the top, the delay | sets it to 0 | moves the signal left and right |
| **T** at the top, the trigger level | opens the trigger menu | moves the trigger level |
| the yellow **CH1** or green **CH2** box at the bottom | opens the channel's menu. Once more while it is open: switches the channel off | changes V/div |
| the **G** box at the bottom (D models) | opens the generator's menu | – |

The **right button** is the **MENU** key: it closes the side menu, or goes one step back.

*Example:* the trigger type. Click **T** at the top, then **Type** in the side menu, then **Pulse** in the list.

#### 3. On the logic analyzer

| Do this | To |
|---|---|
| click a line of the settings on the left | select it. On **Capture**, **Save to USB** and **Exit** the click carries it out |
| click the `<` or `>` beside a value, or turn the wheel over the line | change the value |
| turn the wheel over the traces | zoom in and out; what is under the pointer stays there |
| hold the left button on the traces and move | drag them along |
| double click the traces | the whole capture; again: back to where you were |
| click the bar under the traces, or drag along it | go to that place of the capture |
| click the small arrow at the left end of the bar | hide the settings, so that the traces have the whole width; again: show them |
| click **Back**, **Forward**, **Previous**, **Next** or **Trigger** | the same as the keys F1 to F5. Back and Forward go on while you hold the button |
| click the **x** at the top right, or the right button | back to the oscilloscope |

*Example:* look at one I2C message. Click **Capture**, wait for `Captured`, turn the wheel up over a busy place until the bytes can be read, then click **Next** to go from message to message.

#### 4. On the meters, the graphs and the spectrum

| Screen | What you can click |
|---|---|
| LCR meter | the keys at the right; also the boxes at the top (Frequency, Level, Resistor, Circuit, Speed) and the large reading (Measure): each opens its list |
| Voltmeter | the keys; a click on a channel's reading opens its list DC, AC, DC+AC, Off |
| Calibrate | a line of the page opens that step; **Start**, **Save** and **Cancel** at the right |
| Impedance | the graph: the cursor goes there, drag it along the curve. Wheel: zoom around the pointer. Double click: the whole range again. A resonance in the list: the cursor goes to it |
| Part Tester | in the transistor test a click anywhere on the page goes to the next step |
| Spectrum | a click puts the marker on the peak nearest to it. Wheel: zoom around the pointer. Drag: move. Double click: the whole range. A wheel that tilts moves the centre |
| dsomod menu, Terminal | click a line; the **x** at the top right goes back. In the Terminal the wheel scrolls |

#### If it does not work

| What you see | What to do |
|---|---|
| No pointer when you move the mouse | Unplug it and plug it in again. If there is a hub: try the mouse alone in the front port |
| It works alone, but not with the other things on the hub | The scope's USB controller has only a few channels for all devices together. Unplug one: a network adapter takes the most of them, and a keyboard with a touchpad counts as two devices |
| No pointer, also alone | Is `USB_KEYS=0` or `MOUSE_POINTER=0` in `/etc/dsomod/dsomod.conf`? Otherwise please report it, with the mouse's name |
| A click on a value in a list does nothing | The scope closes its own lists 3 seconds after the last key or turn of the wheel. Open the list again. A grey value cannot be chosen |
| You do not want a pointer | `MOUSE_POINTER=0` in `/etc/dsomod/dsomod.conf`, then restart: the wheel is the V0 knob and the left button its push, as before 0.14.0 |

Everything else, with the keyboard's keys: [docs/USB_INPUT.md](docs/USB_INPUT.md).

## Backups

### Full backup

You can make a full backup in two ways:
- with `dso3kb_dsomod_backup.upk`, which works on a stock scope;
- after installation, from the dsomod menu: **Tools → Full system backup**.

The backup changes nothing on the scope. It needs at least 256 MB free on the stick and
takes a few minutes. Don't unplug the stick or turn the scope off until it has finished.
At the end it reads every file back and checks it; if anything could not be written, it
says "the backup is NOT complete" and what is missing. Such a backup is not a backup:
make it again.

It is written to `dsomod_backup/<serial>_<date>_full/` on the stick. The scope has no
clock battery, so the date can show as 1970-01-01.

| File | What it is | What it is for |
|---|---|---|
| `eeprom.bin` | model, serial number and calibration data | **The part you cannot get anywhere else.** Keep it safe. |
| `mtd0_boot.bin`, `mtd2_dtb.bin`, `mtd3_kernel.bin` | raw images of the boot loader, device tree and kernel partitions | Can be written back over FEL/fastboot. |
| `fs_rootfs.tar.gz`, `fs_dso.tar.gz`, `fs_cache.tar.gz`, `fs_data.tar.gz` | the file systems, including the scope's calibration files in `/cache` | Restoring files. |
| `mtd1_cache.bin`, `mtd4_rootfs.bin`, `mtd5_data.bin` | raw images of the UBI partitions | Reference, and building an [emulator](#8-test-in-the-emulator-before-you-flash-recommended) image. **Never write these back raw**: that corrupts the flash. Restore from the `.tar.gz` files instead. |
| `info/` | system information, kernel log, versions | Troubleshooting. |
| `MD5SUMS` | checksums of all the files | Checking the copy. |

### Check the copy

After copying the backup to your PC, check it:
```sh
cd dsomod_backup/<serial>_<date>_full
md5sum -c MD5SUMS        # every line must end in "OK"
```

Also make sure `eeprom.bin` is there. If the scope could not read the EEPROM, the reason
is in `info/eeprom.err`.

### Keeping it safe

- Keep at least two copies, for example on your PC and on a second disk.
- Keep the backup private: it contains your serial number and calibration data.

### Kernel backups

The network kernel package saves the kernel automatically, in two places:
- **On the stick, every time:** `dsomod_backup/kernel/<serial>_<date>_kernel.uImage`.
  Copy it to your PC as well.
- **On the scope, once:** the original kernel, as `kernel_orig.uImage` in `/data/dsomod/` (in
  `/etc/dsomod/` when the scope has no data partition mounted).
  `dso3kb_dsomod_kernel_stock.upk` restores from this copy.

### Restore

`dso3kb_dsomod_restore.upk` (or dsomod menu → Tools → Restore from USB backup) puts back
settings, the model and serial number, calibration files, the EEPROM, `/dso` or the
kernel from a backup. It also puts them back after a FEL recovery. Identity, calibration
and EEPROM data are only taken from a backup of the same scope. The first run changes
nothing and writes a plan to the stick. Step by step: [docs/RESTORE.md](docs/RESTORE.md).

### When to make a new backup

- before you install a kernel package or a new version;
- after you run a self-calibration on the scope, because the calibration data changes.

## Uninstall and recovery

- **Start once without dsomod**, to see whether a problem comes from it: switch the scope on
  with a stick that has an empty file named `dsomod_safe`
  ([docs/RECOVERY.md](docs/RECOVERY.md#safe-mode-and-the-boot-menu)).
- **Remove the mods:** install `dso3kb_dsomod_uninstall.upk`. The official firmware and
  the kernel stay.
- **Put back settings, calibration or files from a backup:** `dso3kb_dsomod_restore.upk`
  ([docs/RESTORE.md](docs/RESTORE.md)).
- **Go back to the original kernel:** install `dso3kb_dsomod_kernel_stock.upk`. It uses
  the copy your scope saved when the network kernel was installed. The kernel inside the
  package is only a last resort.
- **The scope hangs at the boot logo or freezes after a settings change:** the saved UI
  settings may be damaged. Put an empty `dsomod_menu` file on a stick and plug it in, then
  dsomod menu → Tools → Reset scope UI settings. Over SSH or the USB console the same is
  `rm -f /data/setup/last.pho /dso/etc/aslf/*` and `/sbin/reboot`. Without dsomod, the
  community's factory reset daemon (`35-factory-reset-daemon`, off by default) or the SCPI
  command `PRIVate:FACTORY:RESET` do the same (forum reports; dsomod has not tested
  either on a hung scope).
- **The scope hangs after overclocking:** power-cycle it. Put an empty `DISABLE_OC` file
  on the stick if needed; the failsafe also switches overclock off after a crash.
- **The scope does not boot after a kernel install:** use FEL recovery. See
  [If the scope does not boot](docs/kernel.md#if-the-scope-does-not-boot) in the developer
  documentation, and note the warning above about newer units.

## Building from source

Everything that goes on the scope is compiled inside a container (`dsomod-env`: Debian with
an ARM cross compiler), so the host needs only a few tools.

In short, once the [files that are not in this repository](#3-add-the-files-that-are-not-in-this-repository)
are in place:

```sh
cd workspace
tools/extract_all.sh       # unpack the official firmware
cd custom_fw
make kernel                # the network kernel and its drivers (once)
make                       # dsomod and its packages
make kernel-upk            # the two kernel packages
make release               # checksums
ls -l out/
```

| Step | Command | Output |
|---|---|---|
| Unpack the official firmware | `tools/extract_all.sh` | `workspace/extracted/official/` |
| Container image (the first `make` builds it) | `make image` | `dsomod-env`, about 1.4 GB |
| Network kernel and drivers | `make kernel` | `kernel/build/out-net/`; the whole build tree takes about 1.3 GB |
| dsomod and the main, backup, restore, gencal, usbfix and uninstall packages | `make` | `out/*.upk` |
| Kernel packages | `make kernel-upk` | `out/dso3kb_dsomod_kernel_{net,stock}.upk` |
| Firewall kernel (optional) | `make kernel-fw` | `out/dso3kb_dsomod_kernel_fw.upk` |
| Checksums and the list of packages | `make release` | `out/SHA256SUMS`, `out/compatibility.json` |

### 1. Install the host tools

You need Linux on x86-64 with **rootless podman**, `make`, `gpg`, `python3`, `tar`,
`gzip` and `file`.

```sh
sudo dnf install podman make gnupg2 python3 file        # Fedora
sudo apt install podman make gnupg python3 file         # Debian / Ubuntu
```

Free disk space: about 3 GB for the firmware build, plus about 2 GB if you also build the
emulator.

Only for the [checks](#7-run-the-checks) and the emulator's helper scripts: `gcc`, `g++`,
`node`, Python with NumPy, SciPy and Pillow, and `mtools`.

### 2. Get the source

```sh
git clone -b slop_firmware https://github.com/smhgzll/hantek_dso2000_custom_firmware.git dsomod
cd dsomod
```

### 3. Add the files that are not in this repository

These files are copyrighted or specific to your device, so you have to provide them
yourself:

| File | Put it here | Needed for |
|---|---|---|
| Official firmware `dso3kb_20250418.upk` (from Hantek) | `resources/firmware/official/dso3kb_20250418.upk` | every package: the main package bundles it, and all packages use its manifest as a template |
| Hantek's GPL source release (`SourceCode.rar`) | unpack it so that `workspace/extracted/sources/SourceCode/linux_220412.tar.gz` exists | `make kernel` |
| Your scope's stock kernel | `workspace/extracted/dumps/hantek-kernel-156/uImage` | `make kernel-upk` (the stock package) and the boot logo of the network kernel |

Hantek's GPL source and the community firmware collection are linked from the EEVblog
thread [Hacking the DSO2x1x](https://www.eevblog.com/forum/testgear/hacking-the-dso2x1x/).

The stock kernel comes from your own backup (`dso3kb_dsomod_backup.upk`, see
[Installation](#installation)). The kernel partition is `mtd3_kernel.bin`; this cuts the
kernel image out of it:

```sh
K=dsomod_backup/<serial>_<date>_full/mtd3_kernel.bin
mkdir -p workspace/extracted/dumps/hantek-kernel-156
head -c $((64 + $(od -An -tu4 --endian=big -j12 -N4 "$K"))) "$K" \
  > workspace/extracted/dumps/hantek-kernel-156/uImage
```

The folder name says 156 because that is the kernel version on current scopes. If your
scope runs an older kernel, put that one here instead.

### 4. Unpack the official firmware

```sh
cd workspace
tools/extract_all.sh
```

This decrypts every `.upk` under `../resources/` into `extracted/official/<date>/` and
`extracted/mods/`. You can run it again at any time; it skips what is already unpacked.

### 5. Build the network kernel

Do this before the packages, also if you do not want to install the kernel: the main package
carries its WiFi and Ethernet drivers. To build without any network part, take `70-network`
out of `MODS` in `config.mk` and skip this step.

```sh
cd custom_fw
make kernel            # JOBS=8 make kernel uses 8 parallel jobs (default 4)
```

The first run builds the container image, which needs an internet connection and takes
the longest. Then `kernel/build.sh`:

1. unpacks Hantek's kernel source;
2. applies `kernel/patches/`, which add the NAND chip of newer scopes and fix the boot logo;
3. adds the network options from `kernel/net.config`;
4. builds the kernel (XZ-compressed) and its modules.

The build stops with an error if the kernel image is larger than 3 MiB, because the
scope's boot loader reads only the first 3 MiB.

The kernel shows Hantek's logo from your own stock kernel. `make kernel LOGO=dsomod` builds
it with dsomod's picture instead ([docs/kernel.md](docs/kernel.md#patches)).

### 6. Build the packages

```sh
make             # dsomod, then the six packages below
make kernel-upk  # _kernel_net.upk and _kernel_stock.upk
make kernel-fw   # only if you want it: _kernel_fw.upk (builds the firewall kernel first)
make release     # out/SHA256SUMS and out/compatibility.json
ls -l out/
```

`make` writes `dso3kb_dsomod_<version>.upk` and the `_backup`, `_restore`, `_gencal`,
`_usbfix` and `_uninstall` packages to `out/`. One of them alone: `make upk`, `make backup`,
and so on.

Each package is unpacked again after it is built and compared with its contents; the
build prints `[ok] verified` for it. `make kernel-upk` also refuses to build a network
kernel package if the kernel lacks the driver for any flash chip that Hantek's own kernel
supports. `make release` stops if a package of another version is still in `out/`: move it
away first.

Settings are in `workspace/custom_fw/config.mk`:
- `FW_VERSION`: the version in the package name and in the dsomod menu. For one build:
  `make FW_VERSION=0.10.1`.
- `BASE_FW`: the official firmware bundled in the main package. Leave it empty for a
  mods-only package; the scope must then already run 20250418.
- `MODS`: the mods to install, in install order.

Other useful targets:
- `make dsomod` rebuilds only the device tool and the hooks (`nograb.so`).
- `make plugins` packs the example plugins; `make plugin-sign` builds the tool that signs
  plugins ([docs/PLUGINS.md](docs/PLUGINS.md)).
- `make shell` opens a shell in the build container.
- `make clean` removes `build/` and `out/`, with everything you kept there.

### 7. Run the checks

These run on the PC, without a scope or an emulator:

```sh
for t in web sdk la gfx clock keys term trig align meas smooth cal jitter resp rate spectrum harm brand ext plugins; do
  make test-$t > /tmp/test-$t.log 2>&1 && echo "$t ok" || echo "$t FAILED: /tmp/test-$t.log"
done
```

The comment at the top of `workspace/custom_fw/Makefile` says what each one checks.

### 8. Test in the emulator before you flash (recommended)

```sh
cd emu
make suniv-qemu                  # build QEMU with the scope machine (once)
make usb                         # virtual USB stick with ../out/*.upk on it
NAND=build/nand.bin USB=1 suniv/run.sh
```

The screen is on `vnc://127.0.0.1:5901`. Install the packages there through
**Utility → Update → Update Firmware**, exactly as on the scope.

With the network kernel and the main package installed there, `USBNET=1` adds a wired
network: the web page is then on `http://127.0.0.1:8080`, SSH on port 2223 and SCPI on port
5025 of your PC.

```sh
NAND=build/nand.bin USB=1 USBNET=1 suniv/run.sh
```

`NAND=` takes a 128 MiB flash image, which must be inside the `workspace` folder. To make
one from your backup, run this in its `*_full` folder:

```sh
cat mtd0_boot.bin mtd1_cache.bin mtd2_dtb.bin mtd3_kernel.bin mtd4_rootfs.bin mtd5_data.bin \
  > ../../workspace/custom_fw/emu/build/nand.bin
```

For scopes with GD5F1GQ5 NAND (2023+ production), also set
`QEMU_EXTRA="-global spi-nand.jedec-id=0xc85100 -global spi-nand.oob-size=128"`. More
details, including how to test a kernel and how to pass a real WiFi dongle to the
emulator, are in [docs/emulator.md](docs/emulator.md).

### Troubleshooting

| Message | Fix |
|---|---|
| `official 20250418 not extracted (run tools/extract_all.sh)` | Check that `resources/firmware/official/dso3kb_20250418.upk` exists, then run step 4. |
| `linux_220412.tar.gz: Cannot open` (from `tar`) | Hantek's GPL source is missing (step 3). |
| `net kernel not built: run 'kernel/build.sh net'` (from `make`), `kernel not built: run 'make kernel' ...` (from `make kernel-upk`) | Run step 5 first. |
| `out/... is not a ... package: move it away first` (from `make release`) | A package of another version, or a file you added, is in `out/`. Move it somewhere else. |
| `missing .../hantek-kernel-156/uImage` | Add your stock kernel (step 3). |
| `network kernel lacks SPI NAND ...` | A file in `kernel/patches/` did not apply. Delete `kernel/build/linux` and run `make kernel` again. |
| `ERROR: uImage is ... bytes, U-Boot loads only 3145728` | The kernel configuration grew too much. Remove options from `kernel/net.config`. |
| podman permission errors | Use rootless podman as your normal user, not `sudo`. |

## Repository layout

```
docs/                       developer documentation
workspace/
├── custom_fw/              the firmware project
│   ├── config.mk           version, official firmware, mods
│   ├── src/dsomod/         dsomod (C): menu, instruments, web server and page, SCPI, kernel
│   │                       flasher; nograb.so, the in-memory hooks into the scope application
│   ├── mods/               one folder per mod: files plus install/uninstall scripts
│   ├── kernel/             network kernel: config fragments, patches, build, module staging
│   ├── templates/          the update scripts inside the packages
│   ├── scripts/            package builder (mkpkg.sh), release files (release_files.sh)
│   ├── tests/              checks that run on the PC (make test-...)
│   ├── emu/                QEMU emulators (suniv/ = model of the scope's SoC)
│   └── docs/NETWORK.md     network and kernel design notes, recovery
├── tools/                  .upk unpack/pack, firmware and flash dump extraction, record tools
├── sdk/python/             the web API from Python (dsomod_web.py, dsomod_multi.py)
├── plugins/                example plugins
├── ext/                    firmware for an ESP32 or RP2040 module on the USB port
└── toolchain/              container image with the cross compiler
gallery/                    photos and screenshots
```

Developer documentation is in [docs/](docs/README.md):

- [The UPK update file](docs/upk-format.md): its format, and how to unpack and build one
- [Mods and packages](docs/mods-and-packages.md): what the packages do on the scope, how
  to write a mod
- [The network kernel](docs/kernel.md): how it is built and written, and how to recover
- [Adding a USB network driver](docs/adding-drivers.md)
- [The emulators](docs/emulator.md)
- [The hardware test plan](docs/HARDWARE_TEST_PLAN.md): what to try on a real scope, safest
  first, and what to report

More detailed working notes are in `workspace/custom_fw/docs/NETWORK.md` (network and
kernel design) and the README files under `workspace/` (emulators, front-panel codes, the
FPGA protocol).

## Credits

- **DavidAlfa** and the EEVblog
  [Hacking the DSO2x1x](https://www.eevblog.com/forum/testgear/hacking-the-dso2x1x/)
  community: the USB console, bmp2png, date and factory-reset mods, the overclock
  procedure, and the firmware collection.
- **Hantek's GPL source release**: Linux 5.2.0-licheepi-nano, the base of the network
  kernel.
- **sigrok**: the fx2lafw firmware for the logic analyzers (GPL-2.0-or-later; the source is
  in `workspace/custom_fw/firmware/fx2lafw/`), and libsigrok's fx2lafw driver as the
  reference for the analyzer's commands. libsigrok's kingst-la2016 driver is the reference for the
  Kingst LA1010's protocol (facts only, no code); sigrok-util's script can take Kingst's files out of KingstVIS.
- **Linux's media drivers** (uvcvideo, videodev, videobuf2; GPL-2.0): the driver of the USB cameras, built from
  the network kernel's own source ([docs/CAMERA.md](docs/CAMERA.md#licence)).
- **Other upstream projects:** QEMU, Linux, linux-firmware (the open ath9k_htc firmware
  and the Ralink RT2870 firmware), wireless-regdb, and the Terminus font used by the menu.
- **BearSSL** (Thomas Pornin, MIT): TLS for the optional HTTPS, unmodified in
  `workspace/custom_fw/src/bearssl/`.
- **Inter** and **JetBrains Mono** fonts (SIL OFL 1.1) for the graphics engine
  ([docs/FONTS.md](docs/FONTS.md)).

## License

GPL-2.0; see [LICENSE](LICENSE).

- **Code written for this project:** GPL-2.0-or-later. This covers dsomod, the scripts,
  the mod scripts and the QEMU machine model.
- **Kernel patches:** GPL-2.0, like Linux.
- **Third-party files keep their own licences:**
  - the firmware files in `workspace/custom_fw/kernel/dl/firmware/` (the licence files
    are next to them);
  - the binaries and original scripts of DavidAlfa's mods (their author's terms);
  - the Terminus, Inter and JetBrains Mono fonts (SIL OFL 1.1; texts in `docs/licenses/`);
  - BearSSL (MIT; `docs/licenses/BearSSL.txt`).
- **Hantek's firmware, kernels and logos** are not part of this repository and are not
  covered by this licence.
