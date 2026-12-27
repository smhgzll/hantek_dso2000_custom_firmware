# Roadmap

The aim is not a separate scope application. The scope should keep Hantek's own interface,
with new features in the menus where a user would look for them:

* logic analyzer under Decode;
* FFT additions under Math;
* new measurements under Measure;
* Bode plot under the generator;
* persistence under Acquire/Display;
* waveform transfer under Save/Recall.

The dsomod menu stays a small menu for system matters: overclock, backups, mods,
developer tools. How features get into phoenix's menus:
[NATIVE_UI_INTEGRATION.md](NATIVE_UI_INTEGRATION.md).

What is already done, item by item: [IMPLEMENTATION_STATUS.md](IMPLEMENTATION_STATUS.md).

## Rules for every feature

1. Check what already exists and whether the hardware can do it: an ARM926 at 408 MHz with
   no FPU, 64 MB RAM, one USB controller, and an FPGA whose registers are only partly
   known.
2. Find the phoenix menu it belongs to and the point where phoenix can be extended. Use
   the first possible way: a native menu item; an overlay opened from a native item; a
   dsomod screen opened from a native item; the web page; the dsomod menu.
3. Build it, test it in the suniv emulator, run the regression tests, document it, build
   the packages.
4. No menu item for a feature that does not work yet. No made-up test results,
   benchmarks or hardware support claims. An emulator test is not a hardware test.
5. Kernel, bootloader, FPGA and calibration changes go in separate packages that the user
   installs by hand after a backup. Nothing writes to a real scope automatically.
6. No Hantek firmware files and no personal calibration data in the repository or in CI
   artifacts.

## Goals by priority

The work still to do, most important first. Each goal is built and tested in the emulator
first. Goals marked *scope* can only be finished on a real scope; the emulator result is
not a hardware result.

### 1. Critical: nothing may leave the scope unbootable

