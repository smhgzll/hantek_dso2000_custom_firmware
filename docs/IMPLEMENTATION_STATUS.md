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

Last updated for version 0.2.0 (not released yet).

## Done

| Feature | Where in the UI | Emulator | Real scope | Package |
|---|---|---|---|---|
| dsomod items in phoenix menus (`menu.d`) | phoenix side menus | yes (Utility) | not yet | 60-dsomod |
| Utility → `dsomod` (open the dsomod menu) | Utility, page 2 | yes | not yet | 60-dsomod |
| Utility → `USB Devices` (one-line list) | Utility, page 2 | yes | not yet | 60-dsomod |
| Utility → `Network` Off/On | Utility, page 3 | yes | not yet | 70-network |
| Utility → `Net Info` (state, address, web, SSH) | Utility, page 3 | yes | not yet | 70-network |
| dsomod menu (framebuffer menu) | Menu key held 3 s; `dsomod_menu` file on a USB stick; Utility → dsomod | yes | not yet | 60-dsomod |
| Overclock CPU/DDR with failsafe | dsomod menu → Overclock | registers simulated only | not yet | 60-dsomod |
| Full backup to USB | separate backup package; dsomod menu → Tools | yes | **yes** (DSO2D15 backup, 37/37 checksums) | backup |
| USB serial console | dsomod menu → Tools | yes | not yet (the user's scope already had DavidAlfa's) | 10-usb-console |
| Trace, grid, background colors | dsomod menu → Tools → Display colors; web page | yes | not yet in phoenix; the panel's red/blue swap was found on the DSO2D15 | 60-dsomod |
| Network kernel (TCP/IP, USB WiFi/Ethernet drivers) | separate kernel package | yes | **yes** (DSO2D15) | kernel_net |
| WiFi client, TL-WN722N v1 (AR9271) | `dsomod_wifi.txt` on a USB stick; dsomod menu → Network | yes (real dongle passed through) | **yes** (DSO2D15) | 70-network |
| WiFi client, RT5370 | as above | yes (real dongle passed through, scan only) | not yet | 70-network |
| WiFi access point | `MODE=ap` in `dsomod_wifi.txt` | yes (mac80211_hwsim) | not yet | 70-network |
| USB Ethernet (asix, ax88179, r8152, cdc_ether) | plug in | yes (QEMU usb-net) | not yet | 70-network |
| SSH (dropbear, key or password) | network | yes | not yet | 70-network |
| Web page: live screen, keys, settings | `http://<scope>/` | yes | **yes** (DSO2D15, before the color fix) | 70-network |
| SCPI over the network, port 5025 | network | yes | not yet | 60-dsomod + 70-network |
| Fast measurements (`#MEAS`) for the web page | web page → Measure | yes | not yet | 60-dsomod + 70-network |

### Notes on the new items

**dsomod items in phoenix menus.** The mechanism is in
[NATIVE_UI_INTEGRATION.md](NATIVE_UI_INTEGRATION.md).
* Firmware: uses exported libanolis functions only.
* Limits: only `utility_menu.xml` is tested; commands must end within 3 s and print one
  line.
* Fallback: anything unexpected leaves that menu stock, and `NATIVE_MENU=0` turns it all
  off.
* Test: `emu/suniv/tests/native_menu.py`.

**USB Devices.** Reads `/sys/bus/usb/devices` and lists the devices, but not hubs'
interfaces or root hubs. With a PC on the device port the controller is in device mode
and the list is empty. The toast shows one line, so a long list is cut off.

**Network / Net Info.**
* Need 70-network, the network kernel and network settings (`dsomod_wifi.txt`, imported
  once). Without them the items say what is missing.
* `Network` runs `dsomod-net disable/enable`. That stops or starts WiFi, the web page,
  SSH and SCPI, and the item shows the setting read back from `network.conf`.
* Turning the network off from the web page or over SSH ends that session.

### Test results

2026-12-07, dsomod 0.2.0. `dso3kb_dsomod_0.2.0.upk` (SHA-256 in `out/SHA256SUMS`) was
installed in the suniv emulator with the network kernel and network settings, then
`make test-native` ran (the details in brackets are shortened):

