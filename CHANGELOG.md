# Changelog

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

* The kernel packages are the same as in 0.1.0. No new kernel needs to be flashed.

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
