# dsomod

Custom firmware add-on for **Hantek DSO2000 series** oscilloscopes: DSO2C10, DSO2C15,
DSO2D10 and DSO2D15 (firmware family `dso3kb`). It installs through the scope's own
**Update** menu and keeps Hantek's interface and menus. It adds:

- **Instruments:** a spectrum analyzer (with waterfall, tracking generator and EMI
  pre-scan), Bode plot, harmonics, a logic analyzer on a cheap USB module, a measurement
  logger, arbitrary waveforms.
- **A better scope:** exact frequency and time measurements for fast signals, a warning when
  the sample rate is too slow, fixes for the trigger level and lost keys, a watchdog,
  display themes.
- **Network** (with a USB WiFi or Ethernet adapter): a web page that looks and works like the
  front panel, SCPI over the network, SSH, the clock from the internet.
- **Service:** full backup and restore, flash and calibration checks, a safe mode.

Everything is where you would look for it, and most of it is also in one place:
**Utility → Apps** for the instruments and **Utility → System** for the scope itself.

> [!IMPORTANT]
> **Early stage.** The project is at version 0.x and is not mature yet.
> It has been tested on only one real scope, so expect bugs, and expect features and
> packages to change between versions. Use it only if you are prepared to recover your
> scope yourself.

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
  - SCPI on TCP port 5025 has no password, like most LAN instruments.
- **USB power:** the current limit of the front USB port is unknown. A WiFi dongle draws
  about 250–300 mA while transmitting.
- **Official firmware 20250418 is required.** The install package applies it for you.
  Some features patch the scope application in memory, and they turn themselves off on
  any other firmware version.
