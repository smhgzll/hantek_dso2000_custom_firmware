# dsomod

> [!CAUTION]
> **This is AI-generated firmware.** The code, the tests and the documentation on this branch
> (`slop_firmware`) were written by an AI, Anthropic's Claude, at the owner's request; only the
> third-party parts listed under [Credits](#credits) were not. Assume that no person has checked it line by line,
> and read the [warnings](#-warnings-and-risks-read-this-first) before you put it on a scope.
>
> **You only want WiFi, SSH and the web page?** Take the
> [`main` branch](https://github.com/smhgzll/hantek_dso2000_custom_firmware/tree/main) and its
> [release 0.1.0](https://github.com/smhgzll/hantek_dso2000_custom_firmware/releases/tag/v0.1.0). It is also
> written with AI, but much smaller, and it was tested on a real scope.

dsomod is an unofficial add-on for the firmware of **Hantek DSO2000** oscilloscopes: DSO2C10, DSO2C15, DSO2D10 and DSO2D15.
You install it with a USB stick through the scope's own **Update** menu. Hantek's interface, menus and keys stay as they are;
dsomod adds instruments, a web page and many fixes. You can remove it again with another package.

![A DSO2D15 with dsomod: the spectrum of a 20 MHz signal from 0 to 150 MHz, its harmonics numbered H1 to H7](gallery/dso2d15-spectrum-harmonics.jpeg)

*A real DSO2D15 with dsomod: the spectrum of a 20 MHz signal. The scope finds the harmonics and numbers them.*

**On this page:** [What you get](#what-you-get) · [What has been tried](#what-has-been-tried) · [Warnings](#-warnings-and-risks-read-this-first) ·
[New in 0.22.0](#what-is-new-in-0220) · [From DavidAlfa's findings](#from-davidalfas-findings) · [Installation](#installation) · [Driver package](#the-driver-package-more-adapters-and-iphones) · [First steps](#first-steps) ·
[The instruments, one by one](#the-instruments-one-by-one) · [Network and web page](#network-and-web-page) · [Gallery](#gallery) ·
[Backups](#backups) · [Problems, uninstall](#uninstall-and-recovery) · [Building](#building-from-source) · [All documents](#documentation)

## What you get

| | | More |
|---|---|---|
| **Radio receiver** | FM with station names, AM, side band and Morse code from 5 kHz to 250 MHz, with a piece of wire. You hear it on the web page | [guide](docs/guides/sdr.md) |
| **Radio with an RTL-SDR stick** | the same receiver from 24 to 1766 MHz, FM radio without holes, with such a stick at the front USB port. FM radio runs on a real scope | [document](docs/RTLSDR.md) |
| **Digital radio (DAB+)** | the list of the stations with a piece of wire; the web page plays those that come in clean enough | [document](docs/DAB.md) |
| **Composite video on the screen** | the picture of a home computer, console or camera: PAL, NTSC, SECAM, black and white, with its lines, frequencies and sync level for repairs. It showed a generator's test pictures on a real scope, 7 to 15 a second | [below](#composite-video-video-in) |
| **USB microscope** | the picture of a USB camera live on the scope's screen: freeze, zoom, save | [guide](docs/guides/camera.md) |
| **Spectrum analyzer** | shows more the closer you zoom in, numbers the harmonics, waterfall, markers; EMI pre-scan; tracking generator (D models) | [guide](docs/guides/spectrum.md) |
| **LCR meter** (D models) | capacitors, coils and resistors with one 1 kΩ resistor, and how far off each reading can be | [guide](docs/guides/lcr-meter.md) |
| **Impedance graph, part tester** (D models) | a part's impedance from 20 Hz to 10 MHz; names diodes, LEDs, transistors and their pins | [guide](docs/guides/impedance-and-part-tester.md) |
| **Voltmeter** | DC, AC and DC+AC of both channels in large figures | [guide](docs/guides/lcr-meter.md#voltmeter) |
| **Logic analyzer** | 8 digital channels from a cheap USB logic analyzer, with UART, I2C and SPI decoded | [document](docs/LOGIC_ANALYZER.md) |
| **More instruments** | Bode plot, harmonics and THD, a logger to a CSV file, arbitrary waveforms, quick saving of long records | [all features](docs/FEATURES.md) |
| **A better scope** | exact frequency and time measurements, a trigger that holds, smoothing filters, more pictures a second, themes | [what is fixed](docs/FIXES.md) |
| **Network** | with a USB WiFi or Ethernet adapter or a phone's USB cable: the scope in your browser, SCPI, SSH, the clock from the internet | [below](#network-and-web-page), [more adapters and phones](#the-driver-package-more-adapters-and-iphones) |
| **Mouse and keyboard** | plug them into the front port; the mouse has a pointer on the scope's screen | [guide](docs/guides/mouse.md) |
| **Screen saver** | a clock with metal flaps, a dial, the weather, a winter's night with snow, when the scope has nothing to do | [document](docs/SCREENSAVER.md) |
| **Service** | full backup and restore, checks of the flash and the calibration, a watchdog, a safe mode | [below](#backups) |

"D models" are the DSO2D10 and DSO2D15, the ones with a signal generator. Most instruments are in one menu, **Utility → Apps**; what concerns the scope itself is in **Utility → System**.

## What has been tried

> [!IMPORTANT]
> **Early stage.** [Version 0.22.0](https://github.com/smhgzll/hantek_dso2000_custom_firmware/releases/tag/v0.22.0) is a pre-release. One person's scope, a DSO2D15 made in 2024, is the only real one it was developed on.
> Everything runs in an emulator of the scope first, and much of it has run only there. Expect bugs, and use it only if you are ready to recover your scope yourself.

| Part | On a real scope (DSO2D15) | In the emulator |
|---|---|---|
| Installing, WiFi (TP-Link TL-WN722N v1), web page, themes, terminal | yes | yes |
| Trigger and measurements | yes, measured with signals from 10 to 300 MHz | yes |
| More pictures a second, FFT, Auto (0.22.0) | yes | yes; how fast they are only a real scope shows |
| Radio receiver | FM radio: names, sound, without gaps. Not the other modes | all modes, with made-up stations |
| RTL-SDR stick | FM radio, with one stick. Not the other bands | all bands and modes, with that stick |
| USB hub with its own power supply | one 7-port hub: WiFi (AR9271) and the RTL-SDR stick together, with 0.16.0 | yes |
| [Other WiFi and Ethernet adapters](#the-driver-package-more-adapters-and-iphones) (0.19.0) | **no** | the drivers load; without the adapters themselves |
| [Internet from a phone's USB cable](#use-an-android-phone) (0.19.0) | **no** | Android's way up to the internet; for the iPhone only the scope's side |
| A keyboard or mouse in the hub as well | a wireless keyboard's receiver, WiFi and the RTL-SDR stick together, with 0.16.0 | keyboard, mouse, network and a USB stick at once |
| Screen saver | the pictures, the start by itself, V0, the menu; [WiFi beside it](docs/SCREENSAVER.md#wifi-and-the-saver) | yes |
| Digital radio (DAB+) | the list of 19 stations; the sound of those in one of two blocks | yes, with made-up stations |
| Analog TV | **no picture seen yet**: no station to receive, and the processor is slow | from recordings of a made-up station |
| [Composite video in](#composite-video-video-in) | a generator's NTSC, SECAM and PAL M test pictures; a real computer not yet | from recordings of made-up signals |
| Switching the display off | yes | yes |
| USB camera | yes, with one microscope: 9 sharp pictures a second, saving | yes |
| Spectrum analyzer | spectrum, zoom, harmonics | also waterfall, EMI, tracking generator, VSA |
| LCR meter | a 100 nF capacitor and a small coil, close to what a handheld meter says | yes |
| Impedance graph, part tester, voltmeter | they open and close; no part was measured yet | yes |
| Mouse | the pointer works | all clicks, with virtual mice |
| Logic analyzer | reported by users: FX2 and SLogic8 U2 work [up to 2 MHz](docs/LOGIC_ANALYZER.md#results-on-a-real-scope-0200-2026-12-29), less in the longest captures; the Kingst LA1010 works | FX2, LA1010 and SLogic8 U2, all virtual |
| Bode plot, harmonics, logger, arbitrary waveforms, keyboard, Ethernet | no | yes |
| Backup package | yes, every file checked | yes |
| Restore, generator calibration, USB fix, firewall kernel | no | yes |
| Overclocking | no | the menu and its safety net |

The parts of 0.18.0 run on the real scope; they were put there over the network, file by file, and so was the faster composite video of 0.19.0. **The other new things of 0.19.0, the drivers, the phones and the correction of the menus, have run in the emulator only.** The SLogic8 U2 of 0.20.0 works on one user's DSO2D15. **What is new in 0.21.0 has run in the emulator only; of 0.22.0 the parts [marked "yes" here](#from-davidalfas-findings), Auto and the trigger ran on the real scope.** **Other models** use the same firmware and should work, but nobody has confirmed them.
Did you try something that is marked "no"? Please [tell how it went](https://github.com/smhgzll/hantek_dso2000_custom_firmware/issues), also when it works. More about it: [which version ran where](docs/IMPLEMENTATION_STATUS.md#which-version-ran-where).

**Unofficial project.** It is not made, endorsed or supported by Hantek. Hantek and the model names are trademarks of their owners.

## ⚠ Warnings and risks: read this first

- **You can brick your scope.** These packages change the scope's internal flash. You use them at your own risk, and doing so will probably void your warranty.
- **Make a full backup first** with `dso3kb_dsomod_backup.upk`, and copy it to your PC. It contains your serial number and calibration data: keep it private and don't upload it anywhere.
- **Do not cut the power** while an update is running.
- **The network kernel is the most dangerous package.** It rewrites the kernel partition. If the scope does not boot afterwards, recovery needs FEL mode and a PC.
  - Newer scopes (made in 2023 or later, GigaDevice GD5F1GQ5 flash, U-Boot from 2023) are a special risk: the community's FEL tools do not know their flash chip, so FEL recovery will **probably not work** on them.
  - Use only the kernel package from this project. It carries the driver for these chips. Never flash an older kernel onto such a scope.
- **Official firmware 20250418 is required.** The main package installs it for you. Some features change Hantek's program in memory; on any other version they turn themselves off.
- **Overclocking: stay within the safe limits.** CPU at most **648 MHz**, RAM at **stock**. More makes the scope freeze, and RAM errors can silently damage data that it writes to its flash, such as the calibration.
  Set the clocks back to stock before you install an update. [Overclocking: safe limits](docs/OVERCLOCKING.md)
- **Network security is basic.** Use the network only where you trust everybody on it ([docs/SECURITY.md](docs/SECURITY.md)).
  - The web page is plain HTTP with a password. Until you set one, whoever opens the page first can choose it.
  - The SSH user `admin` has root rights. It takes no password until one is set.
  - SCPI on TCP port 5025 has no password, like most LAN instruments, until you set one (**Utility → System → SCPI Lock**).
- **USB power:** nobody knows how much current the front USB port can give. A WiFi adapter takes 250 to 300 mA while it sends, and an RTL-SDR stick is said to take about as much all the time. If the scope restarts or a device drops out, use a hub with its own power supply.

## What is new in 0.22.0

Most of it is about the oscilloscope itself. Much of it began with [what DavidAlfa found out about this scope](#from-davidalfas-findings).

- **More pictures a second.** On a real DSO2D15 with one channel: 53 to 58 instead of 33, with the FFT 34 to 42 instead of 17. The screen itself can show 60. **Display → page 3 → Refresh**: **Smooth** is the default,
  **Fast** gives the most, **Stock** is Hantek's own way and the slowest. [The numbers](docs/BENCHMARKS.md#pictures-a-second-final-state-of-0220-a-real-scope-2026-12-31)
- **Auto finds the signal on a channel that is off,** and each channel with a signal shows its frequency afterwards. Before, the **Auto** key did nothing at all when both channels were off.
- **A trigger that holds beside a second signal.** With a small slow signal next to a fast one, half of the pictures began on the wrong slope; now none did. **If you update, do this once:**
  press **Trigger**, go to page 2, and set **Sensitivity** to **Auto**. An update does not change a setting that your scope has stored.
- **Zoom of a stopped record shows what the memory holds,** not a stretched picture.
- **FFT:** an average of up to 128 frames, a vertical position of its own, and a centre frequency that is not lost.
- **Pictures go to the USB stick as PNG in the background;** the capture goes on. CSV files are written faster, with a time column that counts.
- **Factory defaults:** when the scope's screen appears after switching on, hold **Default Setup** for 3 seconds, then press **F6**. WiFi, passwords and every calibration stay. ([The boot menu](docs/RECOVERY.md#the-boot-menu))
- **Many repairs**, among them: Stop holds the picture, right values in Normal at slow time bases, steady values in Scan, the capture goes on while a position knob turns.

**What ran where.** On the real scope: the pictures a second, the FFT, Auto, the trigger, the values in Normal at slow time bases, and the position knobs. Everything else has run in the emulator only.
All the details: [What is new in 0.22.0](docs/WHATS_NEW.md#what-is-new-in-0220-more-pictures-a-second-and-an-auto-that-finds-the-signal).

### From DavidAlfa's findings

**DavidAlfa** publishes mods and packages for this scope in the EEVblog community. In 2026 they wrote down what is slow or wrong in Hantek's program, and what they repaired in a firmware of
their own. For 0.22.0 each point of these lists was looked at in Hantek's program, and dsomod got its own answer to it. **The ideas and findings are DavidAlfa's; the code is dsomod's own, none of theirs is in it.** Thank you!

| What DavidAlfa found or showed | What dsomod does now | Where | Tried on a real scope |
|---|---|---|---|
| The display hardware can mix the traces with the grid by itself | the traces have a layer of their own ([how](docs/DISPLAY_LAYERS.md)) | **Display → page 3 → Refresh** | yes: up to 58 pictures a second instead of 33 |
| Hantek calculates in floating point, which this processor is slow at | Math and the FFT are worked out in integers, with the same results | **Math** | yes: with the FFT 40 to 42 pictures a second instead of 17 |
| A stopped scope works as hard as a running one | it draws only when something changes, else four times a second | **Refresh** = **Smooth** or **Fast** | yes: 27 % of the processor instead of 81 % (Smooth) |
| The wave stops while a position knob turns | the capture goes on | the position knobs; not with **Stock** | yes |
| In Normal at 100 ms/div and slower the trace is wrong until the trigger is touched | the settings in use count. The flat line they describe was not seen here, wrong values were | **Trigger → Mode → Normal** | yes |
| Stop in Normal: the next trigger changes the picture once more | the picture stays | **Run/Stop** | no |
| Zoom stretches the picture instead of reading the memory | it reads the record's own points | **Horizontal → Zoom**, stopped | no |
| The FFT has no average and no position of its own, and loses its centre | all three | **Math → Operator → FFT** | no |
| Moving a channel throws a Roll or Scan picture away; a black gap runs before the trace | the picture moves along; the gap is a thin mark | from 100 ms/div on | no |
| Persistence is gone at Stop | it stays until Run or **Clear Persist** | **Display → Persistence** | no |
| Saving a picture stops the scope | PNG, in the background | **Save → Type Picture → Format** | no |
| Readouts change too fast to be read | 0.15 to 1 s, and a counter for the pictures a second | **Display → page 3 → Readouts**, **FPS** | no |
| Colours to take along | to and from the USB stick | **Display → page 3 → Save Colors**, **Load Colors** | no |
| A beep for each USB stick | it follows the sound setting, or is off alone | **Utility → System → USB Beep** | no |
| A calibration that is given up counts as good; damaged setup files are loaded | the old calibration stays; such a file is refused | **Utility → Calibrate**, **Save/Recall** | no |
| Factory defaults and Hantek's own program at hand | both | hold **Default Setup** at the start, or **Utility → System → Boot Menu** | no |

From DavidAlfa's earlier work dsomod already had the USB console, the date and PNG mods, the overclocking procedure and the way to calibrate the generator ([Credits](#credits)).

**Not taken over:** a faster or reversed knob, an FFT graticule with 12 divisions, and a menu to switch single patches on and off. **DavidAlfa's own firmware is another project:** it replaces Hantek's program, and dsomod's
changes only work with Hantek's 20250418. Install one of the two, not both.

| Older version | What it brought |
|---|---|
| [0.21.0](docs/WHATS_NEW.md#what-is-new-in-0210-longer-captures-on-the-logic-analyzer) | USB logic analyzers: longer captures, a [Speed Test](#logic-analyzer), missing samples noticed |
| [0.20.0](docs/WHATS_NEW.md#what-is-new-in-0200-sipeed-slogic8-u2) | a [driver for the Sipeed SLogic8 U2](docs/guides/slogic8-u2.md) logic analyzer |
| [0.19.0](docs/WHATS_NEW.md#what-is-new-in-0190-many-more-adapters-phones-faster-video) | the [driver package](#the-driver-package-more-adapters-and-iphones) for many more WiFi and Ethernet adapters and iPhones, the [internet of an Android phone](#use-an-android-phone), composite video three times as fast, and two faults of 0.18.0 repaired: **if you use 0.18.0, please update** |
| [0.18.0](docs/WHATS_NEW.md#what-is-new-in-0180-composite-video-on-the-scopes-screen) | [composite video on the scope's screen](docs/VIDEO_IN.md): PAL, NTSC, SECAM |
| [0.17.0](docs/WHATS_NEW.md#what-is-new-in-0170-screen-savers-wifi-that-stays) | [screen savers](docs/SCREENSAVER.md), and WiFi that stays connected: **if you use 0.16.0 with WiFi, please update** |
| [0.16.0](docs/WHATS_NEW.md#what-is-new-in-0160-rtl-sdr-sticks-a-usb-hub-dab-better-fm-radio) | radio with an RTL-SDR stick, a USB hub at the front port, digital radio (DAB+), much better FM radio, its sound at GEN OUT, the display off |
| [0.15.0](docs/WHATS_NEW.md#what-is-new-in-0150-sdr-a-radio-receiver) | radio receiver (SDR), USB microscope, more pictures a second |
| [0.14.0](docs/WHATS_NEW.md#what-is-new-in-0140-impedance-graph-part-tester-spectrum-zoom) | impedance graph, part tester, spectrum zoom with numbered harmonics, long captures on the logic analyzer, mouse pointer |
| [0.13.0](docs/WHATS_NEW.md#what-is-new-in-0130-lcr-meter-and-voltmeter) | LCR meter and voltmeter with their own calibration |
| [0.12.5, 0.12.6](docs/WHATS_NEW.md#what-is-new-in-0126-and-0125-auto-keeps-your-smoothing) | the Auto key keeps your smoothing settings |
| [0.12.4](docs/WHATS_NEW.md#what-is-new-in-0124) | repairs the menu items that did nothing in 0.12.2 and 0.12.3: **if you have one of those two, update** |
| [0.12.3](docs/WHATS_NEW.md#what-is-new-in-0123-kingst-la1010-experimental) | driver for the Kingst LA1010 logic analyzer |
| [0.12.2](docs/WHATS_NEW.md#what-is-new-in-0122-follower-requests) | wishes of users: notes that cover nothing, more digits in the statistics, Apps and System on page 1 |
| [0.12.1](docs/WHATS_NEW.md#what-is-new-in-0121) | trigger and measurements corrected on a real scope; two signals that both stand still |
| [0.12.0 and before](docs/WHATS_NEW.md#what-is-new-in-0120) | smoothing filters, themes, spectrum analyzer, web page, logger, and more |

Every single change: [CHANGELOG.md](CHANGELOG.md).

## Installation

### Packages

Download them from [release 0.22.0](https://github.com/smhgzll/hantek_dso2000_custom_firmware/releases/tag/v0.22.0), or [build them yourself](#building-from-source).
(0.1.0 on the same page is the small network firmware of the `main` branch.)

| File | What it does |
|---|---|
| `dso3kb_dsomod_backup.upk` | Changes nothing. Writes a full backup to `USB:/dsomod_backup/<serial>_<date>_full/`: flash, files, EEPROM and check sums. Needs 256 MB free and takes a few minutes. |
| `dso3kb_dsomod_0.22.0.upk` | **The main package**, for the first installation and for updates. Installs the official firmware 20250418 and dsomod, then reboots. Files that are already the same are not written; a power cut leaves the old or the new version, never a mix. The log goes to `USB:/dsomod_install.log`. |
| `dso3kb_dsomod_kernel_net.upk` | Optional. The network kernel: WiFi, Ethernet, the web page and the USB camera need it. Read the [warnings](#-warnings-and-risks-read-this-first) first. |
| `dso3kb_dsomod_adapters.upk` | **The driver package**, optional, since 0.19.0 and unchanged since: drivers for many more WiFi and Ethernet adapters, and what an iPhone needs. Install it after the main package; it stays when you update. [Do you need it, how to install and use it](#the-driver-package-more-adapters-and-iphones). |
| `dso3kb_dsomod_kernel_stock.upk` | Writes the original kernel back. |
| `dso3kb_dsomod_uninstall.upk` | Removes dsomod. The official firmware and the kernel stay. |
| `dso3kb_dsomod_restore.upk` | Puts parts of a backup back: settings, model and serial number, calibration, EEPROM, files, kernel. The first run only checks and writes a plan to the stick ([RESTORE.md](docs/RESTORE.md)). |
| `dso3kb_dsomod_gencal.upk` | Calibrates the signal generator (D models), step by step. Saves the present calibration first ([GENCAL.md](docs/GENCAL.md)). |
| `dso3kb_dsomod_usbfix.upk` | Only for a USB port that does not see a stick until you press Update. It removes one file, after saving it to the stick ([COMMUNITY_MODS.md](docs/COMMUNITY_MODS.md#dsomods-usb-fix-dso3kb_dsomod_usbfixupk-090)). |
| `dso3kb_dsomod_kernel_fw.upk` | The network kernel with a firewall and one more WiFi driver. Not in the release: [build it yourself](docs/kernel.md#the-firewall-kernel). |

### What to install

| Your scope | Install, in this order |
|---|---|
| Hantek's firmware, you do not need a network | 1. backup, 2. main package |
| Hantek's firmware, you want WiFi, Ethernet, the web page or a camera | 1. backup, 2. main package, 3. network kernel, 4. the network settings file |
| dsomod is already on it | 1. backup, 2. the new main package. The kernel stays as it is: [Updating](#updating-an-older-dsomod) |
| Your WiFi or Ethernet adapter needs another driver, or you want to use an iPhone's internet | the above, then the driver package: [do you need it?](#do-you-need-it) |

You can add the network kernel at any time later. Always install the main package first: then you know that dsomod works on your scope before you take the riskier step. The kernel alone gives no network, because the drivers and the network settings are in the main package.

### How to install a package

**You need** a USB stick formatted as FAT32, with at least 256 MB free for the backup. The scope has one front USB port, so take a WiFi adapter out while you install.

1. Check the download: put `SHA256SUMS` next to the packages and run `sha256sum -c --ignore-missing SHA256SUMS`. Every line must end in `OK`.
2. Copy the `.upk` file to the stick, not into a folder. **Keep its name as it is:** a space or another special character in a file or folder name (a browser's ` (1)` on a second download counts) makes the updater stop with error -3.
3. Plug the stick into the front USB port. A small stick symbol appears at the bottom right of the screen.
4. Press **Utility**, then the button next to **Update** (the third one; the fifth once dsomod is on the scope), then the button next to **Update Firmware**. A list opens with the folders and the `.upk` files on the stick; other files are not shown.
5. Turn the **V0** knob until your file is marked green, and press the knob. The scope asks `Please press F3 to update or press F5 to cancel`.
6. Press **Start update** (F3, the third button). `Updating...` appears with a percentage. It can stand still for more than a minute (in the emulator at 11 %). Then a dsomod screen lists the steps of the installation.
7. Wait until the scope reboots by itself and shows its normal screen. Until then, do not switch it off, and leave the stick in. In the emulator all this took about five minutes.

A package checks the scope's model and the free space first. When something is wrong it says so, changes nothing and reboots.

| What you see | What to do |
|---|---|
| **Update** does nothing when you press it | The scope has not noticed the stick: there is no stick symbol at the bottom right. Switch the scope off and on with the stick plugged in. (dsomod up to 0.13.0 needs that after its menu or the logic analyzer has been open) |
| The list stays empty | Is the stick FAT32? Is the file outside of folders, and does its name end in `.upk`? |
| `Updated Failed! Error code is -3` | A file or folder on the stick has a space or a special character in its name |
| `Updated Failed! Error code is -5` | The updater could not unpack the package, as a rule because there is not enough room in the scope's own memory. Nothing was changed. Switch the scope off and on: dsomod then clears what the updater left behind. 0.21.0 needs at least 18 MB free, like the versions since 0.17.0; the driver package about 10 MB. How much is free: `df -h /` in the [Terminal](docs/TERMINAL.md) |
| `Updating…` stands still, for example at 11 or 35 %, for more than three minutes | The same: not enough room. Switch the scope off and on. Nothing was changed |
| The scope restarts with the old version, and `dsomod_install.log` on the stick says `FAILED: not enough room on the flash` | The package could be unpacked, but there was not enough room to install it. Nothing was changed. The main package needs at least 18 MB free, the driver package about 10 MB |
| The scope does not see any stick until you press Update | That is a known fault of Hantek's software: [the USB fix](docs/COMMUNITY_MODS.md#dsomods-usb-fix-dso3kb_dsomod_usbfixupk-090) |

### First installation

1. **Backup.** Install `dso3kb_dsomod_backup.upk`. The scope shows the progress and reboots when it is done. Copy the folder `dsomod_backup` to your PC and [check the copy](docs/guides/backup-and-recovery.md#check-the-copy). Do not go on until you have a good copy.
2. **Main package.** Install `dso3kb_dsomod_0.22.0.upk`. It takes a few minutes. The log is on the stick afterwards, as `dsomod_install.log`.
3. **Try it.** Do the [short first run](docs/HARDWARE_TEST_PLAN.md#the-short-first-run): nine steps, about half an hour. It also shows you the way back before you need it. Turn V/div through all its steps as well: since 0.12.0 dsomod talks to the front end with shorter pauses ([what to look at](docs/HARDWARE_TEST_PLAN.md#113-the-quicker-drawing-smoothing-and-the-500-mhz-range-from-0120)).
4. **Network kernel** (optional). Read the [warnings](#-warnings-and-risks-read-this-first) again, then install `dso3kb_dsomod_kernel_net.upk` with the stick left in. This package:
   - refuses to run without a USB stick;
   - saves your present kernel to `USB:/dsomod_backup/kernel/` and to the scope;
   - reads back and checks what it wrote;
   - writes the old kernel back if anything fails.

   If the screen says **CRITICAL - DO NOT POWER OFF**, leave the scope on and install the package again. Copy the saved kernel from `USB:/dsomod_backup/kernel/` to your PC too.
5. **Network settings.** Make a text file `dsomod_wifi.txt` on the stick, not in a folder:
   ```
   SSID=MyNetwork
   PASSWORD=my-wifi-password
   IP=dhcp
   WEB_PASSWORD=choose-a-password
   ```
   `WEB_PASSWORD` is the login of the web page and of the SSH user `admin`: 6 to 63 printable ASCII characters, not `admin`. Without it, the web page asks for one on the first visit.
   [The example file](workspace/custom_fw/mods/70-network/rootfs/usr/share/dsomod-net/dsomod_wifi.txt.example) lists all the options: static IP, country, SSH, time zone, ports and access-point mode.

   Plug the stick in. Within a few seconds the scope stores the settings, deletes the passwords from the stick and renames the file:
   - to `dsomod_wifi.txt.applied` if it worked;
   - to `dsomod_wifi.txt.failed` if something is wrong, with the reason on the first line.

   For a root login with a key, put an `authorized_keys` file next to it: an ECDSA or RSA key; ed25519 is not supported.
6. **Connect.** Take the stick out and plug in the WiFi adapter, or a USB Ethernet adapter. With a USB hub that has its own power supply both fit (0.16.0 or later). An [Android phone](#use-an-android-phone) or an [iPhone](#use-an-iphone-or-ipad) on its USB cable does it too. If the scope says that your adapter needs one more package, install [the driver package](#install-the-driver-package). **Utility → System → Net Info** shows the IP address. Then:
   - in a browser: `http://<ip>/`, user `admin`
   - SSH: `ssh admin@<ip>`
   - SCPI: TCP port 5025

### Updating an older dsomod

Install the new main package over the old one. You do not need to uninstall anything.

1. **Overclocking back to stock**, if you use it: dsomod menu → Overclock → Restore stock clocks.
2. **Make a new backup** with the new `dso3kb_dsomod_backup.upk`. Keep the old one too: it holds the state before dsomod.
3. **Install `dso3kb_dsomod_0.22.0.upk`.** Your settings stay: WiFi, passwords, colours, the calibration of the LCR meter, the features you turned on.
4. **Check it.** The [dsomod menu](docs/FEATURES.md#dsomod-menu-on-the-scope) shows the new version at the top right. **Utility → System → Hook Report** should say that none is stock.
5. **Load the web page again** with **F5**, so that your browser takes the new one.

- **The network kernel needs no update.** One exception: if the picture while the scope starts is full of noise, it has the very first network kernel (`uname -v` shows `#6`); the kernel package of this release (`#7`) draws a clean one.
- **From 0.1.0 or 0.2.0:** if you still use `admin`/`admin`, the web page asks for a new password on the next visit, and SSH takes no password until you have set it.
- **From 0.19.0 to 0.21.0:** worth it for everybody who uses the oscilloscope: more pictures a second and many repairs. Set **Trigger → page 2 → Sensitivity** to **Auto** once afterwards. The driver package stays as it is; you need not install it again.
- **From 0.18.0:** please update. Its menus can stop Hantek's program for 10 to 15 seconds, and its composite video is slow.
- **From 0.16.0 with a WiFi adapter:** please update. That version can lose the network when much is sent ([the reason](docs/KNOWN_ISSUES.md)).
- **From 0.10.0, 0.12.2 or 0.12.3:** please update. In 0.10.0 USB keyboards and mice do nothing after a normal start; in the other two most of dsomod's menu items do nothing.
- **Tested in the emulator:** 0.21.0 to 0.22.0, and the steps before it since 0.9.0 ([the list](docs/IMPLEMENTATION_STATUS.md#which-version-ran-where)). Not tested: straight from 0.1.0.

## The driver package: more adapters, and iPhones

<a name="driver-package-step-by-step"></a>

`dso3kb_dsomod_adapters.upk` is a second, optional package beside the main one. It brings the drivers for many more USB WiFi and Ethernet adapters, and the program that an iPhone needs before it shares its internet. It is a file of its own because most scopes do not need it, and because the scope has no room to unpack both at once.

> [!NOTE]
> **Nobody has plugged one of these adapters or phones into a scope yet.** In the emulator all drivers load, the right one is chosen by the adapter's ID, the WiFi 6 part joined a WPA2 network, and an Android phone's way of connecting worked up to the internet. The adapters and phones themselves were not there. If you try one, please [tell how it went](#tell-how-it-went), also when it works.

### Do you need it?

| You want to use | Driver package |
|---|---|
| TP-Link TL-WN722N **v1** (Atheros AR9271), WiFi sticks with Ralink RT2870, RT3070, RT5370, RT5572 or MediaTek MT7601U | no, the main package has the driver |
| USB Ethernet with Realtek RTL8152, RTL8153 or an ASIX chip (100 Mbit/s, 1 Gbit/s) | no |
| The internet of an **Android phone** over its USB cable | no |
| WiFi sticks with Realtek RTL8188 or RTL8192, such as RTL8192SU (`0bda:8174`), TP-Link TL-WN722N **v2 and v3**, TL-WN725N v2 | **yes** |
| WiFi 5 sticks with Realtek RTL8811, RTL8812, RTL8814, RTL8821, RTL8822 or MediaTek MT7610U, MT7612U, such as TP-Link Archer T2U Nano, T3U, T4U v3, Alfa AWUS036ACM | **yes** |
| WiFi 6 sticks with MediaTek **MT7921AU**, such as Netgear A8000, Alfa AWUS036AXML, Comfast CF-952AX | **yes** |
| USB Ethernet with 2.5 or 5 Gbit/s (Realtek RTL8155, RTL8156, RTL8157, Aquantia AQC111), or with a Microchip, Davicom, MosChip or Pegasus chip | **yes** |
| The internet of an **iPhone or iPad** over its USB cable | **yes** |
| Other WiFi 6 sticks, WiFi 7 sticks | they do not work, with or without it: their drivers need a much newer kernel |

**Not sure which chip is in yours?** The name on the box does not tell; makers sell different chips under one name. Two ways:

- **Let the scope say it.** Plug the adapter in. If it needs this package, the scope's screen says `USB adapter 0bda:8174 needs one more package: dso3kb_dsomod_adapters.upk`, with the ID of yours.
- **Look up its USB ID**, two groups of four characters such as `0bda:8174`, in [the list of 933 IDs](docs/ADAPTER_IDS.md). The part of the list it stands in says which package it needs.
  - Windows: Device Manager → right-click the adapter → **Properties → Details → Hardware Ids**. `USB\VID_0BDA&PID_8174` means `0bda:8174`.
  - Linux: `lsusb`. macOS: System Information → USB, Vendor ID and Product ID.

### Install the driver package

**Before:** the scope must have the main package **0.19.0 or later**, and the network kernel. If one of them is missing, [install it first](#first-installation), in this order: main package, network kernel, driver package. The scope needs about 10 MB of free memory while it installs; 4.4 MB of it stay in use.

1. Copy `dso3kb_dsomod_adapters.upk` from the [release](https://github.com/smhgzll/hantek_dso2000_custom_firmware/releases/tag/v0.22.0) to the USB stick, not into a folder, and do not change its name.
2. Take the WiFi adapter out of the front port and plug the stick in. A small stick symbol appears at the bottom right.
3. Press **Utility**, then the button beside **Update**, then the button beside **Update Firmware**.
4. Turn **V0** until `dso3kb_dsomod_adapters.upk` is marked green, and press the knob. The scope asks `Please press F3 to update or press F5 to cancel`.
5. Press **F3** (**Start update**) and wait. The scope shows the steps and restarts by itself. Do not switch it off before its normal screen is back.
6. Take the stick out. Its file `dsomod_adapters_install.log` says how it went.

| In `dsomod_adapters_install.log` | What to do |
|---|---|
| `FAILED: install dso3kb_dsomod_0.19.0.upk (or a newer one) first, then this package` | The main package is older or missing. Nothing was changed. Install the main package, then this one again |
| `FAILED: not enough room on the flash to unpack the package`, with the free KB | Nothing was changed. Delete screenshots, waveforms and recordings that you saved on the scope, and install it again |
| `NOTE: this kernel has no network - install the dsomod network kernel package` | The drivers are there, but the scope still runs Hantek's kernel. Install `dso3kb_dsomod_kernel_net.upk`, after reading the [warnings](#-warnings-and-risks-read-this-first) |
| `NOTE: these drivers are for the network kernel; the firewall kernel cannot use them` | You run the firewall kernel that you built yourself. It has drivers of its own |

What you see while a package is unpacked, and the updater's own errors (`Error code is -3`, `-5`): [How to install a package](#how-to-install-a-package).

**You install it once.** It stays when you update the main package. When a later release has a newer one, install that over it. `dso3kb_dsomod_uninstall.upk` removes it together with dsomod.

### Use a WiFi adapter

1. The scope must know your WiFi. If it was in it before, with another adapter, there is nothing to do. If not, make a `dsomod_wifi.txt` with the name and the password: [step 5 of the installation](#first-installation).
2. Plug the adapter into the front port. For a WiFi 6 stick, take any other WiFi adapter out first.
3. Wait 10 to 20 seconds.
4. Press **Utility → System**, then **F4** (**Net Info**). It says `WiFi`, the name of your network and the address of the web page, such as `http://192.168.1.20/`.

Some adapters first show up as a CD with a Windows driver on it. The scope ejects that CD, and the adapter comes back as a network adapter a few seconds later.

### Use a cable

1. Plug the USB Ethernet adapter into the front port and the cable into your router.
2. The first time only: **Utility → System**, then **F2** (**Network**) until it says **On**. The first press may only select it; then press again. The message is `Network on: for a cable or a phone (WiFi: dsomod_wifi.txt)`.
3. Wait 10 seconds and press **F4** (**Net Info**). It says `Wired` and the address.
4. Open the address in a browser. If you never chose a password, the page asks for one now.

### Use an Android phone

This needs the main package only.

1. The first time only: **Utility → System**, then **F2** (**Network**) until it says **On**.
2. Connect the phone to the front port with a cable that carries data, not only power. A phone charges from the port, and how much current the port can give is not known: a USB hub with its own power supply is better.
3. On the phone: **Settings → Network & internet → Hotspot & tethering → USB tethering**. On Samsung phones: **Settings → Connections → Mobile Hotspot and Tethering → USB tethering**. The switch works only while the cable is in, and goes off when you pull it.
4. Wait 10 seconds and press **F4** (**Net Info**). It says `Wired` and the address that the phone gave.

### Use an iPhone or iPad

This needs the driver package.

1. The first time only: **Utility → System**, then **F2** (**Network**) until it says **On**.
2. On the iPhone: **Settings → Personal Hotspot → Allow Others to Join**, on. If there is no Personal Hotspot, your mobile plan does not have it.
3. **Unlock** the iPhone and connect it to the front port, best through a USB hub with its own power supply.
4. The very first time the scope says `iPhone: making the keys for the pairing (once), please wait`. In the emulator that took about 25 seconds.
5. The scope says `iPhone: unlock it and tap Trust on its screen`. Tap **Trust** on the iPhone and enter its code.
6. The scope says `iPhone: paired`. Wait 10 seconds and press **F4** (**Net Info**): `Wired` and an address.

The next time only steps 2 and 3 are needed.

### If it does not work

| The scope says | What to do |
|---|---|
| `USB adapter … needs one more package: dso3kb_dsomod_adapters.upk` | [Install the driver package](#install-the-driver-package), then plug the adapter in again |
| `USB adapter … does not work beside the other WiFi adapter: take that one out` | A WiFi 6 stick and another WiFi adapter are plugged in. Take out the one you do not want and wait half a minute |
| `An iPhone needs one more package: dso3kb_dsomod_adapters.upk` | [Install the driver package](#install-the-driver-package) |
| `iPhone: unlock it, unplug it and plug it in again` | It was locked. Unlock it first, then plug it in |
| `iPhone: not paired. Unplug it, plug it in and tap Trust` | "Don't Trust" was tapped, or nothing |
| `iPhone: turn on Settings > Personal Hotspot > Allow Others to Join` | The iPhone trusts the scope, but its hotspot is off |
| Net Info: `No network adapter plugged in` | The scope sees no adapter that it can use. Look its ID up in [the list](docs/ADAPTER_IDS.md). With an Android phone, USB tethering is off |
| Net Info: `Network is off`, or `No network settings: …` | Cable and phone: **Utility → System → Network → On**. WiFi: the file `dsomod_wifi.txt` |
| Net Info: `No TCP/IP in this kernel: install the network kernel` | Install `dso3kb_dsomod_kernel_net.upk`, after reading the [warnings](#-warnings-and-risks-read-this-first) |
| Net Info: `Wired`, but no address | The cable has no connection, or the router gave no address |

**What does not work, whatever you install**

- **Networks that allow WPA3 only.** The scope's WiFi program is from 2016 and does not know WPA3. Set the router to "WPA2/WPA3", or use its guest network.
- **The 6 GHz band** of WiFi 6E sticks. They work at 2.4 and 5 GHz.
- **More speed.** The scope's processor and USB port are the limit, not the adapter. What a WiFi 5 or WiFi 6 stick gives you is the 5 GHz band.

### Tell how it went

Nobody here owns these adapters, so every report helps, good or bad.

1. Plug the adapter in and wait 20 seconds. If you have no hub, take it out again: the scope remembers it until it is switched off.
2. Plug a USB stick in. Press **Utility → System**, go to the last page (page 5) with the page button, and press **Adapter Report** (**F1**).
3. The scope says `Adapter report saved: dsomod_adapters.txt`. If it says `Adapter report: no USB stick`, wait a moment and press again.
4. Open an [issue](https://github.com/smhgzll/hantek_dso2000_custom_firmware/issues), write what works and what does not, and attach the file. Serial numbers, MAC addresses and the names of WiFi networks are taken out of it; look through it all the same before you send it.

More about it: [adapters and phones in detail](docs/guides/network-adapters.md) · [every USB ID](docs/ADAPTER_IDS.md) · [where the drivers come from, and their licences](workspace/custom_fw/kernel/netdrv/README.md).

## First steps

- **See what is there:** press **Utility** and open **Apps**. **Return** takes you back; the page button under the menu shows the second page.
- **Set the time zone:** **Utility → System → Zone East** (Europe, Africa, Asia) or **Zone West** (the Americas). With a network the clock then sets itself.
- **See how the scope is:** **Utility → System → Flash Health**, **Cal Info** and, on the last page, **Hook Report**, which says in one line whether all of dsomod works with your scope's firmware.
- **Change the look:** **Display → Theme**; `Stock` is Hantek's own.
- **More pictures a second:** **Display → Refresh → Stock** (page 3 of the Display menu). `Smooth`, the default, leaves the menus and the web page some time.
- **The settings of dsomod:** hold the **MENU** key for 3 seconds. The [dsomod menu](docs/FEATURES.md#dsomod-menu-on-the-scope) opens; **MENU** closes it again.
- **Something is wrong?** If Hantek's program hangs, the watchdog starts it again within about a minute. To start the scope once without dsomod, switch it on with a USB stick that has an empty file named `dsomod_safe` on it ([more ways](docs/RECOVERY.md#safe-mode-and-the-boot-menu)).

## The instruments, one by one

Short instructions to get you going. The guides have every step, every key and what to do about each message.

### Radio receiver (SDR)

<a name="sdr-step-by-step"></a>

You need one or two metres of wire, and for the sound the scope's [web page](#network-and-web-page).

1. Put the bare end of the wire into the middle contact of the **CH1** socket. Hang it near a window.
2. **Utility → Apps**, second page, **SDR**. The scope looks for stations and goes to the strongest one. After a few pieces of sound the station's name appears.
3. Open the scope's web page, click **SDR**, then **Play**. On a DSO2D model you can also connect headphones or an amplifier to **GEN OUT**: page 2, **F2** (**Gen Sound**) until `0.2 Vpp` is marked ([how to connect them](docs/guides/sdr.md#without-a-pc-headphones-at-gen-out)).
4. For another station press **Auto** (the strongest) or turn the **trigger level** knob (the next one). **F1** changes the band.
5. For sound without a break: page 3, **F1** (**Pieces**) until **Gapless** is marked. The sound goes on after about two seconds, on FM radio after up to twelve.

Digital radio (DAB+) has a screen of its own: [Apps → DAB](docs/DAB.md) lists the stations, and the web page plays those whose block is clean at the lower rate the sound needs. There is nothing above 250 MHz. A weak station has noise.
![The scope's RTL-SDR screen: FM radio, 21 dB over the noise, Gapless, no gaps so far; a mouse pointer on the screen](gallery/dso2d15-rtl-sdr.jpeg)

![A 7-port USB hub on the bench with the WiFi adapter, the receiver of a wireless keyboard and the RTL-SDR stick; the scope above it plays FM radio](gallery/dso2d15-usb-hub.jpeg)

*FM radio with an RTL-SDR stick on the real scope, and the hub at its front port: WiFi adapter, the receiver of a wireless keyboard, stick. The sound comes out of GEN OUT into the speaker. The station's name and frequency are blurred.*

With an **RTL-SDR stick** at the front USB port, [Apps → RTL-SDR](docs/RTLSDR.md#the-first-station) is the same receiver from 24 to 1766 MHz (FM radio runs on a real scope, the other bands were only tried in the emulator). The stick takes the WiFi adapter's place, or both go [into a hub with its own power supply](docs/RTLSDR.md#plug-it-in). Close the web page's tab **Scope** while you listen: its live picture takes processor time that the radio needs.
The scope's own display disturbs an antenna ([below](#the-display-disturbs-antennas)).
**[The whole guide](docs/guides/sdr.md)** · [how it works, and why there are gaps](docs/SDR.md)

### The display disturbs antennas

The scope's display sends out noise that a wire at the input picks up. Measured on a real DSO2D15:

| | Usual picture | Display off |
|---|---|---|
| Digital radio (DAB+) | 4.2 dB, the sound breaks up | 8.1 dB, clean |
| The same with only the station's name on the screen, as it is while a station plays | 7.7 dB, clean | 8.1 dB |
| FM radio, average of 58 stations | | 1.2 dB better |
| Noise of an input with nothing connected | 1.13 codes | 1.12 codes: no difference |

So ordinary measurements are not affected, radio is. To switch the display off on any screen:

1. On the web page press **Display: on** at the top. It turns red and says **Display: off**; the page goes on showing the scope's picture.
2. Or at the scope hold the **Display** key for two seconds and let go, or choose **Utility → System → Display Off**.
3. Any key at the scope switches it on again, and does nothing else that time. The keys on the web page leave it off. After a restart of the scope the display is always on.

**[Where the noise comes from, all the numbers, how to compare it yourself, and what a filter could gain](docs/DISPLAY_OFF.md#what-the-display-disturbs)**

### USB microscope (Camera)

<a name="camera-step-by-step"></a>

| | |
|---|---|
| ![A USB microscope over a small board; the scope above it shows the chip with its print](gallery/dso2d15-camera.jpeg) | ![The same microscope from another side, the chip fills the scope's screen](gallery/dso2d15-camera-microscope.jpeg) |
| The chip under the microscope, live on a real DSO2D15. Its print, `Si4732`, can be read from across the bench | The WiFi adapter lies on the mat meanwhile: the camera needs its port |

You need a USB microscope or webcam that works on a PC without a driver of its own, and the [network kernel](#packages).

1. **Utility → Apps**, third page, **Camera**.
2. Take the WiFi adapter out of the front port and plug the camera in. After two or three seconds the picture appears. Leave it alone for ten seconds the first time: the scope finds the best speed for your camera.
3. Turn the camera's focus ring slowly until the picture is sharp.
4. **F1** freezes the picture, **F2** or the **time base** knob zooms, **F3** and **V0** set the brightness, **F4** saves, **F5** closes.

The scope's USB chip does not manage the camera and the WiFi adapter at the same time, not even on a hub.
**[The whole guide](docs/guides/camera.md)** · [which cameras, and how it works](docs/CAMERA.md)

### Composite video (Video in)

<a name="video-in-step-by-step"></a>

The scope shows the picture of a composite video output: the yellow socket of a home computer, a console, a camera or a recorder. It finds PAL, NTSC, SECAM or black and white by itself, and says how many lines the picture has and how high its syncs are.

> [!NOTE]
> On a real scope it has shown the test pictures of a video generator, NTSC, SECAM and PAL M; no real computer, console or camera yet. It drew 7.5 fields a second in SECAM, 12 in PAL M and 13 to 15 in black and white, so movement is not smooth. 0.18.0 was about three times slower.

![The TV screen with Video in: colour bars, grey steps and fine stripes; the top line says NTSC, 262 lines, 59.92 Hz, 15.70 kHz](gallery/scope-composite-video.png)

*A made-up NTSC test picture, played from a recording in the emulator. The colours on the fine stripes are normal for composite video. The fields a second are the emulator's, not a scope's.*

**Connect it:**

1. Join the video output to **CH1**: an RCA cable with an RCA to BNC adapter, or a probe on the signal with its clip on the device's ground.
2. If you have them, put a BNC T-piece and a **75 Ω terminator** at CH1. A video output expects 75 Ω; without them the signal is twice as high. The picture comes either way. When a monitor stays connected to the same cable, it has the 75 Ω already.
3. Set the channel's **Probe** to `1X` for a cable, or to what the switch on your probe says. The voltages are wrong otherwise, the picture is not.

**Never clip the probe's ground to the chassis of an old television set or monitor:** it can be connected straight to the mains. The aerial socket of a home computer is not a video output; take the signal before the modulator.

**Show the picture:**

1. Switch the device on.
2. **Utility → Apps**, second page, **TV**. `Starting…` stands on the screen for a moment.
3. Press **F1** (**Source**). A list opens; turn **V0** to **Video in**, or press **F1** once more. The top line now begins with `Video CH1`.
4. Wait up to six seconds while the scope looks for the right V/div. Then the picture appears, and the top line says something like `PAL · 312 lines · 50.08 Hz · 15.63 kHz · 9 fields/s · sync 0.30 V`.
5. **Run/Stop** holds the picture and lets it go again. The page button leads to the other keys. To leave, press **F2** (**Close**) on page 3; the scope is as it was before.

| Page | F1 | F2 | F3 | F4 | F5 |
|---|---|---|---|---|---|
| 1 | **Source**: Antenna, Video in | **System**: Auto, PAL, NTSC, SECAM, B/W | **Mode**: Fast (whole fields), Sharp (finer detail, for pictures that stand still) | **Input**: CH1, CH2 | **Range**: Auto, or a V/div |
| 2 | **Tint**: turns the colours, for NTSC | **Brightness** | **Contrast** | **Saturation** | |
| 3 | **Hold** | **Close** | | | |

| The top line says | What to do |
|---|---|
| `No signal at CH1` | check the cable and the device's switch; **F4** chooses the other channel |
| `… looking for the picture's syncs`, and it stays | there is a signal, but not a video picture: is it the sound, the aerial socket, or RGB without a sync? If the signal jumps, set **Range** by hand |
| `… looking for the vertical sync`, and it stays, or `no vertical sync` | the lines are there, the pulses between the pictures are missing. The picture may roll. On a board: the vertical sync does not reach the output |
| `sync 0.60 V: 75 Ω missing?` | put the 75 Ω terminator at the scope. Only a hint, the picture is right |
| `B/W`, though the device sends colour | set **System** by hand. When that does not help, the colour part of the device does not work |
| `The stream stopped: …` or `No stream: …` | close the TV and open it again; [all messages](docs/TV.md#messages) |

**For repairs:** the sync should be about 0.3 V. The web page's **TV** tab has more numbers: the brightest part (0.7 V for full white), the colour burst (0.3 V) and the colour carrier's frequency, for example to turn a crystal's trimmer. [What each number should be](docs/VIDEO_IN.md#what-the-numbers-say).

Did you try it? Please [tell how it went](https://github.com/smhgzll/hantek_dso2000_custom_firmware/issues), with a photo and the text of the top line.
**[The whole document](docs/VIDEO_IN.md)**: Fast and Sharp, the commands, recordings, how it works · [the same screen with an antenna](docs/TV.md)

### Spectrum analyzer

<a name="spectrum-zoom-and-harmonics-step-by-step"></a>

![The spectrum around 75 MHz, one MHz wide, with a mouse pointer on the scope's screen](gallery/dso2d15-spectrum-zoom-mouse.jpeg)

*The same analyzer one MHz wide, on the third harmonic of a 25 MHz signal. In the USB port is the receiver of a wireless mouse; its pointer is beside the peak.*

1. Connect the signal to CH1. **Utility → Apps → Spectrum**; set **Screen** to `Spectrum` if it is off.
2. Press **Auto**: the signal goes to the middle. Press it again: the signal and all its harmonics.
3. Turn the **time base** knob to zoom in. The picture is rough at first and gets finer by itself.
4. The **horizontal position** knob goes to another place; **Auto** comes back.

**[The whole guide](docs/guides/spectrum.md)** · [all screens and settings](docs/SPECTRUM_ARCHITECTURE.md) · [what it cannot do](docs/SPECTRUM_KNOWN_LIMITATIONS.md)

### LCR meter

<a name="lcr-meter-and-voltmeter-step-by-step"></a>

| | |
|---|---|
| ![The LCR meter on a real scope shows 102.6 nF with an error of at most 1.9 percent](gallery/dso2d15-lcr-100nf.jpeg) | ![The clips on a resistor and a green capacitor](gallery/dso2d15-lcr-wiring.jpeg) |
| A 100 nF capacitor: 102.6 nF, at most 1.9 % off. A handheld meter showed about 102 nF | The whole circuit: clips, one 1 kΩ resistor and the capacitor |

D models only. You need three cables with clips (10X probes work for CH1 and CH2) and one **1 kΩ** metal film resistor.

```text
Gen Out ──┬──[ 1 kΩ ]──┬── lead   (part comes here)   lead ── GND
         CH1          CH2
```

> The LCR meter **switches Gen Out on**. Take Gen Out off any circuit that must not get a signal, and discharge capacitors before you connect them.

1. Build the circuit. **Utility → Apps → LCR Meter**. With 10X probes: **PAGE**, then **Probes** `10X`, and the switch on the probes too.
2. The first time: **PAGE** until **Calibrate** is there, and go through its lines (about five minutes; [every step](docs/guides/lcr-meter.md#calibrate-once-about-five-minutes)).
3. Put the part between the two leads and read the large figure. At the upper right stands how far off it can be.
4. An orange line tells you when another **Frequency** or **Resistor** gives a closer reading. For small coils that is `100 kHz` or `1 MHz`.

**[The whole guide](docs/guides/lcr-meter.md)**, with a table of the right frequency for each kind of part · [accuracy and how it works](docs/METER.md)

### Impedance graph, part tester and voltmeter

<a name="impedance-graph-and-part-tester-step-by-step"></a>

The first two use the LCR meter's circuit and calibration. They switch Gen Out on too.

- **Utility → Apps → Impedance:** put the part in and wait about a minute. **V0** moves the cursor along the curve, a push goes to the next resonance, the **time base** knob zooms.
- **Utility → Apps → Part Tester:** put the part in, any way round. The scope says what it is: `Capacitor 102.6 nF, ESR at 100 kHz 400 mΩ`, `Silicon diode, Vf at 1.0 mA 661 mV`. For transistors press **Test** and follow the screen.
  **[Guide for both](docs/guides/impedance-and-part-tester.md)**
- **Utility → Apps → Voltmeter:** DC, AC or DC+AC of both channels. Never measure mains voltage with a cable or a 1X probe. **[Guide](docs/guides/lcr-meter.md#voltmeter)**

### Logic analyzer

<a name="kingst-la1010-step-by-step"></a><a name="a-long-capture-on-the-logic-analyzer-step-by-step"></a>

A USB logic analyzer in the front port gives the scope 8 digital channels. Three kinds work: the cheap ones with a Cypress FX2 chip ("Saleae Logic" clones, 24 MHz), the Kingst LA1010 (experimental), and, since 0.20.0, the Sipeed SLogic8 U2 (experimental).

> **Look up what voltage your analyzer takes before you connect it.** The SLogic8 U2 takes 3.6 V at most, so a 5 V circuit can destroy it.

1. Plug it in, its **GND** first onto the ground of your circuit. **Utility → Apps → Logic Analyzer**.
2. Turn **V0** to a line on the left and the **horizontal position** knob to change it: **Rate**, **Buffer**, **Trigger**, **Decode** (UART, I2C, SPI).
3. **RUN/STOP** captures. The **time base** knob zooms; **F1** to **F5** go through the capture.
4. **Save to USB** writes a file for [PulseView](https://sigrok.org/wiki/PulseView).

**Which rate?** At least 4 to 5 times your fastest signal, better 10 times; with less, pulses go missing. And as slow as this allows, because the scope must read every sample as it comes. What works on a real DSO2D15 with 0.20.0, reported by one user:

| Analyzer | Buffer 1M | The largest buffer (33M samples) |
|---|---|---|
| Sipeed SLogic8 U2 | 2 MHz | 1 MHz (2 MHz about every second time) |
| Cypress FX2 | 2 MHz | 250 kHz |

**Let the scope find your rate** (since 0.21.0, tried in the emulator only):

1. Save the capture on the screen if you still need it (**Save to USB**): the test overwrites it.
2. Set **Buffer** to the length you want to use. The test counts for this length only; a longer buffer may need a lower rate.
3. Turn **V0** to **Speed Test** and press **V0**. The scope tries one rate after the other, 20 seconds each at most, and shows `Speed test: …` with the seconds left. **MENU** cancels.
4. It sets **Rate** to the highest one that lost nothing. Now capture with **RUN/STOP**.
5. Samples still go missing now and then? Set **If too slow** to `try 3 times`: the scope then captures again by itself. This works without a trigger only.

| Message | What to do |
|---|---|
| `Rate is now 1 MHz: nothing lost in …` (with your rate) | Done. With `It was close: one lower is safer` behind it, set **Rate** one step lower |
| `Speed Test needs a logic analyzer on the front USB port` | Plug the analyzer in. If it is in already, take it out and put it in again |
| `Speed test: samples were lost at every rate. Try a smaller Buffer, and the analyzer without a hub` | Set a smaller **Buffer**, plug the analyzer straight into the scope, and start the test again |
| `The scope was busy too long: a smaller Buffer or a lower Rate helps` | Set a smaller **Buffer** first, then a lower **Rate** |
| `USB is too slow for this Rate: Speed Test finds one that works` | Start **Speed Test** |

[What else helps, and the settings to try](docs/LOGIC_ANALYZER.md#when-samples-go-missing).

**[Setting up a Kingst LA1010](docs/guides/kingst-la1010.md)** · **[Setting up a Sipeed SLogic8 U2](docs/guides/slogic8-u2.md)** · **[A long capture, step by step](docs/guides/logic-analyzer-long-capture.md)** · [everything about it](docs/LOGIC_ANALYZER.md)

### The oscilloscope itself

![A 10 MHz square wave, smoothed, with the note CH1 Low-pass 3: up to 29 MHz](gallery/dso2d15-lowpass-10mhz.jpeg)

*A 10 MHz square wave with **CH1 → Smooth → Low-pass**. The note at the lower left says what bandwidth is left, so that nobody takes it for the bare signal.*

| Where | What |
|---|---|
| **CH1**, **CH2 → Smooth, Level, Spikes** | takes noise and spikes out of the trace ([SMOOTHING.md](docs/SMOOTHING.md)) |
| **Measure** | FREQ, PERIOD and the other times are right for fast signals too; Hantek's software alone is up to 26 % off. A note says when the sample rate is too slow to show the real wave ([MEASUREMENTS.md](docs/MEASUREMENTS.md)) |
| **Trigger → Sensitivity, On V/div, Auto Level, Align** | a trace that stands still: past the noise, after a V/div change, and with two signals at once ([TRIGGER.md](docs/TRIGGER.md)) |
| **Display → Theme, Wave Look, Grid Style, Refresh** | the look, and how many pictures a second ([THEME_SPECIFICATION.md](docs/THEME_SPECIFICATION.md)) |
| **Wave Gen → Bode Plot, Arb Shape** | a circuit's gain and phase; arbitrary waveforms (D models) |
| **Math → Harmonics**, **Measure → Logger**, **Save/Recall → Quick Save** | THD; the measurements to a CSV file; the whole record to the stick |

What each of them does and more: **[all features](docs/FEATURES.md)**. Which faults of Hantek's software are repaired: **[FIXES.md](docs/FIXES.md)**.

### Mouse, keyboard and terminal

<a name="the-mouse-step-by-step"></a>

Plug a **mouse** into the front port and move it: a white arrow appears. The left button presses what is under it, the wheel changes values and zooms, the right button is the **MENU** key ([guide](docs/guides/mouse.md)).
A **keyboard** works the front panel: F1 to F5 are the side keys, letters open the menus, arrows turn the knobs ([USB_INPUT.md](docs/USB_INPUT.md)).
**Ctrl+Alt+T** opens a root shell on the scope's screen; it is also in the dsomod menu and on the web page ([TERMINAL.md](docs/TERMINAL.md)).

## Network and web page

With the [network kernel](#packages) and a USB WiFi adapter the scope is in your browser: `http://<ip>/`, user `admin`.

| | |
|---|---|
| ![The web page with the front panel of the scope](gallery/web-front-panel.png) | ![The web page with spectrum and waterfall](gallery/web-spectrum.png) |
| **Scope**: the front panel with keys and knobs that work, and the live screen | **Spectrum**: the scope's spectrum analyzer with a waterfall |

- **Tabs:** Scope, Analyzer (the record with cursors, FFT and a report), Spectrum, SDR, DAB, TV, Camera, Logic, Logger, Arb (D models), SCPI, Terminal, Colors, Info.
- **WiFi adapter:** only the TP-Link **TL-WN722N v1** (Atheros AR9271) has been used on a real scope. The main package also has drivers for some Ralink, Realtek and MediaTek chips and for common USB Ethernet adapters.
- **Many more adapters, and phones:** with [the driver package](#the-driver-package-more-adapters-and-iphones) also newer WiFi sticks, WiFi 5 and 6, fast Ethernet adapters and iPhones; Android phones need the main package only. All of this was checked in the emulator, without the adapters and phones. [Is my adapter in the list?](docs/ADAPTER_IDS.md)
- **Without a router** the scope can be its own access point (`MODE=ap`).
- **For programs:** SCPI on TCP port 5025, a [web API](docs/WEB_API.md) and a [Python module](workspace/sdk/python/README.md).

More: [the network in detail](docs/FEATURES.md#network-needs-the-network-kernel).

## Gallery

| | |
|---|---|
| ![A workbench with the scope on top of the drawers, the LCR meter on its screen](gallery/dso2d15-lcr-bench.jpeg) | ![Nine pictures of the same waveforms, one for each theme](gallery/scope-themes.png) |
| The owner's bench, with the LCR meter at work | Themes (emulator) |
| ![The bench by day: the scope plays FM radio, in front of it the hub with a WiFi adapter and the RTL-SDR stick, a speaker and a keyboard](gallery/dso2d15-rtl-sdr-bench.jpeg) | ![The bench in the evening, the RTL-SDR screen in a red theme](gallery/dso2d15-rtl-sdr-evening.jpeg) |
| FM radio with an RTL-SDR stick, a USB hub, and a speaker at GEN OUT | The same in the evening, in another theme |
| ![The Logic Analyzer screen with eight channels, UART decoded](gallery/scope-logic-analyzer.png) | ![The part of the web page that shows a record, its values and its FFT](gallery/web-analyzer.png) |
| Logic analyzer, UART decoded (emulator) | The web page's Analyzer: the record, its values and its FFT |

**The five [screen savers](docs/SCREENSAVER.md)** (emulator)

| | |
|---|---|
| ![Flip Clock: metal flaps show 13:26, below them the date, 13 degrees and the seconds](gallery/scope-saver-flip.png) | ![Metal Dial: a dial in brushed blue metal with three hands, the date and the weather beside it](gallery/scope-saver-dial.png) |
| Flip Clock | Metal Dial |
| ![Weather: a large clock in front of a cloudy sky, below it the forecast for five days](gallery/scope-saver-weather.png) | ![Winter: a snowy night with a snowman, a decorated tree and a house, the clock and the days until the new year](gallery/scope-saver-winter.png) |
| Weather | Winter |
| ![Scope Clock: a clock and a Lissajous figure drawn in green like on an old scope](gallery/scope-saver-scope.png) | |
| Scope Clock | |

**[All pictures](docs/GALLERY.md)**: photos of the real scope, and every screen.

## Backups

<a name="full-backup"></a>

A backup is one package, `dso3kb_dsomod_backup.upk`, or **dsomod menu → Tools → Full system backup** later. It changes nothing on the scope.

- Look at the end of it: if it says `the backup is NOT complete`, make it again.
- Copy the folder to your PC and check it there: `md5sum -c MD5SUMS`; every line must end in `OK`. The file `eeprom.bin` must be there: model, serial number and calibration, which you cannot get anywhere else.
- Keep two copies, and keep them private.
- Make a new one before you install a kernel or a new version, and after a self-calibration.

What each file is for, and how to put it back: **[Backups, uninstall and recovery](docs/guides/backup-and-recovery.md)**, [RESTORE.md](docs/RESTORE.md).

## Uninstall and recovery

| You want | Do this |
|---|---|
| to see whether a problem comes from dsomod | Switch the scope on with a stick that has an empty file `dsomod_safe` on it: it starts once without dsomod |
| to remove dsomod | Install `dso3kb_dsomod_uninstall.upk`. The official firmware and the kernel stay |
| the original kernel back | Install `dso3kb_dsomod_kernel_stock.upk`. It uses the copy that your scope saved |
| settings or the calibration back | `dso3kb_dsomod_restore.upk` with your backup ([RESTORE.md](docs/RESTORE.md)) |
| out of a hang at the boot logo or after a change of settings | Put an empty file `dsomod_menu` on a stick, plug it in, then dsomod menu → Tools → Reset scope UI settings |
| out of a freeze after overclocking | Switch the scope off and on. If it freezes again, put an empty file `DISABLE_OC` on the stick |
| to start a scope that no longer boots after a kernel package | [FEL recovery](docs/kernel.md#if-the-scope-does-not-boot); mind the [warning](#-warnings-and-risks-read-this-first) about newer scopes |

All ways back: [docs/RECOVERY.md](docs/RECOVERY.md). Known problems: [docs/KNOWN_ISSUES.md](docs/KNOWN_ISSUES.md).

## Overclocking: safe limits

| | Stock | Safe limit | Risky |
|---|---|---|---|
| **CPU** | 408 MHz | **648 MHz** | 672–720 MHz: often freezes |
| **RAM** (DDR PLL) | 312 MHz | **stock**; at most 336 MHz | 360 MHz and up: crashes, mostly from a cold start |

The gain is small: menus and the screen get faster, the sampling does not. The limits come from community reports and are no promise for your chip. The menu tests a setting first and goes back to stock when a start fails.
**Read [OVERCLOCKING.md](docs/OVERCLOCKING.md) before you try it.**

## What is inside the scope

One large chip has its marking ground off, the other is called `LEMONTREE 2090`. From Hantek's own files, owners' photos and the decoded design of the FPGA we worked out what they are: a Gowin GW2AR-18 FPGA, and most likely a Mxtronics MXT2002 as the ADC.
[What is inside the scope](docs/HARDWARE.md) has the list of chips, how sure each one is, and where to read on.

## Building from source

Everything for the scope is compiled inside a container, so a Linux PC needs only podman, `make`, `gpg`, `python3`, `tar`, `gzip` and `file`. Three things are not in this repository, because they belong to Hantek or to your own scope: the official firmware, Hantek's kernel source, and your scope's kernel.

```sh
git clone -b slop_firmware https://github.com/smhgzll/hantek_dso2000_custom_firmware.git dsomod
cd dsomod/workspace        # now add the three files: see BUILDING.md, step 3
tools/extract_all.sh       # unpack the official firmware
cd custom_fw
make kernel                # the network kernel and its drivers (once)
make                       # dsomod and its packages
make kernel-upk            # the two kernel packages
make release               # checksums
ls -l out/
```

**[BUILDING.md](docs/BUILDING.md)** has every step with its error messages, the checks that run on the PC, how to try a package in the [emulator](docs/emulator.md) before you flash it, and what is where in the repository.

## Documentation

| For | Read |
|---|---|
| using it | the guides: [radio](docs/guides/sdr.md), [camera](docs/guides/camera.md), [spectrum](docs/guides/spectrum.md), [LCR meter and voltmeter](docs/guides/lcr-meter.md), [impedance and part tester](docs/guides/impedance-and-part-tester.md), [long logic captures](docs/guides/logic-analyzer-long-capture.md), [Kingst LA1010](docs/guides/kingst-la1010.md), [mouse](docs/guides/mouse.md), [composite video](docs/VIDEO_IN.md), [backup and recovery](docs/guides/backup-and-recovery.md) |
| an overview | [all features](docs/FEATURES.md), [what was new in each version](docs/WHATS_NEW.md), [gallery](docs/GALLERY.md), [what is fixed in Hantek's software](docs/FIXES.md), [known problems](docs/KNOWN_ISSUES.md), [what works where](docs/IMPLEMENTATION_STATUS.md) |
| a first run on your scope | [the hardware test plan](docs/HARDWARE_TEST_PLAN.md), safest first, and what to report |
| changing it | [building](docs/BUILDING.md), [the emulator](docs/emulator.md), [mods and packages](docs/mods-and-packages.md), [the kernel](docs/kernel.md), [plugins](docs/PLUGINS.md), [Hantek's update files](docs/upk-format.md) |
| everything | [the list of all documents](docs/README.md), [CHANGELOG](CHANGELOG.md) |

## Credits

- **DavidAlfa** and the EEVblog
  [Hacking the DSO2x1x](https://www.eevblog.com/forum/testgear/hacking-the-dso2x1x/)
  community: the USB console, bmp2png, date and factory-reset mods, the overclock
  procedure, and the firmware collection. The published change lists of DavidAlfa's own firmware are behind
  much of 0.22.0 ([which points](#from-davidalfas-findings); findings and ideas only, no code).
- **Hantek's GPL source release**: Linux 5.2.0-licheepi-nano, the base of the network
  kernel.
- **sigrok**: the fx2lafw firmware for the logic analyzers (GPL-2.0-or-later; the source is
  in `workspace/custom_fw/firmware/fx2lafw/`), and libsigrok's fx2lafw driver as the
  reference for the analyzer's commands. libsigrok's kingst-la2016 driver is the reference for the
  Kingst LA1010's protocol (facts only, no code); sigrok-util's script can take Kingst's files out of KingstVIS.
- **Sipeed**: its description of the SLogic protocol ([SLogic](https://github.com/sipeed/SLogic)) is the reference for the
  SLogic8 U2's driver (facts only, no code).
- **Linux's media drivers** (uvcvideo, videodev, videobuf2; GPL-2.0): the driver of the USB cameras, built from
  the network kernel's own source ([docs/CAMERA.md](docs/CAMERA.md#licence)).
- **Other upstream projects:** QEMU, Linux, linux-firmware (the open ath9k_htc firmware
  and the Ralink RT2870 firmware), wireless-regdb, and the Terminus font used by the menu.
- **FAAD2** (GPL-2.0-or-later): the web page's decoder for DAB+ sound, unmodified in `workspace/custom_fw/src/faad2/`.
  Code from FAAD2 is copyright (c) Nero AG, www.nero.com
- **rtl-sdr** (osmocom; Mauro Carvalho Chehab, Steve Markgraf and others; GPL-2.0-or-later): the tuner driver for RTL-SDR sticks, unmodified in
  `workspace/custom_fw/src/rtlsdr/`, and the model for the rest of the stick's driver ([docs/RTLSDR.md](docs/RTLSDR.md#licence)).
- **Drivers for more network adapters:** r92su (Christian Lamparter and others), rtl8xxxu (Jes Sorensen and others),
  rtw88 (Realtek, Bitterblue Smith, Hans Ulli Kroll, Fiona Klute and others; the version for older kernels kept by Larry Finger), r8152 (Realtek), mt76 (Lorenzo Bianconi, Felix Fietkau and others), the backports project of the Linux kernel (the newer WiFi stack for WiFi 6 sticks),
  ipheth (Diego Giagio and others); origins, versions and licences in
  [kernel/netdrv/README.md](workspace/custom_fw/kernel/netdrv/README.md). Firmware files from linux-firmware.
- **libimobiledevice.org** (usbmuxd, libimobiledevice, libusbmuxd, libplist, libimobiledevice-glue), **libusb** and **Mbed TLS**:
  the pairing with an iPhone ([src/iphone/README.md](workspace/custom_fw/src/iphone/README.md)).
- **BearSSL** (Thomas Pornin, MIT): TLS for the optional HTTPS, unmodified in
  `workspace/custom_fw/src/bearssl/`.
- **Inter** and **JetBrains Mono** fonts (SIL OFL 1.1) for the graphics engine and the screen savers
  ([docs/FONTS.md](docs/FONTS.md)).
- **[Open-Meteo.com](https://open-meteo.com/)** (data under CC BY 4.0): the weather of the screen savers
  ([docs/SCREENSAVER.md](docs/SCREENSAVER.md#the-weather)).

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
  - BearSSL (MIT; `docs/licenses/BearSSL.txt`);
  - FAAD2 (GPL-2.0-or-later; `workspace/custom_fw/src/faad2/COPYING`).
- **Hantek's firmware, kernels and logos** are not part of this repository and are not
  covered by this licence.