These come before the first install on a real scope. The rows refer to
[RECOVERY.md](RECOVERY.md#the-risks).

| # | Goal | RECOVERY.md |
|---|---|---|
| 1.1 | **Done.** Boot and system files are synced before they replace the old ones: the `inittab` edits of `10-usb-console`, `mdev.conf`, `passwd` and `shadow` of `70-network`, and the same files in the uninstall package | U8, B4, B16 |
| 1.2 | **Done.** A power cut while the main package installs leaves either the old or the new files: files that are already identical are skipped, the others are written next to the old ones, synced, then renamed; a switch cut short is finished at the next start. This covers Hantek's firmware step and the mods' files | B1, B2 |
| 1.3 | **Done.** The packages refuse a scope that is not a suniv DSO2000 (device tree, flash partitions, model), and a flash or stick without room for what they write | B14, B9 |
| 1.4 | **Done.** One package or recovery command at a time: a lock that every package, the recovery scripts and the commands that write the flash or the EEPROM take | B15 |
| 1.5 | **Done.** Writing the device tree in the restore package survives a power cut, as the kernel does (a kept copy, the UART, a repair run); the restore's files go in through the file switch | U5, B17 |
| 1.6 | **Done.** Worst-case tests: every settings file damaged or empty, the USB stick pulled during a restore and a backup, phoenix's start script damaged by a power cut | B3, B8, B13 |

### 2. High

| # | Goal |
|---|---|
| 2.1 | **Done.** Emulator and regression gaps: rebuild the shared emulator, menu tests at low load, the menu-state test, the logger with a USB stick, a current image for every emulator instance, the logic analyzer's test vectors |
| 2.2 | **Done.** Graphics problems: ~~the compact layout after a renderer switch needs a restart~~ (done: the status bar follows Display > Renderer at once); ~~phoenix paints over toasts too soon~~ (done: dsomod's toasts stay 2.5 to 5 s); ~~a fast path for rounded boxes~~ (done: the same pixels, 2.9 to 4.2 times faster, `make test-gfx`) |
| 2.3 | **Done** in the emulator. Benchmarks: the spectrum analyzer, and the graphics engine's CPU time and memory (relative in the emulator; real values *scope*): `dsomod bench`, results in [BENCHMARKS.md](BENCHMARKS.md#emulator-suniv-qemu-single-measurements); the real scope's in 2.6 |
| 2.4 | **Done** in the emulator. Compatibility: every feature checked against the four models and against phoenix's own functions, with all features on at the same time: `models.py`, `all_on.py`, [COMPATIBILITY.md](COMPATIBILITY.md#features-by-model); on real scopes in 2.6 |
| 2.5 | Calibration: ~~find out what phoenix's calibration covers and how it is stored~~ (done: [CALIBRATION.md](CALIBRATION.md)); ~~show it, read only~~ (done: `dsomod cal`, Utility → System → Cal Info, in the emulator); ~~check a channel against a reference, writing nothing~~ (done: `dsomod cal check`, in the emulator); ~~a channel's frequency response with an external generator~~ (done: `dsomod cal resp`, a CSV and optionally a spectrum analyzer profile, in the emulator: [CALIBRATION.md](CALIBRATION.md#dsomod-cal-resp)); left for after the first real measurements (*scope*): the measurements corrected for frequency, and the generator's flatness. Both need a real channel's response from `dsomod cal resp` to correct with; the emulator's front end is flat, so nothing built there could be checked. Correcting also has to change phoenix's own readings on the screen, or the screen and the web page would disagree. Separate package, never automatic (rule 5) |
| 2.6 | The [hardware test plan](HARDWARE_TEST_PLAN.md) on a real scope (*scope*, the owner's decision) |
| 2.7 | Trigger and trace stability, research first. Built (emulator only): Trigger → On V/div, which writes the band for the new step after a V/div change (Fix Band, the default; in the emulator a 100 mV sine that stopped triggering after the V/div knob went from 20 to 100 mV/div triggers again) and can bring back a level the knob held at the edge of the screen (Keep Volts) ([TRIGGER.md](TRIGGER.md#on-vdiv-dsomod)); Trigger → Auto Level, which puts a level that misses the signal in its middle ([TRIGGER.md](TRIGGER.md#auto-level)); Trigger → Sensitivity, half or twice the band ([TRIGGER.md](TRIGGER.md#sensitivity)); `dsomod segments jitter`, which measures how far the edge moves between Segments' records; and, since 0.12.1, the trace placed between the samples, measured on a real scope: 0.01 ns rms at the trigger for a 50 MHz signal at 10 and 50 ns/div, 0.09 to 0.48 ns before ([TRIGGER.md](TRIGGER.md#between-the-samples-dsomod)). What is left is the scope's own clock. First findings: [TRIGGER.md](TRIGGER.md#stability-the-band-auto-set-and-jitter-research): the band is set from the V/div at the moment the level is set, and a later V/div change keeps it; a test for the real scope is there; when the V/div changes the level keeps its place on the screen, not its value in volts, so it can end up outside the signal: [STOCK_ISSUES.md](STOCK_ISSUES.md#the-level-moves-when-the-vdiv-changes)) (reported by the owner on a real scope: the trace wanders and will not lock when set by hand, until Auto Set; jitter). Questions: what Auto Set sets that a manual setup misses (level, coupling, holdoff, noise rejection); how far the trace jumps between frames at fast time bases, since the FPGA gives the trigger position to the sample only ([FPGA_INTERFACE.md](FPGA_INTERFACE.md): status bits 2–4) and whether dsomod's renderer can align each frame on the interpolated crossing; whether the emulator shows the same (its trigger is snapped to the sample grid) |

### 3. Research before building

Each needs a check that it can work before any code.

| Area | Questions |
|---|---|
| Spectrum analyzer | native 0–150 MHz (*scope*); the extended 0–500 MHz response and its calibration; ADC interleaving and alias detection; HDR spectrum; cross-correlation noise reduction; real RBW, noise floor and SFDR (*scope*); phase noise and zero span (*scope*) |
| Measurements | ~~how phoenix computes its automatic measurements, why the readings jump between frames, and whether dsomod can give steadier ones~~ (done for the time measurements: [MEASUREMENTS.md](MEASUREMENTS.md), in the emulator). Left: a check against a generator (*scope*); VPP, RMS and the mean from the whole record |
| FPGA bitstream | decoded with Project Apicula on 2026-12-11, in an isolated container ([FPGA_INTERFACE.md](FPGA_INTERFACE.md#decoded-with-project-apicula-2026-12-11)): the role of every used pin, the ADC's interface (32 differential double-data-rate lines and a data clock), the in-package memory, and the only constant table, the generator's 12-bit sine. No ADC set-up table. Open: whether logic sets the ADC up; a simulation needs the clock and reset networks Apicula does not decode for the GW2A (weeks, uncertain). Registers phoenix does not use are not traced. dsomod never changes or redistributes the bitstream |
| Acquisition | direct access to the acquisition buffer (today dsomod reaches the FPGA only through phoenix: [FPGA_INTERFACE.md](FPGA_INTERFACE.md)); segmented acquisition in hardware ([ACQUISITION.md](ACQUISITION.md)) |
| Logic analyzer | how closely analog and digital line up (*scope* and an analyzer) |
| Decoding | phoenix lowers the memory depth to 4K when decoding starts ([STOCK_ISSUES.md](STOCK_ISSUES.md#decoding)): decode the whole record (up to 8M points) with dsomod's UART, I2C and SPI decoders, on the scope or in the web Analyzer; UART bytes as characters |
| Display | an XY view drawn from the record, since a review found phoenix's poor; ~~a warning when the signal may be aliased at slow time bases~~ (done, in the emulator: [MEASUREMENTS.md](MEASUREMENTS.md#when-the-points-cannot-show-the-signal)) |

### 4. Later

| Area | Goals |
|---|---|
| phoenix | a wider map of phoenix's functions; thread, memory and CPU profiles; less polling and copying; one event-driven internal API; measurement accuracy and speed; open replacements for parts of phoenix |
| Analysis | eye diagram and jitter; histograms and statistics; Math filters in phoenix's menu; SWD, JTAG, MIDI and Modbus decoders; decoders on the scope's logic analyzer screen; cursor and pass/fail additions |
| Other | control of an external RF generator; PulseView over the network |

Not possible with this hardware: radio or TV without gaps (in pieces: [SDR.md](SDR.md)), the scope as a USB sound card
([EXPERIMENTAL.md](EXPERIMENTAL.md#what-the-hardware-allows)).

Decisions left to the owner: version numbers and releases, publishing, tests on a real
scope, the kernel packages, the brand artwork.

## Phases

### Phase 1: native menu infrastructure (done in the emulator)

| Item | State |
|---|---|
| Menu extension API (`menu.d` files) | done, emulator-tested |
| Firmware checks | done for all hooks (code/literal checks for fixed addresses; exported names for menus) |
| Native menu injection | done (copy of the menu file with items appended) |
| Callback hooks | done (dispatcher in front of phoenix's callback) |
| Shared state | choice items read `KEY=VALUE` setting files; done for the current needs |
| Native rendering (overlays over phoenix) | done later: the overlay in phase 5 ([PHOENIX_HOOKS.md](PHOENIX_HOOKS.md#the-overlay-povlc)), then dsomod's graphics engine |
| Input handling | phoenix's own buttons only; no new keys or knob handling yet |
| QEMU native menu tests | done (`emu/suniv/tests/native_menu.py`) |
| Fallbacks | done (stock menu on any mismatch, `NATIVE_MENU=0`) |
| First items | Utility: `dsomod`, `USB Devices`, `Network`, `Net Info` |

Left in phase 1: test the items on a real scope; regression tests for menus other than
Utility. (The overlay that was listed here was built in phase 5.)

### Phase 2: stability and community fixes (done in the emulator, versions 0.3.0 and 0.4.0)

| Item | State |
|---|---|
| Phoenix watchdog | done: restart, safe mode after quick deaths, give up after four; log; message on screen |
| Quick Fetch | done: Save/Recall → Quick Save, `dsomod wave`, PC converter ([QUICK_FETCH.md](QUICK_FETCH.md)) |
| USB health check | done: USB error count from the kernel log in Utility → System → USB Devices |
| NAND health | done: Utility → System → Flash Health |
| Security | done: new password before first use, SSH lock while the default is set, review of the rest ([SECURITY.md](SECURITY.md)) |
| Messages from any program | done: `dsomod toast`, used by the watchdog and Quick Save |
| Backup and restore | backup: done since 0.1.0; guided restore: done in 0.4.0, separate package and dsomod menu → Tools ([RESTORE.md](RESTORE.md)) |
| Generator calibration | done in 0.4.0: separate gencal package with a backup first; Utility → System → Gen Cal shows the values ([GENCAL.md](GENCAL.md)) |
| Forum fixes | generator calibration: built (above); restore after a FEL recovery: the restore package's `identity` item; recovery notes from the forum in the README. The USB fix: studied, not built. Survey: [COMMUNITY_MODS.md](COMMUNITY_MODS.md#forum-survey) |

Left in phase 2: real-scope tests of everything above.

### Phase 3: USB and networking (done in the emulator, version 0.5.0)

| Item | State |
|---|---|
| More WiFi drivers | `rtl8xxxu` and `mt7601u` with firmware in 70-network, loaded by default; no dongle tested. 0.19.0: many more in the adapters package, RTL8188EUS and RTL8192SU too ([guide](guides/network-adapters.md)); WiFi 6 with the MT7921AU, through the backports project; no adapter tried |
| USB Ethernet | done before phase 3 (asix, ax88179, r8152, cdc_ether), emulator-tested |
| USB networking gadget | done: `USB_NET=ecm` or `rndis`; the console or the network, not both (USB endpoints): dsomod menu → Tools → Back USB port switches; no PC tested |
| USB hubs | nothing to add: the kernel has hub support, and in the emulator the USB stick and the network adapter sit behind a hub when both are plugged in; the endpoint limit is in [KNOWN_ISSUES.md](KNOWN_ISSUES.md#usb-keyboard-and-mouse). Not tested on a real scope |
| USB keyboard/mouse | done: `dsomod usbkeys`, keys work the front panel, since 0.14.0 the mouse has a pointer in phoenix and in dsomod's screens ([USB_INPUT.md](USB_INPUT.md)) |
| NTP and mDNS | done: by itself after a connection, time zone, RTC module ([CLOCK.md](CLOCK.md)), Utility → System → Time Sync; avahi with web, SSH and SCPI services |
| More Utility items | Time Sync |

Left in phase 3: real-scope tests of everything above, a PC on the back port, real WiFi
dongles for the new drivers.

### Phase 4: logic analyzer (done in the emulator, version 0.6.0)

| Item | State |
|---|---|
| FX2 capture | done: `dsomod la`, fx2lafw (sigrok, GPL) loaded into the analyzer, Linux usbfs without libusb; 20 kHz – 24 MHz, edge and level triggers, pre-trigger ([LOGIC_ANALYZER.md](LOGIC_ANALYZER.md)) |
| Decode menu integration | done: Decode → Logic Analyzer in each decode type's menu |
| D0–D7 | done on the analyzer's own screen; not in phoenix's wave area (the overlay of 0.7.0 can draw there; not done) |
| Protocols | UART, I2C, SPI on the screen and in `dsomod la decode` |
| PulseView | `.sr` files on the USB stick; no live connection |
| Virtual analyzer in QEMU | done: `FX2LA=1` / `realtime`, a known pattern, `fx2la_check.py` |
| Web logic analyzer | done in phase 6: the web page's Logic tab ([LOGIC_ANALYZER.md](LOGIC_ANALYZER.md#web-page)) |

Left in phase 4: a real analyzer on a real scope (and how fast the scope can read), D0–D7
in phoenix's wave area, mixed analog/digital triggers.

### Phase 5: more instruments (done in the emulator, version 0.7.0)

Some of these phoenix already has. dsomod adds only what is missing.

| Item | State |
|---|---|
| Overlay (needed by several items) | done: text and graphs in phoenix's wave area ([PHOENIX_HOOKS.md](PHOENIX_HOOKS.md#the-overlay-povlc)) |
| Data logger | done: Measure → Logger, CSV on the USB stick ([LOGGER.md](LOGGER.md)) |
| Measurement statistics | phoenix has it: Measure → Statistics (Cur, Avg, Max, Min, Rmse); 0.12.2: as many digits as the values' spread holds ([MEASUREMENTS.md](MEASUREMENTS.md#statistics-the-digits-the-values-hold)) |
| Pass/fail | phoenix has it: Utility → Pass/Fail; nothing added |
| Math/FFT | phoenix has + − × ÷ and FFT (6 windows, Vrms or dB). Added: Math → Harmonics, THD, THD+N and the harmonics 2–10 in a box in the wave area ([HARMONICS.md](HARMONICS.md)) |
| Acquire additions | phoenix has Normal, Average, Peak, High resolution, 4K–8M points; nothing planned yet |
| Persistence | phoenix has it: Display → Persist (page 2): Off, Infinite, 1, 5, 10, 30 s; nothing added |
| Bode plot | done: Wave Gen → Bode Plot, Bode Range; the plot in the wave area, CSV on the USB stick ([BODE.md](BODE.md)) |
| AWG editor | done: Wave Gen → Arb Slot, Arb Shape, CH1 to Arb, USB to Arb; 12 shapes, one period of CH1, a CSV file, a formula from the console ([AWG.md](AWG.md)). The web editor: phase 6 |

Left in phase 5: real-scope tests of everything above (the generator's real output with
arbitrary waveforms in particular), acquire additions. Records over 4K points in the
emulator: done in 0.9.0 (the FPGA model gives every depth up to 8M).

### Phase 6: web analyzer (done in the emulator, version 0.8.0)

Binary waveform API, waveform drawing in the browser, FFT, waterfall, virtual channels,
reports, an SDK, an editor for the arbitrary waveforms; and the web logic analyzer left
from phase 4.

| Item | State |
|---|---|
| Binary waveform API | done: `GET /api/wave`, whole or a window, samples or min/max ([WEB_API.md](WEB_API.md#waveforms-get-apiwave)) |
| Waveform drawing in the browser | done: the Analyzer tab, zoom to single samples, cursors, values ([WEB_ANALYZER.md](WEB_ANALYZER.md)) |
| FFT, waterfall | done: five windows, averaging, max hold, log axis, peaks, waterfall |
| Virtual channels | done: M1–M4, expressions of CH1/CH2 with d/dt, integrals and filters |
| Reports | done: one HTML file with the notes, screen, plots, values and settings |
| SDK | done: Python, standard library only, the logic analyzer included ([workspace/sdk/python](../workspace/sdk/python/README.md)) |
| Editor for the arbitrary waveforms | done: the Arb tab, drawing, shapes, formulas, files, from the Analyzer ([AWG.md](AWG.md#web-editor)) |
| Web logic analyzer | done: `/api/la` and the Logic tab: capture with combined triggers, UART/I2C/SPI decoding in the browser, `.sr`/`.vcd`/`.bin` ([LOGIC_ANALYZER.md](LOGIC_ANALYZER.md#web-page)) |

Left in phase 6: real-scope tests (records of millions of points over WiFi in
particular). Records over 4K points in the emulator: done in 0.9.0.

### Phase 7: experiments (done in the emulator, version 0.9.0)

Every feature is an experimental feature, off until it is turned on
([EXPERIMENTAL.md](EXPERIMENTAL.md), which also says what this hardware does not allow and
why).

| Item | State |
|---|---|
| Feature flags | done: dsomod menu → Tools → Features, the web page, `dsomod feature`, `feature = NAME` for menu items |
| Audio | done: the audio analyzer (`AUDIO`); the scope as a USB sound card is not possible without a kernel package ([why](EXPERIMENTAL.md#usb-audio)) |
| SDR | done: offline, from one record (`SDR`); since 0.15.0 a receiver in Utility → Apps whose sound comes in pieces ([SDR.md](SDR.md)); without gaps it is not possible |
| Analog TV | done offline, one frame from one record, black and white (`TV`) |
| Curve tracer | done: the generator and a resistor, D models (`CURVE`) |
| External ESP32 / RP2040 | done: USB (CDC-ACM, FTDI) or Wi-Fi, a reference firmware and a simulator (`EXT`, [EXT_MODULE.md](EXT_MODULE.md)) |
| Several scopes | done from a PC, without a shared clock (`dsomod_multi.py`) |
| Segmented memory | done in software, with dead time between records (`SEGMENTS`) |
| Plugin platform | done: manifest, versions, requirements, menu items, events, SCPI, measurements, web parts (`PLUGINS`, [PLUGINS.md](PLUGINS.md)) |

Left in phase 7: real-scope tests of all of it (deep memory in particular), a real ESP32
or RP2040 board, two real scopes, the 0.9.0 package installed in the emulator.

### Themes and dsomod's graphics engine (in progress, with 0.9.0)

A new look drawn inside phoenix's own frame; phoenix keeps acquisition, measurements,
trigger, generator, SCPI and its menu logic ([UI_ARCHITECTURE.md](UI_ARCHITECTURE.md)).

| Item | State |
|---|---|
| Themes | done: 10 themes with their own colours, grid, trace look and card shape; custom, import, export ([THEME_SPECIFICATION.md](THEME_SPECIFICATION.md)) |
| Traces | done: anti-aliased, any width, glow, sample markers, intensity-graded persistence (`pwave.c`) |
| Fonts | done: anti-aliased Inter faces with tabular digits for all English text, FFT labels included ([FONTS.md](FONTS.md)) |
| Channel/generator boxes, status bar, badges, readouts | done: cards, gradient bar, state badge, original waveform icons (`pui.c`) |
| Renderer switch and stock fallback | done: Display → Renderer, live |
| Side menus and softkeys | done: item cards, value pills, focus, arrows, knob sign |
| Level markers | done: discs with the channel's number |
| Network sign | done: Wi-Fi / wired next to the USB sign, also without a theme |
| Status bar | done: compact layout (all values visible beside the side menu), record bar in place of the logo |
| Trigger marks, cursor lines | done: trigger position and level marks and lines in the accent colour, cursors in the text colour |
| Dialogs | done: dialogs, popups, toasts and the file browser as the theme's cards |
| Clock | done: HH:MM at the right end of the compact status bar |
| phoenix's FFT view | done: text in dsomod's fonts, the dB grid and labels in theme colours |
| Real-scope timings | left ([GRAPHICS_BENCHMARKS.md](GRAPHICS_BENCHMARKS.md)) |

### Other work with 0.9.0 (in progress)

Done in the emulator so far; real-scope tests are left for all of it.

| Item | State |
|---|---|
| Apps menu | done: Utility → Apps, one side menu for dsomod's tools ([NATIVE_UI_INTEGRATION.md](NATIVE_UI_INTEGRATION.md#the-apps-spectrum-and-system-menus)) |
| Network security | done: `NET_ALLOW` address list for the web page, SCPI and SSH, optional SCPI password, optional HTTPS, a firewall with the firewall kernel package ([SECURITY.md](SECURITY.md#the-firewall); emulator only) |
| Web page | done: Logger tab; in the Logic tab a live view and CAN, LIN, DMX512, 1-Wire, I2S/TDM, Manchester and PWM decoders ([WEB_ANALYZER.md](WEB_ANALYZER.md)), HTTPS ([WEB_API.md](WEB_API.md#https)) |
| Boot splash | done: dsomod's picture before phoenix, in the theme's colours ([SPLASH.md](SPLASH.md)); a build option puts it in dsomod's own kernel (`LOGO=dsomod`, in no package); not planned: a picture in U-Boot (the riskiest write) |
| FPGA interface | documented from phoenix's and the drivers' code ([FPGA_INTERFACE.md](FPGA_INTERFACE.md), [ACQUISITION.md](ACQUISITION.md)); dsomod reaches the FPGA only through phoenix. Not planned: driving the FPGA directly (a faster read loop would clash with phoenix's own transfers), decoding the bitstream past its pins and constant data (Project Apicula's netlist has no names, and its GW2A clock and reset networks are incomplete; weeks of tracing) |
| Recovery | done: brick-risk audit, boot counter, safe mode and boot menu at start, worst-case tests in the emulator, a hung-phoenix check, an optional hardware watchdog, the old kernel and device tree kept when new ones are written, power-cut-safe installs and restores, one package at a time, the board check (goals 1.1–1.6, [RECOVERY.md](RECOVERY.md)); left: tests on a real scope |
