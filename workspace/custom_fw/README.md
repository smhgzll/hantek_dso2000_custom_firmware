# dsomod – Hantek DSO2x1x custom firmware

> **AI-generated firmware.** This branch (`slop_firmware`) was written by an AI, Anthropic's
> Claude, at the owner's request. For the network firmware only (WiFi, SSH, the web page)
> use the [`main` branch](https://github.com/smhgzll/hantek_dso2000_custom_firmware/tree/main).

The official Hantek update (the base), a selection of community mods and our own **dsomod**:
instruments and settings in phoenix's own menus, a web page, the dsomod menu and a watchdog,
in one `.upk` update package. Current version: 0.14.0, not released yet (`config.mk`).
The user guide is the [README](../../README.md) in the repository root.

```text
custom_fw/
├── config.mk          FW_VERSION, BASE_FW (official base), MODS (mods to include)
├── Makefile           all targets are listed in the comment at its top
├── mods/NN-name/      one folder per mod: mod.conf, rootfs/ (copied under / on the scope),
│                      preinstall.sh, install.sh, uninstall.sh (optional, sourced on the scope)
├── src/dsomod/        C source: dsomod (menu, instruments, overclock, EEPROM, watcher, web UI, SCPI, kernel
│                      flasher) and nograb.so (phoenix hooks: keys, settings save, trigger, measurements,
│                      themes, SCPI, items in phoenix's menus)
├── kernel/            network kernel: config fragments, patches, build, module staging
├── templates/         do_update.sh templates, one per package; pkgcheck.sh: what each of them checks first
├── scripts/mkpkg.sh   assembles the package folder → tools/upk_build.sh → round-trip check
├── scripts/release_files.sh  out/SHA256SUMS + out/compatibility.json (make release)
├── tests/             checks that run on the PC (make test-web, test-spectrum, ...)
├── emu/               QEMU emulators (versatilepb here, suniv/ = model of the scope's SoC; see emu/README.md)
├── docs/NETWORK.md    network and kernel design notes
├── build/             (generated)
└── out/               ★ output: dso3kb_dsomod_<ver>.upk and the _backup, _restore, _gencal, _usbfix,
                       _uninstall and _kernel_* packages
```

The developer documentation in the repository's [docs/](../../docs/README.md) folder
explains all of this in more detail.

## Building

Needed: `podman` (the first `make` builds the "dsomod-env" image), `gpg` and `python3`, and
the files listed in the root README, "Building from source". `make kernel` must have run
once: the main package carries the network kernel's drivers.

```bash
make kernel     # the network kernel and its modules (once; about 1.3 GB in kernel/build)
make            # dsomod and the main, backup, restore, gencal, usbfix and uninstall packages
make kernel-upk # the network and the stock kernel package
make release    # out/SHA256SUMS + out/compatibility.json
make dsomod     # only the on-device tool (static armv5te, about 2 MB) and nograb.so
make shell      # shell inside the container
```

For a release: set `FW_VERSION` in `config.mk`, describe the changes in
[CHANGELOG.md](../../CHANGELOG.md), move packages of other versions out of `out/`, then
`make`, `make kernel-upk` and `make release`. Run the `make test-...` targets and install the
package in the emulator (`emu/suniv/tools/upkrun.py`) before it goes to a scope.

## Packages

| File | What it does |
|---|---|
| `dso3kb_dsomod_backup.upk` | **Run this first.** Works on a stock scope and changes nothing. Writes a full system backup to the USB stick: all MTD partitions (raw), `/`, `/dso`, `/cache`, `/data` as tar.gz, the EEPROM (model, serial, calibration), system information, MD5SUMS. Needs about 250 MB free and takes a few minutes. Output: `USB:/dsomod_backup/<serial>_<date>_full/` |
| `dso3kb_dsomod_<ver>.upk` | The install and the update. 1) checks the model and the free space, 2) puts the files of the official `BASE_FW` update and of `MODS` next to the old ones, writing only what differs, 3) switches to all of them at once, so a power cut leaves the old or the new version, never a mix ([docs/RECOVERY.md](../../docs/RECOVERY.md#the-file-switch)), 4) removes mods of the previous version that are not in this one and runs the mods' install steps, 5) writes `/etc/dsomod/version` and reboots. Settings in `/etc/dsomod` stay. The log is shown on the screen and saved as `USB:/dsomod_install.log`. |
| `dso3kb_dsomod_adapters.upk` | Optional, over dsomod 0.19.0 or later: drivers for more WiFi and Ethernet adapters and the iPhone program ([guide](../../docs/guides/network-adapters.md)). |
| `dso3kb_dsomod_uninstall.upk` | Removes all dsomod mods (the official firmware stays). |
| `dso3kb_dsomod_restore.upk` | Puts chosen parts of a backup back (`settings identity calibration eeprom app kernel`), driven by `dsomod_restore.txt` on the stick. The first run only writes a plan. Identity (`system.inf`, `board.data`), calibration and EEPROM only from a backup of the same scope (serial in `system.inf` or in the EEPROM); the present state is saved first (`<serial>_<date>_prerestore`). Script: `/usr/share/dsomod/restore.sh`. [docs/RESTORE.md](../../docs/RESTORE.md) |
| `dso3kb_dsomod_gencal.upk` | Signal generator calibration (DSO2D), driven by `dsomod_gencal.txt`: reset to A 1 / B 0, measure, compute and write. Saves the present calibration first (`<serial>_<date>_gencal`). Script: `/usr/share/dsomod/gencal.sh`. [docs/GENCAL.md](../../docs/GENCAL.md) |
| `dso3kb_dsomod_usbfix.upk` | Removes only phoenix's factory-mode file `Square_cusp.tmp`, driven by `dsomod_usbfix.txt`; saved first, can be undone. [docs/COMMUNITY_MODS.md](../../docs/COMMUNITY_MODS.md) |
| `dso3kb_dsomod_kernel_net.upk`, `_kernel_stock.upk`, `_kernel_fw.upk` | Write the kernel partition: the network kernel, the scope's original one, the network kernel with a packet filter. See [below](#network-kernel-optional-separate-package) |

## Mods (default: config.mk → MODS)

| Mod | Default | Source |
|---|---|---|
| 10-usb-console | ✔ | DavidAlfa – USB CDC-ACM root console (inittab is no longer overwritten; a line is added) |
| 20-bmp2png | ✔ | DavidAlfa – converts screenshots on the USB stick to PNG (daemon rewritten: starts no processes while idle) |
| 30-date-daemon | ✔ | DavidAlfa – keeps the date without an RTC (set it with a `date` file on the stick; daemon rewritten: no more 3–4 `date` processes every 5 s and a dmesg line every minute) |
| 35-factory-reset-daemon | – | DavidAlfa – cut the power 3 times quickly → reset the UI settings |
| 40-small-english-font | – | DavidAlfa – small English font (from an older firmware; test it first) |
| 60-dsomod | ✔ | ours: the items in phoenix's menus, the instruments (spectrum, Bode, harmonics, logger, arbitrary waveforms), themes, trigger and measurement fixes, watchdog and safe mode, the dsomod menu; USB logic analyzer (`dsomod la`, with sigrok's fx2lafw firmware, GPL: `firmware/fx2lafw/`) |
| 70-network | ✔ | ours: WiFi (TL-WN722N v1 / AR9271, RT5370; untested: rtl8xxxu, mt7601u) + USB Ethernet + SSH + **web UI** (live screen in the browser, front panel, colors), settings from `dsomod_wifi.txt` on the stick, NTP, mDNS, network over the back USB port (`USB_NET`). **Without the network kernel it only stores the settings** (the stock kernel has no TCP/IP) – see `docs/NETWORK.md` |

To add a mod: create `mods/NN-name/`, add it to `MODS` in `config.mk`, run `make upk`.

## Items in phoenix's own menus

dsomod adds items to phoenix's side menus (`nograb.so`, `src/dsomod/menuext.c`), so the
scope's own interface stays in use:

| Menu | Items |
|---|---|
| Utility, page 2 | **Apps** and **System**: side menus of dsomod's own |
| Utility → Apps | Spectrum, Logic Analyzer, LCR Meter, Impedance, Part Tester (D models) and Voltmeter ([docs/METER.md](../../docs/METER.md)), SDR ([docs/SDR.md](../../docs/SDR.md)), Bode Plot, Harmonics, Logger, Log Every, Quick Save; with their features on also Curve Tracer and Segments |
| Utility → Apps → Spectrum | Screen and all settings of the spectrum analyzer ([docs/SPECTRUM_ARCHITECTURE.md](../../docs/SPECTRUM_ARCHITECTURE.md)) |
| Utility → System | dsomod Menu, Network, Net Info, Time Sync, Zone East, Zone West, USB Devices, Flash Health, Cal Info, Gen Cal, SCPI Lock, Hook Report, Renderer; with their features on also Ext Module, MQTT, MQTT Info, Unsigned |
| Display | Theme, Wave Look, Grid Style, Effects |
| Trigger | On V/div, Auto Level, Sensitivity (type Edge); CH1 Code, CH2 Code (type Pattern); Qualify (most types) |
| Measure | Logger, Log Every, Plugin Meas (feature) |
| Math | Spectrum, Harmonics |
| Wave Gen (D models) | Bode Plot, Bode Range, Arb Slot, Arb Shape, CH1 to Arb, USB to Arb; Curve Tracer, Curve R (feature) |
| Save/Recall | Quick Save ([docs/QUICK_FETCH.md](../../docs/QUICK_FETCH.md)); Save WAV (feature) |
| Decode (each type, last page) | Logic Analyzer, D0-D7 ([docs/LOGIC_ANALYZER.md](../../docs/LOGIC_ANALYZER.md)) |
| Acquire | Segments (feature) |

Items that need the signal generator are not shown on the C models. What each item does:
[docs/NATIVE_UI_INTEGRATION.md](../../docs/NATIVE_UI_INTEGRATION.md).

The items come from `/usr/share/dsomod/menu.d/*.menu` (installed by the mods) and
`/etc/dsomod/menu.d/*.menu` (your own). They run `dsomod native ...` commands and show
the answer as phoenix's own message. `NATIVE_MENU=0` in `/etc/dsomod/dsomod.conf` turns
them all off, and `NATIVE_MENU_DEBUG=1` logs to `/tmp/dsomod-menuext/log`. After a
change, run `dsomod phoenix-restart`. Details, the file format and the test:
[docs/NATIVE_UI_INTEGRATION.md](../../docs/NATIVE_UI_INTEGRATION.md).

## dsomod menu

Its pages are Tools, Network, Terminal, System info and Overclock. phoenix is stopped while it is
open. On exit it starts phoenix again (about 10 s) and reboots only when a change needs it;
`EXIT_ACTION=reboot` in `dsomod.conf` always reboots, `restart` never does.

Ways to open it:

* Put an empty file named **`dsomod_menu`** in the root of a USB stick and plug it in
  (the menu opens within 2 s; the file is renamed to `dsomod_menu.used`).
* From the USB console: `dsomod menu`.
* From phoenix: **Utility → System → dsomod Menu**.
* From the front panel: **hold the Menu key for 3 s** (`/etc/dsomod/dsomod.conf` →
  `HOTKEY=1`, `HOTKEY_HOLD_MS=3000`; `HOTKEY=0` turns it off). When the menu opens it waits
  until the key is released, so the held key does nothing in the menu. After the first key
  press phoenix takes the keypad for itself (EVIOCGRAB); 60-dsomod prevents that with
  `/usr/lib/dsomod/nograb.so` (it adds two lines to `/dso/app/app` that start phoenix with
  `LD_PRELOAD`; the uninstaller removes them). Note: `dsomod.conf` is written only on the
  first install. If you install over an old installation, an old `HOTKEY=0` stays; set it
  to `1` by hand.

Front panel use (the codes were found in the suniv emulator with the real
`fpga_i2c_kb.ko` and phoenix's own help screens; see `emu/suniv/README.md`):
the **V0 knob** selects, the **horizontal position (H-POS) knob** changes the value,
**pressing V0** enters, and the **Menu** key (the one that closes menus) goes back. Change
them with `PANEL_*` in `dsomod.conf`; `KEY_*` is for PC/USB keyboards. To see the codes on
the scope: `dsomod keytest 60` (on an old install without the shim add `--stop`: it stops
phoenix during the test, otherwise no events are seen).

### Overclock

* CPU: 408 (stock) → 456 … 648 … 720 MHz; DDR PLL: 312 (stock) → 336 … 408 MHz.
  `f = 24 MHz × (N+1)`. Safe limits: see "Overclocking: safe limits" in the root README
  (CPU up to 648 MHz; DDR PLL at most 336).
* The PLLs are changed one N step at a time, waiting for lock at each step (the logic of
  DavidAlfa's oc_manager, ported to C).
* **Apply now** – for now only, not saved (if the scope freezes, power-cycling it is
  enough).
* **Profile** – stock (408/312), mild (CPU 552) and strong (CPU 648); the RAM stays at
  stock in all of them. Other settings show as `custom`. `dsomod oc profile [NAME [boot]]`.
* **Stability test (60 s)** – `dsomod oc test [SECS]`: CPU integer work whose answers were
  computed on a PC (xorshift, multiply, divide, CRC-32), then a buffer of up to 4 MB (well
  above the 16 KB data cache) written with three patterns, read back, and copied half to
  half. An error puts the stock clocks back. `DSOMOD_OC_FAULT=1` flips one bit in round 2,
  to test the failure path.
* **Save + enable at boot** – `/etc/dsomod/oc.conf`; applied `BOOT_DELAY` (30 s) after
  boot, and only once dsomod-boot has confirmed the start (`/tmp/dsomod-boot-ok`; at most
  `CONFIRM_WAIT` (600 s) more, otherwise this start stays at stock). Without dsomod-boot
  installed, only `BOOT_DELAY` applies.
* **Trial starts:** a new setting gets `TRIAL=3` trial starts. In each, the stability test
  runs (`TEST_SECS`, 60 s, at nice 19) right after applying, and the window is
  `TRIAL_SECS` (600 s). Each trial that lasts its window counts `TRIAL` down; at 0 the
  setting is confirmed.
* **Failsafe:** `/etc/dsomod/oc_pending` exists from applying until the end of the window
  (`TRIAL_SECS`, or `STABLE_SECS` (120 s) once confirmed). Found at the next start, it
  means that start crashed or was switched off: overclocking is turned off, and
  `FAILSAFE=` in `oc.conf` says why (also for a failed test or clocks that could not be
  set). The menu's Overclock page shows it. It is also skipped if a `DISABLE_OC` file is in
  the root of the USB stick.
* On anything other than suniv hardware the registers are **simulated** in
  `/tmp/dsomod_sim_ccu`; on versatilepb 0x01C20000 is RAM. The suniv emulator models the
  clock registers themselves.
* The community's older overclock mod (S99overclock.sh) is removed on install; the two
  must not run at the same time.

### Tools

* Full system backup → USB (the same script as the backup package above:
  `/usr/share/dsomod/backup.sh full`)
* Logs + system info → USB (quick)
* Restore from USB backup: checks `dsomod_restore.txt` and shows the plan; after a
  confirmation it restores (the same script as the restore package)
* Back USB port: USBTMC + serial console, USBTMC + network (ECM or RNDIS), or USBTMC only.
  The console and the network do not fit together, so choosing one turns the other off
  (`dsomod usbport`; takes effect after a restart)
* Reset scope UI settings (`/data/setup/last.pho`, `/dso/etc/aslf/*`)
* Display colors (below)
* Features: the spectrum analyzer and the experiments, on or off
  ([docs/EXPERIMENTAL.md](../../docs/EXPERIMENTAL.md))
* Plugins: on, off, remove, install from USB ([docs/PLUGINS.md](../../docs/PLUGINS.md))
* Boot report: how the last starts went (`dsomod boot log`)
* Reboot

### Display colors (under Tools)

CH1 / CH2 / Math trace colors, grid and background: the H-POS knob steps through preset
colors (`stock` = phoenix's own color), with a live preview on the right. **Save** writes
`/etc/dsomod/colors.conf`. phoenix reads the colors when it starts, so they show after you
leave the menu.
From the console: `dsomod colors`, `dsomod colors set CH1 ff8000` (keys `CH1 CH2 MATH GRID
BG`, value `RRGGBB` or `stock`), `dsomod colors reset`.
The values are the colors as seen on the panel. The panel has red and blue wired the other
way round, so dsomod swaps them when it draws the menu, when it hands colors to phoenix and
on the web screen (`PANEL_RB_SWAP=1`, `/etc/dsomod/dsomod.conf`).

`nograb.so` applies the colors inside phoenix (`src/dsomod/phook.c`). It works only with
phoenix 20250418; on any other version it does not recognise the code it patches and
changes nothing:

* channel color: both copies of phoenix's "channel → color" function (0x71d78 for the
  traces, 0x71ef8 for the labels) are checked and redirected to `chn_color()`. The trigger
  level text takes this color too.
* channel images (the `1 DC` / `2 DC` boxes at the bottom, the position and trigger markers
  on the left, menu items): phoenix loads them both from the `res/drawable/*.ico` files and
  from `res_drawable.bin`. Both are recolored in memory while they load (stock hue ±30° →
  the new color, brightness kept). Nothing is changed on disk.
* grid: `anolis_wave_plot_set_grid_color` on every new wave area. phoenix's grid
  brightness setting still scales the color.
* background: the black pixels of the wave area's background image (black + grid) are
  recolored. The bars at the top and bottom of the screen stay black.

### Network

Live status on the right (connection, SSID, IP, signal, wired, SSH, web address and
password). Network ON/OFF (persistent), Reconnect, import `dsomod_wifi.txt` from the USB
stick, log. Setup and file format: `docs/NETWORK.md`.

### Network access

User **`admin`**, the same password for web and SSH; menu → Network shows it. Until it
has a password of its own, the web page asks for one before anything else, and SSH takes
no password for `admin` (keys work). Set it there, with `WEB_PASSWORD=` in
`dsomod_wifi.txt`, or with `dsomod password NEW` (6 to 63 printable ASCII characters,
not `admin`). Details: [docs/SECURITY.md](../../docs/SECURITY.md).

* **SSH:** `ssh admin@<IP>`. `root` logs in only with a key (`authorized_keys` next to
  `dsomod_wifi.txt` on the stick); `SSH_PASSWORD=0` turns password logins off.
* **Web:** `http://<IP>/` – live screen, every front-panel key and knob,
  Run/Stop/Single/AutoSet, a settings panel (channels, time base, trigger, acquire, signal
  generator), a live measurement table, an **SCPI console**, **full screen** (for a monitor
  or TV; `http://<IP>/?view` opens the full-screen view directly, `?view&values` adds large
  measurement values at the bottom), screenshots, color settings, the dsomod menu.
  Details: `docs/NETWORK.md` → "Web UI".
* **SCPI:** the same commands as over USB, over the network: **TCP 5025** (the raw socket
  protocol of LAN instruments, VISA `TCPIP::<IP>::5025::SOCKET`; no password until you set
  one with Utility → System → SCPI Lock; `SCPI_PORT=0` turns it off), the SCPI tab of the web UI, or `dsomod scpi '*IDN?'` over
  SSH (phoenix 20250418 only; `docs/NETWORK.md` → "SCPI over the network").

## Watchdog, messages and other commands

`dsomod` without arguments lists every command. `dsomod info` and `dsomod menu` → System info
show the serial number: mind that before you share their output.

* **Instruments from a shell:** `dsomod spectrum`, `bode`, `harmonics`, `logger`, `la`, `arb`;
  with their features on `curve`, `segments`. The web page and the menu items use the same
  commands.
* **The shell itself:** `dsomod top` (processes, processor, memory, end one), `dsomod fetch`, `dsomod term`
  (the Terminal on the scope's screen): [docs/TERMINAL.md](../../docs/TERMINAL.md).
* **Checks:** `dsomod report` (which hooks are on in phoenix, and why not), `dsomod cal`
  (channel calibration, read only), `dsomod boot status` and `dsomod safe` (boot counter, safe
  mode), `dsomod bench` (phoenix's CPU time and memory).
* **Settings:** `dsomod theme`, `trig`, `clock`, `feature`, `plugin`, `net-allow`,
  `scpi-password`.
* **Watchdog** (in `dsomod watch`, on by default): if phoenix disappears without being
  stopped on purpose, it is started again after `WATCHDOG_DELAY` seconds (default 10), and
  a message on the screen says so. A main thread that stops working for `HANG_SECS`
  (60) counts too. Two failures in a row → the next start has dsomod's hooks off except the
  keypad fix; four → safe mode; two more there → it gives up until the next boot
  ([docs/RECOVERY.md](../../docs/RECOVERY.md#the-watchdogs)). `dsomod watchdog` shows the settings and the last restarts
  (`/etc/dsomod/watchdog.log`). `WATCHDOG=0` in `dsomod.conf` turns it off.
* **Stopping phoenix on purpose:** `dsomod phoenix-stop` and `dsomod phoenix-start` (the
  watchdog leaves a stopped phoenix alone), `dsomod phoenix-restart`. Scripts that kill
  phoenix themselves should create `/tmp/dsomod_phoenix_stopped` first; update packages
  are recognised on their own.
* **Messages:** `dsomod toast 'TEXT'` shows TEXT as phoenix's own message.
* **Waveform record:** `dsomod wave FILE|-` (`--usb`: to the stick, like Quick Save);
  `workspace/tools/dsomod_wave.py` turns it into CSV.
* **Health:** `dsomod native flash -v` (NAND, per partition), `dsomod native usb`.
* **EEPROM:** `dsomod eeprom` (decoded), `dsomod eeprom-dump FILE|-`,
  `dsomod eeprom-write FILE [--check]`: writes an image back, only if its serial is the
  scope's own; only the changed bytes, then read back.
* **Generator calibration:** `dsomod gencal [show|short|compute REF HI LO|set A B|reset]`
  ([docs/GENCAL.md](../../docs/GENCAL.md)).
* **Time:** `dsomod ntp [--set] [--server HOST[:PORT]] [--tz TZ]` asks an NTP server and,
  with `--set`, sets the clock (`docs/NETWORK.md` → "Time from NTP").
* **USB keyboard and mouse:** `dsomod usbkeys` (started at boot; `USB_KEYS=0` in
  `dsomod.conf` turns it off) makes them work the front panel
  ([docs/USB_INPUT.md](../../docs/USB_INPUT.md)).
* **Back USB port:** `dsomod usbport [console|ecm|rndis|usbtmc]`: USBTMC with the serial
  console, with network, or alone (after a restart). Turning one on turns the other off
  (`docs/NETWORK.md` → "Network over the back USB port").

## Network kernel (optional, separate package)

`make kernel-upk` → `dso3kb_dsomod_kernel_net.upk` / `dso3kb_dsomod_kernel_stock.upk`.
These write the kernel partition: read `docs/NETWORK.md` → "Kernel package" and
"Recovery" first (or the English [docs/kernel.md](../../docs/kernel.md)).
`dso3kb_dsomod_uninstall.upk` does not touch the kernel: if the network kernel is
installed it stays, and the backup of the original kernel
(`/etc/dsomod/kernel_orig.uImage`) is kept. To go back to the original kernel, use
`dso3kb_dsomod_kernel_stock.upk`. All packages were tested in the suniv emulator on the
scope's own NAND dump (`emu/suniv/README.md`).

## Going back / recovery

1. A problem with a mod → `dso3kb_dsomod_uninstall.upk`. Settings, calibration files or
   the EEPROM changed → `dso3kb_dsomod_restore.upk` with a backup.
2. The scope does not start because of overclocking → put `DISABLE_OC` on the USB stick;
   the failsafe turns it off anyway.
3. The system does not boot → FEL + platform-tools (`resources/tools/FlashTools/`), then
   `fs_*.tar.gz` / EEPROM from the backup. boot/dtb/kernel can be written from the raw
   `mtdX_*.bin` files with fastboot; the UBI partitions (cache/rootfs/data) must not be
   written back raw: restore them from the tar.gz files.
