# Features

[← Back to the README](../README.md) · [Warnings](../README.md#-warnings-and-risks-read-this-first) · unofficial, AI-generated firmware

## In the scope's own menus

New features go into phoenix's own side menus, so the scope keeps Hantek's interface
(phoenix is the name of Hantek's scope application). **Tested in the emulator only, not yet
on a real scope**, unless it says otherwise in
[docs/IMPLEMENTATION_STATUS.md](IMPLEMENTATION_STATUS.md).

| Where | What |
|---|---|
| **Utility → Apps** | the instruments in one menu: Spectrum, Logic Analyzer, LCR Meter, Impedance, Part Tester, Voltmeter, SDR, RTL-SDR, DAB, TV, Camera, Bode Plot, Harmonics, Logger, Quick Save |
| **Apps → SDR** | a radio receiver from 5 kHz to 250 MHz: FM radio with station names and texts, narrow FM, AM, USB, LSB, CW; the sound in pieces on the web page or the USB stick ([docs/SDR.md](SDR.md)) |
| **Apps → RTL-SDR** | the same receiver with an RTL-SDR stick at the front USB port: 24 to 1766 MHz, no gaps ([docs/RTLSDR.md](RTLSDR.md)); FM radio runs on a real scope |
| **Apps → DAB** | which blocks of Band III have digital radio, how strong they are, and their stations: names, bit rates, codecs, kinds; the web page plays DAB+ stations ([docs/DAB.md](DAB.md)) |
| **Apps → TV** | an analog PAL B/G station from VHF (E2 to E12) on the LCD: in colour with the sound in pieces, or black and white with the sound without gaps; the sound on the web page ([docs/TV.md](TV.md); no picture seen on a real scope yet) |
| **Apps → TV → Source → Video in** | composite video (PAL, NTSC, SECAM, black and white; 262 to 312.5 lines a field) on the LCD, with the lines, the frequencies and the heights of sync, white and burst for repairs ([docs/VIDEO_IN.md](VIDEO_IN.md); 0.18.0, never run on a real scope yet) |
| **Apps → Camera** | a USB microscope camera on the front port, live on the LCD: freeze, zoom, turn, save ([docs/CAMERA.md](CAMERA.md)) |
| **Apps → LCR Meter** | capacitors, coils and resistors through a resistor you know, with the estimated error of each reading and its own calibration (D models, [docs/METER.md](METER.md)) |
| **Apps → Impedance** | a part's impedance from 20 Hz to 10 MHz as a graph, with its resonances and their Q (D models, [docs/METER.md](METER.md#impedance-graph)) |
| **Apps → Part Tester** | names the part between the leads: resistor, capacitor with ESR, coil, diode, LED, zener; pins, gain and threshold of a transistor (D models, [docs/METER.md](METER.md#part-tester)) |
| **Apps → Voltmeter** | DC, AC and DC+AC volts of both channels in large figures, with min, max, mean and frequency ([docs/METER.md](METER.md#voltmeter)) |
| **Apps → Spectrum**, **Math → Spectrum** | [spectrum analyzer](SPECTRUM_ARCHITECTURE.md) that shows more the closer you zoom in, with the harmonics numbered: spectrum, waterfall, density, peak and marker tables, channel power, OBW, ACPR; a tracking generator (D models), an EMI pre-scan (not a compliance measurement), VSA |
| **Wave Gen → Bode Plot** | sweeps the generator and plots a circuit's gain and phase, CH2 against CH1 (D models, [docs/BODE.md](BODE.md)) |
| **Math → Harmonics** | THD, THD+N and the harmonics 2 to 10 of a channel ([docs/HARMONICS.md](HARMONICS.md)) |
| **Decode → Logic Analyzer** | 8 digital channels from a cheap USB logic analyzer (Cypress FX2, "Saleae Logic" clones; Kingst LA1010 and Sipeed SLogic8 U2, experimental) on the front port: UART, I2C and SPI decoding, `.sr` files for PulseView ([docs/LOGIC_ANALYZER.md](LOGIC_ANALYZER.md)) |
| **Measure → Logger** | the measurements on the screen to a CSV file on the USB stick, a row every 1 to 60 s ([docs/LOGGER.md](LOGGER.md)) |
| **Measure** | FREQ, PERIOD and the other time measurements are exact for fast signals too (phoenix alone is up to 25 % off at 200 MHz); a note says when the sample rate is too slow to show the real wave ([docs/MEASUREMENTS.md](MEASUREMENTS.md)) |
| **Wave Gen → Arb Shape, CH1 to Arb, USB to Arb** | fill ARB1 to ARB4 from the scope: 12 shapes, one period of CH1, or a CSV file (D models, [docs/AWG.md](AWG.md)) |
| **Trigger → On V/div, Auto Level, Sensitivity** | the level stays right when the V/div changes, finds a signal it misses, and can be finer or calmer ([docs/TRIGGER.md](TRIGGER.md)) |
| **Save/Recall → Quick Save** | the whole record to the USB stick, for a PC to turn into CSV ([docs/QUICK_FETCH.md](QUICK_FETCH.md)) |
| **Display → Theme, Wave Look, Grid Style** | display themes and how traces are drawn; `Stock` is Hantek's look ([docs/THEME_SPECIFICATION.md](THEME_SPECIFICATION.md)) |
| **Utility → System** | the dsomod menu (below), Network on or off, the web server on or off, address, clock and time zone ([docs/CLOCK.md](CLOCK.md)), USB devices, the [boot menu](RECOVERY.md#the-boot-menu) (start without dsomod, factory defaults), the flash's health, calibration checks ([docs/CALIBRATION.md](CALIBRATION.md), [docs/GENCAL.md](GENCAL.md)), a report of what dsomod changed in phoenix ([docs/PHOENIX_HOOKS.md](PHOENIX_HOOKS.md#check-list-and-boot-report)) |

Without any setting:

- A **watchdog** starts the scope application again if it crashes or hangs, and a **safe
  mode** starts the scope without dsomod when a start failed several times
  ([docs/RECOVERY.md](RECOVERY.md)).
- A **USB keyboard or mouse** on the front port works the front panel: F1–F5 for the side
  keys, letters for the menus, arrows for the knobs; since 0.14.0 the mouse has a pointer on the
  screen ([step by step](guides/mouse.md#the-mouse-step-by-step), [docs/USB_INPUT.md](USB_INPUT.md)).
- The **display can be switched off** on every screen, from the web page or by holding the Display
  key for two seconds; any key switches it on. For antennas at the input, which hear the display
  ([docs/DISPLAY_OFF.md](DISPLAY_OFF.md)).
- A **screen saver** (off until you switch it on, 0.17.0): a clock with metal flaps, a dial, the weather, a winter's
  night with snow, when the scope has nothing to do ([docs/SCREENSAVER.md](SCREENSAVER.md)).
- A **Terminal**, a root shell on the scope's screen: Ctrl+Alt+T on a USB keyboard, or the dsomod
  menu → Terminal; also a tab on the web page. `dsomod top` shows what runs on the scope
  ([docs/TERMINAL.md](TERMINAL.md)).

**Experiments** are off until you turn them on in the dsomod menu → Tools → Features or on
the web page ([docs/EXPERIMENTAL.md](EXPERIMENTAL.md)): an audio analyzer, an offline
SDR receiver and analog TV decoder on the web page, a curve tracer with the generator,
segmented memory, an ESP32 or RP2040 module on USB or Wi-Fi, an MQTT client, and plugins
that add menu items, SCPI commands, measurements and web page parts
([docs/PLUGINS.md](PLUGINS.md)).

What is done and what is planned: [docs/IMPLEMENTATION_STATUS.md](IMPLEMENTATION_STATUS.md),
[docs/ROADMAP.md](ROADMAP.md).

## dsomod menu (on the scope)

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
  [the safe limits](OVERCLOCKING.md#overclocking-safe-limits) first.

## Network (needs the network kernel)

The stock kernel has no TCP/IP, so networking needs `dso3kb_dsomod_kernel_net.upk`.

- **Tested WiFi adapter:** TP-Link **TL-WN722N v1** (Atheros AR9271). This is the only
  adapter tested so far.
- **More WiFi drivers** (no adapter tried yet): Ralink RT5370, MediaTek MT7601U and some Realtek
  RTL8188/RTL8192 in the main package; since 0.19.0 many more in `dso3kb_dsomod_adapters.upk`:
  RTL8192SU, RTL8188EU/FU (TL-WN722N v2/v3), WiFi 5 from Realtek and MediaTek
  ([which adapter needs what](guides/network-adapters.md)).
- **USB Ethernet:** ASIX, AX88179, Realtek and CDC Ethernet adapters, 2.5 Gbit/s ones with the adapters
  package. So far they are tested only in the emulator, not with a real adapter.
- **Phones** (0.19.0): the internet of an Android phone ([steps](guides/network-adapters.md#5-an-android-phone))
  or an iPhone ([steps](guides/network-adapters.md#6-an-iphone-or-ipad)) over the USB cable. Not tried with a real phone yet.
- **Adapter Report** (Utility → System): which adapter is plugged in, its driver and the kernel's messages, as a file
  on the USB stick, without serial numbers and addresses.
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
    report ([docs/WEB_ANALYZER.md](WEB_ANALYZER.md));
  - **Spectrum**: the scope's own spectrum analyzer: settings, markers, waterfall, results
    ([docs/SPECTRUM_ARCHITECTURE.md](SPECTRUM_ARCHITECTURE.md#the-web-pages-spectrum-tab));
  - **Arb** (D models): draw or edit the generator's arbitrary waveforms and write
    them to ARB1–ARB4 ([docs/AWG.md](AWG.md#web-editor));
  - **Logic**: capture with the USB logic analyzer, decode UART, I2C and SPI in the
    browser, save `.sr` for PulseView ([docs/LOGIC_ANALYZER.md](LOGIC_ANALYZER.md#web-page)).
- **Web API and Python SDK**: everything the page does, from scripts; the record
  as one binary answer ([docs/WEB_API.md](WEB_API.md),
  [workspace/sdk/python](../workspace/sdk/python/README.md)).
- **SCPI over the network:** raw socket on TCP port 5025 (VISA
  `TCPIP::<ip>::5025::SOCKET`). It takes the same commands as SCPI over USB.
- **Time from NTP** and **mDNS**: the clock is set from the internet, and kept by
  an RTC module if you add one ([docs/CLOCK.md](CLOCK.md)); the scope answers to
  `http://<hostname>.local/` and announces its web page, SSH and SCPI.
- **Network over the back USB port** (`USB_NET=ecm` or `rndis`, not tested with a
  PC yet): a cable to a PC is enough for the web page, SSH and SCPI. The USB serial
  console and this network do not fit on the port together, so turning one on turns the
  other off (dsomod menu → Tools → Back USB port).

## Bundled community mods

These mods are by DavidAlfa (EEVblog forum). They are adapted here: the bmp2png and date
daemons were rewritten so that they don't start processes while idle.

- **USB serial console:** a root shell on the rear USB port (CDC-ACM).
- **bmp2png:** converts BMP pictures on the USB stick to PNG (the scope's own screenshots are PNG from the start since 0.22.0).
- **Date daemon:** keeps the date, because the scope has no clock battery.

Two more are available but off by default:
- **Factory-reset daemon:** three quick power cycles reset the UI settings.
- **Small English font:** it needs a font file from an older Hantek firmware, which is
  not included here.

## QEMU emulator

`workspace/custom_fw/emu/suniv/` contains a QEMU model of the scope: Allwinner F1C200s,
LCD, keypad, SPI NAND, USB host, and the acquisition FPGA with test signals. It boots the
scope's own kernel and flash dump unchanged, so you can try every package before it
touches real hardware.
