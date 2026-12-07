# Changelog

## 0.4.0 (not released yet)

The rest of phase 2: restore and the generator calibration. Tested in the suniv emulator
only, not on a real scope yet.

### Added

* **`dso3kb_dsomod_restore.upk`**: puts parts of a full backup back: `settings`
  (`/data`, `anolis.conf`), `identity` (`system.inf`, `board.data`), `calibration`
  (`cali.dat`, `gnd.dat`, `dds_calbration.dat`), `eeprom`, `app` (`/dso`) and `kernel`. The first run only checks and writes a plan
  (`dsomod_restore.txt`, `dsomod_restore_plan.txt` on the stick). It restores what you
  then list, all or nothing, after saving the present state to
  `dsomod_backup/<serial>_<date>_prerestore/`. Identity, calibration and EEPROM data are
  taken only from a backup of the same scope, with correct checksums. The scope is
  recognised by the serial number in `system.inf` or in the EEPROM, so this also works
  after a FEL recovery has reset `/cache`. See
  [docs/RESTORE.md](docs/RESTORE.md).
* dsomod menu → Tools → **Restore from USB backup**: the same, with the plan on the screen
  and a confirmation.
* **`dso3kb_dsomod_gencal.upk`**: signal generator calibration for DSO2D models, step by
  step through `dsomod_gencal.txt`: reset to neutral values, measure, compute, write.
  Saves the present values first. The method is DavidAlfa's. See
  [docs/GENCAL.md](docs/GENCAL.md).
* **Utility → Gen Cal**: shows the generator's coefficients and whether the file and the
  EEPROM agree.
* `dsomod gencal [show|short|compute|set|reset]`.
* `dsomod eeprom-write FILE [--check]`: writes an EEPROM image back, only if its serial
  number is the scope's own; only the changed bytes, then reads the chip back.

## 0.3.0 (not released yet)

Phase 2 of the [roadmap](docs/ROADMAP.md): stability, recovery and security. Tested in
the suniv emulator only, not on a real scope yet.

### Added

* **Phoenix watchdog** in `dsomod watch`. If phoenix (the scope application) disappears
  and was not stopped on purpose, it is started again after 10 s, and a message on the
  screen says so. If it dies again within 60 s twice in a row, it is started in safe
  mode, with dsomod's hooks off except the keypad fix. After two more quick deaths the
  watchdog gives up until the next boot. Every restart is logged in
  `/etc/dsomod/watchdog.log`. Settings: `WATCHDOG=0` (off), `WATCHDOG_DELAY=10`. "On
  purpose" means stopped by dsomod (`dsomod phoenix-stop`, the dsomod menu, the web
  page), by an update package (stock or community), or by Hantek's screen test.
* **Messages on phoenix's screen from any program**: `dsomod toast 'TEXT'`, or write
  `/tmp/dsomod-toast`. `nograb.so` shows it as phoenix's own message.
* **Quick Fetch**: Save/Recall → **Quick Save** writes the whole waveform record to the
  USB stick as `dsomod_wave_NNN.bin`. `dsomod wave` does the same from a console or over
  SSH (`ssh admin@SCOPE dsomod wave - > rec.bin`). `workspace/tools/dsomod_wave.py`
  turns the file into CSV (time, volts per channel). See
  [docs/QUICK_FETCH.md](docs/QUICK_FETCH.md).
* **Utility → Flash Health** (`dsomod native flash`, `-v` per partition): NAND bad
  blocks, ECC errors and corrected bits since boot, UBI erase counts.
* `dsomod native usb` also counts USB errors in the kernel log (enumeration failures,
  over-current, transfer errors).
* `dsomod password [NEW|-]`: state of the login, or set a new password for the web page
  and SSH user `admin`.
* `dsomod phoenix-stop`, `dsomod phoenix-start`, `dsomod watchdog` (settings and log).
* [docs/SECURITY.md](docs/SECURITY.md): what protects the network services, item by
  item.

### Changed

* **The default password `admin` is no longer a working login.** While it is in use, the
  web page only offers a "set a new password" form, and every other request gets 403.
  SSH accepts no password for `admin` until a new one is set (keys still work). Set it on
  the web page, with `WEB_PASSWORD=` in `dsomod_wifi.txt`, or with `dsomod password`.
* Passwords need 6 to 63 printable ASCII characters and must not be `admin` (was: 4 or
  more characters). A `dsomod_wifi.txt` with a shorter `WEB_PASSWORD=` is now refused
  with a message in `dsomod_wifi.txt.failed`.
* The web server reads the password file again when it changes, so a new password
  applies without a restart.
* The Info tab of the web page can change the password.
* Every dsomod installer and update script now tells the watchdog that phoenix is
  stopped on purpose.

### Fixed

* Web login failed for every password whose length is a multiple of 3. The decoder read
  past the end of the `Authorization` value when it had no `=` padding.

## 0.2.0 (not released yet)

New features live in the scope's own menus from now on; see
[docs/NATIVE_UI_INTEGRATION.md](docs/NATIVE_UI_INTEGRATION.md). Everything here is
tested in the suniv emulator only, not on a real scope yet.

### Added

* **dsomod items in phoenix's side menus.** Any mod can add buttons and choice items to
  phoenix's menus with a small `menu.d` file. `nograb.so` adds them to a copy of the menu
  file while phoenix builds the menu, and runs their command when pressed. The command's
  output is shown as phoenix's own toast message. Only exported libanolis functions are
  used. Anything unexpected leaves the menu stock.
* Utility menu, page 2: **dsomod** (opens the dsomod menu) and **USB Devices**.
* Utility menu, page 3 (with 70-network): **Network** Off/On and **Net Info**.
* `dsomod native open-menu | usb | net-info | network 0|1`: the commands behind these
  items. They also work from a console.
* `dsomod phoenix-restart`.
* Settings in `/etc/dsomod/dsomod.conf`: `NATIVE_MENU=0` (all items off),
  `NATIVE_MENU_DEBUG=1` (log to `/tmp/dsomod-menuext/log`), `FEATURE_<NAME>=1`.
* Emulator regression test `emu/suniv/tests/native_menu.py`.
* `make release`: `out/SHA256SUMS` and `out/compatibility.json` for the packages.
* Documentation:
  * [NATIVE_UI_INTEGRATION](docs/NATIVE_UI_INTEGRATION.md),
    [PHOENIX_HOOKS](docs/PHOENIX_HOOKS.md);
  * [IMPLEMENTATION_STATUS](docs/IMPLEMENTATION_STATUS.md), [ROADMAP](docs/ROADMAP.md);
  * [COMPATIBILITY](docs/COMPATIBILITY.md), [COMMUNITY_MODS](docs/COMMUNITY_MODS.md),
    [KNOWN_ISSUES](docs/KNOWN_ISSUES.md), [BENCHMARKS](docs/BENCHMARKS.md).

### Unchanged

* The kernel packages are the same as in 0.1.0. No new kernel needs to be flashed. This
  is still true in 0.3.0.

## 0.1.0 (2026-12-07, pre-release)

First release:

* main package with phoenix 20250418 and the mods;
* full backup and uninstall packages;
* network kernel and stock kernel packages.

Features:

* dsomod menu: overclock with failsafe, tools, display colors, network, system info;
* WiFi (TL-WN722N v1 tested on a real DSO2D15), USB Ethernet, SSH;
* web page with live screen and keys;
* SCPI over the network;
* DavidAlfa's community mods;
* the suniv QEMU emulator.