```text
PASS  items loaded  (4 item(s) loaded)
PASS  Utility menu extended  (12 items, dsomod's from 9)
PASS  stock items keep their numbers  (first dsomod item = 9)
PASS  button "USB Devices" runs its command  (exit 0)
PASS  button "Net Info" runs its command  (exit 0)
PASS  Network choice switches the setting  (ENABLED=1 -> ENABLED=0, 2 press(es))
PASS  Network choice switches back  (ENABLED=1, 1 press(es))
PASS  phoenix Pass/Fail sub-menu still opens
PASS  NATIVE_MENU=0 leaves the menus stock
all checks passed
```

These are emulator results, not real-scope results.

## Partly done

| Area | What exists | What is missing |
|---|---|---|
| Plugin system | `menu.d` files add menu items that run commands | packaging rules, versions, isolation, a plugin list in the UI |
| Shared state | choice items read and show `KEY=VALUE` setting files | change notification while a menu is open |
| Firmware signatures | code and data checked before each fixed-address hook (colors, SCPI); menus use only exported functions | one manifest of all checks, a startup report |
| Security | web: Basic auth, `X-DSO: 1` header required on POST (blocks plain cross-site forms), a wait after 5 wrong passwords; SSH: `root` by key only | the default password of the web page and of the SSH user `admin` (uid 0) is `admin`; no first-boot password; network SCPI has no password (as on LAN instruments); plain HTTP |
| Backup and recovery | full backup package; FEL recovery documented; kernel backup before flashing | guided restore, NAND health check |
| Web analysis | live screen, keys, measurements | waveform data API, FFT, logger |

## Not started

Everything below is still to do. None of it is in the menus. The planned place and the
first known obstacle are noted.

| Feature | Planned place | Known obstacle |
|---|---|---|
| Quick Fetch (fast waveform transfer) | Save/Recall | phoenix's waveform buffers and phmarek's work have not been studied yet |
| USB logic analyzer (FX2LP, D0–D7) | Decode | needs capture from userspace (libusb, fx2lafw firmware) and a way to draw digital traces into phoenix's wave area. There is no hook for that yet. |
| More protocol decoders | Decode / Trigger | phoenix's decoder code is not mapped yet |
| FFT / DSP extensions | Math | no FPU (soft float, 408 MHz); phoenix's FFT path is not mapped |
| Bode plot / frequency response | Generator (AWG) | needs control of the generator and timed measurements; the 2D models only |
| Persistence, segmented capture | Acquire / Display | FPGA capture model not known beyond what the emulator needs |
| Measurement statistics, data logger, pass/fail additions | Measure | the measurement frame layout is known (`#MEAS`); the UI is not done |
| AWG waveform editor | Generator | phoenix's arbitrary-wave file format not studied |
| Trigger and cursor additions | Trigger / Cursor | FPGA trigger registers beyond edge are not known |
| Community fixes (generator calibration, USB lock fix) | Utility / separate package | see [COMMUNITY_MODS.md](COMMUNITY_MODS.md); calibration changes need a separate package with a backup and manual steps |
| Phoenix watchdog | dsomod menu | — |
| USB gadget networking (CDC/RNDIS) | Utility | the scope has one USB controller; in device mode phoenix uses it for USBTMC |
| USB keyboard / mouse | — | phoenix reads only the keypad's input device |
| NTP, mDNS, MQTT | dsomod menu → Network | — |
| sigrok / PulseView support | — | depends on the logic analyzer |
| SDR, TV, audio, curve tracer | — | experimental; no work yet |
| External ESP32 / RP2040 | — | no work yet |
| Multi-device | — | no work yet |
| Overclock profiles | dsomod menu → Overclock | — |
| Overlay drawing over phoenix | any menu | no rendering hook yet; needed by several features above |

## Credits

* DavidAlfa and the EEVblog "Hacking the DSO2X1X" thread: the overclock logic
  (oc_manager), the USB console mod, and much of the knowledge about this scope.
* j123b567's scpi-parser: the SCPI parser inside phoenix that network SCPI feeds.
* Hantek: phoenix, libanolis and the GPL kernel source the network kernel is built from.
