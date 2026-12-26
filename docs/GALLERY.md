# Gallery

[← Back to the README](../README.md) · [Warnings](../README.md#-warnings-and-risks-read-this-first) · unofficial, AI-generated firmware

## On a real scope

Photos of the owner's DSO2D15, from December 2026.

| | |
|---|---|
| ![The spectrum of a 20 MHz signal from 0 to 150 MHz, harmonics numbered H1 to H7](../gallery/dso2d15-spectrum-harmonics.jpeg) | ![The spectrum around 75 MHz, one MHz wide, with a mouse pointer on the screen](../gallery/dso2d15-spectrum-zoom-mouse.jpeg) |
| Spectrum of a 20 MHz signal, theme Amber Phosphor: the scope numbers the harmonics H1 to H7 | Zoomed in to 1 MHz around the third harmonic of 25 MHz. A wireless mouse is in the front port, its pointer beside the peak |
| ![The scope's RTL-SDR screen: FM radio, 21 dB over the noise, Gapless, no gaps so far](../gallery/dso2d15-rtl-sdr.jpeg) | ![A 7-port USB hub with the WiFi adapter, the receiver of a wireless keyboard and the RTL-SDR stick](../gallery/dso2d15-usb-hub.jpeg) |
| FM radio with an RTL-SDR stick (0.16.0). The station's name and frequency are blurred here and in the next three pictures; the pointer is the wireless keyboard's touchpad | The hub at the scope's front port: WiFi adapter, the keyboard's receiver, the stick |
| ![The bench by day: the scope plays FM radio, in front of it the hub, a speaker and a keyboard](../gallery/dso2d15-rtl-sdr-bench.jpeg) | ![The bench in the evening, the RTL-SDR screen in a red theme](../gallery/dso2d15-rtl-sdr-evening.jpeg) |
| The whole set-up. The sound goes from GEN OUT to the speaker | The evening before, without the keyboard, in another theme |
| ![A USB microscope over a small board; the scope above it shows the chip with its print](../gallery/dso2d15-camera.jpeg) | ![The same microscope from another side, the chip fills the scope's screen](../gallery/dso2d15-camera-microscope.jpeg) |
| Camera: a USB microscope over a small board, the print of its chip on the scope | The same from the other side. The WiFi adapter lies on the mat: the camera needs its port |
| ![The LCR meter on the scope shows 102.6 nF with an error of at most 1.9 percent](../gallery/dso2d15-lcr-100nf.jpeg) | ![Cables with clips, one resistor and a green capacitor](../gallery/dso2d15-lcr-wiring.jpeg) |
| LCR meter: a 100 nF capacitor | Its circuit: clips, one 1 kΩ resistor and the capacitor |
| ![A 10 MHz square wave with the note CH1 Low-pass 3: up to 29 MHz](../gallery/dso2d15-lowpass-10mhz.jpeg) | ![A workbench with the scope on top of the drawers](../gallery/dso2d15-lcr-bench.jpeg) |
| A 10 MHz square wave, smoothed with **CH1 → Smooth → Low-pass**, level 3 | The bench, with the LCR meter at work |

10 MHz from a home-made generator with a Si5351:

<img src="../gallery/dso2d15-si5351-10mhz.jpeg" width="380" alt="The scope above a home-made signal generator with a Si5351">

Older photos:

| | |
|---|---|
| ![Front of a DSO2D15 with the spectrum analyzer on its screen](../gallery/dso2d15-spectrum.jpeg) | ![A DSO2D15 above a workbench, its probe on a Si5351 signal generator](../gallery/dso2d15-spectrum-bench.jpeg) |
| DSO2D15 with 0.11.0: the spectrum analyzer from 0 to 150 MHz, a WiFi dongle in the front port | The same scope at work, measuring a Si5351 signal generator |
| ![DSO2D15 with a WiFi dongle in the front USB port](../gallery/dso2d15-wifi-dongle.jpeg) | ![The web page of version 0.1.0 in a browser](../gallery/web-ui-live-screen.jpeg) |
| DSO2D15 on WiFi, with a USB dongle in the front port | The web page of 0.1.0, as on the `main` branch; the present one is [below](#the-web-page) |

## Screen savers

New in 0.17.0: [what they do and how to switch them on](SCREENSAVER.md). Screenshots from the
[emulator](FEATURES.md#qemu-emulator), with London as the city; on a real scope they are the same pictures.
The weather is from [Open-Meteo.com](https://open-meteo.com/).

| | |
|---|---|
| ![Flip Clock: metal flaps show 13:26, below them the date, 13 degrees and the seconds](../gallery/scope-saver-flip.png) | ![Metal Dial: a dial in brushed blue metal with three hands, the date and the weather beside it](../gallery/scope-saver-dial.png) |
| **Flip Clock**: metal flaps that fall over | **Metal Dial**: the hands, the date and the weather |
| ![Weather: a large clock in front of a cloudy sky, below it the forecast for five days](../gallery/scope-saver-weather.png) | ![Winter: a snowy night with a snowman, a decorated tree and a house, the clock and the days until the new year](../gallery/scope-saver-winter.png) |
| **Weather**: the sky as it is outside, and five days | **Winter**: snow falls, the lights on the tree change |
| ![Scope Clock: a clock and a Lissajous figure drawn in green like on an old scope](../gallery/scope-saver-scope.png) | |
| **Scope Clock**: drawn with a beam, the figure turns | |

## Composite video

Newer than 0.17.0, not in a release yet: [the TV screen's source Video in](VIDEO_IN.md). A made-up NTSC test picture,
played from a recording in the [emulator](FEATURES.md#qemu-emulator); it has not run on a real scope yet.
The fields a second in the top line are the emulator's.

![The TV screen with Video in: colour bars, grey steps and fine stripes; the top line says NTSC, 262 lines, 59.92 Hz, 15.70 kHz](../gallery/scope-composite-video.png)

## LCR meter and voltmeter

New in 0.13.0. The first four are screenshots of a **real DSO2D15** (theme Amber Phosphor, 10X probes, one 1 kΩ resistor), taken on 2026-12-19.
The last two are from the [emulator](FEATURES.md#qemu-emulator) (theme Ocean Blue).

| | | |
|---|---|---|
| ![LCR Meter showing 102.6 nF with an estimated error of 1.9 percent](../gallery/scope-lcr-capacitor.png) | ![LCR Meter showing 25.36 µH at 100 kHz with an estimated error of 2.3 percent](../gallery/scope-lcr-coil.png) | ![LCR Meter showing 34.8 µH at 1 kHz with an estimated error of 49 percent and an advice](../gallery/scope-lcr-advice.png) |
| Real scope: a 100 nF capacitor at 1 kHz. A handheld LCR meter showed about 102 nF | Real scope: a small coil at 100 kHz. The handheld meter showed about 24.4 µH | Real scope: the same coil at 1 kHz, where it is nearly all wire. The error shown is ± 49 %, and the meter asks for 1 MHz |
| ![Table of how CH2 differs from CH1 at each V/div](../gallery/scope-lcr-calibration.png) | ![LCR Meter with the message to check the wiring](../gallery/scope-lcr-wiring.png) | ![Voltmeter with 1.467 V on CH1 and 1.471 V on CH2](../gallery/scope-voltmeter.png) |
| Real scope: calibration, how CH2 differs from CH1 at each V/div | Emulator: the inputs get another signal. The meter asks to check the wiring and shows no value | Emulator: the voltmeter on DC+AC, a 3 Vpp sine on 1 V DC |

## On the scope's screen

Screenshots from the [emulator](FEATURES.md#qemu-emulator) with version 0.11.0 and test signals, in the theme
Ocean Blue. They show what the screens look like, not what a real scope measures.

| | | |
|---|---|---|
| ![The Apps side menu beside two waveforms](../gallery/scope-apps-menu.png) | ![Spectrum of a square wave with a peak table](../gallery/scope-spectrum-peaks.png) | ![Spectrum with three markers](../gallery/scope-spectrum-markers.png) |
| **Utility → Apps**: the instruments in one menu | Spectrum with the peak table (10 MHz square wave) | Markers, one of them relative to the first |
| ![Spectrum above a waterfall](../gallery/scope-spectrum-waterfall.png) | ![Density display of a drifting tone](../gallery/scope-spectrum-density.png) | ![Tracking generator curve of a low-pass filter](../gallery/scope-spectrum-tracking-generator.png) |
| Waterfall: a tone that moves up and down | Density: how often each level occurs | Tracking generator: a low-pass filter (D models) |
| ![EMI pre-scan with limit lines and a peak table](../gallery/scope-spectrum-emi.png) | ![Constellation, vector, eye and spectrum of a QPSK signal](../gallery/scope-spectrum-vsa.png) | ![Bode plot with gain and phase](../gallery/scope-bode.png) |
| EMI pre-scan with limit lines; the line at the bottom warns of a clipped input | VSA: a QPSK signal, computed on a PC and loaded from a file | Bode plot: gain and phase of a low-pass filter (D models) |
| ![Harmonics table over a square wave](../gallery/scope-harmonics.png) | ![Waveforms with the line of the running logger](../gallery/scope-logger.png) | ![Eight digital channels with UART decoding](../gallery/scope-logic-analyzer.png) |
| Harmonics: THD and H2 to H10 of a square wave | Logger: a row to the USB stick every second | Logic analyzer: 8 channels, UART decoded |
| ![Output of dsomod fetch in the terminal](../gallery/scope-terminal-fetch.png) | ![Output of dsomod top in the terminal](../gallery/scope-terminal-top.png) | ![First page of the dsomod menu](../gallery/scope-dsomod-menu.png) |
| Terminal on the scope: `dsomod fetch` | `dsomod top`: what runs, with processor time and memory | The dsomod menu |
| ![Network page of the dsomod menu](../gallery/scope-dsomod-network.png) | ![Overclock page of the dsomod menu](../gallery/scope-dsomod-overclock.png) |  |
| dsomod menu → Network, with example settings | dsomod menu → Overclock: read [the limits](OVERCLOCKING.md#overclocking-safe-limits) first |  |

The side menus that are new, or have new items:

![Eight side menus: Utility, Apps, Spectrum, three pages of System, Display and Trigger](../gallery/scope-menus.png)

The themes, all with the same two signals. From the top left: Stock (Hantek's look), Ocean Blue,
Neon Lab; Candy Scope, Spectrum HD, Retro CRT; Amber Classic, Daylight, Stacked Lanes.

![Nine pictures of the same waveforms, one for each theme](../gallery/scope-themes.png)

## The web page

In a desktop browser, from the same emulator.

| | |
|---|---|
| ![Web page with the front panel of the scope](../gallery/web-front-panel.png) | ![Web page with spectrum and waterfall](../gallery/web-spectrum.png) |
| **Scope**: the front panel with working keys and knobs; below it every screen, one click away | **Spectrum**: the scope's spectrum analyzer with a waterfall |
| ![Web page with a record, its values and its FFT](../gallery/web-analyzer.png) | ![Web page with logic channels and a decoded list](../gallery/web-logic.png) |
| **Analyzer**: the record, its values and its FFT | **Logic**: capture, UART and I2C decoded |
| ![Web page with a chart of the frequency over time](../gallery/web-logger.png) | ![Web page with the arbitrary waveform editor](../gallery/web-arb.png) |
| **Logger**: measurements over time | **Arb**: make a waveform and write it to the generator (D models) |
| ![Web page with the SCPI console](../gallery/web-scpi.png) | ![Web page with a root shell](../gallery/web-terminal.png) |
| **SCPI** console with a list of commands | **Terminal**: a root shell in the browser |
