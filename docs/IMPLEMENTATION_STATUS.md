# Implementation status

What dsomod does today, where it is in the scope's menus, and how far each part has been
tested. Plans are in [ROADMAP.md](ROADMAP.md).

All of it needs **phoenix 20250418**, which the main dsomod package installs (see
[COMPATIBILITY.md](COMPATIBILITY.md)).

Test columns:

* **Emulator**: tested in the suniv QEMU machine ([emulator.md](emulator.md)) with the real
  phoenix, kernel and modules.
* **Real scope**: confirmed on a real scope, which so far means one DSO2D15. "not yet"
  means nobody has reported it. An emulator test does not count as a hardware test.

The tables below were last gone through on 2026-12-17, for 0.12.1; the next section goes up to 0.22.0.

## Which version ran where

- **Real hardware:** one DSO2D15 (2024 production, GD5F1GQ5 NAND). With version 0.1.0:
  the main package, the network kernel, WiFi and the web UI. With **0.11.0**, since
  2026-12-13: it installs and runs, and WiFi, the web page, its Terminal, a display theme
  and the spectrum analyzer's spectrum were seen working. How exact the analyzer is
  there has not been checked. **0.12.0** runs there too: its first hour, on 2026-12-17, with a 50 MHz signal, brought up
  the faults that **0.12.1** fixes. 0.12.1 was made on that scope on 2026-12-17 and 18, with 10 to 300 MHz from an
  Si5351 generator and the scope's own generator: each fix was installed there and measured
  ([What is new in 0.12.1](WHATS_NEW.md#what-is-new-in-0121)). **0.12.5** and **0.12.6** were put on it on 2026-12-19, also over the network: they start,
  the menus of CH1 and CH2 work, and Auto keeps the smoothing. **0.13.0** followed the same day, over the network too: both
  meters open and close with every setting as before, the channels were calibrated, and a capacitor and a coil were measured
  ([What is new in 0.13.0](WHATS_NEW.md#what-is-new-in-0130-lcr-meter-and-voltmeter)). **0.14.0** was put on it on 2026-12-20: all
  settings stayed, the spectrum was tried with a 100 MHz signal, and the meters open and close. The other changes since 0.12.2, and everything
  else, have run in the emulator only. If you try it on a scope, begin with the
  [short first run](HARDWARE_TEST_PLAN.md#the-short-first-run), and turn V/div through all its steps: 0.12.0
  talks to the front end with shorter pauses
  ([what to look at](HARDWARE_TEST_PLAN.md#113-the-quicker-drawing-smoothing-and-the-500-mhz-range-from-0120)).
- **WiFi adapter:** only the TP-Link TL-WN722N v1 has been tested.
- **Emulator:** every package was also run in a QEMU model of the scope, on real flash
  dumps.
- **Other models** use the same firmware and should work, but nobody has confirmed them
  yet.
- **0.15.0:** its parts were put on the real scope one by one over the network on 2026-12-20 and 21: the receiver with FM radio, the faster screen, a USB microscope. The package was installed over 0.14.0 in the emulator on 2026-12-21: the installed files are the tested ones, and all settings stayed. A wireless mouse was used on the real scope's spectrum analyzer: the pointer works there; its other uses have been tried in the emulator only.
- **0.16.0:** its parts were put on the real scope one by one over the network from 2026-12-22 to 24: the better FM radio, the sound at GEN OUT, DAB with its sound, the display's switch, an RTL-SDR stick, and a hub with the WiFi adapter, the stick and a wireless keyboard's receiver. TV ran there without an antenna only. The package was installed in the emulator on 2026-12-24, over 0.15.0 and anew after an uninstall.
- **0.17.0:** the screen savers and the correction for WiFi were tried on the real scope on 2026-12-24 and 26 and are installed there since 2026-12-26, file by file over the network, with the WiFi adapter plugged in directly. How the saver tells a signal from none was improved after that, in the emulator only. The package was installed over 0.16.0 in the emulator on 2026-12-26.
- **0.18.0:** composite video ran on a PC and in the emulator only when it was published, with made-up signals. The package was installed over 0.17.0 in the emulator on 2026-12-26; only the program and one menu file differ from 0.17.0's. The same evening these two files went onto the real scope over the network, and it showed a generator's test pictures.
- **0.19.0:** the faster composite video and the corrected fast reader were tried on the real scope on 2026-12-26 and are installed there since 2026-12-27. The correction for the stop while a menu is painted, the drivers of both packages, the phones and Adapter Report have run in the emulator only, without the adapters and phones. The main package was installed over 0.18.0 and the driver package over that, in the emulator, on 2026-12-27.
- **0.20.0:** the driver for the Sipeed SLogic8 U2 was tested in the emulator with a virtual one. Since 2026-12-29 one user has a real one running on a DSO2D15, up to 2 MHz, and an FX2 analyzer too. The package was installed over 0.19.0 in the emulator on 2026-12-28; only the program and the version differ from 0.19.0's.
- **0.21.0:** the logic analyzer's longer reserve, Speed Test, If too slow and its settings have run in the emulator only, with virtual analyzers. The package was installed over 0.20.0 in the emulator on 2026-12-29; only the program and the version differ from 0.20.0's.
- **0.22.0:** the quicker screen, the FFT, Auto, the trigger and the values in Normal at slow time bases were tried on the real scope on 2026-12-30 and 31, over the network; the files of the package are installed there since 2026-12-31. The rest has run in the emulator only. The package was installed over 0.21.0 in the emulator on 2026-12-31.

**Updates tried.**

- **Tested in the emulator:** 0.21.0 to 0.22.0, 0.20.0 to 0.21.0, 0.19.0 to 0.20.0, 0.18.0 to 0.19.0, 0.17.0 to 0.18.0, 0.16.0 to 0.17.0, 0.15.0 to 0.16.0, 0.14.0 to 0.15.0, 0.13.0 to 0.14.0, 0.12.6 to 0.13.0, 0.12.5 to 0.12.6, 0.12.4 to 0.12.5, 0.12.3 to 0.12.4, 0.12.2 to 0.12.3, 0.12.0 to 0.12.2, 0.11.0 to 0.12.0, 0.9.0 to 0.10.0, 0.10.0 over itself, 0.10.0 to
  0.11.0, uninstall, and 0.11.0 on the stock firmware with the network kernel. The last three ran
  on a copy of a real DSO2D15's flash, and its calibration files stayed the same to the byte. Not
  tested yet: straight from 0.1.0. On a real scope 0.11.0 was installed once, on a DSO2D15, and 0.12.0
  later; 0.12.1's files went onto that scope one by one over the network, not as a package.

## Done

| Feature | Where in the UI | Emulator | Real scope | Package |
|---|---|---|---|---|
| dsomod items in phoenix menus (`menu.d`) | phoenix side menus | yes (Utility) | not yet | 60-dsomod |
| Utility → `Apps` (instruments), `System` (the scope itself) and Apps → `Spectrum`: side menus of dsomod's own, with phoenix's Return ([NATIVE_UI_INTEGRATION.md](NATIVE_UI_INTEGRATION.md#the-apps-spectrum-and-system-menus)) | Utility, page 1 (page 2 until 0.12.1) | yes | not yet | 60-dsomod |
| `dsomod Menu` (open the dsomod menu) | Utility → System | yes | not yet | 60-dsomod |
| `USB Devices` (one-line list, USB error count) | Utility → System | yes | not yet | 60-dsomod |
| `Flash Health` (NAND bad blocks, ECC errors, erase counts) | Utility → System | yes (the emulated NAND has no errors) | not yet | 60-dsomod |
| `Gen Cal` (generator calibration, file and EEPROM agree) | Utility → System | yes | not yet | 60-dsomod |
| `Cal Info` (channel calibration: when stored, shipped default or not, gains equal the EEPROM's) | Utility → System | yes (file part; no EEPROM in the emulator) | not yet | 60-dsomod |
| Firmware check list and boot report: each hook in phoenix reports on, off or stock with the reason; `dsomod report` adds phoenix's and libanolis's SHA-256 and the libanolis functions `nograb.so` needs ([PHOENIX_HOOKS.md](PHOENIX_HOOKS.md#check-list-and-boot-report)) | `Hook Report` (one line); dsomod menu → Tools → Boot report | yes (on, off, stock and safe each made to happen) | not yet | 60-dsomod |
| `Network` Off/On | Utility → System | yes | not yet | 70-network |
| `Net Info` (state, address, web, SSH) | Utility → System | yes | not yet | 70-network |
| MQTT client (experimental `MQTT`): measurements and state to a broker, QoS 0/1, login, TLS, optional run/stop/single commands ([MQTT.md](MQTT.md)) | `MQTT`, `MQTT Info`; `dsomod_mqtt.txt` on a stick | yes (Mosquitto 2.0.11 in a container) | not yet | 60-dsomod + 70-network |
| Save/Recall → `Quick Save` (waveform record → USB stick) | Save/Recall | yes | not yet | 60-dsomod |
| `dsomod wave` (record over SSH) + `dsomod_wave.py` (CSV on the PC) | console, SSH | yes | not yet | 60-dsomod |
| Phoenix watchdog (restart, safe mode, give up) | automatic; `dsomod watchdog` | yes | not yet | 60-dsomod |
| Boot guard: failed-start counter, safe mode, all mods off, boot menu (Help / F12), `dsomod_safe` on a stick, arm/revert ([RECOVERY.md](RECOVERY.md#safe-mode-and-the-boot-menu)) | automatic; hold Help at start; `dsomod safe`, `dsomod boot` | yes (`tests/safety/safety.py`, power cuts included; the 0.9.0 package installed over 0.8.0 and uninstalled again through the Update menu) | not yet | 60-dsomod |
| Package safety: power-cut-safe file switch, one package at a time (lock), board and model check, room check ([RECOVERY.md](RECOVERY.md#one-package-at-a-time-and-the-board-check)) | automatic in every package; `dsomod-switch status`, `dsomod lock status`, `dsomod preflight` | yes (`tests/safety/safety.py switch`, `tests/safety/pkgguard_test.sh`; packages refused on a faked model, layout and stick) | not yet | every package, 60-dsomod |
| Messages on phoenix's screen (`dsomod toast`) | phoenix's own toast | yes | not yet | 60-dsomod |
| Boot splash before phoenix, in the theme's colours; safe-mode notice ([SPLASH.md](SPLASH.md)) | automatic; `SPLASH=0`, `dsomod splash` | yes | not yet | 60-dsomod |
| Web page drawn as the scope's front panel; Screens: every screen and menu item in one click, with a search ([WEB_API.md](WEB_API.md#menu-items-apimenu)) | web page → Scope; `/api/menu` | yes (headless Chrome: every tile, knobs, clicks on the screen, 390 to 1500 px wide) | not yet | 60-dsomod |
| First login: new password before anything else | web page; `dsomod password` | yes | not yet | 60-dsomod + 70-network |
| dsomod menu (framebuffer menu) | Menu key held 3 s; `dsomod_menu` file on a USB stick; Utility → System → dsomod Menu | yes | not yet | 60-dsomod |
| Overclock CPU/DDR with failsafe; profiles stock/mild/strong, stability test, 3 trial starts after a change (`dsomod oc profile`, `dsomod oc test`) | dsomod menu → Overclock | yes (the emulator's clock registers: trial starts, a start cut short, a failed test, the menu) | not yet | 60-dsomod |
| Full backup to USB | separate backup package; dsomod menu → Tools | yes | **yes** (DSO2D15 backup, 37/37 checksums) | backup |
| Guided restore (settings, identity, calibration, EEPROM, `/dso`, root file system, device tree, kernel; dry run) | separate restore package; dsomod menu → Tools → Restore | yes | not yet | restore |
| USB fix: only phoenix's factory-mode file `Square_cusp.tmp` removed, saved first ([COMMUNITY_MODS.md](COMMUNITY_MODS.md#dsomods-usb-fix-dso3kb_dsomod_usbfixupk-090)) | `dso3kb_dsomod_usbfix.upk` (manual); `ACTION=undo` | yes (the stick missing until Update, then seen) | not yet (needs a scope with the problem) | usbfix |
| Generator calibration (reset, compute, write file and EEPROM) | separate gencal package; `dsomod gencal` | yes (the emulator has no generator output) | not yet | gencal |
| `dsomod eeprom-write` (own serial only, changed bytes, read back) | console, SSH; used by restore and gencal | yes (no write delay modelled) | not yet | 60-dsomod |
| USB serial console | dsomod menu → Tools → Back USB port | yes | not yet (the user's scope already had DavidAlfa's) | 10-usb-console |
| Trace, grid, background colors | dsomod menu → Tools → Display colors; web page | yes | not yet in phoenix; the panel's red/blue swap was found on the DSO2D15 | 60-dsomod |
| Network kernel (TCP/IP, USB WiFi/Ethernet drivers) | separate kernel package | yes | **yes** (DSO2D15) | kernel_net |
| WiFi client, TL-WN722N v1 (AR9271) | `dsomod_wifi.txt` on a USB stick; dsomod menu → Network | yes (real dongle passed through) | **yes** (DSO2D15) | 70-network |
| WiFi client, RT5370 | as above | yes (real dongle passed through, scan only) | not yet | 70-network |
| WiFi access point | `MODE=ap` in `dsomod_wifi.txt` | yes (mac80211_hwsim) | not yet | 70-network |
| USB Ethernet (asix, ax88179, r8152, cdc_ether) | plug in | yes (QEMU usb-net) | not yet | 70-network |
| SSH (dropbear, key or password) | network | yes | not yet | 70-network |
| Web page: live screen, keys, settings | `http://<scope>/` | yes | **yes** (DSO2D15, before the color fix) | 70-network |
| SCPI over the network, port 5025 | network | yes | not yet | 60-dsomod + 70-network |
| `SCPI Lock` (Off, Web Login, Own) for port 5025 ([SECURITY.md](SECURITY.md#scpi-over-tcp-password)) | Utility → System; `dsomod scpi-password` | yes (`tests/platform/scpi_auth_test.py`) | not yet | 60-dsomod |
| `NET_ALLOW`: who may reach the web page, SCPI over TCP and SSH ([SECURITY.md](SECURITY.md#who-may-connect-net_allow)) | `dsomod_wifi.txt`; `dsomod net-allow`; web Info tab | yes | not yet | 60-dsomod + 70-network |
| Fast measurements (`#MEAS`) for the web page | web page → Measure | yes | not yet | 60-dsomod + 70-network |
| `Time Sync` (NTP now, result as a message) | Utility → System | yes | not yet | 70-network |
| Time from the network by itself, every 6 h (`NTP=0` turns it off; [CLOCK.md](CLOCK.md)) | automatic; `dsomod_wifi.txt`; web Info tab | yes (`time.cloudflare.com` and a local test server through QEMU) | not yet | 60-dsomod + 70-network |
| `Zone East`, `Zone West` and web Info → Clock: the time zone | Utility → System; web | yes; zone arithmetic on the PC (`make test-clock`, `make test-web`) | not yet | 60-dsomod + 70-network |
| RTC module (DS3231, DS1307): read at start, set with the clock | automatic; `RTC=0` in `clock.conf` | yes, a DS1307 (`RTC=1`); a DS3231 only as a made-up chip on the PC (`make test-clock`) | not yet | 60-dsomod |
| mDNS: `<hostname>.local`, web/SSH/SCPI announced | automatic with the network; `MDNS=0` | yes (unicast queries from the host) | not yet | 70-network |
| USB keyboard and mouse work the front panel | front USB port; `USB_KEYS=0`, `usbkeys.conf` | yes (QEMU usb-kbd, usb-mouse) | not yet | 60-dsomod |
| Mouse pointer on the LCD: clicks, wheel and drags on phoenix's menus, lists and boxes, the logic analyzer, the meters, the spectrum, the dsomod menu and the Terminal (0.14.0, [USB_INPUT.md](USB_INPUT.md#mouse)) | front USB port; `MOUSE_POINTER=0` turns it off | yes (QEMU usb-mouse, usb-tablet) | the pointer, on the spectrum analyzer (DSO2D15) | 60-dsomod |
| Network over the back USB port (`USB_NET=ecm`/`rndis`) | dsomod menu → Tools → Back USB port; `dsomod_wifi.txt`; `dsomod usbport` (turns the USB console off) | the scope's side only (the emulator's USB controller cannot be a device; no PC) | not yet | 70-network |
| WiFi drivers `rtl8xxxu`, `mt7601u` (+ firmware) | plug in | the modules load; no dongle | not yet | 70-network |
| Firewall kernel: netfilter + `r8188eu` (RTL8188EU(S)), its own module set ([kernel.md](kernel.md#the-firewall-kernel)) | `dso3kb_dsomod_kernel_fw.upk` (manual) | yes (install, boot, modules, back to the network kernel); `r8188eu` not loaded | not yet | kernel package + 70-network |
| Firewall: `FIREWALL=1` ([SECURITY.md](SECURITY.md#the-firewall)) | `dsomod_wifi.txt`; `dsomod-firewall status` | yes | not yet | 70-network (needs the firewall kernel) |
| USB logic analyzer, D0–D7 (FX2 + fx2lafw; since 0.12.3 the Kingst LA1010, experimental, used by one owner of a real one with 0.12.6; its files out of KingstVIS since 0.12.4; since 0.20.0 the Sipeed SLogic8 U2, experimental): capture, edge trigger, zoom; since 0.14.0 captures up to the free memory, keys to go through them, a bar with the whole capture ([LOGIC_ANALYZER.md](LOGIC_ANALYZER.md)) | Decode → Logic Analyzer (own screen); `dsomod la` | yes (virtual analyzers `usb-fx2la`, `usb-kingstla`, `usb-slogicla`; a real Saleae Logic clone passed through) | reported by one user of a DSO2D15 with 0.20.0: an FX2 analyzer and an SLogic Combo 8, up to 2 MHz ([numbers](LOGIC_ANALYZER.md#results-on-a-real-scope-0200-2026-12-29)) | 60-dsomod |
| D0–D7 lanes in phoenix's wave area, next to CH1/CH2 ([LOGIC_ANALYZER.md](LOGIC_ANALYZER.md#d0d7-in-the-scopes-wave-area)) | Decode → (any decode type) → D0-D7, last page; `dsomod la lanes` | yes | not yet | 60-dsomod |
| EXT sync: lanes lined up with CH1/CH2 through one wire, PA1 → EXT (experimental) | `dsomod la lanes set sync ext` | yes (`usb-fx2la ext=on,mirror=on`; `tests/la/ext_sync_measure.py`) | not yet | 60-dsomod |
| UART, I2C, SPI decoding of analyzer captures | the analyzer screen; `dsomod la decode` | yes | not yet | 60-dsomod |
| Analyzer captures for PulseView (`.sr`), `.vcd`, `.csv` | the analyzer screen → Save to USB; `dsomod la capture -o` | yes (opened with sigrok-cli 0.7.2, PulseView's library) | not yet | 60-dsomod |
| Overlay: text and graphs drawn into phoenix's wave area ([PHOENIX_HOOKS.md](PHOENIX_HOOKS.md#the-overlay-povlc)) | used by the logger, the Bode plot and Harmonics; `dsomod overlay` | yes (selftest: text box and graph; phoenix's menus stay on top) | not yet | 60-dsomod |
| Time measurements between the samples; FREQ and PERIOD from the FPGA's counter and a note when the sample rate is too slow ([MEASUREMENTS.md](MEASUREMENTS.md)) | phoenix's own Measure menu; always on; `dsomod report` (`meas_exact`, `alias_note`) | yes (50–449 MHz, three memory depths) | not yet | 60-dsomod |
| Measurement logger: the screen's measurements → CSV on the USB stick ([LOGGER.md](LOGGER.md)) | Measure → Logger, Log Every (page 2); `dsomod logger` | yes | not yet | 60-dsomod |
| Bode plot: the generator swept, gain and phase of CH2/CH1 in the wave area, CSV on the USB stick ([BODE.md](BODE.md)); D models only | Wave Gen → Bode Plot (page 2), Bode Range (page 3); `dsomod bode` | yes (a modelled RC low-pass, `DUT_FC=`) | not yet | 60-dsomod |
| LCR meter: C, L, R, Z with D, Q, ESR, 100 Hz to 1 MHz, through a known resistor; its own calibration (channels, open, short, resistors); D models only ([METER.md](METER.md)) | Utility → Apps → LCR Meter (own screen); `dsomod meter` | yes (27 parts, with cables and channels that are wrong on purpose; `lcr`, `chan-err`); `make test-meter` | opens, closes, Channels calibrated and repeated within 0.25 %; two parts measured: 100 nF, 102.6 nF where a handheld LCR meter showed about 102; a coil shown there as about 24.4 µH, 25.4 µH at 100 kHz and 22.5 µH at 1 MHz (DSO2D15, 2026-12-19) | 60-dsomod |
| Impedance graph: 20 Hz to 10 MHz, Z and phase, R and X, C and ESR, L and R; up to three resonances with Q, zoom, cursor, CSV; D models only (0.14.0, [METER.md](METER.md#impedance-graph)) | Utility → Apps → Impedance (own screen); `dsomod meter sweep` | yes (capacitor, coil, resonant circuit 1.307 MHz of 1.308, crystal); `make test-meter` | not yet | 60-dsomod |
| Part tester: R, C with ESR, L, diode, LED, zener to 3 V, crossed diodes; pins, gain and threshold of NPN, PNP, MOSFET, JFET; D models only (0.14.0, [METER.md](METER.md#part-tester)) | Utility → Apps → Part Tester (own screen); `dsomod meter part` | yes (27 parts in 1 to 8 s, with 1X and 10X probes; JFETs only on a PC); `make test-meter` | not yet | 60-dsomod |
| Voltmeter: DC, AC, DC+AC on both channels, frequency, min/max/mean; zero and gain calibration ([METER.md](METER.md#voltmeter)) | Utility → Apps → Voltmeter (own screen); `dsomod meter` | yes (DC to 15 MHz) | opens, finds its range, closes; no known voltage yet (DSO2D15, 2026-12-19) | 60-dsomod |
| SDR, a radio receiver, 5 kHz to 250 MHz: FM with RDS, narrow FM, AM, USB, LSB, CW, in pieces of up to 0.8 s; station search, waterfall, squelch, the sound on the web page or as WAV on the USB stick (0.15.0, [SDR.md](SDR.md)) | Utility → Apps → SDR (own screen); web page → SDR; `dsomod sdr` | yes (made-up stations in all six modes, `air`); `make test-sdr` | yes (DSO2D15, 2026-12-20): 19 to 22 FM stations found, RDS names, the sound on the web page, settings back after closing; not yet: speech on AM, side bands, narrow FM, Save Sound | 60-dsomod |
| RTL-SDR: the radio receiver with an RTL-SDR stick (R820T, R820T2, R828D) at the front USB port, 24 to 1766 MHz, without gaps ([RTLSDR.md](RTLSDR.md)) | Utility → Apps → RTL-SDR; web page → SDR → Open RTL-SDR; `dsomod rtl` | yes (a real stick passed through) | FM radio, 2026-12-23 | 60-dsomod |
| A USB hub at the front port: the kernel module `dsomod_usbhub` makes room for the devices behind it, loaded at each start (0.16.0, [RTLSDR.md](RTLSDR.md#a-hub-at-the-scopes-port)) | by itself; `USB_HUB=0` in the network settings leaves it out | yes (QEMU's hub with a USB stick, the network, a keyboard and a mouse) | yes (DSO2D15, 2026-12-23 and 24, one 7-port hub): AR9271 WiFi, an RTL-SDR stick and a wireless keyboard's receiver at once; a stick in a powered hub has to be put in again after each start; not yet: other hubs and devices | 70-network |
| DAB: the blocks and stations of Band III, and the sound of DAB+ stations on the web page (0.16.0, [DAB.md](DAB.md)) | Utility → Apps → DAB; web page → DAB; `dsomod dab` | yes (made-up blocks); `make test-dab` | yes (DSO2D15, 2026-12-22 and 23): 19 stations in two blocks, those of one block play; not yet: other places and models | 60-dsomod + the network for the sound |
| TV: an analog PAL station on the LCD (0.16.0, an experiment, [TV.md](TV.md)) | Utility → Apps → TV; web page → TV; `dsomod tv` | recordings only (no DMA there); `make test-tv` | the stream without an antenna; no picture seen yet, the processor is too slow for a smooth one | 60-dsomod |
| Composite video in the TV screen: PAL, NTSC, SECAM, black and white (0.18.0, [VIDEO_IN.md](VIDEO_IN.md)) | Utility → Apps → TV → Source → Video in; web page → TV; `dsomod tv set source video` | recordings only (no DMA there); `make test-tv` with 28 made-up signals and a live stream in real time | yes (DSO2D15, 2026-12-26 and 27): a generator's NTSC, SECAM and PAL M test pictures, 7.5 fields a second in SECAM, 12 in PAL M; not yet: PAL with 625 lines, a real computer | 60-dsomod |
| Drivers for many more WiFi and Ethernet adapters, chosen by the USB ID (0.19.0, [guide](guides/network-adapters.md)) | by itself; the scope says when an adapter needs the driver package | yes: all 53 modules load and unload, the WiFi 6 stack joined a WPA2 network with two made-up adapters; `make test-net` | not yet, no such adapter was tried | driver package (`dso3kb_dsomod_adapters.upk`), some in 70-network |
| The internet of an Android phone, an iPhone or iPad over USB (0.19.0, [guide](guides/network-adapters.md#5-an-android-phone)) | Utility → System → Network → On, then on the phone | Android's way (RNDIS) up to the internet with QEMU's usb-net; iPhone: the scope's side only | not yet, no phone was tried | 70-network; iPhone: driver package |
| Adapter Report (0.19.0) | Utility → System → page 5; `dsomod native adapters` | yes | not yet | 70-network |
| The radio's sound at the signal generator's socket (0.16.0, [SDR.md](SDR.md#sound-at-gen-out)); D models only | Apps → SDR or RTL-SDR → page 2, Gen Sound; web page | yes | yes (DSO2D15, with a loudspeaker) | 60-dsomod |
| The display off on every screen (0.16.0, [DISPLAY_OFF.md](DISPLAY_OFF.md)) | web page → Display; the Display key held for two seconds; Utility → System → Display Off; `dsomod display` | yes | yes (DSO2D15), the keys over the network only | 60-dsomod |
| Screen savers: flip clock, dial, weather, winter, scope clock (0.17.0, [SCREENSAVER.md](SCREENSAVER.md)) | Utility → System → Screen Saver; web page → Info; `dsomod saver` | yes, with the real weather service; `make test-saver`, `saver.py` | all pictures, the start by itself, V0 and the menu (keys sent through the web page); the web card not yet; [WiFi beside it](SCREENSAVER.md#wifi-and-the-saver) | 60-dsomod + the network for the weather |
| Camera, a USB microscope on the LCD: live, freeze, zoom, turn, save; web tab (0.15.0, [CAMERA.md](CAMERA.md)) | Utility → Apps → Camera; web page → Camera | yes (a virtual camera with a real one's pictures) | yes (DSO2D15, 2026-12-21, one camera): 9 sharp pictures a second, one saved; not yet: the button, other cameras, a hub | 60-dsomod + the network kernel's modules (70-network) |
| phoenix does not store settings that a dsomod measurement has changed for a while (meter, Bode plot, curve tracer, `dsomod cal`; [PHOENIX_HOOKS.md](PHOENIX_HOOKS.md#settings-that-are-only-lent-pkeyc)) | always on; `dsomod report` (`lent`) | yes | not yet | 60-dsomod |
| Harmonics: THD, THD+N, harmonics 2–10 of CH1 or CH2 in the wave area ([HARMONICS.md](HARMONICS.md)) | Math → Harmonics (page 2; page 3 with FFT); `dsomod harmonics` | yes (the emulator's ideal sine and square, 4K memory) | not yet | 60-dsomod |
| Arbitrary waveforms: 12 shapes, one period of CH1, a CSV file or a formula into the generator's ARB1–ARB4 ([AWG.md](AWG.md)); D models only | Wave Gen → Arb Slot, Arb Shape, CH1 to Arb, USB to Arb (page 3); `dsomod arb` | yes (the emulator's generator plays the table on CH1, through the RC on CH2) | not yet | 60-dsomod |
| The record over the network: `GET /api/wave`, binary, whole, a window or a min/max overview ([WEB_API.md](WEB_API.md#waveforms-get-apiwave)) | web API | yes (4K records; whole raw records up to 8M points) | not yet | 60-dsomod + 70-network |
| Web Analyzer: waveform view, values, cursors, FFT, waterfall, virtual channels, CSV/PNG/report ([WEB_ANALYZER.md](WEB_ANALYZER.md)) | web page → Analyzer | yes (headless Chrome) | not yet | 60-dsomod + 70-network |
| Web Arb editor: draw, shapes, formulas, files, from the Analyzer, write ARB1–ARB4 ([AWG.md](AWG.md#web-editor)); D models only | web page → Arb; `/api/arb` | yes (headless Chrome, curl) | not yet | 60-dsomod + 70-network |
| Web logic analyzer: capture, combined triggers, UART/I2C/SPI (MISO too) decoded in the browser, `.sr`/`.vcd`/`.bin` ([LOGIC_ANALYZER.md](LOGIC_ANALYZER.md#web-page)) | web page → Logic; `/api/la` | yes (virtual analyzer, headless Chrome, curl) | not yet | 60-dsomod + 70-network |
| Python SDK for the web API ([workspace/sdk/python](../workspace/sdk/python/README.md)) | on a PC | yes (against the emulator) | not yet | — |
| Experimental feature flags: phase 7's features off until turned on ([EXPERIMENTAL.md](EXPERIMENTAL.md)) | dsomod menu → Tools → Features; web Info; `dsomod feature`; `/api/features` | yes | not yet | 60-dsomod |
| Audio analyzer (`AUDIO`): WAV files, level, THD, SNR, SINAD, ENOB ([EXPERIMENTAL.md](EXPERIMENTAL.md#audio-analyzer)) | Save/Recall → Save WAV; web Analyzer → Audio | yes (4K records) | not yet | 60-dsomod (+ 70-network) |
| SDR receiver (`SDR`): AM, FM, USB, LSB from one record, offline ([EXPERIMENTAL.md](EXPERIMENTAL.md#sdr)) | web Analyzer → SDR | yes (an arbitrary waveform holding a modulated carrier) | not yet | 60-dsomod + 70-network |
| Curve tracer (`CURVE`): I-V curve with the generator and a resistor; D models only ([EXPERIMENTAL.md](EXPERIMENTAL.md#curve-tracer)) | Wave Gen → Curve Tracer, Curve R (page 4); `dsomod curve` | yes (a modelled diode, `DUT_DIODE=`) | not yet | 60-dsomod |
| Segmented memory (`SEGMENTS`): one record per trigger, in software ([EXPERIMENTAL.md](EXPERIMENTAL.md#segmented-memory)); `dsomod segments jitter` measures how far the edge moves between the records ([TRIGGER.md](TRIGGER.md#measuring-it-dsomod-segments-jitter)) | Acquire → Segments; web Analyzer → Segments; `dsomod segments`; `/api/seg` | yes (4K and 40K) | not yet | 60-dsomod |
| Trigger additions: pattern codes X, H, L, R, F, D and Qualify, a capture qualified in software ([TRIGGER.md](TRIGGER.md)) | Trigger → Pattern → CH1 Code, CH2 Code (page 2); Trigger → Qualify (every trigger type); `dsomod trig` | yes (the codes reach phoenix; the emulator's FPGA model has no pattern trigger, so whether the codes act is not known) | not yet | 60-dsomod |
| On V/div: the edge trigger's band after a V/div change, and a level held at the edge of the screen brought back (`nograb.so` `ptrig.c`, [TRIGGER.md](TRIGGER.md#on-vdiv-dsomod)) | Trigger → Edge → On V/div (page 2); `dsomod trig vdiv` | yes (registers, the readout and the marker; a sine that stopped triggering after a V/div step triggers again) | not yet | 60-dsomod |
| Auto Level and Sensitivity: the edge level goes to the signal's middle when nothing triggers; half or twice phoenix's band (`nograb.so` `ptrig.c`, [TRIGGER.md](TRIGGER.md#auto-level)) | Trigger → Edge → Auto Level, Sensitivity (page 2); `dsomod trig autolevel`, `dsomod trig sens` | yes (registers, level, trigger state; 10 cases; `make test-trig`) | not yet | 60-dsomod |
| The trace placed between the samples, also before Average; better weights for the points between them (0.12.1; `nograb.so` `palign.c`, [TRIGGER.md](TRIGGER.md#between-the-samples-dsomod)) | always on for the Edge trigger; `dsomod trig place fine\|stock` | no (its FPGA model has no jitter); `make test-align` | **yes** (DSO2D15, 2026-12-17: 10 and 50 ns/div, Average) | 60-dsomod |
| Auto takes the slowest of two signals for the trigger and the time base, and a level clear of humps (0.12.1; `nograb.so` `pauto.c`, [TRIGGER.md](TRIGGER.md#auto-with-two-signals-dsomod)) | Auto | no; `make test-trig` (the choice) | **yes** (DSO2D15, 2026-12-18: 180 and 50 MHz, 100 and 50 MHz, also one channel alone) | 60-dsomod |
| A note when a filter takes the signal away (0.12.1; [SMOOTHING.md](SMOOTHING.md#a-filter-that-takes-the-signal-away)) | the corner of the wave area | yes; `make test-smooth` | **yes** | 60-dsomod |
| Smoothing comes back by itself after Auto; a setting that would hide the signal is paused, per channel (0.12.5, corrected in 0.12.6; [SMOOTHING.md](SMOOTHING.md#after-auto)) | Auto; AutoScale → Cancel | yes (1 Hz to 50 MHz, both channels, Cancel, SCPI); `make test-smooth` | **yes** (500 kHz and 20 MHz: back on; 20 MHz under 7 MHz: paused; Cancel; 2026-12-19) | 60-dsomod |
| FREQ and PERIOD of a wave with a second hump at the trigger's level: the counter's count divided when the wave repeats after two or three counts only, the period from the samples (0.12.1; `mexact.h` `mx_times`, `mx_every`; [MEASUREMENTS.md](MEASUREMENTS.md#when-the-triggers-level-goes-through-the-hump)) | always on | no; `make test-meas` | **yes** (DSO2D15, 2026-12-18: 50 MHz with 100 MHz on it) | 60-dsomod |
| The trigger level's marker in its source's colour, one mark where it meets a channel's (0.12.1; `pui.c`, [UI_ARCHITECTURE.md](UI_ARCHITECTURE.md#cards-bars-and-badges-puic)) | dsomod renderer | no | **yes** (DSO2D15, 2026-12-18: CH1 and CH2 as source, level on, near and far from the channel's marker, a channel off) | 60-dsomod |
| Boxes and the table keep their values after `:MEASure:ADISplay OFF` and `ON`; a message when the Measure key switches them off (0.12.1; [MEASUREMENTS.md](MEASUREMENTS.md#when-nothing-is-measured)) | Measure | no | **yes** | 60-dsomod |
| Top and base where the wave rests; OVERSHOOT, PRESHOOT, FOV and FPRE from them (0.12.1; [MEASUREMENTS.md](MEASUREMENTS.md#top-base-overshoot)) | always on | no; `make test-meas` | **yes** (DSO2D15, 2026-12-17: 50 MHz, the generator's sine, ramp and square, a wave of known overshoots) | 60-dsomod |
| The frequency counters run and count both channels; FREQ from the counter when the sample rate is too low, also without a wave to compare (0.12.1; [MEASUREMENTS.md](MEASUREMENTS.md#what-was-wrong-on-a-real-scope)) | always on | no (its FPGA model counts without a gate and a level); `make test-meas` | **yes** (DSO2D15, 2026-12-17: 50 MHz on both channels, 2 ns to 5 ms/div) | 60-dsomod |
| FPGA registers read in two parts, so that no first bits are lost (0.12.1; `nograb.so` `pgpio.c`, [FPGA_INTERFACE.md](FPGA_INTERFACE.md#the-first-bits-of-a-register-read)) | always on | no (its model answers at once) | **yes** (DSO2D15, 2026-12-17: 5 to 8 % wrong before, none of 1000 after) | 60-dsomod |
| RISE and FALL of small waves; delays between the channels from the nearest edge and between the samples; the DVM's frequency as a mean (0.12.1; [MEASUREMENTS.md](MEASUREMENTS.md#delays-between-the-channels)) | always on | no; `make test-meas` | **yes** (DSO2D15, 2026-12-17: the generator, 300 Hz to 25 MHz) | 60-dsomod |
| The wider trigger band for large slow signals and the narrower one for fast signals in Sensitivity Normal (0.12.1; [TRIGGER.md](TRIGGER.md#sensitivity)) | Trigger → Edge → Sensitivity → Normal | no; `make test-trig` | **yes** | 60-dsomod |
| Changing values stay in their place (0.12.1; `tfield.h`, [UI_ARCHITECTURE.md](UI_ARCHITECTURE.md#values-that-stay-in-their-place)) | dsomod's renderer; the web page | no; `make test-text`, `make test-web` | **yes** | 60-dsomod |
| The generator's box and the trigger level follow changes over SCPI and from the web page (0.12.1; [STOCK_ISSUES.md](STOCK_ISSUES.md)) | always on | no | **yes** | 60-dsomod |
| Align Independent: the channel that is not the source drawn from its own edge at the source's trigger, Average aligned for each channel, the delays between the channels from the edges put back; the software trigger engine (`strig.h`, `palign.c`, `pwave.c`, `mexact.h`, [TRIGGER_ENGINE.md](TRIGGER_ENGINE.md)) | Trigger → Edge → Align; `dsomod trig align` | no; `make test-trig`, `make test-align`, `make test-meas` | **yes** (DSO2D15, 2026-12-18: 10 MHz and 7 MHz, 50 ns to 1 µs/div, positions ±4 µs, Average, Normal, Auto, Single) | 60-dsomod |
| Holdoff right past 147.6 ms: phoenix's count wraps round there (`ptrig.c`, `thold.h`, [TRIGGER_ENGINE.md](TRIGGER_ENGINE.md#holdoff)) | Trigger → Holdoff; `HOLDOFF_FIX=0` leaves phoenix's | no; `make test-trig` | **yes** (DSO2D15, 2026-12-18: 20 ns to 5 s read back, captures a second) | 60-dsomod |
| Analog TV (`TV`): a composite video frame from one record, black and white, offline ([EXPERIMENTAL.md](EXPERIMENTAL.md#analog-tv)) | web Analyzer → TV | lines only (tested with 4K records, which hold no frame); frames with synthetic signals in `make test-web` | not yet | 60-dsomod + 70-network |
| External ESP32 / RP2040 module (`EXT`) over USB or Wi-Fi ([EXT_MODULE.md](EXT_MODULE.md)) | Utility → System → Ext Module; web Info; `dsomod ext`; `/api/ext` | yes (the simulator over TCP and an emulated FTDI adapter; no real board) | not yet | 60-dsomod |
| Several scopes from one PC, no shared clock ([EXPERIMENTAL.md](EXPERIMENTAL.md#several-scopes)) | on a PC: `dsomod_multi.py` | yes (one emulated scope given twice; simulated scopes in `make test-sdk`) | not yet | — |
| Plugins (`PLUGINS`): menu items, events, SCPI, measurements, web parts ([PLUGINS.md](PLUGINS.md)) | the plugins' items; Measure → Plugin Meas (page 3); dsomod menu → Tools → Plugins; web Info and Analyzer → Plugins; `dsomod plugin`; `/api/plugins` | yes (the two examples, bad and hanging test plugins) | not yet | 60-dsomod |
| Display themes: 10 themes, your own, import and export ([THEME_SPECIFICATION.md](THEME_SPECIFICATION.md)) | Display → Theme, Wave Look, Grid Style, Effects (page 2); `dsomod theme` | yes (each theme's look with the menu open; the logic lanes with Stacked MSO) | **one theme in use** (DSO2D15); not yet: the others | 60-dsomod |
| dsomod's graphics engine: anti-aliased traces and text, cards, bars and badges inside phoenix's frame ([UI_ARCHITECTURE.md](UI_ARCHITECTURE.md)) | Display → Renderer (page 3); the theme's `engine` | yes (timings from QEMU only, [GRAPHICS_BENCHMARKS.md](GRAPHICS_BENCHMARKS.md)) | **in use with that theme** (DSO2D15); speed not measured | 60-dsomod |
| Terminal (0.11.0): a root shell on the scope's screen and on the web page, with `dsomod top` and `dsomod fetch` ([TERMINAL.md](TERMINAL.md)) | dsomod menu → Terminal; Ctrl+Alt+T on a USB keyboard; web Terminal; `/api/term` | yes ([what was tried](TERMINAL.md#tests); `make test-term` on the PC) | **the web tab, `dsomod top` and `dsomod fetch`** (DSO2D15); not yet: the scope's own screen | 60-dsomod + 70-network |
| `Web Server` Off/On (0.11.0): the web page and SCPI over the network only | Utility → System; dsomod menu → Network; `dsomod-net web 0\|1` | yes (both menus) | not yet | 70-network |
| Smoothing of a channel's trace (0.12.0): low-pass, peaks, edges, spikes ([SMOOTHING.md](SMOOTHING.md)) | CH1 and CH2 menus → Smooth, Level, Spikes (page 2); `dsomod smooth` | yes (every type, Stop, scan, roll and zoom, both renderers; `make test-smooth` on the PC) | not yet | 60-dsomod |
| Lists for items with three values or more (0.12.0; [NATIVE_UI_INTEGRATION.md](NATIVE_UI_INTEGRATION.md#lists)) | every menu | yes (`apps_menu.py`, `native_menu.py`; with the Stock theme too) | not yet | 60-dsomod |
| Even frames (0.12.0), nothing drawn or measured under a covering screen, one dsomod screen at a time ([PERFORMANCE.md](PERFORMANCE.md)) | Display → Refresh (page 3); `dsomod theme pace` | yes ([against 0.11.0](BENCHMARKS.md#0120-against-0110-emulator-2026-12-14)) | not yet | 60-dsomod |
| Spectrum zoom: a narrower span takes a longer record from the FPGA's memory, up to 4M points; the view follows the fundamental; harmonics numbered, folded ones in brackets (0.14.0, [SPECTRUM_ARCHITECTURE.md](SPECTRUM_ARCHITECTURE.md#zoom-a-narrower-span-shows-more)) | Apps → Spectrum: time base knob, Auto, Harmonics, Zoom | yes (RBW 15.3 kHz at 20 MHz span, 127 Hz at 10 kHz, 24 Hz at 500 Hz) | not yet; reading times not measured | 60-dsomod |
| Spectrum analyzer to 500 MHz from the menu (0.12.0; [SPECTRUM_ARCHITECTURE.md](SPECTRUM_ARCHITECTURE.md#native-and-extended)) | Apps → Spectrum → Range | yes (a tone at 300 MHz; the emulator has no front end that falls off) | not yet | 60-dsomod |

### Notes on the new items

**dsomod items in phoenix menus.** The mechanism is in
[NATIVE_UI_INTEGRATION.md](NATIVE_UI_INTEGRATION.md).
* Firmware: uses exported libanolis functions only; the Apps menu also calls two phoenix
  functions (`menu_open`, Utility's sync), each checked by a hash of its code first.
* Limits: only `utility_menu.xml` is tested; commands must end within 3 s and print one
  line.
* Fallback: anything unexpected leaves that menu stock, and `NATIVE_MENU=0` turns it all
  off.
* Test: `emu/suniv/tests/native_menu.py`; the Apps menu: `emu/suniv/tests/apps_menu.py`.

**USB Devices.** Reads `/sys/bus/usb/devices` and lists the devices, but not hubs'
interfaces or root hubs. With a PC on the device port the controller is in device mode
and the list is empty. The toast shows one line, so a long list is cut off.

**Flash Health.** Sums the kernel's MTD counters over all partitions: `bad_blocks` (bad
block table, factory and grown), `ecc_failures` and `corrected_bits` (reads since boot that
could not be, or were, corrected), and UBI's highest erase count on the rootfs. Says
"WARNING" when any read could not be corrected. `dsomod native flash -v` lists each
partition. The emulated NAND never has errors, so only the reading was tested.

**USB error count.** `USB Devices` adds "N USB errors in the kernel log" when the kernel
log has lines from `usb`/`hub` with "error", "not accepting address", "unable to
enumerate", "over-current" or "babble". The kernel log is a ring buffer, so old errors
drop out. Tested in the emulator with a line written to `/dev/kmsg`.

**Quick Save / `dsomod wave`.** Reads phoenix's record with its own
`PRIVate:WAVeform:DATA:ALL?` over `nograb.so`'s SCPI socket. Format, checks and limits:
[QUICK_FETCH.md](QUICK_FETCH.md). Speed on a real scope: not measured.

**Watchdog.** Checks every 2 s whether a process named `phoenix` exists. It cannot see a
phoenix that hangs but still runs. Details: `src/dsomod/watchdog.c`, and
[KNOWN_ISSUES.md](KNOWN_ISSUES.md).

**First login.** See [SECURITY.md](SECURITY.md).

**Guided restore.** [RESTORE.md](RESTORE.md). The first run only checks and writes a plan.
Identity, calibration and EEPROM are restored only from a backup of this scope: the
serial number in its `system.inf` or its `eeprom.bin` (checksum correct) is the scope's.
The EEPROM way covers a scope whose `/cache` a FEL recovery reset. `/dso` is refused while dsomod is
installed (uninstall first). The root file system comes back file by file and the device
tree partition is written and read back (0.9.0, [RESTORE.md](RESTORE.md#tests)); the boot
loader is never written: it needs FEL.

**Gen Cal and the gencal package.** [GENCAL.md](GENCAL.md). The Utility item only reads.
Whether the new coefficients make the generator's output right was not measured: the
emulator has no generator output.

**Cal Info and `dsomod cal`.** [CALIBRATION.md](CALIBRATION.md#dsomod-cal). Reads only.
The host test covers every case on made-up files; in the emulator only the file part ran
(the emulated scope has no EEPROM on its I2C bus).

**`dsomod cal check`.** [CALIBRATION.md](CALIBRATION.md#dsomod-cal-check). Writes no
calibration data. Tested on the emulator's ideal front end only: whether it finds a real
scope's errors needs a real scope and a reference.

**`dsomod cal resp`.** [CALIBRATION.md](CALIBRATION.md#dsomod-cal-resp). A channel's
frequency response with an external generator; writes a CSV, and with `--profile` a
spectrum analyzer profile (dsomod's own file), none of phoenix's calibration data. Tested
in the emulator with and without the FPGA's frequency counter (which the emulator now
models) and with `make test-resp`; a real scope and generator have not run it.

**`dsomod eeprom-write`.** Refuses an image unless both the chip's and the image's
serial numbers are readable and equal. Writes only the bytes that differ, one per write,
and reads the whole chip back. The emulated EEPROM answers at once, so the retries for a
busy chip were not exercised.

**Network / Net Info.**
* Need 70-network, the network kernel and network settings (`dsomod_wifi.txt`, imported
  once). Without them the items say what is missing.
* `Network` runs `dsomod-net disable/enable`. That stops or starts WiFi, the web page,
  SSH and SCPI, and the item shows the setting read back from `network.conf`.
* Turning the network off from the web page or over SSH ends that session.

**Time Sync / NTP.** [NETWORK.md](../workspace/custom_fw/docs/NETWORK.md#time-from-ntp-phase-3-050).
The item only asks `dsomod-net` to try now; the result comes as a second message. It
says what is missing when the settings or a WiFi/wired connection are not there. Time zone,
default server and RTC module: [CLOCK.md](CLOCK.md).

**mDNS.** Uses the scope's own `avahi-daemon` without D-Bus. Hantek's ssh/sftp-ssh
service files are set aside while 70-network is installed.

**USB keyboard and mouse.** [USB_INPUT.md](USB_INPUT.md). The keys go through the panel's
input device, so phoenix cannot tell them from the real keys.

**Network over the back USB port.** Not together with the USB serial console (USB
endpoints; [NETWORK.md](../workspace/custom_fw/docs/NETWORK.md#network-over-the-back-usb-port-phase-3-050-not-tested-with-a-pc)).
Turning one on turns the other off (dsomod menu → Tools → Back USB port, `dsomod
usbport`, or `USB_NET=` in `dsomod_wifi.txt`), and the choice survives a reinstall of the
package. Since 0.5.0 the console's Off switch really keeps its function out of the USB
gadget.

### Test results

2026-12-07, dsomod 0.3.0. `dso3kb_dsomod_0.3.0.upk` (SHA-256 in `out/SHA256SUMS`) was
installed in the suniv emulator with the network kernel and network settings. After the
reboot, `dsomod` and `nograb.so` had the same MD5 as the build, the watchdog was on, and
the default password was in use with admin's SSH password locked (`*`). Then
`make test-native` ran (the details in brackets are shortened):

```text
PASS  items loaded  (6 item(s) loaded)
PASS  Utility menu extended  (13 items, dsomod's from 9)
PASS  stock items keep their numbers  (first dsomod item = 9)
PASS  button "USB Devices" runs its command  (exit 0)
PASS  button "Flash Health" runs its command  (exit 0)
PASS  button "Net Info" runs its command  (exit 0)
PASS  Network choice switches the setting  (ENABLED=1 -> ENABLED=0, 3 press(es))
PASS  Network choice switches back  (ENABLED=1, 1 press(es))
PASS  phoenix Pass/Fail sub-menu still opens
PASS  NATIVE_MENU=0 leaves the menus stock
all checks passed
```

The first Network change took one press more than expected; see
[KNOWN_ISSUES.md](KNOWN_ISSUES.md). The run just before, with the same build deployed by
hand, took the expected two.

Other checks, done by hand in the emulator during development:

* **Watchdog:** phoenix killed with SIGSEGV was started again after 10 s, with a message
  on the screen and a line in `watchdog.log`. After two quick deaths it was started in
  safe mode, and after four the watchdog gave up. It did not restart phoenix after
  `dsomod phoenix-stop`, while an update package was being installed, or after
  `sunivctl stopapp`.
* **Quick Fetch:** the table in [QUICK_FETCH.md](QUICK_FETCH.md#checks-done-emulator).
* **First login:**
  * With the default password, only the page, `/api/status` (model and version) and
    the password form worked; every other request got 403. Headless Chrome showed only
    the "set a new password" form.
  * Refused: shorter than 6 characters, longer than 63, `admin`, non-ASCII.
  * After a change on the web page, the old login got 401 and the new one 200.
  * Passwords whose length is a multiple of 3 worked (the decoder fix).
  * SSH: `admin` with `admin` was refused, and the new password was accepted. Keys
    worked for `root` and `admin`.
  * A change with `dsomod password` was used by the running web server without a
    restart.
* **Flash Health:** exit 0 and plausible numbers on the emulated NAND, which has no
  errors.
* **USB error count:** counted after a test line was written to `/dev/kmsg`.

These are emulator results, not real-scope results.

### Test results, 0.4.0 additions

2026-12-07, suniv emulator, with a made-up EEPROM (model `DSO2D15`, serial
`TEST00000000001`) and a full backup made in the emulator with the backup package's
script (7 minutes, 156 MB on the emulated stick).

* **`eeprom-write`:** see [RESTORE.md](RESTORE.md#tests).
* **Restore plan:** found the backup, said it was made on this scope, refused `app` while
  dsomod was installed, and found the backup's kernel equal to the installed one.
* **Restore apply:** refused while phoenix ran. With phoenix stopped it restored
  `gnd.dat`, `last.pho` and the EEPROM (the chip equalled the backup's `eeprom.bin`). A
  file saved after the backup was kept. The safety copy passed `md5sum -c`, and
  `dsomod_restore.txt` was renamed to `.done`.
* **Restore refusals:** several backups of this scope and no `BACKUP=` → asked to choose; a backup with
  another serial → calibration and EEPROM refused, settings alone allowed; a backup with
  one changed byte → refused (checksum); an unknown item → refused; the same kernel →
  "already installed", nothing written.
* **Restore undo:** from the `_prerestore` copy, calibration came back.
* **After a simulated FEL recovery:** `/cache/system.inf` set to serial and model
  "undefined", `board.data` changed, the three calibration files deleted, the EEPROM
  left alone. The plan found the backups by the EEPROM's serial number ("same serial
  number in the EEPROM"); a backup whose `eeprom.bin` had another serial was refused;
  `RESTORE=identity calibration` put back all five files, each equal to the backup's
  copy, and the safety copy passed `md5sum -c`. A real FEL recovery was not done.
* **Kernel round trip:** a test backup holding the stock #156 kernel was restored (written
  and verified, with the note that WiFi needs the network kernel); then the safety copy
  put the network kernel back (verified). The emulator was not rebooted in between.
* **gencal:** `show`, `short`, `compute` (and its refusals: a x10 probe mistake, a missing
  minus sign). Package: without `dsomod_gencal.txt` it wrote the template and changed
  nothing; `calibrate` before `reset` was refused; `reset` wrote the flag and
  `1.0000000.000000`, with the file in agreement; `calibrate` (REF 1000, HI 513, LO −532)
  wrote `0.9569381.985500`. The restore package with the `_gencal` copy put the file and
  the EEPROM back exactly. With the model set to DSO2C15, `set` and `reset` were refused.
* **The packages, through the installer** (`emu-update`: the same steps as the scope's
  Update menu), after installing `dso3kb_dsomod_0.4.0.upk` (`dsomod`, `nograb.so`,
  `restore.sh`, `gencal.sh` with the build's MD5):
  * restore package without `dsomod_restore.txt`: listed the backups, asked for
    `BACKUP=`, wrote the template, changed nothing, rebooted;
  * restore package with `RESTORE=settings`: "made on this scope", the safety copy,
    `/data` restored (`last.pho` equal to the backup's copy), `.done`, rebooted;
  * gencal package without `dsomod_gencal.txt`: showed the values, wrote the template,
    changed nothing, rebooted.
* **`make test-native` on 0.4.0** (`dsomod` and `nograb.so` with the build's MD5): all 11
  checks passed, Utility → Gen Cal included (exit 0); the first Network change took the
  expected two presses.

### Test results, 0.12.0 additions

All in the emulator (2026-12-14 and 15), none on a real scope. Steps for that:
[HARDWARE_TEST_PLAN.md](HARDWARE_TEST_PLAN.md) 1.13.

| What | Result |
|---|---|
| `apps_menu.py`, `native_menu.py` with the new lists | all checks passed |
| Smoothing on a noisy sine and square: low-pass, peaks and edges; running, stopped, zoomed, scan (200 and 500 ms/div), roll; note with the bandwidth that is left | as described; a type taken off while stopped gives the first trace back |
| Opening Spectrum, Bode Plot, Curve Tracer, Segments and Harmonics one after the other | the one before closes each time |
| Measurements under the spectrum screen, asked over SCPI and by the web page | fresh and right; none worked out when nobody asks |
| Range 500 MHz with CH2 on, and back | CH2 and the time base come back; a 300 MHz tone is found at 300 MHz |
| About 840 partial paints with Ocean Blue and 400 with the Stock theme, compared with whole paints | no pixel differs in what was painted. Outside of it only phoenix's trigger level text differs, which it hides when a menu covers it |
| Web page in headless Chrome against the emulator, real mouse events | `‹` `›` one step a click, more when held; a click in the middle pushes; wheel and drag over a knob do nothing; a tile opens its screen, a second click closes it |
| Renderer Stock with a coloured theme | the box behind the logo had red and blue exchanged (0.11.0 too): fixed |
| The 0.12.0 package over 0.11.0 through Utility → Update | 6 files written, 578 the same already; restarted into 0.12.0; the calibration files are the same to the byte |
| The start script that blacks out the first network kernel's snow (`S01kmodset.sh`), with that kernel's version text put in place of the real one | screen memory filled with noise is all zero after it; left alone with kernel `#7` |
| Speed against 0.11.0 | [BENCHMARKS.md](BENCHMARKS.md#0120-against-0110-emulator-2026-12-14) |

### Test results, 0.9.0 additions

2026-12-08, suniv emulator, phoenix 20250418, 4K memory unless noted; every feature of
this version is experimental and off until turned on. What was tried and what came out
is listed with each feature: [EXPERIMENTAL.md](EXPERIMENTAL.md) (audio, SDR, curve
tracer, segments, TV, several scopes), [EXT_MODULE.md](EXT_MODULE.md#tests) and
[PLUGINS.md](PLUGINS.md#tests). `make test-web`, `make test-sdk`, `make test-ext` and
`make test-plugins` passed. The 0.9.0 package itself has not been installed in the
emulator yet: the features were tested with development builds copied in.

### Test results, 0.8.0 additions

2026-12-08, suniv emulator with the network kernel (`USBNET=1`, `DUT_FC=1000`), phoenix
20250418, 4K memory; the page driven by headless Chrome, the API by curl and the SDK.

* **`/api/wave`:** a whole record 8,064 bytes (0.57 s on the scope); CH1 0.6005 V rms and
  CH2 0.4225 V rms with `Sine+H3` in ARB2; 500-point overview; a 100-sample window;
  `fmt=raw` the same 8,128 bytes as the Quick Fetch file; `416`, `400`. The header's time
  base read 0.01 s/div at 10 ms/div (it is 64-bit; [QUICK_FETCH.md](QUICK_FETCH.md)).
* **Analyzer:** values, cursors, FFT (H3 −20.0 dB), averaging, max hold, waterfall, four
  virtual channels with one error, CSV, `.bin`, report (no serial number in it), auto read
  every 2 s ([WEB_ANALYZER.md](WEB_ANALYZER.md#tested-in-the-emulator)).
* **Arb editor and `/api/arb`:** every source, the edits, both exports, writes with the
  check of the saved slot, `409` while a console write held the lock, the generator set
  from the Analyzer's cursors ([AWG.md](AWG.md#tested-in-the-emulator)).
* **SDK:** `wave` (samples and overview, CSV), `wave --raw`, `screenshot` (PNG), `scpi`,
  `meas`, `arb status/read/write`, the formula and shape calls, `ScopeError` for `422`,
  `416` and `401`; the examples `spectrum.py` (numpy) and `arb_harmonics.py`. `la` and
  `la capture` (`.sr` and `.bin`, both matching the virtual analyzer's pattern; `504`, `400`).
* **Logic tab and `/api/la`** (virtual analyzer behind the emulator's hub): 1 MHz and
  24 MHz captures with triggers, matching the pattern sample for sample; UART, I2C and SPI
  decoded; cursors; `.sr` and `.bin` exports matching the pattern; Stop during the wait
  for a trigger; `400`, `409`, `504`
  ([LOGIC_ANALYZER.md](LOGIC_ANALYZER.md#results-web-page-suniv-emulator-2026-12-08)).
* `make test-web`: the page's pure functions passed (DSOW parser, FFT, statistics,
  expressions, Arb helpers, DSOL parser, the logic decoders, VCD and `.sr` writers).
* **Package:** `dso3kb_dsomod_0.8.0.upk` installed from the USB stick through `emu-update`
  over 0.7.0 (with development builds of `dsomod` copied in by hand). After the reboot:
  `dsomod` and `nograb.so` with the build's MD5, version 0.8.0. `make test-native`: all
  12 checks passed, 23 items loaded. With the installed package:
  * the SDK read the record (4,000 points a channel) and phoenix's measurements, wrote
    sin³ to ARB3 and read it back (largest difference 0.0004, one 12-bit step);
  * the Analyzer tab read the record in 0.7 s, and its FFT put sin³'s H3 9.3 dB below the
    fundamental (9.54 dB in theory);
  * after a restart with the virtual analyzer instead of the stick: 24 MHz captures with
    `7f` through the SDK and the Logic tab matched the pattern, SPI decoded `9F 5A`, Stop
    freed the analyzer, and 20 SDK captures in a row all succeeded. Before a fix in this
    version, 4 of 40 requests sent right after the previous answer got `409`: the lock
    was freed only when the request's process ended.

### Test results, 0.7.0 additions

2026-12-08, suniv emulator, with a USB stick image.

* **Package:** `dso3kb_dsomod_0.7.0.upk` installed from the USB stick through `emu-update`
  over 0.6.0 (with development builds of `dsomod` copied in by hand). After the reboot:
  `dsomod` and `nograb.so` with the build's MD5, version 0.7.0, `#CAPS` answered `blocks
  arb`, the Wave Gen menu built with Bode Plot, Bode Range and the four Arb items.
  `make test-native`: all 12 checks passed, 23 items loaded. With the installed package:
  the overlay selftest; `Sine+H3` written to ARB2 and Harmonics on CH1 (H3 −20.2 dBc,
  THD 9.81 %); a Bode run 100 Hz–10 kHz (−3.011 dB, −44.98° at 1 kHz), after which Wave
  was ARB2 again; the logger on and off (5 rows).

* **Overlay:** `dsomod overlay selftest` drew its text box at the top right and its graph
  at the bottom left of the wave area; an open Utility menu stayed on top of both, and
  `dsomod overlay clear all` removed them.
* **Logger:** Measure → Logger On wrote `dsomod_log_001.csv` with one column per ticked
  measurement and a row every second; the item showed On, the overlay the file and row
  count. Log Every changed to 2 s from the menu (`logger.conf`), Logger Off ended it with
  the message `Logger off: 50 rows in dsomod_log_002.csv` and took the overlay away.
* A measurement added over SCPI (`ITEM? PDUTy` adds it to the screen's list in phoenix)
  started a new file with the new column.
* STOP: one more row after the scope stopped, then none (overlay `scope stopped`).
* The stick pulled while logging (`usb-unplug`), rows every 60 s: the logger stopped
  within 2 s with `Logger stopped: USB stick removed`, and phoenix's unmount then worked.
  Before the fix, the open file kept the stick mounted and phoenix's unmount failed.
* **Bode plot**, emulator started with `DUT_FC=1000` (an RC low-pass, corner 1 kHz,
  between the generator and CH2): Wave Gen → Bode Plot On swept 100 Hz – 100 kHz, 31
  points in 76 s, and wrote `dsomod_bode_005.csv`. −3.007 dB and −44.94° at 1 kHz
  (expected −3.010 dB, −45.00°); within 0.07 dB and 0.07° of the expected values from
  10 Hz to 1 MHz, down to −60 dB. Bode Range changed from the menu; Bode Plot Off during
  a sweep returned at once, and the sweep put the settings back. Nine changed settings
  (Stop, CH2 off, Average, V/div, offset, time base, Normal trigger, square wave, its
  frequency) were all back after a sweep. Numbers in [BODE.md](BODE.md#tested-in-the-emulator).
* Found while testing: with the trigger level above the signal, phoenix gave no record for
  10 s and more at 20 and 50 ms/div (the sweep now sets the level to the generator's
  offset); a record taken right after a frequency change could still hold the old
  frequency (the sweep now checks CH1's frequency); a menu command that uses SCPI times
  out ([NATIVE_UI_INTEGRATION.md](NATIVE_UI_INTEGRATION.md#what-the-command-must-do)).
* **Harmonics**, 4K memory, the emulator's 1 kHz test signals at 1 ms/div. CH1 (sine,
  1.5 V): 1.059 Vrms, odd harmonics at −53 to −57 dBc, which is what rounding an ideal sine
  to 8 bits gives. CH2 (square, 0–2 V): 0.9003 Vrms, H3/H5/H7/H9 at −9.5/−14.0/−16.9/−19.1
  dBc (theory −9.54/−13.98/−16.90/−19.08), THD 42.9 %. Math → Harmonics CH1, CH2 and Off
  from the Math menu and from the FFT menu; every warning produced by its cause (channel
  off, a 0.3 div signal, clipped, 1.6 periods, `H6+ over fs/2` at 20 ms/div, 400K memory).
  The Bode plot after the shared record reader: 100 Hz–10 kHz within 0.03 dB and 0.07° of
  the RC model. `make test-native` passed.
* Found while testing: phoenix pauses its acquisition while it hands over a record (its
  label shows STOP; 4 of 12 screenshots with a read every second, 2 of 20 with every 2 s,
  so Harmonics reads every 2 s). The emulator's 40K records have the wrong sample spacing
  (its FPGA model makes 4K captures). Twice in 4 tries, a record read after 400K → 4K → 40K
  never ended, and phoenix's UI froze until phoenix was restarted
  ([KNOWN_ISSUES.md](KNOWN_ISSUES.md#quick-fetch)). Both came from the FPGA model of that
  time: since 0.9.0 it gives every depth with the right spacing, and the freeze was not
  seen any more (3 tries).
* **Arbitrary waveforms**, `DUT_FC=1000`, 4K memory. The emulator's FPGA model now plays
  the generator's table. A slot written by dsomod reached the generator as written
  (`Gauss`, `Cardiac`, `Trapezoid` with the expected means). `Sine+H3` at 1 kHz: H3 at
  −20.3 dBc on CH1 and −26.7 dBc after the RC on CH2 (theory −20.0 and −27.0). One period
  of CH1 captured back into another slot correlated 0.9990 with the original. From the
  menu: Arb Slot, three quick Arb Shape presses (only the last shape written), CH1 to Arb
  (the generator set to 1 kHz, 1.52 Vpp, 0 mV) and USB to Arb, each with its message and
  preview. nograb.so's check of the block: too long, twice in a line, malformed and after
  `;` refused, phoenix's buffer never overrun. `make test-native` passed. Details in
  [AWG.md](AWG.md#tested-in-the-emulator).
* Found while testing: phoenix's slots are unsigned (2048 = 0 V), not signed; a block
  sent right after `:DDS:TYPE` mixed two table loads (dsomod now waits 1.5 s).

### Test results, 0.6.0 additions

2026-12-08, suniv emulator, with the virtual FX2 analyzer. Details and numbers are in
[LOGIC_ANALYZER.md](LOGIC_ANALYZER.md#results-suniv-emulator-2026-12-08).

* **Package:** `dso3kb_dsomod_0.6.0.upk` installed through `emu-update` over 0.5.0 (with
  development builds of `dsomod` copied in by hand). After the reboot: `dsomod` with the
  build's MD5, version 0.6.0, the four fx2lafw files and `COPYING` in
  `/usr/share/dsomod/fx2lafw/`, the five Decode items in `60-dsomod.menu`. The first
  capture loaded fx2lafw from there; 4 MHz with the trigger `3=1,4f` matched the pattern
  (1M samples, 0 differ).
* Every capture matched the virtual analyzer's pattern sample for sample (1 and 4 MHz,
  with and without triggers, `.sr` and raw), also one saved from the screen through the
  emulator's full-speed hub.
* The Logic Analyzer item opened the screen from Decode → UART and Decode → SPI; the
  screen decoded UART, I2C and SPI, and MENU went back to phoenix.
* `make test-native`: all 12 checks passed, 13 items loaded (before and after the package
  install).
* With samples at the real rate, the emulator kept up with 500 kHz but not always with
  1 MHz. This is the emulator's USB model; the real scope has not been measured.
* A real "Saleae Logic" clone (`0925:3881`): on a PC every rate up to 24 MHz completed,
  and a reader frozen for 1 s got the FIFO-overflow message, not a gap; passed through to
  the emulator, 200 kHz completed. sigrok-cli read dsomod's `.sr` files and decoded the
  same bytes.

### Test results, 0.5.0 additions

2026-12-07, suniv emulator. Details are in
[NETWORK.md](../workspace/custom_fw/docs/NETWORK.md) (NTP, mDNS, drivers, back port) and
[USB_INPUT.md](USB_INPUT.md).

* **Package:** `dso3kb_dsomod_0.5.0.upk` installed through `emu-update` over 0.4.0
  (`dsomod` with the build's MD5, version 0.5.0). After the reboot: `S30usbnet.sh` in
  place, Hantek's two avahi service files parked and dsomod's three announced, the
  Realtek and MediaTek firmware in `/lib/firmware`, `rtl8xxxu` and `mt7601u` loaded with
  the other drivers, `dsomod usbkeys` running, mDNS up on the wired connection,
  `net-info` and `time-sync` answering (NTP was off).
* **`make test-native`:** all 12 checks passed: 8 items loaded, 15 in Utility (dsomod's
  from 9), every button ran its command with exit 0 (Time Sync included), the Network
  choice changed with the expected two presses and back with one.
* **NTP, mDNS, USB keyboard and mouse, USB_NET:** as listed in the linked pages. Not
  tested anywhere: a real WiFi dongle for the new drivers, a PC on the back port, Bonjour
  clients, the change to summer time.

## Partly done

| Area | What exists | What is missing |
|---|---|---|
| Plugin system | plugins with a manifest, versions, requirements, menu items, events, SCPI commands, measurements and web parts; lists in the dsomod menu and on the web page; a sandbox for their programs; Ed25519 signatures ([PLUGINS.md](PLUGINS.md); experimental) | their scripts run with the web login; a key shipped with dsomod; tests on a real scope |
| Shared state | choice items read, show and follow `KEY=VALUE` setting files while shown (within about a second, scope running or stopped) | tests on a real scope |
| Spectrum analyzer (on by default) | core in the emulator: spectrum, density, waterfall, ACPR, tracking generator, EMI pre-scan, VSA, `:SPECtrum`, the web API `/api/spec` and `/api/spec/trace`, the web page's Spectrum tab, the Python SDK ([SPECTRUM_ARCHITECTURE.md](SPECTRUM_ARCHITECTURE.md), [WEB_API.md](WEB_API.md#spectrum-analyzer-apispec)) | real-scope tests: so far only the spectrum screen was seen working (DSO2D15, 0 to 150 MHz, a peak near 100 MHz); frequency and level not checked against a reference |
| Security | web: Basic auth, new password required before first use, `X-DSO: 1` header required on POST, a wait after 5 wrong passwords; SSH: `root` by key only, `admin` without a password until one is set; SCPI over TCP: an optional password with lock-out; an address list for the web page, SCPI and SSH (`NET_ALLOW`); optional HTTPS (`HTTPS=1` in `dsomod_wifi.txt`, own certificate or a self-made one) with a pinned certificate in the SDK ([SECURITY.md](SECURITY.md), [WEB_API.md](WEB_API.md#https)) | the firewall needs the firewall kernel package and was tested in the emulator only; SCPI over TCP is plain text; HTTPS is off by default |
| Backup and recovery | full backup package; guided restore package (settings, identity, calibration, EEPROM, `/dso`, kernel); FEL recovery documented; kernel backup before flashing; a kept kernel in the kernel partition that boots from the UART ([RECOVERY.md](RECOVERY.md#booting-the-kept-kernel)); NAND health (Utility → System → Flash Health) | restoring the root file system or the boot partitions without FEL (the kept kernel needs the UART); neither package tested on a real scope |
| Web analysis | live screen, keys, measurements, the record (`/api/wave`), the Analyzer, Arb, Logic (with a live view) and Logger tabs, a Python SDK (with `ScpiSocket`) | tests on a real scope |

## Not started

Everything below is still to do. None of it is in the menus. The planned place and the
first known obstacle are noted.

| Feature | Planned place | Known obstacle |
|---|---|---|
| More protocol decoders in phoenix's Decode menu | Decode / Trigger | phoenix's decoder code is not mapped yet. The web page's Logic tab already decodes CAN, LIN, DMX512, 1-Wire, I2S/TDM, Manchester and PWM from the USB analyzer's captures ([WEB_ANALYZER.md](WEB_ANALYZER.md#the-logic-tab-more-decoders)) |
| FFT / DSP extensions | Math | no FPU (soft float, 408 MHz); phoenix's FFT path is not mapped |
| Segmented capture in hardware (no dead time between records) | Acquire | FPGA capture model not known beyond what the emulator needs; the software version is the experimental `SEGMENTS` |
| Pass/fail additions | Utility → Pass/Fail | phoenix has its own pass/fail test (mask, messages, stop on fail); what to add is not decided |
| More trigger types, cursor additions | Trigger / Cursor | FPGA trigger registers beyond edge and pattern are not known (the pattern codes and Qualify are done: [TRIGGER.md](TRIGGER.md)) |
| Live PulseView / sigrok over the network | — | captures are saved as `.sr` files for PulseView; sigrok has no network driver for this analyzer setup |
| Live SDR, live TV, the scope as a USB sound card | — | not possible as it is: records come one at a time with gaps, and USB audio needs a kernel with the audio gadget ([EXPERIMENTAL.md](EXPERIMENTAL.md#what-the-hardware-allows)) |

## Credits

* DavidAlfa and the EEVblog "Hacking the DSO2X1X" thread: the overclock logic
  (oc_manager), the USB console mod, and much of the knowledge about this scope.
* j123b567's scpi-parser: the SCPI parser inside phoenix that network SCPI feeds.
* phmarek's [hantek-dso2000-quick-fetch](https://github.com/phmarek/hantek-dso2000-quick-fetch):
  the waveform command and record layout that Quick Fetch builds on (no code taken).
* Hantek: phoenix, libanolis and the GPL kernel source the network kernel is built from.