- **Testing so far:**
  - **Real hardware:** one DSO2D15 (2024 production, GD5F1GQ5 NAND), with **version
    0.1.0**: the main package, the network kernel, WiFi and the web UI. Everything added
    since then has run in the emulator only. If you try it on a scope, begin with the
    [short first run](docs/HARDWARE_TEST_PLAN.md#the-short-first-run).
  - **WiFi adapter:** only the TP-Link TL-WN722N v1 has been tested.
  - **Emulator:** every package was also run in a QEMU model of the scope, on real flash
    dumps.
  - **Other models** use the same firmware and should work, but nobody has confirmed them
    yet.

## Gallery

| | |
|---|---|
| ![DSO2D15 with a WiFi dongle in the front USB port](gallery/dso2d15-wifi-dongle.jpeg) | ![The web UI in a browser](gallery/web-ui-live-screen.jpeg) |
| DSO2D15 on WiFi, with a USB dongle in the front port | Web UI: live screen, front-panel keys and the settings panel |

## Features

### In the scope's own menus

New features go into phoenix's own side menus, so the scope keeps Hantek's interface
(phoenix is the name of Hantek's scope application). **Tested in the emulator only, not yet
on a real scope**, unless it says otherwise in
[docs/IMPLEMENTATION_STATUS.md](docs/IMPLEMENTATION_STATUS.md).

| Where | What |
|---|---|
| **Utility → Apps** | the instruments in one menu: Spectrum, Logic Analyzer, Bode Plot, Harmonics, Logger, Quick Save |
| **Apps → Spectrum**, **Math → Spectrum** | [spectrum analyzer](docs/SPECTRUM_ARCHITECTURE.md): spectrum, waterfall, density, peak and marker tables, channel power, OBW, ACPR; a tracking generator (D models), an EMI pre-scan (not a compliance measurement), VSA |
| **Wave Gen → Bode Plot** | sweeps the generator and plots a circuit's gain and phase, CH2 against CH1 (D models, [docs/BODE.md](docs/BODE.md)) |
| **Math → Harmonics** | THD, THD+N and the harmonics 2 to 10 of a channel ([docs/HARMONICS.md](docs/HARMONICS.md)) |
| **Decode → Logic Analyzer** | 8 digital channels from a cheap USB logic analyzer (Cypress FX2, "Saleae Logic" clones) on the front port: UART, I2C and SPI decoding, `.sr` files for PulseView ([docs/LOGIC_ANALYZER.md](docs/LOGIC_ANALYZER.md)) |
| **Measure → Logger** | the measurements on the screen to a CSV file on the USB stick, a row every 1 to 60 s ([docs/LOGGER.md](docs/LOGGER.md)) |
| **Measure** | FREQ, PERIOD and the other time measurements are exact for fast signals too (phoenix alone is up to 25 % off at 200 MHz); a note says when the sample rate is too slow to show the real wave ([docs/MEASUREMENTS.md](docs/MEASUREMENTS.md)) |
| **Wave Gen → Arb Shape, CH1 to Arb, USB to Arb** | fill ARB1 to ARB4 from the scope: 12 shapes, one period of CH1, or a CSV file (D models, [docs/AWG.md](docs/AWG.md)) |
| **Trigger → On V/div, Auto Level, Sensitivity** | the level stays right when the V/div changes, finds a signal it misses, and can be finer or calmer ([docs/TRIGGER.md](docs/TRIGGER.md)) |
| **Save/Recall → Quick Save** | the whole record to the USB stick, for a PC to turn into CSV ([docs/QUICK_FETCH.md](docs/QUICK_FETCH.md)) |
| **Display → Theme, Wave Look, Grid Style** | display themes and how traces are drawn; `Stock` is Hantek's look ([docs/THEME_SPECIFICATION.md](docs/THEME_SPECIFICATION.md)) |
| **Utility → System** | the dsomod menu (below), Network on or off, address, clock and time zone ([docs/CLOCK.md](docs/CLOCK.md)), USB devices, the flash's health, calibration checks ([docs/CALIBRATION.md](docs/CALIBRATION.md), [docs/GENCAL.md](docs/GENCAL.md)), a report of what dsomod changed in phoenix ([docs/PHOENIX_HOOKS.md](docs/PHOENIX_HOOKS.md#check-list-and-boot-report)) |

Without any setting:

- A **watchdog** starts the scope application again if it crashes or hangs, and a **safe
  mode** starts the scope without dsomod when a start failed several times
  ([docs/RECOVERY.md](docs/RECOVERY.md)).
- A **USB keyboard or mouse** on the front port works the front panel: F1–F5 for the side
  keys, letters for the menus, arrows and the wheel for the knobs
  ([docs/USB_INPUT.md](docs/USB_INPUT.md)).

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
  - full system backup to USB;
  - logs and system info to USB;
  - back USB port: USBTMC with the serial console, with network (ECM or RNDIS), or alone;
  - reset the scope's UI settings;
  - display colours (CH1, CH2, Math, grid, background);
  - features on or off, and the plugins (on, off, remove, install from USB);
  - reboot.
- **Network**: status (SSID, IP, signal, SSH, web address and password), on/off,
  reconnect, import settings.
- **System info**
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
  - the scope's front panel, with its keys and knobs where they are on the scope; the
    menu buttons on the live screen can be clicked as well;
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

## Packages

| File | What it does |
|---|---|
| `dso3kb_dsomod_backup.upk` | Changes nothing. Writes a full backup to `USB:/dsomod_backup/<serial>_<date>_full/`: raw flash partitions, file systems, EEPROM and MD5 sums. Needs about 250 MB free and takes a few minutes. |
| `dso3kb_dsomod_<version>.upk` | Main package. Applies official firmware 20250418 with Hantek's own update script, then installs the mods and reboots. The log goes to `USB:/dsomod_install.log`. |
| `dso3kb_dsomod_kernel_net.upk` | Optional. Writes the network kernel; read the warnings first. |
| `dso3kb_dsomod_kernel_fw.upk` | Optional. The network kernel plus a packet filter (`FIREWALL=1`) and the RTL8188EU WiFi driver, with its own modules. Tested in the emulator only. See [docs/kernel.md](docs/kernel.md#the-firewall-kernel). |
| `dso3kb_dsomod_kernel_stock.upk` | Writes the original kernel back. |
| `dso3kb_dsomod_uninstall.upk` | Removes all mods. The official firmware and the kernel stay. |
| `dso3kb_dsomod_restore.upk` | Puts parts of a full backup back: settings, model and serial number (`system.inf`), calibration, EEPROM, `/dso`, the root file system, the device tree, the kernel (never the boot loader). The first run only checks and writes a plan to the stick; it restores only what you then list in `dsomod_restore.txt`, after saving the present state. See [docs/RESTORE.md](docs/RESTORE.md). |
| `dso3kb_dsomod_gencal.upk` | Signal generator calibration (DSO2D models), step by step through `dsomod_gencal.txt`. Saves the present calibration first. See [docs/GENCAL.md](docs/GENCAL.md). |
| `dso3kb_dsomod_usbfix.upk` | For a USB port that does not see a stick until you press Update: removes only phoenix's factory-mode file `Square_cusp.tmp`, after saving it to the stick; `ACTION=undo` puts it back. Saved data stays. Tested in the emulator only. See [docs/COMMUNITY_MODS.md](docs/COMMUNITY_MODS.md#dsomods-usb-fix-dso3kb_dsomod_usbfixupk-090). |

## Installation

Get the packages from this repository's Releases page, or build them yourself (see
[Building from source](#building-from-source)).

You need a USB stick formatted as FAT32. Every package installs the same way:
1. Copy the `.upk` file to the stick. Keep its name as it is: spaces or other special
   characters in a file or folder name (a browser's ` (1)` on a second download counts)
   make the updater stop with error -3.
2. Plug the stick into the front USB port.
3. On the scope, open **Utility → Update → Update Firmware**, select the file and confirm.
4. Wait until the scope reboots.

Install in this order:

1. **Backup.** Install `dso3kb_dsomod_backup.upk`. The scope shows the progress on screen
   and reboots when it is done. Copy the backup to your PC and check it as described in
   [Backups](#backups). Do not continue until you have a good copy.
2. **Main package.** Install `dso3kb_dsomod_<version>.upk`.
3. **Network kernel** (optional, needed for WiFi and Ethernet). Read the warnings above,
   then install `dso3kb_dsomod_kernel_net.upk`. This package:
   - refuses to run without a USB stick;
   - saves your current kernel to `USB:/dsomod_backup/kernel/` and to the scope;
   - reads back and checks what it wrote;
   - writes the old kernel back if anything fails.

   Copy the saved kernel from `USB:/dsomod_backup/kernel/` to your PC too.
4. **Network settings.** Create `dsomod_wifi.txt` in the root of the stick:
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
   lists all the options: static IP, country, SSH, ports and access-point mode.

   Plug the stick in. Within a few seconds the scope stores the settings, deletes the
   passwords from the stick and renames the file:
   - to `dsomod_wifi.txt.applied` if it worked;
   - to `dsomod_wifi.txt.failed` if something is wrong, with the reason on the first line.

   For root login with a key, put an `authorized_keys` file next to it. Use an ECDSA or
   RSA key; ed25519 is not supported.
5. **Connect.** Remove the stick and plug in the TP-Link dongle, or a USB Ethernet adapter
   (untested on real hardware). The front port is the only one, so use a hub if you need
   both. Hold **MENU** for 3 s, open
   **Network** and note the IP address. Then:
   - in a browser: `http://<ip>/`
   - SSH: `ssh admin@<ip>`
   - SCPI: TCP port 5025

### First steps

- **See what is new:** press **Utility**, go to page 2, and open **Apps**. Spectrum is the
  first item; **Return** takes you back.
- **See how the scope is:** **Utility → System → Flash Health**, **Cal Info** and, on the last
  page, **Hook Report**, which says in one line whether all of dsomod works with your
  scope's firmware.
- **Change the look:** **Display → Theme**; `Stock` is Hantek's own.
- **Something is wrong?** If the scope application hangs, the watchdog starts it again
  within about a minute. To start the scope once without dsomod, switch it on with a USB
  stick in the front port that has an empty file named `dsomod_safe` in its root, or hold
  **Help** for 3 s when the scope screen appears and choose safe mode
  ([docs/RECOVERY.md](docs/RECOVERY.md#safe-mode-and-the-boot-menu)).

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
| `mtd1_cache.bin`, `mtd4_rootfs.bin`, `mtd5_data.bin` | raw images of the UBI partitions | Reference, and building an [emulator](#7-test-in-the-emulator-before-you-flash-recommended) image. **Never write these back raw**: that corrupts the flash. Restore from the `.tar.gz` files instead. |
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
- **On the scope, once:** `/data/dsomod/kernel_orig.uImage`, the original kernel.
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
  `rm -f /data/setup/last.pho /dso/etc/aslf/*` and `reboot`. Without dsomod, the
  community's factory reset daemon (`35-factory-reset-daemon`, off by default) or the SCPI
  command `PRIVate:FACTORY:RESET` do the same (forum reports; dsomod has not tested
  either on a hung scope).
- **The scope hangs after overclocking:** power-cycle it. Put an empty `DISABLE_OC` file
  on the stick if needed; the failsafe also switches overclock off after a crash.
- **The scope does not boot after a kernel install:** use FEL recovery. See
  [If the scope does not boot](docs/kernel.md#if-the-scope-does-not-boot) in the developer
  documentation, and note the warning above about newer units.

## Building from source

Everything that compiles runs inside a container (`dsomod-env`: Debian with an ARM cross
compiler), so the host needs only a few tools.

| Step | Command | Output |
|---|---|---|
| Unpack the official firmware | `tools/extract_all.sh` | `workspace/extracted/official/` |
| Container image (first time only) | `make image` | `dsomod-env`, about 1.4 GB |
| Network kernel and modules | `make kernel` | `kernel/build/out-net/`, about 1.3 GB |
| dsomod and the main, backup and uninstall packages | `make` | `out/*.upk` |
| Kernel packages | `make kernel-upk` | `out/dso3kb_dsomod_kernel_{net,stock}.upk` |

### 1. Install the host tools

You need Linux on x86-64 with **rootless podman**, `make`, `gpg`, `python3`, `tar`,
`gzip` and `file`.

```sh
sudo dnf install podman make gnupg2 python3 file        # Fedora
sudo apt install podman make gnupg python3 file         # Debian / Ubuntu
```

Free disk space: about 3 GB for the firmware build, plus about 2 GB if you also build the
emulator.

### 2. Get the source

```sh
git clone <this repository> dsomod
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

### 6. Build the packages

```sh
make             # dsomod, then out/dso3kb_dsomod_<version>.upk, _backup, _restore, _gencal, _usbfix and _uninstall.upk
make kernel-upk  # out/dso3kb_dsomod_kernel_net.upk and _kernel_stock.upk
make kernel-fw   # out/dso3kb_dsomod_kernel_fw.upk (builds the firewall kernel first)
ls -l out/
```

Each package is unpacked again after it is built and compared with its contents; the
build prints `[ok] verified` for it. `make kernel-upk` also refuses to build a network
kernel package if the kernel lacks the driver for any flash chip that Hantek's own kernel
supports.

Settings are in `workspace/custom_fw/config.mk`:
- `FW_VERSION`: the version in the package name.
- `BASE_FW`: the official firmware bundled in the main package. Leave it empty for a
  mods-only package; the scope must then already run 20250418.
- `MODS`: the mods to install, in install order.

Other useful targets:
- `make dsomod` rebuilds only the device tool.
- `make shell` opens a shell in the build container.
- `make clean` removes `build/` and `out/`.

### 7. Test in the emulator before you flash (recommended)

```sh
cd emu
make suniv-qemu                  # build QEMU with the scope machine (once)
make usb                         # virtual USB stick with ../out/*.upk on it
NAND=build/nand.bin USB=1 suniv/run.sh
```

The screen is on `vnc://127.0.0.1:5901`. Install the packages there through
**Utility → Update → Update Firmware**, exactly as on the scope.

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
| `network kernel not built: run 'make kernel'` | Run step 5 before `make` or `make kernel-upk`. |
| `missing .../hantek-kernel-156/uImage` | Add your stock kernel (step 3). |
| `network kernel lacks SPI NAND ...` | A file in `kernel/patches/` did not apply. Delete `kernel/build/linux` and run `make kernel` again. |
| `ERROR: uImage is ... bytes, U-Boot loads only 3145728` | The kernel configuration grew too much. Remove options from `kernel/net.config`. |
| podman permission errors | Use rootless podman as your normal user, not `sudo`. |

## Repository layout

```
docs/                       developer documentation
workspace/
├── custom_fw/              the firmware project
│   ├── src/dsomod/         dsomod (C): menu, overclock, web UI, SCPI bridge, kernel flasher,
│   │                       in-memory hooks into the scope application
│   ├── mods/               one folder per mod: files plus install/uninstall scripts
│   ├── kernel/             network kernel: config fragments, patches, build, module staging
│   ├── templates/          the update scripts inside the packages
│   ├── scripts/mkpkg.sh    package builder
│   ├── emu/                QEMU emulators (suniv/ = model of the scope's SoC)
│   └── docs/NETWORK.md     network and kernel design notes, recovery
├── tools/                  .upk unpack/pack, firmware and flash dump extraction
├── sdk/python/             the web API from Python (dsomod_web.py)
└── toolchain/              container image with the cross compiler
gallery/                    photos
```

Developer documentation is in [docs/](docs/README.md):

- [The UPK update file](docs/upk-format.md): its format, and how to unpack and build one
- [Mods and packages](docs/mods-and-packages.md): what the packages do on the scope, how
  to write a mod
- [The network kernel](docs/kernel.md): how it is built and written, and how to recover
- [Adding a USB network driver](docs/adding-drivers.md)
- [The emulators](docs/emulator.md)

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
  reference for the analyzer's commands.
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
