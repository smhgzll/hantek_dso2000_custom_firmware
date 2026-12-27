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
[New in 0.18.0](#what-is-new-in-0180) · [Installation](#installation) · [First steps](#first-steps) ·
[The instruments, one by one](#the-instruments-one-by-one) · [Network and web page](#network-and-web-page) · [Gallery](#gallery) ·
[Backups](#backups) · [Problems, uninstall](#uninstall-and-recovery) · [Building](#building-from-source) · [All documents](#documentation)

## What you get

| | | More |
|---|---|---|
| **Radio receiver** | FM with station names, AM, side band and Morse code from 5 kHz to 250 MHz, with a piece of wire. You hear it on the web page | [guide](docs/guides/sdr.md) |
| **Radio with an RTL-SDR stick** | the same receiver from 24 to 1766 MHz, FM radio without holes, with such a stick at the front USB port. FM radio runs on a real scope | [document](docs/RTLSDR.md) |
| **Digital radio (DAB+)** | the list of the stations with a piece of wire; the web page plays those that come in clean enough | [document](docs/DAB.md) |
| **Composite video on the screen** | the picture of a home computer, console or camera: PAL, NTSC, SECAM, black and white, with its lines, frequencies and sync level for repairs. It showed a generator's test pictures on a real scope, at a few pictures a second | [below](#composite-video-video-in) |
| **USB microscope** | the picture of a USB camera live on the scope's screen: freeze, zoom, save | [guide](docs/guides/camera.md) |
| **Spectrum analyzer** | shows more the closer you zoom in, numbers the harmonics, waterfall, markers; EMI pre-scan; tracking generator (D models) | [guide](docs/guides/spectrum.md) |
| **LCR meter** (D models) | capacitors, coils and resistors with one 1 kΩ resistor, and how far off each reading can be | [guide](docs/guides/lcr-meter.md) |
| **Impedance graph, part tester** (D models) | a part's impedance from 20 Hz to 10 MHz; names diodes, LEDs, transistors and their pins | [guide](docs/guides/impedance-and-part-tester.md) |
| **Voltmeter** | DC, AC and DC+AC of both channels in large figures | [guide](docs/guides/lcr-meter.md#voltmeter) |
| **Logic analyzer** | 8 digital channels from a cheap USB logic analyzer, with UART, I2C and SPI decoded | [document](docs/LOGIC_ANALYZER.md) |
| **More instruments** | Bode plot, harmonics and THD, a logger to a CSV file, arbitrary waveforms, quick saving of long records | [all features](docs/FEATURES.md) |
| **A better scope** | exact frequency and time measurements, a trigger that holds, smoothing filters, more pictures a second, themes | [what is fixed](docs/FIXES.md) |
| **Network** | with a USB WiFi or Ethernet adapter or a phone's USB cable: the scope in your browser, SCPI, SSH, the clock from the internet | [below](#network-and-web-page), [adapters and phones](docs/guides/network-adapters.md) |
| **Mouse and keyboard** | plug them into the front port; the mouse has a pointer on the scope's screen | [guide](docs/guides/mouse.md) |
| **Screen saver** | a clock with metal flaps, a dial, the weather, a winter's night with snow, when the scope has nothing to do | [document](docs/SCREENSAVER.md) |
| **Service** | full backup and restore, checks of the flash and the calibration, a watchdog, a safe mode | [below](#backups) |

"D models" are the DSO2D10 and DSO2D15, the ones with a signal generator. Most instruments are in one menu, **Utility → Apps**; what concerns the scope itself is in **Utility → System**.

## What has been tried

> [!IMPORTANT]
> **Early stage.** [Version 0.18.0](https://github.com/smhgzll/hantek_dso2000_custom_firmware/releases/tag/v0.18.0) is a pre-release. One person's scope, a DSO2D15 made in 2024, is the only real one it was developed on.
> Everything runs in an emulator of the scope first, and much of it has run only there. Expect bugs, and use it only if you are ready to recover your scope yourself.

| Part | On a real scope (DSO2D15) | In the emulator |
|---|---|---|
| Installing, WiFi (TP-Link TL-WN722N v1), web page, themes, terminal | yes | yes |
| Trigger and measurements | yes, measured with signals from 10 to 300 MHz | yes |
| Radio receiver | FM radio: names, sound, without gaps. Not the other modes | all modes, with made-up stations |
| RTL-SDR stick | FM radio, with one stick. Not the other bands | all bands and modes, with that stick |
| USB hub with its own power supply | one 7-port hub: WiFi (AR9271) and the RTL-SDR stick together, with 0.16.0 | yes |
| [Other WiFi and Ethernet adapters](docs/guides/network-adapters.md) (0.19.0) | **no** | the drivers load; without the adapters themselves |
| [Internet from a phone's USB cable](docs/guides/network-adapters.md#5-an-android-phone) (0.19.0) | **no** | Android's way up to the internet; for the iPhone only the scope's side |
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
| Logic analyzer | Kingst LA1010: one owner reports that it works | FX2 and LA1010 |
| Bode plot, harmonics, logger, arbitrary waveforms, keyboard, Ethernet | no | yes |
| Backup package | yes, every file checked | yes |
| Restore, generator calibration, USB fix, firewall kernel | no | yes |
| Overclocking | no | the menu and its safety net |

The parts of 0.17.0 run on the real scope; they were put there over the network, file by file. What 0.18.0 adds, composite video, ran there after the release, with a video generator. The packages themselves were installed in the emulator only. **Other models** use the same firmware and should work, but nobody has confirmed them.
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

## What is new in 0.18.0

- **[Composite video on the scope's screen](#composite-video-video-in):** the picture of a home computer, a console, a camera or a recorder at CH1 or CH2, in PAL, NTSC, SECAM or black and white. It is a wish of a user who repairs 8-bit computers, so it also says how many lines the picture has and how high its syncs are.
  **It has only seen a generator's test pictures so far (NTSC, SECAM and PAL M), no real computer.** If you have such a machine, please try it and [tell how it went](https://github.com/smhgzll/hantek_dso2000_custom_firmware/issues).
- **The TV screen's keys moved:** **Source** is the first one now, the others follow one place further down.

Nothing else changed since 0.17.0. More about it: [What is new in 0.18.0](docs/WHATS_NEW.md#what-is-new-in-0180-composite-video-on-the-scopes-screen).

| Older version | What it brought |
|---|---|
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

Download them from [release 0.18.0](https://github.com/smhgzll/hantek_dso2000_custom_firmware/releases/tag/v0.18.0), or [build them yourself](#building-from-source).
(0.1.0 on the same page is the small network firmware of the `main` branch.)

| File | What it does |
|---|---|
| `dso3kb_dsomod_backup.upk` | Changes nothing. Writes a full backup to `USB:/dsomod_backup/<serial>_<date>_full/`: flash, files, EEPROM and check sums. Needs 256 MB free and takes a few minutes. |
| `dso3kb_dsomod_0.18.0.upk` | **The main package**, for the first installation and for updates. Installs the official firmware 20250418 and dsomod, then reboots. Files that are already the same are not written; a power cut leaves the old or the new version, never a mix. The log goes to `USB:/dsomod_install.log`. |
| `dso3kb_dsomod_kernel_net.upk` | Optional. The network kernel: WiFi, Ethernet, the web page and the USB camera need it. Read the [warnings](#-warnings-and-risks-read-this-first) first. |
| `dso3kb_dsomod_adapters.upk` | Optional, from 0.19.0 on (not released yet: [build it](#building-from-source)). Drivers for many more WiFi and Ethernet adapters, and for iPhones. [Which adapter needs it](docs/guides/network-adapters.md#1-does-your-adapter-have-a-driver). Install it after the main package; it stays when you update. |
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
| `Updated Failed! Error code is -5` | The updater could not unpack the package, as a rule because there is not enough room in the scope's own memory. Nothing was changed. Switch the scope off and on: dsomod then clears what the updater left behind. 0.18.0 needs at least 18 MB free, like 0.17.0; 0.15.0 needed about 24 MB. How much is free: `df -h /` in the [Terminal](docs/TERMINAL.md) |
| `Updating…` stands still, for example at 11 or 35 %, for more than three minutes | The same: not enough room. Switch the scope off and on. Nothing was changed |
| The scope restarts with the old version, and `dsomod_install.log` on the stick says `FAILED: not enough room on the flash` | The package could be unpacked, but there was not enough room to install it. Nothing was changed. It needs at least 18 MB free |
| The scope does not see any stick until you press Update | That is a known fault of Hantek's software: [the USB fix](docs/COMMUNITY_MODS.md#dsomods-usb-fix-dso3kb_dsomod_usbfixupk-090) |

### First installation

1. **Backup.** Install `dso3kb_dsomod_backup.upk`. The scope shows the progress and reboots when it is done. Copy the folder `dsomod_backup` to your PC and [check the copy](docs/guides/backup-and-recovery.md#check-the-copy). Do not go on until you have a good copy.
2. **Main package.** Install `dso3kb_dsomod_0.18.0.upk`. It takes a few minutes. The log is on the stick afterwards, as `dsomod_install.log`.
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
6. **Connect.** Take the stick out and plug in the WiFi adapter, or a USB Ethernet adapter. With a USB hub that has its own power supply both fit (0.16.0 or later). From 0.19.0 on an Android phone or an iPhone on its USB cable does it too: [adapters and phones, step by step](docs/guides/network-adapters.md). **Utility → System → Net Info** shows the IP address. Then:
   - in a browser: `http://<ip>/`, user `admin`
   - SSH: `ssh admin@<ip>`
   - SCPI: TCP port 5025

### Updating an older dsomod

Install the new main package over the old one. You do not need to uninstall anything.

1. **Overclocking back to stock**, if you use it: dsomod menu → Overclock → Restore stock clocks.
2. **Make a new backup** with the new `dso3kb_dsomod_backup.upk`. Keep the old one too: it holds the state before dsomod.
3. **Install `dso3kb_dsomod_0.18.0.upk`.** Your settings stay: WiFi, passwords, colours, the calibration of the LCR meter, the features you turned on.
4. **Check it.** The [dsomod menu](docs/FEATURES.md#dsomod-menu-on-the-scope) shows the new version at the top right. **Utility → System → Hook Report** should say that none is stock.
5. **Load the web page again** with **F5**, so that your browser takes the new one.

- **The network kernel needs no update.** One exception: if the picture while the scope starts is full of noise, it has the very first network kernel (`uname -v` shows `#6`); the kernel package of this release (`#7`) draws a clean one.
- **From 0.1.0 or 0.2.0:** if you still use `admin`/`admin`, the web page asks for a new password on the next visit, and SSH takes no password until you have set it.
- **From 0.16.0 with a WiFi adapter:** please update. That version can lose the network when much is sent ([the reason](docs/KNOWN_ISSUES.md)).
- **From 0.10.0, 0.12.2 or 0.12.3:** please update. In 0.10.0 USB keyboards and mice do nothing after a normal start; in the other two most of dsomod's menu items do nothing.
- **Tested in the emulator:** 0.17.0 to 0.18.0, and the steps before it since 0.9.0 ([the list](docs/IMPLEMENTATION_STATUS.md#which-version-ran-where)). Not tested: straight from 0.1.0.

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
> **New in 0.18.0.** On a real scope it has shown the test pictures of a video generator, NTSC, SECAM and PAL M; no real computer, console or camera yet. It draws 2 to 5 fields a second in this version, so movement is not smooth. The next version is about three times as fast.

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

A USB logic analyzer in the front port gives the scope 8 digital channels. Two kinds work: the cheap ones with a Cypress FX2 chip ("Saleae Logic" clones, 24 MHz), and the Kingst LA1010 (experimental).

1. Plug it in, its **GND** first onto the ground of your circuit. **Utility → Apps → Logic Analyzer**.
2. Turn **V0** to a line on the left and the **horizontal position** knob to change it: **Rate**, **Buffer**, **Trigger**, **Decode** (UART, I2C, SPI).
3. **RUN/STOP** captures. The **time base** knob zooms; **F1** to **F5** go through the capture.
4. **Save to USB** writes a file for [PulseView](https://sigrok.org/wiki/PulseView).

**[Setting up a Kingst LA1010](docs/guides/kingst-la1010.md)** · **[A long capture, step by step](docs/guides/logic-analyzer-long-capture.md)** · [everything about it](docs/LOGIC_ANALYZER.md)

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
- **WiFi adapter:** only the TP-Link **TL-WN722N v1** (Atheros AR9271) has been used on a real scope. 0.18.0 also has drivers for some Ralink, Realtek and MediaTek chips and for common USB Ethernet adapters; nobody has tried them on a real scope.
- **Many more adapters, and phones (0.19.0, not released yet):** Realtek RTL8192SU, RTL8188 and RTL8192 (also the TL-WN722N v2 and v3), WiFi 5 sticks with Realtek or MediaTek MT7610U/MT7612U chips, WiFi 6 sticks with MediaTek's MT7921AU, 2.5 Gbit/s Ethernet, and the internet of an Android phone or an iPhone over its USB cable. They were checked in the emulator only, without the real adapters and phones. Other WiFi 6 sticks and WiFi 7 sticks do not work. **[Step by step, with every message](docs/guides/network-adapters.md)** · [is my adapter in the list?](docs/ADAPTER_IDS.md)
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
