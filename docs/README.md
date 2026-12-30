# Developer documentation

> **AI-generated firmware.** This branch (`slop_firmware`) was written by an AI, Anthropic's
> Claude, at the owner's request. For the network firmware only (WiFi, SSH, the web page)
> use the [`main` branch](https://github.com/smhgzll/hantek_dso2000_custom_firmware/tree/main).

These notes explain how dsomod is built, for anyone who wants to change it, check it, or
reuse parts of it. The user guide (warnings, installation, backups) is the
[README](../README.md) in the repository root. Read its warnings first.

## Guides

Step by step, for using the scope:

| Guide | What it covers |
|---|---|
| [guides/sdr.md](guides/sdr.md) | The radio receiver: the wire, the first station, the sound on the web page, without gaps, messages |
| [guides/network-adapters.md](guides/network-adapters.md) | WiFi and Ethernet adapters, Android phones and iPhones: which driver, each step and message |
| [guides/camera.md](guides/camera.md) | A USB microscope on the scope's screen |
| [guides/spectrum.md](guides/spectrum.md) | Spectrum analyzer: zoom and harmonics |
| [guides/lcr-meter.md](guides/lcr-meter.md) | LCR meter and voltmeter: the circuit, calibrating once, measuring |
| [guides/impedance-and-part-tester.md](guides/impedance-and-part-tester.md) | Impedance graph; naming parts and the pins of transistors |
| [guides/kingst-la1010.md](guides/kingst-la1010.md) | Setting up a Kingst LA1010 logic analyzer |
| [guides/slogic8-u2.md](guides/slogic8-u2.md) | Setting up a Sipeed SLogic8 U2 (Combo 8) logic analyzer |
| [guides/logic-analyzer-long-capture.md](guides/logic-analyzer-long-capture.md) | Long captures on the logic analyzer |
| [guides/mouse.md](guides/mouse.md) | The mouse: what can be clicked on each screen |
| [guides/backup-and-recovery.md](guides/backup-and-recovery.md) | Backups, uninstalling, ways back |

## Documents

| Document | What it covers |
|---|---|
| [FEATURES.md](FEATURES.md) | All features and where they are in the menus; the dsomod menu; the network |
| [WHATS_NEW.md](WHATS_NEW.md) | What each version brought, with examples |
| [GALLERY.md](GALLERY.md) | Photos of the real scope and pictures of every screen |
| [FIXES.md](FIXES.md) | Problems of Hantek's software that dsomod repairs |
| [HARDWARE.md](HARDWARE.md) | What is inside the scope: the chips, and how sure we are |
| [OVERCLOCKING.md](OVERCLOCKING.md) | Safe limits, profiles, trial starts, the safety net |
| [BUILDING.md](BUILDING.md) | Building the packages from source, the checks, where things are in the repository |
| [upk-format.md](upk-format.md) | The `.upk` update file: its layers, how the scope installs it, how to unpack and build one by hand |
| [mods-and-packages.md](mods-and-packages.md) | How the dsomod packages are put together, the install and uninstall order, how to write a mod |
| [kernel.md](kernel.md) | Why the kernel had to change; how the network kernel is configured, patched and built; how it is written to the scope and put back |
| [adding-drivers.md](adding-drivers.md) | Step by step: add a USB WiFi or Ethernet driver |
| [emulator.md](emulator.md) | The QEMU emulators: what they model, how to run them, how to test packages and kernels before they reach a real scope |
| [NATIVE_UI_INTEGRATION.md](NATIVE_UI_INTEGRATION.md) | How dsomod puts its items in phoenix's own menus, the `menu.d` format, how to test an item |
| [HARDWARE_TEST_PLAN.md](HARDWARE_TEST_PLAN.md) | A checklist for the first run on a real scope, safest first: what to back up, what counts as a pass, what to report |
| [RESTORE.md](RESTORE.md) | Putting settings, calibration, the EEPROM, `/dso` or the kernel back from a backup |
| [LOGIC_ANALYZER.md](LOGIC_ANALYZER.md) | The USB logic analyzer under Decode: supported analyzers, the screen, the console commands, the web page's Logic tab, how capture and decoding work, the emulator's virtual analyzer |
| [TERMINAL.md](TERMINAL.md) | The Terminal: a shell on the scope's screen with a USB keyboard and on the web page; `dsomod top`, `dsomod fetch` |
| [USB_INPUT.md](USB_INPUT.md) | USB keyboards and mice on the front port: the key map, your own keys, the mouse pointer, the limits |
| [GENCAL.md](GENCAL.md) | The signal generator's calibration: where it is stored, how the gencal package changes it |
| [CALIBRATION.md](CALIBRATION.md) | Research: what phoenix's channel calibration covers, where it is kept (`cali.dat`, the EEPROM), what runs it, what dsomod could add |
| [QUICK_FETCH.md](QUICK_FETCH.md) | Reading phoenix's whole waveform record: Quick Save, `dsomod wave`, the record's format |
| [ACQUISITION.md](ACQUISITION.md) | Memory depth and sample rate, phoenix's capture loop, the dead time between captures, why there is no segmented memory in hardware |
| [TRIGGER.md](TRIGGER.md) | phoenix's trigger types, what the FPGA's trigger cannot do, dsomod's pattern codes and Qualify |
| [MEASUREMENTS.md](MEASUREMENTS.md) | Frequency, period and edge times of fast signals, the note about a too slow sample rate, what to expect above 200 MHz |
| [SMOOTHING.md](SMOOTHING.md) | CH1, CH2 → Smooth, Level, Spikes: less noise and no spikes in a channel's trace, what that does to the bandwidth and to the measurements |
| [LOGGER.md](LOGGER.md) | Measure → Logger: the screen's measurements to a CSV file on the USB stick |
| [BODE.md](BODE.md) | Wave Gen → Bode Plot: the sweep, how each point is measured, the emulator's test circuit |
| [METER.md](METER.md) | Utility → Apps → LCR Meter, Impedance, Part Tester and Voltmeter: wiring, which resistor and frequency, transistors step by step, the calibration, accuracy, every message, how it works |
| [SDR.md](SDR.md) | Utility → Apps → SDR, a radio receiver: the bands, the antenna, the first station step by step, keys, the web page with the sound, station names and radio texts (RDS), every message, how it works and what it cannot do |
| [RTLSDR.md](RTLSDR.md) | Utility → Apps → RTL-SDR, the same receiver with an RTL-SDR stick at the front USB port, 24 to 1766 MHz: which sticks, the port and WiFi, the antenna, step by step, gain, correction, every message, how it works |
| [DAB.md](DAB.md) | Utility → Apps → DAB, digital radio: the stations that are on the air, and their sound on the web page: step by step, the screen, every message, how it works |
| [DISPLAY_OFF.md](DISPLAY_OFF.md) | The scope's display off and on, on every screen, from the web page, a key or a menu; what the display disturbs, measured |
| [SCREENSAVER.md](SCREENSAVER.md) | Utility → System → Screen Saver: clocks, the weather, a winter's night when the scope has nothing to do; step by step, what leaves the scope for the weather, every message |
| [TV.md](TV.md) | Utility → Apps → TV, an analog PAL television (VHF E2 to E12): the two modes, step by step, keys, the web page with the sound, every message, recordings, how it works, and what was tried for a faster wire |
| [VIDEO_IN.md](VIDEO_IN.md) | Utility → Apps → TV → Source → Video in, composite video (PAL, NTSC, SECAM) from a home computer, a console or a camera: how to connect it, step by step, keys, what the numbers say for a repair, when something is wrong, how it works |
| [CAMERA.md](CAMERA.md) | Utility → Apps → Camera, a USB microscope on the LCD: which cameras, with one port and with a hub, step by step, the keys, saving, every message, how the packets get their room in the USB controller |
| [HARMONICS.md](HARMONICS.md) | Math → Harmonics: THD, THD+N and the harmonics of a channel, how they are computed |
| [AWG.md](AWG.md) | The generator's arbitrary waveforms ARB1–ARB4: the Wave Gen items, shapes, CSV files, formulas, the web editor, phoenix's slot format |
| [CLOCK.md](CLOCK.md) | The clock: time from the network, time zone, an RTC module (DS3231, DS1307) |
| [WEB_API.md](WEB_API.md) | The web server's API: login rules, every endpoint, the binary waveform format, the Arb slots; the Python SDK |
| [WEB_ANALYZER.md](WEB_ANALYZER.md) | The web page's Analyzer tab: waveform view, values, cursors, FFT, waterfall, virtual channels, report |
| [EXPERIMENTAL.md](EXPERIMENTAL.md) | Phase 7: the experimental features, how to turn them on, what this hardware allows and what not; the audio analyzer |
| [EXT_MODULE.md](EXT_MODULE.md) | The external module: an ESP32 or RP2040 board on USB or Wi-Fi, its firmware, protocol and tests |
| [MQTT.md](MQTT.md) | The MQTT client: settings, topics and their JSON, commands, TLS, how it was tested |
| [PLUGINS.md](PLUGINS.md) | Plugins: the folder and manifest, menu items, events, SCPI commands, measurements, the web page's API, limits, the examples and tests |
| [PHOENIX_HOOKS.md](PHOENIX_HOOKS.md) | Every hook into phoenix, the checks that guard it, and how to turn it off |
| [IMPLEMENTATION_STATUS.md](IMPLEMENTATION_STATUS.md) | What is done, where it is in the menus, and what was tested in the emulator and on a real scope |
| [ROADMAP.md](ROADMAP.md) | The phases of the work and the rules every feature follows |
| [COMPATIBILITY.md](COMPATIBILITY.md) | Models, phoenix and kernel versions, NAND chips, USB adapters |
| [COMMUNITY_MODS.md](COMMUNITY_MODS.md) | The community's mods and fixes and how each one relates to dsomod |
| [KNOWN_ISSUES.md](KNOWN_ISSUES.md) | Known problems that are not fixed yet |
| [STOCK_ISSUES.md](STOCK_ISSUES.md) | Problems reviewers and owners reported with Hantek's own software, checked against phoenix 20250418, with what dsomod does about each; notes on the board |
| [PERFORMANCE.md](PERFORMANCE.md) | Even frames, no work for pictures nobody sees, one dsomod screen at a time |
| [DISPLAY_LAYERS.md](DISPLAY_LAYERS.md) | The traces in a layer of the display engine: how, when not, how to compare |
| [BENCHMARKS.md](BENCHMARKS.md) | Measured numbers, real scope and emulator kept apart |
| [RECOVERY.md](RECOVERY.md) | What can go wrong and every way back: safe mode, the boot menu, the watchdogs, the kept kernel, FEL |
| [SECURITY.md](SECURITY.md) | Passwords, who may connect, HTTPS, the firewall, signed plugins |
| [SPECTRUM_ARCHITECTURE.md](SPECTRUM_ARCHITECTURE.md) | The spectrum analyzer: screens, settings, knobs, how it works |
| [SPECTRUM_KNOWN_LIMITATIONS.md](SPECTRUM_KNOWN_LIMITATIONS.md) | What the spectrum analyzer cannot do on this hardware |
| [SPECTRUM_SCPI.md](SPECTRUM_SCPI.md) | The spectrum analyzer from SCPI, the web API and the command line |
| [SPECTRUM_FEATURE_MATRIX.md](SPECTRUM_FEATURE_MATRIX.md), [SPECTRUM_ANALYZER_RESEARCH.md](SPECTRUM_ANALYZER_RESEARCH.md) | Its planned and finished features, and the research behind it |
| [THEME_SPECIFICATION.md](THEME_SPECIFICATION.md) | Display themes: the file format, the themes that come with dsomod, your own |
| [OWN_SCREENS.md](OWN_SCREENS.md), [SPLASH.md](SPLASH.md), [BRAND.md](BRAND.md), [FONTS.md](FONTS.md) | The dsomod menu's look, the boot splash, the logo, the fonts |
| [UI_ARCHITECTURE.md](UI_ARCHITECTURE.md), [GRAPHICS_ENGINE_RESEARCH.md](GRAPHICS_ENGINE_RESEARCH.md), [GRAPHICS_BENCHMARKS.md](GRAPHICS_BENCHMARKS.md) | dsomod's graphics engine inside phoenix: how it works, the research, what it costs |
| [FPGA_INTERFACE.md](FPGA_INTERFACE.md) | The measurement FPGA and the ADC: which chips they are and why we think so, registers, records, trigger, generator, the decoded bitstream |

The changes from version to version are in the [CHANGELOG](../CHANGELOG.md).

Paths are given from the repository root. "The scope" means a Hantek DSO2C10, DSO2C15,
DSO2D10 or DSO2D15. Hantek's internal name for this family is `dso3kb`, which is why every
package name starts with it.

## How the pieces fit

```text
Hantek GPL source ──► kernel/build.sh net ──┬─► uImage ──► mkpkg.sh kernel ──► dso3kb_dsomod_kernel_net.upk
                                            └─► modules ──► kernel/stage_modules.sh ──► build/generated/70-network/

official .upk ──► tools/extract_all.sh ──► extracted/official/20250418/ ──┐
mods/<NN-name>/ ──────────────────────────────────────────────────────────┤
build/generated/<NN-name>/ ───────────────────────────────────────────────┤
                                                                          └─► mkpkg.sh install ──► dso3kb_dsomod_<version>.upk
```

`kernel/`, `mods/`, `build/` and `mkpkg.sh` (in `scripts/`) are under
`workspace/custom_fw/`; `tools/` and `extracted/` are under `workspace/`. `make kernel`,
`make` and `make kernel-upk` in `workspace/custom_fw/` run these steps ([BUILDING.md](BUILDING.md)).

## Working notes

The notes written while the work was done have more detail on some topics that these
pages leave out, such as the web UI, network SCPI and the model of the measurement FPGA:
[workspace/custom_fw/docs/NETWORK.md](../workspace/custom_fw/docs/NETWORK.md),
[emu/suniv/README.md](../workspace/custom_fw/emu/suniv/README.md) and the other README
files under `workspace/`. They are dated logs of what was found and tested, so some
details may be older than these pages.
