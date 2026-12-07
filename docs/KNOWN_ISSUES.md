# Known issues

Problems we know about and have not fixed. Bugs that were fixed are in the
[CHANGELOG](../CHANGELOG.md).

## dsomod items in phoenix's menus

* **phoenix's screen stands still while an item's command runs**, for up to 3 s. The
  commands run on phoenix's UI thread. The current ones take well under a second in the
  emulator. `Net Info` waits up to 0.6 s for a fresh network status when the last one is
  older than 10 s.
* **The message is one line of about 60 characters.** phoenix's toast cannot show more;
  longer text is cut off.
* **The first press on a choice item only selects it**, as with phoenix's own items, so
  `Network` needs two presses the first time.
* **Only the Utility and Save/Recall menus have been tested.** Items in other menus are
  possible, but each menu needs its own test. Save/Recall was tried by hand (Quick
  Save); the regression test covers Utility only.
* **Not tested on a real scope yet**, only in the emulator.
* In the emulator, keys pressed while a toast was still shown sometimes did not rebuild
  the menu: phoenix went back to page 1 of Utility. The regression test waits for the
  toast to go away. Whether a real scope does the same is not known.
* In the emulator, a press on `Network` sometimes did nothing. In 3 of the 7 full runs of
  the test recorded so far (0.2.0 to 0.4.0), the first change needed one press more than
  expected. In the other runs, and in three tries by hand, it took the expected two. The
  cause is not known yet. The test allows one extra press and prints how many it needed.

## Watchdog

* **A hung phoenix is not noticed.** The watchdog only checks that a process named
  `phoenix` exists. A phoenix that still runs but no longer draws or reacts is left
  alone.
* **After four quick deaths in a row it gives up until the next boot**, two of them in
  safe mode. The log (`dsomod watchdog`) says so. Power-cycle the scope.
* Safe mode lasts until the next boot (or `dsomod phoenix-restart` after deleting
  `/tmp/dsomod-safe-mode`). In safe mode the dsomod menu items, colors and network SCPI
  are off; the menu hotkey still works.
* A program that kills phoenix without telling the watchdog (not one of dsomod's
  scripts, not an update package) sees phoenix come back after 10 s. Create
  `/tmp/dsomod_phoenix_stopped` first, as `dsomod phoenix-stop` does.

## Quick Fetch

* In the emulator, phoenix stopped once, about 10 s after a Quick Save from the menu. The
  record had not been read for about 10 minutes before. The watchdog restarted phoenix,
  and the file was complete. That run had no debug output, so whether phoenix first
  answered "no data yet" is not known. Later Quick Saves did not stop phoenix: from the
  menu, from the shell, after 600 s without a read, and with those answers. The cause is
  not known.
* Not tested on a real scope. Real records are up to 4M points per channel; only records
  of up to 40k points could be tried in the emulator.

## Restore and generator calibration

* Neither package has been run on a real scope yet. Make a fresh backup before using
  either.
* The emulated EEPROM answers at once. A real 24C02 is busy for a few milliseconds after
  each byte; `dsomod eeprom-write` retries for up to 50 ms per byte, but that path has
  not run yet.
* The restore package does not restore the root file system or the boot partitions, and
  it refuses `/dso` (`app`) while dsomod is installed. Those need the uninstall package
  first, or FEL ([RESTORE.md](RESTORE.md)).
* Whether the gencal coefficients make the generator output right was not measured: the
  emulator has no generator output. The formula and the data layout are DavidAlfa's,
  checked against a real DSO2D15's stored values only.

## Network

* Turning the network off (Utility → Network → Off, or the dsomod menu) also ends web and
  SSH sessions. Turn it back on at the scope.
* **Until a password is set, anyone on the network who opens the web page first can set
  it.** The default `admin` only reaches the password form ([SECURITY.md](SECURITY.md)).
  Set it right after the network setup, or with `WEB_PASSWORD=` in `dsomod_wifi.txt`.
* The web page uses plain HTTP; passwords cross the network readably.
* Network SCPI (port 5025) has no password, as on most LAN instruments.
* Only the TP-Link TL-WN722N **v1** has been used on a real scope. RT5370 and USB Ethernet
  adapters have only been tested in the emulator. TL-WN722N v2/v3 (Realtek) do not work.

## Installation

* `/etc/dsomod/dsomod.conf` is only written on the first install. An installation that
  started before `HOTKEY=1` became the default keeps `HOTKEY=0`; change it by hand. New
  settings (`NATIVE_MENU`, `NATIVE_MENU_DEBUG`) default to on/off without a line in the
  file, so they need no change.
* Overclocking has not been confirmed on a real scope by this project. The community's
  safe limits are in the root README.

## For developers

* Replacing `/usr/lib/dsomod/nograb.so` while phoenix runs crashes phoenix, because the
  library is mapped. `mv` from `/tmp` (tmpfs) to the flash filesystem copies over the
  file. Copy it into the same folder under another name, rename it, then run `dsomod
  phoenix-restart`.
* The same applies to `/usr/bin/dsomod` while `dsomod web` runs: stop the network first
  (`dsomod-net stop`, which also ends SSH sessions).
* Emulator with a real AR9271 dongle passed through: run `rmmod ath9k_htc` in the guest
  before quitting QEMU or rebooting the guest. Otherwise the host's driver can hang on the
  dongle (see [emulator.md](emulator.md)).
