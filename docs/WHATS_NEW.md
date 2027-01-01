# What was new in each version

[← Back to the README](../README.md) · [Warnings](../README.md#-warnings-and-risks-read-this-first) · unofficial, AI-generated firmware

## What is new in 0.22.0: more pictures a second, and an Auto that finds the signal

**The screen.** The traces have a [layer of the display hardware](DISPLAY_LAYERS.md) of their own, Math and the FFT are worked out in integers, and the grid and the texts are only drawn when they change. On a real DSO2D15:

| Pictures a second | Before | Smooth (the default) | Fast |
|---|---|---|---|
| One channel, 1 kHz | 33 | 53 | 56 to 58 |
| One channel, 10 MHz | 33 | 57 | 58 |
| One channel with its FFT | 17 | 34 | 40 to 42 |
| Two channels | not measured | not measured | 45 |

"Before" is a build between 0.21.0 and 0.22.0, with **Refresh** at **Stock**. With the FFT, 0.18.0 made 6. **Display → page 3 → Refresh** chooses; with **Fast** the web page and the network are slower.

**Auto and the trigger.**

* **Auto looks at both channels** when none is on, or when those that are on have no signal. Each channel with a signal gets a **FREQ** box, when it has no box yet.
* **Trigger → page 2 → Sensitivity** is **Auto** on a new installation. After an update the stored setting stays: choose **Auto** once.
* **A level far outside the screen** (over SCPI) no longer triggers inside the signal.

**From [DavidAlfa's findings](../README.md#from-davidalfas-findings)**, with dsomod's own code: zoom out of the deep memory, the FFT's average and position, pictures as PNG in the background, readouts that can be read, factory defaults at the start,
the capture going on while a knob turns, and repairs of Stop, Normal, Scan, Roll, persistence and Self Cal. The README has the whole table, with what was tried on a real scope.

**Also new:** a crash of Hantek's program is written down (`dsomod crash`), and `dsomod cal check` refuses a signal that is not a clean sine.

**What ran where.** On a real DSO2D15, over the network: the pictures a second, the colours on the screen, the FFT, Auto, the trigger with 1 kHz beside 97.5 MHz, the values in Normal at slow time bases, a turning position knob. The rest has run in the emulator only.
**A step of the time base is not quicker on a real scope,** although it is in the emulator.

Every change: [CHANGELOG.md](../CHANGELOG.md). The driver package and the kernel packages are the same files as in 0.19.0 to 0.21.0.

## What is new in 0.21.0: longer captures on the logic analyzer

One user has an FX2 analyzer and an SLogic8 U2 running on a real DSO2D15 with 0.20.0: up to 2 MHz, but with the largest buffer only 250 kHz (FX2) and 1 MHz (SLogic8 U2) are reliable. This version is about that.

* **A longer reserve.** An analyzer sends without a pause, while the scope has other things to do as well. It may now be busy for up to a second before samples are lost, 0.8 seconds at 2 MHz; before, it was 0.13 to 0.16 seconds.
* **Less to do meanwhile.** The memory for the samples is taken before the analyzer starts, the samples before the trigger are put in order after the capture, and the screen writes only its status line.
* **Speed Test,** a new line on the Logic Analyzer screen, finds the highest rate that works with your analyzer and the **Buffer** you set, and sets it.
* **If too slow:** without a trigger, the scope captures again by itself, up to six times in all, when samples were lost.
* **SLogic8 U2: no more unnoticed holes in long captures.** In 0.20.0, up to 0.2 seconds of samples could be missing in a capture of 16 seconds without a word. Now a hole of more than about 45 ms at 1 MHz is seen, however long the capture is.
* **The message says why** samples were lost: the scope was busy too long, or USB is too slow for the rate. [What helps, and the settings to try](LOGIC_ANALYZER.md#when-samples-go-missing).
* **SLogic8 U2: a new capture no longer begins with the old one.** With 0.20.0 in the emulator, a capture straight after another one began with up to 0.16 seconds of samples from before. How it was on a real scope is not known.
* **A small repair:** in composite video, a colour picture could stay too bright after **Contrast** had been at −50, until the screen was opened again.

**It has run in the emulator only.** How much it helps on a real scope is not known. An FX2 analyzer has only 2 KB of memory of its own, 1 ms at 2 MHz; a longer reserve in the scope does not change that.

Everything else is as in 0.20.0. The driver package and the kernel packages are the same files as in 0.19.0 and 0.20.0.

## What is new in 0.20.0: Sipeed SLogic8 U2

**The Logic Analyzer works with the Sipeed SLogic8 U2** ("SLogic Combo 8"), a small USB logic analyzer with 8 channels. It is in the main package, and the analyzer needs no file. It is experimental.

* **D0–D7, 20 kHz to 20 MHz,** on the Logic Analyzer screen, as lines under CH1 and CH2, on the console and on the web page, with UART, I2C and SPI decoded.
* **Missing samples are noticed.** This analyzer loses samples without a word when the scope reads too slowly. dsomod compares their number with the time that has passed, keeps what came before the hole, and says so. [What it can see and what not](LOGIC_ANALYZER.md#sipeed-slogic8-u2-experimental).
* **The button.** The device has four functions and changes them with a button. When its light is not blue, the scope says what to do.
* **Its inputs take 3.6 V at most.** Do not connect it to a 5 V circuit.

When 0.20.0 came out, nobody had tried it with a real one. Since then one user has it running on a DSO2D15: up to 2 MHz, and 1 MHz to be safe with the largest buffer. Start with 1 MHz. [Step by step, with every message](guides/slogic8-u2.md)

Everything else is as in 0.19.0. The driver package and the kernel packages are the same files as in that release.

## What is new in 0.19.0: many more adapters, phones, faster video

**Many more WiFi and Ethernet adapters.** Until now dsomod had drivers for a few older WiFi chips and the common Ethernet ones. The new **driver package**, `dso3kb_dsomod_adapters.upk`, brings their drivers. It is a file of its own beside the main package, needs no new kernel, and is only worth installing when you have such an adapter or an iPhone.

* **WiFi 4:** Realtek RTL8188, RTL8191, RTL8192SU (`0bda:8174`) and their relatives, so also the TP-Link TL-WN722N **v2 and v3**. **WiFi 5:** most Realtek and MediaTek sticks. **WiFi 6:** those with MediaTek's MT7921AU. **Ethernet** with 2.5 and 5 Gbit/s.
* **The scope picks the driver itself,** by the adapter's USB ID, and says so on its screen when the adapter needs the driver package. Only that one driver is loaded, which left about 4 MB more memory free in the emulator.
* **What does not work:** WiFi 7, other WiFi 6 sticks, networks that allow WPA3 only, the 6 GHz band.

**The internet of a phone,** over its USB cable: USB tethering of an Android phone with the main package, Personal Hotspot of an iPhone or iPad with the driver package. The scope's screen says when to tap **Trust**. **Utility → System → Network → On** is enough, without a file on a stick.

**Utility → System → Adapter Report** (last page) writes what is plugged in, its driver and what the kernel said to the USB stick, without serial numbers and addresses. If your adapter works, or does not, that file helps the next person.

**None of these adapters and phones has been at a scope yet.** The drivers load in the emulator, the WiFi 6 part joined a WPA2 network there, and an Android phone's way of connecting worked up to the internet. [Every step, key and message](../README.md#the-driver-package-more-adapters-and-iphones) · [all adapters by their ID](ADAPTER_IDS.md) · [in detail](guides/network-adapters.md)

**Composite video is about three times as fast.** On a real scope, with a generator's test pictures, SECAM goes from 2.4 to 7.5 fields a second, PAL M draws 12, black and white 13 to 15. Each picture is one whole field now; before, a moving picture was put together from pieces of several. [VIDEO_IN.md](VIDEO_IN.md)

**Two faults repaired.**

* Hantek's program could stop when a message came while a menu was being painted; the screen came back after 10 to 15 seconds. dsomod's own messages were the cause ([why](PHOENIX_HOOKS.md#two-threads-phook_uih)). In the emulator 0.18.0 stopped in 3 of 3 runs of a test made for it, this version in none of 3.
* The fast way of reading the FPGA's memory could fall to a third of its speed at its first use after a start and stay there. Composite video then said `The stream stopped: no long pieces of the FPGA's ring`, and FM radio and the spectrum analyzer could be slower.

## What is new in 0.18.0: composite video on the scope's screen

**Utility → Apps → TV → Source → Video in.** The scope shows the picture of a composite video output at CH1 or CH2: the yellow socket of a home computer, a console, a camera or a recorder. A user who repairs 8-bit computers asked for it.

* **It finds everything by itself:** PAL (also PAL 60, M and N), NTSC, SECAM or black and white, 262 to 312.5 lines a field, with or without interlace, and the right V/div.
* **For repairs:** the top line gives the lines, the frequencies and the height of the sync, and says when the 75 Ω are missing. The web page's **TV** tab adds the brightest part, the colour burst and the colour carrier's frequency. [What each number should be](VIDEO_IN.md#what-the-numbers-say).
* **Fast** shows whole fields, as many as the processor manages. **Sharp** takes twice as many samples, for fine text and pictures that stand still.
* **What was tried:** made-up signals on a PC and recordings of them in the emulator. It has not run on a real scope and has not seen a real signal. How many pictures a second a scope reaches is not known; moving pictures will not be smooth.
* How to connect it, every key and every message: [VIDEO_IN.md](VIDEO_IN.md).

**The TV screen's keys moved.** **Source** (`Antenna` or `Video in`) is the first key, the others follow one place further down; **Range** is on page 2, **Rate** on page 3. The antenna's side works as before.

## What is new in 0.17.0: screen savers, WiFi that stays

**Utility → System → Screen Saver** (on page 2). When the scope has nothing to do it can show a large clock in place of an empty grid. It is off until you choose a time under **Start After**.

* **Flip Clock:** metal flaps that fall over. **Metal Dial:** a wrist watch's dial in brushed blue metal. **Weather:** the sky as it is outside, with five days. **Winter:** falling snow, a snowman, a decorated tree, and the days until the new year. **Scope Clock:** drawn with a green beam. **Mix** takes another one every ten minutes.
* They come after 1 to 60 minutes without a key: when no channel has a signal, when both channels are off, or always. Never while a trigger is waited for, the logger writes or a program measures.
* **V0** takes another one, any other key goes back to the scope. No setting changes.
* The weather needs the network and a city, which you type in on the web page (tab **Info**). Without a city nothing is asked.
* On a real DSO2D15 all pictures, the start by itself with both channels off, V0 and the menu were tried, with keys sent through the web page. Coming when no channel has a signal ran in the emulator only. [Step by step, and every message](SCREENSAVER.md).

**WiFi stays connected.** With 0.16.0 a WiFi adapter could stop to send when much was sent at once. The scope went on, but the web page, SSH and SCPI were gone until the adapter was taken out and put in again.

* It was a mistake in the kernel's USB driver that the new hub module of 0.16.0 brought to light, also without a hub. The module puts it right now ([how](RTLSDR.md#a-hub-at-the-scopes-port)).
* On the real scope that had lost its network this way, whole pictures were sent as fast as they went for 80 and for 90 seconds: nothing was lost, though the adapter had been too slow for the old driver 26 times.
* That was with the adapter plugged in directly. The corrected module with a hub, an RTL-SDR stick and a keyboard has run in the emulator only.

**A guard for the network.** The scope asks the router every 20 seconds. When it does not answer four times in a row, the scope starts the WiFi adapter again.

## What is new in 0.16.0: RTL-SDR sticks, a USB hub, DAB+, better FM radio

**Utility → Apps → RTL-SDR: the radio with a stick.** An RTL-SDR stick at the front USB port takes the place of the wire at CH1. It receives from 24 to 1766 MHz, and FM radio has no holes and no pieces, because every sample arrives.

* The screen, the knobs, the web page and the sound at GEN OUT are the same as in **SDR**. New bands: PMR 446, 433 MHz, 868 MHz, Air Band UHF, amateur radio up to 23 cm.
* **Sticks** with an RTL2832U and one of the tuners R820T, R820T2 or R828D. No driver has to be installed.
* On a real DSO2D15 one stick was tried, with FM radio: one short gap in about six minutes, and a new station's sound after a good second. The other bands and modes were tried in the emulator only.
* How to use it: [the first station](RTLSDR.md#the-first-station). Which sticks, the antenna, every message: [RTLSDR.md](RTLSDR.md).

**A USB hub at the front port.** The WiFi adapter now works in a hub, and an RTL-SDR stick beside it, so the web page stays reachable. Tried on a real DSO2D15 with an AR9271 adapter and one 7-port hub that has its own power supply. The receiver of a wireless keyboard fits in as well.

* It needs dsomod's network kernel. Nothing has to be set.
* **After each start of the scope** the stick has to be taken out of the hub and put in again once: the scope says so ([why](RTLSDR.md#plug-it-in)).
* The USB camera still needs the port for itself.

**FM radio with a wire is much better.** Nothing to buy and nothing to set: **Utility → Apps → SDR** as before. Measured on a real DSO2D15 with a plain wire, in a full FM band:

| | 0.15.0 | 0.16.0 |
|---|---|---|
| Stations in the list | 22 | 62 to 69 |
| From one station to the first sound of the next | 3 to 9 s | about 1.1 s |
| Signal to noise of the five clearest stations (from one record) | 4 to 8 dB | 15 to 32 dB |

Of 64 stations that were tried one after the other 55 came through. High tones are still a little rough: about 40 % of the signal is received, and the rest is calculated from it ([how](SDR.md#fm-radio-short-holes)).

**The radio's sound at GEN OUT** (D models). Headphones or an amplifier at the signal generator's socket, no PC needed: page 2, **F2** (**Gen Sound**). [Step by step](guides/sdr.md#without-a-pc-headphones-at-gen-out).

**Utility → Apps → DAB: digital radio.** The scope looks through Band III (174 to 240 MHz), shows which blocks there are and how strong they are, and lists their stations with bit rate, kind and language. **▶** in the web page's tab **DAB** plays a DAB+ station.

* On a real DSO2D15 with a plain wire: 19 stations in two blocks, found in 38 to 63 s. The stations of one block played, those of the other did not, because other signals cover it at the lower rate the sound needs.
* There is no DAB sound at GEN OUT: the scope's processor has no time left to decode it.
* [Step by step](DAB.md#step-by-step) and [which stations can be played](DAB.md#which-stations-can-be-played).

**The display off, on every screen.** The scope's own display disturbs an antenna at the input: a digital station had 4.2 dB with the usual picture and 8.1 dB without. Switch it off with **Display: on** on the web page, by holding the **Display** key for two seconds, or with **Utility → System → Display Off**; any key brings it back.
An input without an antenna shows no difference. [What the display disturbs, and how to see it yourself](DISPLAY_OFF.md#what-the-display-disturbs).

**Utility → Apps → TV: analog television, an experiment.** A PAL station from VHF (channels E2 to E12) in colour or black and white. It works with recordings of a made-up station. **On a real scope no picture has been seen yet**: there was no such station, and the processor is too slow for a smooth picture. [TV.md](TV.md).

**Repaired:**

* An app that was opened straight from another one (for example the voltmeter from the radio) could stay at its first message for ever.
* The main package needs less room while it is installed: about 18 MB of the scope's memory in place of about 24. With too little the scope says `Updated Failed! Error code is -5`, or the bar stands still, or the installation stops and the scope restarts; nothing is changed.

## What is new in 0.15.0: SDR, a radio receiver

**Utility → Apps → SDR** turns the scope into a radio receiver. Put a metre of wire into CH1, and it finds the stations, shows the strongest one in the middle of the spectrum and makes sound out of it, which you hear on the scope's web page.
Made after a wish of this scope's owner: the spectrum analyzer's picture, with the signal kept in the middle and demodulated.

* **Eleven bands from 5 kHz to 250 MHz:** FM radio, long, medium and shortwave, amateur radio, CB, air band, weather satellites, ships, very low frequencies, and **Free** for everything else.
* **All the usual modes:** FM radio, narrow FM, AM, upper and lower side band, and Morse code, with bandwidth, step and squelch.
* **Station name and radio text (RDS)** of FM stations, with the kind of programme and the station's clock.
* **Finds the stations by itself:** a list for each band; **Auto** goes to the strongest one, the trigger level knob to the next one.
* **The sound on the web page**, tab **SDR**: Play, volume, tuning with a click into the spectrum, and a WAV file of what you heard. Or **Save Sound** on the scope: every piece goes to the USB stick.
* **The sound comes in pieces** of up to 0.8 s with some seconds between them. On a real DSO2D15 a new piece comes every 2 to 3 s: the wire between the scope's chips is too slow for all of the FM band at once ([why](SDR.md#why-there-are-gaps)). There is **no DAB+** and
  nothing above 250 MHz ([what it cannot do](SDR.md#what-it-can-receive)).
* **Without gaps:** with **Pieces → Gapless** the sound goes on without a break ([step by step](guides/sdr.md#5-sound-without-gaps)): AM, side band, Morse code and narrow FM, and most FM radio stations: with a plain wire 22 of a full band's stations. The strongest are clean, weaker ones have noise, and part of the sound is filled in by the web page ([what to expect](guides/sdr.md#fm-radio-without-gaps)).

**Tested** on a real DSO2D15 with about a metre of wire: FM stations with their names, and the sound on the web page. All six modes on a PC and in the emulator, with made-up stations. Gapless ran on the real scope with 22 FM stations for 14 seconds each and with three of them for one to one and a half minutes, without a gap; the sound was judged mostly by numbers (its signal-to-noise ratio, the pieces the web page gets).

**The oscilloscope itself moves faster too.** Measured on a real DSO2D15, both channels on:

| | Before | 0.15.0 |
|---|---|---|
| nothing at the inputs, 10 ns/div | 21 pictures a second | 33 |
| a fast sine on both channels, 2 ns/div | 18 | 25 |
| the whole screen filled by the traces, 1 µs/div | 5 | 15 |

That is with **Display → Refresh → Stock** (page 3 of the Display menu), the quickest choice now. **Smooth**, the default, stops at 80 % of the processor, so the menus and the web page keep some time: about 21 pictures a second in the second row.
[All numbers](BENCHMARKS.md#0150-against-0140-a-real-scope-2026-12-21) and [what was changed](PERFORMANCE.md#what-phoenix-wasted).

How to use it: [SDR, step by step](guides/sdr.md#sdr-step-by-step). Everything else: [docs/SDR.md](SDR.md).

**Also new: Camera.** **Utility → Apps → Camera** shows a USB microscope camera on the scope's screen: live, frozen, 2 or 4 times as large, saved as a file. It works in the emulator with the recorded pictures of a real camera. On a real DSO2D15 that camera shows about 9 sharp pictures a second, and saving works.
It needs the network kernel, and a camera that sends Motion-JPEG. [Camera, step by step](guides/camera.md#camera-step-by-step).

## What is new in 0.14.0: impedance graph, part tester, spectrum zoom

Tested on a PC and in the emulator. On a real scope, a DSO2D15 (2026-12-20), it starts and keeps all settings, the spectrum was tried with a 100 MHz signal, and the impedance graph and the part tester open and close; **no part has been measured with those two there yet, and long captures
and the mouse have not been tried on a real scope**. How to use it: [impedance graph and part tester, step by step](guides/impedance-and-part-tester.md#impedance-graph-and-part-tester-step-by-step) and
[spectrum zoom, step by step](guides/spectrum.md#spectrum-zoom-and-harmonics-step-by-step).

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
Step by step: [a long capture on the logic analyzer](guides/logic-analyzer-long-capture.md#a-long-capture-on-the-logic-analyzer-step-by-step).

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
Step by step: [the mouse](guides/mouse.md#the-mouse-step-by-step).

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

Full list: [CHANGELOG](../CHANGELOG.md#0140-2026-12-20-pre-release-impedance-graph-part-tester-spectrum-zoom).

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

**Pictures:** [gallery](GALLERY.md#lcr-meter-and-voltmeter). **How to use it:** [step by step](guides/lcr-meter.md#lcr-meter-and-voltmeter-step-by-step) below. Everything else, with every message:
[METER.md](METER.md). Full list: [CHANGELOG](../CHANGELOG.md#0130-2026-12-20-pre-release-lcr-meter-and-voltmeter).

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
and on a real DSO2D15 with 500 kHz and 20 MHz. Details: [SMOOTHING.md](SMOOTHING.md#after-auto). Full list:
[CHANGELOG](../CHANGELOG.md#0126-2026-12-19-pre-release-auto-no-longer-pauses-a-filter-that-fits).

## What is new in 0.12.4

**Menu items that did nothing work again.** In 0.12.2 and 0.12.3, most of what dsomod adds to phoenix's menus was
shown but did not react: Smooth, Spikes and Level in CH1 and CH2, Auto Level, Sensitivity, Align and Qualify in
Trigger, Logic Analyzer and D0-D7 in Decode, Theme and the others in Display, Bode Plot and the Arb items in Wave
Gen, Logger in Measure, Harmonics in Math. Only Utility, with Apps and System, and Quick Save worked. The cause was
a wrong count of phoenix's own menu items, made in 0.12.2. If you have one of these two versions, please update.

**The Kingst LA1010 is set up on the scope alone.** No script and no Linux PC any more. In short (every button and
message is in [Kingst LA1010, step by step](guides/kingst-la1010.md#kingst-la1010-step-by-step)):

1. Download **KingstVIS for Linux** from [Kingst](http://www.qdkingst.com/en/download) on any computer and copy that
   one file, without unpacking it, to a USB stick.
2. Put the stick in the scope and open **Decode → Logic Analyzer**. dsomod takes the two files the analyzer needs
   out of it and shows how far it is.
3. When it says so, swap the stick for the LA1010 and press **RUN**. This is needed only once.

The setup was tried with Kingst's real download (KingstVIS 3.6.6), but in the emulator and with a virtual analyzer:
when this was written, nobody had used the driver with a real LA1010; since then
[one owner has](LOGIC_ANALYZER.md#kingst-la1010-experimental), and it works. Details, messages and how to report:
[LOGIC_ANALYZER.md](LOGIC_ANALYZER.md#kingst-la1010-experimental). Full list:
[CHANGELOG](../CHANGELOG.md#0124-2026-12-19-pre-release-menu-items-work-again-la1010-setup-on-the-scope).

## What is new in 0.12.3: Kingst LA1010 (experimental)

The fourth request from the same GitHub issue: the **Kingst LA1010**, a 16-channel USB logic analyzer. dsomod
0.12.3 reads eight of its channels, D0–D7, on the scope's front USB port, everywhere the cheap FX2 analyzers
already work: **Decode → Logic Analyzer** (trigger, UART, I2C and SPI decoding, `.sr` files for PulseView), the
lanes beside CH1 and CH2, and the web page's Logic tab. One old fault went with it: closing the Logic Analyzer
screen no longer resets the lanes' settings.

**When it was published it had never been connected to a real LA1010** (with 0.12.6 [one owner has done that](LOGIC_ANALYZER.md#kingst-la1010-experimental), and it works).
The driver follows what sigrok's open `kingst-la2016` driver documents about the device, and sigrok itself lists the LA1010 as untested. It was tested only against a virtual
LA1010 in the emulator, written from the same source: 1.35 million samples there had no error, which shows that
dsomod follows that description, not that the description is right.

The analyzer needs two files of Kingst's, once; [0.12.4](#what-is-new-in-0124) gets them without a PC tool.

What to expect: rates from 20 kHz to 16 MHz, not the 100 MHz on the box, because the LA1010 has no memory and the
scope's USB port has to keep up; how fast that is on a real scope is not known, so start with 1 MHz. Triggering is
in software. The steps in detail, the limits, and how to report what you find:
[LOGIC_ANALYZER.md](LOGIC_ANALYZER.md#kingst-la1010-experimental).

## What is new in 0.12.2: follower requests

A user of a first-revision DSO2D15 wrote in a GitHub issue after using 0.10 to 0.12, with a photo of the
smoothing note written over the measurement table. 0.12.2 does three of their four requests; everything
in 0.12.1 stays as it was. Tried in the emulator only (2026-12-19), installed as a package over 0.12.0,
with screenshots; not yet on a scope.
Full list: [CHANGELOG](../CHANGELOG.md#0122-2026-12-19-pre-release-follower-requests).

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
[MEASUREMENTS.md](MEASUREMENTS.md#statistics-the-digits-the-values-hold).

### Utility: Apps and System on page 1

**Utility** page 1 is now **Language, Sound, Apps, System, Update**; page 2 is **Pass/Fail, System Info,
Calibrate, FrontPanel Selftest, Legal Information**. Until 0.12.1 Apps and System were the last two items
of page 2. phoenix tells its own items apart by number, so moving ours in front of its items would have
renumbered them; dsomod gives phoenix's items their stock numbers back, and in the emulator each of them
still did its own job (Update asked for the stick, Calibrate opened its prompt, Sound switched).
Menu files have a new key for this, `after = N`
([NATIVE_UI_INTEGRATION.md](NATIVE_UI_INTEGRATION.md#adding-an-item)).

### The fourth request

Support for the Kingst LA1010 logic analyzer was not in 0.12.2. It came with
[0.12.3](#what-is-new-in-0123-kingst-la1010-experimental), as an experiment.

## What is new in 0.12.1

0.12.1 is the first version made on a real scope. The owner of a DSO2D15 connected it to the network,
fed it known signals (an Si5351 generator from 10 to 300 MHz, the scope's own generator, both probes on
one pin, then swapped) and reported what looked wrong; each fix was installed on that scope and measured
there, mostly from the scope's own numbers over SCPI and its memory, not from screenshots. The numbers
below are from that scope. Full list: [CHANGELOG](../CHANGELOG.md#0121-2026-12-18-pre-release).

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
  Analysis, limits and tests: [docs/TRIGGER_ENGINE.md](TRIGGER_ENGINE.md).

### The trigger

- **Holdoff works past 147.6 ms.** Hantek's software multiplies picoseconds by 125 MHz in 64-bit integers,
  which wraps round there: 1 s became 115 ms and 5 s 130 ms on the scope, so a long holdoff did almost
  nothing, as owners reported. dsomod writes the right count, up to 34 s: 1 s now gives 1.0 captures a
  second and 5 s 0.22 in Normal (6.5 before). Auto still captures without a trigger, as it should
  ([docs/TRIGGER_ENGINE.md](TRIGGER_ENGINE.md#holdoff)).
- **Trigger → Sensitivity → Auto**: the band around the level grows as wide as the noise on the edge needs,
  learned from the records and from what the trigger and the counter did, at most 0.8 of the signal past the
  level. A 1 kHz sine with ±0.3 V of a 10 MHz square on it was half a period off in 10 to 16 of 21 to 27
  captures, the "180° jumps" owners report; with Auto in none. The channel that is not the source gets the
  same for its frequency counter ([docs/TRIGGER.md](TRIGGER.md#auto)).
- **The trace stands still at the trigger.** Each record is placed by where the signal crosses the level between
  two samples: a 50 MHz edge moved by 0.43 ns rms at 50 ns/div and 0.48 with Average, now by 0.01 ns or less
  ([docs/TRIGGER.md](TRIGGER.md#horizontal-jitter)).
- **Auto locks with two different signals**: the slowest signal becomes the source and decides the time base,
  and the level goes where a wave has no second hump
  ([docs/TRIGGER.md](TRIGGER.md#auto-with-two-signals-dsomod)).
- The trigger level's marker is a ring with T in its source's colour; over a channel's marker one mark shows
  both, `2T` (it was always yellow and hid CH2's number).

### Measurements

- **One rule for the frequency counter and the screen.** The FPGA's counter compares every sample at the full
  rate; the screen has some of them. dsomod counts the screen's crossings of the counter's own level and band
  and compares: when the counter counts far more, it counts noise and Sensitivity Auto widens its band; when
  they agree, FREQ and PERIOD may show the counter where the screen alone cannot say (less than a period on
  the screen, or a ripple on a slower wave). A 10 kHz sine with another signal coupled in read `*****` at
  5 µs/div (the counter 0 to 308 kHz); now 10.00 kHz every second at 2, 5 and 20 µs/div
  ([docs/MEASUREMENTS.md](MEASUREMENTS.md#the-counter-against-the-frame)).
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
  as 808); none in 1000 reads now ([docs/STOCK_ISSUES.md](STOCK_ISSUES.md#wrong-values-from-the-fpga)).
- **Numbers stand still**: a changing value keeps its decimals, unit and place, on the screen and on the web page.
- The web page, the Logger and MQTT no longer show 0 for a measurement Hantek's software did not work out.

### Look and the rest

- **Display theme Amber Phosphor** (Display → Theme → Amber/Green): an old bench scope on graphite, CH1 in
  orange amber, CH2 in phosphor green, tuned on the scope's own panel
  ([docs/THEME_SPECIFICATION.md](THEME_SPECIFICATION.md)).
- WiFi gets its address back after the adapter was gone for a second; the generator's box, the trigger level
  and the markers follow changes over SCPI and from the web page; the clock in the status bar runs again.

### Found about the hardware

- The generator's output falls with the frequency: 62 % at 10 MHz, 30 % at 25 MHz.
- The sampling clock wanders by ±0.26 ns at about 1.48 MHz; CH2 passes half of what CH1 does at 150 MHz
  ([docs/KNOWN_ISSUES.md](KNOWN_ISSUES.md#what-the-hardware-does)).
- Each channel shows an edge about 1 ns later at 5 V/div than at 2 V/div; at the same V/div the two channels
  are within 1 ns of each other, with both probes on one pin ([docs/TRIGGER_ENGINE.md](TRIGGER_ENGINE.md#on-the-real-scope)).

### Not done yet

- **Alternate trigger** (the source changing from capture to capture): not built; it needs a test on the scope
  first ([docs/TRIGGER_ENGINE.md](TRIGGER_ENGINE.md#alternate-trigger)).
- Two slow independent sources were not tried (the test bench has one generator for low frequencies).
- At 50 ns/div the screen holds 0.7 µs of a 10 kHz sine: there FREQ of that channel is what Hantek's
  software makes of the ripple on it.
- The package was not installed as a package on the real scope; its files were, one by one.

## What is new in 0.12.0

New since 0.11.0, tested in the emulator only:

- **A smoother and quicker picture.** With two measurements on the screen 30 captures a second
  in place of 19 and more than a quarter of the CPU free, where nothing was left. Frames come at
  even intervals, and nothing is drawn or worked out under a screen that covers it
  ([docs/PERFORMANCE.md](PERFORMANCE.md), [the numbers](BENCHMARKS.md#0120-against-0110-emulator-2026-12-14)).
- **Less noise in a trace.** CH1 and CH2 menus, page 2: a low-pass, a filter that keeps peaks, one
  that keeps edges, each in five levels, and a spike remover. The screen says which bandwidth
  is left ([docs/SMOOTHING.md](SMOOTHING.md)).
- **Spectrum analyzer up to 500 MHz** from the scope's menu (Apps → Spectrum → `Range`), and six
  to seven times as many spectra a second. Above the scope's bandwidth the levels read low
  ([docs/SPECTRUM_ARCHITECTURE.md](SPECTRUM_ARCHITECTURE.md#native-and-extended)).
- **Lists in the menus.** An item with three values or more opens a list: turn V0, push it to choose.
- **One screen at a time**: opening a dsomod screen closes the one that would disturb it.
- **Web page:** arrows beside the knobs, clicks only, and new pictures for the screens.

## What is new since 0.1.0

The release before 0.11.0 was 0.1.0, the network firmware. The versions in between were never
released on their own. The full list is in the [CHANGELOG](../CHANGELOG.md). **Nearly all of it was
tested in the emulator only.**

| Area | New |
|---|---|
| **Menus** | the instruments are under **Utility → Apps**, the scope itself under **Utility → System**. C models do not show items that need the signal generator. Leaving the dsomod menu goes back to the scope without a reboot |
| **Instruments** | spectrum analyzer, Bode plot, harmonics, logic analyzer, measurement logger, arbitrary waveforms |
| **Measurements** | frequency, period, widths, duty cycle and edge times are exact for fast signals: within 0.1 % from 50 to 449 MHz, where Hantek's software is up to 26 % off. A note says when the sample rate is too slow. Amplitude above the bandwidth still reads low, as on any scope ([docs/MEASUREMENTS.md](MEASUREMENTS.md)) |
| **Trigger** | the trigger keeps working after a V/div change; **Auto Level** finds a signal the level misses; **Sensitivity** for small or noisy signals ([docs/TRIGGER.md](TRIGGER.md)) |
| **Freezes and keys** | a freeze and two crashes of Hantek's software while a record is read are fixed, and no key press is lost any more. A watchdog restarts the scope application when it crashes or hangs |
| **Look** | display themes, and a boot splash and dsomod menu in the same style; `Stock` keeps Hantek's look |
| **Web page** | the scope's front panel with working knobs and keys, **Screens** with every function one click away, and tabs for the record, the spectrum, arbitrary waveforms and the logic analyzer; a generator sweep; a Python SDK |
| **Network** | the clock from the internet with a time zone, `.local` name, more WiFi and Ethernet drivers, optional HTTPS, a list of addresses that may connect, a password for SCPI. The web page wants a password of your own |
| **Terminal** | a root shell on the scope's screen (Ctrl+Alt+T on a USB keyboard) and on the web page, with a list of what runs (`dsomod top`); the web server can be turned off from the scope's menus ([docs/TERMINAL.md](TERMINAL.md)) |
| **Safety** | a safe mode and a boot menu, an install that survives a power cut, a check of the model and the free space before anything is written, and packages to restore from a backup, calibrate the generator and fix the USB port |
| **Off by default** | audio analyzer, offline SDR, curve tracer, segmented memory, analog TV, external module, MQTT, plugins ([docs/EXPERIMENTAL.md](EXPERIMENTAL.md)) |
